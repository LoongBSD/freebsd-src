/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef __OSSL_LOONGARCH__
#define	__OSSL_LOONGARCH__

#include <crypto/openssl/ossl.h>
#include <crypto/openssl/ossl_cipher.h>
#include <crypto/openssl/loongarch_arch.h>

ossl_cipher_encrypt_t vpaes_cbc_encrypt;
ossl_cipher_setkey_t vpaes_set_encrypt_key;
ossl_cipher_setkey_t vpaes_set_decrypt_key;

void	vpaes_encrypt(const unsigned char *, unsigned char *, const void *);
void	vpaes_decrypt(const unsigned char *, unsigned char *, const void *);

#define	AES_CBC_ENCRYPT	vpaes_cbc_encrypt

#endif /* !__OSSL_LOONGARCH__ */
