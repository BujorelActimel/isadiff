#!/bin/bash
# The accounting check: passes on the sample (both targets) and, if given,
# on the Embench benchmarks; catches a dropped instruction and unowned bytes.
#
#   run.sh <isadiff> <test_accounting> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
isadiff=$1 test_accounting=$2 work=$3 embench=${4:-} embench_flags=${5:-}
here=$(dirname "$0")
rm -rf "$work" && mkdir -p "$work"
fail=0

"$isadiff" check --accounting "$here/../attribute/isadiff.json" --out "$work/sample" > "$work/sample.txt" \
  || { echo "FAIL: accounting on the sample:"; cat "$work/sample.txt"; fail=1; }
for t in m33 rv32; do
  "$test_accounting" "$work/sample/$t/.._pass_sample.o" "$work/sample/$t/.._pass_sample.ids.json" > /dev/null || fail=1
done
"$isadiff" build "$here/../attribute/isadiff.json" --out "$work/strict" --strict > /dev/null || { echo "FAIL: build --strict"; fail=1; }

if [ -n "$embench" ]; then
  bash "$here/../embench/configs.sh" "$embench" "$embench_flags" "$work/embench"
  for config in "$work"/embench/*.json; do
    out=$("$isadiff" check --accounting "$config" 2>&1) || { echo "FAIL: $(basename "$config"):"; echo "$out" | grep -v "^  "; fail=1; }
  done
fi
[ $fail -eq 0 ] && echo ok
exit $fail
