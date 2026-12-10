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
    const gfx3d_detail_t   *detail;   /* the stage's detail factor, at lod */
    float                   lod;      /* the stage's level of detail before its bias and bounds */
} values_t;

static inline uint32_t
channel(uint32_t argb, unsigned int shift)
{
    return (argb >> shift) & 0xff;
}

/* A stage's detail factor at its level of detail before its bias and bounds, in 256ths rounded down: 0 from d's on and
   at a NaN, the distance below it held to 2^16 before the scale. */
static unsigned int
detail_factor(const gfx3d_detail_t *d, float lod)
{
    const float  distance = (float) d->lod - floorf(lod * 256.0f);
    unsigned int factor;

    if (!(distance > 0.0f))
        return 0;
    factor = (((distance < 65536.0f) ? (unsigned int) distance : 65536u) << d->scale) >> 8;
    return (factor > d->max) ? d->max : factor;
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
            return ((v->texture >> 24) & (v->combiner->select_bits ? v->combiner->select_bits : 0x80)) ? v->combiner->color0
                                                                                                        : v->in->iterated;
        case GFX3D_SOURCE_COLOR:
            return v->color;
        case GFX3D_SOURCE_FOG_COLOR:
            return v->in->fog_color;
        case GFX3D_SOURCE_LOD_FRACTION:
            return v->fraction * 0x01010101u;
        case GFX3D_SOURCE_FOG:
            return v->in->fog * 0x01010101u;
        case GFX3D_SOURCE_DETAIL:
            return v->detail ? (detail_factor(v->detail, v->lod) * 0x01010101u) : 0;
        default:
            return 0;
    }
}

/* An operand on the channel at shift, 24 for the alpha; complemented once more where complement says, and quantized
   then. */
static int32_t
operand(const gfx3d_operand_t *o, const values_t *v, unsigned int shift, int complement)
{
    uint32_t x = channel(source(o->source, v), o->alpha ? 24 : shift);

    if ((o->complement != 0) != (complement != 0))
        x ^= 0xff;
    if (o->quantize)
        return (x >> 4) ? (int32_t) (x | 0xf) : -1;
    return (int32_t) x;
}

/* One channel of a combine, shift 24 for the alpha; flip complements c once more. */
static uint32_t
combine(const gfx3d_combine_t *c, gfx3d_product_t product, const values_t *v, unsigned int shift, int flip)
{
    int32_t x = gfx3d_weigh(c->own_product ? c->product : product, operand(&c->a, v, shift, 0) - operand(&c->b, v, shift, 0), operand(&c->c, v, shift, flip));

    x += operand(&c->d, v, shift, 0) - (c->signed_add ? 128 : 0);
    x *= 1 << c->scale;
    x = (x < 0) ? 0 : ((x > 255) ? 255 : x);
    return (uint32_t) (c->invert ? (x ^ 0xff) : x);
}

static uint32_t
unit(const gfx3d_unit_t *u, gfx3d_product_t product, const values_t *v, int flip)
{
    uint32_t out = combine(&u->alpha, product, v, 24, flip) << 24;

    for (unsigned int shift = 0; shift < 24; shift += 8)
        out |= combine(&u->rgb, product, v, shift, flip) << shift;
    return out;
}

static int
flipped(gfx3d_flip_t flip, unsigned int level)
{
    return ((flip == GFX3D_FLIP_ODD) && (level & 1)) || ((flip == GFX3D_FLIP_EVEN) && !(level & 1));
}

/* The values the colour unit reads: the texture stages' outputs, from the last up. */
static void
run_stages(const gfx3d_combiner_t *c, unsigned int stages, const gfx3d_inputs_t *in, values_t *v)
{
    memset(v, 0, sizeof(values_t));
    v->combiner = c;
    v->in       = in;
    for (int i = (int) stages - 1; i >= 0; i--) {
        v->texel    = in->texel[i];
        v->fraction = in->fraction[i];
        v->detail   = &c->detail[i];
        v->lod      = in->lod[i];
        v->next     = unit(&c->stage[i], c->product, v, flipped(c->stage[i].flip, in->level[i]));
    }
    v->texture  = v->next;
    v->texel    = 0;
    v->fraction = 0;
    v->detail   = NULL;
}

uint32_t
gfx3d_combine_pixel(const gfx3d_combiner_t *c, unsigned int stages, const gfx3d_inputs_t *in)
{
    values_t v;

    run_stages(c, stages, in, &v);
    return unit(&c->color, c->product, &v, 0);
}

int
gfx3d_combine_drops(const gfx3d_combiner_t *c, unsigned int stages, const gfx3d_inputs_t *in)
{
    values_t v;

    run_stages(c, stages, in, &v);
    for (int k = 0; k < GFX3D_COMBINE_KEYS; k++)
        if ((c->key[k].test.func != GFX3D_CMP_NEVER) && gfx3d_key_matches(&c->key[k].test, source(c->key[k].source, &v)))
            return k + 1;
    return 0;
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

uint32_t
gfx3d_combine_color(const gfx3d_combine_t *rgb, const gfx3d_combine_t *alpha, gfx3d_product_t product, uint32_t texel,
                    uint32_t iterated, uint32_t color0)
{
    gfx3d_combiner_t constants; /* COLOR1 reads 0 */
    gfx3d_inputs_t   in;
    values_t         v;
    uint32_t         out;

    memset(&constants, 0, sizeof(constants));
    memset(&in, 0, sizeof(in));
    memset(&v, 0, sizeof(v));
    constants.color0 = color0;
    in.iterated      = iterated;
    v.combiner       = &constants;
    v.in             = &in;
    v.texel          = texel;
    out              = combine(alpha, product, &v, 24, 0) << 24;
    if (!rgb)
        return out | (texel & 0xffffff);
    for (unsigned int shift = 0; shift < 24; shift += 8)
        out |= combine(rgb, product, &v, shift, 0) << shift;
    return out;
}

/* a * c + d, of plain sources but for c, which weighs. */
static gfx3d_combine_t
weighed(gfx3d_source_t a, gfx3d_operand_t c, gfx3d_source_t d)
{
    gfx3d_combine_t k;

    memset(&k, 0, sizeof(k));
    k.a.source = a;
    k.c        = c;
    k.d.source = d;
    return k;
}

/* An operand of a source as it is. */
static gfx3d_operand_t
plain(gfx3d_source_t s)
{
    const gfx3d_operand_t o = { .source = s };

    return o;
}

/* A source as it is: weighed by 255. */
static gfx3d_combine_t
pass(gfx3d_source_t s)
{
    const gfx3d_operand_t one = { .source = GFX3D_SOURCE_ZERO, .complement = 1 };

    return weighed(s, one, GFX3D_SOURCE_ZERO);
}

/* The units a texture function stands for, of a texture with alpha or without. */
static void
preset(gfx3d_tex_func_t function, int textured, int has_alpha, gfx3d_combiner_t *c)
{
    const gfx3d_combine_t modulate = weighed(GFX3D_SOURCE_TEXTURE, plain(GFX3D_SOURCE_ITERATED), GFX3D_SOURCE_ZERO);

    memset(c, 0, sizeof(gfx3d_combiner_t));
    c->product        = GFX3D_PRODUCT_ROUND;
    c->stage[0].rgb   = pass(GFX3D_SOURCE_TEXEL);
    c->stage[0].alpha = pass(GFX3D_SOURCE_TEXEL);
    c->color.rgb      = pass(GFX3D_SOURCE_ITERATED);
    c->color.alpha    = pass(GFX3D_SOURCE_ITERATED);
    /* fog colour + (colour - fog colour) * fog */
    c->fog.rgb          = weighed(GFX3D_SOURCE_COLOR, plain(GFX3D_SOURCE_FOG), GFX3D_SOURCE_FOG_COLOR);
    c->fog.rgb.b.source = GFX3D_SOURCE_FOG_COLOR;
    c->fog.alpha        = pass(GFX3D_SOURCE_COLOR);
    if (!textured)
        return;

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
            c->color.rgb         = weighed(GFX3D_SOURCE_TEXTURE, plain(GFX3D_SOURCE_TEXTURE), GFX3D_SOURCE_ITERATED);
            c->color.rgb.b       = plain(GFX3D_SOURCE_ITERATED);
            c->color.rgb.c.alpha = 1;
            break;
        case GFX3D_TEX_ADD:
            c->color.rgb   = pass(GFX3D_SOURCE_TEXTURE);
            c->color.rgb.d = plain(GFX3D_SOURCE_ITERATED);
            c->color.alpha = modulate;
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
