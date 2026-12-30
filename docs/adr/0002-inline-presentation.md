# ADR 0002: Inlined code and instantiations in the source pane

Status: **accepted** (2026-12-30, #29).

## Problem

One source line can stand for code in many places: a `static inline` helper inlined into several callers (and several times into one), a macro expanded many times (`ROUND (...)` in nettle-sha256), C++ templates or Rust generics instantiated per type. The source pane shows each line once, so it must not suggest that the code it colours is the only code from that line.

What the data has: every IR instruction's location carries its whole inlined-at chain (`Loc.inlined_at`), so for an instruction from `square()` inlined into `inline_call()` at line 5 the chain is `inline.c:2:12, inlined at inline.c:5:10`. Matching across targets (#22) already keys on the whole chain, so the two inlined copies of `square()` in `inline_call` (columns 10 and 22) are different groups, as they should be.

## Options

1. **Callee lines once, with a count.** The helper's lines show the colour of the copy that belongs to the current focus, and a badge `inlined ×N`. Hover lists the inline sites (`inline_call:5:10`, `inline_call:5:22`, ...); clicking the badge cycles through them and scrolls the IR and machine panes there.
2. **Virtual expansion.** Below each call site, the source pane inserts the inlined function's lines again, indented, like a debugger's inline view; every copy has its own colours.
3. **Call sites only.** Inlined code is coloured at the call site line, never at the callee's lines.

```
Option 1                                      Option 2
 1 static inline int square(int x) {  ×2       5   return square(a) + square(b);
 2   return x * x;              [inlined ×2]       ┆ 2   return x * x;      (square, at 5:10)
 3 }                                               ┆ 2   return x * x;      (square, at 5:22)
 5   return square(a) + square(b);
```

## Decision

**Option 1, plus colouring call sites (from option 3).** It keeps the source pane equal to the file (line numbers stay true, scrolling stays simple) and makes repetition visible without hiding it; the call-site line also gets the colour of its inlined code, so both ends of an inlined call are visible. Option 2 is the most explicit, but it changes the number of lines per file, which breaks synchronized scrolling's simple line model, and with macros like `ROUND` (64 expansions) it multiplies the pane.

**Instantiations** (templates, generics, Rust monomorphizations) are separate functions with separate linkage names: the function picker lists them by demangled name (the side table has it), so each is its own entry; their shared source lines get the same `instantiated ×N` badge and cycling as inline sites.

**Grouping is unchanged:** level-2 matching keeps keying on the whole inlined-at chain, so each inline site is matched separately across targets.

## Follow-up

Implementation: #38 (badge and site cycling), #39 (call-site colouring), #40 (demangled names).
