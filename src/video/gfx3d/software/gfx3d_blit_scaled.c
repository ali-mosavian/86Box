/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the 2D blitter's scaled sources, apart
 *          from gfx3d_blit.c so that their arithmetic stays out of its
 *          paths: a linear filter of fewer weight bits or rows first,
 *          GFX3D_CONVERT_YUV_FILTERED, colours into YUYV or UYVY, a key on
 *          the filter's taps and an alpha mask, as the ATI Mach64's scaler
 *          samples and writes them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include "gfx3d_blit_internal.h"

/* The bits a source's filter weighs by: its weight_bits, 0 meaning 8. */
static inline unsigned int
weight_bits(const gfx3d_blit_source_t *src)
{
    return (src->weight_bits && (src->weight_bits < 8)) ? src->weight_bits : 8;
}

int
gfx3d_blit_setup_scaled(const gfx3d_memory_t *mem, blit_t *b)
{
    const gfx3d_blit_source_t *src    = &b->op->source;
    const gfx3d_format_t       from   = src->surface.format;
    const int                  yuv422 = (from == GFX3D_FMT_YUYV) || (from == GFX3D_FMT_UYVY);
    const gfx3d_reduce_t      *rd     = &b->op->reduce;

    b->filtered_yuv = (src->convert == GFX3D_CONVERT_YUV_FILTERED) && yuv422;
    b->reduces      = !b->wide && ((rd->dither != GFX3D_DITHER_NONE) || rd->diffuse || rd->round);
    b->to_yuv       = gfx3d_rgb_yuv_matrix_of(&b->op->to_yuv);
    b->lumas        = (b->op->dst.format == GFX3D_FMT_Y8) && (b->to_yuv == &b->op->to_yuv) && !b->wide;
    b->packs        = (b->pairs || b->lumas || b->reduces || (src->key_after_blend && !b->wide)) && !b->sub
        && (((src->kind == GFX3D_BLIT_SRC_SURFACE) && converts(src)) || (src->kind == GFX3D_BLIT_SRC_GRADIENT));
    b->carry        = b->op->carry ? b->op->carry : &b->own_carry;
    b->residual     = src->residual.enable && (src->kind == GFX3D_BLIT_SRC_SURFACE) && converts(src);
    b->res_mem      = gfx3d_buffer_memory(mem, &src->residual.surface.buffer);
    b->passes_yuv   = b->pairs && (src->convert == GFX3D_CONVERT_YUV_FILTERED) && (yuv422 || (from == GFX3D_FMT_AYUV8888));
    return (src->kind == GFX3D_BLIT_SRC_SURFACE)
        && (((src->filter == GFX3D_FILTER_LINEAR) && ((weight_bits(src) != 8) || src->rows_first))
            || (src->convert == GFX3D_CONVERT_YUV_FILTERED) || b->packs || (src->key_taps != GFX3D_KEY_TAPS_NONE)
            || (src->alpha_mask != GFX3D_ALPHA_MASK_OFF) || b->residual || (src->zero_extend && converts(src)));
}

/* a and b weighed, b by f of 256 and a by the rest, f's top bits as the source's filter weighs them: unsigned, under
   round halves up, or signed, under round halves away from 0 and else toward it. */
static inline int32_t
weighed_value(const gfx3d_blit_source_t *src, int32_t a, int32_t b, uint32_t f, int is_signed)
{
    const unsigned int n    = weight_bits(src);
    const int32_t      w    = (int32_t) (f >> (8 - n));
    const int32_t      half = src->round ? (1 << (n - 1)) : 0;
    const int32_t      sum  = a * ((1 << n) - w) + b * w;

    if (!is_signed || (sum >= 0))
        return (sum + half) >> n;
    return -((-sum + half) >> n);
}

/* The four values weighed in one sum, t10 by fx, t01 by fy and t11 by both, by their top bits, and rounded once
   (round_once): unsigned halves up, signed away from 0. */
static inline int32_t
weighed_once(const gfx3d_blit_source_t *src, int32_t t00, int32_t t10, int32_t t01, int32_t t11, uint32_t fx, uint32_t fy,
             int is_signed)
{
    const unsigned int n    = weight_bits(src);
    const int64_t      one  = (int64_t) 1 << n;
    const int64_t      wx   = (int64_t) (fx >> (8 - n));
    const int64_t      wy   = (int64_t) (fy >> (8 - n));
    const int64_t      half = (int64_t) 1 << (2 * n - 1);
    const int64_t      sum  = t00 * (one - wx) * (one - wy) + t10 * wx * (one - wy) + t01 * (one - wx) * wy + t11 * wx * wy;

    if (!is_signed || (sum >= 0))
        return (int32_t) ((sum + half) >> (2 * n));
    return -(int32_t) ((-sum + half) >> (2 * n));
}

/* Each byte of a and b weighed so. */
static uint32_t
scaled_texels(const gfx3d_blit_source_t *src, uint32_t a, uint32_t b, uint32_t f)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= (uint32_t) weighed_value(src, (int32_t) ((a >> sh) & 0xff), (int32_t) ((b >> sh) & 0xff), f, 0) << sh;
    return out;
}

/* A linear filter's texels, t00 the nearest, t10 the next along x and t01 along y, weighed by wx and wy: along x and
   then y, or along y and then x. */
static uint32_t
filtered(const gfx3d_blit_source_t *src, uint32_t t00, uint32_t t10, uint32_t t01, uint32_t t11, uint32_t wx, uint32_t wy)
{
    if (src->round && src->round_once) {
        uint32_t out = 0;

        for (unsigned int sh = 0; sh < 32; sh += 8)
            out |= (uint32_t) weighed_once(src, (int32_t) ((t00 >> sh) & 0xff), (int32_t) ((t10 >> sh) & 0xff),
                                           (int32_t) ((t01 >> sh) & 0xff), (int32_t) ((t11 >> sh) & 0xff), wx, wy, 0)
                << sh;
        return out;
    }
    if (src->rows_first)
        return scaled_texels(src, scaled_texels(src, t00, t01, wy), scaled_texels(src, t10, t11, wy), wx);
    return scaled_texels(src, scaled_texels(src, t00, t10, wx), scaled_texels(src, t01, t11, wx), wy);
}

/* A filter's four values weighed as filtered() weighs texels, unsigned or signed. */
static int32_t
filtered_value(const gfx3d_blit_source_t *src, int32_t t00, int32_t t10, int32_t t01, int32_t t11, uint32_t wx, uint32_t wy,
               int is_signed)
{
    if (src->round && src->round_once)
        return weighed_once(src, t00, t10, t01, t11, wx, wy, is_signed);
    if (src->rows_first)
        return weighed_value(src, weighed_value(src, t00, t01, wy, is_signed), weighed_value(src, t10, t11, wy, is_signed), wx,
                             is_signed);
    return weighed_value(src, weighed_value(src, t00, t10, wx, is_signed), weighed_value(src, t01, t11, wx, is_signed), wy,
                         is_signed);
}

/* The Y of 4:2:2 texel (u, v). */
static int32_t
luma_of(const blit_t *b, int u, int v)
{
    const gfx3d_surface_t *sf  = &b->op->source.surface;
    const uint32_t         raw = read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, gfx3d_address(&sf->buffer, u, v, 2), 2);

    return (int32_t) ((sf->format == GFX3D_FMT_YUYV) ? (raw & 0xff) : (raw >> 8));
}

/* The U (index 0) or V (1) of 4:2:2 pair p of row v, about 0, or into a 4:2:2 destination as stored. */
static int32_t
chroma_of(const blit_t *b, int p, int v, unsigned int index)
{
    const gfx3d_blit_source_t *src  = &b->op->source;
    const gfx3d_surface_t     *sf   = &src->surface;
    const uint32_t             pair = read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, gfx3d_address(&sf->buffer, p, v, 4), 4);
    const uint32_t             raw  = (gfx3d_pair_chroma(sf->format, pair) >> (8 * index)) & 0xff;

    if (b->passes_yuv)
        return (int32_t) raw;
    return src->signed_chroma ? (int32_t) (int8_t) raw : ((int32_t) raw - 128);
}

/* The distance from its rectangle's edge at which pixel x, at distance i, takes its chroma: its own, or into a 4:2:2
   destination its pair's first pixel's, which may lie before the rectangle. */
static int64_t
chroma_distance(const blit_t *b, int64_t i, int x)
{
    return b->passes_yuv ? (i - (int64_t) ((unsigned int) x & 1)) : i;
}

/* GFX3D_CONVERT_YUV_FILTERED's colour at pixel i, j of rectangle r, its nearest texel (u, v): converted, or into a 4:2:2
   destination its Y, U and V in red, green and blue. */
static uint32_t
yuv_filtered(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, int u, int v)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    const int64_t              ci  = chroma_distance(b, i, (int) ((uint32_t) r->left + i));
    const int                  p   = texel_at(&src->chroma_x, half(r->src_x), ci);
    int32_t                    y;
    int32_t                    c[2];

    if (src->filter == GFX3D_FILTER_LINEAR) {
        const int      u1 = src->x.clamp ? held_next(&src->x, r->src_x, i) : next_texel(&src->x, u);
        const int      v1 = src->y.clamp ? held_next(&src->y, r->src_y, j) : next_texel(&src->y, v);
        const int      p1 = src->chroma_x.clamp ? held_next(&src->chroma_x, half(r->src_x), ci) : next_texel(&src->chroma_x, p);
        const uint32_t wx = weight_at(&src->x, i);
        const uint32_t wy = weight_at(&src->y, j);
        const uint32_t wc = weight_at(&src->chroma_x, ci);

        y = filtered_value(src, luma_of(b, u, v), luma_of(b, u1, v), luma_of(b, u, v1), luma_of(b, u1, v1), wx, wy, 0);
        for (unsigned int k = 0; k < 2; k++)
            c[k] = filtered_value(src, chroma_of(b, p, v, k), chroma_of(b, p1, v, k), chroma_of(b, p, v1, k), chroma_of(b, p1, v1, k),
                                  wc, wy, !b->passes_yuv);
    } else {
        y = luma_of(b, u, v);
        for (unsigned int k = 0; k < 2; k++)
            c[k] = chroma_of(b, p, v, k);
    }
    if (b->passes_yuv)
        return 0xff000000 | ((uint32_t) y << 16) | ((uint32_t) c[0] << 8) | (uint32_t) c[1];
    return gfx3d_yuv_argb(b->yuv, 0xff, y, c[0] + 128, c[1] + 128);
}

/* A colour with the residual at pixel i, j added to each of its colour channels, held to 0 to 255. */
static uint32_t
residual_added(const blit_t *b, uint32_t i, uint32_t j, uint32_t c)
{
    const gfx3d_blit_residual_t *res = &b->op->source.residual;
    const int                    u   = texel_at(&res->x, 0, i);
    const int                    v   = texel_at(&res->y, 0, j);
    const int32_t                d   = (int16_t) read_pixel(b->res_mem, res->surface.wrap, res->surface.buffer.byte_xor, gfx3d_address(&res->surface.buffer, u, v, 2), 2);

    for (unsigned int sh = 0; sh < 24; sh += 8) {
        const int32_t x = (int32_t) ((c >> sh) & 0xff) + d;

        c = (c & ~(0xffu << sh)) | ((uint32_t) ((x < 0) ? 0 : ((x > 255) ? 255 : x)) << sh);
    }
    return c;
}

/* S of a blit that packs: a colour, into 4:2:2 Y, U and V, which the pixel packs as it is drawn; K the pixel as it is
   stored under key_after_blend, or S packed under key_converted; and the colour the blend takes. */
static void
color_sampled(const blit_t *b, uint32_t c, uint32_t i, uint32_t j, sample_t *out)
{
    const gfx3d_blit_source_t *src = &b->op->source;

    out->s     = c;
    out->color = SAMPLE_COLOR | (src->key_after_blend ? SAMPLE_COLOR_KR : (src->key_converted ? SAMPLE_COLOR_K : 0));
    if (b->blends)
        out->argb = blend_source(b, c, i, j);
}

/* Texel (u, v) of raw bits raw as ARGB8888: converted, or as its format unpacks it. */
static uint32_t
texel_color(const blit_t *b, int u, int v, uint32_t raw)
{
    const gfx3d_blit_source_t *src = &b->op->source;

    return converts(src) ? converted(b, u, v, raw) : gfx3d_unpack_color(src->surface.format, raw, NULL);
}

/* A tap's value, texel (u, v) of raw bits raw: a CI8 texel's index, else its colour. */
static uint32_t
tap_value(const blit_t *b, int u, int v, uint32_t raw)
{
    return (b->op->source.surface.format == GFX3D_FMT_CI8) ? raw : texel_color(b, u, v, raw);
}

/* The value of the tap at texel (u, v), of whole bytes. */
static uint32_t
tap_at(const blit_t *b, int u, int v)
{
    const gfx3d_surface_t *sf = &b->op->source.surface;

    return tap_value(b, u, v, read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, gfx3d_address(&sf->buffer, u, v, b->src_bytes), b->src_bytes));
}

/* K under key_taps at pixel i, j of rectangle r, its nearest texel (u, v) of raw bits raw. */
static uint32_t
tapped_key(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, int u, int v, uint32_t raw)
{
    const gfx3d_blit_source_t *src     = &b->op->source;
    const uint32_t             nearest = tap_value(b, u, v, raw);
    int                        u1;
    int                        v1;
    uint32_t                   tap[3];

    if ((src->filter != GFX3D_FILTER_LINEAR) || ((src->key_taps == GFX3D_KEY_TAPS_ANY) && gfx3d_color_key_matches(&b->op->source_key, nearest)))
        return nearest;
    u1 = src->x.clamp ? held_next(&src->x, r->src_x, i) : next_texel(&src->x, u);
    v1 = src->y.clamp ? held_next(&src->y, r->src_y, j) : next_texel(&src->y, v);
    if (src->key_taps == GFX3D_KEY_TAPS_HEAVIEST) {
        const int hu = (weight_at(&src->x, i) >= 128) ? u1 : u;
        const int hv = (weight_at(&src->y, j) >= 128) ? v1 : v;

        return ((hu == u) && (hv == v)) ? nearest : tap_at(b, hu, hv);
    }
    tap[0] = tap_at(b, u1, v);
    tap[1] = tap_at(b, u, v1);
    tap[2] = tap_at(b, u1, v1);
    for (int k = 0; k < 3; k++)
        if (gfx3d_color_key_matches(&b->op->source_key, tap[k]))
            return tap[k];
    return nearest;
}

/* The alpha mask on a sample, its nearest texel (u, v) of raw bits raw: a clear lowest bit, or under DROP_ZERO an
   alpha of 0, stores nothing, or a set lowest bit makes the blend's source alpha FFh. */
static void
alpha_masked(const blit_t *b, int u, int v, uint32_t raw, sample_t *out)
{
    const uint32_t alpha = texel_color(b, u, v, raw) >> 24;

    switch (b->op->source.alpha_mask) {
        case GFX3D_ALPHA_MASK_DROP:
            out->stores = out->stores && (alpha & 1);
            break;
        case GFX3D_ALPHA_MASK_OPAQUE:
            if (alpha & 1)
                out->argb |= 0xff000000;
            break;
        case GFX3D_ALPHA_MASK_DROP_ZERO:
            out->stores = out->stores && alpha;
            break;
        default:
            break;
    }
}

void
gfx3d_blit_sample_scaled(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    int                        u;
    int                        v;
    uint32_t                   c;
    uint32_t                   raw;

    nearest_at(b, r, i, j, out, 0, &u, &v);
    raw = out->k;
    if (b->filtered_yuv)
        c = yuv_filtered(b, r, i, j, u, v);
    else {
        c = converts(src) ? converted(b, u, v, out->k) : out->k;
        if (src->filter == GFX3D_FILTER_LINEAR) {
            const int      u1 = src->x.clamp ? held_next(&src->x, r->src_x, i) : next_texel(&src->x, u);
            const int      v1 = src->y.clamp ? held_next(&src->y, r->src_y, j) : next_texel(&src->y, v);
            const uint32_t wx = weight_at(&src->x, i);
            const uint32_t wy = weight_at(&src->y, j);

            c = filtered(src, c, texel(b, u1, v), texel(b, u, v1), texel(b, u1, v1), wx, wy);
        }
    }
    if (b->pairs && b->packs && !b->passes_yuv) /* Y, U and V */
        c = gfx3d_rgb_yuv(b->to_yuv, c);
    if (b->residual)
        c = residual_added(b, i, j, c);
    if (b->packs)
        color_sampled(b, c, i, j, out);
    else
        surface_sampled(b, c, i, j, out, 0, converts(src));
    if (src->key_taps != GFX3D_KEY_TAPS_NONE) { /* K the tap the key compares, not S */
        out->k = tapped_key(b, r, i, j, u, v, raw);
        out->color &= (uint8_t) ~(SAMPLE_COLOR_K | SAMPLE_COLOR_KR);
    }
    if (src->alpha_mask != GFX3D_ALPHA_MASK_OFF)
        alpha_masked(b, u, v, raw, out);
}

int
gfx3d_blit_chroma_pairs(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int x1, int *p0, int *p1)
{
    const gfx3d_step_t *s  = &b->op->source.chroma_x;
    const int64_t       i0 = chroma_distance(b, (uint32_t) x0 - (uint32_t) r->left, x0);
    const int64_t       i1 = (uint32_t) x1 - (uint32_t) r->left;

    if (!texel_range(s, half(r->src_x), i0, i1, p0, p1))
        return 0;
    if (b->op->source.filter == GFX3D_FILTER_LINEAR)
        *p1 = next_texel(s, *p1);
    return 1;
}
