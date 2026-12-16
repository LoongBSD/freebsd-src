/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 BitMOE
 *
 * LoongArch SDT static tracepoint patching.  The assembly stub emitted by
 * <sys/sdt.h> is a nop; when enabled we overwrite it with a "b" (26-bit
 * relative branch) to the probe target.  The displacement is a signed
 * 26-bit value scaled by 4, giving a +/-128MB range.
 */

#include <sys/cdefs.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/sdt.h>

#include <machine/loongarchreg.h>
#include <machine/cpufunc.h>

#define	LA_B_INSN		0x50000000
#define	LA_B_OFFSET_MASK	0x03ffffff
#define	LA_B_RANGE		(1 << 27)	/* 26 bits, scaled by 4 */

bool
sdt_tracepoint_valid(uintptr_t patchpoint, uintptr_t target)
{
	int64_t offset;

	if (patchpoint == target ||
	    (patchpoint & (INSN_SIZE - 1)) != 0 ||
	    (target & (INSN_SIZE - 1)) != 0)
		return (false);
	offset = (int64_t)target - (int64_t)patchpoint;
	if (offset < -LA_B_RANGE || offset >= LA_B_RANGE)
		return (false);
	return (true);
}

void
sdt_tracepoint_patch(uintptr_t patchpoint, uintptr_t target)
{
	int64_t offset;
	uint32_t instr;

	KASSERT(sdt_tracepoint_valid(patchpoint, target),
	    ("%s: invalid tracepoint %#lx -> %#lx",
	    __func__, patchpoint, target));

	offset = (int64_t)target - (int64_t)patchpoint;
	{
		uint32_t imm = (uint32_t)(offset >> 2) & LA_B_OFFSET_MASK;
		/* b splits imm: bits[25:10]=imm[15:0], bits[9:0]=imm[25:16]. */
		instr = LA_B_INSN | ((imm & 0xffff) << 10) | ((imm >> 16) & 0x3ff);
	}
	memcpy((void *)patchpoint, &instr, sizeof(instr));
	flush_icache();
}

void
sdt_tracepoint_restore(uintptr_t patchpoint)
{
	uint32_t instr;

	/* andi $zero, $zero, 0 -- the assembler's "nop" */
	instr = 0x03400000;
	memcpy((void *)patchpoint, &instr, sizeof(instr));
	flush_icache();
}
