/*-
 * la_hwcap.h -- 运行时判断内核是否已放行 FP/LSX/LASX
 *
 * 关键: elf_aux_info(AT_HWCAP) 反映的是内核真正允许的能力。
 * 当 machdep.allow_lsx=0 / allow_lasx=0 时，identcpu.c 会把对应
 * LA_HWCAP_LSX / LA_HWCAP_LASX 位从 elf_hwcap 里清掉，因此这里
 * 读到 0 == 执行 LSX 指令会 SIGILL。测试据此 SKIP，而不是崩。
 */
#ifndef LA_HWCAP_H
#define LA_HWCAP_H

#include <sys/auxv.h>
#include <machine/elf.h>

#ifndef AT_HWCAP
#define AT_HWCAP 6
#endif
#ifndef LA_HWCAP_FPU
#define LA_HWCAP_FPU (1UL << 3)
#endif
#ifndef LA_HWCAP_LSX
#define LA_HWCAP_LSX (1UL << 4)
#endif
#ifndef LA_HWCAP_LASX
#define LA_HWCAP_LASX (1UL << 5)
#endif

static inline unsigned long
la_hwcap(void)
{
	unsigned long h = 0;
	elf_aux_info(AT_HWCAP, &h, sizeof(h));
	return (h);
}
static inline int la_have_fp(void)  { return (la_hwcap() & LA_HWCAP_FPU)  != 0; }
static inline int la_have_lsx(void) { return (la_hwcap() & LA_HWCAP_LSX)  != 0; }
static inline int la_have_lasx(void){ return (la_hwcap() & LA_HWCAP_LASX) != 0; }

#endif /* LA_HWCAP_H */
