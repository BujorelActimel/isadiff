#!/bin/bash
# Compares load_lines() with llvm-dwarfdump --debug-line, row for row, on
# objects for 4 targets (plain and stamped by the plugin, RISC-V with linker
# relaxation enabled) and on linked executables.
#
#   run.sh <test_lines> <plugin> <llvm bin dir> <work dir>
set -u
test_lines=$1 plugin=$2 bin=$3 work=$4
src=$(dirname "$0")/../object/sample.c
mkdir -p "$work"
fail=0
files=()
for t in thumbv8m.main-none-eabi riscv32-unknown-elf aarch64-none-elf x86_64-unknown-linux-gnu; do
  base=(--target=$t -Oz -g -ffreestanding -ffunction-sections -c "$src")
  "$bin/clang" "${base[@]}" -o "$work/$t.o" && files+=("$work/$t.o") || fail=1
  ISADIFF_SIDETABLE=/dev/null "$bin/clang" "${base[@]}" -fpass-plugin="$plugin" -mllvm -use-unknown-locations=Enable \
    -o "$work/$t.stamped.o" && files+=("$work/$t.stamped.o") || fail=1
done
"$bin/clang" --target=riscv32-unknown-elf -march=rv32imac_zba_zbb_zbs_zcb_zcmp -mrelax -Oz -g -ffreestanding -c "$src" \
  -o "$work/rv32-relax.o" && files+=("$work/rv32-relax.o") || fail=1
"$bin/clang" --target=riscv32-unknown-elf -Oz -g -ffreestanding -nostdlib -fuse-ld=lld -ffunction-sections "$src" \
  -o "$work/rv32.elf" && files+=("$work/rv32.elf") || fail=1
"$bin/clang" --target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -Oz -g -ffreestanding -nostdlib -fuse-ld=lld "$src" \
  -o "$work/m33.elf" && files+=("$work/m33.elf") || fail=1

for f in "${files[@]}"; do
  # dwarfdump rows: Address Line Column File ISA Discriminator OpIndex Flags...
  "$bin/llvm-dwarfdump" --debug-line "$f" | awk '/^0x[0-9a-f]+ +[0-9]+/ {
      flags = ""; for (i = 8; i <= NF; i++) has[$i] = 1
      for (k = 1; k <= 4; k++) { w = (k == 1 ? "is_stmt" : k == 2 ? "end_sequence" : k == 3 ? "prologue_end" : "epilogue_begin"); if (w in has) flags = flags " " w }
      delete has
      print $1, $2, $3, $4, $6 flags }' > "$f.expected"
  "$test_lines" "$f" > "$f.actual" || { echo "FAIL: $f"; fail=1; continue; }
  if ! diff -q "$f.expected" "$f.actual" > /dev/null; then
    echo "FAIL: $f differs from llvm-dwarfdump:"; diff "$f.expected" "$f.actual" | head -5; fail=1
  fi
done
[ $fail -eq 0 ] && echo "ok (${#files[@]} files)"
exit $fail
