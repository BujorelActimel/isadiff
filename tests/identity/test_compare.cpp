// Prints what compare() finds between two objects (nothing if identical).
//
//   test_compare <a.o> <b.o> <triple> <cpu> <features>

#include "check.h"

#include <cstdio>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc != 6) {
    std::fprintf(stderr, "usage: test_compare <a.o> <b.o> <triple> <cpu> <features>\n");
    return 2;
  }
  Object a, b;
  Disassembler d;
  std::string err = load_object(argv[1], a);
  if (err.empty())
    err = load_object(argv[2], b);
  if (!err.empty()) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  // The disassembler only names differing instructions; without one, offsets only.
  bool have_d = make_disassembler(argv[3], argv[4], argv[5], d).empty();
  std::printf("%s", compare(a, b, have_d ? &d : nullptr, "a", "b").problems.c_str());
  return 0;
}
