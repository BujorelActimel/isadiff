// The analysis result: flat arrays of fixed-size records, referenced by index.
// The same records are written to the binary render file (render.cpp), so the
// Odin GUI can use them without parsing. See docs/format.md.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace isadiff {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;

constexpr u32 NONE = 0xFFFFFFFF; // "no reference"

constexpr u16 FORMAT_MAJOR = 0;
constexpr u16 FORMAT_MINOR = 3;

// A string (or raw bytes) in the string blob.
struct Str {
  u32 off = 0, len = 0;
};

enum Mode : u32 { MODE_PER_TARGET_IR, MODE_SAME_IR, MODE_COUNT };
enum IrKind : u32 { IR_FUNCTION, IR_BLOCK, IR_INST, IR_END, IR_KIND_COUNT };
enum IrState : u32 { STATE_CODE, STATE_FOLDED, STATE_ELIMINATED, STATE_TARGET_ONLY, STATE_NONE, STATE_COUNT };
enum McKind : u32 { MC_FUNCTION, MC_CODE, MC_DATA, MC_KIND_COUNT };
enum Class : u32 { CLASS_OTHER, CLASS_LOAD, CLASS_STORE, CLASS_BRANCH, CLASS_CALL, CLASS_RET, CLASS_ALU, CLASS_MUL, CLASS_DIV, CLASS_MOVE, CLASS_COMPARE, CLASS_COUNT };
// Why a machine line has no group. REASON_NONE: it has one.
enum Reason : u32 { REASON_NONE, REASON_FRAME, REASON_SPILL, REASON_RELOAD, REASON_COPY, REASON_LAYOUT, REASON_CONST_POOL, REASON_JUMP_TABLE, REASON_TARGET_ONLY, REASON_UNKNOWN, REASON_OUTLINED, REASON_PADDING, REASON_CONSTANT, REASON_DROPPED, REASON_COUNT };
enum GroupKind : u32 { GROUP_1_1, GROUP_1_N, GROUP_N_1, GROUP_N_M, GROUP_KIND_COUNT };
enum Confidence : u32 { CONF_EXACT, CONF_STRUCTURAL, CONF_LOCATION, CONF_BLOCK, CONF_COUNT };

extern const char *const MODE_NAMES[MODE_COUNT];
extern const char *const IR_KIND_NAMES[IR_KIND_COUNT];
extern const char *const STATE_NAMES[STATE_COUNT];
extern const char *const MC_KIND_NAMES[MC_KIND_COUNT];
extern const char *const CLASS_NAMES[CLASS_COUNT];
extern const char *const REASON_NAMES[REASON_COUNT];
extern const char *const GROUP_KIND_NAMES[GROUP_KIND_COUNT];
extern const char *const CONF_NAMES[CONF_COUNT];

// Byte counts of one function on one target (or of a whole target).
struct Bytes {
  u32 total = 0;      // code + data
  u32 attributed = 0; // code bytes in a group
  u32 data = 0;       // literal pools, jump tables
  u32 by_reason[REASON_COUNT] = {}; // code bytes without a group, per reason
};

struct Meta {
  Str tool, created;
  u32 mode = MODE_PER_TARGET_IR;
  u32 _pad = 0;
};

struct Target {
  Str name, triple, cpu, features, flags, compiler;
  Bytes bytes;
};

struct File {
  Str path;
  u32 first_line = 0, line_count = 0; // range in source_lines
};

struct Loc {
  u32 file = NONE, line = 0, col = 0;
  u32 inlined_at = NONE; // the call site's Loc
};

struct Function {
  Str name;      // linkage name
  Str demangled; // readable name (C++, Rust); "" if the same or unknown
};

// One function on one target: where its lines are and how big it is.
struct FuncTarget {
  u32 function = NONE, target = NONE;
  u32 ir_first = 0, ir_count = 0; // range in ir_lines
  u32 mc_first = 0, mc_count = 0; // range in mc_lines
  Bytes bytes;
};

struct IrLine {
  u32 target = NONE, function = NONE;
  u32 kind = IR_INST, state = STATE_NONE;
  Str text;
  u32 loc = NONE, group = NONE;
  u32 folded_first = 0, folded_count = 0; // range in folded (indices of ir_lines)
  u32 info_first = 0, info_count = 0;     // range in infos
};

struct McLine {
  u64 addr = 0; // offset in the function's section (objects) or address (linked)
  u32 target = NONE, function = NONE;
  u32 kind = MC_CODE, cls = CLASS_OTHER, reason = REASON_NONE, size = 0;
  Str bytes, text;
  u32 ir = NONE, group = NONE;
  u32 info_first = 0, info_count = 0;
};

struct Group {
  u32 kind = GROUP_1_1, confidence = CONF_EXACT;
  u32 colour_key = 0, loc = NONE;
};

struct Info {
  Str label, value;
};

static_assert(sizeof(Str) == 8);
static_assert(sizeof(Bytes) == 68);
static_assert(sizeof(Meta) == 24);
static_assert(sizeof(Target) == 116);
static_assert(sizeof(File) == 16);
static_assert(sizeof(Loc) == 16);
static_assert(sizeof(Function) == 16);
static_assert(sizeof(FuncTarget) == 92);
static_assert(sizeof(IrLine) == 48);
static_assert(sizeof(McLine) == 64);
static_assert(sizeof(Group) == 16);
static_assert(sizeof(Info) == 16);

struct Result {
  std::string blob; // all strings and raw bytes
  Meta meta;
  std::vector<Target> targets;
  std::vector<File> files;
  std::vector<Str> source_lines;
  std::vector<Loc> locs;
  std::vector<Function> functions;
  std::vector<FuncTarget> func_targets;
  std::vector<IrLine> ir_lines;
  std::vector<u32> folded;
  std::vector<McLine> mc_lines;
  std::vector<Group> groups;
  std::vector<u32> group_bytes; // groups.size() * targets.size(), row-major
  std::vector<Info> infos;

  // Adds a string to the blob, once per distinct value.
  Str str(std::string_view s);
  std::string_view view(Str s) const { return std::string_view(blob).substr(s.off, s.len); }

private:
  std::unordered_map<std::string, Str> interned_;
};

// Fills FuncTarget.bytes, Target.bytes and group_bytes from the machine lines.
void compute_bytes(Result &r);

// Checks every reference and count. Returns "" if valid, else the first error.
std::string validate(const Result &r);

// Render file (binary). read_render returns "" on success, else an error.
std::string write_render(const Result &r);
std::string read_render(std::string_view file, Result &out);

// Inspect file (JSON Lines).
std::string write_inspect(const Result &r);

} // namespace isadiff
