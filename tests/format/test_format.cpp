// Builds a tiny hand-made result, writes both files, and checks them against
// the golden files in tests/format/. Also checks the render file round-trips
// and that broken files are rejected.
//
//   test_format <golden dir> [--update]   (--update rewrites the golden files)

#include "result.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace isadiff;
using namespace std::string_view_literals;

namespace {

// add.c, two targets (m33, rv32):
//   1: int add(int a, int b) { return a + b; }
//   2: int k(int a, int b) { return (a ^ (b >> 3)) + 0x12345678; }
// Groups: g0 add 1:1, g1 ret of add 1:1, g2 xor with the shift (folded into
// eor.w on m33) 1:n, g3 the constant add n:m, g4 ret of k (rv32 only).
Result tiny() {
  Result r;
  r.meta = {r.str("isadiff test"), r.str("2026-12-30T00:00:00Z"), MODE_PER_TARGET_IR};
  r.targets.push_back({r.str("m33"), r.str("thumbv8m.main-none-eabi"), r.str("cortex-m33"), r.str(""), r.str("-Oz"), r.str("clang 23.1.7"), {}});
  r.targets.push_back({r.str("rv32"), r.str("riscv32-unknown-elf"), r.str("generic-rv32"), r.str("+m,+c"), r.str("-Oz"), r.str("clang 23.1.7"), {}});

  r.files.push_back({r.str("add.c"), 0, 2});
  r.source_lines.push_back(r.str("int add(int a, int b) { return a + b; }"));
  r.source_lines.push_back(r.str("int k(int a, int b) { return (a ^ (b >> 3)) + 0x12345678; }"));
  enum { L_ADD, L_ADD_RET, L_SHR, L_XOR, L_CONST, L_K_RET };
  r.locs = {{0, 1, 33, NONE}, {0, 1, 25, NONE}, {0, 2, 40, NONE}, {0, 2, 34, NONE}, {0, 2, 46, NONE}, {0, 2, 23, NONE}};

  r.functions = {{r.str("add")}, {r.str("k")}};
  r.groups = {{GROUP_1_1, CONF_EXACT, 0, L_ADD},
              {GROUP_1_1, CONF_EXACT, 1, L_ADD_RET},
              {GROUP_1_N, CONF_STRUCTURAL, 2, L_XOR},
              {GROUP_N_M, CONF_STRUCTURAL, 3, L_CONST},
              {GROUP_1_1, CONF_LOCATION, 4, L_K_RET}};

  auto ir = [&](u32 t, u32 f, u32 kind, const char *text, u32 loc = NONE, u32 group = NONE, u32 state = STATE_CODE) {
    r.ir_lines.push_back({t, f, kind, kind == IR_INST ? state : STATE_NONE, r.str(text), loc, group, 0, 0, 0, 0});
    return u32(r.ir_lines.size() - 1);
  };
  auto mc = [&](u32 t, u32 f, u32 kind, u64 addr, std::string_view bytes, const char *text, u32 cls,
                u32 ir_line = NONE, u32 group = NONE, u32 reason = REASON_NONE) {
    McLine m;
    m.addr = addr, m.target = t, m.function = f, m.kind = kind, m.cls = cls, m.reason = reason;
    m.size = u32(bytes.size()), m.bytes = r.str(bytes), m.text = r.str(text), m.ir = ir_line, m.group = group;
    r.mc_lines.push_back(m);
  };
  auto info = [&](u32 &first, u32 &count, const char *label, const char *value) {
    if (!count)
      first = u32(r.infos.size());
    r.infos.push_back({r.str(label), r.str(value)});
    ++count;
  };
  // Lines of one (function, target) are contiguous: open a range, add lines, close it.
  auto begin = [&](u32 f, u32 t) {
    r.func_targets.push_back({f, t, u32(r.ir_lines.size()), 0, u32(r.mc_lines.size()), 0, {}});
  };
  auto end = [&] {
    FuncTarget &ft = r.func_targets.back();
    ft.ir_count = u32(r.ir_lines.size()) - ft.ir_first;
    ft.mc_count = u32(r.mc_lines.size()) - ft.mc_first;
  };

  for (u32 t = 0; t < 2; ++t) {
    begin(0, t);
    ir(t, 0, IR_FUNCTION, "define i32 @add(i32 %a, i32 %b) {");
    ir(t, 0, IR_BLOCK, "entry:");
    u32 add = ir(t, 0, IR_INST, "%add = add nsw i32 %b, %a", L_ADD, 0);
    u32 ret = ir(t, 0, IR_INST, "ret i32 %add", L_ADD_RET, 1);
    ir(t, 0, IR_END, "}");
    mc(t, 0, MC_FUNCTION, 0, "", "add:", CLASS_OTHER);
    if (t == 0) {
      mc(t, 0, MC_CODE, 0, "\x08\x44", "add r0, r1", CLASS_ALU, add, 0);
      mc(t, 0, MC_CODE, 2, "\x70\x47", "bx lr", CLASS_RET, ret, 1);
    } else {
      mc(t, 0, MC_CODE, 0, "\x2e\x95", "c.add a0, a1", CLASS_ALU, add, 0);
      mc(t, 0, MC_CODE, 2, "\x82\x80", "c.jr ra", CLASS_RET, ret, 1);
    }
    end();
  }

  begin(1, 0); // k on m33: the shift is folded into eor.w
  ir(0, 1, IR_FUNCTION, "define i32 @k(i32 %a, i32 %b) {");
  ir(0, 1, IR_BLOCK, "entry:");
  u32 shr = ir(0, 1, IR_INST, "%shr = lshr i32 %b, 3", L_SHR, 2, STATE_FOLDED);
  u32 xr = ir(0, 1, IR_INST, "%xor = xor i32 %shr, %a", L_XOR, 2);
  u32 cst = ir(0, 1, IR_INST, "%add = add i32 %xor, 305419896", L_CONST, 3);
  u32 ret = ir(0, 1, IR_INST, "ret i32 %add", L_K_RET, NONE, STATE_ELIMINATED);
  info(r.ir_lines[ret].info_first, r.ir_lines[ret].info_count, "note", "return merged into pop {r7, pc}");
  ir(0, 1, IR_END, "}");
  r.ir_lines[shr].folded_first = u32(r.folded.size());
  r.ir_lines[shr].folded_count = 1;
  r.folded.push_back(xr);
  mc(0, 1, MC_FUNCTION, 0, "", "k:", CLASS_OTHER);
  mc(0, 1, MC_CODE, 0, "\x80\xb5", "push {r7, lr}", CLASS_STORE, NONE, NONE, REASON_FRAME);
  mc(0, 1, MC_CODE, 2, "\x80\xea\xd1\x00"sv, "eor.w r0, r0, r1, lsr #3", CLASS_ALU, xr, 2);
  mc(0, 1, MC_CODE, 6, "\x01\x49", "ldr r1, [pc, #4]", CLASS_LOAD, cst, 3);
  info(r.mc_lines.back().info_first, r.mc_lines.back().info_count, "MIR", "tLDRpci");
  mc(0, 1, MC_CODE, 8, "\x08\x44", "add r0, r1", CLASS_ALU, cst, 3);
  mc(0, 1, MC_CODE, 10, "\x80\xbd", "pop {r7, pc}", CLASS_RET, NONE, NONE, REASON_FRAME);
  mc(0, 1, MC_DATA, 12, "\x78\x56\x34\x12", ".word 0x12345678", CLASS_OTHER);
  end();

  begin(1, 1); // k on rv32: the shift has its own instruction
  ir(1, 1, IR_FUNCTION, "define i32 @k(i32 %a, i32 %b) {");
  ir(1, 1, IR_BLOCK, "entry:");
  shr = ir(1, 1, IR_INST, "%shr = lshr i32 %b, 3", L_SHR, 2);
  xr = ir(1, 1, IR_INST, "%xor = xor i32 %shr, %a", L_XOR, 2);
  cst = ir(1, 1, IR_INST, "%add = add i32 %xor, 305419896", L_CONST, 3);
  ret = ir(1, 1, IR_INST, "ret i32 %add", L_K_RET, 4);
  ir(1, 1, IR_END, "}");
  mc(1, 1, MC_FUNCTION, 0, "", "k:", CLASS_OTHER);
  mc(1, 1, MC_CODE, 0, "\x8d\x81", "c.srli a1, 3", CLASS_ALU, shr, 2);
  mc(1, 1, MC_CODE, 2, "\x2d\x8d", "c.xor a0, a1", CLASS_ALU, xr, 2);
  mc(1, 1, MC_CODE, 4, "\xb7\x55\x34\x12", "lui a1, 74565", CLASS_ALU, cst, 3);
  mc(1, 1, MC_CODE, 8, "\x93\x85\x85\x67", "addi a1, a1, 1656", CLASS_ALU, cst, 3);
  mc(1, 1, MC_CODE, 12, "\x2e\x95", "c.add a0, a1", CLASS_ALU, cst, 3);
  mc(1, 1, MC_CODE, 14, "\x82\x80", "c.jr ra", CLASS_RET, ret, 4);
  end();

  compute_bytes(r);
  return r;
}

int failures = 0;

void check(bool ok, const std::string &what) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
  }
}

std::string slurp(const std::string &path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void spit(const std::string &path, const std::string &data) {
  std::ofstream(path, std::ios::binary) << data;
}

// Expects read_render to fail with a message containing `expect`.
void rejects(const std::string &file, const char *expect, const char *what) {
  Result r;
  std::string err = read_render(file, r);
  check(err.find(expect) != std::string::npos, std::string(what) + ": got \"" + err + "\"");
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: test_format <golden dir> [--update]\n");
    return 2;
  }
  std::string dir = argv[1];
  bool update = argc > 2 && std::strcmp(argv[2], "--update") == 0;

  Result r = tiny();
  check(validate(r).empty(), "tiny result is valid: " + validate(r));
  std::string render = write_render(r), inspect = write_inspect(r);

  if (update) {
    spit(dir + "/tiny.isadiff", render);
    spit(dir + "/tiny.isadiff.jsonl", inspect);
    std::printf("updated golden files in %s\n", dir.c_str());
    return 0;
  }
  check(render == slurp(dir + "/tiny.isadiff"), "render file equals golden tiny.isadiff");
  check(inspect == slurp(dir + "/tiny.isadiff.jsonl"), "inspect file equals golden tiny.isadiff.jsonl");

  Result back;
  std::string err = read_render(render, back);
  check(err.empty(), "render file reads back: " + err);
  check(write_render(back) == render, "render file round-trips");

  std::string bad = render;
  bad[0] = 'X';
  rejects(bad, "not an isadiff render file", "wrong magic");
  bad = render;
  bad[8] = char(FORMAT_MAJOR + 1);
  rejects(bad, "unsupported format version", "newer major version");
  rejects(render.substr(0, render.size() / 2), "out of bounds", "truncated file");
  Result broken = r;
  broken.ir_lines[2].group = 99;
  rejects(write_render(broken), "ir.group: index 99 out of range", "out-of-range index");

  if (failures)
    return 1;
  std::printf("ok\n");
  return 0;
}
