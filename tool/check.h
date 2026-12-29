// Checks that instrumentation only observes.
#pragma once

#include "disasm.h"
#include "driver.h"
#include "object.h"

#include <string>

namespace isadiff {

struct Report {
  bool ok = true;
  std::string text; // what was checked, and every problem found
};

struct Compared {
  u64 sections = 0, bytes = 0; // allocated sections compared, and their size
  std::string problems;        // "" if identical
  std::string notes;           // differences that aren't code changes (renumbered outlined functions)
};

// Compares two builds of one source: every allocated section by name
// (contents, or size for NOBITS) and the size of every function and object.
// `d` (optional) names the instruction where code differs; la/lb label a and b.
Compared compare(const Object &a, const Object &b, const Disassembler *d, const std::string &la, const std::string &lb);

// Code identity: compiles every unit again without the pass plugin (same
// flags otherwise) and compares every allocated section and every function
// and object size. A difference names the section, offset and instruction.
// Also compiles without -g and reports (for information) whether debug info
// changes code.
Report check_identity(const Build &b);

} // namespace isadiff
