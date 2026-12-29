# isadiff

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
ctest --test-dir build               # smoke tests
```

## Pass plugin

The plugin runs at the end of the optimization pipeline. Use it from clang or opt (both from the same LLVM 23):

```sh
clang --target=riscv32-unknown-elf -Oz -g -c -fpass-plugin=build/lib/libisadiff.dylib t.c -o t.o
opt -load-pass-plugin=build/lib/libisadiff.dylib -passes=isadiff-stamp t.ll -S -o -
```
