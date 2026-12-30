#!/bin/bash
# `isadiff build` writes MIR next to every object, and the MIR describes the
# object exactly: every MIR file llc can parse regenerates an identical object.
#
# Also reads every MIR file with isadiff's own reader (tool/mir.cpp) and
# checks known facts, on the corpus and (if given) Embench.
#
#   run.sh <isadiff> <test_compare> <test_mir> <llvm bin dir> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
isadiff=$1 test_compare=$2 test_mir=$3 bin=$4 work=$5 embench=${6:-} embench_flags=${7:-}
here=$(dirname "$0")
rm -rf "$work" && mkdir -p "$work"
fail=0
"$isadiff" build "$here/../corpus/isadiff.json" --out "$work/corpus" > /dev/null || { echo "FAIL: build"; exit 1; }
n=$(find "$work/corpus" -name '*.mir' | wc -l)
[ "$n" -eq 26 ] || { echo "FAIL: expected 26 MIR files (13 sources x 2 targets), found $n"; exit 1; }
bash "$here/roundtrip.sh" "$test_compare" "$bin" "$work/corpus" --strict || fail=1

# Every MIR file reads, and its IDs are within its side table.
read_all() {
  for mir in $(find "$1" -name '*.mir'); do
    "$test_mir" "$mir" "${mir%.mir}.ids.json" > "$mir.summary" || { echo "FAIL: reading $mir"; fail=1; }
  done
}
read_all "$work/corpus"
expect() { # expect <summary file> <regex>
  grep -qE "$2" "$1" || { echo "FAIL: $1 doesn't match '$2':"; cat "$1"; fail=1; }
}
c=$work/corpus
expect "$c/rv32/spill.mir.summary" "^spill: blocks=1 .* frame=2 .* spill-slots=8 "  # cm.push/cm.popret; callee-saved slots
expect "$c/m33/constant.mir.summary" "^constant: blocks=2 .* const-pool=2 "          # two literal pool entries
expect "$c/m33/add.mir.summary" "^add: blocks=1 insts=2 emitting=2 frame=0 with-id=2 "
"$test_mir" "$c/m33/constant.mir" --list | grep -q "tLDRpci id=" || { echo "FAIL: tLDRpci not read"; fail=1; }

# Every final instruction links to its MIR instruction, with the same IR ID (#18).
link() { # link <config> [--out <dir>]
  out=$("$isadiff" check --mir "$@" 2>&1) || { echo "FAIL: MIR linking for $1:"; echo "$out" | tail -5; fail=1; }
  grep -q "(100.00%)" <<< "$out" || { echo "FAIL: not all instructions linked for $1: $(tail -1 <<< "$out")"; fail=1; }
}
link "$here/../corpus/isadiff.json" --out "$work/corpus"

if [ -n "$embench" ]; then
  bash "$here/../embench/configs.sh" "$embench" "$embench_flags" "$work/embench"
  for config in "$work"/embench/*.json; do
    "$isadiff" build "$config" > /dev/null || { echo "FAIL: build $config"; fail=1; continue; }
    link "$config"
  done
  read_all "$work/embench"
fi
[ $fail -eq 0 ] && echo ok
exit $fail
