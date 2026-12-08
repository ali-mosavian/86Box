/*
 * 86Box NVIDIA RIVA 128 (NV3) PFIFO: the PIO pusher and CACHE0 and CACHE1,
 * RAMHT lookups, the RAMRO error log, RAMFC channel switches, the DMA
 * pusher and the puller feeding PGRAPH. The pusher's checks and RAMRO's
 * format follow envytools hwtest/pfifo.cc, the puller its
 * docs/hw/fifo/puller.rst.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

#define NV3_PFIFO_BASE     0x2000u
#define NV3_PFIFO_USER     0x800000u
#define NV3_CONTEXT_ENGINE (1u << 23) /* the object is PGRAPH's, not software's */

/* PFIFO registers, from its base */
enum {
    NV3_PFIFO_WAIT_RETRY    = 0x040,
    NV3_PFIFO_CACHE_ERROR   = 0x080,
    NV3_PFIFO_INTR          = 0x100,
    NV3_PFIFO_INTR_ENABLE   = 0x140,
    NV3_PFIFO_CONFIG_0      = 0x200,
    NV3_PFIFO_RAMHT         = 0x210,
    NV3_PFIFO_RAMFC         = 0x214,
    NV3_PFIFO_RAMRO         = 0x218,
    NV3_PFIFO_RUNOUT_STATUS = 0x400,
    NV3_PFIFO_RUNOUT_PUT    = 0x410,
    NV3_PFIFO_RUNOUT_GET    = 0x420,
    NV3_PFIFO_CACHES        = 0x500,
    NV3_PFIFO_DEVICE        = 0x800,
    NV3_CACHE0_PUSH0        = 0x1000,
    NV3_CACHE0_PUSH1        = 0x1004,
    NV3_CACHE0_PUT          = 0x1010,
    NV3_CACHE0_STATUS       = 0x1014,
    NV3_CACHE0_PULL0        = 0x1040,
    NV3_CACHE0_GET          = 0x1070,
    NV3_CACHE0_CONTEXT      = 0x1080,
    NV3_CACHE0_ADDRESS      = 0x1100,
    NV3_CACHE0_DATA         = 0x1104,
    NV3_CACHE1_PUSH0        = 0x1200,
    NV3_CACHE1_PUSH1        = 0x1204,
    NV3_CACHE1_PUT          = 0x1210,
    NV3_CACHE1_STATUS       = 0x1214,
    NV3_CACHE1_DMA_STATE    = 0x1218,
    NV3_CACHE1_DMA_CONTROL  = 0x1220,
    NV3_CACHE1_DMA_COUNT    = 0x1224,
    NV3_CACHE1_DMA_GET      = 0x1228,
    NV3_CACHE1_DMA_TARGET   = 0x122c,
    NV3_CACHE1_TLB_TAG      = 0x1230,
    NV3_CACHE1_TLB_PTE      = 0x1234,
    NV3_CACHE1_PAGE_TABLE   = 0x1238,
    NV3_CACHE1_PULL0        = 0x1240,
    NV3_CACHE1_PULL1        = 0x1250,
    NV3_CACHE1_GET          = 0x1270,
    NV3_CACHE1_CONTEXT      = 0x1280, /* a subchannel's every 10h */
    NV3_CACHE1_ENTRIES_32   = 0x1300, /* address and data of each entry */
    NV3_CACHE1_ENTRIES_64   = 0x1400
};

#define NV3_INTR_CACHE_ERROR  (1u << 0)
#define NV3_INTR_RUNOUT       (1u << 4)
#define NV3_INTR_RUNOUT_FULL  (1u << 8)
#define NV3_INTR_DMA_PUSHER   (1u << 12)
#define NV3_INTR_DMA_PTE      (1u << 16)
#define NV3_PULL0_HASH_FAIL   (1u << 4)
#define NV3_PULL0_SOFTWARE    (1u << 8)
#define NV3_PULL1_CONTEXT     (1u << 4)  /* the contexts changed since the channel was loaded */
#define NV3_PULLS_PER_SERVICE (1u << 20) /* bounds a puller that keeps feeding itself */

/* Why a write ran out into RAMRO. */
enum {
    NV3_RUNOUT_ILLEGAL_ACCESS     = 0,
    NV3_RUNOUT_NO_CACHE           = 1,
    NV3_RUNOUT_CACHE_RAN_OUT      = 2,
    NV3_RUNOUT_FREE_COUNT_OVERRUN = 3,
    NV3_RUNOUT_RESERVED_ACCESS    = 5
};

static uint32_t
nv3_ramin_read(nv_t *d, uint32_t offset)
{
    return nv_ramin_readl(d, offset & ~3u);
}

static void
nv3_ramin_write(nv_t *d, uint32_t offset, uint32_t value)
{
    nv_pfb_vram_writel(d, nv_ramin_address(d, offset & ~3u), value);
}

static unsigned
nv3_cache1_entries(const nv_t *d)
{
    return d->chip->fifo_cache1_entries;
}

static unsigned
nv3_pointer_bits(const nv_t *d)
{
    return nv3_cache1_entries(d) == 64 ? 7 : 5;
}

static uint32_t
nv3_pointer_mask(const nv_t *d)
{
    return ((1u << nv3_pointer_bits(d)) - 1) << 2;
}

/* The Gray-code pointer after `pointer`, of `bits` bits above bit 2. */
static uint32_t
nv3_gray_next(uint32_t pointer, unsigned bits)
{
    uint32_t value = pointer >> 2;

    if (value == 1u << (bits - 1))
        return 0;
    for (unsigned bit = bits - 1; bit > 0; bit--) {
        if (value == 1u << (bit - 1))
            return pointer ^ (1u << (2 + bit));
        if (value & (1u << bit))
            value ^= 3u << (bit - 1);
    }
    return pointer ^ 4;
}

static uint32_t
nv3_gray_linear(uint32_t pointer, unsigned bits)
{
    uint32_t linear = 0, value = pointer >> 2;

    for (unsigned bit = bits - 1; bit > 0; bit--) {
        if (value & (1u << bit)) {
            value ^= 3u << (bit - 1);
            linear ^= 4u << bit;
        }
    }
    if (value & 1)
        linear ^= 4;
    return linear;
}

/* The entry register a CACHE1 pointer names. The RIVA 128ZX's 7-bit pointer runs over 64 entries: the ring's
   phase folds in its binary order before the register's Gray code. */
static unsigned
nv3_cache1_slot(const nv_t *d, uint32_t pointer)
{
    const unsigned index = (nv3_gray_linear(pointer, nv3_pointer_bits(d)) >> 2) & (nv3_cache1_entries(d) - 1);

    return index ^ (index >> 1);
}

static unsigned
nv3_cache1_free_entries(const nv_t *d)
{
    const nv3_fifo_t *f        = &d->nv3.fifo;
    const unsigned    get      = nv3_gray_linear(f->cache1_get, nv3_pointer_bits(d));
    const unsigned    put      = nv3_gray_linear(f->cache1_put, nv3_pointer_bits(d));
    const unsigned    occupied = ((put - get) & nv3_pointer_mask(d)) >> 2;
    const unsigned    capacity = d->chip->fifo_cache1_free;

    return occupied < capacity ? capacity - occupied : 0;
}

static int
nv3_cache1_empty(const nv3_fifo_t *f)
{
    return f->cache1_get == f->cache1_put;
}

static uint32_t
nv3_ramro_size(const nv3_fifo_t *f)
{
    return (f->ramro & 0x10000) ? 0x2000 : 0x200;
}

static int
nv3_ramro_empty(const nv3_fifo_t *f)
{
    return f->runout_get == f->runout_put;
}

static uint32_t
nv3_current_channel(const nv3_fifo_t *f)
{
    return f->cache1_push1 & 0x7f;
}

/* USER FREE: free CACHE1 entries times four. */
static uint32_t
nv3_free_count(const nv_t *d, uint32_t channel)
{
    const nv3_fifo_t *f = &d->nv3.fifo;

    if (f->cache1_runout)
        return 0;
    if (channel != nv3_current_channel(f) || !(f->cache1_push0 & 1))
        return nv3_ramro_empty(f) ? d->chip->fifo_cache1_free * 4 : 0;
    return nv3_cache1_free_entries(d) * 4;
}

static uint32_t *
nv3_dma_register(nv3_fifo_t *f, uint32_t reg)
{
    return &f->cache1_dma[(reg - NV3_CACHE1_DMA_STATE) >> 2];
}

/* A reset clears every register but CACHE1's entries. */
void
nv3_pfifo_reset(nv_t *d)
{
    nv3_fifo_t *f     = &d->nv3.fifo;
    nv3_fifo_t  reset = { 0 };

    timer_disable(&d->dma_event);
    memcpy(reset.cache1_address, f->cache1_address, sizeof(reset.cache1_address));
    memcpy(reset.cache1_data, f->cache1_data, sizeof(reset.cache1_data));
    reset.ramfc = 0x1c00;
    reset.ramro = 0x1e00;
    *f          = reset;
}

int
nv3_pfifo_pending(const nv_t *d)
{
    return (d->nv3.fifo.intr & d->nv3.fifo.intr_enable) != 0;
}

/* The object context RAMHT holds for `handle` on `channel`; whether it does. */
static int
nv3_ramht_lookup(nv_t *d, uint32_t handle, uint32_t channel, uint32_t *context)
{
    const nv3_fifo_t *f      = &d->nv3.fifo;
    const uint32_t    size   = 0x1000u << ((f->ramht >> 16) & 3);
    const uint32_t    base   = f->ramht & 0xf000;
    const uint32_t    bucket = size / 256;
    const uint32_t    hash   = ((handle ^ (handle >> 8) ^ (handle >> 16) ^ (handle >> 24)) & 0xff) ^ (channel & 0x7f);

    for (uint32_t offset = 0; offset < bucket; offset += 8) {
        const uint32_t entry = base + hash * bucket + offset;
        const uint32_t ctx   = nv3_ramin_read(d, entry + 4);

        if (nv3_ramin_read(d, entry) == handle && ((ctx >> 24) & 0x7f) == (channel & 0x7f)) {
            *context = ctx;
            return 1;
        }
    }
    return 0;
}

/* A write or read the caches do not take, logged in RAMRO when it interrupts. */
static void
nv3_runout(nv_t *d, uint32_t address, uint32_t value, unsigned reason, int read, unsigned lanes, int interrupt)
{
    nv3_fifo_t    *f    = &d->nv3.fifo;
    const uint32_t next = (f->runout_put + 8) & (nv3_ramro_size(f) - 8);

    if (((address >> 16) & 0x7f) == nv3_current_channel(f))
        f->cache1_runout = 1;
    if (interrupt)
        f->intr |= NV3_INTR_RUNOUT;
    if (next == f->runout_get) {
        if (interrupt)
            f->intr |= NV3_INTR_RUNOUT_FULL;
        return;
    }
    if (interrupt) {
        const uint32_t entry = (f->ramro & 0xfe00) + f->runout_put;
        nv3_ramin_write(d, entry,
                        (address & 0x7fffff) | (read ? 1u << 23 : 0) | ((~lanes & 0xfu) << 24) | (reason << 28));
        nv3_ramin_write(d, entry + 4, value);
    }
    f->runout_put = next;
}

/* CACHE1 moves to `channel`: the contexts go to the old channel's RAMFC entry (all of them if they changed) and come
   from the new one's. */
static void
nv3_switch_channel(nv_t *d, uint32_t channel)
{
    nv3_fifo_t    *f    = &d->nv3.fifo;
    const uint32_t old  = nv3_current_channel(f);
    const uint32_t base = f->ramfc & 0xfe00;

    for (unsigned i = 0; i < 8; i++)
        if (!i || (f->cache1_pull1 & NV3_PULL1_CONTEXT))
            nv3_ramin_write(d, base + old * 0x20 + i * 4, f->cache1_context[i]);
    f->cache1_push1 = (f->cache1_push1 & ~0x7fu) | (channel & 0x7f);
    for (unsigned i = 0; i < 8; i++)
        f->cache1_context[i] = nv3_ramin_read(d, base + channel * 0x20 + i * 4) & 0xffffff;
    f->cache1_pull1 &= ~NV3_PULL1_CONTEXT;
}

static void
nv3_push_cache1(nv_t *d, uint32_t address, uint32_t data)
{
    nv3_fifo_t    *f    = &d->nv3.fifo;
    const unsigned slot = nv3_cache1_slot(d, f->cache1_put);

    f->cache1_address[slot] = address & 0xfffc;
    f->cache1_data[slot]    = data;
    f->cache1_put           = nv3_gray_next(f->cache1_put, nv3_pointer_bits(d));
    if (d->trace)
        pclog("NV3 CACHE1 METHOD ch=%u method=%04x data=%08x\n", nv3_current_channel(f), address & 0xfffc, data);
}

/* The DMA pusher takes a word from system memory into CACHE1: a method header, or a method's data. It reads over
   PCI (target 2) or AGP (3), whose page table holds aperture addresses the bridge's GART translates; a VRAM target
   stops it. It looks GET up in its page table, then waits while the bus carries the words it was started on
   (nv3_push_dma_start). Returns whether it did something. */
static int
nv3_push_dma_word(nv_t *d)
{
    nv3_fifo_t *f         = &d->nv3.fifo;
    uint32_t   *control   = nv3_dma_register(f, NV3_CACHE1_DMA_CONTROL);
    uint32_t   *state     = nv3_dma_register(f, NV3_CACHE1_DMA_STATE);
    uint32_t   *remaining = nv3_dma_register(f, NV3_CACHE1_DMA_COUNT);

    if (!(*control & 1) || (f->intr & NV3_INTR_DMA_PTE))
        return 0;
    if (*remaining < 4 || (*nv3_dma_register(f, NV3_CACHE1_DMA_TARGET) & 3) < 2) {
        *control &= ~1u;
        if (*remaining >= 4)
            *state |= 1u << 30;
        else
            *state &= ~(1u << 30);
        f->intr |= NV3_INTR_DMA_PUSHER;
        return 1;
    }

    const uint32_t count = (*state >> 18) & 0x7ff;
    if (count && !nv3_cache1_free_entries(d))
        return 0;

    uint32_t      *get  = nv3_dma_register(f, NV3_CACHE1_DMA_GET);
    uint32_t      *tag  = nv3_dma_register(f, NV3_CACHE1_TLB_TAG);
    uint32_t      *pte  = nv3_dma_register(f, NV3_CACHE1_TLB_PTE);
    const uint32_t page = *get & 0xfffff000u;
    if (*tag != page) {
        // The resource manager puts the object's adjustment in GET.
        *pte = nv3_ramin_read(d, *nv3_dma_register(f, NV3_CACHE1_PAGE_TABLE) + (*get >> 12) * 4);
        *tag = page;
    }
    if (!(*pte & 1)) {
        *tag = 0xffffffffu;
        f->intr |= NV3_INTR_DMA_PTE;
        return 0;
    }
    if (timer_is_enabled(&d->dma_event))
        return 0;

    uint8_t bytes[4];
    nv_dma_bus_read(d, (*pte & 0xfffff000u) | (*get & 0xfff), bytes, 4);
    const uint32_t word = bytes[0] | ((uint32_t) bytes[1] << 8) | ((uint32_t) bytes[2] << 16) | ((uint32_t) bytes[3] << 24);
    *get += 4;
    *remaining -= 4;
    if (!count)
        *state = word & 0x1ffcfffc;
    else {
        const uint32_t method = *state & 0x1ffc;
        nv3_push_cache1(d, *state, word);
        *state = (*state & ~0x1ffc1ffcu) | ((count - 1) << 18) | ((method + 4) & 0x1ffc);
    }
    return 1;
}

/* Started, the pusher takes its words once the bus has carried them: DMA_COUNT bytes through DMA_TARGET. */
static void
nv3_push_dma_start(nv_t *d)
{
    nv3_fifo_t    *f     = &d->nv3.fifo;
    const uint32_t bytes = *nv3_dma_register(f, NV3_CACHE1_DMA_COUNT) & ~3u;
    const uint64_t delay = nv_bus_master(d, *nv3_dma_register(f, NV3_CACHE1_DMA_TARGET) & 3, bytes);
    if (delay)
        timer_set_delay_u64(&d->dma_event, delay);
}

/* CACHE_ERROR, which no write reaches: the pullers holding an error in their PULL0 status, CACHE0 in bit 0 and CACHE1
   in bit 4. An error clears with that status when the handler writes PULL0 again. mcService loops while bit 0 is set
   (NT4 nv3_mini, 9x nv3rm.vxd). */
static uint32_t
nv3_cache_errors(const nv3_fifo_t *f)
{
    const uint32_t error = NV3_PULL0_HASH_FAIL | NV3_PULL0_SOFTWARE;

    return ((f->cache0_pull0 & error) ? 0x01u : 0) | ((f->cache1_pull0 & error) ? 0x10u : 0);
}

static void
nv3_cache_error(nv_t *d, uint32_t status, int cache1)
{
    nv3_fifo_t *f = &d->nv3.fifo;

    f->intr |= NV3_INTR_CACHE_ERROR;
    if (cache1)
        f->cache1_pull0 |= status;
    else
        f->cache0_pull0 |= status;
}

static int
nv3_pull_cache0(nv_t *d)
{
    nv3_fifo_t    *f       = &d->nv3.fifo;
    const uint32_t channel = f->cache0_channel;
    const unsigned sub     = (f->cache0_address >> 13) & 7;
    const uint32_t method  = f->cache0_address & 0x1ffc;
    uint32_t       context = f->cache0_context;

    if (!(f->cache0_pull0 & 1) || f->cache0_put == f->cache0_get || (f->intr & NV3_INTR_CACHE_ERROR))
        return 0;
    if (!method) {
        uint32_t found;
        if (!nv3_ramht_lookup(d, f->cache0_data, channel, &found)) {
            nv3_cache_error(d, NV3_PULL0_HASH_FAIL, 0);
            return 0;
        }
        context = found & 0xffffff;
    }
    if (!(context & NV3_CONTEXT_ENGINE)) {
        nv3_cache_error(d, NV3_PULL0_SOFTWARE, 0);
        return 0;
    }
    if (!nv3_pgraph_accept(d, channel, sub, method, f->cache0_data, context))
        return 0;
    nv3_pgraph_submit(d, channel, sub, method, method ? f->cache0_data : context, context);
    f->cache0_context = context;
    f->cache0_get ^= 4;
    return 1;
}

static int
nv3_pull_cache1(nv_t *d)
{
    nv3_fifo_t *f = &d->nv3.fifo;

    if (!(f->cache1_pull0 & 1) || nv3_cache1_empty(f) || (f->intr & NV3_INTR_CACHE_ERROR))
        return 0;
    const unsigned slot    = nv3_cache1_slot(d, f->cache1_get);
    const uint32_t channel = nv3_current_channel(f);
    const unsigned sub     = (f->cache1_address[slot] >> 13) & 7;
    const uint32_t method  = f->cache1_address[slot] & 0x1ffc;
    const uint32_t data    = f->cache1_data[slot];

    if (!method) {
        uint32_t context;
        if (!nv3_ramht_lookup(d, data, channel, &context)) {
            nv3_cache_error(d, NV3_PULL0_HASH_FAIL, 1);
            return 0;
        }
        if (!(context & NV3_CONTEXT_ENGINE)) {
            nv3_cache_error(d, NV3_PULL0_SOFTWARE, 1);
            return 0;
        }
        if (!nv3_pgraph_accept(d, channel, sub, method, data, context))
            return 0;
        context &= 0xffffff;
        nv3_pgraph_submit(d, channel, sub, 0, context, context);
        f->cache1_context[sub] = context;
        f->cache1_pull1 |= NV3_PULL1_CONTEXT;
    } else {
        const uint32_t context = f->cache1_context[sub];
        if (!(context & NV3_CONTEXT_ENGINE)) {
            nv3_cache_error(d, NV3_PULL0_SOFTWARE, 1);
            return 0;
        }
        if (!nv3_pgraph_accept(d, channel, sub, method, data, context))
            return 0;
        nv3_pgraph_submit(d, channel, sub, method, data, context);
    }
    f->cache1_get = nv3_gray_next(f->cache1_get, nv3_pointer_bits(d));
    return 1;
}

/* Runs the pullers and the DMA pusher until the caches are empty or something stops them. */
void
nv3_pfifo_pull(nv_t *d)
{
    for (unsigned n = 0; n < NV3_PULLS_PER_SERVICE; n++)
        if (!nv3_pull_cache0(d) && !nv3_pull_cache1(d) && !nv3_push_dma_word(d))
            break;
    nv_pmc_update_irq(d);
}

/* The DMA timer: the bus has carried the words the pusher was started on. */
void
nv3_pfifo_dma_start(void *priv)
{
    nv3_pfifo_pull(priv);
}

static uint32_t
nv3_pfifo_read(nv_t *d, uint32_t addr, int completes)
{
    nv3_fifo_t    *f       = &d->nv3.fifo;
    const uint32_t reg     = addr - NV3_PFIFO_BASE;
    const uint32_t entries = nv3_cache1_entries(d) == 64 ? NV3_CACHE1_ENTRIES_64 : NV3_CACHE1_ENTRIES_32;

    (void) completes;
    if (reg >= NV3_CACHE1_CONTEXT && reg < NV3_CACHE1_CONTEXT + 0x80)
        return (reg & 0xf) ? 0 : f->cache1_context[(reg - NV3_CACHE1_CONTEXT) >> 4];
    if (reg >= entries && reg < entries + nv3_cache1_entries(d) * 8) {
        const unsigned i = (reg - entries) >> 3;
        return (reg & 4) ? f->cache1_data[i] : f->cache1_address[i];
    }
    if (reg >= NV3_CACHE1_DMA_STATE && reg <= NV3_CACHE1_PAGE_TABLE)
        return *nv3_dma_register(f, reg);
    switch (reg) {
        case NV3_PFIFO_WAIT_RETRY:
            return f->wait_retry;
        case NV3_PFIFO_CACHE_ERROR:
            return nv3_cache_errors(f);
        case NV3_PFIFO_INTR:
            return f->intr;
        case NV3_PFIFO_INTR_ENABLE:
            return f->intr_enable;
        case NV3_PFIFO_CONFIG_0:
            return f->config_0;
        case NV3_PFIFO_RAMHT:
            return f->ramht;
        case NV3_PFIFO_RAMFC:
            return f->ramfc;
        case NV3_PFIFO_RAMRO:
            return f->ramro;
        case NV3_PFIFO_RUNOUT_STATUS:
            {
                uint32_t status = nv3_ramro_empty(f) ? 0x10 : 0x01;
                if (f->runout_get == ((f->runout_put + 8) & (nv3_ramro_size(f) - 8)))
                    status |= 0x100;
                return status;
            }
        case NV3_PFIFO_RUNOUT_PUT:
            return f->runout_put;
        case NV3_PFIFO_RUNOUT_GET:
            return f->runout_get;
        case NV3_PFIFO_CACHES:
            return f->caches;
        case NV3_PFIFO_DEVICE:
            return nv3_current_channel(f);
        case NV3_CACHE0_PUSH0:
            return f->cache0_push0;
        case NV3_CACHE0_PUSH1:
            return f->cache0_channel;
        case NV3_CACHE0_PUT:
            return f->cache0_put;
        case NV3_CACHE0_STATUS:
            return f->cache0_put == f->cache0_get ? 0x10 : 0x100;
        case NV3_CACHE0_PULL0:
            return f->cache0_pull0;
        case NV3_CACHE0_GET:
            return f->cache0_get;
        case NV3_CACHE0_CONTEXT:
            return f->cache0_context;
        case NV3_CACHE0_ADDRESS:
            return f->cache0_address;
        case NV3_CACHE0_DATA:
            return f->cache0_data;
        case NV3_CACHE1_PUSH0:
            return f->cache1_push0;
        case NV3_CACHE1_PUSH1:
            return f->cache1_push1;
        case NV3_CACHE1_PUT:
            return f->cache1_put;
        case NV3_CACHE1_GET:
            return f->cache1_get;
        case NV3_CACHE1_STATUS:
            {
                uint32_t status = f->cache1_runout ? 1 : 0;
                if (nv3_cache1_empty(f))
                    status |= 0x10;
                if (!nv3_cache1_free_entries(d))
                    status |= 0x100;
                return status;
            }
        case NV3_CACHE1_PULL0:
            return f->cache1_pull0;
        case NV3_CACHE1_PULL1:
            return f->cache1_pull1;
        default:
            return 0;
    }
}

static void
nv3_pfifo_write_register(nv_t *d, uint32_t reg, uint32_t value)
{
    nv3_fifo_t    *f       = &d->nv3.fifo;
    const uint32_t entries = nv3_cache1_entries(d) == 64 ? NV3_CACHE1_ENTRIES_64 : NV3_CACHE1_ENTRIES_32;

    if (reg >= NV3_CACHE1_CONTEXT && reg < NV3_CACHE1_CONTEXT + 0x80) {
        if (!(reg & 0xf))
            f->cache1_context[(reg - NV3_CACHE1_CONTEXT) >> 4] = value & 0xffffff;
        return;
    }
    if (reg >= entries && reg < entries + nv3_cache1_entries(d) * 8) {
        const unsigned i = (reg - entries) >> 3;
        if (reg & 4)
            f->cache1_data[i] = value;
        else
            f->cache1_address[i] = value & 0xfffc;
        return;
    }
    if (reg >= NV3_CACHE1_DMA_STATE && reg <= NV3_CACHE1_PAGE_TABLE) {
        uint32_t *dma   = nv3_dma_register(f, reg);
        const int start = reg == NV3_CACHE1_DMA_CONTROL && (value & 1) && !(*dma & 1);
        *dma            = value;
        if (start)
            nv3_push_dma_start(d);
        return;
    }
    switch (reg) {
        case NV3_PFIFO_WAIT_RETRY:
            f->wait_retry = value & 0xff;
            break;
        case NV3_PFIFO_INTR:
            f->intr &= ~value;
            break;
        case NV3_PFIFO_INTR_ENABLE:
            f->intr_enable = value & 0x11111;
            break;
        case NV3_PFIFO_CONFIG_0:
            f->config_0 = value & 0xfc0300;
            break;
        case NV3_PFIFO_RAMHT:
            f->ramht = value & 0x3f000;
            break;
        case NV3_PFIFO_RAMFC:
            f->ramfc = value & 0xfe00;
            break;
        case NV3_PFIFO_RAMRO:
            f->ramro = value & 0x1fe00;
            break;
        case NV3_PFIFO_RUNOUT_PUT:
            f->runout_put = value & 0x1ff8 & (nv3_ramro_size(f) - 8);
            break;
        case NV3_PFIFO_RUNOUT_GET:
            f->runout_get = value & 0x3ff8 & (nv3_ramro_size(f) - 8);
            // The cache runs again once software has drained the error log.
            if (nv3_ramro_empty(f))
                f->cache1_runout = 0;
            break;
        case NV3_PFIFO_CACHES:
            f->caches = value & 1;
            break;
        case NV3_CACHE0_PUSH0:
            f->cache0_push0 = value & 1;
            break;
        case NV3_CACHE0_PUSH1:
            f->cache0_channel = value & 0x7f;
            break;
        case NV3_CACHE0_PUT:
            f->cache0_put = value & 4;
            break;
        case NV3_CACHE0_PULL0:
            f->cache0_pull0 = value & 1;
            break;
        case NV3_CACHE0_GET:
            f->cache0_get = value & 4;
            break;
        case NV3_CACHE0_CONTEXT:
            f->cache0_context = value & 0xffffff;
            break;
        case NV3_CACHE0_ADDRESS:
            f->cache0_address = value & 0xfffc;
            break;
        case NV3_CACHE0_DATA:
            f->cache0_data = value;
            break;
        case NV3_CACHE1_PUSH0:
            f->cache1_push0 = value & 1;
            break;
        case NV3_CACHE1_PUSH1:
            f->cache1_push1 = value & 0x17f;
            break;
        case NV3_CACHE1_PUT:
            f->cache1_put    = value & nv3_pointer_mask(d);
            f->cache1_runout = 0;
            break;
        case NV3_CACHE1_GET:
            f->cache1_get = value & nv3_pointer_mask(d);
            break;
        case NV3_CACHE1_PULL0:
            f->cache1_pull0 = value & 1;
            break;
        case NV3_CACHE1_PULL1:
            f->cache1_pull1 = value & NV3_PULL1_CONTEXT;
            break;
        default:
            break;
    }
}

static void
nv3_pfifo_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv3_pfifo_write_register(d, addr - NV3_PFIFO_BASE, value);
    nv3_pfifo_pull(d);
}

const nv_register_block_t nv3_pfifo_registers = { NV3_PFIFO_BASE, 0x3fff, nv3_pfifo_read, nv3_pfifo_write };

/* A write to a channel's USER area of the bytes in `lanes`, which the pusher takes into CACHE1 or runs out with. */
static void
nv3_user_write_lanes(nv_t *d, uint32_t addr, uint32_t value, unsigned lanes)
{
    nv3_fifo_t    *f         = &d->nv3.fifo;
    const uint32_t address   = (addr - NV3_PFIFO_USER) & 0x7ffffc;
    const uint32_t channel   = (address >> 16) & 0x7f;
    const uint32_t method    = address & 0x1ffc;
    int            reason    = -1;
    int            interrupt = 1;

    if ((address & 0x1ff0) == 0x20) {
        // NV1's password area.
        if (lanes != 0xf)
            reason = NV3_RUNOUT_ILLEGAL_ACCESS;
        else if (channel != nv3_current_channel(f) && (!f->caches || !nv3_ramro_empty(f) || !nv3_cache1_empty(f)))
            reason = NV3_RUNOUT_ILLEGAL_ACCESS;
        interrupt = 0;
    } else if ((address & 0x1ff0) == 0x10 && (lanes == 0x3 || lanes == 0xc || lanes == 0xf))
        reason = NV3_RUNOUT_RESERVED_ACCESS;
    else if (lanes != 0xf)
        reason = NV3_RUNOUT_ILLEGAL_ACCESS;
    else if ((method & 0x1f00) == 0 && method)
        reason = NV3_RUNOUT_RESERVED_ACCESS;
    else if (!(f->cache1_push0 & 1))
        reason = NV3_RUNOUT_NO_CACHE;
    else if (channel == f->cache0_channel && (f->cache0_push0 & 1))
        reason = NV3_RUNOUT_NO_CACHE;
    else if (channel != nv3_current_channel(f)) {
        if (!nv3_ramro_empty(f) || !f->caches || !nv3_cache1_empty(f))
            reason = NV3_RUNOUT_NO_CACHE;
        else
            nv3_switch_channel(d, channel);
    } else if (f->cache1_runout)
        reason = NV3_RUNOUT_CACHE_RAN_OUT;
    else if (!nv3_cache1_free_entries(d))
        reason = NV3_RUNOUT_FREE_COUNT_OVERRUN;

    if (reason >= 0) {
        nv3_runout(d, address, value, (unsigned) reason, 0, lanes, interrupt);
        nv_pmc_update_irq(d);
        return;
    }
    nv3_push_cache1(d, address, value);
    nv3_pfifo_pull(d);
}

static void
nv3_user_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv3_user_write_lanes(d, addr, value, 0xf);
}

/* USER reads: the free count at 10h; anything else runs out. */
static uint32_t
nv3_user_read(nv_t *d, uint32_t addr, int completes)
{
    const uint32_t address = (addr - NV3_PFIFO_USER) & 0x7fffff;

    (void) completes;
    if ((address & 0x1ffc) == 0x10)
        return nv3_free_count(d, (address >> 16) & 0x7f);
    nv3_runout(d, address & ~3u, 0, NV3_RUNOUT_ILLEGAL_ACCESS, 1, 0xf, 1);
    nv_pmc_update_irq(d);
    return 0;
}

const nv_register_block_t nv3_user_registers = { NV3_PFIFO_USER, 0xffffff, nv3_user_read, nv3_user_write,
                                                 nv3_user_write_lanes };
