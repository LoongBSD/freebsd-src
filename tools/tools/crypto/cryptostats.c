/*-
 * Copyright (c) 2002, 2003	Sam Leffler, Errno Consulting
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/*
 * Little program to dump the crypto statistics block and, optionally,
 * zero all the stats.
 */

#include <sys/types.h>
#include <sys/sysctl.h>

#include <crypto/cryptodev.h>

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int
main(int argc, char *argv[])
{
	struct cryptostats stats;
	size_t slen;

	slen = sizeof (stats);
	if (sysctlbyname("kern.crypto.stats", &stats, &slen, NULL, 0) < 0)
		err(1, "kern.crypto.stats");

	if (argc > 1 &&
	    (strcmp(argv[1], "-z") == 0 || strcmp(argv[1], "-Z") == 0)) {
		bzero(&stats, sizeof (stats));
		if (sysctlbyname("kern.crypto.stats", NULL, NULL,
		    &stats, sizeof (stats)) < 0)
			err(1, "kern.crypto.stats");
		exit(0);
	}

	printf("%ju symmetric crypto ops (%ju errors, "
	    "%ju times driver blocked)\n",
	    (uintmax_t)stats.cs_ops, (uintmax_t)stats.cs_errs,
	    (uintmax_t)stats.cs_blocks);
	printf("%ju key ops (%ju errors, %ju times driver blocked)\n",
	    (uintmax_t)stats.cs_kops, (uintmax_t)stats.cs_kerrs,
	    (uintmax_t)stats.cs_kblocks);
	printf("%ju crypto dispatch thread activations\n",
	    (uintmax_t)stats.cs_intrs);
	printf("%ju crypto return thread activations\n",
	    (uintmax_t)stats.cs_rets);
	return 0;
}
