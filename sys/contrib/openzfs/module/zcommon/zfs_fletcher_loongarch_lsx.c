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

#if defined(__loongarch__) && HAVE_SIMD(LSX)

#include <lsxintrin.h>

#include <sys/simd.h>
#include <sys/spa_checksum.h>
#include <sys/string.h>
#include <zfs_fletcher.h>

static void
fletcher_4_loongarch_lsx_init(fletcher_4_ctx_t *ctx)
{

	memset(ctx->loongarch_lsx, 0,
	    4 * sizeof (zfs_fletcher_loongarch_lsx_t));
}

static void
fletcher_4_loongarch_lsx_fini(fletcher_4_ctx_t *ctx, zio_cksum_t *zcp)
{
	uint64_t A, B, C, D;

	A = ctx->loongarch_lsx[0].v[0] + ctx->loongarch_lsx[0].v[1];
	B = 2 * ctx->loongarch_lsx[1].v[0] +
	    2 * ctx->loongarch_lsx[1].v[1] - ctx->loongarch_lsx[0].v[1];
	C = 4 * ctx->loongarch_lsx[2].v[0] - ctx->loongarch_lsx[1].v[0] +
	    4 * ctx->loongarch_lsx[2].v[1] - 3 * ctx->loongarch_lsx[1].v[1];
	D = 8 * ctx->loongarch_lsx[3].v[0] - 4 * ctx->loongarch_lsx[2].v[0] +
	    8 * ctx->loongarch_lsx[3].v[1] - 8 * ctx->loongarch_lsx[2].v[1] +
	    ctx->loongarch_lsx[1].v[1];

	ZIO_SET_CHECKSUM(zcp, A, B, C, D);
}

static void
fletcher_4_loongarch_lsx_update(fletcher_4_ctx_t *ctx, const void *buf,
    uint64_t size, boolean_t byteswap)
{
	const unsigned char *p = buf;
	const unsigned char *end = p + size;
	__m128i acc0, acc1, acc2, acc3;

	acc0 = __lsx_vld(&ctx->loongarch_lsx[0], 0);
	acc1 = __lsx_vld(&ctx->loongarch_lsx[1], 0);
	acc2 = __lsx_vld(&ctx->loongarch_lsx[2], 0);
	acc3 = __lsx_vld(&ctx->loongarch_lsx[3], 0);

	for (; p < end; p += 16) {
		__m128i src, lo, hi;

		src = __lsx_vld(p, 0);
		if (byteswap)
			src = __lsx_vshuf4i_b(src, 0x1b);
		lo = __lsx_vsllwil_du_wu(src, 0);
		hi = __lsx_vsllwil_du_wu(__lsx_vbsrl_v(src, 8), 0);

		acc0 = __lsx_vadd_d(acc0, lo);
		acc1 = __lsx_vadd_d(acc1, acc0);
		acc2 = __lsx_vadd_d(acc2, acc1);
		acc3 = __lsx_vadd_d(acc3, acc2);
		acc0 = __lsx_vadd_d(acc0, hi);
		acc1 = __lsx_vadd_d(acc1, acc0);
		acc2 = __lsx_vadd_d(acc2, acc1);
		acc3 = __lsx_vadd_d(acc3, acc2);
	}

	__lsx_vst(acc0, &ctx->loongarch_lsx[0], 0);
	__lsx_vst(acc1, &ctx->loongarch_lsx[1], 0);
	__lsx_vst(acc2, &ctx->loongarch_lsx[2], 0);
	__lsx_vst(acc3, &ctx->loongarch_lsx[3], 0);
}

static void
fletcher_4_loongarch_lsx_native(fletcher_4_ctx_t *ctx, const void *buf,
    uint64_t size)
{

	fletcher_4_loongarch_lsx_update(ctx, buf, size, B_FALSE);
}

static void
fletcher_4_loongarch_lsx_byteswap(fletcher_4_ctx_t *ctx, const void *buf,
    uint64_t size)
{

	fletcher_4_loongarch_lsx_update(ctx, buf, size, B_TRUE);
}

static boolean_t
fletcher_4_loongarch_lsx_valid(void)
{

	return (kfpu_allowed() && zfs_lsx_available());
}

const fletcher_4_ops_t fletcher_4_loongarch_lsx_ops = {
	.init_native = fletcher_4_loongarch_lsx_init,
	.fini_native = fletcher_4_loongarch_lsx_fini,
	.compute_native = fletcher_4_loongarch_lsx_native,
	.init_byteswap = fletcher_4_loongarch_lsx_init,
	.fini_byteswap = fletcher_4_loongarch_lsx_fini,
	.compute_byteswap = fletcher_4_loongarch_lsx_byteswap,
	.valid = fletcher_4_loongarch_lsx_valid,
	.uses_fpu = B_TRUE,
	.name = "lsx"
};

#endif /* defined(__loongarch__) && HAVE_SIMD(LSX) */
