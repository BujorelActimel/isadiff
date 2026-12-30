// Text reports from a result.
#pragma once

#include "result.h"

#include <string>

namespace isadiff {

// Per target: code and data bytes, coverage, bytes without an IR origin by
// reason. Per function: bytes per target and the difference, largest first.
std::string report_summary(const Result &r);

// One function on every target: each machine instruction with its address,
// size and IR instruction (with source location); IR without code is listed
// too. "" if there is no such function.
std::string report_function(const Result &r, const std::string &name);

// For an unknown function name: "; did you mean: ..." (names containing it,
// any case), else the list of functions.
std::string similar_functions(const Result &r, const std::string &name);

} // namespace isadiff
