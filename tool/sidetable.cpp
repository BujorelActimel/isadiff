#include "sidetable.h"

#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"

namespace isadiff {

using llvm::json::ObjectMapper;
using llvm::json::Path;
using llvm::json::Value;

bool fromJSON(const Value &v, STFunction &f, Path p) {
  ObjectMapper o(v, p);
  return o && o.map("name", f.name) && o.map("demangled", f.demangled) && o.map("section", f.section) &&
         o.map("cpu", f.cpu) && o.map("features", f.features) && o.map("header", f.header) &&
         o.map("local", f.local) && o.map("blocks", f.blocks);
}

bool fromJSON(const Value &v, STInst &i, Path p) {
  ObjectMapper o(v, p);
  return o && o.map("function", i.function) && o.map("block", i.block) && o.map("opcode", i.opcode) &&
         o.map("text", i.text) && o.map("operands", i.operands) && o.map("loc", i.loc);
}

bool fromJSON(const Value &v, STLoc &l, Path p) {
  ObjectMapper o(v, p);
  return o && o.map("file", l.file) && o.map("line", l.line) && o.map("col", l.col) && o.map("function", l.function) &&
         o.map("inlined_at", l.inlined_at);
}

bool fromJSON(const Value &v, STFile &f, Path p) {
  ObjectMapper o(v, p);
  return o && o.map("dir", f.dir) && o.map("name", f.name);
}

bool fromJSON(const Value &v, SideTable &t, Path p) {
  ObjectMapper o(v, p);
  int version = 0;
  if (!o || !o.map("version", version))
    return false;
  if (version != 1) {
    p.field("version").report("unsupported side table version");
    return false;
  }
  return o.map("module", t.module) && o.map("source_filename", t.source_filename) && o.map("triple", t.triple) &&
         o.map("datalayout", t.datalayout) && o.map("functions", t.functions) && o.map("insts", t.insts) &&
         o.map("locs", t.locs) && o.map("files", t.files);
}

std::string load_sidetable(const std::string &file, SideTable &out) {
  auto buf = llvm::MemoryBuffer::getFile(file);
  if (!buf)
    return "cannot read " + file + ": " + buf.getError().message();
  auto value = llvm::json::parse((*buf)->getBuffer());
  if (!value)
    return file + ": " + llvm::toString(value.takeError());
  out = SideTable{};
  Path::Root root("sidetable");
  if (!fromJSON(*value, out, root))
    return file + ": " + llvm::toString(root.getError());
  // References must be in range: the analysis indexes with them.
  for (size_t i = 0; i < out.insts.size(); ++i) {
    const STInst &in = out.insts[i];
    if (in.function >= out.functions.size() || in.block >= out.functions[in.function].blocks.size() ||
        in.loc >= int(out.locs.size()))
      return file + ": instruction " + std::to_string(i + 1) + " has an out-of-range reference";
    for (u32 op : in.operands)
      if (op == 0 || op > out.insts.size())
        return file + ": instruction " + std::to_string(i + 1) + " has an out-of-range operand";
  }
  for (size_t i = 0; i < out.locs.size(); ++i)
    if (out.locs[i].file >= out.files.size() || out.locs[i].inlined_at >= int(i))
      return file + ": location " + std::to_string(i) + " has an out-of-range reference";
  return "";
}

} // namespace isadiff
