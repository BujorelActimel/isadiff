// Reads a MIR file and prints what was found, one line per function:
//   <function>: blocks=N insts=N emitting=N frame=N with-id=N spill-slots=N const-pool=N max-id=N
// and, with --list, every instruction: [block] flags opcode id mem.
// With a side table, fails if an ID is beyond it.
//
//   test_mir <file.mir> [<sidetable>] [--list]

#include "mir.h"
#include "sidetable.h"

#include <cstdio>
#include <cstring>

using namespace isadiff;

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: test_mir <file.mir> [<sidetable>] [--list]\n");
    return 2;
  }
  Mir mir;
  if (std::string err = load_mir(argv[1], mir); !err.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", err.c_str());
    return 1;
  }
  bool list = std::strcmp(argv[argc - 1], "--list") == 0;
  u32 max_id = 0;
  bool have_table = argc >= 3 && std::strcmp(argv[2], "--list") != 0;
  if (have_table) {
    SideTable st;
    if (std::string err = load_sidetable(argv[2], st); !err.empty()) {
      std::fprintf(stderr, "FAIL: %s\n", err.c_str());
      return 1;
    }
    max_id = u32(st.insts.size());
  }
  int failures = 0;
  if (mir.functions.empty()) {
    std::fprintf(stderr, "FAIL: no functions in %s\n", argv[1]);
    ++failures;
  }
  for (const MirFunction &f : mir.functions) {
    u32 emitting = 0, frame = 0, with_id = 0, constpool = 0, top = 0, spills = 0;
    for (const MirInst &in : f.insts) {
      emitting += in.emits;
      frame += in.emits && in.flags;
      with_id += in.id != 0;
      constpool += in.opcode == "CONSTPOOL_ENTRY";
      top = std::max(top, in.id);
      if (list)
        std::printf("  [%u] %s%s%s id=%u%s%s\n", in.block, in.flags & MIR_FRAME_SETUP ? "frame-setup " : "",
                    in.flags & MIR_FRAME_DESTROY ? "frame-destroy " : "", in.opcode.c_str(), in.id,
                    in.emits ? "" : " (no bytes)", in.mem.empty() ? "" : " mem");
    }
    for (const MirStackObject &o : f.stack)
      spills += o.spill_slot;
    std::printf("%s: blocks=%zu insts=%zu emitting=%u frame=%u with-id=%u spill-slots=%u const-pool=%u max-id=%u\n",
                f.name.c_str(), f.blocks.size(), f.insts.size(), emitting, frame, with_id, spills, constpool, top);
    if (f.blocks.empty() || emitting == 0) {
      std::fprintf(stderr, "FAIL: %s: no blocks or no instructions\n", f.name.c_str());
      ++failures;
    }
    if (have_table && top > max_id) {
      std::fprintf(stderr, "FAIL: %s: ID %u beyond the side table's %u\n", f.name.c_str(), top, max_id);
      ++failures;
    }
  }
  return failures ? 1 : 0;
}
