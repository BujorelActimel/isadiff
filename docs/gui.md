# Reading the GUI

`isadiff-gui` shows one function at a time, compiled for several targets, and matches its source, LLVM IR and machine code line by line. This guide walks through the corpus (`tests/corpus`), built for a Cortex-M33 (`m33`) and a 32-bit RISC-V core (`rv32`).

```sh
cmake --build build --target gui
build/bin/isadiff show tests/corpus/isadiff.json --out build/corpus --function shift_fold
```

Press `h` at any time for the legend and the keys.

## The panes

From left to right:

- **source**: the lines the function comes from. Code inlined from elsewhere brings its own file section, marked "(inlined from here)".
- **IR**: the optimized LLVM IR, one pane per target. When every target has the same IR for the function (common for plain C on two 32-bit targets), there is one shared pane, "IR (the same on every target)".
- **machine code**, per target: address, size in bytes, instruction. The title gives the function's size on that target.

Close a pane with the `x` in its header; it waits as a chip at the right of the status bar, and a click on the chip brings it back. Drag a border between panes to resize them. `[` and `]` go to the previous and next function; `f` opens the function list, which you can search by typing.

## Colours

Each colour is one *piece* of the program: a source line, the IR instructions made from it, and the machine instructions made from those, on every target. A piece has the same colour in every pane, with a strip at the left of each of its lines. Hover a line and its piece lights up in every pane; the status bar at the bottom says what the line is, for example

```
m33: 1 instruction, 4 B   |   rv32: 2 instructions, 4 B   (matched by source location and IR shape)
```

Click a line to select it and open the details on the right (`i` toggles them). `n` and `p` move to the next and previous piece, and the other panes follow as you scroll.

Lines without a colour are not part of any piece. In the machine code, those are instructions without an IR origin, greyed out and tagged on the right with the reason; in the IR, instructions without machine code are tagged too. When a pane is too narrow for the tag, it shrinks to a coloured mark: hover the line and the status bar says what it is.

## Example 1: a shift folded into an Arm operand (`shift_fold`)

![shift_fold: the IR shift is folded into the m33 eor.w; rv32 needs srli and xor](images/shift_fold.png)

```c
unsigned shift_fold(unsigned a, unsigned b) { return a ^ (b >> 3); }
```

The IR is the same on both targets, so there is one IR pane:

```
%shr = lshr i32 %b, 3        folded on m33
%xor = xor i32 %shr, %a
ret i32 %xor
```

The m33 does both operations in one instruction, `eor.w r0, r0, r1, lsr #3`: Arm's second operand can be shifted for free. So `%shr` has no code of its own on the m33; it is *folded* into the `eor.w`. RISC-V has no shifted operands and needs `srli` and `xor`. All of it is one piece (one colour): 4 bytes on the m33 and 4 bytes on rv32 (two 2-byte compressed instructions). Click `%shr` and the details say, per target, what happened to it, with a button that goes to the instruction it was folded into.

## Example 2: code without an IR origin (`spill`)

![spill: frame and copy instructions without an IR origin, tagged](images/spill.png)

`spill` keeps many values alive across two calls. Its first lines on both targets have no IR origin:

```
m33   push {r3, r4, r5, r6, r7, lr}     frame
      mov r7, r0                        copy
rv32  cm.push {ra, s0-s5}, -32          frame
      mv s2, a2                         copy
```

- **frame**: the prologue and epilogue save and restore the registers the function uses.
- **copy**: values move from the argument registers into registers that survive the calls.

Neither comes from an IR instruction, so neither has a colour; the tag says why. `u` jumps to the next such instruction. Other reasons are *spill* and *reload* (a value stored on the stack for lack of registers, and loaded back), *constant* (a constant built once and used by several instructions), *layout* (a branch added when blocks were placed), *outlined* (code moved into a shared `OUTLINED_FUNCTION`), and *data* (a constant pool or jump table inside the function). The help window (`h`) lists them all.

Note also the calls: on the m33 one `bl use` per call; on rv32 a `mv a0, ...` to pass the argument and an `auipc` + `jalr` pair, all three in the call's colour, because all three implement the IR `call`.

## Example 3: a loop (`loop_iv`)

![loop_iv: jump arrows in the machine code, the selected rv32 bnez and its target](images/loop_iv.png)

```c
int loop_iv(const int *p, int n) { int s = 0; for (int i = 0; i < n; i++) s += p[i]; return s; }
```

The arrows left of the machine code addresses are the jumps: the m33 loops back with `b 0x8`, rv32 enters with `beqz a1, 0x14` and loops with `bnez a1, 0xa`. Hover a branch and its arrow turns bright and its target line is outlined; a thin rule above a line means some branch lands there.

The IR differs between the targets here (RISC-V computes the trip count with `smax`), so each target has its own IR pane. Instructions that match across targets still share a colour; an IR instruction with code on only one target is tagged *no match*.

## The summary

![The summary: where the bytes go per target, and every function's size on each](images/summary.png)

`s` opens the summary: per target, a bar of where the bytes go (with an IR origin, or why not), and per function its size on each target, the difference and the share of bytes with an IR origin. Filter to functions with a difference, or with IR that only one target has, sort by any column, and click a row to go there.

## The other files

The GUI reads `result.isadiff`. Next to it, `result.isadiff.jsonl` holds the same result as one JSON record per line, for `jq`, `grep` or an LLM (see [format.md](format.md)); `isadiff report` prints a text summary.
