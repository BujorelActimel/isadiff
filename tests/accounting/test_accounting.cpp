// The accounting check passes on a real unit and fails when an instruction
// goes missing or when bytes belong to no function.
//
//   test_accounting <object> <sidetable>

#include "check.h"

#include <cstdio>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: test_accounting <object> <sidetable>\n");
    return 2;
  }
  int failures = 0;
  auto expect = [&](bool ok, const char *what, const Report &r) {
    if (!ok) {
      std::fprintf(stderr, "FAIL: %s\n%s", what, r.text.c_str());
      ++failures;
    }
  };

  UnitData u;
  if (std::string err = load_unit(argv[1], argv[2], u); !err.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", err.c_str());
    return 1;
  }
  Report r = account(u, "unit", false);
  expect(r.ok, "a real unit adds up", r);

  // Drop the last instruction of the first function.
  MFunction &f = u.machine.functions[0];
  --f.count;
  r = account(u, "unit", false);
  expect(!r.ok && r.text.find("MISMATCH") != std::string::npos, "a dropped instruction is found", r);
  ++f.count;

  // Shrink the first function: its last bytes now belong to no function.
  u64 last = u.machine.insns[f.first + f.count - 1].size;
  f.size -= last;
  --f.count;
  r = account(u, "unit", false);
  expect(!r.ok && r.text.find("belong to no function") != std::string::npos, "bytes outside functions are found", r);

  if (!failures)
    std::printf("ok\n");
  return failures ? 1 : 0;
}
