/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100: the colours a TCL vertex leaves with, lit,
 *          and the fog factor, beside its transform and clipping
 *          (vid_ati_radeon_tcl.c).
 *
 *          OUTPUT_VTX_SEL's COMPUTE_DIFFUSE and COMPUTE_SPECULAR replace
 *          the input's colours with the TCL's own; the others pass. ATI's
 *          4.13.7189 Direct3D driver sets them for 3DMark2000 (trace):
 *          lit draws with both, LIGHT_MODEL_CTL 20Dh; unlit ones with
 *          COMPUTE_SPECULAR alone and lighting off, for the fog.
 *
 *          Lighting, with LIGHT_MODEL_CTL's LIGHTING_ENABLE, is GL's
 *          equation [3] on Mesa's layout [1]: in eye space
 *          (vid_ati_radeon_tcl.c), or with LIGHT_IN_MODELSPACE the
 *          position and normal as given, the normal rescaled and
 *          normalised as in eye space. Each light PER_LIGHT_CTL enables
 *          adds its ambient colour (ENABLE_AMBIENT), its diffuse colour by
 *          N.L, and with SPECULAR_LIGHTS and its ENABLE_SPECULAR its
 *          specular colour by (N.H)^SS_SHININESS, while N.L is positive. L
 *          is the direction towards the light, a local one's (IS_LOCAL)
 *          from its position; H the light's half vector at
 *          VS_LIGHT_HWVSPOT for an infinite light and viewer, else L plus
 *          the direction to the eye (LOCAL_VIEWER: from the vertex; else
 *          against VS_EYE_VECTOR) normalised. A local light is attenuated
 *          with ENABLE_RANGE_ATTEN by 1 / (c + l d + q d^2), or by the
 *          scalar 1/c with CONSTANT_RANGE_ATTEN, and a spot (IS_SPOT) by
 *          (L.S)^exponent inside its cutoff's cosine, S at HWVSPOT [1];
 *          with DUAL_CONE as well, by Direct3D's two cones [4]: ATI's
 *          Direct3D drivers write the cutoff scalar as 1 / (cos(theta/2)
 *          - cos(phi/2)) and SS_LIGHT_DCD as -cos(phi/2) times that, so
 *          L.S * cutoff + DCD, held to 0 to 1, to the exponent (the
 *          falloff) is Direct3D's spot factor, 0 where it is not above 0
 *          (traces [2], inferred from their values). A local light
 *          reaches no vertex whose squared distance passes
 *          SS_LIGHT_RANGE_CUTOFF: the drivers write Direct3D's range
 *          squared there [2], Mesa FLT_MAX [1].
 *          The sums start at VS_GLOBAL_AMBIENT; each term is times its
 *          LIGHT_MODEL_CTL source: STATE_PREMULT 1 (the driver has
 *          multiplied the material in, the emissive into the global
 *          ambient [1]), STATE_MULT the material registers, VERTEX_DIFFUSE
 *          and VERTEX_SPECULAR the input's colours. The alpha is the
 *          diffuse source's: STATE_PREMULT VS_GLOBAL_AMBIENT's (inferred:
 *          ATI's driver writes 1.0 there and in the material's).
 *          DIFFUSE_SPECULAR_COMBINE adds the specular sum into the diffuse
 *          colour. ATI's driver writes SPECULAR_LIGHTS with Direct3D's
 *          specular on, so it gates the specular sum (inferred); with
 *          lighting off the computed specular is 0.
 *
 *          The fog, with UCP_VERT_BLEND_CTL's TCL_FOG, goes to the
 *          specular alpha COMPUTE_SPECULAR computes, which PP_FOG_COLOR
 *          reads as source 3: from d, the eye-space distance along
 *          VS_EYE_VECTOR (RNG_BASED_FOG: from the eye), and VS_FOG_PARAM's
 *          C and D, f = C + D d for LINEAR, e^(D d) for EXP and e^(D d^2)
 *          for EXP2, held to 0 to 1 [1]. The view direction serves both
 *          drivers: Mesa uploads (0, 0, -1) for GL's eye, ATI's driver
 *          (0, 0, 1) for Direct3D's (trace; inferred). ATI's driver sets
 *          LINEAR with C 3 and D -1/150 (fog from 300 to 450) and lighting
 *          off: the TCL computes the fog without lighting, where Mesa
 *          keeps lighting on for it [1]. Without TCL_FOG the computed
 *          specular alpha is 1 (inferred: no draw reads it).
 *
 *          A back face is lit with the normal reversed, the same material
 *          (GL 1.2.1 2.13.1 [3]; Mesa keeps the TCL for two-sided
 *          lighting only while the front and back materials match [1]).
 *
 *          Not modelled: LIGHT_ALPHA, as no trace shows it, the
 *          DUAL_CONE ATI's drivers set on lights that are no spot, which
 *          their frames show changes nothing, and SPECULAR_THRESH, the
 *          N.H the drivers put where (N.H)^shininess falls under 1/512,
 *          too small to show [2].
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h (the
 *              registers, the vector and scalar memory map),
 *              radeon_state.c (the light, material, fog and eye uploads
 *              and LIGHT_MODEL_CTL) and radeon_state_init.c.
 *
 *          [2] Radeon 7200 traces under ATI's 4.13.7189 driver:
 *              3DMark2000 Game 1 through Direct3D's hardware T&L; and
 *              under it and XP's 6.13.3276, a Direct3D 7 probe of
 *              directional, point and spot lights.
 *
 *          [3] M. Segal, K. Akeley, "The OpenGL Graphics System: A
 *              Specification", version 1.2.1, 1999, 2.13.1 (lighting)
 *              and 3.10 (fog).
 *
 *          [4] Microsoft, DirectX 7.0 SDK, "Mathematics of Direct3D
 *              Lighting" (attenuation, range and spotlight model).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon_3d.h"

#define SEL_DIFFUSE       0x2 /* OUTPUT_VTX_SEL's COMPUTE_DIFFUSE */
#define SEL_SPECULAR      0x4

#define LM_LIGHTING       0x001 /* LIGHT_MODEL_CTL */
#define LM_MODEL_SPACE    0x002
#define LM_LOCAL_VIEWER   0x004
#define LM_SPECULAR       0x020
#define LM_COMBINE        0x040
#define LM_SOURCE_SHIFT   16 /* the emissive, ambient, diffuse and specular sources, 2 bits each */

#define PL_ENABLE         0x01 /* a light's PER_LIGHT_CTL byte */
#define PL_AMBIENT        0x02
#define PL_SPECULAR       0x04
#define PL_LOCAL          0x08
#define PL_SPOT           0x10
#define PL_DUAL_CONE      0x20
#define PL_RANGE_ATTEN    0x40
#define PL_CONSTANT_ATTEN 0x80

#define UCP_FOG_SHIFT     8     /* UCP_VERT_BLEND_CTL's TCL_FOG [9:8] */
#define UCP_RANGE_FOG     0x400 /* RNG_BASED_FOG */

#define VS_LIGHT_AMBIENT  64 /* octwords, each + the light */
#define VS_LIGHT_DIFFUSE  72
#define VS_LIGHT_SPECULAR 80
#define VS_LIGHT_DIRPOS   88
#define VS_LIGHT_HWVSPOT  96
#define VS_LIGHT_ATTEN    104 /* quadratic, linear, constant */
#define VS_GLOBAL_AMBIENT 122
#define VS_FOG_PARAM      123 /* -, C, D */

#define SS_LIGHT_DCD      0 /* scalars, each + the light */
#define SS_SPOT_EXPONENT  8
#define SS_SPOT_CUTOFF    16
#define SS_RANGE_CUTOFF   32
#define SS_CONSTANT_ATTEN 40

enum {
    TERM_EMISSIVE,
    TERM_AMBIENT,
    TERM_DIFFUSE,
    TERM_SPECULAR
};

enum {
    SOURCE_PREMULT,
    SOURCE_MULT,
    SOURCE_VERTEX_DIFFUSE,
    SOURCE_VERTEX_SPECULAR
};

enum {
    FOG_NONE,
    FOG_EXP,
    FOG_EXP2,
    FOG_LINEAR
};

static float
clamp01(float f)
{
    return isfinite(f) ? fminf(fmaxf(f, 0.0f), 1.0f) : 0.0f;
}

void
radeon_tcl_color_begin(const radeon_t *dev, radeon_tcl_color_t *c)
{
    const uint32_t ucp = ati_regs_stored(&dev->regs, R3D_TCL_UCP_VERT_BLEND);

    c->select    = ati_regs_stored(&dev->regs, R3D_TCL_OUTPUT_VTX_SEL);
    c->fog       = (ucp >> UCP_FOG_SHIFT) & 3;
    c->range     = !!(ucp & UCP_RANGE_FOG);
    c->fog_c     = dev->tcl.vector[VS_FOG_PARAM][1];
    c->fog_d     = dev->tcl.vector[VS_FOG_PARAM][2];
    c->shininess = dev->tcl.scalar[RADEON_TCL_SS_SHININESS];
    memcpy(c->global, dev->tcl.vector[VS_GLOBAL_AMBIENT], sizeof(c->global));
    for (unsigned k = 0; k < 16; k++)
        c->material[k / 4][k % 4] = radeon_reg_float(dev, R3D_TCL_MATERIAL + 4 * k);
    c->lights = 0;
    for (unsigned i = 0; i < RADEON_TCL_LIGHTS; i++) {
        const uint8_t       ctl = (uint8_t) (ati_regs_stored(&dev->regs, R3D_TCL_PER_LIGHT_CTL + 4 * (i / 2)) >> (16 * (i & 1)));
        radeon_tcl_light_t *l   = &c->light[c->lights];

        if (!(ctl & PL_ENABLE))
            continue;
        l->ctl = ctl;
        memcpy(l->ambient, dev->tcl.vector[VS_LIGHT_AMBIENT + i], sizeof(l->ambient));
        memcpy(l->diffuse, dev->tcl.vector[VS_LIGHT_DIFFUSE + i], sizeof(l->diffuse));
        memcpy(l->specular, dev->tcl.vector[VS_LIGHT_SPECULAR + i], sizeof(l->specular));
        memcpy(l->position, dev->tcl.vector[VS_LIGHT_DIRPOS + i], sizeof(l->position));
        memcpy(l->spot, dev->tcl.vector[VS_LIGHT_HWVSPOT + i], sizeof(l->spot));
        for (unsigned k = 0; k < 3; k++)
            l->attenuation[k] = dev->tcl.vector[VS_LIGHT_ATTEN + i][2 - k];
        l->constant      = dev->tcl.scalar[SS_CONSTANT_ATTEN + i];
        l->spot_exponent = dev->tcl.scalar[SS_SPOT_EXPONENT + i];
        l->spot_cutoff   = dev->tcl.scalar[SS_SPOT_CUTOFF + i];
        l->spot_dcd      = dev->tcl.scalar[SS_LIGHT_DCD + i];
        l->range         = dev->tcl.scalar[SS_RANGE_CUTOFF + i];
        c->lights++;
    }
}

/* A term's factor, channel k, by its source in LIGHT_MODEL_CTL, model. */
static float
factor(const radeon_tcl_color_t *c, uint32_t model, unsigned term, const radeon_vertex_t *in, unsigned k)
{
    switch ((model >> (LM_SOURCE_SHIFT + 2 * term)) & 3) {
        case SOURCE_PREMULT:
            return (term == TERM_EMISSIVE) ? 0.0f : 1.0f;
        case SOURCE_MULT:
            return c->material[term][k];
        case SOURCE_VERTEX_DIFFUSE:
            return in->color[k] / 255.0f;
        default:
            return in->spec[k] / 255.0f;
    }
}

/* Spot light l's factor at the cosine between its axis and the
   direction from it. Under DUAL_CONE, Direct3D's two cones [2][4]: the line
   cosine * SPOT_CUTOFF + DCD, held to 0 to 1, to the exponent, 0 where
   the line is not above 0; else GL's single cone [1][3]: the cosine to
   the exponent, 0 below the cutoff. */
static float
spot(const radeon_tcl_light_t *l, float cosine)
{
    if (l->ctl & PL_DUAL_CONE) {
        const float t = cosine * l->spot_cutoff + l->spot_dcd;

        return (t > 0.0f) ? powf(fminf(t, 1.0f), l->spot_exponent) : 0.0f;
    }
    return (cosine < l->spot_cutoff) ? 0.0f : powf(fmaxf(cosine, 0.0f), l->spot_exponent);
}

/* Light l's weight at the vertex: 1, or a local light's attenuation and
   spot, 0 past its range, and the direction towards it. */
static float
toward(const radeon_tcl_light_t *l, const float *pos, float *dir)
{
    float weight = 1.0f;
    float d2, d;

    memcpy(dir, l->position, 3 * sizeof(float));
    if (!(l->ctl & PL_LOCAL))
        return weight;
    for (unsigned k = 0; k < 3; k++)
        dir[k] -= pos[k];
    d2 = radeon_tcl_dot3(dir, dir);
    d  = sqrtf(d2);
    radeon_tcl_normalise(dir);
    if (d2 > l->range)
        return 0.0f;
    if (l->ctl & PL_CONSTANT_ATTEN)
        weight = l->constant;
    else if (l->ctl & PL_RANGE_ATTEN)
        weight = 1.0f / (l->attenuation[0] + l->attenuation[1] * d + l->attenuation[2] * d * d);
    if (l->ctl & PL_SPOT)
        weight *= spot(l, radeon_tcl_dot3(dir, l->spot));
    return isfinite(weight) ? weight : 0.0f;
}

/* The lit colours of the vertex at pos with the normal n: the diffuse
   (with its alpha) and the specular, 0 to 1. */
static void
light(const radeon_tcl_color_t *c, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, const float *pos,
      const float *n, float diffuse[4], float specular[3])
{
    const uint32_t model = e->model;
    float          ambient[3], lit[3] = { 0 }, shine[3] = { 0 };
    float          view[3];

    memcpy(ambient, c->global, sizeof(ambient));
    radeon_tcl_view(e, pos, view);
    for (unsigned k = 0; k < 3; k++)
        view[k] = -view[k];
    for (unsigned i = 0; i < c->lights; i++) {
        const radeon_tcl_light_t *l = &c->light[i];
        float                     dir[3], half[3];
        const float               weight = toward(l, pos, dir);
        const float               nl     = radeon_tcl_dot3(n, dir);
        float                     nh;

        if (l->ctl & PL_AMBIENT)
            for (unsigned k = 0; k < 3; k++)
                ambient[k] += weight * l->ambient[k];
        if (nl <= 0.0f)
            continue;
        for (unsigned k = 0; k < 3; k++)
            lit[k] += weight * nl * l->diffuse[k];
        if (!(model & LM_SPECULAR) || !(l->ctl & PL_SPECULAR))
            continue;
        if ((l->ctl & PL_LOCAL) || (model & LM_LOCAL_VIEWER)) {
            for (unsigned k = 0; k < 3; k++)
                half[k] = dir[k] + view[k];
            radeon_tcl_normalise(half);
        } else
            memcpy(half, l->spot, sizeof(half));
        if ((nh = radeon_tcl_dot3(n, half)) > 0.0f)
            for (unsigned k = 0; k < 3; k++)
                shine[k] += weight * powf(nh, c->shininess) * l->specular[k];
    }
    for (unsigned k = 0; k < 3; k++) {
        diffuse[k] = factor(c, model, TERM_EMISSIVE, in, k) + ambient[k] * factor(c, model, TERM_AMBIENT, in, k)
            + lit[k] * factor(c, model, TERM_DIFFUSE, in, k);
        specular[k] = shine[k] * factor(c, model, TERM_SPECULAR, in, k);
        if (model & LM_COMBINE) {
            diffuse[k] += specular[k];
            specular[k] = 0.0f;
        }
    }
    diffuse[3] = (((model >> (LM_SOURCE_SHIFT + 2 * TERM_DIFFUSE)) & 3) == SOURCE_PREMULT) ? c->global[3]
                                                                                           : factor(c, model, TERM_DIFFUSE, in, 3);
}

/* The fog factor of the vertex at pos in eye space. */
static float
fog(const radeon_tcl_color_t *c, const radeon_tcl_eye_t *e, const float *pos)
{
    const float d = c->range ? sqrtf(radeon_tcl_dot3(pos, pos)) : radeon_tcl_dot3(pos, e->eye);

    switch (c->fog) {
        case FOG_EXP:
            return clamp01(expf(c->fog_d * d));
        case FOG_EXP2:
            return clamp01(expf(c->fog_d * d * d));
        default:
            return clamp01(c->fog_c + c->fog_d * d);
    }
}

void
radeon_tcl_color(const radeon_tcl_color_t *c, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w,
                 float side, radeon_vertex_t *out)
{
    const int lighting = (e->model & LM_LIGHTING) && (c->select & (SEL_DIFFUSE | SEL_SPECULAR));
    float     eye[4], diffuse[4], specular[3] = { 0 };

    if (!lighting && !(c->select & SEL_SPECULAR))
        return;
    radeon_tcl_eye_position(e, in, w, eye);
    if (lighting) {
        const int   model_space = !!(e->model & LM_MODEL_SPACE);
        const float p[3]        = { in->x, in->y, in->z };
        float       n[3];

        radeon_tcl_eye_normal(e, in, model_space, n);
        for (unsigned k = 0; k < 3; k++)
            n[k] *= side;
        light(c, e, in, model_space ? p : eye, n, diffuse, specular);
        if (c->select & SEL_DIFFUSE)
            for (unsigned k = 0; k < 4; k++)
                out->color[k] = clamp01(diffuse[k]) * 255.0f;
    }
    if (c->select & SEL_SPECULAR) {
        for (unsigned k = 0; k < 3; k++)
            out->spec[k] = clamp01(specular[k]) * 255.0f;
        out->spec[3] = (c->fog ? fog(c, e, eye) : 1.0f) * 255.0f;
    }
}
