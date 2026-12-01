/*
 * 86Box NVIDIA NV10 register combiners.
 * SPDX-License-Identifier: GPL-2.0-or-later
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
    rc->stages    = (stages < GFX3D_RC_STAGES) ? stages : GFX3D_RC_STAGES;
    for (unsigned int stage = 0; stage < GFX3D_RC_STAGES; stage++) {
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
    rc->constant[0]     = regs->constant[0];
    rc->constant[1]     = regs->constant[1];
}
