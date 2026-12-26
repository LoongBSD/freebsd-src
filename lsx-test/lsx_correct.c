/*-
 * lsx_correct.c -- LoongArch LSX/LASX 功能正确性自检（带运行时门控）
 *
 * 计算 out[i] = a[i]*b[i] + c[i] (float)，用标量 double 参照比对。
 *  - 内核未放行 LSX/LASX (AT_HWCAP 无该位) -> 该档 SKIP，不执行向量指令
 *  - 放行但结果不符 -> FAIL（硬件/内核状态保存问题）
 * 覆盖: fmul/vfadd (LSX), vf.fmadd (LASX)。
 *
 * build: clang -O2 -mlsx -mlasx -o lsx_correct lsx_correct.c -lm
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "la_hwcap.h"

#if defined(__loongarch_sx)
#include <lsxintrin.h>
#define HAVE_LSX 1
#endif
#if defined(__loongarch_asx)
#include <lasxintrin.h>
#define HAVE_LASX 1
#endif

#define N 4096  /* 可被 4 和 8 整除 */

int main(void)
{
	float *a, *b, *c, *ref, *out;
	posix_memalign((void **)&a, 64, N * sizeof(float));
	posix_memalign((void **)&b, 64, N * sizeof(float));
	posix_memalign((void **)&c, 64, N * sizeof(float));
	posix_memalign((void **)&ref, 64, N * sizeof(float));
	posix_memalign((void **)&out, 64, N * sizeof(float));

	printf("AT_HWCAP: FP=%d LSX=%d LASX=%d\n",
	    la_have_fp(), la_have_lsx(), la_have_lasx());

	for (int i = 0; i < N; i++) {
		a[i] = (float)(i * 0.5) - 100.0f;
		b[i] = 1.0f / (float)(i + 1);
		c[i] = (float)(i % 7) * 0.25f;
		ref[i] = (float)((double)a[i] * (double)b[i] + (double)c[i]);
	}

	int rc = 0;
	long fails = 0;
	double maxerr = 0;

#if defined(HAVE_LSX)
	if (!la_have_lsx()) {
		printf("LSX mul+add : SKIP (内核未放行 LSX, machdep.allow_lsx=0 或无该 hwcap)\n");
	} else {
		fails = 0; maxerr = 0;
		memset(out, 0, N * sizeof(float));
		for (int i = 0; i < N; i += 4) {
			__m128 va = (__m128)__lsx_vld(&a[i], 0);
			__m128 vb = (__m128)__lsx_vld(&b[i], 0);
			__m128 vc = (__m128)__lsx_vld(&c[i], 0);
			__m128 vd = __lsx_vfmul_s(va, vb);
			vd = __lsx_vfadd_s(vd, vc);
			__lsx_vst((__m128i)vd, &out[i], 0);
		}
		for (int i = 0; i < N; i++) {
			double e = fabs((double)out[i] - (double)ref[i]);
			if (e > 1e-3) {
				if (fails < 5)
					printf("LSX i=%d got=%.6f exp=%.6f err=%g\n",
					    i, out[i], ref[i], e);
				fails++;
			}
			if (e > maxerr) maxerr = e;
		}
		printf("LSX mul+add : %s  fails=%ld maxerr=%g\n",
		    fails ? "FAIL" : "PASS", fails, maxerr);
		if (fails) rc = 1;
	}
#else
	printf("LSX         : not built (需要 -mlsx)\n");
#endif

#if defined(HAVE_LASX)
	if (!la_have_lasx()) {
		printf("LASX fmadd  : SKIP (内核未放行 LASX, machdep.allow_lasx=0 或无该 hwcap)\n");
	} else {
		fails = 0; maxerr = 0;
		memset(out, 0, N * sizeof(float));
		for (int i = 0; i < N; i += 8) {
			__m256 va = (__m256)__lasx_xvld(&a[i], 0);
			__m256 vb = (__m256)__lasx_xvld(&b[i], 0);
			__m256 vc = (__m256)__lasx_xvld(&c[i], 0);
			__m256 vd = __lasx_xvfmadd_s(va, vb, vc);
			__lasx_xvst((__m256i)vd, &out[i], 0);
		}
		for (int i = 0; i < N; i++) {
			double e = fabs((double)out[i] - (double)ref[i]);
			if (e > 1e-3) {
				if (fails < 5)
					printf("LASX i=%d got=%.6f exp=%.6f err=%g\n",
					    i, out[i], ref[i], e);
				fails++;
			}
			if (e > maxerr) maxerr = e;
		}
		printf("LASX fmadd  : %s  fails=%ld maxerr=%g\n",
		    fails ? "FAIL" : "PASS", fails, maxerr);
		if (fails) rc = 1;
	}
#else
	printf("LASX        : not built (需要 -mlasx)\n");
#endif

	free(a); free(b); free(c); free(ref); free(out);
	return (rc);
}
