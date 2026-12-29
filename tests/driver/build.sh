#!/bin/bash
# Checks `isadiff build`: every (target, source) gets an object and a side
# table, a rebuild gives the same outputs, and errors are reported clearly.
#
#   build.sh <isadiff> <work dir>
set -u
isadiff=$1 work=$2
here=$(dirname "$0")
rm -rf "$work"
fail=0
check() { # check <description> <command...>
  local what=$1; shift
  if ! "$@"; then echo "FAIL: $what"; fail=1; fi
}

check "build succeeds" "$isadiff" build "$here/isadiff.json" --out "$work/a" > /dev/null
for t in m33 rv32; do
  for s in src_a b; do
    check "$t/$s.o exists" test -s "$work/a/$t/$s.o"
    check "$t/$s.ids.json exists" test -s "$work/a/$t/$s.ids.json"
  done
done
check "include path is relative to the config" grep -q '"twice"' "$work/a/rv32/src_a.ids.json"

"$isadiff" build "$here/isadiff.json" --out "$work/b" > /dev/null
for f in m33/src_a.o m33/b.o rv32/src_a.o rv32/b.o rv32/src_a.ids.json; do
  # Objects embed the output directory in debug info only through names that
  # don't depend on it, so a rebuild elsewhere is byte-identical.
  check "rebuild gives the same $f" cmp -s "$work/a/$f" "$work/b/$f"
done

out=$("$isadiff" build "$here/broken.json" --out "$work/c" 2>&1)
check "a broken source fails the build" test $? -ne 0
check "the error names the source and target" grep -q "broken.c for target rv32 failed" <<< "$out"
check "the error shows the compiler message" grep -q "expected expression" <<< "$out"

out=$("$isadiff" build "$here/bad-config.json" --out "$work/d" 2>&1)
check "a bad config fails" test $? -ne 0
check "the error gives the JSON path" grep -q "config.targets\[0\].name" <<< "$out"

[ $fail -eq 0 ] && echo ok
exit $fail
