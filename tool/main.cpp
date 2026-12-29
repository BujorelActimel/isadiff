// isadiff analysis tool.
//
//   isadiff --version
//   isadiff build <config.json> [--out <dir>]

#include "driver.h"

#include "llvm/Config/llvm-config.h"
#include "llvm/Support/raw_ostream.h"

#include <string>
#include <vector>

using namespace isadiff;

static int usage() {
  llvm::errs() << "usage: isadiff --version\n"
                  "       isadiff build <config.json> [--out <dir>]\n";
  return 2;
}

static int build(const std::vector<std::string> &args) {
  if (args.empty())
    return usage();
  Config config;
  std::string err = load_config(args[0], config);
  for (size_t i = 1; err.empty() && i < args.size(); ++i) {
    if (args[i] == "--out" && i + 1 < args.size())
      config.out_dir = args[++i];
    else
      return usage();
  }
  Build b;
  if (err.empty())
    err = run_build(config, b);
  if (!err.empty()) {
    llvm::errs() << err << (err.back() == '\n' ? "" : "\n");
    return 1;
  }
  llvm::outs() << "compiled " << config.sources.size() << " source(s) for " << config.targets.size()
               << " target(s) with " << b.clang_version << "\n";
  return 0;
}

int main(int argc, char **argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  if (args.size() == 1 && args[0] == "--version") {
    llvm::outs() << "isadiff " ISADIFF_VERSION " (LLVM " LLVM_VERSION_STRING ")\n";
    return 0;
  }
  if (!args.empty() && args[0] == "build")
    return build({args.begin() + 1, args.end()});
  return usage();
}
