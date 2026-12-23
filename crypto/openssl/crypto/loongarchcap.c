/*
 * Copyright 2022-2026 The OpenSSL Project Authors. All Rights Reserved.
 *
 * Licensed under the Apache License 2.0 (the "License").  You may not use
 * this file except in compliance with the License.  You can obtain a copy
 * in the file LICENSE in the source distribution or at
 * https://www.openssl.org/source/license.html
 */
#include <sys/auxv.h>
#include "internal/cryptlib.h"
#include "loongarch_arch.h"

unsigned int OPENSSL_loongarch_hwcap_P = 0;

#if defined(__GNUC__)
__attribute__((constructor))
#endif
void OPENSSL_cpuid_setup(void)
{
    static int trigger = 0;

    if (trigger)
        return;
    trigger = 1;

#if defined(__FreeBSD__)
    unsigned long hwcap;

    if (elf_aux_info(AT_HWCAP, &hwcap, sizeof(hwcap)) == 0)
        OPENSSL_loongarch_hwcap_P = (unsigned int)hwcap;
#else
    OPENSSL_loongarch_hwcap_P = getauxval(AT_HWCAP);
#endif
}
