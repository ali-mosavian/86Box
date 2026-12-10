/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 image blit (classes 1Fh, 5Fh and 9Fh).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

/* POINT_IN is vertex 0 and POINT_OUT the next, vertex 1 (envytools' Blit, MthdVtxXy); SIZE adds to both
   (MthdRect) and copies from the one to the other. */
static int
nv_blit_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method == NV3_BLIT_POINT_IN || method == NV3_BLIT_POINT_OUT) {
        nv_xy_take_point(d, cls, method == NV3_BLIT_POINT_IN ? NV_VTX_FIRST : 0, data);
        return 1;
    }
    if (method == NV15_BLIT_UNK010C && cls->id == NV15_BLIT_CLASS)
        return 1; /* envytools lists 9Fh:010Ch as an untested method without effect; the drivers never send it */
    if (method != NV3_BLIT_SIZE)
        return 0;
    nv_xy_take_size(d, cls, 0, data);
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    nv_2d_blit_t   blit      = { .pixel = NULL, .as_copied = 0 };
    nv_ctx_combine(d, context_a, &blit.combine);
    // The source is surface 1, with its DMA object and pitch.
    const uint32_t valid = nv_surface_2d_target(d, context_a, &blit.destination) | 0x202;
    nv_surface_2d_source(d, &blit.source);
    nv_ctx_color_key(d, context_a, &blit.destination, &blit.key);
    const unsigned rop = blit.combine.rop;
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, 1))
        return 1;
    if (!d->chip->graph_2d_rop3 && (rop >> 4) != (rop & 0xf))
        return 0;
    // A surface without a format draws nothing.
    if (!blit.destination.bytes || !blit.source.bytes)
        return 1;

    nv_2d_rect_t clip;
    nv_ctx_clip(d, &clip);
    const nv_2d_surface_t *surfaces[2] = { &blit.destination, &blit.source };
    const int              clip_min[2] = { clip.left, clip.top };
    const int              clip_max[2] = { clip.right, clip.bottom };
    int                    coords[2][2], lengths[2];
    for (unsigned axis = 0; axis < 2; axis++) {
        int first = 0;
        int end   = (uint16_t) (data >> (axis * 16));
        for (unsigned surface = 0; surface < 2; surface++) {
            const int coord       = nv_xy_vertex(d, !surface)[axis];
            coords[surface][axis] = coord;
            if (coord < -first)
                first = -coord;
            const nv_2d_surface_t *current = surfaces[surface];
            if (axis == 0 || current->swizzled) {
                const int available = (axis ? 1 << current->log_height : nv_2d_surface_width(current)) - coord;
                if (available < end)
                    end = available;
            }
        }
        if (context_a & 0x2000) {
            const int minimum = clip_min[axis] - coords[0][axis];
            const int maximum = clip_max[axis] - coords[0][axis];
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

    blit.x        = coords[0][0];
    blit.y        = coords[0][1];
    blit.source_x = coords[1][0];
    blit.source_y = coords[1][1];
    blit.width    = lengths[0];
    blit.height   = lengths[1];
    return nv_2d_blit(d, &blit);
}

const nv_class_t nv_blit_class = {
    .id               = NV4_BLIT_CLASS,
    .rules            = NV_CLASS_NOTIFY_DMA,
    .gpu_safe         = { 0,     0x1ffc },
    .surface2d_method = 0x19c,
    .context          = { 0x184, 0x198  },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_BLIT,
    .method           = nv_blit_method
};

/* NV1's blit (1Fh): the 5Fh methods with NV1's binds from the TNT2 on (184h chroma, 188h clip, 18Ch pattern 18h,
   190h ROP, 194h beta, 198h source surface 59h, 19Ch destination surface 58h) and OPERATION 0-2 (envytools' Blit with
   is_new false). */
const nv_class_t nv1_blit_class = {
    .id               = NV1_BLIT_CLASS,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0,     0x1ffc },
    .context          = { 0x184, 0x19c  },
    .context_slots    = nv1_context_slots_blit,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_BLIT,
    .method           = nv_blit_method
};

const nv_class_t nv15_blit_class = {
    .id               = NV15_BLIT_CLASS,
    .flip_base        = 8,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FLIP_HEAD | NV_CLASS_WAIT_IDLE,
    .gpu_safe         = { 0,     0x1ffc },
    .surface2d_method = 0x19c,
    .context          = { 0x184, 0x198  },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_BLIT,
    .method           = nv_blit_method
};
