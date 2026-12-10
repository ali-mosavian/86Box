/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV10 and NV15 Celsius vertex pipeline:
 *          transform, lighting, fog, texture coordinates, culling and
 *          clipping into window vertices.
 *
 *          The vectors (nv_celsius_xf_vectors.h) were recorded from the
 *          C++ Celsius pipeline that drew through the C++ Gfx3D, before it
 *          moved onto gfx3d, from seeded random states and vertices
 *          (nv_celsius_xf_inputs.h): pretransformed and transformed
 *          vertices, perspective that puts vertices behind the eye, the
 *          light modes, fog modes and sources, texture matrices and
 *          rectangular textures, flat shading, culling, points and lines
 *          of every size, and values that are not finite. Each keeps a
 *          hash of the window vertices drawn, bit for bit. A fix that
 *          changes what a vector draws on purpose records them again:
 *          NV_XF_RECORD=<file> writes the header and passes.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/video/nvidia/vid_nv_3d.h"
#include "nv_celsius_xf_inputs.h"

typedef struct {
    uint32_t seed;
    int      refused;
    int      line;
    unsigned triangles;
    unsigned lines;
    uint64_t hash;
} nv_xf_vector_t;

#include "nv_celsius_xf_vectors.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;

/* gfx3d's log, which these tests leave silent */
void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

/* What a primitive drew, as the vectors keep it: a point as the two triangles gfx3d_point draws of it. */
static nv_xf_output_t
output_of(int result, const nv10_celsius_primitive_t *primitive)
{
    nv_xf_output_t out = { result < 0, primitive->kind == NV10_CELSIUS_LINE, 0, 0, 0xcbf29ce484222325ull };
    if (primitive->kind == NV10_CELSIUS_POINT && primitive->count) {
        const gfx3d_vertex_t *v    = &primitive->vertex[0][0];
        const float           half = primitive->size[0] * 0.5f;
        gfx3d_vertex_t        c[4];
        for (int i = 0; i < 4; i++) {
            c[i]   = *v;
            c[i].x = (i & 1) ? (v->x + half) : (v->x - half);
            c[i].y = (i & 2) ? (v->y + half) : (v->y - half);
        }
        const gfx3d_vertex_t *corners[6] = { &c[0], &c[1], &c[2], &c[1], &c[3], &c[2] };
        for (int i = 0; i < 6; i++)
            out.hash = nv_xf_hash_vertex(out.hash, corners[i]);
        out.triangles = 2;
    } else if (primitive->kind == NV10_CELSIUS_TRIANGLE) {
        for (unsigned t = 0; t < primitive->count; t++)
            for (unsigned i = 0; i < 3; i++)
                out.hash = nv_xf_hash_vertex(out.hash, &primitive->vertex[t][i]);
        out.triangles = primitive->count;
    } else if (primitive->kind == NV10_CELSIUS_LINE && primitive->count) {
        out.hash  = nv_xf_hash_vertex(out.hash, &primitive->vertex[0][0]);
        out.hash  = nv_xf_hash_vertex(out.hash, &primitive->vertex[0][1]);
        out.hash  = nv_xf_hash_word(out.hash, nv_xf_bits(primitive->size[0]));
        out.lines = 1;
    }
    return out;
}

/* Writes the vectors' header with what the pipeline draws now. */
static int
record_vectors(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return 0;
    fprintf(f, "/* NV.CelsiusXf vectors: { seed, refused, line, triangles, lines, hash of what was drawn }. Recorded from\n"
               "   the C++ Celsius vertex pipeline and again where a fix changed what it draws; see\n"
               "   vid_nv_celsius_xf_test.c. */\nstatic const nv_xf_vector_t nv_xf_vectors[] = {\n");
    for (unsigned i = 0; i < sizeof(nv_xf_vectors) / sizeof(nv_xf_vectors[0]); i++) {
        nv_xf_input_t            in;
        nv10_celsius_primitive_t primitive;
        nv_xf_input(nv_xf_vectors[i].seed, &in);
        const nv_xf_output_t out = output_of(nv10_celsius_transform(&in.raster, &in.window, in.vertices, in.count,
                                                                    &primitive),
                                             &primitive);
        fprintf(f, "    { 0x%08x, %d, %d, %u, %u, 0x%016llxull },\n", nv_xf_vectors[i].seed, out.refused, out.line,
                out.triangles, out.lines, (unsigned long long) out.hash);
    }
    fprintf(f, "};\n");
    return !fclose(f);
}

static void
test_vectors(void)
{
    unsigned failed = 0;
    for (unsigned i = 0; i < sizeof(nv_xf_vectors) / sizeof(nv_xf_vectors[0]); i++) {
        const nv_xf_vector_t    *expected = &nv_xf_vectors[i];
        nv_xf_input_t            in;
        nv10_celsius_primitive_t primitive;
        nv_xf_input(expected->seed, &in);
        const int            result = nv10_celsius_transform(&in.raster, &in.window, in.vertices, in.count, &primitive);
        const nv_xf_output_t out    = output_of(result, &primitive);
        if (out.refused != expected->refused || out.line != expected->line || out.triangles != expected->triangles || out.lines != expected->lines || out.hash != expected->hash) {
            if (failed++ < 10)
                CHECK(0, "vector %u (seed %08x): refused %d line %d triangles %u lines %u hash %016llx, "
                         "expected %d %d %u %u %016llx",
                      i, expected->seed, out.refused, out.line, out.triangles,
                      out.lines, (unsigned long long) out.hash, expected->refused, expected->line,
                      expected->triangles, expected->lines, (unsigned long long) expected->hash);
        }
    }
    CHECK(!failed, "%u of %u vectors differ", failed, (unsigned) (sizeof(nv_xf_vectors) / sizeof(nv_xf_vectors[0])));
}

static uint32_t
bits(float value)
{
    return nv_xf_bits(value);
}

/* An identity projection, the screen origin at 0 and a target of 100 x 100 pixels; bypass takes X and Y as pixels
   and Z as a fraction of the depth range. */
static void
identity(nv10_celsius_raster_t *raster, nv10_celsius_window_t *window)
{
    memset(raster, 0, sizeof(*raster));
    memset(window, 0, sizeof(*window));
    for (unsigned i = 0; i < 4; i++)
        raster->projection[i * 5] = bits(1.0f);
    for (unsigned i = 0; i < 2; i++) {
        raster->viewport_translate[i] = bits(-2048.0f);
        raster->modelview[1][i]       = bits(1.0f);
        raster->modelview[1][4 + i]   = bits(-2048.0f);
    }
    raster->modelview[1][2] = bits(65535.0f);
    raster->modelview[1][3] = bits(1.0f);
    raster->point_size      = 8;
    raster->line_width      = 8;
    raster->depth_range[1]  = bits(65536.0f);
    window->clip[2] = window->clip[3] = 100;
    window->depth_max                 = 65535.0f;
    window->texture_size[0][0] = window->texture_size[0][1] = 1.0f;
    window->texture_size[1][0] = window->texture_size[1][1] = 1.0f;
}

static void
vertex(nv10_celsius_vertex_t *v, float x, float y, float w)
{
    memset(v, 0, sizeof(*v));
    v->position[0] = bits(x * w);
    v->position[1] = bits(y * w);
    v->position[3] = bits(w);
    v->color       = 0xff0000ff;
}

/* A triangle across the left edge of the target becomes the quad inside it, drawn as a fan of two. */
static void
test_clip_left(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[3];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    vertex(&v[0], -20.0f, 10.0f, -1.0f); /* behind the eye: the window does not hold it as it is */
    vertex(&v[1], 50.0f, 10.0f, 1.0f);
    vertex(&v[2], 50.0f, 60.0f, 1.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 3, &out) == 1 && out.kind == NV10_CELSIUS_TRIANGLE,
          "a clipped triangle reaches the window");
    CHECK(out.count == 2, "the left plane leaves a quad, %u triangles", out.count);
    for (unsigned t = 0; t < out.count; t++)
        for (unsigned i = 0; i < 3; i++)
            CHECK(out.vertex[t][i].x >= -0.001f && out.vertex[t][i].attr.tex[0].w > 0.0f,
                  "triangle %u vertex %u at x %f, w %f", t, i, out.vertex[t][i].x, out.vertex[t][i].attr.tex[0].w);
}

/* All three vertices behind the eye: nothing reaches the window. */
static void
test_behind_eye(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[3];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    vertex(&v[0], 10.0f, 10.0f, -1.0f);
    vertex(&v[1], 50.0f, 10.0f, -1.0f);
    vertex(&v[2], 50.0f, 60.0f, -1.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 3, &out) == 0 && out.kind == NV10_CELSIUS_NOTHING,
          "a triangle behind the eye shows nothing");
}

/* A line from behind the eye is cut where it crosses into the target; one wholly outside is gone but still reached
   the window as a line. */
static void
test_clip_line(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[2];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    vertex(&v[0], 30.0f, 30.0f, -1.0f);
    vertex(&v[1], 70.0f, 30.0f, 1.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 2, &out) == 1 && out.kind == NV10_CELSIUS_LINE && out.count == 1,
          "a line half behind the eye is drawn");
    CHECK(out.vertex[0][0].x >= -0.001f && out.vertex[0][0].x <= 100.001f, "its first end moved to x %f",
          out.vertex[0][0].x);
    CHECK(out.size[0] == 1.0f, "a LINE_WIDTH of 8 is one pixel wide, not %f", out.size[0]);
    vertex(&v[0], -30.0f, 30.0f, -1.0f);
    vertex(&v[1], -70.0f, 30.0f, 1.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 2, &out) == 1 && out.kind == NV10_CELSIUS_LINE && !out.count,
          "a line outside the target draws nothing");
}

/* Culling drops back faces; pretransformed vertices keep their depth. */
static void
test_cull(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[3];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    raster.tl_mode     = 1;
    raster.cull_enable = 1;
    raster.cull_face   = 0x0405; /* BACK */
    raster.front_face  = 0x0901; /* CCW */
    vertex(&v[0], 10.0f, 10.0f, 1.0f);
    vertex(&v[1], 10.0f, 60.0f, 1.0f);
    vertex(&v[2], 60.0f, 10.0f, 1.0f);
    v[0].position[2] = v[1].position[2] = v[2].position[2] = bits(0.25f);
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 1 && out.vertex[0][0].attr.z == 0.25f, "a front face is drawn at its own depth");
    const nv10_celsius_vertex_t swap = v[1];
    v[1]                             = v[2];
    v[2]                             = swap;
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 0, "a back face is culled");
}

/* Bypass scales the submitted position by transform row 0Ch and offsets it by row 0Dh, the 0440h and 0450h rows
   (envytools' XF model; nvSetCelsiusTransform writes 1, 1, the depth scale and 1, and -2047.53125 twice). The window
   keeps the -2048 bias. */
static int
near(float value, float want)
{
    return value - want < 1e-5f && want - value < 1e-5f;
}

/* TEX_FORMAT bits 27 (S) and 31 (T), which nvSetCelsiusTextureState (XP 29.57) sets for D3DRS_WRAPn: the cylindrical
   wrap of the legacy classes, whose FORMAT bits NV10 carries into these. A wrapped coordinate takes the short way
   round between a triangle's vertices: the second and third move by whole maps to within half a map of the first. */
static void
test_cylindrical_wrap(void)
{
    static const float st[3][2] = {
        { 0.9f, 0.9f },
        { 0.1f, 0.2f },
        { 0.8f, 0.1f }
    };
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[3];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    raster.tl_mode = 1;
    vertex(&v[0], 10.0f, 10.0f, 1.0f);
    vertex(&v[1], 60.0f, 10.0f, 1.0f);
    vertex(&v[2], 10.0f, 60.0f, 1.0f);
    for (unsigned i = 0; i < 3; i++) {
        v[i].texture[1][0] = bits(st[i][0]);
        v[i].texture[1][1] = bits(st[i][1]);
        v[i].texture[1][3] = bits(1.0f);
    }
    raster.texture[1].format = 0x11001000u | 1u << 27; /* repeat, wrap S */
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 1 && near(out.vertex[0][1].attr.tex[1].s, 1.1f) && near(out.vertex[0][2].attr.tex[1].s, 0.8f) && near(out.vertex[0][1].attr.tex[1].t, 0.2f),
          "S wraps: %f %f, T %f", out.vertex[0][1].attr.tex[1].s, out.vertex[0][2].attr.tex[1].s,
          out.vertex[0][1].attr.tex[1].t);
    raster.texture[1].format = 0x11001000u | 1u << 31; /* wrap T */
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 1 && near(out.vertex[0][1].attr.tex[1].s, 0.1f) && near(out.vertex[0][1].attr.tex[1].t, 1.2f) && near(out.vertex[0][2].attr.tex[1].t, 1.1f),
          "T wraps: S %f, T %f %f", out.vertex[0][1].attr.tex[1].s, out.vertex[0][1].attr.tex[1].t,
          out.vertex[0][2].attr.tex[1].t);
    raster.texture[1].format = 0x11001000u;
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 1 && near(out.vertex[0][1].attr.tex[1].s, 0.1f) && near(out.vertex[0][2].attr.tex[1].t, 0.1f),
          "without the bits: %f %f", out.vertex[0][1].attr.tex[1].s, out.vertex[0][2].attr.tex[1].t);
}

static void
test_bypass_rows(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    raster.tl_mode      = 1;
    const float rows[8] = { 2.0f, 2.0f, -0.5f * 65535.0f, 0.5f, 3.0f - 2048.0f, 1.0f - 2048.0f, 65535.0f, 0.0f };
    for (unsigned i = 0; i < 8; i++)
        raster.modelview[1][i] = bits(rows[i]);
    vertex(&v, 10.0f, 20.0f, 1.0f);
    v.position[2] = bits(0.2f);
    v.position[3] = bits(4.0f);
    CHECK(nv10_celsius_transform(&raster, &window, &v, 1, &out) == 1 && out.count == 1, "the point is drawn");
    const gfx3d_vertex_t *p = &out.vertex[0][0];
    CHECK(p->x == 23.0f && p->y == 41.0f && fabsf(p->attr.z - 0.9f) < 1e-6f && p->attr.tex[0].w == 2.0f,
          "window %f, %f, z %f, w %f", p->x, p->y, p->attr.z, p->attr.tex[0].w);

    /* XF mode A bit 29 (400F40h; NV10's legacy classes set it for ORIGIN CENTER) offsets by row 0Eh, the 0460h row */
    const float row_e[4] = { 5.0f - 2048.0f, 7.0f - 2048.0f, 0.5f * 65535.0f, 0.0f };
    for (unsigned i = 0; i < 4; i++)
        raster.modelview[1][8 + i] = bits(row_e[i]);
    raster.bypass_offset_e = 1;
    CHECK(nv10_celsius_transform(&raster, &window, &v, 1, &out) == 1 && out.count == 1, "the point is drawn");
    CHECK(p->x == 25.0f && p->y == 47.0f && fabsf(p->attr.z - 0.4f) < 1e-6f && p->attr.tex[0].w == 2.0f,
          "row 0Eh: window %f, %f, z %f, w %f", p->x, p->y, p->attr.z, p->attr.tex[0].w);
}

/* The depth range (0394h/0398h, depth units) is the view volume's near and far: nothing outside it is drawn, as
   nvSetCelsiusTransform gives it the viewport's MinZ and MaxZ times the Z scale. A triangle from Z 0.375 to 0.75 of
   the range 0.25 to 0.5 keeps the part up to 0.5, its texture coordinate cut perspective-correct; one at 0.75 and
   points and lines outside draw nothing, in T&L and bypass alike. */
static void
test_depth_range(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[3];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    raster.depth_range[0] = bits(0.25f * 65535.0f);
    raster.depth_range[1] = bits(0.5f * 65535.0f);
    vertex(&v[0], 10.0f, 10.0f, 1.0f);
    vertex(&v[1], 10.0f, 60.0f, 1.0f);
    vertex(&v[2], 60.0f, 10.0f, 2.0f);
    v[0].position[2] = v[1].position[2] = bits(0.375f * 65535.0f);
    v[2].position[2]                    = bits(0.75f * 65535.0f * 2.0f);
    v[2].texture[0][0]                  = bits(1.0f);
    v[0].texture[0][3] = v[1].texture[0][3] = v[2].texture[0][3] = bits(1.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 3, &out) == 1 && out.count == 2,
          "a triangle across far is a quad, %u triangles", out.count);
    float largest = 0.0f, s = -1.0f;
    for (unsigned t = 0; t < out.count; t++)
        for (unsigned i = 0; i < 3; i++) {
            const gfx3d_vertex_t *p = &out.vertex[t][i];
            largest                 = largest < p->attr.z ? p->attr.z : largest;
            if (p->y == 10.0f && p->x > 10.0f)
                s = p->attr.tex[0].s;
        }
    /* the cut on y = 10 is at x = 10 + 50 x (1/3) in the window; s = (1/3 x 0.5) / (2/3 x 1 + 1/3 x 0.5) */
    CHECK(fabsf(largest - 0.5f) < 1e-6f && fabsf(s - 0.2f) < 1e-5f, "the cut at Z %f, s %f", largest, s);

    v[0].position[2] = v[1].position[2] = bits(0.75f * 65535.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 3, &out) == 1 && out.count == 0, "a triangle past far is gone");
    CHECK(nv10_celsius_transform(&raster, &window, v, 1, &out) == 1 && out.count == 0, "a point past far is gone");
    v[0].position[2] = bits(0.375f * 65535.0f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 2, &out) == 1 && out.count == 1 && fabsf(out.vertex[0][1].attr.z - 0.5f) < 1e-6f, "a line across far ends at it, Z %f", out.vertex[0][1].attr.z);

    raster.tl_mode = 1;
    vertex(&v[0], 10.0f, 10.0f, 1.0f);
    v[0].position[2] = bits(0.1f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 1, &out) == 1 && out.count == 0,
          "a bypass point before near is gone");
    v[0].position[2] = bits(0.375f);
    CHECK(nv10_celsius_transform(&raster, &window, v, 1, &out) == 1 && out.count == 1,
          "a bypass point inside is drawn");
}

/* A cube map's unit takes (s, t, r) after its matrix as the direction, not divided by q, times the RHW, which gfx3d
   interpolates as it is; the other unit keeps s / q with the RHW as its w. */
static void
test_cube_coordinates(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    window.cube[0] = 1;
    vertex(&v, 10.0f, 20.0f, 2.0f);
    for (unsigned unit = 0; unit < 2; unit++) {
        v.texture[unit][0] = bits(0.5f);
        v.texture[unit][1] = bits(-0.25f);
        v.texture[unit][2] = bits(2.0f);
        v.texture[unit][3] = bits(4.0f);
    }
    CHECK(nv10_celsius_transform(&raster, &window, &v, 1, &out) == 1 && out.count == 1, "the point is drawn");
    const gfx3d_coord_t *cube = &out.vertex[0][0].attr.tex[0], *flat = &out.vertex[0][0].attr.tex[1];
    CHECK(cube->s == 0.25f && cube->t == -0.125f && cube->w == 1.0f, "the direction times the RHW: %f, %f, %f",
          cube->s, cube->t, cube->w);
    CHECK(flat->s == 0.125f && flat->t == -0.0625f && flat->w == 0.5f, "unit 1: %f, %f, w %f", flat->s, flat->t,
          flat->w);
}

/* The fog factor of a point at (10, 20) with z, w and vertex fog `fog`. */
static float
point_fog(const nv10_celsius_raster_t *raster, const nv10_celsius_window_t *window, float z, float w, float fog)
{
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    vertex(&v, 10.0f, 20.0f, w);
    v.position[2] = bits(z);
    v.fog         = bits(fog);
    nv10_celsius_transform(raster, window, &v, 1, &out);
    return out.count ? out.vertex[0][0].attr.fog : -1.0f;
}

/* Fog (envytools' XF model): T&L makes v = k0 f0 + k1 f1 + k2 f2, (f0, f1, f2) = (c, F, F^2) for the vertex fog F
   with c transform row 36h Z; bypass makes v = k0 s + b, s the vertex fog, Z or 1/RHW for sources 0, 1 and 2, b the
   sum of light row 28h for source 0 and of row 29h for 1 and 2. LINEAR gives v - 1, EXP 2^(16 (v - 1.5)) and EXP2
   2^(-32 (v - 1.5)^2): NVIDIA's Direct3D constants (nvCelsiusSetFogMode: bias 1.5, k -0.090168074 x density for EXP,
   -density / (2 sqrt(5.5452)) for EXP2) make those e^-(density d) and e^-(density d)^2. */
static void
test_fog(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_window_t window;
    identity(&raster, &window);
    raster.fog_enable       = 1;
    raster.tl_mode          = 1;
    raster.fog_mode         = 0x2601;
    raster.fog_source       = 1;
    raster.fog_coeff[0]     = bits(-1.0f / 0.6f);
    raster.scene_ambient[0] = bits(0.8f / 0.6f + 1.0f);
    float f                 = point_fog(&raster, &window, 0.5f, 1.0f, 0);
    CHECK(fabsf(f - 0.5f) < 1e-5f, "bypass linear fog from Z: %f", f);
    raster.fog_mode         = 0x0800;
    raster.fog_source       = 2;
    raster.fog_coeff[0]     = bits(-0.090168074f * 0.05f);
    raster.scene_ambient[0] = bits(1.5f);
    f                       = point_fog(&raster, &window, 0, 1.0f / 20.0f, 0);
    CHECK(fabsf(f - expf(-1.0f)) < 1e-4f, "bypass EXP fog from 1/RHW: %f", f);
    raster.fog_mode       = 0x0801;
    raster.fog_source     = 0;
    raster.fog_coeff[0]   = bits(-1.0f / (2.0f * sqrtf(5.5452f)));
    raster.distant_eye[1] = bits(1.5f);
    f                     = point_fog(&raster, &window, 0, 1.0f, 1.0f);
    CHECK(fabsf(f - expf(-1.0f)) < 1e-3f, "bypass EXP2 fog from the vertex fog: %f", f);

    raster.tl_mode           = 0;
    raster.fog_mode          = 0x0800;
    raster.xf_constant[1][2] = bits(1.0f);
    raster.fog_coeff[0]      = bits(1.0f);
    raster.fog_coeff[1]      = bits(0.125f);
    raster.fog_coeff[2]      = bits(0.0625f);
    f                        = point_fog(&raster, &window, 0, 1.0f, 2.0f);
    CHECK(fabsf(f - 1.0f) < 1e-5f, "T&L EXP fog: v = 1 + 0.25 + 0.25, %f", f);
}

/* The size of a point at (x, y, 0) in eye space. */
static float
point_size(const nv10_celsius_raster_t *raster, const nv10_celsius_window_t *window, float x, float y)
{
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    vertex(&v, x, y, 1.0f);
    nv10_celsius_transform(raster, window, &v, 1, &out);
    return out.count ? out.size[0] : -1.0f;
}

/* Point parameters (0318h) size T&L points by the eye distance d (envytools' LT model): s = clamp(1/sqrt(P0 + P1 d +
   P2 d^2) + P6, 0, 1) P3 + light row 2Ch X + P7, truncated to eighths. nvSetCelsiusMiscState writes Direct3D's point
   scale as P0-P2 = (A, B, C) (range / (size height))^2, P3 = range, P6 = -min / range and P7 = min: POINTSIZE 8, A
   4096 and maximum 64 on a 32-pixel viewport give 8 x 32 / 64 = 4 pixels. Without them, and in bypass, 03ECh. */
static void
test_point_parameters(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_window_t window;
    identity(&raster, &window);
    for (unsigned i = 0; i < 4; i++)
        raster.modelview[0][i * 5] = bits(1.0f);
    raster.eye_position[3]    = bits(1.0f);
    raster.point_size         = 24;
    raster.raster_enables     = NV10_CELSIUS_POINT_PARAMETERS_ENABLE;
    raster.point_parameter[0] = bits(4096.0f / 16.0f);
    raster.point_parameter[3] = bits(64.0f);
    float size                = point_size(&raster, &window, 10.0f, 20.0f);
    CHECK(size == 4.0f, "Direct3D's point scale of A alone: %f", size);
    raster.point_parameter[0] = 0;
    raster.point_parameter[2] = bits(1.0f / 16.0f);
    size                      = point_size(&raster, &window, 30.0f, 40.0f);
    CHECK(size == 5.0f, "C alone at distance 50: 256 / 50 truncated to eighths, %f", size);
    raster.point_parameter[2] = 0;
    raster.point_parameter[0] = bits(1.0e-6f);
    raster.point_parameter[3] = bits(16.0f);
    raster.point_parameter[7] = bits(1.0f);
    raster.secondary_base[0]  = bits(2.0f);
    size                      = point_size(&raster, &window, 10.0f, 20.0f);
    CHECK(size == 19.0f, "the scale clamps at 1, plus row 2Ch X and P7: %f", size);
    raster.point_parameter[6] = bits(-2000.0f); /* 1/sqrt(1e-6) = 1000 */
    size                      = point_size(&raster, &window, 10.0f, 20.0f);
    CHECK(size == 3.0f, "a negative scale gives 0: %f", size);
    raster.point_parameter[6] = 0;
    raster.point_parameter[0] = bits(-1.0f);
    size                      = point_size(&raster, &window, 10.0f, 20.0f);
    CHECK(size == 19.0f, "the root of a negative sum is +inf, which clamps to 1: %f", size);
    raster.point_parameter[6] = bits(-2000.0f);
    raster.raster_enables     = 0;
    size                      = point_size(&raster, &window, 10.0f, 20.0f);
    CHECK(size == 3.0f, "without point parameters, 03ECh: %f", size);
    raster.raster_enables     = NV10_CELSIUS_POINT_PARAMETERS_ENABLE;
    raster.point_parameter[6] = 0;
    raster.tl_mode            = 1;
    size                      = point_size(&raster, &window, 10.0f, 20.0f);
    CHECK(size == 3.0f, "bypass takes 03ECh: %f", size);
}

/* Vertex weighting (0328h, envytools' XF model): eye.xyz = w E0 + (k - w) E1 for modelview 0 and 1 and k transform
   row 3Ah, clip = projection . eye; the normal blends the same way through both inverse modelviews. Modelview 1
   moves X by 12: weight 1 keeps x, 0 adds 12 and 0.25 adds 9; k = 2 with weight 0 doubles x + 12. A normal that only
   inverse modelview 0 turns towards the light is lit by the weight. */
static void
test_vertex_weight(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    memset(raster.modelview[1], 0, sizeof(raster.modelview[1]));
    for (unsigned i = 0; i < 4; i++) {
        raster.modelview[0][i * 5] = raster.modelview[1][i * 5] = bits(1.0f);
        raster.weight_base[i]                                   = bits(1.0f);
    }
    raster.modelview[1][3]        = bits(12.0f);
    raster.raster_enables         = NV10_CELSIUS_VERTEX_WEIGHT_ENABLE;
    static const float weights[]  = { 1.0f, 0.0f, 0.25f };
    static const float expected[] = { 10.0f, 22.0f, 19.0f };
    vertex(&v, 10.0f, 20.0f, 1.0f);
    for (unsigned i = 0; i < 3; i++) {
        v.weight = bits(weights[i]);
        CHECK(nv10_celsius_transform(&raster, &window, &v, 1, &out) == 1 && out.count == 1 && out.vertex[0][0].x == expected[i] && out.vertex[0][0].y == 20.0f, "weight %f: x %f, y %f", weights[i],
              out.vertex[0][0].x, out.vertex[0][0].y);
    }
    raster.weight_base[0] = bits(2.0f);
    v.weight              = 0;
    nv10_celsius_transform(&raster, &window, &v, 1, &out);
    CHECK(out.count == 1 && out.vertex[0][0].x == 44.0f, "k 2, weight 0: x %f", out.vertex[0][0].x);

    raster.weight_base[0]        = bits(1.0f);
    raster.lighting              = 1;
    raster.lights                = 1;
    raster.material_factor[3]    = bits(1.0f);
    raster.light[0].direction[2] = bits(1.0f);
    for (unsigned c = 0; c < 3; c++)
        raster.light[0].diffuse[c] = bits(1.0f);
    raster.inverse_modelview[0][10] = bits(1.0f);
    v.normal[2]                     = bits(1.0f);
    v.weight                        = bits(0.5f);
    nv10_celsius_transform(&raster, &window, &v, 1, &out);
    CHECK(out.count == 1 && out.vertex[0][0].attr.r == 127.5f, "the normal at weight 0.5 lights half: %f",
          out.vertex[0][0].attr.r);
}

/* Texgen in T&L (envytools' XF model) for a vertex at object (10, 20, 0) and eye (0, 0, -10), with OpenGL's sphere
   and reflection constants in transform rows 35h-37h: EYE_LINEAR and OBJECT_LINEAR dot plane j with the eye-space and
   object-space position; for normal (0.6, 0, 0.8) and the eye at the origin, REFLECTION_MAP gives OpenGL's
   r = u - 2 n (n . u) = (0.96, 0, 0.28), SPHERE_MAP 0.5 r / |r + (0, 0, 1)| + 0.5 = (0.8, 0.5), NORMAL_MAP n. Bypass
   keeps the vertex's coordinates. */
static void
test_texgen(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    static const float constants[3][4] = {
        { 2,    2,    2, 2 },
        { 0,    0,    1, 0 },
        { 0.5f, 0.5f, 0, 0 }
    };
    for (unsigned i = 0; i < 4; i++) {
        raster.modelview[0][i * 5] = raster.inverse_modelview[0][i * 5] = bits(1.0f);
        for (unsigned row = 0; row < 3; row++)
            raster.xf_constant[row][i] = bits(constants[row][i]);
    }
    raster.modelview[0][3]  = bits(-10.0f);
    raster.modelview[0][7]  = bits(-20.0f);
    raster.modelview[0][11] = bits(-10.0f);
    vertex(&v, 10.0f, 20.0f, 1.0f);
    v.normal[0] = bits(0.6f);
    v.normal[2] = bits(0.8f);
    for (unsigned unit = 0; unit < 2; unit++) {
        v.texture[unit][0] = bits(0.75f);
        v.texture[unit][1] = bits(0.25f);
        v.texture[unit][3] = bits(1.0f);
    }
    raster.texgen_mode[0][0]  = 0x2400; /* EYE_LINEAR */
    raster.texgen_mode[0][1]  = 0x2401; /* OBJECT_LINEAR */
    raster.texgen_coeff[0][0] = raster.texgen_coeff[0][2] = bits(1.0f);
    raster.texgen_coeff[0][3]                             = bits(0.25f);
    raster.texgen_coeff[0][5]                             = bits(0.25f);
    raster.texgen_coeff[0][7]                             = bits(0.5f);
    raster.texgen_mode[1][0] = raster.texgen_mode[1][1] = 0x2402; /* SPHERE_MAP */
    CHECK(nv10_celsius_transform(&raster, &window, &v, 1, &out) == 1 && out.count == 1, "the point is drawn");
    const gfx3d_coord_t *tex = out.vertex[0][0].attr.tex;
    CHECK(tex[0].s == -9.75f && tex[0].t == 5.5f, "eye and object linear: %f, %f", tex[0].s, tex[0].t);
    CHECK(fabsf(tex[1].s - 0.8f) < 1e-5f && fabsf(tex[1].t - 0.5f) < 1e-5f, "sphere map: %f, %f", tex[1].s, tex[1].t);
    raster.texgen_mode[1][0] = 0x8512; /* REFLECTION_MAP */
    raster.texgen_mode[1][1] = 0x8511; /* NORMAL_MAP */
    nv10_celsius_transform(&raster, &window, &v, 1, &out);
    CHECK(fabsf(tex[1].s - 0.96f) < 1e-5f && fabsf(tex[1].t) < 1e-6f, "reflection and normal: %f, %f", tex[1].s,
          tex[1].t);
    raster.tl_mode = 1;
    nv10_celsius_transform(&raster, &window, &v, 1, &out);
    CHECK(out.count == 1 && tex[0].s == 0.75f && tex[1].t == 0.25f, "bypass: %f, %f", tex[0].s, tex[1].t);
}

/* The colours of a lit point whose normal (0, 0, 1) faces light 0, nonpositional along `light` (direction 0834h) with
   only a specular colour, blue, and half vector (0, 0, 1), as nvclass's specular cases set it. */
static gfx3d_attr_t
specular_point(nv10_celsius_raster_t *raster, const nv10_celsius_window_t *window, float light, uint32_t secondary)
{
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    raster->lighting                 = 1;
    raster->lights                   = 1;
    raster->material_factor[3]       = bits(1.0f);
    raster->inverse_modelview[0][10] = bits(1.0f);
    raster->light[0].direction[2]    = bits(light);
    raster->light[0].half_vector[2]  = bits(1.0f);
    raster->light[0].specular[2]     = bits(1.0f);
    vertex(&v, 10.0f, 20.0f, 1.0f);
    v.normal[2] = bits(1.0f);
    v.color     = 0xff00ff00;
    v.secondary = secondary;
    nv10_celsius_transform(raster, window, &v, 1, &out);
    return out.vertex[0][0].attr;
}

/* Specular (envytools' LT model), k0-k5 the shininess words. Without LOCAL_VIEWER a nonpositional light takes
   x = N . H for its half vector: s = (x + k0) / (x k1 + k2), 1 for k = (0, 0, 1). With it H = V + L, V the unit vector
   to the eye position: the eye at (10, 1000, 0) and L = (1, 0, 0) give x = 0, and s = (x^2 + h k3) / (x^2 k4 + h k5)
   is 0.5 for k3 = 1, k5 = 2 (light row 28h, (0, 0, 1), would give 0.75). A light behind the surface gives none. The term goes to the secondary colour with
   SEPARATE_SPECULAR, times the vertex secondary with COLOR_MATERIAL bit 3 and VERTEX_SPECULAR. Unlit T&L passes the
   vertex secondary on only with LIGHT_MODEL bits 0 and 1, else light row 2Ch. */
static void
test_specular(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_window_t window;
    identity(&raster, &window);
    raster.shininess[2] = bits(1.0f);
    gfx3d_attr_t attr   = specular_point(&raster, &window, 1.0f, 0);
    CHECK(attr.b == 255.0f && attr.sb == 0.0f, "the half vector's highlight in the primary: %f, %f", attr.b, attr.sb);
    attr = specular_point(&raster, &window, -1.0f, 0);
    CHECK(attr.b == 0.0f, "a light behind the surface gives no highlight: %f", attr.b);

    identity(&raster, &window);
    raster.modelview[0][0] = raster.modelview[0][5] = raster.modelview[0][15] = bits(1.0f);
    raster.light_model                                                        = NV10_CELSIUS_LOCAL_VIEWER;
    raster.eye_position[0]                                                    = bits(10.0f);
    raster.eye_position[1]                                                    = bits(1000.0f);
    raster.distant_eye[2]                                                     = bits(1.0f);
    raster.shininess[3]                                                       = bits(1.0f);
    raster.shininess[5]                                                       = bits(2.0f);
    raster.light[0].direction[0]                                              = bits(1.0f);
    attr                                                                      = specular_point(&raster, &window, 0.0f, 0);
    CHECK(attr.b == 127.5f, "the local viewer's highlight: %f", attr.b);

    raster.light_model |= NV10_CELSIUS_SEPARATE_SPECULAR;
    raster.secondary_base[0] = bits(0.5f);
    attr                     = specular_point(&raster, &window, 0.0f, 0);
    CHECK(attr.b == 0.0f && attr.sb == 127.5f && attr.sr == 127.5f, "separate: primary %f, secondary %f, %f", attr.b,
          attr.sb, attr.sr);
    raster.light_model |= NV10_CELSIUS_VERTEX_SPECULAR;
    raster.color_material = 8;
    attr                  = specular_point(&raster, &window, 0.0f, 0x00330000);
    CHECK(attr.sb == 25.5f, "times the vertex secondary 33h: %f", attr.sb);

    raster.lighting = 0;
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    vertex(&v, 10.0f, 20.0f, 1.0f);
    v.secondary = 0x00112233;
    nv10_celsius_transform(&raster, &window, &v, 1, &out);
    CHECK(out.vertex[0][0].attr.sr == 0x33 && out.vertex[0][0].attr.sb == 0x11, "unlit, bits 0 and 1 pass it: %f",
          out.vertex[0][0].attr.sr);
    raster.light_model = 2;
    nv10_celsius_transform(&raster, &window, &v, 1, &out);
    CHECK(out.vertex[0][0].attr.sr == 127.5f && out.vertex[0][0].attr.sb == 0.0f, "unlit, else row 2Ch: %f",
          out.vertex[0][0].attr.sr);
}

/* The colours of a lit point at (10, 20, 0) under spot light 0 at (10, 20, 100), with a red diffuse and a green ambient
   colour, normal (0, 0, 1) and no attenuation, its spot words k (0840h-0848h) and spot direction d (084Ch-0858h). */
static gfx3d_attr_t
spot_point(const float k[3], const float d[4])
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v;
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    for (unsigned i = 0; i < 4; i++)
        raster.modelview[0][i * 5] = bits(1.0f);
    raster.lighting                 = 1;
    raster.lights                   = 3;
    raster.material_factor[3]       = bits(1.0f);
    raster.inverse_modelview[0][10] = bits(1.0f);
    nv10_celsius_light_t *light     = &raster.light[0];
    light->position[0]              = bits(10.0f);
    light->position[1]              = bits(20.0f);
    light->position[2]              = bits(100.0f);
    light->half_vector[0]           = bits(1.0f); /* attenuation 1 */
    light->diffuse[0]               = bits(1.0f);
    light->ambient[1]               = bits(1.0f);
    for (unsigned i = 0; i < 3; i++)
        light->spot[i] = bits(k[i]);
    for (unsigned i = 0; i < 4; i++)
        light->spot_direction[i] = bits(d[i]);
    vertex(&v, 10.0f, 20.0f, 1.0f);
    v.normal[2] = bits(1.0f);
    out.count   = 0;
    CHECK(nv10_celsius_transform(&raster, &window, &v, 1, &out) == 1 && out.count == 1, "a spot-lit point is drawn");
    return out.vertex[0][0].attr;
}

/* Light mode 3, the spot light (rnndb DIRECTIONAL), is a positional light whose attenuation is times a spot factor.
   With L the unit vector to the light, t = L . d + d[3], at most 1, and the factor is (t + k0) / (t k1 + k2), 0 when
   t + k0 < 0: the specular term's form, which both drivers' words fit. Mesa (nv10_get_spot_coeff) sends d = -c axis,
   d[3] = 1 - c, so t runs from 1 on the axis to 0 at the cutoff, and k from the exponent and c; NVIDIA's Direct3D
   driver (nvLightSetLight) the same t, 0 at the outer cone and 1 at the inner, and k = (a, b, a + 1 - b) of the
   specular power table, which is 1 at t = 1 and needs t held at 1 inside the inner cone. */
static void
test_spot(void)
{
    const float  c       = 1.0f / (1.0f - 0.8660254f); /* Mesa, a 30 degree cutoff, exponent 0 */
    const float  mesa[3] = { c - 1.0f, -3.80e-05f, c - 0.01f };
    const float  down[4] = { 0, 0, c, 1.0f - c }, away[4] = { 0, 0, -c, 1.0f - c };
    gfx3d_attr_t attr = spot_point(mesa, down);
    CHECK(attr.r == 255.0f && attr.g == 255.0f, "on the axis, Mesa's words light it fully: %f, %f", attr.r, attr.g);
    attr = spot_point(mesa, away);
    CHECK(attr.r == 0.0f && attr.g == 0.0f, "behind the cone, t + k0 < 0: %f, %f", attr.r, attr.g);

    const float half[3] = { 0, 0, 1.0f }, half_way[4] = { 0, 0, 1.0f, -0.5f };
    attr = spot_point(half, half_way);
    CHECK(attr.r == 127.5f && attr.g == 127.5f, "t = 0.5, k = (0, 0, 1): the factor is 0.5 on both terms: %f, %f",
          attr.r, attr.g);
    const float flat[3] = { 0, 1.0f, 0 }, outer[4] = { 0, 0, 1.0f, -1.5f };
    attr = spot_point(flat, outer);
    CHECK(attr.r == 0.0f, "power 0, (0, 1, 0), is 0 outside the outer cone, t = -0.5: %f", attr.r);
    const float table[3] = { 0, -1.0f, 2.0f }, inner[4] = { 0, 0, 3.0f, 0 };
    attr = spot_point(table, inner);
    CHECK(attr.r == 255.0f, "inside the inner cone t = 3 is held at 1, (a, b, a + 1 - b) gives 1: %f", attr.r);
}

/* POLYGON_MODE (038Ch front, 0390h back): LINE draws the edge from each vertex with its edge flag to the next as a
   line of LINE_WIDTH, POINT each such vertex as a point of POINT_SIZE, FILL the triangle; culling goes first. */
static void
test_polygon_mode(void)
{
    nv10_celsius_raster_t    raster;
    nv10_celsius_window_t    window;
    nv10_celsius_vertex_t    v[3];
    nv10_celsius_primitive_t out;
    identity(&raster, &window);
    raster.front_face      = 0x0901; /* CCW */
    raster.polygon_mode[0] = 0x1b01; /* front LINE */
    raster.polygon_mode[1] = 0x1b00; /* back POINT */
    raster.line_width      = 16;
    raster.point_size      = 24;
    vertex(&v[0], 10.0f, 10.0f, 1.0f);
    vertex(&v[1], 10.0f, 60.0f, 1.0f);
    vertex(&v[2], 60.0f, 10.0f, 1.0f);
    for (unsigned i = 0; i < 3; i++)
        v[i].edge = 1;
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.kind == NV10_CELSIUS_LINE && out.count == 3 && out.size[0] == 2.0f && out.vertex[2][0].x == 60.0f && out.vertex[2][1].x == 10.0f, "a front face in LINE: kind %u, %u lines", out.kind, out.count);
    v[1].edge = 0;
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 2 && out.vertex[1][0].x == 60.0f, "an edge flag of 0 hides its edge: %u lines", out.count);
    const nv10_celsius_vertex_t swap = v[1];
    v[1]                             = v[2];
    v[2]                             = swap;
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.kind == NV10_CELSIUS_POINT && out.count == 2 && out.size[1] == 3.0f && out.vertex[1][0].x == 60.0f,
          "a back face in POINT: kind %u, %u points", out.kind, out.count);
    raster.cull_enable = 1;
    raster.cull_face   = 0x0405; /* BACK */
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.count == 0, "a culled face draws nothing: %u", out.count);
    raster.polygon_mode[0] = 0x1b02;
    v[2]                   = v[1];
    v[1]                   = swap;
    nv10_celsius_transform(&raster, &window, v, 3, &out);
    CHECK(out.kind == NV10_CELSIUS_TRIANGLE && out.count == 1, "FILL: kind %u", out.kind);
}

int
main(void)
{
    const char *record = getenv("NV_XF_RECORD");
    if (record)
        return record_vectors(record) ? EXIT_SUCCESS : EXIT_FAILURE;
    test_vectors();
    test_bypass_rows();
    test_cylindrical_wrap();
    test_depth_range();
    test_cube_coordinates();
    test_fog();
    test_point_parameters();
    test_vertex_weight();
    test_texgen();
    test_specular();
    test_spot();
    test_polygon_mode();
    test_clip_left();
    test_behind_eye();
    test_clip_line();
    test_cull();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
