// Checks that instrumentation only observes.
#pragma once

#include "attribute.h"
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

// Accounting for one unit: per function, attributed + no-origin + data bytes
// must equal the symbol's size; per code section, bytes outside functions
// must be padding (zeros or nops). `what` names the unit in messages; with
// `table`, every function gets a line (else only problems are listed).
Report account(const UnitData &u, const std::string &what, bool table);

// Bytes of code sections outside the functions of `m` must be padding (zero
// bytes or nops).
Report check_padding(const Object &obj, const Machine &m, const Disassembler &dis, const std::string &what);

// Loads one unit of a build: from its object, or from the target's linked image.
std::string load_build_unit(const Build &b, const Unit &u, UnitData &d);

// Accounting for every unit of a build (and every linked image).
Report check_accounting(const Build &b, bool table);

// MIR linking: how many final instructions of every unit are linked to the
// MIR instruction they came from (with matching IR IDs); lists the others.
Report check_mir(const Build &b);

// Code identity: compiles every unit again without the pass plugin (same
// flags otherwise) and compares every allocated section and every function
// and object size. A difference names the section, offset and instruction.
// Also compiles without -g and reports (for information) whether debug info
// changes code.
Report check_identity(const Build &b);

} // namespace isadiff
