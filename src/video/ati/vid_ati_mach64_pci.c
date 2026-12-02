/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 PCI configuration space, with the Rage Pro's AGP and
 *          the Rage LT Pro's and Rage XL's power management capabilities.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 */

#include "vid_ati_mach64.h"

/* The Rage Pro's AGP capability, the only entry of its list:
   ID 02h, AGP revision 1.0, then the status register (what the chip can do)
   and the command register (what the chipset's setup enables). Status
   gives the 1x and 2x rates and sideband addressing, the "2X (133 MHz)
   fully pipelined operation and sideband support" of the BL440ZX TPS 1.7;
   the request queue depth (31:24, here 8) is not in our documents. The
   command register keeps the rate (1:0), AGP_ENABLE (8), SBA_ENABLE (9)
   and the request depth (31:24) it is given (AGP Interface Specification
   1.0, 6.1.4-6.1.5). The GD, the AGP 1x part (Controller Specifications
   2.3.1, table 2-1), offers the 1x rate only. */
#define RAGEPRO_AGP_CAP       0x50
#define RAGEPRO_AGP_STATUS_GB 0x07000203
#define RAGEPRO_AGP_STATUS_GD 0x07000201

/* The Rage LT Pro's and Rage XL's PCI power management capability (LT
   Pro RRG 6-8, 6-9; XL/XC RRG 6-9, 6-10): ID 01h, the end of the list, D1
   and D2 supported (D2 not on the XC), no PME. Neither RRG gives the
   version field (2:0): the LT Pro's is taken as 1 (PCI PM 1.0), the XL's
   as 2 (PCI PM 1.1), what PCI Rage XL boards report. The control/status
   register keeps the power state, 1:0, the only writable field. */
#define RAGELT_PM_CAP 0x5c
#define RAGELT_PMC    0x0601
#define RAGEXL_PMC    0x0602

static uint8_t
mach64_ragelt_pm_read(const mach64_t *mach64, int off)
{
    switch (off) {
        case 0:
            return 0x01; /* CAP_ID: power management */
        case 2 ... 3:
            return ((mach64->ragexl ? RAGEXL_PMC : RAGELT_PMC) >> ((off - 2) * 8)) & 0xff;
        case 4:
            return mach64->lt_pmcsr;
        default:
            return 0x00;
    }
}

/* The rate field takes 1x and 2x only, the rates the status offers (AGP 2.0
   6.1.10: unimplemented fields read 0). */
static const uint8_t ragepro_agp_cmd_mask[4] = { 0x03, 0x03, 0x00, 0xff };

/* The GD's takes the 1x rate only. */
static const uint8_t ragepro_gd_agp_cmd_mask[4] = { 0x01, 0x03, 0x00, 0xff };

static uint8_t
mach64_ragepro_agp_read(const mach64_t *mach64, int off)
{
    switch (off) {
        case 0:
            return 0x02; /* CAP_ID: AGP */
        case 1:
            /* NEXT_PTR: the end of the list; the LT Pro's goes on to its
               power management capability (RRG 6-7). */
            return mach64->ragelt ? RAGELT_PM_CAP : 0x00;
        case 2:
            return 0x10; /* AGP revision 1.0 */
        case 4 ... 7:
            return ((mach64->gd ? RAGEPRO_AGP_STATUS_GD : RAGEPRO_AGP_STATUS_GB) >> ((off - 4) * 8)) & 0xff;
        case 8 ... 11:
            return mach64->pci_regs[RAGEPRO_AGP_CAP + off];
        default:
            return 0x00;
    }
}

uint8_t
mach64_pci_read(UNUSED(int func), int addr, UNUSED(int len), void *priv)
{
    const mach64_t *mach64 = (mach64_t *) priv;

    switch (addr) {
        case PCI_REG_VENDOR_ID_L:
            return 0x02; /*ATi*/
        case PCI_REG_VENDOR_ID_H:
            return 0x10;
        case PCI_REG_DEVICE_ID_L:
            return mach64->pci_id & 0xff;
        case PCI_REG_DEVICE_ID_H:
            return mach64->pci_id >> 8;
        case PCI_REG_COMMAND:
            return mach64->pci_regs[PCI_REG_COMMAND]; /*Respond to IO and memory accesses*/
        case PCI_REG_STATUS_L:
            /* Both AGP boards are 66 MHz capable. Only the Pro has an AGP
               capability list; the IIC uses PCI transfers on the AGP bus.
               The Rage XL has a capability list and is fast back-to-back
               capable (XL/XC RRG 6-2). */
            if (mach64->ragexl)
                return 0x90;
            return mach64->agp ? (mach64->ragepro ? 0x30 : 0x20) : 0x00;
        case PCI_REG_STATUS_H:
            return 1 << 1; /*Medium DEVSEL timing*/
        case PCI_REG_REVISION:
            /* The ASIC ID, CONFIG_CHIP_ID 31:24 (VT/RAGE RRG 7-2, 4-17). */
            if (mach64->type == MACH64_GX)
                return 0;
            return mach64->config_chip_id >> 24;
        case PCI_REG_PROG_IF:
            return 0; /*Programming interface*/
        case PCI_REG_SUBCLASS:
            /* VGA-compatible display controller; CFG_CHIP_CLASS "00h -
               (80h when VGA disabled)" (VT/RAGE RRG 4-17). ATI's M64DIAG
               looks for 03h/00h, or 80h with the VGA off. */
            if ((mach64->type != MACH64_GX) && (mach64->config_cntl & (1 << 19)))
                return 0x80;
            return 0x00;
        case PCI_REG_CLASS:
            return 0x03;
        case PCI_REG_BAR0_BYTE0:
            return 0x00; /*Linear frame buffer address*/
        case PCI_REG_BAR0_BYTE1:
            return 0x00;
        case PCI_REG_BAR0_BYTE2:
            return mach64->linear_base >> 16;
        case PCI_REG_BAR0_BYTE3:
            return mach64->linear_base >> 24;
        case PCI_REG_BAR1_BYTE0:
            if (mach64->type >= MACH64_CT)
                return 0x01; /*Block decoded IO address*/
            return 0x00;
        case PCI_REG_BAR1_BYTE1:
            if (mach64->type >= MACH64_CT)
                return mach64_block_io(mach64) >> 8;
            return 0x00;
        case PCI_REG_BAR1_BYTE2:
            if (mach64->type >= MACH64_CT)
                return mach64_block_io(mach64) >> 16;
            return 0x00;
        case PCI_REG_BAR1_BYTE3:
            if (mach64->type >= MACH64_CT)
                return mach64_block_io(mach64) >> 24;
            return 0x00;
        case PCI_REG_BAR2_BYTE0 ... PCI_REG_BAR2_BYTE3:
            /* The GT-B's register aperture, 4K (mach64_updatemapping). */
            if (mach64->type >= MACH64_GTB)
                return mach64->aux_base >> ((addr & 3) * 8);
            return 0x00;
        case PCI_REG_ROM_BAR_BYTE0:
            return (mach64->on_board) ? 0 : (mach64->pci_regs[0x30] & 0x01); /*BIOS ROM address*/
        case PCI_REG_ROM_BAR_BYTE1:
            return (mach64->on_board) ? 0 : mach64_rom_bar_byte1(mach64);
        case PCI_REG_ROM_BAR_BYTE2:
            return (mach64->on_board) ? 0 : mach64->pci_regs[0x32];
        case PCI_REG_ROM_BAR_BYTE3:
            return (mach64->on_board) ? 0 : mach64->pci_regs[0x33];
        case 0x2c ... 0x2f:
        case 0x4c ... 0x4f:
            /* The Rage XL's subsystem IDs are CONFIG_STAT1 (block 0
               25h): SUBSYS_VEN_ID in 31:16, SUBSYS_DEV_ID in 15:0, read from
               the card's ROM after the PCI reset, or written by a system
               BIOS through the alias at 4Ch (XL/XC RRG 4-36; Controller
               Specifications 3.10.2). */
            if (MACH64_LT_REGS(mach64))
                return mach64->gtb_regs[0x94 + ((addr + 2) & 3)];
            return 0x00;
        case PCI_REG_INT_LINE:
            return mach64->int_line;
        case PCI_REG_INT_PIN:
            return PCI_INTA;
        case MACH64_PCI_IOCONFIG:
            if (mach64->type >= MACH64_GTB)
                return mach64->pci_regs[MACH64_PCI_IOCONFIG];
            return mach64->use_block_decoded_io | mach64->io_base;
        case PCI_REG_CAPS_PTR:
            /* The XL/XC RRG (6-6, 6-8) gives the AGP parts' list, AGP at
               50h, then power management at 5Ch. The PCI XL has no AGP
               capability: its list starts at power management. */
            if (mach64->ragexl)
                return RAGELT_PM_CAP;
            return (mach64->agp && mach64->ragepro) ? RAGEPRO_AGP_CAP : 0x00;
        case RAGEPRO_AGP_CAP ... (RAGEPRO_AGP_CAP + 0x0b):
            if (mach64->agp && mach64->ragepro)
                return mach64_ragepro_agp_read(mach64, addr - RAGEPRO_AGP_CAP);
            return 0x00;
        case RAGELT_PM_CAP ... (RAGELT_PM_CAP + 7):
            if (MACH64_LT_REGS(mach64))
                return mach64_ragelt_pm_read(mach64, addr - RAGELT_PM_CAP);
            return 0x00;
        default:
            break;
    }
    return 0;
}

void
mach64_pci_write(UNUSED(int func), int addr, UNUSED(int len), uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    // Addresses that DON'T need to
    bool dont_remap_io = (addr == PCI_REG_COMMAND // controls the mapping so we don't use the default behaviour
    || addr == PCI_REG_BAR0_BYTE2
    || addr == PCI_REG_BAR0_BYTE3
    || (addr >= PCI_REG_ROM_BAR_BYTE0 && addr <= PCI_REG_ROM_BAR_BYTE3));

    if (!dont_remap_io
    && (mach64->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_IO))
    {
        mach64_io_unmap(mach64);
    }

    switch (addr) {
        case PCI_REG_COMMAND:
            /* I/O and memory enables; the VT and VT2 have no bus master,
               "Always 0" (VT/RAGE RRG 7-1). */
            mach64->pci_regs[PCI_REG_COMMAND] = val & (((mach64->type == MACH64_VT) || (mach64->type == MACH64_VT2)) ? 0x23 : 0x27);
            if (val & PCI_COMMAND_IO)
                mach64_io_map(mach64);
            else
                mach64_io_unmap(mach64);
            mach64_updatemapping(mach64);
            break;
        case PCI_REG_BAR0_BYTE2:
            if (mach64->type >= MACH64_CT)
                val = 0;
            mach64->linear_base = (mach64->linear_base & 0xff000000) | ((val & 0x80) << 16);
            mach64_updatemapping(mach64);
            break;
        case PCI_REG_BAR0_BYTE3:
            mach64->linear_base = (mach64->linear_base & 0x800000) | (val << 24);
            mach64_updatemapping(mach64);
            break;
        case PCI_REG_BAR1_BYTE1:
            if (mach64->type >= MACH64_CT)
                mach64->block_decoded_io = (mach64->block_decoded_io & 0xffff00ff) | (val << 8);
            break;
        case PCI_REG_BAR1_BYTE2:
            if (mach64->type >= MACH64_CT)
                mach64->block_decoded_io = (mach64->block_decoded_io & 0xff00ffff) | (val << 16);
            break;
        case PCI_REG_BAR1_BYTE3:
            if (mach64->type >= MACH64_CT)
                mach64->block_decoded_io = (mach64->block_decoded_io & 0x00ffffff) | (val << 24);
            break;
        case PCI_REG_BAR2_BYTE0 ... PCI_REG_BAR2_BYTE3:
            if (mach64->type >= MACH64_GTB) {
                const int shift = (addr & 3) * 8;

                mach64->aux_base = ((mach64->aux_base & ~(0xffu << shift)) | (val << shift)) & 0xfffff000;
                /* Moved with the last byte: configuration writes come a byte
                   at a time, and the halves of a sizing probe are no address. */
                if (addr == PCI_REG_BAR2_BYTE3)
                    mach64_updatemapping(mach64);
            }
            break;
        case PCI_REG_ROM_BAR_BYTE0 ... PCI_REG_ROM_BAR_BYTE3:
            if (mach64->on_board)
                return;
            mach64->pci_regs[addr] = val;
            mach64_update_rom(mach64);
            return;
        case PCI_REG_INT_LINE:
            mach64->int_line = val;
            break;
        case 0x4c ... 0x4f:
            /* The Rage XL's and LT Pro's writable alias of the
               subsystem IDs. */
            if (MACH64_LT_REGS(mach64))
                mach64->gtb_regs[0x94 + ((addr + 2) & 3)] = val;
            break;
        case RAGELT_PM_CAP + 4:
            /* The LT Pro's and XL's power state (D0-D3). */
            if (MACH64_LT_REGS(mach64))
                mach64->lt_pmcsr = val & 0x03;
            break;
        case (RAGEPRO_AGP_CAP + 8) ... (RAGEPRO_AGP_CAP + 0x0b):
            /* The Rage Pro's AGP command register. */
            if (mach64->agp && mach64->ragepro) {
                const uint8_t *cmd_mask = mach64->gd ? ragepro_gd_agp_cmd_mask : ragepro_agp_cmd_mask;

                mach64->pci_regs[addr] = val & cmd_mask[addr - RAGEPRO_AGP_CAP - 8];
            }
            break;
        case MACH64_PCI_IOCONFIG:
            /* The GT-B has bit 3 too, the lock of GENENA. */
            if (mach64->type >= MACH64_GTB)
                mach64->pci_regs[MACH64_PCI_IOCONFIG] = val & 0x0f;
            mach64->io_base = val & 0x03;
            if (mach64->type >= MACH64_CT)
                mach64->use_block_decoded_io = val & 0x04;
            break;
        default:
            break;
    }

    if (!dont_remap_io
    && (mach64->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_IO))
    {
        mach64_io_map(mach64);
    }
}
