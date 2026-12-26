/*-
 * lsx_ptrace.c -- PT_GETREGSET/PT_SETREGSET(NT_LOONGARCH_LSX/LASX) 环路测试
 *
 * 命中 sys/loongarch/loongarch/elf_machdep.c 的
 *   loongarch_get/set_lsxregset / loongarch_get/set_lasxregset
 * (调试器/core dump 读写的 pcb_vregs 路径)，并顺带验证 attach 时
 * exception.S 把用户态 LSX 快照进 pcb 的功能。
 *
 * 关键: 子进程 PT_TRACE_ME 后必须先 raise(SIGSTOP) 真正停下，
 *       父进程 waitpid 才会返回；否则 waitpid 永久阻塞。
 *
 * build: cc -O2 -std=gnu11 -mlsx -mlasx -o lsx_ptrace lsx_ptrace.c
 * run  : ./lsx_ptrace
 */
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <machine/reg.h>
#include "la_hwcap.h"

#if defined(__loongarch_sx)
#include <lsxintrin.h>
#endif
#if defined(__loongarch_asx)
#include <lasxintrin.h>
#endif

#ifndef NT_LOONGARCH_LSX
#define NT_LOONGARCH_LSX 0xa02
#endif
#ifndef NT_LOONGARCH_LASX
#define NT_LOONGARCH_LASX 0xa03
#endif

static void
child_body(void)
{
	/* 先各跑一次 LSX/LASX，置 PCB_FP_{,LSX_,LASX_}STARTED，
	 * 好让内核把向量寄存器换出到 pcb，父进程才有东西可读。 */
#if defined(__loongarch_sx)
	if (la_have_lsx()) {
		static const unsigned int seed[4] __attribute__((aligned(16))) =
		    { 0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff00 };
		unsigned int out[4] __attribute__((aligned(16)));
		__m128i v = __lsx_vld(seed, 0);
		v = __lsx_vadd_w(v, v);
		__lsx_vst(v, out, 0);
		(void)out;
	}
#endif
#if defined(__loongarch_asx)
	if (la_have_lasx()) {
		static const unsigned int s8[8] __attribute__((aligned(32))) =
		    { 1, 2, 3, 4, 5, 6, 7, 8 };
		unsigned int o8[8] __attribute__((aligned(32)));
		__m256i x = __lasx_xvld(s8, 0);
		x = __lasx_xvadd_w(x, x);
		__lasx_xvst(x, o8, 0);
		(void)o8;
	}
#endif

	raise(SIGSTOP);   /* 显式停下：这是让父进程 waitpid 能返回的关键 */
	for (;;)          /* 停在 stopped 态，等父进程操作 regset */
		pause();
}

static int
test_lsx(pid_t pid)
{
	struct lsxreg r, w;
	struct iovec io;

	memset(&r, 0, sizeof r);
	io.iov_base = &r;
	io.iov_len = sizeof r;
	errno = 0;
	if (ptrace(PT_GETREGSET, pid, (caddr_t)&io, NT_LOONGARCH_LSX) != 0) {
		printf("LSX  PT_GETREGSET: ERR %s\n", strerror(errno));
		return (1);
	}
	int nonzero = 0;
	for (int i = 0; i < 64; i++)
		if (r.xr_regs[i] != 0) {
			nonzero = 1;
			break;
		}
	printf("LSX  初次 GET: %s (%s)\n", nonzero ? "非零" : "全零",
	    nonzero ? "内核已把子进程 LSX 快照进 pcb" : "LSX_STARTED 未置位");

	for (int i = 0; i < 64; i++)
		w.xr_regs[i] = 0xfeedc0de00000000ULL + (unsigned long)i;
	io.iov_base = &w;
	if (ptrace(PT_SETREGSET, pid, (caddr_t)&io, NT_LOONGARCH_LSX) != 0) {
		printf("LSX  PT_SETREGSET: ERR %s\n", strerror(errno));
		return (1);
	}
	memset(&r, 0, sizeof r);
	io.iov_base = &r;
	io.iov_len = sizeof r;
	if (ptrace(PT_GETREGSET, pid, (caddr_t)&io, NT_LOONGARCH_LSX) != 0) {
		printf("LSX  PT_GETREGSET(2): ERR %s\n", strerror(errno));
		return (1);
	}
	int ok = (memcmp(&r, &w, sizeof r) == 0);
	printf("LSX  SET->GET 环路: %s\n", ok ? "PASS" : "FAIL");
	return (ok ? 0 : 1);
}

static int
test_lasx(pid_t pid)
{
	struct lasxreg r, w;
	struct iovec io;

	memset(&r, 0, sizeof r);
	io.iov_base = &r;
	io.iov_len = sizeof r;
	errno = 0;
	if (ptrace(PT_GETREGSET, pid, (caddr_t)&io, NT_LOONGARCH_LASX) != 0) {
		printf("LASX PT_GETREGSET: ERR %s\n", strerror(errno));
		return (1);
	}
	int nonzero = 0;
	for (int i = 0; i < 128; i++)
		if (r.xr_regs[i] != 0) {
			nonzero = 1;
			break;
		}
	printf("LASX 初次 GET: %s\n", nonzero ? "非零" : "全零");

	for (int i = 0; i < 128; i++)
		w.xr_regs[i] = 0x5eb24f2c00000000ULL + (unsigned long)i;
	io.iov_base = &w;
	if (ptrace(PT_SETREGSET, pid, (caddr_t)&io, NT_LOONGARCH_LASX) != 0) {
		printf("LASX PT_SETREGSET: ERR %s\n", strerror(errno));
		return (1);
	}
	memset(&r, 0, sizeof r);
	io.iov_base = &r;
	io.iov_len = sizeof r;
	if (ptrace(PT_GETREGSET, pid, (caddr_t)&io, NT_LOONGARCH_LASX) != 0) {
		printf("LASX PT_GETREGSET(2): ERR %s\n", strerror(errno));
		return (1);
	}
	int ok = (memcmp(&r, &w, sizeof r) == 0);
	printf("LASX SET->GET 环路: %s\n", ok ? "PASS" : "FAIL");
	return (ok ? 0 : 1);
}

int
main(void)
{
	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		return (2);
	}
	if (pid == 0) {
		if (ptrace(PT_TRACE_ME, 0, NULL, 0) != 0)
			_exit(20);
		child_body();
		_exit(0);
	}

	/* 兜底: 万一父进程卡在 ptrace/waitpid，15s 后自杀，不拖住终端。 */
	alarm(15);

	int status;
	if (waitpid(pid, &status, 0) < 0) {
		perror("waitpid");
		kill(pid, SIGKILL);
		return (2);
	}
	if (!WIFSTOPPED(status)) {
		printf("子进程未进入 stopped (status=0x%x)，跳过 regset 测试\n", status);
		kill(pid, SIGKILL);
		waitpid(pid, &status, 0);
		alarm(0);
		return (2);
	}

	int rc = 0;
	if (la_have_lsx())
		rc |= test_lsx(pid);
	else
		printf("LSX  ptrace regset: SKIP (内核未放行 LSX)\n");
	if (la_have_lasx())
		rc |= test_lasx(pid);
	else
		printf("LASX ptrace regset: SKIP (内核未放行 LASX)\n");

	ptrace(PT_DETACH, pid, (caddr_t)1, 0);
	kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
	alarm(0);
	return (rc);
}
