/*
 * 86Box NVIDIA NV4 to NV15 command FIFO (PFIFO): pusher, puller and RAMFC.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/pci.h>
#include <86box/timer.h>
#include "cpu.h"
#include "vid_nv.h"

static int
nv4_fifo_cache_empty(const nv_fifo_t *fifo)
{
    return fifo->get == fifo->put && !fifo->cache_full;
}

/* Timeslicing: once the active DMA channel has had CACHE1 for DMA_TIMESLICE's SELECT (16:0) in 32 ns steps while
   another DMA channel is pending, the pusher stops fetching for it, the puller drains CACHE1 and the switcher moves
   on. A busy channel alone is never cut. */
static int
nv4_fifo_slice_over(const nv_t *d)
{
    const nv_fifo_t *fifo   = &d->fifo;
    const unsigned   active = fifo->push1 & d->channel_mask;
    if (!d->chip->fifo_timeslices || !(fifo->push1 & 0x100) ||
        !(fifo->pending & fifo->channel_mode & ~(1u << active)))
        return 0;
    const double slice = (double) (fifo->dma_timeslice & 0x1ffff) * 32e-9 * cpuclock;
    return (double) (tsc - fifo->slice_start) >= slice;
}

static void
nv4_fifo_cache_advance(nv_fifo_t *fifo)
{
    fifo->get = (fifo->get + 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
    fifo->cache_full = 0;
}

static int
nv4_fifo_pull(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE) || !(fifo->pull0 & 1) ||
        (fifo->intr & NV4_PFIFO_CACHE_ERROR) || nv4_fifo_cache_empty(fifo))
        return 0;

    const uint32_t entry = fifo->cache[fifo->get].method;
    const unsigned method = entry & 0x1ffc;
    if (method == 0x50 && d->chip->fifo_reference) {
        fifo->ref = fifo->cache[fifo->get].data;
        nv4_fifo_cache_advance(fifo);
        return 1;
    }
    const unsigned subch_shift = ((entry >> 13) & 7) * 4;
    const unsigned channel = fifo->push1 & d->channel_mask;
    uint32_t context = 0;
    const unsigned bound_engine = (fifo->engines >> subch_shift) & 0xf;
    unsigned engine = bound_engine;
    const int has_handle = method == 0 || (method >= 0x180 && method < 0x200);
    if (has_handle)
        context = nv_ramht_lookup(d, fifo->ramht, channel, fifo->cache[fifo->get].data);
    if (method == 0 && context)
        engine = (context >> 16) & 3;

    const int missing = has_handle && !context;
    if (!missing && engine) {
        const uint32_t data = has_handle ? context & 0xffff : fifo->cache[fifo->get].data;
        if (engine != 1 || !nv_pgraph_method(d, channel, entry, data))
            return 0;
        fifo->pull1 = engine;
        fifo->engines = (fifo->engines & ~(0xfu << subch_shift)) | (engine << subch_shift);
        nv4_fifo_cache_advance(fifo);
        return 1;
    }

    fifo->pull0 = missing ? 0x10 : 0x100;
    if (!missing)
        fifo->pull1 = bound_engine;
    fifo->hash = context ? ((context & 0xffff) | 0x10000) : 0;
    fifo->intr |= NV4_PFIFO_CACHE_ERROR;
    if (d->trace)
        pclog("NV4 CACHE1 TRAP method=%04x context=%08x\n", entry, context);
    return 0;
}

static void
nv4_fifo_fault(nv_fifo_t *fifo, unsigned error, uint32_t intr)
{
    fifo->dma_state = (fifo->dma_state & 0x1fffffffu) | (error << 29);
    fifo->dma_push |= 0x1000;
    fifo->intr |= intr;
}

static int
nv4_fifo_enqueue(nv_t *d, uint32_t method, uint32_t data)
{
    nv_fifo_t *fifo = &d->fifo;
    const uint32_t next = (fifo->put + 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
    if (fifo->cache_full || next == fifo->get)
        return 0;

    fifo->cache[fifo->put].method = method;
    fifo->cache[fifo->put].data = data;
    fifo->put = next;
    if (d->trace_bus)
        always_log("NV PFIFO W ch=%u subch=%u method=%04x value=%08x\n",
                   fifo->push1 & d->channel_mask, (method >> 13) & 7, method & 0x1ffc, data);
    if (d->trace)
        pclog("NV4 CACHE1 METHOD ch=%u method=%04x data=%08x\n", fifo->push1 & d->channel_mask, method, data);
    return 1;
}

static void
nv4_fifo_pump(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    const int dma_ctl_valid = d->chip->fifo_dma_ctl_valid;
    const unsigned channel = fifo->push1 & d->channel_mask;
    const int empty = fifo->dma_get == fifo->dma_put;
    if (dma_ctl_valid && nv_pmc_enabled(d, NV4_PFIFO_ENABLE) && !(fifo->push1 & 0x100)) {
        // PIO channels have no pushbuffer descriptor to load.
        fifo->dma_ctl |= NV4_PFIFO_DMA_CTL_VALID;
        return;
    }
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE) || !(d->pci[4] & PCI_COMMAND_L_BM) ||
        !(fifo->push0 & 1) || !(fifo->push1 & 0x100) || !(fifo->channel_mode & (1u << channel)) ||
        (fifo->dma_push & 0x1001) != 1 ||
        (empty && (!dma_ctl_valid || (fifo->dma_ctl & NV4_PFIFO_DMA_CTL_VALID))))
        return;

    const uint32_t instance = fifo->dma_instance << 4;
    const uint32_t flags = nv_ramin_readl(d, instance);
    const uint32_t limit = nv_ramin_readl(d, instance + 4);
    const unsigned target = (flags >> 16) & 3;
    const uint32_t adjust = flags >> 20;
    const int local = target == 0 && d->chip->fifo_vram_pushbuffer;
    const uint32_t end = local ? d->svga.vram_mask : UINT32_MAX;
    if ((!local && target < 2) || !(flags & 0x1000)) {
        if (!empty)
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_ERROR);
        return;
    }
    fifo->dma_ctl = NV4_PFIFO_DMA_CTL_VALID | (flags & 0x33000u) | (adjust & 0xffcu);
    fifo->dma_limit = limit;
    if (nv4_fifo_slice_over(d))
        return;
    for (unsigned budget = 0; budget < 8192 && fifo->dma_get != fifo->dma_put; ++budget) {
        const uint32_t get = fifo->dma_get;
        if ((get & 3) || get > limit || limit - get < 3 || get > UINT32_MAX - adjust) {
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_ERROR);
            return;
        }

        const uint32_t offset = get + adjust;
        const uint32_t entry = instance + 8 + ((flags & 0x2000) ? 0 : (offset >> 12) * 4);
        const uint32_t pte = entry < NV4_PRAMIN_SIZE ? nv_ramin_readl(d, entry) : 0;
        fifo->dma_tlb_pte = pte;
        // A linear object's one PTE needs no present bit: nouveau's and xf86-video-nv's leave it clear.
        if (!(flags & 0x2000) && !(pte & 1)) {
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_PTE);
            return;
        }

        const uint32_t base = pte & 0xfffff000u;
        const uint32_t displacement = (flags & 0x2000) ? offset : offset & 0xfff;
        if (base > end || displacement > end - base || end - base - displacement < 3) {
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_ERROR);
            return;
        }
        const uint32_t addr = base + displacement;
        uint32_t word;
        if (local) {
            nv_gfx3d_read_pushbuffer(d, addr, sizeof(word));
            word = nv_pfb_vram_readl(d, addr);
        } else if (nv_gfx3d_batching(d)) {
            // A DMA pushbuffer can live in the host bridge's AGP aperture.
            const uint8_t *data = nv_dma_system_ptr(d, addr, sizeof(word));
            if (data) {
                word = (uint32_t) data[0] |
                       ((uint32_t) data[1] << 8) |
                       ((uint32_t) data[2] << 16) |
                       ((uint32_t) data[3] << 24);
            } else {
                nv_gfx3d_flush(d);
                nv_gfx3d_finish(d);
                word = nv_dma_bus_readl(d, addr);
            }
        } else {
            word = nv_dma_bus_readl(d, addr);
        }
        const uint32_t count = (fifo->dma_state >> 18) & 0x7ff;
        if (count) {
            const uint32_t method = fifo->dma_state & 0xfffdu;
            if (!nv4_fifo_enqueue(d, method, word))
                return;
            const uint32_t next = (method & 1) ? method : (method & 0xe000) | ((method + 4) & 0x1ffc);
            fifo->dma_state = next | ((count - 1) << 18);
        } else if ((word & 0xe0000003) == 0x20000000) {
            fifo->dma_get = word & 0x1ffffffc;
            continue;
        } else if ((word & 0xe0030003) == 0) {
            fifo->dma_state = word & 0x1ffcfffcu;
        } else if (d->chip->fifo_non_increasing && (word & 0xe0030003) == 0x40000000) {
            fifo->dma_state = (word & 0x1ffcfffcu) | 1;
        } else {
            nv4_fifo_fault(fifo, 4, NV4_PFIFO_DMA_ERROR);
            return;
        }
        fifo->dma_get = get + 4;
    }
}

static uint32_t
nv4_ramfc_offset(const nv_fifo_t *fifo, unsigned channel)
{
    return (fifo->ramfc << 8) + channel * 32u;
}

static void
nv4_ramfc_writel(nv_t *d, uint32_t offset, uint32_t value)
{
    nv_pfb_vram_writel(d, nv_ramin_address(d, offset), value);
}

static void
nv4_fifo_switch(nv_t *d, unsigned channel)
{
    nv_fifo_t *fifo = &d->fifo;
    nv_pgraph_settle(d);
    const int reference = d->chip->fifo_reference;
    const unsigned offset = reference ? 4 : 0;
    const uint32_t old = nv4_ramfc_offset(fifo, fifo->push1 & d->channel_mask);
    if (fifo->push1 & 0x100) {
        nv4_ramfc_writel(d, old, fifo->dma_put);
        nv4_ramfc_writel(d, old + 4, fifo->dma_get);
        if (reference)
            nv4_ramfc_writel(d, old + 8, fifo->ref);
        nv4_ramfc_writel(d, old + 8 + offset, fifo->dma_instance);
        nv4_ramfc_writel(d, old + 0xc + offset, fifo->dma_state);
        nv4_ramfc_writel(d, old + 0x10 + offset, fifo->dma_fetch);
    }
    nv4_ramfc_writel(d, old + 0x14 + offset, fifo->engines);
    nv4_ramfc_writel(d, old + 0x18 + offset, fifo->pull1);

    const uint32_t next = nv4_ramfc_offset(fifo, channel);
    fifo->dma_put = nv_ramin_readl(d, next) & ~3u;
    fifo->dma_get = nv_ramin_readl(d, next + 4) & ~3u;
    if (reference)
        fifo->ref = nv_ramin_readl(d, next + 8);
    fifo->dma_instance = nv_ramin_readl(d, next + 8 + offset) & 0xffff;
    fifo->dma_ctl &= ~NV4_PFIFO_DMA_CTL_VALID;
    fifo->dma_state = nv_ramin_readl(d, next + 0xc + offset);
    fifo->dma_fetch = nv_ramin_readl(d, next + 0x10 + offset);
    fifo->engines = nv_ramin_readl(d, next + 0x14 + offset);
    fifo->pull1 = nv_ramin_readl(d, next + 0x18 + offset);
    const int dma = (fifo->channel_mode >> channel) & 1;
    fifo->push1 = (dma << 8) | channel;
    fifo->dma_push = dma;
    fifo->slice_start = tsc;
    if (d->trace)
        pclog("NV4 RAMFC SWITCH channel=%u get=%08x put=%08x instance=%04x\n",
              channel, fifo->dma_get, fifo->dma_put, fifo->dma_instance);
}

void
nv_pfifo_reset(nv_t *d)
{
    timer_disable(&d->dma_event);
    const nv_fifo_t reset = {
        // NV10 reports a valid default context while the pusher is stopped.
        .dma_ctl = NV4_PFIFO_DMA_CTL_VALID,
    };
    d->fifo = reset;
}

/* Whether the active channel runs from a DMA pushbuffer. */
int
nv_pfifo_dma_active(const nv_t *d)
{
    return (d->fifo.push1 & 0x100) != 0;
}

int
nv_pfifo_pending(const nv_t *d)
{
    return (d->fifo.intr & d->fifo.intr_enable) != 0;
}

static int
nv10_fifo_inline_method(nv_t *d)
{
    const nv_fifo_t *fifo = &d->fifo;
    return nv10_pgraph_inline_vertex(d, fifo->cache[fifo->get].method);
}

static unsigned
nv10_fifo_inline_budget(nv_t *d)
{
    const nv_fifo_t *fifo = &d->fifo;
    const unsigned count = (fifo->dma_state >> 18) & 0x7ff;
    if (!count || !(fifo->dma_state & 1) ||
        (fifo->dma_state & 0x1ffc) < 0x1800 || fifo->dma_put <= fifo->dma_get ||
        nv_pgraph_notify_armed(d) || nv4_fifo_cache_empty(fifo) || !nv10_fifo_inline_method(d))
        return 0;

    // Celsius inline methods only write VRAM. Refill within a verified system RAM span after draining them.
    nv_dma_t dma;
    uint32_t address;
    if (!nv_dma_load(d, fifo->dma_instance, &dma) || !dma.target)
        return 0;
    const unsigned span = nv_dma_span(d, &dma, fifo->dma_get, 0, &address);
    const unsigned length = MIN(span, MIN(count * 4, fifo->dma_put - fifo->dma_get)) & ~3u;
    return length && nv_dma_system_ptr(d, address, length) ? length / 4 : 0;
}

static void
nv4_fifo_retire_cache(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    nv4_fifo_pump(d);
    for (;;) {
        unsigned budget = nv10_fifo_inline_budget(d);
        if (!nv4_fifo_pull(d))
            return;
        while (budget > 1 && !nv4_fifo_cache_empty(fifo) && nv10_fifo_inline_method(d)) {
            if (!nv4_fifo_pull(d))
                break;
            budget--;
        }
        nv4_fifo_pump(d);
    }
}

void
nv_pfifo_service(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    if (nv10_pgraph_run_stage(d)) {
        nv_pmc_update_irq(d);
        return;
    }
    if (timer_is_enabled(&d->dma_event)) {
        nv_pmc_update_irq(d);
        return;
    }

    nv4_fifo_retire_cache(d);

    const unsigned active = fifo->push1 & d->channel_mask;
    if ((fifo->push1 & 0x100) && fifo->dma_get == fifo->dma_put)
        fifo->pending &= ~(1u << active);

    if (nv_pmc_enabled(d, NV4_PFIFO_ENABLE) && (fifo->caches & 1) && (fifo->push0 & 1) &&
        nv4_fifo_cache_empty(fifo) && !(fifo->intr & NV4_PFIFO_CACHE_ERROR) &&
        (!(fifo->push1 & 0x100) || fifo->dma_get == fifo->dma_put || nv4_fifo_slice_over(d))) {
        uint32_t pending = fifo->pending & fifo->channel_mode;
        if (fifo->push1 & 0x100)
            pending &= ~(1u << active);
        if (pending) {
            unsigned channel = (active + 1) & d->channel_mask;
            while (!(pending & (1u << channel)))
                channel = (channel + 1) & d->channel_mask;
            nv_gfx3d_flush(d);
            nv4_fifo_switch(d, channel);
            nv4_fifo_retire_cache(d);
            if (fifo->dma_get == fifo->dma_put)
                fifo->pending &= ~(1u << channel);
        }
    }
    // Publish all writes before guest CPU or scanout can observe VRAM.
    nv_gfx3d_flush(d);
    if (!nv_gfx3d_deferred(d))
        nv_gfx3d_release(d);
    nv_pmc_update_irq(d);
}

void
nv_pfifo_dma_start(void *priv)
{
    nv_pfifo_service(priv);
}

static unsigned
nv4_fifo_pio_free(const nv_t *d, unsigned channel)
{
    const nv_fifo_t *fifo = &d->fifo;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE) || !(fifo->push0 & 1) ||
        (fifo->channel_mode & (1u << channel)) || (fifo->intr & NV4_PFIFO_CACHE_ERROR))
        return 0;

    const unsigned mask = NV4_PFIFO_CACHE_ENTRIES - 1;
    if (fifo->cache_full)
        return 0;
    if ((fifo->push1 & (0x100 | d->channel_mask)) == channel)
        return ((fifo->get - fifo->put - 1) & mask) * 4;
    if (!(fifo->caches & 1) || !nv4_fifo_cache_empty(fifo) ||
        ((fifo->push1 & 0x100) && fifo->dma_get != fifo->dma_put))
        return 0;
    return mask * 4;
}

static void
nv4_fifo_pio_write(nv_t *d, unsigned channel, uint32_t entry, uint32_t data)
{
    const unsigned method = entry & 0x1ffc;
    if ((method && method < 0x100) || !nv4_fifo_pio_free(d, channel))
        return;
    if ((d->fifo.push1 & (0x100 | d->channel_mask)) != channel)
        nv4_fifo_switch(d, channel);
    nv4_fifo_enqueue(d, entry, data);
    nv_pfifo_service(d);
}

static unsigned
nv4_fifo_cache_index(uint32_t addr)
{
    return ((addr - NV4_PFIFO_CACHE_BASE) >> 3) & (NV4_PFIFO_CACHE_ENTRIES - 1);
}

uint32_t
nv_pfifo_read(nv_t *d, uint32_t addr, int completes)
{
    nv_fifo_t *fifo = &d->fifo;
    if (addr >= NV4_PFIFO_CACHE_BASE && addr < NV4_PFIFO_CACHE_END) {
        const unsigned index = nv4_fifo_cache_index(addr);
        return addr & 4 ? fifo->cache[index].data : fifo->cache[index].method;
    }
    switch (addr) {
        case 0x2040: return fifo->wait_retry;
        case 0x2044: return fifo->dma_timeslice;
        case 0x2048: return fifo->pio_timeslice;
        case 0x204c: return fifo->timeslice;
        case 0x2080: return d->chip->fifo_error_status && (fifo->intr & NV4_PFIFO_CACHE_ERROR) ? 0x10 : 0;
        case 0x2100: return fifo->intr;
        case 0x2140: return fifo->intr_enable;
        case 0x2210: return fifo->ramht;
        case 0x2214: return fifo->ramfc;
        case 0x2218: return fifo->ramro;
        case 0x2400: return 0x10;
        case 0x2500: return fifo->caches;
        case 0x2504: return fifo->channel_mode;
        case 0x2508: return fifo->pending;
        case 0x3200: return fifo->push0;
        case 0x3204: return fifo->push1;
        case 0x3210: return fifo->put << 2;
        case 0x3214:
            if (nv4_fifo_cache_empty(fifo))
                return 0x10;
            return fifo->cache_full ? 0x100 : 0;
        case 0x3220: return fifo->dma_push | (fifo->dma_get == fifo->dma_put ? 0x100 : 0);
        case 0x3224: return fifo->dma_fetch;
        case 0x3228: return fifo->dma_state;
        case 0x322c: return fifo->dma_instance;
        case 0x3230: return fifo->dma_ctl;
        case 0x3234: return fifo->dma_limit;
        case 0x323c: return fifo->dma_tlb_pte;
        case 0x3240: return fifo->dma_put;
        case 0x3244: return fifo->dma_get;
        case 0x3248: return fifo->ref;
        case 0x3250: return fifo->pull0;
        case 0x3254: return fifo->pull1;
        case 0x3258: return fifo->hash;
        case 0x3270: return fifo->get << 2;
        case 0x3280: return fifo->engines;
        default: return 0;
    }
}

void
nv_pfifo_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_fifo_t *fifo = &d->fifo;
    const int timeslices = d->chip->fifo_timeslices;
    if (addr >= NV4_PFIFO_CACHE_BASE && addr < NV4_PFIFO_CACHE_END) {
        const unsigned index = nv4_fifo_cache_index(addr);
        // Software can replace a cached method and its data before restarting the puller.
        if (addr & 4)
            fifo->cache[index].data = value;
        else
            fifo->cache[index].method = value & (d->chip->fifo_non_increasing ? 0xfffd : 0xfffc);
        return;
    }
    switch (addr) {
        // Retain the timing fields until the emulated scheduler models the retry and slice clocks.
        case 0x2040:
            if (timeslices)
                fifo->wait_retry = value & 0x3ff;
            return;
        case 0x2044:
            if (timeslices)
                fifo->dma_timeslice = value & 0x0101ffff;
            return;
        case 0x2048:
            if (timeslices)
                fifo->pio_timeslice = value & 0x0101ffff;
            return;
        case 0x204c:
            if (timeslices)
                fifo->timeslice = value & 0x3ffff;
            return;
        case 0x2100: fifo->intr &= ~value; break;
        case 0x2140: fifo->intr_enable = value & 0x11111; break;
        case 0x2210: fifo->ramht = value & 0x030301f0; break;
        case 0x2214: fifo->ramfc = value & d->chip->fifo_ramfc_mask; break;
        case 0x2218: fifo->ramro = value & 0x101fe; break;
        case 0x2500: fifo->caches = value & 1; break;
        case 0x2504: fifo->channel_mode = value & (UINT32_MAX >> (31 - d->channel_mask)); break;
        case 0x2508: fifo->pending = value & (UINT32_MAX >> (31 - d->channel_mask)); break;
        case 0x3200: fifo->push0 = value & 1; break;
        case 0x3204: fifo->push1 = value & (0x100 | d->channel_mask); break;
        case 0x3210:
            fifo->put = (value >> 2) & (NV4_PFIFO_CACHE_ENTRIES - 1);
            fifo->cache_full = 0;
            break;
        case 0x3220: fifo->dma_push = value & 0x1001; break;
        case 0x3224: fifo->dma_fetch = value & 0xfe0f8; break;
        case 0x3228: fifo->dma_state = value & (d->chip->fifo_non_increasing ? 0xfffcfffd : 0xfffcfffc); break;
        case 0x322c:
            if (fifo->dma_instance != (value & 0xffff))
                fifo->dma_ctl &= ~NV4_PFIFO_DMA_CTL_VALID;
            fifo->dma_instance = value & 0xffff;
            break;
        case 0x3230: fifo->dma_ctl = value; break;
        case 0x3234: fifo->dma_limit = value; break;
        case 0x323c: fifo->dma_tlb_pte = value; break;
        case 0x3240: fifo->dma_put = value & ~3u; break;
        case 0x3244: fifo->dma_get = value & ~3u; break;
        case 0x3248:
            if (d->chip->fifo_reference)
                fifo->ref = value;
            break;
        case 0x3250: fifo->pull0 = (fifo->pull0 & ~1u) | (value & 1); break;
        case 0x3254: fifo->pull1 = value & 1; break;
        case 0x3258: fifo->hash = value & 0x1ffff; fifo->pull0 &= 1; break;
        case 0x3270: {
            const unsigned mask = NV4_PFIFO_CACHE_ENTRIES - 1;
            const unsigned get = (value >> 2) & mask;
            // A driver can restore the preceding GET after the DMA pusher refills the cache.
            if (get != fifo->get)
                fifo->cache_full = d->chip->fifo_restore_full && get == fifo->put &&
                                   ((get + 1) & mask) == fifo->get;
            fifo->get = get;
            break;
        }
        case 0x3280: fifo->engines = value & 0x11111111; break;
        default: return;
    }
    nv_pfifo_service(d);
}

/* The user window has one 64 KB page per channel. */
uint32_t
nv_pfifo_user_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_fifo_t *fifo = &d->fifo;
    const unsigned channel = (addr - 0x800000) >> 16;
    const unsigned method = addr & 0x1fff;
    if (channel > d->channel_mask)
        return 0;
    if (method == 0x10)
        return nv4_fifo_pio_free(d, channel);
    if (method == 0x44) {
        if (channel == (fifo->push1 & d->channel_mask) && (fifo->push1 & 0x100))
            return fifo->dma_get;
        return nv_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 4);
    }
    if (method == 0x48 && d->chip->fifo_reference) {
        if (channel == (fifo->push1 & d->channel_mask) && (fifo->push1 & 0x100))
            return fifo->ref;
        return nv_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 8);
    }
    return 0;
}

/* The DMA target of the pushbuffer object of channel `channel`, from CACHE1 when it is the active one. */
static unsigned
nv4_fifo_pushbuffer_target(nv_t *d, unsigned channel)
{
    const nv_fifo_t *fifo     = &d->fifo;
    const int        active   = channel == (fifo->push1 & d->channel_mask) && (fifo->push1 & 0x100);
    const uint32_t   instance = active ? fifo->dma_instance
                                       : nv_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 8 +
                                                           (d->chip->fifo_reference ? 4 : 0)) & 0xffff;
    return (nv_ramin_readl(d, instance << 4) >> 16) & 3;
}

/* The pusher takes the `bytes` a PUT write posts once the bus has carried them; a PUT behind the last one follows a
   jump back to the pushbuffer's start. Until the DMA timer expires PFIFO waits (nv_pfifo_service); words that take no
   bus are taken when it next runs. */
static void
nv4_fifo_kick(nv_t *d, unsigned target, uint32_t bytes)
{
    const uint64_t delay = nv_bus_master(d, target, bytes);
    if (delay || !timer_is_enabled(&d->dma_event))
        timer_set_delay_u64(&d->dma_event, delay);
}

void
nv_pfifo_user_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_fifo_t *fifo = &d->fifo;
    const unsigned channel = (addr - 0x800000) >> 16;
    if (channel > d->channel_mask)
        return;
    if (!(fifo->channel_mode & (1u << channel))) {
        nv4_fifo_pio_write(d, channel, addr & 0xfffc, value);
    } else if ((addr & 0x1fff) == 0x40) {
        const uint32_t put    = value & ~3u;
        const int      active = channel == (fifo->push1 & d->channel_mask) && (fifo->push1 & 0x100);
        const uint32_t ramfc  = nv4_ramfc_offset(fifo, channel);
        const uint32_t posted = active ? fifo->dma_put : nv_ramin_readl(d, ramfc) & ~3u;
        fifo->pending |= 1u << channel;
        if (active)
            fifo->dma_put = put;
        else
            nv4_ramfc_writel(d, ramfc, put);
        nv4_fifo_kick(d, nv4_fifo_pushbuffer_target(d, channel), put >= posted ? put - posted : put);
    }
}

const nv_register_block_t nv_pfifo_registers = { 0x002000, 0x003fff, nv_pfifo_read, nv_pfifo_write };

/* Room for 32 channels; a chip with fewer ignores the rest. */
const nv_register_block_t nv_pfifo_user_registers = { NV4_PFIFO_USER_BASE, NV4_PFIFO_USER_END, nv_pfifo_user_read,
                                                       nv_pfifo_user_write };
