#!/bin/bash
# C++ (#40): a template instantiated for two types gives two functions, each
# with its readable (demangled) name in the result, next to the linkage name.
#
#   run.sh <isadiff> <work dir>
set -u -o pipefail
isadiff=$1 work=$2
here=$(cd "$(dirname "$0")" && pwd)
rm -rf "$work" && mkdir -p "$work" && work=$(cd "$work" && pwd)
fail=0
jq '.sources = ["'"$here"'/templates.cpp"] | .common_flags += ["-fno-exceptions"]' "$here/../corpus/isadiff.json" > "$work/isadiff.json"
"$isadiff" build "$work/isadiff.json" --out "$work/out" --strict > /dev/null || { echo "FAIL: build"; exit 1; }
names=$(jq -r 'select(.rec == "function") | "\(.name) \(.demangled // "-")"' "$work/out/result.isadiff.jsonl")
grep -q "^_Z5scaleIiET_S0_S0_ int scale<int>(int, int)$" <<< "$names" || { echo "FAIL: scale<int>: $names"; fail=1; }
grep -q "^_Z5scaleIxET_S0_S0_ long long scale<long long>(long long, long long)$" <<< "$names" || { echo "FAIL: scale<long long>: $names"; fail=1; }
[ $fail -eq 0 ] && echo ok
exit $fail
