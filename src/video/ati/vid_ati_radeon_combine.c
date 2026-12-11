/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the pixel pipe's blend stages on
 *          gfx3d, for the draw state vid_ati_radeon_gfx3d.c builds.
 *
 *          Stage n runs with PP_CNTL's TEX_BLEND_n: A * B + C (ADD),
 *          A * B - C (SUBTRACT), A * B + C - 1/2 (ADDSIGNED), A * (1 - C)
 *          + B * C (BLEND) or (A - 1/2) . (B - 1/2) over R, G and B
 *          (DOT3), each argument complemented by COMP_ARG, scaled by
 *          SCALE [1]. DOT3 puts its sum in the stage's alpha too, but
 *          with TXABLEND's DOT_ALPHA_DONT_REPLICATE [1].
 *          CURRENT is the stage before's output, the diffuse colour in
 *          the first; TFACTOR the stage's own. PP_CNTL's SPECULAR adds
 *          the specular colour after them.
 *
 *          Stages that gfx3d's combine units can take run on them, which
 *          the span compiler draws: each stage in turn on a unit, the
 *          texture stages from the last up, then the colour unit, each
 *          reading the unit before's output; a stage that reads a
 *          texture on the texture stage of that texture, the textures
 *          reordered so, and a stage reading two, but not CURRENT, after
 *          a unit passing the second's texel on; TFACTOR the combine
 *          constant that holds the stage's, two of them. ADD and
 *          ADDSIGNED are a * c + d, BLEND (b - a) * c + a. The others,
 *          those with SUBTRACT or DOT3, a specular argument, a texture
 *          two units read, more units than gfx3d has and TFACTORs of
 *          three values, become register combiner stages writing
 *          SPARE0, each with its TFACTOR as its constant, the final stage
 *          passing it on, which only the interpreter draws. The textures
 *          they read take the first slots, in their units' order. A DOT3
 *          sum in alpha is SPARE0's blue, which the alphas after it read;
 *          a colour reading that alpha reads the alpha stage's own, as
 *          gfx3d's colour inputs read no blue.
 *
 *          TXCBLEND's and TXABLEND's T0_EQ_TCUR to T2_EQ_TCUR [26:24]
 *          put the stage's colour or alpha in Tn as well as on [2]:
 *          ATI's XP Direct3D driver sets one for D3DTA_TEMP and reads
 *          TEMP as that Tn after it, CURRENT as what it saved before
 *          [3]. Such stages run on the register combiners, the output
 *          in a register no value read later holds, CURRENT and those
 *          Tn reading it after. T3_EQ_TCUR [27] is not modelled.
 *
 *          A Tn of no texture reads zero, but the bump map's, which reads
 *          one: ATI's drivers multiply a luminance map's luminance into
 *          the bumped unit's colour as T2's alpha, which gfx3d has taken
 *          on the bumped texel already (vid_ati_radeon_gfx3d.c).
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h
 *              (PP_TXCBLEND_n, PP_TXABLEND_n) and radeon_texstate.c (the
 *              blend stages' functions).
 *
 *          [2] xf86-video-ati, src/radeon_reg.h (RADEON_T0_EQ_TCUR to
 *              RADEON_T3_EQ_TCUR).
 *
 *          [3] ati3d1ag.dll of ATI's XP driver 6.13.3276, decompiled:
 *              GetColorBlenderOutputReg and GetAlphaBlenderOutputReg.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon_3d.h"

_Static_assert((R3D_UNITS <= GFX3D_RC_STAGES) && (R3D_UNITS <= GFX3D_RC_CONSTANTS), "the register combiners take every blend stage");

/* A stage's operations [1]. */
#define OP_ADD                   0
#define OP_SUBTRACT              1
#define OP_ADDSIGNED             2
#define OP_BLEND                 3
#define OP_DOT3                  4

#define DOT_ALPHA_DONT_REPLICATE 0x00001000u /* TXABLEND: a DOT3 stage's alpha its own, not the sum [1] */
#define EQ_TCUR_SHIFT            24          /* T0_EQ_TCUR to T2_EQ_TCUR [26:24]: the output to Tn too [2] */
#define EQ_TCUR_MASK             (((1u << R3D_UNITS) - 1) << EQ_TCUR_SHIFT)

/* What an argument reads [1]. Colour codes: 0 zero, then a colour and
   an alpha each of current, diffuse, specular, TFACTOR, T0 to T3 from 2;
   alpha codes: 0 zero, 1 current, 2 diffuse, 3 specular, 4 TFACTOR, 5 to
   8 T0 to T3. Codes past T3 read zero. */
enum {
    ARG_ZERO,
    ARG_CURRENT,
    ARG_DIFFUSE,
    ARG_SPECULAR,
    ARG_TFACTOR,
    ARG_T0, /* then T1 to T3 */
    ARG_PAST = ARG_T0 + 4
};

/* A stage's colour half (TXCBLEND) or alpha half (TXABLEND): its
   arguments' codes, each complemented by COMP_ARG, the operation and
   SCALE [22:21], x1, x2 or x4. */
typedef struct half_t {
    unsigned arg[3];
    int      comp[3];
    unsigned op;
    unsigned scale;
} half_t;

static uint32_t
reg(const radeon_t *dev, uint32_t off)
{
    return ati_regs_stored(&dev->regs, off);
}

static half_t
half_of(uint32_t v, int alpha_half)
{
    const unsigned width = alpha_half ? 4 : 5;
    half_t         h;

    for (unsigned i = 0; i < 3; i++) {
        h.arg[i]  = (v >> (i * width)) & ((1u << width) - 1);
        h.comp[i] = !!(v & (1u << (15 + i)));
    }
    h.op    = (v >> 18) & 7;
    h.scale = MIN((v >> 21) & 3, 2);
    return h;
}

/* What argument code reads, and in a colour half whether its alpha on
   every channel. */
static unsigned
arg_source(unsigned code, int alpha_half, int *alpha)
{
    const unsigned src = alpha_half ? code : (code >> 1);

    *alpha = alpha_half || (code & 1);
    return (src < ARG_PAST) ? src : ARG_ZERO;
}

/* The blend stages PP_CNTL enables, in order; how many. */
static unsigned
enabled_stages(const radeon_t *dev, unsigned stage[R3D_UNITS])
{
    const uint32_t pp = reg(dev, R3D_PP_CNTL);
    unsigned       n  = 0;

    for (unsigned s = 0; s < R3D_UNITS; s++)
        if (pp & PP_BLEND_ENABLE(s))
            stage[n++] = s;
    return n;
}

/* ------------------------------------------------------------------ */
/* Combine units.                                                      */
/* ------------------------------------------------------------------ */
/* The units the stages run on, in the order they run: the texture
   stages from the last up, then the colour unit. Each reads the texel of
   its texture stage and the output of the unit before it. */
typedef struct chain_t {
    gfx3d_unit_t unit[GFX3D_MAX_TEXTURES + 1];
    int          texel[GFX3D_MAX_TEXTURES + 1]; /* the texture unit whose texel unit i reads, -1 none */
    unsigned     n;
    unsigned     textures; /* the texture stages */
} chain_t;

/* How stage k of the stages reads its arguments on the chain's next
   unit: the texture units whose texel it reads, and whose texel the unit
   before it passes on, -1 none; the constant its TFACTOR is. */
typedef struct unit_reads_t {
    unsigned       k;
    int            color_unit;
    int            texel;
    int            passed;
    gfx3d_source_t factor;
} unit_reads_t;

/* The combiner's constants, COLOR0 and COLOR1, as the stages' TFACTORs
   take them: one a value. */
typedef struct constants_t {
    uint32_t value[2];
    unsigned n;
} constants_t;

/* The texture units a stage's half reads that gfx3d has a texture of, as
   a mask. */
static unsigned
half_reads(const half_t *h, int alpha_half, const int8_t *slot)
{
    unsigned mask = 0;

    for (unsigned i = 0; i < 3; i++) {
        int            alpha;
        const unsigned u = arg_source(h->arg[i], alpha_half, &alpha) - ARG_T0;

        if ((u < R3D_UNITS) && (slot[u] >= 0))
            mask |= 1u << u;
    }
    return mask;
}

/* Whether a stage's colour or alpha half reads src. */
static int
stage_reads(const half_t *rgb, const half_t *alpha, unsigned src)
{
    for (unsigned i = 0; i < 3; i++) {
        int a;

        if ((arg_source(rgb->arg[i], 0, &a) == src) || (arg_source(alpha->arg[i], 1, &a) == src))
            return 1;
    }
    return 0;
}

/* The constant that holds value, the next one for a value none holds; 0
   when both hold others. */
static int
constant_of(constants_t *c, uint32_t value, gfx3d_source_t *source)
{
    unsigned i = 0;

    while ((i < c->n) && (c->value[i] != value))
        i++;
    if (i == 2)
        return 0;
    if (i == c->n)
        c->value[c->n++] = value;
    *source = i ? GFX3D_SOURCE_COLOR1 : GFX3D_SOURCE_COLOR0;
    return 1;
}

/* The output of the unit before the one r reads for: the next texture
   stage's to a texture stage, the texture stages' to the colour unit. */
static gfx3d_source_t
before(const unit_reads_t *r)
{
    return r->color_unit ? GFX3D_SOURCE_TEXTURE : GFX3D_SOURCE_NEXT_STAGE;
}

/* An argument as a combine operand: current the diffuse colour in the
   first stage, then the unit before's output; TFACTOR the constant that
   holds the stage's; texture unit u the unit's own texel or the
   one the unit before passes on, zero for one gfx3d has no texture of
   (slot[u] -1), one for R3D_SLOT_ONE. 0 for an argument the units cannot
   read: specular, or a texture neither. */
static int
operand_of(unsigned code, int alpha_half, int comp, const int8_t *slot, const unit_reads_t *r, gfx3d_operand_t *o)
{
    int            alpha;
    const unsigned src = arg_source(code, alpha_half, &alpha);

    memset(o, 0, sizeof(*o));
    o->alpha      = (uint8_t) alpha;
    o->complement = (uint8_t) comp;
    switch (src) {
        case ARG_ZERO:
            o->source = GFX3D_SOURCE_ZERO;
            return 1;
        case ARG_CURRENT:
            o->source = !r->k ? GFX3D_SOURCE_ITERATED : before(r);
            return 1;
        case ARG_DIFFUSE:
            o->source = GFX3D_SOURCE_ITERATED;
            return 1;
        case ARG_TFACTOR:
            o->source = r->factor;
            return 1;
        case ARG_SPECULAR:
            return 0;
        default:
            {
                const int u = (int) (src - ARG_T0);

                if ((u >= R3D_UNITS) || (slot[u] < 0)) {
                    o->source = GFX3D_SOURCE_ZERO;
                    o->complement ^= (uint8_t) ((u < R3D_UNITS) && (slot[u] == R3D_SLOT_ONE));
                } else if (u == r->texel)
                    o->source = GFX3D_SOURCE_TEXEL;
                else if (u == r->passed)
                    o->source = before(r);
                else
                    return 0;
                return 1;
            }
    }
}

/* A stage's half as a combine; 0 for one the units cannot take. */
static int
combine_of(const half_t *h, int alpha_half, const int8_t *slot, const unit_reads_t *r, gfx3d_combine_t *m)
{
    gfx3d_operand_t arg[3];

    if ((h->op == OP_SUBTRACT) || (h->op == OP_DOT3))
        return 0;
    for (unsigned i = 0; i < 3; i++)
        if (!operand_of(h->arg[i], alpha_half, h->comp[i], slot, r, &arg[i]))
            return 0;
    memset(m, 0, sizeof(*m));
    if (h->op == OP_BLEND) { /* (B - A) * C + A */
        m->a = arg[1];
        m->b = arg[0];
        m->c = arg[2];
        m->d = arg[0];
    } else { /* (A - 0) * B + C, less 1/2 for ADDSIGNED; the codes past DOT3 add */
        m->a          = arg[0];
        m->c          = arg[1];
        m->d          = arg[2];
        m->signed_add = h->op == OP_ADDSIGNED;
    }
    m->scale = h->scale;
    return 1;
}

/* A source as it is: weighed by the complement of zero. */
static gfx3d_combine_t
pass(gfx3d_source_t s)
{
    gfx3d_combine_t m;

    memset(&m, 0, sizeof(m));
    m.a.source     = s;
    m.c.complement = 1;
    return m;
}

/* Appends a unit reading texture unit texel's texel, -1 none, to the
   chain; 0 when it has no unit left that can: a texel only on a texture
   stage, each texture on one. */
static int
append(chain_t *ch, const gfx3d_unit_t *unit, int texel)
{
    if ((ch->n > ch->textures) || ((texel >= 0) && (ch->n == ch->textures)))
        return 0;
    for (unsigned i = 0; i < ch->n; i++)
        if ((texel >= 0) && (ch->texel[i] == texel))
            return 0;
    ch->unit[ch->n]      = *unit;
    ch->texel[ch->n]     = texel;
    ch->unit[ch->n].flip = GFX3D_FLIP_NEVER;
    ch->n++;
    return 1;
}

/* Stage k on the chain's next unit, its TFACTOR the constant factor: its
   own texel the first texture it reads; a second, unless it reads
   CURRENT past the first stage, passed on by a unit of its own before
   it. 0 when the units cannot take it. */
static int
append_stage(chain_t *ch, const half_t *rgb, const half_t *alpha, unsigned k, gfx3d_source_t factor, const int8_t *slot)
{
    const int    current = (k > 0) && stage_reads(rgb, alpha, ARG_CURRENT);
    unsigned     mask    = half_reads(rgb, 0, slot) | half_reads(alpha, 1, slot);
    unit_reads_t r       = { k, 0, -1, -1, factor };
    gfx3d_unit_t unit;

    for (unsigned u = R3D_UNITS; u-- > 0;)
        if ((mask & (1u << u)) && (mask & ~(1u << u))) { /* the last of two or more */
            if (current || (r.passed >= 0))
                return 0;
            r.passed   = (int) u;
            unit.rgb   = pass(GFX3D_SOURCE_TEXEL);
            unit.alpha = unit.rgb;
            if (!append(ch, &unit, r.passed))
                return 0;
            mask &= ~(1u << u);
        }
    for (unsigned u = 0; u < R3D_UNITS; u++)
        if (mask & (1u << u))
            r.texel = (int) u;
    r.color_unit = ch->n == ch->textures;
    return combine_of(rgb, 0, slot, &r, &unit.rgb) && combine_of(alpha, 1, slot, &r, &unit.alpha) && append(ch, &unit, r.texel);
}

/* Puts texture unit u's texture on slot to[u], the units to[] leaves -1
   on the slots left, in their units' order; slot[] follows. */
static void
move_textures(gfx3d_state_t *st, int8_t *slot, int *to)
{
    gfx3d_texture_t was[GFX3D_MAX_TEXTURES];
    int             taken[GFX3D_MAX_TEXTURES] = { 0 };
    unsigned        next                      = 0;

    for (unsigned u = 0; u < R3D_UNITS; u++)
        if (to[u] >= 0)
            taken[to[u]] = 1;
    for (unsigned u = 0; u < R3D_UNITS; u++)
        if ((slot[u] >= 0) && (to[u] < 0)) {
            while (taken[next])
                next++;
            to[u]       = (int) next;
            taken[next] = 1;
        }
    memcpy(was, st->texture, sizeof(was));
    for (unsigned u = 0; u < R3D_UNITS; u++)
        if (slot[u] >= 0) {
            st->texture[to[u]] = was[slot[u]];
            slot[u]            = (int8_t) to[u];
        }
}

/* The textures in the order the units read them: unit i's texel on
   texture stage textures - 1 - i, the others on the stages left. */
static void
reorder(gfx3d_state_t *st, int8_t *slot, const chain_t *ch)
{
    int to[R3D_UNITS] = { -1, -1, -1 };

    for (unsigned i = 0; i < ch->n; i++)
        if (ch->texel[i] >= 0)
            to[ch->texel[i]] = (int) (st->textures - 1 - i);
    move_textures(st, slot, to);
}

/* The stages on combine units; 0 when one is not for them. */
static int
combine_units(const radeon_t *dev, gfx3d_state_t *st, int8_t *slot)
{
    const unsigned t = st->textures;
    unsigned       stage[R3D_UNITS];
    const unsigned n         = enabled_stages(dev, stage);
    chain_t        ch        = { .textures = t };
    constants_t    constants = {
        { 0, 0 },
        0
    };
    gfx3d_combiner_t *c = &st->combiner;

    for (unsigned k = 0; k < n; k++) {
        const half_t   rgb    = half_of(reg(dev, R3D_PP_TXCBLEND(stage[k])), 0);
        const half_t   alpha  = half_of(reg(dev, R3D_PP_TXABLEND(stage[k])), 1);
        gfx3d_source_t factor = GFX3D_SOURCE_COLOR0;

        if ((reg(dev, R3D_PP_TXCBLEND(stage[k])) | reg(dev, R3D_PP_TXABLEND(stage[k]))) & EQ_TCUR_MASK)
            return 0;
        if (stage_reads(&rgb, &alpha, ARG_TFACTOR) && !constant_of(&constants, reg(dev, R3D_PP_TFACTOR(stage[k])), &factor))
            return 0;
        if (!append_stage(&ch, &rgb, &alpha, k, factor, slot))
            return 0;
    }
    reorder(st, slot, &ch);

    memset(c, 0, sizeof(*c));
    c->product = GFX3D_PRODUCT_ROUND;
    for (unsigned i = 0; i < ch.n; i++) {
        if (i < t)
            c->stage[t - 1 - i] = ch.unit[i];
        else
            c->color = ch.unit[i];
    }
    for (unsigned i = ch.n; i < t; i++) { /* texture stages past the last pass its output on */
        c->stage[t - 1 - i].rgb   = pass(GFX3D_SOURCE_NEXT_STAGE);
        c->stage[t - 1 - i].alpha = pass(GFX3D_SOURCE_NEXT_STAGE);
    }
    if (ch.n <= t) {
        c->color.rgb   = pass(ch.n ? GFX3D_SOURCE_TEXTURE : GFX3D_SOURCE_ITERATED);
        c->color.alpha = c->color.rgb;
    }
    c->color0 = constants.value[0];
    c->color1 = constants.value[1];
    /* fog colour + (colour - fog colour) * fog */
    c->fog.rgb          = pass(GFX3D_SOURCE_COLOR);
    c->fog.rgb.b.source = GFX3D_SOURCE_FOG_COLOR;
    c->fog.rgb.c        = (gfx3d_operand_t) { .source = GFX3D_SOURCE_FOG };
    c->fog.rgb.d.source = GFX3D_SOURCE_FOG_COLOR;
    c->fog.alpha        = pass(GFX3D_SOURCE_COLOR);
    st->combine         = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Register combiners.                                                 */
/* ------------------------------------------------------------------ */
/* The inputs a stage's arithmetic needs besides its arguments. */
static const gfx3d_rc_input_t rc_one       = { GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT }; /* 1 */
static const gfx3d_rc_input_t rc_minus_one = { GFX3D_RC_ZERO, 0, GFX3D_RC_EXPAND_NORMAL };   /* -1 */

/* An argument complemented the other way: 1 - x for x, x for 1 - x. */
static gfx3d_rc_input_t
complement(gfx3d_rc_input_t in)
{
    in.mapping = (in.mapping == GFX3D_RC_UNSIGNED_INVERT) ? GFX3D_RC_UNSIGNED_IDENTITY : GFX3D_RC_UNSIGNED_INVERT;
    return in;
}

/* An argument less one half, as DOT3 reads it: its sum of products is
   SCALE's to scale, not the expanded arguments' four times one [1]. */
static gfx3d_rc_input_t
half_biased(gfx3d_rc_input_t in)
{
    in.mapping = (in.mapping == GFX3D_RC_UNSIGNED_INVERT) ? GFX3D_RC_HALF_BIAS_NEGATE : GFX3D_RC_HALF_BIAS_NORMAL;
    return in;
}

/* What texture slot s and stage k's constant are on the register
   combiners. */
static const uint8_t rc_texture[GFX3D_MAX_TEXTURES] = { GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE1, GFX3D_RC_TEXTURE2 };
static const uint8_t rc_constant[R3D_UNITS]         = { GFX3D_RC_CONSTANT0, GFX3D_RC_CONSTANT1, GFX3D_RC_CONSTANT2 };

/* The textures the stages read on the first slots, in their units'
   order, so the register combiner reads them; the others after. */
static void
rc_reorder(const radeon_t *dev, gfx3d_state_t *st, int8_t *slot)
{
    unsigned stage[R3D_UNITS];
    unsigned mask          = 0;
    int      to[R3D_UNITS] = { -1, -1, -1 };
    int      next          = 0;

    for (unsigned k = 0, n = enabled_stages(dev, stage); k < n; k++) {
        const half_t rgb   = half_of(reg(dev, R3D_PP_TXCBLEND(stage[k])), 0);
        const half_t alpha = half_of(reg(dev, R3D_PP_TXABLEND(stage[k])), 1);

        mask |= half_reads(&rgb, 0, slot) | half_reads(&alpha, 1, slot);
    }
    for (unsigned u = 0; u < R3D_UNITS; u++)
        if (mask & (1u << u))
            to[u] = next++;
    move_textures(st, slot, to);
}

/* Where the values the stages read by name are on the register
   combiners, a colour and an alpha each: CURRENT, the diffuse colour at
   first, then T0 to T2, the gfx3d textures slot[n] or none, zero or for
   R3D_SLOT_ONE one, which no stage's output replaces. A stage's
   colour and alpha each go to a register no name the stage leaves holds,
   CURRENT and the Tn its T0-T2_EQ_TCUR set naming it after. An alpha the
   alphas read after a stage that put its DOT3 sum in alpha is that
   stage's colour's blue (sum). */
enum {
    NAME_CURRENT,
    NAME_T0, /* then T1 and T2 */
    NAMES = NAME_T0 + R3D_UNITS
};

typedef struct places_t {
    uint8_t rgb[NAMES]; /* gfx3d_rc_register_t */
    uint8_t alpha[NAMES];
    uint8_t sum[NAMES]; /* ZERO, or the register whose blue the alphas read */
    uint8_t one[NAMES]; /* ZERO there reads one */
} places_t;

/* The registers a stage's result can go to, the spares first. */
static const uint8_t rc_results[] = { GFX3D_RC_SPARE0, GFX3D_RC_SPARE1, GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE1,
                                      GFX3D_RC_TEXTURE2 };

static void
rc_places(places_t *p, const int8_t *slot)
{
    p->rgb[NAME_CURRENT]   = GFX3D_RC_PRIMARY;
    p->alpha[NAME_CURRENT] = GFX3D_RC_PRIMARY;
    memset(p->one, 0, sizeof(p->one));
    for (unsigned n = 0; n < R3D_UNITS; n++) {
        p->rgb[NAME_T0 + n]   = (slot[n] >= 0) ? rc_texture[slot[n]] : GFX3D_RC_ZERO;
        p->alpha[NAME_T0 + n] = p->rgb[NAME_T0 + n];
        p->one[NAME_T0 + n]   = slot[n] == R3D_SLOT_ONE;
    }
    memset(p->sum, GFX3D_RC_ZERO, sizeof(p->sum));
}

/* The names a stage's TXCBLEND or TXABLEND blend puts its output in. */
static unsigned
results_of(uint32_t blend)
{
    return (1u << NAME_CURRENT) | (((blend & EQ_TCUR_MASK) >> EQ_TCUR_SHIFT) << NAME_T0);
}

/* A register for a colour or alpha half's output that holds nothing of
   the names it leaves: none of their colours, or the blues their alphas
   read, or their alphas. */
static uint8_t
rc_result(const places_t *p, int alpha_half, unsigned results)
{
    for (unsigned r = 0; r < sizeof(rc_results); r++) {
        int held = 0;

        for (unsigned x = 0; x < NAMES; x++)
            if (!(results & (1u << x)))
                held |= alpha_half ? (p->alpha[x] == rc_results[r])
                                   : ((p->rgb[x] == rc_results[r]) || (p->sum[x] == rc_results[r]));
        if (!held)
            return rc_results[r];
    }
    return GFX3D_RC_SPARE0; /* DOT3 sums kept apart from three names' colours: not modelled */
}

/* The names a stage's colour to_rgb and alpha to_alpha write in
   registers rgb and alpha, its alpha the colour's blue with sum. */
static void
rc_place(places_t *p, unsigned to_rgb, unsigned to_alpha, uint8_t rgb, uint8_t alpha, int sum)
{
    for (unsigned x = 0; x < NAMES; x++) {
        if (to_rgb & (1u << x))
            p->rgb[x] = rgb;
        if (to_alpha & (1u << x)) {
            p->alpha[x] = alpha;
            p->sum[x]   = sum ? rgb : GFX3D_RC_ZERO;
        }
    }
}

/* An argument of general stage k as a register combiner input: CURRENT
   and T0 to T2 where they are, an alpha the blue its sum names; TFACTOR
   the stage's constant. */
static gfx3d_rc_input_t
rc_input(unsigned code, int alpha_half, int comp, unsigned k, const places_t *p)
{
    int              alpha;
    const unsigned   src = arg_source(code, alpha_half, &alpha);
    gfx3d_rc_input_t in  = { GFX3D_RC_ZERO, (uint8_t) alpha, comp ? GFX3D_RC_UNSIGNED_INVERT : GFX3D_RC_UNSIGNED_IDENTITY };
    unsigned         x   = NAME_CURRENT;

    switch (src) {
        case ARG_ZERO:
            return in;
        case ARG_DIFFUSE:
            in.reg = GFX3D_RC_PRIMARY;
            return in;
        case ARG_SPECULAR:
            in.reg = GFX3D_RC_SECONDARY;
            return in;
        case ARG_TFACTOR:
            in.reg = rc_constant[k];
            return in;
        case ARG_CURRENT:
            break;
        default:
            if ((src - ARG_T0) >= R3D_UNITS)
                return in;
            x = NAME_T0 + (src - ARG_T0);
            break;
    }
    if (alpha_half && (p->sum[x] != GFX3D_RC_ZERO)) {
        in.reg   = p->sum[x];
        in.alpha = 0;
    } else
        in.reg = alpha ? p->alpha[x] : p->rgb[x];
    return (p->one[x] && (in.reg == GFX3D_RC_ZERO)) ? complement(in) : in;
}

/* A stage's half as general stage k's, writing register to; DOT3 a
   product alone in the alpha half. */
static void
rc_half_of(const half_t *h, int alpha_half, unsigned k, const places_t *p, uint8_t to, gfx3d_rc_half_t *out)
{
    const gfx3d_rc_input_t a = rc_input(h->arg[0], alpha_half, h->comp[0], k, p);
    const gfx3d_rc_input_t b = rc_input(h->arg[1], alpha_half, h->comp[1], k, p);
    const gfx3d_rc_input_t c = rc_input(h->arg[2], alpha_half, h->comp[2], k, p);

    memset(out, 0, sizeof(*out));
    out->a       = a;
    out->b       = b;
    out->c       = c;
    out->d       = rc_one;
    out->sum_out = to;
    out->scale   = (uint8_t) h->scale;
    switch (h->op) {
        case OP_SUBTRACT:
            out->d = rc_minus_one;
            break;
        case OP_ADDSIGNED:
            out->bias = 1;
            break;
        case OP_BLEND:
            out->b = complement(c);
            out->c = b;
            out->d = c;
            break;
        case OP_DOT3:
            out->a      = half_biased(a);
            out->b      = half_biased(b);
            out->ab_dot = !alpha_half;
            break;
        default: /* ADD */
            break;
    }
}

/* The stages as general stages from 0, each with its TFACTOR as its
   constant; the final stage passes CURRENT out, the diffuse colour
   without a stage. */
static void
register_combiners(const radeon_t *dev, gfx3d_state_t *st, const int8_t *slot)
{
    gfx3d_register_combiner_t *rc = &st->register_combiner;
    unsigned                   stage[R3D_UNITS];
    const unsigned             n = enabled_stages(dev, stage);
    places_t                   p;

    rc_places(&p, slot);
    st->register_combine = 1;
    rc->precision        = GFX3D_RC_UNSIGNED;
    for (unsigned k = 0; k < n; k++) {
        const uint32_t txcblend = reg(dev, R3D_PP_TXCBLEND(stage[k]));
        const uint32_t txablend = reg(dev, R3D_PP_TXABLEND(stage[k]));
        const half_t   rgb      = half_of(txcblend, 0);
        const half_t   alpha    = half_of(txablend, 1);
        const uint8_t  to_rgb   = rc_result(&p, 0, results_of(txcblend));
        const uint8_t  to_alpha = rc_result(&p, 1, results_of(txablend));

        rc->constant[k] = reg(dev, R3D_PP_TFACTOR(stage[k]));
        rc_half_of(&rgb, 0, k, &p, to_rgb, &rc->stage[k].rgb);
        rc_half_of(&alpha, 1, k, &p, to_alpha, &rc->stage[k].alpha);
        rc_place(&p, results_of(txcblend), results_of(txablend), to_rgb, to_alpha,
                 (rgb.op == OP_DOT3) && !(txablend & DOT_ALPHA_DONT_REPLICATE));
    }
    rc->stages  = (uint8_t) n;
    rc->final.a = rc_one;
    rc->final.b = rc_input(2 * ARG_CURRENT, 0, 0, 0, &p);
    rc->final.g = rc_input(ARG_CURRENT, 1, 0, 0, &p);
}

void
radeon_gfx3d_combine(const radeon_t *dev, gfx3d_state_t *st, int8_t *slot)
{
    if (!combine_units(dev, st, slot)) {
        rc_reorder(dev, st, slot);
        register_combiners(dev, st, slot);
    }
    st->specular = !!(reg(dev, R3D_PP_CNTL) & PP_SPECULAR);
}
