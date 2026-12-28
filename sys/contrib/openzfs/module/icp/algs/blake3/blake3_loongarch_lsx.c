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
#include <sys/zfs_context.h>
#include <sys/blake3.h>

#include "blake3_impl.h"

extern void zfs_blake3_compress_in_place_lsx(uint32_t cv[8],
    const uint8_t block[BLAKE3_BLOCK_LEN], uint8_t block_len,
    uint64_t counter, uint8_t flags);
extern void zfs_blake3_compress_xof_lsx(const uint32_t cv[8],
    const uint8_t block[BLAKE3_BLOCK_LEN], uint8_t block_len,
    uint64_t counter, uint8_t flags, uint8_t out[64]);
extern void zfs_blake3_hash_many_lsx(const uint8_t * const *inputs,
    size_t num_inputs, size_t blocks, const uint32_t key[8],
    uint64_t counter, boolean_t increment_counter, uint8_t flags,
    uint8_t flags_start, uint8_t flags_end, uint8_t *out);

#define	B3_ROTR32(x, n)	__lsx_vrotri_w((x), (n))

#define	B3_G(a, b, c, d, x, y) do {					\
	(a) = __lsx_vadd_w(__lsx_vadd_w((a), (b)), (x));		\
	(d) = B3_ROTR32(__lsx_vxor_v((d), (a)), 16);			\
	(c) = __lsx_vadd_w((c), (d));					\
	(b) = B3_ROTR32(__lsx_vxor_v((b), (c)), 12);			\
	(a) = __lsx_vadd_w(__lsx_vadd_w((a), (b)), (y));		\
	(d) = B3_ROTR32(__lsx_vxor_v((d), (a)), 8);			\
	(c) = __lsx_vadd_w((c), (d));					\
	(b) = B3_ROTR32(__lsx_vxor_v((b), (c)), 7);			\
} while (0)

#define	B3_ROUND_HASH(r) do {						\
	B3_G(v0, v4, v8, v12, m[BLAKE3_MSG_SCHEDULE[r][0]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][1]]);				\
	B3_G(v1, v5, v9, v13, m[BLAKE3_MSG_SCHEDULE[r][2]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][3]]);				\
	B3_G(v2, v6, v10, v14, m[BLAKE3_MSG_SCHEDULE[r][4]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][5]]);				\
	B3_G(v3, v7, v11, v15, m[BLAKE3_MSG_SCHEDULE[r][6]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][7]]);				\
	B3_G(v0, v5, v10, v15, m[BLAKE3_MSG_SCHEDULE[r][8]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][9]]);				\
	B3_G(v1, v6, v11, v12, m[BLAKE3_MSG_SCHEDULE[r][10]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][11]]);				\
	B3_G(v2, v7, v8, v13, m[BLAKE3_MSG_SCHEDULE[r][12]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][13]]);				\
	B3_G(v3, v4, v9, v14, m[BLAKE3_MSG_SCHEDULE[r][14]],		\
	    m[BLAKE3_MSG_SCHEDULE[r][15]]);				\
} while (0)

#define	B3_ROUND_ROW(r) do {						\
	__m128i mx, my;							\
	mx = blake3_lsx_msg4(m, BLAKE3_MSG_SCHEDULE[r][0],		\
	    BLAKE3_MSG_SCHEDULE[r][2], BLAKE3_MSG_SCHEDULE[r][4],	\
	    BLAKE3_MSG_SCHEDULE[r][6]);					\
	my = blake3_lsx_msg4(m, BLAKE3_MSG_SCHEDULE[r][1],		\
	    BLAKE3_MSG_SCHEDULE[r][3], BLAKE3_MSG_SCHEDULE[r][5],	\
	    BLAKE3_MSG_SCHEDULE[r][7]);					\
	B3_G(row0, row1, row2, row3, mx, my);				\
	row1 = __lsx_vshuf4i_w(row1, 0x39);				\
	row2 = __lsx_vshuf4i_w(row2, 0x4e);				\
	row3 = __lsx_vshuf4i_w(row3, 0x93);				\
	mx = blake3_lsx_msg4(m, BLAKE3_MSG_SCHEDULE[r][8],		\
	    BLAKE3_MSG_SCHEDULE[r][10], BLAKE3_MSG_SCHEDULE[r][12],	\
	    BLAKE3_MSG_SCHEDULE[r][14]);				\
	my = blake3_lsx_msg4(m, BLAKE3_MSG_SCHEDULE[r][9],		\
	    BLAKE3_MSG_SCHEDULE[r][11], BLAKE3_MSG_SCHEDULE[r][13],	\
	    BLAKE3_MSG_SCHEDULE[r][15]);				\
	B3_G(row0, row1, row2, row3, mx, my);				\
	row1 = __lsx_vshuf4i_w(row1, 0x93);				\
	row2 = __lsx_vshuf4i_w(row2, 0x4e);				\
	row3 = __lsx_vshuf4i_w(row3, 0x39);				\
} while (0)

static inline __m128i
blake3_lsx_msg4(const uint32_t *m, unsigned int i0, unsigned int i1,
    unsigned int i2, unsigned int i3)
{
	__m128i v;

	v = __lsx_vldrepl_w(&m[i0], 0);
	v = __lsx_vinsgr2vr_w(v, (int)m[i1], 1);
	v = __lsx_vinsgr2vr_w(v, (int)m[i2], 2);
	v = __lsx_vinsgr2vr_w(v, (int)m[i3], 3);
	return (v);
}

static inline __m128i
blake3_lsx_make4(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
	uint32_t v[4] __attribute__((aligned(16))) = { a, b, c, d };

	return (__lsx_vld(v, 0));
}

static void
blake3_lsx_compress_pre(__m128i rows[4], const uint32_t cv[8],
    const uint8_t block[BLAKE3_BLOCK_LEN], uint8_t block_len,
    uint64_t counter, uint8_t flags)
{
	uint32_t m[BLAKE3_BLOCK_LEN / sizeof (uint32_t)];
	__m128i row0, row1, row2, row3;
	unsigned int i;

	for (i = 0; i < BLAKE3_BLOCK_LEN / sizeof (uint32_t); i++)
		m[i] = load32(&block[i * sizeof (uint32_t)]);

	row0 = __lsx_vld(&cv[0], 0);
	row1 = __lsx_vld(&cv[4], 0);
	row2 = blake3_lsx_make4(BLAKE3_IV[0], BLAKE3_IV[1], BLAKE3_IV[2],
	    BLAKE3_IV[3]);
	row3 = blake3_lsx_make4(counter_low(counter), counter_high(counter),
	    block_len, flags);

	B3_ROUND_ROW(0);
	B3_ROUND_ROW(1);
	B3_ROUND_ROW(2);
	B3_ROUND_ROW(3);
	B3_ROUND_ROW(4);
	B3_ROUND_ROW(5);
	B3_ROUND_ROW(6);

	rows[0] = row0;
	rows[1] = row1;
	rows[2] = row2;
	rows[3] = row3;
}

void
zfs_blake3_compress_in_place_lsx(uint32_t cv[8],
    const uint8_t block[BLAKE3_BLOCK_LEN], uint8_t block_len,
    uint64_t counter, uint8_t flags)
{
	__m128i rows[4];

	blake3_lsx_compress_pre(rows, cv, block, block_len, counter, flags);
	__lsx_vst(__lsx_vxor_v(rows[0], rows[2]), &cv[0], 0);
	__lsx_vst(__lsx_vxor_v(rows[1], rows[3]), &cv[4], 0);
}

void
zfs_blake3_compress_xof_lsx(const uint32_t cv[8],
    const uint8_t block[BLAKE3_BLOCK_LEN], uint8_t block_len,
    uint64_t counter, uint8_t flags, uint8_t out[64])
{
	__m128i rows[4];
	__m128i cv0, cv1;

	cv0 = __lsx_vld(&cv[0], 0);
	cv1 = __lsx_vld(&cv[4], 0);
	blake3_lsx_compress_pre(rows, cv, block, block_len, counter, flags);
	__lsx_vst(__lsx_vxor_v(rows[0], rows[2]), &out[0], 0);
	__lsx_vst(__lsx_vxor_v(rows[1], rows[3]), &out[16], 0);
	__lsx_vst(__lsx_vxor_v(rows[2], cv0), &out[32], 0);
	__lsx_vst(__lsx_vxor_v(rows[3], cv1), &out[48], 0);
}

static inline void
blake3_lsx_transpose4(__m128i r0, __m128i r1, __m128i r2, __m128i r3,
    __m128i *m)
{
	__m128i t0, t1, t2, t3;

	t0 = __lsx_vilvl_w(r1, r0);
	t1 = __lsx_vilvh_w(r1, r0);
	t2 = __lsx_vilvl_w(r3, r2);
	t3 = __lsx_vilvh_w(r3, r2);

	m[0] = __lsx_vilvl_d(t2, t0);
	m[1] = __lsx_vilvh_d(t2, t0);
	m[2] = __lsx_vilvl_d(t3, t1);
	m[3] = __lsx_vilvh_d(t3, t1);
}

static void
blake3_lsx_hash_one(const uint8_t *input, size_t blocks, const uint32_t key[8],
    uint64_t counter, uint8_t flags, uint8_t flags_start, uint8_t flags_end,
    uint8_t *out)
{
	uint32_t cv[8];
	uint8_t block_flags = flags | flags_start;

	memcpy(cv, key, sizeof (cv));
	while (blocks > 0) {
		if (blocks == 1)
			block_flags |= flags_end;
		zfs_blake3_compress_in_place_lsx(cv, input,
		    BLAKE3_BLOCK_LEN, counter, block_flags);
		input += BLAKE3_BLOCK_LEN;
		blocks--;
		block_flags = flags;
	}
	store_cv_words(out, cv);
}

static void
blake3_lsx_hash4(const uint8_t * const *inputs, size_t blocks,
    const uint32_t key[8], uint64_t counter, boolean_t increment_counter,
    uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t *out)
{
	__m128i m[16];
	uint32_t ctr_lo[4] __attribute__((aligned(16)));
	uint32_t ctr_hi[4] __attribute__((aligned(16)));
	__m128i keyv[8], iv0, iv1, iv2, iv3, ctrlo, ctrhi;
	__m128i v0, v1, v2, v3, v4, v5, v6, v7;
	uint32_t blen = BLAKE3_BLOCK_LEN;
	unsigned int i, l;
	size_t b;

	if (blocks == 0) {
		for (l = 0; l < 4; l++)
			for (i = 0; i < 8; i++)
				store32(out + l * BLAKE3_OUT_LEN + i * 4,
				    key[i]);
		return;
	}

	for (l = 0; l < 4; l++) {
		uint64_t c = counter +
		    (increment_counter ? (uint64_t)l : 0);
		ctr_lo[l] = counter_low(c);
		ctr_hi[l] = counter_high(c);
	}
	ctrlo = __lsx_vld(ctr_lo, 0);
	ctrhi = __lsx_vld(ctr_hi, 0);
	for (i = 0; i < 8; i++)
		keyv[i] = __lsx_vldrepl_w(&key[i], 0);
	iv0 = __lsx_vldrepl_w(&BLAKE3_IV[0], 0);
	iv1 = __lsx_vldrepl_w(&BLAKE3_IV[1], 0);
	iv2 = __lsx_vldrepl_w(&BLAKE3_IV[2], 0);
	iv3 = __lsx_vldrepl_w(&BLAKE3_IV[3], 0);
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
		__m128i v8, v9, v10, v11, v12, v13, v14, v15;
		__m128i o0, o1, o2, o3, o4, o5, o6, o7;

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
		v14 = __lsx_vldrepl_w(&blen, 0);
		bflags = block_flags;
		v15 = __lsx_vldrepl_w(&bflags, 0);

		for (i = 0; i < 4; i++) {
			const size_t off = b * BLAKE3_BLOCK_LEN + i * 16;
			__m128i r0, r1, r2, r3;

			r0 = __lsx_vld(inputs[0] + off, 0);
			r1 = __lsx_vld(inputs[1] + off, 0);
			r2 = __lsx_vld(inputs[2] + off, 0);
			r3 = __lsx_vld(inputs[3] + off, 0);
			blake3_lsx_transpose4(r0, r1, r2, r3, &m[i * 4]);
		}

		B3_ROUND_HASH(0);
		B3_ROUND_HASH(1);
		B3_ROUND_HASH(2);
		B3_ROUND_HASH(3);
		B3_ROUND_HASH(4);
		B3_ROUND_HASH(5);
		B3_ROUND_HASH(6);

		o0 = __lsx_vxor_v(v0, v8);
		o1 = __lsx_vxor_v(v1, v9);
		o2 = __lsx_vxor_v(v2, v10);
		o3 = __lsx_vxor_v(v3, v11);
		o4 = __lsx_vxor_v(v4, v12);
		o5 = __lsx_vxor_v(v5, v13);
		o6 = __lsx_vxor_v(v6, v14);
		o7 = __lsx_vxor_v(v7, v15);

		if (b == blocks - 1) {
			__m128i cvv[8];
			uint32_t tmp[8][4] __attribute__((aligned(16)));

			cvv[0] = o0;
			cvv[1] = o1;
			cvv[2] = o2;
			cvv[3] = o3;
			cvv[4] = o4;
			cvv[5] = o5;
			cvv[6] = o6;
			cvv[7] = o7;
			for (i = 0; i < 8; i++)
				__lsx_vst(cvv[i], &tmp[i][0], 0);
			for (l = 0; l < 4; l++)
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
zfs_blake3_hash_many_lsx(const uint8_t * const *inputs, size_t num_inputs,
    size_t blocks, const uint32_t key[8], uint64_t counter,
    boolean_t increment_counter, uint8_t flags, uint8_t flags_start,
    uint8_t flags_end, uint8_t *out)
{
	while (num_inputs >= 4) {
		blake3_lsx_hash4(inputs, blocks, key, counter,
		    increment_counter, flags, flags_start, flags_end, out);
		if (increment_counter)
			counter += 4;
		inputs += 4;
		num_inputs -= 4;
		out += 4 * BLAKE3_OUT_LEN;
	}
	while (num_inputs > 0) {
		blake3_lsx_hash_one(inputs[0], blocks, key, counter, flags,
		    flags_start, flags_end, out);
		if (increment_counter)
			counter += 1;
		inputs += 1;
		num_inputs -= 1;
		out += BLAKE3_OUT_LEN;
	}
}

#endif /* defined(__loongarch__) && HAVE_SIMD(LSX) */
