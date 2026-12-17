/*-
 * CDDL HEADER START
 *
 * The contents of this file are subject to the terms of the
 * Common Development and Distribution License, Version 1.0 only
 * (the "License").  You may not use this file except in compliance
 * with the License.
 *
 * You can obtain a copy of the license at usr/src/OPENSOLARIS.LICENSE
 * or http://www.opensolaris.org/os/licensing.
 * See the License for the specific language governing permissions
 * and limitations under the License.
 *
 * When distributing Covered Code, include this CDDL HEADER in each
 * file and include the License file at usr/src/OPENSOLARIS.LICENSE.
 * If applicable, add the following below this CDDL HEADER, with the
 * fields enclosed by brackets "[]" replaced with your own identifying
 * information: Portions Copyright [yyyy] [name of copyright owner]
 *
 * CDDL HEADER END
 */

#include <sys/cdefs.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/dtrace_impl.h>
#include <sys/kernel.h>
#include <sys/stack.h>
#include <sys/pcpu.h>

#include <machine/frame.h>
#include <machine/md_var.h>
#include <machine/stack.h>
#include <machine/db_machdep.h>
#include <machine/trap.h>

#include <vm/vm.h>
#include <vm/vm_param.h>
#include <vm/pmap.h>

#include <sys/kdb.h>

#include <cddl/dev/dtrace/dtrace_cddl.h>

#include "dtrace_isa.h"
#include "regset.h"

#define	MAX_USTACK_DEPTH	2048

uint8_t dtrace_fuword8_nocheck(void *);
uint16_t dtrace_fuword16_nocheck(void *);
uint32_t dtrace_fuword32_nocheck(void *);
uint64_t dtrace_fuword64_nocheck(void *);

void
dtrace_getpcstack(pc_t *pcstack, int pcstack_limit, int aframes,
    uint32_t *intrpc)
{
	struct unwind_state state;
	uintptr_t caller;
	int depth;

	depth = 0;
	caller = solaris_cpu[curcpu].cpu_dtrace_caller;

	if (intrpc != 0)
		pcstack[depth++] = (pc_t)intrpc;

	state.fp = (uintptr_t)__builtin_frame_address(0);
	state.sp = (uintptr_t)__builtin_frame_address(0);
	state.pc = (uintptr_t)dtrace_getpcstack;

	while (depth < pcstack_limit) {
		if (!unwind_frame(curthread, &state))
			break;

		if (!INKERNEL(state.pc) || !kstack_contains(curthread,
		    (vm_offset_t)state.fp, sizeof(uintptr_t)))
			break;

		if (aframes > 0) {
			aframes--;

			/*
			 * fbt_invop() records the return address at probe
			 * time; the unwound frame does not contain it.
			 */
			if (aframes == 0 && caller != 0)
				pcstack[depth++] = caller;
		} else {
			pcstack[depth++] = state.pc;
		}
	}

	for (; depth < pcstack_limit; depth++)
		pcstack[depth] = 0;
}

static int
dtrace_getustack_common(uint64_t *pcstack, int pcstack_limit, uintptr_t pc,
    uintptr_t fp)
{
	volatile uint16_t *flags;
	uintptr_t oldfp;
	int ret;

	oldfp = fp;
	ret = 0;
	flags = (volatile uint16_t *)&cpu_core[curcpu].cpuc_dtrace_flags;

	ASSERT(pcstack == NULL || pcstack_limit > 0);

	while (pc != 0) {
		if (ret++ >= MAX_USTACK_DEPTH) {
			*flags |= CPU_DTRACE_BADSTACK;
			cpu_core[curcpu].cpuc_dtrace_illval = fp;
			break;
		}

		if (pcstack != NULL) {
			*pcstack++ = (uint64_t)pc;
			pcstack_limit--;
			if (pcstack_limit <= 0)
				break;
		}

		if (fp == 0)
			break;

		/* LoongArch frame: fp[-2] = caller fp, fp[-1] = return pc. */
		pc = dtrace_fuword64((void *)(fp - 1 * sizeof(uint64_t)));
		fp = dtrace_fuword64((void *)(fp - 2 * sizeof(uint64_t)));

		if (fp == oldfp) {
			*flags |= CPU_DTRACE_BADSTACK;
			cpu_core[curcpu].cpuc_dtrace_illval = fp;
			break;
		}
		oldfp = fp;
	}

	return (ret);
}

void
dtrace_getupcstack(uint64_t *pcstack, int pcstack_limit)
{
	volatile uint16_t *flags;
	struct trapframe *tf;
	uintptr_t pc, fp;
	proc_t *p;
	int n;

	p = curproc;
	flags = (volatile uint16_t *)&cpu_core[curcpu].cpuc_dtrace_flags;

	if (*flags & CPU_DTRACE_FAULT)
		return;
	if (pcstack_limit <= 0)
		return;

	if (p == NULL || (tf = curthread->td_frame) == NULL)
		goto zero;

	*pcstack++ = (uint64_t)p->p_pid;
	pcstack_limit--;
	if (pcstack_limit <= 0)
		return;

	pc = tf->tf_era;
	fp = tf->tf_fp;

	if (DTRACE_CPUFLAG_ISSET(CPU_DTRACE_ENTRY)) {
		/*
		 * In an entry probe the frame pointer has not been pushed
		 * yet.  Add the current pc and back up to the caller; the
		 * return address is in $ra.
		 */
		*pcstack++ = (uint64_t)pc;
		pcstack_limit--;
		if (pcstack_limit <= 0)
			return;

		pc = tf->tf_ra;
	}

	n = dtrace_getustack_common(pcstack, pcstack_limit, pc, fp);
	ASSERT(n >= 0);
	ASSERT(n <= pcstack_limit);

	pcstack += n;
	pcstack_limit -= n;

zero:
	while (pcstack_limit-- > 0)
		*pcstack++ = 0;
}

int
dtrace_getustackdepth(void)
{
	struct trapframe *tf;
	uintptr_t pc, fp;
	int n = 0;

	if (curproc == NULL || (tf = curthread->td_frame) == NULL)
		return (0);
	if (DTRACE_CPUFLAG_ISSET(CPU_DTRACE_FAULT))
		return (-1);

	pc = tf->tf_era;
	fp = tf->tf_fp;

	if (DTRACE_CPUFLAG_ISSET(CPU_DTRACE_ENTRY)) {
		pc = tf->tf_ra;
		n++;
	}

	n += dtrace_getustack_common(NULL, 0, pc, fp);

	return (n);
}

void
dtrace_getufpstack(uint64_t *pcstack, uint64_t *fpstack, int pcstack_limit)
{
	proc_t *p = curproc;
	struct trapframe *tf;
	volatile uint16_t *flags =
	    (volatile uint16_t *)&cpu_core[curcpu].cpuc_dtrace_flags;
	uintptr_t pc, fp;

	if (*flags & CPU_DTRACE_FAULT)
		return;
	if (pcstack_limit <= 0)
		return;
	if (p == NULL || (tf = curthread->td_frame) == NULL)
		goto zero;

	*pcstack++ = (uint64_t)p->p_pid;
	pcstack_limit--;
	if (pcstack_limit <= 0)
		return;

	pc = tf->tf_era;
	fp = tf->tf_fp;

	if (DTRACE_CPUFLAG_ISSET(CPU_DTRACE_ENTRY)) {
		/* The frame pointer has not been pushed yet. */
		*pcstack++ = (uint64_t)pc;
		*fpstack++ = 0;
		pcstack_limit--;
		if (pcstack_limit <= 0)
			return;
		pc = tf->tf_ra;
	}

	while (pc != 0) {
		*pcstack++ = (uint64_t)pc;
		*fpstack++ = fp;
		pcstack_limit--;
		if (pcstack_limit <= 0 || fp == 0)
			break;

		/* LoongArch frame: fp[-2] = caller fp, fp[-1] = return pc. */
		pc = dtrace_fuword64((void *)(fp - sizeof(uint64_t)));
		fp = dtrace_fuword64((void *)(fp - 2 * sizeof(uint64_t)));

		if (*flags & CPU_DTRACE_FAULT) {
			*flags &= ~CPU_DTRACE_FAULT;
			break;
		}
	}

zero:
	while (pcstack_limit-- > 0)
		*pcstack++ = 0;
}

uint64_t
dtrace_getarg(int arg, int aframes __unused)
{
	struct trapframe *tf;
	uintptr_t p;
	uint64_t val;

	/* Only invop providers can supply arguments here. */
	if ((tf = curthread->t_dtrace_trapframe) == NULL) {
		DTRACE_CPUFLAG_SET(CPU_DTRACE_ILLOP);
		return (0);
	}
	if (arg < 8)
		return (tf->tf_a[arg]);

	p = tf->tf_sp + (arg - 8) * sizeof(uint64_t);
	if ((p & 7) != 0) {
		DTRACE_CPUFLAG_SET(CPU_DTRACE_BADALIGN);
		cpu_core[curcpu].cpuc_dtrace_illval = p;
		return (0);
	}
	if (!kstack_contains(curthread, p, sizeof(uint64_t))) {
		DTRACE_CPUFLAG_SET(CPU_DTRACE_BADADDR);
		cpu_core[curcpu].cpuc_dtrace_illval = p;
		return (0);
	}
	memcpy(&val, (void *)p, sizeof (val));

	return (val);
}

int
dtrace_getstackdepth(int aframes)
{
	struct unwind_state state;
	int depth;
	bool done;

	depth = 1;
	done = false;

	state.fp = (uintptr_t)__builtin_frame_address(0);
	state.sp = state.fp;
	state.pc = (uintptr_t)dtrace_getstackdepth;

	do {
		done = !unwind_frame(curthread, &state);
		if (!INKERNEL(state.pc) || !INKERNEL(state.fp))
			break;
		depth++;
	} while (!done);

	if (depth < aframes)
		return (0);
	return (depth - aframes);
}

ulong_t
dtrace_getreg(struct trapframe *frame, uint_t reg)
{
	switch (reg) {
	case REG_ZERO:
		return (0);
	case REG_RA:
		return (frame->tf_ra);
	case REG_TP:
		return (frame->tf_tp);
	case REG_SP:
		return (frame->tf_sp);
	case REG_A0 ... REG_A7:
		return (frame->tf_a[reg - REG_A0]);
	case REG_T0 ... REG_T8:
		return (frame->tf_t[reg - REG_T0]);
	case REG_R21:
		return (frame->r21);
	case REG_FP:
		return (frame->tf_fp);
	case REG_S0 ... REG_S8:
		return (frame->tf_s[reg - REG_S0]);
	case REG_PC:
		return (frame->tf_era);
	default:
		DTRACE_CPUFLAG_SET(CPU_DTRACE_ILLOP);
		return (0);
	}
	/* NOTREACHED */
}

static int
dtrace_copycheck(uintptr_t uaddr, uintptr_t kaddr, size_t size)
{

	if (uaddr + size > VM_MAXUSER_ADDRESS || uaddr + size < uaddr) {
		DTRACE_CPUFLAG_SET(CPU_DTRACE_BADADDR);
		cpu_core[curcpu].cpuc_dtrace_illval = uaddr;
		return (0);
	}
	return (1);
}

void
dtrace_copyin(uintptr_t uaddr, uintptr_t kaddr, size_t size,
    volatile uint16_t *flags)
{

	if (dtrace_copycheck(uaddr, kaddr, size))
		dtrace_copy(uaddr, kaddr, size);
}

void
dtrace_copyout(uintptr_t kaddr, uintptr_t uaddr, size_t size,
    volatile uint16_t *flags)
{

	if (dtrace_copycheck(uaddr, kaddr, size))
		dtrace_copy(kaddr, uaddr, size);
}

void
dtrace_copyinstr(uintptr_t uaddr, uintptr_t kaddr, size_t size,
    volatile uint16_t *flags)
{

	if (dtrace_copycheck(uaddr, kaddr, size))
		dtrace_copystr(uaddr, kaddr, size, flags);
}

void
dtrace_copyoutstr(uintptr_t kaddr, uintptr_t uaddr, size_t size,
    volatile uint16_t *flags)
{

	if (dtrace_copycheck(uaddr, kaddr, size))
		dtrace_copystr(kaddr, uaddr, size, flags);
}

#define	FUWORD_IMPL(bits)						\
	uint##bits##_t							\
	dtrace_fuword##bits(void *uaddr)				\
	{								\
		if ((uintptr_t)uaddr > VM_MAXUSER_ADDRESS -		\
		    (bits / 8 - 1)) {					\
			DTRACE_CPUFLAG_SET(CPU_DTRACE_BADADDR);		\
			cpu_core[curcpu].cpuc_dtrace_illval =		\
			    (uintptr_t)uaddr;				\
			return (0);					\
		}							\
		return (dtrace_fuword##bits##_nocheck(uaddr));		\
	}

FUWORD_IMPL(8)
FUWORD_IMPL(16)
FUWORD_IMPL(32)
FUWORD_IMPL(64)

#undef FUWORD_IMPL

int
dtrace_match_opcode(uint32_t insn, int match, int mask)
{

	return (((insn ^ match) & mask) == 0);
}

int
dtrace_instr_std_ra_sp(uint32_t **instr)
{

	return (dtrace_match_opcode(**instr, LA_STD_RA_SP_MATCH,
	    LA_STD_RA_SP_MASK));
}

int
dtrace_instr_jirl_ra(uint32_t **instr)
{

	return (dtrace_match_opcode(**instr, LA_JIRL_RA_MATCH,
	    LA_JIRL_RA_MASK));
}

int
dtrace_instr_ret(uint32_t **instr)
{

	return (**instr == LA_INSN_RET);
}

int
dtrace_instr_nop(uint32_t **instr)
{

	return (**instr == LA_INSN_NOP);
}
