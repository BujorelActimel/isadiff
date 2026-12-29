// isadiff analysis tool.
//
//   isadiff --version
//   isadiff build <config.json> [--out <dir>]
//   isadiff check --identity <config.json> [--out <dir>]

#include "check.h"
#include "driver.h"

#include "llvm/Config/llvm-config.h"
#include "llvm/Support/raw_ostream.h"

#include <string>
#include <vector>

using namespace isadiff;

static int usage() {
  llvm::errs() << "usage: isadiff --version\n"
                  "       isadiff build <config.json> [--out <dir>]\n"
                  "       isadiff check --identity <config.json> [--out <dir>]\n";
  return 2;
}

static void print_error(const std::string &err) {
  llvm::errs() << err << (err.empty() || err.back() == '\n' ? "" : "\n");
}

// Loads the config (args[0]), applies --out, and compiles everything.
// Returns 0 on success, else the exit code.
static int build(const std::vector<std::string> &args, Build &b) {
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
  if (err.empty())
    err = run_build(config, b);
  if (!err.empty()) {
    print_error(err);
    return 1;
  }
  return 0;
}

int main(int argc, char **argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  if (args.size() == 1 && args[0] == "--version") {
    llvm::outs() << "isadiff " ISADIFF_VERSION " (LLVM " LLVM_VERSION_STRING ")\n";
    return 0;
  }
  if (args.empty())
    return usage();
  Build b;
  if (args[0] == "build") {
    if (int rc = build({args.begin() + 1, args.end()}, b))
      return rc;
    llvm::outs() << "compiled " << b.config.sources.size() << " source(s) for " << b.config.targets.size()
                 << " target(s) with " << b.clang_version << "\n";
    return 0;
  }
  if (args[0] == "check" && args.size() > 1 && args[1] == "--identity") {
    if (int rc = build({args.begin() + 2, args.end()}, b))
      return rc;
    Report r = check_identity(b);
    (r.ok ? llvm::outs() : llvm::errs()) << r.text;
    return r.ok ? 0 : 1;
  }
  return usage();
}
