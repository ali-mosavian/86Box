/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the GUI and video DMA channels. Each
 *          moves the bytes a descriptor table lists between two places
 *          of the chip's address space (vid_ati_radeon_mc.c) or its
 *          registers. A write of a table's address to the channel's
 *          TABLE_ADDR queues the table; the channel runs its descriptors
 *          in turn up to the one marked EOL, then raises its interrupt
 *          unless that descriptor's INTDIS is set [1].
 *
 *          A descriptor is four dwords, in the order of the registers
 *          that show the one running: the source address, the
 *          destination address, the command, and a reserved dword [1]
 *          (modeled on the Rage 128's bus master tables, whose four
 *          dwords match its BM_ registers the same way). The command
 *          holds the byte count [20:0], the source and destination
 *          byte swaps [23:22] and [25:24], whether either address is in
 *          register space (SAS 26, DAS 27) and holds still (SAIC 28,
 *          DAIC 29), INTDIS 30 and EOL 31 [1].
 *
 *          The channels run a table as soon as it is queued, so their
 *          queues are always empty: DMA_*_STATUS.DTAQ_AVAIL reads the
 *          queue's depth. Catalyst 6.2's Windows 98 VXD waits for 2 on
 *          the GUI channel and 8 on the video one before it starts the
 *          engines on an R100-family chip (RE: ATI2VXAG.VXD, the wait
 *          for both channels' idle; its R200 path waits for 8 on the GUI
 *          channel). The registry value EnableUseGUIForVIDDMA moves its
 *          video transfers to the GUI channel. LAST_TABLE_NUM and
 *          CURRENT_TABLE_NUM count the tables queued, modulo the depth
 *          (modeled).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: DMA_GUI_TABLE_ADDR
 *              to DMA_GUI_ACT_DSCRPTR (pp. 2-135 to 2-137), GEN_INT_STATUS
 *              GUIDMA_STAT and VIDDMA_STAT (p. 2-87).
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
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define TABLE_ADDR          0xfffffff0 /* TABLE_ADDR [31:4] */

#define BYTE_COUNT          0x001fffff /* the command */
#define SRC_SWAP_SHIFT      22
#define DST_SWAP_SHIFT      24
#define SAS                 0x04000000
#define DAS                 0x08000000
#define SAIC                0x10000000
#define DAIC                0x20000000
#define INTDIS              0x40000000
#define EOL                 0x80000000

#define LAST_TABLE_SHIFT    8 /* the status */
#define CURRENT_TABLE_SHIFT 12
#define STATUS_RW           0x00d00000 /* ABORT_EN 20, the table fetch's SWAP [23:22] */
#define STATUS_SWAP_SHIFT   22

/* A table longer than this has lost its EOL: the channel gives up. */
#define MAX_DESCRIPTORS 0x10000
#define CHUNK           4096 /* bytes moved at a time */

/* What sets each channel apart, by channel. */
static const struct {
    uint32_t base;  /* its TABLE_ADDR */
    uint32_t depth; /* its queue's entries */
    uint32_t event; /* its interrupt */
} channels[RADEON_DMA_CHANNELS] = {
    { RADEON_DMA_GUI_TABLE_ADDR, 2, RADEON_INT_GUIDMA },
    { RADEON_DMA_VID_TABLE_ADDR, 8, RADEON_INT_VIDDMA },
};

/* A dword's bytes swapped as a swap field asks: 1 within each half, 2 end
   for end, 3 the halves [1]. */
static uint32_t
swap(uint32_t v, unsigned mode)
{
    switch (mode & 3) {
        case 1:
            return ((v & 0x00ff00ff) << 8) | ((v >> 8) & 0x00ff00ff);
        case 2:
            return (v << 24) | ((v & 0xff00) << 8) | ((v >> 8) & 0xff00) | (v >> 24);
        case 3:
            return (v << 16) | (v >> 16);
        default:
            return v;
    }
}

static unsigned
channel_at(uint32_t off)
{
    return (off >= RADEON_DMA_VID_TABLE_ADDR) ? 1 : 0;
}

/* n bytes from the side at addr, the source with reg and hold as the
   command gives them, into buf; o bytes into the transfer. */
static void
fetch(radeon_t *dev, uint32_t addr, int reg, int hold, uint32_t o, uint32_t *buf, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4) {
        const uint32_t at = hold ? addr : (addr + o + i);

        if (reg)
            buf[i >> 2] = ati_regs_read(&dev->regs, ATI_TRACE_ENGINE, at, 0xffffffff);
        else if (hold)
            radeon_mc_read(dev, at, (uint8_t *) &buf[i >> 2], 4);
    }
    if (!reg && !hold)
        radeon_mc_read(dev, addr + o, (uint8_t *) buf, n);
}

static void
put(radeon_t *dev, uint32_t addr, int reg, int hold, uint32_t o, const uint32_t *buf, uint32_t n)
{
    if (!reg && !hold) {
        radeon_mc_write(dev, addr + o, (const uint8_t *) buf, n);
        return;
    }
    for (uint32_t i = 0; i < n; i += 4) {
        const uint32_t at = hold ? addr : (addr + o + i);

        if (reg)
            ati_regs_write(&dev->regs, ATI_TRACE_ENGINE, at, buf[i >> 2], 0xffffffff);
        else
            radeon_mc_write(dev, at, (const uint8_t *) &buf[i >> 2], 4);
    }
}

/* One descriptor's bytes, a dword at a time. A count that is not a
   multiple of four moves its last dword whole (modeled). */
static void
run_descriptor(radeon_t *dev, uint32_t src, uint32_t dst, uint32_t command)
{
    const uint32_t count = ((command & BYTE_COUNT) + 3) & ~3u;
    uint32_t       buf[CHUNK / 4];

    for (uint32_t o = 0; o < count; o += CHUNK) {
        const uint32_t n = MIN(count - o, CHUNK);

        fetch(dev, src, !!(command & SAS), !!(command & SAIC), o, buf, n);
        for (uint32_t i = 0; i < (n >> 2); i++)
            buf[i] = swap(swap(buf[i], command >> SRC_SWAP_SHIFT), command >> DST_SWAP_SHIFT);
        put(dev, dst, !!(command & DAS), !!(command & DAIC), o, buf, n);
    }
}

/* A queued table, run to its EOL. The registers are left showing its
   last descriptor as it ended: the addresses past its bytes, none left. */
static void
run_table(radeon_t *dev, unsigned ch, uint32_t table)
{
    const unsigned fetch_swap = ati_regs_stored(&dev->regs, channels[ch].base + RADEON_DMA_STATUS) >> STATUS_SWAP_SHIFT;

    dev->dma[ch].tables++;
    for (unsigned n = 0; n < MAX_DESCRIPTORS; n++) {
        const uint32_t at = table + n * 16;
        uint32_t       d[3];

        radeon_mc_read(dev, at, (uint8_t *) d, sizeof(d));
        for (unsigned i = 0; i < 3; i++)
            d[i] = swap(d[i], fetch_swap);
        run_descriptor(dev, d[0], d[1], d[2]);
        dev->dma[ch].act     = at;
        dev->dma[ch].src     = d[0] + ((d[2] & SAIC) ? 0 : (d[2] & BYTE_COUNT));
        dev->dma[ch].dst     = d[1] + ((d[2] & DAIC) ? 0 : (d[2] & BYTE_COUNT));
        dev->dma[ch].command = d[2] & ~BYTE_COUNT;
        if (d[2] & EOL) {
            if (!(d[2] & INTDIS))
                radeon_irq_raise(dev, channels[ch].event);
            return;
        }
    }
}

static int
radeon_dma_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;
    const unsigned  ch  = channel_at(off);
    const uint32_t  num = (dev->dma[ch].tables + channels[ch].depth - 1) % channels[ch].depth;

    (void) mask;
    switch (off - channels[ch].base) {
        case RADEON_DMA_SRC_ADDR:
            *val = dev->dma[ch].src;
            return 1;
        case RADEON_DMA_DST_ADDR:
            *val = dev->dma[ch].dst;
            return 1;
        case RADEON_DMA_COMMAND:
            *val = dev->dma[ch].command;
            return 1;
        case RADEON_DMA_STATUS:
            *val = ati_regs_stored(regs, off) | channels[ch].depth;
            if (dev->dma[ch].tables)
                *val |= (num << LAST_TABLE_SHIFT) | (num << CURRENT_TABLE_SHIFT);
            return 1;
        case RADEON_DMA_ACT_DSCRPTR:
            *val = dev->dma[ch].act;
            return 1;
        default: /* TABLE_ADDR is write only */
            *val = 0;
            return 1;
    }
}

static int
radeon_dma_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t      *dev = (radeon_t *) regs->priv;
    const unsigned ch  = channel_at(off);

    switch (off - channels[ch].base) {
        case 0: /* TABLE_ADDR; its CP_SYNC has nothing to wait for */
            if (mask == 0xffffffff)
                run_table(dev, ch, val & TABLE_ADDR);
            return 1;
        case RADEON_DMA_STATUS:
            ati_regs_store(regs, off, val, mask);
            return 1;
        default: /* the rest are read only */
            return 1;
    }
}

static const ati_regs_block_t dma_blocks[] = {
    { RADEON_DMA_GUI_TABLE_ADDR, RADEON_DMA_GUI_TABLE_ADDR + RADEON_DMA_ACT_DSCRPTR, radeon_dma_read, radeon_dma_write },
    { RADEON_DMA_VID_TABLE_ADDR, RADEON_DMA_VID_TABLE_ADDR + RADEON_DMA_ACT_DSCRPTR, radeon_dma_read, radeon_dma_write },
};

static const ati_regs_def_t dma_defs[] = {
    { RADEON_DMA_GUI_TABLE_ADDR + RADEON_DMA_STATUS, 0, STATUS_RW },
    { RADEON_DMA_VID_TABLE_ADDR + RADEON_DMA_STATUS, 0, STATUS_RW },
};

const ati_regs_table_t radeon_dma_regs = {
    dma_blocks, sizeof(dma_blocks) / sizeof(dma_blocks[0]), dma_defs, sizeof(dma_defs) / sizeof(dma_defs[0])
};

void
radeon_dma_reset(radeon_t *dev)
{
    for (unsigned ch = 0; ch < RADEON_DMA_CHANNELS; ch++) {
        dev->dma[ch].src     = 0;
        dev->dma[ch].dst     = 0;
        dev->dma[ch].command = 0;
        dev->dma[ch].act     = 0;
        dev->dma[ch].tables  = 0;
    }
}
