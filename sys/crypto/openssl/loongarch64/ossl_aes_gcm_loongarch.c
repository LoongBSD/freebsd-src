/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/cdefs.h>
#include <sys/types.h>
#include <sys/libkern.h>

#include <crypto/openssl/ossl_aes_gcm.h>
#include <crypto/openssl/ossl_loongarch.h>

int	ossl_loongarch_aes_set_encrypt_key(const unsigned char *, int, void *);
void	ossl_loongarch_aes_encrypt(const unsigned char *, unsigned char *,
	    const void *);
void	ossl_loongarch_aes_ctr32_encrypt_blocks(const unsigned char *,
	    unsigned char *, size_t, const void *, const unsigned char *);
size_t	ossl_loongarch_aes_gcm_encrypt(const unsigned char *, unsigned char *,
	    size_t, const void *, unsigned char *, uint64_t *);
size_t	ossl_loongarch_aes_gcm_decrypt(const unsigned char *, unsigned char *,
	    size_t, const void *, unsigned char *, uint64_t *);
void	ossl_gcm_init(__uint128_t Htable[16], uint64_t Xi[2]);
void	ossl_gcm_gmult(uint64_t Xi[2], const __uint128_t Htable[16]);
void	ossl_gcm_ghash(uint64_t Xi[2], const __uint128_t Htable[16],
	    const void *in, size_t len);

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
	unsigned char ctr[16], ecount[16];
	uint32_t c;
	size_t i;

	memcpy(ctr, iv, sizeof(ctr));
	while (blocks > 0) {
		vpaes_encrypt(ctr, ecount, ks);
		for (i = 0; i < 16; i++)
			out[i] = in[i] ^ ecount[i];
		c = ((uint32_t)ctr[12] << 24) | ((uint32_t)ctr[13] << 16) |
		    ((uint32_t)ctr[14] << 8) | (uint32_t)ctr[15];
		c++;
		ctr[12] = (unsigned char)(c >> 24);
		ctr[13] = (unsigned char)(c >> 16);
		ctr[14] = (unsigned char)(c >> 8);
		ctr[15] = (unsigned char)c;
		in += 16;
		out += 16;
		blocks--;
	}
}

size_t
ossl_loongarch_aes_gcm_encrypt(const unsigned char *in __unused,
    unsigned char *out __unused, size_t len __unused, const void *key __unused,
    unsigned char ivec[16] __unused, uint64_t *Xi __unused)
{

	return (0);
}

size_t
ossl_loongarch_aes_gcm_decrypt(const unsigned char *in __unused,
    unsigned char *out __unused, size_t len __unused, const void *key __unused,
    unsigned char ivec[16] __unused, uint64_t *Xi __unused)
{

	return (0);
}

static void
ghash_mul(unsigned char x[16], const unsigned char h[16])
{
	unsigned char z[16], v[16], lsb;
	int i, j;

	memset(z, 0, sizeof(z));
	memcpy(v, h, sizeof(v));
	for (i = 0; i < 128; i++) {
		if ((x[i >> 3] & (1U << (7 - (i & 7)))) != 0) {
			for (j = 0; j < 16; j++)
				z[j] ^= v[j];
		}
		lsb = v[15] & 1;
		for (j = 15; j > 0; j--)
			v[j] = (v[j] >> 1) | ((v[j - 1] & 1) << 7);
		v[0] >>= 1;
		if (lsb != 0)
			v[0] ^= 0xe1;
	}
	memcpy(x, z, 16);
}

void
ossl_gcm_init(__uint128_t Htable[16], uint64_t Xi[2])
{
	unsigned char *h;
	unsigned int i;

	h = (unsigned char *)Htable;
	for (i = 0; i < 8; i++) {
		h[i] = (unsigned char)(Xi[0] >> (56 - 8 * i));
		h[8 + i] = (unsigned char)(Xi[1] >> (56 - 8 * i));
	}
}

void
ossl_gcm_gmult(uint64_t Xi[2], const __uint128_t Htable[16])
{

	ghash_mul((unsigned char *)Xi, (const unsigned char *)Htable);
}

void
ossl_gcm_ghash(uint64_t Xi[2], const __uint128_t Htable[16],
    const void *in, size_t len)
{
	const unsigned char *p = in;
	unsigned char *x = (unsigned char *)Xi;
	const unsigned char *h = (const unsigned char *)Htable;
	size_t i;

	while (len >= 16) {
		for (i = 0; i < 16; i++)
			x[i] ^= p[i];
		ghash_mul(x, h);
		p += 16;
		len -= 16;
	}
}
