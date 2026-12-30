# isadiff output formats

`isadiff build` writes one analysis result as two files:

| File | For | Shape |
|---|---|---|
| `result.isadiff` (render file) | the GUI | binary, normalized: arrays of fixed-size records, references by index, one string blob |
| `result.isadiff.jsonl` (inspect file) | people, `grep`/`jq`, LLMs, scripts | JSON Lines, denormalized: one self-contained record per line |

Both carry the same facts. They describe **what to draw** (panes' lines, match groups, reasons, inspector details, byte counts), not how it was computed: side tables, relocations, MIR and line-table rows stay inside the analysis.

Version: **0.3** (0.2 added the reasons `outlined`, `padding`, `constant`, `dropped`; 0.3 the functions' `demangled` names). The C++ definitions are in `tool/result.h`, the Odin ones in `gui/format/format.odin`. Example files: `tests/format/tiny.isadiff` and `tests/format/tiny.isadiff.jsonl`.

## Concepts

- **Targets**: the compilations being compared (`m33`, `rv32`, ...).
- **Functions**: one entry per function name. A function on a target is a **func target**: its IR lines and machine lines are contiguous ranges, in display order.
- **IR lines**: the IR pane of a target. `kind` is `function` (the `define` line), `block` (a label), `inst`, or `end` (`}`).
- **Machine lines**: the machine pane of a target. `kind` is `function` (a label), `code` or `data` (literal pools, jump tables).
- **Groups**: instructions that match across targets. Every IR and machine line points to at most one group. A group's `kind` counts machine instructions per target (`1:1`, `1:n`, `n:1`, `n:m`); `confidence` says how the IR was matched across targets (`exact`: same IR, `structural`: aligned by IR structure within a source location, `location`: same source location only, `block`: same basic block only).
- **Locations**: source positions (`file:line:col`) with an optional `inlined_at` chain to the call site. IR lines point to them; source lines are coloured through them.
- **Unmatched code**: a code line without a group has a `reason`; an IR instruction has a `state`.

### Enums

| Enum | Values |
|---|---|
| mode | `per-target-ir` (each target compiled from source), `same-ir` (one optimized IR fed to every back end; shown with a warning) |
| IR state | `code` (has machine code on this target), `folded` (no code of its own; it is part of the instructions listed in `folded_into`, e.g. a shift folded into Arm's shifted operand), `eliminated` (no code and no user with code), `target-only` (no counterpart on other targets), `none` (not an instruction) |
| reason | `none` (the line has a group), `frame`, `spill`, `reload`, `copy`, `layout`, `const-pool`, `jump-table`, `target-only`, `unknown`, `outlined`, `padding`, `constant`, `dropped` (in this order, as numbers 0–13; see `docs/attribution.md` for when each applies) |
| class | `other`, `load`, `store`, `branch`, `call`, `ret`, `alu`, `mul`, `div`, `move`, `compare` |
| group kind | `1:1`, `1:n`, `n:1`, `n:m` |
| confidence | `exact`, `structural`, `location`, `block` |

### Byte counts

For each func target and each target: `total` (all bytes), `attributed` (code bytes in a group), `data`, and code bytes without a group per reason. `attributed + data + sum(by reason) = total`, and coverage is `attributed / (total - data)`. Group byte counts are per target. The analysis computes them all, so the GUI and `isadiff report` always agree.

## Render file (binary)

Little-endian. Layout:

```
char magic[8] = "ISADIFF\0"
u16  major, minor
u32  section_count
section_count x { u32 tag; u32 record_size; u64 offset; u64 count; }
sections, each starting at an 8-byte aligned offset
```

Each section is an array of `count` records of `record_size` bytes. References are record indices; `0xFFFFFFFF` means none. A string is `{u32 off, u32 len}` into the `STRS` blob (also used for raw instruction bytes).

**Compatibility.** A reader rejects another major version. Minor versions only append: new fields at the end of a record (a reader uses the prefix it knows, so `record_size` may be larger than its struct) and new sections (unknown tags are ignored). A reader validates every reference, range and enum value after loading, so a damaged file gives an error, not a crash.

| Tag | Record | Fields (in order) |
|---|---|---|
| `META` | Meta (1 record) | tool, created: str; mode: u32; pad: u32 |
| `TGTS` | Target | name, triple, cpu, features, flags, compiler: str; bytes: Bytes |
| `FILE` | File | path: str; first_line, line_count: u32 (range in `SRCL`) |
| `SRCL` | str | one source line |
| `LOCS` | Loc | file, line, col, inlined_at: u32 (`inlined_at` refers to an earlier Loc) |
| `FUNC` | Function | name, demangled: str (the linkage name, and the readable name for C++/Rust or empty) |
| `FTGT` | FuncTarget | function, target, ir_first, ir_count, mc_first, mc_count: u32; bytes: Bytes |
| `IRLN` | IrLine | target, function, kind, state: u32; text: str; loc, group, folded_first, folded_count, info_first, info_count: u32 |
| `FOLD` | u32 | IR line indices referenced by `folded_first/count` |
| `MCLN` | McLine | addr: u64; target, function, kind, class, reason, size: u32; bytes, text: str; ir, group, info_first, info_count: u32 |
| `GRPS` | Group | kind, confidence, colour_key, loc: u32 |
| `GBYT` | u32 | bytes per group and target: `group * target_count + target` |
| `INFO` | Info | label, value: str (free-form details for the inspector, e.g. `MIR: ADDI`) |
| `STRS` | u8 | the string blob |

`Bytes` is `total, attributed, data: u32; by_reason: u32[14]` (indexed by reason).

`addr` is the offset within the function's section for object files, or the address for linked images. `colour_key` is stable across runs so colours don't shuffle; the renderer maps it to a palette.

## Inspect file (JSON Lines)

One JSON object per line; `"rec"` is the first field. Records use names and text instead of indices, so each line can be read on its own. Order: `meta`, `target`s, then for each function: `function`, its `ir` and `insn` records per target, and the `group`s first seen in it; `summary` last.

| rec | Fields |
|---|---|
| `meta` | format (`isadiff-inspect`), version, tool, created, mode |
| `target` | name, triple, cpu, features, flags, compiler |
| `function` | name, demangled (if different), targets: {target: byte counts} |
| `ir` | target, function, kind, text; for instructions also state, group, src, src_text, inlined_at, folded_into, info |
| `insn` | target, function, kind, addr, size, bytes (hex), asm, class, group and group_kind or reason, ir (IR text), src, src_text, inlined_at, info |
| `group` | id, kind, confidence, src, src_text, bytes: {target: n}, ir: {target: [text]}, asm: {target: [text]} |
| `summary` | targets: {target: byte counts} |

Byte counts are `{total, attributed, data, coverage (percent, one decimal), no_origin: {reason: bytes}}`. `src` is `file:line:col`, `src_text` the source line, `inlined_at` the call sites from innermost outwards (omitted when not inlined). Group ids (`g<N>`) are the same in both files. Fields that don't apply are omitted; a missing link is `null`.

Example (from `tests/format/tiny.isadiff.jsonl`):

```json
{"rec":"insn","target":"m33","function":"k","kind":"code","addr":"0x2","size":4,"bytes":"80ead100","asm":"eor.w r0, r0, r1, lsr #3","class":"alu","group":"g2","group_kind":"1:n","ir":"%xor = xor i32 %shr, %a","src":"add.c:2:34","src_text":"int k(int a, int b) { return (a ^ (b >> 3)) + 0x12345678; }"}
{"rec":"group","id":"g2","kind":"1:n","confidence":"structural","src":"add.c:2:34","src_text":"int k(int a, int b) { return (a ^ (b >> 3)) + 0x12345678; }","bytes":{"m33":4,"rv32":4},"ir":{"m33":["%shr = lshr i32 %b, 3","%xor = xor i32 %shr, %a"],"rv32":["%shr = lshr i32 %b, 3","%xor = xor i32 %shr, %a"]},"asm":{"m33":["eor.w r0, r0, r1, lsr #3"],"rv32":["c.srli a1, 3","c.xor a0, a1"]}}
```

Useful queries:

```sh
jq -c 'select(.rec=="insn" and .reason=="spill")' result.isadiff.jsonl        # all spill code
jq -c 'select(.rec=="group" and .bytes.rv32 > .bytes.m33)' result.isadiff.jsonl # groups bigger on rv32
grep '"src":"sha256.c:112:' result.isadiff.jsonl                               # everything from one source position
```
