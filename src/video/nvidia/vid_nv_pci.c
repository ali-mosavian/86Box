/*
 * 86Box NVIDIA NV4 to NV15 PCI configuration and PBUS.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

uint8_t
nv_pci_read(int func, int addr, int len, void *priv)
{
    nv_t *d = priv;
    if (func)
        return 0xff;
    return d->pci[addr];
}

/* PBUS mirrors PCI configuration space at MMIO 1800h; NV4 mirrors the header
   and the ROM shadow control. NVIDIA's drivers write COMMAND, the ROM BAR and
   ROM_SHADOW_ENABLE only through the mirror. */
static int
nv4_pbus_pci_mirror(const nv_t *d, uint32_t addr)
{
    const uint32_t offset = addr - NV4_PBUS_PCI_MIRROR;
    return offset < d->chip->pbus_mirror_size || offset == NV4_PCI_ROM_SHADOW;
}

uint32_t
nv_pbus_read(nv_t *d, uint32_t addr, int completes)
{
    if (nv4_pbus_pci_mirror(d, addr)) {
        uint32_t data = 0;
        for (unsigned i = 0; i < 4; i++)
            data |= (uint32_t) nv_pci_read(0, addr - NV4_PBUS_PCI_MIRROR + i, 1, d) << (i * 8);
        return data;
    }
    if (addr - NV4_PBUS_POST_BASE < NV4_PBUS_POST_COUNT * 4)
        return d->pbus_post[(addr - NV4_PBUS_POST_BASE) >> 2];
    return 0;
}

void
nv_pbus_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (nv4_pbus_pci_mirror(d, addr)) {
        for (unsigned i = 0; i < 4; i++)
            nv_pci_write(0, addr - NV4_PBUS_PCI_MIRROR + i, 1, value >> (i * 8), d);
        return;
    }
    if (addr - NV4_PBUS_POST_BASE < NV4_PBUS_POST_COUNT * 4)
        d->pbus_post[(addr - NV4_PBUS_POST_BASE) >> 2] = value;
}

void
nv_pci_write(int func, int addr, int len, uint8_t value, void *priv)
{
    nv_t *d = priv;
    if (func)
        return;
    if (d->chip->pci_capabilities && addr >= NV10_PCI_AGP_COMMAND && addr < NV10_PCI_AGP_COMMAND + 4) {
        static const uint8_t mask[] = { 0x17, 1, 0, 0xff };
        d->pci[addr] = value & mask[addr - NV10_PCI_AGP_COMMAND];
        return;
    }
    switch (addr) {
        case 0x04: value &= 0x07; break;
        case 0x13: d->bar[0] = (uint32_t) value << 24; break;
        case 0x17:
            value &= (uint8_t) (~(d->chip->bar1_size - 1u) >> 24);
            d->bar[1] = (uint32_t) value << 24;
            break;
        case 0x30: value &= 1; break;
        case 0x31: value &= (uint8_t) (~(d->chip->rom_size - 1u) >> 8); break;
        case NV4_PCI_ROM_SHADOW: value &= 1; break;
        case NV10_PCI_PM_CONTROL:
            if (!d->chip->pci_capabilities || ((value & 3) != 0 && (value & 3) != 3))
                return;
            value &= 3;
            break;
        case 0x0c:
        case 0x0d:
        case 0x32:
        case 0x33:
        case 0x3c:
            break;
        default: return;
    }
    d->pci[addr] = value;
    nv_device_update_mappings(d);
}

const nv_register_block_t nv_pbus_registers = { 0x001000, 0x001fff, nv_pbus_read, nv_pbus_write };
