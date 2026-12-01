/*
 * 86Box NVIDIA NV4 to NV15 solid shapes: rectangles, lines and triangles.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

static void
nv4_graph_copy_solid_rows(nv_t *d, uint32_t start, unsigned pitch, unsigned row_bytes, unsigned rows,
                          unsigned bytes_per_pixel, uint32_t value)
{
    uint8_t pattern[NV10_TILE_BLOCK];
    for (unsigned i = 0; i < bytes_per_pixel; ++i)
        pattern[i] = value >> (i * 8);
    for (unsigned length = bytes_per_pixel; length < sizeof(pattern); length *= 2)
        memcpy(pattern + length, pattern, length);

    const int uniform = value == 0 || (bytes_per_pixel == 2 ? (uint16_t) value == 0xffff : value == 0xffffffff);
    const uint8_t frame = d->svga.monitor->mon_changeframecount;
    for (unsigned row = 0; row < rows; ++row) {
        const uint32_t first = start + row * pitch;
        for (unsigned written = 0; written < row_bytes;) {
            uint32_t address = first + written;
            const unsigned span = nv_pfb_graph_span(d, &address, row_bytes - written);
            const unsigned count = uniform ? span : MIN(span, sizeof(pattern));
            uint8_t *dest = d->svga.vram + address;
            if (uniform)
                memset(dest, value & 0xff, count);
            else
                memcpy(dest, pattern, count);
            const unsigned first_page = address >> 12;
            const unsigned last_page = (address + count - 1) >> 12;
            memset(d->svga.changedvram + first_page, frame, last_page - first_page + 1);
            written += count;
        }
    }
}

int
nv_shape_solid_rectangle(nv_t *d, unsigned subchannel, int left, int top, int right, int bottom)
{
    nv_graph_t *graph = &d->graph;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned source_format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned destination_format = graph->surface_format & 0xf;
    const unsigned pitch = graph->surface_pitch[0];
    const unsigned class_id = context_a & 0xff;
    const int raw_y8 = destination_format == 1 && source_format == 0xe &&
                        class_id == 0x4a && d->chip->chipset >= 0x10;
    const int raw_y16 = destination_format == 6 &&
                         (class_id == 0x5e || (class_id == 0x4a && d->chip->chipset >= 0x10));
    const int raw_y32 = destination_format == 0xd &&
                         (class_id == 0x5e || (class_id == 0x4a && d->chip->chipset >= 0x10));
    const int xrgb_fill = (destination_format == 7 ||
                           (destination_format == 0xc && d->chip->chipset >= 0x10)) && source_format == 0xe;
    const int xrgb_to_565 = destination_format == 5 && source_format == 0xe &&
                            (class_id == 0x4a || (class_id == 0x5c && d->chip->chipset >= 0x10));
    const uint32_t source = xrgb_to_565 ? nv_pixel_rgb888_to_rgb565(graph->solid_color) : graph->solid_color;
    if (!(context_a & nv_surface_2d_bound_mask(d)) ||
        (source_format != 0xc && !raw_y8 && !xrgb_fill && !xrgb_to_565 && !(raw_y32 && source_format == 0xe)) ||
        (destination_format != 5 && !raw_y8 && !raw_y16 && !raw_y32 && !xrgb_fill) || !pitch ||
        (graph->context_valid & 0x101) != 0x101)
        return 0;

    if (operation != 0 && operation != 1 && operation != 3)
        return 0;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const int use_pattern = (rop >> 4) != (rop & 0xf);
    if (xrgb_fill && d->chip->chipset < 0x10 && rop != 0 && rop != 0xcc)
        return 0;

    if (left < 0)
        left = 0;
    if (top < 0)
        top = 0;
    const unsigned bytes_per_pixel = raw_y8 ? 1 : raw_y32 || xrgb_fill ? 4 : 2;
    if (!(raw_y32 && class_id == 0x5e) && right > (int) (pitch / bytes_per_pixel))
        right = pitch / bytes_per_pixel;
    if (left >= right || top >= bottom)
        return 1;

    const uint32_t offset = graph->surface_offset[0];
    const uint32_t base = graph->surface_base[0];
    const uint64_t last = offset + (uint64_t) (bottom - 1) * pitch + right * bytes_per_pixel - 1;
    if (last > graph->surface_limit[0] || last + base > d->svga.vram_mask)
        return 0;

    const uint64_t pixels = (uint64_t) (right - left) * (bottom - top);
    if (d->raster_gpu_defer) {
        if ((rop == 0 || rop == 0xcc) &&
            nv10_raster_gpu_fill(d->raster_gpu, base + offset, pitch, bytes_per_pixel,
                                 left, top, right, bottom, rop ? source : 0)) {
            nv10_pgraph_charge(d, pixels, pixels * bytes_per_pixel);
            d->svga.fullchange = d->svga.monitor->mon_changeframecount;
            return 1;
        }
        nv10_raster_gpu_flush(d->raster_gpu);
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
    }
    if (rop == 0 || rop == 0xcc) {
        nv10_pgraph_charge(d, pixels, bytes_per_pixel * pixels);
        nv4_graph_copy_solid_rows(d, base + offset + top * pitch + left * bytes_per_pixel, pitch,
                                  (right - left) * bytes_per_pixel, bottom - top,
                                  bytes_per_pixel, rop ? source : 0);
        return 1;
    }

    uint32_t truth[4];
    for (unsigned i = 0; i < 4; i++) {
        // ROP index order is pattern, source, destination.
        const unsigned entry = (i / 2) * 4 + (i % 2);
        truth[i] = ((rop & (1u << entry)) ? ~source : 0) |
                   ((rop & (4u << entry)) ? source : 0);
    }
    const int use_destination = truth[0] != truth[1] || truth[2] != truth[3];
    nv10_pgraph_charge(d, pixels, pixels * bytes_per_pixel * (1 + use_destination));
    for (int row = top; row < bottom; row++) {
        uint32_t addr = base + offset + row * pitch + left * bytes_per_pixel;
        for (int col = left; col < right; col++, addr += bytes_per_pixel) {
            uint32_t old = 0;
            if (use_destination) {
                for (unsigned lane = 0; lane < bytes_per_pixel; lane++)
                    old |= (uint32_t) nv_pfb_graph_readb(d, addr + lane) << (lane * 8);
            }
            uint32_t value = truth[0] ^ ((truth[0] ^ truth[1]) & old);
            if (use_pattern) {
                const uint32_t pattern = nv_pixel_pattern(graph, col, row, bytes_per_pixel);
                const uint32_t high = truth[2] ^ ((truth[2] ^ truth[3]) & old);
                value ^= (value ^ high) & pattern;
            }
            for (unsigned lane = 0; lane < bytes_per_pixel; lane++)
                nv_pfb_graph_writeb(d, addr + lane, value >> (lane * 8));
        }
    }
    return 1;
}

static void
nv4_graph_solid_clip(nv_t *d, unsigned subchannel, int bounds[4])
{
    const nv_graph_t *graph = &d->graph;
    if (nv_pgraph_object(d, subchannel)[0] & 0x2000) {
        bounds[0] = MAX(bounds[0], (int16_t) graph->clip_min[0]);
        bounds[1] = MAX(bounds[1], (int16_t) graph->clip_min[1]);
        bounds[2] = MIN(bounds[2], (int32_t) (graph->clip_max[0] << 14) >> 14);
        bounds[3] = MIN(bounds[3], (int32_t) (graph->clip_max[1] << 14) >> 14);
    }
}

static int
nv10_graph_draw_line(nv_t *d, unsigned subchannel, int32_t x, int32_t y, int32_t end_x, int32_t end_y)
{
    const uint64_t dx = llabs((int64_t) end_x - x);
    const uint64_t dy = llabs((int64_t) end_y - y);
    const int step_x = x < end_x ? 1 : -1;
    const int step_y = y < end_y ? 1 : -1;
    int clip[] = { 0, 0, 0x8000, 0x8000 };
    nv4_graph_solid_clip(d, subchannel, clip);
    if (!dx && !dy)
        return 1;
    if (!dx || !dy) {
        // The second endpoint belongs to the next segment.
        const int64_t last_x = dx ? end_x - step_x : x;
        const int64_t last_y = dy ? end_y - step_y : y;
        const int left = MAX(clip[0], MIN(x, last_x));
        const int top = MAX(clip[1], MIN(y, last_y));
        const int right = MIN(clip[2], MAX(x, last_x) + 1);
        const int bottom = MIN(clip[3], MAX(y, last_y) + 1);
        return nv_shape_solid_rectangle(d, subchannel, left, top, right, bottom);
    }

    const unsigned axis = dy > dx;
    const int64_t major = axis ? y : x;
    const int64_t minor = axis ? x : y;
    const int step_major = axis ? step_y : step_x;
    const int step_minor = axis ? step_x : step_y;
    const int64_t length = axis ? dy : dx;
    const uint64_t rise = axis ? dx : dy;
    // Evaluate the Bresenham sequence only where the major axis meets the clip.
    const int64_t first = step_major > 0 ? clip[axis] - major : major - clip[axis + 2] + 1;
    const int64_t end = step_major > 0 ? clip[axis + 2] - major : major - clip[axis] + 1;
    for (int64_t i = MAX(0, first); i < MIN(length, end); i++) {
        const int64_t current_minor = minor + step_minor * (int64_t) ((rise * i + length / 2) / length);
        if (current_minor < clip[axis ^ 1] || current_minor >= clip[(axis ^ 1) + 2])
            continue;
        const int current_major = major + step_major * i;
        const int px = axis ? current_minor : current_major;
        const int py = axis ? current_major : current_minor;
        if (!nv_shape_solid_rectangle(d, subchannel, px, py, px + 1, py + 1))
            return 0;
    }
    return 1;
}

static int
nv10_shape_line_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x304) {
        graph->solid_color = data;
        return 1;
    }
    if (method >= 0x480 && method < 0x500) {
        const unsigned coordinate = (method >> 2) & 3;
        if (coordinate == 3)
            return nv10_graph_draw_line(d, subchannel, graph->line32[0], graph->line32[1], graph->line32[2], (int32_t) data);
        graph->line32[coordinate] = data;
        return 1;
    }
    if (method < 0x400 || method >= 0x480)
        return 0;
    if (!(method & 4)) {
        graph->rectangle_position = data;
        return 1;
    }
    return nv10_graph_draw_line(d, subchannel, (int16_t) graph->rectangle_position,
                               (int16_t) (graph->rectangle_position >> 16), (int16_t) data, (int16_t) (data >> 16));
}

typedef struct {
    nv_t *device;
    unsigned subchannel;
} nv4_solid_triangle_t;

static int
nv4_graph_triangle_span(void *data, int row, int left, int right)
{
    const nv4_solid_triangle_t *triangle = data;
    return nv_shape_solid_rectangle(triangle->device, triangle->subchannel, left, row, right, row + 1);
}

static int
nv_shape_triangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x304) {
        graph->solid_color = data;
        return 1;
    }
    const int mesh = method >= 0x400 && method < 0x480;
    if (!mesh && (method < 0x310 || method > 0x318))
        return 0;
    const unsigned vertex = mesh ? graph->solid_next_vertex : (method - 0x310) >> 2;
    if (method == 0x310)
        graph->solid_vertices = 0;
    graph->solid_x[vertex] = (int16_t) data;
    graph->solid_y[vertex] = (int16_t) (data >> 16);
    graph->solid_next_vertex = (vertex + 1) % 3;
    graph->solid_vertices |= 1u << vertex;
    // A mesh vertex replaces the oldest vertex and reuses the other two.
    if (mesh ? graph->solid_vertices != 7 : vertex != 2)
        return 1;

    int clip[] = { 0, 0, 0x8000, 0x8000 };
    nv4_graph_solid_clip(d, subchannel, clip);
    nv4_solid_triangle_t triangle = { d, subchannel };
    return nv4_walk_solid_triangle(graph->solid_x, graph->solid_y, clip, nv4_graph_triangle_span, &triangle);
}

static int
nv_shape_rectangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x304) {
        graph->solid_color = data;
        return 1;
    }
    if (method < 0x400 || method >= 0x480 || (method & 8))
        return 0;
    if (!(method & 4)) {
        graph->rectangle_position = data;
        return 1;
    }
    const int left = (int16_t) graph->rectangle_position;
    const int top = (int16_t) (graph->rectangle_position >> 16);
    int bounds[] = { left, top, left + (int) (data & 0xffff), top + (int) (data >> 16) };
    nv4_graph_solid_clip(d, subchannel, bounds);
    return nv_shape_solid_rectangle(d, subchannel, bounds[0], bounds[1], bounds[2], bounds[3]);
}

const nv_class_t nv4_line_class = {
    .id       = 0x5c,
    .format   = NV_FORMAT_SOLID,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .software = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } }
};

const nv_class_t nv10_line_class = {
    .id                = 0x5c,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_SURFACE2D_SOFT,
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .software          = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method            = nv10_shape_line_method
};

const nv_class_t nv4_triangle_class = {
    .id       = 0x5d,
    .format   = NV_FORMAT_SOLID,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .software = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_shape_triangle_method
};

const nv_class_t nv10_triangle_class = {
    .id                = 0x5d,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_SURFACE2D_SOFT,
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .software          = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method            = nv_shape_triangle_method
};

const nv_class_t nv4_rect_class = {
    .id       = 0x5e,
    .format   = NV_FORMAT_SOLID,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_shape_rectangle_method
};

const nv_class_t nv10_rect_class = {
    .id                = 0x5e,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_SURFACE2D_SOFT,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .software          = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method            = nv_shape_rectangle_method
};
