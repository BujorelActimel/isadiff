// Side panels with microui, drawn by raylib: the function picker (#25), the
// inspector (#27) and the summary (#28).
package main

import "core:fmt"
import "core:path/filepath"
import "core:slice"
import "core:strings"
import mu "vendor:microui"
import rl "vendor:raylib"
import "format"

mu_text_width :: proc(font: mu.Font, str: string) -> i32 {
	return i32(measure(strings.clone_to_cstring(str, context.temp_allocator)))
}

mu_text_height :: proc(font: mu.Font) -> i32 {
	return i32(line_h - 2)
}

// Draws microui's commands with raylib.
mu_render :: proc(ctx: ^mu.Context) {
	clipping := false
	cmd: ^mu.Command
	for variant in mu.next_command_iterator(ctx, &cmd) {
		switch c in variant {
		case ^mu.Command_Text:
			draw_text(strings.clone_to_cstring(c.str, context.temp_allocator), {f32(c.pos.x), f32(c.pos.y)}, transmute(rl.Color)c.color)
		case ^mu.Command_Rect:
			rl.DrawRectangle(c.rect.x, c.rect.y, c.rect.w, c.rect.h, transmute(rl.Color)c.color)
		case ^mu.Command_Icon:
			glyph: cstring = c.id == .CLOSE ? "x" : c.id == .CHECK ? "x" : c.id == .COLLAPSED ? ">" : c.id == .EXPANDED ? "v" : ""
			draw_text(glyph, {f32(c.rect.x + c.rect.w / 2 - 4), f32(c.rect.y + 1)}, transmute(rl.Color)c.color)
		case ^mu.Command_Clip:
			if clipping do rl.EndScissorMode()
			rl.BeginScissorMode(c.rect.x, c.rect.y, c.rect.w, c.rect.h)
			clipping = true
		case ^mu.Command_Jump:
		}
	}
	if clipping do rl.EndScissorMode()
}

// Feeds raylib's input to microui.
mu_input :: proc(ctx: ^mu.Context) {
	m := inp.mouse
	mu.input_mouse_move(ctx, i32(m.x), i32(m.y))
	if inp.wheel != 0 do mu.input_scroll(ctx, 0, i32(-inp.wheel * 30))
	if inp.pressed do mu.input_mouse_down(ctx, i32(m.x), i32(m.y), .LEFT)
	if inp.released do mu.input_mouse_up(ctx, i32(m.x), i32(m.y), .LEFT)
	keys := [?]struct {r: rl.KeyboardKey, m: mu.Key}{
		{.LEFT_SHIFT, .SHIFT}, {.RIGHT_SHIFT, .SHIFT}, {.LEFT_CONTROL, .CTRL}, {.BACKSPACE, .BACKSPACE},
		{.ENTER, .RETURN}, {.LEFT, .LEFT}, {.RIGHT, .RIGHT},
	}
	for k in keys {
		if key_pressed(k.r) do mu.input_key_down(ctx, k.m)
		if key_released(k.r) do mu.input_key_up(ctx, k.m)
	}
	if inp.ntext > 0 do mu.input_text(ctx, string(inp.text[:inp.ntext]))
}

// Bytes of a function on each target (-1: not on that target).
function_bytes :: proc(r: ^format.Result, f: u32) -> []int {
	out := make([]int, len(r.targets), context.temp_allocator)
	for &b in out do b = -1
	for ft in r.func_targets do if ft.function == f do out[ft.target] = max(out[ft.target], 0) + int(ft.bytes.total)
	return out
}

// mu.window ends the window at the end of the scope it is called in, so the
// contents must be drawn inside that scope (the `if` block).
picker_window :: proc(st: ^State, rect: mu.Rect) {
	if mu.window(&st.mu, "Functions (f)", rect, {.NO_CLOSE}) {
		picker_body(st)
	}
}

picker_body :: proc(st: ^State) {
	ctx := &st.mu
	mu.layout_row(ctx, {-1}, 0)
	if .SUBMIT in mu.textbox(ctx, st.search[:], &st.search_len) do mu.set_focus(ctx, ctx.last_id)
	filter := string(st.search[:st.search_len])
	r := &st.result
	// Columns padded as strings (monospace font): name, bytes per target, difference.
	row :: proc(r: ^format.Result, name: string, cells: []string) -> string {
		n := shorten(name, 24)
		s := fmt.tprintf("%-24s", n)
		for c in cells do s = fmt.tprintf("%s %6s", s, c)
		return s
	}
	cells := make([dynamic]string, context.temp_allocator)
	for t in r.targets do append(&cells, format.str(r, t.name))
	if len(r.targets) > 1 do append(&cells, "diff")
	mu.label(ctx, row(r, "  function (bytes)", cells[:]))
	for _, fi in r.functions {
		name := function_name(r, u32(fi))
		if filter != "" && !strings.contains(name, filter) do continue
		bytes := function_bytes(r, u32(fi))
		clear(&cells)
		for b in bytes do append(&cells, b < 0 ? "-" : fmt.tprintf("%d", b))
		if len(bytes) > 1 do append(&cells, bytes[0] >= 0 && bytes[1] >= 0 ? fmt.tprintf("%+d", bytes[1] - bytes[0]) : "")
		label := row(r, fmt.tprintf("%s %s", u32(fi) == st.function ? ">" : " ", name), cells[:])
		if .SUBMIT in mu.button(ctx, label, .NONE, {}) do go_to_function(st, u32(fi))
		if u32(fi) == st.function && st.picker_follow {
			// Scroll the list so that the current function is in view.
			cnt := mu.get_current_container(ctx)
			rr := ctx.last_rect
			if rr.y < cnt.body.y do cnt.scroll.y -= cnt.body.y - rr.y
			else if rr.y + rr.h > cnt.body.y + cnt.body.h do cnt.scroll.y += rr.y + rr.h - (cnt.body.y + cnt.body.h)
			st.picker_follow = false
		}
	}
}

inspector_window :: proc(st: ^State, rect: mu.Rect) {
	if mu.window(&st.mu, "Details (i)", rect, {.NO_CLOSE}) {
		inspector_body(st)
	}
}

inspector_body :: proc(st: ^State) {
	ctx := &st.mu
	mu.layout_row(ctx, {-1}, 0)
	p := st.selected_pane
	if p == nil || st.selected_line < 0 {
		mu.text(ctx, "How to read this:")
		mu.text(ctx, "Each colour is one piece of the program: the same colour in the source, IR and machine code panes, on every target. Hover a line to light up its piece everywhere; click it for details here.")
		mu.text(ctx, "Grey lines with a tag on the right have no IR origin (frame, spill, copy, ...): the tag says why. In the IR panes, 'folded' means the instruction has no code of its own because another instruction absorbed it.")
		mu.text(ctx, "Keys: n / p next / previous piece, u next code without an IR origin, f function list, s summary.")
		return
	}
	r := &st.result
	l := p.lines[st.selected_line]
	if l.ref == format.NONE do return
	loc_text :: proc(r: ^format.Result, loc: u32) -> string {
		s := ""
		for l := loc; l != format.NONE; l = r.locs[l].inlined_at {
			x := r.locs[l]
			s = fmt.tprintf("%s%s%s:%d:%d", s, s == "" ? "" : "\n  inlined into ", filepath.base(format.str(r, r.files[x.file].path)), x.line, x.col)
		}
		return s
	}
	heading :: proc(ctx: ^mu.Context, s: string) {
		mu.label(ctx, s)
	}
	switch p.kind {
	case .Source:
		heading(ctx, fmt.tprintf("SOURCE LINE %s", l.gutter))
		mu.text(ctx, string(l.text))
	case .IR:
		ir := r.ir_lines[l.ref]
		shared := l.refs != nil
		heading(ctx, shared ? "IR INSTRUCTION  (the same on every target)" : fmt.tprintf("IR INSTRUCTION  (%s)", format.str(r, r.targets[ir.target].name)))
		mu.text(ctx, format.str(r, ir.text))
		if ir.loc != format.NONE do mu.text(ctx, fmt.tprintf("from source %s", loc_text(r, ir.loc)))
		// Its fate on each target (one target unless the pane is shared).
		refs := shared ? l.refs : []u32{l.ref}
		for rf in refs do if rf != format.NONE {
			x := r.ir_lines[rf]
			fate := ""
			switch x.state {
			case .Code: fate = "has machine code (the lines of the same colour)"
			case .Folded: fate = "no code of its own: folded into the instruction below, which does its work too"
			case .Eliminated: fate = "no machine code: removed during code generation"
			case .Target_Only: fate = "has machine code, but no matching IR on the other targets"
			case .None:
			}
			if fate == "" do continue
			mu.text(ctx, shared ? fmt.tprintf("%s: %s", format.str(r, r.targets[x.target].name), fate) : fate)
			for k in x.folded_first ..< x.folded_first + x.folded_count {
				into := r.folded[k]
				if .SUBMIT in mu.button(ctx, fmt.tprintf("go to: %s", format.str(r, r.ir_lines[into].text)), .NONE, {}) {
					select_ref(st, .IR, int(x.target), into)
				}
			}
		}
	case .Machine:
		m := r.mc_lines[l.ref]
		heading(ctx, fmt.tprintf("MACHINE INSTRUCTION  (%s)", format.str(r, r.targets[m.target].name)))
		hex := ""
		for b in transmute([]u8)format.str(r, m.bytes) do hex = fmt.tprintf("%s%02x", hex, b)
		mu.text(ctx, format.str(r, m.text))
		mu.text(ctx, fmt.tprintf("%d bytes at 0x%x (%s), kind: %v", m.size, m.addr, hex, m.class))
		if m.kind == .Data {
			mu.text(ctx, "data inside the function (constant pool or jump table)")
		} else if m.ir != format.NONE {
			ir := r.ir_lines[m.ir]
			mu.text(ctx, fmt.tprintf("from IR: %s", format.str(r, ir.text)))
			if ir.loc != format.NONE do mu.text(ctx, fmt.tprintf("from source %s", loc_text(r, ir.loc)))
		}
		if m.group == format.NONE && m.kind == .Code do mu.text(ctx, fmt.tprintf("no IR origin. %s", REASON_TEXT[m.reason]))
	}
	if l.group != format.NONE {
		heading(ctx, "MATCHED ACROSS TARGETS")
		for t, ti in r.targets {
			n := 0
			for m in r.mc_lines do if m.group == l.group && int(m.target) == ti do n += 1
			mu.text(ctx, fmt.tprintf("%s: %d instruction%s, %d bytes", format.str(r, t.name), n, n == 1 ? "" : "s", r.group_bytes[int(l.group) * len(r.targets) + ti]))
		}
		mu.text(ctx, CONFIDENCE_TEXT[r.groups[l.group].confidence])
	}
	// Everything else the analysis recorded (MIR opcode, stack slot, ...).
	first, count: u32
	if p.kind == .IR do first, count = r.ir_lines[l.ref].info_first, r.ir_lines[l.ref].info_count
	if p.kind == .Machine do first, count = r.mc_lines[l.ref].info_first, r.mc_lines[l.ref].info_count
	if count > 0 {
		heading(ctx, "FROM THE ANALYSIS")
		for k in first ..< first + count do mu.text(ctx, fmt.tprintf("%s: %s", info_label(format.str(r, r.infos[k].label)), format.str(r, r.infos[k].value)))
	}
}

// microui's colours, matched to the panes.
mu_theme :: proc(ctx: ^mu.Context) {
	c :: proc(x: rl.Color) -> mu.Color {return transmute(mu.Color)x}
	s := &ctx._style
	s.colors[.TEXT] = c(TEXT)
	s.colors[.BORDER] = c(RULE)
	s.colors[.WINDOW_BG] = c(PANEL)
	s.colors[.TITLE_BG] = c({30, 32, 37, 255})
	s.colors[.TITLE_TEXT] = c(TEXT)
	s.colors[.BUTTON] = c({44, 47, 54, 255})
	s.colors[.BUTTON_HOVER] = c({60, 64, 74, 255})
	s.colors[.BUTTON_FOCUS] = c({74, 79, 92, 255})
	s.colors[.BASE] = c(BG)
	s.colors[.BASE_HOVER] = c({30, 32, 37, 255})
	s.colors[.BASE_FOCUS] = c({34, 36, 42, 255})
	s.colors[.SCROLL_BASE] = c({30, 32, 37, 255})
	s.colors[.SCROLL_THUMB] = c({70, 74, 84, 255})
	s.padding = 6
	s.spacing = 3
}

Summary_Sort :: enum {
	Delta,
	Name,
	Size,
	Coverage,
}

summary_window :: proc(st: ^State, rect: mu.Rect) {
	if mu.window(&st.mu, "Summary (s)", rect) {
		summary_body(st)
	} else {
		st.show_summary = false // closed with its x
	}
}

summary_body :: proc(st: ^State) {
	ctx := &st.mu
	r := &st.result
	nt := len(r.targets)
	// Per target: where the bytes go, as a bar (colours as in the panes).
	for t in r.targets {
		mu.layout_row(ctx, {120, -1}, 18)
		code := t.bytes.total - t.bytes.data
		mu.label(ctx, fmt.tprintf("%s: %d B", format.str(r, t.name), code))
		bar := mu.layout_next(ctx)
		x := bar.x
		seg :: proc(ctx: ^mu.Context, x: ^i32, bar: mu.Rect, bytes, total: u32, c: rl.Color) {
			w := i32(f32(bar.w) * f32(bytes) / f32(max(total, 1)))
			mu.draw_rect(ctx, {x^, bar.y, w, bar.h}, transmute(mu.Color)c)
			x^ += w
		}
		seg(ctx, &x, bar, t.bytes.attributed, t.bytes.total, ORIGIN_COLOUR)
		for reason in format.Reason do if reason != .None {
			c := REASON_COLOUR[reason]
			c.a = 255
			seg(ctx, &x, bar, t.bytes.by_reason[reason], t.bytes.total, c)
		}
		seg(ctx, &x, bar, t.bytes.data, t.bytes.total, DATA_COLOUR)
	}
	// Legend: only the kinds of bytes that occur.
	{
		Item :: struct {c: rl.Color, s: string}
		items := make([dynamic]Item, context.temp_allocator)
		append(&items, Item{ORIGIN_COLOUR, "with IR origin"})
		for reason in format.Reason do if reason != .None {
			n: u32 = 0
			for t in r.targets do n += t.bytes.by_reason[reason]
			if n > 0 do append(&items, Item{REASON_COLOUR[reason], string(REASON_TAG[reason])})
		}
		append(&items, Item{DATA_COLOUR, "data"})
		// In rows that fit the window, each square with its label.
		avail := mu.get_current_container(ctx).body.w - 20
		for start := 0; start < len(items); {
			widths := make([dynamic]i32, context.temp_allocator)
			used: i32 = 0
			end := start
			for end < len(items) {
				w := 12 + mu_text_width(nil, items[end].s) + 18
				if end > start && (used + w > avail || end - start == 8) do break // microui: at most 16 widths a row
				append(&widths, 12, w - 12)
				used += w
				end += 1
			}
			mu.layout_row(ctx, widths[:], i32(line_h))
			for it in items[start:end] {
				sq := mu.layout_next(ctx)
				mu.draw_rect(ctx, {sq.x, sq.y + sq.h / 2 - 5, 10, 10}, transmute(mu.Color)it.c)
				mu.label(ctx, it.s)
			}
			start = end
		}
	}
	mu.layout_row(ctx, {170, 220, 150, -1}, 0)
	mu.checkbox(ctx, "with a difference", &st.only_delta)
	mu.checkbox(ctx, "with unmatched IR", &st.only_target_only)
	if .SUBMIT in mu.button(ctx, fmt.tprintf("sort: %v", st.sort)) do st.sort = Summary_Sort((int(st.sort) + 1) % len(Summary_Sort))
	mu.label(ctx, "click a row to go there")
	{
		header := fmt.tprintf("%-28s", "function")
		for t in r.targets do header = fmt.tprintf("%s %7s", header, format.str(r, t.name))
		if nt > 1 do header = fmt.tprintf("%s %7s", header, "diff")
		header = fmt.tprintf("%s %7s", header, "origin")
		mu.layout_row(ctx, {-1}, 0)
		mu.label(ctx, header)
	}

	rows := make([dynamic]u32, context.temp_allocator)
	target_only := make([]bool, len(r.functions), context.temp_allocator)
	for l in r.ir_lines do if l.state == .Target_Only do target_only[l.function] = true
	for _, f in r.functions {
		b := function_bytes(r, u32(f))
		if st.only_delta && (nt < 2 || b[0] == b[nt - 1]) do continue
		if st.only_target_only && !target_only[f] do continue
		append(&rows, u32(f))
	}
	coverage :: proc(r: ^format.Result, f: u32) -> f32 {
		a, c: u32
		for ft in r.func_targets do if ft.function == f {a += ft.bytes.attributed; c += ft.bytes.total - ft.bytes.data}
		return c > 0 ? 100 * f32(a) / f32(c) : 100
	}
	context.user_ptr = st
	slice.sort_by(rows[:], proc(a, b: u32) -> bool {
		st := (^State)(context.user_ptr)
		r := &st.result
		ba, bb := function_bytes(r, a), function_bytes(r, b)
		n := len(ba)
		switch st.sort {
		case .Name: return function_name(r, a) < function_name(r, b)
		case .Size: return max(ba[0], ba[n - 1]) > max(bb[0], bb[n - 1])
		case .Coverage: return coverage(r, a) < coverage(r, b)
		case .Delta: return abs(ba[n - 1] - ba[0]) > abs(bb[n - 1] - bb[0])
		}
		return false
	})
	mu.layout_row(ctx, {-1}, 0)
	for f in rows {
		b := function_bytes(r, f)
		name := function_name(r, f)
		label := fmt.tprintf("%-28s", shorten(name, 28))
		for x in b do label = fmt.tprintf("%s %7s", label, x < 0 ? "-" : fmt.tprintf("%d", x))
		// Odin pads numbers with zeros when given a width: format first, then pad the string.
		if nt > 1 do label = fmt.tprintf("%s %7s", label, fmt.tprintf("%+d", max(b[nt - 1], 0) - max(b[0], 0)))
		label = fmt.tprintf("%s %7s", label, fmt.tprintf("%.1f%%", coverage(r, f)))
		if target_only[f] do label = fmt.tprintf("%s  unmatched IR", label)
		if .SUBMIT in mu.button(ctx, label, .NONE, {}) do go_to_function(st, f)
	}
}

// A function's readable name: demangled (C++, Rust) if there is one.
function_name :: proc(r: ^format.Result, f: u32) -> string {
	fn := r.functions[f]
	return fn.demangled.len > 0 ? format.str(r, fn.demangled) : format.str(r, fn.name)
}

ORIGIN_COLOUR :: rl.Color{90, 170, 100, 255}
DATA_COLOUR :: rl.Color{90, 94, 104, 255}

help_window :: proc(st: ^State, rect: mu.Rect) {
	if mu.window(&st.mu, "Help (h)", rect) {
		help_body(st)
	} else {
		st.show_help = false // closed with its x
	}
}

// A coloured square, then a label and a sentence.
legend_row :: proc(ctx: ^mu.Context, c: rl.Color, label, text: string) {
	mu.layout_row(ctx, {14, 110, -1}, 0)
	sq := mu.layout_next(ctx)
	mu.draw_rect(ctx, {sq.x + 2, sq.y + 4, 10, 10}, transmute(mu.Color)c)
	mu.label(ctx, label)
	mu.text(ctx, text)
}

help_body :: proc(st: ^State) {
	ctx := &st.mu
	section :: proc(ctx: ^mu.Context, s: string) {
		mu.layout_row(ctx, {-1}, 0)
		mu.label(ctx, s)
	}
	section(ctx, "WHAT YOU SEE")
	mu.layout_row(ctx, {-1}, 0)
	mu.text(ctx, "One function at a time: its source, its LLVM IR (one pane per target, or one shared pane when every target has the same IR) and its machine code per target, with each instruction's address and size in bytes.")
	mu.text(ctx, "Each colour is one piece of the program, matched across panes and targets: the source line, the IR instructions made from it, and the machine instructions made from those. Hover a line to light its piece up everywhere; the status bar at the bottom says what it is. Click a line for the details panel.")
	section(ctx, "MACHINE CODE WITHOUT AN IR ORIGIN (grey text, a tag on the right)")
	for reason in format.Reason do if reason != .None && reason != .Target_Only && reason != .Unknown {
		legend_row(ctx, REASON_COLOUR[reason], string(REASON_TAG[reason]), REASON_TEXT[reason])
	}
	legend_row(ctx, REASON_COLOUR[.Const_Pool], "data", "bytes inside the function that are data, not instructions (constant pool or jump table)")
	section(ctx, "IR INSTRUCTIONS WITHOUT MACHINE CODE")
	legend_row(ctx, {200, 200, 120, 255}, "folded", "another instruction does its work too (e.g. a shift folded into an Arm operand: eor.w r0, r0, r1, lsr #3); 'folded on m33' when only some targets fold it")
	legend_row(ctx, {200, 200, 120, 255}, "no code", "removed during code generation (phis become register copies, casts vanish)")
	legend_row(ctx, REASON_COLOUR[.Target_Only], "no match", "has machine code, but no matching IR on the other targets")
	section(ctx, "SOURCE")
	legend_row(ctx, {190, 170, 250, 255}, "inlined xN", "this line's code is in several places (inlined, or in several functions); hover for the list, click to visit them one by one")
	section(ctx, "MARKS")
	mu.layout_row(ctx, {-1}, 0)
	mu.text(ctx, "A small coloured bar at the right of a line is a tag that did not fit: hover the line to read it in the status bar. Arrows left of the machine code addresses are jumps (bright for the branch under the mouse); a thin rule marks where a branch lands.")
	section(ctx, "KEYS AND MOUSE")
	keys := [?][2]string{
		{"[  ]", "previous / next function"},
		{"f", "function list (type to search)"},
		{"s", "summary: bytes per function and target, where the bytes go"},
		{"i", "details panel"},
		{"n  p", "next / previous piece in the pane under the mouse"},
		{"u", "next machine code without an IR origin"},
		{"c", "lines connecting the pieces of neighbouring panes"},
		{"arrows, page up/down, wheel", "scroll (the other panes follow)"},
		{"Escape", "clear the selection"},
		{"Cmd+C / Ctrl+C", "copy the selected piece (or line) as text"},
		{"Cmd/Ctrl + = - 0", "bigger / smaller / default text"},
		{"h, F1", "this help"},
		{"x in a pane header", "close the pane; its chip in the status bar brings it back"},
		{"drag a pane border", "resize"},
	}
	for k in keys {
		mu.layout_row(ctx, {200, -1}, 0)
		mu.label(ctx, k[0])
		mu.text(ctx, k[1])
	}
}

// Readable names for the result's info labels.
info_label :: proc(label: string) -> string {
	switch label {
	case "MC": return "LLVM opcode"
	case "MIR": return "MIR opcode (before emission)"
	case "id": return "IR ID (in this target's IR)"
	case "eliminated": return "why no code"
	case "relaxed bytes": return "bytes saved by the linker"
	case "removed": return "removed"
	case "frame", "spill", "reload", "copy", "layout", "const-pool", "jump-table", "outlined", "padding", "constant", "dropped", "data":
		return "detail"
	}
	return label
}

// A name cut to at most n characters with "..": at the end, or, when it ends
// in a parenthesised note that tells it apart ("OUTLINED_FUNCTION_0 (m33,
// outline)"), in the middle, keeping the note.
shorten :: proc(name: string, n: int) -> string {
	if len(name) <= n do return name
	if p := strings.last_index(name, " ("); p > 0 && strings.has_suffix(name, ")") && len(name) - p < n - 4 {
		note := name[p:]
		return fmt.tprintf("%s..%s", name[:n - 2 - len(note)], note)
	}
	return fmt.tprintf("%s..", name[:n - 2])
}
