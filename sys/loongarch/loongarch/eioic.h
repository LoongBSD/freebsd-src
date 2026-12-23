/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2024 Xiaoqiang Zhao <zhaoxiaoqiang007@gmail.com>
 *
 * Shared definitions for the EIOINTC driver, used by child PICs
 * (PCH-PIC, PCH-MSI) that need to reference EIOINTC ISRCs directly.
 */

#ifndef	_LOONGARCH_EIOIC_H_
#define	_LOONGARCH_EIOIC_H_

#include <sys/bus.h>
#include <sys/interrupt.h>
#include <sys/mutex.h>
#include <sys/types.h>

#define	EIOINTC_MAX_IRQS	256
#define	EIOINTC_MAX_IP		4	/* CPU pins HWI0..HWI3 */
#define	EIOINTC_IP_ALL		EIOINTC_MAX_IP	/* filter serves every pin */

struct eioic_irqsrc {
	struct intr_irqsrc	isrc;
	u_int			vec;
	struct intr_irqsrc	*child; /* pch_pic ISRC for INTx vectors;
					 * NULL for MSI */
};

struct eioic_softc;

/* Per-CPU-pin state handed to the cpuic filter. */
struct eioic_ip {
	struct eioic_softc	*sc;
	u_int			reg;	/* ISR register 0..3 this pin serves */
};

struct eioic_softc {
	device_t		dev;
	void			*intrhand[EIOINTC_MAX_IP];
	struct eioic_ip	ips[EIOINTC_MAX_IP];
	struct eioic_irqsrc	isrcs[EIOINTC_MAX_IRQS];
	u_int			vec_count;
	u_int			nip;		/* pins in use: 1 or 4 */
	u_int			hwi_base;	/* first HWI line used */
	struct mtx		mtx;
	uint32_t		enabled[8];
	uint16_t		nodes;
	bool			cpu_encode;
};

/*
 * Look up the EIOINTC softc (NULL until the eioic driver has attached).
 * Used by child PICs (PCH-PIC) that reference EIOINTC ISRCs, and by AP init.
 */
struct eioic_softc *eioic_get_softc(void);
int eiointc_bind_vector(device_t, u_int, struct intr_irqsrc *);

#endif /* !_LOONGARCH_EIOIC_H_ */
