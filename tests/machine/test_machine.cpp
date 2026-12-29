// Disassembles every function of an object and checks that each function's
// bytes are covered exactly once (sizes add up to the symbol size, no
// undecodable bytes, no instruction across a code/data boundary).
// Prints a summary line, or the full listing with --list.
//
//   test_machine <object> <triple> <cpu> <features> [--list]

#include "machine.h"

#include <cstdio>
#include <cstring>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: test_machine <object> <triple> <cpu> <features> [--list]\n");
    return 2;
  }
  Object o;
  Disassembler d;
  std::string err = load_object(argv[1], o);
  if (err.empty())
    err = make_disassembler(argv[2], argv[3], argv[4], d);
  if (!err.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", err.c_str());
    return 1;
  }
  Machine m;
  disassemble_functions(o, d, m);
  bool list = argc > 5 && std::strcmp(argv[5], "--list") == 0;
  u64 bytes = 0, data = 0, annotated = 0;
  for (const MFunction &f : m.functions) {
    if (list)
      std::printf("%s: (%s+0x%llx, %llu bytes)\n", f.name.c_str(), o.sections[f.section].name.c_str(),
                  (unsigned long long)f.offset, (unsigned long long)f.size);
    for (u32 i = f.first; i < f.first + f.count; ++i) {
      const MInsn &in = m.insns[i];
      bytes += in.size;
      data += in.data ? in.size : 0;
      annotated += !in.target.empty();
      if (list)
        std::printf("  %6llx  %u  %-6s %s\n", (unsigned long long)in.offset, in.size, CLASS_NAMES[in.cls],
                    text(in).c_str());
    }
  }
  std::printf("%s: %zu functions, %zu instructions, %llu bytes (%llu data), %llu with a relocation target\n", argv[1],
              m.functions.size(), m.insns.size(), (unsigned long long)bytes, (unsigned long long)data,
              (unsigned long long)annotated);
  for (const std::string &p : m.problems)
    std::fprintf(stderr, "FAIL: %s\n", p.c_str());
  return m.problems.empty() && !m.functions.empty() ? 0 : 1;
}
