/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the triangle pipeline's 2D blitter: random blits
 *          drawn by gfx3d_blit_memory and through a renderer, against a
 *          reference written pixel by pixel from what gfx3d.h says a
 *          blit does, byte for byte.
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
static int            drew; /* cases that changed memory */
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
    if (drew)
        printf("%s: %d cases, %d drew\n", name, cases, drew);
    else
        printf("%s: %d cases\n", name, cases);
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

static void
ref_blit(const gfx3d_memory_t *mem, const gfx3d_blit_t *op)
{
    const gfx3d_memory_t *dst   = op->dst.buffer.memory ? op->dst.buffer.memory : mem;
    const gfx3d_memory_t *src   = op->source.surface.buffer.memory ? op->source.surface.buffer.memory : mem;
    const unsigned int    bytes = gfx3d_bytes_per_pixel(op->dst.format);
    uint8_t              *copy  = (uint8_t *) malloc(src->size);
    const gfx3d_memory_t  held  = { copy, src->size };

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
                const int            y = (int) (op->y_reverse ? (r->bottom - 1 - row) : (r->top + row));
                const int            x = (int) (op->x_reverse ? (r->right - 1 - col) : (r->left + col));
                gfx3d_blit_outcome_t outcome;
                uint32_t             p;
                uint32_t             s;
                uint32_t             d;
                uint32_t             a;
                uint32_t             result;
                int                  match;

                if (!ref_covered(op, x, y) || !ref_pattern(&op->pattern, x, y, &p)
                    || !ref_source(op, r, (int64_t) x - r->left, (int64_t) y - r->top, src, view, &s))
                    continue;
                a       = ref_address(&op->dst.buffer, x, y, bytes);
                d       = ref_load(0, dst, dst, op->dst.wrap, a, bytes);
                match   = ((op->source.kind != GFX3D_BLIT_SRC_NONE) && ref_key(&op->source_key, s)) ? 2 : 0;
                outcome = op->outcome[match + (ref_key(&op->dest_key, d) ? 1 : 0)];
                if (outcome.action == GFX3D_BLIT_STORE_NOTHING)
                    continue;
                result = (outcome.action == GFX3D_BLIT_STORE_KEY_XOR) ? (s ^ op->xor_value) : ref_rop(outcome.rop, p, s, d);
                ref_store(dst, op->dst.wrap, a, bytes, (result & op->write_mask) | (d & ~op->write_mask));
            }
    }
    free(copy);
}

/* Draws a blit with the reference and the blitter from the same memory and compares every byte; the memory keeps
   what the blitter drew. */
static void
compare(const char *name, const gfx3d_blit_t *op)
{
    memcpy(before_vram, vram, VRAM);
    memcpy(before_other, other, OTHER);
    ref_blit(&vram_mem, op);
    memcpy(expected_vram, vram, VRAM);
    memcpy(expected_other, other, OTHER);
    memcpy(vram, before_vram, VRAM);
    memcpy(other, before_other, OTHER);
    gfx3d_blit_memory(&vram_mem, op);
    cases++;
    drew += memcmp(expected_vram, before_vram, VRAM) || memcmp(expected_other, before_other, OTHER);
    for (size_t i = 0; i < VRAM; i++)
        if (vram[i] != expected_vram[i]) {
            fprintf(stderr, "%s case %d: vram byte %zu is %02x, expected %02x\n", name, cases, i, vram[i], expected_vram[i]);
            failures++;
            return;
        }
    for (size_t i = 0; i < OTHER; i++)
        if (other[i] != expected_other[i]) {
            fprintf(stderr, "%s case %d: other byte %zu is %02x, expected %02x\n", name, cases, i, other[i],
                    expected_other[i]);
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
    gfx3d_blit_t   op;
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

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
        touched_lo[0] = touched_lo[1] = UINT64_MAX;
        touched_hi[0] = touched_hi[1] = 0;
        ref_blit(&vram_mem, &op);
        gfx3d_blit_footprint(&op, VRAM, &dst, &src);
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
    gfx3d_blit_footprint(&op, VRAM, &dst, &src);
    CHECK(!dst.size && !src.size);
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

/* gfx3d_blit on a software renderer lands at once, after the triangles the batch holds and before the ones drawn
   after it, on one thread and on two. */
static void
test_renderer(void)
{
    static const float corners[6][2] = {
        { 0,  0  },
        { 40, 2  },
        { 2,  30 },
        { 36, 4  },
        { 64, 10 },
        { 44, 32 }
    };
    static uint8_t          drawn[VRAM];
    const gfx3d_memory_t    drawn_mem = { drawn, VRAM };
    const gfx3d_blit_rect_t copy      = { 30, 6, 60, 26, 4, 2 };
    gfx3d_state_t           st;
    gfx3d_vertex_t          v[6];
    gfx3d_blit_t            op;

    gfx3d_state_reset(&st);
    st.color_buffer.pitch = CANVAS_W * 2;
    st.clip_right         = CANVAS_W;
    st.clip_bottom        = CANVAS_H;
    st.gouraud            = 0;
    memset(v, 0, sizeof(v));
    for (int i = 0; i < 6; i++) {
        v[i].x      = corners[i][0];
        v[i].y      = corners[i][1];
        v[i].attr.r = (float) (i * 40);
        v[i].attr.g = 200.0f;
        v[i].attr.b = (float) (255 - i * 30);
        v[i].attr.a = 255.0f;
    }
    gfx3d_blit_reset(&op);
    op.dst.buffer            = st.color_buffer;
    op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer = st.color_buffer;
    op.source.surface.format = GFX3D_FMT_RGB565;
    op.pattern.kind          = GFX3D_PATTERN_MONO;
    op.pattern.rows[0]       = 0x5a5a5a5a;
    op.pattern.rows[3]       = 0xffff0000;
    op.pattern.foreground    = 0x001f;
    op.outcome[0].rop        = 0x6c; /* S ^ (P & D) */
    op.rects                 = &copy;
    op.rect_count            = 1;

    randomize(vram, VRAM);
    memcpy(before_vram, vram, VRAM);
    memcpy(drawn, vram, VRAM);
    gfx3d_draw_triangle(&drawn_mem, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_blit_memory(&drawn_mem, &op);
    gfx3d_draw_triangle(&drawn_mem, &st, &v[3], &v[4], &v[5], 0.5f);

    for (int threads = 1; threads <= 2; threads++) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&vram_mem, GFX3D_BACKEND_SOFTWARE);
        gfx3d_blit_t      none     = op;

        CHECK(renderer != NULL);
        if (!renderer)
            return;
        gfx3d_renderer_set_threads(renderer, threads);
        memcpy(vram, before_vram, VRAM);
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_deferred(renderer) == (threads > 1)); /* held in the batch */
        CHECK(gfx3d_blit(renderer, &op) == GFX3D_BLIT_LANDED);
        CHECK(!gfx3d_deferred(renderer));
        none.rect_count = 0;
        CHECK(gfx3d_blit(renderer, &none) == GFX3D_BLIT_LANDED);
        gfx3d_draw(renderer, &st, &v[3], &v[4], &v[5], 0.5f);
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
    test_rops();
    test_outcomes();
    test_formats_and_masks();
    test_clip();
    test_mono_sources();
    test_patterns();
    test_gradients();
    test_tiled();
    test_wrap();
    test_bounded();
    test_overlap();
    test_steps();
    test_other_memory();
    test_footprint();
    test_reset();
    test_renderer();

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
