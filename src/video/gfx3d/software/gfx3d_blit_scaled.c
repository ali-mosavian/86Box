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
 *          paths: a linear filter of fewer weight bits or rows first, as
 *          the ATI Mach64's scaler samples.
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
gfx3d_blit_scaled(const gfx3d_blit_source_t *src)
{
    return (src->filter == GFX3D_FILTER_LINEAR) && ((weight_bits(src) != 8) || src->rows_first);
}

/* a and b weighed, b by f of 256 and a by the rest, f's top bits as the source's filter weighs them, under round
   halving up. */
static inline uint32_t
weighed_value(const gfx3d_blit_source_t *src, uint32_t a, uint32_t b, uint32_t f)
{
    const unsigned int n = weight_bits(src);
    const uint32_t     w = f >> (8 - n);

    return (a * ((1u << n) - w) + b * w + (src->round ? (1u << (n - 1)) : 0)) >> n;
}

/* Each byte of a and b weighed so. */
static uint32_t
scaled_texels(const gfx3d_blit_source_t *src, uint32_t a, uint32_t b, uint32_t f)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= weighed_value(src, (a >> sh) & 0xff, (b >> sh) & 0xff, f) << sh;
    return out;
}

/* A linear filter's texels, t00 the nearest, t10 the next along x and t01 along y, weighed by wx and wy: along x and
   then y, or along y and then x. */
static uint32_t
filtered(const gfx3d_blit_source_t *src, uint32_t t00, uint32_t t10, uint32_t t01, uint32_t t11, uint32_t wx, uint32_t wy)
{
    if (src->rows_first)
        return scaled_texels(src, scaled_texels(src, t00, t01, wy), scaled_texels(src, t10, t11, wy), wx);
    return scaled_texels(src, scaled_texels(src, t00, t10, wx), scaled_texels(src, t01, t11, wx), wy);
}

void
gfx3d_blit_sample_scaled(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out)
{
    const gfx3d_blit_source_t *src      = &b->op->source;
    const int                  channels = src->convert == GFX3D_CONVERT_CHANNELS;
    int                        u;
    int                        v;
    int                        u1;
    int                        v1;
    uint32_t                   c;

    nearest_at(b, r, i, j, out, 0, &u, &v);
    u1 = src->x.clamp ? held_next(&src->x, r->src_x, i) : next_texel(&src->x, u);
    v1 = src->y.clamp ? held_next(&src->y, r->src_y, j) : next_texel(&src->y, v);
    c  = channels ? converted(b, u, v, out->k) : out->k;
    c  = filtered(src, c, texel(b, u1, v), texel(b, u, v1), texel(b, u1, v1), weight_at(&src->x, i), weight_at(&src->y, j));
    surface_sampled(b, c, i, j, out, 0, channels);
}
