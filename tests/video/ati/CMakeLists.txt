#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script.
#

# The Mach64 tests include the sources they test. The 2D engine draws through gfx3d, on its software backend.
add_executable(mach64_accel_tests
    vid_ati_mach64_accel_test.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_mach64_2d_blit.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_mach64_gfx3d.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_lane.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_cursor.c
    ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_test_host.c
)
target_include_directories(mach64_accel_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
    $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>
)
target_compile_definitions(mach64_accel_tests PRIVATE $<TARGET_PROPERTY:gfx3d,COMPILE_DEFINITIONS>)
target_link_libraries(mach64_accel_tests PRIVATE gfx3d Threads::Threads)
add_test(NAME Mach64.Accel COMMAND mach64_accel_tests)

# the 3D engine draws through the triangle pipeline, on its software backend alone (the test stubs threads)
add_executable(mach64_3d_tests
    vid_ati_mach64_3d_test.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_mach64_gfx3d.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_lane.c
    ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_test_host.c
)
target_include_directories(mach64_3d_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
    $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>
)
target_compile_definitions(mach64_3d_tests PRIVATE $<TARGET_PROPERTY:gfx3d,COMPILE_DEFINITIONS>)
target_link_libraries(mach64_3d_tests PRIVATE gfx3d Threads::Threads)
add_test(NAME Mach64.3D COMMAND mach64_3d_tests)
add_test(NAME Mach64.Palette COMMAND mach64_3d_tests --palette)
add_test(NAME Mach64.VQ COMMAND mach64_3d_tests --vq)
add_test(NAME Mach64.Mip COMMAND mach64_3d_tests --mip)
add_test(NAME Mach64.Dither COMMAND mach64_3d_tests --dither)
add_test(NAME Mach64.Composite COMMAND mach64_3d_tests --composite)
add_test(NAME Mach64.Bilinear COMMAND mach64_3d_tests --bilinear)
add_test(NAME Mach64.Modulate COMMAND mach64_3d_tests --modulate)

# the same vectors with every row the JIT compiles checked against the interpreter's
foreach(vectors IN ITEMS 3D Palette VQ Mip Dither Composite Bilinear Modulate)
    string(TOLOWER ${vectors} option)
    if(vectors STREQUAL "3D")
        add_test(NAME Mach64.Jit.3D COMMAND mach64_3d_tests)
    else()
        add_test(NAME Mach64.Jit.${vectors} COMMAND mach64_3d_tests --${option})
    endif()
    set_tests_properties(Mach64.Jit.${vectors} PROPERTIES ENVIRONMENT MACH64_JIT=verify)
endforeach()

add_executable(mach64_busmaster_tests vid_ati_mach64_busmaster_test.c ../../../src/video/ati/vid_ati_bm.c
                                      ../../../src/video/ati/vid_ati_i2c.c)
target_include_directories(mach64_busmaster_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.BusMaster COMMAND mach64_busmaster_tests)

# The blocks the Mach64 shares with the Rage 128
set(ATI_SHARED_SOURCES
    ../../../src/video/ati/vid_ati_idct.c
    ../../../src/video/ati/vid_ati_vram.c
)

# The bus master's move
add_executable(ati_bm_tests vid_ati_bm_test.c ../../../src/video/ati/vid_ati_bm.c ../../../src/video/ati/vid_ati_vram.c)
target_include_directories(ati_bm_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME ATI.BusMaster COMMAND ati_bm_tests)

# The 2 bpp cursor
add_executable(ati_cursor_tests
    vid_ati_cursor_test.c
    ../../../src/video/ati/vid_ati_cursor.c
    ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_test_host.c
    ${PROJECT_SOURCE_DIR}/src/thread.cpp
)
target_include_directories(ati_cursor_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
    $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>
)
target_compile_definitions(ati_cursor_tests PRIVATE $<TARGET_PROPERTY:gfx3d,COMPILE_DEFINITIONS>)
target_link_libraries(ati_cursor_tests PRIVATE gfx3d Threads::Threads)
if(UNIX)
    target_link_libraries(ati_cursor_tests PRIVATE m)
endif()
add_test(NAME ATI.Cursor COMMAND ati_cursor_tests)

# The PCI capabilities
add_executable(ati_pci_tests vid_ati_pci_test.c ../../../src/video/ati/vid_ati_pci.c)
target_include_directories(ati_pci_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
add_test(NAME ATI.PCI COMMAND ati_pci_tests)

# The I2C engine
add_executable(ati_i2c_tests vid_ati_i2c_test.c ../../../src/video/ati/vid_ati_i2c.c ${PROJECT_SOURCE_DIR}/src/device/i2c.c)
target_include_directories(ati_i2c_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
add_test(NAME ATI.I2C COMMAND ati_i2c_tests)

# The Rage Pro's I2C engine through its registers
add_executable(mach64_i2c_tests vid_ati_mach64_i2c_test.c ../../../src/video/ati/vid_ati_i2c.c ${PROJECT_SOURCE_DIR}/src/device/i2c.c)
target_include_directories(mach64_i2c_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.I2C COMMAND mach64_i2c_tests)

# The lane and the page marks
add_executable(ati_lane_tests
    vid_ati_lane_test.c
    ../../../src/video/ati/vid_ati_lane.c
    ../../../src/video/ati/vid_ati_vram.c
    ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_test_host.c
    ${PROJECT_SOURCE_DIR}/src/thread.cpp
)
target_include_directories(ati_lane_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
    $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>
)
target_compile_definitions(ati_lane_tests PRIVATE $<TARGET_PROPERTY:gfx3d,COMPILE_DEFINITIONS>)
target_link_libraries(ati_lane_tests PRIVATE gfx3d Threads::Threads)
if(UNIX)
    target_link_libraries(ati_lane_tests PRIVATE m)
endif()
add_test(NAME ATI.Lane COMMAND ati_lane_tests)

# The IDCT and authentication port
add_executable(ati_idct_tests vid_ati_idct_test.c ../../../src/video/ati/vid_ati_idct.c)
target_include_directories(ati_idct_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
add_test(NAME ATI.IDCT COMMAND ati_idct_tests)
if(UNIX)
    target_link_libraries(ati_idct_tests PRIVATE m)
endif()

add_executable(mach64_idct_tests vid_ati_mach64_idct_test.c ../../../src/video/ati/vid_ati_idct.c)
target_include_directories(mach64_idct_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.IDCT COMMAND mach64_idct_tests)
if(UNIX)
    target_link_libraries(mach64_idct_tests PRIVATE m)
endif()

foreach(target mach64_accel_tests mach64_3d_tests mach64_busmaster_tests)
    target_sources(${target} PRIVATE ../../../src/video/ati/vid_ati_mach64_idct.c ${ATI_SHARED_SOURCES})
    if(UNIX)
        target_link_libraries(${target} PRIVATE m)
    endif()
endforeach()

# The chips' definitions, for the cards the tests model.
set(MACH64_TEST_CHIPS
    ../../../src/video/ati/vid_ati_mach64gx.c
    ../../../src/video/ati/vid_ati_mach64ct.c
    ../../../src/video/ati/vid_ati_mach64vt.c
    ../../../src/video/ati/vid_ati_rage.c
    ../../../src/video/ati/vid_ati_ragepro.c
    ../../../src/video/ati/vid_ati_ragexl.c
    ../../../src/video/ati/vid_ati_ragelt.c
    vid_ati_mach64_test_chips.c
)

add_executable(mach64_display_tests vid_ati_mach64_display_test.c)
target_include_directories(mach64_display_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.Display COMMAND mach64_display_tests)

foreach(target mach64_accel_tests mach64_3d_tests mach64_busmaster_tests mach64_display_tests)
    target_sources(${target} PRIVATE ${MACH64_TEST_CHIPS})
endforeach()

# The card as a whole: every file of the Mach64, against stand-ins for the
# 86Box services it calls.
file(GLOB MACH64_CARD_SOURCES ../../../src/video/ati/vid_ati_*.c)
list(FILTER MACH64_CARD_SOURCES EXCLUDE REGEX "vid_ati_(rage128|radeon|i2c_master|mpeg)") # the Rage 128 and the Radeon are cards of their own, with their I2C master and MPEG engine
add_executable(mach64_card_tests
    vid_ati_mach64_card_test.c
    vid_ati_mach64_card_host.c
    ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_test_host.c
    ${MACH64_CARD_SOURCES}
)
target_include_directories(mach64_card_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
target_link_libraries(mach64_card_tests PRIVATE gfx3d Threads::Threads)
if(UNIX)
    target_link_libraries(mach64_card_tests PRIVATE m)
endif()
add_test(NAME Mach64.Card COMMAND mach64_card_tests)

# What reads and writes video memory while the triangle pipeline holds
# triangles: the card again, with the FIFO thread and the threads that draw.
add_executable(mach64_guard_tests
    vid_ati_mach64_guard_test.c
    vid_ati_mach64_card_host.c
    ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_test_host.c
    ${PROJECT_SOURCE_DIR}/src/thread.cpp
    ${MACH64_CARD_SOURCES}
)
target_compile_definitions(mach64_guard_tests PRIVATE CARD_HOST_THREADS)
target_include_directories(mach64_guard_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
target_link_libraries(mach64_guard_tests PRIVATE gfx3d Threads::Threads)
if(UNIX)
    target_link_libraries(mach64_guard_tests PRIVATE m)
endif()
add_test(NAME Mach64.Guard COMMAND mach64_guard_tests)
# on a host GPU where there is one, else in software again
add_test(NAME Mach64.Guard.Host COMMAND mach64_guard_tests)
set_tests_properties(Mach64.Guard.Host PROPERTIES ENVIRONMENT MACH64_GFX3D=auto)

# the ATI chips draw only through gfx3d, as far as their table allows
add_test(NAME ATI.Boundary COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -DMODE=chip -DCHIP_DIRS=src/video/ati
         -DTABLE=${CMAKE_CURRENT_SOURCE_DIR}/ati_boundary.txt -P ${PROJECT_SOURCE_DIR}/tests/video/gfx3d/gfx3d_boundary.cmake)

# The bus trace, and the register file on it
add_executable(ati_trace_tests vid_ati_trace_test.c ../../../src/video/ati/vid_ati_trace.c)
target_include_directories(ati_trace_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_SOURCE_DIR}/src/cpu
                           ${PROJECT_BINARY_DIR}/src/include)
add_test(NAME ATI.Trace COMMAND ati_trace_tests)

add_executable(ati_regs_tests vid_ati_regs_test.c ../../../src/video/ati/vid_ati_regs.c
               ../../../src/video/ati/vid_ati_trace.c)
target_include_directories(ati_regs_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_SOURCE_DIR}/src/cpu
                           ${PROJECT_BINARY_DIR}/src/include)
add_test(NAME ATI.Regs COMMAND ati_regs_tests)

# The VGA core's CRTC ports
add_executable(ati_vga_tests vid_ati_vga_test.c ../../../src/video/ati/vid_ati_vga.c)
target_include_directories(ati_vga_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_SOURCE_DIR}/src/cpu
                           ${PROJECT_BINARY_DIR}/src/include)
add_test(NAME ATI.VGA COMMAND ati_vga_tests)

# The Radeon 7000 PCI through its bus hooks, on the Rage 128 register harness's host stubs
add_executable(ati_radeon_tests
    vid_ati_radeon_test.c
    ${PROJECT_SOURCE_DIR}/tests/video/rage128/reg-harness/host_stubs.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_2d.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_3d.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_clock.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_combine.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_cp.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_display.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_ov0.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_engine.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_fifo.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_dma.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_gart.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_gfx3d.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_gpio.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_i2c.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_irq.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_mc.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_mpeg.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_surface.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_tcl.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_tcl_color.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_radeon_tcl_tex.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_2d.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_clock.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_crtc.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_cursor.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_pm4.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_frame.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_i2c.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_i2c_master.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_idct.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_lane.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_mpeg.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_ov0.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_subpic.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_stage.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_palette.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_pci.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_regs.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_timeline.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_trace.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_vga.c
    ${PROJECT_SOURCE_DIR}/src/video/ati/vid_ati_vram.c
    ${PROJECT_SOURCE_DIR}/src/device/i2c.c
    ${PROJECT_SOURCE_DIR}/src/device/i2c_gpio.c
    ${PROJECT_SOURCE_DIR}/src/mem/i2c_eeprom.c
    ${PROJECT_SOURCE_DIR}/src/video/vid_ddc.c
    ${PROJECT_SOURCE_DIR}/src/thread.cpp
)
target_include_directories(ati_radeon_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/video/rage128/reg-harness/include
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>
)
target_compile_definitions(ati_radeon_tests PRIVATE REG_HARNESS)
target_link_libraries(ati_radeon_tests PRIVATE gfx3d Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX)
    target_link_libraries(ati_radeon_tests PRIVATE m)
endif()
add_test(NAME ATI.Radeon COMMAND ati_radeon_tests)
add_test(NAME ATI.Radeon.JitVerify COMMAND ati_radeon_tests)
# The board draws on auto by default; the suite pins software, as NV's do,
# and runs again on auto: a host GPU where there is one
add_test(NAME ATI.Radeon.Gpu COMMAND ati_radeon_tests)
set_tests_properties(ATI.Radeon PROPERTIES ENVIRONMENT RADEON_GFX3D=software)
set_tests_properties(ATI.Radeon.Gpu PROPERTIES ENVIRONMENT RADEON_GFX3D=auto)
set_tests_properties(ATI.Radeon.JitVerify PROPERTIES ENVIRONMENT "RADEON_JIT=verify;RADEON_GFX3D=software")
