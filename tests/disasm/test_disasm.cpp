// Disassembles the code regions of every executable section (using the
// mapping symbols) and prints one line per instruction:
//   <section> <offset> <mnemonic> <operands>
// in the form run.sh extracts from llvm-objdump, so the two can be compared.
// Also prints a class summary to stderr and fails on decode errors.
//
//   test_disasm <object> <triple> <cpu> <features>

#include "disasm.h"
#include "object.h"

#include <cstdio>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc != 5) {
    std::fprintf(stderr, "usage: test_disasm <object> <triple> <cpu> <features>\n");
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
  int invalid = 0, count = 0;
  u32 classes[CLASS_COUNT] = {};
  for (u32 s = 0; s < o.sections.size(); ++s) {
    const Section &sec = o.sections[s];
    if (!sec.code || sec.data.empty())
      continue;
    const auto &maps = o.mappings[s];
    // Code regions: between a code mapping symbol and the next mapping symbol
    // (the whole section if it has none).
    for (size_t m = 0; m <= maps.size(); ++m) {
      if (!maps.empty() && (m == maps.size() || maps[m].data))
        continue;
      u64 begin = maps.empty() ? 0 : maps[m].offset;
      u64 end = m + 1 < maps.size() ? maps[m + 1].offset : sec.data.size();
      for (u64 off = begin; off < end;) {
        llvm::ArrayRef<u8> bytes(reinterpret_cast<const u8 *>(sec.data.data()) + off, end - off);
        Insn in = disassemble(d, bytes, sec.addr + off);
        std::printf("%s %llx %s %s\n", sec.name.c_str(), (unsigned long long)(sec.addr + off), in.mnemonic.c_str(),
                    in.operands.c_str());
        invalid += !in.valid;
        ++classes[in.cls];
        ++count;
        off += in.size;
      }
    }
  }
  std::fprintf(stderr, "%s: %d instructions:", argv[1], count);
  for (u32 c = 0; c < CLASS_COUNT; ++c)
    if (classes[c])
      std::fprintf(stderr, " %s=%u", CLASS_NAMES[c], classes[c]);
  std::fprintf(stderr, "\n");
  if (invalid)
    std::fprintf(stderr, "FAIL: %d instructions could not be decoded\n", invalid);
  return invalid || !count ? 1 : 0;
}
