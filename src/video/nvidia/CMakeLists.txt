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

# NVIDIA RIVA 128 to GeForce2 (NV3 to NV15)
add_library(nvidia OBJECT
    vid_nv_device.c
    vid_nv_bus.c
    vid_nv3.c
    vid_nv3_prm.c
    vid_nv3_pfifo.c
    vid_nv3_classes.c
    vid_nv3_pgraph.c
    vid_nv4.c
    vid_nv5.c
    vid_nv10.c
    vid_nv15.c
    vid_nv_mmio.c
    vid_nv_pci.c
    vid_nv_pmc.c
    vid_nv_ptimer.c
    vid_nv_pfb.c
    vid_nv_pmedia.c
    vid_nv_vga.c
    vid_nv_pcrtc.c
    vid_nv_pramdac.c
    vid_nv_cursor.c
    vid_nv_pvideo.c
    vid_nv4_pvideo.c
    vid_nv_pfifo.c
    vid_nv_runout.c
    vid_nv_ramht.c
    vid_nv_held.c
    vid_nv_bind.c
    vid_nv_dma.c
    vid_nv_pgraph.c
    vid_nv_methods.c
    vid_nv_ctx.c
    vid_nv_surface.c
    vid_nv_2d.c
    vid_nv_xy.c
    vid_nv_shape.c
    vid_nv_gdi.c
    vid_nv_image.c
    vid_nv_blit.c
    vid_nv_tfc.c
    vid_nv_scaled.c
    vid_nv_m2mf.c
    vid_nv_dvd.c
    vid_nv_target.c
    vid_nv_d3d.c
    vid_nv_celsius.c
    vid_nv_celsius_xf.c
    vid_nv_gfx3d.c
    vid_nv_combiner.c
    vid_nv_trace.c
)

if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    # The vertex pipeline computes each vertex in the order of its float operations, never fused.
    set_source_files_properties(vid_nv_celsius_xf.c PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()

target_link_libraries(86Box nvidia)
