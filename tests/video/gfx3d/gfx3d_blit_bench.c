/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Throughput of the triangle pipeline's 2D blitter, in Mpixel/s,
 *          on the generic path and on the fast paths, beside the bare
 *          row loops a chip's own executor runs (a doubling fill, a copy
 *          through a row buffer, the stretch rows): fills, screen
 *          copies, 8x16 glyphs of transparent text, a pattern fill and
 *          2x bilinear stretches; raster operations and keyed copies;
 *          and the small blits of a desktop, a blit each, with what one
 *          costs; and the ATI MPEG engines' motion compensation, a
 *          macroblock's luma a blit (vid_ati_mpeg.c). Not a test: run it
 *          by hand.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <86box/gfx3d.h>
#include "gfx3d_internal.h"

#define VRAM   (32 << 20)
#define WIDTH  640
#define HEIGHT 480
#define GLYPHS (80 * 30) /* a screen of 8x16 text */

static uint8_t       *vram;
static gfx3d_memory_t vram_mem;
/* the same bytes in 256-byte pages in a shuffled order, as a PGRAPH tile map remaps NVIDIA's video memory, and the
   memory the cases draw in */
static uint32_t              pages[VRAM >> 8];
static gfx3d_memory_t        paged_mem;
static const gfx3d_memory_t *drawn = &vram_mem;
static uint8_t        font[GLYPHS * 16];
static uint8_t        row_buffer[WIDTH * 4];
static uint8_t               icon[32 * 32 * 4]; /* an icon's mask or image, in host memory */
static int16_t               residual[16 * 16]; /* a macroblock's decoded luma, in host memory */
static const char    *only; /* the cases whose names hold it, or all */

void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

static double
now(void)
{
    struct timespec t;

    timespec_get(&t, TIME_UTC);
    return (double) t.tv_sec + (double) t.tv_nsec * 1e-9;
}

/* One frame's worth of a case. */
typedef struct bench_t {
    const char  *name;
    gfx3d_blit_t op;
    unsigned int blits; /* the op again with the next rectangle each time, */
    unsigned int each;  /* or the next so many, when not 0 */
    double       pixels;
    void (*raw)(const struct bench_t *bench);
} bench_t;

static gfx3d_blit_rect_t rects[GLYPHS];

static void
frame(const bench_t *bench)
{
    gfx3d_blit_t op = bench->op;

    for (unsigned int i = 0; i < bench->blits; i++) {
        op.rects                        = &rects[i * (bench->each ? bench->each : 1)];
        op.source.surface.buffer.offset = bench->op.source.surface.buffer.offset + ((op.source.kind == GFX3D_BLIT_SRC_MONO) ? i * 16 : 0);
        gfx3d_blit_memory(drawn, &op);
    }
}

/* Mpixel/s of draw over a case's frames, for at least a fifth of a second. */
static double
rate(const bench_t *bench, void (*draw)(const bench_t *bench))
{
    double       start = now();
    double       spent;
    unsigned int frames = 0;

    do {
        draw(bench);
        frames++;
        spent = now() - start;
    } while (spent < 0.2);
    return bench->pixels * frames / spent / 1e6;
}

/* The rows of a chip's fill: one pixel stamped and doubled. */
static void
raw_fill(const bench_t *bench)
{
    const gfx3d_blit_t *op    = &bench->op;
    const unsigned int  bytes = gfx3d_bytes_per_pixel(op->dst.format);
    const size_t        len   = (size_t) WIDTH * bytes;

    for (int y = 0; y < HEIGHT; y++) {
        uint8_t *d    = vram + op->dst.buffer.offset + (size_t) y * op->dst.buffer.pitch;
        size_t   done = bytes;

        memcpy(d, &op->pattern.foreground, bytes);
        while (done < len) {
            const size_t chunk = (done < (len - done)) ? done : (len - done);

            memcpy(d + done, d, chunk);
            done += chunk;
        }
    }
}

/* The rows of a chip's screen copy: each through a row buffer, in the order that reads before it writes. */
static void
raw_copy(const bench_t *bench)
{
    const gfx3d_blit_t *op    = &bench->op;
    const unsigned int  bytes = gfx3d_bytes_per_pixel(op->dst.format);
    const int           down  = op->rects[0].top > op->rects[0].src_y;

    for (int i = 0; i < HEIGHT; i++) {
        const int y = down ? (HEIGHT - 1 - i) : i;

        memcpy(row_buffer, vram + op->source.surface.buffer.offset + (size_t) (op->rects[0].src_y + y) * op->source.surface.buffer.pitch,
               (size_t) WIDTH * bytes);
        memcpy(vram + op->dst.buffer.offset + (size_t) (op->rects[0].top + y) * op->dst.buffer.pitch, row_buffer,
               (size_t) WIDTH * bytes);
    }
}

/* A chip's glyph loop: each pixel's bit, then each byte through the raster operation and the write mask. */
static void
raw_text(const bench_t *bench)
{
    const gfx3d_blit_t *op    = &bench->op;
    const unsigned int  bytes = gfx3d_bytes_per_pixel(op->dst.format);
    const uint8_t       rop   = op->outcome[0].rop;

    for (unsigned int g = 0; g < bench->blits; g++)
        for (int row = 0; row < 16; row++) {
            uint8_t *d = vram + op->dst.buffer.offset + (size_t) (rects[g].top + row) * op->dst.buffer.pitch
                + (size_t) rects[g].left * bytes;

            for (int col = 0; col < 8; col++) {
                const int      set = (font[g * 16 + row] >> (7 - col)) & 1;
                const uint32_t s   = set ? op->source.foreground : op->source.background;

                if (!set && op->source.transparent)
                    continue;
                for (unsigned int b = 0; b < bytes; b++) {
                    uint8_t      *dp = d + col * bytes + b;
                    const uint8_t m  = (uint8_t) (op->write_mask >> (8 * (b & 3)));

                    *dp = (uint8_t) ((gfx3d_rop3(rop, op->pattern.foreground >> (8 * b), s >> (8 * b), *dp) & m) | (*dp & ~m));
                }
            }
        }
}

/* The stretch rows alone, on the vector loops and on the one-pixel loop. */
static void
stretch_rows(const bench_t *bench, int vector)
{
    const gfx3d_blit_t *op    = &bench->op;
    const unsigned int  bytes = gfx3d_bytes_per_pixel(op->dst.format);
    gfx3d_stretch_row_t row;

    memset(&row, 0, sizeof(row));
    row.four   = bytes == 4;
    row.linear = 1;
    row.w      = WIDTH;
    row.xinc   = op->source.x.step;
    row.sxlim  = WIDTH / 2 - 1;
    row.span   = (size_t) (WIDTH / 2) * bytes;
    for (int y = 0; y < HEIGHT; y++) {
        const uint32_t acc = (uint32_t) y * op->source.y.step;
        const int      v   = (int) (acc >> 16);

        row.d  = vram + op->dst.buffer.offset + (size_t) y * op->dst.buffer.pitch;
        row.s0 = vram + op->source.surface.buffer.offset + (size_t) v * op->source.surface.buffer.pitch;
        row.s1 = row.s0 + ((v < (HEIGHT / 2 - 1)) ? op->source.surface.buffer.pitch : 0);
        row.wy = (acc & 0xffff) >> 8;
        gfx3d_blit_stretch_row(&row, vector);
    }
}

static void
raw_stretch_vector(const bench_t *bench)
{
    stretch_rows(bench, 1);
}

static void
raw_stretch_scalar(const bench_t *bench)
{
    stretch_rows(bench, 0);
}

/* A WIDTHxHEIGHT destination of a format at 1 MiB, the source at 8 MiB. */
static void
setup(bench_t *bench, const char *name, gfx3d_format_t format)
{
    const unsigned int bytes = gfx3d_bytes_per_pixel(format);

    static char named[64];

    memset(bench, 0, sizeof(bench_t));
    snprintf(named, sizeof(named), "%s%s", name, (drawn == &paged_mem) ? ", paged" : "");
    bench->name = named;
    gfx3d_blit_reset(&bench->op);
    bench->op.dst.format                   = format;
    bench->op.dst.buffer.offset            = 1 << 20;
    bench->op.dst.buffer.pitch             = WIDTH * bytes;
    bench->op.source.surface.format        = format;
    bench->op.source.surface.buffer.offset = 8 << 20;
    bench->op.source.surface.buffer.pitch  = WIDTH * bytes;
    bench->op.rects                        = rects;
    bench->op.rect_count                   = 1;
    bench->blits                           = 1;
    bench->pixels                          = WIDTH * HEIGHT;
    rects[0].left                          = 0;
    rects[0].top                           = 0;
    rects[0].right                         = WIDTH;
    rects[0].bottom                        = HEIGHT;
    rects[0].src_x                         = 0;
    rects[0].src_y                         = 0; /* not the case before's: a scroll down read the rows it wrote */
}

static void
report(const bench_t *bench)
{
    double generic;
    double fast;
    char   raw[32] = "";

    if (only && !strstr(bench->name, only))
        return;
    gfx3d_blit_set_mode(GFX3D_BLIT_GENERIC);
    generic = rate(bench, frame);
    gfx3d_blit_set_mode(GFX3D_BLIT_FAST);
    fast = rate(bench, frame);
    /* a chip's own rows read flat memory */
    if (bench->raw && (drawn == &vram_mem))
        snprintf(raw, sizeof(raw), "%10.0f", rate(bench, bench->raw));
    printf("%-42s %-9s %10.1f %10.0f %10s", bench->name, gfx3d_blit_path(drawn, &bench->op, NULL, NULL) ? gfx3d_blit_path(drawn, &bench->op, NULL, NULL) : "generic",
           generic, fast, raw);
    if (bench->blits > 1) /* what a blit costs on the fast paths */
        printf(" %8.0f ns", bench->pixels / bench->blits / fast * 1e3);
    printf("\n");
}

/* A case of many small blits, one after another: count rectangles of w by h in rows across the screen. */
static void
small(bench_t *bench, unsigned int count, int w, int h)
{
    const int across = WIDTH / w;

    bench->blits  = count;
    bench->pixels = (double) count * w * h;
    for (unsigned int i = 0; i < count; i++) {
        rects[i].left   = (int) (i % (unsigned int) across) * w;
        rects[i].top    = (int) ((i / (unsigned int) across) * (unsigned int) h) % (HEIGHT - h + 1);
        rects[i].right  = rects[i].left + w;
        rects[i].bottom = rects[i].top + h;
        rects[i].src_x  = 0;
        rects[i].src_y  = 0;
    }
}

/* An image of w by h in host memory as the blit's source, as a driver sends an icon or a word of pixels. */
static void
from_host(bench_t *bench)
{
    static const gfx3d_memory_t icon_mem = { icon, sizeof(icon) };

    bench->op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    bench->op.source.surface.buffer.memory = &icon_mem;
    bench->op.source.surface.buffer.offset = 0;
    bench->op.source.surface.buffer.pitch  = 32 * gfx3d_bytes_per_pixel(bench->op.dst.format);
}

/* An MPEG macroblock's luma as the ATI engines draw it (vid_ati_mpeg.c mc_run): a 720-pixel Y8 plane, 16x16 blocks
   across it, predicted from a reference plane a pixel or a half pixel off (with half), or from a still 0 (intra),
   then the residual added. With average, the prediction is averaged with the destination's, as a second reference
   is. */
static void
macroblocks(bench_t *bench, int intra, int half, int average)
{
    static uint8_t               zero     = 0;
    static const gfx3d_memory_t  zero_mem = { &zero, 1 };
    static const gfx3d_memory_t  res_mem  = { (uint8_t *) residual, sizeof(residual) };
    static const gfx3d_step_t    copy     = { 0, 1, 1, INT32_MAX, 0 };
    const gfx3d_step_t           pel      = { half ? 0x8000u : 0, 0x10000, 0x10000, INT32_MAX, 0 };
    gfx3d_blit_source_t         *src      = &bench->op.source;

    small(bench, 45 * 30, 16, 16);
    for (unsigned int i = 0; i < bench->blits; i++) {
        rects[i].left   = (int) (i % 45) * 16;
        rects[i].top    = (int) (i / 45) * 16;
        rects[i].right  = rects[i].left + 16;
        rects[i].bottom = rects[i].top + 16;
        rects[i].src_x  = rects[i].left + 3;
        rects[i].src_y  = rects[i].top + 5;
    }
    bench->op.dst.format       = GFX3D_FMT_Y8;
    bench->op.dst.buffer.pitch = 720;
    bench->op.dst.wrap         = 1;
    src->kind                  = GFX3D_BLIT_SRC_SURFACE;
    src->surface               = bench->op.dst;
    src->surface.buffer.offset = 8 << 20;
    src->convert               = GFX3D_CONVERT_CHANNELS;
    if (intra) {
        src->surface.buffer.memory = &zero_mem;
        src->surface.buffer.offset = 0;
        src->surface.buffer.pitch  = 0;
        src->x                     = (gfx3d_step_t) { 0, 0, 1, 0, 0 };
        src->y                     = src->x;
    } else {
        src->filter     = GFX3D_FILTER_LINEAR;
        src->round      = 1;
        src->round_once = 1;
        src->x          = pel;
        src->y          = pel;
    }
    if (average) {
        bench->op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
        bench->op.average_round     = 1;
    }
    src->residual.enable                = 1;
    src->residual.surface.buffer.memory = &res_mem;
    src->residual.surface.buffer.pitch  = 16 * sizeof(int16_t);
    src->residual.x                     = copy;
    src->residual.y                     = copy;
}

/* A screen of gfx3d_fill, as a renderer fills what its backend refuses. */
static void
fill_frame(const bench_t *bench)
{
    const gfx3d_fill_t fill = { .buffer = bench->op.dst.buffer, .bytes = 2, .right = WIDTH, .bottom = HEIGHT, .value = 0x1234 };

    gfx3d_fill_memory(drawn, &fill);
}

/* Every case, in the memory drawn. */
static void
cases(void)
{
    bench_t bench;

    setup(&bench, "gfx3d_fill 640x480 16 bpp", GFX3D_FMT_RGB565);
    if (!only || strstr(bench.name, only))
        printf("%-42s %-9s %10s %10.0f\n", bench.name, "memory", "", rate(&bench, fill_frame));

    /* PATCOPY of a solid brush */
    setup(&bench, "solid fill 640x480 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0xf0;
    bench.op.pattern.foreground = 0x1234;
    bench.raw                   = raw_fill;
    report(&bench);
    setup(&bench, "solid fill 640x480 32 bpp", GFX3D_FMT_ARGB8888);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0xf0;
    bench.op.pattern.foreground = 0x12345678;
    bench.raw                   = raw_fill;
    report(&bench);

    /* PATCOPY of an 8x8 mono brush */
    setup(&bench, "pattern fill 640x480 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0xf0;
    bench.op.pattern.kind       = GFX3D_PATTERN_MONO;
    bench.op.pattern.foreground = 0xffff;
    for (int r = 0; r < 8; r++)
        bench.op.pattern.rows[r] = 0x55u << (r & 1);
    report(&bench);

    /* SRCCOPY between surfaces, and a scroll of 8 rows up and down, as copied */
    setup(&bench, "screen copy 640x480 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind = GFX3D_BLIT_SRC_SURFACE;
    bench.raw            = raw_copy;
    report(&bench);
    setup(&bench, "scroll up 640x472 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    bench.op.source.surface.buffer = bench.op.dst.buffer;
    bench.pixels                   = WIDTH * (HEIGHT - 8);
    rects[0].bottom                = HEIGHT - 8;
    rects[0].src_y                 = 8;
    bench.raw                      = raw_copy;
    report(&bench);
    setup(&bench, "scroll down 640x472 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    bench.op.source.surface.buffer = bench.op.dst.buffer;
    bench.pixels                   = WIDTH * (HEIGHT - 8);
    rects[0].top                   = 8;
    bench.raw                      = raw_copy;
    report(&bench);
    setup(&bench, "scroll up, XOR 640x472 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    bench.op.source.surface.buffer = bench.op.dst.buffer;
    bench.op.outcome[0].rop        = 0x66;
    bench.pixels                   = WIDTH * (HEIGHT - 8);
    rects[0].bottom                = HEIGHT - 8;
    rects[0].src_y                 = 8;
    report(&bench);

    /* raster operations but SRCCOPY and PATCOPY: DSTINVERT, PATINVERT of a solid and of a mono brush, a copy by
       SRCINVERT between surfaces */
    setup(&bench, "DSTINVERT 640x480 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind    = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop = 0x55;
    report(&bench);
    setup(&bench, "PATINVERT 640x480 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0x5a;
    bench.op.pattern.foreground = 0x1234;
    report(&bench);
    setup(&bench, "pattern PATINVERT 640x480 16 bpp", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0x5a;
    bench.op.pattern.kind       = GFX3D_PATTERN_MONO;
    bench.op.pattern.foreground = 0xffff;
    for (int r = 0; r < 8; r++)
        bench.op.pattern.rows[r] = 0x55u << (r & 1);
    report(&bench);
    for (int bpp = 0; bpp < 2; bpp++) {
        setup(&bench, bpp ? "screen SRCINVERT 640x480 32 bpp" : "screen SRCINVERT 640x480 16 bpp",
              bpp ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
        bench.op.source.kind    = GFX3D_BLIT_SRC_SURFACE;
        bench.op.outcome[0].rop = 0x66;
        report(&bench);
    }

    /* transparent copies: a source key that stores nothing where it matches, the same written as the raster operation
       that leaves D, as a chip with a raster operation a key case has it, and by a range of colours */
    for (int k = 0; k < 3; k++) {
        static const char *names[] = { "keyed copy 640x480 16 bpp, nothing", "keyed copy 640x480 16 bpp, AAh",
                                       "range keyed copy 640x480 16 bpp, AAh" };

        setup(&bench, names[k], GFX3D_FMT_RGB565);
        bench.op.source.kind       = GFX3D_BLIT_SRC_SURFACE;
        bench.op.source_key.mode   = (k == 2) ? GFX3D_KEY_RANGE : GFX3D_KEY_EQUAL;
        bench.op.source_key.format = GFX3D_FMT_RGB565;
        bench.op.source_key.key    = 0x1234;
        bench.op.source_key.low    = 0x0000;
        bench.op.source_key.high   = 0x7bef;
        for (int o = 2; o < 4; o++) {
            bench.op.outcome[o].action = k ? GFX3D_BLIT_STORE_ROP : GFX3D_BLIT_STORE_NOTHING;
            bench.op.outcome[o].rop    = 0xaa;
        }
        report(&bench);
    }

    /* a desktop's small blits, a blit each: window frames and button edges, a focus rectangle's sides by PATINVERT,
       an icon's mask by SRCAND and its image by SRCINVERT from host memory, a word of two pixels */
    setup(&bench, "solid fill 8x8, a blit each", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0xf0;
    bench.op.pattern.foreground = 0x1234;
    small(&bench, GLYPHS, 8, 8);
    report(&bench);
    setup(&bench, "solid fill 640x1, a blit each", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0xf0;
    bench.op.pattern.foreground = 0x1234;
    small(&bench, HEIGHT, WIDTH, 1);
    report(&bench);
    setup(&bench, "solid fill 1x480, a blit each", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0xf0;
    bench.op.pattern.foreground = 0x1234;
    small(&bench, WIDTH, 1, HEIGHT);
    report(&bench);
    setup(&bench, "PATINVERT 2x60 and 100x2, a blit each", GFX3D_FMT_RGB565);
    bench.op.source.kind        = GFX3D_BLIT_SRC_NONE;
    bench.op.outcome[0].rop     = 0x5a;
    bench.op.pattern.foreground = 0xffff;
    small(&bench, GLYPHS, 2, 60);
    for (unsigned int i = 1; i < GLYPHS; i += 2) { /* every other one a frame's top or bottom */
        rects[i].right  = rects[i].left + 100;
        rects[i].bottom = rects[i].top + 2;
    }
    bench.pixels = (GLYPHS / 2) * (2.0 * 60 + 100.0 * 2);
    report(&bench);
    setup(&bench, "screen copy 8x8, a blit each", GFX3D_FMT_RGB565);
    bench.op.source.kind = GFX3D_BLIT_SRC_SURFACE;
    small(&bench, GLYPHS, 8, 8);
    report(&bench);
    for (int k = 0; k < 4; k++) {
        static const char *names[] = { "32x32 SRCAND, host 16 bpp, a blit each", "32x32 SRCINVERT, host 16 bpp, a blit each",
                                       "32x32 SRCAND, host 32 bpp, a blit each", "32x32 SRCINVERT, host 32 bpp, a blit each" };

        setup(&bench, names[k], (k < 2) ? GFX3D_FMT_RGB565 : GFX3D_FMT_ARGB8888);
        from_host(&bench);
        bench.op.outcome[0].rop = (k & 1) ? 0x66 : 0x88;
        small(&bench, 300, 32, 32);
        report(&bench);
    }
    setup(&bench, "2 pixels from host 16 bpp, a blit each", GFX3D_FMT_RGB565);
    from_host(&bench);
    small(&bench, GLYPHS, 2, 1);
    report(&bench);

    /* a screen of transparent 8x16 glyphs, one blit each, their bits in host memory */
    for (int bpp = 0; bpp < 2; bpp++) {
        static const gfx3d_memory_t font_mem = { font, sizeof(font) };

        setup(&bench, bpp ? "8x16 text 32 bpp, a blit a glyph" : "8x16 text 16 bpp, a blit a glyph",
              bpp ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
        bench.op.source.kind                  = GFX3D_BLIT_SRC_MONO;
        bench.op.source.surface.buffer.memory = &font_mem;
        bench.op.source.surface.buffer.offset = 0;
        bench.op.source.surface.buffer.pitch  = 1;
        bench.op.source.transparent           = 1;
        bench.op.source.foreground            = 0xffffffff;
        bench.blits                           = GLYPHS;
        bench.pixels                          = GLYPHS * 8 * 16;
        bench.raw                             = raw_text;
        for (int g = 0; g < GLYPHS; g++) {
            rects[g].left   = (g % 80) * 8;
            rects[g].top    = (g / 80) * 16;
            rects[g].right  = rects[g].left + 8;
            rects[g].bottom = rects[g].top + 16;
            rects[g].src_x  = 0;
            rects[g].src_y  = 0;
        }
        report(&bench);
    }

    /* the same glyphs as the ATI Mach64's engine sends one from host data: a blit of 16 one-row rectangles, the rows'
       bits staged one after another, the least significant bit first */
    {
        static const gfx3d_memory_t font_mem = { font, sizeof(font) };

        setup(&bench, "8x16 text 16 bpp, 16 rows a blit", GFX3D_FMT_RGB565);
        bench.op.source.kind                  = GFX3D_BLIT_SRC_MONO;
        bench.op.source.surface.buffer.memory = &font_mem;
        bench.op.source.surface.buffer.offset = 0;
        bench.op.source.bit_pitch             = 8192;
        bench.op.source.lsb_first             = 1;
        bench.op.source.transparent           = 1;
        bench.op.source.foreground            = 0xffffffff;
        bench.op.rect_count                   = 16;
        bench.blits                           = GLYPHS / 16;
        bench.each                            = 16;
        bench.pixels                          = (GLYPHS / 16) * 8 * 16;
        for (int g = 0; g < (GLYPHS / 16); g++)
            for (int n = 0; n < 16; n++) {
                gfx3d_blit_rect_t *r = &rects[g * 16 + n];

                r->left   = (g % 80) * 8;
                r->top    = (g / 80) * 16 + n;
                r->right  = r->left + 8;
                r->bottom = r->top + 1;
                r->src_x  = n * 8;
                r->src_y  = 0;
            }
        report(&bench);
    }

    /* a 720x480 frame of MPEG-2 luma macroblocks, a blit each */
    for (int k = 0; k < 4; k++) {
        static const char *names[] = { "MPEG intra 16x16 Y8, a blit each", "MPEG full-pel 16x16 Y8, a blit each",
                                       "MPEG half-pel 16x16 Y8, a blit each", "MPEG half-pel averaged 16x16 Y8, a blit each" };

        setup(&bench, names[k], GFX3D_FMT_Y8);
        macroblocks(&bench, k == 0, k >= 2, k == 3);
        report(&bench);
    }

    /* 320x240 to 640x480, bilinear, as the scaler takes it */
    for (int bpp = 0; bpp < 2; bpp++) {
        setup(&bench, bpp ? "2x bilinear stretch 8888" : "2x bilinear stretch 565", bpp ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
        bench.op.source.kind          = GFX3D_BLIT_SRC_SURFACE;
        bench.op.source.convert       = GFX3D_CONVERT_CHANNELS;
        bench.op.source.filter        = GFX3D_FILTER_LINEAR;
        bench.op.source.x.step        = 32768;
        bench.op.source.x.denominator = 65536;
        bench.op.source.x.limit       = WIDTH / 2 - 1;
        bench.op.source.y             = bench.op.source.x;
        bench.op.source.y.limit       = HEIGHT / 2 - 1;
        bench.raw                     = raw_stretch_vector;
        report(&bench);
        if ((!only || strstr(bench.name, only)) && (drawn == &vram_mem))
            printf("%-42s %-9s %10s %10s %10.0f\n", "  its rows on the one-pixel loop", "", "", "",
                   rate(&bench, raw_stretch_scalar));
    }

    /* 320x240 and 266x200 to 640x480, nearest, by a count of texels over pixels as the 3dfx Banshee's stretch steps */
    for (int k = 0; k < 4; k++) {
        static const char *names[] = { "2x nearest stretch 565, step 320/640", "2.4x nearest stretch 565, step 266/640",
                                       "2x nearest stretch 8888, step 320/640", "2.4x nearest stretch 8888, step 266/640" };

        setup(&bench, names[k], (k >= 2) ? GFX3D_FMT_XRGB8888 : GFX3D_FMT_RGB565);
        bench.op.source.kind          = GFX3D_BLIT_SRC_SURFACE;
        bench.op.source.x.step        = (k & 1) ? 266 : 320;
        bench.op.source.x.denominator = 640;
        bench.op.source.x.phase       = 319;
        bench.op.source.y.step        = (k & 1) ? 200 : 240;
        bench.op.source.y.denominator = 480;
        bench.op.source.y.phase       = 239;
        report(&bench);
    }

    /* NVIDIA's scaled images with beta4: the source weighed by a constant colour, alone or over the destination by
       the rest of its alpha, its steps held at one texel in 12.20 */
    for (int k = 0; k < 4; k++) {
        static const char   *names[] = { "beta premultiply 565 over 565", "beta blend 565 over 565",
                                         "beta premultiply 8888 over 8888", "beta blend 8888 over 8888" };
        const gfx3d_format_t format  = (k < 2) ? GFX3D_FMT_RGB565 : GFX3D_FMT_ARGB8888;

        setup(&bench, names[k], format);
        bench.op.source.kind              = GFX3D_BLIT_SRC_SURFACE;
        bench.op.source.convert           = GFX3D_CONVERT_CHANNELS;
        bench.op.source.x.step            = 1u << 20;
        bench.op.source.x.denominator     = 1u << 20;
        bench.op.source.x.limit           = WIDTH - 1;
        bench.op.source.x.clamp           = 1;
        bench.op.source.y                 = bench.op.source.x;
        bench.op.source.y.limit           = HEIGHT - 1;
        bench.op.blend.enable             = 1;
        bench.op.blend.dst                = (k & 1) ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_ZERO;
        bench.op.blend.color0             = 0x80c08040;
        bench.op.blend.rgb.c.source       = GFX3D_SOURCE_COLOR0;
        bench.op.blend.rgb.c.complement   = 0;
        bench.op.blend.alpha.c.source     = GFX3D_SOURCE_COLOR0;
        bench.op.blend.alpha.c.complement = 0;
        report(&bench);
    }

    /* the same, its steps held to the source, as NVIDIA's scaled images hold theirs */
    setup(&bench, "2x bilinear stretch 565, held", GFX3D_FMT_RGB565);
    bench.op.source.kind          = GFX3D_BLIT_SRC_SURFACE;
    bench.op.source.convert       = GFX3D_CONVERT_CHANNELS;
    bench.op.source.filter        = GFX3D_FILTER_LINEAR;
    bench.op.source.x.step        = 32768;
    bench.op.source.x.denominator = 65536;
    bench.op.source.x.limit       = WIDTH / 2 - 1;
    bench.op.source.x.clamp       = 1;
    bench.op.source.y             = bench.op.source.x;
    bench.op.source.y.limit       = HEIGHT / 2 - 1;
    report(&bench);
}

int
main(int argc, char **argv)
{
    static const char *units[] = { "none", "Advanced SIMD", "SSE2" };

    only = (argc > 1) ? argv[1] : NULL;
    vram = (uint8_t *) malloc(VRAM);
    if (!vram)
        return 1;
    for (size_t i = 0; i < VRAM; i++)
        vram[i] = (uint8_t) (i * 2654435761u >> 13);
    for (size_t i = 0; i < sizeof(font); i++)
        font[i] = (uint8_t) (i * 40503u >> 7);
    for (size_t i = 0; i < sizeof(icon); i++)
        icon[i] = (uint8_t) (i * 2246822519u >> 11);
    for (size_t i = 0; i < 16 * 16; i++)
        residual[i] = (int16_t) ((int) ((i * 2654435761u) >> 23) - 256);
    vram_mem.base = vram;
    vram_mem.size = VRAM;
    /* the pages in a shuffled order, a fixed one */
    for (uint32_t p = 0; p < (VRAM >> 8); p++)
        pages[p] = p << 8;
    for (uint32_t p = (VRAM >> 8) - 1, seed = 1; p > 0; p--) {
        const uint32_t q = (seed = seed * 1103515245u + 12345u) % (p + 1);
        const uint32_t t = pages[p];

        pages[p] = pages[q];
        pages[q] = t;
    }
    paged_mem            = vram_mem;
    paged_mem.pages      = pages;
    paged_mem.page_shift = 8;
    printf("vector loops: %s\n", units[gfx3d_blit_stretch_vector()]);
    printf("%-42s %-9s %10s %10s %10s %11s\n", "Mpixel/s", "path", "generic", "fast", "raw rows", "a blit");
    cases();
    drawn = &paged_mem;
    cases();
    free(vram);
    return 0;
}
