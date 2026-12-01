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
 *          2x bilinear stretches. Not a test: run it by hand.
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
    unsigned int blits; /* the op again with the next rectangle each time */
    double       pixels;
    void (*raw)(const struct bench_t *bench);
} bench_t;

static gfx3d_blit_rect_t rects[GLYPHS];

static void
frame(const bench_t *bench)
{
    gfx3d_blit_t op = bench->op;

    for (unsigned int i = 0; i < bench->blits; i++) {
        op.rects                        = &rects[i];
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
    printf("%-42s %-9s %10.1f %10.0f %10s\n", bench->name, gfx3d_blit_path(drawn, &bench->op, NULL, NULL) ? gfx3d_blit_path(drawn, &bench->op, NULL, NULL) : "generic",
           generic, fast, raw);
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
    printf("%-42s %-9s %10s %10s %10s\n", "Mpixel/s", "path", "generic", "fast", "raw rows");
    cases();
    drawn = &paged_mem;
    cases();
    free(vram);
    return 0;
}
