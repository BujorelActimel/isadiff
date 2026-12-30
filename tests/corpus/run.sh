#!/bin/bash
# Runs the known-answer corpus, and checks that a wrong expectation fails.
#
#   run.sh <isadiff> <work dir>
set -u -o pipefail
isadiff=$1 work=$2
here=$(cd "$(dirname "$0")" && pwd)
rm -rf "$work" && mkdir -p "$work"
fail=0

"$isadiff" test "$here" --out "$work/corpus" || fail=1

# A copy with one wrong expectation must fail and say why.
mkdir -p "$work/broken"
cp "$here"/*.c "$here"/*.json "$work/broken/"
sed -i.bak 's/"expect_mnemonics": \["add"\]/"expect_mnemonics": ["sub"]/' "$work/broken/add.expect.json"
out=$("$isadiff" test "$work/broken" --out "$work/broken-out" 2>&1)
[ $? -ne 0 ] || { echo "FAIL: a wrong expectation passed"; fail=1; }
grep -q "add (m33): add at line 2: expected \[sub\], got \[add\]" <<< "$out" || { echo "FAIL: the failure is not explained: $out"; fail=1; }

[ $fail -eq 0 ] && echo ok
exit $fail
