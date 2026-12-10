/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 scaled image from memory (SIFM).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The scaled image's parameters, from the registers its methods set (envytools' pgraph_class_sifm.cc). */
typedef struct {
    int32_t  out_x, out_y, out_width, out_height; /* vertex 0's X and 4's Y; vertex 1 the far X and the height */
    int32_t  du, dv;                              /* MISC32_0 and vertex 3's Y */
    unsigned width, height;                       /* MISC24_0 and MISC24_1 bits 21:11 */
    unsigned pitch, center, filter;               /* DMA_PITCH bits 15:0, SIFM_MODE bits 17:16 = 1 and bit 24 */
    uint32_t offset;                              /* DMA_OFFSET_0 */
} nv_scaled_params_t;

static nv_scaled_params_t
nv_scaled_params(nv_t *d)
{
    const int32_t *out  = nv_xy_vertex(d, 0);
    const int32_t *far  = nv_xy_vertex(d, 1);
    const uint32_t mode = nv_m2mf_dma(d, NV_M2MF_SIFM_MODE);
    return (nv_scaled_params_t) {
        .out_x      = out[0],
        .out_y      = nv_xy_vertex(d, 4)[1],
        .out_width  = far[0] - out[0],
        .out_height = far[1],
        .du         = (int32_t) nv_xy_misc32(d, 0),
        .dv         = nv_xy_vertex(d, 3)[1],
        .width      = nv_xy_misc24(d, 0) & 0xffff,
        .height     = (nv_xy_misc24(d, 1) >> 11) & 0x7ff,
        .pitch      = nv_m2mf_dma(d, NV_M2MF_PITCH) & 0xffff,
        .center     = ((mode >> 16) & 3) == 1,
        .filter     = (mode >> 24) & 1,
        .offset     = nv_m2mf_dma(d, NV_M2MF_OFFSET_0),
    };
}

static int
nv4_scaled_upload(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t point)
{
    const nv_scaled_params_t image         = nv_scaled_params(d);
    const uint32_t           context_a     = nv_pgraph_object(d, subchannel)[0];
    const uint32_t           context_b     = nv_pgraph_object(d, subchannel)[1];
    const unsigned           source_format = (context_b >> 8) & 0x3f;
    const int                native        = cls->rules & NV_CLASS_NATIVE_IFC;
    const int                yuv           = source_format == NV_COLOR_V8YB8U8YA8 || source_format == NV_COLOR_YB8V8YA8U8;
    const int                sixteen       = source_format == NV_COLOR_A1R5G5B5 || source_format == NV_COLOR_X1R5G5B5 || source_format == NV_COLOR_R5G6B5;
    const int                luma          = source_format == NV_COLOR_Y8 || source_format == NV_COLOR_AY8;
    const unsigned           bytes         = sixteen || yuv                                          ? 2
                          : source_format == NV_COLOR_A8R8G8B8 || source_format == NV_COLOR_X8R8G8B8 ? 4
                          : luma                                                                     ? 1
                                                                                                     : 0;
    const uint32_t           surface_bound = native ? 0x02000000 : 0x01000000 | nv_surface_2d_bound_mask(d);
    // nv_ctx_image leaves the pixel format; nv_2d_resample gives gfx3d the source's own
    nv_2d_image_t  target = { .pixels = 0 };
    const uint32_t valid  = nv_ctx_image(d, context_a, &target);
    if (!nv_ctx_can_draw(d, context_a, surface_bound, valid, source_format))
        return 1;
    // A surface or a source without a format, or an image of no width or height, draws nothing.
    if (!target.surface.bytes || !bytes || !image.width || !image.height)
        return 1;

    const int    width  = nv_2d_surface_width(&target.surface);
    const int    height = target.surface.swizzled ? 1 << target.surface.log_height : 0x10000;
    nv_2d_rect_t clip;
    nv_ctx_object_clip(d, &clip);
    int left   = MAX(MAX(image.out_x, clip.left), 0);
    int top    = MAX(MAX(image.out_y, clip.top), 0);
    int right  = MIN(MIN(image.out_x + image.out_width, clip.right), width);
    int bottom = MIN(MIN(image.out_y + image.out_height, clip.bottom), height);
    if (left >= right || top >= bottom)
        return 1;

    // ORIGIN 1 samples at the centre of each pixel, any other value at its corner, as NV3's SIFM does. Bilinear
    // interpolation is relative to texel centers. Point sampling selects the nearest center with the configured
    // coordinate origin.
    const int            bias   = image.filter ? (image.center ? 0 : -0x80000) : (image.center ? 0x80000 : 0);
    const nv_2d_scaled_t scaled = {
        .dma    = nv_pgraph_object(d, subchannel)[2] & 0xffff,
        .offset = image.offset,
        .pitch  = image.pitch,
        .format = source_format,
        .bytes  = bytes,
        .width  = image.width,
        .height = image.height,
        .filter = image.filter,
        .u      = (int16_t) point * 0x10000ll + (int64_t) (left - image.out_x) * image.du + bias,
        .v      = (int16_t) (point >> 16) * 0x10000ll + (int64_t) (top - image.out_y) * image.dv + bias,
        .du     = image.du,
        .dv     = image.dv,
        .rect   = { left, top, right, bottom },
        .image  = target,
    };
    return nv_2d_scaled(d, &scaled);
}

/* The methods keep their values in the registers the resource managers save (envytools' pgraph_class_sifm.cc): the
   clip the object clip (MthdClipXy, MthdClipRect); the output point vertex 0's X and 4's Y, which starts the vertices
   again (MthdSifmXy), and its size vertex 1, the far X and the height (MthdSifmRect); the steps MISC32_0 and vertex
   3's Y (MthdSifmDuDx, MthdSifmDvDy); the source's size MISC24_0 and _1 (MthdSifmSrcSize), its pitch DMA_PITCH and
   its origin and filter SIFM_MODE (MthdSifmPitch), its offset DMA_OFFSET_0 (MthdSifmOffset); POINT MISC32_1 and
   vertex 2's Y, and it draws (MthdSifmSrcPos). */
static int
nv_scaled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case NV4_SIFM_CLIP_POINT:
            nv_ctx_set_clip(d, cls, 1, 0, data);
            return 1;
        case NV4_SIFM_CLIP_SIZE:
            nv_ctx_set_clip(d, cls, 1, 2, data);
            return 1;
        case NV4_SIFM_OUT_POINT:
            nv_xy_set_scaled_point(d, cls, data);
            nv_pgraph_set_vertex_valid(d, 0x80002u, 1u);
            return 1;
        case NV4_SIFM_OUT_SIZE:
            nv_xy_set_scaled_size(d, cls, data);
            nv_pgraph_set_vertex_valid(d, 0, 2u);
            return 1;
        case NV4_SIFM_DU_DX:
            nv_xy_set_misc32(d, 0, data);
            nv_pgraph_set_vertex_valid(d, 0, 1u << 4);
            return 1;
        case NV4_SIFM_DV_DY:
            nv_xy_vertex(d, 3)[1] = (int32_t) data;
            nv_pgraph_set_vertex_valid(d, 0, 1u << 5);
            return 1;
        case NV4_SIFM_SIZE:
            // SIZE (envytools' MthdSifmSrcSize): on 37h each side up to 400h; on the others an even width and a
            // height, each 1-7FFh. Another value is a data error and is taken.
            if (cls->id == NV3_SIFM_CLASS ? (data & 0xffff) > 0x400 || (data >> 16) > 0x400 : (data & 0xf800f801) || !(data & 0xffff) || !(data >> 16))
                nv_pgraph_data_error(d);
            nv_xy_set_misc24(d, 0, data & 0xffff);
            nv_xy_set_misc24(d, 1, (data & 0x7ff) | ((data >> 16) & 0x7ff) << 11);
            nv_pgraph_set_vertex_valid(d, 0, 1u << 9);
            return 1;
        case NV4_SIFM_FORMAT:
            // PITCH (envytools' MthdSifmPitch): the pitch in bits 15:0, ORIGIN 1-2 in bits 23:16 and FILTER 0-1 in
            // bits 31:24, of which SIFM_MODE keeps bits 17:16 and 24; 77h and 63h take pitches below 2000h. NV3's 37h
            // takes a pitch below 2000h alone and leaves ORIGIN and FILTER as they are. Another value is a data error
            // and is taken. DMA_PITCH takes the pitch in both halves.
            if (cls->id == NV3_SIFM_CLASS ? data >= 0x2000 : !(data & 0xff0000) || ((data >> 16) & 0xff) > 2 || (data >> 24) > 1 || (cls->id != NV10_SIFM_CLASS && (data & 0xe000)))
                nv_pgraph_data_error(d);
            nv_m2mf_set_dma(d, NV_M2MF_PITCH, (data & 0xffff) * 0x10001u);
            if (cls->id != NV3_SIFM_CLASS)
                nv_m2mf_set_dma(d, NV_M2MF_SIFM_MODE, data & 0x01030000u);
            nv_pgraph_set_vertex_valid(d, 0, 1u << 10);
            return 1;
        case NV4_SIFM_OFFSET:
            nv_m2mf_set_dma(d, NV_M2MF_OFFSET_0, data);
            nv_pgraph_set_vertex_valid(d, 0, 1u << 11);
            return 1;
        case NV4_SIFM_POINT:
            nv_xy_set_misc32(d, 1, data);
            nv_xy_vertex(d, 2)[1] = (int32_t) (data & 0xffff0000u);
            nv_pgraph_set_vertex_valid(d, 0, 1u << 8);
            return nv4_scaled_upload(d, cls, subchannel, data);
        default:
            return 0;
    }
}

/* What a blocked upload shows under NV4_TRACE. */
static void
nv_scaled_report(nv_t *d, unsigned channel, unsigned subchannel, unsigned method)
{
    const nv_scaled_params_t image = nv_scaled_params(d);
    nv_2d_rect_t             clip;
    nv_ctx_object_clip(d, &clip);
    if (method == NV4_SIFM_POINT)
        pclog("NV4 scaled image clip=%d,%d-%d,%d output=%d,%d %dx%d step=%08x/%08x input=%ux%u pitch %u "
              "origin %u filter %u offset %08x\n",
              clip.left, clip.top, clip.right, clip.bottom, image.out_x, image.out_y, image.out_width,
              image.out_height, image.du, image.dv, image.width, image.height, image.pitch, image.center, image.filter,
              image.offset);
}

/* An upload reads its source through the DMA engine, which synchronizes, and draws through gfx3d: on a host GPU no
   method gives VRAM back. */
const nv_class_t nv_sifm_class = {
    .id               = NV4_SIFM_CLASS,
    .format           = NV_FORMAT_SCALED,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_SWIZZLED,
    .gpu_safe         = { 0,     0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x188, 0x194  },
    .context_slots    = nv4_context_slots_gdi,
    .operation_method = 0x304,
    .xy               = NV_XY_RENDER | NV_XY_OCLIP,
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
    .gpu_safe         = { 0,     0x1ffc },
    .context          = { 0x188, 0x194  },
    .context_slots    = nv3_context_slots_gdi,
    .operation_method = 0x304,
    .xy               = NV_XY_RENDER | NV_XY_OCLIP,
    .method           = nv_scaled_method,
    .report           = nv_scaled_report
};

/* NV5's scaled image from memory: 77h's with the colour conversion (02FCh) of NV10's 89h. */
const nv_class_t nv_sifm63_class = {
    .id                = NV5_SIFM_CLASS,
    .format            = NV_FORMAT_SCALED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0,     0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x188, 0x194  },
    .context_slots     = nv4_context_slots_gdi,
    .conversion_method = 0x2fc,
    .operation_method  = 0x304,
    .xy                = NV_XY_RENDER | NV_XY_OCLIP,
    .method            = nv_scaled_method,
    .report            = nv_scaled_report
};

const nv_class_t nv10_sifm89_class = {
    .id                = NV10_SIFM_CLASS,
    .format            = NV_FORMAT_SCALED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_WAIT_IDLE | NV_CLASS_NATIVE_IFC | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0,     0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194  },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2fc,
    .operation_method  = 0x304,
    .xy                = NV_XY_RENDER | NV_XY_OCLIP,
    .method            = nv_scaled_method,
    .report            = nv_scaled_report
};
