/*
 * 86Box NVIDIA NV4 to NV15 master control (PMC): enables and interrupts.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/pci.h>
#include <86box/timer.h>
#include "vid_nv.h"

static uint32_t
nv4_pmc_intr(const nv_t *d)
{
    const uint32_t fifo = (d->fifo.intr & d->fifo.intr_enable) ? 0x100 : 0;
    const uint32_t graph = (d->graph.intr & d->graph.intr_enable) ? 0x1000 : 0;
    const uint32_t timer = (d->pmc_enable & NV4_PTIMER_ENABLE) &&
                           (d->ptimer_intr & d->ptimer_intr_enable) ? NV4_PTIMER_IRQ : 0;
    const uint32_t crtc = (d->pcrtc_intr & d->pcrtc_intr_enable) ? NV4_PCRTC_ENABLE : 0;
    const uint32_t video = (d->pmc_enable & NV10_PVIDEO_ENABLE) &&
                           (d->pvideo.intr & d->pvideo.intr_enable) ? NV10_PVIDEO_IRQ : 0;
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
nv_pmc_read(const nv_t *d, uint32_t addr)
{
    switch (addr) {
        case 0: return d->board->pmc_boot;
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
            if (d->board->chipset >= 0x10) {
                if (disabled & NV4_PFIFO_ENABLE)
                    nv_pfifo_reset(&d->fifo);
                if (disabled & NV10_PVIDEO_ENABLE)
                    nv10_pvideo_reset(d);
                if (disabled & NV4_PGRAPH_ENABLE) {
                    timer_disable(&d->graph_event);
                    memset(&d->graph, 0, sizeof(d->graph));
                    d->graph_map.active = 0;
                    d->trace_method_blocked = 0;
                }
            }
            nv_pfifo_service(d);
            break;
        }
        default: break;
    }
}
