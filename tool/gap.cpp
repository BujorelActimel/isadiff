#include "gap.h"

#include "result.h"

#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <set>

namespace isadiff {

namespace {

void add(std::string &out, const char *fmt, ...) {
  char buf[2048];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  out += buf;
}

// "add.w r0, r1" -> "add"; "c.lw" stays (sizes are counted separately).
std::string mnemonic(std::string_view text) {
  std::string m(text.substr(0, text.find(' ')));
  for (const char *suffix : {".w", ".n"})
    if (m.size() > 2 && m.compare(m.size() - 2, 2, suffix) == 0)
      m.resize(m.size() - 2);
  return m;
}

// "%x = add nsw i32 %a, %b" -> "add"; calls name their intrinsic
// ("llvm.fshl"), other calls are "call".
std::string ir_opcode(std::string_view text) {
  if (size_t eq = text.find(" = "); eq != std::string_view::npos && text[0] == '%')
    text = text.substr(eq + 3);
  while (!text.empty() && text[0] == ' ')
    text.remove_prefix(1);
  for (std::string_view skip : {"tail ", "musttail ", "notail "})
    if (text.substr(0, skip.size()) == skip)
      text.remove_prefix(skip.size());
  std::string op(text.substr(0, text.find(' ')));
  if (op == "call") {
    size_t at = text.find('@');
    if (at != std::string_view::npos) {
      std::string_view callee = text.substr(at + 1);
      callee = callee.substr(0, callee.find('('));
      if (callee.substr(0, 5) == "llvm.") {
        // llvm.fshl.i32 -> llvm.fshl
        size_t dot = callee.find('.', 5);
        return std::string(callee.substr(0, dot));
      }
    }
  }
  return op;
}

std::string join(const std::set<std::string> &s) {
  std::string out;
  for (const std::string &x : s)
    out += (out.empty() ? "" : " ") + x;
  return out.empty() ? "-" : out;
}

struct Piece {
  u32 result = 0, group = 0, function = NONE;
  long long a = 0, b = 0; // bytes on the first and the last target
  long long function_bytes = 0; // the function's size on the last target (small = easy example)
  std::string key, loc;
};

struct Pattern {
  std::string key;
  long long a = 0, b = 0, count = 0;
  std::vector<u32> pieces; // indices into all pieces
  long long delta() const { return b - a; }
};

} // namespace

std::string gap_report(const std::vector<std::string> &paths, const GapOptions &opt, std::string &err) {
  std::string out;
  std::vector<Piece> pieces;
  std::vector<std::string> fn_names; // per piece: function name
  long long total_a = 0, total_b = 0, pieces_delta = 0, data_delta = 0;
  long long reason_a[REASON_COUNT] = {}, reason_b[REASON_COUNT] = {};
  std::string names[2];
  std::vector<Result> results(paths.size());

  for (u32 ri = 0; ri < paths.size(); ++ri) {
    auto buf = llvm::MemoryBuffer::getFile(paths[ri]);
    if (!buf) {
      err = "cannot read " + paths[ri];
      return out;
    }
    Result &r = results[ri];
    if (std::string e = read_render((*buf)->getBuffer(), r); !e.empty()) {
      err = paths[ri] + ": " + e;
      return out;
    }
    if (r.targets.size() < 2) {
      err = paths[ri] + ": needs two targets";
      return out;
    }
    u32 ta = 0, tb = u32(r.targets.size() - 1);
    std::string na(r.view(r.targets[ta].name)), nb(r.view(r.targets[tb].name));
    if (names[0].empty())
      names[0] = na, names[1] = nb;
    else if (names[0] != na || names[1] != nb) {
      err = paths[ri] + ": targets " + na + "/" + nb + ", not " + names[0] + "/" + names[1];
      return out;
    }

    // Per group: bytes and mnemonics per target, IR opcodes, function.
    size_t ng = r.groups.size();
    std::vector<long long> ga(ng), gb(ng);
    std::vector<std::set<std::string>> ma(ng), mb(ng), ops(ng);
    std::vector<u32> gfn(ng, NONE);
    for (const McLine &m : r.mc_lines) {
      if (m.kind != MC_CODE || m.group == NONE || (m.target != ta && m.target != tb))
        continue;
      (m.target == ta ? ga : gb)[m.group] += m.size;
      (m.target == ta ? ma : mb)[m.group].insert(mnemonic(r.view(m.text)));
      if (gfn[m.group] == NONE)
        gfn[m.group] = m.function;
    }
    for (const IrLine &l : r.ir_lines)
      if (l.kind == IR_INST && l.group != NONE)
        ops[l.group].insert(ir_opcode(r.view(l.text)));

    // Function sizes on the last target, for choosing small examples.
    std::vector<long long> fsize(r.functions.size());
    long long res_a = 0, res_b = 0, res_pieces = 0, res_reasons = 0, res_data = 0;
    for (const FuncTarget &ft : r.func_targets) {
      if (ft.target == tb)
        fsize[ft.function] += ft.bytes.total;
      if (ft.target != ta && ft.target != tb)
        continue;
      bool isa = ft.target == ta;
      (isa ? res_a : res_b) += ft.bytes.total;
      res_data += isa ? -(long long)ft.bytes.data : ft.bytes.data;
      for (u32 k = 1; k < REASON_COUNT; ++k) {
        (isa ? reason_a : reason_b)[k] += ft.bytes.by_reason[k];
        res_reasons += isa ? -(long long)ft.bytes.by_reason[k] : ft.bytes.by_reason[k];
      }
    }
    for (u32 g = 0; g < ng; ++g) {
      if (!ga[g] && !gb[g])
        continue;
      Piece p;
      p.result = ri, p.group = g, p.function = gfn[g], p.a = ga[g], p.b = gb[g];
      p.function_bytes = gfn[g] == NONE ? 0 : fsize[gfn[g]];
      p.key = join(ops[g]) + " | " + join(ma[g]) + " | " + join(mb[g]);
      if (r.groups[g].loc != NONE) {
        const Loc &x = r.locs[r.groups[g].loc];
        p.loc = llvm::sys::path::filename(r.view(r.files[x.file].path)).str() + ":" + std::to_string(x.line);
      }
      res_pieces += p.b - p.a;
      pieces.push_back(p);
      fn_names.push_back(gfn[g] == NONE ? "" : std::string(r.view(r.functions[gfn[g]].name)));
    }
    // The parts must add up to the difference.
    if (res_pieces + res_reasons + res_data != res_b - res_a) {
      err = paths[ri] + ": the parts (" + std::to_string(res_pieces) + " + " + std::to_string(res_reasons) + " + " +
            std::to_string(res_data) + ") do not add up to the difference " + std::to_string(res_b - res_a);
      return out;
    }
    total_a += res_a, total_b += res_b, pieces_delta += res_pieces, data_delta += res_data;
  }

  // Patterns.
  std::map<std::string, Pattern> by_key;
  for (u32 i = 0; i < pieces.size(); ++i) {
    Pattern &p = by_key[pieces[i].key];
    p.key = pieces[i].key;
    p.a += pieces[i].a, p.b += pieces[i].b, ++p.count;
    p.pieces.push_back(i);
  }
  std::vector<Pattern *> pats;
  for (auto &[k, p] : by_key)
    pats.push_back(&p);
  std::sort(pats.begin(), pats.end(), [](Pattern *x, Pattern *y) { return x->delta() > y->delta(); });

  // An example per pattern: among the pieces with the most common difference,
  // the one in the smallest function.
  auto example = [&](const Pattern &p) {
    std::map<long long, int> freq;
    for (u32 i : p.pieces)
      ++freq[pieces[i].b - pieces[i].a];
    long long common = std::max_element(freq.begin(), freq.end(), [](auto &x, auto &y) { return x.second < y.second; })->first;
    u32 best = p.pieces[0];
    for (u32 i : p.pieces)
      if (pieces[i].b - pieces[i].a == common &&
          (pieces[best].b - pieces[best].a != common || pieces[i].function_bytes < pieces[best].function_bytes))
        best = i;
    return best;
  };

  long long gap = total_b - total_a;
  add(out, "%s minus %s over %zu result(s): %lld - %lld = %+lld bytes (code and data)\n", names[1].c_str(),
      names[0].c_str(), paths.size(), total_b, total_a, gap);
  add(out, "  matched pieces          %+8lld\n", pieces_delta);
  for (u32 k = 1; k < REASON_COUNT; ++k)
    if (reason_a[k] || reason_b[k])
      add(out, "  no IR origin: %-10s%+8lld   (%s %lld, %s %lld)\n", REASON_NAMES[k], reason_b[k] - reason_a[k],
          names[0].c_str(), reason_a[k], names[1].c_str(), reason_b[k]);
  add(out, "  data                    %+8lld\n", data_delta);
  add(out, "  (the parts add up to the difference in every result)\n");

  auto list = [&](const std::string &title, auto begin, auto end, bool bigger_b) {
    add(out, "\n%s\n%8s %6s %8s %8s  %s\n", title.c_str(), "diff", "count", names[0].c_str(), names[1].c_str(),
        "IR opcodes | mnemonics on each target");
    size_t n = 0;
    for (auto it = begin; it != end && n < opt.top; ++it, ++n) {
      const Pattern &p = **it;
      if ((bigger_b && p.delta() <= 0) || (!bigger_b && p.delta() >= 0))
        break;
      const Piece &e = pieces[example(p)];
      add(out, "%+8lld %6lld %8lld %8lld  %s\n", p.delta(), p.count, p.a, p.b, p.key.c_str());
      add(out, "%34s e.g. %s %s g%u %s (%lld vs %lld B)\n", "",
          llvm::sys::path::filename(llvm::sys::path::parent_path(paths[e.result])).str().c_str(),
          fn_names[&e - pieces.data()].c_str(), e.group, e.loc.c_str(), e.a, e.b);
    }
  };
  std::string bigger = "where " + names[1] + " is bigger (patterns by total difference)";
  std::string smaller = "where " + names[0] + " is bigger";
  list(bigger, pats.begin(), pats.end(), true);
  list(smaller, pats.rbegin(), pats.rend(), false);

  if (!opt.json.empty()) {
    std::error_code ec;
    llvm::raw_fd_ostream js(opt.json, ec);
    if (ec) {
      err = "cannot write " + opt.json + ": " + ec.message();
      return out;
    }
    for (u32 i = 0; i < pieces.size(); ++i) {
      const Piece &p = pieces[i];
      llvm::json::OStream j(js);
      j.object([&] {
        j.attribute("rec", "piece");
        j.attribute("result", paths[p.result]);
        j.attribute("function", fn_names[i]);
        j.attribute("group", int64_t(p.group));
        j.attribute("loc", p.loc);
        j.attribute(names[0], p.a);
        j.attribute(names[1], p.b);
        j.attribute("diff", p.b - p.a);
        j.attribute("pattern", p.key);
      });
      js << "\n";
    }
    for (const Pattern *p : pats) {
      const Piece &e = pieces[example(*p)];
      llvm::json::OStream j(js);
      j.object([&] {
        j.attribute("rec", "pattern");
        j.attribute("pattern", p->key);
        j.attribute("count", p->count);
        j.attribute(names[0], p->a);
        j.attribute(names[1], p->b);
        j.attribute("diff", p->delta());
        j.attributeObject("example", [&] {
          j.attribute("result", paths[e.result]);
          j.attribute("function", fn_names[&e - pieces.data()]);
          j.attribute("group", int64_t(e.group));
        });
      });
      js << "\n";
    }
  }
  return out;
}

} // namespace isadiff
