# LoongArch LSX/LASX 测试样例 (FreeBSD)

验证你新加的 loongarch FPU/LSX/LASX **在内核里是否功能正常**，以及
**开 / 不开 LSX 的性能差异**。

## 0. 树里有现成测试吗？
没有专门测 LSX 的。`sys/loongarch` 下没有 `tests/`，全树的 `t_*.c` 里也没有
loongarch/LSX 用例。树里只有**标量 FP**相关：
- `tools/test/stress2/misc/fpu.sh`（标量 FPU 抢占/一致性压力）
- `contrib/netbsd-tests/lib/libpthread/t_fpu.c`（标量 FP 线程测试）
- `lib/libm` / `lib/msun` 的 buildworld 测试（标量浮点精度）

这些都覆盖不到 LSX/LASX 向量寄存器，所以本目录自带 5 个用例。

## 0b. 这些是“内核测试”吗？没开 LSX/LASX 能跑吗？
- 都是**用户态程序**，但验证的正是**内核对 LSX/LASX 的支持链路**：懒启用
  (EUEN)、上下文切换的换出/换入、信号帧保存恢复、ptrace regset。执行 LSX
  指令本身不“进内核”，但“跨 trap / 切换 / 信号后结果仍然正确”完全依赖内核实现。
- 树里没有跑在内核态的 LSX 单测（ATF ktest）。要测内核内部 API
  （`fpu_kern_enter/leave`）需另写**加载型内核模块**。
- **没放行 LSX/LASX（`machdep.allow_lsx/lasx=0`）也能跑本脚本**：每个测试启动时
  读 `AT_HWCAP`，缺该位就打 `SKIP`，绝不执行向量指令、不会 SIGILL。标量档照常跑。

## 1. 编译 / 运行（在板子上，root）
```sh
cd /path/to/lsx-test
make                 # 用带 LoongArch 的 clang，native 编译（默认 -mlsx -mlasx）
make lsx_bench_scalar  # 额外编一个纯标量基线，做 A/B
sh run.sh            # 一键跑全部
```
交叉编译（在 x86 上编好拷过去）：
```sh
make CC=clang TARGET=--target=loongarch64-unknown-freebsd15.0
```

## 2. 每个用例验证什么（对应内核代码）
| 用例 | 验证点 | 相关内核路径 |
|------|--------|--------------|
| `lsx_correct.c` | LSX/LASX **算术正确** + FPU 确实被使能（否则 SIGILL） | 懒启用 EUEN.FPE/SXE（`exec_machdep.c:67`、`locore.S:228`） |
| `lsx_signal.c` | **信号帧**里 LSX 的保存/恢复 | sigcode/mcontext `mc_simd`（`LOONGARCH_SIMD_MAGIC_LSX`） |
| `lsx_stress.c` | **上下文切换**时逐线程 LSX 寄存器不被串扰 | `exception.S:103` 快照 + `pcb_vregs` + 懒启用 trap |
| `lsx_ptrace.c` | 调试器/coredump 读写 LSX/LASX **regset** | `elf_machdep.c` `loongarch_{get,set}_{lsx,lasx}regset` |
| `lsx_bench.c` | 标量 FP vs LSX vs LASX **吞吐（GFLOP/s）** | 用户态为主，量化 SIMD 收益 |

## 3. 判定“功能正常”
`lsx_correct / lsx_signal / lsx_stress / lsx_ptrace` 都打印 **PASS**、且 `run.sh`
第 [1] 步 objdump 里 SIMD 指令行数 > 0，说明内核 LSX 功能已打通。

## 4. 判定“性能增强”
- 同一二进制里 `./lsx_bench 0.5` 直接给三行：
  `scalar / LSX / LASX` 的 GFLOP/s 与相对标量的 speedup。
  LSX 理想 ~4x、LASX ~8x（受发射宽度/内存带宽限制，达不到也应有明显增益）。
- 对照纯标量版：`./lsx_bench_scalar 0.5` 的 scalar 行应与 SIMD 版 scalar 行接近。

**内核门控（开/关 LSX）严谨对照**：`machdep.allow_lsx / allow_lasx` 是
`RDTUN`（只在启动生效），需要重启切换：
```sh
# /boot/loader.conf
machdep.allow_lsx=0
machdep.allow_lasx=0
reboot
# 之后含 LSX 指令的二进制应在执行到向量指令时 SIGILL —— 证明门控生效；
# 删除上面两行再重启，SIMD 版恢复且 speedup>1。
```
（不想重启做 A/B，就用“标量二进制 vs SIMD 二进制”在同一内核上对比。）

## 5. 测量纪律
锁频 / 关 DVFS、绑核、散热稳定；每组 ≥10 次取中位数；<2~3% 当噪声。
先 warmup 把“首次 FP 陷入使能”排除出稳态计时。

## 6. 备注
- intrinsics 头：`<lsxintrin.h>` / `<lasxintrin.h>`，特性宏
  `__loongarch_sx` / `__loongarch_asx`（`-mlsx` / `-mlasx` 时定义）。
- regset 结构：`struct lsxreg{u64 xr_regs[64]}`(512B)、
  `struct lasxreg{u64 xr_regs[128]}`(1024B)；note 号
  `NT_LOONGARCH_LSX=0xa02 / _LASX=0xa03`。
- 若某个 intrinsic 名在你的 clang 版本上略有差异，按头文件里的签名微调即可。
