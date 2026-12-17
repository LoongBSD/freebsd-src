/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * LoongArch LIOINTC (Legacy I/O Interrupt Controller) driver.
 *
 * The LIOINTC sits below the CPUINTC and collects 32 legacy sources
 * (CPU UART0 among them).  Each source is routed to a CPU core and to one
 * CPUINTC hardware interrupt pin by a byte at offset 0..31:
 *
 *	bits[3:0]	core bitmap, BIT(core)
 *	bits[7:4]	CPUINTC pin bitmap, bit (pin - INT_HWI0), so HWI0 is 0x10
 *
 * There is no acknowledge register: masking a source (Intenclr) is what
 * clears a level, so a source is masked in pre_ithread and unmasked in
 * post_ithread.
 *
 * The controller is described by the MADT LIO_PIC subtable (ACPI 6.5),
 * which gives the register window, the parent pins (Cascade[2]) and the
 * sources attached to each of them (CascadeMap[2]).
 *
 * Registers (MMIO, 3A5000 manual 11.1, base 0x1fe01400):
 *   0x00-0x1f    route byte per source
 *   0x24         Intensr    enable status
 *   0x28         Intenset   enable
 *   0x2c         Intenclr   disable
 *   0x30         Intpol     polarity (noop on 3-series)
 *   0x34         Intedge    edge/level, 1 = edge
 *   0x40+8*core  core ISR, 32 bits
 */

#include <sys/cdefs.h>

#include "opt_acpi.h"

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/cpuset.h>
#include <sys/kernel.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/rman.h>
#include <sys/interrupt.h>

#include <machine/bus.h>
#include <machine/cpufunc.h>
#include <machine/intr.h>
#include <machine/loongarchreg.h>
#include <machine/machdep.h>

#include <contrib/dev/acpica/include/acpi.h>
#include <dev/acpica/acpivar.h>

#include "pic_if.h"

#define	LIOINTC_CHIP_IRQ	LOONGSON_LIO_IRQ_COUNT
#define	LIOINTC_NUM_PARENT	LA_LIO_NUM_PARENT
#define	LIOINTC_NUM_CORES	4

#define	LIOINTC_ROUTE_BYTE(i)		(i)
#define	LIOINTC_REG_INTENSET		0x28
#define	LIOINTC_REG_INTENCLR		0x2c
#define	LIOINTC_REG_INTPOL		0x30
#define	LIOINTC_REG_INTEDGE		0x34
#define	LIOINTC_REG_CORE_ISR(core)	(0x40 + (core) * 8)

#define	LIOINTC_SHIFT_INTx		4

struct liointc_softc;

struct liointc_irqsrc {
	struct intr_irqsrc	isrc;
	u_int			irq;
};

/* One CPUINTC pin the LIOINTC cascades onto. */
struct liointc_parent {
	struct liointc_softc	*sc;
	void			*intrhand;
	uint32_t		int_map;	/* sources on this pin */
};

struct liointc_softc {
	struct resource		*mem_res;
	int			mem_rid;
	struct mtx		mtx;
	struct liointc_parent	parents[LIOINTC_NUM_PARENT];
	struct liointc_irqsrc	isrcs[LIOINTC_CHIP_IRQ];
};

/*
 * Core index used both for the core ISR register and for the core bitmap
 * in the route bytes.  FreeBSD renumbers CPUs, so read the hardware id.
 */
static u_int
liointc_coreid(void)
{

	return ((csr_read32(LOONGARCH_CSR_CPUID) & 0x3ff) %
	    LIOINTC_NUM_CORES);
}

static int
liointc_probe(device_t dev)
{

	if (strcmp(device_get_name(dev), "liointc") != 0)
		return (ENXIO);

	/* QEMU and other machines without legacy sources have no LIO_PIC. */
	if (!loongarch_acpi_lio_pic_info(NULL, NULL, NULL, NULL))
		return (ENXIO);

	device_set_desc(dev, "Loongson Legacy I/O Interrupt Controller");
	return (BUS_PROBE_DEFAULT);
}

static int
liointc_intr(void *arg)
{
	struct liointc_parent *par = arg;
	struct liointc_softc *sc = par->sc;
	struct trapframe *tf = curthread->td_intr_frame;
	uint32_t pending;
	int bit;

	/*
	 * A source is only unmasked once a driver has claimed it, so there is
	 * nothing stray to filter out here.
	 */
	pending = bus_read_4(sc->mem_res,
	    LIOINTC_REG_CORE_ISR(liointc_coreid())) & par->int_map;
	while (pending != 0) {
		bit = ffs(pending) - 1;
		pending &= ~(1U << bit);
		(void)intr_isrc_dispatch(&sc->isrcs[bit].isrc, tf);
	}

	return (FILTER_HANDLED);
}

static int
liointc_attach(device_t dev)
{
	struct liointc_softc *sc;
	vm_paddr_t addr;
	uint32_t cascade_map[LIOINTC_NUM_PARENT], pending;
	uint8_t routes[LIOINTC_CHIP_IRQ];
	u_int cascade[LIOINTC_NUM_PARENT], size, i, bit;
	int error, registered;

	sc = device_get_softc(dev);
	sc->mem_rid = 0;
	registered = 0;
	mtx_init(&sc->mtx, "liointc", NULL, MTX_SPIN);
	bzero(routes, sizeof(routes));
	bzero(cascade, sizeof(cascade));
	bzero(cascade_map, sizeof(cascade_map));

	if (!loongarch_acpi_lio_pic_info(&addr, &size, cascade,
	    cascade_map)) {
		device_printf(dev, "no MADT LIO_PIC entry\n");
		error = ENXIO;
		goto fail;
	}
	if (bus_set_resource(dev, SYS_RES_MEMORY, 0, addr, size) != 0) {
		device_printf(dev, "cannot set MMIO resource\n");
		error = ENXIO;
		goto fail;
	}
	sc->mem_res = bus_alloc_resource_any(dev, SYS_RES_MEMORY,
	    &sc->mem_rid, RF_ACTIVE);
	if (sc->mem_res == NULL) {
		device_printf(dev, "cannot allocate memory resource\n");
		error = ENXIO;
		goto fail;
	}

	/* Mask every source and default all of them to level-triggered. */
	bus_write_4(sc->mem_res, LIOINTC_REG_INTENCLR, 0xffffffff);
	bus_write_4(sc->mem_res, LIOINTC_REG_INTEDGE, 0);

	/*
	 * Route each source to its CPUINTC pin and to this core.
	 */
	for (i = 0; i < LIOINTC_NUM_PARENT; i++) {
		if (cascade_map[i] == 0)
			continue;
		if (cascade[i] < IRQ_HWI0 || cascade[i] > IRQ_HWI3) {
			device_printf(dev, "pin %u: bad parent line %u\n", i,
			    cascade[i]);
			error = EINVAL;
			goto fail;
		}
		pending = cascade_map[i];
		while (pending != 0) {
			bit = ffs(pending) - 1;
			pending &= ~(1U << bit);
			routes[bit] = 1U << (cascade[i] - IRQ_HWI0 +
			    LIOINTC_SHIFT_INTx);
		}
	}
	for (i = 0; i < LIOINTC_CHIP_IRQ; i++) {
		routes[i] |= 1U << liointc_coreid();
		bus_write_1(sc->mem_res, LIOINTC_ROUTE_BYTE(i), routes[i]);
	}

	for (i = 0; i < LIOINTC_CHIP_IRQ; i++) {
		sc->isrcs[i].irq = i;
		error = intr_isrc_register(&sc->isrcs[i].isrc, dev, 0,
		    "%s,%u", device_get_nameunit(dev), i);
		if (error != 0) {
			device_printf(dev, "cannot register isrc %u\n", i);
			goto fail;
		}
		registered++;
	}
	if (intr_pic_register(dev, ACPI_LIO_XREF) == NULL) {
		device_printf(dev, "cannot register PIC\n");
		error = ENXIO;
		goto fail;
	}

	/*
	 * Chain each parent pin.  cpuintc_setup_cpu_intr() registers the
	 * filter on the cpuintc ISRC for that HWI line and unmasks it in
	 * ECFG; the HWI lines are PPI so APs unmask them too
	 * (cpuintc_init_secondary).
	 */
	for (i = 0; i < LIOINTC_NUM_PARENT; i++) {
		if (cascade_map[i] == 0)
			continue;
		sc->parents[i].sc = sc;
		sc->parents[i].int_map = cascade_map[i];
		error = cpuintc_setup_cpu_intr(device_get_nameunit(dev),
		    liointc_intr, NULL, &sc->parents[i], cascade[i],
		    INTR_TYPE_MISC | INTR_MPSAFE, &sc->parents[i].intrhand);
		if (error != 0) {
			device_printf(dev, "pin %u: cannot setup HWI%u: %d\n",
			    i, cascade[i] - IRQ_HWI0, error);
			goto fail;
		}
		device_printf(dev, "pin %u: HWI%u, sources %#x\n", i,
		    cascade[i] - IRQ_HWI0, cascade_map[i]);
	}

	return (0);

fail:
	for (i = 0; i < LIOINTC_NUM_PARENT; i++) {
		if (sc->parents[i].intrhand != NULL)
			intr_event_remove_handler(sc->parents[i].intrhand);
	}
	while (registered > 0)
		intr_isrc_deregister(&sc->isrcs[--registered].isrc);
	if (sc->mem_res != NULL)
		bus_release_resource(dev, SYS_RES_MEMORY, sc->mem_rid,
		    sc->mem_res);
	mtx_destroy(&sc->mtx);
	return (error);
}

static int
liointc_map_intr(device_t dev, struct intr_map_data *data,
    struct intr_irqsrc **isrcp)
{
	struct liointc_softc *sc;
	struct intr_map_data_acpi *daa;
	u_int irq;

	sc = device_get_softc(dev);

	if (data->type != INTR_MAP_DATA_ACPI)
		return (ENOTSUP);
	daa = (struct intr_map_data_acpi *)data;
	if (daa->irq < GSI_MIN_CPU_IRQ ||
	    daa->irq >= GSI_MIN_CPU_IRQ + LIOINTC_CHIP_IRQ)
		return (EINVAL);
	irq = daa->irq - GSI_MIN_CPU_IRQ;

	*isrcp = &sc->isrcs[irq].isrc;
	return (0);
}

static void
liointc_enable_intr(device_t dev, struct intr_irqsrc *isrc)
{
	struct liointc_softc *sc = device_get_softc(dev);
	u_int irq = ((struct liointc_irqsrc *)isrc)->irq;

	mtx_lock_spin(&sc->mtx);
	bus_write_4(sc->mem_res, LIOINTC_REG_INTENSET, 1U << irq);
	mtx_unlock_spin(&sc->mtx);
}

static void
liointc_disable_intr(device_t dev, struct intr_irqsrc *isrc)
{
	struct liointc_softc *sc = device_get_softc(dev);
	u_int irq = ((struct liointc_irqsrc *)isrc)->irq;

	mtx_lock_spin(&sc->mtx);
	bus_write_4(sc->mem_res, LIOINTC_REG_INTENCLR, 1U << irq);
	mtx_unlock_spin(&sc->mtx);
}

/*
 * Every source is routed to the boot core; there is no per-source CPU
 * steering (the route bytes carry a single core bitmap).
 */
static int
liointc_bind_intr(device_t dev, struct intr_irqsrc *isrc)
{

	CPU_ZERO(&isrc->isrc_cpu);
	CPU_SET(0, &isrc->isrc_cpu);
	return (0);
}

static int
liointc_setup_intr(device_t dev, struct intr_irqsrc *isrc,
    struct resource *res, struct intr_map_data *data)
{
	struct liointc_softc *sc = device_get_softc(dev);
	struct intr_map_data_acpi *daa;
	u_int irq = ((struct liointc_irqsrc *)isrc)->irq;
	bool edge, pol_low;
	uint32_t val;

	if (data == NULL || data->type != INTR_MAP_DATA_ACPI)
		return (0);
	daa = (struct intr_map_data_acpi *)data;
	edge = daa->trig == INTR_TRIGGER_EDGE;
	pol_low = daa->pol == INTR_POLARITY_LOW;

	mtx_lock_spin(&sc->mtx);
	val = bus_read_4(sc->mem_res, LIOINTC_REG_INTEDGE);
	val = edge ? (val | (1U << irq)) : (val & ~(1U << irq));
	bus_write_4(sc->mem_res, LIOINTC_REG_INTEDGE, val);
	val = bus_read_4(sc->mem_res, LIOINTC_REG_INTPOL);
	val = pol_low ? (val | (1U << irq)) : (val & ~(1U << irq));
	bus_write_4(sc->mem_res, LIOINTC_REG_INTPOL, val);
	mtx_unlock_spin(&sc->mtx);
	return (0);
}

static void
liointc_pre_ithread(device_t dev, struct intr_irqsrc *isrc)
{

	/* Intenclr doubles as the acknowledge for level sources. */
	liointc_disable_intr(dev, isrc);
}

static void
liointc_post_ithread(device_t dev, struct intr_irqsrc *isrc)
{

	liointc_enable_intr(dev, isrc);
}

/*
 * Filter-only handler: pre_ithread never ran, so acknowledge here.  Writing
 * Intenclr clears the latched edge as well as the enable, hence the
 * immediate re-enable.
 */
static void
liointc_post_filter(device_t dev, struct intr_irqsrc *isrc)
{
	struct liointc_softc *sc = device_get_softc(dev);
	u_int irq = ((struct liointc_irqsrc *)isrc)->irq;

	mtx_lock_spin(&sc->mtx);
	bus_write_4(sc->mem_res, LIOINTC_REG_INTENCLR, 1U << irq);
	bus_write_4(sc->mem_res, LIOINTC_REG_INTENSET, 1U << irq);
	mtx_unlock_spin(&sc->mtx);
}

static device_method_t liointc_methods[] = {
	DEVMETHOD(device_probe,		liointc_probe),
	DEVMETHOD(device_attach,	liointc_attach),

	DEVMETHOD(pic_bind_intr,	liointc_bind_intr),
	DEVMETHOD(pic_disable_intr,	liointc_disable_intr),
	DEVMETHOD(pic_enable_intr,	liointc_enable_intr),
	DEVMETHOD(pic_map_intr,		liointc_map_intr),
	DEVMETHOD(pic_setup_intr,	liointc_setup_intr),
	DEVMETHOD(pic_pre_ithread,	liointc_pre_ithread),
	DEVMETHOD(pic_post_ithread,	liointc_post_ithread),
	DEVMETHOD(pic_post_filter,	liointc_post_filter),

	DEVMETHOD_END
};

static driver_t liointc_driver = {
	"liointc",
	liointc_methods,
	sizeof(struct liointc_softc),
};

/* Instantiated directly by nexus on ACPI systems (no FDT node). */
EARLY_DRIVER_MODULE(liointc, nexus, liointc_driver, 0, 0,
    BUS_PASS_INTERRUPT + BUS_PASS_ORDER_MIDDLE);
