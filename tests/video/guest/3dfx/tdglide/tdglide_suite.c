/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tdglide's suites: each sweeps part of the Glide 2.4 state space from the base case (tdg_base_case: every stage
   off, a flat quad) and hands every point to the core. A case's id names the values it sweeps, its calls the Glide
   calls they reach. */
#include <math.h>
#include <string.h>
#include "tdglide.h"

#define N(a) ((int) (sizeof(a) / sizeof((a)[0])))

typedef struct named {
    int         v;
    const char *n;
} named;

static const named funcs[] = {
    { GR_COMBINE_FUNCTION_ZERO, "zero" },
    { GR_COMBINE_FUNCTION_LOCAL, "local" },
    { GR_COMBINE_FUNCTION_LOCAL_ALPHA, "lalpha" },
    { GR_COMBINE_FUNCTION_SCALE_OTHER, "sother" },
    { GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL, "sother+l" },
    { GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL_ALPHA, "sother+la" },
    { GR_COMBINE_FUNCTION_SCALE_OTHER_MINUS_LOCAL, "s(o-l)" },
    { GR_COMBINE_FUNCTION_SCALE_OTHER_MINUS_LOCAL_ADD_LOCAL, "s(o-l)+l" },
    { GR_COMBINE_FUNCTION_SCALE_OTHER_MINUS_LOCAL_ADD_LOCAL_ALPHA, "s(o-l)+la" },
    { GR_COMBINE_FUNCTION_SCALE_MINUS_LOCAL_ADD_LOCAL, "s(-l)+l" },
    { GR_COMBINE_FUNCTION_SCALE_MINUS_LOCAL_ADD_LOCAL_ALPHA, "s(-l)+la" },
};

/* Factors of the colour path; the texture units' add DETAIL_FACTOR (same value as TEXTURE_ALPHA) and LOD_FRACTION. */
static const named factors[] = {
    { GR_COMBINE_FACTOR_ZERO, "f0" },
    { GR_COMBINE_FACTOR_LOCAL, "fl" },
    { GR_COMBINE_FACTOR_OTHER_ALPHA, "foa" },
    { GR_COMBINE_FACTOR_LOCAL_ALPHA, "fla" },
    { GR_COMBINE_FACTOR_TEXTURE_ALPHA, "fta" },
    { GR_COMBINE_FACTOR_LOD_FRACTION, "flod" },
    { GR_COMBINE_FACTOR_ONE, "f1" },
    { GR_COMBINE_FACTOR_ONE_MINUS_LOCAL, "f1-l" },
    { GR_COMBINE_FACTOR_ONE_MINUS_OTHER_ALPHA, "f1-oa" },
    { GR_COMBINE_FACTOR_ONE_MINUS_LOCAL_ALPHA, "f1-la" },
    { GR_COMBINE_FACTOR_ONE_MINUS_TEXTURE_ALPHA, "f1-ta" },
    { GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION, "f1-lod" },
};

static const named locals[] = {
    { GR_COMBINE_LOCAL_ITERATED, "liter" },
    { GR_COMBINE_LOCAL_CONSTANT, "lconst" },
    { GR_COMBINE_LOCAL_DEPTH, "ldepth" },
};

static const named others[] = {
    { GR_COMBINE_OTHER_ITERATED, "oiter" },
    { GR_COMBINE_OTHER_TEXTURE, "otex" },
    { GR_COMBINE_OTHER_CONSTANT, "oconst" },
};

static const named blends[] = {
    { GR_BLEND_ZERO, "zero" },
    { GR_BLEND_SRC_ALPHA, "sa" },
    { GR_BLEND_SRC_COLOR, "color" }, /* DST_COLOR as a source factor */
    { GR_BLEND_DST_ALPHA, "da" },
    { GR_BLEND_ONE, "one" },
    { GR_BLEND_ONE_MINUS_SRC_ALPHA, "1-sa" },
    { GR_BLEND_ONE_MINUS_SRC_COLOR, "1-color" },
    { GR_BLEND_ONE_MINUS_DST_ALPHA, "1-da" },
    { GR_BLEND_ALPHA_SATURATE, "sat" }, /* PREFOG_COLOR as a destination factor */
};

static const named cmps[] = {
    { GR_CMP_NEVER, "never" },   { GR_CMP_LESS, "less" },     { GR_CMP_EQUAL, "equal" },
    { GR_CMP_LEQUAL, "lequal" }, { GR_CMP_GREATER, "greater" }, { GR_CMP_NOTEQUAL, "notequal" },
    { GR_CMP_GEQUAL, "gequal" }, { GR_CMP_ALWAYS, "always" },
};

static const named depth_modes[] = {
    { GR_DEPTHBUFFER_ZBUFFER, "z" },
    { GR_DEPTHBUFFER_WBUFFER, "w" },
    { GR_DEPTHBUFFER_ZBUFFER_COMPARE_TO_BIAS, "zbias" },
    { GR_DEPTHBUFFER_WBUFFER_COMPARE_TO_BIAS, "wbias" },
};

static const named formats[] = {
    { GR_TEXFMT_RGB_332, "rgb332" },     { GR_TEXFMT_YIQ_422, "yiq422" },   { GR_TEXFMT_ALPHA_8, "a8" },
    { GR_TEXFMT_INTENSITY_8, "i8" },     { GR_TEXFMT_ALPHA_INTENSITY_44, "ai44" }, { GR_TEXFMT_P_8, "p8" },
    { GR_TEXFMT_ARGB_8332, "argb8332" }, { GR_TEXFMT_AYIQ_8422, "ayiq8422" }, { GR_TEXFMT_RGB_565, "rgb565" },
    { GR_TEXFMT_ARGB_1555, "argb1555" }, { GR_TEXFMT_ARGB_4444, "argb4444" }, { GR_TEXFMT_ALPHA_INTENSITY_88, "ai88" },
    { GR_TEXFMT_AP_88, "ap88" },
};

/* ---- building blocks ---- */

/* The quad x0..x1, y0..y1 as two triangles, with the corners' texture coordinates. */
static void
quad(tdg_case *c, float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1)
{
    tdg_vertex v = c->pr.v[0];

    c->pr.kind = TDG_PRIM_TRIS;
    c->pr.n    = 6;
    v.x = x0, v.y = y0, v.s = s0, v.t = t0;
    c->pr.v[0] = v;
    v.x = x1, v.y = y0, v.s = s1, v.t = t0;
    c->pr.v[1] = v;
    v.x = x1, v.y = y1, v.s = s1, v.t = t1;
    c->pr.v[2] = v;
    c->pr.v[3] = c->pr.v[0];
    c->pr.v[4] = c->pr.v[2];
    v.x = x0, v.y = y1, v.s = s0, v.t = t1;
    c->pr.v[5] = v;
}

/* A quad textured from (s0, t0) to (s1, t1), each sample a third of a sixteenth of a texel of level `level` off the
   grid of sixteenths, where the bilinear weights turn and texel edges lie. The offset is 2^(level - l) / 3 sixteenths
   of level l, no whole number, and a twelfth or more for the two levels after `level`: no sample of those levels or
   the finer ones lies on a step the chip's iterators may fall either side of. It is rounded to 1/1024 of a texel of
   level 0, which a float holds beside coordinates below 2^14, so the differences Glide takes the gradients from stay
   exact: a quad drawn at a whole LOD stays at it, not a hair below, where the chip takes the level before. */
static void
textured_quad(tdg_case *c, int level, float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1)
{
    const float off = (float) (floor((double) (1 << level) * 1024.0 / 48.0 + 0.5) / 1024.0);

    quad(c, x0, y0, x1, y1, s0 + off, t0 + off, s1 + off, t1 + off);
}

/* A fan from the cell's centre to points at radius r and the angles turns (degrees, clockwise on screen): vertex 0
   the centre, the base's first vertex otherwise. */
static void
fan_around(tdg_case *c, float r, const float *turns, int n)
{
    const tdg_vertex v = c->pr.v[0];
    int              k;

    c->pr.v[0]   = v;
    c->pr.v[0].x = c->pr.v[0].y = 32.0f;
    for (k = 0; k < n; k++) {
        const double a = turns[k] * 3.14159265358979 / 180.0;

        c->pr.v[k + 1]   = v;
        c->pr.v[k + 1].x = 32.0f + r * (float) cos(a);
        c->pr.v[k + 1].y = 32.0f + r * (float) sin(a);
    }
}

/* Corners 0 1 2 5 of the quad (top left, top right, bottom right, bottom left) get their own value of a field. */
#define CORNERS(c, field, tl, tr, br, bl)                                                                   \
    do {                                                                                                    \
        (c)->pr.v[0].field = (tl), (c)->pr.v[3].field = (tl), (c)->pr.v[1].field = (tr);                    \
        (c)->pr.v[2].field = (br), (c)->pr.v[4].field = (br), (c)->pr.v[5].field = (bl);                    \
    } while (0)

/* A texture on unit 0 that every colour path input differs from: the base's solid ARGB 4444. */
static void
textured(tdg_case *c)
{
    c->st.tmu[0].on = 1;
}

/* What the auxiliary buffer is: neither (its write mask then still reaches it), the alpha planes or a Z buffer. */
enum { AUX_NEITHER, AUX_PLANES, AUX_Z };
static const named aux_kinds[] = { { AUX_NEITHER, "none" }, { AUX_PLANES, "planes" }, { AUX_Z, "z" } };

static void
aux_kind(tdg_case *c, int kind)
{
    c->st.alpha_mask = kind == AUX_PLANES;
    c->st.depth_mode = kind == AUX_Z ? GR_DEPTHBUFFER_ZBUFFER : GR_DEPTHBUFFER_DISABLE;
}

/* The alpha planes on and written: the destination alpha the blend reads and the combine's alpha lands in. */
static void
alpha_planes(tdg_case *c)
{
    aux_kind(c, AUX_PLANES);
    c->st.depth_mask = 1;
}

/* ---- colour and alpha combine ---- */

static void
suite_cc(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int f, x, l, o, inv;

    for (f = 0; f < N(funcs); f++)
        for (x = 0; x < N(factors); x++)
            for (l = 0; l < 2; l++)
                for (o = 0; o < N(others); o++)
                    for (inv = 0; inv < 2; inv++) {
                        tdg_case c = *base;

                        if (factors[x].v == GR_COMBINE_FACTOR_LOD_FRACTION
                            || factors[x].v == GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION)
                            continue; /* texture units only */
                        textured(&c);
                        c.st.cc.func   = funcs[f].v;
                        c.st.cc.factor = factors[x].v;
                        c.st.cc.local  = locals[l].v;
                        c.st.cc.other  = others[o].v;
                        c.st.cc.invert = inv;
                        tdg_case_id(&c, "cc-%s-%s-%s-%s%s", funcs[f].n, factors[x].n, locals[l].n, others[o].n,
                                    inv ? "-inv" : "");
                        tdg_case_calls(&c, "grColorCombine(%d,%d,%d,%d,%d)", funcs[f].v, factors[x].v, locals[l].v,
                                       others[o].v, inv);
                        emit(t, &c);
                    }
}

/* The alpha unit, read back through the alpha planes. */
static void
suite_ac(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int f, x, l, o, inv;

    for (f = 0; f < N(funcs); f++)
        for (x = 0; x < N(factors); x++)
            for (l = 0; l < N(locals); l++)
                for (o = 0; o < N(others); o++)
                    for (inv = 0; inv < 2; inv++) {
                        tdg_case c = *base;

                        if (factors[x].v == GR_COMBINE_FACTOR_LOD_FRACTION
                            || factors[x].v == GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION)
                            continue;
                        textured(&c);
                        alpha_planes(&c);
                        c.st.ac.func    = funcs[f].v;
                        c.st.ac.factor  = factors[x].v;
                        c.st.ac.local   = locals[l].v;
                        c.st.ac.other   = others[o].v;
                        c.st.ac.invert  = inv;
                        tdg_case_id(&c, "ac-%s-%s-%s-%s%s", funcs[f].n, factors[x].n, locals[l].n, others[o].n,
                                    inv ? "-inv" : "");
                        tdg_case_calls(&c, "grAlphaCombine(%d,%d,%d,%d,%d) grColorMask(1,1)", funcs[f].v,
                                       factors[x].v, locals[l].v, others[o].v, inv);
                        emit(t, &c);
                    }
}

/* grAlphaControlsITRGBLighting: the texture's alpha bit 7 picks the local colour. */
static void
suite_itrgb(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const u32 texels[] = { 0x7fff, 0x8000, 0xffff, 0x0123 }; /* ARGB 1555-ish halves of ARGB 4444 */
    int              i, f;

    for (i = 0; i < N(texels); i++)
        for (f = 0; f < 3; f++) {
            tdg_case c = *base;

            textured(&c);
            c.st.tmu[0].solid    = texels[i];
            c.st.itrgb_lighting  = 1;
            c.st.cc.func         = f == 0 ? GR_COMBINE_FUNCTION_LOCAL : GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL;
            c.st.cc.factor       = f == 2 ? GR_COMBINE_FACTOR_LOCAL : GR_COMBINE_FACTOR_ONE;
            c.st.cc.other        = GR_COMBINE_OTHER_TEXTURE;
            tdg_case_id(&c, "itrgb-%04lx-%s", texels[i], f == 0 ? "local" : (f == 1 ? "add" : "scale"));
            tdg_case_calls(&c, "grAlphaControlsITRGBLighting(1) grColorCombine(%d,%d,0,1,0)", c.st.cc.func,
                           c.st.cc.factor);
            emit(t, &c);
        }
}

/* ---- per-pixel tests ---- */

static void
suite_blend(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int planes, s, d;

    for (planes = 0; planes < 2; planes++)
        for (s = 0; s < N(blends); s++)
            for (d = 0; d < N(blends); d++) {
                tdg_case c = *base;

                c.sc.kind = TDG_SCENE_STRIPES;
                if (planes)
                    alpha_planes(&c);
                c.st.blend_src   = blends[s].v;
                c.st.blend_dst   = blends[d].v;
                c.st.fog_mode    = GR_FOG_WITH_ITERATED_ALPHA; /* so PREFOG_COLOR differs from the source */
                tdg_case_id(&c, "blend-%s-%s%s", blends[s].n, blends[d].n, planes ? "-planes" : "");
                tdg_case_calls(&c, "grAlphaBlendFunction(%d,%d,1,0)%s", blends[s].v, blends[d].v,
                               planes ? " grColorMask(1,1)" : "");
                emit(t, &c);
            }
    /* The alpha planes' own factors. */
    for (s = 0; s < N(blends); s++)
        for (d = 0; d < N(blends); d++) {
            tdg_case c = *base;

            if (blends[s].v == GR_BLEND_SRC_COLOR || blends[s].v == GR_BLEND_ONE_MINUS_SRC_COLOR
                || blends[d].v == GR_BLEND_SRC_COLOR || blends[d].v == GR_BLEND_ONE_MINUS_SRC_COLOR
                || blends[s].v == GR_BLEND_ALPHA_SATURATE || blends[d].v == GR_BLEND_ALPHA_SATURATE)
                continue;
            c.sc.kind = TDG_SCENE_STRIPES;
            alpha_planes(&c);
            c.st.blend_asrc = blends[s].v;
            c.st.blend_adst = blends[d].v;
            tdg_case_id(&c, "ablend-%s-%s", blends[s].n, blends[d].n);
            tdg_case_calls(&c, "grAlphaBlendFunction(4,0,%d,%d) grColorMask(1,1)", blends[s].v, blends[d].v);
            emit(t, &c);
        }
}

static void
suite_atest(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const int refs[] = { 0, 159, 160, 161, 255 };
    int              f, r, ramp;

    for (ramp = 0; ramp < 2; ramp++)
        for (f = 0; f < N(cmps); f++)
            for (r = 0; r < N(refs); r++) {
                tdg_case c = *base;

                if (ramp && refs[r] != 160)
                    continue;
                if (ramp)
                    CORNERS(&c, a, 0.0f, 255.0f, 255.0f, 0.0f);
                c.st.alpha_func = cmps[f].v;
                c.st.alpha_ref  = refs[r];
                tdg_case_id(&c, "atest-%s-%d%s", cmps[f].n, refs[r], ramp ? "-ramp" : "");
                tdg_case_calls(&c, "grAlphaTestFunction(%d) grAlphaTestReferenceValue(%d)", cmps[f].v, refs[r]);
                emit(t, &c);
            }
}

static void
suite_depth(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const int biases[] = { -32768, -4096, -1, 1, 4096, 32767 };
    int              m, f, mask, b;

    for (m = 0; m < N(depth_modes); m++)
        for (f = 0; f < N(cmps); f++)
            for (mask = 0; mask < 2; mask++) {
                tdg_case c = *base;

                c.sc.kind       = TDG_SCENE_STRIPES;
                c.st.depth_mode = depth_modes[m].v;
                c.st.depth_func = cmps[f].v;
                c.st.depth_mask = mask;
                c.st.depth_bias = 0x6000;
                if (depth_modes[m].v == GR_DEPTHBUFFER_ZBUFFER || depth_modes[m].v == GR_DEPTHBUFFER_ZBUFFER_COMPARE_TO_BIAS)
                    CORNERS(&c, z, 0.0f, 0.0f, 65535.0f, 65535.0f);
                else
                    CORNERS(&c, oow, 1.0f / 1.5f, 1.0f / 1.5f, 1.0f / 3000.0f, 1.0f / 3000.0f);
                if (depth_modes[m].v == GR_DEPTHBUFFER_ZBUFFER || depth_modes[m].v == GR_DEPTHBUFFER_WBUFFER)
                    c.st.depth_bias = 0;
                tdg_case_id(&c, "depth-%s-%s%s", depth_modes[m].n, cmps[f].n, mask ? "-mask" : "");
                tdg_case_calls(&c, "grDepthBufferMode(%d) grDepthBufferFunction(%d) grDepthMask(%d) grDepthBiasLevel(%d)",
                               depth_modes[m].v, cmps[f].v, mask, c.st.depth_bias);
                emit(t, &c);
            }
    for (m = 0; m < 2; m++)
        for (b = 0; b < N(biases); b++) {
            tdg_case c = *base;

            c.sc.kind       = TDG_SCENE_STRIPES;
            c.st.depth_mode = depth_modes[m].v;
            c.st.depth_func = GR_CMP_ALWAYS;
            c.st.depth_mask = 1;
            c.st.depth_bias = biases[b];
            CORNERS(&c, z, 1000.0f, 1000.0f, 64000.0f, 64000.0f);
            CORNERS(&c, oow, 1.0f / 1.5f, 1.0f / 1.5f, 1.0f / 3000.0f, 1.0f / 3000.0f);
            tdg_case_id(&c, "depthbias-%s-%d", depth_modes[m].n, biases[b]);
            tdg_case_calls(&c, "grDepthBufferMode(%d) grDepthBiasLevel(%d)", depth_modes[m].v, biases[b]);
            emit(t, &c);
        }
}

static void
suite_fog(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const int flags[] = { 0, GR_FOG_ADD2, GR_FOG_MULT2, GR_FOG_ADD2 | GR_FOG_MULT2 };
    int              tab, fl, e, k;

    /* W through every part of the table: 2^-e times 1, 1.25, 1.5, 1.75 hits each exponent and mantissa pair. */
    for (tab = 0; tab < TDG_FOG_TABLES; tab++)
        for (e = 0; e < 16; e++)
            for (k = 0; k < 4; k++) {
                tdg_case c = *base;
                float    oow = (1.0f + 0.25f * (float) k) / (float) (2UL << e);

                c.st.fog_mode  = GR_FOG_WITH_TABLE;
                c.st.fog_table = tab;
                CORNERS(&c, oow, oow, oow, oow, oow);
                tdg_case_id(&c, "fog-table%d-w%d.%d", tab, e, k);
                tdg_case_calls(&c, "grFogMode(%d) grFogTable(%d)", GR_FOG_WITH_TABLE, tab);
                emit(t, &c);
            }
    for (fl = 0; fl < N(flags); fl++)
        for (k = 0; k < 2; k++) {
            tdg_case c = *base;

            c.st.fog_mode  = (k ? GR_FOG_WITH_ITERATED_ALPHA : GR_FOG_WITH_TABLE) | flags[fl];
            c.st.fog_table = 0;
            CORNERS(&c, oow, 0.3f, 0.3f, 0.3f, 0.3f);
            tdg_case_id(&c, "fog-%s-%s%s", k ? "iter" : "table", (flags[fl] & GR_FOG_ADD2) ? "add2" : "",
                        (flags[fl] & GR_FOG_MULT2) ? "mult2" : "");
            tdg_case_calls(&c, "grFogMode(%d)", c.st.fog_mode);
            emit(t, &c);
        }
}

static void
suite_chroma(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int o, match, pat;

    for (o = 0; o < N(others); o++)
        for (match = 0; match < 2; match++)
            for (pat = 0; pat < 2; pat++) {
                tdg_case c = *base;
                u32      key;

                textured(&c);
                c.st.tmu[0].pattern = pat ? TDG_TEX_CHECKER : TDG_TEX_SOLID;
                c.st.tmu[0].format  = GR_TEXFMT_RGB_565;
                textured_quad(&c, c.st.tmu[0].large_lod, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, 256.0f, 256.0f);
                c.st.cc.func  = GR_COMBINE_FUNCTION_SCALE_OTHER;
                c.st.cc.factor = GR_COMBINE_FACTOR_ONE;
                c.st.cc.other = others[o].v;
                c.st.chroma   = 1;
                if (others[o].v == GR_COMBINE_OTHER_TEXTURE)
                    key = tdg_expand(&c.st.tmu[0], tdg_texel(&c.st.tmu[0], GR_LOD_8, 0, 0));
                else if (others[o].v == GR_COMBINE_OTHER_ITERATED)
                    key = TDG_ARGB(0, 200, 100, 50);
                else
                    key = c.st.constant;
                c.st.chroma_key = match ? key : key ^ 0x000100UL;
                if (pat && others[o].v != GR_COMBINE_OTHER_TEXTURE)
                    continue;
                tdg_case_id(&c, "chroma-%s-%s%s", others[o].n, match ? "match" : "near", pat ? "-checker" : "");
                tdg_case_calls(&c, "grChromakeyMode(1) grChromakeyValue(%08lx)", c.st.chroma_key);
                emit(t, &c);
            }
}

static void
suite_mask(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int aux, rgb, write;

    for (aux = 0; aux < N(aux_kinds); aux++)
        for (rgb = 0; rgb < 2; rgb++)
            for (write = 0; write < 2; write++) {
                tdg_case c = *base;

                c.sc.kind = TDG_SCENE_STRIPES;
                aux_kind(&c, aux_kinds[aux].v);
                c.st.rgb_mask   = rgb;
                c.st.depth_mask = write;
                c.st.depth_func = GR_CMP_ALWAYS;
                tdg_case_id(&c, "mask-%s-rgb%d-aux%d", aux_kinds[aux].n, rgb, write);
                tdg_case_calls(&c, "grColorMask(%d,%d) grDepthMask(%d) grDepthBufferMode(%d)", rgb, c.st.alpha_mask,
                               write, c.st.depth_mode);
                emit(t, &c);
            }
}

static void
suite_dither(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const named modes[] = { { GR_DITHER_DISABLE, "off" }, { GR_DITHER_2x2, "2x2" }, { GR_DITHER_4x4, "4x4" } };
    static const u32   colors[] = { 0x00030507UL, 0x00848281UL, 0x00fbfdfeUL, 0x007c3e9cUL };
    int                m, k, ramp;

    for (m = 0; m < N(modes); m++)
        for (ramp = 0; ramp < 2; ramp++)
            for (k = 0; k < (ramp ? 1 : N(colors)); k++) {
                tdg_case c = *base;

                quad(&c, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, 0.0f, 0.0f);
                if (ramp) {
                    CORNERS(&c, r, 0.0f, 255.0f, 255.0f, 0.0f);
                    CORNERS(&c, g, 0.0f, 0.0f, 255.0f, 255.0f);
                    CORNERS(&c, b, 255.0f, 0.0f, 0.0f, 255.0f);
                } else {
                    CORNERS(&c, r, (float) TDG_R(colors[k]), (float) TDG_R(colors[k]), (float) TDG_R(colors[k]),
                            (float) TDG_R(colors[k]));
                    CORNERS(&c, g, (float) TDG_G(colors[k]), (float) TDG_G(colors[k]), (float) TDG_G(colors[k]),
                            (float) TDG_G(colors[k]));
                    CORNERS(&c, b, (float) TDG_B(colors[k]), (float) TDG_B(colors[k]), (float) TDG_B(colors[k]),
                            (float) TDG_B(colors[k]));
                }
                c.st.dither = modes[m].v;
                /* the mean holds where the dither spreads the truncation over a block, not with it off */
                c.checks |= (ramp || modes[m].v == GR_DITHER_DISABLE) ? 0 : TDG_CHECK_MEAN;
                if (ramp)
                    tdg_case_id(&c, "dither-%s-ramp", modes[m].n);
                else
                    tdg_case_id(&c, "dither-%s-%06lx", modes[m].n, colors[k]);
                tdg_case_calls(&c, "grDitherMode(%d)", modes[m].v);
                emit(t, &c);
            }
}

/* ---- geometry ---- */

static void
suite_clip(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const int wins[][4] = { { 16, 16, 48, 48 }, { 0, 0, 20, 64 }, { 40, 30, 64, 34 }, { 30, 30, 31, 31 },
                                   { 60, 60, 64, 64 }, { 20, 20, 20, 40 } };
    int              w, clear;

    for (clear = 0; clear < 2; clear++)
        for (w = 0; w < N(wins); w++) {
            tdg_case c = *base;

            memcpy(c.st.clip, wins[w], sizeof(c.st.clip));
            if (clear) {
                c.pr.kind        = TDG_PRIM_CLEAR;
                c.pr.clear_color = TDG_ARGB(0, 10, 250, 30);
                c.pr.clear_depth = 0x1234;
                c.st.depth_mask  = 1;
            }
            tdg_case_id(&c, "clip-%s-%d.%d.%d.%d", clear ? "clear" : "tri", wins[w][0], wins[w][1], wins[w][2],
                        wins[w][3]);
            tdg_case_calls(&c, "grClipWindow%s", clear ? " grBufferClear" : "");
            emit(t, &c);
        }
}

static void
suite_clear(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const u32 colors[] = { 0x00000000UL, 0x00ffffffUL, 0x00f81f07UL, 0x0018e7f0UL };
    static const int depths[] = { 0, 0x1234, 0xfffe, 0xffff };
    int              k, aux, rgb, write;

    for (k = 0; k < N(colors); k++)
        for (aux = 0; aux < N(aux_kinds); aux++)
            for (rgb = 0; rgb < 2; rgb++)
                for (write = 0; write < 2; write++) {
                    tdg_case c = *base;

                    c.sc.kind = TDG_SCENE_STRIPES;
                    aux_kind(&c, aux_kinds[aux].v);
                    c.pr.kind        = TDG_PRIM_CLEAR;
                    c.pr.clear_color = colors[k];
                    c.pr.clear_alpha = 0x5a + k;
                    c.pr.clear_depth = depths[k];
                    c.st.depth_bias  = 0x0321 * (k + 1); /* what zaColor holds when the clear loads neither */
                    c.st.rgb_mask    = rgb;
                    c.st.depth_mask  = write;
                    tdg_case_id(&c, "clear-%06lx-%s-rgb%d-aux%d", colors[k], aux_kinds[aux].n, rgb, write);
                    tdg_case_calls(&c, "grBufferClear grColorMask(%d,%d) grDepthMask(%d) grDepthBufferMode(%d)", rgb,
                                   c.st.alpha_mask, write, c.st.depth_mode);
                    emit(t, &c);
                }
}

static void
suite_prim(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int      i, cull;
    tdg_case c;

    /* Triangles both ways round, under each cull mode. */
    for (cull = 0; cull < 3; cull++)
        for (i = 0; i < 2; i++) {
            c = *base;
            c.pr.n = 3;
            c.pr.v[0].x = 5.0f, c.pr.v[0].y = 3.0f;
            c.pr.v[i ? 2 : 1].x = 60.0f, c.pr.v[i ? 2 : 1].y = 20.0f;
            c.pr.v[i ? 1 : 2].x = 22.0f, c.pr.v[i ? 1 : 2].y = 61.0f;
            c.pr.v[1].a = c.pr.v[2].a = c.pr.v[0].a;
            c.st.cull = cull;
            tdg_case_id(&c, "prim-tri-%s-cull%d", i ? "ccw" : "cw", cull);
            tdg_case_calls(&c, "grDrawTriangle grCullMode(%d)", cull);
            emit(t, &c);
        }
    /* Gouraud: every channel and alpha differ at the corners. */
    c = *base;
    quad(&c, 0.0f, 0.0f, 64.0f, 64.0f, 0, 0, 0, 0);
    CORNERS(&c, r, 255.0f, 0.0f, 128.0f, 30.0f);
    CORNERS(&c, g, 0.0f, 255.0f, 60.0f, 200.0f);
    CORNERS(&c, b, 10.0f, 90.0f, 255.0f, 0.0f);
    tdg_case_id(&c, "prim-gouraud");
    tdg_case_calls(&c, "grDrawTriangle");
    emit(t, &c);
    /* A fan and a planar polygon: a hexagon. */
    for (i = 0; i < 2; i++) {
        static const float hx[6] = { 32, 58, 58, 32, 6, 6 }, hy[6] = { 4, 18, 46, 60, 46, 18 };
        int                k;

        c = *base;
        c.pr.kind = i ? TDG_PRIM_PLANAR : TDG_PRIM_FAN;
        c.pr.n    = 6;
        for (k = 0; k < 6; k++) {
            c.pr.v[k]   = base->pr.v[0];
            c.pr.v[k].x = hx[k];
            c.pr.v[k].y = hy[k];
            if (!i)
                c.pr.v[k].g = (float) (k * 40);
        }
        tdg_case_id(&c, "prim-%s", i ? "planar" : "fan");
        tdg_case_calls(&c, i ? "grDrawPlanarPolygonVertexList" : "grDrawPolygonVertexList");
        emit(t, &c);
    }
    /* Polygons whose triangles turn both ways, under each cull mode: Voodoo2's and Voodoo3's Glide send a fan, whose
       triangles the setup unit culls one by one. */
    for (i = 0; i < 2; i++)
        for (cull = 0; cull < 3; cull++) {
            static const float turns[] = { 0, 70, 40, 110, 180, 150, 220, 290, 260, 330 };
            int                k;

            c         = *base;
            c.pr.kind = i ? TDG_PRIM_PLANAR : TDG_PRIM_FAN;
            c.pr.n    = 1 + N(turns);
            fan_around(&c, 28.0f, turns, N(turns));
            c.st.cull = cull;
            if (!i)
                for (k = 0; k < c.pr.n; k++)
                    c.pr.v[k].g = (float) (k * 23);
            tdg_case_id(&c, "prim-%s-turns-cull%d", i ? "planar" : "fan", cull);
            tdg_case_calls(&c, "%s grCullMode(%d)", i ? "grDrawPlanarPolygonVertexList" : "grDrawPolygonVertexList",
                           cull);
            emit(t, &c);
        }
    /* A fan of more vertices than one of Voodoo2's or Voodoo3's packets takes (15): a closed circle. */
    {
        float turns[TDG_MAX_VERTICES - 1];
        int   k;

        for (k = 0; k < N(turns); k++)
            turns[k] = 360.0f * (float) k / (float) (N(turns) - 1);
        c = *base;
        c.pr.kind = TDG_PRIM_FAN;
        c.pr.n    = TDG_MAX_VERTICES;
        fan_around(&c, 29.0f, turns, N(turns));
        for (k = 0; k < c.pr.n; k++)
            c.pr.v[k].r = (float) (k * 13);
        tdg_case_id(&c, "prim-fan-long");
        tdg_case_calls(&c, "grDrawPolygonVertexList(%d)", c.pr.n);
        emit(t, &c);
    }
    /* Lines: across, down, shallow, steep, both directions; ends at pixel centres. */
    {
        static const float lines[][4] = { { 4.5f, 10.5f, 59.5f, 10.5f }, { 20.5f, 2.5f, 20.5f, 61.5f },
                                          { 3.5f, 30.5f, 60.5f, 41.5f }, { 40.5f, 3.5f, 52.5f, 60.5f },
                                          { 60.5f, 55.5f, 5.5f, 50.5f }, { 30.5f, 60.5f, 26.5f, 5.5f } };
        int                k;

        c = *base;
        c.pr.kind = TDG_PRIM_LINES;
        c.pr.n    = 2 * N(lines);
        for (k = 0; k < N(lines); k++) {
            c.pr.v[2 * k]       = base->pr.v[0];
            c.pr.v[2 * k + 1]   = base->pr.v[0];
            c.pr.v[2 * k].x     = lines[k][0];
            c.pr.v[2 * k].y     = lines[k][1];
            c.pr.v[2 * k + 1].x = lines[k][2];
            c.pr.v[2 * k + 1].y = lines[k][3];
            c.pr.v[2 * k].b     = (float) (k * 40);
            c.pr.v[2 * k + 1].b = (float) (k * 40);
        }
        tdg_case_id(&c, "prim-lines");
        tdg_case_calls(&c, "grDrawLine");
        emit(t, &c);
    }
    /* Points on a grid, at pixel centres. */
    c = *base;
    c.pr.kind = TDG_PRIM_POINTS;
    c.pr.n    = 12; /* four by three */
    for (i = 0; i < c.pr.n; i++) {
        c.pr.v[i]   = base->pr.v[0];
        c.pr.v[i].x = 6.5f + (float) (i % 4) * 15.0f;
        c.pr.v[i].y = 8.5f + (float) (i / 4) * 19.0f;
        c.pr.v[i].r = (float) (i * 20);
    }
    tdg_case_id(&c, "prim-points");
    tdg_case_calls(&c, "grDrawPoint");
    emit(t, &c);
    /* Antialiased triangles: inside as plain ones; the edges are Glide's. */
    c = *base;
    c.pr.kind = TDG_PRIM_AA_TRIS;
    c.st.blend_src = GR_BLEND_SRC_ALPHA;
    c.st.blend_dst = GR_BLEND_ONE_MINUS_SRC_ALPHA;
    c.pr.v[0].a = c.pr.v[1].a = c.pr.v[2].a = c.pr.v[3].a = c.pr.v[4].a = c.pr.v[5].a = 255.0f;
    tdg_case_id(&c, "prim-aa");
    tdg_case_calls(&c, "grAADrawTriangle");
    emit(t, &c);
    /* Sub-pixel vertices. */
    c = *base;
    quad(&c, 7.3f, 9.6f, 51.7f, 50.1f, 0, 0, 0, 0);
    tdg_case_id(&c, "prim-subpixel");
    tdg_case_calls(&c, "grDrawTriangle");
    emit(t, &c);
}

static void
suite_origin(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int k;

    for (k = 0; k < 3; k++) {
        tdg_case c = *base;

        c.st.origin = GR_ORIGIN_LOWER_LEFT;
        if (k == 0) {
            c.pr.n      = 3;
            c.pr.v[2].x = 20.0f; /* not symmetric in y */
        } else if (k == 1) {
            quad(&c, 0.0f, 0.0f, 64.0f, 64.0f, 0, 0, 0, 0);
            CORNERS(&c, r, 255.0f, 0.0f, 0.0f, 255.0f);
            CORNERS(&c, g, 0.0f, 0.0f, 255.0f, 255.0f);
        } else {
            /* the clip's rows counted up from the screen's last, which a FASTFILL takes them as, cell rows 6-19 */
            c.pr.kind = TDG_PRIM_CLEAR;
            c.pr.clear_color = TDG_ARGB(0, 99, 199, 9);
            c.st.clip[0] = 4, c.st.clip[1] = SCREEN_H - 2 * TDG_Y - 20;
            c.st.clip[2] = 30, c.st.clip[3] = SCREEN_H - 2 * TDG_Y - 6;
        }
        tdg_case_id(&c, "origin-lower-%s", k == 0 ? "tri" : (k == 1 ? "gouraud" : "clipclear"));
        tdg_case_calls(&c, "grSstOrigin(1)");
        emit(t, &c);
    }
}

/* ---- textures ---- */

/* A texture on unit `unit` of format and pattern, 8x8 texels magnified to fill the cell. */
static void
texture_case(tdg_case *c, int unit, int format, int pattern)
{
    tdg_tmu *u = &c->st.tmu[unit];

    u->on      = 1;
    u->format  = format;
    u->pattern = pattern;
    textured_quad(c, u->large_lod, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, 256.0f, 256.0f);
    c->st.cc.func   = GR_COMBINE_FUNCTION_SCALE_OTHER;
    c->st.cc.factor = GR_COMBINE_FACTOR_ONE;
    c->st.cc.other  = GR_COMBINE_OTHER_TEXTURE;
    c->st.ac        = c->st.cc;
    alpha_planes(c); /* the texture's alpha lands in them */
}

static void
suite_texfmt(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int f, pat, filt, tab, set;

    for (f = 0; f < N(formats); f++)
        for (pat = 0; pat < 2; pat++)
            for (filt = 0; filt < 2; filt++)
                for (tab = 0; tab < 2; tab++)
                    for (set = 0; set < 2; set++) {
                        tdg_case c = *base;
                        int      yiq = formats[f].v == GR_TEXFMT_YIQ_422 || formats[f].v == GR_TEXFMT_AYIQ_8422;

                        if (!yiq && (tab || set))
                            continue;
                        texture_case(&c, 0, formats[f].v, pat ? TDG_TEX_NOISE : TDG_TEX_CHECKER);
                        c.st.tmu[0].min_filter = c.st.tmu[0].mag_filter = filt;
                        c.st.tmu[0].table      = tab ? GR_TEXTABLE_NCC1 : GR_TEXTABLE_NCC0;
                        c.st.tmu[0].ncc_set    = set;
                        tdg_case_id(&c, "tex-%s-%s-%s%s", formats[f].n, pat ? "noise" : "checker",
                                    filt ? "bilinear" : "point", yiq ? (tab ? (set ? "-ncc1b" : "-ncc1") : (set ? "-ncc0b" : "-ncc0")) : "");
                        tdg_case_calls(&c, "grTexSource(fmt=%d) grTexFilterMode(%d)%s", formats[f].v, filt,
                                       yiq ? " grTexDownloadTable(ncc) grTexNCCTable" : "");
                        emit(t, &c);
                    }
}

static void
suite_texaddr(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int cs, ct, filt, a, lod;

    /* Coordinates from -1 to 2 times the texture: wrap repeats it, clamp holds the edge texels. */
    for (cs = 0; cs < 2; cs++)
        for (ct = 0; ct < 2; ct++)
            for (filt = 0; filt < 2; filt++) {
                tdg_case c = *base;

                texture_case(&c, 0, GR_TEXFMT_RGB_565, TDG_TEX_NOISE);
                textured_quad(&c, c.st.tmu[0].large_lod, 0.0f, 0.0f, 64.0f, 64.0f, -256.0f, -256.0f, 512.0f, 512.0f);
                c.st.tmu[0].clamp_s = cs;
                c.st.tmu[0].clamp_t = ct;
                c.st.tmu[0].min_filter = c.st.tmu[0].mag_filter = filt;
                tdg_case_id(&c, "texclamp-s%s-t%s-%s", cs ? "clamp" : "wrap", ct ? "clamp" : "wrap",
                            filt ? "bilinear" : "point");
                tdg_case_calls(&c, "grTexClampMode(%d,%d)", cs, ct);
                emit(t, &c);
            }
    /* Every aspect ratio, at three sizes. */
    for (a = GR_ASPECT_8x1; a <= GR_ASPECT_1x8; a++)
        for (lod = GR_LOD_256; lod <= GR_LOD_8; lod += 3) {
            tdg_case c = *base;
            int      w, h;

            texture_case(&c, 0, GR_TEXFMT_ARGB_1555, TDG_TEX_NOISE);
            c.st.tmu[0].aspect    = a;
            c.st.tmu[0].large_lod = lod;
            c.st.tmu[0].small_lod = lod;
            tdg_level_dims(lod, a, &w, &h);
            /* one texel per pixel's quarter: the s and t that span w and h texels over 64 pixels at most */
            textured_quad(&c, lod, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, (float) (w < 16 ? w : 16) * (float) (1 << lod),
                          (float) (h < 16 ? h : 16) * (float) (1 << lod));
            tdg_case_id(&c, "texaspect-%d-lod%d", a, lod);
            tdg_case_calls(&c, "grTexSource(aspect=%d,lod=%d)", a, lod);
            emit(t, &c);
        }
}

static void
suite_mip(tdg *t, tdg_emit emit, const tdg_case *base)
{
    /* the LOD dither with Glide's hint that allows it, and without, which drops it */
    static const struct {
        int         mode, hint;
        const char *n;
    } modes[] = { { GR_MIPMAP_DISABLE, 0, "off" }, { GR_MIPMAP_NEAREST, 0, "nearest" },
                  { GR_MIPMAP_NEAREST_DITHER, 1, "dither" }, { GR_MIPMAP_NEAREST_DITHER, 0, "dither-nohint" } };
    static const float  biases[] = { -1.0f, 0.0f, 0.5f, 1.0f, 2.75f };
    int                 m, scale, b, filt;

    /* A 64x64 mip map with a colour of its own per level, drawn at its size down to 1/16 of it. */
    for (m = 0; m < N(modes); m++)
        for (scale = 0; scale < 5; scale++)
            for (b = 0; b < N(biases); b++)
                for (filt = 0; filt < 2; filt++) {
                    tdg_case c = *base;
                    float    span = 256.0f * (float) (1 << scale); /* 1 to 16 texels of level 0 a pixel */

                    texture_case(&c, 0, GR_TEXFMT_RGB_565, TDG_TEX_LEVELS);
                    c.st.tmu[0].large_lod  = GR_LOD_64;
                    c.st.tmu[0].small_lod  = GR_LOD_1;
                    c.st.tmu[0].mipmap     = modes[m].mode;
                    c.st.mip_dither_hint   = modes[m].hint;
                    c.st.tmu[0].lod_bias   = biases[b];
                    c.st.tmu[0].min_filter = c.st.tmu[0].mag_filter = filt;
                    textured_quad(&c, c.st.tmu[0].small_lod, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, span, span);
                    tdg_case_id(&c, "mip-%s-x%d-bias%d-%s", modes[m].n, 1 << scale, (int) (biases[b] * 4.0f),
                                filt ? "bilinear" : "point");
                    tdg_case_calls(&c, "grHints(mipdither,%d) grTexMipMapMode(%d) grTexLodBiasValue(%d/4)",
                                   modes[m].hint, modes[m].mode, (int) (biases[b] * 4.0f));
                    emit(t, &c);
                }
}

/* Each level of a mip map placed in texture memory each way (TDG_PLACE_*) but one download: 8- and 16-bit texels,
   wide, square and tall levels, mip maps that start in each base range, and a unit that holds all the levels or
   only the even or the odd ones (a split mip map, laid out with the other half's levels left out). */
static void
suite_texmem(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const struct {
        int         v;
        const char *n, *calls;
    } places[] = {
        { TDG_PLACE_BANDS, "bands", "grTexDownloadMipMapLevelPartial" },
        { TDG_PLACE_MULTIBASE, "multibase", "grTexMultibase grTexMultibaseAddress grTexDownloadMipMapLevel" },
        { TDG_PLACE_TOP, "top", "grTexMaxAddress grTexTextureMemRequired grTexDownloadMipMap" },
    };
    static const named fmts[]    = { { GR_TEXFMT_INTENSITY_8, "i8" }, { GR_TEXFMT_RGB_565, "rgb565" } };
    static const named aspects[] = { { GR_ASPECT_8x1, "8x1" }, { GR_ASPECT_1x1, "1x1" }, { GR_ASPECT_1x4, "1x4" } };
    static const int   larges[]  = { GR_LOD_256, GR_LOD_128, GR_LOD_64, GR_LOD_32, GR_LOD_8 };
    static const named halves[]  = { { GR_MIPMAPLEVELMASK_BOTH, "" },
                                     { GR_MIPMAPLEVELMASK_EVEN, "-even" },
                                     { GR_MIPMAPLEVELMASK_ODD, "-odd" } };
    int                p, f, a, l, h, level;

    for (p = 0; p < N(places); p++)
        for (f = 0; f < N(fmts); f++)
            for (a = 0; a < N(aspects); a++)
                for (l = 0; l < N(larges); l++)
                    for (h = 0; h < N(halves); h++)
                        for (level = larges[l]; level <= GR_LOD_1; level++) {
                            tdg_case c = *base;
                            tdg_tmu *u = &c.st.tmu[0];
                            /* one level per pixel: the cell's quad, smaller for the smallest levels so s stays in
                               range */
                            const int   shrink = level > GR_LOD_4 ? level - GR_LOD_4 : 0;
                            const float px     = 64.0f / (float) (1 << shrink);

                            /* a split unit at the levels it holds; the next level for one it lacks is the trilinear
                               suite's */
                            if (!((halves[h].v >> (level & 1)) & 1))
                                continue;
                            texture_case(&c, 0, fmts[f].v, TDG_TEX_NOISE);
                            u->placement = places[p].v;
                            u->aspect    = aspects[a].v;
                            u->large_lod = larges[l];
                            u->small_lod = GR_LOD_1;
                            u->mipmap    = GR_MIPMAP_NEAREST;
                            u->levels    = halves[h].v;
                            textured_quad(&c, level, 0.0f, 0.0f, px, px, 0.0f, 0.0f, px * (float) (1 << level),
                                          px * (float) (1 << level));
                            tdg_case_id(&c, "texmem-%s-%s-%s-lod%d-level%d%s", places[p].n, fmts[f].n, aspects[a].n,
                                        larges[l], level, halves[h].n);
                            tdg_case_calls(&c, "%s", places[p].calls);
                            emit(t, &c);
                        }
}

/* Partial palette downloads over a whole one: single entries, odd and even ends, runs, the last entry, all. On unit
   1 too, seen through unit 0, which holds the whole first palette: each unit keeps its own. */
static void
suite_texpal(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const named fmts[]      = { { GR_TEXFMT_P_8, "p8" }, { GR_TEXFMT_AP_88, "ap88" } };
    static const int   ranges[][2] = { { 0, 0 }, { 1, 1 }, { 0, 1 }, { 1, 6 }, { 7, 8 }, { 100, 199 }, { 254, 255 },
                                       { 255, 255 }, { 0, 255 } };
    int                unit, own, f, r, filt, i;

    /* unit 1's patch under a paletted unit 0, whose palette Glide sends after it, and under an RGB unit 0 */
    for (unit = 0; unit < 2; unit++)
        for (own = 0; own <= unit; own++)
            for (f = 0; f < N(fmts); f++)
                for (r = 0; r < N(ranges); r++)
                    for (filt = 0; filt < 2; filt++) {
                        tdg_case c = *base;
                        tdg_tmu *u = &c.st.tmu[unit];

                        texture_case(&c, 0, own ? GR_TEXFMT_RGB_565 : fmts[f].v, TDG_TEX_INDEX);
                        if (unit) {
                            c.tmus = 2;
                            texture_case(&c, 1, fmts[f].v, TDG_TEX_INDEX);
                            c.st.tmu[0].rgb.func   = GR_COMBINE_FUNCTION_SCALE_OTHER;
                            c.st.tmu[0].rgb.factor = GR_COMBINE_FACTOR_ONE;
                            c.st.tmu[0].alpha      = c.st.tmu[0].rgb;
                        }
                        /* one 16x16 level over the quad, a texel to 4x4 pixels: every index in the cell */
                        for (i = 0; i < 2; i++)
                            c.st.tmu[i].large_lod = c.st.tmu[i].small_lod = GR_LOD_16;
                        u->pal_from   = ranges[r][0];
                        u->pal_to     = ranges[r][1];
                        u->min_filter = u->mag_filter = filt;
                        tdg_case_id(&c, "texpal%d-%s-%d-%d-%s%s", unit, fmts[f].n, ranges[r][0], ranges[r][1],
                                    filt ? "bilinear" : "point", own ? "-own" : "");
                        tdg_case_calls(&c, "grTexDownloadTablePartial(%d,palette,%d,%d)", unit, ranges[r][0],
                                       ranges[r][1]);
                        emit(t, &c);
                    }
}

/* Trilinear across two units (Glide 2.2 guide, examples 9.3 and 10.5): the even levels on one unit, the odd on the
   other, unit 0 blending towards unit 1 by the LOD fraction, at whole and fractional LODs over every level. The
   texture sits a third of a sixteenth of the case's level off the pixel grid: at a whole LOD every sample would
   otherwise land on a step of the bilinear weights, where the iterators' last bit, not the blend, decides. */
static void
suite_trilinear(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const named orders[]   = { { GR_MIPMAPLEVELMASK_EVEN, "even0" }, { GR_MIPMAPLEVELMASK_ODD, "odd0" } };
    static const named patterns[] = { { TDG_TEX_LEVELS, "levels" }, { TDG_TEX_NOISE, "noise" } };
    int                o, pat, filt, lod, quarter, i, dither;

    /* with the LOD dither asked for as well, which Voodoo Graphics' Glide keeps under trilinear and the others drop */
    for (dither = 0; dither < 2; dither++)
        for (o = 0; o < N(orders); o++)
            for (pat = 0; pat < N(patterns); pat++)
                for (filt = 0; filt < 2; filt++)
                    for (lod = GR_LOD_256; lod < GR_LOD_1; lod++)
                        for (quarter = 0; quarter < 4; quarter++) {
                            tdg_case    c  = *base;
                            const float at = (float) lod + 0.25f * (float) quarter;
                            /* the LOD at per pixel: the cell's quad, smaller from LOD 6 on so s stays in range */
                            const float px = at > (float) GR_LOD_4 ? 64.0f / (float) pow(2.0, at - (float) GR_LOD_4) : 64.0f;
                            const float st = px * (float) pow(2.0, at);

                            c.tmus = 2;
                            for (i = 0; i < 2; i++) {
                                tdg_tmu *u = &c.st.tmu[i];

                                texture_case(&c, i, GR_TEXFMT_RGB_565, patterns[pat].v);
                                u->large_lod  = GR_LOD_256;
                                u->small_lod  = GR_LOD_1;
                                u->mipmap     = dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST;
                                u->lod_blend  = 1;
                                u->min_filter = u->mag_filter = filt;
                                u->levels                     = i ? GR_MIPMAPLEVELMASK_BOTH ^ orders[o].v : orders[o].v;
                            }
                            c.st.tmu[0].rgb.func   = GR_COMBINE_FUNCTION_BLEND;
                            c.st.tmu[0].rgb.factor = orders[o].v == GR_MIPMAPLEVELMASK_EVEN
                                ? GR_COMBINE_FACTOR_LOD_FRACTION
                                : GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION;
                            c.st.tmu[0].alpha      = c.st.tmu[0].rgb;
                            c.st.mip_dither_hint   = dither;
                            textured_quad(&c, lod, 0.0f, 0.0f, px, px, 0.0f, 0.0f, st, st);
                            tdg_case_id(&c, "trilinear-%s-%s-%s-lod%d.%d%s", orders[o].n, patterns[pat].n,
                                        filt ? "bilinear" : "point", lod, 25 * quarter, dither ? "-dither" : "");
                            tdg_case_calls(&c, "grTexSource(%s) grTexMipMapMode(lodBlend) grTexCombine(blend, %s)",
                                           orders[o].n, orders[o].v == GR_MIPMAPLEVELMASK_EVEN ? "lodfrac" : "1-lodfrac");
                            emit(t, &c);
                        }
}

/* grTexCombine on unit 0, its other input zero or, with two units, unit 1's texture. */
static void
suite_texcomb(tdg *t, tdg_emit emit, const tdg_case *base)
{
    int two, f, x, inv;

    for (two = 0; two < 2; two++)
        for (f = 0; f < N(funcs); f++)
            for (x = 0; x < N(factors); x++)
                for (inv = 0; inv < 2; inv++) {
                    tdg_case c = *base;

                    texture_case(&c, 0, GR_TEXFMT_ARGB_4444, TDG_TEX_CHECKER);
                    if (two) {
                        c.tmus           = 2;
                        c.st.tmu[1].on   = 1;
                        c.st.tmu[1].format = GR_TEXFMT_ARGB_1555;
                        c.st.tmu[1].pattern = TDG_TEX_NOISE;
                    }
                    c.st.tmu[0].rgb.func     = funcs[f].v;
                    c.st.tmu[0].rgb.factor   = factors[x].v;
                    c.st.tmu[0].rgb.invert   = inv;
                    c.st.tmu[0].alpha.func   = funcs[f].v;
                    c.st.tmu[0].alpha.factor = factors[x].v;
                    c.st.tmu[0].alpha.invert = inv;
                    tdg_case_id(&c, "texcomb%d-%s-%s%s", two + 1, funcs[f].n, factors[x].n, inv ? "-inv" : "");
                    tdg_case_calls(&c, "grTexCombine(0,%d,%d,%d,%d,%d,%d)", funcs[f].v, factors[x].v, funcs[f].v,
                                   factors[x].v, inv, inv);
                    emit(t, &c);
                }
}

/* Each unit's own W and S, T (grHints(GR_HINT_STWHINT)) across the quad, each unit's differing from the vertex's: unit
   0 alone; unit 1's colour through unit 0, which its alpha keeps active; and unit 1's through an idle unit 0, whose
   S and T Glide then does not send. With W buffering the depth keeps the vertex's W. */
static void
suite_stw(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const named hints[] = {
        { 0, "none" },
        { GR_STWHINT_W_DIFF_TMU0, "w0" },
        { GR_STWHINT_ST_DIFF_TMU1, "st1" },
        { GR_STWHINT_W_DIFF_TMU1, "w1" },
        { GR_STWHINT_ST_DIFF_TMU1 | GR_STWHINT_W_DIFF_TMU1, "st1w1" },
        { GR_STWHINT_W_DIFF_TMU0 | GR_STWHINT_ST_DIFF_TMU1 | GR_STWHINT_W_DIFF_TMU1, "all" },
    };
    static const char *const views[] = { "unit0", "unit1", "idle0" };
    int                      h, view, wbuf;

    for (view = 0; view < N(views); view++)
        for (h = 0; h < N(hints); h++)
            for (wbuf = 0; wbuf < 2; wbuf++) {
                tdg_case c = *base;
                tdg_tmu *u0 = &c.st.tmu[0];

                texture_case(&c, 0, GR_TEXFMT_ARGB_4444, TDG_TEX_NOISE);
                if (view) {
                    c.tmus              = 2;
                    c.st.tmu[1].on      = 1;
                    c.st.tmu[1].format  = GR_TEXFMT_ARGB_1555;
                    c.st.tmu[1].pattern = TDG_TEX_NOISE;
                    u0->rgb.func        = GR_COMBINE_FUNCTION_SCALE_OTHER;
                    u0->rgb.factor      = GR_COMBINE_FACTOR_ONE;
                    u0->alpha           = u0->rgb;
                    if (view == 1)
                        u0->alpha.func = GR_COMBINE_FUNCTION_LOCAL;
                }
                CORNERS(&c, unit[0].w, 0.0f, 0.5f, -0.25f, 1.0f);
                CORNERS(&c, unit[1].w, -0.5f, 0.25f, 0.75f, 0.0f);
                CORNERS(&c, unit[1].s, 32.0f, -16.0f, 8.0f, 0.0f);
                CORNERS(&c, unit[1].t, -8.0f, 24.0f, 0.0f, 16.0f);
                CORNERS(&c, oow, 1.0f, 0.75f, 0.5f, 0.875f);
                if (wbuf) {
                    c.st.depth_mode = GR_DEPTHBUFFER_WBUFFER;
                    c.st.depth_func = GR_CMP_ALWAYS;
                    c.st.depth_mask = 1;
                    c.st.alpha_mask = 0;
                }
                c.st.stw_hint = hints[h].v;
                tdg_case_id(&c, "stw-%s-%s%s", views[view], hints[h].n, wbuf ? "-wbuf" : "");
                tdg_case_calls(&c, "grHints(STWHINT,0x%x)%s", hints[h].v, wbuf ? " grDepthBufferMode(WBUFFER)" : "");
                emit(t, &c);
            }
}

/* Detail textures: unit 0 blends towards unit 1 by the detail factor. Under an LOD bias too, which the factor's LOD
   is taken before (grTexDetailControl). */
static void
suite_detail(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const int   biases[]     = { -4, 0, 3, 7 };
    static const float maxes[]      = { 0.0f, 0.5f, 1.0f };
    static const float lod_biases[] = { 0.0f, 1.5f };
    int                b, sc, mx, lb;

    for (b = 0; b < N(biases); b++)
        for (sc = 0; sc < 8; sc += 3)
            for (mx = 0; mx < N(maxes); mx++)
                for (lb = 0; lb < N(lod_biases); lb++) {
                    tdg_case c = *base;

                    texture_case(&c, 0, GR_TEXFMT_RGB_565, TDG_TEX_CHECKER);
                    c.tmus                     = 2;
                    c.st.tmu[1].on             = 1;
                    c.st.tmu[1].format         = GR_TEXFMT_RGB_565;
                    c.st.tmu[1].pattern        = TDG_TEX_NOISE;
                    c.st.tmu[0].rgb.func       = GR_COMBINE_FUNCTION_BLEND;
                    c.st.tmu[0].rgb.factor     = GR_COMBINE_FACTOR_DETAIL_FACTOR;
                    c.st.tmu[0].detail_bias    = biases[b];
                    c.st.tmu[0].detail_scale   = sc;
                    c.st.tmu[0].detail_max     = maxes[mx];
                    c.st.tmu[0].lod_bias       = lod_biases[lb];
                    tdg_case_id(&c, "detail-bias%d-scale%d-max%d%s", biases[b], sc, (int) (maxes[mx] * 100.0f),
                                lb ? "-lodbias" : "");
                    tdg_case_calls(&c,
                                   "grTexDetailControl(0,%d,%d,%d/100) grTexCombine(0,BLEND,DETAIL) "
                                   "grTexLodBiasValue(%d/4)",
                                   biases[b], sc, (int) (maxes[mx] * 100.0f), (int) (lod_biases[lb] * 4.0f));
                    emit(t, &c);
                }
}

/* ---- linear frame buffer writes ---- */

static const named lfb_formats[] = {
    { GR_LFBWRITEMODE_565, "565" },        { GR_LFBWRITEMODE_555, "555" },        { GR_LFBWRITEMODE_1555, "1555" },
    { GR_LFBWRITEMODE_888, "888" },        { GR_LFBWRITEMODE_8888, "8888" },      { GR_LFBWRITEMODE_565_DEPTH, "565z" },
    { GR_LFBWRITEMODE_555_DEPTH, "555z" }, { GR_LFBWRITEMODE_1555_DEPTH, "1555z" }, { GR_LFBWRITEMODE_ZA16, "za16" },
};

static const named lfb_lanes[] = { { GR_COLORFORMAT_ARGB, "argb" }, { GR_COLORFORMAT_ABGR, "abgr" },
                                   { GR_COLORFORMAT_RGBA, "rgba" }, { GR_COLORFORMAT_BGRA, "bgra" } };

/* How the CPU writes: a 2-byte pixel alone or two to a 32-bit word; 32-bit words with their bytes swizzled, their
   halves swapped or both. */
enum { PACK_NARROW, PACK_WIDE, PACK_SWAP, PACK_SWIZZLE, PACK_BOTH };
static const named lfb_packings[] = { { PACK_NARROW, "narrow" }, { PACK_WIDE, "wide" }, { PACK_SWAP, "swap" },
                                      { PACK_SWIZZLE, "swizzle" }, { PACK_BOTH, "both" } };

static void
lfb(tdg_case *c, int format, u32 seed)
{
    tdg_lfb *l = &c->pr.lfb;

    c->sc.kind = TDG_SCENE_STRIPES;
    c->pr.kind = TDG_PRIM_LFB;
    memset(l, 0, sizeof(*l));
    l->format = format;
    l->lanes  = GR_COLORFORMAT_ARGB;
    l->origin = GR_ORIGIN_UPPER_LEFT;
    l->wide   = 1;
    l->alpha  = 0xa5;
    l->depth  = 0x6789;
    l->x0 = 4, l->y0 = 3, l->x1 = 60, l->y1 = 61;
    l->seed = seed;
}

static void
packing(tdg_lfb *l, int pack)
{
    l->wide    = pack != PACK_NARROW;
    l->swap    = pack == PACK_SWAP || pack == PACK_BOTH;
    l->swizzle = pack == PACK_SWIZZLE || pack == PACK_BOTH;
}

/* What the pipeline does to a write, each a stage or a rule a bypassing write ignores (5.20): the Y origin, where
   alpha and depth land, clipping, the write masks, dithering and every per-pixel test and effect. */
static void
stage_lower(tdg_case *c)
{
    c->pr.lfb.origin = c->st.origin = GR_ORIGIN_LOWER_LEFT;
}

static void
stage_planes(tdg_case *c)
{
    alpha_planes(c);
}

static void
stage_z(tdg_case *c)
{
    aux_kind(c, AUX_Z);
    c->st.depth_mask = 1;
}

static void
stage_w(tdg_case *c)
{
    stage_z(c);
    c->st.depth_mode = GR_DEPTHBUFFER_WBUFFER;
}

static void
stage_zbias(tdg_case *c)
{
    stage_z(c);
    c->st.depth_mode = GR_DEPTHBUFFER_ZBUFFER_COMPARE_TO_BIAS;
    c->st.depth_bias = 0x1111; /* the lock's constant depth replaces it */
}

static void
stage_clip(tdg_case *c)
{
    static const int win[4] = { 16, 12, 44, 40 };

    memcpy(c->st.clip, win, sizeof(win));
}

static void
stage_masks(tdg_case *c)
{
    stage_z(c);
    c->st.depth_func = GR_CMP_ALWAYS;
    c->st.rgb_mask   = 0;
    c->st.depth_mask = 0;
}

static void
stage_dither(tdg_case *c)
{
    c->st.dither = GR_DITHER_4x4;
    c->checks |= TDG_CHECK_MEAN;
}

static void
stage_atest(tdg_case *c)
{
    c->st.alpha_func = GR_CMP_GREATER;
    c->st.alpha_ref  = 0x80;
    c->pr.lfb.kinds  = 7;
}

static void
stage_blend(tdg_case *c)
{
    alpha_planes(c);
    c->st.blend_src  = GR_BLEND_SRC_ALPHA;
    c->st.blend_dst  = GR_BLEND_ONE_MINUS_SRC_ALPHA;
    c->st.blend_asrc = GR_BLEND_ONE;
    c->st.blend_adst = GR_BLEND_ZERO;
}

static void
stage_fog(tdg_case *c)
{
    c->st.fog_mode = GR_FOG_WITH_ITERATED_ALPHA;
}

static void
stage_fogw(tdg_case *c)
{
    c->st.fog_mode  = GR_FOG_WITH_TABLE;
    c->st.fog_table = 0;
}

static void
stage_chroma(tdg_case *c)
{
    tdg_lfb *l = &c->pr.lfb;

    /* the key tests the colour combine's other input: the iterated colour, the write's */
    l->kinds         = 5;
    c->st.cc.func    = GR_COMBINE_FUNCTION_SCALE_OTHER;
    c->st.cc.factor  = GR_COMBINE_FACTOR_ONE;
    c->st.cc.other   = GR_COMBINE_OTHER_ITERATED;
    c->st.chroma     = 1;
    c->st.chroma_key = tdg_lfb_decode(l, tdg_lfb_color(l, 0, 0)) & 0xffffffUL;
}

/* The write as the iterated colour and alpha, scaled by the constant ones; the other input is the iterated one, which
   every reading of the LFB write's combine agrees on. */
static void
stage_cc(tdg_case *c)
{
    c->st.cc.func   = GR_COMBINE_FUNCTION_SCALE_OTHER;
    c->st.cc.factor = GR_COMBINE_FACTOR_LOCAL;
    c->st.cc.local  = GR_COMBINE_LOCAL_CONSTANT;
    c->st.cc.other  = GR_COMBINE_OTHER_ITERATED;
    c->st.ac.func   = GR_COMBINE_FUNCTION_SCALE_OTHER;
    c->st.ac.factor = GR_COMBINE_FACTOR_LOCAL_ALPHA;
    c->st.ac.local  = GR_COMBINE_LOCAL_CONSTANT;
    c->st.ac.other  = GR_COMBINE_OTHER_ITERATED;
    alpha_planes(c);
}

typedef struct lfb_stage {
    const char *name;
    void (*set)(tdg_case *c);
} lfb_stage;

static const lfb_stage lfb_stages[] = {
    { "plain", 0 },          { "lower", stage_lower }, { "planes", stage_planes }, { "z", stage_z },
    { "w", stage_w },        { "zbias", stage_zbias }, { "clip", stage_clip },     { "masks", stage_masks },
    { "dither", stage_dither }, { "atest", stage_atest }, { "blend", stage_blend }, { "fog", stage_fog },
    { "fogw", stage_fogw },  { "chroma", stage_chroma }, { "cc", stage_cc },
};

static void
suite_lfb(tdg *t, tdg_emit emit, const tdg_case *base)
{
    u32 seed = 1;
    int f, ln, pk, st, pipe;

    /* Every layout, bypassing the pipeline: format, lanes and packing. */
    for (f = 0; f < N(lfb_formats); f++)
        for (ln = 0; ln < N(lfb_lanes); ln++)
            for (pk = 0; pk < N(lfb_packings); pk++) {
                const int format = lfb_formats[f].v;
                tdg_case  c      = *base;

                if (!tdg_lfb_color_bits(format) && ln)
                    continue; /* depth alone has no lanes */
                if (pk == PACK_NARROW && tdg_lfb_pixel_bytes(format) == 4)
                    continue;
                lfb(&c, format, seed++);
                c.pr.lfb.lanes = lfb_lanes[ln].v;
                packing(&c.pr.lfb, lfb_packings[pk].v);
                tdg_case_id(&c, "lfb-%s-%s-%s", lfb_formats[f].n, lfb_lanes[ln].n, lfb_packings[pk].n);
                tdg_case_calls(&c, "grLfbLock(WRITE,%d,pipeline=0) grLfbWriteColorFormat(%d) "
                               "grLfbWriteColorSwizzle(%d,%d)", format, c.pr.lfb.lanes, c.pr.lfb.swizzle,
                               c.pr.lfb.swap);
                emit(t, &c);
            }
    /* Every stage, through the pipeline and bypassing it; Glide takes depth-only writes around it. */
    for (pipe = 0; pipe < 2; pipe++)
        for (f = 0; f < N(lfb_formats); f++)
            for (st = 0; st < N(lfb_stages); st++) {
                const int format = lfb_formats[f].v;
                tdg_case  c      = *base;

                if (pipe && !tdg_lfb_color_bits(format))
                    continue;
                lfb(&c, format, seed++);
                c.pr.lfb.pipeline = pipe;
                if (lfb_stages[st].set)
                    lfb_stages[st].set(&c);
                tdg_case_id(&c, "lfb-%s-%s-%s", lfb_formats[f].n, pipe ? "pipe" : "bypass", lfb_stages[st].name);
                tdg_case_calls(&c, "grLfbLock(WRITE,%d,pipeline=%d) grLfbConstantAlpha grLfbConstantDepth", format,
                               pipe);
                emit(t, &c);
            }
    /* The lanes through the pipeline. */
    for (f = 0; f < N(lfb_formats); f++)
        for (ln = 1; ln < N(lfb_lanes); ln++) {
            const int format = lfb_formats[f].v;
            tdg_case  c      = *base;

            if (!tdg_lfb_color_bits(format))
                continue;
            lfb(&c, format, seed++);
            c.pr.lfb.pipeline = 1;
            c.pr.lfb.lanes    = lfb_lanes[ln].v;
            tdg_case_id(&c, "lfb-%s-pipe-%s", lfb_formats[f].n, lfb_lanes[ln].n);
            tdg_case_calls(&c, "grLfbLock(WRITE,%d,pipeline=1) grLfbWriteColorFormat(%d)", format, c.pr.lfb.lanes);
            emit(t, &c);
        }
}

/* The cell read back through grLfbLock, 16 or 32 bits at a time and with the lower left origin, from either colour
   buffer and the depth or the alpha planes. */
static void
suite_lfbread(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const named reads[]   = { { TDG_READ_LOCK16, "lock16" }, { TDG_READ_LOCK32, "lock32" },
                                     { TDG_READ_LOCK_LOWER, "locklower" } };
    static const named buffers[] = { { GR_BUFFER_BACKBUFFER, "back" }, { GR_BUFFER_FRONTBUFFER, "front" } };
    int                rd, buf, aux;

    for (rd = 0; rd < N(reads); rd++)
        for (buf = 0; buf < N(buffers); buf++)
            for (aux = AUX_PLANES; aux <= AUX_Z; aux++) {
                tdg_case c = *base;

                c.sc.kind = TDG_SCENE_STRIPES;
                aux_kind(&c, aux_kinds[aux].v);
                quad(&c, 2.0f, 3.0f, 61.0f, 59.0f, 0, 0, 0, 0);
                CORNERS(&c, r, 255.0f, 0.0f, 0.0f, 255.0f);
                CORNERS(&c, b, 0.0f, 0.0f, 255.0f, 255.0f);
                CORNERS(&c, a, 40.0f, 90.0f, 140.0f, 240.0f);
                CORNERS(&c, z, 1000.0f, 9000.0f, 30000.0f, 60000.0f);
                c.st.depth_func = GR_CMP_ALWAYS;
                c.st.depth_mask = 1;
                c.st.buffer     = buffers[buf].v;
                c.read          = reads[rd].v;
                tdg_case_id(&c, "lfbread-%s-%s-%s", reads[rd].n, buffers[buf].n, aux_kinds[aux].n);
                tdg_case_calls(&c, "grLfbLock(READ_ONLY,%d,origin=%d)", buffers[buf].v,
                               reads[rd].v == TDG_READ_LOCK_LOWER);
                emit(t, &c);
            }
}

/* The colour buffer drawn, written and read, front or back, the scene put there by none, one or two swaps. */
static void
suite_buffers(tdg *t, tdg_emit emit, const tdg_case *base)
{
    static const named buffers[] = { { GR_BUFFER_BACKBUFFER, "back" }, { GR_BUFFER_FRONTBUFFER, "front" } };
    static const char *const prims[] = { "gouraud", "clear", "lfb", "lfbpipe" };
    int                      b, swaps, k;

    for (b = 0; b < N(buffers); b++)
        for (swaps = 0; swaps < 3; swaps++)
            for (k = 0; k < N(prims); k++) {
                tdg_case c = *base;

                c.sc.kind = TDG_SCENE_STRIPES;
                if (k == 0) {
                    quad(&c, 2.0f, 3.0f, 61.0f, 59.0f, 0, 0, 0, 0);
                    CORNERS(&c, r, 255.0f, 0.0f, 0.0f, 255.0f);
                    CORNERS(&c, g, 0.0f, 0.0f, 255.0f, 255.0f);
                } else if (k == 1) {
                    c.pr.kind        = TDG_PRIM_CLEAR;
                    c.pr.clear_color = TDG_ARGB(0, 199, 9, 99);
                    c.st.clip[0] = 4, c.st.clip[1] = 6, c.st.clip[2] = 30, c.st.clip[3] = 20;
                } else {
                    lfb(&c, GR_LFBWRITEMODE_565, 0x3100UL + (u32) (b * 3 + swaps));
                    c.pr.lfb.pipeline = k == 3;
                }
                c.st.buffer = buffers[b].v;
                c.sc.swaps  = swaps;
                tdg_case_id(&c, "buffers-%s-swap%d-%s", buffers[b].n, swaps, prims[k]);
                tdg_case_calls(&c, "grRenderBuffer(%d) grBufferSwap(0)x%d", buffers[b].v, swaps);
                emit(t, &c);
            }
}

const tdg_suite tdg_suites[] = {
    { "clear", "grBufferClear under every mask", suite_clear },
    { "clip", "grClipWindow on triangles and clears", suite_clip },
    { "prim", "triangles, culling, Gouraud, fans, planar polygons, lines, points, antialiasing", suite_prim },
    { "origin", "grSstOrigin lower left", suite_origin },
    { "buffers", "front and back buffers: drawn, written through the LFB and read, across swaps", suite_buffers },
    { "lfbread", "grLfbLock reads: 16 and 32 bits, the lower left origin, each buffer", suite_lfbread },
    { "cc", "grColorCombine: every function, factor, local and other", suite_cc },
    { "ac", "grAlphaCombine: every function, factor, local and other, through the alpha planes", suite_ac },
    { "itrgb", "grAlphaControlsITRGBLighting", suite_itrgb },
    { "atest", "grAlphaTestFunction and reference", suite_atest },
    { "chroma", "grChromakeyMode on each colour source", suite_chroma },
    { "depth", "grDepthBufferMode, function, mask and bias", suite_depth },
    { "fog", "grFogMode and grFogTable across W", suite_fog },
    { "blend", "grAlphaBlendFunction: every source and destination factor, colour and alpha", suite_blend },
    { "mask", "grColorMask and grDepthMask", suite_mask },
    { "dither", "grDitherMode", suite_dither },
    { "texfmt", "every texture format, point and bilinear, NCC tables and the palette", suite_texfmt },
    { "texaddr", "clamping, wrapping and every aspect ratio", suite_texaddr },
    { "mip", "mip mapping, LOD bias and LOD dither", suite_mip },
    { "texmem", "texture memory: partial downloads, multibase addressing and split mip maps", suite_texmem },
    { "trilinear", "trilinear across two units: split mip maps and the LOD fraction blend", suite_trilinear },
    { "stw", "each unit's own W and S, T: grHints(GR_HINT_STWHINT) and the units Glide counts active", suite_stw },
    { "texpal", "partial palette downloads", suite_texpal },
    { "texcomb", "grTexCombine on one and two units", suite_texcomb },
    { "detail", "grTexDetailControl", suite_detail },
    { "lfb", "grLfbLock writes: every format, lane order and packing, through the pipeline and around it", suite_lfb },
    { 0, 0, 0 }
};
