#!/bin/bash
# Research (#35): how many IR instructions keep their !pcsections tag through
# code generation, compared with the line table? Builds a config twice (with
# and without ISADIFF_PCSECTIONS=1), checks the code is the same, and counts
# per target the IDs found in the isadiff_pcs section against the IDs that
# have code according to the line table.
#
#   measure.sh <isadiff> <test_compare> <llvm bin dir> <config> <work dir>
set -u -o pipefail
isadiff=$1 test_compare=$2 bin=$3 config=$4 work=$5
rm -rf "$work" && mkdir -p "$work"
ISADIFF_PCSECTIONS=1 "$isadiff" build "$config" --out "$work/pcs" > /dev/null 2> "$work/pcs.log" || exit 1
"$isadiff" build "$config" --out "$work/plain" > /dev/null 2>&1 || exit 1
printf "%-6s %10s %10s %8s %10s %s\n" target line-table pcsections both coverage "code identical"
for t in $(jq -r '.targets[].name' "$config"); do
  identical=yes lt=0 pc=0 both=0
  for o in "$work/pcs/$t"/*.o; do
    [[ $o == *.from-mir.o ]] && continue
    plain=$work/plain/$t/$(basename "$o")
    # Code sections only: the pcs build has extra sections.
    d=$("$test_compare" "$o" "$plain" x x x | grep -v "isadiff_pcs" | grep -E "\.text|symbol")
    [ -z "$d" ] || identical=no
    # IDs in isadiff_pcs: entries are a 32-bit PC-relative address and the ID.
    "$bin/llvm-readelf" -x isadiff_pcs "$o" 2> /dev/null | awk '/^ *0x/ { for (i = 2; i <= 5; i++) w[n++] = $i }
      END { for (i = 1; i < n; i += 2) { h = w[i]; v = 0
        for (b = 7; b >= 1; b -= 2) v = v * 256 + ("0x" substr(h, b, 2)) + 0; print v } }' | sort -un > "$o.pcs"
    # IDs with code in the line table (from the side table and attribution of this build).
    jq -r -s --arg t "$t" --arg src "$(basename "${o%.o}")" '.[] | select(.rec == "ir" and .target == $t
      and (.state == "code" or .state == "target-only") and .info.id != null) | .info.id' \
      "$work/pcs/result.isadiff.jsonl" > /dev/null
  done
  # Per target over all objects: distinct (object, ID) pairs.
  lt=$(jq -r -s --arg t "$t" '[.[] | select(.rec == "ir" and .target == $t and (.state == "code" or .state == "target-only"))] | length' "$work/pcs/result.isadiff.jsonl")
  pc=$(cat "$work/pcs/$t"/*.o.pcs 2> /dev/null | grep -vc '^0$')
  printf "%-6s %10s %10s %8s %9.1f%% %s\n" "$t" "$lt" "$pc" - "$(awk -v a="$pc" -v b="$lt" 'BEGIN { print b ? 100 * a / b : 0 }')" "$identical"
done
echo "LLVM warnings about lost !pcsections: $(grep -c "loosing !pcsections" "$work/pcs.log")"
