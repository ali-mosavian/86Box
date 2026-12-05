/*
 * 86Box NVIDIA NV10 and NV15 texture upload (class 7Bh).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

/* Draws the packets held. */
static void
nv10_tfc_settle(nv_t *d)
{
    nv_tfc_state_t *tfc = &d->graph.tfc;
    if (tfc->held_packets) {
        nv_2d_texels(d, &tfc->held, nv_image_cursor(d), tfc->packets, tfc->held_packets);
        tfc->held_packets = 0;
    }
}

/* Holds a packet, and draws the packets held once they complete a row. A packet with a texel past the surface is
   drawn alone, after those held, and refused there. */
static int
nv10_tfc_hold(nv_t *d, uint64_t packet)
{
    nv_tfc_state_t *tfc = &d->graph.tfc;
    nv_2d_cursor_t *cursor = nv_image_cursor(d);
    const unsigned per = 8 / tfc->held.source_bytes;
    nv_2d_cursor_t at = *cursor;
    nv_2d_cursor_advance(&at, (uint64_t) tfc->held_packets * per);
    if (!nv_2d_texels_inside(d, &tfc->held, &at, per)) {
        nv10_tfc_settle(d);
        return nv_2d_texels(d, &tfc->held, cursor, &packet, 1);
    }
    tfc->packets[tfc->held_packets++] = packet;
    if (at.column + per >= (at.in_size & 0xffff) || tfc->held_packets == NV_TFC_HELD_PACKETS)
        nv10_tfc_settle(d);
    uint32_t begin, end;
    nv_2d_texels_bytes(&tfc->held, cursor, (uint64_t) tfc->held_packets * per, &begin, &end);
    nv_pgraph_hold_bytes(d, begin, end);
    return 1;
}

static int
nv10_tfc_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_tfc_state_t *tfc = &d->graph.tfc;
    nv_2d_cursor_t *cursor = nv_image_cursor(d);
    // The class's state cannot change while it holds packets: anything else settles them first.
    if (method >= NV10_TFC_COLOR && tfc->held_packets) {
        if (!(method & 4)) {
            tfc->low = data;
            return 1;
        }
        return nv10_tfc_hold(d, tfc->low | ((uint64_t) data << 32));
    }
    switch (method) {
        case NV10_TFC_POINT:
            cursor->point = data;
            return 1;
        case NV10_TFC_SIZE:
            cursor->in_size = data;
            cursor->column = cursor->row = 0;
            return 1;
        case NV10_TFC_CLIP_HORIZONTAL:
        case NV10_TFC_CLIP_VERTICAL:
            tfc->clip[(method - NV10_TFC_CLIP_HORIZONTAL) >> 2] = data;
            return 1;
        default:
            if (method < NV10_TFC_COLOR)
                return 0;
            break;
    }

    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const int swizzled = (context_a & 0x4000) != 0;
    const unsigned surface_format = (nv_surface_formats(d) >> (swizzled ? 20 : 0)) & 0xf;
    // Texels are stored as given: COLOR_FORMAT R5G6B5, A1R5G5B5, X1R5G5B5 (codes Ah, 6, 7) carry 16 bits, A8R8G8B8 and
    // X8R8G8B8 (Dh, Eh) 32, into a surface of Y8, a 16-bit format (2, 3, 5, 6) or a 32-bit one (7, 9-Dh).
    static const uint8_t surface_bytes[16] = { 0, 1, 2, 2, 0, 2, 2, 4, 0, 4, 4, 4, 4, 4, 0, 0 };
    const unsigned source_bytes =
        (format == NV_COLOR_R5G6B5 || format == NV_COLOR_A1R5G5B5 || format == NV_COLOR_X1R5G5B5) ? 2
        : (format == NV_COLOR_A8R8G8B8 || format == NV_COLOR_X8R8G8B8)                            ? 4
                                                                                                    : 0;
    const unsigned dest_bytes = surface_bytes[surface_format];
    const unsigned validity = swizzled ? 0x20 : 0x101;
    if (!nv_ctx_can_draw(d, context_a, 0x02000000, validity, format))
        return 1;
    if (!source_bytes || !dest_bytes || (dest_bytes != 1 && dest_bytes != source_bytes))
        return 0;

    if (!(method & 4)) {
        tfc->low = data;
        return 1;
    }
    nv_2d_texels_t *texels = &tfc->held;
    *texels = (nv_2d_texels_t) {
        .source_bytes = source_bytes,
        .clip         = {
            .left   = tfc->clip[0] & 0xffff,
            .top    = tfc->clip[1] & 0xffff,
            .right  = (tfc->clip[0] & 0xffff) + (tfc->clip[0] >> 16),
            .bottom = (tfc->clip[1] & 0xffff) + (tfc->clip[1] >> 16),
        },
    };
    if (swizzled)
        nv_surface_swizzled(d, dest_bytes, &texels->surface);
    else
        nv_surface_linear(d, 0, dest_bytes, &texels->surface);
    const nv_2d_surface_t *surface = &texels->surface;
    const uint64_t texels_bytes = ((uint64_t) 1 << surface->log_width << surface->log_height) * dest_bytes;
    const uint64_t end = (uint64_t) surface->limit + 1;
    if (surface->base > d->svga.vram_mask || surface->offset >= end ||
        (swizzled && (surface->offset + texels_bytes > end ||
                      surface->base + surface->offset + texels_bytes > (uint64_t) d->svga.vram_mask + 1)))
        return 0;
    if (!(cursor->in_size & 0xffff))
        return 1;
    nv_pgraph_hold(d, subchannel, 0x400, 0x1ffc, nv10_tfc_settle);
    return nv10_tfc_hold(d, tfc->low | ((uint64_t) data << 32));
}

/* Texels draw only through gfx3d: on a host GPU no method gives VRAM back. */
const nv_class_t nv10_tfc_class = {
    .id                = NV10_TEXUPLOAD_CLASS,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_WAIT_IDLE | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x184,
    .conversion_method = 0x2fc,
    .method            = nv10_tfc_method
};
