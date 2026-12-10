/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 master control (PMC): enables and
 *          interrupts.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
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
    uint32_t pending = d->pmc_soft_intr;

    for (const nv_interrupt_t *source = d->chip->pmc_interrupts; source->mask; source++)
        if ((!source->gate || nv_pmc_enabled(d, source->gate)) && source->pending(d))
            pending |= source->mask;
    return pending;
}

/* INTA: INTR_EN_0 bit 0 lets the engines' interrupts through, bit 1 the software one. */
static int
nv4_pmc_asserted(const nv_t *d)
{
    const uint32_t pending = nv4_pmc_intr(d);

    return ((d->pmc_intr_enable & 1) && (pending & 0x7fffffff)) || ((d->pmc_intr_enable & 2) && (pending >> 31));
}

void
nv_pmc_update_irq(nv_t *d)
{
    const int asserted = nv4_pmc_asserted(d);
    if ((d->trace || d->trace_bus) && d->trace_irq_level != asserted) {
        always_log("NV IRQ INTA level=%d pending=%08x\n", asserted, nv4_pmc_intr(d));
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
        case NV3_PMC_BOOT_0:
            return d->chip->pmc_boot;
        case NV3_PMC_INTR:
            return nv4_pmc_intr(d);
        case NV3_PMC_INTR_ENABLE:
            return d->pmc_intr_enable;
        // envytools pmc.rst, INTR_LINE_HOST: on NV1 to GF100, 0 while INTA is driven, 1 while it is not
        case NV3_PMC_INTR_LINE:
            return !nv4_pmc_asserted(d);
        case NV3_PMC_ENABLE:
            return d->pmc_enable;
        default:
            return 0;
    }
}

void
nv_pmc_write(nv_t *d, uint32_t addr, uint32_t value)
{
    const nv_engines_t *engines = d->chip->engines;
    switch (addr) {
        case NV3_PMC_INTR:
            if (d->chip->pmc_soft_intr) {
                d->pmc_soft_intr = value & 0x80000000u;
                nv_pmc_update_irq(d);
            }
            break;
        case NV3_PMC_INTR_ENABLE:
            d->pmc_intr_enable = value & 3;
            nv_pmc_update_irq(d);
            break;
        case NV3_PMC_ENABLE:
            {
                nv_ptimer_update(d);
                const uint32_t disabled = d->pmc_enable & ~value;
                d->pmc_enable           = value;
                nv_ptimer_schedule(d);
                if (d->chip->pmc_resets) {
                    if ((disabled & NV4_PFIFO_ENABLE) && engines->fifo_reset)
                        engines->fifo_reset(d);
                    if ((disabled & NV10_PVIDEO_ENABLE) && d->chip->pvideo)
                        d->chip->pvideo->reset(d);
                    if ((disabled & NV4_PGRAPH_ENABLE) && engines->graph_reset)
                        engines->graph_reset(d);
                }
                if (engines->fifo_service)
                    engines->fifo_service(d);
                break;
            }
        default:
            break;
    }
}

const nv_register_block_t nv_pmc_registers = { 0x000000, 0x000fff, nv_pmc_read, nv_pmc_write };
