/*
 * 86Box NVIDIA NV4 to NV15 framebuffer (PFB): VRAM access and tile maps.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv.h"

static uint32_t
nv10_map_address(const nv10_tile_map_t *map, uint32_t addr)
{
    if (!map->active)
        return addr;
    return map->blocks[addr / NV10_TILE_BLOCK] | (addr & (NV10_TILE_BLOCK - 1));
}

void
nv_pfb_vram_writeb(nv_t *d, uint32_t addr, uint8_t value)
{
    d->svga.vram[addr] = value;
    d->svga.changedvram[addr >> 12] = d->svga.monitor->mon_changeframecount;
}

void
nv_pfb_vram_writel(nv_t *d, uint32_t addr, uint32_t value)
{
    for (unsigned lane = 0; lane < 4; lane++)
        nv_pfb_vram_writeb(d, (addr + lane) & d->svga.vram_mask, value >> (lane * 8));
}

uint32_t
nv_pfb_vram_readl(const nv_t *d, uint32_t addr)
{
    const uint8_t *bytes = &d->svga.vram[addr];
    return bytes[0] | ((uint32_t) bytes[1] << 8) |
           ((uint32_t) bytes[2] << 16) | ((uint32_t) bytes[3] << 24);
}

unsigned
nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length)
{
    if (!d->graph_map.active)
        return length;
    const unsigned contiguous = NV10_TILE_BLOCK - (*address & (NV10_TILE_BLOCK - 1));
    *address = nv10_map_address(&d->graph_map, *address);
    return MIN(length, contiguous);
}

uint8_t
nv_pfb_graph_readb(const nv_t *d, uint32_t address)
{
    return d->svga.vram[nv10_map_address(&d->graph_map, address)];
}

void
nv_pfb_graph_writeb(nv_t *d, uint32_t address, uint8_t value)
{
    nv_pfb_vram_writeb(d, nv10_map_address(&d->graph_map, address), value);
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

uint32_t
nv10_pfb_tile_read(const nv10_tile_t *tiles, unsigned offset)
{
    const nv10_tile_t *tile = &tiles[offset >> 4];
    switch (offset & 15) {
        case 0: return tile->base;
        case 4: return tile->limit;
        case 8: return tile->pitch;
        default: return nv10_tile_status(tile);
    }
}

int
nv10_pfb_tile_write(nv10_tile_t *tiles, unsigned offset, uint32_t value)
{
    nv10_tile_t *tile = &tiles[offset >> 4];
    uint32_t *field;
    switch (offset & 15) {
        case 0: field = &tile->base; value &= NV10_TILE_ENABLE | NV10_TILE_ADDRESS; break;
        case 4: field = &tile->limit; value &= NV10_TILE_ADDRESS; break;
        case 8: field = &tile->pitch; value &= 0xff00u; break;
        default: return 0;
    }
    if (value == *field)
        return 0;
    *field = value;
    return 1;
}

static void
nv10_update_tile_map(const nv_t *d, const nv10_tile_t *tiles, nv10_tile_map_t *map)
{
    map->active = 0;
    // CFG0 selects the partition width and the number of column bits.
    const unsigned config = d->fb_config[0];
    const unsigned partition = (config >> 4) & 3;
    const unsigned partition_bits = partition == 2 ? 0 : partition + 1;
    const unsigned bank_shift = 2 + partition_bits + MIN((config >> 24) & 15, 9);
    if (partition == 3 || bank_shift < 8)
        return;

    const unsigned row_bits = bank_shift - 8;
    const uint32_t vram_mask = d->svga.vram_mask;
    for (unsigned i = NV10_TILE_COUNT; i > 0; i--) {
        const nv10_tile_t *tile = &tiles[i - 1];
        const uint32_t status = nv10_tile_status(tile);
        const uint32_t base = tile->base & NV10_TILE_ADDRESS;
        if (!(status & NV10_TILE_ENABLE) || base > tile->limit || base > vram_mask)
            continue;
        if (!map->active) {
            for (uint32_t addr = 0; addr <= vram_mask; addr += NV10_TILE_BLOCK)
                map->blocks[addr / NV10_TILE_BLOCK] = addr;
            map->active = 1;
        }

        const uint32_t limit = MIN(tile->limit | 0x3fff, vram_mask);
        const unsigned pitch_shift = ((status >> 4) & 7) + 8;
        // NV10 arranges each bank as 256-byte rows and swaps adjacent
        // banks on alternating groups of rows.
        for (uint32_t addr = base; addr <= limit; addr += NV10_TILE_BLOCK) {
            const uint32_t offset = addr - base;
            const uint32_t row = (offset / tile->pitch) >> row_bits;
            const uint32_t column = (offset % tile->pitch) >> 8;
            const uint32_t bank = (row * (tile->pitch >> 8) + column) ^ (row & 1);
            const uint32_t bank_row = (offset >> pitch_shift) & ((1u << row_bits) - 1);
            map->blocks[addr / NV10_TILE_BLOCK] = (base + ((bank << bank_shift) | (bank_row << 8))) & vram_mask;
        }
    }
}

uint32_t
nv_pfb_aperture_address(const nv_t *d, uint32_t address)
{
    return nv10_map_address(&d->fb_map, address & d->svga.vram_mask);
}

static void
nv10_update_fb_map(nv_t *d)
{
    const int was_active = d->fb_map.active;
    nv10_update_tile_map(d, d->fb_tile, &d->fb_map);
    if (was_active != d->fb_map.active)
        svga_recalctimings(&d->svga);
    if (was_active || d->fb_map.active)
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}

void
nv10_pfb_update_graph_map(nv_t *d)
{
    nv10_raster_gpu_reset(d->raster_gpu);
    nv10_tile_map_t *map = &d->graph_map;
    nv10_update_tile_map(d, d->graph.tile, map);
    if (!map->active)
        return;

    // Separate raster bands can run in parallel only when no blocks alias.
    const uint32_t size = d->svga.vram_mask + 1;
    uint8_t *seen = calloc(size / NV10_TILE_BLOCK, 1);
    map->aliases = 1;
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

uint32_t
nv_pfb_read(const nv_t *d, uint32_t addr)
{
    const unsigned tile_offset = addr - NV10_PFB_TILE_BASE;
    if (d->board->chipset >= 0x10 && tile_offset < NV10_TILE_COUNT * 16)
        return nv10_pfb_tile_read(d->fb_tile, tile_offset);
    switch (addr) {
        case 0x100000: return d->board->pfb_boot;
        case 0x100200: return d->fb_config[0];
        case 0x100204: return d->fb_config[1];
        case 0x10020c: return d->board->chipset >= 0x10 ? d->board->vram_size : 0;
        case NV10_PFB_REFCTRL: return d->fb_refctrl;
        default: return 0;
    }
}

void
nv_pfb_write(nv_t *d, uint32_t addr, uint32_t value)
{
    const unsigned tile_offset = addr - NV10_PFB_TILE_BASE;
    if (d->board->chipset >= 0x10 && tile_offset < NV10_TILE_COUNT * 16) {
        if (nv10_pfb_tile_write(d->fb_tile, tile_offset, value))
            nv10_update_fb_map(d);
        return;
    }
    switch (addr) {
        case 0x100200:
            if (d->fb_config[0] != value) {
                d->fb_config[0] = value;
                if (d->board->chipset >= 0x10) {
                    nv10_update_fb_map(d);
                    nv10_pfb_update_graph_map(d);
                }
            }
            break;
        case 0x100204: d->fb_config[1] = value; break;
        case NV10_PFB_REFCTRL:
            if (d->board->chipset >= 0x10)
                d->fb_refctrl = value & NV10_PFB_AUTO_REFRESH;
            break;
        default: break;
    }
}
