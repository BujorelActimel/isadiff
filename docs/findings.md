# Findings

Observations about LLVM made while building isadiff (Homebrew LLVM 23.1.7).

## Debug info renumbers machine-outlined functions

In Embench picojpeg (`libpicojpeg.c`, `-Oz`), the code of `OUTLINED_FUNCTION_3` and `OUTLINED_FUNCTION_4` swaps between a build with `-g` and one without, on both Cortex-M33 and RV32. The stamped debug info of the isadiff plugin has the same effect on Cortex-M33. The code itself is identical: the same set of outlined functions exists in both builds, and call sites (relocations) point to the corresponding one. Only the numbering differs, so the machine outliner's order of creating outlined functions depends on debug locations.

isadiff's identity check (`isadiff check --identity`) therefore compares outlined functions as a set, by content, and reports a renumbering as a note, not as a code change. Anything comparing builds by function name should do the same.
