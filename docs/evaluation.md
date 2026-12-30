# Evaluation

isadiff on all 19 [Embench IoT](https://github.com/embench/embench-iot) benchmarks at `-Oz`: Cortex-M33 (`thumbv8m.main-none-eabi`, soft float) and RV32IMAC + Zba/Zbb/Zbs/Zcb/Zcmp (`ilp32`), one object per source file, LLVM 23.1.7. Regenerate with `cmake --build build --target eval` (needs `ISADIFF_EMBENCH_DIR` and `ISADIFF_EMBENCH_FLAGS`). The numbers are also in `evaluation.csv`.

## Where the bytes go

Code bytes (data excluded), the share with an exact IR origin, and code bytes without one by reason (`docs/attribution.md`). Accounting: every byte attributed exactly once. Identity: the plugin doesn't change code.

| benchmark | target | code | data | exact | frame | spill | reload | copy | layout | const-pool | jump-table | outlined | padding | constant | dropped | unknown | accounting | identity |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| aha-mont64 | m33 | 932 | 20 | 71.7% | 22 | 28 | 34 | 14 | 0 | 8 | 0 | 66 | 2 | 40 | 50 | 0 | ok | ok |
| aha-mont64 | rv32 | 1096 | 0 | 89.1% | 6 | 16 | 16 | 14 | 8 | 0 | 0 | 0 | 0 | 16 | 44 | 0 | ok | ok |
| crc32 | m33 | 112 | 4 | 76.8% | 4 | 0 | 0 | 8 | 0 | 2 | 0 | 0 | 2 | 10 | 0 | 0 | ok | ok |
| crc32 | rv32 | 142 | 0 | 81.7% | 4 | 0 | 0 | 10 | 0 | 0 | 0 | 0 | 0 | 12 | 0 | 0 | ok | ok |
| depthconv | m33 | 180 | 28 | 70.0% | 10 | 0 | 0 | 6 | 6 | 18 | 0 | 0 | 2 | 12 | 0 | 0 | ok | ok |
| depthconv | rv32 | 388 | 0 | 74.2% | 6 | 12 | 16 | 24 | 2 | 0 | 0 | 0 | 0 | 40 | 0 | 0 | ok | ok |
| edn | m33 | 1110 | 40 | 76.9% | 34 | 58 | 60 | 12 | 0 | 20 | 0 | 0 | 0 | 64 | 8 | 0 | ok | ok |
| edn | rv32 | 1194 | 0 | 85.9% | 16 | 6 | 6 | 42 | 0 | 0 | 0 | 0 | 0 | 74 | 24 | 0 | ok | ok |
| huffbench | m33 | 1044 | 24 | 76.8% | 22 | 10 | 14 | 40 | 16 | 6 | 0 | 0 | 4 | 80 | 50 | 0 | ok | ok |
| huffbench | rv32 | 1294 | 0 | 72.6% | 16 | 4 | 4 | 46 | 22 | 0 | 0 | 42 | 0 | 102 | 118 | 0 | ok | ok |
| matmult-int | m33 | 398 | 48 | 76.4% | 18 | 2 | 4 | 10 | 2 | 16 | 0 | 0 | 4 | 38 | 0 | 0 | ok | ok |
| matmult-int | rv32 | 482 | 0 | 72.2% | 12 | 0 | 0 | 44 | 0 | 0 | 0 | 0 | 0 | 70 | 8 | 0 | ok | ok |
| md5sum | m33 | 442 | 40 | 79.2% | 10 | 14 | 16 | 18 | 0 | 8 | 0 | 0 | 2 | 20 | 4 | 0 | ok | ok |
| md5sum | rv32 | 542 | 0 | 85.2% | 4 | 0 | 0 | 34 | 0 | 0 | 0 | 0 | 0 | 38 | 4 | 0 | ok | ok |
| nettle-aes | m33 | 1766 | 60 | 76.2% | 36 | 82 | 72 | 54 | 6 | 34 | 0 | 84 | 4 | 28 | 20 | 0 | ok | ok |
| nettle-aes | rv32 | 2516 | 0 | 81.4% | 12 | 4 | 4 | 92 | 16 | 0 | 0 | 198 | 0 | 60 | 82 | 0 | ok | ok |
| nettle-sha256 | m33 | 3356 | 28 | 82.1% | 28 | 204 | 262 | 54 | 0 | 10 | 0 | 0 | 8 | 20 | 14 | 0 | ok | ok |
| nettle-sha256 | rv32 | 3592 | 0 | 92.9% | 16 | 66 | 60 | 58 | 0 | 0 | 0 | 0 | 0 | 42 | 12 | 0 | ok | ok |
| nsichneu | m33 | 9568 | 16 | 99.4% | 10 | 0 | 0 | 4 | 4 | 4 | 0 | 0 | 4 | 24 | 10 | 0 | ok | ok |
| nsichneu | rv32 | 9704 | 0 | 91.5% | 8 | 0 | 0 | 232 | 2 | 0 | 0 | 512 | 0 | 34 | 32 | 0 | ok | ok |
| picojpeg | m33 | 5926 | 464 | 76.4% | 74 | 48 | 80 | 88 | 104 | 142 | 0 | 232 | 18 | 370 | 244 | 0 | ok | ok |
| picojpeg | rv32 | 7446 | 0 | 75.9% | 24 | 2 | 10 | 124 | 114 | 0 | 24 | 232 | 0 | 444 | 824 | 0 | ok | ok |
| qrduino | m33 | 4978 | 184 | 80.6% | 48 | 50 | 56 | 72 | 26 | 148 | 0 | 198 | 16 | 294 | 56 | 0 | ok | ok |
| qrduino | rv32 | 5726 | 0 | 80.7% | 24 | 16 | 16 | 98 | 46 | 0 | 8 | 362 | 0 | 412 | 122 | 0 | ok | ok |
| sglib-combined | m33 | 4630 | 36 | 76.9% | 138 | 8 | 6 | 148 | 84 | 12 | 0 | 302 | 2 | 250 | 118 | 0 | ok | ok |
| sglib-combined | rv32 | 5294 | 0 | 83.1% | 50 | 8 | 8 | 166 | 86 | 0 | 0 | 162 | 0 | 210 | 206 | 0 | ok | ok |
| slre | m33 | 2058 | 16 | 70.7% | 32 | 50 | 100 | 82 | 54 | 8 | 0 | 50 | 2 | 142 | 82 | 0 | ok | ok |
| slre | rv32 | 2202 | 0 | 77.7% | 18 | 28 | 88 | 86 | 64 | 0 | 0 | 0 | 0 | 110 | 98 | 0 | ok | ok |
| statemate | m33 | 2728 | 64 | 82.2% | 22 | 0 | 0 | 10 | 58 | 6 | 0 | 86 | 8 | 106 | 190 | 0 | ok | ok |
| statemate | rv32 | 3256 | 0 | 86.1% | 10 | 0 | 0 | 16 | 38 | 0 | 0 | 42 | 0 | 108 | 238 | 0 | ok | ok |
| tarfind | m33 | 272 | 4 | 75.0% | 6 | 8 | 8 | 8 | 8 | 0 | 0 | 0 | 0 | 30 | 0 | 0 | ok | ok |
| tarfind | rv32 | 310 | 0 | 72.3% | 2 | 10 | 10 | 10 | 16 | 0 | 0 | 0 | 0 | 26 | 12 | 0 | ok | ok |
| ud | m33 | 556 | 28 | 77.0% | 14 | 10 | 16 | 22 | 4 | 18 | 0 | 0 | 0 | 28 | 16 | 0 | ok | ok |
| ud | rv32 | 636 | 0 | 78.6% | 10 | 0 | 0 | 60 | 0 | 0 | 0 | 0 | 0 | 38 | 28 | 0 | ok | ok |
| wikisort | m33 | 3874 | 42 | 66.9% | 62 | 288 | 456 | 162 | 36 | 6 | 0 | 94 | 6 | 86 | 88 | 0 | ok | ok |
| wikisort | rv32 | 3886 | 0 | 72.3% | 44 | 210 | 252 | 194 | 52 | 0 | 8 | 138 | 0 | 90 | 88 | 0 | ok | ok |
| xgboost | m33 | 298 | 32 | 73.2% | 10 | 10 | 10 | 6 | 0 | 8 | 0 | 0 | 4 | 28 | 4 | 0 | ok | ok |
| xgboost | rv32 | 372 | 0 | 67.2% | 4 | 0 | 0 | 48 | 0 | 0 | 0 | 0 | 0 | 66 | 4 | 0 | ok | ok |

## Matching across targets

Own IR per target: the machine bytes of IR instructions with code, by the confidence of their cross-target group (`docs/matching.md`). Same IR: RV32's IR lowered for both targets; of the IR instructions with code on a target, the share that also has code on the other.

| benchmark | target | structural | location | block | target-only | same-IR overlap |
|---|---|---|---|---|---|---|
| aha-mont64 | m33 | 84.4% | 0% | 15.6% | 0% | 98.9% |
| aha-mont64 | rv32 | 88.1% | 0% | 11.9% | 0% | 82.0% |
| crc32 | m33 | 100% | 0% | 0% | 0% | 95.7% |
| crc32 | rv32 | 100% | 0% | 0% | 0% | 91.7% |
| depthconv | m33 | 93.7% | 0% | 6.3% | 0.0% | 92.3% |
| depthconv | rv32 | 69.4% | 0% | 6.9% | 23.6% | 87.3% |
| edn | m33 | 84.5% | 0% | 15.5% | 0% | 97.3% |
| edn | rv32 | 84.2% | 0% | 15.8% | 0% | 80.7% |
| huffbench | m33 | 93.3% | 0% | 6% | 0.7% | 94.3% |
| huffbench | rv32 | 94.5% | 0% | 5.5% | 0.0% | 82.6% |
| matmult-int | m33 | 92.1% | 0% | 7.9% | 0% | 95.4% |
| matmult-int | rv32 | 94.3% | 0% | 5.7% | 0% | 96.9% |
| md5sum | m33 | 96% | 0% | 4% | 0% | 96.7% |
| md5sum | rv32 | 95.2% | 0% | 4.8% | 0% | 90.6% |
| nettle-aes | m33 | 92.7% | 0% | 7.3% | 0.0% | 89.9% |
| nettle-aes | rv32 | 84.6% | 0% | 5.3% | 10.2% | 65.6% |
| nettle-sha256 | m33 | 98.3% | 0% | 1.7% | 0% | 99.1% |
| nettle-sha256 | rv32 | 98.6% | 0% | 1.4% | 0% | 80.0% |
| nsichneu | m33 | 100% | 0% | 0% | 0% | 78.6% |
| nsichneu | rv32 | 100% | 0% | 0% | 0% | 97.5% |
| picojpeg | m33 | 91% | 1.2% | 7.7% | 0.0% | 91.3% |
| picojpeg | rv32 | 91.1% | 1.6% | 7.3% | 0.0% | 83.4% |
| qrduino | m33 | 87.9% | 0% | 11.2% | 0.8% | 91.1% |
| qrduino | rv32 | 87.1% | 0% | 12.2% | 0.8% | 89.4% |
| sglib-combined | m33 | 92.3% | 1.3% | 6.3% | 0.1% | 95.7% |
| sglib-combined | rv32 | 92% | 0.9% | 6.9% | 0.2% | 83.9% |
| slre | m33 | 77.7% | 1.2% | 20.6% | 0.4% | 93.0% |
| slre | rv32 | 79.3% | 0.4% | 19.9% | 0.5% | 90.2% |
| statemate | m33 | 76.4% | 0.9% | 18.2% | 4.5% | 96.5% |
| statemate | rv32 | 82.8% | 1.1% | 15.1% | 1.0% | 83.9% |
| tarfind | m33 | 96.1% | 0% | 2% | 2.0% | 91.7% |
| tarfind | rv32 | 98.2% | 0% | 0.9% | 0.9% | 100.0% |
| ud | m33 | 83.6% | 0% | 16.4% | 0.0% | 90.2% |
| ud | rv32 | 85.6% | 0% | 13.2% | 1.2% | 87.6% |
| wikisort | m33 | 84.8% | 1.8% | 12% | 1.4% | 90.9% |
| wikisort | rv32 | 84.8% | 2% | 12.5% | 0.8% | 87.5% |
| xgboost | m33 | 85.3% | 0% | 14.7% | 0% | 96.7% |
| xgboost | rv32 | 85.6% | 0% | 14.4% | 0% | 85.5% |

## Compared with the feasibility experiment

An experiment before isadiff (debugify IDs on one linked module per benchmark, the same targets and flags) reported:

- **80–98% of code bytes with an exact IR ID.** That was too high: its analysis read `llvm-objdump -l`, which prints no line-0 rows, and carried the last printed line forward, so code without an origin was credited to its predecessor. With the same carry-forward rule, isadiff's attribution reproduces those numbers (10 of 12 exactly, the rest within 1.4 points; `tests/attribute`). The exact share is the `exact` column above. On Cortex-M33 it is a little lower still, because about half of Arm's spill code carries a neighbour's location and isadiff counts it as spill code (`docs/findings.md`).
- **95–99% of IR IDs with code on Arm also have code on RISC-V (same IR).** isadiff measures 91–99% (`same-IR overlap`, m33 rows). The two lower benchmarks, picojpeg and qrduino, have the most machine-outlined code; the outliner drops IR locations, differently on each target.
- **Arm code from RISC-V's IR is within a few bytes of Arm code from its own IR** (picojpeg 5930 vs 5922 B in the experiment). isadiff: picojpeg 5934 vs 5926 B, qrduino 4986 vs 4978 B, statemate 2724 vs 2728 B, the others equal (`tests/same_ir`): back end and ISA dominate the size difference, not the middle end.
- **In nettle-sha256, Arm folds 128 rotates (`fshl`) and 32 right shifts into the shifted operand of another instruction**, which RISC-V executes separately (`rori`, `srli`). isadiff (own IR per target): on Cortex-M33, 128 `fshl` and 35 `lshr` are `folded`; on RV32 all 208 `fshl` have code. A typical group: Arm `eor.w r2, r2, r5, ror #13` (4 B) against RISC-V `rori` + `xor` (6 B).
