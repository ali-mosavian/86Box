/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 framebuffer (PFB): VRAM access, tile maps
 *          and the memory controller's registers. Those without behaviour
 *          of their own (debug, timings, DRAM mode registers and
 *          commands) keep what is written, as NVIDIA's resource managers
 *          save and restore them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv.h"

/* Allocates the tile maps of a chip that tiles, each block mapped to itself. */
int
nv_pfb_init(nv_t *d)
{
    if (!d->chip->tiling)
        return 1;
    const unsigned blocks = d->chip->vram_size / NV10_TILE_BLOCK;
    d->fb_map.blocks      = malloc(2 * blocks * sizeof(*d->fb_map.blocks));
    if (!d->fb_map.blocks)
        return 0;
    d->graph_map.blocks = d->fb_map.blocks + blocks;
    for (unsigned block = 0; block < 2 * blocks; block++)
        d->fb_map.blocks[block] = (block % blocks) * NV10_TILE_BLOCK;
    return 1;
}

void
nv_pfb_close(nv_t *d)
{
    free(d->fb_map.blocks);
}

void
nv_pfb_vram_writel(nv_t *d, uint32_t addr, uint32_t value)
{
    for (unsigned lane = 0; lane < 4; lane++)
        nv_pfb_vram_writeb(d, (addr + lane) & d->svga.vram_mask, value >> (lane * 8));
}

unsigned
nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length)
{
    if (!d->graph_map.active)
        return length;
    // A block whose entry swaps its parts is contiguous only within a part (gfx3d.h gfx3d_memory_t).
    const uint32_t swap       = d->graph_map.blocks[*address >> NV10_TILE_BLOCK_SHIFT] & (NV10_TILE_BLOCK - 1);
    const unsigned part       = swap ? swap & -swap : NV10_TILE_BLOCK;
    const unsigned contiguous = part - (*address & (part - 1));
    *address                  = nv10_pfb_map_address(&d->graph_map, *address);
    return MIN(length, contiguous);
}

static uint32_t
nv10_tile_status(const nv10_tile_t *tile)
{
    unsigned pitch = tile->pitch >> 8;
    if (!pitch || (pitch & 1))
        return 0;
    unsigned shift = 0;
    while (!(pitch & 1)) {
        pitch >>= 1;
        shift++;
    }
    if (pitch > 7)
        return 0;
    return (tile->base & NV10_TILE_ENABLE) | (shift << 4) | (pitch >> 1);
}

static uint32_t
nv10_pfb_tile_read(const nv10_tile_t *tiles, unsigned offset)
{
    const nv10_tile_t *tile = &tiles[offset >> 4];
    switch (offset & 15) {
        case 0:
            return tile->base;
        case 4:
            return tile->limit;
        case 8:
            return tile->pitch;
        default:
            return nv10_tile_status(tile);
    }
}

static int
nv10_pfb_tile_write(nv10_tile_t *tiles, unsigned offset, uint32_t value)
{
    nv10_tile_t *tile = &tiles[offset >> 4];
    uint32_t    *field;
    switch (offset & 15) {
        case 0:
            field = &tile->base;
            value &= NV10_TILE_ENABLE | NV10_TILE_ADDRESS;
            break;
        case 4:
            field = &tile->limit;
            value &= NV10_TILE_ADDRESS;
            break;
        case 8:
            field = &tile->pitch;
            value &= 0xff00u;
            break;
        default:
            return 0;
    }
    if (value == *field)
        return 0;
    *field = value;
    return 1;
}

/* Every block of a tile map to itself. */
static void
nv10_untile_map(const nv_t *d, nv10_tile_map_t *map)
{
    for (uint32_t addr = 0; addr <= d->svga.vram_mask; addr += NV10_TILE_BLOCK)
        map->blocks[addr / NV10_TILE_BLOCK] = addr;
    map->active = 0;
}

static void
nv10_update_tile_map(const nv_t *d, const nv10_tile_t *tiles, nv10_tile_map_t *map)
{
    // Blocks outside every tile region map to themselves.
    nv10_untile_map(d, map);
    // CFG0 selects the partition width and the number of column bits.
    const unsigned config         = d->fb_config[0];
    const unsigned partition      = (config >> 4) & 3;
    const unsigned partition_bits = partition == 2 ? 0 : partition + 1;
    const unsigned bank_shift     = 2 + partition_bits + MIN((config >> 24) & 15, 9);
    if (partition == 3 || bank_shift < 8)
        return;

    const unsigned row_bits  = bank_shift - 8;
    const uint32_t vram_mask = d->svga.vram_mask;
    // envytools nvhw/tile.c, checked on hardware: chips after NV10 swap the 16-byte halves of each 32-byte unit of
    // the blocks whose region offset has bit 8 set when 2 + partition bits + TYPE (CFG0 bit 0, DDR) exceeds 4, that
    // is on 128-bit DDR memory. The swap rides in the entry's low bits, as gfx3d's paged memory takes it.
    const uint32_t swap = d->chip->tile_ddr_swap && 2 + partition_bits + (config & 1) > 4 ? NV10_TILE_DDR_SWAP : 0;
    for (unsigned i = NV10_TILE_COUNT; i > 0; i--) {
        const nv10_tile_t *tile   = &tiles[i - 1];
        const uint32_t     status = nv10_tile_status(tile);
        const uint32_t     base   = tile->base & NV10_TILE_ADDRESS;
        if (!(status & NV10_TILE_ENABLE) || base > tile->limit || base > vram_mask)
            continue;
        map->active = 1;

        const uint32_t limit       = MIN(tile->limit | 0x3fff, vram_mask);
        const unsigned pitch_shift = ((status >> 4) & 7) + 8;
        // NV10 arranges each bank as 256-byte rows and swaps adjacent
        // banks on alternating groups of rows.
        for (uint32_t addr = base; addr <= limit; addr += NV10_TILE_BLOCK) {
            const uint32_t offset               = addr - base;
            const uint32_t row                  = (offset / tile->pitch) >> row_bits;
            const uint32_t column               = (offset % tile->pitch) >> 8;
            const uint32_t bank                 = (row * (tile->pitch >> 8) + column) ^ (row & 1);
            const uint32_t bank_row             = (offset >> pitch_shift) & ((1u << row_bits) - 1);
            map->blocks[addr / NV10_TILE_BLOCK] = ((base + ((bank << bank_shift) | (bank_row << 8))) & vram_mask) | ((offset & NV10_TILE_BLOCK) ? swap : 0);
        }
    }
}

static void
nv10_update_fb_map(nv_t *d)
{
    const int was_active = d->fb_map.active;
    nv10_update_tile_map(d, d->fb_tile, &d->fb_map);
    if (was_active != d->fb_map.active)
        nv_vga_recalctimings(d);
    if (was_active || d->fb_map.active)
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}

/* PCIRST#: no tile region, the refresh control and the PRAMIN write protection at 0. */
void
nv_pfb_reset(nv_t *d)
{
    memset(d->fb_tile, 0, sizeof(d->fb_tile));
    d->fb_config[1] = 0;
    d->fb_refctrl   = 0;
    d->fb_wr_prot   = 0;
    if (d->fb_map.blocks)
        nv10_update_fb_map(d);
}

static void
nv10_pfb_update_graph_map(nv_t *d)
{
    nv_gfx3d_tiling_changing(d);
    nv10_tile_map_t *map = &d->graph_map;
    nv10_update_tile_map(d, d->graph.tile, map);
    nv_gfx3d_tiling_changed(d);
    if (!map->active)
        return;

    // Separate raster bands can run in parallel only when no blocks alias.
    const uint32_t size = d->svga.vram_mask + 1;
    uint8_t       *seen = calloc(size / NV10_TILE_BLOCK, 1);
    map->aliases        = 1;
    if (!seen)
        return;
    map->aliases = 0;
    for (uint32_t block = 0; block < size / NV10_TILE_BLOCK; ++block) {
        const uint32_t mapped = map->blocks[block] / NV10_TILE_BLOCK;
        if (seen[mapped]) {
            map->aliases = 1;
            break;
        }
        seen[mapped] = 1;
    }
    free(seen);
}

/* PGRAPH's copy of the tile regions, which maps PGRAPH's own accesses. */
uint32_t
nv10_pfb_graph_tile_read(nv_t *d, uint32_t addr, int completes)
{
    return nv10_pfb_tile_read(d->graph.tile, addr - NV10_PGRAPH_TILE_BASE);
}

void
nv10_pfb_graph_tile_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (nv10_pfb_tile_write(d->graph.tile, addr - NV10_PGRAPH_TILE_BASE, value))
        nv10_pfb_update_graph_map(d);
}

/* Whether two 256-byte blocks of PGRAPH addresses reach the same VRAM block. */
int
nv10_pfb_graph_aliased(const nv_t *d)
{
    return d->graph_map.aliases;
}

/* Whether the aperture, and so scanout, goes through the tile map. */
int
nv10_pfb_aperture_tiled(const nv_t *d)
{
    return d->fb_map.active;
}

/* Whether PGRAPH draws through the same tile map that scanout reads. */
int
nv10_pfb_graph_map_matches(const nv_t *d)
{
    return d->fb_map.active == d->graph_map.active && (!d->fb_map.active || !memcmp(d->fb_tile, d->graph.tile, sizeof(d->fb_tile)));
}

/* PGRAPH's tile regions are gone: its blocks map to themselves. */
void
nv10_pfb_clear_graph_map(nv_t *d)
{
    if (!d->graph_map.blocks)
        return;
    nv_gfx3d_tiling_changing(d);
    nv10_untile_map(d, &d->graph_map);
    nv_gfx3d_tiling_changed(d);
}

uint32_t
nv_pfb_read(nv_t *d, uint32_t addr, int completes)
{
    const unsigned tile_offset = addr - NV10_PFB_TILE_BASE;
    if (d->chip->tiling && tile_offset < NV10_TILE_COUNT * 16)
        return nv10_pfb_tile_read(d->fb_tile, tile_offset);
    switch (addr) {
        case NV3_PFB_BOOT_0:
            return d->fb_boot;
        case NV3_PFB_CONFIG_0:
            return d->fb_config[0];
        case NV3_PFB_CONFIG_1:
            return d->fb_config[1];
        case NV10_PFB_CSTATUS:
            if (d->chip->pfb_cstatus)
                return d->chip->vram_size;
            break;
        case NV10_PFB_REFCTRL:
            if (d->chip->pfb_refctrl)
                return d->fb_refctrl;
            break;
        case NV10_PFB_PRAMIN_WR_PROT:
            if (d->chip->pfb_wr_prot)
                return d->fb_wr_prot;
            break;
        default:
            break;
    }
    // envytools nv3_pfb.xml: NV4's and NV5's scramble table is write-only.
    if (d->chip->pfb_scramble && addr - NV4_PFB_SCRAMBLE < 0x20)
        return 0;
    return d->pfb[(addr & 0xfff) >> 2];
}

void
nv_pfb_write(nv_t *d, uint32_t addr, uint32_t value)
{
    const unsigned tile_offset = addr - NV10_PFB_TILE_BASE;
    if (d->chip->tiling && tile_offset < NV10_TILE_COUNT * 16) {
        if (nv10_pfb_tile_write(d->fb_tile, tile_offset, value))
            nv10_update_fb_map(d);
        return;
    }
    switch (addr) {
        case NV3_PFB_BOOT_0:
            if (d->chip->pfb_boot_writable)
                d->fb_boot = value;
            break;
        case NV3_PFB_CONFIG_0:
            if (d->fb_config[0] != value) {
                d->fb_config[0] = value;
                if (d->chip->tiling) {
                    nv10_update_fb_map(d);
                    nv10_pfb_update_graph_map(d);
                }
            }
            break;
        case NV3_PFB_CONFIG_1:
            d->fb_config[1] = value;
            break;
        case NV10_PFB_CSTATUS:
            if (!d->chip->pfb_cstatus)
                d->pfb[(addr & 0xfff) >> 2] = value;
            break;
        case NV10_PFB_REFCTRL:
            if (d->chip->pfb_refctrl)
                d->fb_refctrl = value & NV10_PFB_AUTO_REFRESH;
            else
                d->pfb[(addr & 0xfff) >> 2] = value;
            break;
        case NV10_PFB_PRAMIN_WR_PROT:
            if (d->chip->pfb_wr_prot)
                d->fb_wr_prot = value & (NV10_PFB_WR_PROT_MASK | NV10_PFB_WR_PROT_ENABLE);
            else
                d->pfb[(addr & 0xfff) >> 2] = value;
            break;
        default:
            d->pfb[(addr & 0xfff) >> 2] = value;
            break;
    }
}

const nv_register_block_t nv_pfb_registers = { 0x100000, 0x100fff, nv_pfb_read, nv_pfb_write };
