/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2024 xiaoqiang zhao <zxq_yx_007@163.com>
 * Copyright (c) 2026 Hiroki Sato <hrs@FreeBSD.org>
 */

#include "opt_platform.h"
#include "opt_acpi.h"

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/module.h>
#include <sys/mutex.h>

#include <machine/bus.h>
#include <machine/intr.h>
#include <machine/machdep.h>

#ifdef FDT
#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_bus.h>
#include <dev/ofw/ofw_bus_subr.h>
#include <dev/ofw/ofw_subr.h>
#endif

#include "msi_if.h"
#include "eiointc.h"

struct pchmsi_softc {
	struct eiointc_softc *eiointc;
	struct mtx lock;
	uint64_t doorbell;
	u_int start;
	u_int count;
	device_t owner[EIOINTC_MAX_IRQS];
	u_int block[EIOINTC_MAX_IRQS];
};

#ifdef FDT
static bool
pchmsi_has_node(phandle_t node)
{

	return (node != 0 && node != (phandle_t)-1);
}
#endif

static int
pchmsi_probe(device_t dev)
{

#ifdef FDT
	if (pchmsi_has_node(ofw_bus_get_node(dev))) {
		if (loongarch_efi_acpi_rsdp() != 0 ||
		    !ofw_bus_status_okay(dev) ||
		    !ofw_bus_is_compatible(dev, "loongson,pch-msi-1.0"))
			return (ENXIO);
	} else
#endif
	if (strcmp(device_get_name(dev), "pchmsi") != 0)
		return (ENXIO);
	device_set_desc(dev,
	    "Loongson Platform Controller Hub Message Signaled "
	    "Interrupt Controller");
	return (BUS_PROBE_DEFAULT);
}

static int
pchmsi_attach(device_t dev)
{
	struct pchmsi_softc *sc;
#ifdef FDT
	bus_addr_t addr;
	bus_size_t size;
	phandle_t node;
	pcell_t start, count;
#endif
#ifdef DEV_ACPI
	vm_paddr_t doorbell;
#endif
	intptr_t xref;
	int error;

	sc = device_get_softc(dev);
	sc->eiointc = eiointc_get_softc();
	if (sc->eiointc == NULL || !device_is_attached(sc->eiointc->dev))
		return (ENXIO);
#ifdef FDT
	node = ofw_bus_get_node(dev);
	if (pchmsi_has_node(node)) {
		if (ofw_reg_to_paddr(node, 0, &addr, &size, NULL) != 0 ||
		    size < sizeof(uint32_t) ||
		    OF_getencprop(node, "loongson,msi-base-vec", &start,
		    sizeof(start)) != sizeof(start) ||
		    OF_getencprop(node, "loongson,msi-num-vecs", &count,
		    sizeof(count)) != sizeof(count))
			return (ENXIO);
		sc->doorbell = addr;
		sc->start = start;
		sc->count = count;
		xref = OF_xref_from_node(node);
	} else
#endif
	{
#ifdef DEV_ACPI
		if (!loongarch_acpi_pch_msi_info(&doorbell, &sc->start,
		    &sc->count))
			return (ENXIO);
		sc->doorbell = doorbell;
		xref = ACPI_MSI_XREF;
#else
		return (ENXIO);
#endif
	}
	if (sc->doorbell == 0 || (sc->doorbell & 3) != 0 ||
	    sc->count == 0 || sc->start >= sc->eiointc->vec_count ||
	    sc->count > sc->eiointc->vec_count - sc->start)
		return (EINVAL);
	mtx_init(&sc->lock, "pchmsi", NULL, MTX_SPIN);
	error = intr_msi_register(dev, xref);
	if (error != 0)
		goto fail;
#ifdef FDT
	if (pchmsi_has_node(node))
		OF_device_register_xref(xref, dev);
#endif
	device_printf(dev, "vectors %u-%u, address %#jx\n", sc->start,
	    sc->start + sc->count - 1, (uintmax_t)sc->doorbell);
	return (0);

fail:
	mtx_destroy(&sc->lock);
	return (error);
}

static int
pchmsi_alloc_msi(device_t dev, device_t child, int count, int maxcount,
    device_t *pic, struct intr_irqsrc **srcs)
{
	struct pchmsi_softc *sc;
	u_int vec, end, i;

	if (count <= 0 || maxcount < count || !powerof2(count) ||
	    !powerof2(maxcount) || maxcount > 32)
		return (EINVAL);
	sc = device_get_softc(dev);
	end = sc->start + sc->count;
	mtx_lock_spin(&sc->lock);
	for (vec = roundup2(sc->start, maxcount); vec < end;
	    vec += maxcount) {
		if ((u_int)count > end - vec)
			break;
		for (i = 0; i < (u_int)count; i++) {
			if (sc->owner[vec + i] != NULL ||
			    sc->eiointc->isrcs[vec + i].child != NULL)
				break;
		}
		if (i == (u_int)count)
			break;
	}
	if (vec >= end || (u_int)count > end - vec) {
		mtx_unlock_spin(&sc->lock);
		return (ENOSPC);
	}
	for (i = 0; i < (u_int)count; i++) {
		sc->owner[vec + i] = child;
		srcs[i] = &sc->eiointc->isrcs[vec + i].isrc;
	}
	sc->block[vec] = count;
	mtx_unlock_spin(&sc->lock);
	*pic = sc->eiointc->dev;
	return (0);
}

/* Reject foreign or stale sources before interpreting their vector. */
static int
pchmsi_vector(struct pchmsi_softc *sc, struct intr_irqsrc *src)
{
	u_int vec;

	for (vec = sc->start; vec < sc->start + sc->count; vec++)
		if (src == &sc->eiointc->isrcs[vec].isrc)
			return (vec);
	return (-1);
}

static int
pchmsi_release_msi(device_t dev, device_t child, int count,
    struct intr_irqsrc **srcs)
{
	struct pchmsi_softc *sc;
	int vec, i;

	sc = device_get_softc(dev);
	if (count <= 0 || count > 32)
		return (EINVAL);
	vec = pchmsi_vector(sc, srcs[0]);
	if (vec < 0 || (u_int)count > sc->start + sc->count - vec)
		return (EINVAL);
	mtx_lock_spin(&sc->lock);
	if (sc->block[vec] != (u_int)count)
		goto invalid;
	for (i = 0; i < count; i++) {
		if (sc->owner[vec + i] != child ||
		    srcs[i] != &sc->eiointc->isrcs[vec + i].isrc)
			goto invalid;
	}
	for (i = 0; i < count; i++)
		sc->owner[vec + i] = NULL;
	sc->block[vec] = 0;
	mtx_unlock_spin(&sc->lock);
	return (0);
invalid:
	mtx_unlock_spin(&sc->lock);
	return (EINVAL);
}

static int
pchmsi_alloc_msix(device_t dev, device_t child, device_t *pic,
    struct intr_irqsrc **src)
{

	return (pchmsi_alloc_msi(dev, child, 1, 1, pic, src));
}

static int
pchmsi_release_msix(device_t dev, device_t child, struct intr_irqsrc *src)
{

	return (pchmsi_release_msi(dev, child, 1, &src));
}

static int
pchmsi_map_msi(device_t dev, device_t child, struct intr_irqsrc *src,
    uint64_t *addr, uint32_t *data)
{
	struct pchmsi_softc *sc;
	int vec;

	sc = device_get_softc(dev);
	vec = pchmsi_vector(sc, src);
	if (vec < 0)
		return (EINVAL);
	mtx_lock_spin(&sc->lock);
	if (sc->owner[vec] != child) {
		mtx_unlock_spin(&sc->lock);
		return (EINVAL);
	}
	/* The message data is the absolute HT/EIOINTC vector number. */
	*addr = sc->doorbell;
	*data = vec;
	mtx_unlock_spin(&sc->lock);
	return (0);
}

static device_method_t pchmsi_methods[] = {
	DEVMETHOD(device_probe,		pchmsi_probe),
	DEVMETHOD(device_attach,	pchmsi_attach),
	DEVMETHOD(msi_alloc_msi,		pchmsi_alloc_msi),
	DEVMETHOD(msi_release_msi,	pchmsi_release_msi),
	DEVMETHOD(msi_alloc_msix,		pchmsi_alloc_msix),
	DEVMETHOD(msi_release_msix,	pchmsi_release_msix),
	DEVMETHOD(msi_map_msi,		pchmsi_map_msi),
	DEVMETHOD_END
};

static driver_t pchmsi_driver = {
	"pchmsi", pchmsi_methods, sizeof(struct pchmsi_softc)
};

#ifdef FDT
EARLY_DRIVER_MODULE(pchmsi, simplebus, pchmsi_driver, 0, 0,
    BUS_PASS_INTERRUPT + BUS_PASS_ORDER_LATE);
#endif
EARLY_DRIVER_MODULE(pchmsi, nexus, pchmsi_driver, 0, 0,
    BUS_PASS_INTERRUPT + BUS_PASS_ORDER_LATE);
