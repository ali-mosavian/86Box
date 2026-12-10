/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the software rasterizer, span shading
 *          (the per-pixel pipeline) and fills.
 *
 *          A cube map's face and face coordinates are OpenGL's [1], its
 *          ties broken as Mesa's software rasterizer breaks them [2].
 *          A bump's luminance is Direct3D's BUMPENVMAPLUMINANCE [3].
 *
 *          Relevant literature:
 *
 *          [1] M. Segal, K. Akeley, "The OpenGL Graphics System: A
 *              Specification", version 1.3, 2001, "Cube Map Texture
 *              Selection".
 *
 *          [2] Mesa, src/mesa/swrast/s_texfilter.c (choose_cube_face).
 *
 *          [3] Microsoft, Direct3D 9 documentation, "Bump Mapping
 *              Formulas" (D3DTOP_BUMPENVMAPLUMINANCE).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

/* Attribute plane: value(x, y) = base + dx * x + dy * y, in screen space. */
typedef struct planes_t {
    gfx3d_attr_t base;
    gfx3d_attr_t dx;
    gfx3d_attr_t dy;
} planes_t;

typedef struct draw_t {
    const gfx3d_memory_t *mem;
    const gfx3d_state_t  *state;
    planes_t              planes;
    unsigned int          floats; /* the planes' first floats a span steps: gfx3d_attr_floats; the rest are 0 */
    float                 pixel_center;
    unsigned int          covered;
    gfx3d_counters_t      counts; /* by the interpreter: what the tests did with the pixels (gfx3d_state_t's count_pixels) */
    unsigned int          row;    /* the rows drawn: the colour buffer's own rows % rows == row */
    unsigned int          rows;
    gfx3d_compiled_t      compiled;
    int                   reports; /* a buffer's memory is told of the bytes written */
    gfx3d_span_memory_t   span;    /* last, set only for a compiled span: the memory it draws in */
} draw_t;

/* A draw with nothing set, but for its span memory. */
#define DRAW_CLEAR(d) memset((d), 0, offsetof(draw_t, span))

const uint8_t gfx3d_bayer4[4][4] = {
    { 0,  8,  2,  10 },
    { 12, 4,  14, 6  },
    { 3,  11, 1,  9  },
    { 15, 7,  13, 5  }
};

const uint8_t gfx3d_bayer2[2][2] = {
    { 2,  10 },
    { 14, 6  }
};

/* 0 to 255, truncated; NaN is 0. A float out of int's range or NaN must not reach the conversion, whose result C
   leaves undefined and hosts disagree on. */
static inline int
clamp255(float v)
{
    return (v > 0.0f) ? ((v < 255.0f) ? (int) v : 255) : 0;
}

static inline uint32_t
min_u32(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

static inline uint32_t
channel(uint32_t argb, unsigned int shift)
{
    return (argb >> shift) & 0xff;
}

/* a += d * n over count floats, a constant where it is inlined, so the loop unrolls. */
__attribute__((always_inline)) static inline void
step_floats(float *a, const float *d, float n, unsigned int count)
{
    for (unsigned int i = 0; i < count; i++)
        a[i] += d[i] * n;
}

/* a += d * n over the attributes' first floats, those a draw reads: 12, 16 or all of them (gfx3d_attr_floats), each
   count unrolled. */
static inline void
attr_step(gfx3d_attr_t *a, const gfx3d_attr_t *d, float n, unsigned int floats)
{
    float       *af = (float *) a;
    const float *df = (const float *) d;

    switch (floats) {
        case 12:
            step_floats(af, df, n, 12);
            break;
        case 16:
            step_floats(af, df, n, 16);
            break;
        default:
            step_floats(af, df, n, GFX3D_ATTR_FLOATS);
            break;
    }
}

/* Blend factor for one channel; src, prefog, dst and the blend's constant are ARGB8888. */
static uint32_t
blend_factor(gfx3d_blend_t f, uint32_t src, uint32_t prefog, uint32_t dst, uint32_t constant, unsigned int shift)
{
    const uint32_t sa = src >> 24;
    const uint32_t da = dst >> 24;

    switch (f) {
        case GFX3D_BLEND_ZERO:
            return 0;
        case GFX3D_BLEND_SRC_COLOR:
            return channel(src, shift);
        case GFX3D_BLEND_INV_SRC_COLOR:
            return 255 - channel(src, shift);
        case GFX3D_BLEND_SRC_ALPHA:
            return sa;
        case GFX3D_BLEND_INV_SRC_ALPHA:
            return 255 - sa;
        case GFX3D_BLEND_DST_ALPHA:
            return da;
        case GFX3D_BLEND_INV_DST_ALPHA:
            return 255 - da;
        case GFX3D_BLEND_DST_COLOR:
            return channel(dst, shift);
        case GFX3D_BLEND_INV_DST_COLOR:
            return 255 - channel(dst, shift);
        case GFX3D_BLEND_SRC_ALPHA_SATURATE:
            return (shift == 24) ? 255 : min_u32(sa, 255 - da);
        case GFX3D_BLEND_PREFOG_COLOR:
            return channel(prefog, shift);
        case GFX3D_BLEND_CONST_COLOR:
        case GFX3D_BLEND_INV_CONST_COLOR:
        case GFX3D_BLEND_CONST_ALPHA:
        case GFX3D_BLEND_INV_CONST_ALPHA:
            return channel(gfx3d_constant_factor(f, constant), shift);
        default:
            return 255;
    }
}

uint32_t
gfx3d_blend_sum_once(gfx3d_blend_t src_factor, gfx3d_blend_t dst_factor, int wrap, uint32_t src, uint32_t prefog, uint32_t dst,
                     uint32_t constant)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8) {
        const uint32_t sum = channel(src, sh) * blend_factor(src_factor, src, prefog, dst, constant, sh)
            + channel(dst, sh) * blend_factor(dst_factor, src, prefog, dst, constant, sh) + 127;
        const uint32_t c = sum / 255;

        out |= (wrap ? (c & 0xff) : min_u32(c, 255)) << sh;
    }
    return out;
}

uint32_t
gfx3d_blend_color(gfx3d_blend_t src_factor, gfx3d_blend_t dst_factor, gfx3d_blend_op_t op, gfx3d_product_t product, int wrap,
                  uint32_t src, uint32_t prefog, uint32_t dst, uint32_t constant)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8) {
        const int32_t s  = (int32_t) channel(src, sh);
        const int32_t d  = (int32_t) channel(dst, sh);
        const int32_t sf = gfx3d_weigh(product, s, (int32_t) blend_factor(src_factor, src, prefog, dst, constant, sh));
        const int32_t df = gfx3d_weigh(product, d, (int32_t) blend_factor(dst_factor, src, prefog, dst, constant, sh));
        int32_t       c;

        switch (op) {
            case GFX3D_BLEND_OP_SUBTRACT:
                c = sf - df;
                break;
            case GFX3D_BLEND_OP_REVERSE_SUBTRACT:
                c = df - sf;
                break;
            case GFX3D_BLEND_OP_MIN:
                c = (s < d) ? s : d;
                break;
            case GFX3D_BLEND_OP_MAX:
                c = (s > d) ? s : d;
                break;
            case GFX3D_BLEND_OP_ADD_SIGNED: /* the source a two's complement byte */
                c = d + ((s ^ 0x80) - 0x80);
                break;
            case GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED:
                c = d - ((s ^ 0x80) - 0x80);
                break;
            default:
                c = sf + df;
                break;
        }
        c = wrap ? (c & 0xff) : ((c < 0) ? 0 : ((c > 255) ? 255 : c));
        out |= (uint32_t) c << sh;
    }
    return out;
}

static uint32_t
dest_alpha(gfx3d_dest_alpha_t mode, uint32_t src, uint32_t dst)
{
    switch (mode) {
        case GFX3D_DEST_ALPHA_ZERO:
            return 0;
        case GFX3D_DEST_ALPHA_ONE:
            return 0xff;
        case GFX3D_DEST_ALPHA_INV_SRC:
            return 0xff - src;
        case GFX3D_DEST_ALPHA_DST:
            return dst;
        case GFX3D_DEST_ALPHA_INV_DST:
            return 0xff - dst;
        case GFX3D_DEST_ALPHA_ADD:
            return ((src + dst) > 0xff) ? 0xff : (src + dst);
        default:
            return src;
    }
}

/* The colour at pixel (x, y) dithered to the destination's precision, as the state's dither says. */
static uint32_t
dither_color(const gfx3d_state_t *st, uint32_t color, int x, int y)
{
    return gfx3d_dithered_color(st->color_format, st->dither, st->dither_matrix, st->dither_red_max, color, x, y);
}

/* The colour at a pixel of row y as span_diffuse dithers it, by the errors in carry from the pixel before, which it
   leaves there for the next. */
static uint32_t
diffuse_color(const gfx3d_state_t *st, gfx3d_dither_carry_t *carry, uint32_t color, int y)
{
    return gfx3d_diffused_color(st->color_format, st->span_diffuse_row_reset, st->dither_red_max, carry, color, y);
}

/* The packed bits of the colour channels two colours hold alike, in a format. */
static uint32_t
equal_channels(gfx3d_format_t format, uint32_t a, uint32_t b)
{
    uint32_t bits = 0;

    for (unsigned int sh = 0; sh < 24; sh += 8)
        if (channel(a, sh) == channel(b, sh))
            bits |= gfx3d_pack_color(format, 0xffu << sh);
    return bits;
}

/* The destination a blend reads with the dither taken back, as dither_subtract says: each colour channel of b bits
   under 8, 0 aside, raised by 2^(8-b) * (8 - t) / 16 rounded down, plus one, held to 255. */
static uint32_t
subtract_dither(const gfx3d_state_t *st, uint32_t argb, int x, int y)
{
    const int    t = (int) gfx3d_dither_threshold(st, x, y);
    unsigned int bits[3];

    if (!gfx3d_dither_bits(st->color_format, &bits[0], &bits[1], &bits[2]))
        return argb;
    for (unsigned int i = 0; i < 3; i++) {
        const unsigned int sh = 16 - 8 * i;
        const int          c  = (int) channel(argb, sh);
        int                v;

        if (!c || (bits[i] >= 8))
            continue;
        v    = c + 1 + ((((1 << (8 - bits[i])) * (8 - t)) + 128) >> 4) - 8; /* 128 / 16 is 8: the shift rounds down */
        argb = (argb & ~(0xffu << sh)) | ((uint32_t) ((v > 255) ? 255 : v) << sh);
    }
    return argb;
}

/* The texel's alpha under the mask the nearest texel's low alpha bit makes; 0 when no pixel is drawn. */
static int
mask_texel_alpha(gfx3d_texel_alpha_mask_t mask, uint32_t nearest, uint32_t diffuse, uint32_t *texel)
{
    const int set = ((nearest >> 24) & ((mask == GFX3D_TEXEL_ALPHA_MSB) ? 0x80 : 1)) != 0;
    uint32_t  a   = diffuse >> 24;

    if ((mask == GFX3D_TEXEL_ALPHA_CUT) && !set)
        return 0;
    if ((mask == GFX3D_TEXEL_ALPHA_EDGE) && set)
        a = 0xff;
    else if ((mask == GFX3D_TEXEL_ALPHA_MSB) && !set)
        a = 0;
    *texel = (*texel & 0xffffff) | (a << 24);
    return 1;
}

const uint8_t gfx3d_w_sixteenths[8] = { 0, 2, 5, 7, 9, 11, 13, 14 };

/* -log2 of w as GFX3D_LOD_TRIANGLE_W takes it: w's exponent, and a 16th by the top 3 bits of its mantissa; 0 of a w
   that is not positive and finite. */
static float
w_lod(float w)
{
    int e;
    int j;

    if (!(w > 0.0f) || !isfinite(w))
        return 0.0f;
    j = (int) ((frexpf(w, &e) * 2.0f - 1.0f) * 8.0f);
    return (float) (1 - e) - (float) gfx3d_w_sixteenths[j] / 16.0f;
}

/* log2 of the texel footprint of one pixel, from the screen-space derivatives of a texture's coordinates s and t,
   normalized; and into a, when it is not NULL and the texture samples anisotropically (gfx3d_texture_anisotropic),
   its anisotropic footprint. */
static float
footprint_lod(const gfx3d_texture_t *tex, float dsdx, float dtdx, float dsdy, float dtdy, gfx3d_aniso_t *a)
{
    const float tw     = (float) (1u << tex->log2_width);
    const float th     = (float) (1u << tex->log2_height);
    const float rho[2] = { (dsdx * tw) * (dsdx * tw) + (dtdx * th) * (dtdx * th), (dsdy * tw) * (dsdy * tw) + (dtdy * th) * (dtdy * th) };

    if (a && gfx3d_texture_anisotropic(tex)) {
        const float d[2][2] = {
            { dsdx, dtdx },
            { dsdy, dtdy }
        };

        gfx3d_aniso_of(tex, d, rho, a);
    }
    return gfx3d_footprint_lod((rho[1] > rho[0]) ? rho[1] : rho[0]);
}

/* log2 of the texel footprint of one pixel, from the screen-space derivatives of a stage's coordinates, or as the
   texture's rule says; its anisotropic footprint into a as footprint_lod gives it. */
static float
texture_lod(const gfx3d_state_t *st, const gfx3d_texture_t *tex, const gfx3d_coord_t *p, const gfx3d_coord_t *dx,
            const gfx3d_coord_t *dy, float s, float t, gfx3d_aniso_t *a)
{
    if (tex->lod_rule == GFX3D_LOD_TRIANGLE_W)
        return tex->lod + w_lod(p->w);
    if (st->perspective && (p->w != 0.0f)) {
        const float iw = 1.0f / p->w;

        return footprint_lod(tex, (dx->s - s * dx->w) * iw, (dx->t - t * dx->w) * iw, (dy->s - s * dy->w) * iw,
                             (dy->t - t * dy->w) * iw, a);
    }
    return footprint_lod(tex, dx->s, dx->t, dy->s, dy->t, a);
}

static inline uint32_t
attr_color(const gfx3d_attr_t *c)
{
    return ((uint32_t) clamp255(c->a) << 24) | ((uint32_t) clamp255(c->r) << 16) | ((uint32_t) clamp255(c->g) << 8)
        | (uint32_t) clamp255(c->b);
}

/* What a stage's texel does to its pixel: a key of the texel's or the texel alpha mask drops it, or it is drawn. */
typedef enum sampled_t {
    SAMPLED_KEYED,
    SAMPLED_MASKED,
    SAMPLED
} sampled_t;

/* Whether stage i's texel alpha takes the texel alpha mask. */
static inline int
masks_alpha(const gfx3d_state_t *st, unsigned int i)
{
    return (i == 0) && (st->texel_alpha_mask != GFX3D_TEXEL_ALPHA_OFF);
}

/* Stage i's texel into a pixel's inputs, at a level of detail of the whole level and fraction given, lod before its
   bias and bounds: under the texel alpha mask, which reads the alpha of masked_by, and diffuse_texel. */
static sampled_t
stage_texel(const gfx3d_state_t *st, unsigned int i, uint32_t texel, uint32_t masked_by, unsigned int level,
            unsigned int fraction, float lod, gfx3d_inputs_t *in)
{
    if (masks_alpha(st, i) && !mask_texel_alpha(st->texel_alpha_mask, masked_by, in->iterated, &texel))
        return SAMPLED_MASKED;
    if ((i == 0) && st->diffuse_texel)
        texel = (texel & 0xff000000) | (in->iterated & 0xffffff);
    in->texel[i]    = texel;
    in->level[i]    = level;
    in->fraction[i] = fraction;
    in->lod[i]      = lod;
    return SAMPLED;
}

/* Moves a stage's coordinates (s, t) by the bump map's texel at the pixel, as gfx3d_bump_t says; returns the texel. */
static uint32_t
bump_coords(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_attr_t *p, const gfx3d_attr_t *dx,
            const gfx3d_attr_t *dy, float *s, float *t)
{
    const gfx3d_bump_t    *b     = &st->bump;
    const gfx3d_texture_t *map   = &b->map;
    const gfx3d_coord_t   *c     = &p->tex[b->coord];
    float                  ms    = c->s;
    float                  mt    = c->t;
    int                    keyed = 0;
    float                  lod;
    uint32_t               texel;
    float                  du;
    float                  dv;

    if (st->perspective && (c->w != 0.0f)) {
        ms /= c->w;
        mt /= c->w;
    }
    lod   = gfx3d_stage_needs_lod(map) ? texture_lod(st, map, c, &dx->tex[b->coord], &dy->tex[b->coord], ms, mt, NULL) : 0.0f;
    texel = gfx3d_sample_texture(map->memory ? map->memory : mem, map, ms, mt, lod, &keyed);
    du    = ((float) ((texel >> 16) & 0xff) - 128.0f) / 128.0f;
    dv    = ((float) ((texel >> 8) & 0xff) - 128.0f) / 128.0f;
    *s += b->matrix[0][0] * du + b->matrix[0][1] * dv;
    *t += b->matrix[1][0] * du + b->matrix[1][1] * dv;
    return texel;
}

/* A texel's channels, alpha included, times l [3]: each product rounded down and held to 0 to 255. */
static uint32_t
luminance_texel(uint32_t texel, float l)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8) {
        const float v = floorf((float) ((texel >> sh) & 0xff) * l);

        out |= ((v >= 255.0f) ? 255u : ((v > 0.0f) ? (uint32_t) v : 0u)) << sh;
    }
    return out;
}

/* Stage i's texel of the texture tex at (s, t), a level of detail and the pixel's anisotropic footprint a (NULL: none),
   taken times a bump's luminance (NULL: none), into a pixel's inputs, of the level of detail it sampled at. */
static sampled_t
sample_at(const gfx3d_memory_t *mem, const gfx3d_state_t *st, unsigned int i, const gfx3d_texture_t *tex, float s, float t,
          float lod, const gfx3d_aniso_t *a, const float *luminance, gfx3d_inputs_t *in)
{
    const gfx3d_memory_t *tmem  = tex->memory ? tex->memory : mem;
    int                   keyed = 0;
    float                 at    = lod;
    uint32_t              texel = a ? gfx3d_sample_aniso(tmem, tex, s, t, lod, a, &at, &keyed) : gfx3d_sample_texture(tmem, tex, s, t, lod, &keyed);
    unsigned int          level;
    unsigned int          fraction;

    if (keyed)
        return SAMPLED_KEYED;
    if (luminance)
        texel = luminance_texel(texel, *luminance);
    gfx3d_texture_detail(tex, at, &level, &fraction);
    return stage_texel(st, i, texel, masks_alpha(st, i) ? gfx3d_nearest_texel(tmem, tex, s, t, at) : 0, level, fraction,
                       gfx3d_calculated_lod(tex, at), in);
}

/* A cube map's faces as a direction (x, y, z) picks them: sc, tc and ma, a component each with its sign, and the
   face's coordinates (sc / ma + 1) / 2 and (tc / ma + 1) / 2 [1]. */
static const struct {
    uint8_t s, t, m;
    int8_t  s_sign, t_sign, m_sign;
} cube_axes[GFX3D_CUBE_FACES] = {
    { 2, 1, 0, -1, -1, 1  }, /* +X: -z, -y */
    { 2, 1, 0, 1,  -1, -1 }, /* -X: z, -y */
    { 0, 2, 1, 1,  1,  1  }, /* +Y: x, z */
    { 0, 2, 1, 1,  -1, -1 }, /* -Y: x, -z */
    { 0, 1, 2, 1,  -1, 1  }, /* +Z: x, -y */
    { 0, 1, 2, -1, -1, -1 }, /* -Z: -x, -y */
};

/* The face of a cube map a direction picks: its largest component's, x before y before z on a tie [2], the negative
   face for a component below 0. */
static unsigned int
cube_face(const float d[3])
{
    const float ax = fabsf(d[0]);
    const float ay = fabsf(d[1]);
    const float az = fabsf(d[2]);

    if ((ax >= ay) && (ax >= az))
        return d[0] < 0.0f;
    if (ay >= az)
        return 2 + (d[1] < 0.0f);
    return 4 + (d[2] < 0.0f);
}

/* Stage i's texel of a cube map: the face its direction picks (gfx3d_cube_face), at the face's coordinates, and the
   level of detail of their derivatives in its texels, from the direction's by the quotient rule. */
static sampled_t
sample_cube(const gfx3d_memory_t *mem, const gfx3d_state_t *st, unsigned int i, const gfx3d_attr_t *p, const gfx3d_attr_t *dx,
            const gfx3d_attr_t *dy, gfx3d_inputs_t *in)
{
    const gfx3d_texture_t *tex     = &st->texture[i];
    const float            d[3]    = { p->tex[i].s, p->tex[i].t, p->tex[i].w };
    const float            g[2][3] = {
        { dx->tex[i].s, dx->tex[i].t, dx->tex[i].w },
        { dy->tex[i].s, dy->tex[i].t, dy->tex[i].w }
    };
    unsigned int    f     = cube_face(d);
    float           ma    = (float) cube_axes[f].m_sign * d[cube_axes[f].m];
    float           sc    = (float) cube_axes[f].s_sign * d[cube_axes[f].s];
    float           tc    = (float) cube_axes[f].t_sign * d[cube_axes[f].t];
    float           lod   = 0.0f;
    float           ds[2] = { 0.0f, 0.0f };
    float           dt[2] = { 0.0f, 0.0f };
    gfx3d_texture_t face;

    if (!(ma > 0.0f) || !isfinite(ma) || isnan(sc) || isnan(tc)) { /* no direction: face 0's centre */
        f  = 0;
        ma = 1.0f;
        sc = 0.0f;
        tc = 0.0f;
    }
    gfx3d_cube_face(tex, f, &face);
    if (gfx3d_stage_derives_lod(st, i)) {
        for (int k = 0; k < 2; k++) {
            const float dsc = (float) cube_axes[f].s_sign * g[k][cube_axes[f].s];
            const float dtc = (float) cube_axes[f].t_sign * g[k][cube_axes[f].t];
            const float dma = (float) cube_axes[f].m_sign * g[k][cube_axes[f].m];

            ds[k] = 0.5f * (dsc * ma - sc * dma) / (ma * ma);
            dt[k] = 0.5f * (dtc * ma - tc * dma) / (ma * ma);
        }
        lod = footprint_lod(&face, ds[0], dt[0], ds[1], dt[1], NULL);
    }
    return sample_at(mem, st, i, &face, 0.5f * (sc / ma + 1.0f), 0.5f * (tc / ma + 1.0f), lod, NULL, NULL, in);
}

/* gfx3d_sample_stage, saying what the texel does to its pixel. */
static sampled_t
sample_stage(const gfx3d_memory_t *mem, const gfx3d_state_t *st, unsigned int i, const gfx3d_attr_t *p,
             const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_inputs_t *in)
{
    const gfx3d_texture_t *tex    = &st->texture[i];
    const gfx3d_coord_t   *c      = &p->tex[i];
    const int              bumped = gfx3d_bumps(st) && (st->bump.target == i); /* samples once */
    gfx3d_aniso_t          a      = { 1, 0.0f, 0.0f, 0.0f };
    float                  s      = c->s;
    float                  t      = c->t;
    float                  lod;
    float                  lum;

    if (tex->cube)
        return sample_cube(mem, st, i, p, dx, dy, in);
    if (st->perspective && (c->w != 0.0f)) {
        s /= c->w;
        t /= c->w;
    }
    lod = gfx3d_stage_derives_lod(st, i) ? texture_lod(st, tex, c, &dx->tex[i], &dy->tex[i], s, t, bumped ? NULL : &a) : 0.0f;
    if (!bumped)
        return sample_at(mem, st, i, tex, s, t, lod, &a, NULL, in);
    /* L' [3], of the map texel's blue */
    lum = (float) (bump_coords(mem, st, p, dx, dy, &s, &t) & 0xff) / 255.0f * st->bump.lum_scale + st->bump.lum_offset;
    return sample_at(mem, st, i, tex, s, t, lod, &a, st->bump.luminance ? &lum : NULL, in);
}

int
gfx3d_sample_stage(const gfx3d_memory_t *mem, const gfx3d_state_t *st, unsigned int i, const gfx3d_attr_t *p,
                   const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_inputs_t *in)
{
    return sample_stage(mem, st, i, p, dx, dy, in) == SAMPLED;
}

/* The first stage of a span's pixel, its coordinates and their derivatives the span's sums at it, as
   gfx3d_sample_stage samples a triangle's; span_mask_filtered masks by the filtered texel. */
static sampled_t
sample_span_stage(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_fixed_span_t *q, gfx3d_inputs_t *in)
{
    const gfx3d_texture_t    *tex       = &st->texture[0];
    const gfx3d_fixed_coord_t c         = { q->s.at, q->t.at, q->s.step, q->t.step, q->sy.at, q->ty.at };
    const int                 nearest   = masks_alpha(st, 0) && !st->span_mask_filtered;
    uint32_t                  masked_by = 0;
    uint32_t                  texel;
    unsigned int              level;
    unsigned int              fraction;
    int                       keyed = 0;

    texel = gfx3d_sample_fixed(tex->memory ? tex->memory : mem, tex, &c, &keyed, nearest ? &masked_by : NULL, &level, &fraction);
    if (keyed)
        return SAMPLED_KEYED;
    return stage_texel(st, 0, texel, nearest ? masked_by : texel, level, fraction, (float) level + (float) fraction / 256.0f,
                       in); /* a fixed span's level of detail, as it sampled */
}

/* The iterated depth in 16 bits, as far beyond them as it lies. */
static uint32_t
depth16(float z)
{
    return (z > 0.0f) ? ((z < 256.0f) ? (uint32_t) ((double) z * 65535.0) : 0xffffff) : 0;
}

static uint32_t
apply_specular(uint32_t color, const gfx3d_attr_t *c)
{
    return (color & 0xff000000) | (min_u32(channel(color, 16) + (uint32_t) clamp255(c->sr), 255) << 16)
        | (min_u32(channel(color, 8) + (uint32_t) clamp255(c->sg), 255) << 8) | min_u32(channel(color, 0) + (uint32_t) clamp255(c->sb), 255);
}

/* Whether the combiner, not the register combiner, makes a pixel's colour. */
static inline int
uses_combiner(int flat, const gfx3d_state_t *st)
{
    return flat || !st->register_combine;
}

/* The colour a pixel's inputs make: through the register combiner, or through the combiner's first stages texture
   stages and its colour unit; flat, never the register combiner. */
static inline uint32_t
combine_inputs(int flat, const gfx3d_state_t *st, const gfx3d_combiner_t *combiner, unsigned int stages,
               const gfx3d_inputs_t *in, const gfx3d_attr_t *c)
{
    if (!uses_combiner(flat, st))
        return gfx3d_register_combine_pixel(&st->register_combiner, in, apply_specular(0, c));
    return gfx3d_combine_pixel(combiner, stages, in);
}

/* A colour after the state's colour operation. */
static uint32_t
color_op(gfx3d_color_op_t op, uint32_t color)
{
    switch (op) {
        case GFX3D_COLOR_INVERT:
            return ~color;
        case GFX3D_COLOR_INVERT_ALPHA:
            return color ^ 0xff000000u;
        case GFX3D_COLOR_OPAQUE:
            return color | 0xff000000u;
        default:
            return color;
    }
}

static uint32_t
alpha_test_value(gfx3d_alpha_input_t input, uint32_t color, uint32_t texel_alpha, uint32_t diffuse_alpha)
{
    switch (input) {
        case GFX3D_ALPHA_TEXEL:
            return texel_alpha;
        case GFX3D_ALPHA_DIFFUSE:
            return diffuse_alpha;
        default:
            return color >> 24;
    }
}

/* A span's pixels decided once for all of them: flat, its memories are not paged, its buffers are stored in rows or
   tiles, unswapped, and the combiner or a texture function makes its colour, as most draws are; else the pixels take
   the paths that look at each of those, a pixel of buffer b at addr. A constant at every call, so each takes its own
   copy of the code. */
static inline uint32_t
read_pixel(int flat, const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, uint32_t addr, unsigned int bytes)
{
    return flat ? gfx3d_read_flat(mem, addr, bytes) : gfx3d_read_swapped(mem, addr, bytes, b->byte_xor);
}

static inline void
write_pixel(int flat, const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, uint32_t addr, unsigned int bytes,
            uint32_t value, uint32_t mask)
{
    if (flat)
        gfx3d_write_flat(mem, addr, bytes, value, mask);
    else
        gfx3d_write_swapped(mem, addr, bytes, value, mask, b->byte_xor);
}

static inline uint32_t
pixel_address(int flat, const gfx3d_buffer_t *b, int x, int y, unsigned int bytes)
{
    return flat ? gfx3d_address_rows(b, x, y, bytes) : gfx3d_address(b, x, y, bytes);
}

/* A destination pixel as stored. */
static inline uint32_t
dest_pixel(int flat, const gfx3d_memory_t *mem, const gfx3d_state_t *st, int x, int y)
{
    const unsigned int cbpp = gfx3d_bytes_per_pixel(st->color_format);

    return read_pixel(flat, gfx3d_buffer_memory(mem, &st->color_buffer), &st->color_buffer,
                      pixel_address(flat, &st->color_buffer, x, y, cbpp), cbpp);
}

/* Blends and writes a pixel's colour; returns the alpha it leaves in the destination. prefog is the colour before the
   fog, and planes the destination alpha of the depth word under alpha_in_depth. With fixed, a span's pixel, which
   span_diffuse dithers by carry and span_keep_equal keeps channels of; its colour is reduced, carrying the diffusion on,
   even where the constant colour is written in its place. */
__attribute__((always_inline)) static inline uint32_t
write_color(int flat, int fixed, const gfx3d_memory_t *mem, const gfx3d_state_t *st, int x, int y, uint32_t color, uint32_t prefog,
            uint32_t planes, gfx3d_dither_carry_t *carry)
{
    const gfx3d_memory_t *cmem  = gfx3d_buffer_memory(mem, &st->color_buffer);
    const unsigned int    cbpp  = gfx3d_bytes_per_pixel(st->color_format);
    const uint32_t        caddr = pixel_address(flat, &st->color_buffer, x, y, cbpp);
    const int             dest  = st->dest_alpha != GFX3D_DEST_ALPHA_RESULT;
    const int             keeps = fixed && st->span_keep_equal;
    const int             rop_d = gfx3d_rop_operands(st->rop) & GFX3D_ROP_D;
    const uint32_t        src_a = color >> 24;
    uint32_t              old   = 0;
    uint32_t              dst   = 0;
    uint32_t              kept  = 0;
    uint32_t              left;
    uint32_t              out;

    if (cbpp == 0)
        return src_a;
    if (st->color_constant && !fixed) {
        write_pixel(flat, cmem, &st->color_buffer, caddr, cbpp, st->constant_color, st->color_write_mask);
        return src_a;
    }
    if (st->blend || dest || keeps || rop_d) {
        old = read_pixel(flat, cmem, &st->color_buffer, caddr, cbpp);
        dst = gfx3d_unpack_color(st->color_format, old, NULL);
        if (st->dest_zero_extend)
            dst &= gfx3d_zero_extend_mask(st->color_format);
        if (st->alpha_in_depth)
            dst = (dst & 0xffffff) | (planes << 24);
        if (st->dither_subtract)
            dst = subtract_dither(st, dst, x, y);
    }
    if (st->blend && (st->blend_arithmetic == GFX3D_BLEND_SUM_ONCE) && (st->blend_op == GFX3D_BLEND_OP_ADD))
        color = gfx3d_blend_sum_once(st->blend_src, st->blend_dst, st->blend_wrap, color, prefog, dst, st->blend_color);
    else if (st->blend)
        color = gfx3d_blend_color(st->blend_src, st->blend_dst, st->blend_op, st->blend_product, st->blend_wrap, color, prefog,
                                  dst, st->blend_color);
    if (dest)
        color = (color & 0xffffff) | (dest_alpha(st->dest_alpha, src_a, dst >> 24) << 24);
    if (keeps)
        kept = equal_channels(st->color_format, color, gfx3d_unpack_color(st->color_format, old, NULL));
    left = color >> 24;
    if (fixed && st->span_diffuse)
        color = diffuse_color(st, carry, color, y);
    else if (st->dither != GFX3D_DITHER_NONE)
        color = dither_color(st, color, x, y);
    else {
        if (fixed)
            carry->valid = 0;
        if (st->round)
            color = gfx3d_add_step_fraction(st->color_format, color, 8); /* half a step: truncation rounds */
    }
    if (st->color_constant) { /* a span's */
        write_pixel(flat, cmem, &st->color_buffer, caddr, cbpp, st->constant_color, st->color_write_mask);
        return src_a;
    }
    out = gfx3d_pack_color(st->color_format, color);
    if (st->rop != GFX3D_ROP_SRCCOPY)
        out = gfx3d_rop3(st->rop, 0, out, old);
    write_pixel(flat, cmem, &st->color_buffer, caddr, cbpp, (out & ~kept) | (old & kept), st->color_write_mask);
    return left;
}

/* The slope term of a draw's depth bias, in the depth's stored units (gfx3d_state_t's depth_slope_bias), from its
   depth planes along a row and down a column, or depth_slope in their place: held within twice the range, so the sum
   it joins converts as C defines; 0 for a NaN, and for a depth from w. */
static double
depth_slope(const gfx3d_state_t *st, const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, uint32_t zmax)
{
    const double range = 2.0 * zmax;
    double       s;

    if ((st->depth_slope_bias == 0.0f) || (st->depth_source != GFX3D_DEPTH_Z))
        return 0.0;
    s = (st->depth_slope != 0.0f) ? fabs((double) st->depth_slope) : fmax(fabs((double) dx->z), fabs((double) dy->z));
    s *= (double) st->depth_slope_bias * zmax;
    return (s > range) ? range : ((s < -range) ? -range : ((s == s) ? s : 0.0));
}

/* A pixel's depth as stored, as the state's depth source and bias say: its z of 0 to 1 over the depth's range with the
   slope term, rounded down, or as a float (gfx3d_depth_float_t), or its w as the 3dfx Voodoo's W buffer, a float or a
   fixed-point W buffer stores it; the bias added, held to the range. */
static uint32_t
pixel_depth(const gfx3d_state_t *st, float zc, float w, uint32_t zmax, double slope)
{
    int64_t d;
    double  z;

    switch (st->depth_source) {
        case GFX3D_DEPTH_W_FLOAT16:
            d = gfx3d_w_float16(w);
            break;
        case GFX3D_DEPTH_W_FLOAT:
            d = st->depth_float.exponent_bits ? gfx3d_w_float_in(w, &st->depth_float) : gfx3d_w_float(w, st->depth_bits);
            break;
        case GFX3D_DEPTH_Z_FLOAT:
            d = gfx3d_float_depth(zc, gfx3d_depth_float_of(st));
            break;
        case GFX3D_DEPTH_W_FIXED:
            d = gfx3d_w_fixed(gfx3d_w_unit(w), zmax);
            break;
        default:
            z = (double) zc * zmax + slope;
            d = (int64_t) z;
            d -= z < (double) d; /* a sum a slope took below 0, which the conversion rounded up */
            break;
    }
    d += st->depth_bias;
    return (d < 0) ? 0 : ((d > (int64_t) zmax) ? zmax : (uint32_t) d);
}

/* The fog of fog_table at x of 0 to 1: a pixel's depth, or its W under GFX3D_FOG_TABLE_W_UNIT. */
static uint32_t
table_fog(const gfx3d_state_t *st, float x)
{
    const uint32_t q = (uint32_t) ((double) x * (255.0 * 256.0));
    const uint32_t i = q >> 8;
    const uint32_t t = q & 0xff;

    return (st->fog_table[i] * (256 - t) + st->fog_table[(i < 255) ? (i + 1) : 255] * t) >> 8;
}

/* The fog of fog_table and fog_table_delta at a W, as GFX3D_FOG_TABLE_W says. */
static uint32_t
w_table_fog(const gfx3d_state_t *st, float w)
{
    const uint32_t d   = gfx3d_w_float16(w);
    const uint32_t i   = d >> 10;
    const uint32_t fog = st->fog_table[i] + ((st->fog_table_delta[i] * ((d >> 2) & 0xff)) >> 10);

    return (fog > 255) ? 255 : fog;
}

/* A pixel's fog, 0 to 255: its interpolated fog, or the state's table's at its depth zc or W. */
static uint32_t
pixel_fog(const gfx3d_state_t *st, float fog, float zc, float w)
{
    switch (st->fog_from_table) {
        case GFX3D_FOG_TABLE_DEPTH:
            return table_fog(st, zc);
        case GFX3D_FOG_TABLE_W:
            return w_table_fog(st, w);
        case GFX3D_FOG_TABLE_W_UNIT:
            return table_fog(st, gfx3d_w_unit(w));
        default:
            return (uint32_t) clamp255(fog * 255.0f);
    }
}

static uint32_t
stencil_op(gfx3d_stencil_op_t op, uint32_t s, uint32_t ref)
{
    switch (op) {
        case GFX3D_STENCIL_ZERO:
            return 0;
        case GFX3D_STENCIL_REPLACE:
            return ref;
        case GFX3D_STENCIL_INCR_SAT:
            return (s < 255) ? (s + 1) : 255;
        case GFX3D_STENCIL_DECR_SAT:
            return s ? (s - 1) : 0;
        case GFX3D_STENCIL_INVERT:
            return s ^ 0xff;
        case GFX3D_STENCIL_INCR_WRAP:
            return (s + 1) & 0xff;
        case GFX3D_STENCIL_DECR_WRAP:
            return (s - 1) & 0xff;
        default:
            return s;
    }
}

/* A span's sum read by its rule. */
static inline uint32_t
fixed_value(const gfx3d_fixed_rule_t *rule, int64_t sum)
{
    return gfx3d_fixed_value(rule, sum);
}

/* A span's colour at a pixel, as ARGB8888: each channel its sum read by span_color, held to 255. */
static inline uint32_t
fixed_color(const gfx3d_state_t *st, const gfx3d_fixed_span_t *q)
{
    return (min_u32(fixed_value(&st->span_color, q->a.at), 255) << 24) | (min_u32(fixed_value(&st->span_color, q->r.at), 255) << 16)
        | (min_u32(fixed_value(&st->span_color, q->g.at), 255) << 8) | min_u32(fixed_value(&st->span_color, q->b.at), 255);
}

/* A sum moved on k pixels. */
static inline void
fixed_skip(gfx3d_fixed_t *f, int64_t k)
{
    f->at += k * f->step + (k * (k - 1) / 2) * f->step2;
    f->step += k * f->step2;
}

/* A span's sums moved on k pixels. */
static inline void
span_skip(gfx3d_fixed_span_t *q, int64_t k)
{
    fixed_skip(&q->r, k);
    fixed_skip(&q->g, k);
    fixed_skip(&q->b, k);
    fixed_skip(&q->a, k);
    fixed_skip(&q->z, k);
    fixed_skip(&q->s, k);
    fixed_skip(&q->t, k);
    fixed_skip(&q->sy, k);
    fixed_skip(&q->ty, k);
}

/* A colour's alpha weighed by n sixteenths of a pixel a smoothed primitive holds, rounded. */
static inline uint32_t
covered_alpha(uint32_t color, unsigned int n)
{
    return (color & 0xffffff) | ((((color >> 24) * n + 8) >> 4) << 24);
}

/* Counts a pixel a test dropped: in that test's counter by, or in depth where the depth or the stencil test failed
   (depth_passed 0), which counts before the tests after it. */
static inline void
count_drop(gfx3d_counters_t *n, int depth_passed, uint64_t *by)
{
    (*(depth_passed ? by : &n->depth))++;
}

/* gfx3d_shade_span's pixels, flat as read_pixel has it, or with fixed those of a span of gfx3d_draw_fixed_spans, its
   sums at span->x: one pipeline from the pixel's inputs on, inlined at each call, a copy for each flat, fixed and
   count. With count it adds what the tests did with the pixels to counts, as gfx3d_counters_t counts them; without,
   it counts nothing and costs nothing for it. */
__attribute__((always_inline)) static inline void
shade_pixels(int flat, int fixed, int count, const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1,
             const gfx3d_attr_t *start, const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, const gfx3d_fixed_span_t *span,
             gfx3d_dither_carry_t *carry, const uint8_t *coverage, gfx3d_counters_t *counts)
{
    const unsigned int    zbytes = gfx3d_depth_bytes(st);
    const uint32_t        zmax   = (st->depth_bits >= 32) ? 0xffffffff : ((1u << st->depth_bits) - 1);
    const unsigned int    zshift = st->depth_shift;
    const gfx3d_memory_t *zmem   = gfx3d_buffer_memory(mem, &st->depth_buffer);
    const int             xs     = (x0 > st->clip_left) ? x0 : st->clip_left;
    const int             xe     = (x1 < st->clip_right) ? x1 : st->clip_right;
    const unsigned int    floats = gfx3d_attr_floats(st);
    const double          slope  = fixed ? 0.0 : depth_slope(st, dx, dy, zmax);
    gfx3d_combiner_t      combiner;
    int                   keyed;
    gfx3d_attr_t          p;
    gfx3d_fixed_span_t    q;
    gfx3d_counters_t      n; /* with count: the drops; passed apart, kept in a register */
    unsigned int          passed = 0;

    if ((y < st->clip_top) || (y >= st->clip_bottom) || (xs >= xe))
        return;
    if (count) {
        memset(&n, 0, sizeof(n));
        n.walked = (uint64_t) (xe - xs);
    }
    gfx3d_combiner_of(st, &combiner);
    keyed = uses_combiner(flat, st) && gfx3d_combiner_keyed(&combiner);

    if (fixed) { /* p unread: no float coordinates, specular or register combiner */
        memset(&p, 0, sizeof(p));
        q = *span;
        span_skip(&q, xs - span->x);
    } else {
        p = *start;
        if (xs != x0)
            attr_step(&p, dx, (float) (xs - x0), floats);
    }

    for (int x = xs; x < xe; x++, fixed ? span_skip(&q, 1) : attr_step(&p, dx, 1.0f, floats)) {
        const uint32_t      zaddr       = pixel_address(flat, &st->depth_buffer, x, y, zbytes);
        const float         zc          = fixed ? 0.0f : ((p.z > 0.0f) ? ((p.z < 1.0f) ? p.z : 1.0f) : 0.0f); /* NaN is 0 */
        const uint32_t      z           = fixed ? min_u32(fixed_value(&st->span_depth, q.z.at), zmax) : pixel_depth(st, zc, p.w, zmax, slope);
        const gfx3d_attr_t *c           = (fixed || st->gouraud) ? &p : start;
        uint32_t            color       = fixed ? fixed_color(st, &q) : attr_color(c);
        const uint32_t      diffuse_a   = color >> 24;
        uint32_t            texel_alpha = 0xff;
        gfx3d_inputs_t      in;
        unsigned int        stage;
        uint32_t            cell    = 0;
        int                 z_pass  = 1;
        int                 s_pass  = 1;
        uint32_t            stencil = 0;
        uint32_t            tested;
        uint32_t            prefog;
        sampled_t           sampled = SAMPLED;
        int                 key;

        if (st->stipple && !((st->stipple_pattern[y & 31] >> (31 - (x & 31))) & 1)) {
            if (count)
                n.stippled++;
            continue;
        }
        if (st->depth_test || st->stencil_test || st->alpha_in_depth)
            cell = read_pixel(flat, zmem, &st->depth_buffer, zaddr, zbytes);
        if (st->depth_test)
            z_pass = gfx3d_compare(st->depth_func, st->depth_test_constant ? st->depth_constant : z, (cell >> zshift) & zmax);
        if (st->stencil_test) {
            stencil = (cell >> st->stencil_shift) & 0xff;
            s_pass  = gfx3d_compare(st->stencil_func, st->stencil_ref & st->stencil_mask, stencil & st->stencil_mask);
        } else if (!z_pass) {
            if (count)
                n.depth++;
            continue;
        }
        memset(&in, 0, sizeof(in));
        in.iterated  = color;
        in.depth     = fixed ? z : depth16(p.z);
        in.fog       = fixed ? 0 : pixel_fog(st, p.fog, zc, p.w);
        in.fog_color = st->fog_color;
        for (stage = 0; (stage < st->textures) && (stage < GFX3D_MAX_TEXTURES); stage++)
            if ((sampled = (fixed ? sample_span_stage(mem, st, &q, &in) : sample_stage(mem, st, stage, &p, dx, dy, &in))) != SAMPLED)
                break;
        key = ((stage < st->textures) || !keyed) ? 0 : gfx3d_combine_drops(&combiner, stage, &in);
        if ((stage < st->textures) || key) {
            if (count)
                count_drop(&n, z_pass && s_pass,
                           key ? &n.combine_keyed[key - 1] : ((sampled == SAMPLED_MASKED) ? &n.texel_masked : &n.texel_keyed));
            continue;
        }
        if (st->textures)
            texel_alpha = in.texel[0] >> 24;
        color = combine_inputs(flat, st, &combiner, stage, &in, c);
        if (st->specular)
            color = apply_specular(color, c);
        tested = color;
        if (st->color_op != GFX3D_COLOR_AS_IS) {
            /* the alpha test sees the colour as fog leaves it without the operation */
            tested = st->fog ? gfx3d_fog_pixel(&combiner, &in, color) : color;
            color  = color_op(st->color_op, color);
        }
        prefog = color;
        if (st->fog)
            color = gfx3d_fog_pixel(&combiner, &in, color);
        if (st->color_op == GFX3D_COLOR_AS_IS)
            tested = color;
        if (coverage) {
            color  = covered_alpha(color, coverage[x - x0]);
            tested = covered_alpha(tested, coverage[x - x0]);
        }
        if (st->alpha_test && !gfx3d_compare(st->alpha_func, alpha_test_value(st->alpha_test_input, tested, texel_alpha, diffuse_a), st->alpha_ref)) {
            if (count)
                count_drop(&n, z_pass && s_pass, &n.alpha);
            continue;
        }
        if (st->stencil_test) {
            const gfx3d_stencil_op_t op = !s_pass ? st->stencil_fail : (z_pass ? st->stencil_pass : st->stencil_depth_fail);
            uint32_t                 s  = stencil_op(op, stencil, st->stencil_ref);

            s = (stencil & ~(uint32_t) st->stencil_write_mask) | (s & st->stencil_write_mask);
            if (s != stencil)
                write_pixel(flat, zmem, &st->depth_buffer, zaddr, zbytes, s << st->stencil_shift, 0xffu << st->stencil_shift);
            if (!s_pass || !z_pass) {
                if (count)
                    n.depth++;
                continue;
            }
        }
        if ((st->dest_key.mode != GFX3D_KEY_OFF) && gfx3d_color_key_matches(&st->dest_key, dest_pixel(flat, mem, st, x, y))) {
            if (count)
                n.dest_keyed++;
            continue;
        }
        if (count)
            passed++;
        if (st->alpha_in_depth) {
            const uint32_t alpha = write_color(flat, fixed, mem, st, x, y, color, prefog, cell & 0xff, carry);

            if (st->depth_write)
                write_pixel(flat, zmem, &st->depth_buffer, zaddr, zbytes, alpha << zshift, zmax << zshift);
            continue;
        }
        if (st->depth_write)
            write_pixel(flat, zmem, &st->depth_buffer, zaddr, zbytes, z << zshift, zmax << zshift);
        write_color(flat, fixed, mem, st, x, y, color, prefog, 0, carry);
    }
    if (count) {
        n.passed = passed;
        gfx3d_counters_take(counts, &n);
    }
}

/* The copies of shade_pixels, each a function of its own, so each keeps its registers as if alone; the _counted ones
   count to counts. */
__attribute__((noinline)) static void
shade_flat(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
           const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    shade_pixels(1, 0, 0, mem, st, y, x0, x1, start, dx, dy, NULL, NULL, NULL, NULL);
}

__attribute__((noinline)) static void
shade_flat_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
                   const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_counters_t *counts)
{
    shade_pixels(1, 0, 1, mem, st, y, x0, x1, start, dx, dy, NULL, NULL, NULL, counts);
}

__attribute__((noinline)) static void
shade_any(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
          const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    shade_pixels(0, 0, 0, mem, st, y, x0, x1, start, dx, dy, NULL, NULL, NULL, NULL);
}

__attribute__((noinline)) static void
shade_any_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
                  const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_counters_t *counts)
{
    shade_pixels(0, 0, 1, mem, st, y, x0, x1, start, dx, dy, NULL, NULL, NULL, counts);
}

__attribute__((noinline)) static void
shade_fixed_flat(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_fixed_span_t *span, int x0, int x1,
                 gfx3d_dither_carry_t *carry)
{
    shade_pixels(1, 1, 0, mem, st, span->y, x0, x1, NULL, NULL, NULL, span, carry, NULL, NULL);
}

__attribute__((noinline)) static void
shade_fixed_any(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_fixed_span_t *span, int x0, int x1,
                gfx3d_dither_carry_t *carry)
{
    shade_pixels(0, 1, 0, mem, st, span->y, x0, x1, NULL, NULL, NULL, span, carry, NULL, NULL);
}

/* The fixed spans' copy that counts, flat or not: counted spans are rare enough to share one. */
__attribute__((noinline)) static void
shade_fixed_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_fixed_span_t *span, int x0, int x1,
                    gfx3d_dither_carry_t *carry, gfx3d_counters_t *counts)
{
    shade_pixels(0, 1, 1, mem, st, span->y, x0, x1, NULL, NULL, NULL, span, carry, NULL, counts);
}

/* shade_pixels' copy of a smoothed primitive's pixels, the sixteenths of each that its shape holds in coverage from x0
   on; counted to counts, NULL counting none. */
__attribute__((noinline)) static void
shade_covered(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
              const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, const uint8_t *coverage, gfx3d_counters_t *counts)
{
    if (counts)
        shade_pixels(0, 0, 1, mem, st, y, x0, x1, start, dx, dy, NULL, NULL, coverage, counts);
    else
        shade_pixels(0, 0, 0, mem, st, y, x0, x1, start, dx, dy, NULL, NULL, coverage, NULL);
}

/* Whether the state's pixels take shade_pixels' flat copy. */
static int
shades_flat(const gfx3d_memory_t *mem, const gfx3d_state_t *st)
{
    return !mem->pages && !gfx3d_buffer_memory(mem, &st->color_buffer)->pages && !gfx3d_buffer_memory(mem, &st->depth_buffer)->pages
        && gfx3d_layout_rows(st->color_buffer.layout) && gfx3d_layout_rows(st->depth_buffer.layout) && !st->register_combine
        && !st->color_buffer.byte_xor && !st->depth_buffer.byte_xor;
}

/* gfx3d_shade_span, adding what the tests did with the pixels to counts; NULL counts none. */
static void
shade_span(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
           const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_counters_t *counts)
{
    const int flat = shades_flat(mem, st);

    if (counts && flat)
        shade_flat_counted(mem, st, y, x0, x1, start, dx, dy, counts);
    else if (counts)
        shade_any_counted(mem, st, y, x0, x1, start, dx, dy, counts);
    else if (flat)
        shade_flat(mem, st, y, x0, x1, start, dx, dy);
    else
        shade_any(mem, st, y, x0, x1, start, dx, dy);
}

void
gfx3d_shade_span(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
                 const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    shade_span(mem, st, y, x0, x1, start, dx, dy, NULL);
}

/* Where a draw of the state counts its pixels: to counts where it counts them (count_pixels), else nowhere (NULL). */
static inline gfx3d_counters_t *
counting(const gfx3d_state_t *st, gfx3d_counters_t *counts)
{
    return st->count_pixels ? counts : NULL;
}

/* Moves n, what a draw of the state counted, to *counters where the state counts its pixels (count_pixels); NULL
   counts none. */
static void
tally(const gfx3d_state_t *st, gfx3d_counters_t *counters, gfx3d_counters_t *n)
{
    if (counters && st->count_pixels)
        gfx3d_counters_take(counters, n);
}

static void
setup_plane(float a0, float a1, float a2, double x0, double y0, double ex1, double ey1, double ex2, double ey2,
            double inv_area, float *base, float *dx, float *dy)
{
    const double d1  = (double) a1 - a0;
    const double d2  = (double) a2 - a0;
    const double ddx = (d1 * ey2 - d2 * ey1) * inv_area;
    const double ddy = (d2 * ex1 - d1 * ex2) * inv_area;

    *dx   = (float) ddx;
    *dy   = (float) ddy;
    *base = (float) ((double) a0 - ddx * x0 - ddy * y0);
}

/* Slot i's coordinates of a vertex's attributes as their planes take them: with perspective, s and t times w, unless
   they are a cube map's direction. */
static inline gfx3d_coord_t
coord_taken(const gfx3d_state_t *st, const gfx3d_attr_t *a, unsigned int i)
{
    gfx3d_coord_t c = a->tex[i];

    if (st->perspective && !gfx3d_slot_cube(st, i)) {
        c.s *= c.w;
        c.t *= c.w;
    }
    return c;
}

/* A vertex's attributes as its planes take them: the coordinates of the slots read (bit i for slot i) as coord_taken
   takes them. */
static inline gfx3d_attr_t
prepare(const gfx3d_state_t *st, const gfx3d_attr_t *a, unsigned int slots)
{
    gfx3d_attr_t out = *a;

    for (unsigned int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if ((slots >> i) & 1)
            out.tex[i] = coord_taken(st, a, i);
    return out;
}

void
gfx3d_walk_triangle(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, int clip_top,
                    int clip_bottom, float pixel_center, gfx3d_span_t span, void *priv)
{
    const gfx3d_vertex_t *v[3] = { v0, v1, v2 };
    const gfx3d_vertex_t *tmp;
    const double          c = pixel_center;
    double                ytop;
    double                ymid;
    double                ybot;
    int                   y_first;
    int                   y_last;

    /* sort by y for edge walking */
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2 - i; j++)
            if (v[j + 1]->y < v[j]->y) {
                tmp      = v[j];
                v[j]     = v[j + 1];
                v[j + 1] = tmp;
            }
    ytop = v[0]->y;
    ymid = v[1]->y;
    ybot = v[2]->y;
    if (!(ybot > ytop) || !isfinite(ytop) || !isfinite(ybot))
        return;

    /* in int's range before converting, as for the edges below */
    y_first = (int) ceil(((ytop < -1e9) ? -1e9 : ((ytop > 1e9) ? 1e9 : ytop)) - c);
    y_last  = (int) ceil(((ybot < -1e9) ? -1e9 : ((ybot > 1e9) ? 1e9 : ybot)) - c) - 1;
    if (y_first < clip_top)
        y_first = clip_top;
    if (y_last > (clip_bottom - 1))
        y_last = clip_bottom - 1;

    for (int y = y_first; y <= y_last; y++) {
        const double sy = y + c;
        double       xl;
        double       xs;
        int          x0;
        int          x1;

        if ((sy < ytop) || (sy >= ybot))
            continue;
        /* long edge v0-v2, short edge v0-v1 above ymid, v1-v2 below */
        xl = v[0]->x + (v[2]->x - v[0]->x) * (sy - ytop) / (ybot - ytop);
        if (sy < ymid)
            xs = v[0]->x + (v[1]->x - v[0]->x) * (sy - ytop) / (ymid - ytop);
        else
            xs = v[1]->x + (v[2]->x - v[1]->x) * (sy - ymid) / (ybot - ymid);
        /* the converted edges in int's range: C leaves converting NaN or a larger value undefined */
        if (!isfinite(xl) || !isfinite(xs))
            continue;
        xl = (xl < -1e9) ? -1e9 : ((xl > 1e9) ? 1e9 : xl);
        xs = (xs < -1e9) ? -1e9 : ((xs > 1e9) ? 1e9 : xs);
        x0 = (int) ceil(((xl < xs) ? xl : xs) - c);
        x1 = (int) ceil(((xl < xs) ? xs : xl) - c);
        if (x0 < x1)
            span(priv, y, x0, x1);
    }
}

/* Takes x0 <= x < x1 out of the runs; returns how many are left. */
static unsigned int
cut_run(gfx3d_clip_run_t *runs, unsigned int n, int x0, int x1)
{
    gfx3d_clip_run_t kept[2 * GFX3D_MAX_CLIP_RECTS];
    unsigned int     k = 0;

    for (unsigned int i = 0; i < n; i++) {
        if ((x1 <= runs[i].x0) || (x0 >= runs[i].x1)) {
            kept[k++] = runs[i];
            continue;
        }
        if (runs[i].x0 < x0) {
            kept[k]      = runs[i];
            kept[k++].x1 = x0;
        }
        if (x1 < runs[i].x1) {
            kept[k]      = runs[i];
            kept[k++].x0 = x1;
        }
    }
    memcpy(runs, kept, k * sizeof(gfx3d_clip_run_t));
    return k;
}

unsigned int
gfx3d_clip_runs(const gfx3d_clip_rect_t *rects, unsigned int count, int y, int x0, int x1,
                gfx3d_clip_run_t runs[2 * GFX3D_MAX_CLIP_RECTS])
{
    unsigned int n         = 0;
    int          including = 0;

    if (count > GFX3D_MAX_CLIP_RECTS)
        count = GFX3D_MAX_CLIP_RECTS;
    /* the including rectangles' parts of the row, merged */
    for (unsigned int i = 0; i < count; i++) {
        const gfx3d_clip_rect_t *r = &rects[i];
        gfx3d_clip_run_t         in;
        unsigned int             at;

        if (r->exclude)
            continue;
        including = 1;
        in.x0     = (r->left > x0) ? r->left : x0;
        in.x1     = (r->right < x1) ? r->right : x1;
        if ((y < r->top) || (y >= r->bottom) || (in.x0 >= in.x1))
            continue;
        for (at = 0; (at < n) && (runs[at].x0 <= in.x0); at++)
            ;
        memmove(&runs[at + 1], &runs[at], (n - at) * sizeof(gfx3d_clip_run_t));
        runs[at] = in;
        n++;
    }
    if (!including) {
        runs[0].x0 = x0;
        runs[0].x1 = x1;
        n          = 1;
    }
    for (unsigned int i = 1; i < n;) {
        if (runs[i].x0 > runs[i - 1].x1) {
            i++;
            continue;
        }
        runs[i - 1].x1 = (runs[i].x1 > runs[i - 1].x1) ? runs[i].x1 : runs[i - 1].x1;
        memmove(&runs[i], &runs[i + 1], (--n - i) * sizeof(gfx3d_clip_run_t));
    }

    /* less the excluding rectangles' */
    for (unsigned int i = 0; i < count; i++) {
        const gfx3d_clip_rect_t *r = &rects[i];

        if (r->exclude && (y >= r->top) && (y < r->bottom))
            n = cut_run(runs, n, r->left, r->right);
    }
    return n;
}

/* Pixels of a buffer from x on, up to x_end, that lie in one page of the memory: 0 when the first is outside the
   memory or across pages. *delta is where the page has them less where an unpaged memory would. */
static int
paged_run(const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, int x, int x_end, int y, unsigned int bytes,
          int64_t *delta)
{
    const uint32_t addr = gfx3d_address(b, x, y, bytes);
    uint64_t       want = (uint64_t) (x_end - x) * bytes;

    if (addr >= mem->size)
        return 0;
    if (want > (mem->size - addr))
        want = mem->size - addr;
    *delta = (int64_t) gfx3d_memory_at(mem, addr) - (int64_t) addr;
    return (int) (gfx3d_memory_run(mem, addr, (uint32_t) want) / bytes);
}

/* A row of a paged memory through the compiled span its span memory holds, a run in one page of each buffer at a
   time, the attributes stepped across runs a pixel at a time as gfx3d_shade_span steps them; a pixel the runs
   cannot take goes to the interpreter. The span the draw calls for a paged memory. */
static void
paged_span(const gfx3d_span_memory_t *at, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
           const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    const gfx3d_memory_t *mem    = &at->mem;
    const unsigned int    cbytes = gfx3d_bytes_per_pixel(st->color_format);
    const unsigned int    zbytes = gfx3d_depth_bytes(st);
    const int             depth  = st->depth_test || st->depth_write;
    const int             xs     = (x0 > st->clip_left) ? x0 : st->clip_left;
    const int             xe     = (x1 < st->clip_right) ? x1 : st->clip_right;
    const unsigned int    floats = gfx3d_attr_floats(st);
    gfx3d_span_memory_t   span   = *at;
    gfx3d_attr_t          p      = *start;

    if ((y < st->clip_top) || (y >= st->clip_bottom) || (xs >= xe))
        return;
    if (xs != x0)
        attr_step(&p, dx, (float) (xs - x0), floats);
    for (int x = xs, n; x < xe; x += n) {
        n = paged_run(mem, &st->color_buffer, x, xe, y, cbytes, &span.color_delta);
        if (depth && n) {
            const int nz = paged_run(mem, &st->depth_buffer, x, xe, y, zbytes, &span.depth_delta);

            n = (nz < n) ? nz : n;
        }
        if (n)
            span.paged(&span, st, y, x, x + n, &p, dx, dy);
        else {
            n = 1;
            gfx3d_shade_span(mem, st, y, x, x + 1, &p, dx, dy);
        }
        for (int i = 0; i < n; i++)
            attr_step(&p, dx, 1.0f, floats);
    }
}

/* Tells the buffers' memories of the bytes of pixels x0 <= x < x1 of row y. */
static void
report_row(const draw_t *d, int y, int x0, int x1)
{
    const gfx3d_state_t *st = d->state;
    const int            xs = (x0 > st->clip_left) ? x0 : st->clip_left;
    const int            xe = (x1 < st->clip_right) ? x1 : st->clip_right;

    if ((y < st->clip_top) || (y >= st->clip_bottom))
        return;
    gfx3d_row_written(gfx3d_buffer_memory(d->mem, &st->color_buffer), &st->color_buffer, y, xs, xe,
                      gfx3d_bytes_per_pixel(st->color_format));
    if (st->depth_write || st->stencil_test)
        gfx3d_row_written(gfx3d_buffer_memory(d->mem, &st->depth_buffer), &st->depth_buffer, y, xs, xe,
                          gfx3d_depth_bytes(st));
}

/* Shades pixels x0 <= x < x1 of row y, start holding the attributes at x_start. */
static void
shade_run(draw_t *d, int y, int x0, int x1, int x_start, const gfx3d_attr_t *start)
{
    const gfx3d_state_t *st = d->state;
    gfx3d_attr_t         at = *start;

    if (x0 != x_start)
        attr_step(&at, &d->planes.dx, (float) (x0 - x_start), d->floats);
    if (!d->compiled.fn) /* the span compilers leave a counted draw here */
        shade_span(d->mem, st, y, x0, x1, &at, &d->planes.dx, &d->planes.dy, counting(st, &d->counts));
    else if (!d->compiled.verify)
        d->compiled.fn(&d->span, st, y, x0, x1, &at, &d->planes.dx, &d->planes.dy);
    else
        gfx3d_jit_verify_row(d->compiled.fn, &d->span, st, y, x0, x1, &at, &d->planes.dx, &d->planes.dy);
    if (d->reports)
        report_row(d, y, x0, x1);
}

/* Whether a compiled span draws the state into a paged memory: its buffers stored in rows, and no stage sampling
   the memory drawn to, which the span would read unpaged. */
static int
paged_compiled(const gfx3d_state_t *st)
{
    if ((st->color_buffer.layout == GFX3D_LAYOUT_TILES) || ((st->depth_test || st->depth_write) && (st->depth_buffer.layout == GFX3D_LAYOUT_TILES)))
        return 0;
    for (unsigned int i = 0; i < gfx3d_stages_read(st); i++)
        if (!st->texture[i].memory)
            return 0;
    return 1;
}

/* Readies a draw of the state into the memory with the span compiled for it, NULL the interpreter. */
static void
draw_init(draw_t *d, const gfx3d_memory_t *mem, const gfx3d_state_t *st, float pixel_center, unsigned int row,
          unsigned int rows, const gfx3d_compiled_t *compiled)
{
    d->mem          = mem;
    d->state        = st;
    d->floats       = gfx3d_attr_floats(st);
    d->pixel_center = pixel_center;
    d->row          = row;
    d->rows         = rows;
    if (compiled && compiled->fn) {
        memset(&d->span, 0, sizeof(d->span));
        d->span.mem = *mem;
        d->compiled = *compiled;
        if (mem->pages) {
            d->span.paged  = compiled->fn;
            d->compiled.fn = paged_compiled(st) ? paged_span : NULL;
        }
    }
    d->reports = gfx3d_buffer_memory(mem, &st->color_buffer)->written || gfx3d_buffer_memory(mem, &st->depth_buffer)->written;
}

/* The pixels of x0 <= x < x1 of row y the clip rectangles let through. */
static unsigned int
count_runs(const gfx3d_state_t *st, int y, int x0, int x1)
{
    gfx3d_clip_run_t   runs[2 * GFX3D_MAX_CLIP_RECTS];
    const unsigned int n     = gfx3d_clip_runs(st->clip_rect, st->clip_rects, y, x0, x1, runs);
    unsigned int       count = 0;

    for (unsigned int i = 0; i < n; i++)
        count += (unsigned int) (runs[i].x1 - runs[i].x0);
    return count;
}

/* Whether the draw takes row y of a span, its columns x0 to x1 clipped to cx0 to cx1: some of them, a row of its own
   and one its colour buffer holds. */
static int
takes_row(const draw_t *d, int y, int x0, int x1, int *cx0, int *cx1)
{
    const gfx3d_state_t *st = d->state;

    *cx0 = (x0 > st->clip_left) ? x0 : st->clip_left;
    *cx1 = (x1 < st->clip_right) ? x1 : st->clip_right;
    return (*cx0 < *cx1) && ((((unsigned int) y >> st->color_buffer.log2_interleave) % d->rows) == d->row)
        && gfx3d_buffer_holds_row(&st->color_buffer, y);
}

/* Counts the pixels of a span the draw would cover, drawing none: the walk of a count, apart from draw_span so that
   neither branches on which it is. */
static void
count_span(void *priv, int y, int x0, int x1)
{
    draw_t              *d  = (draw_t *) priv;
    const gfx3d_state_t *st = d->state;
    int                  cx0;
    int                  cx1;

    if (takes_row(d, y, x0, x1, &cx0, &cx1))
        d->covered += st->clip_rects ? count_runs(st, y, cx0, cx1) : (unsigned int) (cx1 - cx0);
}

static void
draw_span(void *priv, int y, int x0, int x1)
{
    draw_t              *d  = (draw_t *) priv;
    const gfx3d_state_t *st = d->state;
    int                  cx0;
    int                  cx1;
    gfx3d_attr_t         start;
    gfx3d_clip_run_t     runs[2 * GFX3D_MAX_CLIP_RECTS];
    unsigned int         n;

    if (!takes_row(d, y, x0, x1, &cx0, &cx1))
        return;
    start = d->planes.base;
    attr_step(&start, &d->planes.dx, (float) x0 + d->pixel_center, d->floats);
    attr_step(&start, &d->planes.dy, (float) y + d->pixel_center, d->floats);
    if (!st->clip_rects) {
        d->covered += (unsigned int) (cx1 - cx0);
        shade_run(d, y, x0, x1, x0, &start);
        return;
    }
    n = gfx3d_clip_runs(st->clip_rect, st->clip_rects, y, cx0, cx1, runs);
    for (unsigned int i = 0; i < n; i++) {
        d->covered += (unsigned int) (runs[i].x1 - runs[i].x0);
        shade_run(d, y, runs[i].x0, runs[i].x1, x0, &start);
    }
}

/* The state a line draws with: st, or own, st without a slope term in its depth bias, which a line takes only from the
   depth_slope of a polygon it outlines (glPolygonOffset offsets polygons). */
static const gfx3d_state_t *
line_state(const gfx3d_state_t *st, gfx3d_state_t *own)
{
    if ((st->depth_slope_bias == 0.0f) || (st->depth_slope != 0.0f))
        return st;
    *own                  = *st;
    own->depth_slope_bias = 0.0f;
    return own;
}

/* The state a triangle of a first vertex v draws with: st, or own, st with the vertex's lod in its textures of
   GFX3D_LOD_TRIANGLE_W. */
static const gfx3d_state_t *
triangle_state(const gfx3d_state_t *st, const gfx3d_vertex_t *v, gfx3d_state_t *own)
{
    const gfx3d_state_t *drawn = st;

    for (unsigned int i = 0; i < gfx3d_stages_read(st); i++)
        if (st->texture[i].lod_rule == GFX3D_LOD_TRIANGLE_W) {
            if (drawn == st) {
                *own  = *st;
                drawn = own;
            }
            own->texture[i].lod = v->lod[i];
        }
    return drawn;
}

/* A pixel coordinate held to lo to hi; NaN is lo. */
static int
held_pixel(double p, int lo, int hi)
{
    return (p >= (double) hi) ? hi : ((p > (double) lo) ? (int) p : lo);
}

/* The runs of x0 <= x < x1 of row y the clip rectangles let through: the whole row without them. */
static unsigned int
clipped_runs(const gfx3d_state_t *st, int y, int x0, int x1, gfx3d_clip_run_t runs[2 * GFX3D_MAX_CLIP_RECTS])
{
    if (st->clip_rects)
        return gfx3d_clip_runs(st->clip_rect, st->clip_rects, y, x0, x1, runs);
    runs[0].x0 = x0;
    runs[0].x1 = x1;
    return 1;
}

/* ---- Smoothing (gfx3d_state_t's smooth) ---- */

/* Whether a stipple draws walked pixel i of a line; NULL draws every pixel. */
static int
stipple_draws(const gfx3d_line_stipple_t *stipple, uint32_t i)
{
    unsigned int position;
    unsigned int repeated;

    if (!stipple)
        return 1;
    position = stipple->position;
    repeated = stipple->repeated;
    gfx3d_line_place_advance(&position, &repeated, stipple->length, stipple->repeat, i);
    return (stipple->bits >> (position & 31)) & 1;
}

/* A smoothed primitive's shape: a triangle's corners and its edges from them, turned to a positive area, and whether
   each holds a sample point right on it; a line's first end at corner 0, its direction, length and half width, the
   share of its length along its major axis and its stipple, if any; a point's centre at corner 0 and its radius
   squared. */
typedef struct smooth_shape_t {
    gfx3d_smooth_t              kind;
    double                      ax[3], ay[3], ex[3], ey[3];
    int                         tie[3];
    double                      ux, uy, length, half, major;
    double                      r2;
    const gfx3d_line_stipple_t *stipple;
} smooth_shape_t;

/* Whether the shape holds the point (x, y). A sample on an edge goes to the triangle that walks the edge up, or
   rightwards along a row, as the two that share it walk it opposite ways. A stippled line holds the samples of the
   pieces its stipple draws, piece i those i to i + 1 major pixels along it from its first end, as the unsmoothed line
   draws walked pixel i. */
static int
smooth_holds(const smooth_shape_t *s, double x, double y)
{
    const double px = x - s->ax[0];
    const double py = y - s->ay[0];

    if (s->kind == GFX3D_SMOOTH_POINTS)
        return (px * px + py * py) < s->r2;
    if (s->kind == GFX3D_SMOOTH_LINES) {
        const double along  = px * s->ux + py * s->uy;
        const double across = py * s->ux - px * s->uy;

        return (along >= 0.0) && (along < s->length) && (across >= -s->half) && (across < s->half)
            && stipple_draws(s->stipple, (uint32_t) (along * s->major));
    }
    for (int k = 0; k < 3; k++) {
        const double e = s->ex[k] * (y - s->ay[k]) - s->ey[k] * (x - s->ax[k]);

        if (!((e > 0.0) || ((e == 0.0) && s->tie[k])))
            return 0;
    }
    return 1;
}

/* The sample points of pixel (x, y) the shape holds, 0 to 16: a 4 x 4 grid at the centres of the pixel's sixteenths,
   the pixel from half a pixel before its centre. */
static unsigned int
smooth_coverage(const smooth_shape_t *s, int x, int y, double pixel_center)
{
    const double left = (double) x + pixel_center - 0.5;
    const double top  = (double) y + pixel_center - 0.5;
    unsigned int n    = 0;

    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            n += (unsigned int) smooth_holds(s, left + 0.125 + 0.25 * i, top + 0.125 + 0.25 * j);
    return n;
}

/* Pixels x0 to x1 of row y, each holding coverage[x - x0] sixteenths, through the clip rectangles. */
static void
smooth_run(draw_t *d, int y, int x0, int x1, const uint8_t *coverage)
{
    const gfx3d_state_t *st = d->state;
    gfx3d_clip_run_t     runs[2 * GFX3D_MAX_CLIP_RECTS];
    const unsigned int   n     = clipped_runs(st, y, x0, x1, runs);
    gfx3d_attr_t         start = d->planes.base;

    attr_step(&start, &d->planes.dx, (float) x0 + d->pixel_center, d->floats);
    attr_step(&start, &d->planes.dy, (float) y + d->pixel_center, d->floats);
    for (unsigned int i = 0; i < n; i++) {
        gfx3d_attr_t at = start;

        if (runs[i].x0 != x0)
            attr_step(&at, &d->planes.dx, (float) (runs[i].x0 - x0), d->floats);
        d->covered += (unsigned int) (runs[i].x1 - runs[i].x0);
        shade_covered(d->mem, st, y, runs[i].x0, runs[i].x1, &at, &d->planes.dx, &d->planes.dy,
                      coverage + (runs[i].x0 - x0), counting(st, &d->counts));
        if (d->reports)
            report_row(d, y, runs[i].x0, runs[i].x1);
    }
}

/* Draws the pixels within x_lo to x_hi and y_lo to y_hi, the shape's bounds as coordinates, that hold any of its
   sample points, of the rows the draw takes. */
static void
draw_smoothed(draw_t *d, const smooth_shape_t *s, double x_lo, double y_lo, double x_hi, double y_hi)
{
    const gfx3d_state_t *st = d->state;
    const double         c  = d->pixel_center;
    const int            x0 = held_pixel(floor(x_lo - c + 0.5), st->clip_left, st->clip_right);
    const int            x1 = held_pixel(floor(x_hi - c + 0.5) + 1.0, st->clip_left, st->clip_right);
    const int            y0 = held_pixel(floor(y_lo - c + 0.5), st->clip_top, st->clip_bottom);
    const int            y1 = held_pixel(floor(y_hi - c + 0.5) + 1.0, st->clip_top, st->clip_bottom);
    uint8_t              coverage[64];

    for (int y = y0; y < y1; y++) {
        int cx0;
        int cx1;
        int from = 0;
        int run  = 0;

        if (!takes_row(d, y, x0, x1, &cx0, &cx1))
            continue;
        for (int x = cx0; x <= cx1; x++) {
            const unsigned int n = (x < cx1) ? smooth_coverage(s, x, y, c) : 0;

            if (n) {
                from            = run ? from : x;
                coverage[run++] = (uint8_t) n;
            }
            if (run && (!n || (run == (int) sizeof(coverage)))) {
                smooth_run(d, y, from, from + run, coverage);
                run = 0;
            }
        }
    }
}

/* A line smoothed: the rectangle of width, at least 1, along it from v0 to v1, its attributes from v0's to v1's along
   it, a flat colour v0's, under a stipple, if any, of row of rows; what its tests did with its pixels counted to counters (tally). */
static unsigned int
smooth_line(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
            float width, float pixel_center, const gfx3d_line_stipple_t *stipple, unsigned int row, unsigned int rows,
            gfx3d_counters_t *counters)
{
    const double       dx     = (double) v1->x - v0->x;
    const double       dy     = (double) v1->y - v0->y;
    const double       length = sqrt(dx * dx + dy * dy);
    const double       half   = ((width > 1.0f) ? (double) width : 1.0) * 0.5;
    const gfx3d_attr_t a0     = prepare(st, &v0->attr, gfx3d_slots_read(st));
    const gfx3d_attr_t a1     = prepare(st, &v1->attr, gfx3d_slots_read(st));
    gfx3d_state_t      own;
    smooth_shape_t     s;
    draw_t             d;

    if (!(length > 0.0) || !isfinite(length) || !isfinite(half))
        return 0;
    memset(&s, 0, sizeof(s));
    s.kind    = GFX3D_SMOOTH_LINES;
    s.ax[0]   = v0->x;
    s.ay[0]   = v0->y;
    s.ux      = dx / length;
    s.uy      = dy / length;
    s.length  = length;
    s.half    = half;
    s.major   = fmax(fabs(dx), fabs(dy)) / length;
    s.stipple = stipple;
    DRAW_CLEAR(&d);
#define SMOOTH_PLANE(f)                                                          \
    d.planes.dx.f   = (float) (((double) a1.f - a0.f) * dx / (length * length)); \
    d.planes.dy.f   = (float) (((double) a1.f - a0.f) * dy / (length * length)); \
    d.planes.base.f = (float) ((double) a0.f - ((double) a1.f - a0.f) * (dx * v0->x + dy * v0->y) / (length * length));
    GFX3D_ATTR_FIELDS(SMOOTH_PLANE)
#undef SMOOTH_PLANE
    if (!st->gouraud) {
#define FLAT(f)             \
    d.planes.base.f = a0.f; \
    d.planes.dx.f   = 0.0f; \
    d.planes.dy.f   = 0.0f;
        GFX3D_COLOR_FIELDS(FLAT)
#undef FLAT
    }
    draw_init(&d, mem, line_state(st, &own), pixel_center, row, rows, NULL);
    draw_smoothed(&d, &s, fmin(v0->x, v1->x) - half, fmin(v0->y, v1->y) - half, fmax(v0->x, v1->x) + half,
                  fmax(v0->y, v1->y) + half);
    tally(st, counters, &d.counts);
    return d.covered;
}

unsigned int
gfx3d_draw_smooth_point(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v, float size,
                        float pixel_center, gfx3d_counters_t *counters)
{
    const double   r = (size > 0.0f) ? (double) size * 0.5 : 0.0;
    gfx3d_state_t  own;
    smooth_shape_t s;
    draw_t         d;

    if (!(r > 0.0) || !isfinite(r))
        return 0;
    memset(&s, 0, sizeof(s));
    s.kind  = GFX3D_SMOOTH_POINTS;
    s.ax[0] = v->x;
    s.ay[0] = v->y;
    s.r2    = r * r;
    DRAW_CLEAR(&d);
    d.planes.base = prepare(st, &v->attr, gfx3d_slots_read(st));
    draw_init(&d, mem, triangle_state(st, v, &own), pixel_center, 0, 1, NULL);
    draw_smoothed(&d, &s, v->x - r, v->y - r, v->x + r, v->y + r);
    tally(st, counters, &d.counts);
    return d.covered;
}

/* A triangle smoothed: its planes in d. */
static void
smooth_triangle(draw_t *d, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, double area)
{
    const gfx3d_vertex_t *v[3] = { v0, (area > 0.0) ? v1 : v2, (area > 0.0) ? v2 : v1 };
    smooth_shape_t        s;

    memset(&s, 0, sizeof(s));
    s.kind = GFX3D_SMOOTH_POLYGONS;
    for (int k = 0; k < 3; k++) {
        s.ax[k]  = v[k]->x;
        s.ay[k]  = v[k]->y;
        s.ex[k]  = (double) v[(k + 1) % 3]->x - v[k]->x;
        s.ey[k]  = (double) v[(k + 1) % 3]->y - v[k]->y;
        s.tie[k] = (s.ey[k] < 0.0) || ((s.ey[k] == 0.0) && (s.ex[k] > 0.0));
    }
    draw_smoothed(d, &s, fmin(v0->x, fmin(v1->x, v2->x)), fmin(v0->y, fmin(v1->y, v2->y)), fmax(v0->x, fmax(v1->x, v2->x)),
                  fmax(v0->y, fmax(v1->y, v2->y)));
}

unsigned int
gfx3d_draw_triangle(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                    const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center)
{
    return gfx3d_draw_triangle_rows(mem, st, v0, v1, v2, pixel_center, 0, 1, NULL, NULL);
}

/* Whether a triangle has an area, as gfx3d_draw_triangle draws only one that has. */
static int
has_area(double area)
{
    return (area != 0.0) && isfinite(area);
}

float
gfx3d_depth_slope_of(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2)
{
    const double area = gfx3d_triangle_area(v0, v1, v2);
    float        base;
    float        dx;
    float        dy;

    if (!has_area(area))
        return 0.0f;
    setup_plane(v0->attr.z, v1->attr.z, v2->attr.z, v0->x, v0->y, (double) v1->x - v0->x, (double) v1->y - v0->y,
                (double) v2->x - v0->x, (double) v2->y - v0->y, 1.0 / area, &base, &dx, &dy);
    return fmaxf(fabsf(dx), fabsf(dy));
}

unsigned int
gfx3d_count_triangle(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                     const gfx3d_vertex_t *v2, float pixel_center)
{
    draw_t d;

    if (!has_area(gfx3d_triangle_area(v0, v1, v2)))
        return 0;
    DRAW_CLEAR(&d);
    d.state = st;
    d.rows  = 1;
    gfx3d_walk_triangle(v0, v1, v2, st->clip_top, st->clip_bottom, pixel_center, count_span, &d);
    return d.covered;
}

unsigned int
gfx3d_draw_triangle_rows(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                         const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center, unsigned int row,
                         unsigned int rows, const gfx3d_compiled_t *compiled, gfx3d_counters_t *counters)
{
    const double        ex1  = (double) v1->x - v0->x;
    const double        ey1  = (double) v1->y - v0->y;
    const double        ex2  = (double) v2->x - v0->x;
    const double        ey2  = (double) v2->y - v0->y;
    const double        area = gfx3d_triangle_area(v0, v1, v2);
    const gfx3d_attr_t *a0   = &v0->attr;
    const gfx3d_attr_t *a1   = &v1->attr;
    const gfx3d_attr_t *a2   = &v2->attr;
    gfx3d_state_t       own;
    draw_t              d;
    double              inv_area;
    unsigned int        slots;

    if (!has_area(area))
        return 0;
    inv_area = 1.0 / area;

    /* the planes from the vertices' attributes as prepare takes them, the attributes not copied whole: copies cost the
       small triangles more than their planes */
    slots = gfx3d_slots_read(st);
    DRAW_CLEAR(&d);
#define PLANE_OF(x0, x1, x2, f) setup_plane(x0, x1, x2, v0->x, v0->y, ex1, ey1, ex2, ey2, inv_area, &d.planes.base.f, &d.planes.dx.f, &d.planes.dy.f);
#define PLANE(f)                PLANE_OF(a0->f, a1->f, a2->f, f)
    GFX3D_SHARED_FIELDS(PLANE)
    for (unsigned int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if ((slots >> i) & 1) { /* the others stay 0 */
            const gfx3d_coord_t c0 = coord_taken(st, a0, i);
            const gfx3d_coord_t c1 = coord_taken(st, a1, i);
            const gfx3d_coord_t c2 = coord_taken(st, a2, i);

            PLANE_OF(c0.s, c1.s, c2.s, tex[i].s)
            PLANE_OF(c0.t, c1.t, c2.t, tex[i].t)
            PLANE_OF(c0.w, c1.w, c2.w, tex[i].w)
        }
    if (gfx3d_reads_w(st)) {
        PLANE(w)
    }
#undef PLANE
#undef PLANE_OF

    if (!st->gouraud) {
        /* flat shading takes the colour of the first vertex */
#define FLAT(f)              \
    d.planes.base.f = a0->f; \
    d.planes.dx.f   = 0.0f;  \
    d.planes.dy.f   = 0.0f;
        GFX3D_COLOR_FIELDS(FLAT)
#undef FLAT
    }

    draw_init(&d, mem, triangle_state(st, v0, &own), pixel_center, row, rows, compiled);
    if (st->smooth & GFX3D_SMOOTH_POLYGONS)
        smooth_triangle(&d, v0, v1, v2, area);
    else
        gfx3d_walk_triangle(v0, v1, v2, st->clip_top, st->clip_bottom, pixel_center, draw_span, &d);
    tally(st, counters, &d.counts);
    return d.covered;
}

/* Line coordinates are held within +-2^30 pixels. */
#define LINE_LIMIT (1 << 30)

/* A line's walk (gfx3d_draw_line): its major axis; where it starts on the major and the minor axis, and how far
   it runs on each, the major run not negative; the pixel centre; its first major pixel and the step towards its
   last, the major pixels from one to the other, and the lowest and highest it draws. */
typedef struct line_t {
    int     ymajor;
    double  ma;
    double  na;
    double  d_maj;
    double  d_min;
    double  center;
    int64_t m0;
    int     mstep;
    int64_t len;
    int64_t p_lo;
    int64_t p_hi;
} line_t;

/* Holds a pixel within +-LINE_LIMIT; NaN is pixel 0. */
static int64_t
line_held(double p)
{
    if (p >= (double) LINE_LIMIT)
        return LINE_LIMIT;
    if (p > -(double) LINE_LIMIT)
        return (int64_t) p;
    return (p < 0.0) ? -LINE_LIMIT : 0;
}

/* The pixel that holds coordinate u: the one whose half-open span, from half a pixel before its centre, holds u. */
static int64_t
line_pixel(double u, double center)
{
    return line_held(floor(u + 0.5 - center));
}

/* The minor pixel of major pixel p: the one that holds the line at p's centre, the lesser on a tie. The line lies
   n / d_maj past the lower edge of minor pixel 0, so it is the greatest q with q * d_maj < n; the products are
   exact for coordinates on a binary grid. */
static int64_t
line_minor(const line_t *ln, int64_t p)
{
    const double n = (ln->na + 0.5 - ln->center) * ln->d_maj + ((double) p + ln->center - ln->ma) * ln->d_min;
    double       q = floor(n / ln->d_maj);

    if (!(q > -(double) LINE_LIMIT) || (q >= (double) LINE_LIMIT))
        return line_held(q);
    while (q * ln->d_maj >= n)
        q -= 1.0;
    while ((q + 1.0) * ln->d_maj < n)
        q += 1.0;
    return (int64_t) q;
}

/* 0 when the line draws nothing: an end that is not finite, or one pixel without its last. */
static int
line_setup(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel, float pixel_center, line_t *ln)
{
    const double dx = (double) v1->x - v0->x;
    const double dy = (double) v1->y - v0->y;
    int64_t      m1;

    if (!isfinite(dx) || !isfinite(dy))
        return 0;
    ln->ymajor = fabs(dy) > fabs(dx);
    ln->center = pixel_center;
    ln->ma     = ln->ymajor ? v0->y : v0->x;
    ln->na     = ln->ymajor ? v0->x : v0->y;
    ln->d_maj  = ln->ymajor ? dy : dx;
    ln->d_min  = ln->ymajor ? dx : dy;
    ln->m0     = line_pixel(ln->ma, ln->center);
    m1         = line_pixel(ln->ymajor ? v1->y : v1->x, ln->center);
    if (ln->d_maj < 0.0) {
        ln->d_maj = -ln->d_maj;
        ln->d_min = -ln->d_min;
    } else if (ln->d_maj == 0.0)
        ln->d_maj = 1.0; /* a point, d_min 0 too */
    ln->mstep = (m1 >= ln->m0) ? 1 : -1;
    ln->len   = (m1 >= ln->m0) ? (m1 - ln->m0) : (ln->m0 - m1);
    if (!last_pixel) {
        if (m1 == ln->m0)
            return 0;
        m1 -= ln->mstep;
    }
    ln->p_lo = (ln->m0 < m1) ? ln->m0 : m1;
    ln->p_hi = (ln->m0 < m1) ? m1 : ln->m0;
    return 1;
}

int
gfx3d_line_bounds(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel, float pixel_center, int *x0,
                  int *y0, int *x1, int *y1)
{
    line_t  ln;
    int64_t n_lo;
    int64_t n_hi;

    if (!line_setup(v0, v1, last_pixel, pixel_center, &ln))
        return 0;
    n_lo = line_minor(&ln, ln.p_lo);
    n_hi = line_minor(&ln, ln.p_hi);
    if (n_lo > n_hi) {
        const int64_t t = n_lo;

        n_lo = n_hi;
        n_hi = t;
    }
    *x0 = (int) (ln.ymajor ? n_lo : ln.p_lo);
    *x1 = (int) (ln.ymajor ? n_hi : ln.p_hi);
    *y0 = (int) (ln.ymajor ? ln.p_lo : n_lo);
    *y1 = (int) (ln.ymajor ? ln.p_hi : n_hi);
    return 1;
}

/* Calls span for pixels x0 <= x < x1 of row y of a line inside the clip rows. */
static void
line_span(const gfx3d_state_t *st, int64_t y, int64_t x0, int64_t x1, gfx3d_span_t span, void *priv)
{
    if ((y >= st->clip_top) && (y < st->clip_bottom))
        span(priv, (int) y, (int) x0, (int) x1);
}

/* Calls span for the major pixels a to b of a line at minor pixel q that its stipple draws, walked from its first:
   a pixel a row, or runs of a row. */
static void
line_run(const gfx3d_state_t *st, const line_t *ln, const gfx3d_line_stipple_t *stipple, int64_t q, int64_t a,
         int64_t b, gfx3d_span_t span, void *priv)
{
    for (int64_t s = a, e; s <= b; s = e + 1) {
        const int drawn = stipple_draws(stipple, (uint32_t) ((s - ln->m0) * ln->mstep));

        e = stipple ? s : b;
        while (stipple && (e < b) && (stipple_draws(stipple, (uint32_t) ((e + 1 - ln->m0) * ln->mstep)) == drawn))
            e++;
        if (!drawn)
            continue;
        if (ln->ymajor)
            line_span(st, s, q, q + 1, span, priv);
        else
            line_span(st, q, s, e + 1, span, priv);
    }
}

/* Calls span for the pixels of a line inside the clip that its stipple draws: the major pixels inside it, then a
   pixel a row, or the runs of a row. */
static void
walk_line(const gfx3d_state_t *st, const line_t *ln, const gfx3d_line_stipple_t *stipple, gfx3d_span_t span,
          void *priv)
{
    int64_t              lo = ln->p_lo;
    int64_t              hi = ln->p_hi;

    if (ln->ymajor) {
        lo = (lo > st->clip_top) ? lo : st->clip_top;
        hi = (hi < (st->clip_bottom - 1)) ? hi : (st->clip_bottom - 1);
    } else {
        lo = (lo > st->clip_left) ? lo : st->clip_left;
        hi = (hi < (st->clip_right - 1)) ? hi : (st->clip_right - 1);
    }
    for (int64_t p = lo, end; p <= hi; p = end + 1) {
        const int64_t q = line_minor(ln, p);

        end = p;
        while (!ln->ymajor && (end < hi) && (line_minor(ln, end + 1) == q))
            end++;
        line_run(st, ln, stipple, q, p, end, span, priv);
    }
}

uint32_t
gfx3d_line_walked(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel, float pixel_center)
{
    line_t ln;

    return line_setup(v0, v1, last_pixel, pixel_center, &ln) ? (uint32_t) (ln.p_hi - ln.p_lo + 1) : 0;
}

/* The attribute planes of a line: along its major axis from v0's at the centre of its first pixel to v1's at the
   pixel that holds v1, flat across it; a flat colour is v0's. */
static void
line_planes(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const line_t *ln,
            float pixel_center, planes_t *planes)
{
    const gfx3d_attr_t a0    = prepare(st, &v0->attr, gfx3d_slots_read(st));
    const gfx3d_attr_t a1    = prepare(st, &v1->attr, gfx3d_slots_read(st));
    gfx3d_attr_t      *along = ln->ymajor ? &planes->dy : &planes->dx;
    const double       step  = ln->len ? ((double) ln->mstep / (double) ln->len) : 0.0;
    const double       first = (double) ln->m0 + pixel_center;

    memset(planes, 0, sizeof(*planes));
#define LINE_PLANE(f)                                         \
    along->f       = (float) (((double) a1.f - a0.f) * step); \
    planes->base.f = (float) ((double) a0.f - ((double) a1.f - a0.f) * step * first);
    GFX3D_ATTR_FIELDS(LINE_PLANE)
#undef LINE_PLANE
    if (!st->gouraud) {
        /* flat shading takes the colour of the first vertex */
#define FLAT(f)            \
    planes->base.f = a0.f; \
    planes->dx.f   = 0.0f; \
    planes->dy.f   = 0.0f;
        GFX3D_COLOR_FIELDS(FLAT)
#undef FLAT
    }
}

/* Shades pixels x0 <= x < x1 of row y through the clip rectangles, adding what the tests did with them to counts. */
static void
shade_clipped(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *at,
              const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_counters_t *counts)
{
    gfx3d_clip_run_t   runs[2 * GFX3D_MAX_CLIP_RECTS];
    const unsigned int n = clipped_runs(st, y, x0, x1, runs);

    for (unsigned int k = 0; k < n; k++)
        shade_span(mem, st, y, runs[k].x0, runs[k].x1, at, dx, dy, counts);
}

/* Whether a span state's texture samples from the spans' fixed-point coordinates: of a plain wrap, not a cube map. */
static int
span_texture(const gfx3d_texture_t *tex)
{
    return (tex->lod_rule == GFX3D_LOD_MAX_DERIVATIVE) && (tex->span_coord_shift >= 8) && (tex->span_coord_shift <= 32) && !tex->weight_bits
        && gfx3d_wrap_plain(tex->wrap_s) && gfx3d_wrap_plain(tex->wrap_t) && !tex->cube;
}

int
gfx3d_spans_drawn(const gfx3d_state_t *st)
{
    return st->span_color.bits && !st->specular && !st->register_combine && !st->stencil_test && !st->stipple && !st->fog_from_table
        && (!st->textures || ((st->textures == 1) && span_texture(&st->texture[0])));
}

unsigned int
gfx3d_draw_fixed_spans(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_fixed_span_t *spans, unsigned int count,
                       gfx3d_dither_carry_t *carry)
{
    return gfx3d_draw_fixed_spans_counted(mem, st, spans, count, carry, NULL);
}

unsigned int
gfx3d_draw_fixed_spans_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_fixed_span_t *spans,
                               unsigned int count, gfx3d_dither_carry_t *carry, gfx3d_counters_t *counters)
{
    const int            flat    = shades_flat(mem, st);
    unsigned int         covered = 0;
    gfx3d_counters_t     through = { 0 };
    gfx3d_dither_carry_t own;
    gfx3d_clip_run_t     runs[2 * GFX3D_MAX_CLIP_RECTS];

    if (!gfx3d_spans_drawn(st))
        return 0;
    if (!carry) {
        memset(&own, 0, sizeof(own));
        carry = &own;
    }
    for (unsigned int i = 0; i < count; i++) {
        const gfx3d_fixed_span_t *sp  = &spans[i];
        const int64_t             end = (int64_t) sp->x + sp->n;
        const int                 cx0 = (sp->x > st->clip_left) ? sp->x : st->clip_left;
        const int                 cx1 = (end < st->clip_right) ? (int) end : st->clip_right;
        unsigned int              n;

        if ((sp->n <= 0) || (cx0 >= cx1) || (sp->y < st->clip_top) || (sp->y >= st->clip_bottom)
            || !gfx3d_buffer_holds_row(&st->color_buffer, sp->y))
            continue;
        n = clipped_runs(st, sp->y, cx0, cx1, runs);
        for (unsigned int k = 0; k < n; k++) {
            covered += (unsigned int) (runs[k].x1 - runs[k].x0);
            if (st->count_pixels)
                shade_fixed_counted(mem, st, sp, runs[k].x0, runs[k].x1, carry, &through);
            else if (flat)
                shade_fixed_flat(mem, st, sp, runs[k].x0, runs[k].x1, carry);
            else
                shade_fixed_any(mem, st, sp, runs[k].x0, runs[k].x1, carry);
        }
    }
    tally(st, counters, &through);
    return covered;
}

/* A wide line's major pixels, clipped or not (gfx3d_draw_wide_line): the one at v0's end in first, and how many; a
   run down the axis takes them from first down. 0 when it has none. */
static uint32_t
wide_major(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, float pixel_center, int64_t *first)
{
    const double dx  = (double) v1->x - v0->x;
    const double dy  = (double) v1->y - v0->y;
    const int    xm  = fabs(dx) >= fabs(dy);
    const double run = xm ? dx : dy;
    const double ms  = (xm ? v0->x : v0->y) - pixel_center;
    const double me  = (xm ? v1->x : v1->y) - pixel_center;

    if (!isfinite(run) || (run == 0.0) || !isfinite(ms) || !isfinite(me))
        return 0;
    *first = line_held((run > 0.0) ? ceil(ms) : floor(ms));
    return (uint32_t) ((run > 0.0) ? (line_held(ceil(me)) - *first) : (*first - line_held(floor(me))));
}

uint32_t
gfx3d_wide_line_walked(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, float pixel_center)
{
    int64_t first;

    return wide_major(v0, v1, pixel_center, &first);
}

unsigned int
gfx3d_draw_wide_line(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                     const gfx3d_vertex_t *v1, float width, float pixel_center)
{
    return gfx3d_draw_stippled_wide_line(mem, st, v0, v1, width, pixel_center, NULL);
}

/* gfx3d_draw_stippled_wide_line of the state the line draws with (line_state); what its tests did with its pixels
   counted to counters (tally). */
static unsigned int
draw_wide_line(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
               float width, float pixel_center, const gfx3d_line_stipple_t *stipple, gfx3d_counters_t *counters)
{
    const double       dx    = (double) v1->x - v0->x;
    const double       dy    = (double) v1->y - v0->y;
    const int          xm    = fabs(dx) >= fabs(dy);
    const double       run   = xm ? dx : dy;
    const double       ms    = xm ? v0->x : v0->y;
    const double       me    = xm ? v1->x : v1->y;
    const double       ns    = xm ? v0->y : v0->x;
    const double       nrun  = xm ? dy : dx;
    const int          lo    = xm ? st->clip_left : st->clip_top;
    const int          hi    = xm ? st->clip_right : st->clip_bottom;
    const int          nlo   = xm ? st->clip_top : st->clip_left;
    const int          nhi   = xm ? st->clip_bottom : st->clip_right;
    const double       c     = pixel_center;
    const gfx3d_attr_t start = prepare(st, &v0->attr, gfx3d_slots_read(st));
    gfx3d_attr_t       delta = prepare(st, &v1->attr, gfx3d_slots_read(st));
    gfx3d_attr_t       along;
    gfx3d_attr_t       across;
    unsigned int       covered = 0;
    gfx3d_counters_t   through = { 0 };
    int                first;
    int                last;
    int64_t            m0 = 0; /* the major pixel at v0's end */

    if (!isfinite(run) || (run == 0.0) || (lo >= hi) || (nlo >= nhi) || !isfinite(ms) || !isfinite(me))
        return 0;
    if (stipple)
        wide_major(v0, v1, pixel_center, &m0);
    /* the end the line starts at taken, the other not, whichever way it runs */
    first = held_pixel((run > 0.0) ? ceil(fmin(ms, me) - c) : (floor(fmin(ms, me) - c) + 1.0), lo, hi);
    last  = held_pixel((run > 0.0) ? ceil(fmax(ms, me) - c) : (floor(fmax(ms, me) - c) + 1.0), lo, hi);
    memset(&across, 0, sizeof(across));
#define WIDE_DELTA(f) delta.f = delta.f - start.f;
    GFX3D_ATTR_FIELDS(WIDE_DELTA)
#undef WIDE_DELTA
#define WIDE_ALONG(f) along.f = delta.f * (float) (1.0 / run);
    GFX3D_ATTR_FIELDS(WIDE_ALONG)
#undef WIDE_ALONG
    for (int p = first; p < last; p++) {
        const double t  = ((double) p + c - ms) / run;
        const double m  = ns + t * nrun - c;
        const int    q0 = held_pixel(floor(m - width * 0.5) + 1.0, nlo, nhi);
        const int    q1 = held_pixel(floor(m + width * 0.5) + 1.0, nlo, nhi);
        gfx3d_attr_t at;

        if ((q0 >= q1) || !stipple_draws(stipple, (uint32_t) ((run > 0.0) ? (p - m0) : (m0 - p))))
            continue;
#define WIDE_AT(f) at.f = start.f + delta.f * (float) t;
        GFX3D_ATTR_FIELDS(WIDE_AT)
#undef WIDE_AT
        if (!xm) {
            if (gfx3d_buffer_holds_row(&st->color_buffer, p)) {
                covered += (unsigned int) (q1 - q0);
                shade_clipped(mem, st, p, q0, q1, &at, &across, &along, counting(st, &through));
            }
        } else
            for (int q = q0; q < q1; q++)
                if (gfx3d_buffer_holds_row(&st->color_buffer, q)) {
                    covered++;
                    shade_clipped(mem, st, q, p, p + 1, &at, &along, &across, counting(st, &through));
                }
    }
    tally(st, counters, &through);
    return covered;
}

unsigned int
gfx3d_draw_stippled_wide_line(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                              const gfx3d_vertex_t *v1, float width, float pixel_center,
                              const gfx3d_line_stipple_t *stipple)
{
    return gfx3d_draw_wide_line_counted(mem, st, v0, v1, width, pixel_center, stipple, NULL);
}

unsigned int
gfx3d_draw_wide_line_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                             const gfx3d_vertex_t *v1, float width, float pixel_center,
                             const gfx3d_line_stipple_t *stipple, gfx3d_counters_t *counters)
{
    gfx3d_state_t own;

    if (st->smooth & GFX3D_SMOOTH_LINES)
        return smooth_line(mem, st, v0, v1, width, pixel_center, stipple, 0, 1, counters);
    return draw_wide_line(mem, line_state(st, &own), v0, v1, width, pixel_center, stipple, counters);
}

unsigned int
gfx3d_draw_line(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                int last_pixel, float pixel_center)
{
    return gfx3d_draw_line_rows(mem, st, v0, v1, last_pixel, pixel_center, 0, 1, NULL, NULL, NULL);
}

unsigned int
gfx3d_draw_stippled_line(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                         const gfx3d_vertex_t *v1, int last_pixel, float pixel_center,
                         const gfx3d_line_stipple_t *stipple)
{
    return gfx3d_draw_line_rows(mem, st, v0, v1, last_pixel, pixel_center, 0, 1, NULL, stipple, NULL);
}

unsigned int
gfx3d_draw_line_rows(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                     const gfx3d_vertex_t *v1, int last_pixel, float pixel_center, unsigned int row, unsigned int rows,
                     const gfx3d_compiled_t *compiled, const gfx3d_line_stipple_t *stipple, gfx3d_counters_t *counters)
{
    line_t        ln;
    draw_t        d;
    gfx3d_state_t own;

    if (st->smooth & GFX3D_SMOOTH_LINES)
        return smooth_line(mem, st, v0, v1, 1.0f, pixel_center, stipple, row, rows, counters);
    if (!line_setup(v0, v1, last_pixel, pixel_center, &ln))
        return 0;
    DRAW_CLEAR(&d);
    line_planes(st, v0, v1, &ln, pixel_center, &d.planes);
    draw_init(&d, mem, line_state(st, &own), pixel_center, row, rows, compiled);
    walk_line(st, &ln, stipple, draw_span, &d);
    tally(st, counters, &d.counts);
    return d.covered;
}

int
gfx3d_line_runs(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
                float pixel_center, const gfx3d_line_stipple_t *stipple, gfx3d_attr_t planes[3], gfx3d_span_t span,
                void *priv)
{
    line_t   ln;
    planes_t p;

    if (!line_setup(v0, v1, last_pixel, pixel_center, &ln))
        return 0;
    line_planes(st, v0, v1, &ln, pixel_center, &p);
    planes[0] = p.base;
    planes[1] = p.dx;
    planes[2] = p.dy;
    walk_line(st, &ln, stipple, span, priv);
    return 1;
}

unsigned int
gfx3d_count_line(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
                 float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    line_t ln;
    draw_t d;

    if (!line_setup(v0, v1, last_pixel, pixel_center, &ln))
        return 0;
    DRAW_CLEAR(&d);
    d.state = st;
    d.rows  = 1;
    walk_line(st, &ln, stipple, count_span, &d);
    return d.covered;
}

/* Writes n pixels of value from p: the first, then what is written so far, doubled each time. */
static void
stamp_pixels(uint8_t *p, unsigned int bytes, size_t n, uint32_t value)
{
    const size_t len  = n * bytes;
    size_t       done = bytes;

    gfx3d_store_le(p, bytes, value);
    while (done < len) {
        const size_t chunk = (done < (len - done)) ? done : (len - done);

        memcpy(p + done, p, chunk);
        done += chunk;
    }
}

/* Stores count pixels from at on, those inside the memory, run by run within its pages, a pixel across a page's
   edge alone; a pixel at a time, its bytes at their addresses xor byte_xor, of a buffer that swaps them. */
static void
fill_run(const gfx3d_memory_t *mem, uint64_t at, unsigned int bytes, int count, uint32_t value, uint32_t byte_xor)
{
    uint64_t n = (at < mem->size) ? ((mem->size - at) / bytes) : 0;

    if (byte_xor) {
        for (; n && (count > 0); n--, count--, at += bytes)
            gfx3d_write_swapped(mem, (uint32_t) at, bytes, value, 0xffffffff, byte_xor);
        return;
    }
    n = (n < (uint64_t) count) ? n : (uint64_t) count;
    while (n) {
        uint64_t k = gfx3d_memory_run(mem, (uint32_t) at, (uint32_t) (n * bytes)) / bytes;

        if (k)
            stamp_pixels(gfx3d_memory_ptr(mem, (uint32_t) at), bytes, (size_t) k, value);
        else {
            gfx3d_write_mem(mem, (uint32_t) at, bytes, value, 0xffffffff);
            k = 1;
        }
        at += k * bytes;
        n -= k;
    }
}

void
gfx3d_fill_memory(const gfx3d_memory_t *mem, const gfx3d_fill_t *fill)
{
    const gfx3d_memory_t *fmem = gfx3d_buffer_memory(mem, &fill->buffer);

    for (int y = fill->top; y < fill->bottom; y++) {
        if (!gfx3d_buffer_holds_row(&fill->buffer, y))
            continue;
        for (int x = fill->left, n; x < fill->right; x += n) {
            n = gfx3d_run(&fill->buffer, x, fill->right, fill->bytes);
            fill_run(fmem, gfx3d_address(&fill->buffer, x, y, fill->bytes), fill->bytes, n, fill->value, fill->buffer.byte_xor);
        }
        gfx3d_row_written(fmem, &fill->buffer, y, fill->left, fill->right, fill->bytes);
    }
}
