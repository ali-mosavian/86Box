/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 PGRAPH XY state: the vertex RAM, XY_A and
 *          the MISC24 and MISC32 registers, where the 2D classes keep
 *          their points, sizes, steps, colours and an image's progress
 *          (envytools' pgraph_state.cc and pgraph_mthd_xy.cc). NVIDIA's
 *          resource managers save these words with a channel and write
 *          them back when it returns (nvHalGrUnloadChannelContext_NV04
 *          and _NV10), so each channel's drawing goes on from its own
 *          state.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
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

/* XY_A bit 20: an image of no pixels (envytools' pgraph_set_image_zero). */
static void
nv_xy_set_image_zero(nv_t *d, int zero)
{
    d->graph.xy.xy_a = (d->graph.xy.xy_a & ~(1u << 20)) | (zero ? 1u << 20 : 0);
}

/* The XY logic as the computations below take it, from envytools' hwtest (nvhw/pgraph_xy.c, pgraph_xy4.c and the
   method tests of hwtest/pgraph_mthd_xy.cc, pgraph_class_clip.cc, _ifc.cc, _sifm.cc and _surf.cc; MIT, Marcelina
   Kościelnicka). Draws, which envytools leaves untested, change none of it here. */

/* NV10's IFC 8Ah under DEBUG_3's alternative classes (envytools' is_new_render_class, pgraph_bump_vtxid and
   MthdIfcSize). */
static int
nv_xy_alternative_8a(const nv_t *d, const nv_class_t *cls)
{
    return (cls->xy & NV_XY_IFC_8A) && (d->graph.debug[3] & NV10_PGRAPH_DEBUG_3_ALT_CLASSES);
}

/* The class's NV_XY_* bits: 8Ah under the alternative classes is no new render class. */
static unsigned
nv_xy_class(const nv_t *d, const nv_class_t *cls)
{
    return nv_xy_alternative_8a(d, cls) ? cls->xy & ~NV_XY_RENDER : cls->xy;
}

/* Moves the vertex id on (envytools' pgraph_bump_vtxid): 0 to 2 for triangles, 0 to 3 for blits, 0 and 1 for the
   others, and 0 alone for 8Ah under the alternative classes. */
static void
nv_xy_bump(nv_t *d, const nv_class_t *cls)
{
    unsigned count = 2;
    if (cls->xy & NV_XY_TRIANGLE)
        count = 3;
    else if (cls->xy & NV_XY_BLIT)
        count = 4;
    else if (nv_xy_alternative_8a(d, cls))
        count = 1;
    nv_xy_set_vertex_id(d, (nv_xy_vertex_id(d) + 1) % count);
}

/* XY_B[`which`] (400518h, 40051Ch) and XY_C (400520h) lose `clear` and gain `set`. */
void
nv_xy_change_b(nv_t *d, unsigned which, uint32_t clear, uint32_t set)
{
    d->graph.xy.xy_b[which] = (d->graph.xy.xy_b[which] & ~clear) | set;
}

void
nv_xy_change_c(nv_t *d, uint32_t clear, uint32_t set)
{
    d->graph.xy.xy_c = (d->graph.xy.xy_c & ~clear) | set;
}

/* The clip status of `coordinate` on `axis` (envytools' nv04_pgraph_clip_status): its bits 17:0, signed, against the
   object clip for its classes, else the user clip, with bit 0 below the minimum, 1 at it, 2 above the maximum and 3 at
   it. */
unsigned
nv_xy_clip_status(const nv_t *d, const nv_class_t *cls, unsigned axis, int32_t coordinate)
{
    nv_2d_rect_t clip;
    if (nv_xy_class(d, cls) & NV_XY_OCLIP)
        nv_ctx_object_clip(d, &clip);
    else
        nv_ctx_clip(d, &clip);
    const int32_t value   = (int32_t) ((uint32_t) coordinate << 14) >> 14;
    const int32_t minimum = axis ? clip.top : clip.left;
    const int32_t maximum = axis ? clip.bottom : clip.right;
    return (value < minimum) | (value == minimum) << 1 | (value > maximum) << 2 | (value == maximum) << 3;
}

/* Keeps what vertex `index`'s coordinate on `axis` came to (envytools' pgraph_set_xy_d): its clip status in the
   vertex's nibble of that axis's CLIPX or CLIPY, and for the new render classes its carry and out-of-range bits in XY_D
   bits index and 4 + index, of four; the stretched image's out-of-range bit is its overflow. */
void
nv_xy_set_status(nv_t *d, const nv_class_t *cls, unsigned axis, unsigned index, int carry, int out, int overflow,
                 unsigned status)
{
    nv_xy_state_t *xy    = &d->graph.xy;
    const unsigned flags = nv_xy_class(d, cls);
    const unsigned slot  = index & 3;
    const unsigned shift = (index & 7) * 4;
    if (flags & NV_XY_SIFC)
        out = overflow;
    if (flags & NV_XY_RENDER)
        xy->xy_d[axis] = (xy->xy_d[axis] & ~(0x11u << slot)) | (carry ? 1u : 0) << slot | (out ? 0x10u : 0) << slot;
    uint32_t *clip = &xy->clip[axis][(index >> 3) & 1];
    *clip          = (*clip & ~(0xfu << shift)) | (status & 0xf) << shift;
}

/* XY_D bits 29:28 of `axis`: the sign of vertex `index`'s coordinate, doubled first when `doubled` (envytools'
   pgraph_vtx_cmp): 1 negative, 2 positive, 0 zero. */
static void
nv_xy_compare(nv_t *d, unsigned axis, unsigned index, int doubled)
{
    nv_xy_state_t *xy    = &d->graph.xy;
    const int32_t  value = doubled ? (int32_t) ((uint32_t) xy->vertex[index][axis] << 1) : xy->vertex[index][axis];
    xy->xy_d[axis]       = (xy->xy_d[axis] & ~0x30000000u) | (value < 0 ? 1u : value > 0 ? 2u
                                                                                         : 0)
            << 28;
}

/* How nv_xy_add keeps the sum's status: not at all, from the sum as the vertex holds it, or as it wrapped
   (nv04_pgraph_vtx_add and nv03_pgraph_vtx_add, which the TNT's rectangles and blits use). */
enum {
    NV_XY_ADD_QUIET,
    NV_XY_ADD_HELD,
    NV_XY_ADD_WRAPPED
};

/* Vertex `index`'s coordinate on `axis` becomes a + b, held at the 32-bit limits past a signed overflow, and keeps
   its status as `how` says: the carry out of bit 31, out of range beyond 16 bits signed (envytools' vtx_add). */
static void
nv_xy_add(nv_t *d, const nv_class_t *cls, unsigned axis, unsigned index, uint32_t a, uint32_t b, unsigned how)
{
    const uint64_t sum     = (uint64_t) a + b;
    const int32_t  wrapped = (int32_t) (uint32_t) sum;
    int32_t        held    = wrapped;
    if (!((a ^ b) >> 31) && ((a ^ (uint32_t) wrapped) >> 31))
        held = a >> 31 ? INT32_MIN : INT32_MAX;
    d->graph.xy.vertex[index][axis] = held;
    if (how == NV_XY_ADD_QUIET)
        return;
    const unsigned status = nv_xy_clip_status(d, cls, axis, how == NV_XY_ADD_WRAPPED ? wrapped : held);
    nv_xy_set_status(d, cls, axis, index, (int) (sum >> 32), wrapped >= 0x8000 || wrapped < -0x8000, 0, status);
}

/* A vertex method (envytools' MthdVtxXy, MthdVtxX32 and MthdVtxY32): `how` the coordinates it gives and how it takes
   them. A first X clears the vertex id, and for lines and triangles VALID bits 15:0, setting bit 21; the vertex is
   the vertex id's, or an image's vertex 4. A Y moves the vertex id on. VALID gains bit index (the X) and 8 + index
   (the Y) but continuing a polyline or mesh, which clears bit 21 once any of bits 3:0 and 11:8 is set; for lines and
   triangles bits 4 + id and 12 + id likewise; bit 19 is the unclipped GDI rectangle's. XY_B[0] bit 0 and XY_C bit 8
   clear, XY_B[1] bit 0 sets, and each coordinate's status is kept under the vertex id, out of range beyond 16 bits
   signed. Returns the vertex id. */
unsigned
nv_xy_take_vertex(nv_t *d, const nv_class_t *cls, unsigned how, int32_t x, int32_t y)
{
    nv_xy_state_t *xy   = &d->graph.xy;
    const int      mesh = (cls->xy & NV_XY_MESH) != 0;
    if ((how & NV_VTX_FIRST) && (how & NV_VTX_X)) {
        nv_xy_set_vertex_id(d, 0);
        if (mesh)
            nv_pgraph_set_vertex_valid(d, 0xffff, 1u << 21);
    }
    const unsigned id    = nv_xy_vertex_id(d);
    const unsigned index = how & NV_VTX_IMAGE ? 4 : id;
    const uint32_t bits  = (how & NV_VTX_X ? 0x001u : 0) | (how & NV_VTX_Y ? 0x100u : 0);
    if (how & NV_VTX_Y)
        nv_xy_bump(d, cls);
    xy->xy_b[0] &= ~1u;
    xy->xy_b[1] |= 1;
    xy->xy_c &= ~0x100u;
    if ((how & NV_VTX_POLY) && (nv_pgraph_vertex_valid(d) & 0xf0f))
        nv_pgraph_set_vertex_valid(d, 1u << 21, 0);
    if (!(how & NV_VTX_POLY))
        nv_pgraph_set_vertex_valid(d, 0, bits << index);
    if (mesh)
        nv_pgraph_set_vertex_valid(d, 0, bits << (4 + (id & 3)));
    nv_pgraph_set_vertex_valid(d, 1u << 19, how & NV_VTX_NOCLIP ? 1u << 19 : 0);
    const int32_t coordinates[2] = { x, y };
    for (unsigned axis = 0; axis < 2; axis++) {
        if (!(how & (NV_VTX_X << axis)))
            continue;
        const int32_t coordinate = coordinates[axis];
        xy->vertex[index][axis]  = coordinate;
        nv_xy_set_status(d, cls, axis, id, 0, coordinate != (int16_t) coordinate, 0,
                         nv_xy_clip_status(d, cls, axis, coordinate));
    }
    return id;
}

/* A vertex method's packed point: X in bits 15:0 and Y in 31:16, each sign-extended, or the unclipped GDI
   rectangle's Y in bits 15:0 and X in 31:16. */
unsigned
nv_xy_take_point(nv_t *d, const nv_class_t *cls, unsigned how, uint32_t point)
{
    const unsigned high = how & NV_VTX_NOCLIP ? 0 : 16;
    return nv_xy_take_vertex(d, cls, how | NV_VTX_XY, (int16_t) (point >> (16 - high)), (int16_t) (point >> high));
}

/* A rectangle's or a blit's size (envytools' MthdRect), width in bits 15:0 and height in 31:16, or the unclipped GDI
   rectangle's width in 31:16 and height in 15:0. A blit moves the vertex id on twice, and its size adds to vertices
   0 and 1 into 2 and 3, VALID bits 2, 3, 10 and 11; a rectangle's adds to vertex 0 into 1, VALID bits 1 and 9, and
   moves the vertex id on. XY_D bits 29:28 are the signs of vertex 8 doubled, but for the unclipped GDI rectangle
   vertex 2's X less 20h (4 under XY_C bit 12, envytools taking 1 for the bytes of a pixel in) and its Y. XY_B[1]
   bit 0 sets. */
void
nv_xy_take_size(nv_t *d, const nv_class_t *cls, unsigned how, uint32_t size)
{
    nv_xy_state_t *xy       = &d->graph.xy;
    const unsigned high     = how & NV_VTX_NOCLIP ? 0 : 16;
    const uint32_t sizes[2] = { (size >> (16 - high)) & 0xffff, (size >> high) & 0xffff };
    if (cls->xy & NV_XY_BLIT) {
        nv_xy_bump(d, cls);
        nv_xy_bump(d, cls);
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned from = 0; from < 2; from++)
                nv_xy_add(d, cls, axis, 2 + from, (uint32_t) xy->vertex[from][axis], sizes[axis], NV_XY_ADD_WRAPPED);
        nv_pgraph_set_vertex_valid(d, 0, 0xc0c);
    } else {
        for (unsigned axis = 0; axis < 2; axis++)
            nv_xy_add(d, cls, axis, 1, (uint32_t) xy->vertex[0][axis], sizes[axis], NV_XY_ADD_WRAPPED);
        nv_pgraph_set_vertex_valid(d, 0, 0x202);
    }
    if (how & NV_VTX_NOCLIP) {
        const uint32_t steps = xy->xy_c & 0x1000 ? 4 : 0x20;
        const int32_t  x     = xy->vertex[2][0];
        xy->vertex[2][0]     = (int32_t) ((uint32_t) x - steps);
        nv_xy_compare(d, 0, 2, 0);
        xy->vertex[2][0] = x;
        nv_xy_compare(d, 1, 2, 0);
    } else {
        nv_xy_compare(d, 0, 8, 1);
        nv_xy_compare(d, 1, 8, 1);
    }
    xy->xy_b[1] |= 1;
    if (!(cls->xy & NV_XY_BLIT))
        nv_xy_bump(d, cls);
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
   with the height again in vertex 7's Y, VALID bits 3 and 15 and, sent alone, the width in MISC24_0; `joint` keeps
   which way it came, as the image's rows take their width from it (nv_xy_cursor). XY_D bits 29:28
   take the signs of SIZE_OUT, then of SIZE_IN's width and height, an image of no pixels setting XY_A bit 20; a
   bitmap's SIZE_IN under 20h wide sets XY_C bit 12 but under XY_A bit 24, the stretched image's leaves it. The vertex
   id, XY_B[0] bit 0 (but for 8Ah under the alternative classes) and XY_C bit 8 clear, and XY_B[1] bit 0 is set, but
   for the stretched image. */
void
nv_xy_set_size(nv_t *d, const nv_class_t *cls, unsigned sizes, uint32_t size)
{
    nv_xy_state_t *xy     = &d->graph.xy;
    const unsigned flags  = nv_xy_class(d, cls);
    const int32_t  width  = size & 0xffff;
    const int32_t  height = size >> 16;
    if (sizes & NV_XY_SIZE_OUT) {
        xy->vertex[5][0] = width;
        xy->vertex[5][1] = height;
        nv_pgraph_set_vertex_valid(d, 0, 0x2020);
        nv_xy_compare(d, 0, 5, 0);
        nv_xy_compare(d, 1, 5, 0);
    }
    if (sizes & NV_XY_SIZE_IN) {
        xy->vertex[3][0] = width;
        xy->vertex[3][1] = -height;
        xy->vertex[7][1] = height;
        xy->joint        = (sizes & NV_XY_SIZE_OUT) != 0;
        if (!xy->joint)
            xy->misc24[0] = width;
        nv_pgraph_set_vertex_valid(d, 0, 0x8008);
        nv_xy_compare(d, 0, 3, 0);
        nv_xy_compare(d, 1, 7, 0);
        nv_xy_set_image_zero(d, !(xy->xy_d[0] >> 28) || !(xy->xy_d[1] >> 28));
        if (!(flags & NV_XY_SIFC))
            nv_xy_change_c(d, 0x1000,
                           width < 0x20 && (sizes & NV_XY_SIZE_BITMAP) && !(xy->xy_a & (1u << 24)) ? 0x1000 : 0);
    }
    if (!nv_xy_alternative_8a(d, cls))
        xy->xy_b[0] &= ~1u;
    nv_xy_change_b(d, 1, 1, flags & NV_XY_SIFC ? 0 : 1);
    xy->xy_c &= ~0x100u;
    nv_xy_set_vertex_id(d, 0);
}

/* The stretched image's DX_DU (`axis` 0) and DY_DV: vertex 5 on that axis (envytools' MthdSifcDiff). The vertex id
   and XY_B[0] and [1] bit 0 clear. */
void
nv_xy_set_step(nv_t *d, unsigned axis, uint32_t step)
{
    nv_xy_state_t *xy   = &d->graph.xy;
    xy->vertex[5][axis] = (int32_t) step;
    xy->xy_b[0] &= ~1u;
    xy->xy_b[1] &= ~1u;
    nv_xy_set_vertex_id(d, 0);
}

/* The stretched image's 12.4 point (envytools' MthdSifcXy): vertex 4's high halves; vertex 3's Y, the rows to come,
   the height negated again, and XY_D bits 29:28 the signs of vertex 3; each integer part's clip status kept under
   vertex 0; XY_A bit 20 when vertex 3 has no pixels. The vertex id, XY_B[0] and [1] bit 0 and XY_C bit 8 clear. */
void
nv_xy_set_stretched_point(nv_t *d, const nv_class_t *cls, uint32_t point)
{
    nv_xy_state_t *xy = &d->graph.xy;
    nv_xy_add(d, cls, 1, 3, ~(uint32_t) xy->vertex[7][1], 1, NV_XY_ADD_QUIET);
    nv_xy_compare(d, 0, 3, 0);
    nv_xy_compare(d, 1, 3, 0);
    xy->vertex[4][0] = (int32_t) ((point & 0xffff) << 16);
    xy->vertex[4][1] = (int32_t) (point & 0xffff0000u);
    nv_xy_set_vertex_id(d, 0);
    xy->xy_b[0] &= ~1u;
    xy->xy_b[1] &= ~1u;
    for (unsigned axis = 0; axis < 2; axis++)
        nv_xy_set_status(d, cls, axis, 0, 0, 0, 0,
                         nv_xy_clip_status(d, cls, axis, (int32_t) (point << (16 * (1 - axis))) >> 20));
    xy->xy_c &= ~0x100u;
    nv_xy_set_image_zero(d, !xy->vertex[3][0] || !xy->vertex[3][1]);
}

/* The scaled image's output point (envytools' MthdSifmXy): X in vertex 0, Y in vertex 4, each kept as vertex 0's
   status; the vertex id 1, XY_B[0] bit 0 and XY_C bit 8 clear and XY_B[1] bit 0 set. */
void
nv_xy_set_scaled_point(nv_t *d, const nv_class_t *cls, uint32_t point)
{
    nv_xy_state_t *xy = &d->graph.xy;
    xy->vertex[0][0]  = (int16_t) point;
    xy->vertex[4][1]  = (int16_t) (point >> 16);
    nv_xy_set_vertex_id(d, 0);
    nv_xy_bump(d, cls);
    xy->xy_b[0] &= ~1u;
    xy->xy_b[1] |= 1;
    nv_xy_set_status(d, cls, 0, 0, 0, 0, 0, nv_xy_clip_status(d, cls, 0, xy->vertex[0][0]));
    nv_xy_set_status(d, cls, 1, 0, 0, 0, 0, nv_xy_clip_status(d, cls, 1, xy->vertex[4][1]));
    xy->xy_c &= ~0x100u;
}

/* The scaled image's output size (envytools' MthdSifmRect, of the TNT on): vertex 1 the far X and the height, kept as
   vertex 1's status, XY_D bits 29:28 the signs of the width and height doubled. It moves the vertex id on. */
void
nv_xy_set_scaled_size(nv_t *d, const nv_class_t *cls, uint32_t size)
{
    nv_xy_add(d, cls, 0, 1, 0, size & 0xffff, NV_XY_ADD_HELD);
    nv_xy_compare(d, 0, 1, 1);
    nv_xy_add(d, cls, 1, 1, 0, size >> 16, NV_XY_ADD_HELD);
    nv_xy_compare(d, 1, 1, 1);
    nv_xy_add(d, cls, 0, 1, (uint32_t) d->graph.xy.vertex[0][0], size & 0xffff, NV_XY_ADD_HELD);
    nv_xy_bump(d, cls);
}

/* A data word of an image (envytools' MthdIfcData, MthdIifcData and MthdBitmapData): MISC32_`which` takes it, a
   bitmap's as nv_ctx_mono_word expands it, and one that `draws` clears XY_C bit 4, a bitmap's only while XY_C bit 12 is clear and the stretched image's never. */
void
nv_xy_set_data(nv_t *d, const nv_class_t *cls, unsigned which, uint32_t word, unsigned how)
{
    nv_xy_state_t *xy = &d->graph.xy;
    xy->misc32[which] = word;
    if ((how & NV_XY_DATA_DRAWS) && !(nv_xy_class(d, cls) & NV_XY_SIFC) && !((how & NV_XY_DATA_BITMAP) && (xy->xy_c & 0x1000)))
        xy->xy_c &= ~0x10u;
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
   nv_xy_progress gives. The last size method decides, not the data method: NVIDIA's XP drivers draw GDI group C's
   bitmaps through group E's SIZE_IN and SIZE_OUT (doc/hardware/nvidia-nv15-2d.md, GDI). */
nv_2d_cursor_t
nv_xy_cursor(const nv_t *d, unsigned form)
{
    const nv_xy_state_t *xy     = &d->graph.xy;
    const unsigned       width  = (xy->joint ? (uint32_t) xy->vertex[5][0] : xy->misc24[0]) & 0xffff;
    const unsigned       height = xy->vertex[7][1] & 0xffff;
    const unsigned       shift  = form & NV_XY_STRETCHED ? 16 : 0;
    nv_2d_cursor_t       cursor = {
              .point   = ((uint32_t) xy->vertex[4][0] >> shift & 0xffff) | ((uint32_t) xy->vertex[4][1] >> shift & 0xffff) << 16,
              .in_size = width | height << 16,
    };
    cursor.out_size = xy->joint || (form & NV_XY_STRETCHED) ? cursor.in_size : ((uint32_t) xy->vertex[5][0] & 0xffff) | ((uint32_t) xy->vertex[5][1] & 0xffff) << 16;
    nv_xy_progress(d, width, height, width, &cursor.column, &cursor.row);
    return cursor;
}

/* Keeps where `cursor` stands in vertex 3. */
void
nv_xy_set_cursor(nv_t *d, const nv_2d_cursor_t *cursor)
{
    nv_xy_set_progress(d, cursor->in_size & 0xffff, cursor->in_size >> 16, cursor->column, cursor->row);
}

/* The vertex RAM (ABS_X_RAM at 400400h, ABS_Y_RAM at 400480h), XY_D (X_MISC and Y_MISC, 400500h and 400504h),
   MISC32_0 (40050Ch), whose write sets VALID bit 16 (envytools' Misc32_0Register), MISC24_0 (400510h), XY_A
   (400514h), XY_B (XY_LOGIC_MISC1 and _2, 400518h and 40051Ch), XY_C (XY_LOGIC_MISC3, 400520h), the clip statuses
   (CLIPX_0, _1, CLIPY_0, _1 at 400524h-400530h), MISC24_1 and _2 (400570h, 400574h) and MISC32_1 to _3
   (40057Ch-400584h), with the bits each keeps (envytools' hwtest pgraph_state.cc, pgraph_vstate_regs). NVIDIA's
   resource managers save and restore them with a channel; a write of a MISC32 word or MISC24_0 also sets the TNT's 3D
   engine's copy (nv4_d3d_load_copy). An access draws a held stream first, whose progress vertex 3 keeps. */
uint32_t
nv_xy_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_xy_state_t *xy = &d->graph.xy;
    nv_pgraph_settle(d);
    if (addr < NV3_X_MISC)
        return xy->vertex[(addr >> 2) & 0x1f][(addr >> 7) & 1];
    if (addr >= NV4_PGRAPH_MISC32_1)
        return xy->misc32[1 + ((addr - NV4_PGRAPH_MISC32_1) >> 2)];
    if (addr >= NV3_MISC24_1)
        return xy->misc24[1 + ((addr - NV3_MISC24_1) >> 2)];
    if (addr >= NV3_XY_CLIP)
        return xy->clip[(addr - NV3_XY_CLIP) >> 3][((addr - NV3_XY_CLIP) >> 2) & 1];
    switch (addr) {
        case NV3_X_MISC:
        case NV3_Y_MISC:
            return xy->xy_d[(addr >> 2) & 1];
        case NV3_MISC32_0:
            return xy->misc32[0];
        case NV3_MISC24_0:
            return xy->misc24[0];
        case NV3_XY_MISC_0:
            return xy->xy_a;
        case NV3_XY_MISC_3:
            return xy->xy_c;
        default:
            return xy->xy_b[(addr >> 2) & 1];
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
        const unsigned index = 1 + ((addr - NV4_PGRAPH_MISC32_1) >> 2);
        xy->misc32[index]    = value;
        nv4_d3d_load_copy(d, NV4_D3D_MISC32_0 + index, value);
        return;
    }
    if (addr >= NV3_MISC24_1) {
        nv_xy_set_misc24(d, 1 + ((addr - NV3_MISC24_1) >> 2), value);
        return;
    }
    if (addr >= NV3_XY_CLIP) {
        xy->clip[(addr - NV3_XY_CLIP) >> 3][((addr - NV3_XY_CLIP) >> 2) & 1] = value;
        return;
    }
    switch (addr) {
        case NV3_X_MISC:
        case NV3_Y_MISC:
            xy->xy_d[(addr >> 2) & 1] = value & 0x300000ff;
            return;
        case NV3_MISC32_0:
            xy->misc32[0] = value;
            nv_pgraph_set_vertex_valid(d, 0, 1u << 16);
            nv4_d3d_load_copy(d, NV4_D3D_MISC32_0, value);
            return;
        case NV3_MISC24_0:
            nv_xy_set_misc24(d, 0, value);
            nv4_d3d_load_copy(d, NV4_D3D_MISC24_0, xy->misc24[0]);
            return;
        case NV3_XY_MISC_0:
            xy->xy_a = value & d->chip->graph_xy_a_mask;
            return;
        case NV3_XY_MISC_3:
            xy->xy_c = value & 0x7f7f1111;
            return;
        default:
            xy->xy_b[(addr >> 2) & 1] = value & 0x00111031;
            return;
    }
}

/* A DEBUG_0 write with bit 0 or 1 on the TNT and TNT2 (envytools' hwtest pgraph_state.cc, Nv4DebugARegister): XY_A
   keeps only bit 20, XY_B clears, XY_C loses bits 8 and 12, XY_D its low byte, the clip statuses become 55555555h and
   MISC24_0-2 clear. */
void
nv_xy_reset(nv_t *d)
{
    nv_xy_state_t *xy = &d->graph.xy;
    xy->xy_a &= 1u << 20;
    xy->xy_b[0] = xy->xy_b[1] = 0;
    xy->xy_c &= ~0x1100u;
    for (unsigned axis = 0; axis < 2; axis++) {
        xy->xy_d[axis] &= ~0xffu;
        xy->clip[axis][0] = xy->clip[axis][1] = 0x55555555;
    }
    for (unsigned i = 0; i < 3; i++)
        xy->misc24[i] = 0;
}

/* A volatile reset of the XY logic (envytools' hwtest pgraph_volatile_reset, NV4 and later): XY_A and XY_B[0] clear,
   XY_B[1] keeps bit 0, XY_C loses bits 4 and 0, XY_D and MISC32_0 clear and the clip statuses become 55555555h. The
   vertex RAM and the MISC24 words stay. */
void
nv_xy_volatile_reset(nv_t *d)
{
    nv_xy_state_t *xy = &d->graph.xy;
    xy->xy_a          = 0;
    xy->xy_b[0]       = 0;
    xy->xy_b[1] &= 1;
    xy->xy_c &= ~0x11u;
    xy->misc32[0] = 0;
    for (unsigned axis = 0; axis < 2; axis++) {
        xy->xy_d[axis]    = 0;
        xy->clip[axis][0] = xy->clip[axis][1] = 0x55555555;
    }
}
