/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the triangle pipeline's 2D blitter: random blits
 *          and lines drawn by gfx3d_blit_memory, gfx3d_blit_line_memory
 *          and through a renderer, against a reference written pixel by
 *          pixel from what gfx3d.h says a blit does, byte for byte, and
 *          lines against transcriptions of the chips' own line walks.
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
#include <86box/gfx3d.h>
#include "gfx3d_internal.h"

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

#define VRAM     (1 << 16) /* a power of two, for wrapping */
#define OTHER    (1 << 14)
#define HOST     1000 /* host data, of no particular size */
#define CANVAS_W 64   /* pixels a surface is laid out for */
#define CANVAS_H 32
#define RECTS    4

static int            failures;
static int            cases;
static int            drew;     /* cases that changed memory */
static int            as_lines; /* the blits' tests draw a random line of each blit instead of its rectangles */
static uint32_t       rng = 0x2545f491;
static uint8_t        vram[VRAM];
static uint8_t        other[OTHER];
static uint8_t        host[HOST];
static uint8_t        before_vram[VRAM];
static uint8_t        before_other[OTHER];
static uint8_t        expected_vram[VRAM];
static uint8_t        expected_other[OTHER];
static gfx3d_memory_t vram_mem  = { vram, VRAM };
static gfx3d_memory_t other_mem = { other, OTHER };
static gfx3d_memory_t host_mem  = { host, HOST };

static gfx3d_blit_rect_t rects[RECTS];

static const gfx3d_format_t formats[] = {
    GFX3D_FMT_RGB332, GFX3D_FMT_CI8, GFX3D_FMT_Y8, GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555,
    GFX3D_FMT_ARGB4444, GFX3D_FMT_YUYV, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888, GFX3D_FMT_XRGB8888
};
#define FORMATS ((int) (sizeof(formats) / sizeof(formats[0])))

/* The channels of the formats a range key is tested with, as stored: the reference compares these fields. */
static const struct {
    gfx3d_format_t format;
    unsigned int   channels;
    unsigned int   shift[4];
    unsigned int   bits[4];
} fields[] = {
    { GFX3D_FMT_RGB332,   3, { 5, 2, 0 },      { 3, 3, 2 }    },
    { GFX3D_FMT_ARGB1555, 4, { 15, 10, 5, 0 }, { 1, 5, 5, 5 } },
    { GFX3D_FMT_RGB565,   3, { 11, 5, 0 },     { 5, 6, 5 }    },
    { GFX3D_FMT_ARGB4444, 4, { 12, 8, 4, 0 },  { 4, 4, 4, 4 } },
    { GFX3D_FMT_RGB888,   3, { 16, 8, 0 },     { 8, 8, 8 }    },
    { GFX3D_FMT_XRGB8888, 3, { 16, 8, 0 },     { 8, 8, 8 }    },
    { GFX3D_FMT_ARGB8888, 4, { 24, 16, 8, 0 }, { 8, 8, 8, 8 } },
    { GFX3D_FMT_CI8,      1, { 0 },            { 8 }          },
    { GFX3D_FMT_Y8,       1, { 0 },            { 8 }          }
};
#define FIELDS ((int) (sizeof(fields) / sizeof(fields[0])))

void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

static uint32_t
next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* lo <= v < hi */
static int
range(int lo, int hi)
{
    return lo + (int) (next() % (uint32_t) (hi - lo));
}

static void
randomize(uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++)
        p[i] = (uint8_t) next();
}

static uint32_t
random_pixel(unsigned int bytes)
{
    return (bytes >= 4) ? next() : (next() & ((1u << (8 * bytes)) - 1));
}

static void
summary(const char *name)
{
    const char *kind = as_lines ? " (lines)" : "";

    if (drew)
        printf("%s%s: %d cases, %d drew\n", name, kind, cases, drew);
    else
        printf("%s%s: %d cases\n", name, kind, cases);
    cases = 0;
    drew  = 0;
}

/* The reference, from gfx3d.h's words, sharing no code with the blitter. */

static int64_t
floor_div(int64_t a, int64_t b)
{
    return (a >= 0) ? (a / b) : -((-a + b - 1) / b);
}

static uint32_t
ref_rop(uint8_t rop, uint32_t p, uint32_t s, uint32_t d)
{
    uint32_t r = 0;

    for (int bit = 0; bit < 32; bit++) {
        const unsigned int at = (((p >> bit) & 1) << 2) | (((s >> bit) & 1) << 1) | ((d >> bit) & 1);

        r |= (uint32_t) ((rop >> at) & 1) << bit;
    }
    return r;
}

/* Pixel (x, y) of a buffer, its tiles side by side along bands of rows. */
static uint32_t
ref_address(const gfx3d_buffer_t *b, int x, int y, unsigned int bytes)
{
    const uint32_t xb = (uint32_t) x * bytes;
    const uint32_t tw = 1u << b->log2_tile_width;
    const uint32_t th = 1u << b->log2_tile_height;

    if (!b->tiled)
        return b->offset + (uint32_t) y * b->pitch + xb;
    return b->offset + ((uint32_t) y / th) * b->pitch + (xb / tw) * tw * th + ((uint32_t) y % th) * tw + xb % tw;
}

static int
ref_inside(const gfx3d_memory_t *m, int wrap, uint32_t a, unsigned int bytes)
{
    return wrap || (((uint64_t) a + bytes) <= m->size);
}

/* The bytes of vram the reference read or wrote, as the destination [0] and as the source [1]. */
static uint64_t touched_lo[2];
static uint64_t touched_hi[2];

static void
touch(int role, const gfx3d_memory_t *m, int wrap, uint32_t a, unsigned int bytes)
{
    if ((m != &vram_mem) || !ref_inside(m, wrap, a, bytes))
        return;
    for (unsigned int i = 0; i < bytes; i++) {
        const uint64_t at = ((uint64_t) a + i) % m->size;

        touched_lo[role] = (at < touched_lo[role]) ? at : touched_lo[role];
        touched_hi[role] = (at >= touched_hi[role]) ? (at + 1) : touched_hi[role];
    }
}

/* Reads view, which holds what m does or did; m is the one tracked. */
static uint32_t
ref_load(int role, const gfx3d_memory_t *m, const gfx3d_memory_t *view, int wrap, uint32_t a, unsigned int bytes)
{
    uint32_t v = 0;

    if (!ref_inside(view, wrap, a, bytes))
        return 0;
    touch(role, m, wrap, a, bytes);
    for (unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t) view->base[((uint64_t) a + i) % view->size] << (8 * i);
    return v;
}

static void
ref_store(const gfx3d_memory_t *m, int wrap, uint32_t a, unsigned int bytes, uint32_t v)
{
    if (!ref_inside(m, wrap, a, bytes))
        return;
    touch(0, m, wrap, a, bytes);
    for (unsigned int i = 0; i < bytes; i++)
        m->base[((uint64_t) a + i) % m->size] = (uint8_t) (v >> (8 * i));
}

static int
ref_covered(const gfx3d_blit_t *op, int x, int y)
{
    int including = 0;
    int inside    = 0;

    if ((x < op->clip_left) || (x >= op->clip_right) || (y < op->clip_top) || (y >= op->clip_bottom))
        return 0;
    for (unsigned int i = 0; i < op->clip_rects; i++) {
        const gfx3d_clip_rect_t *r  = &op->clip_rect[i];
        const int                in = (x >= r->left) && (x < r->right) && (y >= r->top) && (y < r->bottom);

        if (r->exclude && in)
            return 0;
        if (!r->exclude) {
            including = 1;
            inside |= in;
        }
    }
    return !including || inside;
}

static int
ref_pattern(const gfx3d_pattern_t *pat, int x, int y, uint32_t *p)
{
    const int64_t w = (int64_t) 1 << pat->log2_width;
    const int64_t h = (int64_t) 1 << pat->log2_height;
    const int64_t c = ((int64_t) x + pat->origin_x) - floor_div((int64_t) x + pat->origin_x, w) * w;
    const int64_t r = ((int64_t) y + pat->origin_y) - floor_div((int64_t) y + pat->origin_y, h) * h;
    int           bit;

    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            /* MSB first: pixel c is bit 7 - c % 8 of byte c / 8 */
            bit = pat->lsb_first ? (int) c : (int) ((c / 8) * 8 + 7 - c % 8);
            if ((pat->rows[r] >> bit) & 1) {
                *p = pat->foreground;
                return 1;
            }
            *p = pat->background;
            return !pat->transparent;
        case GFX3D_PATTERN_COLOR:
            *p = pat->pixels[r * 8 + c];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

static int
ref_texel(const gfx3d_step_t *s, int origin, int64_t i)
{
    const uint32_t acc = (uint32_t) (((uint64_t) s->phase + (uint64_t) i * s->step) & 0xffffffffu);

    return (int) (uint32_t) ((int64_t) origin + acc / s->denominator);
}

static uint32_t
ref_gradient(const gfx3d_blit_source_t *src, gfx3d_format_t format, int64_t i, int64_t j)
{
    uint32_t argb = 0;

    for (int c = 0; c < 4; c++) {
        const int64_t v = floor_div(src->start[c] + (int64_t) src->slope_x[c] * i + (int64_t) src->slope_y[c] * j, 65536);

        argb |= (uint32_t) ((v < 0) ? 0 : ((v > 255) ? 255 : v)) << (8 * (3 - c));
    }
    return gfx3d_pack_color(format, argb);
}

static int
ref_key(const gfx3d_color_key_t *key, uint32_t v)
{
    if (key->mode == GFX3D_KEY_EQUAL)
        return (v & key->mask) == (key->key & key->mask);
    if (key->mode != GFX3D_KEY_RANGE)
        return 0;
    for (int f = 0; f < FIELDS; f++) {
        if (fields[f].format != key->format)
            continue;
        for (unsigned int c = 0; c < fields[f].channels; c++) {
            const uint32_t mask = (1u << fields[f].bits[c]) - 1;
            const uint32_t at   = (v >> fields[f].shift[c]) & mask;

            if ((at < ((key->low >> fields[f].shift[c]) & mask)) || (at > ((key->high >> fields[f].shift[c]) & mask)))
                return 0;
        }
        return 1;
    }
    CHECK(!"a range key's format the reference knows");
    return 0;
}

/* S at pixel i, j of rectangle r, the source read from view, which holds what m does or did; 0 when the source
   stores nothing. K is S while sources are not converted. */
static int
ref_source(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int64_t i, int64_t j, const gfx3d_memory_t *m,
           const gfx3d_memory_t *view, uint32_t *s)
{
    const gfx3d_blit_source_t *src   = &op->source;
    const gfx3d_buffer_t      *buf   = &src->surface.buffer;
    const unsigned int         bytes = gfx3d_bytes_per_pixel(src->surface.format);
    int                        u;
    int                        v;
    uint32_t                   a;
    int64_t                    k;
    int64_t                    bit;
    int                        set;

    switch (src->kind) {
        case GFX3D_BLIT_SRC_SOLID:
            *s = src->value;
            return 1;
        case GFX3D_BLIT_SRC_GRADIENT:
            *s = ref_gradient(src, op->dst.format, i, j);
            return 1;
        case GFX3D_BLIT_SRC_SURFACE:
            a = ref_address(buf, ref_texel(&src->x, r->src_x, i), ref_texel(&src->y, r->src_y, j), bytes);
            if (src->bounded && !ref_inside(view, src->surface.wrap, a, bytes))
                return 0;
            *s = ref_load(1, m, view, src->surface.wrap, a, bytes);
            return 1;
        case GFX3D_BLIT_SRC_MONO:
            u = ref_texel(&src->x, r->src_x, i);
            v = ref_texel(&src->y, r->src_y, j);
            if (buf->tiled) {
                a   = ref_address(buf, (int) floor_div(u, 8), v, 1);
                bit = u - floor_div(u, 8) * 8;
            } else {
                k   = (int64_t) v * (src->bit_pitch ? (int64_t) src->bit_pitch : (int64_t) buf->pitch * 8) + u;
                a   = buf->offset + (uint32_t) floor_div(k, 8);
                bit = k - floor_div(k, 8) * 8;
            }
            set = (ref_load(1, m, view, src->surface.wrap, a, 1) >> (src->lsb_first ? bit : (7 - bit))) & 1;
            *s  = set ? src->foreground : src->background;
            return set || !src->transparent;
        default:
            *s = 0;
            return 1;
    }
}

/* Pixel (x, y) of the destination in dst, with its P and S (K is S), from the keys on. */
static void
ref_pixel(const gfx3d_blit_t *op, const gfx3d_memory_t *dst, int x, int y, uint32_t p, uint32_t s)
{
    const unsigned int   bytes = gfx3d_bytes_per_pixel(op->dst.format);
    const uint32_t       a     = ref_address(&op->dst.buffer, x, y, bytes);
    const uint32_t       d     = ref_load(0, dst, dst, op->dst.wrap, a, bytes);
    const int            match = ((op->source.kind != GFX3D_BLIT_SRC_NONE) && ref_key(&op->source_key, s)) ? 2 : 0;
    gfx3d_blit_outcome_t outcome;
    uint32_t             result;

    outcome = op->outcome[match + (ref_key(&op->dest_key, d) ? 1 : 0)];
    if (outcome.action == GFX3D_BLIT_STORE_NOTHING)
        return;
    result = (outcome.action == GFX3D_BLIT_STORE_KEY_XOR) ? (s ^ op->xor_value) : ref_rop(outcome.rop, p, s, d);
    ref_store(dst, op->dst.wrap, a, bytes, (result & op->write_mask) | (d & ~op->write_mask));
}

static void
ref_blit(const gfx3d_memory_t *mem, const gfx3d_blit_t *op)
{
    const gfx3d_memory_t *dst  = op->dst.buffer.memory ? op->dst.buffer.memory : mem;
    const gfx3d_memory_t *src  = op->source.surface.buffer.memory ? op->source.surface.buffer.memory : mem;
    uint8_t              *copy = (uint8_t *) malloc(src->size);
    const gfx3d_memory_t  held = { copy, src->size };

    for (unsigned int n = 0; n < op->rect_count; n++) {
        const gfx3d_blit_rect_t *r    = &op->rects[n];
        const gfx3d_memory_t    *view = src;

        /* as copied: the source as memory held it before the rectangle */
        if (op->order == GFX3D_BLIT_AS_COPIED) {
            memcpy(copy, src->base, src->size);
            view = &held;
        }
        for (int64_t row = 0; row < ((int64_t) r->bottom - r->top); row++)
            for (int64_t col = 0; col < ((int64_t) r->right - r->left); col++) {
                const int y = (int) (op->y_reverse ? (r->bottom - 1 - row) : (r->top + row));
                const int x = (int) (op->x_reverse ? (r->right - 1 - col) : (r->left + col));
                uint32_t  p;
                uint32_t  s;

                if (ref_covered(op, x, y) && ref_pattern(&op->pattern, x, y, &p)
                    && ref_source(op, r, (int64_t) x - r->left, (int64_t) y - r->top, src, view, &s))
                    ref_pixel(op, dst, x, y, p, s);
            }
    }
    free(copy);
}

/* P along a line at the pattern's position; 0 when it stores nothing. */
static int
ref_line_pattern(const gfx3d_line_pattern_t *pat, uint32_t *p)
{
    const unsigned int c = pat->position % 32;
    int                set;

    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            /* MSB first: pixel c is bit 7 - c % 8 of byte c / 8 */
            set = (pat->bits >> (pat->lsb_first ? c : ((c / 8) * 8 + 7 - c % 8))) & 1;
            *p  = set ? pat->foreground : pat->background;
            return set || !pat->transparent;
        case GFX3D_PATTERN_COLOR:
            *p = pat->colors[pat->position % 8];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

/* A line pattern one walked pixel on. */
static void
ref_line_step(gfx3d_line_pattern_t *pat)
{
    const uint64_t repeat = pat->repeat ? pat->repeat : 1;
    const uint64_t length = pat->length ? pat->length : 1;

    if (((uint64_t) pat->repeated + 1) < repeat) {
        pat->repeated++;
        return;
    }
    pat->repeated = 0;
    pat->position = (((uint64_t) pat->position + 1) < length) ? (pat->position + 1) : 0;
}

/* A line's pixels in walk order, each read from the source as the top left pixel of a rectangle at texel (0, 0);
   leaves the pattern past the walk. */
static void
ref_blit_line(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
              gfx3d_line_pattern_t *pattern)
{
    static const gfx3d_blit_rect_t origin = { 0, 0, 1, 1, 0, 0 };
    const gfx3d_memory_t          *dst    = op->dst.buffer.memory ? op->dst.buffer.memory : mem;
    const gfx3d_memory_t          *src    = op->source.surface.buffer.memory ? op->source.surface.buffer.memory : mem;
    uint8_t                       *copy   = (uint8_t *) malloc(src->size);
    const gfx3d_memory_t           held   = { copy, src->size };
    /* as copied: the source as memory held it before the line */
    const gfx3d_memory_t *view  = (op->order == GFX3D_BLIT_AS_COPIED) ? &held : src;
    int64_t               x     = walk->x;
    int64_t               y     = walk->y;
    int64_t               error = walk->error;

    memcpy(copy, src->base, src->size);
    for (unsigned int n = 0; n < walk->pixels; n++) {
        uint32_t p;
        uint32_t s;

        if (ref_covered(op, (int) x, (int) y) && ref_line_pattern(pattern, &p) && ref_source(op, &origin, 0, 0, src, view, &s))
            ref_pixel(op, dst, (int) x, (int) y, p, s);
        ref_line_step(pattern);
        if ((error > 0) || (!error && walk->step_on_zero)) {
            if (walk->y_major)
                x += walk->x_step;
            else
                y += walk->y_step;
            error = (int32_t) (uint32_t) (error + walk->decrement);
        }
        error = (int32_t) (uint32_t) (error + walk->increment);
        if (walk->y_major)
            y += walk->y_step;
        else
            x += walk->x_step;
    }
    free(copy);
}

/* A blit's rectangles, or a line of it when walk is not NULL, by the reference; leaves the pattern past the line. */
static void
ref_draw(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
         gfx3d_line_pattern_t *pattern)
{
    if (walk)
        ref_blit_line(mem, op, walk, pattern);
    else
        ref_blit(mem, op);
}

/* Draws a blit, or a line of it when walk is not NULL, with the reference and the blitter from the same memory and
   compares every byte, and where each leaves the line's pattern; the memory keeps what the blitter drew. */
static void
compare_draw(const char *name, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
             const gfx3d_line_pattern_t *pattern)
{
    gfx3d_line_pattern_t past;
    gfx3d_line_pattern_t expected;

    memset(&expected, 0, sizeof(expected));
    if (walk)
        expected = *pattern;
    memcpy(before_vram, vram, VRAM);
    memcpy(before_other, other, OTHER);
    ref_draw(&vram_mem, op, walk, &expected);
    memcpy(expected_vram, vram, VRAM);
    memcpy(expected_other, other, OTHER);
    memcpy(vram, before_vram, VRAM);
    memcpy(other, before_other, OTHER);
    if (walk) {
        gfx3d_blit_line_memory(&vram_mem, op, walk, pattern);
        past = *pattern;
        gfx3d_line_pattern_advance(&past, walk->pixels);
        CHECK((past.position == expected.position) && (past.repeated == expected.repeated));
    } else
        gfx3d_blit_memory(&vram_mem, op);
    cases++;
    drew += memcmp(expected_vram, before_vram, VRAM) || memcmp(expected_other, before_other, OTHER);
    for (size_t i = 0; i < VRAM; i++)
        if (vram[i] != expected_vram[i]) {
            fprintf(stderr, "%s%s case %d: vram byte %zu is %02x, expected %02x\n", name, walk ? " line" : "", cases, i,
                    vram[i], expected_vram[i]);
            failures++;
            return;
        }
    for (size_t i = 0; i < OTHER; i++)
        if (other[i] != expected_other[i]) {
            fprintf(stderr, "%s%s case %d: other byte %zu is %02x, expected %02x\n", name, walk ? " line" : "", cases,
                    i, other[i], expected_other[i]);
            failures++;
            return;
        }
}

/* Random descriptors. */

/* A canvas of the format somewhere in vram: in rows, or in tiles of 64 bytes by 16 rows (tiling 1) or of 128 by 32
   (tiling 2), the bands a tile wider than the canvas at random. */
static void
place(gfx3d_surface_t *sf, gfx3d_format_t format, int tiling)
{
    const unsigned int bytes = gfx3d_bytes_per_pixel(format);
    uint32_t           span;

    memset(sf, 0, sizeof(gfx3d_surface_t));
    sf->format = format;
    if (tiling) {
        const unsigned int lw    = (tiling == 1) ? 6 : 7;
        const unsigned int lh    = (tiling == 1) ? 4 : 5;
        const uint32_t     tiles = ((CANVAS_W * bytes + (1u << lw) - 1) >> lw) + (next() % 2);

        sf->buffer.tiled            = 1;
        sf->buffer.log2_tile_width  = lw;
        sf->buffer.log2_tile_height = lh;
        sf->buffer.pitch            = tiles << (lw + lh);
        span                        = sf->buffer.pitch * ((CANVAS_H >> lh) + 1);
    } else {
        sf->buffer.pitch = (CANVAS_W + (next() % 3) * 4) * bytes;
        span             = sf->buffer.pitch * CANVAS_H;
    }
    sf->buffer.offset = next() % (VRAM - span);
}

static void
random_rects(gfx3d_blit_t *op, int count, int w, int h)
{
    for (int i = 0; i < count; i++) {
        rects[i].left   = range(-4, CANVAS_W);
        rects[i].top    = range(-4, CANVAS_H);
        rects[i].right  = rects[i].left + range(1, w);
        rects[i].bottom = rects[i].top + range(1, h);
        rects[i].src_x  = range(-4, CANVAS_W);
        rects[i].src_y  = range(-4, CANVAS_H);
    }
    op->rects      = rects;
    op->rect_count = (unsigned int) count;
}

static void
random_pattern(gfx3d_pattern_t *pat, gfx3d_pattern_kind_t kind, unsigned int bytes)
{
    pat->kind        = kind;
    pat->log2_width  = (kind == GFX3D_PATTERN_COLOR) ? 3 : ((next() % 2) ? 5 : 3);
    pat->log2_height = (kind == GFX3D_PATTERN_COLOR) ? 3 : (next() % 6);
    pat->lsb_first   = next() % 2;
    pat->transparent = next() % 2;
    pat->origin_x    = range(-40, 40);
    pat->origin_y    = range(-40, 40);
    pat->foreground  = random_pixel(bytes);
    pat->background  = random_pixel(bytes);
    for (int i = 0; i < 32; i++)
        pat->rows[i] = next();
    for (int i = 0; i < 64; i++)
        pat->pixels[i] = random_pixel(bytes);
}

/* A source of the kind for the destination format, in vram unless host. */
static void
random_source(gfx3d_blit_t *op, gfx3d_blit_source_kind_t kind, int host_data)
{
    gfx3d_blit_source_t *src   = &op->source;
    const unsigned int   bytes = gfx3d_bytes_per_pixel(op->dst.format);

    src->kind = kind;
    switch (kind) {
        case GFX3D_BLIT_SRC_SOLID:
            src->value = random_pixel(bytes);
            break;
        case GFX3D_BLIT_SRC_SURFACE:
            place(&src->surface, op->dst.format, 0);
            break;
        case GFX3D_BLIT_SRC_MONO:
            place(&src->surface, GFX3D_FMT_RGB565, 0);
            src->surface.buffer.pitch = (uint32_t) range(1, 12);
            src->bit_pitch            = (next() % 2) ? 0 : (uint32_t) range(8, 100);
            src->lsb_first            = next() % 2;
            src->transparent          = next() % 2;
            src->foreground           = random_pixel(bytes);
            src->background           = random_pixel(bytes);
            if (host_data) {
                src->surface.buffer.memory = &host_mem;
                src->surface.buffer.offset = next() % 64;
            }
            break;
        case GFX3D_BLIT_SRC_GRADIENT:
            for (int c = 0; c < 4; c++) {
                src->start[c]   = (int64_t) range(-0x1000000, 0x2000000);
                src->slope_x[c] = range(-0x100000, 0x100000);
                src->slope_y[c] = range(-0x100000, 0x100000);
            }
            break;
        default:
            break;
    }
}

/* A blit of the format with random rects, pattern and source and one random ROP; keys off. */
static void
random_blit(gfx3d_blit_t *op, gfx3d_format_t format)
{
    const unsigned int bytes = gfx3d_bytes_per_pixel(format);

    gfx3d_blit_reset(op);
    place(&op->dst, format, 0);
    random_rects(op, range(1, 4), 24, 12);
    random_pattern(&op->pattern, (gfx3d_pattern_kind_t) (next() % 3), bytes);
    random_source(op, (gfx3d_blit_source_kind_t) (next() % 5), next() % 2);
    op->outcome[0].rop = (uint8_t) next();
    op->order          = (gfx3d_blit_order_t) (next() % 2);
    op->x_reverse      = next() % 2;
    op->y_reverse      = next() % 2;
    if (next() % 2) {
        op->clip_left   = 0;
        op->clip_top    = 0;
        op->clip_right  = CANVAS_W;
        op->clip_bottom = CANVAS_H;
    }
}

/* A walk through the canvas and about it: of a line between two points as Bresenham walks it, or of any error
   terms. */
static void
random_walk(gfx3d_line_walk_t *walk)
{
    memset(walk, 0, sizeof(gfx3d_line_walk_t));
    walk->x            = range(-8, CANVAS_W + 8);
    walk->y            = range(-8, CANVAS_H + 8);
    walk->pixels       = (unsigned int) range(0, 48);
    walk->y_major      = next() % 2;
    walk->x_step       = (next() % 2) ? 1 : -1;
    walk->y_step       = (next() % 2) ? 1 : -1;
    walk->step_on_zero = next() % 2;
    if (next() % 2) {
        const int major = (int) walk->pixels;
        const int minor = range(0, major + 1);

        walk->error     = 2 * minor - major;
        walk->increment = 2 * minor;
        walk->decrement = -2 * major;
    } else {
        walk->error     = range(-64, 64);
        walk->increment = range(-32, 33);
        walk->decrement = range(-64, 33);
    }
}

/* A line pattern of any kind, its length past 32 and its start past its repeat and length at times. */
static void
random_line_pattern(gfx3d_line_pattern_t *pat, unsigned int bytes)
{
    memset(pat, 0, sizeof(gfx3d_line_pattern_t));
    pat->kind        = (gfx3d_pattern_kind_t) (next() % 3);
    pat->bits        = next();
    pat->length      = (unsigned int) range(0, 36);
    pat->repeat      = (unsigned int) range(0, 5);
    pat->lsb_first   = next() % 2;
    pat->transparent = next() % 2;
    pat->foreground  = random_pixel(bytes);
    pat->background  = random_pixel(bytes);
    for (int i = 0; i < 8; i++)
        pat->colors[i] = random_pixel(bytes);
    pat->position = (unsigned int) range(0, 40);
    pat->repeated = (unsigned int) range(0, 6);
}

/* Under as_lines a random line of a blit, its walk and pattern; NULL otherwise, for its rectangles. */
static const gfx3d_line_walk_t *
random_line_of(const gfx3d_blit_t *op, gfx3d_line_walk_t *walk, gfx3d_line_pattern_t *pattern)
{
    if (!as_lines)
        return NULL;
    random_walk(walk);
    random_line_pattern(pattern, gfx3d_bytes_per_pixel(op->dst.format));
    return walk;
}

/* Draws a blit's rectangles, or under as_lines a random line of it, as compare_draw. */
static void
compare(const char *name, const gfx3d_blit_t *op)
{
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;

    compare_draw(name, op, random_line_of(op, &walk, &pattern), &pattern);
}

/* A range key over the stored channels of a format, each channel's range at random about the middle. */
static void
random_range(gfx3d_color_key_t *key, gfx3d_format_t format)
{
    key->mode   = GFX3D_KEY_RANGE;
    key->format = format;
    key->low    = 0;
    key->high   = 0;
    for (int f = 0; f < FIELDS; f++)
        if (fields[f].format == format)
            for (unsigned int c = 0; c < fields[f].channels; c++) {
                const uint32_t top = (1u << fields[f].bits[c]) - 1;

                key->low |= (next() % (top / 3 + 1)) << fields[f].shift[c];
                key->high |= (top - next() % (top / 3 + 1)) << fields[f].shift[c];
            }
}

/* The tests. */

/* gfx3d_rop3 and gfx3d_rop_operands against bit by bit, and every ROP in a blit with random P, S and D. */
static void
test_rops(void)
{
    gfx3d_blit_t op;

    for (int rop = 0; rop < 256; rop++) {
        unsigned int operands = 0;

        for (int i = 0; i < 64; i++) {
            const uint32_t p = next();
            const uint32_t s = next();
            const uint32_t d = next();

            CHECK(gfx3d_rop3((uint8_t) rop, p, s, d) == ref_rop((uint8_t) rop, p, s, d));
        }
        for (int m = 0; m < 8; m++) {
            const int r = (rop >> m) & 1;

            operands |= (((rop >> (m ^ 4)) & 1) != r) ? GFX3D_ROP_P : 0;
            operands |= (((rop >> (m ^ 2)) & 1) != r) ? GFX3D_ROP_S : 0;
            operands |= (((rop >> (m ^ 1)) & 1) != r) ? GFX3D_ROP_D : 0;
        }
        CHECK(gfx3d_rop_operands((uint8_t) rop) == operands);
    }
    CHECK(gfx3d_rop_operands(0xcc) == GFX3D_ROP_S);
    CHECK(gfx3d_rop_operands(0xf0) == GFX3D_ROP_P);
    CHECK(gfx3d_rop_operands(0x55) == GFX3D_ROP_D);
    CHECK(gfx3d_rop_operands(0x00) == 0);
    CHECK(gfx3d_rop_operands(0x5a) == (GFX3D_ROP_P | GFX3D_ROP_D));
    CHECK(gfx3d_rop_operands(0xb8) == (GFX3D_ROP_P | GFX3D_ROP_S | GFX3D_ROP_D));

    randomize(vram, VRAM);
    for (int rop = 0; rop < 256; rop++) {
        const gfx3d_format_t format = formats[rop % FORMATS];

        random_blit(&op, format);
        random_pattern(&op.pattern, GFX3D_PATTERN_COLOR, gfx3d_bytes_per_pixel(format));
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        op.outcome[0].rop = (uint8_t) rop;
        compare("rops", &op);
    }
    summary("rops");
}

/* Every combination of the four outcomes, with equal and range keys on both sides, over every source kind. */
static void
test_outcomes(void)
{
    static const gfx3d_format_t keyed[] = { GFX3D_FMT_RGB332, GFX3D_FMT_ARGB1555, GFX3D_FMT_RGB565,
                                            GFX3D_FMT_ARGB4444, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888 };
    gfx3d_blit_t                op;

    randomize(vram, VRAM);
    for (int combination = 0; combination < 81; combination++)
        for (int mode = GFX3D_KEY_EQUAL; mode <= GFX3D_KEY_RANGE; mode++)
            for (int kind = GFX3D_BLIT_SRC_NONE; kind <= GFX3D_BLIT_SRC_GRADIENT; kind++) {
                const gfx3d_format_t format = keyed[next() % (sizeof(keyed) / sizeof(keyed[0]))];

                random_blit(&op, format);
                random_source(&op, (gfx3d_blit_source_kind_t) kind, next() % 2);
                for (int k = 0, c = combination; k < 4; k++, c /= 3) {
                    op.outcome[k].action = (gfx3d_blit_action_t) (c % 3);
                    op.outcome[k].rop    = (uint8_t) next();
                }
                op.xor_value = next();
                if (mode == GFX3D_KEY_EQUAL) {
                    /* two bits compared: about a quarter match */
                    op.source_key.mode = GFX3D_KEY_EQUAL;
                    op.source_key.mask = (1u << (next() % 16)) | (1u << (next() % 16));
                    op.source_key.key  = next();
                    op.dest_key.mode   = GFX3D_KEY_EQUAL;
                    op.dest_key.mask   = (1u << (next() % 16)) | (1u << (next() % 16));
                    op.dest_key.key    = next();
                } else {
                    random_range(&op.source_key, format);
                    random_range(&op.dest_key, format);
                }
                compare("outcomes", &op);
            }
    summary("outcomes");
}

/* Every format, with write masks of random bits and of whole bytes. */
static void
test_formats_and_masks(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int f = 0; f < FORMATS; f++)
        for (int i = 0; i < 60; i++) {
            random_blit(&op, formats[f]);
            op.write_mask = (i % 3) ? next() : (0xffu << (8 * (next() % 4)));
            compare("formats and masks", &op);
        }
    summary("formats and masks");
}

/* Clip bounds and including and excluding clip rectangles. */
static void
test_clip(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 1000; i++) {
        random_blit(&op, formats[i % FORMATS]);
        random_rects(&op, range(1, RECTS + 1), 40, 24);
        op.clip_left   = range(-8, 32);
        op.clip_top    = range(-8, 16);
        op.clip_right  = op.clip_left + range(0, 60);
        op.clip_bottom = op.clip_top + range(0, 30);
        op.clip_rects  = (unsigned int) range(0, GFX3D_MAX_CLIP_RECTS + 1);
        for (int c = 0; c < GFX3D_MAX_CLIP_RECTS; c++) {
            op.clip_rect[c].left    = range(-8, CANVAS_W);
            op.clip_rect[c].top     = range(-8, CANVAS_H);
            op.clip_rect[c].right   = op.clip_rect[c].left + range(0, 30);
            op.clip_rect[c].bottom  = op.clip_rect[c].top + range(0, 20);
            op.clip_rect[c].exclude = next() % 2;
        }
        compare("clip", &op);
    }
    summary("clip");
}

/* Mono sources: host bits and video memory bits, in rows and in tiles, bit pitches, leading bits, both bit orders,
   transparent and opaque. */
static void
test_mono_sources(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(host, HOST);
    for (int i = 0; i < 600; i++) {
        random_blit(&op, formats[i % FORMATS]);
        random_source(&op, GFX3D_BLIT_SRC_MONO, (i % 3) == 0);
        if ((i % 3) == 2) {
            place(&op.source.surface, GFX3D_FMT_ARGB8888, 1 + (next() % 2)); /* bits in tiles */
            op.source.bit_pitch = 0;
        }
        for (int r = 0; r < RECTS; r++)
            rects[r].src_x = range(-8, 64);
        if (next() % 2)
            op.pattern.kind = GFX3D_PATTERN_SOLID;
        compare("mono sources", &op);
    }
    summary("mono sources");
}

/* Mono patterns 8 and 32 wide, 1 to 32 high, and colour patterns, at origins about the destination's. */
static void
test_patterns(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 600; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_pattern(&op.pattern, (i % 4) ? GFX3D_PATTERN_MONO : GFX3D_PATTERN_COLOR, gfx3d_bytes_per_pixel(format));
        if (op.pattern.kind == GFX3D_PATTERN_MONO)
            op.pattern.log2_width = (unsigned int) range(0, 6);
        if (next() % 2)
            op.outcome[0].rop = (next() % 2) ? 0xf0 : 0x5a; /* PATCOPY, PATINVERT */
        compare("patterns", &op);
    }
    summary("patterns");
}

/* Gradients that run out of 0 to 255 both ways inside a rectangle, clipped and not. */
static void
test_gradients(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 300; i++) {
        random_blit(&op, formats[i % FORMATS]);
        random_source(&op, GFX3D_BLIT_SRC_GRADIENT, 0);
        op.pattern.kind = GFX3D_PATTERN_SOLID;
        if (i % 2)
            op.outcome[0].rop = 0xcc;
        compare("gradients", &op);
    }
    summary("gradients");
}

/* Destinations and sources in tiles of 64 x 16 and 128 x 32, past their bands' width too. */
static void
test_tiled(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 600; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const int            tiling = 1 + (i / FORMATS) % 2;

        random_blit(&op, format);
        random_rects(&op, range(1, 4), 80, 40);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        if ((i % 3) != 1)
            place(&op.dst, format, tiling);
        if ((i % 3) != 0)
            place(&op.source.surface, format, 3 - tiling);
        compare("tiled", &op);
    }
    summary("tiled");
}

/* Surfaces that run past the end of memory, wrapping and not, and at negative coordinates. */
static void
test_wrap(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 400; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_source(&op, (next() % 2) ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_MONO, 0);
        if (next() % 2)
            place(&op.dst, format, 1 + (next() % 2));
        op.dst.buffer.offset            = VRAM - (uint32_t) range(1, 4000);
        op.source.surface.buffer.offset = VRAM - (uint32_t) range(1, 4000);
        op.dst.wrap                     = i % 2;
        op.source.surface.wrap          = (i / 2) % 2;
        op.clip_left                    = INT_MIN;
        op.clip_top                     = INT_MIN;
        op.clip_right                   = INT_MAX;
        op.clip_bottom                  = INT_MAX;
        if (next() % 2)
            for (int r = 0; r < RECTS; r++) {
                rects[r].left -= 20;
                rects[r].src_y -= 20;
            }
        compare("wrap", &op);
    }
    summary("wrap");
}

/* A bounded source stores nothing for a texel not wholly in its memory: host bytes that run out, and video memory
   past its end. */
static void
test_bounded(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(host, HOST);
    for (int i = 0; i < 300; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

        random_blit(&op, format);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        op.source.bounded = (i % 4) != 0;
        if (i % 2) {
            op.source.surface.buffer.memory = &host_mem;
            op.source.surface.buffer.pitch  = (uint32_t) range(4, 24) * bytes;
            op.source.surface.buffer.offset = (uint32_t) range(0, 600);
        } else
            op.source.surface.buffer.offset = VRAM - (uint32_t) range(1, 3000);
        compare("bounded", &op);
    }
    summary("bounded");
}

/* A surface copied onto itself, a few pixels away in each of the 8 directions, in either order and every walk
   direction; as copied, every destination pixel holds what its source held before. */
static void
test_overlap(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int dir = 0; dir < 9; dir++) {
        const int dx = dir % 3 - 1;
        const int dy = dir / 3 - 1;

        if (!dx && !dy)
            continue;
        for (int order = GFX3D_BLIT_AS_COPIED; order <= GFX3D_BLIT_WALKED; order++)
            for (int walk = 0; walk < 4; walk++)
                for (int distance = 1; distance <= 7; distance += 3)
                    for (int f = 0; f < 3; f++) {
                        static const gfx3d_format_t overlapped[] = { GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888 };
                        const unsigned int          bytes        = gfx3d_bytes_per_pixel(overlapped[f]);

                        random_blit(&op, overlapped[f]);
                        op.pattern.kind = GFX3D_PATTERN_SOLID;
                        op.source.kind  = GFX3D_BLIT_SRC_SURFACE;
                        place(&op.dst, overlapped[f], (walk + f) % 3);
                        op.source.surface = op.dst;
                        op.outcome[0].rop = 0xcc;
                        op.order          = (gfx3d_blit_order_t) order;
                        op.x_reverse      = walk & 1;
                        op.y_reverse      = walk >> 1;
                        op.rect_count     = 1;
                        rects[0].src_x    = 20;
                        rects[0].src_y    = 10;
                        rects[0].left     = 20 + dx * distance;
                        rects[0].top      = 10 + dy * distance;
                        rects[0].right    = rects[0].left + 24;
                        rects[0].bottom   = rects[0].top + 12;
                        compare("overlap", &op);
                        if (order != GFX3D_BLIT_AS_COPIED)
                            continue;
                        for (int y = rects[0].top; y < rects[0].bottom; y++)
                            for (int x = rects[0].left; x < rects[0].right; x++) {
                                const uint32_t to   = gfx3d_address(&op.dst.buffer, x, y, bytes);
                                const uint32_t from = gfx3d_address(&op.dst.buffer, x - dx * distance, y - dy * distance, bytes);

                                CHECK(!memcmp(vram + to, before_vram + from, bytes));
                            }
                    }
    }
    summary("overlap");
}

/* Sources read through steps other than a copy's, nearest. */
static void
test_steps(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 300; i++) {
        random_blit(&op, formats[i % FORMATS]);
        random_source(&op, (i % 2) ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_MONO, 0);
        for (int axis = 0; axis < 2; axis++) {
            gfx3d_step_t *s = axis ? &op.source.y : &op.source.x;

            s->denominator = (next() % 2) ? 65536 : (uint32_t) range(1, 40);
            s->step        = next() % (3 * s->denominator + 1);
            s->phase       = next() % (2 * s->denominator);
        }
        compare("steps", &op);
    }
    summary("steps");
}

/* Destinations and sources in memory other than the one drawn to. */
static void
test_other_memory(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 200; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        op.dst.buffer.offset %= OTHER / 2;
        op.source.surface.buffer.offset %= OTHER / 2;
        if (i % 3 != 1)
            op.dst.buffer.memory = &other_mem;
        if (i % 3 != 0)
            op.source.surface.buffer.memory = &other_mem;
        compare("other memory", &op);
    }
    summary("other memory");
}

/* The footprint holds every byte of the memory drawn to that a blit reads or writes. */
static void
test_footprint(void)
{
    gfx3d_blit_t             op;
    gfx3d_extent_t           dst;
    gfx3d_extent_t           src;
    gfx3d_line_walk_t        walk;
    gfx3d_line_pattern_t     pattern;
    const gfx3d_line_walk_t *line;

    randomize(vram, VRAM);
    randomize(host, HOST);
    for (int i = 0; i < 1000; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        if (i % 4)
            random_source(&op, (i % 2) ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_MONO, (i % 8) == 1);
        if ((i % 5) == 0)
            place(&op.dst, format, 1 + (next() % 2));
        if ((i % 7) == 0) {
            op.dst.buffer.offset = VRAM - (uint32_t) range(1, 4000);
            op.dst.wrap          = next() % 2;
        }
        if ((i % 11) == 0) {
            op.source.x.step        = (uint32_t) range(0, 200);
            op.source.x.denominator = (uint32_t) range(1, 60);
        }
        line          = random_line_of(&op, &walk, &pattern);
        touched_lo[0] = touched_lo[1] = UINT64_MAX;
        touched_hi[0] = touched_hi[1] = 0;
        ref_draw(&vram_mem, &op, line, &pattern);
        gfx3d_blit_footprint(&op, line, VRAM, &dst, &src);
        CHECK((touched_lo[0] >= touched_hi[0])
              || ((touched_lo[0] >= dst.offset) && (touched_hi[0] <= ((uint64_t) dst.offset + dst.size))));
        CHECK((touched_lo[1] >= touched_hi[1])
              || ((touched_lo[1] >= src.offset) && (touched_hi[1] <= ((uint64_t) src.offset + src.size))));
        CHECK(((uint64_t) dst.offset + dst.size) <= VRAM);
        CHECK(((uint64_t) src.offset + src.size) <= VRAM);
        if (op.dst.wrap && (touched_lo[0] < touched_hi[0]))
            CHECK((dst.offset == 0) && (dst.size == VRAM));
        cases++;
    }
    /* none for memory of its own */
    random_blit(&op, GFX3D_FMT_RGB565);
    random_source(&op, GFX3D_BLIT_SRC_MONO, 1);
    op.dst.buffer.memory = &other_mem;
    line                 = random_line_of(&op, &walk, &pattern);
    gfx3d_blit_footprint(&op, line, VRAM, &dst, &src);
    CHECK(!dst.size && !src.size);
    if (as_lines) {
        /* a line's box about its pixels inside the clip bounds: of a row, its bytes from the first to the last */
        random_blit(&op, GFX3D_FMT_RGB888);
        op.clip_left   = 0;
        op.clip_top    = 0;
        op.clip_right  = CANVAS_W;
        op.clip_bottom = CANVAS_H;
        memset(&walk, 0, sizeof(walk));
        walk.x      = -5;
        walk.y      = range(0, CANVAS_H);
        walk.pixels = 40;
        walk.x_step = 1;
        gfx3d_blit_footprint(&op, &walk, VRAM, &dst, &src);
        CHECK((dst.offset == gfx3d_address(&op.dst.buffer, 0, walk.y, 3)) && (dst.size == 35 * 3));
        walk.x = CANVAS_W;
        gfx3d_blit_footprint(&op, &walk, VRAM, &dst, &src);
        CHECK(!dst.size && !src.size);
    }
    summary("footprint");
}

/* The defaults copy: a rectangle of a surface onto itself as memmove would. */
static void
test_reset(void)
{
    gfx3d_blit_t            op;
    const gfx3d_blit_rect_t r = { 3, 2, 40, 20, 5, 4 };

    gfx3d_blit_reset(&op);
    CHECK((op.write_mask == 0xffffffff) && (op.clip_left == INT_MIN) && (op.clip_bottom == INT_MAX));
    CHECK((op.source.x.step == 1) && (op.source.y.denominator == 1));
    for (int k = 0; k < 4; k++)
        CHECK((op.outcome[k].action == GFX3D_BLIT_STORE_ROP) && (op.outcome[k].rop == 0xcc));
    CHECK((op.source_key.mode == GFX3D_KEY_OFF) && (op.dest_key.mode == GFX3D_KEY_OFF));

    randomize(vram, VRAM);
    memcpy(before_vram, vram, VRAM);
    op.dst.buffer.pitch            = 128;
    op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer.pitch = 128;
    op.rects                       = &r;
    op.rect_count                  = 1;
    gfx3d_blit_memory(&vram_mem, &op);
    for (int y = r.top; y < r.bottom; y++)
        CHECK(!memcmp(vram + y * 128 + r.left * 2, before_vram + (y - r.top + r.src_y) * 128 + r.src_x * 2,
                      (size_t) (r.right - r.left) * 2));
}

/* The lines of the chips' own code, transcribed for these tests only: each pixel walked in order, and the P stored
   there, if any. */

#define CHIP_PIXELS 64
#define CHIP_X      48 /* where the chips' lines start, in a canvas 128 pixels wide */
#define CHIP_Y      48

typedef struct chip_line_t {
    unsigned int count;
    int          x[CHIP_PIXELS];
    int          y[CHIP_PIXELS];
    int          stores[CHIP_PIXELS];
    uint32_t     p[CHIP_PIXELS];
    int          tracked;  /* the chip keeps a pattern position past the line: */
    unsigned int advanced; /* after so many pixels */
    unsigned int position;
    unsigned int repeated;
} chip_line_t;

/* The Rage 128's line registers. */
typedef struct rage_regs_t {
    uint32_t     bres_err; /* DST_BRES_ERR, _INC, _DEC, _LNTH */
    uint32_t     bres_inc;
    uint32_t     bres_dec;
    uint32_t     bres_lnth;
    int          y_major; /* DP_CNTL */
    int          x_dir;
    int          y_dir;
    int          last_pel;
    int          brush_type; /* DP_GUI_MASTER_CNTL */
    uint8_t      brush_data[32];
    int          lsb_first; /* DP_BYTE_PIX_ORDER */
    int          phase;     /* BRUSH_Y_X [20:16] */
    uint32_t     fg;        /* DP_BRUSH_FRGD_CLR */
    uint32_t     bg;        /* DP_BRUSH_BKGD_CLR */
    unsigned int bpp;
} rage_regs_t;

/* The Banshee's line registers. */
typedef struct banshee_regs_t {
    int      src_x;
    int      src_y;
    int      dst_x;
    int      dst_y;
    int      line;     /* LINE draws the last pixel, POLYLINE not */
    int      stippled; /* COMMAND_STIPPLE_LINE */
    int      trans_mono;
    uint32_t line_stipple;
    int      rep_cnt; /* lineStyle */
    int      bit_mask_size;
    int      pix_pos;
    int      bit_pos;
    uint32_t fore;
    uint32_t back;
} banshee_regs_t;

static void
chip_plot(chip_line_t *line, int x, int y, int stores, uint32_t p)
{
    if (line->count >= CHIP_PIXELS) {
        CHECK(!"a chip line of at most CHIP_PIXELS pixels");
        return;
    }
    line->x[line->count]      = x;
    line->y[line->count]      = y;
    line->stores[line->count] = stores;
    line->p[line->count]      = p;
    line->count++;
}

static uint32_t
load_le(const uint8_t *p, unsigned int bytes)
{
    uint32_t v = 0;

    for (unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t) p[i] << (8 * i);
    return v;
}

/* rage128_2d_pat32_bit */
static int
rage_pat32_bit(int lsb_first, uint32_t pat32, int phase)
{
    return lsb_first ? (pat32 >> (phase & 31)) & 1 : (pat32 >> ((phase & 31) ^ 7)) & 1;
}

/* rage128_2d_line (vid_ati_rage128_2d.c), unclipped: a packet line from (x0, y0) to (x1, y1); brush types 6 and 7
   read DATA0 at the phase, others draw the foreground. */
static void
rage_line(const rage_regs_t *r, int x0, int y0, int x1, int y1, chip_line_t *out)
{
    const int      pat_en = (r->brush_type == 6) || (r->brush_type == 7);
    const int      pat_la = r->brush_type == 7;
    const uint32_t pat32  = load_le(r->brush_data, 4);
    int            phase  = r->phase;
    int            dx     = x1 > x0 ? x1 - x0 : x0 - x1;
    int            dy     = y1 > y0 ? y1 - y0 : y0 - y1;
    int            sx     = x0 < x1 ? 1 : -1;
    int            sy     = y0 < y1 ? 1 : -1;
    int            err    = dx - dy;

    memset(out, 0, sizeof(chip_line_t));
    for (;;) {
        int set    = 1;
        int at_end = (x0 == x1 && y0 == y1);
        int e2;

        if (at_end && !r->last_pel)
            break;
        if (pat_en) {
            set = rage_pat32_bit(r->lsb_first, pat32, phase);
            phase++;
        }
        chip_plot(out, x0, y0, set || !pat_la, set ? r->fg : r->bg);
        if (at_end)
            break;
        e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
    /* rage128_2d_line_phase_done */
    out->tracked  = pat_en;
    out->advanced = out->count;
    out->position = (unsigned int) phase & 0x1f;
}

/* rage128_2d_bres_line, unclipped, from (x, y). */
static void
rage_bres_line(const rage_regs_t *r, int x, int y, chip_line_t *out)
{
    const int      bt     = r->brush_type;
    const uint32_t data0  = load_le(r->brush_data, 4);
    int            pat_en = (bt == 2 || bt == 3 || bt == 6 || bt == 7);
    int            pat_la = (bt == 3 || bt == 7);
    int            col_en = (bt == 11);
    uint32_t       pat32  = (bt == 2 || bt == 3) ? (data0 & 0xffu) * 0x01010101u : data0;
    int            phase  = r->phase;
    int            ymajor = r->y_major;
    int            xstep  = r->x_dir ? 1 : -1;
    int            ystep  = r->y_dir ? 1 : -1;
    /* BRES_SIGN */
    int     zero_pos = (!ymajor && ystep < 0) || (ymajor && xstep < 0);
    int     n        = (int) (r->bres_lnth & 0x3fff);
    int32_t inc      = (int32_t) (r->bres_inc << 12) >> 12;
    int32_t dec      = (int32_t) (r->bres_dec << 12) >> 12;
    int32_t e        = (int32_t) (r->bres_err << 12) >> 12;

    memset(out, 0, sizeof(chip_line_t));
    for (int i = 0; i < n; i++) {
        int      set   = 1;
        uint32_t colpx = 0;

        if (pat_en) {
            set = rage_pat32_bit(r->lsb_first, pat32, phase);
            phase++;
        } else if (col_en) {
            colpx = load_le(r->brush_data + (phase & 7) * r->bpp, r->bpp);
            phase++;
        }
        chip_plot(out, x, y, set || !pat_la, col_en ? colpx : (set ? r->fg : r->bg));
        if (zero_pos ? e >= 0 : e > 0) {
            if (ymajor)
                x += xstep;
            else
                y += ystep;
            e += dec;
        }
        e += inc;
        if (ymajor)
            y += ystep;
        else
            x += xstep;
    }
    out->tracked  = pat_en || col_en;
    out->advanced = out->count;
    out->position = (unsigned int) phase & 0x1f;
}

/* step_line (vid_voodoo_banshee_blitter.c) */
static void
banshee_step(banshee_regs_t *r)
{
    if (r->pix_pos == r->rep_cnt) {
        r->pix_pos = 0;
        if (r->bit_pos == r->bit_mask_size)
            r->bit_pos = 0;
        else
            r->bit_pos++;
    } else
        r->pix_pos++;
}

/* banshee_do_line, unclipped; the stipple's bit masked as unsigned. */
static void
banshee_line(banshee_regs_t r, chip_line_t *out)
{
    int      dx      = abs(r.dst_x - r.src_x);
    int      dy      = abs(r.dst_y - r.src_y);
    int      x_inc   = (r.dst_x > r.src_x) ? 1 : -1;
    int      y_inc   = (r.dst_y > r.src_y) ? 1 : -1;
    int      x       = r.src_x;
    int      y       = r.src_y;
    uint32_t stipple = r.stippled ? r.line_stipple : ~0u;
    uint32_t mask;
    int      error;

    memset(out, 0, sizeof(chip_line_t));
    if (dx > dy) /*X major*/
    {
        error = dx / 2;
        while (x != r.dst_x) {
            mask = stipple & (1u << r.bit_pos);
            chip_plot(out, x, y, !r.trans_mono || mask, mask ? r.fore : r.back);
            error -= dy;
            if (error < 0) {
                error += dx;
                y += y_inc;
            }
            x += x_inc;
            banshee_step(&r);
        }
    } else /*Y major*/
    {
        error = dy / 2;
        while (y != r.dst_y) {
            mask = stipple & (1u << r.bit_pos);
            chip_plot(out, x, y, !r.trans_mono || mask, mask ? r.fore : r.back);
            error -= dx;
            if (error < 0) {
                error += dy;
                x += x_inc;
            }
            y += y_inc;
            banshee_step(&r);
        }
    }
    /* steps for every pixel but the last */
    out->tracked  = 1;
    out->advanced = out->count;
    if (r.line) {
        mask = stipple & (1u << r.bit_pos);
        chip_plot(out, x, y, !r.trans_mono || mask, mask ? r.fore : r.back);
    }
    out->position = (unsigned int) r.bit_pos;
    out->repeated = (unsigned int) r.pix_pos;
}

/* The translations onto gfx3d, as the chips would make them. */

/* A line between two points in the endpoint form: e0 = 2m - M, increment 2m, decrement -2M, a minor step while
   e > 0, y major when dy > dx; M pixels, or M + 1 with the last. */
static void
endpoint_walk(int x0, int y0, int x1, int y1, int last, gfx3d_line_walk_t *walk)
{
    const int dx    = abs(x1 - x0);
    const int dy    = abs(y1 - y0);
    const int major = (dy > dx) ? dy : dx;
    const int minor = (dy > dx) ? dx : dy;

    memset(walk, 0, sizeof(gfx3d_line_walk_t));
    walk->x         = x0;
    walk->y         = y0;
    walk->pixels    = (unsigned int) (major + (last ? 1 : 0));
    walk->y_major   = dy > dx;
    walk->x_step    = (x1 < x0) ? -1 : 1;
    walk->y_step    = (y1 < y0) ? -1 : 1;
    walk->error     = 2 * minor - major;
    walk->increment = 2 * minor;
    walk->decrement = -2 * major;
}

/* A Rage brush of a type along a line, from the phase over 32 positions: 2 and 3 the 8x1 row four times, 6 and 7
   DATA0, mono (3 and 7 transparent); 11 the eight colour pixels; others solid. */
static void
rage_pattern(const rage_regs_t *r, int type, gfx3d_line_pattern_t *pat)
{
    const uint32_t data0 = load_le(r->brush_data, 4);

    memset(pat, 0, sizeof(gfx3d_line_pattern_t));
    pat->kind        = GFX3D_PATTERN_SOLID;
    pat->length      = 32;
    pat->repeat      = 1;
    pat->lsb_first   = r->lsb_first;
    pat->transparent = (type == 3) || (type == 7);
    pat->foreground  = r->fg;
    pat->background  = r->bg;
    pat->position    = (unsigned int) r->phase;
    if ((type == 2) || (type == 3) || (type == 6) || (type == 7)) {
        pat->kind = GFX3D_PATTERN_MONO;
        pat->bits = (type <= 3) ? ((data0 & 0xff) * 0x01010101u) : data0;
    } else if (type == 11) {
        pat->kind = GFX3D_PATTERN_COLOR;
        for (unsigned int k = 0; k < 8; k++)
            pat->colors[k] = load_le(r->brush_data + k * r->bpp, r->bpp);
    }
}

/* A packet line: the endpoint form, and only brush types 6 and 7 as patterns. */
static void
rage_packet_walk(const rage_regs_t *r, int x0, int y0, int x1, int y1, gfx3d_line_walk_t *walk,
                 gfx3d_line_pattern_t *pat)
{
    endpoint_walk(x0, y0, x1, y1, r->last_pel, walk);
    rage_pattern(r, ((r->brush_type == 6) || (r->brush_type == 7)) ? r->brush_type : 13, pat);
}

/* A register line: the error terms sign extended from 20 bits, LNTH from 14, a zero error stepping the minor axis
   for an x-major line with Y_DIR 0 and a y-major one with X_DIR 0. */
static void
rage_bres_walk(const rage_regs_t *r, int x, int y, gfx3d_line_walk_t *walk, gfx3d_line_pattern_t *pat)
{
    memset(walk, 0, sizeof(gfx3d_line_walk_t));
    walk->x            = x;
    walk->y            = y;
    walk->pixels       = r->bres_lnth & 0x3fff;
    walk->y_major      = r->y_major;
    walk->x_step       = r->x_dir ? 1 : -1;
    walk->y_step       = r->y_dir ? 1 : -1;
    walk->error        = (int32_t) (r->bres_err << 12) >> 12;
    walk->increment    = (int32_t) (r->bres_inc << 12) >> 12;
    walk->decrement    = (int32_t) (r->bres_dec << 12) >> 12;
    walk->step_on_zero = r->y_major ? !r->x_dir : !r->y_dir;
    rage_pattern(r, r->brush_type, pat);
}

/* A Banshee line: e0 = m - M/2, increment m, decrement -M, strict; y major unless dx > dy; M pixels, M + 1 for
   LINE; the stipple LSB first, size + 1 bits, each rep + 1 pixels. */
static void
banshee_walk(const banshee_regs_t *r, gfx3d_line_walk_t *walk, gfx3d_line_pattern_t *pat)
{
    const int dx    = abs(r->dst_x - r->src_x);
    const int dy    = abs(r->dst_y - r->src_y);
    const int major = (dx > dy) ? dx : dy;
    const int minor = (dx > dy) ? dy : dx;

    memset(walk, 0, sizeof(gfx3d_line_walk_t));
    walk->x         = r->src_x;
    walk->y         = r->src_y;
    walk->pixels    = (unsigned int) (major + (r->line ? 1 : 0));
    walk->y_major   = !(dx > dy);
    walk->x_step    = (r->dst_x > r->src_x) ? 1 : -1;
    walk->y_step    = (r->dst_y > r->src_y) ? 1 : -1;
    walk->error     = minor - major / 2;
    walk->increment = minor;
    walk->decrement = -major;
    memset(pat, 0, sizeof(gfx3d_line_pattern_t));
    pat->kind        = GFX3D_PATTERN_MONO;
    pat->bits        = r->stippled ? r->line_stipple : ~0u;
    pat->length      = (unsigned int) r->bit_mask_size + 1;
    pat->repeat      = (unsigned int) r->rep_cnt + 1;
    pat->lsb_first   = 1;
    pat->transparent = r->trans_mono;
    pat->foreground  = r->fore;
    pat->background  = r->back;
    pat->position    = (unsigned int) r->bit_pos;
    pat->repeated    = (unsigned int) r->pix_pos;
}

static void
random_rage(rage_regs_t *r, unsigned int bpp)
{
    static const int types[] = { 0, 2, 3, 6, 7, 11, 13 };

    memset(r, 0, sizeof(rage_regs_t));
    r->brush_type = types[next() % (sizeof(types) / sizeof(types[0]))];
    randomize(r->brush_data, sizeof(r->brush_data));
    r->lsb_first = next() % 2;
    r->phase     = range(0, 32);
    r->fg        = random_pixel(bpp);
    r->bg        = random_pixel(bpp);
    r->bpp       = bpp;
}

/* The registers the X server's driver sets for a line of dx, dy: err = 2m - M less its bias bit, inc 2m, dec -2M. */
static void
rage_driver_regs(rage_regs_t *r, int dx, int dy, int last, int bias)
{
    const int major = (abs(dy) > abs(dx)) ? abs(dy) : abs(dx);
    const int minor = (abs(dy) > abs(dx)) ? abs(dx) : abs(dy);

    r->y_major   = abs(dy) > abs(dx);
    r->x_dir     = dx >= 0;
    r->y_dir     = dy >= 0;
    r->bres_err  = (uint32_t) (2 * minor - major - bias) & 0xfffff;
    r->bres_inc  = (uint32_t) (2 * minor) & 0xfffff;
    r->bres_dec  = (uint32_t) (-2 * major) & 0xfffff;
    r->bres_lnth = (uint32_t) (major + last);
}

static void
random_banshee(banshee_regs_t *r, int dx, int dy, int line, unsigned int bpp)
{
    memset(r, 0, sizeof(banshee_regs_t));
    r->src_x         = CHIP_X;
    r->src_y         = CHIP_Y;
    r->dst_x         = CHIP_X + dx;
    r->dst_y         = CHIP_Y + dy;
    r->line          = line;
    r->stippled      = next() % 4 != 0;
    r->trans_mono    = next() % 2;
    r->line_stipple  = next();
    r->rep_cnt       = range(0, 4);
    r->bit_mask_size = range(0, 32);
    r->pix_pos       = range(0, r->rep_cnt + 1);
    r->bit_pos       = range(0, r->bit_mask_size + 1);
    r->fore          = random_pixel(bpp);
    r->back          = random_pixel(bpp);
}

/* Draws a chip's line through gfx3d from its walk and pattern, storing P as it is, and compares every byte with the
   chip's stores and where the pattern ends with where the chip keeps it; then with eight colours along the line,
   which land on the chip's pixels in its order. */
static void
check_chip_line(const char *name, gfx3d_format_t format, const gfx3d_line_walk_t *walk,
                const gfx3d_line_pattern_t *pattern, const chip_line_t *chip)
{
    const unsigned int   bytes = gfx3d_bytes_per_pixel(format);
    gfx3d_line_pattern_t order;
    gfx3d_line_pattern_t past = *pattern;
    gfx3d_blit_t         op;

    gfx3d_blit_reset(&op);
    op.dst.format       = format;
    op.dst.buffer.pitch = 128 * bytes;
    op.outcome[0].rop   = 0xf0; /* PATCOPY */
    CHECK(walk->pixels == chip->count);
    gfx3d_line_pattern_advance(&past, chip->advanced);
    CHECK(!chip->tracked || ((past.position == chip->position) && (past.repeated == chip->repeated)));

    memset(&order, 0, sizeof(order));
    order.kind   = GFX3D_PATTERN_COLOR;
    order.length = 8;
    for (int k = 0; k < 8; k++)
        order.colors[k] = (uint32_t) (k + 1) * 0x01010101u;
    for (int pass = 0; pass < 2; pass++) {
        memcpy(expected_vram, vram, VRAM);
        for (unsigned int n = 0; n < chip->count; n++)
            if (pass || chip->stores[n])
                gfx3d_store_le(expected_vram + gfx3d_address(&op.dst.buffer, chip->x[n], chip->y[n], bytes), bytes,
                               pass ? order.colors[n % 8] : chip->p[n]);
        gfx3d_blit_line_memory(&vram_mem, &op, walk, pass ? &order : pattern);
        cases++;
        if (memcmp(vram, expected_vram, VRAM)) {
            fprintf(stderr, "%s case %d: %s differ\n", name, cases, pass ? "the pixels walked" : "the pixels stored");
            failures++;
        }
    }
}

/* Lines of every octant up to 16 pixels each way, with and without the last pixel, drawn from the walks and
   patterns the Rage 128's packet and register lines and the Banshee's lines translate to, against those chips' own
   code; then register lines of any error terms, lengths and directions. */
static void
test_line_walks(void)
{
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;
    chip_line_t          chip;
    rage_regs_t          rage;
    banshee_regs_t       banshee;

    randomize(vram, VRAM);
    for (int dy = -16; dy <= 16; dy++)
        for (int dx = -16; dx <= 16; dx++)
            for (int last = 0; last <= 1; last++) {
                const gfx3d_format_t format = formats[next() % FORMATS];
                const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

                random_rage(&rage, bytes);
                rage.last_pel = last;
                rage_line(&rage, CHIP_X, CHIP_Y, CHIP_X + dx, CHIP_Y + dy, &chip);
                rage_packet_walk(&rage, CHIP_X, CHIP_Y, CHIP_X + dx, CHIP_Y + dy, &walk, &pattern);
                check_chip_line("rage128 packet line", format, &walk, &pattern, &chip);
                for (int bias = 0; bias <= 1; bias++) {
                    rage_driver_regs(&rage, dx, dy, last, bias);
                    rage_bres_line(&rage, CHIP_X, CHIP_Y, &chip);
                    rage_bres_walk(&rage, CHIP_X, CHIP_Y, &walk, &pattern);
                    check_chip_line("rage128 register line", format, &walk, &pattern, &chip);
                }
                random_banshee(&banshee, dx, dy, last, bytes);
                banshee_line(banshee, &chip);
                banshee_walk(&banshee, &walk, &pattern);
                check_chip_line("banshee line", format, &walk, &pattern, &chip);
            }
    for (int i = 0; i < 3000; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_rage(&rage, gfx3d_bytes_per_pixel(format));
        rage.y_major = next() % 2;
        rage.x_dir   = next() % 2;
        rage.y_dir   = next() % 2;
        /* the fields' high bits are not theirs */
        rage.bres_err  = next() >> (i % 13);
        rage.bres_inc  = next() >> (i % 13);
        rage.bres_dec  = next() >> (i % 11);
        rage.bres_lnth = (next() & ~0x3fffu) | (uint32_t) range(0, 40);
        rage_bres_line(&rage, CHIP_X, CHIP_Y, &chip);
        rage_bres_walk(&rage, CHIP_X, CHIP_Y, &walk, &pattern);
        check_chip_line("rage128 register line", format, &walk, &pattern, &chip);
    }
    summary("line walks");
}

/* Draws a pattern along a row of an RGB565 canvas preset to 5555h, foreground FFFFh and background 0: F where a
   pixel took the foreground, B the background, . neither. */
static void
pattern_row(gfx3d_line_pattern_t *pat, unsigned int pixels, char *row)
{
    gfx3d_blit_t      op;
    gfx3d_line_walk_t walk;

    gfx3d_blit_reset(&op);
    op.dst.buffer.pitch = 256;
    op.outcome[0].rop   = 0xf0;
    pat->foreground     = 0xffff;
    pat->background     = 0;
    memset(&walk, 0, sizeof(walk));
    walk.pixels = pixels;
    walk.x_step = 1;
    memset(vram, 0x55, 256);
    gfx3d_blit_line_memory(&vram_mem, &op, &walk, pat);
    for (unsigned int i = 0; i < pixels; i++) {
        const uint32_t v = gfx3d_load_le(vram + 2 * i, 2);

        row[i] = (v == 0xffff) ? 'F' : (v ? '.' : 'B');
    }
    row[pixels] = 0;
}

/* Mono line patterns, repeated, of lengths below 8 and past 32, both bit orders, transparent or not, and colour
   ones, from starts inside and past their repeat and length, against the reference; and rows of a few spelled
   out. */
static void
test_line_patterns(void)
{
    gfx3d_blit_t         op;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pat;
    char                 row[64];

    randomize(vram, VRAM);
    for (int i = 0; i < 1000; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_walk(&walk);
        random_line_pattern(&pat, gfx3d_bytes_per_pixel(format));
        pat.kind = (i % 4) ? GFX3D_PATTERN_MONO : GFX3D_PATTERN_COLOR;
        if (next() % 2)
            op.outcome[0].rop = (next() % 2) ? 0xf0 : 0x5a; /* PATCOPY, PATINVERT */
        compare_draw("line patterns", &op, &walk, &pat);
    }

    memset(&pat, 0, sizeof(pat));
    pat.kind   = GFX3D_PATTERN_MONO;
    pat.bits   = 0x00000181;
    pat.length = 16;
    pattern_row(&pat, 20, row); /* MSB first: bits 7 and 0 are pixels 0 and 7, bit 8 pixel 15 */
    CHECK(!strcmp(row, "FBBBBBBFBBBBBBBFFBBB"));
    pat.lsb_first = 1;
    pattern_row(&pat, 20, row);
    CHECK(!strcmp(row, "FBBBBBBFFBBBBBBBFBBB"));
    pat.bits        = 0x2;
    pat.length      = 3;
    pat.repeat      = 2;
    pat.transparent = 1;
    pat.position    = 1;
    pat.repeated    = 1;
    pattern_row(&pat, 12, row); /* one pixel left of bit 1 */
    CHECK(!strcmp(row, "F....FF....F"));
    pat.length   = 0; /* as 1: bit 0, every pixel */
    pat.position = 0;
    pattern_row(&pat, 4, row);
    CHECK(!strcmp(row, "...."));
    pat.kind      = GFX3D_PATTERN_COLOR;
    pat.colors[1] = 0xffff;
    pat.length    = 37;
    pat.repeat    = 1;
    pat.position  = 30;
    pattern_row(&pat, 14, row); /* colour position mod 8, back to 0 after 36 */
    CHECK(!strcmp(row, "BBBFBBBBFBBBBB"));
    cases += 5;
    summary("line patterns");
}

/* gfx3d_line_pattern_advance by any count against a pixel at a time, and by two counts against their sum; the
   pattern carried across the segments of a polyline through a renderer, one of them clipped away; and a walk of no
   pixels. */
static void
test_line_positions(void)
{
    static const int corners[6][2] = {
        { 2,  2   },
        { 40, 20  },
        { 70, 25  },
        { 60, -10 },
        { 80, -20 },
        { 20, 30  }
    };
    static uint8_t       drawn[VRAM];
    const gfx3d_memory_t drawn_mem = { drawn, VRAM };
    gfx3d_line_pattern_t a;
    gfx3d_line_pattern_t b;
    gfx3d_line_walk_t    walk;
    gfx3d_blit_t         op;
    gfx3d_renderer_t    *renderer;

    for (int i = 0; i < 3000; i++) {
        const uint32_t n = (uint32_t) range(0, 300);

        random_line_pattern(&a, 2);
        if ((i % 7) == 0)
            a.position = UINT_MAX - (unsigned int) range(0, 2);
        if ((i % 11) == 0)
            a.repeated = UINT_MAX - (unsigned int) range(0, 2);
        b = a;
        gfx3d_line_pattern_advance(&a, n);
        for (uint32_t k = 0; k < n; k++)
            ref_line_step(&b);
        CHECK((a.position == b.position) && (a.repeated == b.repeated));
        cases++;
    }
    for (int i = 0; i < 1000; i++) {
        const uint32_t m = next() >> 1;
        const uint32_t n = next() >> 1;

        random_line_pattern(&a, 2);
        a.repeat = (unsigned int) range(0, 2000);
        a.length = next() % 100000;
        b        = a;
        gfx3d_line_pattern_advance(&a, m + n);
        gfx3d_line_pattern_advance(&b, m);
        gfx3d_line_pattern_advance(&b, n);
        CHECK((a.position == b.position) && (a.repeated == b.repeated));
        cases++;
    }

    random_blit(&op, GFX3D_FMT_RGB565);
    op.clip_left   = 8;
    op.clip_top    = 4;
    op.clip_right  = 56;
    op.clip_bottom = 28;
    random_line_pattern(&a, 2);
    a.kind = GFX3D_PATTERN_MONO;
    b      = a;
    randomize(vram, VRAM);
    memcpy(drawn, vram, VRAM);
    renderer = gfx3d_renderer_create(&vram_mem, GFX3D_BACKEND_SOFTWARE);
    CHECK(renderer != NULL);
    if (!renderer)
        return;
    for (int i = 0; i < 5; i++) {
        endpoint_walk(corners[i][0], corners[i][1], corners[i + 1][0], corners[i + 1][1], 0, &walk);
        ref_blit_line(&drawn_mem, &op, &walk, &b);
        CHECK(gfx3d_blit_line(renderer, &op, &walk, &a) == GFX3D_BLIT_LANDED);
        CHECK((a.position == b.position) && (a.repeated == b.repeated));
        cases++;
    }
    walk.pixels = 0;
    memcpy(before_vram, vram, VRAM);
    CHECK(gfx3d_blit_line(renderer, &op, &walk, &a) == GFX3D_BLIT_LANDED);
    CHECK((a.position == b.position) && (a.repeated == b.repeated) && !memcmp(vram, before_vram, VRAM));
    gfx3d_renderer_close(renderer);
    CHECK(!memcmp(vram, drawn, VRAM));
    summary("line positions");
}

/* A line through its own source texel reads it as it was before the line, or as it walks. */
static void
test_line_sources(void)
{
    gfx3d_blit_t         op;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;

    for (int order = GFX3D_BLIT_AS_COPIED; order <= GFX3D_BLIT_WALKED; order++) {
        const uint32_t texel = 0x1234;

        gfx3d_blit_reset(&op);
        op.dst.buffer.pitch = 256;
        op.source.kind      = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface   = op.dst;
        op.source.x.phase   = 5; /* texel (5, 3) */
        op.source.y.phase   = 3;
        op.order            = (gfx3d_blit_order_t) order;
        op.outcome[0].rop   = 0x66; /* S ^ D */
        memset(&walk, 0, sizeof(walk));
        walk.y      = 3;
        walk.pixels = 12;
        walk.x_step = 1;
        memset(&pattern, 0, sizeof(pattern));
        randomize(vram, VRAM);
        gfx3d_store_le(vram + 3 * 256 + 5 * 2, 2, texel);
        compare_draw("line sources", &op, &walk, &pattern);
        for (int x = 0; x < 12; x++) {
            const uint32_t was = gfx3d_load_le(before_vram + 3 * 256 + x * 2, 2);
            const uint32_t s   = ((x <= 5) || (order == GFX3D_BLIT_AS_COPIED)) ? texel : 0;

            CHECK(gfx3d_load_le(vram + 3 * 256 + x * 2, 2) == (was ^ s));
        }
    }
    summary("line sources");
}

/* gfx3d_blit_line and gfx3d_blit on a software renderer land at once, after the triangles the batch holds and before
   the ones drawn after them, on one thread and on two; the line returns its pattern past it. */
static void
test_renderer(void)
{
    static const float corners[9][2] = {
        { 0,  0  },
        { 40, 2  },
        { 2,  30 },
        { 36, 4  },
        { 64, 10 },
        { 44, 32 },
        { 10, 20 },
        { 50, 28 },
        { 20, 31 }
    };
    static uint8_t          drawn[VRAM];
    const gfx3d_memory_t    drawn_mem = { drawn, VRAM };
    const gfx3d_blit_rect_t copy      = { 30, 6, 60, 26, 4, 2 };
    gfx3d_state_t           st;
    gfx3d_vertex_t          v[9];
    gfx3d_blit_t            op;
    gfx3d_line_walk_t       walk;
    gfx3d_line_pattern_t    pattern;
    gfx3d_line_pattern_t    past;

    gfx3d_state_reset(&st);
    st.color_buffer.pitch = CANVAS_W * 2;
    st.clip_right         = CANVAS_W;
    st.clip_bottom        = CANVAS_H;
    st.gouraud            = 0;
    memset(v, 0, sizeof(v));
    for (int i = 0; i < 9; i++) {
        v[i].x      = corners[i][0];
        v[i].y      = corners[i][1];
        v[i].attr.r = (float) (i * 28);
        v[i].attr.g = 200.0f;
        v[i].attr.b = (float) (255 - i * 25);
        v[i].attr.a = 255.0f;
    }
    gfx3d_blit_reset(&op);
    op.dst.buffer            = st.color_buffer;
    op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer = st.color_buffer;
    op.source.surface.format = GFX3D_FMT_RGB565;
    op.source.x.phase        = 20; /* the line reads texel (20, 8), which the first triangle draws */
    op.source.y.phase        = 8;
    op.pattern.kind          = GFX3D_PATTERN_MONO;
    op.pattern.rows[0]       = 0x5a5a5a5a;
    op.pattern.rows[3]       = 0xffff0000;
    op.pattern.foreground    = 0x001f;
    op.outcome[0].rop        = 0x6c; /* S ^ (P & D) */
    op.rects                 = &copy;
    op.rect_count            = 1;
    endpoint_walk(2, 28, 60, 3, 1, &walk);
    memset(&pattern, 0, sizeof(pattern));
    pattern.kind       = GFX3D_PATTERN_MONO;
    pattern.bits       = 0x3c3c3c3c;
    pattern.length     = 20;
    pattern.repeat     = 2;
    pattern.foreground = 0xf800;
    past               = pattern;
    gfx3d_line_pattern_advance(&past, walk.pixels);

    randomize(vram, VRAM);
    memcpy(before_vram, vram, VRAM);
    memcpy(drawn, vram, VRAM);
    gfx3d_draw_triangle(&drawn_mem, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_blit_line_memory(&drawn_mem, &op, &walk, &pattern);
    gfx3d_draw_triangle(&drawn_mem, &st, &v[3], &v[4], &v[5], 0.5f);
    gfx3d_blit_memory(&drawn_mem, &op);
    gfx3d_draw_triangle(&drawn_mem, &st, &v[6], &v[7], &v[8], 0.5f);

    for (int threads = 1; threads <= 2; threads++) {
        gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&vram_mem, GFX3D_BACKEND_SOFTWARE);
        gfx3d_blit_t         none     = op;
        gfx3d_line_pattern_t along    = pattern;

        CHECK(renderer != NULL);
        if (!renderer)
            return;
        gfx3d_renderer_set_threads(renderer, threads);
        memcpy(vram, before_vram, VRAM);
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_deferred(renderer) == (threads > 1)); /* held in the batch */
        CHECK(gfx3d_blit_line(renderer, &op, &walk, &along) == GFX3D_BLIT_LANDED);
        CHECK(!gfx3d_deferred(renderer));
        CHECK((along.position == past.position) && (along.repeated == past.repeated));
        gfx3d_draw(renderer, &st, &v[3], &v[4], &v[5], 0.5f);
        CHECK(gfx3d_deferred(renderer) == (threads > 1));
        CHECK(gfx3d_blit(renderer, &op) == GFX3D_BLIT_LANDED);
        CHECK(!gfx3d_deferred(renderer));
        none.rect_count = 0;
        CHECK(gfx3d_blit(renderer, &none) == GFX3D_BLIT_LANDED);
        gfx3d_draw(renderer, &st, &v[6], &v[7], &v[8], 0.5f);
        gfx3d_synchronize(renderer);
        gfx3d_renderer_close(renderer);
        CHECK(!memcmp(vram, drawn, VRAM));
        cases++;
    }
    summary("renderer");
}

int
main(void)
{
    /* the blits' tests, then the same with a random line of each blit */
    for (as_lines = 0; as_lines <= 1; as_lines++) {
        test_rops();
        test_outcomes();
        test_formats_and_masks();
        test_clip();
        test_mono_sources();
        test_gradients();
        test_tiled();
        test_wrap();
        test_bounded();
        test_steps();
        test_other_memory();
        test_footprint();
    }
    as_lines = 0;
    test_patterns();
    test_overlap();
    test_reset();
    test_line_walks();
    test_line_patterns();
    test_line_positions();
    test_line_sources();
    test_renderer();

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
