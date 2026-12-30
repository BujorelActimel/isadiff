// Loads the binary render file written by the C++ tool (tool/render.cpp).
// The records mirror tool/result.h; sections are sliced straight out of the
// file, then every reference is checked. See docs/format.md.
package format

import "core:encoding/endian"
import "core:fmt"
import "core:mem"
import vmem "core:mem/virtual"
import "core:os"
import "core:slice"

FORMAT_MAJOR :: 0
NONE :: u32(0xFFFF_FFFF) // "no reference"

Str :: struct {
	off, len: u32,
}

Mode :: enum u32 {
	Per_Target_IR,
	Same_IR,
}
Ir_Kind :: enum u32 {
	Function,
	Block,
	Inst,
	End,
}
Ir_State :: enum u32 {
	Code,
	Folded,
	Eliminated,
	Target_Only,
	None,
}
Mc_Kind :: enum u32 {
	Function,
	Code,
	Data,
}
Class :: enum u32 {
	Other,
	Load,
	Store,
	Branch,
	Call,
	Ret,
	Alu,
	Mul,
	Div,
	Move,
	Compare,
}
// Why a machine line has no group. .None: it has one.
Reason :: enum u32 {
	None,
	Frame,
	Spill,
	Reload,
	Copy,
	Layout,
	Const_Pool,
	Jump_Table,
	Target_Only,
	Unknown,
	Outlined, // moved into an OUTLINED_FUNCTION_* by the machine outliner (which drops IR locations)
	Padding,  // alignment padding added by the assembler
	Constant, // a constant materialized once, used by several instructions
	Dropped,  // computation whose IR location a codegen pass dropped (its IR block is known)
}
Group_Kind :: enum u32 {
	One_One,
	One_N,
	N_One,
	N_M,
}
Confidence :: enum u32 {
	Exact,
	Structural,
	Location,
	Block,
}

Bytes :: struct {
	total:      u32, // code + data
	attributed: u32, // code bytes in a group
	data:       u32, // literal pools, jump tables
	by_reason:  [Reason]u32, // code bytes without a group
}

Meta :: struct {
	tool, created: Str,
	mode:          Mode,
	_:             u32,
}

Target :: struct {
	name, triple, cpu, features, flags, compiler: Str,
	bytes:                                        Bytes,
}

File :: struct {
	path:                   Str,
	first_line, line_count: u32, // range in source_lines
}

Loc :: struct {
	file, line, col: u32,
	inlined_at:      u32, // the call site's Loc
}

Function :: struct {
	name:      Str, // linkage name
	demangled: Str, // readable name (C++, Rust); empty if the same or unknown
}

// One function on one target: where its lines are and how big it is.
Func_Target :: struct {
	function, target:   u32,
	ir_first, ir_count: u32, // range in ir_lines
	mc_first, mc_count: u32, // range in mc_lines
	bytes:              Bytes,
}

Ir_Line :: struct {
	target, function:           u32,
	kind:                       Ir_Kind,
	state:                      Ir_State,
	text:                       Str,
	loc, group:                 u32,
	folded_first, folded_count: u32, // range in folded
	info_first, info_count:     u32, // range in infos
}

Mc_Line :: struct {
	addr:                   u64,
	target, function:       u32,
	kind:                   Mc_Kind,
	class:                  Class,
	reason:                 Reason,
	size:                   u32,
	bytes, text:            Str,
	ir, group:              u32,
	info_first, info_count: u32,
}

Group :: struct {
	kind:       Group_Kind,
	confidence: Confidence,
	colour_key: u32,
	loc:        u32,
}

Info :: struct {
	label, value: Str,
}

#assert(size_of(Str) == 8)
#assert(size_of(Bytes) == 68)
#assert(size_of(Meta) == 24)
#assert(size_of(Target) == 116)
#assert(size_of(File) == 16)
#assert(size_of(Loc) == 16)
#assert(size_of(Function) == 16)
#assert(size_of(Func_Target) == 92)
#assert(size_of(Ir_Line) == 48)
#assert(size_of(Mc_Line) == 64)
#assert(size_of(Group) == 16)
#assert(size_of(Info) == 16)

Result :: struct {
	blob:         []u8, // all strings and raw bytes
	meta:         Meta,
	targets:      []Target,
	files:        []File,
	source_lines: []Str,
	locs:         []Loc,
	functions:    []Function,
	func_targets: []Func_Target,
	ir_lines:     []Ir_Line,
	folded:       []u32, // indices of ir_lines
	mc_lines:     []Mc_Line,
	groups:       []Group,
	group_bytes:  []u32, // len(groups) * len(targets), row-major
	infos:        []Info,
	arena:        vmem.Arena, // owns the file and any copies
}

str :: proc(r: ^Result, s: Str) -> string {
	return string(r.blob[s.off:][:s.len])
}

destroy :: proc(r: ^Result) {
	vmem.arena_destroy(&r.arena)
	r^ = {}
}

// Loads and validates a render file. On error, the message is in the temp allocator.
load :: proc(path: string) -> (r: Result, err: string) {
	arena: vmem.Arena
	if vmem.arena_init_growing(&arena) != nil {
		return {}, "out of memory"
	}
	data, ferr := os.read_entire_file(path, vmem.arena_allocator(&arena))
	if ferr != nil {
		vmem.arena_destroy(&arena)
		return {}, fmt.tprintf("cannot read %s: %v", path, ferr)
	}
	r, err = parse(data, vmem.arena_allocator(&arena))
	r.arena = arena
	if err != "" {
		destroy(&r)
	}
	return
}

HEADER_SIZE :: 16
ENTRY_SIZE :: 24

// Slices `data` into the Result's arrays. Copies only when a section's records
// are larger than ours (a newer minor version) or misaligned.
parse :: proc(data: []u8, allocator: mem.Allocator) -> (r: Result, err: string) {
	if len(data) < HEADER_SIZE || string(data[:8]) != "ISADIFF\x00" {
		return {}, "not an isadiff render file"
	}
	major, _ := endian.get_u16(data[8:], .Little)
	if major != FORMAT_MAJOR {
		return {}, fmt.tprintf("unsupported format version %d (expected %d)", major, FORMAT_MAJOR)
	}
	n, _ := endian.get_u32(data[12:], .Little)
	if u64(len(data)) < HEADER_SIZE + u64(n) * ENTRY_SIZE {
		return {}, "truncated section table"
	}

	have_meta := false
	for i in 0 ..< int(n) {
		e := data[HEADER_SIZE + i * ENTRY_SIZE:]
		size, _ := endian.get_u32(e[4:], .Little)
		offset, _ := endian.get_u64(e[8:], .Little)
		count, _ := endian.get_u64(e[16:], .Little)
		if size == 0 || count > u64(len(data)) / u64(size) || offset > u64(len(data)) - count * u64(size) {
			return {}, "section out of bounds (truncated file?)"
		}
		bytes := data[offset:][:count * u64(size)]
		switch string(e[:4]) {
		case "META":
			metas := section(bytes, size, Meta, allocator, &err)
			if len(metas) == 1 {
				r.meta = metas[0]
				have_meta = true
			}
		case "STRS":
			r.blob = bytes
		case "TGTS": r.targets = section(bytes, size, Target, allocator, &err)
		case "FILE": r.files = section(bytes, size, File, allocator, &err)
		case "SRCL": r.source_lines = section(bytes, size, Str, allocator, &err)
		case "LOCS": r.locs = section(bytes, size, Loc, allocator, &err)
		case "FUNC": r.functions = section(bytes, size, Function, allocator, &err)
		case "FTGT": r.func_targets = section(bytes, size, Func_Target, allocator, &err)
		case "IRLN": r.ir_lines = section(bytes, size, Ir_Line, allocator, &err)
		case "FOLD": r.folded = section(bytes, size, u32, allocator, &err)
		case "MCLN": r.mc_lines = section(bytes, size, Mc_Line, allocator, &err)
		case "GRPS": r.groups = section(bytes, size, Group, allocator, &err)
		case "GBYT": r.group_bytes = section(bytes, size, u32, allocator, &err)
		case "INFO": r.infos = section(bytes, size, Info, allocator, &err)
		// Unknown sections (newer minor versions) are ignored.
		}
		if err != "" {
			return {}, err
		}
	}
	if !have_meta {
		return {}, "missing META section"
	}
	return r, validate(&r)
}

@(private)
section :: proc(bytes: []u8, size: u32, $T: typeid, allocator: mem.Allocator, err: ^string) -> []T {
	if int(size) < size_of(T) {
		err^ = "section record too small"
		return nil
	}
	if int(size) == size_of(T) && uintptr(raw_data(bytes)) % align_of(T) == 0 {
		return slice.reinterpret([]T, bytes)
	}
	count := len(bytes) / int(size)
	out := make([]T, count, allocator)
	for i in 0 ..< count {
		mem.copy(&out[i], &bytes[i * int(size)], size_of(T))
	}
	return out
}

// Checks every reference, range and enum value. Returns "" if valid.
validate :: proc(r: ^Result) -> string {
	ok_str :: proc(r: ^Result, s: Str) -> bool {
		return u64(s.off) + u64(s.len) <= u64(len(r.blob))
	}
	ok_ref :: proc(i: u32, n: int) -> bool {
		return i == NONE || int(i) < n
	}
	ok_range :: proc(first, count: u32, n: int) -> bool {
		return u64(first) + u64(count) <= u64(n)
	}

	if !ok_str(r, r.meta.tool) || !ok_str(r, r.meta.created) || r.meta.mode > max(Mode) {
		return "meta: bad value"
	}
	for t in r.targets {
		for s in ([6]Str{t.name, t.triple, t.cpu, t.features, t.flags, t.compiler}) {
			if !ok_str(r, s) {
				return "target: string out of range"
			}
		}
	}
	for f in r.files {
		if !ok_str(r, f.path) || !ok_range(f.first_line, f.line_count, len(r.source_lines)) {
			return "file: out of range"
		}
	}
	for s in r.source_lines {
		if !ok_str(r, s) {
			return "source line: string out of range"
		}
	}
	for l, i in r.locs {
		if int(l.file) >= len(r.files) || (l.inlined_at != NONE && int(l.inlined_at) >= i) {
			return fmt.tprintf("loc %d: bad reference", i)
		}
	}
	for f in r.functions {
		if !ok_str(r, f.name) || !ok_str(r, f.demangled) {
			return "function: string out of range"
		}
	}
	for ft, i in r.func_targets {
		if int(ft.function) >= len(r.functions) || int(ft.target) >= len(r.targets) ||
		   !ok_range(ft.ir_first, ft.ir_count, len(r.ir_lines)) ||
		   !ok_range(ft.mc_first, ft.mc_count, len(r.mc_lines)) {
			return fmt.tprintf("func_target %d: out of range", i)
		}
		for l in r.ir_lines[ft.ir_first:][:ft.ir_count] {
			if l.function != ft.function || l.target != ft.target {
				return fmt.tprintf("func_target %d: IR line belongs elsewhere", i)
			}
		}
		for m in r.mc_lines[ft.mc_first:][:ft.mc_count] {
			if m.function != ft.function || m.target != ft.target {
				return fmt.tprintf("func_target %d: machine line belongs elsewhere", i)
			}
		}
	}
	for l, i in r.ir_lines {
		if int(l.target) >= len(r.targets) || int(l.function) >= len(r.functions) ||
		   l.kind > max(Ir_Kind) || l.state > max(Ir_State) || !ok_str(r, l.text) ||
		   !ok_ref(l.loc, len(r.locs)) ||
		   !ok_range(l.folded_first, l.folded_count, len(r.folded)) ||
		   !ok_range(l.info_first, l.info_count, len(r.infos)) {
			return fmt.tprintf("ir line %d: bad value", i)
		}
		if !ok_ref(l.group, len(r.groups)) {
			return fmt.tprintf("ir.group: index %d out of range", l.group)
		}
	}
	for f in r.folded {
		if int(f) >= len(r.ir_lines) {
			return "folded: index out of range"
		}
	}
	for m, i in r.mc_lines {
		if int(m.target) >= len(r.targets) || int(m.function) >= len(r.functions) ||
		   m.kind > max(Mc_Kind) || m.class > max(Class) || m.reason > max(Reason) ||
		   !ok_str(r, m.bytes) || !ok_str(r, m.text) ||
		   !ok_ref(m.ir, len(r.ir_lines)) || !ok_ref(m.group, len(r.groups)) ||
		   !ok_range(m.info_first, m.info_count, len(r.infos)) {
			return fmt.tprintf("machine line %d: bad value", i)
		}
	}
	for g, i in r.groups {
		if g.kind > max(Group_Kind) || g.confidence > max(Confidence) || !ok_ref(g.loc, len(r.locs)) {
			return fmt.tprintf("group %d: bad value", i)
		}
	}
	if len(r.group_bytes) != len(r.groups) * len(r.targets) {
		return "group_bytes: expected groups x targets entries"
	}
	for info in r.infos {
		if !ok_str(r, info.label) || !ok_str(r, info.value) {
			return "info: string out of range"
		}
	}
	return ""
}
