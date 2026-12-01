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

void
nv10_pgraph_flush_raster(nv_t *d)
{
    if (d->raster_batch) {
        nv10_raster_batch_flush(d->raster_batch);
        nv10_pgraph_charge_raster(d, nv10_raster_batch_take_work(d->raster_batch));
    }
}

static unsigned
nv4_graph_subchannel(const nv_graph_t *graph)
{
    return (graph->ctx_user >> 13) & 7;
}

uint32_t *
nv_pgraph_object(nv_t *d, unsigned subchannel)
{
    nv_graph_t *graph = &d->graph;
    if (d->chip->chipset >= 0x10 && subchannel == nv4_graph_subchannel(graph))
        return graph->current;
    return graph->context[subchannel];
}

void
nv_pgraph_write_object(nv_t *d, unsigned subchannel, unsigned field)
{
    const uint32_t *context = nv_pgraph_object(d, subchannel);
    const uint32_t address = ((context[3] & 0xffff) << 4) + field * 4;
    d->graph.context[subchannel][field] = context[field];
    nv_pfb_vram_writel(d, nv_ramin_address(d, address), context[field]);
}

static void
nv4_graph_complete_notify(nv_t *d, const nv_notifier_t *notifier)
{
    nv_graph_t *graph = &d->graph;
    if (!notifier->target && d->raster_gpu_defer) {
        for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++)
            nv10_raster_gpu_synchronize(d->raster_gpu, notifier->address[i], 1);
    }
    nv_dma_store_notifier(d, notifier, 0);
    if (!notifier->target && d->raster_gpu_defer)
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
    if (graph->notify & NV4_NOTIFY_AWAKEN) {
        graph->source |= NV4_PGRAPH_NOTIFICATION;
        graph->intr |= NV4_PGRAPH_NOTIFY;
    }
    graph->notify &= ~NV4_NOTIFY_ARMED;
}

int
nv_pgraph_indexed_class(unsigned class_id)
{
    return class_id == 0x60 || class_id == 0x64;
}

static int
nv4_graph_is_blit(const nv_t *d, unsigned class_id)
{
    return class_id == 0x5f || (class_id == 0x9f && d->chip->chipset >= 0x15);
}

int
nv_pgraph_is_celsius(const nv_t *d, unsigned class_id)
{
    return (class_id == 0x56 && d->chip->chipset >= 0x10) ||
           (class_id == 0x96 && d->chip->chipset >= 0x15);
}

static void
nv15_graph_flip_bump(nv_graph_t *graph, unsigned base, unsigned shift)
{
    const unsigned modulo = (graph->surface_type >> (base + 8)) & 7;
    const unsigned next = ((graph->surface_type >> shift) & 7) + 1;
    const unsigned index = next == modulo ? 0 : (next & 7);
    graph->surface_type = (graph->surface_type & ~(7u << shift)) | (index << shift);
}

static int
nv15_graph_flip_method(nv_graph_t *graph, unsigned class_id, unsigned method, uint32_t data)
{
    const unsigned base = class_id == 0x96 ? 20 : 8;
    unsigned shift;
    switch (method) {
        case 0x120: shift = base + 4; break;
        case 0x124: shift = base; break;
        case 0x128: shift = base + 8; break;
        case 0x12c:
            nv15_graph_flip_bump(graph, base, base);
            return 1;
        case 0x130:
            // PFIFO retries the method after the driver advances the display index.
            return !data && ((graph->surface_type >> base) & 7) != ((graph->surface_type >> (base + 4)) & 7);
        case 0x134:
            // FLIP_HEAD_INCR_READ selects the NV15's single display head.
            if (data)
                return 0;
            nv15_graph_flip_bump(graph, base, base + 4);
            return 1;
        default: return 0;
    }
    if (data > 7)
        return 0;
    graph->surface_type = (graph->surface_type & ~(7u << shift)) | (data << shift);
    return 1;
}

static int
nv4_graph_is_software_method(const nv_t *d, unsigned class_id, unsigned method)
{
    // PGRAPH forwards these methods to the driver's interrupt handler.
    switch (class_id) {
        case 0x53:
            return method == 0x2f8 || method == 0x2fc;
        case 0x93:
            return d->chip->chipset >= 0x10 && (method == 0x2f8 || method == 0x2fc);
        case 0x56:
        case 0x96:
            return nv_pgraph_is_celsius(d, class_id) &&
                   ((method >= 0x72c && method <= 0x734) ||
                    (method >= 0x1638 && method <= 0x1644));
        case 0x4a:
            return (method >= 0x188 && method <= 0x198) || method == 0x2fc;
        case 0x5c:
        case 0x5d:
        case 0x5e:
            return (method >= 0x184 && method <= 0x198) || method == 0x2fc;
        case 0x5f:
        case 0x61:
            return (method >= 0x184 && method <= 0x19c) || method == 0x2fc;
        case 0x60:
        case 0x64:
            return (method >= 0x188 && method <= 0x1a0) || method == 0x3e0 || method == 0x3e4;
        case 0x76:
            return (method >= 0x184 && method <= 0x198) || method == 0x2f8 || method == 0x2fc;
        case 0x77:
            return (method >= 0x188 && method <= 0x198) || method == 0x2fc || method == 0x304;
        default:
            return 0;
    }
}

static int
nv4_graph_trap_address(const nv_t *d, unsigned channel, uint32_t entry)
{
    if (d->chip->chipset >= 0x10)
        return (channel << 20) | ((entry & 0xe000) << 3) | (entry & 0x1ffc);
    return (channel << 24) | (entry & 0xfffc);
}

int
nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (!(d->pmc_enable & NV4_PGRAPH_ENABLE) || !graph->access || graph->intr || graph->notify_deferred)
        return 0;

    graph->trap_addr = nv4_graph_trap_address(d, channel, entry);
    graph->trap_data = data;
    const unsigned subchannel = (entry >> 13) & 7;
    if (!(graph->ctx_control & 0x10000) || ((graph->ctx_user >> 24) & d->fifo.channel_mask) != channel) {
        graph->intr |= NV4_PGRAPH_CONTEXT_SWITCH;
        graph->access = 0;
        if (d->trace)
            pclog("NV4 PGRAPH CONTEXT SWITCH addr=%08x data=%08x\n", graph->trap_addr, data);
        return 0;
    }

    const unsigned method = entry & 0x1ffc;
    const int complete_notify = (graph->notify & NV4_NOTIFY_ARMED) && method && method != 0x104 && method != 0x180;
    nv_notifier_t notifier;
    if (complete_notify) {
        nv10_pgraph_flush_raster(d);
        if (timer_is_enabled(&d->graph_event) ||
            !nv_dma_notifier_address(d, nv_pgraph_object(d, subchannel)[1] >> 16, 0, &notifier))
            return 0;
    }
    const int notify_method = method == 0x104 || method == 0x100;
    const unsigned bound_class = nv_pgraph_object(d, subchannel)[0] & 0xff;
    const int celsius = nv_pgraph_is_celsius(d, bound_class);
    const int blit = nv4_graph_is_blit(d, bound_class);
    const int array_read = celsius && ((method >= 0xe00 && method < 0x1000) ||
                         (method >= 0x1100 && method < 0x1200) || (method >= 0x1400 && method < 0x1600));
    if ((d->raster_batch || d->raster_gpu) && (method < 0x200 || !celsius || array_read)) {
        if (!complete_notify && !notify_method)
            nv10_pgraph_flush_raster(d);
        const int gpu_fill = bound_class == 0x5e || (bound_class == 0x4a && method < 0x7ec);
        const int bind = method == 0;
        // Completion synchronizes the notifier's own bytes; CPU and scanout reads synchronize their ranges.
        const int clip_state = bound_class == 0x19 && (method == 0x300 || method == 0x304);
        // Vertex and state DMA binds only read a descriptor through the RAMIN barrier.
        const int celsius_dma_bind = celsius && (method == 0x18c || method == 0x190);
        const int gpu_safe = bind || notify_method || clip_state || gpu_fill || array_read || celsius_dma_bind ||
                             bound_class == 0x42 || bound_class == 0x62 || blit;
        if (!d->raster_gpu_defer || !gpu_safe) {
            nv10_raster_gpu_flush(d->raster_gpu);
            nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
        }
    }
    if (method == 0) {
        const uint32_t instance = (data & 0xffff) << 4;
        uint32_t *context = graph->context[subchannel];
        const int nv10 = d->chip->chipset >= 0x10;
        context[0] = nv_ramin_readl(d, instance) & (nv10 ? 0x7f33f0ff : 0x0303f0ff);
        context[1] = nv_ramin_readl(d, instance + 4) & 0xffff3f03;
        context[2] = nv_ramin_readl(d, instance + 8);
        context[3] = data & 0xffff;
        if (nv10)
            context[4] = nv_ramin_readl(d, instance + 12);
    } else {
        const unsigned class_id = nv_pgraph_object(d, subchannel)[0] & 0xff;
        const int nv10 = d->chip->chipset >= 0x10;
        const int native_surface3d = nv10 && class_id == 0x93;
        const int surface3d = class_id == 0x53 || native_surface3d;
        const int dvd = class_id == 0x38 || (nv10 && class_id == 0x88);
        const int scaled = class_id == 0x77 || (nv10 && class_id == 0x89);
        const int solid_shape = class_id >= 0x5c && class_id <= 0x5e;
        const int native_ifc = nv10 && (class_id == 0x65 || class_id == 0x8a);
        const int ifc = class_id == 0x61 || native_ifc;
        const int nv15_blit = blit && class_id == 0x9f;
        if (method == 0x104 && class_id) {
            if (data > 1 || (graph->notify & NV4_NOTIFY_ARMED) || !(nv_pgraph_object(d, subchannel)[1] >> 16))
                return 0;
            graph->notify = (graph->notify & ~NV4_NOTIFY_AWAKEN) |
                            NV4_NOTIFY_ARMED | (data ? NV4_NOTIFY_AWAKEN : 0);
        } else if (method == 0x100 && class_id) {
            // Nop has no work. It still completes an armed notifier.
        } else if (((nv15_blit || (celsius && class_id == 0x96)) && method >= 0x120 && method <= 0x130) ||
                   (nv15_blit && method == 0x134)) {
            if (!nv15_graph_flip_method(graph, class_id, method, data))
                return 0;
        } else if (method == 0x180 &&
                   (class_id == 0x19 || dvd || class_id == 0x39 ||
                    class_id == 0x42 || class_id == 0x62 || class_id == 0x4a || class_id == 0x52 || surface3d ||
                    class_id == 0x54 || class_id == 0x55 || class_id == 0x57 || class_id == 0x72 || solid_shape ||
                    blit || nv_pgraph_indexed_class(class_id) || class_id == 0x66 ||
                    class_id == 0x76 || class_id == 0x7b || scaled || celsius || ifc)) {
            if (!nv_dma_bind(d, subchannel, 0, 3, data))
                return 0;
        } else if (method == 0x184 &&
                   (class_id == 0x39 || class_id == 0x4a || nv_pgraph_indexed_class(class_id) || scaled)) {
            if (!nv_dma_bind(d, subchannel, 1, 2, data))
                return 0;
        } else if (class_id == 0x39 && method == 0x188) {
            if (!nv_dma_bind(d, subchannel, 2, 3, data))
                return 0;
        } else if (dvd && (method == 0x184 || method == 0x188)) {
            if (!nv_dma_bind(d, subchannel, method == 0x184 ? 2 : 1, 2, data))
                return 0;
        } else if (dvd && method == 0x18c) {
            if (!nv_surface_bind(d, 4, 3, class_id == 0x88 ? 63 : 31, data))
                return 0;
        } else if (class_id == 0x52 && method == 0x184) {
            if (!nv_surface_bind(d, 5, 0, 31, data))
                return 0;
        } else if (surface3d && (method == 0x184 || method == 0x188)) {
            const unsigned surface = method == 0x184 ? 2 : 3;
            if (!nv_surface_bind(d, surface, 0, native_surface3d ? 63 : 31, data))
                return 0;
        } else if ((class_id == 0x54 || class_id == 0x55) &&
                   (method == 0x184 || method == 0x188 || method == 0x18c)) {
            if (!nv_d3d_texture_context(d, subchannel, method, data))
                return 0;
        } else if (class_id == 0x19 && (method == 0x300 || method == 0x304)) {
            nv_ctx_set_clip(graph, method, data);
        } else if (class_id == 0x43 && method == 0x300) {
            graph->rop = data;
        } else if (class_id == 0x72 && method == 0x300) {
            graph->beta4 = data;
        } else if (nv10 && ((class_id == 0x7b || class_id == 0x89 || class_id == 0x8a || nv15_blit) &&
                           method == 0x108 && !data)) {
            if (timer_is_enabled(&d->graph_event))
                return 0;
        } else if (nv10 &&
                   (((class_id == 0x4a || class_id == 0x66 || class_id == 0x89) && method == 0x198) ||
                    ((blit || ifc) && method == 0x19c) ||
                    (class_id == 0x64 && method == 0x1a0) ||
                    (class_id == 0x7b && method == 0x184))) {
            if (!nv10_surface_bind_2d(d, subchannel, class_id, data))
                return 0;
        } else if (nv10 && method >= 0x184 &&
                   (((native_ifc || nv15_blit) && method <= 0x198) ||
                    (class_id == 0x64 && method >= 0x188 && method <= 0x19c) ||
                    ((class_id == 0x66 || class_id == 0x89 || solid_shape) && method <= 0x194))) {
            static const uint8_t ifc_slots[] = {
                NV10_2D_CHROMA, NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
            };
            unsigned slot = (method - 0x184) >> 2;
            if (class_id == 0x64)
                slot--;
            if (native_ifc || nv15_blit || class_id == 0x64)
                slot = ifc_slots[slot];
            else if (solid_shape && !slot)
                slot = NV10_2D_CLIP;
            if (!nv10_ctx_bind(d, subchannel, slot, data))
                return 0;
        } else if (nv10 && (((native_ifc || class_id == 0x66) && (method == 0x2f8 || method == 0x2fc)) ||
                            (class_id == 0x64 && (method == 0x3e0 || method == 0x3e4)) ||
                            (class_id == 0x89 && (method == 0x2fc || method == 0x304)) ||
                            ((class_id == 0x7b || solid_shape || nv15_blit) && method == 0x2fc))) {
            if (!nv10_ctx_image_operation(d, subchannel, class_id, method, data))
                return 0;
        } else if (nv10 && solid_shape && method == 0x198 &&
                   nv10_surface_bind_2d(d, subchannel, class_id, data)) {
            // NV10 patches the linear target for these solid shapes.
        } else if (nv4_graph_is_software_method(d, class_id, method)) {
            graph->status = NV4_PGRAPH_PROTECTION_FAULT;
            graph->source = NV4_PGRAPH_ILLEGAL_METHOD;
            graph->intr |= NV4_PGRAPH_NOTIFY;
            graph->access = 0;
            if (d->trace)
                pclog("NV4 PGRAPH SOFTWARE addr=%08x data=%08x\n", graph->trap_addr, data);
        } else if (!(class_id == 0x44 && nv_ctx_pattern_method(d, subchannel, method, data)) &&
                   !((class_id == 0x42 || class_id == 0x62) && nv_surface_method(d, class_id, method, data)) &&
                   !(class_id == 0x52 && nv_surface_swizzled_method(d, method, data)) &&
                   !(surface3d && nv_surface_3d_method(d, method, data, native_surface3d)) &&
                   !((class_id == 0x54 || class_id == 0x55) &&
                     nv_d3d_method(d, channel, subchannel, class_id, method, data)) &&
                   !(class_id == 0x4a && nv_gdi_method(d, subchannel, method, data)) &&
                   !(nv10 && class_id == 0x5c && nv10_shape_line_method(d, subchannel, method, data)) &&
                   !(class_id == 0x5d && nv_shape_triangle_method(d, subchannel, method, data)) &&
                   !(class_id == 0x5e && nv_shape_rectangle_method(d, subchannel, method, data)) &&
                   !(celsius && nv10_celsius_method(d, channel, subchannel, method, data)) &&
                   !(class_id == 0x39 && nv_m2mf_method(d, subchannel, method, data)) &&
                   !(blit && nv_blit_method(d, subchannel, method, data)) &&
                   !(nv10 && class_id == 0x7b && nv10_tfc_method(d, subchannel, method, data)) &&
                   !(scaled && nv_scaled_method(d, subchannel, method, data)) &&
                   !(nv10 && class_id == 0x66 && nv10_image_stretched_method(d, subchannel, method, data)) &&
                   !((nv_pgraph_indexed_class(class_id) || ifc) &&
                     nv_image_method(d, subchannel, class_id, method, data)) &&
                   !nv_ctx_2d_format(d, subchannel, class_id, method, data)) {
            if (d->trace_errors && !d->trace_method_blocked) {
                pclog("NV4 PGRAPH BLOCKED class=%02x channel=%u subchannel=%u method=%04x data=%08x "
                      "context=%08x/%08x/%08x surface=%08x valid=%08x type=%08x\n",
                      class_id, channel, subchannel, method, data, nv_pgraph_object(d, subchannel)[0],
                      nv_pgraph_object(d, subchannel)[1], nv_pgraph_object(d, subchannel)[2], graph->surface_format,
                      graph->context_valid, graph->surface_type);
                if (scaled && method == 0x40c) {
                    const nv_scaled_image_t *image = &graph->scaled_image;
                    pclog("NV4 scaled image clip=%08x/%08x output=%08x/%08x step=%08x/%08x input=%08x/%08x/%08x\n",
                          image->clip_point, image->clip_size, image->output_point, image->output_size,
                          image->du_dx, image->dv_dy, image->input_size, image->input_format, image->input_offset);
                }
                if (celsius && method >= 0x1800) {
                    const nv10_celsius_t *state = &graph->celsius[channel];
                    const uint32_t *fmt = state->vertex_format;
                    pclog("NV10 CELSIUS INLINE primitive=%u word=%u/%u format=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
                          state->primitive, state->inline_words, state->inline_vertex_words,
                          fmt[0], fmt[1], fmt[2], fmt[3], fmt[4], fmt[5], fmt[6], fmt[7]);
                }
                d->trace_method_blocked = 1;
            }
            return 0;
        }
    }
    d->trace_method_blocked = 0;
    if (d->chip->chipset < 0x10 || !method || subchannel != nv4_graph_subchannel(graph))
        memcpy(graph->current, graph->context[subchannel], sizeof(graph->current));
    graph->ctx_user = (graph->ctx_user & ~0xe000u) | (subchannel << 13);
    if (complete_notify && !graph->intr) {
        nv10_pgraph_flush_raster(d);
        if (timer_is_enabled(&d->graph_event)) {
            graph->deferred_notifier = notifier;
            graph->notify_deferred = 1;
        } else
            nv4_graph_complete_notify(d, &notifier);
    }
    return 1;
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
    const int nv10 = d->chip->chipset >= 0x10;
    const unsigned current = nv10 ? 0x14c : 0x160;
    const unsigned cache = nv10 ? 0x160 : 0x180;
    *mask = UINT32_MAX;
    if (addr == (nv10 ? 0x144 : 0x170)) {
        *mask = 0x11010103;
        return &graph->ctx_control;
    }
    if (addr == (nv10 ? 0x148 : 0x174)) {
        *mask = (d->fifo.channel_mask << 24) | 0xe000;
        return &graph->ctx_user;
    }
    if (addr >= current && addr < current + (nv10 ? 20 : 16)) {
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
    if (!nv10)
        return NULL;
    if (addr >= 0x550 && addr < 0x560) {
        // Celsius 0200h/0204h keep the target clip here: X and Y minimum, then maximum.
        const unsigned field = (addr - 0x550) >> 2;
        *mask = field < 2 ? 0xffff : 0x3ffff;
        return (uint32_t *) &nv10_celsius_current(d)->target_clip[field];
    }
    return nv10_graph_saved_word(graph, addr, mask);
}

/* A read that `completes` the register advances PIPE_ADDRESS past PIPE_DATA. */
uint32_t
nv_pgraph_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_graph_t *graph = &d->graph;
    const int nv10 = d->chip->chipset >= 0x10;
    const nv_m2mf_t *copy = &graph->m2mf;
    if (addr == (nv10 ? 0x770 : 0x760))
        return copy->pitch[0] | (copy->pitch[1] << 16);
    const unsigned tile_offset = addr - NV10_PGRAPH_TILE_BASE;
    if (nv10 && tile_offset < NV10_TILE_COUNT * 16)
        return nv10_pfb_tile_read(graph->tile, tile_offset);
    uint32_t mask;
    const uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context)
        return *context;
    if (nv10 && addr >= 0xe00 && addr < 0xe40)
        return *nv10_celsius_texture_register(d, addr, &mask);
    if (nv10 && addr >= 0xe40 && addr < 0xe70)
        return *nv10_celsius_combiner_word(&nv10_celsius_current(d)->raster.combiner,
                                         (addr - 0xe40) >> 2, &mask);
    if (addr >= 0x640 && addr < 0x658)
        return graph->surface_offset[(addr - 0x640) >> 2];
    if (addr >= 0x658 && addr < 0x670)
        return graph->surface_base[(addr - 0x658) >> 2];
    if (addr >= 0x670 && addr < 0x684)
        return graph->surface_pitch[(addr - 0x670) >> 2];
    if (addr >= 0x684 && addr < 0x69c)
        return graph->surface_limit[(addr - 0x684) >> 2];
    if (addr >= 0x900 && addr < 0xa00)
        return graph->color_pattern[(addr - 0x900) >> 2];
    switch (addr) {
        case 0x100: return graph->intr;
        case 0x104: return graph->status;
        case 0x108: return graph->source;
        case 0x140: return graph->intr_enable;
        case 0x434: return graph->clip_vertex[0];
        case 0x4b4: return graph->clip_vertex[1];
        case 0x508: return graph->vertex_valid;
        case 0x50c: return nv10 ? graph->solid_color : 0;
        case 0x53c: return graph->clip_min[0];
        case 0x540: return graph->clip_min[1];
        case 0x544: return graph->clip_max[0];
        case 0x548: return graph->clip_max[1];
        case 0x560: return graph->object_clip_min[0];
        case 0x564: return graph->object_clip_min[1];
        case 0x568: return graph->object_clip_max[0];
        case 0x56c: return graph->object_clip_max[1];
        case 0x600: return nv10 ? graph->mono_color0 : 0;
        case 0x604: return graph->rop;
        case 0x608: return nv10 ? graph->beta : 0;
        case 0x60c: return graph->beta4;
        case 0x69c: return graph->surface_swizzle[0];
        case 0x6a0: return graph->surface_swizzle[1];
        case 0x700: return nv10 && timer_is_enabled(&d->graph_event) ? NV10_PGRAPH_BUSY : 0;
        case 0x704: return graph->trap_addr;
        case 0x708: return graph->trap_data;
        case 0x70c: return nv10 ? 0 : graph->surface_type;
        case 0x710: return nv10 ? graph->surface_type : graph->context_valid;
        case 0x714: return nv10 ? graph->context_valid : graph->notify;
        case 0x718: return nv10 ? graph->notify : 0;
        case 0x720: return graph->access;
        case 0x724: return graph->surface_format;
        case 0x764: return nv10 ? graph->fifo_stage_method : 0;
        case 0x768: return nv10 ? graph->fifo_stage_data : 0;
        case 0x800: return graph->pattern_color[0];
        case 0x804: return graph->pattern_color[1];
        case 0x808: return graph->pattern_bitmap[0];
        case 0x80c: return graph->pattern_bitmap[1];
        case 0x810: return graph->pattern_config;
        case 0x814: return graph->chroma;
        case 0x830: return graph->context_format;
        case 0xe80: return nv10 ? nv10_celsius_current(d)->raster.blend : 0;
        case 0xe84: return nv10 ? nv10_celsius_current(d)->raster.blend_color : 0;
        case 0x1000: return copy->offset[0];
        case 0x1004: return copy->offset[1];
        case 0x1008: return copy->width;
        case 0x100c: return copy->rows | ((copy->format & 7) << 16) | ((copy->format & 0x700) << 12);
        case NV10_PGRAPH_CELSIUS_DMA: {
            if (!nv10)
                return 0;
            const nv10_celsius_t *state = nv10_celsius_current(d);
            return state->vertex_dma | ((uint32_t) state->state_dma << 16);
        }
        case NV10_PGRAPH_PIPE_ADDRESS: return nv10 ? graph->pipe_address : 0;
        case NV10_PGRAPH_PIPE_DATA: {
            if (!nv10)
                return 0;
            const uint32_t *word = nv10_celsius_pipe_word(d);
            const uint32_t value = word ? *word : 0;
            if (completes)
                d->graph.pipe_address += 4;
            return value;
        }
        default: return 0;
    }
}

void
nv_pgraph_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_graph_t *graph = &d->graph;
    const int nv10 = d->chip->chipset >= 0x10;
    nv_m2mf_t *copy = &graph->m2mf;
    if (addr == (nv10 ? 0x770 : 0x760)) {
        copy->pitch[0] = value & 0xffff;
        copy->pitch[1] = value >> 16;
        return;
    }
    const unsigned tile_offset = addr - NV10_PGRAPH_TILE_BASE;
    if (nv10 && tile_offset < NV10_TILE_COUNT * 16) {
        if (nv10_pfb_tile_write(graph->tile, tile_offset, value))
            nv10_pfb_update_graph_map(d);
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
    if (nv10 && addr >= 0xe00 && addr < 0xe40) {
        uint32_t *reg = nv10_celsius_texture_register(d, addr, &mask);
        *reg = value & mask;
        return;
    }
    if (nv10 && addr >= 0xe40 && addr < 0xe70) {
        gfx3d_register_combiner_t *combiner = &nv10_celsius_current(d)->raster.combiner;
        uint32_t *reg = nv10_celsius_combiner_word(combiner, (addr - 0xe40) >> 2, &mask);
        *reg = value & mask;
        if (*reg)
            combiner->enabled = 1;
        return;
    }
    if (addr >= 0x640 && addr < 0x658) {
        graph->surface_offset[(addr - 0x640) >> 2] = value & d->chip->surface_offset_mask;
        graph->vertex_valid |= 8;
        return;
    }
    if (addr >= 0x658 && addr < 0x670) {
        graph->surface_base[(addr - 0x658) >> 2] = value & d->chip->surface_offset_mask;
        return;
    }
    if (addr >= 0x670 && addr < 0x684) {
        graph->surface_pitch[(addr - 0x670) >> 2] = value & (nv10 ? 0xfff0 : 0x1ff0);
        graph->vertex_valid |= 4;
        return;
    }
    if (addr >= 0x684 && addr < 0x69c) {
        graph->surface_limit[(addr - 0x684) >> 2] = (value & (d->chip->surface_offset_mask | 0x80000000u)) | 0xf;
        return;
    }
    if (addr >= 0x900 && addr < 0xa00) {
        graph->color_pattern[(addr - 0x900) >> 2] = value & 0xffffff;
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
        case 0x140: graph->intr_enable = value & (nv10 ? 0x01113711 : 0x00011311); break;
        case 0x434: graph->clip_vertex[0] = value; return;
        case 0x4b4: graph->clip_vertex[1] = value; return;
        case 0x508: graph->vertex_valid = value & 0xf07fffff; return;
        case 0x50c:
            if (nv10) {
                graph->solid_color = value;
                graph->vertex_valid |= 1u << 16;
            }
            return;
        case 0x53c: graph->clip_min[0] = value & 0xffff; return;
        case 0x540: graph->clip_min[1] = value & 0xffff; return;
        case 0x544: graph->clip_max[0] = value & 0x3ffff; return;
        case 0x548: graph->clip_max[1] = value & 0x3ffff; return;
        case 0x560: graph->object_clip_min[0] = value & 0xffff; return;
        case 0x564: graph->object_clip_min[1] = value & 0xffff; return;
        case 0x568: graph->object_clip_max[0] = value & 0x3ffff; return;
        case 0x56c: graph->object_clip_max[1] = value & 0x3ffff; return;
        case 0x600:
            if (nv10) {
                graph->mono_color0 = value;
                graph->vertex_valid |= 1u << 17;
            }
            return;
        case 0x604: graph->rop = value; return;
        case 0x608:
            // BETA_AND keeps the beta factor in bits 30:23; a negative factor stores 0.
            if (nv10)
                graph->beta = (value & 0x80000000u) ? 0 : value & 0x7f800000u;
            return;
        case 0x60c: graph->beta4 = value; return;
        case 0x69c: graph->surface_swizzle[0] = value & 0x0f0f0000; return;
        case 0x6a0: graph->surface_swizzle[1] = value & 0x0f0f0000; return;
        case 0x70c:
            if (!nv10)
                graph->surface_type = value & 3;
            return;
        case 0x710:
            if (nv10)
                graph->surface_type = value & (d->chip->chipset >= 0x15 ? NV15_SURFACE_FLIP_MASK | 3 : 3);
            else
                graph->context_valid = value & 0x0f731f3f;
            return;
        case 0x714:
            if (nv10) {
                graph->context_valid = value & 0x0f731f3f;
                return;
            }
            graph->notify = value & 0x110101;
            break;
        case 0x718:
            if (!nv10)
                return;
            graph->notify = value & 0x73110101;
            break;
        case 0x71c:
            if (d->chip->chipset < 0x15 || !(value & 3))
                return;
            if (value & 1)
                nv15_graph_flip_bump(graph, 8, 12);
            if (value & 2)
                nv15_graph_flip_bump(graph, 20, 24);
            break;
        case 0x720: graph->access = value & 1; break;
        case 0x724: graph->surface_format = value & 0xffffff; return;
        case 0x764:
            if (nv10)
                graph->fifo_stage_method = value & 0x3ff71ffc;
            return;
        case 0x768:
            if (nv10)
                graph->fifo_stage_data = value;
            return;
        case 0x800: graph->pattern_color[0] = value; return;
        case 0x804: graph->pattern_color[1] = value; return;
        case 0x808: graph->pattern_bitmap[0] = value; return;
        case 0x80c: graph->pattern_bitmap[1] = value; return;
        case 0x810: graph->pattern_config = value & 0x13; return;
        case 0x814: graph->chroma = value; return;
        case 0x830: graph->context_format = value & 0x3f3f3f3f; return;
        case 0xe80:
            if (nv10)
                nv10_celsius_current(d)->raster.blend = value & (d->chip->chipset >= 0x15 ? 0x1ffff : 0xfff);
            return;
        case 0xe84:
            if (nv10)
                nv10_celsius_current(d)->raster.blend_color = value;
            return;
        case 0x1000: copy->offset[0] = value; return;
        case 0x1004: copy->offset[1] = value; return;
        case 0x1008: copy->width = value & 0x3fffff; return;
        case 0x100c:
            copy->rows = value & 0xffff;
            copy->format = ((value >> 16) & 7) | ((value >> 12) & 0x700);
            return;
        case NV10_PGRAPH_CELSIUS_DMA:
            if (nv10) {
                nv10_celsius_t *state = nv10_celsius_current(d);
                state->vertex_dma = value & 0xffff;
                state->state_dma = value >> 16;
            }
            return;
        case NV10_PGRAPH_PIPE_ADDRESS:
            if (nv10)
                graph->pipe_address = value & ~3u;
            return;
        case NV10_PGRAPH_PIPE_DATA:
            if (nv10) {
                uint32_t *word = nv10_celsius_pipe_word(d);
                if (word)
                    *word = value;
                if (graph->pipe_address < 0x40 && (graph->pipe_address & 4))
                    nv10_celsius_vertex_layout(nv10_celsius_current(d));
                graph->pipe_address += 4;
            }
            return;
        default: return;
    }
    nv_pfifo_service(d);
}

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    if (d->chip->chipset < 0x10 || !core_cycles)
        return;
    const double core = nv_pramdac_pll_frequency(d->pll[0]);
    const double memory = nv_pramdac_pll_frequency(d->pll[1]) * 16;
    if (!core || !memory)
        return;

    // The SDR profile transfers up to 16 bytes per memory clock.
    const double scanout = nv_pramdac_pll_frequency(d->pll[2]) * ((d->svga.bpp + 7) / 8);
    const double available = scanout < memory ? memory - scanout : memory;
    const double core_us = (double) core_cycles * 1000000.0 / core;
    const double memory_us = (double) bytes * 1000000.0 / available;
    // Each relative timer delay is a signed 32:32 count of guest CPU cycles.
    const uint64_t delay = (uint64_t) MIN(MAX(core_us, memory_us) * TIMER_USEC, (double) (1ull << 62)) + 1;
    if (timer_is_enabled(&d->graph_event))
        timer_advance_u64(&d->graph_event, delay);
    else
        timer_set_delay_u64(&d->graph_event, delay);
}

void
nv10_pgraph_charge_raster(nv_t *d, nv10_raster_work_t work)
{
    // NV10 has four pixel pipelines. Color, depth and texture traffic share SDRAM.
    nv10_pgraph_charge(d, (work.fragments + 3) / 4, work.bytes);
}
