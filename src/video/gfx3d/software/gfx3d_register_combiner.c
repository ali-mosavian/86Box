/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the register combiner, which makes a
 *          pixel's colour from its inputs through general stages and a
 *          final stage, in integers of 255ths so that every backend
 *          computes the same.
 *
 *          The shaders' version is in shaders/gfx3d_draw.frag.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

/* Red, green, blue and alpha of a register, in 255ths. */
typedef struct value_t {
    int32_t c[4];
} value_t;

/* The products of a half of a stage, ab, cd and their sum, before rounding, in 255ths of 255ths. */
#define RC_AB  0
#define RC_CD  1
#define RC_SUM 2

/* a / 255 rounded to nearest, half up, for a of either sign: floor((a + 127) / 255). */
static inline int32_t
round255(int32_t a)
{
    const int32_t n = a + 127;

    return (n >= 0) ? (n / 255) : -((254 - n) / 255);
}

static value_t
unpack(uint32_t argb)
{
    value_t v;

    v.c[0] = (int32_t) ((argb >> 16) & 0xff);
    v.c[1] = (int32_t) ((argb >> 8) & 0xff);
    v.c[2] = (int32_t) (argb & 0xff);
    v.c[3] = (int32_t) (argb >> 24);
    return v;
}

static int32_t
map(unsigned int mapping, int32_t x)
{
    const int32_t p = (x > 0) ? x : 0;

    switch (mapping) {
        case GFX3D_RC_UNSIGNED_INVERT:
            return 255 - p;
        case GFX3D_RC_EXPAND_NORMAL:
            return 2 * p - 255;
        case GFX3D_RC_EXPAND_NEGATE:
            return 255 - 2 * p;
        case GFX3D_RC_HALF_BIAS_NORMAL:
            return p - 128;
        case GFX3D_RC_HALF_BIAS_NEGATE:
            return 128 - p;
        case GFX3D_RC_SIGNED_IDENTITY:
            return x;
        case GFX3D_RC_SIGNED_NEGATE:
            return -x;
        default:
            return p;
    }
}

/* An input on the channels of a colour (channels 3) or of an alpha (1, into channel 0). */
static void
read_input(const value_t *reg, const gfx3d_rc_input_t *in, unsigned int channels, int32_t out[3])
{
    const value_t *r = &reg[(in->reg < GFX3D_RC_REGISTERS) ? in->reg : GFX3D_RC_ZERO];

    if (channels == 1) {
        out[0] = map(in->mapping, r->c[in->alpha ? 3 : 2]);
        return;
    }
    for (unsigned int i = 0; i < 3; i++)
        out[i] = map(in->mapping, r->c[in->alpha ? 3 : i]);
}

/* The products of two inputs on each channel, or with dot their dot product on every one. */
static void
products(const int32_t x[3], const int32_t y[3], unsigned int channels, int dot, int32_t out[3])
{
    int32_t sum = 0;

    for (unsigned int i = 0; i < channels; i++) {
        out[i] = x[i] * y[i];
        sum += out[i];
    }
    if (dot && (channels == 3))
        out[0] = out[1] = out[2] = sum;
}

static int32_t
scaled(gfx3d_rc_scale_t scale, int32_t x)
{
    switch (scale) {
        case GFX3D_RC_SCALE_TWO:
            return 2 * x;
        case GFX3D_RC_SCALE_FOUR:
            return 4 * x;
        case GFX3D_RC_SCALE_HALF:
            return (x >= 0) ? (x / 2) : -((1 - x) / 2);
        default:
            return x;
    }
}

/* A half of a general stage into out[RC_AB], out[RC_CD] and out[RC_SUM]; channels 3 for the colour, 1 for the
   alpha. */
static void
half(const gfx3d_register_combiner_t *rc, const value_t *reg, const gfx3d_rc_half_t *h, unsigned int channels,
     int32_t out[3][3])
{
    const int32_t low = (rc->precision == GFX3D_RC_UNSIGNED) ? 0 : -255;
    const int32_t sel = reg[GFX3D_RC_SPARE0].c[3];
    const int     cd  = rc->mux_lsb ? (sel & 1) : (sel >= 128);
    int32_t       a[3], b[3], c[3], d[3];
    int32_t       ab[3], cdp[3];

    read_input(reg, &h->a, channels, a);
    read_input(reg, &h->b, channels, b);
    read_input(reg, &h->c, channels, c);
    read_input(reg, &h->d, channels, d);
    products(a, b, channels, h->ab_dot, ab);
    products(c, d, channels, h->cd_dot, cdp);
    for (unsigned int i = 0; i < channels; i++) {
        const int32_t sums[3] = { round255(ab[i]), round255(cdp[i]),
                                  h->mux ? (cd ? round255(cdp[i]) : round255(ab[i])) : round255(ab[i] + cdp[i]) };

        for (unsigned int k = 0; k < 3; k++) {
            int32_t x = scaled((gfx3d_rc_scale_t) h->scale, sums[k] - (h->bias ? 128 : 0));

            out[k][i] = (x < low) ? low : ((x > 255) ? 255 : x);
        }
    }
}

static void
write_half(value_t *reg, const gfx3d_rc_half_t *h, unsigned int channels, int32_t out[3][3])
{
    const gfx3d_rc_register_t to[3] = { h->ab_out, h->cd_out, h->sum_out };

    for (unsigned int k = 0; k < 3; k++) {
        if ((to[k] == GFX3D_RC_ZERO) || (to[k] >= GFX3D_RC_REGISTERS))
            continue;
        if (channels == 1)
            reg[to[k]].c[3] = out[k][0];
        else
            memcpy(reg[to[k]].c, out[k], 3 * sizeof(int32_t));
    }
}

static int32_t
held255(int32_t x)
{
    return (x < 0) ? 0 : ((x > 255) ? 255 : x);
}

uint32_t
gfx3d_register_combine_pixel(const gfx3d_register_combiner_t *rc, const gfx3d_inputs_t *in, uint32_t secondary)
{
    const gfx3d_rc_final_t *f = &rc->final;
    value_t                 reg[GFX3D_RC_REGISTERS];
    int32_t                 a[3], b[3], c[3], d[3], e[3], g[3];
    uint32_t                out;

    memset(reg, 0, sizeof(reg));
    reg[GFX3D_RC_CONSTANT0]   = unpack(rc->constant[0]);
    reg[GFX3D_RC_CONSTANT1]   = unpack(rc->constant[1]);
    reg[GFX3D_RC_CONSTANT2]   = unpack(rc->constant[2]);
    reg[GFX3D_RC_FOG]         = unpack((in->fog << 24) | (in->fog_color & 0xffffff));
    reg[GFX3D_RC_PRIMARY]     = unpack(in->iterated);
    reg[GFX3D_RC_SECONDARY]   = unpack(secondary & 0xffffff);
    reg[GFX3D_RC_TEXTURE0]    = unpack(in->texel[0]);
    reg[GFX3D_RC_TEXTURE1]    = unpack(in->texel[1]);
    reg[GFX3D_RC_TEXTURE2]    = unpack(in->texel[2]);
    reg[GFX3D_RC_SPARE0].c[3] = reg[GFX3D_RC_TEXTURE0].c[3];

    for (unsigned int s = 0; (s < rc->stages) && (s < GFX3D_RC_STAGES); s++) {
        int32_t rgb[3][3];
        int32_t alpha[3][3];

        half(rc, reg, &rc->stage[s].rgb, 3, rgb);
        half(rc, reg, &rc->stage[s].alpha, 1, alpha);
        write_half(reg, &rc->stage[s].rgb, 3, rgb);
        write_half(reg, &rc->stage[s].alpha, 1, alpha);
    }

    /* the final stage's registers, then its colour and alpha */
    for (unsigned int i = 0; i < 3; i++) {
        const int32_t sum = reg[GFX3D_RC_SPARE0].c[i] + reg[GFX3D_RC_SECONDARY].c[i];

        reg[GFX3D_RC_SPARE0_PLUS_SECONDARY].c[i] = f->clamp_sum ? held255(sum) : sum;
    }
    read_input(reg, &f->e, 3, e);
    read_input(reg, &f->f, 3, a);
    for (unsigned int i = 0; i < 3; i++)
        reg[GFX3D_RC_E_TIMES_F].c[i] = round255(e[i] * a[i]);
    read_input(reg, &f->a, 3, a);
    read_input(reg, &f->b, 3, b);
    read_input(reg, &f->c, 3, c);
    read_input(reg, &f->d, 3, d);
    read_input(reg, &f->g, 1, g);
    out = (uint32_t) held255(g[0]) << 24;
    for (unsigned int i = 0; i < 3; i++)
        out |= (uint32_t) held255(round255(a[i] * b[i] + (255 - a[i]) * c[i]) + d[i]) << (16 - 8 * i);
    return out;
}
