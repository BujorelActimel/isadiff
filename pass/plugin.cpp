// isadiff pass plugin. Load with clang -fpass-plugin=libisadiff.dylib, or
// opt -load-pass-plugin=libisadiff.dylib -passes=isadiff-stamp.

#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

namespace {

struct StampPass : PassInfoMixin<StampPass> {
  PreservedAnalyses run(Module &M, ModuleAnalysisManager &) {
    unsigned Functions = 0;
    for (Function &F : M)
      if (!F.isDeclaration())
        ++Functions;
    errs() << "isadiff: " << M.getModuleIdentifier() << ": " << Functions
           << " functions\n";
    return PreservedAnalyses::all();
  }
};

} // namespace

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "isadiff", "0.0.1", [](PassBuilder &PB) {
            PB.registerOptimizerLastEPCallback(
                [](ModulePassManager &MPM, OptimizationLevel,
                   ThinOrFullLTOPhase) { MPM.addPass(StampPass()); });
            PB.registerPipelineParsingCallback(
                [](StringRef Name, ModulePassManager &MPM,
                   ArrayRef<PassBuilder::PipelineElement>) {
                  if (Name != "isadiff-stamp")
                    return false;
                  MPM.addPass(StampPass());
                  return true;
                });
          }};
}
