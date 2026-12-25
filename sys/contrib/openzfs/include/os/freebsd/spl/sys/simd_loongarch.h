/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _FREEBSD_SIMD_LOONGARCH_H
#define	_FREEBSD_SIMD_LOONGARCH_H

#include <sys/types.h>

#include <machine/elf.h>
#include <machine/fpu.h>
#include <machine/md_var.h>
#include <machine/pcb.h>

#ifdef _STANDALONE

#define	kfpu_allowed()		0
#define	kfpu_begin(ctx)		do { (void)(ctx); } while (0)
#define	kfpu_end(ctx)		do { (void)(ctx); } while (0)

#else

#include <sys/proc.h>
#include <sys/systm.h>

#define	kfpu_allowed()		1
#define	kfpu_begin(ctx) do {						\
	(void) (ctx);							\
	if (__predict_false(!is_fpu_kern_thread(0)))			\
		fpu_kern_enter(curthread, NULL, FPU_KERN_NOCTX);	\
} while (0)

#define	kfpu_end(ctx) do {						\
	(void) (ctx);							\
	if (__predict_false(curthread->td_pcb->pcb_fpflags &		\
	    PCB_FP_NOSAVE))						\
		fpu_kern_leave(curthread, NULL);			\
} while (0)

#endif

#define	kfpu_initialize(tsk)	do {} while (0)
#define	kfpu_init()		(0)
#define	kfpu_fini()		do {} while (0)

static inline boolean_t
zfs_lsx_available(void)
{
#ifdef __loongarch_sx
	return ((elf_hwcap & (LA_HWCAP_LSX | LA_HWCAP_UAL)) ==
	    (LA_HWCAP_LSX | LA_HWCAP_UAL));
#else
	return (0);
#endif
}

static inline boolean_t
zfs_lasx_available(void)
{
#ifdef __loongarch_asx
	return ((elf_hwcap & (LA_HWCAP_LASX | LA_HWCAP_UAL)) ==
	    (LA_HWCAP_LASX | LA_HWCAP_UAL));
#else
	return (0);
#endif
}

#endif /* _FREEBSD_SIMD_LOONGARCH_H */
