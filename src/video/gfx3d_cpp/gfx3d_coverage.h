/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GFX3D_COVERAGE_H
#define GFX3D_COVERAGE_H

#include <math.h>

typedef struct {
    double x, y;
} gfx3d_coverage_point_t;

static inline void
gfx3d_walk_clipped_triangle(gfx3d_coverage_point_t a, gfx3d_coverage_point_t b, gfx3d_coverage_point_t c,
                            int clip_left, int clip_top, int clip_right, int clip_bottom, double center,
                            void (*span)(void *, int, int, int), void *context)
{
    if (!isfinite(center))
        return;
    gfx3d_coverage_point_t vertices[] = { a, b, c };
    for (int i = 0; i < 3; i++)
        if (!isfinite(vertices[i].x) || !isfinite(vertices[i].y))
            return;

    for (int i = 1; i < 3; i++)
        for (int j = i; j > 0 && vertices[j].y < vertices[j - 1].y; j--) {
            const gfx3d_coverage_point_t point = vertices[j - 1];
            vertices[j - 1] = vertices[j];
            vertices[j] = point;
        }
    a = vertices[0];
    b = vertices[1];
    c = vertices[2];
    if (a.y >= c.y)
        return;

    /* Clip projected coordinates before converting them to integer pixels. */
    const double first = fmax(ceil(a.y - center), clip_top);
    const double end = fmin(ceil(c.y - center), clip_bottom);
    if (!(first < end))
        return;

    for (int y = (int) first; y < (int) end; y++) {
        const double sample = y + center;
        if (sample < a.y || sample >= c.y)
            continue;
        const double long_edge = a.x + (c.x - a.x) * (sample - a.y) / (c.y - a.y);
        const gfx3d_coverage_point_t begin = sample < b.y ? a : b;
        const gfx3d_coverage_point_t finish = sample < b.y ? b : c;
        const double short_edge = begin.x + (finish.x - begin.x) * (sample - begin.y) / (finish.y - begin.y);
        const double left = fmax(ceil(fmin(long_edge, short_edge) - center), clip_left);
        const double right = fmin(ceil(fmax(long_edge, short_edge) - center), clip_right);
        if (left < right)
            span(context, y, (int) left, (int) right);
    }
}

#endif
