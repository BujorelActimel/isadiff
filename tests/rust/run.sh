#!/bin/bash
# Rust through isadiff: a no_std library compiled by rustc to bitcode for
# Cortex-M33 and RV32, then built as IR sources. Skipped (exit 77) without
# rustc or its embedded targets, or if rustc's LLVM major version differs.
#
#   run.sh <isadiff> <llvm bin dir> <work dir>
set -u -o pipefail
isadiff=$1 bin=$2 work=$3
here=$(cd "$(dirname "$0")" && pwd)
rm -rf "$work" && mkdir -p "$work" && work=$(cd "$work" && pwd)
command -v rustc > /dev/null || { echo "skipped: no rustc"; exit 77; }
for t in thumbv8m.main-none-eabi riscv32imac-unknown-none-elf; do
  rustup target list --installed 2> /dev/null | grep -qx "$t" || { echo "skipped: rustup target $t not installed"; exit 77; }
done
llvm_major=$("$bin/llvm-config" --version | cut -d. -f1)
rust_major=$(rustc -vV | sed -n 's/^LLVM version: \([0-9]*\).*/\1/p')
[ "$llvm_major" = "$rust_major" ] || { echo "skipped: rustc uses LLVM $rust_major, isadiff $llvm_major"; exit 77; }

fail=0
for t in thumbv8m.main-none-eabi:m33 riscv32imac-unknown-none-elf:rv32; do
  rustc --crate-type=lib --emit=llvm-bc -C opt-level=z -C debuginfo=2 -C panic=abort \
    --target "${t%%:*}" "$here/lib.rs" -o "$work/${t##*:}.bc" || { echo "FAIL: rustc for ${t%%:*}"; exit 1; }
done
cat > "$work/isadiff.json" <<EOF
{
  "sources": ["lib"],
  "common_flags": ["-ffunction-sections", "-fdata-sections"],
  "targets": [
    {"name": "m33", "flags": ["--target=thumbv8m.main-none-eabi", "-mfloat-abi=soft"], "sources": ["m33.bc"]},
    {"name": "rv32", "flags": ["--target=riscv32-unknown-elf"], "sources": ["rv32.bc"]}
  ]
}
EOF
"$isadiff" build "$work/isadiff.json" --out "$work/out" --strict > /dev/null || { echo "FAIL: build"; exit 1; }
listing=$("$isadiff" report "$work/out/result.isadiff" --function shift_fold)
grep -q "eor.w .*lsr #3 .*(lib.rs:" <<< "$listing" || { echo "FAIL: m33 shift_fold with its Rust source line: $listing"; fail=1; }
grep -q "srli .*(lib.rs:" <<< "$listing" || { echo "FAIL: rv32 shift_fold with its Rust source line: $listing"; fail=1; }
"$isadiff" report "$work/out/result.isadiff" --function checksum | grep -q "rotate\|fshl" \
  || { echo "FAIL: checksum's rotate"; fail=1; }
[ $fail -eq 0 ] && echo ok
exit $fail
