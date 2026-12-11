if(BUILD_TESTING)
    add_subdirectory(pc98)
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

    # The svga renderers drawing a pel-panned line left of its buffer.
    add_executable(svga_render_tests
        vid_svga_render_test.c
        vid_s3_test_stubs.c
        ../../src/video/vid_svga_render.c
    )
    target_include_directories(svga_render_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    target_compile_options(svga_render_tests PRIVATE
        $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-ffunction-sections;-fdata-sections>
    )
    target_link_options(svga_render_tests PRIVATE
        $<$<PLATFORM_ID:Darwin>:-Wl,-dead_strip>
        $<$<AND:$<NOT:$<PLATFORM_ID:Darwin>>,$<C_COMPILER_ID:GNU,Clang>>:-Wl,--gc-sections>
    )
    add_test(NAME SVGA.Render COMMAND svga_render_tests)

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

    find_package(Threads REQUIRED)
    add_executable(nv_combiner_tests vid_nv_combiner_test.c ../../src/video/nvidia/vid_nv_combiner.c
        ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_combiner_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
    target_link_libraries(nv_combiner_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV10.Combiner COMMAND nv_combiner_tests)

    # gfx3d for the depth step an outline takes (gfx3d_depth_slope_of)
    add_executable(nv_celsius_xf_tests vid_nv_celsius_xf_test.c ../../src/video/nvidia/vid_nv_celsius_xf.c
        ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
        set_source_files_properties(../../src/video/nvidia/vid_nv_celsius_xf.c PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    endif()
    target_include_directories(nv_celsius_xf_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_celsius_xf_tests PRIVATE Threads::Threads gfx3d)
    if(NOT MSVC)
        target_link_libraries(nv_celsius_xf_tests PRIVATE m)
    endif()
    add_test(NAME NV.CelsiusXf COMMAND nv_celsius_xf_tests)

    add_executable(nv_celsius_tests vid_nv_celsius_test.c ../../src/video/nvidia/vid_nv_celsius.c
        ../../src/video/nvidia/vid_nv_celsius_xf.c ../../src/video/nvidia/vid_nv_combiner.c ../../src/thread.cpp
        gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_celsius_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_celsius_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.Celsius COMMAND nv_celsius_tests)

    add_executable(nv_d3d_tests vid_nv_d3d_test.c ../../src/video/nvidia/vid_nv_d3d.c
        ../../src/video/nvidia/vid_nv_combiner.c ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_d3d_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_d3d_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.D3D COMMAND nv_d3d_tests)

    add_executable(nv_2d_tests vid_nv_2d_test.c vid_nv_test_stubs.c ../../src/video/nvidia/vid_nv_2d.c
        ../../src/video/nvidia/vid_nv_gfx3d.c ../../src/video/nvidia/vid_nv_held.c ../../src/thread.cpp
        gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_2d_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_2d_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.2D COMMAND nv_2d_tests)

    add_executable(nv_pfb_tests vid_nv_pfb_test.c vid_nv_test_stubs.c ../../src/video/nvidia/vid_nv_pfb.c
        ../../src/video/nvidia/vid_nv_2d.c ../../src/video/nvidia/vid_nv_gfx3d.c ../../src/video/nvidia/vid_nv_held.c
        ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_pfb_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_pfb_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.PFB COMMAND nv_pfb_tests)

    add_executable(nv_gfx3d_tests vid_nv_gfx3d_test.c vid_nv_test_stubs.c ../../src/video/nvidia/vid_nv_gfx3d.c
        ../../src/video/nvidia/vid_nv_held.c ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_gfx3d_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_gfx3d_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.Bridge COMMAND nv_gfx3d_tests)

    add_executable(nv_image_tests vid_nv_image_test.c vid_nv_test_stubs.c ../../src/video/nvidia/vid_nv_image.c
        ../../src/video/nvidia/vid_nv_xy.c
        ../../src/video/nvidia/vid_nv_held.c ../../src/video/nvidia/vid_nv_2d.c ../../src/video/nvidia/vid_nv_gfx3d.c
        ../../src/video/nvidia/vid_nv_dma.c ../../src/video/nvidia/vid_nv_ramht.c ../../src/thread.cpp
        gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_image_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_image_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.Image COMMAND nv_image_tests)

    add_executable(nv_scanout_tests vid_nv_scanout_test.c vid_nv_test_stubs.c ../../src/video/nvidia/vid_nv_cursor.c
        ../../src/video/nvidia/vid_nv_pvideo.c ../../src/video/nvidia/vid_nv_gfx3d.c
        ../../src/video/nvidia/vid_nv_held.c ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_scanout_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv_scanout_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV.Scanout COMMAND nv_scanout_tests)
    # The bridge's renderer draws in software for the tests, as it does for recorded inputs.
    set_tests_properties(NV.2D NV.PFB NV.Bridge NV.Image NV.Scanout PROPERTIES ENVIRONMENT "NV15_GFX3D=software")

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

    # The Voodoo texture cache, which the test includes.
    add_executable(voodoo_texture_tests vid_voodoo_texture_test.c)
    target_include_directories(voodoo_texture_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC)
        target_link_libraries(voodoo_texture_tests PRIVATE m)
    endif()
    add_test(NAME Voodoo.Texture COMMAND voodoo_texture_tests)

    # The Voodoo register file, which the test includes with the blitter it starts fills by, and the timing it charges.
    add_executable(voodoo_reg_tests vid_voodoo_reg_test.c ../../src/video/vid_voodoo_timing.c)
    target_include_directories(voodoo_reg_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC)
        target_link_libraries(voodoo_reg_tests PRIVATE m)
    endif()
    add_test(NAME Voodoo.Reg COMMAND voodoo_reg_tests)

    # The chip time: when the chips take FIFO words, finish commands and swap, in emulated time.
    add_executable(voodoo_timing_tests vid_voodoo_timing_test.c ../../src/video/vid_voodoo_timing.c)
    target_include_directories(voodoo_timing_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Voodoo.Timing COMMAND voodoo_timing_tests)

    # The chips' PCI configuration space against their specifications.
    add_executable(voodoo_cfg_tests vid_voodoo_cfg_test.c ../../src/video/vid_voodoo_cfg.c)
    target_include_directories(voodoo_cfg_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Voodoo.Cfg COMMAND voodoo_cfg_tests)

    # The external RAMDAC of Voodoo Graphics and Voodoo2, as dacData reaches it.
    add_executable(voodoo_dac_tests vid_voodoo_dac_test.c ../../src/video/vid_voodoo_dac.c)
    target_include_directories(voodoo_dac_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME Voodoo.Dac COMMAND voodoo_dac_tests)

    # The Voodoo front-end of gfx3d against the renderer, which it includes, and the FIFO its 2D engine is run by.
    find_package(Threads REQUIRED)
    add_executable(voodoo_gfx3d_tests vid_voodoo_gfx3d_test.c ../../src/video/vid_voodoo_gfx3d.c
        ../../src/video/vid_voodoo_fifo.c ../../src/video/vid_voodoo_timing.c ../../src/video/vid_voodoo_scanout.c
        ../../src/video/vid_voodoo_vin.c ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_link_libraries(voodoo_gfx3d_tests PRIVATE Threads::Threads gfx3d)
    target_include_directories(voodoo_gfx3d_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC AND (ARCH STREQUAL "i386" OR ARCH STREQUAL "x86_64"))
        target_compile_options(voodoo_gfx3d_tests PRIVATE "-msse2")
    endif()
    if(NOT MSVC)
        target_link_libraries(voodoo_gfx3d_tests PRIVATE m)
    endif()
    add_test(NAME Voodoo.Gfx3D COMMAND voodoo_gfx3d_tests)
    # again on each host GPU backend gfx3d is built with
    get_target_property(voodoo_gfx3d_backends gfx3d GFX3D_BACKENDS)
    foreach(backend IN LISTS voodoo_gfx3d_backends)
        if(NOT backend STREQUAL "software")
            add_test(NAME Voodoo.Gfx3D.${backend} COMMAND voodoo_gfx3d_tests ${backend})
            set_tests_properties(Voodoo.Gfx3D.${backend} PROPERTIES SKIP_RETURN_CODE 77)
        endif()
    endforeach()

    # The Voodoo recompiler test includes the renderer and the host's recompiler.
    add_executable(voodoo_codegen_tests vid_voodoo_codegen_test.c)
    target_include_directories(voodoo_codegen_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC AND (ARCH STREQUAL "i386" OR ARCH STREQUAL "x86_64"))
        target_compile_options(voodoo_codegen_tests PRIVATE "-msse2")
    endif()
    if(NOT MSVC)
        target_link_libraries(voodoo_codegen_tests PRIVATE m)
    endif()
    if(NOT WIN32)
        find_package(Threads REQUIRED)
        target_link_libraries(voodoo_codegen_tests PRIVATE Threads::Threads)
    endif()
    add_test(NAME Voodoo.Codegen COMMAND voodoo_codegen_tests)

    # TMS34010 core: known-answer rows, coverage gate, and a boot test that
    # runs when TMS34010_TIGAGM names a TIGA graphics manager file.
    add_executable(tms34010_tests
        vid_tms34010_test.c
        ../../src/video/vid_tms34010.c
        ../../src/video/vid_tms34010_ops.c
    )
    target_include_directories(tms34010_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    add_test(NAME TMS34010 COMMAND tms34010_tests)

    # The GB1024 test includes the board and RAMDAC sources it tests and
    # links the svga, VGA and TMS34010 code they use.
    add_executable(gb1024_tests
        vid_gb1024_test.c
        ../../src/video/vid_svga.c
        ../../src/video/vid_svga_render.c
        ../../src/video/vid_vga.c
        ../../src/video/vid_tms34010.c
        ../../src/video/vid_tms34010_ops.c
    )
    target_include_directories(gb1024_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC)
        target_link_libraries(gb1024_tests PRIVATE m)
    endif()
    add_test(NAME GB1024 COMMAND gb1024_tests)
    add_test(NAME GB1024.PlainVGA COMMAND gb1024_tests --plain-vga)
    # Row 9 hangs if the line callback never returns.
    set_tests_properties(GB1024 GB1024.PlainVGA PROPERTIES TIMEOUT 60)

    add_subdirectory(ati)
    add_subdirectory(rage128)

    add_executable(vid_video_input_tests
        vid_video_input_test.c
        ../../src/video/vid_video_input.c
        ../../src/video/vid_video_input_native.c
    )
    set_target_properties(vid_video_input_tests PROPERTIES WIN32_EXECUTABLE OFF)
    target_include_directories(vid_video_input_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(RDV2X_FOUNDATION)
        target_compile_definitions(vid_video_input_tests PRIVATE RDV2X_RESEARCH_CARD)
    endif()
    add_test(NAME VideoInput.Shared COMMAND vid_video_input_tests)

    if(QT)
        find_package(Qt6 COMPONENTS Core Gui Widgets REQUIRED)
        add_executable(qt_video_input_image_tests
            qt_video_input_image_test.cpp
            ../../src/qt/qt_video_input.cpp
            ../../src/video/vid_video_input.c
            ../../src/video/vid_video_input_native.c
            ../../src/sound/fm_radio.c
        )
        set_target_properties(qt_video_input_image_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE OFF)
        target_include_directories(qt_video_input_image_tests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/include
            ${PROJECT_SOURCE_DIR}/src/qt
            ${PROJECT_BINARY_DIR}/src/include
        )
        target_link_libraries(qt_video_input_image_tests PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
        )
        if(STATIC_BUILD)
            target_compile_definitions(qt_video_input_image_tests PRIVATE QT_STATIC)
            if(TARGET Qt6::QGifPlugin)
                target_link_libraries(qt_video_input_image_tests PRIVATE Qt6::QGifPlugin)
                target_compile_definitions(qt_video_input_image_tests PRIVATE HAVE_QT_GIF_PLUGIN)
            endif()
            if(TARGET Qt6::QJpegPlugin)
                target_link_libraries(qt_video_input_image_tests PRIVATE Qt6::QJpegPlugin)
                target_compile_definitions(qt_video_input_image_tests PRIVATE HAVE_QT_JPEG_PLUGIN)
            endif()
        endif()
        add_test(NAME VideoInput.QtImage COMMAND qt_video_input_image_tests)
    endif()

    add_executable(vid_capture_cards_tests
        vid_capture_cards_test.c
        ../../src/video/vid_s3_scenic_mx2.c
        ../../src/video/vid_video_input.c
        ../../src/video/vid_video_input_native.c
        ../../src/video/vid_tv_i2c.c
        ../../src/video/vid_philips_tuner.c
        ../../src/video/vid_tv_station.c
        ../../src/sound/fm_radio.c
        ../../src/video/vid_vpx3225d.c
        ../../src/video/vid_vpx3225d_i2c.c
        ../../src/video/vid_msp3405d.c
        ../../src/video/vid_msp3405d_i2c.c
        ../../src/video/vid_svga_render.c
        ../../src/device/i2c.c
        ../../src/device/i2c_gpio.c
        ../../src/mem/i2c_eeprom.c
        ../../src/video/vid_ddc.c
    )
    set_target_properties(vid_capture_cards_tests PROPERTIES WIN32_EXECUTABLE OFF)
    target_include_directories(vid_capture_cards_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    target_compile_options(vid_capture_cards_tests PRIVATE
        $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-ffunction-sections;-fdata-sections>
    )
    target_link_options(vid_capture_cards_tests PRIVATE
        $<$<PLATFORM_ID:Darwin>:-Wl,-dead_strip>
        $<$<AND:$<NOT:$<PLATFORM_ID:Darwin>>,$<C_COMPILER_ID:GNU,Clang>>:-Wl,--gc-sections>
    )
    if(NOT MSVC)
        target_link_libraries(vid_capture_cards_tests PRIVATE m)
    endif()
    add_test(NAME VideoInput.CaptureCards COMMAND vid_capture_cards_tests)

    add_executable(vid_bt848_tests
        vid_bt848_test.c
        ../../src/video/vid_philips_tuner.c
        ../../src/video/vid_tv_station.c
        ../../src/sound/fm_radio.c
        ../../src/video/vid_video_input.c
        ../../src/video/vid_video_input_native.c
        ../../src/device/i2c.c
        ../../src/device/i2c_gpio.c
        ../../src/mem/i2c_eeprom.c
    )
    set_target_properties(vid_bt848_tests PROPERTIES WIN32_EXECUTABLE OFF)
    target_include_directories(vid_bt848_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_SOURCE_DIR}/src/cpu
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC)
        target_link_libraries(vid_bt848_tests PRIVATE m)
    endif()
    add_test(NAME VideoInput.Bt848Audio COMMAND vid_bt848_tests)

    add_executable(vid_msp3405d_tests
        vid_msp3405d_test.c
        ../../src/video/vid_msp3405d.c
    )
    set_target_properties(vid_msp3405d_tests PROPERTIES WIN32_EXECUTABLE OFF)
    target_include_directories(vid_msp3405d_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(NOT MSVC)
        target_link_libraries(vid_msp3405d_tests PRIVATE m)
    endif()
    add_test(NAME VideoInput.MSP3405D COMMAND vid_msp3405d_tests)
endif()

if(BUILD_TESTING)
    # The RIVA 128 at register level, through the rig on the NVIDIA device with the NV3 descriptor.
    add_executable(nv3_tests vid_nv3_test.c vid_nv3_rig_device.c vid_nv_device_stubs.c
        $<TARGET_OBJECTS:nvidia> ../../src/thread.cpp gfx3d/gfx3d_test_host.c
        ../../src/device/i2c.c ../../src/device/i2c_gpio.c ../../src/mem/i2c_eeprom.c ../../src/video/vid_ddc.c)
    target_include_directories(nv3_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_compile_definitions(nv3_tests PRIVATE NV_TEST_DDC_MONITOR)
    target_link_libraries(nv3_tests PRIVATE Threads::Threads gfx3d)
    foreach(group Card Ramdac Pfifo Pgraph D3D0)
        string(TOLOWER ${group} name)
        add_test(NAME NV3.${group} COMMAND nv3_tests ${name})
    endforeach()
    add_executable(nv3_vectors_tests vid_nv3_vectors_test.c vid_nv3_rig_device.c vid_nv_device_stubs.c
        $<TARGET_OBJECTS:nvidia> ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv3_vectors_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv3_vectors_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV3.Vectors2D COMMAND nv3_vectors_tests)
    add_test(NAME NV3.VectorsD3D0 COMMAND nv3_vectors_tests d3d0)
    set_tests_properties(NV3.Card NV3.Ramdac NV3.Pfifo NV3.Pgraph NV3.D3D0 NV3.Vectors2D NV3.VectorsD3D0
        PROPERTIES ENVIRONMENT "NV15_GFX3D=software")
    # The RIVA TNT at register level, on the same rig with the NV4 descriptor.
    add_executable(nv4_tests vid_nv4_test.c vid_nv3_rig_device.c vid_nv_device_stubs.c
        $<TARGET_OBJECTS:nvidia> ../../src/thread.cpp gfx3d/gfx3d_test_host.c
        ../../src/device/i2c.c ../../src/device/i2c_gpio.c ../../src/mem/i2c_eeprom.c ../../src/video/vid_ddc.c)
    target_include_directories(nv4_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_compile_definitions(nv4_tests PRIVATE NV_TEST_DDC_MONITOR)
    target_link_libraries(nv4_tests PRIVATE Threads::Threads gfx3d)
    foreach(group Card Pfifo 2D 3D Display)
        string(TOLOWER ${group} name)
        add_test(NAME NV4.${group} COMMAND nv4_tests ${name})
    endforeach()
    set_tests_properties(NV4.Card NV4.Pfifo NV4.2D NV4.3D NV4.Display PROPERTIES ENVIRONMENT "NV15_GFX3D=software")
    # The same tests on ASUS's TNT2 Ultra (NV5).
    foreach(group Card Pfifo 2D 3D Display)
        string(TOLOWER ${group} name)
        add_test(NAME NV5.${group} COMMAND nv4_tests tnt2 ${name})
    endforeach()
    set_tests_properties(NV5.Card NV5.Pfifo NV5.2D NV5.3D NV5.Display PROPERTIES ENVIRONMENT "NV15_GFX3D=software")
    # Those that hold on ASUS's GeForce 256 (NV10), each its own entry: group, then the test's name.
    set(nv10_tests
        "card:software interrupt" "card:interrupt line" "card:PRAMIN write protect" "card:VGA window onto RAMIN" "card:bus timing" "card:bus wait" "card:PGRAPH DEBUG" "card:power state"
        "card:PBUS and PMEDIA interrupts" "card:PFB registers" "card:PGRAPH state registers" "pfifo:invalid method"
        "card:straps override" "card:subsystem alias" "card:PMC engine reset" "card:VGA enable" "card:FIFO stage" "card:kept registers"
        "pfifo:PIO channel DMA_CTL valid" "pfifo:linear pushbuffer PTE" "pfifo:manual switch DMA_CTL"
        "pfifo:pushbuffer bus time"
        "pfifo:pushbuffer bus shared" "pfifo:RAMRO runout" "pfifo:CACHE0 replay"
        "2d:IFC into Y8" "2d:IFC A8R8G8B8 into A8R8G8B8" "2d:IFC X8R8G8B8 into 32 bits" "2d:blit 32 bits"
        "2d:GDI mono 32 bits" "2d:GDI rectangle into Y32" "2d:line" "2d:stretched image (class 76)"
        "2d:stretched image into Y8" "2d:GDI pattern ROP 32 bits" "2d:blit pattern ROP 32 bits"
        "2d:transparent pattern" "2d:linear notifier PTE" "2d:line into Y8" "2d:polyline" "2d:polyline32"
        "2d:line state across a switch" "2d:image cursor across a switch" "2d:solid shape forms"
        "2d:bitmap across a switch" "2d:GDI bitmap sizes" "2d:blit points across a switch"
        "2d:stretched image across a switch"
        "2d:scaled image across a switch" "2d:indexed image across a switch" "2d:mesh across a switch"
        "2d:image progress registers" "2d:object clip registers" "2d:GDI COLOR0"
        "2d:XY vertex statuses" "2d:XY image sizes" "2d:XY clip statuses" "2d:XY data words" "2d:bitmap data word" "2d:trapped method" "2d:volatile reset"
        "2d:transparent pattern on Y8" "2d:opaque pattern on Y8" "2d:context methods" "2d:wrong-class binds" "2d:invalid methods" "2d:notify errors" "2d:notify without object" "2d:pattern R5G5B5 colours" "2d:context object formats" "2d:format methods" "2d:draws without state" "2d:surface methods" "2d:operation values" "3d:3D surface clip" "2d:patched surface" "2d:FIFO access at reset" "2d:beta1 class (12h)" "2d:absent class" "2d:class 0" "2d:data check forced failure" "2d:trapped data high"
        "2d:hardware class lists" "2d:NV5 images" "2d:alternative class IDs" "2d:WAIT_FOR_IDLE" "2d:NV3 GDI binds" "2d:NV1 solid classes" "2d:NV1 blit" "2d:NV1 IFC" "2d:NV1 SIFC" "2d:NV1 SIFM" "2d:GDI fonts" "2d:15-bit images" "2d:solid color formats" "2d:image surface formats" "2d:blit surface formats" "2d:swizzled destinations" "2d:SIFM values" "2d:blend operations" "2d:methods never wait"
        "2d:indexed A8R8G8B8 palette into R5G6B5"
        "2d:NV1 pattern (class 18)" "2d:NV3 GDI (class 4B)" "2d:NV3 surfaces (58h to 5Bh)" "2d:NV3 surface format"
        "2d:context notifier binds" "2d:rectangle slots" "2d:past the limit" "2d:drawing takes no time" "2d:texture from CPU formats" "2d:texture from CPU conversion"
        "2d:DVD subpicture" "2d:DVD methods" "2d:M2MF negative pitch" "2d:M2MF methods" "2d:scaled image from YUV"
        "2d:scaled image (class 63)"
        "2d:M2MF bus time" "2d:palette bus time" "2d:notifier bus time"
        "2d:M2MF increments" "3d:vertex format exception" "3d:vertex method count"
        "2d:Y8 colour key"
        "2d:mirrored stretched image"
        "2d:stretched image at the drivers' steps"
        "2d:DVD across a switch"
        "2d:DVD columns scaled"
        "2d:DVD rows scaled"
        "2d:DVD overlay formats" "2d:DVD negative point" "2d:blit overlap of two pitches"
        "2d:GDI text"
        "2d:NV1 pattern on 16-bit"
        "3d:D3D0 triangle" "3d:D3D0 texel origins" "3d:D3D0 source modes" "3d:D3D staging words"
        "3d:open clip" "3d:NV10 triangle classes" "3d:D3D state across a switch" "3d:D3D Celsius registers" "3d:D3D methods" "3d:STATE3D check" "3d:Celsius state methods" "3d:Celsius warnings ignore the value" "3d:notify in use" "3d:Celsius warning report" "3d:Celsius draws without state" "3d:held across methods" "3d:held across scaled images" "3d:held across texture from CPU"
        "3d:held across surfaces" "3d:held across images" "3d:held across lines and triangles" "3d:held across M2MF"
        "3d:held DMA textures" "3d:DMA texture cache" "3d:texture map" "3d:busy time" "3d:Celsius logic op" "3d:Celsius spot methods" "3d:Celsius line width"
        "3d:DMA texture bus time" "3d:vertex array bus time"
        "display:extended timing" "display:start and offset" "display:long horizontal blank"
        "display:planar banks" "display:cursor address" "display:32-bit cursor" "display:inverting cursor"
        "display:double-scanned cursor" "display:attribute state"
        "display:general control" "display:direct palette" "display:DPMS" "display:screen-off width"
        "display:PCRTC GPIO" "display:DAC power-down"
        "display:VGA depth"
        "display:extended pel panning" "display:extended linear" "display:extended byte panning"
        "display:half dot clock" "display:PLL lock" "display:interlace"
        "display:CRTC lock" "display:PRMVGA" "display:window tiles" "display:tiled byte panning" "display:CURSYNC" "display:raster position" "display:crystal strap")
    foreach(entry IN LISTS nv10_tests)
        string(FIND "${entry}" ":" colon)
        string(SUBSTRING "${entry}" 0 ${colon} group)
        math(EXPR colon "${colon} + 1")
        string(SUBSTRING "${entry}" ${colon} -1 name)
        string(REGEX REPLACE "[^A-Za-z0-9]+" "_" id "${name}")
        add_test(NAME NV10.${group}.${id} COMMAND nv4_tests geforce256 ${group} "${name}")
        set_tests_properties(NV10.${group}.${id} PROPERTIES ENVIRONMENT "NV15_GFX3D=software")
    endforeach()
    # Those that hold on ASUS's GeForce2 GTS (NV15), the same way.
    set(nv15_tests
        "display:extended timing" "display:start and offset" "display:long horizontal blank"
        "display:planar banks" "display:inverting cursor" "display:double-scanned cursor" "display:PLL lock"
        "display:interlace" "display:attribute state" "display:CRTC lock" "display:PCRTC GPIO" "display:DAC power-down"
        "display:PRMVGA" "display:window tiles" "display:tiled byte panning" "display:CURSYNC" "display:raster position" "display:crystal strap"
        "2d:patched surface" "2d:line state across a switch" "2d:image cursor across a switch"
        "2d:bitmap across a switch" "2d:GDI bitmap sizes" "2d:blit points across a switch"
        "2d:stretched image across a switch"
        "2d:scaled image across a switch" "2d:indexed image across a switch" "2d:mesh across a switch"
        "2d:image progress registers" "2d:object clip registers" "2d:GDI COLOR0"
        "2d:XY vertex statuses" "2d:XY image sizes" "2d:XY clip statuses" "2d:XY data words" "2d:bitmap data word" "2d:trapped method" "2d:volatile reset"
        "card:software interrupt" "card:interrupt line" "card:PRAMIN write protect" "card:VGA window onto RAMIN" "card:bus timing" "card:bus wait" "card:PGRAPH DEBUG" "card:power state" "2d:FIFO access at reset"
        "card:PBUS and PMEDIA interrupts" "card:PFB registers" "card:PGRAPH state registers"
        "card:straps override" "card:subsystem alias" "card:PMC engine reset" "card:VGA enable" "card:FIFO stage" "card:kept registers"
        "pfifo:timeslice FLIP_WAIT" "pfifo:timeslice one channel" "pfifo:pushbuffer bus time"
        "pfifo:pushbuffer bus shared" "pfifo:manual switch DMA_CTL" "pfifo:RAMRO runout" "pfifo:CACHE0 replay"
        "2d:M2MF bus time" "2d:palette bus time" "2d:notifier bus time"
        "2d:NV1 pattern (class 18)" "2d:NV3 GDI (class 4B)" "2d:NV3 surfaces (58h to 5Bh)" "2d:NV3 surface format"
        "2d:context notifier binds" "2d:wrong-class binds" "2d:invalid methods" "2d:notify errors" "2d:notify without object" "2d:pattern R5G5B5 colours" "2d:context object formats" "2d:data check forced failure" "2d:trapped data high" "2d:format methods" "2d:draws without state" "2d:surface methods" "2d:operation values" "3d:3D surface clip" "2d:rectangle slots" "2d:past the limit" "3d:NV10 triangle classes" "3d:D3D state across a switch" "3d:D3D Celsius registers" "3d:D3D staging words" "3d:D3D methods" "3d:STATE3D check" "3d:Celsius state methods" "3d:Celsius warnings ignore the value" "3d:notify in use" "3d:Celsius warning report" "3d:Celsius draws without state" "2d:beta1 class (12h)" "2d:class 0" "2d:hardware class lists" "2d:NV5 images" "2d:alternative class IDs" "2d:WAIT_FOR_IDLE" "2d:NV3 GDI binds" "2d:NV1 solid classes" "2d:NV1 blit" "2d:NV1 IFC" "2d:NV1 SIFC" "2d:NV1 SIFM" "2d:GDI fonts" "2d:15-bit images" "2d:solid color formats" "2d:image surface formats" "2d:blit surface formats" "2d:swizzled destinations" "2d:SIFM values" "2d:blend operations" "2d:methods never wait" "2d:flip values" "2d:DVD subpicture" "2d:DVD methods" "2d:M2MF methods" "2d:scaled image (class 63)" "2d:drawing takes no time" "2d:solid shape forms" "3d:vertex format exception" "3d:vertex method count"
        "2d:M2MF increments"
        "2d:Y8 colour key"
        "2d:mirrored stretched image"
        "2d:stretched image at the drivers' steps"
        "2d:DVD across a switch"
        "2d:DVD columns scaled"
        "2d:DVD rows scaled"
        "2d:DVD overlay formats" "2d:DVD negative point" "2d:blit overlap of two pitches"
        "2d:GDI text"
        "2d:NV1 pattern on 16-bit"
        "2d:flip at vblank"
        "3d:Celsius 96h logic op" "3d:Celsius spot methods" "3d:Celsius line width" "3d:DMA texture bus time" "3d:vertex array bus time")
    foreach(entry IN LISTS nv15_tests)
        string(FIND "${entry}" ":" colon)
        string(SUBSTRING "${entry}" 0 ${colon} group)
        math(EXPR colon "${colon} + 1")
        string(SUBSTRING "${entry}" ${colon} -1 name)
        string(REGEX REPLACE "[^A-Za-z0-9]+" "_" id "${name}")
        add_test(NAME NV15.${group}.${id} COMMAND nv4_tests geforce2 ${group} "${name}")
        set_tests_properties(NV15.${group}.${id} PROPERTIES ENVIRONMENT "NV15_GFX3D=software")
    endforeach()
endif()
