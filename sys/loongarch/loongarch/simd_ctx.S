/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Xiaoqiang Zhao <zhaoxiaoqiang007@gmail.com>
 */

#include "assym.inc"

#include <machine/asm.h>
#include <machine/loongarchreg.h>

/*
 * Leaf FP/SIMD save/restore routines called from swtch.S and exception.S.
 * The object pointer is passed in $t3 and the return address in $t4; only
 * $t0, $t1, $t2 and $t5 are clobbered and the stack is never touched.
 *
 * pcb_vregs and pcb_kvregs use 32-byte slots, tf_kfp uses TF_KFP_STRIDE.
 * The scalar, LSX and LASX cases differ only in the instruction: fst.d, vst
 * or xvst.  Which one is live is decided by CSR.EUEN, since the kernel may
 * have been built for a wider ISA than the CPU actually has.
 */

.macro	VREGS_OP op, pfx, base, off, stride
	.irp i, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
	\op	$\pfx\i, \base, (\off + \i * \stride)
	.endr
	.irp i, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
	\op	$\pfx\i, \base, (\off + \i * \stride)
	.endr
.endm

.macro	KVREGS_OP op, pfx, base
	.irp i, 24, 25, 26, 27, 28, 29, 30, 31
	\op	$\pfx\i, \base, (PCB_KVREGS + (\i - 24) * 32)
	.endr
.endm

/* Pack fcc0-fcc7 into bits 0-63 of reg, and unpack them again. */
.macro	FCC_PACK reg
	movcf2gr	$t2, $fcc0
	move		\reg, $t2
	.irp i, 1, 2, 3, 4, 5, 6, 7
	movcf2gr	$t2, $fcc\i
	bstrins.d	\reg, $t2, ((\i) * 8 + 7), ((\i) * 8)
	.endr
.endm

.macro	FCC_UNPACK reg
	.irp i, 0, 1, 2, 3, 4, 5, 6, 7
	bstrpick.d	$t2, \reg, ((\i) * 8 + 7), ((\i) * 8)
	movgr2cf	$fcc\i, $t2
	.endr
.endm

.macro	VREGS_DISPATCH bits, base, off, stride, sop, lop, xop
	andi	$t0, \bits, LA_CSR_EUEN_ASXE
	bnez	$t0, 3f
	andi	$t0, \bits, LA_CSR_EUEN_SXE
	bnez	$t0, 2f
	VREGS_OP \sop, f, \base, \off, \stride
	b	4f
2:
	VREGS_OP \lop, vr, \base, \off, \stride
	b	4f
3:
	VREGS_OP \xop, xr, \base, \off, \stride
4:
.endm

.macro	KVREGS_DISPATCH bits, base, sop, lop, xop
	andi	$t0, \bits, LA_CSR_EUEN_ASXE
	bnez	$t0, 3f
	andi	$t0, \bits, LA_CSR_EUEN_SXE
	bnez	$t0, 2f
	KVREGS_OP \sop, f, \base
	b	4f
2:
	KVREGS_OP \lop, vr, \base
	b	4f
3:
	KVREGS_OP \xop, xr, \base
4:
.endm

/*
 * Save the live user FP/LSX/LASX state selected by CSR.EUEN into the pcb.
 * Runs on user trap entry, before EUEN leaves the user setting.
 */
ENTRY(la_user_fpe_save)
	la.pcrel	$t0, _C_LABEL(la_euen_mask)
	ld.d	$t0, $t0, 0
	csrrd	$t1, LA_CSR_EUEN
	and	$t1, $t1, $t0
	andi	$t0, $t1, LA_CSR_EUEN_FPE
	beqz	$t0, 99f

	movfcsr2gr	$t0, $fcsr0
	st.d	$t0, $t3, PCB_FCSR0
	FCC_PACK	$t0
	st.d	$t0, $t3, PCB_FCC

	/* The kernel runs with the default FCSR0; it is restored above. */
	movgr2fcsr	$fcsr0, $zero

	VREGS_DISPATCH	$t1, $t3, PCB_VREGS, 32, fst.d, vst, xvst
99:
	jr	$t4
END(la_user_fpe_save)

/*
 * Restore the user FP/LSX/LASX state selected by pcb_fpflags and program
 * CSR.EUEN accordingly.  Runs on the way back to user mode.
 */
ENTRY(la_user_fpe_load)
	la.pcrel	$t0, _C_LABEL(la_euen_mask)
	ld.d	$t0, $t0, 0
	ld.d	$t1, $t3, PCB_FPFLAGS
	and	$t1, $t1, $t0
	csrrd	$t0, LA_CSR_EUEN
	li.d	$t2, (LA_CSR_EUEN_FPE | LA_CSR_EUEN_SXE | LA_CSR_EUEN_ASXE)
	and	$t5, $t0, $t2
	beq	$t5, $t1, 90f
	andn	$t0, $t0, $t2
	or	$t0, $t0, $t1
	csrwr	$t0, LA_CSR_EUEN
90:
	beqz	$t1, 99f

	ld.d	$t0, $t3, PCB_FCSR0
	movgr2fcsr	$fcsr0, $t0
	ld.d	$t0, $t3, PCB_FCC
	FCC_UNPACK	$t0

	VREGS_DISPATCH	$t1, $t3, PCB_VREGS, 32, fld.d, vld, xvld
99:
	jr	$t4
END(la_user_fpe_load)

/*
 * Kernel callee-saved FP/SIMD registers (fs0-fs7, the low halves of
 * vr24-vr31, or all of xr24-xr31) across context switches.
 */
ENTRY(la_kernel_fpe_save)
	csrrd	$t1, LA_CSR_EUEN
	KVREGS_DISPATCH	$t1, $t3, fst.d, vst, xvst
	jr	$t4
END(la_kernel_fpe_save)

ENTRY(la_kernel_fpe_load)
	csrrd	$t1, LA_CSR_EUEN
	KVREGS_DISPATCH	$t1, $t3, fld.d, vld, xvld
	jr	$t4
END(la_kernel_fpe_load)

/*
 * Live kernel FP/SIMD state around a supervisor trap.  The slot stride is
 * TF_KFP_STRIDE since the trapframe is sized for the kernel's own ISA.
 */
ENTRY(la_kernel_trap_save)
	movfcsr2gr	$t0, $fcsr0
	st.d	$t0, $t3, TF_KFCSR0
	FCC_PACK	$t0
	st.d	$t0, $t3, TF_KFCC

	/* Start the handler with a clean FCSR0; restored on trap exit. */
	movgr2fcsr	$fcsr0, $zero

	csrrd	$t1, LA_CSR_EUEN
	VREGS_DISPATCH	$t1, $t3, TF_KFP, TF_KFP_STRIDE, fst.d, vst, xvst
	jr	$t4
END(la_kernel_trap_save)

ENTRY(la_kernel_trap_restore)
	ld.d	$t0, $t3, TF_KFCSR0
	movgr2fcsr	$fcsr0, $t0
	ld.d	$t0, $t3, TF_KFCC
	FCC_UNPACK	$t0

	csrrd	$t1, LA_CSR_EUEN
	VREGS_DISPATCH	$t1, $t3, TF_KFP, TF_KFP_STRIDE, fld.d, vld, xvld
	jr	$t4
END(la_kernel_trap_restore)
