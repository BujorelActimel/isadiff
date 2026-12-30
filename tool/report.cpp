#include "report.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace isadiff {

namespace {

// printf into a std::string.
void add(std::string &out, const char *fmt, ...) {
  char buf[1024];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  out += buf;
}

std::string view(const Result &r, Str s) { return std::string(r.view(s)); }

double coverage(const Bytes &b) {
  u32 code = b.total - b.data;
  return code ? 100.0 * b.attributed / code : 100.0;
}

std::string loc(const Result &r, u32 l) {
  if (l == NONE)
    return "";
  const Loc &x = r.locs[l];
  std::string path = view(r, r.files[x.file].path);
  path = path.substr(path.rfind('/') + 1);
  std::string s = path + ":" + std::to_string(x.line) + ":" + std::to_string(x.col);
  if (x.inlined_at != NONE)
    s += ", inlined at " + loc(r, x.inlined_at);
  return s;
}

} // namespace

std::string report_summary(const Result &r) {
  std::string out;
  add(out, "%-10s %8s %8s %9s  %s\n", "target", "code", "data", "coverage", "bytes without an IR origin");
  for (const Target &t : r.targets) {
    std::string reasons;
    for (u32 k = 1; k < REASON_COUNT; ++k)
      if (t.bytes.by_reason[k])
        reasons += std::string(reasons.empty() ? "" : ", ") + REASON_NAMES[k] + " " + std::to_string(t.bytes.by_reason[k]);
    add(out, "%-10s %8u %8u %8.1f%%  %s\n", view(r, t.name).c_str(), t.bytes.total - t.bytes.data, t.bytes.data,
        coverage(t.bytes), reasons.c_str());
  }

  // Bytes per function and target (-1: absent on that target).
  size_t nt = r.targets.size();

  // Linked images: bytes the linker saved per target (RISC-V relaxation), from
  // the "relaxed bytes" detail on function labels.
  {
    std::string lines;
    for (size_t t = 0; t < nt; ++t) {
      long long saved = 0;
      std::string fns;
      for (const McLine &m : r.mc_lines) {
        if (m.target != t || m.kind != MC_FUNCTION)
          continue;
        for (u32 k = m.info_first; k < m.info_first + m.info_count; ++k)
          if (r.view(r.infos[k].label) == "relaxed bytes") {
            long long n = std::atoll(view(r, r.infos[k].value).c_str());
            saved += n;
            fns += " " + view(r, m.text).substr(0, m.text.len - 1) + " " + std::to_string(n);
          }
      }
      if (saved)
        lines += "  " + view(r, r.targets[t].name) + ": " + std::to_string(saved) + " bytes (" + fns.substr(1) + ")\n";
    }
    if (!lines.empty())
      add(out, "\nlinker relaxation, bytes saved against the objects:\n%s", lines.c_str());
  }

  // Cross-target matching: IR instructions with code, and their machine
  // bytes, by the confidence of their group (target-only: no counterpart).
  if (nt > 1) {
    add(out, "\nmatching (IR instructions with code / their bytes):\n");
    for (size_t t = 0; t < nt; ++t) {
      u32 insts[CONF_COUNT + 1] = {}, bytes[CONF_COUNT + 1] = {};
      std::vector<u32> line_bytes(r.ir_lines.size());
      for (const McLine &m : r.mc_lines)
        if (m.target == t && m.kind == MC_CODE && m.group != NONE && m.ir != NONE)
          line_bytes[m.ir] += m.size;
      for (u32 i = 0; i < r.ir_lines.size(); ++i) {
        const IrLine &l = r.ir_lines[i];
        if (l.target != t || l.kind != IR_INST || (l.state != STATE_CODE && l.state != STATE_TARGET_ONLY))
          continue;
        u32 k = l.state == STATE_TARGET_ONLY ? CONF_COUNT : r.groups[l.group].confidence;
        ++insts[k], bytes[k] += line_bytes[i];
      }
      u32 all = 0, all_bytes = 0;
      for (u32 k = 0; k <= CONF_COUNT; ++k)
        all += insts[k], all_bytes += bytes[k];
      add(out, "  %-8s", view(r, r.targets[t].name).c_str());
      for (u32 k = 0; k <= CONF_COUNT; ++k)
        add(out, "  %s %u/%u (%.1f%%)", k == CONF_COUNT ? "target-only" : CONF_NAMES[k], insts[k], bytes[k],
            all_bytes ? 100.0 * bytes[k] / all_bytes : 0.0);
      add(out, "\n");
    }
  }

  // Same IR: groups are IR instructions; how many with code on the first
  // target also have code on each other target.
  if (r.meta.mode == MODE_SAME_IR && nt > 1) {
    // Per IR instruction (function, ID), not per group: a group can join
    // several instructions (e.g. one folded into another on one target).
    std::vector<std::set<std::pair<u32, std::string>>> with_code(nt);
    for (const IrLine &l : r.ir_lines) {
      if (l.kind != IR_INST || (l.state != STATE_CODE && l.state != STATE_TARGET_ONLY))
        continue;
      for (u32 k = l.info_first; k < l.info_first + l.info_count; ++k)
        if (r.view(r.infos[k].label) == "id")
          with_code[l.target].insert({l.function, view(r, r.infos[k].value)});
    }
    add(out, "\nsame IR (from %s):\n", view(r, r.targets[0].name).c_str());
    for (size_t t = 1; t < nt; ++t) {
      u32 first = u32(with_code[0].size()), both = 0, only = 0;
      for (const auto &x : with_code[t])
        (with_code[0].count(x) ? both : only) += 1;
      std::string a = view(r, r.targets[0].name), b = view(r, r.targets[t].name);
      add(out, "  %s: %u IR instructions with code, %u of them also on %s (%.1f%%)\n", a.c_str(), first, both, b.c_str(),
          first ? 100.0 * both / first : 100.0);
      add(out, "  %s: %u IR instructions with code, %u of them also on %s (%.1f%%)\n", b.c_str(), both + only, both,
          a.c_str(), both + only ? 100.0 * both / (both + only) : 100.0);
    }
  }
  std::vector<long long> bytes(r.functions.size() * nt, -1);
  for (const FuncTarget &ft : r.func_targets) {
    long long &b = bytes[ft.function * nt + ft.target];
    b = std::max(b, 0LL) + ft.bytes.total;
  }
  std::vector<u32> order(r.functions.size());
  for (u32 f = 0; f < order.size(); ++f)
    order[f] = f;
  auto delta = [&](u32 f) { // last target minus first, absent counts as 0
    return std::max(bytes[f * nt + nt - 1], 0LL) - std::max(bytes[f * nt], 0LL);
  };
  std::stable_sort(order.begin(), order.end(), [&](u32 a, u32 b) { return std::llabs(delta(a)) > std::llabs(delta(b)); });

  add(out, "\n%-32s", "function");
  for (const Target &t : r.targets)
    add(out, " %8s", view(r, t.name).c_str());
  add(out, " %8s\n", nt > 1 ? "delta" : "");
  for (u32 f : order) {
    add(out, "%-32s", view(r, r.functions[f].name).c_str());
    for (size_t t = 0; t < nt; ++t) {
      long long b = bytes[f * nt + t];
      if (b < 0)
        add(out, " %8s", "-");
      else
        add(out, " %8lld", b);
    }
    if (nt > 1)
      add(out, " %+8lld", delta(f));
    add(out, "\n");
  }
  return out;
}

std::string report_function(const Result &r, const std::string &name) {
  u32 fn = NONE;
  for (u32 f = 0; f < r.functions.size(); ++f)
    if (r.view(r.functions[f].name) == name)
      fn = f;
  if (fn == NONE)
    return "";
  std::string out;
  for (const FuncTarget &ft : r.func_targets) {
    if (ft.function != fn)
      continue;
    add(out, "== %s on %s: %u bytes (%u data), %.1f%% with an IR origin\n", name.c_str(),
        view(r, r.targets[ft.target].name).c_str(), ft.bytes.total, ft.bytes.data, coverage(ft.bytes));
    for (u32 i = ft.mc_first; i < ft.mc_first + ft.mc_count; ++i) {
      const McLine &m = r.mc_lines[i];
      if (m.kind == MC_FUNCTION)
        continue;
      add(out, "  %6llx %2u  %-34s", (unsigned long long)m.addr, m.size, view(r, m.text).c_str());
      if (m.ir != NONE) {
        const IrLine &ir = r.ir_lines[m.ir];
        add(out, "  %s", view(r, ir.text).c_str());
        if (ir.loc != NONE)
          add(out, "  (%s)", loc(r, ir.loc).c_str());
      } else {
        add(out, "  -- %s", m.kind == MC_DATA ? "data" : (std::string("no origin: ") + REASON_NAMES[m.reason]).c_str());
      }
      add(out, "\n");
    }
    // IR instructions without machine code on this target.
    bool header = false;
    for (u32 i = ft.ir_first; i < ft.ir_first + ft.ir_count; ++i) {
      const IrLine &ir = r.ir_lines[i];
      if (ir.kind != IR_INST || ir.state == STATE_CODE)
        continue;
      if (!header)
        add(out, "  IR without machine code:\n"), header = true;
      add(out, "    %-11s %s", STATE_NAMES[ir.state], view(r, ir.text).c_str());
      if (ir.loc != NONE)
        add(out, "  (%s)", loc(r, ir.loc).c_str());
      add(out, "\n");
    }
  }
  return out;
}

} // namespace isadiff
