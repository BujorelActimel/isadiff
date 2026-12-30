#!/bin/bash
# Writes one isadiff config per Embench benchmark used in the feasibility
# study (Cortex-M33 and RV32 with Zba/Zbb/Zbs/Zcb/Zcmp, -Oz).
#
#   configs.sh <embench dir> "<extra include flags>" <out dir> [all]
# With "all": every benchmark in <embench dir>/src.
set -eu
embench=$1 flags=$2 out=$3
benchmarks="crc32 md5sum nettle-sha256 picojpeg qrduino statemate"
[ "${4:-}" = all ] && benchmarks=$(cd "$embench/src" && ls -d */ | tr -d / | tr "\n" " ")
mkdir -p "$out"
read -ra extra <<< "$flags"
for b in $benchmarks; do
  sources=()
  for s in "$embench/src/$b"/*.c; do sources+=("$s"); done
  jq -n --args '{
      sources: $ARGS.positional,
      common_flags: ["-Oz", "-ffunction-sections", "-fdata-sections", "-ffreestanding", "-fno-common",
                     "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
                     "-DGLOBAL_SCALE_FACTOR=1", "-DCPU_MHZ=1", "-DWARMUP_HEAT=1"],
      include: ($include),
      targets: [
        {name: "m33", flags: ["--target=thumbv8m.main-none-eabi", "-mcpu=cortex-m33", "-mfloat-abi=soft", "-mfpu=none"]},
        {name: "rv32", flags: ["--target=riscv32-unknown-elf", "-march=rv32imac_zba_zbb_zbs_zcb_zcmp", "-mabi=ilp32"]}
      ],
      out_dir: ($out)
    }' --argjson include "$(printf '%s\n' "${extra[@]}" "-I$embench/support" "-I$embench/src/$b" | jq -R . | jq -s .)" \
       --arg out "$out/$b" "${sources[@]}" > "$out/$b.json"
done
