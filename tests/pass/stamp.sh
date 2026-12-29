#!/bin/bash
# Checks the isadiff-stamp pass on tests/pass/sample.c, for each target:
#  - the line table has only IDs (0..max) in the file "isadiff-ids";
#  - the side table has one entry per ID, with the real source lines;
#  - inlined code records its call site;
#  - the stamped IR and machine code pass the verifiers;
#  - the code is byte-identical with and without the plugin.
#
#   stamp.sh <plugin> <llvm bin dir> <work dir>
set -u
plugin=$1 bin=$2 work=$3
src=$(dirname "$0")/sample.c
mkdir -p "$work"
fail=0
check() { # check <description> <command...>
  local what=$1; shift
  if ! "$@"; then echo "FAIL [$name]: $what"; fail=1; fi
}

targets=(
  "rv32|--target=riscv32-unknown-elf -march=rv32imac_zba_zbb_zbs_zcb_zcmp -mabi=ilp32"
  "m33|--target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -mfloat-abi=soft"
)
for t in "${targets[@]}"; do
  name=${t%%|*}
  read -ra flags <<< "${t#*|} -Oz -g -ffunction-sections -fdata-sections -mllvm -use-unknown-locations=Enable"
  with=$work/$name.with.o without=$work/$name.without.o table=$work/$name.ids.json

  ISADIFF_SIDETABLE=$table "$bin/clang" "${flags[@]}" -c -fpass-plugin="$plugin" "$src" -o "$with" 2>/dev/null || { echo "FAIL [$name]: compile"; fail=1; continue; }
  "$bin/clang" "${flags[@]}" -c "$src" -o "$without"

  max=$(jq '.insts | length' "$table")
  check "side table IDs are 1..$max in order" test "$(jq -c '[.insts[].id]' "$table")" = "$(jq -c "[range(1; $max + 1)]" "$table")"
  rows=$("$bin/llvm-dwarfdump" --debug-line "$with" | awk '/^0x0/ {print $2}')
  check "line table rows exist" test -n "$rows"
  check "line table lines are IDs in 0..$max" test "$(echo "$rows" | awk -v m="$max" '$1 > m' | wc -l)" -eq 0
  check "line table names only isadiff-ids" test "$("$bin/llvm-dwarfdump" --debug-line "$with" | grep 'name:' | grep -vc isadiff-ids)" -eq 0

  # The add in add() comes from line 2, column 34; the shift in k() from line 3.
  check "add() at 2:34" test "$(jq -r '. as $t | .insts[] | select(.function == 0 and .opcode == "add") | $t.locs[.loc] | "\(.line):\(.col)"' "$table")" = "2:34"
  check "shift in k() at line 3" test "$(jq -r '. as $t | .insts[] | select(.opcode == "ashr" or .opcode == "lshr") | $t.locs[.loc].line' "$table")" = "3"
  check "inlined sq() records its call site" test "$(jq '[.locs[] | select(.function == "sq" and .inlined_at >= 0)] | length' "$table")" -ge 1

  ISADIFF_SIDETABLE=/dev/null "$bin/clang" "${flags[@]}" -S -emit-llvm -fpass-plugin="$plugin" "$src" -o "$work/$name.ll" 2>/dev/null
  check "IR verifier" "$bin/opt" -passes=verify -disable-output "$work/$name.ll"
  check "machine verifier" "$bin/llc" -verify-machineinstrs -filetype=null "$work/$name.ll"

  for sec in $("$bin/llvm-readelf" -S "$with" | grep -oE '\.text[^ ]*'); do
    check "$sec identical without the plugin" test "$("$bin/llvm-readelf" -x "$sec" "$with")" = "$("$bin/llvm-readelf" -x "$sec" "$without")"
  done
done
[ $fail -eq 0 ] && echo ok
exit $fail
