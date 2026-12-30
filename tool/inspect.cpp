// Inspect file: JSON Lines, one self-contained record per line, for people,
// grep/jq and LLMs. Records use names and text instead of indices.
// Order: meta, targets, then per function: function, IR lines, machine lines,
// and the groups first seen in it; summary last.

#include "result.h"

#include <cstdio>

#include "llvm/Support/JSON.h"
#include "llvm/Support/raw_ostream.h"

namespace isadiff {

namespace {

struct Writer {
  const Result &r;
  std::string out;
  llvm::raw_string_ostream os{out};

  // Group index -> its IR and machine lines, in file order.
  std::vector<std::vector<u32>> group_ir, group_mc;

  llvm::StringRef s(Str x) const {
    std::string_view v = r.view(x);
    return {v.data(), v.size()};
  }

  // Writes one record: {"rec": kind, ...} and a newline.
  template <typename F> void record(const char *kind, F body) {
    llvm::json::OStream j(os);
    j.object([&] {
      j.attribute("rec", kind);
      body(j);
    });
    os << '\n';
  }

  std::string loc(u32 i) const {
    const Loc &l = r.locs[i];
    return std::string(s(r.files[l.file].path)) + ":" + std::to_string(l.line) + ":" + std::to_string(l.col);
  }

  // The source text of a location's line (trimmed), or "" if unknown.
  llvm::StringRef src_text(u32 i) const {
    const Loc &l = r.locs[i];
    const File &f = r.files[l.file];
    if (l.line == 0 || l.line > f.line_count)
      return "";
    return s(r.source_lines[f.first_line + l.line - 1]).trim();
  }

  void src(llvm::json::OStream &j, u32 l) const {
    if (l == NONE) {
      j.attribute("src", nullptr);
      return;
    }
    j.attribute("src", loc(l));
    j.attribute("src_text", src_text(l));
    if (r.locs[l].inlined_at != NONE)
      j.attributeArray("inlined_at", [&] {
        for (u32 c = r.locs[l].inlined_at; c != NONE; c = r.locs[c].inlined_at)
          j.value(loc(c));
      });
  }

  void bytes(llvm::json::OStream &j, const Bytes &b) const {
    j.attribute("total", b.total);
    j.attribute("attributed", b.attributed);
    j.attribute("data", b.data);
    u32 code = b.total - b.data;
    // Percent with one decimal (llvm::json would print 17 digits).
    char pct[16];
    snprintf(pct, sizeof pct, "%.1f", code ? 100.0 * b.attributed / code : 100.0);
    j.attributeBegin("coverage");
    j.rawValue([&](llvm::raw_ostream &o) { o << pct; });
    j.attributeEnd();
    j.attributeObject("no_origin", [&] {
      for (u32 k = 1; k < REASON_COUNT; ++k)
        if (b.by_reason[k])
          j.attribute(REASON_NAMES[k], b.by_reason[k]);
    });
  }

  void info(llvm::json::OStream &j, u32 first, u32 count) const {
    if (!count)
      return;
    j.attributeObject("info", [&] {
      for (u32 i = first; i < first + count; ++i)
        j.attribute(s(r.infos[i].label), s(r.infos[i].value));
    });
  }

  std::string group_id(u32 g) const { return g == NONE ? "" : "g" + std::to_string(g); }

  void ir_line(u32 i) {
    const IrLine &l = r.ir_lines[i];
    record("ir", [&](llvm::json::OStream &j) {
      j.attribute("target", s(r.targets[l.target].name));
      j.attribute("function", s(r.functions[l.function].name));
      j.attribute("kind", IR_KIND_NAMES[l.kind]);
      j.attribute("text", s(l.text));
      if (l.kind != IR_INST)
        return;
      j.attribute("state", STATE_NAMES[l.state]);
      if (l.group != NONE)
        j.attribute("group", group_id(l.group));
      else
        j.attribute("group", nullptr);
      src(j, l.loc);
      if (l.folded_count)
        j.attributeArray("folded_into", [&] {
          for (u32 k = l.folded_first; k < l.folded_first + l.folded_count; ++k)
            j.value(s(r.ir_lines[r.folded[k]].text));
        });
      info(j, l.info_first, l.info_count);
    });
  }

  void mc_line(u32 i) {
    const McLine &m = r.mc_lines[i];
    record("insn", [&](llvm::json::OStream &j) {
      j.attribute("target", s(r.targets[m.target].name));
      j.attribute("function", s(r.functions[m.function].name));
      j.attribute("kind", MC_KIND_NAMES[m.kind]);
      if (m.kind == MC_FUNCTION) {
        j.attribute("text", s(m.text));
        return;
      }
      char addr[24];
      snprintf(addr, sizeof addr, "0x%llx", (unsigned long long)m.addr);
      j.attribute("addr", addr);
      j.attribute("size", m.size);
      std::string hex;
      for (char c : r.view(m.bytes)) {
        static const char digits[] = "0123456789abcdef";
        hex += digits[u8(c) >> 4];
        hex += digits[u8(c) & 15];
      }
      j.attribute("bytes", hex);
      j.attribute("asm", s(m.text));
      j.attribute("class", CLASS_NAMES[m.cls]);
      if (m.group != NONE) {
        j.attribute("group", group_id(m.group));
        j.attribute("group_kind", GROUP_KIND_NAMES[r.groups[m.group].kind]);
      } else {
        j.attribute("group", nullptr);
        if (m.kind == MC_CODE)
          j.attribute("reason", REASON_NAMES[m.reason]);
      }
      if (m.ir != NONE) {
        j.attribute("ir", s(r.ir_lines[m.ir].text));
        src(j, r.ir_lines[m.ir].loc);
      } else {
        j.attribute("ir", nullptr);
        j.attribute("src", nullptr);
      }
      info(j, m.info_first, m.info_count);
    });
  }

  void group(u32 g) {
    const Group &gr = r.groups[g];
    record("group", [&](llvm::json::OStream &j) {
      j.attribute("id", group_id(g));
      j.attribute("kind", GROUP_KIND_NAMES[gr.kind]);
      j.attribute("confidence", CONF_NAMES[gr.confidence]);
      src(j, gr.loc);
      j.attributeObject("bytes", [&] {
        for (size_t t = 0; t < r.targets.size(); ++t)
          j.attribute(s(r.targets[t].name), r.group_bytes[g * r.targets.size() + t]);
      });
      // Members per target, as text.
      auto members = [&](const char *key, const std::vector<u32> &lines, auto target_of, auto text_of) {
        j.attributeObject(key, [&] {
          for (u32 t = 0; t < r.targets.size(); ++t)
            j.attributeArray(s(r.targets[t].name), [&] {
              for (u32 i : lines)
                if (target_of(i) == t)
                  j.value(text_of(i));
            });
        });
      };
      members("ir", group_ir[g], [&](u32 i) { return r.ir_lines[i].target; },
              [&](u32 i) { return s(r.ir_lines[i].text); });
      members("asm", group_mc[g], [&](u32 i) { return r.mc_lines[i].target; },
              [&](u32 i) { return s(r.mc_lines[i].text); });
    });
  }

  void run() {
    group_ir.resize(r.groups.size());
    group_mc.resize(r.groups.size());
    for (u32 i = 0; i < r.ir_lines.size(); ++i)
      if (r.ir_lines[i].group != NONE)
        group_ir[r.ir_lines[i].group].push_back(i);
    for (u32 i = 0; i < r.mc_lines.size(); ++i)
      if (r.mc_lines[i].group != NONE)
        group_mc[r.mc_lines[i].group].push_back(i);

    record("meta", [&](llvm::json::OStream &j) {
      j.attribute("format", "isadiff-inspect");
      j.attribute("version", std::to_string(FORMAT_MAJOR) + "." + std::to_string(FORMAT_MINOR));
      j.attribute("tool", s(r.meta.tool));
      j.attribute("created", s(r.meta.created));
      j.attribute("mode", MODE_NAMES[r.meta.mode]);
    });
    for (const Target &t : r.targets)
      record("target", [&](llvm::json::OStream &j) {
        j.attribute("name", s(t.name));
        j.attribute("triple", s(t.triple));
        j.attribute("cpu", s(t.cpu));
        j.attribute("features", s(t.features));
        j.attribute("flags", s(t.flags));
        j.attribute("compiler", s(t.compiler));
      });

    // func_targets grouped by function, in function order.
    std::vector<std::vector<u32>> fts(r.functions.size());
    for (u32 i = 0; i < r.func_targets.size(); ++i)
      fts[r.func_targets[i].function].push_back(i);
    std::vector<bool> group_done(r.groups.size());
    for (u32 f = 0; f < r.functions.size(); ++f) {
      record("function", [&](llvm::json::OStream &j) {
        j.attribute("name", s(r.functions[f].name));
        if (r.functions[f].demangled.len)
          j.attribute("demangled", s(r.functions[f].demangled));
        j.attributeObject("targets", [&] {
          for (u32 i : fts[f])
            j.attributeObject(s(r.targets[r.func_targets[i].target].name),
                              [&] { bytes(j, r.func_targets[i].bytes); });
        });
      });
      std::vector<u32> groups;
      auto see = [&](u32 g) {
        if (g != NONE && !group_done[g])
          group_done[g] = true, groups.push_back(g);
      };
      for (u32 i : fts[f]) {
        const FuncTarget &ft = r.func_targets[i];
        for (u32 k = ft.ir_first; k < ft.ir_first + ft.ir_count; ++k)
          ir_line(k), see(r.ir_lines[k].group);
        for (u32 k = ft.mc_first; k < ft.mc_first + ft.mc_count; ++k)
          mc_line(k), see(r.mc_lines[k].group);
      }
      for (u32 g : groups)
        group(g);
    }
    record("summary", [&](llvm::json::OStream &j) {
      j.attributeObject("targets", [&] {
        for (const Target &t : r.targets)
          j.attributeObject(s(t.name), [&] { bytes(j, t.bytes); });
      });
    });
  }
};

} // namespace

std::string write_inspect(const Result &r) {
  Writer w{r, {}};
  w.run();
  return std::move(w.out);
}

} // namespace isadiff
