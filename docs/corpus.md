# Known-answer corpus

`tests/corpus/` has one tiny C file per pattern (`add.c`, `shift_fold.c`, `rotate.c`, `switch_table.c`, `spill.c`, `inline.c`, `constant.c`, `struct_copy.c`, `i64_arith.c`, `loop_iv.c`, `select_branch.c`, `tail_call.c`), the targets in `tests/corpus/isadiff.json`, and the expected mapping per pattern in `<pattern>.expect.json`.

```sh
build/bin/isadiff test tests/corpus
```

builds every pattern for every target, collects the result, and prints a pattern × target table (`ok`, `FAIL`, `+Np` for pending checks), the reason for every failure, and a count. The exit code is 1 if any check fails or the accounting doesn't add up. `ctest` runs it (`corpus`).

## Expectations

Checks are written against **source line and IR opcode**, not IR IDs, because IDs differ between targets and compiler versions.

```json
{"function": "shift_fold", "checks": [
  {"src_line": 2, "ir_opcode": "lshr", "target": "m33", "expect": "folded", "pending": "#20"},
  {"src_line": 2, "ir_opcode": "lshr", "target": "rv32", "expect": "code", "expect_mnemonics": ["srli"]}
]}
```

| Field | Meaning |
|---|---|
| `function` | the function (top level default, or per check) |
| `target` | a target name, or `*` (default) for every target |
| `src_line`, `ir_opcode`, `inlined` | select the IR instructions: from that source line, with that opcode (`call` for calls, including `tail call`), inlined (`true`) or not |
| `count` | exactly this many IR instructions are selected |
| `expect` | each selected instruction's state: `code`, `folded`, `eliminated`, `target-only` |
| `expect_mnemonics` | the machine instructions of the selected IR instructions, in address order, by mnemonic |
| `expect_mnemonics_include` | these mnemonics are among them |
| `no_origin_reasons_subset` | every code instruction without an IR origin has one of these reasons |
| `data_bytes` | the function's data bytes (literal pools, inline tables) |
| `pending` | the ticket that makes the check pass (e.g. `"#19"`): reported but not counted as a failure; when it starts passing, the runner says to remove `pending` |
