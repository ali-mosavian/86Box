/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the 2D blitter's state, and the sampling
 *          its files share: memory reads, a source's steps, its texels
 *          converted, and its S and K. The helpers are static, compiled
 *          into each file that includes them as its own, so that each
 *          inlines them by its own measure.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_BLIT_INTERNAL_H
#define VIDEO_GFX3D_BLIT_INTERNAL_H

#include <stdint.h>
#include "gfx3d_internal.h"

/* How a blit's pixels are drawn: the generic path, or a specialisation of it that its predicate over the blit
   shows stores the same bytes. */
typedef enum path_t {
    PATH_GENERIC,
    PATH_FILL,     /* S fixed, every P storing a value whatever D holds: rows of a repeated stamp */
    PATH_COPY,     /* the raw texels along x, stored as they are: rows moved whole */
    PATH_KEY_COPY, /* the same through keys, each outcome storing the texel or nothing */
    PATH_MONO,     /* bits along x, each storing a value or nothing whatever D holds */
    PATH_STRETCH,  /* same-format texels at 16.16 steps along x, stored as they are: gfx3d_blit_stretch_row */
    PATH_LINE,     /* a line of fixed S, each P storing a value or nothing whatever D holds */
    PATH_BLEND,    /* nearest texels blended over D and stored as they come, through a source key at most */
    PATH_ROP,      /* the raw texels along x or a fixed S, every outcome working bit by bit on P, S and D */
    PATH_SELECTED, /* the generic path's, each pixel by its selected branch */
    PATH_STEPPED,  /* same-format nearest texels at steps along x that are not 16.16, stored as they are */
    PATH_PREDICT   /* Y8 from Y8 as MPEG motion compensation predicts a block: fixed weights, a residual, averaged */
} path_t;

/* A blit, with the sizes it draws with resolved. */
typedef struct blit_t {
    const gfx3d_blit_t       *op;
    const gfx3d_memory_t     *dst_mem;
    const gfx3d_memory_t     *src_mem;
    unsigned int              bytes;     /* of a destination pixel */
    unsigned int              src_bytes; /* of a surface's texel */
    uint64_t                  bit_pitch; /* between a mono source's rows */
    const gfx3d_yuv_matrix_t *yuv;       /* a surface's, resolved */
    int                       blends;    /* S blends with D */
    int                       weighs;    /* the blend's rgb combine changes the sample's colour */
    int                       plain;     /* a surface of steps not held, rounding down, K its raw texel */
    int                       wide;      /* at GFX3D_BLIT_RGB10 */
    int                       bits;      /* the blend weighs at its factor bits */
    /* BLEND: how the combines make the colour and the alpha (blend_mode_t), and whether the blend is S over D by
       the rest of its alpha or S alone, adding, clamped */
    int                       blend_rgb;
    int                       blend_alpha;
    int                       blend_over;
    int                       fast;      /* the fast paths, and walks that need no copy of the source, allowed */
    path_t                    path;
    /* FILL: what a P of clear bits [0] and of set bits [1] stores, a P's bits picking between them, and [2] the pixel
       a solid P, or a store that reads no P, stores everywhere; MONO: a clear and a set bit; LINE: each P of the pattern (line_index) */
    uint32_t     value[8];
    int          stores[8]; /* MONO, LINE: whether value[i] is stored; KEY_COPY: whether outcome[i] stores */
    unsigned int period;    /* FILL: pixels after which a row repeats */
    /* the selector: whether its rectangles' pixels take branches by it, and GFX3D_SELECT_MONO's memory and rows */
    int                   selects;
    const gfx3d_memory_t *sel_mem;
    uint64_t              sel_bit_pitch;
    /* I1 and I4: the bits of a destination pixel and of a surface's texel under a byte, its bytes 1; 0: whole bytes */
    unsigned int sub;
    unsigned int src_sub;
    uint32_t     ones; /* a destination pixel's bits */
    /* the boundary: whether its rectangles' pixels draw by it, its memory and rows */
    int                   bounds;
    const gfx3d_memory_t *bnd_mem;
    uint64_t              bnd_bit_pitch;
    int                   triples;      /* packed 24 bpp's bytes, of rectangles */
    int                   scaled;       /* a surface source sampled by gfx3d_blit_sample_scaled */
    int                   filtered_yuv; /* GFX3D_CONVERT_YUV_FILTERED of a 4:2:2 source */
    /* a YUYV or UYVY destination; colour samples packed as each pixel is drawn, by blit_packed_pixel; YUV_FILTERED's
       Y, U and V into 4:2:2 unconverted; to_yuv resolved */
    int                           pairs;
    int                           packs;
    int                           passes_yuv;
    const gfx3d_rgb_yuv_matrix_t *to_yuv;
    int                           lumas; /* a Y8 destination stores to_yuv's Y of a colour sample */
    int                           reduces; /* reduce is not all zero */
    int                           residual; /* a converting surface's residual, of rectangles */
    const gfx3d_memory_t         *res_mem;
    gfx3d_dither_carry_t         *carry;   /* the caller's, or own_carry */
    gfx3d_dither_carry_t          own_carry;
    gfx3d_rop_t                   rop; /* ROP: its outcomes and keys */
} blit_t;

/* A pixel's S and K, and whether its source lets it store; under a selector, its branch. Small, as a copy of a
   rectangle's holds one a pixel. */
typedef struct sample_t {
    uint32_t s;
    uint32_t k;
    uint32_t argb; /* blending: the colour S blends with, its alpha the source alpha */
    uint8_t  stores;
    uint8_t  branch;
    uint8_t  color; /* where the blit packs, SAMPLE_COLOR_ */
} sample_t;

#define SAMPLE_COLOR   1 /* S is a colour, ARGB8888 or into 4:2:2 Y, U and V, which the pixel packs as it is drawn */
#define SAMPLE_COLOR_K 2 /* and K is S, packed before the blend and the reduce */
#define SAMPLE_BLENDED 4 /* S is the blend's result, packed: the blend takes it as it is */
#define SAMPLE_COLOR_KR 8 /* K is the pixel as stored, S blended, reduced and packed */

/* Whether a pixel of bytes at addr lies in the memory, as it always does when addresses wrap. */
static int
inside(const gfx3d_memory_t *mem, int wrap, uint32_t addr, unsigned int bytes)
{
    return wrap ? (mem->size != 0) : ((addr < mem->size) && ((mem->size - addr) >= bytes));
}

/* The pixel of bytes at addr, each byte at its address xor byte_xor (gfx3d_buffer_t's); 0 outside the memory.
   Wrapping, each byte wraps on its own. */
static uint32_t
read_pixel(const gfx3d_memory_t *mem, int wrap, uint32_t byte_xor, uint32_t addr, unsigned int bytes)
{
    uint32_t v = 0;

    if (!wrap)
        return gfx3d_read_swapped(mem, addr, bytes, byte_xor);
    for (unsigned int i = 0; (i < bytes) && mem->size; i++)
        v |= (uint32_t) *gfx3d_memory_ptr(mem, ((addr + i) ^ byte_xor) % mem->size) << (8 * i);
    return v;
}

/* The byte along a row that holds its pixel u of bits under a byte, rounding down. */
static int
byte_column(int u, unsigned int bits)
{
    const int64_t at = (int64_t) u * bits;

    return (int) ((at - (at & 7)) / 8);
}

/* The lowest bit in its byte of pixel x of a surface of sub bits a pixel under a byte, as gfx3d_surface_t says. */
static inline unsigned int
sub_shift(const gfx3d_surface_t *sf, unsigned int sub, int x)
{
    const unsigned int at = ((unsigned int) x * sub) & 7;

    return sf->lsb_first ? at : (8 - sub - at);
}

/* The address of pixel (x, y) of a surface, bytes wide, or of the byte that holds one of sub bits under a byte. */
static inline uint32_t
place(const gfx3d_surface_t *sf, unsigned int bytes, unsigned int sub, int x, int y)
{
    return sub ? gfx3d_address(&sf->buffer, byte_column(x, sub), y, 1) : gfx3d_address(&sf->buffer, x, y, bytes);
}

/* The texel an axis places at distance i from the rectangle's edge when it is not held: its accumulator modulo 2^32;
   a copy's steps divide by nothing. */
static inline int
plain_texel(const gfx3d_step_t *s, int origin, uint32_t i)
{
    const uint32_t acc = s->phase + i * s->step;

    return (int) ((uint32_t) origin + ((s->denominator > 1) ? (acc / s->denominator) : acc));
}

/* A held axis's accumulator at distance i: its phase and step signed, in 64 bits. */
static int64_t
held_accumulated(const gfx3d_step_t *s, int64_t i)
{
    return (int64_t) (int32_t) s->phase + (int64_t) i * (int32_t) s->step;
}

/* acc / den rounded down, and what is left, 0 to den - 1. */
static int64_t
floor_quotient(int64_t acc, int64_t den, int64_t *left)
{
    const int64_t q = (acc >= 0) ? (acc / den) : -((den - 1 - acc) / den);

    *left = acc - q * den;
    return q;
}

/* The texel a held axis places at distance i, before it is held. */
static int64_t
held_place(const gfx3d_step_t *s, int origin, int64_t i)
{
    int64_t left;

    return (int64_t) origin + floor_quotient(held_accumulated(s, i), s->denominator ? s->denominator : 1, &left);
}

/* The texel a held axis reads at distance i, out of line, so the paths that look a row's texel up keep their code as
   small as an axis that is not held makes it. */
__attribute__((noinline)) static int
held_texel_at(const gfx3d_step_t *s, int origin, int64_t i)
{
    return gfx3d_step_hold(s, held_place(s, origin, i));
}

/* The texel an axis reads at distance i from the rectangle's edge, before it when i is negative: a held axis's
   accumulator goes back, one not held wraps modulo 2^32. */
static inline int
texel_at(const gfx3d_step_t *s, int origin, int64_t i)
{
    return s->clamp ? held_texel_at(s, origin, i) : plain_texel(s, origin, (uint32_t) i);
}

/* The texel a linear filter weighs in after texel t of an axis that is not held. */
static int
next_texel(const gfx3d_step_t *s, int t)
{
    return (t < s->limit) ? (t + 1) : t;
}

/* The texel a linear filter weighs in at distance i of a held axis: after the placed one, held. */
static int
held_next(const gfx3d_step_t *s, int origin, int64_t i)
{
    const int64_t t = held_place(s, origin, i);

    return gfx3d_step_hold(s, (t < s->limit) ? (t + 1) : t);
}

/* The weight of 256 a linear filter gives the next texel at distance i from the rectangle's edge, when the axis is
   not held and when it is. */
static inline uint32_t
plain_weight(const gfx3d_step_t *s, uint32_t i)
{
    const uint32_t den = s->denominator ? s->denominator : 1;

    return (uint32_t) (((uint64_t) ((s->phase + i * s->step) % den) << 8) / den);
}

static uint32_t
held_weight(const gfx3d_step_t *s, int64_t i)
{
    const uint32_t den = s->denominator ? s->denominator : 1;
    int64_t        left;

    floor_quotient(held_accumulated(s, i), den, &left);
    return (uint32_t) (((uint64_t) left << 8) / den);
}

static inline uint32_t
weight_at(const gfx3d_step_t *s, int64_t i)
{
    return s->clamp ? held_weight(s, i) : plain_weight(s, (uint32_t) i);
}

/* The texels an axis reads from distance i0 to i1, lo to hi; 0 when an accumulator that is not held wraps between,
   so that it may read any. */
static int
texel_range(const gfx3d_step_t *s, int origin, int64_t i0, int64_t i1, int *lo, int *hi)
{
    int t;

    if (!s->clamp
        && (((i0 < 0) && (((uint64_t) -i0 * s->step) > s->phase)) || (((uint64_t) s->phase + (uint64_t) i1 * s->step) > UINT32_MAX)))
        return 0;
    *lo = texel_at(s, origin, i0);
    *hi = texel_at(s, origin, i1);
    if (*lo > *hi) { /* a held axis stepping back */
        t   = *lo;
        *lo = *hi;
        *hi = t;
    }
    return 1;
}

/* clamp((start + slope_x * i + slope_y * j) >> 16, 0, 255), the sum in 64 bits wrapping. */
static uint32_t
iterated(int64_t start, int32_t slope_x, int32_t slope_y, uint32_t i, uint32_t j)
{
    /* unsigned, so the 64 bits wrap as defined; a negative sum is held at 0 */
    const uint64_t sum = (uint64_t) start + (uint64_t) (int64_t) slope_x * i + (uint64_t) (int64_t) slope_y * j;
    const uint64_t v   = (sum >> 63) ? 0 : (sum >> 16);

    return (uint32_t) ((v > 255) ? 255 : v);
}

/* The blend's iterated alpha, its sum in 64 bits wrapping, read by its rule and held to 255. */
static uint32_t
ruled(const gfx3d_blit_blend_t *bl, uint32_t i, uint32_t j)
{
    const uint64_t sum = (uint64_t) bl->alpha_start + (uint64_t) (int64_t) bl->alpha_slope_x * i + (uint64_t) (int64_t) bl->alpha_slope_y * j;
    const uint32_t v   = gfx3d_fixed_value(&bl->alpha_rule, (int64_t) sum);

    return (v > 255) ? 255 : v;
}

/* A colour's red, green and blue at RGB10, each widened with zero low bits. */
static uint32_t
rgb10_of(uint32_t argb)
{
    return (((argb >> 16) & 0xff) << 22) | (((argb >> 8) & 0xff) << 12) | ((argb & 0xff) << 2);
}

/* A pixel of a format at RGB10, its channels widened with zero low bits, those of 10 bits as they are. */
static uint32_t
widened(gfx3d_format_t format, uint32_t pixel)
{
    if (format == GFX3D_FMT_ARGB2101010)
        return pixel & 0x3fffffff;
    if (format == GFX3D_FMT_Y16) /* its top 10 bits on each channel */
        return ((pixel & 0xffff) >> 6) * 0x100401u;
    if (format == GFX3D_FMT_XRGB8888_LOW2) /* each channel's low two bits from the top byte below its top 8 */
        return rgb10_of(pixel) | ((pixel >> 8) & 0x00300000u) | ((pixel >> 16) & 0xc00u) | ((pixel >> 24) & 3u);
    return rgb10_of(gfx3d_unpack_color(format, pixel, NULL) & gfx3d_zero_extend_mask(format));
}

/* Half of a texel coordinate, rounding down: where a 4:2:0 texel's chroma lies. */
static int
half(int u)
{
    return (int) (((int64_t) u - (u & 1)) / 2);
}

/* S blended with D, both ARGB8888, as the blit's blend weighs them at 8 bits. */
static inline uint32_t
blit_blend(const gfx3d_blit_blend_t *bl, uint32_t s, uint32_t d)
{
    if ((bl->arithmetic == GFX3D_BLEND_SUM_ONCE) && (bl->op == GFX3D_BLEND_OP_ADD))
        return gfx3d_blend_sum_once(bl->src, bl->dst, bl->wrap, s, s, d, 0);
    return gfx3d_blend_color(bl->src, bl->dst, bl->op, GFX3D_PRODUCT_ROUND, bl->wrap, s, s, d, 0);
}

/* Whether a source's texels become colours: CHANNELS, and YUV_FILTERED, which is CHANNELS but of a 4:2:2 source. */
static int
converts(const gfx3d_blit_source_t *src)
{
    return src->convert != GFX3D_CONVERT_BYTES;
}

/* What a YUV texel's stored U and V take to lie about 128: under YUV_FILTERED with signed_chroma, their top bits
   flipped, a signed byte plus 128. */
static inline uint32_t
chroma_flip(const gfx3d_blit_source_t *src)
{
    return ((src->convert == GFX3D_CONVERT_YUV_FILTERED) && src->signed_chroma) ? 0x80 : 0;
}

/* Texel (u, v) of a surface as its conversion takes it, raw its bits: those, or under CHANNELS its colour; under
   YUV_FILTERED a YUYV, UYVY or AYUV8888 one's U and V read as signed_chroma says. */
static uint32_t
converted(const blit_t *b, int u, int v, uint32_t raw)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    const gfx3d_surface_t     *sf  = &src->surface;
    uint32_t                   pair;
    uint32_t                   uv;

    if (!converts(src))
        return raw;
    switch (sf->format) {
        case GFX3D_FMT_YUYV:
        case GFX3D_FMT_UYVY:
            /* both pixels of a pair take its chroma */
            pair = read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, gfx3d_address(&sf->buffer, (int) ((uint32_t) u & ~1u), v, 2), 2)
                | (read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, gfx3d_address(&sf->buffer, (int) ((uint32_t) u | 1u), v, 2), 2) << 16);
            uv = gfx3d_pair_chroma(sf->format, pair) ^ (chroma_flip(src) * 0x101);
            return gfx3d_yuv_argb(b->yuv, 0xff, gfx3d_pair_luma(sf->format, pair, (unsigned int) u & 1), uv & 0xff, uv >> 8);
        case GFX3D_FMT_AYUV8888: /* into a 4:2:2 destination its Y, U and V as they are */
            return b->passes_yuv ? raw
                                 : gfx3d_yuv_argb(b->yuv, raw >> 24, (raw >> 16) & 0xff, ((raw >> 8) & 0xff) ^ chroma_flip(src),
                                                  (raw & 0xff) ^ chroma_flip(src));
        case GFX3D_FMT_YUV420:
            return gfx3d_yuv_argb(b->yuv, 0xff, raw & 0xff,
                                  read_pixel(b->src_mem, sf->wrap, src->chroma[0].byte_xor, gfx3d_address(&src->chroma[0], half(u), half(v), 1), 1),
                                  read_pixel(b->src_mem, sf->wrap, src->chroma[1].byte_xor, gfx3d_address(&src->chroma[1], half(u), half(v), 1), 1));
        default: /* at RGB10 or under zero_extend, the colour's channels widen with zero low bits */
            return gfx3d_unpack_color(sf->format, raw, src->palette)
                & ((b->wide || src->zero_extend) ? (gfx3d_zero_extend_mask(sf->format) | 0xff000000) : 0xffffffff);
    }
}

/* Texel (u, v) of a surface, read, as its conversion takes it. */
static uint32_t
texel(const blit_t *b, int u, int v)
{
    const gfx3d_surface_t *sf = &b->op->source.surface;

    return converted(b, u, v, read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, gfx3d_address(&sf->buffer, u, v, b->src_bytes), b->src_bytes));
}

/* A sample's colour and alpha as the blend's combines make them at pixel i, j, the alpha through the table of a blend
   at factor bits. */
static uint32_t
blend_source(const blit_t *b, uint32_t argb, uint32_t i, uint32_t j)
{
    const gfx3d_blit_blend_t *bl    = &b->op->blend;
    const uint32_t            texel = (argb & 0xffffff) | ((bl->texel_alpha ? (argb >> 24) : 0xff) << 24);
    const uint32_t            ai    = bl->alpha_rule.bits ? ruled(bl, i, j) : iterated(bl->alpha_start, bl->alpha_slope_x, bl->alpha_slope_y, i, j);
    const uint32_t            out   = gfx3d_combine_color(b->weighs ? &bl->rgb : NULL, &bl->alpha, GFX3D_PRODUCT_ROUND, texel,
                                                          ai * 0x01010101u, bl->color0);

    return (b->bits && bl->alpha_table) ? ((out & 0xffffff) | ((uint32_t) bl->alpha_table[out >> 24] << 24)) : out;
}

/* The nearest texel (u, v) of a surface at pixel i, j of rectangle r: K, read from it, and whether it stores. */
__attribute__((always_inline)) static inline void
nearest_at(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out, const int plain, int *u, int *v)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    uint32_t                   addr;

    *u     = plain ? plain_texel(&src->x, r->src_x, i) : texel_at(&src->x, r->src_x, i);
    *v     = plain ? plain_texel(&src->y, r->src_y, j) : texel_at(&src->y, r->src_y, j);
    addr   = place(&src->surface, b->src_bytes, b->src_sub, *u, *v);
    out->k = read_pixel(b->src_mem, src->surface.wrap, src->surface.buffer.byte_xor, addr, b->src_bytes);
    if (b->src_sub)
        out->k = (out->k >> sub_shift(&src->surface, b->src_sub, *u)) & ((1u << b->src_sub) - 1);
    out->stores = !src->bounded || inside(b->src_mem, src->surface.wrap, addr, b->src_bytes);
}

/* A surface's S at pixel i, j from its colour c, filtered, as ARGB8888 where colour says so and else the texel's
   bytes; K its S under key_converted, and the colour the blend takes. */
__attribute__((always_inline)) static inline void
surface_sampled(const blit_t *b, uint32_t c, uint32_t i, uint32_t j, sample_t *out, const int plain, const int colour)
{
    const gfx3d_blit_source_t *src    = &b->op->source;
    const gfx3d_format_t       format = b->op->dst.format;

    if (!colour)
        c &= b->ones; /* the texel's bits the destination format holds */
    if (b->wide && colour && (src->filter != GFX3D_FILTER_LINEAR)
        && gfx3d_format_ten_bits(src->surface.format)) /* a texel of 10 bits a channel, whole */
        out->s = widened(src->surface.format, out->k);
    else if (b->wide)
        out->s = colour ? rgb10_of(c) : widened(format, c);
    else
        out->s = colour ? gfx3d_pack_color(format, c) : c;
    if (!plain && src->key_converted)
        out->k = out->s;
    if (b->blends)
        out->argb = blend_source(b, colour ? c : gfx3d_unpack_color(format, c, NULL), i, j);
}

/* gfx3d_blit_scaled.c. A blit's scaled fields resolved (filtered_yuv, packs, passes_yuv, to_yuv, residual), into mem,
   and whether its source is scaled: a surface with a linear filter of other weights (weight_bits, rows_first), GFX3D_CONVERT_YUV_FILTERED, or
   one that converts into a YUYV or UYVY destination. */
extern int gfx3d_blit_setup_scaled(const gfx3d_memory_t *mem, blit_t *b);

/* A scaled source's S and K at pixel i, j of rectangle r. */
extern void gfx3d_blit_sample_scaled(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out);

/* The 4:2:2 pairs, p0 to p1, that GFX3D_CONVERT_YUV_FILTERED's chroma reads for pixels x0 to x1 of a row of rectangle
   r; 0 when its steps may read any. */
extern int gfx3d_blit_chroma_pairs(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int x1, int *p0, int *p1);

#endif /* VIDEO_GFX3D_BLIT_INTERNAL_H */
