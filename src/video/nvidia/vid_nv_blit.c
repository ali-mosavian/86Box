/*
 * 86Box NVIDIA NV4 to NV15 image blit (classes 5Fh and 9Fh).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

static int
nv_blit_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x300 || method == 0x304) {
        graph->blit_position[method == 0x300 ? 1 : 0] = data;
        return 1;
    }
    if (method != 0x308)
        return 0;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned formats = graph->surface_format & 0xff;
    const int wide = d->chip->graph_2d_formats;
    const unsigned bytes_per_pixel = wide && formats == 0x11 ? 1 :
                                     wide && (formats == 0x77 || formats == 0xcc || formats == 0xdd) ? 4 : 2;
    nv_2d_combine_t combine;
    nv_2d_blit_t blit;
    nv_ctx_combine(d, context_a, &combine);
    nv_ctx_color_key(d, context_a, bytes_per_pixel, &blit.key);
    const unsigned rop = combine.rop;
    const int keyed = blit.key.enabled;
    if (!(context_a & nv_surface_2d_bound_mask(d)) || (context_a & 0x4000) ||
        (operation != 0 && operation != 1 && operation != 3) ||
        (!d->chip->graph_2d_rop3 && (rop >> 4) != (rop & 0xf)) ||
        (formats != 0x55 && bytes_per_pixel == 2 && !(formats == 0x66 && rop == 0xcc && !keyed)) ||
        (graph->context_valid & 0x303) != 0x303)
        return 0;

    nv_surface_2d(d, 0, bytes_per_pixel, &blit.destination);
    nv_surface_2d(d, 1, bytes_per_pixel, &blit.source);
    nv_2d_rect_t clip;
    nv_ctx_clip(d, &clip);
    const nv_2d_surface_t *surfaces[2] = { &blit.destination, &blit.source };
    const int clip_min[2] = { clip.left, clip.top };
    const int clip_max[2] = { clip.right, clip.bottom };
    int coords[2][2], lengths[2];
    for (unsigned axis = 0; axis < 2; axis++) {
        int first = 0;
        int end = (uint16_t) (data >> (axis * 16));
        for (unsigned surface = 0; surface < 2; surface++) {
            const int coord = (int16_t) (graph->blit_position[surface] >> (axis * 16));
            coords[surface][axis] = coord;
            if (coord < -first)
                first = -coord;
            if (axis == 0) {
                const int available = (int) (surfaces[surface]->pitch / bytes_per_pixel) - coord;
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

    blit.x = coords[0][0];
    blit.y = coords[0][1];
    blit.source_x = coords[1][0];
    blit.source_y = coords[1][1];
    blit.width = lengths[0];
    blit.height = lengths[1];
    blit.rop = rop;
    blit.pattern = combine.pattern;
    blit.rgb565 = formats == 0x55;
    return nv_2d_blit(d, &blit);
}

const nv_class_t nv4_blit_class = {
    .id       = 0x5f,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method   = nv_blit_method
};

const nv_class_t nv10_blit_class = {
    .id               = 0x5f,
    .rules            = NV_CLASS_NOTIFY_DMA,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x19c,
    .software         = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method           = nv_blit_method
};

const nv_class_t nv15_blit_class = {
    .id               = 0x9f,
    .flip_base        = 8,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FLIP_HEAD | NV_CLASS_WAIT_IDLE,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x19c,
    .context          = { 0x184, 0x198 },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x2fc,
    .method           = nv_blit_method
};
