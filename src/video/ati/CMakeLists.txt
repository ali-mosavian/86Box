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

# ATI mach64 GX to 3D RAGE PRO
add_library(ati OBJECT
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
    vid_ati_mach64_timing.c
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
