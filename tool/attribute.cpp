#include "attribute.h"

#include "llvm/ADT/StringRef.h"

#include <algorithm>
#include <unordered_map>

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

namespace {

bool starts(llvm::StringRef s, llvm::StringRef prefix) { return s.starts_with(prefix); }

// A move of an immediate (a constant), as printed: li, lui, movs r0, #1, movw, mov.w r3, #-1 ...
bool moves_constant(const MInsn &in) {
  llvm::StringRef m = in.mnemonic, ops = in.operands;
  if (m == "li" || m == "c.li" || m == "lui" || m == "c.lui" || m.starts_with("movw") || m.starts_with("movt"))
    return true;
  if (ops.contains('#') || ops.contains('$')) // Arm/AArch64 "#imm", x86 "$imm"
    return true;
  llvm::StringRef last = ops.rsplit(',').second.trim();
  return !last.empty() && (last[0] == '-' || (last[0] >= '0' && last[0] <= '9'));
}

} // namespace

std::vector<Origin> classify_origins(const UnitData &u) {
  const Machine &m = u.machine;
  std::vector<Origin> out(m.insns.size());
  for (u32 fi = 0; fi < m.functions.size(); ++fi) {
    const MFunction &f = m.functions[fi];
    u32 mfi = u.links.fn.empty() ? NONE : u.links.fn[fi];
    const MirFunction *mf = mfi == NONE ? nullptr : &u.mir.functions[mfi];

    // Who uses each literal pool slot and jump table (their IR IDs).
    std::unordered_map<int, u32> const_user, table_user;
    if (mf)
      for (const MirInst &mi : mf->insts)
        if (mi.id && mi.opcode != "CONSTPOOL_ENTRY" && !starts(mi.opcode, "JUMPTABLE_")) {
          if (mi.const_index >= 0)
            const_user.try_emplace(mi.const_index, mi.id);
          if (mi.jump_table >= 0)
            table_user.try_emplace(mi.jump_table, mi.id);
        }

    for (u32 i = f.first; i < f.first + f.count; ++i) {
      const MInsn &in = m.insns[i];
      Origin &o = out[i];
      const MirInst *mi = mf && u.links.inst[i] != NONE ? &mf->insts[u.links.inst[i]] : nullptr;
      u32 id = u.attr.ids[i];
      if (in.data) {
        if (mi && mi->opcode == "CONSTPOOL_ENTRY" && const_user.count(mi->const_index))
          o.owner_id = const_user[mi->const_index], o.note = "literal pool entry";
        else if (mi && starts(mi->opcode, "JUMPTABLE_") && table_user.count(mi->jump_table))
          o.owner_id = table_user[mi->jump_table], o.note = "jump table";
        continue;
      }
      // Spills and reloads: a stack-slot access the register allocator added.
      if (mi)
        for (const MirMem &mem : mi->mem)
          if (const MirStackObject *so = stack_object(*mf, mem); so && so->spill_slot && !so->fixed &&
                                                                    !(mi->flags & (MIR_FRAME_SETUP | MIR_FRAME_DESTROY))) {
            o.reason = mem.store ? REASON_SPILL : REASON_RELOAD;
            o.note = std::string(mem.store ? "store to" : "load from") + " spill slot %stack." + std::to_string(so->id);
            if (id) { // the location was copied from a neighbour: not the IR's own code
              o.copied_id = id;
              o.note += "; location copied from IR id " + std::to_string(id);
            }
          }
      if (o.reason != REASON_NONE || id)
        continue;

      if (u.links.padding.size() > i && u.links.padding[i])
        o.reason = REASON_PADDING, o.note = "alignment added by the assembler";
      else if (starts(f.name, "OUTLINED_FUNCTION_") || starts(in.target, "OUTLINED_FUNCTION_") ||
               (mi && llvm::StringRef(mi->text).contains("@OUTLINED_FUNCTION_"))) // also both halves of auipc + jalr
        o.reason = REASON_OUTLINED, o.note = "machine outliner (it drops IR locations)";
      else if (mi && (mi->flags & MIR_FRAME_SETUP))
        o.reason = REASON_FRAME, o.note = "prologue (frame-setup)";
      else if (mi && (mi->flags & MIR_FRAME_DESTROY))
        o.reason = REASON_FRAME, o.note = "epilogue (frame-destroy)";
      else if (starts(in.target, ".LJTI") || (mi && std::any_of(mi->mem.begin(), mi->mem.end(), [](const MirMem &x) {
                                                return x.base == MEM_JUMP_TABLE;
                                              })))
        o.reason = REASON_JUMP_TABLE, o.note = "jump table address or load";
      else if (mi && std::any_of(mi->mem.begin(), mi->mem.end(), [](const MirMem &x) { return x.base == MEM_CONST_POOL; }))
        o.reason = REASON_CONST_POOL, o.note = "load from the literal pool";
      else if (in.cls == CLASS_BRANCH || in.cls == CLASS_RET || in.mnemonic == "it" ||
               llvm::StringRef(in.mnemonic).starts_with("it") && in.mnemonic.size() <= 4)
        o.reason = REASON_LAYOUT, o.note = "control flow added by code generation (block placement, if-conversion)";
      else if ((in.cls == CLASS_MOVE && moves_constant(in)) || in.mnemonic == "lui" || in.mnemonic == "c.lui")
        o.reason = REASON_CONSTANT, o.note = "constant materialized for several uses (or a phi's constant input)";
      else if (in.cls == CLASS_MOVE || starts(in.mnemonic, "cm.mv")) // cm.mvsa01 / cm.mva01s: Zcmp register pair moves
        o.reason = REASON_COPY, o.note = "register copy (calling convention, phi resolution)";
      else if (mi) // real computation whose location a pass dropped; MIR still knows the IR block
        o.reason = REASON_DROPPED,
        o.note = "IR location dropped by code generation (hoisted, sunk or merged); " +
                 (mf->blocks[mi->block].ir_block.empty()
                      ? "in machine block bb." + std::to_string(mf->blocks[mi->block].number) +
                            ", which code generation added (no IR block)"
                      : "from IR block " + mf->blocks[mi->block].ir_block);
      else
        o.reason = REASON_UNKNOWN;
    }
  }
  return out;
}

// .rodata.<function> sections of an object: its functions' jump tables.
static void function_rodata(const Object &o, UnitData &u) {
  for (const Symbol &s : o.symbols)
    if (s.type == SYM_FUNC)
      for (const Section &sec : o.sections)
        if (sec.name == ".rodata." + s.name)
          u.rodata[s.name] = sec.data.str();
}

std::string load_unit(const std::string &object, const std::string &sidetable, UnitData &u, const std::string &mir) {
  std::string err = load_object(object, u.obj);
  if (err.empty())
    function_rodata(u.obj, u);
  if (err.empty())
    err = load_sidetable(sidetable, u.st);
  if (err.empty())
    err = load_lines(u.obj, u.lines);
  if (!err.empty())
    return err;
  // The target to disassemble for: the MIR's module if there is one (in
  // same-IR mode the side table is the reference target's), else the side
  // table's. All functions of a module normally share cpu and features.
  if (!mir.empty())
    if (std::string e = load_mir(mir, u.mir); !e.empty())
      return e;
  std::string triple = u.st.triple;
  std::string cpu = u.st.functions.empty() ? "" : u.st.functions[0].cpu;
  std::string features = u.st.functions.empty() ? "" : u.st.functions[0].features;
  if (!u.mir.triple.empty())
    triple = u.mir.triple, cpu = u.mir.cpu, features = u.mir.features;
  err = make_disassembler(triple, cpu, features, u.dis);
  if (!err.empty())
    return err;
  disassemble_functions(u.obj, u.dis, u.machine);
  attribute(u.obj, u.lines, u.machine, u.st, u.attr);
  if (!mir.empty())
    link_mir(u.machine, u.attr, u.mir, u.links);
  return "";
}

std::string load_unit_linked(const std::string &image, const std::string &object, const std::string &sidetable,
                             const std::string &mir, UnitData &u) {
  u.linked = true;
  Object own; // the unit's object: which functions are its, and their sizes before linking
  std::string err = load_object(object, own);
  if (err.empty())
    function_rodata(own, u);
  if (err.empty())
    err = load_object(image, u.obj);
  if (err.empty())
    err = load_sidetable(sidetable, u.st);
  if (err.empty())
    err = load_lines(u.obj, u.lines);
  if (err.empty() && !mir.empty())
    err = load_mir(mir, u.mir);
  if (!err.empty())
    return err;
  std::string triple = u.mir.triple.empty() ? u.st.triple : u.mir.triple;
  std::string cpu = u.mir.triple.empty() ? (u.st.functions.empty() ? "" : u.st.functions[0].cpu) : u.mir.cpu;
  std::string features =
      u.mir.triple.empty() ? (u.st.functions.empty() ? "" : u.st.functions[0].features) : u.mir.features;
  if (err = make_disassembler(triple, cpu, features, u.dis); !err.empty())
    return err;

  std::unordered_map<std::string, u64> own_size; // function -> size in the object
  for (const Symbol &s : own.symbols)
    if (s.type == SYM_FUNC && s.section != NONE && s.size)
      own_size[s.name] = s.size;
  // This unit's rows name its source in the stamped file's directory.
  std::string mine = u.st.source_filename + "/isadiff-ids";
  Machine all;
  disassemble_functions(u.obj, u.dis, all);
  for (const MFunction &f : all.functions) {
    auto it = own_size.find(f.name);
    if (it == own_size.end())
      continue;
    // A static function with the same name in another unit: check the line table.
    u32 row = row_for(u.lines, f.section, f.offset);
    if (row != NONE && u.lines.rows[row].file != NONE &&
        !llvm::StringRef(u.lines.files[u.lines.rows[row].file]).ends_with(mine))
      continue;
    MFunction g = f;
    g.first = u32(u.machine.insns.size());
    for (u32 i = f.first; i < f.first + f.count; ++i) {
      MInsn in = all.insns[i];
      in.function = u32(u.machine.functions.size());
      u.machine.insns.push_back(std::move(in));
    }
    u.machine.functions.push_back(g);
    u.relaxed.push_back(int(it->second) - int(f.size));
    own_size.erase(it);
  }
  for (const auto &[name, size] : own_size)
    u.removed.push_back(name);
  std::sort(u.removed.begin(), u.removed.end());
  attribute(u.obj, u.lines, u.machine, u.st, u.attr);
  if (!mir.empty())
    link_mir(u.machine, u.attr, u.mir, u.links);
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
