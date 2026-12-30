// The panes: source, IR per target, machine code per target. Every line
// knows its match group; panes scroll together by group (#25, #26).
package main

import "core:fmt"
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
	group:  u32, // format.NONE: none
	reason: format.Reason, // machine code without a group
	ref:    u32, // index into source_lines, ir_lines or mc_lines
	kind:   u8, // format.Ir_Kind / format.Mc_Kind (0 for source)
	folded: bool, // IR folded into another instruction
}

Pane :: struct {
	kind:        Pane_Kind,
	target:      int, // -1 for the source pane
	title:       cstring,
	lines:       [dynamic]Line,
	first_of:    map[u32]int, // group -> first line with it
	x, w:        f32,
	scroll:      f32, // first visible line, fractional
	gutter_w:    f32,
}

// Colours: a palette with neighbouring hues far apart; reasons get greys and
// muted tints (shared with the summary bars).
PALETTE := [16]rl.Color {
	{230, 159, 0, 255}, {86, 180, 233, 255}, {0, 158, 115, 255}, {240, 228, 66, 255},
	{0, 114, 178, 255}, {213, 94, 0, 255}, {204, 121, 167, 255}, {120, 120, 255, 255},
	{255, 120, 120, 255}, {120, 220, 120, 255}, {180, 120, 60, 255}, {60, 180, 180, 255},
	{200, 200, 80, 255}, {150, 80, 200, 255}, {80, 150, 80, 255}, {200, 80, 120, 255},
}

group_colour :: proc(r: ^format.Result, g: u32, alpha: u8) -> rl.Color {
	c := PALETTE[r.groups[g].colour_key % len(PALETTE)]
	c.a = alpha
	return c
}

REASON_COLOUR := [format.Reason]rl.Color {
	.None        = {0, 0, 0, 0},
	.Frame       = {150, 150, 150, 60},
	.Spill       = {200, 90, 90, 55},
	.Reload      = {200, 120, 90, 55},
	.Copy        = {140, 140, 190, 50},
	.Layout      = {170, 170, 120, 55},
	.Const_Pool  = {120, 170, 170, 55},
	.Jump_Table  = {120, 160, 200, 55},
	.Target_Only = {230, 80, 200, 50},
	.Unknown     = {255, 0, 0, 80},
	.Outlined    = {180, 140, 220, 55},
	.Padding     = {200, 200, 200, 40},
	.Constant    = {160, 190, 140, 55},
	.Dropped     = {220, 160, 120, 55},
}

cstr :: proc(s: string) -> cstring {
	return strings.clone_to_cstring(s)
}

// Builds the panes from the result: the source pane, then per target its IR
// (one shared IR pane in same-IR mode) and its machine code.
build_panes :: proc(r: ^format.Result) -> [dynamic]Pane {
	panes: [dynamic]Pane

	// Source: every file, with the group of the first IR instruction from each line.
	src := Pane{kind = .Source, target = -1, title = "source"}
	line_group := make(map[u64]u32, context.temp_allocator) // (file, line) -> group
	for l in r.ir_lines {
		if l.kind != .Inst || l.group == format.NONE || l.loc == format.NONE do continue
		loc := r.locs[l.loc]
		k := u64(loc.file) << 32 | u64(loc.line)
		if k not_in line_group do line_group[k] = l.group
	}
	// Call sites (#39): the line of the outermost call also shows the colour of
	// the code inlined there, unless it has code of its own.
	for l in r.ir_lines {
		if l.kind != .Inst || l.group == format.NONE || l.loc == format.NONE do continue
		site := l.loc
		for r.locs[site].inlined_at != format.NONE do site = r.locs[site].inlined_at
		if site == l.loc do continue
		k := u64(r.locs[site].file) << 32 | u64(r.locs[site].line)
		if k not_in line_group do line_group[k] = l.group
	}
	for f, fi in r.files {
		append(&src.lines, Line{text = cstr(fmt.tprintf("== %s", format.str(r, f.path))), group = format.NONE, ref = format.NONE})
		for i in 0 ..< f.line_count {
			g := line_group[u64(fi) << 32 | u64(i + 1)] or_else format.NONE
			append(&src.lines, Line{
				text = cstr(format.str(r, r.source_lines[f.first_line + i])),
				gutter = cstr(fmt.tprintf("%d", i + 1)), group = g, ref = f.first_line + i,
			})
		}
	}
	append(&panes, src)

	shared_ir := r.meta.mode == .Same_IR
	for t, ti in r.targets {
		name := format.str(r, t.name)
		if !shared_ir || ti == 0 {
			ir := Pane{kind = .IR, target = ti, title = cstr(shared_ir ? "IR (same for all targets)" : fmt.tprintf("%s IR", name))}
			for l, i in r.ir_lines {
				if int(l.target) != ti do continue
				indent := l.kind == .Inst ? "  " : ""
				id := ""
				for k in l.info_first ..< l.info_first + l.info_count do if format.str(r, r.infos[k].label) == "id" do id = format.str(r, r.infos[k].value)
				append(&ir.lines, Line{
					text = cstr(fmt.tprintf("%s%s", indent, format.str(r, l.text))), gutter = cstr(id),
					group = l.group, ref = u32(i), kind = u8(l.kind), folded = l.state == .Folded,
				})
			}
			append(&panes, ir)
		}
		mc := Pane{kind = .Machine, target = ti, title = cstr(fmt.tprintf("%s machine code", name))}
		for m, i in r.mc_lines {
			if int(m.target) != ti do continue
			gutter := m.kind == .Function ? "" : fmt.tprintf("%5s %d", fmt.tprintf("%x", m.addr), m.size) // pad as a string: Odin zero-pads numbers
			append(&mc.lines, Line{
				text = cstr(format.str(r, m.text)), gutter = cstr(gutter), group = m.group, reason = m.reason,
				ref = u32(i), kind = u8(m.kind),
			})
		}
		append(&panes, mc)
	}
	for &p in panes {
		for l, i in p.lines do if l.group != format.NONE && l.group not_in p.first_of do p.first_of[l.group] = i
	}
	return panes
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
			if at, ok := p.first_of[g]; ok do p.scroll = max(0, f32(at) - offset)
		}
		return
	}
}

// The line index under a point in a pane, or -1.
line_at :: proc(p: ^Pane, y: f32) -> int {
	if y < HEADER_H do return -1
	i := int(p.scroll) + int((y - HEADER_H) / LINE_H)
	return i < len(p.lines) ? i : -1
}

draw_pane :: proc(st: ^State, p: ^Pane, h: f32) {
	r := &st.result
	rl.BeginScissorMode(i32(p.x), 0, i32(p.w), i32(h))
	defer rl.EndScissorMode()
	rl.DrawRectangleRec({p.x, 0, p.w, HEADER_H}, {232, 232, 228, 255})
	draw_text(p.title, {p.x + 6, 3}, rl.DARKGRAY)
	if p.gutter_w == 0 {
		for l in p.lines do p.gutter_w = max(p.gutter_w, measure(l.gutter))
		p.gutter_w += 10
	}
	first := int(p.scroll)
	for row := 0; ; row += 1 {
		i := first + row
		y := HEADER_H + f32(row) * LINE_H
		if i >= len(p.lines) || y > h do break
		l := p.lines[i]
		band := rl.Rectangle{p.x, y, p.w, LINE_H}
		if l.group != format.NONE {
			rl.DrawRectangleRec(band, group_colour(r, l.group, l.folded ? 40 : 90))
			if l.folded do rl.DrawRectangleLinesEx(band, 1, group_colour(r, l.group, 220))
		} else if p.kind == .Machine && l.reason != .None {
			rl.DrawRectangleRec(band, REASON_COLOUR[l.reason])
		}
		if st.selected_group != format.NONE && l.group == st.selected_group {
			rl.DrawRectangleLinesEx(band, 2, {20, 20, 20, 255})
		}
		if st.selected_pane == p && st.selected_line == i do rl.DrawRectangleRec(band, {0, 0, 0, 30})
		draw_text(l.gutter, {p.x + 4, y + 1}, rl.GRAY)
		colour := rl.BLACK
		if p.kind == .Machine && l.reason != .None do colour = {90, 90, 90, 255}
		if p.kind == .Machine && l.kind == u8(format.Mc_Kind.Function) do colour = {0, 70, 140, 255}
		draw_text(l.text, {p.x + p.gutter_w, y + 1}, colour)
		if text, rect, ok := badge(st, p, l, y); ok {
			rl.DrawRectangleRec(rect, {60, 60, 60, 220})
			draw_text(text, {rect.x + 5, y + 1}, rl.WHITE)
		}
	}
	rl.DrawLineEx({p.x + p.w - 0.5, 0}, {p.x + p.w - 0.5, h}, 1, rl.GRAY)
}

// Bands between neighbouring panes that link the lines of one group, as in
// diff tools (toggle with c).
draw_connectors :: proc(st: ^State, h: f32) {
	r := &st.result
	panes := st.panes[:]
	for pi in 0 ..< len(panes) - 1 {
		a, b := &panes[pi], &panes[pi + 1]
		x0, x1 := a.x + a.w - 14, b.x + 2
		for row := 0; HEADER_H + f32(row) * LINE_H < h; row += 1 {
			i := int(a.scroll) + row
			if i >= len(a.lines) do break
			g := a.lines[i].group
			if g == format.NONE do continue
			if i > 0 && a.lines[i - 1].group == g && row > 0 do continue // once per run
			j, ok := b.first_of[g]
			if !ok do continue
			ya := HEADER_H + (f32(i) - a.scroll + 0.5) * LINE_H
			yb := HEADER_H + (f32(j) - b.scroll + 0.5) * LINE_H
			if yb < 0 || yb > h do continue
			rl.DrawLineBezier({x0, ya}, {x1, yb}, 2, group_colour(r, g, 160))
		}
	}
}

// Where the code of one source line is (#38): one entry per function and
// inline site. A line with several gets a badge in the source pane.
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

// The badge of a source line with several sites: its text and rectangle.
badge :: proc(st: ^State, p: ^Pane, line: Line, y: f32) -> (text: cstring, rect: rl.Rectangle, ok: bool) {
	s, found := st.sites[line.ref]
	if !found || p.kind != .Source do return
	inlined := false
	for x in s do if x.inlined_at != format.NONE do inlined = true
	text = fmt.ctprintf(inlined ? "inlined x%d" : "in %d functions", len(s))
	w := measure(text) + 10
	return text, {p.x + p.w - w - 4, y + 1, w, LINE_H - 2}, true
}

// Describes a site: "function, inlined at file:line:col".
site_text :: proc(r: ^format.Result, s: Site) -> string {
	name := function_name(r, s.function)
	if s.inlined_at == format.NONE do return name
	l := r.locs[s.inlined_at]
	return fmt.tprintf("%s, inlined at %s:%d:%d", name, format.str(r, r.files[l.file].path), l.line, l.col)
}

// Moves the IR and machine panes to the next site of a source line.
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
