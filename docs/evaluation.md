# Evaluation

isadiff on six [Embench IoT](https://github.com/embench/embench-iot) benchmarks at `-Oz`: Cortex-M33 (`thumbv8m.main-none-eabi`, soft float) and RV32IMAC + Zba/Zbb/Zbs/Zcb/Zcmp (`ilp32`), one object per source file, LLVM 23.1.7. Regenerate with `cmake --build build --target eval` (needs `ISADIFF_EMBENCH_DIR` and `ISADIFF_EMBENCH_FLAGS`). The numbers are also in `evaluation.csv`.

## Where the bytes go

Code bytes (data excluded), the share with an exact IR origin, and code bytes without one by reason (`docs/attribution.md`). Accounting: every byte attributed exactly once. Identity: the plugin doesn't change code.

| benchmark | target | code | data | exact | frame | spill | reload | copy | layout | const-pool | jump-table | outlined | padding | constant | dropped | unknown | accounting | identity |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| crc32 | m33 | 112 | 4 | 76.8% | 4 | 0 | 0 | 8 | 0 | 2 | 0 | 0 | 2 | 10 | 0 | 0 | ok | ok |
| crc32 | rv32 | 142 | 0 | 81.7% | 4 | 0 | 0 | 10 | 0 | 0 | 0 | 0 | 0 | 12 | 0 | 0 | ok | ok |
| md5sum | m33 | 442 | 40 | 79.2% | 10 | 14 | 16 | 18 | 0 | 8 | 0 | 0 | 2 | 20 | 4 | 0 | ok | ok |
| md5sum | rv32 | 542 | 0 | 85.2% | 4 | 0 | 0 | 34 | 0 | 0 | 0 | 0 | 0 | 38 | 4 | 0 | ok | ok |
| nettle-sha256 | m33 | 3356 | 28 | 82.1% | 28 | 204 | 262 | 54 | 0 | 10 | 0 | 0 | 8 | 20 | 14 | 0 | ok | ok |
| nettle-sha256 | rv32 | 3592 | 0 | 92.9% | 16 | 66 | 60 | 58 | 0 | 0 | 0 | 0 | 0 | 42 | 12 | 0 | ok | ok |
| picojpeg | m33 | 5926 | 464 | 76.4% | 74 | 48 | 80 | 88 | 104 | 142 | 0 | 232 | 18 | 370 | 244 | 0 | ok | ok |
| picojpeg | rv32 | 7446 | 0 | 75.9% | 24 | 2 | 10 | 124 | 114 | 0 | 24 | 232 | 0 | 444 | 824 | 0 | ok | ok |
| qrduino | m33 | 4978 | 184 | 80.6% | 48 | 50 | 56 | 72 | 26 | 148 | 0 | 198 | 16 | 294 | 56 | 0 | ok | ok |
| qrduino | rv32 | 5726 | 0 | 80.7% | 24 | 16 | 16 | 98 | 46 | 0 | 8 | 362 | 0 | 412 | 122 | 0 | ok | ok |
| statemate | m33 | 2728 | 64 | 82.2% | 22 | 0 | 0 | 10 | 58 | 6 | 0 | 86 | 8 | 106 | 190 | 0 | ok | ok |
| statemate | rv32 | 3256 | 0 | 86.1% | 10 | 0 | 0 | 16 | 38 | 0 | 0 | 42 | 0 | 108 | 238 | 0 | ok | ok |

## Matching across targets

Own IR per target: the machine bytes of IR instructions with code, by the confidence of their cross-target group (`docs/matching.md`). Same IR: RV32's IR lowered for both targets; of the IR instructions with code on a target, the share that also has code on the other.

| benchmark | target | structural | location | block | target-only | same-IR overlap |
|---|---|---|---|---|---|---|
| crc32 | m33 | 100% | 0% | 0% | 0.0% | 95.7% |
| crc32 | rv32 | 100% | 0% | 0% | 0.0% | 91.7% |
| md5sum | m33 | 96% | 0% | 4% | 0.0% | 96.7% |
| md5sum | rv32 | 95.2% | 0% | 4.8% | 0.0% | 90.6% |
| nettle-sha256 | m33 | 98.3% | 0% | 1.7% | 0.0% | 99.1% |
| nettle-sha256 | rv32 | 98.6% | 0% | 1.4% | 0.0% | 80.0% |
| picojpeg | m33 | 91% | 1.2% | 7.7% | 0.0% | 91.3% |
| picojpeg | rv32 | 91.1% | 1.6% | 7.3% | 0.0% | 83.4% |
| qrduino | m33 | 87.9% | 0% | 11.2% | 0.8% | 91.1% |
| qrduino | rv32 | 87.1% | 0% | 12.2% | 0.8% | 89.4% |
| statemate | m33 | 76.4% | 0.9% | 18.2% | 4.5% | 96.5% |
| statemate | rv32 | 82.8% | 1.1% | 15.1% | 1.0% | 83.9% |

## Compared with the feasibility experiment

An experiment before isadiff (debugify IDs on one linked module per benchmark, the same targets and flags) reported:

- **80–98% of code bytes with an exact IR ID.** That was too high: its analysis read `llvm-objdump -l`, which prints no line-0 rows, and carried the last printed line forward, so code without an origin was credited to its predecessor. With the same carry-forward rule, isadiff's attribution reproduces those numbers (10 of 12 exactly, the rest within 1.4 points; `tests/attribute`). The exact share is the `exact` column above. On Cortex-M33 it is a little lower still, because about half of Arm's spill code carries a neighbour's location and isadiff counts it as spill code (`docs/findings.md`).
- **95–99% of IR IDs with code on Arm also have code on RISC-V (same IR).** isadiff measures 91–99% (`same-IR overlap`, m33 rows). The two lower benchmarks, picojpeg and qrduino, have the most machine-outlined code; the outliner drops IR locations, differently on each target.
- **Arm code from RISC-V's IR is within a few bytes of Arm code from its own IR** (picojpeg 5930 vs 5922 B in the experiment). isadiff: picojpeg 5934 vs 5926 B, qrduino 4986 vs 4978 B, statemate 2724 vs 2728 B, the others equal (`tests/same_ir`): back end and ISA dominate the size difference, not the middle end.
- **In nettle-sha256, Arm folds 128 rotates (`fshl`) and 32 right shifts into the shifted operand of another instruction**, which RISC-V executes separately (`rori`, `srli`). isadiff (own IR per target): on Cortex-M33, 128 `fshl` and 35 `lshr` are `folded`; on RV32 all 208 `fshl` have code. A typical group: Arm `eor.w r2, r2, r5, ror #13` (4 B) against RISC-V `rori` + `xor` (6 B).
