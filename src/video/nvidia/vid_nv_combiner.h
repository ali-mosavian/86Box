/*
 * 86Box NVIDIA NV10 register combiners: the registers as the Celsius class holds them, and what they compute.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV_COMBINER_H
#define VIDEO_NV_COMBINER_H

#include <stdint.h>
#include <86box/gfx3d.h>

/* Two general stages and the final stage, as methods 260h to 28Ch write them. An input byte is a register in bits
   3-0, its alpha in bit 4 and a mapping in bits 7-5, and an input word holds A, B, C and D from its top byte. An
   output word holds the CD, AB and sum registers in bits 3-0, 7-4 and 11-8, the CD and AB dot products in bits 12
   and 13, the mux in bit 14, the bias in bit 15 and the scale in bits 17-16; output_color[1] holds the number of
   stages in bits 29-28. final[0] holds A to D, final[1] E, F and G from its top byte and the sum clamp in bit 7. */
typedef struct nv10_combiner_t {
    uint32_t     input_alpha[2], input_color[2], constant[2];
    uint32_t     output_alpha[2], output_color[2], final[2];
    unsigned int enabled; /* the combiners make the colour */
} nv10_combiner_t;

#ifdef __cplusplus
extern "C" {
#endif

/* The gfx3d register combiner that computes what the registers say. */
extern void nv10_combiner_decode(const nv10_combiner_t *regs, gfx3d_register_combiner_t *rc);

#ifdef __cplusplus
}
#endif

#endif
