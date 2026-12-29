// The machine column of one target: every function's instructions and data,
// in address order, from an object's symbols, mapping symbols, relocations
// and the disassembler.
#pragma once

#include "disasm.h"
#include "object.h"

#include <string>
#include <vector>

namespace isadiff {

struct MInsn {
  u32 function = NONE;  // index into Machine::functions
  u64 offset = 0;       // in the function's section
  u32 size = 0;
  bool data = false;    // literal pool / inline table entry (.word, .hword, .byte)
  bool valid = true;    // decoded (always true for data)
  u32 cls = CLASS_OTHER;
  std::string mnemonic, operands, opcode_name;
  u32 reloc = NONE;     // index into Object::relocs[section] of the first relocation inside it
  std::string target;   // the relocation's symbol, e.g. "g" or ".rodata.sw+0x8"; "" if none
};

struct MFunction {
  std::string name;
  u32 symbol = NONE, section = NONE;
  u64 offset = 0, size = 0; // in the section
  bool thumb = false;
  u32 first = 0, count = 0; // range in Machine::insns
};

struct Machine {
  std::vector<MFunction> functions; // by (section, offset)
  std::vector<MInsn> insns;
  std::vector<std::string> problems; // gaps, overlaps, undecodable bytes
};

// `text` gives an instruction's display form: "mnemonic operands <target>".
std::string text(const MInsn &in);

// Disassembles every defined function (STT_FUNC with a size) of `o`.
void disassemble_functions(const Object &o, const Disassembler &d, Machine &out);

} // namespace isadiff
