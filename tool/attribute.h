// Level 1: every machine instruction of one object gets the ID of the IR
// instruction it came from, read from the stamped line table.
#pragma once

#include "lines.h"
#include "machine.h"
#include "sidetable.h"

#include <string>
#include <vector>

namespace isadiff {

struct Attribution {
  std::vector<u32> ids;      // per Machine::insns: IR ID, 0 = no origin (and for data)
  std::vector<u32> id_bytes; // per ID (0..max): code bytes with that ID; ID 0 = no origin
  std::vector<u32> id_insns; // per ID: number of machine instructions
  u64 code_bytes = 0, attributed_bytes = 0, data_bytes = 0;
  u64 uncovered = 0;         // code instructions no line-table row covers (counted as no origin)
  std::vector<std::string> problems; // the line table isn't from the plugin, IDs out of range
};

// Joins machine instructions with line-table rows. `st` gives the number of
// IDs (an ID above it means the line table and side table don't match).
void attribute(const Object &o, const LineTable &lt, const Machine &m, const SideTable &st, Attribution &out);

// Everything about one compiled unit (one source for one target).
struct UnitData {
  Object obj;
  LineTable lines;
  SideTable st;
  Disassembler dis;
  Machine machine;
  Attribution attr;
};

// Loads the object and side table, disassembles (configured from the side
// table's triple and the functions' cpu/features) and attributes.
// Returns "" on success, else an error.
std::string load_unit(const std::string &object, const std::string &sidetable, UnitData &out);

// "file:line:col" of a side-table location (with the file's name only), or "".
std::string loc_string(const SideTable &st, int loc);

} // namespace isadiff
