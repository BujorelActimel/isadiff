// Driver: reads a project config and compiles every source for every target
// with the pass plugin. See docs/config.md.
#pragma once

#include <string>
#include <vector>

namespace isadiff {

struct TargetConfig {
  std::string name;
  std::vector<std::string> flags; // e.g. --target=..., -mcpu=...
  // Optional: this target's own files, by position in place of Config::sources
  // (IR files: .ll/.bc are target-specific, e.g. from rustc --emit=llvm-bc).
  std::vector<std::string> sources;
  std::vector<std::string> link_flags; // added to Config::link_flags for this target
};

struct Config {
  std::string dir; // the config file's directory; relative paths start here
  std::vector<std::string> sources;
  std::vector<std::string> common_flags;
  std::vector<std::string> include; // flags such as -Iinclude, relative to dir
  std::vector<TargetConfig> targets;
  std::string llvm_prefix = ISADIFF_LLVM_PREFIX; // the LLVM isadiff was built against
  std::string out_dir = "build/isadiff";
  // "per-target-ir": each target compiles the source itself. "same-ir": the
  // first target's optimized, stamped IR is lowered by every back end.
  std::string mode = "per-target-ir";
  // Link each target's objects into one image (clang -fuse-ld=lld) and
  // analyse the image: linker relaxation, removed functions (#32). Empty: objects only.
  std::vector<std::string> link_flags;
  bool link = false; // "link": true, or link_flags given
};

// One compilation: one source for one target.
struct Unit {
  unsigned target = 0, source = 0;
  std::string object, sidetable, log;
  std::string mir; // the same compilation as MIR, just before the asm printer
  std::vector<std::string> command; // for error messages and the identity check
};

struct Build {
  Config config;
  std::string clang, plugin;
  std::string out_dir;       // resolved output directory
  std::string clang_version; // first line of `clang --version`
  std::vector<Unit> units;    // target-major: all sources of target 0, then 1, ...
  std::vector<std::string> mir_pass; // per target: the pass MIR is written after
  std::vector<std::string> images;   // per target: the linked image, if Config::link
};

// The file target t uses for source s: its own (TargetConfig::sources), or the common one.
std::string source_of(const Config &c, unsigned t, unsigned s);

// An LLVM IR file (.ll or .bc) rather than a source file.
bool is_ir(const std::string &path);

// The target triple named in clang flags (--target=..., -target ...), or "".
std::string target_triple(const std::vector<std::string> &flags);

// The last code-changing pass before the asm printer in llc's pipeline for
// `triple` (llc's -stop-after name). `dir` is for scratch files.
std::string mir_stop_pass(const std::string &llc, const std::string &triple, const std::string &dir, std::string &pass);

// Returns "" on success, else an error message.
std::string load_config(const std::string &path, Config &out);

// Compiles all units in parallel. Returns "" if every unit compiled, else the
// failed units' command lines and compiler errors.
std::string run_build(const Config &config, Build &out);

// A program to run, with its output going to `log`; `what` names it in errors.
struct Job {
  std::vector<std::string> command;
  std::string log;
  std::vector<std::string> env; // added to the current environment
  std::string what;
};

// Runs all jobs in parallel (one per core). Returns "" if all succeeded, else
// each failed job's command line and output, in job order.
std::string run_jobs(const std::vector<Job> &jobs);

// Runs a program with stdout and stderr redirected to `log`. `env` entries
// ("NAME=value") are added to the current environment. Returns the exit code
// (-1 if it could not run).
int run(const std::vector<std::string> &command, const std::string &log, const std::vector<std::string> &env = {});

} // namespace isadiff
