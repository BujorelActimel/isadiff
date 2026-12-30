#include "report.h"

#include <algorithm>
#include <array>
#include <cctype>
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

// An instruction LLVM prints over several lines (a switch and its cases) on
// one line.
std::string one_line(const std::string &s) {
  std::string out;
  bool space = false;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\n') {
      while (i + 1 < s.size() && s[i + 1] == ' ')
        ++i;
      space = true;
      continue;
    }
    if (space && !out.empty())
      out += ' ';
    space = false;
    out += s[i];
  }
  return out;
}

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
  add(out, "  (code and data in bytes; data: constant pools and jump tables inside functions; coverage: share of\n"
           "   the code bytes that come from an IR instruction; the rest has no IR origin, for the reasons listed)\n");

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
    std::vector<std::array<u32, CONF_COUNT + 1>> insts(nt), bytes(nt);
    for (size_t t = 0; t < nt; ++t) {
      std::vector<u32> line_bytes(r.ir_lines.size());
      for (const McLine &m : r.mc_lines)
        if (m.target == t && m.kind == MC_CODE && m.group != NONE && m.ir != NONE)
          line_bytes[m.ir] += m.size;
      for (u32 i = 0; i < r.ir_lines.size(); ++i) {
        const IrLine &l = r.ir_lines[i];
        if (l.target != t || l.kind != IR_INST || (l.state != STATE_CODE && l.state != STATE_TARGET_ONLY))
          continue;
        u32 k = l.state == STATE_TARGET_ONLY ? CONF_COUNT : r.groups[l.group].confidence;
        ++insts[t][k], bytes[t][k] += line_bytes[i];
      }
    }
    // Only the kinds of match that occur on some target.
    std::vector<u32> kinds;
    for (u32 k = 0; k <= CONF_COUNT; ++k)
      for (size_t t = 0; t < nt; ++t)
        if (insts[t][k]) {
          kinds.push_back(k);
          break;
        }
    add(out, "\nmatching across targets: IR instructions with code, their machine code bytes, and the share of the bytes\n");
    for (size_t t = 0; t < nt; ++t) {
      u32 all_bytes = 0;
      for (u32 k = 0; k <= CONF_COUNT; ++k)
        all_bytes += bytes[t][k];
      add(out, "  %-8s", view(r, r.targets[t].name).c_str());
      for (u32 k : kinds)
        add(out, "  %s %u insts %u B (%.1f%%)", k == CONF_COUNT ? "target-only" : CONF_NAMES[k], insts[t][k],
            bytes[t][k], all_bytes ? 100.0 * bytes[t][k] / all_bytes : 0.0);
      add(out, "\n");
    }
    static const char *const MEANING[CONF_COUNT + 1] = {
        "exact: the same IR instruction (same-IR mode)",
        "structural: same source location and IR shape",
        "location: same source location only",
        "block: same IR block",
        "target-only: no counterpart on the other targets",
    };
    for (u32 k : kinds)
      add(out, "  (%s)\n", MEANING[k]);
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

  // One row: name, bytes per target, and (two targets or more) the last minus
  // the first, in bytes and percent.
  // The name column: as wide as the longest name, 24 to 48 characters.
  int width = 24;
  for (const Function &fn : r.functions)
    width = std::max(width, int(r.view(fn.demangled.len ? fn.demangled : fn.name).size()));
  width = std::min(width, 48);
  auto row = [&](const std::string &name, const long long *b) {
    std::string n = int(name.size()) > width ? name.substr(0, width - 2) + ".." : name;
    add(out, "%-*s", width, n.c_str());
    for (size_t t = 0; t < nt; ++t)
      b[t] < 0 ? add(out, " %8s", "-") : add(out, " %8lld", b[t]);
    if (nt > 1) {
      long long first = std::max(b[0], 0LL), last = std::max(b[nt - 1], 0LL);
      add(out, " %+8lld", last - first);
      first ? add(out, " %+7.1f%%", 100.0 * (last - first) / first) : add(out, " %8s", "");
    }
    add(out, "\n");
  };
  add(out, "\nbytes per function (code and data)\n%-*s", width, "function");
  for (const Target &t : r.targets)
    add(out, " %8s", view(r, t.name).c_str());
  if (nt > 1)
    add(out, " %8s %8s", "diff", "diff %");
  add(out, "\n");
  std::vector<long long> total(nt, 0);
  for (u32 f : order) {
    const Function &fn = r.functions[f];
    row(view(r, fn.demangled.len ? fn.demangled : fn.name), &bytes[f * nt]);
    for (size_t t = 0; t < nt; ++t)
      total[t] += std::max(bytes[f * nt + t], 0LL);
  }
  row("total", total.data());
  if (nt > 1)
    add(out, "  (diff: %s minus %s; '-': the function is not on that target)\n",
        view(r, r.targets[nt - 1].name).c_str(), view(r, r.targets[0].name).c_str());
  return out;
}

std::string report_function(const Result &r, const std::string &name) {
  u32 fn = NONE;
  for (u32 f = 0; f < r.functions.size(); ++f)
    if (r.view(r.functions[f].name) == name || (r.functions[f].demangled.len && r.view(r.functions[f].demangled) == name))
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
        add(out, "  %s", one_line(view(r, ir.text)).c_str());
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
      add(out, "    %-11s %s", STATE_NAMES[ir.state], one_line(view(r, ir.text)).c_str());
      if (ir.loc != NONE)
        add(out, "  (%s)", loc(r, ir.loc).c_str());
      add(out, "\n");
    }
  }
  return out;
}

} // namespace isadiff

namespace isadiff {

std::string similar_functions(const Result &r, const std::string &name) {
  auto lower = [](std::string s) {
    for (char &c : s)
      c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  std::string want = lower(name), list;
  u32 n = 0;
  for (const Function &f : r.functions) {
    std::string s(r.view(f.demangled.len ? f.demangled : f.name));
    if (lower(s).find(want) == std::string::npos && lower(std::string(r.view(f.name))).find(want) == std::string::npos)
      continue;
    if (n++ < 10)
      list += "\n  " + s;
  }
  if (n == 0) {
    list = "; the functions are:";
    for (u32 f = 0; f < r.functions.size() && f < 20; ++f)
      list += "\n  " + std::string(r.view(r.functions[f].demangled.len ? r.functions[f].demangled : r.functions[f].name));
    if (r.functions.size() > 20)
      list += "\n  ... (" + std::to_string(r.functions.size() - 20) + " more; isadiff report lists them all)";
    return list;
  }
  return "; did you mean:" + list + (n > 10 ? "\n  ..." : "");
}

} // namespace isadiff
