#include "driver.h"

#include "llvm/ADT/SmallString.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/ThreadPool.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>


extern char **environ;

namespace isadiff {

namespace fs = llvm::sys::fs;
namespace path = llvm::sys::path;

bool fromJSON(const llvm::json::Value &v, TargetConfig &t, llvm::json::Path p) {
  llvm::json::ObjectMapper o(v, p);
  return o && o.map("name", t.name) && o.mapOptional("flags", t.flags);
}

bool fromJSON(const llvm::json::Value &v, Config &c, llvm::json::Path p) {
  llvm::json::ObjectMapper o(v, p);
  return o && o.map("sources", c.sources) && o.map("targets", c.targets) &&
         o.mapOptional("common_flags", c.common_flags) && o.mapOptional("include", c.include) &&
         o.mapOptional("llvm_prefix", c.llvm_prefix) && o.mapOptional("out_dir", c.out_dir);
}

namespace {

std::string slurp(const std::string &file) {
  auto buf = llvm::MemoryBuffer::getFile(file);
  return buf ? (*buf)->getBuffer().str() : "";
}

// `p` relative to `dir`, unless it is absolute.
std::string resolve(const std::string &dir, const std::string &p) {
  if (path::is_absolute(p))
    return p;
  llvm::SmallString<256> s(dir);
  path::append(s, p);
  return std::string(s);
}

// The object's name inside the target's directory: the source path relative
// to the config, with '/' replaced, so two files named a.c don't collide.
std::string stem(const std::string &source) {
  std::string s = source;
  if (llvm::StringRef(s).ends_with(".c"))
    s.resize(s.size() - 2);
  for (char &c : s)
    if (c == '/' || c == '\\')
      c = '_';
  while (llvm::StringRef(s).starts_with("._"))
    s.erase(0, 2);
  return s;
}

} // namespace

std::string load_config(const std::string &file, Config &out) {
  auto buf = llvm::MemoryBuffer::getFile(file);
  if (!buf)
    return "cannot read " + file + ": " + buf.getError().message();
  auto value = llvm::json::parse((*buf)->getBuffer());
  if (!value)
    return file + ": " + llvm::toString(value.takeError());
  out = Config{};
  llvm::json::Path::Root root("config");
  if (!fromJSON(*value, out, root))
    return file + ": " + llvm::toString(root.getError());
  if (out.targets.empty() || out.sources.empty())
    return file + ": needs at least one source and one target";
  for (size_t i = 0; i < out.targets.size(); ++i)
    for (size_t j = 0; j < i; ++j)
      if (out.targets[i].name == out.targets[j].name)
        return file + ": duplicate target name " + out.targets[i].name;
  llvm::SmallString<256> dir(file);
  if (std::error_code ec = fs::make_absolute(dir))
    return file + ": " + ec.message();
  path::remove_filename(dir);
  out.dir = std::string(dir);
  return "";
}

int run(const std::vector<std::string> &command, const std::string &log, const std::vector<std::string> &env) {
  std::vector<llvm::StringRef> args(command.begin(), command.end());
  std::vector<llvm::StringRef> envp;
  for (char **e = environ; *e; ++e)
    envp.push_back(*e);
  for (const std::string &e : env)
    envp.push_back(e);
  std::optional<llvm::StringRef> redirects[] = {llvm::StringRef(""), llvm::StringRef(log), llvm::StringRef(log)};
  std::string err;
  int rc = llvm::sys::ExecuteAndWait(command[0], args, envp, redirects, 0, 0, &err);
  if (rc < 0) { // could not run: put the reason where the output would be
    std::error_code ec;
    llvm::raw_fd_ostream(log, ec) << command[0] << ": " << err << "\n";
  }
  return rc;
}

std::string run_build(const Config &c, Build &b) {
  b = Build{};
  b.config = c;
  b.clang = c.llvm_prefix + "/bin/clang";
  // The plugin is installed next to the tool: <prefix>/bin/isadiff, <prefix>/lib/libisadiff.<ext>.
  llvm::SmallString<256> exe(fs::getMainExecutable(nullptr, reinterpret_cast<void *>(&run_build)));
  path::remove_filename(exe);
  path::append(exe, "..", "lib");
#ifdef __APPLE__
  path::append(exe, "libisadiff.dylib");
#else
  path::append(exe, "libisadiff.so");
#endif
  path::remove_dots(exe, /*remove_dot_dot=*/true);
  b.plugin = std::string(exe);
  if (!fs::exists(b.clang))
    return "clang not found: " + b.clang + " (set llvm_prefix in the config)";
  if (!fs::exists(b.plugin))
    return "pass plugin not found: " + b.plugin;

  std::string out = resolve(c.dir, c.out_dir);
  b.out_dir = out;
  std::string version_log = out + "/clang-version.txt";
  if (std::error_code ec = fs::create_directories(out))
    return "cannot create " + out + ": " + ec.message();
  if (run({b.clang, "--version"}, version_log) == 0)
    b.clang_version = llvm::StringRef(slurp(version_log)).split('\n').first.str();

  for (unsigned t = 0; t < c.targets.size(); ++t) {
    std::string tdir = out + "/" + c.targets[t].name;
    if (std::error_code ec = fs::create_directories(tdir))
      return "cannot create " + tdir + ": " + ec.message();
    std::string pass;
    if (std::string err = mir_stop_pass(c.llvm_prefix + "/bin/llc", target_triple(c.targets[t].flags), tdir, pass);
        !err.empty())
      return c.targets[t].name + ": " + err;
    b.mir_pass.push_back(pass);
    {
      std::error_code ec; // for tools and people: which pass the .mir files stop after
      llvm::raw_fd_ostream(tdir + "/mir-pass.txt", ec) << pass << "\n";
    }
    for (unsigned s = 0; s < c.sources.size(); ++s) {
      Unit u;
      u.target = t, u.source = s;
      std::string base = tdir + "/" + stem(c.sources[s]);
      u.object = base + ".o", u.sidetable = base + ".ids.json", u.log = base + ".log", u.mir = base + ".mir";
      u.command = {b.clang};
      for (const auto *list : {&c.targets[t].flags, &c.common_flags})
        u.command.insert(u.command.end(), list->begin(), list->end());
      for (const std::string &inc : c.include) {
        // -Idir / -isystem dir: make relative directories absolute.
        llvm::StringRef f(inc);
        if (f.starts_with("-I") && f.size() > 2)
          u.command.push_back("-I" + resolve(c.dir, f.substr(2).str()));
        else
          u.command.push_back(inc);
      }
      u.command.insert(u.command.end(), {"-g", "-fno-discard-value-names", "-fpass-plugin=" + b.plugin, "-mllvm",
                                         "-use-unknown-locations=Enable", "-c", resolve(c.dir, c.sources[s]), "-o",
                                         u.object});
      b.units.push_back(std::move(u));
    }
  }

  // Each unit twice: the object, and the same compilation stopped just before
  // the asm printer, writing MIR (docs/mir.md). Codegen is deterministic, so
  // the MIR describes exactly the code in the object.
  std::vector<Job> jobs;
  for (const Unit &u : b.units) {
    std::string what = c.sources[u.source] + " for target " + c.targets[u.target].name;
    jobs.push_back({u.command, u.log, {"ISADIFF_SIDETABLE=" + u.sidetable}, what});
    std::vector<std::string> mir;
    for (size_t i = 0; i < u.command.size(); ++i) {
      if (u.command[i] == "-c")
        mir.push_back("-S");
      else if (u.command[i] == "-o" && i + 1 < u.command.size())
        mir.insert(mir.end(), {"-o", u.mir}), ++i;
      else
        mir.push_back(u.command[i]);
    }
    mir.insert(mir.end(), {"-mllvm", "-stop-after=" + b.mir_pass[u.target]});
    jobs.push_back({mir, u.mir + ".log", {}, what + " (MIR)"});
  }
  return run_jobs(jobs);
}

std::string target_triple(const std::vector<std::string> &flags) {
  for (size_t i = 0; i < flags.size(); ++i) {
    llvm::StringRef f(flags[i]);
    if (f.consume_front("--target=") || f.consume_front("-target="))
      return f.str();
    if ((f == "-target" || f == "--target") && i + 1 < flags.size())
      return flags[i + 1];
  }
  return "";
}

std::string mir_stop_pass(const std::string &llc, const std::string &triple, const std::string &dir, std::string &pass) {
  // The codegen pipeline as llc lists it, for an empty module of this triple.
  std::string empty = dir + "/empty.ll", log = dir + "/pipeline.txt";
  {
    std::error_code ec;
    llvm::raw_fd_ostream(empty, ec) << "";
  }
  std::vector<std::string> cmd = {llc, "-O2", "-debug-pass=Arguments", "-filetype=null", empty};
  if (!triple.empty())
    cmd.insert(cmd.begin() + 1, "-mtriple=" + triple);
  if (run(cmd, log) != 0)
    return "cannot list the codegen pipeline: " + slurp(log);
  std::vector<llvm::StringRef> passes;
  llvm::SmallVector<llvm::StringRef> words;
  std::string text = slurp(log);
  llvm::StringRef(text).split(words, ' ', -1, false);
  for (llvm::StringRef w : words)
    if (w.trim().starts_with("-"))
      passes.push_back(w.trim().drop_front());
  // The last pass before the asm printer that changes code (skip analyses).
  static const char *const analyses[] = {"lazy-machine-block-freq", "machine-opt-remark-emitter", "machinedomtree",
                                         "machinepostdomtree", "machine-loops", "reaching-defs-analysis",
                                         "machine-block-freq", "machine-branch-prob", "lazy-branch-prob",
                                         "stack-frame-layout", "edge-bundles", "slotindexes"};
  size_t printer = passes.size();
  for (size_t i = 0; i < passes.size(); ++i)
    if (passes[i].ends_with("-asm-printer"))
      printer = i;
  for (size_t i = printer; i-- > 0;) {
    if (std::find(std::begin(analyses), std::end(analyses), passes[i]) != std::end(analyses))
      continue;
    if (std::count(passes.begin(), passes.begin() + printer, passes[i]) != 1)
      return "the last pass before the asm printer (" + passes[i].str() + ") runs more than once";
    pass = passes[i].str();
    return "";
  }
  return "no asm printer in the codegen pipeline of " + triple;
}

std::string run_jobs(const std::vector<Job> &jobs) {
  std::vector<std::string> errors(jobs.size());
  llvm::DefaultThreadPool pool;
  for (size_t i = 0; i < jobs.size(); ++i)
    pool.async([&, i] {
      const Job &j = jobs[i];
      int rc = run(j.command, j.log, j.env);
      if (rc == 0)
        return;
      std::string cmd;
      for (const std::string &a : j.command)
        cmd += (cmd.empty() ? "" : " ") + a;
      errors[i] = "error: " + j.what + " failed (exit " + std::to_string(rc) + ")\n  " + cmd + "\n" + slurp(j.log);
    });
  pool.wait();
  std::string all; // in job order, so the output doesn't depend on timing
  for (const std::string &e : errors)
    all += e;
  return all;
}

} // namespace isadiff
