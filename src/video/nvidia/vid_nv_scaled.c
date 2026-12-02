/*
 * 86Box NVIDIA NV4 to NV15 scaled image from memory (SIFM).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

static int
nv4_scaled_upload(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t point)
{
    const nv_scaled_state_t *image = &d->graph.scaled;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const uint32_t context_b = nv_pgraph_object(d, subchannel)[1];
    const unsigned pitch = image->input_format & 0xffff;
    const unsigned source_format = (context_b >> 8) & 0x3f;
    const int native = cls->rules & NV_CLASS_NATIVE_IFC;
    const int swizzled = context_a & 0x4000;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned dest_format = (nv_surface_formats(d) >> (swizzled ? 20 : 0)) & 0xf;
    const unsigned bytes = source_format == 0xa ? 2 : source_format == 0xd || source_format == 0xe ? 4 : 0;
    const uint32_t surface_bound = native ? 0x02000000 : 0x01000000;
    const unsigned origin = (image->input_format >> 16) & 0xff;
    const unsigned filter = image->input_format >> 24;
    if (!(context_a & surface_bound) || !bytes || !pitch ||
        (origin != 1 && origin != 2) || filter > 1)
        return 0;
    if (swizzled) {
        if (operation != 3 || !(nv_pgraph_valid(d) & 0x20) || filter || (point & 0x000f000f) ||
            image->du_dx != 0x100000 || image->dv_dy != 0x100000 ||
            !((source_format == 0xa && dest_format == 5) || (source_format == 0xd && dest_format == 0xc)))
            return 0;
    } else if (!native || (operation > 5 || operation == 2) ||
               (nv_pgraph_valid(d) & 0x101) != 0x101 ||
               (dest_format != 5 && dest_format != 7 && dest_format != 0xc)) {
        return 0;
    }

    nv_2d_surface_t linear, swizzle;
    nv_surface_linear(d, 0, dest_format == 5 ? 2 : 4, &linear);
    nv_surface_swizzled(d, bytes, &swizzle);
    const unsigned log_width = swizzle.log_width;
    const unsigned log_height = swizzle.log_height;
    if (swizzled && (log_width > 11 || log_height > 11))
        return 0;
    const unsigned width = swizzled ? 1u << log_width : linear.pitch / linear.bytes;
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
    if (swizzled) {
        const uint64_t last = swizzle.offset + (uint64_t) width * height * bytes - 1;
        if (last > swizzle.limit || swizzle.base + last > d->svga.vram_mask)
            return 0;
    }

    nv_2d_scaled_t scaled = {
        .dma    = nv_pgraph_object(d, subchannel)[2] & 0xffff,
        .offset = image->input_offset,
        .pitch  = pitch,
        .format = source_format,
        .bytes  = bytes,
        .width  = input_width,
        .height = input_height,
        .filter = filter,
        .u      = (int16_t) point * 0x10000ll + (int64_t) (left - out_x) * step_x + bias,
        .v      = (int16_t) (point >> 16) * 0x10000ll + (int64_t) (top - out_y) * step_y + bias,
        .du     = step_x,
        .dv     = step_y,
        .rect   = { left, top, right, bottom },
    };
    if (swizzled)
        scaled.image.surface = swizzle;
    else
        nv_ctx_image(d, context_a, &scaled.image);
    return nv_2d_scaled(d, &scaled);
}

static int
nv_scaled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_scaled_state_t *image = &d->graph.scaled;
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

/* What a blocked upload shows under NV4_TRACE. */
static void
nv_scaled_report(nv_t *d, unsigned channel, unsigned subchannel, unsigned method)
{
    const nv_scaled_state_t *image = &d->graph.scaled;
    if (method == 0x40c)
        pclog("NV4 scaled image clip=%08x/%08x output=%08x/%08x step=%08x/%08x input=%08x/%08x/%08x\n",
              image->clip_point, image->clip_size, image->output_point, image->output_size,
              image->du_dx, image->dv_dy, image->input_size, image->input_format, image->input_offset);
}

/* An upload reads its source through the DMA engine, which synchronizes, and draws through gfx3d: on a host GPU no
   method gives VRAM back. */
const nv_class_t nv_sifm_class = {
    .id       = 0x77,
    .format   = NV_FORMAT_SCALED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x188, 0x198 }, { 0x2fc, 0x2fc }, { 0x304, 0x304 } },
    .method   = nv_scaled_method,
    .report   = nv_scaled_report
};

/* NV4 and NV5 take only the format method of the NV10 class (current behaviour). */
const nv_class_t nv4_sifm89_class = {
    .id       = 0x89,
    .format   = NV_FORMAT_SCALED,
    .gpu_safe = { 0, 0x1ffc }
};

const nv_class_t nv10_sifm89_class = {
    .id                = 0x89,
    .format            = NV_FORMAT_SCALED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_WAIT_IDLE | NV_CLASS_NATIVE_IFC |
                         NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2fc,
    .operation_method  = 0x304,
    .method            = nv_scaled_method,
    .report            = nv_scaled_report
};
