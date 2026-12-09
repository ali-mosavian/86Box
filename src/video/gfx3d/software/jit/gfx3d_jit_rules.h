/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what a span compiler decides about a
 *          state, the same on every host: what it covers, how a target
 *          format holds a colour, which units a pixel runs and what they
 *          read, and how the stages it samples in the span decode. Each
 *          host's compiler emits code for these decisions.
 *
 *          Based on the ATI Rage 128's span JIT rules
 *          (src/include/86box/vid_ati_rage128_codegen_rules.h),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_JIT_RULES_H
#define VIDEO_GFX3D_JIT_RULES_H
#include <stdint.h>
#include "gfx3d_internal.h"

/* How a target format holds ARGB8888: each channel's top bits at a position; a channel of 0 bits is dropped on
   packing and reads back as 255. */
typedef struct gfx3d_jit_layout_t {
    unsigned int bytes;
    struct {
        unsigned int bits;
        unsigned int at;
    } ch[4]; /* a, r, g, b */
} gfx3d_jit_layout_t;

/* How a stage's texels decode in a span. */
typedef enum gfx3d_jit_decode_t {
    GFX3D_JIT_DECODE_NONE,    /* not in the span */
    GFX3D_JIT_DECODE_PALETTE, /* a palette index, through the palette of the call's state */
    GFX3D_JIT_DECODE_TABLE,   /* one byte, through 256 words of gfx3d_decode_texel */
    GFX3D_JIT_DECODE_RGB888,  /* three bytes, opaque */
    GFX3D_JIT_DECODE_LAYOUT   /* as a target format of its layout */
} gfx3d_jit_decode_t;

/* The texture stages a span samples, at most; a draw of more is the interpreter's. */
#define GFX3D_JIT_TEXTURES 2

/* The units a pixel runs, at most: its stages', the colour unit and the fog unit. */
#define GFX3D_JIT_UNITS (GFX3D_JIT_TEXTURES + 2)

/* The state is compiled: up to GFX3D_JIT_TEXTURES stages, a target format of a layout, buffers in rows or tiles
   whose pitch fits 31 bits, no buffer or texture whose bytes swap (byte_xor), no texture of signed channels
   (signed_channels) nor of GFX3D_FMT_L6V5U5, a bump format, a depth of z (GFX3D_DEPTH_Z) in 16, 24 or 32 bits, no register combiner, and no count of the pixels passed
   (count_passed), which the interpreter keeps; layout is the target's. */
extern int gfx3d_jit_covered(const gfx3d_state_t *st, gfx3d_jit_layout_t *layout);

/* The layout of a target format; 0 for one without. */
extern int gfx3d_jit_layout_of(gfx3d_format_t format, gfx3d_jit_layout_t *l);

/* Whether a layout is the format's own, as a pack that takes ARGB8888 as it is, or its colour alone, asks. */
extern int gfx3d_jit_layout_is(const gfx3d_jit_layout_t *l, gfx3d_format_t format);

/* The adds of add_step_fraction for a step fraction d, as one dword of bytes b g r 0; 0 for a target it leaves. */
extern uint32_t gfx3d_jit_step_adds(gfx3d_format_t format, uint32_t d);

/* The state dithers by spreading each channel over the destination's range: GFX3D_DITHER_FULL_RANGE or _GREEN. */
extern int gfx3d_jit_full_range(const gfx3d_state_t *st);

/* Column column (0-3) of row row (0-3) of a span's dither table, what the state's dither takes at a pixel whose x and
   y are those mod 4: the adds of each channel, or under a full-range dither the threshold in each channel byte. Rows
   4-7 of GFX3D_DITHER_4X8 are rows 0-3 read from two columns on. */
extern uint32_t gfx3d_jit_dither_entry(const gfx3d_state_t *st, unsigned int row, unsigned int column);

/* The units a pixel of the state runs: its stages', the colour unit and, with fog, the fog unit; their count. */
extern unsigned int gfx3d_jit_pixel_units(const gfx3d_state_t *st, const gfx3d_combiner_t *c,
                                          const gfx3d_unit_t *units[GFX3D_JIT_UNITS]);

/* The unit reads the source; gives the source as it is, colour and alpha. */
extern int gfx3d_jit_unit_reads(const gfx3d_unit_t *u, gfx3d_source_t s);
extern int gfx3d_jit_unit_passes(const gfx3d_unit_t *u, gfx3d_source_t s);

/* Rows of the state are shaded four pixels at a time before the scalar loop takes the rest: untextured, without
   fog or a colour unit, into buffers stored row by row, a depth of 16 or 24 bits, dithered by step adds if at all;
   four depths of those convert in one go. */
extern int gfx3d_jit_soa(const gfx3d_state_t *st);

/* The format's texels are palette indices. */
extern int gfx3d_jit_indexed(gfx3d_format_t format);

/* How the texture's texels decode in a span; layout for GFX3D_JIT_DECODE_LAYOUT. */
extern gfx3d_jit_decode_t gfx3d_jit_decode_of(const gfx3d_texture_t *tex, gfx3d_jit_layout_t *layout);

/* Stage i is sampled in the span: its texels lie in rows, or in tiles but for 4-bit texels, in a memory of their own
   that is not paged, which a memory stays for good, its format decodes, a bilinear weighing has up to 7 fraction
   bits, so its sums fit signed words, and it samples once a pixel (gfx3d_texture_anisotropic); else the span calls
   gfx3d_sample_stage. */
extern int gfx3d_jit_stage_inline(const gfx3d_state_t *st, unsigned int i);

/* How a span finds the texels of a level of a texture with levels stored in tiles: the rows of a band of tiles less
   one, and the bytes a tile lies from the one before it across the band. A level stored in rows reads as bands of
   one row of tiles as wide as the texture's and one row high, so one address computation serves both. */
extern void gfx3d_jit_level_tiles(const gfx3d_texture_t *tex, unsigned int level, uint32_t *rows, uint32_t *step);

#endif /*VIDEO_GFX3D_JIT_RULES_H*/
