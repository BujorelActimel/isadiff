# Matching across targets

isadiff matches at two levels:

1. **Within a target** (exact): every machine instruction carries the ID of its IR instruction (#12); instructions without one get a reason (`docs/attribution.md`).
2. **Across targets**: when each target compiles the source itself, its IR differs (data layout, ABI lowering, target-dependent optimization), so IR ID N on one target says nothing about ID N on another. Level 2 pairs IR instructions across targets (`tool/match.cpp`). In same-IR mode (`"mode": "same-ir"`) every back end gets the same IR, so equal IDs are the same instruction and all pairs are `exact`.

Groups (what the GUI colours) are then built from both levels (`make_groups` in `tool/collect.cpp`).

## Level 2: pairing IR instructions

For each source, every target is matched against the first target in the config (the reference); more targets connect through it.

1. **Functions** pair by name. A function on one target only (inlined everywhere on the other, outlined) has no partner; its instructions can still match through inlined copies elsewhere only if they share source locations within a paired function. Machine-outlined functions never pair: the outliner numbers `OUTLINED_FUNCTION_N` per target and module, so the same name is unrelated code; each is named with its target (and module), e.g. `OUTLINED_FUNCTION_0 (m33, outline)`.
2. **Location groups.** Inside a function pair, instructions are grouped by their original source location: file, line, column, and the whole inlined-at chain. Instructions without a source location are grouped by the name of their block (IR names are kept with `-fno-discard-value-names`, and block names such as `for.body` usually agree across targets).
3. **Alignment.** Within a group, the two sequences (in IR order) are aligned with a weighted, order-preserving alignment (Needleman–Wunsch with free gaps). Only instructions with the same opcode can align; the score adds 3 for the opcode, 2 for the same `icmp`/`fcmp` predicate or callee, 2 for the same value name (1 if equal after dropping a numeric suffix: `%add5` vs `%add7`), and 1 for the same type.
   - aligned pairs inside a location group: confidence **structural**;
   - aligned pairs inside a block group (no source location): **block**;
   - what is left on *both* sides of a location group corresponds as a whole: **location** (an n:m link);
   - what is left on one side only has no counterpart.

## Groups

IR lines are nodes of a union-find. Edges: a folded instruction to the instructions it was folded into (exact, #20), and the level-2 pairs. Every component that contains an IR instruction with machine code is a group; machine instructions join the group of their IR instruction.

- **confidence**: the weakest edge in the component (`exact` < `structural` < `location` < `block`);
- **kind**: from the number of machine instructions per target: `1:1`, `1:n` (one on the first target with code, several on another), `n:1`, `n:m`;
- **colour key**: a hash of the component's smallest (source, target, ID), so colours stay the same between runs;
- an IR instruction with code whose group has no other target gets the state **target-only**.

## Results

Embench IoT (`-Oz`, Cortex-M33 vs RV32IMAC+Zba/Zbb/Zbs/Zcb/Zcmp, own IR per target), machine bytes of IR instructions with code, by confidence (`isadiff report`, "matching"):

| benchmark | target | structural | location | block | target-only |
|---|---|---|---|---|---|
| crc32 | m33 / rv32 | 100% / 100% | 0 / 0 | 0 / 0 | 0 / 0 |
| md5sum | m33 / rv32 | 96.0% / 95.2% | 0 / 0 | 4.0% / 4.8% | 0 / 0 |
| nettle-sha256 | m33 / rv32 | 98.3% / 98.6% | 0 / 0 | 1.7% / 1.4% | 0 / 0 |
| picojpeg | m33 / rv32 | 91.0% / 91.1% | 1.2% / 1.6% | 7.7% / 7.3% | 0.0% / 0.0% |
| qrduino | m33 / rv32 | 87.9% / 87.1% | 0 / 0 | 11.2% / 12.2% | 0.8% / 0.8% |
| statemate | m33 / rv32 | 76.4% / 82.8% | 0.9% / 1.1% | 18.2% / 15.1% | 4.5% / 1.0% |

The target-only code is real middle-end difference, not a matching failure: in statemate, GVN keeps a load of `@time` at every use on Cortex-M33, while on RV32 a single hoisted load (`%.pre.pre`, without a source location) replaces them; in the corpus, `llvm.smax` appears only on RV32 (Zbb has `max`). On all of Embench, the two largest cases are rv32 in depthconv (23.6% of the bytes: IndVarSimplify's exit-condition rewrite keeps one-trip loops alive on RISC-V only) and nettle-aes (10.2%: different IR for byte extraction); see `docs/findings.md`.

## Known limits

- `block` confidence covers IR without a source location; it is only as good as block names, which can differ when the optimizer restructures control flow differently.
- A long n:m `location` link can merge instructions that are only loosely related, when one source line expands to very different code on two targets.
- Instructions that differ in opcode never align (e.g. `sub x, 33` vs `add x, -33` after different canonicalization); they end up in a `location` link or unmatched.
- Matching is against the first target; with three or more targets, two non-reference targets are linked only through the reference.
