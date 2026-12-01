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
    .rom                 = NV4_ROM,
    .rom_size            = 0x8000,
    .vram_size           = 0x1000000,
    .bar1_size           = 0x1000000,
    .pci_device          = 0x0020,
    .pci_revision        = 0x04,
    .secondary_ddc       = 0,
    .pmc_boot            = 0x00044000,
    .pfb_boot            = 0x17,
    .surface_offset_mask = 0x00fffff0,
    .chipset             = 4,
    .classes             = nv4_classes,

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
