// Disassembly through LLVM's MC layer: text, size and properties of each
// instruction, for any LLVM target.
#pragma once

#include "result.h"

#include "llvm/ADT/ArrayRef.h"
#include "llvm/MC/MCAsmInfo.h"
#include "llvm/MC/MCContext.h"
#include "llvm/MC/MCDisassembler/MCDisassembler.h"
#include "llvm/MC/MCInstPrinter.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/MC/MCTargetOptions.h"
#include "llvm/TargetParser/Triple.h"

#include <memory>
#include <string>

namespace isadiff {

// Everything needed to decode and print one target's instructions.
struct Disassembler {
  llvm::Triple triple;
  llvm::MCTargetOptions options;
  std::unique_ptr<const llvm::MCRegisterInfo> regs;
  std::unique_ptr<const llvm::MCAsmInfo> asm_info;
  std::unique_ptr<const llvm::MCSubtargetInfo> subtarget;
  std::unique_ptr<const llvm::MCInstrInfo> instrs;
  std::unique_ptr<llvm::MCContext> ctx;
  std::unique_ptr<const llvm::MCDisassembler> decoder;
  std::unique_ptr<llvm::MCInstPrinter> printer;
  u32 min_size = 1; // advance on a decode failure: 2 for Thumb and RVC, 4 for AArch64 and plain RISC-V
};

struct Insn {
  u32 size = 0;      // bytes; on a decode failure, min_size
  bool valid = false;
  u32 opcode = 0;    // MC opcode number
  u32 cls = CLASS_OTHER;
  std::string mnemonic, operands; // e.g. "addi", "a0, a1, 0xb"
  std::string opcode_name;        // e.g. "ADDI", "C_ADD", "tADDrr"
};

// cpu and features as in the target's -mcpu / function attributes
// ("generic-rv32", "+m,+c,..."). Returns "" on success, else an error.
std::string make_disassembler(const std::string &triple, const std::string &cpu, const std::string &features,
                              Disassembler &out);

// Decodes one instruction at the start of `bytes`, which is at `addr`.
// On failure: valid = false, size = min_size (or what is left), text ".byte"/".hword".
Insn disassemble(const Disassembler &d, llvm::ArrayRef<u8> bytes, u64 addr);

} // namespace isadiff
