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
# Authors: David Hrdlička, <hrdlickadavid@outlook.com>
#
#          Copyright 2020-2021 David Hrdlička.
#          Copyright 2025 starfrost
#

add_library(vid OBJECT

    # Video Core
    agpgart.c
    video.c
    vid_table.c
    vid_video_input.c
    vid_video_input_native.c
    vid_bt848.c
    vid_capture.c
    vid_philips_tuner.c
    vid_tv_station.c
    vid_tv_i2c.c
    vid_vpx3225d.c
    vid_vpx3225d_i2c.c
    vid_msp3405d.c
    vid_msp3405d_i2c.c

    # PowerVR PCX1/PCX2 add-on
    vid_powervr_pcx.c
    vid_powervr_pcx_render.c

    # RAMDAC (Should this be its own library?)
    ramdac/vid_ramdac_ati68860.c
    ramdac/vid_ramdac_ati68875.c 
    ramdac/vid_ramdac_att20c49x.c
    ramdac/vid_ramdac_att2xc498.c
    ramdac/vid_ramdac_bt473.c
    ramdac/vid_ramdac_bt48x.c 
    ramdac/vid_ramdac_bt481.c 
    ramdac/vid_ramdac_ibm_rgb528.c
    ramdac/vid_ramdac_mu9c1880.c
    ramdac/vid_ramdac_sc1148x.c 
    ramdac/vid_ramdac_sc1502x.c 
    ramdac/vid_ramdac_sdac.c 
    ramdac/vid_ramdac_stg1702.c 
    ramdac/vid_ramdac_tkd8001.c 
    ramdac/vid_ramdac_tvp3026.c 

    # Clock generator chips 
    clockgen/vid_clockgen_av9194.c 
    clockgen/vid_clockgen_ch9201.c
    clockgen/vid_clockgen_ch9204.c 
    clockgen/vid_clockgen_icd2042.c
    clockgen/vid_clockgen_icd2047.c
    clockgen/vid_clockgen_icd2061.c
    clockgen/vid_clockgen_ics1494.c 
    clockgen/vid_clockgen_ics2494.c 
    clockgen/vid_clockgen_ics2595.c
    clockgen/vid_clockgen_ics90c64a.c

    # DDC / monitor identification stuff
    vid_ddc.c
    vid_ddc_edid_custom.c

    # CARDS start here

    # CGA / Super CGA
    vid_cga.c
    vid_cga_comp.c
    vid_cga_compaq.c 
    vid_cga_compaq_plasma.c
    vid_cga_colorplus.c
    vid_cga_ncr.c
    vid_cga_olivetti.c
    vid_cga_quadcolor.c
    vid_cga_toshiba_t1000.c
    vid_cga_toshiba_t3100e.c
    vid_cga_v6355.c

    # IBM PC Convertible LCD display
    vid_ibm5140.c

    # PCjr/PC JX/Tandy
    vid_pcjr.c
    vid_pcjr_comp.c
    vid_pcjx.c
    vid_tandy1k.c
    vid_tandy2k.c
    vid_tandy_vis.c

    # Hercules
    vid_mda.c
    vid_hercules.c
    vid_hercules_plus.c
    vid_hercules_incolor.c

    # Other early CGA-era cards
    vid_3270pc.c
    vid_genius.c
    vid_sigma.c
    vid_vaxmate.c

    # PGC / IM1024 / WY700 high-resolution
    vid_pgc.c
    vid_im1024.c
    # NEC PC-9801 dual GDC / GRCG / EGC
    vid_upd7220.c
    vid_pc98_core.c
    vid_pc98.c
    vid_wy700.c

    # EGA
    vid_ega.c
    vid_ega_render.c
    vid_jega.c

    # (Real IBM) VGA 
    vid_vga.c
    vid_mcga.c

    # Hercules Graphics Station GB1024 (TMS34010 + 82706 VGA)
    vid_gb1024.c

    # Super VGA core
    vid_svga.c
    vid_svga_render.c

    # IBM PS/2 plasma display
    vid_ibm_plasma.c

    # 8514/A, XGA and derivatives
    vid_8514a.c
    vid_xga.c
    vid_ps55da2.c

    # ATI Technologies
    vid_ati_eeprom.c
    vid_ati18800.c
    vid_ati28800.c
    vid_ati_mach8.c

    # Chips & Technologies
    vid_chips_45x.c
    vid_chips_69000.c

    # Cirrus Logic
    vid_cl54xx.c

    # Compaq QVision
    vid_compaq_qvision.c

    # Tseng Labs
    vid_et3000.c
    vid_et4000.c
    vid_et4000w32.c

    # Headland
    vid_ht216.c
    vid_oak_oti.c

    # Paradise
    vid_paradise.c
    vid_wd90c31.c
    vid_wd90c33.c
    vid_rtg310x.c
    vid_f82c425.c
    vid_ti_cf62011.c

    # Trident
    vid_tvga.c 
    vid_tgui9440.c

    # S3 Graphics
    vid_s3.c 
    vid_s3_virge.c
    vid_s3_scenic_mx2.c
    vid_s3_savage.c
    vid_s3_savage_engine.c
    vid_s3_savage_3d.c
    vid_s3_savage_legacy.c

    # Weitek
    vid_p9100.c

    # Texas Instruments TMS34010 (TIGA)
    vid_tms34010.c
    vid_tms34010_ops.c

    # SiS
    vid_sis6306.c

    # Matrox
    vid_mga.c
    vid_mga_athena.c

    # NVidia (pending)
    nv/nv_rivatimer.c

    # Generic
    vid_bochs_vbe.c
    vid_cyrix_gxm.c
    vid_hd44780.c
)

if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    target_include_directories(vid PRIVATE /usr/local/include)
endif()

if(G100)
    target_compile_definitions(vid PRIVATE USE_G100)
endif()

# PowerVR PCX: chip, revision, interrupt-ack, render-time and debug settings
# for testing against hardware; ordinary builds use the measured m3D values.
if(POWERVR_PCX_DEV)
    target_compile_definitions(vid PRIVATE USE_POWERVR_PCX_DEV)
endif()

if(XL24)
    target_compile_definitions(vid PRIVATE USE_XL24)
endif()

if(RAGE128_MAXX)
    target_compile_definitions(vid PRIVATE USE_RAGE128_MAXX)
endif()

# Triangle pipeline shared by the 3D engines, with its host backends
add_subdirectory(gfx3d)

# ATI
add_subdirectory(ati)

# 3Dfx Voodoo
add_library(voodoo OBJECT
    vid_voodoo.c
    vid_voodoo_banshee.c
    vid_voodoo_banshee_blitter.c
    vid_voodoo_blitter.c
    vid_voodoo_cfg.c
    vid_voodoo_dac.c
    vid_voodoo_display.c
    vid_voodoo_fb.c
    vid_voodoo_fifo.c
    vid_voodoo_gfx3d.c
    vid_voodoo_reg.c
    vid_voodoo_render.c
    vid_voodoo_scanout.c
    vid_voodoo_setup.c
    vid_voodoo_texture.c
    vid_voodoo_timing.c
    vid_voodoo_vin.c
)

if(NOT MSVC AND (ARCH STREQUAL "i386" OR ARCH STREQUAL "x86_64"))
    target_compile_options(voodoo PRIVATE "-msse2")
endif()

# ---------------------------------------------------------------
# Shared Vérité core and experimental PCI cards.
option(RDV2X_FOUNDATION "Compile the shared Rendition Vérité research core" ON)
if(RDV2X_FOUNDATION)
    include(rendition/v2x00/86box_sources.cmake)
    option(RDV2X_REGISTER_RESEARCH_CARDS "Register Rendition Vérité PCI cards" ON)
    if(RDV2X_REGISTER_RESEARCH_CARDS)
        target_compile_definitions(vid PRIVATE RDV2X_RESEARCH_CARD)
        if(QT AND RDV2X_DEBUG_MENU)
            target_compile_definitions(vid PRIVATE RDV2X_DEBUG_MENU)
        endif()
        # Native video has its own CRTC now; the former compatibility-only
        # VGA mux fallback is obsolete. Preserve guest-visible hardware mode.
        option(RDV2X_TRACE_LEGACY_VGA "Trace Vérité legacy VGA BIOS port programming" OFF)
        if(RDV2X_TRACE_LEGACY_VGA)
            target_compile_definitions(vid PRIVATE RDV86_TRACE_LEGACY_VGA)
        endif()
    endif()
endif()

# NVIDIA RIVA 128 to GeForce2
add_subdirectory(nvidia)
