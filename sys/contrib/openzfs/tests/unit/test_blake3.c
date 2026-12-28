// SPDX-License-Identifier: CDDL-1.0
/*
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the CDDL should have accompanied this source.  A copy
 * of the CDDL is also available via the Internet at
 * https://opensource.org/license/CDDL-1.0.
 */

#include <string.h>

#include <sys/types.h>
#include <sys/blake3.h>
#include <sys/zfs_impl.h>

#include "unit.h"

#define	DATA_SIZE	8192

static uint8_t databuf[DATA_SIZE] __attribute__((aligned(64)));

static void
fill_data(void)
{
	for (size_t i = 0; i < DATA_SIZE; i++)
		databuf[i] = (uint8_t)i;
}

static void
hash_buf(const void *buf, size_t len, uint8_t *digest)
{
	BLAKE3_CTX ctx;

	Blake3_Init(&ctx);
	Blake3_Update(&ctx, buf, len);
	Blake3_Final(&ctx, digest);
}

static const uint8_t empty_digest[BLAKE3_OUT_LEN] = {
	0xaf, 0x13, 0x49, 0xb9, 0xf5, 0xf9, 0xa1, 0xa6,
	0xa0, 0x40, 0x4d, 0xea, 0x36, 0xdc, 0xc9, 0x49,
	0x9b, 0xcb, 0x25, 0xc9, 0xad, 0xc1, 0x12, 0xb7,
	0xcc, 0x9a, 0x93, 0xca, 0xe4, 0x1f, 0x32, 0x62
};

/* ========== */

static MunitResult
test_blake3_impls(const MunitParameter params[], void *data)
{
	(void) params, (void) data;
	fill_data();

	const zfs_impl_t *blake3 = zfs_impl_get_ops("blake3");
	unit_notnull(blake3);

	static const size_t lengths[] = {
		0, 1, 63, 64, 65, 1023, 1024, 1025, DATA_SIZE,
	};
	uint8_t ref[sizeof (lengths) / sizeof (lengths[0])][BLAKE3_OUT_LEN];
	uint8_t key[BLAKE3_KEY_LEN];
	uint8_t keyed_ref[2][BLAKE3_OUT_LEN * 2];
	static const size_t keyed_lengths[] = { 0, 1025 };
	uint32_t saved = blake3->getid();
	uint32_t cnt = blake3->getcnt();

	unit_true(cnt > 0);
	for (size_t i = 0; i < sizeof (key); i++)
		key[i] = (uint8_t)i;

	for (uint32_t id = 0; id < cnt; id++) {
		blake3->setid(id);

		for (size_t l = 0; l < sizeof (lengths) / sizeof (lengths[0]);
		    l++) {
			uint8_t digest[BLAKE3_OUT_LEN];

			hash_buf(databuf, lengths[l], digest);
			if (lengths[l] == 0) {
				munit_assert_memory_equal(BLAKE3_OUT_LEN,
				    digest, empty_digest);
			}
			if (id == 0) {
				memcpy(ref[l], digest, BLAKE3_OUT_LEN);
			} else {
				munit_assert_memory_equal(BLAKE3_OUT_LEN,
				    digest, ref[l]);
			}
		}

		for (size_t l = 0;
		    l < sizeof (keyed_lengths) / sizeof (keyed_lengths[0]);
		    l++) {
			uint8_t digest[BLAKE3_OUT_LEN * 2];
			BLAKE3_CTX ctx;

			Blake3_InitKeyed(&ctx, key);
			Blake3_Update(&ctx, databuf, keyed_lengths[l]);
			Blake3_FinalSeek(&ctx, 0, digest, sizeof (digest));

			if (id == 0) {
				memcpy(keyed_ref[l], digest, sizeof (digest));
			} else {
				munit_assert_memory_equal(sizeof (digest),
				    digest, keyed_ref[l]);
			}
		}
	}

	blake3->setid(saved);
	return (MUNIT_OK);
}

/* ========== */

static const MunitTest blake3_tests[] = {
	UNIT_TEST("impls",		test_blake3_impls),
	{ 0 },
};

static const MunitSuite blake3_test_suite = {
	"blake3.",
	blake3_tests,
	NULL,
	1,
	MUNIT_SUITE_OPTION_NONE,
};

int
main(int argc, char **argv)
{
	return (munit_suite_main(&blake3_test_suite, NULL, argc, argv));
}
