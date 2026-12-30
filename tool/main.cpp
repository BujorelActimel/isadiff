// isadiff analysis tool.
//
//   isadiff --version
//   isadiff build <config.json> [--out <dir>] [--strict]
//   isadiff show <config.json> [--out <dir>] [--function <name>]   (build, then open the GUI)
//   isadiff check --identity <config.json> [--out <dir>]
//   isadiff check --accounting <config.json> [--out <dir>]
//   isadiff report <result.isadiff> [--function <name>]
//   isadiff gap <result.isadiff>... [--top N] [--json out.jsonl]   (the byte gap between two targets, in patterns)
//   isadiff test <corpus dir> [--out <dir>]

#include "check.h"
#include "collect.h"
#include "corpus.h"
#include "report.h"
#include "driver.h"
#include "gap.h"

#include "llvm/Config/llvm-config.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/raw_ostream.h"

#include <string>
#include <vector>

using namespace isadiff;

static int usage() {
  llvm::errs() << "usage: isadiff --version\n"
                  "       isadiff build <config.json> [--out <dir>] [--strict]\n"
                  "       isadiff show <config.json> [--out <dir>] [--function <name>]\n"
                  "       isadiff check --identity <config.json> [--out <dir>]\n"
                  "       isadiff check --accounting <config.json> [--out <dir>]\n"
                  "       isadiff report <result.isadiff> [--function <name>]\n"
                  "       isadiff gap <result.isadiff>... [--top N] [--json out.jsonl]\n"
                  "       isadiff test <corpus dir> [--out <dir>]\n";
  return 2;
}

static void print_error(const std::string &err) {
  llvm::errs() << err << (err.empty() || err.back() == '\n' ? "" : "\n");
}

// isadiff-gui next to this executable, else on PATH; "" if neither.
static std::string find_gui(const char *argv0) {
  std::string self = llvm::sys::fs::getMainExecutable(argv0, (void *)&find_gui);
  llvm::SmallString<256> next(llvm::sys::path::parent_path(self));
  llvm::sys::path::append(next, "isadiff-gui");
  if (llvm::sys::fs::can_execute(next))
    return std::string(next);
  if (auto p = llvm::sys::findProgramByName("isadiff-gui"))
    return *p;
  return "";
}

struct Options {
  bool strict = false; // build: accounting problems fail the build
};

// Loads the config (args[0]), applies the options, and compiles everything.
// Returns 0 on success, else the exit code.
static int build(const std::vector<std::string> &args, Build &b, Options &opt) {
  if (args.empty())
    return usage();
  Config config;
  std::string err = load_config(args[0], config);
  for (size_t i = 1; err.empty() && i < args.size(); ++i) {
    if (args[i] == "--out" && i + 1 < args.size()) {
      // Relative to where the command runs (out_dir in the config is relative to the config).
      llvm::SmallString<256> out(args[++i]);
      llvm::sys::fs::make_absolute(out);
      config.out_dir = std::string(out);
    }
    else if (args[i] == "--strict")
      opt.strict = true;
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
  Options opt;
  if (args[0] == "build" || args[0] == "show") {
    // show: build, then open the GUI on the result (--function goes to the GUI).
    std::vector<std::string> rest, gui_args;
    for (size_t i = 1; i < args.size(); ++i) {
      if (args[0] == "show" && args[i] == "--function" && i + 1 < args.size())
        gui_args = {"--function", args[++i]};
      else
        rest.push_back(args[i]);
    }
    if (int rc = build(rest, b, opt))
      return rc;
    llvm::outs() << "compiled " << b.config.sources.size() << " source(s) for " << b.config.targets.size()
                 << " target(s) with " << b.clang_version << "\n";
    // Every byte must be accounted for; a remainder is a bug in isadiff.
    Report acc = check_accounting(b, /*table=*/false);
    if (!acc.ok) {
      llvm::errs() << (opt.strict ? "error: " : "warning: ") << acc.text;
      if (opt.strict)
        return 1;
    }
    Result r;
    if (std::string err = collect(b, r); !err.empty()) {
      print_error("error: " + err);
      return 1;
    }
    std::string render = b.out_dir + "/result.isadiff", inspect = b.out_dir + "/result.isadiff.jsonl";
    std::error_code ec;
    llvm::raw_fd_ostream(render, ec) << write_render(r);
    if (!ec)
      llvm::raw_fd_ostream(inspect, ec) << write_inspect(r);
    if (ec) {
      print_error("error: cannot write the result: " + ec.message());
      return 1;
    }
    llvm::outs() << "wrote " << render << " and " << inspect << "\n";
    std::string gui = find_gui(argv[0]);
    if (args[0] == "build") {
      llvm::outs() << "look at it: " << (gui.empty() ? "isadiff-gui" : gui) << " " << render << "\n";
      return 0;
    }
    if (gui.empty()) {
      print_error("error: isadiff-gui not found next to isadiff or on PATH (cmake --build build --target gui)");
      return 1;
    }
    std::vector<llvm::StringRef> argv_gui = {gui, render};
    argv_gui.insert(argv_gui.end(), gui_args.begin(), gui_args.end());
    std::string msg;
    int rc = llvm::sys::ExecuteAndWait(gui, argv_gui, std::nullopt, {}, 0, 0, &msg);
    if (rc < 0)
      print_error("error: cannot run " + gui + ": " + msg);
    return rc;
  }
  if (args[0] == "test" && args.size() >= 2) {
    // Known-answer corpus: <dir>/isadiff.json, with <stem>.expect.json per source.
    std::vector<std::string> rest = {args[1] + "/isadiff.json"};
    rest.insert(rest.end(), args.begin() + 2, args.end());
    if (int rc = build(rest, b, opt))
      return rc;
    Report acc = check_accounting(b, /*table=*/false);
    Result r;
    std::string err = collect(b, r);
    if (!err.empty()) {
      print_error("error: " + err);
      return 1;
    }
    Report t = run_corpus(b, r);
    llvm::outs() << t.text;
    if (!acc.ok)
      llvm::errs() << "accounting: " << acc.text;
    return t.ok && acc.ok ? 0 : 1;
  }
  if (args[0] == "gap" && args.size() >= 2) {
    // The byte gap between the first and the last target, split into patterns (#71).
    GapOptions g;
    std::vector<std::string> paths;
    for (size_t i = 1; i < args.size(); ++i) {
      if (args[i] == "--top" && i + 1 < args.size())
        g.top = std::stoul(args[++i]);
      else if (args[i] == "--json" && i + 1 < args.size())
        g.json = args[++i];
      else
        paths.push_back(args[i]);
    }
    std::string err;
    std::string text = gap_report(paths, g, err);
    if (!err.empty()) {
      print_error("error: " + err);
      return 1;
    }
    llvm::outs() << text;
    return 0;
  }
  if (args[0] == "report" && args.size() >= 2) {
    auto buf = llvm::MemoryBuffer::getFile(args[1]);
    if (!buf) {
      print_error("cannot read " + args[1] + ": " + buf.getError().message());
      return 1;
    }
    Result r;
    if (std::string err = read_render((*buf)->getBuffer(), r); !err.empty()) {
      print_error(args[1] + ": " + err);
      return 1;
    }
    if (args.size() == 4 && args[2] == "--function") {
      std::string text = report_function(r, args[3]);
      if (text.empty()) {
        print_error("no function " + args[3] + similar_functions(r, args[3]));
        return 1;
      }
      llvm::outs() << text;
      return 0;
    }
    if (args.size() != 2)
      return usage();
    llvm::outs() << report_summary(r);
    return 0;
  }
  if (args[0] == "check" && args.size() > 1 && (args[1] == "--identity" || args[1] == "--accounting" || args[1] == "--mir")) {
    if (int rc = build({args.begin() + 2, args.end()}, b, opt))
      return rc;
    Report r = args[1] == "--identity" ? check_identity(b) : args[1] == "--mir" ? check_mir(b) : check_accounting(b, /*table=*/true);
    (r.ok ? llvm::outs() : llvm::errs()) << r.text;
    return r.ok ? 0 : 1;
  }
  return usage();
}
