#include "disasm.h"

#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstrDesc.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdio>
#include <mutex>

namespace isadiff {

using namespace llvm;

namespace {

void init_targets() {
  static std::once_flag once;
  std::call_once(once, [] {
    InitializeAllTargetInfos();
    InitializeAllTargetMCs();
    InitializeAllDisassemblers();
  });
}

// Calls and returns that MC can't tell from the opcode alone, because they
// depend on the operands: RISC-V jal/jalr (call if the link register is ra),
// Zcmp cm.popret; Arm bx lr and pop/ldm that load pc. NONE: no opinion.
u32 control_flow(StringRef mnemonic, StringRef operands) {
  StringRef m = mnemonic;
  m.consume_front("c.");
  if (m == "ret" || m.starts_with("cm.popret"))
    return CLASS_RET;
  if (m == "jal" || m == "jalr" || m == "call")
    return operands.starts_with("zero,") || operands.starts_with("x0,") ? CLASS_BRANCH : CLASS_CALL;
  if (m == "j" || m == "jr" || m == "tail")
    return CLASS_BRANCH;
  if ((m == "bx" || m.starts_with("bx")) && operands == "lr")
    return CLASS_RET;
  if ((m.starts_with("pop") || m.starts_with("ldm")) && operands.contains("pc"))
    return CLASS_RET;
  if (m == "bl" || m == "blx")
    return CLASS_CALL;
  return NONE;
}

// Multiply and divide are plain ALU instructions to MC; tell them apart by name.
u32 classify(const MCInstrDesc &d, StringRef mnemonic, StringRef operands) {
  if (mnemonic == "nop" || mnemonic == "c.nop") // hints may be marked as having side effects
    return CLASS_OTHER;
  if (u32 c = control_flow(mnemonic, operands); c != NONE)
    return c;
  if (d.isReturn())
    return CLASS_RET;
  if (d.isCall())
    return CLASS_CALL;
  if (d.isBranch() || d.isIndirectBranch())
    return CLASS_BRANCH;
  if (d.mayStore())
    return CLASS_STORE;
  if (d.mayLoad())
    return CLASS_LOAD;
  if (d.isCompare())
    return CLASS_COMPARE;
  StringRef m = mnemonic;
  m.consume_front("c.");                          // RISC-V compressed: c.mul
  if (m.starts_with("s") || m.starts_with("u"))   // Arm signed/unsigned: smull, umlal, sdiv
    if (StringRef rest = m.drop_front(); rest.starts_with("mul") || rest.starts_with("ml") || rest.starts_with("div"))
      m = rest;
  auto any = [&](std::initializer_list<const char *> prefixes) {
    for (const char *p : prefixes)
      if (m.starts_with(p))
        return true;
    return false;
  };
  if (any({"mul", "mla", "mls", "madd", "msub", "imul"}))
    return CLASS_MUL;
  if (any({"div", "rem", "idiv"}))
    return CLASS_DIV;
  if (d.isMoveReg() || d.isMoveImmediate() || mnemonic == "mv" || mnemonic == "c.mv" || mnemonic == "li" ||
      mnemonic == "c.li" || mnemonic.starts_with("mov"))
    return CLASS_MOVE;
  if (mnemonic == "nop" || mnemonic == "c.nop")
    return CLASS_OTHER;
  return CLASS_ALU;
}

} // namespace

std::string make_disassembler(const std::string &triple_name, const std::string &cpu, const std::string &features,
                              Disassembler &d) {
  init_targets();
  d.triple = Triple(triple_name);
  std::string err;
  const llvm::Target *t = TargetRegistry::lookupTarget(d.triple, err);
  if (!t)
    return triple_name + ": " + err;
  d.regs.reset(t->createMCRegInfo(d.triple));
  if (!d.regs)
    return triple_name + ": no register info";
  d.asm_info.reset(t->createMCAsmInfo(*d.regs, d.triple, d.options));
  d.subtarget.reset(t->createMCSubtargetInfo(d.triple, cpu, features));
  d.instrs.reset(t->createMCInstrInfo());
  if (!d.asm_info || !d.subtarget || !d.instrs)
    return triple_name + ": incomplete target";
  d.ctx = std::make_unique<MCContext>(d.triple, *d.asm_info, *d.regs, *d.subtarget);
  d.decoder.reset(t->createMCDisassembler(*d.subtarget, *d.ctx));
  if (!d.decoder)
    return triple_name + ": no disassembler";
  d.printer.reset(t->createMCInstPrinter(d.triple, d.asm_info->getAssemblerDialect(), *d.asm_info, *d.instrs, *d.regs));
  if (!d.printer)
    return triple_name + ": no instruction printer";
  // As llvm-objdump prints them.
  d.printer->setPrintImmHex(true);
  d.printer->setPrintBranchImmAsAddress(true);

  bool compressed = d.triple.isRISCV() && (features.find("+c") != std::string::npos ||
                                           features.find("+zca") != std::string::npos);
  if (d.triple.isThumb() || compressed)
    d.min_size = 2;
  else if (d.triple.isAArch64() || d.triple.isRISCV() || d.triple.isARM())
    d.min_size = 4;
  else
    d.min_size = 1;
  return "";
}

Insn disassemble(const Disassembler &d, ArrayRef<u8> bytes, u64 addr) {
  Insn in;
  MCInst mi;
  uint64_t size = 0;
  if (!bytes.empty() && d.decoder->getInstruction(mi, size, bytes, addr, nulls()) == MCDisassembler::Success &&
      size > 0) {
    in.valid = true;
    in.size = u32(size);
    in.opcode = mi.getOpcode();
    in.opcode_name = d.instrs->getName(in.opcode).str();
    std::string text;
    raw_string_ostream os(text);
    // x86 branch targets are relative to the next instruction (as in llvm-objdump).
    d.printer->printInst(&mi, d.triple.isX86() ? addr + size : addr, "", *d.subtarget, os);
    // "\taddi\ta0, a1, 0xb": mnemonic, then operands.
    StringRef t = StringRef(text).trim();
    auto [mnemonic, operands] = t.split('\t');
    if (operands.empty())
      std::tie(mnemonic, operands) = t.split(' ');
    in.mnemonic = mnemonic.trim().str();
    in.operands = operands.trim().str();
    in.cls = classify(d.instrs->get(in.opcode), in.mnemonic, in.operands);
    return in;
  }
  // Not decodable: emit the bytes as data and move on by the minimum unit.
  in.size = u32(std::min<size_t>(d.min_size, bytes.size()));
  in.mnemonic = in.size == 2 ? ".hword" : in.size == 4 ? ".word" : ".byte";
  u64 v = 0;
  for (u32 i = 0; i < in.size; ++i)
    v |= u64(bytes[i]) << (8 * i);
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%0*llx", int(in.size * 2), (unsigned long long)v);
  in.operands = buf;
  return in;
}

} // namespace isadiff
