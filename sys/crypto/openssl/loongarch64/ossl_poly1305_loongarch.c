/*
 * Copyright 2015-2024 The OpenSSL Project Authors. All Rights Reserved.
 *
 * Licensed under the Apache License 2.0 (the "License").  You may not use
 * this file except in compliance with the License.  You can obtain a copy
 * in the file LICENSE in the source distribution or at
 * https://www.openssl.org/source/license.html
 */

#include <sys/cdefs.h>
#include <sys/types.h>

int	poly1305_init(void *, const unsigned char [16], void *);
void	poly1305_blocks(void *, const unsigned char *, size_t, unsigned int);
void	poly1305_emit(void *, unsigned char [16], const unsigned int [4]);

#define	POLY1305_BLOCK_SIZE	16

struct poly1305_internal {
	uint64_t h[3];
	uint64_t s[2];
	uint64_t r[3];
};

typedef unsigned __int128 u128;

static __inline uint64_t
load_le64(const unsigned char *p)
{

	return ((uint64_t)p[0] | ((uint64_t)p[1] << 8) |
	    ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
	    ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
	    ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56));
}

static __inline void
store_le64(unsigned char *p, uint64_t v)
{

	p[0] = (unsigned char)v;
	p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16);
	p[3] = (unsigned char)(v >> 24);
	p[4] = (unsigned char)(v >> 32);
	p[5] = (unsigned char)(v >> 40);
	p[6] = (unsigned char)(v >> 48);
	p[7] = (unsigned char)(v >> 56);
}

int
poly1305_init(void *ctx, const unsigned char key[16], void *func __unused)
{
	struct poly1305_internal *st = ctx;
	uint64_t r0, r1;

	st->h[0] = 0;
	st->h[1] = 0;
	st->h[2] = 0;

	r0 = load_le64(&key[0]) & 0x0ffffffc0fffffffULL;
	r1 = load_le64(&key[8]) & 0x0ffffffc0ffffffcULL;

	st->r[0] = r0 & 0x0fffffffffffULL;
	st->r[1] = ((r0 >> 44) | (r1 << 20)) & 0x0fffffffffffULL;
	st->r[2] = r1 >> 24;

	st->s[0] = (st->r[1] + (st->r[1] << 2)) << 2;
	st->s[1] = (st->r[2] + (st->r[2] << 2)) << 2;

	return (0);
}

void
poly1305_blocks(void *ctx, const unsigned char *inp, size_t len,
    unsigned int padbit)
{
	struct poly1305_internal *st = ctx;
	uint64_t r0, r1, r2;
	uint64_t s1, s2;
	uint64_t h0, h1, h2, c;
	u128 d0, d1, d2;
	uint64_t pad = (uint64_t)padbit << 40;

	r0 = st->r[0];
	r1 = st->r[1];
	r2 = st->r[2];
	s1 = st->s[0];
	s2 = st->s[1];

	h0 = st->h[0];
	h1 = st->h[1];
	h2 = st->h[2];

	while (len >= POLY1305_BLOCK_SIZE) {
		uint64_t m0, m1;

		m0 = load_le64(inp + 0);
		m1 = load_le64(inp + 8);

		h0 += m0 & 0x0fffffffffffULL;
		h1 += ((m0 >> 44) | (m1 << 20)) & 0x0fffffffffffULL;
		h2 += (m1 >> 24) + pad;

		d0 = ((u128)h0 * r0) + ((u128)h1 * s2) +
		    ((u128)h2 * s1);
		d1 = ((u128)h0 * r1) + ((u128)h1 * r0) +
		    ((u128)h2 * s2);
		d2 = ((u128)h0 * r2) + ((u128)h1 * r1) +
		    ((u128)h2 * r0);

		h0 = (uint64_t)d0 & 0x0fffffffffffULL;
		h1 = (uint64_t)(d1 += (uint64_t)(d0 >> 44)) &
		    0x0fffffffffffULL;
		h2 = (uint64_t)(d2 += (uint64_t)(d1 >> 44)) &
		    0x03ffffffffffULL;

		c = (uint64_t)(d2 >> 42);
		h0 += c + (c << 2);

		inp += POLY1305_BLOCK_SIZE;
		len -= POLY1305_BLOCK_SIZE;
	}

	st->h[0] = h0;
	st->h[1] = h1;
	st->h[2] = h2;
}

void
poly1305_emit(void *ctx, unsigned char mac[16], const unsigned int nonce[4])
{
	struct poly1305_internal *st = ctx;
	uint64_t h0, h1, h2;
	uint64_t g0, g1, g2;
	u128 t;
	uint64_t mask;

	h0 = st->h[0];
	h1 = st->h[1];
	h2 = st->h[2];

	h0 = (uint64_t)(t = (u128)h0 + (h1 << 44));
	h1 >>= 20;
	h1 = (uint64_t)(t = (u128)h1 + (h2 << 24) + (t >> 64));
	h2 >>= 40;
	h2 += (uint64_t)(t >> 64);

	g0 = (uint64_t)(t = (u128)h0 + 5);
	g1 = (uint64_t)(t = (u128)h1 + (t >> 64));
	g2 = h2 + (uint64_t)(t >> 64);

	mask = 0 - (g2 >> 2);
	g0 &= mask;
	g1 &= mask;
	mask = ~mask;
	h0 = (h0 & mask) | g0;
	h1 = (h1 & mask) | g1;

	h0 = (uint64_t)(t = (u128)h0 + nonce[0] +
	    ((uint64_t)nonce[1] << 32));
	h1 = (uint64_t)(t = (u128)h1 + nonce[2] +
	    ((uint64_t)nonce[3] << 32) + (t >> 64));

	store_le64(mac + 0, h0);
	store_le64(mac + 8, h1);
}
