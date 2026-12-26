/*-
 * lsx_stress.c -- 多线程抢占下的 LSX 状态保存/恢复正确性(内核路径)
 *
 * 每个线程维护一组"常驻寄存器"的 LSX 累加器，在一段 200k 次、无函数调用的
 * 内层紧循环里连续 __lsx_vadd_w。这段时间里定时器抢占几乎必然落在循环中间，
 * 于是内核必须把该线程的 LSX 寄存器换出、切回时再换入(exception.S 快照 +
 * 懒启用 trap + pcb_vregs)。若保存/恢复有 bug，累加结果就会偏离期望值。
 *
 * build: clang -O2 -mlsx -mlasx -o lsx_stress lsx_stress.c -lpthread
 * run  : ./lsx_stress [秒数, 默认3]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sched.h>
#include <pthread.h>
#include <unistd.h>
#include "la_hwcap.h"

#if defined(__loongarch_sx)
#include <lsxintrin.h>
#define HAVE_LSX 1
#endif

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (t.tv_sec + t.tv_nsec / 1e9);
}

static volatile double g_until;
static volatile int g_bad;
static volatile long g_batches;
static int g_inner = 200000;

struct arg {
	int id;
};

#if defined(HAVE_LSX)
static void *worker(void *p)
{
	struct arg *a = p;
	unsigned int basev[4] __attribute__((aligned(16)));
	unsigned int stepv[4] __attribute__((aligned(16)));
	for (int j = 0; j < 4; j++) {
		basev[j] = (unsigned int)(1000 + a->id);
		stepv[j] = (unsigned int)(1 + a->id + j);
	}
	__m128i step = __lsx_vld(stepv, 0);
	__m128i init = __lsx_vld(basev, 0);

	while (now() < g_until) {
		/* 4 个累加器 + step：至少 5 个向量寄存器保持"活着"整个内层循环 */
		__m128i a0 = init, a1 = init, a2 = init, a3 = init;
		for (int k = 0; k < g_inner; k++) {
			a0 = __lsx_vadd_w(a0, step);
			a1 = __lsx_vadd_w(a1, step);
			a2 = __lsx_vadd_w(a2, step);
			a3 = __lsx_vadd_w(a3, step);
		}
		unsigned int o[4] __attribute__((aligned(16)));
		__lsx_vst(a0, o, 0);
		for (int j = 0; j < 4; j++) {
			unsigned int exp = basev[j] + stepv[j] * (unsigned int)g_inner;
			if (o[j] != exp) {
				printf("t%d lane%d got=%u exp=%u  <== LSX 被抢占破坏?\n",
				    a->id, j, o[j], exp);
				g_bad = 1;
			}
		}
		__atomic_fetch_add(&g_batches, 1, __ATOMIC_RELAXED);
		sched_yield();
	}
	return (NULL);
}
#endif

int main(int argc, char **argv)
{
	double secs = (argc > 1) ? atof(argv[1]) : 3.0;
#if !defined(HAVE_LSX)
	printf("lsx_stress: not built (需要 -mlsx)\n");
	return (2);
#else
	if (!la_have_lsx()) {
		printf("lsx_stress: SKIP (内核未放行 LSX, AT_HWCAP 无 LSX 位)\n");
		return (0);
	}
	long nproc = sysconf(_SC_NPROCESSORS_ONLN);
	if (nproc < 1)
		nproc = 4;
	int nthreads = (int)(4 * nproc);
	pthread_t *th = calloc(nthreads, sizeof(*th));
	struct arg *args = calloc(nthreads, sizeof(*args));

	g_until = now() + secs;
	printf("lsx_stress: %d 线程 x %d 内层累加, %.1fs (强制抢占下校验每线程 LSX 值)\n",
	    nthreads, g_inner, secs);
	for (int i = 0; i < nthreads; i++) {
		args[i].id = i;
		pthread_create(&th[i], NULL, worker, &args[i]);
	}
	for (int i = 0; i < nthreads; i++)
		pthread_join(th[i], NULL);

	printf("lsx_stress: batches=%ld  result=%s\n", g_batches,
	    g_bad ? "FAIL (检测到 LSX 寄存器串扰)" : "PASS");
	free(th);
	free(args);
	return (g_bad ? 1 : 0);
#endif
}
