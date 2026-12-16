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

#define	_ASM
#define	_LOCORE

#include <sys/cpuvar_defs.h>
#include <sys/dtrace.h>

#include <machine/asm.h>
#include <machine/loongarchreg.h>

#include "assym.inc"

/*
 * DTrace runs with interrupts disabled; LoongArch is coherent for normal
 * stores, so the memory barriers have nothing to do.
 */
ENTRY(dtrace_membar_producer)
	jirl	$zero, $ra, 0
END(dtrace_membar_producer)

ENTRY(dtrace_membar_consumer)
	jirl	$zero, $ra, 0
END(dtrace_membar_consumer)

/*
 * dtrace_icookie_t dtrace_interrupt_disable(void)
 * Return the old value of CRMD.IE.  csrxchg with mask=CSR_CRMD_IE and a
 * zero data operand clears IE; the returned value is the previous CRMD.
 */
ENTRY(dtrace_interrupt_disable)
	li.d	$a1, CSR_CRMD_IE
	li.d	$a0, 0
	csrxchg	$a0, $a1, LOONGARCH_CSR_CRMD
	and	$a0, $a0, $a1
	jirl	$zero, $ra, 0
END(dtrace_interrupt_disable)

/*
 * void dtrace_interrupt_enable(dtrace_icookie_t cookie)
 * The cookie is the old IE bit.  csrxchg writes only that bit; ORing with
 * the mask keeps $a0 nonzero (csrxchg forbids $r0 as the data operand).
 */
ENTRY(dtrace_interrupt_enable)
	li.d	$a1, CSR_CRMD_IE
	or	$a0, $a0, $a1
	csrxchg	$a0, $a1, LOONGARCH_CSR_CRMD
	jirl	$zero, $ra, 0
END(dtrace_interrupt_enable)

/*
 * User-space fetch helpers.  The caller (dtrace_fuwordNN) has already
 * ranged-checked the address.  The onfault slot makes a bad address return
 * zero rather than escaping as a fault outside probe context; a fault in
 * no-fault mode is handled by dtrace_trap().
 */
#define	DT_FUWORD(name, load)				\
	ENTRY(name)					\
	la.pcrel	$a6, _C_LABEL(dt_fuword_fault);		\
	SET_FAULT_HANDLER($a6, $a1);			\
	load	$a0, $a0, 0;				\
	SET_FAULT_HANDLER($zero, $a1);			\
	jirl	$zero, $ra, 0;				\
	END(name)

DT_FUWORD(dtrace_fuword8_nocheck, ld.bu)
DT_FUWORD(dtrace_fuword16_nocheck, ld.hu)
DT_FUWORD(dtrace_fuword32_nocheck, ld.w)
DT_FUWORD(dtrace_fuword64_nocheck, ld.d)

dt_fuword_fault:
	SET_FAULT_HANDLER($zero, $a1)
	li.d	$a0, 0
	jirl	$zero, $ra, 0

/*
 * void dtrace_copy(uintptr_t uaddr, uintptr_t kaddr, size_t size)
 */
ENTRY(dtrace_copy)
	beqz	$a2, 2f
	la.pcrel	$a6, _C_LABEL(dt_copy_fault)
	SET_FAULT_HANDLER($a6, $a3)
1:
	ld.bu	$a4, $a0, 0
	st.b	$a4, $a1, 0
	addi.d	$a0, $a0, 1
	addi.d	$a1, $a1, 1
	addi.d	$a2, $a2, -1
	bnez	$a2, 1b
	SET_FAULT_HANDLER($zero, $a3)
2:
	jirl	$zero, $ra, 0
END(dtrace_copy)

/*
 * void dtrace_copystr(uintptr_t uaddr, uintptr_t kaddr, size_t size,
 *     volatile uint16_t *flags)
 */
ENTRY(dtrace_copystr)
	beqz	$a2, 3f
	la.pcrel	$a6, _C_LABEL(dt_copy_fault)
	SET_FAULT_HANDLER($a6, $a4)
1:
	ld.bu	$a5, $a0, 0
	st.b	$a5, $a1, 0
	addi.d	$a0, $a0, 1
	addi.d	$a1, $a1, 1
	beqz	$a5, 2f
	addi.d	$a2, $a2, -1
	bnez	$a2, 1b
2:
	SET_FAULT_HANDLER($zero, $a4)
3:
	jirl	$zero, $ra, 0
END(dtrace_copystr)

dt_copy_fault:
	SET_FAULT_HANDLER($zero, $a3)
	li.d	$a0, 0
	jirl	$zero, $ra, 0

/*
 * uintptr_t dtrace_caller(int aframes)
 */
ENTRY(dtrace_caller)
	li.d	$a0, -1
	jirl	$zero, $ra, 0
END(dtrace_caller)

/*
 * uint32_t dtrace_cas32(uint32_t *target, uint32_t cmp, uint32_t new)
 * LoongArch sc.w writes back the value in the destination register on
 * success and sets it to zero on failure; the loaded value is kept in $a3.
 */
ENTRY(dtrace_cas32)
1:
	ll.w	$a3, $a0, 0
	bne	$a3, $a1, 2f
	move	$a4, $a2
	sc.w	$a4, $a0, 0
	beqz	$a4, 1b
2:
	move	$a0, $a3
	jirl	$zero, $ra, 0
END(dtrace_cas32)

/*
 * void * dtrace_casptr(volatile void *target, volatile void *cmp,
 *     volatile void *new)
 */
ENTRY(dtrace_casptr)
1:
	ll.d	$a3, $a0, 0
	bne	$a3, $a1, 2f
	move	$a4, $a2
	sc.d	$a4, $a0, 0
	beqz	$a4, 1b
2:
	move	$a0, $a3
	jirl	$zero, $ra, 0
END(dtrace_casptr)
