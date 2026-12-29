# isadiff

Compile one program to several targets and see the results side by side, matched instruction by instruction.

isadiff cand show the source, LLVM IR and the machine code of each target (for example Thumb/Cortex-M33, RISC-V rv32, AArch64, x86-64) in parallel panes. Instructions that come from the same IR are grouped, drawn in the same colour in every pane, and scroll together. Every instruction and group shows its size in bytes, so you can see where one target generates 
which instructions and why.

Works with any language that has an LLVM front end (C and C++ via clang, Rust via rustc, others via bitcode).

## Build

Needs LLVM 23 (e.g. Homebrew `llvm`), CMake, Ninja and a C++17 compiler; [Odin](https://odin-lang.org) for the GUI.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # add -DLLVM_DIR=$(llvm-config --cmakedir) if LLVM is elsewhere
cmake --build build                  # build/bin/isadiff, build/lib/libisadiff.dylib
cmake --build build --target gui     # build/bin/isadiff-gui
```
