#!/bin/bash
# Level-1 attribution: `add` in add() is one machine add on each target, and
# (with Embench) the share of code bytes with an IR ID per benchmark and
# target, compared with the feasibility study.
#
#   run.sh <isadiff> <test_attribute> <work dir> [<embench dir> <extra include flags>]
set -u -o pipefail
isadiff=$1 test_attribute=$2 work=$3 embench=${4:-} embench_flags=${5:-}
here=$(dirname "$0")
rm -rf "$work" && mkdir -p "$work"
fail=0

"$isadiff" build "$here/isadiff.json" --out "$work/sample" > /dev/null || fail=1
"$test_attribute" "$work/sample/m33/.._pass_sample.o" "$work/sample/m33/.._pass_sample.ids.json" --expect add add "add " > /dev/null || fail=1
"$test_attribute" "$work/sample/rv32/.._pass_sample.o" "$work/sample/rv32/.._pass_sample.ids.json" --expect add add "add " > /dev/null || fail=1

if [ -n "$embench" ]; then
  # Feasibility study (debugify IDs on one linked module per benchmark): % of code bytes with an IR ID.
  expected() { # (bash 3 has no associative arrays)
    case $1 in
    crc32.m33) echo 79.6 ;; crc32.rv32) echo 83.1 ;; md5sum.m33) echo 94.1 ;; md5sum.rv32) echo 95.2 ;;
    nettle-sha256.m33) echo 98.3 ;; nettle-sha256.rv32) echo 97.9 ;; picojpeg.m33) echo 96.9 ;; picojpeg.rv32) echo 96.3 ;;
    qrduino.m33) echo 95.9 ;; qrduino.rv32) echo 94.7 ;; statemate.m33) echo 96.1 ;; statemate.rv32) echo 98.6 ;;
    esac
  }
  bash "$here/../embench/configs.sh" "$embench" "$embench_flags" "$work/embench"
  # exact: share of code bytes with an IR ID. carried: the study's rule (an
  # instruction without an ID counts as its predecessor's), to compare with
  # the study's column; it must be within 1.5 points.
  printf "%-14s %-5s %8s %8s %8s %8s\n" benchmark target bytes exact carried study
  for b in crc32 md5sum nettle-sha256 picojpeg qrduino statemate; do
    "$isadiff" build "$work/embench/$b.json" > /dev/null || { fail=1; continue; }
    for t in m33 rv32; do
      code=0 attributed=0 carried=0
      for o in "$work/embench/$b/$t"/*.o; do
        read -r c a k < <("$test_attribute" "$o" "${o%.o}.ids.json" | awk '{print $2, $5, $17}') || { echo "FAIL: $o"; fail=1; }
        code=$((code + c)) attributed=$((attributed + a)) carried=$((carried + k))
      done
      exact=$(awk -v a="$attributed" -v c="$code" 'BEGIN { printf "%.1f", 100 * a / c }')
      carry=$(awk -v a="$carried" -v c="$code" 'BEGIN { printf "%.1f", 100 * a / c }')
      study=$(expected "$b.$t")
      printf "%-14s %-5s %8d %7s%% %7s%% %7s%%\n" "$b" "$t" "$code" "$exact" "$carry" "$study"
      awk -v x="$carry" -v y="$study" 'BEGIN { d = x - y; exit (d > 1.5 || d < -1.5) }' \
        || { echo "FAIL: $b $t: carry-forward coverage $carry% is not within 1.5 points of the study's $study%"; fail=1; }
    done
  done
fi
[ $fail -eq 0 ] && echo ok
exit $fail
