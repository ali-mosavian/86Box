/*
 * 86Box NVIDIA NV4 to NV15 solid shapes: rectangles, lines and triangles.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The solid fill of an object of class `cls` on `subchannel`: its color as surface 0's format stores it
   (nv_2d_solid_color), refused when the object cannot fill. */
void
nv_shape_fill(nv_t *d, const nv_class_t *cls, unsigned subchannel, nv_2d_fill_t *fill)
{
    const uint32_t color = nv_xy_misc32(d, 0);
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned source_format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const uint32_t valid = nv_surface_2d_target(d, context_a, &fill->surface);
    fill->color = nv_2d_solid_color(source_format, &fill->surface, color);
    fill->argb = nv_2d_solid_argb(source_format, color);
    nv_ctx_combine(d, context_a, &fill->combine);
    fill->past_pitch = !fill->surface.swizzled && fill->surface.luma && fill->surface.bytes == 4 &&
                       (cls->solid & NV_SOLID_Y32_PITCH);
    fill->pixel = NULL;
    // a surface without a format is state the draw lacks, as nv_ctx_can_draw's
    fill->idle = !nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, source_format) ||
                 !fill->surface.bytes;
    fill->refused = (!fill->surface.pitch && !fill->surface.swizzled) ||
                    (fill->surface.bytes == 4 && !d->chip->graph_2d_rop3 && fill->combine.rop != 0 &&
                     fill->combine.rop != 0xcc);
}

/* COLOR, SOURCE_COLOR to the resource managers: MISC32_0, which also sets VALID bit 16 (envytools' MthdSolidColor).
   The GDI class's groups A and B set it too. */
void
nv_shape_set_color(nv_t *d, uint32_t color)
{
    nv_xy_set_misc32(d, 0, color);
    nv_pgraph_set_vertex_valid(d, 0, 1u << 16);
}

/* Narrows `bounds` to the clip object's rectangle, if the object uses it. */
static void
nv4_graph_solid_clip(nv_t *d, unsigned subchannel, nv_2d_rect_t *bounds)
{
    if (nv_pgraph_object(d, subchannel)[0] & 0x2000) {
        nv_2d_rect_t clip;
        nv_ctx_clip(d, &clip);
        bounds->left = MAX(bounds->left, clip.left);
        bounds->top = MAX(bounds->top, clip.top);
        bounds->right = MIN(bounds->right, clip.right);
        bounds->bottom = MIN(bounds->bottom, clip.bottom);
    }
}

/* How a vertex method takes its vertex (envytools' VTX_FIRST, VTX_DRAW and VTX_POLY): as a shape's first, as another
   of its own, as the one that draws it, or continuing a polyline or mesh, which draws. */
enum {
    NV_SHAPE_FIRST,
    NV_SHAPE_NEXT,
    NV_SHAPE_DRAW,
    NV_SHAPE_POLY
};

/* The coordinates a vertex method gives: a packed point, or a 32-bit X or Y. */
enum {
    NV_SHAPE_X  = 1,
    NV_SHAPE_Y  = 2,
    NV_SHAPE_XY = 3
};

/* Writes `halves` of the vertex XY_A names, a shape of `count` vertices, as envytools' MthdVtxXy, MthdVtxX32 and
   MthdVtxY32 do: a first X starts at vertex 0, clears VALID bits 15:0 and sets bit 21; a Y completes the vertex and
   moves XY_A on, back to 0 after the last. A vertex continuing a polyline or mesh clears bit 21 once any of bits 3:0
   and 11:8 is set, and one not continuing sets bits index (the X) and 8 + index (the Y). Each sets bits 4 + index and
   12 + index likewise: those of bits 6:4 set are the vertices a mesh has. Returns the vertex written. */
static unsigned
nv_shape_vertex(nv_t *d, unsigned kind, unsigned halves, unsigned count, int32_t x, int32_t y)
{
    if (kind == NV_SHAPE_FIRST && (halves & NV_SHAPE_X)) {
        nv_xy_set_vertex_id(d, 0);
        nv_pgraph_set_vertex_valid(d, 0xffff, 1u << 21);
    }
    const unsigned index  = nv_xy_vertex_id(d);
    int32_t       *vertex = nv_xy_vertex(d, index);
    const uint32_t bits   = (halves & NV_SHAPE_X ? 0x001u : 0) | (halves & NV_SHAPE_Y ? 0x100u : 0);
    if (halves & NV_SHAPE_X)
        vertex[0] = x;
    if (halves & NV_SHAPE_Y) {
        vertex[1] = y;
        nv_xy_set_vertex_id(d, (index + 1) % count);
    }
    if (kind == NV_SHAPE_POLY && (nv_pgraph_vertex_valid(d) & 0xf0f))
        nv_pgraph_set_vertex_valid(d, 1u << 21, 0);
    if (kind != NV_SHAPE_POLY)
        nv_pgraph_set_vertex_valid(d, 0, bits << index);
    nv_pgraph_set_vertex_valid(d, 0, bits << (4 + (index & 3)));
    return index;
}

/* Takes `halves` of the line's next vertex: lines use vertices 0 and 1 in turn, and a completed vertex that draws runs
   from the other vertex to it. */
static int
nv_shape_line_vertex(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned kind, unsigned halves, int32_t x,
                     int32_t y)
{
    const unsigned index = nv_shape_vertex(d, kind, halves, 2, x, y);
    if (!(halves & NV_SHAPE_Y) || kind == NV_SHAPE_FIRST)
        return 1;

    nv_2d_rect_t clip = { 0, 0, 0x8000, 0x8000 };
    nv_2d_fill_t fill;
    nv4_graph_solid_clip(d, subchannel, &clip);
    nv_shape_fill(d, cls, subchannel, &fill);
    return nv_2d_line(d, &fill, nv_xy_vertex(d, index ^ 1), nv_xy_vertex(d, index), &clip);
}

/* The vertex a method in a block of packed points (`stride` 4) or of X then Y methods (`stride` 8) gives: the packed
   point, or the X or Y of a 32-bit pair. */
static int
nv_shape_vertex_method(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data,
                       unsigned kind, unsigned stride,
                       int (*take)(nv_t *, const nv_class_t *, unsigned, unsigned, unsigned, int32_t, int32_t))
{
    if (stride == 4)
        return take(d, cls, subchannel, kind, NV_SHAPE_XY, (int16_t) data, (int16_t) (data >> 16));
    return take(d, cls, subchannel, kind, method & 4 ? NV_SHAPE_Y : NV_SHAPE_X, (int32_t) data, (int32_t) data);
}

/* The line class: LINE point pairs at 400h + 8i, LINE32 at 480h + 10h·i (X and Y of two points), POLYLINE at
   500h + 4i, POLYLINE32 at 580h + 8i (X, then Y) and CPOLYLINE at 600h + 8i (the color, then a point). A pair's first
   point starts at vertex 0 and its second draws; every polyline point draws from the one before. */
static int
nv_shape_line_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method == NV3_LINE_COLOR ||
        (method >= NV3_LINE_CPOLYLINE && method < NV3_LINE_CPOLYLINE_END && !(method & 4))) {
        nv_shape_set_color(d, data);
        return 1;
    }
    if (method >= NV3_LINE_LINE && method < NV3_LINE_LINE32)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, method & 4 ? NV_SHAPE_DRAW : NV_SHAPE_FIRST, 4,
                                      nv_shape_line_vertex);
    if (method >= NV3_LINE_LINE32 && method < NV3_LINE_POLYLINE)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, method & 8 ? NV_SHAPE_DRAW : NV_SHAPE_FIRST, 8,
                                      nv_shape_line_vertex);
    if (method >= NV3_LINE_POLYLINE && method < NV3_LINE_POLYLINE32)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, NV_SHAPE_POLY, 4, nv_shape_line_vertex);
    if (method >= NV3_LINE_POLYLINE32 && method < NV3_LINE_CPOLYLINE)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, NV_SHAPE_POLY, 8, nv_shape_line_vertex);
    if (method >= NV3_LINE_CPOLYLINE && method < NV3_LINE_CPOLYLINE_END)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, NV_SHAPE_POLY, 4, nv_shape_line_vertex);
    return 0;
}

/* Takes `halves` of the triangle's next vertex, of vertices 0 to 2 in turn: the vertex that completes a triangle draws
   it, and a mesh's draws with the other two once VALID has all three. */
static int
nv_shape_triangle_vertex(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned kind, unsigned halves,
                         int32_t x, int32_t y)
{
    nv_shape_vertex(d, kind, halves, 3, x, y);
    if (!(halves & NV_SHAPE_Y) || kind == NV_SHAPE_FIRST || kind == NV_SHAPE_NEXT ||
        (kind == NV_SHAPE_POLY && ((nv_pgraph_vertex_valid(d) >> 4) & 7) != 7))
        return 1;

    const int32_t xs[] = { nv_xy_vertex(d, 0)[0], nv_xy_vertex(d, 1)[0], nv_xy_vertex(d, 2)[0] };
    const int32_t ys[] = { nv_xy_vertex(d, 0)[1], nv_xy_vertex(d, 1)[1], nv_xy_vertex(d, 2)[1] };
    nv_2d_rect_t  clip = { 0, 0, 0x8000, 0x8000 };
    nv_2d_fill_t  fill;
    nv4_graph_solid_clip(d, subchannel, &clip);
    nv_shape_fill(d, cls, subchannel, &fill);
    return nv_2d_triangle(d, &fill, xs, ys, &clip);
}

/* The kind of a triangle's vertex `vertex` of three. */
static unsigned
nv_shape_triangle_kind(unsigned vertex)
{
    return vertex == 0 ? NV_SHAPE_FIRST : vertex == 1 ? NV_SHAPE_NEXT : NV_SHAPE_DRAW;
}

/* The triangle class's vertices come as packed 16-bit points or as a 32-bit X method then a 32-bit Y method, which
   completes the vertex: TRIANGLE at 310h-318h, TRIANGLE32 at 320h-334h, TRIMESH at 400h + 4i, TRIMESH32 at 480h + 8i,
   CTRIANGLE at 500h + 10h·i (the color, then three points) and CTRIMESH at 580h + 8i (the color, then a point). */
static int
nv_shape_triangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method == NV3_TRI_COLOR || (method >= NV3_TRI_CTRIANGLE && method < NV3_TRI_CTRIMESH && !(method & 0xc)) ||
        (method >= NV3_TRI_CTRIMESH && method < NV3_TRI_CTRIMESH_END && !(method & 4))) {
        nv_shape_set_color(d, data);
        return 1;
    }
    if (method >= NV3_TRI_TRIANGLE && method < NV3_TRI_TRIANGLE_END)
        return nv_shape_vertex_method(d, cls, subchannel, method, data,
                                      nv_shape_triangle_kind((method - NV3_TRI_TRIANGLE) >> 2), 4,
                                      nv_shape_triangle_vertex);
    if (method >= NV3_TRI_TRIANGLE32 && method < NV3_TRI_TRIANGLE32_END)
        return nv_shape_vertex_method(d, cls, subchannel, method, data,
                                      nv_shape_triangle_kind((method - NV3_TRI_TRIANGLE32) >> 3), 8,
                                      nv_shape_triangle_vertex);
    if (method >= NV3_TRI_TRIMESH && method < NV3_TRI_TRIMESH32)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, NV_SHAPE_POLY, 4, nv_shape_triangle_vertex);
    if (method >= NV3_TRI_TRIMESH32 && method < NV3_TRI_CTRIANGLE)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, NV_SHAPE_POLY, 8, nv_shape_triangle_vertex);
    if (method >= NV3_TRI_CTRIANGLE && method < NV3_TRI_CTRIMESH)
        return nv_shape_vertex_method(d, cls, subchannel, method, data,
                                      nv_shape_triangle_kind(((method >> 2) & 3) - 1), 4, nv_shape_triangle_vertex);
    if (method >= NV3_TRI_CTRIMESH && method < NV3_TRI_CTRIMESH_END)
        return nv_shape_vertex_method(d, cls, subchannel, method, data, NV_SHAPE_POLY, 4, nv_shape_triangle_vertex);
    return 0;
}

/* The rectangle class: COLOR, and sixteen POINT and SIZE pairs at 400h + 8i. POINT is vertex 0 (envytools'
   MthdVtxXy). */
static int
nv_shape_rectangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method == NV3_RECT_COLOR) {
        nv_shape_set_color(d, data);
        return 1;
    }
    if (method < NV3_RECT_RECTANGLE || method >= NV3_RECT_RECTANGLE_END)
        return 0;
    if (!(method & 4)) {
        nv_xy_set_point(d, 0, data);
        return 1;
    }
    const int    left = nv_xy_vertex(d, 0)[0];
    const int    top  = nv_xy_vertex(d, 0)[1];
    nv_2d_rect_t rect = { left, top, left + (int) (data & 0xffff), top + (int) (data >> 16) };
    nv_2d_fill_t fill;
    nv4_graph_solid_clip(d, subchannel, &rect);
    nv_shape_fill(d, cls, subchannel, &fill);
    return nv_2d_fill(d, &fill, rect);
}

const nv_class_t nv4_line_class = {
    .id               = NV4_LIN_CLASS,
    .format           = NV_FORMAT_SOLID,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x184, 0x194 },
    .context_slots    = nv10_context_slots_solid,
    .operation_method = 0x2fc,
    .method           = nv_shape_line_method
};

const nv_class_t nv10_line_class = {
    .id                = NV4_LIN_CLASS,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .method            = nv_shape_line_method
};

const nv_class_t nv4_triangle_class = {
    .id               = NV4_TRI_CLASS,
    .format           = NV_FORMAT_SOLID,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x184, 0x194 },
    .context_slots    = nv10_context_slots_solid,
    .operation_method = 0x2fc,
    .method           = nv_shape_triangle_method
};

const nv_class_t nv10_triangle_class = {
    .id                = NV4_TRI_CLASS,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .method            = nv_shape_triangle_method
};

const nv_class_t nv4_rect_class = {
    .id               = NV4_RECT_CLASS,
    .format           = NV_FORMAT_SOLID,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .solid            = NV_SOLID_Y32_PITCH,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x184, 0x194 },
    .context_slots    = nv10_context_slots_solid,
    .operation_method = 0x2fc,
    .method           = nv_shape_rectangle_method
};

const nv_class_t nv10_rect_class = {
    .id                = NV4_RECT_CLASS,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .solid             = NV_SOLID_Y32_PITCH,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .method            = nv_shape_rectangle_method
};

/* NV1's line, triangle and rectangle, which NV4 and later keep (envytools' Line, Tri and Rect with is_new false): the
   NV4 decoders with NV1's binds (clip, NV1 pattern 18h, ROP, beta and NV3's destination 58h at 184h-194h; none on the
   TNT), OPERATION 0-2 and NV1's solid formats. */
const nv_class_t nv1_line_class = {
    .id               = NV1_LIN_CLASS,
    .format           = NV_FORMAT_SOLID,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0, 0x1ffc },
    .context          = { 0x184, 0x194 },
    .context_slots    = nv1_context_slots_solid,
    .operation_method = 0x2fc,
    .method           = nv_shape_line_method
};

const nv_class_t nv1_triangle_class = {
    .id               = NV1_TRI_CLASS,
    .format           = NV_FORMAT_SOLID,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0, 0x1ffc },
    .context          = { 0x184, 0x194 },
    .context_slots    = nv1_context_slots_solid,
    .operation_method = 0x2fc,
    .method           = nv_shape_triangle_method
};

const nv_class_t nv1_rect_class = {
    .id               = NV1_RECT_CLASS,
    .format           = NV_FORMAT_SOLID,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .solid            = NV_SOLID_Y32_PITCH,
    .gpu_safe         = { 0, 0x1ffc },
    .context          = { 0x184, 0x194 },
    .context_slots    = nv1_context_slots_solid,
    .operation_method = 0x2fc,
    .method           = nv_shape_rectangle_method
};
