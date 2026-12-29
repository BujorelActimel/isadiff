// isadiff analysis tool.

#include "llvm/Config/llvm-config.h"
#include "llvm/Support/raw_ostream.h"

#include <cstring>

int main(int argc, char **argv) {
  if (argc == 2 && std::strcmp(argv[1], "--version") == 0) {
    llvm::outs() << "isadiff " ISADIFF_VERSION " (LLVM " LLVM_VERSION_STRING
                    ")\n";
    return 0;
  }
  llvm::errs() << "usage: isadiff --version\n";
  return 1;
}
