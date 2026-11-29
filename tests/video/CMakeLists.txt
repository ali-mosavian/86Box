if(BUILD_TESTING)
    add_executable(s3_display_tests
        vid_s3_display_test.c
        vid_s3_test_stubs.c
        ../../src/video/vid_svga_render.c
        ../../src/video/clockgen/vid_clockgen_ics2494.c
        ../../src/video/clockgen/vid_clockgen_icd2061.c
        ../../src/video/clockgen/vid_clockgen_av9194.c
    )
    target_include_directories(s3_display_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    target_compile_options(s3_display_tests PRIVATE
        $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-ffunction-sections;-fdata-sections>
    )
    target_link_options(s3_display_tests PRIVATE
        $<$<PLATFORM_ID:Darwin>:-Wl,-dead_strip>
        $<$<AND:$<NOT:$<PLATFORM_ID:Darwin>>,$<C_COMPILER_ID:GNU,Clang>>:-Wl,--gc-sections>
    )
    add_test(NAME S3.Display COMMAND s3_display_tests)

    add_executable(s3_accel_tests
        vid_s3_accel_test.c
        vid_s3_test_stubs.c
        ../../src/video/vid_svga_render.c
        ../../src/video/clockgen/vid_clockgen_ics2494.c
        ../../src/video/clockgen/vid_clockgen_icd2061.c
        ../../src/video/clockgen/vid_clockgen_av9194.c
    )
    target_include_directories(s3_accel_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    target_compile_options(s3_accel_tests PRIVATE
        $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-ffunction-sections;-fdata-sections>
    )
    target_link_options(s3_accel_tests PRIVATE
        $<$<PLATFORM_ID:Darwin>:-Wl,-dead_strip>
        $<$<AND:$<NOT:$<PLATFORM_ID:Darwin>>,$<C_COMPILER_ID:GNU,Clang>>:-Wl,--gc-sections>
    )
    if(NOT MSVC)
        target_link_libraries(s3_accel_tests PRIVATE m)
    endif()
    add_test(NAME S3.Accel COMMAND s3_accel_tests)

    add_executable(wd90c31_tests
        wd90c31_test.cpp
        ../../src/video/vid_wd90c31.c
    )
    target_include_directories(wd90c31_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    target_link_libraries(wd90c31_tests PRIVATE GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(wd90c31_tests)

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
        target_sources(${target} PRIVATE ../../src/video/vid_ati_mach64_idct.c)
        if(UNIX)
            target_link_libraries(${target} PRIVATE m)
        endif()
    endforeach()

    add_executable(mach64_display_tests vid_ati_mach64_display_test.c)
    target_include_directories(mach64_display_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Mach64.Display COMMAND mach64_display_tests)


    add_executable(ogc_deb_tests vid_ogc_deb_test.c)
    target_include_directories(ogc_deb_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME OGC.DEB COMMAND ogc_deb_tests)

    add_executable(gfx3d_tests
        gfx3d_test.c
        ../../src/video/gfx3d/gfx3d_atlas.c
        ../../src/video/gfx3d/gfx3d_combine.c
        ../../src/video/gfx3d/gfx3d_format.c
        ../../src/video/gfx3d/gfx3d_raster.c
        ../../src/video/gfx3d/gfx3d_renderer.c
        ../../src/video/gfx3d/gfx3d_software.c
        ../../src/video/gfx3d/gfx3d_state.c
        ../../src/video/gfx3d/gfx3d_texcache.c
        ../../src/video/gfx3d/gfx3d_texture.c
    )
    target_include_directories(gfx3d_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/video/gfx3d
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC)
        target_link_libraries(gfx3d_tests PRIVATE m)
    endif()
    add_test(NAME Gfx3D COMMAND gfx3d_tests)

    set(gfx3d_tested software)
    get_target_property(gfx3d_backends gfx3d GFX3D_BACKENDS)
    if(vulkan IN_LIST gfx3d_backends)
        list(APPEND gfx3d_tested vulkan)
        add_executable(gfx3d_vulkan_tests
            gfx3d_vulkan_test.c
            ../../src/video/gfx3d/gfx3d_atlas.c
            ../../src/video/gfx3d/gfx3d_combine.c
            ../../src/video/gfx3d/gfx3d_format.c
            ../../src/video/gfx3d/gfx3d_raster.c
            ../../src/video/gfx3d/gfx3d_renderer.c
            ../../src/video/gfx3d/gfx3d_software.c
            ../../src/video/gfx3d/gfx3d_state.c
            ../../src/video/gfx3d/gfx3d_texcache.c
            ../../src/video/gfx3d/gfx3d_texture.c
            ../../src/video/gfx3d/gfx3d_vk.c
            ../../src/video/gfx3d/gfx3d_vulkan.c
            $<IF:$<BOOL:${WIN32}>,../../src/qt/win_dynld.c,../../src/unix/unix_dynld.c>
        )
        target_compile_definitions(gfx3d_vulkan_tests PRIVATE USE_GFX3D_VULKAN)
        target_include_directories(gfx3d_vulkan_tests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/include
            ${PROJECT_SOURCE_DIR}/src/video/gfx3d
            ${PROJECT_BINARY_DIR}/src/include
            ${GFX3D_VULKAN_INCLUDE_DIR}
        )
        if(NOT MSVC)
            target_link_libraries(gfx3d_vulkan_tests PRIVATE m ${CMAKE_DL_LIBS})
        endif()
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

    # The Voodoo LOD test includes the renderer it tests.
    add_executable(voodoo_lod_log2_tests vid_voodoo_lod_log2_test.c)
    target_include_directories(voodoo_lod_log2_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC AND (ARCH STREQUAL "i386" OR ARCH STREQUAL "x86_64"))
        target_compile_options(voodoo_lod_log2_tests PRIVATE "-msse2")
    endif()
    if(NOT MSVC)
        target_link_libraries(voodoo_lod_log2_tests PRIVATE m)
    endif()
    add_test(NAME Voodoo.LodLog2 COMMAND voodoo_lod_log2_tests)

    add_subdirectory(rage128)
endif()
