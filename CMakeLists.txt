cmake_minimum_required(VERSION 3.20)
project(isadiff VERSION 0.0.1 LANGUAGES C CXX) # C: LLVM's CMake config runs C checks (FindLibEdit)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# LLVM 23. Override with -DLLVM_DIR=$(llvm-config --cmakedir).
# (LLVM's package only matches an exact major.minor, so check the major here.)
find_package(LLVM REQUIRED CONFIG HINTS /opt/homebrew/opt/llvm)
if(NOT LLVM_VERSION_MAJOR EQUAL 23)
  message(FATAL_ERROR "LLVM 23 required, found ${LLVM_PACKAGE_VERSION} in ${LLVM_DIR}")
endif()
message(STATUS "LLVM ${LLVM_PACKAGE_VERSION} in ${LLVM_DIR}")

# Compile settings shared by everything that includes LLVM headers. They must
# match how LLVM was built (RTTI, exceptions), or plugins fail to load.
add_library(llvm_headers INTERFACE)
target_include_directories(llvm_headers SYSTEM INTERFACE ${LLVM_INCLUDE_DIRS})
separate_arguments(llvm_defs UNIX_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(llvm_headers INTERFACE ${llvm_defs}
  $<$<NOT:$<BOOL:${LLVM_ENABLE_RTTI}>>:-fno-rtti>
  $<$<NOT:$<BOOL:${LLVM_ENABLE_EH}>>:-fno-exceptions>)

# Pass plugin, loaded by clang/opt. It must not link LLVM: its LLVM symbols
# resolve against the host process, or it would carry a second copy of LLVM.
add_library(isadiff-pass MODULE pass/plugin.cpp)
target_link_libraries(isadiff-pass PRIVATE llvm_headers)
set_target_properties(isadiff-pass PROPERTIES
  OUTPUT_NAME isadiff SUFFIX ${CMAKE_SHARED_LIBRARY_SUFFIX})
if(APPLE)
  target_link_options(isadiff-pass PRIVATE -undefined dynamic_lookup)
endif()

# Analysis tool, linked against the shared libLLVM. The core is a static
# library so tests can link it too.
add_library(isadiff_core STATIC tool/result.cpp tool/render.cpp tool/inspect.cpp tool/driver.cpp tool/object.cpp tool/lines.cpp tool/disasm.cpp tool/machine.cpp tool/sidetable.cpp tool/check.cpp tool/attribute.cpp tool/collect.cpp tool/report.cpp tool/corpus.cpp tool/mir.cpp tool/match.cpp tool/gap.cpp)
target_include_directories(isadiff_core PUBLIC tool)
get_filename_component(ISADIFF_LLVM_PREFIX "${LLVM_TOOLS_BINARY_DIR}/.." ABSOLUTE)
target_compile_definitions(isadiff_core PUBLIC ISADIFF_VERSION="${PROJECT_VERSION}" ISADIFF_LLVM_PREFIX="${ISADIFF_LLVM_PREFIX}")
target_link_libraries(isadiff_core PUBLIC llvm_headers LLVM)

add_executable(isadiff tool/main.cpp)
target_link_libraries(isadiff PRIVATE isadiff_core)


# Smoke tests: `ctest --test-dir build`.
enable_testing()
add_test(NAME tool-version COMMAND isadiff --version)
set_tests_properties(tool-version PROPERTIES PASS_REGULAR_EXPRESSION "^isadiff ${PROJECT_VERSION} ")
add_test(NAME pass-loads-in-clang COMMAND sh -c
  "echo 'int f(int x) { return x + 1; }' | ${LLVM_TOOLS_BINARY_DIR}/clang --target=riscv32-unknown-elf -Oz -g -x c - -S -emit-llvm -o - -fpass-plugin=$<TARGET_FILE:isadiff-pass>")
add_test(NAME pass-loads-in-opt COMMAND sh -c
  "echo 'define i32 @f(i32 %x) { ret i32 %x }' | ${LLVM_TOOLS_BINARY_DIR}/opt -load-pass-plugin=$<TARGET_FILE:isadiff-pass> -passes=isadiff-stamp -S")
set_tests_properties(pass-loads-in-clang pass-loads-in-opt PROPERTIES PASS_REGULAR_EXPRESSION "filename: \"isadiff-ids\"")
add_test(NAME pass-stamp COMMAND bash ${CMAKE_SOURCE_DIR}/tests/pass/stamp.sh
  $<TARGET_FILE:isadiff-pass> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/pass)

add_test(NAME driver-build COMMAND bash ${CMAKE_SOURCE_DIR}/tests/driver/build.sh
  $<TARGET_FILE:isadiff> ${CMAKE_BINARY_DIR}/tests/driver)

add_executable(test_object tests/object/test_object.cpp)
target_link_libraries(test_object PRIVATE isadiff_core)
add_test(NAME object COMMAND bash ${CMAKE_SOURCE_DIR}/tests/object/run.sh
  $<TARGET_FILE:test_object> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/object)

add_executable(test_lines tests/lines/test_lines.cpp)
target_link_libraries(test_lines PRIVATE isadiff_core)
add_test(NAME lines COMMAND bash ${CMAKE_SOURCE_DIR}/tests/lines/run.sh
  $<TARGET_FILE:test_lines> $<TARGET_FILE:isadiff-pass> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/lines)

add_executable(test_disasm tests/disasm/test_disasm.cpp)
target_link_libraries(test_disasm PRIVATE isadiff_core)
add_test(NAME disasm COMMAND bash ${CMAKE_SOURCE_DIR}/tests/disasm/run.sh
  $<TARGET_FILE:test_disasm> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/disasm)

# Optional: Embench IoT sources (outside this repository) for tests on real
# code, and the include flags they need (board support, libc headers).
set(ISADIFF_EMBENCH_DIR "" CACHE PATH "Embench IoT checkout, for optional tests")
set(ISADIFF_EMBENCH_FLAGS "" CACHE STRING "Extra flags to compile Embench (e.g. -I<board dir> -isystem <libc headers>)")

add_executable(test_machine tests/machine/test_machine.cpp)
target_link_libraries(test_machine PRIVATE isadiff_core)
add_test(NAME machine COMMAND bash ${CMAKE_SOURCE_DIR}/tests/machine/run.sh
  $<TARGET_FILE:test_machine> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/machine
  "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_executable(test_compare tests/identity/test_compare.cpp)
target_link_libraries(test_compare PRIVATE isadiff_core)
add_test(NAME identity COMMAND bash ${CMAKE_SOURCE_DIR}/tests/identity/run.sh
  $<TARGET_FILE:isadiff> $<TARGET_FILE:test_compare> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/identity
  "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_executable(test_attribute tests/attribute/test_attribute.cpp)
target_link_libraries(test_attribute PRIVATE isadiff_core)
add_test(NAME attribute COMMAND bash ${CMAKE_SOURCE_DIR}/tests/attribute/run.sh
  $<TARGET_FILE:isadiff> $<TARGET_FILE:test_attribute> ${CMAKE_BINARY_DIR}/tests/attribute
  "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_executable(test_accounting tests/accounting/test_accounting.cpp)
target_link_libraries(test_accounting PRIVATE isadiff_core)
add_test(NAME accounting COMMAND bash ${CMAKE_SOURCE_DIR}/tests/accounting/run.sh
  $<TARGET_FILE:isadiff> $<TARGET_FILE:test_accounting> ${CMAKE_BINARY_DIR}/tests/accounting
  "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_test(NAME corpus COMMAND bash ${CMAKE_SOURCE_DIR}/tests/corpus/run.sh
  $<TARGET_FILE:isadiff> ${CMAKE_BINARY_DIR}/tests/corpus)

find_program(ODIN odin)
add_test(NAME report COMMAND bash ${CMAKE_SOURCE_DIR}/tests/report/run.sh
  $<TARGET_FILE:isadiff> ${CMAKE_BINARY_DIR}/tests/report "${ODIN}")

add_executable(test_mir tests/mir/test_mir.cpp)
target_link_libraries(test_mir PRIVATE isadiff_core)
add_test(NAME mir COMMAND bash ${CMAKE_SOURCE_DIR}/tests/mir/run.sh
  $<TARGET_FILE:isadiff> $<TARGET_FILE:test_compare> $<TARGET_FILE:test_mir> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/mir
  "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_test(NAME same-ir COMMAND bash ${CMAKE_SOURCE_DIR}/tests/same_ir/run.sh
  $<TARGET_FILE:isadiff> $<TARGET_FILE:test_compare> ${CMAKE_BINARY_DIR}/tests/same_ir
  "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_test(NAME bitcode COMMAND bash ${CMAKE_SOURCE_DIR}/tests/bitcode/run.sh
  $<TARGET_FILE:isadiff> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/bitcode)

add_test(NAME rust COMMAND bash ${CMAKE_SOURCE_DIR}/tests/rust/run.sh
  $<TARGET_FILE:isadiff> ${LLVM_TOOLS_BINARY_DIR} ${CMAKE_BINARY_DIR}/tests/rust)
set_tests_properties(rust PROPERTIES SKIP_RETURN_CODE 77) # no rustc or no embedded targets

add_test(NAME link COMMAND bash ${CMAKE_SOURCE_DIR}/tests/link/run.sh
  $<TARGET_FILE:isadiff> ${CMAKE_BINARY_DIR}/tests/link "${ISADIFF_EMBENCH_DIR}" "${ISADIFF_EMBENCH_FLAGS}")

add_test(NAME cpp COMMAND bash ${CMAKE_SOURCE_DIR}/tests/cpp/run.sh $<TARGET_FILE:isadiff> ${CMAKE_BINARY_DIR}/tests/cpp)

add_executable(test_format tests/format/test_format.cpp)
target_link_libraries(test_format PRIVATE isadiff_core)
add_test(NAME format COMMAND test_format ${CMAKE_SOURCE_DIR}/tests/format)

# Odin GUI: `cmake --build build --target gui` (not part of the default build).
find_program(ODIN odin)
if(ODIN)
  add_custom_target(gui
    COMMAND ${ODIN} build ${CMAKE_SOURCE_DIR}/gui -out:${CMAKE_BINARY_DIR}/bin/isadiff-gui
    USES_TERMINAL)
  # The Odin reader must load what the C++ writer produces (golden file).
  add_test(NAME gui-format COMMAND ${ODIN} test gui/format -out:${CMAKE_BINARY_DIR}/bin/test-gui-format
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # Interactions, driven by --script (needs a display).
  add_test(NAME gui-script COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gui/run.sh $<TARGET_FILE:isadiff> ${ODIN} ${CMAKE_BINARY_DIR}/tests/gui)
  set_tests_properties(gui-script PROPERTIES SKIP_RETURN_CODE 77)
endif()

# The evaluation table: docs/evaluation.md and .csv (needs Embench).
add_custom_target(eval
  COMMAND bash ${CMAKE_SOURCE_DIR}/tests/embench/eval.sh $<TARGET_FILE:isadiff> "${ISADIFF_EMBENCH_DIR}"
    "${ISADIFF_EMBENCH_FLAGS}" ${CMAKE_BINARY_DIR}/eval ${CMAKE_SOURCE_DIR}/docs
  DEPENDS isadiff isadiff-pass USES_TERMINAL)
