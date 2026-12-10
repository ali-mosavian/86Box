/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV10 and NV15 Celsius vertex pipeline: transform,
 *          lighting, texture coordinates, fog, vertex colour, culling and
 *          clipping, into the window vertices gfx3d draws. It computes
 *          vertices and draws no pixels.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "vid_nv_3d.h"

/* A vertex on its way to the window: its clip-space position and the attributes gfx3d interpolates. */
typedef struct {
    float        position[4];
    gfx3d_attr_t attr;
} nv10_xf_vertex_t;

static float
nv10_xf_float(uint32_t bits)
{
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void
nv10_xf_transform(const uint32_t *matrix, const float position[4], float result[4])
{
    for (unsigned row = 0; row < 4; row++) {
        result[row] = 0.0f;
        for (unsigned col = 0; col < 4; col++)
            result[row] += position[col] * nv10_xf_float(matrix[row * 4 + col]);
    }
}

static float
nv10_xf_clamp(float value, float low, float high)
{
    return value < low ? low : high < value ? high
                                            : value;
}

/* LT's reciprocal square root (envytools' LT model): 0 and negative values give +inf, +inf gives 0. */
static float
nv10_lt_rsqrt(float x)
{
    return x <= 0.0f ? INFINITY : 1.0f / sqrtf(x);
}

/* LT's reciprocal: 0 gives +inf. */
static float
nv10_lt_rcp(float x)
{
    return x == 0.0f ? INFINITY : 1.0f / x;
}

/* LT's product: a zero factor gives 0, also against infinity. */
static float
nv10_lt_mul(float a, float b)
{
    return (a == 0.0f && !isnan(b)) || (b == 0.0f && !isnan(a)) ? 0.0f : a * b;
}

/* A lit colour component as the byte gfx3d takes, 0 to 255: negative gives 0, 1.0 or more, infinity and LT's NaN 255
   (envytools' pgraph_celsius_xfrm_f2b). */
static float
nv10_lt_byte(float x)
{
    return x < 0.0f ? 0.0f : x < 1.0f ? x * 255.0f
                                      : 255.0f;
}

/* The position a vertex was submitted with: object space in T&L, the window in bypass. */
static void
nv10_xf_position(const nv10_celsius_vertex_t *vertex, float position[4])
{
    for (unsigned c = 0; c < 4; c++)
        position[c] = nv10_xf_float(vertex->position[c]);
}

/* Blends `first` and `second`, what modelview 0 and modelview 1 made of a vertex, as vertex weighting (0328h) does
   (envytools' XF model): w first + (k - w) second for X, Y and Z, k transform row 3Ah and w the vertex weight, and
   W from `first`. Without weighting, `first`. */
static void
nv10_xf_blend(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, const float first[4],
              const float second[4], float result[4])
{
    memcpy(result, first, 4 * sizeof(float));
    if (!(state->raster_enables & NV10_CELSIUS_VERTEX_WEIGHT_ENABLE))
        return;
    const float w = nv10_xf_float(vertex->weight);
    for (unsigned c = 0; c < 3; c++)
        result[c] = w * first[c] + (nv10_xf_float(state->weight_base[c]) - w) * second[c];
}

/* The eye-space position of a vertex: modelview 0 (transform rows 00h-03h) and modelview 1 (0Ch-0Fh) blended. */
static void
nv10_xf_eye(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, float eye[4])
{
    float position[4], eye0[4], eye1[4];
    nv10_xf_position(vertex, position);
    nv10_xf_transform(state->modelview[0], position, eye0);
    nv10_xf_transform(state->modelview[1], position, eye1);
    nv10_xf_blend(state, vertex, eye0, eye1, eye);
}

/* The clip-space position of a vertex: the projection (rows 08h-0Bh) of its position, or of its eye-space position
   with weighting. */
static void
nv10_xf_clip(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, float clip[4])
{
    float position[4];
    if (state->raster_enables & NV10_CELSIUS_VERTEX_WEIGHT_ENABLE)
        nv10_xf_eye(state, vertex, position);
    else
        nv10_xf_position(vertex, position);
    nv10_xf_transform(state->projection, position, clip);
}

/* The eye-space normal of a vertex, through the inverse modelviews (rows 04h-06h and 10h-12h) blended, of length 1
   with NORMALIZE (03A4h). */
static void
nv10_xf_normal(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, float normal[4])
{
    float normals[2][4] = { { 0 } };
    for (unsigned m = 0; m < 2; m++)
        for (unsigned row = 0; row < 3; row++)
            for (unsigned col = 0; col < 3; col++)
                normals[m][row] += nv10_xf_float(state->inverse_modelview[m][row * 4 + col]) * nv10_xf_float(vertex->normal[col]);
    nv10_xf_blend(state, vertex, normals[0], normals[1], normal);
    if (state->normalize) {
        const float length = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        if (length > 0 && isfinite(length)) {
            for (unsigned c = 0; c < 3; c++)
                normal[c] /= length;
        }
    }
}

/* The vector `view` from a vertex at `eye` divided by its W to the eye position (transform row 34h). Returns its
   length, the vertex's eye distance. */
static float
nv10_xf_view(const nv10_celsius_raster_t *state, const float eye[4], float view[3])
{
    float squared = 0.0f;
    for (unsigned c = 0; c < 3; c++) {
        view[c] = nv10_xf_float(state->eye_position[c]) - eye[c] / eye[3];
        squared += view[c] * view[c];
    }
    return sqrtf(squared);
}

/* The fog value v of a vertex at `position` before projection (envytools' XF model). T&L takes
   v = k0 f0 + k1 f1 + k2 f2 with (f0, f1, f2) = (c, F, F^2) for the vertex fog F, (1, d, d^2) for the eye distance d,
   (c, q, q^2) for the fog plane's q = dot4(eye / eye.w, plane) and (c, |q|, q^2), c being transform row 36h Z. Bypass
   takes v = k0 s + b, s the vertex fog (sources 0 and 3), Z (1) or 1/RHW (2) and b the sum of light row 28h (0 and
   3) or of row 29h (1 and 2). */
static float
nv10_xf_fog_value(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, const float position[4])
{
    const unsigned source = state->fog_source;
    const float    k0     = nv10_xf_float(state->fog_coeff[0]);
    const float    fog    = nv10_xf_float(vertex->fog);
    if (state->tl_mode & 1) {
        const float     s = source == 1 ? position[2] : source == 2 ? 1.0f / position[3]
                                                                    : fog;
        const uint32_t *b = source == 1 || source == 2 ? state->scene_ambient : state->distant_eye;
        return k0 * s + (nv10_xf_float(b[0]) + nv10_xf_float(b[1]) + nv10_xf_float(b[2]));
    }
    float f0 = nv10_xf_float(state->xf_constant[1][2]), f1 = fog;
    if (source) {
        float eye[4];
        nv10_xf_eye(state, vertex, eye);
        if (source == 1) {
            f0 = 1.0f;
            float view[3];
            f1 = nv10_xf_view(state, eye, view);
        } else {
            float q = 0.0f;
            for (unsigned c = 0; c < 4; c++)
                q += eye[c] * nv10_xf_float(state->fog_plane[c]);
            q /= eye[3];
            f1 = source == 3 ? fabsf(q) : q;
        }
    }
    return k0 * f0 + nv10_xf_float(state->fog_coeff[1]) * f1 + nv10_xf_float(state->fog_coeff[2]) * f1 * f1;
}

/* The fog factor of a vertex at `position` before projection, 1 keeping its colour and 0 giving the fog colour:
   LINEAR v - 1, EXP 2^(16 (v - 1.5)), EXP2 2^(-32 (v - 1.5)^2). NVIDIA's Direct3D constants (nvCelsiusSetFogMode) and
   Mesa's make these e^-(density d) and e^-(density d)^2. */
static float
nv10_xf_fog(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, const float position[4])
{
    if (!state->fog_enable)
        return 1.0f;
    const float v = nv10_xf_fog_value(state, vertex, position);
    float       factor;
    switch (state->fog_mode) {
        case NV10_3D_FOG_MODE_LINEAR:
            factor = v - 1.0f;
            break;
        case NV10_3D_FOG_MODE_EXP:
        case NV10_3D_FOG_MODE_EXP_ABS:
            factor = exp2f(16.0f * (v - 1.5f));
            break;
        case NV10_3D_GL_EXP2:
        case NV10_3D_FOG_MODE_EXP2:
            factor = exp2f(-32.0f * (v - 1.5f) * (v - 1.5f));
            break;
        default:
            return 1.0f;
    }
    if (state->fog_mode == NV10_3D_FOG_MODE_EXP_ABS || state->fog_mode == NV10_3D_FOG_MODE_EXP2)
        factor = fabsf(factor);
    if (isfinite(factor))
        return factor;
    return factor < 0.0f ? 0.0f : 1.0f;
}

/* The size in pixels of a point (envytools' LT model). POINT_SIZE (03ECh, eighths) in
   bypass and without point parameters; with them (0318h) T&L takes s = clamp(1/sqrt(P0 + P1 d + P2 d^2) + P6, 0, 1) P3
   + light row 2Ch X + P7 for the eye distance d. The clamp takes a negative term as 0 and NaN as 1, and the root of 0
   or less is +inf. Both reach the rasteriser as nine bits of eighths. */
static float
nv10_xf_point_size(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex)
{
    float size = state->point_size / 8.0f;
    if (!(state->tl_mode & 1) && (state->raster_enables & NV10_CELSIUS_POINT_PARAMETERS_ENABLE)) {
        const uint32_t *p = state->point_parameter;
        float           eye[4], view[3];
        nv10_xf_eye(state, vertex, eye);
        const float d     = nv10_xf_view(state, eye, view);
        float       scale = nv10_lt_rsqrt(nv10_xf_float(p[0]) + nv10_xf_float(p[1]) * d + nv10_xf_float(p[2]) * d * d) + nv10_xf_float(p[6]);
        scale             = scale < 0.0f ? 0.0f : scale < 1.0f ? scale
                                                               : 1.0f;
        size              = scale * nv10_xf_float(p[3]) + nv10_xf_float(state->secondary_base[0]) + nv10_xf_float(p[7]);
        size              = isfinite(size) ? nv10_xf_clamp(floorf(size * 8.0f), 0.0f, 511.0f) / 8.0f : 0.0f;
    }
    return 1.0f < size ? size : 1.0f;
}

/* LT's power curve on three words k: (x + k0) / (x k1 + k2), 0 if x + k0 < 0 or NaN. With k = (a, b, a + 1 - b), as
   NVIDIA's Direct3D driver writes it from its power table (nvCelsiusSetSpecularParams, nvLightSetLight), it is 1 at
   x = 1. */
static float
nv10_xf_power(float x, const uint32_t k[3])
{
    const float numerator = x + nv10_xf_float(k[0]);
    if (!(numerator >= 0.0f))
        return 0.0f;
    return nv10_lt_mul(numerator, nv10_lt_rcp(x * nv10_xf_float(k[1]) + nv10_xf_float(k[2])));
}

/* The specular factor of light `light` in mode `mode` (envytools' LT model), k0-k5 the shininess words 06A0h-06B4h.
   A nonpositional light without LOCAL_VIEWER (0294h bit 16) takes x = N . H for its half vector H (light row 5i + 3,
   0828h): the power curve of k0-k2. Otherwise H = V + L, V the unit vector to the eye position with LOCAL_VIEWER,
   else light row 28h, h = |H|^2 and x = N . H: s = (x^2 + h k3) / (x^2 k4 + h k5), 0 if x or the numerator is
   negative. */
static float
nv10_xf_specular(const nv10_celsius_raster_t *state, const nv10_celsius_light_t *light, unsigned mode,
                 const float normal[3], const float direction[3], const float view[3])
{
    const uint32_t *k     = state->shininess;
    const int       local = (state->light_model & NV10_CELSIUS_LOCAL_VIEWER) != 0;
    float           x = 0.0f, h = 0.0f;
    if (mode == 1 && !local) {
        for (unsigned c = 0; c < 3; c++)
            x += normal[c] * nv10_xf_float(light->half_vector[c]);
        return nv10_xf_power(x, k);
    }
    for (unsigned c = 0; c < 3; c++) {
        const float half = (local ? view[c] : nv10_xf_float(state->distant_eye[c])) + direction[c];
        h += half * half;
        x += normal[c] * half;
    }
    if (x < 0.0f)
        return 0.0f;
    const float t = x * x + h * nv10_xf_float(k[3]);
    return t < 0.0f ? 0.0f : nv10_lt_mul(t, nv10_lt_rcp(x * x * nv10_xf_float(k[4]) + h * nv10_xf_float(k[5])));
}

/* The spot factor of a spot light (mode 3) for L, the unit vector from the vertex to the light: t = L . D + w, with
   D and w the spot direction words (084Ch-0858h, transform row 2Ch + i), held at 1 at most, through the power curve
   of the spot words (0840h-0848h). Both drivers' words fit it: Mesa (nv10_get_spot_coeff) makes t 1 on the axis and
   0 at the cutoff, NVIDIA's Direct3D driver (nvLightSetLight) 1 at the inner cone and 0 at the outer, with the
   specular power table's words for the falloff, which give 1 at t = 1 and so need t held there inside the inner
   cone. */
static float
nv10_xf_spot(const nv10_celsius_light_t *light, const float direction[3])
{
    float t = nv10_xf_float(light->spot_direction[3]);
    for (unsigned c = 0; c < 3; c++)
        t += direction[c] * nv10_xf_float(light->spot_direction[c]);
    return nv10_xf_power(t < 1.0f ? t : 1.0f, light->spot);
}

/* The primary and secondary colours of a vertex (envytools' LT model), lit when lighting is on. Bypass passes both
   on. Unlit T&L passes the secondary on only with LIGHT_MODEL (0294h) bits
   0 and 1 set; otherwise, and lit, it starts as light row 2Ch. Lit, each light's specular term goes to the secondary
   with bit 1 (SEPARATE_SPECULAR), else to the primary, times the vertex colour with COLOR_MATERIAL (0298h) bit 3: the
   secondary with bit 0 (VERTEX_SPECULAR), else the primary. */
static void
nv10_xf_color(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, gfx3d_attr_t *attr)
{
    float input[4], input_secondary[3];
    for (unsigned component = 0; component < 4; component++)
        input[component] = ((vertex->color >> (component * 8)) & 255) / 255.0f;
    for (unsigned component = 0; component < 3; component++)
        input_secondary[component] = ((vertex->secondary >> (component * 8)) & 255) / 255.0f;
    float secondary[3];
    for (unsigned c = 0; c < 3; c++)
        secondary[c] = nv10_xf_float(state->secondary_base[c]);
    if (!state->lighting || (state->tl_mode & 1)) {
        const int pass = (state->tl_mode & 1) || (state->light_model & 3) == 3;
        attr->r        = input[0] * 255.0f;
        attr->g        = input[1] * 255.0f;
        attr->b        = input[2] * 255.0f;
        attr->a        = input[3] * 255.0f;
        attr->sr       = pass ? (vertex->secondary & 255) : nv10_lt_byte(secondary[0]);
        attr->sg       = pass ? ((vertex->secondary >> 8) & 255) : nv10_lt_byte(secondary[1]);
        attr->sb       = pass ? ((vertex->secondary >> 16) & 255) : nv10_lt_byte(secondary[2]);
        return;
    }

    float normal[4];
    nv10_xf_normal(state, vertex, normal);
    float rgb[3];
    for (unsigned component = 0; component < 3; component++) {
        rgb[component] = nv10_xf_float(state->scene_ambient[component]);
        if (state->color_material & 2)
            rgb[component] = rgb[component] * input[component] + nv10_xf_float(state->material_factor[component]);
        else if (state->color_material & 1)
            rgb[component] += input[component];
    }

    float eye[3] = { 0.0f, 0.0f, 0.0f }, view[3] = { 0.0f, 0.0f, 0.0f };
    if (state->lights & 0xaaaau) {
        float position[4];
        nv10_xf_eye(state, vertex, position);
        if (position[3] != 0)
            for (unsigned c = 0; c < 3; c++)
                eye[c] = position[c] / position[3];
    }
    if (state->light_model & NV10_CELSIUS_LOCAL_VIEWER) {
        float position[4];
        nv10_xf_eye(state, vertex, position);
        const float distance = nv10_xf_view(state, position, view);
        for (unsigned c = 0; c < 3; c++)
            view[c] /= distance;
    }
    for (unsigned index = 0; index < 8; index++) {
        const unsigned mode = (state->lights >> (index * 2)) & 3;
        if (!mode)
            continue;
        const nv10_celsius_light_t *light = &state->light[index];
        float                       direction[3];
        float                       attenuation = 1.0f;
        for (unsigned c = 0; c < 3; c++)
            direction[c] = nv10_xf_float(light->direction[c]);
        if (mode & 2) { /* positional, and spot */
            float distance_squared = 0;
            for (unsigned c = 0; c < 3; c++) {
                direction[c] = nv10_xf_float(light->position[c]) - eye[c];
                distance_squared += direction[c] * direction[c];
            }
            const float distance = sqrtf(distance_squared);
            if (!isfinite(distance) || distance * nv10_xf_float(state->light_range_scale) + nv10_xf_float(light->local_range) < 0.0f)
                continue;
            if (distance > 0)
                for (unsigned c = 0; c < 3; c++)
                    direction[c] /= distance;
            attenuation = nv10_xf_float(light->half_vector[0]) + nv10_xf_float(light->half_vector[1]) * distance + nv10_xf_float(light->half_vector[2]) * distance_squared;
            if (!(state->light_model & 4))
                attenuation = attenuation != 0.0f ? 1.0f / attenuation : 0.0f;
            if (mode == 3)
                attenuation = nv10_lt_mul(attenuation, nv10_xf_spot(light, direction));
        }
        float diffuse = 0;
        for (unsigned c = 0; c < 3; c++)
            diffuse += normal[c] * direction[c];
        const float specular = diffuse < 0.0f ? 0.0f : nv10_lt_mul(attenuation, nv10_xf_specular(state, light, mode, normal, direction, view));
        diffuse              = 0.0f < diffuse ? diffuse : 0.0f;
        for (unsigned c = 0; c < 3; c++) {
            const float ambient    = nv10_xf_float(light->ambient[c]);
            const float reflection = diffuse * nv10_xf_float(light->diffuse[c]);
            rgb[c] += attenuation * ((state->color_material & 2 ? ambient * input[c] : ambient) + (state->color_material & 4 ? reflection * input[c] : reflection));
            float highlight = nv10_lt_mul(specular, nv10_xf_float(light->specular[c]));
            if (state->color_material & 8)
                highlight = nv10_lt_mul(highlight, state->light_model & NV10_CELSIUS_VERTEX_SPECULAR ? input_secondary[c] : input[c]);
            if (state->light_model & NV10_CELSIUS_SEPARATE_SPECULAR)
                secondary[c] += highlight;
            else
                rgb[c] += highlight;
        }
    }

    attr->r  = nv10_lt_byte(rgb[0]);
    attr->g  = nv10_lt_byte(rgb[1]);
    attr->b  = nv10_lt_byte(rgb[2]);
    attr->a  = nv10_lt_byte(state->color_material & 4 ? input[3] : nv10_xf_float(state->material_factor[3]));
    attr->sr = nv10_lt_byte(secondary[0]);
    attr->sg = nv10_lt_byte(secondary[1]);
    attr->sb = nv10_lt_byte(secondary[2]);
}

/* Replaces the coordinates of unit `unit` that texgen makes in T&L (envytools' XF model), each by its mode
   (03C0h + 10h unit + 4 j): EYE_LINEAR and OBJECT_LINEAR the eye-space or object-space position dotted with plane j
   (transform row 14h + 8 unit + j); NORMAL_MAP the eye-space normal n; REFLECTION_MAP r = n sum(v c0 n) - v, products
   per component, with v the unit vector to the eye position and c0..c2 transform rows 35h-37h; SPHERE_MAP, S and T
   only, c2 (r + c1) / |r + c1| + c2. With the constants nouveau and the RM load, (2, 2, 2, 2), (0, 0, 1, 0) and
   (0.5, 0.5, 0, 0), these are OpenGL's. Mode 0, and the emboss map, keep the vertex's coordinate. */
static void
nv10_xf_texgen(const nv10_celsius_raster_t *state, const nv10_celsius_vertex_t *vertex, unsigned unit, float coord[4])
{
    const uint32_t *mode = state->texgen_mode[unit];
    if ((state->tl_mode & 1) || !(mode[0] | mode[1] | mode[2] | mode[3]))
        return;
    float object[4], eye[4], normal[4], view[3], reflection[3], sphere[3];
    nv10_xf_position(vertex, object);
    nv10_xf_eye(state, vertex, eye);
    nv10_xf_normal(state, vertex, normal);
    const float distance = nv10_xf_view(state, eye, view);
    float       dot      = 0.0f;
    for (unsigned c = 0; c < 3; c++) {
        view[c] /= distance;
        dot += view[c] * nv10_xf_float(state->xf_constant[0][c]) * normal[c];
    }
    float length = 0.0f;
    for (unsigned c = 0; c < 3; c++) {
        sphere[c]     = normal[c] * dot + nv10_xf_float(state->xf_constant[1][c]) - view[c];
        reflection[c] = sphere[c] - nv10_xf_float(state->xf_constant[1][c]);
        length += sphere[c] * sphere[c];
    }
    length = sqrtf(length);
    for (unsigned c = 0; c < 3; c++)
        sphere[c] = sphere[c] * nv10_xf_float(state->xf_constant[2][c]) / length + nv10_xf_float(state->xf_constant[2][c]);
    for (unsigned j = 0; j < 4; j++) {
        const uint32_t *plane = &state->texgen_coeff[unit][j * 4];
        switch (mode[j]) {
            case NV10_3D_TEX_GEN_MODE_EYE_LINEAR:
            case NV10_3D_TEX_GEN_MODE_OBJECT_LINEAR:
                {
                    const float *source = mode[j] == NV10_3D_TEX_GEN_MODE_EYE_LINEAR ? eye : object;
                    coord[j]            = 0.0f;
                    for (unsigned c = 0; c < 4; c++)
                        coord[j] += source[c] * nv10_xf_float(plane[c]);
                    break;
                }
            case NV10_3D_TEX_GEN_MODE_SPHERE_MAP:
                if (j < 2)
                    coord[j] = sphere[j];
                break;
            case NV10_3D_TEX_GEN_MODE_NORMAL_MAP:
                if (j < 3)
                    coord[j] = normal[j];
                break;
            case NV10_3D_TEX_GEN_MODE_REFLECTION_MAP:
                if (j < 3)
                    coord[j] = reflection[j];
                break;
            default:
                break;
        }
    }
}

/* The texture coordinates of unit `unit` of a vertex, after texgen, through its texture matrix and divided by q, and
   by the size of a rectangular texture; a cube map's direction (s, t, r) in s, t and w, not divided. */
static void
nv10_xf_texture(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window,
                const nv10_celsius_vertex_t *vertex, unsigned unit, gfx3d_coord_t *coord_out)
{
    float coord[4];
    for (unsigned c = 0; c < 4; c++)
        coord[c] = nv10_xf_float(vertex->texture[unit][c]);
    nv10_xf_texgen(state, vertex, unit, coord);
    if (state->texture_matrix_enable[unit]) {
        float mapped[4];
        nv10_xf_transform(state->texture_matrix[unit], coord, mapped);
        memcpy(coord, mapped, sizeof(coord));
    }
    if (window->cube[unit]) {
        coord_out->s = isfinite(coord[0]) ? coord[0] : 0;
        coord_out->t = isfinite(coord[1]) ? coord[1] : 0;
        coord_out->w = isfinite(coord[2]) ? coord[2] : 0;
        return;
    }
    if (coord[3] != 0 && coord[3] != 1.0f) {
        coord[0] /= coord[3];
        coord[1] /= coord[3];
    }
    coord[0] /= window->texture_size[unit][0];
    coord[1] /= window->texture_size[unit][1];
    coord_out->s = isfinite(coord[0]) ? coord[0] : 0;
    coord_out->t = isfinite(coord[1]) ? coord[1] : 0;
}

static nv10_xf_vertex_t
nv10_xf_interpolate(const nv10_xf_vertex_t *first, const nv10_xf_vertex_t *second, float amount)
{
#define NV10_XF_LERP(field) result.field = first->field + (second->field - first->field) * amount
    nv10_xf_vertex_t result              = *first;
    for (unsigned i = 0; i < 4; i++)
        NV10_XF_LERP(position[i]);
    NV10_XF_LERP(attr.r);
    NV10_XF_LERP(attr.g);
    NV10_XF_LERP(attr.b);
    NV10_XF_LERP(attr.a);
    NV10_XF_LERP(attr.sr);
    NV10_XF_LERP(attr.sg);
    NV10_XF_LERP(attr.sb);
    NV10_XF_LERP(attr.fog);
    for (unsigned unit = 0; unit < 2; unit++) {
        NV10_XF_LERP(attr.tex[unit].s);
        NV10_XF_LERP(attr.tex[unit].t);
        NV10_XF_LERP(attr.tex[unit].w);
    }
#undef NV10_XF_LERP
    return result;
}

/* A vertex's distance inside plane `plane` of the target, left, right, top or bottom, in clip space. */
static float
nv10_xf_plane(const float limits[4], const nv10_xf_vertex_t *vertex, unsigned plane)
{
    const float extent = vertex->position[plane / 2] + limits[plane] * vertex->position[3];
    return plane & 1 ? -extent : extent;
}

/* Clips a triangle in homogeneous coordinates before dividing by W: the four target planes bound the visible part
   even when an input vertex is behind the eye. Returns the vertices of the polygon left in front of it. */
static unsigned
nv10_xf_clip_triangle(const float limits[4], const nv10_xf_vertex_t input[3], nv10_xf_vertex_t output[7])
{
    nv10_xf_vertex_t scratch[7];
    memcpy(scratch, input, 3 * sizeof(*input));
    nv10_xf_vertex_t *source = scratch;
    nv10_xf_vertex_t *dest   = output;
    unsigned          count  = 3;
    for (unsigned plane = 0; plane < 4 && count; plane++) {
        unsigned                next_count        = 0;
        const nv10_xf_vertex_t *previous          = &source[count - 1];
        float                   previous_distance = nv10_xf_plane(limits, previous, plane);
        for (unsigned i = 0; i < count; i++) {
            const nv10_xf_vertex_t *current          = &source[i];
            const float             current_distance = nv10_xf_plane(limits, current, plane);
            if ((previous_distance < 0 && current_distance > 0) || (previous_distance > 0 && current_distance < 0))
                dest[next_count++] = nv10_xf_interpolate(previous, current,
                                                         previous_distance / (previous_distance - current_distance));
            if (current_distance >= 0)
                dest[next_count++] = *current;
            previous          = current;
            previous_distance = current_distance;
        }
        count                  = next_count;
        nv10_xf_vertex_t *swap = source;
        source                 = dest;
        dest                   = swap;
    }
    unsigned visible = 0;
    for (unsigned i = 0; i < count; i++) {
        if (source[i].position[3] > 0)
            output[visible++] = source[i];
    }
    return visible;
}

/* Clips a line to the target's planes; 0 when nothing of it is left in front of the eye. */
static int
nv10_xf_clip_line(const float limits[4], nv10_xf_vertex_t input[2])
{
    float start = 0.0f, end = 1.0f;
    for (unsigned plane = 0; plane < 4; plane++) {
        const float first  = nv10_xf_plane(limits, &input[0], plane);
        const float second = nv10_xf_plane(limits, &input[1], plane);
        if (first < 0 && second < 0)
            return 0;
        if (first < 0) {
            const float at = first / (first - second);
            start          = start < at ? at : start;
        } else if (second < 0) {
            const float at = first / (first - second);
            end            = at < end ? at : end;
        }
    }
    if (start >= end)
        return 0;
    const nv10_xf_vertex_t original_start = input[0];
    if (start > 0)
        input[0] = nv10_xf_interpolate(&original_start, &input[1], start);
    if (end < 1)
        input[1] = nv10_xf_interpolate(&original_start, &input[1], end);
    return input[0].position[3] > 0 && input[1].position[3] > 0;
}

static int
nv10_xf_finite(const gfx3d_vertex_t *vertex)
{
    return isfinite(vertex->x) && isfinite(vertex->y) && isfinite(vertex->attr.z) && isfinite(vertex->attr.tex[0].w);
}

/* A window vertex as gfx3d's clipper carries it: X, Y, Z and 1, then what gfx3d interpolates linearly across the
   window, the colours and the fog, and for each unit its w with its coordinates times it (gfx3d's perspective), and the
   coordinates themselves, for where w is 0; a cube map's direction is linear as it is. */
#define NV10_XF_FLOATS 22

static void
nv10_xf_pack(const nv10_celsius_window_t *window, const gfx3d_vertex_t *vertex, float *f)
{
    const gfx3d_attr_t *a        = &vertex->attr;
    const float         head[12] = { vertex->x, vertex->y, a->z, 1.0f, a->r, a->g, a->b, a->a, a->sr, a->sg, a->sb, a->fog };
    memcpy(f, head, sizeof(head));
    for (unsigned unit = 0; unit < 2; unit++) {
        const gfx3d_coord_t *coord = &a->tex[unit];
        const float          k     = window->cube[unit] ? 1.0f : coord->w;
        float               *u     = &f[12 + 5 * unit];
        u[0]                       = coord->s * k;
        u[1]                       = coord->t * k;
        u[2]                       = coord->w;
        u[3]                       = coord->s;
        u[4]                       = coord->t;
    }
}

static gfx3d_vertex_t
nv10_xf_unpack(const nv10_celsius_window_t *window, const float *f)
{
    gfx3d_vertex_t vertex = {
        f[0], f[1], { .z = f[2], .r = f[4], .g = f[5], .b = f[6], .a = f[7], .sr = f[8], .sg = f[9], .sb = f[10], .fog = f[11] }
    };
    for (unsigned unit = 0; unit < 2; unit++) {
        const float   *u     = &f[12 + 5 * unit];
        gfx3d_coord_t *coord = &vertex.attr.tex[unit];
        const float    k     = window->cube[unit] ? 1.0f : u[2];
        coord->w             = u[2];
        coord->s             = k != 0.0f ? u[0] / k : u[3];
        coord->t             = k != 0.0f ? u[1] / k : u[4];
    }
    return vertex;
}

/* The depth range, near and far in depth units (96h:0394h/0398h), as planes of the window: hardware draws nothing
   whose Z lies outside it, so it is the near and far planes of the view volume. NVIDIA's Direct3D driver
   (nvSetCelsiusTransform) gives it the viewport's MinZ and MaxZ times the Z scale. Returns the planes a vertex packed
   at `f` lies outside. */
static uint32_t
nv10_xf_depth_planes(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window,
                     gfx3d_clip_plane_t planes[2], const float *f)
{
    planes[0] = (gfx3d_clip_plane_t) {
        { 0.0f, 0.0f, 1.0f, -nv10_xf_float(state->depth_range[0]) / window->depth_max }
    };
    planes[1] = (gfx3d_clip_plane_t) {
        { 0.0f, 0.0f, -1.0f, nv10_xf_float(state->depth_range[1]) / window->depth_max }
    };
    return gfx3d_clip_outcode(planes, 2, f);
}

/* Clips a window polygon of up to seven vertices to the depth range in place, where Z, the colours and the fog are
   linear, so the cut is exact. Returns the vertices left, up to nine, or 0. */
static unsigned
nv10_xf_depth_clip(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window, gfx3d_vertex_t *polygon,
                   unsigned count)
{
    gfx3d_clip_plane_t planes[2];
    float              in[7 * NV10_XF_FLOATS], out[9 * NV10_XF_FLOATS];
    uint32_t           outside = 0;
    for (unsigned i = 0; i < count; i++) {
        nv10_xf_pack(window, &polygon[i], &in[i * NV10_XF_FLOATS]);
        outside |= nv10_xf_depth_planes(state, window, planes, &in[i * NV10_XF_FLOATS]);
    }
    if (!outside)
        return count;
    count = gfx3d_clip_polygon(planes, 2, in, count, NV10_XF_FLOATS, out);
    for (unsigned i = 0; i < count; i++)
        polygon[i] = nv10_xf_unpack(window, &out[i * NV10_XF_FLOATS]);
    return count;
}

/* Clips a window line to the depth range in place; 0 when nothing of it is left. */
static int
nv10_xf_depth_clip_line(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window, gfx3d_vertex_t line[2])
{
    gfx3d_clip_plane_t planes[2];
    float              ends[2][NV10_XF_FLOATS];
    uint32_t           outside = 0;
    for (unsigned i = 0; i < 2; i++) {
        nv10_xf_pack(window, &line[i], ends[i]);
        outside |= nv10_xf_depth_planes(state, window, planes, ends[i]);
    }
    if (!outside)
        return 1;
    if (!gfx3d_clip_segment(planes, 2, ends[0], ends[1], NV10_XF_FLOATS))
        return 0;
    for (unsigned i = 0; i < 2; i++)
        line[i] = nv10_xf_unpack(window, ends[i]);
    return 1;
}

/* A vertex in window coordinates (envytools' XF model). T&L divides by W and adds the viewport translation, transform
   row 39h; bypass scales the submitted position by row 0Ch and offsets it by row 0Dh, the first two rows of modelview
   1, or by row 0Eh with XF mode A bit 29 (pgraph_celsius_xf_bypass). Celsius biases the screen origin by 2048 on both
   axes, and Z is in depth units. Each unit's w is the RHW, which gfx3d's perspective divides by, but a cube map's
   direction is taken times it, as gfx3d interpolates it as given. The RHW is the W buffer's W too. */
static gfx3d_vertex_t
nv10_xf_window(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window, const nv10_xf_vertex_t *vertex)
{
    const float *p = vertex->position;
    float        x, y, z, w;
    if (!(state->tl_mode & 1)) {
        w = 1.0f / p[3];
        x = p[0] * w + nv10_xf_float(state->viewport_translate[0]);
        y = p[1] * w + nv10_xf_float(state->viewport_translate[1]);
        z = p[2] * w + nv10_xf_float(state->viewport_translate[2]);
    } else {
        const uint32_t *scale = state->modelview[1], *offset = &state->modelview[1][state->bypass_offset_e ? 8 : 4];
        x = p[0] * nv10_xf_float(scale[0]) + nv10_xf_float(offset[0]);
        y = p[1] * nv10_xf_float(scale[1]) + nv10_xf_float(offset[1]);
        z = p[2] * nv10_xf_float(scale[2]) + nv10_xf_float(offset[2]);
        w = p[3] * nv10_xf_float(scale[3]);
    }
    gfx3d_vertex_t out = { x + 2048.0f, y + 2048.0f, vertex->attr };
    out.attr.z         = z / window->depth_max;
    out.attr.w         = w;
    for (unsigned unit = 0; unit < 2; unit++) {
        gfx3d_coord_t *coord = &out.attr.tex[unit];
        if (window->cube[unit]) {
            coord->s *= w;
            coord->t *= w;
            coord->w *= w;
        } else {
            coord->w = w;
        }
    }
    return out;
}

/* Twice the signed area of a window triangle, negative when it winds counter-clockwise on screen. */
static float
nv10_xf_area(const gfx3d_vertex_t *first, const gfx3d_vertex_t *second, const gfx3d_vertex_t *third)
{
    return (second->x - first->x) * (third->y - first->y) - (second->y - first->y) * (third->x - first->x);
}

/* Whether a window polygon of signed area `area` faces front under FRONT_FACE. */
static int
nv10_xf_front(const nv10_celsius_raster_t *state, float area)
{
    return (area < 0) == (state->front_face == NV10_3D_FRONT_FACE_CCW);
}

/* Whether the cull state discards a polygon facing front, or back. */
static int
nv10_xf_cull(const nv10_celsius_raster_t *state, int front)
{
    return state->cull_enable && (state->cull_face == NV10_3D_CULL_FACE_FRONT_AND_BACK || (front ? state->cull_face == NV10_3D_CULL_FACE_FRONT : state->cull_face == NV10_3D_CULL_FACE_BACK));
}

/* Whether the cull state discards a triangle. */
static int
nv10_xf_culled(const nv10_celsius_raster_t *state, const gfx3d_vertex_t *first, const gfx3d_vertex_t *second,
               const gfx3d_vertex_t *third)
{
    return nv10_xf_cull(state, nv10_xf_front(state, nv10_xf_area(first, second, third)));
}

/* Adds a triangle unless the cull state discards it. */
static void
nv10_xf_add_triangle(const nv10_celsius_raster_t *state, nv10_celsius_primitive_t *out, const gfx3d_vertex_t *first,
                     const gfx3d_vertex_t *second, const gfx3d_vertex_t *third)
{
    if (nv10_xf_culled(state, first, second, third))
        return;
    out->vertex[out->count][0] = *first;
    out->vertex[out->count][1] = *second;
    out->vertex[out->count][2] = *third;
    out->count++;
}

/* Adds the point at `vertex`, of `source`'s size, unless the depth range leaves it out. */
static void
nv10_xf_add_point(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window,
                  const nv10_xf_vertex_t *vertex, const nv10_celsius_vertex_t *source, nv10_celsius_primitive_t *out)
{
    const gfx3d_vertex_t point = nv10_xf_window(state, window, vertex);
    const float          size  = nv10_xf_point_size(state, source);
    const float          half  = size * 0.5f;
    if (!nv10_xf_finite(&point) || !isfinite(point.x - half) || !isfinite(point.x + half) || !isfinite(point.y - half) || !isfinite(point.y + half))
        return;
    float              packed[NV10_XF_FLOATS];
    gfx3d_clip_plane_t planes[2];
    nv10_xf_pack(window, &point, packed);
    if (nv10_xf_depth_planes(state, window, planes, packed))
        return;
    out->vertex[out->count][0] = point;
    out->size[out->count++]    = size;
}

/* Adds the line from `first` to `second`, either behind the eye when `transform` says, cut by the target planes
   `limits` and the depth range. */
static void
nv10_xf_add_line(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window, int transform,
                 const float limits[4], const nv10_xf_vertex_t *first, const nv10_xf_vertex_t *second,
                 nv10_celsius_primitive_t *out)
{
    nv10_xf_vertex_t line[2] = { *first, *second };
    const int        visible = (!transform || line[0].position[3] > 0) && (!transform || line[1].position[3] > 0);
    if (!visible && !nv10_xf_clip_line(limits, line))
        return;
    gfx3d_vertex_t *ends = out->vertex[out->count];
    ends[0]              = nv10_xf_window(state, window, &line[0]);
    ends[1]              = nv10_xf_window(state, window, &line[1]);
    if (nv10_xf_finite(&ends[0]) && nv10_xf_finite(&ends[1]) && nv10_xf_depth_clip_line(state, window, ends))
        out->size[out->count++] = 1.0f < state->line_width / 8.0f ? state->line_width / 8.0f : 1.0f;
}

/* POLYGON_OFFSET_FACTOR and _UNITS (0384h/0388h) for a polygon's triangles, lines or points, whose RASTER enable
   (0330h FILL, 0334h LINE, 0338h POINT) is `enable`: the factor weighs the triangle's greater depth step and the units
   count stored depth steps, as glPolygonOffset's (Mesa's nv10_emit_polygon_offset sends both unchanged;
   nvSetCelsiusMiscState sends ZBIAS as -bias / 4 and -bias). An outline weighs its polygon's step (depth_slope). */
static void
nv10_xf_polygon_offset(const nv10_celsius_raster_t *state, unsigned enable, nv10_celsius_primitive_t *out)
{
    const float factor = nv10_xf_float(state->polygon_offset[0]), units = nv10_xf_float(state->polygon_offset[1]);
    const int   on        = (state->raster_enables & enable) != 0;
    out->depth_slope_bias = on && isfinite(factor) ? factor : 0.0f;
    out->depth_bias       = on && isfinite(units) ? (int32_t) lrintf(fmaxf(-16777216.0f, fminf(16777216.0f, units))) : 0;
}

/* Draws a triangle facing `front` in POLYGON_MODE LINE or POINT (038Ch front, 0390h back) after culling: the edge
   from each vertex with its edge flag to the next, or that vertex, as lines of LINE_WIDTH or points, offset by the
   polygon's depth step `slope`. The edges are the triangle's own; those its clipping makes are not drawn. */
static void
nv10_xf_outline(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window, int transform,
                const float limits[4], const nv10_celsius_vertex_t *vertices, const nv10_xf_vertex_t *input, int front,
                float slope, nv10_celsius_primitive_t *out)
{
    const int lines = state->polygon_mode[!front] == NV10_3D_POLYGON_MODE_LINE;
    out->kind       = lines ? NV10_CELSIUS_LINE : NV10_CELSIUS_POINT;
    nv10_xf_polygon_offset(state, lines ? NV10_CELSIUS_OFFSET_LINE_ENABLE : NV10_CELSIUS_OFFSET_POINT_ENABLE, out);
    out->depth_slope = slope;
    if (nv10_xf_cull(state, front))
        return;
    for (unsigned i = 0; i < 3; i++) {
        if (!(vertices[i].edge & 1))
            continue;
        if (lines)
            nv10_xf_add_line(state, window, transform, limits, &input[i], &input[(i + 1) % 3], out);
        else if (!transform || input[i].position[3] > 0)
            nv10_xf_add_point(state, window, &input[i], &vertices[i], out);
    }
}

/* Takes `count` vertices, one to three, of a primitive through the pipeline into the window of a draw. Returns 0
   when the primitive shows nothing, before reaching the window, and 1 when it reached it as `out` says. */
int
nv10_celsius_transform(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window,
                       const nv10_celsius_vertex_t *vertices, unsigned count, nv10_celsius_primitive_t *out)
{
    const int        transform = !(state->tl_mode & 1);
    nv10_xf_vertex_t input[3];
    unsigned         visible = 0;
    memset(out, 0, sizeof(*out));
    for (unsigned i = 0; i < count; i++) {
        const nv10_celsius_vertex_t *vertex = &vertices[i];
        nv10_xf_vertex_t            *result = &input[i];
        float                        position[4];
        memset(result, 0, sizeof(*result));
        nv10_xf_position(vertex, position);
        result->attr.fog = nv10_xf_fog(state, vertex, position);
        if (transform)
            nv10_xf_clip(state, vertex, position);
        for (unsigned component = 0; component < 4; component++)
            if (!isfinite(position[component]))
                return 0;
        visible += !transform || position[3] > 0;
        memcpy(result->position, position, sizeof(position));
        for (unsigned unit = 0; unit < 2; unit++)
            nv10_xf_texture(state, window, vertex, unit, &result->attr.tex[unit]);
        const nv10_celsius_vertex_t *lit = state->shade_model == NV10_3D_SHADE_MODEL_FLAT ? &vertices[state->provoking_vertex ? 0 : count - 1] : vertex;
        nv10_xf_color(state, lit, &result->attr);
    }

    // TEX_FORMAT bits 27 and 31 wrap s and t cylindrically (D3DRS_WRAPn), before clipping cuts the primitive.
    for (unsigned unit = 0; unit < 2 && count > 1; unit++) {
        const uint32_t      format  = state->texture[unit].format;
        const unsigned      axes    = ((format >> 27) & 1) | ((format >> 30) & 2);
        gfx3d_attr_t *const attr[3] = { &input[0].attr, &input[1].attr, &input[2].attr };
        nv_texture_cylindrical(attr, count, unit, axes);
    }
    if (!visible)
        return 0;
    if (count == 1) {
        out->kind = NV10_CELSIUS_POINT;
        nv10_xf_add_point(state, window, &input[0], &vertices[0], out);
        return 1;
    }
    const float x         = nv10_xf_float(state->viewport_translate[0]) + 2048.0f;
    const float y         = nv10_xf_float(state->viewport_translate[1]) + 2048.0f;
    const float limits[4] = { x - window->clip[0], x - window->clip[2], y - window->clip[1], y - window->clip[3] };
    if (count == 2) {
        out->kind = NV10_CELSIUS_LINE;
        nv10_xf_add_line(state, window, transform, limits, &input[0], &input[1], out);
        return 1;
    }
    out->kind = NV10_CELSIUS_TRIANGLE;
    nv10_xf_polygon_offset(state, NV10_CELSIUS_OFFSET_FILL_ENABLE, out);
    nv10_xf_vertex_t        clipped[7];
    const nv10_xf_vertex_t *corners      = input;
    unsigned                corner_count = 3;
    if (visible != 3) {
        corner_count = nv10_xf_clip_triangle(limits, input, clipped);
        corners      = clipped;
    }
    gfx3d_vertex_t polygon[9];
    for (unsigned i = 0; i < corner_count; i++) {
        polygon[i] = nv10_xf_window(state, window, &corners[i]);
        if (!nv10_xf_finite(&polygon[i]))
            return 1;
    }
    if (corner_count >= 3)
        corner_count = nv10_xf_depth_clip(state, window, polygon, corner_count);
    if (corner_count >= 3) {
        float area = 0.0f, slope = 0.0f;
        for (unsigned i = 2; i < corner_count; i++) {
            area += nv10_xf_area(&polygon[0], &polygon[i - 1], &polygon[i]);
            slope = fmaxf(slope, gfx3d_depth_slope_of(&polygon[0], &polygon[i - 1], &polygon[i]));
        }
        const int      front = nv10_xf_front(state, area);
        const uint32_t mode  = state->polygon_mode[!front];
        if (mode == NV10_3D_POLYGON_MODE_LINE || mode == NV10_3D_POLYGON_MODE_POINT) {
            nv10_xf_outline(state, window, transform, limits, vertices, input, front, slope, out);
            return 1;
        }
    }
    for (unsigned i = 2; i < corner_count; i++)
        nv10_xf_add_triangle(state, out, &polygon[0], &polygon[i - 1], &polygon[i]);
    return 1;
}
