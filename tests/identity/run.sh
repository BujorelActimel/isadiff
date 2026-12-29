#!/bin/bash
# Checks the code identity check: the plugin doesn't change code (test
# project, and the Embench benchmarks if given), and a real difference is
# reported with its section, offset and instructions.
#
#   run.sh <isadiff> <test_compare> <llvm bin dir> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
isadiff=$1 test_compare=$2 bin=$3 work=$4 embench=${5:-} embench_flags=${6:-}
here=$(dirname "$0")
rm -rf "$work" && mkdir -p "$work"
fail=0

out=$("$isadiff" check --identity "$here/../driver/isadiff.json" --out "$work/driver" 2>&1) \
  || { echo "FAIL: identity check on the test project:"; echo "$out"; fail=1; }
grep -q "identical with and without the plugin" <<< "$out" || { echo "FAIL: no identity summary: $out"; fail=1; }

# Two builds that really differ (-Oz vs -O2): the difference is found and explained.
src=$here/../disasm/sample.c
flags=(--target=riscv32-unknown-elf -march=rv32imac -ffreestanding -ffunction-sections -c "$src")
"$bin/clang" "${flags[@]}" -Oz -o "$work/oz.o" && "$bin/clang" "${flags[@]}" -O2 -o "$work/o2.o"
out=$("$test_compare" "$work/oz.o" "$work/o2.o" riscv32-unknown-elf generic-rv32 +m,+a,+c)
grep -q "differs at offset\|bytes a, " <<< "$out" || { echo "FAIL: -Oz vs -O2 not reported: $out"; fail=1; }
grep -qE "^    a: [a-z_]+\+0x[0-9a-f]+: " <<< "$out" || { echo "FAIL: the differing instruction is not named: $out"; fail=1; }
out=$("$test_compare" "$work/oz.o" "$work/oz.o" riscv32-unknown-elf generic-rv32 +m,+a,+c)
[ -z "$out" ] || { echo "FAIL: an object differs from itself: $out"; fail=1; }

if [ -n "$embench" ]; then
  bash "$here/../embench/configs.sh" "$embench" "$embench_flags" "$work/embench"
  for config in "$work"/embench/*.json; do
    out=$("$isadiff" check --identity "$config" 2>&1) || { echo "FAIL: $(basename "$config"):"; echo "$out"; fail=1; }
  done
fi
[ $fail -eq 0 ] && echo ok
exit $fail
