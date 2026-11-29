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

    add_executable(mach64_gfx3d_tests vid_ati_mach64_gfx3d_test.c)
    target_include_directories(mach64_gfx3d_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Mach64.Gfx3D COMMAND mach64_gfx3d_tests)

    set(GFX3D_REGISTER_COMBINER ../../src/video/gfx3d/gfx3d_register_combiner.cpp)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        set_source_files_properties(${GFX3D_REGISTER_COMBINER} PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    endif()
    set(GFX3D_TEST_SOURCES
        ${GFX3D_REGISTER_COMBINER}
        ../../src/video/gfx3d/gfx3d_raster.cpp
        ../../src/video/gfx3d/gfx3d_renderer.cpp
        ../../src/video/gfx3d/gfx3d_texture.cpp
        ../../src/video/gfx3d/gfx3d_opengl.cpp
    )

    add_executable(gfx3d_combiner_tests gfx3d_combiner_test.cpp
        ../../src/video/gfx3d/gfx3d_raster.cpp ../../src/video/gfx3d/gfx3d_texture.cpp
        ${GFX3D_REGISTER_COMBINER})
    target_include_directories(gfx3d_combiner_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
    add_test(NAME Gfx3D.Combiner COMMAND gfx3d_combiner_tests)

    find_package(Threads REQUIRED)
    add_executable(nv10_raster_batch_tests nv10_raster_batch_test.cpp
        ../../src/video/vid_nv4_render.cpp ../../src/video/vid_nv4_sdl3.cpp ${GFX3D_TEST_SOURCES})
    target_include_directories(nv10_raster_batch_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    target_link_libraries(nv10_raster_batch_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV10.RasterBatch COMMAND nv10_raster_batch_tests)

    add_executable(mach64_gui_tests mach64_gui_test.cpp ../../src/video/mach64/mach64_gui.cpp ${GFX3D_TEST_SOURCES})
    target_include_directories(mach64_gui_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Mach64.Gui COMMAND mach64_gui_tests)

    add_executable(mach64_overlay_tests mach64_overlay_test.cpp ../../src/video/mach64/mach64_overlay.cpp)
    add_test(NAME Mach64.Overlay COMMAND mach64_overlay_tests)

    add_executable(mach64_scaler_tests mach64_scaler_test.cpp ../../src/video/mach64/mach64_gui.cpp
        ../../src/video/mach64/mach64_3d.cpp ../../src/video/mach64/mach64_3d_state.cpp ${GFX3D_TEST_SOURCES})
    target_include_directories(mach64_scaler_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Mach64.Scaler COMMAND mach64_scaler_tests)

    set(MACH64_CARD_SOURCES
        ../../src/video/mach64/mach64_3d.cpp
        ../../src/video/mach64/mach64_3d_state.cpp
        ../../src/video/mach64/mach64_bm.cpp
        ../../src/video/mach64/mach64_card.cpp
        ../../src/video/mach64/mach64_chip.cpp
        ../../src/video/mach64/mach64_clock.cpp
        ../../src/video/mach64/mach64_crtc.cpp
        ../../src/video/mach64/mach64_gui.cpp
        ../../src/video/mach64/mach64_overlay.cpp
        ../../src/video/mach64/mach64_vga.cpp
    )
    add_executable(mach64_card_tests mach64_card_test.cpp ${MACH64_CARD_SOURCES} ${GFX3D_TEST_SOURCES})
    target_include_directories(mach64_card_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Mach64.Card COMMAND mach64_card_tests)

    # Skips itself where no OpenGL context can be made.
    add_executable(gfx3d_opengl_tests gfx3d_opengl_test.cpp ${GFX3D_TEST_SOURCES})
    target_include_directories(gfx3d_opengl_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(APPLE)
        find_library(GFX3D_OPENGL_FRAMEWORK OpenGL REQUIRED)
        target_sources(gfx3d_opengl_tests PRIVATE ../../src/video/gfx3d/gfx3d_gl_cgl.cpp)
        target_compile_definitions(gfx3d_opengl_tests PRIVATE USE_GFX3D_OPENGL)
        target_link_libraries(gfx3d_opengl_tests PRIVATE ${GFX3D_OPENGL_FRAMEWORK})
    endif()
    add_test(NAME Gfx3D.OpenGL COMMAND gfx3d_opengl_tests)


    add_executable(ogc_deb_tests vid_ogc_deb_test.c)
    target_include_directories(ogc_deb_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME OGC.DEB COMMAND ogc_deb_tests)

    add_subdirectory(gfx3d)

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

if(BUILD_TESTING)
    add_executable(nv3_core_tests
        nv3_card_tests.cpp nv3_pfifo_tests.cpp nv3_pgraph_tests.cpp nv3_ramdac_tests.cpp
        ../../src/video/nv3/nv3_card.cpp
        ../../src/video/nv3/nv3_pfifo.cpp
        ../../src/video/nv3/nv3_pgraph.cpp
        ../../src/video/nv3/nv3_pgraph_2d.cpp
        ../../src/video/nv3/nv3_pgraph_d3d.cpp
        ../../src/video/nv3/nv3_ramdac.cpp
        ${GFX3D_TEST_SOURCES})
    target_include_directories(nv3_core_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv3_core_tests PRIVATE GTest::gtest_main)
    add_test(NAME NV3.Core COMMAND nv3_core_tests)
endif()
