#!/bin/bash
# Same-IR mode: RV32's optimized, stamped IR lowered for RV32 and Cortex-M33.
# - the reference target's objects from llc equal clang's own (corpus);
# - MIR links 100%, the accounting adds up (build --strict);
# - the report gives the overlap; with Embench, per benchmark, and the size
#   of Arm code from RISC-V's IR next to Arm code from its own IR.
#
#   run.sh <isadiff> <test_compare> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
isadiff=$1 test_compare=$2 work=$3 embench=${4:-} embench_flags=${5:-}
here=$(cd "$(dirname "$0")" && pwd)
rm -rf "$work" && mkdir -p "$work"
fail=0

# Same IR, RV32 as the reference: a copy of the corpus config.
jq '.mode = "same-ir" | .targets |= [.[1], .[0]] | .sources |= map("'"$here"'/../corpus/" + .)' \
  "$here/../corpus/isadiff.json" > "$work/corpus-same.json"
"$isadiff" build "$work/corpus-same.json" --out "$work/same" --strict > /dev/null || { echo "FAIL: same-IR build"; fail=1; }
"$isadiff" build "$here/../corpus/isadiff.json" --out "$work/own" > /dev/null || fail=1

# llc on the reference's bitcode gives the same code as clang -c.
n=0
for o in "$work"/own/rv32/*.o; do
  [[ $o == *.from-mir.o ]] && continue
  same=$(ls "$work"/same/rv32/*_"$(basename "$o")") # absolute source paths give longer names
  d=$("$test_compare" "$o" "$same" x x x 2>&1) || { echo "FAIL: $d"; fail=1; continue; }
  [ -z "$d" ] || { echo "FAIL: llc differs from clang for $(basename "$o"):"; echo "$d" | head -3; fail=1; }
  n=$((n + 1))
done
[ $n -eq 13 ] || { echo "FAIL: compared $n objects, expected 13"; fail=1; }

out=$("$isadiff" check --mir "$work/corpus-same.json" --out "$work/same" 2>&1)
grep -q "(100.00%)" <<< "$out" || { echo "FAIL: MIR linking in same-IR mode: $(tail -1 <<< "$out")"; fail=1; }
report=$("$isadiff" report "$work/same/result.isadiff")
grep -q "rv32: [0-9]* IR instructions with code, [0-9]* of them also on m33" <<< "$report" || { echo "FAIL: no overlap in the report"; fail=1; }
# The shift folded on Arm is one group across both targets: rv32 srli, nothing on m33.
jq -e -s '[.[] | select(.rec == "group" and (.ir.rv32 // [] | any(startswith("%shr = lshr"))))] | length == 1' \
  "$work/same/result.isadiff.jsonl" > /dev/null || { echo "FAIL: shift_fold's lshr is not one shared group"; fail=1; }

if [ -n "$embench" ]; then
  bash "$here/../embench/configs.sh" "$embench" "$embench_flags" "$work/embench"
  printf "%-14s %s\n" benchmark "same IR from rv32"
  for b in crc32 md5sum nettle-sha256 picojpeg qrduino statemate; do
    jq '.mode = "same-ir" | .targets |= [.[1], .[0]] | .out_dir += "-same"' "$work/embench/$b.json" > "$work/embench/$b-same.json"
    "$isadiff" build "$work/embench/$b-same.json" > /dev/null 2> "$work/embench/$b-same.log" || { echo "FAIL: $b"; fail=1; continue; }
    "$isadiff" build "$work/embench/$b.json" > /dev/null 2>&1 || { echo "FAIL: $b"; fail=1; continue; }
    same=$("$isadiff" report "$work/embench/$b-same/result.isadiff")
    own=$("$isadiff" report "$work/embench/$b/result.isadiff")
    printf "%-14s %s; m33 code: own IR %s B, RV32's IR %s B\n" "$b" \
      "$(grep "^  m33:" <<< "$same" | sed "s/^  m33: //")" \
      "$(awk '$1 == "m33" {print $2; exit}' <<< "$own")" "$(awk '$1 == "m33" {print $2; exit}' <<< "$same")"
  done
fi
[ $fail -eq 0 ] && echo ok
exit $fail
