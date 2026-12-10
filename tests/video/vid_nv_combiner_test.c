/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NV10 register combiners: the gfx3d register
 *          combiner decoded from each field of the Celsius registers, and
 *          a pixel drawn with one.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/gfx3d.h>
#include "../../src/video/nvidia/vid_nv_combiner.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

#define SIZE 4

static int failures;

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

static int
same_input(gfx3d_rc_input_t input, unsigned reg, unsigned alpha, unsigned mapping)
{
    return (input.reg == reg) && (input.alpha == alpha) && (input.mapping == mapping);
}

/* Texture 0 times texture 1 into spare 0 in one stage, the colour spare 0 and the alpha texture 1's. */
static void
test_modulate_program(void)
{
    nv10_combiner_t           regs = { 0 };
    gfx3d_register_combiner_t rc;

    regs.input_color[0]  = 0x08090000;
    regs.output_color[0] = 0xc0;
    regs.output_color[1] = 1u << 28;
    regs.final[0]        = 0x0c;
    regs.final[1]        = 0x1900;
    nv10_combiner_decode(&regs, &rc);

    CHECK(rc.precision == GFX3D_RC_SIGNED, "precision %u", rc.precision);
    CHECK(rc.stages == 1, "stages %u", rc.stages);
    CHECK(same_input(rc.stage[0].rgb.a, GFX3D_RC_TEXTURE0, 0, GFX3D_RC_UNSIGNED_IDENTITY), "A");
    CHECK(same_input(rc.stage[0].rgb.b, GFX3D_RC_TEXTURE1, 0, GFX3D_RC_UNSIGNED_IDENTITY), "B");
    CHECK(same_input(rc.stage[0].rgb.c, GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_IDENTITY), "C");
    CHECK(rc.stage[0].rgb.ab_out == GFX3D_RC_SPARE0, "AB out %u", rc.stage[0].rgb.ab_out);
    CHECK((rc.stage[0].rgb.cd_out == GFX3D_RC_ZERO) && (rc.stage[0].rgb.sum_out == GFX3D_RC_ZERO), "CD and sum out");
    CHECK(rc.stage[0].alpha.ab_out == GFX3D_RC_ZERO, "alpha AB out %u", rc.stage[0].alpha.ab_out);
    CHECK(same_input(rc.final.d, GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final D");
    CHECK(same_input(rc.final.g, GFX3D_RC_TEXTURE1, 1, GFX3D_RC_UNSIGNED_IDENTITY), "final G");
    CHECK(!rc.final.clamp_sum, "clamp sum");
}

/* Every field of an output word, and the input bytes' registers, alphas and mappings. */
static void
test_fields(void)
{
    nv10_combiner_t           regs = { 0 };
    gfx3d_register_combiner_t rc;

    regs.input_color[1]  = 0xe53c46be;
    regs.output_color[1] = (3u << 28) | 0x0003f4cd;
    regs.input_alpha[1]  = 0x0e000000;
    regs.output_alpha[1] = 0x0003f4cd;
    regs.constant[0]     = 0x11223344;
    regs.constant[1]     = 0x55667788;
    regs.final[0]        = 0x0d0e0f01;
    regs.final[1]        = 0x02030480;
    nv10_combiner_decode(&regs, &rc);

    CHECK(rc.stages == 2, "stages %u from 3, NV10 having two", rc.stages);
    CHECK(same_input(rc.stage[1].rgb.a, GFX3D_RC_SECONDARY, 0, GFX3D_RC_SIGNED_NEGATE), "A");
    CHECK(same_input(rc.stage[1].rgb.b, GFX3D_RC_SPARE0, 1, GFX3D_RC_UNSIGNED_INVERT), "B");
    CHECK(same_input(rc.stage[1].rgb.c, GFX3D_RC_ZERO, 0, GFX3D_RC_EXPAND_NORMAL), "C, no register 6");
    CHECK(same_input(rc.stage[1].rgb.d, GFX3D_RC_SPARE0_PLUS_SECONDARY, 1, GFX3D_RC_HALF_BIAS_NEGATE), "D");
    CHECK(rc.stage[1].rgb.cd_out == GFX3D_RC_SPARE1, "CD out %u", rc.stage[1].rgb.cd_out);
    CHECK(rc.stage[1].rgb.ab_out == GFX3D_RC_SPARE0, "AB out %u", rc.stage[1].rgb.ab_out);
    CHECK(rc.stage[1].rgb.sum_out == GFX3D_RC_PRIMARY, "sum out %u", rc.stage[1].rgb.sum_out);
    CHECK(rc.stage[1].rgb.cd_dot && rc.stage[1].rgb.ab_dot, "dot products");
    CHECK(rc.stage[1].rgb.mux && rc.stage[1].rgb.bias, "mux and bias");
    CHECK(rc.stage[1].rgb.scale == GFX3D_RC_SCALE_HALF, "scale %u", rc.stage[1].rgb.scale);
    CHECK(same_input(rc.stage[1].alpha.a, GFX3D_RC_SPARE0_PLUS_SECONDARY, 0, GFX3D_RC_UNSIGNED_IDENTITY), "alpha A");
    CHECK(!rc.stage[1].alpha.cd_dot && !rc.stage[1].alpha.ab_dot, "no dot products in an alpha");
    CHECK(rc.stage[1].alpha.mux && rc.stage[1].alpha.bias, "alpha mux and bias");
    CHECK((rc.constant[0] == 0x11223344) && (rc.constant[1] == 0x55667788), "constants");
    CHECK(same_input(rc.final.a, GFX3D_RC_SPARE1, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final A");
    CHECK(same_input(rc.final.b, GFX3D_RC_SPARE0_PLUS_SECONDARY, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final B");
    CHECK(same_input(rc.final.c, GFX3D_RC_E_TIMES_F, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final C");
    CHECK(same_input(rc.final.d, GFX3D_RC_CONSTANT0, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final D");
    CHECK(same_input(rc.final.e, GFX3D_RC_CONSTANT1, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final E");
    CHECK(same_input(rc.final.f, GFX3D_RC_FOG, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final F");
    CHECK(same_input(rc.final.g, GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY), "final G");
    CHECK(rc.final.clamp_sum, "clamp sum");
    CHECK(rc.mux_lsb, "RC_OUT_RGB(1) bit 27 clear: the mux tests the lowest bit");
    regs.output_color[1] |= 1u << 27;
    nv10_combiner_decode(&regs, &rc);
    CHECK(!rc.mux_lsb, "bit 27 set: the mux tests the top bit");
}

/* A stage writes no constant, fog or zero register, nor one NV10 lacks. */
static void
test_unwritable_registers(void)
{
    nv10_combiner_t           regs = { 0 };
    gfx3d_register_combiner_t rc;

    regs.output_color[0] = 0x0000b21;
    nv10_combiner_decode(&regs, &rc);
    CHECK(rc.stage[0].rgb.cd_out == GFX3D_RC_ZERO, "constant 0 written");
    CHECK(rc.stage[0].rgb.ab_out == GFX3D_RC_ZERO, "constant 1 written");
    CHECK(rc.stage[0].rgb.sum_out == GFX3D_RC_ZERO, "register 11 written");
}

/* A pixel of `regs` drawn over primary colour (200, 100, 50), alpha 255, and specular colour (10, 20, 30). */
static uint32_t
draw_pixel(const nv10_combiner_t *regs)
{
    static uint8_t       vram[SIZE * SIZE * 4];
    const gfx3d_memory_t mem = { vram, sizeof(vram), NULL, 0, NULL, NULL };
    gfx3d_state_t        st;
    gfx3d_vertex_t       v[3];
    static const float   corner[3][2] = {
        { 0,        0        },
        { 2 * SIZE, 0        },
        { 0,        2 * SIZE }
    };
    uint32_t pixel;

    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = SIZE * 4;
    st.clip_right         = SIZE;
    st.clip_bottom        = SIZE;
    st.register_combine   = 1;
    nv10_combiner_decode(regs, &st.register_combiner);
    memset(v, 0, sizeof(v));
    for (int i = 0; i < 3; i++) {
        v[i].x       = corner[i][0];
        v[i].y       = corner[i][1];
        v[i].attr.a  = 255.0f;
        v[i].attr.r  = 200.0f;
        v[i].attr.g  = 100.0f;
        v[i].attr.b  = 50.0f;
        v[i].attr.sr = 10.0f;
        v[i].attr.sg = 20.0f;
        v[i].attr.sb = 30.0f;
    }
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(&pixel, vram, sizeof(pixel));
    return pixel;
}

/* The primary colour times constant 0 (255, 128, 0) into spare 0, drawn with the primary alpha. */
static void
test_draw(void)
{
    nv10_combiner_t regs = { 0 };
    uint32_t        pixel;

    regs.input_color[0]  = 0x04010000;
    regs.output_color[0] = 0xc0;
    regs.output_color[1] = 1u << 28;
    regs.constant[0]     = 0x00ff8000;
    regs.final[0]        = 0x0c;
    regs.final[1]        = 0x1400;
    pixel                = draw_pixel(&regs);
    CHECK(pixel == 0xffc83200, "pixel %08x", pixel);
}

/* RC_FINAL1 bit 5, spare 0's colour inverted for the final stage: read alone, and in the sum with the specular
   colour (input 0Eh), where PGRAPH puts 55h's last complement (pgraph_celsius_icmd) and the TNT adds the specular
   colour to the complemented colour. The primary colour into spare 0. */
static void
test_spare0_inverted(void)
{
    nv10_combiner_t regs = { 0 };
    uint32_t        pixel;

    regs.input_color[0]  = 0x04200000;
    regs.output_color[0] = 0xc0;
    regs.output_color[1] = 1u << 28;
    regs.final[0]        = 0x0c;
    regs.final[1]        = 0x1420;
    pixel                = draw_pixel(&regs);
    CHECK(pixel == 0xff379bcd, "spare 0 alone: pixel %08x", pixel);
    regs.final[0] = 0x0e;
    pixel         = draw_pixel(&regs);
    CHECK(pixel == 0xff41afeb, "spare 0 plus the specular colour: pixel %08x", pixel);
    regs.final[0] = 0x2c;
    pixel         = draw_pixel(&regs);
    CHECK(pixel == 0xffc86432, "spare 0 read inverted, inverted again: pixel %08x", pixel);
}

int
main(void)
{
    test_modulate_program();
    test_fields();
    test_unwritable_registers();
    test_draw();
    test_spare0_inverted();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? 1 : 0;
}
