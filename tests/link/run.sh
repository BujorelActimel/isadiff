#!/bin/bash
# Linked images (#32): the corpus (and Embench, if given) linked with lld per
# target, analysed in the image: RISC-V relaxation savings per function, MIR
# still linked 100%, and the accounting balances on the image.
#
#   run.sh <isadiff> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
isadiff=$1 work=$2 embench=${3:-} embench_flags=${4:-}
here=$(cd "$(dirname "$0")" && pwd)
rm -rf "$work" && mkdir -p "$work" && work=$(cd "$work" && pwd)
fail=0
# No startup code and no libc: undefined calls resolve to 0, which is enough to see relaxation.
link='["-nostdlib", "-Wl,--unresolved-symbols=ignore-all", "-Wl,--no-gc-sections"]'

check_config() { # check_config <config> <out dir> <name>
  "$isadiff" build "$1" --out "$2" --strict > /dev/null 2> "$2.log" || { echo "FAIL: $3: build (accounting?)"; tail -3 "$2.log"; fail=1; return; }
  mir=$("$isadiff" check --mir "$1" --out "$2" 2>&1)
  grep -q "(100.00%)" <<< "$mir" || { echo "FAIL: $3: MIR linking: $(tail -1 <<< "$mir")"; fail=1; }
  report=$("$isadiff" report "$2/result.isadiff")
  relax=$(sed -n '/^linker relaxation/,/^$/p' <<< "$report" | grep "^  rv32:")
  [ -n "$relax" ] || { echo "FAIL: $3: no relaxation on rv32"; fail=1; }
  echo "$3: $relax"
}

jq --argjson link "$link" '.link_flags = $link | .sources |= map("'"$here"'/../corpus/" + .)' \
  "$here/../corpus/isadiff.json" > "$work/corpus.json"
check_config "$work/corpus.json" "$work/corpus" corpus
"$isadiff" report "$work/corpus/result.isadiff" | grep -q "spill 8" || { echo "FAIL: spill's two calls are not relaxed (8 B)"; fail=1; }
"$isadiff" report "$work/corpus/result.isadiff" --function spill | grep -qE "^ +[0-9a-f]+ +4 +jal " \
  || { echo "FAIL: spill's call is not a jal in the image"; fail=1; }

if [ -n "$embench" ]; then
  bash "$here/../embench/configs.sh" "$embench" "$embench_flags" "$work/embench"
  for b in crc32 md5sum nettle-sha256 picojpeg qrduino statemate; do
    jq --argjson link "$link" '.link_flags = $link' "$work/embench/$b.json" > "$work/embench/$b-link.json"
    check_config "$work/embench/$b-link.json" "$work/embench/$b-link" "$b"
  done
fi
[ $fail -eq 0 ] && echo ok
exit $fail
