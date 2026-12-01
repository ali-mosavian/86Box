/*
 * 86Box NVIDIA RIVA TNT (NV4).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include "vid_nv.h"

#define NV4_ROM "roms/video/nvidia/nv4/creative-tnt-agp.rom"

/* NV4 BAR0 engines, which NV5 shares. */
const nv_register_block_t *const nv4_bar0[] = {
    &nv_pmc_registers,
    &nv_pbus_registers,
    &nv_pfifo_registers,
    &nv_ptimer_registers,
    &nv_pfb_registers,
    &nv_pextdev_registers,
    &nv_pgraph_registers,
    &nv_pcrtc_registers,
    &nv_pramdac_registers,
    &nv_ramin_registers,
    &nv_pfifo_user_registers,
    NULL
};

/* NV4 classes, which NV5 shares. */
const nv_class_t *const nv4_classes[] = {
    &nv_ctx_clip_class,
    &nv_dvd_class,
    &nv_m2mf_class,
    &nv_surface_2d_class,
    &nv_ctx_rop_class,
    &nv_ctx_pattern_class,
    &nv4_gdi_class,
    &nv_surface_swizzled_class,
    &nv_surface_3d_class,
    &nv_d3d5_class,
    &nv_d3d6_class,
    &nv_ctx_chroma_class,
    &nv4_line_class,
    &nv4_triangle_class,
    &nv4_rect_class,
    &nv4_blit_class,
    &nv_iifc_class,
    &nv4_ifc_class,
    &nv_ctx_beta4_class,
    &nv_sifc76_class,
    &nv_sifm_class,
    /* NV10 classes that NV4 takes in part today; each definition says how. */
    &nv10_surface_2d_class,
    &nv4_iifc64_class,
    &nv4_ifc65_class,
    &nv4_sifc66_class,
    &nv4_tfc_class,
    &nv4_sifm89_class,
    NULL
};

static const nv_chip_t nv4_chip = {
    .id                  = 4,
    .pci_device          = 0x0020,
    .pci_revision        = 0x04,
    .pmc_boot            = 0x00044000,
    .pfb_boot            = 0x17,
    .rom                 = NV4_ROM,
    .rom_size            = 0x8000,
    .vram_size           = 0x1000000,
    .bar1_size           = 0x1000000,
    .surface_offset_mask = 0x00fffff0,
    .secondary_ddc       = 0,
    .gpu_lane            = NV_GPU_LANE_NONE,
    .classes             = nv4_classes,
    .bar0                = nv4_bar0,

    /* Bus, master control and memory */
    .pci_capabilities = 0,
    .pbus_mirror_size = 0x40,
    .pmc_resets       = 0,
    .pfb_cstatus      = 0,
    .pfb_refctrl      = 0,

    /* Display */
    .pcrtc_config_mask = 5,
    .pramdac_general   = 0,
    .flat_panel        = 0,
    .cursor            = 0,
    .cursor_argb       = 0,
    .pvideo            = 0,

    /* PFIFO */
    .fifo_channels        = 16,
    .fifo_vram_pushbuffer = 0,
    .fifo_reference       = 0,
    .fifo_non_increasing  = 0,
    .fifo_dma_ctl_valid   = 0,
    .fifo_error_status    = 0,
    .fifo_timeslices      = 0,
    .fifo_restore_full    = 0,
    .fifo_ramfc_mask      = 0x1fe,

    /* PGRAPH */
    .graph_ctx_words             = 4,
    .graph_ctx_class_mask        = 0x0303f0ff,
    .graph_current_object        = 0,
    .graph_ctx_control           = 0x170,
    .graph_ctx_user              = 0x174,
    .graph_ctx_current           = 0x160,
    .graph_ctx_cache             = 0x180,
    .graph_saved_words           = 0,
    .graph_trap_channel_shift    = 24,
    .graph_trap_subchannel_shift = 13,
    .graph_status                = 0x70c,
    .graph_notify_mask           = 0x00110101,
    .graph_intr_mask             = 0x00011311,
    .graph_dma_pitch             = 0x760,
    .graph_color_registers       = 0,
    .graph_busy                  = 0,
    .graph_fifo_stage            = 0,
    .graph_flip                  = 0,
    .graph_surface_type_mask     = 3,
    .graph_surface_pitch_mask    = 0x1ff0,
    .graph_surface2d_bound       = 0x01000000,
    .graph_m2mf_fault_notify     = 0,
    .graph_2d_formats            = 0,
    .graph_2d_rop3               = 0,
    .tiling                      = 0,
    .celsius                     = 0,
    .celsius_blend_mask          = 0,
};

static void *
nv4_init(const device_t *info)
{
    return nv_device_init(info, &nv4_chip);
}

static int
nv4_available(void)
{
    return rom_present(NV4_ROM);
}

const device_t nv4_creative_tnt_device = {
    .name          = "Creative Graphics Blaster RIVA TNT (CT6710)",
    .internal_name = "nv4_creative_tnt",
    .flags         = DEVICE_AGP,
    .init          = nv4_init,
    .close         = nv_device_close,
    .available     = nv4_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
