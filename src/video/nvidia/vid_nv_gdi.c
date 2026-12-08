/*
 * 86Box NVIDIA NV4 to NV15 GDI rectangle and text (class 4Ah), and NV3's (class 4Bh) on NV4 and NV5.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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

/* A word of a bitmap's bits, that methods `first` to `last` take: clear bits draw too when `opaque`, and a `sized`
   bitmap has rows of whole bytes and a size drawn of its own. */
static int
nv4_graph_gdi_mono(nv_t *d, unsigned subchannel, uint32_t data, int opaque, int sized, unsigned first, unsigned last)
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
    nv_2d_surface_t surface;
    const uint32_t valid = nv_surface_2d_target(d, context_a, &surface);
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, format) || !surface.bytes ||
        (bit_order != 1 && bit_order != 2))
        return 1;

    const unsigned width = gdi->size & 0xffff;
    const unsigned height = gdi->size >> 16;
    nv_2d_mono_t *mono = &gdi->held;
    *mono = (nv_2d_mono_t) {
        .colors     = { nv_2d_solid_color(format, &surface, gdi->background), nv_2d_solid_color(format, &surface, gdi->color) },
        .argb       = { nv_2d_solid_argb(format, gdi->background), nv_2d_solid_argb(format, gdi->color) },
        .opaque     = opaque,
        .msb_first  = bit_order == 1,
        .width      = width,
        .height     = height,
        .stride     = sized ? (width + 7) & ~7u : width,
        .out_width  = sized ? gdi->out_size & 0xffff : width,
        .out_height = sized ? gdi->out_size >> 16 : height,
        .x          = (int16_t) gdi->position,
        .y          = (int16_t) (gdi->position >> 16),
        .clip       = nv4_graph_object_clip_rect(gdi),
    };
    nv_ctx_combine(d, context_a, &mono->combine);
    mono->surface = surface;
    nv_pgraph_hold(d, subchannel, first, last, nv_gdi_settle);
    nv_gdi_hold(d, data);
    return 1;
}

/* FONT of groups F and G (envytools' MthdFont): the font's offset in the DMA object at 184h, bits 31:28 a glyph's
   size, 2^n bytes for n 3-9, or else a data error. It loads the DMA registers M2MF uses (offset 401000h; length
   401008h, other values of n giving the lengths envytools found) and sets valid bit 22. */
static void
nv_gdi_font(nv_t *d, uint32_t data)
{
    static const uint16_t lengths[16] = { 0x18, 0x28, 0x48, 0x8, 0x10, 0x20, 0x40, 0x80,
                                          0x100, 0x200, 0x140, 0x200, 0x100, 0x200, 0x140, 0x280 };
    const unsigned size = data >> 28;
    if (size < 3 || size > 9)
        nv_pgraph_data_error(d);
    d->graph.m2mf.offset[0] = data;
    d->graph.m2mf.width = lengths[size];
    nv_pgraph_set_valid(d, 1u << 22, 1u << 22);
}

/* A character of groups F (1000h + 4i: code bits 7:0, X bits 19:8, Y bits 31:20) and G (1804h + 8i: code bits 15:0,
   after its point at 1800h + 8i), at (x, y). The code goes into DMA_MISC bits 15:0 (envytools' MthdCharXyc and
   MthdCharCode). The glyph is at FONT's offset + (code << n) in the DMA object at 184h, n FONT bits 31:28: a word of
   its width | its height << 16, then its rows of width bits end to end, which draw as group C's bits do, set bits in
   COLOR1 through the object's clip. envytools leaves the draw untested; the layout is the one the NT4 driver's
   _NV4_DrawFastGlyphs writes and NV4DmaPushTextOut draws from (the width a multiple of 8, the slots 128 bytes).
   Without the state a draw needs it draws nothing; a font the DMA object cannot read waits. */
static int
nv_gdi_character(nv_t *d, unsigned subchannel, uint32_t code, int x, int y)
{
    const nv_gdi_state_t *gdi = &d->graph.gdi;
    const uint32_t *object = nv_pgraph_object(d, subchannel);
    const unsigned bit_order = object[1] & 3;
    const unsigned format = (object[1] >> 8) & 0x3f;
    const uint32_t font = d->graph.m2mf.offset[0];
    const uint64_t at = (uint64_t) (font & 0x0fffffff) + ((uint64_t) (code & 0xffff) << (font >> 28));
    nv_2d_surface_t surface;
    const uint32_t valid = nv_surface_2d_target(d, object[0], &surface);
    d->graph.m2mf.rows = code & 0xffff;
    if (!nv_ctx_can_draw(d, object[0], nv_surface_2d_bound_mask(d), valid | 0x400000, format) || !surface.bytes ||
        (bit_order != 1 && bit_order != 2))
        return 1;

    nv_dma_t dma;
    uint8_t  header[4];
    if (!nv_dma_load(d, object[2] & 0xffff, &dma) || !nv_dma_read(d, &dma, at, header, sizeof(header)))
        return 0;
    const unsigned width = header[0] | header[1] << 8;
    const unsigned height = header[2] | header[3] << 8;
    const uint32_t bits = width * height;
    uint32_t *words = calloc((bits + 31) / 32 + 1, 4);
    if (!words || !nv_dma_read(d, &dma, at + 4, (uint8_t *) words, (bits + 7) / 8)) {
        free(words);
        return 0;
    }
    nv_2d_mono_t mono = {
        .colors     = { 0, nv_2d_solid_color(format, &surface, gdi->color) },
        .argb       = { 0, nv_2d_solid_argb(format, gdi->color) },
        .msb_first  = bit_order == 1,
        .width      = width,
        .height     = height,
        .stride     = width,
        .out_width  = width,
        .out_height = height,
        .x          = x,
        .y          = y,
        .clip       = nv4_graph_object_clip_rect(gdi),
        .surface    = surface,
    };
    nv_ctx_combine(d, object[0], &mono.combine);
    nv_2d_mono(d, &mono, words, 0, bits);
    free(words);
    return 1;
}

static int
nv_gdi_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    if (method == NV4_GDI_COLOR1_A || method == NV4_GDI_COLOR1_B) {
        nv_shape_set_color(d, data);
        return 1;
    }
    switch (method) {
        case NV4_GDI_CLIP_B_POINT0:
        case NV4_GDI_CLIP_B_POINT1:
        case NV4_GDI_CLIP_C_POINT0:
        case NV4_GDI_CLIP_C_POINT1:
        case NV4_GDI_CLIP_E_POINT0:
        case NV4_GDI_CLIP_E_POINT1:
        case NV4_GDI_CLIP_F_POINT0:
        case NV4_GDI_CLIP_F_POINT1:
        case NV4_GDI_CLIP_G_POINT0:
        case NV4_GDI_CLIP_G_POINT1:
            nv4_graph_object_clip(gdi, data);
            return 1;
        case NV4_GDI_FONT_F:
        case NV4_GDI_FONT_G:
            nv_gdi_font(d, data);
            return 1;
        case NV4_GDI_COLOR0_E:
            gdi->background = data;
            return 1;
        case NV4_GDI_COLOR1_C:
        case NV4_GDI_COLOR1_E:
        case NV4_GDI_COLOR1_F:
        case NV4_GDI_COLOR1_G:
            gdi->color = data;
            return 1;
        case NV4_GDI_SIZE_C:
        case NV4_GDI_SIZE_IN_E:
            gdi->size = data;
            gdi->bit = 0;
            return 1;
        case NV4_GDI_SIZE_OUT_E:
            gdi->out_size = data;
            return 1;
        case NV4_GDI_POINT_C:
        case NV4_GDI_POINT_E:
            gdi->position = data;
            return 1;
        default:
            break;
    }
    if (method >= NV4_GDI_CHARACTER_COLOR1_F && method < NV4_GDI_CHARACTER_COLOR1_F_END)
        return nv_gdi_character(d, subchannel, data & 0xff, (int32_t) (data << 12) >> 20, (int32_t) data >> 20);
    if (method >= NV4_GDI_CHARACTER_COLOR1_G_POINT && method < NV4_GDI_CHARACTER_COLOR1_G_END) {
        if (method & 4)
            return nv_gdi_character(d, subchannel, data, (int16_t) gdi->position, (int16_t) (gdi->position >> 16));
        gdi->position = data;
        return 1;
    }
    if (method >= NV4_GDI_MONOCHROME_COLOR1_C && method < NV4_GDI_MONOCHROME_COLOR1_C_END)
        return nv4_graph_gdi_mono(d, subchannel, data, 0, 0, 0x800, 0x9fc);
    if (method >= NV4_GDI_MONOCHROME_COLOR01_E && method < NV4_GDI_MONOCHROME_COLOR01_E_END)
        return nv4_graph_gdi_mono(d, subchannel, data, 1, 1, 0xc00, 0xdfc);
    if (method >= NV4_GDI_UNCLIPPED_RECTANGLE_POINT && method < NV4_GDI_UNCLIPPED_RECTANGLE_END) {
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
    if (method >= NV4_GDI_CLIPPED_RECTANGLE_POINT_0 && method < NV4_GDI_CLIPPED_RECTANGLE_END) {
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

/* NV3's GDI class: 4Ah's groups A, B, C and E at its own offsets, and group D, a transparent bitmap with a size drawn. */
static int
nv3_gdi_4b_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    unsigned as = 0;

    if (method == NV3_GDI_COLOR1_A)
        as = method;
    else if (method >= NV3_GDI_UNCLIPPED_RECTANGLE_POINT && method < NV3_GDI_UNCLIPPED_RECTANGLE_END)
        as = NV4_GDI_UNCLIPPED_RECTANGLE_POINT | (method & 4);
    else if (method >= NV3_GDI_CLIP_POINT0_B && method <= NV3_GDI_COLOR1_B)
        as = method - 0x200;
    else if (method >= NV3_GDI_CLIPPED_RECTANGLE_POINT_0 && method < NV3_GDI_CLIPPED_RECTANGLE_END)
        as = NV4_GDI_CLIPPED_RECTANGLE_POINT_0 | (method & 4);
    else if (method >= NV3_GDI_CLIP_C_POINT0 && method <= NV3_GDI_POINT_C)
        as = method - 0x400;
    else if (method >= NV3_GDI_MONOCHROME_COLOR1_C && method < NV3_GDI_MONOCHROME_COLOR1_C_END)
        return nv4_graph_gdi_mono(d, subchannel, data, 0, 0, 0xc00, 0xdfc);
    else if (method == NV3_GDI_CLIP_D_POINT0 || method == NV3_GDI_CLIP_D_POINT1)
        as = method - 0x7fc;
    else if (method == NV3_GDI_COLOR1_D)
        as = NV4_GDI_COLOR1_C;
    else if (method >= NV3_GDI_SIZE_IN_D && method <= NV3_GDI_POINT_D)
        as = method - 0x400;
    else if (method >= NV3_GDI_MONOCHROME_COLOR1_D && method < NV3_GDI_MONOCHROME_COLOR1_D_END)
        return nv4_graph_gdi_mono(d, subchannel, data, 0, 1, 0x1000, 0x11fc);
    else if (method >= NV3_GDI_CLIP_E_POINT0 && method <= NV3_GDI_POINT_E)
        as = method - 0x800;
    else if (method >= NV3_GDI_MONOCHROME_COLOR01_E && method < NV3_GDI_MONOCHROME_COLOR01_E_END)
        return nv4_graph_gdi_mono(d, subchannel, data, 1, 1, 0x1400, 0x15fc);
    return as ? nv_gdi_method(d, cls, channel, subchannel, as, data) : 0;
}

/* The clip the GDI object sets, at 560h-56Ch. */
uint32_t
nv_gdi_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_gdi_state_t *gdi = &d->graph.gdi;
    switch (addr) {
        case NV3_OCLIP_XMIN: return gdi->clip_min[0];
        case NV3_OCLIP_YMIN: return gdi->clip_min[1];
        case NV3_OCLIP_XMAX: return gdi->clip_max[0];
        case NV3_OCLIP_YMAX: return gdi->clip_max[1];
        default: return 0;
    }
}

void
nv_gdi_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    switch (addr) {
        case NV3_OCLIP_XMIN: gdi->clip_min[0] = value & 0xffff; return;
        case NV3_OCLIP_YMIN: gdi->clip_min[1] = value & 0xffff; return;
        case NV3_OCLIP_XMAX: gdi->clip_max[0] = value & 0x3ffff; return;
        case NV3_OCLIP_YMAX: gdi->clip_max[1] = value & 0x3ffff; return;
        default: return;
    }
}

const nv_class_t nv_gdi_class = {
    .id               = NV4_GDI_CLASS,
    .format           = NV_FORMAT_GDI,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_FORMATS_2D,
    .gpu_safe         = { 0, 0x7e8 },
    .surface2d_method = 0x198,
    .context          = { 0x188, 0x194 },
    .context_slots    = nv4_context_slots_gdi,
    .operation_method = 0x2fc,
    .method           = nv_gdi_method
};

/* From NV5 on it binds its context objects at 184h-190h and takes OPERATION; on the TNT those methods are illegal. */
const nv_class_t nv3_gdi_4b_class = {
    .id               = NV3_GDI_CLASS,
    .format           = NV_FORMAT_GDI,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0, 0xbe8 },
    .context          = { 0x184, 0x190 },
    .context_slots    = nv3_context_slots_gdi,
    .operation_method = 0x2fc,
    .method           = nv3_gdi_4b_method
};
