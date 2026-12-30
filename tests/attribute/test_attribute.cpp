// Attributes one object and prints its coverage, or the listing with --list:
//   <function>+<offset>  <instruction>  [id N] <IR instruction>  (<file:line:col>)
// With --expect <function> <ir opcode> <mnemonic>, checks that the function's
// IR instruction with that opcode has exactly one machine instruction, with
// that mnemonic.
//
//   test_attribute <object> <sidetable> [--list | --expect <function> <opcode> <mnemonic>]

#include "attribute.h"

#include <cstdio>
#include <cstring>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: test_attribute <object> <sidetable> [--list | --expect <function> <opcode> <mnemonic>]\n");
    return 2;
  }
  UnitData u;
  if (std::string err = load_unit(argv[1], argv[2], u); !err.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", err.c_str());
    return 1;
  }
  const Attribution &a = u.attr;
  for (const std::string &p : a.problems)
    std::fprintf(stderr, "FAIL: %s\n", p.c_str());
  for (const std::string &p : u.machine.problems)
    std::fprintf(stderr, "FAIL: %s\n", p.c_str());

  if (argc > 2 && argc >= 4 && std::strcmp(argv[3], "--list") == 0) {
    for (size_t i = 0; i < u.machine.insns.size(); ++i) {
      const MInsn &in = u.machine.insns[i];
      const MFunction &f = u.machine.functions[in.function];
      std::printf("%s+0x%llx  %-28s", f.name.c_str(), (unsigned long long)(in.offset - f.offset), text(in).c_str());
      if (u32 id = a.ids[i]) {
        const STInst &ir = u.st.insts[id - 1];
        std::printf("  [id %u] %s  (%s)", id, ir.text.c_str(), loc_string(u.st, ir.loc).c_str());
      } else {
        std::printf("  %s", in.data ? "(data)" : "(no origin)");
      }
      std::printf("\n");
    }
  }

  int failures = int(a.problems.size() + u.machine.problems.size());
  if (argc == 7 && std::strcmp(argv[3], "--expect") == 0) {
    // The function's IR instruction with the opcode, and its machine instructions.
    u32 fn = NONE;
    for (u32 f = 0; f < u.st.functions.size(); ++f)
      if (u.st.functions[f].name == argv[4])
        fn = f;
    u32 id = 0;
    for (u32 i = 0; i < u.st.insts.size(); ++i)
      if (u.st.insts[i].function == fn && u.st.insts[i].opcode == argv[5])
        id = i + 1;
    std::string got;
    int count = 0;
    for (size_t i = 0; i < u.machine.insns.size(); ++i)
      if (id && a.ids[i] == id)
        got += (count++ ? ", " : "") + text(u.machine.insns[i]);
    if (!id || count != 1 || got.rfind(argv[6], 0) != 0) {
      std::fprintf(stderr, "FAIL: %s: %s in %s should be one %s, got [%s]\n", argv[1], argv[5], argv[4], argv[6], got.c_str());
      ++failures;
    }
  }
  // The feasibility study read `llvm-objdump -l`, which prints no line-0 rows,
  // and carried the last printed line forward: an instruction without an
  // origin counted as its predecessor's. Same rule here, for comparison.
  u64 carried = 0;
  for (const MFunction &f : u.machine.functions) {
    u32 last = 0;
    for (u32 i = f.first; i < f.first + f.count; ++i) {
      const MInsn &in = u.machine.insns[i];
      if (in.data)
        continue;
      last = a.ids[i] ? a.ids[i] : last;
      carried += last ? in.size : 0;
    }
  }
  std::printf("%s: %llu code bytes, %llu with an IR ID (%.1f%%), %llu data bytes, %llu uncovered instructions, "
              "%llu with the study's carry-forward rule\n",
              argv[1], (unsigned long long)a.code_bytes, (unsigned long long)a.attributed_bytes,
              a.code_bytes ? 100.0 * a.attributed_bytes / a.code_bytes : 0.0, (unsigned long long)a.data_bytes,
              (unsigned long long)a.uncovered, (unsigned long long)carried);
  return failures ? 1 : 0;
}
