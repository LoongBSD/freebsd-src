/*
 * Copyright 1995-2024 The OpenSSL Project Authors. All Rights Reserved.
 *
 * Licensed under the Apache License 2.0 (the "License").  You may not use
 * this file except in compliance with the License.  You can obtain a copy
 * in the file LICENSE in the source distribution or at
 * https://www.openssl.org/source/license.html
 */

#include <sys/cdefs.h>
#include <sys/types.h>

#include <crypto/openssl/ossl_sha.h>
#include <crypto/openssl/loongarch_arch.h>

#if defined(__loongarch_sx)
#include <lsxintrin.h>
#endif

void	sha1_block_data_order(SHA_CTX *, const void *, size_t);
void	sha256_block_data_order(SHA256_CTX *, const void *, size_t);
void	sha512_block_data_order(SHA512_CTX *, const void *, size_t);

static const SHA_LONG k256[64] = {
	0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
	0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
	0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
	0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
	0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
	0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
	0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
	0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
	0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
	0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
	0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
	0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
	0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
	0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
	0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
	0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static const SHA_LONG64 k512[80] = {
	0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL,
	0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
	0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
	0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
	0xd807aa98a3030242ULL, 0x12835b0145706fbeULL,
	0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
	0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL,
	0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
	0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
	0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
	0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL,
	0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
	0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL,
	0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
	0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
	0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
	0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL,
	0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
	0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL,
	0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
	0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
	0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
	0xd192e819d6ef5218ULL, 0xd69906245565a910ULL,
	0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
	0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL,
	0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
	0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
	0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
	0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL,
	0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
	0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL,
	0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
	0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
	0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
	0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL,
	0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
	0x28db77f523047d84ULL, 0x32caab7b40c72493ULL,
	0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
	0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
	0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};

static __inline SHA_LONG
rol32(SHA_LONG x, unsigned int n)
{

	return ((x << n) | (x >> (32 - n)));
}

static __inline SHA_LONG
ror32(SHA_LONG x, unsigned int n)
{

	return (rol32(x, 32 - n));
}

static __inline SHA_LONG64
rol64(SHA_LONG64 x, unsigned int n)
{

	return ((x << n) | (x >> (64 - n)));
}

static __inline SHA_LONG64
ror64(SHA_LONG64 x, unsigned int n)
{

	return (rol64(x, 64 - n));
}

static __inline SHA_LONG
load_be32(const unsigned char *p)
{

	return (((SHA_LONG)p[0] << 24) | ((SHA_LONG)p[1] << 16) |
	    ((SHA_LONG)p[2] << 8) | (SHA_LONG)p[3]);
}

static __inline SHA_LONG64
load_be64(const unsigned char *p)
{

	return (((SHA_LONG64)p[0] << 56) | ((SHA_LONG64)p[1] << 48) |
	    ((SHA_LONG64)p[2] << 40) | ((SHA_LONG64)p[3] << 32) |
	    ((SHA_LONG64)p[4] << 24) | ((SHA_LONG64)p[5] << 16) |
	    ((SHA_LONG64)p[6] << 8) | (SHA_LONG64)p[7]);
}

static __inline SHA_LONG
ch32(SHA_LONG x, SHA_LONG y, SHA_LONG z)
{

	return ((x & y) ^ (~x & z));
}

static __inline SHA_LONG
maj32(SHA_LONG x, SHA_LONG y, SHA_LONG z)
{

	return ((x & y) ^ (x & z) ^ (y & z));
}

static __inline SHA_LONG
bsig0_32(SHA_LONG x)
{

	return (ror32(x, 2) ^ ror32(x, 13) ^ ror32(x, 22));
}

static __inline SHA_LONG
bsig1_32(SHA_LONG x)
{

	return (ror32(x, 6) ^ ror32(x, 11) ^ ror32(x, 25));
}

static __inline SHA_LONG
ssig0_32(SHA_LONG x)
{

	return (ror32(x, 7) ^ ror32(x, 18) ^ (x >> 3));
}

static __inline SHA_LONG
ssig1_32(SHA_LONG x)
{

	return (ror32(x, 17) ^ ror32(x, 19) ^ (x >> 10));
}

static __inline SHA_LONG64
ch64(SHA_LONG64 x, SHA_LONG64 y, SHA_LONG64 z)
{

	return ((x & y) ^ (~x & z));
}

static __inline SHA_LONG64
maj64(SHA_LONG64 x, SHA_LONG64 y, SHA_LONG64 z)
{

	return ((x & y) ^ (x & z) ^ (y & z));
}

static __inline SHA_LONG64
bsig0_64(SHA_LONG64 x)
{

	return (ror64(x, 28) ^ ror64(x, 34) ^ ror64(x, 39));
}

static __inline SHA_LONG64
bsig1_64(SHA_LONG64 x)
{

	return (ror64(x, 14) ^ ror64(x, 18) ^ ror64(x, 41));
}

static __inline SHA_LONG64
ssig0_64(SHA_LONG64 x)
{

	return (ror64(x, 1) ^ ror64(x, 8) ^ (x >> 7));
}

static __inline SHA_LONG64
ssig1_64(SHA_LONG64 x)
{

	return (ror64(x, 19) ^ ror64(x, 61) ^ (x >> 6));
}

void
sha1_block_data_order(SHA_CTX *ctx, const void *p, size_t num)
{
	const unsigned char *data = p;
	SHA_LONG a, b, c, d, e, f, k, t, w[80];
	size_t i;

	while (num > 0) {
		for (i = 0; i < 16; i++)
			w[i] = load_be32(data + i * 4);
		for (i = 16; i < 80; i++)
			w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^
			    w[i - 16], 1);

		a = ctx->h0;
		b = ctx->h1;
		c = ctx->h2;
		d = ctx->h3;
		e = ctx->h4;
		for (i = 0; i < 80; i++) {
			if (i < 20) {
				f = (b & c) | (~b & d);
				k = 0x5a827999U;
			} else if (i < 40) {
				f = b ^ c ^ d;
				k = 0x6ed9eba1U;
			} else if (i < 60) {
				f = (b & c) | (b & d) | (c & d);
				k = 0x8f1bbcdcU;
			} else {
				f = b ^ c ^ d;
				k = 0xca62c1d6U;
			}
			t = rol32(a, 5) + f + e + k + w[i];
			e = d;
			d = c;
			c = rol32(b, 30);
			b = a;
			a = t;
		}
		ctx->h0 += a;
		ctx->h1 += b;
		ctx->h2 += c;
		ctx->h3 += d;
		ctx->h4 += e;
		data += 64;
		num--;
	}
}

#if defined(__loongarch_sx)

#define	OSSL_SHA256_ROTR32(x, n)	(((x) >> (n)) | ((x) << (32 - (n))))
#define	OSSL_SHA256_CH32(x, y, z)	((z) ^ ((x) & ((y) ^ (z))))
#define	OSSL_SHA256_MAJ32(x, y, z)	(((y) & (z)) | (((y) | (z)) & (x)))
#define	OSSL_SHA256_BSIG0(x)		(OSSL_SHA256_ROTR32((x), 2) ^ \
					    OSSL_SHA256_ROTR32((x), 13) ^ \
					    OSSL_SHA256_ROTR32((x), 22))
#define	OSSL_SHA256_BSIG1(x)		(OSSL_SHA256_ROTR32((x), 6) ^ \
					    OSSL_SHA256_ROTR32((x), 11) ^ \
					    OSSL_SHA256_ROTR32((x), 25))

#define	OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w, k) do {		\
	uint32_t t1_ = (h) + OSSL_SHA256_BSIG1(e) +			\
	    OSSL_SHA256_CH32(e, f, g) + (k) + (w);			\
	uint32_t t2_ = OSSL_SHA256_BSIG0(a) + OSSL_SHA256_MAJ32(a, b, c); \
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
ossl_sha256_vsig0(__m128i x)
{

	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_w(x, 7),
	    __lsx_vrotri_w(x, 18)), __lsx_vsrli_w(x, 3)));
}

static inline __m128i
ossl_sha256_vsig1(__m128i x)
{

	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_w(x, 17),
	    __lsx_vrotri_w(x, 19)), __lsx_vsrli_w(x, 10)));
}

static inline __m128i
ossl_sha256_sched4(__m128i q0, __m128i q1, __m128i q2, __m128i q3)
{
	__m128i b = __lsx_vor_v(__lsx_vbsrl_v(q0, 4),
	    __lsx_vbsll_v(q1, 12));
	__m128i c = __lsx_vor_v(__lsx_vbsrl_v(q2, 4),
	    __lsx_vbsll_v(q3, 12));
	__m128i d = __lsx_vbsrl_v(q3, 8);
	__m128i base = __lsx_vadd_w(__lsx_vadd_w(q0,
	    ossl_sha256_vsig0(b)), c);

	return (__lsx_vadd_w(base, ossl_sha256_vsig1(__lsx_vor_v(d,
	    __lsx_vbsll_v(__lsx_vadd_w(base, ossl_sha256_vsig1(d)), 8)))));
}

static inline __m128i
ossl_sha256_load_be(const uint8_t *p)
{

	return (__lsx_vshuf4i_b(__lsx_vld(p, 0), 0x1b));
}

#define	OSSL_SHA256_QUAD(v, kbase) do {					\
	uint32_t w0_ = __lsx_vpickve2gr_wu((v), 0);			\
	uint32_t w1_ = __lsx_vpickve2gr_wu((v), 1);			\
	uint32_t w2_ = __lsx_vpickve2gr_wu((v), 2);			\
	uint32_t w3_ = __lsx_vpickve2gr_wu((v), 3);			\
	OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w0_, k256[(kbase) + 0]); \
	OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w1_, k256[(kbase) + 1]); \
	OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w2_, k256[(kbase) + 2]); \
	OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w3_, k256[(kbase) + 3]); \
} while (0)

static void
sha256_block_data_order_lsx(SHA256_CTX *ctx, const void *in, size_t num)
{
	const uint8_t *p = in;

	for (; num > 0; num--, p += 64) {
		__m128i m0, m1, m2, m3, q0, q1, q2, q3;
		uint32_t a, b, c, d, e, f, g, h;

		m0 = ossl_sha256_load_be(p + 0);
		m1 = ossl_sha256_load_be(p + 16);
		m2 = ossl_sha256_load_be(p + 32);
		m3 = ossl_sha256_load_be(p + 48);

		a = ctx->h[0];
		b = ctx->h[1];
		c = ctx->h[2];
		d = ctx->h[3];
		e = ctx->h[4];
		f = ctx->h[5];
		g = ctx->h[6];
		h = ctx->h[7];

		OSSL_SHA256_QUAD(m0, 0);
		OSSL_SHA256_QUAD(m1, 4);
		OSSL_SHA256_QUAD(m2, 8);
		OSSL_SHA256_QUAD(m3, 12);

		q0 = m0;
		q1 = m1;
		q2 = m2;
		q3 = m3;

#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
		for (unsigned i = 16; i < 64; i += 4) {
			__m128i nv = ossl_sha256_sched4(q0, q1, q2, q3);
			uint32_t w0, w1, w2, w3;

			q0 = q1;
			q1 = q2;
			q2 = q3;
			q3 = nv;

			w0 = __lsx_vpickve2gr_wu(nv, 0);
			w1 = __lsx_vpickve2gr_wu(nv, 1);
			w2 = __lsx_vpickve2gr_wu(nv, 2);
			w3 = __lsx_vpickve2gr_wu(nv, 3);

			OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w0,
			    k256[i + 0]);
			OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w1,
			    k256[i + 1]);
			OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w2,
			    k256[i + 2]);
			OSSL_SHA256_ROUND(a, b, c, d, e, f, g, h, w3,
			    k256[i + 3]);
		}

		ctx->h[0] += a;
		ctx->h[1] += b;
		ctx->h[2] += c;
		ctx->h[3] += d;
		ctx->h[4] += e;
		ctx->h[5] += f;
		ctx->h[6] += g;
		ctx->h[7] += h;
	}
}

#endif /* defined(__loongarch_sx) */

void
sha256_block_data_order(SHA256_CTX *ctx, const void *in, size_t num)
{
	const unsigned char *data = in;
	SHA_LONG a, b, c, d, e, f, g, h, s0, s1, t1, t2, w[64];
	size_t i;

#if defined(__loongarch_sx)
	if ((OPENSSL_loongarch_hwcap_P & LOONGARCH_HWCAP_LSX) != 0) {
		sha256_block_data_order_lsx(ctx, in, num);
		return;
	}
#endif

	while (num > 0) {
		for (i = 0; i < 16; i++)
			w[i] = load_be32(data + i * 4);
		for (i = 16; i < 64; i++)
			w[i] = ssig1_32(w[i - 2]) + w[i - 7] +
			    ssig0_32(w[i - 15]) + w[i - 16];

		a = ctx->h[0];
		b = ctx->h[1];
		c = ctx->h[2];
		d = ctx->h[3];
		e = ctx->h[4];
		f = ctx->h[5];
		g = ctx->h[6];
		h = ctx->h[7];
		for (i = 0; i < 64; i++) {
			s0 = bsig0_32(a);
			s1 = bsig1_32(e);
			t1 = h + s1 + ch32(e, f, g) + k256[i] + w[i];
			t2 = s0 + maj32(a, b, c);
			h = g;
			g = f;
			f = e;
			e = d + t1;
			d = c;
			c = b;
			b = a;
			a = t1 + t2;
		}
		ctx->h[0] += a;
		ctx->h[1] += b;
		ctx->h[2] += c;
		ctx->h[3] += d;
		ctx->h[4] += e;
		ctx->h[5] += f;
		ctx->h[6] += g;
		ctx->h[7] += h;
		data += 64;
		num--;
	}
}

#if defined(__loongarch_sx)

#define	OSSL_SHA512_ROTR64(x, n)	(((x) >> (n)) | ((x) << (64 - (n))))
#define	OSSL_SHA512_CH64(x, y, z)	((z) ^ ((x) & ((y) ^ (z))))
#define	OSSL_SHA512_MAJ64(x, y, z)	(((y) & (z)) | (((y) | (z)) & (x)))
#define	OSSL_SHA512_BSIG0(x)		(OSSL_SHA512_ROTR64((x), 28) ^ \
					    OSSL_SHA512_ROTR64((x), 34) ^ \
					    OSSL_SHA512_ROTR64((x), 39))
#define	OSSL_SHA512_BSIG1(x)		(OSSL_SHA512_ROTR64((x), 14) ^ \
					    OSSL_SHA512_ROTR64((x), 18) ^ \
					    OSSL_SHA512_ROTR64((x), 41))

#define	OSSL_SHA512_ROUND(a, b, c, d, e, f, g, h, w, k) do {		\
	uint64_t t1_ = (h) + OSSL_SHA512_BSIG1(e) +			\
	    OSSL_SHA512_CH64(e, f, g) + (k) + (w);			\
	uint64_t t2_ = OSSL_SHA512_BSIG0(a) + OSSL_SHA512_MAJ64(a, b, c); \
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
ossl_sha512_vsig0(__m128i x)
{

	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_d(x, 1),
	    __lsx_vrotri_d(x, 8)), __lsx_vsrli_d(x, 7)));
}

static inline __m128i
ossl_sha512_vsig1(__m128i x)
{

	return (__lsx_vxor_v(__lsx_vxor_v(__lsx_vrotri_d(x, 19),
	    __lsx_vrotri_d(x, 61)), __lsx_vsrli_d(x, 6)));
}

static inline __m128i
ossl_sha512_sched2(__m128i q0, __m128i q1, __m128i q4, __m128i q5,
    __m128i q7)
{
	__m128i b = __lsx_vor_v(__lsx_vbsrl_v(q0, 8),
	    __lsx_vbsll_v(q1, 8));
	__m128i c = __lsx_vor_v(__lsx_vbsrl_v(q4, 8),
	    __lsx_vbsll_v(q5, 8));

	return (__lsx_vadd_d(__lsx_vadd_d(__lsx_vadd_d(q0,
	    ossl_sha512_vsig0(b)), c), ossl_sha512_vsig1(q7)));
}

static inline __m128i
ossl_sha512_load_be(const uint8_t *p)
{
	__m128i v = __lsx_vld(p, 0);

	v = __lsx_vshuf4i_b(v, 0x1b);
	return (__lsx_vshuf4i_w(v, 0xb1));
}

#define	OSSL_SHA512_PAIR(v, kbase) do {					\
	uint64_t w0_ = __lsx_vpickve2gr_du((v), 0);			\
	uint64_t w1_ = __lsx_vpickve2gr_du((v), 1);			\
	OSSL_SHA512_ROUND(a, b, c, d, e, f, g, h, w0_, k512[(kbase) + 0]); \
	OSSL_SHA512_ROUND(a, b, c, d, e, f, g, h, w1_, k512[(kbase) + 1]); \
} while (0)

static void
sha512_block_data_order_lsx(SHA512_CTX *ctx, const void *in, size_t num)
{
	const uint8_t *p = in;

	for (; num > 0; num--, p += 128) {
		__m128i m0, m1, m2, m3, m4, m5, m6, m7;
		__m128i q0, q1, q2, q3, q4, q5, q6, q7;
		uint64_t a, b, c, d, e, f, g, h;

		m0 = ossl_sha512_load_be(p + 0);
		m1 = ossl_sha512_load_be(p + 16);
		m2 = ossl_sha512_load_be(p + 32);
		m3 = ossl_sha512_load_be(p + 48);
		m4 = ossl_sha512_load_be(p + 64);
		m5 = ossl_sha512_load_be(p + 80);
		m6 = ossl_sha512_load_be(p + 96);
		m7 = ossl_sha512_load_be(p + 112);

		a = ctx->h[0];
		b = ctx->h[1];
		c = ctx->h[2];
		d = ctx->h[3];
		e = ctx->h[4];
		f = ctx->h[5];
		g = ctx->h[6];
		h = ctx->h[7];

		OSSL_SHA512_PAIR(m0, 0);
		OSSL_SHA512_PAIR(m1, 2);
		OSSL_SHA512_PAIR(m2, 4);
		OSSL_SHA512_PAIR(m3, 6);
		OSSL_SHA512_PAIR(m4, 8);
		OSSL_SHA512_PAIR(m5, 10);
		OSSL_SHA512_PAIR(m6, 12);
		OSSL_SHA512_PAIR(m7, 14);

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
			__m128i nv = ossl_sha512_sched2(q0, q1, q4, q5, q7);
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

			OSSL_SHA512_ROUND(a, b, c, d, e, f, g, h, w0,
			    k512[i + 0]);
			OSSL_SHA512_ROUND(a, b, c, d, e, f, g, h, w1,
			    k512[i + 1]);
		}

		ctx->h[0] += a;
		ctx->h[1] += b;
		ctx->h[2] += c;
		ctx->h[3] += d;
		ctx->h[4] += e;
		ctx->h[5] += f;
		ctx->h[6] += g;
		ctx->h[7] += h;
	}
}

#endif /* defined(__loongarch_sx) */

void
sha512_block_data_order(SHA512_CTX *ctx, const void *in, size_t num)
{
	const unsigned char *data = in;
	SHA_LONG64 a, b, c, d, e, f, g, h, s0, s1, t1, t2, w[80];
	size_t i;

#if defined(__loongarch_sx)
	if ((OPENSSL_loongarch_hwcap_P & LOONGARCH_HWCAP_LSX) != 0) {
		sha512_block_data_order_lsx(ctx, in, num);
		return;
	}
#endif

	while (num > 0) {
		for (i = 0; i < 16; i++)
			w[i] = load_be64(data + i * 8);
		for (i = 16; i < 80; i++)
			w[i] = ssig1_64(w[i - 2]) + w[i - 7] +
			    ssig0_64(w[i - 15]) + w[i - 16];

		a = ctx->h[0];
		b = ctx->h[1];
		c = ctx->h[2];
		d = ctx->h[3];
		e = ctx->h[4];
		f = ctx->h[5];
		g = ctx->h[6];
		h = ctx->h[7];
		for (i = 0; i < 80; i++) {
			s0 = bsig0_64(a);
			s1 = bsig1_64(e);
			t1 = h + s1 + ch64(e, f, g) + k512[i] + w[i];
			t2 = s0 + maj64(a, b, c);
			h = g;
			g = f;
			f = e;
			e = d + t1;
			d = c;
			c = b;
			b = a;
			a = t1 + t2;
		}
		ctx->h[0] += a;
		ctx->h[1] += b;
		ctx->h[2] += c;
		ctx->h[3] += d;
		ctx->h[4] += e;
		ctx->h[5] += f;
		ctx->h[6] += g;
		ctx->h[7] += h;
		data += 128;
		num--;
	}
}
