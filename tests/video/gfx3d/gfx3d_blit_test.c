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
 *          lines against transcriptions of the chips' own line walks;
 *          and blits among triangles a renderer's threads hold, against
 *          the same on one thread.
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
static int            as_triangles; /* or a random triangle of it */
static gfx3d_vertex_t triangle[3];  /* that triangle, and its pixel centre */
static float          triangle_center;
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
    { GFX3D_FMT_XRGB1555, 3, { 10, 5, 0 },     { 5, 5, 5 }    },
    { GFX3D_FMT_RGB565,   3, { 11, 5, 0 },     { 5, 6, 5 }    },
    { GFX3D_FMT_ARGB4444, 4, { 12, 8, 4, 0 },  { 4, 4, 4, 4 } },
    { GFX3D_FMT_RGB888,   3, { 16, 8, 0 },     { 8, 8, 8 }    },
    { GFX3D_FMT_XRGB8888, 3, { 16, 8, 0 },     { 8, 8, 8 }    },
    { GFX3D_FMT_XRGB8888_LOW2, 3, { 16, 8, 0 }, { 8, 8, 8 }   }, /* its top 8 bits; at RGB10 all 10 */
    { GFX3D_FMT_ARGB2101010, 4, { 30, 22, 12, 2 }, { 2, 8, 8, 8 } }, /* and its */
    { GFX3D_FMT_ARGB8888, 4, { 24, 16, 8, 0 }, { 8, 8, 8, 8 } },
    { GFX3D_FMT_CI8,      1, { 0 },            { 8 }          },
    { GFX3D_FMT_Y8,       1, { 0 },            { 8 }          }
};
#define FIELDS ((int) (sizeof(fields) / sizeof(fields[0])))

/* The RGB formats gfx3d packs, which convert between one another. */
static const gfx3d_format_t rgb_formats[] = { GFX3D_FMT_RGB332, GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555,
                                              GFX3D_FMT_RGB565, GFX3D_FMT_ARGB4444, GFX3D_FMT_RGB888,
                                              GFX3D_FMT_ARGB8888, GFX3D_FMT_XRGB8888 };
#define RGB_FORMATS ((int) (sizeof(rgb_formats) / sizeof(rgb_formats[0])))

/* The YUV matrices the chips convert with, as their code does (vid_ati_rage128_2d.c, vid_voodoo_banshee_blitter.c):
   the Rage 128's for DP_CONVERSION_TEMP 0 and 1, and the Banshee's, which reads byte 1 as Cr and byte 3 as Cb and
   stores red where blue goes: offsets -453 * 128, 88 * 128 + 183 * 128 + 255 (its green, y - ((88 Cb + 183 Cr) >> 8),
   rounds the other way) and -359 * 128. */
static const gfx3d_yuv_matrix_t rage_yuv[2] = {
    { { { 144, 0, 400 }, { 144, -50, -104 }, { 144, 256, 0 } }, { -53504, 17408, -35072 }, 7 },
    { { { 144, 0, 200 }, { 144, -50, -104 }, { 144, 256, 0 } }, { -27904, 17408, -35072 }, 7 }
};
static const gfx3d_yuv_matrix_t banshee_yuv = {
    .coef   = { { 256, 0, 453 }, { 256, -183, -88 }, { 256, 359, 0 } },
    .offset = { -57984,          34943,              -45952          },
    .shift  = 8
};

/* The RIVA 128's dither of a 10-bit channel into 5 bits, as its 2D pipeline and its Z points dither one, transcribed:
   whether a channel a fraction f of eighths of a step above its top 5 bits takes one more at (x, y), green on
   patterns of its own. */
static int
riva_dither_bit(unsigned int f, int x, int y, int green)
{
    static const int blocks[4][4] = {
        { 0, 1, 1, 0 },
        { 0, 0, 1, 0 },
        { 0, 0, 1, 1 },
        { 1, 1, 1, 1 }
    };
    const int tx = x & 1;
    const int ty = y & 1;
    int       z  = blocks[(y >> 2) & 3][(x >> 2) & 3] ^ green;

    if (f & 1)
        z ^= ((x ^ y) >> 1) & 1;
    switch (f) {
        case 1:
            return !tx && !ty && z;
        case 2:
            return !(tx ^ ty) && (tx ^ z);
        case 3:
            return !(tx ^ ty) && (!tx || z);
        case 4:
            return !(tx ^ ty);
        case 5:
            return !(tx ^ ty) || (tx && !ty && z);
        case 6:
            return !(tx ^ ty) || (ty ^ z);
        case 7:
            return tx || !ty || z;
        default:
            return 0;
    }
}

static gfx3d_dither_t riva_dither;

static void
make_riva_dither(void)
{
    memset(&riva_dither, 0, sizeof(riva_dither));
    for (int c = 0; c < 4; c++)
        for (unsigned int f = 0; f < 8; f++)
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++)
                    riva_dither.pattern[c][f][y] |= (uint16_t) (riva_dither_bit(f, x, y, c == 2) << x);
}

static int blit_logs; /* lines verify mode logged */

void
pclog(const char *fmt, ...)
{
    va_list ap;

    if (!strncmp(fmt, "gfx3d: blit", 11))
        blit_logs++;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

static void
set_env(const char *name, const char *value)
{
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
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

/* A pixel of bytes; of 0 (under a byte, I1 and I4), any value, its bits past the pixel's for the blit to drop. */
static uint32_t
random_pixel(unsigned int bytes)
{
    return ((bytes >= 4) || !bytes) ? next() : (next() & ((1u << (8 * bytes)) - 1));
}

static void
summary(const char *name)
{
    const char *kind = as_lines ? " (lines)" : (as_triangles ? " (triangles)" : "");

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

    if (b->layout != GFX3D_LAYOUT_TILES)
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

/* The bits of a pixel of a format under a byte, I1's and I4's; 0 for one of whole bytes. */
static unsigned int
ref_sub(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_I1:
            return 1;
        case GFX3D_FMT_I4:
            return 4;
        default:
            return 0;
    }
}

/* The bits of a pixel of a format. */
static unsigned int
ref_bits(gfx3d_format_t format)
{
    return ref_sub(format) ? ref_sub(format) : (8 * gfx3d_bytes_per_pixel(format));
}

/* Those bits set. */
static uint32_t
ref_ones(gfx3d_format_t format)
{
    return (ref_bits(format) >= 32) ? 0xffffffff : ((1u << ref_bits(format)) - 1);
}

/* The address of pixel (x, y) of a surface, or of the byte that holds one of n bits under a byte, *shift the lowest of
   its bits there: pixel x's bits lie x * n on along its row, a byte's first pixel in its top bits, or with lsb_first
   in its low ones. */
static uint32_t
ref_place(const gfx3d_surface_t *sf, int x, int y, unsigned int *shift)
{
    const unsigned int n  = ref_sub(sf->format);
    const int64_t      at = (int64_t) x * n;
    const unsigned int in = (unsigned int) (at - floor_div(at, 8) * 8); /* from the byte's first pixel's top */

    *shift = 0;
    if (!n)
        return ref_address(&sf->buffer, x, y, gfx3d_bytes_per_pixel(sf->format));
    *shift = sf->lsb_first ? in : (8 - n - in);
    return ref_address(&sf->buffer, (int) floor_div(at, 8), y, 1);
}

/* The bytes a pixel of a format is read and written by. */
static unsigned int
ref_bytes(gfx3d_format_t format)
{
    return ref_sub(format) ? 1 : gfx3d_bytes_per_pixel(format);
}

/* Pixel (x, y) of a surface, read from view, which holds what m does or did. */
static uint32_t
ref_read(int role, const gfx3d_memory_t *m, const gfx3d_memory_t *view, const gfx3d_surface_t *sf, int x, int y)
{
    unsigned int   shift;
    const uint32_t a = ref_place(sf, x, y, &shift);

    return (ref_load(role, m, view, sf->wrap, a, ref_bytes(sf->format)) >> shift) & ref_ones(sf->format);
}

/* Stores pixel (x, y) of a surface, one under a byte leaving the rest of its byte. */
static void
ref_write(const gfx3d_memory_t *m, const gfx3d_surface_t *sf, int x, int y, uint32_t v)
{
    unsigned int   shift;
    const uint32_t a    = ref_place(sf, x, y, &shift);
    const uint32_t bits = ref_ones(sf->format) << shift;

    if (ref_sub(sf->format))
        v = (ref_load(0, m, m, sf->wrap, a, 1) & ~bits) | ((v << shift) & bits);
    ref_store(m, sf->wrap, a, ref_bytes(sf->format), v);
}

/* Whether a blit stores 4:2:2 pairs, a YUYV or UYVY destination, which draws at GFX3D_BLIT_STORED. */
static int
ref_pairs(const gfx3d_blit_t *op)
{
    return (op->dst.format == GFX3D_FMT_YUYV) || (op->dst.format == GFX3D_FMT_UYVY);
}

/* Whether a Y8 destination stores the Y of a colour by to_yuv: one not all zero, at GFX3D_BLIT_STORED. */
static int
ref_lumas(const gfx3d_blit_t *op)
{
    static const gfx3d_rgb_yuv_matrix_t none;

    return (op->dst.format == GFX3D_FMT_Y8) && (op->precision == GFX3D_BLIT_STORED) && memcmp(&op->to_yuv, &none, sizeof(none));
}

/* Whether a blit draws at GFX3D_BLIT_RGB10. */
static int
ref_at_rgb10(const gfx3d_blit_t *op)
{
    return (op->precision == GFX3D_BLIT_RGB10) && !ref_pairs(op);
}

/* Whether YUV_FILTERED passes a source's Y, U and V into a 4:2:2 destination unconverted. */
static int
ref_passes(const gfx3d_blit_t *op)
{
    const gfx3d_format_t f = op->source.surface.format;

    return ref_pairs(op) && (op->source.convert == GFX3D_CONVERT_YUV_FILTERED)
        && ((f == GFX3D_FMT_YUYV) || (f == GFX3D_FMT_UYVY) || (f == GFX3D_FMT_AYUV8888));
}

/* Whether a blit blends S with D: a selected one does not, nor one into 4:2:2 of a source that is not a colour. */
static int
ref_blending(const gfx3d_blit_t *op)
{
    return op->blend.enable && (op->select.kind == GFX3D_SELECT_NONE)
        && (!ref_pairs(op) || (op->source.convert != GFX3D_CONVERT_BYTES));
}

/* Whether a blit draws, as gfx3d_surface_t says of pixels under a byte: in rows, at GFX3D_BLIT_STORED, S not blended
   with D, a source of them nearest by bytes. */
static int
ref_draws(const gfx3d_blit_t *op)
{
    const gfx3d_blit_source_t *src    = &op->source;
    const int                  blends = ref_blending(op)
        && ((src->kind == GFX3D_BLIT_SRC_SURFACE) || (ref_at_rgb10(op) && op->blend.factor_bits));

    if (ref_sub(op->dst.format)
        && ((op->dst.buffer.layout != GFX3D_LAYOUT_ROWS) || (op->precision != GFX3D_BLIT_STORED) || blends))
        return 0;
    if (op->triples.enable
        && ((gfx3d_bytes_per_pixel(op->dst.format) != 1) || (op->precision != GFX3D_BLIT_STORED) || blends))
        return 0;
    return (src->kind != GFX3D_BLIT_SRC_SURFACE) || !ref_sub(src->surface.format)
        || ((src->surface.buffer.layout == GFX3D_LAYOUT_ROWS) && (src->convert == GFX3D_CONVERT_BYTES)
            && (src->filter != GFX3D_FILTER_LINEAR));
}

/* Byte (phase + x) mod 3 of v's 24 bits, packed 24 bpp's at pixel x. */
static uint32_t
ref_triple(const gfx3d_blit_t *op, uint32_t v, int x)
{
    const int64_t k = (int64_t) op->triples.phase + x;

    return (v >> (8 * (k - floor_div(k, 3) * 3))) & 0xff;
}

/* The x a rectangle's pixel x reads the pattern at: under triples, floor(x / 3) of a mono one. */
static int
ref_pattern_x(const gfx3d_blit_t *op, int x)
{
    return (op->triples.enable && (op->pattern.kind == GFX3D_PATTERN_MONO)) ? (int) floor_div(x, 3) : x;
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
    /* as far as the kind reaches: mono 32 by 32 or 64 in a row or a column, colour 64 pixels, its rows w pixels
       apart */
    const int     color = pat->kind == GFX3D_PATTERN_COLOR;
    const int     row64 = !color && (pat->log2_width >= 6) && !pat->log2_height;
    const int     col64 = !color && (pat->log2_height >= 6) && !pat->log2_width;
    const int64_t lw    = row64 ? 6 : ((pat->log2_width < (color ? 6u : 5u)) ? pat->log2_width : (color ? 6 : 5));
    const int64_t lh    = col64 ? 6 : ((pat->log2_height < (color ? (6u - lw) : 5u)) ? pat->log2_height : (color ? (6 - lw) : 5));
    const int64_t w     = (int64_t) 1 << lw;
    const int64_t h     = (int64_t) 1 << lh;
    const int64_t c = ((int64_t) x + pat->origin_x) - floor_div((int64_t) x + pat->origin_x, w) * w;
    const int64_t r = ((int64_t) y + pat->origin_y) - floor_div((int64_t) y + pat->origin_y, h) * h;
    int64_t       k = c; /* the pixel in its word, the word rows[r], or of 64 in one string rows[k / 32] */
    uint32_t      word;
    int           bit;

    switch (pat->kind) {
        case GFX3D_PATTERN_MONO:
            if (row64 || col64)
                k = r * w + c;
            word = (row64 || col64) ? pat->rows[k / 32] : pat->rows[r];
            k %= 32;
            /* MSB first: pixel k is bit 7 - k % 8 of byte k / 8 */
            bit = pat->lsb_first ? (int) k : (int) ((k / 8) * 8 + 7 - k % 8);
            if ((word >> bit) & 1) {
                *p = pat->foreground;
                return 1;
            }
            *p = pat->background;
            return !pat->transparent;
        case GFX3D_PATTERN_COLOR:
            *p = pat->pixels[r * w + c];
            return 1;
        default:
            *p = pat->foreground;
            return 1;
    }
}

/* The texel of an axis at distance i before it is held to 0 to its limit, and after. */
static int64_t
ref_placed(const gfx3d_step_t *s, int origin, int64_t i)
{
    const uint64_t acc = (uint64_t) s->phase + (uint64_t) i * s->step;

    /* a held axis's accumulator does not wrap, its phase and step signed */
    if (s->clamp)
        return (int64_t) origin + floor_div((int64_t) (int32_t) s->phase + i * (int64_t) (int32_t) s->step, s->denominator);
    return (int) (uint32_t) ((int64_t) origin + (acc & 0xffffffffu) / s->denominator);
}

static int
ref_held(const gfx3d_step_t *s, int64_t t)
{
    return !s->clamp ? (int) t : ((t < 0) ? 0 : ((t > s->limit) ? s->limit : (int) t));
}

static int
ref_texel(const gfx3d_step_t *s, int origin, int64_t i)
{
    return ref_held(s, ref_placed(s, origin, i));
}

static uint32_t ref_rgb10(uint32_t argb);

/* A gradient's colour at pixel i, j, as ARGB8888. */
static uint32_t
ref_gradient_argb(const gfx3d_blit_source_t *src, int64_t i, int64_t j)
{
    uint32_t argb = 0;

    for (int c = 0; c < 4; c++) {
        const int64_t v = floor_div(src->start[c] + (int64_t) src->slope_x[c] * i + (int64_t) src->slope_y[c] * j, 65536);

        argb |= (uint32_t) ((v < 0) ? 0 : ((v > 255) ? 255 : v)) << (8 * (3 - c));
    }
    return argb;
}

static uint32_t
ref_gradient(const gfx3d_blit_t *op, int64_t i, int64_t j)
{
    const uint32_t argb = ref_gradient_argb(&op->source, i, j);

    return ref_at_rgb10(op) ? ref_rgb10(argb) : gfx3d_pack_color(op->dst.format, argb);
}

/* The top 8 bits of each channel of a colour at 10 bits, as RGB888. */
static uint32_t
ref_top8(uint32_t w)
{
    return (((w >> 22) & 0xff) << 16) | (((w >> 12) & 0xff) << 8) | ((w >> 2) & 0xff);
}

static int
ref_key(const gfx3d_color_key_t *key, uint32_t v)
{
    if (key->mode == GFX3D_KEY_EQUAL)
        return (v & key->mask) == (key->key & key->mask);
    if (key->mode == GFX3D_KEY_NOT_EQUAL)
        return (v & key->mask) != (key->key & key->mask);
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

/* A format's channels A R G B as stored, from fields: 0 bits for alpha it lacks; 0 when not an RGB format. */
static int
ref_layout(gfx3d_format_t format, unsigned int shift[4], unsigned int bits[4])
{
    for (int f = 0; f < FIELDS; f++) {
        const unsigned int skip = 4 - fields[f].channels;

        if ((fields[f].format != format) || (fields[f].channels < 3))
            continue;
        shift[0] = bits[0] = 0;
        for (unsigned int c = 0; c < fields[f].channels; c++) {
            shift[skip + c] = fields[f].shift[c];
            bits[skip + c]  = fields[f].bits[c];
        }
        return 1;
    }
    return 0;
}

/* A channel of bits to 8, its bits over and over from the top down. */
static uint32_t
ref_widen(uint32_t v, unsigned int bits)
{
    uint32_t out = 0;

    for (int at = 8 - (int) bits; at > -(int) bits; at -= (int) bits)
        out |= (at >= 0) ? (v << at) : (v >> -at);
    return out & 0xff;
}

/* A pixel of a format as ARGB8888, its red, green and blue widened with zero low bits under zero. */
static uint32_t
ref_unpack_as(gfx3d_format_t format, uint32_t raw, const uint32_t *palette, int zero)
{
    unsigned int shift[4];
    unsigned int bits[4];
    uint32_t     argb = 0;

    if (format == GFX3D_FMT_CI8)
        return palette ? palette[raw & 0xff] : (0xff000000 | ((raw & 0xff) * 0x010101));
    if (format == GFX3D_FMT_Y8)
        return 0xff000000 | ((raw & 0xff) * 0x010101);
    if (format == GFX3D_FMT_Y16)
        return 0xff000000 | (((raw >> 8) & 0xff) * 0x010101);
    if (!ref_layout(format, shift, bits))
        return 0;
    for (int c = 0; c < 4; c++) {
        const uint32_t v = (raw >> shift[c]) & ((1u << bits[c]) - 1);

        argb |= (!bits[c] ? 0xff : ((zero && c) ? (v << (8 - bits[c])) : ref_widen(v, bits[c]))) << (24 - 8 * c);
    }
    return argb;
}

static uint32_t
ref_unpack(gfx3d_format_t format, uint32_t raw, const uint32_t *palette)
{
    return ref_unpack_as(format, raw, palette, 0);
}

/* An ARGB8888 colour at RGB10: red, green and blue in bits 29-20, 19-10 and 9-0, each with two zero bits below. */
static uint32_t
ref_rgb10(uint32_t argb)
{
    return (((argb >> 16) & 0xff) << 22) | (((argb >> 8) & 0xff) << 12) | ((argb & 0xff) << 2);
}

/* A pixel of a format at RGB10, its channels widened with zero low bits, a 10-bit format's as they are. */
static uint32_t
ref_wide(gfx3d_format_t format, uint32_t raw)
{
    uint32_t w = 0;

    if (format == GFX3D_FMT_ARGB2101010)
        return raw & 0x3fffffff;
    if (format == GFX3D_FMT_Y16) /* its top 10 bits on each channel */
        return ((raw & 0xffff) >> 6) * 0x100401u;
    if (format != GFX3D_FMT_XRGB8888_LOW2)
        return ref_rgb10(ref_unpack_as(format, raw, NULL, 1));
    for (int c = 0; c < 3; c++) /* red, green, blue */
        w |= ((((raw >> (16 - 8 * c)) & 0xff) << 2) | ((raw >> (28 - 2 * c)) & 3)) << (20 - 10 * c);
    return w;
}

/* Channel c (0 alpha, 1 red, 2 green, 3 blue) of 8 bits, top, at n bits at pixel (x, y): its top n bits, one more
   short of 2^n where the dither's pattern for the fraction below says. */
static uint32_t
ref_dither(const gfx3d_dither_t *dither, int c, uint32_t top, unsigned int n, int x, int y)
{
    uint32_t v = top >> (8 - n);

    if (dither && (n < 8)) {
        const uint32_t f = (n >= 5) ? ((top << (n - 5)) & 7) : ((top >> (5 - n)) & 7);

        if ((v < ((1u << n) - 1)) && ((dither->pattern[c][f][y & 15] >> (x & 15)) & 1))
            v++;
    }
    return v;
}

/* A result at RGB10 stored at pixel (x, y) in the format: each channel's top 8 bits, the top n the format holds of
   them, one more short of 2^n where the dither's pattern for the fraction below says, alpha 0. */
static uint32_t
ref_narrow(const gfx3d_blit_t *op, uint32_t w, int x, int y)
{
    unsigned int shift[4];
    unsigned int bits[4];
    uint32_t     raw = 0;

    if (op->dst.format == GFX3D_FMT_ARGB2101010)
        return w & 0x3fffffff;
    if (op->dst.format == GFX3D_FMT_XRGB8888_LOW2) {
        for (int c = 0; c < 3; c++)
            raw |= (((w >> (22 - 10 * c)) & 0xff) << (16 - 8 * c)) | (((w >> (20 - 10 * c)) & 3) << (28 - 2 * c));
        return raw;
    }
    if (!ref_layout(op->dst.format, shift, bits))
        return gfx3d_pack_color(op->dst.format, ((w >> 6) & 0xff0000) | ((w >> 4) & 0xff00) | ((w >> 2) & 0xff));
    for (int c = 1; c < 4; c++)
        raw |= ref_dither(op->dither, c, (w >> (2 + 10 * (3 - c))) & 0xff, bits[c], x, y) << shift[c];
    return raw;
}

/* ARGB8888 to an RGB format, each channel's top bits; 0 for another format. */
static uint32_t
ref_pack(gfx3d_format_t format, uint32_t argb)
{
    unsigned int shift[4];
    unsigned int bits[4];
    uint32_t     raw = 0;

    if (format == GFX3D_FMT_Y8) /* its luma, as gfx3d_pack_color weighs it */
        return ((((argb >> 16) & 0xff) * 77) + (((argb >> 8) & 0xff) * 151) + ((argb & 0xff) * 28)) >> 8;
    if (!ref_layout(format, shift, bits))
        return 0;
    for (int c = 0; c < 4; c++)
        if (bits[c])
            raw |= (((argb >> (24 - 8 * c)) & 0xff) >> (8 - bits[c])) << shift[c];
    return raw;
}

static int64_t
ref_clamp255(int64_t v)
{
    return (v < 0) ? 0 : ((v > 255) ? 255 : v);
}

static int
ref_matrix_unset(const gfx3d_yuv_matrix_t *m)
{
    static const gfx3d_yuv_matrix_t zero;

    return !memcmp(m, &zero, sizeof(zero));
}

static uint32_t
ref_yuv(const gfx3d_yuv_matrix_t *m, uint32_t a, int64_t y, int64_t u, int64_t v)
{
    int64_t rgb[3];

    if (ref_matrix_unset(m)) { /* BT.601 */
        rgb[0] = floor_div(298 * (y - 16) + 409 * (v - 128) + 128, 256);
        rgb[1] = floor_div(298 * (y - 16) - 100 * (u - 128) - 208 * (v - 128) + 128, 256);
        rgb[2] = floor_div(298 * (y - 16) + 516 * (u - 128) + 128, 256);
    } else
        for (int c = 0; c < 3; c++)
            rgb[c] = floor_div(m->coef[c][0] * y + m->coef[c][1] * u + m->coef[c][2] * v + m->offset[c],
                               (int64_t) 1 << m->shift);
    return (a << 24) | ((uint32_t) ref_clamp255(rgb[0]) << 16) | ((uint32_t) ref_clamp255(rgb[1]) << 8)
        | (uint32_t) ref_clamp255(rgb[2]);
}

/* ARGB8888 through an RGB to YUV matrix to Y in red, U in green and V in blue, its alpha kept: all zero, BT.601 at Y
   16-235. */
static uint32_t
ref_rgb_yuv(const gfx3d_rgb_yuv_matrix_t *m, uint32_t argb)
{
    static const gfx3d_rgb_yuv_matrix_t zero;
    const int64_t                       r = (argb >> 16) & 0xff;
    const int64_t                       g = (argb >> 8) & 0xff;
    const int64_t                       b = argb & 0xff;
    int64_t                             yuv[3];

    if (!memcmp(m, &zero, sizeof(zero))) { /* BT.601 */
        yuv[0] = ref_clamp255(floor_div(66 * r + 129 * g + 25 * b + 128, 256) + 16);
        yuv[1] = ref_clamp255(floor_div(-38 * r - 74 * g + 112 * b + 128, 256) + 128);
        yuv[2] = ref_clamp255(floor_div(112 * r - 94 * g - 18 * b + 128, 256) + 128);
    } else
        for (int c = 0; c < 3; c++)
            yuv[c] = ref_clamp255(floor_div(m->coef[c][0] * r + m->coef[c][1] * g + m->coef[c][2] * b
                                                + (c ? (m->coef[c][3] * yuv[0]) : 0) + m->offset[c],
                                            (int64_t) 1 << m->shift));
    return (argb & 0xff000000) | ((uint32_t) yuv[0] << 16) | ((uint32_t) yuv[1] << 8) | (uint32_t) yuv[2];
}

/* Whether pixel x is the second of its pair. */
static int
ref_odd(int64_t x)
{
    return (int) (x - 2 * floor_div(x, 2));
}

/* A 4:2:2 destination's pixel x of a colour of Y, U and V: its Y and its U (first of the pair) or V, YUYV's Y in its
   low byte, UYVY's in its high. */
static uint32_t
ref_pair_pixel(gfx3d_format_t format, uint32_t yuv, int64_t x)
{
    const uint32_t y = (yuv >> 16) & 0xff;
    const uint32_t c = ref_odd(x) ? (yuv & 0xff) : ((yuv >> 8) & 0xff);

    return (format == GFX3D_FMT_YUYV) ? (y | (c << 8)) : (c | (y << 8));
}

/* And such a pixel as Y, U and V, the chroma it lacks 128, alpha FFh. */
static uint32_t
ref_pair_color(gfx3d_format_t format, uint32_t d, int64_t x)
{
    const uint32_t y = (format == GFX3D_FMT_YUYV) ? (d & 0xff) : ((d >> 8) & 0xff);
    const uint32_t c = (format == GFX3D_FMT_YUYV) ? ((d >> 8) & 0xff) : (d & 0xff);

    return 0xff000000 | (y << 16) | (ref_odd(x) ? ((128u << 8) | c) : ((c << 8) | 128));
}

/* Texel (u, v) of the source as its conversion takes it. */
static uint32_t
ref_value(const gfx3d_blit_t *op, int u, int v, const gfx3d_memory_t *m, const gfx3d_memory_t *view)
{
    const gfx3d_blit_source_t *src = &op->source;
    const gfx3d_surface_t     *sf  = &src->surface;
    const uint32_t             raw = ref_read(1, m, view, sf, u, v);
    int                        even;
    uint32_t                   b[4];
    uint32_t                   lo;
    uint32_t                   hi;
    int                        yuyv;

    /* under YUV_FILTERED signed U and V, which a flip of the top bit takes about 128 */
    const uint32_t             flip = ((src->convert == GFX3D_CONVERT_YUV_FILTERED) && src->signed_chroma) ? 0x80 : 0;

    if (src->convert == GFX3D_CONVERT_BYTES)
        return raw;
    switch (sf->format) {
        case GFX3D_FMT_YUYV: /* Y0 U Y1 V */
        case GFX3D_FMT_UYVY: /* U Y0 V Y1 */
            even = (int) floor_div(u, 2) * 2;
            lo   = ref_load(1, m, view, sf->wrap, ref_address(&sf->buffer, even, v, 2), 2);
            hi   = ref_load(1, m, view, sf->wrap, ref_address(&sf->buffer, even + 1, v, 2), 2);
            b[0] = lo & 0xff;
            b[1] = lo >> 8;
            b[2] = hi & 0xff;
            b[3] = hi >> 8;
            yuyv = sf->format == GFX3D_FMT_YUYV;
            return ref_yuv(&src->yuv, 0xff, b[(yuyv ? 0 : 1) + 2 * (u - even)], b[yuyv ? 1 : 0] ^ flip, b[yuyv ? 3 : 2] ^ flip);
        case GFX3D_FMT_AYUV8888: /* into 4:2:2 under YUV_FILTERED, its bytes as Y, U and V */
            return ref_passes(op) ? raw
                                  : ref_yuv(&src->yuv, raw >> 24, (raw >> 16) & 0xff, ((raw >> 8) & 0xff) ^ flip, (raw & 0xff) ^ flip);
        case GFX3D_FMT_YUV420: /* the chroma of the 2 x 2 texels about it */
            lo = ref_load(1, m, view, sf->wrap, ref_address(&src->chroma[0], (int) floor_div(u, 2), (int) floor_div(v, 2), 1), 1);
            hi = ref_load(1, m, view, sf->wrap, ref_address(&src->chroma[1], (int) floor_div(u, 2), (int) floor_div(v, 2), 1), 1);
            return ref_yuv(&src->yuv, 0xff, raw & 0xff, lo, hi);
        default:
            return ref_unpack_as(sf->format, raw, src->palette, ref_at_rgb10(op) || src->zero_extend);
    }
}

/* Each byte of a towards b's by the top n bits of w of 256, of 2^n, rounded down, or to the nearest with round. */
static uint32_t
ref_lerp_bits(uint32_t a, uint32_t b, uint32_t w, int round, unsigned int n)
{
    const uint32_t wn  = w >> (8 - n);
    uint32_t       out = 0;

    for (int c = 0; c < 32; c += 8)
        out |= ((((a >> c) & 0xff) * ((1u << n) - wn) + ((b >> c) & 0xff) * wn + (round ? (1u << n) / 2 : 0)) >> n) << c;
    return out;
}

/* Four values weighed in one sum by the top n bits of wx and wy of 256 and rounded once, unsigned halves up or signed
   halves away from 0, as round_once says. */
static int64_t
ref_once(int64_t t00, int64_t t10, int64_t t01, int64_t t11, uint32_t wx, uint32_t wy, unsigned int n, int is_signed)
{
    const int64_t w    = (int64_t) 1 << n;
    const int64_t x    = wx >> (8 - n);
    const int64_t y    = wy >> (8 - n);
    const int64_t sum  = t00 * (w - x) * (w - y) + t10 * x * (w - y) + t01 * (w - x) * y + t11 * x * y;
    const int64_t half = w * w / 2;

    if (is_signed && (sum < 0))
        return -((-sum + half) / (w * w));
    return (sum + half) / (w * w);
}

/* A linear filter's texels, t00 the nearest, t10 the next column's and t01 the next row's, weighed by wx and wy as
   the source says: along x then y, or rows first, by the weights' top weight_bits bits (0: 8), or with round_once in
   one sum. */
static uint32_t
ref_filter(const gfx3d_blit_source_t *src, uint32_t t00, uint32_t t10, uint32_t t01, uint32_t t11, uint32_t wx, uint32_t wy)
{
    const unsigned int n = (src->weight_bits && (src->weight_bits < 8)) ? src->weight_bits : 8;

    if (src->round && src->round_once) {
        uint32_t out = 0;

        for (int c = 0; c < 32; c += 8)
            out |= (uint32_t) ref_once((t00 >> c) & 0xff, (t10 >> c) & 0xff, (t01 >> c) & 0xff, (t11 >> c) & 0xff, wx, wy, n, 0)
                << c;
        return out;
    }
    if (src->rows_first)
        return ref_lerp_bits(ref_lerp_bits(t00, t01, wy, src->round, n), ref_lerp_bits(t10, t11, wy, src->round, n), wx,
                             src->round, n);
    return ref_lerp_bits(ref_lerp_bits(t00, t10, wx, src->round, n), ref_lerp_bits(t01, t11, wx, src->round, n), wy, src->round,
                         n);
}

/* The next texel's weight of 256 at distance i, and the next texel after t. */
static uint32_t
ref_weight(const gfx3d_step_t *s, int64_t i)
{
    const int64_t  held = (int64_t) (int32_t) s->phase + i * (int64_t) (int32_t) s->step;
    const uint64_t acc  = s->clamp ? (uint64_t) (held - floor_div(held, s->denominator) * s->denominator)
                                   : (((uint64_t) s->phase + (uint64_t) i * s->step) & 0xffffffffu);

    return (uint32_t) ((acc % s->denominator) * 256 / s->denominator);
}

static int64_t
ref_next(const gfx3d_step_t *s, int64_t t)
{
    return (t < s->limit) ? (t + 1) : t;
}

/* x * f / 255 to the nearest, a half down. */
static int64_t
ref_scale(int64_t x, int64_t f)
{
    return -floor_div(-(2 * x * f - 255), 510);
}

/* An operand of a blend's combine on channel at shift (24 the alpha) of a texel of alpha ta and of color0, the
   iterated alpha ai on every channel. */
static int64_t
ref_operand(const gfx3d_operand_t *o, uint32_t texel, int64_t ta, int64_t ai, uint32_t color0, int shift)
{
    const int at = o->alpha || (shift == 24);
    int64_t   x  = 0;

    if (o->source == GFX3D_SOURCE_TEXEL)
        x = at ? ta : ((texel >> shift) & 0xff);
    else if (o->source == GFX3D_SOURCE_ITERATED)
        x = ai;
    else if (o->source == GFX3D_SOURCE_COLOR0)
        x = (color0 >> (at ? 24 : shift)) & 0xff;
    return o->complement ? (255 - x) : x;
}

static uint32_t
ref_combine(const gfx3d_combine_t *c, uint32_t texel, int64_t ta, int64_t ai, uint32_t color0, int shift)
{
    int64_t x;

    x = ref_scale(ref_operand(&c->a, texel, ta, ai, color0, shift) - ref_operand(&c->b, texel, ta, ai, color0, shift),
                  ref_operand(&c->c, texel, ta, ai, color0, shift))
        + ref_operand(&c->d, texel, ta, ai, color0, shift) - (c->signed_add ? 128 : 0);
    x = ref_clamp255(x * ((int64_t) 1 << c->scale));
    return (uint32_t) (c->invert ? (255 - x) : x);
}

/* The blend's source colour and alpha at pixel i, j of a sample of colour argb. */
/* A fixed-point sum read by a rule: its bits from shift, as many as bits, 0 with bit zero_bit of them set. */
static int64_t
ref_ruled(const gfx3d_fixed_rule_t *rule, int64_t sum)
{
    const uint64_t v = ((uint64_t) sum >> rule->shift) % (UINT64_C(1) << rule->bits);

    return ((rule->zero_bit < rule->bits) && (v & (UINT64_C(1) << rule->zero_bit))) ? 0 : (int64_t) v;
}

static uint32_t
ref_source_color(const gfx3d_blit_t *op, uint32_t argb, int64_t i, int64_t j)
{
    const gfx3d_blit_blend_t *bl = &op->blend;
    const int64_t             sum = (int64_t) ((uint64_t) bl->alpha_start + (uint64_t) ((int64_t) bl->alpha_slope_x * i) + (uint64_t) ((int64_t) bl->alpha_slope_y * j));
    const int64_t             ai  = bl->alpha_rule.bits ? ref_clamp255(ref_ruled(&bl->alpha_rule, sum)) : ref_clamp255(floor_div(sum, 65536));
    const int64_t             ta = bl->texel_alpha ? (argb >> 24) : 255;
    uint32_t                  out;

    out = ref_combine(&bl->alpha, argb, ta, ai, bl->color0, 24) << 24;
    for (int shift = 0; shift < 24; shift += 8)
        out |= ref_combine(&bl->rgb, argb, ta, ai, bl->color0, shift) << shift;
    return out;
}

static int64_t
ref_factor(gfx3d_blend_t f, uint32_t src, uint32_t dst, int c)
{
    const int64_t s  = (src >> c) & 0xff;
    const int64_t d  = (dst >> c) & 0xff;
    const int64_t sa = src >> 24;
    const int64_t da = dst >> 24;

    switch (f) {
        case GFX3D_BLEND_ZERO:
            return 0;
        case GFX3D_BLEND_ONE:
            return 255;
        case GFX3D_BLEND_SRC_COLOR:
            return s;
        case GFX3D_BLEND_INV_SRC_COLOR:
            return 255 - s;
        case GFX3D_BLEND_SRC_ALPHA:
            return sa;
        case GFX3D_BLEND_INV_SRC_ALPHA:
            return 255 - sa;
        case GFX3D_BLEND_DST_ALPHA:
            return da;
        case GFX3D_BLEND_INV_DST_ALPHA:
            return 255 - da;
        case GFX3D_BLEND_DST_COLOR:
            return d;
        case GFX3D_BLEND_INV_DST_COLOR:
            return 255 - d;
        default: /* SRC_ALPHA_SATURATE */
            return (c == 24) ? 255 : ((sa < 255 - da) ? sa : (255 - da));
    }
}

static uint32_t
ref_blend(const gfx3d_blit_blend_t *bl, uint32_t src, uint32_t dst)
{
    uint32_t out = 0;

    for (int c = 0; c < 32; c += 8) {
        const int64_t s  = (src >> c) & 0xff;
        const int64_t d  = (dst >> c) & 0xff;
        const int64_t sf = ref_scale(s, ref_factor(bl->src, src, dst, c));
        const int64_t df = ref_scale(d, ref_factor(bl->dst, src, dst, c));
        int64_t       v;

        if ((bl->arithmetic == GFX3D_BLEND_SUM_ONCE) && (bl->op == GFX3D_BLEND_OP_ADD)) { /* the sum rounded once */
            v = (s * ref_factor(bl->src, src, dst, c) + d * ref_factor(bl->dst, src, dst, c) + 127) / 255;
            out |= (uint32_t) (bl->wrap ? (v & 0xff) : ref_clamp255(v)) << c;
            continue;
        }
        switch (bl->op) {
            case GFX3D_BLEND_OP_SUBTRACT:
                v = sf - df;
                break;
            case GFX3D_BLEND_OP_REVERSE_SUBTRACT:
                v = df - sf;
                break;
            case GFX3D_BLEND_OP_MIN:
                v = (s < d) ? s : d;
                break;
            case GFX3D_BLEND_OP_MAX:
                v = (s > d) ? s : d;
                break;
            default:
                v = sf + df;
                break;
        }
        out |= (uint32_t) (bl->wrap ? (v & 0xff) : ref_clamp255(v)) << c;
    }
    return out;
}

/* A factor of n bits, 2^n for one, on channel c (24 the alpha) of the source s and destination d as ARGB8888: its
   top n bits, all ones counting one, an inverse one less them. */
static int64_t
ref_factor_bits(gfx3d_blend_t f, uint32_t s, uint32_t d, int c, unsigned int n)
{
    static const gfx3d_blend_t plain[] = {
        [GFX3D_BLEND_INV_SRC_COLOR] = GFX3D_BLEND_SRC_COLOR, [GFX3D_BLEND_INV_SRC_ALPHA] = GFX3D_BLEND_SRC_ALPHA,
        [GFX3D_BLEND_INV_DST_ALPHA] = GFX3D_BLEND_DST_ALPHA, [GFX3D_BLEND_INV_DST_COLOR] = GFX3D_BLEND_DST_COLOR
    };
    const int64_t one     = (int64_t) 1 << n;
    const int     inverse = (f < (int) (sizeof(plain) / sizeof(plain[0]))) && plain[f];
    int64_t       x;

    if ((f == GFX3D_BLEND_ZERO) || (f == GFX3D_BLEND_ONE))
        return (f == GFX3D_BLEND_ONE) ? one : 0;
    x = ref_factor(inverse ? plain[f] : f, s, d, c) >> (8 - n);
    x = (x == (one - 1)) ? one : x;
    return inverse ? (one - x) : x;
}

/* S at 10 bits a channel blended with D at 10 bits, weighed at the blend's factor bits by the factors of the source
   sample s and D's ARGB8888 d. */
static uint32_t
ref_blend_bits(const gfx3d_blit_blend_t *bl, uint32_t s, uint32_t s10, uint32_t d, uint32_t d10)
{
    const unsigned int n   = bl->factor_bits;
    const int64_t      one = (int64_t) 1 << n;
    uint32_t           out = 0;

    for (int k = 0; k < 3; k++) { /* red, green, blue */
        const int     c  = 16 - 8 * k;  /* the channel in ARGB8888 */
        const int     at = 20 - 10 * k; /* and at 10 bits */
        const int64_t s8 = (s10 >> (at + 2)) & 0xff;
        const int64_t d8 = (d10 >> (at + 2)) & 0xff;
        const int64_t fs = ref_factor_bits(bl->src, s, d, c, n);
        const int64_t fd = ref_factor_bits(bl->dst, s, d, c, n);
        int64_t       v;

        if ((fs == one) && !fd)
            v = (s8 << 2) | (s8 >> 6);
        else if (!fs && (fd == one))
            v = (d10 >> at) & 0x3ff;
        else
            switch (bl->op) {
                case GFX3D_BLEND_OP_SUBTRACT:
                    v = floor_div((s8 * fs - d8 * fd) * 4, one);
                    break;
                case GFX3D_BLEND_OP_REVERSE_SUBTRACT:
                    v = floor_div((d8 * fd - s8 * fs) * 4, one);
                    break;
                case GFX3D_BLEND_OP_MIN:
                    v = ((s8 < d8) ? s8 : d8) * 4;
                    break;
                case GFX3D_BLEND_OP_MAX:
                    v = ((s8 > d8) ? s8 : d8) * 4;
                    break;
                default:
                    v = floor_div((s8 * fs + d8 * fd) * 4, one);
                    break;
            }
        out |= (uint32_t) ((v < 0) ? 0 : ((v > 0x3ff) ? 0x3ff : v)) << at;
    }
    return out;
}

/* The bits the destination format stores red, green and blue in, [1] to [3], 8 for 8 or more. */
static void
ref_channel_bits(gfx3d_format_t format, unsigned int bits[4])
{
    unsigned int shift[4];

    if (!ref_layout(format, shift, bits))
        bits[1] = bits[2] = bits[3] = 8;
    for (int c = 1; c < 4; c++)
        bits[c] = (bits[c] > 8) ? 8 : bits[c];
}

/* The source alpha a, as a blend at factor bits weighs by it at pixel (x, y): where it weighs at the destination's
   bits narrowed into red's through the alpha dither, which *top keeps as the top bits of 8, then its top factor bits;
   a blend without them weighs by a as it is. */
static uint32_t
ref_weighed_alpha(const gfx3d_blit_t *op, uint32_t a, int x, int y, uint32_t *top)
{
    const gfx3d_blit_blend_t *bl   = &op->blend;
    const int                 bits = ref_at_rgb10(op) && bl->factor_bits;
    unsigned int              channel[4];

    ref_channel_bits(op->dst.format, channel);
    if (bits && bl->at_destination && (channel[1] < 8))
        a = ref_dither(bl->alpha_dither, 0, a, channel[1], x, y) << (8 - channel[1]);
    if (top)
        *top = a;
    return bits ? (a >> (8 - bl->factor_bits)) : a;
}

/* S at 10 bits a channel narrowed into the destination format at pixel (x, y) and blended with D as stored, d, at
   the blend's factor bits, the source alpha a: what the destination format stores. */
static uint32_t
ref_blend_destination(const gfx3d_blit_t *op, uint32_t a, uint32_t s10, uint32_t d, int x, int y)
{
    const gfx3d_blit_blend_t *bl  = &op->blend;
    const unsigned int        n   = bl->factor_bits;
    const int64_t             one = (int64_t) 1 << n;
    const uint32_t            du  = ref_unpack(op->dst.format, d, NULL);
    unsigned int              bits[4];
    uint32_t                  src;
    uint32_t                  dst = du & 0xff000000;
    uint32_t                  out = 0;

    ref_channel_bits(op->dst.format, bits);
    ref_weighed_alpha(op, a, x, y, &src);
    src <<= 24;
    for (int k = 1; k < 4; k++) { /* each channel at its bits, as the top bits of 8 */
        const int c = 24 - 8 * k;

        src |= (ref_dither(op->dither, k, (ref_top8(s10) >> c) & 0xff, bits[k], x, y) << (8 - bits[k])) << c;
        dst |= ((((du >> c) & 0xff) >> (8 - bits[k])) << (8 - bits[k])) << c;
    }
    for (int k = 1; k < 4; k++) {
        const int     c  = 24 - 8 * k;
        const int64_t sv = ((src >> c) & 0xff) >> (8 - bits[k]);
        const int64_t dv = ((dst >> c) & 0xff) >> (8 - bits[k]);
        const int64_t fs = ref_factor_bits(bl->src, src, dst, c, n);
        const int64_t fd = ref_factor_bits(bl->dst, src, dst, c, n);
        int64_t       v;

        if ((fs == one) && !fd)
            v = sv;
        else if (!fs && (fd == one))
            v = dv;
        else {
            switch (bl->op) {
                case GFX3D_BLEND_OP_SUBTRACT:
                    v = floor_div(sv * fs - dv * fd, one);
                    break;
                case GFX3D_BLEND_OP_REVERSE_SUBTRACT:
                    v = floor_div(dv * fd - sv * fs, one);
                    break;
                case GFX3D_BLEND_OP_MIN:
                    v = (sv < dv) ? sv : dv;
                    break;
                case GFX3D_BLEND_OP_MAX:
                    v = (sv > dv) ? sv : dv;
                    break;
                default:
                    v = floor_div(sv * fs + dv * fd, one);
                    break;
            }
            v = (v < 0) ? 0 : ((v > ((1 << bits[k]) - 1)) ? ((1 << bits[k]) - 1) : v);
        }
        out |= (uint32_t) (v << (8 - bits[k])) << c;
    }
    return ref_pack(op->dst.format, out);
}

static int
ref_compare(gfx3d_compare_t f, uint32_t a, uint32_t b)
{
    switch (f) {
        case GFX3D_CMP_NEVER:
            return 0;
        case GFX3D_CMP_LESS:
            return a < b;
        case GFX3D_CMP_EQUAL:
            return a == b;
        case GFX3D_CMP_LESS_EQUAL:
            return a <= b;
        case GFX3D_CMP_GREATER:
            return a > b;
        case GFX3D_CMP_NOT_EQUAL:
            return a != b;
        case GFX3D_CMP_GREATER_EQUAL:
            return a >= b;
        default:
            return 1;
    }
}

/* A pixel's S, K and, for a blend, S as ARGB8888 with the source alpha. */
typedef struct ref_sample_t {
    uint32_t s;
    uint32_t k;
    uint32_t argb;
    int      yuv;    /* into 4:2:2, S is Y, U and V, which the pixel's place packs */
    int      luma;   /* into Y8 under to_yuv, S is a colour, which the pixel packs as its Y */
    int      k_is_s; /* and K is that pixel */
} ref_sample_t;

/* a towards b by the top n bits of w of 256, unsigned or signed: (a (2^n - w) + b w) / 2^n, under round to the
   nearest, halves up, or signed halves away from 0, else down, or signed toward 0. */
static int64_t
ref_weigh(int64_t a, int64_t b, uint32_t w, int round, unsigned int n, int is_signed)
{
    const int64_t wn   = w >> (8 - n);
    const int64_t sum  = a * ((1 << n) - wn) + b * wn;
    const int64_t half = round ? (1 << (n - 1)) : 0;

    if (is_signed && (sum < 0))
        return -((-sum + half) / (1 << n));
    return (sum + half) / (1 << n);
}

/* Four values filtered as the source says, along x then y, or rows first. */
static int64_t
ref_filter_value(const gfx3d_blit_source_t *src, int64_t t00, int64_t t10, int64_t t01, int64_t t11, uint32_t wx, uint32_t wy,
                 int is_signed)
{
    const unsigned int n = (src->weight_bits && (src->weight_bits < 8)) ? src->weight_bits : 8;

    if (src->round && src->round_once)
        return ref_once(t00, t10, t01, t11, wx, wy, n, is_signed);
    if (src->rows_first)
        return ref_weigh(ref_weigh(t00, t01, wy, src->round, n, is_signed), ref_weigh(t10, t11, wy, src->round, n, is_signed), wx,
                         src->round, n, is_signed);
    return ref_weigh(ref_weigh(t00, t10, wx, src->round, n, is_signed), ref_weigh(t01, t11, wx, src->round, n, is_signed), wy,
                     src->round, n, is_signed);
}

/* A 4:2:2 source's Y of pixel (x, y), and the U (index 0) or V of pair p of row y about 0, read from view. */
static int64_t
ref_luma(const gfx3d_blit_source_t *src, int x, int y, const gfx3d_memory_t *m, const gfx3d_memory_t *view)
{
    const uint32_t raw = ref_load(1, m, view, src->surface.wrap, ref_address(&src->surface.buffer, x, y, 2), 2);

    return (src->surface.format == GFX3D_FMT_YUYV) ? (raw & 0xff) : (raw >> 8); /* Y0 U Y1 V, or U Y0 V Y1 */
}

static int64_t
ref_chroma(const gfx3d_blit_source_t *src, int p, int y, unsigned int index, int raw_bytes, const gfx3d_memory_t *m,
           const gfx3d_memory_t *view)
{
    const uint32_t pair = ref_load(1, m, view, src->surface.wrap, ref_address(&src->surface.buffer, p, y, 4), 4);
    const uint32_t raw  = (pair >> (((src->surface.format == GFX3D_FMT_YUYV) ? 8 : 0) + 16 * index)) & 0xff;

    if (raw_bytes)
        return raw;
    return src->signed_chroma ? (int64_t) (int8_t) raw : ((int64_t) raw - 128);
}

/* GFX3D_CONVERT_YUV_FILTERED of a 4:2:2 source at pixel i, j of rectangle r, its nearest texel (u, v): Y, U and V
   filtered apart, the chroma at its own steps from pair floor(src_x / 2), then converted; into 4:2:2 the chroma as
   stored, at the steps of the pixel's pair's first, and Y, U and V as they come. */
static uint32_t
ref_yuv_filtered(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int64_t i, int64_t j, int u, int v, const gfx3d_memory_t *m,
                 const gfx3d_memory_t *view)
{
    const gfx3d_blit_source_t *src    = &op->source;
    const int                  origin = (int) floor_div(r->src_x, 2);
    const int                  passes = ref_passes(op);
    const int64_t              ci     = passes ? (i - ref_odd((int64_t) r->left + i)) : i;
    const int                  p      = ref_texel(&src->chroma_x, origin, ci);
    int64_t                    y;
    int64_t                    c[2];

    if (src->filter == GFX3D_FILTER_LINEAR) {
        const int      u1 = ref_held(&src->x, ref_next(&src->x, ref_placed(&src->x, r->src_x, i)));
        const int      v1 = ref_held(&src->y, ref_next(&src->y, ref_placed(&src->y, r->src_y, j)));
        const int      p1 = ref_held(&src->chroma_x, ref_next(&src->chroma_x, ref_placed(&src->chroma_x, origin, ci)));
        const uint32_t wx = ref_weight(&src->x, i);
        const uint32_t wy = ref_weight(&src->y, j);
        const uint32_t wc = ref_weight(&src->chroma_x, ci);

        y = ref_filter_value(src, ref_luma(src, u, v, m, view), ref_luma(src, u1, v, m, view), ref_luma(src, u, v1, m, view),
                             ref_luma(src, u1, v1, m, view), wx, wy, 0);
        for (unsigned int k = 0; k < 2; k++)
            c[k] = ref_filter_value(src, ref_chroma(src, p, v, k, passes, m, view), ref_chroma(src, p1, v, k, passes, m, view),
                                    ref_chroma(src, p, v1, k, passes, m, view), ref_chroma(src, p1, v1, k, passes, m, view), wc, wy,
                                    !passes);
    } else {
        y = ref_luma(src, u, v, m, view);
        for (unsigned int k = 0; k < 2; k++)
            c[k] = ref_chroma(src, p, v, k, passes, m, view);
    }
    if (passes)
        return 0xff000000 | ((uint32_t) y << 16) | ((uint32_t) c[0] << 8) | (uint32_t) c[1];
    return ref_yuv(&src->yuv, 0xff, y, c[0] + 128, c[1] + 128);
}

/* Texel (u, v), of raw bits raw, as ARGB8888: converted, or unpacked; and as a tap of the source key: a CI8 one's
   index, else that colour. */
static uint32_t
ref_texel_color(const gfx3d_blit_t *op, int u, int v, uint32_t raw, const gfx3d_memory_t *m, const gfx3d_memory_t *view)
{
    return (op->source.convert != GFX3D_CONVERT_BYTES) ? ref_value(op, u, v, m, view) : ref_unpack(op->source.surface.format, raw, NULL);
}

static uint32_t
ref_tap(const gfx3d_blit_t *op, int u, int v, const gfx3d_memory_t *m, const gfx3d_memory_t *view)
{
    const uint32_t raw = ref_read(1, m, view, &op->source.surface, u, v);

    return (op->source.surface.format == GFX3D_FMT_CI8) ? raw : ref_texel_color(op, u, v, raw, m, view);
}

/* K under key_taps at pixel i, j of rectangle r, its nearest texel (u, v): of the taps the filter reads, the first the
   key matches, else the nearest; or the one weighed most, the next texel on an axis from half its weight on. */
static uint32_t
ref_tapped_key(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int64_t i, int64_t j, int u, int v, const gfx3d_memory_t *m,
               const gfx3d_memory_t *view)
{
    const gfx3d_blit_source_t *src = &op->source;
    int                        tu[4];
    int                        tv[4];

    if (src->filter != GFX3D_FILTER_LINEAR)
        return ref_tap(op, u, v, m, view);
    tu[0] = tu[2] = u;
    tv[0] = tv[1] = v;
    tu[1] = tu[3] = ref_held(&src->x, ref_next(&src->x, ref_placed(&src->x, r->src_x, i)));
    tv[2] = tv[3] = ref_held(&src->y, ref_next(&src->y, ref_placed(&src->y, r->src_y, j)));
    if (src->key_taps == GFX3D_KEY_TAPS_HEAVIEST)
        return ref_tap(op, (ref_weight(&src->x, i) >= 128) ? tu[1] : u, (ref_weight(&src->y, j) >= 128) ? tv[2] : v, m, view);
    for (int k = 0; k < 4; k++)
        if (ref_key(&op->source_key, ref_tap(op, tu[k], tv[k], m, view)))
            return ref_tap(op, tu[k], tv[k], m, view);
    return ref_tap(op, u, v, m, view);
}

/* The residual's memory, and what it held before the rectangle under AS_COPIED, while ref_blit draws rectangles;
   NULL while lines and triangles draw, which read no residual. */
static const gfx3d_memory_t *ref_res_mem;
static const gfx3d_memory_t *ref_res_view;

/* A colour with the residual at pixel i, j added to its colour channels, each held to 0 to 255. */
static uint32_t
ref_residual(const gfx3d_blit_t *op, int64_t i, int64_t j, uint32_t c)
{
    const gfx3d_blit_residual_t *res = &op->source.residual;
    const int                    u   = ref_texel(&res->x, 0, i);
    const int                    v   = ref_texel(&res->y, 0, j);
    const int64_t                d   = (int16_t) ref_load(1, ref_res_mem, ref_res_view, res->surface.wrap,
                                                          ref_address(&res->surface.buffer, u, v, 2), 2);
    uint32_t                     out = c & 0xff000000;

    for (int sh = 0; sh < 24; sh += 8)
        out |= (uint32_t) ref_clamp255((int64_t) ((c >> sh) & 0xff) + d) << sh;
    return out;
}

/* A surface's sample at pixel i, j of rectangle r; 0 when it stores nothing. */
static int
ref_surface(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int64_t i, int64_t j, const gfx3d_memory_t *m,
            const gfx3d_memory_t *view, ref_sample_t *out)
{
    const gfx3d_blit_source_t *src = &op->source;
    const int                  u   = ref_texel(&src->x, r->src_x, i);
    const int                  v   = ref_texel(&src->y, r->src_y, j);
    const int                  filtered_yuv = (src->convert == GFX3D_CONVERT_YUV_FILTERED)
        && ((src->surface.format == GFX3D_FMT_YUYV) || (src->surface.format == GFX3D_FMT_UYVY));
    unsigned int               shift;
    const uint32_t             a = ref_place(&src->surface, u, v, &shift);
    uint32_t                   c;

    if (src->bounded && !ref_inside(view, src->surface.wrap, a, ref_bytes(src->surface.format)))
        return 0;
    out->k = ref_read(1, m, view, &src->surface, u, v);
    /* a clear lowest alpha bit of the nearest texel, or under DROP_ZERO an alpha of 0, stores nothing; a set lowest bit
       makes the source alpha FFh */
    if ((src->alpha_mask == GFX3D_ALPHA_MASK_DROP) && !((ref_texel_color(op, u, v, out->k, m, view) >> 24) & 1))
        return 0;
    if ((src->alpha_mask == GFX3D_ALPHA_MASK_DROP_ZERO) && !(ref_texel_color(op, u, v, out->k, m, view) >> 24))
        return 0;
    if (filtered_yuv)
        c = ref_yuv_filtered(op, r, i, j, u, v, m, view); /* which reads the pixel's Y alone, not its pair */
    else
        c = ref_value(op, u, v, m, view);
    if ((src->filter == GFX3D_FILTER_LINEAR) && !filtered_yuv) {
        const int      u1 = ref_held(&src->x, ref_next(&src->x, ref_placed(&src->x, r->src_x, i)));
        const int      v1 = ref_held(&src->y, ref_next(&src->y, ref_placed(&src->y, r->src_y, j)));
        const uint32_t wx = ref_weight(&src->x, i);

        c = ref_filter(src, c, ref_value(op, u1, v, m, view), ref_value(op, u, v1, m, view), ref_value(op, u1, v1, m, view), wx,
                       ref_weight(&src->y, j));
    }
    if (ref_pairs(op) && (src->convert != GFX3D_CONVERT_BYTES) && !ref_passes(op)) /* Y, U and V */
        c = ref_rgb_yuv(&op->to_yuv, c);
    if (src->residual.enable && (src->convert != GFX3D_CONVERT_BYTES) && ref_res_mem)
        c = ref_residual(op, i, j, c);
    if (ref_lumas(op) && (src->convert != GFX3D_CONVERT_BYTES)) { /* a colour, which the pixel packs as its Y */
        out->s      = c;
        out->luma   = 1;
        out->k_is_s = src->key_converted;
        out->argb   = ref_source_color(op, out->s, i, j);
    } else if (ref_pairs(op) && (src->convert != GFX3D_CONVERT_BYTES)) { /* Y, U and V, which the pixel's place packs */
        out->s      = c;
        out->yuv    = 1;
        out->k_is_s = src->key_converted;
        out->argb   = ref_source_color(op, out->s, i, j);
    } else {
        if (src->convert == GFX3D_CONVERT_BYTES)
            c &= ref_ones(op->dst.format);
        if (ref_at_rgb10(op) && (src->convert != GFX3D_CONVERT_BYTES)
            && ((src->surface.format == GFX3D_FMT_XRGB8888_LOW2) || (src->surface.format == GFX3D_FMT_ARGB2101010)
                || (src->surface.format == GFX3D_FMT_Y16))
            && (src->filter != GFX3D_FILTER_LINEAR))
            out->s = ref_wide(src->surface.format, out->k);
        else if (ref_at_rgb10(op))
            out->s = (src->convert != GFX3D_CONVERT_BYTES) ? ref_rgb10(c) : ref_wide(op->dst.format, c);
        else
            out->s = (src->convert != GFX3D_CONVERT_BYTES) ? ref_pack(op->dst.format, c) : c;
        if (src->key_converted)
            out->k = out->s;
        out->argb = (src->convert != GFX3D_CONVERT_BYTES) ? c : ref_unpack(op->dst.format, c, NULL);
        out->argb = ref_source_color(op, out->argb, i, j);
    }
    if (src->key_taps != GFX3D_KEY_TAPS_NONE) { /* K the tap the key compares */
        out->k      = ref_tapped_key(op, r, i, j, u, v, m, view);
        out->k_is_s = 0;
    }
    if ((src->alpha_mask == GFX3D_ALPHA_MASK_OPAQUE) && ((ref_texel_color(op, u, v, ref_read(1, m, view, &src->surface, u, v), m, view) >> 24) & 1))
        out->argb |= 0xff000000;
    return 1;
}

/* Bit (u, v) of a surface of mono bits, rows bit_pitch bits apart (0: its pitch's), read from view, which holds
   what m does or did. */
static int
ref_mono_bit(const gfx3d_surface_t *sf, uint32_t bit_pitch, int lsb_first, int u, int v, const gfx3d_memory_t *m,
             const gfx3d_memory_t *view)
{
    const gfx3d_buffer_t *buf = &sf->buffer;
    uint32_t              a;
    int64_t               k;
    int64_t               bit;

    if (buf->layout == GFX3D_LAYOUT_TILES) {
        a   = ref_address(buf, (int) floor_div(u, 8), v, 1);
        bit = u - floor_div(u, 8) * 8;
    } else {
        k   = (int64_t) v * (bit_pitch ? (int64_t) bit_pitch : (int64_t) buf->pitch * 8) + u;
        a   = buf->offset + (uint32_t) floor_div(k, 8);
        bit = k - floor_div(k, 8) * 8;
    }
    return (ref_load(1, m, view, sf->wrap, a, 1) >> (lsb_first ? bit : (7 - bit))) & 1;
}

/* The sample at pixel i, j of rectangle r, the source read from view, which holds what m does or did; 0 when the
   source stores nothing. K is S but for a surface. */
static int
ref_source(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int64_t i, int64_t j, const gfx3d_memory_t *m,
           const gfx3d_memory_t *view, ref_sample_t *out)
{
    const gfx3d_blit_source_t *src = &op->source;
    int                        set;

    out->argb   = 0;
    out->yuv    = 0;
    out->luma   = 0;
    out->k_is_s = 0;
    switch (src->kind) {
        case GFX3D_BLIT_SRC_SOLID:
            out->s = src->value;
            break;
        case GFX3D_BLIT_SRC_GRADIENT:
            if (ref_pairs(op)) { /* Y, U and V, K them as the pixel stores them */
                out->s      = ref_rgb_yuv(&op->to_yuv, ref_gradient_argb(src, i, j));
                out->yuv    = 1;
                out->k_is_s = 1;
            } else if (ref_lumas(op)) { /* the colour, K its Y as the pixel stores it */
                out->s      = ref_gradient_argb(src, i, j);
                out->luma   = 1;
                out->k_is_s = 1;
            } else
                out->s = ref_gradient(op, i, j);
            break;
        case GFX3D_BLIT_SRC_SURFACE:
            return ref_surface(op, r, i, j, m, view, out);
        case GFX3D_BLIT_SRC_MONO:
            set       = ref_mono_bit(&src->surface, src->bit_pitch, src->lsb_first, ref_texel(&src->x, r->src_x, i),
                                     ref_texel(&src->y, r->src_y, j), m, view);
            out->s    = set ? src->foreground : src->background;
            out->k    = out->s;
            out->argb = ref_source_color(op, 0xff000000 | ref_top8(out->s), i, j);
            return set || !src->transparent;
        default:
            out->s = 0;
            break;
    }
    out->k    = out->s;
    out->argb = ref_source_color(op, (src->kind == GFX3D_BLIT_SRC_GRADIENT) ? ref_gradient_argb(src, i, j) : (0xff000000 | ref_top8(out->s)), i, j);
    return 1;
}

/* (s + d) / 2, or (s + d + 1) / 2 with round, of a pixel of bits bits, each piece up to a set bit of breaks or the top
   bit summed alone. */
static uint32_t
ref_average(uint32_t s, uint32_t d, uint32_t breaks, int round, unsigned int bits)
{
    uint32_t     r  = 0;
    unsigned int lo = 0;

    for (unsigned int hi = 0; hi < bits; hi++)
        if (((breaks >> hi) & 1) || (hi == (bits - 1))) {
            const uint64_t piece = (UINT64_C(2) << (hi - lo)) - 1;

            r |= (uint32_t) (((((uint64_t) s >> lo) & piece) + (((uint64_t) d >> lo) & piece) + (uint64_t) round) / 2) << lo;
            lo = hi + 1;
        }
    return r;
}

/* The Y to_yuv makes of a colour, as a Y8 destination stores it. */
static uint32_t
ref_y_of(const gfx3d_blit_t *op, uint32_t argb)
{
    return (ref_rgb_yuv(&op->to_yuv, argb) >> 16) & 0xff;
}

/* Pixel (x, y) of the destination in dst, with its P and sample, from the keys on, through write_mask; chosen, when
   not NULL, the outcome of its selected branch, in place of a ROP's. A selected blit does not blend. */
static void
ref_pixel(const gfx3d_blit_t *op, const gfx3d_memory_t *dst, int x, int y, uint32_t p, const ref_sample_t *sample,
          const gfx3d_blit_outcome_t *chosen, uint32_t write_mask)
{
    const int            pairs  = ref_pairs(op);
    const int            wide   = ref_at_rgb10(op);
    const int            blend  = ref_blending(op);
    const int            bits   = wide && op->blend.factor_bits;
    const int            blends = blend && ((op->source.kind == GFX3D_BLIT_SRC_SURFACE) || bits);
    const uint32_t       alpha  = (bits && op->blend.alpha_table) ? op->blend.alpha_table[sample->argb >> 24] : (sample->argb >> 24);
    /* a colour into 4:2:2, or of a source keying after the blend, blended first with D as it is held, before the depth
       test and the keys, and packed, into 4:2:2 by the pixel's place; K that packed pixel after the blend, unless taps
       chose it, else a key-converted one S before the blend */
    const int            after  = op->source.key_after_blend && (op->source.kind == GFX3D_BLIT_SRC_SURFACE)
        && (op->source.convert != GFX3D_CONVERT_BYTES) && !wide;
    const int            first  = ((pairs && sample->yuv) || sample->luma || after) && blend && (op->source.kind == GFX3D_BLIT_SRC_SURFACE);
    const uint32_t       d0     = first ? ref_read(0, dst, dst, &op->dst, x, y) : 0;
    const uint32_t       color  = !first ? sample->s
                                         : ref_blend(&op->blend, sample->argb,
                                                     pairs ? ref_pair_color(op->dst.format, d0, x) : ref_unpack(op->dst.format, d0, NULL));
    const uint32_t       packed = (pairs && sample->yuv) ? ref_pair_pixel(op->dst.format, color, x)
                                 : (sample->luma ? ref_y_of(op, color) : (first ? ref_pack(op->dst.format, color) : sample->s));
    const uint32_t       k      = (after && (op->source.key_taps == GFX3D_KEY_TAPS_NONE))
             ? packed
             : ((pairs && sample->yuv && sample->k_is_s) ? ref_pair_pixel(op->dst.format, sample->s, x)
                                                         : ((sample->luma && sample->k_is_s) ? ref_y_of(op, sample->s) : sample->k));
    const int            match  = ((op->source.kind != GFX3D_BLIT_SRC_NONE) && ref_key(&op->source_key, k)) ? 2 : 0;
    gfx3d_blit_outcome_t outcome;
    uint32_t             d;
    uint32_t             dw;
    uint32_t             s = packed;
    uint32_t             result;

    if (op->depth.enable) {
        const uint32_t za = ref_address(&op->depth.buffer, x, y, 2);
        const int      k  = 2 * ref_compare(op->depth.func, op->depth.value, ref_load(0, dst, dst, op->dst.wrap, za, 2))
            + (!blends || ref_weighed_alpha(op, alpha, x, y, NULL));

        if (op->depth.writes[k])
            ref_store(dst, op->dst.wrap, za, 2, op->depth.value);
        if (!op->depth.stores[k])
            return;
    }
    d  = ref_read(0, dst, dst, &op->dst, x, y);
    dw = wide ? ref_wide(op->dst.format, d) : d;

    outcome = op->outcome[match + (ref_key(&op->dest_key, dw) ? 1 : 0)];
    if (chosen && (outcome.action == GFX3D_BLIT_STORE_ROP))
        outcome = *chosen;
    if (outcome.action == GFX3D_BLIT_STORE_NOTHING)
        return;
    if (blend && bits && op->blend.at_destination)
        s = ref_wide(op->dst.format, ref_blend_destination(op, alpha, sample->s, d, x, y));
    else if (blend && bits)
        s = ref_blend_bits(&op->blend, (alpha << 24) | ref_top8(sample->s), sample->s,
                           (ref_unpack(op->dst.format, d, NULL) & 0xff000000) | ref_top8(dw), dw);
    else if (blend && (op->source.kind == GFX3D_BLIT_SRC_SURFACE) && !pairs && !first) {
        s = ref_blend(&op->blend, sample->argb, ref_unpack(op->dst.format, d, NULL));
        s = wide ? ref_rgb10(s) : ref_pack(op->dst.format, s);
    }
    if (outcome.action == GFX3D_BLIT_STORE_KEY_XOR)
        result = k ^ op->xor_value;
    else if (outcome.action == GFX3D_BLIT_STORE_AVERAGE)
        result = ref_average(s, dw, op->average_breaks, op->average_round, ref_bits(op->dst.format));
    else
        result = ref_rop(outcome.rop, p, s, dw);
    if (ref_key(&op->result_key, result))
        return;
    if (wide)
        result = ref_narrow(op, result, x, y);
    result = (result & ~op->result_clear) | op->result_set;
    ref_write(dst, &op->dst, x, y, (result & write_mask) | (d & ~write_mask));
}

/* The selector's bit at pixel (x, y), i, j of rectangle r, its surface read from view, which holds what m does or
   did: the mono pattern's bit (1 of another pattern), or its own surface's. */
static int
ref_select_bit(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int x, int y, int64_t i, int64_t j,
               const gfx3d_memory_t *m, const gfx3d_memory_t *view)
{
    const gfx3d_blit_select_t *sel = &op->select;
    gfx3d_pattern_t            pat = op->pattern;
    uint32_t                   p;

    if (sel->kind == GFX3D_SELECT_MONO)
        return ref_mono_bit(&sel->surface, sel->bit_pitch, sel->lsb_first, ref_texel(&sel->x, r->sel_x, i),
                            ref_texel(&sel->y, r->sel_y, j), m, view);
    if (pat.kind != GFX3D_PATTERN_MONO)
        return 1;
    pat.foreground  = 1;
    pat.background  = 0;
    pat.transparent = 0;
    ref_pattern(&pat, ref_pattern_x(op, x), y, &p);
    return (int) p;
}

/* Pixel (x, y), i, j of rectangle r, its source and selector read from their views. */
static void
ref_rect_pixel(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, const gfx3d_memory_t *dst, int x, int y,
               const gfx3d_memory_t *src, const gfx3d_memory_t *view, const gfx3d_memory_t *sel, const gfx3d_memory_t *sel_view)
{
    const int64_t              i   = (int64_t) x - r->left;
    const int64_t              j   = (int64_t) y - r->top;
    const gfx3d_blit_branch_t *br  = NULL;
    gfx3d_pattern_t            pat = op->pattern;
    uint32_t                   p;
    ref_sample_t               s;

    if (!ref_draws(op) || !ref_covered(op, x, y))
        return;
    if (op->select.kind != GFX3D_SELECT_NONE) {
        br              = &op->select.branch[ref_select_bit(op, r, x, y, i, j, sel, sel_view)];
        pat.transparent = pat.transparent && (op->select.kind != GFX3D_SELECT_PATTERN);
    }
    if (!ref_pattern(&pat, ref_pattern_x(op, x), y, &p))
        return;
    if (br && (br->source != GFX3D_BRANCH_SOURCE)) {
        s.s      = (br->source == GFX3D_BRANCH_PATTERN) ? p : br->value;
        s.k      = s.s;
        s.argb   = 0;
        s.yuv    = 0;
        s.luma   = 0;
        s.k_is_s = 0;
        if (op->triples.enable && (br->source == GFX3D_BRANCH_VALUE))
            s.s = s.k = ref_triple(op, br->value, x);
    } else if (!ref_source(op, r, i, j, src, view, &s))
        return;
    else if (op->triples.enable && (op->source.kind == GFX3D_BLIT_SRC_SOLID))
        s.s = s.k = ref_triple(op, op->source.value, x);
    ref_pixel(op, dst, x, y, p, &s, br ? &br->outcome : NULL,
              op->triples.enable ? ref_triple(op, op->write_mask, x) : op->write_mask);
}

/* Whether pixel (x, y) of rectangle r draws by the boundary, its bits read from view, which holds what m does or did;
 *running the running bit before it, which it leaves after it. */
static int
ref_boundary_draws(const gfx3d_blit_t *op, const gfx3d_blit_rect_t *r, int x, int y, const gfx3d_memory_t *m,
                   const gfx3d_memory_t *view, int *running)
{
    const gfx3d_blit_boundary_t *bnd = &op->boundary;
    const int                    set = ref_mono_bit(&bnd->surface, bnd->bit_pitch, bnd->lsb_first,
                                                    ref_texel(&bnd->x, r->src_x, (int64_t) x - r->left),
                                                    ref_texel(&bnd->y, r->src_y, (int64_t) y - r->top), m, view);
    const int                    was = *running;

    *running = was != set;
    if (set && was && bnd->last_edge_off) /* the edge that clears it */
        return 0;
    return was || *running;
}

static void
ref_blit(const gfx3d_memory_t *mem, const gfx3d_blit_t *op)
{
    const gfx3d_memory_t *dst      = op->dst.buffer.memory ? op->dst.buffer.memory : mem;
    const gfx3d_memory_t *src      = op->source.surface.buffer.memory ? op->source.surface.buffer.memory : mem;
    const gfx3d_memory_t *sel      = op->select.surface.buffer.memory ? op->select.surface.buffer.memory : mem;
    const gfx3d_memory_t *bnd      = op->boundary.surface.buffer.memory ? op->boundary.surface.buffer.memory : mem;
    const gfx3d_memory_t *res      = op->source.residual.surface.buffer.memory ? op->source.residual.surface.buffer.memory : mem;
    uint8_t              *res_copy = (uint8_t *) malloc(res->size);
    const gfx3d_memory_t  res_held = { res_copy, res->size };
    uint8_t              *copy     = (uint8_t *) malloc(src->size);
    uint8_t              *sel_copy = (uint8_t *) malloc(sel->size);
    uint8_t              *bnd_copy = (uint8_t *) malloc(bnd->size);
    const gfx3d_memory_t  held     = { copy, src->size };
    const gfx3d_memory_t  sel_held = { sel_copy, sel->size };
    const gfx3d_memory_t  bnd_held = { bnd_copy, bnd->size };

    for (unsigned int n = 0; n < op->rect_count; n++) {
        const gfx3d_blit_rect_t *r        = &op->rects[n];
        const gfx3d_memory_t    *view     = src;
        const gfx3d_memory_t    *sel_view = sel;
        const gfx3d_memory_t    *bnd_view = bnd;

        ref_res_mem  = res;
        ref_res_view = res;
        /* as copied: the source, the selector, the boundary and the residual as memory held them before the
           rectangle */
        if (op->order == GFX3D_BLIT_AS_COPIED) {
            memcpy(res_copy, res->base, res->size);
            ref_res_view = &res_held;
            memcpy(copy, src->base, src->size);
            memcpy(sel_copy, sel->base, sel->size);
            memcpy(bnd_copy, bnd->base, bnd->size);
            view     = &held;
            sel_view = &sel_held;
            bnd_view = &bnd_held;
        }
        for (int64_t row = 0; row < ((int64_t) r->bottom - r->top); row++) {
            const int y       = (int) (op->y_reverse ? (r->bottom - 1 - row) : (r->top + row));
            int       running = 0;

            for (int64_t col = 0; col < ((int64_t) r->right - r->left); col++) {
                const int x = (int) (op->x_reverse ? (r->right - 1 - col) : (r->left + col));

                /* the boundary's bits of the rows of the rectangle's part inside the clip bounds, every pixel's */
                if (op->boundary.enable && ref_draws(op) && (y >= op->clip_top) && (y < op->clip_bottom)
                    && (r->left < op->clip_right) && (r->right > op->clip_left)
                    && !ref_boundary_draws(op, r, x, y, bnd, bnd_view, &running))
                    continue;
                ref_rect_pixel(op, r, dst, x, y, src, view, sel, sel_view);
            }
        }
    }
    ref_res_mem = ref_res_view = NULL;
    free(res_copy);
    free(copy);
    free(sel_copy);
    free(bnd_copy);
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

/* P, S and K at a line's pixel (x, y): P from its pattern, or the blit's at the pixel without one or with one that
   gives S and K; S and K from the blit's solid source with the pattern's value for its value where the pattern gives
   them, else from the source as the top left pixel of a rectangle at texel (0, 0). 0 where nothing is stored. */
static int
ref_line_operands(const gfx3d_blit_t *op, const gfx3d_line_pattern_t *pat, int x, int y, const gfx3d_memory_t *src,
                  const gfx3d_memory_t *view, uint32_t *p, ref_sample_t *s)
{
    static const gfx3d_blit_rect_t origin = { 0, 0, 1, 1, 0, 0 };
    gfx3d_blit_t                   solid;

    if (pat && (pat->operand == GFX3D_LINE_SOURCE)) {
        solid = *op;
        return ref_line_pattern(pat, &solid.source.value) && ref_pattern(&op->pattern, x, y, p)
            && ref_source(&solid, &origin, 0, 0, src, view, s);
    }
    return (pat ? ref_line_pattern(pat, p) : ref_pattern(&op->pattern, x, y, p)) && ref_source(op, &origin, 0, 0, src, view, s);
}

/* A line's pixels in walk order, each read from the source as the top left pixel of a rectangle at texel (0, 0);
   leaves the pattern past the walk. Without a pattern, or with one that gives S and K, P is the blit's at each
   pixel. */
static void
ref_blit_line(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
              gfx3d_line_pattern_t *pattern)
{
    const gfx3d_memory_t *dst  = op->dst.buffer.memory ? op->dst.buffer.memory : mem;
    const gfx3d_memory_t *src  = op->source.surface.buffer.memory ? op->source.surface.buffer.memory : mem;
    uint8_t              *copy = (uint8_t *) malloc(src->size);
    const gfx3d_memory_t  held = { copy, src->size };
    /* as copied: the source as memory held it before the line */
    const gfx3d_memory_t *view  = (op->order == GFX3D_BLIT_AS_COPIED) ? &held : src;
    int64_t               x     = walk->x;
    int64_t               y     = walk->y;
    int64_t               error = walk->error;

    memcpy(copy, src->base, src->size);
    for (unsigned int n = 0; n < walk->pixels; n++) {
        uint32_t     p;
        ref_sample_t s;

        if (ref_draws(op) && ref_covered(op, (int) x, (int) y)
            && ref_line_operands(op, pattern, (int) x, (int) y, src, view, &p, &s))
            ref_pixel(op, dst, (int) x, (int) y, p, &s, NULL, op->write_mask);
        if (pattern)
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

typedef struct ref_span_t {
    int y, x0, x1;
} ref_span_t;

typedef struct ref_spans_t {
    ref_span_t span[4 * CANVAS_H];
    int        count;
} ref_spans_t;

static void
ref_span(void *priv, int y, int x0, int x1)
{
    ref_spans_t *spans = (ref_spans_t *) priv;

    if (spans->count < (int) (sizeof(spans->span) / sizeof(spans->span[0])))
        spans->span[spans->count++] = (ref_span_t) { y, x0, x1 };
}

/* The pixels of the triangle's runs, rows top to bottom and each left to right, its coverage gfx3d_walk_triangle's;
   P the blit's pattern at each, S and K as along a line. */
static void
ref_blit_triangle(const gfx3d_memory_t *mem, const gfx3d_blit_t *op)
{
    static const gfx3d_blit_rect_t origin = { 0, 0, 1, 1, 0, 0 };
    static ref_spans_t             spans;
    const gfx3d_memory_t          *dst  = op->dst.buffer.memory ? op->dst.buffer.memory : mem;
    const gfx3d_memory_t          *src  = op->source.surface.buffer.memory ? op->source.surface.buffer.memory : mem;
    uint8_t                       *copy = (uint8_t *) malloc(src->size);
    const gfx3d_memory_t           held = { copy, src->size };
    const gfx3d_memory_t          *view = (op->order == GFX3D_BLIT_AS_COPIED) ? &held : src;

    memcpy(copy, src->base, src->size);
    spans.count = 0;
    gfx3d_walk_triangle(&triangle[0], &triangle[1], &triangle[2], INT_MIN, INT_MAX, triangle_center, ref_span, &spans);
    for (int n = 0; n < spans.count; n++)
        for (int x = spans.span[n].x0; x < spans.span[n].x1; x++) {
            uint32_t     p;
            ref_sample_t sample;

            if (ref_draws(op) && ref_covered(op, x, spans.span[n].y) && ref_pattern(&op->pattern, x, spans.span[n].y, &p)
                && ref_source(op, &origin, 0, 0, src, view, &sample))
                ref_pixel(op, dst, x, spans.span[n].y, p, &sample, NULL, op->write_mask);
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

/* Compares vram and other memory, from before_vram and before_other, with what the reference drew, case by case. */
static void
check_drawn(const char *name, const char *shape)
{
    cases++;
    drew += memcmp(expected_vram, before_vram, VRAM) || memcmp(expected_other, before_other, OTHER);
    for (size_t i = 0; i < VRAM; i++)
        if (vram[i] != expected_vram[i]) {
            fprintf(stderr, "%s%s case %d: vram byte %zu is %02x, expected %02x\n", name, shape, cases, i, vram[i],
                    expected_vram[i]);
            failures++;
            return;
        }
    for (size_t i = 0; i < OTHER; i++)
        if (other[i] != expected_other[i]) {
            fprintf(stderr, "%s%s case %d: other byte %zu is %02x, expected %02x\n", name, shape, cases, i, other[i],
                    expected_other[i]);
            failures++;
            return;
        }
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
    if (walk && pattern)
        expected = *pattern;
    memcpy(before_vram, vram, VRAM);
    memcpy(before_other, other, OTHER);
    ref_draw(&vram_mem, op, walk, pattern ? &expected : NULL);
    memcpy(expected_vram, vram, VRAM);
    memcpy(expected_other, other, OTHER);
    memcpy(vram, before_vram, VRAM);
    memcpy(other, before_other, OTHER);
    if (walk) {
        gfx3d_blit_line_memory(&vram_mem, op, walk, pattern);
        if (pattern) {
            past = *pattern;
            gfx3d_line_pattern_advance(&past, walk->pixels);
            CHECK((past.position == expected.position) && (past.repeated == expected.repeated));
        }
    } else
        gfx3d_blit_memory(&vram_mem, op);
    check_drawn(name, walk ? " line" : "");
}

/* Draws the triangle of a blit with the reference and the blitter, as compare_draw draws a line. */
static void
compare_triangle(const char *name, const gfx3d_blit_t *op)
{
    memcpy(before_vram, vram, VRAM);
    memcpy(before_other, other, OTHER);
    ref_blit_triangle(&vram_mem, op);
    memcpy(expected_vram, vram, VRAM);
    memcpy(expected_other, other, OTHER);
    memcpy(vram, before_vram, VRAM);
    memcpy(other, before_other, OTHER);
    gfx3d_blit_triangle_memory(&vram_mem, op, &triangle[0], &triangle[1], &triangle[2], triangle_center);
    check_drawn(name, " triangle");
}

/* Random descriptors. */

/* A canvas of the format somewhere in vram: in rows, or in tiles of 64 bytes by 16 rows (tiling 1) or of 128 by 32
   (tiling 2), the bands a tile wider than the canvas at random; in rows a format of 3 bytes, which a tile row does not
   hold whole. Pixels under a byte in either order. */
static void
place(gfx3d_surface_t *sf, gfx3d_format_t format, int tiling)
{
    const unsigned int bytes = gfx3d_bytes_per_pixel(format);
    const uint32_t     row   = (CANVAS_W * ref_bits(format) + 7) / 8; /* a canvas row's bytes */
    uint32_t           span;

    memset(sf, 0, sizeof(gfx3d_surface_t));
    sf->format    = format;
    sf->lsb_first = ref_sub(format) && (next() % 2);
    if (tiling && (bytes != 3)) {
        const unsigned int lw    = (tiling == 1) ? 6 : 7;
        const unsigned int lh    = (tiling == 1) ? 4 : 5;
        const uint32_t     tiles = ((row + (1u << lw) - 1) >> lw) + (next() % 2);

        sf->buffer.layout           = GFX3D_LAYOUT_TILES;
        sf->buffer.log2_tile_width  = lw;
        sf->buffer.log2_tile_height = lh;
        sf->buffer.pitch            = tiles << (lw + lh);
        span                        = sf->buffer.pitch * ((CANVAS_H >> lh) + 1);
    } else {
        sf->buffer.pitch = row + (next() % 3) * 4 * (bytes ? bytes : 1);
        span             = sf->buffer.pitch * CANVAS_H;
    }
    sf->buffer.offset = next() % (VRAM - span);
}

/* A planar 4:2:0 source: its Y plane as place puts a canvas, its U and V planes in rows of half the canvas, each
   somewhere in vram. */
static void
place_planar(gfx3d_blit_t *op, int tiling)
{
    place(&op->source.surface, GFX3D_FMT_YUV420, tiling);
    for (int k = 0; k < 2; k++) {
        memset(&op->source.chroma[k], 0, sizeof(gfx3d_buffer_t));
        op->source.chroma[k].pitch  = CANVAS_W / 2 + (next() % 3) * 4;
        op->source.chroma[k].offset = next() % (VRAM - op->source.chroma[k].pitch * (CANVAS_H / 2 + 1));
    }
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
    /* colour patterns of 64 pixels: 8 by 8, a row or a column, and at times fewer */
    static const unsigned int widths[]  = { 3, 3, 6, 0, 2, 1 };
    static const unsigned int heights[] = { 3, 3, 0, 6, 4, 2 };
    const unsigned int        shape     = next() % 6;

    pat->kind        = kind;
    pat->log2_width  = (kind == GFX3D_PATTERN_COLOR) ? widths[shape] : ((next() % 2) ? 5 : 3);
    pat->log2_height = (kind == GFX3D_PATTERN_COLOR) ? heights[shape] : (next() % 6);
    if ((kind == GFX3D_PATTERN_MONO) && ((shape == 2) || (shape == 3))) { /* mono of 64 in a row or a column */
        pat->log2_width  = widths[shape];
        pat->log2_height = heights[shape];
    }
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

/* Bits of the result set and cleared, at times. */
static void
random_result_bits(gfx3d_blit_t *op)
{
    if (next() % 2)
        return;
    op->result_clear = next() & next();
    op->result_set   = next() & next() & ~op->result_clear;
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
    /* a solid source's value from the pattern at times */
    pattern->operand = ((op->source.kind == GFX3D_BLIT_SRC_SOLID) && (next() % 2)) ? GFX3D_LINE_SOURCE : GFX3D_LINE_PATTERN;
    return walk;
}

/* A triangle about the canvas, its corners on pixels or between, its pixel centre either way. */
static void
random_triangle(void)
{
    memset(triangle, 0, sizeof(triangle));
    for (int i = 0; i < 3; i++) {
        triangle[i].x = (float) range(-8, CANVAS_W + 8) + ((next() % 2) ? 0.0f : (float) (next() % 16) / 16.0f);
        triangle[i].y = (float) range(-8, CANVAS_H + 8) + ((next() % 2) ? 0.0f : (float) (next() % 16) / 16.0f);
    }
    triangle_center = (next() % 2) ? 0.5f : 0.0f;
}

/* Draws a blit's rectangles, or under as_lines a random line of it and under as_triangles a random triangle, as
   compare_draw. */
static void
compare(const char *name, const gfx3d_blit_t *op)
{
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;

    if (as_triangles) {
        random_triangle();
        compare_triangle(name, op);
        return;
    }
    const gfx3d_line_walk_t *line = random_line_of(op, &walk, &pattern);

    /* at times a line without a pattern of its own, which takes the blit's at each pixel */
    compare_draw(name, op, line, (line && !(next() % 4)) ? NULL : &pattern);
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

/* A key on the result at times: of two bits, a quarter of results matching, or of a range of the format's
   channels. */
static void
random_result_key(gfx3d_blit_t *op, gfx3d_format_t format)
{
    switch (next() % 3) {
        case 0:
            op->result_key.mode = GFX3D_KEY_EQUAL;
            op->result_key.mask = (1u << (next() % 16)) | (1u << (next() % 16));
            op->result_key.key  = next();
            break;
        case 1:
            random_range(&op->result_key, format);
            break;
        default:
            break;
    }
}

/* Steps of a stretch: 16.16 at times with an accumulator that wraps past 2^32 inside a rectangle, or any
   denominator; a limit about the canvas at times. */
static void
random_step(gfx3d_step_t *s)
{
    if (next() % 2) {
        s->denominator = 65536;
        s->step        = next() % (3u << 16);
        s->phase       = (next() % 3) ? (next() % (8u << 16)) : (0u - (uint32_t) range(1, 12 << 16));
    } else {
        s->denominator = (uint32_t) range(1, 1000);
        s->step        = next() % (3 * s->denominator + 1);
        s->phase       = next() % (4 * s->denominator);
    }
    s->limit = (next() % 3) ? INT32_MAX : range(-4, CANVAS_W + 4);
    /* held to 0 to a limit at times, stepping back at times */
    s->clamp = !(next() % 4);
    if (s->clamp) {
        s->limit = range(0, CANVAS_W + 4);
        if (next() % 2)
            s->step = 0u - s->step;
    }
}

/* A surface source of the format at random steps, nearest or linear, rounding or not, in rows or tiles. */
static void
random_stretch(gfx3d_blit_t *op, gfx3d_format_t format)
{
    random_source(op, GFX3D_BLIT_SRC_SURFACE, 0);
    place(&op->source.surface, format, (next() % 4) ? 0 : (int) (1 + next() % 2));
    random_step(&op->source.x);
    random_step(&op->source.y);
    op->source.filter     = (next() % 2) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    op->source.round      = !(next() % 3);
    op->source.round_once = next() % 2; /* read only with round */
}

static gfx3d_operand_t
random_operand(void)
{
    static const gfx3d_source_t sources[] = { GFX3D_SOURCE_ZERO, GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_ITERATED,
                                              GFX3D_SOURCE_COLOR0 };
    gfx3d_operand_t             o;

    o.source     = sources[next() % 4];
    o.alpha      = (uint8_t) (next() % 2);
    o.complement = (uint8_t) (next() % 2);
    return o;
}

/* A blend of any factors and alpha combine, the iterated alpha running out of 0 to 255 both ways at times. */
static void
random_blend(gfx3d_blit_blend_t *bl)
{
    memset(bl, 0, sizeof(gfx3d_blit_blend_t));
    bl->enable           = 1;
    bl->src              = (gfx3d_blend_t) (next() % (GFX3D_BLEND_SRC_ALPHA_SATURATE + 1));
    bl->dst              = (gfx3d_blend_t) (next() % (GFX3D_BLEND_SRC_ALPHA_SATURATE + 1));
    bl->op               = (gfx3d_blend_op_t) (next() % (GFX3D_BLEND_OP_MAX + 1));
    bl->wrap             = next() % 2;
    bl->arithmetic       = (next() % 3) ? GFX3D_BLEND_TERMS : GFX3D_BLEND_SUM_ONCE;
    bl->alpha.a          = random_operand();
    bl->alpha.b          = random_operand();
    bl->alpha.c          = random_operand();
    bl->alpha.d          = random_operand();
    bl->alpha.signed_add = next() % 2;
    bl->alpha.scale      = next() % 3;
    bl->alpha.invert     = next() % 2;
    /* the colour as the sample has it at times, else weighed */
    bl->rgb.a.source     = GFX3D_SOURCE_TEXEL;
    bl->rgb.c.complement = 1;
    if (next() % 2) {
        bl->rgb.a          = random_operand();
        bl->rgb.b          = random_operand();
        bl->rgb.c          = random_operand();
        bl->rgb.d          = random_operand();
        bl->rgb.signed_add = next() % 2;
        bl->rgb.scale      = next() % 3;
        bl->rgb.invert     = next() % 2;
    }
    bl->color0           = next();
    bl->texel_alpha      = next() % 2;
    bl->alpha_start      = range(-0x400000, 0x1400000);
    bl->alpha_slope_x    = range(-0x100000, 0x100000);
    bl->alpha_slope_y    = range(-0x100000, 0x100000);
    switch (next() % 3) { /* the sum read as a span's, the ATI 3D Rage's or any */
        case 0:
            bl->alpha_rule = (gfx3d_fixed_rule_t) { 16, 9, 8 };
            break;
        case 1:
            bl->alpha_rule = (gfx3d_fixed_rule_t) { (uint8_t) range(8, 24), (uint8_t) range(1, 13), (uint8_t) range(0, 14) };
            break;
        default:
            break;
    }
}

/* A YUV matrix: a chip's, BT.601 (all zero), or any. */
static void
random_matrix(gfx3d_yuv_matrix_t *m)
{
    memset(m, 0, sizeof(gfx3d_yuv_matrix_t));
    switch (next() % 5) {
        case 0:
        case 1:
            *m = rage_yuv[next() % 2];
            break;
        case 2:
            *m = banshee_yuv;
            break;
        case 3:
            break;
        default:
            for (int c = 0; c < 3; c++) {
                for (int k = 0; k < 3; k++)
                    m->coef[c][k] = range(-600, 600);
                m->offset[c] = range(-150000, 150000);
            }
            m->shift = (unsigned int) range(0, 12);
            break;
    }
}

/* The tests. */

/* gfx3d_rop3 and gfx3d_rop_operands against bit by bit, and every ROP in a blit with random P, S and D. */
/* A selector at random: of the pattern's bits, or of a mono surface's in vram or host data, at its own place in each
   rectangle; two branches of a value, the source or P, each with an outcome. */
static void
random_select(gfx3d_blit_t *op)
{
    gfx3d_blit_select_t *sel   = &op->select;
    const unsigned int   bytes = gfx3d_bytes_per_pixel(op->dst.format);

    sel->kind = (gfx3d_select_kind_t) range(GFX3D_SELECT_PATTERN, GFX3D_SELECT_MONO + 1);
    if ((sel->kind == GFX3D_SELECT_PATTERN) && (next() % 4))
        op->pattern.kind = GFX3D_PATTERN_MONO;
    if (sel->kind == GFX3D_SELECT_MONO) {
        place(&sel->surface, GFX3D_FMT_RGB565, 0);
        sel->surface.buffer.pitch = (uint32_t) range(1, 12);
        sel->bit_pitch            = (next() % 2) ? 0 : (uint32_t) range(8, 100);
        sel->lsb_first            = next() % 2;
        if (next() % 2) {
            sel->surface.buffer.memory = &host_mem;
            sel->surface.buffer.offset = next() % 64;
        }
        if (!(next() % 4)) {
            random_step(&sel->x);
            random_step(&sel->y);
        }
        for (unsigned int i = 0; i < op->rect_count; i++) {
            rects[i].sel_x = range(-4, CANVAS_W);
            rects[i].sel_y = range(-4, CANVAS_H);
        }
    }
    for (int k = 0; k < 2; k++) {
        gfx3d_blit_branch_t *br = &sel->branch[k];

        br->source         = (gfx3d_branch_source_t) (next() % 3);
        br->value          = random_pixel(bytes);
        br->outcome.action = (next() % 4) ? GFX3D_BLIT_STORE_ROP : (gfx3d_blit_action_t) (next() % 4);
        br->outcome.rop    = (uint8_t) next();
    }
}

/* A selector's bit picks each pixel's branch: random blits of every format, source, order and key, selected by the
   pattern's bits or by a mono surface's at its own place, against the reference; lines and triangles read none. */
static void
test_select(void)
{
    for (int n = 0; n < 3000; n++) {
        gfx3d_blit_t op;

        random_blit(&op, formats[next() % FORMATS]);
        random_select(&op);
        if (!(next() % 4)) { /* which a selected blit does not do */
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        if (!(next() % 3)) { /* K is the branch's S */
            op.source_key.mode = GFX3D_KEY_EQUAL;
            op.source_key.mask = (1u << (next() % 16)) | (1u << (next() % 16));
            op.source_key.key  = (uint32_t) next();
            op.outcome[2]      = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 3), (uint8_t) next() };
        }
        if (!(next() % 4)) {
            op.dest_key.mode = GFX3D_KEY_EQUAL;
            op.dest_key.mask = (uint32_t) next();
            op.dest_key.key  = (uint32_t) next();
            op.outcome[1]    = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 3), (uint8_t) next() };
        }
        compare("selected", &op);
    }
    summary("selected");

    /* the same in the generic mode and in verify mode, which draw without a fast path's choice */
    for (int mode = GFX3D_BLIT_GENERIC; mode <= GFX3D_BLIT_VERIFY; mode += GFX3D_BLIT_VERIFY - GFX3D_BLIT_GENERIC) {
        gfx3d_blit_set_mode((gfx3d_blit_mode_t) mode);
        for (int n = 0; n < 300; n++) {
            gfx3d_blit_t op;

            random_blit(&op, formats[next() % FORMATS]);
            random_select(&op);
            compare((mode == GFX3D_BLIT_GENERIC) ? "selected, generic" : "selected, verified", &op);
        }
    }
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);

    /* a selector over the rectangle's own bytes: as copied, the bits as they were before it; walked, as it writes them */
    for (int order = GFX3D_BLIT_AS_COPIED; order <= GFX3D_BLIT_WALKED; order++) {
        static const gfx3d_blit_rect_t r = { 0, 0, 8, 2, 0, 0, 0, 0 };
        gfx3d_blit_t                   op;

        gfx3d_blit_reset(&op);
        op.dst.format                   = GFX3D_FMT_RGB332;
        op.dst.buffer.pitch             = 8;
        op.order                        = (gfx3d_blit_order_t) order;
        op.select.kind                  = GFX3D_SELECT_MONO;
        op.select.surface.buffer.pitch  = 8;
        op.select.branch[0].value       = 0xff;
        op.select.branch[0].outcome.rop = 0xcc;
        op.select.branch[1].value       = 0x00;
        op.select.branch[1].outcome.rop = 0xcc;
        op.rects                        = &r;
        op.rect_count                   = 1;
        for (int n = 0; n < 8; n++) {
            randomize(vram, 16);
            compare_draw((order == GFX3D_BLIT_AS_COPIED) ? "selected over itself, as copied" : "selected over itself, walked", &op,
                         NULL, NULL);
        }
    }
}

/* The ATI Mach64's mix 17h, (DST + SRC) / 2, transcribed: an add whose carry DP_CHAIN_MASK breaks at every set bit,
   and at the top of each 16 bits, shifted within each piece. */
static uint32_t
mach64_mix_avg(uint32_t chain_mask, unsigned int bits, uint32_t s, uint32_t d)
{
    uint32_t chain = (chain_mask & 0x7fff) | 0x8000;
    uint32_t ret   = 0;
    int      start = 0;

    if (bits < 16)
        chain |= 1u << (bits - 1);
    for (int i = 0; i < ((bits < 16) ? (int) bits : 32); i++) {
        if (((chain >> (i & 15)) & 1) || (i == ((bits < 16) ? (int) bits : 32) - 1)) {
            const int      w   = i - start + 1;
            const uint32_t m   = (w >= 32) ? 0xffffffff : ((1u << w) - 1);
            const uint32_t sum = ((s >> start) & m) + ((d >> start) & m);

            ret |= ((sum >> 1) & m) << start;
            start = i + 1;
        }
    }
    return ret;
}

/* GFX3D_BLIT_STORE_AVERAGE: random blits of every format with averages among their outcomes and a selector's, against
   the reference; and a pixel of 1, 4, 8, 16 and 32 bits averaged as the ATI Mach64's mix 17h averages it, its
   DP_CHAIN_MASK as breaks of 16 bits, twice for 32. */
static void
test_average(void)
{
    static const gfx3d_format_t widths[5] = { GFX3D_FMT_I1, GFX3D_FMT_I4, GFX3D_FMT_RGB332, GFX3D_FMT_RGB565, GFX3D_FMT_ARGB8888 };
    static const unsigned int   bits[5]   = { 1, 4, 8, 16, 32 };

    for (int n = 0; n < 2000; n++) {
        gfx3d_blit_t op;

        random_blit(&op, formats[next() % FORMATS]);
        for (int k = 0; k < 4; k++)
            if (next() % 2)
                op.outcome[k].action = GFX3D_BLIT_STORE_AVERAGE;
        op.average_breaks = (next() % 3) ? (uint32_t) next() : 0;
        op.average_round  = next() % 2;
        if (!(next() % 3)) {
            op.dest_key.mode = GFX3D_KEY_EQUAL;
            op.dest_key.mask = (1u << (next() % 16)) | (1u << (next() % 16));
            op.dest_key.key  = (uint32_t) next();
        }
        if (!(next() % 4))
            random_select(&op);
        compare("averaged", &op);
    }
    summary("averaged");

    for (int n = 0; n < 3000; n++) {
        static const gfx3d_blit_rect_t r     = { 0, 0, 1, 1, 0, 0, 0, 0 };
        const int                      w     = n % 5;
        const unsigned int             bytes = (bits[w] + 7) / 8;
        const uint32_t                 chain = (uint32_t) next() & 0xffff;
        const uint32_t                 s     = (uint32_t) next() & (uint32_t) (((uint64_t) 1 << bits[w]) - 1);
        const uint32_t                 d     = (uint32_t) next() & (uint32_t) (((uint64_t) 1 << bits[w]) - 1);
        const uint32_t                 piece = (chain & 0x7fff) | 0x8000;
        gfx3d_blit_t                   op;
        uint32_t                       got = 0;

        gfx3d_blit_reset(&op);
        op.dst.format        = widths[w];
        op.dst.lsb_first     = 1; /* pixel 0 the low bits */
        op.dst.buffer.pitch  = 64;
        op.source.kind       = GFX3D_BLIT_SRC_SOLID;
        op.source.value      = s;
        op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
        op.average_breaks    = (bits[w] >= 32) ? (piece | (piece << 16)) : piece;
        op.rects             = &r;
        op.rect_count        = 1;
        memcpy(vram, &d, bytes);
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram, bytes);
        got &= (uint32_t) (((uint64_t) 1 << bits[w]) - 1);
        if (got != mach64_mix_avg(chain, bits[w], s, d)) {
            fprintf(stderr, "average of %08x and %08x, %u bits, chain %04x: %08x, not %08x\n", s, d, bits[w], chain, got,
                    mach64_mix_avg(chain, bits[w], s, d));
            failures++;
            break;
        }
    }

    /* no bit by bit outcome, through a fill, a mono expansion and a line: bit 7 of 1's average over D clear and D set
       keeps D's, but (1 + 80h) / 2 clears it, stored through a write mask of that bit; 0's average over D clear and D
       set stores 0 with every bit of the result cleared, but (0 + 1) / 2 is 0, which a result key of 0 keeps D from;
       and bits 2-3 of the piece of bits 2-4, the rest cleared or set, are 0 over D clear and D set for an S of 1 there,
       but (1 + 2) / 2 is 1 */
    for (int c = 0; c < 12; c++) {
        static const struct {
            uint32_t mask;
            uint32_t clear;
            uint32_t set;
            int      key;
            uint32_t s;
            uint32_t breaks;
            uint8_t  d;
            uint8_t  stored;
        } cases[4] = {
            { 0x80, 0x00, 0x00, 0, 0x01, 0x00, 0x80, 0x00 },
            { 0xff, 0xff, 0x00, 1, 0x00, 0x00, 0x01, 0x01 },
            { 0xff, 0xf3, 0x00, 0, 0x04, 0x12, 0x08, 0x04 },
            { 0xff, 0x00, 0xf3, 0, 0x04, 0x12, 0x08, 0xf7 }
        };
        static const gfx3d_blit_rect_t r        = { 0, 0, 8, 1, 0, 0, 0, 0 };
        static const gfx3d_line_walk_t walk     = { 0, 0, 8, 0, 1, 1, 0, 0, 0, 0 };
        static const char *const       names[3] = { "fill", "mono", "line" };
        const int                      shape    = c % 3;
        const int                      k        = c / 3;
        gfx3d_blit_t                   op;

        gfx3d_blit_reset(&op);
        op.dst.format                   = GFX3D_FMT_RGB332;
        op.dst.buffer.pitch             = 16;
        op.write_mask                   = cases[k].mask;
        op.result_clear                 = cases[k].clear;
        op.result_set                   = cases[k].set;
        op.result_key.mode              = cases[k].key ? GFX3D_KEY_EQUAL : GFX3D_KEY_OFF;
        op.result_key.key               = 0;
        op.outcome[0].action            = GFX3D_BLIT_STORE_AVERAGE;
        op.average_breaks               = cases[k].breaks;
        op.source.kind                  = (shape == 1) ? GFX3D_BLIT_SRC_MONO : GFX3D_BLIT_SRC_SOLID;
        op.source.value                 = cases[k].s;
        op.source.surface.buffer.offset = 256;
        op.source.surface.buffer.pitch  = 1;
        op.source.foreground            = cases[k].s;
        op.source.background            = cases[k].s;
        op.rects                        = &r;
        op.rect_count                   = 1;
        memset(vram, cases[k].d, 8);
        vram[256] = 0xff;
        if (shape == 2)
            gfx3d_blit_line_memory(&vram_mem, &op, &walk, NULL);
        else
            gfx3d_blit_memory(&vram_mem, &op);
        for (int i = 0; i < 8; i++)
            if (vram[i] != cases[k].stored) {
                fprintf(stderr, "average of %02x over %02x, %s: pixel %d is %02x\n", cases[k].s, cases[k].d, names[shape], i, vram[i]);
                failures++;
                break;
            }
    }
}

/* Pixels of 1 and 4 bits (I1, I4): random blits into them and from them, of every source, step, selector, key,
   average, order and pixel order, against the reference; and those that draw nothing: in tiles, at RGB10, blended, a
   surface source of them converting channels or linear, which a mono source of the format is not. */
static void
test_sub_byte(void)
{
    static const gfx3d_format_t formats_of[5] = { GFX3D_FMT_I1, GFX3D_FMT_I4, GFX3D_FMT_RGB332, GFX3D_FMT_RGB565,
                                                  GFX3D_FMT_ARGB8888 };

    for (int n = 0; n < 3000; n++) {
        const int    into = next() % 4; /* else from them into whole bytes */
        gfx3d_blit_t op;

        random_blit(&op, formats_of[into ? (next() % 2) : range(2, 5)]);
        if ((op.source.kind == GFX3D_BLIT_SRC_SURFACE) && (!into || (next() % 2)))
            place(&op.source.surface, formats_of[into ? (next() % 5) : (next() % 2)], 0);
        else if ((op.source.kind == GFX3D_BLIT_SRC_MONO) && (next() % 2)) /* its bits alone, whatever its format */
            op.source.surface.format = formats_of[next() % 2];
        if (!(next() % 4))
            op.write_mask = (uint32_t) next();
        if (!(next() % 4)) /* a copy, which the fast paths take of whole bytes */
            op.outcome[0].rop = 0xcc;
        if (!(next() % 4)) {
            random_step(&op.source.x);
            random_step(&op.source.y);
        }
        for (int k = 0; k < 4; k++)
            if (!(next() % 4))
                op.outcome[k].action = GFX3D_BLIT_STORE_AVERAGE;
        op.average_breaks = (uint32_t) next();
        op.average_round  = next() % 2;
        if (!(next() % 3)) { /* of a bit or two of the low byte, past a pixel's at times */
            op.source_key.mode = GFX3D_KEY_EQUAL;
            op.source_key.mask = (1u << (next() % 8)) | (1u << (next() % 8));
            op.source_key.key  = (uint32_t) next();
            op.outcome[2]      = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 4), (uint8_t) next() };
        }
        if (!(next() % 3)) {
            op.dest_key.mode = GFX3D_KEY_EQUAL;
            op.dest_key.mask = (1u << (next() % 8)) | (1u << (next() % 8));
            op.dest_key.key  = (uint32_t) next();
            op.outcome[1]    = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 4), (uint8_t) next() };
        }
        if (!(next() % 4)) { /* which sees S's bits, the pixel's alone */
            op.result_key.mode = GFX3D_KEY_EQUAL;
            op.result_key.mask = (1u << (next() % 8)) | (1u << (next() % 8));
            op.result_key.key  = (uint32_t) next();
        }
        random_result_bits(&op);
        if (!(next() % 4))
            random_select(&op);
        op.dst.wrap = !(next() % 8);
        switch (next() % 16) { /* those that draw nothing, of pixels under a byte */
            case 0:
                place(&op.dst, op.dst.format, range(1, 3));
                break;
            case 1:
                place(&op.source.surface, op.source.surface.format, range(1, 3));
                break;
            case 2:
                op.precision = GFX3D_BLIT_RGB10;
                break;
            case 3:
                op.blend.enable = 1;
                random_blend(&op.blend);
                break;
            case 4:
                op.source.convert = GFX3D_CONVERT_CHANNELS;
                break;
            case 5:
                op.source.filter = GFX3D_FILTER_LINEAR;
                break;
            default:
                break;
        }
        compare("pixels under a byte", &op);
    }
    summary("pixels under a byte");
}

/* Pixels under a byte where gfx3d_surface_t puts them, byte for byte as the ATI Mach64 draws 1 and 4 bpp in either
   DP_BYTE_PIX_ORDER: fills of pixels 1 to 3 (I4, Ah) and 3 to 9 (I1, 1) over clear bytes, and of 0 over set ones,
   the value's bits past the pixel's dropped; and copies of 4-bit pixels from an odd one, each order into each. */
static void
test_pixel_order(void)
{
    static const struct {
        gfx3d_format_t format;
        int            lsb_first;
        int            left;
        int            right;
        uint32_t       value;
        uint8_t        set[3];  /* over clear bytes */
        uint8_t        bits[3]; /* the pixels' */
    } fills[4] = {
        { GFX3D_FMT_I4, 0, 1, 4,  0xfffffffa, { 0x0a, 0xaa, 0x00 }, { 0x0f, 0xff, 0x00 } },
        { GFX3D_FMT_I4, 1, 1, 4,  0xfffffffa, { 0xa0, 0xaa, 0x00 }, { 0xf0, 0xff, 0x00 } },
        { GFX3D_FMT_I1, 0, 3, 10, 0xfffffff7, { 0x1f, 0xc0, 0x00 }, { 0x1f, 0xc0, 0x00 } },
        { GFX3D_FMT_I1, 1, 3, 10, 0xfffffff7, { 0xf8, 0x03, 0x00 }, { 0xf8, 0x03, 0x00 } }
    };
    /* pixels 2 to 5 of 1 2 3 4 5 6, MSB first or LSB first, into either */
    static const uint8_t source[2][3] = { { 0x12, 0x34, 0x56 }, { 0x21, 0x43, 0x65 } };
    static const uint8_t copied[2][2] = { { 0x23, 0x45 }, { 0x32, 0x54 } };

    for (int f = 0; f < 4; f++)
        for (int over = 0; over < 2; over++) {
            const gfx3d_blit_rect_t r = { fills[f].left, 0, fills[f].right, 1, 0, 0, 0, 0 };
            gfx3d_blit_t            op;

            gfx3d_blit_reset(&op);
            op.dst.format       = fills[f].format;
            op.dst.lsb_first    = fills[f].lsb_first;
            op.dst.buffer.pitch = 16;
            op.source.kind      = GFX3D_BLIT_SRC_SOLID;
            op.source.value     = over ? (fills[f].value & ~0xfu) : fills[f].value;
            op.rects            = &r;
            op.rect_count       = 1;
            memset(vram, over ? 0xff : 0x00, 4);
            gfx3d_blit_memory(&vram_mem, &op);
            for (int i = 0; i < 3; i++)
                if (vram[i] != (uint8_t) (over ? ~fills[f].bits[i] : fills[f].set[i])) {
                    fprintf(stderr, "fill %d over %02x: byte %d is %02x\n", f, over ? 0xff : 0, i, vram[i]);
                    failures++;
                }
        }
    for (int from = 0; from < 2; from++)
        for (int to = 0; to < 2; to++) {
            static const gfx3d_blit_rect_t r = { 0, 0, 4, 1, 1, 0, 0, 0 };
            gfx3d_blit_t                   op;

            gfx3d_blit_reset(&op);
            op.dst.format                  = GFX3D_FMT_I4;
            op.dst.lsb_first               = to;
            op.dst.buffer.pitch            = 16;
            op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface.format       = GFX3D_FMT_I4;
            op.source.surface.lsb_first    = from;
            op.source.surface.buffer.pitch = 16;
            op.source.surface.buffer.offset = 64;
            op.rects                       = &r;
            op.rect_count                  = 1;
            memset(vram, 0, 3);
            memcpy(vram + 64, source[from], 3);
            gfx3d_blit_memory(&vram_mem, &op);
            CHECK((vram[0] == copied[to][0]) && (vram[1] == copied[to][1]) && !vram[2]);
        }

    /* rows copied over rows of the same pitch a pixel or a byte apart, either way, in either order, as copied: each
       from the texel memory held before, which neither their bytes' addresses nor their pixels' columns order */
    for (int k = 0; k < 16; k++) {
        static const int apart[4][3] = {
            { 1, 0, 0 },
            { 0, 1, 0 },
            { 0, 1, 1 },
            { 1, 0, 1 }
        }; /* x, src_x, bytes */
        const int              *a = apart[k >> 2];
        const gfx3d_blit_rect_t r = { a[0], 0, 30 + a[0], 3, a[1], 0, 0, 0 };
        gfx3d_blit_t            op;

        gfx3d_blit_reset(&op);
        op.dst.format        = (k & 1) ? GFX3D_FMT_I1 : GFX3D_FMT_I4;
        op.dst.lsb_first     = (k >> 1) & 1;
        op.dst.buffer.pitch  = 32;
        op.source.kind       = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface    = op.dst;
        op.dst.buffer.offset = (uint32_t) a[2];
        op.rects             = &r;
        op.rect_count        = 1;
        randomize(vram, 128);
        compare_draw("over itself, a pixel or a byte on", &op, NULL, NULL);
    }

    /* plain copies from them into bytes, which no fast path takes */
    for (int k = 0; k < 4; k++) {
        static const gfx3d_blit_rect_t r = { 2, 1, 40, 9, 3, 2, 0, 0 };
        gfx3d_blit_t                   op;

        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_RGB332;
        op.dst.buffer.pitch            = 64;
        op.dst.buffer.offset           = 4096;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = (k & 1) ? GFX3D_FMT_I1 : GFX3D_FMT_I4;
        op.source.surface.lsb_first    = k >> 1;
        op.source.surface.buffer.pitch = 32;
        op.rects                       = &r;
        op.rect_count                  = 1;
        randomize(vram, 8192);
        compare_draw("from them, copied", &op, NULL, NULL);
    }
}

static void random_clip_rects(gfx3d_blit_t *op);

/* A random boundary for a blit's rectangles: its bits in vram or in host memory, in either order, at times at steps
   of their own; host memory holding few set bits at times, edges as a driver draws them. */
static void
random_boundary(gfx3d_blit_t *op)
{
    gfx3d_blit_boundary_t *bnd = &op->boundary;

    bnd->enable = 1;
    place(&bnd->surface, GFX3D_FMT_RGB565, 0);
    bnd->surface.buffer.pitch = (uint32_t) range(1, 12);
    bnd->bit_pitch            = (next() % 2) ? 0 : (uint32_t) range(8, 100);
    bnd->lsb_first            = next() % 2;
    bnd->last_edge_off        = next() % 2;
    if (next() % 2) {
        bnd->surface.buffer.memory = &host_mem;
        bnd->surface.buffer.offset = next() % 64;
        for (int i = 0; i < HOST; i++)
            host[i] = (next() % 4) ? 0 : (uint8_t) (1u << (next() % 8));
    }
    if (!(next() % 4)) {
        random_step(&bnd->x);
        random_step(&bnd->y);
    }
}

/* Polygon fill: random blits of every format, source, order and selector drawn by a boundary, against the reference;
   lines and triangles read none. */
static void
test_boundary(void)
{
    for (int n = 0; n < 2000; n++) {
        gfx3d_blit_t op;

        random_blit(&op, formats[next() % FORMATS]);
        random_boundary(&op);
        if (!(next() % 4))
            random_select(&op);
        if (!(next() % 4))
            random_clip_rects(&op);
        compare("by a boundary", &op);
    }
    summary("by a boundary");

    /* the same in the generic mode */
    gfx3d_blit_set_mode(GFX3D_BLIT_GENERIC);
    for (int n = 0; n < 300; n++) {
        gfx3d_blit_t op;

        random_blit(&op, formats[next() % FORMATS]);
        random_boundary(&op);
        compare("by a boundary, generic", &op);
    }
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);

    /* a boundary over the rectangle's own bytes: as copied, the bits as they were before it; walked, as it writes them */
    for (int order = GFX3D_BLIT_AS_COPIED; order <= GFX3D_BLIT_WALKED; order++) {
        static const gfx3d_blit_rect_t r = { 0, 0, 16, 2, 0, 0, 0, 0 };
        gfx3d_blit_t                   op;

        gfx3d_blit_reset(&op);
        op.dst.format                    = GFX3D_FMT_RGB332;
        op.dst.buffer.pitch              = 16;
        op.order                         = (gfx3d_blit_order_t) order;
        op.source.kind                   = GFX3D_BLIT_SRC_SOLID;
        op.source.value                  = (uint32_t) next();
        op.boundary.enable               = 1;
        op.boundary.surface.buffer.pitch = 16;
        op.rects                         = &r;
        op.rect_count                    = 1;
        for (int n = 0; n < 8; n++) {
            randomize(vram, 32);
            compare_draw((order == GFX3D_BLIT_AS_COPIED) ? "boundary over itself, as copied" : "boundary over itself, walked", &op,
                         NULL, NULL);
        }
    }
}

/* Rows of the ATI Mach64's polygon fill by hand: boundary bits at pixels 2 and 6 fill 2 to 6, both edges; with
   RTEDGE_DIS 2 to 5, or walked right to left 3 to 6, the edge that closes the fill left out; and clipped to 4 on, the
   bits before 4 still counted. */
static void
test_boundary_rows(void)
{
    static const struct {
        int     x_reverse;
        int     last_edge_off;
        int     clip_left;
        uint8_t drawn[8];
    } rows[4] = {
        { 0, 0, 0, { 0, 0, 1, 1, 1, 1, 1, 0 } },
        { 0, 1, 0, { 0, 0, 1, 1, 1, 1, 0, 0 } },
        { 1, 1, 0, { 0, 0, 0, 1, 1, 1, 1, 0 } },
        { 0, 0, 4, { 0, 0, 0, 0, 1, 1, 1, 0 } }
    };

    for (int k = 0; k < 4; k++) {
        static const gfx3d_blit_rect_t r = { 0, 0, 8, 1, 0, 0, 0, 0 };
        gfx3d_blit_t                   op;

        gfx3d_blit_reset(&op);
        op.dst.format                     = GFX3D_FMT_RGB332;
        op.dst.buffer.pitch               = 16;
        op.source.kind                    = GFX3D_BLIT_SRC_SOLID;
        op.source.value                   = 0xaa;
        op.x_reverse                      = rows[k].x_reverse;
        op.clip_left                      = rows[k].clip_left;
        op.boundary.enable                = 1;
        op.boundary.last_edge_off         = rows[k].last_edge_off;
        op.boundary.surface.buffer.offset = 64;
        op.boundary.surface.buffer.pitch  = 1;
        op.rects                          = &r;
        op.rect_count                     = 1;
        memset(vram, 0, 8);
        vram[64] = 0x22; /* MSB first: pixels 2 and 6 */
        gfx3d_blit_memory(&vram_mem, &op);
        for (int x = 0; x < 8; x++)
            if (vram[x] != (rows[k].drawn[x] ? 0xaa : 0x00)) {
                fprintf(stderr, "boundary row %d: pixel %d is %02x\n", k, x, vram[x]);
                failures++;
            }
    }
}

/* Packed 24 bpp: random blits of a byte a pixel at any phase, their values, selector branches and write masks of 24
   bits, mono patterns of P and of the selector, against the reference; and those that draw nothing: of other
   formats, at RGB10, blended. */
static void
test_triples(void)
{
    static const gfx3d_format_t bytes1[3] = { GFX3D_FMT_RGB332, GFX3D_FMT_CI8, GFX3D_FMT_Y8 };

    for (int n = 0; n < 2000; n++) {
        gfx3d_blit_t op;

        random_blit(&op, (next() % 8) ? bytes1[next() % 3] : formats[next() % FORMATS]);
        op.triples.enable = 1;
        op.triples.phase  = (next() % 2) ? (unsigned int) range(0, 3) : (unsigned int) next(); /* phase + x below 0 too */
        op.source.value   = (uint32_t) next();
        if (!(next() % 3))
            op.write_mask = (uint32_t) next();
        if (!(next() % 3)) {
            random_select(&op);
            op.select.branch[0].value = (uint32_t) next();
            op.select.branch[1].value = (uint32_t) next();
        }
        if (!(next() % 4)) { /* K a branch's or the value's byte */
            op.source_key.mode = GFX3D_KEY_EQUAL;
            op.source_key.mask = (1u << (next() % 8)) | (1u << (next() % 8));
            op.source_key.key  = (uint32_t) next();
            op.outcome[2]      = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 4), (uint8_t) next() };
        }
        if (!(next() % 16))
            op.precision = GFX3D_BLIT_RGB10;
        else if (!(next() % 16)) {
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        compare("packed 24 bpp", &op);
    }
    summary("packed 24 bpp");
}

/* Rows of the ATI Mach64's packed 24 bpp, transcribed from its 2D engine: DST_24_ROT d and the start's byte give the
   component under the first byte, each pixel on the next, or the one before it right to left; FRGD_CLR and
   BKGD_CLR by the mono pattern's column floor(x / 3), through the write mask's component, MIX 7. The blit at the
   phase the component and the start give, (rot0 - start) mod 3, stores the same bytes. */
static void
test_triples_rows(void)
{
    for (int n = 0; n < 400; n++) {
        const int         rot24 = range(0, 6);
        const int         start = range(0, 40);
        const int         xinc  = (next() % 2) ? 1 : -1;
        const uint32_t    frgd  = (uint32_t) next();
        const uint32_t    bkgd  = (uint32_t) next();
        const uint32_t    wm    = (next() % 2) ? 0xffffffff : (uint32_t) next();
        const uint8_t     row   = (uint8_t) next();
        const int         order = next() % 2;
        const int         rot0  = ((rot24 * 4) + (start & 3)) % 3;
        uint8_t           expected[128];
        gfx3d_blit_rect_t r;
        gfx3d_blit_t      op;

        randomize(vram, 128);
        memcpy(expected, vram, 128);
        for (int m = 0, rot = rot0; m < 24; m++, rot = (xinc > 0) ? ((rot + 1) % 3) : ((rot + 2) % 3)) {
            const int      x   = start + m * xinc + 24;
            const int      mix = (row >> (order ? ((x / 3) & 7) : (7 - ((x / 3) & 7)))) & 1;
            const uint32_t src = ((mix ? frgd : bkgd) >> (8 * rot)) & 0xff;
            const uint32_t w   = (wm >> (8 * rot)) & 0xff;

            expected[x] = (uint8_t) ((src & w) | (expected[x] & ~w));
        }
        gfx3d_blit_reset(&op);
        op.dst.format                   = GFX3D_FMT_RGB332;
        op.dst.buffer.pitch             = 128;
        op.write_mask                   = wm;
        op.pattern.kind                 = GFX3D_PATTERN_MONO;
        op.pattern.lsb_first            = order;
        op.select.kind                  = GFX3D_SELECT_PATTERN;
        op.select.branch[0].value       = bkgd;
        op.select.branch[0].outcome.rop = 0xcc;
        op.select.branch[1].value       = frgd;
        op.select.branch[1].outcome.rop = 0xcc;
        op.triples.enable               = 1;
        op.triples.phase                = (unsigned int) (((rot0 - (start + 24)) % 3 + 3) % 3);
        op.x_reverse                    = xinc < 0;
        for (int i = 0; i < 32; i++)
            op.pattern.rows[i] = row;
        r             = (gfx3d_blit_rect_t) { (xinc > 0) ? (start + 24) : (start + 1), 0, (xinc > 0) ? (start + 48) : (start + 25), 1, 0, 0, 0, 0 };
        op.rects      = &r;
        op.rect_count = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        if (memcmp(vram, expected, 128)) {
            fprintf(stderr, "packed 24 bpp row %d: DST_24_ROT %d, start %d, x step %d differ\n", n, rot24, start, xinc);
            failures++;
            break;
        }
    }
}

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
                random_result_bits(&op);
                random_result_key(&op, format);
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
            random_result_bits(&op);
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

/* Stretches, nearest and linear, of 16.16 steps whose accumulator wraps and of any denominator, limited and not,
   copying the bytes of 1 to 4 byte formats, and of a format of another size at times. */
static void
test_stretch(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 800; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_stretch(&op, (i % 5) ? format : formats[next() % FORMATS]);
        op.source.bounded = (i % 7) == 0;
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        compare("stretch", &op);
    }
    summary("stretch");
}

/* Held steps from a phase below 0: random stretches held on both axes, nearest and linear, against the reference; and
   a stretch from a phase of -32768 texels at an origin of -32760, all of whose pixels take texel 0, though the texels
   its accumulator read as unsigned would make, 8 to 15, lie inside memory and the limit. */
static void
test_held_phase(void)
{
    static const gfx3d_blit_rect_t row = { 0, 0, 8, 1, -32760, 0, 0, 0 };
    gfx3d_blit_t                   op;

    randomize(vram, VRAM);
    for (int i = 0; i < 800; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_stretch(&op, (i % 5) ? format : formats[next() % FORMATS]);
        for (int a = 0; a < 2; a++) {
            gfx3d_step_t *s = a ? &op.source.y : &op.source.x;

            s->clamp = 1;
            s->limit = range(0, CANVAS_W + 4);
            s->phase = (uint32_t) range(-6 * (int) s->denominator, 2 * (int) s->denominator);
        }
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        compare("held phase", &op);
    }
    summary("held phase");

    for (int convert = 0; convert < 2; convert++) {
        randomize(vram, 256);
        memset(vram + 256, 0, 32);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = convert ? GFX3D_CONVERT_CHANNELS : GFX3D_CONVERT_BYTES;
        op.source.x                    = (gfx3d_step_t) { 0x80000000u, 0x10000, 0x10000, 100000, 1 };
        op.rects                       = &row;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        for (int x = 0; x < 8; x++)
            CHECK(!memcmp(vram + 256 + 4 * x, vram, 4));
    }
}

/* Channels of under 8 bits widened with zero low bits: random stretches that convert, of every format, nearest and
   linear, against the reference; and a white RGB565 texel, its alpha kept. */
static void
test_zero_extend(void)
{
    static const gfx3d_blit_rect_t px = { 0, 0, 1, 1, 0, 0, 0, 0 };
    gfx3d_blit_t                   op;
    uint32_t                       got;

    randomize(vram, VRAM);
    for (int i = 0; i < 800; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, rgb_formats[i % RGB_FORMATS]);
        random_stretch(&op, format);
        op.source.convert     = GFX3D_CONVERT_CHANNELS;
        op.source.zero_extend = !(i % 4) ? 0 : 1;
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        if (i % 2) /* blended: in rows, or as any blit */
            random_blend(&op.blend);
        compare("zero extend", &op);
    }
    summary("zero extend");

    for (int zero = 0; zero < 2; zero++) {
        static const gfx3d_format_t from[2]   = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB4444 };
        static const uint32_t       want[2][2] = { { 0xffffffffu, 0xfff8fcf8u }, { 0xffffffffu, 0xfff0f0f0u } };

        for (int f = 0; f < 2; f++) {
            vram[0] = vram[1] = 0xff;
            gfx3d_blit_reset(&op);
            op.dst.format                  = GFX3D_FMT_ARGB8888;
            op.dst.buffer.offset           = 64;
            op.dst.buffer.pitch            = 64;
            op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface.format       = from[f];
            op.source.surface.buffer.pitch = 64;
            op.source.convert              = GFX3D_CONVERT_CHANNELS;
            op.source.zero_extend          = zero;
            op.rects                       = &px;
            op.rect_count                  = 1;
            gfx3d_blit_memory(&vram_mem, &op);
            memcpy(&got, vram + 64, 4);
            CHECK(got == want[f][zero]);
        }
    }
}

/* A linear filter by fewer bits, and rows first: random stretches of every format by 1 to 8 bits, either way, against
   the reference; and the ATI Mach64 scaler's filter, transcribed: 4-bit coefficients, (a (16 - c) + b c + 8) >> 4,
   between the rows and then between those, of 16.16 accumulators. */
static void
test_filter_weights(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 800; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];

        random_blit(&op, format);
        random_stretch(&op, (i % 5) ? format : formats[next() % FORMATS]);
        op.source.filter      = GFX3D_FILTER_LINEAR;
        op.source.weight_bits = (unsigned int) range(0, 13); /* past 8 at times, which weighs as 8 */
        op.source.rows_first  = next() % 2;
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        compare("filter weights", &op);
    }
    summary("filter weights");

    for (int n = 0; n < 2000; n++) {
        static const gfx3d_blit_rect_t r = { 0, 0, 1, 1, 0, 0, 0, 0 };
        uint32_t                       t[4];
        uint32_t                       expected = 0;
        uint32_t                       got;
        const uint32_t                 hacc = (uint32_t) next() & 0xffff; /* the fractions; texels 0 and 1 */
        const uint32_t                 vacc = (uint32_t) next() & 0xffff;
        const unsigned int             hc   = (hacc >> 12) & 15;
        const unsigned int             vc   = (vacc >> 12) & 15;

        for (int k = 0; k < 4; k++)
            t[k] = (uint32_t) next();
        for (int c = 0; c < 32; c += 8) { /* mach64_scaler_lerp4 between the rows, then between those */
            const uint32_t left  = ((((t[0] >> c) & 0xff) * (16 - vc) + ((t[2] >> c) & 0xff) * vc + 8) >> 4);
            const uint32_t right = ((((t[1] >> c) & 0xff) * (16 - vc) + ((t[3] >> c) & 0xff) * vc + 8) >> 4);

            expected |= ((left * (16 - hc) + right * hc + 8) >> 4) << c;
        }
        memcpy(vram, &t[0], 4); /* texels (0, 0) and (1, 0), and (0, 1) and (1, 1) a row of 16 bytes on */
        memcpy(vram + 4, &t[1], 4);
        memcpy(vram + 16, &t[2], 4);
        memcpy(vram + 20, &t[3], 4);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 16;
        op.source.filter               = GFX3D_FILTER_LINEAR;
        op.source.round                = 1;
        op.source.weight_bits          = 4;
        op.source.rows_first           = 1;
        op.source.x                    = (gfx3d_step_t) { hacc, 0, 65536, INT32_MAX, 0 };
        op.source.y                    = (gfx3d_step_t) { vacc, 0, 65536, INT32_MAX, 0 };
        op.rects                       = &r;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 256, 4);
        if (got != expected) {
            fprintf(stderr, "scaler filter: %08x %08x %08x %08x at %04x, %04x: %08x, not %08x\n", t[0], t[1], t[2], t[3], hacc, vacc, got,
                    expected);
            failures++;
            break;
        }
    }
}

/* MPEG-2's half-pel prediction (ISO/IEC 13818-2, 7.6.4; the ATI Rage 128's motion compensation): a LINEAR source with
   round and round_once weighs four taps in one sum, (a + b + c + d + 2) / 4 at a half each way and (a + b + 1) / 2 at
   a half one way. Round alone keeps its two roundings, pinned at quarters and halves, as NVIDIA's scaled image takes
   them. And an average with average_round is (S + D + 1) / 2, without it (S + D) / 2. */
static void
test_mpeg_rounding(void)
{
    static const gfx3d_blit_rect_t r = { 0, 0, 1, 1, 0, 0, 0, 0 };
    static const struct {
        uint8_t  t[4]; /* each channel of texels (0, 0), (1, 0), (0, 1) and (1, 1) */
        uint32_t x, y; /* the phases, of 65536 */
        int      once;
        uint8_t  want;
    } cases[] = {
        { { 0, 0, 0, 1 },       0x8000, 0x8000, 1, 0   },
        { { 0, 0, 0, 1 },       0x8000, 0x8000, 0, 1   }, /* 0 along the top row, 1 along the other, then 1 */
        { { 1, 2, 3, 5 },       0x8000, 0x8000, 1, 3   },
        { { 10, 21, 0, 0 },     0x8000, 0,      1, 16  },
        { { 10, 0, 21, 0 },     0,      0x8000, 1, 16  },
        { { 0, 100, 200, 255 }, 0x4000, 0x4000, 0, 72  },
        { { 0, 100, 200, 255 }, 0x8000, 0x4000, 0, 95  },
        { { 0, 100, 200, 255 }, 0x4000, 0x8000, 0, 120 },
        { { 0, 100, 200, 255 }, 0xc000, 0xc000, 0, 200 },
        { { 0, 100, 200, 255 }, 0x8000, 0x8000, 0, 139 },
    };
    gfx3d_blit_t op;
    uint32_t     got;

    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        for (int n = 0; n < 4; n++) { /* texels (0, 0) and (1, 0), and (0, 1) and (1, 1) a row of 16 bytes on */
            const uint32_t v = cases[k].t[n] * 0x01010101u;

            memcpy(vram + (n & 1) * 4 + (n >> 1) * 16, &v, 4);
        }
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 16;
        op.source.filter               = GFX3D_FILTER_LINEAR;
        op.source.round                = 1;
        op.source.round_once           = cases[k].once;
        op.source.x                    = (gfx3d_step_t) { cases[k].x, 0, 65536, INT32_MAX, 0 };
        op.source.y                    = (gfx3d_step_t) { cases[k].y, 0, 65536, INT32_MAX, 0 };
        op.rects                       = &r;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 256, 4);
        if (got != cases[k].want * 0x01010101u) {
            fprintf(stderr, "MPEG rounding case %zu: %08x, not %08x\n", k, got, cases[k].want * 0x01010101u);
            failures++;
        }
    }

    for (int round = 0; round < 2; round++) {
        const uint32_t ground = 0x02020202;

        memcpy(vram + 256, &ground, 4);
        gfx3d_blit_reset(&op);
        op.dst.format        = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset = 256;
        op.dst.buffer.pitch  = 64;
        op.source.kind       = GFX3D_BLIT_SRC_SOLID;
        op.source.value      = 0x01020304;
        op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
        op.average_breaks    = 0x00808080; /* a channel a run */
        op.average_round     = round;
        op.rects             = &r;
        op.rect_count        = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 256, 4);
        if (got != (round ? 0x02020303u : 0x01020203u)) {
            fprintf(stderr, "average, round %d: %08x\n", round, got);
            failures++;
        }
    }
}

/* The ATI Mach64's YUV matrix (vid_ati_mach64.h, mach64_y2r), not all 9300 */
static const gfx3d_yuv_matrix_t mach64_y2r = {
    .coef   = { { 72, 0, 200 }, { 72, -25, -52 }, { 72, 128, 0 } },
    .offset = { -418 * 64,      136 * 64,         -274 * 64      },
    .shift  = 6
};

/* A random YUV_FILTERED source of a 4:2:2 format, its chroma at steps of its own. */
static void
random_yuv_filtered(gfx3d_blit_t *op)
{
    random_stretch(op, (next() % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY);
    op->source.convert       = GFX3D_CONVERT_YUV_FILTERED;
    op->source.weight_bits   = (unsigned int) range(0, 9);
    op->source.rows_first    = next() % 2;
    op->source.signed_chroma = next() % 2;
    random_step(&op->source.chroma_x);
    if (next() % 2)
        op->source.yuv = mach64_y2r;
    else
        random_matrix(&op->source.yuv);
}

/* YUV filtered before conversion: random 4:2:2 sources at random steps, their chroma at its own, by every weighing
   and order, signed or not, nearest or linear, blended at times, into every RGB format, against the reference, and
   YUV_FILTERED of an RGB source as CHANNELS; and the ATI Mach64 scaler's sample of 4:2:2 pairs, transcribed: Y between the rows then the
   columns, U and V the same about 0 at the chroma's own accumulator, 4-bit coefficients, through its matrix. */
static void
test_yuv_filtered(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 800; i++) {
        random_blit(&op, rgb_formats[i % RGB_FORMATS]); /* into the formats colours pack to */
        if (i % 8)
            random_yuv_filtered(&op);
        else { /* an RGB source, which converts as CHANNELS */
            random_stretch(&op, GFX3D_FMT_RGB565);
            op.source.convert = GFX3D_CONVERT_YUV_FILTERED;
        }
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        if (!(i % 4)) { /* blended, at times nearest into a plain store, as the blend path would take it */
            op.blend.enable = 1;
            random_blend(&op.blend);
            if ((i % 8) == 4) {
                op.source.filter  = GFX3D_FILTER_NEAREST;
                op.outcome[0].rop = 0xcc;
            }
        }
        compare("yuv filtered", &op);
    }
    summary("yuv filtered");

    for (int n = 0; n < 2000; n++) {
        static const gfx3d_blit_rect_t r         = { 0, 0, 1, 1, 0, 0, 0, 0 };
        const int                      yuyv      = n % 2;
        const int                      signed_uv = (n >> 1) % 2;
        const uint32_t                 hacc      = (uint32_t) next() % (2 << 16); /* pixel 0 or 1, the next on */
        const uint32_t                 vacc      = (uint32_t) next() & 0xffff;
        const uint32_t                 uvacc     = (uint32_t) next() & 0xffff; /* pair 0, the next 1 */
        const int                      x         = (int) (hacc >> 16);
        const unsigned int             hf        = (hacc >> 12) & 15;
        const unsigned int             vf        = (vacc >> 12) & 15;
        const unsigned int             cf        = (uvacc >> 12) & 15;
        uint8_t                        rows[2][8];
        int                            yy[4];
        int                            cu[4];
        int                            cv[4];
        int                            luma;
        int                            c[2];
        uint32_t                       expected = 0xff000000;
        uint32_t                       got;

        for (int k = 0; k < 16; k++)
            rows[k / 8][k % 8] = (uint8_t) next();
        /* the transcription's taps: Y at (x, 0), (x + 1, 0), (x, 1), (x + 1, 1); chroma of pairs 0 and 1 of both rows */
        for (int k = 0; k < 4; k++) {
            const int      px = x + (k & 1);
            const int      ry = k >> 1;
            const uint8_t *pr = rows[ry] + (k & 1) * 4; /* pair k & 1 */

            yy[k] = yuyv ? rows[ry][px * 2] : rows[ry][px * 2 + 1];
            cu[k] = yuyv ? pr[1] : pr[0];
            cv[k] = yuyv ? pr[3] : pr[2];
            cu[k] = signed_uv ? (int) (int8_t) cu[k] : (cu[k] - 128);
            cv[k] = signed_uv ? (int) (int8_t) cv[k] : (cv[k] - 128);
        }
        /* mach64_scaler_lerp4 and _lerp4_signed, between the rows, then the columns */
#define LERP4(a, b, k)  (((a) * (16 - (int) (k)) + (b) * (int) (k) + 8) >> 4)
#define SLERP4(a, b, k) ((((a) * (16 - (int) (k)) + (b) * (int) (k)) >= 0) ? ((((a) * (16 - (int) (k)) + (b) * (int) (k)) + 8) / 16) \
                                                                           : -((-((a) * (16 - (int) (k)) + (b) * (int) (k)) + 8) / 16))
        luma = LERP4(LERP4(yy[0], yy[2], vf), LERP4(yy[1], yy[3], vf), hf);
        c[0] = SLERP4(SLERP4(cu[0], cu[2], vf), SLERP4(cu[1], cu[3], vf), cf);
        c[1] = SLERP4(SLERP4(cv[0], cv[2], vf), SLERP4(cv[1], cv[3], vf), cf);
#undef LERP4
#undef SLERP4
        for (int ch = 0; ch < 3; ch++) { /* mach64_y2r_rgb */
            const int sum = mach64_y2r.coef[ch][0] * luma + mach64_y2r.coef[ch][1] * (c[0] + 128) + mach64_y2r.coef[ch][2] * (c[1] + 128)
                + mach64_y2r.offset[ch];
            const int v = (sum < 0) ? 0 : (sum >> mach64_y2r.shift);

            expected |= (uint32_t) ((v > 255) ? 255 : v) << (16 - 8 * ch);
        }
        memcpy(vram, rows[0], 8);
        memcpy(vram + 16, rows[1], 8);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = yuyv ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY;
        op.source.surface.buffer.pitch = 16;
        op.source.filter               = GFX3D_FILTER_LINEAR;
        op.source.convert              = GFX3D_CONVERT_YUV_FILTERED;
        op.source.round                = 1;
        op.source.weight_bits          = 4;
        op.source.rows_first           = 1;
        op.source.signed_chroma        = signed_uv;
        op.source.yuv                  = mach64_y2r;
        op.source.x                    = (gfx3d_step_t) { hacc, 0, 65536, INT32_MAX, 0 };
        op.source.y                    = (gfx3d_step_t) { vacc, 0, 65536, INT32_MAX, 0 };
        op.source.chroma_x             = (gfx3d_step_t) { uvacc, 0, 65536, INT32_MAX, 0 };
        op.rects                       = &r;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 256, 4);
        if (got != expected) {
            fprintf(stderr, "scaler 4:2:2 sample, %s, %ssigned: %08x, not %08x\n", yuyv ? "YUYV" : "UYVY", signed_uv ? "" : "un", got,
                    expected);
            failures++;
            break;
        }
    }
}

/* Keys on the filter's taps, and alpha masks: random surfaces of the formats a key compares, CI8 by its index through
   a palette, 4:2:2 and AYUV8888 under YUV_FILTERED with signed chroma or not, nearest or linear, under EQUAL, NOT_EQUAL
   and RANGE keys whose match stores nothing or a raster operation, against the reference. Then the ATI Mach64 scaler's
   key on texels, transcribed: any of the four taps, or the nearest by the 4-bit fractions (NEAREST_TEX_VIS), on their
   colours; and an alpha mask's dropped and opaque pixels. */
static void
test_key_taps(void)
{
    static const gfx3d_format_t from[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_ARGB4444, GFX3D_FMT_ARGB8888,
                                           GFX3D_FMT_CI8,    GFX3D_FMT_YUYV,     GFX3D_FMT_UYVY,     GFX3D_FMT_AYUV8888 };
    static uint32_t             palette[256];
    gfx3d_blit_t                op;

    randomize(vram, VRAM);
    for (int k = 0; k < 256; k++)
        palette[k] = next();
    for (int i = 0; i < 1600; i++) {
        const gfx3d_format_t f = from[i % 8];

        /* into the formats colours pack to, and 4:2:2 */
        random_blit(&op, (i % 3) ? rgb_formats[i % RGB_FORMATS] : ((next() % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY));
        if ((f == GFX3D_FMT_YUYV) || (f == GFX3D_FMT_UYVY)) {
            random_yuv_filtered(&op);
            place(&op.source.surface, f, (next() % 4) ? 0 : (int) (1 + next() % 2));
            op.source.convert = (next() % 3) ? GFX3D_CONVERT_YUV_FILTERED : GFX3D_CONVERT_CHANNELS;
        } else {
            random_stretch(&op, f);
            op.source.convert = (next() % 4) ? GFX3D_CONVERT_CHANNELS : GFX3D_CONVERT_BYTES;
            if (f == GFX3D_FMT_AYUV8888) {
                op.source.convert       = (next() % 2) ? GFX3D_CONVERT_YUV_FILTERED : GFX3D_CONVERT_CHANNELS;
                op.source.signed_chroma = next() % 2;
                random_matrix(&op.source.yuv);
            }
        }
        op.source.palette    = palette;
        op.source.key_taps   = (i % 5) ? (gfx3d_key_taps_t) (1 + next() % 2) : GFX3D_KEY_TAPS_NONE;
        op.source.alpha_mask = (gfx3d_alpha_mask_t) (next() % 4);
        switch (next() % 3) {
            case 0:
                random_range(&op.source_key, GFX3D_FMT_ARGB8888);
                break;
            default:
                op.source_key.mode = (next() % 2) ? GFX3D_KEY_EQUAL : GFX3D_KEY_NOT_EQUAL;
                op.source_key.mask = (1u << (next() % 24)) | (1u << (next() % 24));
                op.source_key.key  = next();
                break;
        }
        /* the match storing nothing, a raster operation, or K itself, which shows which tap it is */
        op.outcome[2]           = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 3), (uint8_t) next() };
        op.xor_value            = next();
        op.source.key_converted = next() % 2;
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        if (!(i % 4)) {
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        compare("key taps", &op);
    }
    summary("key taps");

    for (int n = 0; n < 2000; n++) {
        const int      nearest = n % 2;
        const int      equal   = (n >> 1) % 2;
        const uint32_t hacc    = (uint32_t) next() & 0xffff; /* texel 0, the next 1 */
        const uint32_t vacc    = (uint32_t) next() & 0xffff;
        const unsigned int hf  = (hacc >> 12) & 15;
        const unsigned int vf  = (vacc >> 12) & 15;
        const uint32_t key     = next() & 0xffffff;
        const uint32_t mask    = (n % 5) ? ((1u << (next() % 24)) | (1u << (next() % 24))) : 0xffffff;
        const uint32_t d       = next();
        uint32_t       t[4]; /* the taps: (0, 0), (1, 0), (0, 1), (1, 1) */
        int            p[4];
        int            inhibits = 0;
        uint32_t       expected = 0;
        uint32_t       got;

        for (int k = 0; k < 4; k++) {
            t[k] = next();
            if (!(next() % 3)) /* matching at times */
                t[k] = (t[k] & ~mask) | (key & mask);
            /* mach64_3d_texel_key_match: (r << 16 | g << 8 | b) & mask against the key's, CLR_CMP_FN 5 (==) or 4 (!=) */
            p[k] = equal ? ((t[k] & mask) == (key & mask)) : ((t[k] & mask) != (key & mask));
        }
        /* mach64_scaler_source_inhibits */
        if (nearest)
            inhibits = (vf >= 8) ? ((hf >= 8) ? p[3] : p[2]) : ((hf >= 8) ? p[1] : p[0]);
        else
            inhibits = p[0] || p[1] || p[2] || p[3];
#define LERP4(a, b, k) (((a) * (16 - (int) (k)) + (b) * (int) (k) + 8) >> 4)
        for (unsigned int sh = 0; sh < 32; sh += 8) { /* rows first, then the columns */
            const int c00 = (int) ((t[0] >> sh) & 0xff);
            const int c10 = (int) ((t[1] >> sh) & 0xff);
            const int c01 = (int) ((t[2] >> sh) & 0xff);
            const int c11 = (int) ((t[3] >> sh) & 0xff);

            expected |= (uint32_t) LERP4(LERP4(c00, c01, vf), LERP4(c10, c11, vf), hf) << sh;
        }
#undef LERP4
        expected = inhibits ? d : expected;
        memcpy(vram, &t[0], 8);
        memcpy(vram + 16, &t[2], 8);
        memcpy(vram + 256, &d, 4);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 16;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.source.filter               = GFX3D_FILTER_LINEAR;
        op.source.round                = 1;
        op.source.weight_bits          = 4;
        op.source.rows_first           = 1;
        op.source.x                    = (gfx3d_step_t) { hacc, 0, 65536, 1, 1 };
        op.source.y                    = (gfx3d_step_t) { vacc, 0, 65536, 1, 1 };
        op.source.key_taps             = nearest ? GFX3D_KEY_TAPS_HEAVIEST : GFX3D_KEY_TAPS_ANY;
        op.source_key.mode             = equal ? GFX3D_KEY_EQUAL : GFX3D_KEY_NOT_EQUAL;
        op.source_key.key              = key;
        op.source_key.mask             = mask;
        op.outcome[2].action           = GFX3D_BLIT_STORE_NOTHING;
        op.outcome[3].action           = GFX3D_BLIT_STORE_NOTHING;
        rects[0]                       = (gfx3d_blit_rect_t) { 0, 0, 1, 1, 0, 0, 0, 0 };
        op.rects                       = rects;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 256, 4);
        if (got != expected) {
            fprintf(stderr, "scaler texel key, %s, CLR_CMP_FN %d: %08x, not %08x\n", nearest ? "nearest" : "any", equal ? 5 : 4, got,
                    expected);
            failures++;
            break;
        }
    }

    for (int n = 0; n < 300; n++) { /* each pixel's own texel, its alpha's lowest bit dropping it or making it opaque, or
                                        an alpha of 0 dropping it */
        static const uint32_t alphas[4] = { 0x00, 0x01, 0x02, 0xff };
        const int             opaque    = (n % 3) == 1;
        const int             zero      = (n % 3) == 2;
        uint32_t              t[8];
        uint32_t              d[8];

        for (int k = 0; k < 8; k++) {
            t[k] = next();
            d[k] = next();
            if (zero)
                t[k] = (t[k] & 0x00ffffff) | (alphas[(n / 3 + k) % 4] << 24);
        }
        memcpy(vram, t, sizeof(t));
        memcpy(vram + 256, d, sizeof(d));
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.source.alpha_mask           = opaque ? GFX3D_ALPHA_MASK_OPAQUE : (zero ? GFX3D_ALPHA_MASK_DROP_ZERO : GFX3D_ALPHA_MASK_DROP);
        if (opaque) { /* S by its alpha over D, the alpha 0 but where the mask makes it FFh */
            op.blend.enable         = 1;
            op.blend.src            = GFX3D_BLEND_SRC_ALPHA;
            op.blend.dst            = GFX3D_BLEND_INV_SRC_ALPHA;
            op.blend.alpha.a.source = GFX3D_SOURCE_ITERATED;
        }
        rects[0]      = (gfx3d_blit_rect_t) { 0, 0, 8, 1, 0, 0, 0, 0 };
        op.rects      = rects;
        op.rect_count = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        for (int k = 0; k < 8; k++) {
            const uint32_t set  = zero ? (t[k] >> 24) : ((t[k] >> 24) & 1);
            const uint32_t want = opaque ? (set ? (0xff000000 | t[k]) : d[k]) : (set ? t[k] : d[k]);
            uint32_t       got;

            memcpy(&got, vram + 256 + 4 * k, 4);
            if ((got & (opaque ? 0x00ffffff : 0xffffffff)) != (want & (opaque ? 0x00ffffff : 0xffffffff))) {
                fprintf(stderr, "alpha mask, %s, texel %08x over %08x: %08x, not %08x\n",
                        opaque ? "opaque" : (zero ? "drop zero" : "drop"), t[k], d[k], got, want);
                failures++;
                n = 300;
                break;
            }
        }
    }

    for (int n = 0; n < 50; n++) { /* CI8 texels by their palette entries' alpha: 0 drops the pixel, 1, 2 and FFh keep it */
        static const uint32_t alphas[4] = { 0x00, 0x01, 0x02, 0xff };
        uint8_t               t[8];
        uint32_t              d[8];

        for (int k = 0; k < 256; k++)
            palette[k] = (next() & 0x00ffffff) | (alphas[(k + n) % 4] << 24);
        for (int k = 0; k < 8; k++) {
            t[k] = (uint8_t) next();
            d[k] = next();
        }
        memcpy(vram, t, sizeof(t));
        memcpy(vram + 256, d, sizeof(d));
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_CI8;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.source.palette              = palette;
        op.source.alpha_mask           = GFX3D_ALPHA_MASK_DROP_ZERO;
        rects[0]                       = (gfx3d_blit_rect_t) { 0, 0, 8, 1, 0, 0, 0, 0 };
        op.rects                       = rects;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        for (int k = 0; k < 8; k++) {
            const uint32_t want = (palette[t[k]] >> 24) ? palette[t[k]] : d[k];
            uint32_t       got;

            memcpy(&got, vram + 256 + 4 * k, 4);
            if (got != want) {
                fprintf(stderr, "alpha mask, drop zero, CI8 %02x of %08x over %08x: %08x, not %08x\n", t[k], palette[t[k]],
                        d[k], got, want);
                failures++;
                n = 50;
                break;
            }
        }
    }
}

/* A colour reduced into its destination as a span state with the same fields reduces it: rows of ARGB8888 texels copied
   by CHANNELS, and gradients, blended at times, into the formats a dither reaches, by every dither kind and matrix, a
   red limit, X error diffusion from a carry of the caller's or the blit's own, a reset of each row, and rounding;
   against the same colours drawn as spans of a pixel each, their carry the same, its errors left alike. */
static void
test_reduce(void)
{
    static const gfx3d_format_t into[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555, GFX3D_FMT_RGB332, GFX3D_FMT_ARGB4444 };
    static const gfx3d_blend_t  factors[][2] = {
        { GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA }, { GFX3D_BLEND_ONE, GFX3D_BLEND_ONE }, { GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_ZERO }
    };
    gfx3d_memory_t oracle_mem = vram_mem;

    oracle_mem.base = expected_vram;
    randomize(vram, VRAM);
    for (int n = 0; n < 3000; n++) {
        const gfx3d_format_t format   = into[n % 5];
        const unsigned int   bytes    = gfx3d_bytes_per_pixel(format);
        const int            w        = range(1, 13);
        const int            x0       = range(0, 20);
        const int            y        = range(0, 4);
        const int            gradient = (n % 4) == 3;
        const int            blend    = !gradient && !(next() % 3);
        const int            own      = !(next() % 4); /* the blit's own carry, from no error */
        gfx3d_dither_carry_t carry;
        gfx3d_dither_carry_t span_carry;
        gfx3d_fixed_span_t   spans[12];
        gfx3d_state_t        st;
        gfx3d_blit_t         op;
        gfx3d_blit_rect_t    r = { x0, y, x0 + w, y + 1, 0, 0, 0, 0 };

        gfx3d_blit_reset(&op);
        op.dst.format        = format;
        op.dst.buffer.offset = 4096;
        op.dst.buffer.pitch  = 64 * bytes;
        op.reduce.dither     = (gfx3d_dither_kind_t) (next() % 5);
        op.reduce.matrix     = (gfx3d_dither_matrix_t) (next() % 3);
        op.reduce.red_max    = (format == GFX3D_FMT_RGB332) && (next() % 2) ? (uint8_t) range(1, 7) : 0;
        op.reduce.diffuse    = !(next() % 3);
        op.reduce.diffuse_row_reset = next() % 2;
        op.reduce.round      = next() % 2;
        if (!op.reduce.diffuse && (op.reduce.dither == GFX3D_DITHER_NONE) && !op.reduce.round)
            op.reduce.round = 1; /* a reduce that does something */
        memset(&carry, 0, sizeof(carry));
        carry.valid  = next() % 2;
        carry.y      = range(0, 4);
        carry.err[0] = range(-8, 9);
        carry.err[1] = range(-8, 9);
        carry.err[2] = range(-8, 9);
        span_carry   = own ? (gfx3d_dither_carry_t) { 0 } : carry;
        op.carry     = own ? NULL : &carry;
        if (gradient) {
            op.source.kind = GFX3D_BLIT_SRC_GRADIENT;
            for (int c = 0; c < 4; c++) {
                op.source.start[c]   = (int64_t) range(0, 256) << 16;
                op.source.slope_x[c] = range(-0x60000, 0x60000);
            }
        } else {
            op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface.format       = GFX3D_FMT_ARGB8888;
            op.source.surface.buffer.pitch = 256;
            op.source.convert              = GFX3D_CONVERT_CHANNELS;
            r.src_x                        = range(0, 40);
            r.src_y                        = range(0, 8);
        }
        if (blend) {
            const int k = (int) (next() % 3);

            op.blend.enable = 1;
            op.blend.src    = factors[k][0];
            op.blend.dst    = factors[k][1];
        }
        op.rects      = &r;
        op.rect_count = 1;

        /* the same colours as spans of a pixel each, through a span state reducing as the blit does */
        gfx3d_state_reset(&st);
        st.color_format           = format;
        st.color_buffer           = op.dst.buffer;
        st.clip_right             = 1024;
        st.clip_bottom            = 1024;
        st.span_color             = (gfx3d_fixed_rule_t) { 16, 9, 8 };
        st.dither                 = op.reduce.dither;
        st.dither_matrix          = op.reduce.matrix;
        st.dither_red_max         = op.reduce.red_max;
        st.span_diffuse           = op.reduce.diffuse;
        st.span_diffuse_row_reset = op.reduce.diffuse_row_reset;
        st.round                  = op.reduce.round;
        st.blend                  = blend;
        st.blend_src              = op.blend.src;
        st.blend_dst              = op.blend.dst;
        st.blend_op               = GFX3D_BLEND_OP_ADD;
        st.blend_product          = GFX3D_PRODUCT_ROUND;
        for (int k = 0; k < w; k++) {
            uint32_t c = 0;

            if (gradient)
                for (int ch = 0; ch < 4; ch++)
                    c |= (uint32_t) ref_clamp255(floor_div(op.source.start[ch] + (int64_t) op.source.slope_x[ch] * k, 65536)) << (24 - 8 * ch);
            else
                memcpy(&c, vram + r.src_y * 256 + (r.src_x + k) * 4, 4);
            memset(&spans[k], 0, sizeof(spans[k]));
            spans[k].y    = y;
            spans[k].x    = x0 + k;
            spans[k].n    = 1;
            spans[k].a.at = (int64_t) (c >> 24) << 16;
            spans[k].r.at = (int64_t) ((c >> 16) & 0xff) << 16;
            spans[k].g.at = (int64_t) ((c >> 8) & 0xff) << 16;
            spans[k].b.at = (int64_t) (c & 0xff) << 16;
        }
        memcpy(expected_vram, vram, VRAM);
        gfx3d_draw_fixed_spans(&oracle_mem, &st, spans, (unsigned int) w, &span_carry);
        gfx3d_blit_memory(&vram_mem, &op);
        if (memcmp(vram + 4096 + y * 64 * bytes, expected_vram + 4096 + y * 64 * bytes, (size_t) 64 * bytes)
            || (!own && memcmp(&carry, &span_carry, sizeof(carry)))) {
            fprintf(stderr, "reduce case %d: format %d, dither %d matrix %d red %d diffuse %d reset %d round %d, %s, blend %d: not as spans reduce\n", n,
                    format, op.reduce.dither, op.reduce.matrix, op.reduce.red_max, op.reduce.diffuse, op.reduce.diffuse_row_reset,
                    op.reduce.round, gradient ? "gradient" : "copy", blend);
            failures++;
            if (failures > 8)
                break;
        }
        cases++;
    }
    summary("reduce");
}

/* The ATI Mach64 scaler's RGB to YUV, as vid_ati_mach64_3d.c's mach64_scaler_rgb_to_yuv converts: y = (77 r + 150 g
   + 29 b + 128) >> 8, u = (((b - y) * 144) >> 8) + 128 and v = (((r - y) * 183) >> 8) + 128, clamped. */
static const gfx3d_rgb_yuv_matrix_t mach64_r2y = {
    .coef   = { { 77, 150, 29, 0 }, { 0, 0, 144, -144 }, { 183, 0, 0, -183 } },
    .offset = { 128, 32768, 32768 },
    .shift  = 8
};

static void random_source_key(gfx3d_blit_t *op, gfx3d_blit_action_t action, uint8_t rop);

/* An RGB to YUV matrix: the Mach64's, BT.601 (all zero), or any. */
static void
random_rgb_yuv(gfx3d_rgb_yuv_matrix_t *m)
{
    memset(m, 0, sizeof(gfx3d_rgb_yuv_matrix_t));
    switch (next() % 3) {
        case 0:
            *m = mach64_r2y;
            break;
        case 1:
            break;
        default:
            for (int c = 0; c < 3; c++) {
                for (int k = 0; k < 4; k++)
                    m->coef[c][k] = range(-300, 300);
                m->offset[c] = range(-70000, 70000);
            }
            m->shift = (unsigned int) range(0, 13);
            break;
    }
}

/* Into YUYV and UYVY: random blits of every source into 4:2:2, against the reference. Colours of RGB surfaces, of
   gradients and of AYUV8888 through to_yuv, BT.601 or any; YUV_FILTERED's Y, U and V through; the rest as bytes;
   under keys, raster operations, averages, blends and RGB10, which 4:2:2 does not take. Then BT.601's white and black,
   and the ATI Mach64 scaler's writes, transcribed: an RGB pixel's Y and its U or V by its place, copied or averaged
   byte by byte (DP_MIX 17h), and 4:2:2 through, a pair's pixels at one chroma sample. */
/* Y8 destinations under a to_yuv not all zero, which store the Y of a colour: random sources that convert and
   gradients, keyed, blended and averaged, against the reference; and a colour's green by a matrix of it, and its Y as
   gfx3d_pack_color packs Y8 under a to_yuv all zero. */
static void
test_y8_destination(void)
{
    static const gfx3d_blit_rect_t      px    = { 0, 0, 1, 1, 0, 0, 0, 0 };
    static const gfx3d_rgb_yuv_matrix_t green = { .coef = { { 0, 256, 0, 0 } }, .shift = 8 };
    static const gfx3d_rgb_yuv_matrix_t zero;
    gfx3d_blit_t                        op;

    randomize(vram, VRAM);
    for (int i = 0; i < 1200; i++) {
        random_blit(&op, GFX3D_FMT_Y8);
        switch (i % 4) {
            case 0:
            case 1:
                random_stretch(&op, rgb_formats[next() % RGB_FORMATS]);
                op.source.convert = GFX3D_CONVERT_CHANNELS;
                break;
            case 2:
                random_yuv_filtered(&op);
                break;
            default:
                random_source(&op, GFX3D_BLIT_SRC_GRADIENT, 0);
                break;
        }
        do
            random_rgb_yuv(&op.to_yuv);
        while (!memcmp(&op.to_yuv, &zero, sizeof(zero)));
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        random_source_key(&op, GFX3D_BLIT_STORE_KEY_XOR, 0);
        op.source.key_converted   = !(next() % 3);
        op.source.key_after_blend = !(next() % 5);
        if (!(i % 4)) {
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        if (!(i % 7))
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
        compare("y8 destination", &op);
    }
    summary("y8 destination");

    for (int matrix = 0; matrix < 2; matrix++) {
        const uint32_t s = 0xff123456;

        memcpy(vram, &s, 4);
        vram[64] = 0;
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_Y8;
        op.dst.buffer.offset           = 64;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.to_yuv                      = matrix ? green : zero;
        op.rects                       = &px;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        CHECK(vram[64] == (matrix ? 0x34 : gfx3d_pack_color(GFX3D_FMT_Y8, s)));
    }
}

static void
test_yuv_destination(void)
{
    gfx3d_blit_t                        op;
    static const gfx3d_rgb_yuv_matrix_t zero;

    randomize(vram, VRAM);
    for (int i = 0; i < 1200; i++) {
        random_blit(&op, (i % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY);
        switch (i % 6) {
            case 0:
            case 1:
                random_stretch(&op, rgb_formats[next() % RGB_FORMATS]);
                op.source.convert = GFX3D_CONVERT_CHANNELS;
                break;
            case 2:
                random_yuv_filtered(&op);
                break;
            case 3:
                random_stretch(&op, GFX3D_FMT_AYUV8888);
                op.source.convert = (next() % 2) ? GFX3D_CONVERT_YUV_FILTERED : GFX3D_CONVERT_CHANNELS;
                random_matrix(&op.source.yuv);
                break;
            case 4:
                random_source(&op, GFX3D_BLIT_SRC_GRADIENT, 0);
                break;
            default: /* as random_blit has it: bytes, mono bits or a value */
                break;
        }
        random_rgb_yuv(&op.to_yuv);
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        random_source_key(&op, GFX3D_BLIT_STORE_KEY_XOR, 0);
        op.source.key_converted = !(next() % 3);
        if (!(i % 4)) {
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        if (!(i % 7)) { /* each byte averaged */
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
            op.average_breaks    = 0x80;
        }
        if (!(i % 9))
            op.precision = GFX3D_BLIT_RGB10;
        compare("yuv destination", &op);
    }
    summary("yuv destination");

    CHECK(gfx3d_rgb_yuv(gfx3d_rgb_yuv_matrix_of(&zero), 0xffffffff) == 0xffeb8080);
    CHECK(gfx3d_rgb_yuv(gfx3d_rgb_yuv_matrix_of(&zero), 0x00000000) == 0x00108080);
    CHECK(gfx3d_rgb_yuv_matrix_of(&mach64_r2y) == &mach64_r2y);

    for (int n = 0; n < 2000; n++) {
        const int      yuyv    = n % 2;
        const int      x       = (n >> 1) % 2; /* the pixel, the first or second of its pair */
        const int      average = (n >> 2) % 2;
        const uint32_t argb    = next();
        const uint32_t d       = next() & 0xffff;
        const int      rr      = (argb >> 16) & 0xff;
        const int      gg      = (argb >> 8) & 0xff;
        const int      bb      = argb & 0xff;
        /* mach64_scaler_rgb_to_yuv, then mach64_scaler_write_pixel_yuv422's packing in VYUY's order (YVYU swaps each
           half's bytes) and mach64_scaler_mix_bytes */
        const int y       = (77 * rr + 150 * gg + 29 * bb + 128) >> 8;
        const int u       = (int) ref_clamp255(floor_div((bb - y) * 144, 256) + 128);
        const int v       = (int) ref_clamp255(floor_div((rr - y) * 183, 256) + 128);
        uint32_t  packed  = (uint32_t) y | ((uint32_t) (x ? v : u) << 8);
        uint32_t  expected;
        uint32_t  got;

        if (!yuyv)
            packed = ((packed & 0xff) << 8) | (packed >> 8);
        expected = average ? ((((packed & 0xff) + (d & 0xff)) >> 1) | ((((packed >> 8) + (d >> 8)) >> 1) << 8)) : packed;
        memcpy(vram, &argb, 4);
        vram[256 + 2 * x]     = (uint8_t) d;
        vram[256 + 2 * x + 1] = (uint8_t) (d >> 8);
        gfx3d_blit_reset(&op);
        op.dst.format                  = yuyv ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.to_yuv                      = mach64_r2y;
        if (average) {
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
            op.average_breaks    = 0x80;
        }
        rects[0]      = (gfx3d_blit_rect_t) { x, 0, x + 1, 1, 0, 0, 0, 0 };
        op.rects      = rects;
        op.rect_count = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        got = vram[256 + 2 * x] | ((uint32_t) vram[256 + 2 * x + 1] << 8);
        if (got != expected) {
            fprintf(stderr, "scaler RGB into %s, pixel %d, %s: %04x, not %04x\n", yuyv ? "YUYV" : "UYVY", x, average ? "averaged" : "copied",
                    got, expected);
            failures++;
            break;
        }
    }

    for (int n = 0; n < 2000; n++) {
        const int      yuyv   = n % 2;
        const int      x0     = range(0, 4); /* the row's first pixel, the first or the second of its pair */
        const int      width  = range(1, 6);
        const uint32_t h      = (uint32_t) next() % (4 << 16);
        const uint32_t h_inc  = (uint32_t) range(0, 3 << 16);
        const uint32_t uv     = (uint32_t) next() % (2 << 16);
        const uint32_t uv_inc = (uint32_t) range(0, 2 << 16);
        uint8_t        pairs[4][4];
        int            fail = 0;

        for (int k = 0; k < 16; k++)
            pairs[k / 4][k % 4] = (uint8_t) next();
        memcpy(vram, pairs, 16);
        memset(vram + 256, 0, 32);
        gfx3d_blit_reset(&op);
        op.dst.format                  = yuyv ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = op.dst.format;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_YUV_FILTERED;
        op.source.x                    = (gfx3d_step_t) { h, h_inc, 65536, 7, 1 };
        op.source.y                    = (gfx3d_step_t) { 0, 0, 65536, 0, 1 };
        op.source.chroma_x             = (gfx3d_step_t) { uv, uv_inc, 65536, 3, 1 };
        rects[0]                       = (gfx3d_blit_rect_t) { x0, 0, x0 + width, 1, 0, 0, 0, 0 };
        op.rects                       = rects;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        for (int dx = 0; dx < width; dx++) {
            /* mach64_scaler_draw, replicating: Y at HACC, the chroma at UV_HACC of the pair's first pixel, dx - 1 for a
               second, held to the source; both as stored, in VYUY's order */
            const int      xx     = x0 + dx;
            const int      pair   = (xx & 1) ? (dx - 1) : dx;
            const int64_t  hacc   = (int64_t) h + (int64_t) dx * h_inc;
            const int64_t  uvacc  = (int64_t) uv + (int64_t) pair * uv_inc;
            const int      sx     = (int) ((hacc >> 16) > 7 ? 7 : (hacc >> 16));
            const int      ux     = (int) ((uvacc < 0) ? 0 : (((uvacc >> 16) > 3) ? 3 : (uvacc >> 16)));
            const uint8_t *py     = pairs[sx >> 1];
            const uint8_t *pc     = pairs[ux];
            const int      luma   = yuyv ? py[(sx & 1) * 2] : py[(sx & 1) * 2 + 1];
            const int      chroma = yuyv ? pc[(xx & 1) ? 3 : 1] : pc[(xx & 1) ? 2 : 0];
            const uint32_t want   = yuyv ? ((uint32_t) luma | ((uint32_t) chroma << 8)) : ((uint32_t) chroma | ((uint32_t) luma << 8));
            const uint32_t got    = vram[256 + 2 * xx] | ((uint32_t) vram[256 + 2 * xx + 1] << 8);

            if (got != want) {
                fprintf(stderr, "scaler 4:2:2 through into %s, pixel %d of a row from %d: %04x, not %04x\n", yuyv ? "YUYV" : "UYVY", xx,
                        x0, got, want);
                fail = 1;
            }
        }
        if (fail) {
            failures++;
            break;
        }
    }
}

/* A residual of signed bytes on a surface that converts, at copy steps or any, in the memory drawn to or in its own:
   random blits of RGB and 4:2:2 sources into RGB and 4:2:2, blended and keyed at times, against the reference; and the
   ATI Rage XL's IDCT, transcribed: a residual added to each component of the scaled pixel and held, RGB or Y, U and V
   after the scaler's RGB to YUV. */
static void
test_residual(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 1200; i++) {
        random_blit(&op, (i % 3) ? rgb_formats[i % RGB_FORMATS] : ((i % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY));
        if (i % 4)
            random_stretch(&op, rgb_formats[next() % RGB_FORMATS]);
        else
            random_yuv_filtered(&op);
        /* a source of bytes, which takes no residual, at times */
        op.source.convert         = (i % 7) ? ((op.source.convert == GFX3D_CONVERT_BYTES) ? GFX3D_CONVERT_CHANNELS : op.source.convert)
                                            : GFX3D_CONVERT_BYTES;
        op.source.residual.enable = 1;
        place(&op.source.residual.surface, GFX3D_FMT_RGB565, (next() % 4) ? 0 : (int) (1 + next() % 2)); /* two bytes a texel */
        if ((i % 5) == 0) { /* the source in memory of its own, the residual in the memory drawn to */
            op.source.surface.buffer.offset %= OTHER / 2;
            op.source.surface.buffer.memory = &other_mem;
        } else if (next() % 3)
            op.source.residual.surface.buffer.memory = &other_mem;
        if (next() % 2) {
            random_step(&op.source.residual.x);
            random_step(&op.source.residual.y);
        }
        if (i % 3)
            op.outcome[0].rop = 0xcc;
        if (!(i % 4)) {
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        random_rgb_yuv(&op.to_yuv);
        compare("residual", &op);
    }
    summary("residual");

    for (int n = 0; n < 1000; n++) {
        const int      yuv = n % 2;
        uint32_t       t[8];
        int16_t        resid[8];
        gfx3d_blit_rect_t row = { 0, 0, 8, 1, 0, 0, 0, 0 };

        for (int k = 0; k < 8; k++) {
            t[k]     = next();
            resid[k] = (int16_t) range(-400, 400); /* an inter IDCT's, -256 to 255, and past it */
        }
        memcpy(vram, t, sizeof(t));
        memcpy(vram + 128, resid, sizeof(resid));
        memset(vram + 256, 0, 32);
        gfx3d_blit_reset(&op);
        op.dst.format                          = yuv ? GFX3D_FMT_YUYV : GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset                   = 256;
        op.dst.buffer.pitch                    = 64;
        op.source.kind                         = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format               = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch         = 64;
        op.source.convert                      = GFX3D_CONVERT_CHANNELS;
        op.source.residual.enable              = 1;
        op.source.residual.surface.buffer.offset = 128;
        op.source.residual.surface.buffer.pitch  = 64;
        op.to_yuv                              = mach64_r2y;
        op.rects                               = &row;
        op.rect_count                          = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        for (int k = 0; k < 8; k++) {
            /* mach64_scaler_add_residual on the pixel, RGB, or Y, U and V after mach64_scaler_rgb_to_yuv */
            int      c[3] = { (int) ((t[k] >> 16) & 0xff), (int) ((t[k] >> 8) & 0xff), (int) (t[k] & 0xff) };
            uint32_t want;
            uint32_t got;

            if (yuv) {
                const int y = (77 * c[0] + 150 * c[1] + 29 * c[2] + 128) >> 8;

                c[1] = (int) ref_clamp255(floor_div((c[2] - y) * 144, 256) + 128); /* U */
                c[2] = (int) ref_clamp255(floor_div(((int) ((t[k] >> 16) & 0xff) - y) * 183, 256) + 128); /* V */
                c[0] = y;
            }
            for (int ch = 0; ch < 3; ch++)
                c[ch] = (int) ref_clamp255(c[ch] + resid[k]);
            if (yuv) {
                want = (uint32_t) c[0] | ((uint32_t) ((k & 1) ? c[2] : c[1]) << 8);
                got  = vram[256 + 2 * k] | ((uint32_t) vram[257 + 2 * k] << 8);
            } else {
                want = (t[k] & 0xff000000) | ((uint32_t) c[0] << 16) | ((uint32_t) c[1] << 8) | (uint32_t) c[2];
                memcpy(&got, vram + 256 + 4 * k, 4);
            }
            if (got != want) {
                fprintf(stderr, "IDCT residual into %s, pixel %d: %08x, not %08x\n", yuv ? "YUYV" : "ARGB8888", k, got, want);
                failures++;
                n = 1000;
                break;
            }
        }
    }
}

/* K after the blend: random blits of colours into RGB and 4:2:2, blended at times, under keys on the pixel as stored
   whose match stores nothing, a raster operation or K, with key_converted and taps at times, which taps take over,
   against the reference. Then a blend that stores 0 keyed on 0, and a rounded colour keyed on its rounding, K being
   the pixel as stored. */
static void
test_key_after_blend(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 1200; i++) {
        const gfx3d_format_t format = (i % 3) ? rgb_formats[i % RGB_FORMATS] : ((i % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY);

        random_blit(&op, format);
        if (i % 4)
            random_stretch(&op, rgb_formats[next() % RGB_FORMATS]);
        else
            random_yuv_filtered(&op);
        if (op.source.convert == GFX3D_CONVERT_BYTES)
            op.source.convert = GFX3D_CONVERT_CHANNELS;
        op.source.key_after_blend = 1;
        op.source.key_converted   = next() % 2;
        op.source.key_taps        = (i % 6) ? GFX3D_KEY_TAPS_NONE : GFX3D_KEY_TAPS_ANY;
        if ((format != GFX3D_FMT_YUYV) && (format != GFX3D_FMT_UYVY) && !(next() % 3))
            random_range(&op.source_key, format);
        else {
            op.source_key.mode = (next() % 2) ? GFX3D_KEY_EQUAL : GFX3D_KEY_NOT_EQUAL;
            op.source_key.mask = (1u << (next() % 16)) | (1u << (next() % 16));
            op.source_key.key  = next();
        }
        op.outcome[2] = (gfx3d_blit_outcome_t) { (gfx3d_blit_action_t) (next() % 3), (uint8_t) next() };
        op.xor_value  = next();
        if (i % 2) {
            op.blend.enable = 1;
            random_blend(&op.blend);
        }
        random_rgb_yuv(&op.to_yuv);
        if ((i % 9) == 1) /* into RGB, which keys as key_converted says at RGB10 */
            op.precision = GFX3D_BLIT_RGB10;
        compare("key after blend", &op);
    }
    summary("key after blend");

    for (int k = 0; k < 4; k++) { /* a key on 0 drops every pixel the blend makes 0; a key on a texel drops none */
        static const uint16_t texels[4] = { 0x1234, 0x8410, 0xf81f, 0x07e0 };
        const int             yuyv      = k / 2;
        gfx3d_blit_rect_t     row       = { 0, 0, 4, 1, 0, 0, 0, 0 };

        memcpy(vram, texels, sizeof(texels));
        memset(vram + 256, 0xa5, 8);
        gfx3d_blit_reset(&op);
        op.dst.format                  = yuyv ? GFX3D_FMT_YUYV : GFX3D_FMT_RGB565;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.source.key_after_blend      = 1;
        op.source_key.mode             = GFX3D_KEY_EQUAL;
        op.source_key.mask             = 0xffff;
        op.source_key.key              = (k % 2) ? texels[1] : 0;
        op.outcome[2].action           = GFX3D_BLIT_STORE_NOTHING;
        op.blend.enable                = 1;
        op.blend.src                   = GFX3D_BLEND_ZERO;
        op.blend.dst                   = GFX3D_BLEND_ZERO;
        op.rects                       = &row;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        for (int x = 0; x < 4; x++) {
            const uint32_t got = vram[256 + 2 * x] | ((uint32_t) vram[257 + 2 * x] << 8);

            CHECK(got == ((k % 2) ? 0 : 0xa5a5u));
        }
    }

    { /* rounded, half a step added: K the rounded pixel, not the truncated one */
        const uint32_t    c   = 0xff0c0c0c; /* 12: red and blue keep 8 of 5 bits, 16 rounded; green 12, 14 rounded */
        gfx3d_blit_rect_t one = { 0, 0, 1, 1, 0, 0, 0, 0 };

        memcpy(vram, &c, 4);
        memset(vram + 256, 0xa5, 2);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_RGB565;
        op.dst.buffer.offset           = 256;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.reduce.round                = 1;
        op.source.key_after_blend      = 1;
        op.source_key.mode             = GFX3D_KEY_EQUAL;
        op.source_key.mask             = 0xffff;
        op.source_key.key              = gfx3d_pack_color(GFX3D_FMT_RGB565, 0xff100e10);
        op.outcome[2].action           = GFX3D_BLIT_STORE_NOTHING;
        op.rects                       = &one;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        CHECK((vram[256] == 0xa5) && (vram[257] == 0xa5));
    }
}

/* Channels between every pair of RGB formats gfx3d packs, nearest and linear; CI8 through a palette or as grey;
   YUYV, UYVY and AYUV8888 through the chips' matrices, BT.601 and any other. */
static void
test_conversions(void)
{
    static const gfx3d_format_t indexed[] = { GFX3D_FMT_CI8, GFX3D_FMT_YUYV, GFX3D_FMT_UYVY, GFX3D_FMT_AYUV8888,
                                              GFX3D_FMT_YUV420 };
    static uint32_t             palette[256];
    gfx3d_blit_t                op;

    randomize(vram, VRAM);
    for (int k = 0; k < 256; k++)
        palette[k] = next();
    for (int from = 0; from < RGB_FORMATS; from++)
        for (int to = 0; to < RGB_FORMATS; to++)
            for (int n = 0; n < 4; n++) {
                random_blit(&op, rgb_formats[to]);
                random_stretch(&op, rgb_formats[from]);
                op.source.convert = GFX3D_CONVERT_CHANNELS;
                op.source.filter  = (n % 2) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
                if (n >= 2)
                    op.outcome[0].rop = 0xcc;
                compare("conversions", &op);
            }
    for (int i = 0; i < 800; i++) {
        random_blit(&op, rgb_formats[i % RGB_FORMATS]);
        random_stretch(&op, indexed[(i / RGB_FORMATS) % 5]);
        if (op.source.surface.format == GFX3D_FMT_YUV420)
            place_planar(&op, (next() % 4) ? 0 : (int) (1 + next() % 2));
        op.source.convert = GFX3D_CONVERT_CHANNELS;
        op.source.palette = (next() % 4) ? palette : NULL;
        random_matrix(&op.source.yuv);
        if (next() % 2)
            op.outcome[0].rop = 0xcc;
        compare("conversions", &op);
    }
    summary("conversions");
}

/* Blits at 10 bits a channel into every RGB format and those of 10 bits, of every source, through no dither, the
   RIVA 128's and random ones, with keys and outcomes at times, P and S of any 30 bits, blended at factor bits at
   times. */
static void
test_rgb10(void)
{
    static const gfx3d_format_t wide_formats[] = { GFX3D_FMT_RGB332,   GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555,
                                                   GFX3D_FMT_RGB565,   GFX3D_FMT_ARGB4444, GFX3D_FMT_RGB888,
                                                   GFX3D_FMT_ARGB8888, GFX3D_FMT_XRGB8888, GFX3D_FMT_XRGB8888_LOW2,
                                                   GFX3D_FMT_ARGB2101010 };
    static gfx3d_dither_t       random_dither;
    static uint8_t              alpha_table[256];
    gfx3d_blit_t                op;

    randomize(vram, VRAM);
    randomize(alpha_table, sizeof(alpha_table));
    for (int i = 0; i < 1500; i++) {
        const gfx3d_format_t           to   = wide_formats[i % 10];
        const gfx3d_blit_source_kind_t kind = (gfx3d_blit_source_kind_t) ((i / 10) % 5);

        for (size_t k = 0; k < sizeof(random_dither.pattern) / 2; k++)
            (&random_dither.pattern[0][0][0])[k] = (uint16_t) next();
        random_blit(&op, to);
        random_source(&op, kind, next() % 2);
        if (kind == GFX3D_BLIT_SRC_SURFACE) {
            random_stretch(&op, (next() % 2) ? to : ((next() % 8) ? wide_formats[next() % 10] : GFX3D_FMT_Y16));
            op.source.convert = (op.source.surface.format != to) || (next() % 2) ? GFX3D_CONVERT_CHANNELS : GFX3D_CONVERT_BYTES;
            op.source.filter  = (next() % 4) ? GFX3D_FILTER_NEAREST : GFX3D_FILTER_LINEAR;
        }
        op.precision          = GFX3D_BLIT_RGB10;
        op.dither             = (next() % 3) ? ((next() % 2) ? &riva_dither : &random_dither) : NULL;
        op.source.value       = next() & 0x3fffffff;
        op.source.foreground  = next() & 0x3fffffff;
        op.source.background  = next() & 0x3fffffff;
        op.pattern.foreground = next() & 0x3fffffff;
        op.pattern.background = next() & 0x3fffffff;
        for (int k = 0; k < 64; k++)
            op.pattern.pixels[k] = next() & 0x3fffffff;
        if (!(next() % 4)) {
            op.dest_key.mode     = GFX3D_KEY_EQUAL;
            op.dest_key.mask     = (1u << (next() % 30)) | (1u << (next() % 30));
            op.dest_key.key      = next();
            op.outcome[1].action = (gfx3d_blit_action_t) (next() % 3);
            op.outcome[1].rop    = (uint8_t) next();
        }
        if (!(next() % 4)) {
            op.result_key.mode = GFX3D_KEY_EQUAL;
            op.result_key.mask = (1u << (next() % 30)) | (1u << (next() % 30));
            op.result_key.key  = next();
        }
        random_result_bits(&op);
        if (next() % 2) { /* weighed at factor bits, of the source alpha through a table at times, at the destination's */
            random_blend(&op.blend);
            op.blend.factor_bits    = 1 + next() % 8;
            op.blend.alpha_table    = (next() % 2) ? alpha_table : NULL;
            op.blend.at_destination = next() % 2;
            op.blend.alpha_dither   = (next() % 3) ? ((next() % 2) ? &riva_dither : &random_dither) : NULL;
        }
        if (!(next() % 3)) { /* a depth test, its words in a canvas of their own or over the destination's */
            gfx3d_surface_t words;

            place(&words, GFX3D_FMT_RGB565, (int) (next() % 3));
            op.depth.enable = 1;
            op.depth.buffer = (next() % 4) ? words.buffer : op.dst.buffer;
            op.depth.func   = (gfx3d_compare_t) (next() % 8);
            op.depth.value  = (uint16_t) next();
            for (int k = 0; k < 4; k++) {
                op.depth.writes[k] = (uint8_t) (next() % 2);
                op.depth.stores[k] = (uint8_t) (next() % 2);
            }
        }
        compare("rgb10", &op);
    }
    summary("rgb10");
}

/* Keys compare the raw nearest texel and the XOR outcome stores it, while the source converts, filters and
   blends. */
static void
test_converted_keys(void)
{
    static uint32_t palette[256];
    gfx3d_blit_t    op;

    randomize(vram, VRAM);
    for (int k = 0; k < 256; k++)
        palette[k] = next();
    for (int i = 0; i < 600; i++) {
        const gfx3d_format_t to   = rgb_formats[i % RGB_FORMATS];
        const gfx3d_format_t from = formats[next() % FORMATS];

        random_blit(&op, to);
        random_stretch(&op, from);
        op.source.convert = (next() % 3) ? GFX3D_CONVERT_CHANNELS : GFX3D_CONVERT_BYTES;
        op.source.palette = palette;
        random_matrix(&op.source.yuv);
        if (next() % 2)
            random_blend(&op.blend);
        for (int k = 0; k < 4; k++) {
            op.outcome[k].action = (gfx3d_blit_action_t) (next() % 3);
            op.outcome[k].rop    = (uint8_t) next();
        }
        op.xor_value       = next();
        op.source_key.mode = GFX3D_KEY_EQUAL;
        op.source_key.mask = (1u << (next() % (8 * gfx3d_bytes_per_pixel(from)))) | (1u << (next() % 8));
        op.source_key.key  = next();
        if (next() % 2)
            random_range(&op.dest_key, to);
        compare("converted keys", &op);

        /* the key comparing S, filtered and converted, at times all of it */
        op.source.key_converted = 1;
        op.source_key.mask      = (next() % 2) ? 0xffffffff : ((1u << (next() % (8 * gfx3d_bytes_per_pixel(to)))) | (1u << (next() % 8)));
        if (op.source_key.mask == 0xffffffff)
            op.source_key.key = gfx3d_pack_color(to, next() & 0xff808080); /* an S of few colours */
        compare("converted keys", &op);
    }
    summary("converted keys");
}

/* Every pair of blend factors with every operation, clamped and wrapping, of any alpha combine, texel alpha and
   iterated alpha, over channels and over bytes; then blends with every source kind, which only a surface takes,
   and into formats that do not pack. */
static void
test_blend(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int src = GFX3D_BLEND_ZERO; src <= GFX3D_BLEND_SRC_ALPHA_SATURATE; src++)
        for (int dst = GFX3D_BLEND_ZERO; dst <= GFX3D_BLEND_SRC_ALPHA_SATURATE; dst++)
            for (int bop = GFX3D_BLEND_OP_ADD; bop <= GFX3D_BLEND_OP_MAX; bop++)
                for (int wrap = 0; wrap <= 1; wrap++) {
                    const gfx3d_format_t to   = rgb_formats[next() % RGB_FORMATS];
                    const gfx3d_format_t from = (next() % 2) ? to : rgb_formats[next() % RGB_FORMATS];

                    random_blit(&op, to);
                    random_stretch(&op, from);
                    op.source.convert = ((from == to) && (next() % 2)) ? GFX3D_CONVERT_BYTES : GFX3D_CONVERT_CHANNELS;
                    random_blend(&op.blend);
                    op.blend.src  = (gfx3d_blend_t) src;
                    op.blend.dst  = (gfx3d_blend_t) dst;
                    op.blend.op   = (gfx3d_blend_op_t) bop;
                    op.blend.wrap = wrap;
                    if (next() % 2)
                        op.outcome[0].rop = 0xcc;
                    compare("blend", &op);
                }
    for (int i = 0; i < 600; i++) {
        /* a source weighed by a constant colour, then over the destination by the rest of its alpha, or alone */
        const gfx3d_format_t to = rgb_formats[i % RGB_FORMATS];

        random_blit(&op, to);
        random_stretch(&op, (next() % 2) ? GFX3D_FMT_ARGB8888 : to);
        op.source.convert           = GFX3D_CONVERT_CHANNELS;
        op.outcome[0].rop           = 0xcc;
        op.blend.enable             = 1;
        op.blend.dst                = (i % 2) ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_ZERO;
        op.blend.color0             = (i % 5) ? next() : 0xffffffff;
        op.blend.rgb.c.source       = GFX3D_SOURCE_COLOR0;
        op.blend.rgb.c.complement   = 0;
        op.blend.alpha.c.source     = GFX3D_SOURCE_COLOR0;
        op.blend.alpha.c.complement = 0;
        compare("blend", &op);
    }
    for (int once = 0; once < 2; once++) {
        /* S 66010101h by its alpha onto D 01010101h by the same: each product rounded, or their sum once */
        static const gfx3d_blit_rect_t px = { 0, 0, 1, 1, 0, 0, 0, 0 };
        const uint32_t                 s  = 0x66010101;
        const uint32_t                 d  = 0x01010101;
        uint32_t                       got;

        memcpy(vram, &s, 4);
        memcpy(vram + 64, &d, 4);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 64;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.blend.enable                = 1;
        op.blend.src                   = GFX3D_BLEND_SRC_ALPHA;
        op.blend.dst                   = GFX3D_BLEND_SRC_ALPHA;
        op.blend.alpha                 = op.blend.rgb;
        op.blend.texel_alpha           = 1;
        op.blend.arithmetic            = once ? GFX3D_BLEND_SUM_ONCE : GFX3D_BLEND_TERMS;
        op.rects                       = &px;
        op.rect_count                  = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 64, 4);
        CHECK(got == (once ? 0x29010101u : 0x29000000u));
    }
    for (int rule = 0; rule < 2; rule++) {
        /* an iterated alpha of 300: through the 3D Rage's field 0, its top bit set, else held to 255 */
        static const gfx3d_blit_rect_t px = { 0, 0, 1, 1, 0, 0, 0, 0 };
        uint32_t                       got;

        memset(vram, 0, 4);
        memset(vram + 64, 0x55, 4);
        gfx3d_blit_reset(&op);
        op.dst.format                  = GFX3D_FMT_ARGB8888;
        op.dst.buffer.offset           = 64;
        op.dst.buffer.pitch            = 64;
        op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format       = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.pitch = 64;
        op.source.convert              = GFX3D_CONVERT_CHANNELS;
        op.blend.enable                = 1;
        op.blend.src                   = GFX3D_BLEND_ONE;
        op.blend.dst                   = GFX3D_BLEND_ZERO;
        op.blend.alpha.a.source        = GFX3D_SOURCE_ITERATED;
        op.blend.alpha_start           = INT64_C(300) << 16;
        if (rule)
            op.blend.alpha_rule = (gfx3d_fixed_rule_t) { 16, 9, 8 };
        op.rects      = &px;
        op.rect_count = 1;
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(&got, vram + 64, 4);
        CHECK(got == (rule ? 0x00000000u : 0xff000000u));
    }
    for (int i = 0; i < 300; i++) {
        /* Y8 aside, whose packing gfx3d.h leaves unsaid */
        random_blit(&op, (formats[i % FORMATS] == GFX3D_FMT_Y8) ? GFX3D_FMT_CI8 : formats[i % FORMATS]);
        random_blend(&op.blend);
        compare("blend", &op);
    }
    summary("blend");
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
/* A blit, or under as_lines a random line of it and under as_triangles a random triangle, by the reference: the bytes
   it read and wrote lie in its footprint, which lies in the memory. */
static void
footprint_case(const gfx3d_blit_t *op)
{
    gfx3d_extent_t           dst;
    gfx3d_extent_t           src;
    gfx3d_line_walk_t        walk;
    gfx3d_line_pattern_t     pattern;
    const gfx3d_line_walk_t *line = random_line_of(op, &walk, &pattern);

    touched_lo[0] = touched_lo[1] = UINT64_MAX;
    touched_hi[0] = touched_hi[1] = 0;
    if (as_triangles) {
        random_triangle();
        ref_blit_triangle(&vram_mem, op);
        gfx3d_blit_triangle_footprint(op, &triangle[0], &triangle[1], &triangle[2], triangle_center, VRAM, &dst, &src);
    } else {
        ref_draw(&vram_mem, op, line, &pattern);
        gfx3d_blit_footprint(op, line, VRAM, &dst, &src);
    }
    CHECK((touched_lo[0] >= touched_hi[0])
          || ((touched_lo[0] >= dst.offset) && (touched_hi[0] <= ((uint64_t) dst.offset + dst.size))));
    CHECK((touched_lo[1] >= touched_hi[1])
          || ((touched_lo[1] >= src.offset) && (touched_hi[1] <= ((uint64_t) src.offset + src.size))));
    CHECK(((uint64_t) dst.offset + dst.size) <= VRAM);
    CHECK(((uint64_t) src.offset + src.size) <= VRAM);
    cases++;
}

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
        if ((i % 3) == 0) { /* linear reads the next texels, limited or not, a 4:2:2 conversion whole pairs */
            random_step(&op.source.x);
            random_step(&op.source.y);
            op.source.filter = GFX3D_FILTER_LINEAR;
            if (((i % 6) == 0) && (op.source.kind == GFX3D_BLIT_SRC_SURFACE)) {
                if (next() % 3)
                    place(&op.source.surface, (next() % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY, (int) (next() % 3));
                else
                    place_planar(&op, (int) (next() % 3)); /* and its chroma planes */
                op.source.convert = GFX3D_CONVERT_CHANNELS;
            }
        }
        if ((i % 13) == 0) { /* a depth test, whose words count as written */
            gfx3d_surface_t words;

            place(&words, GFX3D_FMT_RGB565, (int) (next() % 3));
            op.depth.enable = 1;
            op.depth.buffer = words.buffer;
            op.depth.func   = (gfx3d_compare_t) (next() % 8);
            op.depth.value  = (uint16_t) next();
            for (int k = 0; k < 4; k++) {
                op.depth.writes[k] = (uint8_t) (next() % 2);
                op.depth.stores[k] = (uint8_t) (next() % 2);
            }
        }
        footprint_case(&op);
    }
    /* and of pixels under a byte, into them, from them, or both */
    for (int i = 0; i < 500; i++) {
        static const gfx3d_format_t subs[2] = { GFX3D_FMT_I1, GFX3D_FMT_I4 };

        random_blit(&op, (i % 3) ? subs[i % 2] : GFX3D_FMT_RGB332);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        place(&op.source.surface, ((i % 3) == 1) ? GFX3D_FMT_RGB565 : subs[(i / 2) % 2], 0);
        if ((i % 7) == 0) {
            op.dst.buffer.offset = VRAM - (uint32_t) range(1, 4000);
            op.dst.wrap          = next() % 2;
        }
        if ((i % 3) == 0) {
            random_step(&op.source.x);
            random_step(&op.source.y);
        }
        footprint_case(&op);
    }
    /* and of a boundary's bits, of every pixel of the rows inside the clip bounds */
    for (int i = 0; i < 300; i++) {
        random_blit(&op, formats[i % FORMATS]);
        random_boundary(&op);
        op.boundary.surface.buffer.memory = NULL;
        footprint_case(&op);
    }
    /* and of a residual in the memory drawn to, at steps of its own */
    for (int i = 0; i < 300; i++) {
        random_blit(&op, rgb_formats[i % RGB_FORMATS]);
        random_stretch(&op, rgb_formats[next() % RGB_FORMATS]);
        op.source.convert         = GFX3D_CONVERT_CHANNELS;
        op.source.residual.enable = 1;
        place(&op.source.residual.surface, GFX3D_FMT_RGB565, (int) (next() % 3)); /* two bytes a texel */
        if (next() % 2) {
            random_step(&op.source.residual.x);
            random_step(&op.source.residual.y);
        }
        footprint_case(&op);
    }
    /* and of 4:2:2 sources filtered before conversion, whose chroma reads pairs at steps of its own, into 4:2:2 from
       the pair of a row's first pixel when it is the second of its pair */
    for (int i = 0; i < 300; i++) {
        random_blit(&op, (i % 3) ? formats[i % FORMATS] : ((i % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY));
        random_yuv_filtered(&op);
        footprint_case(&op);
    }
    /* none of a rectangle wholly left of them, whose bits lie apart from the other's */
    random_blit(&op, GFX3D_FMT_RGB565);
    random_boundary(&op);
    op.source.kind                    = GFX3D_BLIT_SRC_SOLID;
    op.boundary.surface.buffer.memory = NULL;
    op.boundary.surface.buffer.offset = 1000;
    op.boundary.surface.buffer.pitch  = 8;
    op.boundary.bit_pitch             = 0;
    op.boundary.x                     = op.source.x;
    op.boundary.y                     = op.source.y;
    op.clip_left                      = 16;
    rects[0]                          = (gfx3d_blit_rect_t) { 0, 0, 8, 4, 0, 0, 0, 0 };
    rects[1]                          = (gfx3d_blit_rect_t) { 16, 0, 24, 4, 32, 0, 0, 0 };
    op.rects                          = rects;
    op.rect_count                     = 2;
    footprint_case(&op);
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

/* A wrapping buffer's footprint is its bytes modulo the memory's size, or all of it when they cross its end. */
static void
test_wrapped_footprint(void)
{
    static const gfx3d_blit_rect_t r = { 2, 1, 12, 6, 3, 4 };
    gfx3d_blit_t                   op;
    gfx3d_extent_t                 dst;
    gfx3d_extent_t                 src;

    gfx3d_blit_reset(&op);
    op.dst.format                  = GFX3D_FMT_ARGB8888;
    op.dst.buffer.pitch            = 256;
    op.dst.wrap                    = 1;
    op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface              = op.dst;
    op.source.surface.buffer.pitch = 512;
    op.rects                       = &r;
    op.rect_count                  = 1;
    for (int k = 0; k < 4; k++) {
        const uint32_t laps = (uint32_t) k * VRAM;

        /* from the first byte of the first row to the last of the last, as unwrapped */
        op.dst.buffer.offset            = laps + 1000;
        op.source.surface.buffer.offset = laps + 3000;
        gfx3d_blit_footprint(&op, NULL, VRAM, &dst, &src);
        CHECK((dst.offset == (1000 + 1 * 256 + 2 * 4)) && (dst.size == (4 * 256 + 10 * 4)));
        CHECK((src.offset == (3000 + 4 * 512 + 3 * 4)) && (src.size == (4 * 512 + 10 * 4)));
        /* a last row past the end, and a pixel across it */
        op.dst.buffer.offset            = laps + VRAM - 1000;
        op.source.surface.buffer.offset = laps + VRAM - (8 * 512 + 13 * 4 - 2);
        gfx3d_blit_footprint(&op, NULL, VRAM, &dst, &src);
        CHECK((dst.offset == 0) && (dst.size == VRAM));
        CHECK((src.offset == 0) && (src.size == VRAM));
        /* ending on the last byte */
        op.source.surface.buffer.offset = laps + VRAM - (8 * 512 + 13 * 4);
        gfx3d_blit_footprint(&op, NULL, VRAM, &dst, &src);
        CHECK((src.offset == (VRAM - (4 * 512 + 10 * 4))) && (src.size == (4 * 512 + 10 * 4)));
        cases++;
    }
    /* a span as long as the memory covers it */
    op.dst.buffer.pitch  = VRAM / 4;
    op.dst.buffer.offset = 0;
    gfx3d_blit_footprint(&op, NULL, VRAM, &dst, &src);
    CHECK((dst.offset == 0) && (dst.size == VRAM));
    summary("wrapped footprint");
}

/* The fast paths, each against the reference over random blits that take it and blits a step from it that must
   not; then the stretch rows on the host's vector loops against the one-pixel loop. */

/* A write mask open on a format's bytes, its bits above them at random. */
static uint32_t
open_mask(unsigned int bytes)
{
    return next() | ((bytes >= 4) ? 0xffffffff : ((1u << (8 * bytes)) - 1));
}

/* A raster operation that does not read D: each even bit of its code the odd one above it. */
static uint8_t
rop_without_d(void)
{
    const uint8_t r = (uint8_t) next();

    return (uint8_t) ((r & 0xaa) | ((r & 0xaa) >> 1));
}

/* Raster operations whose result reads D, P ^ D, ~D, ~(S ^ D) or ~(P ^ D), which never store a value whatever D
   holds, though they keep D for some P or S; ~D never keeps it. */
static uint8_t
rop_with_d(void)
{
    static const uint8_t rops[] = { 0x5a, 0x55, 0x99, 0xa5 };

    return rops[next() % 4];
}

/* Whether a source kind reads memory. */
static int
reads_memory_kind(gfx3d_blit_source_kind_t kind)
{
    return (kind == GFX3D_BLIT_SRC_SURFACE) || (kind == GFX3D_BLIT_SRC_MONO);
}

/* Somewhere else for a surface at times: in tiles, near the end of memory wrapping or not, in other memory. */
static void
displace(gfx3d_surface_t *sf, int i)
{
    switch (i % 5) {
        case 1:
            place(sf, sf->format, 1 + (int) (next() % 2));
            break;
        case 2:
            sf->buffer.offset = VRAM - (uint32_t) range(1, 4000);
            sf->wrap          = next() % 2;
            break;
        case 3:
            sf->buffer.memory = &other_mem;
            sf->buffer.offset %= OTHER / 2;
            break;
        default:
            break;
    }
}

/* Clip rectangles at times. */
static void
random_clip_rects(gfx3d_blit_t *op)
{
    op->clip_rects = (next() % 3) ? 0 : (unsigned int) range(1, GFX3D_MAX_CLIP_RECTS + 1);
    for (int c = 0; c < GFX3D_MAX_CLIP_RECTS; c++) {
        op->clip_rect[c].left    = range(-8, CANVAS_W);
        op->clip_rect[c].top     = range(-8, CANVAS_H);
        op->clip_rect[c].right   = op->clip_rect[c].left + range(0, 40);
        op->clip_rect[c].bottom  = op->clip_rect[c].top + range(0, 20);
        op->clip_rect[c].exclude = next() % 2;
    }
}

/* A paged copy of vram: its page p at paged_vram + page_at[p], the pages in another order, the odd ones swapping the
   16-byte halves of every 32 bytes, and the bytes the paged memory was told were written, at their places in
   paged_vram. */
#define PAGE_SHIFT 10
#define PAGES      (VRAM >> PAGE_SHIFT)
static uint8_t  paged_vram[VRAM];
static uint8_t  paged_before[VRAM];
static uint8_t  paged_told[VRAM];
static uint32_t page_at[PAGES];

static void
scramble_pages(void)
{
    for (uint32_t p = 0; p < PAGES; p++)
        page_at[p] = (((p * 7u) % PAGES) << PAGE_SHIFT) | ((p & 1) << 4); /* 7 is odd, so every page once */
}

/* Where byte a of vram lies in paged_vram, as gfx3d_memory_t says. */
static uint32_t
paged_at(uint32_t a)
{
    const uint32_t mask = (1u << PAGE_SHIFT) - 1;
    const uint32_t e    = page_at[a >> PAGE_SHIFT];

    return (e & ~mask) + ((a & mask) ^ (e & mask));
}

/* A copy of vram that is not paged and asks to be told of what is written, and the bytes it was told of. */
static uint8_t told_vram[VRAM];
static uint8_t told_before[VRAM];
static uint8_t flat_told[VRAM];

static void
note_written(void *priv, uint32_t offset, uint32_t size)
{
    uint8_t *told = priv ? (uint8_t *) priv : paged_told;

    for (uint32_t i = 0; (i < size) && ((offset + i) < VRAM); i++)
        told[offset + i] = 1;
}

/* Draws a blit's rectangles into the copy that asks to be told, as vram now holds, before compare draws it into
   vram itself; told_check then compares the two, and that every byte the blit changed was told. */
static int
told_draw(const gfx3d_blit_t *op)
{
    const gfx3d_memory_t told = { told_vram, VRAM, NULL, 0, note_written, flat_told };

    if (as_lines || as_triangles || op->dst.buffer.memory)
        return 0;
    memcpy(told_before, vram, VRAM);
    memcpy(told_vram, vram, VRAM);
    memset(flat_told, 0, VRAM);
    gfx3d_blit_memory(&told, op);
    return 1;
}

static void
told_check(const char *name)
{
    for (uint32_t a = 0; a < VRAM; a++) {
        if (told_vram[a] != vram[a]) {
            fprintf(stderr, "%s case %d: byte %05x of the memory told is %02x, vram's %02x\n", name, cases, a, told_vram[a], vram[a]);
            failures++;
            return;
        }
        if ((told_vram[a] != told_before[a]) && !flat_told[a]) {
            fprintf(stderr, "%s case %d: byte %05x changed untold\n", name, cases, a);
            failures++;
            return;
        }
    }
}

/* Draws a blit into a paged copy of vram as it now holds, before compare draws it into vram itself; paged_check
   then compares the two, and that every byte the blit changed was told. Only a blit into vram of pixels a page
   holds whole, and its rectangles, not a line. */
static int
paged_draw(const gfx3d_blit_t *op)
{
    const gfx3d_memory_t paged = { paged_vram, VRAM, page_at, PAGE_SHIFT, note_written, NULL };
    const unsigned int   bytes = gfx3d_bytes_per_pixel(op->dst.format);

    if (as_lines || as_triangles || op->dst.buffer.memory || (bytes == 3) || (op->source.surface.buffer.memory == NULL && (op->source.kind == GFX3D_BLIT_SRC_SURFACE) && (gfx3d_bytes_per_pixel(op->source.surface.format) == 3)))
        return 0;
    scramble_pages();
    memcpy(paged_before, vram, VRAM);
    for (uint32_t a = 0; a < VRAM; a++)
        paged_vram[paged_at(a)] = vram[a];
    memset(paged_told, 0, VRAM);
    gfx3d_blit_memory(&paged, op);
    return 1;
}

static void
paged_check(const char *name)
{
    for (uint32_t a = 0; a < VRAM; a++) {
        const uint32_t at = paged_at(a);

        if (paged_vram[at] != vram[a]) {
            fprintf(stderr, "%s case %d: paged byte %05x is %02x, flat %02x\n", name, cases, a, paged_vram[at], vram[a]);
            failures++;
            return;
        }
        if ((paged_vram[at] != paged_before[a]) && !paged_told[at]) {
            fprintf(stderr, "%s case %d: paged byte %05x changed untold\n", name, cases, a);
            failures++;
            return;
        }
    }
}

/* Checks the path a blit takes, NULL for the generic path, then draws it as compare does, and into a paged copy of
   vram and one that is not, which store the same bytes and are told of them. */
static void
compare_path(const char *name, const gfx3d_blit_t *op, const char *path)
{
    const char *taken = gfx3d_blit_path(&vram_mem, op, NULL, NULL);
    const int   paged = paged_draw(op);
    const int   told  = told_draw(op);

    if (path ? (!taken || strcmp(taken, path)) : (taken != NULL)) {
        fprintf(stderr, "%s case %d: takes %s, not %s\n", name, cases + 1, taken ? taken : "the generic path",
                path ? path : "the generic path");
        failures++;
    }
    compare(name, op);
    if (paged)
        paged_check(name);
    if (told)
        told_check(name);
}

/* The path a step away from a copy or stretch path takes: the blend path for a blend of nearest texels in rows into
   rows, without a destination key; else the generic path. */
static const char *
blend_or_generic(const gfx3d_blit_t *op)
{
    return (op->blend.enable && (op->source.filter != GFX3D_FILTER_LINEAR) && !op->source.bounded
            && (op->dst.buffer.layout == GFX3D_LAYOUT_ROWS) && (op->source.surface.buffer.layout == GFX3D_LAYOUT_ROWS)
            && (op->dest_key.mode == GFX3D_KEY_OFF))
        ? "blend"
        : NULL;
}

/* The stepped path where a blit a step away from the stretch path has become a nearest stretch of its own texels by
   a step that is neither 16.16, none nor a texel a pixel, with nothing else of the path's changed; else other. */
static const char *
stepped_or(const gfx3d_blit_t *op, const char *other)
{
    const gfx3d_step_t *x = &op->source.x;

    return ((op->source.filter != GFX3D_FILTER_LINEAR) && !x->clamp && (x->denominator > 1) && (x->denominator != 65536) && x->step
            && (x->step != x->denominator))
        ? "stepped"
        : other;
}

/* The path of a blit that the fill, copy, stretch and blend paths leave: the raster operation path for a solid or no
   source, or a surface's raw texels at unit steps along x; with an opaque pattern; without a blend; and without an
   average among the outcomes its keys reach. Else the generic path. */
static const char *
rop_or_generic(const gfx3d_blit_t *op)
{
    const gfx3d_blit_source_t *src   = &op->source;
    const unsigned int         bytes = gfx3d_bytes_per_pixel(op->dst.format);
    const int                  sk    = (op->source_key.mode != GFX3D_KEY_OFF) && (src->kind != GFX3D_BLIT_SRC_NONE);
    const int                  dk    = op->dest_key.mode != GFX3D_KEY_OFF;
    const gfx3d_format_t       sf    = src->surface.format;

    if (op->blend.enable || ((op->pattern.kind == GFX3D_PATTERN_MONO) && op->pattern.transparent))
        return NULL;
    if (src->kind == GFX3D_BLIT_SRC_SURFACE) {
        const int packs_back = (sf == GFX3D_FMT_RGB332) || (sf == GFX3D_FMT_ARGB1555) || (sf == GFX3D_FMT_RGB565)
            || (sf == GFX3D_FMT_ARGB4444) || (sf == GFX3D_FMT_RGB888) || (sf == GFX3D_FMT_ARGB8888);

        if ((src->filter == GFX3D_FILTER_LINEAR) || (gfx3d_bytes_per_pixel(sf) != bytes) || (src->x.step != 1)
            || (src->x.denominator > 1)
            || ((src->convert != GFX3D_CONVERT_BYTES)
                && ((src->convert != GFX3D_CONVERT_CHANNELS) || (sf != op->dst.format) || !packs_back)))
            return NULL;
    } else if ((src->kind != GFX3D_BLIT_SRC_SOLID) && (src->kind != GFX3D_BLIT_SRC_NONE))
        return NULL;
    for (int k = 0; k < 4; k++)
        if ((!(k & 2) || sk) && (!(k & 1) || dk) && (op->outcome[k].action == GFX3D_BLIT_STORE_AVERAGE))
            return NULL;
    return "rop";
}

/* A source key, and an outcome for its match, at times. */
static void
random_source_key(gfx3d_blit_t *op, gfx3d_blit_action_t action, uint8_t rop)
{
    if (next() % 3)
        return;
    op->source_key.mode   = GFX3D_KEY_EQUAL;
    op->source_key.mask   = (1u << (next() % 16)) | (1u << (next() % 16));
    op->source_key.key    = next();
    op->outcome[2].action = action;
    op->outcome[2].rop    = rop;
}

/* A fill, a copy and a mono expansion by a boundary, each pixel drawn alone by the generic path, which tells of
   every byte it writes. */
static void
test_boundary_path(void)
{
    for (int k = 0; k < 3; k++) {
        static const gfx3d_blit_rect_t r = { 3, 2, 40, 20, 5, 4, 0, 0 };
        gfx3d_blit_t                   op;

        gfx3d_blit_reset(&op);
        op.dst.buffer.pitch               = 128;
        op.dst.buffer.offset              = 8192;
        op.source.kind                    = (k == 0) ? GFX3D_BLIT_SRC_SOLID : ((k == 1) ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_MONO);
        op.source.value                   = 0x1234;
        op.source.surface.buffer.pitch    = 128;
        op.source.foreground              = 0xf800;
        op.source.background              = 0x07e0;
        op.boundary.enable                = 1;
        op.boundary.surface.buffer.offset = 32768;
        op.boundary.surface.buffer.pitch  = 8;
        op.rects                          = &r;
        op.rect_count                     = 1;
        randomize(vram, VRAM);
        compare_path("by a boundary", &op, NULL);
    }
}

/* FILL: S fixed, an opaque pattern of any kind, a raster operation that does not read D, the mask open. */
static void
test_fill_path(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 1500; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 80, 24);
        random_source(&op, (next() % 2) ? GFX3D_BLIT_SRC_SOLID : GFX3D_BLIT_SRC_NONE, 0);
        op.pattern.transparent = 0;
        op.outcome[0].rop      = rop_without_d();
        op.write_mask          = open_mask(bytes);
        random_source_key(&op, (next() % 2) ? GFX3D_BLIT_STORE_KEY_XOR : GFX3D_BLIT_STORE_ROP, rop_without_d());
        op.xor_value = next();
        random_result_bits(&op);
        displace(&op.dst, i / FORMATS);
        random_clip_rects(&op);
        compare_path("fill path", &op, "fill");

        /* a step away: D read, the mask not open, a transparent pattern, a destination key telling outcomes apart;
           without result bits, which may set or clear every bit D would give */
        op.result_clear = 0;
        op.result_set   = 0;
        switch (i % 4) {
            case 0:
                op.source_key.mode = GFX3D_KEY_OFF;
                op.outcome[0].rop  = rop_with_d();
                break;
            case 1:
                op.write_mask &= ~(1u << (next() % (8 * bytes)));
                break;
            case 2:
                random_pattern(&op.pattern, GFX3D_PATTERN_MONO, bytes);
                op.pattern.transparent = 1;
                break;
            default:
                op.dest_key.mode     = GFX3D_KEY_EQUAL;
                op.dest_key.mask     = 1;
                op.outcome[1].action = GFX3D_BLIT_STORE_NOTHING;
                op.source_key.mode   = GFX3D_KEY_OFF;
                op.outcome[0].action = GFX3D_BLIT_STORE_ROP;
                op.outcome[0].rop    = 0xf0;
                op.pattern.kind      = GFX3D_PATTERN_SOLID;
                break;
        }
        compare_path("fill path near", &op, rop_or_generic(&op));
    }
    summary("fill path");
}

/* A fast path's row whose addresses wrap past 2^32 to the memory's start, as a row above a buffer's top does, tells
   the bytes it stores there: a fill, a copy and a mono expansion into paged memory, in rows and in tiles. */
static void
test_told_past_wrap(void)
{
    static const char *paths[] = { "fill", "copy", "mono" };
    gfx3d_blit_t       op;

    for (int tiled = 0; tiled < 2; tiled++)
        for (int k = 0; k < 3; k++) {
            randomize(vram, VRAM);
            randomize(other, OTHER);
            gfx3d_blit_reset(&op);
            op.dst.format       = GFX3D_FMT_RGB565;
            op.dst.buffer.pitch = 256;
            /* row -1: from 0xFFFFFF00 in rows, pixels 120 to 135 from 2^32 - 16; in 64-byte tiles of 16 rows, bands
               8192 bytes apart, pixels 96 to 127 in the tile at 0xFFFFEFC0 + offset, 2^32 - 32 */
            if (tiled) {
                op.dst.buffer.layout           = GFX3D_LAYOUT_TILES;
                op.dst.buffer.log2_tile_width  = 6;
                op.dst.buffer.log2_tile_height = 4;
                op.dst.buffer.pitch            = 8192;
                op.dst.buffer.offset           = 0x1020;
            }
            op.source.kind                  = (k == 0) ? GFX3D_BLIT_SRC_SOLID : ((k == 1) ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_MONO);
            op.source.value                 = 0x1234;
            op.source.foreground            = 0x5678;
            op.source.background            = 0x9abc;
            op.source.surface.format        = GFX3D_FMT_RGB565;
            op.source.surface.buffer.pitch  = 256;
            op.source.surface.buffer.memory = &other_mem;
            op.pattern.kind                 = GFX3D_PATTERN_SOLID;
            rects[0].left                   = tiled ? 96 : 120;
            rects[0].top                    = -1;
            rects[0].right                  = tiled ? 128 : 136;
            rects[0].bottom                 = 0;
            rects[0].src_x                  = 0;
            rects[0].src_y                  = 0;
            op.rects      = rects;
            op.rect_count = 1;
            compare_path("told past 2^32", &op, paths[k]);
        }
    summary("told past 2^32");
}

/* A buffer in a Morton order takes the generic path, whose pixels follow its order: the paths' rows follow rows of
   pixels in memory, which it does not keep. */
static void
test_morton_generic(void)
{
    gfx3d_blit_t            op;
    const gfx3d_blit_rect_t r = { 0, 0, 16, 8, 0, 0 };

    gfx3d_blit_reset(&op);
    op.dst.format       = GFX3D_FMT_RGB565;
    op.dst.buffer.pitch = 64;
    op.source.kind      = GFX3D_BLIT_SRC_SOLID;
    op.rects            = &r;
    op.rect_count       = 1;
    CHECK(gfx3d_blit_path(&vram_mem, &op, NULL, NULL) != NULL); /* a fill in rows */
    op.dst.buffer.layout      = GFX3D_LAYOUT_MORTON;
    op.dst.buffer.log2_width  = 5;
    op.dst.buffer.log2_height = 5;
    CHECK(gfx3d_blit_path(&vram_mem, &op, NULL, NULL) == NULL);
    op.dst.buffer.layout            = GFX3D_LAYOUT_ROWS;
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.format        = GFX3D_FMT_RGB565;
    op.source.surface.buffer        = op.dst.buffer;
    op.source.surface.buffer.offset = 0x4000;
    CHECK(gfx3d_blit_path(&vram_mem, &op, NULL, NULL) != NULL); /* a copy in rows */
    op.source.surface.buffer.layout      = GFX3D_LAYOUT_COMPACT_MORTON;
    op.source.surface.buffer.log2_width  = 5;
    op.source.surface.buffer.log2_height = 5;
    CHECK(gfx3d_blit_path(&vram_mem, &op, NULL, NULL) == NULL);
}

/* COPY: the raw texels at unit steps along x, onto the source's own surface at times, either order and walk. */
static void
test_copy_path(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    randomize(host, HOST);
    for (int i = 0; i < 1500; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 80, 24);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        op.pattern.transparent = 0;
        op.outcome[0].rop      = 0xcc;
        op.write_mask          = open_mask(bytes);
        displace(&op.dst, i / FORMATS);
        displace(&op.source.surface, i / FORMATS / 5);
        if ((i % 3) == 1)
            op.source.surface = op.dst; /* onto itself */
        if ((i % 7) == 3) {
            /* host data, which does not wrap: its size is no power of two */
            op.source.surface.buffer.memory = &host_mem;
            op.source.surface.buffer.offset = (uint32_t) range(0, 600);
            op.source.surface.buffer.pitch  = (uint32_t) range(4, 24) * bytes;
            op.source.surface.wrap          = 0;
            op.source.bounded               = next() % 2;
        }
        if ((i % 4) == 2) {
            random_step(&op.source.y);
            op.source.x.phase = (uint32_t) range(0, 8);
        }
        if (((format == GFX3D_FMT_RGB565) || (format == GFX3D_FMT_ARGB8888) || (format == GFX3D_FMT_RGB888)) && (next() % 2))
            op.source.convert = GFX3D_CONVERT_CHANNELS; /* which packs back to the texel */
        if ((i % 9) == 5) {                             /* held along x alone: a run that leaves the limit goes pixel by pixel */
            op.source.x.clamp = 1;
            op.source.x.limit = range(4, 40);
        }
        random_clip_rects(&op);
        compare_path("copy path", &op, "copy");

        /* a step away: another ROP, the mask not open, linear, a transparent pattern, a blend, a format that does
           not pack back, a texel of another size */
        switch (i % 7) {
            case 0:
                op.outcome[0].rop = 0xcd;
                break;
            case 1:
                op.write_mask &= ~(1u << (next() % (8 * bytes)));
                break;
            case 2:
                op.source.filter = GFX3D_FILTER_LINEAR;
                break;
            case 3:
                random_pattern(&op.pattern, GFX3D_PATTERN_MONO, bytes);
                op.pattern.transparent = 1;
                break;
            case 4:
                /* Y8 aside, whose packing gfx3d.h leaves unsaid, and 4:2:2, which blends colours alone */
                op.blend.enable = (format != GFX3D_FMT_Y8) && (format != GFX3D_FMT_YUYV);
                op.outcome[0].rop ^= !op.blend.enable;
                break;
            case 5:
                op.dst.format            = GFX3D_FMT_XRGB8888;
                op.source.surface.format = GFX3D_FMT_XRGB8888;
                op.source.convert        = GFX3D_CONVERT_CHANNELS;
                break;
            default:
                op.source.surface.format = (bytes == 2) ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565;
                break;
        }
        compare_path("copy path near", &op, op.blend.enable ? blend_or_generic(&op) : rop_or_generic(&op));
    }
    summary("copy path");
}

/* KEY_COPY: a copy through equal or range keys whose every outcome stores the texel or nothing. */
static void
test_key_copy_path(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 1500; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 80, 24);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        op.pattern.transparent = 0;
        op.write_mask          = open_mask(bytes);
        displace(&op.dst, i / FORMATS);
        if ((i % 3) == 1)
            op.source.surface = op.dst;
        /* each outcome the texel, nothing, or the raster operation that leaves D, which stores nothing as well */
        for (int k = 0; k < 4; k++) {
            op.outcome[k].action = (next() % 3) ? GFX3D_BLIT_STORE_ROP : GFX3D_BLIT_STORE_NOTHING;
            op.outcome[k].rop    = (next() % 2) ? 0xcc : 0xaa;
        }
        op.source_key.mode = (gfx3d_key_mode_t) (next() % 3);
        op.dest_key.mode   = (op.source_key.mode == GFX3D_KEY_OFF) ? (gfx3d_key_mode_t) range(1, 3) : (gfx3d_key_mode_t) (next() % 3);
        op.source_key.mask = (1u << (next() % (8 * bytes))) | (1u << (next() % 8));
        op.source_key.key  = next();
        op.dest_key.mask   = (1u << (next() % (8 * bytes))) | (1u << (next() % 8));
        op.dest_key.key    = next();
        /* range keys over the formats the reference knows the channels of */
        if ((op.source_key.mode == GFX3D_KEY_RANGE) && (format != GFX3D_FMT_YUYV))
            random_range(&op.source_key, format);
        else if (op.source_key.mode == GFX3D_KEY_RANGE)
            op.source_key.mode = GFX3D_KEY_EQUAL;
        if ((op.dest_key.mode == GFX3D_KEY_RANGE) && (format != GFX3D_FMT_YUYV))
            random_range(&op.dest_key, format);
        else if (op.dest_key.mode == GFX3D_KEY_RANGE)
            op.dest_key.mode = GFX3D_KEY_EQUAL;
        random_clip_rects(&op);
        /* a range's channels compare in place on the raster operation path */
        compare_path("key copy path", &op,
                     ((op.source_key.mode == GFX3D_KEY_RANGE) || (op.dest_key.mode == GFX3D_KEY_RANGE)) ? "rop" : "key copy");

        /* a step away: an outcome that stores another value, or that leaves D but for a result bit */
        {
            gfx3d_blit_outcome_t *matched = &op.outcome[(op.source_key.mode != GFX3D_KEY_OFF) ? 2 : 1];

            if (i % 2)
                matched->action = GFX3D_BLIT_STORE_KEY_XOR;
            else {
                matched->action = GFX3D_BLIT_STORE_ROP;
                matched->rop    = 0xaa;
                op.result_set   = 1u << (next() % (8 * bytes));
            }
        }
        compare_path("key copy path near", &op, rop_or_generic(&op));
    }
    summary("key copy path");
}

/* A range key's alpha held to one value at times, where its format stores one: random_range leaves a channel of a
   bit or two open. */
static void
narrow_alpha(gfx3d_color_key_t *key)
{
    for (int f = 0; (key->mode == GFX3D_KEY_RANGE) && (f < FIELDS); f++)
        if ((fields[f].format == key->format) && (fields[f].channels == 4) && (next() % 2)) {
            const uint32_t top   = (1u << fields[f].bits[0]) - 1;
            const uint32_t alpha = (next() % (top + 1)) << fields[f].shift[0];

            key->low  = (key->low & ~(top << fields[f].shift[0])) | alpha;
            key->high = (key->high & ~(top << fields[f].shift[0])) | alpha;
        }
}

/* A raster operation that reads D whatever P and S hold, and does not leave it: D's two cases differ in each of the
   four of P and S. */
static uint8_t
rop_through_d(void)
{
    uint8_t rop = 0;

    for (int pair = 0; pair < 4; pair++)
        rop |= (uint8_t) (((next() % 2) ? 1 : 2) << (2 * pair));
    return (rop == 0xaa) ? 0x55 : rop;
}

/* ROP: the raw texels at unit steps along x, a solid source or none; any raster operation, a key's xor or nothing in
   each outcome, among them the one that leaves D; the result bits and a mask of any bits; any opaque pattern.
   Through keys of every mode, with a key on the result at times, or without keys. Onto itself in either order, from
   host memory, in tiles, and held along x. The first outcome reads D in a bit the mask and the result bits
   leave, which keeps a surface from the copy paths; a fixed S, whose key picks its outcomes once for the blit, has
   every outcome read D or store nothing, which keeps it from the fill path. */
static void
test_rop_path(void)
{
    static const gfx3d_blit_action_t actions[4] = { GFX3D_BLIT_STORE_ROP, GFX3D_BLIT_STORE_ROP, GFX3D_BLIT_STORE_NOTHING,
                                                    GFX3D_BLIT_STORE_KEY_XOR };
    gfx3d_blit_t                     op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 3000; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);
        const int            keyed  = (i % 4) != 0;

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 80, 24);
        random_source(&op, ((i % 3) == 0) ? GFX3D_BLIT_SRC_SURFACE : (((i % 3) == 1) ? GFX3D_BLIT_SRC_SOLID : GFX3D_BLIT_SRC_NONE), 0);
        op.pattern.transparent = 0;
        displace(&op.dst, i / FORMATS);
        if (op.source.kind == GFX3D_BLIT_SRC_SURFACE) {
            displace(&op.source.surface, i / FORMATS / 5);
            if ((i % 2) == 1)
                op.source.surface = op.dst; /* onto itself */
            if ((i % 7) == 3) {
                /* host data, which does not wrap: its size is no power of two */
                op.source.surface.buffer.memory = &host_mem;
                op.source.surface.buffer.offset = (uint32_t) range(0, 600);
                op.source.surface.buffer.pitch  = (uint32_t) range(4, 24) * bytes;
                op.source.surface.wrap          = 0;
                op.source.bounded               = next() % 2;
            }
            if ((i % 5) == 2) {
                random_step(&op.source.y);
                op.source.x.phase = (uint32_t) range(0, 8);
            }
            if ((i % 11) == 4) { /* held along x: a run that leaves the limit goes pixel by pixel */
                op.source.x.clamp = 1;
                op.source.x.limit = (i % 2) ? 2 * CANVAS_W : range(4, 40);
            }
        }
        for (int k = 0; k < 4; k++) {
            const int surface = op.source.kind == GFX3D_BLIT_SRC_SURFACE;

            op.outcome[k].action = surface ? actions[next() % 4] : actions[next() % 3];
            op.outcome[k].rop    = surface ? (((next() % 8) == 0) ? 0xaa : (uint8_t) next()) : rop_through_d();
        }
        op.outcome[0].action = GFX3D_BLIT_STORE_ROP;
        op.outcome[0].rop    = rop_through_d();
        op.xor_value         = next();
        op.write_mask        = (next() % 2) ? open_mask(bytes) : next();
        random_result_bits(&op);
        {
            const uint32_t kept = 1u << (next() % (8 * bytes));

            op.write_mask |= kept;
            op.result_clear &= ~kept;
            op.result_set &= ~kept;
        }
        if (keyed) {
            op.source_key.mode = (gfx3d_key_mode_t) (next() % 4);
            op.dest_key.mode   = (gfx3d_key_mode_t) (next() % 4);
            op.source_key.mask = (1u << (next() % (8 * bytes))) | (1u << (next() % 8));
            op.source_key.key  = next();
            op.dest_key.mask   = (1u << (next() % (8 * bytes))) | (1u << (next() % 8));
            op.dest_key.key    = next();
            /* range keys over the formats the reference knows the channels of */
            if ((op.source_key.mode == GFX3D_KEY_RANGE) && (format != GFX3D_FMT_YUYV))
                random_range(&op.source_key, format);
            else if (op.source_key.mode == GFX3D_KEY_RANGE)
                op.source_key.mode = GFX3D_KEY_EQUAL;
            if ((op.dest_key.mode == GFX3D_KEY_RANGE) && (format != GFX3D_FMT_YUYV))
                random_range(&op.dest_key, format);
            else if (op.dest_key.mode == GFX3D_KEY_RANGE)
                op.dest_key.mode = GFX3D_KEY_EQUAL;
            narrow_alpha(&op.source_key);
            narrow_alpha(&op.dest_key);
            if (format != GFX3D_FMT_YUYV)
                random_result_key(&op, format);
        }
        random_clip_rects(&op);
        compare_path("rop path", &op, "rop");

        /* a step away: an average, a transparent pattern */
        if (i % 2)
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
        else {
            random_pattern(&op.pattern, GFX3D_PATTERN_MONO, bytes);
            op.pattern.transparent = 1;
        }
        compare_path("rop path near", &op, NULL);
    }
    summary("rop path");
}

/* MONO: host and video memory bits at unit steps along x, a solid pattern, each bit storing a value or keeping D:
   SRCCOPY, PATCOPY, NOTSRCCOPY and any operation that does not read D, and of a foreground of set bits and a
   background of clear ones, S ? D : P and S ? P : D. */
static void
test_mono_path(void)
{
    static const uint8_t rops[] = { 0xcc, 0xf0, 0x33 };
    gfx3d_blit_t         op;

    randomize(vram, VRAM);
    randomize(host, HOST);
    for (int i = 0; i < 1500; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 80, 24);
        random_source(&op, GFX3D_BLIT_SRC_MONO, (i % 3) == 0);
        for (int r = 0; r < RECTS; r++)
            rects[r].src_x = range(-8, 64);
        op.pattern.kind   = GFX3D_PATTERN_SOLID;
        op.outcome[0].rop = (next() % 2) ? rops[next() % 3] : rop_without_d();
        op.write_mask     = open_mask(bytes);
        random_source_key(&op, GFX3D_BLIT_STORE_ROP, rops[next() % 3]);
        if ((i % 4) == 3) {
            op.outcome[0].rop    = (next() % 2) ? 0xb8 : 0xe2;
            op.source.foreground = 0xffffffff;
            op.source.background = 0;
        }
        displace(&op.dst, i / FORMATS);
        if ((i % 4) == 1)
            random_step(&op.source.y);
        if ((i % 6) == 5) {
            op.source.surface.buffer.offset = VRAM - (uint32_t) range(1, 200);
            op.source.surface.wrap          = next() % 2;
        }
        random_clip_rects(&op);
        compare_path("mono path", &op, "mono");

        /* a step away: bits in tiles, a mono pattern, an operation of S and D, steps along x */
        switch (i % 4) {
            case 0:
                place(&op.source.surface, GFX3D_FMT_ARGB8888, 1 + (int) (next() % 2));
                op.source.bit_pitch = 0;
                break;
            case 1:
                op.pattern.kind = GFX3D_PATTERN_MONO;
                break;
            case 2:
                op.source_key.mode = GFX3D_KEY_OFF;
                op.outcome[0].rop  = 0x55;
                break;
            default:
                op.source.x.step = 2;
                break;
        }
        compare_path("mono path near", &op, NULL);
    }
    summary("mono path");
}

/* STRETCH: same-format texels at 16.16 steps along x and any along y, nearest or linear, RGB 565 and four-byte
   formats, wide enough for the vector loops. */
static void
test_stretch_path(void)
{
    static const struct {
        gfx3d_format_t  format;
        gfx3d_convert_t convert;
        int             linear; /* 2: either */
    } kinds[] = {
        { GFX3D_FMT_RGB565,   GFX3D_CONVERT_CHANNELS, 2 },
        { GFX3D_FMT_RGB565,   GFX3D_CONVERT_BYTES,    0 },
        { GFX3D_FMT_ARGB1555, GFX3D_CONVERT_BYTES,    0 },
        { GFX3D_FMT_ARGB8888, GFX3D_CONVERT_CHANNELS, 2 },
        { GFX3D_FMT_ARGB8888, GFX3D_CONVERT_BYTES,    2 },
        { GFX3D_FMT_XRGB8888, GFX3D_CONVERT_BYTES,    2 }
    };
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 2400; i++) {
        const int            kind   = i % 6;
        const gfx3d_format_t format = kinds[kind].format;
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 120, 24);
        random_stretch(&op, format);
        place(&op.source.surface, format, 0);
        op.source.x.denominator = 65536;
        op.source.x.step        = (next() % 2) ? 32768 : (next() % (3u << 16));
        op.source.x.clamp       = 0;
        op.source.convert       = kinds[kind].convert;
        op.source.filter        = ((kinds[kind].linear == 1) || ((kinds[kind].linear == 2) && (next() % 2))) ? GFX3D_FILTER_LINEAR
                                                                                                             : GFX3D_FILTER_NEAREST;
        op.source.bounded       = (i % 5) == 0;
        op.source.round         = 0;
        op.pattern.transparent  = 0;
        op.outcome[0].rop       = 0xcc;
        op.write_mask           = open_mask(bytes);
        displace(&op.dst, i / 6);
        if ((i % 9) == 4) {
            op.source.surface.buffer.offset = VRAM - (uint32_t) range(1, 4000);
            op.source.surface.wrap          = next() % 2;
        }
        if ((i % 8) == 3) {
            op.clip_left = INT_MIN;
            op.clip_top  = INT_MIN;
        }
        random_clip_rects(&op);
        compare_path("stretch path", &op, "stretch");

        /* a step away: x steps not 16.16, held stepping back or a rounding filter, source tiles, a blend, a key,
           RGB 565 bytes filtered */
        switch (i % 5) {
            case 0:
                if (i % 4 == 1)
                    op.source.x.denominator = 65535;
                else if (i % 4 == 3) { /* held, stepping back */
                    op.source.x.clamp = 1;
                    op.source.x.step  = 0u - op.source.x.step;
                } else {
                    op.source.filter = GFX3D_FILTER_LINEAR;
                    op.source.round  = 1;
                }
                break;
            case 1:
                place(&op.source.surface, format, 1 + (int) (next() % 2));
                break;
            case 2:
                op.blend.enable = 1;
                break;
            case 3:
                op.dest_key.mode = GFX3D_KEY_EQUAL;
                break;
            default:
                op.dst.format            = GFX3D_FMT_RGB565;
                op.source.surface.format = GFX3D_FMT_RGB565;
                op.source.convert        = GFX3D_CONVERT_BYTES;
                op.source.filter         = GFX3D_FILTER_LINEAR;
                break;
        }
        compare_path("stretch path near", &op, stepped_or(&op, blend_or_generic(&op)));
    }
    summary("stretch path");
}

/* STEPPED: same-format nearest texels of one to four bytes at steps along x whose denominator is not 65536, by counts
   of texels over pixels as the 3dfx Banshee's stretch steps, some with an accumulator that wraps. A step away: a
   texel a pixel is a copy's, a still source's and a held one's steps are no stretch's, and source tiles, a filter
   or a key leave the path. */
static void
test_stepped_path(void)
{
    static const gfx3d_format_t kinds[5] = { GFX3D_FMT_CI8, GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_XRGB8888, GFX3D_FMT_ARGB8888 };
    static const gfx3d_step_t   unit     = { 0, 1, 1, INT32_MAX, 0 };
    gfx3d_blit_t                op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 2400; i++) {
        const gfx3d_format_t format = kinds[i % 5];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);
        const uint32_t       den    = (i % 3) ? (uint32_t) range(2, 8192) : (65537 + next() % 100000);
        const char          *near;

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 120, 24);
        random_stretch(&op, format);
        place(&op.source.surface, format, 0);
        op.source.x.denominator = den;
        op.source.x.step        = 1 + next() % (3 * den);
        op.source.x.step += op.source.x.step == den;
        op.source.x.phase      = ((i % 13) == 5) ? (0u - (uint32_t) range(1, 5000)) : (next() % (4 * den));
        op.source.x.clamp      = 0;
        op.source.convert      = (((i % 5) == 1) && (next() % 2)) ? GFX3D_CONVERT_CHANNELS : GFX3D_CONVERT_BYTES;
        op.source.filter       = GFX3D_FILTER_NEAREST;
        op.source.bounded      = (i % 5) == 0;
        op.source.round        = 0;
        op.pattern.transparent = 0;
        op.outcome[0].rop      = 0xcc;
        op.write_mask          = open_mask(bytes);
        displace(&op.dst, i / 5);
        if ((i % 9) == 4) {
            op.source.surface.buffer.offset = VRAM - (uint32_t) range(1, 4000);
            op.source.surface.wrap          = next() % 2;
        }
        if ((i % 8) == 3) {
            op.clip_left = INT_MIN;
            op.clip_top  = INT_MIN;
        }
        random_clip_rects(&op);
        compare_path("stepped path", &op, "stepped");

        near = NULL;
        switch (i % 6) {
            case 0: /* a texel a pixel: a copy, whose path it keeps */
                op.source.x       = unit;
                op.source.bounded = 0;
                near              = "copy";
                break;
            case 1: /* a still source, over its denominator or over one */
                op.source.x.step = 0;
                if ((i / 6) % 2)
                    op.source.x.denominator = 1;
                break;
            case 2:
                op.source.x.step = op.source.x.denominator;
                break;
            case 3: /* held */
                op.source.x.clamp = 1;
                op.source.x.limit = CANVAS_W;
                break;
            case 4: /* tiles, which hold no packed 24 bpp: that source stays in rows */
                place(&op.source.surface, format, 1 + (int) (next() % 2));
                near = (op.source.surface.buffer.layout == GFX3D_LAYOUT_TILES) ? NULL : "stepped";
                break;
            default:
                if ((i / 6) % 2)
                    op.source.filter = GFX3D_FILTER_LINEAR;
                else
                    op.dest_key.mode = GFX3D_KEY_EQUAL;
                break;
        }
        compare_path("stepped path near", &op, near);
    }
    summary("stepped path");
}

/* An axis of whole texels a pixel, or at times none (with still), over a denominator of 65536, any or none; its phase
   past a texel at times, or wrapping its accumulator; its limit, which a linear filter holds its next texel at,
   inside the canvas at times. */
static void
predict_step(gfx3d_step_t *s, int still)
{
    const uint32_t den = (next() % 3) ? 65536 : ((next() % 2) ? (uint32_t) range(2, 5000) : 1);

    memset(s, 0, sizeof(gfx3d_step_t));
    s->denominator = den;
    s->step        = (still && !(next() % 6)) ? 0 : den;
    s->phase       = (next() % 13) ? (next() % (3 * den)) : (0u - (uint32_t) range(1, 70000));
    s->limit       = (next() % 5) ? INT32_MAX : range(0, CANVAS_W);
}

/* PREDICT: Y8 from Y8 by its channels, as the ATI MPEG engines predict a block (vid_ati_mpeg.c): nearest texels or
   a linear filter rounded once, at whole or still steps; a residual at whole or still steps, in vram or in memory of
   its own; stored or averaged, rounded or not; displaced, into tiles at times, and clipped; and in place (from tiles,
   the generic path), the destination's own pixels and
   a residual added over them, or a texel off, each pixel told even where it stays as it was. A step away: a luma matrix of its own, another raster operation, a
   filter not rounded once or of fewer bits, a step of no whole texel, a key, an average in pieces, a source of
   another format, or one in tiles leave the path. */
static void
test_predict_path(void)
{
    static const gfx3d_rgb_yuv_matrix_t none = { 0 };
    gfx3d_blit_t                        op;

    randomize(vram, VRAM);
    randomize(other, OTHER);
    for (int i = 0; i < 2400; i++) {
        const int   linear   = i % 2;
        const int   in_place = (i % 9) == 7;
        const int   residual = ((i / 2) % 2) || !(i % 8) || in_place;
        const int   average  = (i / 4) % 2;
        const char *taken;

        random_blit(&op, GFX3D_FMT_Y8);
        random_rects(&op, range(1, RECTS + 1), 20, 18);
        memset(&op.source, 0, sizeof(op.source));
        memset(&op.source_key, 0, sizeof(op.source_key));
        memset(&op.dest_key, 0, sizeof(op.dest_key));
        op.pattern.transparent = 0;
        op.source.kind         = GFX3D_BLIT_SRC_SURFACE;
        op.source.convert      = GFX3D_CONVERT_CHANNELS;
        place(&op.source.surface, GFX3D_FMT_Y8, 0);
        predict_step(&op.source.x, 1);
        predict_step(&op.source.y, 1);
        if (linear) {
            op.source.filter      = GFX3D_FILTER_LINEAR;
            op.source.round       = 1;
            op.source.round_once  = 1;
            op.source.weight_bits = (next() % 2) ? 8 : 0;
        }
        if (residual) {
            op.source.residual.enable = 1;
            place(&op.source.residual.surface, GFX3D_FMT_RGB565, 0); /* two bytes a texel */
            if (next() % 2) {
                op.source.residual.surface.buffer.memory = &other_mem;
                op.source.residual.surface.buffer.offset %= OTHER / 2;
            }
            predict_step(&op.source.residual.x, 1);
            predict_step(&op.source.residual.y, 1);
        }
        op.outcome[0].action = average ? GFX3D_BLIT_STORE_AVERAGE : GFX3D_BLIT_STORE_ROP;
        op.outcome[0].rop    = 0xcc;
        op.average_round     = next() % 2;
        op.average_breaks    = next() & ~0x7fu; /* past a pixel's bits */
        op.write_mask        = open_mask(1);
        displace(&op.dst, i / 2);
        if ((i % 11) == 4) {
            op.source.surface.buffer.offset = VRAM - (uint32_t) range(1, 4000);
            op.source.surface.wrap          = next() % 2;
        }
        if (in_place) { /* the destination's own pixels, or a texel off */
            const int off = (i / 9) % 3;

            op.source.surface        = op.dst;
            op.source.surface.format = GFX3D_FMT_Y8;
            op.source.filter         = GFX3D_FILTER_NEAREST;
            op.source.x              = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
            op.source.y              = op.source.x;
            for (unsigned int k = 0; k < op.rect_count; k++) {
                rects[k].src_x = rects[k].left + ((off == 1) ? 1 : 0);
                rects[k].src_y = rects[k].top + ((off == 2) ? 1 : 0);
            }
        }
        random_clip_rects(&op);
        compare_path("predict path", &op, (op.source.surface.buffer.layout == GFX3D_LAYOUT_ROWS) ? "predict" : NULL);

        switch (i % 9) {
            case 0:
                random_rgb_yuv(&op.to_yuv);
                if (!memcmp(&op.to_yuv, &none, sizeof(none)))
                    op.to_yuv.shift = 8;
                break;
            case 1:
                op.outcome[0].action = GFX3D_BLIT_STORE_ROP;
                op.outcome[0].rop    = 0x33;
                break;
            case 2:
                op.source.filter     = GFX3D_FILTER_LINEAR;
                op.source.round      = 1;
                op.source.round_once = 0;
                break;
            case 3:
                op.source.filter      = GFX3D_FILTER_LINEAR;
                op.source.round       = 1;
                op.source.round_once  = 1;
                op.source.weight_bits = 4;
                break;
            case 4:
                op.source.x.step = op.source.x.denominator + 1;
                break;
            case 5:
                op.source_key.mode = GFX3D_KEY_EQUAL;
                op.source_key.key  = next();
                op.source_key.mask = 0xff;
                break;
            case 6:
                op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
                op.average_breaks    = 0x0f;
                break;
            case 7:
                op.source.surface.format = GFX3D_FMT_RGB332;
                break;
            default:
                place(&op.source.surface, GFX3D_FMT_Y8, 1 + (int) (next() % 2));
                break;
        }
        taken = gfx3d_blit_path(&vram_mem, &op, NULL, NULL);
        CHECK(!taken || strcmp(taken, "predict"));
        compare("predict path near", &op);
    }

    /* in place with a residual of 0, which changes nothing: each pixel is still told */
    {
        const gfx3d_memory_t told   = { told_vram, VRAM, NULL, 0, note_written, flat_told };
        const char          *path;
        int                  untold = 0;

        gfx3d_blit_reset(&op);
        place(&op.dst, GFX3D_FMT_Y8, 0);
        rects[0]                                 = (gfx3d_blit_rect_t) { .left = 3, .top = 2, .right = 19, .bottom = 12, .src_x = 3, .src_y = 2 };
        op.rects                                 = rects;
        op.rect_count                            = 1;
        op.source.kind                           = GFX3D_BLIT_SRC_SURFACE;
        op.source.convert                        = GFX3D_CONVERT_CHANNELS;
        op.source.surface                        = op.dst;
        op.source.residual.enable                = 1;
        op.source.residual.surface.format        = GFX3D_FMT_RGB565;
        op.source.residual.surface.buffer.memory = &other_mem;
        op.source.residual.surface.buffer.pitch  = 64;
        memset(other, 0, OTHER);
        path = gfx3d_blit_path(&vram_mem, &op, NULL, NULL);
        CHECK(path && !strcmp(path, "predict"));
        memcpy(told_vram, vram, VRAM);
        memset(flat_told, 0, VRAM);
        gfx3d_blit_memory(&told, &op);
        CHECK(!memcmp(told_vram, vram, VRAM));
        for (int y = 2; y < 12; y++)
            for (int x = 3; x < 19; x++)
                untold += !flat_told[gfx3d_address(&op.dst.buffer, x, y, 1)];
        CHECK(!untold);
    }
    summary("predict path");
}

/* LINE: lines of fixed S, read once as copied, each P storing a value or keeping D. */
static void
test_line_path(void)
{
    static const uint8_t rops[] = { 0xcc, 0xf0, 0x33, 0xaa };
    gfx3d_blit_t         op;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;

    randomize(vram, VRAM);
    for (int i = 0; i < 1500; i++) {
        const gfx3d_format_t format = formats[i % FORMATS];
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);
        const char          *taken;
        int                  packs;

        random_blit(&op, format);
        random_source(&op, (gfx3d_blit_source_kind_t) (next() % 5), next() % 2);
        /* a colour into 4:2:2 packs at each pixel's place in its pair, which the line path does not */
        packs = (format == GFX3D_FMT_YUYV)
            && ((op.source.kind == GFX3D_BLIT_SRC_GRADIENT)
                || ((op.source.kind == GFX3D_BLIT_SRC_SURFACE) && (op.source.convert != GFX3D_CONVERT_BYTES)));
        if (reads_memory_kind(op.source.kind))
            op.order = GFX3D_BLIT_AS_COPIED;
        op.outcome[0].rop = (next() % 2) ? rops[next() % 4] : rop_without_d();
        op.write_mask     = open_mask(bytes);
        random_source_key(&op, GFX3D_BLIT_STORE_KEY_XOR, 0);
        displace(&op.dst, i / FORMATS);
        random_clip_rects(&op);
        random_walk(&walk);
        random_line_pattern(&pattern, bytes);
        taken = gfx3d_blit_path(&vram_mem, &op, &walk, &pattern);
        CHECK(!walk.pixels || (packs ? !taken : (taken && !strcmp(taken, "line"))));
        compare_draw("line path", &op, &walk, &pattern);

        /* without a pattern of its own, the blit's: one P, unless an operation of P reads a mono or colour one */
        random_pattern(&op.pattern, (gfx3d_pattern_kind_t) (next() % 3), bytes);
        op.pattern.transparent = 0;
        taken                  = gfx3d_blit_path(&vram_mem, &op, &walk, NULL);
        CHECK(!walk.pixels
              || ((!packs && ((op.pattern.kind == GFX3D_PATTERN_SOLID) || !(gfx3d_rop_operands(op.outcome[0].rop) & GFX3D_ROP_P)))
                      ? (taken && !strcmp(taken, "line"))
                      : !taken));
        compare_draw("line path", &op, &walk, NULL);

        /* a step away: an operation of D, a source read at each pixel */
        if (i % 2) {
            random_source(&op, GFX3D_BLIT_SRC_SOLID, 0);
            op.source_key.mode = GFX3D_KEY_OFF;
            op.outcome[0].rop  = 0x55;
        } else {
            random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
            op.order = GFX3D_BLIT_WALKED;
        }
        CHECK(!gfx3d_blit_path(&vram_mem, &op, &walk, &pattern));
        compare_draw("line path near", &op, &walk, &pattern);
    }
    summary("line path");
}

/* A surface copied onto itself a few pixels away in each direction, in either order and walk, through any ROP and
   pattern, keys, rows of either pitch and tiles: the generic path without a copy of the source, and the copy paths,
   keep the order the generic path reads and writes in. */
static void
test_overlap_paths(void)
{
    static const gfx3d_format_t overlapped[] = { GFX3D_FMT_RGB332, GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888 };
    gfx3d_blit_t                op;

    randomize(vram, VRAM);
    for (int i = 0; i < 3000; i++) {
        const gfx3d_format_t format = overlapped[i % 4];
        const int            dx     = range(-9, 10);
        const int            dy     = range(-4, 5);

        random_blit(&op, format);
        op.source.kind = GFX3D_BLIT_SRC_SURFACE;
        switch ((i / 4) % 4) {
            case 0: /* copy */
                op.pattern.transparent = 0;
                op.outcome[0].rop      = 0xcc;
                break;
            case 1: /* key copy */
                op.pattern.transparent = 0;
                op.source_key.mode     = GFX3D_KEY_EQUAL;
                op.source_key.mask     = 3;
                op.outcome[0].rop      = 0xcc;
                op.outcome[2].action   = GFX3D_BLIT_STORE_NOTHING;
                break;
            default: /* any */
                break;
        }
        if ((i % 9) == 0)
            place(&op.dst, format, 1 + (int) (next() % 2));
        op.source.surface = op.dst;
        if ((i % 9) == 1)
            op.source.surface.buffer.pitch += (uint32_t) gfx3d_bytes_per_pixel(format);
        op.rect_count = (unsigned int) range(1, 3);
        for (unsigned int r = 0; r < op.rect_count; r++) {
            rects[r].src_x  = range(0, 40);
            rects[r].src_y  = range(0, 20);
            rects[r].left   = rects[r].src_x + dx;
            rects[r].top    = rects[r].src_y + dy;
            rects[r].right  = rects[r].left + range(1, 30);
            rects[r].bottom = rects[r].top + range(1, 12);
        }
        random_clip_rects(&op);
        compare("overlap paths", &op);
    }
    summary("overlap paths");
}

/* A copy from a memory over vram's own bytes, its pages turned by some, onto the rows above those it reads: the
   rectangle reads its source as memory held it before it, though the addresses of the two memories do not compare. */
static void
test_aliased_memories(void)
{
    static uint8_t       generic[VRAM];
    static uint32_t      turned[PAGES];
    const gfx3d_memory_t aliased = { vram, VRAM, turned, PAGE_SHIFT, NULL, NULL };
    gfx3d_blit_t         op;

    for (int i = 0; i < 200; i++) {
        const uint32_t turn = (uint32_t) range(1, PAGES);

        for (uint32_t p = 0; p < PAGES; p++)
            turned[p] = ((p + turn) % PAGES) << PAGE_SHIFT;
        randomize(vram, VRAM);
        random_blit(&op, formats[i % FORMATS]);
        op.pattern.kind   = GFX3D_PATTERN_SOLID;
        op.outcome[0].rop = 0xcc;
        op.order          = GFX3D_BLIT_AS_COPIED;
        op.source.kind    = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface = op.dst;
        op.dst.buffer.offset %= VRAM / 2;
        /* source row r is destination row r - 1 in vram */
        op.source.surface.buffer.memory = &aliased;
        op.source.surface.buffer.offset = (op.dst.buffer.offset - op.dst.buffer.pitch - (turn << PAGE_SHIFT)) % VRAM;
        op.rect_count                   = 1;
        rects[0]                        = (gfx3d_blit_rect_t) { 0, 1, range(1, CANVAS_W), range(2, CANVAS_H), 0, 1 };
        gfx3d_blit_set_mode(GFX3D_BLIT_GENERIC);
        memcpy(before_vram, vram, VRAM);
        gfx3d_blit_memory(&vram_mem, &op);
        memcpy(generic, vram, VRAM);
        memcpy(vram, before_vram, VRAM);
        gfx3d_blit_set_mode(GFX3D_BLIT_FAST);
        gfx3d_blit_memory(&vram_mem, &op);
        if (memcmp(vram, generic, VRAM)) {
            fprintf(stderr, "aliased memories case %d: not as the generic path draws\n", i);
            failures++;
        }
        cases++;
    }
    summary("aliased memories");
}

/* Held steps forward take the copy and stretch paths, and draw as the reference: rows whose texels stay inside the
   source as unheld steps read them, and those where the hold engages, at either edge, as held. */
static void
test_held_paths(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 1200; i++) {
        const gfx3d_format_t format  = (i % 2) ? GFX3D_FMT_RGB565 : GFX3D_FMT_ARGB8888;
        const int            stretch = (i / 2) % 2;

        random_blit(&op, format);
        random_rects(&op, range(1, RECTS + 1), 60, 12);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        op.pattern.transparent = 0;
        op.outcome[0].rop      = 0xcc;
        op.write_mask          = open_mask(gfx3d_bytes_per_pixel(format));
        op.order               = GFX3D_BLIT_AS_COPIED;
        op.source.convert      = GFX3D_CONVERT_CHANNELS; /* the format's own, packing back */
        op.source.x.clamp      = 1;
        op.source.y.clamp      = 1;
        op.source.x.limit      = (i % 3) ? 2 * CANVAS_W : range(4, 40); /* the hold engages at times */
        op.source.y.limit      = 2 * CANVAS_H;
        if (stretch) {
            op.source.x.denominator = 65536;
            op.source.x.step        = (uint32_t) range(1 << 14, 3 << 16);
            op.source.x.phase       = (uint32_t) range(0, 1 << 16);
            op.source.filter        = (i % 4) >= 2 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
        }
        for (int r = 0; r < RECTS; r++)
            rects[r].src_x = (i % 5) ? range(0, 20) : range(-8, 0);
        compare_path("held paths", &op, stretch ? "stretch" : "copy");
    }
    summary("held paths");
}

/* Blended copies and nearest stretches take the blend path and draw as the reference: every factor, operation and
   wrap, the colour passed or weighed by a constant colour or any combine, of every format that packs, through a
   source key at times, held steps at times, into paged memory too. */
static void
test_blend_path(void)
{
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    for (int i = 0; i < 3000; i++) {
        const gfx3d_format_t to   = rgb_formats[i % RGB_FORMATS];
        const gfx3d_format_t from = (next() % 2) ? to : rgb_formats[next() % RGB_FORMATS];

        random_blit(&op, to);
        random_rects(&op, range(1, RECTS + 1), 60, 12);
        random_source(&op, GFX3D_BLIT_SRC_SURFACE, 0);
        place(&op.source.surface, from, 0);
        op.source.convert      = ((from == to) && (next() % 2)) ? GFX3D_CONVERT_BYTES : GFX3D_CONVERT_CHANNELS;
        op.pattern.transparent = 0;
        op.outcome[0].rop      = 0xcc;
        op.write_mask          = open_mask(gfx3d_bytes_per_pixel(to));
        random_blend(&op.blend);
        switch ((i / RGB_FORMATS) % 3) {
            case 0: /* as NVIDIA's beta: the colour weighed by a constant, over the destination by its alpha or alone */
                op.blend.src  = GFX3D_BLEND_ONE;
                op.blend.dst  = (next() % 2) ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_ZERO;
                op.blend.op   = GFX3D_BLEND_OP_ADD;
                op.blend.wrap = 0;
                memset(&op.blend.rgb, 0, sizeof(op.blend.rgb));
                memset(&op.blend.alpha, 0, sizeof(op.blend.alpha));
                op.blend.rgb.a.source       = GFX3D_SOURCE_TEXEL;
                op.blend.rgb.c.source       = GFX3D_SOURCE_COLOR0;
                op.blend.alpha.a.source     = GFX3D_SOURCE_TEXEL;
                op.blend.alpha.c.source     = (next() % 2) ? GFX3D_SOURCE_COLOR0 : GFX3D_SOURCE_ZERO;
                op.blend.alpha.c.complement = op.blend.alpha.c.source == GFX3D_SOURCE_ZERO;
                break;
            case 1: /* the colour passed */
                memset(&op.blend.rgb, 0, sizeof(op.blend.rgb));
                op.blend.rgb.a.source     = GFX3D_SOURCE_TEXEL;
                op.blend.rgb.c.complement = 1;
                break;
            default:
                break;
        }
        if (next() % 3) { /* nearest steps of a stretch */
            random_step(&op.source.x);
            random_step(&op.source.y);
        }
        if (!(next() % 4)) {
            op.source_key.mode   = GFX3D_KEY_EQUAL;
            op.source_key.mask   = 3;
            op.source_key.key    = next();
            op.outcome[2].action = GFX3D_BLIT_STORE_NOTHING;
        }
        compare_path("blend path", &op, "blend");
    }
    summary("blend path");
}

/* The vector loops against the one-pixel loop on the same rows, wide and narrow, the destination clear of the
   source and over it. */
static void
test_stretch_rows(void)
{
    static const char  *units[] = { "no vector loops", "Advanced SIMD", "SSE2" };
    static uint8_t      rows[2][4096];
    static uint8_t      vector[4096 + 64];
    static uint8_t      scalar[4096 + 64];
    gfx3d_stretch_row_t row;
    char                name[64];

    for (int i = 0; i < 6000; i++) {
        const int          over  = (i % 5) == 4; /* the destination over the first row */
        const unsigned int bytes = (i % 2) ? 4 : 2;
        uint32_t           texels;

        memset(&row, 0, sizeof(row));
        row.four   = bytes == 4;
        row.linear = (i % 7) != 0;
        row.w      = range(1, 140);
        row.xskip  = (uint32_t) range(0, 40);
        row.xinc   = next() % ((i % 3) ? (3u << 16) : (1u << 18));
        row.xph    = next() % (4u << 16);
        row.sx0    = -(int) ((row.xph + row.xskip * row.xinc) >> 16);
        row.wy     = next() & 0xff;
        texels     = (uint32_t) (row.sx0 + (int) ((row.xph + (row.xskip + (uint32_t) row.w - 1) * row.xinc) >> 16)) + 2;
        row.sxlim  = (next() % 2) ? INT_MAX : range(-2, (int) texels + 2);
        row.span   = (size_t) texels * bytes;
        if ((row.span + (size_t) row.w * bytes) > sizeof(rows[0]))
            continue;
        randomize(rows[0], sizeof(rows[0]));
        randomize(rows[1], sizeof(rows[1]));
        randomize(vector, sizeof(vector));
        memcpy(scalar, vector, sizeof(scalar));
        if (over) {
            /* both rows in the destination's buffer, the destination over the first */
            memcpy(vector, rows[0], row.span);
            memcpy(scalar, rows[0], row.span);
        }
        row.s0 = over ? vector : rows[0];
        row.s1 = rows[1];
        row.d  = over ? (vector + range(0, (int) row.span)) : (vector + 16);
        gfx3d_blit_stretch_row(&row, 1);
        row.s0 = over ? scalar : rows[0];
        row.d  = scalar + (row.d - vector);
        gfx3d_blit_stretch_row(&row, 0);
        if (memcmp(vector, scalar, sizeof(vector))) {
            fprintf(stderr, "stretch rows case %d: the vector loop differs from the one-pixel loop\n", i);
            failures++;
        }
        cases++;
    }
    snprintf(name, sizeof(name), "stretch rows (%s)", units[gfx3d_blit_stretch_vector()]);
    summary(name);
}

/* A fast path gone wrong: the generic path's bytes, then the first byte of the footprint flipped. */
static void
broken_draw(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
            const gfx3d_line_pattern_t *pattern)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    gfx3d_blit_set_mode(GFX3D_BLIT_GENERIC);
    if (walk)
        gfx3d_blit_line_memory(mem, op, walk, pattern);
    else
        gfx3d_blit_memory(mem, op);
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);
    gfx3d_blit_footprint(op, walk, mem->size, &dst, &src);
    if (dst.size)
        mem->base[dst.offset] ^= 0x5a;
}

/* As broken_draw, the byte it breaks found through the memory's pages. */
static void
broken_paged_draw(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                  const gfx3d_line_pattern_t *pattern)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    gfx3d_blit_set_mode(GFX3D_BLIT_GENERIC);
    gfx3d_blit_memory(mem, op);
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);
    (void) walk;
    (void) pattern;
    gfx3d_blit_footprint(op, NULL, mem->size, &dst, &src);
    if (dst.size)
        *gfx3d_memory_ptr(mem, dst.offset + 1) ^= 0x5a;
}

static void
fast_draw(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
          const gfx3d_line_pattern_t *pattern)
{
    if (walk)
        gfx3d_blit_line_memory(mem, op, walk, pattern);
    else
        gfx3d_blit_memory(mem, op);
}

/* Verify mode: every fast path's cases again, each drawn by both paths, compared without a difference; and the
   comparison of a path that differs, which logs one line and keeps the generic path's bytes. */
static void
test_verify(void)
{
    gfx3d_blit_t         op;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;

    gfx3d_blit_set_mode(GFX3D_BLIT_VERIFY);
    blit_logs = 0;
    test_fill_path();
    test_copy_path();
    test_key_copy_path();
    test_rop_path();
    test_mono_path();
    test_stretch_path();
    test_stepped_path();
    test_predict_path();
    test_line_path();
    test_overlap_paths();
    test_overlap();
    CHECK(blit_logs == 0);
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);

    randomize(vram, VRAM);
    for (int i = 0; i < 3; i++) {
        const gfx3d_line_walk_t *line = NULL;

        random_blit(&op, GFX3D_FMT_RGB565);
        random_source(&op, (i == 1) ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_SOLID, 0);
        op.pattern.kind   = GFX3D_PATTERN_SOLID;
        op.outcome[0].rop = 0xcc;
        op.clip_left      = 0;
        op.clip_top       = 0;
        op.clip_right     = CANVAS_W;
        op.clip_bottom    = CANVAS_H;
        op.rect_count     = 1;
        rects[0].left     = 4;
        rects[0].top      = 4;
        rects[0].right    = 10;
        rects[0].bottom   = 10;
        if (i == 2) {
            memset(&walk, 0, sizeof(walk));
            memset(&pattern, 0, sizeof(pattern));
            walk.x      = 4;
            walk.y      = 4;
            walk.pixels = 10;
            walk.x_step = 1;
            line        = &walk;
        }
        memcpy(before_vram, vram, VRAM);
        ref_draw(&vram_mem, &op, line, &pattern);
        memcpy(expected_vram, vram, VRAM);
        memcpy(vram, before_vram, VRAM);
        CHECK(gfx3d_blit_path(&vram_mem, &op, line, &pattern) != NULL);
        CHECK(gfx3d_blit_verify(fast_draw, &vram_mem, &op, line, &pattern));
        CHECK(!memcmp(vram, expected_vram, VRAM) && (blit_logs == i));
        memcpy(vram, before_vram, VRAM);
        CHECK(!gfx3d_blit_verify(broken_draw, &vram_mem, &op, line, &pattern));
        CHECK(!memcmp(vram, expected_vram, VRAM) && (blit_logs == (i + 1)));
        cases++;
    }

    /* in a paged memory, the bytes compared through its pages */
    {
        const gfx3d_memory_t paged = { paged_vram, VRAM, page_at, PAGE_SHIFT, NULL, NULL };
        int                  logs;

        scramble_pages();
        randomize(paged_vram, VRAM);
        random_blit(&op, GFX3D_FMT_RGB565);
        random_source(&op, GFX3D_BLIT_SRC_SOLID, 0);
        op.pattern.kind      = GFX3D_PATTERN_SOLID;
        op.outcome[0].rop    = 0xcc;
        op.clip_rects        = 0;
        op.clip_left         = 0;
        op.clip_top          = 0;
        op.clip_right        = 2048;
        op.clip_bottom       = 16;
        op.dst.buffer.offset = 0;
        op.dst.buffer.pitch  = 4096;
        op.rect_count        = 1;
        rects[0]             = (gfx3d_blit_rect_t) { 100, 2, 1500, 6, 0, 0 }; /* rows across pages */
        logs                 = blit_logs;
        CHECK(gfx3d_blit_verify(fast_draw, &paged, &op, NULL, NULL) && (blit_logs == logs));
        CHECK(!gfx3d_blit_verify(broken_paged_draw, &paged, &op, NULL, NULL) && (blit_logs == (logs + 1)));
        blit_logs = logs;
        cases++;
    }

    /* a wrapping run past 2^32 in memory whose size does not divide it: fast as generic, each byte wrapping */
    gfx3d_blit_reset(&op);
    op.dst.buffer.offset = 0xfffffff0;
    op.dst.wrap          = 1;
    op.source.kind       = GFX3D_BLIT_SRC_SOLID;
    op.source.value      = 0x1234;
    op.rect_count        = 1;
    op.rects             = rects;
    rects[0].left        = 0;
    rects[0].top         = 0;
    rects[0].right       = 16;
    rects[0].bottom      = 1;
    randomize(host, HOST);
    CHECK(gfx3d_blit_verify(fast_draw, &host_mem, &op, NULL, NULL) && (blit_logs == 3));
    summary("verify");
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
    CHECK((op.source.x.limit == INT32_MAX) && (op.source.y.limit == INT32_MAX));
    CHECK((op.source.filter == GFX3D_FILTER_NEAREST) && (op.source.convert == GFX3D_CONVERT_BYTES) && !op.blend.enable);
    CHECK((op.blend.rgb.a.source == GFX3D_SOURCE_TEXEL) && (op.blend.rgb.c.source == GFX3D_SOURCE_ZERO) && op.blend.rgb.c.complement
          && !op.blend.color0);
    for (int k = 0; k < 4; k++)
        CHECK((op.outcome[k].action == GFX3D_BLIT_STORE_ROP) && (op.outcome[k].rop == 0xcc));
    CHECK((op.source_key.mode == GFX3D_KEY_OFF) && (op.dest_key.mode == GFX3D_KEY_OFF));
    /* no selector, its steps copies as the source's; no average's breaks */
    CHECK((op.select.kind == GFX3D_SELECT_NONE) && (op.select.x.step == 1) && (op.select.y.denominator == 1)
          && (op.select.x.limit == INT32_MAX) && !op.average_breaks);
    /* pixels under a byte from its top bits */
    CHECK(!op.dst.lsb_first && !op.source.surface.lsb_first && !op.select.surface.lsb_first);
    /* nor packed 24 bpp, and a linear filter by 8 bits along x first */
    CHECK(!op.triples.enable && !op.triples.phase && !op.source.weight_bits && !op.source.rows_first);
    /* no keys on taps, no alpha mask */
    CHECK((op.source.key_taps == GFX3D_KEY_TAPS_NONE) && (op.source.alpha_mask == GFX3D_ALPHA_MASK_OFF));
    /* a key-converted K is S before the blend, into RGB565 and into 4:2:2 alike: the blend makes every pixel 0, so a key
       on a texel drops that pixel alone and a key of 0 drops none */
    for (int k = 0; k < 4; k++) {
        static const uint16_t texels[4] = { 0x1234, 0x8410, 0xf81f, 0x07e0 };
        const int             yuyv      = k / 2;
        const uint32_t        key       = (k % 2) ? 0 : (yuyv ? 0 : texels[1]);
        gfx3d_blit_t          kb;
        gfx3d_blit_rect_t     row = { 0, 0, 4, 1, 0, 0, 0, 0 };
        uint8_t               s_bytes[8];

        memcpy(s_bytes, texels, sizeof(texels));
        memcpy(vram, s_bytes, sizeof(s_bytes));
        memset(vram + 256, 0xa5, 8);
        gfx3d_blit_reset(&kb);
        kb.dst.format                  = yuyv ? GFX3D_FMT_YUYV : GFX3D_FMT_RGB565;
        kb.dst.buffer.offset           = 256;
        kb.dst.buffer.pitch            = 64;
        kb.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
        kb.source.surface.buffer.pitch = 64;
        kb.source.convert              = GFX3D_CONVERT_CHANNELS;
        kb.source.key_converted        = 1;
        kb.source_key.mode             = GFX3D_KEY_EQUAL;
        kb.source_key.mask             = 0xffff;
        kb.source_key.key              = key;
        kb.outcome[2].action           = GFX3D_BLIT_STORE_NOTHING;
        kb.blend.enable                = 1;
        kb.blend.src                   = GFX3D_BLEND_ZERO;
        kb.blend.dst                   = GFX3D_BLEND_ZERO;
        kb.rects                       = &row;
        kb.rect_count                  = 1;
        if (yuyv) { /* the key on pixel 1's own two bytes, as S packs into 4:2:2 */
            gfx3d_blit_t probe = kb;

            probe.source_key.mode = GFX3D_KEY_OFF;
            probe.blend.enable    = 0;
            gfx3d_blit_memory(&vram_mem, &probe);
            kb.source_key.key = (k % 2) ? 0 : (uint32_t) (vram[258] | (vram[259] << 8));
            memset(vram + 256, 0xa5, 8);
        }
        gfx3d_blit_memory(&vram_mem, &kb);
        for (int x = 0; x < 4; x++) {
            const uint32_t got  = vram[256 + 2 * x] | ((uint32_t) vram[257 + 2 * x] << 8);
            const int      kept = !(k % 2) && (x == 1); /* D left; else the blend's 0 */

            CHECK(got == (kept ? 0xa5a5u : 0));
        }
    }
    /* channels widened with their high bits again; the iterated alpha clamped */
    CHECK(!op.source.zero_extend && !op.blend.alpha_rule.shift && !op.blend.alpha_rule.bits && !op.blend.alpha_rule.zero_bit);
    /* K before the blend, and each of the blend's products rounded */
    CHECK(!op.source.key_after_blend && (op.blend.arithmetic == GFX3D_BLEND_TERMS));
    /* no residual, its steps copies */
    CHECK(!op.source.residual.enable && !op.source.residual.surface.buffer.memory && !op.source.residual.surface.buffer.offset
          && !op.source.residual.surface.buffer.pitch && (op.source.residual.x.step == 1) && (op.source.residual.y.denominator == 1)
          && (op.source.residual.x.limit == INT32_MAX));
    /* nothing reduced, no carry */
    CHECK(!op.reduce.dither && !op.reduce.diffuse && !op.reduce.round && !op.reduce.red_max && !op.carry);
    /* BT.601 into 4:2:2 */
    CHECK(!memcmp(&op.to_yuv, &(gfx3d_rgb_yuv_matrix_t) { 0 }, sizeof(op.to_yuv)));
    /* nor YUV filtered before conversion, its chroma at copies */
    CHECK((op.source.convert == GFX3D_CONVERT_BYTES) && !op.source.signed_chroma && (op.source.chroma_x.step == 1)
          && (op.source.chroma_x.denominator == 1) && (op.source.chroma_x.limit == INT32_MAX));
    /* no boundary, its steps copies */
    CHECK(!op.boundary.enable && !op.boundary.last_edge_off && (op.boundary.x.step == 1) && (op.boundary.y.denominator == 1)
          && (op.boundary.y.limit == INT32_MAX));

    randomize(vram, VRAM);
    memcpy(before_vram, vram, VRAM);
    op.dst.buffer.pitch            = 128;
    op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer.pitch = 128;
    op.rects                       = &r;
    op.rect_count                  = 1;
    /* and turned on as it is, the blend leaves S as it is */
    for (op.blend.enable = 0; op.blend.enable <= 1; op.blend.enable++) {
        memcpy(vram, before_vram, VRAM);
        gfx3d_blit_memory(&vram_mem, &op);
        for (int y = r.top; y < r.bottom; y++)
            CHECK(!memcmp(vram + y * 128 + r.left * 2, before_vram + (y - r.top + r.src_y) * 128 + r.src_x * 2,
                          (size_t) (r.right - r.left) * 2));
    }
}

/* A copy of w x h pixels from a surface of a format at 0 onto one of another at 8192, both 256 bytes a row, the
   destination preset to 0. */
static void
spelled_blit(gfx3d_blit_t *op, gfx3d_format_t from, gfx3d_format_t to, int w, int h)
{
    gfx3d_blit_reset(op);
    op->dst.format                  = to;
    op->dst.buffer.offset           = 8192;
    op->dst.buffer.pitch            = 256;
    op->source.kind                 = GFX3D_BLIT_SRC_SURFACE;
    op->source.surface.format       = from;
    op->source.surface.buffer.pitch = 256;
    rects[0].left                   = 0;
    rects[0].top                    = 0;
    rects[0].right                  = w;
    rects[0].bottom                 = h;
    rects[0].src_x                  = 0;
    rects[0].src_y                  = 0;
    op->rects                       = rects;
    op->rect_count                  = 1;
    memset(vram, 0, 2 * 8192);
}

/* Pixel (x, y) of a spelled blit's destination, after drawing it onto 0. */
static uint32_t
spelled_pixel(const gfx3d_blit_t *op, int x, int y)
{
    const unsigned int bytes = gfx3d_bytes_per_pixel(op->dst.format);

    memset(vram + 8192, 0, 8192);
    gfx3d_blit_memory(&vram_mem, op);
    cases++;
    return gfx3d_load_le(vram + gfx3d_address(&op->dst.buffer, x, y, bytes), bytes);
}

/* Values a RIVA 128 stores, drawn as its 2D pipeline would draw them: a solid fill of colour at w x h pixels from
   (0, 0) of a surface of a format at 0, 64 bytes a row, ROP 0xCC; drawn under verify, so a fast path stores what the
   generic path does. */
static void
chip_fill(gfx3d_blit_t *op, gfx3d_format_t format, uint32_t color, int w, int h)
{
    gfx3d_blit_reset(op);
    op->dst.format        = format;
    op->dst.buffer.pitch  = 64;
    op->source.kind       = GFX3D_BLIT_SRC_SOLID;
    op->source.value      = color;
    op->pattern.kind      = GFX3D_PATTERN_SOLID;
    rects[0].left         = 0;
    rects[0].top          = 0;
    rects[0].right        = w;
    rects[0].bottom       = h;
    rects[0].src_x        = 0;
    rects[0].src_y        = 0;
    op->rects             = rects;
    op->rect_count        = 1;
}

static void
chip_draw(const gfx3d_blit_t *op)
{
    const int before = blit_logs;

    gfx3d_blit_set_mode(GFX3D_BLIT_VERIFY);
    gfx3d_blit_memory(&vram_mem, op);
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);
    CHECK(blit_logs == before);
    cases++;
}

/* The high bit of a 15-bit pixel is the context's, whatever D held: P xor D of a pattern of 0 over 8000h and 0. */
static void
test_result_bits(void)
{
    gfx3d_blit_t op;

    for (uint32_t high = 0; high < 2; high++) {
        chip_fill(&op, GFX3D_FMT_XRGB1555, 0x1234, 2, 1);
        op.outcome[0].rop = 0x5a;
        op.result_clear   = 0x8000;
        op.result_set     = high << 15;
        vram[0]           = 0x00;
        vram[1]           = 0x80;
        vram[2]           = 0x00;
        vram[3]           = 0x00;
        chip_draw(&op);
        CHECK((gfx3d_load_le(vram, 2) == (high << 15)) && (gfx3d_load_le(vram + 2, 2) == (high << 15)));
    }
    summary("result bits");
}

/* X8R8G8B8 84h, 210h at 10 bits, dithered into 15 bits between 16 and 17 on a checkerboard. */
static void
test_dither_into_15_bits(void)
{
    static const uint16_t expected[2] = { 0x4631, 0x4210 };
    gfx3d_blit_t          op;

    chip_fill(&op, GFX3D_FMT_XRGB1555, 0x210u * 0x100401u, 8, 4);
    op.precision = GFX3D_BLIT_RGB10;
    op.dither    = &riva_dither;
    memset(vram, 0, 256);
    chip_draw(&op);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 8; x++)
            CHECK(gfx3d_load_le(vram + y * 64 + x * 2, 2) == expected[(x ^ y) & 1]);
    summary("dither into 15 bits");
}

/* A scaled image from planar 4:2:0 memory as the RIVA 128 scales one: the texel at 12.20 steps from -0.5, held to
   the image, its chroma at half, through BT.601 as the chip rounds it. */
static void
test_planar_yuv(void)
{
    const int    sw = 6;
    const int    sh = 4;
    const int    u0 = -0x80000;
    const int    v0 = 0x40000;
    const int    du = 0x9999a;
    const int    dv = 0xb0000;
    gfx3d_blit_t op;

    randomize(vram, VRAM);
    chip_fill(&op, GFX3D_FMT_XRGB8888, 0, 10, 6);
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.convert               = GFX3D_CONVERT_CHANNELS;
    op.source.surface.format        = GFX3D_FMT_YUV420;
    op.source.surface.buffer.offset = 0x1000;
    op.source.surface.buffer.pitch  = 8;
    op.source.chroma[0].offset      = 0x1100;
    op.source.chroma[0].pitch       = 4;
    op.source.chroma[1].offset      = 0x1200;
    op.source.chroma[1].pitch       = 4;
    for (int a = 0; a < 2; a++) {
        gfx3d_step_t *s = a ? &op.source.y : &op.source.x;

        s->phase       = (uint32_t) ((a ? v0 : u0) & 0xfffff);
        s->step        = (uint32_t) (a ? dv : du);
        s->denominator = 1u << 20;
        s->clamp       = 1;
        s->limit       = (a ? sh : sw) - 1;
    }
    rects[0].src_x = u0 >> 20; /* the floor */
    rects[0].src_y = v0 >> 20;
    chip_draw(&op);
    for (int y = 0; y < 6; y++)
        for (int x = 0; x < 10; x++) {
            const int64_t su  = ((int64_t) u0 + (int64_t) du * x) >> 20;
            const int64_t sv  = ((int64_t) v0 + (int64_t) dv * y) >> 20;
            const int     tu  = (int) ((su < 0) ? 0 : ((su > sw - 1) ? sw - 1 : su));
            const int     tv  = (int) ((sv < 0) ? 0 : ((sv > sh - 1) ? sh - 1 : sv));
            const int     yy  = 298 * (vram[0x1000 + tv * 8 + tu] - 16);
            const int     cu  = vram[0x1100 + (tv / 2) * 4 + tu / 2] - 128;
            const int     cv  = vram[0x1200 + (tv / 2) * 4 + tu / 2] - 128;
            const int     rgb[3] = { (yy + 409 * cv + 128) >> 8, (yy - 100 * cu - 208 * cv + 128) >> 8, (yy + 516 * cu + 128) >> 8 };
            uint32_t      expected = 0;

            for (int c = 0; c < 3; c++)
                expected |= (uint32_t) ((rgb[c] < 0) ? 0 : ((rgb[c] > 255) ? 255 : rgb[c])) << (16 - 8 * c);
            CHECK(gfx3d_load_le(vram + y * 64 + x * 4, 4) == expected);
        }
    summary("planar yuv");
}

/* The RIVA 128's Z points, transcribed: its compare, write enables, dither of a 10-bit channel into 5 bits and blend
   of 5-bit channels by a 4-bit factor. */
static int
riva_compare(unsigned int func, uint32_t a, uint32_t b)
{
    switch (func) {
        case 1:
            return 0;
        case 2:
            return a < b;
        case 3:
            return a == b;
        case 0:
        case 4:
            return a <= b;
        case 5:
            return a > b;
        case 6:
            return a != b;
        case 7:
            return a >= b;
        default:
            return 1;
    }
}

static int
riva_write_enable(unsigned int func, int zeta, int alpha)
{
    switch (func) {
        case 1:
            return alpha;
        case 2:
            return alpha && zeta;
        case 3:
            return zeta;
        case 4:
            return 1;
        default:
            return 0;
    }
}

static uint32_t
riva_dither10to5(uint32_t v, int x, int y, int green)
{
    const uint32_t top = v >> 5;

    return top + ((top < 31) && riva_dither_bit((v >> 2) & 7, x, y, green));
}

static uint32_t
riva_zblend(uint32_t f, uint32_t d, uint32_t s)
{
    if (f >= 15)
        return s;
    return f ? ((d * (16 - f) + s * f) >> 4) : d;
}

/* A Z point at (x, y) of an A8R8G8B8 colour, its alpha enabled or not, with zeta, the configuration and alpha
   registers and the dither bit, over a colour pixel and a zeta word, which may be one. */
typedef struct riva_zpoint_t {
    uint32_t color;
    int      alpha_on;
    int      zeta_on;
    uint32_t config;
    uint32_t alpha;
    int      dither;
    uint16_t zeta;
} riva_zpoint_t;

static void
riva_zpoint(const riva_zpoint_t *zp, int x, int y, uint16_t *z, uint16_t *pixel)
{
    const uint32_t sa      = zp->alpha_on ? (zp->color >> 24) : 0xff;
    const uint32_t chan[3] = { ((zp->color >> 16) & 0xff) << 2, ((zp->color >> 8) & 0xff) << 2, (zp->color & 0xff) << 2 };
    const int      zt      = zp->zeta_on ? riva_compare((zp->config >> 16) & 15, zp->zeta, *z) : 1;
    const int      at      = riva_compare((zp->alpha >> 8) & 15, zp->color >> 24, zp->alpha & 0xff);
    const uint32_t bf      = riva_dither10to5(sa << 2, x, y, 0);
    const int      lit     = (bf >> 1) != 0;
    uint32_t       out     = 0;

    if (!at)
        return;
    if (zp->zeta_on && riva_write_enable((zp->config >> 20) & 7, zt, lit))
        *z = zp->zeta;
    if (!riva_write_enable((zp->config >> 24) & 7, zt, lit))
        return;
    for (int i = 0; i < 3; i++) {
        const uint32_t sc = zp->dither ? riva_dither10to5(chan[i], x, y, i == 1) : (chan[i] >> 5);
        const uint32_t d  = (*pixel >> (10 - 5 * i)) & 31;
        uint32_t       v;

        if ((zp->config >> 28) & 1)
            v = (d + sc > 31) ? 31 : (d + sc);
        else
            v = riva_zblend((((zp->config >> 29) & 1) ? d : bf) >> 1, ((zp->config >> 30) & 1) ? 0 : d,
                            ((zp->config >> 31) & 1) ? 0 : sc);
        out |= v << (10 - 5 * i);
    }
    *pixel = (uint16_t) out;
}

/* The blit of a Z point, as a chip maps one: its colour pixel at 64 bytes a row from 0, its zeta words from zeta; 0
   when the alpha test fails, which draws nothing. */
static int
zpoint_blit(gfx3d_blit_t *op, const riva_zpoint_t *zp, int x, int y, uint32_t zeta)
{
    static const gfx3d_compare_t compares[16] = {
        GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_NEVER, GFX3D_CMP_LESS, GFX3D_CMP_EQUAL, GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_GREATER,
        GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_GREATER_EQUAL, GFX3D_CMP_ALWAYS, GFX3D_CMP_ALWAYS, GFX3D_CMP_ALWAYS,
        GFX3D_CMP_ALWAYS, GFX3D_CMP_ALWAYS, GFX3D_CMP_ALWAYS, GFX3D_CMP_ALWAYS, GFX3D_CMP_ALWAYS
    };
    const uint32_t c = zp->config;

    if (!riva_compare((zp->alpha >> 8) & 15, zp->color >> 24, zp->alpha & 0xff))
        return 0;
    chip_fill(op, GFX3D_FMT_XRGB1555, ((((zp->color >> 16) & 0xff) << 22) | (((zp->color >> 8) & 0xff) << 12) | ((zp->color & 0xff) << 2)), 1, 1);
    rects[0].left             = x;
    rects[0].top              = y;
    rects[0].right            = x + 1;
    rects[0].bottom           = y + 1;
    op->precision             = GFX3D_BLIT_RGB10;
    op->dither                = zp->dither ? &riva_dither : NULL;
    op->blend.enable          = 1;
    op->blend.factor_bits     = 4;
    op->blend.at_destination  = 1;
    op->blend.alpha_dither    = &riva_dither;
    op->blend.alpha.a.source  = GFX3D_SOURCE_COLOR0;
    op->blend.color0          = (zp->alpha_on ? (zp->color >> 24) : 0xff) << 24;
    op->blend.src             = ((c >> 28) & 1) ? GFX3D_BLEND_ONE
                              : (((c >> 31) & 1) ? GFX3D_BLEND_ZERO : (((c >> 29) & 1) ? GFX3D_BLEND_DST_COLOR : GFX3D_BLEND_SRC_ALPHA));
    op->blend.dst             = ((c >> 28) & 1) ? GFX3D_BLEND_ONE
                              : (((c >> 30) & 1) ? GFX3D_BLEND_ZERO : (((c >> 29) & 1) ? GFX3D_BLEND_INV_DST_COLOR : GFX3D_BLEND_INV_SRC_ALPHA));
    op->depth.enable          = 1;
    op->depth.buffer.offset   = zeta;
    op->depth.buffer.pitch    = 64;
    op->depth.func            = zp->zeta_on ? compares[(c >> 16) & 15] : GFX3D_CMP_ALWAYS;
    op->depth.value           = zp->zeta;
    for (int k = 0; k < 4; k++) {
        op->depth.writes[k] = (uint8_t) (zp->zeta_on && riva_write_enable((c >> 20) & 7, k >> 1, k & 1));
        op->depth.stores[k] = (uint8_t) riva_write_enable((c >> 24) & 7, k >> 1, k & 1);
    }
    return 1;
}

/* Z points of random colours, alphas, zetas, configurations and pixels against the chip's, their zeta words apart
   from the colour and, at times, the same. */
static void
test_zpoints(void)
{
    gfx3d_blit_t op;

    for (int n = 0; n < 20000; n++) {
        riva_zpoint_t  zp;
        const int      x     = range(0, 32);
        const int      y     = range(0, 32);
        const uint32_t zeta  = (n % 8) ? 0x4000 : 0; /* the zeta words over the colour pixels at times */
        uint16_t       z     = (uint16_t) next();
        uint16_t       pixel = (uint16_t) next();

        zp.color    = next();
        zp.alpha_on = next() % 2;
        zp.zeta_on  = (next() % 4) != 0;
        zp.config   = next();
        zp.alpha    = next() % 4 ? (0x800 | (next() & 0xff)) : next();
        zp.dither   = next() % 2;
        zp.zeta     = (uint16_t) ((next() % 4) ? next() : z);
        if (!zeta)
            z = pixel;
        gfx3d_store_le(vram + y * 64 + x * 2, 2, pixel);
        gfx3d_store_le(vram + zeta + y * 64 + x * 2, 2, z);
        if (zeta)
            riva_zpoint(&zp, x, y, &z, &pixel);
        else
            riva_zpoint(&zp, x, y, &pixel, &pixel);
        if (zpoint_blit(&op, &zp, x, y, zeta))
            chip_draw(&op);
        if ((gfx3d_load_le(vram + y * 64 + x * 2, 2) != pixel) || (gfx3d_load_le(vram + zeta + y * 64 + x * 2, 2) != (zeta ? z : pixel))) {
            fprintf(stderr, "zpoint case %d: %04x %04x, the chip %04x %04x\n", n, gfx3d_load_le(vram + y * 64 + x * 2, 2),
                    gfx3d_load_le(vram + zeta + y * 64 + x * 2, 2), pixel, zeta ? z : pixel);
            failures++;
            break;
        }
    }
    summary("zpoints");
}

/* A Y16 image at 10 bits, its top 10 bits on every channel: into 15 bits through the chip's dither, into 32 whole. */
static void
test_y16_image(void)
{
    gfx3d_blit_t op;

    chip_fill(&op, GFX3D_FMT_XRGB1555, 0, 16, 4);
    op.precision                    = GFX3D_BLIT_RGB10;
    op.dither                       = &riva_dither;
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.convert               = GFX3D_CONVERT_CHANNELS;
    op.source.surface.format        = GFX3D_FMT_Y16;
    op.source.surface.buffer.offset = 0x2000;
    op.source.surface.buffer.pitch  = 64;
    for (int i = 0; i < 128; i++)
        gfx3d_store_le(vram + 0x2000 + 2 * i, 2, 0x12f4 + 0x40 * (uint32_t) i);
    chip_draw(&op);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 16; x++) {
            const uint32_t v = (0x12f4 + 0x40 * (uint32_t) (y * 32 + x)) >> 6;

            CHECK(gfx3d_load_le(vram + y * 64 + x * 2, 2)
                  == ((riva_dither10to5(v, x, y, 0) << 10) | (riva_dither10to5(v, x, y, 1) << 5) | riva_dither10to5(v, x, y, 0)));
        }
    op.dst.format = GFX3D_FMT_XRGB8888_LOW2;
    chip_draw(&op);
    CHECK(gfx3d_load_le(vram, 4) == 0x3f121212); /* 4Bh: 12h on top, 3 below */
    summary("y16 image");
}

/* The RIVA 128's patterns of 64 in a row and in a column, one of its colours of alpha 0, which stores nothing: P xor D
   over random pixels, the pattern of x & 63 or y & 63, its colour 0 or 1 transparent as a port maps them, the set
   bits turned and the colours swapped for colour 1. */
static void
test_long_patterns(void)
{
    gfx3d_blit_t op;

    for (int n = 0; n < 4; n++) {
        const int      column = n & 1;
        const int      clear1 = n >> 1; /* colour 1 transparent, else colour 0 */
        const uint64_t bits   = ((uint64_t) next() << 32) | next();
        const uint64_t stored = clear1 ? ~bits : bits;
        const uint32_t p[2]   = { next() & 0x7fff, next() & 0x7fff };

        randomize(vram, VRAM);
        memcpy(before_vram, vram, VRAM);
        chip_fill(&op, GFX3D_FMT_XRGB1555, 0, 70, 70);
        op.dst.buffer.pitch    = 256;
        op.outcome[0].rop      = 0x5a;
        op.pattern.kind        = GFX3D_PATTERN_MONO;
        op.pattern.log2_width  = column ? 0 : 6;
        op.pattern.log2_height = column ? 6 : 0;
        op.pattern.lsb_first   = 1;
        op.pattern.transparent = 1;
        op.pattern.foreground  = clear1 ? p[0] : p[1];
        op.pattern.background  = clear1 ? p[1] : p[0];
        op.pattern.rows[0]     = (uint32_t) stored;
        op.pattern.rows[1]     = (uint32_t) (stored >> 32);
        chip_draw(&op);
        for (int y = 0; y < 70; y++)
            for (int x = 0; x < 70; x++) {
                const unsigned int bit = (unsigned int) (bits >> ((column ? y : x) & 63)) & 1;
                const uint32_t     d   = gfx3d_load_le(before_vram + y * 256 + x * 2, 2);

                CHECK(gfx3d_load_le(vram + y * 256 + x * 2, 2) == ((bit == (unsigned int) clear1) ? d : (p[bit] ^ d)));
            }
    }
    summary("long patterns");
}

/* Beta one half: X8R8G8B8 red over X1R5G5B5 blue, weighed at 5 bits, red and blue 16 and 15 or 16 at 10 bits
   dithered into 15 bits. */
static void
test_beta_blend(void)
{
    gfx3d_blit_t op;

    chip_fill(&op, GFX3D_FMT_XRGB1555, 0x3fcu << 20, 4, 1);
    op.precision            = GFX3D_BLIT_RGB10;
    op.dither               = &riva_dither;
    op.blend.enable         = 1;
    op.blend.factor_bits    = 5;
    op.blend.src            = GFX3D_BLEND_SRC_ALPHA;
    op.blend.dst            = GFX3D_BLEND_INV_SRC_ALPHA;
    op.blend.alpha.a.source = GFX3D_SOURCE_COLOR0; /* alpha FFh times beta 80h */
    op.blend.color0         = 0x80000000;
    for (int x = 0; x < 4; x++)
        gfx3d_store_le(vram + 2 * x, 2, 0x001f);
    chip_draw(&op);
    for (int x = 0; x < 4; x++)
        CHECK(gfx3d_load_le(vram + 2 * x, 2) == ((x & 1) ? 0x400f : 0x4010));
    summary("beta blend");
}

/* A2R10G10B10 red 3FFh, green and blue 1 into 32 bits: the low two bits of each go to bits 29-24. */
static void
test_32_bpp_keeps_10_bits(void)
{
    gfx3d_blit_t op;

    chip_fill(&op, GFX3D_FMT_XRGB8888_LOW2, 0x3ff00401, 1, 1);
    op.precision = GFX3D_BLIT_RGB10;
    op.dither    = &riva_dither;
    memset(vram, 0, 4);
    chip_draw(&op);
    CHECK(gfx3d_load_le(vram, 4) == 0x35ff0000);
    /* and read as a texel, by bytes or by channels, and as a destination, S xor D over 0, all 10 bits stay */
    op.source.kind                 = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.format       = GFX3D_FMT_XRGB8888_LOW2;
    op.source.surface.buffer.pitch = 64;
    rects[0].left                  = 2;
    rects[0].right                 = 4;
    gfx3d_store_le(vram + 4, 4, 0x15c0ffee);
    for (int convert = 0; convert < 2; convert++) {
        op.source.convert = (gfx3d_convert_t) convert;
        op.outcome[0].rop = 0x66;
        memset(vram + 8, 0, 8);
        chip_draw(&op);
        CHECK((gfx3d_load_le(vram + 8, 4) == 0x35ff0000) && (gfx3d_load_le(vram + 12, 4) == 0x15c0ffee));
    }
    /* and an A2R10G10B10 image of the colour, by channels, keeps them too, or dithers them into 15 bits */
    op.source.surface.format = GFX3D_FMT_ARGB2101010;
    op.source.convert        = GFX3D_CONVERT_CHANNELS;
    op.outcome[0].rop        = 0xcc;
    gfx3d_store_le(vram, 4, 0xfff00401);
    chip_draw(&op);
    CHECK(gfx3d_load_le(vram + 8, 4) == 0x35ff0000);
    op.dst.format = GFX3D_FMT_XRGB1555;
    memset(vram + 4, 0, 4);
    chip_draw(&op);
    CHECK((gfx3d_load_le(vram + 4, 2) == 0x7c00) && (gfx3d_load_le(vram + 6, 2) == 0x0000));
    /* as ARGB8888, the alpha times 55h and the top 8 bits, and back with zero low bits */
    CHECK(gfx3d_unpack_color(GFX3D_FMT_ARGB2101010, 0x7ff00401, NULL) == 0x55ff0000);
    CHECK(gfx3d_pack_color(GFX3D_FMT_ARGB2101010, 0x80ff0102) == 0xbfc01008);
    summary("32 bpp keeps 10 bits");
}

/* The chroma key compares the raster operation's result: S xor D of 0Fh over 33h is the key, 3Ch, and stores
   nothing; over 44h it stores 4Bh. */
static void
test_result_key(void)
{
    gfx3d_blit_t op;

    chip_fill(&op, GFX3D_FMT_Y8, 0x0f, 2, 1);
    op.outcome[0].rop   = 0x66;
    op.result_key.mode  = GFX3D_KEY_EQUAL;
    op.result_key.mask  = 0xff;
    op.result_key.key   = 0x3c;
    vram[0]             = 0x33;
    vram[1]             = 0x44;
    chip_draw(&op);
    CHECK((vram[0] == 0x33) && (vram[1] == 0x4b));
    summary("result key");
}

/* Values worked out by hand: linear weights, limits, a wrapping accumulator, bytes and channels filtered, a pair's
   chroma, BT.601, the palette, iterated and texel alpha, the XOR outcome past the blend, bytes between sizes, and
   blends that do not apply. */
static void
test_spelled(void)
{
    static uint32_t       palette[256];
    gfx3d_blit_t          op;
    const gfx3d_operand_t one      = { GFX3D_SOURCE_ZERO, 0, 1 };
    const gfx3d_operand_t iterated = { GFX3D_SOURCE_ITERATED, 0, 0 };
    const uint8_t         pairs[8] = { 10, 20, 30, 40, 50, 60, 70, 80 };
    gfx3d_yuv_matrix_t    identity; /* R = Y, G = U, B = V */
    uint32_t              v;

    /* texel 1 weighs in by (1 % 3) * 256 / 3 = 85: 255 * 85 >> 8 = 84 */
    spelled_blit(&op, GFX3D_FMT_ARGB8888, GFX3D_FMT_ARGB8888, 4, 1);
    op.source.filter = GFX3D_FILTER_LINEAR;
    op.source.x      = (gfx3d_step_t) { 1, 0, 3, INT32_MAX };
    gfx3d_store_le(vram + 4, 4, 0xffffffff);
    CHECK(spelled_pixel(&op, 0, 0) == 0x54545454);
    op.source.x.limit = 1;
    CHECK(spelled_pixel(&op, 0, 0) == 0x54545454);
    op.source.x.limit = 0; /* texel 0 reads itself */
    CHECK(spelled_pixel(&op, 0, 0) == 0);
    /* 16.16 from 0xffff8000 by 1: pixel 1 wraps to 0x8000, half way from texel 0 */
    op.source.x = (gfx3d_step_t) { 0xffff8000u, 0x10000, 65536, INT32_MAX };
    CHECK(spelled_pixel(&op, 1, 0) == 0x7f7f7f7f);

    /* half way from 0000h to FFFFh: 7F7Fh by bytes, 7BEFh by RGB565 channels */
    spelled_blit(&op, GFX3D_FMT_RGB565, GFX3D_FMT_RGB565, 1, 1);
    op.source.filter = GFX3D_FILTER_LINEAR;
    op.source.x      = (gfx3d_step_t) { 0x8000, 0, 65536, INT32_MAX };
    gfx3d_store_le(vram + 2, 2, 0xffff);
    CHECK(spelled_pixel(&op, 0, 0) == 0x7f7f);
    op.source.convert = GFX3D_CONVERT_CHANNELS;
    CHECK(spelled_pixel(&op, 0, 0) == 0x7bef);

    /* both pixels of a pair take its chroma, from either end */
    memset(&identity, 0, sizeof(identity));
    identity.coef[0][0] = identity.coef[1][1] = identity.coef[2][2] = 1;
    spelled_blit(&op, GFX3D_FMT_YUYV, GFX3D_FMT_ARGB8888, 4, 1);
    op.source.convert = GFX3D_CONVERT_CHANNELS;
    op.source.yuv     = identity;
    memcpy(vram, pairs, 8);
    CHECK(spelled_pixel(&op, 0, 0) == 0xff0a1428);
    CHECK(spelled_pixel(&op, 1, 0) == 0xff1e1428);
    CHECK(spelled_pixel(&op, 2, 0) == 0xff323c50);
    CHECK(spelled_pixel(&op, 3, 0) == 0xff463c50);
    rects[0].src_x = 1;
    CHECK(spelled_pixel(&op, 0, 0) == 0xff1e1428);
    op.source.surface.format = GFX3D_FMT_UYVY;
    rects[0].src_x           = 0;
    CHECK(spelled_pixel(&op, 1, 0) == 0xff280a1e);
    CHECK(spelled_pixel(&op, 2, 0) == 0xff3c3246);
    op.source.surface.format = GFX3D_FMT_AYUV8888;
    gfx3d_store_le(vram, 4, 0x80102030);
    CHECK(spelled_pixel(&op, 0, 0) == 0x80102030);
    /* all zero: BT.601's white and black */
    memset(&op.source.yuv, 0, sizeof(op.source.yuv));
    op.source.surface.format = GFX3D_FMT_YUYV;
    gfx3d_store_le(vram, 4, 0x801080eb);
    CHECK(spelled_pixel(&op, 0, 0) == 0xffffffff);
    CHECK(spelled_pixel(&op, 1, 0) == 0xff000000);

    /* CI8 through the palette, grey without one */
    spelled_blit(&op, GFX3D_FMT_CI8, GFX3D_FMT_ARGB8888, 1, 1);
    op.source.convert = GFX3D_CONVERT_CHANNELS;
    palette[5]        = 0x12345678;
    op.source.palette = palette;
    vram[0]           = 5;
    CHECK(spelled_pixel(&op, 0, 0) == 0x12345678);
    op.source.palette = NULL;
    CHECK(spelled_pixel(&op, 0, 0) == 0xff050505);

    /* white over black by the iterated alpha, 16 a pixel across and 1 down from the unclipped left */
    spelled_blit(&op, GFX3D_FMT_ARGB8888, GFX3D_FMT_RGB888, 8, 4);
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + 256 * (i / 8) + 4 * (i % 8), 4, 0x00ffffff);
    memcpy(vram + 512, vram, 512);
    rects[0].left          = -2;
    op.clip_left           = 0;
    op.blend.enable        = 1;
    op.blend.src           = GFX3D_BLEND_SRC_ALPHA;
    op.blend.dst           = GFX3D_BLEND_INV_SRC_ALPHA;
    op.blend.alpha.a       = iterated;
    op.blend.alpha.c       = one;
    op.blend.alpha_start   = 0;
    op.blend.alpha_slope_x = 16 << 16;
    op.blend.alpha_slope_y = 1 << 16;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 6; x++)
            CHECK(spelled_pixel(&op, x, y) == (uint32_t) (16 * (x + 2) + y) * 0x010101);

    /* the texel's alpha, or FFh */
    spelled_blit(&op, GFX3D_FMT_ARGB8888, GFX3D_FMT_RGB888, 1, 1);
    gfx3d_store_le(vram, 4, 0x80ffffff);
    op.blend.enable = 1;
    op.blend.src    = GFX3D_BLEND_SRC_ALPHA;
    op.blend.dst    = GFX3D_BLEND_INV_SRC_ALPHA;
    CHECK(spelled_pixel(&op, 0, 0) == 0xffffff); /* over bytes, S as RGB888, which has no alpha */
    op.source.convert = GFX3D_CONVERT_CHANNELS;
    CHECK(spelled_pixel(&op, 0, 0) == 0x808080);
    op.blend.texel_alpha = 0;
    CHECK(spelled_pixel(&op, 0, 0) == 0xffffff);
    /* the XOR outcome stores the raw texel unblended */
    op.blend.texel_alpha = 1;
    op.source_key.mode   = GFX3D_KEY_EQUAL;
    op.source_key.key    = 0x80ffffff;
    op.outcome[2].action = GFX3D_BLIT_STORE_KEY_XOR;
    op.xor_value         = 0x01010101;
    CHECK(spelled_pixel(&op, 0, 0) == 0xfefefe);

    /* bytes between sizes: the low ones, or 0 beyond the texel's */
    spelled_blit(&op, GFX3D_FMT_ARGB8888, GFX3D_FMT_RGB565, 1, 1);
    gfx3d_store_le(vram, 4, 0x11223344);
    CHECK(spelled_pixel(&op, 0, 0) == 0x3344);
    spelled_blit(&op, GFX3D_FMT_CI8, GFX3D_FMT_ARGB8888, 1, 1);
    vram[0] = 0xab;
    CHECK(spelled_pixel(&op, 0, 0) == 0xab);
    /* keyed on the index while it converts */
    op.source.convert    = GFX3D_CONVERT_CHANNELS;
    op.source.palette    = palette;
    op.source_key.mode   = GFX3D_KEY_EQUAL;
    op.source_key.key    = 0xab;
    op.outcome[2].action = GFX3D_BLIT_STORE_NOTHING;
    CHECK(spelled_pixel(&op, 0, 0) == 0);
    op.source_key.key = 0xac;
    palette[0xab]     = 0x87654321;
    CHECK(spelled_pixel(&op, 0, 0) == 0x87654321);

    /* blending only a surface; into a format that does not pack, 0 */
    spelled_blit(&op, GFX3D_FMT_RGB565, GFX3D_FMT_RGB565, 1, 1);
    op.source.kind  = GFX3D_BLIT_SRC_SOLID;
    op.source.value = 0x1234;
    op.blend.enable = 1;
    op.blend.src    = GFX3D_BLEND_ZERO;
    CHECK(spelled_pixel(&op, 0, 0) == 0x1234);
    spelled_blit(&op, GFX3D_FMT_CI8, GFX3D_FMT_CI8, 1, 1);
    vram[0]         = 0x99;
    op.blend.enable = 1;
    v               = spelled_pixel(&op, 0, 0);
    CHECK(v == 0);
    summary("spelled");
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

/* The Rage 128 scaler, rage128_2d_stretch_rect (vid_ati_rage128_2d.c), transcribed for these tests only: its
   per-pixel walk with ROP 0xCC and the write mask open, no key, no palette, in vram. */

typedef struct rage_scaler_t {
    uint32_t soff; /* the source: offset, pitch in bytes, datatype, origin */
    uint32_t spb;
    int      sdt;
    int      sx0;
    int      sy0;
    uint32_t xph; /* 16.16 start fractions and increments */
    uint32_t yph;
    uint32_t xinc;
    uint32_t yinc;
    uint32_t doff; /* the destination */
    uint32_t dpb;
    int      ddt;
    int      dx;
    int      dy;
    int      w;
    int      h;
    int      cx0; /* the scissor, inclusive */
    int      cy0;
    int      cx1;
    int      cy1;
    int      bilinear; /* SCALE_PIX_REP clear */
    uint32_t scr_hw;   /* SCALE_SCR_HEIGHT_WIDTH */
    int      temp1;    /* DP_CONVERSION_TEMP */
    int      blend;    /* TEX_CNTL ALPHA_EN, ALPHA_LIGHT_FN, TEX_MAP_AEN */
    int      afn;
    int      tex_aen;
    uint32_t bsrc; /* ALPHA_BLND_SRC, _DST, ALPHA_COMB_FCN */
    uint32_t bdst;
    uint32_t bfcn;
    uint32_t alpha_start; /* the alpha interpolator */
    int32_t  alpha_slope_x;
    int32_t  alpha_slope_y;
} rage_scaler_t;

static int
rage_bpp(int dt)
{
    return (dt == 6) ? 4 : 2; /* aRGB8888; RGB565, YUV422 */
}

static gfx3d_format_t
rage_format(int dt)
{
    return (dt == 6) ? GFX3D_FMT_ARGB8888 : ((dt == 11) ? GFX3D_FMT_YUYV : ((dt == 12) ? GFX3D_FMT_UYVY : GFX3D_FMT_RGB565));
}

/* rage128_2d_texel_argb, datatypes 4, 6, 11 and 12 */
static uint32_t
rage_texel_argb(uint32_t addr, int dt)
{
    uint32_t v, r, g, b;

    switch (dt) {
        case 4:
            v = vram[addr] | ((uint32_t) vram[addr + 1] << 8);
            r = (v >> 11) & 0x1f;
            g = (v >> 5) & 0x3f;
            b = v & 0x1f;
            return 0xff000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
        case 6:
            return vram[addr] | ((uint32_t) vram[addr + 1] << 8) | ((uint32_t) vram[addr + 2] << 16)
                | ((uint32_t) vram[addr + 3] << 24);
        default:
            return vram[addr] | ((uint32_t) vram[addr + 1] << 8);
    }
}

/* rage128_2d_argb_pack and rage128_2d_val_argb, datatypes 4 and 6 */
static uint32_t
rage_argb_pack(uint32_t argb, int dt)
{
    return (dt == 4) ? (((argb >> 8) & 0xf800) | ((argb >> 5) & 0x07e0) | ((argb >> 3) & 0x001f)) : argb;
}

static uint32_t
rage_val_argb(uint32_t v, int dt)
{
    uint32_t r, g, b;

    if (dt != 4)
        return v;
    r = (v >> 11) & 0x1f;
    g = (v >> 5) & 0x3f;
    b = v & 0x1f;
    return 0xff000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

/* rage128_2d_yuv_texel_argb */
static uint32_t
rage_yuv_texel_argb(const rage_scaler_t *sc, uint32_t addr, int sdt)
{
    uint32_t pa  = addr & ~3u;
    int      odd = (int) (addr >> 1) & 1;
    uint8_t  p0  = vram[pa];
    uint8_t  p1  = vram[pa + 1];
    uint8_t  p2  = vram[pa + 2];
    uint8_t  p3  = vram[pa + 3];
    int      y, u, v, r, g, b;

    if (sdt == 11) {
        y = odd ? p2 : p0;
        u = p1;
        v = p3;
    } else {
        y = odd ? p3 : p1;
        u = p0;
        v = p2;
    }
    if (sc->temp1)
        r = (144 * y + 200 * v - 27904) >> 7;
    else
        r = (144 * y + 400 * v - 53504) >> 7;
    g = (144 * y - 104 * v - 50 * u + 17408) >> 7;
    b = (144 * y + 256 * u - 35072) >> 7;
    r = (r < 0) ? 0 : ((r > 255) ? 255 : r);
    g = (g < 0) ? 0 : ((g > 255) ? 255 : g);
    b = (b < 0) ? 0 : ((b > 255) ? 255 : b);
    return 0xff000000u | ((uint32_t) r << 16) | ((uint32_t) g << 8) | (uint32_t) b;
}

/* rage128_2d_stretch_texel, without the palette */
static uint32_t
rage_stretch_texel(const rage_scaler_t *sc, uint32_t addr)
{
    if (((sc->sdt == 11) || (sc->sdt == 12)) && (sc->sdt != sc->ddt))
        return rage_yuv_texel_argb(sc, addr, sc->sdt);
    return rage_texel_argb(addr, sc->sdt);
}

/* rage128_2d_lerp_argb */
static uint32_t
rage_lerp_argb(uint32_t c0, uint32_t c1, uint32_t w)
{
    uint32_t iw = 256 - w;
    uint32_t rb = (((c0 & 0x00ff00ffu) * iw + (c1 & 0x00ff00ffu) * w) >> 8) & 0x00ff00ffu;
    uint32_t ag = ((((c0 >> 8) & 0x00ff00ffu) * iw + ((c1 >> 8) & 0x00ff00ffu) * w)) & 0xff00ff00u;

    return rb | ag;
}

/* rage128_2d_stretch_resolve, without the key */
static void
rage_resolve(const rage_scaler_t *sc, int sbpp, int xskip, int col, uint32_t saddr, uint32_t sbddr, uint32_t wy,
             int sxlim, uint32_t *out, uint32_t *argb)
{
    uint32_t xacc = sc->xph + (uint32_t) (col + xskip) * sc->xinc;
    int      sx   = sc->sx0 + (int) (xacc >> 16);
    uint32_t a    = saddr + (uint32_t) sx * (uint32_t) sbpp;
    uint32_t c    = rage_stretch_texel(sc, a);

    if (sc->bilinear) {
        int      sxb = (sx < sxlim) ? sx + 1 : sx;
        uint32_t wx  = (xacc & 0xffff) >> 8;
        uint32_t xb  = (uint32_t) sxb * (uint32_t) sbpp;
        uint32_t top = rage_lerp_argb(c, rage_stretch_texel(sc, saddr + xb), wx);
        uint32_t bot = rage_lerp_argb(rage_stretch_texel(sc, sbddr + (uint32_t) sx * (uint32_t) sbpp),
                                      rage_stretch_texel(sc, sbddr + xb), wx);

        c = rage_lerp_argb(top, bot, wy);
    }
    *argb = c;
    *out  = rage_argb_pack(c, sc->ddt);
}

/* rage128_2d_scale_bfactor */
static void
rage_scale_bfactor(uint32_t code, const float sc[4], const float dc[4], float out[4])
{
    float f;

    switch (code & 0xf) {
        case 0x0:
            out[0] = out[1] = out[2] = out[3] = 0.0f;
            return;
        case 0x2:
            for (int c = 0; c < 4; c++)
                out[c] = sc[c];
            return;
        case 0x3:
            for (int c = 0; c < 4; c++)
                out[c] = 1.0f - sc[c];
            return;
        case 0x4:
            out[0] = out[1] = out[2] = out[3] = sc[3];
            return;
        case 0x5:
            out[0] = out[1] = out[2] = out[3] = 1.0f - sc[3];
            return;
        case 0x6:
            out[0] = out[1] = out[2] = out[3] = dc[3];
            return;
        case 0x7:
            out[0] = out[1] = out[2] = out[3] = 1.0f - dc[3];
            return;
        case 0x8:
            for (int c = 0; c < 4; c++)
                out[c] = dc[c];
            return;
        case 0x9:
            for (int c = 0; c < 4; c++)
                out[c] = 1.0f - dc[c];
            return;
        case 0xa:
            f      = sc[3] < 1.0f - dc[3] ? sc[3] : 1.0f - dc[3];
            out[0] = out[1] = out[2] = f;
            out[3]                   = 1.0f;
            return;
        default:
            out[0] = out[1] = out[2] = out[3] = 1.0f;
            return;
    }
}

/* rage128_2d_scale_blend_px */
static uint32_t
rage_scale_blend_px(const rage_scaler_t *s, uint32_t texel, uint32_t dst, int kx, int ky)
{
    float    sc[4], dc[4], fs[4], fd[4];
    float    ta  = s->tex_aen ? (float) (texel >> 24) / 255.0f : 1.0f;
    int64_t  acc = (int64_t) (s->alpha_start & 0x00ffffffu) + (int64_t) s->alpha_slope_x * kx + (int64_t) s->alpha_slope_y * ky;
    int      ai8 = (int) (acc >> 16);
    float    ia  = (float) (ai8 < 0 ? 0 : (ai8 > 255 ? 255 : ai8)) / 255.0f;
    uint32_t out = 0;

    sc[0] = (float) ((texel >> 16) & 0xff) / 255.0f;
    sc[1] = (float) ((texel >> 8) & 0xff) / 255.0f;
    sc[2] = (float) (texel & 0xff) / 255.0f;
    dc[0] = (float) ((dst >> 16) & 0xff) / 255.0f;
    dc[1] = (float) ((dst >> 8) & 0xff) / 255.0f;
    dc[2] = (float) (dst & 0xff) / 255.0f;
    dc[3] = (float) (dst >> 24) / 255.0f;
    switch (s->afn & 7) {
        case 0:
        case 1:
            sc[3] = ta;
            break;
        case 2:
            sc[3] = ia;
            break;
        case 4:
            sc[3] = ia * ta * 2.0f;
            break;
        case 5:
            sc[3] = ia * ta * 4.0f;
            break;
        case 6:
            sc[3] = ia + ta;
            break;
        case 7:
            sc[3] = ia + ta - 0.5f;
            break;
        default:
            sc[3] = ia * ta;
            break;
    }
    sc[3] = sc[3] < 0.0f ? 0.0f : (sc[3] > 1.0f ? 1.0f : sc[3]);
    if (s->bsrc == 0xb || s->bsrc == 0xc) {
        float sa = (s->bsrc == 0xb) ? sc[3] : 1.0f - sc[3];

        fs[0] = fs[1] = fs[2] = fs[3] = sa;
        fd[0] = fd[1] = fd[2] = fd[3] = 1.0f - sa;
    } else {
        rage_scale_bfactor(s->bsrc, sc, dc, fs);
        rage_scale_bfactor(s->bdst, sc, dc, fd);
    }
    for (int c = 0; c < 4; c++) {
        float    v = (s->bfcn & 2) ? sc[c] * fs[c] - dc[c] * fd[c] : sc[c] * fs[c] + dc[c] * fd[c];
        uint32_t v8;

        if (s->bfcn & 1)
            v8 = (uint32_t) (int32_t) (v * 255.0f + (v < 0.0f ? -0.5f : 0.5f)) & 0xff;
        else
            v8 = (uint32_t) ((v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)) * 255.0f + 0.5f);
        out |= v8 << ((c == 3) ? 24 : (16 - 8 * c));
    }
    return out;
}

/* The rectangle after the scissor, and the furthest texels a blend reads: rage128_2d_stretch_rect's set-up. */
static int
rage_clip(const rage_scaler_t *sc, int *dx, int *dy, int *w, int *h, int *xskip, int *yskip, int *sxlim, int *sylim)
{
    int sxmax;
    int symax;

    *dx    = sc->dx;
    *dy    = sc->dy;
    *w     = sc->w;
    *h     = sc->h;
    *xskip = 0;
    *yskip = 0;
    if (*dx < sc->cx0) {
        *xskip = sc->cx0 - *dx;
        *w -= *xskip;
        *dx = sc->cx0;
    }
    if (*dy < sc->cy0) {
        *yskip = sc->cy0 - *dy;
        *h -= *yskip;
        *dy = sc->cy0;
    }
    if (*dx + *w - 1 > sc->cx1)
        *w = sc->cx1 - *dx + 1;
    if (*dy + *h - 1 > sc->cy1)
        *h = sc->cy1 - *dy + 1;
    if (*w <= 0 || *h <= 0)
        return 0;
    symax  = sc->sy0 + (int) ((sc->yph + (uint32_t) (*h - 1 + *yskip) * sc->yinc) >> 16);
    sxmax  = sc->sx0 + (int) ((sc->xph + (uint32_t) (*w - 1 + *xskip) * sc->xinc) >> 16);
    *sxlim = (sc->scr_hw & 0xffff) ? (int) (sc->scr_hw & 0xffff) - 1 : sxmax;
    *sylim = (sc->scr_hw >> 16) ? (int) (sc->scr_hw >> 16) - 1 : symax;
    return 1;
}

/* rage128_2d_stretch_rect's per-pixel walk */
static void
rage_stretch(const rage_scaler_t *sc)
{
    const int sbpp = rage_bpp(sc->sdt);
    const int bpp  = rage_bpp(sc->ddt);
    int       dx, dy, w, h, xskip, yskip, sxlim, sylim;

    if (!rage_clip(sc, &dx, &dy, &w, &h, &xskip, &yskip, &sxlim, &sylim))
        return;
    for (int row = 0; row < h; row++) {
        uint32_t yacc  = sc->yph + (uint32_t) (row + yskip) * sc->yinc;
        int      sy    = sc->sy0 + (int) (yacc >> 16);
        int      syb   = (sy < sylim) ? sy + 1 : sy;
        uint32_t wy    = (yacc & 0xffff) >> 8;
        uint32_t saddr = sc->soff + (uint32_t) sy * sc->spb;
        uint32_t sbddr = sc->soff + (uint32_t) syb * sc->spb;
        uint32_t daddr = sc->doff + (uint32_t) (dy + row) * sc->dpb + (uint32_t) dx * (uint32_t) bpp;

        for (int col = 0; col < w; col++) {
            uint32_t da = daddr + (uint32_t) col * (uint32_t) bpp;
            uint32_t spx;
            uint32_t sargb;

            rage_resolve(sc, sbpp, xskip, col, saddr, sbddr, wy, sxlim, &spx, &sargb);
            if (sc->blend)
                spx = rage_argb_pack(rage_scale_blend_px(sc, sargb, rage_val_argb(load_le(vram + da, (unsigned int) bpp), sc->ddt),
                                                         col + xskip, row + yskip),
                                     sc->ddt);
            gfx3d_store_le(vram + da, (unsigned int) bpp, spx);
        }
    }
}

/* ALPHA_LIGHT_FN as an alpha combine, as the Rage 128's alpha_function (vid_ati_rage128_gfx3d.c) makes it: At, Ai,
   Ai * At (times 2 and 4), Ai + At (less a half). */
static gfx3d_combine_t
rage_light(int afn)
{
    const gfx3d_operand_t one = { GFX3D_SOURCE_ZERO, 0, 1 };
    gfx3d_combine_t       c;

    memset(&c, 0, sizeof(c));
    c.a.source = GFX3D_SOURCE_TEXEL;
    c.c        = one;
    switch (afn & 7) {
        case 2:
            c.a.source = GFX3D_SOURCE_ITERATED;
            break;
        case 3:
        case 4:
        case 5:
            c.a.source     = GFX3D_SOURCE_ITERATED;
            c.c.source     = GFX3D_SOURCE_TEXEL;
            c.c.complement = 0;
            c.scale        = (unsigned int) (afn & 7) - 3;
            break;
        case 6:
        case 7:
            c.d.source   = GFX3D_SOURCE_ITERATED;
            c.signed_add = (afn & 7) == 7;
            break;
        default:
            break;
    }
    return c;
}

/* The scaler's registers as a gfx3d blit, as the Rage 128 would translate them. */
static void
rage_translate(const rage_scaler_t *sc, gfx3d_blit_t *op, gfx3d_blit_rect_t *rect)
{
    static const gfx3d_blend_t factors[16] = {
        GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
        GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA,
        GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA_SATURATE, GFX3D_BLEND_ONE,
        GFX3D_BLEND_ONE, GFX3D_BLEND_ONE, GFX3D_BLEND_ONE, GFX3D_BLEND_ONE
    };
    int dx, dy, w, h, xskip, yskip, sxlim = INT32_MAX, sylim = INT32_MAX;

    rage_clip(sc, &dx, &dy, &w, &h, &xskip, &yskip, &sxlim, &sylim);
    gfx3d_blit_reset(op);
    op->dst.format                   = rage_format(sc->ddt);
    op->dst.buffer.offset            = sc->doff;
    op->dst.buffer.pitch             = sc->dpb;
    op->clip_left                    = sc->cx0;
    op->clip_top                     = sc->cy0;
    op->clip_right                   = sc->cx1 + 1;
    op->clip_bottom                  = sc->cy1 + 1;
    op->source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op->source.surface.format        = rage_format(sc->sdt);
    op->source.surface.buffer.offset = sc->soff;
    op->source.surface.buffer.pitch  = sc->spb;
    op->source.x                     = (gfx3d_step_t) { sc->xph, sc->xinc, 65536, sxlim };
    op->source.y                     = (gfx3d_step_t) { sc->yph, sc->yinc, 65536, sylim };
    op->source.filter                = sc->bilinear ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    op->source.convert               = GFX3D_CONVERT_CHANNELS;
    op->source.yuv                   = rage_yuv[sc->temp1];
    if (sc->blend) {
        op->blend.enable = 1;
        if ((sc->bsrc == 0xb) || (sc->bsrc == 0xc)) { /* BOTHSRCALPHA, BOTHINVSRCALPHA */
            op->blend.src = (sc->bsrc == 0xb) ? GFX3D_BLEND_SRC_ALPHA : GFX3D_BLEND_INV_SRC_ALPHA;
            op->blend.dst = (sc->bsrc == 0xb) ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_SRC_ALPHA;
        } else {
            op->blend.src = factors[sc->bsrc & 0xf];
            op->blend.dst = factors[sc->bdst & 0xf];
        }
        op->blend.op            = (sc->bfcn & 2) ? GFX3D_BLEND_OP_SUBTRACT : GFX3D_BLEND_OP_ADD;
        op->blend.wrap          = sc->bfcn & 1;
        op->blend.alpha         = rage_light(sc->afn);
        op->blend.texel_alpha   = sc->tex_aen;
        op->blend.alpha_start   = sc->alpha_start & 0xffffff;
        op->blend.alpha_slope_x = sc->alpha_slope_x;
        op->blend.alpha_slope_y = sc->alpha_slope_y;
    }
    rect->left     = sc->dx;
    rect->top      = sc->dy;
    rect->right    = sc->dx + sc->w;
    rect->bottom   = sc->dy + sc->h;
    rect->src_x    = sc->sx0;
    rect->src_y    = sc->sy0;
    op->rects      = rect;
    op->rect_count = 1;
}

/* Runs the scaler's transcription and its gfx3d translation from the same memory: every byte the same, but for a
   channel of a blended pixel, which may be 1 apart (modulo 256 when it wraps). */
static void
check_rage_scaler(const char *name, const rage_scaler_t *sc)
{
    const gfx3d_format_t format = rage_format(sc->ddt);
    const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);
    unsigned int         shift[4];
    unsigned int         bits[4];
    gfx3d_blit_t         op;
    gfx3d_blit_rect_t    rect;

    ref_layout(format, shift, bits);
    memcpy(before_vram, vram, VRAM);
    rage_stretch(sc);
    memcpy(expected_vram, vram, VRAM);
    memcpy(vram, before_vram, VRAM);
    rage_translate(sc, &op, &rect);
    gfx3d_blit_memory(&vram_mem, &op);
    cases++;
    drew += memcmp(expected_vram, before_vram, VRAM) != 0;
    for (int y = sc->dy; y < sc->dy + sc->h; y++)
        for (int x = sc->dx; x < sc->dx + sc->w; x++) {
            const uint32_t a    = sc->doff + (uint32_t) y * sc->dpb + (uint32_t) x * bytes;
            const uint32_t got  = load_le(vram + a, bytes);
            const uint32_t want = load_le(expected_vram + a, bytes);

            for (int c = 0; c < 4; c++) {
                const int mask = (1 << bits[c]) - 1;
                const int diff = abs((int) ((got >> shift[c]) & (uint32_t) mask) - (int) ((want >> shift[c]) & (uint32_t) mask));

                if (diff && !(sc->blend && ((diff == 1) || ((sc->bfcn & 1) && (diff == mask))))) {
                    fprintf(stderr, "%s case %d: pixel (%d, %d) is %08x, the Rage 128's %08x\n", name, cases, x, y, got, want);
                    failures++;
                    return;
                }
            }
            gfx3d_store_le(vram + a, bytes, want);
        }
    if (memcmp(vram, expected_vram, VRAM)) {
        fprintf(stderr, "%s case %d: bytes outside the rectangle differ\n", name, cases);
        failures++;
    }
}

/* A scaler set-up: a source of srcw x srch texels of datatype sdt at a half-pixel start onto dstw x dsth of ddt,
   its increments in 4.12 as the packet gives them, under a scissor that cuts its top left at times. */
static void
rage_scaler_setup(rage_scaler_t *sc, int sdt, int ddt, int srcw, int srch, int dstw, int dsth)
{
    const int hx = range(0, 8); /* half pixels */
    const int hy = range(0, 8);

    memset(sc, 0, sizeof(rage_scaler_t));
    sc->sdt  = sdt;
    sc->ddt  = ddt;
    sc->soff = 64 * (uint32_t) range(0, 16);
    sc->spb  = 256;
    sc->sx0  = hx >> 1;
    sc->sy0  = hy >> 1;
    sc->xph  = (hx & 1) ? 0x8000 : 0;
    sc->yph  = (hy & 1) ? 0x8000 : 0;
    sc->xinc = ((uint32_t) (srcw << 16) / (uint32_t) dstw) & 0x000ffff0;
    sc->yinc = ((uint32_t) (srch << 16) / (uint32_t) dsth) & 0x000ffff0;
    sc->doff = 32768;
    sc->dpb  = 512;
    sc->dx   = range(0, 8);
    sc->dy   = range(0, 8);
    sc->w    = dstw;
    sc->h    = dsth;
    sc->cx0  = (next() % 2) ? sc->dx + range(0, 4) : 0;
    sc->cy0  = (next() % 2) ? sc->dy + range(0, 4) : 0;
    sc->cx1  = 127;
    sc->cy1  = 63;
}

/* DECODE_YUYV422 (vid_voodoo_banshee_blitter.c), its first pixel, transcribed: red lands in 7:0. */
static uint32_t
banshee_decode(int y1, int s1, int s3)
{
    int8_t Cr = (int8_t) (s1 - 0x80);
    int8_t Cb = (int8_t) (s3 - 0x80);
    int    dR = (359 * Cr) >> 8;
    int    dG = (88 * Cb + 183 * Cr) >> 8;
    int    dB = (453 * Cb) >> 8;
    int    r  = y1 + dR;
    int    g  = y1 - dG;
    int    b  = y1 + dB;

    r = (r < 0) ? 0 : ((r > 255) ? 255 : r);
    g = (g < 0) ? 0 : ((g > 255) ? 255 : g);
    b = (b < 0) ? 0 : ((b > 255) ? 255 : b);
    return (uint32_t) r | ((uint32_t) g << 8) | ((uint32_t) b << 16);
}

/* The chips' matrices against their own converters for every Y, U and V; then gfx3d's conversion through each, and
   through BT.601, for every Y and U of a few V, YUYV and UYVY. */
static void
test_yuv_matrices(void)
{
    static uint8_t       src[256 * 256 * 2];
    static uint8_t       dst[256 * 256 * 4];
    const gfx3d_memory_t src_mem = { src, sizeof(src) };
    const gfx3d_memory_t dst_mem = { dst, sizeof(dst) };
    static const int     vs[]    = { 0, 1, 127, 128, 254, 255 };
    gfx3d_yuv_matrix_t   matrices[4];
    rage_scaler_t        sc;
    gfx3d_blit_t         op;
    gfx3d_blit_rect_t    rect     = { 0, 0, 256, 256, 0, 0 };
    long                 wrong[3] = { 0, 0, 0 };

    memset(&sc, 0, sizeof(sc));
    for (int y = 0; y < 256; y++)
        for (int u = 0; u < 256; u++)
            for (int v = 0; v < 256; v++) {
                wrong[0] += ref_yuv(&banshee_yuv, 0xff, y, u, v) != (0xff000000 | banshee_decode(y, u, v));
                vram[0] = (uint8_t) y; /* Y0 U Y1 V */
                vram[1] = (uint8_t) u;
                vram[3] = (uint8_t) v;
                for (sc.temp1 = 0; sc.temp1 <= 1; sc.temp1++)
                    wrong[1 + sc.temp1] += ref_yuv(&rage_yuv[sc.temp1], 0xff, y, u, v) != rage_yuv_texel_argb(&sc, 0, 11);
            }
    CHECK(!wrong[0] && !wrong[1] && !wrong[2]);
    cases += 3;

    matrices[0] = rage_yuv[0];
    matrices[1] = rage_yuv[1];
    matrices[2] = banshee_yuv;
    memset(&matrices[3], 0, sizeof(matrices[3]));
    gfx3d_blit_reset(&op);
    op.dst.format                   = GFX3D_FMT_ARGB8888;
    op.dst.buffer.pitch             = 256 * 4;
    op.dst.buffer.memory            = &dst_mem;
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer.pitch  = 256 * 2;
    op.source.surface.buffer.memory = &src_mem;
    op.source.convert               = GFX3D_CONVERT_CHANNELS;
    op.rects                        = &rect;
    op.rect_count                   = 1;
    for (int m = 0; m < 4; m++)
        for (int n = 0; n < (int) (sizeof(vs) / sizeof(vs[0])); n++)
            for (int f = 0; f < 2; f++) {
                const int yuyv = f == 0;
                long      bad  = 0;

                /* row u, pair k: Y0 = 2k, Y1 = 2k + 1 */
                for (int u = 0; u < 256; u++)
                    for (int k = 0; k < 128; k++) {
                        uint8_t *p = src + u * 512 + k * 4;

                        p[yuyv ? 0 : 1] = (uint8_t) (2 * k);
                        p[yuyv ? 2 : 3] = (uint8_t) (2 * k + 1);
                        p[yuyv ? 1 : 0] = (uint8_t) u;
                        p[yuyv ? 3 : 2] = (uint8_t) vs[n];
                    }
                op.source.surface.format = yuyv ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY;
                op.source.yuv            = matrices[m];
                gfx3d_blit_memory(&vram_mem, &op);
                for (int u = 0; u < 256; u++)
                    for (int y = 0; y < 256; y++)
                        bad += gfx3d_load_le(dst + u * 1024 + y * 4, 4) != ref_yuv(&matrices[m], 0xff, y, u, vs[n]);
                CHECK(!bad);
                cases++;
            }
    summary("yuv matrices");
}

/* Rage 128 scaler set-ups, nearest and bilinear, RGB565 and aRGB8888 and YUV422 to RGB565, blended by the texel's
   alpha, the interpolator's and their sum with any factors, against the transcription of its code. */
static void
test_rage_scaler(void)
{
    rage_scaler_t sc;

    for (int i = 0; i < 16; i++) {
        randomize(vram, VRAM);
        rage_scaler_setup(&sc, 4, 4, range(4, 40), range(4, 24), range(8, 60), range(4, 30));
        check_rage_scaler("rage128 scaler 565 nearest", &sc);
        rage_scaler_setup(&sc, 4, 4, range(4, 40), range(4, 24), range(8, 60), range(4, 30));
        sc.bilinear = 1;
        sc.scr_hw   = (next() % 2) ? (((uint32_t) range(4, 30) << 16) | (uint32_t) range(4, 50)) : 0;
        check_rage_scaler("rage128 scaler 565 bilinear", &sc);
        rage_scaler_setup(&sc, 6, 6, range(4, 40), range(4, 24), range(8, 60), range(4, 30));
        sc.bilinear = next() % 2;
        check_rage_scaler("rage128 scaler 8888", &sc);
        rage_scaler_setup(&sc, (next() % 2) ? 11 : 12, 4, range(4, 40), range(4, 24), range(8, 60), range(4, 30));
        sc.bilinear = next() % 2;
        sc.temp1    = next() % 2;
        check_rage_scaler("rage128 scaler YUV422", &sc);
        for (int afn = 0; afn < 3; afn++) {
            static const int fns[3] = { 1, 2, 6 }; /* At, Ai, At + Ai: one rounding of the products, as gfx3d's */

            rage_scaler_setup(&sc, (afn == 1) ? 4 : 6, (afn == 1) ? 4 : 6, range(4, 40), range(4, 24), range(8, 60),
                              range(4, 30));
            sc.bilinear      = next() % 2;
            sc.blend         = 1;
            sc.afn           = fns[afn];
            sc.tex_aen       = next() % 2;
            sc.bsrc          = (uint32_t) range(0, 13);
            sc.bdst          = (uint32_t) range(0, 11);
            sc.bfcn          = next() % 4;
            sc.alpha_start   = next();
            sc.alpha_slope_x = range(-0x100000, 0x100000);
            sc.alpha_slope_y = range(-0x100000, 0x100000);
            check_rage_scaler("rage128 scaler blended", &sc);
        }
    }
    summary("rage128 scaler");
}

/* gfx3d_blit_line and gfx3d_blit on a software renderer land at once, after the triangles the batch holds whose bytes
   they read or overwrite and before the ones drawn after them, on one thread and on two; the line returns its pattern
   past it. */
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
    gfx3d_draw_triangle(&drawn_mem, &st, &v[0], &v[4], &v[2], 0.5f);
    gfx3d_blit_triangle_memory(&drawn_mem, &op, &v[6], &v[1], &v[4], 0.0f);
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
        /* a triangle over what the last triangle drew, which it reads */
        gfx3d_draw(renderer, &st, &v[0], &v[4], &v[2], 0.5f);
        CHECK(gfx3d_blit_triangle(renderer, &op, &v[6], &v[1], &v[4], 0.0f) == GFX3D_BLIT_LANDED);
        CHECK(!gfx3d_deferred(renderer));
        gfx3d_draw(renderer, &st, &v[6], &v[7], &v[8], 0.5f);
        gfx3d_synchronize(renderer);
        gfx3d_renderer_close(renderer);
        CHECK(!memcmp(vram, drawn, VRAM));
        cases++;
    }
    summary("renderer");
}

/* Triangles, blits and lines through renderers of one, two and four threads: a 64x64 RGB565 target in four bands of
   16 rows, its 16-bit depth buffer and a 16x16 RGB565 texture in vram, another texture in other memory. */
#define TARGET_W     64
#define TARGET_PITCH (TARGET_W * 2)
#define BAND_H       16
#define DEPTH_AT     (TARGET_PITCH * TARGET_W)
#define TEXTURE_AT   (2 * DEPTH_AT)
#define TEXTURE_W    16

/* Areas of 16 rows a triangle samples or a blit reads or writes. */
enum {
    AREA_TARGET  = 0, /* the target's bands 0 to 3 */
    AREA_DEPTH   = 4, /* the depth buffer's */
    AREA_TEXTURE = 8,
    AREA_OTHER,   /* the texture in other memory */
    AREA_ALIASED, /* the target's band 0 through a memory of its own over vram */
    AREAS
};

static gfx3d_memory_t aliased_mem = { vram, VRAM };

/* Pixels x0 <= x < x1 and y0 <= y < y1 of a buffer. */
typedef struct area_t {
    gfx3d_buffer_t buffer;
    int            x0;
    int            y0;
    int            x1;
    int            y1;
} area_t;

static area_t
area_of(int at)
{
    area_t a;

    memset(&a, 0, sizeof(a));
    a.buffer.pitch = TARGET_PITCH;
    a.x1           = TARGET_W;
    if (at < AREA_TEXTURE) {
        a.buffer.offset = (at >= AREA_DEPTH) ? DEPTH_AT : 0;
        a.y0            = (at % 4) * BAND_H;
    } else if (at == AREA_ALIASED)
        a.buffer.memory = &aliased_mem;
    else {
        a.buffer.offset = (at == AREA_TEXTURE) ? TEXTURE_AT : 0;
        a.buffer.pitch  = TEXTURE_W * 2;
        a.buffer.memory = (at == AREA_OTHER) ? &other_mem : NULL;
        a.x1            = TEXTURE_W;
    }
    a.y1 = a.y0 + BAND_H;
    return a;
}

/* Pixels across both areas. */
static int
common_width(const area_t *a, const area_t *b)
{
    return ((a->x1 - a->x0) < (b->x1 - b->x0)) ? (a->x1 - a->x0) : (b->x1 - b->x0);
}

/* A triangle's place: rows y0 <= y < y1 of the target, depth 0 (off), 1 (tested) or 2 (tested and written), and the
   area whose first 16x16 texels it samples, or -1 for none. */
typedef struct placed_t {
    int y0;
    int y1;
    int depth;
    int texels;
} placed_t;

static void
placed_state(gfx3d_state_t *st, const placed_t *p)
{
    const area_t texels = area_of((p->texels < 0) ? AREA_TEXTURE : p->texels);

    gfx3d_state_reset(st);
    st->color_buffer.pitch  = TARGET_PITCH;
    st->depth_buffer.offset = DEPTH_AT;
    st->depth_buffer.pitch  = TARGET_PITCH;
    st->clip_right          = TARGET_W;
    st->clip_bottom         = TARGET_W;
    st->depth_test          = p->depth > 0;
    st->depth_write         = p->depth > 1;
    if (p->texels < 0)
        return;
    st->textures                   = 1;
    st->texture[0].log2_width      = 4;
    st->texture[0].log2_height     = 4;
    st->texture[0].level_offset[0] = gfx3d_address(&texels.buffer, texels.x0, texels.y0, 2);
    st->texture[0].level_pitch[0]  = texels.buffer.pitch / 2;
    st->texture[0].memory          = texels.buffer.memory;
}

/* A vertex at (x, y) of random colour, depth and texture coordinates. */
static gfx3d_vertex_t
random_vertex(float x, float y)
{
    gfx3d_vertex_t v;

    memset(&v, 0, sizeof(v));
    v.x             = x;
    v.y             = y;
    v.attr.z        = (float) (next() % 256) / 255.0f;
    v.attr.r        = (float) (next() % 256);
    v.attr.g        = (float) (next() % 256);
    v.attr.b        = (float) (next() % 256);
    v.attr.a        = (float) (next() % 256);
    v.attr.tex[0].s = (float) range(-8, 8) / 4.0f;
    v.attr.tex[0].t = (float) range(-8, 8) / 4.0f;
    v.attr.tex[0].w = 1.0f;
    return v;
}

/* Draws a triangle with its corners at random in its rows, a little past the target's sides. */
static void
draw_placed(gfx3d_renderer_t *renderer, const placed_t *p)
{
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    placed_state(&st, p);
    for (int i = 0; i < 3; i++) {
        const float x = (float) range(-8, 4 * TARGET_W + 8) / 4.0f;
        const float y = (float) range(4 * p->y0, 4 * p->y1) / 4.0f;

        v[i] = random_vertex(x, y);
    }
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
}

/* Draws two triangles that cover the place's rows of the target. */
static void
draw_covering(gfx3d_renderer_t *renderer, const placed_t *p)
{
    gfx3d_state_t  st;
    gfx3d_vertex_t v[4];

    placed_state(&st, p);
    v[0] = random_vertex(0, (float) p->y0);
    v[1] = random_vertex(TARGET_W, (float) p->y0);
    v[2] = random_vertex(0, (float) p->y1);
    v[3] = random_vertex(TARGET_W, (float) p->y1);
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_draw(renderer, &st, &v[1], &v[3], &v[2], 0.5f);
}

/* A SRCCOPY blit of rect into dst from src, or of a solid source when src is NULL; for a line of it, from the
   rectangle's top left to its bottom right, walk is set and the source read at rect's source texel. */
static void
area_blit(gfx3d_blit_t *op, const gfx3d_blit_rect_t *rect, const area_t *dst, const area_t *src,
          gfx3d_line_walk_t *walk)
{
    gfx3d_blit_reset(op);
    op->dst.buffer   = dst->buffer;
    op->rects        = rect;
    op->rect_count   = 1;
    op->source.kind  = src ? GFX3D_BLIT_SRC_SURFACE : GFX3D_BLIT_SRC_SOLID;
    op->source.value = next() & 0xffff;
    if (src)
        op->source.surface.buffer = src->buffer;
    if (!walk)
        return;
    endpoint_walk(rect->left, rect->top, rect->right - 1, rect->bottom - 1, 1, walk);
    op->source.x.phase = (uint32_t) rect->src_x;
    op->source.y.phase = (uint32_t) rect->src_y;
}

/* Draws a blit, or its line when walk is not NULL; returns whether the renderer held draws before it and after it,
   as bits 0 and 1. */
static int
draw_blit(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
          gfx3d_line_pattern_t *pattern)
{
    const int before = gfx3d_deferred(renderer) ? 1 : 0;

    if (walk)
        gfx3d_blit_line(renderer, op, walk, pattern);
    else
        gfx3d_blit(renderer, op);
    return before | (gfx3d_deferred(renderer) ? 2 : 0);
}

/* A random triangle, blit or line between random areas, of random ROP, pattern, source, order and direction;
   counts in held the blits that came while the renderer held draws, in kept those after which it still held them. */
static void
interleave(gfx3d_renderer_t *renderer, int *held, int *kept)
{
    const int            what = (int) (next() % 8);
    gfx3d_blit_t         op;
    gfx3d_blit_rect_t    rect;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pattern;
    area_t               dst;
    area_t               src;
    placed_t             p;
    int                  w;
    int                  h;
    int                  holding;

    if (what < 4) {
        static const int texels[] = { -1, AREA_TEXTURE, AREA_OTHER, AREA_TARGET + 3, AREA_DEPTH, AREA_ALIASED };
        const int        band     = (int) (next() % 5); /* 4: anywhere */

        p.y0     = (band < 4) ? (band * BAND_H) : 0;
        p.y1     = (band < 4) ? (p.y0 + BAND_H) : TARGET_W;
        p.depth  = (int) (next() % 3);
        p.texels = texels[next() % 6];
        draw_placed(renderer, &p);
        return;
    }
    dst         = area_of((int) (next() % AREAS));
    src         = area_of((int) (next() % AREAS));
    w           = range(1, common_width(&dst, &src) + 1);
    h           = range(1, BAND_H + 1);
    rect.left   = range(dst.x0, dst.x1 - w + 1);
    rect.top    = range(dst.y0, dst.y1 - h + 1);
    rect.right  = rect.left + w;
    rect.bottom = rect.top + h;
    rect.src_x  = range(src.x0, src.x1 - w + 1);
    rect.src_y  = range(src.y0, src.y1 - h + 1);
    area_blit(&op, &rect, &dst, &src, (what == 7) ? &walk : NULL);
    random_source(&op, (gfx3d_blit_source_kind_t) (next() % 5), 1);
    if (op.source.kind == GFX3D_BLIT_SRC_SURFACE)
        op.source.surface.buffer = src.buffer;
    random_pattern(&op.pattern, (gfx3d_pattern_kind_t) (next() % 3), 2);
    random_line_pattern(&pattern, 2);
    op.outcome[0].rop = (uint8_t) next();
    op.order          = (gfx3d_blit_order_t) (next() % 2);
    op.x_reverse      = next() % 2;
    op.y_reverse      = next() % 2;
    holding           = draw_blit(renderer, &op, (what == 7) ? &walk : NULL, &pattern);
    *held += holding & 1;
    *kept += holding == 3;
}

/* Random interleavings of triangles, blits and lines over the same bytes and apart leave vram and other memory on
   two and four threads as on one; some blits leave the draws held, some wait for them. */
static void
test_interleavings(void)
{
    static uint8_t    start_vram[VRAM];
    static uint8_t    start_other[OTHER];
    gfx3d_renderer_t *renderers[3];
    int               held = 0;
    int               kept = 0;

    for (int r = 0; r < 3; r++) {
        renderers[r] = gfx3d_renderer_create(&vram_mem, GFX3D_BACKEND_SOFTWARE);
        CHECK(renderers[r] != NULL);
        if (!renderers[r])
            return;
        gfx3d_renderer_set_threads(renderers[r], r ? (2 * r) : 1);
    }
    for (int n = 0; n < 40; n++) {
        const uint32_t seed = next();

        randomize(start_vram, VRAM);
        randomize(start_other, OTHER);
        for (int r = 0; r < 3; r++) {
            memcpy(vram, start_vram, VRAM);
            memcpy(other, start_other, OTHER);
            rng = seed;
            for (int i = 0; i < 48; i++)
                interleave(renderers[r], &held, &kept);
            gfx3d_synchronize(renderers[r]);
            if (!r) {
                memcpy(expected_vram, vram, VRAM);
                memcpy(expected_other, other, OTHER);
            } else if (memcmp(vram, expected_vram, VRAM) || memcmp(other, expected_other, OTHER)) {
                fprintf(stderr, "interleaving %d on %d threads: not as on one\n", n, 2 * r);
                failures++;
            }
        }
        cases++;
    }
    for (int r = 0; r < 3; r++)
        gfx3d_renderer_close(renderers[r]);
    CHECK(kept > 0);
    CHECK(kept < held);
    summary("interleavings");
}

/* A blit, or its line, between two triangles: the first covers its rows and the batch holds it when the blit comes;
   the second may sample bytes the blit wrote or draw over them. */
typedef struct ordering_t {
    const char *name;
    int         dst;  /* the area the blit writes */
    int         src;  /* the area it copies; -1: a solid fill */
    int         line; /* a line of it */
    placed_t    held;
    placed_t    later;
    int         waits; /* for the batch */
} ordering_t;

static const ordering_t orderings[] = {
    /* writes bytes the held draws sample, write or test, or reads bytes they write */
    { "into texels a held draw samples",            AREA_TEXTURE,    -1,              0, { 0, 16, 0, AREA_TEXTURE }, { 16, 32, 0, -1 },              1 },
    { "into other memory a held draw samples",      AREA_OTHER,      -1,              0, { 0, 16, 0, AREA_OTHER },   { 16, 32, 0, -1 },              1 },
    { "over bytes a held draw writes",              AREA_TARGET,     -1,              0, { 0, 16, 0, -1 },           { 16, 32, 0, -1 },              1 },
    { "into depth a held draw tests",               AREA_DEPTH,      -1,              0, { 0, 16, 1, -1 },           { 16, 32, 0, -1 },              1 },
    { "reading bytes a held draw writes",           AREA_TARGET + 2, AREA_TARGET,     0, { 0, 16, 0, -1 },           { 16, 32, 0, -1 },              1 },
    { "a line reading bytes a held draw writes",    AREA_TARGET + 2, AREA_TARGET,     1, { 0, 16, 0, -1 },           { 16, 32, 0, -1 },              1 },
    { "through a memory over vram",                 AREA_ALIASED,    AREA_TARGET + 2, 0, { 0, 16, 0, -1 },           { 16, 32, 0, -1 },              1 },
    /* apart from them; the later draw samples what the blit wrote, or draws over it */
    { "apart",                                      AREA_TARGET + 3, AREA_TARGET + 2, 0, { 0, 16, 2, AREA_TEXTURE }, { 16, 32, 2, AREA_TARGET + 3 }, 0 },
    { "a line apart",                               AREA_TARGET + 2, AREA_TARGET + 3, 1, { 0, 16, 0, -1 },           { 32, 48, 0, -1 },              0 },
    { "into depth apart",                           AREA_DEPTH + 2,  -1,              0, { 0, 16, 2, -1 },           { 32, 48, 1, -1 },              0 },
    { "reading texels a held draw samples",         AREA_TARGET + 3, AREA_TEXTURE,    0, { 0, 16, 0, AREA_TEXTURE }, { 48, 64, 0, -1 },              0 },
    { "into other memory a held draw does not use", AREA_OTHER,      AREA_TARGET + 2, 0, { 0, 16, 0, AREA_TEXTURE }, { 16, 32, 0, AREA_OTHER },      0 },
    { "from other memory",                          AREA_TARGET + 2, AREA_OTHER,      0, { 0, 16, 0, -1 },           { 32, 48, 0, AREA_OTHER },      0 }
};

/* Each ordering on two and four threads leaves vram and other memory as on one, and its blit waits for the held
   draws only when it must. */
static void
test_orderings(void)
{
    static uint8_t    start_vram[VRAM];
    static uint8_t    start_other[OTHER];
    gfx3d_renderer_t *renderers[3];

    for (int r = 0; r < 3; r++) {
        renderers[r] = gfx3d_renderer_create(&vram_mem, GFX3D_BACKEND_SOFTWARE);
        CHECK(renderers[r] != NULL);
        if (!renderers[r])
            return;
        gfx3d_renderer_set_threads(renderers[r], r ? (2 * r) : 1);
    }
    for (size_t n = 0; n < (sizeof(orderings) / sizeof(orderings[0])); n++) {
        const ordering_t    *o    = &orderings[n];
        const area_t         dst  = area_of(o->dst);
        const area_t         src  = area_of((o->src < 0) ? o->dst : o->src);
        const uint32_t       seed = next();
        gfx3d_blit_rect_t    rect = { dst.x0, dst.y0, dst.x0 + common_width(&dst, &src), dst.y1, src.x0, src.y0 };
        gfx3d_blit_t         op;
        gfx3d_line_walk_t    walk;
        gfx3d_line_pattern_t pattern;
        int                  holding;

        randomize(start_vram, VRAM);
        randomize(start_other, OTHER);
        for (int r = 0; r < 3; r++) {
            memcpy(vram, start_vram, VRAM);
            memcpy(other, start_other, OTHER);
            rng = seed;
            memset(&pattern, 0, sizeof(pattern));
            area_blit(&op, &rect, &dst, (o->src < 0) ? NULL : &src, o->line ? &walk : NULL);
            draw_covering(renderers[r], &o->held);
            holding = draw_blit(renderers[r], &op, o->line ? &walk : NULL, &pattern);
            draw_covering(renderers[r], &o->later);
            gfx3d_synchronize(renderers[r]);
            if (!r) {
                memcpy(expected_vram, vram, VRAM);
                memcpy(expected_other, other, OTHER);
                continue;
            }
            if (holding != (o->waits ? 1 : 3)) {
                fprintf(stderr, "blit %s on %d threads: %s\n", o->name, 2 * r, o->waits ? "did not wait" : "waited");
                failures++;
            }
            if (memcmp(vram, expected_vram, VRAM) || memcmp(other, expected_other, OTHER)) {
                fprintf(stderr, "blit %s on %d threads: not as on one\n", o->name, 2 * r);
                failures++;
            }
        }
        cases++;
    }
    for (int r = 0; r < 3; r++)
        gfx3d_renderer_close(renderers[r]);
    summary("orderings");
}

int
main(void)
{
    make_riva_dither();
    /* GFX3D_BLIT is read once, at the first blit */
    set_env("GFX3D_BLIT", "verify");
    CHECK(gfx3d_blit_mode() == GFX3D_BLIT_VERIFY);
    set_env("GFX3D_BLIT", "0");
    CHECK(gfx3d_blit_mode() == GFX3D_BLIT_VERIFY);
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);

    /* the blits' tests, then the same with a random line of each blit, then with a random triangle */
    for (int shape = 0; shape < 3; shape++) {
        as_lines     = shape == 1;
        as_triangles = shape == 2;
        test_rops();
        test_outcomes();
        test_select();
        test_average();
        test_sub_byte();
        test_boundary();
        test_triples();
        test_formats_and_masks();
        test_clip();
        test_mono_sources();
        test_gradients();
        test_tiled();
        test_wrap();
        test_bounded();
        test_steps();
        test_stretch();
        test_held_phase();
        test_filter_weights();
        test_mpeg_rounding();
        test_zero_extend();
        test_yuv_filtered();
        test_yuv_destination();
        test_y8_destination();
        test_key_taps();
        test_reduce();
        test_residual();
        test_key_after_blend();
        test_conversions();
        test_converted_keys();
        test_rgb10();
        test_blend();
        test_other_memory();
        test_footprint();
    }
    as_lines     = 0;
    as_triangles = 0;
    test_patterns();
    test_pixel_order();
    test_boundary_rows();
    test_boundary_path();
    test_triples_rows();
    test_overlap();
    test_wrapped_footprint();
    test_morton_generic();
    test_fill_path();
    test_copy_path();
    test_key_copy_path();
    test_rop_path();
    test_mono_path();
    test_stretch_path();
    test_stepped_path();
    test_predict_path();
    test_line_path();
    test_overlap_paths();
    test_aliased_memories();
    test_told_past_wrap();
    test_held_paths();
    test_blend_path();
    test_stretch_rows();
    test_verify();
    test_reset();
    test_spelled();
    test_result_bits();
    test_result_key();
    test_dither_into_15_bits();
    test_32_bpp_keeps_10_bits();
    test_beta_blend();
    test_planar_yuv();
    test_zpoints();
    test_long_patterns();
    test_y16_image();
    test_yuv_matrices();
    test_rage_scaler();
    test_line_walks();
    test_line_patterns();
    test_line_positions();
    test_line_sources();
    test_renderer();
    test_orderings();
    test_interleavings();

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
