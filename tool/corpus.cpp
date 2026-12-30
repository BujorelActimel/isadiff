#include "corpus.h"

#include "llvm/ADT/SmallString.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"

#include <algorithm>

namespace isadiff {

namespace json = llvm::json;

std::string ir_opcode(llvm::StringRef text) {
  if (text.starts_with("%")) // "%x = opcode ..."
    text = text.split(" = ").second;
  auto [word, rest] = text.split(' ');
  if (word == "tail" || word == "musttail" || word == "notail")
    word = rest.split(' ').first;
  return word.str();
}

namespace {

// One check of an expectation file.
struct Check {
  std::string function, target = "*", ir_opcode, expect, pending;
  int src_line = -1, count = -1, data_bytes = -1;
  bool inlined = false, has_inlined = false;
  std::vector<std::string> mnemonics, mnemonics_include, no_origin_reasons;
  bool has_mnemonics = false, has_include = false, has_reasons = false;
};

bool parse_check(const json::Object &o, const std::string &function, Check &c, std::string &err) {
  c.function = o.getString("function").value_or(function).str();
  c.target = o.getString("target").value_or("*").str();
  c.ir_opcode = o.getString("ir_opcode").value_or("").str();
  c.expect = o.getString("expect").value_or("").str();
  c.pending = o.getString("pending").value_or("").str();
  c.src_line = int(o.getInteger("src_line").value_or(-1));
  c.count = int(o.getInteger("count").value_or(-1));
  c.data_bytes = int(o.getInteger("data_bytes").value_or(-1));
  if (auto b = o.getBoolean("inlined"))
    c.inlined = *b, c.has_inlined = true;
  auto strings = [&](const char *key, std::vector<std::string> &out, bool &has) {
    if (const json::Array *a = o.getArray(key)) {
      has = true;
      for (const json::Value &v : *a)
        if (auto s = v.getAsString())
          out.push_back(s->str());
    }
  };
  strings("expect_mnemonics", c.mnemonics, c.has_mnemonics);
  strings("expect_mnemonics_include", c.mnemonics_include, c.has_include);
  strings("no_origin_reasons_subset", c.no_origin_reasons, c.has_reasons);
  if (c.function.empty())
    err = "a check names no function";
  return err.empty();
}

std::string first_word(llvm::StringRef s) { return s.split(' ').first.str(); }

std::string join(const std::vector<std::string> &v) {
  std::string s;
  for (const std::string &x : v)
    s += (s.empty() ? "" : " ") + x;
  return "[" + s + "]";
}

// Evaluates one check on one target. Returns "" if it holds, else why not.
std::string evaluate(const Result &r, const Check &c, u32 target) {
  // The function on this target: by name, or an outlined function by its
  // name without the " (target, module)" that keeps it apart (#64).
  const FuncTarget *ft = nullptr;
  for (const FuncTarget &x : r.func_targets) {
    llvm::StringRef name = r.view(r.functions[x.function].name);
    if (x.target == target && (name == c.function || (name.starts_with(c.function + " (") && name.starts_with("OUTLINED_FUNCTION_"))))
      ft = &x;
  }
  if (!ft)
    return "no function " + c.function;

  if (c.data_bytes >= 0 && ft->bytes.data != u32(c.data_bytes))
    return "data bytes: expected " + std::to_string(c.data_bytes) + ", got " + std::to_string(ft->bytes.data);
  if (c.has_reasons)
    for (u32 i = ft->mc_first; i < ft->mc_first + ft->mc_count; ++i) {
      const McLine &m = r.mc_lines[i];
      if (m.kind != MC_CODE || m.group != NONE)
        continue;
      bool allowed = false;
      for (const std::string &reason : c.no_origin_reasons)
        allowed |= reason == REASON_NAMES[m.reason];
      if (!allowed)
        return "no-origin reason " + std::string(REASON_NAMES[m.reason]) + " for '" + std::string(r.view(m.text)) +
               "' is not in " + join(c.no_origin_reasons);
    }
  if (c.src_line < 0 && c.ir_opcode.empty())
    return "";

  // The IR instructions the check is about.
  std::vector<u32> ir;
  for (u32 i = ft->ir_first; i < ft->ir_first + ft->ir_count; ++i) {
    const IrLine &l = r.ir_lines[i];
    if (l.kind != IR_INST)
      continue;
    if (c.src_line >= 0 && (l.loc == NONE || r.locs[l.loc].line != u32(c.src_line)))
      continue;
    if (!c.ir_opcode.empty() && ir_opcode(r.view(l.text)) != c.ir_opcode)
      continue;
    if (c.has_inlined && (l.loc != NONE && r.locs[l.loc].inlined_at != NONE) != c.inlined)
      continue;
    ir.push_back(i);
  }
  std::string what = c.ir_opcode.empty() ? "IR" : c.ir_opcode;
  if (c.src_line >= 0)
    what += " at line " + std::to_string(c.src_line);
  if (ir.empty())
    return "no " + what;
  if (c.count >= 0 && ir.size() != size_t(c.count))
    return what + ": expected " + std::to_string(c.count) + " instructions, got " + std::to_string(ir.size());
  if (!c.expect.empty())
    for (u32 i : ir)
      if (c.expect != STATE_NAMES[r.ir_lines[i].state])
        return what + ": expected " + c.expect + ", got " + STATE_NAMES[r.ir_lines[i].state];

  // Their machine instructions, in address order.
  std::vector<std::string> got;
  for (u32 i = ft->mc_first; i < ft->mc_first + ft->mc_count; ++i) {
    const McLine &m = r.mc_lines[i];
    if (m.kind != MC_CODE) // data entries point to their user, but aren't its code
      continue;
    for (u32 l : ir)
      if (m.ir == l)
        got.push_back(first_word(r.view(m.text)));
  }
  if (c.has_mnemonics && got != c.mnemonics)
    return what + ": expected " + join(c.mnemonics) + ", got " + join(got);
  for (const std::string &m : c.mnemonics_include)
    if (std::find(got.begin(), got.end(), m) == got.end())
      return what + ": expected " + m + " among " + join(got);
  return "";
}

} // namespace

Report run_corpus(const Build &b, const Result &r) {
  Report rep;
  std::string table, details;
  char line[256];
  std::snprintf(line, sizeof line, "%-16s", "pattern");
  table += line;
  for (const TargetConfig &t : b.config.targets) {
    std::snprintf(line, sizeof line, " %-8s", t.name.c_str());
    table += line;
  }
  table += "\n";
  int passed = 0, failed = 0, pending = 0;

  for (const std::string &src : b.config.sources) {
    llvm::SmallString<256> file(b.config.dir);
    llvm::sys::path::append(file, src);
    llvm::sys::path::replace_extension(file, ".expect.json");
    std::string stem = llvm::sys::path::stem(src).str();
    std::snprintf(line, sizeof line, "%-16s", stem.c_str());
    table += line;

    std::vector<Check> checks;
    std::string err;
    auto buf = llvm::MemoryBuffer::getFile(file);
    if (!buf) {
      err = "missing " + std::string(file);
    } else if (auto v = json::parse((*buf)->getBuffer())) {
      const json::Object *o = v->getAsObject();
      std::string function = o ? o->getString("function").value_or("").str() : "";
      if (const json::Array *a = o ? o->getArray("checks") : nullptr)
        for (const json::Value &cv : *a) {
          Check c;
          if (const json::Object *co = cv.getAsObject(); co && parse_check(*co, function, c, err))
            checks.push_back(c);
        }
      else
        err = "no checks";
    } else {
      err = llvm::toString(v.takeError());
    }

    for (u32 t = 0; t < b.config.targets.size(); ++t) {
      const std::string &tname = b.config.targets[t].name;
      int ok = 0, bad = 0, pend = 0;
      if (!err.empty()) {
        ++bad;
        details += stem + ": " + err + "\n";
      }
      for (const Check &c : checks) {
        if (c.target != "*" && c.target != tname)
          continue;
        std::string why = evaluate(r, c, t);
        if (!c.pending.empty()) {
          ++pend;
          if (why.empty())
            details += stem + " (" + tname + "): pending check (" + c.pending + ") passes now; remove \"pending\"\n";
        } else if (why.empty()) {
          ++ok;
        } else {
          ++bad;
          details += stem + " (" + tname + "): " + why + "\n";
        }
      }
      passed += ok, failed += bad, pending += pend;
      std::string cell = bad ? "FAIL" : "ok";
      if (pend)
        cell += "+" + std::to_string(pend) + "p";
      std::snprintf(line, sizeof line, " %-8s", cell.c_str());
      table += line;
    }
    table += "\n";
  }
  rep.ok = failed == 0;
  rep.text = table + details + std::to_string(passed) + " checks passed, " + std::to_string(failed) + " failed, " +
             std::to_string(pending) + " pending\n";
  return rep;
}

} // namespace isadiff
