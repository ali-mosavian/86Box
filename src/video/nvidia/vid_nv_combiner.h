/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA register combiners: NV10's registers as the Celsius
 *          class holds them, NV4's two cascaded Direct3D stages, and what
 *          they compute.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_COMBINER_H
#define VIDEO_NV_COMBINER_H

#include <stdint.h>
#include <86box/gfx3d.h>

#define NV10_COMBINER_STAGES 2 /* NV10's general stages */

_Static_assert(NV10_COMBINER_STAGES < GFX3D_RC_STAGES, "gfx3d's register combiner has NV10's stages and one more");

/* Two general stages and the final stage, as methods 260h to 28Ch write them. An input byte is a register in bits
   3-0, its alpha in bit 4 and a mapping in bits 7-5, and an input word holds A, B, C and D from its top byte. An
   output word holds the CD, AB and sum registers in bits 3-0, 7-4 and 11-8, the CD and AB dot products in bits 12
   and 13, the mux in bit 14, the bias in bit 15 and the scale in bits 17-16; output_color[1] holds the number of
   stages in bits 29-28. final[0] holds A to D, final[1] E, F and G from its top byte and the sum clamp in bit 7. */
typedef struct nv10_combiner_t {
    uint32_t     input_alpha[NV10_COMBINER_STAGES], input_color[NV10_COMBINER_STAGES], constant[2];
    uint32_t     output_alpha[NV10_COMBINER_STAGES], output_color[NV10_COMBINER_STAGES], final[2];
    unsigned int enabled; /* the combiners make the colour */
} nv10_combiner_t;

/* The gfx3d register combiner that computes what the registers say. */
extern void nv10_combiner_decode(const nv10_combiner_t *regs, gfx3d_register_combiner_t *rc);

/* The gfx3d register combiner that computes what NV4 Direct3D class 55h's two cascaded stages say, from their
   COMBINE_ALPHA and COMBINE_COLOR words and the COMBINE_FACTOR constant. A word holds operands A to D from its low
   byte, each a source in bits 7-2 (zero, zero, the constant, the diffuse colour, the colour so far, texture 0 and
   texture 1), its alpha in bit 1 and its inverse in bit 0, and in bits 31-29 the operation: A * B + C * D, times 2
   (2), times 4 (3), less one half (4), or less one half times 2 (7). A stage holds each channel to 0 to 1. */
extern void nv4_combiner_decode(const uint32_t alpha[2], const uint32_t color[2], uint32_t constant,
                                gfx3d_register_combiner_t *rc);

#endif
