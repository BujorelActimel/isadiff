// Turns a build (objects + side tables) into the result written to the
// render and inspect files.
#pragma once

#include "driver.h"
#include "result.h"

#include <string>

namespace isadiff {

// Loads and attributes every unit of `b` and fills `out`. Until cross-target
// matching exists, each IR instruction's machine code is one group on its
// own target. Returns "" on success, else an error.
std::string collect(const Build &b, Result &out);

} // namespace isadiff
