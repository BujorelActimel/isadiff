# Findings

Observations about LLVM made while building isadiff (Homebrew LLVM 23.1.7).

## How much code keeps an exact IR ID

Share of code bytes (data excluded) whose line-table row carries a non-zero IR ID, Embench IoT at `-Oz`, Cortex-M33 and RV32IMAC+Zba/Zbb/Zbs/Zcb/Zcmp, one object per source file (`tests/attribute/run.sh`):

| benchmark | m33 | m33, spills excluded | rv32 |
|---|---|---|---|
| crc32 | 76.8% | 76.8% | 81.7% |
| md5sum | 80.5% | 79.2% | 85.2% |
| nettle-sha256 | 89.6% | 82.1% | 92.9% |
| picojpeg | 77.3% | 76.4% | 75.9% |
| qrduino | 81.3% | 80.6% | 80.7% |
| statemate | 82.2% | 82.2% | 86.1% |

The rest is code without an IR instruction: prologue and epilogue, spills and reloads, register copies, block-layout branches, constants materialized once, outlined code, and code whose location a pass dropped (`docs/attribution.md`). On Arm, some spill code carries a neighbour's location (see below); the middle column counts it as spill code, which is what `isadiff report` shows. RV32 spill code has no location, so its column needs no correction.

An earlier feasibility experiment reported 80–98% for the same benchmarks. It read `llvm-objdump -l` and carried the last printed line forward, but `llvm-objdump -l` prints no line-0 rows (its object for nettle-sha256 on Arm has 97 line-0 rows, none printed), so every instruction without an origin was counted as its predecessor's. Applying that rule to isadiff's attribution reproduces the experiment's numbers (10 of 12 exactly, qrduino within 1.4 points: the experiment linked each benchmark into one module), so the attribution agrees, and the exact numbers are the ones above.

## `!pcsections` is not a usable second channel (#35)

`!pcsections` metadata makes the asm printer emit the address of every tagged instruction's machine code into a named section, with auxiliary data. The plugin can tag every IR instruction with its ID (`ISADIFF_PCSECTIONS=1`, section `isadiff_pcs`); `tests/pcsections/measure.sh` compares the IDs found there with the IDs that have code according to the line table:

| | line-table IDs with code | in `isadiff_pcs` | share |
|---|---|---|---|
| nettle-sha256, Cortex-M33 | 767 | 182 | 23.7% |
| nettle-sha256, RV32 | 950 | 865 | 91.1% |

Code is byte-identical with and without the tags. But instruction selection drops most tags on Arm, and on RV32 clang **crashes** (segmentation fault, bus error) when the machine outliner runs on tagged code (`tests/corpus/outline.c`, Embench picojpeg). So isadiff relies on the line table only and doesn't use `!pcsections`, not even as a cross-check.

## Spill code: RISC-V has no location, Arm copies a neighbour's

Spills and reloads (MIR stores/loads to `type: spill-slot` stack objects) on RV32 never carry a debug location. On Cortex-M33 (Thumb-2) about half of them carry the location of a neighbouring instruction, so a naive line-table attribution credits spill code to an unrelated IR instruction:

| benchmark | m33 spills (copied / none) | m33 reloads (copied / none) | rv32 spills | rv32 reloads |
|---|---|---|---|---|
| md5sum | 0 / 4 | 3 / 5 | — | — |
| nettle-sha256 | 53 / 32 | 68 / 49 | 0 / 33 | 0 / 30 |
| picojpeg | 9 / 13 | 15 / 20 | 0 / 1 | 0 / 5 |
| qrduino | 4 / 21 | 12 / 14 | 0 / 8 | 0 / 8 |

The difference is in the targets' spill code: Arm's `storeRegToStackSlot`/`loadRegFromStackSlot` take the debug location of the instruction at the insertion point, RISC-V's don't. isadiff reports spills and reloads by their MIR memory operands whatever their location, and records the copied ID. This lowers Arm's exact coverage (nettle-sha256: 89.6% → 82.1%).

## The machine outliner drops IR locations

At `-Oz`, LLVM's machine outliner moves instruction sequences that repeat across functions into `OUTLINED_FUNCTION_<n>` and calls them (Arm: `bl`, with `lr` saved in a register around the call; RISC-V: `auipc t0` + `jalr t0, t0`). The outlined instructions lose their debug locations, so in the line table they have no IR ID: the code of the IR instructions they came from appears in no function's attribution, and those IR instructions look as if they had no code. `tests/corpus/outline.c` shows it: three functions share six multiply-and-store statements; on Cortex-M33 `OUTLINED_FUNCTION_0` is 38 bytes and each caller shrinks to 20 bytes, on RV32 50 and 16 bytes. isadiff reports this code with the reason `outlined` (#19).

## Debug info renumbers machine-outlined functions

In Embench picojpeg (`libpicojpeg.c`, `-Oz`), the code of `OUTLINED_FUNCTION_3` and `OUTLINED_FUNCTION_4` swaps between a build with `-g` and one without, on both Cortex-M33 and RV32. The stamped debug info of the isadiff plugin has the same effect on Cortex-M33. The code itself is identical: the same set of outlined functions exists in both builds, and call sites (relocations) point to the corresponding one. Only the numbering differs, so the machine outliner's order of creating outlined functions depends on debug locations.

isadiff's identity check (`isadiff check --identity`) therefore compares outlined functions as a set, by content, and reports a renumbering as a note, not as a code change. Anything comparing builds by function name should do the same.

## `-g` changes code: MachineSink on Arm (Embench ud, #52)

Running isadiff on all 19 Embench IoT benchmarks (Cortex-M33, RV32, `-Oz`, LLVM 23.1.7), one function's code depends on `-g`: `ludcmp` in `ud` is 380 bytes with `-g` and 376 without. Without `-g`, the compare folds into a flag-setting subtract:

```
subs.w  r9, r6, #1
```

With `-g`, it doesn't:

```
cmp     r6, #1
...
sub.w   r9, r6, #1
```

The MIR (debug instructions and metadata numbers removed) is identical up to MachineSink and differs right after it: with `-g`, MachineSink sinks the `t2SUBri` into a successor block, so the peephole optimizer can no longer fold the `cmp` into it. Debug values must not change sinking decisions, so this is an LLVM bug.

To reproduce: compile `src/ud/libud.c` for `thumbv8m.main-none-eabi -mcpu=cortex-m33 -mfloat-abi=soft -Oz` to IR with and without `-g`, then compare `llc -stop-before=machine-sink` and `llc -stop-after=machine-sink` for `ludcmp`.

For isadiff this is benign: the plugin replaces the debug info with line tables only (no variables, so no `DBG_VALUE`s), and its code is byte-identical to the build without `-g`, the code that ships. The identity check (`isadiff check --identity`) accepts that case with a note and still reports the `-g` difference. All other 18 benchmarks: identical with and without the plugin and with and without `-g`.

## Target-only code from the middle end: LFTR on RISC-V (Embench depthconv, #54)

In the evaluation on all of Embench, most benchmarks have under 2% of their machine code bytes in IR with no counterpart on the other target; rv32 has 23.6% in depthconv and 10.2% in nettle-aes. In both, the IR itself differs between the targets, so the code is genuinely target-only rather than missed by the matcher.

**depthconv.** In `DepthwiseConvPerChannel`, the `batch` and `out_y` loops run once. Before IndVarSimplify, the function's IR is the same on both targets. On rv32, IndVarSimplify then rewrites the exit conditions of seven loops (linear function test replacement, LFTR: `%exitcond = icmp eq %iv, 1`); on m33 it rewrites none. At the end, rv32's IR keeps seven loops and m33's three, and the loop control of the one-trip loops exists only on rv32. With `-mllvm -disable-lftr`, rv32's `DepthwiseConvPerChannel` drops from 298 to 194 bytes (m33: 132 either way).

LFTR is not a bad idea in general. Turning it off across all 19 benchmarks makes rv32 code bigger in most of them (nettle-aes +120 bytes, edn +46, qrduino +30) and smaller in a few (depthconv −98, picojpeg −20, slre −20). On m33 the effect is a few bytes either way.

**Why only on RISC-V: the cost of the exit count.** Take rv32's module just before the first IndVarSimplify run and run IndVarSimplify alone on it, once as RISC-V and once retargeted to the Cortex-M33 (triple, data layout, target attributes): it rewrites 18 loop exits for RISC-V and 4 for Arm. The IR is the same, so the target decides. LFTR skips a loop when expanding its exit count costs more than `-scev-cheap-expansion-budget` (4 by default), and that cost comes from each target's cost model (TTI). With a budget of 8 or more, Arm rewrites all 18 too. So the difference is a cost-model threshold: the same expression is "cheap" on RISC-V and not on Arm, and in depthconv the cheap path costs RISC-V 104 bytes.

**nettle-aes.** `_nettle_aes_encrypt` has 360 IR instructions on rv32 and 243 on m33. The rv32-only IR is mostly byte extraction and byte stores (`lshr`, `trunc`, `store i8`), plus a `umax` loop bound.

This is the two-level split at work: isadiff matches what both targets have, and what only one target has is labelled as such ("no match" in the GUI, `target-only` in the report), whether its cause is the back end or, as here, the middle end.
