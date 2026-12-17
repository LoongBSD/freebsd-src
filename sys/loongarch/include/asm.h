/*-
 * Copyright (c) 2015-2018 Ruslan Bukin <br@bsdpad.com>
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

#ifndef	_MACHINE_ASM_H_
#define	_MACHINE_ASM_H_

#undef __FBSDID
#if !defined(lint) && !defined(STRIP_FBSDID)
#define	__FBSDID(s)	.ident s
#else
#define	__FBSDID(s)	/* nothing */
#endif /* not lint and not STRIP_FBSDID */

#define	_C_LABEL(x)	x

#define	ENTRY(sym)						\
	.text; .globl sym; .type sym,@function; .align 4; sym: .cfi_startproc;
#define	END(sym) .cfi_endproc; .size sym, . - sym

#define	EENTRY(sym)						\
	.globl	sym; sym:
#define	EEND(sym)

#define	WEAK_REFERENCE(sym, alias)				\
	.weak alias;						\
	.set alias,sym

#define	SET_FAULT_HANDLER(handler, tmp)				\
	ld.d	tmp, $r21, PC_CURTHREAD;				\
	ld.d	tmp, tmp, TD_PCB;		/* Load the pcb */	\
	st.d	handler, tmp, PCB_ONFAULT	/* Set the handler */

/*
 * Kernel C is built for the compiler default ISA level: LSX enabled, LASX
 * disabled (see sys/conf/kern.mk), so FP and LSX must be usable whenever
 * kernel code runs -- a compiler generated vector instruction would
 * otherwise take an LSXDIS trap in supervisor mode, which is fatal.  LSXEN
 * is only set where CPUCFG2 reports LSX, so a kernel built for the bare
 * baseline ISA still boots on a CPU without SIMD.  LASXEN is left alone:
 * the kernel never issues LASX, and clearing a bit the user set could lose
 * state the hardware does not keep across an ASXE 0->1 transition.  The
 * EUEN in force when the kernel was entered stays in the trapframe and is
 * restored on the way out, so the user's lazy FP/LSX enabling is
 * unaffected.  Clobbers both temporaries.
 */
#define	SET_KERNEL_EUEN(t0, t1)						\
	li.d	t0, CSR_EUEN_FPEN;					\
	li.w	t1, LOONGARCH_CPUCFG2;					\
	cpucfg	t1, t1;							\
	andi	t1, t1, (1 << 6)	/* CPUCFG2.LSX */;		\
	beqz	t1, 1f;							\
	ori	t0, t0, CSR_EUEN_LSXEN;					\
1:									\
	csrxchg	t0, t0, LOONGARCH_CSR_EUEN

/* do nothing */
#define	ENTER_USER_ACCESS(tmp)

#define	EXIT_USER_ACCESS(tmp)

#endif /* _MACHINE_ASM_H_ */
