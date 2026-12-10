/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA register combiners: NV10's, and NV4's Direct3D stages
 *          on the same combiner.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>

#include "vid_nv_combiner.h"

/* The register each 4-bit number reads; those NV10 has no register for read zero. */
static const uint8_t nv10_combiner_reads[16] = {
    GFX3D_RC_ZERO, GFX3D_RC_CONSTANT0, GFX3D_RC_CONSTANT1, GFX3D_RC_FOG,
    GFX3D_RC_PRIMARY, GFX3D_RC_SECONDARY, GFX3D_RC_ZERO, GFX3D_RC_ZERO,
    GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE1, GFX3D_RC_ZERO, GFX3D_RC_ZERO,
    GFX3D_RC_SPARE0, GFX3D_RC_SPARE1, GFX3D_RC_SPARE0_PLUS_SECONDARY, GFX3D_RC_E_TIMES_F
};

/* The register each 4-bit number writes from a general stage: the colours, the texels and the spares. */
static const uint8_t nv10_combiner_writes[16] = {
    GFX3D_RC_ZERO, GFX3D_RC_ZERO, GFX3D_RC_ZERO, GFX3D_RC_ZERO,
    GFX3D_RC_PRIMARY, GFX3D_RC_SECONDARY, GFX3D_RC_ZERO, GFX3D_RC_ZERO,
    GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE1, GFX3D_RC_ZERO, GFX3D_RC_ZERO,
    GFX3D_RC_SPARE0, GFX3D_RC_SPARE1, GFX3D_RC_ZERO, GFX3D_RC_ZERO
};

static gfx3d_rc_input_t
nv10_combiner_input(uint32_t field)
{
    gfx3d_rc_input_t input;

    input.reg     = nv10_combiner_reads[field & 15];
    input.alpha   = (field >> 4) & 1;
    input.mapping = (field >> 5) & 7;
    return input;
}

static void
nv10_combiner_half(uint32_t inputs, uint32_t outputs, int color, gfx3d_rc_half_t *half)
{
    half->a       = nv10_combiner_input(inputs >> 24);
    half->b       = nv10_combiner_input(inputs >> 16);
    half->c       = nv10_combiner_input(inputs >> 8);
    half->d       = nv10_combiner_input(inputs);
    half->cd_out  = nv10_combiner_writes[outputs & 15];
    half->ab_out  = nv10_combiner_writes[(outputs >> 4) & 15];
    half->sum_out = nv10_combiner_writes[(outputs >> 8) & 15];
    half->cd_dot  = color && (outputs & 0x1000);
    half->ab_dot  = color && (outputs & 0x2000);
    half->mux     = !!(outputs & 0x4000);
    half->bias    = !!(outputs & 0x8000);
    half->scale   = (outputs >> 16) & 3;
}

void
nv10_combiner_decode(const nv10_combiner_t *regs, gfx3d_register_combiner_t *rc)
{
    const unsigned int stages = (regs->output_color[1] >> 28) & 3;

    memset(rc, 0, sizeof(*rc));
    rc->precision = GFX3D_RC_SIGNED;
    rc->stages    = (stages < NV10_COMBINER_STAGES) ? stages : NV10_COMBINER_STAGES;
    for (unsigned int stage = 0; stage < NV10_COMBINER_STAGES; stage++) {
        nv10_combiner_half(regs->input_color[stage], regs->output_color[stage], 1, &rc->stage[stage].rgb);
        nv10_combiner_half(regs->input_alpha[stage], regs->output_alpha[stage], 0, &rc->stage[stage].alpha);
    }
    rc->final.a         = nv10_combiner_input(regs->final[0] >> 24);
    rc->final.b         = nv10_combiner_input(regs->final[0] >> 16);
    rc->final.c         = nv10_combiner_input(regs->final[0] >> 8);
    rc->final.d         = nv10_combiner_input(regs->final[0]);
    rc->final.e         = nv10_combiner_input(regs->final[1] >> 24);
    rc->final.f         = nv10_combiner_input(regs->final[1] >> 16);
    rc->final.g         = nv10_combiner_input(regs->final[1] >> 8);
    rc->final.clamp_sum = !!(regs->final[1] & 0x80);
    /* RC_FINAL1 bit 5: the final combiner reads spare 0's colour inverted, in its sum with the specular colour (input
       0Eh) too. NV3's 48h sets it with bit 13 (G inverted) for source mode 1, COLOR_INVERSE (rnndb nv3_3d.xml), and
       PGRAPH where 55h's last colour stage complements (envytools' MthdEmuEmuD3D0Config, pgraph_celsius_icmd), whose
       final stage reads 0Eh with the specular colour on, as the TNT adds it to the complemented colour: a reading of
       the model, which no hardware test covers. A stage after the general ones writes spare 0's colour as
       1 - max(x, 0) times one. */
    if (regs->final[1] & 0x20) {
        gfx3d_rc_stage_t *const invert = &rc->stage[rc->stages++];
        memset(invert, 0, sizeof(*invert));
        invert->rgb.a      = (gfx3d_rc_input_t) { GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_INVERT };
        invert->rgb.b      = (gfx3d_rc_input_t) { GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT };
        invert->rgb.ab_out = GFX3D_RC_SPARE0;
    }
    /* RC_OUT_RGB(1) bit 27, which PGRAPH sets from the legacy classes' BLEND MASK_BIT MSB (envytools
       pgraph_class_emu_d3d56): clear, the mux tests spare 0 alpha's lowest bit */
    rc->mux_lsb     = !(regs->output_color[1] & (1u << 27));
    rc->constant[0] = regs->constant[0];
    rc->constant[1] = regs->constant[1];
}

/* The NV4 operations (MAP): 5 is the mux, 6 the complement of the sum, 1 - (a * b + c * d). */
#define NV4_MAP_MUX        5
#define NV4_MAP_COMPLEMENT 6

/* The parts of spare 0, colour and alpha, that hold the sum of a complement operation rather than its result. */
#define NV4_SPARE_COLOR 1
#define NV4_SPARE_ALPHA 2

/* An input reading a part of spare 0 that holds a complement's sum reads 1 - x for x and x for 1 - x: as the held
   sum is at least 0, 1 less it held to 0 to 1 is 1 less the held result. */
static void
nv4_combiner_read_spare(gfx3d_rc_input_t *input, unsigned complemented)
{
    if ((input->reg == GFX3D_RC_SPARE0) && (complemented & (input->alpha ? NV4_SPARE_ALPHA : NV4_SPARE_COLOR)))
        input->mapping = (input->mapping == GFX3D_RC_UNSIGNED_INVERT) ? GFX3D_RC_UNSIGNED_IDENTITY
                                                                      : GFX3D_RC_UNSIGNED_INVERT;
}

/* An NV4 operand byte read by stage `stage`: source 4 (PREVIOUS) is texture 0 in the first stage, as NV10 translates
   it, and the first stage's result, kept in spare 0, in the second. */
static gfx3d_rc_input_t
nv4_combiner_input(unsigned operand, unsigned stage, int color, unsigned complemented)
{
    static const uint8_t sources[7] = { GFX3D_RC_ZERO, GFX3D_RC_ZERO, GFX3D_RC_CONSTANT0, GFX3D_RC_PRIMARY,
                                        GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE1 };
    const unsigned       source     = operand >> 2;
    gfx3d_rc_input_t     input;

    input.reg     = source >= 7 ? GFX3D_RC_ZERO : (source == 4 && stage) ? GFX3D_RC_SPARE0
                                                                         : sources[source];
    input.alpha   = !color || (operand & 2);
    input.mapping = (operand & 1) ? GFX3D_RC_UNSIGNED_INVERT : GFX3D_RC_UNSIGNED_IDENTITY;
    nv4_combiner_read_spare(&input, complemented);
    return input;
}

/* A stage's colour or alpha word, its result into spare 0; 1 when spare 0 then holds a complement's sum. */
static int
nv4_combiner_half(uint32_t word, unsigned stage, int color, unsigned complemented, gfx3d_rc_half_t *half)
{
    static const uint8_t scales[8] = { GFX3D_RC_SCALE_ONE, GFX3D_RC_SCALE_ONE, GFX3D_RC_SCALE_TWO, GFX3D_RC_SCALE_FOUR,
                                       GFX3D_RC_SCALE_ONE, GFX3D_RC_SCALE_ONE, GFX3D_RC_SCALE_ONE, GFX3D_RC_SCALE_TWO };
    const unsigned       operation = word >> 29;

    memset(half, 0, sizeof(*half));
    half->a   = nv4_combiner_input(word & 0xff, stage, color, complemented);
    half->b   = nv4_combiner_input((word >> 8) & 0xff, stage, color, complemented);
    half->c   = nv4_combiner_input((word >> 16) & 0xff, stage, color, complemented);
    half->d   = nv4_combiner_input((word >> 24) & 0x1f, stage, color, complemented);
    half->mux = operation == NV4_MAP_MUX;
    if (half->mux && (complemented & NV4_SPARE_ALPHA)) {
        /* the mux takes c * d when spare 0's alpha is at least one half; held as its complement, a * b */
        const gfx3d_rc_input_t a = half->a, b = half->b;

        half->a = half->c;
        half->b = half->d;
        half->c = a;
        half->d = b;
    }
    half->sum_out = GFX3D_RC_SPARE0;
    half->scale   = scales[operation];
    half->bias    = operation == 4 || operation == 7;
    return operation == NV4_MAP_COMPLEMENT;
}

void
nv4_combiner_decode(const uint32_t alpha[2], const uint32_t color[2], uint32_t constant, gfx3d_register_combiner_t *rc)
{
    const gfx3d_rc_input_t zero         = { GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_IDENTITY };
    const gfx3d_rc_input_t result       = { GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY };
    unsigned               complemented = 0;

    memset(rc, 0, sizeof(*rc));
    rc->precision = GFX3D_RC_UNSIGNED;
    rc->stages    = 2;
    for (unsigned int stage = 0; stage < 2; stage++) {
        /* both halves read what the stage before wrote */
        const int rgb = nv4_combiner_half(color[stage], stage, 1, complemented, &rc->stage[stage].rgb);
        const int a   = nv4_combiner_half(alpha[stage], stage, 0, complemented, &rc->stage[stage].alpha);

        complemented = (rgb ? NV4_SPARE_COLOR : 0) | (a ? NV4_SPARE_ALPHA : 0);
    }
    /* the second stage's result */
    rc->final.a       = zero;
    rc->final.b       = zero;
    rc->final.c       = zero;
    rc->final.d       = result;
    rc->final.e       = zero;
    rc->final.f       = zero;
    rc->final.g       = result;
    rc->final.g.alpha = 1;
    nv4_combiner_read_spare(&rc->final.d, complemented);
    nv4_combiner_read_spare(&rc->final.g, complemented);
    rc->constant[0] = constant;
}
