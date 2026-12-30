# isadiff

[![CI](https://github.com/BujorelActimel/isadiff/actions/workflows/ci.yml/badge.svg)](https://github.com/BujorelActimel/isadiff/actions/workflows/ci.yml)

Compile one program to several targets and see the results side by side, matched instruction by instruction.

isadiff cand show the source, LLVM IR and the machine code of each target (for example Thumb/Cortex-M33, RISC-V rv32, AArch64, x86-64) in parallel panes. Instructions that come from the same IR are grouped, drawn in the same colour in every pane, and scroll together. Every instruction and group shows its size in bytes, so you can see where one target generates 
which instructions and why.

Works with any language that has an LLVM front end (C and C++ via clang, Rust via rustc, others via bitcode).

## Build

Tested with:

| Tool | Version |
|---|---|
| LLVM (clang, opt, libLLVM) | 23.1.7 (Homebrew `llvm`) |
| CMake, Ninja | any recent |
| C++ compiler | C++17 (Apple clang or clang) |
| [Odin](https://odin-lang.org) (GUI only) | `dev-2026-10:84bc3fc21` |

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # add -DLLVM_DIR=$(llvm-config --cmakedir) if LLVM is elsewhere
cmake --build build                  # build/bin/isadiff, build/lib/libisadiff.dylib
cmake --build build --target gui     # build/bin/isadiff-gui
ctest --test-dir build               # tests
```

Some tests also run on [Embench IoT](https://github.com/embench/embench-iot) when you configure with `-DISADIFF_EMBENCH_DIR=<checkout> -DISADIFF_EMBENCH_FLAGS="<include flags for board support and libc headers>"`.

## Use

Describe the sources and targets in a config file (see `docs/config.md`), then:

```sh
build/bin/isadiff build isadiff.json                     # compile, attribute, write the results
build/bin/isadiff show isadiff.json --function f         # the same, then open the GUI on f
build/bin/isadiff report build/isadiff/result.isadiff    # bytes per target and function
build/bin/isadiff report build/isadiff/result.isadiff --function f   # f on every target, instruction by instruction
build/bin/isadiff gap a/result.isadiff b/result.isadiff ...  # the byte gap between two targets, split into parts and patterns
build/bin/isadiff check --identity isadiff.json          # the plugin must not change code
build/bin/isadiff check --accounting isadiff.json        # every byte attributed exactly once
build/bin/isadiff-gui build/isadiff/result.isadiff          # the GUI (cmake --build build --target gui)
```

`build` writes two files: `result.isadiff` for the GUI and `result.isadiff.jsonl`, one JSON record per line for `jq`, `grep` or an LLM (see `docs/format.md`).

## GUI

![isadiff showing shift_fold: the IR shift folded into the Arm eor.w on m33, srli and xor on rv32](docs/images/shift_fold.png)

The GUI shows one function at a time: its source, its LLVM IR (one pane per target, or one shared pane when the IR is the same) and its machine code per target. Each colour is one piece of the program, in every pane and on every target; hover a line to light up its piece everywhere and read in the status bar what it is. Grey lines with a tag on the right have no IR origin, and the tag says why (frame, spill, copy, ...); arrows left of the machine code are jumps.

Press `h` in the GUI for the legend and all keys; [docs/gui.md](docs/gui.md) walks through three examples. The main keys: `[`/`]` previous/next function, `f` function list, `s` summary, `i` details, `n`/`p` next/previous piece, `u` next code without an IR origin, Cmd/Ctrl+C copy the selected piece, Cmd/Ctrl + `=`/`-`/`0` text size. Close a pane with the `x` in its header and bring it back from its chip in the status bar; drag pane borders to resize.

## Pass plugin

The plugin runs at the end of the optimization pipeline. Use it from clang or opt (both from the same LLVM 23):

```sh
clang --target=riscv32-unknown-elf -Oz -g -c -fpass-plugin=build/lib/libisadiff.dylib t.c -o t.o
opt -load-pass-plugin=build/lib/libisadiff.dylib -passes=isadiff-stamp t.ll -S -o -
```
