/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NV10 and NV15 PGRAPH tile map: what PGRAPH draws
 *          lands where the map puts it, and where the map no longer
 *          does once it is gone.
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

#define VRAM_SIZE (1u << 20)

static int       failures;
static uint8_t   vram[VRAM_SIZE];
static uint8_t   changed[VRAM_SIZE >> 12];
static monitor_t monitor;
static nv_t      nv;

static const nv_chip_t chip      = { .vram_size = VRAM_SIZE, .tiling = 1 };
static const nv_chip_t chip_nv15 = { .vram_size = VRAM_SIZE, .tiling = 1, .tile_ddr_swap = 1 };

void
nv_vga_recalctimings(nv_t *d)
{
    (void) d;
}

void
nv10_pgraph_charge_each(nv_t *d, uint64_t core_cycles, uint64_t bytes, uint64_t count)
{
    (void) d;
    (void) core_cycles;
    (void) bytes;
    (void) count;
}

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    (void) d;
    (void) core_cycles;
    (void) bytes;
}

int
nv_dma_load(nv_t *d, unsigned instance, nv_dma_t *dma)
{
    (void) d;
    (void) instance;
    (void) dma;
    return 0;
}

unsigned
nv_dma_span(nv_t *d, const nv_dma_t *dma, uint64_t offset, int write, uint32_t *address)
{
    (void) d;
    (void) dma;
    (void) offset;
    (void) write;
    (void) address;
    return 0;
}

int
nv_dma_read(nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size)
{
    (void) d;
    (void) dma;
    (void) offset;
    (void) dest;
    (void) size;
    return 0;
}

void
nv_dma_bus_read(const nv_t *d, uint32_t address, uint8_t *dest, unsigned length)
{
    (void) d;
    (void) address;
    (void) dest;
    (void) length;
}

void
nv_dma_bus_write(const nv_t *d, uint32_t address, const uint8_t *src, unsigned length)
{
    (void) d;
    (void) address;
    (void) src;
    (void) length;
}

/* A device of `model` whose PGRAPH tile region 0 covers the first 16 KB of VRAM, rows of 512 bytes, with CFG0
   `config`. */
static void
tile_first_rows(const nv_chip_t *model, uint32_t config)
{
    memset(&nv, 0, sizeof(nv));
    memset(vram, 0, sizeof(vram));
    nv.chip             = model;
    nv.svga.vram        = vram;
    nv.svga.vram_mask   = VRAM_SIZE - 1;
    nv.svga.changedvram = changed;
    nv.svga.monitor     = &monitor;
    if (!nv_pfb_init(&nv)) {
        fprintf(stderr, "out of memory\n");
        exit(EXIT_FAILURE);
    }
    nv_gfx3d_init(&nv);
    nv_pfb_write(&nv, 0x100200, config);
    nv10_pfb_graph_tile_write(&nv, NV10_PGRAPH_TILE_BASE + 4, 0);
    nv10_pfb_graph_tile_write(&nv, NV10_PGRAPH_TILE_BASE + 8, 0x200);
    nv10_pfb_graph_tile_write(&nv, NV10_PGRAPH_TILE_BASE, NV10_TILE_ENABLE);
}

static void
untile(void)
{
    nv_gfx3d_close(&nv);
    nv_pfb_close(&nv);
}

/* Fills the first `bytes` bytes PGRAPH addresses with `value`. */
static void
fill_first_bytes(unsigned bytes, uint8_t value)
{
    const nv_2d_fill_t fill = {
        .surface = { .pitch = bytes, .limit = 0xffffffff, .bytes = 1 },
        .color   = value,
        .combine = { .mode = NV_2D_ROP, .rop = 0xcc },
    };

    CHECK(nv_2d_fill(&nv, &fill, (nv_2d_rect_t) { 0, 0, (int) bytes, 1 }), "the fill is refused");
}

/* PGRAPH draws through its tile map: the first rows go where the map puts them. */
static void
test_tiled_fill(void)
{
    tile_first_rows(&chip, 9u << 24); /* one partition bit and nine column bits: 4 KB banks */
    CHECK(nv.graph_map.active, "the tile map is off");
    CHECK(nv.graph_map.blocks[1] != NV10_TILE_BLOCK, "block 1 maps to itself");
    fill_first_bytes(2 * NV10_TILE_BLOCK, 0x5a);
    for (unsigned block = 0; block < 2; block++) {
        const uint32_t physical = nv.graph_map.blocks[block];

        CHECK(vram[physical] == 0x5a && vram[physical + NV10_TILE_BLOCK - 1] == 0x5a,
              "block %u is not filled at %05x", block, physical);
    }
    untile();
}

/* A PGRAPH reset drops its tile map: what PGRAPH draws next lands at its addresses. */
static void
test_cleared_map_fill(void)
{
    tile_first_rows(&chip, 9u << 24); /* one partition bit and nine column bits: 4 KB banks */
    nv10_pfb_clear_graph_map(&nv);
    CHECK(!nv.graph_map.active, "the tile map is still on");
    fill_first_bytes(2 * NV10_TILE_BLOCK, 0xa5);
    for (unsigned i = 0; i < VRAM_SIZE; i++)
        if (vram[i] != ((i < 2 * NV10_TILE_BLOCK) ? 0xa5 : 0)) {
            CHECK(0, "VRAM byte %05x is %02x", i, vram[i]);
            break;
        }
    untile();
}

/* NV15's 128-bit DDR memory swaps the 16-byte halves of each 32-byte unit in the tile blocks whose region offset has
   bit 8 set (envytools nvhw/tile.c, checked on hardware by hwtest nv10_tile.cc); NV10, and SDR memory, do not. A
   fill of the first 16 bytes of block 1 lands 16 bytes into its VRAM block where the swap applies. */
static void
test_ddr_swap(void)
{
    static const struct {
        const nv_chip_t *chip;
        uint32_t         config;
        int              swapped;
    } cases[] = {
        { &chip_nv15, 9u << 24 | 0x11, 1 }, /* 128-bit DDR */
        { &chip_nv15, 9u << 24 | 0x10, 0 }, /* 128-bit SDR */
        { &chip_nv15, 9u << 24 | 0x01, 0 }, /* 64-bit DDR */
        { &chip,      9u << 24 | 0x11, 0 }, /* NV10 */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        tile_first_rows(cases[i].chip, cases[i].config);
        const nv_2d_fill_t fill = {
            .surface = { .pitch = 2 * NV10_TILE_BLOCK, .limit = 0xffffffff, .bytes = 1 },
            .color   = 0x5a,
            .combine = { .mode = NV_2D_ROP, .rop = 0xcc },
        };
        CHECK(nv_2d_fill(&nv, &fill, (nv_2d_rect_t) { NV10_TILE_BLOCK, 0, NV10_TILE_BLOCK + 16, 1 }),
              "case %u: the fill is refused", i);
        const uint32_t block = nv.graph_map.blocks[1] & ~(NV10_TILE_BLOCK - 1);
        const uint32_t at = block + (cases[i].swapped ? 16 : 0), clear = block + (cases[i].swapped ? 0 : 16);
        CHECK(vram[at] == 0x5a && vram[at + 15] == 0x5a && !vram[clear] && !vram[clear + 15],
              "case %u: the fill is not at +%x of block %05x", i, at - block, block);
        const uint32_t byte = nv10_pfb_map_address(&nv.graph_map, NV10_TILE_BLOCK + 0x25);
        CHECK(byte == block + (cases[i].swapped ? 0x35 : 0x25), "case %u: PGRAPH byte 125h maps to %05x", i, byte);
        CHECK(nv10_pfb_map_address(&nv.graph_map, 0x15) == (nv.graph_map.blocks[0] | 0x15),
              "case %u: block 0 is swapped", i);
        untile();
    }
}

int
main(void)
{
    test_tiled_fill();
    test_cleared_map_fill();
    test_ddr_swap();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
