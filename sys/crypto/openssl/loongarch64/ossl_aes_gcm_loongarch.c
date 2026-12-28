/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/cdefs.h>
#include <sys/types.h>
#include <sys/libkern.h>

#include <opencrypto/cryptodev.h>
#include <opencrypto/gfmult.h>

#include <crypto/openssl/ossl_aes_gcm.h>
#include <crypto/openssl/ossl_loongarch.h>

int	ossl_loongarch_aes_set_encrypt_key(const unsigned char *, int, void *);
void	ossl_loongarch_aes_encrypt(const unsigned char *, unsigned char *,
	    const void *);
void	ossl_loongarch_aes_ctr32_encrypt_blocks(const unsigned char *,
	    unsigned char *, size_t, const void *, const unsigned char *);
size_t	ossl_loongarch_aes_gcm_encrypt(const unsigned char *, unsigned char *,
	    size_t, const void *, unsigned char ivec[AES_BLOCK_LEN], uint64_t *,
	    struct gf128table4 *);
size_t	ossl_loongarch_aes_gcm_decrypt(const unsigned char *, unsigned char *,
	    size_t, const void *, unsigned char ivec[AES_BLOCK_LEN], uint64_t *,
	    struct gf128table4 *);
void	ossl_gcm_init(__uint128_t Htable[16], uint64_t Xi[2]);
void	ossl_gcm_init4(struct gf128table4 *, uint64_t Xi[2]);
void	ossl_gcm_gmult(uint64_t Xi[2], const __uint128_t Htable[16]);
void	ossl_gcm_ghash(uint64_t Xi[2], const __uint128_t Htable[16],
	    const void *in, size_t len);
void	vpaes_ctr32_encrypt_blocks(const unsigned char *, unsigned char *,
	    size_t, const void *, const unsigned char *);

int
ossl_loongarch_aes_set_encrypt_key(const unsigned char *key, int bits,
    void *ks)
{

	return (vpaes_set_encrypt_key(key, bits, ks));
}

void
ossl_loongarch_aes_encrypt(const unsigned char *in, unsigned char *out,
    const void *ks)
{

	vpaes_encrypt(in, out, ks);
}

void
ossl_loongarch_aes_ctr32_encrypt_blocks(const unsigned char *in,
    unsigned char *out, size_t blocks, const void *ks,
    const unsigned char *iv)
{

	vpaes_ctr32_encrypt_blocks(in, out, blocks, ks, iv);
}

void
ossl_gcm_init(__uint128_t Htable[16], uint64_t Xi[2])
{
	struct gf128 h = { .v = { Xi[0], Xi[1] } };

	gf128_genmultable(h, (struct gf128table *)(void *)Htable);
}

void
ossl_gcm_init4(struct gf128table4 *tbl, uint64_t Xi[2])
{
	struct gf128 h = { .v = { Xi[0], Xi[1] } };

	gf128_genmultable4(h, tbl);
}

void
ossl_gcm_gmult(uint64_t Xi[2], const __uint128_t Htable[16])
{
	struct gf128 v;
	struct gf128table *tbl;

	/* gf128_mul() only reads the table. */
	tbl = (struct gf128table *)(uintptr_t)Htable;
	v = gf128_mul(gf128_read((const uint8_t *)Xi), tbl);
	gf128_write(v, (uint8_t *)Xi);
}

void
ossl_gcm_ghash(uint64_t Xi[2], const __uint128_t Htable[16],
    const void *in, size_t len)
{
	struct gf128 v;
	struct gf128table *tbl;
	const unsigned char *p = in;
	size_t i;

	/* gf128_mul() only reads the table. */
	tbl = (struct gf128table *)(uintptr_t)Htable;
	v = gf128_read((const uint8_t *)Xi);
	for (i = 0; i + AES_BLOCK_LEN <= len; i += AES_BLOCK_LEN) {
		v = gf128_add(v, gf128_read(p + i));
		v = gf128_mul(v, tbl);
	}
	gf128_write(v, (uint8_t *)Xi);
}

static void
ghash_blocks(uint64_t *Xi, const unsigned char *data, size_t len,
    struct gf128table4 *tbl)
{
	struct gf128 v;
	size_t off;

	v = gf128_read((const uint8_t *)Xi);
	for (off = 0; off + 4 * AES_BLOCK_LEN <= len;
	    off += 4 * AES_BLOCK_LEN)
		v = gf128_mul4b(v, data + off, tbl);
	for (; off < len; off += AES_BLOCK_LEN) {
		v = gf128_add(v, gf128_read(data + off));
		v = gf128_mul(v, &tbl->tbls[0]);
	}
	gf128_write(v, (uint8_t *)Xi);
}

static size_t
gcm_crypt(const unsigned char *in, unsigned char *out, size_t len,
    const void *ks, unsigned char ivec[AES_BLOCK_LEN], uint64_t *Xi,
    struct gf128table4 *tbl, int encrypt)
{
	uint32_t ctr;
	size_t blocks;

	blocks = len / AES_BLOCK_LEN;
	if (blocks == 0)
		return (0);

	/*
	 * Decrypt may operate in place (in == out), so GHASH the ciphertext
	 * before CTR32 replaces it with plaintext.  Encrypt likewise GHASHes
	 * the ciphertext produced in out.
	 */
	if (!encrypt)
		ghash_blocks(Xi, in, blocks * AES_BLOCK_LEN, tbl);

	ctr = ((uint32_t)ivec[12] << 24) | ((uint32_t)ivec[13] << 16) |
	    ((uint32_t)ivec[14] << 8) | (uint32_t)ivec[15];
	ossl_loongarch_aes_ctr32_encrypt_blocks(in, out, blocks, ks, ivec);
	ctr += (uint32_t)blocks;
	ivec[12] = (unsigned char)(ctr >> 24);
	ivec[13] = (unsigned char)(ctr >> 16);
	ivec[14] = (unsigned char)(ctr >> 8);
	ivec[15] = (unsigned char)ctr;

	if (encrypt)
		ghash_blocks(Xi, out, blocks * AES_BLOCK_LEN, tbl);

	return (blocks * AES_BLOCK_LEN);
}

size_t
ossl_loongarch_aes_gcm_encrypt(const unsigned char *in, unsigned char *out,
    size_t len, const void *key, unsigned char ivec[AES_BLOCK_LEN],
    uint64_t *Xi, struct gf128table4 *tbl)
{

	return (gcm_crypt(in, out, len, key, ivec, Xi, tbl, 1));
}

size_t
ossl_loongarch_aes_gcm_decrypt(const unsigned char *in, unsigned char *out,
    size_t len, const void *key, unsigned char ivec[AES_BLOCK_LEN],
    uint64_t *Xi, struct gf128table4 *tbl)
{

	return (gcm_crypt(in, out, len, key, ivec, Xi, tbl, 0));
}
