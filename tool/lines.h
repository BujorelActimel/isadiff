// The DWARF line table of an object, read with LLVM's DWARF library, which
// also applies the relocations (in objects every address is a relocation, and
// RISC-V address advances are ADD/SUB relocation pairs).
#pragma once

#include "object.h"

#include <string>
#include <vector>

namespace isadiff {

enum RowFlags : u8 { ROW_STMT = 1, ROW_PROLOGUE_END = 2, ROW_EPILOGUE_BEGIN = 4, ROW_END_SEQUENCE = 8 };

struct Row {
  u64 offset = 0;        // offset in the section (objects and linked images alike)
  u64 addr = 0;          // the address as in DWARF (section offset in objects)
  u32 section = NONE;    // index into Object::sections
  u32 line = 0;          // for stamped objects: the IR ID (0 = no origin)
  u32 discriminator = 0;
  u32 file = NONE;       // index into LineTable::files
  u16 col = 0;
  u16 dwarf_file = 0;    // the file number as in DWARF (per unit)
  u8 flags = 0;
};

// A run of rows covering [low, high) in one section. Rows are contiguous in
// LineTable::rows; the last one has ROW_END_SEQUENCE.
struct Sequence {
  u32 section = NONE;
  u64 low = 0, high = 0; // section offsets
  u32 first = 0, count = 0;
};

struct LineTable {
  std::vector<Row> rows;      // in the order DWARF lists them, all units
  std::vector<Sequence> seqs; // sorted by (section, low)
  std::vector<std::string> files; // distinct file paths of all units
};

// Returns "" on success, else every DWARF error and warning (never ignored).
std::string load_lines(const Object &o, LineTable &out);

// The row whose range [row.offset, next.offset) contains `offset`, within its
// sequence; NONE if no sequence covers it.
u32 row_for(const LineTable &t, u32 section, u64 offset);

} // namespace isadiff
