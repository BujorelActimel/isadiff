#include "collect.h"

#include "attribute.h"

#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"

#include <ctime>
#include <map>
#include <memory>

namespace isadiff {

namespace {

// Builds the result step by step; maps keep things that are shared between
// targets (files, locations, functions) unique.
struct Collector {
  const Build &b;
  Result &r;
  std::map<std::string, u32> files;       // path -> index
  std::map<std::string, u32> locs;        // "file:line:col:inlined_at" -> index
  std::map<std::string, u32> functions;   // name -> index
  bool same_ir = false;                   // one group per (source, IR ID) across targets
  std::map<std::pair<u32, u32>, u32> shared; // (source, ID) -> group, in same-IR mode

  u32 file(const std::string &path) {
    auto [it, added] = files.try_emplace(path, u32(r.files.size()));
    if (added) {
      File f;
      f.path = r.str(path);
      f.first_line = u32(r.source_lines.size());
      if (auto buf = llvm::MemoryBuffer::getFile(path)) {
        llvm::StringRef text = (*buf)->getBuffer();
        while (!text.empty()) {
          auto [line, rest] = text.split('\n');
          r.source_lines.push_back(r.str(line.rtrim('\r')));
          text = rest;
        }
      }
      f.line_count = u32(r.source_lines.size()) - f.first_line;
      r.files.push_back(f);
    }
    return it->second;
  }

  // A side-table location (and its inlined-at chain) as a result location.
  u32 loc(const SideTable &st, int l) {
    if (l < 0)
      return NONE;
    const STLoc &sl = st.locs[size_t(l)];
    u32 call_site = loc(st, sl.inlined_at);
    const STFile &sf = st.files[sl.file];
    std::string path = llvm::sys::path::is_absolute(sf.name) || sf.dir.empty() ? sf.name : sf.dir + "/" + sf.name;
    u32 f = file(path);
    std::string key = std::to_string(f) + ":" + std::to_string(sl.line) + ":" + std::to_string(sl.col) + ":" +
                      std::to_string(call_site);
    auto [it, added] = locs.try_emplace(key, u32(r.locs.size()));
    if (added)
      r.locs.push_back({f, sl.line, sl.col, call_site});
    return it->second;
  }

  u32 function(const std::string &name) {
    auto [it, added] = functions.try_emplace(name, u32(r.functions.size()));
    if (added)
      r.functions.push_back({r.str(name)});
    return it->second;
  }

  u32 info(const char *label, const std::string &value) {
    r.infos.push_back({r.str(label), r.str(value)});
    return u32(r.infos.size() - 1);
  }

  // Adds one unit's functions: IR lines and machine lines per function.
  void unit(u32 target, u32 source, const UnitData &u) {
    // Functions of this unit by name: IR (side table) and machine (symbols).
    std::map<std::string, u32> ir_fn, mc_fn;
    for (u32 f = 0; f < u.st.functions.size(); ++f)
      ir_fn[u.st.functions[f].name] = f;
    for (u32 f = 0; f < u.machine.functions.size(); ++f)
      mc_fn[u.machine.functions[f].name] = f;
    std::vector<std::string> names; // machine order, then IR-only functions
    for (const MFunction &f : u.machine.functions)
      names.push_back(f.name);
    for (const STFunction &f : u.st.functions)
      if (!mc_fn.count(f.name))
        names.push_back(f.name);

    std::vector<IrFate> fates = ir_fates(u.st, u.attr);
    std::vector<Origin> origins = classify_origins(u);

    // IR without code in a function that calls outlined code was most likely
    // moved there: the machine outliner drops IR locations (docs/findings.md).
    std::vector<bool> calls_outlined(u.st.functions.size());
    for (const MFunction &mf : u.machine.functions)
      if (auto it = ir_fn.find(mf.name); it != ir_fn.end())
        for (u32 i = mf.first; i < mf.first + mf.count; ++i)
          if (llvm::StringRef(u.machine.insns[i].target).starts_with("OUTLINED_FUNCTION_"))
            calls_outlined[it->second] = true;
    for (u32 id = 1; id <= u.st.insts.size(); ++id)
      if (fates[id].state == STATE_ELIMINATED && calls_outlined[u.st.insts[id - 1].function] &&
          u.st.insts[id - 1].opcode != "phi" && u.st.insts[id - 1].opcode != "br" && u.st.insts[id - 1].opcode != "alloca")
        fates[id].why = "no code here: most likely moved into an OUTLINED_FUNCTION (the machine outliner drops IR locations)";

    // IR ID -> its IR line, and per-ID group (one per ID with code).
    std::vector<u32> id_line(u.st.insts.size() + 1, NONE), id_group(u.st.insts.size() + 1, NONE);
    for (u32 id = 1; id <= u.st.insts.size(); ++id)
      if (u.attr.id_bytes[id]) {
        // Same IR: one group per IR instruction, shared by all targets.
        // Otherwise one per target until cross-target matching (#22/#23).
        if (same_ir) {
          auto [it, added] = shared.try_emplace({source, id}, u32(r.groups.size()));
          id_group[id] = it->second;
          if (!added)
            continue;
        } else {
          id_group[id] = u32(r.groups.size());
        }
        u32 key = same_ir ? (source << 20) ^ id : (target << 24) ^ id; // stable between runs
        r.groups.push_back({GROUP_1_1, CONF_EXACT, key, NONE}); // kind: see set_kinds
      }

    for (const std::string &name : names) {
      FuncTarget ft;
      ft.function = function(name);
      ft.target = target;
      ft.ir_first = u32(r.ir_lines.size());
      if (auto it = ir_fn.find(name); it != ir_fn.end()) {
        const STFunction &sf = u.st.functions[it->second];
        auto line = [&](u32 kind, const std::string &text) {
          IrLine l;
          l.target = target, l.function = ft.function, l.kind = kind, l.text = r.str(text);
          r.ir_lines.push_back(l);
          return u32(r.ir_lines.size() - 1);
        };
        line(IR_FUNCTION, sf.header);
        u32 block = NONE;
        for (u32 id = 1; id <= u.st.insts.size(); ++id) {
          const STInst &in = u.st.insts[id - 1];
          if (in.function != it->second)
            continue;
          if (in.block != block)
            line(IR_BLOCK, sf.blocks[block = in.block] + ":");
          u32 l = line(IR_INST, in.text);
          IrLine &ir = r.ir_lines[l];
          ir.loc = loc(u.st, in.loc);
          ir.group = id_group[id];
          ir.state = fates[id].state;
          ir.info_first = u32(r.infos.size());
          info("id", std::to_string(id));
          if (ir.state == STATE_ELIMINATED)
            info("eliminated", fates[id].why);
          ir.info_count = u32(r.infos.size()) - ir.info_first;
          id_line[id] = l;
        }
        line(IR_END, "}");
        // Folded instructions point to the lines whose code includes them,
        // and join the group of the first.
        for (u32 id = 1; id <= u.st.insts.size(); ++id) {
          if (u.st.insts[id - 1].function != it->second || fates[id].state != STATE_FOLDED)
            continue;
          IrLine &ir = r.ir_lines[id_line[id]];
          ir.folded_first = u32(r.folded.size());
          for (u32 into : fates[id].into)
            r.folded.push_back(id_line[into]);
          ir.folded_count = u32(r.folded.size()) - ir.folded_first;
          ir.group = id_group[fates[id].into[0]];
        }
      }
      ft.ir_count = u32(r.ir_lines.size()) - ft.ir_first;

      ft.mc_first = u32(r.mc_lines.size());
      if (auto it = mc_fn.find(name); it != mc_fn.end()) {
        const MFunction &mf = u.machine.functions[it->second];
        const Section &sec = u.obj.sections[mf.section];
        McLine label;
        label.target = target, label.function = ft.function, label.kind = MC_FUNCTION, label.text = r.str(name + ":");
        r.mc_lines.push_back(label);
        for (u32 i = mf.first; i < mf.first + mf.count; ++i) {
          const MInsn &in = u.machine.insns[i];
          McLine m;
          m.addr = in.offset;
          m.target = target, m.function = ft.function;
          m.kind = in.data ? MC_DATA : MC_CODE;
          m.cls = in.cls;
          m.size = in.size;
          m.bytes = r.str(sec.data.substr(in.offset, in.size));
          m.text = r.str(text(in));
          u32 id = u.attr.ids[i];
          const Origin &o = origins[i];
          m.ir = id ? id_line[id] : NONE;
          m.group = id ? id_group[id] : NONE;
          if (m.kind == MC_CODE && (m.group == NONE || o.reason != REASON_NONE)) {
            // No IR origin, or a spill/reload that only copied a neighbour's location.
            m.group = NONE;
            m.reason = o.reason == REASON_NONE ? REASON_UNKNOWN : o.reason;
          }
          if (m.kind == MC_DATA && o.owner_id)
            m.ir = id_line[o.owner_id]; // the instruction using this pool slot or jump table
          m.info_first = u32(r.infos.size());
          if (!in.opcode_name.empty())
            info("MC", in.opcode_name);
          if (u32 mfi = u.links.fn.empty() ? NONE : u.links.fn[it->second]; mfi != NONE && u.links.inst[i] != NONE)
            info("MIR", u.mir.functions[mfi].insts[u.links.inst[i]].opcode);
          if (!o.note.empty())
            info(m.kind == MC_DATA ? "data" : REASON_NAMES[m.reason], o.note);
          m.info_count = u32(r.infos.size()) - m.info_first;
          r.mc_lines.push_back(m);
        }
      }
      ft.mc_count = u32(r.mc_lines.size()) - ft.mc_first;
      r.func_targets.push_back(ft);
    }
  }
};

// A group's kind from its machine instructions per target: 1:1, 1:n (one
// on the first target that has code, several on another), n:1, n:m.
void set_kinds(Result &r) {
  size_t nt = r.targets.size();
  std::vector<u32> count(r.groups.size() * nt);
  for (const McLine &m : r.mc_lines)
    if (m.kind == MC_CODE && m.group != NONE)
      ++count[m.group * nt + m.target];
  for (u32 g = 0; g < r.groups.size(); ++g) {
    u32 first = 0, rest = 0;
    bool seen = false;
    for (size_t t = 0; t < nt; ++t) {
      u32 c = count[g * nt + t];
      if (!c)
        continue;
      if (!seen)
        first = c, seen = true;
      else
        rest = std::max(rest, c);
    }
    if (!rest) // code on one target only: one IR instruction, first machine instructions
      r.groups[g].kind = first > 1 ? GROUP_1_N : GROUP_1_1;
    else
      r.groups[g].kind = first == 1 ? (rest == 1 ? GROUP_1_1 : GROUP_1_N) : (rest == 1 ? GROUP_N_1 : GROUP_N_M);
  }
}

} // namespace

std::string collect(const Build &b, Result &r) {
  r = Result{};
  char created[32];
  std::time_t now = std::time(nullptr);
  std::strftime(created, sizeof created, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
  r.meta = {r.str("isadiff " ISADIFF_VERSION), r.str(created), MODE_PER_TARGET_IR};

  Collector c{b, r, {}, {}, {}, b.config.mode == "same-ir", {}};
  if (c.same_ir)
    r.meta.mode = MODE_SAME_IR;
  for (u32 t = 0; t < b.config.targets.size(); ++t) {
    const TargetConfig &tc = b.config.targets[t];
    std::string flags;
    for (const std::string &f : tc.flags)
      flags += (flags.empty() ? "" : " ") + f;
    Target target;
    target.name = r.str(tc.name);
    target.flags = r.str(flags);
    target.compiler = r.str(b.clang_version);
    r.targets.push_back(target);
  }
  for (const Unit &u : b.units) {
    // UnitData is large and holds the object's memory: one at a time.
    auto d = std::make_unique<UnitData>();
    if (std::string err = load_unit(u.object, u.sidetable, *d, u.mir); !err.empty())
      return u.object + ": " + err;
    Target &t = r.targets[u.target];
    if (t.triple.len == 0) {
      t.triple = r.str(d->st.triple);
      t.cpu = r.str(d->st.functions.empty() ? "" : d->st.functions[0].cpu);
      t.features = r.str(d->st.functions.empty() ? "" : d->st.functions[0].features);
    }
    c.unit(u.target, u.source, *d);
  }
  set_kinds(r);
  compute_bytes(r);
  return validate(r);
}

} // namespace isadiff
