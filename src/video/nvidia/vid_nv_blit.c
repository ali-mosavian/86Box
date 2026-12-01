/*
 * 86Box NVIDIA NV4 to NV15 image blit (classes 5Fh and 9Fh).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vid_nv.h"

static int
nv_blit_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x300 || method == 0x304) {
        graph->blit_position[method == 0x300 ? 1 : 0] = data;
        return 1;
    }
    if (method != 0x308)
        return 0;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const unsigned formats = graph->surface_format & 0xff;
    const int wide = d->chip->graph_2d_formats;
    const unsigned bytes_per_pixel = wide && formats == 0x11 ? 1 :
                                     wide && (formats == 0x77 || formats == 0xcc || formats == 0xdd) ? 4 : 2;
    uint16_t key565 = 0;
    const int keyed = (context_a & 0x1000) && (bytes_per_pixel == 2 ?
                      nv_pixel_color_key(graph, &key565) : !!(graph->chroma >> 24));
    if (!(context_a & nv_surface_2d_bound_mask(d)) || (context_a & 0x4000) ||
        (operation != 0 && operation != 1 && operation != 3) ||
        (!d->chip->graph_2d_rop3 && (rop >> 4) != (rop & 0xf)) ||
        (formats != 0x55 && bytes_per_pixel == 2 && !(formats == 0x66 && rop == 0xcc && !keyed)) ||
        (graph->context_valid & 0x303) != 0x303)
        return 0;

    int coords[2][2], lengths[2];
    for (unsigned axis = 0; axis < 2; axis++) {
        int first = 0;
        int end = (uint16_t) (data >> (axis * 16));
        for (unsigned surface = 0; surface < 2; surface++) {
            const int coord = (int16_t) (graph->blit_position[surface] >> (axis * 16));
            coords[surface][axis] = coord;
            if (coord < -first)
                first = -coord;
            if (axis == 0) {
                const int available = (int) (graph->surface_pitch[surface] / bytes_per_pixel) - coord;
                if (available < end)
                    end = available;
            }
        }
        if (context_a & 0x2000) {
            const int minimum = (int16_t) graph->clip_min[axis] - coords[0][axis];
            const int maximum = ((int32_t) (graph->clip_max[axis] << 14) >> 14) - coords[0][axis];
            if (minimum > first)
                first = minimum;
            if (maximum < end)
                end = maximum;
        }
        if (first >= end)
            return 1;
        lengths[axis] = end - first;
        coords[0][axis] += first;
        coords[1][axis] += first;
    }

    const uint32_t bytes = lengths[0] * bytes_per_pixel;
    uint32_t address[2], last[2];
    for (unsigned surface = 0; surface < 2; surface++) {
        const unsigned pitch = graph->surface_pitch[surface];
        const uint64_t offset = graph->surface_offset[surface] +
                                (uint64_t) coords[surface][1] * pitch + coords[surface][0] * bytes_per_pixel;
        const uint64_t limit = offset + (uint64_t) (lengths[1] - 1) * pitch + bytes - 1;
        if (limit > graph->surface_limit[surface] || limit + graph->surface_base[surface] > d->svga.vram_mask)
            return 0;
        address[surface] = graph->surface_base[surface] + offset;
        last[surface] = graph->surface_base[surface] + limit;
    }
    if (d->raster_gpu_defer && rop == 0xcc && formats == 0x55 && !keyed &&
        nv10_raster_gpu_copy(d->raster_gpu, address[1], address[0], graph->surface_pitch[1],
                            graph->surface_pitch[0], lengths[0], lengths[1])) {
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
        return 1;
    }
    if (d->raster_gpu_defer) {
        for (unsigned surface = 0; surface < 2; ++surface)
            nv10_raster_gpu_synchronize(d->raster_gpu, address[surface], last[surface] - address[surface] + 1);
    }
    const int overlap = address[0] <= last[1] && address[1] <= last[0];
    if (overlap && graph->surface_pitch[0] != graph->surface_pitch[1])
        return 0;
    const int backwards = overlap && address[0] > address[1];
    uint8_t *tiled_row = NULL;
    if (d->graph_map.active && rop == 0xcc && !keyed) {
        tiled_row = malloc(bytes);
        if (!tiled_row)
            return 0;
    }
    for (int i = 0; i < lengths[1]; i++) {
        const int row = backwards ? lengths[1] - 1 - i : i;
        const uint32_t out = address[0] + row * graph->surface_pitch[0];
        const uint32_t in = address[1] + row * graph->surface_pitch[1];
        uint8_t *pixels = d->svga.vram;
        if (tiled_row) {
            for (unsigned x = 0; x < bytes;) {
                uint32_t src = in + x;
                const unsigned length = nv_pfb_graph_span(d, &src, bytes - x);
                memcpy(tiled_row + x, pixels + src, length);
                x += length;
            }
            for (unsigned x = 0; x < bytes;) {
                uint32_t dst = out + x;
                const unsigned length = nv_pfb_graph_span(d, &dst, bytes - x);
                memcpy(pixels + dst, tiled_row + x, length);
                d->svga.changedvram[dst >> 12] = d->svga.monitor->mon_changeframecount;
                x += length;
            }
        } else if (rop == 0xcc && !keyed) {
            memmove(&pixels[out], &pixels[in], bytes);
        } else {
            for (uint32_t x = 0; x < bytes; x += bytes_per_pixel) {
                const uint32_t shift = backwards ? bytes - bytes_per_pixel - x : x;
                const uint32_t src = in + shift;
                const uint32_t dst = out + shift;
                const uint32_t a = nv_pixel_read(d, src, bytes_per_pixel);
                if (keyed && (bytes_per_pixel == 2 ? a == key565 :
                             !((a ^ graph->chroma) & (bytes_per_pixel == 1 ? 0xff : 0xffffff))))
                    continue;
                const uint32_t b = nv_pixel_read(d, dst, bytes_per_pixel);
                const uint32_t color = nv_pixel_rop(d, coords[0][0] + shift / bytes_per_pixel,
                                                    coords[0][1] + row, bytes_per_pixel, a, b, rop);
                nv_pixel_write(d, dst, bytes_per_pixel, color);
            }
        }
        for (uint32_t page = out >> 12; page <= ((out + bytes - 1) >> 12); page++)
            d->svga.changedvram[page] = d->svga.monitor->mon_changeframecount;
    }
    free(tiled_row);
    if (d->raster_gpu_defer)
        nv10_raster_gpu_written(d->raster_gpu, address[0], last[0] - address[0] + 1);
    return 1;
}

const nv_class_t nv4_blit_class = {
    .id       = 0x5f,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method   = nv_blit_method
};

const nv_class_t nv10_blit_class = {
    .id               = 0x5f,
    .rules            = NV_CLASS_NOTIFY_DMA,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x19c,
    .software         = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method           = nv_blit_method
};

const nv_class_t nv15_blit_class = {
    .id               = 0x9f,
    .flip_base        = 8,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FLIP_HEAD | NV_CLASS_WAIT_IDLE,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x19c,
    .context          = { 0x184, 0x198 },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x2fc,
    .method           = nv_blit_method
};
