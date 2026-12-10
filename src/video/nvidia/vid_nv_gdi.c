/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 GDI rectangle and text (class 4Ah), and
 *          NV3's (class 4Bh) on NV4 and NV5.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The bit of the held bitmap its next word starts drawing at: vertex 3 counts its progress (nv_xy_progress). */
static unsigned
nv_gdi_bit(const nv_t *d)
{
    const nv_2d_mono_t *mono = &d->graph.gdi.held;
    unsigned            column, row;
    nv_xy_progress(d, mono->width, mono->height, mono->stride, &column, &row);
    return row * mono->stride + column;
}

static void
nv_gdi_set_bit(nv_t *d, unsigned bit)
{
    const nv_2d_mono_t *mono = &d->graph.gdi.held;
    if (mono->stride)
        nv_xy_set_progress(d, mono->width, mono->height, bit % mono->stride, bit / mono->stride);
}

/* Draws the bits of the words held. */
static void
nv_gdi_settle(nv_t *d)
{
    nv_gdi_state_t     *gdi  = &d->graph.gdi;
    const nv_2d_mono_t *mono = &gdi->held;
    if (!gdi->held_words)
        return;
    const unsigned bit = nv_gdi_bit(d);
    const uint64_t end = MIN((uint64_t) (bit / 32 + gdi->held_words) * 32, (uint64_t) mono->stride * mono->height);
    gdi->held_words    = 0;
    if (end <= bit)
        return;
    nv_2d_mono(d, mono, gdi->words, bit, end);
    nv_gdi_set_bit(d, end);
}

/* Holds a word of the bitmap, and draws the rows the words held complete. */
static void
nv_gdi_hold(nv_t *d, uint32_t data)
{
    nv_gdi_state_t     *gdi        = &d->graph.gdi;
    const nv_2d_mono_t *mono       = &gdi->held;
    const uint64_t      bits       = (uint64_t) mono->stride * mono->height;
    unsigned            bit        = nv_gdi_bit(d);
    const unsigned      first_word = bit / 32;
    if (bit >= bits) {
        // Words past the bitmap draw nothing.
        gdi->held_words = 0;
        return;
    }
    gdi->words[gdi->held_words++] = data;
    const uint64_t received       = MIN((uint64_t) (first_word + gdi->held_words) * 32, bits);
    uint64_t       end            = received;
    if (received < bits && gdi->held_words < NV_GDI_HELD_WORDS)
        end = received / mono->stride * mono->stride;
    if (end > bit) {
        nv_2d_mono(d, mono, gdi->words, bit, end);
        bit = end;
        nv_gdi_set_bit(d, bit);
        const unsigned drawn = end >= bits ? gdi->held_words : end / 32 - first_word;
        gdi->held_words -= drawn;
        memmove(gdi->words, gdi->words + drawn, gdi->held_words * sizeof(gdi->words[0]));
    }
    uint32_t begin, last;
    nv_2d_mono_bytes(mono, bit, gdi->held_words ? received : bit, &begin, &last);
    nv_pgraph_hold_bytes(d, begin, last);
}

/* A word of a bitmap's bits, that methods `first` to `last` take: clear bits draw too when `opaque`, and a `sized`
   bitmap has rows of whole bytes and a size drawn of its own. The bitmap is the registers' (envytools'
   pgraph_class_gdi.cc): the colours BITMAP_COLOR_0 and MISC32_1, the point vertex 4, the sizes as nv_xy_cursor gives
   them, whichever group's size methods sent them, the clip the object clip. */
static int
nv4_graph_gdi_mono(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t data, int opaque, int sized,
                   unsigned first, unsigned last)
{
    nv_gdi_state_t *gdi = &d->graph.gdi;
    nv_xy_set_data(d, cls, 0, nv_ctx_mono_word(d, subchannel, data), NV_XY_DATA_DRAWS | NV_XY_DATA_BITMAP);
    // The class's state cannot change while it holds words: anything else settles them first.
    if (gdi->held_words) {
        nv_gdi_hold(d, data);
        return 1;
    }
    const uint32_t  context_a = nv_pgraph_object(d, subchannel)[0];
    const uint32_t  context_b = nv_pgraph_object(d, subchannel)[1];
    const unsigned  bit_order = context_b & 3;
    const unsigned  format    = (context_b >> 8) & 0x3f;
    nv_2d_surface_t surface;
    const uint32_t  valid = nv_surface_2d_target(d, context_a, &surface);
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, format) || !surface.bytes || (bit_order != 1 && bit_order != 2))
        return 1;

    const nv_2d_cursor_t cursor = nv_xy_cursor(d, 0);
    const uint32_t       color0 = nv_ctx_bitmap_color0(d);
    // an NV1-style class's COLOR0 was widened (nv_ctx_bitmap_color0_method)
    const unsigned format0 = cls->rules & NV_CLASS_NV1_STYLE ? nv_ctx_nv1_format(format) : format;
    const uint32_t color1  = nv_xy_misc32(d, 1);
    const unsigned width   = cursor.in_size & 0xffff;
    nv_2d_mono_t  *mono    = &gdi->held;
    *mono                  = (nv_2d_mono_t) {
                         .colors     = { nv_2d_solid_color(format0, &surface, color0), nv_2d_solid_color(format, &surface, color1) },
                         .argb       = { nv_2d_solid_argb(format0, color0), nv_2d_solid_argb(format, color1) },
                         .opaque     = opaque,
                         .msb_first  = bit_order == 1,
                         .width      = width,
                         .height     = cursor.in_size >> 16,
                         .stride     = sized ? (width + 7) & ~7u : width,
                         .out_width  = cursor.out_size & 0xffff,
                         .out_height = cursor.out_size >> 16,
                         .x          = (int16_t) cursor.point,
                         .y          = (int16_t) (cursor.point >> 16),
    };
    nv_ctx_object_clip(d, &mono->clip);
    nv_ctx_combine(d, context_a, &mono->combine);
    mono->surface = surface;
    nv_pgraph_hold(d, subchannel, first, last, nv_gdi_settle);
    nv_gdi_hold(d, data);
    return 1;
}

/* FONT of groups F and G (envytools' MthdFont): the font's offset in the DMA object at 184h, bits 31:28 a glyph's
   size, 2^n bytes for n 3-9, or else a data error. It loads the DMA registers M2MF uses (DMA_OFFSET_0; DMA_LENGTH,
   other values of n giving the lengths envytools found) and sets VALID bit 22. */
static void
nv_gdi_font(nv_t *d, uint32_t data)
{
    static const uint16_t lengths[16] = { 0x18, 0x28, 0x48, 0x8, 0x10, 0x20, 0x40, 0x80,
                                          0x100, 0x200, 0x140, 0x200, 0x100, 0x200, 0x140, 0x280 };
    const unsigned        size        = data >> 28;
    if (size < 3 || size > 9)
        nv_pgraph_data_error(d);
    nv_m2mf_set_dma(d, NV_M2MF_OFFSET_0, data);
    nv_m2mf_set_dma(d, NV_M2MF_LENGTH, lengths[size]);
    nv_pgraph_set_vertex_valid(d, 0, 1u << 22);
}

/* A character of groups F (1000h + 4i: code bits 7:0, X bits 19:8, Y bits 31:20) and G (1804h + 8i: code bits 15:0,
   after its point at 1800h + 8i), at (x, y). The code goes into DMA_MISC bits 15:0 (envytools' MthdCharXyc and
   MthdCharCode). The glyph is at FONT's offset + (code << n) in the DMA object at 184h, n FONT bits 31:28: a word of
   its width | its height << 16, then its rows of width bits end to end, which draw as group C's bits do, set bits in
   COLOR1 through the object's clip. envytools leaves the draw untested; the layout is the one the NT4 driver's
   _NV4_DrawFastGlyphs writes and NV4DmaPushTextOut draws from (the width a multiple of 8, the slots 128 bytes).
   Without the state a draw needs, the font's VALID bit 22 among it, it draws nothing; a font the DMA object cannot
   read waits. */
static int
nv_gdi_character(nv_t *d, unsigned subchannel, uint32_t code, int x, int y)
{
    const uint32_t *object    = nv_pgraph_object(d, subchannel);
    const unsigned  bit_order = object[1] & 3;
    const unsigned  format    = (object[1] >> 8) & 0x3f;
    const uint32_t  font      = nv_m2mf_dma(d, NV_M2MF_OFFSET_0);
    const uint64_t  at        = (uint64_t) (font & 0x0fffffff) + ((uint64_t) (code & 0xffff) << (font >> 28));
    nv_2d_surface_t surface;
    const uint32_t  valid = nv_surface_2d_target(d, object[0], &surface);
    nv_m2mf_set_dma(d, NV_M2MF_MISC, (nv_m2mf_dma(d, NV_M2MF_MISC) & 0xffff0000u) | (code & 0xffff));
    if (!nv_ctx_can_draw(d, object[0], nv_surface_2d_bound_mask(d), valid, format) || !(nv_pgraph_vertex_valid(d) & (1u << 22)) || !surface.bytes || (bit_order != 1 && bit_order != 2))
        return 1;

    nv_dma_t dma;
    uint8_t  header[4];
    if (!nv_dma_load(d, object[2] & 0xffff, &dma) || !nv_dma_read(d, &dma, at, header, sizeof(header)))
        return 0;
    const unsigned width  = header[0] | header[1] << 8;
    const unsigned height = header[2] | header[3] << 8;
    const uint32_t bits   = width * height;
    uint32_t      *words  = calloc((bits + 31) / 32 + 1, 4);
    if (!words || !nv_dma_read(d, &dma, at + 4, (uint8_t *) words, (bits + 7) / 8)) {
        free(words);
        return 0;
    }
    const uint32_t color1 = nv_xy_misc32(d, 1);
    nv_2d_mono_t   mono   = {
            .colors     = { 0, nv_2d_solid_color(format, &surface, color1) },
            .argb       = { 0, nv_2d_solid_argb(format, color1) },
            .msb_first  = bit_order == 1,
            .width      = width,
            .height     = height,
            .stride     = width,
            .out_width  = width,
            .out_height = height,
            .x          = x,
            .y          = y,
            .surface    = surface,
    };
    nv_ctx_object_clip(d, &mono.clip);
    nv_ctx_combine(d, object[0], &mono.combine);
    nv_2d_mono(d, &mono, words, 0, bits);
    free(words);
    return 1;
}

/* The set bits' colour of groups C to G: MISC32_1, which sets VALID bit 18 (envytools' MthdBitmapColor1). */
static void
nv_gdi_set_color1(nv_t *d, uint32_t color)
{
    nv_xy_set_misc32(d, 1, color);
    nv_pgraph_set_vertex_valid(d, 0, 1u << 18);
}

/* Groups A and B share the solid colour (MISC32_0) with the solid shapes. A's point is vertex 0 with X and Y
   swapped, and its size too, unclipped; B's corners are vertices 0 and 1, clipped by the object clip (envytools'
   MthdVtxXy with VTX_NOCLIP, MthdRect). The clips of groups B to G are the object clip, their second point its far
   corner; C's size is joint and E's SIZE_IN and SIZE_OUT its own (MthdIfcSize), and either group's data draws through
   the last of them, as XP's drivers send E's sizes and point before C's data; the points of C, E and G are vertex
   4. */
static int
nv_gdi_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method == NV4_GDI_COLOR1_A || method == NV4_GDI_COLOR1_B) {
        nv_shape_set_color(d, data);
        return 1;
    }
    switch (method) {
        case NV4_GDI_CLIP_B_POINT0:
        case NV4_GDI_CLIP_C_POINT0:
        case NV4_GDI_CLIP_E_POINT0:
        case NV4_GDI_CLIP_F_POINT0:
        case NV4_GDI_CLIP_G_POINT0:
            nv_ctx_set_clip(d, cls, 1, 0, data);
            return 1;
        case NV4_GDI_CLIP_B_POINT1:
        case NV4_GDI_CLIP_C_POINT1:
        case NV4_GDI_CLIP_E_POINT1:
        case NV4_GDI_CLIP_F_POINT1:
        case NV4_GDI_CLIP_G_POINT1:
            nv_ctx_set_clip(d, cls, 1, 1, data);
            return 1;
        case NV4_GDI_FONT_F:
        case NV4_GDI_FONT_G:
            nv_gdi_font(d, data);
            return 1;
        case NV4_GDI_COLOR0_E:
            nv_ctx_bitmap_color0_method(d, cls, subchannel, data);
            return 1;
        case NV4_GDI_COLOR1_C:
        case NV4_GDI_COLOR1_E:
        case NV4_GDI_COLOR1_F:
        case NV4_GDI_COLOR1_G:
            nv_gdi_set_color1(d, data);
            return 1;
        case NV4_GDI_SIZE_C:
            nv_xy_set_size(d, cls, NV_XY_SIZE_IN | NV_XY_SIZE_OUT | NV_XY_SIZE_BITMAP, data);
            return 1;
        case NV4_GDI_SIZE_IN_E:
            nv_xy_set_size(d, cls, NV_XY_SIZE_IN | NV_XY_SIZE_BITMAP, data);
            return 1;
        case NV4_GDI_SIZE_OUT_E:
            nv_xy_set_size(d, cls, NV_XY_SIZE_OUT | NV_XY_SIZE_BITMAP, data);
            return 1;
        case NV4_GDI_POINT_C:
        case NV4_GDI_POINT_E:
            nv_xy_take_point(d, cls, NV_VTX_FIRST | NV_VTX_IMAGE, data);
            return 1;
        default:
            break;
    }
    if (method >= NV4_GDI_CHARACTER_COLOR1_F && method < NV4_GDI_CHARACTER_COLOR1_F_END)
        return nv_gdi_character(d, subchannel, data & 0xff, (int32_t) (data << 12) >> 20, (int32_t) data >> 20);
    if (method >= NV4_GDI_CHARACTER_COLOR1_G_POINT && method < NV4_GDI_CHARACTER_COLOR1_G_END) {
        if (method & 4)
            return nv_gdi_character(d, subchannel, data, nv_xy_vertex(d, 4)[0], nv_xy_vertex(d, 4)[1]);
        nv_xy_take_point(d, cls, NV_VTX_FIRST | NV_VTX_IMAGE, data);
        return 1;
    }
    if (method >= NV4_GDI_MONOCHROME_COLOR1_C && method < NV4_GDI_MONOCHROME_COLOR1_C_END)
        return nv4_graph_gdi_mono(d, cls, subchannel, data, 0, 0, 0x800, 0x9fc);
    if (method >= NV4_GDI_MONOCHROME_COLOR01_E && method < NV4_GDI_MONOCHROME_COLOR01_E_END)
        return nv4_graph_gdi_mono(d, cls, subchannel, data, 1, 1, 0xc00, 0xdfc);
    if (method >= NV4_GDI_UNCLIPPED_RECTANGLE_POINT && method < NV4_GDI_UNCLIPPED_RECTANGLE_END) {
        if (method & 4) {
            nv_xy_take_size(d, cls, NV_VTX_NOCLIP, data);
            const int32_t *from = nv_xy_vertex(d, 0);
            const int32_t *to   = nv_xy_vertex(d, 1);
            nv_2d_fill_t   fill;
            nv_shape_fill(d, cls, subchannel, &fill);
            return nv_2d_fill(d, &fill, (nv_2d_rect_t) { from[0], from[1], to[0], to[1] });
        }
        nv_xy_take_point(d, cls, NV_VTX_FIRST | NV_VTX_NOCLIP, data);
        return 1;
    }
    if (method >= NV4_GDI_CLIPPED_RECTANGLE_POINT_0 && method < NV4_GDI_CLIPPED_RECTANGLE_END) {
        nv_xy_take_point(d, cls, method & 4 ? 0 : NV_VTX_FIRST, data);
        if (!(method & 4))
            return 1;
        const int32_t *from = nv_xy_vertex(d, 0);
        const int32_t *to   = nv_xy_vertex(d, 1);
        nv_2d_rect_t   clip;
        nv_ctx_object_clip(d, &clip);
        const nv_2d_rect_t rect = {
            MAX(from[0], clip.left),
            MAX(from[1], clip.top),
            MIN(to[0], clip.right),
            MIN(to[1], clip.bottom),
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
        return nv4_graph_gdi_mono(d, cls, subchannel, data, 0, 0, 0xc00, 0xdfc);
    else if (method == NV3_GDI_CLIP_D_POINT0 || method == NV3_GDI_CLIP_D_POINT1)
        as = method - 0x7fc;
    else if (method == NV3_GDI_COLOR1_D)
        as = NV4_GDI_COLOR1_C;
    else if (method >= NV3_GDI_SIZE_IN_D && method <= NV3_GDI_POINT_D)
        as = method - 0x400;
    else if (method >= NV3_GDI_MONOCHROME_COLOR1_D && method < NV3_GDI_MONOCHROME_COLOR1_D_END)
        return nv4_graph_gdi_mono(d, cls, subchannel, data, 0, 1, 0x1000, 0x11fc);
    else if (method >= NV3_GDI_CLIP_E_POINT0 && method <= NV3_GDI_POINT_E)
        as = method - 0x800;
    else if (method >= NV3_GDI_MONOCHROME_COLOR01_E && method < NV3_GDI_MONOCHROME_COLOR01_E_END)
        return nv4_graph_gdi_mono(d, cls, subchannel, data, 1, 1, 0x1400, 0x15fc);
    return as ? nv_gdi_method(d, cls, channel, subchannel, as, data) : 0;
}

const nv_class_t nv_gdi_class = {
    .id               = NV4_GDI_CLASS,
    .format           = NV_FORMAT_GDI,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_FORMATS_2D,
    .gpu_safe         = { 0,     0x7e8 },
    .surface2d_method = 0x198,
    .context          = { 0x188, 0x194 },
    .context_slots    = nv4_context_slots_gdi,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_OCLIP,
    .method           = nv_gdi_method
};

/* From NV5 on it binds its context objects at 184h-190h and takes OPERATION; on the TNT those methods are illegal. */
const nv_class_t nv3_gdi_4b_class = {
    .id               = NV3_GDI_CLASS,
    .format           = NV_FORMAT_GDI,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0,     0xbe8 },
    .context          = { 0x184, 0x190 },
    .context_slots    = nv3_context_slots_gdi,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_OCLIP,
    .method           = nv3_gdi_4b_method
};
