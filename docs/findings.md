# Findings

Observations about LLVM made while building isadiff (Homebrew LLVM 23.1.7).

## How much code keeps an exact IR ID

Share of code bytes (data excluded) whose line-table row carries a non-zero IR ID, Embench IoT at `-Oz`, Cortex-M33 and RV32IMAC+Zba/Zbb/Zbs/Zcb/Zcmp, one object per source file (`tests/attribute/run.sh`):

| benchmark | m33 | rv32 |
|---|---|---|
| crc32 | 76.8% | 81.7% |
| md5sum | 80.5% | 85.2% |
| nettle-sha256 | 89.6% | 92.9% |
| picojpeg | 77.3% | 75.9% |
| qrduino | 81.3% | 80.7% |
| statemate | 82.2% | 86.1% |

The rest is code without an IR instruction: prologue and epilogue, spills and reloads, register copies, block-layout branches, constants materialized once.

An earlier feasibility experiment reported 80–98% for the same benchmarks. It read `llvm-objdump -l` and carried the last printed line forward, but `llvm-objdump -l` prints no line-0 rows (its object for nettle-sha256 on Arm has 97 line-0 rows, none printed), so every instruction without an origin was counted as its predecessor's. Applying that rule to isadiff's attribution reproduces the experiment's numbers (10 of 12 exactly, qrduino within 1.4 points: the experiment linked each benchmark into one module), so the attribution agrees, and the exact numbers are the ones above.

## Debug info renumbers machine-outlined functions

In Embench picojpeg (`libpicojpeg.c`, `-Oz`), the code of `OUTLINED_FUNCTION_3` and `OUTLINED_FUNCTION_4` swaps between a build with `-g` and one without, on both Cortex-M33 and RV32. The stamped debug info of the isadiff plugin has the same effect on Cortex-M33. The code itself is identical: the same set of outlined functions exists in both builds, and call sites (relocations) point to the corresponding one. Only the numbering differs, so the machine outliner's order of creating outlined functions depends on debug locations.

isadiff's identity check (`isadiff check --identity`) therefore compares outlined functions as a set, by content, and reports a renumbering as a note, not as a code change. Anything comparing builds by function name should do the same.
