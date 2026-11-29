/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the combine units that make a pixel's
 *          colour from its texels, and those the texture functions
 *          stand for.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

/* What the units of a pixel read besides its inputs. */
typedef struct values_t {
    const gfx3d_combiner_t *combiner;
    const gfx3d_inputs_t   *in;
    uint32_t                texel;    /* the stage's */
    uint32_t                next;     /* the output of the stage after it */
    uint32_t                texture;  /* stage 0's output */
    uint32_t                color;    /* the colour unit's output */
    unsigned int            fraction; /* the stage's */
} values_t;

static inline uint32_t
channel(uint32_t argb, unsigned int shift)
{
    return (argb >> shift) & 0xff;
}

static inline int32_t
floor_div(int32_t a, int32_t b)
{
    return (a >= 0) ? (a / b) : -((b - 1 - a) / b);
}

static uint32_t
source(gfx3d_source_t s, const values_t *v)
{
    uint32_t depth;

    switch (s) {
        case GFX3D_SOURCE_ITERATED:
            return v->in->iterated;
        case GFX3D_SOURCE_COLOR0:
            return v->combiner->color0;
        case GFX3D_SOURCE_COLOR1:
            return v->combiner->color1;
        case GFX3D_SOURCE_TEXEL:
            return v->texel;
        case GFX3D_SOURCE_NEXT_STAGE:
            return v->next;
        case GFX3D_SOURCE_TEXTURE:
            return v->texture;
        case GFX3D_SOURCE_DEPTH:
            depth = v->in->depth >> 8;
            return ((depth > 0xff) ? 0xff : depth) * 0x01010101u;
        case GFX3D_SOURCE_SELECTED:
            return (v->texture & 0x80000000) ? v->combiner->color0 : v->in->iterated;
        case GFX3D_SOURCE_COLOR:
            return v->color;
        case GFX3D_SOURCE_FOG_COLOR:
            return v->in->fog_color;
        default:
            return 0;
    }
}

static uint32_t
factor(gfx3d_factor_t f, const gfx3d_unit_t *u, const values_t *v, uint32_t local, unsigned int shift)
{
    switch (f) {
        case GFX3D_FACTOR_LOCAL:
            return channel(local, shift);
        case GFX3D_FACTOR_OTHER_ALPHA:
            return channel(source(u->alpha.other, v), 24);
        case GFX3D_FACTOR_LOCAL_ALPHA:
            return channel(source(u->alpha.local, v), 24);
        case GFX3D_FACTOR_TEXTURE_ALPHA:
            return channel(v->texture, 24);
        case GFX3D_FACTOR_TEXTURE:
            return channel(v->texture, shift);
        case GFX3D_FACTOR_LOD_FRACTION:
            return v->fraction;
        case GFX3D_FACTOR_FOG:
            return v->in->fog;
        default:
            return 0;
    }
}

static int32_t
scale(gfx3d_product_t product, int32_t x, uint32_t f)
{
    if (product == GFX3D_PRODUCT_SHIFT)
        return floor_div(x * (int32_t) (f + 1), 256);
    return floor_div(x * (int32_t) f + 127, 255);
}

/* One channel of a unit's colour or alpha combine, shift 24 for the alpha. */
static uint32_t
combine(const gfx3d_unit_t *u, const gfx3d_combine_t *c, gfx3d_product_t product, const values_t *v, unsigned int shift,
        int flip)
{
    const uint32_t local = source(c->local, v);
    const int32_t  l     = (int32_t) channel(local, shift);
    uint32_t       f     = factor(c->factor, u, v, local, shift);
    int32_t        x     = (c->zero_other ? 0 : (int32_t) channel(source(c->other, v), shift)) - (c->sub_local ? l : 0);

    if (c->one_minus != flip)
        f = 255 - f;
    x = scale(product, x, f);
    if (c->add == GFX3D_ADD_LOCAL)
        x += l;
    else if (c->add == GFX3D_ADD_LOCAL_ALPHA)
        x += (int32_t) channel(source(u->alpha.local, v), 24);
    x = (x < 0) ? 0 : ((x > 255) ? 255 : x);
    return (uint32_t) (c->invert ? (x ^ 0xff) : x);
}

static uint32_t
unit(const gfx3d_unit_t *u, gfx3d_product_t product, const values_t *v, int flip)
{
    uint32_t out = combine(u, &u->alpha, product, v, 24, flip) << 24;

    for (unsigned int shift = 0; shift < 24; shift += 8)
        out |= combine(u, &u->rgb, product, v, shift, flip) << shift;
    return out;
}

static int
flipped(gfx3d_flip_t flip, unsigned int level)
{
    return ((flip == GFX3D_FLIP_ODD) && (level & 1)) || ((flip == GFX3D_FLIP_EVEN) && !(level & 1));
}

uint32_t
gfx3d_combine_pixel(const gfx3d_combiner_t *c, unsigned int stages, const gfx3d_inputs_t *in)
{
    values_t v;

    memset(&v, 0, sizeof(v));
    v.combiner = c;
    v.in       = in;
    for (int i = (int) stages - 1; i >= 0; i--) {
        v.texel    = in->texel[i];
        v.fraction = in->fraction[i];
        v.next     = unit(&c->stage[i], c->product, &v, flipped(c->stage[i].flip, in->level[i]));
    }
    v.texture  = v.next;
    v.texel    = 0;
    v.fraction = 0;
    return unit(&c->color, c->product, &v, 0);
}

uint32_t
gfx3d_fog_pixel(const gfx3d_combiner_t *c, const gfx3d_inputs_t *in, uint32_t color)
{
    values_t v;

    memset(&v, 0, sizeof(v));
    v.combiner = c;
    v.in       = in;
    v.color    = color;
    return unit(&c->fog, c->product, &v, 0);
}

/* A source as it is: scaled by one. */
static gfx3d_combine_t
pass(gfx3d_source_t s)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.other     = s;
    c.one_minus = 1;
    return c;
}

/* The units a texture function stands for, of a texture with alpha or without. */
static void
preset(gfx3d_tex_func_t function, int textured, int has_alpha, gfx3d_combiner_t *c)
{
    gfx3d_combine_t modulate;

    memset(c, 0, sizeof(gfx3d_combiner_t));
    c->product        = GFX3D_PRODUCT_ROUND;
    c->stage[0].rgb   = pass(GFX3D_SOURCE_TEXEL);
    c->stage[0].alpha = pass(GFX3D_SOURCE_TEXEL);
    c->color.rgb      = pass(GFX3D_SOURCE_ITERATED);
    c->color.alpha    = pass(GFX3D_SOURCE_ITERATED);
    /* fog colour + (colour - fog colour) * fog */
    c->fog.rgb           = pass(GFX3D_SOURCE_COLOR);
    c->fog.rgb.local     = GFX3D_SOURCE_FOG_COLOR;
    c->fog.rgb.sub_local = 1;
    c->fog.rgb.factor    = GFX3D_FACTOR_FOG;
    c->fog.rgb.one_minus = 0;
    c->fog.rgb.add       = GFX3D_ADD_LOCAL;
    c->fog.alpha         = pass(GFX3D_SOURCE_COLOR);
    if (!textured)
        return;

    memset(&modulate, 0, sizeof(modulate));
    modulate.other  = GFX3D_SOURCE_TEXTURE;
    modulate.local  = GFX3D_SOURCE_ITERATED;
    modulate.factor = GFX3D_FACTOR_LOCAL;
    switch (function) {
        case GFX3D_TEX_REPLACE:
            c->color.rgb   = pass(GFX3D_SOURCE_TEXTURE);
            c->color.alpha = pass(GFX3D_SOURCE_TEXTURE);
            break;
        case GFX3D_TEX_DECAL:
            c->color.rgb = pass(GFX3D_SOURCE_TEXTURE);
            break;
        case GFX3D_TEX_DECAL_ALPHA:
            /* iterated + (texture - iterated) * texture alpha */
            c->color.rgb           = modulate;
            c->color.rgb.factor    = GFX3D_FACTOR_TEXTURE_ALPHA;
            c->color.rgb.sub_local = 1;
            c->color.rgb.add       = GFX3D_ADD_LOCAL;
            break;
        case GFX3D_TEX_ADD:
            c->color.rgb       = pass(GFX3D_SOURCE_TEXTURE);
            c->color.rgb.local = GFX3D_SOURCE_ITERATED;
            c->color.rgb.add   = GFX3D_ADD_LOCAL;
            c->color.alpha     = modulate;
            break;
        case GFX3D_TEX_MODULATE_ALPHA:
            c->color.rgb   = modulate;
            c->color.alpha = modulate;
            break;
        default:
            c->color.rgb = modulate;
            if (has_alpha)
                c->color.alpha = pass(GFX3D_SOURCE_TEXTURE);
            break;
    }
}

void
gfx3d_combiner_of(const gfx3d_state_t *st, gfx3d_combiner_t *c)
{
    if (st->combine)
        *c = st->combiner;
    else
        preset(st->texture_function, st->textures != 0, gfx3d_format_has_alpha(st->texture[0].format), c);
}
