/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 2D context objects and formats.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/video.h>
#include <86box/plat_fallthrough.h>
#include "vid_nv.h"

const uint8_t nv10_context_slots_ifc[6] = {
    NV10_2D_CHROMA, NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv10_context_slots_image[5] = {
    NV10_2D_CHROMA, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv4_context_slots_gdi[4] = {
    NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv3_context_slots_gdi[4] = {
    NV1_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV3_2D_DST
};
const uint8_t nv1_context_slots_solid[5] = {
    NV10_2D_CLIP, NV1_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV3_2D_DST
};
const uint8_t nv1_context_slots_blit[7] = {
    NV1_2D_CHROMA, NV10_2D_CLIP, NV1_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV3_2D_SRC, NV3_2D_DST
};
const uint8_t nv1_context_slots_ifc[6] = {
    NV1_2D_CHROMA, NV10_2D_CLIP, NV1_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV3_2D_DST
};
const uint8_t nv1_context_slots_sifc[5] = {
    NV1_2D_CHROMA, NV1_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV3_2D_DST
};
const uint8_t nv10_context_slots_solid[5] = {
    NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv3_context_slots_d3d0[3] = {
    NV10_2D_CLIP, NV3_3D_COLOR, NV3_3D_ZETA
};

/* A corner of clip `which`, 0 the user clip and 1 the object clip (envytools' nv04_pgraph_set_clip): `corner` 0 its
   point, 1 its far point (the GDI's second clip point) and 2 its size, which adds to the clip vertex both clips share,
   held at INT32_MAX past an overflow. On each axis the maximum becomes the minimum, and the coordinate, kept in the
   clip vertex, the maximum. The point sets VALID bit 28 + which and clears 30 + which and 19; the others set
   30 + which when 28 + which was clear, and clear 28 + which. The object clip also sets bit 20, on NV5 only while bit
   29 is set. Each coordinate's status against the clip as it was is kept under vertex 1 for a far corner, else 0,
   out of range beyond 16 bits signed, with the size's carry and overflow. XY_B[`which`] loses bits 20, 16 and 12, and
   4, 5, 8 and 9 for a far corner; XY_B[0] bit 0 clears but for a size; a point sets XY_B[1] bit 0 but for the
   stretched image, and clears XY_C bit 8. */
void
nv_ctx_set_clip(nv_t *d, const nv_class_t *cls, unsigned which, unsigned corner, uint32_t data)
{
    nv_ctx_state_t *ctx    = &d->graph.ctx;
    int32_t        *vertex = nv_xy_vertex(d, d->chip->graph_clip_vertex);
    const uint32_t  origin = 0x10000000u << which;
    const uint32_t  extent = 0x40000000u << which;
    if (corner) {
        nv_pgraph_set_vertex_valid(d, origin | extent, (nv_pgraph_vertex_valid(d) & origin) ? 0 : extent);
        nv_xy_change_b(d, which, 0x330, 0);
    } else {
        nv_pgraph_set_vertex_valid(d, extent | 0x80000u, origin);
        nv_xy_change_b(d, 1, 1, cls->xy & NV_XY_SIFC ? 0 : 1);
        nv_xy_change_c(d, 0x100, 0);
    }
    if (corner != 2)
        nv_xy_change_b(d, 0, 1, 0);
    nv_xy_change_b(d, which, 0x111000, 0);
    if (which && (!d->chip->graph_oclip_valid_29 || (nv_pgraph_vertex_valid(d) & 0x20000000u)))
        nv_pgraph_set_vertex_valid(d, 0, 0x100000u);
    for (unsigned axis = 0; axis < 2; axis++) {
        const uint32_t component  = (data >> (16 * axis)) & 0xffff;
        int32_t        coordinate = (int16_t) component;
        int            carry      = 0;
        int            overflow   = 0;
        if (corner == 2) {
            const uint32_t sum = (uint32_t) vertex[axis] + component;
            carry              = sum < component;
            overflow           = vertex[axis] >= 0 && (int32_t) sum < 0;
            coordinate         = overflow ? INT32_MAX : (int32_t) sum;
        }
        vertex[axis]               = coordinate;
        const unsigned status      = nv_xy_clip_status(d, cls, axis, coordinate);
        ctx->clip_min[which][axis] = ctx->clip_max[which][axis] & 0xffff;
        ctx->clip_max[which][axis] = coordinate & 0x3ffff;
        nv_xy_set_status(d, cls, axis, corner ? 1 : 0, carry, coordinate >= 0x8000 || coordinate < -0x8000, overflow,
                         status);
    }
}

/* SURFACE_3D's CLIP_SIZE (envytools' MthdClipSize): the user clip becomes 0 to `data`, without an origin, and the clip
   vertex `data`. Each coordinate's status against the clip as it was is kept under vertex 1; XY_B[0] loses bits 20,
   16, 12, 5 and 4. */
void
nv_ctx_set_clip_size(nv_t *d, const nv_class_t *cls, uint32_t data)
{
    nv_ctx_state_t *ctx    = &d->graph.ctx;
    int32_t        *vertex = nv_xy_vertex(d, d->chip->graph_clip_vertex);
    vertex[0]              = data & 0xffff;
    vertex[1]              = data >> 16;
    for (unsigned axis = 0; axis < 2; axis++)
        nv_xy_set_status(d, cls, axis, 1, 0, 0, 0, nv_xy_clip_status(d, cls, axis, vertex[axis]));
    ctx->clip_min[0][0] = ctx->clip_min[0][1] = 0;
    ctx->clip_max[0][0]                       = vertex[0];
    ctx->clip_max[0][1]                       = vertex[1];
    nv_pgraph_set_vertex_valid(d, 0x50000000u, 0);
    nv_xy_change_b(d, 0, 0x111030, 0);
}

/* CLIP_HORIZONTAL (`axis` 0) and CLIP_VERTICAL (1) of SURFACE_3D, on the user clip, and of the texture upload, on the
   object clip: that axis of clip `which` becomes data[15:0] to that plus data[31:16], an extent the TNT family takes
   as signed (envytools' MthdClipHv). The clip vertex then holds the right edge in both coordinates after the
   horizontal one, and the top as y after the vertical one. VALID loses bits 19, 28 + which and 30 + which, and the
   object clip sets bit 20. The minimum's status is kept under vertex 0, against the clip as it was; the TNT family
   keeps the right edge's under vertex 1 on both axes, against a horizontal span from the old maximum to the minimum.
   XY_B[`which`] loses bits 20, 16, 12 and 4 + axis, XY_B[0] bit 0 and XY_C bit 8 clear and XY_B[1] bit 0 sets. */
void
nv_ctx_set_clip_axis(nv_t *d, const nv_class_t *cls, unsigned which, unsigned axis, uint32_t data)
{
    nv_ctx_state_t *ctx     = &d->graph.ctx;
    int32_t        *vertex  = nv_xy_vertex(d, d->chip->graph_clip_vertex);
    const uint32_t  minimum = data & 0xffff;
    const uint32_t  extent  = d->chip->celsius ? data >> 16 : (uint32_t) (int32_t) (int16_t) (data >> 16);
    const uint32_t  maximum = minimum + extent;
    nv_xy_change_b(d, which, (0x10u << axis) | 0x111000, 0);
    nv_xy_change_b(d, 1, 0, 1);
    nv_xy_change_b(d, 0, 1, 0);
    nv_xy_change_c(d, 0x100, 0);
    vertex[axis] = (int32_t) minimum;
    nv_xy_set_status(d, cls, axis, 0, 0, minimum >= 0x8000, 0, nv_xy_clip_status(d, cls, axis, (int32_t) minimum));
    if (!axis) {
        ctx->clip_min[which][0] = ctx->clip_max[which][0] & 0xffff;
        ctx->clip_max[which][0] = minimum;
        vertex[0] = vertex[1] = (int32_t) maximum;
        for (unsigned edge = 0; !d->chip->celsius && edge < 2; edge++)
            nv_xy_set_status(d, cls, edge, 1, 0, 0, 0, nv_xy_clip_status(d, cls, edge, (int32_t) maximum));
    }
    ctx->clip_min[which][axis] = minimum;
    ctx->clip_max[which][axis] = maximum & 0x3ffff;
    nv_pgraph_set_vertex_valid(d, (0x50000000u << which) | 0x80000u, which ? 0x100000u : 0);
}

/* Clip `which`'s rectangle: the minimum as 16 bits, the maximum as 18, each signed. */
static void
nv_ctx_clip_rect(const nv_t *d, unsigned which, nv_2d_rect_t *clip)
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    clip->left                = (int16_t) ctx->clip_min[which][0];
    clip->top                 = (int16_t) ctx->clip_min[which][1];
    clip->right               = (int32_t) (ctx->clip_max[which][0] << 14) >> 14;
    clip->bottom              = (int32_t) (ctx->clip_max[which][1] << 14) >> 14;
}

/* The clip rectangle of the clip object. */
void
nv_ctx_clip(const nv_t *d, nv_2d_rect_t *clip)
{
    nv_ctx_clip_rect(d, 0, clip);
}

/* The object clip's rectangle, which a class sets with its own clip methods. */
void
nv_ctx_object_clip(const nv_t *d, nv_2d_rect_t *clip)
{
    nv_ctx_clip_rect(d, 1, clip);
}

/* A volatile reset's object clip on the NV10 family: 0 to FFFFh by axis (envytools' pgraph_volatile_reset). */
void
nv_ctx_open_object_clip(nv_t *d)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    for (unsigned axis = 0; axis < 2; axis++) {
        ctx->clip_min[1][axis] = 0;
        ctx->clip_max[1][axis] = 0xffff;
    }
}

/* The clip as NV4 triangles take it: left, top, and the maximum as it is. */
void
nv_ctx_clip_3d(const nv_t *d, int32_t clip[4])
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    clip[0]                   = (int16_t) ctx->clip_min[0][0];
    clip[1]                   = (int16_t) ctx->clip_min[0][1];
    clip[2]                   = ctx->clip_max[0][0];
    clip[3]                   = ctx->clip_max[0][1];
}

/* A bitmap word as PGRAPH takes it from an object of `subchannel` (envytools' pgraph_expand_mono): under the object's
   bitmap format 1 (CGA6, word 1 bits 1:0) each byte's bits reversed into the LE order, else as sent. */
uint32_t
nv_ctx_mono_word(nv_t *d, unsigned subchannel, uint32_t word)
{
    if ((nv_pgraph_object(d, subchannel)[1] & 3) != 1)
        return word;
    word = ((word & 0x55555555u) << 1) | ((word >> 1) & 0x55555555u);
    word = ((word & 0x33333333u) << 2) | ((word >> 2) & 0x33333333u);
    return ((word & 0x0f0f0f0fu) << 4) | ((word >> 4) & 0x0f0f0f0fu);
}

/* BITMAP_COLOR_0 (400600h): the clear bits' colour of the GDI's opaque bitmaps. Setting it sets VALID bit 17
   (envytools' MthdBitmapColor0 and BitmapColor0Register). */
uint32_t
nv_ctx_bitmap_color0(const nv_t *d)
{
    return d->graph.ctx.mono_color0;
}

void
nv_ctx_set_bitmap_color0(nv_t *d, uint32_t color)
{
    d->graph.ctx.mono_color0 = color;
    nv_pgraph_set_vertex_valid(d, 0, 1u << 17);
}

/* A monochrome pattern's colours that store nothing: 1 the clear bits', 2 the set bits', 0 neither. Alpha 0 in the pattern
   colour format (class 44 method 300h) is transparent; into Y8, an A8R8G8B8 colour's alpha is bits 15-8, above the
   index, as XP's in-box driver, 72.14 and 71.84 write them. */
static unsigned
nv4_pattern_transparent(const nv_ctx_state_t *ctx, int y8)
{
    unsigned opaque[2];
    for (unsigned i = 0; i < 2; i++) {
        const uint32_t color = ctx->pattern.color[i];
        switch ((ctx->context_format >> 16) & 0x3f) {
            case NV_COLOR_X16A1R5G5B5:
                opaque[i] = (color >> 15) & 1;
                break;
            case NV_COLOR_A16R5G6B5:
                opaque[i] = color >> 16;
                break;
            case NV_COLOR_A8R8G8B8:
                opaque[i] = y8 ? (color >> 8) & 0xff : color >> 24;
                break;
            default:
                opaque[i] = 1;
                break;
        }
    }
    return !opaque[0] ? 1 : !opaque[1] ? 2
                                       : 0;
}

/* Whether an object whose first context word is `context_a` has the state a draw needs. On the TNT family PATCH_VALID
   (word A bit 24) is the whole check of word A: a 2D draw without it raises PATCH_EXCEPTION, which NSTATUS gives as
   INVALID_STATE, and draws nothing, unless DEBUG_3 bit 31 IGNORE_PATCHVALID is set (envytools rnndb nv4_pgraph.xml;
   only the TNT2 stores the bit). The bind bits above it are records: under DEBUG_3 bits 29-31 the TNT2 RMs clear
   SURFACE1 (bit 25) whenever they rewrite word A (29.57's nvHalGrSetObjectContext_NV04), and their objects draw. The
   NV10 family draws with a destination surface bound (one of `bound`). Then the draw needs the surface set up
   (CTX_VALID `valid`) and a format other than the invalid one. A draw without them is taken and draws nothing:
   envytools leaves such draws untested ("XXX test me"), and NVIDIA's drivers set the state first. */
int
nv_ctx_can_draw(nv_t *d, uint32_t context_a, uint32_t bound, uint32_t valid, unsigned format)
{
    if (d->chip->graph_patch_check) {
        if (!(context_a & NV4_PGRAPH_PATCH_VALID) && !(d->graph.debug[3] & NV5_PGRAPH_DEBUG_3_IGNORE_PATCHVALID)) {
            nv_pgraph_error(d, NV4_PGRAPH_PATCH_EXCEPTION);
            return 0;
        }
    } else if (!(context_a & bound))
        return 0;
    return (nv_pgraph_valid(d) & valid) == valid && format;
}

/* How an object whose first context word is `context_a` combines what it
   draws: its operation, with the ROP, pattern and beta objects. */
void
nv_ctx_combine(nv_t *d, uint32_t context_a, nv_2d_combine_t *combine)
{
    nv_ctx_state_t *ctx       = &d->graph.ctx;
    const unsigned  operation = (context_a >> 15) & 7;
    // Under ROP_AND a monochrome pattern's colours of alpha 0 store nothing.
    ctx->pattern.transparent = operation == 1 && !(ctx->pattern.config & 0x10) ? nv4_pattern_transparent(ctx, (nv_surface_formats(d) & 0xf) == 1) : 0;
    combine->mode            = operation == 2 ? NV_2D_BETA : operation == 4 ? NV_2D_PREMULTIPLY
                   : operation == 5                                         ? NV_2D_BLEND
                                                                            : NV_2D_ROP;
    // OPERATION 6 and 7, data errors whose bits PGRAPH keeps, leave the destination as it is (no source says).
    combine->rop = operation == 1 ? ctx->rop : operation > 5 ? 0xaa
                                                             : 0xcc;
    // SRCCOPY_AND drops a source pixel of alpha 0 (envytools' class list: 64h, "source copy with 0-alpha discard").
    combine->alpha_discard = operation == 0;
    combine->beta          = (uint8_t) (ctx->beta >> 23);
    combine->beta4         = ctx->beta4;
    // A monochrome colour reaches the surface by the format CTX_FORMAT records for it (bits 13:8 and 21:16).
    ctx->pattern.format[0] = (ctx->context_format >> 8) & 0x3f;
    ctx->pattern.format[1] = (ctx->context_format >> 16) & 0x3f;
    combine->pattern       = &ctx->pattern;
}

static int
nv4_graph_color_key_565(const nv_ctx_state_t *ctx, uint16_t *key)
{
    const uint32_t color = ctx->chroma;
    switch ((ctx->context_format >> 24) & 0x3f) {
        case NV_COLOR_X16A1R5G5B5:
            // Expand the five-bit green channel when converting A1RGB555 to RGB565.
            *key = ((color & 0x7fe0) << 1) | ((color >> 4) & 0x20) | (color & 0x1f);
            return !!(color & 0x8000);
        case NV_COLOR_A16R5G6B5:
            *key = color;
            return !!(color >> 24);
        default:
            *key = nv_2d_rgb888_to_rgb565(color);
            return !!(color >> 24);
    }
}

/* Whether a key off a 16-bit RGB surface has an alpha: on a surface of one byte a pixel in bits 15:8, where a
   one-byte colour (X16A8Y8) holds it, else in bits 31:24. NVIDIA's DirectDraw sends the key ORed with FF00h at one
   byte a pixel, FF000000h at four, and 0 for none (XP 29.57's bltSetSurfaces2D and bltSetBltState). */
static int
nv_ctx_key_alpha(uint32_t chroma, unsigned bytes)
{
    return bytes == 1 ? !!(chroma & 0xff00) : !!(chroma >> 24);
}

/* The chroma key of an object whose first context word is `context_a`, compared with the colors of `surface`: on a
   16-bit RGB surface in its format, on another its low 8, 16 or 24 bits. */
void
nv_ctx_color_key(const nv_t *d, uint32_t context_a, const nv_2d_surface_t *surface, nv_2d_key_t *key)
{
    const nv_ctx_state_t *ctx    = &d->graph.ctx;
    const unsigned        bytes  = surface->bytes;
    const int             rgb16  = bytes == 2 && !surface->luma;
    uint16_t              key565 = 0;
    key->enabled                 = (context_a & 0x1000) && (rgb16 ? nv4_graph_color_key_565(ctx, &key565) : nv_ctx_key_alpha(ctx->chroma, bytes));
    key->color                   = !rgb16 ? ctx->chroma : surface->rgb555 ? gfx3d_pack_color(GFX3D_FMT_XRGB1555, gfx3d_unpack_color(GFX3D_FMT_RGB565, key565, NULL))
                                                                          : key565;
    key->mask                    = bytes == 1 ? 0xff : bytes == 2 ? (surface->rgb555 ? 0x7fff : 0xffff)
                                                                  : 0xffffff;
}

/* Where an image object whose first context word is `context_a` draws: its 2D surface in its format
   (nv_surface_2d_target), through the object's clip, key and operation. Returns the CTX_VALID bits a draw needs of
   that surface. */
uint32_t
nv_ctx_image(nv_t *d, uint32_t context_a, nv_2d_image_t *image)
{
    const uint32_t valid = nv_surface_2d_target(d, context_a, &image->surface);
    nv_ctx_combine(d, context_a, &image->combine);
    nv_ctx_color_key(d, context_a, &image->surface, &image->key);
    image->clipped = (context_a & 0x2000) != 0;
    nv_ctx_clip(d, &image->clip);
    image->pixel = NULL;
    return valid;
}

static void
nv4_graph_set_object_format(nv_t *d, unsigned subchannel, uint32_t mask, uint32_t value)
{
    nv_bind_update(d, subchannel, 1, mask, value);
}

/* Sets or clears the context valid bits `bits`. */
static void
nv_ctx_set_valid(nv_t *d, uint32_t bits, int set)
{
    nv_pgraph_set_valid(d, bits, set ? bits : 0);
}

/* Whether the running method raised no data error, which the valid bits the context objects set follow (envytools:
   NSOURCE bit 1). */
static int
nv_ctx_data_taken(const nv_t *d)
{
    return !(d->graph.source & NV4_PGRAPH_DATA_ERROR);
}

/* The colour format of the object on `subchannel`. */
static uint32_t
nv_ctx_object_color_format(nv_t *d, unsigned subchannel)
{
    return (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
}

/* FORMAT (300h) of the pattern and chroma objects (envytools' MthdCtxFormat): 1-3 are valid and any other value is a
   data error, but its low two bits select the object's format all the same, 0 the invalid one. 1 is A16R5G6B5, or
   X16A8Y8 on the NV1 classes 17h and 18h. */
static uint32_t
nv_ctx_object_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t data)
{
    static const uint8_t formats[] = { NV_COLOR_INVALID, NV_COLOR_A16R5G6B5, NV_COLOR_X16A1R5G5B5, NV_COLOR_A8R8G8B8 };
    const int            nv1       = cls->id == NV1_CHROMA_CLASS || cls->id == NV1_PATTERN_CLASS;
    const uint32_t       format    = nv1 && (data & 3) == 1 ? NV_COLOR_X16A8Y8 : formats[data & 3];
    if (data < 1 || data > 3)
        nv_pgraph_data_error(d);
    nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
    return format;
}

/* A colour of the NV1 classes 17h and 18h, which PGRAPH widens to A8R8G8B8 by the object's format (envytools'
   nv04_pgraph_expand_nv01_ctx_color): Y repeats into each component, 5-bit components move to the top of 8, and a
   format without alpha stores alpha 1. With no format the colour is a state error and stays as it is. */
static uint32_t
nv_ctx_nv1_color(nv_t *d, uint32_t format, uint32_t data)
{
    const uint32_t y   = (data & 0xff) * 0x010101u;
    const uint32_t rgb = ((data & 0x1f) << 3) | ((data & 0x3e0) << 6) | ((data & 0x7c00) << 9);
    switch (format) {
        case NV_COLOR_INVALID:
            nv_pgraph_state_error(d);
            return data;
        case NV_COLOR_X16A8Y8:
            return y | (data & 0xff00) << 16;
        case NV_COLOR_X24Y8:
            return y | 1u << 24;
        case NV_COLOR_X16A1R5G5B5:
            return rgb | (data & 0x8000 ? 0xff000000u : 0);
        case NV_COLOR_X17R5G5B5:
            return rgb | 1u << 24;
        case NV_COLOR_X8R8G8B8:
            return (data & 0xffffff) | 1u << 24;
        default:
            return data;
    }
}

/* The format a colour nv_ctx_nv1_color widened is in: its 5-bit components are 8-bit ones. */
unsigned
nv_ctx_nv1_format(unsigned format)
{
    switch (format) {
        case NV_COLOR_X16A1R5G5B5:
            return NV_COLOR_A8R8G8B8;
        case NV_COLOR_X17R5G5B5:
            return NV_COLOR_X8R8G8B8;
        default:
            return format;
    }
}

/* COLOR0 of the GDI's group E (envytools' MthdBitmapColor0): an NV1-style class's (4Bh) widened by the object's
   format, which goes into the context formats' low byte (nv04_pgraph_set_bitmap_color_0_nv01); 4Ah's stored as sent,
   the low byte written as well but on the TNT2, whose FORMAT writes it instead (graph_gdi_context_format). */
void
nv_ctx_bitmap_color0_method(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t data)
{
    nv_ctx_state_t *ctx    = &d->graph.ctx;
    const uint32_t  format = nv_ctx_object_color_format(d, subchannel);
    const int       nv1    = !!(cls->rules & NV_CLASS_NV1_STYLE);
    nv_ctx_set_bitmap_color0(d, nv1 ? nv_ctx_nv1_color(d, format, data) : data);
    if (nv1 || !d->chip->graph_gdi_context_format)
        ctx->context_format = (ctx->context_format & ~0x3fu) | format;
}

/* The bitmap format (304h; envytools' MthdBitmapFormat): 1 CGA6, 2 LE. Another value is a data error and stores
   nothing. */
static void
nv_ctx_bitmap_format(nv_t *d, unsigned subchannel, uint32_t data)
{
    if (data != 1 && data != 2)
        nv_pgraph_data_error(d);
    if (nv_ctx_data_taken(d))
        nv4_graph_set_object_format(d, subchannel, 3, data & 3);
}

/* FORMAT of the drawing classes, as the class's NV_FORMAT_* says: 300h, 3E8h on the indexed images (envytools'
   MthdSolidFormat, MthdIfcFormat and MthdSifmFormat); and the GDI's bitmap format at 304h. A value outside the
   class's range is a data error, and its low bits select the format all the same, a code without one the invalid
   format. */
int
nv_ctx_2d_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data)
{
    static const uint8_t solid[16] = { NV_COLOR_INVALID, NV_COLOR_X16R5G6B5, NV_COLOR_X17R5G5B5, NV_COLOR_X8R8G8B8 };
    // NV1's, which the NV1-style classes keep
    static const uint8_t solid_nv1[16] = { NV_COLOR_INVALID, NV_COLOR_X24Y8, NV_COLOR_X17R5G5B5, NV_COLOR_X8R8G8B8,
                                           NV_COLOR_X16Y16 };
    static const uint8_t upload[8]     = { NV_COLOR_INVALID, NV_COLOR_R5G6B5, NV_COLOR_A1R5G5B5, NV_COLOR_X1R5G5B5,
                                           NV_COLOR_A8R8G8B8, NV_COLOR_X8R8G8B8 };
    // NV1's, with Y8 at 1 (envytools' MthdIfcFormat with is_new false)
    static const uint8_t upload_nv1[8] = { NV_COLOR_INVALID, NV_COLOR_Y8, NV_COLOR_A1R5G5B5, NV_COLOR_X1R5G5B5,
                                           NV_COLOR_A8R8G8B8, NV_COLOR_X8R8G8B8 };
    static const uint8_t scaled[16]    = { NV_COLOR_INVALID, NV_COLOR_A1R5G5B5, NV_COLOR_X1R5G5B5, NV_COLOR_A8R8G8B8,
                                           NV_COLOR_X8R8G8B8, NV_COLOR_V8YB8U8YA8, NV_COLOR_YB8V8YA8U8, NV_COLOR_R5G6B5,
                                           NV_COLOR_Y8, NV_COLOR_AY8 };
    uint32_t             format;
    uint32_t             last;
    switch (cls->format) {
        case NV_FORMAT_GDI:
            if (method == NV4_GDI_MONOCHROME_FORMAT) {
                nv_ctx_bitmap_format(d, subchannel, data);
                return 1;
            }
            fallthrough;
        case NV_FORMAT_SOLID:
            if (method != NV4_2D_COLOR_FORMAT)
                return 0;
            // 4Bh takes no X16Y16, though its value 4 selects it (envytools' MthdSolidFormat)
            format = (cls->rules & NV_CLASS_NV1_STYLE ? solid_nv1 : solid)[data & 0xf];
            last   = cls->rules & NV_CLASS_NV1_STYLE && cls->id != NV3_GDI_CLASS ? 4 : 3;
            break;
        case NV_FORMAT_UPLOAD:
        case NV_FORMAT_INDEXED:
            if (method != (cls->format == NV_FORMAT_INDEXED ? NV4_IIFC_COLOR_FORMAT : NV4_2D_COLOR_FORMAT))
                return 0;
            format = (cls->rules & NV_CLASS_NV1_STYLE ? upload_nv1 : upload)[data & 7];
            last   = 5;
            break;
        case NV_FORMAT_SCALED:
            if (method != NV4_2D_COLOR_FORMAT)
                return 0;
            format = scaled[data & d->chip->graph_sifm_format_mask];
            // envytools' MthdSifmFormat
            last = cls->id == NV10_SIFM_CLASS ? 9 : cls->rules & NV_CLASS_NV1_STYLE ? 6
                                                                                    : 7;
            break;
        default:
            return 0;
    }
    if (!data || data > last)
        nv_pgraph_data_error(d);
    nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
    if (cls->id == NV4_GDI_CLASS && d->chip->graph_gdi_context_format)
        d->graph.ctx.context_format = (d->graph.ctx.context_format & ~0x3fu) | format;
    return 1;
}

static int
nv_ctx_pattern_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    if (method >= NV4_PATTERN_COLOR_Y8 && method < NV4_PATTERN_COLOR_Y8_END) {
        const unsigned index = method - NV4_PATTERN_COLOR_Y8;
        for (unsigned i = 0; i < 4; i++)
            ctx->pattern.colors[index + i] = ((data >> (i * 8)) & 0xff) * 0x010101;
        return 1;
    }
    if (method >= NV4_PATTERN_COLOR_R5G6B5 && method < NV4_PATTERN_COLOR_R5G6B5_END) {
        const unsigned index           = (method - NV4_PATTERN_COLOR_R5G6B5) >> 1;
        ctx->pattern.colors[index]     = nv_2d_rgb565_to_rgb888(data);
        ctx->pattern.colors[index + 1] = nv_2d_rgb565_to_rgb888(data >> 16);
        return 1;
    }
    if (method >= NV4_PATTERN_COLOR_X1R5G5B5 && method < NV4_PATTERN_COLOR_X1R5G5B5_END) {
        const unsigned index           = (method - NV4_PATTERN_COLOR_X1R5G5B5) >> 1;
        ctx->pattern.colors[index]     = nv_2d_rgb555_to_rgb888(data);
        ctx->pattern.colors[index + 1] = nv_2d_rgb555_to_rgb888(data >> 16);
        return 1;
    }
    if (method >= NV4_PATTERN_COLOR_X8R8G8B8 && method < NV4_PATTERN_COLOR_X8R8G8B8_END) {
        ctx->pattern.colors[(method - NV4_PATTERN_COLOR_X8R8G8B8) >> 2] = data & 0xffffff;
        return 1;
    }
    switch (method) {
        case NV3_PATTERN_COLOR_FORMAT:
            {
                const uint32_t format = nv_ctx_object_format(d, cls, subchannel, data);
                if (cls->id == NV4_PATTERN_CLASS) {
                    ctx->context_format = (ctx->context_format & ~0x003f3f00u) | (format * 0x10100u);
                    nv_ctx_set_valid(d, 0x100000, nv_ctx_data_taken(d));
                }
                return 1;
            }
        case NV3_PATTERN_BITMAP_FORMAT:
            nv_ctx_bitmap_format(d, subchannel, data);
            if (cls->id == NV4_PATTERN_CLASS)
                nv_ctx_set_valid(d, 0x200000, nv_ctx_data_taken(d));
            return 1;
        case NV3_PATTERN_BITMAP_SHAPE:
            if (data > 2)
                nv_pgraph_data_error(d);
            ctx->pattern.config = (ctx->pattern.config & ~3u) | (data & 3);
            return 1;
        case NV4_PATTERN_SELECT:
            if (data != 1 && data != 2)
                nv_pgraph_data_error(d);
            ctx->pattern.config = (ctx->pattern.config & ~0x10u) | ((data & 2) << 3);
            nv_ctx_set_valid(d, 0x400000, nv_ctx_data_taken(d));
            return 1;
        case NV3_PATTERN_BITMAP_COLOR_0:
        case NV3_PATTERN_BITMAP_COLOR_1:
            {
                const unsigned which = (method - NV3_PATTERN_BITMAP_COLOR_0) >> 2;
                if (cls->id != NV1_PATTERN_CLASS) {
                    ctx->pattern.color[which] = data;
                    return 1;
                }
                const uint32_t format     = nv_ctx_object_color_format(d, subchannel);
                ctx->pattern.color[which] = nv_ctx_nv1_color(d, format, data);
                nv_ctx_set_valid(d, 0x1000000u << which, nv_ctx_data_taken(d));
                ctx->context_format = (ctx->context_format & ~(0x3fu << (8 + which * 8))) | (format << (8 + which * 8));
                return 1;
            }
        case NV3_PATTERN_BITMAP_0:
        case NV3_PATTERN_BITMAP_1:
            {
                const unsigned which       = (method - NV3_PATTERN_BITMAP_0) >> 2;
                const uint32_t bit_order   = nv_pgraph_object(d, subchannel)[1] & 3;
                ctx->pattern.bitmap[which] = nv_ctx_mono_word(d, subchannel, data);
                if (cls->id == NV1_PATTERN_CLASS) {
                    if (bit_order != 1 && bit_order != 2)
                        nv_pgraph_state_error(d);
                    nv_ctx_set_valid(d, 0x4000000u << which, nv_ctx_data_taken(d));
                }
                return 1;
            }
        default:
            return 0;
    }
}

/* The chroma key objects (envytools' MthdCtxFormat and MthdChroma): 57h stores its key as it is, and FORMAT sets the
   context formats' key byte and valid bit 17; the NV1 class 17h widens its key by its format, and sets that byte and
   valid bit 16, there set when it has a format, at the key instead. */
static int
nv_ctx_chroma_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    uint32_t        format;
    switch (method) {
        case NV3_CHROMA_COLOR_FORMAT:
            format = nv_ctx_object_format(d, cls, subchannel, data);
            if (cls->id != NV4_CHROMA_CLASS)
                return 1;
            nv_ctx_set_valid(d, 0x20000, nv_ctx_data_taken(d));
            break;
        case NV3_CHROMA_COLOR:
            if (cls->id == NV4_CHROMA_CLASS) {
                ctx->chroma = data;
                return 1;
            }
            format      = nv_ctx_object_color_format(d, subchannel);
            ctx->chroma = nv_ctx_nv1_color(d, format, data);
            nv_ctx_set_valid(d, 0x10000, format != NV_COLOR_INVALID);
            break;
        default:
            return 0;
    }
    ctx->context_format = (ctx->context_format & ~0x3f000000u) | (format << 24);
    return 1;
}

static int
nv_ctx_clip_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != NV3_CLIP_POINT && method != NV3_CLIP_SIZE)
        return 0;
    nv_ctx_set_clip(d, cls, 0, method == NV3_CLIP_SIZE ? 2 : 0, data);
    return 1;
}

static int
nv_ctx_rop_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != NV3_ROP_ROP)
        return 0;
    d->graph.ctx.rop = data;
    return 1;
}

/* BETA_AND keeps the beta factor in bits 30:23; a negative factor stores 0. */
static uint32_t
nv_ctx_beta_factor(uint32_t value)
{
    return (value & 0x80000000u) ? 0 : value & 0x7f800000u;
}

static int
nv_ctx_beta_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != NV3_BETA_BETA_1D31)
        return 0;
    d->graph.ctx.beta = nv_ctx_beta_factor(data);
    return 1;
}

static int
nv_ctx_beta4_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != NV4_BETA4_BETA_FACTOR)
        return 0;
    d->graph.ctx.beta4 = data;
    return 1;
}

/* The user clip at 53Ch-548h and the object clip at 560h-56Ch (the minimum's X and Y, then the maximum's), the
   color, ROP and beta registers at 600h-60Ch, and the pattern, chroma and format at 800h-830h and 900h-9FFh. */
uint32_t
nv_ctx_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    if (addr >= NV4_PGRAPH_PATTERN_COLOR && addr < NV4_PGRAPH_PATTERN_COLOR_END)
        return ctx->pattern.colors[(addr - NV4_PGRAPH_PATTERN_COLOR) >> 2];
    if (addr >= NV3_UCLIP_XMIN && addr <= NV3_OCLIP_YMAX) {
        const unsigned which = addr >= NV3_OCLIP_XMIN;
        const unsigned index = (addr - (which ? NV3_OCLIP_XMIN : NV3_UCLIP_XMIN)) >> 2;
        return (index & 2 ? ctx->clip_max : ctx->clip_min)[which][index & 1];
    }
    switch (addr) {
        case NV4_PGRAPH_BITMAP_MONO_COLOR0:
            return ctx->mono_color0;
        case NV4_PGRAPH_ROP:
            return ctx->rop;
        case NV4_PGRAPH_BETA1:
            return ctx->beta;
        case NV4_PGRAPH_BETA4:
            return ctx->beta4;
        case NV4_PGRAPH_PATTERN_MONO_COLOR0:
            return ctx->pattern.color[0];
        case NV4_PGRAPH_PATTERN_MONO_COLOR1:
            return ctx->pattern.color[1];
        case NV4_PGRAPH_PATTERN_MONO_BITMAP0:
            return ctx->pattern.bitmap[0];
        case NV4_PGRAPH_PATTERN_MONO_BITMAP1:
            return ctx->pattern.bitmap[1];
        case NV4_PGRAPH_PATTERN_CONFIG:
            return ctx->pattern.config;
        case NV4_PGRAPH_CHROMA:
            return ctx->chroma;
        case NV4_PGRAPH_CTX_FORMAT:
            return ctx->context_format;
        default:
            return 0;
    }
}

void
nv_ctx_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    if (addr >= NV4_PGRAPH_PATTERN_COLOR && addr < NV4_PGRAPH_PATTERN_COLOR_END) {
        ctx->pattern.colors[(addr - NV4_PGRAPH_PATTERN_COLOR) >> 2] = value & 0xffffff;
        return;
    }
    if (addr >= NV3_UCLIP_XMIN && addr <= NV3_OCLIP_YMAX) {
        const unsigned which = addr >= NV3_OCLIP_XMIN;
        const unsigned index = (addr - (which ? NV3_OCLIP_XMIN : NV3_UCLIP_XMIN)) >> 2;
        if (index & 2)
            ctx->clip_max[which][index & 1] = value & 0x3ffff;
        else
            ctx->clip_min[which][index & 1] = value & 0xffff;
        return;
    }
    switch (addr) {
        case NV4_PGRAPH_BITMAP_MONO_COLOR0:
            nv_ctx_set_bitmap_color0(d, value);
            return;
        case NV4_PGRAPH_ROP:
            ctx->rop = value;
            return;
        case NV4_PGRAPH_BETA1:
            ctx->beta = nv_ctx_beta_factor(value);
            return;
        case NV4_PGRAPH_BETA4:
            ctx->beta4 = value;
            return;
        case NV4_PGRAPH_PATTERN_MONO_COLOR0:
            ctx->pattern.color[0] = value;
            return;
        case NV4_PGRAPH_PATTERN_MONO_COLOR1:
            ctx->pattern.color[1] = value;
            return;
        case NV4_PGRAPH_PATTERN_MONO_BITMAP0:
            ctx->pattern.bitmap[0] = value;
            return;
        case NV4_PGRAPH_PATTERN_MONO_BITMAP1:
            ctx->pattern.bitmap[1] = value;
            return;
        case NV4_PGRAPH_PATTERN_CONFIG:
            ctx->pattern.config = value & 0x13;
            return;
        case NV4_PGRAPH_CHROMA:
            ctx->chroma = value;
            return;
        case NV4_PGRAPH_CTX_FORMAT:
            ctx->context_format = value & 0x3f3f3f3f;
            return;
        default:
            return;
    }
}

const nv_class_t nv_ctx_clip_class = {
    .id       = NV1_CLIP_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0x300, 0x304 },
    .method   = nv_ctx_clip_method
};

/* The context classes set state later drawing combines with: on a host GPU none of their methods gives VRAM back. */
const nv_class_t nv_ctx_rop_class = {
    .id       = NV3_ROP_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_rop_method
};

const nv_class_t nv_ctx_pattern_class = {
    .id       = NV4_PATTERN_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_pattern_method
};

/* NV1's pattern class, which the TNT still takes: class 44's monochrome methods 300h-31Ch. */
const nv_class_t nv1_ctx_pattern_class = {
    .id       = NV1_PATTERN_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_pattern_method
};

const nv_class_t nv_ctx_chroma_class = {
    .id       = NV4_CHROMA_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_chroma_method
};

/* NV1's chroma key class, which the TNT still takes: 57h's methods, its key widened by its format. */
const nv_class_t nv1_ctx_chroma_class = {
    .id       = NV1_CHROMA_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_chroma_method
};

/* The TNT's patchcord operation classes (envytools' pgraph_class_op.cc): clip 10h, BLEND_AND 11h, ROP_AND 13h,
   chroma 15h, SRCCOPY_AND 64h, SRCCOPY 65h, SRCCOPY_PREMULT 66h and BLEND_PREMULT 67h. They take NOP, NOTIFY and the
   notifier DMA alone; their former patchcord outputs at 200h raise MISSING_HW (vid_nv_methods.c). */
#define NV4_OP_CLASS(name, class_id) const nv_class_t name = { .id = class_id, .rules = NV_CLASS_NOTIFY_DMA }

NV4_OP_CLASS(nv4_op_clip_class, NV1_OP_CLIP_CLASS);
NV4_OP_CLASS(nv4_op_blend_and_class, NV1_OP_BLEND_AND_CLASS);
NV4_OP_CLASS(nv4_op_rop_and_class, NV1_OP_ROP_AND_CLASS);
NV4_OP_CLASS(nv4_op_chroma_class, NV1_OP_CHROMA_CLASS);
NV4_OP_CLASS(nv4_op_srccopy_and_class, NV1_OP_SRCCOPY_AND_CLASS);
NV4_OP_CLASS(nv4_op_srccopy_class, NV3_OP_SRCCOPY_CLASS);
NV4_OP_CLASS(nv4_op_srccopy_premult_class, NV4_OP_SRCCOPY_PREMULT_CLASS);
NV4_OP_CLASS(nv4_op_blend_premult_class, NV4_OP_BLEND_PREMULT_CLASS);

/* NV1's beta class, which the TNT still takes: BETA_1D31 at 300h, the factor BLEND_AND weighs by. */
const nv_class_t nv1_ctx_beta_class = {
    .id       = NV1_BETA_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_beta_method
};

const nv_class_t nv_ctx_beta4_class = {
    .id       = NV4_BETA4_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_beta4_method
};
