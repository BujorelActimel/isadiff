// GUI stack spike (#24), candidate 1: raylib with hand-rolled panes.
// Throwaway: measures frame time on a real result scaled up.
//
//   odin run spike/raylib -o:speed -- <result.isadiff> [--bench] [--scale N]
package spike

import "core:fmt"
import "core:os"
import "core:slice"
import "core:strconv"
import "core:strings"
import "core:time"
import rl "vendor:raylib"
import format "../../gui/format"

Line :: struct {
	text:  cstring,
	group: u32, // format.NONE if none
}

Pane :: struct {
	title:  cstring,
	lines:  []Line,
	x, w:   f32,
	scroll: f32, // first visible line (fractional)
	first:  map[u32]int, // group -> first line with it
}

FONT_SIZE :: 15
LINE_H :: 18

palette := [16]rl.Color {
	{230, 159, 0, 70}, {86, 180, 233, 70}, {0, 158, 115, 70}, {240, 228, 66, 70},
	{0, 114, 178, 70}, {213, 94, 0, 70}, {204, 121, 167, 70}, {120, 120, 255, 70},
	{255, 120, 120, 70}, {120, 220, 120, 70}, {180, 120, 60, 70}, {60, 180, 180, 70},
	{200, 200, 80, 70}, {150, 80, 200, 70}, {80, 150, 80, 70}, {200, 80, 120, 70},
}

main :: proc() {
	if len(os.args) < 2 {
		fmt.eprintln("usage: spike <result.isadiff> [--bench] [--scale N]")
		os.exit(2)
	}
	bench := false
	scale := 20
	for a, i in os.args[2:] {
		if a == "--bench" do bench = true
		if a == "--scale" do scale, _ = strconv.parse_int(os.args[i + 3])
	}
	r, err := format.load(os.args[1])
	if err != "" {
		fmt.eprintln(err)
		os.exit(1)
	}

	// Panes: source, then per target IR and machine. Lines repeated `scale` times.
	panes: [dynamic]Pane
	src: [dynamic]Line
	for _ in 0 ..< scale do for s in r.source_lines do append(&src, Line{strings.clone_to_cstring(format.str(&r, s)), format.NONE})
	append(&panes, Pane{title = "source", lines = src[:]})
	for t, ti in r.targets {
		ir, mc: [dynamic]Line
		for _ in 0 ..< scale {
			for l in r.ir_lines do if int(l.target) == ti do append(&ir, Line{strings.clone_to_cstring(format.str(&r, l.text)), l.group})
			for m in r.mc_lines do if int(m.target) == ti do append(&mc, Line{strings.clone_to_cstring(format.str(&r, m.text)), m.group})
		}
		name := format.str(&r, t.name)
		append(&panes, Pane{title = strings.clone_to_cstring(fmt.tprintf("%s IR", name)), lines = ir[:]})
		append(&panes, Pane{title = strings.clone_to_cstring(fmt.tprintf("%s machine", name)), lines = mc[:]})
	}
	for &p in panes {
		for l, i in p.lines do if l.group != format.NONE && l.group not_in p.first do p.first[l.group] = i
	}

	rl.SetConfigFlags({.WINDOW_HIGHDPI, .WINDOW_RESIZABLE, .MSAA_4X_HINT})
	if !bench do rl.SetConfigFlags({.VSYNC_HINT})
	rl.InitWindow(1600, 1000, "isadiff spike: raylib")
	defer rl.CloseWindow()
	dpi := rl.GetWindowScaleDPI().x
	font := rl.LoadFontEx("/System/Library/Fonts/SFNSMono.ttf", i32(FONT_SIZE * dpi), nil, 0)
	rl.SetTextureFilter(font.texture, .BILINEAR)

	frames: [dynamic]f64
	dragging := -1
	for !rl.WindowShouldClose() {
		start := time.tick_now()
		w := f32(rl.GetScreenWidth())
		h := f32(rl.GetScreenHeight())
		// Layout: equal widths, unless dragged.
		if panes[0].w == 0 do for &p, i in panes {p.w = w / f32(len(panes)); p.x = f32(i) * p.w}
		mouse := rl.GetMousePosition()
		anchor := 0
		for p, i in panes do if mouse.x >= p.x && mouse.x < p.x + p.w do anchor = i

		// Splitters.
		if rl.IsMouseButtonPressed(.LEFT) do for p, i in panes[1:] do if abs(mouse.x - p.x) < 4 do dragging = i + 1
		if rl.IsMouseButtonReleased(.LEFT) do dragging = -1
		if dragging > 0 {
			left := &panes[dragging - 1]
			right := &panes[dragging]
			end := right.x + right.w
			left.w = max(60, mouse.x - left.x)
			right.x = left.x + left.w
			right.w = max(60, end - right.x)
		}

		// Scroll the anchor pane; the others follow its group.
		wheel := rl.GetMouseWheelMove()
		if bench {
			anchor = len(panes) - 1
			wheel = -3
		}
		a := &panes[anchor]
		a.scroll = clamp(a.scroll - wheel * 3, 0, f32(max(0, len(a.lines) - 1)))
		focus := int(a.scroll) + int(h / LINE_H / 3)
		g := format.NONE
		for i := focus; i >= 0 && i < len(a.lines); i -= 1 do if a.lines[i].group != format.NONE {g = a.lines[i].group; break}
		if g != format.NONE {
			for &p, i in panes {
				if i == anchor do continue
				if at, ok := p.first[g]; ok do p.scroll = f32(at) - f32(focus - int(a.scroll))
			}
		}

		rl.BeginDrawing()
		rl.ClearBackground({250, 250, 248, 255})
		hover := ""
		for &p in panes {
			p.scroll = max(p.scroll, 0)
			rl.BeginScissorMode(i32(p.x), 0, i32(p.w), i32(h))
			rl.DrawRectangleRec({p.x, 0, p.w, LINE_H + 4}, {230, 230, 228, 255})
			rl.DrawTextEx(font, p.title, {p.x + 6, 2}, FONT_SIZE, 0, rl.DARKGRAY)
			first := int(p.scroll)
			for row := 0; f32(row) * LINE_H < h - LINE_H; row += 1 {
				i := first + row
				if i >= len(p.lines) do break
				y := LINE_H + 6 + f32(row) * LINE_H
				l := p.lines[i]
				if l.group != format.NONE do rl.DrawRectangleRec({p.x, y, p.w, LINE_H}, palette[l.group % 16])
				rl.DrawTextEx(font, l.text, {p.x + 6, y + 1}, FONT_SIZE, 0, rl.BLACK)
				if mouse.x >= p.x && mouse.x < p.x + p.w && mouse.y >= y && mouse.y < y + LINE_H do hover = string(l.text)
			}
			rl.EndScissorMode()
			rl.DrawLineEx({p.x, 0}, {p.x, h}, 1, rl.GRAY)
		}
		if hover != "" {
			tip := strings.clone_to_cstring(hover, context.temp_allocator)
			size := rl.MeasureTextEx(font, tip, FONT_SIZE, 0)
			rl.DrawRectangleRec({mouse.x + 12, mouse.y + 12, size.x + 12, size.y + 8}, {255, 255, 225, 240})
			rl.DrawTextEx(font, tip, {mouse.x + 18, mouse.y + 16}, FONT_SIZE, 0, rl.BLACK)
		}
		rl.EndDrawing()
		free_all(context.temp_allocator)
		append(&frames, time.duration_milliseconds(time.tick_since(start)))
		if bench && len(frames) == 300 do rl.TakeScreenshot("spike-raylib.png")
		if bench && len(frames) >= 600 do break
	}
	if bench {
		slice.sort(frames[:])
		sum := 0.0
		for f in frames do sum += f
		lines := 0
		for p in panes do lines = max(lines, len(p.lines))
		fmt.printf("raylib: %d panes, up to %d lines each: frame avg %.2f ms, p99 %.2f ms, max %.2f ms\n",
			len(panes), lines, sum / f64(len(frames)), frames[len(frames) * 99 / 100], frames[len(frames) - 1])
	}
}
