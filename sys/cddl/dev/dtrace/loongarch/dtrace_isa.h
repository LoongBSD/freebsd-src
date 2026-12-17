/*-
 * SPDX-License-Identifier: CDDL 1.0
 *
 * LoongArch instruction encodings shared between the DTrace ISA layer,
 * the trap emulation in dtrace_subr.c and the FBT provider.
 *
 * Register fields: rd = bits[4:0], rj = bits[9:5].
 */

#ifndef	_LOONGARCH_DTRACE_ISA_H_
#define	_LOONGARCH_DTRACE_ISA_H_

#define	LA_INSN_NOP		0x03400000	/* andi $zero, $zero, 0 */
#define	LA_INSN_RET		0x4c000020	/* jirl $zero, $ra, 0 */
#define	LA_INSN_BREAK		0x002a0000	/* break 0 */

/* st.d $rd, $rj, imm: opcode 0x29c00000, imm is the signed
 * bits[21:10] byte offset.  rd = bits[4:0], rj = bits[9:5]. */
#define	LA_STD_MASK		0xffc00000
#define	LA_STD_D		0x29c00000
#define	LA_STD_RA_SP_MASK	0xffc003ff	/* opcode + rj=$sp + rd=$ra */
#define	LA_STD_RA_SP_MATCH	0x29c00061	/* st.d $ra, $sp, imm */

/* jirl with rd = $ra: a function call. */
#define	LA_JIRL_RA_MASK		0xfc00041f
#define	LA_JIRL_RA_MATCH	0x4c000020

/* Extract the sign-extended 12-bit immediate of a st.d/ld.d. */
#define	LA_STD_IMM(insn)	({				\
	int64_t _imm = ((insn) >> 10) & 0xfff;			\
	if (_imm & 0x800)					\
		_imm |= -0x1000;					\
	_imm;							\
})

#endif	/* _LOONGARCH_DTRACE_ISA_H_ */
