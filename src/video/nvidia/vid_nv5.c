/*
 * 86Box NVIDIA RIVA TNT2 (NV5).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include "vid_nv.h"

#define NV5_ROM "roms/video/nvidia/nv5/asus-v3800-ultra.rom"

static const nv_chip_t nv5_chip = {
    .id                  = 5,
    .pci_device          = 0x0029,
    .pci_revision        = 0x11,
    .pmc_boot            = 0x00114000,
    .pfb_boot            = 0x14,
    .rom                 = NV5_ROM,
    .rom_size            = 0x10000,
    .vram_size           = 0x2000000,
    .bar1_size           = 0x2000000,
    .surface_offset_mask = 0x01fffff0,
    .secondary_ddc       = 1,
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
    .fifo_vram_pushbuffer = 1,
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
nv5_init(const device_t *info)
{
    return nv_device_init(info, &nv5_chip);
}

static int
nv5_available(void)
{
    return rom_present(NV5_ROM);
}

const device_t nv5_asus_v3800_ultra_device = {
    .name          = "ASUS AGP-V3800 Ultra Deluxe (RIVA TNT2 Ultra)",
    .internal_name = "nv5_asus_v3800_ultra",
    .flags         = DEVICE_AGP,
    .init          = nv5_init,
    .close         = nv_device_close,
    .available     = nv5_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
