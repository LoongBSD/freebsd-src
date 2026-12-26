#!/bin/sh
# run.sh -- 一键跑完正确性 + 内核状态保存/恢复 + 性能对比
# 用法: sh run.sh [bench 每档秒数, 默认 0.5]
# 注: 各测试会先读 AT_HWCAP；内核未放行 LSX/LASX 时对应档打印 SKIP，不会崩。
DUR="${1:-0.5}"

echo "===[0] 内核 FPU/LSX/LASX 探测============================"
dmesg | grep -m1 -i 'Features' || true
sysctl machdep.allow_lsx machdep.allow_lasx 2>/dev/null || true

echo
echo "===[1] 反汇编确认二进制里真的有 LSX/LASX 指令================"
for b in lsx_correct lsx_bench lsx_stress; do
  if [ -x "./$b" ]; then
    n=$(objdump -d "./$b" 2>/dev/null | grep -cE '[[:space:]](v[a-z]+\.[sdw]|xv[a-z]+\.[sdw]|f(add|mul|div|int)[a-z]*\.|vld|xvld|vst|xvst)' || true)
    echo "$b: SIMD/FP 指令匹配行数 ~= $n"
  fi
done

echo
echo "===[2] LSX/LASX 算术正确性 ================================="
./lsx_correct

echo
echo "===[3] 信号上下文 LSX 保存/恢复 (sigreturn) ================="
./lsx_signal 2

echo
echo "===[4] 多线程抢占下的 LSX 状态保存/恢复 (kernel trap+PCB) ===="
./lsx_stress 3

echo
echo "===[5] PT_GETREGSET/PT_SETREGSET (LSX/LASX regset) 环路 ====="
timeout 20 ./lsx_ptrace || echo "  (lsx_ptrace 超时/非零退出；如有残留: pkill -9 lsx_ptrace)"

echo
echo "===[6] 性能: 标量 FP vs LSX vs LASX (同一算法/同一数据) ====="
./lsx_bench "$DUR"
if [ -x ./lsx_bench_scalar ]; then
  echo "-- (对照) 未启用 SIMD 编译的基线 --"
  ./lsx_bench_scalar "$DUR"
fi

echo
echo "===[7] 内核门控测试: 关掉 allow_lsx/allow_lasx 后应 SIGILL ==="
cat <<'EOF'
需要重启，手动验证一次即可:
  # /boot/loader.conf
  machdep.allow_lsx=0
  machdep.allow_lasx=0
  reboot
然后:
  ./lsx_correct    # 期望: 运行到 LSX 指令时 SIGILL/Illegal instruction
  ./lsx_bench 0.5  # 期望: 只有 scalar 一行, SIMD 版本 SIGILL
再把 tunable 删掉重启，SIMD 版应正常且 speedup>1。
EOF

echo
echo "全部完成。若 [2][3][4][5] 都 PASS 且 [6] speedup>1，说明你新增的"
echo "loongarch FPU/LSX 功能在内核里已经打通并生效。"
