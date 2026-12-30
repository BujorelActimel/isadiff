#include "check.h"

#include "machine.h"
#include "sidetable.h"

#include "llvm/BinaryFormat/ELF.h"

#include <algorithm>
#include <map>

namespace isadiff {

namespace {

// The unit's command with `drop` arguments removed and the output renamed.
std::vector<std::string> variant(const Unit &u, std::initializer_list<llvm::StringRef> drop, const std::string &out) {
  std::vector<std::string> cmd;
  for (size_t i = 0; i < u.command.size(); ++i) {
    llvm::StringRef a = u.command[i];
    if (std::any_of(drop.begin(), drop.end(), [&](llvm::StringRef d) { return a == d || (d.ends_with("=") && a.starts_with(d)); }))
      continue;
    cmd.push_back(u.command[i]);
    if (a == "-o" && i + 1 < u.command.size())
      cmd.push_back(out), ++i;
  }
  return cmd;
}

// The instruction at `offset` in section `sec`, as "func+0x12: text", for
// explaining a difference. Empty if it can't be found.
std::string describe(const Object &o, const Machine &m, u32 sec, u64 offset) {
  for (const MFunction &f : m.functions) {
    if (f.section != sec || offset < f.offset || offset >= f.offset + f.size)
      continue;
    for (u32 i = f.first; i < f.first + f.count; ++i) {
      const MInsn &in = m.insns[i];
      if (offset >= in.offset && offset < in.offset + in.size) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "+0x%llx: ", (unsigned long long)(in.offset - f.offset));
        return f.name + buf + text(in);
      }
    }
  }
  (void)o;
  return "";
}

bool outlined(llvm::StringRef name) { return name.contains("OUTLINED_FUNCTION_"); }

} // namespace

Compared compare(const Object &a, const Object &b, const Disassembler *d, const std::string &la, const std::string &lb) {
  Compared c;
  std::map<std::string, u32> b_sections;
  for (u32 i = 0; i < b.sections.size(); ++i)
    if (b.sections[i].flags & llvm::ELF::SHF_ALLOC)
      b_sections[b.sections[i].name] = i;
  Machine ma, mb;
  bool disassembled = false;
  // Outlined functions are compared as a set: LLVM's machine outliner numbers
  // them in an order that can depend on debug info (seen with -g alone), so
  // the same code may be OUTLINED_FUNCTION_3 in one build and _4 in the other.
  std::vector<llvm::StringRef> outlined_a, outlined_b;
  bool renumbered = false;
  for (u32 i = 0; i < a.sections.size(); ++i) {
    const Section &sa = a.sections[i];
    if (!(sa.flags & llvm::ELF::SHF_ALLOC))
      continue;
    auto it = b_sections.find(sa.name);
    if (outlined(sa.name)) {
      outlined_a.push_back(sa.data);
      ++c.sections, c.bytes += sa.size;
      if (it != b_sections.end()) {
        renumbered |= sa.data != b.sections[it->second].data;
        outlined_b.push_back(b.sections[it->second].data);
        b_sections.erase(it);
      }
      continue;
    }
    if (it == b_sections.end()) {
      c.problems += "  section " + sa.name + " exists only " + la + "\n";
      continue;
    }
    const u32 bi = it->second;
    const Section &sb = b.sections[bi];
    b_sections.erase(it);
    ++c.sections;
    c.bytes += sa.size;
    if (sa.size == sb.size && sa.data == sb.data)
      continue;
    // The first differing byte (or the end of the shorter one).
    u64 off = 0;
    while (off < sa.data.size() && off < sb.data.size() && sa.data[off] == sb.data[off])
      ++off;
    char buf[32];
    std::snprintf(buf, sizeof buf, "0x%llx", (unsigned long long)off);
    c.problems += "  section " + sa.name + " differs at offset " + buf;
    if (sa.size != sb.size)
      c.problems += " (" + std::to_string(sa.size) + " bytes " + la + ", " + std::to_string(sb.size) + " " + lb + ")";
    c.problems += "\n";
    if (sa.code && d) {
      if (!disassembled)
        disassemble_functions(a, *d, ma), disassemble_functions(b, *d, mb), disassembled = true;
      std::string wa = describe(a, ma, i, off), wb = describe(b, mb, bi, off);
      if (!wa.empty() || !wb.empty())
        c.problems += "    " + la + ": " + wa + "\n    " + lb + ": " + wb + "\n";
    }
  }
  for (const auto &[name, index] : b_sections) {
    if (outlined(name))
      outlined_b.push_back(b.sections[index].data), renumbered = true;
    else
      c.problems += "  section " + name + " exists only " + lb + "\n";
  }
  std::sort(outlined_a.begin(), outlined_a.end());
  std::sort(outlined_b.begin(), outlined_b.end());
  if (outlined_a != outlined_b)
    c.problems += "  outlined functions differ (" + std::to_string(outlined_a.size()) + " " + la + ", " +
                  std::to_string(outlined_b.size()) + " " + lb + ")\n";
  else if (renumbered)
    c.notes += "  outlined functions are numbered differently (same code)\n";

  std::map<std::string, u64> sizes;
  for (const Symbol &s : b.symbols)
    if ((s.type == SYM_FUNC || s.type == SYM_OBJECT) && !outlined(s.name))
      sizes[s.name] = s.size;
  for (const Symbol &s : a.symbols)
    if ((s.type == SYM_FUNC || s.type == SYM_OBJECT) && !outlined(s.name)) {
      auto it = sizes.find(s.name);
      if (it == sizes.end())
        c.problems += "  symbol " + s.name + " exists only " + la + "\n";
      else if (it->second != s.size)
        c.problems += "  symbol " + s.name + ": " + std::to_string(s.size) + " bytes " + la + ", " +
                      std::to_string(it->second) + " " + lb + "\n";
    }
  return c;
}

Report check_identity(const Build &b) {
  Report r;
  std::vector<Job> jobs;
  std::vector<std::string> plain(b.units.size()), nodebug(b.units.size());
  for (size_t i = 0; i < b.units.size(); ++i) {
    const Unit &u = b.units[i];
    std::string base = u.object.substr(0, u.object.size() - 2);
    plain[i] = base + ".noplugin.o";
    nodebug[i] = base + ".nodebug.o";
    std::string what = b.config.sources[u.source] + " for target " + b.config.targets[u.target].name;
    jobs.push_back({variant(u, {"-fpass-plugin="}, plain[i]), base + ".noplugin.log", {}, what + " without the plugin"});
    jobs.push_back({variant(u, {"-fpass-plugin=", "-g"}, nodebug[i]), base + ".nodebug.log", {}, what + " without -g"});
  }
  if (std::string err = run_jobs(jobs); !err.empty()) {
    r.ok = false;
    r.text = err;
    return r;
  }

  u64 sections = 0, bytes = 0;
  std::string debug_changes;
  for (size_t i = 0; i < b.units.size(); ++i) {
    const Unit &u = b.units[i];
    std::string what = b.config.sources[u.source] + " (" + b.config.targets[u.target].name + ")";
    Object with, without, nodbg;
    std::string err = load_object(u.object, with);
    if (err.empty())
      err = load_object(plain[i], without);
    if (err.empty())
      err = load_object(nodebug[i], nodbg);
    if (!err.empty()) {
      r.ok = false;
      r.text += "error: " + err + "\n";
      continue;
    }
    // A disassembler, to name the instruction where code differs.
    SideTable st;
    Disassembler d;
    bool have_d = load_sidetable(u.sidetable, st).empty() &&
                  make_disassembler(st.triple, st.functions.empty() ? "" : st.functions[0].cpu,
                                    st.functions.empty() ? "" : st.functions[0].features, d)
                      .empty();
    Compared c = compare(with, without, have_d ? &d : nullptr, "with the plugin", "without the plugin");
    sections += c.sections, bytes += c.bytes;
    if (!c.problems.empty()) {
      // The plugin replaces the debug info before code generation; where -g
      // itself changes code (an LLVM issue), the plugin gets the code of a
      // build without -g. That is fine: it is the code that ships.
      Compared n = compare(with, nodbg, nullptr, "with the plugin", "without -g");
      if (n.problems.empty()) {
        r.text += "note " + what + ": the code with the plugin differs from the code with -g but is identical to the "
                  "code without -g (-g changes this code; see below)\n";
      } else {
        r.ok = false;
        r.text += "MISMATCH " + what + ": code differs with the pass plugin\n" + c.problems;
      }
    }
    if (!c.notes.empty())
      r.text += "note " + what + " (plugin):\n" + c.notes;
    // For information only: debug info should not change code either.
    Compared g = compare(without, nodbg, have_d ? &d : nullptr, "with -g", "without -g");
    if (!g.problems.empty())
      debug_changes += "  " + what + "\n" + g.problems;
    if (!g.notes.empty())
      r.text += "note " + what + " (-g):\n" + g.notes;
  }
  r.text += "identity: " + std::to_string(b.units.size()) + " objects, " + std::to_string(sections) + " sections, " +
            std::to_string(bytes) + " bytes " + (r.ok ? "identical with and without the plugin (or without -g)" : "checked") + "\n";
  r.text += debug_changes.empty() ? "(information) -g does not change code\n"
                                  : "(information) -g changes code, an LLVM issue worth reporting:\n" + debug_changes;
  return r;
}

Report account(const UnitData &u, const std::string &what, bool table) {
  Report r;
  const Machine &m = u.machine;
  const Attribution &a = u.attr;
  char line[256];
  if (table) {
    std::snprintf(line, sizeof line, "%s\n  %-32s %7s %10s %9s %6s %8s\n", what.c_str(), "function", "size",
                  "attributed", "no-origin", "data", "coverage");
    r.text += line;
  }
  for (const MFunction &f : m.functions) {
    u64 attributed = 0, no_origin = 0, data = 0;
    for (u32 i = f.first; i < f.first + f.count; ++i) {
      const MInsn &in = m.insns[i];
      (in.data ? data : a.ids[i] ? attributed : no_origin) += in.size;
    }
    bool ok = attributed + no_origin + data == f.size;
    u64 code = attributed + no_origin;
    if (table || !ok) {
      std::snprintf(line, sizeof line, "  %-32s %7llu %10llu %9llu %6llu %7.1f%%%s\n", f.name.c_str(),
                    (unsigned long long)f.size, (unsigned long long)attributed, (unsigned long long)no_origin,
                    (unsigned long long)data, code ? 100.0 * attributed / code : 100.0,
                    ok ? "" : "  MISMATCH: does not add up to the symbol size");
      r.text += (table ? "" : what + ": ") + std::string(line + (table ? 0 : 2));
    }
    r.ok &= ok;
  }

  // In a linked image the unit's functions are only part of the code: the
  // image as a whole is checked once (check_accounting).
  if (!u.linked) {
    Report p = check_padding(u.obj, m, u.dis, what);
    r.ok &= p.ok;
    r.text += p.text;
  }
  for (const std::string &p : m.problems)
    r.text += what + ": " + p + "\n", r.ok = false;
  for (const std::string &p : a.problems)
    r.text += what + ": " + p + "\n", r.ok = false;
  return r;
}

Report check_padding(const Object &obj, const Machine &m, const Disassembler &dis, const std::string &what) {
  Report r;
  char line[256];
  for (u32 s = 0; s < obj.sections.size(); ++s) {
    const Section &sec = obj.sections[s];
    if (!sec.code || sec.data.empty())
      continue;
    std::vector<bool> owned(sec.data.size());
    for (const MFunction &f : m.functions)
      if (f.section == s)
        for (u64 b = f.offset; b < f.offset + f.size && b < owned.size(); ++b)
          owned[b] = true;
    for (u64 b = 0; b < owned.size();) {
      if (owned[b]) {
        ++b;
        continue;
      }
      u64 end = b;
      while (end < owned.size() && !owned[end])
        ++end;
      // Padding: zero bytes or nops.
      bool padding = true;
      for (u64 p = b; p < end && padding;) {
        llvm::ArrayRef<u8> bytes(reinterpret_cast<const u8 *>(sec.data.data()) + p, end - p);
        // Zero bytes, or the linker's fill between functions (lld: 0xd4 on Arm, 0xcc on x86).
        if ((bytes[0] == 0 || bytes[0] == 0xd4 || bytes[0] == 0xcc) && (p + 1 == end || bytes[1] == bytes[0])) {
          p += std::min<u64>(2, end - p);
          continue;
        }
        Insn in = disassemble(dis, bytes, sec.addr + p);
        padding = in.valid && (in.mnemonic == "nop" || in.mnemonic == "c.nop");
        p += in.size;
      }
      if (!padding) {
        std::snprintf(line, sizeof line, "%s: %s: %llu bytes at 0x%llx belong to no function\n", what.c_str(),
                      sec.name.c_str(), (unsigned long long)(end - b), (unsigned long long)b);
        r.text += line;
        r.ok = false;
      }
      b = end;
    }
  }
  return r;
}

std::string load_build_unit(const Build &b, const Unit &u, UnitData &d) {
  if (u.target < b.images.size() && !b.images[u.target].empty())
    return load_unit_linked(b.images[u.target], u.object, u.sidetable, u.mir, d);
  return load_unit(u.object, u.sidetable, d, u.mir);
}

Report check_mir(const Build &b) {
  Report r;
  u64 linked = 0, total = 0;
  for (const Unit &u : b.units) {
    std::string what = b.config.sources[u.source] + " (" + b.config.targets[u.target].name + ")";
    UnitData d;
    if (std::string err = load_build_unit(b, u, d); !err.empty()) {
      r.ok = false;
      r.text += "error: " + what + ": " + err + "\n";
      continue;
    }
    linked += d.links.linked, total += d.links.total;
    for (const std::string &s : d.links.unlinked)
      r.text += what + ": " + s + "\n";
  }
  char line[128];
  std::snprintf(line, sizeof line, "MIR: %llu of %llu instructions linked (%.2f%%)\n", (unsigned long long)linked,
                (unsigned long long)total, total ? 100.0 * linked / total : 100.0);
  r.text += line;
  r.ok &= total == 0 || linked * 1000 >= total * 995; // at least 99.5%
  return r;
}

Report check_accounting(const Build &b, bool table) {
  Report r;
  u64 functions = 0;
  for (const Unit &u : b.units) {
    std::string what = b.config.sources[u.source] + " (" + b.config.targets[u.target].name + ")";
    UnitData d;
    if (std::string err = load_build_unit(b, u, d); !err.empty()) {
      r.ok = false;
      r.text += "error: " + what + ": " + err + "\n";
      continue;
    }
    Report one = account(d, what, table);
    r.ok &= one.ok;
    r.text += one.text;
    functions += d.machine.functions.size();
  }
  // Linked images: every byte of code outside all functions must be padding.
  for (u32 t = 0; t < b.images.size(); ++t) {
    if (b.images[t].empty())
      continue;
    UnitData d; // the image, disassembled whole, with a unit's target settings
    const Unit *first = nullptr;
    for (const Unit &u : b.units)
      if (u.target == t && !first)
        first = &u;
    if (!first || !load_unit(b.images[t], first->sidetable, d, first->mir).empty())
      continue;
    Report p = check_padding(d.obj, d.machine, d.dis, b.images[t]);
    r.ok &= p.ok;
    r.text += p.text;
  }
  r.text += "accounting: " + std::to_string(functions) + " functions in " + std::to_string(b.units.size()) +
            " objects " + (r.ok ? "add up exactly" : "have problems (see above)") + "\n";
  return r;
}

} // namespace isadiff
