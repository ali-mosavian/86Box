/*
 * 86Box NVIDIA NV4 to NV15 scaled image from memory (SIFM).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <86box/86box.h>
#include "vid_nv.h"

static uint32_t
nv4_scaled_pixel(const uint8_t *pixel, unsigned format)
{
    const uint32_t low = pixel[0] | (uint32_t) pixel[1] << 8;
    if (format == 0xa)
        return nv_pixel_rgb565_to_rgb888(low) | 0xff000000u;
    const uint32_t alpha = format == 0xe ? 255 : pixel[3];
    return low | (uint32_t) pixel[2] << 16 | alpha << 24;
}

static unsigned
nv4_scaled_sample(int64_t position, unsigned size)
{
    return MIN(MAX(position, 0) >> 20, (int64_t) size - 1);
}

static uint32_t
nv4_scaled_lerp(uint32_t first, uint32_t second, unsigned fraction)
{
    uint32_t value = 0;
    for (unsigned lane = 0; lane < 32; lane += 8) {
        const unsigned a = (first >> lane) & 255;
        const unsigned b = (second >> lane) & 255;
        value |= ((a * (256 - fraction) + b * fraction + 128) >> 8) << lane;
    }
    return value;
}

static int
nv4_scaled_upload(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t point)
{
    nv_graph_t *graph = &d->graph;
    const nv_scaled_image_t *image = &graph->scaled_image;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const uint32_t context_b = nv_pgraph_object(d, subchannel)[1];
    const unsigned pitch = image->input_format & 0xffff;
    const unsigned source_format = (context_b >> 8) & 0x3f;
    const int native = cls->rules & NV_CLASS_NATIVE_IFC;
    const int swizzled = context_a & 0x4000;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned dest_format = (graph->surface_format >> (swizzled ? 20 : 0)) & 0xf;
    const unsigned bytes = source_format == 0xa ? 2 : source_format == 0xd || source_format == 0xe ? 4 : 0;
    const uint32_t surface_bound = native ? 0x02000000 : 0x01000000;
    const unsigned origin = (image->input_format >> 16) & 0xff;
    const unsigned filter = image->input_format >> 24;
    if (!(context_a & surface_bound) || !bytes || !pitch ||
        (origin != 1 && origin != 2) || filter > 1)
        return 0;
    if (swizzled) {
        if (operation != 3 || !(graph->context_valid & 0x20) || filter || (point & 0x000f000f) ||
            image->du_dx != 0x100000 || image->dv_dy != 0x100000 ||
            !((source_format == 0xa && dest_format == 5) || (source_format == 0xd && dest_format == 0xc)))
            return 0;
    } else if (!native || (operation > 5 || operation == 2) ||
               (graph->context_valid & 0x101) != 0x101 ||
               (dest_format != 5 && dest_format != 7 && dest_format != 0xc)) {
        return 0;
    }

    const unsigned log_width = (graph->surface_swizzle[1] >> 16) & 0xf;
    const unsigned log_height = (graph->surface_swizzle[1] >> 24) & 0xf;
    if (swizzled && (log_width > 11 || log_height > 11))
        return 0;
    const unsigned width = swizzled ? 1u << log_width : graph->surface_pitch[0] / (dest_format == 5 ? 2 : 4);
    const unsigned height = swizzled ? 1u << log_height : 0x10000;
    const int out_x = (int16_t) image->output_point;
    const int out_y = (int16_t) (image->output_point >> 16);
    const int clip_x = (int16_t) image->clip_point;
    const int clip_y = (int16_t) (image->clip_point >> 16);
    const int clip_end_x = clip_x + (int) (image->clip_size & 0xffff);
    const int clip_end_y = clip_y + (int) (image->clip_size >> 16);
    int left = out_x > clip_x ? out_x : clip_x;
    int top = out_y > clip_y ? out_y : clip_y;
    int right = out_x + (int) (image->output_size & 0xffff);
    int bottom = out_y + (int) (image->output_size >> 16);
    left = left < 0 ? 0 : left;
    top = top < 0 ? 0 : top;
    right = right < clip_end_x ? right : clip_end_x;
    bottom = bottom < clip_end_y ? bottom : clip_end_y;
    right = right < (int) width ? right : (int) width;
    bottom = bottom < (int) height ? bottom : (int) height;
    if (left >= right || top >= bottom)
        return 1;

    const unsigned input_width = image->input_size & 0xffff;
    const unsigned input_height = image->input_size >> 16;
    if (!input_width || !input_height)
        return 0;
    const int32_t step_x = image->du_dx;
    const int32_t step_y = image->dv_dy;
    // Bilinear interpolation is relative to texel centers. Point sampling
    // selects the nearest center with the configured coordinate origin.
    const int bias = filter ? (origin == 2 ? -0x80000 : 0) : (origin == 1 ? 0x80000 : 0);
    const int64_t start_x = (int16_t) point * 0x10000ll + (int64_t) (left - out_x) * step_x + bias;
    const int64_t start_y = (int16_t) (point >> 16) * 0x10000ll + (int64_t) (top - out_y) * step_y + bias;
    const int64_t end_x = start_x + (int64_t) (right - left - 1) * step_x;
    const int64_t end_y = start_y + (int64_t) (bottom - top - 1) * step_y;
    const unsigned src_x = nv4_scaled_sample(MIN(start_x, end_x), input_width);
    const unsigned src_y = nv4_scaled_sample(MIN(start_y, end_y), input_height);
    const unsigned src_right = nv4_scaled_sample(MAX(start_x, end_x) + filter * 0x100000, input_width);
    const unsigned src_bottom = nv4_scaled_sample(MAX(start_y, end_y) + filter * 0x100000, input_height);
    if (swizzled && (start_x < 0 || start_y < 0 ||
                     src_right - src_x + 1 != (unsigned) (right - left) ||
                     src_bottom - src_y + 1 != (unsigned) (bottom - top)))
        return 0;
    const unsigned row_bytes = (src_right - src_x + 1) * bytes;
    const unsigned rows = src_bottom - src_y + 1;
    const uint32_t offset = graph->surface_offset[5];
    const uint32_t base = graph->surface_base[5];
    if (swizzled) {
        const uint64_t last = offset + (uint64_t) width * height * bytes - 1;
        if (last > graph->surface_limit[5] || base + last > d->svga.vram_mask)
            return 0;
    }

    nv_dma_t dma;
    if (!nv_dma_load(d, nv_pgraph_object(d, subchannel)[2] & 0xffff, &dma))
        return 0;
    const uint64_t image_bytes = (uint64_t) row_bytes * rows;
    if (image_bytes > (uint64_t) d->svga.vram_mask + 1)
        return 0;
    uint8_t *pixels = malloc(image_bytes);
    if (!pixels)
        return 0;
    for (unsigned row = 0; row < rows; row++) {
        const uint64_t start = (uint64_t) image->input_offset + (src_y + row) * pitch + src_x * bytes;
        if (!nv_dma_read(d, &dma, start, pixels + row * row_bytes, row_bytes)) {
            free(pixels);
            return 0;
        }
    }
    for (int y = top; y < bottom; y++) {
        const int64_t v = start_y + (int64_t) (y - top) * step_y;
        const unsigned sy = nv4_scaled_sample(v, input_height);
        const uint8_t *row = pixels + (sy - src_y) * row_bytes;
        for (int x = left; x < right; x++) {
            const int64_t u = start_x + (int64_t) (x - left) * step_x;
            const unsigned sx = nv4_scaled_sample(u, input_width);
            const uint8_t *pixel = row + (sx - src_x) * bytes;
            uint32_t color = 0;
            if (swizzled) {
                const uint32_t address = base + offset
                    + gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, x, y, log_width, log_height) * bytes;
                for (unsigned lane = 0; lane < bytes; lane++)
                    color |= (uint32_t) pixel[lane] << (lane * 8);
                nv_pixel_write(d, address, bytes, color);
            } else {
                color = nv4_scaled_pixel(pixel, source_format);
                if (filter) {
                    const unsigned nx = nv4_scaled_sample(u + 0x100000, input_width);
                    const unsigned ny = nv4_scaled_sample(v + 0x100000, input_height);
                    const uint8_t *next = pixels + (ny - src_y) * row_bytes;
                    const unsigned fx = (u >> 12) & 255;
                    const unsigned fy = (v >> 12) & 255;
                    const uint32_t a = nv4_scaled_lerp(color, nv4_scaled_pixel(row + (nx - src_x) * bytes, source_format), fx);
                    const uint32_t b = nv4_scaled_lerp(nv4_scaled_pixel(next + (sx - src_x) * bytes, source_format),
                                                     nv4_scaled_pixel(next + (nx - src_x) * bytes, source_format), fx);
                    color = nv4_scaled_lerp(a, b, fy);
                }
                nv_pixel_write_image(d, context_a, x, y, color, operation == 1 ? graph->rop : 0xcc);
            }
        }
    }
    free(pixels);
    return 1;
}

static int
nv_scaled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_scaled_image_t *image = &d->graph.scaled_image;
    switch (method) {
        case 0x308: image->clip_point = data; return 1;
        case 0x30c: image->clip_size = data; return 1;
        case 0x310: image->output_point = data; return 1;
        case 0x314: image->output_size = data; return 1;
        case 0x318: image->du_dx = data; return 1;
        case 0x31c: image->dv_dy = data; return 1;
        case 0x400: image->input_size = data; return 1;
        case 0x404: image->input_format = data; return 1;
        case 0x408: image->input_offset = data; return 1;
        case 0x40c: return nv4_scaled_upload(d, cls, subchannel, data);
        default: return 0;
    }
}

const nv_class_t nv_sifm_class = {
    .id       = 0x77,
    .format   = NV_FORMAT_SCALED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_SCALED,
    .software = { { 0x188, 0x198 }, { 0x2fc, 0x2fc }, { 0x304, 0x304 } },
    .method   = nv_scaled_method
};

/* NV4 and NV5 take only the format method of the NV10 class (current behaviour). */
const nv_class_t nv4_sifm89_class = {
    .id     = 0x89,
    .format = NV_FORMAT_SCALED
};

const nv_class_t nv10_sifm89_class = {
    .id                = 0x89,
    .format            = NV_FORMAT_SCALED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_SCALED | NV_CLASS_WAIT_IDLE |
                         NV_CLASS_NATIVE_IFC | NV_CLASS_SWIZZLED,
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2fc,
    .operation_method  = 0x304,
    .method            = nv_scaled_method
};
