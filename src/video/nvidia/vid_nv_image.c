/*
 * 86Box NVIDIA NV4 to NV15 image uploads: IFC, indexed IFC and SIFC.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

static void
nv4_graph_upload_pixel(nv_t *d, uint32_t context_a, uint32_t color, unsigned rop)
{
    nv_graph_t *graph = &d->graph;
    const unsigned width = graph->image_in_size & 0xffff;
    const unsigned height = graph->image_in_size >> 16;
    if (!width || graph->image_row >= height)
        return;

    const unsigned column = graph->image_column;
    const unsigned row = graph->image_row;
    if (++graph->image_column == width) {
        graph->image_column = 0;
        graph->image_row++;
    }

    const int x = (int16_t) graph->image_position + (int) column;
    const int y = (int16_t) (graph->image_position >> 16) + (int) row;
    if (column < (graph->image_out_size & 0xffff) && row < (graph->image_out_size >> 16))
        nv_pixel_write_image(d, context_a, x, y, color, rop);
}

static int
nv4_graph_upload_indexed(nv_t *d, unsigned subchannel, uint32_t context_a, unsigned format, uint32_t data, unsigned rop)
{
    nv_graph_t *graph = &d->graph;
    nv_dma_t dma;
    if (!nv_dma_load(d, nv_pgraph_object(d, subchannel)[2] & 0xffff, &dma))
        return 0;

    const unsigned bits = graph->index_format ? 4 : 8;
    const unsigned pixels = 32 / bits;
    const unsigned index_mask = (1u << bits) - 1;
    const unsigned entry_bytes = format == 0xa ? 2 : 4;
    uint32_t colors[8];
    for (unsigned i = 0; i < pixels; i++) {
        // I4 consumes the high nibble of each little-endian byte first.
        const unsigned shift = bits == 4 ? (i * 4) ^ 4 : i * 8;
        const unsigned index = (data >> shift) & index_mask;
        const uint64_t offset = (uint64_t) graph->palette_offset + index * entry_bytes;
        uint8_t entry[4];
        if (!nv_dma_read(d, &dma, offset, entry, entry_bytes))
            return 0;
        uint32_t color = 0;
        for (unsigned lane = 0; lane < entry_bytes; lane++)
            color |= (uint32_t) entry[lane] << (lane * 8);
        colors[i] = format == 0xa ? nv_pixel_rgb565_to_rgb888(color) | 0xff000000u :
                    format == 0xe ? color | 0xff000000u : color;
    }
    for (unsigned i = 0; i < pixels; i++)
        nv4_graph_upload_pixel(d, context_a, colors[i], rop);
    return 1;
}

static int
nv_image_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    const int indexed = cls->rules & NV_CLASS_INDEXED;
    const unsigned geometry = indexed ? 0x3f4 : 0x304;
    if (indexed && method == 0x3ec && data <= 1) {
        graph->index_format = data;
        return 1;
    }
    if (indexed && method == 0x3f0) {
        graph->palette_offset = data;
        return 1;
    }
    switch (method - geometry) {
        case 0:
            graph->image_position = data;
            return 1;
        case 4:
            graph->image_out_size = data;
            return 1;
        case 8:
            graph->image_in_size = data;
            graph->image_column = graph->image_row = 0;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const unsigned surface_format = graph->surface_format & 0xf;
    const int raw_y32 = surface_format == 0xd && format == 0xd && rop == 0xcc && operation < 4;
    const int legacy_format = (format == (indexed ? 0xe : 0xa) && surface_format == 5) ||
                              ((cls->rules & NV_CLASS_IFC_XRGB) && ((format == 0xe && surface_format == 7) || raw_y32));
    const int legacy = legacy_format &&
                       !(context_a & 0x1000) && (operation == 0 || operation == 1 || operation == 3);
    const int native = cls->rules & NV_CLASS_NATIVE_IFC;
    const int raw_y8 = !indexed && surface_format == 1 && format == 0xe && operation < 4;
    const int native_format = raw_y32 || ((format == 0xa || format == 0xd || format == 0xe) &&
                              (surface_format == 5 || surface_format == 7 || surface_format == 0xc));
    if (!(context_a & nv_surface_2d_bound_mask(d)) || (context_a & 0x4000) ||
        (!legacy && !(native && (native_format || raw_y8) && operation <= 5 && operation != 2)) ||
        (graph->context_valid & 0x101) != 0x101)
        return 0;

    if (indexed)
        return nv4_graph_upload_indexed(d, subchannel, context_a, format, data, rop);
    const int paired = cls->rules & NV_CLASS_PAIRED;
    if (paired && !(method & 4)) {
        graph->image_low = data;
        return 1;
    }
    const uint32_t words[] = { graph->image_low, data };
    for (unsigned i = !paired; i < 2; i++) {
        if (raw_y8) {
            for (unsigned lane = 0; lane < 32; lane += 8)
                nv4_graph_upload_pixel(d, context_a, (words[i] >> lane) & 255, rop);
        } else if (format == 0xa) {
            nv4_graph_upload_pixel(d, context_a, nv_pixel_rgb565_to_rgb888(words[i]) | 0xff000000u, rop);
            nv4_graph_upload_pixel(d, context_a, nv_pixel_rgb565_to_rgb888(words[i] >> 16) | 0xff000000u, rop);
        } else {
            const uint32_t color = format == 0xe ? words[i] | 0xff000000u : words[i];
            nv4_graph_upload_pixel(d, context_a, color, rop);
        }
    }
    return 1;
}

static int
nv10_image_stretched_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    nv_stretched_image_t *image = &graph->stretched_image;
    switch (method) {
        case 0x304: image->size = data; return 1;
        case 0x308: image->dx_du = data; return 1;
        case 0x30c: image->dy_dv = data; return 1;
        case 0x310: image->clip_point = data; return 1;
        case 0x314: image->clip_size = data; return 1;
        case 0x318:
            image->point = data;
            image->column = image->row = 0;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }

    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned destination = graph->surface_format & 0xf;
    const unsigned pitch = graph->surface_pitch[0];
    const unsigned bytes = destination == 5 ? 2 : 4;
    if ((context_a & 0x02004000) != 0x02000000 || (graph->context_valid & 0x101) != 0x101 ||
        operation == 2 || operation > 5 || !pitch || image->dx_du <= 0 || image->dy_dv <= 0 ||
        (destination != 5 && destination != 7 && destination != 0xc) ||
        (format != 0xa && format != 0xd && format != 0xe))
        return 0;

    const unsigned width = image->size & 0xffff;
    const unsigned height = image->size >> 16;
    const int clip_x = (int16_t) image->clip_point;
    const int clip_y = (int16_t) (image->clip_point >> 16);
    const int clip_left = MAX(0, clip_x);
    const int clip_top = MAX(0, clip_y);
    const int clip_right = MIN((int) (pitch / bytes), clip_x + (int) (image->clip_size & 0xffff));
    const uint32_t base = graph->surface_base[0];
    const uint32_t offset = graph->surface_offset[0];
    if (base > d->svga.vram_mask)
        return 0;
    const uint32_t limit = MIN(graph->surface_limit[0], d->svga.vram_mask - base);
    if (offset > limit)
        return 0;
    const int clip_bottom = MIN((int) ((limit - offset) / pitch + 1), clip_y + (int) (image->clip_size >> 16));
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const unsigned count = format == 0xa ? 2 : 1;
    const int64_t origin_x = (int16_t) image->point * 0x10000ll;
    const int64_t origin_y = (int16_t) (image->point >> 16) * 0x10000ll;
    for (unsigned i = 0; i < count && width && image->row < height; i++) {
        const int64_t x = origin_x + (int64_t) image->column * image->dx_du;
        const int64_t y = origin_y + (int64_t) image->row * image->dy_dv;
        const int left = MAX(clip_left, (x + 0xfffff) >> 20);
        const int top = MAX(clip_top, (y + 0xfffff) >> 20);
        const int right = MIN(clip_right, (x + image->dx_du + 0xfffff) >> 20);
        const int bottom = MIN(clip_bottom, (y + image->dy_dv + 0xfffff) >> 20);
        const uint32_t color = format == 0xa ? nv_pixel_rgb565_to_rgb888((uint16_t) (data >> (i * 16))) | 0xff000000u :
                               format == 0xe ? data | 0xff000000u : data;
        for (int py = top; py < bottom; py++)
            for (int px = left; px < right; px++)
                nv_pixel_write_image(d, context_a, px, py, color, rop);
        if (++image->column == width) {
            image->column = 0;
            image->row++;
            break;
        }
    }
    return 1;
}

const nv_class_t nv_iifc_class = {
    .id       = 0x60,
    .format   = NV_FORMAT_INDEXED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED,
    .software = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method   = nv_image_method
};

/* NV4 and NV5 take the NV10 class as an NV4 indexed image (current behaviour). */
const nv_class_t nv4_iifc64_class = {
    .id       = 0x64,
    .format   = NV_FORMAT_INDEXED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED,
    .software = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method   = nv_image_method
};

const nv_class_t nv10_iifc64_class = {
    .id                = 0x64,
    .format            = NV_FORMAT_INDEXED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_NATIVE_IFC | NV_CLASS_SWIZZLED,
    .surface2d_method  = 0x1a0,
    .context           = { 0x188, 0x19c },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x3e0,
    .operation_method  = 0x3e4,
    .software          = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method            = nv_image_method
};

const nv_class_t nv4_ifc_class = {
    .id       = 0x61,
    .format   = NV_FORMAT_UPLOAD,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .software = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method   = nv_image_method
};

const nv_class_t nv10_ifc_class = {
    .id               = 0x61,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_IFC_XRGB,
    .surface2d_method = 0x19c,
    .software         = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method           = nv_image_method
};

/* NV4 and NV5 take only the format method of the NV10 class (current behaviour). */
const nv_class_t nv4_ifc65_class = {
    .id     = 0x65,
    .format = NV_FORMAT_UPLOAD
};

const nv_class_t nv10_ifc65_class = {
    .id                = 0x65,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_NATIVE_IFC,
    .surface2d_method  = 0x19c,
    .context           = { 0x184, 0x198 },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv_image_method
};

const nv_class_t nv10_ifc8a_class = {
    .id                = 0x8a,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_NATIVE_IFC | NV_CLASS_WAIT_IDLE | NV_CLASS_PAIRED,
    .surface2d_method  = 0x19c,
    .context           = { 0x184, 0x198 },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv_image_method
};

/* NV4 and NV5 bind the notifier of the NV10 class and take its format method (current behaviour). */
const nv_class_t nv4_sifc66_class = {
    .id     = 0x66,
    .format = NV_FORMAT_UPLOAD,
    .rules  = NV_CLASS_NOTIFY_DMA
};

const nv_class_t nv10_sifc66_class = {
    .id                = 0x66,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA,
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv10_image_stretched_method
};

const nv_class_t nv_sifc76_class = {
    .id       = 0x76,
    .format   = NV_FORMAT_UPLOAD,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .software = { { 0x184, 0x198 }, { 0x2f8, 0x2fc } }
};
