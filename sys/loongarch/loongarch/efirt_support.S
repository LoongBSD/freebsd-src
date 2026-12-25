/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/errno.h>

#include <machine/asm.h>

#include "assym.inc"

#define	EFI_FRAME_RA	0
#define	EFI_FRAME_FP	8
#define	EFI_FRAME_TP	16
#define	EFI_FRAME_R21	24
#define	EFI_FRAME_S0	32
#define	EFI_FRAME_S1	40
#define	EFI_FRAME_S2	48
#define	EFI_FRAME_S3	56
#define	EFI_FRAME_S4	64
#define	EFI_FRAME_S5	72
#define	EFI_FRAME_S6	80
#define	EFI_FRAME_S7	88
#define	EFI_FRAME_S8	96
#define	EFI_FRAME_EC	104
#define	EFI_FRAME_PCB	112
#define	EFI_FRAME_SIZE	128

/*
 * int efi_rt_arch_call(struct efirt_callinfo *ec)
 */
ENTRY(efi_rt_arch_call)
	addi.d		$sp, $sp, -EFI_FRAME_SIZE
	st.d		$ra, $sp, EFI_FRAME_RA
	st.d		$fp, $sp, EFI_FRAME_FP
	st.d		$tp, $sp, EFI_FRAME_TP
	st.d		$r21, $sp, EFI_FRAME_R21
	st.d		$s0, $sp, EFI_FRAME_S0
	st.d		$s1, $sp, EFI_FRAME_S1
	st.d		$s2, $sp, EFI_FRAME_S2
	st.d		$s3, $sp, EFI_FRAME_S3
	st.d		$s4, $sp, EFI_FRAME_S4
	st.d		$s5, $sp, EFI_FRAME_S5
	st.d		$s6, $sp, EFI_FRAME_S6
	st.d		$s7, $sp, EFI_FRAME_S7
	st.d		$s8, $sp, EFI_FRAME_S8
	st.d		$a0, $sp, EFI_FRAME_EC
	st.d		$sp, $a0, EC_SP

	ld.d		$t0, $r21, PC_CURPCB
	st.d		$t0, $sp, EFI_FRAME_PCB
	ld.d		$t1, $r21, PC_CURTHREAD
	st.d		$a0, $t1, TD_MD_EFIRT_TMP
	la.pcrel	$t2, _C_LABEL(efi_rt_fault)
	st.d		$t2, $t0, PCB_ONFAULT

	move		$t3, $a0
	ld.d		$t2, $t3, EC_FPTR
	addi.d		$t3, $t3, EC_ARG1
	ld.d		$a0, $t3, 0
	ld.d		$a1, $t3, 8
	ld.d		$a2, $t3, 16
	ld.d		$a3, $t3, 24
	ld.d		$a4, $t3, 32

	jirl		$ra, $t2, 0

	ld.d		$t0, $sp, EFI_FRAME_PCB
	st.d		$zero, $t0, PCB_ONFAULT
	ld.d		$t1, $sp, EFI_FRAME_EC
	st.d		$a0, $t1, EC_EFI_STATUS

	move		$t0, $sp
	ld.d		$s0, $t0, EFI_FRAME_S0
	ld.d		$s1, $t0, EFI_FRAME_S1
	ld.d		$s2, $t0, EFI_FRAME_S2
	ld.d		$s3, $t0, EFI_FRAME_S3
	ld.d		$s4, $t0, EFI_FRAME_S4
	ld.d		$s5, $t0, EFI_FRAME_S5
	ld.d		$s6, $t0, EFI_FRAME_S6
	ld.d		$s7, $t0, EFI_FRAME_S7
	ld.d		$s8, $t0, EFI_FRAME_S8
	ld.d		$fp, $t0, EFI_FRAME_FP
	ld.d		$tp, $t0, EFI_FRAME_TP
	ld.d		$r21, $t0, EFI_FRAME_R21
	ld.d		$ra, $t0, EFI_FRAME_RA
	move		$a0, $zero
	addi.d		$sp, $t0, EFI_FRAME_SIZE
	jr		$ra
END(efi_rt_arch_call)

ENTRY(efi_rt_fault)
	ld.d		$t0, $r21, PC_CURTHREAD
	ld.d		$t0, $t0, TD_MD_EFIRT_TMP
	ld.d		$t0, $t0, EC_SP
	ld.d		$t1, $t0, EFI_FRAME_PCB
	st.d		$zero, $t1, PCB_ONFAULT

	ld.d		$s0, $t0, EFI_FRAME_S0
	ld.d		$s1, $t0, EFI_FRAME_S1
	ld.d		$s2, $t0, EFI_FRAME_S2
	ld.d		$s3, $t0, EFI_FRAME_S3
	ld.d		$s4, $t0, EFI_FRAME_S4
	ld.d		$s5, $t0, EFI_FRAME_S5
	ld.d		$s6, $t0, EFI_FRAME_S6
	ld.d		$s7, $t0, EFI_FRAME_S7
	ld.d		$s8, $t0, EFI_FRAME_S8
	ld.d		$fp, $t0, EFI_FRAME_FP
	ld.d		$tp, $t0, EFI_FRAME_TP
	ld.d		$r21, $t0, EFI_FRAME_R21
	ld.d		$ra, $t0, EFI_FRAME_RA
	li.d		$a0, EFAULT
	addi.d		$sp, $t0, EFI_FRAME_SIZE
	jr		$ra
END(efi_rt_fault)
