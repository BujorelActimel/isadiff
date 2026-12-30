#include "mir.h"

#include "attribute.h"

#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/MemoryBuffer.h"

#include <unordered_map>

namespace isadiff {

using llvm::StringRef;

namespace {

// Opcodes that produce no bytes in the object.
bool emits_nothing(StringRef op) {
  static const llvm::StringSet<> none = {
      "CFI_INSTRUCTION", "DBG_VALUE",   "DBG_VALUE_LIST", "DBG_LABEL",      "DBG_PHI",        "DBG_INSTR_REF",
      "KILL",            "IMPLICIT_DEF", "EH_LABEL",      "GC_LABEL",       "ANNOTATION_LABEL", "BUNDLE",
      "LIFETIME_START",  "LIFETIME_END", "PSEUDO_PROBE",  "ARITH_FENCE",    "MEMBARRIER",     "FAKE_USE",
      "JUMP_TABLE_DEBUG_INFO"};
  return none.contains(op) || op.starts_with("SEH_");
}

// Instruction flags that come before the opcode.
bool is_flag(StringRef w) {
  static const llvm::StringSet<> flags = {"frame-setup", "frame-destroy", "nnan",     "ninf",      "nsz",
                                          "arcp",        "contract",      "afn",      "reassoc",   "nuw",
                                          "nsw",         "exact",         "nofpexcept", "nomerge", "unpredictable",
                                          "noconvergent", "nusw",         "disjoint", "nneg",      "samesign",
                                          "inbounds",    "renamable",     "killed",   "dead",      "undef"};
  return flags.contains(w);
}

// "(load (s32) from %stack.0, align 4)" etc. One memory operand.
MirMem parse_mem(StringRef s) {
  MirMem m;
  size_t load = s.find("load "), store = s.find("store ");
  m.load = load != StringRef::npos && (store == StringRef::npos || load < store);
  m.store = !m.load && store != StringRef::npos;
  if (size_t p = s.find("(s"); p != StringRef::npos) { // (s32): size in bits
    unsigned bits = 0;
    if (!s.substr(p + 2).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, bits))
      m.size = bits / 8;
  }
  auto index_after = [&](StringRef prefix) {
    size_t p = s.find(prefix);
    int i = -1;
    if (p != StringRef::npos)
      (void)s.substr(p + prefix.size()).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, i);
    return i;
  };
  if (s.contains("%fixed-stack.")) {
    m.base = MEM_FIXED_STACK, m.index = index_after("%fixed-stack.");
  } else if (s.contains("%stack.")) {
    m.base = MEM_STACK, m.index = index_after("%stack.");
  } else if (s.contains("constant-pool")) {
    m.base = MEM_CONST_POOL;
  } else if (s.contains("jump-table")) {
    m.base = MEM_JUMP_TABLE;
  } else if (s.contains("%ir.")) {
    m.base = MEM_IR;
  }
  return m;
}

// One stack object line: "- { id: 0, type: spill-slot, ..., callee-saved-register: '$x21', ..." (may span lines).
MirStackObject parse_stack_object(StringRef s, bool fixed) {
  MirStackObject o;
  o.fixed = fixed;
  if (size_t p = s.find("id:"); p != StringRef::npos)
    (void)s.substr(p + 3).trim().take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, o.id);
  o.spill_slot = s.contains("type: spill-slot");
  if (size_t p = s.find("callee-saved-register: '"); p != StringRef::npos)
    o.callee_saved = s.substr(p + 24).take_until([](char c) { return c == '\''; }).str();
  return o;
}

void parse_body_line(StringRef line, MirFunction &f, const std::unordered_map<u32, u32> &lines, bool &in_bundle) {
  StringRef t = line.trim();
  if (t.empty() || t.starts_with(";") || t.starts_with("successors:") || t.starts_with("liveins:"))
    return;
  // A block header: bb.3.while.body (address-taken, ir-block.while.body):
  if (t.starts_with("bb.") && t.ends_with(":")) {
    MirBlock b;
    StringRef head = t.drop_back().take_until([](char c) { return c == ' ' || c == '('; });
    StringRef props = t.drop_front(head.size()).trim();
    (void)head.drop_front(3).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, b.number);
    StringRef rest = head.drop_front(3).drop_while([](char c) { return c >= '0' && c <= '9'; });
    if (rest.consume_front("."))
      b.name = rest.str();
    b.ir_block = b.name;
    if (size_t p = props.find("ir-block."); p != StringRef::npos)
      b.ir_block = props.substr(p + 9).take_until([](char c) { return c == ',' || c == ')'; }).str();
    b.first = u32(f.insts.size());
    f.blocks.push_back(b);
    return;
  }
  if (t == "}") {
    in_bundle = false;
    return;
  }
  if (f.blocks.empty())
    return;

  MirInst in;
  in.block = u32(f.blocks.size() - 1);
  auto [code, mems] = t.split(" :: ");
  code = code.trim();
  in.text = code.str();
  // Memory operands: "(...)", "(...)" — split at top-level parentheses.
  int depth = 0;
  size_t start = 0;
  for (size_t i = 0; i < mems.size(); ++i) {
    if (mems[i] == '(' && depth++ == 0)
      start = i;
    else if (mems[i] == ')' && --depth == 0)
      in.mem.push_back(parse_mem(mems.slice(start, i + 1)));
  }
  // Defs "a, b = " come first; then flags, then the opcode.
  StringRef rest = code;
  if (size_t eq = rest.find(" = "); eq != StringRef::npos && !rest.take_front(eq).contains('('))
    rest = rest.drop_front(eq + 3);
  while (!rest.empty()) {
    auto [word, after] = rest.split(' ');
    if (word == "frame-setup")
      in.flags |= MIR_FRAME_SETUP;
    else if (word == "frame-destroy")
      in.flags |= MIR_FRAME_DESTROY;
    else if (!is_flag(word))
      break;
    rest = after;
  }
  StringRef opcode = rest.take_until([](char c) { return c == ' ' || c == ','; });
  in.opcode = opcode.str();
  in.emits = !emits_nothing(opcode);
  in.in_bundle = in_bundle;
  if (code.ends_with("{")) // BUNDLE header: the instructions inside emit
    in_bundle = true;

  if (size_t p = code.find("debug-location !"); p != StringRef::npos) {
    u32 n = 0;
    if (!code.substr(p + 16).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, n))
      if (auto it = lines.find(n); it != lines.end())
        in.id = it->second;
  }
  if (size_t p = code.find("%jump-table."); p != StringRef::npos)
    (void)code.substr(p + 12).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, in.jump_table);
  if (size_t p = code.find("%const."); p != StringRef::npos)
    (void)code.substr(p + 7).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, in.const_index);
  f.insts.push_back(std::move(in));
  ++f.blocks.back().count;
}

} // namespace

std::string load_mir(const std::string &path, Mir &out) {
  out = Mir{};
  auto buf = llvm::MemoryBuffer::getFile(path);
  if (!buf)
    return "cannot read " + path + ": " + buf.getError().message();
  StringRef text = (*buf)->getBuffer();

  // The target of the embedded IR module.
  auto quoted_after = [&](StringRef key) {
    size_t p = text.find(key);
    return p == StringRef::npos ? std::string() : text.substr(p + key.size()).split('"').first.str();
  };
  out.triple = quoted_after("target triple = \"");
  out.cpu = quoted_after("\"target-cpu\"=\"");
  out.features = quoted_after("\"target-features\"=\"");

  // Debug locations of the embedded IR module: "!18 = !DILocation(line: 7, ...)".
  // For stamped code, the line is the IR ID.
  std::unordered_map<u32, u32> lines;
  for (StringRef rest = text; !rest.empty();) {
    auto [line, next] = rest.split('\n');
    rest = next;
    StringRef t = line.trim();
    if (!t.starts_with("!") || !t.contains("DILocation(line: "))
      continue;
    u32 n = 0, l = 0;
    if (t.drop_front().take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, n))
      continue;
    size_t p = t.find("line: ");
    if (!t.substr(p + 6).take_while([](char c) { return c >= '0' && c <= '9'; }).getAsInteger(10, l))
      lines[n] = l;
  }

  // Function documents: from "name:" to the end of the document ("...").
  MirFunction *f = nullptr;
  enum { NONE_SECTION, STACK, FIXED_STACK, BODY } section = NONE_SECTION;
  std::string pending; // a stack object entry spanning lines
  bool pending_fixed = false, in_bundle = false;
  auto flush = [&] {
    if (!pending.empty() && f)
      f->stack.push_back(parse_stack_object(pending, pending_fixed));
    pending.clear();
  };
  for (StringRef rest = text; !rest.empty();) {
    auto [line, next] = rest.split('\n');
    rest = next;
    if (line.starts_with("---") || line.starts_with("...")) {
      flush();
      f = nullptr, section = NONE_SECTION;
      continue;
    }
    if (line.starts_with("name:")) {
      out.functions.emplace_back();
      f = &out.functions.back();
      f->name = line.drop_front(5).trim().trim('\'').trim('"').str();
      continue;
    }
    if (!f)
      continue;
    bool top = !line.empty() && line[0] != ' ';
    if (top) {
      flush();
      section = line.starts_with("stack:") ? STACK
                : line.starts_with("fixedStack:") ? FIXED_STACK
                : line.starts_with("body:")       ? BODY
                                                  : NONE_SECTION;
      in_bundle = false;
      continue;
    }
    if (section == STACK || section == FIXED_STACK) {
      if (line.trim().starts_with("- ")) {
        flush();
        pending_fixed = section == FIXED_STACK;
      }
      pending += line.trim().str() + " ";
    } else if (section == BODY) {
      parse_body_line(line, *f, lines, in_bundle);
    }
  }
  flush();
  return "";
}

namespace {

// How many final instructions a MIR instruction becomes at emission, for the
// pseudos the asm printer expands (docs/mir.md). 1 if not listed. Each entry
// is exercised by the corpus; a missing one shows up as unlinked
// instructions in `isadiff check --mir`.
u32 expansion(StringRef op) {
  static const std::unordered_map<std::string, u32> table = {
      {"PseudoCALL", 2}, // RISC-V call: auipc + jalr (tests/corpus/spill.c)
      {"PseudoTAIL", 2}, // RISC-V tail call: auipc + jr (tests/corpus/tail_call.c)
      {"PseudoCALLReg", 2}, // RISC-V call to an outlined function: auipc t0 + jalr t0 (tests/corpus/outline.c)
  };
  auto it = table.find(op.str());
  return it == table.end() ? 1 : it->second;
}

// MIR instructions that become data in the function: their size is the last
// numeric operand ("CONSTPOOL_ENTRY 0, %const.0, 4", "JUMPTABLE_TBB 0, %jump-table.0, 8").
bool data_size(const MirInst &in, u32 &size) {
  StringRef op = in.opcode;
  if (op != "CONSTPOOL_ENTRY" && !op.starts_with("JUMPTABLE_"))
    return false;
  StringRef last = StringRef(in.text).rsplit(',').second.trim();
  return !last.getAsInteger(10, size);
}

bool is_nop(StringRef mnemonic) { return mnemonic == "nop" || mnemonic == "c.nop" || mnemonic == "nop.w"; }

} // namespace

void link_mir(const Machine &m, const Attribution &a, const Mir &mir, MirLinks &out) {
  out = MirLinks{};
  out.fn.assign(m.functions.size(), NONE);
  out.inst.assign(m.insns.size(), NONE);
  out.padding.assign(m.insns.size(), false);
  std::unordered_map<std::string, u32> by_name;
  for (u32 i = 0; i < mir.functions.size(); ++i)
    by_name[mir.functions[i].name] = i;

  for (u32 fi = 0; fi < m.functions.size(); ++fi) {
    const MFunction &f = m.functions[fi];
    auto it = by_name.find(f.name);
    u32 end = f.first + f.count, k = f.first;
    auto where = [&](u32 i) {
      char buf[32];
      std::snprintf(buf, sizeof buf, "+0x%llx: ", (unsigned long long)(m.insns[i].offset - f.offset));
      return f.name + buf + text(m.insns[i]);
    };
    if (it == by_name.end()) {
      for (u32 i = f.first; i < end; ++i)
        out.unlinked.push_back(where(i) + ": no MIR function");
      out.total += f.count;
      continue;
    }
    out.fn[fi] = it->second;
    const MirFunction &mf = mir.functions[it->second];

    for (u32 mi = 0; mi < mf.insts.size() && k < end; ++mi) {
      const MirInst &in = mf.insts[mi];
      if (!in.emits)
        continue;
      // Alignment padding the assembler inserted (not in MIR).
      while (k < end && !m.insns[k].data && is_nop(m.insns[k].mnemonic) && !StringRef(in.opcode).contains("NOP") &&
             !StringRef(in.opcode).contains("HINT"))
        out.padding[k++] = true;
      u32 size = 0;
      if (data_size(in, size)) {
        for (u32 bytes = 0; bytes < size && k < end && m.insns[k].data; ++k)
          bytes += m.insns[k].size, out.inst[k] = mi;
        continue;
      }
      // A pseudo covers up to its expansion; the linker may have relaxed it
      // (RISC-V auipc + jalr -> jal), so later halves must be the jump itself.
      u32 first = k;
      out.inst[k++] = mi;
      for (u32 n = expansion(in.opcode); n > 1 && k < end && !m.insns[k].data && a.ids[k] == a.ids[first] &&
                                          m.insns[k].mnemonic.size() > 0 && m.insns[k].mnemonic[0] == 'j';
           --n, ++k)
        out.inst[k] = mi;
    }
    for (; k < end; ++k) // left over: padding, or not explained by MIR
      if (!m.insns[k].data && is_nop(m.insns[k].mnemonic))
        out.padding[k] = true;

    for (u32 i = f.first; i < end; ++i) {
      if (out.padding[i])
        continue;
      ++out.total;
      if (out.inst[i] == NONE) {
        out.unlinked.push_back(where(i) + ": no MIR instruction left");
        continue;
      }
      const MirInst &in = mf.insts[out.inst[i]];
      // The line table ignores the locations of frame-setup instructions
      // (LLVM's DwarfDebug), so for them the object always says 0.
      u32 id = in.flags & MIR_FRAME_SETUP ? 0 : in.id;
      if (!m.insns[i].data && id != a.ids[i]) {
        out.unlinked.push_back(where(i) + ": MIR " + in.opcode + " has ID " + std::to_string(id) +
                               ", the line table " + std::to_string(a.ids[i]));
        out.inst[i] = NONE;
        continue;
      }
      ++out.linked;
    }
  }
}

const MirStackObject *stack_object(const MirFunction &f, const MirMem &m) {
  if (m.base != MEM_STACK && m.base != MEM_FIXED_STACK)
    return nullptr;
  for (const MirStackObject &o : f.stack)
    if (o.id == m.index && o.fixed == (m.base == MEM_FIXED_STACK))
      return &o;
  return nullptr;
}

} // namespace isadiff
