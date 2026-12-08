/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: state defaults.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

void
gfx3d_texture_reset(gfx3d_texture_t *texture)
{
    memset(texture, 0, sizeof(gfx3d_texture_t));
    texture->format     = GFX3D_FMT_RGB565;
    texture->levels     = 1;
    texture->index_mask = 0xff;
    for (int k = 0; k < GFX3D_TEXEL_KEYS; k++) {
        texture->key[k].func = GFX3D_CMP_NEVER;
        texture->key[k].mask = 0xffffffff;
    }
}

void
gfx3d_state_reset(gfx3d_state_t *state)
{
    memset(state, 0, sizeof(gfx3d_state_t));
    state->color_format     = GFX3D_FMT_RGB565;
    state->color_write_mask = 0xffffffff;
    state->rop              = GFX3D_ROP_SRCCOPY;
    state->depth_func       = GFX3D_CMP_LESS_EQUAL;
    state->depth_bits       = 16;
    state->gouraud          = 1;
    state->perspective      = 1;
    state->texture_function = GFX3D_TEX_MODULATE;
    state->alpha_func       = GFX3D_CMP_ALWAYS;
    state->blend_src        = GFX3D_BLEND_ONE;
    state->blend_dst        = GFX3D_BLEND_ZERO;
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        gfx3d_texture_reset(&state->texture[i]);
    gfx3d_texture_reset(&state->bump.map);
    state->bump.map.format = GFX3D_FMT_DUDV88;
}
