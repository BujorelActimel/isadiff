#!/bin/bash
# GUI interactions (#41), driven by --script and checked through the state
# the script dumps. The window is 1600x1000 (points); coordinates below are
# for that size with the default pane widths.
#
#   run.sh <isadiff> <odin> <work dir>
set -u -o pipefail
isadiff=$1 odin=$2 work=$3
here=$(cd "$(dirname "$0")" && pwd)
if [ "$(uname)" = Linux ] && [ -z "${DISPLAY:-}" ]; then echo "no display"; exit 77; fi
rm -rf "$work" && mkdir -p "$work" && work=$(cd "$work" && pwd)
gui=$work/isadiff-gui
"$odin" build "$here/../../gui" -out:"$gui" > "$work/odin.log" 2>&1 || { echo "FAIL: odin build"; cat "$work/odin.log"; exit 1; }
jq '.sources |= map("'"$here"'/../corpus/" + .)' "$here/../corpus/isadiff.json" > "$work/isadiff.json"
"$isadiff" build "$work/isadiff.json" --out "$work/out" > /dev/null 2>&1 || { echo "FAIL: build"; exit 1; }
fail=0

run() { # run <name> <function> <script lines...>
  name=$1 fn=$2; shift 2
  printf '%s\n' "$@" > "$work/$name.txt"
  "$gui" "$work/out/result.isadiff" --function "$fn" --script "$work/$name.txt" 2> "$work/$name.log" | tee "$work/$name.out"
  [ "${PIPESTATUS[0]}" = 3 ] && { echo "no display: skipped"; exit 77; }
}
expect() { # expect <name> <grep pattern>: the dump must contain it
  grep -qE -- "$2" "$work/$1.out" || { echo "FAIL: $1: no '$2' in:"; sed 's/^/    /' "$work/$1.out"; fail=1; }
}
reject() {
  ! grep -qE -- "$2" "$work/$1.out" || { echo "FAIL: $1: unexpected '$2'"; fail=1; }
}

# Close the m33 machine code pane with its x, then reopen it from its chip.
run close shift_fold "wait 3" "close m33 machine code" "wait 2" "dump" "chip m33 machine code" "wait 2" "dump" "quit" > /dev/null
expect close "pane: m33 machine code .* \(closed\)"
[ "$(grep -c '(closed)' "$work/close.out")" = 1 ] || { echo "FAIL: close: closed once, then reopened"; fail=1; }

# Pick a function in the function list.
run picker add "wait 3" "move 1260 186" "wait 1" "click 1260 186" "wait 2" "dump" "quit" > /dev/null
expect picker "^function: spill$"

# n selects the next group; Escape clears the selection.
run keys spill "wait 3" "key esc" "key n" "wait 1" "dump" "key esc" "wait 1" "dump" "quit" > /dev/null
expect keys "^selected group: "
[ "$(grep -c '^selected group' "$work/keys.out")" = 1 ] || { echo "FAIL: keys: Escape did not clear the selection"; fail=1; }

# The "inlined x2" tag of square's body cycles through its two inline sites.
run inline inline_call "wait 3" "line source | return x * x | tag" "wait 1" "dump" "line source | return x * x | tag" "wait 1" "dump" "quit" > /dev/null
expect inline "selected: .*IR.*%mul\.i = "
expect inline "selected: .*IR.*%mul\.i2 = "

# Function list search: typing narrows the list (Enter keeps focus).
run search add "wait 3" "move 1300 38" "wait 1" "click 1300 38" "type outline_b" "wait 2" "move 1260 87" "wait 1" "click 1260 87" "wait 2" "dump" "quit" > /dev/null
expect search "^function: outline_b$"

# ] and [ move through the function list.
run brackets add "wait 3" "key ]" "wait 1" "key ]" "wait 1" "dump" "key [" "wait 1" "dump" "quit" > /dev/null
expect brackets "^function: rotate$"
expect brackets "^function: shift_fold$"

# Every function, one after the other (the number of panes changes between
# shared and per-target IR: #43).
steps=()
for i in $(seq 20); do steps+=("key ]" "move 400 $((100 + i * 10))"); done
run all add "wait 3" "${steps[@]}" "dump" "quit" > /dev/null
expect all "^function: OUTLINED_FUNCTION_0 \\(rv32, outline\\)$"

# Jumps in the machine code: loop_iv's loop on both targets (#45).
run jumps loop_iv "wait 3" "dump" "quit" > /dev/null
expect jumps "^jumps: m33 machine code .*: 1$"
expect jumps "^jumps: rv32 machine code .*: 2$"

# h opens the help window and closes it again (#46).
run help add "wait 3" "key h" "wait 1" "dump" "key h" "wait 1" "dump" "quit" > /dev/null
[ "$(grep -c 'windows:.* help' "$work/help.out")" = 1 ] || { echo "FAIL: help: h did not toggle the help window"; fail=1; }

# Cmd+C copies the selected piece: the eor.w on m33 and srli + xor on rv32 (#57).
run copy shift_fold "wait 3" "line rv32 machine code | srli" "wait 1" "key cmd+c" "wait 1" "dump" "quit" > /dev/null
expect copy "^copied: .*eor.w r0, r0, r1, lsr #3"
expect copy "^copied: .*srli a1, a1, 0x3"
expect copy "^copied: .*xor a0, a0, a1"
reject copy "^windows:.*connectors"

# Zoom: Cmd/Ctrl + = twice, then 0; the selection stays (#58).
run zoom shift_fold "wait 3" "line rv32 machine code | srli" "key cmd+=" "wait 1" "key cmd+=" "wait 1" "dump" "key cmd+0" "wait 1" "dump" "quit" > /dev/null
expect zoom "^text size: 18$"
[ "$(grep -c '^selected: rv32 machine code.*srli' "$work/zoom.out")" = 2 ] || { echo "FAIL: zoom: the selection did not survive"; fail=1; }
[ "$(tail -n +2 "$work/zoom.out" | grep -c '^text size: 14$')" -ge 1 ] || { echo "FAIL: zoom: Cmd+0 did not reset"; fail=1; }

# A switch (printed by LLVM over several lines) is one line in the IR pane (#70).
run switch switch_table "wait 3" "line IR | switch i32" "wait 1" "dump" "quit" > /dev/null
expect switch "^selected: IR.*switch i32 %x, label %return \[ i32 0, label %sw.bb i32 1.* \]$"

[ $fail -eq 0 ] && echo ok
exit $fail
