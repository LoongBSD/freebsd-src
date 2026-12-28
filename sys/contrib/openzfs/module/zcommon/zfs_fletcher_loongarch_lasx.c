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

#include <sys/isa_defs.h>
#include <sys/types.h>

#if defined(__loongarch__) && HAVE_SIMD(LASX)

#include <lasxintrin.h>

#include <sys/simd.h>
#include <sys/spa_checksum.h>
#include <sys/string.h>
#include <zfs_fletcher.h>

static void
fletcher_4_loongarch_lasx_init(fletcher_4_ctx_t *ctx)
{

	memset(ctx->loongarch_lasx, 0,
	    4 * sizeof (zfs_fletcher_loongarch_lasx_t));
}

static void
fletcher_4_loongarch_lasx_fini(fletcher_4_ctx_t *ctx, zio_cksum_t *zcp)
{
	const zfs_fletcher_loongarch_lasx_t *c = ctx->loongarch_lasx;
	uint64_t A, B, C, D;

	A = c[0].v[0] + c[0].v[1] + c[0].v[2] + c[0].v[3];
	B = 0 - c[0].v[1] - 2 * c[0].v[2] - 3 * c[0].v[3] +
	    4 * c[1].v[0] + 4 * c[1].v[1] + 4 * c[1].v[2] +
	    4 * c[1].v[3];
	C = c[0].v[2] + 3 * c[0].v[3] - 6 * c[1].v[0] -
	    10 * c[1].v[1] - 14 * c[1].v[2] - 18 * c[1].v[3] +
	    16 * c[2].v[0] + 16 * c[2].v[1] + 16 * c[2].v[2] +
	    16 * c[2].v[3];
	D = 0 - c[0].v[3] + 4 * c[1].v[0] + 10 * c[1].v[1] +
	    20 * c[1].v[2] + 34 * c[1].v[3] - 48 * c[2].v[0] -
	    64 * c[2].v[1] - 80 * c[2].v[2] - 96 * c[2].v[3] +
	    64 * c[3].v[0] + 64 * c[3].v[1] + 64 * c[3].v[2] +
	    64 * c[3].v[3];

	ZIO_SET_CHECKSUM(zcp, A, B, C, D);
}

static void
fletcher_4_loongarch_lasx_update(fletcher_4_ctx_t *ctx, const void *buf,
    uint64_t size, boolean_t byteswap)
{
	const unsigned char *p = buf;
	const unsigned char *end = p + size;
	__m256i acc0, acc1, acc2, acc3;

	acc0 = __lasx_xvld(&ctx->loongarch_lasx[0], 0);
	acc1 = __lasx_xvld(&ctx->loongarch_lasx[1], 0);
	acc2 = __lasx_xvld(&ctx->loongarch_lasx[2], 0);
	acc3 = __lasx_xvld(&ctx->loongarch_lasx[3], 0);

	for (; p < end; p += 32) {
		__m256i src, lo, hi;

		src = __lasx_xvld(p, 0);
		if (byteswap)
			src = __lasx_xvshuf4i_b(src, 0x1b);
		/* xvsllwil widens the low half of each 128-bit lane. */
		lo = __lasx_xvsllwil_du_wu(__lasx_xvpermi_d(src, 0x50), 0);
		hi = __lasx_xvsllwil_du_wu(__lasx_xvpermi_d(src, 0xfa), 0);

		acc0 = __lasx_xvadd_d(acc0, lo);
		acc1 = __lasx_xvadd_d(acc1, acc0);
		acc2 = __lasx_xvadd_d(acc2, acc1);
		acc3 = __lasx_xvadd_d(acc3, acc2);
		acc0 = __lasx_xvadd_d(acc0, hi);
		acc1 = __lasx_xvadd_d(acc1, acc0);
		acc2 = __lasx_xvadd_d(acc2, acc1);
		acc3 = __lasx_xvadd_d(acc3, acc2);
	}

	__lasx_xvst(acc0, &ctx->loongarch_lasx[0], 0);
	__lasx_xvst(acc1, &ctx->loongarch_lasx[1], 0);
	__lasx_xvst(acc2, &ctx->loongarch_lasx[2], 0);
	__lasx_xvst(acc3, &ctx->loongarch_lasx[3], 0);
}

static void
fletcher_4_loongarch_lasx_native(fletcher_4_ctx_t *ctx, const void *buf,
    uint64_t size)
{

	fletcher_4_loongarch_lasx_update(ctx, buf, size, B_FALSE);
}

static void
fletcher_4_loongarch_lasx_byteswap(fletcher_4_ctx_t *ctx, const void *buf,
    uint64_t size)
{

	fletcher_4_loongarch_lasx_update(ctx, buf, size, B_TRUE);
}

static boolean_t
fletcher_4_loongarch_lasx_valid(void)
{

	return (kfpu_allowed() && zfs_lasx_available());
}

const fletcher_4_ops_t fletcher_4_loongarch_lasx_ops = {
	.init_native = fletcher_4_loongarch_lasx_init,
	.fini_native = fletcher_4_loongarch_lasx_fini,
	.compute_native = fletcher_4_loongarch_lasx_native,
	.init_byteswap = fletcher_4_loongarch_lasx_init,
	.fini_byteswap = fletcher_4_loongarch_lasx_fini,
	.compute_byteswap = fletcher_4_loongarch_lasx_byteswap,
	.valid = fletcher_4_loongarch_lasx_valid,
	.uses_fpu = B_TRUE,
	.name = "lasx"
};

#endif /* defined(__loongarch__) && HAVE_SIMD(LASX) */
