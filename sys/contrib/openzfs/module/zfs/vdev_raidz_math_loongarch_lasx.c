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
#include <sys/vdev_raidz_impl.h>

typedef __m256i v_t;

/*
 * GF(2^8) multiplication tables indexed by the constant and the low/high
 * nibble of the data byte.  Each 16-byte table is duplicated for both
 * 128-bit lanes of xvshuf.b.
 */
static uint8_t lasx_gf_mul_tbl[256][64] __attribute__((aligned(32)));

static void
raidz_init_loongarch_lasx(void)
{
	kfpu_ctx_t kctx;
	unsigned c, i;

	kfpu_begin(&kctx);
	for (c = 0; c < 256; c++) {
		for (i = 0; i < 16; i++) {
			uint8_t lo = (uint8_t)gf_mul(c, i);
			uint8_t hi = (uint8_t)gf_mul(c, i << 4);

			lasx_gf_mul_tbl[c][i] = lo;
			lasx_gf_mul_tbl[c][16 + i] = lo;
			lasx_gf_mul_tbl[c][32 + i] = hi;
			lasx_gf_mul_tbl[c][48 + i] = hi;
		}
	}
	kfpu_end(&kctx);
}

static inline __m256i
lasx_gf_mul2(__m256i v)
{
	__m256i msb = __lasx_xvslti_b(v, 0);

	return (__lasx_xvxor_v(__lasx_xvslli_b(v, 1),
	    __lasx_xvandi_b(msb, 0x1d)));
}

static inline __m256i
lasx_gf_mul(__m256i v, unsigned c)
{
	const uint8_t *t = lasx_gf_mul_tbl[c & 0xff];
	__m256i tlo = __lasx_xvld(t, 0);
	__m256i thi = __lasx_xvld(t, 32);
	__m256i lo = __lasx_xvandi_b(v, 0x0f);
	__m256i hi = __lasx_xvsrli_b(v, 4);

	return (__lasx_xvxor_v(__lasx_xvshuf_b(tlo, tlo, lo),
	    __lasx_xvshuf_b(thi, thi, hi)));
}

#define	_LASX_ARG_N(_1, _2, _3, _4, _5, _6, _7, _8, N, ...) N
#define	LASX_ARG_N(...)	_LASX_ARG_N(__VA_ARGS__, 8, 7, 6, 5, 4, 3, 2, 1)
#define	_LASX_CAT(a, b)	a##b
#define	LASX_CAT(a, b)	_LASX_CAT(a, b)

#define	LOAD_1(src, a) do {						\
	(a) = __lasx_xvld((src), 0);					\
} while (0)
#define	LOAD_2(src, a, b) do {						\
	LOAD_1((src), a);						\
	LOAD_1((const char *)(src) + 32, b);				\
} while (0)
#define	LOAD_4(src, a, b, c, d) do {					\
	LOAD_1((src), a);						\
	LOAD_1((const char *)(src) + 32, b);				\
	LOAD_1((const char *)(src) + 64, c);				\
	LOAD_1((const char *)(src) + 96, d);				\
} while (0)
#define	LOAD(src, ...)							\
	LASX_CAT(LOAD_, LASX_ARG_N(__VA_ARGS__))((src), __VA_ARGS__)

#define	STORE_1(dst, a) do {						\
	__lasx_xvst((a), (dst), 0);					\
} while (0)
#define	STORE_2(dst, a, b) do {						\
	STORE_1((dst), a);						\
	STORE_1((char *)(dst) + 32, b);					\
} while (0)
#define	STORE_4(dst, a, b, c, d) do {					\
	STORE_1((dst), a);						\
	STORE_1((char *)(dst) + 32, b);					\
	STORE_1((char *)(dst) + 64, c);					\
	STORE_1((char *)(dst) + 96, d);					\
} while (0)
#define	STORE(dst, ...)							\
	LASX_CAT(STORE_, LASX_ARG_N(__VA_ARGS__))((dst), __VA_ARGS__)

#define	XOR_2(a, b) do {						\
	(b) = __lasx_xvxor_v((b), (a));					\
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
	LASX_CAT(XOR_, LASX_ARG_N(__VA_ARGS__))(__VA_ARGS__)

#define	XOR_ACC_1(src, a) do {						\
	(a) = __lasx_xvxor_v((a), __lasx_xvld((src), 0));		\
} while (0)
#define	XOR_ACC_2(src, a, b) do {					\
	XOR_ACC_1((src), a);						\
	XOR_ACC_1((const char *)(src) + 32, b);				\
} while (0)
#define	XOR_ACC_4(src, a, b, c, d) do {					\
	XOR_ACC_1((src), a);						\
	XOR_ACC_1((const char *)(src) + 32, b);				\
	XOR_ACC_1((const char *)(src) + 64, c);				\
	XOR_ACC_1((const char *)(src) + 96, d);				\
} while (0)
#define	XOR_ACC(src, ...)						\
	LASX_CAT(XOR_ACC_, LASX_ARG_N(__VA_ARGS__))((src), __VA_ARGS__)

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
	LASX_CAT(COPY_, LASX_ARG_N(__VA_ARGS__))(__VA_ARGS__)

#define	ZERO_1(a) do {							\
	(a) = __lasx_xvreplgr2vr_w(0);					\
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
	LASX_CAT(ZERO_, LASX_ARG_N(__VA_ARGS__))(__VA_ARGS__)

#define	MUL2_SETUP()	do { } while (0)
#define	MUL2_1(a) do {							\
	(a) = lasx_gf_mul2(a);						\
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
	LASX_CAT(MUL2_, LASX_ARG_N(__VA_ARGS__))(__VA_ARGS__)
#define	MUL4(...) do {							\
	MUL2(__VA_ARGS__);						\
	MUL2(__VA_ARGS__);						\
} while (0)

#define	MUL_1(cc, a) do {						\
	(a) = lasx_gf_mul((a), (cc));					\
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
	LASX_CAT(MUL_, LASX_ARG_N(__VA_ARGS__))((cc), __VA_ARGS__)

#define	SYN_STRIDE		4
#define	ZERO_STRIDE		4
#define	ZERO_DEFINE()		__m256i z0, z1, z2, z3
#define	ZERO_D			z0, z1, z2, z3
#define	COPY_STRIDE		4
#define	COPY_DEFINE()		__m256i c0, c1, c2, c3
#define	COPY_D			c0, c1, c2, c3
#define	ADD_STRIDE		4
#define	ADD_DEFINE()		__m256i a0, a1, a2, a3
#define	ADD_D			a0, a1, a2, a3
#define	MUL_STRIDE		4
#define	MUL_DEFINE()		__m256i m0, m1, m2, m3
#define	MUL_D			m0, m1, m2, m3

#define	GEN_P_STRIDE		4
#define	GEN_P_DEFINE()		__m256i p0, p1, p2, p3
#define	GEN_P_P			p0, p1, p2, p3

#define	GEN_PQ_STRIDE		4
#define	GEN_PQ_DEFINE()		__m256i d0, d1, d2, d3, c0, c1, c2, c3
#define	GEN_PQ_D		d0, d1, d2, d3
#define	GEN_PQ_C		c0, c1, c2, c3

#define	GEN_PQR_STRIDE		4
#define	GEN_PQR_DEFINE()	__m256i d0, d1, d2, d3, c0, c1, c2, c3
#define	GEN_PQR_D		d0, d1, d2, d3
#define	GEN_PQR_C		c0, c1, c2, c3

#define	SYN_Q_DEFINE()		__m256i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_Q_D			d0, d1, d2, d3
#define	SYN_Q_X			x0, x1, x2, x3

#define	SYN_R_DEFINE()		__m256i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_R_D			d0, d1, d2, d3
#define	SYN_R_X			x0, x1, x2, x3

#define	SYN_PQ_DEFINE()		__m256i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_PQ_D		d0, d1, d2, d3
#define	SYN_PQ_X		x0, x1, x2, x3

#define	REC_PQ_STRIDE		2
#define	REC_PQ_DEFINE()		__m256i x0, x1, y0, y1, t0, t1
#define	REC_PQ_X		x0, x1
#define	REC_PQ_Y		y0, y1
#define	REC_PQ_T		t0, t1

#define	SYN_PR_DEFINE()		__m256i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_PR_D		d0, d1, d2, d3
#define	SYN_PR_X		x0, x1, x2, x3

#define	REC_PR_STRIDE		2
#define	REC_PR_DEFINE()		__m256i x0, x1, y0, y1, t0, t1
#define	REC_PR_X		x0, x1
#define	REC_PR_Y		y0, y1
#define	REC_PR_T		t0, t1

#define	SYN_QR_DEFINE()		__m256i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_QR_D		d0, d1, d2, d3
#define	SYN_QR_X		x0, x1, x2, x3

#define	REC_QR_STRIDE		2
#define	REC_QR_DEFINE()		__m256i x0, x1, y0, y1, t0, t1
#define	REC_QR_X		x0, x1
#define	REC_QR_Y		y0, y1
#define	REC_QR_T		t0, t1

#define	SYN_PQR_DEFINE()	__m256i d0, d1, d2, d3, x0, x1, x2, x3
#define	SYN_PQR_D		d0, d1, d2, d3
#define	SYN_PQR_X		x0, x1, x2, x3

#define	REC_PQR_STRIDE		2
#define	REC_PQR_DEFINE()	__m256i x0, x1, y0, y1, z0, z1, xs0, xs1, \
				    ys0, ys1
#define	REC_PQR_X		x0, x1
#define	REC_PQR_Y		y0, y1
#define	REC_PQR_Z		z0, z1
#define	REC_PQR_XS		xs0, xs1
#define	REC_PQR_YS		ys0, ys1

#define	raidz_math_begin(ctx)	kfpu_begin(ctx)
#define	raidz_math_end(ctx)	kfpu_end(ctx)

#include "vdev_raidz_math_impl.h"

DEFINE_GEN_METHODS(loongarch_lasx);
DEFINE_REC_METHODS(loongarch_lasx);

static boolean_t
raidz_will_loongarch_lasx_work(void)
{

	return (kfpu_allowed() && zfs_lasx_available());
}

const raidz_impl_ops_t vdev_raidz_loongarch_lasx_impl = {
	.init = raidz_init_loongarch_lasx,
	.fini = NULL,
	.gen = RAIDZ_GEN_METHODS(loongarch_lasx),
	.rec = RAIDZ_REC_METHODS(loongarch_lasx),
	.is_supported = &raidz_will_loongarch_lasx_work,
	.name = "lasx"
};

#endif /* defined(__loongarch__) && HAVE_SIMD(LASX) */
