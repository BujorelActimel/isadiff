#!/bin/bash
# The screenshots in the README and docs/gui.md, made by script from the
# corpus (needs a display, and macOS for sips).
#
#   docs/images/make.sh <isadiff> <isadiff-gui> <work dir>
set -eu -o pipefail
isadiff=$1 gui=$2 work=$3
here=$(cd "$(dirname "$0")" && pwd)
corpus=$here/../../tests/corpus
mkdir -p "$work" && work=$(cd "$work" && pwd)
jq '.sources |= map("'"$corpus"'/" + .)' "$corpus/isadiff.json" > "$work/isadiff.json"
"$isadiff" build "$work/isadiff.json" --out "$work/out" > /dev/null

# shot <name> <function> <script lines...>: the window is 1600x1000 points.
shot() {
  name=$1 fn=$2; shift 2
  printf '%s\n' "wait 3" "$@" "wait 3" "shot $work/$name.raw.png" "quit" > "$work/$name.txt"
  "$gui" "$work/out/result.isadiff" --function "$fn" --script "$work/$name.txt" > /dev/null
  sips -Z 1600 "$work/$name.raw.png" --out "$here/$name.png" > /dev/null
  echo "$here/$name.png"
}

# A folded shift: hover the rv32 srli, the m33 eor.w selected.
shot shift_fold shift_fold "line m33 machine code | eor.w" "move 1050 49"
# Code without an IR origin: a register copy hovered.
shot spill spill "line m33 machine code | push" "move 820 85"
# Jumps: rv32's loop branch hovered.
shot loop_iv loop_iv "line rv32 machine code | bnez" "move 1060 175"
# The summary.
shot summary add "key s" "move 10 990"
