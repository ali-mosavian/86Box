#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the tests of the triangle pipeline: each
#          links the pipeline as the emulator does.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

get_target_property(gfx3d_backends gfx3d GFX3D_BACKENDS)

function(gfx3d_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE gfx3d)
    target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>)
    target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:gfx3d,COMPILE_DEFINITIONS>)
    if(vulkan IN_LIST gfx3d_backends)
        target_sources(${target} PRIVATE $<IF:$<BOOL:${WIN32}>,${PROJECT_SOURCE_DIR}/src/qt/win_dynld.c,${PROJECT_SOURCE_DIR}/src/unix/unix_dynld.c>)
        target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS})
    endif()
    if(NOT MSVC)
        target_link_libraries(${target} PRIVATE m)
    endif()
endfunction()

gfx3d_test(gfx3d_tests gfx3d_test.c)
add_test(NAME Gfx3D COMMAND gfx3d_tests)

set(gfx3d_tested software)
if(vulkan IN_LIST gfx3d_backends)
    list(APPEND gfx3d_tested vulkan)
    gfx3d_test(gfx3d_vulkan_tests gfx3d_vulkan_test.c)
    add_test(NAME Gfx3D.Vulkan COMMAND gfx3d_vulkan_tests)
    # again under the validation layer, where the host has it: an error it reports fails the test
    add_test(NAME Gfx3D.Vulkan.Validation COMMAND gfx3d_vulkan_tests)
    set_tests_properties(Gfx3D.Vulkan.Validation PROPERTIES
        ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation"
        FAIL_REGULAR_EXPRESSION "Validation Error")
endif()

# every backend gfx3d is built with has its tests
add_test(NAME Gfx3D.Backends COMMAND ${CMAKE_COMMAND} "-DTESTED=${gfx3d_tested}"
         "-DBUILT=$<TARGET_PROPERTY:gfx3d,GFX3D_BACKENDS>" -P ${CMAKE_CURRENT_SOURCE_DIR}/gfx3d_backends.cmake)
