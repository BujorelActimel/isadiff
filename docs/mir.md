# MIR next to every object

Machine IR (MIR) knows things the object file doesn't: which instructions are prologue/epilogue (`frame-setup`, `frame-destroy`), which loads and stores touch spill slots, which moves are register copies, and which IR block each machine block came from. isadiff uses it to explain code that has no IR origin (#18, #19).

## How it is produced

`isadiff build` compiles every unit twice with the same command: once to the object (`-c`), and once with `-S -mllvm -stop-after=<pass>`, which writes the MIR as it is just before the asm printer (`<name>.mir` next to `<name>.o`). Code generation is deterministic, so the two compilations produce the same machine code; the plugin stamps the same IDs, so MIR `debug-location`s carry the same IR IDs as the object's line table.

`<pass>` is the last pass before the asm printer that changes code. The driver finds it per target by listing the pipeline (`llc -mtriple=<triple> -O2 -debug-pass=Arguments` on an empty module) and skipping analyses; it is written to `<out>/<target>/mir-pass.txt`.

| Target | Stop after | Note |
|---|---|---|
| riscv32 / riscv64 | `unpack-mi-bundles` | after pseudo expansion (`riscv-expand-pseudo`) and Zcmp push/pop |
| thumbv8m.main, armv7 | `arm-low-overhead-loops` | after `arm-cp-islands`, so literal pools exist as `CONSTPOOL_ENTRY` |
| aarch64 | `unpack-mi-bundles` | |
| x86_64 | `unpack-mi-bundles` | |

Other approaches were not needed: `llc` on stamped bitcode would have to reproduce every clang codegen option, and `-print-after` dumps are not serialized MIR.

## Does the MIR describe the object?

`tests/mir/roundtrip.sh` regenerates every object from its MIR (`llc -start-after=<pass> -filetype=obj`) and compares it with the real one. Result with LLVM 23.1.7: every MIR file that `llc` can parse gives an identical object (corpus: 23 of 24; Embench crc32, md5sum, nettle-sha256, picojpeg, qrduino, statemate: all parsable files, both targets). `ctest` checks the corpus (`mir`).

LLVM cannot parse all the MIR it writes, though:

- Arm: Embench objects with literal pools fail with `expected a constant value` in the constant pool section;
- Arm: `t2ADCrr` is printed without its `implicit-def $cpsr`, which the parser requires (`tests/corpus/i64_arith.c`);
- RISC-V: `llc` crashes on one Embench file (qrduino `qrframe.c`).

So isadiff does not use LLVM's `MIRParser`: it reads the few things it needs from the MIR text itself (#17), which also doesn't need the target's codegen to be set up.

## Linking MIR to the final instructions

`link_mir` (tool/mir.cpp) walks each function's MIR instructions that emit bytes, in layout order, along the final instructions in address order:

- most MIR instructions become one final instruction;
- pseudos the asm printer expands become several, from a small table: `PseudoCALL`, `PseudoTAIL`, `PseudoCALLReg` (RISC-V: `auipc` + `jalr`/`jr`); each entry is covered by a corpus case;
- `CONSTPOOL_ENTRY` and `JUMPTABLE_*` become as many data bytes as their size operand says;
- a `nop` that MIR doesn't have is alignment padding added by the assembler.

A link counts only if MIR and the line table give the same IR ID. One rule is needed for that: LLVM's DWARF writer ignores the locations of `frame-setup` instructions, so such an instruction is compared as ID 0 (seen with RISC-V `cm.push`). `isadiff check --mir <config>` reports the share of linked instructions and lists the others. With LLVM 23.1.7 it is 100% on the corpus and on six Embench benchmarks, Cortex-M33 and RV32.
