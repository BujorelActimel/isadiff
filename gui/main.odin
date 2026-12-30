// isadiff GUI: shows a result (result.isadiff) as panes of source, IR and
// machine code per target, coloured and scrolled together by match group.
//
//   isadiff-gui <result.isadiff> [--function <name>] [--summary] [--bench] [--screenshot <file.png>]
//
// Keys: f functions, i inspector, s summary, c connectors, n / p next /
// previous group, u next code without an IR origin, arrows / page up / page
// down to scroll, Escape to clear the selection.
package main

import "core:fmt"
import "core:os"
import "core:slice"
import "core:time"
import mu "vendor:microui"
import rl "vendor:raylib"
import "format"

FONT_SIZE :: 14
LINE_H :: 17
HEADER_H :: 20
SIDE_W :: 380

State :: struct {
	result:           format.Result,
	panes:            [dynamic]Pane,
	mu:               mu.Context,
	anchor:           int, // the pane scrolling leads
	selected_pane:    ^Pane,
	selected_line:    int,
	selected_group:   u32,
	show_picker:      bool,
	show_inspector:   bool,
	show_summary:     bool,
	connectors:       bool,
	search:           [64]u8,
	search_len:       int,
	only_delta:       bool,
	only_target_only: bool,
	sort:             Summary_Sort,
	dragging:         int,
	sites:            map[u32][dynamic]Site, // source line -> where its code is (#38)
	site_cursor:      map[u32]int,
}

font: rl.Font
dpi: f32 = 1

draw_text :: proc(s: cstring, pos: rl.Vector2, colour: rl.Color) {
	rl.DrawTextEx(font, s, pos, FONT_SIZE, 0, colour)
}

measure :: proc(s: cstring) -> f32 {
	return rl.MeasureTextEx(font, s, FONT_SIZE, 0).x
}

// Scrolls every pane to a function.
go_to_function :: proc(st: ^State, f: u32) {
	r := &st.result
	for &p in st.panes {
		for l, i in p.lines {
			hit := false
			switch p.kind {
			case .IR: hit = r.ir_lines[l.ref].function == f && l.kind == u8(format.Ir_Kind.Function)
			case .Machine: hit = r.mc_lines[l.ref].function == f && l.kind == u8(format.Mc_Kind.Function)
			case .Source:
			}
			if hit {p.scroll = f32(i); break}
		}
	}
	// The source pane: the first source line of the function's IR.
	for l in r.ir_lines {
		if l.function != f || l.loc == format.NONE do continue
		loc := r.locs[l.loc]
		for line, i in st.panes[0].lines do if line.ref == r.files[loc.file].first_line + loc.line - 1 {
			st.panes[0].scroll = max(0, f32(i) - 3)
			return
		}
	}
}

// Selects the line showing an IR or machine line, scrolls it into view, and
// lines the other panes up with it.
select_ref :: proc(st: ^State, kind: Pane_Kind, target: int, ref: u32) {
	for &p, pi in st.panes {
		if p.kind != kind || (kind != .Source && p.target != target && !(kind == .IR && st.result.meta.mode == .Same_IR)) do continue
		for l, i in p.lines do if l.ref == ref {
			select_line(st, &p, i)
			p.scroll = max(0, f32(i) - 5)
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
	return (f32(rl.GetScreenHeight()) - HEADER_H) / LINE_H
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

main :: proc() {
	if len(os.args) < 2 {
		fmt.eprintln("usage: isadiff-gui <result.isadiff> [--bench] [--screenshot <file.png>]")
		os.exit(2)
	}
	bench := false
	screenshot, start_function := "", ""
	start_summary := false
	for a, i in os.args[2:] {
		if a == "--bench" do bench = true
		if a == "--screenshot" && i + 3 < len(os.args) do screenshot = os.args[i + 3]
		if a == "--function" && i + 3 < len(os.args) do start_function = os.args[i + 3]
		if a == "--summary" do start_summary = true
	}
	st := new(State)
	st.selected_line = -1
	st.selected_group = format.NONE
	st.show_picker = true
	err: string
	st.result, err = format.load(os.args[1])

	rl.SetConfigFlags({.WINDOW_HIGHDPI, .WINDOW_RESIZABLE, .MSAA_4X_HINT})
	if !bench do rl.SetConfigFlags({.VSYNC_HINT})
	rl.InitWindow(1600, 1000, "isadiff")
	defer rl.CloseWindow()
	dpi = rl.GetWindowScaleDPI().x
	fonts := [?]cstring{"/System/Library/Fonts/SFNSMono.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"}
	font = rl.GetFontDefault()
	for f in fonts do if os.exists(string(f)) {
		font = rl.LoadFontEx(f, i32(FONT_SIZE * dpi), nil, 0)
		rl.SetTextureFilter(font.texture, .BILINEAR)
		break
	}
	if bench do fmt.printf("window %dx%d, render %dx%d, dpi %.1f\n", rl.GetScreenWidth(), rl.GetScreenHeight(), rl.GetRenderWidth(), rl.GetRenderHeight(), dpi)

	mu.init(&st.mu)
	st.mu.text_width = mu_text_width
	st.mu.text_height = mu_text_height

	if err == "" {
		st.panes = build_panes(&st.result)
		st.sites = build_sites(&st.result)
	}
	st.show_summary = start_summary
	for f, fi in st.result.functions do if start_function != "" && format.str(&st.result, f.name) == start_function {
		go_to_function(st, u32(fi))
		for m, mi in st.result.mc_lines do if m.function == u32(fi) && m.kind == .Code {
			select_ref(st, .Machine, int(m.target), u32(mi))
			break
		}
	}
	frames: [dynamic]f64
	for !rl.WindowShouldClose() {
		start := time.tick_now()
		w, h := f32(rl.GetScreenWidth()), f32(rl.GetScreenHeight())
		if err != "" {
			rl.BeginDrawing()
			rl.ClearBackground(rl.RAYWHITE)
			draw_text(fmt.ctprintf("cannot open %s:\n%s", os.args[1], err), {20, 20}, rl.MAROON)
			rl.EndDrawing()
			continue
		}
		side := st.show_picker || st.show_inspector ? f32(SIDE_W) : 0
		panes_w := w - side
		if len(st.panes) > 0 && (st.panes[len(st.panes) - 1].x + st.panes[len(st.panes) - 1].w != panes_w || st.panes[0].w == 0) {
			for &p, i in st.panes {p.w = panes_w / f32(len(st.panes)); p.x = f32(i) * p.w}
		}

		mouse := rl.GetMousePosition()
		over_ui := st.mu.hover_root != nil || mouse.x >= panes_w
		mu_input(&st.mu)

		if !over_ui {
			for p, i in st.panes do if mouse.x >= p.x && mouse.x < p.x + p.w do st.anchor = i
			// Pane borders: drag to resize.
			if rl.IsMouseButtonPressed(.LEFT) do for p, i in st.panes[1:] do if abs(mouse.x - p.x) < 4 do st.dragging = i + 1
			if st.dragging > 0 {
				left, right := &st.panes[st.dragging - 1], &st.panes[st.dragging]
				end := right.x + right.w
				left.w = clamp(mouse.x - left.x, 60, end - left.x - 60)
				right.x = left.x + left.w
				right.w = end - right.x
			} else if rl.IsMouseButtonPressed(.LEFT) {
				p := &st.panes[st.anchor]
				if i := line_at(p, mouse.y); i >= 0 {
					// A click on a source line's badge goes to its next site (#38).
					_, rect, has_badge := badge(st, p, p.lines[i], HEADER_H + f32(i - int(p.scroll)) * LINE_H)
					if has_badge && rl.CheckCollisionPointRec(mouse, rect) do next_site(st, p.lines[i].ref)
					else do select_line(st, p, i)
				}
			}
			wheel := rl.GetMouseWheelMove()
			if wheel != 0 {
				a := &st.panes[st.anchor]
				a.scroll = clamp(a.scroll - wheel * 3, 0, f32(max(0, len(a.lines) - 1)))
				sync_scroll(st.panes[:], st.anchor, rows())
			}
		}
		if rl.IsMouseButtonReleased(.LEFT) do st.dragging = 0

		// Keys (not while typing in the function search box).
		if st.mu.focus_id == 0 {
			a := &st.panes[st.anchor]
			step: f32 = 0
			if rl.IsKeyPressed(.DOWN) || rl.IsKeyPressedRepeat(.DOWN) do step = 1
			if rl.IsKeyPressed(.UP) || rl.IsKeyPressedRepeat(.UP) do step = -1
			if rl.IsKeyPressed(.PAGE_DOWN) do step = rows() - 2
			if rl.IsKeyPressed(.PAGE_UP) do step = -(rows() - 2)
			if step != 0 {
				a.scroll = clamp(a.scroll + step, 0, f32(max(0, len(a.lines) - 1)))
				sync_scroll(st.panes[:], st.anchor, rows())
			}
			if rl.IsKeyPressed(.F) || rl.IsKeyPressed(.SLASH) do st.show_picker = !st.show_picker
			if rl.IsKeyPressed(.I) do st.show_inspector = !st.show_inspector
			if rl.IsKeyPressed(.S) do st.show_summary = !st.show_summary
			if rl.IsKeyPressed(.C) do st.connectors = !st.connectors
			if rl.IsKeyPressed(.N) do jump(st, 1, proc(l: Line) -> bool {return l.group != format.NONE})
			if rl.IsKeyPressed(.P) do jump(st, -1, proc(l: Line) -> bool {return l.group != format.NONE})
			if rl.IsKeyPressed(.U) do jump(st, 1, proc(l: Line) -> bool {return l.group == format.NONE && l.reason != .None})
			if rl.IsKeyPressed(.ESCAPE) {st.selected_pane = nil; st.selected_line = -1; st.selected_group = format.NONE}
		}
		if bench {
			a := &st.panes[len(st.panes) - 1]
			st.anchor = len(st.panes) - 1
			a.scroll = f32(int(a.scroll + 3) % max(1, len(a.lines)))
			sync_scroll(st.panes[:], st.anchor, rows())
		}

		mu.begin(&st.mu)
		if st.show_picker do picker_window(st, {i32(panes_w), 0, SIDE_W, i32(st.show_inspector ? h / 2 : h)})
		if st.show_inspector do inspector_window(st, {i32(panes_w), i32(st.show_picker ? h / 2 : 0), SIDE_W, i32(st.show_picker ? h / 2 : h)})
		if st.show_summary do summary_window(st, {80, 60, i32(min(900, panes_w - 160)), i32(h - 120)})
		mu.end(&st.mu)

		rl.BeginDrawing()
		rl.ClearBackground({250, 250, 248, 255})
		for &p in st.panes do draw_pane(st, &p, h)
		if st.connectors do draw_connectors(st, h)
		// Hover: the whole line, which may be cut off by the pane width.
		if !over_ui {
			p := &st.panes[st.anchor]
			i := line_at(p, mouse.y)
			_, rect, has_badge := badge(st, p, i >= 0 ? p.lines[i] : {}, HEADER_H + f32(i - int(p.scroll)) * LINE_H)
			if i >= 0 && has_badge && rl.CheckCollisionPointRec(mouse, rect) {
				// The badge's sites, one per line; a click cycles through them.
				tip := fmt.tprintf("click to go to the next one:")
				for s in st.sites[p.lines[i].ref] do tip = fmt.tprintf("%s\n%s", tip, site_text(&st.result, s))
				ctip := fmt.ctprintf("%s", tip)
				size := rl.MeasureTextEx(font, ctip, FONT_SIZE, 0)
				x := min(mouse.x + 12, w - size.x - 12)
				rl.DrawRectangleRec({x, mouse.y + 14, size.x + 10, size.y + 6}, {255, 255, 225, 245})
				draw_text(ctip, {x + 5, mouse.y + 17}, rl.BLACK)
			} else if i >= 0 && measure(p.lines[i].text) + p.gutter_w > p.w {
				size := rl.MeasureTextEx(font, p.lines[i].text, FONT_SIZE, 0)
				x := min(mouse.x + 12, w - size.x - 12)
				rl.DrawRectangleRec({x, mouse.y + 14, size.x + 10, size.y + 6}, {255, 255, 225, 245})
				draw_text(p.lines[i].text, {x + 5, mouse.y + 17}, rl.BLACK)
			}
		}
		mu_render(&st.mu)
		if st.result.meta.mode == .Same_IR do draw_text("same IR: one IR lowered by every back end", {w - side - 330, 3}, rl.MAROON)
		rl.EndDrawing()
		free_all(context.temp_allocator)

		append(&frames, time.duration_milliseconds(time.tick_since(start)))
		if screenshot != "" && len(frames) == 30 {
			rl.TakeScreenshot(fmt.ctprintf("%s", screenshot))
			if !bench do break
		}
		if bench && len(frames) >= 600 do break
	}
	if bench {
		slice.sort(frames[1:])
		sum := 0.0
		for f in frames[1:] do sum += f
		lines := 0
		for p in st.panes do lines = max(lines, len(p.lines))
		fmt.printf("%d panes, up to %d lines: frame avg %.2f ms, p99 %.2f ms\n", len(st.panes), lines,
			sum / f64(len(frames) - 1), frames[1:][(len(frames) - 1) * 99 / 100])
	}
}
