// The byte gap between two targets, split into its parts (#71): matched
// pieces (groups), code without an IR origin by reason, and data; pieces are
// grouped into patterns (IR opcodes | mnemonics on one target | on the other).
#pragma once

#include <string>
#include <vector>

namespace isadiff {

struct GapOptions {
  size_t top = 30;   // patterns listed each way
  std::string json;  // write piece and pattern records here (JSON Lines), if set
};

// Reads the results and returns the report; err is set if a result can't be
// read or its parts don't add up.
std::string gap_report(const std::vector<std::string> &paths, const GapOptions &opt, std::string &err);

} // namespace isadiff
