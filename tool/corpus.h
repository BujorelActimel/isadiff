// Known-answer tests: tiny C files with expectations written against source
// line and IR opcode (IR IDs differ between targets and compilers).
#pragma once

#include "check.h"
#include "result.h"

#include <string>

namespace isadiff {

// Evaluates <dir>/<stem>.expect.json for every source of the build against
// the collected result. The report has a pattern x target table and the
// details of every failure; pending checks (marked "pending": "#NN") are
// listed but don't fail.
Report run_corpus(const Build &b, const Result &r);

// The opcode of a printed IR instruction ("%x = tail call ..." -> "call").
std::string ir_opcode(llvm::StringRef text);

} // namespace isadiff
