// isadiff GUI: shows a result (result.isadiff) one function at a time, as
// panes of source, IR and machine code per target, coloured and scrolled
// together by match group.
//
//   isadiff-gui <result.isadiff> [--group <n>] [--function <name>] [--summary] [--bench] [--screenshot <file.png>] [--script <file>]
//
// Keys: [ ] previous / next function, f functions, i details, s summary, c connectors, n / p next /
// previous group, u next code without an IR origin, arrows / page up / page
// down to scroll, Escape to clear the selection.
package main

import "core:fmt"
import "core:math"
import vmem "core:mem/virtual"
import "core:os"
import "core:slice"
import "core:strconv"
import "core:strings"
import "core:time"
import mu "vendor:microui"
import rl "vendor:raylib"
import "format"

font_size: f32 = 14 // zoom (Cmd/Ctrl + = - 0) changes these
line_h: f32 = 18
header_h: f32 = 40
footer_h: f32 = 24
SIDE_W :: 400

HELP :: "h help   [ ] previous/next function   f functions   s summary   i details   n/p next/previous group   u next code without IR origin   c connectors"

State :: struct {
	result:           format.Result,
	function:         u32, // the function shown
	view:             vmem.Arena, // the panes of the function shown
	panes:            [dynamic]Pane,
	fracs:            [dynamic]f32, // pane widths, as fractions
	mu:               mu.Context,
	anchor:           int, // the pane scrolling leads
	selected_pane:    ^Pane,
	selected_line:    int,
	selected_group:   u32,
	hover_group:      u32,
	hover_pane:       ^Pane, // the line under the mouse
	hover_line:       int,
	show_picker:      bool,
	show_inspector:   bool,
	show_summary:     bool,
	show_help:        bool,
	connectors:       bool,
	search:           [64]u8,
	search_len:       int,
	only_delta:       bool,
	only_target_only: bool,
	sort:             Summary_Sort,
	dragging:         int,
	overview_drag:    ^Pane, // the pane whose overview strip is being dragged
	copied:           string, // the last text copied (scripts: instead of the clipboard)
	flash:            string, // a short message in the status bar, until flash_until
	flash_until:      f64,
	picker_follow:    bool, // scroll the function list to the current function
	hidden:           map[Pane_Key]bool, // panes closed by the user (kept across functions)
	sites:            map[u32][dynamic]Site, // source line -> where its code is (#38)
	site_cursor:      map[u32]int,
}

font: rl.Font
font_path: cstring // "" with the default font
dpi: f32 = 1

draw_text :: proc(s: cstring, pos: rl.Vector2, colour: rl.Color) {
	rl.DrawTextEx(font, s, pos, font_size, 0, colour)
}

measure :: proc(s: cstring) -> f32 {
	return rl.MeasureTextEx(font, s, font_size, 0).x
}

// Shows a function: rebuilds the panes for it.
go_to_function :: proc(st: ^State, f: u32) {
	st.function = f
	rl.SetWindowTitle(fmt.ctprintf("%s - isadiff - %s", function_name(&st.result, f), os.args[1]))
	vmem.arena_free_all(&st.view)
	{
		context.allocator = vmem.arena_allocator(&st.view)
		st.panes = build_panes(&st.result, f, &st.sites)
	}
	for &p in st.panes do p.hidden = is_hidden(st, &p)
	if len(st.fracs) != len(st.panes) {
		resize(&st.fracs, len(st.panes))
		// Source and machine panes a little narrower than the IR panes (long lines).
		total: f32 = 0
		for p, i in st.panes {st.fracs[i] = p.kind == .IR ? 1.1 : p.kind == .Source ? 0.8 : 1.0; total += st.fracs[i]}
		for &w in st.fracs do w /= total
	}
	st.anchor = 0
	st.selected_pane, st.selected_line, st.selected_group, st.hover_group = nil, -1, format.NONE, format.NONE
	st.hover_pane, st.hover_line, st.overview_drag = nil, -1, nil
}

// Selects the line showing an IR or machine line (going to its function),
// scrolls it into view, and lines the other panes up with it.
select_ref :: proc(st: ^State, kind: Pane_Kind, target: int, ref: u32) {
	r := &st.result
	f := st.function
	if kind == .IR do f = r.ir_lines[ref].function
	if kind == .Machine do f = r.mc_lines[ref].function
	if f != st.function do go_to_function(st, f)
	for &p, pi in st.panes {
		if p.kind != kind || (kind != .Source && p.target != target && !p.shared) do continue
		for l, i in p.lines do if l.ref == ref || slice.contains(l.refs, ref) {
			select_line(st, &p, i)
			p.scroll = f32(len(p.lines)) <= rows() ? 0 : max(0, f32(i) - 5) // a pane that fits stays at the top
			st.anchor = pi
			sync_scroll(st.panes[:], pi, rows())
			return
		}
	}
}

select_line :: proc(st: ^State, p: ^Pane, i: int) {
	st.selected_pane = p
	st.selected_line = i
	st.selected_group = p.lines[i].group
	st.show_inspector = true
}

rows :: proc() -> f32 {
	return (f32(rl.GetScreenHeight()) - header_h - footer_h) / line_h
}

// Moves the selection in the anchor pane to the next line matching `want`.
jump :: proc(st: ^State, step: int, want: proc(l: Line) -> bool) {
	p := &st.panes[st.anchor]
	start := st.selected_pane == p ? st.selected_line : int(p.scroll)
	for i := start + step; i >= 0 && i < len(p.lines); i += step {
		if want(p.lines[i]) && (st.selected_pane != p || st.selected_line < 0 || p.lines[i].group != p.lines[st.selected_line].group || p.lines[i].group == format.NONE) {
			select_line(st, p, i)
			p.scroll = max(0, f32(i) - rows() / 3)
			sync_scroll(st.panes[:], st.anchor, rows())
			return
		}
	}
}

// One sentence about a line, for the status bar.
describe :: proc(st: ^State, p: ^Pane, l: Line) -> string {
	r := &st.result
	if l.ref == format.NONE do return ""
	switch p.kind {
	case .Source:
		if l.group == format.NONE do return "this source line has no machine code in this function"
		return "the coloured lines in the other panes are the code of this source line"
	case .IR:
		ir := r.ir_lines[l.ref]
		if ir.kind != .Inst do return ""
		#partial switch ir.state {
		case .Folded: return "no code of its own: folded into the instruction that uses it (click for details)"
		case .Eliminated: return "no machine code for this IR instruction"
		case .Target_Only: return "has code, but no matching IR on the other targets"
		}
		if l.group != format.NONE do return group_sentence(r, l.group)
	case .Machine:
		m := r.mc_lines[l.ref]
		if m.kind == .Data do return "data inside the function (constant pool or jump table)"
		if m.group == format.NONE do return fmt.tprintf("no IR origin - %s", REASON_TEXT[m.reason])
		return group_sentence(r, l.group)
	}
	return ""
}

// "m33: 1 instruction, 4 B  |  rv32: 2 instructions, 6 B  (same source location and IR shape)"
group_sentence :: proc(r: ^format.Result, g: u32) -> string {
	s := ""
	for t, ti in r.targets {
		n := 0
		for m in r.mc_lines do if m.group == g && int(m.target) == ti do n += 1
		bytes := r.group_bytes[int(g) * len(r.targets) + ti]
		s = fmt.tprintf("%s%s%s: %d instruction%s, %d B", s, s == "" ? "" : "   |   ", format.str(r, t.name), n, n == 1 ? "" : "s", bytes)
	}
	return fmt.tprintf("%s   (%s)", s, CONFIDENCE_TEXT[r.groups[g].confidence])
}

CONFIDENCE_TEXT := [format.Confidence]string {
	.Exact      = "the same IR instruction on every target",
	.Structural = "matched by source location and IR shape",
	.Location   = "matched by source location only",
	.Block      = "matched by IR block",
}

tooltip :: proc(text: cstring, mouse: rl.Vector2, w: f32) {
	size := rl.MeasureTextEx(font, text, font_size, 0)
	x := min(mouse.x + 14, w - size.x - 20)
	rect := rl.Rectangle{x, mouse.y + 16, size.x + 14, size.y + 10}
	rl.DrawRectangleRec(rect, TIP_BG)
	rl.DrawRectangleLinesEx(rect, 1, RULE)
	draw_text(text, {x + 7, mouse.y + 21}, TEXT)
}

main :: proc() {
	if len(os.args) < 2 {
		fmt.eprintln("usage: isadiff-gui <result.isadiff> [--function <name>] [--summary] [--bench] [--screenshot <file.png>]")
		os.exit(2)
	}
	bench := false
	screenshot, start_function := "", ""
	start_group := -1
	script: Script
	scripted := false
	start_summary := false
	for a, i in os.args[2:] {
		if a == "--bench" do bench = true
		if a == "--screenshot" && i + 3 < len(os.args) do screenshot = os.args[i + 3]
		if a == "--function" && i + 3 < len(os.args) do start_function = os.args[i + 3]
		if a == "--summary" do start_summary = true
		if a == "--group" && i + 3 < len(os.args) do start_group, _ = strconv.parse_int(os.args[i + 3])
		if a == "--script" && i + 3 < len(os.args) {
			ok: bool
			script, ok = load_script(os.args[i + 3])
			if !ok {fmt.eprintln("cannot read", os.args[i + 3]); os.exit(2)}
			scripted = true
		}
	}
	st := new(State)
	st.selected_line = -1
	st.selected_group = format.NONE
	st.hover_group = format.NONE
	st.show_picker = true
	err: string
	load_start := time.tick_now()
	st.result, err = format.load(os.args[1])

	rl.SetTraceLogLevel(.WARNING)
	rl.SetConfigFlags({.WINDOW_HIGHDPI, .WINDOW_RESIZABLE, .MSAA_4X_HINT})
	if !bench do rl.SetConfigFlags({.VSYNC_HINT})
	rl.InitWindow(1600, 1000, "isadiff")
	if !rl.IsWindowReady() {
		fmt.eprintln("isadiff-gui: cannot open a window (no display?)")
		os.exit(3)
	}
	defer rl.CloseWindow()
	dpi = rl.GetWindowScaleDPI().x
	fonts := [?]cstring{"/System/Library/Fonts/SFNSMono.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"}
	font = rl.GetFontDefault()
	for f in fonts do if os.exists(string(f)) {
		font_path = f
		font = rl.LoadFontEx(f, i32(font_size * dpi), nil, 0)
		rl.SetTextureFilter(font.texture, .BILINEAR)
		break
	}
	if bench do fmt.printf("window %dx%d, render %dx%d, dpi %.1f\n", rl.GetScreenWidth(), rl.GetScreenHeight(), rl.GetRenderWidth(), rl.GetRenderHeight(), dpi)

	mu.init(&st.mu)
	st.mu.text_width = mu_text_width
	st.mu.text_height = mu_text_height
	mu_theme(&st.mu)

	if err == "" {
		_ = vmem.arena_init_growing(&st.view)
		st.sites = build_sites(&st.result)
		go_to_function(st, 0)
		for f, fi in st.result.functions do if start_function != "" && format.str(&st.result, f.name) == start_function {
			go_to_function(st, u32(fi))
			for m, mi in st.result.mc_lines do if m.function == u32(fi) && m.kind == .Code {
				select_ref(st, .Machine, int(m.target), u32(mi))
				break
			}
		}
	}
	// --group N: open on that piece (its function, its first machine instruction).
	if start_group >= 0 && err == "" {
		for m, mi in st.result.mc_lines do if int(m.group) == start_group && m.kind == .Code {
			select_ref(st, .Machine, int(m.target), u32(mi))
			break
		}
	}
	st.show_summary = start_summary
	load_ms := time.duration_milliseconds(time.tick_since(load_start)) // includes opening the window
	frames: [dynamic]f64
	for !rl.WindowShouldClose() {
		start := time.tick_now()
		if scripted {
			script_input(&script)
			inp.keys_up, inp.nkeys_up = inp.keys, inp.nkeys // scripted keys are released at once
		} else {
			read_input()
		}
		w, h := f32(rl.GetScreenWidth()), f32(rl.GetScreenHeight())
		if err != "" {
			rl.BeginDrawing()
			rl.ClearBackground(BG)
			draw_text(fmt.ctprintf("cannot open %s:\n%s", os.args[1], err), {20, 20}, REASON_COLOUR[.Spill])
			rl.EndDrawing()
			continue
		}
		side := st.show_picker || st.show_inspector ? f32(SIDE_W) : 0
		panes_w := w - side
		vis, sum := layout(st, panes_w)
		if scripted do resolve_script_click(st, &script, panes_w, h)

		mouse := inp.mouse
		over_ui := st.mu.hover_root != nil || mouse.x >= panes_w
		mu_input(&st.mu)

		st.hover_group, st.hover_pane, st.hover_line = format.NONE, nil, -1
		if !over_ui {
			for p, i in st.panes do if mouse.x >= p.x && mouse.x < p.x + p.w do st.anchor = i
			p := &st.panes[st.anchor]
			if i := line_at(p, mouse.y); i >= 0 {st.hover_group = p.lines[i].group; st.hover_pane, st.hover_line = p, i}
			// Pane borders: drag to resize.
			// (st.dragging: index in vis of the pane right of the border, 0: none)
			if inp.pressed do for k in 1 ..< len(vis) do if abs(mouse.x - st.panes[vis[k]].x) < 5 do st.dragging = k
			if st.dragging > 0 && st.dragging < len(vis) {
				li, ri := vis[st.dragging - 1], vis[st.dragging]
				left, right := &st.panes[li], &st.panes[ri]
				end := right.x + right.w
				lw := clamp(mouse.x - left.x, 80, end - left.x - 80)
				st.fracs[li] = lw / panes_w * sum
				st.fracs[ri] = (end - left.x - lw) / panes_w * sum
			} else if inp.pressed {
				if rl.CheckCollisionPointRec(mouse, overview_rect(p, h - footer_h)) {
					st.overview_drag = p
				} else if rl.CheckCollisionPointRec(mouse, close_rect(p)) {
					hide_pane(st, p)
				} else if i := line_at(p, mouse.y); i >= 0 && p.lines[i].ref != format.NONE {
					// A click on a source line's "inlined" tag goes to its next site (#38).
					l := p.lines[i]
					if p.kind == .Source && l.tag != nil && rl.CheckCollisionPointRec(mouse, tag_rect(p, l, line_y(p, i))) do next_site(st, l.ref)
					else do select_line(st, p, i)
				}
			}
			wheel := inp.wheel
			if wheel != 0 {
				p.scroll = clamp(p.scroll - wheel * 3, 0, f32(max(0, len(p.lines) - 1)))
				sync_scroll(st.panes[:], st.anchor, rows())
			}
		}
		if inp.released do st.dragging, st.overview_drag = 0, nil
		if st.overview_drag != nil && inp.down {
			// Dragging in an overview strip scrolls its pane; the others follow.
			overview_scroll(st.overview_drag, mouse.y, h - footer_h)
			for &q, qi in st.panes do if &q == st.overview_drag do st.anchor = qi
			sync_scroll(st.panes[:], st.anchor, rows())
		}
		if !over_ui && st.dragging == 0 {
			hover_border := false
			for k in 1 ..< len(vis) do if abs(mouse.x - st.panes[vis[k]].x) < 5 do hover_border = true
			rl.SetMouseCursor(hover_border ? .RESIZE_EW : .DEFAULT)
		}

		// Keys (not while typing in the function search box).
		if st.mu.focus_id == 0 {
			a := &st.panes[st.anchor]
			step: f32 = 0
			if key_pressed(.DOWN) do step = 1
			if key_pressed(.UP) do step = -1
			if key_pressed(.PAGE_DOWN) do step = rows() - 2
			if key_pressed(.PAGE_UP) do step = -(rows() - 2)
			if step != 0 {
				a.scroll = clamp(a.scroll + step, 0, f32(max(0, len(a.lines) - 1)))
				sync_scroll(st.panes[:], st.anchor, rows())
			}
			if key_pressed(.F) || key_pressed(.SLASH) do st.show_picker = !st.show_picker
			if key_pressed(.I) do st.show_inspector = !st.show_inspector
			if key_pressed(.S) do st.show_summary = !st.show_summary
			if key_pressed(.H) || key_pressed(.F1) do st.show_help = !st.show_help
			if key_pressed(.C) && !inp.command do st.connectors = !st.connectors
			if key_pressed(.C) && inp.command do copy_selection(st, scripted)
			if inp.command && (key_pressed(.EQUAL) || key_pressed(.KP_ADD)) do set_zoom(st, font_size + 2)
			if inp.command && (key_pressed(.MINUS) || key_pressed(.KP_SUBTRACT)) do set_zoom(st, font_size - 2)
			if inp.command && key_pressed(.ZERO) do set_zoom(st, 14)
			if key_pressed(.RIGHT_BRACKET) && int(st.function) + 1 < len(st.result.functions) {go_to_function(st, st.function + 1); st.picker_follow = true}
			if key_pressed(.LEFT_BRACKET) && st.function > 0 {go_to_function(st, st.function - 1); st.picker_follow = true}
			if key_pressed(.N) do jump(st, 1, proc(l: Line) -> bool {return l.group != format.NONE})
			if key_pressed(.P) do jump(st, -1, proc(l: Line) -> bool {return l.group != format.NONE})
			if key_pressed(.U) do jump(st, 1, proc(l: Line) -> bool {return l.group == format.NONE && l.reason != .None})
			if key_pressed(.ESCAPE) {st.selected_pane = nil; st.selected_line = -1; st.selected_group = format.NONE}
		}
		if bench && !scripted {
			a := &st.panes[len(st.panes) - 1]
			st.anchor = len(st.panes) - 1
			a.scroll = f32(int(a.scroll + 3) % max(1, len(a.lines)))
			sync_scroll(st.panes[:], st.anchor, rows())
		}

		mu.begin(&st.mu)
		if st.show_picker do picker_window(st, {i32(panes_w), 0, SIDE_W, i32(st.show_inspector ? h * 0.55 : h)})
		if st.show_inspector do inspector_window(st, {i32(panes_w), i32(st.show_picker ? h * 0.55 : 0), SIDE_W, i32(st.show_picker ? h * 0.45 : h)})
		if st.show_summary do summary_window(st, {60, 60, i32(min(1000, panes_w - 120)), i32(h - 140)})
		if st.show_help do help_window(st, {i32(max(20, panes_w / 2 - 420)), 40, i32(min(840, panes_w - 40)), i32(h - 100)})
		mu.end(&st.mu)

		vis, sum = layout(st, panes_w) // the function or the panes may have changed this frame
		rl.BeginDrawing()
		rl.ClearBackground(BG)
		for i in vis do draw_pane(st, &st.panes[i], h)
		if st.connectors do draw_connectors(st, vis, h)

		// Status bar: what the line under the mouse is, or the keys.
		rl.DrawRectangleRec({0, h - footer_h, panes_w, footer_h}, PANEL)
		rl.DrawLineEx({0, h - footer_h + 0.5}, {panes_w, h - footer_h + 0.5}, 1, RULE)
		status := ""
		if !over_ui {
			p := &st.panes[st.anchor]
			if i := line_at(p, mouse.y); i >= 0 do status = describe(st, p, p.lines[i])
		}
		if rl.GetTime() < st.flash_until do status = st.flash
		if status == "" do status = st.result.meta.mode == .Same_IR ? fmt.tprintf("same-IR mode: one IR lowered by every back end.   %s", HELP) : HELP
		// Closed panes: a chip each at the right of the status bar; a click brings it back.
		chip_x := panes_w - 6
		for c in chips(st, panes_w, h) {
			p := &st.panes[c.pane]
			hot := rl.CheckCollisionPointRec(mouse, c.rect)
			rl.DrawRectangleRounded(c.rect, 0.4, 4, hot ? rl.Color{70, 75, 88, 255} : rl.Color{52, 56, 66, 255})
			draw_text(c.label, {c.rect.x + 6, c.rect.y + 1}, TEXT)
			if hot && inp.pressed do show_pane(st, p)
			chip_x = c.rect.x - 6
		}
		rl.BeginScissorMode(0, i32(h - footer_h), i32(chip_x - 10), i32(footer_h))
		draw_text(fmt.ctprintf("%s", status), {10, h - footer_h + 4}, status == HELP ? DIM : TEXT)
		rl.EndScissorMode()

		// Hover: an "inlined" tag lists its sites; a cut-off line is shown whole.
		if !over_ui && st.dragging == 0 {
			p := &st.panes[st.anchor]
			if i := line_at(p, mouse.y); i >= 0 {
				l := p.lines[i]
				if p.kind == .Source && l.tag != nil && rl.CheckCollisionPointRec(mouse, tag_rect(p, l, line_y(p, i))) {
					tip := "this line's code is in several places (click to go to the next):"
					for s in st.sites[l.ref] do tip = fmt.tprintf("%s\n  %s", tip, site_text(&st.result, s))
					tooltip(fmt.ctprintf("%s", tip), mouse, panes_w)
				} else if l.full != nil {
					tooltip(l.full, mouse, panes_w) // a switch with its cases, one per line
				} else if l.text_w > text_room(p, l) {
					tooltip(l.text, mouse, panes_w)
				}
			} else if mouse.y < header_h && measure(p.title) > p.w - 40 {
				tooltip(p.title, mouse, panes_w) // a cut title, whole
			}
		}
		mu_render(&st.mu)
		rl.EndDrawing()
		free_all(context.temp_allocator)

		append(&frames, time.duration_milliseconds(time.tick_since(start)))
		if frames[len(frames) - 1] > 10 && os.get_env("ISADIFF_TIMING", context.temp_allocator) != "" do fmt.eprintf("slow frame %d: %.1f ms (script line %d)\n", len(frames), frames[len(frames) - 1], script.at)
		if scripted && script.screenshot != "" {save_screenshot(script.screenshot); script.screenshot = ""}
		if scripted && script.dump {dump_state(st); script.dump = false}
		if scripted && script.quit do break
		if screenshot != "" && len(frames) == 30 {
			save_screenshot(screenshot)
			if !bench do break
		}
		if bench && !scripted && len(frames) >= 600 do break
	}
	if bench {
		warm := frames[min(5, len(frames)):] // the first frames warm up the window and the font
		slice.sort(warm)
		sum := 0.0
		for f in warm do sum += f
		lines := 0
		for p in st.panes do lines = max(lines, len(p.lines))
		fmt.printf("%d panes, up to %d lines: frame avg %.2f ms, p99 %.2f ms (load %.0f ms)\n", len(st.panes), lines,
			sum / f64(max(1, len(warm))), len(warm) > 0 ? warm[(len(warm) - 1) * 99 / 100] : 0, load_ms)
	}
}

// Indices of the panes shown, left to right.
visible :: proc(st: ^State) -> []int {
	vis := make([dynamic]int, context.temp_allocator)
	for p, i in st.panes do if !p.hidden do append(&vis, i)
	return vis[:]
}

// A shared IR pane stands for every target's IR pane: it is hidden only if
// all of them are.
is_hidden :: proc(st: ^State, p: ^Pane) -> bool {
	if !p.shared do return st.hidden[p.key]
	for _, t in st.result.targets do if !st.hidden[{.IR, t}] do return false
	return true
}

hide_pane :: proc(st: ^State, p: ^Pane) {
	if len(visible(st)) <= 1 do return // keep one
	if p.shared {
		for _, t in st.result.targets do st.hidden[{.IR, t}] = true
	} else {
		st.hidden[p.key] = true
	}
	p.hidden = true
	if st.selected_pane == p {st.selected_pane = nil; st.selected_line = -1}
}

show_pane :: proc(st: ^State, p: ^Pane) {
	if p.shared {
		for _, t in st.result.targets do delete_key(&st.hidden, Pane_Key{.IR, t})
	} else {
		delete_key(&st.hidden, p.key)
	}
	p.hidden = false
}

// The state as text, for tests (--script ... dump).
dump_state :: proc(st: ^State) {
	r := &st.result
	fmt.printf("function: %s\n", function_name(r, st.function))
	fmt.printf("text size: %.0f\n", font_size)
	for p in st.panes do fmt.printf("pane: %s [scroll %d]%s\n", p.title, int(p.scroll), p.hidden ? " (closed)" : "")
	if st.selected_pane != nil && st.selected_line >= 0 {
		fmt.printf("selected: %s: %s\n", st.selected_pane.title, st.selected_pane.lines[st.selected_line].text)
	}
	if st.selected_group != format.NONE do fmt.printf("selected group: %d\n", st.selected_group)
	for line in strings.split_lines(st.copied, context.temp_allocator) do if line != "" do fmt.printf("copied: %s\n", line)
	for p in st.panes {
		n := 0
		for l in p.lines do if l.jump != 0 do n += 1
		if n > 0 do fmt.printf("jumps: %s: %d\n", p.title, n)
	}
	fmt.printf("windows:%s%s%s%s%s\n", st.show_picker ? " functions" : "", st.show_inspector ? " details" : "", st.show_summary ? " summary" : "", st.show_help ? " help" : "", st.connectors ? " connectors" : "")
}

// Places the visible panes side by side; returns them and their total weight.
layout :: proc(st: ^State, panes_w: f32) -> (vis: []int, sum: f32) {
	vis = visible(st)
	for i in vis do sum += st.fracs[i]
	x: f32 = 0
	for &p in st.panes do p.w = 0
	for i in vis {p := &st.panes[i]; p.x = x; p.w = st.fracs[i] / sum * panes_w; x += p.w}
	for &p in st.panes do if f32(len(p.lines)) <= rows() do p.scroll = 0 // a pane that fits never scrolls
	if st.anchor >= len(st.panes) || st.panes[st.anchor].hidden do st.anchor = vis[0]
	return
}

Chip :: struct {
	rect:  rl.Rectangle,
	label: cstring,
	pane:  int,
}

// The chips of the closed panes, right to left at the end of the status bar.
chips :: proc(st: ^State, panes_w, h: f32) -> []Chip {
	out := make([dynamic]Chip, context.temp_allocator)
	x := panes_w - 6
	for p, i in st.panes do if p.hidden {
		label := fmt.ctprintf("+ %s", p.title)
		rect := rl.Rectangle{x - measure(label) - 14, h - footer_h + 3, measure(label) + 12, footer_h - 6}
		x = rect.x - 6
		append(&out, Chip{rect, label, i})
	}
	return out[:]
}

// Script clicks that name their target (close <pane>, chip <pane>, line <pane>
// <text> [tag]): the position from the current layout.
resolve_script_click :: proc(st: ^State, s: ^Script, panes_w, h: f32) {
	if s.aim == "" do return
	defer s.aim = ""
	center :: proc(r: rl.Rectangle) -> rl.Vector2 {return {r.x + r.width / 2, r.y + r.height / 2}}
	pane: ^Pane
	for &p in st.panes do if strings.has_prefix(string(p.title), s.aim_pane) {pane = &p; break}
	if pane == nil {fmt.eprintf("script: no pane %q\n", s.aim_pane); return}
	switch s.aim {
	case "close":
		s.mouse = center(close_rect(pane))
	case "chip":
		for c in chips(st, panes_w, h) do if &st.panes[c.pane] == pane do s.mouse = center(c.rect)
	case "hover":
		if st.selected_pane != nil && st.selected_line >= 0 {
			p := st.selected_pane
			s.mouse = {p.x + p.gutter_w + 20, line_y(p, st.selected_line) + line_h / 2}
		}
	case "line":
		for l, i in pane.lines do if strings.contains(string(l.text), s.aim_text) {
			pane.scroll = max(0, f32(i) - 3)
			y := line_y(pane, i)
			s.mouse = s.aim_tag ? center(tag_rect(pane, l, y)) : {pane.x + pane.gutter_w + 20, y + line_h / 2}
			break
		}
	}
	inp.mouse = s.mouse
}

// Copies the selected piece (all its lines, per pane) or the selected line as
// text. Scripts keep it in st.copied instead of the real clipboard.
copy_selection :: proc(st: ^State, scripted: bool) {
	r := &st.result
	b := strings.builder_make(context.temp_allocator)
	lines := 0
	if st.selected_group != format.NONE {
		g := st.selected_group
		fmt.sbprintf(&b, "%s: %s\n", function_name(r, st.function), group_sentence(r, g))
		for p in st.panes {
			if p.hidden do continue
			first := true
			for l in p.lines do if l.group == g {
				if first {fmt.sbprintf(&b, "== %s\n", p.title); first = false}
				fmt.sbprintf(&b, "%8s  %s\n", l.gutter, l.text)
				lines += 1
			}
		}
	} else if st.selected_pane != nil && st.selected_line >= 0 {
		l := st.selected_pane.lines[st.selected_line]
		fmt.sbprintf(&b, "%s  %s\n", l.gutter, l.text)
		lines = 1
	} else {
		st.flash, st.flash_until = "nothing selected to copy: click a line first", rl.GetTime() + 2
		return
	}
	text := strings.to_string(b)
	delete(st.copied)
	st.copied = strings.clone(text)
	if !scripted do rl.SetClipboardText(fmt.ctprintf("%s", text))
	st.flash, st.flash_until = fmt.aprintf("copied %d line%s", lines, lines == 1 ? "" : "s"), rl.GetTime() + 2
}

// Changes the text size (10 to 28 points): sizes scale along, the font is
// rasterized again, the panes are rebuilt with their scroll and selection.
set_zoom :: proc(st: ^State, size: f32) {
	size := clamp(size, 10, 28)
	if size == font_size do return
	z := size / 14
	font_size, line_h, header_h, footer_h = size, math.round(18 * z), math.round(40 * z), math.round(24 * z)
	if font_path != nil {
		rl.UnloadFont(font)
		font = rl.LoadFontEx(font_path, i32(font_size * dpi), nil, 0)
		rl.SetTextureFilter(font.texture, .BILINEAR)
	}
	scroll := make(map[Pane_Key]f32, context.temp_allocator)
	for p in st.panes do scroll[p.key] = p.scroll
	sel_pane, sel_line, sel_group := -1, st.selected_line, st.selected_group
	for &p, i in st.panes do if &p == st.selected_pane do sel_pane = i
	go_to_function(st, st.function)
	for &p in st.panes do p.scroll = scroll[p.key] or_else 0
	if sel_pane >= 0 && sel_pane < len(st.panes) && sel_line < len(st.panes[sel_pane].lines) {
		st.selected_pane, st.selected_line, st.selected_group = &st.panes[sel_pane], sel_line, sel_group
	}
	st.flash, st.flash_until = fmt.aprintf("text size %.0f", font_size), rl.GetTime() + 1.5
}

// Saves the window as a PNG at its render size. (On a Retina screen raylib's
// screenshot is twice too big, with the window in its lower left quarter.)
save_screenshot :: proc(path: string) {
	img := rl.LoadImageFromScreen()
	defer rl.UnloadImage(img)
	rw, rh := rl.GetRenderWidth(), rl.GetRenderHeight()
	if img.width > rw || img.height > rh {
		rl.ImageCrop(&img, {0, f32(img.height - rh), f32(rw), f32(rh)})
	}
	rl.ExportImage(img, fmt.ctprintf("%s", path))
}
