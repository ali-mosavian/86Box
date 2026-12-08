/*
 * 86Box NVIDIA NV4 to NV15 PGRAPH XY state: the vertex RAM, XY_A and the MISC24 and MISC32 registers, where the 2D
 * classes keep their points, sizes, steps, colours and an image's progress (envytools' pgraph_state.cc and
 * pgraph_mthd_xy.cc). NVIDIA's resource managers save these words with a channel and write them back when it returns
 * (nvHalGrUnloadChannelContext_NV04 and _NV10), so each channel's drawing goes on from its own state.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Vertex `index` of the vertex RAM: X, then Y. */
int32_t *
nv_xy_vertex(nv_t *d, unsigned index)
{
    return d->graph.xy.vertex[index & 0x1f];
}

/* Sets vertex `index` from a packed point, X in bits 15:0 and Y in 31:16, each sign-extended (envytools'
   MthdVtxXy). */
void
nv_xy_set_point(nv_t *d, unsigned index, uint32_t point)
{
    int32_t *vertex = nv_xy_vertex(d, index);
    vertex[0]       = (int16_t) point;
    vertex[1]       = (int16_t) (point >> 16);
}

/* XY_A bits 31:28: the vertex a method writes next (envytools' pgraph_vtxid). */
unsigned
nv_xy_vertex_id(const nv_t *d)
{
    return d->graph.xy.xy_a >> 28;
}

void
nv_xy_set_vertex_id(nv_t *d, unsigned id)
{
    d->graph.xy.xy_a = (d->graph.xy.xy_a & 0x0fffffffu) | (id & 0xf) << 28;
}

/* MISC24_0 to _2 (400510h, 400570h, 400574h), 24 bits each. */
uint32_t
nv_xy_misc24(const nv_t *d, unsigned index)
{
    return d->graph.xy.misc24[index];
}

void
nv_xy_set_misc24(nv_t *d, unsigned index, uint32_t value)
{
    d->graph.xy.misc24[index] = value & 0xffffff;
}

/* MISC32_0 to _3 (40050Ch, 40057Ch-400584h): the solid colour, the bitmaps' set-bit colour, a scaled image's point
   and steps, and the words of a data pair. */
uint32_t
nv_xy_misc32(const nv_t *d, unsigned index)
{
    return d->graph.xy.misc32[index];
}

void
nv_xy_set_misc32(nv_t *d, unsigned index, uint32_t value)
{
    d->graph.xy.misc32[index] = value;
}

/* An image's SIZE_OUT, SIZE_IN, or both from one method (envytools' MthdIfcSize): SIZE_OUT in vertex 5 and VALID
   bits 5 and 13; SIZE_IN in vertex 3 as the width and the height negated, the counters the image's units run down,
   with the height again in vertex 7's Y, VALID bits 3 and 15 and, sent alone, the width in MISC24_0. */
void
nv_xy_set_size(nv_t *d, unsigned sizes, uint32_t size)
{
    nv_xy_state_t *xy     = &d->graph.xy;
    const int32_t  width  = size & 0xffff;
    const int32_t  height = size >> 16;
    if (sizes & NV_XY_SIZE_OUT) {
        xy->vertex[5][0] = width;
        xy->vertex[5][1] = height;
        nv_pgraph_set_vertex_valid(d, 0, 0x2020);
    }
    if (sizes & NV_XY_SIZE_IN) {
        xy->vertex[3][0] = width;
        xy->vertex[3][1] = -height;
        xy->vertex[7][1] = height;
        if (!(sizes & NV_XY_SIZE_OUT))
            xy->misc24[0] = width;
        nv_pgraph_set_vertex_valid(d, 0, 0x8008);
    }
}

/* Where a stream of `width` x `height` units, `stride` units a row, stands: vertex 3's X counts the units its row has
   left down from `width`, its Y the rows left, negated. A counter out of range, of a stream never sized, leaves it at
   its first unit or past its last row. */
void
nv_xy_progress(const nv_t *d, unsigned width, unsigned height, unsigned stride, unsigned *column, unsigned *row)
{
    const int32_t *counters = d->graph.xy.vertex[3];
    const int64_t  left     = (int64_t) width - counters[0];
    const int64_t  done     = (int64_t) height + counters[1];
    *column                 = left >= 0 && left < stride ? (unsigned) left : 0;
    *row                    = done >= 0 && done <= height ? (unsigned) done : height;
}

void
nv_xy_set_progress(nv_t *d, unsigned width, unsigned height, unsigned column, unsigned row)
{
    int32_t *counters = d->graph.xy.vertex[3];
    counters[0]       = (int32_t) width - (int32_t) column;
    counters[1]       = (int32_t) row - (int32_t) height;
}

/* The image stream vertices 3 to 7 describe: its point in vertex 4, a stretched image's 12.4 point in the high halves
   (envytools' MthdSifcXy); the size drawn in vertex 5, but for a joint size and a stretched image, whose steps vertex 5
   holds; the width in MISC24_0, or a joint size's in vertex 5's X, and the height in vertex 7's Y; the progress
   nv_xy_progress gives. */
nv_2d_cursor_t
nv_xy_cursor(const nv_t *d, unsigned form)
{
    const nv_xy_state_t *xy     = &d->graph.xy;
    const unsigned       width  = (form & NV_XY_JOINT ? (uint32_t) xy->vertex[5][0] : xy->misc24[0]) & 0xffff;
    const unsigned       height = xy->vertex[7][1] & 0xffff;
    const unsigned       shift  = form & NV_XY_STRETCHED ? 16 : 0;
    nv_2d_cursor_t       cursor = {
              .point   = ((uint32_t) xy->vertex[4][0] >> shift & 0xffff) | ((uint32_t) xy->vertex[4][1] >> shift & 0xffff) << 16,
              .in_size = width | height << 16,
    };
    cursor.out_size = form & (NV_XY_JOINT | NV_XY_STRETCHED) ?
                          cursor.in_size :
                          ((uint32_t) xy->vertex[5][0] & 0xffff) | ((uint32_t) xy->vertex[5][1] & 0xffff) << 16;
    nv_xy_progress(d, width, height, width, &cursor.column, &cursor.row);
    return cursor;
}

/* Keeps where `cursor` stands in vertex 3. */
void
nv_xy_set_cursor(nv_t *d, const nv_2d_cursor_t *cursor)
{
    nv_xy_set_progress(d, cursor->in_size & 0xffff, cursor->in_size >> 16, cursor->column, cursor->row);
}

/* The vertex RAM (ABS_X_RAM at 400400h, ABS_Y_RAM at 400480h), MISC32_0 (40050Ch), whose write sets VALID bit 16
   (envytools' Misc32_0Register), MISC24_0 (400510h), XY_A (400514h), MISC24_1 and _2 (400570h, 400574h) and
   MISC32_1 to _3 (40057Ch-400584h). An access draws a held stream first, whose progress vertex 3 keeps. */
uint32_t
nv_xy_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_xy_state_t *xy = &d->graph.xy;
    nv_pgraph_settle(d);
    if (addr < NV3_X_MISC)
        return xy->vertex[(addr >> 2) & 0x1f][(addr >> 7) & 1];
    if (addr >= NV4_PGRAPH_MISC32_1)
        return xy->misc32[1 + ((addr - NV4_PGRAPH_MISC32_1) >> 2)];
    switch (addr) {
        case NV3_MISC32_0: return xy->misc32[0];
        case NV3_MISC24_0: return xy->misc24[0];
        case NV3_XY_MISC_0: return xy->xy_a;
        default: return xy->misc24[1 + ((addr - NV3_MISC24_1) >> 2)];
    }
}

void
nv_xy_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_xy_state_t *xy = &d->graph.xy;
    nv_pgraph_settle(d);
    if (addr < NV3_X_MISC) {
        xy->vertex[(addr >> 2) & 0x1f][(addr >> 7) & 1] = (int32_t) value;
        return;
    }
    if (addr >= NV4_PGRAPH_MISC32_1) {
        xy->misc32[1 + ((addr - NV4_PGRAPH_MISC32_1) >> 2)] = value;
        return;
    }
    switch (addr) {
        case NV3_MISC32_0:
            xy->misc32[0] = value;
            nv_pgraph_set_vertex_valid(d, 0, 1u << 16);
            return;
        case NV3_MISC24_0: nv_xy_set_misc24(d, 0, value); return;
        case NV3_XY_MISC_0: xy->xy_a = value & d->chip->graph_xy_a_mask; return;
        default: nv_xy_set_misc24(d, 1 + ((addr - NV3_MISC24_1) >> 2), value); return;
    }
}

/* A DEBUG_0 write with bit 0 or 1 clears MISC24_0-2 and keeps only XY_A's bit 20 on the TNT and TNT2 (envytools'
   hwtest pgraph_state.cc, Nv4DebugARegister). */
void
nv_xy_reset(nv_t *d)
{
    nv_xy_state_t *xy = &d->graph.xy;
    xy->xy_a &= 1u << 20;
    for (unsigned i = 0; i < 3; i++)
        xy->misc24[i] = 0;
}
