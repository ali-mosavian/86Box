/*
 * 86Box NVIDIA GeForce2 GTS (NV15).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include "vid_nv.h"

#define NV15_ROM "roms/video/nvidia/nv15/asus-v7700-tvr.rom"

static const nv_chip_t nv15_chip = {
    .rom                 = NV15_ROM,
    .rom_size            = 0x10000,
    .vram_size           = 0x2000000,
    .bar1_size           = 0x8000000,
    .pci_device          = 0x0150,
    .pci_revision        = 0xa3,
    .secondary_ddc       = 1,
    .pmc_boot            = 0x015000a3,
    .pfb_boot            = 0x1c,
    .surface_offset_mask = 0x07fffff0,
    .chipset             = 0x15,
};

static void *
nv15_init(const device_t *info)
{
    return nv_device_init(info, &nv15_chip);
}

static int
nv15_available(void)
{
    return rom_present(NV15_ROM);
}

const device_t nv15_asus_v7700_tvr_device = {
    .name          = "ASUS AGP-V7700/32M TVR (GeForce2 GTS)",
    .internal_name = "nv15_asus_v7700_tvr",
    .flags         = DEVICE_AGP,
    .init          = nv15_init,
    .close         = nv_device_close,
    .available     = nv15_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
