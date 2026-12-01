/*
 * 86Box NVIDIA GeForce 256 (NV10).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include "vid_nv.h"

#define NV10_ROM "roms/video/nvidia/nv10/asus-v6600-sdram.rom"

/* NV10 classes. */
static const nv_class_t *const nv10_classes[] = {
    &nv_ctx_clip_class,
    &nv_dvd_class,
    &nv_m2mf_class,
    &nv_surface_2d_class,
    &nv_ctx_rop_class,
    &nv_ctx_pattern_class,
    &nv10_gdi_class,
    &nv_surface_swizzled_class,
    &nv_surface_3d_class,
    &nv_d3d5_class,
    &nv_d3d6_class,
    &nv10_celsius_class,
    &nv_ctx_chroma_class,
    &nv10_line_class,
    &nv10_triangle_class,
    &nv10_rect_class,
    &nv10_blit_class,
    &nv_iifc_class,
    &nv10_ifc_class,
    &nv10_surface_2d_class,
    &nv10_iifc64_class,
    &nv10_ifc65_class,
    &nv10_sifc66_class,
    &nv_ctx_beta4_class,
    &nv_sifc76_class,
    &nv_sifm_class,
    &nv10_tfc_class,
    &nv10_dvd_class,
    &nv10_sifm89_class,
    &nv10_ifc8a_class,
    &nv10_surface_3d_class,
    NULL
};

static const nv_chip_t nv10_chip = {
    .rom                 = NV10_ROM,
    .rom_size            = 0x10000,
    .vram_size           = 0x2000000,
    .bar1_size           = 0x8000000,
    .pci_device          = 0x0100,
    .pci_revision        = 0x10,
    .secondary_ddc       = 1,
    .pmc_boot            = 0x01000010,
    .pfb_boot            = 0x1c,
    .surface_offset_mask = 0x07fffff0,
    .chipset             = 0x10,
    .classes             = nv10_classes,

    /* PFIFO */
    .fifo_channels        = 32,
    .fifo_vram_pushbuffer = 1,
    .fifo_reference       = 1,
    .fifo_non_increasing  = 1,
    .fifo_dma_ctl_valid   = 1,
    .fifo_error_status    = 1,
    .fifo_timeslices      = 1,
    .fifo_restore_full    = 1,
    .fifo_ramfc_mask      = 0x1fc,
};

static void *
nv10_init(const device_t *info)
{
    return nv_device_init(info, &nv10_chip);
}

static int
nv10_available(void)
{
    return rom_present(NV10_ROM);
}

const device_t nv10_asus_v6600_device = {
    .name          = "ASUS AGP-V6600 SDRAM (GeForce 256)",
    .internal_name = "nv10_asus_v6600",
    .flags         = DEVICE_AGP,
    .init          = nv10_init,
    .close         = nv_device_close,
    .available     = nv10_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
