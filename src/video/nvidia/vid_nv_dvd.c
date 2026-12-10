/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 DVD subpicture (classes 38h and 88h): the
 *          input image scaled into the output, in either 4:2:2 order, and
 *          an overlay picture of format 1 or 2 scaled and blended over it
 *          by its alpha; format 3 (TRANSPARENT) blends nothing.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "vid_nv.h"

/* Where the class keeps each method's value, as envytools' hwtest maps them (pgraph_class_sifm.cc, Dvd::mthds), from
   400000h: IMAGEOUT_POINT's X at vertex 0's X and its Y at vertex 4's, SIZE as vertex 1 (X the right edge, Y the
   height); the input's DU_DX in SOURCE_COLOR (MISC32_0) and the overlay's in MISC32_3, the input's DV_DY at vertex 3's
   Y and the overlay's at its X; the input's width in MISC24_0, each SIZE as width | height << 11 in MISC24_1 and _2;
   the points in MISC32_1 and _2, the input's Y again at vertex 2's Y; the pitches in DMA_PITCH's halves, the offsets
   in DMA_OFFSET 0 and 1 and the colour formats in DVD_FORMAT, which follows DMA_PITCH; IMAGEOUT's pitch, offset and
   format as surface 4's. NVIDIA's resource managers save every one of them with a channel and write it back when it
   returns (nvHalGrUnloadChannelContext_NV04 and _NV10), so a channel switched out mid-setup draws its own picture. */
enum {
    NV_DVD_OUT_X          = 0x400,
    NV_DVD_OUT_RIGHT      = 0x404,
    NV_DVD_OVERLAY_DV     = 0x40c,
    NV_DVD_OUT_HEIGHT     = 0x484,
    NV_DVD_IN_Y           = 0x488,
    NV_DVD_IN_DV          = 0x48c,
    NV_DVD_OUT_Y          = 0x490,
    NV_DVD_IN_DU          = 0x50c,
    NV_DVD_IN_WIDTH       = 0x510,
    NV_DVD_IN_SIZE        = 0x570,
    NV_DVD_OVERLAY_SIZE   = 0x574,
    NV_DVD_IN_POINT       = 0x57c,
    NV_DVD_OVERLAY_POINT  = 0x580,
    NV_DVD_OVERLAY_DU     = 0x584,
    NV_DVD_IN_OFFSET      = 0x1000,
    NV_DVD_OVERLAY_OFFSET = 0x1004,
    NV_DVD_OUT_PITCH      = NV4_PGRAPH_SURF_PITCH + 4 * 4,
};

/* DVD_FORMAT: the input's colour format in bits 5:0 (12h V8YB8U8YA8, 13h YB8V8YA8U8), the overlay's FORMAT in 9:8. */
static uint32_t
nv_dvd_format_register(const nv_t *d)
{
    return d->chip->graph_dma_pitch + 4;
}

/* A picture's FORMAT colour (1 V8YB8U8YA8, 2 YB8V8YA8U8, else 0) as the input's DVD_FORMAT bits or IMAGEOUT's surface
   format code (0Eh, 0Fh) keep it: the format, less `base`, plus 1. */
static unsigned
nv_dvd_color(uint32_t kept, uint32_t base)
{
    return kept == base || kept == base + 1 ? kept - base + 1 : 0;
}

/* IMAGEOUT's 4:2:2 order, which the draw stores Y, U and V in as the input's filter gives them. */
static const nv_2d_pixel_t nv_dvd_out[2] = {
    { .format = GFX3D_FMT_YUYV, .convert = GFX3D_CONVERT_YUV_FILTERED },
    { .format = GFX3D_FMT_UYVY, .convert = GFX3D_CONVERT_YUV_FILTERED },
};

/* A 6-bit value widened to 8 bits by its top bits again. */
static uint32_t
nv_dvd_widen6(uint32_t value)
{
    return (value << 2) | (value >> 4);
}

/* Pixel `i` of an overlay row of FORMAT 1 (A8V8U8Y8, a word a pixel) or 2 (A4V6YB6A4U6YA6, a word a pair: the first
   pixel's Y and alpha in the low half with U, the second's in the high half with V, by the name's order, which no
   source confirms) as gfx3d's AYUV8888, the 6-bit values and 4-bit alphas widened by their top bits again. */
static uint32_t
nv_dvd_overlay_texel(const uint8_t *row, unsigned format, unsigned i)
{
    const uint8_t *at   = row + 4 * (format == 1 ? i : i / 2);
    const uint32_t word = at[0] | at[1] << 8 | at[2] << 16 | (uint32_t) at[3] << 24;
    if (format == 1)
        return (word & 0xff00ff00u) | (word & 0xff) << 16 | ((word >> 16) & 0xff);
    const uint32_t half = (i & 1) ? word >> 16 : word & 0xffff;
    return ((half >> 12) & 0xf) * 0x11000000u | nv_dvd_widen6(half & 0x3f) << 16 | nv_dvd_widen6((word >> 6) & 0x3f) << 8 | nv_dvd_widen6((word >> 22) & 0x3f);
}

/* The overlay picture of FORMAT 1 or 2 blended over `rect` of IMAGEOUT by its alpha through `image`, sampled as the
   input is: output pixel (x, y) at (x0 + x × DU_DX, y0 + y × DV_DY) of the overlay's own, bilinear, held to the picture.
   Returns 0 when its DMA object or memory cannot be read. */
static int
nv_dvd_blend_overlay(nv_t *d, unsigned subchannel, const nv_2d_image_t *image, const nv_2d_rect_t *rect,
                     unsigned format)
{
    const uint32_t size      = nv_pgraph_register(d, NV_DVD_OVERLAY_SIZE);
    const uint32_t point     = nv_pgraph_register(d, NV_DVD_OVERLAY_POINT);
    const uint32_t offset    = nv_pgraph_register(d, NV_DVD_OVERLAY_OFFSET);
    const uint32_t pitch     = nv_pgraph_register(d, d->chip->graph_dma_pitch) >> 16;
    const unsigned width     = size & 0x7ff;
    const unsigned height    = (size >> 11) & 0x7ff;
    const unsigned row_bytes = width * (format == 1 ? 4 : 2);
    const int64_t  v         = (int16_t) (point >> 16) * 0x10000ll;
    nv_dma_t       dma;

    if (!width || !height)
        return 1;
    if (!nv_dma_load(d, nv_pgraph_object(d, subchannel)[2] >> 16, &dma))
        return 0;
    uint32_t *texels = malloc((size_t) width * height * 4);
    uint8_t  *row    = malloc(row_bytes);
    int       read   = texels && row;
    for (unsigned y = 0; read && y < height; y++) {
        read = nv_dma_read(d, &dma, (uint64_t) offset + (uint64_t) y * pitch, row, row_bytes);
        for (unsigned x = 0; read && x < width; x++)
            texels[y * width + x] = nv_dvd_overlay_texel(row, format, x);
    }
    if (read) {
        const gfx3d_memory_t   memory   = { (uint8_t *) texels, width * height * 4 };
        const nv_2d_resample_t resample = {
            .image   = *image,
            .texels  = &memory,
            .pitch   = width * 4,
            .format  = GFX3D_FMT_AYUV8888,
            .convert = GFX3D_CONVERT_YUV_FILTERED,
            .filter  = GFX3D_FILTER_LINEAR,
            .round   = 1,
            .rect    = *rect,
            .src_x   = ((int16_t) point + 8) >> 4,
            .src_y   = (int) (v >> 20),
            .x       = { 0,                        nv_pgraph_register(d, NV_DVD_OVERLAY_DU), 0x100000, (int32_t) width - 1, 1 },
            .y       = { (uint32_t) (v & 0xfffff), nv_pgraph_register(d, NV_DVD_OVERLAY_DV), 0x100000,
                        (int32_t) height - 1,                                                                               1 },
        };
        nv_2d_resample(d, &resample);
    }
    free(row);
    free(texels);
    return read;
}

/* Output pixel (x, y) takes IMAGEIN's Y at (x0 + x × DU_DX, y0 + y × DV_DY), and its pair the U and V of the input's
   pairs at half its first pixel's x, each filtered bilinear as class 77h's centre origin does; x0 is IMAGEIN_POINT's
   x rounded to a pixel, y0 its y. They are stored in IMAGEOUT's 4:2:2 order, and an overlay of format 1 or 2 is
   blended over them by its alpha (XP 29.57's vppSubPictureEx sends format 1, which nvAlphaBlendCombination sets,
   or 2). A negative IMAGEOUT point is clipped at the surface's origin, as SIFM's is: the two take it through one
   method (envytools' MthdSifmXy, which stores it with its clip status). A draw without the output surface bound,
   or with a format, pitch, size or point the methods take only as a data error, is taken and draws nothing; envytools
   leaves the draw untested. Returns 0 when the input or overlay cannot be read. */
static int
nv_dvd_draw(nv_t *d, unsigned subchannel)
{
    const uint32_t  dvd_format = nv_pgraph_register(d, nv_dvd_format_register(d));
    const uint32_t  pitches    = nv_pgraph_register(d, d->chip->graph_dma_pitch);
    const uint32_t  in_point   = nv_pgraph_register(d, NV_DVD_IN_POINT);
    const uint32_t  in_size    = nv_pgraph_register(d, NV_DVD_IN_SIZE);
    const unsigned  in_width   = nv_pgraph_register(d, NV_DVD_IN_WIDTH) & 0xffff;
    const unsigned  in_height  = (in_size >> 11) & 0x7ff;
    const unsigned  in_color   = nv_dvd_color(dvd_format & 0x3f, 0x12);
    const unsigned  out_color  = nv_dvd_color((nv_surface_formats(d) >> 16) & 0xf, 0xe);
    const unsigned  overlay    = (dvd_format >> 8) & 3;
    const int       in_x       = ((int16_t) in_point + 8) >> 4;
    const int       out_x      = (int32_t) nv_pgraph_register(d, NV_DVD_OUT_X);
    const int       out_y      = (int32_t) nv_pgraph_register(d, NV_DVD_OUT_Y);
    const int       width      = (int32_t) nv_pgraph_register(d, NV_DVD_OUT_RIGHT) - out_x;
    const int       height     = (int32_t) nv_pgraph_register(d, NV_DVD_OUT_HEIGHT);
    nv_2d_surface_t out;

    nv_surface_linear(d, 4, 2, &out);
    if (!(nv_pgraph_valid(d) & 0x10) || !in_color || !out_color || !overlay || ((out_x | width) & 1) || !(pitches & 0xffff) || !out.pitch || in_width < 2 || !in_height)
        return 1;

    nv_2d_scaled_t scaled = {
        .dma    = nv_pgraph_object(d, subchannel)[2] & 0xffff,
        .offset = nv_pgraph_register(d, NV_DVD_IN_OFFSET),
        .pitch  = pitches & 0xffff,
        .format = in_color == 1 ? NV_COLOR_V8YB8U8YA8 : NV_COLOR_YB8V8YA8U8,
        .bytes  = 2,
        .width  = in_width,
        .height = in_height,
        .filter = 1,
        .u      = in_x * 0x100000ll,
        .v      = (int16_t) (in_point >> 16) * 0x10000ll,
        .du     = (int32_t) nv_pgraph_register(d, NV_DVD_IN_DU),
        .dv     = (int32_t) nv_pgraph_register(d, NV_DVD_IN_DV),
        .rect   = { out_x, out_y, out_x + width, out_y + height },
        .image  = { .surface = out, .combine = { .mode = NV_2D_ROP, .rop = 0xcc }, .pixel = &nv_dvd_out[out_color - 1] },
    };
    if (!nv_2d_scaled(d, &scaled))
        return 0;
    if (overlay == 3)
        return 1;
    scaled.image.combine = (nv_2d_combine_t) { .mode = NV_2D_BETA, .beta = 0xff };
    return nv_dvd_blend_overlay(d, subchannel, &scaled.image, &scaled.rect, overlay);
}

static int
nv_dvd_bind(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case NV4_DVD_DMA_OVERLAY:
        case NV4_DVD_DMA_IMAGEIN:
            nv_bind_dma(d, subchannel, method == NV4_DVD_DMA_OVERLAY ? NV_BIND_DMA_B : NV_BIND_DMA_A, 2, data);
            return 1;
        case NV4_DVD_DMA_IMAGEOUT:
            nv_surface_bind(d, 4, 3, (cls->rules & NV_CLASS_ALIGN64) ? 63 : 31, data);
            return 1;
        default:
            return 0;
    }
}

/* A data error for a value that is not `valid`. */
static void
nv_dvd_check(nv_t *d, int valid)
{
    if (!valid)
        nv_pgraph_data_error(d);
}

/* The input or overlay picture's SIZE (envytools' MthdSifmSrcSize): an even width and a height, each nonzero and below
   800h. */
static int
nv_dvd_size_valid(uint32_t value)
{
    return !(value & 0xf800f801u) && (value & 0xffff) && (value >> 16);
}

/* The input (`overlay` 0) or overlay picture's FORMAT (MthdDvdSrcFormat): a color format 1-2, the overlay's 1-3, and
   pitch bits 15:13 clear but on 88h's input. */
static int
nv_dvd_format_valid(const nv_class_t *cls, int overlay, uint32_t value)
{
    const unsigned format = value >> 16;
    return format && format <= (overlay ? 3u : 2u)
        && !((value & 0xe000) && (cls->id == NV4_DVD_SUBPICTURE_CLASS || overlay));
}

/* Sets the `bits` of register `addr` from `value`. */
static void
nv_dvd_set_bits(nv_t *d, uint32_t addr, uint32_t bits, uint32_t value)
{
    nv_pgraph_set_register(d, addr, (nv_pgraph_register(d, addr) & ~bits) | (value & bits));
}

/* The values PGRAPH takes without a data error (envytools' hwtest pgraph_class_sifm.cc and MthdSurfOffset); it stores
   any other all the same, where Dvd::mthds puts it. */
static int
nv_dvd_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    const int      overlay = method >= NV4_DVD_OVERLAY_DELTA_DU_DX && method <= NV4_DVD_OVERLAY_POINT;
    const unsigned format  = data >> 16;

    switch (method) {
        case NV4_DVD_IMAGEOUT_POINT: /* an even x */
            nv_dvd_check(d, !(data & 1));
            nv_pgraph_set_register(d, NV_DVD_OUT_X, (int16_t) data);
            nv_pgraph_set_register(d, NV_DVD_OUT_Y, (int16_t) (data >> 16));
            return 1;
        case NV4_DVD_IMAGEOUT_SIZE: /* an even width */
            nv_dvd_check(d, !(data & 1));
            nv_pgraph_set_register(d, NV_DVD_OUT_RIGHT, nv_pgraph_register(d, NV_DVD_OUT_X) + (data & 0xffff));
            nv_pgraph_set_register(d, NV_DVD_OUT_HEIGHT, data >> 16);
            return 1;
        case NV4_DVD_IMAGEOUT_FORMAT: /* a color format 1-2, a nonzero pitch, aligned to 32 bytes on 38h, 64 on 88h */
            nv_dvd_check(d, format >= 1 && format <= 2 && (data & 0xffff) && !(data & (cls->id == NV10_DVD_SUBPICTURE_CLASS ? 0x3fu : 0xe01fu)));
            nv_pgraph_set_register(d, NV_DVD_OUT_PITCH, data & 0xffff);
            nv_dvd_set_bits(d, NV4_PGRAPH_SURF_FORMAT, 0xf0000, (format & 0xf) == 1 ? 0xe0000 : (format & 0xf) == 2 ? 0xf0000
                                                                                                                    : 0);
            return 1;
        case NV4_DVD_IMAGEOUT_OFFSET: /* aligned to 32 bytes */
            nv_surface_offset(d, 4, 0x1f, data);
            return 1;
        case NV4_DVD_IMAGEIN_DELTA_DU_DX:
        case NV4_DVD_OVERLAY_DELTA_DU_DX:
            nv_pgraph_set_register(d, overlay ? NV_DVD_OVERLAY_DU : NV_DVD_IN_DU, data);
            return 1;
        case NV4_DVD_IMAGEIN_DELTA_DV_DY:
        case NV4_DVD_OVERLAY_DELTA_DV_DY:
            nv_pgraph_set_register(d, overlay ? NV_DVD_OVERLAY_DV : NV_DVD_IN_DV, data);
            return 1;
        case NV4_DVD_IMAGEIN_SIZE:
        case NV4_DVD_OVERLAY_SIZE:
            nv_dvd_check(d, nv_dvd_size_valid(data));
            if (!overlay)
                nv_pgraph_set_register(d, NV_DVD_IN_WIDTH, data & 0xffff);
            nv_pgraph_set_register(d, overlay ? NV_DVD_OVERLAY_SIZE : NV_DVD_IN_SIZE,
                                   (data & 0x7ff) | ((data >> 16) & 0x7ff) << 11);
            return 1;
        case NV4_DVD_IMAGEIN_FORMAT:
        case NV4_DVD_OVERLAY_FORMAT:
            nv_dvd_check(d, nv_dvd_format_valid(cls, overlay, data));
            nv_dvd_set_bits(d, d->chip->graph_dma_pitch, 0xffffu << (16 * overlay), data << (16 * overlay));
            if (overlay)
                nv_dvd_set_bits(d, nv_dvd_format_register(d), 0x300, (format & 3) << 8);
            else
                nv_dvd_set_bits(d, nv_dvd_format_register(d), 0x3f, (format & 3) == 1 ? 0x12 : (format & 3) == 2 ? 0x13
                                                                                                                 : 0);
            return 1;
        case NV4_DVD_IMAGEIN_OFFSET:
        case NV4_DVD_OVERLAY_OFFSET:
            nv_pgraph_set_register(d, overlay ? NV_DVD_OVERLAY_OFFSET : NV_DVD_IN_OFFSET, data);
            return 1;
        case NV4_DVD_IMAGEIN_POINT:
            nv_pgraph_set_register(d, NV_DVD_IN_POINT, data);
            nv_pgraph_set_register(d, NV_DVD_IN_Y, data & 0xffff0000u);
            return 1;
        case NV4_DVD_OVERLAY_POINT:
            nv_pgraph_set_register(d, NV_DVD_OVERLAY_POINT, data);
            return nv_dvd_draw(d, subchannel);
        default:
            return nv_dvd_bind(d, cls, subchannel, method, data);
    }
}

/* The source is read through the DMA engine, as class 77h's. */
const nv_class_t nv_dvd_class = {
    .id     = NV4_DVD_SUBPICTURE_CLASS,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_dvd_method
};

/* NV10's: 38h's methods, WAIT_FOR_IDLE and the NV10 surface alignment (envytools' pgraph_class_sifm.cc). */
const nv_class_t nv10_dvd_class = {
    .id     = NV10_DVD_SUBPICTURE_CLASS,
    .rules  = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64 | NV_CLASS_WAIT_IDLE,
    .method = nv_dvd_method
};
