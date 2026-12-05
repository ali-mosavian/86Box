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
    const nv_shape_state_t *shape = &d->graph.shape;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned source_format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const uint32_t valid = nv_surface_2d_target(d, context_a, &fill->surface);
    fill->color = nv_2d_solid_color(source_format, &fill->surface, shape->color);
    fill->argb = nv_2d_solid_argb(source_format, shape->color);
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

/* The GDI class sets the solid color and the rectangle point it shares. */
void
nv_shape_set_color(nv_t *d, uint32_t color)
{
    d->graph.shape.color = color;
}

void
nv_shape_set_point(nv_t *d, uint32_t point)
{
    d->graph.shape.point = point;
}

uint32_t
nv_shape_point(const nv_t *d)
{
    return d->graph.shape.point;
}

/* SOLID_COLOR at 50Ch. */
uint32_t
nv_shape_register_read(nv_t *d, uint32_t addr, int completes)
{
    return d->chip->graph_color_registers ? d->graph.shape.color : 0;
}

void
nv_shape_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (d->chip->graph_color_registers) {
        d->graph.shape.color = value;
        nv_pgraph_set_vertex_valid(d, 0, 1u << 16);
    }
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

static int
nv_graph_draw_line(nv_t *d, const nv_class_t *cls, unsigned subchannel, int32_t x, int32_t y, int32_t end_x, int32_t end_y)
{
    const int32_t from[] = { x, y };
    const int32_t to[] = { end_x, end_y };
    nv_2d_rect_t clip = { 0, 0, 0x8000, 0x8000 };
    nv_2d_fill_t fill;
    nv4_graph_solid_clip(d, subchannel, &clip);
    nv_shape_fill(d, cls, subchannel, &fill);
    if (!nv_2d_line(d, &fill, from, to, &clip))
        return 0;
    d->graph.shape.line_end[0] = end_x;
    d->graph.shape.line_end[1] = end_y;
    return 1;
}

static int
nv_shape_line_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_shape_state_t *shape = &d->graph.shape;
    if (method == NV3_LINE_COLOR) {
        shape->color = data;
        return 1;
    }
    if (method >= NV3_LINE_LINE32 && method < NV3_LINE_POLYLINE) {
        const unsigned coordinate = (method >> 2) & 3;
        if (coordinate == 3)
            return nv_graph_draw_line(d, cls, subchannel, shape->line[0], shape->line[1], shape->line[2], (int32_t) data);
        shape->line[coordinate] = data;
        return 1;
    }
    // CPOLYLINE: each point's color
    if (method >= NV3_LINE_CPOLYLINE && method < NV3_LINE_CPOLYLINE_END && !(method & 4)) {
        shape->color = data;
        return 1;
    }
    // POLYLINE and CPOLYLINE: on from the last line's end
    if ((method >= NV3_LINE_POLYLINE && method < NV3_LINE_POLYLINE32)
        || (method >= NV3_LINE_CPOLYLINE && method < NV3_LINE_CPOLYLINE_END))
        return nv_graph_draw_line(d, cls, subchannel, shape->line_end[0], shape->line_end[1],
                                  (int16_t) data, (int16_t) (data >> 16));
    if (method >= NV3_LINE_POLYLINE32 && method < NV3_LINE_CPOLYLINE) { // POLYLINE32
        if (!(method & 4)) {
            shape->line[0] = (int32_t) data;
            return 1;
        }
        return nv_graph_draw_line(d, cls, subchannel, shape->line_end[0], shape->line_end[1], shape->line[0],
                                  (int32_t) data);
    }
    if (method < NV3_LINE_LINE || method >= NV3_LINE_LINE32)
        return 0;
    if (!(method & 4)) {
        shape->point = data;
        return 1;
    }
    return nv_graph_draw_line(d, cls, subchannel, (int16_t) shape->point,
                               (int16_t) (shape->point >> 16), (int16_t) data, (int16_t) (data >> 16));
}

#define NV_SHAPE_MESH 3u

/* Takes triangle vertex `vertex` at (x, y), vertex 0 starting a triangle, and draws once the third completes it.
   NV_SHAPE_MESH is a mesh's next vertex: it replaces the oldest of the three and draws with the other two. */
static int
nv_shape_triangle_vertex(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned vertex, int32_t x, int32_t y)
{
    nv_shape_state_t *shape = &d->graph.shape;
    const int         mesh  = vertex == NV_SHAPE_MESH;
    if (mesh)
        vertex = shape->next_vertex;
    else if (vertex == 0)
        shape->vertices = 0;
    shape->x[vertex] = x;
    shape->y[vertex] = y;
    shape->next_vertex = (vertex + 1) % 3;
    shape->vertices |= 1u << vertex;
    if (mesh ? shape->vertices != 7 : vertex != 2)
        return 1;

    nv_2d_rect_t clip = { 0, 0, 0x8000, 0x8000 };
    nv_2d_fill_t fill;
    nv4_graph_solid_clip(d, subchannel, &clip);
    nv_shape_fill(d, cls, subchannel, &fill);
    return nv_2d_triangle(d, &fill, shape->x, shape->y, &clip);
}

/* The triangle class's vertices come as packed 16-bit points or as a 32-bit X method then a 32-bit Y method, which
   completes the vertex: TRIANGLE at 310h-318h, TRIANGLE32 at 320h-334h, TRIMESH at 400h + 4i, TRIMESH32 at 480h + 8i,
   CTRIANGLE at 500h + 10h·i (the color, then three points) and CTRIMESH at 580h + 8i (the color, then a point). */
static int
nv_shape_triangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_shape_state_t *shape = &d->graph.shape;
    unsigned          vertex;
    if (method == NV3_TRI_COLOR || (method >= NV3_TRI_CTRIANGLE && method < NV3_TRI_CTRIMESH && !(method & 0xc)) ||
        (method >= NV3_TRI_CTRIMESH && method < NV3_TRI_CTRIMESH_END && !(method & 4))) {
        shape->color = data;
        return 1;
    }
    if ((method >= NV3_TRI_TRIANGLE32 && method < NV3_TRI_TRIANGLE32_END)
        || (method >= NV3_TRI_TRIMESH32 && method < NV3_TRI_CTRIANGLE)) {
        vertex = method < NV3_TRI_TRIANGLE32_END ? (method - NV3_TRI_TRIANGLE32) >> 3 : NV_SHAPE_MESH;
        const unsigned slot = vertex == NV_SHAPE_MESH ? shape->next_vertex : vertex;
        if (!(method & 4)) {
            shape->x[slot] = (int32_t) data;
            return 1;
        }
        return nv_shape_triangle_vertex(d, cls, subchannel, vertex, shape->x[slot], (int32_t) data);
    }
    if (method >= NV3_TRI_TRIANGLE && method < NV3_TRI_TRIANGLE_END)
        vertex = (method - NV3_TRI_TRIANGLE) >> 2;
    else if (method >= NV3_TRI_CTRIANGLE && method < NV3_TRI_CTRIMESH)
        vertex = ((method >> 2) & 3) - 1;
    else if ((method >= NV3_TRI_TRIMESH && method < NV3_TRI_TRIMESH32)
             || (method >= NV3_TRI_CTRIMESH && method < NV3_TRI_CTRIMESH_END))
        vertex = NV_SHAPE_MESH;
    else
        return 0;
    return nv_shape_triangle_vertex(d, cls, subchannel, vertex, (int16_t) data, (int16_t) (data >> 16));
}

static int
nv_shape_rectangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_shape_state_t *shape = &d->graph.shape;
    if (method == NV3_RECT_COLOR) {
        shape->color = data;
        return 1;
    }
    if (method < NV3_RECT_RECTANGLE || method >= NV3_RECT_RECTANGLE_END) // sixteen POINT/SIZE pairs at 400h + 8i
        return 0;
    if (!(method & 4)) {
        shape->point = data;
        return 1;
    }
    const int left = (int16_t) shape->point;
    const int top = (int16_t) (shape->point >> 16);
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
