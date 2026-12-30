// Level 1: every machine instruction of one object gets the ID of the IR
// instruction it came from, read from the stamped line table.
#pragma once

#include "lines.h"
#include "machine.h"
#include "mir.h"
#include "sidetable.h"

#include <string>
#include <map>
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

// What happened to an IR instruction on a target.
struct IrFate {
  u32 state = STATE_CODE;  // STATE_CODE, STATE_FOLDED or STATE_ELIMINATED
  std::vector<u32> into;   // folded: the IDs whose code includes it
  std::string why;         // eliminated: a short reason
};

// For every ID (index 0 unused): code if it has machine code; folded if an
// instruction using it (directly or through other folded users) has code;
// eliminated otherwise, with a reason.
std::vector<IrFate> ir_fates(const SideTable &st, const Attribution &a);

// Everything about one compiled unit (one source for one target).
struct UnitData {
  Object obj;
  LineTable lines;
  SideTable st;
  Disassembler dis;
  Machine machine;
  Attribution attr;
  Mir mir;        // empty if the unit has no MIR file
  MirLinks links; // machine instruction -> MIR instruction
  // Linked images (#32): `obj` and `lines` are the image's, `machine` holds
  // only this unit's functions.
  bool linked = false;
  std::vector<int> relaxed;          // per machine function: bytes the linker saved (object size - image size)
  std::vector<std::string> removed;  // functions of the object the linker dropped
  // Per function: the bytes of its .rodata.<function> section in the object
  // (RISC-V jump tables; Thumb's are inline in the code) (#72).
  std::map<std::string, std::string> rodata;
};

// Why a machine instruction has no IR origin, from the MIR it came from
// (docs/attribution.md). Per Machine::insns.
struct Origin {
  u32 reason = REASON_NONE; // REASON_NONE: attributed (or data)
  u32 copied_id = 0;        // a spill or reload whose location was copied from this IR ID
  u32 owner_id = 0;         // data: the IR ID of the instruction using this literal pool slot or jump table
  std::string note;         // a short explanation for the inspector
};
std::vector<Origin> classify_origins(const UnitData &u);

// Loads the object and side table, disassembles (configured from the side
// table's triple and the functions' cpu/features), attributes, and, if a MIR
// file is given, reads it and links it to the machine instructions.
// Returns "" on success, else an error.
std::string load_unit(const std::string &object, const std::string &sidetable, UnitData &out,
                      const std::string &mir = "");

// The same for one unit inside a linked image: its functions are those of its
// object (found in the image by name, and for same-named statics by the
// line table naming the unit's source), attributed with its side table.
std::string load_unit_linked(const std::string &image, const std::string &object, const std::string &sidetable,
                             const std::string &mir, UnitData &out);

// "file:line:col" of a side-table location (with the file's name only), or "".
std::string loc_string(const SideTable &st, int loc);

} // namespace isadiff
