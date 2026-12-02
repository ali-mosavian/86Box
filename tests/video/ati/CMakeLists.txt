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

# The Mach64 tests include the sources they test.
add_executable(mach64_accel_tests vid_ati_mach64_accel_test.c)
target_include_directories(mach64_accel_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.Accel COMMAND mach64_accel_tests)

add_executable(mach64_3d_tests vid_ati_mach64_3d_test.c)
target_include_directories(mach64_3d_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.3D COMMAND mach64_3d_tests)
add_test(NAME Mach64.Palette COMMAND mach64_3d_tests --palette)
add_test(NAME Mach64.VQ COMMAND mach64_3d_tests --vq)
add_test(NAME Mach64.Mip COMMAND mach64_3d_tests --mip)
add_test(NAME Mach64.Dither COMMAND mach64_3d_tests --dither)
add_test(NAME Mach64.Composite COMMAND mach64_3d_tests --composite)
add_test(NAME Mach64.Bilinear COMMAND mach64_3d_tests --bilinear)
add_test(NAME Mach64.Modulate COMMAND mach64_3d_tests --modulate)

add_executable(mach64_busmaster_tests vid_ati_mach64_busmaster_test.c)
target_include_directories(mach64_busmaster_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
add_test(NAME Mach64.BusMaster COMMAND mach64_busmaster_tests)

add_executable(mach64_idct_tests vid_ati_mach64_idct_test.c)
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
    target_sources(${target} PRIVATE ../../../src/video/ati/vid_ati_mach64_idct.c)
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
add_executable(mach64_card_tests vid_ati_mach64_card_test.c vid_ati_mach64_card_host.c ${MACH64_CARD_SOURCES})
target_include_directories(mach64_card_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/cpu
    ${PROJECT_BINARY_DIR}/src/include
)
if(UNIX)
    target_link_libraries(mach64_card_tests PRIVATE m)
endif()
add_test(NAME Mach64.Card COMMAND mach64_card_tests)
