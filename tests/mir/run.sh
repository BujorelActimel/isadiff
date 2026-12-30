#!/bin/bash
# `isadiff build` writes MIR next to every object, and the MIR describes the
# object exactly: every MIR file llc can parse regenerates an identical object.
#
#   run.sh <isadiff> <test_compare> <llvm bin dir> <work dir>
set -u -o pipefail
isadiff=$1 test_compare=$2 bin=$3 work=$4
here=$(dirname "$0")
rm -rf "$work" && mkdir -p "$work"
"$isadiff" build "$here/../corpus/isadiff.json" --out "$work/corpus" > /dev/null || { echo "FAIL: build"; exit 1; }
n=$(find "$work/corpus" -name '*.mir' | wc -l)
[ "$n" -eq 24 ] || { echo "FAIL: expected 24 MIR files, found $n"; exit 1; }
bash "$here/roundtrip.sh" "$test_compare" "$bin" "$work/corpus" --strict
