// isadiff pass plugin. After optimization, it gives every IR instruction a
// unique ID (1, 2, ... in module order; 0 means "no origin") and makes that ID
// the instruction's debug line. Code generation then carries the ID to every
// machine instruction, and the DWARF line table maps machine addresses to IDs.
//
// Before replacing the debug locations, it writes a side table (JSON) with
// what the IDs replace: the real source location, the IR text, the block, and
// the operand IDs. See docs/sidetable.md.
//
// Load with clang -fpass-plugin=libisadiff.dylib (runs at OptimizerLast), or
// opt -load-pass-plugin=libisadiff.dylib -passes=isadiff-stamp.
// Side table path: $ISADIFF_SIDETABLE, or opt's -isadiff-sidetable=<path>.

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/BinaryFormat/Dwarf.h"
#include "llvm/Demangle/Demangle.h"
#include "llvm/IR/DIBuilder.h"
#include "llvm/IR/DebugInfo.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/MDBuilder.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/ModuleSlotTracker.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdlib>
#include <string>
#include <vector>

using namespace llvm;

static cl::opt<std::string> SideTablePath("isadiff-sidetable", cl::desc("Write the isadiff side table to this file"));

namespace {

// Removes metadata attachments (", !dbg !12", " !dbg !9", ", !tbaa !{...}")
// from printed IR. They change between runs and mean nothing to a reader.
std::string strip_metadata(StringRef s) {
  std::string out;
  size_t i = 0;
  while (i < s.size()) {
    // An attachment: [","] " !" name " !" (number | "{...}")
    size_t start = i;
    size_t j = i;
    if (s[j] == ',')
      ++j;
    if (j + 2 < s.size() && s[j] == ' ' && s[j + 1] == '!' && (isAlpha(s[j + 2]) || s[j + 2] == '_')) {
      size_t k = j + 2;
      while (k < s.size() && (isAlnum(s[k]) || s[k] == '_' || s[k] == '.'))
        ++k;
      if (k + 1 < s.size() && s[k] == ' ' && s[k + 1] == '!') {
        k += 2;
        if (k < s.size() && s[k] == '{') {
          while (k < s.size() && s[k] != '}')
            ++k;
          ++k;
        } else {
          while (k < s.size() && isDigit(s[k]))
            ++k;
        }
        i = k;
        continue;
      }
    }
    out += s[start];
    i = start + 1;
  }
  return out;
}

struct SideTable {
  Module &M;
  const DenseMap<const Instruction *, unsigned> &ids;

  SideTable(Module &M, const DenseMap<const Instruction *, unsigned> &ids) : M(M), ids(ids) {}

  // Interned source files and locations (by content: LLVM may keep several
  // identical DILocations). A location's call site gets the smaller index.
  struct Loc {
    unsigned file, line, col;
    std::string function;
    int inlined_at;
  };
  StringMap<unsigned> file_index;
  std::vector<std::pair<std::string, std::string>> files; // directory, name
  StringMap<int> loc_index;
  std::vector<Loc> locs;

  int intern(const DILocation *dl) {
    if (!dl || dl->getLine() == 0)
      return -1;
    int inlined_at = intern(dl->getInlinedAt());
    std::string path = (dl->getDirectory() + "/" + dl->getFilename()).str();
    auto [fit, new_file] = file_index.try_emplace(path, files.size());
    if (new_file)
      files.push_back({dl->getDirectory().str(), dl->getFilename().str()});
    const DISubprogram *sp = dl->getScope()->getSubprogram();
    Loc loc{fit->second, dl->getLine(), dl->getColumn(), sp ? sp->getName().str() : "", inlined_at};
    std::string key = std::to_string(loc.file) + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.col) +
                      ":" + loc.function + ":" + std::to_string(loc.inlined_at);
    auto [lit, new_loc] = loc_index.try_emplace(key, int(locs.size()));
    if (new_loc)
      locs.push_back(loc);
    return lit->second;
  }

  void write(raw_ostream &os) {
    json::OStream j(os);
    j.object([&] {
      j.attribute("version", 1);
      j.attribute("module", M.getModuleIdentifier());
      j.attribute("source_filename", M.getSourceFileName());
      j.attribute("triple", M.getTargetTriple().str());
      j.attribute("datalayout", M.getDataLayoutStr());

      std::vector<const Function *> functions;
      for (const Function &F : M)
        if (!F.isDeclaration())
          functions.push_back(&F);

      j.attributeArray("functions", [&] {
        for (const Function *F : functions) {
          std::string text;
          raw_string_ostream fs(text);
          F->print(fs);
          ModuleSlotTracker mst(&M);
          mst.incorporateFunction(*F);
          j.object([&] {
            j.attribute("name", F->getName());
            j.attribute("demangled", demangle(F->getName()));
            j.attribute("local", F->hasLocalLinkage());
            j.attribute("section", F->getSection());
            j.attribute("cpu", F->getFnAttribute("target-cpu").getValueAsString());
            j.attribute("features", F->getFnAttribute("target-features").getValueAsString());
            // The "define ... {" line: the first line that isn't a comment.
            StringRef rest = text, header;
            while (!rest.empty() && (header.empty() || header.starts_with(";")))
              std::tie(header, rest) = rest.split('\n');
            j.attribute("header", strip_metadata(header));
            j.attributeArray("blocks", [&] {
              for (const BasicBlock &BB : *F)
                j.value(BB.hasName() ? BB.getName().str() : std::to_string(mst.getLocalSlot(&BB)));
            });
          });
        }
      });

      j.attributeArray("insts", [&] {
        for (size_t f = 0; f < functions.size(); ++f) {
          ModuleSlotTracker mst(&M);
          mst.incorporateFunction(*functions[f]);
          unsigned block = 0;
          for (const BasicBlock &BB : *functions[f]) {
            for (const Instruction &I : BB) {
              std::string text;
              raw_string_ostream ts(text);
              I.print(ts, mst);
              j.object([&] {
                j.attribute("id", ids.lookup(&I));
                j.attribute("function", f);
                j.attribute("block", block);
                j.attribute("opcode", I.getOpcodeName());
                j.attribute("text", strip_metadata(StringRef(text).trim()));
                j.attributeArray("operands", [&] {
                  for (const Value *op : I.operands())
                    if (auto *opi = dyn_cast<Instruction>(op))
                      j.value(ids.lookup(opi));
                });
                j.attribute("loc", intern(I.getDebugLoc().get()));
              });
            }
            ++block;
          }
        }
      });

      j.attributeArray("locs", [&] {
        for (const Loc &l : locs)
          j.object([&] {
            j.attribute("file", l.file);
            j.attribute("line", l.line);
            j.attribute("col", l.col);
            j.attribute("function", l.function);
            j.attribute("inlined_at", l.inlined_at);
          });
      });
      j.attributeArray("files", [&] {
        for (const auto &f : files)
          j.object([&] {
            j.attribute("dir", f.first);
            j.attribute("name", f.second);
          });
      });
    });
    os << '\n';
  }
};

// Replaces all debug info with line-table-only info whose lines are the IDs.
// Each function gets a subprogram at line 0 (scope line 0 too), so code
// without an IR instruction, such as the prologue, gets line 0, not the
// first instruction's ID.
void stamp(Module &M, const DenseMap<const Instruction *, unsigned> &ids) {
  StripDebugInfo(M);
  DIBuilder dib(M);
  // The directory names the source, so that in a linked image every line-table
  // row can be traced back to its module (and its side table).
  DIFile *file = dib.createFile("isadiff-ids", M.getSourceFileName());
  dib.createCompileUnit(DISourceLanguageName(dwarf::DW_LANG_C), file, "isadiff", /*isOptimized=*/true, "", 0, "",
                        DICompileUnit::LineTablesOnly);
  DISubroutineType *type = dib.createSubroutineType(dib.getOrCreateTypeArray({}));
  for (Function &F : M) {
    if (F.isDeclaration())
      continue;
    DISubprogram *sp = dib.createFunction(file, F.getName(), F.getName(), file, 0, type, 0, DINode::FlagZero,
                                          DISubprogram::SPFlagDefinition | DISubprogram::SPFlagOptimized);
    F.setSubprogram(sp);
    for (Instruction &I : instructions(F))
      I.setDebugLoc(DILocation::get(M.getContext(), ids.lookup(&I), 0, sp));
  }
  // Research (#35): with ISADIFF_PCSECTIONS=1, also tag every instruction with
  // !pcsections, a second channel: its machine code's addresses go into the
  // section "isadiff_pcs" with the ID as auxiliary data.
  if (const char *pcs = std::getenv("ISADIFF_PCSECTIONS"); pcs && StringRef(pcs) == "1") {
    MDBuilder mdb(M.getContext());
    Type *i32 = Type::getInt32Ty(M.getContext());
    for (Function &F : M)
      for (Instruction &I : instructions(F))
        I.setMetadata(LLVMContext::MD_pcsections,
                      mdb.createPCSections({{"isadiff_pcs", {ConstantInt::get(i32, ids.lookup(&I))}}}));
  }
  dib.finalize();
  if (!M.getModuleFlag("Debug Info Version"))
    M.addModuleFlag(Module::Warning, "Debug Info Version", DEBUG_METADATA_VERSION);
  if (!M.getModuleFlag("Dwarf Version"))
    M.addModuleFlag(Module::Max, "Dwarf Version", 5);
}

// Same-IR mode: moves an optimized, stamped module to another target without
// changing its instructions, so that IR ID N is the same instruction on every
// target. Refuses what can't be moved (different pointer size or endianness,
// target-specific intrinsics) and warns about ABI-sensitive IR.
static cl::opt<std::string> RetargetTriple("isadiff-triple", cl::desc("isadiff-retarget: the new target triple"));
static cl::opt<std::string> RetargetLayout("isadiff-datalayout", cl::desc("isadiff-retarget: the new data layout"));
static cl::opt<std::string> RetargetCPU("isadiff-cpu", cl::desc("isadiff-retarget: target-cpu for every function"));
static cl::opt<std::string> RetargetFeatures("isadiff-features", cl::desc("isadiff-retarget: target-features for every function"));
static cl::opt<std::string> RetargetABI("isadiff-abi", cl::desc("isadiff-retarget: the target-abi module flag (empty: remove)"));

struct RetargetPass : PassInfoMixin<RetargetPass> {
  PreservedAnalyses run(Module &M, ModuleAnalysisManager &) {
    DataLayout from = M.getDataLayout(), to(RetargetLayout);
    if (from.getPointerSizeInBits() != to.getPointerSizeInBits() || from.isLittleEndian() != to.isLittleEndian())
      report_fatal_error("isadiff-retarget: pointer size or endianness differs; same-IR mode needs them equal");
    Triple old_triple = M.getTargetTriple();
    std::string prefix = ("llvm." + Triple::getArchTypePrefix(old_triple.getArch()) + ".").str();
    for (Function &F : M) {
      if (F.isIntrinsic() && F.getName().starts_with(prefix))
        report_fatal_error(Twine("isadiff-retarget: target-specific intrinsic ") + F.getName() + " can't move");
      for (Argument &A : F.args())
        if (A.hasByValAttr() || A.hasStructRetAttr()) {
          errs() << "isadiff-retarget: warning: " << F.getName() << " passes structs by value; ABI lowering may differ\n";
          break;
        }
      // Declarations carry the old target's attributes too.
      F.removeFnAttr("target-cpu");
      F.removeFnAttr("target-features");
      F.removeFnAttr("target-abi");
      if (!F.isDeclaration()) {
        for (Instruction &I : instructions(F))
          if (isa<VAArgInst>(I)) {
            errs() << "isadiff-retarget: warning: " << F.getName() << " uses va_arg; ABI lowering may differ\n";
            break;
          }
        if (!RetargetCPU.empty())
          F.addFnAttr("target-cpu", RetargetCPU);
        if (!RetargetFeatures.empty())
          F.addFnAttr("target-features", RetargetFeatures);
      }
    }
    M.setTargetTriple(Triple(RetargetTriple));
    M.setDataLayout(to);
    // The target-abi module flag (RISC-V, ...) belongs to the old target.
    if (NamedMDNode *flags = M.getModuleFlagsMetadata()) {
      SmallVector<MDNode *> keep;
      for (MDNode *flag : flags->operands())
        if (!(flag->getNumOperands() > 1 && isa<MDString>(flag->getOperand(1)) &&
              cast<MDString>(flag->getOperand(1))->getString() == "target-abi"))
          keep.push_back(flag);
      flags->clearOperands();
      for (MDNode *flag : keep)
        flags->addOperand(flag);
    }
    if (!RetargetABI.empty())
      M.addModuleFlag(Module::Error, "target-abi", MDString::get(M.getContext(), RetargetABI));
    return PreservedAnalyses::none();
  }
};

struct StampPass : PassInfoMixin<StampPass> {
  PreservedAnalyses run(Module &M, ModuleAnalysisManager &) {
    DenseMap<const Instruction *, unsigned> ids;
    unsigned next = 1;
    for (Function &F : M)
      for (Instruction &I : instructions(F))
        ids[&I] = next++;

    std::string path = SideTablePath;
    if (const char *env = std::getenv("ISADIFF_SIDETABLE"))
      path = env;
    if (!path.empty()) {
      std::error_code ec;
      raw_fd_ostream os(path, ec);
      if (ec)
        report_fatal_error(Twine("isadiff: cannot write side table ") + path + ": " + ec.message());
      SideTable table(M, ids);
      table.write(os);
    }
    stamp(M, ids);
    return PreservedAnalyses::none();
  }
};

} // namespace

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "isadiff", "0.0.1", [](PassBuilder &PB) {
            PB.registerOptimizerLastEPCallback(
                [](ModulePassManager &MPM, OptimizationLevel, ThinOrFullLTOPhase) { MPM.addPass(StampPass()); });
            PB.registerPipelineParsingCallback(
                [](StringRef Name, ModulePassManager &MPM, ArrayRef<PassBuilder::PipelineElement>) {
                  if (Name == "isadiff-stamp")
                    MPM.addPass(StampPass());
                  else if (Name == "isadiff-retarget")
                    MPM.addPass(RetargetPass());
                  else
                    return false;
                  return true;
                });
          }};
}
