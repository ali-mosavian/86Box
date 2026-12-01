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
