# Attribution: where every byte comes from

Every machine instruction gets the IR ID from the line table (#12). For code without an ID, isadiff finds out why from the MIR instruction it came from (#18, #19, `classify_origins` in `tool/attribute.cpp`). The rules are tried in this order:

| Reason | Rule | Example |
|---|---|---|
| `spill`, `reload` | a store / load whose memory operand is a spill slot (`%stack.N`, `type: spill-slot`), outside the prologue/epilogue. **Also when the instruction has an ID**: then its location was copied from a neighbour (`copied` in the details) and it is not that IR instruction's code | `str r4, [sp, #8]` |
| `padding` | a `nop` the assembler added for alignment (not in MIR) | `nop` before a literal pool |
| `outlined` | inside an `OUTLINED_FUNCTION_*`, or a call to one (both halves of RISC-V `auipc t0` + `jalr t0`): the machine outliner drops IR locations | `bl OUTLINED_FUNCTION_0` |
| `frame` | MIR `frame-setup` / `frame-destroy` | `push {r4, lr}`, `cm.push`, `cm.popret` |
| `jump-table` | loads the address of a jump table (`.LJTI*`) or loads from one | `lui a2, %hi(.LJTI0_0)` |
| `const-pool` | a load from the literal pool | `ldr r1, [pc, #8]` |
| `layout` | a branch, return or Arm `it` without an origin: control flow added by block placement or if-conversion | `itt hi` |
| `constant` | a move of an immediate, `lui`: a constant materialized once for several uses, or a phi's constant input | `li a0, 0` |
| `copy` | a register move (including Zcmp `cm.mvsa01`): calling convention, phi resolution | `mv s2, a2` |
| `dropped` | any other computation: it has an IR source, but a code generation pass (hoisting, sinking, merging) dropped the location. The details name the IR block (from MIR) | `slli a0, a0, 0x10` |
| `unknown` | nothing above applies (no MIR link) | |

Data inside functions (literal pool entries, inline jump tables) has no reason: it is counted as data, and points to the IR instruction that uses it (the `ldr` loading the pool entry, the `switch` using the table).

IR instructions without code are `folded` (into the instructions listed) or `eliminated` with a reason (#20); in a function that calls an outlined function, an eliminated computation most likely moved there.

With these rules, no code byte of the six Embench benchmarks is `unknown` on either target (`tests/attribute`, `isadiff report`).
