// Prints the line table rows of an object as
//   <address> <line> <column> <file> <discriminator> <flags...>
// in the order llvm-dwarfdump --debug-line lists them, so run.sh can compare
// the two. Also checks row_for() on every row.
//
//   test_lines <object>

#include "lines.h"

#include <cstdio>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: test_lines <object>\n");
    return 2;
  }
  Object o;
  std::string err = load_object(argv[1], o);
  LineTable t;
  if (err.empty())
    err = load_lines(o, t);
  if (!err.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", err.c_str());
    return 1;
  }
  for (const Row &r : t.rows) {
    std::printf("0x%016llx %u %u %u %u", (unsigned long long)r.addr, r.line, r.col, r.dwarf_file, r.discriminator);
    if (r.flags & ROW_STMT)
      std::printf(" is_stmt");
    if (r.flags & ROW_END_SEQUENCE)
      std::printf(" end_sequence");
    if (r.flags & ROW_PROLOGUE_END)
      std::printf(" prologue_end");
    if (r.flags & ROW_EPILOGUE_BEGIN)
      std::printf(" epilogue_begin");
    std::printf("\n");
  }

  // row_for: every row that covers bytes is found at its own offset (the
  // last of several rows at one offset wins).
  int failures = 0;
  for (const Sequence &s : t.seqs)
    for (u32 i = s.first; i + 1 < s.first + s.count; ++i) {
      const Row &r = t.rows[i];
      if (r.flags & ROW_END_SEQUENCE || t.rows[i + 1].offset == r.offset)
        continue;
      u32 found = row_for(t, s.section, r.offset);
      if (found != i && failures++ < 10)
        std::fprintf(stderr, "FAIL: row_for(%u, 0x%llx) = %u, expected %u\n", s.section, (unsigned long long)r.offset, found, i);
    }
  if (t.rows.empty() || t.seqs.empty()) {
    std::fprintf(stderr, "FAIL: no line table\n");
    return 1;
  }
  return failures ? 1 : 0;
}
