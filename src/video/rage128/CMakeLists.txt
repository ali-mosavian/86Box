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

# ATI Rage 128
add_library(rage128 OBJECT
    vid_ati_rage128.c
    vid_ati_rage128_vga.c
    vid_ati_rage128_display.c
    vid_ati_rage128_ov0.c
    vid_ati_rage128_2d.c
    vid_ati_rage128_pm4.c
    vid_ati_rage128_3d.c
    vid_ati_rage128_mpeg.c
    vid_ati_rage128_i2c.c
    vid_ati_rage128_bm.c
    vid_ati_rage128_vip.c
    vid_ati_rage128_cap.c
    vid_ati_rage128_raster.c
    vid_ati_rage128_mem.c
    vid_ati_rage128_jit.c
    vid_ati_rage128_synctel.c
    vid_ati_rage128_census.c
    vid_ati_rage128_gfx3d.c
    vid_ati_rage128_gpu.c
    vid_ati_rage128_maxx.c
)

option(ENABLE_RAGE128_LOG "Turn ATI Rage 128 logging on by default (RAGE128_LOG overrides it at run time)" OFF)
if(ENABLE_RAGE128_LOG)
    target_compile_definitions(rage128 PRIVATE ENABLE_RAGE128_LOG=1)
endif()

# Forbid FMA contraction so per-pixel coverage and texel/mip selection in the
# software rasterizer are bit-identical across arm64 (HW FMA, one rounding)
# and x86-64 SSE2 (mul+add, two roundings). MSVC does not contract by default
# and does not accept the flag.
if(NOT MSVC)
    target_compile_options(rage128 PRIVATE -ffp-contract=off)
endif()

# The optional GPU raster backend (vid_ati_rage128_gpu.c) needs Vulkan
# HEADERS only -- the library is dlopen'd at runtime (after the
# MoltenVK/loader environment is staged), so the binary carries no Vulkan
# link and runs unchanged on hosts without it. Without headers the
# backend compiles to stubs and the CPU renderer is untouched.
find_package(Vulkan QUIET)
# Gate on the header, not on Vulkan_FOUND: find_package() also demands the
# import library, which this backend never links. A static MinGW build narrows
# CMAKE_FIND_LIBRARY_SUFFIXES to ".a" (src/CMakeLists.txt), which cannot match
# MSYS2's libvulkan-1.dll.a -- so Vulkan_FOUND is false on every static Windows
# build and the backend would stub out despite perfectly usable headers.
# Vulkan_INCLUDE_DIR is still populated in that case, and is used as the hint.
find_path(R128_VULKAN_INCLUDE_DIR vulkan/vulkan.h HINTS ${Vulkan_INCLUDE_DIR})
if(R128_VULKAN_INCLUDE_DIR)
    target_compile_definitions(rage128 PRIVATE R128_GPU_HAVE_VULKAN)
    target_include_directories(rage128 PRIVATE ${R128_VULKAN_INCLUDE_DIR})
    message(STATUS "Rage 128 GPU raster backend: Vulkan headers found (${R128_VULKAN_INCLUDE_DIR}), enabled (runtime dlopen)")
else()
    message(STATUS "Rage 128 GPU raster backend: Vulkan headers not found, stubbed out")
endif()

target_link_libraries(86Box rage128)
