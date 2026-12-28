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
 * LASX accelerated SHA-256 block transform for LoongArch.
 *
 * The compression rounds are serial, so only the message schedule is
 * vectorized: eight W words are produced per iteration with 8x32-bit
 * lanes, while the 64 rounds stay scalar.
 *
 * LASX byte shifts work within each 128-bit lane, so the two halves are
 * joined with xvpermi_q and the cross-lane SSIG1 inputs are propagated
 * with 64-bit doubleword permutes and bit selects.
 */

#include <sys/isa_defs.h>
#include <sys/types.h>

#if defined(__loongarch__) && HAVE_SIMD(LASX)

#include <lasxintrin.h>

#include <sys/zfs_context.h>
#include <sys/sha2.h>

#define	ROTR32(x, n)	(((x) >> (n)) | ((x) << (32 - (n))))
#define	CH32(x, y, z)	((z) ^ ((x) & ((y) ^ (z))))
#define	MAJ32(x, y, z)	(((y) & (z)) | (((y) | (z)) & (x)))
#define	BSIG0_32(x)	(ROTR32((x), 2) ^ ROTR32((x), 13) ^ ROTR32((x), 22))
#define	BSIG1_32(x)	(ROTR32((x), 6) ^ ROTR32((x), 11) ^ ROTR32((x), 25))

static const uint32_t sha256_k[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
	0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
	0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
	0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
	0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
	0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
	0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
	0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static const uint32_t sha256_lasx_lane3[8] __attribute__((aligned(32))) = {
	0, 0, 0, 0xffffffffu, 0, 0, 0, 0
};
static const uint32_t sha256_lasx_lane7[8] __attribute__((aligned(32))) = {
	0, 0, 0, 0, 0, 0, 0, 0xffffffffu
};
static const uint32_t sha256_lasx_d0[8] __attribute__((aligned(32))) = {
	0xffffffffu, 0xffffffffu, 0, 0, 0, 0, 0, 0
};
static const uint32_t sha256_lasx_no_d0[8] __attribute__((aligned(32))) = {
	0, 0, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
	0xffffffffu, 0xffffffffu
};
static const uint32_t sha256_lasx_m23[8] __attribute__((aligned(32))) = {
	0, 0, 0xffffffffu, 0xffffffffu, 0, 0, 0, 0
};
static const uint32_t sha256_lasx_m45[8] __attribute__((aligned(32))) = {
	0, 0, 0, 0, 0xffffffffu, 0xffffffffu, 0, 0
};
static const uint32_t sha256_lasx_m67[8] __attribute__((aligned(32))) = {
	0, 0, 0, 0, 0, 0, 0xffffffffu, 0xffffffffu
};

#define	SHA256_ROUND(a, b, c, d, e, f, g, h, w, k) do {		\
	uint32_t t1_ = (h) + BSIG1_32(e) + CH32(e, f, g) + (k) + (w); \
	uint32_t t2_ = BSIG0_32(a) + MAJ32(a, b, c);			\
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
sha256_lasx_vsig0(__m256i x)
{
	return (__lasx_xvxor_v(__lasx_xvxor_v(__lasx_xvrotri_w(x, 7),
	    __lasx_xvrotri_w(x, 18)), __lasx_xvsrli_w(x, 3)));
}

static inline __m256i
sha256_lasx_vsig1(__m256i x)
{
	return (__lasx_xvxor_v(__lasx_xvxor_v(__lasx_xvrotri_w(x, 17),
	    __lasx_xvrotri_w(x, 19)), __lasx_xvsrli_w(x, 10)));
}

/* Shift the full 8x32-bit vector left by two words, zero filling. */
static inline __m256i
sha256_lasx_sl2(__m256i x, __m256i no_d0)
{
	return (__lasx_xvand_v(__lasx_xvpermi_d(x, 0x90), no_d0));
}

/*
 * Produce W[t..t+7] from q0/q1 holding W[t-16..t-9] and W[t-8..t-1].
 * W[t+2]/W[t+3] depend on W[t]/W[t+1], W[t+4]/W[t+5] on W[t+2]/W[t+3]
 * and W[t+6]/W[t+7] on W[t+4]/W[t+5], so the SSIG1 input is filled in
 * three passes.  W[t] is also the missing W[t-7] term for W[t+7].
 */
static inline __m256i
sha256_lasx_sched8(__m256i q0, __m256i q1, __m256i lane3,
    __m256i lane7, __m256i d0, __m256i no_d0, __m256i m23, __m256i m45,
    __m256i m67)
{
	__m256i b, c0, base, d, g1, g2, g3, t;

	b = __lasx_xvor_v(__lasx_xvbsrl_v(q0, 4),
	    __lasx_xvbsll_v(__lasx_xvpermi_q(q0, q1, 0x03), 12));

	t = __lasx_xvbsll_v(__lasx_xvpermi_q(q1, q1, 0x03), 12);
	c0 = __lasx_xvbitsel_v(__lasx_xvbsrl_v(q1, 4), t, lane3);

	base = __lasx_xvadd_w(__lasx_xvadd_w(q0, sha256_lasx_vsig0(b)),
	    c0);

	d = __lasx_xvand_v(__lasx_xvpermi_d(q1, 0x03), d0);
	g1 = __lasx_xvadd_w(base, sha256_lasx_vsig1(d));

	d = __lasx_xvbitsel_v(d, sha256_lasx_sl2(g1, no_d0), m23);
	g2 = __lasx_xvadd_w(base, sha256_lasx_vsig1(d));

	d = __lasx_xvbitsel_v(d, sha256_lasx_sl2(g2, no_d0), m45);
	g3 = __lasx_xvadd_w(base, sha256_lasx_vsig1(d));

	d = __lasx_xvbitsel_v(d, sha256_lasx_sl2(g3, no_d0), m67);

	t = __lasx_xvbsll_v(__lasx_xvpermi_q(g1, g1, 0x03), 12);
	base = __lasx_xvadd_w(base, __lasx_xvand_v(t, lane7));

	return (__lasx_xvadd_w(base, sha256_lasx_vsig1(d)));
}

static inline __m256i
sha256_lasx_load_be(const uint8_t *p)
{
	return (__lasx_xvshuf4i_b(__lasx_xvld(p, 0), 0x1b));
}

#define	SHA256_LASX_OCTET(v, kbase) do {				\
	uint32_t w0_ = __lasx_xvpickve2gr_wu((v), 0);			\
	uint32_t w1_ = __lasx_xvpickve2gr_wu((v), 1);			\
	uint32_t w2_ = __lasx_xvpickve2gr_wu((v), 2);			\
	uint32_t w3_ = __lasx_xvpickve2gr_wu((v), 3);			\
	uint32_t w4_ = __lasx_xvpickve2gr_wu((v), 4);			\
	uint32_t w5_ = __lasx_xvpickve2gr_wu((v), 5);			\
	uint32_t w6_ = __lasx_xvpickve2gr_wu((v), 6);			\
	uint32_t w7_ = __lasx_xvpickve2gr_wu((v), 7);			\
	SHA256_ROUND(a, b, c, d, e, f, g, h, w0_, sha256_k[(kbase) + 0]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w1_, sha256_k[(kbase) + 1]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w2_, sha256_k[(kbase) + 2]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w3_, sha256_k[(kbase) + 3]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w4_, sha256_k[(kbase) + 4]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w5_, sha256_k[(kbase) + 5]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w6_, sha256_k[(kbase) + 6]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w7_, sha256_k[(kbase) + 7]); \
} while (0)

void
zfs_sha256_transform_loongarch_lasx(uint32_t state[8], const void *data,
    size_t num_blks);

void
zfs_sha256_transform_loongarch_lasx(uint32_t state[8], const void *data,
    size_t num_blks)
{
	const uint8_t *p = data;
	__m256i lane3 = __lasx_xvld(sha256_lasx_lane3, 0);
	__m256i lane7 = __lasx_xvld(sha256_lasx_lane7, 0);
	__m256i d0 = __lasx_xvld(sha256_lasx_d0, 0);
	__m256i no_d0 = __lasx_xvld(sha256_lasx_no_d0, 0);
	__m256i m23 = __lasx_xvld(sha256_lasx_m23, 0);
	__m256i m45 = __lasx_xvld(sha256_lasx_m45, 0);
	__m256i m67 = __lasx_xvld(sha256_lasx_m67, 0);

	for (; num_blks > 0; num_blks--, p += 64) {
		__m256i m0, m1, q0, q1;
		uint32_t a, b, c, d, e, f, g, h;

		m0 = sha256_lasx_load_be(p + 0);
		m1 = sha256_lasx_load_be(p + 32);

		a = state[0];
		b = state[1];
		c = state[2];
		d = state[3];
		e = state[4];
		f = state[5];
		g = state[6];
		h = state[7];

		SHA256_LASX_OCTET(m0, 0);
		SHA256_LASX_OCTET(m1, 8);

		q0 = m0;
		q1 = m1;

#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
		for (unsigned i = 16; i < 64; i += 8) {
			__m256i nv = sha256_lasx_sched8(q0, q1, lane3,
			    lane7, d0, no_d0, m23, m45, m67);
			uint32_t w0, w1, w2, w3, w4, w5, w6, w7;

			q0 = q1;
			q1 = nv;

			w0 = __lasx_xvpickve2gr_wu(nv, 0);
			w1 = __lasx_xvpickve2gr_wu(nv, 1);
			w2 = __lasx_xvpickve2gr_wu(nv, 2);
			w3 = __lasx_xvpickve2gr_wu(nv, 3);
			w4 = __lasx_xvpickve2gr_wu(nv, 4);
			w5 = __lasx_xvpickve2gr_wu(nv, 5);
			w6 = __lasx_xvpickve2gr_wu(nv, 6);
			w7 = __lasx_xvpickve2gr_wu(nv, 7);

			SHA256_ROUND(a, b, c, d, e, f, g, h, w0,
			    sha256_k[i + 0]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w1,
			    sha256_k[i + 1]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w2,
			    sha256_k[i + 2]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w3,
			    sha256_k[i + 3]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w4,
			    sha256_k[i + 4]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w5,
			    sha256_k[i + 5]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w6,
			    sha256_k[i + 6]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w7,
			    sha256_k[i + 7]);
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
