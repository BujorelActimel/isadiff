#include "object.h"

#include "llvm/BinaryFormat/ELF.h"
#include "llvm/Object/ELFObjectFile.h"
#include "llvm/TargetParser/Triple.h"

#include <algorithm>

namespace isadiff {

using namespace llvm;
using namespace llvm::object;

namespace {

Arch arch_of(Triple::ArchType a) {
  switch (a) {
  case Triple::arm:
  case Triple::armeb:
  case Triple::thumb:
  case Triple::thumbeb:
    return ARCH_ARM;
  case Triple::aarch64:
  case Triple::aarch64_be:
    return ARCH_AARCH64;
  case Triple::riscv32:
  case Triple::riscv64:
    return ARCH_RISCV;
  case Triple::x86_64:
    return ARCH_X86_64;
  case Triple::x86:
    return ARCH_X86;
  default:
    return ARCH_OTHER;
  }
}

SymType type_of(u8 elf_type) {
  switch (elf_type) {
  case ELF::STT_NOTYPE:
    return SYM_NOTYPE;
  case ELF::STT_OBJECT:
    return SYM_OBJECT;
  case ELF::STT_FUNC:
    return SYM_FUNC;
  case ELF::STT_SECTION:
    return SYM_SECTION;
  case ELF::STT_FILE:
    return SYM_FILE;
  default:
    return SYM_OTHER;
  }
}

// A mapping symbol name: "$a", "$t", "$x", "$d", optionally followed by "."
// and a number (some assemblers) or, for RISC-V "$x", by an ISA string.
bool mapping_symbol(StringRef name, Arch arch, Mapping &m) {
  if (name.size() < 2 || name[0] != '$')
    return false;
  char k = name[1];
  StringRef rest = name.drop_front(2);
  if (!rest.empty() && rest[0] != '.' && !(arch == ARCH_RISCV && k == 'x'))
    return false;
  if (k == 'd') {
    m.data = true;
    return true;
  }
  if (arch == ARCH_ARM && (k == 'a' || k == 't')) {
    m.isa = k == 'a' ? "arm" : "thumb";
    return true;
  }
  if ((arch == ARCH_AARCH64 || arch == ARCH_RISCV) && k == 'x') {
    m.isa = rest.starts_with(".") ? "" : rest.str();
    return true;
  }
  return false;
}

} // namespace

std::string load_object(const std::string &path, Object &o) {
  o = Object{};
  auto bin = createBinary(path);
  if (!bin)
    return path + ": " + toString(bin.takeError());
  o.file = std::move(*bin);
  auto *elf = dyn_cast<ELFObjectFileBase>(o.file.getBinary());
  if (!elf)
    return path + ": not an ELF file";
  o.obj = elf;
  o.arch = arch_of(elf->getArch());
  o.relocatable = elf->getEType() == ELF::ET_REL;

  // Sections, indexed by their ELF index (section 0 is the null section).
  for (SectionRef s : elf->sections()) {
    u32 i = u32(s.getIndex());
    if (o.sections.size() <= i)
      o.sections.resize(i + 1);
    Section &sec = o.sections[i];
    if (auto name = s.getName())
      sec.name = name->str();
    ELFSectionRef es(s);
    sec.addr = s.getAddress(), sec.size = s.getSize();
    sec.type = es.getType(), sec.flags = es.getFlags();
    sec.code = sec.flags & ELF::SHF_EXECINSTR;
    if (sec.type != ELF::SHT_NOBITS)
      if (auto data = s.getContents())
        sec.data = *data;
  }
  o.mappings.resize(o.sections.size());
  o.relocs.resize(o.sections.size());

  // Symbols. Index 0 is ELF's null symbol, which LLVM doesn't list; keep it so
  // indices match the ELF symbol table.
  o.symbols.emplace_back();
  for (ELFSymbolRef s : elf->symbols()) {
    Symbol sym;
    if (auto name = s.getName())
      sym.name = name->str();
    sym.type = type_of(s.getELFType());
    sym.binding = s.getBinding();
    sym.size = s.getSize();
    // LLVM clears the Thumb bit from Arm function values and reports it as a flag.
    if (auto value = s.getValue())
      sym.addr = *value;
    if (auto flags = s.getFlags())
      sym.thumb = *flags & SymbolRef::SF_Thumb;
    if (auto sec = s.getSection(); sec && *sec != elf->section_end())
      sym.section = u32((*sec)->getIndex());
    Mapping m;
    if (sym.section != NONE && mapping_symbol(sym.name, o.arch, m)) {
      m.offset = o.relocatable ? sym.addr : sym.addr - o.sections[sym.section].addr;
      o.mappings[sym.section].push_back(m);
    }
    o.symbols.push_back(std::move(sym));
  }
  for (auto &m : o.mappings)
    std::stable_sort(m.begin(), m.end(), [](const Mapping &a, const Mapping &b) { return a.offset < b.offset; });

  // Relocations, grouped by the section they apply to.
  for (SectionRef rs : elf->sections()) {
    auto target = rs.getRelocatedSection();
    if (!target) {
      consumeError(target.takeError());
      continue;
    }
    if (*target == elf->section_end())
      continue;
    auto &list = o.relocs[(*target)->getIndex()];
    for (ELFRelocationRef r : rs.relocations()) {
      Reloc rel;
      rel.offset = r.getOffset();
      rel.type = u32(r.getType());
      SmallString<32> name;
      r.getTypeName(name);
      rel.type_name = name.str().str();
      symbol_iterator s = r.getSymbol();
      if (s != elf->symbol_end())
        rel.symbol = u32(s->getRawDataRefImpl().d.b); // ELF symbol table index
      if (auto addend = r.getAddend())
        rel.addend = *addend;
      else
        consumeError(addend.takeError()); // SHT_REL: addend is in the bytes
      list.push_back(std::move(rel));
    }
    std::stable_sort(list.begin(), list.end(), [](const Reloc &a, const Reloc &b) { return a.offset < b.offset; });
  }
  return "";
}

u32 find_section(const Object &o, StringRef name) {
  for (u32 i = 0; i < o.sections.size(); ++i)
    if (o.sections[i].name == name)
      return i;
  return NONE;
}

} // namespace isadiff
