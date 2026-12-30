#!/bin/bash
# Checks per-function disassembly on Thumb and RISC-V: every function's bytes
# are covered exactly once, Arm literal pools are data, calls name their
# callee through the relocation. With an Embench directory, also checks the
# benchmarks used in the feasibility study.
#
#   run.sh <test_machine> <llvm bin dir> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
test_machine=$1 bin=$2 work=$3 embench=${4:-} embench_flags=${5:-}
here=$(dirname "$0")
mkdir -p "$work"
fail=0
# name | clang flags | triple | cpu | features
targets=(
  "m33|--target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -mfloat-abi=soft -mfpu=none|thumbv8m.main-none-eabi|cortex-m33|"
  "rv32|--target=riscv32-unknown-elf -march=rv32imac_zba_zbb_zbs_zcb_zcmp -mabi=ilp32|riscv32-unknown-elf|generic-rv32|+m,+a,+c,+zba,+zbb,+zbs,+zcb,+zcmp"
)
common="-Oz -g -ffreestanding -ffunction-sections -fdata-sections"

for t in "${targets[@]}"; do
  IFS='|' read -r name flags triple cpu features <<< "$t"
  for src in "$here/../object/sample.c" "$here/../disasm/sample.c"; do
    o=$work/$name.$(basename "$(dirname "$src")").o
    "$bin/clang" $flags $common -c "$src" -o "$o" || { fail=1; continue; }
    "$test_machine" "$o" "$triple" "$cpu" "$features" --list > "$o.list" || { echo "FAIL: $o"; fail=1; }
  done
  list=$work/$name.disasm.o.list
  grep -qE "(bl|jal|call)[^<]* sink\b|<sink>" "$list" || { echo "FAIL: $name: the call to sink() does not name sink"; fail=1; }
  ! grep -qE "(branch|call) .*<\.L" "$work/$name".*.list || { echo "FAIL: $name: a branch shows a local label instead of its target"; fail=1; }
done
grep -q "\.word 0x12345678" "$work/m33.object.o.list" || { echo "FAIL: m33: literal pool not shown as data"; fail=1; }

if [ -n "$embench" ]; then
  for t in "${targets[@]}"; do
    IFS='|' read -r name flags triple cpu features <<< "$t"
    for b in crc32 md5sum nettle-sha256 picojpeg qrduino statemate; do
      for src in "$embench/src/$b"/*.c; do
        o=$work/$name.$b.$(basename "$src" .c).o
        "$bin/clang" $flags $common -fno-common $embench_flags -I"$embench/support" -I"$embench/src/$b" \
          -DGLOBAL_SCALE_FACTOR=1 -DCPU_MHZ=1 -DWARMUP_HEAT=1 -c "$src" -o "$o" || { fail=1; continue; }
        "$test_machine" "$o" "$triple" "$cpu" "$features" || { echo "FAIL: $o"; fail=1; }
      done
    done
  done
fi
[ $fail -eq 0 ] && echo ok
exit $fail
