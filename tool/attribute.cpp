#include "attribute.h"

#include "llvm/ADT/StringRef.h"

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

std::string load_unit(const std::string &object, const std::string &sidetable, UnitData &u) {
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
