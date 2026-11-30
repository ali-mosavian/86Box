# The ATI Rage 128 tests compile the device sources themselves, with host
# stubs for the 86Box services the device calls, so none of them links
# against the emulator. Every target here builds with -ffp-contract=off:
# the interpreter and the JIT round each float operation on its own, and a
# reference that fuses a multiply with an add disagrees with both. The JIT
# harness runs the emitted code through GNU inline assembly, so the set
# needs a GCC or Clang front end.
if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    message(STATUS "Rage 128 tests: need GCC or Clang, skipped")
    return()
endif()

find_package(Threads REQUIRED)

# Command-line tools: plain executables, not the app bundles the emulator
# builds on macOS, and console programs on Windows, where the emulator's
# top-level CMakeLists.txt turns CMAKE_WIN32_EXECUTABLE on for its own GUI
# executable. A GUI-subsystem tool has no console, so every child it
# starts (the replay harness runs one zstd decoder per capture reader)
# opens a console window of its own, and its output goes nowhere when run
# by hand.
set(CMAKE_MACOSX_BUNDLE OFF)
set(CMAKE_WIN32_EXECUTABLE OFF)

set(R128_SRC ${PROJECT_SOURCE_DIR}/src)
set(R128_DEVICE_SOURCES
    ${R128_SRC}/video/rage128/vid_ati_rage128_vga.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_display.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_ov0.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_2d.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_pm4.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_3d.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_mpeg.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_i2c.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_bm.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_vip.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_cap.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_raster.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_mem.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_jit.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_synctel.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_census.c
    ${R128_SRC}/video/rage128/vid_ati_rage128_gfx3d.c
    ${R128_SRC}/device/i2c.c
    ${R128_SRC}/device/i2c_gpio.c
    ${R128_SRC}/mem/i2c_eeprom.c
    ${R128_SRC}/video/vid_ddc.c
    ${R128_SRC}/unix/unix_thread.c
)

# Settings the register and replay harnesses share: host stubs in place of
# 86Box, the harness's own version header ahead of the generated one, the
# device log compiled in, and the triangle pipeline linked as the emulator
# links it.
function(r128_device_harness target)
    target_include_directories(${target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/reg-harness/include
        ${R128_SRC}/include
        ${R128_SRC}/video
        ${R128_SRC}/cpu
        ${R128_SRC}
    )
    target_compile_definitions(${target} PRIVATE REG_HARNESS ENABLE_RAGE128_LOG=1)
    target_compile_options(${target} PRIVATE -g -ffp-contract=off -fno-common -Wno-unused-function)
    target_link_libraries(${target} PRIVATE gfx3d Threads::Threads ${CMAKE_DL_LIBS})
    if(NOT WIN32 AND NOT APPLE)
        target_link_libraries(${target} PRIVATE m)
    endif()
endfunction()

# Register harness: one process per lane. Its timing rows measure wall
# clock, so the three lanes run alone (RUN_SERIAL), each in its own
# directory for the probe files it writes. The GPU lane, the triangle
# pipeline on a host GPU, exits 77, reported as skipped, on a host where
# no GPU backend starts.
add_executable(rage128_reg_harness
    reg-harness/reg_harness.c
    reg-harness/host_stubs.c
    ${R128_DEVICE_SOURCES}
)
set_target_properties(rage128_reg_harness PROPERTIES OUTPUT_NAME reg_harness)
r128_device_harness(rage128_reg_harness)
target_compile_options(rage128_reg_harness PRIVATE -O1)

foreach(lane IN ITEMS Stock JitVerify Gpu)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/reg-${lane})
    add_test(NAME Rage128.Registers.${lane} COMMAND rage128_reg_harness
             WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/reg-${lane})
    set_tests_properties(Rage128.Registers.${lane} PROPERTIES RUN_SERIAL TRUE)
endforeach()
set_tests_properties(Rage128.Registers.JitVerify PROPERTIES ENVIRONMENT R128_JIT=verify)
set_tests_properties(Rage128.Registers.Gpu PROPERTIES ENVIRONMENT R128_GPU=1
                     SKIP_RETURN_CODE 77)

# Replay harness: a tool for captures a developer records, not a test.
add_executable(rage128_replay
    replay-harness/replay.c
    reg-harness/host_stubs.c
    ${R128_DEVICE_SOURCES}
)
set_target_properties(rage128_replay PROPERTIES OUTPUT_NAME replay)
r128_device_harness(rage128_replay)
target_compile_options(rage128_replay PRIVATE -O2)

# The synthetic captures in replay-harness/synth are the way to try the
# replay harness without a capture of one's own; this test keeps them
# replaying to the expected image. The generators need Python 3.
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME Rage128.ReplaySynth
             COMMAND ${Python3_EXECUTABLE}
                     ${CMAKE_CURRENT_SOURCE_DIR}/replay-harness/synth/selftest.py
                     $<TARGET_FILE:rage128_replay> ${CMAKE_CURRENT_BINARY_DIR}/replay-synth)
else()
    message(STATUS "Rage 128 tests: Python 3 not found, Rage128.ReplaySynth skipped")
endif()

# JIT host harness: the span emitters' output against the C reference.
# The full fuzz gate runs about 20 minutes on one core of an arm64 Mac and
# about 35 on an x86-64 workstation.
add_executable(rage128_jit_host_test jit-harness/jit_host_test.c)
set_target_properties(rage128_jit_host_test PROPERTIES OUTPUT_NAME jit_host_test)
target_include_directories(rage128_jit_host_test PRIVATE ${R128_SRC}/include)
target_compile_definitions(rage128_jit_host_test PRIVATE ENABLE_RAGE128_LOG=1)
target_compile_options(rage128_jit_host_test PRIVATE -O2 -ffp-contract=off)
target_link_libraries(rage128_jit_host_test PRIVATE Threads::Threads)
if(NOT WIN32 AND NOT APPLE)
    target_link_libraries(rage128_jit_host_test PRIVATE m)
endif()
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/jit)
# jit_host_test runs its 3.3 million rows in one process against the
# interpreter reference, so the row is long on every host: about 1255 s
# on an arm64 Mac and up to 2160 s on a 14-core Windows workstation with
# other tests running beside it. The timeout leaves a slower or busier
# machine room to finish rather than report a kill with no result.
add_test(NAME Rage128.JitHost COMMAND rage128_jit_host_test
         WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/jit)
set_tests_properties(Rage128.JitHost PROPERTIES TIMEOUT 7200)
