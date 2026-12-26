/*-
 * lsx_bench.c -- 点积吞吐: 标量 FP vs LSX vs LASX（带运行时门控）
 *
 * 同一数据、同一算法，分别用标量 / LSX / LASX 计算 dot(x,y)，量化
 * "开 / 不开 LSX-LASX" 的性能差异。若内核未放行 (AT_HWCAP 无位)，
 * 对应档打印 SKIP，不会执行向量指令。
 *
 * build: clang -O2 -mlsx -mlasx -o lsx_bench lsx_bench.c -lm
 * run  : ./lsx_bench [每档秒数, 默认0.5]
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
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

#define LEN (1 << 16) /* 65536 floats，可被 16/32 整除 */

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (t.tv_sec + t.tv_nsec / 1e9);
}

static double dot_scalar(const float *x, const float *y)
{
	double s = 0;
	for (int i = 0; i < LEN; i++)
		s += (double)x[i] * (double)y[i];
	return (s);
}

#if defined(HAVE_LSX)
__attribute__((noinline)) static double dot_lsx(const float *x, const float *y)
{
	static const float zf[4] __attribute__((aligned(16))) = {0, 0, 0, 0};
	__m128 z = (__m128)__lsx_vld(zf, 0);
	__m128 s0 = z, s1 = z, s2 = z, s3 = z;
	for (int i = 0; i < LEN; i += 16) {
		s0 = __lsx_vfadd_s(s0, __lsx_vfmul_s((__m128)__lsx_vld(x + i, 0),
		    (__m128)__lsx_vld(y + i, 0)));
		s1 = __lsx_vfadd_s(s1, __lsx_vfmul_s((__m128)__lsx_vld(x + i + 4, 0),
		    (__m128)__lsx_vld(y + i + 4, 0)));
		s2 = __lsx_vfadd_s(s2, __lsx_vfmul_s((__m128)__lsx_vld(x + i + 8, 0),
		    (__m128)__lsx_vld(y + i + 8, 0)));
		s3 = __lsx_vfadd_s(s3, __lsx_vfmul_s((__m128)__lsx_vld(x + i + 12, 0),
		    (__m128)__lsx_vld(y + i + 12, 0)));
	}
	s0 = __lsx_vfadd_s(__lsx_vfadd_s(s0, s1), __lsx_vfadd_s(s2, s3));
	float tmp[4] __attribute__((aligned(16)));
	__lsx_vst((__m128i)s0, tmp, 0);
	return ((double)tmp[0] + tmp[1] + tmp[2] + tmp[3]);
}
#endif

#if defined(HAVE_LASX)
__attribute__((noinline)) static double dot_lasx(const float *x, const float *y)
{
	static const float zf[8] __attribute__((aligned(32))) =
	    {0, 0, 0, 0, 0, 0, 0, 0};
	__m256 z = (__m256)__lasx_xvld(zf, 0);
	__m256 s0 = z, s1 = z, s2 = z, s3 = z;
	for (int i = 0; i < LEN; i += 32) {
		s0 = __lasx_xvfadd_s(s0, __lasx_xvfmul_s((__m256)__lasx_xvld(x + i, 0),
		    (__m256)__lasx_xvld(y + i, 0)));
		s1 = __lasx_xvfadd_s(s1, __lasx_xvfmul_s((__m256)__lasx_xvld(x + i + 8, 0),
		    (__m256)__lasx_xvld(y + i + 8, 0)));
		s2 = __lasx_xvfadd_s(s2, __lasx_xvfmul_s((__m256)__lasx_xvld(x + i + 16, 0),
		    (__m256)__lasx_xvld(y + i + 16, 0)));
		s3 = __lasx_xvfadd_s(s3, __lasx_xvfmul_s((__m256)__lasx_xvld(x + i + 24, 0),
		    (__m256)__lasx_xvld(y + i + 24, 0)));
	}
	s0 = __lasx_xvfadd_s(__lasx_xvfadd_s(s0, s1), __lasx_xvfadd_s(s2, s3));
	float tmp[8] __attribute__((aligned(32)));
	__lasx_xvst((__m256i)s0, tmp, 0);
	double r = 0;
	for (int k = 0; k < 8; k++)
		r += tmp[k];
	return (r);
}
#endif

typedef double (*dotfn)(const float *, const float *);

static double run_dot(dotfn fn, const float *x, const float *y, double *val, double dur)
{
	double t0 = now();
	long it = 0;
	double v = 0;
	do {
		v = fn(x, y);
		it++;
	} while (now() - t0 < dur);
	double dt = now() - t0;
	*val = v;
	return (2.0 * LEN * (double)it / dt / 1e9); /* GFLOP/s: 每元素 mul+add */
}

int main(int argc, char **argv)
{
	double dur = (argc > 1) ? atof(argv[1]) : 0.5;
	float *x, *y;
	posix_memalign((void **)&x, 64, LEN * sizeof(float));
	posix_memalign((void **)&y, 64, LEN * sizeof(float));
	for (int i = 0; i < LEN; i++) {
		x[i] = (float)((i % 101) - 50) / 50.0f;
		y[i] = (float)((i % 37) - 18) / 18.0f;
	}

	printf("AT_HWCAP: FP=%d LSX=%d LASX=%d\n",
	    la_have_fp(), la_have_lsx(), la_have_lasx());

	double v, gv;
	double gs = run_dot(dot_scalar, x, y, &v, dur);
	gv = v;
	printf("scalar FP : %8.3f GFLOP/s   (ref dot=%.4f)\n", gs, gv);

#if defined(HAVE_LSX)
	if (!la_have_lsx()) {
		printf("LSX (128b): SKIP (内核未放行 LSX)\n");
	} else {
		double gl = run_dot(dot_lsx, x, y, &v, dur);
		double rel = fabs((v - gv) / (gv != 0 ? gv : 1));
		printf("LSX (128b): %8.3f GFLOP/s   speedup=%.2fx   |dot-rel-err|=%.2e %s\n",
		    gl, gl / gs, rel, rel < 5e-3 ? "[数值一致]" : "[注意:差异偏大]");
	}
#else
	printf("LSX       : not built (需要 -mlsx)\n");
#endif

#if defined(HAVE_LASX)
	if (!la_have_lasx()) {
		printf("LASX(256b): SKIP (内核未放行 LASX)\n");
	} else {
		double ga = run_dot(dot_lasx, x, y, &v, dur);
		double rel = fabs((v - gv) / (gv != 0 ? gv : 1));
		printf("LASX(256b): %8.3f GFLOP/s   speedup=%.2fx   |dot-rel-err|=%.2e %s\n",
		    ga, ga / gs, rel, rel < 5e-3 ? "[数值一致]" : "[注意:差异偏大]");
	}
#else
	printf("LASX      : not built (需要 -mlasx)\n");
#endif

	free(x); free(y);
	return (0);
}
