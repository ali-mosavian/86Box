/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI register file: a chip's register space dispatched to the
 *          blocks that model it. A block claims a range of offsets; a
 *          declared register, with its reset value and writable bits,
 *          keeps what is written; any other offset keeps what is
 *          written as well, and the trace marks the first access to it,
 *          a gap a run has found. The same file serves an index space
 *          behind a window, such as the PLL registers behind
 *          CLOCK_CNTL_INDEX and CLOCK_CNTL_DATA.
 *
 *          Accesses are dwords with byte lanes: the guides allow byte
 *          and word accesses to the configuration and display
 *          registers, and drivers make them (RAGE 128 PRO Register
 *          Reference Guide, Accessing Bytes, Words, and Dwords, Table
 *          2-2, p. 2-7), so a partial write changes only its lanes.
 *          A chip with a command FIFO is offered each dword the host
 *          writes first, and makes the writes it holds later.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "vid_ati.h"

#define DECLARED (1 << 0) /* the chip declares the register */
#define SEEN     (1 << 1) /* an undeclared register already traced */

static uint32_t
lanes(uint32_t off, unsigned size)
{
    return ((size >= 4) ? 0xffffffffu : ((1u << (size * 8)) - 1)) << ((off & 3) * 8);
}

void
ati_regs_span(uint32_t mask, uint32_t *first, unsigned *size)
{
    *first = 0;
    *size  = 0;
    while (!(mask & 0xff)) {
        mask >>= 8;
        (*first)++;
    }
    while (mask & 0xff) {
        mask >>= 8;
        (*size)++;
    }
}

static const ati_regs_block_t *
claimant(const ati_regs_t *regs, uint32_t off)
{
    return regs->claim[off >> 2];
}

/* An access to a register no block models: the first to an undeclared
   one is reported. */
static int
unclaimed(ati_regs_t *regs, uint32_t off)
{
    uint8_t *flags = &regs->flags[off >> 2];

    if (*flags & (DECLARED | SEEN))
        return 0;
    *flags |= SEEN;
    return 1;
}

static void
trace(ati_regs_t *regs, ati_trace_path_t path, int write, uint32_t off, uint32_t val, uint32_t mask, int gap)
{
    uint32_t first;
    unsigned size;

    if (!regs->trace || !regs->trace->on || !mask)
        return;
    ati_regs_span(mask, &first, &size);
    ati_trace_access(regs->trace, path, write, off + first, size, (val & mask) >> (first * 8), gap);
}

int
ati_regs_init(ati_regs_t *regs, uint32_t size, const ati_regs_table_t *const *tables, unsigned ntables, void *priv)
{
    const uint32_t dwords = size >> 2;

    memset(regs, 0x00, sizeof(ati_regs_t));
    regs->size     = size;
    regs->tables   = tables;
    regs->ntables  = ntables;
    regs->priv     = priv;
    regs->claim    = calloc(dwords, sizeof(const ati_regs_block_t *));
    regs->flags    = calloc(dwords, sizeof(uint8_t));
    regs->writable = malloc(dwords * sizeof(uint32_t));
    regs->store    = calloc(dwords, sizeof(uint32_t));
    if (!regs->claim || !regs->flags || !regs->writable || !regs->store) {
        ati_regs_close(regs);
        return 0;
    }

    /* The first block listed for an offset claims it: claim from the last
       to the first. */
    for (unsigned t = ntables; t-- > 0;) {
        for (unsigned b = tables[t]->nblocks; b-- > 0;) {
            const ati_regs_block_t *block = &tables[t]->blocks[b];

            for (uint32_t off = block->first & ~3u; (off <= block->last) && (off < size); off += 4)
                regs->claim[off >> 2] = block;
        }
    }
    for (uint32_t i = 0; i < dwords; i++)
        regs->writable[i] = 0xffffffff;
    for (unsigned t = 0; t < ntables; t++) {
        for (unsigned i = 0; i < tables[t]->ndefs; i++) {
            const uint32_t d = (tables[t]->defs[i].off & (size - 1)) >> 2;

            regs->writable[d] = tables[t]->defs[i].writable;
            regs->flags[d] |= DECLARED;
        }
    }
    ati_regs_reset(regs);
    return 1;
}

void
ati_regs_close(ati_regs_t *regs)
{
    free(regs->claim);
    free(regs->flags);
    free(regs->writable);
    free(regs->store);
    regs->claim    = NULL;
    regs->flags    = NULL;
    regs->writable = NULL;
    regs->store    = NULL;
}

void
ati_regs_reset(ati_regs_t *regs)
{
    memset(regs->store, 0x00, (regs->size >> 2) * sizeof(uint32_t));
    for (unsigned t = 0; t < regs->ntables; t++) {
        for (unsigned i = 0; i < regs->tables[t]->ndefs; i++)
            regs->store[(regs->tables[t]->defs[i].off & (regs->size - 1)) >> 2] = regs->tables[t]->defs[i].reset;
    }
}

uint32_t
ati_regs_stored(const ati_regs_t *regs, uint32_t off)
{
    return regs->store[(off & (regs->size - 1)) >> 2];
}

void
ati_regs_store(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    const uint32_t d = (off & (regs->size - 1)) >> 2;
    const uint32_t w = mask & regs->writable[d];

    regs->store[d] = (regs->store[d] & ~w) | (val & w);
}

uint32_t
ati_regs_read(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t mask)
{
    const ati_regs_block_t *block;
    uint32_t                val;
    int                     gap = 0;

    off &= (regs->size - 1) & ~3u;
    block = claimant(regs, off);
    if (!block || !block->read || !block->read(regs, off, mask, &val)) {
        val = regs->store[off >> 2];
        gap = unclaimed(regs, off);
    }
    trace(regs, path, 0, off, val, mask, gap);
    return val;
}

void
ati_regs_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask)
{
    const ati_regs_block_t *block;
    int                     gap = 0;

    off &= (regs->size - 1) & ~3u;
    block = claimant(regs, off);
    val &= mask;
    if (!block || !block->write || !block->write(regs, off, val, mask)) {
        ati_regs_store(regs, off, val, mask);
        gap = unclaimed(regs, off);
    }
    trace(regs, path, 1, off, val, mask, gap);
}

void
ati_regs_host_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask)
{
    off &= (regs->size - 1) & ~3u;
    if (!regs->queue || !regs->queue(regs, path, off, val & mask, mask))
        ati_regs_write(regs, path, off, val, mask);
}

/* An access that crosses a dword goes a byte at a time, as the bus splits
   it. */
uint32_t
ati_regs_cpu_read(ati_regs_t *regs, ati_trace_path_t path, uint32_t addr, unsigned size)
{
    uint32_t val = 0;

    if (((addr & 3) + size) > 4) {
        for (unsigned i = 0; i < size; i++)
            val |= ati_regs_cpu_read(regs, path, addr + i, 1) << (i * 8);
        return val;
    }
    return (ati_regs_read(regs, path, addr, lanes(addr, size)) & lanes(addr, size)) >> ((addr & 3) * 8);
}

void
ati_regs_cpu_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t addr, uint32_t val, unsigned size)
{
    if (((addr & 3) + size) > 4) {
        for (unsigned i = 0; i < size; i++)
            ati_regs_cpu_write(regs, path, addr + i, (val >> (i * 8)) & 0xff, 1);
        return;
    }
    ati_regs_host_write(regs, path, addr, val << ((addr & 3) * 8), lanes(addr, size));
}
