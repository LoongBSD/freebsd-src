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

/*
 * LSX accelerated SHA-512 block transform for LoongArch.
 *
 * The compression rounds are serial, so only the message schedule is
 * vectorized: two W words are produced per iteration with 2x64-bit
 * lanes, while the 80 rounds stay scalar.
 */

#include <sys/isa_defs.h>
#include <sys/types.h>

#if defined(__loongarch__) && HAVE_SIMD(LSX)

#include <lsxintrin.h>

#include <sys/zfs_context.h>
#include <sys/sha2.h>

#define	ROTR64(x, n)	(((x) >> (n)) | ((x) << (64 - (n))))
#define	CH64(x, y, z)	((z) ^ ((x) & ((y) ^ (z))))
#define	MAJ64(x, y, z)	(((y) & (z)) | (((y) | (z)) & (x)))
#define	BSIG0_64(x)	(ROTR64((x), 28) ^ ROTR64((x), 34) ^ ROTR64((x), 39))
#define	BSIG1_64(x)	(ROTR64((x), 14) ^ ROTR64((x), 18) ^ ROTR64((x), 41))

static const uint64_t sha512_k[80] = {
	0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f,
	0xe9b5dba58189dbbc, 0x3956c25bf348b538, 0x59f111f1b605d019,
	0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242,
	0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
	0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
	0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3,
	0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65, 0x2de92c6f592b0275,
	0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
	0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f,
	0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
	0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc,
	0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
	0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6,
	0x92722c851482353b, 0xa2bfe8a14cf10364, 0xa81a664bbc423001,
	0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
	0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
	0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99,
	0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb,
	0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc,
	0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
	0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915,
	0xc67178f2e372532b, 0xca273eceea26619c, 0xd186b8c721c0c207,
	0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba,
	0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
	0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
	0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a,
	0x5fcb6fab3ad6faec, 0x6c44198c4a475817
};

#define	SHA512_ROUND(a, b, c, d, e, f, g, h, w, k) do {		\
	uint64_t t1_ = (h) + BSIG1_64(e) + CH64(e, f, g) + (k) + (w); \
	uint64_t t2_ = BSIG0_64(a) + MAJ64(a, b, c);			\
	(h) = (g);							\
	(g) = (f);							\
	(f) = (e);							\
	(e) = (d) + t1_;						\
	(d) = (c);							\
	(c) = (b);							\
	(b) = (a);							\
	(a) = t1_ + t2_;						\
} while (0)

static inline __m128i
sha512_vsig0(__m128i x)
{
	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_d(x, 1),
	    __lsx_vrotri_d(x, 8)), __lsx_vsrli_d(x, 7)));
}

static inline __m128i
sha512_vsig1(__m128i x)
{
	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_d(x, 19),
	    __lsx_vrotri_d(x, 61)), __lsx_vsrli_d(x, 6)));
}

/*
 * Produce W[t], W[t+1] from the ring q0..q7 holding
 * W[t-16..t-15], ..., W[t-2..t-1].  Both lanes only depend on known
 * words, so a single evaluation is enough.
 */
static inline __m128i
sha512_sched2(__m128i q0, __m128i q1, __m128i q4, __m128i q5, __m128i q7)
{
	__m128i b = __lsx_vor_v(__lsx_vbsrl_v(q0, 8),
	    __lsx_vbsll_v(q1, 8));
	__m128i c = __lsx_vor_v(__lsx_vbsrl_v(q4, 8),
	    __lsx_vbsll_v(q5, 8));

	return (__lsx_vadd_d(__lsx_vadd_d(__lsx_vadd_d(q0,
	    sha512_vsig0(b)), c), sha512_vsig1(q7)));
}

static inline __m128i
sha512_load_be(const uint8_t *p)
{
	__m128i v = __lsx_vld(p, 0);

	v = __lsx_vshuf4i_b(v, 0x1b);
	return (__lsx_vshuf4i_w(v, 0xb1));
}

#define	SHA512_PAIR(v, kbase) do {					\
	uint64_t w0_ = __lsx_vpickve2gr_du((v), 0);			\
	uint64_t w1_ = __lsx_vpickve2gr_du((v), 1);			\
	SHA512_ROUND(a, b, c, d, e, f, g, h, w0_, sha512_k[(kbase) + 0]); \
	SHA512_ROUND(a, b, c, d, e, f, g, h, w1_, sha512_k[(kbase) + 1]); \
} while (0)

void
zfs_sha512_transform_loongarch_lsx(uint64_t state[8], const void *data,
    size_t num_blks);

void
zfs_sha512_transform_loongarch_lsx(uint64_t state[8], const void *data,
    size_t num_blks)
{
	const uint8_t *p = data;

	for (; num_blks > 0; num_blks--, p += 128) {
		__m128i m0, m1, m2, m3, m4, m5, m6, m7;
		__m128i q0, q1, q2, q3, q4, q5, q6, q7;
		uint64_t a, b, c, d, e, f, g, h;

		m0 = sha512_load_be(p + 0);
		m1 = sha512_load_be(p + 16);
		m2 = sha512_load_be(p + 32);
		m3 = sha512_load_be(p + 48);
		m4 = sha512_load_be(p + 64);
		m5 = sha512_load_be(p + 80);
		m6 = sha512_load_be(p + 96);
		m7 = sha512_load_be(p + 112);

		a = state[0];
		b = state[1];
		c = state[2];
		d = state[3];
		e = state[4];
		f = state[5];
		g = state[6];
		h = state[7];

		SHA512_PAIR(m0, 0);
		SHA512_PAIR(m1, 2);
		SHA512_PAIR(m2, 4);
		SHA512_PAIR(m3, 6);
		SHA512_PAIR(m4, 8);
		SHA512_PAIR(m5, 10);
		SHA512_PAIR(m6, 12);
		SHA512_PAIR(m7, 14);

		q0 = m0;
		q1 = m1;
		q2 = m2;
		q3 = m3;
		q4 = m4;
		q5 = m5;
		q6 = m6;
		q7 = m7;

#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
		for (unsigned i = 16; i < 80; i += 2) {
			__m128i nv = sha512_sched2(q0, q1, q4, q5, q7);
			uint64_t w0, w1;

			q0 = q1;
			q1 = q2;
			q2 = q3;
			q3 = q4;
			q4 = q5;
			q5 = q6;
			q6 = q7;
			q7 = nv;

			w0 = __lsx_vpickve2gr_du(nv, 0);
			w1 = __lsx_vpickve2gr_du(nv, 1);

			SHA512_ROUND(a, b, c, d, e, f, g, h, w0,
			    sha512_k[i + 0]);
			SHA512_ROUND(a, b, c, d, e, f, g, h, w1,
			    sha512_k[i + 1]);
		}

		state[0] += a;
		state[1] += b;
		state[2] += c;
		state[3] += d;
		state[4] += e;
		state[5] += f;
		state[6] += g;
		state[7] += h;
	}
}

#endif /* defined(__loongarch__) && HAVE_SIMD(LSX) */
