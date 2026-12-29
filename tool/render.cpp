// Render file: header, section table, sections. Each section is an array of
// fixed-size records (the structs in result.h), 8-byte aligned. Little-endian.
//
//   char magic[8] = "ISADIFF\0"; u16 major, minor; u32 section_count;
//   section_count x { u32 tag; u32 record_size; u64 offset; u64 count; }

#include "result.h"

#include <cstring>

namespace isadiff {

namespace {

constexpr char MAGIC[8] = {'I', 'S', 'A', 'D', 'I', 'F', 'F', 0};
constexpr size_t HEADER_SIZE = 16, ENTRY_SIZE = 24;

constexpr u32 tag(const char (&s)[5]) {
  return u32(u8(s[0])) | u32(u8(s[1])) << 8 | u32(u8(s[2])) << 16 | u32(u8(s[3])) << 24;
}

// Calls f(tag, vector) for every section with a vector, in file order.
template <typename R, typename F> void for_each_section(R &r, F f) {
  f(tag("TGTS"), r.targets);
  f(tag("FILE"), r.files);
  f(tag("SRCL"), r.source_lines);
  f(tag("LOCS"), r.locs);
  f(tag("FUNC"), r.functions);
  f(tag("FTGT"), r.func_targets);
  f(tag("IRLN"), r.ir_lines);
  f(tag("FOLD"), r.folded);
  f(tag("MCLN"), r.mc_lines);
  f(tag("GRPS"), r.groups);
  f(tag("GBYT"), r.group_bytes);
  f(tag("INFO"), r.infos);
}

void put(std::string &out, const void *p, size_t n) { out.append(static_cast<const char *>(p), n); }
template <typename T> void put(std::string &out, T v) { put(out, &v, sizeof v); }
void align8(std::string &out) { out.resize((out.size() + 7) & ~size_t(7), '\0'); }

template <typename T> T get(const char *p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

} // namespace

std::string write_render(const Result &r) {
  struct Entry {
    u32 tag, size;
    const void *data;
    u64 count;
  };
  std::vector<Entry> entries;
  entries.push_back({tag("META"), u32(sizeof(Meta)), &r.meta, 1});
  for_each_section(r, [&](u32 t, const auto &v) {
    entries.push_back({t, u32(sizeof(v[0])), v.data(), v.size()});
  });
  entries.push_back({tag("STRS"), 1, r.blob.data(), r.blob.size()});

  std::string out;
  put(out, MAGIC, sizeof MAGIC);
  put(out, FORMAT_MAJOR);
  put(out, FORMAT_MINOR);
  put(out, u32(entries.size()));
  size_t table = out.size();
  out.resize(table + entries.size() * ENTRY_SIZE);
  align8(out);
  for (size_t i = 0; i < entries.size(); ++i) {
    const Entry &e = entries[i];
    u64 offset = out.size();
    put(out, e.data, e.size * e.count);
    align8(out);
    char *p = out.data() + table + i * ENTRY_SIZE;
    std::memcpy(p, &e.tag, 4);
    std::memcpy(p + 4, &e.size, 4);
    std::memcpy(p + 8, &offset, 8);
    std::memcpy(p + 16, &e.count, 8);
  }
  return out;
}

std::string read_render(std::string_view f, Result &r) {
  r = Result{};
  if (f.size() < HEADER_SIZE || std::memcmp(f.data(), MAGIC, sizeof MAGIC) != 0)
    return "not an isadiff render file";
  u16 major = get<u16>(f.data() + 8);
  if (major != FORMAT_MAJOR)
    return "unsupported format version " + std::to_string(major) + " (expected " + std::to_string(FORMAT_MAJOR) + ")";
  u32 n = get<u32>(f.data() + 12);
  if (f.size() < HEADER_SIZE + u64(n) * ENTRY_SIZE)
    return "truncated section table";

  std::string err;
  // Copies a section into `v`. Records may be larger than we know (newer
  // minor version): extra fields are ignored.
  auto load = [&](const char *e, auto &v) {
    using T = std::decay_t<decltype(v[0])>;
    u32 size = get<u32>(e + 4);
    u64 offset = get<u64>(e + 8), count = get<u64>(e + 16);
    if (size < sizeof(T))
      return void(err = "section record too small");
    if (count > f.size() / size || offset > f.size() - count * size)
      return void(err = "section out of bounds (truncated file?)");
    v.resize(count);
    for (u64 i = 0; i < count; ++i)
      std::memcpy(&v[i], f.data() + offset + i * size, sizeof(T));
  };
  bool have_meta = false;
  for (u32 i = 0; i < n && err.empty(); ++i) {
    const char *e = f.data() + HEADER_SIZE + i * ENTRY_SIZE;
    u32 t = get<u32>(e);
    if (t == tag("META")) {
      std::vector<Meta> m;
      load(e, m);
      if (err.empty() && m.size() == 1)
        r.meta = m[0], have_meta = true;
    } else if (t == tag("STRS")) {
      std::vector<char> s;
      load(e, s);
      r.blob.assign(s.begin(), s.end());
    } else {
      for_each_section(r, [&](u32 tt, auto &v) {
        if (tt == t)
          load(e, v);
      });
    }
  }
  if (err.empty() && !have_meta)
    err = "missing META section";
  if (err.empty())
    err = validate(r);
  return err;
}

} // namespace isadiff
