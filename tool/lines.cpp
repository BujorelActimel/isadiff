#include "lines.h"

#include "llvm/DebugInfo/DWARF/DWARFContext.h"
#include "llvm/DebugInfo/DWARF/DWARFDebugLine.h"

#include <algorithm>
#include <unordered_map>

namespace isadiff {

using namespace llvm;

namespace {

// The section containing `addr` in a linked image (DWARF has no section
// index there). NONE if none.
u32 section_of(const Object &o, u64 addr) {
  for (u32 i = 0; i < o.sections.size(); ++i) {
    const Section &s = o.sections[i];
    if (s.code && addr >= s.addr && addr < s.addr + s.size)
      return i;
  }
  return NONE;
}

} // namespace

std::string load_lines(const Object &o, LineTable &t) {
  t = LineTable{};
  std::string errors;
  auto collect = [&](Error e) { errors += toString(std::move(e)) + "\n"; };
  auto ctx = DWARFContext::create(*o.obj, DWARFContext::ProcessDebugRelocations::Process, nullptr, "", collect, collect);

  std::unordered_map<std::string, u32> file_index;
  for (const auto &unit : ctx->compile_units()) {
    auto table = ctx->getLineTableForUnit(unit.get(), collect);
    if (!table) {
      collect(table.takeError());
      continue;
    }
    const DWARFDebugLine::LineTable *lt = *table;
    if (!lt)
      continue;
    // Map this unit's DWARF file numbers to the global file list.
    std::vector<u32> files;
    for (u64 f = 0; f <= lt->Prologue.FileNames.size(); ++f) {
      std::string name;
      if (lt->hasFileAtIndex(f) &&
          lt->getFileNameByIndex(f, unit->getCompilationDir(), DILineInfoSpecifier::FileLineInfoKind::AbsoluteFilePath, name)) {
        auto [it, added] = file_index.try_emplace(name, u32(t.files.size()));
        if (added)
          t.files.push_back(name);
        files.push_back(it->second);
      } else {
        files.push_back(NONE);
      }
    }

    u32 base = u32(t.rows.size());
    for (const auto &r : lt->Rows) {
      Row row;
      row.addr = r.Address.Address;
      if (o.relocatable) {
        row.section = r.Address.SectionIndex == object::SectionedAddress::UndefSection ? NONE : u32(r.Address.SectionIndex);
        row.offset = r.Address.Address;
      } else {
        row.section = section_of(o, r.Address.Address);
        row.offset = row.section == NONE ? r.Address.Address : r.Address.Address - o.sections[row.section].addr;
      }
      row.line = r.Line, row.col = r.Column, row.dwarf_file = r.File, row.discriminator = r.Discriminator;
      row.file = r.File < files.size() ? files[r.File] : NONE;
      row.flags = (r.IsStmt ? ROW_STMT : 0) | (r.PrologueEnd ? ROW_PROLOGUE_END : 0) |
                  (r.EpilogueBegin ? ROW_EPILOGUE_BEGIN : 0) | (r.EndSequence ? ROW_END_SEQUENCE : 0);
      t.rows.push_back(row);
    }
    for (const auto &s : lt->Sequences) {
      if (!s.isValid())
        continue;
      Sequence seq;
      seq.first = base + s.FirstRowIndex;
      seq.count = s.LastRowIndex - s.FirstRowIndex;
      seq.section = t.rows[seq.first].section;
      seq.low = t.rows[seq.first].offset;
      seq.high = seq.low + (s.HighPC - s.LowPC);
      t.seqs.push_back(seq);
    }
  }
  std::sort(t.seqs.begin(), t.seqs.end(), [](const Sequence &a, const Sequence &b) {
    return std::tie(a.section, a.low) < std::tie(b.section, b.low);
  });
  return errors;
}

u32 row_for(const LineTable &t, u32 section, u64 offset) {
  // The last sequence starting at or before `offset` in this section.
  auto seq = std::upper_bound(t.seqs.begin(), t.seqs.end(), std::make_pair(section, offset),
                              [](const std::pair<u32, u64> &key, const Sequence &s) {
                                return std::tie(key.first, key.second) < std::tie(s.section, s.low);
                              });
  if (seq == t.seqs.begin())
    return NONE;
  --seq;
  if (seq->section != section || offset >= seq->high)
    return NONE;
  // The last row (before the end-of-sequence row) at or before `offset`.
  auto first = t.rows.begin() + seq->first, last = first + seq->count;
  auto row = std::upper_bound(first, last, offset, [](u64 off, const Row &r) { return off < r.offset; });
  return row == first ? NONE : u32(row - 1 - t.rows.begin());
}

} // namespace isadiff
