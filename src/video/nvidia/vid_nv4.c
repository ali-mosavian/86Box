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
