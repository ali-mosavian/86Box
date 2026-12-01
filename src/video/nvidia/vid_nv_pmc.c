/*
 * 86Box NVIDIA NV4 to NV15 master control (PMC): enables and interrupts.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/pci.h>
#include "vid_nv.h"

/* Whether PMC_ENABLE has the `engine` bit (NV4_PFIFO_ENABLE, NV4_PGRAPH_ENABLE, ...) set. */
int
nv_pmc_enabled(const nv_t *d, uint32_t engine)
{
    return (d->pmc_enable & engine) != 0;
}

static uint32_t
nv4_pmc_intr(const nv_t *d)
{
    const uint32_t fifo = nv_pfifo_pending(d) ? 0x100 : 0;
    const uint32_t graph = nv_pgraph_pending(d) ? 0x1000 : 0;
    const uint32_t timer = nv_pmc_enabled(d, NV4_PTIMER_ENABLE) && nv_ptimer_pending(d) ? NV4_PTIMER_IRQ : 0;
    const uint32_t crtc = nv_pcrtc_pending(d) ? NV4_PCRTC_ENABLE : 0;
    const uint32_t video = nv_pmc_enabled(d, NV10_PVIDEO_ENABLE) && nv10_pvideo_pending(d) ? NV10_PVIDEO_IRQ : 0;
    return fifo | graph | timer | crtc | video;
}

void
nv_pmc_update_irq(nv_t *d)
{
    const uint32_t pending = nv4_pmc_intr(d);
    const int asserted = (d->pmc_intr_enable & 1) && pending;
    if (d->trace_bus && d->trace_irq_level != asserted) {
        always_log("NV IRQ INTA level=%d pending=%08x\n", asserted, pending);
        d->trace_irq_level = asserted;
    }
    if (asserted)
        pci_set_irq(d->slot, PCI_INTA, &d->irq);
    else
        pci_clear_irq(d->slot, PCI_INTA, &d->irq);
}

uint32_t
nv_pmc_read(nv_t *d, uint32_t addr, int completes)
{
    switch (addr) {
        case 0: return d->chip->pmc_boot;
        case 0x0100: return nv4_pmc_intr(d);
        case 0x0140: return d->pmc_intr_enable;
        case 0x0200: return d->pmc_enable;
        default: return 0;
    }
}

void
nv_pmc_write(nv_t *d, uint32_t addr, uint32_t value)
{
    switch (addr) {
        case 0x0140:
            d->pmc_intr_enable = value & 3;
            nv_pmc_update_irq(d);
            break;
        case 0x0200: {
            nv_ptimer_update(d);
            const uint32_t disabled = d->pmc_enable & ~value;
            d->pmc_enable = value;
            nv_ptimer_schedule(d);
            if (d->chip->pmc_resets) {
                if (disabled & NV4_PFIFO_ENABLE)
                    nv_pfifo_reset(d);
                if (disabled & NV10_PVIDEO_ENABLE)
                    nv10_pvideo_reset(d);
                if (disabled & NV4_PGRAPH_ENABLE)
                    nv_pgraph_reset(d);
            }
            nv_pfifo_service(d);
            break;
        }
        default: break;
    }
}

const nv_register_block_t nv_pmc_registers = { 0x000000, 0x000fff, nv_pmc_read, nv_pmc_write };
