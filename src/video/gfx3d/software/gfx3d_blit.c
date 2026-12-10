/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the 2D blitter, which draws rectangles,
 *          lines and triangles of pixels from a pattern, a source and the
 *          destination through keys, a raster operation and a write mask,
 *          pixel by pixel into memory.
 *
 *          The generic path draws every pixel as gfx3d.h says. A blit
 *          whose descriptor shows that a whole row stores the same bytes
 *          another way takes a fast path for it: fills, copies, keyed
 *          copies, mono expansion and same-format stretches, lines that
 *          need not read the destination, and filled triangles. The GFX3D_BLIT
 *          environment variable (0, 1 or verify) picks the generic path
 *          alone, the fast paths, or both compared.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "gfx3d_internal.h"
#include "gfx3d_blit_internal.h"

#define VERIFY_LOG_LIMIT 16 /* differences logged, of all verified blits */

/* Bytes lo <= a < hi of a memory; none while lo >= hi. */
typedef struct span_t {
    uint64_t lo;
    uint64_t hi;
} span_t;

static const span_t no_span = { UINT64_MAX, 0 };

/* A line reads its source as this rectangle's top left pixel does. */
static const gfx3d_blit_rect_t line_source = { 0, 0, 1, 1, 0, 0 };

static int               mode_read;
static gfx3d_blit_mode_t mode = GFX3D_BLIT_FAST;
static unsigned int      verify_mismatches;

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
    op->select.x              = copy;
    op->select.y              = copy;
    op->boundary.x            = copy;
    op->boundary.y            = copy;
    op->source.chroma_x       = copy;
    op->source.residual.x     = copy;
    op->source.residual.y     = copy;
    op->source.filter         = GFX3D_FILTER_NEAREST;
    op->source.convert        = GFX3D_CONVERT_BYTES;
    op->source_key.format     = GFX3D_FMT_RGB565;
    op->source_key.mask       = 0xffffffff;
    op->dest_key.format       = GFX3D_FMT_RGB565;
    op->dest_key.mask         = 0xffffffff;
    op->result_key.format     = GFX3D_FMT_RGB565;
    op->result_key.mask       = 0xffffffff;
    for (int i = 0; i < 4; i++) {
        op->outcome[i].action = GFX3D_BLIT_STORE_ROP;
        op->outcome[i].rop    = 0xcc;
    }
    /* turned on as it is, a blend that leaves S as it is */
    op->blend.src                = GFX3D_BLEND_ONE;
    op->blend.dst                = GFX3D_BLEND_ZERO;
    op->blend.op                 = GFX3D_BLEND_OP_ADD;
    op->blend.rgb.a.source       = GFX3D_SOURCE_TEXEL;
    op->blend.rgb.c.complement   = 1; /* times 255 */
    op->blend.alpha.a.source     = GFX3D_SOURCE_TEXEL;
    op->blend.alpha.c.complement = 1;
    op->blend.texel_alpha        = 1;
}

/* Stores the pixel of bytes at addr, each byte at its address xor byte_xor (gfx3d_buffer_t's); dropped outside the
   memory, a byte at a time where they swap. */
static void
write_pixel(const gfx3d_memory_t *mem, int wrap, uint32_t byte_xor, uint32_t addr, unsigned int bytes, uint32_t v)
{
    if (!wrap && !byte_xor) {
        if (!inside(mem, 0, addr, bytes))
            return;
        if (mem->pages)
            gfx3d_write_mem(mem, addr, bytes, v, 0xffffffff);
        else
            gfx3d_store_le(mem->base + addr, bytes, v);
        if (mem->written) /* most memories tell no one, which is decided here, in line */
            gfx3d_memory_written(mem, addr, bytes);
        return;
    }
    for (unsigned int i = 0; (i < bytes) && mem->size; i++) {
        const uint32_t at = wrap ? (((addr + i) ^ byte_xor) % mem->size) : ((addr + i) ^ byte_xor);

        if (at >= mem->size)
            continue;
        *gfx3d_memory_ptr(mem, at) = (uint8_t) (v >> (8 * i));
        if (mem->written)
            gfx3d_memory_written(mem, at, 1);
    }
}

/* The len bytes at addr as one run of the memory, wrapping as the surface does; NULL when they are not one (they
   cross a page of a paged memory), or not wholly in it. */
static uint8_t *
contiguous(const gfx3d_memory_t *mem, int wrap, uint32_t addr, uint64_t len)
{
    if (wrap && mem->size) {
        /* past 2^32 the addresses wrap other than the memory does unless its size divides 2^32 */
        if (((uint64_t) addr + len) > ((uint64_t) 1 << 32))
            return NULL;
        addr %= mem->size;
    }
    if (!len || (((uint64_t) addr + len) > mem->size) || (gfx3d_memory_run(mem, addr, (uint32_t) len) < len))
        return NULL;
    return gfx3d_memory_ptr(mem, addr);
}

/* Pixels from x on, or back from x with reverse, at most max, whose bytes follow one another in a buffer's memory:
   those that start inside x's tile. */
static uint32_t
run_length(const gfx3d_buffer_t *buf, int x, uint32_t max, unsigned int bytes, int reverse)
{
    const uint32_t in_row = (uint32_t) x * bytes;
    const uint32_t width  = 1u << buf->log2_tile_width;
    const uint32_t at     = in_row & (width - 1);
    uint32_t       n;

    if (buf->layout != GFX3D_LAYOUT_TILES)
        return max;
    n = reverse ? (at / bytes + 1) : ((width - at + bytes - 1) / bytes);
    return (n < max) ? n : max;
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

/* Whether a mono pattern is 64 pixels in a row or a column, one string of rows[0] and rows[1]. */
static int
mono_string(const gfx3d_pattern_t *pat)
{
    return (pat->kind == GFX3D_PATTERN_MONO)
        && (((pat->log2_width >= 6) && !pat->log2_height) || ((pat->log2_height >= 6) && !pat->log2_width));
}

/* log2 of a pattern's width, as far as its kind reaches. */
static unsigned int
pattern_log2_width(const gfx3d_pattern_t *pat)
{
    const unsigned int most = ((pat->kind == GFX3D_PATTERN_COLOR) || mono_string(pat)) ? 6 : 5;

    return (pat->log2_width < most) ? pat->log2_width : most;
}

/* log2 of its height, a colour pattern's as far as its 64 pixels reach at its width. */
static unsigned int
pattern_log2_height(const gfx3d_pattern_t *pat)
{
    const unsigned int most = (pat->kind == GFX3D_PATTERN_COLOR) ? (6 - pattern_log2_width(pat)) : (mono_string(pat) ? 6 : 5);

    return (pat->log2_height < most) ? pat->log2_height : most;
}

/* P at column c and row r of the pattern; 0 where a transparent pattern stores nothing. */
static int
pattern_cell(const gfx3d_pattern_t *pat, uint32_t c, uint32_t r, uint32_t *p)
{
    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            if (mono_string(pat)) /* pixel k = r + c of the string, one of them 0 */
                return mono_pixel(mono_bit(pat->rows[(r + c) >> 5], (r + c) & 31, pat->lsb_first), pat->foreground,
                                  pat->background, pat->transparent, p);
            return mono_pixel(mono_bit(pat->rows[r], c, pat->lsb_first), pat->foreground, pat->background,
                              pat->transparent, p);
        case GFX3D_PATTERN_COLOR:
            *p = pat->pixels[(r << pattern_log2_width(pat)) + c];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

/* The pattern's column of pixel x. */
static uint32_t
pattern_column(const gfx3d_pattern_t *pat, int x)
{
    return ((uint32_t) x + (uint32_t) pat->origin_x) & ((1u << pattern_log2_width(pat)) - 1);
}

/* The pattern's row of pixel row y. */
static uint32_t
pattern_row(const gfx3d_pattern_t *pat, int y)
{
    return ((uint32_t) y + (uint32_t) pat->origin_y) & ((1u << pattern_log2_height(pat)) - 1);
}

/* P at (x, y); 0 where a transparent pattern stores nothing. */
static int
pattern_at(const gfx3d_pattern_t *pat, int x, int y, uint32_t *p)
{
    return pattern_cell(pat, pattern_column(pat, x), pattern_row(pat, y), p);
}

/* Byte (phase + x) mod 3 of v's 24 bits, as packed 24 bpp takes it at pixel x. */
static uint32_t
triple_byte(const blit_t *b, uint32_t v, int x)
{
    const int64_t k = ((int64_t) b->op->triples.phase + x) % 3;

    return (v >> (8 * (k + ((k < 0) ? 3 : 0)))) & 0xff;
}

/* The x at which pixel x of a rectangle reads the pattern: floor(x / 3) of a mono one under triples. */
static int
pattern_x(const blit_t *b, int x)
{
    const int64_t r = (int64_t) x % 3;

    if (!b->triples || (b->op->pattern.kind != GFX3D_PATTERN_MONO))
        return x;
    return (int) (((int64_t) x - r - ((r < 0) ? 3 : 0)) / 3);
}

/* The index of P along a line at the pattern's position: 0 for SOLID, a mono bit, or a colour. */
static unsigned int
line_index(const gfx3d_line_pattern_t *pat)
{
    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            return mono_bit(pat->bits, pat->position & 31, pat->lsb_first);
        case GFX3D_PATTERN_COLOR:
            return pat->position & 7;
        default:
            return 0;
    }
}

/* P along a line at index i of line_index; 0 where a transparent pattern stores nothing. */
static int
line_pattern_value(const gfx3d_line_pattern_t *pat, unsigned int i, uint32_t *p)
{
    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            return mono_pixel(i, pat->foreground, pat->background, pat->transparent, p);
        case GFX3D_PATTERN_COLOR:
            *p = pat->colors[i];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

void
gfx3d_line_place_advance(unsigned int *position, unsigned int *repeated, unsigned int length, unsigned int repeat,
                         uint32_t pixels)
{
    const uint64_t r = repeat ? repeat : 1;
    const uint64_t n = length ? length : 1;
    uint64_t       left;
    uint64_t       next;

    /* the pixels the position has left, this one among them; a start past repeat leaves it at this one */
    left = (*repeated < r) ? (r - *repeated) : 1;
    if (pixels < left) {
        *repeated += pixels;
        return;
    }
    /* then whole positions, from the next one on */
    next      = ((*position + (uint64_t) 1) < n) ? (*position + (uint64_t) 1) : 0;
    pixels    = (uint32_t) (pixels - left);
    *position = (unsigned int) ((next + pixels / r) % n);
    *repeated = (unsigned int) (pixels % r);
}

void
gfx3d_line_pattern_advance(gfx3d_line_pattern_t *pattern, uint32_t pixels)
{
    gfx3d_line_place_advance(&pattern->position, &pattern->repeated, pattern->length, pattern->repeat, pixels);
}

int
gfx3d_step_texel(const gfx3d_step_t *s, int origin, uint32_t i)
{
    return texel_at(s, origin, i);
}

int
gfx3d_step_next(const gfx3d_step_t *s, int origin, uint32_t i)
{
    return s->clamp ? held_next(s, origin, i) : next_texel(s, texel_at(s, origin, i));
}

uint32_t
gfx3d_step_weight(const gfx3d_step_t *s, uint32_t i)
{
    return weight_at(s, i);
}

int64_t
gfx3d_step_place(const gfx3d_step_t *s, uint32_t i)
{
    int64_t left;

    if (!s->clamp)
        return (int64_t) plain_texel(s, 0, i) & 0xffffffff;
    return floor_quotient(held_accumulated(s, i), s->denominator ? s->denominator : 1, &left);
}

/* Whether an axis reads one texel after another. */
static int
unit_step(const gfx3d_step_t *s)
{
    return (s->step == 1) && (s->denominator <= 1) && !s->clamp;
}

/* Whether an axis steps forward, and held steps forward: its texels at distance i0 to i1 then read as it reads them
   unheld, where held_inside says. */
static int
steps_forward(const gfx3d_step_t *s)
{
    return !s->clamp || ((int32_t) s->step > 0);
}

/* Whether a held axis's texels from distance i0 to i1 lie inside 0 to its limit, its accumulator inside 32 bits and
   not below 0, so that it reads them as it would unheld; an axis that is not held always. */
__attribute__((noinline)) static int
held_inside(const gfx3d_step_t *s, int origin, uint32_t i0, uint32_t i1)
{
    if (!s->clamp)
        return 1;
    return ((int32_t) s->step > 0) && ((int32_t) s->phase >= 0) && (((uint64_t) s->phase + (uint64_t) i1 * s->step) <= UINT32_MAX)
        && (plain_texel(s, origin, i0) >= 0) && (plain_texel(s, origin, i1) <= s->limit);
}

/* The texel column the source reads for pixel x of rectangle r, on the paths that take it: their x steps one texel,
   never held. */
static int
column_of(const blit_t *b, const gfx3d_blit_rect_t *r, int x)
{
    return plain_texel(&b->op->source.x, r->src_x, (uint32_t) x - (uint32_t) r->left);
}

/* The texel row the source reads for pixel row y of rectangle r. */
static int
row_of(const blit_t *b, const gfx3d_blit_rect_t *r, int y)
{
    return texel_at(&b->op->source.y, r->src_y, (uint32_t) y - (uint32_t) r->top);
}

/* The bit of untiled mono bits, rows bit_pitch bits apart, that holds (u, v), from their buffer's offset, 64 bits
   wrapping as addresses do in 32. */
static uint64_t
mono_index_of(uint64_t bit_pitch, int u, int v)
{
    return (uint64_t) (int64_t) v * bit_pitch + (uint64_t) (int64_t) u;
}

/* That of a mono source. */
static uint64_t
mono_index(const blit_t *b, int u, int v)
{
    return mono_index_of(b->bit_pitch, u, v);
}

/* The byte of mono bits in a buffer, rows bit_pitch bits apart, that holds bit (u, v), and the bit's place in it:
   at mono_index_of, or through the buffer's tiles. */
static uint32_t
mono_byte_of(const gfx3d_buffer_t *buf, uint64_t bit_pitch, int u, int v, unsigned int *bit)
{
    uint64_t k;

    *bit = (unsigned int) u & 7;
    if (buf->layout == GFX3D_LAYOUT_TILES)
        return gfx3d_address(buf, byte_column(u, 1), v, 1);
    k    = mono_index_of(bit_pitch, u, v);
    *bit = (unsigned int) (k & 7);
    return buf->offset + (uint32_t) (k >> 3);
}

/* Bit (u, v) of mono bits in a surface, rows bit_pitch bits apart, read from mem as a MONO source reads its bits. */
static uint32_t
surface_bit(const gfx3d_memory_t *mem, const gfx3d_surface_t *sf, uint64_t bit_pitch, int lsb_first, int u, int v)
{
    unsigned int   bit;
    const uint32_t addr = mono_byte_of(&sf->buffer, bit_pitch, u, v, &bit);

    return mono_bit(read_pixel(mem, sf->wrap, sf->buffer.byte_xor, addr, 1), bit, lsb_first);
}

/* The byte of a mono source that holds bit (u, v), and the bit's place in it. */
static uint32_t
mono_byte(const blit_t *b, int u, int v, unsigned int *bit)
{
    return mono_byte_of(&b->op->source.surface.buffer, b->bit_pitch, u, v, bit);
}

/* The top 8 bits of each channel of a colour at RGB10, as RGB888. */
static uint32_t
top8_of(uint32_t w)
{
    return ((w >> 6) & 0xff0000) | ((w >> 4) & 0xff00) | ((w >> 2) & 0xff);
}

/* A channel c of 8 bits in n bits through the dither at (x, y), as the top n of 8 bits. */
static uint32_t
dithered(const gfx3d_dither_t *dither, unsigned int channel, uint32_t c, unsigned int n, int x, int y)
{
    const uint32_t v = c >> (8 - n);
    const uint32_t f = ((c << n) & 0xff) >> 5;

    if ((v < ((1u << n) - 1)) && ((dither->pattern[channel][f][y & 15] >> (x & 15)) & 1))
        return (v + 1) << (8 - n);
    return v << (8 - n);
}

/* A result at RGB10 in the destination format at pixel (x, y): each channel from its top 8 bits, through the dither
   where the format holds fewer, alpha 0. */
static inline uint32_t
narrowed(const blit_t *b, uint32_t w, int x, int y)
{
    const gfx3d_format_t format = b->op->dst.format;
    unsigned int         bits[3];
    const int            dither = b->op->dither && gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]);
    uint32_t             argb   = 0;

    if (format == GFX3D_FMT_ARGB2101010)
        return w & 0x3fffffff;
    if (format == GFX3D_FMT_XRGB8888_LOW2) /* each channel whole: its low two bits into the top byte */
        return top8_of(w) | ((w << 8) & 0x30000000) | ((w << 16) & 0x0c000000) | ((w << 24) & 0x03000000);
    for (unsigned int c = 0; c < 3; c++) {
        const uint32_t v = (w >> (22 - 10 * c)) & 0xff;

        argb |= (dither ? dithered(b->op->dither, 1 + c, v, bits[c], x, y) : v) << (16 - 8 * c);
    }
    return gfx3d_pack_color(format, argb);
}

/* A gradient's colour at pixel i, j of its rectangle, as ARGB8888. */
static uint32_t
gradient_at(const gfx3d_blit_source_t *src, uint32_t i, uint32_t j)
{
    uint32_t argb = 0;

    for (unsigned int c = 0; c < 4; c++)
        argb |= iterated(src->start[c], src->slope_x[c], src->slope_y[c], i, j) << (24 - 8 * c);
    return argb;
}

/* Whether a source converts 4:2:2 pairs, a pixel reading its pair's other texel too. */
static int
reads_pairs(const gfx3d_blit_source_t *src)
{
    return (src->convert == GFX3D_CONVERT_CHANNELS)
        && ((src->surface.format == GFX3D_FMT_YUYV) || (src->surface.format == GFX3D_FMT_UYVY));
}

/* The low bytes of a value. */
static uint32_t
low_bytes(unsigned int bytes)
{
    return (bytes >= 4) ? 0xffffffff : ((1u << (8 * bytes)) - 1);
}

/* Whether a combine leaves each channel of the texel as it is. */
static int
passes_texel(const gfx3d_combine_t *c)
{
    return (c->a.source == GFX3D_SOURCE_TEXEL) && !c->a.alpha && !c->a.complement && (c->b.source == GFX3D_SOURCE_ZERO)
        && !c->b.complement && (c->c.source == GFX3D_SOURCE_ZERO) && c->c.complement && (c->d.source == GFX3D_SOURCE_ZERO)
        && !c->d.complement && !c->signed_add && !c->scale && !c->invert;
}

/* Each byte of a and b weighed, b by f of 256 and a by the rest, as the source's filter weighs them by 8 bits. */
static inline uint32_t
weighed_texels(const gfx3d_blit_source_t *src, uint32_t a, uint32_t b, uint32_t f)
{
    uint32_t out = 0;

    if (!src->round)
        return gfx3d_lerp_argb(a, b, f);
    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= ((((a >> sh) & 0xff) * (256 - f) + ((b >> sh) & 0xff) * f + 128) >> 8) << sh;
    return out;
}

/* Each byte of a, b, c and d weighed in one sum, b by fx, c by fy and d by both of 256, rounded once (round_once). */
static uint32_t
weighed_once(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t fx, uint32_t fy)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= ((((a >> sh) & 0xff) * (256 - fx) * (256 - fy) + ((b >> sh) & 0xff) * fx * (256 - fy)
                 + ((c >> sh) & 0xff) * (256 - fx) * fy + ((d >> sh) & 0xff) * fx * fy + 32768)
                >> 16)
            << sh;
    return out;
}

/* S and K of a surface at pixel i, j of rectangle r, by BYTES or CHANNELS and a filter of 8 bits along x first. A
   plain source, of steps not held, a filter that rounds down and its raw texel for K, samples with that arithmetic
   alone, which the compiler keeps apart from the rest. */
__attribute__((always_inline)) static inline void
sample_surface(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out, const int plain)
{
    const gfx3d_blit_source_t *src      = &b->op->source;
    const int                  channels = src->convert == GFX3D_CONVERT_CHANNELS;
    int                        u;
    int                        v;
    uint32_t                   c;

    nearest_at(b, r, i, j, out, plain, &u, &v);
    c = channels ? converted(b, u, v, out->k) : out->k;
    if (src->filter == GFX3D_FILTER_LINEAR) { /* along x on both rows, then between them */
        const int      u1 = (plain || !src->x.clamp) ? next_texel(&src->x, u) : held_next(&src->x, r->src_x, i);
        const int      v1 = (plain || !src->y.clamp) ? next_texel(&src->y, v) : held_next(&src->y, r->src_y, j);
        const uint32_t wx = plain ? plain_weight(&src->x, i) : weight_at(&src->x, i);
        const uint32_t wy = plain ? plain_weight(&src->y, j) : weight_at(&src->y, j);

        if (plain)
            c = gfx3d_lerp_argb(gfx3d_lerp_argb(c, texel(b, u1, v), wx), gfx3d_lerp_argb(texel(b, u, v1), texel(b, u1, v1), wx), wy);
        else if (src->round && src->round_once)
            c = weighed_once(c, texel(b, u1, v), texel(b, u, v1), texel(b, u1, v1), wx, wy);
        else
            c = weighed_texels(src, weighed_texels(src, c, texel(b, u1, v), wx),
                               weighed_texels(src, texel(b, u, v1), texel(b, u1, v1), wx), wy);
    }
    surface_sampled(b, c, i, j, out, plain, channels);
}

static void
surface_at(const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out)
{
    if (b->plain)
        sample_surface(b, r, i, j, out, 1);
    else if (b->scaled)
        gfx3d_blit_sample_scaled(b, r, i, j, out);
    else
        sample_surface(b, r, i, j, out, 0);
}

/* S and K of a solid source of value at pixel i, j of rectangle r. */
static void
solid_at(const blit_t *b, uint32_t value, const gfx3d_blit_rect_t *r, uint32_t i, uint32_t j, sample_t *out)
{
    out->stores = 1;
    out->argb   = 0;
    out->s      = b->triples ? triple_byte(b, value, (int) ((uint32_t) r->left + i)) : value;
    out->k      = out->s;
    if (b->blends) /* at factor bits: the sample S's top 8 bits, alpha FFh */
        out->argb = blend_source(b, 0xff000000 | top8_of(out->s), i, j);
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
            solid_at(b, src->value, r, i, j, out);
            return;
        case GFX3D_BLIT_SRC_SURFACE:
            surface_at(b, r, i, j, out);
            return; /* its K is the raw texel */
        case GFX3D_BLIT_SRC_MONO:
            addr        = mono_byte(b, texel_at(&src->x, r->src_x, i), texel_at(&src->y, r->src_y, j), &bit);
            out->stores = mono_pixel(mono_bit(read_pixel(b->src_mem, wrap, src->surface.buffer.byte_xor, addr, 1), bit, src->lsb_first),
                                     src->foreground, src->background, src->transparent, &out->s);
            break;
        case GFX3D_BLIT_SRC_GRADIENT:
            out->argb = gradient_at(src, i, j);
            if (b->packs) { /* the colour, into 4:2:2 Y, U and V, which the pixel packs, and K it too */
                out->s     = b->pairs ? gfx3d_rgb_yuv(b->to_yuv, out->argb) : out->argb;
                out->color = SAMPLE_COLOR | SAMPLE_COLOR_K;
            } else
                out->s = b->wide ? rgb10_of(out->argb) : gfx3d_pack_color(b->op->dst.format, out->argb);
            break;
        default:
            out->s = 0;
            break;
    }
    out->k = out->s;
    if (b->blends) /* at factor bits: the sample S's top 8 bits, alpha FFh, but a gradient's own colour */
        out->argb = blend_source(b, (src->kind == GFX3D_BLIT_SRC_GRADIENT) ? out->argb : (0xff000000 | top8_of(out->s)), i, j);
}

/* The selector's bit at pixel (x, y), i, j of rectangle r. */
static uint32_t
selector_bit(const blit_t *b, const gfx3d_blit_rect_t *r, int x, int y, uint32_t i, uint32_t j)
{
    const gfx3d_blit_select_t *sel = &b->op->select;
    const gfx3d_pattern_t     *pat = &b->op->pattern;
    uint32_t                   c;
    uint32_t                   row;

    if (sel->kind == GFX3D_SELECT_PATTERN) {
        if (pat->kind != GFX3D_PATTERN_MONO)
            return 1;
        c   = pattern_column(pat, pattern_x(b, x));
        row = pattern_row(pat, y);
        return mono_string(pat) ? mono_bit(pat->rows[(row + c) >> 5], (row + c) & 31, pat->lsb_first)
                                : mono_bit(pat->rows[row], c, pat->lsb_first);
    }
    return surface_bit(b->sel_mem, &sel->surface, b->sel_bit_pitch, sel->lsb_first, texel_at(&sel->x, r->sel_x, i),
                       texel_at(&sel->y, r->sel_y, j));
}

/* The boundary's bit at pixel (x, y) of rectangle r. */
static uint32_t
boundary_bit(const blit_t *b, const gfx3d_blit_rect_t *r, int x, int y)
{
    const gfx3d_blit_boundary_t *bnd = &b->op->boundary;

    return surface_bit(b->bnd_mem, &bnd->surface, b->bnd_bit_pitch, bnd->lsb_first,
                       texel_at(&bnd->x, r->src_x, (uint32_t) x - (uint32_t) r->left),
                       texel_at(&bnd->y, r->src_y, (uint32_t) y - (uint32_t) r->top));
}

/* Whether a pixel of boundary bit bit draws, *running the running bit before it, which it leaves after it. */
static int
boundary_draws(const blit_t *b, uint32_t bit, int *running)
{
    const int was = *running;

    *running ^= (int) bit;
    return (was || *running) && !(b->op->boundary.last_edge_off && bit && was);
}

/* P at (x, y) as the blit's rectangles take it, under GFX3D_SELECT_PATTERN never transparent (pattern_at gives the
   background where it stores nothing); 0 when it stores nothing. */
static int
pattern_of(const blit_t *b, int x, int y, uint32_t *p)
{
    return pattern_at(&b->op->pattern, pattern_x(b, x), y, p) || (b->selects && (b->op->select.kind == GFX3D_SELECT_PATTERN));
}

/* P, S and K at pixel (x, y) of rectangle r under the selector: P never transparent there, S and K those of the
   branch the selector's bit picks, which stands for the outcome a ROP would take. 0 when P stores nothing. */
static int
selected_at(const blit_t *b, const gfx3d_blit_rect_t *r, int x, int y, uint32_t *p, sample_t *out)
{
    const uint32_t             i      = (uint32_t) x - (uint32_t) r->left;
    const uint32_t             j      = (uint32_t) y - (uint32_t) r->top;
    const gfx3d_blit_branch_t *branch = &b->op->select.branch[selector_bit(b, r, x, y, i, j)];

    if (!pattern_of(b, x, y, p))
        return 0;
    switch (branch->source) {
        case GFX3D_BRANCH_SOURCE:
            source_at(b, r, i, j, out);
            break;
        default:
            out->s      = (branch->source == GFX3D_BRANCH_PATTERN) ? *p
                                                                   : (b->triples ? triple_byte(b, branch->value, x) : branch->value);
            out->k      = out->s;
            out->argb   = 0;
            out->stores = 1;
            out->color  = 0;
            break;
    }
    out->branch = (uint8_t) (branch - b->op->select.branch);
    return 1;
}

/* A factor of the blend at n bits, 2^n for one, on the channel at shift sh (24 the alpha) of the source s and the
   destination d as ARGB8888: its top n bits, all ones counting one, an inverse one less them. */
static uint32_t
factor_at(gfx3d_blend_t f, uint32_t s, uint32_t d, unsigned int sh, unsigned int n)
{
    const uint32_t one     = 1u << n;
    const int      inverse = (f == GFX3D_BLEND_INV_SRC_COLOR) || (f == GFX3D_BLEND_INV_SRC_ALPHA) || (f == GFX3D_BLEND_INV_DST_ALPHA)
        || (f == GFX3D_BLEND_INV_DST_COLOR);
    uint32_t       x;

    switch (f) {
        case GFX3D_BLEND_ZERO:
            return 0;
        case GFX3D_BLEND_ONE:
            return one;
        case GFX3D_BLEND_SRC_COLOR:
        case GFX3D_BLEND_INV_SRC_COLOR:
            x = (s >> sh) & 0xff;
            break;
        case GFX3D_BLEND_SRC_ALPHA:
        case GFX3D_BLEND_INV_SRC_ALPHA:
            x = s >> 24;
            break;
        case GFX3D_BLEND_DST_ALPHA:
        case GFX3D_BLEND_INV_DST_ALPHA:
            x = d >> 24;
            break;
        case GFX3D_BLEND_DST_COLOR:
        case GFX3D_BLEND_INV_DST_COLOR:
            x = (d >> sh) & 0xff;
            break;
        default: /* SRC_ALPHA_SATURATE */
            x = ((s >> 24) < (255 - (d >> 24))) ? (s >> 24) : (255 - (d >> 24));
            x = (sh == 24) ? 255 : x;
            break;
    }
    x >>= 8 - n;
    x = (x == (one - 1)) ? one : x;
    return inverse ? (one - x) : x;
}

/* The source alpha a blend weighs by: at its factor bits where it has them, narrowed into the destination's red bits
   through its alpha dither first where it weighs at the destination's bits, there as the top bits of 8 at (x, y). */
static uint32_t
weighed_alpha(const blit_t *b, const sample_t *sample, int x, int y, uint32_t *narrow)
{
    const gfx3d_blit_blend_t *bl = &b->op->blend;
    uint32_t                  a  = sample->argb >> 24;
    unsigned int              bits[3];

    if (b->bits && bl->at_destination && gfx3d_dither_bits(b->op->dst.format, &bits[0], &bits[1], &bits[2]))
        a = bl->alpha_dither ? dithered(bl->alpha_dither, 0, a, bits[0], x, y) : ((a >> (8 - bits[0])) << (8 - bits[0]));
    if (narrow)
        *narrow = a;
    return b->bits ? (a >> (8 - bl->factor_bits)) : a;
}

/* Whether a pixel's source alpha, as the blend weighs by it, is not 0; with no blend, 1. */
static int
lit(const blit_t *b, const sample_t *sample, int x, int y)
{
    return !b->blends || (weighed_alpha(b, sample, x, y, NULL) != 0);
}

/* A channel c of 8 bits at n of them, through the dither at (x, y) where set and n is under 8, as the top n bits of
   8. */
static uint32_t
narrow_channel(const gfx3d_dither_t *dither, unsigned int channel, uint32_t c, unsigned int n, int x, int y)
{
    return (dither && (n < 8)) ? dithered(dither, channel, c, n, x, y) : ((c >> (8 - n)) << (8 - n));
}

/* S at RGB10 narrowed into the destination format through the dither and blended there with D, as stored, at the
   blend's factor bits: the result as the destination format stores it. */
static uint32_t
blended_at_destination(const blit_t *b, const sample_t *sample, uint32_t d, int x, int y)
{
    const gfx3d_blit_blend_t *bl     = &b->op->blend;
    const gfx3d_format_t      format = b->op->dst.format;
    const unsigned int        n      = bl->factor_bits;
    const uint32_t            one    = 1u << n;
    const uint32_t            du     = gfx3d_unpack_color(format, d, NULL);
    unsigned int              bits[3];
    uint32_t                  src;
    uint32_t                  dst = du & 0xff000000;
    uint32_t                  out = 0;

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        bits[0] = bits[1] = bits[2] = 8;
    weighed_alpha(b, sample, x, y, &src);
    src <<= 24;
    for (unsigned int c = 0; c < 3; c++) { /* S and D at the channel's bits, as the top bits of 8 */
        const unsigned int sh = 16 - 8 * c;

        src |= narrow_channel(b->op->dither, 1 + c, (top8_of(sample->s) >> sh) & 0xff, bits[c], x, y) << sh;
        dst |= ((((du >> sh) & 0xff) >> (8 - bits[c])) << (8 - bits[c])) << sh;
    }
    for (unsigned int c = 0; c < 3; c++) {
        const unsigned int sh  = 16 - 8 * c;
        const int32_t      top = (int32_t) (1u << bits[c]) - 1;
        const int32_t      sv  = (int32_t) (((src >> sh) & 0xff) >> (8 - bits[c]));
        const int32_t      dv  = (int32_t) (((dst >> sh) & 0xff) >> (8 - bits[c]));
        const int32_t      fs  = (int32_t) factor_at(bl->src, src, dst, sh, n);
        const int32_t      fd  = (int32_t) factor_at(bl->dst, src, dst, sh, n);
        int32_t            v;

        if ((fs == (int32_t) one) && !fd)
            v = sv;
        else if (!fs && (fd == (int32_t) one))
            v = dv;
        else {
            switch (bl->op) {
                case GFX3D_BLEND_OP_SUBTRACT:
                    v = sv * fs - dv * fd;
                    break;
                case GFX3D_BLEND_OP_REVERSE_SUBTRACT:
                    v = dv * fd - sv * fs;
                    break;
                case GFX3D_BLEND_OP_MIN:
                    v = ((sv < dv) ? sv : dv) << n;
                    break;
                case GFX3D_BLEND_OP_MAX:
                    v = ((sv > dv) ? sv : dv) << n;
                    break;
                default:
                    v = sv * fs + dv * fd;
                    break;
            }
            v = (v < 0) ? 0 : (v >> n);
            v = (v > top) ? top : v;
        }
        out |= (uint32_t) v << (sh + 8 - bits[c]);
    }
    return gfx3d_pack_color(format, out);
}

/* S at RGB10 blended with D, d as stored and dw at RGB10, at the blend's factor bits. */
static uint32_t
blended_at_bits(const blit_t *b, const sample_t *sample, uint32_t d, uint32_t dw)
{
    const gfx3d_blit_blend_t *bl  = &b->op->blend;
    const unsigned int        n   = bl->factor_bits;
    const uint32_t            one = 1u << n;
    const uint32_t            src = (sample->argb & 0xff000000) | top8_of(sample->s);
    const uint32_t            dst = (gfx3d_unpack_color(b->op->dst.format, d, NULL) & 0xff000000) | top8_of(dw);
    uint32_t                  out = 0;

    for (unsigned int c = 0; c < 3; c++) {
        const unsigned int sh = 16 - 8 * c;  /* the channel in ARGB8888 */
        const unsigned int at = 20 - 10 * c; /* and at RGB10 */
        const int32_t      s8 = (int32_t) ((src >> sh) & 0xff);
        const int32_t      d8 = (int32_t) ((dst >> sh) & 0xff);
        const int32_t      fs = (int32_t) factor_at(bl->src, src, dst, sh, n);
        const int32_t      fd = (int32_t) factor_at(bl->dst, src, dst, sh, n);
        int32_t            v;

        if ((fs == (int32_t) one) && !fd) /* S alone, its top bits again below them */
            v = (s8 << 2) | (s8 >> 6);
        else if (!fs && (fd == (int32_t) one))
            v = (int32_t) ((dw >> at) & 0x3ff);
        else {
            switch (bl->op) {
                case GFX3D_BLEND_OP_SUBTRACT:
                    v = s8 * fs - d8 * fd;
                    break;
                case GFX3D_BLEND_OP_REVERSE_SUBTRACT:
                    v = d8 * fd - s8 * fs;
                    break;
                case GFX3D_BLEND_OP_MIN:
                    v = ((s8 < d8) ? s8 : d8) << n;
                    break;
                case GFX3D_BLEND_OP_MAX:
                    v = ((s8 > d8) ? s8 : d8) << n;
                    break;
                default:
                    v = s8 * fs + d8 * fd;
                    break;
            }
            v = (v < 0) ? 0 : ((v * 4) >> n); /* back from 2^n to 10 bits, held */
            v = (v > 0x3ff) ? 0x3ff : v;
        }
        out |= (uint32_t) v << at;
    }
    return out;
}

/* S blended with D at pixel (x, y), d as stored and dw at the blit's precision: at factor bits, at RGB10 or at the
   destination's bits widened, or as the 3D blend unit blends a pixel with the destination, packed, or at RGB10
   widened; a sample a blit that packs has blended already as it is. */
static inline uint32_t
blended(const blit_t *b, const sample_t *sample, uint32_t d, uint32_t dw, int x, int y)
{
    const gfx3d_blit_blend_t *bl     = &b->op->blend;
    const gfx3d_format_t      format = b->op->dst.format;
    uint32_t                  argb;

    if (b->packs && (sample->color & SAMPLE_BLENDED)) /* a blit that packs sets color on every sample */
        return sample->s;
    if (b->bits && bl->at_destination)
        return widened(format, blended_at_destination(b, sample, d, x, y));
    if (b->bits)
        return blended_at_bits(b, sample, d, dw);
    argb = blit_blend(bl, sample->argb, gfx3d_unpack_color(format, d, NULL));
    return b->wide ? rgb10_of(argb) : gfx3d_pack_color(format, argb);
}

/* The bits of a destination pixel. */
static inline unsigned int
pixel_bits(const blit_t *b)
{
    return b->sub ? b->sub : (8 * b->bytes);
}

/* (s + d) / 2, or (s + d + 1) / 2 with round, of a pixel of bits bits in the pieces breaks ends, as
   GFX3D_BLIT_STORE_AVERAGE says. */
static uint32_t
average(uint32_t s, uint32_t d, uint32_t breaks, int round, unsigned int bits)
{
    const uint32_t ends = breaks | (1u << (bits - 1));
    uint32_t       r    = 0;
    unsigned int   lo   = 0;

    for (unsigned int i = 0; i < bits; i++) {
        if ((ends >> i) & 1) {
            const uint64_t m = (UINT64_C(1) << (i + 1 - lo)) - 1;

            r |= (uint32_t) (((((uint64_t) s >> lo) & m) + (((uint64_t) d >> lo) & m) + (uint64_t) round) >> 1) << lo;
            lo = i + 1;
        }
    }
    return r;
}

/* Whether a key is on and matches v. A key that is off costs the pixel step no compare, whether or not the compiler
   inlines gfx3d_color_key_matches there. */
static inline int
keyed(const gfx3d_color_key_t *key, uint32_t v)
{
    return (key->mode != GFX3D_KEY_OFF) && gfx3d_color_key_matches(key, v);
}

/* Draws pixel (x, y) with its P, S and K, and chosen, when not NULL, in place of a GFX3D_BLIT_STORE_ROP outcome. */
static void
blit_pixel(const blit_t *b, int x, int y, uint32_t p, const sample_t *sample, const gfx3d_blit_outcome_t *chosen)
{
    const gfx3d_blit_t         *op   = b->op;
    const int                   wrap = op->dst.wrap;
    const gfx3d_blit_outcome_t *outcome;
    uint32_t                    addr;
    uint32_t                    d;
    uint32_t                    dw; /* D at the blit's precision */
    uint32_t                    r;
    uint32_t                    mask;
    int                         source_match;

    if (!sample->stores)
        return;
    if (op->depth.enable) { /* the word written before D is read, which it may be */
        const uint32_t zaddr  = gfx3d_address(&op->depth.buffer, x, y, 2);
        const int      passed = gfx3d_compare(op->depth.func, op->depth.value,
                                              read_pixel(b->dst_mem, wrap, op->depth.buffer.byte_xor, zaddr, 2));
        const int      k      = passed * 2 + lit(b, sample, x, y);

        if (op->depth.writes[k])
            write_pixel(b->dst_mem, wrap, op->depth.buffer.byte_xor, zaddr, 2, op->depth.value);
        if (!op->depth.stores[k])
            return;
    }
    addr = place(&op->dst, b->bytes, b->sub, x, y);
    d    = read_pixel(b->dst_mem, wrap, op->dst.buffer.byte_xor, addr, b->bytes);
    if (b->sub)
        d = (d >> sub_shift(&op->dst, b->sub, x)) & b->ones;
    dw           = b->wide ? widened(op->dst.format, d) : d;
    source_match = (op->source.kind != GFX3D_BLIT_SRC_NONE) && keyed(&op->source_key, sample->k);
    outcome      = &op->outcome[source_match * 2 + keyed(&op->dest_key, dw)];
    if (chosen && (outcome->action == GFX3D_BLIT_STORE_ROP))
        outcome = chosen;
    switch (outcome->action) {
        case GFX3D_BLIT_STORE_NOTHING:
            return;
        case GFX3D_BLIT_STORE_KEY_XOR:
            r = sample->k ^ op->xor_value;
            break;
        case GFX3D_BLIT_STORE_AVERAGE:
            r = average(b->blends ? blended(b, sample, d, dw, x, y) : sample->s, dw, op->average_breaks, op->average_round,
                        pixel_bits(b));
            break;
        default:
            r = gfx3d_rop3(outcome->rop, p, b->blends ? blended(b, sample, d, dw, x, y) : sample->s, dw);
            break;
    }
    if (keyed(&op->result_key, r))
        return;
    if (b->wide)
        r = narrowed(b, r, x, y);
    r    = (r & ~op->result_clear) | op->result_set;
    mask = b->triples ? triple_byte(b, op->write_mask, x) : op->write_mask;
    r    = (r & mask) | (d & ~mask);
    if (b->sub) /* into its byte, read again, the rest of which stays */
        r = (read_pixel(b->dst_mem, wrap, op->dst.buffer.byte_xor, addr, 1) & ~(b->ones << sub_shift(&op->dst, b->sub, x)))
            | ((r & b->ones) << sub_shift(&op->dst, b->sub, x));
    write_pixel(b->dst_mem, wrap, op->dst.buffer.byte_xor, addr, b->bytes, r);
}

/* A colour at pixel (x, y) reduced to the destination as the blit's reduce says: diffused by its carry, dithered, or
   rounded or truncated, which ends the carry. */
static uint32_t
reduced(const blit_t *b, uint32_t argb, int x, int y)
{
    const gfx3d_reduce_t *rd     = &b->op->reduce;
    const gfx3d_format_t  format = b->op->dst.format;

    if (rd->diffuse)
        return gfx3d_diffused_color(format, rd->diffuse_row_reset, rd->red_max, b->carry, argb, y);
    if (rd->dither != GFX3D_DITHER_NONE)
        return gfx3d_dithered_color(format, rd->dither, rd->matrix, rd->red_max, argb, x, y);
    b->carry->valid = 0;
    return rd->round ? gfx3d_add_step_fraction(format, argb, 8) : argb; /* half a step: truncation rounds */
}

/* A colour sample of a blit that packs as the destination stores it: into 4:2:2 by its place in its pair (odd), into
   Y8 its to_yuv's Y, else packed. */
static uint32_t
packed_color(const blit_t *b, uint32_t color, unsigned int odd)
{
    const gfx3d_format_t format = b->op->dst.format;

    if (b->pairs)
        return gfx3d_pair_pixel(format, color, odd);
    return b->lumas ? ((gfx3d_rgb_yuv(b->to_yuv, color) >> 16) & 0xff) : gfx3d_pack_color(format, color);
}

/* Draws pixel (x, y) of a blit that packs. A colour sample is blended with D first where the blit blends, reduced and
   packed at the pixel, into 4:2:2 by its place in its pair, then drawn by the pixel step, whose blend takes it as it
   is. Out of line, so that neither the pixel step nor its callers keep a copy of a sample of their own. */
__attribute__((noinline)) static void
blit_packed_pixel(const blit_t *b, int x, int y, uint32_t p, const sample_t *sample, const gfx3d_blit_outcome_t *chosen)
{
    const gfx3d_blit_t  *op     = b->op;
    const gfx3d_format_t format = op->dst.format;
    const unsigned int   odd    = (unsigned int) x & 1;
    sample_t             packed = *sample;
    uint32_t             color  = sample->s;

    if (!sample->stores || !sample->color) {
        blit_pixel(b, x, y, p, sample, chosen);
        return;
    }
    packed.color = 0;
    if (b->blends) { /* D as it is held, before the depth test and the keys */
        const uint32_t d = read_pixel(b->dst_mem, op->dst.wrap, op->dst.buffer.byte_xor, place(&op->dst, b->bytes, 0, x, y), b->bytes);

        color        = blit_blend(&op->blend, sample->argb, b->pairs ? gfx3d_pair_color(format, d, odd) : gfx3d_unpack_color(format, d, NULL));
        packed.color = SAMPLE_BLENDED;
    }
    if (b->reduces)
        color = reduced(b, color, x, y);
    packed.s = packed_color(b, color, odd);
    /* K the pixel as stored, or a key-converted one S before the blend and the reduce */
    if (sample->color & SAMPLE_COLOR_KR)
        packed.k = packed.s;
    else if (sample->color & SAMPLE_COLOR_K)
        packed.k = packed_color(b, sample->s, odd);
    blit_pixel(b, x, y, p, &packed, chosen);
}

/* Draws pixel (x, y) of a sample by the pixel step, through blit_packed_pixel where the blit packs. */
__attribute__((always_inline)) static inline void
draw_pixel(const blit_t *b, int x, int y, uint32_t p, const sample_t *sample, const gfx3d_blit_outcome_t *chosen)
{
    if (UNLIKELY(b->packs))
        blit_packed_pixel(b, x, y, p, sample, chosen);
    else
        blit_pixel(b, x, y, p, sample, chosen);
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

/* The runs of x0 <= x < x1 of row y that the clip rectangles let through, in order; returns their number. */
static unsigned int
clip_runs(const gfx3d_blit_t *op, int y, int x0, int x1, gfx3d_clip_run_t runs[2 * GFX3D_MAX_CLIP_RECTS])
{
    if (op->clip_rects)
        return gfx3d_clip_runs(op->clip_rect, op->clip_rects, y, x0, x1, runs);
    runs[0].x0 = x0;
    runs[0].x1 = x1;
    return 1;
}

/* The n-th of lo <= v < hi in walk order. */
static int
walk(int lo, int hi, int64_t n, int reverse)
{
    return (int) (reverse ? ((int64_t) hi - 1 - n) : ((int64_t) lo + n));
}

/* The bits of a pixel of a format under a byte, I1's and I4's; 0 for whole bytes. */
static unsigned int
sub_bits(gfx3d_format_t format)
{
    return (format == GFX3D_FMT_I1) ? 1 : ((format == GFX3D_FMT_I4) ? 4 : 0);
}

/* Whether a blit's pixels under a byte draw, as gfx3d_surface_t says. */
static int
draws_sub(const blit_t *b)
{
    const gfx3d_blit_source_t *src = &b->op->source;

    if (b->sub && ((b->op->dst.buffer.layout != GFX3D_LAYOUT_ROWS) || b->wide || b->blends))
        return 0;
    return !b->src_sub
        || ((src->surface.buffer.layout == GFX3D_LAYOUT_ROWS) && (src->convert == GFX3D_CONVERT_BYTES) && (src->filter != GFX3D_FILTER_LINEAR));
}

/* What a blit draws with, into mem (NULL: none yet), on the generic path; 0 when its formats draw nothing. */
static int
blit_setup(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, blit_t *b)
{
    const gfx3d_blit_source_t *src = &op->source;

    memset(b, 0, offsetof(blit_t, rop)); /* which the raster operation path sets when it takes the blit */
    b->op        = op;
    b->dst_mem   = gfx3d_buffer_memory(mem, &op->dst.buffer);
    b->src_mem   = gfx3d_buffer_memory(mem, &src->surface.buffer);
    b->sub       = sub_bits(op->dst.format);
    b->src_sub   = (src->kind == GFX3D_BLIT_SRC_SURFACE) ? sub_bits(src->surface.format) : 0;
    b->bytes     = b->sub ? 1 : gfx3d_bytes_per_pixel(op->dst.format);
    b->src_bytes = b->src_sub ? 1 : gfx3d_bytes_per_pixel(src->surface.format);
    b->ones      = b->sub ? ((1u << b->sub) - 1) : low_bytes(b->bytes);
    b->bit_pitch = src->bit_pitch ? src->bit_pitch : ((uint64_t) src->surface.buffer.pitch * 8);
    b->selects       = op->select.kind != GFX3D_SELECT_NONE;
    b->sel_mem       = gfx3d_buffer_memory(mem, &op->select.surface.buffer);
    b->sel_bit_pitch = op->select.bit_pitch ? op->select.bit_pitch : ((uint64_t) op->select.surface.buffer.pitch * 8);
    b->bounds        = op->boundary.enable;
    b->bnd_mem       = gfx3d_buffer_memory(mem, &op->boundary.surface.buffer);
    b->bnd_bit_pitch = op->boundary.bit_pitch ? op->boundary.bit_pitch : ((uint64_t) op->boundary.surface.buffer.pitch * 8);
    b->triples       = op->triples.enable;
    b->yuv           = converts(src) ? gfx3d_yuv_matrix_of(&src->yuv) : &src->yuv;
    b->pairs         = (op->dst.format == GFX3D_FMT_YUYV) || (op->dst.format == GFX3D_FMT_UYVY);
    b->wide      = (op->precision == GFX3D_BLIT_RGB10) && !b->pairs;
    b->bits      = b->wide && op->blend.enable && op->blend.factor_bits;
    b->blends        = op->blend.enable && ((src->kind == GFX3D_BLIT_SRC_SURFACE) || b->bits) && !b->selects
        && (!b->pairs || converts(src));
    b->weighs    = b->blends && !b->bits && !passes_texel(&op->blend.rgb);
    b->scaled        = gfx3d_blit_setup_scaled(mem, b);
    b->plain         = !src->x.clamp && !src->y.clamp && !src->round && !src->key_converted && !b->scaled;
    b->path          = b->selects ? PATH_SELECTED : PATH_GENERIC;
    return b->bytes && (b->src_bytes || (src->kind != GFX3D_BLIT_SRC_SURFACE)) && draws_sub(b)
        && (!b->triples || ((gfx3d_bytes_per_pixel(op->dst.format) == 1) && !b->wide && !b->blends));
}

/* Whether a source reads memory. */
static int
reads_memory(const gfx3d_blit_source_t *src)
{
    return (src->kind == GFX3D_BLIT_SRC_SURFACE) || (src->kind == GFX3D_BLIT_SRC_MONO);
}

/* Whether two memories hold each address at the same byte, so that their addresses compare. */
static int
same_places(const gfx3d_memory_t *a, const gfx3d_memory_t *b)
{
    return (a->base == b->base) && (a->pages == b->pages) && (!a->pages || (a->page_shift == b->page_shift));
}

/* Whether the source reads memory the destination lies in. */
static int
reads_destination(const blit_t *b)
{
    const uintptr_t s = (uintptr_t) b->src_mem->base;
    const uintptr_t d = (uintptr_t) b->dst_mem->base;

    const uintptr_t k = (uintptr_t) b->sel_mem->base;
    const uintptr_t n = (uintptr_t) b->bnd_mem->base;
    const uintptr_t e = (uintptr_t) b->res_mem->base;

    return (reads_memory(&b->op->source) && (s < (d + b->dst_mem->size)) && (d < (s + b->src_mem->size)))
        || (b->selects && (b->op->select.kind == GFX3D_SELECT_MONO) && (k < (d + b->dst_mem->size)) && (d < (k + b->sel_mem->size)))
        || (b->bounds && (n < (d + b->dst_mem->size)) && (d < (n + b->bnd_mem->size)))
        || (b->residual && (e < (d + b->dst_mem->size)) && (d < (e + b->res_mem->size)));
}

/* The bytes a blit touches. */

/* The first and last bytes of pixels x0 to x1 of rows y0 to y1 of a buffer where its layout puts them; for a tiled
   one, of their tiles; for one in a Morton order, of all of it; for one in a swizzle, of the groups of bytes their
   blocks lie in. */
static void
layout_box(const gfx3d_buffer_t *buf, unsigned int bytes, int x0, int y0, int x1, int y1, uint32_t *first,
           uint32_t *last)
{
    const unsigned int tile = buf->log2_tile_width + buf->log2_tile_height;

    if (gfx3d_layout_morton(buf->layout)) {
        *first = buf->offset;
        *last  = (uint32_t) (buf->offset + gfx3d_morton_bytes(buf, bytes) - 1);
        return;
    }
    if (buf->layout == GFX3D_LAYOUT_SWIZZLE) {
        uint64_t begin;
        uint64_t end;

        gfx3d_buffer_span(buf, bytes, x0, y0, x1, y1, &begin, &end);
        *first = (uint32_t) begin;
        *last  = (uint32_t) (end - 1);
        return;
    }
    if (buf->layout != GFX3D_LAYOUT_TILES) {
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

/* layout_box, of whole 32-bit words where the buffer's bytes swap (byte_xor). */
static void
box_bytes(const gfx3d_buffer_t *buf, unsigned int bytes, int x0, int y0, int x1, int y1, uint32_t *first,
          uint32_t *last)
{
    layout_box(buf, bytes, x0, y0, x1, y1, first, last);
    if (buf->byte_xor) { /* whole 32-bit words, its bytes swapping within them */
        *first &= ~3u;
        *last |= 3u;
    }
}

/* box_bytes of pixels bytes wide, or of sub bits under a byte. */
static void
pixel_box(const gfx3d_buffer_t *buf, unsigned int bytes, unsigned int sub, int x0, int y0, int x1, int y1, uint32_t *first,
          uint32_t *last)
{
    if (sub)
        box_bytes(buf, 1, byte_column(x0, sub), y0, byte_column(x1, sub), y1, first, last);
    else
        box_bytes(buf, bytes, x0, y0, x1, y1, first, last);
}

/* Grows span by bytes first to last of a surface in memory of size bytes, or by all of them when all is set, the
   addresses wrap past 2^32 between, or the surface wraps and they cross the memory's end or cover it. */
static void
grow(span_t *span, const gfx3d_surface_t *sf, int all, uint32_t first, uint32_t last, uint32_t size)
{
    uint64_t lo = first;
    uint64_t hi = (uint64_t) last + 1;

    if (all || (last < first)) {
        lo = 0;
        hi = size;
    } else if (sf->wrap && size) {
        lo = first % size;
        hi = lo + (last - first) + 1;
        if (hi > size) {
            lo = 0;
            hi = size;
        }
    }
    hi = (hi < size) ? hi : size;
    if (lo >= hi)
        return;
    span->lo = (lo < span->lo) ? lo : span->lo;
    span->hi = (hi > span->hi) ? hi : span->hi;
}

/* Grows span by the bytes pixels x0 to x1 of rows y0 to y1 write, their depth words too. */
static void
grow_destination(span_t *span, const blit_t *b, int x0, int y0, int x1, int y1, uint32_t size)
{
    uint32_t first;
    uint32_t last;

    pixel_box(&b->op->dst.buffer, b->bytes, b->sub, x0, y0, x1, y1, &first, &last);
    grow(span, &b->op->dst, 0, first, last, size);
    if (b->op->depth.enable) {
        box_bytes(&b->op->depth.buffer, 2, x0, y0, x1, y1, &first, &last);
        grow(span, &b->op->dst, 0, first, last, size);
    }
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
        if (reads_pairs(src)) {
            u0 = (int) ((uint32_t) u0 & ~1u);
            u1 = (int) ((uint32_t) u1 | 1u);
        }
        if (converts(src) && (src->surface.format == GFX3D_FMT_YUV420))
            for (int k = 0; k < 2; k++) { /* and its chroma's */
                box_bytes(&src->chroma[k], 1, half(u0), half(v0), half(u1), half(v1), &first, &last);
                grow(span, &src->surface, 0, first, last, size);
            }
        if (b->filtered_yuv) { /* and the pairs its chroma reads */
            int p0;
            int p1;

            if (gfx3d_blit_chroma_pairs(b, r, x0, x1, &p0, &p1)) {
                box_bytes(&src->surface.buffer, 4, p0, v0, p1, v1, &first, &last);
                grow(span, &src->surface, 0, first, last, size);
            } else
                grow(span, &src->surface, 1, 0, 0, size);
        }
        pixel_box(&src->surface.buffer, b->src_bytes, b->src_sub, u0, v0, u1, v1, &first, &last);
    } else if (known && (src->surface.buffer.layout == GFX3D_LAYOUT_TILES))
        box_bytes(&src->surface.buffer, 1, byte_column(u0, 1), v0, byte_column(u1, 1), v1, &first, &last);
    else if (known) {
        first = mono_byte(b, u0, v0, &bit);
        last  = mono_byte(b, u1, v1, &bit);
    }
    grow(span, &src->surface, !known, first, last, size);
}

/* Grows span by the bytes of mono bits in a surface, rows bit_pitch bits apart, read at steps sx and sy from (u, v)
   for pixels i0 to i1 of rows j0 to j1 from a rectangle's top left. */
static void
grow_bits(span_t *span, const gfx3d_surface_t *sf, uint64_t bit_pitch, const gfx3d_step_t *sx, const gfx3d_step_t *sy,
          int u, int v, uint32_t i0, uint32_t i1, uint32_t j0, uint32_t j1, uint32_t size)
{
    uint32_t     first = 0;
    uint32_t     last  = 0;
    unsigned int bit;
    int          u0;
    int          v0;
    int          u1;
    int          v1;
    const int    known = texel_range(sx, u, i0, i1, &u0, &u1) && texel_range(sy, v, j0, j1, &v0, &v1);

    if (known && (sf->buffer.layout == GFX3D_LAYOUT_TILES))
        box_bytes(&sf->buffer, 1, byte_column(u0, 1), v0, byte_column(u1, 1), v1, &first, &last);
    else if (known) {
        first = mono_byte_of(&sf->buffer, bit_pitch, u0, v0, &bit);
        last  = mono_byte_of(&sf->buffer, bit_pitch, u1, v1, &bit);
    }
    grow(span, sf, !known, first, last, size);
}

/* Grows span by the bytes of its surface a rectangle's selector reads under GFX3D_SELECT_MONO. */
static void
grow_selector(span_t *span, const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t size)
{
    const gfx3d_blit_select_t *sel = &b->op->select;
    int                        x0;
    int                        y0;
    int                        x1;
    int                        y1;

    if (!b->selects || (sel->kind != GFX3D_SELECT_MONO) || !clipped(b->op, r, &x0, &y0, &x1, &y1))
        return;
    grow_bits(span, &sel->surface, b->sel_bit_pitch, &sel->x, &sel->y, r->sel_x, r->sel_y, (uint32_t) x0 - (uint32_t) r->left,
              (uint32_t) (x1 - 1) - (uint32_t) r->left, (uint32_t) y0 - (uint32_t) r->top, (uint32_t) (y1 - 1) - (uint32_t) r->top, size);
}

/* Grows span by the bytes of its surface a rectangle's boundary reads: of its clipped rows, every pixel. */
static void
grow_boundary(span_t *span, const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t size)
{
    const gfx3d_blit_boundary_t *bnd = &b->op->boundary;
    int                          x0;
    int                          y0;
    int                          x1;
    int                          y1;

    if (!b->bounds || !clipped(b->op, r, &x0, &y0, &x1, &y1))
        return;
    grow_bits(span, &bnd->surface, b->bnd_bit_pitch, &bnd->x, &bnd->y, r->src_x, r->src_y, 0,
              (uint32_t) r->right - (uint32_t) r->left - 1, (uint32_t) y0 - (uint32_t) r->top, (uint32_t) (y1 - 1) - (uint32_t) r->top,
              size);
}

/* Grows span by the bytes of its surface a rectangle's residual reads. */
static void
grow_residual(span_t *span, const blit_t *b, const gfx3d_blit_rect_t *r, uint32_t size)
{
    const gfx3d_blit_residual_t *res   = &b->op->source.residual;
    uint32_t                     first = 0;
    uint32_t                     last  = 0;
    int                          x0;
    int                          y0;
    int                          x1;
    int                          y1;
    int                          u0;
    int                          v0;
    int                          u1;
    int                          v1;

    if (!b->residual || !clipped(b->op, r, &x0, &y0, &x1, &y1))
        return;
    if (texel_range(&res->x, 0, (uint32_t) x0 - (uint32_t) r->left, (uint32_t) (x1 - 1) - (uint32_t) r->left, &u0, &u1)
        && texel_range(&res->y, 0, (uint32_t) y0 - (uint32_t) r->top, (uint32_t) (y1 - 1) - (uint32_t) r->top, &v0, &v1)) {
        box_bytes(&res->surface.buffer, 2, u0, v0, u1, v1, &first, &last);
        grow(span, &res->surface, 0, first, last, size);
    } else
        grow(span, &res->surface, 1, 0, 0, size);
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

/* Whether a rectangle's source may read bytes the rectangle writes. */
static int
reads_written(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int y0, int x1, int y1)
{
    span_t d = no_span;
    span_t s = no_span;

    if (!same_places(b->src_mem, b->dst_mem))
        return 1; /* other memories over the same bytes, or the same bytes in other places */
    grow_destination(&d, b, x0, y0, x1 - 1, y1 - 1, b->dst_mem->size);
    grow_source(&s, b, r, x0, y0, x1 - 1, y1 - 1, b->src_mem->size);
    return (d.lo < s.hi) && (s.lo < d.hi);
}

/* Whether walking a rectangle in address order, back to front when it writes above where it reads, has every pixel
   read its texel before a pixel writes over it: the texel alone at unit steps, between untiled, unswizzled buffers of one
   pitch and pixel size of whole bytes whose rows do not overlap, neither wrapping nor running past 2^32; *reverse
   the order. */
static int
address_order(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int y0, int x1, int y1, int *reverse)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    const gfx3d_buffer_t      *db  = &b->op->dst.buffer;
    const gfx3d_buffer_t      *sb  = &src->surface.buffer;
    const uint64_t             row = (uint64_t) ((int64_t) x1 - x0) * b->bytes;
    const uint64_t             len = (uint64_t) ((int64_t) y1 - y0 - 1) * db->pitch + row;
    uint32_t                   d;
    uint32_t                   s;

    if ((src->kind != GFX3D_BLIT_SRC_SURFACE) || reads_pairs(src) || !unit_step(&src->x) || !unit_step(&src->y)
        || !same_places(b->src_mem, b->dst_mem) || (b->src_bytes != b->bytes) || b->sub || b->src_sub
        || (db->layout == GFX3D_LAYOUT_TILES) || (sb->layout == GFX3D_LAYOUT_TILES) || (db->layout == GFX3D_LAYOUT_SWIZZLE)
        || (sb->layout == GFX3D_LAYOUT_SWIZZLE) || (db->pitch != sb->pitch) || b->op->dst.wrap || src->surface.wrap || (row > db->pitch))
        return 0;
    d = gfx3d_address(db, x0, y0, b->bytes);
    s = gfx3d_address(sb, column_of(b, r, x0), row_of(b, r, y0), b->bytes);
    if ((((uint64_t) d + len) > ((uint64_t) 1 << 32)) || (((uint64_t) s + len) > ((uint64_t) 1 << 32)))
        return 0;
    *reverse = d > s;
    return 1;
}

/* The fast paths' predicates. */

/* What outcome leaves in a D of d. */
static uint32_t
outcome_store(const blit_t *b, const gfx3d_blit_outcome_t *outcome, uint32_t p, uint32_t s, uint32_t k, uint32_t d)
{
    const uint32_t mask = b->op->write_mask;
    uint32_t       r;

    switch (outcome->action) {
        case GFX3D_BLIT_STORE_NOTHING:
            return d;
        case GFX3D_BLIT_STORE_KEY_XOR:
            r = k ^ b->op->xor_value;
            break;
        case GFX3D_BLIT_STORE_AVERAGE:
            r = average(s, d, b->op->average_breaks, b->op->average_round, pixel_bits(b));
            break;
        default:
            r = gfx3d_rop3(outcome->rop, p, s, d);
            break;
    }
    if (gfx3d_color_key_matches(&b->op->result_key, r))
        return d;
    r = (r & ~b->op->result_clear) | b->op->result_set;
    return (r & mask) | (d & ~mask);
}

/* What a pixel of P, S and K leaves whatever D holds: 1 when it stores *v, 0 when it keeps D, -1 when that depends
   on D. A raster operation, a key's xor and the mask work bit by bit, so D all clear and all set tell every bit's
   case. An average does not, its carries crossing bits, but each of its pieces grows with D's, so that it stores
   alike over those two only when it stores alike over every D, with all of a piece's bits kept: no result bits on
   the pixel. A destination key may pick either of two outcomes, which must then agree, and the result key sees a
   result only as a whole, so it may not read D. */
static int
fixed_store(const blit_t *b, uint32_t p, uint32_t s, uint32_t k, uint32_t *v)
{
    const gfx3d_blit_t *op    = b->op;
    const uint32_t      ones  = b->ones;
    const int           first = ((op->source.kind != GFX3D_BLIT_SRC_NONE) && gfx3d_color_key_matches(&op->source_key, k)) ? 2 : 0;
    const int           last  = first + (op->dest_key.mode != GFX3D_KEY_OFF);
    int                 kind  = -1;

    if (b->blends)
        return -1;
    for (int i = first; i <= last; i++) {
        const gfx3d_blit_outcome_t *outcome = &op->outcome[i];
        const int                   average = outcome->action == GFX3D_BLIT_STORE_AVERAGE;
        const uint32_t              lo      = outcome_store(b, outcome, p, s, k, 0) & ones;
        const uint32_t              hi      = outcome_store(b, outcome, p, s, k, ones) & ones;
        const int                   reads_d = average || ((outcome->action == GFX3D_BLIT_STORE_ROP) && (gfx3d_rop_operands(outcome->rop) & GFX3D_ROP_D));
        const int                   whole   = !reads_d
            || ((op->result_key.mode == GFX3D_KEY_OFF) && (!average || !((op->result_clear | op->result_set) & ones)));
        const int is = !whole ? -1 : ((lo == hi) ? 1 : ((!average && !lo && (hi == ones)) ? 0 : -1));

        if ((is < 0) || ((i > first) && ((is != kind) || (is && (lo != *v)))))
            return -1;
        kind = is;
        *v   = lo;
    }
    return kind;
}

/* Whether a pattern lets every pixel through. */
static int
opaque(const gfx3d_pattern_t *pat)
{
    return (pat->kind != GFX3D_PATTERN_MONO) || !pat->transparent;
}

/* Whether an outcome stores S as it is whatever P and D hold. */
static int
stores_source(const blit_t *b, const gfx3d_blit_outcome_t *outcome)
{
    const gfx3d_blit_t *op   = b->op;
    const uint32_t      ones = b->ones;

    return (outcome->action == GFX3D_BLIT_STORE_ROP) && (outcome->rop == 0xcc) && ((op->write_mask & ones) == ones)
        && !((op->result_clear | op->result_set) & ones) && (op->result_key.mode == GFX3D_KEY_OFF);
}

/* Whether both keys are off, so that outcome[0] decides every pixel. */
static int
keys_off(const gfx3d_blit_t *op)
{
    return (op->source_key.mode == GFX3D_KEY_OFF) && (op->dest_key.mode == GFX3D_KEY_OFF);
}

/* Whether a format packs its unpacked channels back to the bits they came from. */
static int
packs_back(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_RGB332:
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_RGB565:
        case GFX3D_FMT_ARGB4444:
        case GFX3D_FMT_RGB888:
        case GFX3D_FMT_ARGB8888:
        case GFX3D_FMT_RGBA8888:
            return 1;
        default:
            return 0;
    }
}

/* Whether an outcome leaves D as it is: nothing, or the raster operation that is D with no result bits on it. */
static int
stores_nothing(const blit_t *b, const gfx3d_blit_outcome_t *outcome)
{
    return (outcome->action == GFX3D_BLIT_STORE_NOTHING)
        || ((outcome->action == GFX3D_BLIT_STORE_ROP) && (outcome->rop == 0xaa)
            && !((b->op->result_clear | b->op->result_set) & b->ones));
}

/* Whether a surface's S is its raw nearest texel. */
static int
raw_texels(const blit_t *b)
{
    const gfx3d_blit_source_t *src = &b->op->source;

    if ((src->filter == GFX3D_FILTER_LINEAR) || b->blends || b->scaled || (b->src_bytes != b->bytes))
        return 0;
    return (src->convert == GFX3D_CONVERT_BYTES)
        || ((src->convert == GFX3D_CONVERT_CHANNELS) && (src->surface.format == b->op->dst.format) && packs_back(src->surface.format));
}

/* FILL: S fixed, the pattern opaque, and every P storing a value whatever D holds. */
static int
fills(blit_t *b)
{
    const gfx3d_blit_t *op = b->op;
    const uint32_t      s  = (op->source.kind == GFX3D_BLIT_SRC_SOLID) ? op->source.value : 0;

    if (!opaque(&op->pattern))
        return 0;
    if (op->result_key.mode != GFX3D_KEY_OFF) { /* the key sees each P whole: a solid pattern's foreground alone */
        if ((op->pattern.kind != GFX3D_PATTERN_SOLID) || (fixed_store(b, op->pattern.foreground, s, s, &b->value[0]) != 1))
            return 0;
        b->value[1] = b->value[0];
        b->value[2] = b->value[0];
        b->period   = 1;
        return 1;
    }
    if ((fixed_store(b, 0, s, s, &b->value[0]) != 1) || (fixed_store(b, 0xffffffff, s, s, &b->value[1]) != 1))
        return 0;
    /* bit by bit, a P's set bits store as P all set does and its clear bits as P all clear */
    b->period = ((op->pattern.kind == GFX3D_PATTERN_SOLID) || (b->value[0] == b->value[1]))
        ? 1
        : (1u << pattern_log2_width(&op->pattern));
    /* a solid P, or one that no bit of the store reads, stores one pixel everywhere; a pattern a pixel wide has a
       period of 1 too, but a pixel a row */
    b->value[2] = (op->pattern.foreground & b->value[1]) | (~op->pattern.foreground & b->value[0]);
    return 1;
}

/* MONO: bits at unit steps along x from untiled rows, P SOLID, each bit storing a value or nothing whatever D
   holds. */
static int
expands(blit_t *b)
{
    const gfx3d_blit_t        *op  = b->op;
    const gfx3d_blit_source_t *src = &op->source;

    if ((src->surface.buffer.layout == GFX3D_LAYOUT_TILES) || !unit_step(&src->x) || (op->pattern.kind != GFX3D_PATTERN_SOLID))
        return 0;
    for (int bit = 0; bit < 2; bit++) {
        const uint32_t s = bit ? src->foreground : src->background;

        b->stores[bit] = (!bit && src->transparent) ? 0 : fixed_store(b, op->pattern.foreground, s, s, &b->value[bit]);
        if (b->stores[bit] < 0)
            return 0;
    }
    return 1;
}

/* COPY and KEY_COPY: the raw texels at unit steps along x, every outcome the keys reach storing them as they are
   or nothing. */
static int
copies(blit_t *b)
{
    const gfx3d_blit_t *op = b->op;

    if (!raw_texels(b) || (op->source.x.step != 1) || (op->source.x.denominator > 1) || !opaque(&op->pattern))
        return 0;
    for (int k = 0; k < 4; k++) {
        const gfx3d_blit_outcome_t *outcome = &op->outcome[k];

        b->stores[k] = 0;
        if (((k & 2) && (op->source_key.mode == GFX3D_KEY_OFF)) || ((k & 1) && (op->dest_key.mode == GFX3D_KEY_OFF)))
            continue; /* never reached */
        if (!stores_nothing(b, outcome) && !stores_source(b, outcome))
            return 0;
        b->stores[k] = !stores_nothing(b, outcome);
    }
    return 1;
}

/* ROP: the raw texels at unit steps along x, or a fixed S; an opaque P; and every outcome the keys reach working
   bit by bit on P, S and D. */
static int
rops(blit_t *b)
{
    const gfx3d_blit_t *op      = b->op;
    const int           surface = op->source.kind == GFX3D_BLIT_SRC_SURFACE;
    gfx3d_color_key_t   none    = op->source_key;

    if (surface ? (!raw_texels(b) || (op->source.x.step != 1) || (op->source.x.denominator > 1))
                : ((op->source.kind != GFX3D_BLIT_SRC_SOLID) && (op->source.kind != GFX3D_BLIT_SRC_NONE)))
        return 0;
    none.mode    = GFX3D_KEY_OFF; /* no source has no K to match */
    b->rop.bytes = b->bytes;
    b->rop.keyed = !keys_off(op) || (op->result_key.mode != GFX3D_KEY_OFF);
    if (b->blends || !opaque(&op->pattern))
        return 0;
    gfx3d_blit_rop_key((op->source.kind == GFX3D_BLIT_SRC_NONE) ? &none : &op->source_key, &b->rop.source_key);
    gfx3d_blit_rop_key(&op->dest_key, &b->rop.dest_key);
    gfx3d_blit_rop_key(&op->result_key, &b->rop.result_key);
    for (int k = 0; k < 4; k++) {
        b->rop.outcome[k].stores = 0;
        if (((k & 2) && !b->rop.source_key.on) || ((k & 1) && !b->rop.dest_key.on))
            continue; /* never reached */
        if (!gfx3d_blit_rop_store(op, &op->outcome[k], b->ones, &b->rop.outcome[k]))
            return 0;
    }
    return 1;
}

/* STRETCH: same-format texels at 16.16 steps along x from untiled rows, stored as they are, as
   gfx3d_blit_stretch_row draws them: nearest texels of two or four bytes, or linear RGB 565 channels or four
   bytes. */
static int
stretches(const blit_t *b)
{
    const gfx3d_blit_t        *op  = b->op;
    const gfx3d_blit_source_t *src = &op->source;

    if ((src->surface.buffer.layout == GFX3D_LAYOUT_TILES) || (src->x.denominator != 65536) || !steps_forward(&src->x) || b->blends || !opaque(&op->pattern)
        || !keys_off(op) || !stores_source(b, &op->outcome[0]))
        return 0;
    if (src->filter != GFX3D_FILTER_LINEAR)
        return raw_texels(b) && ((b->bytes == 2) || (b->bytes == 4));
    if (src->round || b->scaled)
        return 0;
    if (b->bytes == 2)
        return (src->convert == GFX3D_CONVERT_CHANNELS) && (src->surface.format == GFX3D_FMT_RGB565)
            && (op->dst.format == GFX3D_FMT_RGB565);
    return (b->bytes == 4) && (b->src_bytes == 4)
        && ((src->convert == GFX3D_CONVERT_BYTES)
            || ((src->surface.format == GFX3D_FMT_ARGB8888) && (op->dst.format == GFX3D_FMT_ARGB8888)));
}

/* STEPPED: same-format nearest texels from untiled rows, stored as they are, at unheld steps along x that are not
   16.16, the stretch path's, nor a texel a pixel or none at all, which are a copy's and a still source's. */
static int
steps(const blit_t *b)
{
    const gfx3d_blit_t        *op  = b->op;
    const gfx3d_blit_source_t *src = &op->source;

    return (src->surface.buffer.layout != GFX3D_LAYOUT_TILES) && !src->x.clamp && (src->x.denominator > 1)
        && (src->x.denominator != 65536) && src->x.step && (src->x.step != src->x.denominator) && opaque(&op->pattern)
        && keys_off(op) && stores_source(b, &op->outcome[0]) && raw_texels(b);
}

/* Whether an axis steps a whole texel a pixel, or with still none at all, its steps not held. */
static int
whole_texels(const gfx3d_step_t *s, int still)
{
    const uint32_t den = (s->denominator > 1) ? s->denominator : 1;

    return !s->clamp && ((s->step == den) || (still && !s->step));
}

/* PREDICT: a Y8 plane from a Y8 plane by its channels, as MPEG motion compensation predicts a block: the nearest
   texels, or a linear filter of 8 bits rounded once, at whole or still steps, so that the filter's weights stay fixed
   along a row; a residual at whole or still steps at times; stored as they are or averaged with D. The source and the
   residual in rows, whose texels follow one another along a row however many it reads. Y8's channels are one grey,
   each taking the same sums, which packs back to it. A plain copy is the copy path's. */
static int
predicts(const blit_t *b)
{
    const gfx3d_blit_t          *op      = b->op;
    const gfx3d_blit_source_t   *src     = &op->source;
    const gfx3d_blit_residual_t *res     = &src->residual;
    const gfx3d_blit_outcome_t  *out     = &op->outcome[0];
    const int                    linear  = src->filter == GFX3D_FILTER_LINEAR;
    const int                    average = out->action == GFX3D_BLIT_STORE_AVERAGE;

    if ((op->dst.format != GFX3D_FMT_Y8) || (src->surface.format != GFX3D_FMT_Y8) || (src->convert != GFX3D_CONVERT_CHANNELS)
        || (src->surface.buffer.layout != GFX3D_LAYOUT_ROWS) || (!linear && !b->residual && !average) || b->blends || b->packs || src->bounded || src->zero_extend
        || src->key_converted || (src->key_taps != GFX3D_KEY_TAPS_NONE) || (src->alpha_mask != GFX3D_ALPHA_MASK_OFF)
        || !opaque(&op->pattern) || !keys_off(op) || (op->result_key.mode != GFX3D_KEY_OFF)
        || ((op->result_clear | op->result_set) & 0xff) || ((op->write_mask & 0xff) != 0xff))
        return 0;
    if (linear && (!src->round || !src->round_once || (src->weight_bits && (src->weight_bits != 8))))
        return 0;
    if (average ? (op->average_breaks & 0x7f) : ((out->action != GFX3D_BLIT_STORE_ROP) || (out->rop != 0xcc)))
        return 0;
    if (!whole_texels(&src->x, 1) || !whole_texels(&src->y, 1))
        return 0;
    return !b->residual
        || ((res->surface.buffer.layout == GFX3D_LAYOUT_ROWS) && whole_texels(&res->x, 1) && whole_texels(&res->y, 1));
}

/* Whether a line without a pattern of its own takes one P all along it from the blit's: a solid one, or one no
   outcome's ROP reads that stores at every pixel. */
static int
one_pattern_value(const gfx3d_blit_t *op)
{
    if (op->pattern.kind == GFX3D_PATTERN_SOLID)
        return 1;
    for (int k = 0; k < 4; k++)
        if ((op->outcome[k].action == GFX3D_BLIT_STORE_ROP) && (gfx3d_rop_operands(op->outcome[k].rop) & GFX3D_ROP_P))
            return 0;
    return opaque(&op->pattern);
}

/* Whether a line's pattern gives S and K, P then being the blit's. */
static int
gives_source(const gfx3d_line_pattern_t *pat)
{
    return pat && (pat->operand == GFX3D_LINE_SOURCE);
}

/* S and K at a line's pixel from a pattern that gives them, at index i of line_index: the blit's solid source's
   with the pattern's value; 0 where the pattern stores nothing. */
static int
line_source_at(const blit_t *b, const gfx3d_line_pattern_t *pat, unsigned int i, sample_t *out)
{
    uint32_t value;

    if (!line_pattern_value(pat, i, &value))
        return 0;
    solid_at(b, value, &line_source, 0, 0, out);
    return 1;
}

/* LINE: S and K fixed along the line, and each P of the pattern storing a value or nothing whatever D holds; without
   a pattern, or with one that gives each S and K, the blit's one P. */
static int
line_values(blit_t *b, const gfx3d_line_pattern_t *pat)
{
    const unsigned int count = !pat ? 1 : ((pat->kind == GFX3D_PATTERN_COLOR) ? 8 : ((pat->kind == GFX3D_PATTERN_MONO) ? 2 : 1));
    const int          gives = gives_source(pat);
    sample_t           sample;

    if (((b->op->order == GFX3D_BLIT_WALKED) && reads_memory(&b->op->source)) || ((!pat || gives) && !one_pattern_value(b->op)))
        return 0;
    /* the source as memory holds it before the line, which is how the line reads it; a colour into 4:2:2 packs at
       each pixel's place */
    source_at(b, &line_source, 0, 0, &sample);
    if (b->packs)
        return 0;
    for (unsigned int i = 0; i < count; i++) {
        uint32_t  p  = b->op->pattern.foreground;
        const int at = gives ? line_source_at(b, pat, i, &sample) : (pat ? line_pattern_value(pat, i, &p) : 1);

        b->stores[i] = (sample.stores && at) ? fixed_store(b, p, sample.s, sample.k, &b->value[i]) : 0;
        if (b->stores[i] < 0)
            return 0;
    }
    return 1;
}

/* How the blend path makes a sample's colour or alpha: as any combine, the texel's own, or the texel's weighed by
   the constant colour. */
typedef enum blend_mode_t {
    BLEND_ANY,
    BLEND_TEXEL,
    BLEND_WEIGHED
} blend_mode_t;

/* Whether a combine is texel * color0, channel by channel; in an alpha combine, the alphas. */
static int
weighs_by_color0(const gfx3d_combine_t *c, int alpha)
{
    return (c->a.source == GFX3D_SOURCE_TEXEL) && (alpha || !c->a.alpha) && !c->a.complement && (c->b.source == GFX3D_SOURCE_ZERO)
        && !c->b.complement && (c->c.source == GFX3D_SOURCE_COLOR0) && (alpha || !c->c.alpha) && !c->c.complement
        && (c->d.source == GFX3D_SOURCE_ZERO) && !c->d.complement && !c->signed_add && !c->scale && !c->invert;
}

static blend_mode_t
blend_mode_of(const gfx3d_combine_t *c, int alpha)
{
    return passes_texel(c) ? BLEND_TEXEL : (weighs_by_color0(c, alpha) ? BLEND_WEIGHED : BLEND_ANY);
}

/* BLEND: a surface's nearest texels in rows into rows, blended, every outcome a key reaches storing the blend or
   nothing, whatever P holds; the combines and the blend decided once. */
static int
blends_rows(blit_t *b)
{
    const gfx3d_blit_t        *op  = b->op;
    const gfx3d_blit_source_t *src = &op->source;
    const gfx3d_blit_blend_t  *bl  = &op->blend;

    if (!b->blends || b->scaled || (src->filter == GFX3D_FILTER_LINEAR) || src->bounded || (op->dst.buffer.layout != GFX3D_LAYOUT_ROWS)
        || (src->surface.buffer.layout != GFX3D_LAYOUT_ROWS) || !opaque(&op->pattern) || (op->dest_key.mode != GFX3D_KEY_OFF)
        || !stores_source(b, &op->outcome[0])
        || ((op->source_key.mode != GFX3D_KEY_OFF) && (op->outcome[2].action != GFX3D_BLIT_STORE_NOTHING)
            && !stores_source(b, &op->outcome[2])))
        return 0;
    b->blend_rgb   = (int) blend_mode_of(&bl->rgb, 0);
    b->blend_alpha = (int) blend_mode_of(&bl->alpha, 1);
    b->blend_over  = (bl->src == GFX3D_BLEND_ONE) && ((bl->dst == GFX3D_BLEND_ZERO) || (bl->dst == GFX3D_BLEND_INV_SRC_ALPHA))
        && (bl->op == GFX3D_BLEND_OP_ADD) && !bl->wrap;
    return 1;
}

/* The path a blit takes, or its line when line is set, with its pattern. */
static path_t
select_path(blit_t *b, int line, const gfx3d_line_pattern_t *pattern)
{
    const int reads = (b->op->source.kind == GFX3D_BLIT_SRC_SURFACE) || (b->op->source.kind == GFX3D_BLIT_SRC_MONO);

    if (b->selects && !line)
        return PATH_SELECTED;
    if ((b->bounds || b->triples) && !line)
        return PATH_GENERIC;
    /* each pixel's store narrows through the dither at its place, tests, or shares its byte with others */
    if (b->wide || b->op->depth.enable || b->sub || b->src_sub)
        return PATH_GENERIC;
    if (line)
        return line_values(b, pattern) ? PATH_LINE : PATH_GENERIC;
    /* the rows' runs follow rows of pixels, which a Morton order and a swizzle do not keep */
    if (!gfx3d_layout_rows(b->op->dst.buffer.layout) || (reads && !gfx3d_layout_rows(b->op->source.surface.buffer.layout)))
        return PATH_GENERIC;
    switch (b->op->source.kind) {
        case GFX3D_BLIT_SRC_NONE:
        case GFX3D_BLIT_SRC_SOLID:
            return fills(b) ? PATH_FILL : (rops(b) ? PATH_ROP : PATH_GENERIC);
        case GFX3D_BLIT_SRC_MONO:
            return expands(b) ? PATH_MONO : PATH_GENERIC;
        case GFX3D_BLIT_SRC_SURFACE:
            if (predicts(b))
                return PATH_PREDICT;
            if (b->blends)
                return blends_rows(b) ? PATH_BLEND : PATH_GENERIC;
            if (copies(b)) {
                if (keys_off(b->op) && b->stores[0])
                    return PATH_COPY;
                /* a range's channels compare in place on the raster operation path */
                if ((b->op->source_key.mode != GFX3D_KEY_RANGE) && (b->op->dest_key.mode != GFX3D_KEY_RANGE))
                    return PATH_KEY_COPY;
            }
            if (stretches(b))
                return PATH_STRETCH;
            if (steps(b))
                return PATH_STEPPED;
            return rops(b) ? PATH_ROP : PATH_GENERIC;
        default:
            return PATH_GENERIC;
    }
}

/* The paths' rows. Each draws pixels x0 <= x < x1 of row y of rectangle r, those it cannot by the generic path. */

/* The selected path, pixel by pixel in walk order as the generic path. */
static void
run_selected(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    for (int64_t m = 0; m < ((int64_t) x1 - x0); m++) {
        const int x = walk(x0, x1, m, reverse);
        sample_t  sample;
        uint32_t  p;

        if (selected_at(b, r, x, y, &p, &sample))
            draw_pixel(b, x, y, p, &sample, &b->op->select.branch[sample.branch].outcome);
    }
}

/* The generic path, pixel by pixel in walk order. */
static void
run_generic(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    for (int64_t m = 0; m < ((int64_t) x1 - x0); m++) {
        const int x = walk(x0, x1, m, reverse);
        sample_t  sample;
        uint32_t  p;

        if (!pattern_at(&b->op->pattern, pattern_x(b, x), y, &p))
            continue;
        source_at(b, r, (uint32_t) x - (uint32_t) r->left, (uint32_t) y - (uint32_t) r->top, &sample);
        draw_pixel(b, x, y, p, &sample, NULL);
    }
}

/* Of n pixels, bytes wide, from the one at addr on in a memory, or back from it with reverse, those that lie wholly in
   addr's block of its page (gfx3d_memory_block): n in a memory that is not paged or a buffer that wraps, and at
   least 1, a pixel across a block's edge alone. */
static uint32_t
page_pixels(const gfx3d_memory_t *mem, int wrap, uint32_t addr, uint32_t n, unsigned int bytes, int reverse)
{
    uint32_t size;
    uint32_t at;
    uint32_t k;

    if (!mem->pages || wrap)
        return n;
    size = gfx3d_memory_block(mem, addr) + 1;
    at   = addr & (size - 1);
    if (reverse)
        k = ((at + bytes) <= size) ? (at / bytes + 1) : 0;
    else
        k = (size - at) / bytes;
    return k ? ((k < n) ? k : n) : 1;
}

/* Of pixels x0 <= x < x1 of row y, those from the first on (back from the last, with reverse) whose bytes follow
   one another in the destination's buffer, and with source in the source's too: in a tile of each. */
static int
piece_length(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int x1, int reverse, int source)
{
    const int x = reverse ? (x1 - 1) : x0;
    uint32_t  n = run_length(&b->op->dst.buffer, x, (uint32_t) x1 - (uint32_t) x0, b->bytes, reverse);

    if (source)
        n = run_length(&b->op->source.surface.buffer, column_of(b, r, x), n, b->src_bytes, reverse);
    return (int) n;
}

/* Of the n pixels of such a piece of row y, those whose bytes lie in a page of each paged memory it goes through,
   the source's on texel row v. */
__attribute__((noinline)) static int
page_piece(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int v, int x0, int x1, int reverse, int source, int n)
{
    const gfx3d_blit_t *op = b->op;
    const int           x  = reverse ? (x1 - 1) : x0;
    uint32_t            m  = (uint32_t) n;

    if (b->dst_mem->pages)
        m = page_pixels(b->dst_mem, op->dst.wrap, gfx3d_address(&op->dst.buffer, x, y, b->bytes), m, b->bytes, reverse);
    if (source && b->src_mem->pages)
        m = page_pixels(b->src_mem, op->source.surface.wrap,
                        gfx3d_address(&op->source.surface.buffer, column_of(b, r, x), v, b->src_bytes), m, b->src_bytes,
                        reverse);
    return (int) m;
}

/* The bytes of n destination pixels from (x, y) as one run; NULL when they are not one. */
static uint8_t *
dst_run(const blit_t *b, int x, int y, int n)
{
    const gfx3d_surface_t *sf = &b->op->dst;

    return contiguous(b->dst_mem, sf->wrap, gfx3d_address(&sf->buffer, x, y, b->bytes), (uint64_t) n * b->bytes);
}

/* The bytes of n source texels from (u, v) as one run; NULL when they are not one. */
static const uint8_t *
src_run(const blit_t *b, int u, int v, uint64_t n)
{
    const gfx3d_surface_t *sf = &b->op->source.surface;

    return contiguous(b->src_mem, sf->wrap, gfx3d_address(&sf->buffer, u, v, b->src_bytes), n * b->src_bytes);
}

/* Whether a piece that is not one run may be one in a page of a paged memory it goes through. */
static int
paged(const blit_t *b, int source)
{
    return b->dst_mem->pages || (source && b->src_mem->pages);
}

/* A piece of a row and its runs. */
typedef struct piece_t {
    int            n;
    int            x; /* its first pixel */
    uint8_t       *d;
    const uint8_t *s;
} piece_t;

/* A piece of n pixels of row y from x0 on (back from x1, with reverse) that is not one run, shrunk to the pixels in a
   page of each paged memory it goes through, the source's texel row v with source, and its runs. Out of line, so the
   rows that are runs keep their code as it was. */
__attribute__((noinline)) static piece_t
page_runs(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int v, int x0, int x1, int reverse, int source, int n)
{
    piece_t p;

    p.n = page_piece(b, r, y, v, x0, x1, reverse, source, n);
    p.x = reverse ? (x1 - p.n) : x0;
    p.d = dst_run(b, p.x, y, p.n);
    p.s = source ? src_run(b, column_of(b, r, p.x), v, (uint64_t) p.n) : NULL;
    return p;
}

/* Writes len bytes at d of a stamp of period bytes, over and over: a stamp that a machine word holds a whole number
   of times a word at a time, as a solid fill's pixel is; else the stamp, then what is written so far, doubled each
   time. */
static void
stamp_row(uint8_t *d, const uint8_t *stamp, size_t period, size_t len)
{
    size_t done = (period < len) ? period : len;

    if ((period <= 8) && !(period & (period - 1))) {
        uint8_t  bytes[8];
        uint64_t word;
        size_t   at = 0;

        for (unsigned int i = 0; i < 8; i++)
            bytes[i] = stamp[i & (period - 1)];
        memcpy(&word, bytes, 8);
        for (; (at + 8) <= len; at += 8)
            memcpy(d + at, &word, 8);
        for (; at < len; at++)
            d[at] = bytes[at & 7];
        return;
    }
    memcpy(d, stamp, done);
    while (done < len) {
        const size_t chunk = (done < (len - done)) ? done : (len - done);

        memcpy(d + done, d, chunk);
        done += chunk;
    }
}

/* A pattern's row of pixel row y as count pixels of bytes from its column 0, repeating every period: each what a P
   of set bits and of clear bits stores, its P's bits picking between them. */
static void
pattern_stamp(const gfx3d_pattern_t *pat, int y, uint32_t period, uint32_t count, unsigned int bytes, uint32_t set,
              uint32_t clear, uint8_t *stamp)
{
    const uint32_t row = pattern_row(pat, y);

    for (uint32_t c = 0; c < count; c++) {
        uint32_t p;

        pattern_cell(pat, c & (period - 1), row, &p);
        gfx3d_store_le(stamp + c * bytes, bytes, (p & set) | (~p & clear));
    }
}

/* FILL: each piece the row's stamp from its pattern column on, two periods of it so that any column starts one. */
static void
run_fill(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_blit_t    *op    = b->op;
    const gfx3d_pattern_t *pat   = &op->pattern;
    const unsigned int     bytes = b->bytes;
    uint8_t                stamp[2 * 64 * 4];

    (void) r;
    (void) reverse;
    if ((pat->kind == GFX3D_PATTERN_SOLID) || (b->value[0] == b->value[1])) /* one pixel, on every row */
        gfx3d_store_le(stamp, bytes, b->value[2]);
    else
        pattern_stamp(pat, y, b->period, 2 * b->period, bytes, b->value[1], b->value[0], stamp);
    while (x0 < x1) {
        const uint8_t *from = stamp + (pattern_column(pat, x0) & (b->period - 1)) * bytes;
        int            n    = piece_length(b, r, x0, x1, 0, 0);
        uint8_t       *d    = dst_run(b, x0, y, n);

        if (!d && paged(b, 0)) { /* to a page's end */
            const piece_t p = page_runs(b, r, y, 0, x0, x1, 0, 0, n);

            n = p.n;
            d = p.d;
        }

        if (d)
            stamp_row(d, from, (size_t) b->period * bytes, (size_t) n * bytes);
        else
            for (int i = 0; i < n; i++)
                write_pixel(b->dst_mem, op->dst.wrap, op->dst.buffer.byte_xor, gfx3d_address(&op->dst.buffer, x0 + i, y, bytes), bytes,
                            gfx3d_load_le(from + ((uint32_t) i & (b->period - 1)) * bytes, bytes));
        x0 += n;
    }
}

/* Whether moving len bytes from s to d at once leaves what copying them pixel by pixel in walk order leaves: they
   do not overlap, or the walk reads each pixel ahead of what it has written. */
static int
moves_whole(const uint8_t *d, const uint8_t *s, size_t len, int reverse)
{
    const uintptr_t ud = (uintptr_t) d;
    const uintptr_t us = (uintptr_t) s;

    return ((ud + len) <= us) || ((us + len) <= ud) || (reverse ? (ud >= us) : (ud <= us));
}

/* COPY: each piece moved whole, or pixel by pixel in walk order where that reads what it wrote. */
static void
run_copy(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const unsigned int bytes = b->bytes;
    const int          v     = row_of(b, r, y);

    while (x0 < x1) {
        int            n = piece_length(b, r, x0, x1, reverse, 1);
        int            x = reverse ? (x1 - n) : x0;
        uint8_t       *d = dst_run(b, x, y, n);
        const uint8_t *s = src_run(b, column_of(b, r, x), v, (uint64_t) n);
        size_t         len;

        if ((!d || !s) && paged(b, 1)) { /* to a page's end */
            const piece_t p = page_runs(b, r, y, v, x0, x1, reverse, 1, n);

            n = p.n;
            x = p.x;
            d = p.d;
            s = p.s;
        }
        len = (size_t) n * bytes;

        if (!d || !s
            || (b->op->source.x.clamp && !held_inside(&b->op->source.x, r->src_x, (uint32_t) x - (uint32_t) r->left, (uint32_t) (x + n - 1) - (uint32_t) r->left)))
            run_generic(b, r, y, x, x + n, reverse);
        else if (moves_whole(d, s, len, reverse))
            memmove(d, s, len);
        else
            for (int i = 0; i < n; i++) {
                const size_t at = (size_t) (reverse ? (n - 1 - i) : i) * bytes;

                gfx3d_store_le(d + at, bytes, gfx3d_load_le(s + at, bytes));
            }
        if (reverse)
            x1 -= n;
        else
            x0 += n;
    }
}

/* KEY_COPY over a piece, pixel by pixel in walk order, bytes a constant at each call. */
static inline void
key_copy_pixels(const blit_t *b, uint8_t *d, const uint8_t *s, int n, int reverse, unsigned int bytes)
{
    const gfx3d_blit_t *op = b->op;

    for (int i = 0; i < n; i++) {
        const size_t   at = (size_t) (reverse ? (n - 1 - i) : i) * bytes;
        const uint32_t sv = gfx3d_load_le(s + at, bytes);

        if (b->stores[gfx3d_color_key_matches(&op->source_key, sv) * 2 + gfx3d_color_key_matches(&op->dest_key, gfx3d_load_le(d + at, bytes))])
            gfx3d_store_le(d + at, bytes, sv);
    }
}

/* KEY_COPY: each texel stored where the outcome of its keys stores. */
static void
run_key_copy(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const int v = row_of(b, r, y);

    while (x0 < x1) {
        int            n = piece_length(b, r, x0, x1, reverse, 1);
        int            x = reverse ? (x1 - n) : x0;
        uint8_t       *d = dst_run(b, x, y, n);
        const uint8_t *s = src_run(b, column_of(b, r, x), v, (uint64_t) n);

        if ((!d || !s) && paged(b, 1)) { /* to a page's end */
            const piece_t p = page_runs(b, r, y, v, x0, x1, reverse, 1, n);

            n = p.n;
            x = p.x;
            d = p.d;
            s = p.s;
        }

        if (!d || !s
            || (b->op->source.x.clamp && !held_inside(&b->op->source.x, r->src_x, (uint32_t) x - (uint32_t) r->left, (uint32_t) (x + n - 1) - (uint32_t) r->left)))
            run_generic(b, r, y, x, x + n, reverse);
        else
            switch (b->bytes) {
                case 1:
                    key_copy_pixels(b, d, s, n, reverse, 1);
                    break;
                case 2:
                    key_copy_pixels(b, d, s, n, reverse, 2);
                    break;
                case 3:
                    key_copy_pixels(b, d, s, n, reverse, 3);
                    break;
                default:
                    key_copy_pixels(b, d, s, n, reverse, 4);
                    break;
            }
        if (reverse)
            x1 -= n;
        else
            x0 += n;
    }
}

/* ROP: each piece a run of gfx3d_blit_rop_run, its P the pattern's row. */
static void
run_rop(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_blit_t    *op      = b->op;
    const gfx3d_pattern_t *pat     = &op->pattern;
    const int              surface = op->source.kind == GFX3D_BLIT_SRC_SURFACE;
    const int              v       = surface ? row_of(b, r, y) : 0;
    uint8_t                row[(64 + 8) * 4];
    gfx3d_rop_run_t        run;

    memset(&run, 0, sizeof(run));
    run.s_value = (op->source.kind == GFX3D_BLIT_SRC_SOLID) ? op->source.value : 0;
    run.p_value = pat->foreground;
    run.reverse = reverse;
    if (pat->kind != GFX3D_PATTERN_SOLID) {
        const uint32_t period = 1u << pattern_log2_width(pat);

        /* the row's P as it is, and its first 8 bytes again, for a word read from any pixel of it */
        run.p        = row;
        run.p_period = (size_t) period * b->bytes;
        pattern_stamp(pat, y, period, period + 8, b->bytes, UINT32_MAX, 0, row);
    }
    while (x0 < x1) {
        int            n = piece_length(b, r, x0, x1, reverse, surface);
        int            x = reverse ? (x1 - n) : x0;
        uint8_t       *d = dst_run(b, x, y, n);
        const uint8_t *s = surface ? src_run(b, column_of(b, r, x), v, (uint64_t) n) : NULL;

        if ((!d || (surface && !s)) && paged(b, surface)) { /* to a page's end */
            const piece_t p = page_runs(b, r, y, v, x0, x1, reverse, surface, n);

            n = p.n;
            x = p.x;
            d = p.d;
            s = p.s;
        }

        if (!d || (surface && !s)
            || (surface && op->source.x.clamp && !held_inside(&op->source.x, r->src_x, (uint32_t) x - (uint32_t) r->left, (uint32_t) (x + n - 1) - (uint32_t) r->left)))
            run_generic(b, r, y, x, x + n, reverse);
        else {
            run.d    = d;
            run.s    = s;
            run.n    = n;
            run.p_at = (size_t) pattern_column(pat, x) * b->bytes;
            gfx3d_blit_rop_run(&b->rop, &run);
        }
        if (reverse)
            x1 -= n;
        else
            x0 += n;
    }
}

/* MONO over n pixels from bit first of bits, bytes a constant at each call. */
static inline void
expand_bits(const blit_t *b, uint8_t *d, const uint8_t *bits, unsigned int first, int n, unsigned int bytes)
{
    const int lsb_first = b->op->source.lsb_first;

    for (int i = 0; i < n; i++) {
        const size_t       at  = first + (size_t) i;
        const unsigned int bit = (bits[at >> 3] >> (lsb_first ? (at & 7) : (7 - (at & 7)))) & 1;

        if (b->stores[bit])
            gfx3d_store_le(d + (size_t) i * bytes, bytes, b->value[bit]);
    }
}

/* MONO: each piece's bits read from one run of bytes. */
static void
run_mono(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_surface_t *sf = &b->op->source.surface;
    const int              v  = row_of(b, r, y);

    (void) reverse;
    while (x0 < x1) {
        int                n     = piece_length(b, r, x0, x1, 0, 0);
        const int          u     = column_of(b, r, x0);
        const uint64_t     k     = mono_index(b, u, v);
        const unsigned int first = (unsigned int) (k & 7);
        uint8_t           *d     = dst_run(b, x0, y, n);
        /* bit indexes run on with u only while u does not wrap past INT_MAX */
        const uint8_t *bits = (((int64_t) u + n - 1) <= INT_MAX)
            ? contiguous(b->src_mem, sf->wrap, sf->buffer.offset + (uint32_t) (k >> 3), (first + (uint64_t) n + 7) / 8)
            : NULL;

        /* not runs where a page ends inside them: the piece shrinks to the pixels and bits in a page of each */
        if ((!d || !bits) && paged(b, 1) && !sf->wrap) {
            n = page_piece(b, r, y, 0, x0, x1, 0, 0, n);
            if (b->src_mem->pages) {
                const uint32_t bytes = page_pixels(b->src_mem, 0, sf->buffer.offset + (uint32_t) (k >> 3), UINT32_MAX, 1, 0);
                const uint64_t room  = ((uint64_t) bytes << 3) - first;

                n = (room < (uint64_t) n) ? (int) room : n;
            }
            d    = dst_run(b, x0, y, n);
            bits = (((int64_t) u + n - 1) <= INT_MAX)
                ? contiguous(b->src_mem, sf->wrap, sf->buffer.offset + (uint32_t) (k >> 3), (first + (uint64_t) n + 7) / 8)
                : NULL;
        }

        if (!d || !bits)
            run_generic(b, r, y, x0, x0 + n, 0);
        else
            switch (b->bytes) {
                case 1:
                    expand_bits(b, d, bits, first, n, 1);
                    break;
                case 2:
                    expand_bits(b, d, bits, first, n, 2);
                    break;
                case 3:
                    expand_bits(b, d, bits, first, n, 3);
                    break;
                default:
                    expand_bits(b, d, bits, first, n, 4);
                    break;
            }
        x0 += n;
    }
}

/* Of n pixels of a stretch's row from distance i on, those whose texels, and under a linear filter the next ones, lie
   in a page of a paged source with the first texel's on rows v and v1; at least 1. */
static int
stretch_in_pages(const blit_t *b, const gfx3d_blit_rect_t *r, int v, int v1, uint32_t i, int n, int linear)
{
    const gfx3d_blit_source_t *src  = &b->op->source;
    const uint64_t             acc0 = (uint64_t) src->x.phase + (uint64_t) i * src->x.step;
    const int64_t              u0   = (int64_t) r->src_x + (int64_t) (acc0 >> 16);
    uint32_t                   room;
    int64_t                    last;
    uint64_t                   bound;

    if (!b->src_mem->pages || src->surface.wrap || (n < 2) || (u0 > INT_MAX))
        return n;
    room = page_pixels(b->src_mem, 0, gfx3d_address(&src->surface.buffer, (int) u0, v, b->src_bytes), UINT32_MAX, b->src_bytes, 0);
    if (linear) {
        const uint32_t room1 = page_pixels(b->src_mem, 0, gfx3d_address(&src->surface.buffer, (int) u0, v1, b->src_bytes),
                                           UINT32_MAX, b->src_bytes, 0);

        room = (room1 < room) ? room1 : room;
    }
    /* the last texel a pixel's own may be, its next one under a linear filter inside the page too */
    last = u0 + room - 1 - (linear ? 1 : 0);
    if (last < u0)
        return 1;
    if (!src->x.step)
        return n;
    bound = ((uint64_t) (last - r->src_x + 1) << 16) - 1;
    return (bound < acc0) ? 1 : (int) (((bound - acc0) / src->x.step + 1 < (uint64_t) n) ? ((bound - acc0) / src->x.step + 1) : (uint64_t) n);
}

/* Sets a stretch row's runs for n pixels from x0 of row y, distance i from the rectangle's edge, its texel rows v and
   v1; 0 when its accumulator or texel columns wrap, or its bytes are not runs. */
static int
stretch_runs(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int v, int v1, int x0, int n, gfx3d_stretch_row_t *row)
{
    const gfx3d_blit_source_t *src  = &b->op->source;
    const uint32_t             i    = (uint32_t) x0 - (uint32_t) r->left;
    const uint64_t             last = (uint64_t) src->x.phase + ((uint64_t) i + (uint32_t) (n - 1)) * src->x.step;
    uint32_t                   acc0;
    int                        u0;
    int                        u1;
    int                        end;
    int64_t                    limit;

    row->d = NULL;
    if ((last > UINT32_MAX) || (((int64_t) r->src_x + (int64_t) (last >> 16)) >= INT_MAX)
        || (src->x.clamp && !held_inside(&src->x, r->src_x, i, i + (uint32_t) (n - 1))))
        return 0;
    acc0       = src->x.phase + i * src->x.step;
    u0         = r->src_x + (int) (acc0 >> 16);
    u1         = r->src_x + (int) (last >> 16);
    end        = row->linear ? next_texel(&src->x, u1) : u1;
    limit      = (int64_t) src->x.limit - u0;
    row->span  = (size_t) ((int64_t) end - u0 + 1) * b->bytes;
    row->w     = n;
    row->xskip = i;
    row->sx0   = -(int) (acc0 >> 16);
    row->sxlim = (limit > INT_MAX) ? INT_MAX : ((limit < INT_MIN) ? INT_MIN : (int) limit);
    row->s0    = src_run(b, u0, v, (uint64_t) end - (uint64_t) u0 + 1);
    row->s1    = row->linear ? src_run(b, u0, v1, (uint64_t) end - (uint64_t) u0 + 1) : row->s0;
    row->d     = (row->s0 && row->s1) ? dst_run(b, x0, y, n) : NULL;
    return row->d != NULL;
}

/* STRETCH: each piece whose accumulator and texel columns do not wrap, with its texel rows as runs, by
   gfx3d_blit_stretch_row, its texel indexes from the piece's first texel; a piece across a paged memory's page shrunk
   to one inside the pages first. */
static void
run_stretch(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    const uint32_t             j   = (uint32_t) y - (uint32_t) r->top;
    const int                  v   = row_of(b, r, y);
    const int                  v1  = src->y.clamp ? held_next(&src->y, r->src_y, j) : next_texel(&src->y, v);
    gfx3d_stretch_row_t        row;

    (void) reverse;
    row.four   = b->bytes == 4;
    row.linear = src->filter == GFX3D_FILTER_LINEAR;
    row.xph    = src->x.phase;
    row.xinc   = src->x.step;
    row.wy     = row.linear ? weight_at(&src->y, j) : 0;
    while (x0 < x1) {
        int n = piece_length(b, r, x0, x1, 0, 0);

        if (!stretch_runs(b, r, y, v, v1, x0, n, &row) && paged(b, 1)) {
            n = stretch_in_pages(b, r, v, v1, (uint32_t) x0 - (uint32_t) r->left, page_piece(b, r, y, 0, x0, x1, 0, 0, n),
                                 row.linear);
            stretch_runs(b, r, y, v, v1, x0, n, &row);
        }
        if (row.d)
            gfx3d_blit_stretch_row(&row, 1);
        else
            run_generic(b, r, y, x0, x0 + n, 0);
        x0 += n;
    }
}

/* The bytes of n pixels of a surface in mem from (x, y) as one run; NULL when they are not one. The stepped rows'
   own, beside dst_run and src_run: this file's functions are inlined as far as the compiler's budget for it goes,
   and one more caller of those two takes them out of the rows of the paths before this one. */
static uint8_t *
stepped_run(const gfx3d_memory_t *mem, const gfx3d_surface_t *sf, int x, int y, uint64_t n, unsigned int bytes)
{
    return contiguous(mem, sf->wrap, gfx3d_address(&sf->buffer, x, y, bytes), n * bytes);
}

/* STEPPED: each piece whose accumulator does not wrap, with its texels as a run, by gfx3d_blit_stepped_row along
   the step's own count; any other piece by the generic path. */
static void
run_stepped(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_surface_t *from  = &b->op->source.surface;
    const gfx3d_step_t    *step  = &b->op->source.x;
    const size_t           whole = step->step / step->denominator;
    const uint32_t         part  = step->step % step->denominator;
    const int              v     = row_of(b, r, y);

    (void) reverse;
    while (x0 < x1) {
        const int      n     = piece_length(b, r, x0, x1, 0, 0);
        const uint64_t first = (uint64_t) step->phase + (uint64_t) ((uint32_t) x0 - (uint32_t) r->left) * step->step;
        const uint64_t last  = first + (uint64_t) (n - 1) * step->step;
        const int64_t  u0    = (int64_t) r->src_x + (int64_t) (first / step->denominator);
        const int64_t  u1    = (int64_t) r->src_x + (int64_t) (last / step->denominator);
        const uint64_t gone  = first % step->denominator;
        const int      plain = (last <= UINT32_MAX) && (u0 >= INT_MIN) && (u1 <= INT_MAX);
        const uint8_t *s     = plain ? stepped_run(b->src_mem, from, (int) u0, v, (uint64_t) (u1 - u0) + 1, b->bytes) : NULL;
        uint8_t       *d     = s ? stepped_run(b->dst_mem, &b->op->dst, x0, y, (uint64_t) n, b->bytes) : NULL;

        if (d)
            gfx3d_blit_stepped_row(d, s, b->bytes, n, gone, whole, part, step->denominator);
        else
            run_generic(b, r, y, x0, x0 + n, 0);
        x0 += n;
    }
}

/* A pixel of a format as ARGB8888, as gfx3d_unpack_color unpacks it, RGB565 and ARGB8888 in line. */
static inline uint32_t
unpack_inline(gfx3d_format_t format, uint32_t p, const uint32_t *palette)
{
    uint32_t r;
    uint32_t g;
    uint32_t b;

    if (format == GFX3D_FMT_ARGB8888)
        return p;
    if (format != GFX3D_FMT_RGB565)
        return gfx3d_unpack_color(format, p, palette);
    r = (p >> 11) & 31;
    g = (p >> 5) & 63;
    b = p & 31;
    return 0xff000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

/* ARGB8888 to a format, as gfx3d_pack_color packs it, RGB565 and ARGB8888 in line. */
static inline uint32_t
pack_inline(gfx3d_format_t format, uint32_t c)
{
    if (format == GFX3D_FMT_ARGB8888)
        return c;
    if (format != GFX3D_FMT_RGB565)
        return gfx3d_pack_color(format, c);
    return ((c >> 8) & 0xf800) | ((c >> 5) & 0x07e0) | ((c >> 3) & 0x001f);
}

/* Whether a format's texels convert as the format unpacks them, not through a palette's index or YUV. */
static int
unpacks_plainly(gfx3d_format_t format)
{
    return (format != GFX3D_FMT_CI8) && (format != GFX3D_FMT_CI4) && (format != GFX3D_FMT_YUYV) && (format != GFX3D_FMT_UYVY)
        && (format != GFX3D_FMT_AYUV8888) && (format != GFX3D_FMT_YUV420);
}

/* (x * f + 127) / 255, as the blend unit and the combines weigh. */
static inline uint32_t
weigh255(uint32_t x, uint32_t f)
{
    return (x * f + 127) / 255;
}

/* The blend path's stored pixel of D d for a sample of colour c at pixel i, j: its colour and alpha as the combines
   make them, blended over D unpacked, packed. */
static inline uint32_t
blend_pixel(const blit_t *b, uint32_t c, uint32_t d, uint32_t i, uint32_t j)
{
    const gfx3d_blit_blend_t *bl     = &b->op->blend;
    const gfx3d_format_t      format = b->op->dst.format;
    const uint32_t            ta     = bl->texel_alpha ? (c >> 24) : 0xff;
    const uint32_t            dst    = unpack_inline(format, d, NULL);
    uint32_t                  argb;
    uint32_t                  out = 0;

    if ((b->blend_rgb == BLEND_ANY) || (b->blend_alpha == BLEND_ANY))
        argb = blend_source(b, c, i, j);
    else {
        argb = (b->blend_alpha == BLEND_TEXEL) ? (ta << 24) : (weigh255(ta, bl->color0 >> 24) << 24);
        if (b->blend_rgb == BLEND_TEXEL)
            argb |= c & 0xffffff;
        else
            for (unsigned int sh = 0; sh < 24; sh += 8)
                argb |= weigh255((c >> sh) & 0xff, (bl->color0 >> sh) & 0xff) << sh;
    }
    if (!b->blend_over)
        return pack_inline(format, blit_blend(bl, argb, dst));
    /* S over D by the rest of its alpha, or S alone: S at ONE is itself */
    for (unsigned int sh = 0; sh < 32; sh += 8) {
        const uint32_t v = ((argb >> sh) & 0xff) + ((bl->dst == GFX3D_BLEND_ZERO) ? 0 : weigh255((dst >> sh) & 0xff, 255 - (argb >> 24)));

        out |= ((v > 255) ? 255 : v) << sh;
    }
    return pack_inline(format, out);
}

/* BLEND over n pixels of a run d of row y from distance i0 of rectangle r, in walk order: each the nearest texel of
   texel row v, through the source key, blended over D. Walked forward, a column's accumulator that does not wrap
   over the run steps its texel and remainder without a division a pixel. */
static void
blend_pixels(const blit_t *b, const gfx3d_blit_rect_t *r, uint8_t *d, int v, uint32_t j, uint32_t i0, int n, int reverse)
{
    const gfx3d_blit_t        *op     = b->op;
    const gfx3d_blit_source_t *src    = &op->source;
    const gfx3d_surface_t     *sf     = &src->surface;
    const gfx3d_step_t        *sx     = &src->x;
    const gfx3d_format_t       format = op->dst.format;
    const unsigned int         bytes  = b->bytes;
    const unsigned int         sbytes = b->src_bytes;
    const int                  skips  = (op->source_key.mode != GFX3D_KEY_OFF) && (op->outcome[2].action == GFX3D_BLIT_STORE_NOTHING);
    const int                  flat   = !sf->wrap && !b->src_mem->pages;
    const int                  plain  = (src->convert != GFX3D_CONVERT_CHANNELS) || unpacks_plainly(sf->format);
    const uint32_t             den    = (sx->denominator > 1) ? sx->denominator : 1;
    const int                  step   = !reverse && ((((uint64_t) sx->phase + (uint64_t) (i0 + (uint32_t) (n - 1)) * sx->step)) <= UINT32_MAX);
    const uint32_t             row    = gfx3d_address_rows(&sf->buffer, 0, v, sbytes);
    const uint32_t             acc0   = sx->phase + i0 * sx->step;
    int                        u      = (int) ((uint32_t) r->src_x + acc0 / den);
    uint32_t                   rem    = acc0 % den;

    for (int m = 0; m < n; m++) {
        const int      k    = reverse ? (n - 1 - m) : m;
        const uint32_t i    = i0 + (uint32_t) k;
        const uint32_t addr = row + (uint32_t) ((step ? u : (u = plain_texel(sx, r->src_x, i))) * (int) sbytes);
        const uint32_t raw  = flat ? gfx3d_read_flat(b->src_mem, addr, sbytes)
                                   : read_pixel(b->src_mem, sf->wrap, sf->buffer.byte_xor, addr, sbytes);
        uint8_t       *p    = d + (size_t) k * bytes;
        uint32_t       c;
        uint32_t       key;

        if (src->convert == GFX3D_CONVERT_CHANNELS) {
            c   = plain ? unpack_inline(sf->format, raw, src->palette) : converted(b, u, v, raw);
            key = src->key_converted ? pack_inline(format, c) : raw;
        } else {
            key = raw & low_bytes(bytes);
            c   = unpack_inline(format, key, NULL);
            key = src->key_converted ? key : raw;
        }
        if (step) { /* the next pixel's texel */
            u += (int) (sx->step / den);
            rem += sx->step % den;
            if (rem >= den) {
                rem -= den;
                u++;
            }
        }
        if (skips && gfx3d_color_key_matches(&op->source_key, key))
            continue;
        gfx3d_store_le(p, bytes, blend_pixel(b, c, gfx3d_load_le(p, bytes), i, j));
    }
}

/* BLEND: each piece of the row, in a page of a paged memory, its held texels inside the source; or else the generic
   path. */
static void
run_blend(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_step_t *sx = &b->op->source.x;
    const int           v  = row_of(b, r, y);
    const uint32_t      j  = (uint32_t) y - (uint32_t) r->top;

    while (x0 < x1) {
        int      n = piece_length(b, r, x0, x1, reverse, 0);
        int      x = reverse ? (x1 - n) : x0;
        uint8_t *d = dst_run(b, x, y, n);
        uint32_t i0;

        if (!d && paged(b, 0)) { /* to a page's end */
            const piece_t p = page_runs(b, r, y, 0, x0, x1, reverse, 0, n);

            n = p.n;
            x = p.x;
            d = p.d;
        }
        i0 = (uint32_t) x - (uint32_t) r->left;
        if (!d || (sx->clamp && !held_inside(sx, r->src_x, i0, i0 + (uint32_t) (n - 1))))
            run_generic(b, r, y, x, x + n, reverse);
        else
            blend_pixels(b, r, d, v, j, i0, n, reverse);
        if (reverse)
            x1 -= n;
        else
            x0 += n;
    }
}

/* Tells the destination's memory of the bytes of pixels x0 <= x < x1 of row y, which a path stored straight into
   it, wrapping as the destination does, or past 2^32 as addresses do; the generic path tells its pixels itself. */
static void
row_written(const blit_t *b, int y, int x0, int x1)
{
    const gfx3d_memory_t *mem = b->dst_mem;
    const gfx3d_buffer_t *buf = &b->op->dst.buffer;

    if (!mem->written || !mem->size)
        return;
    for (int x = x0, n; x < x1; x += n) {
        uint32_t addr = gfx3d_address(buf, x, y, b->bytes);
        uint64_t len;

        n   = gfx3d_run(buf, x, x1, b->bytes);
        n   = n ? n : 1; /* a pixel across a tile's edge */
        len = (uint64_t) n * b->bytes;
        if (b->op->dst.wrap) {
            addr %= mem->size;
            if ((addr + len) > mem->size) {
                gfx3d_memory_written(mem, 0, (uint32_t) (addr + len - mem->size));
                len = mem->size - addr;
            }
        } else if ((addr + len) > ((uint64_t) 1 << 32)) { /* on from the memory's start, as the addresses wrap */
            gfx3d_memory_written(mem, 0, (uint32_t) (addr + len - ((uint64_t) 1 << 32)));
            len = ((uint64_t) 1 << 32) - addr;
        }
        gfx3d_memory_written(mem, addr, (uint32_t) len);
    }
}

/* A row's runs on the predict path: n pixels at d, from texels at s0 and, under a linear filter, the row after's at
   s1, sx a pixel along them; the residual at e, ex a pixel; the filter's weights of 256 along x and y. */
typedef struct predict_row_t {
    uint8_t       *d;
    const uint8_t *s0;
    const uint8_t *s1;
    const uint8_t *e;
    size_t         sx;
    size_t         ex;
    uint32_t       wx;
    uint32_t       wy;
} predict_row_t;

/* The first texel of n pixels from distance i0 along an axis that predicts, and how many it reads along the row,
   with linear one more; 0 when its accumulator wraps on the way or a texel lies past INT_MAX, or with linear when the
   next texel would be held at the limit. */
static int
predict_texels(const gfx3d_step_t *s, int origin, uint32_t i0, int n, int linear, int *first, uint64_t *count)
{
    const uint64_t last = (uint64_t) s->phase + ((uint64_t) i0 + (uint32_t) (n - 1)) * s->step;
    const uint32_t den  = (s->denominator > 1) ? s->denominator : 1;
    int64_t        end;

    if (last > UINT32_MAX)
        return 0;
    end    = (int64_t) origin + (int64_t) (last / den);
    *first = (int) ((uint32_t) origin + ((uint32_t) s->phase + i0 * s->step) / den);
    *count = (uint64_t) (end - *first) + 1 + (linear ? 1 : 0);
    return (end < INT_MAX) && (!linear || (end < s->limit));
}

/* Sets the runs of n pixels from x0 of row y, at distance j from the rectangle's top, its texel rows v and v1; 0 when
   an accumulator wraps or a run's bytes are not one run. */
static int
predict_runs(const blit_t *b, const gfx3d_blit_rect_t *r, int y, uint32_t j, int v, int v1, int x0, int n, predict_row_t *row)
{
    const gfx3d_blit_source_t   *src    = &b->op->source;
    const gfx3d_blit_residual_t *res    = &src->residual;
    const int                    linear = src->filter == GFX3D_FILTER_LINEAR;
    const uint32_t               i0     = (uint32_t) x0 - (uint32_t) r->left;
    int                          u;
    uint64_t                     count;

    row->d = NULL;
    if (!predict_texels(&src->x, r->src_x, i0, n, linear, &u, &count))
        return 0;
    row->sx = src->x.step ? 1 : 0;
    row->wx = linear ? plain_weight(&src->x, i0) : 0;
    row->wy = linear ? plain_weight(&src->y, j) : 0;
    row->s0 = src_run(b, u, v, count);
    row->s1 = linear ? src_run(b, u, v1, count) : row->s0;
    row->e  = NULL;
    if (b->residual) {
        const int ev = texel_at(&res->y, 0, j);

        if (!predict_texels(&res->x, 0, i0, n, 0, &u, &count))
            return 0;
        row->ex = res->x.step ? 2 : 0;
        row->e  = contiguous(b->res_mem, res->surface.wrap, gfx3d_address(&res->surface.buffer, u, ev, 2), count * 2);
        if (!row->e)
            return 0;
    }
    row->d = (row->s0 && row->s1) ? dst_run(b, x0, y, n) : NULL;
    return row->d != NULL;
}

/* The predict path's pixels of a row, each a constant at each call: the four texels weighed in one sum rounded once
   with linear, else the nearest; the residual added and held to 0 to 255 with residual; (S + D + round) / 2 with
   average. */
__attribute__((always_inline)) static inline void
predict_pixels(const predict_row_t *row, int n, int linear, int residual, int average, uint32_t round)
{
    const uint32_t w00 = (256 - row->wx) * (256 - row->wy);
    const uint32_t w10 = row->wx * (256 - row->wy);
    const uint32_t w01 = (256 - row->wx) * row->wy;
    const uint32_t w11 = row->wx * row->wy;

    for (int k = 0; k < n; k++) {
        const uint8_t *s0 = row->s0 + (size_t) k * row->sx;
        int32_t        c  = s0[0];

        if (linear) {
            const uint8_t *s1 = row->s1 + (size_t) k * row->sx;

            c = (int32_t) ((s0[0] * w00 + s0[1] * w10 + s1[0] * w01 + s1[1] * w11 + 32768) >> 16);
        }
        if (residual) {
            c += (int16_t) gfx3d_load_le(row->e + (size_t) k * row->ex, 2);
            c = (c < 0) ? 0 : ((c > 255) ? 255 : c);
        }
        row->d[k] = (uint8_t) (average ? (((uint32_t) c + row->d[k] + round) >> 1) : (uint32_t) c);
    }
}

/* PREDICT: each piece with its runs, its pixels by the loop for its filter, residual and store; any other piece, as
   one across a paged memory's page when shrunk to one inside them is still not, by the generic path. */
static void
run_predict(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse)
{
    const gfx3d_blit_t        *op     = b->op;
    const gfx3d_blit_source_t *src    = &op->source;
    const int                  linear = src->filter == GFX3D_FILTER_LINEAR;
    const uint32_t             j      = (uint32_t) y - (uint32_t) r->top;
    const int                  v      = row_of(b, r, y);
    const int                  v1     = linear ? next_texel(&src->y, v) : v;
    const unsigned int         kind   = (unsigned int) linear | ((unsigned int) b->residual << 1)
        | ((unsigned int) (op->outcome[0].action == GFX3D_BLIT_STORE_AVERAGE) << 2);
    const uint32_t             round  = op->average_round ? 1 : 0;
    predict_row_t              row;

    (void) reverse; /* it reads nothing it writes but each pixel its own (predicts_apart) */
    while (x0 < x1) {
        int n = piece_length(b, r, x0, x1, 0, 1);

        if (!predict_runs(b, r, y, j, v, v1, x0, n, &row) && paged(b, 1)) {
            n = page_piece(b, r, y, v, x0, x1, 0, 1, n);
            predict_runs(b, r, y, j, v, v1, x0, n, &row);
        }
        switch (row.d ? kind : 8) {
            case 0: predict_pixels(&row, n, 0, 0, 0, round); break;
            case 1: predict_pixels(&row, n, 1, 0, 0, round); break;
            case 2: predict_pixels(&row, n, 0, 1, 0, round); break;
            case 3: predict_pixels(&row, n, 1, 1, 0, round); break;
            case 4: predict_pixels(&row, n, 0, 0, 1, round); break;
            case 5: predict_pixels(&row, n, 1, 0, 1, round); break;
            case 6: predict_pixels(&row, n, 0, 1, 1, round); break;
            case 7: predict_pixels(&row, n, 1, 1, 1, round); break;
            default: run_generic(b, r, y, x0, x0 + n, 0); break;
        }
        x0 += n;
    }
}

/* Each path's rows, and whether they read each pixel's source just before storing it, as the generic path does,
   so that they draw a rectangle whose source reads what it writes. */
static const struct {
    const char *name;
    void (*run)(const blit_t *b, const gfx3d_blit_rect_t *r, int y, int x0, int x1, int reverse);
    int in_order;
} paths[] = {
    [PATH_GENERIC]  = { NULL,       run_generic,  1 },
    [PATH_FILL]     = { "fill",     run_fill,     1 },
    [PATH_COPY]     = { "copy",     run_copy,     1 },
    [PATH_KEY_COPY] = { "key copy", run_key_copy, 1 },
    [PATH_MONO]     = { "mono",     run_mono,     0 },
    [PATH_STRETCH]  = { "stretch",  run_stretch,  0 },
    [PATH_LINE]     = { "line",     NULL,         0 },
    [PATH_BLEND]    = { "blend",    run_blend,    1 },
    [PATH_ROP]      = { "rop",      run_rop,      1 },
    [PATH_SELECTED] = { NULL,       run_selected, 1 },
    [PATH_STEPPED]  = { "stepped",  run_stepped,  0 },
    [PATH_PREDICT]  = { "predict",  run_predict,  0 }
};

/* Draws pixels x0 <= x < x1 of row y from their copied samples, row[x - left], selected or not; inlined for each. */
__attribute__((always_inline)) static inline void
draw_copied(const blit_t *b, int y, int x0, int x1, int reverse, const sample_t *row, int left, int selected)
{
    for (int64_t m = 0; m < ((int64_t) x1 - x0); m++) {
        const int x = walk(x0, x1, m, reverse);
        uint32_t  p;

        if (!pattern_of(b, x, y, &p))
            continue;
        if (selected)
            draw_pixel(b, x, y, p, &row[(int64_t) x - left], &b->op->select.branch[row[(int64_t) x - left].branch].outcome);
        else
            draw_pixel(b, x, y, p, &row[(int64_t) x - left], NULL);
    }
}

/* Draws row y of a rectangle under a boundary from its unclipped first pixel in walk order, every pixel's bit read as
   it comes, those that draw inside the clip runs by the generic or selected path a pixel at a time. */
static void
bounded_row(const blit_t *b, const gfx3d_blit_rect_t *r, path_t path, int y, const gfx3d_clip_run_t *runs, unsigned int count,
            int x_reverse)
{
    int running = 0;

    for (int64_t m = 0; m < ((int64_t) r->right - r->left); m++) {
        const int x = walk(r->left, r->right, m, x_reverse);

        if (boundary_draws(b, boundary_bit(b, r, x, y), &running))
            for (unsigned int k = 0; k < count; k++)
                if ((x >= runs[k].x0) && (x < runs[k].x1))
                    paths[path].run(b, r, y, x, x + 1, 0);
    }
}

/* Draws rows y0 <= y < y1 of a rectangle in walk order by a path, each the runs of x0 <= x < x1 the clip rectangles
   let through, or by its boundary. */
static void
walk_rect(const blit_t *b, const gfx3d_blit_rect_t *r, path_t path, int x0, int y0, int x1, int y1, int x_reverse, int y_reverse)
{
    gfx3d_clip_run_t runs[2 * GFX3D_MAX_CLIP_RECTS];

    for (int64_t n = 0; n < ((int64_t) y1 - y0); n++) {
        const int          y     = walk(y0, y1, n, y_reverse);
        const unsigned int count = clip_runs(b->op, y, x0, x1, runs);

        if (b->bounds) {
            bounded_row(b, r, path, y, runs, count, x_reverse);
            continue;
        }
        for (unsigned int k = 0; k < count; k++) {
            const gfx3d_clip_run_t *run = &runs[x_reverse ? (count - 1 - k) : k];

            paths[path].run(b, r, y, run->x0, run->x1, x_reverse);
            if ((path != PATH_GENERIC) && (path != PATH_SELECTED) && b->dst_mem->written) /* those tell of each pixel */
                row_written(b, y, run->x0, run->x1);
        }
    }
}

/* Draws a rectangle pixel by pixel, its source as memory held it before the rectangle, which it may write over:
   from a copy of its samples taken first, a pixel its boundary keeps from drawing marked so. */
static void
blit_rect_copied(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int y0, int x1, int y1)
{
    const gfx3d_blit_t *op     = b->op;
    const int64_t       w      = (int64_t) x1 - x0;
    const int64_t       h      = (int64_t) y1 - y0;
    sample_t           *copied = NULL;
    gfx3d_clip_run_t    runs[2 * GFX3D_MAX_CLIP_RECTS];

    /* short of memory for the copy, the rectangle reads as it walks */
    if ((uint64_t) w <= (SIZE_MAX / sizeof(sample_t) / (uint64_t) h))
        copied = (sample_t *) malloc((size_t) w * (size_t) h * sizeof(sample_t));
    if (!copied) {
        walk_rect(b, r, b->selects ? PATH_SELECTED : PATH_GENERIC, x0, y0, x1, y1, op->x_reverse, op->y_reverse);
        return;
    }
    if (b->selects) { /* a pixel whose P stores nothing is marked so in its copy */
        for (int64_t j = 0; j < h; j++)
            for (int64_t i = 0; i < w; i++) {
                uint32_t p;

                if (!selected_at(b, r, (int) (x0 + i), (int) (y0 + j), &p, &copied[j * w + i]))
                    copied[j * w + i].stores = 0;
            }
    } else
        for (int64_t j = 0; j < h; j++)
            for (int64_t i = 0; i < w; i++)
                source_at(b, r, (uint32_t) (x0 + i) - (uint32_t) r->left, (uint32_t) (y0 + j) - (uint32_t) r->top,
                          &copied[j * w + i]);
    for (int64_t j = 0; b->bounds && (j < h); j++) {
        int running = 0;

        for (int64_t m = 0; m < ((int64_t) r->right - r->left); m++) {
            const int x = walk(r->left, r->right, m, op->x_reverse);

            if (!boundary_draws(b, boundary_bit(b, r, x, (int) (y0 + j)), &running) && (x >= x0) && (x < x1))
                copied[j * w + (x - x0)].stores = 0;
        }
    }

    for (int64_t n = 0; n < h; n++) {
        const int          y     = walk(y0, y1, n, op->y_reverse);
        const unsigned int count = clip_runs(op, y, x0, x1, runs);

        for (unsigned int k = 0; k < count; k++) {
            const gfx3d_clip_run_t *run = &runs[op->x_reverse ? (count - 1 - k) : k];
            const sample_t         *row = &copied[((int64_t) y - y0) * w];

            if (b->selects)
                draw_copied(b, y, run->x0, run->x1, op->x_reverse, row, x0, 1);
            else
                draw_copied(b, y, run->x0, run->x1, op->x_reverse, row, x0, 0);
        }
    }
    free(copied);
}

/* Whether pixels x0 <= x < x1 of rows y0 <= y < y1 of a surface are rows of bytes a pitch apart in host memory:
   rows of a memory that is not paged, all inside it, where a surface that wraps has nothing to wrap; *first the
   first row's. */
static int
flat_rows(const gfx3d_memory_t *mem, const gfx3d_surface_t *sf, unsigned int bytes, int x0, int y0, int x1, int y1,
          uint8_t **first)
{
    const uint32_t at  = gfx3d_address(&sf->buffer, x0, y0, bytes);
    const uint64_t end = (uint64_t) at + (uint64_t) ((int64_t) y1 - 1 - y0) * sf->buffer.pitch
        + (uint64_t) ((int64_t) x1 - x0) * bytes;

    if ((sf->buffer.layout != GFX3D_LAYOUT_ROWS) || mem->pages || (end > mem->size))
        return 0;
    *first = gfx3d_memory_ptr(mem, at);
    return 1;
}

/* Draws the clipped pixels of a rectangle whose rows are flat in memory, without a row's bookkeeping: a fill of
   one pixel everywhere, or a copy at unit steps from rows as flat, each row as the copy path moves it. 0 when the
   rectangle is not one of those, or the memory asks to be told of what is written. */
static int
flat_rect(const blit_t *b, const gfx3d_blit_rect_t *r, path_t path, int x0, int y0, int x1, int y1, int x_reverse,
          int y_reverse)
{
    const gfx3d_blit_t *op    = b->op;
    const size_t        len   = (size_t) ((int64_t) x1 - x0) * b->bytes;
    const int64_t       rows  = (int64_t) y1 - y0;
    const int           fills = (path == PATH_FILL) && ((op->pattern.kind == GFX3D_PATTERN_SOLID) || (b->value[0] == b->value[1]));
    const int           moves = (path == PATH_COPY) && unit_step(&op->source.x) && unit_step(&op->source.y);
    uint8_t             pixel[4];
    uint8_t            *d;
    uint8_t            *s;

    if ((!fills && !moves) || op->clip_rects || b->dst_mem->written
        || !flat_rows(b->dst_mem, &op->dst, b->bytes, x0, y0, x1, y1, &d))
        return 0;
    if (fills) {
        gfx3d_store_le(pixel, b->bytes, b->value[2]);
        for (int64_t n = 0; n < rows; n++)
            stamp_row(d + (size_t) n * op->dst.buffer.pitch, pixel, b->bytes, len);
        return 1;
    }
    if (!flat_rows(b->src_mem, &op->source.surface, b->bytes, column_of(b, r, x0), row_of(b, r, y0),
                   column_of(b, r, x0) + (x1 - x0), row_of(b, r, y0) + (y1 - y0), &s))
        return 0;
    for (int64_t n = 0; n < rows; n++) {
        const size_t   row = (size_t) (y_reverse ? (rows - 1 - n) : n);
        uint8_t       *dr  = d + row * op->dst.buffer.pitch;
        const uint8_t *sr  = s + row * op->source.surface.buffer.pitch;

        if (moves_whole(dr, sr, len, x_reverse))
            memmove(dr, sr, len);
        else
            for (int64_t i = 0; i < ((int64_t) x1 - x0); i++) {
                const size_t at = (size_t) (x_reverse ? ((int64_t) x1 - x0 - 1 - i) : i) * b->bytes;

                gfx3d_store_le(dr + at, b->bytes, gfx3d_load_le(sr + at, b->bytes));
            }
    }
    return 1;
}

/* Whether two memories lie over any of the same bytes. */
static int
memories_meet(const gfx3d_memory_t *a, const gfx3d_memory_t *b)
{
    return ((uintptr_t) a->base < ((uintptr_t) b->base + b->size)) && ((uintptr_t) b->base < ((uintptr_t) a->base + a->size));
}

/* Whether a rectangle on the predict path reads every texel at the pixel it stores: the nearest texels at whole
   steps of the destination's own buffer from its own corner, the accumulators not wrapping. */
static int
predicts_in_place(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int y0, int x1, int y1)
{
    const gfx3d_blit_source_t *src = &b->op->source;
    const gfx3d_surface_t     *dst = &b->op->dst;
    int                        u;
    int                        v;
    uint64_t                   count;

    return (src->filter != GFX3D_FILTER_LINEAR) && src->x.step && src->y.step && same_places(b->src_mem, b->dst_mem)
        && (src->surface.wrap == dst->wrap) && (src->surface.buffer.offset == dst->buffer.offset)
        && (src->surface.buffer.pitch == dst->buffer.pitch) && (src->surface.buffer.layout == dst->buffer.layout)
        && predict_texels(&src->x, r->src_x, (uint32_t) x0 - (uint32_t) r->left, x1 - x0, 0, &u, &count) && (u == x0)
        && predict_texels(&src->y, r->src_y, (uint32_t) y0 - (uint32_t) r->top, y1 - y0, 0, &v, &count) && (v == y0);
}

/* Whether a rectangle on the predict path reads nothing it writes, but each pixel its own D and, in place, its own
   texel: so that its pixels draw in any order. */
static int
predicts_apart(const blit_t *b, const gfx3d_blit_rect_t *r, int x0, int y0, int x1, int y1)
{
    span_t d = no_span;
    span_t e = no_span;

    if (b->residual && memories_meet(b->res_mem, b->dst_mem)) {
        if (!same_places(b->res_mem, b->dst_mem))
            return 0;
        grow_destination(&d, b, x0, y0, x1 - 1, y1 - 1, b->dst_mem->size);
        grow_residual(&e, b, r, b->res_mem->size);
        if ((d.lo < e.hi) && (e.lo < d.hi))
            return 0;
    }
    return !memories_meet(b->src_mem, b->dst_mem) || predicts_in_place(b, r, x0, y0, x1, y1) || !reads_written(b, r, x0, y0, x1, y1);
}

/* Draws a rectangle by the blit's path. A source that reads what the rectangle writes keeps to the generic path's
   order of reads and writes: walked as the generic path walks it, or as copied, in the order that reads every
   texel before it is written, or else from a copy. */
static void
blit_rect(const blit_t *b, const gfx3d_blit_rect_t *r)
{
    const gfx3d_blit_t *op        = b->op;
    path_t              path      = b->path;
    int                 x_reverse = op->x_reverse;
    int                 y_reverse = op->y_reverse;
    int                 x0;
    int                 y0;
    int                 x1;
    int                 y1;

    if (!clipped(op, r, &x0, &y0, &x1, &y1))
        return;
    /* a selected or bounded rectangle, or one adding a residual, is taken to read what it writes, and drawn from a
       copy; on the predict path, only one that does */
    if (reads_destination(b) && (!b->fast || b->selects || b->bounds || b->residual || reads_written(b, r, x0, y0, x1, y1))
        && ((path != PATH_PREDICT) || !predicts_apart(b, r, x0, y0, x1, y1))) {
        if (!paths[path].in_order)
            path = PATH_GENERIC;
        if (op->order == GFX3D_BLIT_AS_COPIED) {
            if (!b->fast || b->selects || b->bounds || b->residual || !address_order(b, r, x0, y0, x1, y1, &x_reverse)) {
                blit_rect_copied(b, r, x0, y0, x1, y1);
                return;
            }
            y_reverse = x_reverse;
        }
    }
    if (!flat_rect(b, r, path, x0, y0, x1, y1, x_reverse, y_reverse))
        walk_rect(b, r, path, x0, y0, x1, y1, x_reverse, y_reverse);
}

/* P, S and K at a line's pixel (x, y), its pattern, if any, at index i of line_index: P from the pattern, or the
   blit's at the pixel without one or with one that gives S and K; S and K from the pattern that gives them, else
   sample as the line set it up, or walked as the pixel finds the source. 0 where nothing is stored. */
static int
line_operands(const blit_t *b, const gfx3d_line_pattern_t *pat, unsigned int i, int x, int y, uint32_t *p, sample_t *sample)
{
    if (gives_source(pat))
        return line_source_at(b, pat, i, sample) && pattern_at(&b->op->pattern, x, y, p);
    if (!(pat ? line_pattern_value(pat, i, p) : pattern_at(&b->op->pattern, x, y, p)))
        return 0;
    if (b->op->order == GFX3D_BLIT_WALKED)
        source_at(b, &line_source, 0, 0, sample);
    return 1;
}

/* Draws a line, each pixel by the generic path, or by its fixed store on PATH_LINE; P, S and K as line_operands. */
static void
blit_line(const blit_t *b, const gfx3d_line_walk_t *walk, const gfx3d_line_pattern_t *pattern)
{
    const gfx3d_blit_t  *op = b->op;
    gfx3d_line_walk_t    w  = *walk;
    gfx3d_line_pattern_t  pat = pattern ? *pattern : (gfx3d_line_pattern_t) { 0 };
    gfx3d_line_pattern_t *at  = pattern ? &pat : NULL; /* the pattern as the walk moves it on */
    gfx3d_clip_run_t     runs[2 * GFX3D_MAX_CLIP_RECTS];
    sample_t             sample;
    uint32_t             p;

    /* the source as memory held it before the line; walked, as each pixel finds it */
    if (b->path != PATH_LINE)
        source_at(b, &line_source, 0, 0, &sample);
    for (unsigned int n = 0; n < walk->pixels; n++) {
        if (inside_bounds(op, w.x, w.y) && clip_runs(op, w.y, w.x, w.x + 1, runs)) {
            const unsigned int i = at ? line_index(at) : 0;

            if (b->path == PATH_LINE) {
                if (b->stores[i])
                    write_pixel(b->dst_mem, op->dst.wrap, op->dst.buffer.byte_xor, gfx3d_address(&op->dst.buffer, w.x, w.y, b->bytes), b->bytes,
                                b->value[i]);
            } else if (line_operands(b, at, i, w.x, w.y, &p, &sample))
                draw_pixel(b, w.x, w.y, p, &sample, NULL);
        }
        if (at)
            gfx3d_line_pattern_advance(at, 1);
        walk_step(&w);
    }
}

/* What a blit draws: its rectangles, a line, or a triangle. */
typedef struct shape_t {
    const gfx3d_line_walk_t    *walk;    /* a line; NULL: none */
    const gfx3d_line_pattern_t *pattern; /* the line's; NULL: the blit's */
    const gfx3d_vertex_t       *v[3];    /* a triangle when v[0] is not NULL */
    float                       pixel_center;
} shape_t;

static shape_t
rects_or_line(const gfx3d_line_walk_t *walk, const gfx3d_line_pattern_t *pattern)
{
    shape_t shape;

    memset(&shape, 0, sizeof(shape));
    shape.walk    = walk;
    shape.pattern = pattern;
    return shape;
}

static shape_t
triangle_of(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center)
{
    shape_t shape;

    memset(&shape, 0, sizeof(shape));
    shape.v[0]         = v0;
    shape.v[1]         = v1;
    shape.v[2]         = v2;
    shape.pixel_center = pixel_center;
    return shape;
}

/* A triangle's runs inside the clip bounds, each told to run(priv, y, x0, x1). */
typedef struct triangle_t {
    const gfx3d_blit_t *op;
    void (*run)(void *priv, int y, int x0, int x1);
    void *priv;
} triangle_t;

static void
triangle_span(void *priv, int y, int x0, int x1)
{
    const triangle_t *t = (const triangle_t *) priv;

    x0 = (x0 > t->op->clip_left) ? x0 : t->op->clip_left;
    x1 = (x1 < t->op->clip_right) ? x1 : t->op->clip_right;
    if (x0 < x1)
        t->run(t->priv, y, x0, x1);
}

static void
walk_triangle(const gfx3d_blit_t *op, const shape_t *shape, void (*run)(void *priv, int y, int x0, int x1), void *priv)
{
    triangle_t t = { op, run, priv };

    gfx3d_walk_triangle(shape->v[0], shape->v[1], shape->v[2], op->clip_top, op->clip_bottom, shape->pixel_center,
                        triangle_span, &t);
}

/* A triangle's pixels drawn, with the sample its pixels take. */
typedef struct triangle_draw_t {
    const blit_t *b;
    sample_t      sample;
} triangle_draw_t;

/* Draws a triangle's run of row y, x0 <= x < x1, through the clip rectangles: by the fill path, or pixel by pixel. */
static void
triangle_run(void *priv, int y, int x0, int x1)
{
    triangle_draw_t    *t  = (triangle_draw_t *) priv;
    const blit_t       *b  = t->b;
    const gfx3d_blit_t *op = b->op;
    gfx3d_clip_run_t    runs[2 * GFX3D_MAX_CLIP_RECTS];
    const unsigned int  count = clip_runs(op, y, x0, x1, runs);

    for (unsigned int k = 0; k < count; k++) {
        if (b->path == PATH_FILL) {
            run_fill(b, &line_source, y, runs[k].x0, runs[k].x1, 0);
            row_written(b, y, runs[k].x0, runs[k].x1);
            continue;
        }
        for (int x = runs[k].x0; x < runs[k].x1; x++) {
            uint32_t p;

            if (!pattern_at(&op->pattern, x, y, &p))
                continue;
            if (op->order == GFX3D_BLIT_WALKED)
                source_at(b, &line_source, 0, 0, &t->sample);
            draw_pixel(b, x, y, p, &t->sample, NULL);
        }
    }
}

/* Draws a triangle, its source as memory held it before the triangle, or walked as each pixel finds it. */
static void
blit_triangle(const blit_t *b, const shape_t *shape)
{
    triangle_draw_t t;

    t.b = b;
    source_at(b, &line_source, 0, 0, &t.sample);
    walk_triangle(b->op, shape, triangle_run, &t);
}

/* The box about a triangle's runs, from its first pixel on. */
typedef struct box_t {
    int any;
    int x0, y0, x1, y1;
} box_t;

static void
box_run(void *priv, int y, int x0, int x1)
{
    box_t *box = (box_t *) priv;

    box->x0  = (!box->any || (x0 < box->x0)) ? x0 : box->x0;
    box->x1  = (!box->any || ((x1 - 1) > box->x1)) ? (x1 - 1) : box->x1;
    box->y0  = box->any ? box->y0 : y;
    box->y1  = y;
    box->any = 1;
}

/* Grows d and s by the bytes a triangle's pixels inside the clip bounds write, a box about them, and read. */
static void
grow_triangle(span_t *d, span_t *s, const blit_t *b, const shape_t *shape, uint32_t size)
{
    box_t box;

    memset(&box, 0, sizeof(box));
    walk_triangle(b->op, shape, box_run, &box);
    if (!box.any)
        return;
    grow_destination(d, b, box.x0, box.y0, box.x1, box.y1, size);
    grow_source(s, b, &line_source, 0, 0, 0, 0, size);
}

/* Grows d and s by the bytes a blit's shape writes and reads. */
static void
grow_shape(span_t *d, span_t *s, const blit_t *b, const shape_t *shape, uint32_t size)
{
    if (shape->walk)
        grow_line(d, s, b, shape->walk, size);
    else if (shape->v[0])
        grow_triangle(d, s, b, shape, size);
    else
        for (unsigned int i = 0; b->op->rects && (i < b->op->rect_count); i++)
            grow_rect(d, s, b, &b->op->rects[i], size);
}

/* Whether a buffer the blit reads or writes swaps its bytes (gfx3d_buffer_t's byte_xor). */
static int
swaps_bytes(const gfx3d_blit_t *op)
{
    return op->dst.buffer.byte_xor || op->source.surface.buffer.byte_xor || op->source.chroma[0].byte_xor
        || op->source.chroma[1].byte_xor || op->source.residual.surface.buffer.byte_xor || op->depth.buffer.byte_xor
        || op->select.surface.buffer.byte_xor || op->boundary.surface.buffer.byte_xor;
}

/* What a blit's shape draws with: the generic path alone, or with fast the paths its descriptor allows, unless a
   buffer swaps its bytes; 0 when it draws nothing. A triangle's pixels take one sample, which the fill path stores or
   else the generic path. */
static int
draw_setup(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const shape_t *shape, int fast, blit_t *b)
{
    if ((shape->walk ? !shape->walk->pixels : (!shape->v[0] && !op->rects)) || !blit_setup(mem, op, b))
        return 0;
    b->fast = fast && !swaps_bytes(op);
    if (shape->v[0] || shape->walk) /* lines and triangles read no packed 24 bpp's bytes, nor a residual */
        b->triples = b->residual = 0;
    if (b->fast)
        b->path = select_path(b, shape->walk != NULL, shape->pattern);
    if ((shape->v[0] || shape->walk) && (b->path == PATH_SELECTED)) /* nor a selector */
        b->path = PATH_GENERIC;
    if (shape->v[0] && (b->path != PATH_FILL))
        b->path = PATH_GENERIC;
    return 1;
}

/* Draws a blit's shape as draw_setup sets it up. */
static void
draw(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const shape_t *shape, int fast)
{
    blit_t b;

    if (!draw_setup(mem, op, shape, fast, &b))
        return;
    if (shape->walk)
        blit_line(&b, shape->walk, shape->pattern);
    else if (shape->v[0])
        blit_triangle(&b, shape);
    else
        for (unsigned int i = 0; i < op->rect_count; i++)
            blit_rect(&b, &op->rects[i]);
}

static void
draw_fast(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
          const gfx3d_line_pattern_t *pattern)
{
    const shape_t shape = rects_or_line(walk, pattern);

    draw(mem, op, &shape, 1);
}

/* Copies len bytes of a memory from at on into buf, or with back from buf into the memory, page by page. */
static void
copy_bytes(const gfx3d_memory_t *mem, uint64_t at, uint8_t *buf, size_t len, int back)
{
    while (len) {
        const uint32_t n = gfx3d_memory_run(mem, (uint32_t) at, (uint32_t) ((len < UINT32_MAX) ? len : UINT32_MAX));
        uint8_t       *p = gfx3d_memory_ptr(mem, (uint32_t) at);

        if (back)
            memcpy(p, buf, n);
        else
            memcpy(buf, p, n);
        at += n;
        buf += n;
        len -= n;
    }
}

/* Draws a blit's shape with fast, or with the fast paths when fast is NULL, then by the generic path, as
   gfx3d_blit_verify. */
static int
verify(gfx3d_blit_draw_t fast, const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const shape_t *shape)
{
    span_t   d = no_span;
    span_t   s = no_span;
    blit_t   b;
    size_t   size;
    uint8_t *before;
    uint8_t *after;

    if (!draw_setup(mem, op, shape, 1, &b))
        return 1;
    /* every byte either path may write, the memory's page by page: before, after the fast draw, after the generic */
    grow_shape(&d, &s, &b, shape, b.dst_mem->size);
    size   = (d.lo < d.hi) ? (size_t) (d.hi - d.lo) : 0;
    before = size ? (uint8_t *) malloc(3 * size) : NULL;
    if (!before) {
        draw(mem, op, shape, 0);
        return 1;
    }
    after = before + size;
    copy_bytes(b.dst_mem, d.lo, before, size, 0);
    if (fast)
        fast(mem, op, shape->walk, shape->pattern);
    else
        draw(mem, op, shape, 1);
    copy_bytes(b.dst_mem, d.lo, after, size, 0);
    copy_bytes(b.dst_mem, d.lo, before, size, 1);
    draw(mem, op, shape, 0);
    copy_bytes(b.dst_mem, d.lo, after + size, size, 0);
    for (size_t i = 0; i < size; i++)
        if (after[size + i] != after[i]) {
            if (++verify_mismatches <= VERIFY_LOG_LIMIT)
                pclog("gfx3d: blit %s path stores %02x at byte %08x, the generic path %02x\n",
                      paths[b.path].name ? paths[b.path].name : "generic", after[i], (unsigned int) (d.lo + i),
                      after[size + i]);
            free(before);
            return 0;
        }
    free(before);
    return 1;
}

int
gfx3d_blit_verify(gfx3d_blit_draw_t fast, const gfx3d_memory_t *mem, const gfx3d_blit_t *op,
                  const gfx3d_line_walk_t *walk, const gfx3d_line_pattern_t *pattern)
{
    const shape_t shape = rects_or_line(walk, pattern);

    return verify(fast ? fast : draw_fast, mem, op, &shape);
}

gfx3d_blit_mode_t
gfx3d_blit_mode(void)
{
    const char *env;

    if (!mode_read) {
        mode_read = 1;
        env       = getenv("GFX3D_BLIT");
        if (env && !strcmp(env, "0"))
            mode = GFX3D_BLIT_GENERIC;
        else if (env && !strcmp(env, "verify"))
            mode = GFX3D_BLIT_VERIFY;
    }
    return mode;
}

void
gfx3d_blit_set_mode(gfx3d_blit_mode_t m)
{
    mode_read = 1;
    mode      = m;
}

const char *
gfx3d_blit_path(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                const gfx3d_line_pattern_t *pattern)
{
    const shape_t shape = rects_or_line(walk, pattern);
    blit_t        b;

    return draw_setup(mem, op, &shape, 1, &b) ? paths[b.path].name : NULL;
}

/* Draws a blit's shape as the mode says. */
static void
draw_as_set(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const shape_t *shape)
{
    blit_t b;

    switch (gfx3d_blit_mode()) {
        case GFX3D_BLIT_GENERIC:
            draw(mem, op, shape, 0);
            break;
        case GFX3D_BLIT_VERIFY:
            /* what a fast path or a walk without a copy of the source draws */
            if (draw_setup(mem, op, shape, 1, &b)
                && (((b.path != PATH_GENERIC) && (b.path != PATH_SELECTED))
                    || (!shape->walk && !shape->v[0] && (op->order == GFX3D_BLIT_AS_COPIED) && reads_destination(&b))))
                verify(NULL, mem, op, shape);
            else
                draw(mem, op, shape, 0);
            break;
        default:
            draw(mem, op, shape, 1);
            break;
    }
}

void
gfx3d_blit_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op)
{
    const shape_t shape = rects_or_line(NULL, NULL);

    draw_as_set(mem, op, &shape);
}

void
gfx3d_blit_line_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                       const gfx3d_line_pattern_t *pattern)
{
    const shape_t shape = rects_or_line(walk, pattern);

    draw_as_set(mem, op, &shape);
}

void
gfx3d_blit_triangle_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0,
                           const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center)
{
    const shape_t shape = triangle_of(v0, v1, v2, pixel_center);

    draw_as_set(mem, op, &shape);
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

/* The bytes of the memory drawn to that a blit's shape writes and reads. */
static void
footprint(const gfx3d_blit_t *op, const shape_t *shape, uint32_t size, gfx3d_extent_t *dst, gfx3d_extent_t *src)
{
    span_t d = no_span;
    span_t s = no_span;
    span_t k = no_span; /* the selector's */
    span_t n = no_span; /* the boundary's */
    span_t e = no_span; /* the residual's */
    blit_t b;

    if (blit_setup(NULL, op, &b)) {
        grow_shape(&d, &s, &b, shape, size);
        for (unsigned int i = 0; !shape->walk && !shape->v[0] && op->rects && (i < op->rect_count); i++) {
            grow_selector(&k, &b, &op->rects[i], size);
            grow_boundary(&n, &b, &op->rects[i], size);
            grow_residual(&e, &b, &op->rects[i], size);
        }
    }
    /* none of a buffer in memory of its own */
    if (op->dst.buffer.memory)
        d = no_span;
    if (op->source.surface.buffer.memory)
        s = no_span;
    if (op->select.surface.buffer.memory)
        k = no_span;
    if (op->boundary.surface.buffer.memory)
        n = no_span;
    if (op->source.residual.surface.buffer.memory)
        e = no_span;
    s.lo = (k.lo < s.lo) ? k.lo : s.lo;
    s.hi = (k.hi > s.hi) ? k.hi : s.hi;
    s.lo = (n.lo < s.lo) ? n.lo : s.lo;
    s.hi = (n.hi > s.hi) ? n.hi : s.hi;
    s.lo = (e.lo < s.lo) ? e.lo : s.lo;
    s.hi = (e.hi > s.hi) ? e.hi : s.hi;
    *dst = extent_of(&d);
    *src = extent_of(&s);
}

void
gfx3d_blit_footprint(const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk, uint32_t size, gfx3d_extent_t *dst,
                     gfx3d_extent_t *src)
{
    const shape_t shape = rects_or_line(walk, NULL);

    footprint(op, &shape, size, dst, src);
}

void
gfx3d_blit_triangle_footprint(const gfx3d_blit_t *op, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                              const gfx3d_vertex_t *v2, float pixel_center, uint32_t size, gfx3d_extent_t *dst,
                              gfx3d_extent_t *src)
{
    const shape_t shape = triangle_of(v0, v1, v2, pixel_center);

    footprint(op, &shape, size, dst, src);
}
