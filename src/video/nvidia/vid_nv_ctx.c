/*
 * 86Box NVIDIA NV4 to NV15 2D context objects and formats.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/video.h>
#include "vid_nv.h"

const uint8_t nv10_context_slots_ifc[6] = {
    NV10_2D_CHROMA, NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv10_context_slots_image[5] = {
    NV10_2D_CHROMA, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv10_context_slots_solid[5] = {
    NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};

static void
nv4_graph_set_clip(nv_t *d, unsigned method, uint32_t data)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    const int extent = method == 0x304;
    for (unsigned axis = 0; axis < 2; axis++) {
        const uint16_t component = data >> (16 * axis);
        const int64_t coordinate = extent ? (int64_t) ctx->clip_vertex[axis] + component :
                                           (int16_t) component;
        ctx->clip_vertex[axis] = coordinate > INT32_MAX ? INT32_MAX : (int32_t) coordinate;
        ctx->clip_min[axis] = ctx->clip_max[axis] & 0xffff;
        ctx->clip_max[axis] = ctx->clip_vertex[axis] & 0x3ffff;
    }
    if (extent) {
        const uint32_t max_without_origin = (nv_pgraph_vertex_valid(d) & 0x10000000u) ? 0 : 0x40000000u;
        nv_pgraph_set_vertex_valid(d, 0x50000000u, max_without_origin);
    } else {
        nv_pgraph_set_vertex_valid(d, 0x40080000u, 0x10000000u);
    }
}

/* SURFACE_3D's CLIP_SIZE: the clip becomes 0 to `data`, without an origin. */
void
nv_ctx_set_clip_size(nv_t *d, uint32_t data)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    ctx->clip_min[0] = ctx->clip_min[1] = 0;
    ctx->clip_vertex[0] = ctx->clip_max[0] = data & 0xffff;
    ctx->clip_vertex[1] = ctx->clip_max[1] = data >> 16;
    nv_pgraph_set_vertex_valid(d, 0x50000000u, 0);
}

/* The clip rectangle of the clip object. */
void
nv_ctx_clip(const nv_t *d, nv_2d_rect_t *clip)
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    clip->left = (int16_t) ctx->clip_min[0];
    clip->top = (int16_t) ctx->clip_min[1];
    clip->right = (int32_t) (ctx->clip_max[0] << 14) >> 14;
    clip->bottom = (int32_t) (ctx->clip_max[1] << 14) >> 14;
}

/* The clip as NV4 triangles take it: left, top, and the maximum as it is. */
void
nv_ctx_clip_3d(const nv_t *d, int32_t clip[4])
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    clip[0] = (int16_t) ctx->clip_min[0];
    clip[1] = (int16_t) ctx->clip_min[1];
    clip[2] = ctx->clip_max[0];
    clip[3] = ctx->clip_max[1];
}

/* How an object whose first context word is `context_a` combines what it
   draws: its operation, with the ROP, pattern and beta objects. */
void
nv_ctx_combine(const nv_t *d, uint32_t context_a, nv_2d_combine_t *combine)
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    const unsigned operation = (context_a >> 15) & 7;
    combine->mode = operation < 4 ? NV_2D_ROP : operation == 5 ? NV_2D_BLEND : NV_2D_PREMULTIPLY;
    combine->rop = operation == 1 ? ctx->rop : 0xcc;
    combine->beta4 = ctx->beta4;
    combine->pattern = &ctx->pattern;
}

static int
nv4_graph_color_key_565(const nv_ctx_state_t *ctx, uint16_t *key)
{
    const uint32_t color = ctx->chroma;
    switch ((ctx->context_format >> 24) & 0x3f) {
        case 0x8:
            // Expand the five-bit green channel when converting A1RGB555 to RGB565.
            *key = ((color & 0x7fe0) << 1) | ((color >> 4) & 0x20) | (color & 0x1f);
            return !!(color & 0x8000);
        case 0xb:
            *key = color;
            return !!(color >> 24);
        default:
            *key = nv_2d_rgb888_to_rgb565(color);
            return !!(color >> 24);
    }
}

/* The chroma key of an object whose first context word is `context_a`,
   compared with `bytes`-per-pixel colors. */
void
nv_ctx_color_key(const nv_t *d, uint32_t context_a, unsigned bytes, nv_2d_key_t *key)
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    uint16_t key565 = 0;
    key->enabled = (context_a & 0x1000) &&
                   (bytes == 2 ? nv4_graph_color_key_565(ctx, &key565) : !!(ctx->chroma >> 24));
    key->color = bytes == 2 ? key565 : ctx->chroma;
    key->mask = bytes == 2 ? 0xffff : bytes == 1 ? 0xff : 0xffffff;
}

/* Where an image object whose first context word is `context_a` draws:
   surface 0 in its format, through the object's clip, key and operation. */
void
nv_ctx_image(const nv_t *d, uint32_t context_a, nv_2d_image_t *image)
{
    const unsigned format = nv_surface_formats(d) & 0xf;
    const unsigned bytes = format == 1 ? 1 : format == 5 ? 2 : 4;
    nv_surface_linear(d, 0, bytes, &image->surface);
    nv_ctx_combine(d, context_a, &image->combine);
    nv_ctx_color_key(d, context_a, bytes, &image->key);
    image->clipped = (context_a & 0x2000) != 0;
    nv_ctx_clip(d, &image->clip);
    image->pixel = NULL;
}

static void
nv4_graph_set_object_format(nv_t *d, unsigned subchannel, uint32_t mask, uint32_t value)
{
    nv_bind_update(d, subchannel, 1, mask, value);
}

static const uint8_t nv4_context_color_formats[] = { 0, 0xb, 8, 0xd };

/* Method 300h of most 2D classes, as the class's NV_FORMAT_* says. */
int
nv_ctx_2d_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data)
{
    static const uint8_t solid_formats[] = { 0, 0xc, 9, 0xe };
    static const uint8_t upload_formats[] = { 0, 0xa, 6, 7, 0xd, 0xe };
    static const uint8_t scaled_formats[] = { 0, 6, 7, 0xd, 0xe, 0x12, 0x13, 0xa };
    if (cls->format == NV_FORMAT_CHROMA) {
        nv_ctx_state_t *ctx = &d->graph.ctx;
        if (method == 0x304) {
            ctx->chroma = data;
            return 1;
        }
        if (method == 0x300 && data && data < sizeof(nv4_context_color_formats)) {
            const uint32_t format = nv4_context_color_formats[data];
            nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
            ctx->context_format = (ctx->context_format & ~0x3f000000u) | (format << 24);
            nv_pgraph_set_valid(d, 0, 0x20000);
            return 1;
        }
        return 0;
    }
    if ((cls->format == NV_FORMAT_GDI || cls->format == NV_FORMAT_SOLID) &&
        method == 0x300 && data && data < sizeof(solid_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) solid_formats[data] << 8);
        return 1;
    }
    if (cls->format == NV_FORMAT_GDI && method == 0x304 && (data == 1 || data == 2)) {
        nv4_graph_set_object_format(d, subchannel, 3, data);
        return 1;
    }
    if (((cls->format == NV_FORMAT_INDEXED && method == 0x3e8) ||
         (cls->format == NV_FORMAT_UPLOAD && method == 0x300)) &&
        data && data < sizeof(upload_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) upload_formats[data] << 8);
        return 1;
    }
    if (cls->format == NV_FORMAT_SCALED && method == 0x300 && data && data < sizeof(scaled_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) scaled_formats[data] << 8);
        return 1;
    }
    return 0;
}

static int
nv_ctx_pattern_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    if (method >= 0x400 && method < 0x440) {
        const unsigned index = method - 0x400;
        for (unsigned i = 0; i < 4; i++)
            ctx->pattern.colors[index + i] = ((data >> (i * 8)) & 0xff) * 0x010101;
        return 1;
    }
    if (method >= 0x500 && method < 0x580) {
        const unsigned index = (method - 0x500) >> 1;
        ctx->pattern.colors[index] = nv_2d_rgb565_to_rgb888(data);
        ctx->pattern.colors[index + 1] = nv_2d_rgb565_to_rgb888(data >> 16);
        return 1;
    }
    if (method >= 0x600 && method < 0x680) {
        const unsigned index = (method - 0x600) >> 1;
        ctx->pattern.colors[index] = video_15to32[data & 0x7fff] & 0xffffff;
        ctx->pattern.colors[index + 1] = video_15to32[(data >> 16) & 0x7fff] & 0xffffff;
        return 1;
    }
    if (method >= 0x700 && method < 0x800) {
        ctx->pattern.colors[(method - 0x700) >> 2] = data & 0xffffff;
        return 1;
    }
    switch (method) {
        case 0x300: {
            if (!data || data >= sizeof(nv4_context_color_formats))
                return 0;
            const uint32_t format = nv4_context_color_formats[data];
            nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
            ctx->context_format = (ctx->context_format & ~0x003f3f00u) | (format * 0x10100u);
            nv_pgraph_set_valid(d, 0, 0x100000);
            return 1;
        }
        case 0x304:
            if (data != 1 && data != 2)
                return 0;
            nv4_graph_set_object_format(d, subchannel, 3, data);
            nv_pgraph_set_valid(d, 0, 0x200000);
            return 1;
        case 0x308:
            if (data > 2)
                return 0;
            ctx->pattern.config = (ctx->pattern.config & ~3u) | data;
            return 1;
        case 0x30c:
            if (data != 1 && data != 2)
                return 0;
            ctx->pattern.config = (ctx->pattern.config & ~0x10u) | ((data - 1) << 4);
            nv_pgraph_set_valid(d, 0, 0x400000);
            return 1;
        case 0x310:
        case 0x314:
            ctx->pattern.color[(method - 0x310) >> 2] = data;
            return 1;
        case 0x318:
        case 0x31c: {
            const uint32_t bit_order = nv_pgraph_object(d, subchannel)[1] & 3;
            if (bit_order != 1 && bit_order != 2)
                return 0;
            if (bit_order == 1) {
                data = ((data & 0x55555555u) << 1) | ((data >> 1) & 0x55555555u);
                data = ((data & 0x33333333u) << 2) | ((data >> 2) & 0x33333333u);
                data = ((data & 0x0f0f0f0fu) << 4) | ((data >> 4) & 0x0f0f0f0fu);
            }
            ctx->pattern.bitmap[(method - 0x318) >> 2] = data;
            return 1;
        }
        default:
            return 0;
    }
}

static int
nv_ctx_clip_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != 0x300 && method != 0x304)
        return 0;
    nv4_graph_set_clip(d, method, data);
    return 1;
}

static int
nv_ctx_rop_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != 0x300)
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
    if (method != 0x300)
        return 0;
    d->graph.ctx.beta = nv_ctx_beta_factor(data);
    return 1;
}

static int
nv_ctx_beta4_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != 0x300)
        return 0;
    d->graph.ctx.beta4 = data;
    return 1;
}

/* The clip at 434h, 4B4h and 53Ch-548h, the color, ROP and beta registers at
   600h-60Ch, and the pattern, chroma and format at 800h-830h and 900h-9FFh. */
uint32_t
nv_ctx_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_ctx_state_t *ctx = &d->graph.ctx;
    const int color = d->chip->graph_color_registers;
    if (addr >= 0x900 && addr < 0xa00)
        return ctx->pattern.colors[(addr - 0x900) >> 2];
    switch (addr) {
        case 0x434: return ctx->clip_vertex[0];
        case 0x4b4: return ctx->clip_vertex[1];
        case 0x53c: return ctx->clip_min[0];
        case 0x540: return ctx->clip_min[1];
        case 0x544: return ctx->clip_max[0];
        case 0x548: return ctx->clip_max[1];
        case 0x600: return color ? ctx->mono_color0 : 0;
        case 0x604: return ctx->rop;
        case 0x608: return color ? ctx->beta : 0;
        case 0x60c: return ctx->beta4;
        case 0x800: return ctx->pattern.color[0];
        case 0x804: return ctx->pattern.color[1];
        case 0x808: return ctx->pattern.bitmap[0];
        case 0x80c: return ctx->pattern.bitmap[1];
        case 0x810: return ctx->pattern.config;
        case 0x814: return ctx->chroma;
        case 0x830: return ctx->context_format;
        default: return 0;
    }
}

void
nv_ctx_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_ctx_state_t *ctx = &d->graph.ctx;
    const int color = d->chip->graph_color_registers;
    if (addr >= 0x900 && addr < 0xa00) {
        ctx->pattern.colors[(addr - 0x900) >> 2] = value & 0xffffff;
        return;
    }
    switch (addr) {
        case 0x434: ctx->clip_vertex[0] = value; return;
        case 0x4b4: ctx->clip_vertex[1] = value; return;
        case 0x53c: ctx->clip_min[0] = value & 0xffff; return;
        case 0x540: ctx->clip_min[1] = value & 0xffff; return;
        case 0x544: ctx->clip_max[0] = value & 0x3ffff; return;
        case 0x548: ctx->clip_max[1] = value & 0x3ffff; return;
        case 0x600:
            if (color) {
                ctx->mono_color0 = value;
                nv_pgraph_set_vertex_valid(d, 0, 1u << 17);
            }
            return;
        case 0x604: ctx->rop = value; return;
        case 0x608:
            if (color)
                ctx->beta = nv_ctx_beta_factor(value);
            return;
        case 0x60c: ctx->beta4 = value; return;
        case 0x800: ctx->pattern.color[0] = value; return;
        case 0x804: ctx->pattern.color[1] = value; return;
        case 0x808: ctx->pattern.bitmap[0] = value; return;
        case 0x80c: ctx->pattern.bitmap[1] = value; return;
        case 0x810: ctx->pattern.config = value & 0x13; return;
        case 0x814: ctx->chroma = value; return;
        case 0x830: ctx->context_format = value & 0x3f3f3f3f; return;
        default: return;
    }
}

const nv_class_t nv_ctx_clip_class = {
    .id       = 0x19,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0x300, 0x304 },
    .method   = nv_ctx_clip_method
};

/* The context classes set state later drawing combines with: on a host GPU none of their methods gives VRAM back. */
const nv_class_t nv_ctx_rop_class = {
    .id       = 0x43,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_rop_method
};

const nv_class_t nv_ctx_pattern_class = {
    .id       = 0x44,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_pattern_method
};

/* NV1's pattern class, which the TNT still takes: class 44's monochrome methods 300h-31Ch. */
const nv_class_t nv1_ctx_pattern_class = {
    .id       = 0x18,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_pattern_method
};

const nv_class_t nv_ctx_chroma_class = {
    .id       = 0x57,
    .format   = NV_FORMAT_CHROMA,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc }
};

/* NV1's beta class, which the TNT still takes: BETA_1D31 at 300h, the factor of BLEND_AND (not modelled). */
const nv_class_t nv1_ctx_beta_class = {
    .id       = 0x12,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_beta_method
};

const nv_class_t nv_ctx_beta4_class = {
    .id       = 0x72,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_ctx_beta4_method
};
