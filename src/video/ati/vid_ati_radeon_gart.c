/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the PCI GART, which maps a window of
 *          the engines' address space onto pages of system memory. A
 *          page table in system memory at AIC_PT_BASE holds a dword for
 *          each 4 KB page of the window AIC_LO_ADDR to AIC_HI_ADDR, the
 *          page's system address in bits 31:12 [1][2]. AIC_CNTL's
 *          TRANSLATE_EN turns the mapping on [1]; with
 *          DIS_OUT_OF_PCI_GART_ACCESS (bit 1, HW_0_DEBUG in [1]) the
 *          GART discards every address outside the window that reaches
 *          it, as Linux sets it to do [2]. AIC_TLB_ADDR and AIC_TLB_DATA
 *          read back the last page translated, and AIC_STAT.AIC_TLB_VLD
 *          that one was [1]. The chip caches one entry [2]; the model
 *          reads the table at every page, which is what a driver that
 *          keeps the table and its cache in step sees.
 *
 *          Catalyst 6.2's Windows 98 VXD maps E4000000h to E7FFFFFFh
 *          here and puts the command processor's ring in it (trace,
 *          Radeon 7000 PCI).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: AIC_CTRL to
 *              AIC_TLB_DATA (pp. 2-24 to 2-27).
 *
 *          [2] Linux drivers/gpu/drm/radeon/r100.c (GPL-2.0),
 *              r100_pci_gart_enable and r100_pci_gart_set_page.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/dma.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define TRANSLATE_EN 0x00000001
#define DIS_OUT      0x00000002 /* DIS_OUT_OF_PCI_GART_ACCESS */
#define TLB_VLD      0x00000001 /* AIC_STAT */
#define PAGE         0xfffff000

radeon_gart_route_t
radeon_gart_translate(radeon_t *dev, uint32_t addr, uint32_t *phys)
{
    const uint32_t cntl = ati_regs_stored(&dev->regs, RADEON_AIC_CNTL);
    const uint32_t lo   = ati_regs_stored(&dev->regs, RADEON_AIC_LO_ADDR);
    const uint32_t hi   = ati_regs_stored(&dev->regs, RADEON_AIC_HI_ADDR) | ~PAGE;
    uint32_t       pte;

    if ((addr < lo) || (addr > hi))
        return (cntl & DIS_OUT) ? RADEON_GART_DISCARD : RADEON_GART_PASS;
    if (!(cntl & TRANSLATE_EN))
        return RADEON_GART_PASS;
    dma_bm_read(ati_regs_stored(&dev->regs, RADEON_AIC_PT_BASE) + ((addr - lo) >> 12) * 4, (uint8_t *) &pte, 4, 4);
    dev->gart_tlb[0]  = addr & PAGE;
    dev->gart_tlb[1]  = pte & PAGE;
    dev->gart_tlb_vld = 1;
    *phys             = (pte & PAGE) | (addr & ~PAGE);
    return RADEON_GART_TRANSLATE;
}

static int
radeon_gart_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    switch (off) {
        case RADEON_AIC_STAT:
            *val = dev->gart_tlb_vld ? TLB_VLD : 0;
            return 1;
        case RADEON_AIC_TLB_ADDR:
        case RADEON_AIC_TLB_DATA:
            *val = dev->gart_tlb[(off - RADEON_AIC_TLB_ADDR) >> 2];
            return 1;
        default:
            *val = ati_regs_stored(regs, off);
            return 1;
    }
}

static const ati_regs_block_t gart_blocks[] = {
    { RADEON_AIC_CNTL, RADEON_AIC_TLB_DATA, radeon_gart_read, NULL },
};

/* Every field resets to 0 [1]. AIC_CNTL's debug bits keep what is
   written; the status and TLB registers are read only. */
static const ati_regs_def_t gart_defs[] = {
    { RADEON_AIC_CNTL,     0, 0xffffffff },
    { RADEON_AIC_STAT,     0, 0          },
    { RADEON_AIC_PT_BASE,  0, PAGE       },
    { RADEON_AIC_LO_ADDR,  0, PAGE       },
    { RADEON_AIC_HI_ADDR,  0, PAGE       },
    { RADEON_AIC_TLB_ADDR, 0, 0          },
    { RADEON_AIC_TLB_DATA, 0, 0          },
};

const ati_regs_table_t radeon_gart_regs = {
    gart_blocks, sizeof(gart_blocks) / sizeof(gart_blocks[0]), gart_defs, sizeof(gart_defs) / sizeof(gart_defs[0])
};

void
radeon_gart_reset(radeon_t *dev)
{
    dev->gart_tlb[0]  = 0;
    dev->gart_tlb[1]  = 0;
    dev->gart_tlb_vld = 0;
}
