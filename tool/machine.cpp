#include "machine.h"

#include <algorithm>
#include <cstdio>

namespace isadiff {

namespace {

// Relocations that only mark something for the linker; they don't name what
// an instruction refers to.
bool marker(const std::string &type) {
  return type == "R_RISCV_RELAX" || type == "R_RISCV_ALIGN" || type == "R_ARM_V4BX" || type == "R_ARM_NONE";
}

std::string hex(u64 v) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%llx", (unsigned long long)v);
  return buf;
}

// "g", "g+0x4", ".rodata.sw+0x8"
std::string reloc_target(const Object &o, const Reloc &r) {
  std::string name = r.symbol < o.symbols.size() ? o.symbols[r.symbol].name : "";
  if (name.empty() && r.symbol < o.symbols.size() && o.symbols[r.symbol].section != NONE)
    name = o.sections[o.symbols[r.symbol].section].name; // section symbols are unnamed
  while (!name.empty() && name.back() == ' ')                // LLVM names RISC-V labels ".L0 "
    name.pop_back();
  if (r.addend > 0)
    name += "+" + hex(u64(r.addend));
  else if (r.addend < 0)
    name += "-" + hex(u64(-r.addend));
  return name;
}

// A data entry: as many bytes as fit up to 4, aligned like the assembler would.
MInsn data_entry(llvm::ArrayRef<u8> bytes, u64 offset) {
  MInsn in;
  in.data = true;
  in.size = (offset % 4 == 0 && bytes.size() >= 4) ? 4 : (offset % 2 == 0 && bytes.size() >= 2) ? 2 : 1;
  in.mnemonic = in.size == 4 ? ".word" : in.size == 2 ? ".hword" : ".byte";
  u64 v = 0;
  for (u32 i = 0; i < in.size; ++i)
    v |= u64(bytes[i]) << (8 * i);
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%0*llx", int(in.size * 2), (unsigned long long)v);
  in.operands = buf;
  return in;
}

} // namespace

std::string text(const MInsn &in) {
  std::string s = in.mnemonic;
  if (!in.operands.empty())
    s += " " + in.operands;
  if (!in.target.empty())
    s += " <" + in.target + ">";
  return s;
}

void disassemble_functions(const Object &o, const Disassembler &d, Machine &m) {
  m = Machine{};
  for (u32 i = 0; i < o.symbols.size(); ++i) {
    const Symbol &s = o.symbols[i];
    if (s.type != SYM_FUNC || s.section == NONE || s.size == 0 || !o.sections[s.section].code)
      continue;
    MFunction f;
    f.name = s.name, f.symbol = i, f.section = s.section, f.size = s.size, f.thumb = s.thumb;
    f.offset = o.relocatable ? s.addr : s.addr - o.sections[s.section].addr;
    m.functions.push_back(f);
  }
  std::sort(m.functions.begin(), m.functions.end(), [](const MFunction &a, const MFunction &b) {
    return std::tie(a.section, a.offset) < std::tie(b.section, b.offset);
  });

  for (u32 fi = 0; fi < m.functions.size(); ++fi) {
    MFunction &f = m.functions[fi];
    const Section &sec = o.sections[f.section];
    const auto &maps = o.mappings[f.section];
    const auto &relocs = o.relocs[f.section];
    f.first = u32(m.insns.size());
    if (f.offset + f.size > sec.data.size()) {
      m.problems.push_back(f.name + ": extends past the end of " + sec.name);
      continue;
    }
    auto bytes = [&](u64 from, u64 to) {
      return llvm::ArrayRef<u8>(reinterpret_cast<const u8 *>(sec.data.data()) + from, to - from);
    };
    u64 end = f.offset + f.size;
    for (u64 off = f.offset; off < end;) {
      // Code or data at `off`, and where that region ends: the next mapping symbol or the function's end.
      auto next = std::upper_bound(maps.begin(), maps.end(), off, [](u64 v, const Mapping &x) { return v < x.offset; });
      bool data = next != maps.begin() && (next - 1)->data;
      u64 region_end = next == maps.end() ? end : std::min<u64>(end, next->offset);

      MInsn in;
      if (data) {
        in = data_entry(bytes(off, region_end), off);
      } else {
        Insn dec = disassemble(d, bytes(off, region_end), sec.addr + off);
        in.size = dec.size, in.valid = dec.valid, in.cls = dec.cls;
        in.mnemonic = std::move(dec.mnemonic), in.operands = std::move(dec.operands);
        in.opcode_name = std::move(dec.opcode_name);
        if (!in.valid)
          m.problems.push_back(f.name + ": cannot decode at " + hex(off));
      }
      in.function = fi;
      in.offset = off;
      if (off + in.size > region_end)
        m.problems.push_back(f.name + ": instruction at " + hex(off) + " crosses a code/data boundary");

      // The first meaningful relocation inside the instruction names what it refers to.
      auto r = std::lower_bound(relocs.begin(), relocs.end(), off, [](const Reloc &x, u64 v) { return x.offset < v; });
      for (; r != relocs.end() && r->offset < off + in.size; ++r)
        if (!marker(r->type_name)) {
          in.reloc = u32(r - relocs.begin());
          in.target = reloc_target(o, *r);
          // A branch to a local label of the same section (RISC-V keeps these
          // as relocations for relaxation; the encoded offset is 0): print
          // the label's address, which the disassembler cannot know.
          if (r->symbol < o.symbols.size()) {
            const Symbol &s = o.symbols[r->symbol];
            size_t p = in.operands.rfind("0x");
            if (s.name.rfind(".L", 0) == 0 && s.section == f.section && p != std::string::npos) {
              in.operands = in.operands.substr(0, p) + hex(u64(int64_t(s.addr) + r->addend));
              in.target.clear();
            } else if ((in.cls == CLASS_CALL || in.cls == CLASS_BRANCH) && p != std::string::npos &&
                       in.operands.find_first_not_of("0123456789abcdefx", p) == std::string::npos) {
              // A call or jump to another symbol: its name, not the unrelocated address.
              in.operands = in.operands.substr(0, p) + in.target;
              in.target.clear();
            }
          }
          break;
        }
      off += in.size;
      m.insns.push_back(std::move(in));
    }
    f.count = u32(m.insns.size()) - f.first;

    // Every byte of the function exactly once: sizes add up to the symbol's size.
    u64 sum = 0;
    for (u32 k = f.first; k < f.first + f.count; ++k)
      sum += m.insns[k].size;
    if (sum != f.size)
      m.problems.push_back(f.name + ": instructions cover " + std::to_string(sum) + " bytes, symbol size is " +
                           std::to_string(f.size));
  }
  for (u32 i = 1; i < m.functions.size(); ++i) {
    const MFunction &a = m.functions[i - 1], &b = m.functions[i];
    if (a.section == b.section && a.offset + a.size > b.offset)
      m.problems.push_back(a.name + " overlaps " + b.name);
  }
}

} // namespace isadiff
