/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GFX3D_REGISTER_COMBINER_H
#define GFX3D_REGISTER_COMBINER_H

#include <86box/gfx3d.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t gfx3d_evaluate_register_combiner(const gfx3d_register_combiner_t *state, uint32_t primary,
                                         uint32_t secondary, uint32_t fog, uint32_t texture0, uint32_t texture1);

#ifdef __cplusplus
}

namespace Gfx3D
{
uint32_t EvaluateRegisterCombiner(const gfx3d_register_combiner_t& state, uint32_t primary, uint32_t secondary,
                                 uint32_t fog, uint32_t texture0, uint32_t texture1);
}
#endif

#endif
