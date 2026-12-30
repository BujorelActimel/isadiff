#!/bin/bash
# The evaluation table (docs/evaluation.md, docs/evaluation.csv): isadiff on
# Embench IoT at -Oz, Cortex-M33 vs RV32IMAC+Zba/Zbb/Zbs/Zcb/Zcmp.
#
#   eval.sh <isadiff> <embench dir> "<extra include flags>" <work dir> <docs dir>
set -u -o pipefail
isadiff=$1 embench=$2 flags=$3 work=$4 docs=$5
here=$(cd "$(dirname "$0")" && pwd)
[ -n "$embench" ] || { echo "set ISADIFF_EMBENCH_DIR (and ISADIFF_EMBENCH_FLAGS) to run the evaluation"; exit 1; }
rm -rf "$work" && mkdir -p "$work"
bash "$here/configs.sh" "$embench" "$flags" "$work" all
benches=$(cd "$work" && for f in *.json; do printf "%s " "${f%.json}"; done)
csv=$docs/evaluation.csv
echo "benchmark,target,code_bytes,data_bytes,exact_pct,frame,spill,reload,copy,layout,const_pool,jump_table,outlined,padding,constant,dropped,unknown,unknown_pct_of_no_origin,structural_pct,location_pct,block_pct,target_only_pct,same_ir_overlap_pct,accounting,identity" > "$csv"

for b in $benches; do
  config=$work/$b.json
  "$isadiff" build "$config" > /dev/null 2>&1 || { echo "build failed: $b"; exit 1; }
  accounting=ok identity=ok
  "$isadiff" check --accounting "$config" > /dev/null 2>&1 || accounting=FAIL
  "$isadiff" check --identity "$config" > /dev/null 2>&1 || identity=FAIL
  jq '.mode = "same-ir" | .targets |= [.[1], .[0]] | .out_dir += "-same"' "$config" > "$work/$b-same.json"
  "$isadiff" build "$work/$b-same.json" > /dev/null 2>&1 || { echo "same-IR build failed: $b"; exit 1; }
  same=$("$isadiff" report "$work/$b-same/result.isadiff")
  jsonl=$work/$b/result.isadiff.jsonl
  for t in m33 rv32; do
    # Overlap in same-IR mode: of the IR instructions with code on t, how many also have code on the other target.
    overlap=$(grep "^  $t:" <<< "$same" | sed -E 's/.*\(([0-9.]+)%\).*/\1/')
    jq -r -s --arg t "$t" --arg b "$b" --arg overlap "$overlap" --arg acc "$accounting" --arg id "$identity" '
      (map(select(.rec == "group")) | map({(.id): .confidence}) | add // {}) as $conf
      | (map(select(.rec == "summary"))[0].targets[$t]) as $s
      | (map(select(.rec == "insn" and .target == $t and .kind == "code" and .group != null))) as $grouped
      | (map(select(.rec == "ir" and .target == $t and .state == "target-only")) | map(.text)) as $only
      | ($grouped | map(.size) | add // 0) as $g
      | ($grouped | group_by($conf[.group]) | map({(.[0].group | $conf[.]): (map(.size) | add)}) | add // {}) as $by
      | ($s.no_origin) as $n
      | ([$n[]] | add // 0) as $none
      | def pct(x): if $g > 0 then (100 * x / $g * 10 | round / 10) else 0 end;
      [$b, $t, ($s.total - $s.data), $s.data, $s.coverage,
       ($n.frame // 0), ($n.spill // 0), ($n.reload // 0), ($n.copy // 0), ($n.layout // 0), ($n["const-pool"] // 0),
       ($n["jump-table"] // 0), ($n.outlined // 0), ($n.padding // 0), ($n.constant // 0), ($n.dropped // 0),
       ($n.unknown // 0), (if $none > 0 then (100 * ($n.unknown // 0) / $none * 10 | round / 10) else 0 end),
       pct($by.structural // 0), pct($by.location // 0), pct($by.block // 0), pct($by.exact // 0 | . * 0),
       ($overlap | tonumber? // 0), $acc, $id] | @csv' "$jsonl" >> "$csv"
  done
done
# target-only bytes: the code bytes of groups with one target, from the report.
for b in $benches; do
  report=$("$isadiff" report "$work/$b/result.isadiff")
  for t in m33 rv32; do
    line=$(grep "^  $t " <<< "$report")
    to=0
    grep -q target-only <<< "$line" && to=$(sed -E 's/.*target-only [0-9]+ insts [0-9]+ B \(([0-9.]+)%\).*/\1/' <<< "$line")
    awk -F, -v OFS=, -v b="\"$b\"" -v t="\"$t\"" -v to="$to" '$1 == b && $2 == t { $22 = to } { print }' "$csv" > "$csv.tmp" && mv "$csv.tmp" "$csv"
  done
done

md=$docs/evaluation.md
{
  echo "# Evaluation"
  echo
  echo "isadiff on all $(wc -w <<< "$benches" | tr -d " ") [Embench IoT](https://github.com/embench/embench-iot) benchmarks at \`-Oz\`: Cortex-M33 (\`thumbv8m.main-none-eabi\`, soft float) and RV32IMAC + Zba/Zbb/Zbs/Zcb/Zcmp (\`ilp32\`), one object per source file, LLVM $("$isadiff" --version | sed 's/.*LLVM \(.*\))/\1/'). Regenerate with \`cmake --build build --target eval\` (needs \`ISADIFF_EMBENCH_DIR\` and \`ISADIFF_EMBENCH_FLAGS\`). The numbers are also in \`evaluation.csv\`."
  echo
  echo "## Where the bytes go"
  echo
  echo "Code bytes (data excluded), the share with an exact IR origin, and code bytes without one by reason (\`docs/attribution.md\`). Accounting: every byte attributed exactly once. Identity: the plugin doesn't change code."
  echo
  echo "| benchmark | target | code | data | exact | frame | spill | reload | copy | layout | const-pool | jump-table | outlined | padding | constant | dropped | unknown | accounting | identity |"
  echo "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"
  tail -n +2 "$csv" | tr -d '"' | awk -F, '{ printf "| %s | %s | %s | %s | %s%% | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |\n", $1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13, $14, $15, $16, $17, $24, $25 }'
  echo
  echo "## Matching across targets"
  echo
  echo "Own IR per target: the machine bytes of IR instructions with code, by the confidence of their cross-target group (\`docs/matching.md\`). Same IR: RV32's IR lowered for both targets; of the IR instructions with code on a target, the share that also has code on the other."
  echo
  echo "| benchmark | target | structural | location | block | target-only | same-IR overlap |"
  echo "|---|---|---|---|---|---|---|"
  tail -n +2 "$csv" | tr -d '"' | awk -F, '{ printf "| %s | %s | %s%% | %s%% | %s%% | %s%% | %s%% |\n", $1, $2, $19, $20, $21, $22, $23 }'
  echo
  cat "$here/evaluation-notes.md"
} > "$md"
echo "wrote $md and $csv"
