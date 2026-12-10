/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV4 to NV15 renderer bridge: the backend a
 *          chip's renderer draws on, when Celsius drawing charges its
 *          PGRAPH time, and the bus time of the texels it samples.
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

extern int      nv_test_dma_active;
extern unsigned nv_test_bus_transfers;
extern uint64_t nv_test_bus_bytes;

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

/* Every chip draws where NV15_GFX3D says, on the host GPU gfx3d picks when it is unset; recorded or replayed inputs
   draw in software. */
static void
test_backend(void)
{
    static const struct {
        int             inputs;
        const char     *setting;
        gfx3d_backend_t backend;
    } cases[] = {
        { 0, NULL,       GFX3D_BACKEND_AUTO     },
        { 0, "auto",     GFX3D_BACKEND_AUTO     },
        { 0, "vulkan",   GFX3D_BACKEND_VULKAN   },
        { 0, "opengl",   GFX3D_BACKEND_OPENGL   },
        { 0, "software", GFX3D_BACKEND_SOFTWARE },
        { 1, NULL,       GFX3D_BACKEND_SOFTWARE },
        { 1, "vulkan",   GFX3D_BACKEND_SOFTWARE },
    };

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const gfx3d_backend_t backend = nv_gfx3d_backend(cases[i].inputs, cases[i].setting);

        CHECK(backend == cases[i].backend, "case %u: %s, expected %s", i, gfx3d_backend_name(backend),
              gfx3d_backend_name(cases[i].backend));
    }
}

#define VRAM (1u << 20)

/* The GeForce2 GTS's pixel pipelines: four, two texture units each. */
static const nv_chip_t nv15_pipes = { .graph_busy = 1, .graph_pipes = 4, .graph_tmus_per_pipe = 2 };

/* A chip that charges PGRAPH time with `chip`'s pipelines, with 1 MB of VRAM and no renderer yet. */
static nv_t *
new_chip(const nv_chip_t *chip)
{
    static monitor_t monitor;
    nv_t            *d  = calloc(1, sizeof(nv_t));
    d->chip             = chip;
    d->svga.vram        = calloc(1, VRAM);
    d->svga.vram_mask   = VRAM - 1;
    d->svga.changedvram = calloc(1, VRAM >> 12);
    d->svga.monitor     = &monitor;
    return d;
}

/* new_chip's chip with a renderer over its VRAM. */
static nv_t *
open_chip_with(const nv_chip_t *chip)
{
    nv_t *d = new_chip(chip);
    nv_gfx3d_init(d);
    return d;
}

static nv_t *
open_chip(void)
{
    return open_chip_with(&nv15_pipes);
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
    st->depth_buffer.offset                         = 65536;
    st->clip_right = st->clip_bottom = 64;
    st->depth_test = st->depth_write = 1;
}

static nv10_celsius_primitive_t
triangle(float size)
{
    nv10_celsius_primitive_t p;
    memset(&p, 0, sizeof(p));
    p.kind           = NV10_CELSIUS_TRIANGLE;
    p.count          = 1;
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
    nv_t                   *d = open_chip();
    gfx3d_state_t           st;
    const nv_gfx3d_texels_t texels = { .apart = 1 };
    target_state(&st);
    const nv10_celsius_primitive_t p = triangle(32.0f);
    nv_test_dma_active               = 0;
    charges                          = 0;
    charged_cycles = charged_bytes = 0;
    const uint64_t fragments       = nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &p);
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
    nv_t                   *d = open_chip();
    gfx3d_state_t           st;
    const nv_gfx3d_texels_t texels = { .apart = 1 };
    target_state(&st);
    const nv10_celsius_primitive_t p = triangle(16.0f);
    nv_test_dma_active               = 1;
    charges                          = 0;
    charged_cycles = charged_bytes = 0;
    uint64_t fragments             = 0;
    for (unsigned i = 0; i < 3; i++)
        fragments += nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &p);
    CHECK(charges == 0 && nv_gfx3d_batching(d), "batched draws charge nothing yet");
    nv_gfx3d_read_pushbuffer(d, 200000, 4);
    CHECK(charges == 0, "a pushbuffer read past the batch's rows charges nothing");
    nv_gfx3d_read_pushbuffer(d, 128 * 4, 4);
    CHECK(charges == 1 && charged_cycles == (fragments + 3) / 4 && charged_bytes == fragments * 6,
          "a read of its rows charges the batch at once: %u charges, %llu cycles", charges,
          (unsigned long long) charged_cycles);

    /* a texture over the color rows draws at once, and the draws before it charge at the next synchronization */
    const nv_gfx3d_texels_t aliased = { .apart = 1, .count = 1, .range = { { 0, 64 } } };
    charges                         = 0;
    nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &p);
    nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &aliased, &p);
    CHECK(charges == 1, "a draw reading what it writes charges at once");
    nv_gfx3d_flush(d);
    CHECK(charges == 2, "PGRAPH synchronizing charges the batch before it");

    /* 512 draws complete a batch, which a pushbuffer read anywhere then charges */
    charges                              = 0;
    const nv10_celsius_primitive_t small = triangle(2.0f);
    for (unsigned i = 0; i < 512; i++)
        nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &small);
    nv_gfx3d_read_pushbuffer(d, 200000, 4);
    CHECK(charges == 1, "512 draws complete their batch");

    /* a line completes the batch and charges its own time at once */
    nv10_celsius_primitive_t line = triangle(0.0f);
    line.kind                     = NV10_CELSIUS_LINE;
    line.size[0]                  = 1.0f;
    line.vertex[0][1].x           = 30.0f;
    line.vertex[0][1].y           = 5.0f;
    charges                       = 0;
    nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &p);
    nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &line);
    CHECK(charges == 1, "the line charges at once");
    nv_gfx3d_read_pushbuffer(d, 200000, 4);
    CHECK(charges == 2, "the batch it completed charges at the next pushbuffer read");
    nv_test_dma_active = 0;
    close_chip(d);
}

/* Maps PGRAPH's 256-byte blocks of the first 32 KB, the target's colour rows, to VRAM from `to` on, the rest to themselves,
   as the PFB's tile-map update does. */
static void
map_color_blocks(nv_t *d, uint32_t to)
{
    nv_gfx3d_tiling_changing(d);
    for (uint32_t block = 0; block < VRAM / NV10_TILE_BLOCK; block++)
        d->graph_map.blocks[block] = (block < 128 ? to : 0) + block * NV10_TILE_BLOCK;
    d->graph_map.active = 1;
    nv_gfx3d_tiling_changed(d);
}

/* Through a tile map, a batch's colour rows are the VRAM their blocks reach: a pushbuffer read there completes it, one
   at the PGRAPH address does not. After the map changes, a new batch's rows follow the new map. */
static void
test_batch_tiled(void)
{
    nv_t                   *d = open_chip();
    gfx3d_state_t           st;
    const nv_gfx3d_texels_t texels = { .apart = 1 };
    target_state(&st);
    const nv10_celsius_primitive_t p = triangle(16.0f);
    d->graph_map.blocks              = calloc(VRAM / NV10_TILE_BLOCK, sizeof(*d->graph_map.blocks));
    nv_test_dma_active               = 1;
    for (unsigned pass = 0; pass < 2; pass++) {
        const uint32_t to = pass ? 0xc0000 : 0x80000, other = pass ? 0x80000 : 0xc0000;
        map_color_blocks(d, to);
        charges = 0;
        for (unsigned i = 0; i < 3; i++)
            nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &p);
        nv_gfx3d_read_pushbuffer(d, 128 * 4, 4);
        nv_gfx3d_read_pushbuffer(d, other + 128 * 4, 4);
        CHECK(charges == 0, "map %u: reads off the mapped rows charge nothing (%u)", pass, charges);
        nv_gfx3d_read_pushbuffer(d, to + 128 * 4, 4);
        CHECK(charges == 1, "map %u: a read of the mapped rows charges the batch (%u)", pass, charges);
    }
    nv_test_dma_active  = 0;
    d->graph_map.active = 0;
    nv_gfx3d_tiling_changed(d);
    free(d->graph_map.blocks);
    d->graph_map.blocks = NULL;
    close_chip(d);
}

/* Closing a chip's renderer forgets what it freed: the renderer opens again on the same chip, untiled after tiled,
   with no tile map left from before to free twice. */
static void
test_reopen(void)
{
    nv_t *d             = new_chip(&nv15_pipes);
    d->graph_map.blocks = calloc(VRAM / NV10_TILE_BLOCK, sizeof(*d->graph_map.blocks));
    for (uint32_t block = 0; block < VRAM / NV10_TILE_BLOCK; block++)
        d->graph_map.blocks[block] = block << NV10_TILE_BLOCK_SHIFT;
    nv_gfx3d_init(d);
    CHECK(d->gfx3d.logical, "a tiled renderer maps VRAM back to PGRAPH addresses");
    nv_gfx3d_close(d);
    free(d->graph_map.blocks);
    d->graph_map.blocks = NULL;
    nv_gfx3d_init(d);
    CHECK(!d->gfx3d.logical, "the untiled renderer keeps the tile map closed before");
    close_chip(d);
}

/* The core clocks a 32-pixel triangle with `textures` textures charges on `chip`. */
static uint64_t
charged_for(const nv_chip_t *chip, unsigned textures, uint64_t *fragments)
{
    nv_t                   *d = open_chip_with(chip);
    gfx3d_state_t           st;
    const nv_gfx3d_texels_t texels = { .apart = 1 };
    target_state(&st);
    st.textures                      = textures;
    const nv10_celsius_primitive_t p = triangle(32.0f);
    nv_test_dma_active               = 0;
    charged_cycles                   = 0;
    *fragments                       = nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 0), &st, &texels, &p);
    close_chip(d);
    return charged_cycles;
}

/* A draw takes a core clock for each fragment over the pipelines, and a pass more for each graph_tmus_per_pipe textures
   more: the TNT's two pipelines join for a second texture (TwiN-Texel), one pixel a clock; the GeForce2 GTS's four take
   two textures each in one pass. */
static void
test_charge_pipes(void)
{
    static const nv_chip_t tnt_pipes = { .graph_busy = 1, .graph_pipes = 2, .graph_tmus_per_pipe = 1 };
    uint64_t               fragments;
    const uint64_t         tnt_one = charged_for(&tnt_pipes, 1, &fragments);
    const uint64_t         tnt_two = charged_for(&tnt_pipes, 2, &fragments);
    CHECK(tnt_one == (fragments + 1) / 2 && tnt_two == fragments, "TNT: %llu fragments, %llu clocks with one texture, "
                                                                  "%llu with two",
          (unsigned long long) fragments, (unsigned long long) tnt_one, (unsigned long long) tnt_two);
    const uint64_t nv15_one = charged_for(&nv15_pipes, 1, &fragments);
    const uint64_t nv15_two = charged_for(&nv15_pipes, 2, &fragments);
    CHECK(nv15_one == (fragments + 3) / 4 && nv15_two == nv15_one, "GeForce2 GTS: %llu fragments, %llu clocks with one "
                                                                   "texture, %llu with two",
          (unsigned long long) fragments, (unsigned long long) nv15_one,
          (unsigned long long) nv15_two);
}

/* A DMA texture in system memory is read over the bus as draws sample it: a texel a pixel, as many bytes as the
   texture has at most. Of an R5G6B5 texture, the 32-pixel triangle's 512 pixels read 1 KB, the 4-pixel point's 16
   read 32 bytes and the 2-pixel-wide line 10 long reads 40; a 512-byte texture under the triangle reads its 512. A
   texture in VRAM, or one the unit did not fetch, reads none. Before, sampling took no bus time. */
static void
test_texels_over_the_bus(void)
{
    static uint8_t                 bytes[4096];
    static const gfx3d_memory_t    texture = { bytes, sizeof(bytes) }, small = { bytes, 512 };
    const nv10_celsius_primitive_t tri   = triangle(32.0f);
    nv10_celsius_primitive_t       point = triangle(0.0f), line = triangle(0.0f);
    point.kind           = NV10_CELSIUS_POINT;
    point.size[0]        = 4.0f;
    point.vertex[0][0].x = point.vertex[0][0].y = 16.0f;
    line.kind                                   = NV10_CELSIUS_LINE;
    line.size[0]                                = 2.0f;
    line.vertex[0][1].x                         = 6.0f;
    line.vertex[0][1].y                         = 8.0f;
    const struct {
        const nv10_celsius_primitive_t *primitive;
        const gfx3d_memory_t           *memory, *fetched;
        unsigned                        target;
        uint64_t                        bytes;
        const char                     *what;
    } cases[] = {
        { &tri,   &texture, &texture, NV_DMA_TARGET_AGP,  1024, "triangle"                       },
        { &point, &texture, &texture, NV_DMA_TARGET_AGP,  32,   "point"                          },
        { &line,  &texture, &texture, NV_DMA_TARGET_PCI,  40,   "line"                           },
        { &tri,   &small,   &small,   NV_DMA_TARGET_AGP,  512,  "triangle over a small texture"  },
        { &tri,   &texture, &texture, NV_DMA_TARGET_VRAM, 0,    "texture in VRAM"                },
        { &tri,   &texture, &small,   NV_DMA_TARGET_AGP,  0,    "texture the unit did not fetch" },
    };
    const nv_gfx3d_texels_t texels = { 0 };

    nv_test_dma_active = 0;
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv_t         *d = open_chip();
        gfx3d_state_t st;
        target_state(&st);
        st.textures          = 1;
        st.texture[0].format = GFX3D_FMT_RGB565;
        st.texture[0].memory = cases[c].memory;
        nv_gfx3d_texture_from(d, 0, cases[c].fetched, cases[c].target);
        nv_test_bus_transfers = 0;
        nv_test_bus_bytes     = 0;
        nv_gfx3d_celsius(d, nv_gfx3d_celsius_begin(d, 1), &st, &texels, cases[c].primitive);
        CHECK(nv_test_bus_bytes == cases[c].bytes && nv_test_bus_transfers == (cases[c].bytes ? 1u : 0u),
              "%s: %u transfers, %llu bytes", cases[c].what, nv_test_bus_transfers,
              (unsigned long long) nv_test_bus_bytes);
        close_chip(d);
    }
}

int
main(void)
{
    test_backend();
    test_charge_at_once();
    test_batch();
    test_batch_tiled();
    test_reopen();
    test_charge_pipes();
    test_texels_over_the_bus();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
