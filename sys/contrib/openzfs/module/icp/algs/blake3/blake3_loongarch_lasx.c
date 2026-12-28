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

#include <lsxintrin.h>
#include <lasxintrin.h>

#include <sys/simd.h>
#include <sys/zfs_context.h>
#include <sys/blake3.h>

#include "blake3_impl.h"

extern void zfs_blake3_hash_many_lasx(const uint8_t * const *inputs,
    size_t num_inputs, size_t blocks, const uint32_t key[8],
    uint64_t counter, boolean_t increment_counter, uint8_t flags,
    uint8_t flags_start, uint8_t flags_end, uint8_t *out);

#define	B3_XROTR32(x, n)	__lasx_xvrotri_w((x), (n))

#define	B3_XG(a, b, c, d, x, y) do {					\
	(a) = __lasx_xvadd_w(__lasx_xvadd_w((a), (b)), (x));		\
	(d) = B3_XROTR32(__lasx_xvxor_v((d), (a)), 16);			\
	(c) = __lasx_xvadd_w((c), (d));					\
	(b) = B3_XROTR32(__lasx_xvxor_v((b), (c)), 12);			\
	(a) = __lasx_xvadd_w(__lasx_xvadd_w((a), (b)), (y));		\
	(d) = B3_XROTR32(__lasx_xvxor_v((d), (a)), 8);			\
	(c) = __lasx_xvadd_w((c), (d));					\
	(b) = B3_XROTR32(__lasx_xvxor_v((b), (c)), 7);			\
} while (0)

#define	B3_XROUND(r) do {						\
	B3_XG(v0, v4, v8, v12, m[BLAKE3_MSG_SCHEDULE[r][0]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][1]]);				\
	B3_XG(v1, v5, v9, v13, m[BLAKE3_MSG_SCHEDULE[r][2]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][3]]);				\
	B3_XG(v2, v6, v10, v14, m[BLAKE3_MSG_SCHEDULE[r][4]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][5]]);				\
	B3_XG(v3, v7, v11, v15, m[BLAKE3_MSG_SCHEDULE[r][6]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][7]]);				\
	B3_XG(v0, v5, v10, v15, m[BLAKE3_MSG_SCHEDULE[r][8]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][9]]);				\
	B3_XG(v1, v6, v11, v12, m[BLAKE3_MSG_SCHEDULE[r][10]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][11]]);				\
	B3_XG(v2, v7, v8, v13, m[BLAKE3_MSG_SCHEDULE[r][12]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][13]]);				\
	B3_XG(v3, v4, v9, v14, m[BLAKE3_MSG_SCHEDULE[r][14]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][15]]);				\
} while (0)

extern void zfs_blake3_hash_many_lsx(const uint8_t * const *inputs,
    size_t num_inputs, size_t blocks, const uint32_t key[8],
    uint64_t counter, boolean_t increment_counter, uint8_t flags,
    uint8_t flags_start, uint8_t flags_end, uint8_t *out);

static inline void
blake3_lasx_transpose4(__m128i r0, __m128i r1, __m128i r2, __m128i r3,
    uint32_t mt[16][8], unsigned int row, unsigned int col)
{
	__m128i t0, t1, t2, t3;

	t0 = __lsx_vilvl_w(r1, r0);
	t1 = __lsx_vilvh_w(r1, r0);
	t2 = __lsx_vilvl_w(r3, r2);
	t3 = __lsx_vilvh_w(r3, r2);

	__lsx_vst(__lsx_vilvl_d(t2, t0), &mt[row + 0][col], 0);
	__lsx_vst(__lsx_vilvh_d(t2, t0), &mt[row + 1][col], 0);
	__lsx_vst(__lsx_vilvl_d(t3, t1), &mt[row + 2][col], 0);
	__lsx_vst(__lsx_vilvh_d(t3, t1), &mt[row + 3][col], 0);
}

static void
blake3_lasx_hash8(const uint8_t * const *inputs, size_t blocks,
    const uint32_t key[8], uint64_t counter, boolean_t increment_counter,
    uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t *out)
{
	uint32_t mt[16][8] __attribute__((aligned(32)));
	uint32_t ctr_lo[8] __attribute__((aligned(32)));
	uint32_t ctr_hi[8] __attribute__((aligned(32)));
	__m256i m[16];
	__m256i keyv[8], iv0, iv1, iv2, iv3, ctrlo, ctrhi;
	__m256i v0, v1, v2, v3, v4, v5, v6, v7;
	uint32_t blen = BLAKE3_BLOCK_LEN;
	unsigned int i, l;
	size_t b;

	if (blocks == 0) {
		for (l = 0; l < 8; l++)
			for (i = 0; i < 8; i++)
				store32(out + l * BLAKE3_OUT_LEN + i * 4,
				    key[i]);
		return;
	}

	for (l = 0; l < 8; l++) {
		uint64_t c = counter +
		    (increment_counter ? (uint64_t)l : 0);
		ctr_lo[l] = counter_low(c);
		ctr_hi[l] = counter_high(c);
	}
	ctrlo = __lasx_xvld(ctr_lo, 0);
	ctrhi = __lasx_xvld(ctr_hi, 0);
	for (i = 0; i < 8; i++)
		keyv[i] = __lasx_xvldrepl_w(&key[i], 0);
	iv0 = __lasx_xvldrepl_w(&BLAKE3_IV[0], 0);
	iv1 = __lasx_xvldrepl_w(&BLAKE3_IV[1], 0);
	iv2 = __lasx_xvldrepl_w(&BLAKE3_IV[2], 0);
	iv3 = __lasx_xvldrepl_w(&BLAKE3_IV[3], 0);
	v0 = keyv[0];
	v1 = keyv[1];
	v2 = keyv[2];
	v3 = keyv[3];
	v4 = keyv[4];
	v5 = keyv[5];
	v6 = keyv[6];
	v7 = keyv[7];

	for (b = 0; b < blocks; b++) {
		uint8_t block_flags = flags;
		uint32_t bflags;
		__m256i v8, v9, v10, v11, v12, v13, v14, v15;
		__m256i o0, o1, o2, o3, o4, o5, o6, o7;

		if (b == 0)
			block_flags |= flags_start;
		if (b == blocks - 1)
			block_flags |= flags_end;
		v8 = iv0;
		v9 = iv1;
		v10 = iv2;
		v11 = iv3;
		v12 = ctrlo;
		v13 = ctrhi;
		v14 = __lasx_xvldrepl_w(&blen, 0);
		bflags = block_flags;
		v15 = __lasx_xvldrepl_w(&bflags, 0);

		for (i = 0; i < 4; i++) {
			const size_t off = b * BLAKE3_BLOCK_LEN + i * 16;
			__m128i r0, r1, r2, r3;

			r0 = __lsx_vld(inputs[0] + off, 0);
			r1 = __lsx_vld(inputs[1] + off, 0);
			r2 = __lsx_vld(inputs[2] + off, 0);
			r3 = __lsx_vld(inputs[3] + off, 0);
			blake3_lasx_transpose4(r0, r1, r2, r3, mt,
			    i * 4, 0);
			r0 = __lsx_vld(inputs[4] + off, 0);
			r1 = __lsx_vld(inputs[5] + off, 0);
			r2 = __lsx_vld(inputs[6] + off, 0);
			r3 = __lsx_vld(inputs[7] + off, 0);
			blake3_lasx_transpose4(r0, r1, r2, r3, mt,
			    i * 4, 4);
		}
		for (i = 0; i < 16; i++)
			m[i] = __lasx_xvld(&mt[i][0], 0);

		B3_XROUND(0);
		B3_XROUND(1);
		B3_XROUND(2);
		B3_XROUND(3);
		B3_XROUND(4);
		B3_XROUND(5);
		B3_XROUND(6);

		o0 = __lasx_xvxor_v(v0, v8);
		o1 = __lasx_xvxor_v(v1, v9);
		o2 = __lasx_xvxor_v(v2, v10);
		o3 = __lasx_xvxor_v(v3, v11);
		o4 = __lasx_xvxor_v(v4, v12);
		o5 = __lasx_xvxor_v(v5, v13);
		o6 = __lasx_xvxor_v(v6, v14);
		o7 = __lasx_xvxor_v(v7, v15);

		if (b == blocks - 1) {
			__m256i cvv[8];
			uint32_t tmp[8][8] __attribute__((aligned(32)));

			cvv[0] = o0;
			cvv[1] = o1;
			cvv[2] = o2;
			cvv[3] = o3;
			cvv[4] = o4;
			cvv[5] = o5;
			cvv[6] = o6;
			cvv[7] = o7;
			for (i = 0; i < 8; i++)
				__lasx_xvst(cvv[i], &tmp[i][0], 0);
			for (l = 0; l < 8; l++)
				for (i = 0; i < 8; i++)
					store32(out +
					    l * BLAKE3_OUT_LEN + i * 4,
					    tmp[i][l]);
		} else {
			v0 = o0;
			v1 = o1;
			v2 = o2;
			v3 = o3;
			v4 = o4;
			v5 = o5;
			v6 = o6;
			v7 = o7;
		}
	}
}

void
zfs_blake3_hash_many_lasx(const uint8_t * const *inputs, size_t num_inputs,
    size_t blocks, const uint32_t key[8], uint64_t counter,
    boolean_t increment_counter, uint8_t flags, uint8_t flags_start,
    uint8_t flags_end, uint8_t *out)
{
	while (num_inputs >= 8) {
		blake3_lasx_hash8(inputs, blocks, key, counter,
		    increment_counter, flags, flags_start, flags_end, out);
		if (increment_counter)
			counter += 8;
		inputs += 8;
		num_inputs -= 8;
		out += 8 * BLAKE3_OUT_LEN;
	}
	if (num_inputs > 0) {
		zfs_blake3_hash_many_lsx(inputs, num_inputs, blocks, key,
		    counter, increment_counter, flags, flags_start, flags_end,
		    out);
	}
}

#endif /* defined(__loongarch__) && HAVE_SIMD(LASX) */
