/*
 * 86Box NVIDIA NV4 to NV15 2D pixel helpers: color, pattern, key and ROP.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

uint32_t
nv_pixel_rgb565_to_rgb888(uint16_t color)
{
    const unsigned red = color >> 11;
    const unsigned green = (color >> 5) & 63;
    const unsigned blue = color & 31;
    return ((red << 3) | (red >> 2)) << 16 |
           ((green << 2) | (green >> 4)) << 8 |
           (blue << 3) | (blue >> 2);
}

uint16_t
nv_pixel_rgb888_to_rgb565(uint32_t color)
{
    return ((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x001f);
}

uint32_t
nv_pixel_pattern(const nv_graph_t *graph, unsigned x, unsigned y, unsigned bytes)
{
    unsigned bit = ((y & 7) << 3) | (x & 7);
    if ((graph->pattern_config & 3) == 1)
        bit = x & 63;
    else if ((graph->pattern_config & 3) == 2)
        bit = y & 63;
    if (graph->pattern_config & 0x10) {
        const uint32_t color = graph->color_pattern[bit];
        return bytes == 2 ? nv_pixel_rgb888_to_rgb565(color) : color;
    }
    return graph->pattern_color[(graph->pattern_bitmap[bit >> 5] >> (bit & 31)) & 1];
}

static uint32_t
nv4_rop2(unsigned rop, uint32_t source, uint32_t destination)
{
    return ((rop & 1) ? ~source & ~destination : 0) |
           ((rop & 2) ? ~source &  destination : 0) |
           ((rop & 4) ?  source & ~destination : 0) |
           ((rop & 8) ?  source &  destination : 0);
}

static int
nv4_graph_linear_pixel_address(const nv_t *d, int x, int y, unsigned bytes, uint32_t *address)
{
    const nv_graph_t *graph = &d->graph;
    const unsigned pitch = graph->surface_pitch[0];
    if (x < 0 || y < 0 || x >= (int) (pitch / bytes))
        return 0;
    const uint64_t offset = graph->surface_offset[0] + (uint64_t) y * pitch + x * bytes;
    const uint64_t base = graph->surface_base[0] + offset;
    if (offset + bytes - 1 > graph->surface_limit[0] || base + bytes - 1 > d->svga.vram_mask)
        return 0;
    *address = base;
    return 1;
}

uint32_t
nv_pixel_read(nv_t *d, uint32_t address, unsigned bytes)
{
    uint32_t value = 0;
    for (unsigned lane = 0; lane < bytes; lane++)
        value |= (uint32_t) nv_pfb_graph_readb(d, address + lane) << (lane * 8);
    return value;
}

void
nv_pixel_write(nv_t *d, uint32_t address, unsigned bytes, uint32_t value)
{
    for (unsigned lane = 0; lane < bytes; lane++)
        nv_pfb_graph_writeb(d, address + lane, value >> (lane * 8));
}

uint32_t
nv_pixel_rop(nv_t *d, int x, int y, unsigned bytes, uint32_t source, uint32_t destination, unsigned rop)
{
    uint32_t value = nv4_rop2(rop, source, destination);
    if ((rop >> 4) != (rop & 0xf)) {
        const uint32_t pattern = nv_pixel_pattern(&d->graph, x, y, bytes);
        value ^= (value ^ nv4_rop2(rop >> 4, source, destination)) & pattern;
    }
    return value;
}

void
nv_pixel_write_rop(nv_t *d, int x, int y, unsigned bytes, uint32_t source, unsigned rop)
{
    uint32_t address;
    if (!nv4_graph_linear_pixel_address(d, x, y, bytes, &address))
        return;
    uint32_t value = source;
    if (rop != 0xcc)
        value = nv_pixel_rop(d, x, y, bytes, source, nv_pixel_read(d, address, bytes), rop);
    nv_pixel_write(d, address, bytes, value);
}

static uint32_t
nv10_graph_premultiplied_pixel(uint32_t source, uint32_t factor, uint32_t destination, int blend)
{
    const unsigned alpha = ((source >> 24) * (factor >> 24) + 127) / 255;
    uint32_t result = 0;
    for (unsigned lane = 0; lane < 32; lane += 8) {
        unsigned value = (((source >> lane) & 255) * ((factor >> lane) & 255) + 127) / 255;
        if (blend)
            value += (((destination >> lane) & 255) * (255 - alpha) + 127) / 255;
        result |= (uint32_t) MIN(value, 255u) << lane;
    }
    return result;
}

void
nv_pixel_write_image(nv_t *d, uint32_t context_a, int x, int y, uint32_t color, unsigned rop)
{
    nv_graph_t *graph = &d->graph;
    if ((context_a & 0x2000) &&
        (x < (int16_t) graph->clip_min[0] || y < (int16_t) graph->clip_min[1] ||
         (int32_t) (graph->clip_max[0] << 14) >> 14 <= x ||
         (int32_t) (graph->clip_max[1] << 14) >> 14 <= y))
        return;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned format = graph->surface_format & 0xf;
    const unsigned bytes = format == 1 ? 1 : format == 5 ? 2 : 4;
    uint32_t address;
    if (!nv4_graph_linear_pixel_address(d, x, y, bytes, &address))
        return;
    const uint32_t rgb = bytes == 2 ? nv_pixel_rgb888_to_rgb565(color) : color;
    if (context_a & 0x1000) {
        uint16_t key;
        if (bytes == 2 ? nv_pixel_color_key(graph, &key) && rgb == key :
                         (graph->chroma >> 24) && !((color ^ graph->chroma) & (bytes == 1 ? 0xff : 0xffffff)))
            return;
    }
    uint32_t result = rgb;
    if (operation >= 4) {
        const unsigned blend = operation == 5;
        const uint32_t dest = blend ? nv_pixel_read(d, address, bytes) : 0;
        const uint32_t old = bytes == 2 ? nv_pixel_rgb565_to_rgb888(dest) | 0xff000000u : dest;
        result = nv10_graph_premultiplied_pixel(color, graph->beta4, old, blend);
        if (bytes == 2)
            result = nv_pixel_rgb888_to_rgb565(result);
    } else if (rop != 0xcc) {
        result = nv_pixel_rop(d, x, y, bytes, rgb, nv_pixel_read(d, address, bytes), rop);
    }
    nv_pixel_write(d, address, bytes, result);
}

int
nv_pixel_color_key(const nv_graph_t *graph, uint16_t *key)
{
    const uint32_t color = graph->chroma;
    switch ((graph->context_format >> 24) & 0x3f) {
        case 0x8:
            // Expand the five-bit green channel when converting A1RGB555 to RGB565.
            *key = ((color & 0x7fe0) << 1) | ((color >> 4) & 0x20) | (color & 0x1f);
            return !!(color & 0x8000);
        case 0xb:
            *key = color;
            return !!(color >> 24);
        default:
            *key = nv_pixel_rgb888_to_rgb565(color);
            return !!(color >> 24);
    }
}
