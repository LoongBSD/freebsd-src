// SPDX-License-Identifier: CDDL-1.0
/*
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * https://opensource.org/license/CDDL-1.0.
 */

#ifndef _LINUX_SIMD_LOONGARCH_H
#define	_LINUX_SIMD_LOONGARCH_H

#include <sys/types.h>
#include <asm/cpu-features.h>
#include <asm/fpu.h>

/*
 * kernel_fpu_{begin,end}() are GPL-only on upstream Linux LoongArch, so
 * they cannot be used by the CDDL-licensed ZFS module.  Keep the kernel
 * on the generic implementations unless configure found them usable.
 */
#if defined(HAVE_KERNEL_LOONGARCH_FPU) && defined(HAVE_KERNEL_LSX)
#define	kfpu_allowed()		1
#define	kfpu_begin(ctx)		((void) (ctx), kernel_fpu_begin())
#define	kfpu_end(ctx)		((void) (ctx), kernel_fpu_end())
#else
#define	kfpu_allowed()		0
#define	kfpu_begin(ctx)		((void) (ctx))
#define	kfpu_end(ctx)		((void) (ctx))
#endif
#define	kfpu_init()		0
#define	kfpu_fini()		do {} while (0)

static inline boolean_t
zfs_lsx_available(void)
{
#if defined(HAVE_KERNEL_LSX)
	return (cpu_has_lsx && cpu_has_ual);
#else
	return (0);
#endif
}

static inline boolean_t
zfs_lasx_available(void)
{
#if defined(HAVE_KERNEL_LASX)
	return (cpu_has_lasx && cpu_has_ual);
#else
	return (0);
#endif
}

#endif /* _LINUX_SIMD_LOONGARCH_H */
