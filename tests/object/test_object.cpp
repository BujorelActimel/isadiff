// Cross-checks load_object() against llvm-readobj's JSON output:
// sections, every symbol (value with the Thumb bit, size, type, section),
// mapping symbols, and relocations.
//
//   test_object <object> <readobj.json>
//   (readobj.json from llvm-readobj --elf-output-style=JSON --sections --symbols --relocations)

#include "object.h"

#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"

#include <algorithm>
#include <cstdio>
#include <tuple>

using namespace isadiff;
namespace json = llvm::json;

static int failures = 0;

static void check(bool ok, const std::string &what) {
  if (!ok && failures++ < 20)
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

static int64_t num(const json::Object *o, llvm::StringRef key) {
  return o ? o->getInteger(key).value_or(-1) : -1;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: test_object <object> <readobj.json>\n");
    return 2;
  }
  Object o;
  std::string err = load_object(argv[1], o);
  if (!err.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", err.c_str());
    return 1;
  }
  auto buf = llvm::MemoryBuffer::getFile(argv[2]);
  auto doc = json::parse((*buf)->getBuffer());
  if (!doc) {
    std::fprintf(stderr, "FAIL: bad readobj JSON\n");
    return 1;
  }
  const json::Object &top = *doc->getAsArray()->front().getAsObject();

  // Sections.
  const json::Array &secs = *top.getArray("Sections");
  check(secs.size() == o.sections.size(), "section count");
  for (const json::Value &v : secs) {
    const json::Object *s = v.getAsObject()->getObject("Section");
    size_t i = size_t(num(s, "Index"));
    if (i >= o.sections.size())
      continue;
    std::string name = s->getObject("Name")->getString("Name")->str();
    check(o.sections[i].name == name, "section " + std::to_string(i) + " name");
    check(int64_t(o.sections[i].size) == num(s, "Size"), "section " + name + " size");
    check(int64_t(o.sections[i].addr) == num(s, "Address"), "section " + name + " address");
    check(int64_t(o.sections[i].type) == num(s->getObject("Type"), "Value"), "section " + name + " type");
  }

  // Symbols, in table order (readobj lists the null symbol too).
  const json::Array &syms = *top.getArray("Symbols");
  check(syms.size() == o.symbols.size(), "symbol count: readobj " + std::to_string(syms.size()) + ", ours " +
                                             std::to_string(o.symbols.size()));
  size_t mapping_names = 0;
  for (size_t i = 0; i < syms.size() && i < o.symbols.size(); ++i) {
    const json::Object *s = syms[i].getAsObject()->getObject("Symbol");
    const Symbol &ours = o.symbols[i];
    std::string name = s->getObject("Name")->getString("Name")->str();
    check(ours.name == name, "symbol " + std::to_string(i) + " name: " + ours.name + " vs " + name);
    check(int64_t(ours.addr | (ours.thumb ? 1 : 0)) == num(s, "Value"), "symbol " + name + " value");
    check(int64_t(ours.size) == num(s, "Size"), "symbol " + name + " size");
    int64_t type = num(s->getObject("Type"), "Value");
    static const SymType types[] = {SYM_NOTYPE, SYM_OBJECT, SYM_FUNC, SYM_SECTION, SYM_FILE};
    check(ours.type == (type >= 0 && type < 5 ? types[type] : SYM_OTHER), "symbol " + name + " type");
    int64_t sec = num(s->getObject("Section"), "Value");
    bool defined = sec > 0 && sec < 0xff00;
    check(defined ? ours.section == u32(sec) : ours.section == NONE, "symbol " + name + " section");

    // Every mapping symbol is in its section's sorted list.
    if (defined && name.size() >= 2 && name[0] == '$' && std::string("atdx").find(name[1]) != std::string::npos) {
      ++mapping_names;
      u64 off = o.relocatable ? ours.addr : ours.addr - o.sections[ours.section].addr;
      const auto &m = o.mappings[ours.section];
      check(std::any_of(m.begin(), m.end(), [&](const Mapping &x) { return x.offset == off && x.data == (name[1] == 'd'); }),
            "mapping symbol " + name + " in its section");
    }
  }
  size_t mappings = 0;
  for (const auto &m : o.mappings) {
    mappings += m.size();
    check(std::is_sorted(m.begin(), m.end(), [](const Mapping &a, const Mapping &b) { return a.offset < b.offset; }),
          "mapping symbols sorted");
  }
  check(mappings == mapping_names, "mapping symbol count");

  // Relocations: the same (offset, type, symbol) triples.
  std::vector<std::tuple<int64_t, int64_t, int64_t>> theirs, ours;
  if (const json::Array *groups = top.getArray("Relocations"))
    for (const json::Value &g : *groups)
      for (const json::Value &r : *g.getAsObject()->getArray("Relocs")) {
        const json::Object *rel = r.getAsObject()->getObject("Relocation");
        int64_t sym = num(rel->getObject("Symbol"), "Value");
        theirs.emplace_back(num(rel, "Offset"), num(rel->getObject("Type"), "Value"), sym);
      }
  for (const auto &list : o.relocs)
    for (const Reloc &r : list)
      ours.emplace_back(int64_t(r.offset), int64_t(r.type), r.symbol == NONE ? 0 : int64_t(r.symbol));
  std::sort(theirs.begin(), theirs.end());
  std::sort(ours.begin(), ours.end());
  check(theirs == ours, "relocations: readobj " + std::to_string(theirs.size()) + ", ours " + std::to_string(ours.size()));

  if (failures)
    return 1;
  std::printf("ok %s\n", argv[1]);
  return 0;
}
