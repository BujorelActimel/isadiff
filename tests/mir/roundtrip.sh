#!/bin/bash
# Do the .mir files describe exactly the code in the objects? For every unit
# of a build directory, regenerate the object from its MIR with
# `llc -start-after=<pass>` and compare it with the real object. Prints one
# line per unit and a summary; with --strict, any difference fails.
#
#   roundtrip.sh <test_compare> <llvm bin dir> <build out dir> [--strict]
set -u -o pipefail
test_compare=$1 bin=$2 out=$3 strict=${4:-}
same=0 differ=0 unparsable=0
for tdir in "$out"/*/; do
  [ -f "$tdir/mir-pass.txt" ] || continue
  pass=$(cat "$tdir/mir-pass.txt")
  for mir in "$tdir"*.mir; do
    o=${mir%.mir}.o
    regen=${mir%.mir}.from-mir.o
    if ! "$bin/llc" -start-after="$pass" -filetype=obj -function-sections -data-sections -use-unknown-locations=Enable \
         -emit-call-site-info "$mir" -o "$regen" 2> "$regen.log"; then
      echo "unparsable: $mir: $(head -1 "$regen.log")"
      unparsable=$((unparsable + 1))
      continue
    fi
    diff=$("$test_compare" "$o" "$regen" x x x 2>&1)
    if [ -z "$diff" ]; then
      same=$((same + 1))
    else
      echo "differs: $mir"; echo "$diff" | head -4
      differ=$((differ + 1))
    fi
  done
done
echo "MIR round trip: $same identical, $differ different, $unparsable not parsable by llc"
[ "$strict" != --strict ] || [ $differ -eq 0 ]
