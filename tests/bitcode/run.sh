#!/bin/bash
# IR inputs: optimized .ll / .bc files (one per target, as rustc --emit=llvm-bc
# would write them) are stamped with opt and lowered with llc, and give the
# same result as compiling the C source directly.
#
#   run.sh <isadiff> <llvm bin dir> <work dir>
set -u -o pipefail
isadiff=$1 bin=$2 work=$3
here=$(cd "$(dirname "$0")" && pwd)
rm -rf "$work" && mkdir -p "$work" && work=$(cd "$work" && pwd)
fail=0
src=$here/../corpus/shift_fold.c
m33=(--target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -mfloat-abi=soft)
rv32=(--target=riscv32-unknown-elf -march=rv32imac_zba_zbb_zbs_zcb_zcmp -mabi=ilp32)
flags=(-Oz -g -fno-discard-value-names -ffunction-sections -fdata-sections -ffreestanding)
"$bin/clang" "${m33[@]}" "${flags[@]}" -S -emit-llvm "$src" -o "$work/m33.ll"
"$bin/clang" "${rv32[@]}" "${flags[@]}" -c -emit-llvm "$src" -o "$work/rv32.bc"

cat > "$work/isadiff.json" <<EOF
{
  "sources": ["shift_fold"],
  "common_flags": ["-ffunction-sections", "-fdata-sections"],
  "targets": [
    {"name": "m33", "flags": ["--target=thumbv8m.main-none-eabi", "-mfloat-abi=soft"], "sources": ["m33.ll"]},
    {"name": "rv32", "flags": ["--target=riscv32-unknown-elf"], "sources": ["rv32.bc"]}
  ]
}
EOF
"$isadiff" build "$work/isadiff.json" --out "$work/out" --strict > /dev/null || { echo "FAIL: build from IR"; exit 1; }
listing=$("$isadiff" report "$work/out/result.isadiff" --function shift_fold)
grep -q "eor.w r0, r0, r1, lsr #3 .*%xor = xor i32 %shr, %a .*(shift_fold.c:2:12)" <<< "$listing" \
  || { echo "FAIL: m33 from .ll: $listing"; fail=1; }
grep -q "srli a1, a1, 0x3 .*%shr = lshr i32 %b, 3" <<< "$listing" || { echo "FAIL: rv32 from .bc: $listing"; fail=1; }
grep -q "folded .*%shr = lshr i32 %b, 3" <<< "$listing" || { echo "FAIL: the shift is not folded on m33"; fail=1; }
out=$("$isadiff" check --mir "$work/isadiff.json" --out "$work/out" 2>&1)
grep -q "(100.00%)" <<< "$out" || { echo "FAIL: MIR linking: $out"; fail=1; }
[ $fail -eq 0 ] && echo ok
exit $fail
