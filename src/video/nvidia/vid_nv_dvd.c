/*
 * 86Box NVIDIA NV4 to NV15 DVD subpicture (classes 38h and 88h). Both draw with a TRANSPARENT overlay picture, which
 * has nothing to blend: the input image's rows scaled. The overlay blends, horizontal scaling and a format change
 * between input and output are not drawn yet, and wait.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

/* The 4:2:2 pixels, taken as their pairs of four bytes, so columns do not scale; a point takes the nearest pixel. Rows
   are interpolated as class 77h's bilinear does, with its centre origin. A draw without the output surface bound, or
   with a format, pitch, size or point the methods take only as a data error, is taken and draws nothing; envytools
   leaves the draw untested. Returns 0 for one the model does not draw. */
static int
nv_dvd_draw(nv_t *d, unsigned subchannel)
{
    const nv_dvd_state_t *dvd       = &d->graph.dvd;
    const int             in_x      = ((int16_t) dvd->in_point + 8) >> 4;
    const uint32_t        in_color  = dvd->in_format >> 16;
    const uint32_t        out_color = dvd->out_format >> 16;
    const uint32_t        overlay   = dvd->overlay_format >> 16;
    const int             out_x     = (int16_t) dvd->out_point;
    const int             out_y     = (int16_t) (dvd->out_point >> 16);
    const int             width     = (int) (dvd->out_size & 0xffff);

    if (!(nv_pgraph_valid(d) & 0x10) || in_color < 1 || in_color > 2 || out_color < 1 || out_color > 2 || overlay < 1 ||
        overlay > 3 || ((out_x | width) & 1) || !(dvd->in_format & 0xffff) || !(dvd->out_format & 0xffff) ||
        (dvd->in_size & 0xffff) < 2 || !(dvd->in_size >> 16))
        return 1;
    if (overlay != 3 || out_color != in_color || dvd->in_du_dx != 0x100000 || (in_x & 1) || out_x < 0 || out_y < 0)
        return 0;

    nv_2d_scaled_t scaled = {
        .dma    = nv_pgraph_object(d, subchannel)[2] & 0xffff,
        .offset = dvd->in_offset,
        .pitch  = dvd->in_format & 0xffff,
        .format = 0xd, /* the pairs' bytes as they are */
        .bytes  = 4,
        .width  = (dvd->in_size & 0xffff) / 2,
        .height = dvd->in_size >> 16,
        .filter = 1,
        .u      = in_x / 2 * 0x100000ll,
        .v      = (int16_t) (dvd->in_point >> 16) * 0x10000ll,
        .du     = 0x100000,
        .dv     = (int32_t) dvd->in_dv_dy,
        .rect   = { out_x / 2, out_y, (out_x + width) / 2, out_y + (int) (dvd->out_size >> 16) },
        .image  = { .combine = { .mode = NV_2D_ROP, .rop = 0xcc }, .pixels = NV_2D_PIXELS_A8R8G8B8 },
    };
    nv_surface_linear(d, 4, 4, &scaled.image.surface);
    scaled.image.surface.offset = dvd->out_offset;
    scaled.image.surface.pitch  = dvd->out_format & 0xffff;
    return nv_2d_scaled(d, &scaled);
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

/* The values PGRAPH takes without a data error (envytools' hwtest pgraph_class_sifm.cc and MthdSurfOffset); it stores
   any other all the same. */
static int
nv_dvd_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_dvd_state_t *dvd = &d->graph.dvd;

    switch (method) {
        case NV4_DVD_IMAGEOUT_POINT: /* an even x */
            nv_dvd_check(d, !(data & 1));
            dvd->out_point = data;
            return 1;
        case NV4_DVD_IMAGEOUT_SIZE: /* an even width */
            nv_dvd_check(d, !(data & 1));
            dvd->out_size = data;
            return 1;
        case NV4_DVD_IMAGEOUT_FORMAT: /* a color format 1-2, a nonzero pitch, aligned to 32 bytes on 38h, 64 on 88h */
            nv_dvd_check(d, (data >> 16) >= 1 && (data >> 16) <= 2 && (data & 0xffff) &&
                            !(data & (cls->id == NV10_DVD_SUBPICTURE_CLASS ? 0x3fu : 0xe01fu)));
            dvd->out_format = data;
            return 1;
        case NV4_DVD_IMAGEOUT_OFFSET: /* aligned to 32 bytes */
            nv_dvd_check(d, !(data & 0x1f));
            dvd->out_offset = data;
            return 1;
        case NV4_DVD_IMAGEIN_DELTA_DU_DX: dvd->in_du_dx = data; return 1;
        case NV4_DVD_IMAGEIN_DELTA_DV_DY: dvd->in_dv_dy = data; return 1;
        case NV4_DVD_IMAGEIN_SIZE:
        case NV4_DVD_OVERLAY_SIZE:
            nv_dvd_check(d, nv_dvd_size_valid(data));
            if (method == NV4_DVD_IMAGEIN_SIZE)
                dvd->in_size = data;
            return 1;
        case NV4_DVD_IMAGEIN_FORMAT:
        case NV4_DVD_OVERLAY_FORMAT:
            nv_dvd_check(d, nv_dvd_format_valid(cls, method == NV4_DVD_OVERLAY_FORMAT, data));
            if (method == NV4_DVD_IMAGEIN_FORMAT)
                dvd->in_format = data;
            else
                dvd->overlay_format = data;
            return 1;
        case NV4_DVD_IMAGEIN_OFFSET: dvd->in_offset = data; return 1;
        case NV4_DVD_IMAGEIN_POINT: dvd->in_point = data; return 1;
        case NV4_DVD_OVERLAY_DELTA_DU_DX:
        case NV4_DVD_OVERLAY_DELTA_DV_DY:
        case NV4_DVD_OVERLAY_OFFSET:
            return 1; /* the overlay picture, which nothing is blended from */
        case NV4_DVD_OVERLAY_POINT: return nv_dvd_draw(d, subchannel);
        default: return nv_dvd_bind(d, cls, subchannel, method, data);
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
