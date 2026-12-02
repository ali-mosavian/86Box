/*
 * 86Box NVIDIA NV4 to NV15 surface objects.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

uint32_t
nv_surface_2d_bound_mask(const nv_t *d)
{
    return d->chip->graph_surface2d_bound;
}

/* SURFACE_FORMAT: the 2D destination format in bits 3:0, the 2D source's
   in 7:4, the 3D color format in 11:8 and the swizzled surface's in 23:20. */
uint32_t
nv_surface_formats(const nv_t *d)
{
    return d->graph.surface.format;
}

/* SURFACE_TYPE: the 3D surface type in bits 1:0, then the flip state. */
uint32_t
nv_surface_type(const nv_t *d)
{
    return d->graph.surface.type;
}

/* Linear surface `index` (0 to 4) at `bytes` per pixel. */
void
nv_surface_linear(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface)
{
    const nv_surface_state_t *state = &d->graph.surface;
    *surface = (nv_2d_surface_t) {
        .base   = state->base[index],
        .offset = state->offset[index],
        .pitch  = state->pitch[index],
        .limit  = state->limit[index],
        .bytes  = bytes
    };
}

/* The swizzled surface at `bytes` per pixel. */
void
nv_surface_swizzled(const nv_t *d, unsigned bytes, nv_2d_surface_t *surface)
{
    const nv_surface_state_t *state = &d->graph.surface;
    *surface = (nv_2d_surface_t) {
        .base       = state->base[5],
        .offset     = state->offset[5],
        .limit      = state->limit[5],
        .bytes      = bytes,
        .swizzled   = 1,
        .log_width  = (state->swizzle[1] >> 16) & 0xf,
        .log_height = (state->swizzle[1] >> 24) & 0xf
    };
}

void
nv_surface_set_pitch(nv_t *d, unsigned index, uint32_t pitch)
{
    d->graph.surface.pitch[index] = pitch;
}

void
nv_surface_set_offset(nv_t *d, unsigned index, uint32_t offset)
{
    d->graph.surface.offset[index] = offset & d->chip->surface_offset_mask;
}

int
nv_surface_bind(nv_t *d, unsigned surface, unsigned expected,
                unsigned alignment_mask, uint32_t instance)
{
    nv_surface_state_t *state = &d->graph.surface;
    const uint32_t offset_mask = d->chip->surface_offset_mask;
    const unsigned object = instance << 4;
    const uint32_t flags = nv_ramin_readl(d, object);
    const unsigned dma_class = flags & 0xfff;
    const uint32_t base = (nv_ramin_readl(d, object + 8) & ~0xfffu) | (flags >> 20);
    if (dma_class != 0x30 && dma_class != 0x3d && (!expected || dma_class != expected))
        return 0;
    if ((base & alignment_mask) || ((flags >> 16) & 3))
        return 0;

    const uint32_t limit = nv_ramin_readl(d, object + 4);
    state->base[surface] = base & offset_mask;
    state->limit[surface] = (limit & offset_mask) | 0xf;
    if (dma_class == 0x30)
        state->limit[surface] |= 0x80000000u;
    nv_pgraph_set_valid(d, 1u << surface, dma_class != 0x30 ? 1u << surface : 0);
    return 1;
}

static int
nv_surface_2d_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    const int align64 = cls->rules & NV_CLASS_ALIGN64;
    const unsigned alignment_mask = align64 ? 63 : 31;
    const uint32_t pitch_mask = d->chip->graph_surface_pitch_mask;
    switch (method) {
        case 0x184:
            return nv_surface_bind(d, 1, 2, alignment_mask, data);
        case 0x188:
            return nv_surface_bind(d, 0, 0, alignment_mask, data);
        case 0x300: {
            static const uint8_t formats[] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd };
            if (!data || data >= sizeof(formats))
                return 0;
            const uint32_t format = formats[data];
            state->format = (state->format & ~0xffu) | (format * 0x11);
            return 1;
        }
        case 0x304:
            if (!(data & 0xffff) || !(data >> 16) ||
                (data & (align64 ? 0x003f003f : 0xe01fe01f)))
                return 0;
            state->pitch[0] = (data >> 16) & pitch_mask;
            state->pitch[1] = data & pitch_mask;
            nv_pgraph_set_valid(d, 0, 0x300);
            return 1;
        case 0x308:
        case 0x30c:
            if (data & alignment_mask)
                return 0;
            nv_surface_set_offset(d, method == 0x308 ? 1 : 0, data);
            return 1;
        default:
            return 0;
    }
}

/* SURFACE_3D's FORMAT: color format, surface type and swizzle size, which Celsius sets too. */
int
nv_surface_3d_format(nv_t *d, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    static const uint8_t formats[] = { 0, 2, 3, 5, 7, 0xb, 9, 0xa, 0xc };
    const unsigned color = data & 0xff;
    const unsigned type = (data >> 8) & 0xff;
    const unsigned width_shift = (data >> 16) & 0xff;
    const unsigned height_shift = data >> 24;
    if (!color || color >= sizeof(formats) || (type != 1 && type != 2) ||
        width_shift > 11 || height_shift > 11)
        return 0;
    state->format = (state->format & ~0xf00u) | ((uint32_t) formats[color] << 8);
    state->type = (state->type & ~3u) | type;
    state->swizzle[0] = data & 0x0f0f0000;
    return 1;
}

static int
nv_surface_3d_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    const int native = cls->rules & NV_CLASS_ALIGN64;
    switch (method) {
        case 0x184:
        case 0x188:
            return nv_surface_bind(d, method == 0x184 ? 2 : 3, 0, native ? 63 : 31, data) ? 1 : -1;
        case 0x300:
            return nv_surface_3d_format(d, data);
        case 0x304:
            nv_ctx_set_clip_size(d, data);
            return 1;
        case 0x308:
            if (!(data & 0xffff) || !(data >> 16) || (data & (native ? 0x003f003f : 0xe01fe01f)))
                return 0;
            state->pitch[2] = data & 0xffff;
            state->pitch[3] = data >> 16;
            nv_pgraph_set_vertex_valid(d, 0, 4);
            nv_pgraph_set_valid(d, 0, 0xc00);
            return 1;
        case 0x30c:
        case 0x310:
            if (data & (native ? 63 : 31))
                return 0;
            nv_surface_set_offset(d, method == 0x30c ? 2 : 3, data);
            nv_pgraph_set_vertex_valid(d, 0, 8);
            return 1;
        default:
            return 0;
    }
}

static int
nv_surface_swizzled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    if (method == 0x184)
        return nv_surface_bind(d, 5, 0, 31, data) ? 1 : -1;
    if (method == 0x300) {
        static const uint8_t formats[] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd, 0, 0 };
        const unsigned color = data & 0xffff;
        const unsigned width_shift = (data >> 16) & 0xff;
        const unsigned height_shift = data >> 24;
        if (!color || color >= sizeof(formats) || !width_shift || width_shift > 11 ||
            !height_shift || height_shift > 11)
            return 0;
        state->format = (state->format & ~0xf00000u) | ((uint32_t) formats[color] << 20);
        state->swizzle[1] = data & 0x0f0f0000;
        return 1;
    }
    if (method == 0x304 && !(data & 31)) {
        nv_surface_set_offset(d, 5, data);
        nv_pgraph_set_vertex_valid(d, 0, 8);
        return 1;
    }
    return 0;
}

static void
nv15_surface_flip_bump(nv_surface_state_t *state, unsigned base, unsigned shift)
{
    const unsigned modulo = (state->type >> (base + 8)) & 7;
    const unsigned next = ((state->type >> shift) & 7) + 1;
    const unsigned index = next == modulo ? 0 : (next & 7);
    state->type = (state->type & ~(7u << shift)) | (index << shift);
}

/* The flip methods 120h-134h, on the flip state at SURFACE_TYPE bit `base`. */
int
nv_surface_flip_method(nv_t *d, unsigned base, unsigned method, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    unsigned shift;
    switch (method) {
        case 0x120: shift = base + 4; break;
        case 0x124: shift = base; break;
        case 0x128: shift = base + 8; break;
        case 0x12c:
            nv15_surface_flip_bump(state, base, base);
            return 1;
        case 0x130:
            // PFIFO retries the method after the driver advances the display index.
            return !data && ((state->type >> base) & 7) != ((state->type >> (base + 4)) & 7);
        case 0x134:
            // FLIP_HEAD_INCR_READ selects the NV15's single display head.
            if (data)
                return 0;
            nv15_surface_flip_bump(state, base, base + 4);
            return 1;
        default: return 0;
    }
    if (data > 7)
        return 0;
    state->type = (state->type & ~(7u << shift)) | (data << shift);
    return 1;
}

/* SURFACE_FLIP's increments: bit 0 the 2D and bit 1 the 3D write index. */
void
nv_surface_flip_increment(nv_t *d, uint32_t value)
{
    if (value & 1)
        nv15_surface_flip_bump(&d->graph.surface, 8, 12);
    if (value & 2)
        nv15_surface_flip_bump(&d->graph.surface, 20, 24);
}

/* Offsets, bases, pitches, limits and swizzle sizes at 640h-6A0h, SURFACE_FORMAT
   and SURFACE_TYPE. */
uint32_t
nv_surface_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_surface_state_t *state = &d->graph.surface;
    if (addr >= 0x640 && addr < 0x658)
        return state->offset[(addr - 0x640) >> 2];
    if (addr >= 0x658 && addr < 0x670)
        return state->base[(addr - 0x658) >> 2];
    if (addr >= 0x670 && addr < 0x684)
        return state->pitch[(addr - 0x670) >> 2];
    if (addr >= 0x684 && addr < 0x69c)
        return state->limit[(addr - 0x684) >> 2];
    if (addr == d->chip->graph_status)
        return state->type;
    switch (addr) {
        case 0x69c: return state->swizzle[0];
        case 0x6a0: return state->swizzle[1];
        case 0x724: return state->format;
        default: return 0;
    }
}

void
nv_surface_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_surface_state_t *state = &d->graph.surface;
    const uint32_t offset_mask = d->chip->surface_offset_mask;
    if (addr >= 0x640 && addr < 0x658) {
        nv_surface_set_offset(d, (addr - 0x640) >> 2, value);
        nv_pgraph_set_vertex_valid(d, 0, 8);
        return;
    }
    if (addr >= 0x658 && addr < 0x670) {
        state->base[(addr - 0x658) >> 2] = value & offset_mask;
        return;
    }
    if (addr >= 0x670 && addr < 0x684) {
        state->pitch[(addr - 0x670) >> 2] = value & d->chip->graph_surface_pitch_mask;
        nv_pgraph_set_vertex_valid(d, 0, 4);
        return;
    }
    if (addr >= 0x684 && addr < 0x69c) {
        state->limit[(addr - 0x684) >> 2] = (value & (offset_mask | 0x80000000u)) | 0xf;
        return;
    }
    if (addr == d->chip->graph_status) {
        state->type = value & d->chip->graph_surface_type_mask;
        return;
    }
    switch (addr) {
        case 0x69c: state->swizzle[0] = value & 0x0f0f0000; return;
        case 0x6a0: state->swizzle[1] = value & 0x0f0f0000; return;
        case 0x724: state->format = value & 0xffffff; return;
        default: return;
    }
}

const nv_class_t nv_surface_2d_class = {
    .id       = 0x42,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_2d_method
};

/* NV4 and NV5 take the NV10 class too (current behaviour). */
const nv_class_t nv10_surface_2d_class = {
    .id       = 0x62,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_2d_method
};

/* A surface method sets where later drawing goes; held drawing keeps its own surfaces, so on a host GPU none gives VRAM
   back. */
const nv_class_t nv_surface_swizzled_class = {
    .id       = 0x52,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_swizzled_method
};

const nv_class_t nv_surface_3d_class = {
    .id       = 0x53,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x2f8, 0x2fc } },
    .method   = nv_surface_3d_method
};

const nv_class_t nv10_surface_3d_class = {
    .id       = 0x93,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x2f8, 0x2fc } },
    .method   = nv_surface_3d_method
};
