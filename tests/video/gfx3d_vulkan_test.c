/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Vulkan backend of the triangle pipeline: what it
 *          puts into video memory against what the software pipeline
 *          does. Skipped on hosts without a Vulkan device.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/gfx3d.h>

#define WIDTH  96
#define HEIGHT 80
#define VRAM   (1 << 20)
#define DEPTH  (VRAM / 2)

static int            failures;
static uint8_t        gpu_vram[VRAM];
static uint8_t        cpu_vram[VRAM];
static gfx3d_memory_t gpu_mem = { gpu_vram, VRAM };
static gfx3d_memory_t cpu_mem = { cpu_vram, VRAM };
static uint32_t       rng     = 12345;

static uint32_t
next(void)
{
    rng = rng * 1103515245 + 12345;
    return rng >> 8;
}

static float
coord(int range)
{
    return (float) (next() % (uint32_t) (range * 16)) / 16.0f - 4.0f;
}

static gfx3d_vertex_t
random_vertex(void)
{
    gfx3d_vertex_t v;

    memset(&v, 0, sizeof(v));
    v.x        = coord(WIDTH + 8);
    v.y        = coord(HEIGHT + 8);
    v.attr.z   = (float) (next() % 1000) / 1000.0f;
    v.attr.w   = 1.0f;
    v.attr.r   = (float) (next() % 256);
    v.attr.g   = (float) (next() % 256);
    v.attr.b   = (float) (next() % 256);
    v.attr.a   = (float) (next() % 256);
    v.attr.fog = (float) (next() % 1000) / 1000.0f;
    return v;
}

static void
target(gfx3d_state_t *st, gfx3d_format_t format)
{
    gfx3d_state_reset(st);
    st->color_format = format;
    st->color_pitch  = WIDTH * gfx3d_bytes_per_pixel(format);
    st->clip_right   = WIDTH;
    st->clip_bottom  = HEIGHT;
    st->depth_offset = DEPTH;
    st->depth_pitch  = WIDTH * 2;
}

static uint32_t
load(const uint8_t *p, unsigned int bytes)
{
    uint32_t v = 0;

    for (unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t) p[i] << (8 * i);
    return v;
}

/* Pixels whose depth differs by more than 1, or whose colour differs by more than steps in a channel at the format's
   precision. The GPU interpolates in single precision where the software pipeline sets up its planes in double, so
   values right on a step may round the other way. */
static int
differences(gfx3d_format_t format, int steps)
{
    const unsigned int bpp     = gfx3d_bytes_per_pixel(format);
    const int          bits[4] = { 8 - ((format == GFX3D_FMT_RGB565) ? 5 : 8), 8 - ((format == GFX3D_FMT_RGB565) ? 6 : 8),
                                   8 - ((format == GFX3D_FMT_RGB565) ? 5 : 8), 0 }; /* dropped bits of b g r a */
    int                count   = 0;

    for (uint32_t at = 0; at < (uint32_t) (WIDTH * HEIGHT * 2); at += 2) {
        const int d = (int) load(gpu_vram + DEPTH + at, 2) - (int) load(cpu_vram + DEPTH + at, 2);

        count += (d > 1) || (d < -1);
    }
    for (uint32_t at = 0; at < (uint32_t) (WIDTH * HEIGHT * bpp); at += bpp) {
        const uint32_t g = gfx3d_unpack_color(format, load(gpu_vram + at, bpp), NULL);
        const uint32_t c = gfx3d_unpack_color(format, load(cpu_vram + at, bpp), NULL);

        for (unsigned int i = 0; i < 4; i++) {
            const int d = (int) (((g >> (8 * i)) & 0xff) >> bits[i]) - (int) (((c >> (8 * i)) & 0xff) >> bits[i]);

            if ((d > steps) || (d < -steps)) {
                count++;
                break;
            }
        }
    }
    return count;
}

/* Draws the same random triangles both ways over a few synchronizes, the CPU writing between them. */
static void
check(gfx3d_renderer_t *gpu, const char *name, const gfx3d_state_t *st, int steps)
{
    int diff;

    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < 24; i++) {
            const gfx3d_vertex_t a = random_vertex();
            const gfx3d_vertex_t b = random_vertex();
            const gfx3d_vertex_t c = random_vertex();

            gfx3d_draw(gpu, st, &a, &b, &c, 0.5f);
            gfx3d_draw_triangle(&cpu_mem, st, &a, &b, &c, 0.5f);
        }
        gfx3d_synchronize(gpu);
        /* a CPU write between rounds, which the copies must pick up */
        gpu_vram[round * 64 + 1] ^= 0x5a;
        cpu_vram[round * 64 + 1] ^= 0x5a;
        gfx3d_cpu_written(gpu, round * 64 + 1, 1);
    }
    diff = differences(st->color_format, steps);
    if (diff) {
        fprintf(stderr, "%s: %d pixels differ\n", name, diff);
        failures++;
    }
}

static void
reset_memory(void)
{
    for (size_t i = 0; i < VRAM; i++)
        gpu_vram[i] = cpu_vram[i] = (uint8_t) (i * 7);
}

int
main(void)
{
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, GFX3D_BACKEND_VULKAN);
    gfx3d_state_t     st;

    if (!gpu || (gfx3d_renderer_backend(gpu) != GFX3D_BACKEND_VULKAN)) {
        printf("no Vulkan device: skipped\n");
        gfx3d_renderer_close(gpu);
        return 0;
    }

    for (int f = 0; f < 2; f++) {
        const gfx3d_format_t format = f ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565;

        reset_memory();
        target(&st, format);
        st.gouraud = 0;
        check(gpu, "flat", &st, 0);

        reset_memory();
        target(&st, format);
        check(gpu, "gouraud", &st, 1);

        reset_memory();
        target(&st, format);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        check(gpu, "depth", &st, 1);

        reset_memory();
        target(&st, format);
        st.dither = 1;
        check(gpu, "dither", &st, 1);

        reset_memory();
        target(&st, format);
        st.fog       = 1;
        st.fog_color = 0x204080;
        check(gpu, "fog", &st, 1);

        reset_memory();
        target(&st, format);
        st.alpha_test = 1;
        st.alpha_func = GFX3D_CMP_GREATER;
        st.alpha_ref  = 0x80;
        check(gpu, "alpha test", &st, 1);

        reset_memory();
        target(&st, format);
        st.color_write_mask = f ? 0x00ff00ff : 0x07e0;
        check(gpu, "write mask", &st, 1);

        reset_memory();
        target(&st, format);
        st.clip_left   = 10;
        st.clip_top    = 7;
        st.clip_right  = 70;
        st.clip_bottom = 50;
        check(gpu, "clip", &st, 1);

        reset_memory();
        target(&st, format);
        st.blend     = 1;
        st.blend_src = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
        check(gpu, "blend", &st, 2);
    }

    gfx3d_renderer_close(gpu);
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
