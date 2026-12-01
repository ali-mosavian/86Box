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
    .rom                 = NV5_ROM,
    .rom_size            = 0x10000,
    .vram_size           = 0x2000000,
    .bar1_size           = 0x2000000,
    .pci_device          = 0x0029,
    .pci_revision        = 0x11,
    .secondary_ddc       = 1,
    .pmc_boot            = 0x00114000,
    .pfb_boot            = 0x14,
    .surface_offset_mask = 0x01fffff0,
    .chipset             = 5,
    .classes             = nv4_classes,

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
