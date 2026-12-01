/*
 * 86Box NVIDIA NV4 to NV15 PGRAPH: registers, context, traps and dispatch.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include "vid_nv.h"

static unsigned
nv4_graph_subchannel(const nv_graph_t *graph)
{
    return (graph->ctx_user >> 13) & 7;
}

/* The context cache entry of `subchannel`. */
uint32_t *
nv_pgraph_context(nv_t *d, unsigned subchannel)
{
    return d->graph.context[subchannel];
}

/* The context words of the object bound to `subchannel`. */
uint32_t *
nv_pgraph_object(nv_t *d, unsigned subchannel)
{
    nv_graph_t *graph = &d->graph;
    if (d->chip->graph_current_object && subchannel == nv4_graph_subchannel(graph))
        return graph->current;
    return graph->context[subchannel];
}

/* A class module on `subchannel` of the current channel holds streamed data that its methods `first` to `last` add
   to; any other method, and anything that looks at PGRAPH or VRAM, has `settle` draw it first. */
void
nv_pgraph_hold(nv_t *d, unsigned subchannel, unsigned first, unsigned last, void (*settle)(nv_t *d))
{
    nv_held_stream_t *held = &d->graph.held;
    if (held->settle && held->settle != settle)
        nv_pgraph_settle(d);
    held->settle = settle;
    held->channel = nv_pgraph_channel(d);
    held->subchannel = subchannel;
    held->first = first;
    held->last = last;
}

/* Draws the streamed data a class module holds. */
void
nv_pgraph_settle(nv_t *d)
{
    void (*settle)(nv_t *d) = d->graph.held.settle;
    if (settle) {
        d->graph.held.settle = NULL;
        settle(d);
    }
}

static void
nv4_graph_complete_notify(nv_t *d, const nv_notifier_t *notifier)
{
    nv_graph_t *graph = &d->graph;
    nv_pgraph_settle(d);
    if (!notifier->target) {
        for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++)
            nv_gfx3d_sync(d, notifier->address[i], 1);
    }
    nv_dma_store_notifier(d, notifier, 0);
    if (!notifier->target)
        nv_gfx3d_written(d, 0, d->svga.vram_mask + 1);
    if (graph->notify & NV4_NOTIFY_AWAKEN) {
        graph->source |= NV4_PGRAPH_NOTIFICATION;
        graph->intr |= NV4_PGRAPH_NOTIFY;
    }
    graph->notify &= ~NV4_NOTIFY_ARMED;
}

/* PGRAPH forwards these methods to the driver's interrupt handler. */
static int
nv4_graph_software_method(const nv_class_t *cls, unsigned method)
{
    for (unsigned i = 0; i < sizeof(cls->software) / sizeof(cls->software[0]); i++) {
        if (method >= cls->software[i][0] && method <= cls->software[i][1] && cls->software[i][1])
            return 1;
    }
    return 0;
}

static int
nv4_graph_trap_address(const nv_t *d, unsigned channel, uint32_t entry)
{
    return (channel << d->chip->graph_trap_channel_shift) |
           (((entry >> 13) & 7) << d->chip->graph_trap_subchannel_shift) | (entry & 0x1ffc);
}

int
nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    const nv_held_stream_t *held = &graph->held;
    if (held->settle && (channel != held->channel || ((entry >> 13) & 7) != held->subchannel ||
                         (entry & 0x1ffc) < held->first || (entry & 0x1ffc) > held->last))
        nv_pgraph_settle(d);
    if (!nv_pmc_enabled(d, NV4_PGRAPH_ENABLE) || !graph->access || graph->intr || graph->notify_deferred)
        return 0;

    graph->trap_addr = nv4_graph_trap_address(d, channel, entry);
    graph->trap_data = data;
    const unsigned subchannel = (entry >> 13) & 7;
    if (!(graph->ctx_control & 0x10000) || ((graph->ctx_user >> 24) & d->channel_mask) != channel) {
        graph->intr |= NV4_PGRAPH_CONTEXT_SWITCH;
        graph->access = 0;
        if (d->trace)
            pclog("NV4 PGRAPH CONTEXT SWITCH addr=%08x data=%08x\n", graph->trap_addr, data);
        return 0;
    }

    const unsigned method = entry & 0x1ffc;
    const int complete_notify = (graph->notify & NV4_NOTIFY_ARMED) && method && method != 0x104 && method != 0x180;
    nv_notifier_t notifier;
    int handled;
    if (complete_notify) {
        nv_gfx3d_flush(d);
        if (timer_is_enabled(&d->graph_event) ||
            !nv_dma_notifier_address(d, nv_pgraph_object(d, subchannel)[1] >> 16, 0, &notifier))
            return 0;
    }
    const int notify_method = method == 0x104 || method == 0x100;
    const unsigned class_id = nv_pgraph_object(d, subchannel)[0] & 0xff;
    const nv_class_t *cls = d->classes[class_id];
    const int celsius = cls->rules & NV_CLASS_CELSIUS;
    const int array_read = celsius && ((method >= 0xe00 && method < 0x1000) ||
                         (method >= 0x1100 && method < 0x1200) || (method >= 0x1400 && method < 0x1600));
    if (nv_gfx3d_active(d) && (method < 0x200 || !celsius || array_read)) {
        if (!complete_notify && !notify_method)
            nv_gfx3d_flush(d);
        const int bind = method == 0;
        // Completion synchronizes the notifier's own bytes; CPU and scanout reads synchronize their ranges.
        // Celsius vertex and state DMA binds only read a descriptor through the RAMIN barrier.
        const int gpu_safe = bind || notify_method || array_read ||
                             (method >= cls->gpu_safe[0] && method <= cls->gpu_safe[1]);
        if (!nv_gfx3d_deferred(d) || !gpu_safe)
            nv_gfx3d_release(d);
    }
    if (method == 0) {
        nv_bind_load(d, subchannel, data);
    } else if (method == 0x104 && class_id) {
        if (data > 1 || (graph->notify & NV4_NOTIFY_ARMED) || !(nv_pgraph_object(d, subchannel)[1] >> 16))
            return 0;
        graph->notify = (graph->notify & ~NV4_NOTIFY_AWAKEN) |
                        NV4_NOTIFY_ARMED | (data ? NV4_NOTIFY_AWAKEN : 0);
    } else if (method == 0x100 && class_id) {
        // Nop has no work. It still completes an armed notifier.
    } else if ((cls->flip_base && method >= 0x120 && method <= 0x130) ||
               ((cls->rules & NV_CLASS_FLIP_HEAD) && method == 0x134)) {
        if (!nv_surface_flip_method(d, cls->flip_base, method, data))
            return 0;
    } else if (method == 0x180 && (cls->rules & NV_CLASS_NOTIFY_DMA)) {
        if (!nv_bind_dma(d, subchannel, NV_BIND_NOTIFIER, 3, data))
            return 0;
    } else if (method == 0x184 && (cls->rules & NV_CLASS_DMA_A)) {
        if (!nv_bind_dma(d, subchannel, NV_BIND_DMA_A, 2, data))
            return 0;
    } else if ((cls->rules & NV_CLASS_WAIT_IDLE) && method == 0x108 && !data) {
        if (timer_is_enabled(&d->graph_event))
            return 0;
    } else if (method == cls->surface2d_method && nv10_bind_surface_2d(d, subchannel, cls->rules & NV_CLASS_SWIZZLED, data)) {
        // NV10 patches the 2D surface the object draws to.
    } else if (method == cls->surface2d_method && !(cls->rules & NV_CLASS_SURFACE2D_SOFT)) {
        return 0;
    } else if (method >= cls->context[0] && method <= cls->context[1]) {
        if (!nv10_bind_context(d, subchannel, cls->context_slots[(method - cls->context[0]) >> 2], data))
            return 0;
    } else if (method == cls->conversion_method || method == cls->operation_method) {
        if (!nv10_bind_operation(d, subchannel, method == cls->operation_method, data))
            return 0;
    } else if (nv4_graph_software_method(cls, method)) {
        graph->status = NV4_PGRAPH_PROTECTION_FAULT;
        graph->source = NV4_PGRAPH_ILLEGAL_METHOD;
        graph->intr |= NV4_PGRAPH_NOTIFY;
        graph->access = 0;
        if (d->trace)
            pclog("NV4 PGRAPH SOFTWARE addr=%08x data=%08x\n", graph->trap_addr, data);
    } else if ((handled = cls->method ? cls->method(d, cls, channel, subchannel, method, data) : 0) < 0) {
        return 0;
    } else if (!handled && !nv_ctx_2d_format(d, cls, subchannel, method, data)) {
        if (d->trace_errors && !d->trace_method_blocked) {
            pclog("NV4 PGRAPH BLOCKED class=%02x channel=%u subchannel=%u method=%04x data=%08x "
                  "context=%08x/%08x/%08x surface=%08x valid=%08x type=%08x\n",
                  class_id, channel, subchannel, method, data, nv_pgraph_object(d, subchannel)[0],
                  nv_pgraph_object(d, subchannel)[1], nv_pgraph_object(d, subchannel)[2], nv_surface_formats(d),
                  graph->context_valid, nv_surface_type(d));
            if (cls->report)
                cls->report(d, channel, method);
            d->trace_method_blocked = 1;
        }
        return 0;
    }
    d->trace_method_blocked = 0;
    if (!d->chip->graph_current_object || !method || subchannel != nv4_graph_subchannel(graph))
        memcpy(graph->current, graph->context[subchannel], sizeof(graph->current));
    graph->ctx_user = (graph->ctx_user & ~0xe000u) | (subchannel << 13);
    if (complete_notify && !graph->intr) {
        nv_gfx3d_flush(d);
        if (timer_is_enabled(&d->graph_event)) {
            graph->deferred_notifier = notifier;
            graph->notify_deferred = 1;
        } else
            nv4_graph_complete_notify(d, &notifier);
    }
    return 1;
}

/* Runs the method held in the FIFO stage, if any, and says whether one was held. */
int
nv10_pgraph_run_stage(nv_t *d)
{
    nv_graph_t *graph = &d->graph;
    if (!(graph->fifo_stage_method & NV10_PGRAPH_FIFO_STAGE_VALID))
        return 0;
    const unsigned channel = (graph->fifo_stage_method >> 20) & d->channel_mask;
    const unsigned subchannel = (graph->fifo_stage_method >> 16) & 7;
    const uint32_t entry = (subchannel << 13) | (graph->fifo_stage_method & 0x1ffc);
    // Stage 2 already contains a resolved method and bypasses the PFIFO puller.
    if (nv_pgraph_method(d, channel, entry, graph->fifo_stage_data))
        graph->fifo_stage_method &= ~NV10_PGRAPH_FIFO_STAGE_VALID;
    return 1;
}

int
nv_pgraph_notify_armed(const nv_t *d)
{
    return (d->graph.notify & NV4_NOTIFY_ARMED) != 0;
}

/* Whether a FIFO entry is an inline vertex word for a Celsius object. */
int
nv10_pgraph_inline_vertex(nv_t *d, uint32_t entry)
{
    const unsigned subchannel = (entry >> 13) & 7;
    return (entry & 0x1ffc) >= 0x1800 &&
           (d->classes[nv_pgraph_object(d, subchannel)[0] & 0xff]->rules & NV_CLASS_CELSIUS);
}

void
nv_pgraph_reset(nv_t *d)
{
    timer_disable(&d->graph_event);
    memset(&d->graph, 0, sizeof(d->graph));
    nv10_pfb_clear_graph_map(d);
    d->trace_method_blocked = 0;
}

int
nv_pgraph_pending(const nv_t *d)
{
    return (d->graph.intr & d->graph.intr_enable) != 0;
}

void
nv_pgraph_finish_work(void *priv)
{
    nv_t *d = priv;
    if (d->graph.notify_deferred) {
        d->graph.notify_deferred = 0;
        nv4_graph_complete_notify(d, &d->graph.deferred_notifier);
    }
    nv_pfifo_service(d);
}

static void
nv4_graph_add_block(nv_t *d, uint16_t first, uint16_t last, nv_register_read_fn read, nv_register_write_fn write)
{
    nv_register_block_t *block = &d->graph_blocks[d->graph_block_count++];
    block->first = first;
    block->last = last;
    block->read = read;
    block->write = write;
}

/* Classes a chip lacks: NOP, NOTIFY and method 0 only. */
static const nv_class_t nv4_graph_no_class = { 0 };

/* Maps class IDs to the chip's classes and lists the PGRAPH register
   blocks other modules own: their ranges do not overlap. */
void
nv_pgraph_init(nv_t *d)
{
    for (unsigned i = 0; i < 256; i++)
        d->classes[i] = &nv4_graph_no_class;
    for (const nv_class_t *const *cls = d->chip->classes; *cls; cls++)
        d->classes[(*cls)->id] = *cls;

    const uint16_t dma_pitch = d->chip->graph_dma_pitch;
    const uint16_t status = d->chip->graph_status;
    nv4_graph_add_block(d, 0x434, 0x434, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x4b4, 0x4b4, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x50c, 0x50c, nv_shape_register_read, nv_shape_register_write);
    nv4_graph_add_block(d, 0x53c, 0x548, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x560, 0x56c, nv_gdi_register_read, nv_gdi_register_write);
    nv4_graph_add_block(d, 0x600, 0x60c, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x640, 0x6a0, nv_surface_register_read, nv_surface_register_write);
    nv4_graph_add_block(d, 0x724, 0x724, nv_surface_register_read, nv_surface_register_write);
    nv4_graph_add_block(d, status, status, nv_surface_register_read, nv_surface_register_write);
    nv4_graph_add_block(d, 0x800, 0x830, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x900, 0x9ff, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, dma_pitch, dma_pitch, nv_m2mf_register_read, nv_m2mf_register_write);
    nv4_graph_add_block(d, 0x1000, 0x100f, nv_m2mf_register_read, nv_m2mf_register_write);
    if (d->chip->tiling)
        nv4_graph_add_block(d, NV10_PGRAPH_TILE_BASE, NV10_PGRAPH_TILE_BASE + NV10_TILE_COUNT * 16 - 1,
                            nv10_pfb_graph_tile_read, nv10_pfb_graph_tile_write);
    if (!d->chip->celsius)
        return;
    nv4_graph_add_block(d, 0x550, 0x55f, nv10_celsius_register_read, nv10_celsius_register_write);
    nv4_graph_add_block(d, 0xe00, 0xe87, nv10_celsius_register_read, nv10_celsius_register_write);
    nv4_graph_add_block(d, NV10_PGRAPH_CELSIUS_DMA, NV10_PGRAPH_PIPE_DATA + 3, nv10_celsius_register_read,
                        nv10_celsius_register_write);
}

static const nv_register_block_t *
nv4_graph_block(const nv_t *d, uint32_t addr)
{
    for (unsigned i = 0; i < d->graph_block_count; i++) {
        const nv_register_block_t *block = &d->graph_blocks[i];
        if (addr >= block->first && addr <= block->last)
            return block;
    }
    return NULL;
}

/* Context words that only the driver's channel save and restore use. NVIDIA's
   resource manager reads each one on save and writes it back on restore. */
static uint32_t *
nv10_graph_saved_word(nv_graph_t *graph, uint32_t addr, uint32_t *mask)
{
    static const struct {
        uint16_t first, last;
        uint32_t mask;
    } words[] = {
        { 0x400, 0x430, UINT32_MAX }, // ABS_X_RAM; 434h is the clip vertex
        { 0x438, 0x4b0, UINT32_MAX }, // ABS_Y_RAM; 4B4h is the clip vertex
        { 0x4b8, 0x4fc, UINT32_MAX },
        { 0x500, 0x504, 0x300000ff }, // X_MISC, Y_MISC
        { 0x510, 0x510, 0x00ffffff }, // MISC24_0
        { 0x514, 0x514, 0xf113ffff }, // XY_LOGIC_MISC0
        { 0x518, 0x51c, 0x00111031 }, // XY_LOGIC_MISC1, _2
        { 0x520, 0x520, 0x7f7f1111 }, // XY_LOGIC_MISC3
        { 0x524, 0x530, UINT32_MAX }, // CLIPX_0, _1, CLIPY_0, _1
        { 0x534, 0x538, 0x0003ffff }, // ABS_ICLIP_XMAX, _YMAX
        { 0x570, 0x574, 0x00ffffff }, // MISC24_1, _2
        { 0x578, 0x578, 0xdfffffff }, // VALID2
        { 0x57c, 0x584, UINT32_MAX }, // PASSTHRU_0-2
        { 0x588, 0x588, 0x0000ffff }, // DIMX_TEXTURE
        { 0x58c, 0x58c, 0x0001ffff }, // WDIMX_TEXTURE
        { 0x774, 0x774, 0x0000033f }, // DVD_COLORFMT
        { 0x778, 0x778, 0x01030000 }, // SCALED_FORMAT
    };
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        if (addr >= words[i].first && addr <= words[i].last && !(addr & 3)) {
            *mask = words[i].mask;
            return &graph->saved_words[(addr - NV10_PGRAPH_SAVED_BASE) >> 2];
        }
    }
    return NULL;
}

static uint32_t *
nv4_graph_context_register(nv_t *d, uint32_t addr, uint32_t *mask)
{
    nv_graph_t *graph = &d->graph;
    const nv_chip_t *chip = d->chip;
    const unsigned current = chip->graph_ctx_current;
    const unsigned cache = chip->graph_ctx_cache;
    *mask = UINT32_MAX;
    if (addr == chip->graph_ctx_control) {
        *mask = 0x11010103;
        return &graph->ctx_control;
    }
    if (addr == chip->graph_ctx_user) {
        *mask = (d->channel_mask << 24) | 0xe000;
        return &graph->ctx_user;
    }
    if (addr >= current && addr < current + chip->graph_ctx_words * 4) {
        const unsigned field = (addr - current) >> 2;
        if (field == 3)
            *mask = 0xffff;
        return &graph->current[field];
    }
    if (addr >= cache && addr < 0x200) {
        const unsigned field = (addr - cache) >> 5;
        if (field == 3)
            *mask = 0xffff;
        return &graph->context[(addr >> 2) & 7][field];
    }
    if (!chip->graph_saved_words)
        return NULL;
    return nv10_graph_saved_word(graph, addr, mask);
}

/* `completes` is set when the access reads the register's last byte. */
static uint32_t
nv_pgraph_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_graph_t *graph = &d->graph;
    const int stage = d->chip->graph_fifo_stage;
    const nv_register_block_t *block = nv4_graph_block(d, addr);
    if (block)
        return block->read(d, addr, completes);
    uint32_t mask;
    const uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context)
        return *context;
    if (addr == d->chip->graph_status + 4)
        return graph->context_valid;
    if (addr == d->chip->graph_status + 8)
        return graph->notify;
    switch (addr) {
        case 0x100: return graph->intr;
        case 0x104: return graph->status;
        case 0x108: return graph->source;
        case 0x140: return graph->intr_enable;
        case 0x508: return graph->vertex_valid;
        case 0x700: return d->chip->graph_busy && timer_is_enabled(&d->graph_event) ? NV10_PGRAPH_BUSY : 0;
        case 0x704: return graph->trap_addr;
        case 0x708: return graph->trap_data;
        case 0x720: return graph->access;
        case 0x764: return stage ? graph->fifo_stage_method : 0;
        case 0x768: return stage ? graph->fifo_stage_data : 0;
        default: return 0;
    }
}

static void
nv_pgraph_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_graph_t *graph = &d->graph;
    const nv_chip_t *chip = d->chip;
    const nv_register_block_t *block = nv4_graph_block(d, addr);
    if (block) {
        block->write(d, addr, value);
        return;
    }
    uint32_t mask;
    uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context) {
        *context = value & mask;
        if (context == &graph->ctx_control || context == &graph->ctx_user)
            nv_pfifo_service(d);
        return;
    }
    if (addr == chip->graph_status + 4) {
        graph->context_valid = value & 0x0f731f3f;
        return;
    }
    if (addr == chip->graph_status + 8) {
        graph->notify = value & chip->graph_notify_mask;
        nv_pfifo_service(d);
        return;
    }
    switch (addr) {
        case 0x100:
            graph->intr &= ~value;
            if (value & NV4_PGRAPH_NOTIFY) {
                graph->status = 0;
                graph->source = 0;
            }
            break;
        case 0x140: graph->intr_enable = value & chip->graph_intr_mask; break;
        case 0x508: graph->vertex_valid = value & 0xf07fffff; return;
        case 0x71c:
            if (!chip->graph_flip || !(value & 3))
                return;
            nv_surface_flip_increment(d, value);
            break;
        case 0x720: graph->access = value & 1; break;
        case 0x764:
            if (chip->graph_fifo_stage)
                graph->fifo_stage_method = value & 0x3ff71ffc;
            return;
        case 0x768:
            if (chip->graph_fifo_stage)
                graph->fifo_stage_data = value;
            return;
        default: return;
    }
    nv_pfifo_service(d);
}

/* CTX_VALID: which surfaces and context objects are set. */
uint32_t
nv_pgraph_valid(const nv_t *d)
{
    return d->graph.context_valid;
}

void
nv_pgraph_set_valid(nv_t *d, uint32_t clear, uint32_t set)
{
    d->graph.context_valid = (d->graph.context_valid & ~clear) | set;
}

/* VALID1: which clip, surface and color registers are set. */
uint32_t
nv_pgraph_vertex_valid(const nv_t *d)
{
    return d->graph.vertex_valid;
}

void
nv_pgraph_set_vertex_valid(nv_t *d, uint32_t clear, uint32_t set)
{
    d->graph.vertex_valid = (d->graph.vertex_valid & ~clear) | set;
}

/* The channel whose context PGRAPH holds. */
unsigned
nv_pgraph_channel(const nv_t *d)
{
    return (d->graph.ctx_user >> 24) & d->channel_mask;
}

/* Raises PGRAPH interrupts `intr`. */
void
nv_pgraph_interrupt(nv_t *d, uint32_t intr)
{
    d->graph.intr |= intr;
}

/* Keeps PGRAPH busy for `count` pieces of drawing, one after another, each
   of `core_cycles` and of `bytes` of memory traffic. */
void
nv10_pgraph_charge_each(nv_t *d, uint64_t core_cycles, uint64_t bytes, uint64_t count)
{
    if (!d->chip->graph_busy || !core_cycles || !count)
        return;
    const double core = nv_pramdac_core_clock(d);
    const double memory = nv_pramdac_memory_clock(d) * 16;
    if (!core || !memory)
        return;

    // The SDR profile transfers up to 16 bytes per memory clock.
    const double scanout = nv_pramdac_pixel_clock(d) * ((d->svga.bpp + 7) / 8);
    const double available = scanout < memory ? memory - scanout : memory;
    const double core_us = (double) core_cycles * 1000000.0 / core;
    const double memory_us = (double) bytes * 1000000.0 / available;
    // Each relative timer delay is a signed 32:32 count of guest CPU cycles.
    const uint64_t delay = (uint64_t) MIN(MAX(core_us, memory_us) * TIMER_USEC, (double) (1ull << 62)) + 1;
    // The pieces in one delay while their sum stays a positive delay.
    const uint64_t together = MIN(count, (1ull << 62) / delay);
    uint64_t pieces = together ? together : 1;
    for (uint64_t charged = 0; charged < count; charged += pieces) {
        pieces = MIN(pieces, count - charged);
        if (timer_is_enabled(&d->graph_event))
            timer_advance_u64(&d->graph_event, delay * pieces);
        else
            timer_set_delay_u64(&d->graph_event, delay * pieces);
    }
}

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    nv10_pgraph_charge_each(d, core_cycles, bytes, 1);
}

static uint32_t
nv4_graph_bar0_read(nv_t *d, uint32_t addr, int completes)
{
    return nv_pgraph_read(d, addr - 0x400000, completes);
}

static void
nv4_graph_bar0_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_pgraph_write(d, addr - 0x400000, value);
}

const nv_register_block_t nv_pgraph_registers = { 0x400000, 0x40100f, nv4_graph_bar0_read, nv4_graph_bar0_write };
