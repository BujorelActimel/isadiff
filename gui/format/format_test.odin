package format

import "core:encoding/endian"
import "core:log"
import "core:os"
import "core:time"
import vmem "core:mem/virtual"
import "core:testing"

// Written by tests/format/test_format.cpp; run from the repository root.
GOLDEN :: "tests/format/tiny.isadiff"

@(test)
loads_golden :: proc(t: ^testing.T) {
	r, err := load(GOLDEN)
	defer destroy(&r)
	testing.expect_value(t, err, "")
	testing.expect_value(t, len(r.targets), 2)
	testing.expect_value(t, str(&r, r.targets[1].name), "rv32")
	testing.expect_value(t, len(r.functions), 2)
	testing.expect_value(t, str(&r, r.meta.tool), "isadiff test")

	// k on m33: the shift is folded into eor.w, which carries 4 bytes in group 2.
	k_m33 := r.func_targets[2]
	testing.expect_value(t, str(&r, r.functions[k_m33.function].name), "k")
	testing.expect_value(t, k_m33.bytes.total, 16)
	testing.expect_value(t, k_m33.bytes.data, 4)
	testing.expect_value(t, k_m33.bytes.by_reason[.Frame], 4)
	shr := r.ir_lines[k_m33.ir_first + 2]
	testing.expect_value(t, shr.state, Ir_State.Folded)
	testing.expect_value(t, str(&r, r.ir_lines[r.folded[shr.folded_first]].text), "%xor = xor i32 %shr, %a")
	eor := r.mc_lines[k_m33.mc_first + 2]
	testing.expect_value(t, str(&r, eor.text), "eor.w r0, r0, r1, lsr #3")
	testing.expect_value(t, eor.size, 4)
	testing.expect_value(t, r.groups[eor.group].kind, Group_Kind.One_N)
	testing.expect_value(t, r.group_bytes[eor.group * 2 + 1], 4) // rv32: c.srli + c.xor
}

// A real result written by `isadiff build`, if $ISADIFF_RESULT names one:
// it loads and validates, and the load time is logged.
@(test)
loads_result :: proc(t: ^testing.T) {
	path := os.get_env("ISADIFF_RESULT", context.temp_allocator)
	if path == "" {
		return
	}
	start := time.tick_now()
	r, err := load(path)
	elapsed := time.tick_since(start)
	defer destroy(&r)
	testing.expect_value(t, err, "")
	testing.expect(t, len(r.mc_lines) > 0, "no machine lines")
	log.infof("%s: %d targets, %d functions, %d IR lines, %d machine lines, %d groups, loaded in %v",
		path, len(r.targets), len(r.functions), len(r.ir_lines), len(r.mc_lines), len(r.groups), elapsed)
}

// Loads the golden file into memory, lets `corrupt` damage it, and expects an error.
expect_rejected :: proc(t: ^testing.T, corrupt: proc(data: []u8) -> []u8, loc := #caller_location) {
	arena: vmem.Arena
	_ = vmem.arena_init_growing(&arena)
	defer vmem.arena_destroy(&arena)
	data, ferr := os.read_entire_file(GOLDEN, vmem.arena_allocator(&arena))
	testing.expect(t, ferr == nil, "cannot read golden file", loc = loc)
	_, err := parse(corrupt(data), vmem.arena_allocator(&arena))
	testing.expect(t, err != "", "broken file was accepted", loc = loc)
}

@(test)
rejects_broken :: proc(t: ^testing.T) {
	expect_rejected(t, proc(d: []u8) -> []u8 {d[0] = 'X'; return d}) // wrong magic
	expect_rejected(t, proc(d: []u8) -> []u8 {d[8] = FORMAT_MAJOR + 1; return d}) // newer major version
	expect_rejected(t, proc(d: []u8) -> []u8 {return d[:len(d) / 2]}) // truncated
	expect_rejected(t, proc(d: []u8) -> []u8 {
		// Point IR line 2 at a group that doesn't exist.
		n, _ := endian.get_u32(d[12:], .Little)
		for i in 0 ..< int(n) {
			e := d[HEADER_SIZE + i * ENTRY_SIZE:]
			if string(e[:4]) == "IRLN" {
				off, _ := endian.get_u64(e[8:], .Little)
				line := ([^]Ir_Line)(&d[off])
				line[2].group = 99
			}
		}
		return d
	})
}
