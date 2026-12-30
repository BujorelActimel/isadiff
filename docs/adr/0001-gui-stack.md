# ADR 0001: GUI stack

Status: **accepted** (2026-12-30): raylib + hand-rolled panes + `vendor:microui`.

## Requirements

4–6 vertical panes of monospace text with 10k–100k lines each at 60 fps; a background colour per line (its match group) and optional connectors between panes; scrolling synchronized by group, not by line; hover tooltips, click selection, resizable panes, a searchable function list; sharp text on high-DPI screens; one binary from `odin build`, nothing to install beyond Odin's `vendor:` packages.

## Measured: raylib, hand-rolled panes

Prototype on the `spike/gui-stack` branch (`spike/raylib/main.odin`, about 200 lines). It loads a real result (Embench picojpeg, Cortex-M33 and RV32), repeats it to reach the target size, and draws five panes (source, IR and machine per target) with group colours, group-synchronized scrolling, a hover tooltip and draggable pane borders, using SF Mono at 15 pt (2× on Retina). With `--bench` it scrolls itself for 600 frames without vsync (Apple Silicon Mac):

| lines per pane | frame time avg | p99 | max (first frame: font load) |
|---|---|---|---|
| 57 000 | 3.7 ms | 13.4 ms | 151 ms |
| 114 000 | 3.5 ms | 15.1 ms | 63 ms |

Frame time does not depend on the number of lines (only visible lines are drawn), and stays inside 16.7 ms (60 fps) at p99. Text is sharp. One open point: `TakeScreenshot` with `WINDOW_HIGHDPI` captured the drawing in a quarter of the 2× framebuffer; it needs a look at the live window to tell whether only the screenshot or also the rendering scale is off (raylib's high-DPI handling on macOS has known quirks; the fix is to draw in framebuffer pixels or set the render scale).

## Candidates

| | raylib, hand-rolled | raylib + microui | Clay + raylib renderer | SDL3 + fontstash/custom atlas |
|---|---|---|---|---|
| in `vendor:` | yes | yes (`vendor:microui`) | **no**: would add a third-party library (ask first) | yes (`vendor:sdl3`, `vendor:fontstash`) |
| panes, colour bands, connectors | own code (done in the spike) | own code | layout by Clay, drawing own | own code, own text atlas |
| widgets (list, search box, splitters) | own code | microui provides them | Clay provides layout, input own | own code |
| text quality | good (TTF atlas) | same as raylib | same as raylib | best control, most work |
| effort | medium | **lowest overall** | medium, plus vendoring | highest |
| risk | high-DPI quirk | microui's own look; its renderer must be written for raylib (≈100 lines) | dependency outside Odin | more platform code |

Not prototyped: microui and SDL3 build on the same drawing that the raylib spike measured (rectangles and text from an atlas), so their frame time would be the same; Clay is not in `vendor:`, so trying it means adding a dependency, which needs your OK.

## Recommendation

**raylib for windowing and drawing, with the panes hand-rolled (as in the spike), plus `vendor:microui` for the small widgets** (function picker, search box, inspector, summary table). The heavy part, the panes, is custom in every option anyway; microui saves writing a list, text input and layout for the side panels; both are in `vendor:`, so the GUI stays one `odin build`.

## Decision

Accepted by the maintainer (#24): raylib for the window and drawing, the panes hand-rolled as in the spike, `vendor:microui` for the side widgets. #25–#28 build on it.
