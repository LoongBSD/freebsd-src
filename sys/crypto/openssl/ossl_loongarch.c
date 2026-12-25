/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/param.h>
#include <sys/types.h>
#include <sys/libkern.h>

#include <machine/cpu.h>
#include <machine/elf.h>
#include <machine/md_var.h>

#include <crypto/openssl/ossl.h>
#include <crypto/openssl/ossl_aes_gcm.h>
#include <crypto/openssl/ossl_cipher.h>
#include <crypto/openssl/loongarch_arch.h>
#include <crypto/openssl/ossl_loongarch.h>

unsigned int OPENSSL_loongarch_hwcap_P;

ossl_cipher_setkey_t ossl_aes_gcm_setkey;

void
ossl_cpuid(struct ossl_softc *sc)
{
	unsigned long hwcap;

	hwcap = elf_hwcap;
	OPENSSL_loongarch_hwcap_P = 0;
	/*
	 * Only advertise SIMD support that the running kernel actually enables
	 * in CSR.EUEN; elf_hwcap alone can include LASX on a kernel built
	 * without __loongarch_asx, which would fault in ChaCha20_ctr32.
	 */
	if ((hwcap & (LA_HWCAP_LSX | LA_HWCAP_UAL)) ==
	    (LA_HWCAP_LSX | LA_HWCAP_UAL) &&
	    (la_kernel_euen & LA_CSR_EUEN_SXE) != 0)
		OPENSSL_loongarch_hwcap_P |= LOONGARCH_HWCAP_LSX;
	if ((hwcap & (LA_HWCAP_LASX | LA_HWCAP_UAL)) ==
	    (LA_HWCAP_LASX | LA_HWCAP_UAL) &&
	    (la_kernel_euen & LA_CSR_EUEN_ASXE) != 0)
		OPENSSL_loongarch_hwcap_P |= LOONGARCH_HWCAP_LASX;

	if ((OPENSSL_loongarch_hwcap_P & LOONGARCH_HWCAP_LSX) == 0) {
		sc->has_aes = false;
		sc->has_aes_gcm = false;
		return;
	}

	sc->has_aes = true;
	ossl_cipher_aes_cbc.set_encrypt_key = vpaes_set_encrypt_key;
	ossl_cipher_aes_cbc.set_decrypt_key = vpaes_set_decrypt_key;

	sc->has_aes_gcm = true;
	ossl_cipher_aes_gcm.set_encrypt_key = ossl_aes_gcm_setkey;
	ossl_cipher_aes_gcm.set_decrypt_key = ossl_aes_gcm_setkey;
}
