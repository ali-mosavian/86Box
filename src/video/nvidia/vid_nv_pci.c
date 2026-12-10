/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 PCI configuration and PBUS.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <86box/pci.h>
#include "vid_nv.h"

uint8_t
nv_pci_read(int func, int addr, int len, void *priv)
{
    nv_t *d = priv;
    if (func)
        return 0xff;
    const unsigned alias = d->chip->pci_subsystem_alias;
    if (alias && addr >= alias && addr < alias + 4)
        return d->pci[PCI_REG_SUBVEN_ID_L + addr - alias];
    return d->pci[addr];
}

/* PBUS mirrors PCI configuration space at MMIO 1800h; NV4 mirrors the header
   and the ROM shadow control. NVIDIA's drivers write COMMAND, the ROM BAR and
   ROM_SHADOW_ENABLE only through the mirror. */
static int
nv4_pbus_pci_mirror(const nv_t *d, uint32_t addr)
{
    const uint32_t offset = addr - NV4_PBUS_PCI_MIRROR;
    return offset < d->chip->pbus_mirror_size || (d->chip->pci_rom_shadow && offset == NV4_PCI_ROM_SHADOW);
}

int
nv_pbus_pending(const nv_t *d)
{
    return (d->pbus_intr & d->pbus_intr_enable) != 0;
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
    if (d->chip->pbus_intr && addr == NV3_PBUS_INTR)
        return d->pbus_intr;
    if (d->chip->pbus_intr && addr == NV3_PBUS_INTR_ENABLE)
        return d->pbus_intr_enable;
    return nv_kept_read(d, addr);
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
    else if (d->chip->pbus_intr && (addr == NV3_PBUS_INTR || addr == NV3_PBUS_INTR_ENABLE)) {
        if (addr == NV3_PBUS_INTR)
            d->pbus_intr &= ~value;
        else
            d->pbus_intr_enable = value & d->chip->pbus_intr;
        nv_pmc_update_irq(d);
    } else
        nv_kept_write(d, addr, value);
}

/* The capability list: PM at 60h, then AGP at 44h, each when the chip has it. */
void
nv_pci_capabilities(nv_t *d)
{
    const nv_chip_t *chip = d->chip;
    uint8_t         *next = &d->pci[PCI_REG_CAPS_PTR];

    d->pci[PCI_REG_STATUS_L] = chip->pci_status & 0xff;
    d->pci[PCI_REG_STATUS_H] = chip->pci_status >> 8;
    if (chip->pci_pm) {
        *next                       = NV10_PCI_PM_CAP;
        d->pci[NV10_PCI_PM_CAP]     = 0x01;
        d->pci[NV10_PCI_PM_CAP + 2] = 0x01;
        next                        = &d->pci[NV10_PCI_PM_CAP + 1];
    }
    if (chip->pci_agp_version) {
        *next                        = NV10_PCI_AGP_CAP;
        d->pci[NV10_PCI_AGP_CAP]     = 0x02;
        d->pci[NV10_PCI_AGP_CAP + 2] = chip->pci_agp_version;
        for (unsigned i = 0; i < 4; i++)
            d->pci[NV10_PCI_AGP_CAP + 4 + i] = (uint8_t) (chip->pci_agp_status >> (8 * i));
    }
}

void
nv_pci_write(int func, int addr, int len, uint8_t value, void *priv)
{
    nv_t *d = priv;
    if (func)
        return;
    const unsigned alias = d->chip->pci_subsystem_alias;
    if (alias && addr >= alias && addr < alias + 4) {
        d->pci[PCI_REG_SUBVEN_ID_L + addr - alias] = value;
        return;
    }
    if (d->chip->pci_agp_version && addr >= NV10_PCI_AGP_COMMAND && addr < NV10_PCI_AGP_COMMAND + 4) {
        /* Rates and FW, AGP enable and SBA, RQ_DEPTH. */
        const uint32_t status  = d->chip->pci_agp_status;
        const uint8_t  mask[4] = { status & 0x17, 0x01 | ((status >> 8) & 0x02), 0, 0xff };
        d->pci[addr]           = value & mask[addr - NV10_PCI_AGP_COMMAND];
        return;
    }
    switch (addr) {
        case PCI_REG_COMMAND_L:
            value &= d->chip->pci_command_mask;
            break;
        case PCI_REG_BAR0_BYTE3:
            d->bar[0] = (uint32_t) value << 24;
            break;
        case PCI_REG_BAR1_BYTE3:
            value &= (uint8_t) (~(d->chip->bar1_size - 1u) >> 24);
            d->bar[1] = (uint32_t) value << 24;
            break;
        case PCI_REG_ROM_BAR_BYTE0:
            value &= 1;
            break;
        case PCI_REG_ROM_BAR_BYTE1:
            value &= (uint8_t) (~(d->chip->rom_size - 1u) >> 8);
            break;
        case NV4_PCI_ROM_SHADOW:
            if (!d->chip->pci_rom_shadow)
                return;
            value &= 1;
            break;
        case NV4_PCI_VGA_ENABLE:
            if (!d->chip->pci_vga_enable)
                return;
            value &= 1;
            break;
        case NV10_PCI_PM_CONTROL:
            if (!d->chip->pci_pm || ((value & 3) != 0 && (value & 3) != 3))
                return;
            value &= 3;
            break;
        case PCI_REG_CACHELINE_SIZE:
        case PCI_REG_LATENCY_TIMER:
            if (!d->chip->pci_latency_timer)
                return;
            break;
        case PCI_REG_ROM_BAR_BYTE2:
        case PCI_REG_ROM_BAR_BYTE3:
        case PCI_REG_INT_LINE:
            break;
        default:
            return;
    }
    d->pci[addr] = value;
    nv_device_update_mappings(d);
}

const nv_register_block_t nv_pbus_registers = { 0x001000, 0x001fff, nv_pbus_read, nv_pbus_write };
