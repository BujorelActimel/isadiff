#!/bin/bash
# End to end: `isadiff build` writes both result files, `isadiff report`
# summarizes and lists a function, the inspect file is valid JSON Lines, and
# the Odin GUI loader reads the render file.
#
#   run.sh <isadiff> <work dir> [<odin>]
set -u -o pipefail
isadiff=$1 work=$2 odin=${3:-}
here=$(dirname "$0")
root=$(cd "$here/../.." && pwd)
rm -rf "$work" && mkdir -p "$work"
fail=0
check() { # check <description> <command...>
  local what=$1; shift
  if ! "$@"; then echo "FAIL: $what"; fail=1; fi
}

"$isadiff" build "$here/../attribute/isadiff.json" --out "$work" > /dev/null || { echo "FAIL: build"; exit 1; }
result=$work/result.isadiff
check "render file written" test -s "$result"
check "inspect file written" test -s "$result.jsonl"
check "inspect file is JSON Lines" jq -e -c . "$result.jsonl" > /dev/null

summary=$("$isadiff" report "$result")
check "summary lists both targets" grep -q "^m33 .*%" <<< "$summary"
check "summary lists rv32" grep -q "^rv32 .*%" <<< "$summary"
check "summary lists add()" grep -qE "^add +4 +4 " <<< "$summary"

listing=$("$isadiff" report "$result" --function add)
check "listing has add on m33" grep -q "== add on m33" <<< "$listing"
check "machine add carries its IR and source line" grep -qE "add .*%add = add nsw i32 %b, %a +\(sample.c:2:34\)" <<< "$listing"
check "an unknown function is an error" bash -c "! '$isadiff' report '$result' --function no_such_function 2> /dev/null"

check "inspect file has the add group with both targets" \
  test "$(jq -c 'select(.rec == "insn" and .function == "add" and .kind == "code" and (.ir // "" | startswith("%add"))) | .target' "$result.jsonl" | sort -u | wc -l)" -eq 2

if [ -n "$odin" ]; then
  (cd "$root" && ISADIFF_RESULT=$result "$odin" test gui/format -out:"$work/test-gui-format" > "$work/odin.log" 2>&1) \
    || { echo "FAIL: the Odin loader can't read the result:"; tail -5 "$work/odin.log"; fail=1; }
fi
[ $fail -eq 0 ] && echo ok
exit $fail
