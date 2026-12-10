/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the homogeneous clipper a chip's transform
 *          unit runs before the divide by w.
 *
 *          A transform unit hands its setup engine vertices in clip
 *          space. A primitive with a vertex behind the eye, or past the
 *          volume the chip keeps, must be cut there, or its projection is
 *          wrong or infinite. The chip gives its planes (its view volume,
 *          its guard band, its user planes); this cuts a polygon or a
 *          segment by them and carries every attribute along, linearly
 *          in clip space, which keeps them perspective-correct.
 *
 *          Polygons are cut one plane at a time [1], in clip space before
 *          the divide [2]. An edge across a plane is cut at the point
 *          d0 / (d0 - d1) along it from its inside end, whichever way the
 *          polygon walks it, so two polygons that share an edge get the
 *          same vertex on it, bit for bit, and meet with no gap. A
 *          segment is cut parametrically [3]. A vertex on a plane is
 *          inside it; one whose distance is not a number is outside.
 *
 *          Relevant literature:
 *
 *          [1] I. E. Sutherland and G. W. Hodgman, "Reentrant polygon
 *              clipping", Communications of the ACM 17(1), 1974.
 *
 *          [2] J. F. Blinn and M. E. Newell, "Clipping using homogeneous
 *              coordinates", SIGGRAPH '78.
 *
 *          [3] Y.-D. Liang and B. A. Barsky, "A new concept and method
 *              for line clipping", ACM Transactions on Graphics 3(1),
 *              1984.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include <86box/gfx3d.h>

/* The vertices a clip can hold at any step. */
#define CLIP_ROOM (GFX3D_CLIP_MAX_IN + GFX3D_CLIP_MAX_PLANES)

static float
distance(const gfx3d_clip_plane_t *plane, const float *v)
{
    return plane->k[0] * v[0] + plane->k[1] * v[1] + plane->k[2] * v[2] + plane->k[3] * v[3];
}

static int
inside(float d)
{
    return d >= 0.0f;
}

/* The point at t from a to b, every float of it; a itself at 0, so a
   cut held to an inside end takes nothing of a b that is not a number. */
static void
lerp(float *out, const float *a, const float *b, float t, unsigned int floats)
{
    if (t <= 0.0f) {
        memcpy(out, a, floats * sizeof(float));
        return;
    }
    for (unsigned int k = 0; k < floats; k++)
        out[k] = a[k] + (b[k] - a[k]) * t;
}

/* Where an edge from inside vertex a (distance da) to outside b (db)
   crosses the plane: the fraction of the way from a, held to the edge
   when the distances are not numbers. */
static float
crossing(float da, float db)
{
    const float t = da / (da - db);

    if (!(t > 0.0f))
        return 0.0f;
    return (t < 1.0f) ? t : 1.0f;
}

uint32_t
gfx3d_clip_outcode(const gfx3d_clip_plane_t *planes, unsigned int planes_n, const float *v)
{
    uint32_t code = 0;

    if (planes_n > GFX3D_CLIP_MAX_PLANES)
        return ~0u;
    for (unsigned int k = 0; k < planes_n; k++)
        if (!inside(distance(&planes[k], v)))
            code |= 1u << k;
    return code;
}

unsigned int
gfx3d_clip_polygon(const gfx3d_clip_plane_t *planes, unsigned int planes_n, const float *in, unsigned int n,
                   unsigned int floats, float *out)
{
    float        buf[2][CLIP_ROOM * GFX3D_CLIP_MAX_FLOATS];
    uint32_t     any = 0, all = ~0u;
    unsigned int cur  = 0;
    unsigned int room = n + planes_n; /* what out holds */

    if ((n < 3) || (n > GFX3D_CLIP_MAX_IN) || (planes_n > GFX3D_CLIP_MAX_PLANES) || (floats < 4)
        || (floats > GFX3D_CLIP_MAX_FLOATS))
        return 0;
    for (unsigned int i = 0; i < n; i++) {
        const uint32_t code = gfx3d_clip_outcode(planes, planes_n, &in[i * floats]);

        any |= code;
        all &= code;
    }
    if (all)
        return 0;
    if (!any) {
        memcpy(out, in, n * floats * sizeof(float));
        return n;
    }

    memcpy(buf[0], in, n * floats * sizeof(float));
    for (unsigned int k = 0; k < planes_n; k++) {
        const float *src = buf[cur];
        float       *dst = buf[cur ^ 1];
        unsigned int m   = 0;

        if (!(any & (1u << k)))
            continue;
        for (unsigned int i = 0; i < n; i++) {
            const float *a   = &src[i * floats];
            const float *b   = &src[((i + 1) % n) * floats];
            const float  da  = distance(&planes[k], a);
            const float  db  = distance(&planes[k], b);
            const int    cut = inside(da) != inside(db);

            /* A convex polygon gains a vertex a plane at most; one
               rounding made concave could gain more than out holds. */
            if ((m + inside(da) + cut) > room)
                return 0;
            if (inside(da))
                memcpy(&dst[m++ * floats], a, floats * sizeof(float));
            if (cut && inside(da))
                lerp(&dst[m++ * floats], a, b, crossing(da, db), floats);
            else if (cut)
                lerp(&dst[m++ * floats], b, a, crossing(db, da), floats);
        }
        n = m;
        cur ^= 1;
        if (n < 3)
            return 0;
    }
    memcpy(out, buf[cur], n * floats * sizeof(float));
    return n;
}

int
gfx3d_clip_segment(const gfx3d_clip_plane_t *planes, unsigned int planes_n, float *v0, float *v1, unsigned int floats)
{
    float a[GFX3D_CLIP_MAX_FLOATS], b[GFX3D_CLIP_MAX_FLOATS];
    float t0 = 0.0f, t1 = 1.0f;

    if ((planes_n > GFX3D_CLIP_MAX_PLANES) || (floats < 4) || (floats > GFX3D_CLIP_MAX_FLOATS))
        return 0;
    for (unsigned int k = 0; k < planes_n; k++) {
        const float d0 = distance(&planes[k], v0);
        const float d1 = distance(&planes[k], v1);

        if (!inside(d0) && !inside(d1))
            return 0;
        if (!inside(d0)) {
            const float t = 1.0f - crossing(d1, d0);

            t0 = (t > t0) ? t : t0;
        } else if (!inside(d1)) {
            const float t = crossing(d0, d1);

            t1 = (t < t1) ? t : t1;
        }
    }
    if (t0 > t1)
        return 0;
    memcpy(a, v0, floats * sizeof(float));
    memcpy(b, v1, floats * sizeof(float));
    /* each end cut from the other, the end inside the plane that cut it */
    if (t0 > 0.0f)
        lerp(v0, b, a, 1.0f - t0, floats);
    if (t1 < 1.0f)
        lerp(v1, a, b, t1, floats);
    return 1;
}
