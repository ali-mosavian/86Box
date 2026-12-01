/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV4 to NV15 renderer bridge: the backend a
 *          chip's renderer draws on, and when Celsius drawing charges its
 *          PGRAPH time.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;

extern int nv_test_dma_active;

/* The PGRAPH time charged: how often, and the core cycles and bytes in all. */
static unsigned charges;
static uint64_t charged_cycles, charged_bytes;

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    (void) d;
    if (!core_cycles)
        return;
    charges++;
    charged_cycles += core_cycles;
    charged_bytes += bytes;
}

int
nv10_pfb_graph_aliased(const nv_t *d)
{
    (void) d;
    return 0;
}

/* The SDL3 lane chip draws where NV15_GFX3D says, on the host GPU gfx3d picks when it is unset; recorded or
   replayed inputs, and chips without the lane, draw in software. */
static void
test_backend(void)
{
    static const nv_chip_t sdl3   = { .gpu_lane = NV_GPU_LANE_SDL3 };
    static const nv_chip_t opengl = { .gpu_lane = NV_GPU_LANE_OPENGL };
    static const nv_chip_t none   = { .gpu_lane = NV_GPU_LANE_NONE };
    static const struct {
        const nv_chip_t *chip;
        int              inputs;
        const char      *setting;
        gfx3d_backend_t  backend;
    } cases[] = {
        { &sdl3,   0, NULL,       GFX3D_BACKEND_AUTO     },
        { &sdl3,   0, "auto",     GFX3D_BACKEND_AUTO     },
        { &sdl3,   0, "vulkan",   GFX3D_BACKEND_VULKAN   },
        { &sdl3,   0, "opengl",   GFX3D_BACKEND_OPENGL   },
        { &sdl3,   0, "software", GFX3D_BACKEND_SOFTWARE },
        { &sdl3,   1, NULL,       GFX3D_BACKEND_SOFTWARE },
        { &sdl3,   1, "vulkan",   GFX3D_BACKEND_SOFTWARE },
        { &opengl, 0, NULL,       GFX3D_BACKEND_SOFTWARE },
        { &opengl, 0, "vulkan",   GFX3D_BACKEND_SOFTWARE },
        { &none,   0, NULL,       GFX3D_BACKEND_SOFTWARE },
    };

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const gfx3d_backend_t backend = nv_gfx3d_backend(cases[i].chip, cases[i].inputs, cases[i].setting);

        CHECK(backend == cases[i].backend, "case %u: %s, expected %s", i, gfx3d_backend_name(backend),
              gfx3d_backend_name(cases[i].backend));
    }
}

#define VRAM (1u << 20)

/* A chip that charges PGRAPH time, with 1 MB of VRAM and a renderer over it. */
static nv_t *
open_chip(void)
{
    static const nv_chip_t chip = { .gpu_lane = NV_GPU_LANE_NONE, .graph_busy = 1 };
    static monitor_t monitor;
    nv_t *d = calloc(1, sizeof(nv_t));
    d->chip = &chip;
    d->svga.vram = calloc(1, VRAM);
    d->svga.vram_mask = VRAM - 1;
    d->svga.changedvram = calloc(1, VRAM >> 12);
    d->svga.monitor = &monitor;
    nv_gfx3d_init(d);
    return d;
}

static void
close_chip(nv_t *d)
{
    nv_gfx3d_close(d);
    free(d->svga.vram);
    free(d->svga.changedvram);
    free(d);
}

/* A 64 x 64 R5G6B5 target at 0 with its depth at 64 KB. */
static void
target_state(gfx3d_state_t *st)
{
    gfx3d_state_reset(st);
    st->color_buffer.pitch = st->depth_buffer.pitch = 128;
    st->depth_buffer.offset = 65536;
    st->clip_right = st->clip_bottom = 64;
    st->depth_test = st->depth_write = 1;
}

static nv10_celsius_primitive_t
triangle(float size)
{
    nv10_celsius_primitive_t p;
    memset(&p, 0, sizeof(p));
    p.kind = NV10_CELSIUS_TRIANGLE;
    p.count = 1;
    p.vertex[0][1].x = size;
    p.vertex[0][2].y = size;
    for (unsigned i = 0; i < 3; i++)
        p.vertex[0][i].attr.tex[0].w = 1.0f;
    return p;
}

/* Off a DMA pushbuffer, each primitive charges its time at once. */
static void
test_charge_at_once(void)
{
    nv_t *d = open_chip();
    gfx3d_state_t st;
    const nv_gfx3d_texels_t texels = { .apart = 1 };
    target_state(&st);
    const nv10_celsius_primitive_t p = triangle(32.0f);
    nv_test_dma_active = 0;
    charges = 0;
    charged_cycles = charged_bytes = 0;
    const uint64_t fragments = nv_gfx3d_celsius(d, &st, &texels, &p);
    CHECK(fragments > 400 && fragments < 600, "a 32-pixel triangle covers %llu", (unsigned long long) fragments);
    CHECK(charges == 1 && charged_cycles == (fragments + 3) / 4 && charged_bytes == fragments * (2 + 2 * 2),
          "charged %u times, %llu cycles, %llu bytes", charges, (unsigned long long) charged_cycles,
          (unsigned long long) charged_bytes);
    close_chip(d);
}

/* On a DMA pushbuffer the draws batch: their time is charged together when a VRAM pushbuffer read reaches the rows
   they write, or PGRAPH synchronizes; a read elsewhere charges none of it. */
static void
test_batch(void)
{
    nv_t *d = open_chip();
    gfx3d_state_t st;
    const nv_gfx3d_texels_t texels = { .apart = 1 };
    target_state(&st);
    const nv10_celsius_primitive_t p = triangle(16.0f);
    nv_test_dma_active = 1;
    charges = 0;
    charged_cycles = charged_bytes = 0;
    uint64_t fragments = 0;
    for (unsigned i = 0; i < 3; i++)
        fragments += nv_gfx3d_celsius(d, &st, &texels, &p);
    CHECK(charges == 0 && nv_gfx3d_batching(d), "batched draws charge nothing yet");
    nv_gfx3d_read_pushbuffer(d, 200000, 4);
    CHECK(charges == 0, "a pushbuffer read past the batch's rows charges nothing");
    nv_gfx3d_read_pushbuffer(d, 128 * 4, 4);
    CHECK(charges == 1 && charged_cycles == (fragments + 3) / 4 && charged_bytes == fragments * 6,
          "a read of its rows charges the batch at once: %u charges, %llu cycles", charges,
          (unsigned long long) charged_cycles);

    /* a texture over the color rows draws at once, and the draws before it charge at the next synchronization */
    const nv_gfx3d_texels_t aliased = { .apart = 1, .count = 1, .range = { { 0, 64 } } };
    charges = 0;
    nv_gfx3d_celsius(d, &st, &texels, &p);
    nv_gfx3d_celsius(d, &st, &aliased, &p);
    CHECK(charges == 1, "a draw reading what it writes charges at once");
    nv_gfx3d_flush(d);
    CHECK(charges == 2, "PGRAPH synchronizing charges the batch before it");

    /* 512 draws complete a batch, which a pushbuffer read anywhere then charges */
    charges = 0;
    const nv10_celsius_primitive_t small = triangle(2.0f);
    for (unsigned i = 0; i < 512; i++)
        nv_gfx3d_celsius(d, &st, &texels, &small);
    nv_gfx3d_read_pushbuffer(d, 200000, 4);
    CHECK(charges == 1, "512 draws complete their batch");

    /* a line completes the batch and charges its own time at once */
    nv10_celsius_primitive_t line = triangle(0.0f);
    line.kind = NV10_CELSIUS_LINE;
    line.size = 1.0f;
    line.vertex[0][1].x = 30.0f;
    line.vertex[0][1].y = 5.0f;
    charges = 0;
    nv_gfx3d_celsius(d, &st, &texels, &p);
    nv_gfx3d_celsius(d, &st, &texels, &line);
    CHECK(charges == 1, "the line charges at once");
    nv_gfx3d_read_pushbuffer(d, 200000, 4);
    CHECK(charges == 2, "the batch it completed charges at the next pushbuffer read");
    nv_test_dma_active = 0;
    close_chip(d);
}

int
main(void)
{
    test_backend();
    test_charge_at_once();
    test_batch();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
