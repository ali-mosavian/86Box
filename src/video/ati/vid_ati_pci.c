/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI PCI configuration: the capability list the Rage Pro, the
 *          Rage 128 and the Radeon share, an AGP block followed by a
 *          power management block, either of which a board may lack, at
 *          the places each chip puts them; and the configuration header
 *          the Rage 128 and the Radeon share.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited as "RRG".
 *
 *          [2] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000. Cited as "M6 RRG".
 *
 *          [3] lspci output of Radeon 7200, 7000/VE and Mobility M6
 *              boards: linux-hardware.org probes and Red Hat bugzilla
 *              attachments 301902, 159379, 124335 and 17647.
 *
 *          [4] ATI Technologies, "RAGE 128 GL/VR Graphics Controller
 *              Specifications", GCS-C04100 Rev 0.05, November 1998, and
 *              "Mobility M6 Pinout Specifications", June 2000 draft: the
 *              ROM based straps. Cited as "GCS" and "M6 pinout".
 *
 * Authors: Marcos Alves, <https://github.com/Xeon3D>
 *          Cacodemon345
 *          skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 Marcos Alves.
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include <86box/pci.h>
#include "vid_ati.h"

#define AGP_ID     0x02
#define PM_ID      0x01
#define PM_SIZE    8
#define AGP_SIZE   12
#define PMC_D1     (1u << 9)
#define PMC_D2     (1u << 10)
#define PMCSR_MASK 0x03 /* the power state, the one writable field */

static int
in_block(int addr, uint8_t at, int size)
{
    return (addr >= at) && (addr < (at + size));
}

/* The list is AGP, then power management, which ends it. The XL/XC RRG
   (6-6, 6-8) and the Rage 128 RRG (CAPABILITIES_ID, p. 3-9;
   PMI_NXT_CAP_PTR, p. 3-189) put them at 50h and 5Ch; a board without AGP
   starts at 5Ch. Radeon boards put power management at 50h and AGP at 58h,
   and CAPABILITIES_PTR is 58h on AGP boards and 50h on PCI ones (lspci of
   Radeon 7200, 7000/VE and Mobility M6 boards, linux-hardware.org and Red
   Hat bugzilla; the Mobility M6 RRG's CAP_PTR default, 50h, is the PCI
   strap's). A PCI Radeon 7000 keeps its AGP block at 58h, readable but
   outside the list (Red Hat bugzilla attachment 301902): agp_unlinked. */
uint8_t
ati_pci_caps_ptr(const ati_pci_caps_t *caps)
{
    if (caps->agp_rev && !caps->agp_unlinked)
        return caps->agp_at;
    return caps->pmc ? caps->pm_at : 0x00;
}

/* The AGP capability: its ID, the next one, the revision, the status (what
   the chip can do) and the command (what the chipset's setup enables)
   (AGP Interface Specification 1.0, 6.1.4-6.1.5). The power management
   capability: its ID, the end of the list, the PMC and the PMCSR, whose
   other fields and the data register read 0. Absent, either reads 0. */
int
ati_pci_caps_read(const ati_pci_caps_t *caps, const uint8_t *regs, int addr, uint8_t *val)
{
    if (in_block(addr, caps->agp_at, AGP_SIZE)) {
        const int off = addr - caps->agp_at;

        *val = 0x00;
        if (!caps->agp_rev)
            return 1;
        if (!off)
            *val = AGP_ID;
        else if (off == 1)
            *val = caps->pmc ? caps->pm_at : 0x00;
        else if (off == 2)
            *val = caps->agp_rev;
        else if (off >= 8)
            *val = regs[addr] | (uint8_t) (caps->agp_command_ones >> ((off - 8) * 8));
        else if (off >= 4)
            *val = (uint8_t) (caps->agp_status >> ((off - 4) * 8));
        return 1;
    }
    if (in_block(addr, caps->pm_at, PM_SIZE)) {
        const int off = addr - caps->pm_at;

        *val = 0x00;
        if (!caps->pmc)
            return 1;
        if (!off)
            *val = PM_ID;
        else if ((off == 2) || (off == 3))
            *val = (uint8_t) (caps->pmc >> ((off - 2) * 8));
        else if (off == 4)
            *val = regs[addr] & PMCSR_MASK;
        return 1;
    }
    return 0;
}

/* AGP_COMMAND keeps its writable bits. The power state takes D0, D3 and
   the states the PMC supports: "If software attempts to write an
   unsupported, optional state to this field, the write operation must
   complete normally on the bus; however, the data is discarded and no
   state change occurs" (PCI Bus Power Management Interface 1.1, 3.2.4;
   the Rage 128 RRG's PMI_PMCSR_REG, p. 3-190, the same). The rest of both
   blocks is read only. */
int
ati_pci_caps_write(const ati_pci_caps_t *caps, uint8_t *regs, int addr, uint8_t val)
{
    if (in_block(addr, caps->agp_at + 8, AGP_SIZE - 8)) {
        if (caps->agp_rev)
            regs[addr] = val & (uint8_t) (caps->agp_command >> ((addr - caps->agp_at - 8) * 8));
        return 1;
    }
    if (addr == (caps->pm_at + 4)) {
        const uint8_t state = val & PMCSR_MASK;

        if (caps->pmc && ((state != 1) || (caps->pmc & PMC_D1)) && ((state != 2) || (caps->pmc & PMC_D2)))
            regs[addr] = state;
        return 1;
    }
    return in_block(addr, caps->agp_at, AGP_SIZE) || in_block(addr, caps->pm_at, PM_SIZE);
}

/* The configuration header. The Rage 128 RRG (pp. 3-2 to 3-9 / PDF 20-27)
   and the M6 RRG (pp. 2-2 to 2-9) give the same registers; the boards
   differ in the sizes MEM_BASE and REG_BASE decode, STATUS, the writable
   bits of COMMAND's high byte and whether ADAPTER_ID_W reads back, which
   the descriptor holds. Ported from the Rage 128's configuration space
   (skiretic). */
#define VENDOR_ATI  0x1002
#define IO_SIZE     0x100   /* IO_BASE decodes 31:8 */
#define ROM_DECODE  0x20000 /* BIOS_ROM: BIOS_BASE_ADDR is 31:17 */
#define COMMAND_L   0x27    /* IO_ACCESS_EN, MEM_ACCESS_EN, BUS_MASTER_EN, PAL_SNOOP_EN */
#define AD_STEPPING 0x80    /* COMMAND [7], read-only 1 */
#define MIN_GRANT   0x08    /* RRG: MIN_GRANT, p. 3-9; every Radeon board's lspci [3] */
#define ADAPTER_ID  0x2c    /* ADAPTER_ID, read-only */
#define ADAPTER_W   0x4c    /* ADAPTER_ID_W, its writable alias */
/* STATUS [15:8]'s RECEIVED_TARGET_ABORT [12] and RECEIVED_MASTER_ABORT
   [13], the error bits both RRGs make writable (RRG: STATUS; M6 RRG:
   STATUS, p. 2-3); a 1 written clears one (PCI 2.2, 6.2.3). */
#define STATUS_H_RECEIVED_ERRS   0x30
#define STATUS_H_RECEIVED_MABORT 0x20

/* The read-only low bits of each BAR: PREFETCH_EN on MEM_BASE,
   BLOCK_IO_BIT on IO_BASE (RRG: MEM_BASE, IO_BASE and REG_BASE, pp. 3-6
   to 3-7). */
static const uint32_t bar_flags[ATI_PCI_BARS] = { 0x08, 0x01, 0x00 };

static int
is_bar(int addr)
{
    return (addr >= PCI_REG_BAR0_BYTE0) && (addr < (PCI_REG_BAR0_BYTE0 + (ATI_PCI_BARS * 4)));
}

static uint32_t
bar_size(const ati_pci_t *pci, ati_pci_bar_t n)
{
    switch (n) {
        case ATI_PCI_LFB:
            return pci->desc.lfb_size;
        case ATI_PCI_IO:
            return IO_SIZE;
        default:
            return pci->desc.reg_size;
    }
}

/* Every read/write field resets to 0: COMMAND (RRG: COMMAND, p. 3-2), the
   BARs (MEM_BASE, IO_BASE and REG_BASE, pp. 3-6 to 3-7), BIOS_ROM (p. 3-8),
   CACHE_LINE and LATENCY (p. 3-5), AGP_COMMAND (p. 3-185) and the power
   state (PMI_PMCSR_REG, p. 3-190); INTERRUPT_LINE resets to FFh (p. 3-8). */
void
ati_pci_reset(ati_pci_t *pci)
{
    memset(pci->regs, 0x00, sizeof(pci->regs));
    memset(pci->bar, 0x00, sizeof(pci->bar));
    pci->regs[PCI_REG_INT_LINE] = 0xff;
    pci->status_errs            = 0;
}

uint8_t
ati_pci_read(const ati_pci_t *pci, int addr)
{
    uint8_t val;

    if (is_bar(addr)) {
        const ati_pci_bar_t n = (addr - PCI_REG_BAR0_BYTE0) >> 2;

        return (uint8_t) ((pci->bar[n] | bar_flags[n]) >> ((addr & 3) * 8));
    }
    switch (addr) {
        case PCI_REG_VENDOR_ID_L:
        case PCI_REG_VENDOR_ID_H:
            return (uint8_t) (VENDOR_ATI >> ((addr & 1) * 8));
        case PCI_REG_DEVICE_ID_L:
        case PCI_REG_DEVICE_ID_H:
            return (uint8_t) (pci->desc.device_id >> ((addr & 1) * 8));
        case PCI_REG_COMMAND_L:
            return pci->regs[addr] | AD_STEPPING;
        case PCI_REG_COMMAND_H:
            return pci->regs[addr];
        case PCI_REG_STATUS_L:
            return pci->desc.status;
        case PCI_REG_STATUS_H:
            return PCI_DEVSEL_MEDIUM | pci->status_errs; /* DEVSEL_TIMING = 01 */
        case PCI_REG_CACHELINE_SIZE:
        case PCI_REG_LATENCY_TIMER:
        case PCI_REG_INT_LINE:
            return pci->regs[addr];
        case PCI_REG_SUBCLASS:
            /* SUB_CLASS_INF [7], undescribed in the guides, follows the
               VGA_DISABLE strap: a board built as a secondary card reads
               as an other display controller, so a BIOS gives it
               resources instead of skipping it as a second VGA. */
            return pci->vga_disabled ? 0x80 : 0x00;
        case PCI_REG_CLASS:
            return 0x03; /* display controller */
        case ADAPTER_ID:
        case ADAPTER_ID + 1:
        case ADAPTER_ID + 2:
        case ADAPTER_ID + 3:
            return (uint8_t) (pci->adapter_id >> ((addr & 3) * 8));
        case ADAPTER_W:
        case ADAPTER_W + 1:
        case ADAPTER_W + 2:
        case ADAPTER_W + 3:
            /* Write-only on the Rage 128 (RRG: ADAPTER_ID_W, p. 3-9);
               the Radeon boards read the subsystem back here [3]. */
            return pci->desc.adapter_id_w_rd ? ati_pci_read(pci, addr - ADAPTER_W + ADAPTER_ID) : 0x00;
        /* With no flash behind the ROM interface the expansion ROM BAR is
           hardwired to 0, which is how a device says it has no ROM, so
           firmware neither maps nor runs one. */
        case PCI_REG_ROM_BAR_BYTE0:
            return pci->has_rom ? (pci->regs[addr] & 0x01) : 0x00;
        case PCI_REG_ROM_BAR_BYTE2:
        case PCI_REG_ROM_BAR_BYTE3:
            return pci->has_rom ? pci->regs[addr] : 0x00;
        case PCI_REG_CAPS_PTR:
            return ati_pci_caps_ptr(&pci->desc.caps);
        case PCI_REG_INT_PIN:
            return PCI_INTA;
        case PCI_REG_MIN_GRANT:
            return MIN_GRANT;
        default:
            if (ati_pci_caps_read(&pci->desc.caps, pci->regs, addr, &val))
                return val;
            return 0x00; /* revision, interface, header type, BIST, MAX_LATENCY */
    }
}

int
ati_pci_write(ati_pci_t *pci, int addr, uint8_t val)
{
    if (is_bar(addr)) {
        const ati_pci_bar_t n     = (addr - PCI_REG_BAR0_BYTE0) >> 2;
        const int           shift = (addr & 3) * 8;

        pci->bar[n] = ((pci->bar[n] & ~(0xffu << shift)) | ((uint32_t) val << shift)) & ~(bar_size(pci, n) - 1);
        return ATI_PCI_DECODE;
    }
    switch (addr) {
        case PCI_REG_COMMAND_L:
            pci->regs[addr] = val & COMMAND_L;
            return ATI_PCI_DECODE | ATI_PCI_COMMAND;
        case PCI_REG_COMMAND_H:
            /* FAST_B2B_EN [9], and SERR_EN [8] on the Radeon (RRG:
               COMMAND, p. 3-3; M6 RRG: COMMAND, p. 2-2): neither changes
               a decode. */
            pci->regs[addr] = val & pci->desc.command_h;
            return 0;
        case PCI_REG_STATUS_H:
            pci->status_errs &= ~(val & STATUS_H_RECEIVED_ERRS);
            return 0;
        case PCI_REG_CACHELINE_SIZE:
        case PCI_REG_LATENCY_TIMER:
        case PCI_REG_INT_LINE:
            pci->regs[addr] = val;
            return 0;
        case ADAPTER_W:
        case ADAPTER_W + 1:
        case ADAPTER_W + 2:
        case ADAPTER_W + 3:
            /* The writable alias of ADAPTER_ID: a system BIOS loads the
               subsystem ids of a chip on the motherboard through it (RRG:
               ADAPTER_ID_W, p. 3-9; GCS: Standard Boot-up Sequence,
               configuration 2, p. 4-29). */
            {
                const int shift = (addr & 3) * 8;

                pci->adapter_id = (pci->adapter_id & ~(0xffu << shift)) | ((uint32_t) val << shift);
            }
            return 0;
        case PCI_REG_ROM_BAR_BYTE0:
        case PCI_REG_ROM_BAR_BYTE2:
        case PCI_REG_ROM_BAR_BYTE3:
            /* BIOS_BASE_ADDR is 31:17 and 16:1 are reserved, so a size
               probe reads a 128 KB decode and the base is 128 KB aligned
               (RRG: BIOS_ROM, p. 3-8; M6 RRG: BIOS_ROM, p. 2-5). */
            if (!pci->has_rom)
                return 0;
            pci->regs[addr] = (addr == PCI_REG_ROM_BAR_BYTE2) ? (val & (uint8_t) (~(ROM_DECODE - 1) >> 16)) : val;
            return ATI_PCI_ROM;
        default:
            if (!ati_pci_caps_write(&pci->desc.caps, pci->regs, addr, val))
                return 0;
            return (pci->desc.caps.pmc && (addr == (pci->desc.caps.pm_at + 4))) ? ATI_PCI_POWER : 0;
    }
}

void
ati_pci_master_abort(ati_pci_t *pci)
{
    pci->status_errs |= STATUS_H_RECEIVED_MABORT;
}

uint32_t
ati_pci_rom_base(const ati_pci_t *pci)
{
    if (!pci->has_rom || !(pci->regs[PCI_REG_ROM_BAR_BYTE0] & 0x01))
        return 0;
    return ((uint32_t) pci->regs[PCI_REG_ROM_BAR_BYTE3] << 24) | ((uint32_t) pci->regs[PCI_REG_ROM_BAR_BYTE2] << 16);
}

int
ati_pci_power_state(const ati_pci_t *pci)
{
    return pci->desc.caps.pmc ? (pci->regs[pci->desc.caps.pm_at + 4] & PMCSR_MASK) : ATI_PCI_D0;
}

/* Right after PCI reset the chip's ROM state machine reads the subsystem
   vendor and id from the flash: bytes 70h-73h on the Rage 128 (GCS: ROM
   Based Straps, Table 4-9, p. 4-35), 74h-77h on the Radeon (M6 pinout,
   Table 2-25; the Radeon 7000's BIOS holds 1002:013Bh
   there). A multi-chip board can pass them in for a chip with no flash. With neither the chip answers 1002h and its
   device id (GCS: Standard Boot-up Sequence, p. 4-30), and a system BIOS
   may load others through ADAPTER_ID_W. */
void
ati_pci_subsys_straps(ati_pci_t *pci, uint32_t board_strap, const uint8_t *rom, uint32_t rom_size, uint32_t strap_at)
{
    if (board_strap)
        pci->adapter_id = board_strap;
    else if (rom && (rom_size >= (strap_at + 4)))
        pci->adapter_id = rom[strap_at] | (rom[strap_at + 1] << 8) | (rom[strap_at + 2] << 16) | ((uint32_t) rom[strap_at + 3] << 24);
    else
        pci->adapter_id = VENDOR_ATI | ((uint32_t) pci->desc.device_id << 16);
}
