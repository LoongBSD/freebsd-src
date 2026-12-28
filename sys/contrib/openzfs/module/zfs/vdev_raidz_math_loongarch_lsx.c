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
#include <sys/vdev_raidz_impl.h>

typedef __m128i v_t;

/*
 * GF(2^8) multiplication tables indexed by the constant and the low/high
 * nibble of the data byte.  This mirrors the SSSE3/AVX2 vperm approach.
 */
static uint8_t lsx_gf_mul_tbl[256][32] __attribute__((aligned(16)));

static void
raidz_init_loongarch_lsx(void)
{
	kfpu_ctx_t kctx;
	unsigned c, i;

	kfpu_begin(&kctx);
	for (c = 0; c < 256; c++) {
		for (i = 0; i < 16; i++) {
			lsx_gf_mul_tbl[c][i] = (uint8_t)gf_mul(c, i);
			lsx_gf_mul_tbl[c][16 + i] =
			    (uint8_t)gf_mul(c, i << 4);
		}
	}
	kfpu_end(&kctx);
}

static inline __m128i
lsx_gf_mul2(__m128i v)
{
	__m128i msb = __lsx_vslti_b(v, 0);

	return (__lsx_vxor_v(__lsx_vslli_b(v, 1),
	    __lsx_vandi_b(msb, 0x1d)));
}

static inline __m128i
lsx_gf_mul(__m128i v, unsigned c)
{
	const uint8_t *t = lsx_gf_mul_tbl[c & 0xff];
	__m128i tlo = __lsx_vld(t, 0);
	__m128i thi = __lsx_vld(t, 16);
	__m128i lo = __lsx_vandi_b(v, 0x0f);
	__m128i hi = __lsx_vsrli_b(v, 4);

	return (__lsx_vxor_v(__lsx_vshuf_b(tlo, tlo, lo),
	    __lsx_vshuf_b(thi, thi, hi)));
}

#define	_LSX_ARG_N(_1, _2, _3, _4, _5, _6, _7, _8, N, ...) N
#define	LSX_ARG_N(...)	_LSX_ARG_N(__VA_ARGS__, 8, 7, 6, 5, 4, 3, 2, 1)
#define	_LSX_CAT(a, b)	a##b
#define	LSX_CAT(a, b)	_LSX_CAT(a, b)

#define	LOAD_1(src, a) do {						\
	(a) = __lsx_vld((src), 0);					\
} while (0)
#define	LOAD_2(src, a, b) do {						\
	LOAD_1((src), a);						\
	LOAD_1((const char *)(src) + 16, b);				\
} while (0)
#define	LOAD_4(src, a, b, c, d) do {					\
	LOAD_1((src), a);						\
	LOAD_1((const char *)(src) + 16, b);				\
	LOAD_1((const char *)(src) + 32, c);				\
	LOAD_1((const char *)(src) + 48, d);				\
} while (0)
#define	LOAD(src, ...)							\
	LSX_CAT(LOAD_, LSX_ARG_N(__VA_ARGS__))((src), __VA_ARGS__)

#define	STORE_1(dst, a) do {						\
	__lsx_vst((a), (dst), 0);					\
} while (0)
#define	STORE_2(dst, a, b) do {						\
	STORE_1((dst), a);						\
	STORE_1((char *)(dst) + 16, b);					\
} while (0)
#define	STORE_4(dst, a, b, c, d) do {					\
	STORE_1((dst), a);						\
	STORE_1((char *)(dst) + 16, b);					\
	STORE_1((char *)(dst) + 32, c);					\
	STORE_1((char *)(dst) + 48, d);					\
} while (0)
#define	STORE(dst, ...)							\
	LSX_CAT(STORE_, LSX_ARG_N(__VA_ARGS__))((dst), __VA_ARGS__)

#define	XOR_2(a, b) do {						\
	(b) = __lsx_vxor_v((b), (a));					\
} while (0)
#define	XOR_4(a, b, c, d) do {						\
	XOR_2(a, c);							\
	XOR_2(b, d);							\
} while (0)
#define	XOR_8(a, b, c, d, e, f, g, h) do {				\
	XOR_2(a, e);							\
	XOR_2(b, f);							\
	XOR_2(c, g);							\
	XOR_2(d, h);							\
} while (0)
#define	XOR(...)							\
	LSX_CAT(XOR_, LSX_ARG_N(__VA_ARGS__))(__VA_ARGS__)

#define	XOR_ACC_1(src, a) do {						\
	(a) = __lsx_vxor_v((a), __lsx_vld((src), 0));			\
} while (0)
#define	XOR_ACC_2(src, a, b) do {					\
	XOR_ACC_1((src), a);						\
	XOR_ACC_1((const char *)(src) + 16, b);				\
} while (0)
#define	XOR_ACC_4(src, a, b, c, d) do {					\
	XOR_ACC_1((src), a);						\
	XOR_ACC_1((const char *)(src) + 16, b);				\
	XOR_ACC_1((const char *)(src) + 32, c);				\
	XOR_ACC_1((const char *)(src) + 48, d);				\
} while (0)
#define	XOR_ACC(src, ...)						\
	LSX_CAT(XOR_ACC_, LSX_ARG_N(__VA_ARGS__))((src), __VA_ARGS__)

#define	COPY_2(a, b) do {						\
	(b) = (a);							\
} while (0)
#define	COPY_4(a, b, c, d) do {						\
	COPY_2(a, c);							\
	COPY_2(b, d);							\
} while (0)
#define	COPY_8(a, b, c, d, e, f, g, h) do {				\
	COPY_2(a, e);							\
	COPY_2(b, f);							\
	COPY_2(c, g);							\
	COPY_2(d, h);							\
} while (0)
#define	COPY(...)							\
	LSX_CAT(COPY_, LSX_ARG_N(__VA_ARGS__))(__VA_ARGS__)

#define	ZERO_1(a) do {							\
	(a) = __lsx_vreplgr2vr_w(0);					\
} while (0)
#define	ZERO_2(a, b) do {						\
	ZERO_1(a);							\
	ZERO_1(b);							\
} while (0)
#define	ZERO_4(a, b, c, d) do {						\
	ZERO_1(a);							\
	ZERO_1(b);							\
	ZERO_1(c);							\
	ZERO_1(d);							\
} while (0)
#define	ZERO(...)							\
	LSX_CAT(ZERO_, LSX_ARG_N(__VA_ARGS__))(__VA_ARGS__)

#define	MUL2_SETUP()	do { } while (0)
#define	MUL2_1(a) do {							\
	(a) = lsx_gf_mul2(a);						\
} while (0)
#define	MUL2_2(a, b) do {						\
	MUL2_1(a);							\
	MUL2_1(b);							\
} while (0)
#define	MUL2_4(a, b, c, d) do {						\
	MUL2_1(a);							\
	MUL2_1(b);							\
	MUL2_1(c);							\
	MUL2_1(d);							\
} while (0)
#define	MUL2(...)							\
	LSX_CAT(MUL2_, LSX_ARG_N(__VA_ARGS__))(__VA_ARGS__)
#define	MUL4(...) do {							\
	MUL2(__VA_ARGS__);						\
	MUL2(__VA_ARGS__);						\
} while (0)

#define	MUL_1(cc, a) do {						\
	(a) = lsx_gf_mul((a), (cc));					\
} while (0)
#define	MUL_2(cc, a, b) do {						\
	MUL_1((cc), a);							\
	MUL_1((cc), b);							\
} while (0)
#define	MUL_4(cc, a, b, c, d) do {					\
	MUL_1((cc), a);							\
	MUL_1((cc), b);							\
	MUL_1((cc), c);							\
	MUL_1((cc), d);							\
} while (0)
#define	MUL(cc, ...)							\
	LSX_CAT(MUL_, LSX_ARG_N(__VA_ARGS__))((cc), __VA_ARGS__)

#define	SYN_STRIDE		4
#define	ZERO_STRIDE		4
#define	ZERO_DEFINE()		__m128i z0, z1, z2, z3
#define	ZERO_D			z0, z1, z2, z3
#define	COPY_STRIDE		4
#define	COPY_DEFINE()		__m128i c0, c1, c2, c3
#define	COPY_D			c0, c1, c2, c3
#define	ADD_STRIDE		4
#define	ADD_DEFINE()		__m128i a0, a1, a2, a3
#define	ADD_D			a0, a1, a2, a3
#define	MUL_STRIDE		4
#define	MUL_DEFINE()		__m128i m0, m1, m2, m3
#define	MUL_D			m0, m1, m2, m3

#define	GEN_P_STRIDE		4
#define	GEN_P_DEFINE()		__m128i p0, p1, p2, p3
#define	GEN_P_P			p0, p1, p2, p3

#define	GEN_PQ_STRIDE		4
#define	GEN_PQ_DEFINE()		__m128i d0, d1, d2, d3, c0, c1, c2, c3
#define	GEN_PQ_D		d0, d1, d2, d3
#define	GEN_PQ_C		c0, c1, c2, c3

#define	GEN_PQR_STRIDE		4
#define	GEN_PQR_DEFINE()	__m128i d0, d1, d2, d3, c0, c1, c2, c3
#define	GEN_PQR_D		d0, d1, d2, d3
#define	GEN_PQR_C		c0, c1, c2, c3

#define	SYN_Q_DEFINE()		__m128i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_Q_D			d0, d1, d2, d3
#define	SYN_Q_X			x0, x1, x2, x3

#define	SYN_R_DEFINE()		__m128i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_R_D			d0, d1, d2, d3
#define	SYN_R_X			x0, x1, x2, x3

#define	SYN_PQ_DEFINE()		__m128i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_PQ_D		d0, d1, d2, d3
#define	SYN_PQ_X		x0, x1, x2, x3

#define	REC_PQ_STRIDE		2
#define	REC_PQ_DEFINE()		__m128i x0, x1, y0, y1, t0, t1
#define	REC_PQ_X		x0, x1
#define	REC_PQ_Y		y0, y1
#define	REC_PQ_T		t0, t1

#define	SYN_PR_DEFINE()		__m128i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_PR_D		d0, d1, d2, d3
#define	SYN_PR_X		x0, x1, x2, x3

#define	REC_PR_STRIDE		2
#define	REC_PR_DEFINE()		__m128i x0, x1, y0, y1, t0, t1
#define	REC_PR_X		x0, x1
#define	REC_PR_Y		y0, y1
#define	REC_PR_T		t0, t1

#define	SYN_QR_DEFINE()		__m128i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_QR_D		d0, d1, d2, d3
#define	SYN_QR_X		x0, x1, x2, x3

#define	REC_QR_STRIDE		2
#define	REC_QR_DEFINE()		__m128i x0, x1, y0, y1, t0, t1
#define	REC_QR_X		x0, x1
#define	REC_QR_Y		y0, y1
#define	REC_QR_T		t0, t1

#define	SYN_PQR_DEFINE()	__m128i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_PQR_D		d0, d1, d2, d3
#define	SYN_PQR_X		x0, x1, x2, x3

#define	REC_PQR_STRIDE		2
#define	REC_PQR_DEFINE()	__m128i x0, x1, y0, y1, z0, z1, xs0, xs1, \
				    ys0, ys1
#define	REC_PQR_X		x0, x1
#define	REC_PQR_Y		y0, y1
#define	REC_PQR_Z		z0, z1
#define	REC_PQR_XS		xs0, xs1
#define	REC_PQR_YS		ys0, ys1

#define	raidz_math_begin(ctx)	kfpu_begin(ctx)
#define	raidz_math_end(ctx)	kfpu_end(ctx)

#include "vdev_raidz_math_impl.h"

DEFINE_GEN_METHODS(loongarch_lsx);
DEFINE_REC_METHODS(loongarch_lsx);

static boolean_t
raidz_will_loongarch_lsx_work(void)
{

	return (kfpu_allowed() && zfs_lsx_available());
}

const raidz_impl_ops_t vdev_raidz_loongarch_lsx_impl = {
	.init = raidz_init_loongarch_lsx,
	.fini = NULL,
	.gen = RAIDZ_GEN_METHODS(loongarch_lsx),
	.rec = RAIDZ_REC_METHODS(loongarch_lsx),
	.is_supported = &raidz_will_loongarch_lsx_work,
	.name = "lsx"
};

#endif /* defined(__loongarch__) && HAVE_SIMD(LSX) */
