// Reads the few things isadiff needs from MIR text (docs/mir.md): per
// function, stack objects and blocks; per instruction, opcode, frame flags,
// IR ID (from debug-location), memory operands and constant-pool use.
// Tolerant: unknown syntax is skipped, so MIR that LLVM itself can't parse
// back is still read.
#pragma once

#include "result.h"

#include <string>
#include <vector>

namespace isadiff {

enum MirFlag : u8 { MIR_FRAME_SETUP = 1, MIR_FRAME_DESTROY = 2 };
enum MirBase : u8 { MEM_STACK, MEM_FIXED_STACK, MEM_CONST_POOL, MEM_JUMP_TABLE, MEM_IR, MEM_OTHER };

struct MirMem {
  bool load = false, store = false;
  u32 size = 0;        // bytes (0 if unknown)
  MirBase base = MEM_OTHER;
  int index = -1;      // %stack.N / %fixed-stack.N
};

struct MirInst {
  std::string opcode;  // e.g. ADDI, tLDRpci, CONSTPOOL_ENTRY
  u8 flags = 0;        // MirFlag
  u32 id = 0;          // IR ID from debug-location (0: none)
  u32 block = 0;       // index into MirFunction::blocks
  bool emits = true;   // false for CFI_INSTRUCTION, DBG_*, KILL, BUNDLE headers, ...
  bool in_bundle = false;
  int const_index = -1; // constant-pool entry it uses (%const.N) or is (CONSTPOOL_ENTRY)
  int jump_table = -1;  // jump table it uses or is (%jump-table.N)
  std::vector<MirMem> mem;
  std::string text;    // the instruction as written, without memory operands
};

struct MirBlock {
  u32 number = 0;
  std::string name, ir_block; // bb.N.name; the IR block it came from
  u32 first = 0, count = 0;   // range in MirFunction::insts
};

struct MirStackObject {
  int id = -1;
  bool fixed = false;     // fixedStack (incoming arguments, callee-saved registers)
  bool spill_slot = false;
  std::string callee_saved; // the register saved there, if any
};

struct MirFunction {
  std::string name;
  std::vector<MirStackObject> stack;
  std::vector<MirBlock> blocks;
  std::vector<MirInst> insts;
};

struct Mir {
  std::string triple, cpu, features; // of the embedded IR module (its first function)
  std::vector<MirFunction> functions;
};

// Returns "" on success (also when parts were skipped), else why the file
// can't be read at all.
std::string load_mir(const std::string &path, Mir &out);

// The stack object a memory operand refers to, or nullptr.
const MirStackObject *stack_object(const MirFunction &f, const MirMem &m);

struct Machine;
struct Attribution;

// Which MIR instruction each final machine instruction came from.
struct MirLinks {
  std::vector<u32> fn;      // per Machine::functions: index into Mir::functions, or NONE
  std::vector<u32> inst;    // per Machine::insns: index into its MirFunction::insts, or NONE
  std::vector<bool> padding; // per Machine::insns: alignment padding the assembler added
  u64 linked = 0, total = 0; // instructions linked with matching IR IDs, of all non-padding ones
  std::vector<std::string> unlinked; // "function+0x12: text: why"
};

// Walks each function's emitting MIR instructions (in layout order) along
// its final instructions (in address order). A MIR instruction covers one
// final instruction, or several for pseudos expanded at emission, or its
// size in data bytes (literal pools, inline jump tables). A link counts only
// when both sides carry the same IR ID.
void link_mir(const Machine &m, const Attribution &a, const Mir &mir, MirLinks &out);

} // namespace isadiff
