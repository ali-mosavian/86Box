/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Throughput of the triangle pipeline's scanout composite, in
 *          ns a line and a pixel: a frame's lines, and video overlays as
 *          the chips describe them, the ATI Radeon's DVD playback first
 *          (vid_ati_ov0.c: a 720x480 4:2:0 image shown at 360x270 under
 *          a graphics key, as ATI's DVD player sets it on Windows XP).
 *          Not a test: run it by hand.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <86box/gfx3d.h>
#include "gfx3d_internal.h"

#define VRAM   (16 << 20)
#define WIDTH  640
#define HEIGHT 480
#define KEY    0x00100010 /* the graphics the overlay shows through */

static uint8_t               *vram;
static gfx3d_memory_t         vram_mem;
static uint32_t               line[WIDTH];
static gfx3d_overlay_kernels_t kernels;
static const char            *only; /* the cases whose names hold it, or all */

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

/* A case: an overlay or a frame over lines y0 to y1 of the screen, its pixels a line. */
typedef struct bench_t {
    const char     *name;
    gfx3d_overlay_t overlay;
    gfx3d_frame_t   frame;
    int             is_frame;
    int             y0;
    int             y1;
    unsigned int    pixels;
} bench_t;

/* The Radeon's horizontal kernels from the four coefficient registers the DVD player writes, phases 5 to 7 the
   mirror of 3 to 1, as ov0_kernel builds them; the two-tap vertical blend 32 - 4f and 4f. */
static void
radeon_kernels(gfx3d_overlay_kernels_t *k)
{
    static const uint32_t coef[5] = { 0x00071207, 0x00091205, 0x010b1004, 0x000d1102, 0x050b0b05 };

    memset(k, 0, sizeof(*k));
    for (int plane = 0; plane < 2; plane++) {
        for (int p = 0; p < 5; p++) {
            k->taps[0][plane][p][0] = (int8_t) (((int) (coef[p] & 0xf) ^ 8) - 8);
            k->taps[0][plane][p][1] = (int8_t) ((coef[p] >> 8) & 0x7f);
            k->taps[0][plane][p][2] = (int8_t) ((coef[p] >> 16) & 0x7f);
            k->taps[0][plane][p][3] = (int8_t) (((int) ((coef[p] >> 24) & 0xf) ^ 8) - 8);
        }
        for (int p = 5; p < 8; p++)
            for (int t = 0; t < 4; t++)
                k->taps[0][plane][p][t] = k->taps[0][plane][8 - p][3 - t];
        for (int f = 0; f < 8; f++) {
            k->taps[1][plane][f][1] = (int8_t) (32 - 4 * f);
            k->taps[1][plane][f][2] = (int8_t) (4 * f);
        }
    }
}

/* ATI's DVD player on the Radeon 7200: OV0 at (91, 75) to (450, 344), a 720x480 YUV12 image at 2:1 across and 1.78:1
   down, the U and V planes at their own steps, a range key on the desktop's 32 bpp graphics, the video key off. */
static void
radeon_dvd(bench_t *b, int keyed, int with_kernels)
{
    gfx3d_overlay_t *o = &b->overlay;

    memset(&b->overlay, 0, sizeof(*b) - offsetof(bench_t, overlay));
    o->x                    = 91;
    o->y                    = 75;
    o->width                = 360;
    o->height               = 270;
    o->source.format        = GFX3D_FMT_YUV420;
    o->source.buffer.offset = 4 << 20;
    o->source.buffer.pitch  = 768;
    o->source.wrap          = 1;
    o->src_x                = 0;
    o->step_x               = (gfx3d_step_t) { 0x80000, 0x200000, 1u << 20, 719, 1 };
    o->step_y               = (gfx3d_step_t) { 0x60000, 0x1c7100, 1u << 20, 479, 1 };
    o->chroma[0]            = (gfx3d_buffer_t) { .offset = (4 << 20) + 768 * 480, .pitch = 384 };
    o->chroma[1]            = (gfx3d_buffer_t) { .offset = (4 << 20) + 768 * 480 + 384 * 240, .pitch = 384 };
    o->planar_steps         = 1;
    o->planar_x[0]          = (gfx3d_step_t) { 0x80000, 0x100000, 1u << 20, 359, 1 };
    o->planar_x[1]          = o->planar_x[0];
    o->planar_y             = (gfx3d_step_t) { (uint32_t) -0x10000, 0x1c7100 >> 1, 1u << 20, 239, 1 };
    o->yuv                  = (gfx3d_yuv_matrix_t) {
        { { 298, 0, 409 }, { 298, -100, -208 }, { 298, 516, 0 } },
        { -56992, 34784, -70688 },
        8
    };
    if (with_kernels) {
        radeon_kernels(&kernels);
        o->kernels = &kernels;
    } else
        o->filter_x = o->filter_y = 1;
    if (keyed) {
        o->keys.enable              = 1;
        o->keys.frame.format        = GFX3D_FMT_XRGB8888;
        o->keys.frame.buffer.pitch  = WIDTH * 4;
        o->keys.graphics.mode       = GFX3D_KEY_EQUAL;
        o->keys.graphics.key        = KEY;
        o->keys.graphics.mask       = 0xffffff;
        o->keys.video_ahead         = 1;
        o->keys.mix                 = 0x0c; /* where the graphics match */
    }
    b->y0     = o->y;
    b->y1     = o->y + (int) o->height;
    b->pixels = o->width;
}

/* A 4:2:2 image at 1:1 through two-tap filters, as the Rage 128 shows a video file. */
static void
packed_one_to_one(bench_t *b)
{
    gfx3d_overlay_t *o = &b->overlay;

    memset(&b->overlay, 0, sizeof(*b) - offsetof(bench_t, overlay));
    o->width                = 640;
    o->height               = 480;
    o->source.format        = GFX3D_FMT_YUYV;
    o->source.buffer.offset = 4 << 20;
    o->source.buffer.pitch  = 1280;
    o->step_x               = (gfx3d_step_t) { 0, 1u << 20, 1u << 20, 639, 1 };
    o->step_y               = (gfx3d_step_t) { 0, 1u << 20, 1u << 20, 479, 1 };
    o->filter_x = o->filter_y = 1;
    b->y0                     = 0;
    b->y1                     = 480;
    b->pixels                 = 640;
}

/* The desktop: a 32 bpp frame. */
static void
desktop(bench_t *b)
{
    gfx3d_frame_t *f = &b->frame;

    memset(&b->overlay, 0, sizeof(*b) - offsetof(bench_t, overlay));
    f->width                = WIDTH;
    f->height               = HEIGHT;
    f->source.format        = GFX3D_FMT_XRGB8888;
    f->source.buffer.pitch  = WIDTH * 4;
    b->is_frame             = 1;
    b->y0                   = 0;
    b->y1                   = HEIGHT;
    b->pixels               = WIDTH;
}

/* Frames of the case for about a second; the ns a line and a pixel. */
static void
run(const bench_t *b)
{
    unsigned int frames = 0;
    double       t0;
    double       t;

    if (only && !strstr(b->name, only))
        return;
    t0 = now();
    do {
        for (int y = b->y0; y < b->y1; y++) {
            if (b->is_frame)
                gfx3d_compose_frame(&vram_mem, &b->frame, y, line, 0, WIDTH);
            else {
                for (int x = 0; x < WIDTH; x++) /* the keyed desktop under the window */
                    line[x] = KEY;
                gfx3d_compose_overlay(&vram_mem, &b->overlay, y, line, 0, WIDTH);
            }
        }
        frames++;
        t = now() - t0;
    } while (t < 1.0);
    {
        const double lines = (double) frames * (b->y1 - b->y0);

        printf("%-48s %9.0f ns a line %7.1f ns a pixel %8.0f lines/s\n", b->name, t / lines * 1e9,
               t / lines / b->pixels * 1e9, lines / t);
    }
}

int
main(int argc, char **argv)
{
    bench_t b;

    only = (argc > 1) ? argv[1] : NULL;
    vram = malloc(VRAM);
    if (!vram)
        return 1;
    for (size_t i = 0; i < VRAM; i++)
        vram[i] = (uint8_t) (i * 2654435761u >> 13);
    for (size_t i = 0; i < (size_t) WIDTH * HEIGHT; i++) /* the desktop keyed under the window */
        memcpy(vram + i * 4, &(uint32_t) { KEY }, 4);
    vram_mem = (gfx3d_memory_t) { vram, VRAM };

    b.name = "Radeon DVD, 720x480 4:2:0 at 360x270, keyed";
    radeon_dvd(&b, 1, 1);
    run(&b);
    b.name = "Radeon DVD, not keyed";
    radeon_dvd(&b, 0, 1);
    run(&b);
    b.name = "Radeon DVD's steps through two-tap filters";
    radeon_dvd(&b, 0, 0);
    run(&b);
    b.name = "4:2:2 at 1:1, 640 wide, two-tap filters";
    packed_one_to_one(&b);
    run(&b);
    b.name = "32 bpp desktop frame, 640 wide";
    desktop(&b);
    run(&b);
    free(vram);
    return 0;
}
