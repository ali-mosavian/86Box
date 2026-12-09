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

find_package(Threads REQUIRED)

# the software backend draws with threads, through the emulator's thread API: its portable C++ version here
function(gfx3d_test target source)
    add_executable(${target} ${source} gfx3d_test_host.c ${PROJECT_SOURCE_DIR}/src/thread.cpp)
    target_link_libraries(${target} PRIVATE gfx3d Threads::Threads)
    target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:gfx3d,INCLUDE_DIRECTORIES>)
    target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:gfx3d,COMPILE_DEFINITIONS>)
    if(NOT MSVC)
        target_link_libraries(${target} PRIVATE m)
    endif()
endfunction()

gfx3d_test(gfx3d_tests gfx3d_test.c)
add_test(NAME Gfx3D COMMAND gfx3d_tests)
gfx3d_test(gfx3d_blit_tests gfx3d_blit_test.c)
add_test(NAME Gfx3D.Blit COMMAND gfx3d_blit_tests)
gfx3d_test(gfx3d_clip_tests gfx3d_clip_test.c)
add_test(NAME Gfx3D.Clip COMMAND gfx3d_clip_tests)
# the blitter's throughput, run by hand
gfx3d_test(gfx3d_blit_bench gfx3d_blit_bench.c)
# the scanout composite's, run by hand
gfx3d_test(gfx3d_compose_bench gfx3d_compose_bench.c)

# each host GPU backend against software
set(gfx3d_tested software)
if(NOT gfx3d_backends STREQUAL "software")
    gfx3d_test(gfx3d_gpu_tests gfx3d_gpu_test.c)
    # MPEG motion-compensation blits, on each host GPU backend
    gfx3d_test(gfx3d_mc_tests gfx3d_mc_test.c)
endif()
foreach(backend IN LISTS gfx3d_backends)
    if(backend STREQUAL "software")
        continue()
    endif()
    list(APPEND gfx3d_tested ${backend})
    add_test(NAME Gfx3D.${backend} COMMAND gfx3d_gpu_tests ${backend})
    set_tests_properties(Gfx3D.${backend} PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME Gfx3D.MC.${backend} COMMAND gfx3d_mc_tests ${backend})
    set_tests_properties(Gfx3D.MC.${backend} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
if(vulkan IN_LIST gfx3d_backends)
    # again under the validation layer, where the host has it: an error it reports fails the test
    foreach(suite gfx3d_gpu_tests gfx3d_mc_tests)
        set(name Gfx3D.vulkan.Validation)
        if(suite STREQUAL "gfx3d_mc_tests")
            set(name Gfx3D.MC.vulkan.Validation)
        endif()
        add_test(NAME ${name} COMMAND ${suite} vulkan)
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation"
            FAIL_REGULAR_EXPRESSION "Validation Error"
            SKIP_RETURN_CODE 77)
    endforeach()
endif()

# Auto on a host whose Vulkan and OpenGL devices rasterize on the CPU, made from Mesa's lavapipe and llvmpipe where
# the host has them: the loaders see those alone
find_file(gfx3d_lavapipe_icd lvp_icd.json PATHS /usr/share/vulkan/icd.d /usr/local/share/vulkan/icd.d NO_DEFAULT_PATH)
find_file(gfx3d_mesa_egl 50_mesa.json PATHS /usr/share/glvnd/egl_vendor.d /usr/local/share/glvnd/egl_vendor.d
          NO_DEFAULT_PATH)
if(gfx3d_lavapipe_icd AND NOT gfx3d_backends STREQUAL "software")
    gfx3d_test(gfx3d_auto_tests gfx3d_auto_test.c)
    add_test(NAME Gfx3D.Auto.CPU COMMAND gfx3d_auto_tests)
    set(gfx3d_cpu_host "VK_DRIVER_FILES=${gfx3d_lavapipe_icd}" "VK_ICD_FILENAMES=${gfx3d_lavapipe_icd}"
        "LIBGL_ALWAYS_SOFTWARE=1" "__GLX_VENDOR_LIBRARY_NAME=mesa")
    if(gfx3d_mesa_egl)
        list(APPEND gfx3d_cpu_host "__EGL_VENDOR_LIBRARY_FILENAMES=${gfx3d_mesa_egl}")
    endif()
    set_tests_properties(Gfx3D.Auto.CPU PROPERTIES ENVIRONMENT "${gfx3d_cpu_host}" SKIP_RETURN_CODE 77)
endif()

# every backend gfx3d is built with has its tests
add_test(NAME Gfx3D.Backends COMMAND ${CMAKE_COMMAND} "-DTESTED=${gfx3d_tested}"
         "-DBUILT=$<TARGET_PROPERTY:gfx3d,GFX3D_BACKENDS>" -P ${CMAKE_CURRENT_SOURCE_DIR}/gfx3d_backends.cmake)

# gfx3d names no chip, and models every rule it has, as far as its table allows
add_test(NAME Gfx3D.Boundary COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -DMODE=gfx3d
         -DTABLE=${CMAKE_CURRENT_SOURCE_DIR}/gfx3d_boundary.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/gfx3d_boundary.cmake)
# the chip mode, on a file of what it counts and what it must not
add_test(NAME Gfx3D.Boundary.Chip COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/boundary -DMODE=chip
         -DCHIP_DIRS=chip -DTABLE=${CMAKE_CURRENT_SOURCE_DIR}/boundary/chip.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/gfx3d_boundary.cmake)
