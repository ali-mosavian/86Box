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

# ATI mach64 GX to 3D RAGE PRO, the blocks it shares with the RAGE 128 below
add_library(ati OBJECT
    vid_ati_2d.c
    vid_ati_bm.c
    vid_ati_clock.c
    vid_ati_crtc.c
    vid_ati_pm4.c
    vid_ati_frame.c
    vid_ati_palette.c
    vid_ati_cursor.c
    vid_ati_i2c.c
    vid_ati_i2c_master.c
    vid_ati_idct.c
    vid_ati_mpeg.c
    vid_ati_lane.c
    vid_ati_ov0.c
    vid_ati_subpic.c
    vid_ati_stage.c
    vid_ati_pci.c
    vid_ati_regs.c
    vid_ati_timeline.c
    vid_ati_trace.c
    vid_ati_vga.c
    vid_ati_vram.c
    vid_ati_mach64_device.c
    vid_ati_mach64gx.c
    vid_ati_mach64ct.c
    vid_ati_mach64vt.c
    vid_ati_rage.c
    vid_ati_ragepro.c
    vid_ati_ragexl.c
    vid_ati_ragelt.c
    vid_ati_mach64_pll.c
    vid_ati_mach64_cursor.c
    vid_ati_mach64_pci.c
    vid_ati_mach64_vga.c
    vid_ati_mach64_lcd.c
    vid_ati_mach64_crtc.c
    vid_ati_mach64_gpio.c
    vid_ati_mach64_regs.c
    vid_ati_mach64_io.c
    vid_ati_mach64_mem.c
    vid_ati_mach64_2d.c
    vid_ati_mach64_2d_blit.c
    vid_ati_mach64_fifo.c
    vid_ati_mach64_overlay.c
    vid_ati_mach64_3d.c
    vid_ati_mach64_scaler.c
    vid_ati_mach64_gfx3d.c
    vid_ati_mach64_ragepro.c
    vid_ati_mach64_i2c.c
    vid_ati_mach64_bm.c
    vid_ati_mach64_idct.c
)

target_link_libraries(86Box ati)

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
    vid_ati_rage128_gfx3d.c
    vid_ati_rage128_maxx.c
)

# ATI Radeon R100 family
add_library(radeon OBJECT
    vid_ati_radeon.c
    vid_ati_radeon_2d.c
    vid_ati_radeon_3d.c
    vid_ati_radeon_clock.c
    vid_ati_radeon_combine.c
    vid_ati_radeon_cp.c
    vid_ati_radeon_display.c
    vid_ati_radeon_ov0.c
    vid_ati_radeon_engine.c
    vid_ati_radeon_fifo.c
    vid_ati_radeon_dma.c
    vid_ati_radeon_gart.c
    vid_ati_radeon_gfx3d.c
    vid_ati_radeon_gpio.c
    vid_ati_radeon_i2c.c
    vid_ati_radeon_irq.c
    vid_ati_radeon_mc.c
    vid_ati_radeon_mpeg.c
    vid_ati_radeon_surface.c
    vid_ati_radeon_tcl.c
    vid_ati_radeon_tcl_color.c
    vid_ati_radeon_tcl_tex.c
)

target_link_libraries(86Box radeon)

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

target_link_libraries(86Box rage128)
