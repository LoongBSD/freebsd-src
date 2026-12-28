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
 * LSX accelerated SHA-256 block transform for LoongArch.
 *
 * The compression rounds are serial, so only the message schedule is
 * vectorized: four W words are produced per iteration with 4x32-bit
 * lanes, while the 64 rounds stay scalar.
 */

#include <sys/isa_defs.h>
#include <sys/types.h>

#if defined(__loongarch__) && HAVE_SIMD(LSX)

#include <lsxintrin.h>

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

static inline __m128i
sha256_vsig0(__m128i x)
{
	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_w(x, 7),
	    __lsx_vrotri_w(x, 18)), __lsx_vsrli_w(x, 3)));
}

static inline __m128i
sha256_vsig1(__m128i x)
{
	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_w(x, 17),
	    __lsx_vrotri_w(x, 19)), __lsx_vsrli_w(x, 10)));
}

/*
 * Produce W[t..t+3] from the ring q0..q3 holding
 * W[t-16..t-13], W[t-12..t-9], W[t-8..t-5], W[t-4..t-1].
 *
 * W[t] and W[t+1] only depend on already known words, while W[t+2]
 * and W[t+3] depend on W[t] and W[t+1]; the vector is evaluated twice
 * to resolve that intra-group dependency.
 */
static inline __m128i
sha256_sched4(__m128i q0, __m128i q1, __m128i q2, __m128i q3)
{
	__m128i b = __lsx_vor_v(__lsx_vbsrl_v(q0, 4),
	    __lsx_vbsll_v(q1, 12));
	__m128i c = __lsx_vor_v(__lsx_vbsrl_v(q2, 4),
	    __lsx_vbsll_v(q3, 12));
	__m128i d = __lsx_vbsrl_v(q3, 8);
	__m128i base = __lsx_vadd_w(__lsx_vadd_w(q0, sha256_vsig0(b)), c);
	__m128i g = __lsx_vadd_w(base, sha256_vsig1(d));

	return (__lsx_vadd_w(base,
	    sha256_vsig1(__lsx_vor_v(d, __lsx_vbsll_v(g, 8)))));
}

#define	SHA256_QUAD(v, kbase) do {					\
	uint32_t w0_ = __lsx_vpickve2gr_wu((v), 0);			\
	uint32_t w1_ = __lsx_vpickve2gr_wu((v), 1);			\
	uint32_t w2_ = __lsx_vpickve2gr_wu((v), 2);			\
	uint32_t w3_ = __lsx_vpickve2gr_wu((v), 3);			\
	SHA256_ROUND(a, b, c, d, e, f, g, h, w0_, sha256_k[(kbase) + 0]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w1_, sha256_k[(kbase) + 1]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w2_, sha256_k[(kbase) + 2]); \
	SHA256_ROUND(a, b, c, d, e, f, g, h, w3_, sha256_k[(kbase) + 3]); \
} while (0)

static inline __m128i
sha256_load_be(const uint8_t *p)
{
	return (__lsx_vshuf4i_b(__lsx_vld(p, 0), 0x1b));
}

void
zfs_sha256_transform_loongarch_lsx(uint32_t state[8], const void *data,
    size_t num_blks);

void
zfs_sha256_transform_loongarch_lsx(uint32_t state[8], const void *data,
    size_t num_blks)
{
	const uint8_t *p = data;

	for (; num_blks > 0; num_blks--, p += 64) {
		__m128i m0, m1, m2, m3, q0, q1, q2, q3;
		uint32_t a, b, c, d, e, f, g, h;

		m0 = sha256_load_be(p + 0);
		m1 = sha256_load_be(p + 16);
		m2 = sha256_load_be(p + 32);
		m3 = sha256_load_be(p + 48);

		a = state[0];
		b = state[1];
		c = state[2];
		d = state[3];
		e = state[4];
		f = state[5];
		g = state[6];
		h = state[7];

		SHA256_QUAD(m0, 0);
		SHA256_QUAD(m1, 4);
		SHA256_QUAD(m2, 8);
		SHA256_QUAD(m3, 12);

		q0 = m0;
		q1 = m1;
		q2 = m2;
		q3 = m3;

#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
		for (unsigned i = 16; i < 64; i += 4) {
			__m128i nv = sha256_sched4(q0, q1, q2, q3);
			uint32_t w0, w1, w2, w3;

			q0 = q1;
			q1 = q2;
			q2 = q3;
			q3 = nv;

			w0 = __lsx_vpickve2gr_wu(nv, 0);
			w1 = __lsx_vpickve2gr_wu(nv, 1);
			w2 = __lsx_vpickve2gr_wu(nv, 2);
			w3 = __lsx_vpickve2gr_wu(nv, 3);

			SHA256_ROUND(a, b, c, d, e, f, g, h, w0,
			    sha256_k[i + 0]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w1,
			    sha256_k[i + 1]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w2,
			    sha256_k[i + 2]);
			SHA256_ROUND(a, b, c, d, e, f, g, h, w3,
			    sha256_k[i + 3]);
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
