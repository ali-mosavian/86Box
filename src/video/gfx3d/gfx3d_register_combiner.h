/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GFX3D_REGISTER_COMBINER_H
#define GFX3D_REGISTER_COMBINER_H

#include <stdint.h>

/* Two general stages and one final stage in the Celsius register encoding. */
typedef struct {
    uint32_t input_alpha[2], input_color[2], constant[2];
    uint32_t output_alpha[2], output_color[2], final[2];
    unsigned enabled;
} gfx3d_register_combiner_t;

#ifdef __cplusplus
namespace Gfx3D
{
uint32_t EvaluateRegisterCombiner(const gfx3d_register_combiner_t& state, uint32_t primary, uint32_t secondary,
                                 uint32_t fog, uint32_t texture0, uint32_t texture1);
}
#endif

#endif
