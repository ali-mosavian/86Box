/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Seeded Celsius vertex pipeline inputs for the NV.CelsiusXf
 *          vectors: a raster state, a window and one to three vertices
 *          from a number. Every value is made with integer arithmetic and
 *          exact conversions, so any compiler makes the same bits.
 */
#ifndef NV_CELSIUS_XF_INPUTS_H
#define NV_CELSIUS_XF_INPUTS_H

#include <stdint.h>
#include <string.h>

typedef struct {
    nv10_celsius_raster_t raster;
    nv10_celsius_window_t window;
    nv10_celsius_vertex_t vertices[3];
    unsigned              count;
} nv_xf_input_t;

static uint32_t
nv_xf_next(uint32_t *seed)
{
    uint32_t x = *seed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *seed = x;
}

static uint32_t
nv_xf_below(uint32_t *seed, uint32_t n)
{
    return nv_xf_next(seed) % n;
}

static uint32_t
nv_xf_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/* A float of `range` steps of 1/2^shift either side of 0, as bits. */
static uint32_t
nv_xf_float(uint32_t *seed, int range, int shift)
{
    const int steps = (int) nv_xf_below(seed, 2 * (uint32_t) range + 1) - range;
    return nv_xf_bits((float) steps / (float) (1 << shift));
}

/* Now and then a value that is not finite. */
static uint32_t
nv_xf_maybe_odd(uint32_t *seed, uint32_t bits)
{
    switch (nv_xf_below(seed, 256)) {
        case 0:
            return 0x7fc00000u; /* NaN */
        case 1:
            return 0x7f800000u; /* +inf */
        case 2:
            return 0xff800000u; /* -inf */
        case 3:
            return nv_xf_bits(1.0e30f);
        default:
            return bits;
    }
}

static void
nv_xf_matrix(uint32_t *seed, uint32_t matrix[16], int scale)
{
    for (unsigned i = 0; i < 16; i++)
        matrix[i] = nv_xf_float(seed, 64, 6);
    if (scale)
        for (unsigned i = 0; i < 4; i++)
            matrix[i * 5] = nv_xf_bits((float) (int) (nv_xf_below(seed, 200) + 20) / 4.0f);
}

/* Input `index` of the vectors, from `seed`. */
static void
nv_xf_input(uint32_t seed, nv_xf_input_t *in)
{
    nv10_celsius_raster_t *r = &in->raster;
    memset(in, 0, sizeof(*in));
    seed = seed ? seed : 1;

    /* a quarter are triangles in perspective that the target planes clip, none culled */
    const int clipped     = nv_xf_below(&seed, 4) == 0;
    in->count             = clipped || nv_xf_below(&seed, 5) >= 2 ? 3 : 1 + nv_xf_below(&seed, 2);
    r->tl_mode            = !clipped && nv_xf_below(&seed, 3) == 0;
    const int perspective = clipped || nv_xf_below(&seed, 2);
    nv_xf_matrix(&seed, r->projection, 1);
    if (perspective) {
        /* w is the eye z: vertices behind the eye clip */
        for (unsigned i = 12; i < 16; i++)
            r->projection[i] = 0;
        r->projection[14] = nv_xf_bits(1.0f);
        r->projection[15] = nv_xf_float(&seed, 64, 5);
    }
    for (unsigned i = 0; i < 3; i++)
        r->viewport_translate[i] = nv_xf_bits((float) ((int) nv_xf_below(&seed, 400) - 2048 + 60));
    for (unsigned m = 0; m < 2; m++) {
        nv_xf_matrix(&seed, r->modelview[m], 1);
        nv_xf_matrix(&seed, r->inverse_modelview[m], 1);
        nv_xf_matrix(&seed, r->texture_matrix[m], 1);
        r->texture_matrix_enable[m] = nv_xf_below(&seed, 3) == 0;
    }

    r->lighting       = nv_xf_below(&seed, 2);
    r->light_model    = nv_xf_below(&seed, 2) ? 4 : 0;
    r->color_material = nv_xf_below(&seed, 8);
    r->normalize      = nv_xf_below(&seed, 2);
    r->lights         = 0;
    for (unsigned i = 0; i < 8; i++) {
        const uint32_t mode = nv_xf_below(&seed, 40) == 0 ? 3 : nv_xf_below(&seed, 3);
        r->lights |= mode << (i * 2);
    }
    for (unsigned c = 0; c < 3; c++)
        r->scene_ambient[c] = nv_xf_float(&seed, 64, 7);
    for (unsigned c = 0; c < 4; c++)
        r->material_factor[c] = nv_xf_float(&seed, 128, 7);
    r->light_range_scale = nv_xf_float(&seed, 64, 4);
    for (unsigned i = 0; i < 8; i++) {
        nv10_celsius_light_t *light = &r->light[i];
        for (unsigned c = 0; c < 3; c++) {
            light->ambient[c]     = nv_xf_float(&seed, 64, 7);
            light->diffuse[c]     = nv_xf_float(&seed, 128, 7);
            light->half_vector[c] = nv_xf_float(&seed, 64, 6);
            light->direction[c]   = nv_xf_float(&seed, 64, 6);
            light->position[c]    = nv_xf_float(&seed, 256, 5);
        }
        light->local_range = nv_xf_float(&seed, 256, 3);
    }

    static const uint32_t fog_modes[] = { 0x2601, 0x0800, 0x0801, 0x0802, 0x0803, 0x1234 };
    r->fog_enable                     = nv_xf_below(&seed, 2);
    r->fog_mode                       = fog_modes[nv_xf_below(&seed, 6)];
    r->fog_source                     = nv_xf_below(&seed, 4);
    for (unsigned c = 0; c < 3; c++)
        r->fog_coeff[c] = nv_xf_float(&seed, 64, 6);
    for (unsigned c = 0; c < 4; c++)
        r->fog_plane[c] = nv_xf_float(&seed, 64, 6);

    r->shade_model                = nv_xf_below(&seed, 2) ? 0x1d00 : 0x1d01;
    r->provoking_vertex           = nv_xf_below(&seed, 2);
    static const uint32_t faces[] = { 0x0404, 0x0405, 0x0408 };
    r->cull_enable                = !clipped && nv_xf_below(&seed, 2);
    r->cull_face                  = faces[nv_xf_below(&seed, 3)];
    r->front_face                 = nv_xf_below(&seed, 2) ? 0x0900 : 0x0901;
    r->point_size                 = nv_xf_below(&seed, 0x200);
    r->line_width                 = nv_xf_below(&seed, 0x100);

    nv10_celsius_window_t *w = &in->window;
    w->clip[0]               = (int32_t) nv_xf_below(&seed, 100);
    w->clip[1]               = (int32_t) nv_xf_below(&seed, 100);
    w->clip[2]               = w->clip[0] + 1 + (int32_t) nv_xf_below(&seed, 300);
    w->clip[3]               = w->clip[1] + 1 + (int32_t) nv_xf_below(&seed, 300);
    w->depth_max             = nv_xf_below(&seed, 2) ? 65535.0f : 16777215.0f;
    for (unsigned unit = 0; unit < 2; unit++) {
        /* a rectangular texture now and then */
        const int rectangular = nv_xf_below(&seed, 3) == 0;
        for (unsigned axis = 0; axis < 2; axis++)
            w->texture_size[unit][axis] = rectangular ? (float) (1u << nv_xf_below(&seed, 11)) : 1.0f;
    }

    for (unsigned v = 0; v < in->count; v++) {
        nv10_celsius_vertex_t *vertex = &in->vertices[v];
        if (r->tl_mode) {
            vertex->position[0] = nv_xf_bits((float) (int) nv_xf_below(&seed, 6000) / 16.0f - 25.0f);
            vertex->position[1] = nv_xf_bits((float) (int) nv_xf_below(&seed, 6000) / 16.0f - 25.0f);
            vertex->position[2] = nv_xf_float(&seed, 256, 8);
            vertex->position[3] = nv_xf_float(&seed, 256, 7);
        } else {
            for (unsigned c = 0; c < 3; c++)
                vertex->position[c] = nv_xf_float(&seed, 512, 8);
            vertex->position[3] = nv_xf_below(&seed, 4) ? nv_xf_bits(1.0f) : nv_xf_float(&seed, 128, 6);
        }
        for (unsigned c = 0; c < 4 && !clipped; c++)
            vertex->position[c] = nv_xf_maybe_odd(&seed, vertex->position[c]);
        for (unsigned c = 0; c < 3; c++)
            vertex->normal[c] = nv_xf_float(&seed, 64, 6);
        vertex->color     = nv_xf_next(&seed);
        vertex->secondary = nv_xf_next(&seed);
        for (unsigned unit = 0; unit < 2; unit++)
            for (unsigned c = 0; c < 4; c++)
                vertex->texture[unit][c] = nv_xf_maybe_odd(&seed, nv_xf_float(&seed, 512, 6));
        if (nv_xf_below(&seed, 2))
            vertex->texture[0][3] = nv_xf_bits(1.0f);
        vertex->fog = nv_xf_float(&seed, 1024, 6);
    }

    /* Set after the draws above, which keeps each seed's sequence as it was recorded: the PIPE words no method sets,
       as NVIDIA's resource manager starts a channel (_nvHalGrInitCelsius_NV10), and bypass rows 0Ch and 0Dh that
       keep the recorded window, X and Y as submitted and Z normalized depth, exact for these inputs. */
    static const float constants[3][4] = {
        { 2,    2,    2, 2 },
        { 0,    0,    1, 0 },
        { 0.5f, 0.5f, 0, 0 }
    };
    for (unsigned row = 0; row < 3; row++)
        for (unsigned c = 0; c < 4; c++)
            r->xf_constant[row][c] = nv_xf_bits(constants[row][c]);
    for (unsigned c = 0; c < 4; c++)
        r->weight_base[c] = nv_xf_bits(1.0f);
    r->eye_position[3] = r->distant_eye[2] = nv_xf_bits(1.0f);
    r->depth_range[0]                      = nv_xf_bits(-3.0e38f); /* a depth range that clips nothing */
    r->depth_range[1]                      = nv_xf_bits(3.0e38f);
    if (r->tl_mode) {
        const float rows[8] = { 1.0f, 1.0f, w->depth_max, 1.0f, -2048.0f, -2048.0f, 0.0f, 0.0f };
        for (unsigned i = 0; i < 8; i++)
            r->modelview[1][i] = nv_xf_bits(rows[i]);
    }
}

/* What a primitive drew, as the vectors keep it: FNV-1a over each vertex's x, y and attributes, its texture
   coordinates' w once, a triangle at a time and then the line. */
typedef struct {
    int      refused;   /* a light mode the pipeline does not have */
    int      line;      /* it reached the window as a line */
    unsigned triangles; /* drawn, a point as two */
    unsigned lines;
    uint64_t hash;
} nv_xf_output_t;

static uint64_t
nv_xf_hash_word(uint64_t hash, uint32_t word)
{
    for (unsigned i = 0; i < 4; i++)
        hash = (hash ^ ((word >> (8 * i)) & 0xff)) * 0x100000001b3ull;
    return hash;
}

static uint64_t
nv_xf_hash_vertex(uint64_t hash, const gfx3d_vertex_t *v)
{
    const float values[] = { v->x, v->y, v->attr.z, v->attr.tex[0].w, v->attr.r, v->attr.g, v->attr.b, v->attr.a,
                             v->attr.sr, v->attr.sg, v->attr.sb, v->attr.fog, v->attr.tex[0].s, v->attr.tex[0].t,
                             v->attr.tex[1].s, v->attr.tex[1].t };
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++)
        hash = nv_xf_hash_word(hash, nv_xf_bits(values[i]));
    return hash;
}

#endif
