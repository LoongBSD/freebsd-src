/*-
 * lsx_signal.c -- SIGALRM 风暴下 LSX 累加的正确性(sigreturn 保存/恢复)
 *
 * 主线程在一段常驻寄存器 LSX 循环里做固定次数累加；定时器以 ~5000/s 抛
 * SIGALRM，处理函数本身也跑 LSX 运算(污染 $v/$f 寄存器)。循环结束校验累加值。
 * 若内核在 signal 帧里没正确保存/恢复 LSX(mcontext mc_simd 的 LSX magic 路径)，
 * 循环里的寄存器累加器就会被 handler 的值顶掉 -> 校验失败。
 *
 * build: clang -O2 -mlsx -mlasx -o lsx_signal lsx_signal.c -lm
 * run  : ./lsx_signal [秒数, 默认2]
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>   /* struct itimerval / setitimer / ITIMER_REAL */
#include <signal.h>
#include <string.h>
#include "la_hwcap.h"

#if defined(__loongarch_sx)
#include <lsxintrin.h>
#define HAVE_LSX 1
#endif

static volatile sig_atomic_t g_signals = 0;
static double g_until;
static int g_inner = 100000;

#if defined(HAVE_LSX)
static void handler(int signo)
{
	(void)signo;
	g_signals++;
	/* 用 LSX 做点运算，故意覆盖向量寄存器；返回时内核负责恢复被打断的现场 */
	static const unsigned int poison[4] __attribute__((aligned(16))) =
	    {0xdeadbeef, 0x11111111, 0x22222222, 0x33333333};
	__m128i v = __lsx_vld(poison, 0);
	for (int t = 0; t < 64; t++)
		v = __lsx_vadd_w(v, v);
	unsigned int sink[4] __attribute__((aligned(16)));
	__lsx_vst(v, sink, 0);
	(void)sink;
}
#endif

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (t.tv_sec + t.tv_nsec / 1e9);
}

int main(int argc, char **argv)
{
	double secs = (argc > 1) ? atof(argv[1]) : 2.0;
#if !defined(HAVE_LSX)
	printf("lsx_signal: not built (需要 -mlsx)\n");
	return (2);
#else
	if (!la_have_lsx()) {
		printf("lsx_signal: SKIP (内核未放行 LSX, AT_HWCAP 无 LSX 位)\n");
		return (0);
	}
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handler;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;
	if (sigaction(SIGALRM, &sa, NULL) != 0) {
		perror("sigaction");
		return (2);
	}

	struct itimerval it;
	it.it_interval.tv_sec = 0;
	it.it_interval.tv_usec = 200; /* ~5000 Hz */
	it.it_value = it.it_interval;
	setitimer(ITIMER_REAL, &it, NULL);

	unsigned int basev[4] __attribute__((aligned(16))) = {1, 2, 3, 4};
	unsigned int stepv[4] __attribute__((aligned(16))) = {5, 7, 11, 13};
	__m128i step = __lsx_vld(stepv, 0);
	__m128i init = __lsx_vld(basev, 0);

	g_until = now() + secs;
	long rounds = 0, mism = 0;
	printf("lsx_signal: SIGALRM ~5000/s x LSX-累加, %.1fs\n", secs);
	while (now() < g_until) {
		__m128i acc = init;
		for (int k = 0; k < g_inner; k++)
			acc = __lsx_vadd_w(acc, step); /* 常驻寄存器，随时被信号打断 */
		unsigned int got[4] __attribute__((aligned(16)));
		__lsx_vst(acc, got, 0);
		for (int j = 0; j < 4; j++) {
			unsigned int exp = basev[j] + stepv[j] * (unsigned int)g_inner;
			if (got[j] != exp) {
				if (mism < 5)
					printf("round%ld lane%d got=%u exp=%u <== sigreturn 未恢复 LSX?\n",
					    rounds, j, got[j], exp);
				mism++;
			}
		}
		rounds++;
	}
	it.it_interval.tv_sec = it.it_interval.tv_usec = 0;
	it.it_value = it.it_interval;
	setitimer(ITIMER_REAL, &it, NULL);

	printf("lsx_signal: signals=%ld rounds=%ld mismatches=%ld result=%s\n",
	    (long)g_signals, rounds, mism, mism ? "FAIL" : "PASS");
	return (mism ? 1 : 0);
#endif
}
