#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the triangle pipeline: its front end,
#          formats, memory and scanout here, the software backend and its
#          span compiler in software/ and software/jit/, the host GPU
#          backends in gpu/, and the shaders they run in shaders/.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

add_library(gfx3d OBJECT
    gfx3d_clip.c
    gfx3d_compose.c
    gfx3d_format.c
    gfx3d_guard.c
    gfx3d_memory.c
    gfx3d_renderer.c
    gfx3d_scanout.c
    gfx3d_state.c
    software/gfx3d_batch.c
    software/gfx3d_blit.c
    software/gfx3d_blit_rop.c
    software/gfx3d_blit_scaled.c
    software/gfx3d_blit_stretch.c
    software/gfx3d_combine.c
    software/gfx3d_raster.c
    software/gfx3d_register_combiner.c
    software/gfx3d_software.c
    software/gfx3d_texture.c
    software/jit/gfx3d_jit.c
    gpu/gfx3d_atlas.c
    gpu/gfx3d_texcache.c
)
target_include_directories(gfx3d PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} gpu shaders)

# Every float operation rounds, no multiply fused into an add, so a draw is the same on arm64 (fused in hardware)
# and x86-64, and a compiled span matches the interpreter. MSVC does not contract by default and does not accept
# the flag.
if(NOT MSVC)
    target_compile_options(gfx3d PRIVATE -ffp-contract=off)
endif()

# The blitter's paths lean on GCC inlining their helpers into each pixel step. Past its unit growth budget, 40% of the
# file, GCC leaves whichever helpers it reaches last out of line, so code added anywhere in gfx3d_blit.c moved calls
# into some pixel loop. The file inlines all it would at about half again its size; Clang and MSVC keep no such budget.
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(software/gfx3d_blit.c PROPERTIES COMPILE_OPTIONS "--param=inline-unit-growth=100")
endif()

# the span compiler for the host, where there is one; elsewhere every row runs on the interpreter
if(ARCH STREQUAL "x86_64")
    target_sources(gfx3d PRIVATE software/jit/gfx3d_jit_rules.c software/jit/gfx3d_jit_x86_64.c
        software/jit/gfx3d_jit_x86_64_color.c software/jit/gfx3d_jit_x86_64_combine.c software/jit/gfx3d_jit_x86_64_soa.c
        software/jit/gfx3d_jit_x86_64_texture.c)
    target_compile_definitions(gfx3d PRIVATE GFX3D_JIT_X86_64)
elseif(ARCH STREQUAL "arm64")
    target_sources(gfx3d PRIVATE software/jit/gfx3d_jit_rules.c software/jit/gfx3d_jit_arm64.c
        software/jit/gfx3d_jit_arm64_color.c software/jit/gfx3d_jit_arm64_combine.c software/jit/gfx3d_jit_arm64_soa.c
        software/jit/gfx3d_jit_arm64_texture.c)
    target_compile_definitions(gfx3d PRIVATE GFX3D_JIT_ARM64)
endif()
# the backends built in, for what tests them
set_property(TARGET gfx3d PROPERTY GFX3D_BACKENDS software)

# The host GPU backends draw through SDL3: Vulkan and Metal on SDL_gpu, OpenGL in a context SDL makes.
find_package(SDL3 CONFIG QUIET)
if(TARGET SDL3::SDL3)
    target_sources(gfx3d PRIVATE
        gpu/gfx3d_gl.c
        gpu/gfx3d_gpu.c
        gpu/gfx3d_queue.c
        gpu/gfx3d_sdl.c
        gpu/gfx3d_sdl_gpu.c
    )
    target_compile_definitions(gfx3d PRIVATE USE_GFX3D_GPU)
    target_link_libraries(gfx3d PRIVATE SDL3::SDL3)
    if(APPLE)
        set_property(TARGET gfx3d APPEND PROPERTY GFX3D_BACKENDS metal opengl)
    else()
        set_property(TARGET gfx3d APPEND PROPERTY GFX3D_BACKENDS vulkan opengl)
    endif()
    message(STATUS "gfx3d: host GPU backends on SDL3 ${SDL3_VERSION}")
else()
    message(STATUS "gfx3d: SDL3 not found, software backend only")
endif()
