#include "match.h"

#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSet.h"

#include <algorithm>
#include <map>
#include <string>
#include <unordered_map>

namespace isadiff {

using llvm::StringRef;

namespace {

// What the alignment compares, per IR instruction.
struct Shape {
  std::string opcode, name, base_name, detail, type;
};

// "%add5 = add nsw i32 %b, %a" -> name "add5", base "add", type "i32";
// detail: an icmp/fcmp predicate or a callee.
Shape shape(const STInst &in) {
  Shape s;
  s.opcode = in.opcode;
  StringRef t = in.text;
  if (t.starts_with("%")) {
    auto [lhs, rhs] = t.split(" = ");
    StringRef name = lhs.drop_front();
    bool numbered = !name.empty() && name.find_first_not_of("0123456789") == StringRef::npos;
    if (!numbered) {
      s.name = name.str();
      s.base_name = name.rtrim("0123456789").rtrim('.').str();
    }
    t = rhs;
  }
  static const llvm::StringSet<> skip = {"tail", "musttail", "notail", "nsw", "nuw", "exact", "disjoint", "nneg",
                                        "samesign", "fast", "nnan", "ninf", "nsz", "arcp", "contract", "afn",
                                        "reassoc", "inbounds", "nusw", "volatile", "atomic"};
  bool after_opcode = false;
  for (StringRef rest = t; !rest.empty();) {
    auto [w, next] = rest.split(' ');
    rest = next;
    if (!after_opcode) {
      after_opcode = w == s.opcode || (s.opcode == "call" && w == "call");
      continue;
    }
    if (skip.contains(w))
      continue;
    if ((s.opcode == "icmp" || s.opcode == "fcmp") && s.detail.empty()) {
      s.detail = w.str();
      continue;
    }
    s.type = w.rtrim(',').str();
    break;
  }
  if (s.opcode == "call" || s.opcode == "invoke")
    if (size_t at = t.find('@'); at != StringRef::npos)
      s.detail = t.substr(at).take_until([](char c) { return c == '('; }).str();
  return s;
}

// How well two instructions correspond; 0: not alignable.
int score(const Shape &a, const Shape &b) {
  if (a.opcode != b.opcode)
    return 0;
  int s = 3;
  if (!a.detail.empty() && a.detail == b.detail)
    s += 2;
  if (!a.name.empty() && a.name == b.name)
    s += 2;
  else if (!a.base_name.empty() && a.base_name == b.base_name)
    s += 1;
  if (a.type == b.type)
    s += 1;
  return s;
}

// Weighted alignment that keeps order (gaps are free): the pairs (i, j) of
// a and b with the largest total score.
std::vector<std::pair<u32, u32>> align(const std::vector<Shape> &a, const std::vector<Shape> &b) {
  size_t n = a.size(), m = b.size();
  std::vector<int> dp((n + 1) * (m + 1), 0);
  auto at = [&](size_t i, size_t j) -> int & { return dp[i * (m + 1) + j]; };
  for (size_t i = 1; i <= n; ++i)
    for (size_t j = 1; j <= m; ++j) {
      int best = std::max(at(i - 1, j), at(i, j - 1));
      if (int s = score(a[i - 1], b[j - 1]))
        best = std::max(best, at(i - 1, j - 1) + s);
      at(i, j) = best;
    }
  std::vector<std::pair<u32, u32>> pairs;
  for (size_t i = n, j = m; i > 0 && j > 0;) {
    int s = score(a[i - 1], b[j - 1]);
    if (s && at(i, j) == at(i - 1, j - 1) + s)
      pairs.push_back({u32(i - 1), u32(j - 1)}), --i, --j;
    else if (at(i, j) == at(i - 1, j))
      --i;
    else
      --j;
  }
  std::reverse(pairs.begin(), pairs.end());
  return pairs;
}

// "dir/file:line:col@<call site key>": where an instruction comes from in
// the source, including where it was inlined.
std::string loc_key(const SideTable &t, int loc, std::unordered_map<int, std::string> &cache) {
  if (loc < 0)
    return "";
  if (auto it = cache.find(loc); it != cache.end())
    return it->second;
  const STLoc &l = t.locs[size_t(loc)];
  const STFile &f = t.files[l.file];
  std::string key = f.dir + "/" + f.name + ":" + std::to_string(l.line) + ":" + std::to_string(l.col);
  if (l.inlined_at >= 0)
    key += "@" + loc_key(t, l.inlined_at, cache);
  return cache[loc] = key;
}

// Matches target b's functions against target a's.
void match_pair(const SideTable &A, const SideTable &B, u32 ta, u32 tb, std::vector<IrPair> &out) {
  std::unordered_map<std::string, u32> b_fn;
  for (u32 f = 0; f < B.functions.size(); ++f)
    b_fn[B.functions[f].name] = f;
  // Instruction IDs per function, in order.
  auto by_function = [](const SideTable &t) {
    std::vector<std::vector<u32>> v(t.functions.size());
    for (u32 id = 1; id <= t.insts.size(); ++id)
      v[t.insts[id - 1].function].push_back(id);
    return v;
  };
  auto fa = by_function(A), fb = by_function(B);
  std::unordered_map<int, std::string> cache_a, cache_b;

  for (u32 f = 0; f < A.functions.size(); ++f) {
    auto it = b_fn.find(A.functions[f].name);
    if (it == b_fn.end())
      continue; // only on target a
    // Instructions by source location (or, without one, by block name).
    std::map<std::string, std::pair<std::vector<u32>, std::vector<u32>>> groups;
    for (u32 id : fa[f]) {
      const STInst &in = A.insts[id - 1];
      std::string key = in.loc >= 0 ? loc_key(A, in.loc, cache_a) : "block:" + A.functions[f].blocks[in.block];
      groups[key].first.push_back(id);
    }
    for (u32 id : fb[it->second]) {
      const STInst &in = B.insts[id - 1];
      std::string key =
          in.loc >= 0 ? loc_key(B, in.loc, cache_b) : "block:" + B.functions[it->second].blocks[in.block];
      groups[key].second.push_back(id);
    }
    for (auto &[key, g] : groups) {
      auto &[ids_a, ids_b] = g;
      if (ids_a.empty() || ids_b.empty())
        continue;
      bool block = StringRef(key).starts_with("block:");
      std::vector<Shape> sa, sb;
      for (u32 id : ids_a)
        sa.push_back(shape(A.insts[id - 1]));
      for (u32 id : ids_b)
        sb.push_back(shape(B.insts[id - 1]));
      std::vector<bool> used_a(ids_a.size()), used_b(ids_b.size());
      for (auto [i, j] : align(sa, sb)) {
        out.push_back({ta, ids_a[i], tb, ids_b[j], u32(block ? CONF_BLOCK : CONF_STRUCTURAL)});
        used_a[i] = used_b[j] = true;
      }
      if (block)
        continue; // without a source location, only aligned instructions match
      // What's left on both sides of one source location corresponds as a whole.
      std::vector<u32> left_a, left_b;
      for (size_t i = 0; i < ids_a.size(); ++i)
        if (!used_a[i])
          left_a.push_back(ids_a[i]);
      for (size_t j = 0; j < ids_b.size(); ++j)
        if (!used_b[j])
          left_b.push_back(ids_b[j]);
      if (left_a.empty() || left_b.empty())
        continue;
      for (u32 id : left_a)
        out.push_back({ta, id, tb, left_b[0], CONF_LOCATION});
      for (size_t j = 1; j < left_b.size(); ++j)
        out.push_back({ta, left_a[0], tb, left_b[j], CONF_LOCATION});
    }
  }
}

} // namespace

std::vector<IrPair> match_ir(const std::vector<const SideTable *> &tables, bool same_ir) {
  std::vector<IrPair> out;
  u32 ref = 0;
  while (ref < tables.size() && !tables[ref])
    ++ref;
  for (u32 t = ref + 1; t < tables.size(); ++t) {
    if (!tables[t])
      continue;
    if (same_ir) {
      for (u32 id = 1; id <= tables[ref]->insts.size() && id <= tables[t]->insts.size(); ++id)
        out.push_back({ref, id, t, id, CONF_EXACT});
      continue;
    }
    match_pair(*tables[ref], *tables[t], ref, t, out);
  }
  return out;
}

} // namespace isadiff
