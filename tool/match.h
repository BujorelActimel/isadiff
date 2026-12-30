// Level 2: matches IR instructions of one source across targets, when each
// target has its own IR (IR ID N on one target is unrelated to ID N on
// another). See docs/matching.md.
#pragma once

#include "sidetable.h"

#include <vector>

namespace isadiff {

// Two IR instructions that correspond: (target a, ID a) and (target b, ID b).
struct IrPair {
  u32 ta = 0, ida = 0, tb = 0, idb = 0;
  u32 confidence = CONF_EXACT; // Confidence
};

// tables[t]: the side table of target t for this source (nullptr if none).
// Every target is matched against the first one that has a table. In
// same-IR mode the IDs are the same instruction everywhere (exact pairs).
std::vector<IrPair> match_ir(const std::vector<const SideTable *> &tables, bool same_ir);

} // namespace isadiff
