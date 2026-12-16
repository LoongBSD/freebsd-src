/*-
 * SPDX-License-Identifier: CDDL 1.0
 *
 * Copyright (c) 2026 BitMOE
 *
 * LoongArch KINST support.  All instructions are 4 bytes and there are no
 * compressed instructions, so the trampoline layout is:
 *     [saved instruction, break 0]
 * The breakpoint after the copied instruction is caught by kinst_invop(),
 * which resumes execution at the instruction following the patchpoint.
 */

#ifndef	_LOONGARCH_KINST_ISA_H_
#define	_LOONGARCH_KINST_ISA_H_

#include <machine/loongarchreg.h>

#define	KINST_PATCHVAL		0x002a0000	/* break 0 */

/* Saved instruction + breakpoint. */
#define	KINST_TRAMP_SIZE	8

typedef uint32_t kinst_patchval_t;

struct kinst_probe_md {
	int	instlen;	/* original instruction length (always 4) */
	bool	emulate;	/* emulate in software */
};

#endif	/* _LOONGARCH_KINST_ISA_H_ */
