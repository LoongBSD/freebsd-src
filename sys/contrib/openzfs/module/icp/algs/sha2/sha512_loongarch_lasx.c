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
 * LASX accelerated SHA-512 block transform for LoongArch.
 *
 * The compression rounds are serial, so only the message schedule is
 * vectorized: four W words are produced per iteration with 4x64-bit
 * lanes, while the 80 rounds stay scalar.  LASX byte shifts work within
 * each 128-bit lane, so the cross-lane word gathers use full 256-bit
 * doubleword permutes and bit selects.
 */

#include <sys/isa_defs.h>
#include <sys/types.h>

#if defined(__loongarch__) && HAVE_SIMD(LASX)

#include <lasxintrin.h>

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

static const uint64_t sha512_lasx_lane3[4] __attribute__((aligned(32))) = {
	0, 0, 0, 0xffffffffffffffffULL
};
static const uint64_t sha512_lasx_m01[4] __attribute__((aligned(32))) = {
	0xffffffffffffffffULL, 0xffffffffffffffffULL, 0, 0
};
static const uint64_t sha512_lasx_m23[4] __attribute__((aligned(32))) = {
	0, 0, 0xffffffffffffffffULL, 0xffffffffffffffffULL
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

static inline __m256i
sha512_lasx_vsig0(__m256i x)
{
	return (__lasx_xvxor_v(__lasx_xvxor_v(__lasx_xvrotri_d(x, 1),
	    __lasx_xvrotri_d(x, 8)), __lasx_xvsrli_d(x, 7)));
}

static inline __m256i
sha512_lasx_vsig1(__m256i x)
{
	return (__lasx_xvxor_v(__lasx_xvxor_v(__lasx_xvrotri_d(x, 19),
	    __lasx_xvrotri_d(x, 61)), __lasx_xvsrli_d(x, 6)));
}

/*
 * Produce W[t..t+3] from the ring q0..q3 holding
 * W[t-16..t-13], W[t-12..t-9], W[t-8..t-5], W[t-4..t-1].
 * W[t+2]/W[t+3] depend on W[t]/W[t+1], so the SSIG1 input is filled
 * in two passes.
 */
static inline __m256i
sha512_lasx_sched4(__m256i q0, __m256i q1, __m256i q2, __m256i q3,
    __m256i lane3, __m256i m01, __m256i m23)
{
	__m256i b, c, base, d, g1;

	b = __lasx_xvbitsel_v(__lasx_xvpermi_d(q0, 0x39),
	    __lasx_xvpermi_d(q1, 0x00), lane3);
	c = __lasx_xvbitsel_v(__lasx_xvpermi_d(q2, 0x39),
	    __lasx_xvpermi_d(q3, 0x00), lane3);

	base = __lasx_xvadd_d(__lasx_xvadd_d(q0, sha512_lasx_vsig0(b)),
	    c);

	d = __lasx_xvand_v(__lasx_xvpermi_d(q3, 0x0e), m01);
	g1 = __lasx_xvadd_d(base, sha512_lasx_vsig1(d));

	d = __lasx_xvbitsel_v(d, __lasx_xvpermi_d(g1, 0x40), m23);

	return (__lasx_xvadd_d(base, sha512_lasx_vsig1(d)));
}

static inline __m256i
sha512_lasx_load_be(const uint8_t *p)
{
	__m256i v = __lasx_xvld(p, 0);

	v = __lasx_xvshuf4i_b(v, 0x1b);
	return (__lasx_xvshuf4i_w(v, 0xb1));
}

#define	SHA512_LASX_QUAD(v, kbase) do {					\
	uint64_t w0_ = __lasx_xvpickve2gr_du((v), 0);			\
	uint64_t w1_ = __lasx_xvpickve2gr_du((v), 1);			\
	uint64_t w2_ = __lasx_xvpickve2gr_du((v), 2);			\
	uint64_t w3_ = __lasx_xvpickve2gr_du((v), 3);			\
	SHA512_ROUND(a, b, c, d, e, f, g, h, w0_, sha512_k[(kbase) + 0]); \
	SHA512_ROUND(a, b, c, d, e, f, g, h, w1_, sha512_k[(kbase) + 1]); \
	SHA512_ROUND(a, b, c, d, e, f, g, h, w2_, sha512_k[(kbase) + 2]); \
	SHA512_ROUND(a, b, c, d, e, f, g, h, w3_, sha512_k[(kbase) + 3]); \
} while (0)

void
zfs_sha512_transform_loongarch_lasx(uint64_t state[8], const void *data,
    size_t num_blks);

void
zfs_sha512_transform_loongarch_lasx(uint64_t state[8], const void *data,
    size_t num_blks)
{
	const uint8_t *p = data;
	__m256i lane3 = __lasx_xvld(sha512_lasx_lane3, 0);
	__m256i m01 = __lasx_xvld(sha512_lasx_m01, 0);
	__m256i m23 = __lasx_xvld(sha512_lasx_m23, 0);

	for (; num_blks > 0; num_blks--, p += 128) {
		__m256i m0, m1, m2, m3, q0, q1, q2, q3;
		uint64_t a, b, c, d, e, f, g, h;

		m0 = sha512_lasx_load_be(p + 0);
		m1 = sha512_lasx_load_be(p + 32);
		m2 = sha512_lasx_load_be(p + 64);
		m3 = sha512_lasx_load_be(p + 96);

		a = state[0];
		b = state[1];
		c = state[2];
		d = state[3];
		e = state[4];
		f = state[5];
		g = state[6];
		h = state[7];

		SHA512_LASX_QUAD(m0, 0);
		SHA512_LASX_QUAD(m1, 4);
		SHA512_LASX_QUAD(m2, 8);
		SHA512_LASX_QUAD(m3, 12);

		q0 = m0;
		q1 = m1;
		q2 = m2;
		q3 = m3;

#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
		for (unsigned i = 16; i < 80; i += 4) {
			__m256i nv = sha512_lasx_sched4(q0, q1, q2, q3,
			    lane3, m01, m23);
			uint64_t w0, w1, w2, w3;

			q0 = q1;
			q1 = q2;
			q2 = q3;
			q3 = nv;

			w0 = __lasx_xvpickve2gr_du(nv, 0);
			w1 = __lasx_xvpickve2gr_du(nv, 1);
			w2 = __lasx_xvpickve2gr_du(nv, 2);
			w3 = __lasx_xvpickve2gr_du(nv, 3);

			SHA512_ROUND(a, b, c, d, e, f, g, h, w0,
			    sha512_k[i + 0]);
			SHA512_ROUND(a, b, c, d, e, f, g, h, w1,
			    sha512_k[i + 1]);
			SHA512_ROUND(a, b, c, d, e, f, g, h, w2,
			    sha512_k[i + 2]);
			SHA512_ROUND(a, b, c, d, e, f, g, h, w3,
			    sha512_k[i + 3]);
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

#endif /* defined(__loongarch__) && HAVE_SIMD(LASX) */
