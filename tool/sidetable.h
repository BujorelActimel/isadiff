// Reads the side table written by the pass plugin (docs/sidetable.md).
#pragma once

#include "result.h"

#include <string>
#include <vector>

namespace isadiff {

struct STFunction {
  std::string name, demangled, section, cpu, features, header;
  bool local = false;
  std::vector<std::string> blocks;
};

struct STInst { // ID = index + 1
  u32 function = 0, block = 0;
  std::string opcode, text;
  std::vector<u32> operands; // IDs
  int loc = -1;              // index into SideTable::locs
};

struct STLoc {
  u32 file = 0, line = 0, col = 0;
  std::string function; // the source function (differs from the IR function when inlined)
  int inlined_at = -1;  // the call site, always an earlier index
};

struct STFile {
  std::string dir, name;
};

struct SideTable {
  std::string module, source_filename, triple, datalayout;
  std::vector<STFunction> functions;
  std::vector<STInst> insts;
  std::vector<STLoc> locs;
  std::vector<STFile> files;
};

// Returns "" on success, else an error (with the JSON path).
std::string load_sidetable(const std::string &path, SideTable &out);

} // namespace isadiff
