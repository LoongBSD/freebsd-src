/*-
 * Copyright (c) 2015-2017 Ruslan Bukin <br@bsdpad.com>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include "assym.inc"
#include "opt_sched.h"

#include <machine/param.h>
#include <machine/asm.h>
#include <machine/loongarchreg.h>
#include <machine/pte.h>

#define RSIZE 8

.macro	strel_mb
	dbar	0x12
.endm

.macro	ldacq_mb
	dbar	0x14
.endm

.macro	CALL_KFPE_SAVE pcb
	move	$t3, \pcb
	la.pcrel $t2, _C_LABEL(la_kernel_fpe_save)
	jirl	$t4, $t2, 0
.endm

.macro	CALL_KFPE_LOAD pcb
	move	$t3, \pcb
	la.pcrel $t2, _C_LABEL(la_kernel_fpe_load)
	jirl	$t4, $t2, 0
.endm

/*
 * void cpu_throw(struct thread *old __unused, struct thread *new)
 */
ENTRY(cpu_throw)
	/* Activate the new thread's pmap. */
	move	$s0, $a1
	move	$a0, $a1
	bl	_C_LABEL(pmap_activate_sw)
	move	$a0, $s0

	/* Store the new curthread */
	st.d	$a0, $r21, PC_CURTHREAD
	/* And the new pcb */
	ld.d	$a3, $a0, TD_PCB
	st.d	$a3, $r21, PC_CURPCB
	CALL_KFPE_LOAD $a3

	/* s[0-8] */
	ld.d	$s0, $a3, (PCB_S + 0 * 8)
	ld.d	$s1, $a3, (PCB_S + 1 * 8)
	ld.d	$s2, $a3, (PCB_S + 2 * 8)
	ld.d	$s3, $a3, (PCB_S + 3 * 8)
	ld.d	$s4, $a3, (PCB_S + 4 * 8)
	ld.d	$s5, $a3, (PCB_S + 5 * 8)
	ld.d	$s6, $a3, (PCB_S + 6 * 8)
	ld.d	$s7, $a3, (PCB_S + 7 * 8)
	ld.d	$s8, $a3, (PCB_S + 8 * 8)

	/* Load registers */
	ld.d	$ra, $a3, PCB_RA
	ld.d	$fp, $a3, PCB_FP
	ld.d	$tp, $a3, PCB_TP
	ld.d	$sp, $a3, PCB_SP

	jr	$ra
END(cpu_throw)

/*
 * void cpu_switch(struct thread *old, struct thread *new, struct mtx *mtx)
 *
 * a0 = old
 * a1 = new
 * a2 = mtx
 */
ENTRY(cpu_switch)
	/* Save the old context. */
	ld.d	$a3, $a0, TD_PCB

	/* Store ra, sp, fp and the callee-saved registers */
	st.d	$ra, $a3, PCB_RA
	st.d	$sp, $a3, PCB_SP
        st.d    $tp, $a3, PCB_TP
	st.d	$fp, $a3, PCB_FP

	/* s[0-8] */
	st.d	$s0, $a3, (PCB_S + 0 * 8)
	st.d	$s1, $a3, (PCB_S + 1 * 8)
	st.d	$s2, $a3, (PCB_S + 2 * 8)
	st.d	$s3, $a3, (PCB_S + 3 * 8)
	st.d	$s4, $a3, (PCB_S + 4 * 8)
	st.d	$s5, $a3, (PCB_S + 5 * 8)
	st.d	$s6, $a3, (PCB_S + 6 * 8)
	st.d	$s7, $a3, (PCB_S + 7 * 8)
	st.d	$s8, $a3, (PCB_S + 8 * 8)

	/*
	 * Save outgoing thread's kernel-side callee-saved FP/SIMD state.
	 * The user FP/SIMD state already lives in pcb_vregs since the last
	 * user->kernel trap entry.
	 */
	CALL_KFPE_SAVE $a3

	/* Activate the new thread's pmap */
	move	$s0, $a0
	move	$s1, $a1
	move	$s2, $a2
	move	$a0, $a1
	bl	_C_LABEL(pmap_activate_sw)
	move	$a1, $s1

	/* Release the old thread */
	strel_mb
	st.d	$s2, $s0, TD_LOCK
#if defined(SCHED_ULE) && defined(SMP)
	/* Spin if TD_LOCK points to a blocked_lock */
	la.pcrel	$s2, _C_LABEL(blocked_lock)
1:
	ld.d	$t0, $a1, TD_LOCK
	beq	$t0, $s2, 1b
	ldacq_mb
#endif

	/* Store the new curthread */
	st.d	$a1, $r21, PC_CURTHREAD
	/* And the new pcb */
	ld.d	$a3, $a1, TD_PCB
	st.d	$a3, $r21, PC_CURPCB
	CALL_KFPE_LOAD $a3

	/*
	 * Restore the saved context.
	 */

	/* s[0-8] */
	ld.d	$s0, $a3, (PCB_S + 0 * 8)
	ld.d	$s1, $a3, (PCB_S + 1 * 8)
	ld.d	$s2, $a3, (PCB_S + 2 * 8)
	ld.d	$s3, $a3, (PCB_S + 3 * 8)
	ld.d	$s4, $a3, (PCB_S + 4 * 8)
	ld.d	$s5, $a3, (PCB_S + 5 * 8)
	ld.d	$s6, $a3, (PCB_S + 6 * 8)
	ld.d	$s7, $a3, (PCB_S + 7 * 8)
	ld.d	$s8, $a3, (PCB_S + 8 * 8)

	/* Restore the registers */
	ld.d	$ra, $a3, PCB_RA
	ld.d	$fp, $a3, PCB_FP
	ld.d	$tp, $a3, PCB_TP
	ld.d	$sp, $a3, PCB_SP
	jr	$ra
END(cpu_switch)

/*
 * fork_exit(void (*callout)(void *, struct trapframe *), void *arg,
 *  struct trapframe *frame)
 */

ENTRY(fork_trampoline)

	move	$a0, $s0
	move	$a1, $s1
	move	$a2, $sp
	bl	_C_LABEL(fork_exit)

	/*
	 * Disable interrupts IMMEDIATELY after fork_exit returns, before any
	 * register restore.
	 */
	li.d	$t0, 1
	li.d	$t1, LA_CSR_CRMD_IE
	csrxchg	$t0, $t1, LA_CSR_CRMD

	/* Restore exception program counter */
	ld.d	$t0, $sp, TF_ERA
	csrwr	$t0, LA_CSR_ERA

	/* Restore PRMD */
	ld.d	$t0, $sp, TF_PRMD
	csrwr	$t0, LA_CSR_PRMD

	/*
	 * Restore the child's user FP/SIMD state and EUEN.  This also
	 * programs EUEN back to the user's lazy-enable state before ertn.
	 */
	ld.d	$t3, $r21, PC_CURPCB
	la.pcrel $t2, _C_LABEL(la_user_fpe_load)
	jirl	$t4, $t2, 0

	/* Restore the registers */
	/* t0 and t1 will be used later */
	ld.d	$t2, $sp, (TF_T + 2 * RSIZE)
	ld.d	$t3, $sp, (TF_T + 3 * RSIZE)
	ld.d	$t4, $sp, (TF_T + 4 * RSIZE)
	ld.d	$t5, $sp, (TF_T + 5 * RSIZE)
	ld.d	$t6, $sp, (TF_T + 6 * RSIZE)
	ld.d	$t7, $sp, (TF_T + 7 * RSIZE)
	ld.d	$t8, $sp, (TF_T + 8 * RSIZE)

	ld.d	$s0, $sp, (TF_S + 0 * RSIZE)
	ld.d	$s1, $sp, (TF_S + 1 * RSIZE)
	ld.d	$s2, $sp, (TF_S + 2 * RSIZE)
	ld.d	$s3, $sp, (TF_S + 3 * RSIZE)
	ld.d	$s4, $sp, (TF_S + 4 * RSIZE)
	ld.d	$s5, $sp, (TF_S + 5 * RSIZE)
	ld.d	$s6, $sp, (TF_S + 6 * RSIZE)
	ld.d	$s7, $sp, (TF_S + 7 * RSIZE)
	ld.d	$s8, $sp, (TF_S + 8 * RSIZE)

	ld.d	$a0, $sp, (TF_A + 0 * RSIZE)
	ld.d	$a1, $sp, (TF_A + 1 * RSIZE)
	ld.d	$a2, $sp, (TF_A + 2 * RSIZE)
	ld.d	$a3, $sp, (TF_A + 3 * RSIZE)
	ld.d	$a4, $sp, (TF_A + 4 * RSIZE)
	ld.d	$a5, $sp, (TF_A + 5 * RSIZE)
	ld.d	$a6, $sp, (TF_A + 6 * RSIZE)
	ld.d	$a7, $sp, (TF_A + 7 * RSIZE)

	addi.d	$t0, $sp, TF_SIZE
	/* Save kernel stack so we can use it doing a user trap */
	st.d	$t0, $r21, PC_KERNEL_SP

	/* Fixup t0, t1. */
	ld.d	$t0, $sp, (TF_T + 0 * RSIZE)
	ld.d	$t1, $sp, (TF_T + 1 * RSIZE)

	/* Load user ra */
	ld.d	$ra, $sp, TF_RA

	/* Restore user tp, fp, r21 from trapframe */
	ld.d	$tp, $sp, TF_TP
	ld.d	$fp, $sp, TF_R22
	ld.d	$r21, $sp, TF_R21

	/* Load user stack */
	ld.d	$sp, $sp, TF_SP

	ertn
END(fork_trampoline)

ENTRY(savectx)
	/* Store ra, sp tp, fp and the callee-saved registers */
	st.d	$ra, $a0, (PCB_RA)
	st.d	$sp, $a0, (PCB_SP)
	st.d	$tp, $a0, (PCB_TP)
	st.d	$fp, $a0, (PCB_FP)

	/* s[0-8] */
	st.d	$s0, $a0, (PCB_S + 0 * RSIZE)
	st.d	$s1, $a0, (PCB_S + 1 * RSIZE)
	st.d	$s2, $a0, (PCB_S + 2 * RSIZE)
	st.d	$s3, $a0, (PCB_S + 3 * RSIZE)
	st.d	$s4, $a0, (PCB_S + 4 * RSIZE)
	st.d	$s5, $a0, (PCB_S + 5 * RSIZE)
	st.d	$s6, $a0, (PCB_S + 6 * RSIZE)
	st.d	$s7, $a0, (PCB_S + 7 * RSIZE)
	st.d	$s8, $a0, (PCB_S + 8 * RSIZE)

	/* Save this CPU's kernel-side callee-saved FP/SIMD state. */
	CALL_KFPE_SAVE $a0
	jr	$ra
END(savectx)
