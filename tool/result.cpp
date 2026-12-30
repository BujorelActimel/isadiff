#include "result.h"

#include <string>

namespace isadiff {

const char *const MODE_NAMES[] = {"per-target-ir", "same-ir"};
const char *const IR_KIND_NAMES[] = {"function", "block", "inst", "end"};
const char *const STATE_NAMES[] = {"code", "folded", "eliminated", "target-only", "none"};
const char *const MC_KIND_NAMES[] = {"function", "code", "data"};
const char *const CLASS_NAMES[] = {"other", "load", "store", "branch", "call", "ret", "alu", "mul", "div", "move", "compare"};
const char *const REASON_NAMES[] = {"none", "frame", "spill", "reload", "copy", "layout", "const-pool", "jump-table", "target-only", "unknown", "outlined", "padding", "constant", "dropped"};
const char *const GROUP_KIND_NAMES[] = {"1:1", "1:n", "n:1", "n:m"};
const char *const CONF_NAMES[] = {"exact", "structural", "location", "block"};

Str Result::str(std::string_view s) {
  auto [it, inserted] = interned_.try_emplace(std::string(s));
  if (inserted) {
    it->second = {u32(blob.size()), u32(s.size())};
    blob.append(s);
  }
  return it->second;
}

namespace {

void add(Bytes &b, const McLine &m) {
  if (m.kind == MC_FUNCTION)
    return;
  b.total += m.size;
  if (m.kind == MC_DATA)
    b.data += m.size;
  else if (m.group != NONE)
    b.attributed += m.size;
  else if (m.reason < REASON_COUNT)
    b.by_reason[m.reason] += m.size;
}

} // namespace

void compute_bytes(Result &r) {
  for (Target &t : r.targets)
    t.bytes = {};
  for (FuncTarget &ft : r.func_targets) {
    ft.bytes = {};
    for (u32 i = ft.mc_first; i < ft.mc_first + ft.mc_count; ++i)
      add(ft.bytes, r.mc_lines[i]);
  }
  r.group_bytes.assign(r.groups.size() * r.targets.size(), 0);
  for (const McLine &m : r.mc_lines) {
    add(r.targets[m.target].bytes, m);
    if (m.kind == MC_CODE && m.group != NONE)
      r.group_bytes[m.group * r.targets.size() + m.target] += m.size;
  }
}

namespace {

// Collects the first error; later checks are skipped once one is found.
struct Checker {
  const Result &r;
  std::string err;

  bool fail(const std::string &what) {
    if (err.empty())
      err = what;
    return false;
  }
  bool str(Str s, const char *what) {
    return u64(s.off) + s.len <= r.blob.size() || fail(std::string(what) + ": string out of range");
  }
  bool ref(u32 i, size_t n, const char *what, bool optional = true) {
    return (optional && i == NONE) || i < n || fail(std::string(what) + ": index " + std::to_string(i) + " out of range");
  }
  bool range(u32 first, u32 count, size_t n, const char *what) {
    return u64(first) + count <= n || fail(std::string(what) + ": range out of bounds");
  }
  bool enm(u32 v, u32 count, const char *what) {
    return v < count || fail(std::string(what) + ": unknown value " + std::to_string(v));
  }
};

} // namespace

std::string validate(const Result &r) {
  Checker c{r, {}};
  c.str(r.meta.tool, "meta.tool");
  c.str(r.meta.created, "meta.created");
  c.enm(r.meta.mode, MODE_COUNT, "meta.mode");
  for (const Target &t : r.targets)
    for (Str s : {t.name, t.triple, t.cpu, t.features, t.flags, t.compiler})
      c.str(s, "target");
  for (const File &f : r.files) {
    c.str(f.path, "file.path");
    c.range(f.first_line, f.line_count, r.source_lines.size(), "file.lines");
  }
  for (Str s : r.source_lines)
    c.str(s, "source line");
  for (size_t i = 0; i < r.locs.size(); ++i) {
    const Loc &l = r.locs[i];
    c.ref(l.file, r.files.size(), "loc.file", false);
    // A call site comes before the locations inlined into it: no cycles.
    if (l.inlined_at != NONE && l.inlined_at >= i)
      c.fail("loc.inlined_at must point to an earlier location");
  }
  for (const Function &f : r.functions)
    c.str(f.name, "function.name"), c.str(f.demangled, "function.demangled");

  // Each (function, target) owns a contiguous range of lines with that
  // function and target.
  for (const FuncTarget &ft : r.func_targets) {
    c.ref(ft.function, r.functions.size(), "func_target.function", false);
    c.ref(ft.target, r.targets.size(), "func_target.target", false);
    if (c.range(ft.ir_first, ft.ir_count, r.ir_lines.size(), "func_target.ir"))
      for (u32 i = ft.ir_first; i < ft.ir_first + ft.ir_count; ++i)
        if (r.ir_lines[i].function != ft.function || r.ir_lines[i].target != ft.target)
          c.fail("func_target.ir: line " + std::to_string(i) + " belongs elsewhere");
    if (c.range(ft.mc_first, ft.mc_count, r.mc_lines.size(), "func_target.mc")) {
      Bytes sum;
      for (u32 i = ft.mc_first; i < ft.mc_first + ft.mc_count; ++i) {
        const McLine &m = r.mc_lines[i];
        if (m.function != ft.function || m.target != ft.target)
          c.fail("func_target.mc: line " + std::to_string(i) + " belongs elsewhere");
        add(sum, m);
      }
      bool same = sum.total == ft.bytes.total && sum.attributed == ft.bytes.attributed && sum.data == ft.bytes.data;
      for (u32 k = 0; k < REASON_COUNT; ++k)
        same = same && sum.by_reason[k] == ft.bytes.by_reason[k];
      if (!same)
        c.fail("func_target.bytes do not match its machine lines");
    }
  }

  for (const IrLine &l : r.ir_lines) {
    c.ref(l.target, r.targets.size(), "ir.target", false);
    c.ref(l.function, r.functions.size(), "ir.function", false);
    c.enm(l.kind, IR_KIND_COUNT, "ir.kind");
    c.enm(l.state, STATE_COUNT, "ir.state");
    c.str(l.text, "ir.text");
    c.ref(l.loc, r.locs.size(), "ir.loc");
    c.ref(l.group, r.groups.size(), "ir.group");
    c.range(l.folded_first, l.folded_count, r.folded.size(), "ir.folded");
    c.range(l.info_first, l.info_count, r.infos.size(), "ir.info");
  }
  for (u32 i : r.folded)
    c.ref(i, r.ir_lines.size(), "folded", false);
  for (const McLine &m : r.mc_lines) {
    c.ref(m.target, r.targets.size(), "mc.target", false);
    c.ref(m.function, r.functions.size(), "mc.function", false);
    c.enm(m.kind, MC_KIND_COUNT, "mc.kind");
    c.enm(m.cls, CLASS_COUNT, "mc.class");
    c.enm(m.reason, REASON_COUNT, "mc.reason");
    c.str(m.bytes, "mc.bytes");
    c.str(m.text, "mc.text");
    c.ref(m.ir, r.ir_lines.size(), "mc.ir");
    c.ref(m.group, r.groups.size(), "mc.group");
    c.range(m.info_first, m.info_count, r.infos.size(), "mc.info");
    if (m.kind == MC_CODE && (m.group == NONE) == (m.reason == REASON_NONE))
      c.fail("mc: a code line has either a group or a reason");
  }
  for (const Group &g : r.groups) {
    c.enm(g.kind, GROUP_KIND_COUNT, "group.kind");
    c.enm(g.confidence, CONF_COUNT, "group.confidence");
    c.ref(g.loc, r.locs.size(), "group.loc");
  }
  if (r.group_bytes.size() != r.groups.size() * r.targets.size())
    c.fail("group_bytes: expected groups x targets entries");
  for (const Info &i : r.infos) {
    c.str(i.label, "info.label");
    c.str(i.value, "info.value");
  }
  return c.err;
}

} // namespace isadiff
