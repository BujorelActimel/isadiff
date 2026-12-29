# Side table

The pass plugin (`pass/plugin.cpp`) runs after optimization. It numbers every IR instruction (1, 2, ... in module order; 0 means "no origin") and makes the number the instruction's debug line. Code generation carries it to the machine instructions, so the DWARF line table maps every machine address to an IR instruction.

Before replacing the debug locations, the plugin writes a **side table**: what the IDs replace. It is written when `$ISADIFF_SIDETABLE` names a file (clang or opt), or with opt's `-isadiff-sidetable=<path>`.

```sh
ISADIFF_SIDETABLE=t.ids.json clang --target=riscv32-unknown-elf -Oz -g \
  -mllvm -use-unknown-locations=Enable -fpass-plugin=build/lib/libisadiff.dylib -c t.c -o t.o
```

- `-g` (or `-gline-tables-only`) keeps the real source locations through the optimizer, so the side table has them.
- `-mllvm -use-unknown-locations=Enable` makes code without a location (prologue, spills, ...) explicit as line 0 in the line table. Without it, such code silently inherits the previous row's ID.
- The stamped debug info is line tables only, in a file named `isadiff-ids`. Each function's subprogram is at line 0 with scope line 0, so the prologue gets line 0, not the first instruction's ID.
- The plugin does not change code: `tests/pass/stamp.sh` checks that `.text` is byte-identical with and without it.

## Format (version 1)

One JSON object:

```json
{
  "version": 1,
  "module": "t.c", "source_filename": "t.c",
  "triple": "riscv32-unknown-unknown-elf", "datalayout": "e-m:e-p:32:32-...",
  "functions": [
    {"name": "add", "demangled": "add", "local": false, "section": "",
     "cpu": "generic-rv32", "features": "+a,+c,+m,...",
     "header": "define dso_local i32 @add(i32 noundef %0, i32 noundef %1) local_unnamed_addr #0 {",
     "blocks": ["2"]}
  ],
  "insts": [
    {"id": 1, "function": 0, "block": 0, "opcode": "add", "text": "%3 = add nsw i32 %1, %0", "operands": [], "loc": 0},
    {"id": 2, "function": 0, "block": 0, "opcode": "ret", "text": "ret i32 %3", "operands": [1], "loc": 1}
  ],
  "locs": [{"file": 0, "line": 2, "col": 34, "function": "add", "inlined_at": -1}],
  "files": [{"dir": "/home/me/src", "name": "t.c"}]
}
```

| Field | Meaning |
|---|---|
| `functions[]` | defined functions in module order. `local`: internal linkage. `cpu`, `features`: the function's `target-cpu` / `target-features` attributes (used to configure the disassembler). `header`: the `define` line. `blocks`: block labels in layout order (the number LLVM prints for unnamed blocks). |
| `insts[]` | every instruction of every defined function, in order; `id` = position + 1. `function`, `block`: indices into `functions` and that function's `blocks`. `text`: the printed instruction without metadata attachments. `operands`: IDs of the operands that are instructions (used to tell folded from eliminated instructions). `loc`: index into `locs`, or -1 if the instruction had no source location (or line 0). |
| `locs[]` | distinct source locations. `function`: the source function the location is in (differs from the IR function for inlined code). `inlined_at`: the call site's index (always smaller), or -1. |
| `files[]` | source files referenced by `locs`. |

IDs are local to one module: key everything by (target, object, ID).
