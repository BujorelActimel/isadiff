// Input, one snapshot per frame: read from raylib, or from a script
// (--script, #41) so that interactions can be tested without a person.
//
// Script commands, one per frame: move x y | click x y | down x y | up x y |
// wheel d | key <name> | type <text> | wait <frames> | shot <file.png> | dump | quit
// Clicks on named targets: close <pane> | chip <pane> | line <pane> | <text> [| tag]
// hover: the mouse onto the selected line (without a click)
package main

import "core:fmt"
import "core:os"
import "core:strconv"
import "core:strings"
import rl "vendor:raylib"

Input :: struct {
	mouse:             rl.Vector2,
	pressed, released: bool, // left button, this frame
	down:              bool, // left button held
	wheel:             f32,
	keys:              [16]rl.KeyboardKey, // pressed this frame (with repeats)
	nkeys:             int,
	keys_up:           [16]rl.KeyboardKey, // released this frame
	nkeys_up:          int,
	text:              [64]u8, // typed this frame
	ntext:             int,
	command:           bool, // Cmd (macOS) or Ctrl held
}

inp: Input

key_pressed :: proc(k: rl.KeyboardKey) -> bool {
	for x in inp.keys[:inp.nkeys] do if x == k do return true
	return false
}

key_released :: proc(k: rl.KeyboardKey) -> bool {
	for x in inp.keys_up[:inp.nkeys_up] do if x == k do return true
	return false
}

push_key :: proc(k: rl.KeyboardKey) {
	if inp.nkeys < len(inp.keys) {inp.keys[inp.nkeys] = k; inp.nkeys += 1}
}

REPEATING := [?]rl.KeyboardKey{.UP, .DOWN, .LEFT, .RIGHT, .BACKSPACE, .PAGE_UP, .PAGE_DOWN}
HELD := [?]rl.KeyboardKey{.LEFT_SHIFT, .RIGHT_SHIFT, .LEFT_CONTROL, .RIGHT_CONTROL, .LEFT_SUPER, .RIGHT_SUPER, .BACKSPACE, .ENTER, .LEFT, .RIGHT}

read_input :: proc() {
	inp = {}
	inp.mouse = rl.GetMousePosition()
	inp.pressed = rl.IsMouseButtonPressed(.LEFT)
	inp.released = rl.IsMouseButtonReleased(.LEFT)
	inp.down = rl.IsMouseButtonDown(.LEFT)
	inp.command = rl.IsKeyDown(.LEFT_SUPER) || rl.IsKeyDown(.RIGHT_SUPER) || rl.IsKeyDown(.LEFT_CONTROL) || rl.IsKeyDown(.RIGHT_CONTROL)
	inp.wheel = rl.GetMouseWheelMove()
	for k := rl.GetKeyPressed(); k != .KEY_NULL; k = rl.GetKeyPressed() do push_key(k)
	for k in REPEATING do if rl.IsKeyPressedRepeat(k) do push_key(k)
	for k in HELD do if rl.IsKeyReleased(k) && inp.nkeys_up < len(inp.keys_up) {inp.keys_up[inp.nkeys_up] = k; inp.nkeys_up += 1}
	for ch := rl.GetCharPressed(); ch != 0; ch = rl.GetCharPressed() {
		if ch < 128 && inp.ntext < len(inp.text) {inp.text[inp.ntext] = u8(ch); inp.ntext += 1}
	}
}

Script :: struct {
	lines:      []string,
	at:         int,
	wait:       int,
	mouse:      rl.Vector2,
	release:    bool, // a click releases the button in the next frame
	held:       bool, // the button is down (down ... up)
	screenshot: string, // taken at the end of this frame
	quit:       bool,
	dump:       bool, // print the state at the end of this frame
	aim:        string, // a click on a named target: "close", "chip" or "line"
	aim_pane:   string, // the pane (title prefix)
	aim_text:   string, // the line (text substring)
	aim_tag:    bool, // on the line's tag
}

load_script :: proc(path: string) -> (s: Script, ok: bool) {
	data, err := os.read_entire_file(path, context.allocator)
	if err != nil do return
	s.lines = strings.split_lines(string(data))
	return s, true
}

key_named :: proc(name: string) -> (rl.KeyboardKey, bool) {
	switch name {
	case "up": return .UP, true
	case "down": return .DOWN, true
	case "pageup": return .PAGE_UP, true
	case "pagedown": return .PAGE_DOWN, true
	case "esc": return .ESCAPE, true
	case "enter": return .ENTER, true
	case "backspace": return .BACKSPACE, true
	case "slash": return .SLASH, true
	case "[": return .LEFT_BRACKET, true
	case "]": return .RIGHT_BRACKET, true
	case "=": return .EQUAL, true
	case "-": return .MINUS, true
	case "0": return .ZERO, true
	}
	return .KEY_NULL, false
}

// Runs the script's next command as this frame's input.
script_input :: proc(s: ^Script) {
	inp = {}
	inp.mouse = s.mouse
	if s.release {inp.released = true; s.release = false}
	inp.down = s.held
	if s.wait > 0 {s.wait -= 1; return}
	for s.at < len(s.lines) {
		f := strings.fields(s.lines[s.at], context.temp_allocator)
		s.at += 1
		if len(f) == 0 || strings.has_prefix(f[0], "#") do continue
		num :: proc(f: []string, i: int) -> f32 {
			v, _ := strconv.parse_f32(i < len(f) ? f[i] : "0")
			return v
		}
		switch f[0] {
		case "move": s.mouse = {num(f, 1), num(f, 2)}
		case "click": s.mouse = {num(f, 1), num(f, 2)}; inp.pressed = true; s.release = true
		case "down": s.mouse = {num(f, 1), num(f, 2)}; inp.pressed = true; s.held = true; inp.down = true
		case "up": s.mouse = {num(f, 1), num(f, 2)}; inp.released = true; s.held = false; inp.down = false
		case "wheel": inp.wheel = num(f, 1)
		case "key":
			name := len(f) > 1 ? f[1] : ""
			if strings.has_prefix(name, "cmd+") {inp.command = true; name = name[4:]}
			if k, ok := key_named(name); ok {
				push_key(k)
			} else if len(name) == 1 && name[0] >= 'a' && name[0] <= 'z' {
				push_key(rl.KeyboardKey(int(name[0]) - 'a' + int(rl.KeyboardKey.A)))
			} else {
				fmt.eprintf("script: unknown key %q\n", name)
			}
		case "type":
			text := strings.join(f[1:], " ", context.temp_allocator)
			for c in transmute([]u8)text do if inp.ntext < len(inp.text) {inp.text[inp.ntext] = c; inp.ntext += 1}
		case "wait": s.wait = int(num(f, 1)) - 1
		case "shot": s.screenshot = len(f) > 1 ? f[1] : "shot.png"
		case "quit": s.quit = true
		case "dump": s.dump = true
		case "hover":
			// The mouse onto the selected line (no click), for screenshots.
			s.aim, s.aim_pane = "hover", ""
		case "close", "chip", "line":
			// close <pane> | chip <pane> | line <pane> | <text> [| tag]
			parts := strings.split(strings.trim_space(s.lines[s.at - 1][len(f[0]):]), "|", context.temp_allocator)
			s.aim, s.aim_pane = f[0], strings.trim_space(parts[0])
			s.aim_text = len(parts) > 1 ? strings.trim_space(parts[1]) : ""
			s.aim_tag = len(parts) > 2 && strings.trim_space(parts[2]) == "tag"
			inp.pressed = true
			s.release = true
		case: fmt.eprintf("script: unknown command %q\n", f[0])
		}
		inp.mouse = s.mouse
		return
	}
	s.quit = true
}
