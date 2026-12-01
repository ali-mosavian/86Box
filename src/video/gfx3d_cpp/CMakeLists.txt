#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the C++ triangle pipeline the NVIDIA
#          renderers still draw through: a CPU rasterizer, and an OpenGL
#          one where the host has a context backend (gfx3d_gl_*.cpp).
#

add_library(gfx3d_register_combiner STATIC gfx3d_register_combiner.cpp)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(gfx3d_register_combiner PRIVATE -ffp-contract=off)
endif()

add_library(gfx3d_cpp OBJECT
    gfx3d_raster.cpp
    gfx3d_renderer.cpp
    gfx3d_texture.cpp
    gfx3d_opengl.cpp
)

target_link_libraries(gfx3d_cpp PUBLIC gfx3d_register_combiner)

if(APPLE)
    find_library(GFX3D_OPENGL_FRAMEWORK OpenGL REQUIRED)
    target_sources(gfx3d_cpp PRIVATE gfx3d_gl_cgl.cpp)
    target_compile_definitions(gfx3d_cpp PRIVATE USE_GFX3D_OPENGL)
    target_link_libraries(86Box ${GFX3D_OPENGL_FRAMEWORK})
elseif(HEADLESS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenGL QUIET COMPONENTS EGL OpenGL)
    if(TARGET OpenGL::EGL AND TARGET OpenGL::OpenGL)
        target_sources(gfx3d_cpp PRIVATE gfx3d_gl_egl.cpp)
        target_compile_definitions(gfx3d_cpp PRIVATE USE_GFX3D_OPENGL)
        target_link_libraries(gfx3d_cpp PRIVATE OpenGL::EGL)
        target_link_libraries(86Box OpenGL::EGL)
    endif()
endif()

target_link_libraries(86Box gfx3d_cpp)
