// The panes of one function: its source, its IR per target and its machine
// code per target. Every line knows its match group; panes scroll together by
// group (#25, #26).
package main

import "core:fmt"
import "core:path/filepath"
import "core:strconv"
import "core:strings"
import rl "vendor:raylib"
import "format"

Pane_Kind :: enum u8 {
	Source,
	IR,
	Machine,
}

Line :: struct {
	text:   cstring, // what is drawn after the gutter
	gutter: cstring, // line number, IR ID, or address and size
	tag:    cstring, // right-aligned note: why there is no IR origin, folded, inlined
	colour: rl.Color, // text colour
	tag_colour: rl.Color,
	group:  u32, // format.NONE: none
	reason: format.Reason, // machine code without a group
	ref:    u32, // index into source_lines, ir_lines or mc_lines; format.NONE for headers
	kind:   u8, // format.Ir_Kind / format.Mc_Kind (0 for source)
	text_w, tag_w: f32, // measured once
	refs:   []u32, // in a shared IR pane: the line on each target (format.NONE: none)
	full:   cstring, // the text as LLVM prints it, when that is several lines (switch)
	jump:   int, // machine code: 1 + the line a branch goes to; 0: none
	lane:   int, // the jump arrow's lane
	target: bool, // some branch goes here
}

Pane_Key :: struct {
	kind:   Pane_Kind,
	target: int,
}

Pane :: struct {
	kind:     Pane_Kind,
	key:      Pane_Key, // which pane it is, across functions (to hide it)
	shared:   bool, // one IR pane for every target
	hidden:   bool,
	target:   int, // -1 for the source pane
	title:    cstring,
	columns:  [3]cstring, // headers of the gutter, the text and the tag
	lines:    [dynamic]Line,
	first_of: map[u32]int, // group -> first line with it
	x, w:     f32,
	scroll:   f32, // first visible line, fractional
	gutter_w: f32,
	tag_w:    f32,
	lanes:    int, // jump arrow lanes left of the gutter (machine panes)
}

// Dark theme.
BG :: rl.Color{24, 25, 29, 255}
PANEL :: rl.Color{36, 38, 44, 255}
RULE :: rl.Color{58, 61, 70, 255}
TEXT :: rl.Color{214, 217, 224, 255}
DIM :: rl.Color{118, 123, 135, 255}
BLOCK :: rl.Color{120, 165, 235, 255}
FUNC :: rl.Color{226, 186, 116, 255}
TIP_BG :: rl.Color{48, 51, 60, 250}

// Group colours: hues far apart, readable as tints on the dark background.
PALETTE := [12]rl.Color {
	{86, 180, 233, 255}, {230, 159, 0, 255}, {0, 190, 140, 255}, {240, 110, 110, 255},
	{170, 130, 240, 255}, {220, 210, 80, 255}, {70, 140, 230, 255}, {230, 120, 190, 255},
	{120, 210, 120, 255}, {240, 150, 90, 255}, {80, 200, 200, 255}, {200, 160, 110, 255},
}

group_colour :: proc(r: ^format.Result, g: u32, alpha: u8) -> rl.Color {
	c := PALETTE[r.groups[g].colour_key % len(PALETTE)]
	c.a = alpha
	return c
}

// Code without an IR origin: a short tag, its colour, and a sentence.
REASON_TAG := [format.Reason]cstring {
	.None        = "",
	.Frame       = "frame",
	.Spill       = "spill",
	.Reload      = "reload",
	.Copy        = "copy",
	.Layout      = "layout",
	.Const_Pool  = "const pool",
	.Jump_Table  = "jump table",
	.Target_Only = "target only",
	.Unknown     = "unknown",
	.Outlined    = "outlined",
	.Padding     = "padding",
	.Constant    = "constant",
	.Dropped     = "lost origin",
}

REASON_COLOUR := [format.Reason]rl.Color {
	.None        = {0, 0, 0, 0},
	.Frame       = {160, 160, 172, 255},
	.Spill       = {238, 112, 112, 255},
	.Reload      = {238, 152, 100, 255},
	.Copy        = {150, 155, 235, 255},
	.Layout      = {212, 200, 120, 255},
	.Const_Pool  = {110, 200, 200, 255},
	.Jump_Table  = {110, 180, 225, 255},
	.Target_Only = {230, 110, 210, 255},
	.Unknown     = {255, 70, 70, 255},
	.Outlined    = {190, 150, 240, 255},
	.Padding     = {120, 120, 126, 255},
	.Constant    = {160, 210, 130, 255},
	.Dropped     = {230, 170, 120, 255},
}

REASON_TEXT := [format.Reason]string {
	.None        = "",
	.Frame       = "prologue or epilogue: saves and restores registers, sets up the stack frame",
	.Spill       = "spill: stores a value on the stack because there are not enough registers",
	.Reload      = "reload: loads a spilled value back from the stack",
	.Copy        = "register copy: moves a value between registers (calls, phis, register allocation)",
	.Layout      = "branch added by block layout, not by any IR instruction",
	.Const_Pool  = "constant pool: data placed next to the code",
	.Jump_Table  = "jump table of a switch",
	.Target_Only = "code that only this target has",
	.Unknown     = "no IR origin and no known reason (please report)",
	.Outlined    = "moved into a shared OUTLINED_FUNCTION by the machine outliner",
	.Padding     = "alignment padding",
	.Constant    = "a constant built once and used by several instructions",
	.Dropped     = "a code generation pass dropped its IR location (its IR block is known)",
}

cstr :: proc(s: string) -> cstring {
	return strings.clone_to_cstring(s)
}

// Builds the panes of function f: the source it comes from, then per target
// its IR (one shared IR pane in same-IR mode) and its machine code. Everything
// is allocated with context.allocator (the view's arena).
build_panes :: proc(r: ^format.Result, f: u32, sites: ^map[u32][dynamic]Site) -> [dynamic]Pane {
	panes: [dynamic]Pane
	append(&panes, source_pane(r, f, sites))

	// IR lines of the function per target. One IR pane serves every target
	// when the IR is the same: in same-IR mode, or when the texts are equal.
	per_target := make([][dynamic]u32, len(r.targets), context.temp_allocator)
	for l, i in r.ir_lines do if l.function == f do append(&per_target[l.target], u32(i))
	shared_ir := r.meta.mode == .Same_IR || same_ir(r, per_target)
	for t, ti in r.targets {
		name := format.str(r, t.name)
		if !shared_ir || ti == 0 {
			ir := Pane{kind = .IR, target = ti, key = {.IR, ti}, shared = shared_ir, columns = {"id", "LLVM IR", "without code"}}
			only := 0
			for i in per_target[ti] do if r.ir_lines[i].state == .Target_Only do only += 1
			ir.title = cstr(r.meta.mode == .Same_IR ? "IR (one IR for every target)" : shared_ir ? "IR (the same on every target)" : only > 0 ? fmt.tprintf("%s IR   %d only here", name, only) : fmt.tprintf("%s IR", name))
			for i, k in per_target[ti] {
				l := r.ir_lines[i]
				id := ""
				for x in l.info_first ..< l.info_first + l.info_count do if format.str(r, r.infos[x].label) == "id" do id = format.str(r, r.infos[x].value)
				line := Line{
					text = cstr(fmt.tprintf("%s%s", l.kind == .Inst ? "  " : "", one_line(format.str(r, l.text)))),
					full = strings.contains(format.str(r, l.text), "\n") ? cstr(format.str(r, l.text)) : nil,
					gutter = cstr(fmt.tprintf("%4s", id)), group = l.group, ref = i, kind = u8(l.kind), colour = TEXT,
				}
				if shared_ir {
					// The same line on every target: its refs, and a group if target 0 has none.
					line.refs = make([]u32, len(r.targets))
					for &rf, tj in line.refs {
						rf = k < len(per_target[tj]) ? per_target[tj][k] : format.NONE
						if line.group == format.NONE && rf != format.NONE do line.group = r.ir_lines[rf].group
					}
				}
				switch l.kind {
				case .Function: line.colour = FUNC
				case .Block: line.colour = BLOCK
				case .End: line.colour = DIM
				case .Inst: ir_tag(r, &line, shared_ir ? line.refs : []u32{i})
				}
				append(&ir.lines, line)
			}
			if len(ir.lines) == 0 do append(&ir.lines, placeholder(fmt.tprintf("(no IR for this function on %s)", name)))
			append(&panes, ir)
		}
		bytes, code, origin := 0, 0, 0
		for ft in r.func_targets do if ft.function == f && int(ft.target) == ti {
			bytes += int(ft.bytes.total)
			code += int(ft.bytes.total - ft.bytes.data)
			origin += int(ft.bytes.attributed)
		}
		mc := Pane{kind = .Machine, target = ti, key = {.Machine, ti}, columns = {cstr(fmt.tprintf("%6s %2s", "addr", "B")), "instruction", "no IR origin"}}
		mc.title = cstr(code > 0 ? fmt.tprintf("%s machine code   %d B, %d%% from IR", name, bytes, origin * 100 / code) : fmt.tprintf("%s machine code   %d B", name, bytes))
		for m, i in r.mc_lines {
			if int(m.target) != ti || m.function != f || m.kind == .Function do continue
			// Pad as strings: Odin zero-pads numbers given a width.
			line := Line{
				text = cstr(format.str(r, m.text)), gutter = cstr(fmt.tprintf("%6s %2s", fmt.tprintf("%x", m.addr), fmt.tprintf("%d", m.size))),
				group = m.group, reason = m.reason, ref = u32(i), kind = u8(m.kind), colour = TEXT,
			}
			if m.kind == .Data {
				line.tag, line.tag_colour, line.colour = "data", REASON_COLOUR[.Const_Pool], DIM
			} else if m.group == format.NONE && m.reason != .None {
				line.tag, line.tag_colour, line.colour = REASON_TAG[m.reason], REASON_COLOUR[m.reason], DIM
			}
			append(&mc.lines, line)
		}
		find_jumps(r, &mc)
		if len(mc.lines) == 0 do append(&mc.lines, placeholder(fmt.tprintf("(no code for this function on %s)", name)))
		append(&panes, mc)
	}
	for &p in panes {
		for l, i in p.lines do if l.group != format.NONE && l.group not_in p.first_of do p.first_of[l.group] = i
		for l in p.lines {
			p.gutter_w = max(p.gutter_w, measure(l.gutter))
			if l.tag != nil do p.tag_w = max(p.tag_w, measure(l.tag))
		}
		for &l in p.lines {
			l.text_w = measure(l.text)
			if l.tag != nil do l.tag_w = measure(l.tag)
		}
		p.gutter_w = max(p.gutter_w, measure(p.columns[0])) + 14
		p.gutter_w += JUMP_LANE * f32(p.lanes) + (p.lanes > 0 ? 6 : 0) // room for the jump arrows
		if p.tag_w > 0 do p.tag_w += 12
	}
	return panes
}

placeholder :: proc(text: string) -> Line {
	return Line{text = cstr(text), colour = DIM, group = format.NONE, ref = format.NONE}
}

// The source lines function f comes from: per file (its own first, then the
// files of code inlined into it) the range of lines its IR points at.
source_pane :: proc(r: ^format.Result, f: u32, sites: ^map[u32][dynamic]Site) -> Pane {
	src := Pane{kind = .Source, target = -1, key = {.Source, -1}, title = "source", columns = {"line", "", ""}}
	Range :: struct {lo, hi: u32}
	ranges := make(map[u32]Range, context.temp_allocator)
	order := make([dynamic]u32, context.temp_allocator)
	line_group := make(map[u64]u32, context.temp_allocator) // (file, line) -> group
	own := format.NONE
	used := make(map[u64]bool, context.temp_allocator) // (file, line) the IR points at
	body_lo, body_hi, body_file: u32 = 0, 0, format.NONE
	for l in r.ir_lines {
		if l.function != f || l.loc == format.NONE do continue
		for x := l.loc; x != format.NONE; x = r.locs[x].inlined_at {
			loc := r.locs[x]
			if loc.line == 0 || loc.line > r.files[loc.file].line_count do continue
			rg, seen := ranges[loc.file]
			if !seen {rg = {loc.line, loc.line}; append(&order, loc.file)}
			ranges[loc.file] = {min(rg.lo, loc.line), max(rg.hi, loc.line)}
			if r.locs[x].inlined_at == format.NONE && own == format.NONE do own = loc.file
			used[u64(loc.file) << 32 | u64(loc.line)] = true
			if r.locs[x].inlined_at == format.NONE && x == l.loc {
				// The function's own body: shown whole.
				body_lo = body_lo == 0 ? loc.line : min(body_lo, loc.line)
				body_hi = max(body_hi, loc.line)
				body_file = loc.file
			}
		}
	}
	// A line shows the group of its first instruction with code; a call site,
	// unless it has code of its own, that of the code inlined there (#39).
	for pass in 0 ..< 2 {
		for l in r.ir_lines {
			if l.function != f || l.kind != .Inst || l.group == format.NONE || l.loc == format.NONE do continue
			x := l.loc
			if pass == 1 do for r.locs[x].inlined_at != format.NONE do x = r.locs[x].inlined_at
			k := u64(r.locs[x].file) << 32 | u64(r.locs[x].line)
			if k not_in line_group do line_group[k] = l.group
		}
	}
	for file, i in order do if file == own && i > 0 {order[0], order[i] = order[i], order[0]}
	for file in order {
		fl := r.files[file]
		rg := ranges[file]
		path := format.str(r, fl.path)
		append(&src.lines, Line{text = cstr(fmt.tprintf("%s%s", filepath.base(path), file == own ? "" : "  (inlined from here)")), colour = BLOCK, group = format.NONE, ref = format.NONE})
		lo, hi := max(1, rg.lo - 1), min(fl.line_count, rg.hi + 1)
		// Lines with code (and one line around them), the whole body of the
		// function itself; other gaps longer than two lines collapse.
		shown := make([]bool, hi - lo + 1, context.temp_allocator)
		for n in lo ..= hi {
			k := u64(file) << 32
			near := used[k | u64(n)] || used[k | u64(n + 1)] || (n > 1 && used[k | u64(n - 1)])
			body := file == body_file && n + 1 >= body_lo && n <= body_hi + 1
			shown[n - lo] = near || body
		}
		for i := 0; i < len(shown); {
			if shown[i] {i += 1; continue}
			j := i
			for j < len(shown) && !shown[j] do j += 1
			if j - i <= 2 && i > 0 && j < len(shown) do for k in i ..< j do shown[k] = true
			i = j
		}
		for n := lo; n <= hi; n += 1 {
			if !shown[n - lo] {
				gap := n
				for gap <= hi && !shown[gap - lo] do gap += 1
				append(&src.lines, Line{text = cstr(fmt.tprintf("...  (%d lines)", gap - n)), colour = DIM, group = format.NONE, ref = format.NONE})
				n = gap - 1
				continue
			}
			ref := fl.first_line + n - 1
			line := Line{
				text = cstr(format.str(r, r.source_lines[ref])), gutter = cstr(fmt.tprintf("%d", n)), colour = TEXT,
				group = line_group[u64(file) << 32 | u64(n)] or_else format.NONE, ref = ref,
			}
			if s, ok := sites[ref]; ok {
				inlined := false
				for x in s do if x.inlined_at != format.NONE do inlined = true
				line.tag = cstr(fmt.tprintf(inlined ? "inlined x%d" : "in %d functions", len(s)))
				line.tag_colour = {190, 170, 250, 255}
			}
			append(&src.lines, line)
		}
	}
	if len(src.lines) == 0 do append(&src.lines, placeholder("(no source: the compiler made this function)"))
	return src
}

// Scrolls every other pane so that its first line of the anchor's focus group
// sits at the same height as in the anchor (or the nearest group before it).
sync_scroll :: proc(panes: []Pane, anchor: int, rows_visible: f32) {
	a := &panes[anchor]
	focus := int(a.scroll + rows_visible / 3)
	for i := min(focus, len(a.lines) - 1); i >= 0; i -= 1 {
		g := a.lines[i].group
		if g == format.NONE do continue
		offset := f32(i) - a.scroll
		for &p, pi in panes {
			if pi == anchor do continue
			if f32(len(p.lines)) <= rows_visible {p.scroll = 0; continue} // all of it is visible anyway
			if at, ok := p.first_of[g]; ok do p.scroll = max(0, f32(at) - offset)
		}
		return
	}
}

// The line index under a point in a pane, or -1.
line_at :: proc(p: ^Pane, y: f32) -> int {
	if y < header_h || y >= f32(rl.GetScreenHeight()) - footer_h do return -1
	i := int(p.scroll) + int((y - header_h) / line_h)
	return i < len(p.lines) ? i : -1
}

line_y :: proc(p: ^Pane, i: int) -> f32 {
	return header_h + f32(i - int(p.scroll)) * line_h
}

// The rectangle of a line's tag (right-aligned).
// A tag shrinks to a coloured mark when the text would not fit beside it
// (the status bar and the details still say what it is).
tag_compact :: proc(p: ^Pane, l: Line) -> bool {
	full := p.w - p.gutter_w - 12 - OVERVIEW_W - l.tag_w - 20
	return full < min(l.text_w, 24 * measure("0"))
}

tag_rect :: proc(p: ^Pane, l: Line, y: f32) -> rl.Rectangle {
	if tag_compact(p, l) do return {p.x + p.w - OVERVIEW_W - 10, y + 3, 6, line_h - 6}
	w := l.tag_w + 10
	return {p.x + p.w - OVERVIEW_W - w - 6, y + 1, w, line_h - 2}
}

// The width left for a line's text, so that it never runs under its tag.
text_room :: proc(p: ^Pane, l: Line) -> f32 {
	room := p.w - p.gutter_w - 12 - OVERVIEW_W
	if l.tag != nil do room -= tag_compact(p, l) ? 12 : l.tag_w + 20
	return room
}

draw_pane :: proc(st: ^State, p: ^Pane, h: f32) {
	r := &st.result
	bottom := h - footer_h
	rl.BeginScissorMode(i32(p.x), 0, i32(p.w), i32(h))
	defer rl.EndScissorMode()
	rl.DrawRectangleRec({p.x, 0, p.w, bottom}, BG)

	// Header: title, then the column names.
	rl.DrawRectangleRec({p.x, 0, p.w, header_h}, PANEL)
	// The title, cut before the close button.
	title_room := p.w - 40
	if measure(p.title) > title_room {
		n := clamp(int(title_room / measure("0")) - 2, 0, len(string(p.title)))
		draw_text(fmt.ctprintf("%s..", string(p.title)[:n]), {p.x + 8, header_h * 0.1}, TEXT)
	} else {
		draw_text(p.title, {p.x + 8, header_h * 0.1}, TEXT)
	}
	// Close button.
	cr := close_rect(p)
	hot := rl.CheckCollisionPointRec(inp.mouse, cr)
	if hot do rl.DrawRectangleRounded(cr, 0.3, 4, {80, 60, 66, 255})
	draw_text("x", {cr.x + 5, cr.y + 1}, hot ? TEXT : DIM)
	draw_text(p.columns[0], {p.x + 6 + p.gutter_w - 8 - measure(p.columns[0]), header_h * 0.55}, DIM)
	// The text column's name, then the tag column's if there is room for both.
	tag_x := p.x + p.w - measure(p.columns[2]) - 10
	text_x := p.x + 6 + p.gutter_w
	if p.tag_w > 0 && tag_x > text_x + measure(p.columns[1]) + 12 do draw_text(p.columns[2], {tag_x, header_h * 0.55}, DIM)
	draw_text(p.columns[1], {text_x, header_h * 0.55}, DIM)
	rl.DrawLineEx({p.x, header_h - 0.5}, {p.x + p.w, header_h - 0.5}, 1, RULE)

	first := int(p.scroll)
	for row := 0; ; row += 1 {
		i := first + row
		y := header_h + f32(row) * line_h
		if i >= len(p.lines) || y + line_h > bottom do break
		l := p.lines[i]
		band := rl.Rectangle{p.x, y, p.w, line_h}
		if l.group != format.NONE {
			alpha: u8 = 34
			if l.group == st.hover_group do alpha = 80
			if l.group == st.selected_group do alpha = 120
			rl.DrawRectangleRec(band, group_colour(r, l.group, alpha))
			rl.DrawRectangleRec({p.x, y, 4, line_h}, group_colour(r, l.group, 255))
		}
		if st.selected_pane == p && st.selected_line == i do rl.DrawRectangleLinesEx(band, 1, {235, 235, 240, 220})
		if l.target do rl.DrawLineEx({p.x + 6 + JUMP_LANE * f32(p.lanes), y + 0.5}, {p.x + p.w, y + 0.5}, 1, {90, 95, 108, 255}) // a branch target starts here
		if l.gutter != nil do draw_text(l.gutter, {p.x + 6 + p.gutter_w - 8 - measure(l.gutter), y + 1}, DIM)
		// The text, clipped before the tag.
		// The text, clipped at a whole character before the tag; ".." marks the cut.
		room := text_room(p, l)
		cut := l.text_w > room
		if cut {
			cw := measure("0")
			room = f32(int((room - 2 * cw) / cw)) * cw
		}
		if cut {
			// Monospace: keep the characters that fit (no clipping, which would
			// flush the draw batch once per line).
			n := clamp(int(room / measure("0")), 0, len(string(l.text)))
			draw_text(strings.clone_to_cstring(string(l.text)[:n], context.temp_allocator), {p.x + 6 + p.gutter_w, y + 1}, l.colour)
			draw_text("..", {p.x + 6 + p.gutter_w + room, y + 1}, DIM)
		} else {
			draw_text(l.text, {p.x + 6 + p.gutter_w, y + 1}, l.colour)
		}
		if l.tag != nil {
			t := tag_rect(p, l, y)
			if tag_compact(p, l) {
				rl.DrawRectangleRounded(t, 0.5, 4, l.tag_colour)
			} else {
				rl.DrawRectangleRounded(t, 0.4, 4, {l.tag_colour.r, l.tag_colour.g, l.tag_colour.b, 40})
				draw_text(l.tag, {t.x + 5, y + 1}, l.tag_colour)
			}
		}
	}
	draw_jumps(st, p, bottom)
	draw_overview(st, p, bottom)
	rl.DrawLineEx({p.x + p.w - 0.5, 0}, {p.x + p.w - 0.5, bottom}, 1, RULE)
}

// Bands between neighbouring panes that link the lines of one group, as in
// diff tools (toggle with c).
draw_connectors :: proc(st: ^State, vis: []int, h: f32) {
	r := &st.result
	panes := st.panes[:]
	bottom := h - footer_h
	for k in 0 ..< len(vis) - 1 {
		a, b := &panes[vis[k]], &panes[vis[k + 1]]
		x0, x1 := a.x + a.w - 14, b.x + 2
		for row := 0; header_h + f32(row) * line_h < bottom; row += 1 {
			i := int(a.scroll) + row
			if i >= len(a.lines) do break
			g := a.lines[i].group
			if g == format.NONE do continue
			if i > 0 && a.lines[i - 1].group == g && row > 0 do continue // once per run
			j, ok := b.first_of[g]
			if !ok do continue
			ya := header_h + (f32(i) - a.scroll + 0.5) * line_h
			yb := header_h + (f32(j) - b.scroll + 0.5) * line_h
			if yb < header_h || yb > bottom do continue
			rl.DrawLineBezier({x0, ya}, {x1, yb}, 2, group_colour(r, g, 170))
		}
	}
}

// Where the code of one source line is (#38): one entry per function and
// inline site. A line with several gets a tag in the source pane.
Site :: struct {
	function:   u32,
	inlined_at: u32, // the call site's location, format.NONE if not inlined
}

// Source line (index into source_lines) -> its sites, for lines with more than one.
build_sites :: proc(r: ^format.Result) -> map[u32][dynamic]Site {
	sites: map[u32][dynamic]Site
	for l in r.ir_lines {
		if l.kind != .Inst || l.loc == format.NONE || (l.state != .Code && l.state != .Target_Only && l.state != .Folded) do continue
		loc := r.locs[l.loc]
		if loc.line == 0 || loc.line > r.files[loc.file].line_count do continue
		line := r.files[loc.file].first_line + loc.line - 1
		site := Site{l.function, loc.inlined_at}
		if line not_in sites do sites[line] = make([dynamic]Site)
		if !slice_contains(sites[line][:], site) do append(&sites[line], site)
	}
	for line, s in sites do if len(s) < 2 {
		delete(s)
		delete_key(&sites, line)
	}
	return sites
}

slice_contains :: proc(s: []Site, x: Site) -> bool {
	for y in s do if y == x do return true
	return false
}

// Describes a site: "function, inlined at file:line:col".
site_text :: proc(r: ^format.Result, s: Site) -> string {
	name := function_name(r, s.function)
	if s.inlined_at == format.NONE do return name
	l := r.locs[s.inlined_at]
	return fmt.tprintf("%s, inlined at %s:%d", name, filepath.base(format.str(r, r.files[l.file].path)), l.line)
}

// Goes to the next site of a source line: its function, and its IR there.
next_site :: proc(st: ^State, line: u32) {
	r := &st.result
	s := st.sites[line]
	k := (st.site_cursor[line] + 1) % len(s)
	st.site_cursor[line] = k
	site := s[k]
	for l, i in r.ir_lines {
		if l.kind != .Inst || l.function != site.function || l.loc == format.NONE do continue
		loc := r.locs[l.loc]
		if loc.inlined_at != site.inlined_at || r.files[loc.file].first_line + loc.line - 1 != line do continue
		select_ref(st, .IR, int(l.target), u32(i))
		return
	}
}

// Whether every target has the same IR text for a function (ignoring the
// define line, whose attributes name the target).
same_ir :: proc(r: ^format.Result, per_target: [][dynamic]u32) -> bool {
	if len(per_target) < 2 do return false
	for lines in per_target[1:] {
		if len(lines) != len(per_target[0]) || len(lines) == 0 do return false
		for i, k in lines {
			a, b := r.ir_lines[per_target[0][k]], r.ir_lines[i]
			if a.kind != b.kind || (a.kind != .Function && format.str(r, a.text) != format.str(r, b.text)) do return false
		}
	}
	return true
}

IR_TAG := [format.Ir_State]cstring {
	.Code        = "",
	.Folded      = "folded",
	.Eliminated  = "no code",
	.Target_Only = "no match",
	.None        = "",
}

// The tag of an IR instruction: why it has no code, on which targets if the
// pane is shared and the targets differ ("folded on m33").
ir_tag :: proc(r: ^format.Result, line: ^Line, refs: []u32) {
	first := r.ir_lines[refs[0]].state
	same := true
	without := 0
	for rf in refs do if rf != format.NONE {
		s := r.ir_lines[rf].state
		if s != first do same = false
		if s == .Folded || s == .Eliminated do without += 1
	}
	if same {
		if IR_TAG[first] == "" do return
		line.tag = IR_TAG[first]
	} else {
		tag := ""
		for rf in refs do if rf != format.NONE {
			s := r.ir_lines[rf].state
			if s == .Code || IR_TAG[s] == "" do continue
			tag = fmt.tprintf("%s%s%s on %s", tag, tag == "" ? "" : ", ", IR_TAG[s], format.str(r, r.targets[r.ir_lines[rf].target].name))
		}
		if tag == "" do return
		line.tag = cstr(tag)
	}
	line.tag_colour = first == .Target_Only && same ? REASON_COLOUR[.Target_Only] : {200, 200, 120, 255}
	if without == len(refs) do line.colour = DIM
}

// The close button in a pane's header.
close_rect :: proc(p: ^Pane) -> rl.Rectangle {
	return {p.x + p.w - 22, 3, 18, 16}
}

JUMP_LANE :: 6 // width of one jump arrow lane
MAX_LANES :: 6

// Branches inside the function: the line each goes to (from the address at
// the end of its text), and a lane per arrow so that arrows overlap little.
find_jumps :: proc(r: ^format.Result, p: ^Pane) {
	at := make(map[u64]int, context.temp_allocator)
	for l, i in p.lines do if l.ref != format.NONE do at[r.mc_lines[l.ref].addr] = i
	Span :: struct {lo, hi: int}
	busy := make([dynamic][dynamic]Span, context.temp_allocator)
	for &l, i in p.lines {
		if l.ref == format.NONE || r.mc_lines[l.ref].class != .Branch do continue
		text := format.str(r, r.mc_lines[l.ref].text)
		k := strings.last_index(text, "0x")
		if k < 0 do continue
		addr, ok := strconv.parse_u64_of_base(text[k + 2:], 16)
		if !ok do continue
		j, found := at[addr]
		if !found do continue // (a branch to itself is drawn as a small loop)
		l.jump = j + 1
		p.lines[j].target = true
		// The innermost free lane over the arrow's span.
		s := Span{min(i, j), max(i, j)}
		lane := 0
		lanes: for ; lane < MAX_LANES - 1; lane += 1 {
			if lane >= len(busy) do break
			for b in busy[lane] do if b.lo <= s.hi && s.lo <= b.hi do continue lanes
			break
		}
		for len(busy) <= lane do append(&busy, make([dynamic]Span, context.temp_allocator))
		append(&busy[lane], s)
		l.lane = lane
		p.lanes = max(p.lanes, lane + 1)
	}
}

// Jump arrows left of the addresses: faint, bright for the branch under the
// mouse or selected.
draw_jumps :: proc(st: ^State, p: ^Pane, bottom: f32) {
	if p.lanes == 0 do return
	first := int(p.scroll)
	last := first + int((bottom - header_h) / line_h)
	right := p.x + 6 + JUMP_LANE * f32(p.lanes)
	for l, i in p.lines {
		if l.jump == 0 do continue
		j := l.jump - 1
		if max(i, j) < first || min(i, j) > last do continue
		hot := (st.hover_pane == p && st.hover_line == i) || (st.selected_pane == p && st.selected_line == i)
		c := hot ? rl.Color{235, 235, 240, 255} : rl.Color{130, 136, 150, 150}
		x := right - JUMP_LANE * f32(l.lane + 1)
		y1 := clamp(line_y(p, i) + line_h / 2, header_h, bottom)
		y2 := clamp(line_y(p, j) + line_h / 2, header_h, bottom)
		if i == j {y1 -= line_h * 0.25; y2 += line_h * 0.25}
		w: f32 = hot ? 2 : 1
		if line_y(p, i) >= header_h && line_y(p, i) < bottom do rl.DrawLineEx({x, y1}, {right, y1}, w, c)
		rl.DrawLineEx({x, y1}, {x, y2}, w, c)
		if line_y(p, j) >= header_h && line_y(p, j) < bottom {
			rl.DrawLineEx({x, y2}, {right, y2}, w, c)
			rl.DrawTriangle({right + 4, y2}, {right - 1, y2 - 4}, {right - 1, y2 + 4}, c) // counter-clockwise
		}
		if hot {
			// Its target line, outlined.
			ty := line_y(p, j)
			if ty >= header_h && ty < bottom do rl.DrawRectangleLinesEx({p.x + 1, ty, p.w - 2, line_h}, 1, c)
		}
	}
}

OVERVIEW_W :: 10 // the overview strip at the right edge of each pane

overview_rect :: proc(p: ^Pane, bottom: f32) -> rl.Rectangle {
	return {p.x + p.w - OVERVIEW_W - 1, header_h, OVERVIEW_W, bottom - header_h}
}

// The whole pane in miniature: one row of pixels per slice of lines, in the
// colour of the first line with one; the visible part outlined.
draw_overview :: proc(st: ^State, p: ^Pane, bottom: f32) {
	r := &st.result
	o := overview_rect(p, bottom)
	rl.DrawRectangleRec(o, {30, 32, 37, 255})
	n := len(p.lines)
	if n == 0 do return
	scale := min(o.height / f32(n), 4) // at most 4 pixels per line
	rows := int(f32(n) * scale)
	for y := 0; y < rows; y += 1 {
		first := int(f32(y) / scale)
		last := max(first + 1, int(f32(y + 1) / scale))
		c := rl.Color{}
		for i in first ..< min(last, n) {
			l := p.lines[i]
			if l.group != format.NONE {
				c = group_colour(r, l.group, l.group == st.selected_group || l.group == st.hover_group ? 255 : 170)
				break
			}
			if l.tag != nil && c.a == 0 do c = {l.tag_colour.r, l.tag_colour.g, l.tag_colour.b, 120}
		}
		if c.a > 0 do rl.DrawRectangleRec({o.x + 1, o.y + f32(y), o.width - 2, 1}, c)
	}
	// The selected piece, wherever it is: a white tick.
	if st.selected_group != format.NONE {
		if i, ok := p.first_of[st.selected_group]; ok do rl.DrawRectangleRec({o.x, o.y + f32(i) * scale - 1, o.width, 3}, {240, 240, 245, 255})
	}
	visible := (bottom - header_h) / line_h
	rl.DrawRectangleLinesEx({o.x, o.y + p.scroll * scale, o.width, max(4, visible * scale)}, 1, {220, 222, 230, 200})
}

// Scrolls a pane so that the line at height y of its overview strip is in the
// middle of the view.
overview_scroll :: proc(p: ^Pane, y, bottom: f32) {
	o := overview_rect(p, bottom)
	n := len(p.lines)
	if n == 0 do return
	scale := min(o.height / f32(n), 4)
	visible := (bottom - header_h) / line_h
	p.scroll = clamp((y - o.y) / scale - visible / 2, 0, f32(max(0, n - 1)))
}

// An instruction LLVM prints over several lines (a switch and its cases) on
// one line: each line break and the indentation after it become one space.
one_line :: proc(s: string) -> string {
	if !strings.contains(s, "\n") do return s
	b := strings.builder_make(context.temp_allocator)
	for part, i in strings.split_lines(s, context.temp_allocator) {
		t := strings.trim_space(part)
		if t == "" do continue
		if i > 0 do strings.write_byte(&b, ' ')
		strings.write_string(&b, t)
	}
	return strings.to_string(b)
}
