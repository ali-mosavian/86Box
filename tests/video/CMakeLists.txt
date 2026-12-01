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

    set(GFX3D_REGISTER_COMBINER ../../src/video/gfx3d_cpp/gfx3d_register_combiner.cpp)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        set_source_files_properties(${GFX3D_REGISTER_COMBINER} PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    endif()
    set(GFX3D_TEST_SOURCES
        ${GFX3D_REGISTER_COMBINER}
        ../../src/video/gfx3d_cpp/gfx3d_raster.cpp
        ../../src/video/gfx3d_cpp/gfx3d_renderer.cpp
        ../../src/video/gfx3d_cpp/gfx3d_texture.cpp
        ../../src/video/gfx3d_cpp/gfx3d_opengl.cpp
    )

    add_executable(gfx3d_combiner_tests gfx3d_combiner_test.cpp
        ../../src/video/gfx3d_cpp/gfx3d_raster.cpp ../../src/video/gfx3d_cpp/gfx3d_texture.cpp
        ${GFX3D_REGISTER_COMBINER})
    target_include_directories(gfx3d_combiner_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
    add_test(NAME Gfx3D.Combiner COMMAND gfx3d_combiner_tests)

    find_package(Threads REQUIRED)
    add_executable(nv_combiner_tests vid_nv_combiner_test.c ../../src/video/nvidia/vid_nv_combiner.c
        ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv_combiner_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
    target_link_libraries(nv_combiner_tests PRIVATE Threads::Threads gfx3d)
    add_test(NAME NV10.Combiner COMMAND nv_combiner_tests)

    add_executable(nv_celsius_xf_tests vid_nv_celsius_xf_test.c ../../src/video/nvidia/vid_nv_celsius_xf.c)
    if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
        set_source_files_properties(../../src/video/nvidia/vid_nv_celsius_xf.c PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    endif()
    target_include_directories(nv_celsius_xf_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/include)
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

    # Skips itself where no OpenGL context can be made.
    add_executable(gfx3d_opengl_tests gfx3d_opengl_test.cpp ${GFX3D_TEST_SOURCES})
    target_include_directories(gfx3d_opengl_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include
        ${PROJECT_BINARY_DIR}/src/include
    )
    if(APPLE)
        find_library(GFX3D_OPENGL_FRAMEWORK OpenGL REQUIRED)
        target_sources(gfx3d_opengl_tests PRIVATE ../../src/video/gfx3d_cpp/gfx3d_gl_cgl.cpp)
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
    # The RIVA 128 at register level, through the rig: NV3.Core.* on the NV3 card core, NV3.* on the NVIDIA device
    # with the NV3 descriptor, each test naming the device's pending ones.
    add_library(nv3_rig OBJECT vid_nv3_rig_card.c
        ../../src/video/nv3/nv3_card_api.cpp
        ../../src/video/nv3/nv3_card.cpp
        ../../src/video/nv3/nv3_pfifo.cpp
        ../../src/video/nv3/nv3_pgraph.cpp
        ../../src/video/nv3/nv3_pgraph_2d.cpp
        ../../src/video/nv3/nv3_pgraph_d3d.cpp
        ../../src/video/nv3/nv3_ramdac.cpp
        ${GFX3D_TEST_SOURCES})
    target_include_directories(nv3_rig PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)

    add_executable(nv3_tests vid_nv3_test.c $<TARGET_OBJECTS:nv3_rig>)
    add_executable(nv3_vectors_tests vid_nv3_vectors_test.c $<TARGET_OBJECTS:nv3_rig>)
    foreach(group Card Ramdac Pfifo Pgraph D3D0)
        string(TOLOWER ${group} name)
        add_test(NAME NV3.Core.${group} COMMAND nv3_tests ${name})
    endforeach()
    add_test(NAME NV3.Core.Vectors2D COMMAND nv3_vectors_tests)
    add_test(NAME NV3.Core.VectorsD3D0 COMMAND nv3_vectors_tests d3d0)

    add_executable(nv3_device_tests vid_nv3_test.c vid_nv3_rig_device.c vid_nv_device_stubs.c
        $<TARGET_OBJECTS:nvidia> ../../src/thread.cpp gfx3d/gfx3d_test_host.c)
    target_include_directories(nv3_device_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/include ${PROJECT_BINARY_DIR}/src/include)
    target_link_libraries(nv3_device_tests PRIVATE Threads::Threads gfx3d)
    # The class methods; the cursor's XOR and colour widening, which gfx3d's cursor gains.
    set(NV3_PENDING_RAMDAC "cursor")
    set(NV3_PENDING_PFIFO "free count while held,unknown handle,DMA pusher,CACHE0 recovery")
    set(NV3_PENDING_PGRAPH "ROP truth tables,rect fill,user clip,LIN leaves its last pixel,blit,RGB555 overlapping copy,\
invalid method traps,notify,timed fill holds the FIFO,alarm during work,reset cancels work,notifier pages,\
M2MF readback,M2MF upload,M2MF limit fault,channel switch keeps the method,dither into 15 bits,beta blend,\
chroma keys the result,context high bit,32 bpp keeps 10 bits")
    set(NV3_PENDING_D3D0 "timed triangle,triangle,triangle reaches BAR1,vblank scanout,fog byte,Morton texels,\
texture DMA pages,texel origin,coordinates weighted once,texture times vertex alpha,XRGB vertex,source alpha one,\
screen depth,RGB555 blit keeps the triangle,system notifier keeps the triangle,raster state keeps the triangle,\
solid fills keep the triangle")
    foreach(group Card Ramdac Pfifo Pgraph D3D0)
        string(TOLOWER ${group} name)
        string(TOUPPER ${group} upper)
        if(DEFINED NV3_PENDING_${upper})
            add_test(NAME NV3.${group} COMMAND nv3_device_tests ${name} --pending "${NV3_PENDING_${upper}}")
        else()
            add_test(NAME NV3.${group} COMMAND nv3_device_tests ${name})
        endif()
    endforeach()
    set_tests_properties(NV3.Card NV3.Ramdac NV3.Pfifo NV3.Pgraph NV3.D3D0 PROPERTIES ENVIRONMENT "NV15_GFX3D=software")
endif()
