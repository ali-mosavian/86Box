/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the homogeneous clipper (gfx3d_clip.c): polygons and
 *          segments against planes of clip space, attributes carried
 *          along, shared edges cut alike.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/gfx3d.h>

static unsigned failures;

/* The pipeline logs through the emulator's pclog; the clipper does not. */
void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

#define FLOATS 6 /* x, y, z, w, then two attributes */

/* The view volume -w <= x, y, z <= w. */
static const gfx3d_clip_plane_t frustum[6] = {
    { { 1, 0, 0, 1 } },
    { { -1, 0, 0, 1 } },
    { { 0, 1, 0, 1 } },
    { { 0, -1, 0, 1 } },
    { { 0, 0, 1, 1 } },
    { { 0, 0, -1, 1 } },
};
enum { X_LOW,
       X_HIGH,
       Y_LOW,
       Y_HIGH,
       Z_LOW,
       Z_HIGH }; /* frustum's planes */

static float
side(const float *plane, const float *v)
{
    return plane[0] * v[0] + plane[1] * v[1] + plane[2] * v[2] + plane[3] * v[3];
}

/* An attribute linear in the position, so a vertex the clipper makes
   carries the value of its own position. */
static float
attr_a(const float *v)
{
    return 2.0f * v[0] - 3.0f * v[1] + 0.5f * v[2] + 7.0f * v[3];
}

static float
attr_b(const float *v)
{
    return -v[0] + v[1] + 4.0f * v[3];
}

static void
vertex(float *v, float x, float y, float z, float w)
{
    v[0] = x;
    v[1] = y;
    v[2] = z;
    v[3] = w;
    v[4] = attr_a(v);
    v[5] = attr_b(v);
}

static int
near(float a, float b)
{
    return fabsf(a - b) <= 1e-4f * (1.0f + fabsf(a) + fabsf(b));
}

/* Every vertex inside every plane, its attributes its position's. */
static int
inside_all(const gfx3d_clip_plane_t *planes, unsigned planes_n, const float *v, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        const float *p = &v[i * FLOATS];

        for (unsigned k = 0; k < planes_n; k++)
            if (side(planes[k].k, p) < -1e-4f * (1.0f + fabsf(p[3])))
                return 0;
        if (!near(p[4], attr_a(p)) || !near(p[5], attr_b(p)))
            return 0;
    }
    return 1;
}

static void
test_inside_unchanged(void)
{
    float    in[3 * FLOATS];
    float    out[(3 + 6) * FLOATS];
    unsigned n;

    vertex(&in[0], -0.5f, -0.5f, 0.0f, 1.0f);
    vertex(&in[FLOATS], 0.5f, -0.5f, 0.2f, 1.0f);
    vertex(&in[2 * FLOATS], 0.0f, 0.5f, -0.2f, 2.0f);
    n = gfx3d_clip_polygon(frustum, 6, in, 3, FLOATS, out);
    CHECK(n == 3);
    CHECK(!memcmp(in, out, sizeof(in)));
}

static void
test_outside_dropped(void)
{
    float in[3 * FLOATS];
    float out[(3 + 6) * FLOATS];

    vertex(&in[0], 2.0f, 0.0f, 0.0f, 1.0f);
    vertex(&in[FLOATS], 3.0f, 0.5f, 0.0f, 1.0f);
    vertex(&in[2 * FLOATS], 2.5f, -0.5f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_polygon(frustum, 6, in, 3, FLOATS, out) == 0);
}

/* A triangle across x = w: a quad whose two new vertices lie on the
   plane, with their positions' attributes. */
static void
test_across_one_plane(void)
{
    const gfx3d_clip_plane_t right = {
        { -1, 0, 0, 1 }
    };
    float                    in[3 * FLOATS];
    float                    out[(3 + 1) * FLOATS];
    unsigned                 n, on = 0;

    vertex(&in[0], 0.0f, 0.0f, 0.0f, 1.0f);
    vertex(&in[FLOATS], 3.0f, 0.0f, 0.0f, 1.0f);
    vertex(&in[2 * FLOATS], 0.0f, 1.0f, 0.0f, 1.0f);
    n = gfx3d_clip_polygon(&right, 1, in, 3, FLOATS, out);
    CHECK(n == 4);
    CHECK(inside_all(&right, 1, out, n));
    for (unsigned i = 0; i < n; i++)
        on += near(out[i * FLOATS], out[i * FLOATS + 3]);
    CHECK(on == 2);
}

/* A vertex behind the eye: nothing of the result has w below 0. */
static void
test_behind_the_eye(void)
{
    const gfx3d_clip_plane_t front = {
        { 0, 0, 0, 1 }
    };
    float                    in[3 * FLOATS];
    float                    out[(3 + 1) * FLOATS];
    unsigned                 n;

    vertex(&in[0], 0.0f, 0.0f, 0.5f, 1.0f);
    vertex(&in[FLOATS], 1.0f, 0.0f, 0.5f, -1.0f);
    vertex(&in[2 * FLOATS], 0.0f, 1.0f, 0.5f, 2.0f);
    n = gfx3d_clip_polygon(&front, 1, in, 3, FLOATS, out);
    CHECK(n == 4);
    for (unsigned i = 0; i < n; i++)
        CHECK(out[i * FLOATS + 3] >= 0.0f);
}

/* Two triangles on either side of a shared edge across a plane, the
   edge walked one way in each: the vertices cut on it are the same
   bits, so the triangles meet with no gap. */
static void
test_shared_edge_alike(void)
{
    const gfx3d_clip_plane_t right = {
        { -1, 0, 0, 1 }
    };
    float                    a[3 * FLOATS], b[3 * FLOATS];
    float                    oa[(3 + 1) * FLOATS], ob[(3 + 1) * FLOATS];
    unsigned                 na, nb, same = 0;

    vertex(&a[0], 0.1f, -0.7f, 0.3f, 1.0f);
    vertex(&a[FLOATS], 2.7f, 0.9f, -0.2f, 1.3f);
    vertex(&a[2 * FLOATS], -0.4f, 0.8f, 0.1f, 0.9f);
    memcpy(&b[0], &a[FLOATS], FLOATS * sizeof(float));
    memcpy(&b[FLOATS], &a[0], FLOATS * sizeof(float));
    vertex(&b[2 * FLOATS], 0.6f, -1.9f, 0.0f, 1.1f);
    na = gfx3d_clip_polygon(&right, 1, a, 3, FLOATS, oa);
    nb = gfx3d_clip_polygon(&right, 1, b, 3, FLOATS, ob);
    for (unsigned i = 0; i < na; i++)
        for (unsigned j = 0; j < nb; j++)
            same += !memcmp(&oa[i * FLOATS], &ob[j * FLOATS], FLOATS * sizeof(float))
                && (oa[i * FLOATS] != 0.1f);
    CHECK(na >= 3 && nb >= 3);
    CHECK(same == 1);
}

/* Random triangles against the view volume and six more planes: every
   vertex left is inside every plane, the polygon has room enough, and a
   triangle wholly inside comes back whole. */
static void
test_random(void)
{
    gfx3d_clip_plane_t planes[12];
    float              in[3 * FLOATS];
    float              out[(3 + 12) * FLOATS];
    unsigned           bad = 0, whole = 0, inside_n = 0, kept = 0;

    srand(1);
    memcpy(planes, frustum, sizeof(frustum));
    for (unsigned k = 6; k < 12; k++) {
        planes[k].k[0] = (float) (rand() % 200 - 100) / 100.0f;
        planes[k].k[1] = (float) (rand() % 200 - 100) / 100.0f;
        planes[k].k[2] = (float) (rand() % 200 - 100) / 100.0f;
        planes[k].k[3] = 1.5f;
    }
    for (unsigned t = 0; t < 1000; t++) {
        unsigned n;
        int      all_in = 1;

        for (unsigned i = 0; i < 3; i++) {
            float *v = &in[i * FLOATS];

            vertex(v, (float) (rand() % 400 - 200) / 100.0f, (float) (rand() % 400 - 200) / 100.0f,
                   (float) (rand() % 400 - 200) / 100.0f, (float) (rand() % 300 - 50) / 100.0f);
            for (unsigned k = 0; k < 12; k++)
                all_in &= side(planes[k].k, v) >= 0.0f;
        }
        n = gfx3d_clip_polygon(planes, 12, in, 3, FLOATS, out);
        bad += (n > 15) || (n && n < 3) || !inside_all(planes, 12, out, n);
        if (all_in) {
            inside_n++;
            whole += (n == 3) && !memcmp(in, out, sizeof(in));
        }
        kept += n != 0;
    }
    CHECK(bad == 0);
    CHECK(kept > 50 && inside_n > 0 && whole == inside_n);
}

/* A vertex whose position is not a number is outside every plane; the
   rest of the polygon comes back without a NaN in it. */
static void
test_nan_vertex(void)
{
    float    in[3 * FLOATS];
    float    out[(3 + 6) * FLOATS];
    unsigned n, nans = 0;

    vertex(&in[0], -0.5f, -0.5f, 0.0f, 1.0f);
    vertex(&in[FLOATS], 0.5f, -0.5f, 0.0f, 1.0f);
    vertex(&in[2 * FLOATS], 0.0f, 0.5f, 0.0f, 1.0f);
    in[2 * FLOATS + 3] = NAN;
    n                  = gfx3d_clip_polygon(frustum, 6, in, 3, FLOATS, out);
    for (unsigned i = 0; i < n * FLOATS; i++)
        nans += isnan(out[i]);
    CHECK(nans == 0);
}

static void
test_segments(void)
{
    const gfx3d_clip_plane_t right = {
        { -1, 0, 0, 1 }
    };
    float                    v0[FLOATS], v1[FLOATS], s0[FLOATS], s1[FLOATS];

    vertex(v0, -0.5f, 0.2f, 0.0f, 1.0f);
    vertex(v1, 0.5f, -0.2f, 0.1f, 1.0f);
    memcpy(s0, v0, sizeof(v0));
    memcpy(s1, v1, sizeof(v1));
    CHECK(gfx3d_clip_segment(frustum, 6, s0, s1, FLOATS));
    CHECK(!memcmp(s0, v0, sizeof(v0)) && !memcmp(s1, v1, sizeof(v1)));

    vertex(s0, 2.0f, 0.0f, 0.0f, 1.0f);
    vertex(s1, 3.0f, 0.0f, 0.0f, 1.0f);
    CHECK(!gfx3d_clip_segment(frustum, 6, s0, s1, FLOATS));

    /* crossing at the far end, then at the near one */
    vertex(s0, 0.0f, 0.0f, 0.0f, 1.0f);
    vertex(s1, 3.0f, 1.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_segment(&right, 1, s0, s1, FLOATS));
    CHECK(s0[0] == 0.0f && near(s1[0], s1[3]) && inside_all(&right, 1, s1, 1));
    vertex(s0, 3.0f, 1.0f, 0.0f, 1.0f);
    vertex(s1, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_segment(&right, 1, s0, s1, FLOATS));
    CHECK(s1[0] == 0.0f && near(s0[0], s0[3]) && inside_all(&right, 1, s0, 1));

    /* an end whose position is not a number: the other end alone */
    vertex(s0, 0.2f, 0.1f, 0.0f, 1.0f);
    vertex(s1, 0.4f, 0.0f, 0.0f, 1.0f);
    s0[3] = NAN;
    if (gfx3d_clip_segment(frustum, 6, s0, s1, FLOATS))
        for (unsigned k = 0; k < FLOATS; k++)
            CHECK(!isnan(s0[k]) && !isnan(s1[k]));
}

/* A vertex's code: a bit for each plane it lies outside, every bit for
   one that is not a number. */
static void
test_outcode(void)
{
    float v[FLOATS];

    vertex(v, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_outcode(frustum, 6, v) == 0);
    vertex(v, 2.0f, 0.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_outcode(frustum, 6, v) == (1u << X_HIGH));
    vertex(v, -2.0f, 3.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_outcode(frustum, 6, v) == ((1u << X_LOW) | (1u << Y_HIGH)));
    vertex(v, 1.0f, 0.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_outcode(frustum, 6, v) == 0); /* on a plane is inside */
    v[3] = NAN;
    CHECK(gfx3d_clip_outcode(frustum, 6, v) == 0x3f);
    CHECK(gfx3d_clip_outcode(frustum, 0, v) == 0);
    vertex(v, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(gfx3d_clip_outcode(frustum, GFX3D_CLIP_MAX_PLANES + 1, v) == ~0u); /* past the limit: outside */
}

int
main(void)
{
    test_inside_unchanged();
    test_outside_dropped();
    test_across_one_plane();
    test_behind_the_eye();
    test_shared_edge_alike();
    test_random();
    test_nan_vertex();
    test_segments();
    test_outcode();
    printf("gfx3d clip: %u failures\n", failures);
    return failures != 0;
}
