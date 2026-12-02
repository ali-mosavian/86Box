/*
 * 86Box NVIDIA NV4 to NV15 solid shapes: rectangles, lines and triangles.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The solid fill of an object of class `cls` on `subchannel`: its color in
   surface 0's format, refused when the object cannot fill. */
void
nv_shape_fill(nv_t *d, const nv_class_t *cls, unsigned subchannel, nv_2d_fill_t *fill)
{
    const nv_shape_state_t *shape = &d->graph.shape;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned source_format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned destination_format = nv_surface_formats(d) & 0xf;
    const int formats = d->chip->graph_2d_formats;
    const unsigned solid = cls->solid | ((cls->rules & NV_CLASS_FORMATS_2D) && formats ?
                                         NV_SOLID_Y8 | NV_SOLID_Y16 | NV_SOLID_Y32 | NV_SOLID_RGB565 : 0);
    const int raw_y8 = destination_format == 1 && source_format == 0xe && (solid & NV_SOLID_Y8);
    const int raw_y16 = destination_format == 6 && (solid & NV_SOLID_Y16);
    const int raw_y32 = destination_format == 0xd && (solid & NV_SOLID_Y32);
    const int xrgb_fill = (destination_format == 7 || (destination_format == 0xc && formats)) && source_format == 0xe;
    const int xrgb_to_565 = destination_format == 5 && source_format == 0xe && (solid & NV_SOLID_RGB565);
    nv_2d_combine_t combine;
    nv_ctx_combine(d, context_a, &combine);
    nv_surface_linear(d, 0, raw_y8 ? 1 : raw_y32 || xrgb_fill ? 4 : 2, &fill->surface);
    fill->color = xrgb_to_565 ? nv_2d_rgb888_to_rgb565(shape->color) : shape->color;
    fill->rop = combine.rop;
    fill->pattern = combine.pattern;
    fill->past_pitch = raw_y32 && (cls->solid & NV_SOLID_Y32_PITCH);
    fill->pixel = NULL;
    fill->refused = !(context_a & nv_surface_2d_bound_mask(d)) ||
        (source_format != 0xc && !raw_y8 && !xrgb_fill && !xrgb_to_565 && !(raw_y32 && source_format == 0xe)) ||
        (destination_format != 5 && !raw_y8 && !raw_y16 && !raw_y32 && !xrgb_fill) ||
        !fill->surface.pitch ||
        (nv_pgraph_valid(d) & 0x101) != 0x101 || (operation != 0 && operation != 1 && operation != 3) ||
        (xrgb_fill && !d->chip->graph_2d_rop3 && fill->rop != 0 && fill->rop != 0xcc);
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
    return nv_2d_line(d, &fill, from, to, &clip);
}

static int
nv_shape_line_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_shape_state_t *shape = &d->graph.shape;
    if (method == 0x304) {
        shape->color = data;
        return 1;
    }
    if (method >= 0x480 && method < 0x500) {
        const unsigned coordinate = (method >> 2) & 3;
        if (coordinate == 3)
            return nv_graph_draw_line(d, cls, subchannel, shape->line[0], shape->line[1], shape->line[2], (int32_t) data);
        shape->line[coordinate] = data;
        return 1;
    }
    if (method < 0x400 || method >= 0x480)
        return 0;
    if (!(method & 4)) {
        shape->point = data;
        return 1;
    }
    return nv_graph_draw_line(d, cls, subchannel, (int16_t) shape->point,
                               (int16_t) (shape->point >> 16), (int16_t) data, (int16_t) (data >> 16));
}

static int
nv_shape_triangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_shape_state_t *shape = &d->graph.shape;
    if (method == 0x304) {
        shape->color = data;
        return 1;
    }
    const int mesh = method >= 0x400 && method < 0x480;
    if (!mesh && (method < 0x310 || method > 0x318))
        return 0;
    const unsigned vertex = mesh ? shape->next_vertex : (method - 0x310) >> 2;
    if (method == 0x310)
        shape->vertices = 0;
    shape->x[vertex] = (int16_t) data;
    shape->y[vertex] = (int16_t) (data >> 16);
    shape->next_vertex = (vertex + 1) % 3;
    shape->vertices |= 1u << vertex;
    // A mesh vertex replaces the oldest vertex and reuses the other two.
    if (mesh ? shape->vertices != 7 : vertex != 2)
        return 1;

    nv_2d_rect_t clip = { 0, 0, 0x8000, 0x8000 };
    nv_2d_fill_t fill;
    nv4_graph_solid_clip(d, subchannel, &clip);
    nv_shape_fill(d, cls, subchannel, &fill);
    return nv_2d_triangle(d, &fill, shape->x, shape->y, &clip);
}

static int
nv_shape_rectangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_shape_state_t *shape = &d->graph.shape;
    if (method == 0x304) {
        shape->color = data;
        return 1;
    }
    if (method < 0x400 || method >= 0x480 || (method & 8))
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
    .id       = 0x5c,
    .format   = NV_FORMAT_SOLID,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_shape_line_method
};

const nv_class_t nv10_line_class = {
    .id                = 0x5c,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_SURFACE2D_SOFT,
    .solid             = NV_SOLID_RGB565,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .software          = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method            = nv_shape_line_method
};

const nv_class_t nv4_triangle_class = {
    .id       = 0x5d,
    .format   = NV_FORMAT_SOLID,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_shape_triangle_method
};

const nv_class_t nv10_triangle_class = {
    .id                = 0x5d,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_SURFACE2D_SOFT,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .software          = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method            = nv_shape_triangle_method
};

const nv_class_t nv4_rect_class = {
    .id       = 0x5e,
    .format   = NV_FORMAT_SOLID,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .solid    = NV_SOLID_Y16 | NV_SOLID_Y32 | NV_SOLID_Y32_PITCH,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_shape_rectangle_method
};

const nv_class_t nv10_rect_class = {
    .id                = 0x5e,
    .format            = NV_FORMAT_SOLID,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_SURFACE2D_SOFT,
    .solid             = NV_SOLID_Y16 | NV_SOLID_Y32 | NV_SOLID_Y32_PITCH,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_solid,
    .operation_method  = 0x2fc,
    .software          = { { 0x184, 0x198 }, { 0x2fc, 0x2fc } },
    .method            = nv_shape_rectangle_method
};
