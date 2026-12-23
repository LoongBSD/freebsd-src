/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Xiaoqiang Zhao <zhaoxiaoqiang007@gmail.com>
 */

#include <machine/asm.h>

/*
 * int memcmp_std(const void *s1, const void *s2, size_t n)
 */
ENTRY(memcmp_std)
	beqz		$a2, .Lmemcmp_equal
	li.d		$t8, 8
	bltu		$a2, $t8, .Lmemcmp_byte_loop

.Lmemcmp_loop8:
	ld.d		$t0, $a0, 0
	ld.d		$t1, $a1, 0
	bne		$t0, $t1, .Lmemcmp_diff_word
	addi.d		$a0, $a0, 8
	addi.d		$a1, $a1, 8
	addi.d		$a2, $a2, -8
	bgeu		$a2, $t8, .Lmemcmp_loop8
	beqz		$a2, .Lmemcmp_equal

.Lmemcmp_byte_loop:
	ld.bu		$t0, $a0, 0
	ld.bu		$t1, $a1, 0
	bne		$t0, $t1, .Lmemcmp_diff_byte
	addi.d		$a0, $a0, 1
	addi.d		$a1, $a1, 1
	addi.d		$a2, $a2, -1
	bnez		$a2, .Lmemcmp_byte_loop

.Lmemcmp_equal:
	move		$a0, $zero
	jr		$ra

.Lmemcmp_diff_word:
	xor		$t2, $t0, $t1
	ctz.d		$t3, $t2
	andi		$t3, $t3, 0x38
	srl.d		$t0, $t0, $t3
	srl.d		$t1, $t1, $t3
	andi		$t0, $t0, 0xff
	andi		$t1, $t1, 0xff
.Lmemcmp_diff_byte:
	sub.w		$a0, $t0, $t1
	jr		$ra
END(memcmp_std)

#ifdef __loongarch_sx
ENTRY(memcmp_lsx)
	beqz		$a2, .Llsx_memcmp_equal
	li.d		$t8, 16
	bltu		$a2, $t8, .Llsx_memcmp_byte
.Llsx_memcmp_loop16:
	vld		$vr0, $a0, 0
	vld		$vr1, $a1, 0
	vseq.b		$vr2, $vr0, $vr1
	vsetanyeqz.b	$fcc0, $vr2
	bcnez		$fcc0, .Llsx_memcmp_byte
	addi.d		$a0, $a0, 16
	addi.d		$a1, $a1, 16
	addi.d		$a2, $a2, -16
	bgeu		$a2, $t8, .Llsx_memcmp_loop16
	beqz		$a2, .Llsx_memcmp_equal

.Llsx_memcmp_byte:
	ld.bu		$t0, $a0, 0
	ld.bu		$t1, $a1, 0
	bne		$t0, $t1, .Llsx_memcmp_diff
	addi.d		$a0, $a0, 1
	addi.d		$a1, $a1, 1
	addi.d		$a2, $a2, -1
	bnez		$a2, .Llsx_memcmp_byte

.Llsx_memcmp_equal:
	move		$a0, $zero
	jr		$ra

.Llsx_memcmp_diff:
	sub.w		$a0, $t0, $t1
	jr		$ra
END(memcmp_lsx)
#endif

#ifdef __loongarch_asx
ENTRY(memcmp_lasx)
	beqz		$a2, .Llasx_memcmp_equal
	li.d		$t8, 32
	bltu		$a2, $t8, .Llasx_memcmp_lsx
.Llasx_memcmp_loop32:
	xvld		$xr0, $a0, 0
	xvld		$xr1, $a1, 0
	xvseq.b		$xr2, $xr0, $xr1
	xvsetanyeqz.b	$fcc0, $xr2
	bcnez		$fcc0, .Llasx_memcmp_lsx
	addi.d		$a0, $a0, 32
	addi.d		$a1, $a1, 32
	addi.d		$a2, $a2, -32
	bgeu		$a2, $t8, .Llasx_memcmp_loop32
	beqz		$a2, .Llasx_memcmp_equal
.Llasx_memcmp_lsx:
	b		memcmp_lsx

.Llasx_memcmp_equal:
	move		$a0, $zero
	jr		$ra
END(memcmp_lasx)
#endif
