// Object files (ELF relocatable objects and linked executables), read with
// LLVM's object library: sections, symbols, mapping symbols, relocations.
#pragma once

#include "result.h"

#include "llvm/Object/Binary.h"
#include "llvm/Object/ObjectFile.h"

#include <string>
#include <vector>

namespace isadiff {

enum Arch : u8 { ARCH_ARM, ARCH_AARCH64, ARCH_RISCV, ARCH_X86_64, ARCH_X86, ARCH_OTHER };

enum SymType : u8 { SYM_NOTYPE, SYM_OBJECT, SYM_FUNC, SYM_SECTION, SYM_FILE, SYM_OTHER };

struct Section {
  std::string name;
  u64 addr = 0, size = 0; // addr is 0 in relocatable objects
  u32 type = 0;           // ELF sh_type
  u64 flags = 0;          // ELF sh_flags
  bool code = false;      // executable
  llvm::StringRef data;   // contents (empty for SHT_NOBITS); points into the file
};

struct Symbol {
  std::string name;
  u64 addr = 0;           // value without the Thumb bit
  u64 size = 0;
  u32 section = NONE;     // index into Object::sections; NONE if undefined or absolute
  SymType type = SYM_NOTYPE;
  u8 binding = 0;         // ELF STB_*
  bool thumb = false;     // Arm: a Thumb function (bit 0 was set)
};

// Mapping symbols ($a/$t/$x/$d) tell code from data inside a section.
struct Mapping {
  u64 offset = 0;         // offset in the section
  bool data = false;      // $d: data (literal pool, jump table); else code
  std::string isa;        // "arm", "thumb", or a RISC-V ISA string ($x<isa>)
};

struct Reloc {
  u64 offset = 0;         // offset in the section it applies to
  u32 type = 0;
  std::string type_name;  // e.g. R_RISCV_CALL_PLT
  u32 symbol = NONE;      // index into Object::symbols
  int64_t addend = 0;     // 0 for SHT_REL (the addend is in the section bytes)
};

struct Object {
  llvm::object::OwningBinary<llvm::object::Binary> file;
  const llvm::object::ObjectFile *obj = nullptr;
  Arch arch = ARCH_OTHER;
  bool relocatable = false;           // .o (ET_REL), not a linked image
  std::vector<Section> sections;      // index = ELF section index
  std::vector<Symbol> symbols;        // .symtab order (index 0 is the null symbol)
  std::vector<std::vector<Mapping>> mappings; // per section, sorted by offset
  std::vector<std::vector<Reloc>> relocs;     // per section they apply to, sorted by offset
};

// Returns "" on success, else an error message.
std::string load_object(const std::string &path, Object &out);

// The section index of the section named `name`, or NONE.
u32 find_section(const Object &o, llvm::StringRef name);

} // namespace isadiff
