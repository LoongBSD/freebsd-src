# Makefile -- LoongArch LSX/LASX 测试样例
#
# 前提: 使用带 LoongArch64 目标的 clang (你已 build 的 LLVM)
# 重要: 在 /usr/src 下 make 会被 /usr/src/Makefile.inc 预置 CFLAGS，
#       这里用 += 强制追加 -mlsx -mlasx，保证 SIMD 一定编进去。
# 建议: 最好在本目录之外(如 /root/lsx-test)编译，避免 objdir 把产物丢到 /usr/obj。
#   cp -R /usr/src/lsx-test /root/lsx-test && cd /root/lsx-test && make && sh run.sh

CC      ?= cc
TARGET  ?=
SIMD    ?= -mlsx -mlasx
# += 保留继承的 CFLAGS(-O2 等)，再补上必需的标准与 SIMD 开关
CFLAGS  += $(TARGET) -std=gnu11 $(SIMD)
LDLIBS  ?= -lm -lpthread

BINS = lsx_correct lsx_bench lsx_stress lsx_signal lsx_ptrace

all: $(BINS)

lsx_correct: lsx_correct.c la_hwcap.h
	$(CC) $(CFLAGS) -o $@ lsx_correct.c $(LDLIBS)
lsx_bench: lsx_bench.c la_hwcap.h
	$(CC) $(CFLAGS) -o $@ lsx_bench.c $(LDLIBS)
lsx_stress: lsx_stress.c la_hwcap.h
	$(CC) $(CFLAGS) -o $@ lsx_stress.c $(LDLIBS)
lsx_signal: lsx_signal.c la_hwcap.h
	$(CC) $(CFLAGS) -o $@ lsx_signal.c $(LDLIBS)
lsx_ptrace: lsx_ptrace.c la_hwcap.h
	$(CC) $(CFLAGS) -o $@ lsx_ptrace.c $(LDLIBS)

# 仅标量基线 (用来和 SIMD 版做 A/B)，强制不带 SIMD
lsx_bench_scalar: lsx_bench.c
	$(CC) -O2 -std=gnu11 $(TARGET) -mno-lsx -mno-asx -o $@ lsx_bench.c -lm 2>/dev/null \
	  || $(CC) -O2 -std=gnu11 $(TARGET) -o $@ lsx_bench.c -lm

run: all
	sh ./run.sh

clean:
	rm -f $(BINS) lsx_bench_scalar

.PHONY: all run clean
