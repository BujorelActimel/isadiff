#!/bin/bash
# Compares the MC disassembly (tool/disasm.cpp) with llvm-objdump on objects
# for 4 targets: every instruction's offset, mnemonic and operands.
#
#   run.sh <test_disasm> <llvm bin dir> <work dir>
set -u -o pipefail
test_disasm=$1 bin=$2 work=$3
here=$(dirname "$0")
mkdir -p "$work"
fail=0
# name | clang flags | triple | cpu | features
targets=(
  "m33|--target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -mfloat-abi=soft|thumbv8m.main-none-eabi|cortex-m33|"
  "rv32|--target=riscv32-unknown-elf -march=rv32imac_zba_zbb_zbs_zcb_zcmp -mabi=ilp32|riscv32-unknown-elf|generic-rv32|+m,+a,+c,+zba,+zbb,+zbs,+zcb,+zcmp"
  "rv32gc|--target=riscv32-unknown-elf -march=rv32gc -mabi=ilp32d|riscv32-unknown-elf|generic-rv32|+m,+a,+f,+d,+c"
  "a64|--target=aarch64-none-elf|aarch64-none-elf|generic|"
  "x64|--target=x86_64-unknown-linux-gnu|x86_64-unknown-linux-gnu|x86-64|"
)
for t in "${targets[@]}"; do
  IFS='|' read -r name flags triple cpu features <<< "$t"
  for src in "$here/../object/sample.c" "$here/sample.c"; do
    o=$work/$name.$(basename "$src" .c).o
    "$bin/clang" $flags -Oz -ffreestanding -ffunction-sections -c "$src" -o "$o" || { fail=1; continue; }
    # objdump: "<section>" headers, then "  off:\tmnemonic\toperands  <sym>" lines;
    # skip data (.word/.byte/.short) and drop symbol and comment annotations.
    "$bin/llvm-objdump" -d --no-show-raw-insn "$o" | awk '
      /^Disassembly of section / { sec = $4; sub(/:$/, "", sec); next }
      /^ *[0-9a-f]+:[ \t]/ {
        line = $0; sub(/^ */, "", line)
        off = line; sub(/:.*/, "", off)
        rest = line; sub(/^[0-9a-f]+:[ \t]*/, "", rest)
        sub(/ *<[^>]*>.*$/, "", rest); sub(/[ \t]+#[ \t].*$/, "", rest); sub(/[ \t]*\/\/.*$/, "", rest); sub(/[ \t]+@[ \t].*$/, "", rest)
        if (rest ~ /(^|[ \t])\.(word|short|hword|byte|long|quad)[ \t]/) next; n = split(rest, w, /[ \t]+/)
        ops = ""; for (i = 2; i <= n; i++) ops = ops (i > 2 ? " " : "") w[i]
        out = sec " " off " " w[1] (ops == "" ? "" : " " ops); print out
      }' > "$o.expected"
    "$test_disasm" "$o" "$triple" "$cpu" "$features" 2> "$o.log" | awk '{ $1 = $1; print }' > "$o.actual" || { echo "FAIL: $o: $(cat "$o.log")"; fail=1; continue; }
    if ! diff -q "$o.expected" "$o.actual" > /dev/null; then
      echo "FAIL: $o differs from llvm-objdump:"; diff "$o.expected" "$o.actual" | head -6; fail=1
    fi
  done
done
# Calls and returns are recognised on every target (they depend on operands
# on Arm and RISC-V, e.g. bx lr, pop {pc}, jalr ra, cm.popret).
for log in "$work"/*.sample.o.log; do
  grep -q " call=" "$log" && grep -q " ret=" "$log" || { echo "FAIL: no calls or returns found: $(cat "$log")"; fail=1; }
done
[ $fail -eq 0 ] && echo ok && cat "$work"/*.log
exit $fail
