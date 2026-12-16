/*-
 * SPDX-License-Identifier: CDDL 1.0
 *
 * LoongArch register numbers used by DTrace's REG_* interface.  The values
 * match the ABI register order in <machine/reg.h>: 32 general-purpose
 * registers followed by the exception return address as the PC.
 */

#ifndef	_LOONGARCH_DTRACE_REGSET_H_
#define	_LOONGARCH_DTRACE_REGSET_H_

#define	REG_ZERO	0
#define	REG_RA		1
#define	REG_TP		2
#define	REG_SP		3
#define	REG_A0		4
#define	REG_A1		5
#define	REG_A2		6
#define	REG_A3		7
#define	REG_A4		8
#define	REG_A5		9
#define	REG_A6		10
#define	REG_A7		11
#define	REG_T0		12
#define	REG_T1		13
#define	REG_T2		14
#define	REG_T3		15
#define	REG_T4		16
#define	REG_T5		17
#define	REG_T6		18
#define	REG_T7		19
#define	REG_T8		20
#define	REG_R21		21
#define	REG_FP		22
#define	REG_S0		23
#define	REG_S1		24
#define	REG_S2		25
#define	REG_S3		26
#define	REG_S4		27
#define	REG_S5		28
#define	REG_S6		29
#define	REG_S7		30
#define	REG_S8		31
#define	REG_PC		32

#endif	/* _LOONGARCH_DTRACE_REGSET_H_ */
