/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA 128 to GeForce2 (NV3 to NV15) media engine
 *          (PMEDIA, 200000h-200FFFh): a register file the drivers and the
 *          BIOS keep values in, and its interrupt, PMC_INTR_0 bit 4
 *          (envytools pmc.xml, NV3 on). INTR (200100h, write 1 to clear)
 *          and INTR_EN (200140h) are the pair NVIDIA's 45.23 media port
 *          code acknowledges and enables. No emulated source raises one.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

#define NV_PMEDIA_BASE        0x200000u
#define NV_PMEDIA_INTR        (0x100u >> 2)
#define NV_PMEDIA_INTR_ENABLE (0x140u >> 2)

int
nv_pmedia_pending(const nv_t *d)
{
    return (d->pmedia[NV_PMEDIA_INTR] & d->pmedia[NV_PMEDIA_INTR_ENABLE]) != 0;
}

static uint32_t
nv_pmedia_read(nv_t *d, uint32_t addr, int completes)
{
    (void) completes;
    return d->pmedia[(addr - NV_PMEDIA_BASE) >> 2];
}

static void
nv_pmedia_write(nv_t *d, uint32_t addr, uint32_t value)
{
    const unsigned reg = (addr - NV_PMEDIA_BASE) >> 2;

    if (reg == NV_PMEDIA_INTR)
        d->pmedia[reg] &= ~value;
    else
        d->pmedia[reg] = value;
    nv_pmc_update_irq(d);
}

const nv_register_block_t nv_pmedia_registers = { NV_PMEDIA_BASE, NV_PMEDIA_BASE + 0xfff, nv_pmedia_read,
                                                  nv_pmedia_write };
