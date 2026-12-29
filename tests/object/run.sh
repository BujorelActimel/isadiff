#!/bin/bash
# Compiles tests/object/sample.c for 4 targets (and links one executable),
# then cross-checks load_object() against llvm-readobj for each file.
#
#   run.sh <test_object> <llvm bin dir> <work dir>
set -u
test_object=$1 bin=$2 work=$3
src=$(dirname "$0")/sample.c
mkdir -p "$work"
fail=0
for t in thumbv8m.main-none-eabi riscv32-unknown-elf aarch64-none-elf x86_64-unknown-linux-gnu; do
  for sections in "" "-ffunction-sections -fdata-sections"; do
    o=$work/$t${sections:+.sections}.o
    "$bin/clang" --target=$t -Oz -g -ffreestanding $sections -c "$src" -o "$o" || { fail=1; continue; }
    files+=("$o")
  done
done
"$bin/clang" --target=riscv32-unknown-elf -Oz -ffreestanding -nostdlib -fuse-ld=lld -ffunction-sections "$src" -o "$work/rv32.elf" && files+=("$work/rv32.elf") || fail=1
"$bin/clang" --target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -Oz -ffreestanding -nostdlib -fuse-ld=lld "$src" -o "$work/m33.elf" && files+=("$work/m33.elf") || fail=1

for f in "${files[@]}"; do
  "$bin/llvm-readobj" --elf-output-style=JSON --sections --symbols --relocations "$f" > "$f.json"
  "$test_object" "$f" "$f.json" > /dev/null || { echo "FAIL: $f"; fail=1; }
done
[ $fail -eq 0 ] && echo "ok (${#files[@]} files)"
exit $fail
