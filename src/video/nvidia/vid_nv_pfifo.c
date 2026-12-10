/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 command FIFO (PFIFO): pusher, CACHE0 and
 *          CACHE1 with their puller, RAMFC, and the reasons for logging a
 *          PIO write to RAMRO (vid_nv_runout.c).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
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
    if (!d->chip->fifo_timeslices || !(fifo->push1 & 0x100) || !(fifo->pending & fifo->channel_mode & ~(1u << active)))
        return 0;
    const double slice = (double) (fifo->dma_timeslice & 0x1ffff) * 32e-9 * cpuclock;
    return (double) (tsc - fifo->slice_start) >= slice;
}

static void
nv4_fifo_cache_advance(nv_fifo_t *fifo)
{
    fifo->get        = (fifo->get + 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
    fifo->cache_full = 0;
}

/* Hands a cache entry to its engine as the puller does, for CACHE1 and CACHE0 alike (`p`, that cache's puller
   registers): a bind or context method has its handle looked up in RAMHT, a bind sets the subchannel's engine to the
   object's, PGRAPH takes engine 1's. Whether the engine took it; a handle RAMHT lacks, or the software engine, stops
   the puller with a cache error. `gated`: PGRAPH waits for its FIFO access. */
static int
nv4_fifo_deliver(nv_t *d, nv_puller_t *p, unsigned channel, uint32_t entry, uint32_t data, int gated)
{
    nv_fifo_t     *fifo         = &d->fifo;
    const unsigned method       = entry & 0x1ffc;
    const unsigned subch_shift  = ((entry >> 13) & 7) * 4;
    uint32_t       context      = 0;
    const unsigned bound_engine = (p->engines >> subch_shift) & 0xf;
    unsigned       engine       = bound_engine;
    const int      has_handle   = method == 0 || (method >= NV4_GRAPH_CONTEXTS && method < NV4_GRAPH_CONTEXTS_END);
    if (has_handle)
        context = nv_ramht_lookup(d, fifo->ramht, channel, data);
    if (method == 0 && context)
        engine = (context >> 16) & 3;

    const int missing = has_handle && !context;
    if (!missing && engine) {
        if (engine != 1 || !nv_pgraph_method(d, channel, entry, has_handle ? context & 0xffff : data, gated))
            return 0;
        p->pull1   = engine;
        p->engines = (p->engines & ~(0xfu << subch_shift)) | (engine << subch_shift);
        return 1;
    }

    p->pull0 = missing ? 0x10 : 0x100;
    if (!missing)
        p->pull1 = bound_engine;
    p->hash = context ? ((context & 0xffff) | 0x10000) : 0;
    fifo->intr |= NV4_PFIFO_CACHE_ERROR;
    if (d->trace)
        pclog("NV4 CACHE%u TRAP method=%04x context=%08x\n", p == &fifo->pull, entry, context);
    return 0;
}

static int
nv4_fifo_pull(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE) || !(fifo->pull.pull0 & 1) || (fifo->intr & NV4_PFIFO_CACHE_ERROR) || nv4_fifo_cache_empty(fifo))
        return 0;

    const uint32_t entry = fifo->cache[fifo->get].method;
    if ((entry & 0x1ffc) == NV10_SUBCHAN_REF_CNT && d->chip->fifo_reference)
        fifo->ref = fifo->cache[fifo->get].data;
    else if (!nv4_fifo_deliver(d, &fifo->pull, fifo->push1 & d->channel_mask, entry, fifo->cache[fifo->get].data, 1))
        return 0;
    nv4_fifo_cache_advance(fifo);
    return 1;
}

/* CACHE0's one entry goes first. Software fills it to hand PGRAPH a method while it runs a software method (envytools'
   NV1 PFIFO), with FIFO access off: 3.68's and 5.32's PGRAPH interrupt handlers replay a method so and poll STATUS
   for EMPTY before they turn the access on. PGRAPH takes it without the access. GET then equals PUT. */
static int
nv4_fifo_pull_cache0(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE) || !(fifo->cache0.pull.pull0 & 1) || (fifo->intr & NV4_PFIFO_CACHE_ERROR) || fifo->cache0.put == fifo->cache0.get || !nv4_fifo_deliver(d, &fifo->cache0.pull, fifo->cache0.chid, fifo->cache0.method, fifo->cache0.data, 0))
        return 0;
    fifo->cache0.get = fifo->cache0.put;
    return 1;
}

/* Stops the pusher with DMA_STATE error `error` and PFIFO interrupt `intr`; NV4_TRACE logs it. */
static void
nv4_fifo_fault(nv_t *d, unsigned error, uint32_t intr)
{
    nv_fifo_t *fifo = &d->fifo;
    if (d->trace)
        pclog("NV4 PUSHER ERROR ch=%u error=%u get=%08x state=%08x\n", fifo->push1 & d->channel_mask, error,
              fifo->dma_get, fifo->dma_state);
    fifo->dma_state = (fifo->dma_state & 0x1fffffffu) | (error << 29);
    fifo->dma_push |= 0x1000;
    fifo->intr |= intr;
}

/* Whether the puller takes `method`: every method from 100h, which go to the engines, and of PFIFO's own below it
   the bind at 0 and, on the NV10 family, REF_CNT. The pusher stops at a data word for any other with INVALID_MTHD
   (envytools' DMA pusher and puller documentation). */
static int
nv4_fifo_puller_knows(const nv_t *d, unsigned method)
{
    return !method || method >= NV4_PFIFO_METHODS_END || (method == NV10_SUBCHAN_REF_CNT && d->chip->fifo_reference);
}

static int
nv4_fifo_enqueue(nv_t *d, uint32_t method, uint32_t data)
{
    nv_fifo_t     *fifo = &d->fifo;
    const uint32_t next = (fifo->put + 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
    if (fifo->cache_full || next == fifo->get)
        return 0;

    fifo->cache[fifo->put].method = method;
    fifo->cache[fifo->put].data   = data;
    fifo->put                     = next;
    if (d->trace_bus)
        always_log("NV PFIFO W ch=%u subch=%u method=%04x value=%08x\n",
                   fifo->push1 & d->channel_mask, (method >> 13) & 7, method & 0x1ffc, data);
    if (d->trace)
        pclog("NV4 CACHE1 METHOD ch=%u method=%04x data=%08x\n", fifo->push1 & d->channel_mask, method, data);
    return 1;
}

/* Copies the pushbuffer's DMA object at DMA_INSTANCE into DMA_CTL and DMA_LIMIT and returns its flags word, or 0 when
   the pusher cannot use it (a target it does not reach, or no page table). */
static uint32_t
nv4_fifo_load_dma_object(nv_t *d)
{
    nv_fifo_t     *fifo     = &d->fifo;
    const uint32_t instance = fifo->dma_instance << 4;
    const uint32_t flags    = nv_ramin_readl(d, instance);
    const unsigned target   = (flags >> 16) & 3;
    if (target == 1 || (target == 0 && !d->chip->fifo_vram_pushbuffer) || !(flags & 0x1000))
        return 0;
    fifo->dma_ctl   = NV4_PFIFO_DMA_CTL_VALID | (flags & 0x33000u) | ((flags >> 20) & 0xffcu);
    fifo->dma_limit = nv_ramin_readl(d, instance + 4);
    return flags;
}

static void
nv4_fifo_pump(nv_t *d)
{
    nv_fifo_t     *fifo    = &d->fifo;
    const unsigned channel = fifo->push1 & d->channel_mask;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE))
        return;
    /* The copy reloads whenever VALID is clear, with the pusher and CACHE1 off too: the resource managers' manual
       switch (nvHalFifoContextSwitch_NV04/_NV10) loads a RAMFC record, writes DMA_CTL 21000h and polls bit 31.
       PIO channels have no pushbuffer descriptor to load. */
    if (d->chip->fifo_dma_ctl_valid && !(fifo->dma_ctl & NV4_PFIFO_DMA_CTL_VALID)) {
        if (fifo->push1 & 0x100)
            nv4_fifo_load_dma_object(d);
        else
            fifo->dma_ctl |= NV4_PFIFO_DMA_CTL_VALID;
    }
    if (!(d->pci[4] & PCI_COMMAND_L_BM) || !(fifo->push0 & 1) || !(fifo->push1 & 0x100) || !(fifo->channel_mode & (1u << channel)) || (fifo->dma_push & 0x1001) != 1 || fifo->dma_get == fifo->dma_put)
        return;

    const uint32_t flags = nv4_fifo_load_dma_object(d);
    if (!flags) {
        nv4_fifo_fault(d, 6, NV4_PFIFO_DMA_ERROR);
        return;
    }
    const uint32_t instance = fifo->dma_instance << 4;
    const uint32_t limit    = fifo->dma_limit;
    const uint32_t adjust   = flags >> 20;
    const int      local    = !(flags & 0x30000); /* target 0 loads only where the pusher reads VRAM */
    const uint32_t end      = local ? d->svga.vram_mask : UINT32_MAX;
    if (nv4_fifo_slice_over(d))
        return;
    for (unsigned budget = 0; budget < 8192 && fifo->dma_get != fifo->dma_put; ++budget) {
        const uint32_t get = fifo->dma_get;
        if ((get & 3) || get > limit || limit - get < 3 || get > UINT32_MAX - adjust) {
            nv4_fifo_fault(d, 6, NV4_PFIFO_DMA_ERROR);
            return;
        }

        const uint32_t offset = get + adjust;
        const uint32_t entry  = instance + 8 + ((flags & 0x2000) ? 0 : (offset >> 12) * 4);
        const uint32_t pte    = entry < NV4_PRAMIN_SIZE ? nv_ramin_readl(d, entry) : 0;
        fifo->dma_tlb_pte     = pte;
        // A linear object's one PTE needs no present bit: nouveau's and xf86-video-nv's leave it clear.
        if (!(flags & 0x2000) && !(pte & 1)) {
            nv4_fifo_fault(d, 6, NV4_PFIFO_DMA_PTE);
            return;
        }

        const uint32_t base         = pte & 0xfffff000u;
        const uint32_t displacement = (flags & 0x2000) ? offset : offset & 0xfff;
        if (base > end || displacement > end - base || end - base - displacement < 3) {
            nv4_fifo_fault(d, 6, NV4_PFIFO_DMA_ERROR);
            return;
        }
        const uint32_t addr = base + displacement;
        uint32_t       word;
        if (local) {
            nv_gfx3d_read_pushbuffer(d, addr, sizeof(word));
            word = nv_pfb_vram_readl(d, addr);
        } else if (nv_gfx3d_batching(d)) {
            // A DMA pushbuffer can live in the host bridge's AGP aperture.
            const uint8_t *data = nv_dma_system_ptr(d, addr, sizeof(word));
            if (data) {
                word = (uint32_t) data[0] | ((uint32_t) data[1] << 8) | ((uint32_t) data[2] << 16) | ((uint32_t) data[3] << 24);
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
            if (!nv4_fifo_puller_knows(d, method & 0x1ffc)) {
                nv4_fifo_fault(d, 2, NV4_PFIFO_DMA_ERROR);
                return;
            }
            if (!nv4_fifo_enqueue(d, method, word))
                return;
            const uint32_t next = (method & 1) ? method : (method & 0xe000) | ((method + 4) & 0x1ffc);
            fifo->dma_state     = next | ((count - 1) << 18);
        } else if ((word & 0xe0000003) == NV4_PFIFO_CMD_JUMP) {
            fifo->dma_get = word & 0x1ffffffc;
            continue;
        } else if ((word & 0xe0030003) == 0) {
            fifo->dma_state = word & 0x1ffcfffcu;
        } else if (d->chip->fifo_non_increasing && (word & 0xe0030003) == NV10_PFIFO_CMD_NON_INCREASING) {
            fifo->dma_state = (word & 0x1ffcfffcu) | 1;
        } else {
            nv4_fifo_fault(d, 4, NV4_PFIFO_DMA_ERROR);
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
    const int      reference = d->chip->fifo_reference;
    const unsigned offset    = reference ? 4 : 0;
    const uint32_t old       = nv4_ramfc_offset(fifo, fifo->push1 & d->channel_mask);
    if (fifo->push1 & 0x100) {
        nv4_ramfc_writel(d, old, fifo->dma_put);
        nv4_ramfc_writel(d, old + 4, fifo->dma_get);
        if (reference)
            nv4_ramfc_writel(d, old + 8, fifo->ref);
        nv4_ramfc_writel(d, old + 8 + offset, fifo->dma_instance);
        nv4_ramfc_writel(d, old + 0xc + offset, fifo->dma_state);
        nv4_ramfc_writel(d, old + 0x10 + offset, fifo->dma_fetch);
    }
    nv4_ramfc_writel(d, old + 0x14 + offset, fifo->pull.engines);
    nv4_ramfc_writel(d, old + 0x18 + offset, fifo->pull.pull1);

    const uint32_t next = nv4_ramfc_offset(fifo, channel);
    fifo->dma_put       = nv_ramin_readl(d, next) & ~3u;
    fifo->dma_get       = nv_ramin_readl(d, next + 4) & ~3u;
    if (reference)
        fifo->ref = nv_ramin_readl(d, next + 8);
    fifo->dma_instance = nv_ramin_readl(d, next + 8 + offset) & 0xffff;
    fifo->dma_ctl &= ~NV4_PFIFO_DMA_CTL_VALID;
    fifo->dma_state    = nv_ramin_readl(d, next + 0xc + offset);
    fifo->dma_fetch    = nv_ramin_readl(d, next + 0x10 + offset);
    fifo->pull.engines = nv_ramin_readl(d, next + 0x14 + offset);
    fifo->pull.pull1   = nv_ramin_readl(d, next + 0x18 + offset);
    const int dma      = (fifo->channel_mode >> channel) & 1;
    fifo->push1        = (dma << 8) | channel;
    fifo->dma_push     = dma;
    fifo->slice_start  = tsc;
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
    const nv_fifo_t *fifo  = &d->fifo;
    const unsigned   count = (fifo->dma_state >> 18) & 0x7ff;
    if (!count || !(fifo->dma_state & 1) || (fifo->dma_state & 0x1ffc) < NV10_3D_VTXBUF_DATA || fifo->dma_put <= fifo->dma_get || nv_pgraph_notify_armed(d) || nv4_fifo_cache_empty(fifo) || !nv10_fifo_inline_method(d))
        return 0;

    // Celsius inline methods only write VRAM. Refill within a verified system RAM span after draining them.
    nv_dma_t dma;
    uint32_t address;
    if (!nv_dma_load(d, fifo->dma_instance, &dma) || !dma.target)
        return 0;
    const unsigned span   = nv_dma_span(d, &dma, fifo->dma_get, 0, &address);
    const unsigned length = MIN(span, MIN(count * 4, fifo->dma_put - fifo->dma_get)) & ~3u;
    return length && nv_dma_system_ptr(d, address, length) ? length / 4 : 0;
}

static void
nv4_fifo_retire_cache(nv_t *d)
{
    nv_fifo_t *fifo = &d->fifo;
    nv4_fifo_pull_cache0(d);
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

    if (nv_pmc_enabled(d, NV4_PFIFO_ENABLE) && (fifo->caches & 1) && (fifo->push0 & 1) && nv4_fifo_cache_empty(fifo) && !(fifo->intr & NV4_PFIFO_CACHE_ERROR) && (!(fifo->push1 & 0x100) || fifo->dma_get == fifo->dma_put || nv4_fifo_slice_over(d))) {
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

/* Whether PIO channel `channel` owns CACHE1. */
static int
nv4_fifo_pio_owner(const nv_t *d, unsigned channel)
{
    return (d->fifo.push1 & (0x100 | d->channel_mask)) == channel;
}

/* Whether CACHE1 can pass to another PIO channel: REASSIGN set, CACHE1 and RAMRO empty, the DMA channel owning it
   idle. */
static int
nv4_fifo_switch_allowed(const nv_fifo_t *fifo)
{
    return (fifo->caches & 1) && nv4_fifo_cache_empty(fifo) && nv_runout_empty(&fifo->runout) && !((fifo->push1 & 0x100) && fifo->dma_get != fifo->dma_put);
}

/* CACHE1 entries its owner can still write. */
static unsigned
nv4_fifo_room(const nv_fifo_t *fifo)
{
    return fifo->cache_full ? 0 : (fifo->get - fifo->put - 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
}

static unsigned
nv4_fifo_pio_free(const nv_t *d, unsigned channel)
{
    const nv_fifo_t *fifo = &d->fifo;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE) || !(fifo->push0 & 1) || (fifo->channel_mode & (1u << channel)) || (fifo->intr & NV4_PFIFO_CACHE_ERROR) || fifo->runout.ran_out)
        return 0;
    if (nv4_fifo_pio_owner(d, channel))
        return nv4_fifo_room(fifo) * 4;
    return nv4_fifo_switch_allowed(fifo) ? (NV4_PFIFO_CACHE_ENTRIES - 1) * 4 : 0;
}

/* Why the pusher refuses a PIO write from `channel` to `method`, or -1 when CACHE1 takes it: NV3's checks (envytools
   hwtest/pfifo.cc), whose reasons NVIDIA's runout handler decodes on NV4 to NV15 too. */
static int
nv4_fifo_pio_refusal(const nv_t *d, unsigned channel, unsigned method)
{
    const nv_fifo_t *fifo = &d->fifo;
    if (method && method < NV4_PFIFO_METHODS_END)
        return NV_RUNOUT_RESERVED_ACCESS;
    if (!(fifo->push0 & 1))
        return NV_RUNOUT_NO_CACHE;
    if (!nv4_fifo_pio_owner(d, channel))
        return nv4_fifo_switch_allowed(fifo) ? -1 : NV_RUNOUT_NO_CACHE;
    if (fifo->runout.ran_out)
        return NV_RUNOUT_CACHE_RAN_OUT;
    return nv4_fifo_room(fifo) ? -1 : NV_RUNOUT_FREE_COUNT_OVERRUN;
}

/* A PIO write to USER offset `address` (channel, subchannel and method): into CACHE1, or logged in RAMRO. */
static void
nv4_fifo_pio_write(nv_t *d, unsigned channel, uint32_t address, uint32_t data)
{
    nv_fifo_t *fifo = &d->fifo;
    if (!nv_pmc_enabled(d, NV4_PFIFO_ENABLE))
        return;
    const int refusal = nv4_fifo_pio_refusal(d, channel, address & 0x1ffc);
    if (refusal >= 0) {
        if (nv4_fifo_pio_owner(d, channel))
            fifo->runout.ran_out = 1;
        fifo->intr |= nv_runout_log(d, &fifo->runout, address, data, (unsigned) refusal, 0, 0xf, 1);
        nv_pmc_update_irq(d);
        return;
    }
    if (!nv4_fifo_pio_owner(d, channel))
        nv4_fifo_switch(d, channel);
    nv4_fifo_enqueue(d, address & 0xfffc, data);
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
        case NV4_PFIFO_DELAY:
            return fifo->wait_retry;
        case NV4_PFIFO_DMA_TIMESLICE:
            return fifo->dma_timeslice;
        case NV4_PFIFO_PIO_TIMESLICE:
            return fifo->pio_timeslice;
        case NV4_PFIFO_TIMESLICE:
            return fifo->timeslice;
        // CACHE_ERROR0 or CACHE_ERROR1: the cache whose puller holds the error
        case NV4_PFIFO_DEBUG_0:
            if (!d->chip->fifo_error_status || !(fifo->intr & NV4_PFIFO_CACHE_ERROR))
                return 0;
            return fifo->cache0.pull.pull0 & 0x110 ? 1 : 0x10;
        case NV4_PFIFO_INTR:
            return fifo->intr;
        case NV4_PFIFO_INTR_ENABLE:
            return fifo->intr_enable;
        case NV4_PFIFO_RAMHT:
            return fifo->ramht;
        case NV4_PFIFO_RAMFC:
            return fifo->ramfc;
        case NV4_PFIFO_RAMRO:
            return fifo->runout.base >> 8 | (uint32_t) fifo->runout.large << 16;
        case NV4_PFIFO_RUNOUT_STATUS:
            return nv_runout_status(&fifo->runout);
        case NV4_PFIFO_RUNOUT_PUT:
            return fifo->runout.put;
        case NV4_PFIFO_RUNOUT_GET:
            return fifo->runout.get;
        case NV4_PFIFO_CACHES:
            return fifo->caches;
        case NV4_PFIFO_CHANNEL_MODE:
            return fifo->channel_mode;
        case NV4_PFIFO_CHANNEL_DMA_PENDING:
            return fifo->pending;
        case NV4_PFIFO_CACHE0_PUSH0:
            return fifo->cache0.push0;
        case NV4_PFIFO_CACHE0_PUSH1:
            return fifo->cache0.chid;
        case NV4_PFIFO_CACHE0_PUT:
            return fifo->cache0.put;
        case NV4_PFIFO_CACHE0_STATUS:
            return fifo->cache0.put == fifo->cache0.get ? 0x10 : 0x100;
        case NV4_PFIFO_CACHE0_PULL0:
            return fifo->cache0.pull.pull0;
        case NV4_PFIFO_CACHE0_PULL1:
            return fifo->cache0.pull.pull1;
        case NV4_PFIFO_CACHE0_HASH:
            return fifo->cache0.pull.hash;
        case NV4_PFIFO_CACHE0_GET:
            return fifo->cache0.get;
        case NV4_PFIFO_CACHE0_ENGINE:
            return fifo->cache0.pull.engines;
        case NV4_PFIFO_CACHE0_METHOD:
            return fifo->cache0.method;
        case NV4_PFIFO_CACHE0_DATA:
            return fifo->cache0.data;
        case NV4_PFIFO_CACHE1_PUSH0:
            return fifo->push0;
        case NV4_PFIFO_CACHE1_PUSH1:
            return fifo->push1;
        case NV4_PFIFO_CACHE1_PUT:
            return fifo->put << 2;
        case NV4_PFIFO_CACHE1_STATUS:
            if (nv4_fifo_cache_empty(fifo))
                return 0x10;
            return fifo->cache_full ? 0x100 : 0;
        case NV4_PFIFO_CACHE1_STATUS1:
            return fifo->runout.ran_out;
        case NV4_PFIFO_CACHE1_DMA_PUSH:
            return fifo->dma_push | (fifo->dma_get == fifo->dma_put ? 0x100 : 0);
        case NV4_PFIFO_CACHE1_DMA_FETCH:
            return fifo->dma_fetch;
        case NV4_PFIFO_CACHE1_DMA_STATE:
            return fifo->dma_state;
        case NV4_PFIFO_CACHE1_DMA_INSTANCE:
            return fifo->dma_instance;
        case NV4_PFIFO_CACHE1_DMA_CTL:
            return fifo->dma_ctl;
        case NV4_PFIFO_CACHE1_DMA_LIMIT:
            return fifo->dma_limit;
        case NV4_PFIFO_CACHE1_DMA_TLB_PTE:
            return fifo->dma_tlb_pte;
        case NV4_PFIFO_CACHE1_DMA_PUT:
            return fifo->dma_put;
        case NV4_PFIFO_CACHE1_DMA_GET:
            return fifo->dma_get;
        case NV10_PFIFO_CACHE1_REF:
            return fifo->ref;
        case NV4_PFIFO_CACHE1_PULL0:
            return fifo->pull.pull0;
        case NV4_PFIFO_CACHE1_PULL1:
            return fifo->pull.pull1;
        case NV4_PFIFO_CACHE1_HASH:
            return fifo->pull.hash;
        case NV4_PFIFO_CACHE1_GET:
            return fifo->get << 2;
        case NV4_PFIFO_CACHE1_ENGINE:
            return fifo->pull.engines;
        default:
            return 0;
    }
}

/* A PULL0 write changes ACCESS alone; a HASH write clears PULL0's error statuses. */
static void
nv4_fifo_pull0_write(nv_puller_t *p, uint32_t value)
{
    p->pull0 = (p->pull0 & ~1u) | (value & 1);
}

static void
nv4_fifo_hash_write(nv_puller_t *p, uint32_t value)
{
    p->hash = value & 0x1ffff;
    p->pull0 &= 1;
}

void
nv_pfifo_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_fifo_t *fifo       = &d->fifo;
    const int  timeslices = d->chip->fifo_timeslices;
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
        case NV4_PFIFO_DELAY:
            if (timeslices)
                fifo->wait_retry = value & 0x3ff;
            return;
        case NV4_PFIFO_DMA_TIMESLICE:
            if (timeslices)
                fifo->dma_timeslice = value & 0x0101ffff;
            return;
        case NV4_PFIFO_PIO_TIMESLICE:
            if (timeslices)
                fifo->pio_timeslice = value & 0x0101ffff;
            return;
        case NV4_PFIFO_TIMESLICE:
            if (timeslices)
                fifo->timeslice = value & 0x3ffff;
            return;
        case NV4_PFIFO_INTR:
            fifo->intr &= ~value;
            break;
        case NV4_PFIFO_INTR_ENABLE:
            fifo->intr_enable = value & 0x11111;
            break;
        case NV4_PFIFO_RAMHT:
            fifo->ramht = value & 0x030301f0;
            break;
        case NV4_PFIFO_RAMFC:
            fifo->ramfc = value & d->chip->fifo_ramfc_mask;
            break;
        case NV4_PFIFO_RAMRO:
            fifo->runout.base  = (value & 0x1fe) << 8;
            fifo->runout.large = (value >> 16) & 1;
            break;
        case NV4_PFIFO_RUNOUT_PUT:
            nv_runout_set_put(&fifo->runout, value);
            break;
        case NV4_PFIFO_RUNOUT_GET:
            nv_runout_set_get(&fifo->runout, value);
            break;
        case NV4_PFIFO_CACHES:
            fifo->caches = value & 1;
            break;
        case NV4_PFIFO_CHANNEL_MODE:
            fifo->channel_mode = value & (UINT32_MAX >> (31 - d->channel_mask));
            break;
        case NV4_PFIFO_CHANNEL_DMA_PENDING:
            fifo->pending = value & (UINT32_MAX >> (31 - d->channel_mask));
            break;
        // CACHE0's one entry: PUT and GET are 0 or 4; the rest as CACHE1's
        case NV4_PFIFO_CACHE0_PUSH0:
            fifo->cache0.push0 = value & 1;
            break;
        case NV4_PFIFO_CACHE0_PUSH1:
            fifo->cache0.chid = value & d->channel_mask;
            break;
        case NV4_PFIFO_CACHE0_PUT:
            fifo->cache0.put = value & 4;
            break;
        case NV4_PFIFO_CACHE0_PULL0:
            nv4_fifo_pull0_write(&fifo->cache0.pull, value);
            break;
        case NV4_PFIFO_CACHE0_PULL1:
            fifo->cache0.pull.pull1 = value & 1;
            break;
        case NV4_PFIFO_CACHE0_HASH:
            nv4_fifo_hash_write(&fifo->cache0.pull, value);
            break;
        case NV4_PFIFO_CACHE0_GET:
            fifo->cache0.get = value & 4;
            break;
        case NV4_PFIFO_CACHE0_ENGINE:
            fifo->cache0.pull.engines = value & 0x11111111;
            break;
        case NV4_PFIFO_CACHE0_METHOD:
            fifo->cache0.method = value & 0xfffc;
            break;
        case NV4_PFIFO_CACHE0_DATA:
            fifo->cache0.data = value;
            break;
        case NV4_PFIFO_CACHE1_PUSH0:
            fifo->push0 = value & 1;
            break;
        case NV4_PFIFO_CACHE1_PUSH1:
            fifo->push1 = value & (0x100 | d->channel_mask);
            break;
        case NV4_PFIFO_CACHE1_PUT:
            fifo->put            = (value >> 2) & (NV4_PFIFO_CACHE_ENTRIES - 1);
            fifo->cache_full     = 0;
            fifo->runout.ran_out = 0;
            break;
        case NV4_PFIFO_CACHE1_DMA_PUSH:
            fifo->dma_push = value & 0x1001;
            break;
        case NV4_PFIFO_CACHE1_DMA_FETCH:
            fifo->dma_fetch = value & 0xfe0f8;
            break;
        case NV4_PFIFO_CACHE1_DMA_STATE:
            fifo->dma_state = value & (d->chip->fifo_non_increasing ? 0xfffcfffd : 0xfffcfffc);
            break;
        case NV4_PFIFO_CACHE1_DMA_INSTANCE:
            if (fifo->dma_instance != (value & 0xffff))
                fifo->dma_ctl &= ~NV4_PFIFO_DMA_CTL_VALID;
            fifo->dma_instance = value & 0xffff;
            break;
        case NV4_PFIFO_CACHE1_DMA_CTL:
            fifo->dma_ctl = value;
            break;
        case NV4_PFIFO_CACHE1_DMA_LIMIT:
            fifo->dma_limit = value;
            break;
        case NV4_PFIFO_CACHE1_DMA_TLB_PTE:
            fifo->dma_tlb_pte = value;
            break;
        case NV4_PFIFO_CACHE1_DMA_PUT:
            fifo->dma_put = value & ~3u;
            break;
        case NV4_PFIFO_CACHE1_DMA_GET:
            fifo->dma_get = value & ~3u;
            break;
        case NV10_PFIFO_CACHE1_REF:
            if (d->chip->fifo_reference)
                fifo->ref = value;
            break;
        case NV4_PFIFO_CACHE1_PULL0:
            nv4_fifo_pull0_write(&fifo->pull, value);
            break;
        case NV4_PFIFO_CACHE1_PULL1:
            fifo->pull.pull1 = value & 1;
            break;
        case NV4_PFIFO_CACHE1_HASH:
            nv4_fifo_hash_write(&fifo->pull, value);
            break;
        case NV4_PFIFO_CACHE1_GET:
            {
                const unsigned mask = NV4_PFIFO_CACHE_ENTRIES - 1;
                const unsigned get  = (value >> 2) & mask;
                // A driver can restore the preceding GET after the DMA pusher refills the cache.
                if (get != fifo->get)
                    fifo->cache_full = d->chip->fifo_restore_full && get == fifo->put && ((get + 1) & mask) == fifo->get;
                fifo->get = get;
                break;
            }
        case NV4_PFIFO_CACHE1_ENGINE:
            fifo->pull.engines = value & 0x11111111;
            break;
        default:
            return;
    }
    nv_pfifo_service(d);
}

/* The user window has one 64 KB page per channel. */
uint32_t
nv_pfifo_user_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_fifo_t *fifo    = &d->fifo;
    const unsigned   channel = (addr - NV4_PFIFO_USER_BASE) >> 16;
    const unsigned   method  = addr & 0x1fff;
    if (channel > d->channel_mask)
        return 0;
    if (method == NV4_PFIFO_USER_FREE)
        return nv4_fifo_pio_free(d, channel);
    if (method == NV4_PFIFO_USER_DMA_GET) {
        if (channel == (fifo->push1 & d->channel_mask) && (fifo->push1 & 0x100))
            return fifo->dma_get;
        return nv_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 4);
    }
    if (method == NV10_PFIFO_USER_REF && d->chip->fifo_reference) {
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
                                       : nv_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 8 + (d->chip->fifo_reference ? 4 : 0)) & 0xffff;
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
    nv_fifo_t     *fifo    = &d->fifo;
    const unsigned channel = (addr - NV4_PFIFO_USER_BASE) >> 16;
    if (channel > d->channel_mask)
        return;
    if (!(fifo->channel_mode & (1u << channel))) {
        nv4_fifo_pio_write(d, channel, addr - NV4_PFIFO_USER_BASE, value);
    } else if ((addr & 0x1fff) == NV4_PFIFO_USER_DMA_PUT) {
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
