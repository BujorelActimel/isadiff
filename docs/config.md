# Project config

`isadiff build <config.json> [--out <dir>]` compiles every source for every target with the pass plugin. Example (`tests/driver/isadiff.json`):

```json
{
  "sources": ["src/a.c", "b.c"],
  "common_flags": ["-Oz", "-ffunction-sections", "-fdata-sections", "-ffreestanding"],
  "include": ["-Iinclude"],
  "targets": [
    {"name": "m33", "flags": ["--target=thumbv8m.main-none-eabi", "-mcpu=cortex-m33", "-mfloat-abi=soft"]},
    {"name": "rv32", "flags": ["--target=riscv32-unknown-elf", "-march=rv32imac_zba_zbb_zbs_zcb_zcmp", "-mabi=ilp32"]}
  ],
  "llvm_prefix": "/opt/homebrew/opt/llvm",
  "out_dir": "build/isadiff"
}
```

| Field | Required | Meaning |
|---|---|---|
| `sources` | yes | C files, relative to the config file |
| `targets` | yes | `name` (unique, used for directories and in the results) and `flags` (target triple, CPU, ABI, ...) |
| `common_flags` | no | flags for every target (optimization level, sections, defines) |
| `include` | no | include flags; `-I<dir>` with a relative directory is relative to the config file |
| `llvm_prefix` | no | where `bin/clang` is (default `/opt/homebrew/opt/llvm`); must be the LLVM the plugin was built against |
| `out_dir` | no | output directory, relative to the config file (default `build/isadiff`); `--out` overrides it |

For each target and source, the driver runs:

```
clang <target flags> <common_flags> <include> -g -fno-discard-value-names
      -fpass-plugin=<lib>/libisadiff.dylib -mllvm -use-unknown-locations=Enable -c <source> -o <out>/<target>/<name>.o
```

with `ISADIFF_SIDETABLE=<out>/<target>/<name>.ids.json`. `<name>` is the source path without `.c`, with `/` replaced by `_` (`src/a.c` → `src_a`). The compiler output goes to `<name>.log`. The first line of `clang --version` is kept in `<out>/clang-version.txt`.

- `-g` keeps real source locations through the optimizer (see `docs/sidetable.md`).
- `-fno-discard-value-names` keeps IR names (`%sum` rather than `%5`) for the IR pane. It does not change the generated code; this was checked on six Embench benchmarks for Cortex-M33 and RV32, and the identity check verifies it on every build.
- `-use-unknown-locations=Enable` makes code without an IR origin explicit (line 0) instead of inheriting the previous row.

Compilations run in parallel, one per core. If any fail, the build fails and prints each failed command with the compiler's messages.
