/*
 * 86Box NVIDIA RIVA 128 (NV3) media engine (PME): its registers and its
 * interrupt.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

#define NV3_PME_BASE        0x200000u
#define NV3_PME_INTR        (0x100u >> 2)
#define NV3_PME_INTR_ENABLE (0x140u >> 2)

int
nv3_pme_pending(const nv_t *d)
{
    return (d->nv3.pme[NV3_PME_INTR] & d->nv3.pme[NV3_PME_INTR_ENABLE]) != 0;
}

static uint32_t
nv3_pme_read(nv_t *d, uint32_t addr, int completes)
{
    (void) completes;
    return d->nv3.pme[(addr - NV3_PME_BASE) >> 2];
}

static void
nv3_pme_write(nv_t *d, uint32_t addr, uint32_t value)
{
    const unsigned reg = (addr - NV3_PME_BASE) >> 2;

    if (reg == NV3_PME_INTR)
        d->nv3.pme[reg] &= ~value;
    else
        d->nv3.pme[reg] = value;
    nv_pmc_update_irq(d);
}

const nv_register_block_t nv3_pme_registers = { NV3_PME_BASE, NV3_PME_BASE + 0xfff, nv3_pme_read, nv3_pme_write };
