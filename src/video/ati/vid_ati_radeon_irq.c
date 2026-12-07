/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the interrupt block. GEN_INT_STATUS
 *          latches the events of the chip's blocks, each in its own bit;
 *          writing a 1 to a bit acknowledges it. GEN_INT_CNTL enables
 *          them, bit for bit, onto the PCI INTA line, which is asserted
 *          while any enabled event is latched. A block raises its event
 *          with radeon_irq_raise.
 *
 *          GUI_IDLE_STAT reads 1 at reset, and a board left idle reads
 *          00080C07h: the vertical blank, line and sync events and the
 *          second head's hot plug and sync-difference events latched,
 *          and the engine idle (hardware-evidence.md, RV100 dump).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: GEN_INT_CNTL
 *              and GEN_INT_STATUS (pp. 2-84 to 2-88).
 *
 *          [2] Linux drivers/gpu/drm/radeon/r100.c (GPL-2.0),
 *              r100_irq_set and r100_irq_ack: the same enables and
 *              acknowledges.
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
#include <86box/mem.h>
#include <86box/pci.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

/* SW_INT_SET [26] raises SW_INT [25], which SW_INT_AK, the same bit as
   SW_INT, acknowledges [1]. */
#define GEN_INT_SW_SET 0x04000000

static void
radeon_irq_update(radeon_t *dev)
{
    if (ati_regs_stored(&dev->regs, RADEON_GEN_INT_CNTL) & dev->int_status)
        pci_set_irq(dev->pci_slot, PCI_INTA, &dev->irq_state);
    else
        pci_clear_irq(dev->pci_slot, PCI_INTA, &dev->irq_state);
}

void
radeon_irq_raise(radeon_t *dev, uint32_t events)
{
    dev->int_status |= events & RADEON_INT_EVENTS;
    radeon_irq_update(dev);
}

static int
radeon_int_status_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) off;
    (void) mask;
    *val = dev->int_status;
    return 1;
}

static int
radeon_int_status_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    (void) off;
    val &= mask;
    dev->int_status &= ~(val & RADEON_INT_EVENTS);
    if (val & GEN_INT_SW_SET)
        dev->int_status |= RADEON_INT_SW;
    radeon_irq_update(dev);
    return 1;
}

static int
radeon_int_cntl_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    radeon_irq_update(dev);
    return 1;
}

static const ati_regs_block_t irq_blocks[] = {
    { RADEON_GEN_INT_CNTL,   RADEON_GEN_INT_CNTL,   NULL,                   radeon_int_cntl_write   },
    { RADEON_GEN_INT_STATUS, RADEON_GEN_INT_STATUS, radeon_int_status_read, radeon_int_status_write },
};

/* Every enable resets to 0 [1]. */
static const ati_regs_def_t irq_defs[] = {
    { RADEON_GEN_INT_CNTL, 0, RADEON_INT_EVENTS },
};

const ati_regs_table_t radeon_irq_regs = {
    irq_blocks, sizeof(irq_blocks) / sizeof(irq_blocks[0]), irq_defs, sizeof(irq_defs) / sizeof(irq_defs[0])
};

void
radeon_irq_reset(radeon_t *dev)
{
    dev->int_status = RADEON_INT_GUI_IDLE;
    radeon_irq_update(dev);
}
