/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the 2D blitter, which draws rectangles and
 *          lines of pixels from a pattern, a source and the destination
 *          through keys, a raster operation and a write mask, pixel by
 *          pixel into memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gfx3d_internal.h"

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
} blit_t;

/* A pixel's S and K, and whether its source lets it store. */
typedef struct sample_t {
    uint32_t s;
    uint32_t k;
    uint32_t argb; /* blending: the colour S blends with, its alpha the source alpha */
    int      stores;
} sample_t;

/* Bytes lo <= a < hi of a memory; none while lo >= hi. */
typedef struct span_t {
    uint64_t lo;
    uint64_t hi;
} span_t;

/* A line reads its source as this rectangle's top left pixel does. */
static const gfx3d_blit_rect_t line_source = { 0, 0, 1, 1, 0, 0 };

uint32_t
gfx3d_rop3(uint8_t rop, uint32_t p, uint32_t s, uint32_t d)
{
    uint32_t r = 0;

    /* the bits of each of the eight operand combinations the operation sets */
    for (unsigned int m = 0; m < 8; m++)
        if ((rop >> m) & 1)
            r |= ((m & 4) ? p : ~p) & ((m & 2) ? s : ~s) & ((m & 1) ? d : ~d);
    return r;
}

unsigned int
gfx3d_rop_operands(uint8_t rop)
{
    /* an operand counts when flipping it flips a result */
    return ((((rop >> 4) ^ rop) & 0x0f) ? GFX3D_ROP_P : 0) | ((((rop >> 2) ^ rop) & 0x33) ? GFX3D_ROP_S : 0)
        | ((((rop >> 1) ^ rop) & 0x55) ? GFX3D_ROP_D : 0);
}

void
gfx3d_blit_reset(gfx3d_blit_t *op)
{
    static const gfx3d_step_t copy = { 0, 1, 1, INT32_MAX };

    memset(op, 0, sizeof(gfx3d_blit_t));
    op->dst.format            = GFX3D_FMT_RGB565;
    op->write_mask            = 0xffffffff;
    op->clip_left             = INT_MIN;
    op->clip_top              = INT_MIN;
    op->clip_right            = INT_MAX;
    op->clip_bottom           = INT_MAX;
    op->pattern.log2_width    = 3;
    op->pattern.log2_height   = 3;
    op->source.surface.format = GFX3D_FMT_RGB565;
    op->source.x              = copy;
    op->source.y              = copy;
    op->source.filter         = GFX3D_FILTER_NEAREST;
    op->source.convert        = GFX3D_CONVERT_BYTES;
    op->source_key.format     = GFX3D_FMT_RGB565;
    op->source_key.mask       = 0xffffffff;
    op->dest_key.format       = GFX3D_FMT_RGB565;
    op->dest_key.mask         = 0xffffffff;
    for (int i = 0; i < 4; i++) {
        op->outcome[i].action = GFX3D_BLIT_STORE_ROP;
        op->outcome[i].rop    = 0xcc;
    }
    /* turned on as it is, a blend that leaves S as it is */
    op->blend.src                = GFX3D_BLEND_ONE;
    op->blend.dst                = GFX3D_BLEND_ZERO;
    op->blend.op                 = GFX3D_BLEND_OP_ADD;
    op->blend.alpha.a.source     = GFX3D_SOURCE_TEXEL;
    op->blend.alpha.c.complement = 1; /* times 255 */
    op->blend.texel_alpha        = 1;
}

/* Whether a pixel of bytes at addr lies in the memory, as it always does when addresses wrap. */
static int
inside(const gfx3d_memory_t *mem, int wrap, uint32_t addr, unsigned int bytes)
{
    return wrap ? (mem->size != 0) : ((addr < mem->size) && ((mem->size - addr) >= bytes));
}

/* The pixel of bytes at addr; 0 outside the memory. Wrapping, each byte wraps on its own. */
static uint32_t
read_pixel(const gfx3d_memory_t *mem, int wrap, uint32_t addr, unsigned int bytes)
{
    uint32_t v = 0;

    if (!wrap)
        return gfx3d_read_mem(mem, addr, bytes);
    for (unsigned int i = 0; (i < bytes) && mem->size; i++)
        v |= (uint32_t) *gfx3d_memory_ptr(mem, (addr + i) % mem->size) << (8 * i);
    return v;
}

/* Stores the pixel of bytes at addr; dropped outside the memory. */
static void
write_pixel(const gfx3d_memory_t *mem, int wrap, uint32_t addr, unsigned int bytes, uint32_t v)
{
    if (!wrap) {
        if (!inside(mem, 0, addr, bytes))
            return;
        if (mem->pages)
            gfx3d_write_mem(mem, addr, bytes, v, 0xffffffff);
        else
            gfx3d_store_le(mem->base + addr, bytes, v);
        gfx3d_memory_written(mem, addr, bytes);
        return;
    }
    for (unsigned int i = 0; (i < bytes) && mem->size; i++) {
        *gfx3d_memory_ptr(mem, (addr + i) % mem->size) = (uint8_t) (v >> (8 * i));
        gfx3d_memory_written(mem, (addr + i) % mem->size, 1);
    }
}

/* Pixel c of a mono row: bit c, or bit c ^ 7 with bytes MSB first. */
static uint32_t
mono_bit(uint32_t row, unsigned int c, int lsb_first)
{
    return (row >> (lsb_first ? c : (c ^ 7))) & 1;
}

/* The pixel a mono bit expands to; 0 where a transparent clear bit stores nothing. */
static int
mono_pixel(uint32_t bit, uint32_t foreground, uint32_t background, int transparent, uint32_t *v)
{
    *v = bit ? foreground : background;
    return bit || !transparent;
}

/* P at (x, y); 0 where a transparent pattern stores nothing. */
static int
pattern_at(const gfx3d_pattern_t *pat, int x, int y, uint32_t *p)
{
    const unsigned int most = (pat->kind == GFX3D_PATTERN_COLOR) ? 3 : 5;
    const unsigned int lw   = (pat->log2_width < most) ? pat->log2_width : most;
    const unsigned int lh   = (pat->log2_height < most) ? pat->log2_height : most;
    const uint32_t     c    = ((uint32_t) x + (uint32_t) pat->origin_x) & ((1u << lw) - 1);
    const uint32_t     r    = ((uint32_t) y + (uint32_t) pat->origin_y) & ((1u << lh) - 1);

    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            return mono_pixel(mono_bit(pat->rows[r], c, pat->lsb_first), pat->foreground, pat->background,
                              pat->transparent, p);
        case GFX3D_PATTERN_COLOR:
            *p = pat->pixels[r * 8 + c];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

/* P along a line at the pattern's position; 0 where a transparent pattern stores nothing. */
static int
line_pattern_at(const gfx3d_line_pattern_t *pat, uint32_t *p)
{
    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            return mono_pixel(mono_bit(pat->bits, pat->position & 31, pat->lsb_first), pat->foreground,
                              pat->background, pat->transparent, p);
        case GFX3D_PATTERN_COLOR:
            *p = pat->colors[pat->position & 7];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

void
gfx3d_line_pattern_advance(gfx3d_line_pattern_t *pattern, uint32_t pixels)
{
    const uint64_t repeat = pattern->repeat ? pattern->repeat : 1;
    const uint64_t length = pattern->length ? pattern->length : 1;
    uint64_t       left;
    uint64_t       position;

    /* the pixels the position has left, this one among them; a start past repeat leaves it at this one */
    left = (pattern->repeated < repeat) ? (repeat - pattern->repeated) : 1;
    if (pixels < left) {
        pattern->repeated += pixels;
        return;
    }
    /* then whole positions, from the next one on */
    position          = ((pattern->position + (uint64_t) 1) < length) ? (pattern->position + (uint64_t) 1) : 0;
    pixels            = (uint32_t) (pixels - left);
    pattern->position = (unsigned int) ((position + pixels / repeat) % length);
    pattern->repeated = (unsigned int) (pixels % repeat);
}

/* The texel an axis reads at distance i from the rectangle's edge. */
static int
texel_at(const gfx3d_step_t *s, int origin, uint32_t i)
{
    const uint32_t acc = s->phase + i * s->step;

    return (int) ((uint32_t) origin + acc / (s->denominator ? s->denominator : 1));
}

/* The texel a linear filter weighs in after texel t of an axis. */
static int
next_texel(const gfx3d_step_t *s, int t)
{
    return (t < s->limit) ? (t + 1) : t;
}

/* The weight of 256 a linear filter gives the next texel at distance i from the rectangle's edge. */
static uint32_t
weight_at(const gfx3d_step_t *s, uint32_t i)
{
    const uint32_t acc = s->phase + i * s->step;
    const uint32_t den = s->denominator ? s->denominator : 1;

    return (uint32_t) (((uint64_t) (acc % den) << 8) / den);
}

/* The texels an axis reads from i0 to i1, lo to hi; 0 when its accumulator wraps between, so it may read any. */
static int
texel_range(const gfx3d_step_t *s, int origin, uint32_t i0, uint32_t i1, int *lo, int *hi)
{
    if (((uint64_t) s->phase + (uint64_t) i1 * s->step) > UINT32_MAX)
        return 0;
    *lo = texel_at(s, origin, i0);
    *hi = texel_at(s, origin, i1);
    return 1;
}

/* The byte of a row that holds its bit u, rounding down. */
static int
mono_column(int u)
{
    return (u - (int) ((unsigned int) u & 7)) / 8;
}

/* The byte of a mono source that holds bit (u, v), and the bit's place in it. */
static uint32_t
mono_byte(const blit_t *b, int u, int v, unsigned int *bit)
{
    const gfx3d_buffer_t *buf = &b->op->source.surface.buffer;
    uint64_t              k;

    *bit = (unsigned int) u & 7;
    if (buf->tiled)
        return gfx3d_address(buf, mono_column(u), v, 1);
    /* in 64 bits wrapping, as addresses do in 32 */
    k    = (uint64_t) (int64_t) v * b->bit_pitch + (uint64_t) (int64_t) u;
    *bit = (unsigned int) (k & 7);
    return buf->offset + (uint32_t) (k >> 3);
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

/* A gradient's pixel i, j of its rectangle, packed. */
static uint32_t
gradient_at(const gfx3d_blit_source_t *src, gfx3d_format_t format, uint32_t i, uint32_t j)
{
    uint32_t argb = 0;

    for (unsigned int c = 0; c < 4; c++)
        argb |= iterated(src->start[c], src->slope_x[c], src->slope_y[c], i, j) << (24 - 8 * c);
    return gfx3d_pack_color(format, argb);
}

/* Texel (u, v) of a surface as its conversion takes it, raw its bits: those, or under CHANNELS its colour. */
static uint32_t
converted(const blit_t *b, int u, int v, uint32_t raw)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    const gfx3d_surface_t     *sf  = &src->surface;
    uint32_t                   pair;
    uint32_t                   uv;

    if (src->convert != GFX3D_CONVERT_CHANNELS)
        return raw;
    switch (sf->format) {
        case GFX3D_FMT_YUYV:
        case GFX3D_FMT_UYVY:
            /* both pixels of a pair take its chroma */
            pair = read_pixel(b->src_mem, sf->wrap, gfx3d_address(&sf->buffer, (int) ((uint32_t) u & ~1u), v, 2), 2)
                | (read_pixel(b->src_mem, sf->wrap, gfx3d_address(&sf->buffer, (int) ((uint32_t) u | 1u), v, 2), 2) << 16);
            uv = gfx3d_pair_chroma(sf->format, pair);
            return gfx3d_yuv_argb(b->yuv, 0xff, gfx3d_pair_luma(sf->format, pair, (unsigned int) u & 1), uv & 0xff, uv >> 8);
        case GFX3D_FMT_AYUV8888:
            return gfx3d_yuv_argb(b->yuv, raw >> 24, (raw >> 16) & 0xff, (raw >> 8) & 0xff, raw & 0xff);
        default:
            return gfx3d_unpack_color(sf->format, raw, src->palette);
    }
}

/* Texel (u, v) of a surface, read, as its conversion takes it. */
static uint32_t
texel(const blit_t *b, int u, int v)
{
    const gfx3d_surface_t *sf = &b->op->source.surface;

    return converted(b, u, v, read_pixel(b->src_mem, sf->wrap, gfx3d_address(&sf->buffer, u, v, b->src_bytes), b->src_bytes));
}

/* The low bytes of a value. */
static uint32_t
low_bytes(unsigned int bytes)
{
    return (bytes >= 4) ? 0xffffffff : ((1u << (8 * bytes)) - 1);
}

/* A sample's colour with the source alpha the blend makes of it at pixel i, j. */
static uint32_t
blend_source(const blit_t *b, uint32_t argb, uint32_t i, uint32_t j)
{
    const gfx3d_blit_blend_t *bl = &b->op->blend;
    const uint32_t            at = bl->texel_alpha ? (argb >> 24) : 0xff;
    const uint32_t            ai = iterated(bl->alpha_start, bl->alpha_slope_x, bl->alpha_slope_y, i, j);

    return (argb & 0xffffff) | (gfx3d_combine_alpha(&bl->alpha, GFX3D_PRODUCT_ROUND, at << 24, ai << 24) << 24);
}

/* S and K of a surface at pixel i, j of rectangle r. */
static void
surface_at(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out)
{
    const gfx3d_blit_source_t *src    = &b->op->source;
    const gfx3d_format_t       format = b->op->dst.format;
    const int                  u      = texel_at(&src->x, r->src_x, i);
    const int                  v      = texel_at(&src->y, r->src_y, j);
    const uint32_t             addr   = gfx3d_address(&src->surface.buffer, u, v, b->src_bytes);
    uint32_t                   c;

    out->k      = read_pixel(b->src_mem, src->surface.wrap, addr, b->src_bytes);
    out->stores = !src->bounded || inside(b->src_mem, src->surface.wrap, addr, b->src_bytes);
    c           = converted(b, u, v, out->k);
    if (src->filter == GFX3D_FILTER_LINEAR) { /* along x on both rows, then between them */
        const int      u1 = next_texel(&src->x, u);
        const int      v1 = next_texel(&src->y, v);
        const uint32_t wx = weight_at(&src->x, i);

        c = gfx3d_lerp_argb(gfx3d_lerp_argb(c, texel(b, u1, v), wx), gfx3d_lerp_argb(texel(b, u, v1), texel(b, u1, v1), wx),
                            weight_at(&src->y, j));
    }
    if (src->convert == GFX3D_CONVERT_CHANNELS)
        out->s = gfx3d_pack_color(format, c);
    else
        out->s = c & low_bytes(b->bytes);
    if (b->blends) /* under BYTES, S as the destination format holds it */
        out->argb = blend_source(b, (src->convert == GFX3D_CONVERT_CHANNELS) ? c : gfx3d_unpack_color(format, out->s, NULL), i, j);
}

/* S and K at pixel i, j of rectangle r. */
static void
source_at(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out)
{
    const gfx3d_blit_source_t *src  = &b->op->source;
    const int                  wrap = src->surface.wrap;
    uint32_t                   addr;
    unsigned int               bit;

    out->stores = 1;
    out->argb   = 0;
    switch (src->kind) {
        case GFX3D_BLIT_SRC_SOLID:
            out->s = src->value;
            break;
        case GFX3D_BLIT_SRC_SURFACE:
            surface_at(b, r, i, j, out);
            return; /* its K is the raw texel */
        case GFX3D_BLIT_SRC_MONO:
            addr        = mono_byte(b, texel_at(&src->x, r->src_x, i), texel_at(&src->y, r->src_y, j), &bit);
            out->stores = mono_pixel(mono_bit(read_pixel(b->src_mem, wrap, addr, 1), bit, src->lsb_first),
                                     src->foreground, src->background, src->transparent, &out->s);
            break;
        case GFX3D_BLIT_SRC_GRADIENT:
            out->s = gradient_at(src, b->op->dst.format, i, j);
            break;
        default:
            out->s = 0;
            break;
    }
    out->k = out->s;
}

/* Whether a key matches v. */
static int
key_matches(const gfx3d_color_key_t *key, uint32_t v)
{
    uint32_t c;
    uint32_t low;
    uint32_t high;

    switch (key->mode) {
        case GFX3D_KEY_EQUAL:
            return !((v ^ key->key) & key->mask);
        case GFX3D_KEY_RANGE:
            /* unpacking keeps each channel's order, so these compare as the stored channels do */
            c    = gfx3d_unpack_color(key->format, v, NULL);
            low  = gfx3d_unpack_color(key->format, key->low, NULL);
            high = gfx3d_unpack_color(key->format, key->high, NULL);
            for (unsigned int shift = 0; shift < 32; shift += 8)
                if ((((c >> shift) & 0xff) < ((low >> shift) & 0xff)) || (((c >> shift) & 0xff) > ((high >> shift) & 0xff)))
                    return 0;
            return 1;
        default:
            return 0;
    }
}

/* S blended with D, as the 3D blend unit blends a pixel with the destination, packed. */
static uint32_t
blended(const blit_t *b, const sample_t *sample, uint32_t d)
{
    const gfx3d_blit_blend_t *bl     = &b->op->blend;
    const gfx3d_format_t      format = b->op->dst.format;
    const uint32_t            dst    = gfx3d_unpack_color(format, d, NULL);

    return gfx3d_pack_color(format, gfx3d_blend_color(bl->src, bl->dst, bl->op, bl->wrap, sample->argb, dst));
}

/* Draws pixel (x, y) with its P, S and K. */
static void
blit_pixel(const blit_t *b, int x, int y, uint32_t p, const sample_t *sample)
{
    const gfx3d_blit_t         *op   = b->op;
    const int                   wrap = op->dst.wrap;
    const gfx3d_blit_outcome_t *outcome;
    uint32_t                    addr;
    uint32_t                    d;
    uint32_t                    r;
    int                         source_match;

    if (!sample->stores)
        return;
    addr         = gfx3d_address(&op->dst.buffer, x, y, b->bytes);
    d            = read_pixel(b->dst_mem, wrap, addr, b->bytes);
    source_match = (op->source.kind != GFX3D_BLIT_SRC_NONE) && key_matches(&op->source_key, sample->k);
    outcome      = &op->outcome[source_match * 2 + key_matches(&op->dest_key, d)];
    switch (outcome->action) {
        case GFX3D_BLIT_STORE_NOTHING:
            return;
        case GFX3D_BLIT_STORE_KEY_XOR:
            r = sample->k ^ op->xor_value;
            break;
        default:
            r = gfx3d_rop3(outcome->rop, p, b->blends ? blended(b, sample, d) : sample->s, d);
            break;
    }
    write_pixel(b->dst_mem, wrap, addr, b->bytes, (r & op->write_mask) | (d & ~op->write_mask));
}

/* The pixels of a rectangle inside the clip bounds, x0 <= x < x1 and y0 <= y < y1; 0 when there are none. */
static int
clipped(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = (r->left > op->clip_left) ? r->left : op->clip_left;
    *y0 = (r->top > op->clip_top) ? r->top : op->clip_top;
    *x1 = (r->right < op->clip_right) ? r->right : op->clip_right;
    *y1 = (r->bottom < op->clip_bottom) ? r->bottom : op->clip_bottom;
    return (*x0 < *x1) && (*y0 < *y1);
}

/* The n-th of lo <= v < hi in walk order. */
static int
walk(int lo, int hi, int64_t n, int reverse)
{
    return (int) (reverse ? ((int64_t) hi - 1 - n) : ((int64_t) lo + n));
}

/* Draws a rectangle; with copy, its source as memory held it before, which the rectangle may write over. */
static void
blit_rect(const blit_t *b, const gfx3d_blit_rect_t *r, int copy)
{
    const gfx3d_blit_t *op     = b->op;
    sample_t           *copied = NULL;
    gfx3d_clip_run_t    runs[2 * GFX3D_MAX_CLIP_RECTS];
    int                 x0;
    int                 y0;
    int                 x1;
    int                 y1;
    int64_t             w;
    int64_t             h;

    if (!clipped(op, r, &x0, &y0, &x1, &y1))
        return;
    w = (int64_t) x1 - x0;
    h = (int64_t) y1 - y0;
    /* short of memory for the copy, the rectangle reads as it walks */
    if (copy && ((uint64_t) w <= (SIZE_MAX / sizeof(sample_t) / (uint64_t) h)))
        copied = (sample_t *) malloc((size_t) w * (size_t) h * sizeof(sample_t));
    if (copied)
        for (int64_t j = 0; j < h; j++)
            for (int64_t i = 0; i < w; i++)
                source_at(b, r, (uint32_t) (x0 + i) - (uint32_t) r->left, (uint32_t) (y0 + j) - (uint32_t) r->top,
                          &copied[j * w + i]);

    for (int64_t n = 0; n < h; n++) {
        const int          y     = walk(y0, y1, n, op->y_reverse);
        const unsigned int count = gfx3d_clip_runs(op->clip_rect, op->clip_rects, y, x0, x1, runs);

        for (unsigned int k = 0; k < count; k++) {
            const gfx3d_clip_run_t *run = &runs[op->x_reverse ? (count - 1 - k) : k];

            for (int64_t m = 0; m < ((int64_t) run->x1 - run->x0); m++) {
                const int x = walk(run->x0, run->x1, m, op->x_reverse);
                sample_t  sample;
                uint32_t  p;

                if (!pattern_at(&op->pattern, x, y, &p))
                    continue;
                if (copied)
                    sample = copied[((int64_t) y - y0) * w + ((int64_t) x - x0)];
                else
                    source_at(b, r, (uint32_t) x - (uint32_t) r->left, (uint32_t) y - (uint32_t) r->top, &sample);
                blit_pixel(b, x, y, p, &sample);
            }
        }
    }
    free(copied);
}

/* Whether a YUV matrix is all zero. */
static int
yuv_unset(const gfx3d_yuv_matrix_t *m)
{
    for (unsigned int c = 0; c < 3; c++)
        if (m->coef[c][0] || m->coef[c][1] || m->coef[c][2] || m->offset[c])
            return 0;
    return !m->shift;
}

/* What a blit draws with, into mem (NULL: none yet); 0 when its formats draw nothing. */
static int
blit_setup(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, blit_t *b)
{
    const gfx3d_blit_source_t *src = &op->source;

    memset(b, 0, sizeof(blit_t));
    b->op        = op;
    b->dst_mem   = gfx3d_buffer_memory(mem, &op->dst.buffer);
    b->src_mem   = gfx3d_buffer_memory(mem, &src->surface.buffer);
    b->bytes     = gfx3d_bytes_per_pixel(op->dst.format);
    b->src_bytes = gfx3d_bytes_per_pixel(src->surface.format);
    b->bit_pitch = src->bit_pitch ? src->bit_pitch : ((uint64_t) src->surface.buffer.pitch * 8);
    b->yuv       = yuv_unset(&src->yuv) ? &gfx3d_bt601 : &src->yuv;
    b->blends    = op->blend.enable && (src->kind == GFX3D_BLIT_SRC_SURFACE);
    return b->bytes && (b->src_bytes || (src->kind != GFX3D_BLIT_SRC_SURFACE));
}

/* Whether a source reads memory. */
static int
reads_memory(const gfx3d_blit_source_t *src)
{
    return (src->kind == GFX3D_BLIT_SRC_SURFACE) || (src->kind == GFX3D_BLIT_SRC_MONO);
}

/* Whether the source reads memory the destination lies in. */
static int
reads_destination(const blit_t *b)
{
    const uintptr_t s = (uintptr_t) b->src_mem->base;
    const uintptr_t d = (uintptr_t) b->dst_mem->base;

    return reads_memory(&b->op->source) && (s < (d + b->dst_mem->size)) && (d < (s + b->src_mem->size));
}

void
gfx3d_blit_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op)
{
    blit_t b;
    int    copy;

    if (!op->rects || !blit_setup(mem, op, &b))
        return;
    copy = (op->order == GFX3D_BLIT_AS_COPIED) && reads_destination(&b);
    for (unsigned int i = 0; i < op->rect_count; i++)
        blit_rect(&b, &op->rects[i], copy);
}

/* Whether pixel (x, y) lies inside the clip bounds. */
static int
inside_bounds(const gfx3d_blit_t *op, int x, int y)
{
    return (x >= op->clip_left) && (x < op->clip_right) && (y >= op->clip_top) && (y < op->clip_bottom);
}

/* Moves a walk on past its pixel at (x, y), as gfx3d_line_walk_t says, its sums wrapping. */
static void
walk_step(gfx3d_line_walk_t *w)
{
    int      *major = w->y_major ? &w->y : &w->x;
    int      *minor = w->y_major ? &w->x : &w->y;
    const int along = w->y_major ? w->y_step : w->x_step;
    const int aside = w->y_major ? w->x_step : w->y_step;

    if ((w->error > 0) || (!w->error && w->step_on_zero)) {
        *minor   = (int) ((uint32_t) *minor + (uint32_t) aside);
        w->error = (int32_t) ((uint32_t) w->error + (uint32_t) w->decrement);
    }
    w->error = (int32_t) ((uint32_t) w->error + (uint32_t) w->increment);
    *major   = (int) ((uint32_t) *major + (uint32_t) along);
}

void
gfx3d_blit_line_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                       const gfx3d_line_pattern_t *pattern)
{
    gfx3d_line_walk_t    w   = *walk;
    gfx3d_line_pattern_t pat = *pattern;
    gfx3d_clip_run_t     runs[2 * GFX3D_MAX_CLIP_RECTS];
    blit_t               b;
    sample_t             sample;
    uint32_t             p;

    if (!blit_setup(mem, op, &b))
        return;
    /* the source as memory held it before the line; walked, as each pixel finds it */
    source_at(&b, &line_source, 0, 0, &sample);
    for (unsigned int n = 0; n < walk->pixels; n++) {
        if (inside_bounds(op, w.x, w.y) && gfx3d_clip_runs(op->clip_rect, op->clip_rects, w.y, w.x, w.x + 1, runs)
            && line_pattern_at(&pat, &p)) {
            if (op->order == GFX3D_BLIT_WALKED)
                source_at(&b, &line_source, 0, 0, &sample);
            blit_pixel(&b, w.x, w.y, p, &sample);
        }
        gfx3d_line_pattern_advance(&pat, 1);
        walk_step(&w);
    }
}

/* The first and last bytes of pixels x0 to x1 of rows y0 to y1 of a buffer; for a tiled one, of their tiles; for
   one in a Morton order, of all of it. */
static void
box_bytes(const gfx3d_buffer_t *buf, unsigned int bytes, int x0, int y0, int x1, int y1, uint32_t *first,
          uint32_t *last)
{
    const unsigned int tile = buf->log2_tile_width + buf->log2_tile_height;

    if (buf->layout != GFX3D_LAYOUT_ROWS) {
        *first = buf->offset;
        *last  = (uint32_t) (buf->offset + gfx3d_morton_bytes(buf, bytes) - 1);
        return;
    }
    if (!buf->tiled) {
        *first = gfx3d_address(buf, x0, y0, bytes);
        *last  = gfx3d_address(buf, x1, y1, bytes) + bytes - 1;
        return;
    }
    /* bands lie pitch apart and tiles follow one another along a band */
    *first = buf->offset + ((uint32_t) y0 >> buf->log2_tile_height) * buf->pitch
        + ((((uint32_t) x0 * bytes) >> buf->log2_tile_width) << tile);
    *last = buf->offset + ((uint32_t) y1 >> buf->log2_tile_height) * buf->pitch
        + ((((uint32_t) x1 * bytes) >> buf->log2_tile_width) << tile) + (1u << tile) - 1;
}

/* Grows span by bytes first to last of the memory of size bytes, or by all of them when the surface wraps, the
   addresses wrap past 2^32 between, or all is set; not for a surface in memory of its own. */
static void
grow(span_t *span, const gfx3d_surface_t *sf, int all, uint32_t first, uint32_t last, uint32_t size)
{
    uint64_t lo = first;
    uint64_t hi = (uint64_t) last + 1;

    if (sf->buffer.memory)
        return;
    if (all || sf->wrap || (last < first)) {
        lo = 0;
        hi = size;
    }
    hi = (hi < size) ? hi : size;
    if (lo >= hi)
        return;
    span->lo = (lo < span->lo) ? lo : span->lo;
    span->hi = (hi > span->hi) ? hi : span->hi;
}

static gfx3d_extent_t
extent_of(const span_t *span)
{
    gfx3d_extent_t e = { 0, 0 };

    if (span->lo < span->hi) {
        e.offset = (uint32_t) span->lo;
        e.size   = (uint32_t) (span->hi - span->lo);
    }
    return e;
}

/* Grows span by the bytes pixels x0 to x1 of rows y0 to y1 write. */
static void
grow_destination(span_t *span, const blit_t *b, int x0, int y0, int x1, int y1, uint32_t size)
{
    uint32_t first;
    uint32_t last;

    box_bytes(&b->op->dst.buffer, b->bytes, x0, y0, x1, y1, &first, &last);
    grow(span, &b->op->dst, 0, first, last, size);
}

/* Grows span by the source bytes a rectangle's pixels x0 to x1 of rows y0 to y1 read. */
static void
grow_source(span_t *span, const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int y0, int x1, int y1, uint32_t size)
{
    const gfx3d_blit_source_t *src   = &b->op->source;
    uint32_t                   first = 0;
    uint32_t                   last  = 0;
    unsigned int               bit;
    int                        u0;
    int                        v0;
    int                        u1;
    int                        v1;
    int                        known;

    if (!reads_memory(src))
        return;
    known = texel_range(&src->x, r->src_x, (uint32_t) x0 - (uint32_t) r->left, (uint32_t) x1 - (uint32_t) r->left, &u0, &u1)
        && texel_range(&src->y, r->src_y, (uint32_t) y0 - (uint32_t) r->top, (uint32_t) y1 - (uint32_t) r->top, &v0, &v1);
    if (known && (src->kind == GFX3D_BLIT_SRC_SURFACE)) {
        /* a linear filter reads on to the next texels, a 4:2:2 conversion the whole pairs */
        if (src->filter == GFX3D_FILTER_LINEAR) {
            u1 = next_texel(&src->x, u1);
            v1 = next_texel(&src->y, v1);
        }
        if ((src->convert == GFX3D_CONVERT_CHANNELS)
            && ((src->surface.format == GFX3D_FMT_YUYV) || (src->surface.format == GFX3D_FMT_UYVY))) {
            u0 = (int) ((uint32_t) u0 & ~1u);
            u1 = (int) ((uint32_t) u1 | 1u);
        }
        box_bytes(&src->surface.buffer, b->src_bytes, u0, v0, u1, v1, &first, &last);
    } else if (known && src->surface.buffer.tiled)
        box_bytes(&src->surface.buffer, 1, mono_column(u0), v0, mono_column(u1), v1, &first, &last);
    else if (known) {
        first = mono_byte(b, u0, v0, &bit);
        last  = mono_byte(b, u1, v1, &bit);
    }
    grow(span, &src->surface, !known, first, last, size);
}

/* Grows d and s by the bytes a rectangle's pixels inside the clip bounds write and read. */
static void
grow_rect(span_t *d, span_t *s, const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t size)
{
    int x0;
    int y0;
    int x1;
    int y1;

    if (!clipped(b->op, r, &x0, &y0, &x1, &y1))
        return;
    grow_destination(d, b, x0, y0, x1 - 1, y1 - 1, size);
    grow_source(s, b, r, x0, y0, x1 - 1, y1 - 1, size);
}

/* Grows d and s by the bytes a line's pixels inside the clip bounds write, a box about them, and read. */
static void
grow_line(span_t *d, span_t *s, const blit_t *b, const gfx3d_line_walk_t *walk, uint32_t size)
{
    gfx3d_line_walk_t w   = *walk;
    int               any = 0;
    int               x0  = 0;
    int               y0  = 0;
    int               x1  = 0;
    int               y1  = 0;

    for (unsigned int n = 0; n < walk->pixels; n++, walk_step(&w)) {
        if (!inside_bounds(b->op, w.x, w.y))
            continue;
        x0  = (!any || (w.x < x0)) ? w.x : x0;
        y0  = (!any || (w.y < y0)) ? w.y : y0;
        x1  = (!any || (w.x > x1)) ? w.x : x1;
        y1  = (!any || (w.y > y1)) ? w.y : y1;
        any = 1;
    }
    if (!any)
        return;
    grow_destination(d, b, x0, y0, x1, y1, size);
    grow_source(s, b, &line_source, 0, 0, 0, 0, size);
}

void
gfx3d_blit_footprint(const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk, uint32_t size, gfx3d_extent_t *dst,
                     gfx3d_extent_t *src)
{
    span_t d = { UINT64_MAX, 0 };
    span_t s = { UINT64_MAX, 0 };
    blit_t b;

    if (blit_setup(NULL, op, &b)) {
        if (walk)
            grow_line(&d, &s, &b, walk, size);
        else
            for (unsigned int i = 0; op->rects && (i < op->rect_count); i++)
                grow_rect(&d, &s, &b, &op->rects[i], size);
    }
    *dst = extent_of(&d);
    *src = extent_of(&s);
}
