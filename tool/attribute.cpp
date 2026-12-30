#include "attribute.h"

#include "llvm/ADT/StringRef.h"

#include <algorithm>

namespace isadiff {

void attribute(const Object &o, const LineTable &lt, const Machine &m, const SideTable &st, Attribution &a) {
  (void)o;
  a = Attribution{};
  u32 max = u32(st.insts.size());
  a.ids.assign(m.insns.size(), 0);
  a.id_bytes.assign(max + 1, 0);
  a.id_insns.assign(max + 1, 0);

  // Rows from another file than the plugin's mean the plugin didn't run (or
  // something else added debug info).
  std::vector<bool> foreign(lt.files.size());
  for (size_t f = 0; f < lt.files.size(); ++f)
    if (!llvm::StringRef(lt.files[f]).ends_with("isadiff-ids")) {
      foreign[f] = true;
      a.problems.push_back("line table refers to " + lt.files[f] + ", not isadiff-ids: was the plugin loaded?");
    }

  for (size_t i = 0; i < m.insns.size(); ++i) {
    const MInsn &in = m.insns[i];
    if (in.data) {
      a.data_bytes += in.size;
      continue;
    }
    a.code_bytes += in.size;
    const MFunction &f = m.functions[in.function];
    u32 row = row_for(lt, f.section, in.offset);
    u32 id = 0;
    if (row == NONE) {
      ++a.uncovered;
    } else {
      const Row &r = lt.rows[row];
      id = r.line;
      if (r.file != NONE && foreign[r.file])
        id = 0;
      if (id > max) {
        a.problems.push_back(f.name + ": line-table ID " + std::to_string(id) + " is beyond the side table's " +
                             std::to_string(max) + " instructions");
        id = 0;
      }
    }
    a.ids[i] = id;
    a.id_bytes[id] += in.size;
    ++a.id_insns[id];
    if (id)
      a.attributed_bytes += in.size;
  }
}

std::vector<IrFate> ir_fates(const SideTable &st, const Attribution &a) {
  u32 n = u32(st.insts.size());
  std::vector<IrFate> fate(n + 1);
  // Users of each ID (the instructions that have it as an operand).
  std::vector<std::vector<u32>> users(n + 1);
  for (u32 id = 1; id <= n; ++id)
    for (u32 op : st.insts[id - 1].operands)
      users[op].push_back(id);

  for (u32 id = 1; id <= n; ++id) {
    if (a.id_bytes[id])
      continue;
    // Walk users through instructions that have no code themselves, to the
    // nearest ones that have code (e.g. shift -> xor; gep -> load).
    std::vector<u32> into, stack = users[id];
    std::vector<bool> seen(n + 1);
    while (!stack.empty()) {
      u32 u = stack.back();
      stack.pop_back();
      if (seen[u])
        continue;
      seen[u] = true;
      if (st.insts[u - 1].function != st.insts[id - 1].function)
        continue;
      if (a.id_bytes[u])
        into.push_back(u);
      else if (st.insts[u - 1].opcode != "phi") // through a phi, the value just flows on
        stack.insert(stack.end(), users[u].begin(), users[u].end());
    }
    IrFate &f = fate[id];
    const std::string &op = st.insts[id - 1].opcode;
    if (!into.empty() && op != "phi" && op != "alloca") {
      std::sort(into.begin(), into.end());
      f.state = STATE_FOLDED;
      f.into = std::move(into);
      continue;
    }
    f.state = STATE_ELIMINATED;
    if (op == "phi")
      f.why = "phi: resolved by register allocation (copies may show up as code without an origin)";
    else if (op == "alloca")
      f.why = "stack object: part of the frame";
    else if (op == "br")
      f.why = "branch: falls through or was merged by block placement";
    else if (op == "ret")
      f.why = "return: merged into a tail call or the epilogue";
    else if (op == "bitcast" || op == "ptrtoint" || op == "inttoptr" || op == "trunc" || op == "zext" || op == "sext" ||
             op == "freeze")
      f.why = "cast without code";
    else if (op == "call" && llvm::StringRef(st.insts[id - 1].text).contains("@llvm.lifetime."))
      f.why = "lifetime marker";
    else if (users[id].empty())
      f.why = "unused after instruction selection";
    else
      f.why = "no code, and none of its users has code";
  }
  return fate;
}

std::string load_unit(const std::string &object, const std::string &sidetable, UnitData &u, const std::string &mir) {
  std::string err = load_object(object, u.obj);
  if (err.empty())
    err = load_sidetable(sidetable, u.st);
  if (err.empty())
    err = load_lines(u.obj, u.lines);
  if (!err.empty())
    return err;
  // All functions of a module normally share cpu and features; take the first.
  std::string cpu = u.st.functions.empty() ? "" : u.st.functions[0].cpu;
  std::string features = u.st.functions.empty() ? "" : u.st.functions[0].features;
  err = make_disassembler(u.st.triple, cpu, features, u.dis);
  if (!err.empty())
    return err;
  disassemble_functions(u.obj, u.dis, u.machine);
  attribute(u.obj, u.lines, u.machine, u.st, u.attr);
  if (!mir.empty()) {
    if (std::string e = load_mir(mir, u.mir); !e.empty())
      return e;
    link_mir(u.machine, u.attr, u.mir, u.links);
  }
  return "";
}

std::string loc_string(const SideTable &st, int loc) {
  if (loc < 0)
    return "";
  const STLoc &l = st.locs[size_t(loc)];
  return st.files[l.file].name.substr(st.files[l.file].name.rfind('/') + 1) + ":" + std::to_string(l.line) + ":" +
         std::to_string(l.col);
}

} // namespace isadiff
