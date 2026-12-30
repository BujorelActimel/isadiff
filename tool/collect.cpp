#include "collect.h"

#include "attribute.h"
#include "check.h"
#include "match.h"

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
  std::unordered_map<u64, u32> line_of;   // (source, target, IR ID) -> its IR line

  static u64 key(u32 source, u32 target, u32 id) { return u64(source) << 40 | u64(target) << 32 | id; }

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

    // IR ID -> its IR line. Groups are made at the end, across targets (make_groups).
    std::vector<u32> id_line(u.st.insts.size() + 1, NONE);

    for (const std::string &name : names) {
      FuncTarget ft;
      // Outlined functions are numbered per target and module: the same name
      // elsewhere is other code, so each stands alone (#64).
      std::string fname = name;
      if (llvm::StringRef(name).starts_with("OUTLINED_FUNCTION_")) {
        fname += " (" + b.config.targets[target].name;
        if (b.config.sources.size() > 1)
          fname += ", " + llvm::sys::path::stem(b.config.sources[source]).str();
        fname += ")";
      }
      ft.function = function(fname);
      if (auto d = ir_fn.find(name); d != ir_fn.end()) { // readable name, from the side table
        const std::string &dm = u.st.functions[d->second].demangled;
        if (!dm.empty() && dm != name && r.functions[ft.function].demangled.len == 0)
          r.functions[ft.function].demangled = r.str(dm);
      }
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
        u32 header = line(IR_FUNCTION, sf.header);
        if (u.linked && std::binary_search(u.removed.begin(), u.removed.end(), name)) {
          r.ir_lines[header].info_first = u32(r.infos.size());
          info("removed", "the linker dropped this function (no code in the image)");
          r.ir_lines[header].info_count = 1;
        }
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
          line_of[key(source, target, id)] = l;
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

        }
      }
      ft.ir_count = u32(r.ir_lines.size()) - ft.ir_first;

      ft.mc_first = u32(r.mc_lines.size());
      if (auto it = mc_fn.find(name); it != mc_fn.end()) {
        const MFunction &mf = u.machine.functions[it->second];
        const Section &sec = u.obj.sections[mf.section];
        McLine label;
        label.target = target, label.function = ft.function, label.kind = MC_FUNCTION, label.text = r.str(name + ":");
        // Linked image: bytes the linker saved (RISC-V relaxation), against the object.
        if (u.linked && it->second < u.relaxed.size() && u.relaxed[it->second] != 0) {
          label.info_first = u32(r.infos.size());
          info("relaxed bytes", std::to_string(u.relaxed[it->second]));
          label.info_count = 1;
        }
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
          if (m.kind == MC_CODE && (!id || o.reason != REASON_NONE)) {
            // No IR origin, or a spill/reload that only copied a neighbour's location.
            m.ir = NONE;
            m.reason = o.reason == REASON_NONE ? REASON_UNKNOWN : o.reason;
          }
          // The group comes from the IR line, at the end (make_groups).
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
        // Its jump tables in .rodata.<function> (RISC-V): data, like Thumb's inline ones (#72).
        if (auto ro = u.rodata.find(name); ro != u.rodata.end()) {
          const std::string &d = ro->second;
          u64 end = mf.count ? u.machine.insns[mf.first + mf.count - 1].offset + u.machine.insns[mf.first + mf.count - 1].size : 0;
          for (size_t off = 0; off < d.size(); off += 4) {
            u32 n = u32(std::min<size_t>(4, d.size() - off)), v = 0;
            for (u32 k = 0; k < n; ++k)
              v |= u32(u8(d[off + k])) << (8 * k);
            char word[32];
            std::snprintf(word, sizeof word, n == 4 ? ".word 0x%08x" : ".byte 0x%x", v);
            McLine m;
            m.addr = end + off; // shown after the code; really in .rodata.<function>
            m.target = target, m.function = ft.function, m.kind = MC_DATA, m.size = n;
            m.bytes = r.str(d.substr(off, n));
            m.text = r.str(word);
            m.info_first = u32(r.infos.size());
            info("data", "jump table in .rodata." + name + " (RISC-V keeps them out of the code)");
            m.info_count = 1;
            r.mc_lines.push_back(m);
          }
        }
      }
      ft.mc_count = u32(r.mc_lines.size()) - ft.mc_first;
      r.func_targets.push_back(ft);
    }
  }
};

// A group's kind from its machine instructions per target: 1:1, 1:n (one
// on the first target that has code, several on another), n:1, n:m.
// The groups (#23): connected IR lines, linked by folding (a folded
// instruction belongs with the code it was folded into) and by cross-target
// matching (#22). Every component with machine code is a group; machine
// lines join the group of their IR line. A group's confidence is its weakest
// link; its colour key is stable between runs (from its smallest
// (source, target, ID)).
void make_groups(Result &r, const std::unordered_map<u64, u32> &line_of, const std::vector<std::vector<IrPair>> &pairs) {
  size_t n = r.ir_lines.size();
  std::vector<u32> parent(n), conf(n, CONF_EXACT);
  for (u32 i = 0; i < n; ++i)
    parent[i] = i;
  auto find = [&](u32 x) {
    while (parent[x] != x)
      x = parent[x] = parent[parent[x]];
    return x;
  };
  auto unite = [&](u32 a, u32 b, u32 c) {
    a = find(a), b = find(b);
    if (a != b)
      parent[b] = a;
    conf[a] = std::max({conf[a], conf[b], c});
  };
  for (u32 i = 0; i < n; ++i)
    for (u32 k = r.ir_lines[i].folded_first; k < r.ir_lines[i].folded_first + r.ir_lines[i].folded_count; ++k)
      unite(i, r.folded[k], CONF_EXACT);
  for (u32 s = 0; s < pairs.size(); ++s)
    for (const IrPair &p : pairs[s]) {
      auto a = line_of.find(Collector::key(s, p.ta, p.ida)), b = line_of.find(Collector::key(s, p.tb, p.idb));
      if (a != line_of.end() && b != line_of.end())
        unite(a->second, b->second, p.confidence);
    }

  // The smallest (source, target, ID) of each component, for the colour key.
  std::vector<u64> smallest(n, ~u64(0));
  for (const auto &[k, line] : line_of)
    smallest[find(line)] = std::min(smallest[find(line)], k);
  std::vector<u32> group(n, NONE);
  for (u32 i = 0; i < n; ++i) {
    const IrLine &l = r.ir_lines[i];
    if (l.kind != IR_INST || l.state != STATE_CODE || group[find(i)] != NONE)
      continue;
    u32 root = find(i);
    u64 h = smallest[root] * 0x9E3779B97F4A7C15ull; // spread neighbouring keys apart
    group[root] = u32(r.groups.size());
    r.groups.push_back({GROUP_1_1, conf[root], u32(h >> 32), NONE});
  }
  // Which targets each group's IR lines are on, to mark target-only code.
  std::vector<u64> targets(r.groups.size());
  for (u32 i = 0; i < n; ++i) {
    IrLine &l = r.ir_lines[i];
    if (l.kind != IR_INST)
      continue;
    l.group = group[find(i)];
    if (l.group != NONE) {
      targets[l.group] |= u64(1) << (l.target & 63);
      if (r.groups[l.group].loc == NONE)
        r.groups[l.group].loc = l.loc;
    }
  }
  for (McLine &m : r.mc_lines)
    if (m.kind == MC_CODE && m.reason == REASON_NONE && m.ir != NONE)
      m.group = r.ir_lines[m.ir].group;
  // IR with code that matches nothing on the other targets.
  if (r.targets.size() > 1)
    for (IrLine &l : r.ir_lines)
      if (l.kind == IR_INST && l.state == STATE_CODE && l.group != NONE && __builtin_popcountll(targets[l.group]) == 1)
        l.state = STATE_TARGET_ONLY;
}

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

  Collector c{b, r, {}, {}, {}, {}};
  bool same_ir = b.config.mode == "same-ir";
  if (same_ir)
    r.meta.mode = MODE_SAME_IR;

  // Level 2 first (#22): match each source's IR across targets, from the side tables.
  std::vector<std::vector<IrPair>> pairs(b.config.sources.size());
  for (u32 s = 0; s < b.config.sources.size(); ++s) {
    std::vector<SideTable> tables(b.config.targets.size());
    std::vector<const SideTable *> ptrs(b.config.targets.size(), nullptr);
    for (const Unit &u : b.units)
      if (u.source == s && load_sidetable(u.sidetable, tables[u.target]).empty())
        ptrs[u.target] = &tables[u.target];
    pairs[s] = match_ir(ptrs, same_ir);
  }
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
    if (std::string err = load_build_unit(b, u, *d); !err.empty())
      return u.object + ": " + err;
    Target &t = r.targets[u.target];
    if (t.triple.len == 0) {
      t.triple = r.str(d->mir.triple.empty() ? d->st.triple : d->mir.triple); // same IR: the side table is the reference's
      t.cpu = r.str(!d->mir.triple.empty() ? d->mir.cpu : d->st.functions.empty() ? "" : d->st.functions[0].cpu);
      t.features = r.str(!d->mir.triple.empty() ? d->mir.features : d->st.functions.empty() ? "" : d->st.functions[0].features);
    }
    c.unit(u.target, u.source, *d);
  }
  make_groups(r, c.line_of, pairs);
  set_kinds(r);
  compute_bytes(r);
  return validate(r);
}

} // namespace isadiff
