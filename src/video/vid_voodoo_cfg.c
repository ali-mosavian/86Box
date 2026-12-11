/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: the PCI configuration space of each
 *          chip, Voodoo Graphics to Voodoo3, as a table of registers:
 *          each one's value after reset and the bits software writes.
 *          The card files decode what it holds.
 *
 *          Sources: SST-1 spec r1.61 and Voodoo2 spec r1.16 chapter 6,
 *          Banshee spec r1.1 chapter 3, Voodoo3 spec r1.0 chapter 15,
 *          3dfx's INF files for the device IDs.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/pci.h>
#include <86box/vid_voodoo_cfg.h>

#define VENDOR_3DFX 0x121a
#define CAP_ID_PM   0x01 /* PCI PM 1.1 3.2.1 */

/* A dword register: its value after reset and the bits software writes. */
static void
reg(voodoo_cfg_t *cfg, int addr, uint32_t reset, uint32_t write)
{
    for (int i = 0; i < 4; i++) {
        cfg->value[addr + i] = (uint8_t) (reset >> (8 * i));
        cfg->write[addr + i] = (uint8_t) (write >> (8 * i));
    }
}

static void
clear(voodoo_cfg_t *cfg, uint32_t (*status)(void *priv), void *priv)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->status = status;
    cfg->priv   = priv;
}

/* The power management capability, found as software finds it: down the list from the capabilities pointer. */
static uint8_t
find_pm(const voodoo_cfg_t *cfg)
{
    if (!(cfg->value[PCI_REG_STATUS_L] & PCI_STATUS_L_CAPAB))
        return 0;
    for (unsigned at = cfg->value[PCI_REG_CAPS_PTR], n = 0; at && n < 48; at = cfg->value[at + 1], n++)
        if (cfg->value[at] == CAP_ID_PM)
            return (uint8_t) at;
    return 0;
}

/* Whether the power management capability offers a power state: D0 and D3hot always, D1 and D2 when its bits 25 and
   26 say so (PCI PM 1.1 3.2.3). */
static int
power_state_supported(const voodoo_cfg_t *cfg, unsigned state)
{
    const uint32_t pmc = voodoo_cfg_dword(cfg, cfg->pm);

    return state == 0 || state == 3 || (pmc & (1u << (24 + state)));
}

void
voodoo_cfg_init_sst(voodoo_cfg_t *cfg, int voodoo2, uint32_t (*status)(void *priv), void *priv)
{
    clear(cfg, status, priv);
    /* 6.1-6.2; 3dfx's INF names Voodoo2 device 2, where its spec copies SST-1's 1 */
    reg(cfg, PCI_REG_VENDOR_ID_L, ((voodoo2 ? 0x0002u : 0x0001u) << 16) | VENDOR_3DFX, 0);
    reg(cfg, PCI_REG_COMMAND_L, 0, PCI_COMMAND_MEM); /* 6.3-6.4: memory space only, status 0 */
    reg(cfg, PCI_REG_REVISION, 0x04000002, 0);       /* 6.5-6.6: revision 2, class 040000h */
    reg(cfg, PCI_REG_BAR0_BYTE0, 0, 0xff000000);     /* 6.11: 16 MiB of memory */
    reg(cfg, PCI_REG_INT_LINE, 0x00000100, 0xff);    /* 6.12-6.15: INTA# */
    /* 6.16 initEnable: Voodoo2 reads its second revision, 5, in 15:12 and its fab in 19:16 */
    reg(cfg, VOODOO_CFG_INIT_ENABLE, voodoo2 ? 0x00005000 : 0, voodoo2 ? 0xfff00fff : 0xffff0fff);
    if (voodoo2)
        reg(cfg, 0x50, 0, 0xffffffff); /* 6.19 cfgScratch */
    cfg->live = VOODOO_CFG_STATUS;     /* 6.18 cfgStatus */
}

void
voodoo_cfg_init_h3(voodoo_cfg_t *cfg, int voodoo3, int agp, int rom, uint32_t (*status)(void *priv), void *priv)
{
    const uint32_t rates = voodoo3 ? 0x23 : 0x21; /* 4 GiB, 1x, and 2x on Voodoo3 */

    clear(cfg, status, priv);
    /* 3.1-3.2; 3dfx's INF names Voodoo3 device 5, where its spec copies Banshee's 3 */
    reg(cfg, PCI_REG_VENDOR_ID_L, ((voodoo3 ? 0x0005u : 0x0003u) << 16) | VENDOR_3DFX, 0);
    /* 3.3-3.4: I/O, memory, bus master and palette snoop; a read-only status: new capabilities, 66 MHz on AGP */
    reg(cfg, PCI_REG_COMMAND_L, (uint32_t) (PCI_STATUS_L_CAPAB | (agp ? PCI_STATUS_L_66MHZ : 0)) << 16, 0x00000027);
    reg(cfg, PCI_REG_REVISION, 0x03000000 | (voodoo3 ? 1 : 3), 0); /* 3.5-3.6: a VGA controller */
    reg(cfg, PCI_REG_CACHELINE_SIZE, 0, 0x0000f800);               /* 3.8: the latency timer */
    reg(cfg, PCI_REG_BAR0_BYTE0, 0, 0xfe000000);                   /* 3.11: 32 MiB of registers */
    reg(cfg, PCI_REG_BAR1_BYTE0, 0x8, 0xfe000000);                 /* 3.12: 32 MiB of prefetchable LFB */
    reg(cfg, PCI_REG_BAR2_BYTE0, 0x1, 0xffffff00);                 /* 3.13: 256 bytes of I/O */
    reg(cfg, PCI_REG_ROM_BAR_BYTE0, 0, rom ? 0xffff0001 : 0);      /* 3.16: 64 KiB of ROM */
    reg(cfg, PCI_REG_CAPS_PTR, agp ? 0x54 : 0x60, 0);              /* 3.17 */
    reg(cfg, PCI_REG_INT_LINE, 0xff040100, 0x000000ff);            /* 3.18-3.21: INTA# */
    reg(cfg, 0x40, 0x1, 0xfffffff0);                               /* 3.22 fabID: TSMC, 31:4 scratch */
    reg(cfg, 0x50, 0, 0xffffffff);                                 /* 3.24 cfgScratch */
    reg(cfg, 0x54, 0x00106002, 0);                                 /* 3.26: AGP 1.0, then ACPI */
    reg(cfg, 0x58, 0x07000200 | rates, 0);                         /* 3.27: 7 requests, sideband */
    reg(cfg, 0x5c, 0, 0xff000300 | rates);                         /* 3.28 */
    reg(cfg, 0x60, 0x00210001, 0);                                 /* 3.29: ACPI 1, the end, DSI */
    reg(cfg, 0x64, 0, 0xffc0ff03);                                 /* 3.30 */
    cfg->live = VOODOO_CFG_STATUS;                                 /* 3.23 cfgStatus */
    cfg->pm   = find_pm(cfg);
}

void
voodoo_cfg_set(voodoo_cfg_t *cfg, int addr, uint32_t value)
{
    for (int i = 0; i < 4; i++)
        cfg->value[(addr + i) & 0xff] = (uint8_t) (value >> (8 * i));
}

uint32_t
voodoo_cfg_dword(const voodoo_cfg_t *cfg, int addr)
{
    uint32_t value = 0;

    for (int i = 0; i < 4; i++)
        value |= (uint32_t) cfg->value[(addr + i) & 0xff] << (8 * i);
    return value;
}

uint8_t
voodoo_cfg_read(voodoo_cfg_t *cfg, int addr, int len)
{
    addr &= 0xff;
    /* A dword read latches the live register at its first byte, so its four bytes are of one value. */
    if (cfg->live && (addr & ~3) == cfg->live && (!(addr & 3) || len < 4))
        voodoo_cfg_set(cfg, cfg->live, cfg->status(cfg->priv));
    return cfg->value[addr];
}

int
voodoo_cfg_write(voodoo_cfg_t *cfg, int addr, uint8_t val)
{
    const uint8_t old = cfg->value[addr &= 0xff];

    /* PCI PM 1.1 3.2.4: a write of a power state the chip does not offer is discarded */
    if (cfg->pm && addr == cfg->pm + 4 && !power_state_supported(cfg, val & 3))
        val = (val & ~3) | (old & 3);
    cfg->value[addr] = (old & ~cfg->write[addr]) | (val & cfg->write[addr]);
    return cfg->value[addr] != old;
}

int
voodoo_cfg_decodes(int addr)
{
    return addr == PCI_REG_COMMAND_L || (addr >= PCI_REG_BAR0_BYTE0 && addr <= PCI_REG_BAR5_BYTE3)
        || (addr >= PCI_REG_ROM_BAR_BYTE0 && addr <= PCI_REG_ROM_BAR_BYTE3);
}
