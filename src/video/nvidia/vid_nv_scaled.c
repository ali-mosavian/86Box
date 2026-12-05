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
    const int yuv = source_format == NV_COLOR_V8YB8U8YA8 || source_format == NV_COLOR_YB8V8YA8U8;
    const int sixteen = source_format == NV_COLOR_A1R5G5B5 || source_format == NV_COLOR_X1R5G5B5 ||
                        source_format == NV_COLOR_R5G6B5;
    const int luma = source_format == NV_COLOR_Y8 || source_format == NV_COLOR_AY8;
    const unsigned bytes = sixteen || yuv ? 2
                           : source_format == NV_COLOR_A8R8G8B8 || source_format == NV_COLOR_X8R8G8B8 ? 4
                           : luma ? 1 : 0;
    const uint32_t surface_bound = native ? 0x02000000 : 0x01000000 | nv_surface_2d_bound_mask(d);
    // ORIGIN 1 samples at the centre of each pixel, any other value at its corner, as NV3's SIFM does.
    const int center = ((image->input_format >> 16) & 3) == 1;
    const unsigned filter = (image->input_format >> 24) & 1;
    // nv_ctx_image leaves the pixel format; nv_2d_resample gives gfx3d the source's own
    nv_2d_image_t target = { .pixels = 0 };
    const uint32_t valid = nv_ctx_image(d, context_a, &target);
    if (!nv_ctx_can_draw(d, context_a, surface_bound, valid, source_format))
        return 1;
    // A surface or a source without a format, or an image of no width or height, draws nothing.
    const unsigned input_width = image->input_size & 0xffff;
    const unsigned input_height = image->input_size >> 16;
    if (!target.surface.bytes || !bytes || !input_width || !input_height)
        return 1;

    const int width = nv_2d_surface_width(&target.surface);
    const int height = target.surface.swizzled ? 1 << target.surface.log_height : 0x10000;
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
    right = right < width ? right : width;
    bottom = bottom < height ? bottom : height;
    if (left >= right || top >= bottom)
        return 1;

    const int32_t step_x = image->du_dx;
    const int32_t step_y = image->dv_dy;
    // Bilinear interpolation is relative to texel centers. Point sampling
    // selects the nearest center with the configured coordinate origin.
    const int bias = filter ? (center ? 0 : -0x80000) : (center ? 0x80000 : 0);
    const nv_2d_scaled_t scaled = {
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
        .image  = target,
    };
    return nv_2d_scaled(d, &scaled);
}

static int
nv_scaled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_scaled_state_t *image = &d->graph.scaled;
    switch (method) {
        case NV4_SIFM_CLIP_POINT: image->clip_point = data; return 1;
        case NV4_SIFM_CLIP_SIZE: image->clip_size = data; return 1;
        case NV4_SIFM_OUT_POINT: image->output_point = data; return 1;
        case NV4_SIFM_OUT_SIZE: image->output_size = data; return 1;
        case NV4_SIFM_DU_DX: image->du_dx = data; return 1;
        case NV4_SIFM_DV_DY: image->dv_dy = data; return 1;
        case NV4_SIFM_SIZE:
            // SIZE (envytools' MthdSifmSrcSize): on 37h each side up to 400h; on the others an even width and a
            // height, each 1-7FFh. Another value is a data error and is taken.
            if (cls->id == NV3_SIFM_CLASS ? (data & 0xffff) > 0x400 || (data >> 16) > 0x400 :
                                  (data & 0xf800f801) || !(data & 0xffff) || !(data >> 16))
                nv_pgraph_data_error(d);
            image->input_size = data;
            return 1;
        case NV4_SIFM_FORMAT:
            // PITCH (envytools' MthdSifmPitch): the pitch in bits 15:0, ORIGIN 1-2 in bits 23:16 and FILTER 0-1 in
            // bits 31:24, of which PGRAPH keeps bits 17:16 and 24; 77h and 63h take pitches below 2000h. NV3's 37h
            // takes a pitch below 2000h alone and leaves ORIGIN and FILTER as they are. Another value is a data error
            // and is taken.
            if (cls->id == NV3_SIFM_CLASS ? data >= 0x2000 :
                                  !(data & 0xff0000) || ((data >> 16) & 0xff) > 2 || (data >> 24) > 1 ||
                                      (cls->id != NV10_SIFM_CLASS && (data & 0xe000)))
                nv_pgraph_data_error(d);
            image->input_format = cls->id == NV3_SIFM_CLASS ? (image->input_format & ~0xffffu) | (data & 0xffff) :
                                                    data & 0x0103ffffu;
            return 1;
        case NV4_SIFM_OFFSET: image->input_offset = data; return 1;
        case NV4_SIFM_POINT: return nv4_scaled_upload(d, cls, subchannel, data);
        default: return 0;
    }
}

/* What a blocked upload shows under NV4_TRACE. */
static void
nv_scaled_report(nv_t *d, unsigned channel, unsigned subchannel, unsigned method)
{
    const nv_scaled_state_t *image = &d->graph.scaled;
    if (method == NV4_SIFM_POINT)
        pclog("NV4 scaled image clip=%08x/%08x output=%08x/%08x step=%08x/%08x input=%08x/%08x/%08x\n",
              image->clip_point, image->clip_size, image->output_point, image->output_size,
              image->du_dx, image->dv_dy, image->input_size, image->input_format, image->input_offset);
}

/* An upload reads its source through the DMA engine, which synchronizes, and draws through gfx3d: on a host GPU no
   method gives VRAM back. */
const nv_class_t nv_sifm_class = {
    .id               = NV4_SIFM_CLASS,
    .format           = NV_FORMAT_SCALED,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_SWIZZLED,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x188, 0x194 },
    .context_slots    = nv4_context_slots_gdi,
    .operation_method = 0x304,
    .method           = nv_scaled_method,
    .report           = nv_scaled_report
};

/* NV3's scaled image from memory (37h): 77h's methods, NV1's binds from the TNT2 on (188h pattern 18h, 18Ch ROP,
   190h beta, 194h destination surface 58h), OPERATION 0-2 at 304h and FORMAT 1-6 (envytools' Sifm with is_new
   false). */
const nv_class_t nv1_sifm_class = {
    .id               = NV3_SIFM_CLASS,
    .format           = NV_FORMAT_SCALED,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0, 0x1ffc },
    .context          = { 0x188, 0x194 },
    .context_slots    = nv3_context_slots_gdi,
    .operation_method = 0x304,
    .method           = nv_scaled_method,
    .report           = nv_scaled_report
};

/* NV5's scaled image from memory: 77h's with the colour conversion (02FCh) of NV10's 89h. */
const nv_class_t nv_sifm63_class = {
    .id                = NV5_SIFM_CLASS,
    .format            = NV_FORMAT_SCALED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x188, 0x194 },
    .context_slots     = nv4_context_slots_gdi,
    .conversion_method = 0x2fc,
    .operation_method  = 0x304,
    .method            = nv_scaled_method,
    .report            = nv_scaled_report
};

const nv_class_t nv10_sifm89_class = {
    .id                = NV10_SIFM_CLASS,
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
