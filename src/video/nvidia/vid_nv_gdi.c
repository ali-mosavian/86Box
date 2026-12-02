/*
 * 86Box NVIDIA NV4 to NV15 GDI rectangle and text (class 4Ah).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

static void
nv4_graph_object_clip(nv_gdi_state_t *gdi, uint32_t data)
{
    for (unsigned axis = 0; axis < 2; axis++) {
        const int16_t point = data >> (axis * 16);
        gdi->clip_min[axis] = gdi->clip_max[axis] & 0xffff;
        gdi->clip_max[axis] = (uint32_t) point & 0x3ffff;
    }
}

/* The clip rectangle the GDI object sets itself. */
static nv_2d_rect_t
nv4_graph_object_clip_rect(const nv_gdi_state_t *gdi)
{
    return (nv_2d_rect_t) {
        .left   = (int16_t) gdi->clip_min[0],
        .top    = (int16_t) gdi->clip_min[1],
        .right  = (int32_t) (gdi->clip_max[0] << 14) >> 14,
        .bottom = (int32_t) (gdi->clip_max[1] << 14) >> 14,
    };
}

/* Draws the bits of the words held. */
static void
nv_gdi_settle(nv_t *d)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    const nv_2d_mono_t *mono = &gdi->held;
    if (!gdi->held_words)
        return;
    const uint64_t end = MIN((uint64_t) (gdi->bit / 32 + gdi->held_words) * 32, (uint64_t) mono->stride * mono->height);
    nv_2d_mono(d, mono, gdi->words, gdi->bit, end);
    gdi->bit = MAX(gdi->bit, end);
    gdi->held_words = 0;
}

/* Holds a word of the bitmap, and draws the rows the words held complete. */
static void
nv_gdi_hold(nv_t *d, uint32_t data)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    const nv_2d_mono_t *mono = &gdi->held;
    const uint64_t bits = (uint64_t) mono->stride * mono->height;
    const unsigned first_word = gdi->bit / 32;
    if (gdi->bit >= bits) {
        // Words past the bitmap draw nothing.
        gdi->held_words = 0;
        return;
    }
    gdi->words[gdi->held_words++] = data;
    const uint64_t received = MIN((uint64_t) (first_word + gdi->held_words) * 32, bits);
    uint64_t end = received;
    if (received < bits && gdi->held_words < NV_GDI_HELD_WORDS)
        end = received / mono->stride * mono->stride;
    if (end > gdi->bit) {
        nv_2d_mono(d, mono, gdi->words, gdi->bit, end);
        gdi->bit = end;
        const unsigned drawn = end >= bits ? gdi->held_words : end / 32 - first_word;
        gdi->held_words -= drawn;
        memmove(gdi->words, gdi->words + drawn, gdi->held_words * sizeof(gdi->words[0]));
    }
    uint32_t begin, last;
    nv_2d_mono_bytes(mono, gdi->bit, gdi->held_words ? received : gdi->bit, &begin, &last);
    nv_pgraph_hold_bytes(d, begin, last);
}

static int
nv4_graph_gdi_mono(nv_t *d, unsigned subchannel, uint32_t data, int opaque)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    // The class's state cannot change while it holds words: anything else settles them first.
    if (gdi->held_words) {
        nv_gdi_hold(d, data);
        return 1;
    }
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const uint32_t context_b = nv_pgraph_object(d, subchannel)[1];
    const unsigned bit_order = context_b & 3;
    const unsigned format = (context_b >> 8) & 0x3f;
    const unsigned surface_format = nv_surface_formats(d) & 0xf;
    const unsigned operation = (context_a >> 15) & 7;
    const int formats = d->chip->graph_2d_formats;
    const int rgb32 = formats && format == 0xe && (surface_format == 7 || surface_format == 0xc);
    const int y8 = formats && format == 0xe && surface_format == 1;
    const int convert = formats && format == 0xe && surface_format == 5;
    if (!(context_a & nv_surface_2d_bound_mask(d)) ||
        (!y8 && !rgb32 && !convert && !(format == 0xc && surface_format == 5)) ||
        (bit_order != 1 && bit_order != 2) ||
        (nv_pgraph_valid(d) & 0x101) != 0x101 ||
        (operation != 0 && operation != 1 && operation != 3))
        return 0;

    const unsigned width = gdi->size & 0xffff;
    const unsigned height = gdi->size >> 16;
    nv_2d_combine_t combine;
    nv_2d_mono_t *mono = &gdi->held;
    *mono = (nv_2d_mono_t) {
        .colors     = { gdi->background, gdi->color },
        .opaque     = opaque,
        .msb_first  = bit_order == 1,
        .width      = width,
        .height     = height,
        .stride     = opaque ? (width + 7) & ~7u : width,
        .out_width  = opaque ? gdi->out_size & 0xffff : width,
        .out_height = opaque ? gdi->out_size >> 16 : height,
        .x          = (int16_t) gdi->position,
        .y          = (int16_t) (gdi->position >> 16),
        .clip       = nv4_graph_object_clip_rect(gdi),
    };
    nv_ctx_combine(d, context_a, &combine);
    nv_surface_linear(d, 0, y8 ? 1 : rgb32 ? 4 : 2, &mono->surface);
    mono->rop = combine.rop;
    mono->pattern = combine.pattern;
    for (unsigned i = 0; i < 2 && convert; i++)
        mono->colors[i] = nv_2d_rgb888_to_rgb565(mono->colors[i]);
    nv_pgraph_hold(d, subchannel, opaque ? 0xc00 : 0x800, opaque ? 0xdfc : 0x9fc, nv_gdi_settle);
    nv_gdi_hold(d, data);
    return 1;
}

static int
nv_gdi_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    if (method == 0x3fc || method == 0x5fc) {
        nv_shape_set_color(d, data);
        return 1;
    }
    switch (method) {
        case 0x5f4:
        case 0x5f8:
        case 0x7ec:
        case 0x7f0:
        case 0xbe4:
        case 0xbe8:
        case 0xff4:
        case 0xff8:
            nv4_graph_object_clip(gdi, data);
            return 1;
        case 0xbec:
            gdi->background = data;
            return 1;
        case 0x7f4:
        case 0xbf0:
        case 0xffc:
            gdi->color = data;
            return 1;
        case 0x7f8:
        case 0xbf4:
            gdi->size = data;
            gdi->bit = 0;
            return 1;
        case 0xbf8:
            gdi->out_size = data;
            return 1;
        case 0x7fc:
        case 0xbfc:
            gdi->position = data;
            return 1;
        default:
            break;
    }
    if (method >= 0x800 && method < 0xa00)
        return nv4_graph_gdi_mono(d, subchannel, data, 0);
    if (method >= 0xc00 && method < 0xe00)
        return nv4_graph_gdi_mono(d, subchannel, data, 1);
    if (method >= 0x400 && method < 0x500) {
        if (method & 4) {
            const int x = (int16_t) (nv_shape_point(d) >> 16);
            const int y = (int16_t) nv_shape_point(d);
            nv_2d_fill_t fill;
            nv_shape_fill(d, cls, subchannel, &fill);
            return nv_2d_fill(d, &fill, (nv_2d_rect_t) { x, y, x + (int) (data >> 16), y + (int) (data & 0xffff) });
        }
        nv_shape_set_point(d, data);
        return 1;
    }
    if (method >= 0x600 && method < 0x700) {
        if (!(method & 4)) {
            nv_shape_set_point(d, data);
            return 1;
        }
        const uint32_t point = nv_shape_point(d);
        const nv_2d_rect_t clip = nv4_graph_object_clip_rect(gdi);
        const nv_2d_rect_t rect = {
            MAX((int16_t) point, clip.left),
            MAX((int16_t) (point >> 16), clip.top),
            MIN((int16_t) data, clip.right),
            MIN((int16_t) (data >> 16), clip.bottom),
        };
        nv_2d_fill_t fill;
        nv_shape_fill(d, cls, subchannel, &fill);
        return nv_2d_fill(d, &fill, rect);
    }
    return 0;
}

/* The clip the GDI object sets, at 560h-56Ch. */
uint32_t
nv_gdi_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_gdi_state_t *gdi = &d->graph.gdi;
    switch (addr) {
        case 0x560: return gdi->clip_min[0];
        case 0x564: return gdi->clip_min[1];
        case 0x568: return gdi->clip_max[0];
        case 0x56c: return gdi->clip_max[1];
        default: return 0;
    }
}

void
nv_gdi_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    switch (addr) {
        case 0x560: gdi->clip_min[0] = value & 0xffff; return;
        case 0x564: gdi->clip_min[1] = value & 0xffff; return;
        case 0x568: gdi->clip_max[0] = value & 0x3ffff; return;
        case 0x56c: gdi->clip_max[1] = value & 0x3ffff; return;
        default: return;
    }
}

const nv_class_t nv4_gdi_class = {
    .id       = 0x4a,
    .format   = NV_FORMAT_GDI,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_FORMATS_2D,
    .solid    = NV_SOLID_RGB565,
    .gpu_safe = { 0, 0x7e8 },
    .software = { { 0x188, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_gdi_method
};

const nv_class_t nv10_gdi_class = {
    .id               = 0x4a,
    .format           = NV_FORMAT_GDI,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A,
    .solid            = NV_SOLID_Y8 | NV_SOLID_Y16 | NV_SOLID_Y32 | NV_SOLID_RGB565,
    .gpu_safe         = { 0, 0x7e8 },
    .surface2d_method = 0x198,
    .software         = { { 0x188, 0x198 }, { 0x2fc, 0x2fc } },
    .method           = nv_gdi_method
};
