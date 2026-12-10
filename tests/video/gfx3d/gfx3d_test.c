/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the triangle pipeline: the software rasterizer, texel
 *          fetch, fills, and the renderer's choice of backend.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __GLIBC__
#    include <malloc.h>
#endif
#include <86box/gfx3d.h>
#include "gfx3d_atlas.h"
#include "gfx3d_internal.h"
#include "gfx3d_swizzle_blocks.h"
#include "gfx3d_texcache.h"
#include "software/jit/gfx3d_jit.h"
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
#    include "software/jit/gfx3d_jit_rules.h"
#endif

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

#define WIDTH  32
#define HEIGHT 32
#define PITCH  (WIDTH * 2)

static int            failures;

void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}
static uint8_t             vram[PITCH * HEIGHT * 2];
static gfx3d_memory_t      mem      = { vram, sizeof(vram) };
static gfx3d_span_memory_t span_mem = {
    { vram, sizeof(vram) }
}; /* the same, as a span draws in it */

static uint16_t
pixel(int x, int y)
{
    return (uint16_t) (vram[y * PITCH + x * 2] | (vram[y * PITCH + x * 2 + 1] << 8));
}

static void
state_rgb565(gfx3d_state_t *st)
{
    gfx3d_state_reset(st);
    st->color_buffer.pitch  = PITCH;
    st->clip_right          = WIDTH;
    st->clip_bottom         = HEIGHT;
    st->depth_buffer.offset = PITCH * HEIGHT;
    st->depth_buffer.pitch  = PITCH;
}

/* 1 where the host's span compiler is x86-64's. */
static int
defined_x86_64_jit(void)
{
#if defined(GFX3D_JIT_X86_64)
    return 1;
#else
    return 0;
#endif
}

static gfx3d_vertex_t
vertex(float x, float y, float z, uint32_t argb)
{
    gfx3d_vertex_t v;

    memset(&v, 0, sizeof(v));
    v.x      = x;
    v.y      = y;
    v.attr.z = z;
    v.attr.tex[0].w = 1.0f;
    v.attr.a = (float) (argb >> 24);
    v.attr.r = (float) ((argb >> 16) & 0xff);
    v.attr.g = (float) ((argb >> 8) & 0xff);
    v.attr.b = (float) (argb & 0xff);
    return v;
}

/* A 4x4 RGB565 texture at offset. */
static void
small_texture(gfx3d_texture_t *tex, uint32_t offset)
{
    gfx3d_texture_reset(tex);
    tex->log2_width      = 2;
    tex->log2_height     = 2;
    tex->level_offset[0] = offset;
}

/* NaN attributes draw defined values on every host: a NaN colour channel, depth or fog is taken as 0, and a NaN
   corner draws nothing. */
static void
test_nan_attributes_draw_zero(void)
{
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.clip_right         = WIDTH / 2;
    st.depth_write        = 1;
    st.depth_bits         = 32;
    st.depth_buffer.pitch = WIDTH * 4;
    for (int i = 0; i < 3; i++) {
        v[i]        = vertex((i == 1) ? 16.0f : 0.0f, (i == 2) ? 16.0f : 0.0f, NAN, 0);
        v[i].attr.r = v[i].attr.g = v[i].attr.b = v[i].attr.a = NAN;
    }
    memset(vram, 0xaa, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + 2 * WIDTH * 4 + 2 * 4, 4) == 0);                          /* colour of pixel (2, 2) */
    CHECK(gfx3d_load_le(vram + st.depth_buffer.offset + 2 * WIDTH * 4 + 2 * 4, 4) == 0); /* its depth */

    for (int i = 0; i < 3; i++) {
        v[i].attr.r = v[i].attr.g = v[i].attr.b = v[i].attr.a = 255.0f;
        v[i].attr.fog                                         = NAN;
    }
    st.depth_write = 0;
    st.fog         = 1;
    st.fog_color   = 0x123456;
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK((gfx3d_load_le(vram + 2 * WIDTH * 4 + 2 * 4, 4) & 0xffffff) == 0x123456);

    memset(vram, 0xaa, sizeof(vram));
    v[1].x = NAN;
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    for (size_t i = 0; i < sizeof(vram); i++)
        if (vram[i] != 0xaa) {
            CHECK(!"a triangle with a NaN corner drew");
            break;
        }
}

/* A pixel's attributes step by a multiply, rounded, then an add, never one fused into the other, so a draw is the
   same on every host: a 32-bit depth stepped 7 pixels on from where its span starts, by values whose fused step
   rounds otherwise. */
static void
test_steps_are_not_fused(void)
{
    gfx3d_state_t  st;
    gfx3d_attr_t   start;
    gfx3d_attr_t   dx;
    gfx3d_attr_t   dy;
    volatile float step;
    float          z;

    gfx3d_state_reset(&st);
    st.color_format        = GFX3D_FMT_RGB565;
    st.color_buffer.pitch  = PITCH;
    st.depth_write         = 1;
    st.depth_bits          = 32;
    st.depth_buffer.offset = PITCH * HEIGHT;
    st.depth_buffer.pitch  = PITCH * 2;
    st.clip_left           = 7;
    st.clip_right          = 8;
    st.clip_bottom         = 1;
    memset(&start, 0, sizeof(start));
    memset(&dx, 0, sizeof(dx));
    memset(&dy, 0, sizeof(dy));
    start.z = 0x1.002108p-2f;
    dx.z    = 0x1.106224p-10f;
    memset(vram, 0, sizeof(vram));
    gfx3d_shade_span(&mem, &st, 0, 0, 8, &start, &dx, &dy);
    step = dx.z * 7.0f;
    z    = start.z + step;
    CHECK(gfx3d_load_le(vram + PITCH * HEIGHT + 7 * 4, 4) == (uint32_t) ((double) z * 4294967295.0));
}

/* A triangle far larger than the clip covers just the clip's pixels, and one wholly past it none; the renderer
   counts them so, on one thread and four, and leaves them uncounted unless asked. */
static void
test_huge_triangle_covers_the_clip(void)
{
    gfx3d_state_t     st;
    gfx3d_vertex_t    a        = vertex(-1.0e10f, -1.0e10f, 0.0f, 0xff00ff00);
    gfx3d_vertex_t    b        = vertex(1.0e10f, -1.0e10f, 0.0f, 0xff00ff00);
    gfx3d_vertex_t    c        = vertex(0.0f, 1.0e10f, 0.0f, 0xff00ff00);
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.clip_left   = 2;
    st.clip_top    = 3;
    st.clip_right  = 6;
    st.clip_bottom = 7;
    CHECK(gfx3d_draw_triangle(&mem, &st, &a, &b, &c, 0.5f) == 16);
    CHECK(pixel(2, 3) == 0x07e0);
    CHECK(pixel(5, 6) == 0x07e0);
    CHECK(pixel(1, 3) == 0);
    CHECK(pixel(2, 7) == 0);
    CHECK(renderer && (gfx3d_draw(renderer, &st, &a, &b, &c, 0.5f).fragments == 0));
    for (int threads = 1; renderer && (threads <= 4); threads += 3) {
        gfx3d_renderer_set_threads(renderer, threads);
        gfx3d_renderer_set_coverage(renderer, 1);
        CHECK(gfx3d_draw(renderer, &st, &a, &b, &c, 0.5f).fragments == 16);
    }
    gfx3d_renderer_close(renderer);

    a.y = b.y = 1.0e10f;
    c.y       = 2.0e10f;
    CHECK(gfx3d_draw_triangle(&mem, &st, &a, &b, &c, 0.5f) == 0);
}

/* Two triangles sharing the diagonal of a square: the fill rule draws every pixel of it once. */
static void
test_shared_edge_covers_once(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t a = vertex(2.0f, 2.0f, 0.0f, 0xff080808);
    const gfx3d_vertex_t b = vertex(18.0f, 2.0f, 0.0f, 0xff080808);
    const gfx3d_vertex_t c = vertex(18.0f, 18.0f, 0.0f, 0xff080808);
    const gfx3d_vertex_t d = vertex(2.0f, 18.0f, 0.0f, 0xff080808);
    unsigned int         covered;

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.blend     = 1;
    st.blend_src = GFX3D_BLEND_ONE;
    st.blend_dst = GFX3D_BLEND_ONE;
    covered      = gfx3d_draw_triangle(&mem, &st, &a, &b, &c, 0.5f) + gfx3d_draw_triangle(&mem, &st, &a, &c, &d, 0.5f);
    CHECK(covered == 16 * 16);
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++)
            CHECK(pixel(x, y) == (((x >= 2) && (x < 18) && (y >= 2) && (y < 18)) ? 0x0841 : 0));
}

/* A square of 16 x 16 pixels at (x, 0) and depth z, as two triangles. */
static void
square_16(gfx3d_renderer_t *renderer, const gfx3d_state_t *st, float x, float z)
{
    const gfx3d_vertex_t v[4] = { vertex(x, 0, z, 0xff00ff00), vertex(x + 16, 0, z, 0xff00ff00), vertex(x, 16, z, 0xff00ff00),
                                  vertex(x + 16, 16, z, 0xff00ff00) };

    gfx3d_draw(renderer, st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_draw(renderer, st, &v[1], &v[3], &v[2], 0.5f);
}

/* A counted draw adds each pixel its tests let through to its renderer's count, written or not, as OpenGL's
   SAMPLES_PASSED counts them (ARB_occlusion_query): of two squares of 16 x 16, the second 8 to the right of the first
   and behind it under LESS, the first adds 256 and the second the 128 left of it; without a depth test every pixel
   counts, also when none is written; a stencil or an alpha test that fails adds none, and so does a draw that is not
   counted; a wide line, drawn in memory, its pixels. set_passed starts the count again from its value. The same on
   one thread and on four, whose counts the synchronize adds up, compiled or not: the span compilers leave a counted
   draw to the interpreter. */
static void
test_count_passed(void)
{
    const gfx3d_vertex_t line[2] = { vertex(2, 20.5f, 0.5f, 0xffffffff), vertex(12, 20.5f, 0.5f, 0xffffffff) };

    for (int threads = 1; threads <= 4; threads += 3) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
        gfx3d_state_t     st;
        gfx3d_state_t     other;

        if (!renderer) {
            CHECK(!"a software renderer");
            return;
        }
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, threads);
        CHECK(gfx3d_renderer_passed(renderer) == 0);
        state_rgb565(&st);
        st.depth_test   = 1;
        st.depth_write  = 1;
        st.depth_func   = GFX3D_CMP_LESS;
        st.count_pixels = 1;
        memset(vram, 0, sizeof(vram));
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < WIDTH; x++)
                gfx3d_store_le(vram + PITCH * HEIGHT + y * PITCH + x * 2, 2, 0xffff);

        square_16(renderer, &st, 0, 0.25f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_renderer_passed(renderer) == 256);
        gfx3d_renderer_set_passed(renderer, 0);
        square_16(renderer, &st, 8, 0.75f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_renderer_passed(renderer) == 128);

        gfx3d_renderer_set_passed(renderer, 1000);
        other                  = st;
        other.depth_test       = 0;
        other.depth_write      = 0;
        other.color_write_mask = 0;
        square_16(renderer, &other, 8, 0.75f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_renderer_passed(renderer) == 1256);

        other            = st;
        other.alpha_test = 1;
        other.alpha_func = GFX3D_CMP_NEVER;
        square_16(renderer, &other, 8, 0.0f);
        other              = st;
        other.count_pixels = 0;
        square_16(renderer, &other, 8, 0.0f);
        other                    = st;
        other.depth_test         = 0;
        other.depth_bits         = 24;
        other.depth_shift        = 8;
        other.depth_buffer.pitch = WIDTH * 4;
        other.stencil_test       = 1;
        other.stencil_func       = GFX3D_CMP_NEVER;
        square_16(renderer, &other, 8, 0.0f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_renderer_passed(renderer) == 1256);

        gfx3d_renderer_set_passed(renderer, 0);
        other            = st;
        other.depth_test = 0;
        gfx3d_wide_line(renderer, &other, &line[0], &line[1], 1.0f, 0.5f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_renderer_passed(renderer) == 10);
        gfx3d_renderer_close(renderer);
    }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;
        gfx3d_state_t      st;

        state_rgb565(&st);
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.count_pixels = 1;
        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* Draws square_16 at x and depth z, and checks what the renderer counted against want, then clears the counters. */
static void
counted_square(gfx3d_renderer_t *renderer, const gfx3d_state_t *st, float x, float z, const gfx3d_counters_t *want,
               const char *what)
{
    static const gfx3d_counters_t none;
    gfx3d_counters_t              got;

    square_16(renderer, st, x, z);
    gfx3d_synchronize(renderer);
    gfx3d_renderer_counters(renderer, &got);
    if (memcmp(&got, want, sizeof(got))) {
        fprintf(stderr,
                "%s: walked %llu stippled %llu depth %llu texel keyed %llu masked %llu combine keyed %llu %llu alpha %llu "
                "dest keyed %llu passed %llu\n",
                what, (unsigned long long) got.walked, (unsigned long long) got.stippled, (unsigned long long) got.depth,
                (unsigned long long) got.texel_keyed, (unsigned long long) got.texel_masked,
                (unsigned long long) got.combine_keyed[0], (unsigned long long) got.combine_keyed[1],
                (unsigned long long) got.alpha, (unsigned long long) got.dest_keyed, (unsigned long long) got.passed);
        failures++;
    }
    gfx3d_renderer_set_counters(renderer, &none);
}

/* A counted draw (count_pixels) counts each pixel it walks inside the clip, and each in the first test that drops it,
   in the order stipple, depth or stencil, a texel's key, the texel alpha mask, the combiner's keys in turn, the alpha
   test and the destination key; or as passed. Squares of 16 x 16 pixels: one in front of a cleared depth buffer passes
   256; one behind half of it fails 128 on depth, also when a key would drop them, and the key drops the 128 left; a
   stipple of every other column drops 128 first; the first combine key that matches counts, then the second; a
   texel's key comes before the texel mask; a stencil test that fails counts as depth before an alpha test that fails;
   the destination key. A draw that is not counted counts nothing. The same on one thread and four, compiled or not:
   the span compilers leave a counted draw to the interpreter. */
static void
test_count_pixels(void)
{
    const uint32_t tex = PITCH * 24; /* a row of the colour buffer no square reaches */

    for (int threads = 1; threads <= 4; threads += 3) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
        gfx3d_state_t     st;
        gfx3d_state_t     other;
        gfx3d_counters_t  want;

        if (!renderer) {
            CHECK(!"a software renderer");
            return;
        }
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, threads);
        state_rgb565(&st);
        st.depth_test   = 1;
        st.depth_write  = 1;
        st.depth_func   = GFX3D_CMP_LESS;
        st.count_pixels = 1;
        memset(vram, 0, sizeof(vram));
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < WIDTH; x++)
                gfx3d_store_le(vram + PITCH * HEIGHT + y * PITCH + x * 2, 2, 0xffff);

        memset(&want, 0, sizeof(want));
        want.walked = want.passed = 256;
        counted_square(renderer, &st, 0, 0.25f, &want, "in front");
        want.depth = want.passed = 128;
        counted_square(renderer, &st, 8, 0.75f, &want, "half behind");

        other                             = st;
        other.combine                     = 1;
        other.combiner.color.rgb.a.source = GFX3D_SOURCE_ITERATED;
        other.combiner.key[0].source      = GFX3D_SOURCE_ITERATED;
        other.combiner.key[0].test.func   = GFX3D_CMP_EQUAL;
        other.combiner.key[0].test.mask   = 0;
        other.combiner.key[1]             = other.combiner.key[0];
        want.passed                       = 0;
        want.combine_keyed[0]             = 128;
        counted_square(renderer, &other, 8, 0.5f, &want, "half behind, keyed");
        other.depth_test                = 0;
        other.combiner.key[0].test.func = GFX3D_CMP_NEVER;
        memset(&want, 0, sizeof(want));
        want.walked = want.combine_keyed[1] = 256;
        counted_square(renderer, &other, 8, 0.75f, &want, "the second key");

        other            = st;
        other.depth_test = 0;
        other.stipple    = 1;
        for (int r = 0; r < 32; r++)
            other.stipple_pattern[r] = 0xaaaaaaaau;
        other.alpha_test = 1;
        other.alpha_func = GFX3D_CMP_NEVER;
        memset(&want, 0, sizeof(want));
        want.walked   = 256;
        want.stippled = want.alpha = 128;
        counted_square(renderer, &other, 8, 0.75f, &want, "stippled, alpha");

        other                    = st;
        other.depth_test         = 0;
        other.depth_bits         = 24;
        other.depth_shift        = 8;
        other.depth_buffer.pitch = WIDTH * 4;
        other.stencil_test       = 1;
        other.stencil_func       = GFX3D_CMP_NEVER;
        other.alpha_test         = 1;
        other.alpha_func         = GFX3D_CMP_NEVER;
        memset(&want, 0, sizeof(want));
        want.walked = want.depth = 256;
        counted_square(renderer, &other, 8, 0.0f, &want, "stencil");

        other               = st;
        other.depth_test    = 0;
        other.dest_key.mode = GFX3D_KEY_EQUAL;
        other.dest_key.mask = 0;
        memset(&want, 0, sizeof(want));
        want.walked = want.dest_keyed = 256;
        counted_square(renderer, &other, 8, 0.0f, &want, "destination key");

        for (int i = 0; i < 16; i++)
            gfx3d_store_le(vram + tex + i * 4, 4, 0x80404040); /* alpha's low bit clear */
        other                  = st;
        other.depth_test       = 0;
        other.textures         = 1;
        other.texture_function = GFX3D_TEX_REPLACE;
        small_texture(&other.texture[0], tex);
        other.texture[0].format = GFX3D_FMT_ARGB8888;
        other.texel_alpha_mask  = GFX3D_TEXEL_ALPHA_CUT;
        memset(&want, 0, sizeof(want));
        want.walked = want.texel_masked = 256;
        counted_square(renderer, &other, 8, 0.0f, &want, "texel mask");
        other.texture[0].key[0].func = GFX3D_CMP_ALWAYS;
        want.texel_masked            = 0;
        want.texel_keyed             = 256;
        counted_square(renderer, &other, 8, 0.0f, &want, "texel key");

        other              = st;
        other.count_pixels = 0;
        memset(&want, 0, sizeof(want));
        counted_square(renderer, &other, 8, 0.0f, &want, "uncounted");
        gfx3d_renderer_close(renderer);
    }
}

/* The nearer of two overlapping triangles stays, whichever is drawn first. */
static void
test_depth_keeps_nearer(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t near[3] = { vertex(0, 0, 0.25f, 0xffff0000), vertex(32, 0, 0.25f, 0xffff0000), vertex(0, 32, 0.25f, 0xffff0000) };
    const gfx3d_vertex_t far[3]  = { vertex(0, 0, 0.75f, 0xff0000ff), vertex(32, 0, 0.75f, 0xff0000ff), vertex(0, 32, 0.75f, 0xff0000ff) };

    state_rgb565(&st);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    for (int order = 0; order < 2; order++) {
        const gfx3d_vertex_t *first  = order ? far : near;
        const gfx3d_vertex_t *second = order ? near : far;

        memset(vram, 0xff, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &first[0], &first[1], &first[2], 0.5f);
        gfx3d_draw_triangle(&mem, &st, &second[0], &second[1], &second[2], 0.5f);
        CHECK(pixel(4, 4) == 0xf800);
    }
}

/* A 4x1 Y8 map, 10h 20h 30h 40h, its border C0h, past its edges. Mirrored once, texel -2 is texel 1 and texel -6 is
   texel 5, past the map: the edge texel, or the border. Held to the map, a bilinear s of 1 or 2 reads the edge texel
   and the border half each, where a clamp reads the edge texel, and s of -0.25 the border and texel 0; |s| first, s of
   -1 reads the same as 1, and -0.25 texels 0 and 1; a nearest s of 1 or -1 is the clamp's edge texel. Of a map of 3
   texels (clamp_width), texel 5 or -5 mirrored once is texel 2, texel 3 is past the map, and s of 0.75 and 1 held to
   it read texel 2 and the border half each. */
static void
test_wrap_modes(void)
{
    gfx3d_texture_t tex;
    int             keyed;

    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 4; i++)
        vram[i] = (uint8_t) (0x10 * (i + 1)); /* a 4x1 Y8 texture: 10h 20h 30h 40h */
    gfx3d_texture_reset(&tex);
    tex.format     = GFX3D_FMT_Y8;
    tex.log2_width = 2;
    tex.wrap_s     = GFX3D_WRAP_CLAMP;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff404040);
    tex.wrap_s = GFX3D_WRAP_REPEAT;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff202020);
    tex.wrap_s = GFX3D_WRAP_MIRROR;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff303030);

    tex.border_color = 0xffc0c0c0;
    tex.wrap_s       = GFX3D_WRAP_MIRROR_ONCE;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, -2, 0, NULL) == 0xff202020);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, -6, 0, NULL) == 0xff404040);
    tex.wrap_s = GFX3D_WRAP_MIRROR_ONCE_BORDER;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, -2, 0, NULL) == 0xff202020);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, -6, 0, NULL) == 0xffc0c0c0);

    tex.wrap_t     = GFX3D_WRAP_CLAMP;
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    tex.min_filter = GFX3D_FILTER_LINEAR;
    tex.wrap_s     = GFX3D_WRAP_CLAMP;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.0f, 0.5f, 0.0f, &keyed) == 0xff404040);
    tex.wrap_s = GFX3D_WRAP_CLAMP_GL;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.0f, 0.5f, 0.0f, &keyed) == 0xff808080);
    CHECK(gfx3d_sample_texture(&mem, &tex, 2.0f, 0.5f, 0.0f, &keyed) == 0xff808080);
    CHECK(gfx3d_sample_texture(&mem, &tex, -0.25f, 0.5f, 0.0f, &keyed) == 0xff686868);
    tex.wrap_s = GFX3D_WRAP_MIRROR_ONCE_GL;
    CHECK(gfx3d_sample_texture(&mem, &tex, -1.0f, 0.5f, 0.0f, &keyed) == 0xff808080);
    CHECK(gfx3d_sample_texture(&mem, &tex, -0.25f, 0.5f, 0.0f, &keyed) == 0xff181818);
    tex.mag_filter = GFX3D_FILTER_NEAREST;
    tex.min_filter = GFX3D_FILTER_NEAREST;
    CHECK(gfx3d_sample_texture(&mem, &tex, -1.0f, 0.5f, 0.0f, &keyed) == 0xff404040);
    tex.wrap_s = GFX3D_WRAP_CLAMP_GL;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.0f, 0.5f, 0.0f, &keyed) == 0xff404040);

    tex.clamp_width = 3;
    tex.wrap_s      = GFX3D_WRAP_MIRROR_ONCE;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff303030);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, -5, 0, NULL) == 0xff303030);
    tex.wrap_s = GFX3D_WRAP_MIRROR_ONCE_BORDER;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 0, NULL) == 0xffc0c0c0);
    tex.wrap_s     = GFX3D_WRAP_CLAMP_GL;
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    tex.min_filter = GFX3D_FILTER_LINEAR;
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.75f, 0.5f, 0.0f, &keyed) == 0xff787878);
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.0f, 0.5f, 0.0f, &keyed) == 0xff787878);
}

/* The span compilers leave a texture of a wrap past GFX3D_WRAP_MIRROR_COMPLEMENT to the interpreter, on either axis,
   as they take one that repeats. */
static void
test_jit_refuses_wraps(void)
{
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    static const gfx3d_wrap_t wraps[] = { GFX3D_WRAP_MIRROR_ONCE, GFX3D_WRAP_MIRROR_ONCE_BORDER, GFX3D_WRAP_CLAMP_GL,
                                          GFX3D_WRAP_MIRROR_ONCE_GL };
    gfx3d_jit_layout_t        layout;
    gfx3d_state_t             st;

    state_rgb565(&st);
    st.textures = 1;
    small_texture(&st.texture[0], PITCH * HEIGHT);
    CHECK(gfx3d_jit_covered(&st, &layout));
    for (size_t i = 0; i < (sizeof(wraps) / sizeof(wraps[0])); i++) {
        st.texture[0].wrap_s = wraps[i];
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.texture[0].wrap_s = GFX3D_WRAP_REPEAT;
        st.texture[0].wrap_t = wraps[i];
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.texture[0].wrap_t = GFX3D_WRAP_REPEAT;
    }
#endif
}

/* The 3dfx TMU's mirror: in an odd repeat the coordinate s samples as a repeat samples -(floor(4096 s) + 1) / 4096,
   in an even one as a repeat samples s, so a bilinear filter's taps at the mirror's edge are the last texel and the
   first, where a true mirror's are the last twice; the nearest texel is the mirror's, even within the last 4096th of
   the map below a texel's edge, where a complement of s itself would reach the next. */
static void
test_wrap_mirror_complement(void)
{
    static const float odd[]  = { 1.0625f, 1.97f, -0.03f, 3.5f };
    static const float even[] = { 0.0625f, 2.97f, 0.5f };
    gfx3d_texture_t    tex;
    gfx3d_texture_t    repeat;
    int                keyed;
    int                wrong = 0;

    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 4; i++)
        vram[i] = (uint8_t) (0x10 * (i + 1)); /* a 4x1 Y8 texture: 10h 20h 30h 40h */
    gfx3d_texture_reset(&tex);
    tex.format     = GFX3D_FMT_Y8;
    tex.log2_width = 2;
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    tex.min_filter = GFX3D_FILTER_LINEAR;
    tex.wrap_t     = GFX3D_WRAP_CLAMP;
    repeat         = tex;
    tex.wrap_s     = GFX3D_WRAP_MIRROR_COMPLEMENT;
    repeat.wrap_s  = GFX3D_WRAP_REPEAT;
    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++)
        wrong += gfx3d_sample_texture(&mem, &tex, odd[i], 0.5f, 0.0f, &keyed)
            != gfx3d_sample_texture(&mem, &repeat, -(floorf(odd[i] * 4096.0f) + 1.0f) / 4096.0f, 0.5f, 0.0f, &keyed);
    for (size_t i = 0; i < sizeof(even) / sizeof(even[0]); i++)
        wrong += gfx3d_sample_texture(&mem, &tex, even[i], 0.5f, 0.0f, &keyed) != gfx3d_sample_texture(&mem, &repeat, even[i], 0.5f, 0.0f, &keyed);
    CHECK(wrong == 0);
    /* at 1.0625, -1.0625 - 1/4096 in texels -4.25 less a half: the last texel and the first, unlike a true mirror */
    repeat.wrap_s = GFX3D_WRAP_MIRROR;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.0625f, 0.5f, 0.0f, &keyed) != gfx3d_sample_texture(&mem, &repeat, 1.0625f, 0.5f, 0.0f, &keyed));
    /* nearest: texel 2.9995 of the second repeat, within a 4096th of the map below texel 3, is the mirror's texel 1 */
    tex.mag_filter    = GFX3D_FILTER_NEAREST;
    tex.min_filter    = GFX3D_FILTER_NEAREST;
    repeat.mag_filter = GFX3D_FILTER_NEAREST;
    repeat.min_filter = GFX3D_FILTER_NEAREST;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.749875f, 0.5f, 0.0f, &keyed) == gfx3d_sample_texture(&mem, &repeat, 1.749875f, 0.5f, 0.0f, &keyed));
}

static void
test_rgb565_round_trip(void)
{
    for (uint32_t p = 0; p < 0x10000; p += 0x0101)
        CHECK(gfx3d_pack_color(GFX3D_FMT_RGB565, gfx3d_unpack_color(GFX3D_FMT_RGB565, p, NULL)) == p);
}

static void
test_fill(void)
{
    const gfx3d_fill_t fill = { .buffer = { .pitch = PITCH }, .bytes = 2, .left = 3, .top = 1, .right = 5, .bottom = 3, .value = 0x1234 };

    memset(vram, 0, sizeof(vram));
    gfx3d_fill_memory(&mem, &fill);
    CHECK((pixel(3, 1) == 0x1234) && (pixel(4, 2) == 0x1234));
    CHECK((pixel(2, 1) == 0) && (pixel(5, 1) == 0) && (pixel(3, 0) == 0) && (pixel(3, 3) == 0));
}

/* A backend this build lacks falls back to software, which draws what the software pipeline draws. */
/* Tiles of 128 bytes by 32 rows, two to a band: pixels go to their tiles, and a fill to the pixels in them. */
static void
test_tiled_buffer(void)
{
    static uint8_t       tiled[3 * 8192];
    const gfx3d_memory_t tmem  = { tiled, sizeof(tiled) };
    const gfx3d_buffer_t b     = { .offset = 16, .pitch = 8192, .layout = GFX3D_LAYOUT_TILES, .log2_tile_width = 7, .log2_tile_height = 5 };
    const gfx3d_fill_t   fill  = { .buffer = b, .bytes = 2, .left = 60, .top = 30, .right = 70, .bottom = 34, .value = 0x5a5a };
    int                  count = 0;

    CHECK(gfx3d_address(&b, 0, 1, 2) == (16 + 128));
    CHECK(gfx3d_address(&b, 64, 0, 2) == (16 + 4096));
    CHECK(gfx3d_address(&b, 70, 33, 2) == (16 + 8192 + 128 + 4096 + 12));
    CHECK(gfx3d_run(&b, 60, 100, 2) == 4);
    CHECK(gfx3d_run(&b, 64, 70, 2) == 6);

    memset(tiled, 0, sizeof(tiled));
    gfx3d_fill_memory(&tmem, &fill);
    for (int y = fill.top; y < fill.bottom; y++)
        for (int x = fill.left; x < fill.right; x++)
            CHECK(tiled[gfx3d_address(&b, x, y, 2)] == 0x5a);
    for (size_t i = 0; i < sizeof(tiled); i++)
        count += tiled[i] == 0x5a;
    CHECK(count == (2 * 10 * 4));
}

/* Where byte a of a paged memory lies, as gfx3d_memory_t says: in its page, the offset's bits its entry's low bits
   name flipped. */
static uint32_t
paged_byte(const uint32_t *pages, unsigned int shift, uint32_t a)
{
    const uint32_t mask = (1u << shift) - 1;
    const uint32_t e    = pages[a >> shift];

    return (e & ~mask) + ((a & mask) ^ (e & mask));
}

/* A fill in a memory of 256-byte pages in a shuffled order, the odd ones swapping the 16-byte halves of every 32
   bytes, stores what it stores in flat memory, page by page, pixels of 3 bytes across the pages' and halves' edges
   too, and nothing past the memory's end. */
/* The seeded steps of test_fill_paged. */
static uint32_t
fill_random(uint32_t *seed)
{
    *seed = *seed * 1103515245u + 12345u;
    return *seed >> 8;
}

static void
test_fill_paged(void)
{
    static uint8_t       flat[1 << 14];
    static uint8_t       paged[1 << 14];
    static uint32_t      page_at[(1 << 14) >> 8];
    const gfx3d_memory_t flat_mem  = { flat, sizeof(flat) - 100 };
    const gfx3d_memory_t paged_mem = { paged, sizeof(paged) - 100, page_at, 8, NULL, NULL };
    uint32_t             seed      = 77;

    for (uint32_t p = 0; p < ((1 << 14) >> 8); p++)
        page_at[p] = (((p * 37u) % ((1 << 14) >> 8)) << 8) | ((p & 1) << 4);
    for (int n = 0; n < 200; n++) {
        gfx3d_fill_t fill;
        int          same = 1;

        memset(&fill, 0, sizeof(fill));
        fill.bytes         = 1 + fill_random(&seed) % 4;
        fill.buffer.pitch  = 200 + fill_random(&seed) % 300;
        fill.buffer.offset = fill_random(&seed) % 512;
        fill.left          = (int) (fill_random(&seed) % 40);
        fill.top           = (int) (fill_random(&seed) % 20);
        fill.right         = fill.left + (int) (fill_random(&seed) % 60);
        fill.bottom        = fill.top + (int) (fill_random(&seed) % 50);
        fill.value         = fill_random(&seed);
        for (size_t i = 0; i < sizeof(flat); i++)
            flat[i] = (uint8_t) (i * 13);
        for (uint32_t a = 0; a < sizeof(flat); a++)
            paged[paged_byte(page_at, 8, a)] = flat[a];
        gfx3d_fill_memory(&flat_mem, &fill);
        gfx3d_fill_memory(&paged_mem, &fill);
        for (uint32_t a = 0; a < sizeof(flat); a++)
            same = same && (paged[paged_byte(page_at, 8, a)] == flat[a]);
        CHECK(same);
    }
}

/* A fill past the end of the memory writes nothing beyond it. */
static void
test_fill_stays_in_memory(void)
{
    static uint8_t       backing[80];
    const gfx3d_memory_t small = { backing, 64 };
    const gfx3d_fill_t   fill  = { .buffer = { .pitch = 16 }, .bytes = 2, .left = 0, .top = 3, .right = 8, .bottom = 5, .value = 0xabcd };

    memset(backing, 0, sizeof(backing));
    gfx3d_fill_memory(&small, &fill);
    CHECK((backing[48] == 0xcd) && (backing[63] == 0xab));
    for (size_t i = 64; i < sizeof(backing); i++)
        CHECK(backing[i] == 0);
}

static void
test_renderer_software(void)
{
    static uint8_t       expected[sizeof(vram)];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(1, 1, 0, 0xff00ff00), vertex(30, 4, 0, 0xffff0000), vertex(6, 29, 0, 0xff0000ff) };

    CHECK(renderer && (gfx3d_renderer_backend(renderer) == GFX3D_BACKEND_SOFTWARE));
    CHECK(gfx3d_backend_named("vulkan") == GFX3D_BACKEND_VULKAN);
    CHECK(gfx3d_backend_named("metal") == GFX3D_BACKEND_METAL);
    CHECK(gfx3d_backend_named("auto") == GFX3D_BACKEND_AUTO);
    CHECK(gfx3d_backend_named("bogus") == GFX3D_BACKEND_AUTO);
    if (!renderer)
        return;
    state_rgb565(&st);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(expected, vram, sizeof(vram));
    memset(vram, 0, sizeof(vram));
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_synchronize(renderer);
    CHECK(!gfx3d_deferred(renderer));
    CHECK(!memcmp(vram, expected, sizeof(vram)));
    gfx3d_renderer_close(renderer);
}

/* A fill through a renderer always draws: on one thread and among the triangles four threads hold, over bytes
   they draw, it lands after them, and a buffer in memory of its own is filled at once. */
static void
test_renderer_fill(void)
{
    static uint8_t       expected[sizeof(vram)];
    static uint8_t       own[PITCH * 4];
    const gfx3d_memory_t own_mem = { own, sizeof(own) };
    const gfx3d_vertex_t v[3]    = { vertex(1, 1, 0, 0xff00ff00), vertex(30, 4, 0, 0xffff0000), vertex(6, 29, 0, 0xff0000ff) };
    gfx3d_fill_t         fill    = { .buffer = { .pitch = PITCH }, .bytes = 2, .left = 3, .top = 2, .right = 20, .bottom = 9, .value = 0x1234 };
    gfx3d_state_t        st;

    state_rgb565(&st);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_fill_memory(&mem, &fill);
    memcpy(expected, vram, sizeof(vram));
    for (int threads = 1; threads <= 4; threads += 3) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
        int               taken;

        CHECK(renderer != NULL);
        if (!renderer)
            return;
        gfx3d_renderer_set_threads(renderer, threads);
        memset(vram, 0, sizeof(vram));
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        taken = gfx3d_fill(renderer, &fill);
        CHECK((taken == GFX3D_BLIT_HELD) || (taken == GFX3D_BLIT_LANDED));
        gfx3d_synchronize(renderer);
        CHECK(!memcmp(vram, expected, sizeof(vram)));

        memset(own, 0, sizeof(own));
        fill.buffer.memory = &own_mem;
        fill.top           = 1;
        fill.bottom        = 3;
        CHECK(gfx3d_fill(renderer, &fill) == GFX3D_BLIT_LANDED);
        CHECK((own[PITCH + 6] == 0x34) && (own[2 * PITCH + 39] == 0x12) && !own[3 * PITCH + 6]);
        CHECK(!memcmp(vram, expected, sizeof(vram)));
        fill.buffer.memory = NULL;
        fill.top           = 2;
        fill.bottom        = 9;
        gfx3d_renderer_close(renderer);
    }
}

/* A textured, depth-tested, Gouraud-shaded triangle somewhere on the target, from a seeded generator. */
static void
random_triangle(uint32_t *seed, gfx3d_vertex_t v[3])
{
    for (int i = 0; i < 3; i++) {
        *seed              = *seed * 1103515245u + 12345u;
        v[i]               = vertex((float) ((*seed >> 8) % (WIDTH * 4)) / 4.0f - 2.0f, (float) ((*seed >> 16) % (HEIGHT * 4)) / 4.0f - 2.0f,
                                    (float) ((*seed >> 4) & 0xff) / 255.0f, 0xff000000 | (*seed * 2654435761u >> 8));
        v[i].attr.tex[0].s = (float) (*seed & 0xff) / 64.0f;
        v[i].attr.tex[0].t = (float) ((*seed >> 24) & 0xff) / 64.0f;
    }
}

/* A state drawing to the colour buffer with depth, sampling the 4x4 RGB565 texture at offset. */
static void
textured_state(gfx3d_state_t *st, uint32_t offset)
{
    state_rgb565(st);
    st->depth_test                 = 1;
    st->depth_write                = 1;
    st->depth_func                 = GFX3D_CMP_LESS_EQUAL;
    st->gouraud                    = 1;
    st->textures                   = 1;
    st->texture[0].log2_width      = 2;
    st->texture[0].log2_height     = 2;
    st->texture[0].level_offset[0] = offset;
    st->texture[0].mag_filter      = GFX3D_FILTER_LINEAR;
    st->texture[0].min_filter      = GFX3D_FILTER_LINEAR;
    st->texture_function           = GFX3D_TEX_MODULATE;
}

/* What a draw covers, counted without drawing, is what drawing it covers: random triangles and lines, with and
   without clip rectangles; and its bytes are its fragments' reads and writes as its state has them. */
static void
test_coverage(void)
{
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_vertex_t    v[3];
    gfx3d_fill_t      fill;
    uint32_t          seed = 21;

    if (!renderer)
        return;
    gfx3d_renderer_set_coverage(renderer, 1);
    textured_state(&st, sizeof(vram) - 32);
    for (int i = 0; i < 200; i++) {
        gfx3d_coverage_t c;

        st.clip_rects           = (i & 1) ? 2 : 0;
        st.clip_rect[0].left    = 4;
        st.clip_rect[0].top     = 2;
        st.clip_rect[0].right   = 24;
        st.clip_rect[0].bottom  = 30;
        st.clip_rect[1].left    = 10;
        st.clip_rect[1].top     = 8;
        st.clip_rect[1].right   = 14;
        st.clip_rect[1].bottom  = 12;
        st.clip_rect[1].exclude = 1;
        random_triangle(&seed, v);
        c = gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        if (c.fragments != gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f)) {
            CHECK(!"a triangle's coverage differs from what it draws");
            break;
        }
        CHECK(c.bytes == c.fragments * (2 + 2 * 2 + 2)); /* colour, depth read and written, a texel */
        c = gfx3d_line(renderer, &st, &v[0], &v[1], i & 2, 0.5f);
        if (c.fragments != gfx3d_draw_line(&mem, &st, &v[0], &v[1], i & 2, 0.5f)) {
            CHECK(!"a line's coverage differs from what it draws");
            break;
        }
    }
    gfx3d_renderer_close(renderer);

    st.blend       = 1;
    st.depth_write = 0;
    st.textures    = 0;
    CHECK(gfx3d_coverage_of(&st, 10).bytes == 10 * (2 * 2 + 2));
    memset(&fill, 0, sizeof(fill));
    fill.bytes  = 4;
    fill.left   = 2;
    fill.top    = 3;
    fill.right  = 12;
    fill.bottom = 5;
    CHECK((gfx3d_fill_coverage(&fill).fragments == 20) && (gfx3d_fill_coverage(&fill).bytes == 80));
}

/* What a guard told its owner. */
typedef struct guard_log_t {
    uint32_t lo, hi; /* the colour bytes told drawn, together */
    int      told;
    int      holding;
    int      changes;
} guard_log_t;

static void
guard_drawn(void *priv, uint32_t offset, uint32_t size)
{
    guard_log_t *log = (guard_log_t *) priv;

    log->lo = (!log->told || (offset < log->lo)) ? offset : log->lo;
    log->hi = (!log->told || ((offset + size) > log->hi)) ? (offset + size) : log->hi;
    log->told++;
}

static void
guard_holding(void *priv, int holding)
{
    guard_log_t *log = (guard_log_t *) priv;

    log->holding = holding;
    log->changes++;
}

/* A guard over a renderer drawing on four threads: a draw it holds back makes the CPU's accesses wait, and an
   access outside its buffers' clip rows passes; one inside puts it in memory and tells its rows drawn; untracked,
   accesses pass and a synchronize tells; with a lock, the same. */
static void
test_guard(void)
{
    const gfx3d_vertex_t v[3] = { vertex(2, 4, 0.0f, 0xffffffff), vertex(28, 4, 0.0f, 0xffffffff),
                                  vertex(2, 12, 0.0f, 0xffffffff) };

    for (int mode = GFX3D_GUARD_UNTRACKED; mode <= GFX3D_GUARD_OTHER_THREAD; mode++) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
        guard_log_t       log;
        gfx3d_guard_t    *guard;
        gfx3d_state_t     st;

        if (!renderer)
            continue;
        gfx3d_renderer_set_threads(renderer, 4);
        guard = gfx3d_guard_create(renderer, (gfx3d_guard_mode_t) mode, guard_drawn, guard_holding, &log);
        CHECK(guard != NULL);
        if (!guard)
            continue;
        memset(&log, 0, sizeof(log));
        memset(vram, 0, sizeof(vram));
        state_rgb565(&st);
        st.clip_bottom = 16;
        gfx3d_guard_take(guard);
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_guard_drew(guard, &st, 3, 13);
        gfx3d_guard_give(guard);
        if (!gfx3d_guard_holds(guard)) { /* no worker threads on this host */
            gfx3d_guard_close(guard);
            gfx3d_renderer_close(renderer);
            continue;
        }
        CHECK(log.holding == (mode != GFX3D_GUARD_UNTRACKED));
        gfx3d_guard_cpu_access(guard, 20 * PITCH, 2); /* row 20, past the clip */
        CHECK(gfx3d_guard_holds(guard) && !log.told);
        gfx3d_guard_cpu_access(guard, 8 * PITCH + 8, 2);
        if (mode == GFX3D_GUARD_UNTRACKED) {
            CHECK(gfx3d_guard_holds(guard) && !log.told);
            gfx3d_guard_synchronize(guard);
        }
        CHECK(!gfx3d_guard_holds(guard) && (pixel(4, 8) == 0xffff));
        CHECK(log.told && (log.lo == 3 * PITCH) && (log.hi == 14 * PITCH));
        CHECK(!log.holding && (log.changes == ((mode == GFX3D_GUARD_UNTRACKED) ? 0 : 2)));

        /* a blit's rows told drawn */
        {
            const gfx3d_blit_rect_t rect = { 2, 20, 30, 24, 0, 0 };
            gfx3d_blit_t            op;

            gfx3d_blit_reset(&op);
            op.dst.buffer     = st.color_buffer;
            op.outcome[0].rop = 0xff;
            op.rects          = &rect;
            op.rect_count     = 1;
            memset(&log, 0, sizeof(log));
            gfx3d_blit(renderer, &op);
            gfx3d_guard_blitted(guard, &op, NULL);
            CHECK(log.told && (log.lo == (20 * PITCH + 4)) && (log.hi == (23 * PITCH + 60)));
        }
        gfx3d_guard_close(guard);
        gfx3d_renderer_close(renderer);
    }
}

/* A 4x4 RGB565 environment map at env, texel (u, v) of red u + 1 and green v + 1, and a 4x4 DUDV88 bump map at map
   of du and dv on every texel but (2, 2), which holds du0 and dv0. */
static void
bump_maps(uint32_t env, uint32_t map, int du, int dv, int du0, int dv0)
{
    for (int v = 0; v < 4; v++)
        for (int u = 0; u < 4; u++) {
            const uint16_t c = (uint16_t) (((u + 1) << 11) | ((v + 1) << 5));
            const uint32_t o = (uint32_t) (v * 4 + u) * 2;

            vram[env + o]     = (uint8_t) c;
            vram[env + o + 1] = (uint8_t) (c >> 8);
            vram[map + o]     = (uint8_t) (((u != 2) || (v != 2)) ? du : du0);
            vram[map + o + 1] = (uint8_t) (((u != 2) || (v != 2)) ? dv : dv0);
        }
}

/* The environment map's colour at texel (u, v), wrapped. */
static uint16_t
env_texel(int u, int v)
{
    return (uint16_t) ((((u & 3) + 1) << 11) | (((v & 3) + 1) << 5));
}

/* Draws a 16x16 square with slot 0's coordinates 0-1 across it and slot 1's the same, or (0.6, 0.6), texel (2, 2)
   of a 4x4 map, at every corner under fixed; slot 1's w is q. */
static void
draw_square(const gfx3d_state_t *st, int fixed, float q)
{
    gfx3d_vertex_t v[4];

    for (int i = 0; i < 4; i++) {
        v[i]               = vertex((float) ((i & 1) * 16), (float) ((i >> 1) * 16), 0.0f, 0xffffffff);
        v[i].attr.tex[0].s = (float) (i & 1);
        v[i].attr.tex[0].t = (float) (i >> 1);
        v[i].attr.tex[1].s = fixed ? 0.6f : v[i].attr.tex[0].s;
        v[i].attr.tex[1].t = fixed ? 0.6f : v[i].attr.tex[0].t;
        v[i].attr.tex[1].w = q;
    }
    gfx3d_draw_triangle(&mem, st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_draw_triangle(&mem, st, &v[1], &v[3], &v[2], 0.5f);
}

/* A triangle's planes take each vertex's own attributes: flat shading the first vertex's colour, whatever the others',
   and perspective a stage's s and t over a w of its own plane, so coordinates the same at every vertex sample one
   texel however w varies across the triangle. */
static void
test_triangle_planes(void)
{
    const uint32_t env = 2048;
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3]  = { vertex(0, 0, 0.0f, 0xffff0000), vertex(16, 0, 0.0f, 0xff00ff00), vertex(0, 16, 0.0f, 0xff0000ff) };
    int            wrong = 0;

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.clip_bottom = 16;
    st.gouraud     = 0;
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(pixel(4, 4) == 0xf800);

    bump_maps(env, env + 64, 0, 0, 0, 0);
    st.gouraud          = 1;
    st.textures         = 1;
    st.perspective      = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    small_texture(&st.texture[0], env);
    for (int i = 0; i < 3; i++) {
        v[i].attr.tex[0].w = (float) (1 << i);
        v[i].attr.tex[0].s = 0.6f; /* texel (2, 2) */
        v[i].attr.tex[0].t = 0.6f;
    }
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    for (int y = 0; y < 14; y++)
        for (int x = 0; x < 14 - y; x++)
            wrong += pixel(x, y) != env_texel(2, 2);
    CHECK(!wrong);
}

/* A DUDV88 texel reads as du + 128 on red and dv + 128 on green, blue and alpha FFh. */
static void
test_dudv88_texel(void)
{
    const uint32_t tex = 2048;
    gfx3d_state_t  st;

    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 16; i++) {
        vram[tex + i * 2]     = 0x40; /* du 64 */
        vram[tex + i * 2 + 1] = 0xc0; /* dv -64 */
    }
    state_rgb565(&st);
    st.clip_bottom      = 16;
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    small_texture(&st.texture[0], tex);
    st.texture[0].format = GFX3D_FMT_DUDV88;
    draw_square(&st, 0, 1.0f);
    CHECK(gfx3d_bytes_per_pixel(GFX3D_FMT_DUDV88) == 2);
    CHECK(pixel(5, 5) == (((0xc0 >> 3) << 11) | ((0x40 >> 2) << 5) | 0x1f));
}

/* RGBA8888, ARGB8888 rotated right by 8: a texel of 11223344h reads ARGB 44112233h; a target of it stores ARGB
   44112233h as 11223344h, and 01010101h added over that as 12233445h. Drawn by the interpreter and the span compiler,
   which decodes the texel itself, on one thread and on four. */
static void
test_rgba8888(void)
{
    const uint32_t    tex      = 2048;
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     textured;
    gfx3d_state_t     target;

    CHECK(gfx3d_bytes_per_pixel(GFX3D_FMT_RGBA8888) == 4);
    CHECK(gfx3d_format_has_alpha(GFX3D_FMT_RGBA8888));
    CHECK(gfx3d_unpack_color(GFX3D_FMT_RGBA8888, 0x11223344, NULL) == 0x44112233);
    CHECK(gfx3d_pack_color(GFX3D_FMT_RGBA8888, 0x44112233) == 0x11223344);
    if (!renderer) {
        CHECK(!"a software renderer");
        return;
    }
    state_rgb565(&textured);
    textured.color_format     = GFX3D_FMT_ARGB8888;
    textured.clip_right       = PITCH / 4;
    textured.clip_bottom      = 16;
    textured.textures         = 1;
    textured.texture_function = GFX3D_TEX_REPLACE;
    small_texture(&textured.texture[0], tex);
    textured.texture[0].format = GFX3D_FMT_RGBA8888;
    target                     = textured;
    target.color_format        = GFX3D_FMT_RGBA8888;
    target.textures            = 0;
    target.gouraud             = 0;

    for (int pass = 0; pass < 3; pass++) {
        gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0x44112233), vertex(8, 0, 0, 0x44112233), vertex(0, 8, 0, 0x44112233) };

        gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        v[1].attr.tex[0].s = 1.0f;
        v[2].attr.tex[0].t = 1.0f;
        memset(vram, 0, sizeof(vram));
        for (int i = 0; i < 16; i++)
            gfx3d_store_le(vram + tex + i * 4, 4, 0x11223344);
        gfx3d_draw(renderer, &textured, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_load_le(vram + PITCH + 4, 4) == 0x44112233);

        target.blend = 0;
        gfx3d_draw(renderer, &target, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_load_le(vram + PITCH + 4, 4) == 0x11223344);
        target.blend     = 1;
        target.blend_src = GFX3D_BLEND_ONE;
        target.blend_dst = GFX3D_BLEND_ONE;
        v[0]             = vertex(0, 0, 0, 0x01010101);
        gfx3d_draw(renderer, &target, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_synchronize(renderer);
        CHECK(gfx3d_load_le(vram + PITCH + 4, 4) == 0x12233445);
    }
    gfx3d_renderer_close(renderer);

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(gfx3d_jit_covered(&textured, &layout) && gfx3d_jit_stage_inline(&textured, 0));
        CHECK(gfx3d_jit_covered(&target, &layout));
    }
#endif
}

/* Bump mapping moves stage 0's coordinates by the matrix times the map's du and dv over 128 before it samples: the
   environment map shows moved by whole texels. The map samples at slot 1's coordinates, which no stage draws with;
   held at texel (2, 2) there, every pixel moves by that texel's du. Those coordinates go through perspective as a
   stage's do, so a w of 2 at every corner draws as 1. The span compiler leaves the draw to the interpreter, and its
   footprint holds the map and its coverage the map's texel. */
static void
test_bump_moves_coordinates(void)
{
    static const struct {
        int   du, dv, du0, dv0;
        float m[2][2];
        int   fixed;  /* slot 1 at texel (2, 2) everywhere */
        float q;      /* slot 1's w */
        int   mu, mv; /* texels the environment map moves by */
    } cases[] = {
        { 64,  0,  64,  0,  { { 1, 0 }, { 0, 1 } }, 0, 1, 2,  0 }, /* du 0.5 along s */
        { -64, 0,  -64, 0,  { { 1, 0 }, { 0, 1 } }, 0, 1, -2, 0 }, /* du -0.5 */
        { 0,   64, 0,   64, { { 0, 1 }, { 0, 0 } }, 0, 1, 2,  0 }, /* dv onto s */
        { 64,  0,  64,  0,  { { 0, 0 }, { 1, 0 } }, 0, 1, 0,  2 }, /* du onto t */
        { 0,   64, 0,   64, { { 0, 0 }, { 0, 1 } }, 0, 1, 0,  2 }, /* dv along t */
        { 32,  0,  32,  0,  { { 2, 0 }, { 0, 0 } }, 0, 1, 2,  0 }, /* du 0.25 doubled */
        { 0,   0,  64,  0,  { { 1, 0 }, { 0, 1 } }, 1, 1, 2,  0 }, /* the map at slot 1, held on texel (2, 2) */
        { 0,   0,  64,  0,  { { 1, 0 }, { 0, 1 } }, 1, 2, 2,  0 }, /* the same at a w of 2 */
    };
    const uint32_t env = 2048;
    const uint32_t map = 2048 + 64;
    gfx3d_state_t  st;

    for (unsigned int k = 0; k <= sizeof(cases) / sizeof(cases[0]); k++) {
        const int off   = k == sizeof(cases) / sizeof(cases[0]); /* the first case with the bump off */
        const int c     = off ? 0 : (int) k;
        int       wrong = 0;

        memset(vram, 0, sizeof(vram));
        bump_maps(env, map, cases[c].du, cases[c].dv, cases[c].du0, cases[c].dv0);
        state_rgb565(&st);
        st.clip_bottom      = 16;
        st.textures         = 1;
        st.texture_function = GFX3D_TEX_REPLACE;
        small_texture(&st.texture[0], env);
        st.bump.enable = !off;
        st.bump.target = 0;
        st.bump.coord  = 1;
        memcpy(st.bump.matrix, cases[c].m, sizeof(st.bump.matrix));
        small_texture(&st.bump.map, map);
        st.bump.map.format = GFX3D_FMT_DUDV88;
        draw_square(&st, cases[c].fixed, cases[c].q);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                const int mu = off ? 0 : cases[c].mu;
                const int mv = off ? 0 : cases[c].mv;

                wrong += pixel(x, y) != env_texel((x >> 2) + mu, (y >> 2) + mv);
            }
        CHECK(!wrong);
    }

    {
        gfx3d_extent_t writes[2];
        gfx3d_extent_t reads[GFX3D_DRAW_READS];
        unsigned int   nreads = 0;
        int            held   = 0;

        st.bump.enable = 1;
        gfx3d_draw_footprint(&st, sizeof(vram), 0, 0, 15, 15, writes, reads, &nreads);
        for (unsigned int i = 0; i < nreads; i++)
            held |= (reads[i].offset <= map) && ((reads[i].offset + reads[i].size) >= (map + 32));
        CHECK(held);
        CHECK(gfx3d_coverage_of(&st, 1).bytes == 2 + 2 + 2); /* colour, the stage's texel, the map's */
    }
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* A guard over a renderer whose held draws read their textures' bytes as they are drawn: a CPU access to a texture a
   held draw samples, outside its buffers' rows, puts the draw in memory first, so a store after it changes no pixel
   drawn before; an access past both passes. A bump map is such a texture. */
static void
test_guard_sampled(void)
{
    const gfx3d_vertex_t v[3]     = { vertex(0, 0, 0.0f, 0xffffffff), vertex(16, 0, 0.0f, 0xffffffff),
                                      vertex(0, 16, 0.0f, 0xffffffff) };
    const uint32_t       tex      = 20 * PITCH; /* a 4x4 RGB565 texture on row 20, past the clip */
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_guard_t       *guard;
    gfx3d_state_t        st;
    gfx3d_vertex_t       moved[3];

    if (!renderer)
        return;
    gfx3d_renderer_set_threads(renderer, 4);
    guard = gfx3d_guard_create(renderer, GFX3D_GUARD_SAME_THREAD, NULL, NULL, NULL);
    CHECK(guard != NULL);
    if (!guard) {
        gfx3d_renderer_close(renderer);
        return;
    }
    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 16; i++) {
        vram[tex + i * 2]     = 0xe0; /* green, 07E0h */
        vram[tex + i * 2 + 1] = 0x07;
    }
    state_rgb565(&st);
    st.clip_bottom      = 16;
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_MODULATE;
    small_texture(&st.texture[0], tex);
    gfx3d_guard_take(guard);
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_guard_drew(guard, &st, 0, 15);
    gfx3d_guard_give(guard);
    if (gfx3d_guard_holds(guard)) { /* worker threads on this host */
        gfx3d_guard_cpu_access(guard, 28 * PITCH, 2);
        CHECK(gfx3d_guard_holds(guard));
        gfx3d_guard_cpu_access(guard, tex, 32);
        CHECK(!gfx3d_guard_holds(guard));
        for (int i = 0; i < 16; i++) {
            vram[tex + i * 2]     = 0x00; /* red, F800h */
            vram[tex + i * 2 + 1] = 0xf8;
        }
        gfx3d_guard_synchronize(guard);
        CHECK(pixel(2, 2) == 0x07e0);

        /* the environment map at tex moved two texels by the bump map's du of 0.5 on row 24 */
        for (int i = 0; i < 3; i++) {
            moved[i]               = v[i];
            moved[i].attr.tex[0].s = moved[i].x / 16.0f;
            moved[i].attr.tex[0].t = moved[i].y / 16.0f;
        }
        bump_maps(tex, 24 * PITCH, 64, 0, 64, 0);
        st.texture_function  = GFX3D_TEX_REPLACE;
        st.bump.enable       = 1;
        st.bump.matrix[0][0] = 1.0f;
        st.bump.matrix[1][1] = 1.0f;
        small_texture(&st.bump.map, 24 * PITCH);
        st.bump.map.format = GFX3D_FMT_DUDV88;
        gfx3d_guard_take(guard);
        gfx3d_draw(renderer, &st, &moved[0], &moved[1], &moved[2], 0.5f);
        gfx3d_guard_drew(guard, &st, 0, 15);
        gfx3d_guard_give(guard);
        CHECK(gfx3d_guard_holds(guard));
        gfx3d_guard_cpu_access(guard, 28 * PITCH, 2);
        CHECK(gfx3d_guard_holds(guard));
        gfx3d_guard_cpu_access(guard, 24 * PITCH, 32);
        CHECK(!gfx3d_guard_holds(guard));
        memset(&vram[24 * PITCH], 0, 32);
        gfx3d_guard_synchronize(guard);
        CHECK(pixel(2, 2) == env_texel(2, 0));
    }
    gfx3d_guard_close(guard);
    gfx3d_renderer_close(renderer);
}

/* A guard keeps the bytes held draws write apart from those they only read: a read of a texture a held draw samples
   leaves it held, as does an access between the colour rows and the texture, as a chip's vertices between its
   buffers and its textures; a read of a row it draws puts it in memory first, and a store to the texture does too.
   Once nothing is held, draws after forget what those before read: a store to that texture leaves them held. */
static void
test_guard_reads(void)
{
    const gfx3d_vertex_t v[3]     = { vertex(0, 0, 0.0f, 0xffffffff), vertex(16, 0, 0.0f, 0xffffffff),
                                      vertex(0, 16, 0.0f, 0xffffffff) };
    const uint32_t       tex      = 20 * PITCH; /* a 4x4 RGB565 texture on row 20, past the clip */
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_guard_t       *guard;
    gfx3d_state_t        st;

    if (!renderer)
        return;
    gfx3d_renderer_set_threads(renderer, 4);
    guard = gfx3d_guard_create(renderer, GFX3D_GUARD_SAME_THREAD, NULL, NULL, NULL);
    CHECK(guard != NULL);
    if (!guard) {
        gfx3d_renderer_close(renderer);
        return;
    }
    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 16; i++) {
        vram[tex + i * 2]     = 0xe0; /* green, 07E0h */
        vram[tex + i * 2 + 1] = 0x07;
    }
    state_rgb565(&st);
    st.clip_bottom      = 16;
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_MODULATE;
    small_texture(&st.texture[0], tex);
    for (int store = 0; store < 2; store++) {
        gfx3d_guard_take(guard);
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_guard_drew(guard, &st, 0, 15);
        gfx3d_guard_give(guard);
        if (!gfx3d_guard_holds(guard)) /* no worker threads on this host */
            break;
        gfx3d_guard_cpu_access(guard, 18 * PITCH, 2);
        CHECK(gfx3d_guard_holds(guard));
        gfx3d_guard_cpu_read(guard, tex, 32);
        CHECK(gfx3d_guard_holds(guard));
        CHECK(gfx3d_guard_cpu_access_try(guard, tex, 32) == 0);
        CHECK(gfx3d_guard_holds(guard));
        if (store) {
            gfx3d_guard_cpu_access(guard, tex, 32);
            CHECK(!gfx3d_guard_holds(guard));
        } else {
            gfx3d_guard_cpu_read(guard, 8 * PITCH + 8, 2);
            CHECK(pixel(4, 8) == 0x07e0);
        }
        gfx3d_guard_synchronize(guard);
        memset(vram, 0, 16 * PITCH);
    }
    st.textures = 0;
    gfx3d_guard_take(guard);
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_guard_drew(guard, &st, 0, 15);
    gfx3d_guard_give(guard);
    if (gfx3d_guard_holds(guard)) {
        gfx3d_guard_cpu_access(guard, tex, 32);
        CHECK(gfx3d_guard_holds(guard));
    }
    gfx3d_guard_synchronize(guard);
    gfx3d_guard_close(guard);
    gfx3d_renderer_close(renderer);
}

/* A triangle tells the guard the rows its vertices span and a row past each; vertices past the clip, or not numbers,
   the clip's edges, and a triangle below it nothing. */
static void
test_guard_drew_triangle(void)
{
    static const float far[][3] = {
        { -1e30f, 4.0f,  1e30f },
        { 1e30f,  1e30f, 1e30f },
        { NAN,    NAN,   NAN   }
    };
    static const int  bottom[] = { 16, 0, 16 }; /* the rows told end; 0: none told */
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_vertex_t    v[3]     = { vertex(2, 4, 0.0f, 0xffffffff), vertex(28, 4, 0.0f, 0xffffffff),
                                   vertex(2, 12, 0.0f, 0xffffffff) };
    guard_log_t       log;
    gfx3d_guard_t    *guard;
    gfx3d_state_t     st;

    if (!renderer)
        return;
    guard = gfx3d_guard_create(renderer, GFX3D_GUARD_SAME_THREAD, guard_drawn, NULL, &log);
    state_rgb565(&st);
    st.clip_bottom = 16;
    memset(&log, 0, sizeof(log));
    gfx3d_guard_drew_triangle(guard, &st, &v[0], &v[1], &v[2]);
    CHECK(log.told && (log.lo == 3 * PITCH) && (log.hi == 14 * PITCH));
    for (size_t i = 0; i < (sizeof(far) / sizeof(far[0])); i++) {
        for (int k = 0; k < 3; k++)
            v[k].y = far[i][k];
        memset(&log, 0, sizeof(log));
        gfx3d_guard_drew_triangle(guard, &st, &v[0], &v[1], &v[2]);
        CHECK(bottom[i] ? (log.told && !log.lo && (log.hi == (uint32_t) (bottom[i] * PITCH))) : !log.told);
    }
    gfx3d_guard_close(guard);
    gfx3d_renderer_close(renderer);
}

/* Combine keys on the iterated colour drop a pixel, its colour and depth, where they match: the whole colour, or bit 0
   of its alpha clear; the pixel is drawn where none matches. */
static void
test_combine_keys(void)
{
    static const struct {
        uint32_t argb;
        uint32_t key, mask;
        int      drawn;
    } cases[] = {
        { 0xff4080c0, 0x004080c0, 0x00ffffff, 0 },
        { 0xff4080c0, 0x004080c1, 0x00ffffff, 1 },
        { 0x804080c0, 0x00000000, 0x01000000, 0 },
        { 0x814080c0, 0x00000000, 0x01000000, 1 }
    };
    gfx3d_state_t st;

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
        const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.25f, cases[i].argb), vertex(16, 0, 0.25f, cases[i].argb),
                                      vertex(0, 16, 0.25f, cases[i].argb) };

        state_rgb565(&st);
        st.gouraud                         = 0;
        st.depth_test                      = 1;
        st.depth_write                     = 1;
        st.depth_func                      = GFX3D_CMP_ALWAYS;
        st.combine                         = 1;
        st.combiner.color.rgb.a.source     = GFX3D_SOURCE_ITERATED;
        st.combiner.color.rgb.c.complement = 1;
        st.combiner.key[i & 1].source      = GFX3D_SOURCE_ITERATED;
        st.combiner.key[i & 1].test.func   = GFX3D_CMP_EQUAL;
        st.combiner.key[i & 1].test.key    = cases[i].key;
        st.combiner.key[i & 1].test.mask   = cases[i].mask;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK((pixel(1, 1) != 0) == cases[i].drawn);
        CHECK((gfx3d_load_le(vram + PITCH * HEIGHT + PITCH + 2, 2) != 0) == cases[i].drawn);
    }
}

/* The 3dfx Voodoo's depth of a W, as its renderer works it out from W's 32.32 fixed point. */
static uint32_t
voodoo_w_depth(float w)
{
    const int64_t fixed = (w == w) ? (int64_t) ((double) w * 4294967296.0) : (int64_t) 1 << 32;
    uint32_t      bits;
    int           zeros = 0;
    uint32_t      d;

    if (fixed & 0xffff00000000ll)
        return 0;
    if (!(fixed & 0xffff0000))
        return 0xf001;
    for (bits = (uint32_t) fixed >> 16; !(bits & 0x8000); bits <<= 1)
        zeros++;
    d = ((uint32_t) zeros << 12) + ((~(uint32_t) fixed >> (19 - zeros)) & 0xfff) + 1;
    return (d > 0xffff) ? 0xffff : d;
}

/* The 3dfx Voodoo's fog table at W: an entry and its delta at W's depth, for W across its range, under 2^-16, at 1
   and more, below 0 and not a number. */
static void
test_fog_table_w(void)
{
    static const float w[] = { 0.999f, 0.75f, 0.5f, 0.3f, 0.1f, 0.0123f, 1.0f / 300.0f, 1.0f / 4000.0f,
                               1.0f / 65535.0f, 1.0f / 70000.0f, 1.0f, 1.5f, -0.25f, NAN };
    gfx3d_state_t      st;

    gfx3d_state_reset(&st);
    st.color_format                  = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch            = WIDTH * 4;
    st.clip_right                    = WIDTH;
    st.clip_bottom                   = HEIGHT;
    st.gouraud                       = 0;
    st.fog                           = 1;
    st.fog_from_table                = GFX3D_FOG_TABLE_W;
    st.combine                       = 1;
    st.combiner.product              = GFX3D_PRODUCT_SHIFT;
    st.combiner.fog.rgb.a.source     = GFX3D_SOURCE_FOG; /* the fog itself, weighed by 255 */
    st.combiner.fog.rgb.c.complement = 1;
    for (int i = 0; i < 64; i++) {
        st.fog_table[i]       = (uint8_t) (i * 4);
        st.fog_table_delta[i] = (uint8_t) (i * 37);
    }
    for (size_t k = 0; k < (sizeof(w) / sizeof(w[0])); k++) {
        gfx3d_vertex_t v[3] = { vertex(0, 0, 0.0f, 0xff000000), vertex(16, 0, 0.0f, 0xff000000),
                                vertex(0, 16, 0.0f, 0xff000000) };
        const uint32_t d    = voodoo_w_depth(w[k]);
        const uint32_t i    = d >> 10;
        uint32_t       want = st.fog_table[i] + ((st.fog_table_delta[i] * ((d >> 2) & 0xff)) >> 10);

        want = (want > 255) ? 255 : want;
        for (int n = 0; n < 3; n++)
            v[n].attr.w = w[k];
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK((gfx3d_load_le(vram + 1 * WIDTH * 4 + 1 * 4, 4) & 0xff) == want);
    }
}

/* The depth table's rule at W = 1 / w held to 0 to 1, as a W of 0 to 1 over a fog range indexes it. With entry i
   holding i, a flat triangle at z 0 reads entry W x 255 for W 0.25, 0.5 and 0.999, and 255 for W 2, held to 1, where
   the depth table reads entry 0. A w going 2, 4 and 6 at (0, 0), (32, 0) and (0, 32) is 3.96875 at pixel (10, 10):
   W 0.252, entry 64, where W lerped across the screen, 0.309, would read 78; a renderer's threads read the same. The
   span compilers leave it to the interpreter. */
static void
test_fog_table_w_unit(void)
{
    static const struct {
        float    w;
        uint32_t want;
    } flat[] = {
        { 4.0f,          63  },
        { 2.0f,          127 },
        { 1.0f / 0.999f, 254 },
        { 0.5f,          255 }
    };
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_vertex_t    v[3] = { vertex(0, 0, 0.0f, 0xff000000), vertex(32, 0, 0.0f, 0xff000000), vertex(0, 32, 0.0f, 0xff000000) };

    gfx3d_state_reset(&st);
    st.color_format                  = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch            = WIDTH * 4;
    st.clip_right                    = WIDTH;
    st.clip_bottom                   = HEIGHT;
    st.gouraud                       = 0;
    st.fog                           = 1;
    st.fog_from_table                = GFX3D_FOG_TABLE_W_UNIT;
    st.combine                       = 1;
    st.combiner.product              = GFX3D_PRODUCT_SHIFT;
    st.combiner.fog.rgb.a.source     = GFX3D_SOURCE_FOG; /* the fog itself, weighed by 255 */
    st.combiner.fog.rgb.c.complement = 1;
    for (int i = 0; i < 256; i++)
        st.fog_table[i] = (uint8_t) i;
    for (size_t k = 0; k < (sizeof(flat) / sizeof(flat[0])); k++) {
        for (int n = 0; n < 3; n++)
            v[n].attr.w = flat[k].w;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK((gfx3d_load_le(vram + 1 * WIDTH * 4 + 1 * 4, 4) & 0xff) == flat[k].want);
    }
    st.fog_from_table = GFX3D_FOG_TABLE_DEPTH;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK((gfx3d_load_le(vram + 1 * WIDTH * 4 + 1 * 4, 4) & 0xff) == 0);

    st.fog_from_table = GFX3D_FOG_TABLE_W_UNIT;
    for (int n = 0; n < 3; n++)
        v[n].attr.w = 2.0f + 2.0f * (float) n;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK((gfx3d_load_le(vram + 10 * WIDTH * 4 + 10 * 4, 4) & 0xff) == 64);
    for (int threads = 1; renderer && (threads <= 4); threads += 3) {
        memset(vram, 0, sizeof(vram));
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, threads);
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_synchronize(renderer);
        CHECK((gfx3d_load_le(vram + 10 * WIDTH * 4 + 10 * 4, 4) & 0xff) == 64);
    }
    gfx3d_renderer_close(renderer);

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* W = 1 / w as the ATI Radeon R100's W buffer stores it: the depth clears ATI's drivers write for W 100 (D900h in 16
   bits, 42C800h in 24) and for W 1000 in 16 bits (FFFFh, past 2^9), the IEEE single in 32 bits, the 16-bit exponent's
   ends, and a w of 0 or less as a W at infinity. */
static void
test_w_float(void)
{
    static const struct {
        float    w;
        unsigned bits;
        uint32_t want;
    } cases[] = {
        { 0.01f,      16, 0xd900     },
        { 0.01f,      24, 0x42c800   },
        { 0.001f,     16, 0xffff     },
        { 0.25f,      32, 0x40800000 },
        { 0.3f,       16, 0x8aaa     }, /* 3.3333333 = 1.6666666 x 2^1 */
        { 1.0f / 511, 16, 0xfff0     }, /* 511 = 1.996 x 2^8 */
        { 1.0f / 512, 16, 0xffff     }, /* 2^9 */
        { 0.0021f,    16, 0xfdc3     }, /* 476.19 = 1.86 x 2^8 */
        { 64.0f,      16, 0x1000     }, /* 2^-6 */
        { 128.0f,     16, 0x0800     }, /* 2^-7, below the exponent's range */
        { 0.0f,       16, 0xffff     },
        { -1.0f,      24, 0x7f8000   },
        { 0.0f,       32, 0x7f800000 }
    };

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++)
        CHECK(gfx3d_w_float(cases[i].w, cases[i].bits) == cases[i].want);
}

/* A depth from w as the 3dfx Voodoo's and the ATI Radeon R100's W buffers store it, a bias added and held to the
   range, and a depth test on a constant that still writes the pixel's depth. */
static void
test_depth_sources(void)
{
    static const struct {
        gfx3d_depth_source_t source;
        int32_t              bias;
        int                  constant; /* the constant tested: 0 for the pixel's depth */
        uint16_t             stored;   /* the depth before the draw */
        int                  drawn;
        uint32_t             want; /* the depth after it */
    } cases[] = {
        { GFX3D_DEPTH_W_FLOAT16, 0,      0,      0xffff, 1, 0           }, /* want: W's, below */
        { GFX3D_DEPTH_W_FLOAT,   0,      0,      0xffff, 1, 0x8aaa      }, /* W 3.3333333 */
        { GFX3D_DEPTH_W_FLOAT,   0,      0,      0x8aaa, 0, 0x8aaa      },
        { GFX3D_DEPTH_Z,         100,    0,      0xffff, 1, 16383 + 100 },
        { GFX3D_DEPTH_Z,         -20000, 0,      0xffff, 1, 0           },
        { GFX3D_DEPTH_Z,         60000,  0,      0xffff, 0, 0xffff      }, /* held at 0xffff, not less: wrapped, it would draw */
        { GFX3D_DEPTH_Z,         0,      0x3000, 0x4000, 1, 16383       },
        { GFX3D_DEPTH_Z,         0,      0x5000, 0x4000, 0, 0x4000      }
    };
    gfx3d_state_t st;

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
        gfx3d_vertex_t v[3] = { vertex(0, 0, 0.25f, 0xff4080c0), vertex(16, 0, 0.25f, 0xff4080c0),
                                vertex(0, 16, 0.25f, 0xff4080c0) };
        const uint32_t want = (cases[i].source == GFX3D_DEPTH_W_FLOAT16) ? voodoo_w_depth(0.3f) : cases[i].want;

        for (int n = 0; n < 3; n++)
            v[n].attr.w = 0.3f;
        state_rgb565(&st);
        st.gouraud             = 0;
        st.depth_test          = 1;
        st.depth_write         = 1;
        st.depth_func          = GFX3D_CMP_LESS;
        st.depth_source        = cases[i].source;
        st.depth_bias          = cases[i].bias;
        st.depth_test_constant = cases[i].constant != 0;
        st.depth_constant      = (uint32_t) cases[i].constant;
        memset(vram, 0, sizeof(vram));
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < WIDTH; x++)
                gfx3d_store_le(vram + PITCH * HEIGHT + y * PITCH + x * 2, 2, cases[i].stored);
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK((pixel(1, 1) != 0) == cases[i].drawn);
        CHECK(gfx3d_load_le(vram + PITCH * HEIGHT + PITCH + 2, 2) == want);
    }
}

/* A depth as a float of depth_float's layout (IEEE 754's binary formats): z 0.5, 0.25 and 1 store the IEEE single's
   3F000000h, 3E800000h and 3F800000h, 0.5 its top 24 bits 3F0000h in 24, and half floats {5, 10, 15} with a sign 3800h
   for 0.5 and 3553h for 0.333, the mantissa truncated (rounded, 3554h); all fields 0 in 16 bits are {4, 12, 7}, 6000h; xemu's
   two layouts, {4, 12, 7} and {8, 16, 127} without a sign, 6000h and 7E0000h, the latter in 24 bits under the stencil
   byte, which stays; an E of 0 holds 2^-8 as 400h; the 24 bits of all fields 0 given, {8, 15, 127} with a sign, as
   they do. The same layouts given to a W: 0.3 stores 8AAAh as before, 2 stores 7E0000h, and 1024, past the exponent,
   the field's largest; the IEEE single's given, W 4 as 40800000h. The nearer of two triangles wins under LESS,
   whichever comes first, in the IEEE single and in half floats, on four threads; the span compiler refuses it. */
static void
test_z_float(void)
{
    static const struct {
        gfx3d_depth_source_t source;
        unsigned int         bits, shift;
        gfx3d_depth_float_t  layout;
        float                at; /* z, or w */
        uint32_t             want;
    } cases[] = {
        { GFX3D_DEPTH_Z_FLOAT, 32, 0, { 0, 0, 0, 0 },    0.5f,        0x3f000000 },
        { GFX3D_DEPTH_Z_FLOAT, 32, 0, { 0, 0, 0, 0 },    0.25f,       0x3e800000 },
        { GFX3D_DEPTH_Z_FLOAT, 32, 0, { 0, 0, 0, 0 },    1.0f,        0x3f800000 },
        { GFX3D_DEPTH_Z_FLOAT, 32, 0, { 0, 0, 0, 0 },    0.0f,        0          },
        { GFX3D_DEPTH_Z_FLOAT, 24, 0, { 0, 0, 0, 0 },    0.5f,        0x3f0000   },
        { GFX3D_DEPTH_Z_FLOAT, 24, 0, { 8, 15, 127, 1 }, 0.5f,        0x3f0000   },
        { GFX3D_DEPTH_Z_FLOAT, 16, 0, { 5, 10, 15, 1 },  0.5f,        0x3800     },
        { GFX3D_DEPTH_Z_FLOAT, 16, 0, { 5, 10, 15, 1 },  0.333f,      0x3553     },
        { GFX3D_DEPTH_Z_FLOAT, 16, 0, { 0, 0, 0, 0 },    0.5f,        0x6000     },
        { GFX3D_DEPTH_Z_FLOAT, 16, 0, { 4, 12, 7, 0 },   0.5f,        0x6000     },
        { GFX3D_DEPTH_Z_FLOAT, 24, 8, { 8, 16, 127, 0 }, 0.5f,        0x7e0000   },
        { GFX3D_DEPTH_Z_FLOAT, 16, 0, { 4, 12, 7, 0 },   1.0f / 256,  0x0400     },
        { GFX3D_DEPTH_W_FLOAT, 16, 0, { 4, 12, 7, 0 },   0.3f,        0x8aaa     },
        { GFX3D_DEPTH_W_FLOAT, 24, 8, { 8, 16, 127, 0 }, 2.0f,        0x7e0000   },
        { GFX3D_DEPTH_W_FLOAT, 16, 0, { 4, 12, 7, 0 },   1.0f / 1024, 0xffff     },
        { GFX3D_DEPTH_W_FLOAT, 32, 0, { 8, 23, 127, 1 }, 0.25f,       0x40800000 }
    };
    gfx3d_state_t st;

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
        const int      w     = cases[i].source == GFX3D_DEPTH_W_FLOAT;
        const float    z     = w ? 0.5f : cases[i].at;
        const uint32_t bytes = (cases[i].bits == 16) ? 2 : 4;
        const uint32_t at    = PITCH * HEIGHT + PITCH + bytes;
        gfx3d_vertex_t v[3]  = { vertex(0, 0, z, 0xff4080c0), vertex(8, 0, z, 0xff4080c0), vertex(0, 8, z, 0xff4080c0) };
        uint32_t       word;

        for (int n = 0; w && (n < 3); n++)
            v[n].attr.w = cases[i].at;
        state_rgb565(&st);
        st.gouraud      = 0;
        st.depth_test   = 1;
        st.depth_write  = 1;
        st.depth_func   = GFX3D_CMP_ALWAYS;
        st.depth_bits   = cases[i].bits;
        st.depth_shift  = cases[i].shift;
        st.depth_source = cases[i].source;
        st.depth_float  = cases[i].layout;
        memset(vram, 0xa5, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        word = gfx3d_load_le(vram + at, bytes);
        if ((cases[i].bits == 24) && !cases[i].shift)
            word &= 0xffffff;
        else if (cases[i].shift)
            CHECK((word & 0xff) == 0xa5);
        if ((word >> cases[i].shift) != cases[i].want) {
            fprintf(stderr, "float depth case %d: %x, want %x\n", (int) i, word >> cases[i].shift, cases[i].want);
            failures++;
        }
    }

    for (int layout = 0; layout < 2; layout++) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);

        if (!renderer) {
            CHECK(!"a software renderer");
            return;
        }
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, 4);
        for (int order = 0; order < 2; order++) {
            const float          z[2] = { order ? 0.75f : 0.25f, order ? 0.25f : 0.75f };
            const uint32_t       c[2] = { order ? 0xff0000ff : 0xffff0000, order ? 0xffff0000 : 0xff0000ff };
            const gfx3d_vertex_t a[3] = { vertex(0, 0, z[0], c[0]), vertex(12, 0, z[0], c[0]), vertex(0, 12, z[0], c[0]) };
            const gfx3d_vertex_t b[3] = { vertex(2, 2, z[1], c[1]), vertex(14, 2, z[1], c[1]), vertex(2, 14, z[1], c[1]) };

            state_rgb565(&st);
            st.gouraud      = 0;
            st.depth_test   = 1;
            st.depth_write  = 1;
            st.depth_func   = GFX3D_CMP_LESS;
            st.depth_source = GFX3D_DEPTH_Z_FLOAT;
            if (layout) {
                st.depth_float.exponent_bits = 5;
                st.depth_float.mantissa_bits = 10;
                st.depth_float.bias          = 15;
                st.depth_float.sign_bits     = 1;
            } else {
                st.depth_bits         = 32;
                st.depth_buffer.pitch = PITCH;
            }
            memset(vram, 0xff, sizeof(vram));
            memset(vram, 0, PITCH * HEIGHT);
            gfx3d_draw(renderer, &st, &a[0], &a[1], &a[2], 0.5f);
            gfx3d_draw(renderer, &st, &b[0], &b[1], &b[2], 0.5f);
            gfx3d_synchronize(renderer);
            CHECK(pixel(4, 4) == 0xf800); /* red, at z 0.25 */
        }
        gfx3d_renderer_close(renderer);
    }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(gfx3d_jit_covered(&st, &layout) == 0);
        st.depth_source = GFX3D_DEPTH_Z;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* Draws a triangle with the renderer and waits for it, or with none by the interpreter. */
static void
draw_now(gfx3d_renderer_t *renderer, const gfx3d_state_t *st, const gfx3d_vertex_t v[3])
{
    if (!renderer) {
        gfx3d_draw_triangle(&mem, st, &v[0], &v[1], &v[2], 0.5f);
        return;
    }
    gfx3d_draw(renderer, st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_synchronize(renderer);
}

/* A buffer's or a texture's byte a lies at a xor byte_xor, as a big-endian store holds it. An ARGB8888 draw of
   11223344h stores the bytes 11 22 33 44 under 3 and 33 44 11 22 under 1; under 3 an RGB565 pixel 0 lies in bytes 3
   and 2, and a DST_COLOR blend reads it back from there; a 16-bit depth under 1 is tested and written where it lies;
   a big-endian RGB565 texel under 1 reads right. A fill stores as a draw does, and a blit copies a row of pixels from
   a buffer under 3 into one under 1. The same by the interpreter and by a renderer, compiled or not, on one thread
   and on four: the span compilers refuse a swapped buffer or texture, and gfx3d_run takes a swapped buffer a pixel
   at a time. */
static void
test_byte_xor(void)
{
    static const struct {
        uint32_t byte_xor;
        uint8_t  want[4];
    } argb[3] = {
        { 0, { 0x44, 0x33, 0x22, 0x11 } },
        { 1, { 0x33, 0x44, 0x11, 0x22 } },
        { 3, { 0x11, 0x22, 0x33, 0x44 } }
    };
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_buffer_t    b;

    if (!renderer) {
        CHECK(!"a software renderer");
        return;
    }
    for (int pass = 0; pass < 3; pass++) {
        gfx3d_renderer_t    *r          = pass ? renderer : NULL;
        const gfx3d_vertex_t pixel_0[3] = { vertex(0, 0, 0, 0xff102030), vertex(1.25f, 0, 0, 0xff102030),
                                            vertex(0, 1.25f, 0, 0xff102030) };
        gfx3d_vertex_t       v[3];
        gfx3d_fill_t         fill;
        gfx3d_blit_t         op;
        gfx3d_blit_rect_t    rect = { 0, 0, 8, 1, 0, 0, 0, 0 };

        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);

        /* ARGB8888 */
        for (int k = 0; k < 3; k++) {
            v[0] = vertex(0, 0, 0, 0x11223344);
            v[1] = vertex(8, 0, 0, 0x11223344);
            v[2] = vertex(0, 8, 0, 0x11223344);
            state_rgb565(&st);
            st.color_format          = GFX3D_FMT_ARGB8888;
            st.clip_right            = PITCH / 4;
            st.gouraud               = 0;
            st.color_buffer.byte_xor = argb[k].byte_xor;
            memset(vram, 0, sizeof(vram));
            draw_now(r, &st, v);
            CHECK(!memcmp(vram + PITCH + 4, argb[k].want, 4));
        }

        /* RGB565 pixel 0 under 3, blended by DST_COLOR */
        state_rgb565(&st);
        st.gouraud               = 0;
        st.color_buffer.byte_xor = 3;
        memset(vram, 0, sizeof(vram));
        draw_now(r, &st, pixel_0);
        CHECK((vram[0] == 0) && (vram[1] == 0) && (vram[2] == 0x11) && (vram[3] == 0x06));
        st.blend     = 1;
        st.blend_src = GFX3D_BLEND_DST_COLOR;
        st.blend_dst = GFX3D_BLEND_ZERO;
        v[0]         = vertex(0, 0, 0, 0xffffffff);
        v[1]         = vertex(1.25f, 0, 0, 0xffffffff);
        v[2]         = vertex(0, 1.25f, 0, 0xffffffff);
        draw_now(r, &st, v);
        CHECK((vram[0] == 0) && (vram[1] == 0) && (vram[2] == 0x11) && (vram[3] == 0x06));

        /* a 16-bit depth under 1 of 4000h: z 0.5 fails LESS, z 0.125 passes and stores 1FFFh */
        state_rgb565(&st);
        st.gouraud               = 0;
        st.depth_test            = 1;
        st.depth_write           = 1;
        st.depth_func            = GFX3D_CMP_LESS;
        st.depth_buffer.byte_xor = 1;
        memset(vram, 0, sizeof(vram));
        for (uint32_t a = PITCH * HEIGHT; a < sizeof(vram); a += 2)
            vram[a] = 0x40;
        v[0] = vertex(0, 0, 0.5f, 0xffffffff);
        v[1] = vertex(8, 0, 0.5f, 0xffffffff);
        v[2] = vertex(0, 8, 0.5f, 0xffffffff);
        draw_now(r, &st, v);
        CHECK(pixel(1, 1) == 0);
        for (int n = 0; n < 3; n++)
            v[n].attr.z = 0.125f;
        draw_now(r, &st, v);
        CHECK(pixel(1, 1) == 0xffff);
        CHECK((vram[PITCH * HEIGHT + PITCH + 2] == 0x1f) && (vram[PITCH * HEIGHT + PITCH + 3] == 0xff));

        /* a big-endian RGB565 texel under 1 */
        state_rgb565(&st);
        st.textures         = 1;
        st.texture_function = GFX3D_TEX_REPLACE;
        small_texture(&st.texture[0], PITCH * HEIGHT);
        st.texture[0].format   = GFX3D_FMT_RGB565;
        st.texture[0].byte_xor = 1;
        memset(vram, 0, sizeof(vram));
        for (int i = 0; i < 16; i++) {
            vram[PITCH * HEIGHT + i * 2]     = 0x11;
            vram[PITCH * HEIGHT + i * 2 + 1] = 0x06;
        }
        v[0]               = vertex(0, 0, 0, 0xffffffff);
        v[1]               = vertex(8, 0, 0, 0xffffffff);
        v[2]               = vertex(0, 8, 0, 0xffffffff);
        v[1].attr.tex[0].s = 1.0f;
        v[2].attr.tex[0].t = 1.0f;
        draw_now(r, &st, v);
        CHECK(pixel(1, 1) == 0x1106);

        /* a fill of pixel 0 under 3, and a blit of a row of 8 from a buffer under 3 into one under 1 */
        memset(&fill, 0, sizeof(fill));
        fill.buffer.pitch    = PITCH;
        fill.buffer.byte_xor = 3;
        fill.bytes           = 2;
        fill.right           = 1;
        fill.bottom          = 1;
        fill.value           = 0x1106;
        memset(vram, 0, sizeof(vram));
        if (r) {
            gfx3d_fill(r, &fill);
            gfx3d_synchronize(r);
        } else
            gfx3d_fill_memory(&mem, &fill);
        CHECK((vram[0] == 0) && (vram[1] == 0) && (vram[2] == 0x11) && (vram[3] == 0x06));
        for (uint32_t x = 0; x < 8; x++)
            for (uint32_t i = 0; i < 2; i++)
                vram[(x * 2 + i) ^ 3] = (uint8_t) ((0x1100 | x) >> (8 * i));
        gfx3d_blit_reset(&op);
        op.dst.buffer.offset              = 1024;
        op.dst.buffer.pitch               = PITCH;
        op.dst.buffer.byte_xor            = 1;
        op.source.kind                    = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.buffer.pitch    = PITCH;
        op.source.surface.buffer.byte_xor = 3;
        op.source.surface.format          = GFX3D_FMT_RGB565;
        op.rects                          = &rect;
        op.rect_count                     = 1;
        if (r) {
            gfx3d_blit(r, &op);
            gfx3d_synchronize(r);
        } else
            gfx3d_blit_memory(&mem, &op);
        for (uint32_t x = 0; x < 8; x++)
            CHECK((vram[1024 + x * 2] == 0x11) && (vram[1024 + x * 2 + 1] == x));
    }
    gfx3d_renderer_close(renderer);

    memset(&b, 0, sizeof(b));
    b.pitch = PITCH;
    CHECK(gfx3d_run(&b, 0, 8, 2) == 8);
    b.byte_xor = 1;
    CHECK(gfx3d_run(&b, 0, 8, 2) == 1);

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        state_rgb565(&st);
        st.depth_test = 1;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.color_buffer.byte_xor = 2;
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.color_buffer.byte_xor = 0;
        st.depth_buffer.byte_xor = 1;
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.depth_buffer.byte_xor = 0;
        st.textures              = 1;
        small_texture(&st.texture[0], PITCH * HEIGHT);
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.texture[0].byte_xor = 3;
        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* A triangle's depth takes depth_slope_bias times its greater depth step, in the depth's stored units, before
   depth_bias, the sum held to the range: the plane z = 0.25 + x / 1024 - y / 2048 of a 16-bit depth is at pixel
   (2, 1) 16496 less a quarter, as stored, 16495 rounded down, and its greater step a 1024th, 63.999 as stored; a
   factor of a half adds 31.9995 and a bias of 3 three, 16530; one of minus a half 16466; a sum below 0 rounds down
   before the bias. A factor past the range holds it, and a NaN factor adds nothing. Lines and points take none, as
   glPolygonOffset offsets polygons alone: a line along the plane's row and a point draw as with no factor. A
   renderer's compiler leaves it to the interpreter, and its four threads draw it as one by one. */
static void
test_depth_slope_bias(void)
{
    static const struct {
        float    factor;
        uint32_t want;
    } cases[] = {
        { 0.0f,     16498  },
        { 0.5f,     16530  },
        { -0.5f,    16466  },
        { 1e9f,     0xffff },
        { -1e9f,    0      },
        { NAN,      16498  },
        { -257.76f, 2      }  /* 16495.75 less 16496.39 is -0.64: -1 rounded down, and the bias 3 */
    };
    static uint8_t       expected[sizeof(vram)];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    const gfx3d_vertex_t v[3]     = { vertex(0, 0, 0.25f, 0xff4080c0), vertex(32, 0, 0.28125f, 0xff4080c0),
                                      vertex(0, 32, 0.234375f, 0xff4080c0) };
    const gfx3d_vertex_t l[2]     = { vertex(0, 1.5f, 0.25f, 0xff4080c0), vertex(30, 1.5f, 0.279296875f, 0xff4080c0) };
    const uint32_t       at       = PITCH * HEIGHT + 1 * PITCH + 2 * 2;
    gfx3d_state_t        st;

    state_rgb565(&st);
    CHECK(st.depth_slope_bias == 0.0f);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_ALWAYS;
    st.depth_bias  = 3;
    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
        st.depth_slope_bias = cases[i].factor;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(vram + at, 2) == cases[i].want);
    }

    /* the plane transposed, z = 0.25 - x / 2048 + y / 1024, its greater step down a column: at pixel (2, 1) 16399.75
       as stored, a factor of a half adds 31.9995 of the column's 63.999, 16431 rounded down, 16434 with the bias (the
       row's step would give 16418) */
    {
        const gfx3d_vertex_t t[3] = { vertex(0, 0, 0.25f, 0xff4080c0), vertex(32, 0, 0.234375f, 0xff4080c0),
                                      vertex(0, 32, 0.28125f, 0xff4080c0) };

        st.depth_slope_bias = 0.5f;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
        CHECK(gfx3d_load_le(vram + at, 2) == 16434);
    }

    /* lines and points */
    for (int k = 0; k < 3; k++)
        for (int pass = 0; pass < 2; pass++) {
            st.depth_slope_bias = pass ? 0.5f : 0.0f;
            memset(vram, 0, sizeof(vram));
            if (k == 0)
                gfx3d_draw_line(&mem, &st, &l[0], &l[1], 1, 0.5f);
            else if (k == 1)
                gfx3d_draw_wide_line(&mem, &st, &l[0], &l[1], 3.0f, 0.5f);
            else if (renderer) {
                gfx3d_point(renderer, &st, &l[1], 4.0f, 0.5f);
                gfx3d_synchronize(renderer);
            }
            if (pass)
                CHECK(!memcmp(vram, expected, sizeof(vram)));
            else
                memcpy(expected, vram, sizeof(vram));
        }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.depth_slope_bias = 0.0f;
        st.depth_bias       = 0;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.depth_slope_bias = 0.5f;
        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif

    /* triangles of their own factors side by side, a quarter the size, by a renderer's compiler and threads; no
       depth_bias, which the compiler leaves to the interpreter too */
    st.depth_bias = 0;
    for (int pass = 0; renderer && (pass < 3); pass++) {
        memset(vram, 0, sizeof(vram));
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        for (int i = 0; i < 6; i++) {
            gfx3d_vertex_t t[3];

            for (int k = 0; k < 3; k++) {
                t[k]   = v[k];
                t[k].x = v[k].x / 4.0f + (float) (10 * (i % 3));
                t[k].y = v[k].y / 4.0f + (float) (10 * (i / 3));
            }
            st.depth_slope_bias = 0.25f * (float) (i - 2);
            if (pass)
                gfx3d_draw(renderer, &st, &t[0], &t[1], &t[2], 0.5f);
            else
                gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
        }
        if (pass) {
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        } else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* A polygon's outline takes the polygon's slope (depth_slope) in place of its own: the plane z = 0.25 + x / 1024 -
   y / 2048 has a greater step of a 1024th, none with no area. A line, a wide line and a point at z = 0.25 under a
   factor of a half and a bias of 3 store 16383.75 + 31.9995 rounded down, 16418 with the bias, where they would
   store 16386 without it. A triangle given its own slope draws as without it, and given twice it adds 63.999 in its
   place: 16562 at pixel (2, 1). A renderer's threads draw an outline line as one by one; its compiler leaves the
   slope to the interpreter, but a depth_slope with no factor draws with it. */
static void
test_depth_slope_outline(void)
{
    static uint8_t       expected[sizeof(vram)];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    const gfx3d_vertex_t v[3]     = { vertex(0, 0, 0.25f, 0xff4080c0), vertex(32, 0, 0.28125f, 0xff4080c0),
                                      vertex(0, 32, 0.234375f, 0xff4080c0) };
    const gfx3d_vertex_t flat[3]  = { vertex(0, 0, 0.25f, 0xff4080c0), vertex(8, 8, 0.5f, 0xff4080c0),
                                      vertex(16, 16, 0.75f, 0xff4080c0) };
    const gfx3d_vertex_t l[2]     = { vertex(0, 1.5f, 0.25f, 0xff4080c0), vertex(30, 1.5f, 0.25f, 0xff4080c0) };
    const uint32_t       at       = PITCH * HEIGHT + 1 * PITCH + 2 * 2;
    gfx3d_state_t        st;

    CHECK(gfx3d_depth_slope_of(&v[0], &v[1], &v[2]) == 1.0f / 1024.0f);
    CHECK(gfx3d_depth_slope_of(&v[1], &v[0], &v[2]) == 1.0f / 1024.0f);
    CHECK(gfx3d_depth_slope_of(&flat[0], &flat[1], &flat[2]) == 0.0f);
    state_rgb565(&st);
    CHECK(st.depth_slope == 0.0f);
    st.depth_test       = 1;
    st.depth_write      = 1;
    st.depth_func       = GFX3D_CMP_ALWAYS;
    st.depth_bias       = 3;
    st.depth_slope_bias = 0.5f;
    for (int k = 0; k < 3; k++)
        for (int outline = 0; outline < 2; outline++) {
            const uint32_t want = outline ? 16418 : 16386;

            st.depth_slope = outline ? gfx3d_depth_slope_of(&v[0], &v[1], &v[2]) : 0.0f;
            memset(vram, 0, sizeof(vram));
            if (k == 0)
                gfx3d_draw_line(&mem, &st, &l[0], &l[1], 1, 0.5f);
            else if (k == 1)
                gfx3d_draw_wide_line(&mem, &st, &l[0], &l[1], 3.0f, 0.5f);
            else if (renderer) {
                gfx3d_point(renderer, &st, &l[0], 4.0f, 0.5f);
                gfx3d_synchronize(renderer);
            }
            if (gfx3d_load_le(vram + PITCH * HEIGHT + 1 * PITCH + 1 * 2, 2) != want) {
                fprintf(stderr, "outline %d draw %d: depth %u, want %u\n", outline, k,
                        gfx3d_load_le(vram + PITCH * HEIGHT + 1 * PITCH + 1 * 2, 2), want);
                failures++;
            }
        }

    /* a triangle */
    st.depth_slope = 0.0f;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(expected, vram, sizeof(vram));
    st.depth_slope = gfx3d_depth_slope_of(&v[0], &v[1], &v[2]);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(!memcmp(vram, expected, sizeof(vram)));
    st.depth_slope = 2.0f / 1024.0f;
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + at, 2) == 16562);

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.depth_bias       = 0;
        st.depth_slope_bias = 0.0f;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.depth_slope_bias = 0.5f;
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.depth_bias = 3;
    }
#endif

    /* outline lines down the plane, by a renderer's compiler and threads */
    st.depth_slope = gfx3d_depth_slope_of(&v[0], &v[1], &v[2]);
    for (int pass = 0; renderer && (pass < 3); pass++) {
        memset(vram, 0, sizeof(vram));
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        for (int i = 0; i < 8; i++) {
            const gfx3d_vertex_t e[2] = { vertex((float) (3 * i), 0.5f, 0.25f + 0.01f * (float) i, 0xff4080c0),
                                          vertex((float) (2 * i + 4), 30.5f, 0.75f - 0.02f * (float) i, 0xff4080c0) };

            if (pass)
                gfx3d_line(renderer, &st, &e[0], &e[1], 1, 0.5f);
            else
                gfx3d_draw_line(&mem, &st, &e[0], &e[1], 1, 0.5f);
        }
        if (pass) {
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        } else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* A depth of W = 1 / w held to 0 to 1, stored over the depth's range as z: of 16 bits, a W of a quarter everywhere
   16383 (16383.75 rounded down); a w going 2, 4 and 6 at (0, 0), (32, 0) and (0, 32) is 2.34375 at pixel (2, 1), its
   W 0.4267 and 27961 (27961.6). In 24 bits above a stencil byte, which the write keeps, a quarter is 4194303 shifted
   up 8. A w under 1 holds W to 1, and so does one of 0 or less, or NaN, a W at infinity as GFX3D_DEPTH_W_FLOAT has
   it; one of infinity is a W of 0, which a triangle's planes take to NaN. The span compilers leave it to the
   interpreter, and a renderer's threads draw it as one by one. */
static void
test_depth_w_fixed(void)
{
    static const struct {
        float    w[3];
        int      bits;
        uint32_t want;
    } cases[] = {
        { { 4.0f, 4.0f, 4.0f },    16, 16383                  },
        { { 2.0f, 4.0f, 6.0f },    16, 27961                  },
        { { 4.0f, 4.0f, 4.0f },    24, (4194303u << 8) | 0x5a },
        { { 0.5f, 0.5f, 0.5f },    16, 0xffff                 },
        { { 0.0f, 0.0f, 0.0f },    16, 0xffff                 },
        { { -1.0f, -1.0f, -1.0f }, 16, 0xffff                 },
        { { NAN, NAN, NAN },       16, 0xffff                 }
    };
    static uint8_t    expected[sizeof(vram)];
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_vertex_t    v[3] = { vertex(0, 0, 0.5f, 0xff4080c0), vertex(32, 0, 0.5f, 0xff4080c0), vertex(0, 32, 0.5f, 0xff4080c0) };

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
        const unsigned int zbytes = (cases[i].bits == 24) ? 4 : 2;

        state_rgb565(&st);
        st.depth_test          = 1;
        st.depth_write         = 1;
        st.depth_func          = GFX3D_CMP_ALWAYS;
        st.depth_source        = GFX3D_DEPTH_W_FIXED;
        st.depth_bits          = (unsigned int) cases[i].bits;
        st.depth_shift         = (cases[i].bits == 24) ? 8 : 0;
        st.depth_buffer.pitch  = WIDTH * zbytes;
        st.depth_buffer.offset = 0;
        st.color_buffer.offset = WIDTH * HEIGHT * 4 - PITCH * 4; /* the colour's first rows past the depth's */
        st.clip_bottom         = 4;
        for (int k = 0; k < 3; k++)
            v[k].attr.w = cases[i].w[k];
        memset(vram, 0x5a, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(vram + 1 * WIDTH * zbytes + 2 * zbytes, zbytes) == cases[i].want);
    }
    /* a w of infinity, which a triangle's planes take to NaN, and W held to 1 before the depth's range holds it */
    CHECK((gfx3d_w_unit(INFINITY) == 0.0f) && (gfx3d_w_unit(4.0f) == 0.25f) && (gfx3d_w_unit(NAN) == 1.0f));
    CHECK((gfx3d_w_unit(0.5f) == 1.0f) && (gfx3d_w_unit(1e-30f) == 1.0f));

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif

    /* random triangles by a renderer's compiler and its threads */
    state_rgb565(&st);
    st.depth_test   = 1;
    st.depth_write  = 1;
    st.depth_func   = GFX3D_CMP_LESS;
    st.depth_source = GFX3D_DEPTH_W_FIXED;
    for (int pass = 0; renderer && (pass < 3); pass++) {
        uint32_t seed = 9;

        memset(vram, 0xff, sizeof(vram));
        gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        for (int i = 0; i < 40; i++) {
            gfx3d_vertex_t t[3];

            random_triangle(&seed, t);
            for (int k = 0; k < 3; k++)
                t[k].attr.w = 1.0f + (float) (fill_random(&seed) % 700) / 100.0f;
            if (pass)
                gfx3d_draw(renderer, &st, &t[0], &t[1], &t[2], 0.5f);
            else
                gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
        }
        if (pass) {
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        } else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* The dither matrices, 0 to 15, as the chips have them: the 3dfx Voodoo's two, and the ATI Rage Pro's. */
static const uint32_t dither_matrices[3][8][4] = {
    { { 0, 8, 2, 10 },  { 12, 4, 14, 6 }, { 3, 11, 1, 9 },  { 15, 7, 13, 5 }, { 0, 8, 2, 10 },  { 12, 4, 14, 6 }, { 3, 11, 1, 9 },  { 15, 7, 13, 5 } },
    { { 2, 10, 2, 10 }, { 14, 6, 14, 6 }, { 2, 10, 2, 10 }, { 14, 6, 14, 6 }, { 2, 10, 2, 10 }, { 14, 6, 14, 6 }, { 2, 10, 2, 10 }, { 14, 6, 14, 6 } },
    { { 15, 7, 13, 5 }, { 3, 11, 1, 9 },  { 12, 4, 14, 6 }, { 0, 8, 2, 10 },  { 13, 5, 15, 7 }, { 1, 9, 3, 11 },  { 14, 6, 12, 4 }, { 2, 10, 0, 8 }  }
};

/* A flat colour dithered over the destination's whole range, by each matrix: every pixel of every 8-bit value as
   the 3dfx Voodoo's dither tables have it, and the Rage Pro's. */
static void
test_dither_full_range(void)
{
    gfx3d_state_t st;

    for (int m = GFX3D_DITHER_4X4; m <= GFX3D_DITHER_4X8; m++) {
        int wrong = 0;

        for (uint32_t c = 0; c < 256; c++) {
            const uint32_t       argb = 0xff000000 | (c << 16) | (c << 8) | c;
            const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.0f, argb), vertex(16, 0, 0.0f, argb), vertex(0, 16, 0.0f, argb) };

            state_rgb565(&st);
            st.gouraud           = 0;
            st.dither            = GFX3D_DITHER_FULL_RANGE;
            st.dither_matrix     = (gfx3d_dither_matrix_t) m;
            gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 4; x++) {
                    const uint32_t t  = dither_matrices[m][y][x];
                    const uint32_t rb = ((c << 1) - (c >> 4) + (c >> 7) + t) >> 4;
                    const uint32_t g  = ((c << 2) - (c >> 4) + (c >> 6) + t) >> 4;

                    wrong += pixel(x, y) != ((rb << 11) | (g << 5) | rb);
                }
        }
        CHECK(!wrong);
    }
}

/* The ATI Rage Pro's dither on a 15-bit destination and on a 16-bit one: the full-range dither by its own matrix, and
   on the 15-bit one a green less 1 before the threshold where the value has bit 3 set and bit 6 clear. Without the
   dither the value is truncated. */
static void
test_dither_rage_pro(void)
{
    gfx3d_state_t st;

    for (int fives = 0; fives <= 1; fives++) {
        int wrong = 0;

        for (uint32_t c = 0; c < 256; c++) {
            const uint32_t       argb  = 0xff000000 | (c << 16) | (c << 8) | c;
            const gfx3d_vertex_t v[3]  = { vertex(0, 0, 0.0f, argb), vertex(16, 0, 0.0f, argb), vertex(0, 16, 0.0f, argb) };
            const uint32_t       green = fives ? ((c << 1) - (c >> 4) + (c >> 7) - ((c >> 3) & ~(c >> 6) & 1))
                                               : ((c << 2) - (c >> 4) + (c >> 6));

            state_rgb565(&st);
            st.color_format  = fives ? GFX3D_FMT_XRGB1555 : GFX3D_FMT_RGB565;
            st.gouraud       = 0;
            st.dither        = GFX3D_DITHER_FULL_RANGE_GREEN;
            st.dither_matrix = GFX3D_DITHER_4X8;
            gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 4; x++) {
                    const uint32_t t  = dither_matrices[GFX3D_DITHER_4X8][y][x];
                    const uint32_t rb = ((c << 1) - (c >> 4) + (c >> 7) + t) >> 4;
                    const uint32_t g  = (green + t) >> 4;

                    wrong += (pixel(x, y) & (fives ? 0x7fff : 0xffff)) != ((rb << (fives ? 10 : 11)) | (g << 5) | rb);
                }
        }
        CHECK(!wrong);
    }

    /* the x86-64 compiler compiles the matrix under any dither; the arm64 one leaves it to the interpreter */
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.dither = GFX3D_DITHER_TRUNCATED;
        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
        st.dither_matrix = GFX3D_DITHER_4X4;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* A dither holds the destination's red to the state's largest, green and blue and an undithered red as they are. */
static void
test_dither_red_max(void)
{
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.0f, 0xffffffff), vertex(16, 0, 0.0f, 0xffffffff), vertex(0, 16, 0.0f, 0xffffffff) };
    gfx3d_state_t        st;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_RGB332;
    st.color_buffer.pitch = WIDTH;
    st.gouraud            = 0;
    for (int kind = GFX3D_DITHER_NONE; kind <= GFX3D_DITHER_FULL_RANGE_GREEN; kind++) {
        int wrong = 0;

        st.dither         = (gfx3d_dither_kind_t) kind;
        st.dither_red_max = 6;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 4; x++)
                wrong += vram[y * WIDTH + x] != ((kind == GFX3D_DITHER_NONE) ? 0xff : 0xdf);
        CHECK(!wrong);
    }

    /* a red below it, dithered to 5 and 6, stays, and without it the red reaches 7 */
    {
        const gfx3d_vertex_t w[3] = { vertex(0, 0, 0.0f, 0xffb00000), vertex(16, 0, 0.0f, 0xffb00000), vertex(0, 16, 0.0f, 0xffb00000) };
        int                  low  = 0;
        int                  high = 0;

        st.dither = GFX3D_DITHER_TRUNCATED;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &w[0], &w[1], &w[2], 0.5f);
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++) {
                low += vram[y * WIDTH + x] == 0xa0;
                high += vram[y * WIDTH + x] == 0xc0;
            }
        CHECK((low == 8) && (high == 8));
        st.dither_red_max = 0;
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(vram[0] == 0xff);
    }

    /* the x86-64 compiler compiles it under a dither; the arm64 one leaves it to the interpreter */
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.color_format   = GFX3D_FMT_RGB565;
        st.dither_red_max = 6;
        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
        st.dither = GFX3D_DITHER_NONE;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* A paged memory of 32-byte pages in a scrambled order, the odd ones with their 16-byte halves swapped, the same
   bytes as an unpaged one: 64 rows of 64 RGB565 pixels of colour, then of 16-bit depth, then texels. */
enum { PAGED_LOG2  = 5,
       PAGED_SIZE  = 64 * 128 * 2 + 1024,
       PAGED_PAGES = PAGED_SIZE >> PAGED_LOG2 };
static uint32_t paged_table[PAGED_PAGES];
static uint8_t  paged_ram[PAGED_SIZE];
static uint8_t  unpaged_ram[PAGED_SIZE];

/* Pages are tested: those told of bytes written, and the tellings on a thread other than the test's. */
typedef struct told_t {
    uint32_t offset[4096];
    uint32_t size[4096];
    int      count;
    int      elsewhere;
} told_t;
static told_t told;

#ifdef _MSC_VER
#    define TEST_THREAD_LOCAL __declspec(thread)
#else
#    define TEST_THREAD_LOCAL _Thread_local
#endif
static TEST_THREAD_LOCAL int on_test_thread; /* set on the test's thread alone */

static void
tell(void *priv, uint32_t offset, uint32_t size)
{
    told_t *t = (told_t *) priv;

    t->elsewhere += !on_test_thread;
    if (t->count < 4096) {
        t->offset[t->count] = offset;
        t->size[t->count++] = size;
    }
}

static void
paged_init(gfx3d_memory_t *paged, gfx3d_memory_t *unpaged)
{
    memset(paged, 0, sizeof(*paged));
    memset(unpaged, 0, sizeof(*unpaged));
    for (uint32_t i = 0; i < PAGED_PAGES; i++)
        paged_table[i] = (((i * 37u + 11u) % PAGED_PAGES) << PAGED_LOG2) | ((i & 1) << 4);
    for (uint32_t a = 0; a < PAGED_SIZE; a++)
        unpaged_ram[a] = (uint8_t) (a * 7 + (a >> 8));
    for (uint32_t a = 0; a < PAGED_SIZE; a++)
        paged_ram[paged_byte(paged_table, PAGED_LOG2, a)] = unpaged_ram[a];
    paged->base       = paged_ram;
    paged->size       = PAGED_SIZE;
    paged->pages      = paged_table;
    paged->page_shift = PAGED_LOG2;
    unpaged->base     = unpaged_ram;
    unpaged->size     = PAGED_SIZE;
}

/* Whether the paged memory holds what the unpaged one does, where its pages put it. */
static int
paged_matches(void)
{
    for (uint32_t a = 0; a < PAGED_SIZE; a++)
        if (paged_ram[paged_byte(paged_table, PAGED_LOG2, a)] != unpaged_ram[a])
            return 0;
    return 1;
}

/* Whether scan-out shows a 64x64 RGB565 frame of a buffer in the paged memory as in the unpaged one. */
static int
paged_frame_matches(const gfx3d_memory_t *paged, const gfx3d_memory_t *unpaged, const gfx3d_buffer_t *b)
{
    gfx3d_frame_t f;
    uint32_t      line[64];
    uint32_t      expected[64];

    memset(&f, 0, sizeof(f));
    f.width         = 64;
    f.height        = 64;
    f.source.format = GFX3D_FMT_RGB565;
    f.source.buffer = *b;
    for (int y = 0; y < 64; y++) {
        memset(line, 0, sizeof(line));
        memset(expected, 0xff, sizeof(expected));
        gfx3d_compose_frame(paged, &f, y, line, 0, 64);
        gfx3d_compose_frame(unpaged, &f, y, expected, 0, 64);
        if (memcmp(line, expected, sizeof(line)))
            return 0;
    }
    return 1;
}

/* A state drawing 64x64 into the paged layout, depth tested, a 4x4 texture after the buffers in texel memory (NULL:
   the memory drawn to). */
static void
paged_state(gfx3d_state_t *st, const gfx3d_memory_t *texels)
{
    textured_state(st, 64 * 128 * 2);
    st->color_buffer.pitch  = 128;
    st->depth_buffer.offset = 64 * 128;
    st->depth_buffer.pitch  = 128;
    st->clip_right          = 64;
    st->clip_bottom         = 64;
    st->texture[0].memory   = texels;
}

/* A paged memory draws, fills and blits where its pages put the bytes, as the same memory unpaged does, on the
   interpreter, on four threads and in compiled spans, which run a block of a page at a time; textures read it through
   its pages, from it or a memory of their own, and read a paged memory of their own through its pages; scan-out
   shows its frame as the unpaged one's. */
static void
test_paged_memory(void)
{
    gfx3d_jit_t      *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_memory_t    paged;
    gfx3d_memory_t    unpaged;
    gfx3d_state_t     st;
    gfx3d_vertex_t    v[3];
    gfx3d_fill_t      fill;
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rect = { 3, 40, 51, 60, 7, 2 };
    uint32_t          seed;

    for (int mode = 0; mode < 4; mode++) {
        gfx3d_compiled_t code = { NULL, mode == 3 };
        gfx3d_batch_t   *batch;

        paged_init(&paged, &unpaged);
        batch = (mode == 1) ? gfx3d_batch_create(&paged, 4) : NULL;
        seed  = 9;
        for (int i = 0; i < 40; i++) {
            /* texels in a memory of their own unpaged, in the memory drawn to, or in a paged memory of their own */
            const int     where = i % 3;
            gfx3d_state_t ref;

            paged_state(&st, (where == 0) ? &unpaged : ((where == 1) ? NULL : &paged));
            paged_state(&ref, (where == 1) ? NULL : &unpaged);
            random_triangle(&seed, v);
            for (int k = 0; k < 3; k++) {
                v[k].x *= 2.0f;
                v[k].y *= 2.0f;
            }
            code.fn = ((mode >= 2) && jit) ? gfx3d_jit_span(jit, &st) : NULL;
            gfx3d_draw_triangle(&unpaged, &ref, &v[0], &v[1], &v[2], 0.5f);
            if (batch)
                gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
            else
                gfx3d_draw_triangle_rows(&paged, &st, &v[0], &v[1], &v[2], 0.5f, 0, 1, &code, NULL);
            if (i == 20) {
                gfx3d_draw_line(&unpaged, &ref, &v[0], &v[1], 1, 0.5f);
                if (batch)
                    gfx3d_batch_draw_line(batch, &st, NULL, &v[0], &v[1], 1, 0.5f, NULL);
                else
                    gfx3d_draw_line_rows(&paged, &st, &v[0], &v[1], 1, 0.5f, 0, 1, &code, NULL, NULL);
            }
        }
        if (batch) {
            gfx3d_batch_flush(batch);
            gfx3d_batch_close(batch);
        }
        CHECK(paged_matches());

        memset(&fill, 0, sizeof(fill));
        fill.buffer = st.color_buffer;
        fill.bytes  = 2;
        fill.left   = 5;
        fill.top    = 3;
        fill.right  = 47;
        fill.bottom = 9;
        fill.value  = 0x1234;
        gfx3d_fill_memory(&paged, &fill);
        gfx3d_fill_memory(&unpaged, &fill);
        gfx3d_blit_reset(&op);
        op.dst.buffer            = st.color_buffer;
        op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.buffer = st.depth_buffer;
        op.outcome[0].rop        = 0x66;
        op.rects                 = &rect;
        op.rect_count            = 1;
        gfx3d_blit_memory(&paged, &op);
        gfx3d_blit_memory(&unpaged, &op);
        CHECK(paged_matches());
        CHECK(paged_frame_matches(&paged, &unpaged, &st.color_buffer));
    }
    gfx3d_jit_close(jit);
}

/* A memory with written is told of every byte drawing changes, at the offsets its pages put them, a page at a time,
   on the thread that draws: on the interpreter, in compiled spans, and on four worker threads, whose batch tells
   when it is drawn, a stencil it writes without a depth too, and the bytes of each draw apart from another's far off,
   not everything between them; of buffers of every other row, the rows they hold alone. */
static void
test_memory_written(void)
{
    static uint8_t before[PAGED_SIZE];
    static uint8_t covered[PAGED_SIZE];
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_memory_t paged;
    gfx3d_memory_t unpaged;
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];
    uint32_t       seed = 4;

    on_test_thread = 1;
    for (int mode = 0; mode < 6; mode++) {
        gfx3d_compiled_t code = { NULL, 0 };
        gfx3d_batch_t   *batch;

        paged_init(&paged, &unpaged);
        paged.written      = tell;
        paged.written_priv = &told;
        batch              = (mode >= 2) ? gfx3d_batch_create(&paged, 4) : NULL;
        paged_state(&st, &unpaged);
        if (mode == 3) {
            /* a stencil in bits 7:0 of 32-bit words, no depth test or write: 24 rows of them */
            st.depth_test         = 0;
            st.depth_write        = 0;
            st.depth_bits         = 24;
            st.depth_shift        = 8;
            st.depth_buffer.pitch = 256;
            st.clip_bottom        = 24;
            st.stencil_test       = 1;
            st.stencil_func       = GFX3D_CMP_ALWAYS;
            st.stencil_ref        = 0x5a;
            st.stencil_write_mask = 0xff;
            st.stencil_pass       = GFX3D_STENCIL_REPLACE;
        }
        if (mode == 5) {
            /* 64 rows of the screen, the odd ones, in 32 rows of each buffer */
            st.color_buffer.log2_interleave = st.depth_buffer.log2_interleave = 1;
            st.color_buffer.phase = st.depth_buffer.phase = 1;
        }
        code.fn = ((mode == 1) && jit) ? gfx3d_jit_span(jit, &st) : NULL;
        memcpy(before, paged_ram, sizeof(before));
        memset(covered, 0, sizeof(covered));
        memset(&told, 0, sizeof(told));
        for (int i = 0; i < 8; i++) {
            random_triangle(&seed, v);
            for (int k = 0; k < 3; k++) {
                v[k].x *= (mode == 4) ? 0.1f : 2.0f;
                v[k].y = (mode == 4) ? (v[k].y * 0.1f + ((i & 1) ? 60.0f : 0.0f)) : (v[k].y * 2.0f);
            }
            if (batch)
                gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
            else
                gfx3d_draw_triangle_rows(&paged, &st, &v[0], &v[1], &v[2], 0.5f, 0, 1, &code, NULL);
        }
        if (batch) {
            gfx3d_batch_flush(batch);
            gfx3d_batch_close(batch);
        }
        CHECK((told.count > 0) && !told.elsewhere);
        for (int i = 0; i < told.count; i++) {
            CHECK((told.offset[i] >> PAGED_LOG2) == ((told.offset[i] + told.size[i] - 1) >> PAGED_LOG2));
            memset(covered + told.offset[i], 1, told.size[i]);
        }
        for (uint32_t a = 0; a < PAGED_SIZE; a++)
            if ((paged_ram[a] != before[a]) && !covered[a]) {
                CHECK(!"a changed byte was not told");
                break;
            }
        /* the colour of row 30, which neither group of draws reaches, is not told */
        for (uint32_t a = 30 * 128; (mode == 4) && (a < (31 * 128)); a++)
            if (covered[paged_byte(paged_table, PAGED_LOG2, a)]) {
                CHECK(!"bytes between two draws were told");
                break;
            }
        /* nor the colour past the 32 rows a buffer of every other row holds */
        for (uint32_t a = 32 * 128; (mode == 5) && (a < (64 * 128)); a++)
            if (covered[paged_byte(paged_table, PAGED_LOG2, a)]) {
                CHECK(!"rows a buffer does not hold were told");
                break;
            }
    }
    gfx3d_jit_close(jit);
}

/* A draw sampling the bytes of a paged memory through other pages, here none, waits for the batch drawing into it:
   its texels lie at an address the batch's rows do not reach, but in a page they do. */
static void
test_batch_other_pages(void)
{
    gfx3d_memory_t paged;
    gfx3d_memory_t unpaged;
    gfx3d_memory_t view;
    gfx3d_batch_t *batch;
    gfx3d_state_t  writer;
    gfx3d_state_t  reader;
    gfx3d_vertex_t top[3]    = { vertex(0, 0, 0.5f, 0xffffffff), vertex(64, 0, 0.5f, 0xffffffff), vertex(0, 4, 0.5f, 0xffffffff) };
    gfx3d_vertex_t bottom[3] = { vertex(0, 40, 0.5f, 0xffffffff), vertex(64, 40, 0.5f, 0xffffffff), vertex(0, 50, 0.5f, 0xffffffff) };

    paged_init(&paged, &unpaged);
    view       = paged;
    view.pages = NULL;
    batch      = gfx3d_batch_create(&paged, 4);
    if (!batch)
        return;
    paged_state(&writer, &unpaged);
    paged_state(&reader, &view);
    /* logical page 1 of the rows the writer draws, which the paged memory keeps at byte 1536 */
    reader.texture[0].level_offset[0] = paged_table[1];
    CHECK(paged_table[1] >= 4 * 128);
    gfx3d_batch_draw(batch, &writer, NULL, &top[0], &top[1], &top[2], 0.5f);
    gfx3d_batch_draw(batch, &reader, NULL, &bottom[0], &bottom[1], &bottom[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) < 2); /* not in a batch with the writer */
    gfx3d_batch_close(batch);
}

/* Morton orders: x's bit lowest, then y's; compact, a level that is not square packs its longer axis's bits
   above the bits both have, so its last texel is its size less one. */
static void
test_morton_index(void)
{
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_MORTON, 1, 0, 2, 2) == 1);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_MORTON, 0, 1, 2, 2) == 2);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_MORTON, 2, 1, 2, 2) == 6);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_MORTON, 3, 3, 2, 2) == 15);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_MORTON, 7, 1, 3, 1) == 23);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, 7, 1, 3, 1) == 15);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, 2, 0, 3, 1) == 4);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, 1, 5, 1, 3) == 11);
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, 3, 3, 2, 2) == gfx3d_morton_index(GFX3D_LAYOUT_MORTON, 3, 3, 2, 2));
    CHECK(gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, 9, 1, 3, 1) == 3); /* x wraps at 8 */
}

/* Texels of a level in a Morton order, of whole bytes and of 4 bits, at each order and shape, as each was put. */
static void
test_morton_texture(void)
{
    static const unsigned int shapes[3][2] = {
        { 3, 1 },
        { 1, 3 },
        { 2, 2 }
    };
    gfx3d_texture_t tex;

    for (int k = 0; k < 2; k++)
        for (int s = 0; s < 3; s++) {
            const gfx3d_layout_t layout = k ? GFX3D_LAYOUT_COMPACT_MORTON : GFX3D_LAYOUT_MORTON;
            const unsigned int   lw     = shapes[s][0];
            const unsigned int   lh     = shapes[s][1];
            uint64_t             begin;
            uint64_t             end;

            memset(vram, 0, sizeof(vram));
            small_texture(&tex, 64);
            tex.log2_width  = lw;
            tex.log2_height = lh;
            tex.layout      = layout;
            for (uint32_t v = 0; v < (1u << lh); v++)
                for (uint32_t u = 0; u < (1u << lw); u++)
                    gfx3d_store_le(vram + 64 + gfx3d_morton_index(layout, u, v, lw, lh) * 2, 2, (v << 11) | (u << 5) | 1);
            for (uint32_t v = 0; v < (1u << lh); v++)
                for (uint32_t u = 0; u < (1u << lw); u++)
                    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, (int) u, (int) v, NULL) == gfx3d_unpack_color(GFX3D_FMT_RGB565, (v << 11) | (u << 5) | 1, NULL));
            gfx3d_level_bytes(&tex, 0, &begin, &end);
            CHECK(end == (64 + 2 * ((uint64_t) gfx3d_morton_index(layout, (1u << lw) - 1, (1u << lh) - 1, lw, lh) + 1)));

            tex.format  = GFX3D_FMT_CI4;
            tex.palette = NULL;
            memset(vram + 64, 0, 64);
            for (uint32_t v = 0; v < (1u << lh); v++)
                for (uint32_t u = 0; u < (1u << lw); u++) {
                    const uint32_t i = gfx3d_morton_index(layout, u, v, lw, lh);

                    vram[64 + (i >> 1)] |= (uint8_t) (((u + 3 * v) & 15) << ((i & 1) * 4));
                }
            for (uint32_t v = 0; v < (1u << lh); v++)
                for (uint32_t u = 0; u < (1u << lw); u++)
                    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, (int) u, (int) v, NULL) & 0xff) == ((u + 3 * v) & 15));
        }
}

/* A texture of 16-bit texels in the order the ATI Rage Pro tiles them: 4x4 tiles of rows, the tiles in Morton order,
   each column and row of the level's texels a share of the index. The order is of 8 by 8 and of 4 by 4 texels; in the
   first a row's third bit is turned by a column's third. */
static uint32_t            order_u[2][8];
static uint32_t            order_v[2][8];
static gfx3d_texel_order_t texel_orders[2];

static void
texel_orders_init(void)
{
    for (uint32_t c = 0; c < 8; c++) {
        order_u[0][c] = (c & 3) | ((c & 4) << 2);
        order_v[0][c] = ((c & 3) << 2) | ((c & 4) << 3) | ((c & 4) << 2);
        order_u[1][c] = c & 3;
        order_v[1][c] = (c & 3) << 2;
    }
    texel_orders[0].u = order_u[0];
    texel_orders[0].v = order_v[0];
    texel_orders[1].u = order_u[1];
    texel_orders[1].v = order_v[1];
}

/* Texels of two levels in an order are where the order puts each, of whole bytes and of 4 bits; a level spans its
   texels packed, whatever its pitch. */
static void
test_texel_order(void)
{
    gfx3d_texture_t tex;
    uint64_t        begin;
    uint64_t        end;

    texel_orders_init();
    for (int level = 0; level < 2; level++) {
        const uint32_t side = 8u >> level;

        for (int ci4 = 0; ci4 < 2; ci4++) {
            memset(vram, 0, sizeof(vram));
            small_texture(&tex, 0);
            tex.log2_width         = 3;
            tex.log2_height        = 3;
            tex.levels             = 2;
            tex.format             = ci4 ? GFX3D_FMT_CI4 : GFX3D_FMT_RGB565;
            tex.level_offset[0]    = 64;
            tex.level_offset[1]    = 64 + 128;
            tex.level_pitch[level] = 64;
            tex.order              = texel_orders;
            for (uint32_t v = 0; v < side; v++)
                for (uint32_t u = 0; u < side; u++) {
                    const uint32_t i = order_u[level][u] ^ order_v[level][v];

                    if (ci4)
                        vram[tex.level_offset[level] + (i >> 1)] |= (uint8_t) (((u + 3 * v) & 15) << ((i & 1) * 4));
                    else
                        gfx3d_store_le(vram + tex.level_offset[level] + i * 2, 2, (v << 11) | (u << 5) | 1);
                }
            for (uint32_t v = 0; v < side; v++)
                for (uint32_t u = 0; u < side; u++) {
                    const uint32_t got = gfx3d_fetch_texel(&mem, &tex, (unsigned int) level, (int) u, (int) v, NULL);

                    if (ci4)
                        CHECK((got & 0xff) == ((u + 3 * v) & 15));
                    else
                        CHECK(got == gfx3d_unpack_color(GFX3D_FMT_RGB565, (v << 11) | (u << 5) | 1, NULL));
                }
            gfx3d_level_bytes(&tex, (unsigned int) level, &begin, &end);
            CHECK((end - begin) == (ci4 ? (side * side / 2) : (side * side * 2)));
        }
    }
}

/* An order that leaves places between texels spans its places: 4 by 4 RGB565 texels in tiles of 8 by 2, as the
   Radeon pads a level narrower than its tile, its rows' places 8 apart. */
static void
test_texel_order_places(void)
{
    static uint32_t     u[4]  = { 0, 1, 2, 3 };
    static uint32_t     v[4]  = { 0, 8, 16, 24 };
    gfx3d_texel_order_t order = { u, v, 28 };
    gfx3d_texture_t     tex;
    uint64_t            begin;
    uint64_t            end;
    int                 wrong = 0;

    memset(vram, 0, sizeof(vram));
    small_texture(&tex, 64);
    tex.log2_width  = 2;
    tex.log2_height = 2;
    tex.order       = &order;
    for (uint32_t y = 0; y < 4; y++)
        for (uint32_t x = 0; x < 4; x++)
            gfx3d_store_le(vram + 64 + (u[x] ^ v[y]) * 2, 2, (y << 11) | (x << 5) | 1);
    for (uint32_t y = 0; y < 4; y++)
        for (uint32_t x = 0; x < 4; x++)
            wrong += gfx3d_fetch_texel(&mem, &tex, 0, (int) x, (int) y, NULL)
                != gfx3d_unpack_color(GFX3D_FMT_RGB565, (y << 11) | (x << 5) | 1, NULL);
    CHECK(!wrong);
    gfx3d_level_bytes(&tex, 0, &begin, &end);
    CHECK((begin == 64) && (end == 64 + 28 * 2));
}

/* S3TC levels in an order: their 4 by 4 blocks where it puts each, and the level spans its blocks' places. A DXT1
   level of 16 by 8 texels in the Radeon's micro tiles, 16 bytes by 2 rows: two blocks by two rows of them a tile. */
static void
test_block_order(void)
{
    static uint32_t     u[4]  = { 0, 1, 4, 5 };
    static uint32_t     v[2]  = { 0, 2 };
    gfx3d_texel_order_t order = { u, v, 0 };
    gfx3d_texture_t     tex;
    uint64_t            begin;
    uint64_t            end;
    int                 wrong = 0;

    for (int ordered = 0; ordered < 2; ordered++) {
        memset(vram, 0, sizeof(vram));
        small_texture(&tex, 64);
        tex.format      = GFX3D_FMT_DXT1;
        tex.log2_width  = 4;
        tex.log2_height = 3;
        tex.order       = ordered ? &order : NULL;
        for (uint32_t by = 0; by < 2; by++)
            for (uint32_t bx = 0; bx < 4; bx++) {
                const uint32_t at = 64 + (ordered ? (u[bx] ^ v[by]) : (by * 4 + bx)) * 8;

                gfx3d_store_le(vram + at, 2, (bx << 11) | (by << 5) | 1); /* c0, every texel's */
                gfx3d_store_le(vram + at + 2, 2, 0);
            }
        for (uint32_t y = 0; y < 8; y++)
            for (uint32_t x = 0; x < 16; x++)
                wrong += gfx3d_fetch_texel(&mem, &tex, 0, (int) x, (int) y, NULL)
                    != gfx3d_unpack_color(GFX3D_FMT_RGB565, ((x >> 2) << 11) | ((y >> 2) << 5) | 1, NULL);
        gfx3d_level_bytes(&tex, 0, &begin, &end);
        CHECK((begin == 64) && (end == 64 + 8 * 8));
    }
    CHECK(!wrong);
    order.places = 12;
    gfx3d_level_bytes(&tex, 0, &begin, &end);
    CHECK(end == 64 + 12 * 8);
}

static uint32_t vq_blocks[256][4];

static void
vq_blocks_init(void)
{
    for (uint32_t b = 0; b < 256; b++)
        for (uint32_t k = 0; k < 4; k++)
            vq_blocks[b][k] = (0x40000000u + (k << 28)) | (b << 16) | (k << 8) | (b ^ 0x55);
}

/* Texels of VQ8 levels of 8 by 8 texels and of 1 by 1, with the index of each 2 by 2 in rows, or where an order puts
   it; a level spans the indices it has, and the key compares the texel's colour. */
static void
test_vq_texture(void)
{
    gfx3d_texture_t tex;
    uint64_t        begin;
    uint64_t        end;

    texel_orders_init();
    vq_blocks_init();
    for (int ordered = 0; ordered < 2; ordered++)
        for (uint32_t pitch = 0; pitch < 2; pitch++) {
            const uint32_t step  = pitch ? 8 : 4; /* bytes between rows of indices */
            int            wrong = 0;

            memset(vram, 0, sizeof(vram));
            small_texture(&tex, 64);
            tex.format         = GFX3D_FMT_VQ8;
            tex.log2_width     = 3;
            tex.log2_height    = 3;
            tex.level_pitch[0] = pitch ? 16 : 0;
            tex.codebook       = vq_blocks[0];
            tex.order          = ordered ? (texel_orders + 1) : NULL; /* the order of 4 by 4 blocks */
            for (uint32_t v = 0; v < 4; v++)
                for (uint32_t u = 0; u < 4; u++)
                    vram[64 + (ordered ? (order_u[1][u] ^ order_v[1][v]) : (v * step + u))] = (uint8_t) (u + 16 * v + 3);
            for (uint32_t v = 0; v < 8; v++)
                for (uint32_t u = 0; u < 8; u++)
                    wrong += gfx3d_fetch_texel(&mem, &tex, 0, (int) u, (int) v, NULL)
                        != vq_blocks[(u >> 1) + 16 * (v >> 1) + 3][(v & 1) * 2 + (u & 1)];
            CHECK(!wrong);
            gfx3d_level_bytes(&tex, 0, &begin, &end);
            CHECK((end - begin) == ((ordered || !pitch) ? 16 : (3 * 8 + 4)));
        }

    /* a keyed texel reads as 0 */
    tex.key[0].func = GFX3D_CMP_EQUAL;
    tex.key[0].key  = vq_blocks[3][0];
    tex.key[0].mask = 0xffffffff;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == vq_blocks[3][1]);

    /* one texel, and no codebook */
    small_texture(&tex, 64);
    tex.format      = GFX3D_FMT_VQ8;
    tex.log2_width  = 0;
    tex.log2_height = 0;
    tex.codebook    = vq_blocks[0];
    vram[64]        = 9;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == vq_blocks[9][0]);
    gfx3d_level_bytes(&tex, 0, &begin, &end);
    CHECK((end - begin) == 1);
    tex.codebook = NULL;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0);
}

/* A texture of 4 by 1 texels of ARGB8888 levels 0, 40, 80 and 120, in rows, filtered by the Rage Pro's rule. */
static void
cells_texture(gfx3d_texture_t *tex, unsigned int bits, gfx3d_filter_t filter)
{
    small_texture(tex, 64);
    tex->format      = GFX3D_FMT_ARGB8888;
    tex->log2_width  = 2;
    tex->log2_height = 0;
    tex->filter_rule = GFX3D_FILTER_RULE_CELLS;
    tex->weight_bits = bits;
    tex->mag_filter  = filter;
    tex->min_filter  = filter;
    for (uint32_t u = 0; u < 4; u++)
        gfx3d_store_le(vram + 64 + u * 4, 4, 0xff000000u | ((u * 40) * 0x10101u));
}

/* The ATI Rage Pro's filter: an edge between texels, and between the cells a bilinear fraction lies in, is the lower
   one's, and the lerps round. */
static void
test_filter_cells(void)
{
    static const float edges[6]  = { 0.0f, 1.0f, 2.0f, 3.0f, 1.0f + 1.0f / 1024.0f, 0.5f };
    static const int   texels[6] = { 0, 0, 1, 2, 1, 0 };
    gfx3d_texture_t    tex;
    int                wrong = 0;

    cells_texture(&tex, 4, GFX3D_FILTER_NEAREST);
    for (int i = 0; i < 6; i++) /* 2^-10 texel beyond an edge is the texel beyond it */
        wrong += (gfx3d_sample_texture(&mem, &tex, edges[i] / 4.0f, 0.5f, 0.0f, NULL) & 0xff) != (uint32_t) (texels[i] * 40);
    CHECK(wrong == 0);
    tex.filter_rule = GFX3D_FILTER_RULE_FLOOR;
    CHECK((gfx3d_sample_texture(&mem, &tex, 1.0f / 4.0f, 0.5f, 0.0f, NULL) & 0xff) == 40);

    /* a = u - 1/2, the cell of a number m - 1 above ceil(a L) - 1; the right texel weighs m % L parts of L */
    for (unsigned int bits = 3; bits <= 4; bits++) {
        const int one = 1 << bits;

        cells_texture(&tex, bits, GFX3D_FILTER_LINEAR);
        wrong = 0;
        for (int i = 1; i < 4 * 2048 - 1; i++) { /* a coordinate a multiple of 1/2048, so an edge now and then */
            const double a    = i / 2048.0;
            const int    m    = (int) ceil(a * one) - 1;
            const int    left = m >> bits;
            const int    w    = (m & (one - 1)) << (8 - bits);
            const int    l    = (left < 0) ? 0 : left; /* clamped, as the texture wraps */
            const int    r    = ((left + 1) > 3) ? 3 : (left + 1);
            const int    want = ((l * 40) * (256 - w) + (r * 40) * w + 128) >> 8;
            const float  s    = (float) ((a + 0.5) / 4.0);

            tex.wrap_s = GFX3D_WRAP_CLAMP;
            wrong += (gfx3d_sample_texture(&mem, &tex, s, 0.5f, 0.0f, NULL) & 0xff) != (uint32_t) want;
        }
        CHECK(wrong == 0);
    }

    /* the fraction in 256ths, the lerps rounded: 4/256 of 0 and 40 is 1, where the truncated lerp is 0 */
    cells_texture(&tex, 8, GFX3D_FILTER_LINEAR);
    CHECK((gfx3d_sample_texture(&mem, &tex, (0.5f + 0.015625f) / 4.0f, 0.5f, 0.0f, NULL) & 0xff) == 1);

    /* the key is of the texel that weighs more: 40 is keyed, and the cell below the middle is the left's */
    cells_texture(&tex, 4, GFX3D_FILTER_LINEAR);
    tex.key_rule    = GFX3D_KEY_RULE_NEARER_LEVEL;
    tex.key[0].func = GFX3D_CMP_EQUAL;
    tex.key[0].key  = 0xff282828;
    tex.key[0].mask = 0xffffffff;
    for (int right = 0; right < 2; right++) {
        int keyed = 0;

        gfx3d_sample_texture(&mem, &tex, (1.0f + (right ? 1.0f : 0.0f) * 0.01f) / 4.0f, 0.5f, 0.0f, &keyed);
        CHECK(keyed == right);
    }
}

/* A texture of levels levels of 8 by 8 texels, each of one colour, the level's number times 16, past the rows of
   RGB565 pixels drawn. */
static void
leveled_texture(gfx3d_texture_t *tex, unsigned int levels)
{
    uint32_t at = PITCH * HEIGHT;

    small_texture(tex, 0);
    tex->format      = GFX3D_FMT_ARGB8888;
    tex->log2_width  = 3;
    tex->log2_height = 3;
    tex->levels      = levels;
    for (unsigned int level = 0; level < levels; level++) {
        const uint32_t side = 8u >> level;

        tex->level_offset[level] = at;
        for (uint32_t i = 0; i < side * side; i++)
            gfx3d_store_le(vram + at + i * 4, 4, 0xff000000u | (level * 0x101010u));
        at += side * side * 4;
    }
}

/* What a texture samples at a level of detail under each rule: the levels, and the second's weight. */
static void
test_lod_rules(void)
{
    static const struct {
        gfx3d_lod_rule_t   rule;
        gfx3d_filter_t     min;
        gfx3d_mip_filter_t mip;
        float              lod;
        unsigned int       levels;
        unsigned int       first;
        uint32_t           fraction;
    } cases[] = {
        { GFX3D_LOD_FOOTPRINT,        GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  0.5f,    2, 0, 128 },
        { GFX3D_LOD_FOOTPRINT_LINEAR, GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  0.5f,    2, 0, 106 },
        { GFX3D_LOD_FOOTPRINT_LINEAR, GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  1.75f,   2, 1, 174 },
        { GFX3D_LOD_FOOTPRINT_LINEAR, GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  3.0f,    1, 3, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0.0f,    1, 0, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0.0625f, 1, 1, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 1.0f,    1, 1, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 1.0625f, 1, 2, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 40.0f,   1, 3, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_LINEAR,  GFX3D_MIP_NEAREST, 2.5f,    1, 1, 0   }, /* two short of 3 */
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  1.5625f, 2, 1, 144 },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  2.0f,    2, 2, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  3.0f,    1, 3, 0   },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_LINEAR,  GFX3D_MIP_LINEAR,  0.25f,   2, 0, 64  },
        { GFX3D_LOD_TRIANGLE_W,       GFX3D_FILTER_LINEAR,  GFX3D_MIP_LINEAR,  1.0f,    1, 1, 0   },
    };
    gfx3d_texture_plan_t plan;
    gfx3d_texture_t      tex;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        leveled_texture(&tex, 4);
        tex.lod_rule   = cases[i].rule;
        tex.min_filter = cases[i].min;
        tex.mip_filter = cases[i].mip;
        gfx3d_texture_plan(&tex, cases[i].lod, &plan);
        CHECK((plan.levels == cases[i].levels) && (plan.level[0] == cases[i].first));
        CHECK((plan.levels < 2) || (plan.level[1] == cases[i].first + 1));
        CHECK(plan.fraction == cases[i].fraction);
    }

    /* two levels: a bilinear filter reaches the last */
    leveled_texture(&tex, 2);
    tex.lod_rule   = GFX3D_LOD_TRIANGLE_W;
    tex.min_filter = GFX3D_FILTER_LINEAR;
    tex.mip_filter = GFX3D_MIP_NEAREST;
    gfx3d_texture_plan(&tex, 1.0f, &plan);
    CHECK(plan.level[0] == 1);

    /* the lerp between two levels rounds as well: level 0 is 0 and level 1 is 1 in its one texel, weighed 1/2 is 0.5 */
    leveled_texture(&tex, 2);
    tex.filter_rule = GFX3D_FILTER_RULE_CELLS;
    tex.mip_filter  = GFX3D_MIP_LINEAR;
    for (uint32_t i = 0; i < 64; i++)
        gfx3d_store_le(vram + tex.level_offset[0] + i * 4, 4, 0xff000000u);
    for (uint32_t i = 0; i < 16; i++)
        gfx3d_store_le(vram + tex.level_offset[1] + i * 4, 4, 0xff010101u);
    CHECK((gfx3d_sample_texture(&mem, &tex, 0.5f, 0.5f, 0.5f, NULL) & 0xff) == 1); /* (0 * 128 + 1 * 128 + 128) >> 8 */
    tex.filter_rule = GFX3D_FILTER_RULE_FLOOR;
    CHECK((gfx3d_sample_texture(&mem, &tex, 0.5f, 0.5f, 0.5f, NULL) & 0xff) == 0);
}

/* The level of detail of GFX3D_LOD_TRIANGLE_W is the first vertex's lod less log2 of w, in 16ths for the mantissa; one
   state serves triangles of other values, drawn alike by the interpreter, on four threads and by a compiled span. */
static void
test_triangle_lod(void)
{
    static const struct {
        float        lod;
        float        w;
        unsigned int level;
    } cases[] = {
        { 1.0f,    1.0f,  1 },
        { 1.0625f, 1.0f,  2 },
        { 0.0f,    1.0f,  0 },
        { 0.0f,    0.5f,  1 },
        { 1.0f,    0.5f,  2 },
        { 0.0f,    0.75f, 1 }, /* 0.4375, above 0 */
        { -1.0f,   0.75f, 0 }, /* below 0: the largest */
        { 0.5f,    0.75f, 1 },
        { 1.5f,    2.0f,  1 },
        { 9.0f,    1.0f,  3 },
        { 1.0f,    0.0f,  1 }, /* no w: no term */
    };
    gfx3d_state_t  st;
    gfx3d_batch_t *batch;
    gfx3d_vertex_t v[3];
    uint8_t        serial[sizeof(vram)];

    state_rgb565(&st);
    st.gouraud          = 0;
    st.textures         = 1;
    st.perspective      = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    for (int mode = 0; mode < 2; mode++) {
        memset(vram, 0, sizeof(vram));
        leveled_texture(&st.texture[0], 4);
        st.texture[0].lod_rule   = GFX3D_LOD_TRIANGLE_W;
        st.texture[0].mip_filter = GFX3D_MIP_NEAREST;
        batch                    = mode ? gfx3d_batch_create(&mem, 4) : NULL;
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            const float y = (float) (i * 2) + 1.0f;

            v[0] = vertex(0, y, 0.0f, 0xffffffff);
            v[1] = vertex(6, y, 0.0f, 0xffffffff);
            v[2] = vertex(0, y + 2, 0.0f, 0xffffffff);
            for (int k = 0; k < 3; k++) {
                v[k].lod[0]        = (k == 0) ? cases[i].lod : 77.0f; /* the first vertex's */
                v[k].attr.tex[0].s = 0.0f;
                v[k].attr.tex[0].t = 0.0f;
                v[k].attr.tex[0].w = cases[i].w;
            }
            if (batch)
                gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
            else
                gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            if (!batch)
                CHECK((pixel(0, (int) y) & 31) == (cases[i].level * 16) >> 3);
        }
        if (batch) {
            CHECK(gfx3d_batch_pending(batch) == sizeof(cases) / sizeof(cases[0])); /* one state for all */
            gfx3d_batch_flush(batch);
            gfx3d_batch_close(batch);
            CHECK(!memcmp(vram, serial, sizeof(vram)));
        } else
            memcpy(serial, vram, sizeof(serial));
    }
}

/* A colour and a depth buffer in a Morton order draw, fill and blit each pixel where its order puts it, as the same
   buffers in rows do, on the interpreter and on four threads. */
static void
test_morton_buffers(void)
{
    static uint8_t rows_ram[PAGED_SIZE];
    static uint8_t morton_ram[PAGED_SIZE];
    gfx3d_memory_t rows_mem   = { rows_ram, sizeof(rows_ram) };
    gfx3d_memory_t morton_mem = { morton_ram, sizeof(morton_ram) };

    for (int threads = 1; threads <= 4; threads += 3) {
        gfx3d_batch_t    *batch = gfx3d_batch_create(&morton_mem, threads);
        gfx3d_state_t     rows;
        gfx3d_state_t     morton;
        gfx3d_vertex_t    v[3];
        gfx3d_fill_t      fill;
        gfx3d_blit_t      op;
        gfx3d_blit_rect_t rect = { 3, 40, 51, 60, 7, 2 };
        uint32_t          seed = 13;

        memset(rows_ram, 0x5a, sizeof(rows_ram));
        memset(morton_ram, 0x5a, sizeof(morton_ram));
        paged_state(&rows, &rows_mem);
        morton = rows;
        for (int b = 0; b < 2; b++) {
            gfx3d_buffer_t *buf = b ? &morton.depth_buffer : &morton.color_buffer;

            buf->layout      = b ? GFX3D_LAYOUT_COMPACT_MORTON : GFX3D_LAYOUT_MORTON;
            buf->log2_width  = 6;
            buf->log2_height = 6;
        }
        for (int i = 0; i < 30; i++) {
            random_triangle(&seed, v);
            for (int k = 0; k < 3; k++) {
                v[k].x *= 2.0f;
                v[k].y *= 2.0f;
            }
            gfx3d_draw_triangle(&rows_mem, &rows, &v[0], &v[1], &v[2], 0.5f);
            if (batch)
                gfx3d_batch_draw(batch, &morton, NULL, &v[0], &v[1], &v[2], 0.5f);
            else
                gfx3d_draw_triangle(&morton_mem, &morton, &v[0], &v[1], &v[2], 0.5f);
        }
        if (batch) {
            gfx3d_batch_flush(batch);
            gfx3d_batch_close(batch);
        }
        memset(&fill, 0, sizeof(fill));
        fill.bytes  = 2;
        fill.left   = 5;
        fill.top    = 3;
        fill.right  = 47;
        fill.bottom = 9;
        fill.value  = 0x1234;
        fill.buffer = rows.color_buffer;
        gfx3d_fill_memory(&rows_mem, &fill);
        fill.buffer = morton.color_buffer;
        gfx3d_fill_memory(&morton_mem, &fill);
        gfx3d_blit_reset(&op);
        op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
        op.outcome[0].rop        = 0x66;
        op.rects                 = &rect;
        op.rect_count            = 1;
        op.dst.buffer            = rows.color_buffer;
        op.source.surface.buffer = rows.depth_buffer;
        gfx3d_blit_memory(&rows_mem, &op);
        op.dst.buffer            = morton.color_buffer;
        op.source.surface.buffer = morton.depth_buffer;
        gfx3d_blit_memory(&morton_mem, &op);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                const uint32_t rc = gfx3d_address(&rows.color_buffer, x, y, 2);
                const uint32_t mc = morton.color_buffer.offset + gfx3d_morton_index(GFX3D_LAYOUT_MORTON, x, y, 6, 6) * 2;
                const uint32_t rz = gfx3d_address(&rows.depth_buffer, x, y, 2);
                const uint32_t mz = morton.depth_buffer.offset + gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, x, y, 6, 6) * 2;

                if (memcmp(rows_ram + rc, morton_ram + mc, 2) || memcmp(rows_ram + rz, morton_ram + mz, 2)) {
                    CHECK(!"a pixel of the buffers in a Morton order differs");
                    y = 64;
                    break;
                }
            }
    }
}

/* A buffer in a block swizzle, pitch bytes a row, from offset. */
static gfx3d_buffer_t
swizzled_buffer(const gfx3d_swizzle_t *s, uint32_t offset, uint32_t pitch)
{
    gfx3d_buffer_t b;

    memset(&b, 0, sizeof(b));
    b.offset  = offset;
    b.pitch   = pitch;
    b.layout  = GFX3D_LAYOUT_SWIZZLE;
    b.swizzle = s;
    return b;
}

/* The depth swizzles put each pixel where their formulas do, at pitches of an odd and an even number of blocks and
   past a group's 4096 bytes, from an offset; buffers alike but for their swizzle's place are the same buffer, and
   are not with another swizzle. */
static void
test_swizzle_address(void)
{
    static const uint32_t pitches[] = { 64, 128, 192, 320, 1024, 2112 };
    gfx3d_swizzle_t       copy      = depth32_blocks;
    gfx3d_buffer_t        a         = swizzled_buffer(&depth32_blocks, 0x10040, 256);
    gfx3d_buffer_t        b         = swizzled_buffer(&copy, 0x10040, 256);

    for (int k = 0; k < 2; k++) {
        const gfx3d_swizzle_t *s     = k ? &depth16_blocks : &depth32_blocks;
        const unsigned int     bytes = k ? 2 : 4;

        for (size_t p = 0; p < (sizeof(pitches) / sizeof(pitches[0])); p++) {
            const gfx3d_buffer_t buf = swizzled_buffer(s, 0x10040, pitches[p]);
            int                  bad = 0;

            for (uint32_t y = 0; y < 100; y++)
                for (uint32_t x = 0; x < (pitches[p] / bytes); x++)
                    bad += gfx3d_address(&buf, (int) x, (int) y, bytes) != (buf.offset + swizzle_reference(s, buf.pitch, x, y));
            if (bad)
                fprintf(stderr, "swizzle address: %d of %u-byte pixels misplaced at pitch %u\n", bad, bytes, pitches[p]);
            CHECK(!bad);
        }
    }
    CHECK(gfx3d_same_buffer(&a, &b));
    b.swizzle = &depth16_blocks;
    CHECK(!gfx3d_same_buffer(&a, &b));
}

/* A block swizzle's run is the pixels its low x bits put one after another, from x up to the next multiple of 2^r for
   r of them: 3 in both depth swizzles; 2 where x2's address bit also takes y0, or the block number's bit 0, and where
   x2 lies past a block 4 wide. Each run's pixels follow one another. */
static void
test_swizzle_run(void)
{
    /* 8 x 2 blocks of 4-byte pixels: x0 and x1, then x2 ^ y0, then y0 */
    static const gfx3d_swizzle_t shared = {
        .log2_block_width  = 3,
        .log2_block_height = 1,
        .low_bits          = 6,
        .block_bits        = 0,
        .bit[2]            = { .x = 1 },
        .bit[3]            = { .x = 2 },
        .bit[4]            = { .x = 4, .y = 1 },
        .bit[5]            = { .y = 1 },
    };
    /* the same, x2 ^ the block number's bit 0 in place of x2 ^ y0 */
    static const gfx3d_swizzle_t blocked = {
        .log2_block_width  = 3,
        .log2_block_height = 1,
        .low_bits          = 6,
        .block_bits        = 0,
        .bit[2]            = { .x = 1 },
        .bit[3]            = { .x = 2 },
        .bit[4]            = { .x = 4, .block = 1 },
        .bit[5]            = { .y = 1 },
    };
    /* 4 x 2 blocks of 4-byte pixels: x0 and x1, then x2, which the block number holds too, then y0 */
    static const gfx3d_swizzle_t past = {
        .log2_block_width  = 2,
        .log2_block_height = 1,
        .low_bits          = 6,
        .block_bits        = 0,
        .bit[2]            = { .x = 1 },
        .bit[3]            = { .x = 2 },
        .bit[4]            = { .x = 4 },
        .bit[5]            = { .y = 1 },
    };
    static const struct {
        const gfx3d_swizzle_t *swizzle;
        unsigned int           bytes;
        int                    bits;
    } cases[] = {
        { &depth32_blocks, 4, 3 },
        { &depth16_blocks, 2, 3 },
        { &shared,         4, 2 },
        { &blocked,        4, 2 },
        { &past,           4, 2 }
    };

    for (size_t c = 0; c < (sizeof(cases) / sizeof(cases[0])); c++) {
        const gfx3d_buffer_t b     = swizzled_buffer(cases[c].swizzle, 64, 384);
        const unsigned int   bytes = cases[c].bytes;
        const int            whole = 1 << cases[c].bits;
        int                  bad   = 0;

        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 96; x++)
                for (int len = 1; len <= 12; len += 11) {
                    const int left = whole - (x & (whole - 1));
                    const int n    = gfx3d_run(&b, x, x + len, bytes);

                    bad += n != ((left < len) ? left : len);
                    for (int i = 1; i < n; i++)
                        bad += gfx3d_address(&b, x + i, y, bytes) != (gfx3d_address(&b, x, y, bytes) + (uint32_t) i * bytes);
                }
        if (bad)
            fprintf(stderr, "swizzle run: case %d, %d runs wrong\n", (int) c, bad);
        CHECK(!bad);
    }
}

/* The bytes a rectangle of a swizzled buffer spans hold every pixel of it. */
static void
test_swizzle_span(void)
{
    uint32_t seed = 5;

    for (int k = 0; k < 2; k++)
        for (int p = 0; p < 2; p++) {
            const unsigned int   bytes = k ? 2 : 4;
            const gfx3d_buffer_t b     = swizzled_buffer(k ? &depth16_blocks : &depth32_blocks, 0x4000, p ? 320 : 192);
            int                  bad   = 0;

            for (int i = 0; i < 200; i++) {
                int      x0;
                int      y0;
                int      x1;
                int      y1;
                uint64_t begin;
                uint64_t end;

                seed = seed * 1103515245u + 12345u;
                x0   = (int) ((seed >> 8) % (b.pitch / bytes));
                x1   = x0 + (int) ((seed >> 16) % ((b.pitch / bytes) - (uint32_t) x0));
                y0   = (int) ((seed >> 4) % 70);
                y1   = y0 + (int) ((seed >> 20) % 40);
                gfx3d_buffer_span(&b, bytes, x0, y0, x1, y1, &begin, &end);
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++) {
                        const uint32_t at = swizzle_place(&b, x, y, bytes);

                        bad += (at < begin) || ((at + bytes) > end);
                    }
            }
            CHECK(!bad);
        }
}

/* Two block swizzles' colour and depth buffers, of 16-bit pixels and of 32-bit ones, draw, fill and blit each pixel
   where their formulas put it, as the same buffers in rows do: on the interpreter, on four threads, through the
   software renderer with its rows compiled, and in a paged memory on the interpreter and on four threads. The span
   compiler takes no state with either buffer in a swizzle. */
static void
test_swizzle_buffers(void)
{
    enum { TEXELS = 2 * 16384,
           SIZE   = TEXELS + 1024,
           PAGES  = SIZE >> PAGED_LOG2 };
    static uint8_t    rows_ram[SIZE];
    static uint8_t    swizzled_ram[SIZE];
    static uint32_t   table[PAGES];
    gfx3d_jit_t      *jit  = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_blit_rect_t rect = { 3, 40, 51, 60, 7, 2 };
    gfx3d_blit_rect_t over = { 10, 12, 50, 40, 7, 9 };

    for (uint32_t i = 0; i < PAGES; i++)
        table[i] = ((i * 37u + 11u) % PAGES) << PAGED_LOG2;
    for (int wide = 0; wide < 2; wide++)
        for (int mode = 0; mode < 5; mode++) {
            const gfx3d_swizzle_t *swizzle      = wide ? &depth32_blocks : &depth16_blocks;
            const unsigned int     bytes        = wide ? 4 : 2;
            gfx3d_memory_t         rows_mem     = { rows_ram, sizeof(rows_ram) };
            gfx3d_memory_t         swizzled_mem = { swizzled_ram, sizeof(swizzled_ram) };
            gfx3d_renderer_t      *renderer     = NULL;
            gfx3d_batch_t         *batch        = NULL;
            gfx3d_state_t          rows;
            gfx3d_state_t          swizzled;
            gfx3d_vertex_t         v[3];
            gfx3d_fill_t           fill;
            gfx3d_blit_t           op;
            uint32_t               seed = 17;
            int                    bad  = 0;

            if (mode >= 3) {
                swizzled_mem.pages      = table;
                swizzled_mem.page_shift = PAGED_LOG2;
            }
            textured_state(&rows, TEXELS);
            rows.color_format        = wide ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565;
            rows.color_buffer.pitch  = 64 * bytes;
            rows.depth_buffer.offset = 16384;
            rows.depth_buffer.pitch  = 64 * bytes;
            rows.depth_bits          = wide ? 24 : 16;
            rows.clip_right          = 64;
            rows.clip_bottom         = 64;
            swizzled                 = rows;
            swizzled.color_buffer    = swizzled_buffer(swizzle, 0, rows.color_buffer.pitch);
            swizzled.depth_buffer    = swizzled_buffer(swizzle, 16384, rows.depth_buffer.pitch);
            if (jit) {
                gfx3d_state_t one = rows;

                CHECK(gfx3d_jit_span(jit, &rows) != NULL);
                CHECK(gfx3d_jit_span(jit, &swizzled) == NULL);
                one.color_buffer = swizzled.color_buffer; /* the colour alone in a swizzle, then the depth alone */
                CHECK(gfx3d_jit_span(jit, &one) == NULL);
                one              = rows;
                one.depth_buffer = swizzled.depth_buffer;
                CHECK(gfx3d_jit_span(jit, &one) == NULL);
            }

            /* the same bytes but for the buffers, whose pixels are alike where each layout puts them */
            for (uint32_t a = 0; a < SIZE; a++)
                rows_ram[a] = *gfx3d_memory_ptr(&swizzled_mem, a) = (uint8_t) (a * 7 + (a >> 8));
            for (int y = 0; y < 64; y++)
                for (int x = 0; x < 64; x++)
                    for (int z = 0; z < 2; z++) {
                        const uint32_t value = ((uint32_t) (x * 131 + y * 71 + z * 29) * 2654435761u) >> 3;

                        gfx3d_store_le(rows_ram + gfx3d_address(z ? &rows.depth_buffer : &rows.color_buffer, x, y, bytes), bytes, value);
                        gfx3d_store_le(gfx3d_memory_ptr(&swizzled_mem, swizzle_place(z ? &swizzled.depth_buffer : &swizzled.color_buffer, x, y, bytes)),
                                       bytes, value);
                    }

            if ((mode == 1) || (mode == 4))
                batch = gfx3d_batch_create(&swizzled_mem, 4);
            if (mode == 2) {
                renderer = gfx3d_renderer_create(&swizzled_mem, GFX3D_BACKEND_SOFTWARE);
                if (!renderer)
                    continue;
                gfx3d_renderer_set_threads(renderer, 4);
                gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
            }
            for (int i = 0; i < 30; i++) {
                random_triangle(&seed, v);
                for (int k = 0; k < 3; k++) {
                    v[k].x *= 2.0f;
                    v[k].y *= 2.0f;
                }
                gfx3d_draw_triangle(&rows_mem, &rows, &v[0], &v[1], &v[2], 0.5f);
                if (renderer)
                    gfx3d_draw(renderer, &swizzled, &v[0], &v[1], &v[2], 0.5f);
                else if (batch)
                    gfx3d_batch_draw(batch, &swizzled, NULL, &v[0], &v[1], &v[2], 0.5f);
                else
                    gfx3d_draw_triangle(&swizzled_mem, &swizzled, &v[0], &v[1], &v[2], 0.5f);
                if (i == 20) {
                    gfx3d_draw_line(&rows_mem, &rows, &v[0], &v[1], 1, 0.5f);
                    if (renderer)
                        gfx3d_line(renderer, &swizzled, &v[0], &v[1], 1, 0.5f);
                    else if (batch)
                        gfx3d_batch_draw_line(batch, &swizzled, NULL, &v[0], &v[1], 1, 0.5f, NULL);
                    else
                        gfx3d_draw_line(&swizzled_mem, &swizzled, &v[0], &v[1], 1, 0.5f);
                }
            }
            if (batch) {
                gfx3d_batch_flush(batch);
                gfx3d_batch_close(batch);
            }

            /* a fill; a blit from the depth into the colour; the colour over itself as copied, and walked */
            memset(&fill, 0, sizeof(fill));
            fill.bytes  = bytes;
            fill.left   = 5;
            fill.top    = 3;
            fill.right  = 47;
            fill.bottom = 21;
            fill.value  = 0x12345678;
            gfx3d_blit_reset(&op);
            op.dst.format            = rows.color_format;
            op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface.format = rows.color_format;
            op.rect_count            = 1;
            for (int k = 0; k < 2; k++) {
                const gfx3d_state_t  *st = k ? &swizzled : &rows;
                const gfx3d_memory_t *m  = k ? &swizzled_mem : &rows_mem;

                fill.buffer = st->color_buffer;
                if (k && renderer)
                    gfx3d_fill(renderer, &fill);
                else
                    gfx3d_fill_memory(m, &fill);
                op.dst.buffer = st->color_buffer;
                for (int b = 0; b < 3; b++) {
                    op.source.surface.buffer = b ? st->color_buffer : st->depth_buffer;
                    op.rects                 = b ? &over : &rect;
                    op.order                 = (b == 2) ? GFX3D_BLIT_WALKED : GFX3D_BLIT_AS_COPIED;
                    op.outcome[0].rop        = b ? 0xcc : 0x66;
                    if (k && renderer)
                        gfx3d_blit(renderer, &op);
                    else
                        gfx3d_blit_memory(m, &op);
                }
            }
            if (renderer) {
                gfx3d_synchronize(renderer);
                gfx3d_renderer_close(renderer);
            }

            for (int y = 0; y < 64; y++)
                for (int x = 0; x < 64; x++)
                    for (int z = 0; z < 2; z++) {
                        const gfx3d_buffer_t *r = z ? &rows.depth_buffer : &rows.color_buffer;
                        const gfx3d_buffer_t *s = z ? &swizzled.depth_buffer : &swizzled.color_buffer;

                        bad += memcmp(rows_ram + gfx3d_address(r, x, y, bytes), gfx3d_memory_ptr(&swizzled_mem, swizzle_place(s, x, y, bytes)), bytes) != 0;
                    }
            if (bad)
                fprintf(stderr, "swizzled buffers: %d-byte pixels, mode %d, %d pixels differ\n", bytes, mode, bad);
            CHECK(!bad);
        }
    gfx3d_jit_close(jit);
}

/* A copy as copied within a swizzled buffer, or from one over the same bytes some blocks on, takes each texel as
   memory held it before the copy: wherever the rectangles' bytes interleave, and whichever way their addresses run
   against their rows. */
static void
test_swizzle_copies(void)
{
    static uint8_t       ram[32768];
    static uint8_t       before[sizeof(ram)];
    static uint8_t       expected[sizeof(ram)];
    const gfx3d_memory_t m    = { ram, sizeof(ram) };
    uint32_t             seed = 23;

    for (int k = 0; k < 2; k++) {
        const unsigned int bytes = k ? 2 : 4;
        int                bad   = 0;

        for (int i = 0; i < 300; i++) {
            gfx3d_blit_t      op;
            gfx3d_blit_rect_t rect;
            int               w;
            int               h;
            uint32_t          from;

            for (uint32_t a = 0; a < sizeof(ram); a++)
                ram[a] = before[a] = expected[a] = (uint8_t) (a * 13 + i + (a >> 9));
            /* a rectangle w by h, read from a buffer some blocks on, or from the buffer itself */
            seed        = seed * 1103515245u + 12345u;
            w           = 1 + (int) ((seed >> 8) % 48);
            h           = 1 + (int) ((seed >> 16) % 48);
            from        = ((seed >> 4) % 12) * 1024;
            seed        = seed * 1103515245u + 12345u;
            rect.left   = (int) ((seed >> 8) % (uint32_t) (65 - w));
            rect.top    = (int) ((seed >> 16) % (uint32_t) (65 - h));
            rect.right  = rect.left + w;
            rect.bottom = rect.top + h;
            seed        = seed * 1103515245u + 12345u;
            rect.src_x  = (int) ((seed >> 8) % (uint32_t) (65 - w));
            rect.src_y  = (int) ((seed >> 16) % (uint32_t) (65 - h));
            gfx3d_blit_reset(&op);
            op.dst.format            = k ? GFX3D_FMT_RGB565 : GFX3D_FMT_ARGB8888;
            op.dst.buffer            = swizzled_buffer(k ? &depth16_blocks : &depth32_blocks, 0, 64 * bytes);
            op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface.format = op.dst.format;
            op.source.surface.buffer = swizzled_buffer(op.dst.buffer.swizzle, from, 64 * bytes);
            op.rects                 = &rect;
            op.rect_count            = 1;
            op.order                 = GFX3D_BLIT_AS_COPIED;
            op.outcome[0].rop        = 0xcc;
            gfx3d_blit_memory(&m, &op);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    memcpy(expected + swizzle_place(&op.dst.buffer, rect.left + x, rect.top + y, bytes),
                           before + swizzle_place(&op.source.surface.buffer, rect.src_x + x, rect.src_y + y, bytes), bytes);
            bad += memcmp(ram, expected, sizeof(ram)) != 0;
        }
        if (bad)
            fprintf(stderr, "swizzled copies: %d-byte pixels, %d of 300 copies differ\n", bytes, bad);
        CHECK(!bad);
    }
}

/* Many triangles drawn by four threads leave video memory exactly as drawing them one by one does. */
static void
test_batch_matches_serial(void)
{
    static uint8_t    expected[sizeof(vram)];
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_vertex_t    v[3];
    uint32_t          seed;

    if (!renderer)
        return;
    textured_state(&st, sizeof(vram) - 32); /* texels past both buffers */
    for (int pass = 0; pass < 2; pass++) {
        memset(vram, 0, sizeof(vram));
        for (int i = 0; i < 32; i++)
            vram[sizeof(vram) - 32 + i] = (uint8_t) (i * 37);
        gfx3d_renderer_set_threads(renderer, pass ? 4 : 1);
        seed = 1;
        for (int i = 0; i < 200; i++) {
            random_triangle(&seed, v);
            st.blend     = i & 1;
            st.blend_src = GFX3D_BLEND_SRC_ALPHA;
            st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
            gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        }
        if (pass)
            CHECK(gfx3d_deferred(renderer));
        gfx3d_synchronize(renderer);
        CHECK(!gfx3d_deferred(renderer));
        if (pass)
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* A colour and a depth buffer in memories of their own are drawn there, at once, and leave the memory drawn to as it
   is: by the interpreter, by a renderer's compiler, and by a renderer of four threads, after the draws before. The
   draw samples, as its texture, what a draw before it wrote to the memory drawn to. A fill there is filled there. */
static void
test_buffer_memory(void)
{
    static uint8_t       color_ram[0x800];
    static uint8_t       depth_ram[0x400];
    const gfx3d_memory_t color_mem = { color_ram, sizeof(color_ram) };
    const gfx3d_memory_t depth_mem = { depth_ram, sizeof(depth_ram) };
    const gfx3d_vertex_t white[3]  = { vertex(0, 0, 0, 0xffffffff), vertex(128, 0, 0, 0xffffffff), vertex(0, 4, 0, 0xffffffff) };
    const gfx3d_vertex_t v[3]      = { vertex(0, 0, 0.5f, 0xff123456), vertex(16, 0, 0.5f, 0xff123456), vertex(0, 16, 0.5f, 0xff123456) };
    gfx3d_renderer_t    *renderer  = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t        rows;
    gfx3d_state_t        st;
    int                  untouched;

    state_rgb565(&rows); /* rows 0-3 of the memory drawn to white: the texture's texels */
    gfx3d_state_reset(&st);
    st.color_format        = GFX3D_FMT_ARGB8888;
    st.color_buffer.offset = 0x400;
    st.color_buffer.pitch  = 16 * 4;
    st.color_buffer.memory = &color_mem;
    st.clip_right          = 16;
    st.clip_bottom         = 16;
    st.depth_test          = 1;
    st.depth_write         = 1;
    st.depth_func          = GFX3D_CMP_LESS;
    st.depth_bits          = 16;
    st.depth_buffer.offset = 0x200;
    st.depth_buffer.pitch  = 16 * 2;
    st.depth_buffer.memory = &depth_mem;
    st.textures            = 1;
    st.texture_function    = GFX3D_TEX_MODULATE;
    small_texture(&st.texture[0], 0);
    for (int pass = 0; pass < 3; pass++) {
        memset(color_ram, 0, sizeof(color_ram));
        memset(depth_ram, 0xff, sizeof(depth_ram));
        for (size_t i = 0; i < sizeof(vram); i++)
            vram[i] = (uint8_t) (i * 13);
        if (!pass) {
            gfx3d_draw_triangle(&mem, &rows, &white[0], &white[1], &white[2], 0.5f);
            gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        } else if (renderer) {
            gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
            gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
            gfx3d_draw(renderer, &rows, &white[0], &white[1], &white[2], 0.5f);
            gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
        }
        CHECK(gfx3d_load_le(color_ram + 0x400 + (2 * 16 + 2) * 4, 4) == 0xff123456);
        CHECK(gfx3d_load_le(depth_ram + 0x200 + (2 * 16 + 2) * 2, 2) == 0x7fff);
        untouched = 1;
        for (size_t i = 0x100; i < sizeof(vram); i++)
            untouched = untouched && (vram[i] == (uint8_t) (i * 13));
        CHECK(untouched);
        if (renderer)
            gfx3d_synchronize(renderer);
    }

    /* a fill there fills that memory, at once */
    {
        gfx3d_fill_t fill;

        memset(&fill, 0, sizeof(fill));
        fill.buffer = st.color_buffer;
        fill.bytes  = 4;
        fill.right  = 16;
        fill.bottom = 2;
        fill.value  = 0x89abcdef;
        if (renderer)
            CHECK(gfx3d_fill(renderer, &fill) == GFX3D_BLIT_LANDED);
        else
            gfx3d_fill_memory(&mem, &fill);
        CHECK(gfx3d_load_le(color_ram + 0x400 + (16 + 15) * 4, 4) == 0x89abcdef);
        untouched = 1;
        for (size_t i = 0x100; i < sizeof(vram); i++)
            untouched = untouched && (vram[i] == (uint8_t) (i * 13));
        CHECK(untouched);
    }
    if (renderer)
        gfx3d_renderer_close(renderer);
}

/* Clears the RGB565 target and draws a white line from (x0, y0) to (x1, y1) on it; returns the pixels drawn. */
static unsigned int
line_on_clear(const gfx3d_state_t *st, float x0, float y0, float x1, float y1, int last_pixel)
{
    const gfx3d_vertex_t a = vertex(x0, y0, 0, 0xffffffff);
    const gfx3d_vertex_t b = vertex(x1, y1, 0, 0xffffffff);

    memset(vram, 0, PITCH * HEIGHT);
    return gfx3d_draw_line(&mem, st, &a, &b, last_pixel, 0.5f);
}

static int
lit_pixels(void)
{
    int n = 0;

    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++)
            n += pixel(x, y) != 0;
    return n;
}

/* A line takes a pixel a step along its major axis, x unless it runs further in y: from the one that holds its
   start to the one that holds its end, or one short of it, and on each the one that holds the line at the step's
   centre, the lesser on a tie; reversed it takes the same pixels; a point takes the pixel that holds it. */
static void
test_line_walk(void)
{
    gfx3d_state_t st;
    int           ok;

    state_rgb565(&st);
    CHECK((line_on_clear(&st, 0, 0, 10, 10, 1) == 11) && (lit_pixels() == 11));
    for (int p = 0; p <= 10; p++)
        CHECK(pixel(p, p));
    CHECK((line_on_clear(&st, 0, 0, 10, 10, 0) == 10) && pixel(9, 9) && !pixel(10, 10));
    CHECK((line_on_clear(&st, 10, 10, 0, 0, 1) == 11) && (lit_pixels() == 11));
    for (int p = 0; p <= 10; p++)
        CHECK(pixel(p, p));
    CHECK((line_on_clear(&st, 10, 10, 0, 0, 0) == 10) && pixel(1, 1) && !pixel(0, 0));

    /* at x = p + 0.5 the line is at y = p + 1, between rows p and p + 1 */
    CHECK((line_on_clear(&st, 0, 0.5f, 10, 10.5f, 1) == 11) && (lit_pixels() == 11));
    for (int p = 0; p <= 10; p++)
        CHECK(pixel(p, p));

    /* shallow: a pixel a column, at y = (p + 0.5) / 4 */
    CHECK((line_on_clear(&st, 0, 0, 16, 4, 1) == 17) && (lit_pixels() == 17));
    ok = 1;
    for (int p = 0; p <= 16; p++)
        ok = ok && pixel(p, (int) ceil((p + 0.5) / 4.0) - 1);
    CHECK(ok);

    /* steep: a pixel a row, at x = (p + 0.5) / 4 */
    CHECK((line_on_clear(&st, 0, 0, 4, 16, 1) == 17) && (lit_pixels() == 17));
    ok = 1;
    for (int p = 0; p <= 16; p++)
        ok = ok && pixel((int) ceil((p + 0.5) / 4.0) - 1, p);
    CHECK(ok);

    /* a point */
    CHECK((line_on_clear(&st, 5.2f, 6.7f, 5.2f, 6.7f, 1) == 1) && pixel(5, 6));
    CHECK(line_on_clear(&st, 5.2f, 6.7f, 5.2f, 6.7f, 0) == 0);

    /* inside the clip rectangle */
    st.clip_left   = 4;
    st.clip_right  = 8;
    st.clip_top    = 2;
    st.clip_bottom = 7;
    CHECK((line_on_clear(&st, 0, 0, 10, 10, 1) == 3) && (lit_pixels() == 3) && pixel(4, 4) && pixel(6, 6));
}

/* A line's attributes go along its major axis, from its start's at its first pixel to its end's at the pixel that
   holds its end: in x, in y, and from right to left. */
static void
test_line_attributes(void)
{
    gfx3d_state_t  st;
    gfx3d_vertex_t a;
    gfx3d_vertex_t b;
    int            ok = 1;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 1;
    memset(vram, 0, sizeof(vram));
    a = vertex(2, 3.5f, 0, 0xff000000);
    b = vertex(12, 3.5f, 0, 0xff0a0a0a);
    CHECK(gfx3d_draw_line(&mem, &st, &a, &b, 1, 0.5f) == 11);
    for (int k = 0; k <= 10; k++)
        ok = ok && (gfx3d_load_le(vram + (3 * WIDTH + 2 + k) * 4, 4) == (0xff000000u | (uint32_t) k * 0x010101u));
    CHECK(ok);

    a = vertex(5.5f, 20, 0, 0xff000000);
    b = vertex(5.5f, 30, 0, 0xff0a0a0a);
    CHECK(gfx3d_draw_line(&mem, &st, &b, &a, 0, 0.5f) == 10);
    ok = 1;
    for (int k = 0; k < 10; k++)
        ok = ok && (gfx3d_load_le(vram + ((30 - k) * WIDTH + 5) * 4, 4) == (0xff000000u | (uint32_t) (10 - k) * 0x010101u));
    CHECK(ok && !gfx3d_load_le(vram + (20 * WIDTH + 5) * 4, 4));
}

/* Lines drawn by a renderer, compiled, and by four threads leave memory as the interpreter draws them one by one. */
static void
test_line_renderer(void)
{
    static uint8_t    expected[sizeof(vram)];
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_vertex_t    v[3];
    uint32_t          seed;

    if (!renderer)
        return;
    textured_state(&st, sizeof(vram) - 32);
    for (int pass = 0; pass < 3; pass++) {
        memset(vram, 0, PITCH * HEIGHT);
        memset(vram + PITCH * HEIGHT, 0xff, PITCH * HEIGHT); /* the depth far */
        for (int i = 0; i < 32; i++)
            vram[sizeof(vram) - 32 + i] = (uint8_t) (i * 37);
        gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        seed = 7;
        for (int i = 0; i < 300; i++) {
            random_triangle(&seed, v);
            st.blend     = i & 1;
            st.blend_src = GFX3D_BLEND_SRC_ALPHA;
            st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
            if (!pass)
                gfx3d_draw_line(&mem, &st, &v[0], &v[1], i & 2, 0.5f);
            else
                gfx3d_line(renderer, &st, &v[0], &v[1], i & 2, 0.5f);
        }
        gfx3d_synchronize(renderer);
        if (pass)
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        else {
            memcpy(expected, vram, sizeof(vram));
            CHECK(lit_pixels() > 200);
        }
    }
    gfx3d_renderer_close(renderer);
}

/* A stipple's place n pixels on, counted afresh from one inside its counts: the pixels from position 0 on. */
static void
stipple_after(const gfx3d_line_stipple_t *s, unsigned int n, gfx3d_line_stipple_t *after)
{
    const unsigned int total = s->position * s->repeat + s->repeated + n;

    *after          = *s;
    after->position = (total / s->repeat) % s->length;
    after->repeated = total % s->repeat;
}

/* Whether a stipple draws walked pixel i, counted afresh. */
static int
stipple_bit(const gfx3d_line_stipple_t *s, unsigned int i)
{
    gfx3d_line_stipple_t at;

    stipple_after(s, i, &at);
    return (s->bits >> at.position) & 1;
}

/* Draws a stippled line, or a wide one of width 3, from (x0, y0) to (x1, y1) on a clear target with a renderer; 1
   when the pixels lit, the fragments counted and the place left are those of walked pixel i, of n, at major pixel
   m0 + i * step, the minor pixels across it q0 to q0 + across - 1, clipped or not, drawn where its bit is set. */
static int
stippled_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *st, float x0, float y0, float x1, float y1,
              int last_pixel, int wide, int m0, int step, unsigned int n, int q0, int across)
{
    static const gfx3d_line_stipple_t start = { 0x5b3, 12, 2, 3, 1 };
    const gfx3d_vertex_t              a     = vertex(x0, y0, 0, 0xffffffff);
    const gfx3d_vertex_t              b     = vertex(x1, y1, 0, 0xffffffff);
    const int                         ymaj  = fabsf(y1 - y0) > fabsf(x1 - x0);
    gfx3d_line_stipple_t              s     = start;
    gfx3d_line_stipple_t              past;
    gfx3d_coverage_t                  c;
    int                               ok    = 1;
    int                               drawn = 0;

    memset(vram, 0, PITCH * HEIGHT);
    c = wide ? gfx3d_stippled_wide_line(renderer, st, &a, &b, 3.0f, 0.5f, &s)
             : gfx3d_stippled_line(renderer, st, &a, &b, last_pixel, 0.5f, &s);
    gfx3d_synchronize(renderer);
    for (unsigned int i = 0; i < n; i++)
        for (int q = q0; q < (q0 + across); q++) {
            const int m  = m0 + (int) i * step;
            const int in = (ymaj ? m : q) >= st->clip_top;
            const int on = stipple_bit(&start, i) && in;

            ok &= !pixel(ymaj ? q : m, ymaj ? m : q) == !on;
            drawn += on;
        }
    stipple_after(&start, n, &past);
    return ok && (lit_pixels() == drawn) && (c.fragments == (uint64_t) drawn) && (s.position == past.position)
        && (s.repeated == past.repeated);
}

/* A line under a stipple draws walked pixel i, from v0's end and clipped or not, where the stipple's bit at its place
   i pixels on is set, and leaves the place past its major pixels: left to right and back, steep and clipped, and
   wide both ways; interpreted, compiled and by four threads. */
static void
test_line_stipple(void)
{
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;

    if (!renderer)
        return;
    gfx3d_renderer_set_coverage(renderer, 1);
    state_rgb565(&st);
    for (int pass = 0; pass < 3; pass++) {
        gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        CHECK(stippled_line(renderer, &st, 1, 3.5f, 29, 3.5f, 1, 0, 1, 1, 29, 3, 1));
        CHECK(stippled_line(renderer, &st, 30, 7.5f, 2, 7.5f, 0, 0, 30, -1, 28, 7, 1));
        st.clip_top = 12;
        CHECK(stippled_line(renderer, &st, 5.5f, 2, 5.5f, 30, 1, 0, 2, 1, 29, 5, 1));
        st.clip_top = 0;
        CHECK(stippled_line(renderer, &st, 1, 16.5f, 29, 16.5f, 1, 1, 1, 1, 28, 15, 3));
        CHECK(stippled_line(renderer, &st, 29, 22.5f, 1, 22.5f, 1, 1, 28, -1, 28, 21, 3));
    }
    gfx3d_renderer_close(renderer);
}

/* A draw that samples bytes the batch wrote, or writes bytes the batch sampled, waits for the batch to be drawn. */
static void
test_batch_flushes_before_overlap(void)
{
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t        writer;
    gfx3d_state_t        reader;
    const gfx3d_vertex_t top[3]    = { vertex(0, 0, 0, 0xffffffff), vertex(32, 0, 0, 0xffffffff), vertex(0, 6, 0, 0xffffffff) };
    const gfx3d_vertex_t bottom[3] = { vertex(0, 16, 0, 0xffffffff), vertex(32, 16, 0, 0xffffffff), vertex(0, 31, 0, 0xffffffff) };

    CHECK(batch != NULL);
    if (!batch)
        return;
    state_rgb565(&writer);
    textured_state(&reader, 0); /* the same target; the texture is the start of its first row */
    reader.depth_test  = 0;
    reader.depth_write = 0;

    gfx3d_batch_draw(batch, &writer, NULL, &top[0], &top[1], &top[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &reader, NULL, &bottom[0], &bottom[1], &bottom[2], 0.5f); /* samples what the writer wrote */
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &writer, NULL, &top[0], &top[1], &top[2], 0.5f); /* writes what the reader sampled */
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &writer, NULL, &top[0], &top[1], &top[2], 0.5f); /* neither: joins the batch */
    CHECK(gfx3d_batch_pending(batch) == 2);
    gfx3d_batch_flush(batch);
    CHECK(gfx3d_batch_pending(batch) == 0);
    gfx3d_batch_close(batch);
}

/* A draw whose colour rows lie in the depth rows the batch tests, or whose depth rows lie in the colour rows it draws,
   waits for the batch: other workers draw those bytes as the other buffer's rows. */
static void
test_batch_flushes_across_buffers(void)
{
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t        plain;
    gfx3d_state_t        tested;
    const gfx3d_vertex_t top[3] = { vertex(0, 0, 0, 0xffffffff), vertex(32, 0, 0, 0xffffffff), vertex(0, 6, 0, 0xffffffff) };
    const gfx3d_vertex_t low[3] = { vertex(0, 16, 0, 0xffffffff), vertex(32, 16, 0, 0xffffffff), vertex(0, 22, 0, 0xffffffff) };

    CHECK(batch != NULL);
    if (!batch)
        return;
    state_rgb565(&plain);
    plain.depth_buffer.offset = PITCH * 16; /* depth row y is colour row y + 16 */
    tested                    = plain;
    tested.depth_test         = 1;
    tested.depth_func         = GFX3D_CMP_ALWAYS;

    gfx3d_batch_draw(batch, &tested, NULL, &top[0], &top[1], &top[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &plain, NULL, &low[0], &low[1], &low[2], 0.5f); /* colour over the depth tested */
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &tested, NULL, &top[0], &top[1], &top[2], 0.5f); /* depth under the colour drawn */
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_close(batch);
}

/* The stencil test writes the depth buffer's words without depth writes: a draw sampling them waits for the batch. */
static void
test_batch_flushes_after_stencil(void)
{
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t        stencil;
    gfx3d_state_t        reader;
    const gfx3d_vertex_t top[3]    = { vertex(0, 0, 0, 0xffffffff), vertex(32, 0, 0, 0xffffffff), vertex(0, 6, 0, 0xffffffff) };
    const gfx3d_vertex_t bottom[3] = { vertex(0, 16, 0, 0xffffffff), vertex(32, 16, 0, 0xffffffff), vertex(0, 31, 0, 0xffffffff) };

    CHECK(batch != NULL);
    if (!batch)
        return;
    state_rgb565(&stencil);
    stencil.depth_bits         = 24;
    stencil.depth_shift        = 8;
    stencil.depth_buffer.pitch = PITCH * 2;
    stencil.stencil_test       = 1;
    stencil.stencil_func       = GFX3D_CMP_ALWAYS;
    stencil.stencil_pass       = GFX3D_STENCIL_INCR_WRAP;
    stencil.stencil_mask       = 0xff;
    stencil.stencil_write_mask = 0xff;
    textured_state(&reader, PITCH * HEIGHT); /* the texture is the depth buffer's first words */
    reader.depth_test  = 0;
    reader.depth_write = 0;

    gfx3d_batch_draw(batch, &stencil, NULL, &top[0], &top[1], &top[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &reader, NULL, &bottom[0], &bottom[1], &bottom[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_close(batch);
}

/* A level stored in tiles spans whole bands of rows: a draw into its band's rows below its own waits for the batch
   that samples it. */
static void
test_batch_tiled_level_bands(void)
{
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t        writer;
    gfx3d_state_t        reader;
    const gfx3d_vertex_t lower[3] = { vertex(0, 3, 0, 0xffffffff), vertex(32, 3, 0, 0xffffffff), vertex(0, 3.9f, 0, 0xffffffff) };
    const gfx3d_vertex_t far[3]   = { vertex(0, 20, 0, 0xffffffff), vertex(32, 20, 0, 0xffffffff), vertex(0, 24, 0, 0xffffffff) };

    if (!batch)
        return;
    state_rgb565(&writer);
    textured_state(&reader, 0); /* the texture is the target's first two rows, in tiles four rows high */
    reader.depth_test                  = 0;
    reader.depth_write                 = 0;
    reader.texture[0].log2_width       = 5;
    reader.texture[0].log2_height      = 1;
    reader.texture[0].tiled_levels     = 1;
    reader.texture[0].log2_tile_width  = 4;
    reader.texture[0].log2_tile_height = 2;

    gfx3d_batch_draw(batch, &reader, NULL, &far[0], &far[1], &far[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &writer, NULL, &lower[0], &lower[1], &lower[2], 0.5f); /* rows 2 to 5: in the band */
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_close(batch);
}

/* A draw to another target waits for the batch, whose rows may sit in that target's bytes. */
static void
test_batch_flushes_on_target_change(void)
{
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0xffffffff), vertex(8, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };

    if (!batch)
        return;
    state_rgb565(&st);
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 2);
    st.color_buffer.pitch = PITCH / 2;
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_close(batch);
}

/* Only the clip bounds a draw, not its rows: a draw whose columns pass the end of its colour or depth rows writes
   bytes of later rows, which other workers draw, so it is drawn at once, after the batch. One that reaches the last
   column of its rows and no further is batched. In a swizzle, the columns past a row's last whole block lie in the
   next row of blocks. */
static void
test_batch_draws_past_the_row_at_once(void)
{
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t        st;
    const gfx3d_vertex_t eighth[3]  = { vertex(0, 0, 0, 0xffffffff), vertex(8, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };
    const gfx3d_vertex_t half[3]    = { vertex(0, 0, 0, 0xffffffff), vertex(16, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };
    const gfx3d_vertex_t full[3]    = { vertex(0, 0, 0, 0xffffffff), vertex(WIDTH, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };
    const gfx3d_vertex_t past[3]    = { vertex(24, 0, 0, 0xffffffff), vertex(48, 0, 0, 0xffffffff), vertex(24, 8, 0, 0xffffffff) };
    const gfx3d_vertex_t blocks[3]  = { vertex(0, 0, 0, 0xffffffff), vertex(60, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };
    const gfx3d_vertex_t partial[3] = { vertex(64, 0, 0, 0xffffffff), vertex(76, 0, 0, 0xffffffff), vertex(64, 8, 0, 0xffffffff) };

    if (!batch)
        return;
    state_rgb565(&st);
    st.clip_right = 2 * WIDTH;
    gfx3d_batch_draw(batch, &st, NULL, &full[0], &full[1], &full[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &st, NULL, &past[0], &past[1], &past[2], 0.5f); /* past the colour rows */
    CHECK(gfx3d_batch_pending(batch) == 0);

    /* depth rows a quarter as wide */
    st.depth_test         = 1;
    st.depth_write        = 1;
    st.depth_func         = GFX3D_CMP_ALWAYS;
    st.depth_buffer.pitch = PITCH / 4;
    gfx3d_batch_draw(batch, &st, NULL, &eighth[0], &eighth[1], &eighth[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &st, NULL, &half[0], &half[1], &half[2], 0.5f); /* past the depth rows */
    CHECK(gfx3d_batch_pending(batch) == 0);
    st.depth_test  = 0;
    st.depth_write = 0;
    gfx3d_batch_draw(batch, &st, NULL, &half[0], &half[1], &half[2], 0.5f); /* without depth, within its rows */
    CHECK(gfx3d_batch_pending(batch) == 1);

    /* tiled rows: a tile row of 8 lines, 8 pixels to a tile */
    st.color_buffer.layout           = GFX3D_LAYOUT_TILES;
    st.color_buffer.log2_tile_width  = 4;
    st.color_buffer.log2_tile_height = 3;
    st.color_buffer.pitch            = PITCH * 8;
    gfx3d_batch_flush(batch);
    gfx3d_batch_draw(batch, &st, NULL, &full[0], &full[1], &full[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &st, NULL, &past[0], &past[1], &past[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 0);

    /* swizzled rows of 80 pixels: two blocks 32 wide, and columns past them that are the next row of blocks' */
    st.color_buffer = swizzled_buffer(&depth16_blocks, 0, 80 * 2);
    st.clip_right   = 80;
    gfx3d_batch_flush(batch);
    gfx3d_batch_draw(batch, &st, NULL, &blocks[0], &blocks[1], &blocks[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &st, NULL, &partial[0], &partial[1], &partial[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 0);
    gfx3d_batch_close(batch);
}

/* A palette changed between two draws reaches each draw as it was when it was drawn. */
static void
test_batch_keeps_palette(void)
{
    static uint8_t       expected[sizeof(vram)];
    static uint32_t      palette[256];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t        st;
    const gfx3d_vertex_t a[3] = { vertex(0, 0, 0, 0xffffffff), vertex(32, 0, 0, 0xffffffff), vertex(0, 16, 0, 0xffffffff) };
    const gfx3d_vertex_t b[3] = { vertex(0, 16, 0, 0xffffffff), vertex(32, 16, 0, 0xffffffff), vertex(0, 32, 0, 0xffffffff) };

    if (!renderer)
        return;
    textured_state(&st, sizeof(vram) - 16);
    st.depth_test         = 0;
    st.depth_write        = 0;
    st.texture[0].format  = GFX3D_FMT_CI8;
    st.texture[0].palette = palette;
    st.texture_function   = GFX3D_TEX_REPLACE;
    for (int pass = 0; pass < 2; pass++) {
        memset(vram, 0, sizeof(vram));
        gfx3d_renderer_set_threads(renderer, pass ? 4 : 1);
        palette[0] = 0xff00ff00;
        gfx3d_draw(renderer, &st, &a[0], &a[1], &a[2], 0.5f);
        palette[0] = 0xffff0000;
        gfx3d_draw(renderer, &st, &b[0], &b[1], &b[2], 0.5f);
        gfx3d_synchronize(renderer);
        if (pass)
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* A batch of more paletted states than it first has room for keeps each state's palette. The C library overwrites what
   it frees, and a block behind the states keeps them from growing in place, so that a palette left where they were
   shows. */
static void
test_batch_keeps_palettes_of_many_states(void)
{
    enum { COUNT = 64 };
    void           *behind[COUNT];
    gfx3d_memory_t  serial_mem;
    static uint8_t  serial_vram[sizeof(vram)];
    static uint32_t palettes[COUNT][256];
    gfx3d_state_t   st;
    gfx3d_batch_t  *batch;

    serial_mem      = mem;
    serial_mem.base = serial_vram;
    memset(vram, 0, sizeof(vram));
    memset(serial_vram, 0, sizeof(serial_vram));
    state_rgb565(&st);
    st.textures = 1;
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].format          = GFX3D_FMT_CI8;
    st.texture[0].log2_width      = 2;
    st.texture[0].log2_height     = 2;
    st.texture[0].levels          = 1;
    st.texture[0].level_offset[0] = sizeof(vram) - 16;
    st.texture_function           = GFX3D_TEX_REPLACE;
    batch                         = gfx3d_batch_create(&mem, 4);
    CHECK(batch != NULL);
    if (!batch)
        return;
#ifdef __GLIBC__
    mallopt(M_PERTURB, 0x5a);
    mallopt(M_MMAP_THRESHOLD, 1 << 25); /* blocks that can be left behind, not remapped */
#endif
    for (int i = 0; i < COUNT; i++) { /* each in a cell of 4 pixels of its own */
        const float          x    = (float) ((i % (WIDTH / 4)) * 4);
        const float          y    = (float) ((i / (WIDTH / 4)) * 4);
        const gfx3d_vertex_t v[3] = { vertex(x, y, 0.0f, 0xffffffff), vertex(x + 4, y, 0.0f, 0xffffffff), vertex(x, y + 4, 0.0f, 0xffffffff) };

        for (int k = 0; k < 256; k++)
            palettes[i][k] = 0xff000000u | ((uint32_t) (i * 37 + k * 5) * 0x10101u);
        st.texture[0].palette = palettes[i];
        gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_draw_triangle(&serial_mem, &st, &v[0], &v[1], &v[2], 0.5f);
        behind[i] = malloc(64);
    }
    CHECK(gfx3d_batch_pending(batch) == COUNT); /* drawn together, as a batch of one state each */
    gfx3d_batch_flush(batch);
    gfx3d_batch_close(batch);
    for (int i = 0; i < COUNT; i++)
        free(behind[i]);
#ifdef __GLIBC__
    mallopt(M_PERTURB, 0);
#endif
    CHECK(!memcmp(vram, serial_vram, sizeof(vram)));
}

/* The interpreter as a span. */
static void
interpreted_span(const gfx3d_span_memory_t *m, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
                 const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    gfx3d_shade_span(&m->mem, st, y, x0, x1, start, dx, dy);
}

/* A stand-in compiler: every state compiles to the interpreter itself, except states with alpha testing, which it
   refuses; it counts its calls. */
static int compiles;

static gfx3d_span_fn
compile_to_interpreter(uint8_t *code, size_t cap, size_t *used, const gfx3d_state_t *st)
{
    (void) code;
    (void) cap;
    *used = 0;
    compiles++;
    return st->alpha_test ? NULL : interpreted_span;
}

/* A span that shades nothing, for verify to catch. */
static void
span_draws_nothing(const gfx3d_span_memory_t *m, const gfx3d_state_t *st, int y, int x0, int x1, const gfx3d_attr_t *start,
                   const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    (void) m;
    (void) st;
    (void) y;
    (void) x0;
    (void) x1;
    (void) start;
    (void) dx;
    (void) dy;
}

/* A state compiles once while it is cached, a refused one is not tried again, and another state compiles anew. */
static void
test_jit_cache(void)
{
    gfx3d_jit_t  *jit = gfx3d_jit_create(compile_to_interpreter);
    gfx3d_state_t st;

    CHECK(jit != NULL);
    if (!jit)
        return;
    compiles = 0;
    state_rgb565(&st);
    CHECK(gfx3d_jit_span(jit, &st) == interpreted_span);
    CHECK(gfx3d_jit_span(jit, &st) == interpreted_span);
    CHECK(compiles == 1);
    st.alpha_test = 1;
    CHECK(gfx3d_jit_span(jit, &st) == NULL);
    CHECK(gfx3d_jit_span(jit, &st) == NULL);
    CHECK(compiles == 2);
    st.alpha_test = 0;
    st.specular   = 1;
    CHECK(gfx3d_jit_span(jit, &st) == interpreted_span);
    CHECK(compiles == 3);
    st.specular = 0;
    CHECK(gfx3d_jit_span(jit, &st) == interpreted_span);
    CHECK(compiles == 3);
    gfx3d_jit_close(jit);
}

/* States that differ only in texture stages past their count draw alike: the span cache compiles once for them, by
   the block used last and by the hash, and the batch keeps one state; a stage read, the last of two or three among
   them, or the bytes before or past the stages, tell them apart. A stage past the count is never read, not even a
   palette it points at. */
static void
test_unread_stages(void)
{
    gfx3d_jit_t         *jit   = gfx3d_jit_create(compile_to_interpreter);
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    const gfx3d_vertex_t v[3]  = { vertex(0, 0, 0, 0xffffffff), vertex(8, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };
    gfx3d_state_t        st;
    gfx3d_state_t        other;

    CHECK((jit != NULL) && (batch != NULL));
    if (!jit || !batch)
        return;
    textured_state(&st, 20 * PITCH); /* below the rows drawn, so the batch keeps the draws */
    other                       = st;
    other.texture[1].log2_width = 5;
    other.texture[2].format     = GFX3D_FMT_ARGB8888;
    CHECK(gfx3d_states_alike(&st, &other));
    other.textures = 2; /* stage 1 read */
    st.textures    = 2;
    CHECK(!gfx3d_states_alike(&st, &other));
    st.textures = 1;
    other       = st;
    other.fog   = 1; /* past the stages */
    CHECK(!gfx3d_states_alike(&st, &other));
    other         = st;
    other.gouraud = 0; /* before them */
    CHECK(!gfx3d_states_alike(&st, &other));
    other                        = st;
    other.texture[0].log2_height = 3;
    CHECK(!gfx3d_states_alike(&st, &other));

    compiles = 0;
    (void) gfx3d_jit_span(jit, &st);
    st.texture[2].log2_width = 5;
    (void) gfx3d_jit_span(jit, &st); /* the block used last */
    CHECK(compiles == 1);
    st.texture[0].log2_width = 3;
    (void) gfx3d_jit_span(jit, &st);
    CHECK(compiles == 2);
    st.texture[0].log2_width = 2;
    st.texture[2].log2_width = 6;
    (void) gfx3d_jit_span(jit, &st); /* the hash */
    CHECK(compiles == 2);
    st.textures = 3;
    (void) gfx3d_jit_span(jit, &st);
    st.texture[2].log2_width = 5;
    (void) gfx3d_jit_span(jit, &st);
    CHECK(compiles == 4);

    st.textures = 1;
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    st.texture[1].log2_width = 4;
    st.texture[2].log2_width = 4;
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_batch_states(batch) == 1);
    st.texture[0].log2_width = 3;
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_batch_states(batch) == 2);
    st.texture[1] = st.texture[0];
    st.texture[2] = st.texture[0];
    for (unsigned int n = 2; n <= GFX3D_MAX_TEXTURES; n++) { /* states that differ only in the last stage read */
        const unsigned int before = gfx3d_batch_states(batch);

        st.textures                  = n;
        st.texture[n - 1].log2_width = 2;
        gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
        st.texture[n - 1].log2_width = 3;
        gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_batch_states(batch) == (before + 2));
    }
    st.textures           = 1;
    st.texture[1].format  = GFX3D_FMT_CI8;
    st.texture[1].palette = (const uint32_t *) (uintptr_t) 64; /* unmapped: following it faults */
    st.texture[2].format  = GFX3D_FMT_CI8;
    st.texture[2].palette = (const uint32_t *) (uintptr_t) 128;
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_batch_states(batch) == 7);
    gfx3d_batch_flush(batch);
    gfx3d_batch_close(batch);
    gfx3d_jit_close(jit);
}

static unsigned int held_runs;

static void
count_held_run(void *priv)
{
    (void) priv;
    held_runs++;
}

/* A draw a batch holds runs the span compiled for its state, though the states drawn after it fill the span cache and
   the next takes its block: four threads draw a red triangle, then a state for each block, each its own write mask
   that leaves red alone, below it; the triangle is red. The cache has the held spans run once a turn of it, as it
   first compiles over a block handed out since they last ran, not at each block it compiles over. */
static void
test_jit_keeps_held_spans(void)
{
    const gfx3d_vertex_t v[3]     = { vertex(0, 0, 0, 0xffff0000), vertex(16, 0, 0, 0xffff0000), vertex(0, 16, 0, 0xffff0000) };
    const gfx3d_vertex_t below[3] = { vertex(0, 24, 0, 0xffffffff), vertex(4, 24, 0, 0xffffffff), vertex(0, 28, 0, 0xffffffff) };
    gfx3d_jit_t         *jit      = gfx3d_jit_create(compile_to_interpreter);
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t        st;
    gfx3d_state_t        other;

    CHECK(jit != NULL);
    if (jit) {
        gfx3d_jit_set_holder(jit, count_held_run, NULL);
        held_runs = 0;
        state_rgb565(&st);
        for (unsigned int i = 0; i < 3 * GFX3D_JIT_BLOCKS; i++) { /* the blocks filled, then two turns */
            st.color_write_mask = i;
            (void) gfx3d_jit_span(jit, &st);
        }
        CHECK(held_runs == 2);
        gfx3d_jit_close(jit);
    }

    if (!renderer)
        return;
    gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
    gfx3d_renderer_set_threads(renderer, 4);
    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    other = st;
    for (unsigned int i = 0; i < GFX3D_JIT_BLOCKS; i++) {
        other.color_write_mask = 0x0400 | i;
        gfx3d_draw(renderer, &other, &below[0], &below[1], &below[2], 0.5f);
    }
    gfx3d_synchronize(renderer);
    CHECK(pixel(2, 2) == 0xf800);
    gfx3d_renderer_close(renderer);
}

/* Verify finds a span whose bytes differ from the interpreter's and keeps the interpreter's. */
static void
test_jit_verify(void)
{
    static uint8_t       expected[sizeof(vram)];
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.5f, 0xff336699), vertex(32, 0, 0.5f, 0xff336699), vertex(0, 32, 0.5f, 0xff336699) };
    gfx3d_attr_t         start;
    gfx3d_attr_t         dx;
    gfx3d_attr_t         dy;

    textured_state(&st, sizeof(vram) - 32);
    st.textures = 0;
    memset(&start, 0, sizeof(start));
    memset(&dx, 0, sizeof(dx));
    memset(&dy, 0, sizeof(dy));
    start   = v[0].attr;
    start.z = 0.5f;
    memset(vram, 0, sizeof(vram));
    memset(vram + PITCH * HEIGHT, 0xff, PITCH * HEIGHT);
    gfx3d_shade_span(&mem, &st, 3, 2, 20, &start, &dx, &dy);
    memcpy(expected, vram, sizeof(vram));

    memset(vram, 0, sizeof(vram));
    memset(vram + PITCH * HEIGHT, 0xff, PITCH * HEIGHT);
    CHECK(gfx3d_jit_verify_row(interpreted_span, &span_mem, &st, 3, 2, 20, &start, &dx, &dy));
    CHECK(!memcmp(vram, expected, sizeof(vram)));

    memset(vram, 0, sizeof(vram));
    memset(vram + PITCH * HEIGHT, 0xff, PITCH * HEIGHT);
    CHECK(!gfx3d_jit_verify_row(span_draws_nothing, &span_mem, &st, 3, 2, 20, &start, &dx, &dy));
    CHECK(!memcmp(vram, expected, sizeof(vram)));
}

/* Rows drawn with a compiled span, on worker threads or checked by verify, come out as the interpreter draws them. */
static void
test_compiled_rows(void)
{
    static uint8_t         expected[sizeof(vram)];
    gfx3d_batch_t         *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_state_t          st;
    gfx3d_vertex_t         v[3];
    const gfx3d_compiled_t wrong_checked = { span_draws_nothing, 1 };
    uint32_t               seed;

    if (!batch)
        return;
    textured_state(&st, sizeof(vram) - 32);
    for (int pass = 0; pass < 3; pass++) {
        memset(vram, 0, sizeof(vram));
        memset(vram + PITCH * HEIGHT, 0xff, PITCH * HEIGHT);
        for (int i = 0; i < 32; i++)
            vram[sizeof(vram) - 32 + i] = (uint8_t) (i * 37);
        seed = 3;
        for (int i = 0; i < 50; i++) {
            random_triangle(&seed, v);
            if (pass == 0)
                gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            else if (pass == 1)
                gfx3d_batch_draw(batch, &st, interpreted_span, &v[0], &v[1], &v[2], 0.5f);
            else
                gfx3d_draw_triangle_rows(&mem, &st, &v[0], &v[1], &v[2], 0.5f, 0, 1, &wrong_checked, NULL);
        }
        gfx3d_batch_flush(batch);
        if (pass)
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_batch_close(batch);
}

/* A state whose depth buffer is its colour buffer: the depth is written first and the colour over it, as the
   interpreter writes them. */
static void
test_jit_depth_written_before_color(void)
{
    static uint8_t       jvram[16 * 16 * 4];
    static uint8_t       expected[sizeof(jvram)];
    const gfx3d_memory_t jmem = { jvram, sizeof(jvram) };
    gfx3d_jit_t         *jit  = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t        st;
    gfx3d_compiled_t     code;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.5f, 0xff112233), vertex(16, 0, 0.5f, 0xff112233),
                                  vertex(0, 16, 0.5f, 0xff112233) };

    if (!jit)
        return; /* no compiler on this host */
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 16 * 4;
    st.clip_right         = 16;
    st.clip_bottom        = 16;
    st.depth_write        = 1;
    st.depth_bits         = 32;
    st.depth_buffer       = st.color_buffer;
    memset(jvram, 0, sizeof(jvram));
    gfx3d_draw_triangle(&jmem, &st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(expected, jvram, sizeof(jvram));
    code.fn     = gfx3d_jit_span(jit, &st);
    code.verify = 0;
    CHECK(code.fn != NULL);
    memset(jvram, 0, sizeof(jvram));
    if (code.fn)
        gfx3d_draw_triangle_rows(&jmem, &st, &v[0], &v[1], &v[2], 0.5f, 0, 1, &code, NULL);
    CHECK(!memcmp(jvram, expected, sizeof(jvram)));
    gfx3d_jit_close(jit);
}

/* The next value of a seeded generator, 24 bits. */
static uint32_t
next_random(uint32_t *seed)
{
    *seed = *seed * 1103515245u + 12345u;
    return *seed >> 8;
}

/* An operand of a source as it is. */
static gfx3d_operand_t
operand_of(gfx3d_source_t s)
{
    gfx3d_operand_t o;

    memset(&o, 0, sizeof(o));
    o.source = s;
    return o;
}

/* 255: the operand that weighs by one. */
static gfx3d_operand_t
one(void)
{
    gfx3d_operand_t o = operand_of(GFX3D_SOURCE_ZERO);

    o.complement = 1;
    return o;
}

/* A source as it is: weighed by 255. */
static gfx3d_combine_t
pass_of(gfx3d_source_t s)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.a = operand_of(s);
    c.c = one();
    return c;
}

/* A random operand: every source, as it is or its alpha, complemented or not. */
static gfx3d_operand_t
random_operand(uint32_t *seed)
{
    gfx3d_operand_t o = operand_of((gfx3d_source_t) (next_random(seed) % (GFX3D_SOURCE_FOG + 1)));

    o.alpha      = (next_random(seed) % 4) == 0;
    o.complement = next_random(seed) & 1;
    return o;
}

/* A random combine part: random operands, some 0, with a signed add, every scale and an inverted output. */
static gfx3d_combine_t
random_combine(uint32_t *seed)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.a          = random_operand(seed);
    c.b          = (next_random(seed) & 1) ? random_operand(seed) : operand_of(GFX3D_SOURCE_ZERO);
    c.c          = random_operand(seed);
    c.d          = (next_random(seed) & 1) ? random_operand(seed) : operand_of(GFX3D_SOURCE_ZERO);
    c.signed_add = (next_random(seed) % 4) == 0;
    c.scale      = next_random(seed) % 3;
    c.invert     = (next_random(seed) % 4) == 0;
    return c;
}

/* What the compiler tests draw in: a colour buffer, a depth buffer and textures, COMPILED_BUFFER bytes each; the
   bytes each draw starts from; a palette; and texels for a texture's own memory. */
enum { COMPILED_BUFFER = 64 * 64 * 4 };
static uint8_t              compiled_vram[COMPILED_BUFFER * 3];
static uint8_t              compiled_start[sizeof(compiled_vram)];
static uint8_t              compiled_expected[sizeof(compiled_vram)];
static uint32_t             compiled_palette[256];
static uint8_t              compiled_texels[4096];
static const gfx3d_memory_t compiled_mem = { compiled_vram, sizeof(compiled_vram) };
/* the memory as a compiled span called on its own reads it */
static const gfx3d_span_memory_t compiled_span = {
    { compiled_vram, sizeof(compiled_vram) }
};

static void
compiled_init(void)
{
    uint32_t seed = 5;

    for (size_t i = 0; i < sizeof(compiled_start); i++)
        compiled_start[i] = (uint8_t) (i * 2654435761u >> 13);
    for (size_t i = 0; i < sizeof(compiled_texels); i++)
        compiled_texels[i] = (uint8_t) next_random(&seed);
    for (int i = 0; i < 256; i++)
        compiled_palette[i] = next_random(&seed) * 2654435761u;
}

/* The triangle drawn from compiled_start by the interpreter, then by the span the host compiles for the state: 1
   when both write the same bytes, 0 when they differ, -1 when the state is not compiled. */
static int
compiled_draw_matches(gfx3d_jit_t *jit, const gfx3d_state_t *st, const gfx3d_vertex_t v[3])
{
    gfx3d_compiled_t code;

    memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
    gfx3d_draw_triangle(&compiled_mem, st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(compiled_expected, compiled_vram, sizeof(compiled_vram));
    code.fn     = gfx3d_jit_span(jit, st);
    code.verify = 0;
    if (!code.fn)
        return -1;
    memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
    gfx3d_draw_triangle_rows(&compiled_mem, st, &v[0], &v[1], &v[2], 0.5f, 0, 1, &code, NULL);
    return !memcmp(compiled_vram, compiled_expected, sizeof(compiled_vram));
}

/* A buffer of 64 rows tiled at random, a quarter of the time: tiles of 16 to 128 bytes by 1 to 8 rows, the rows of
   tiles its pitch times their height apart. */
static void
random_tiles(uint32_t *seed, gfx3d_buffer_t *b)
{
    if (next_random(seed) % 4)
        return;
    b->layout           = GFX3D_LAYOUT_TILES;
    b->log2_tile_width  = 4 + next_random(seed) % 4;
    b->log2_tile_height = next_random(seed) % 4;
    b->pitch <<= b->log2_tile_height;
}

/* Colour and depth buffers of every other row or every fourth, alike, a quarter of the time. */
static void
random_interleave(uint32_t *seed, gfx3d_state_t *st)
{
    if (next_random(seed) % 4)
        return;
    st->color_buffer.log2_interleave = st->depth_buffer.log2_interleave = 1 + next_random(seed) % 2;
    st->color_buffer.phase = st->depth_buffer.phase = next_random(seed) % (1u << st->color_buffer.log2_interleave);
}

/* A random unit: one that takes first as it is, weighs first by second, blends from second to first by a stage's
   fraction of a level, as units of stages and colour units are used, or random parts; with a random flip. */
static gfx3d_unit_t
random_unit(uint32_t *seed, gfx3d_source_t first, gfx3d_source_t second)
{
    gfx3d_unit_t u;

    memset(&u, 0, sizeof(u));
    u.rgb.a = operand_of(first);
    u.rgb.c = one();
    switch (next_random(seed) % 4) {
        case 0:
            break;
        case 1:
            u.rgb.c = operand_of(second);
            break;
        case 2:
            u.rgb.b = operand_of(second);
            u.rgb.c = operand_of(GFX3D_SOURCE_LOD_FRACTION);
            u.rgb.d = operand_of(second);
            break;
        default:
            u.rgb = random_combine(seed);
            break;
    }
    u.alpha = (next_random(seed) & 1) ? u.rgb : random_combine(seed);
    u.flip  = (gfx3d_flip_t) (next_random(seed) % 3);
    return u;
}

#if defined(GFX3D_JIT_X86_64)
/* A part given its own product a fourth of the time, and an operand of it quantized an eighth: c only where the part
   weighs by GFX3D_PRODUCT_SHIFT, as the x86-64 compiler weighs it. */
static void
random_part_product(uint32_t *seed, gfx3d_combine_t *k, gfx3d_product_t product)
{
    gfx3d_operand_t *o[4] = { &k->a, &k->b, &k->c, &k->d };
    unsigned int     i;

    if ((next_random(seed) % 4) == 0) {
        k->own_product = 1;
        k->product     = (gfx3d_product_t) (next_random(seed) % 3);
    }
    if (next_random(seed) % 8)
        return;
    i = next_random(seed) % 4;
    if ((i != 2) || ((k->own_product ? k->product : product) == GFX3D_PRODUCT_SHIFT))
        o[i]->quantize = 1;
}

/* Every product for a random combiner, its units' own and quantized operands, and SELECTED by other bits. */
static void
random_unit_products(uint32_t *seed, gfx3d_combiner_t *c)
{
    gfx3d_unit_t *units[GFX3D_MAX_TEXTURES + 2];

    c->product     = (gfx3d_product_t) (next_random(seed) % 3);
    c->select_bits = (next_random(seed) % 4) ? 0 : (uint8_t) next_random(seed);
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        units[i] = &c->stage[i];
    units[GFX3D_MAX_TEXTURES]     = &c->color;
    units[GFX3D_MAX_TEXTURES + 1] = &c->fog;
    for (int i = 0; i < GFX3D_MAX_TEXTURES + 2; i++) {
        random_part_product(seed, &units[i]->rgb, c->product);
        random_part_product(seed, &units[i]->alpha, c->product);
    }
}
#endif

/* A random texture of up to 32x32 texels from offset, or anywhere in its own memory, past whose end it may run;
   its levels one after another, some rows apart by more than their width; with every format, wrap, filter, mipmap
   filter and parity, a fixed or a biased level of detail, colour keys, palette indices, bilinear weights and zero
   extension; the offset past it in the memory drawn to. */
static uint32_t
random_texture(uint32_t *seed, gfx3d_texture_t *tex, uint32_t offset, const uint32_t *palette,
               const gfx3d_memory_t *own)
{
    uint32_t at;

    gfx3d_texture_reset(tex);
    tex->format      = (gfx3d_format_t) (next_random(seed) % 16);
    tex->log2_width  = next_random(seed) % 6;
    tex->log2_height = next_random(seed) % 6;
    tex->levels      = 1 + next_random(seed) % 6;
    tex->memory      = (next_random(seed) % 4) ? NULL : own;
    at               = tex->memory ? (next_random(seed) % own->size) : offset;
    for (unsigned int l = 0; l < tex->levels; l++) {
        const uint32_t     w   = 1u << ((tex->log2_width > l) ? (tex->log2_width - l) : 0);
        const uint32_t     h   = 1u << ((tex->log2_height > l) ? (tex->log2_height - l) : 0);
        const unsigned int bpp = gfx3d_bytes_per_pixel(tex->format);

        tex->level_pitch[l]  = (next_random(seed) % 4) ? 0 : (w + next_random(seed) % 8);
        tex->level_offset[l] = at;
        at += (tex->level_pitch[l] ? tex->level_pitch[l] : w) * h * (bpp ? bpp : 1);
    }
    /* some of the first levels in tiles as wide as a power of two that divides their rows */
    if (!(next_random(seed) % 4)) {
        unsigned int width = 5;

        tex->tiled_levels     = 1 + next_random(seed) % 7;
        tex->log2_tile_height = next_random(seed) % 4;
        for (unsigned int l = 0; l < 3; l++) {
            const uint32_t pitch = tex->level_pitch[l] ? tex->level_pitch[l] : (1u << gfx3d_level_log2(tex->log2_width, l));
            const uint32_t row   = (tex->format == GFX3D_FMT_CI4) ? ((pitch + 1) >> 1) : (pitch * gfx3d_bytes_per_pixel(tex->format));

            if ((tex->tiled_levels >> l) & 1)
                while (row & ((1u << width) - 1))
                    width--;
        }
        tex->log2_tile_width = width;
    }
    tex->palette       = (next_random(seed) % 8) ? palette : NULL;
    tex->zero_extend   = (next_random(seed) % 4) == 0;
    tex->index_shift   = (uint8_t) (next_random(seed) % 4);
    tex->index_mask    = (uint8_t) ((next_random(seed) & 1) ? 0xff : next_random(seed));
    tex->index_base    = (uint8_t) ((next_random(seed) & 1) ? 0 : next_random(seed));
    tex->wrap_s        = (gfx3d_wrap_t) (next_random(seed) % 4);
    tex->wrap_t        = (gfx3d_wrap_t) (next_random(seed) % 4);
    tex->border_color  = next_random(seed) * 2654435761u;
    tex->clamp_width   = (next_random(seed) % 4) ? 0 : (1 + next_random(seed) % 40);
    tex->clamp_height  = (next_random(seed) % 4) ? 0 : (1 + next_random(seed) % 40);
    tex->mag_filter    = (next_random(seed) % 16) ? (gfx3d_filter_t) (next_random(seed) & 1) : GFX3D_FILTER_DISCARD;
    tex->min_filter    = (next_random(seed) % 16) ? (gfx3d_filter_t) (next_random(seed) & 1) : GFX3D_FILTER_DISCARD;
    tex->mip_filter    = (gfx3d_mip_filter_t) (next_random(seed) % 4);
    tex->level_parity  = (gfx3d_parity_t) (next_random(seed) % 3);
    tex->fixed_lod     = (next_random(seed) % 4) == 0;
    tex->lod           = (float) (next_random(seed) % 70) / 10.0f - 1.0f;
    tex->lod_bias      = (next_random(seed) & 1) ? 0.0f : ((float) (next_random(seed) % 40) / 10.0f - 2.0f);
    tex->weight_bits   = (next_random(seed) & 1) ? 0 : (1 + next_random(seed) % 8);
    tex->signed_chroma = next_random(seed) & 1;
    tex->key[0].func   = (next_random(seed) % 3) ? GFX3D_CMP_NEVER : (gfx3d_compare_t) (next_random(seed) % 8);
    tex->key[0].key    = (next_random(seed) & 1) ? (next_random(seed) % 16) : (next_random(seed) * 2654435761u);
    tex->key[0].mask   = (next_random(seed) & 1) ? 0xffffffff : (next_random(seed) * 40503u);
    return tex->memory ? offset : at;
}

/* The samplers' fast path reads every level it takes as the general path does: random textures of every format, in
   rows, tiles, Morton and compact Morton layouts or an order of their own, in flat or paged memory or with levels in
   memories of their own, under every wrap, filter, filter rule, rule of the level of detail, key, key rule and
   key_nearest, opaque or not, offset by part of a texel or not, each sampled at random places beside the general
   path's sample, the key it reports with it, and its nearest texel. */
static void
test_texel_fast_path(void)
{
    static uint8_t      texels[8192];
    static uint8_t      apart[4096];
    static uint32_t     pages[sizeof(texels) >> 8];
    static uint32_t     tables[GFX3D_MAX_LEVELS][2][32];
    static uint32_t     palette[256];
    static uint32_t     codebook[1024];
    gfx3d_texel_order_t order[GFX3D_MAX_LEVELS];
    const gfx3d_memory_t flat  = { texels, sizeof(texels) };
    const gfx3d_memory_t own   = { apart, sizeof(apart) };
    const gfx3d_memory_t paged = { texels, sizeof(texels), pages, 8 };
    uint32_t            seed   = 31;
    int                 differ = 0;

    memset(order, 0, sizeof(order));
    for (size_t i = 0; i < sizeof(texels); i++)
        texels[i] = (uint8_t) next_random(&seed);
    for (size_t i = 0; i < sizeof(apart); i++)
        apart[i] = (uint8_t) next_random(&seed);
    for (int i = 0; i < 256; i++)
        palette[i] = next_random(&seed) * 2654435761u;
    for (int i = 0; i < 1024; i++)
        codebook[i] = next_random(&seed) * 40503u;
    for (size_t i = 0; i < (sizeof(pages) / sizeof(pages[0])); i++)
        pages[i] = (uint32_t) (((i * 7) % (sizeof(pages) / sizeof(pages[0]))) << 8);
    for (int iter = 0; iter < 3000; iter++) {
        gfx3d_texture_t       tex;
        const gfx3d_memory_t *mem;

        random_texture(&seed, &tex, 0, palette, &own);
        tex.format   = (gfx3d_format_t) (next_random(&seed) % (GFX3D_FMT_VQ8 + 1));
        tex.codebook = codebook;
        tex.layout   = (next_random(&seed) % 4) ? GFX3D_LAYOUT_ROWS : ((next_random(&seed) & 1) ? GFX3D_LAYOUT_MORTON : GFX3D_LAYOUT_COMPACT_MORTON);
        if ((next_random(&seed) % 4) == 0) { /* each level's texels in an order: rows' bits swapped about */
            for (unsigned int l = 0; l < GFX3D_MAX_LEVELS; l++) {
                const uint32_t w    = gfx3d_level_size(tex.log2_width, l);
                const uint32_t h    = gfx3d_level_size(tex.log2_height, l);
                const uint32_t flip = next_random(&seed);

                for (uint32_t u = 0; (u < w) && (u < 32); u++)
                    tables[l][0][u] = u ^ (flip & (w - 1));
                for (uint32_t v = 0; (v < h) && (v < 32); v++)
                    tables[l][1][v] = (v ^ ((flip >> 8) & (h - 1))) * w;
                order[l].u = tables[l][0];
                order[l].v = tables[l][1];
            }
            tex.order = order;
        }
        if (!tex.memory && ((next_random(&seed) % 6) == 0))
            tex.memory = &paged;
        for (unsigned int l = 0; l < tex.levels; l++)
            if ((next_random(&seed) % 8) == 0)
                tex.level_memory[l] = &own;
        if ((next_random(&seed) % 6) == 0)
            tex.wrap_s = GFX3D_WRAP_MIRROR_COMPLEMENT;
        if ((next_random(&seed) % 4) == 0) { /* mirrored once, or held to the map */
            tex.wrap_s = (gfx3d_wrap_t) (GFX3D_WRAP_MIRROR_ONCE + next_random(&seed) % 4);
            tex.wrap_t = (gfx3d_wrap_t) (GFX3D_WRAP_MIRROR_ONCE + next_random(&seed) % 4);
        }
        tex.filter_rule  = (next_random(&seed) & 1) ? GFX3D_FILTER_RULE_CELLS : GFX3D_FILTER_RULE_FLOOR;
        tex.lod_rule     = (gfx3d_lod_rule_t) (next_random(&seed) % (GFX3D_LOD_TRIANGLE_W + 1));
        tex.key_nearest  = (next_random(&seed) % 6) == 0;
        tex.key_rule     = (gfx3d_key_rule_t) (next_random(&seed) % 3);
        tex.opaque       = next_random(&seed) & 1;
        tex.pair_chroma  = next_random(&seed) & 1;
        tex.texel_offset = (next_random(&seed) % 3) ? 0.0f : 0.5f;
        mem              = tex.memory ? tex.memory : &flat;
        for (int k = 0; k < 16; k++) {
            const float s   = (float) (next_random(&seed) % 5000) / 1000.0f - 2.0f;
            const float t   = (float) (next_random(&seed) % 5000) / 1000.0f - 2.0f;
            const float lod = (float) (next_random(&seed) % 1000) / 100.0f - 2.0f;
            uint32_t    fast[2];
            uint32_t    slow[2];
            int         keyed[2];

            gfx3d_texel_fast = 1;
            fast[0]          = gfx3d_sample_texture(mem, &tex, s, t, lod, &keyed[0]);
            fast[1]          = gfx3d_nearest_texel(mem, &tex, s, t, lod);
            gfx3d_texel_fast = 0;
            slow[0]          = gfx3d_sample_texture(mem, &tex, s, t, lod, &keyed[1]);
            slow[1]          = gfx3d_nearest_texel(mem, &tex, s, t, lod);
            if ((fast[0] != slow[0]) || (fast[1] != slow[1]) || (keyed[0] != keyed[1])) {
                if (differ++ < 8)
                    fprintf(stderr, "fast texels differ: iteration %d format %d layout %d order %d wrap %d/%d filter %d/%d rule %d lod rule %d: %08x/%08x %d, not %08x/%08x %d\n",
                            iter, tex.format, tex.layout, tex.order != NULL, tex.wrap_s, tex.wrap_t, tex.mag_filter, tex.min_filter,
                            tex.filter_rule, tex.lod_rule, fast[0], fast[1], keyed[0], slow[0], slow[1], keyed[1]);
            }
        }
    }
    gfx3d_texel_fast = 1;
    CHECK(!differ);
}

/* The host's compiler, where it has one, draws every state it compiles exactly as the interpreter does: random
   states and triangles, with colours, depths and texture coordinates out of range, NaN, partial write masks, rows
   that leave video memory, depth in the colour's bytes and texels under the pixels drawn, through up to two random
   texture stages, specular, alpha test, every blend factor, every destination alpha, dither, rounding, fog and
   random combiners. */
static void
test_jit_host_matches_interpreter(void)
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555,
                                              GFX3D_FMT_ARGB4444, GFX3D_FMT_XRGB8888, GFX3D_FMT_ARGB8888 };
    const gfx3d_memory_t        own       = { compiled_texels, sizeof(compiled_texels) };
    gfx3d_jit_t                *jit       = gfx3d_jit_create(gfx3d_jit_host_compile);
    uint32_t                    seed      = 99;
    int                         compiled  = 0;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    for (int iter = 0; iter < 3000; iter++) {
        gfx3d_state_t  st;
        gfx3d_vertex_t v[3];
        unsigned int   bpp;
        int            match;

        gfx3d_state_reset(&st);
        st.color_format        = formats[next_random(&seed) % 6];
        bpp                    = gfx3d_bytes_per_pixel(st.color_format);
        st.color_buffer.pitch  = 64 * bpp;
        st.color_buffer.offset = (next_random(&seed) % 8 == 0) ? (sizeof(compiled_vram) - 30 * 64 * bpp) : 0; /* rows past the end */
        st.color_write_mask    = (next_random(&seed) % 3) ? 0xffffffff : next_random(&seed);
        st.clip_left           = (int) (next_random(&seed) % 8) - 2;
        st.clip_top            = (int) (next_random(&seed) % 8);
        st.clip_right          = 64 - (int) (next_random(&seed) % 8);
        st.clip_bottom         = 64 - (int) (next_random(&seed) % 8);
        st.clip_rects          = (next_random(&seed) % 4) ? 0 : (1 + next_random(&seed) % GFX3D_MAX_CLIP_RECTS);
        for (unsigned int i = 0; i < st.clip_rects; i++) {
            st.clip_rect[i].left    = (int) (next_random(&seed) % 64) - 4;
            st.clip_rect[i].top     = (int) (next_random(&seed) % 64) - 4;
            st.clip_rect[i].right   = st.clip_rect[i].left + (int) (next_random(&seed) % 40);
            st.clip_rect[i].bottom  = st.clip_rect[i].top + (int) (next_random(&seed) % 40);
            st.clip_rect[i].exclude = (next_random(&seed) % 3) == 0;
        }
        st.gouraud             = next_random(&seed) & 1;
        st.depth_test          = next_random(&seed) & 1;
        st.depth_write         = next_random(&seed) & 1;
        st.depth_func          = (gfx3d_compare_t) (next_random(&seed) % 8);
        st.depth_bits          = (next_random(&seed) % 3 == 0) ? 16 : ((next_random(&seed) & 1) ? 24 : 32);
        st.depth_shift         = ((st.depth_bits == 24) && (next_random(&seed) % 4 == 0)) ? 8 : 0;
        st.depth_buffer.pitch  = 64 * 4;
        st.depth_buffer.offset = (next_random(&seed) % 16 == 0) ? st.color_buffer.offset : COMPILED_BUFFER;
        st.specular            = next_random(&seed) & 1;
        st.alpha_test          = next_random(&seed) & 1;
        st.alpha_func          = (gfx3d_compare_t) (next_random(&seed) % 8);
        st.alpha_ref           = (uint8_t) next_random(&seed);
        st.alpha_test_input    = (gfx3d_alpha_input_t) (next_random(&seed) % 3);
        st.blend               = next_random(&seed) & 1;
        st.blend_src           = (gfx3d_blend_t) (next_random(&seed) % 11);
        st.blend_dst           = (gfx3d_blend_t) (next_random(&seed) % 11);
        st.dest_alpha          = (gfx3d_dest_alpha_t) (next_random(&seed) % 7);
#if defined(GFX3D_JIT_X86_64)
        st.blend_product       = (gfx3d_product_t) (next_random(&seed) % 3);
        st.blend_arithmetic    = (gfx3d_blend_arithmetic_t) (next_random(&seed) & 1);
        st.dest_key.mode       = (next_random(&seed) % 4) ? GFX3D_KEY_OFF : ((next_random(&seed) & 1) ? GFX3D_KEY_EQUAL : GFX3D_KEY_NOT_EQUAL);
        st.dest_key.mask       = next_random(&seed) * 2654435761u;
        st.dest_key.key        = next_random(&seed);
        st.dither              = ((next_random(&seed) % 3) == 0) ? (gfx3d_dither_kind_t) (1 + next_random(&seed) % 4) : GFX3D_DITHER_NONE;
        st.dither_matrix       = (gfx3d_dither_matrix_t) (next_random(&seed) % 3);
        st.dither_red_max      = (next_random(&seed) % 4) ? 0 : (uint8_t) (1 + next_random(&seed) % 7);
#else /* what the other compilers compile so far */
        st.dither              = ((next_random(&seed) % 3) == 0) ? GFX3D_DITHER_TRUNCATED : GFX3D_DITHER_NONE;
#endif
        st.round               = next_random(&seed) & 1;
        st.fog                 = next_random(&seed) & 1;
        st.fog_color           = next_random(&seed);
        st.textures            = next_random(&seed) % 3;
        st.perspective         = next_random(&seed) & 1;
        st.texture_function    = (gfx3d_tex_func_t) (next_random(&seed) % 6);
        st.texel_alpha_mask    = (gfx3d_texel_alpha_mask_t) ((next_random(&seed) & 1) ? 0 : (next_random(&seed) % 4));
        st.diffuse_texel       = (next_random(&seed) % 4) == 0;
        random_tiles(&seed, &st.color_buffer);
        random_tiles(&seed, &st.depth_buffer);
        random_interleave(&seed, &st);
        for (unsigned int i = 0, at = 2 * COMPILED_BUFFER; i < st.textures; i++)
            at = random_texture(&seed, &st.texture[i], at, compiled_palette, &own);
        st.combine = next_random(&seed) & 1;
        if (st.combine) {
            for (int i = 0; i < GFX3D_MAX_TEXTURES; i++)
                st.combiner.stage[i] = random_unit(&seed, GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE);
            st.combiner.product   = (gfx3d_product_t) (next_random(&seed) & 1);
            st.combiner.color     = random_unit(&seed, (next_random(&seed) & 1) ? GFX3D_SOURCE_TEXTURE : GFX3D_SOURCE_ITERATED,
                                                GFX3D_SOURCE_ITERATED);
            st.combiner.fog.rgb   = random_combine(&seed);
            st.combiner.fog.alpha = random_combine(&seed);
            st.combiner.color0    = next_random(&seed) * 2654435761u;
            st.combiner.color1    = next_random(&seed) * 40503u;
#if defined(GFX3D_JIT_X86_64)
            random_unit_products(&seed, &st.combiner);
#endif
        }
        for (int k = 0; k < 3; k++) {
            const float x = (float) (next_random(&seed) % 80) - 8.0f;
            const float y = (float) (next_random(&seed) % 80) - 8.0f;

            v[k]          = vertex(x, y, 0, 0);
            v[k].attr.z   = (next_random(&seed) % 16 == 0) ? NAN : ((float) (next_random(&seed) % 1200) / 1000.0f - 0.1f);
            v[k].attr.r   = (float) (next_random(&seed) % 320) - 30.0f;
            v[k].attr.g   = (float) (next_random(&seed) % 320) - 30.0f;
            v[k].attr.b   = (next_random(&seed) % 32 == 0) ? NAN : ((float) (next_random(&seed) % 320) - 30.0f);
            v[k].attr.a   = (float) (next_random(&seed) % 320) - 30.0f;
            v[k].attr.sr  = (float) (next_random(&seed) % 320) - 30.0f;
            v[k].attr.sg  = (next_random(&seed) % 32 == 0) ? NAN : ((float) (next_random(&seed) % 320) - 30.0f);
            v[k].attr.sb  = (float) (next_random(&seed) % 320) - 30.0f;
            v[k].attr.fog = (next_random(&seed) % 32 == 0) ? NAN : ((float) (next_random(&seed) % 1400) / 1000.0f - 0.2f);
            for (int i = 0; i < GFX3D_MAX_TEXTURES; i++) {
                gfx3d_coord_t *c = &v[k].attr.tex[i];

                c->s = (next_random(&seed) % 32 == 0) ? NAN : ((float) (next_random(&seed) % 6000) / 1000.0f - 2.0f);
                c->t = (next_random(&seed) % 32 == 0) ? ((next_random(&seed) & 1) ? 1e12f : -INFINITY)
                                                      : ((float) (next_random(&seed) % 6000) / 1000.0f - 2.0f);
                c->w = (next_random(&seed) % 32 == 0) ? ((next_random(&seed) & 1) ? 0.0f : NAN)
                                                      : ((float) (next_random(&seed) % 2000) / 1000.0f + 0.05f);
            }
        }
        match = compiled_draw_matches(jit, &st, v);
        CHECK(match >= 0);
        if (match < 0)
            continue;
        compiled++;
        if (!match) {
            fprintf(stderr,
                    "compiled span differs: iteration %d format %d gouraud %d depth %d/%d func %d bits %u specular %d "
                    "alpha test %d/%d/%d blend %d %d/%d dest alpha %d dither %d/%d/%u round %d fog %d combine %d/%d "
                    "textures %u perspective %d function %d mask %d diffuse texel %d\n",
                    iter, st.color_format, st.gouraud, st.depth_test, st.depth_write, st.depth_func, st.depth_bits,
                    st.specular, st.alpha_test, st.alpha_func, st.alpha_test_input, st.blend, st.blend_src,
                    st.blend_dst, st.dest_alpha, st.dither, st.dither_matrix, st.dither_red_max, st.round, st.fog, st.combine,
                    st.combiner.product,
                    st.textures, st.perspective, st.texture_function, st.texel_alpha_mask, st.diffuse_texel);
            failures++;
            break;
        }
    }
    CHECK(compiled > 0);
    gfx3d_jit_close(jit);
}

/* A state that draws an 8x8 ARGB8888 texture as it is into a 64x64 ARGB8888 buffer of compiled_vram. */
static void
compiled_texture_state(gfx3d_state_t *st)
{
    gfx3d_state_reset(st);
    st->color_format       = GFX3D_FMT_ARGB8888;
    st->color_buffer.pitch = 64 * 4;
    st->clip_right         = 64;
    st->clip_bottom        = 64;
    st->textures           = 1;
    st->texture_function   = GFX3D_TEX_REPLACE;
    small_texture(&st->texture[0], 2 * COMPILED_BUFFER);
    st->texture[0].format      = GFX3D_FMT_ARGB8888;
    st->texture[0].log2_width  = 3;
    st->texture[0].log2_height = 3;
}

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
/* A span samples a texture with levels stored in tiles itself, but for one of 4-bit texels: each level's entry
   gives its bands of tiles, a level in rows bands of one row. */
static void
test_jit_tiled_levels_inline(void)
{
    gfx3d_state_t st;
    uint32_t      rows;
    uint32_t      step;

    compiled_texture_state(&st);
    st.texture[0].levels           = 2;
    st.texture[0].tiled_levels     = 1;
    st.texture[0].log2_tile_width  = 4;
    st.texture[0].log2_tile_height = 2;
    CHECK(gfx3d_jit_stage_inline(&st, 0));
    gfx3d_jit_level_tiles(&st.texture[0], 0, &rows, &step);
    CHECK((rows == 3) && (step == 64));
    gfx3d_jit_level_tiles(&st.texture[0], 1, &rows, &step);
    CHECK((rows == 0) && (step == 16));
    st.texture[0].format  = GFX3D_FMT_CI4;
    st.texture[0].palette = compiled_palette;
    CHECK(!gfx3d_jit_stage_inline(&st, 0));
    st.texture[0].tiled_levels = 0;
    CHECK(gfx3d_jit_stage_inline(&st, 0));
}
#endif

/* The host's compiler samples every texture format as the interpreter does: nearest and bilinear, with 8-bit or
   4-bit weights, under every wrap; from the memory drawn to, or from a texture's own memory that ends at the
   texture's last byte or within its last texel; with zero extension and a key on the index or the colour, without
   a palette; from a level stored in tiles; and every texel made opaque. */
/* NV3's colour operation and texel offset compiled as the interpreter draws them: each operation, with fog and
   without, the alpha test reading the colour or not, nearest and linear texels at offsets of 0, 0.5 and 0.25. */
static void
test_jit_color_op_and_texel_offset(void)
{
    static const float offsets[] = { 0.0f, 0.5f, 0.25f };
    gfx3d_jit_t       *jit       = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t     v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0.2f, 0x80ff8000);
    v[1] = vertex(48, 0, 0.5f, 0x7f20ff40);
    v[2] = vertex(0, 48, 0.8f, 0x8140a0ff);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = (k == 1) ? 1.25f : -0.25f;
        v[k].attr.tex[0].t = (k == 2) ? 1.25f : -0.25f;
        v[k].attr.fog      = (float) k * 0.4f;
    }
    for (int op = GFX3D_COLOR_AS_IS; op <= GFX3D_COLOR_OPAQUE; op++)
        for (int fog = 0; fog < 2; fog++)
            for (int test = 0; test < 3; test++)
                for (int filter = 0; filter < 2; filter++)
                    for (size_t o = 0; o < (sizeof(offsets) / sizeof(offsets[0])); o++) {
                        gfx3d_state_t st;

                        compiled_texture_state(&st);
                        st.gouraud                 = 1;
                        st.texture_function        = GFX3D_TEX_MODULATE;
                        st.color_op                = (gfx3d_color_op_t) op;
                        st.fog                     = fog;
                        st.fog_color               = 0x3060a0;
                        st.alpha_test              = test != 0;
                        st.alpha_func              = GFX3D_CMP_GREATER_EQUAL;
                        st.alpha_ref               = 0x40;
                        st.alpha_test_input        = (test == 2) ? GFX3D_ALPHA_DIFFUSE : GFX3D_ALPHA_FRAGMENT;
                        st.texture[0].mag_filter   = filter ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
                        st.texture[0].min_filter   = st.texture[0].mag_filter;
                        st.texture[0].texel_offset = offsets[o];
                        if (compiled_draw_matches(jit, &st, v) != 1) {
                            fprintf(stderr, "compiled colour operation %d fog %d test %d filter %d offset %g: not as the interpreter\n",
                                    op, fog, test, filter, offsets[o]);
                            failures++;
                        }
                    }
    gfx3d_jit_close(jit);
}

static void
test_jit_texture_formats(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0, 0xffffffff);
    v[1] = vertex(48, 0, 0, 0xffffffff);
    v[2] = vertex(0, 48, 0, 0xffffffff);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = (k == 1) ? 1.25f : -0.25f;
        v[k].attr.tex[0].t = (k == 2) ? 1.25f : -0.25f;
    }
    for (int format = GFX3D_FMT_RGB332; format <= GFX3D_FMT_DXT5; format++)
        for (int filter = 0; filter < 3; filter++)
            for (int wrap = GFX3D_WRAP_REPEAT; wrap <= GFX3D_WRAP_BORDER; wrap++)
                for (int variant = 0; variant < 6; variant++) {
                    gfx3d_state_t    st;
                    gfx3d_texture_t *tex = &st.texture[0];
                    gfx3d_memory_t   own = { compiled_texels, 0 };
                    uint32_t         bytes;

                    compiled_texture_state(&st);
                    tex->format      = (gfx3d_format_t) format;
                    tex->mag_filter  = filter ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
                    tex->min_filter  = tex->mag_filter;
                    tex->weight_bits = (filter == 2) ? 4 : 0;
                    tex->wrap_s       = (gfx3d_wrap_t) wrap;
                    tex->wrap_t       = (gfx3d_wrap_t) wrap;
                    tex->border_color = 0x9a5b3c1d;
                    tex->palette     = compiled_palette;
                    {
                        uint64_t begin;
                        uint64_t end;

                        gfx3d_level_bytes(tex, 0, &begin, &end);
                        bytes = (uint32_t) (end - begin);
                    }
                    if (variant == 1) /* the memory ends at the texture's last byte */
                        own.size = bytes;
                    else if (variant == 2) /* and within its last texel */
                        own.size = bytes - 1;
                    if (own.size) {
                        tex->memory          = &own;
                        tex->level_offset[0] = 0;
                    }
                    if (variant == 3) {
                        tex->palette     = NULL;
                        tex->zero_extend = 1;
                        tex->key[0].func = ((format == GFX3D_FMT_CI4) || (format == GFX3D_FMT_CI8)) ? GFX3D_CMP_LESS : GFX3D_CMP_EQUAL;
                        tex->key[0].key  = (tex->key[0].func == GFX3D_CMP_LESS) ? 8 : gfx3d_fetch_texel(&compiled_mem, tex, 0, 3, 3, NULL);
                    }
                    if (variant == 4) { /* in tiles of 4 bytes by 2 rows: the 4-bit texels' rows hold one */
                        tex->tiled_levels     = 1;
                        tex->log2_tile_width  = 2;
                        tex->log2_tile_height = 1;
                    }
                    tex->opaque = variant == 5;
                    if (compiled_draw_matches(jit, &st, v) != 1) {
                        fprintf(stderr, "compiled texture differs: format %d filter %d wrap %d variant %d\n", format,
                                filter, wrap, variant);
                        failures++;
                    }
                }
    gfx3d_jit_close(jit);
}

/* The host's compiler leaves a colour or a depth buffer in a memory of its own to the interpreter. */
static void
test_jit_buffer_memory(void)
{
    static uint8_t       other_ram[64];
    const gfx3d_memory_t other = { other_ram, sizeof(other_ram) };
    gfx3d_jit_t         *jit   = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t        st;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    state_rgb565(&st);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_bits  = 16;
    CHECK(gfx3d_jit_span(jit, &st) != NULL);
    st.color_buffer.memory = &other;
    CHECK(gfx3d_jit_span(jit, &st) == NULL);
    st.color_buffer.memory = NULL;
    st.depth_buffer.memory = &other;
    CHECK(gfx3d_jit_span(jit, &st) == NULL);
    gfx3d_jit_close(jit);
}

/* The host's compiler leaves a texture with a level in a memory of its own to the interpreter. */
static void
test_jit_level_memory(void)
{
    static uint8_t       other_ram[64];
    const gfx3d_memory_t other = { other_ram, sizeof(other_ram) };
    gfx3d_jit_t         *jit   = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t        st;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    textured_state(&st, 0);
    st.texture[0].levels          = 2;
    st.texture[0].level_offset[1] = 32;
    st.texture[0].mip_filter      = GFX3D_MIP_NEAREST;
    CHECK(gfx3d_jit_span(jit, &st) != NULL);
    st.texture[0].level_memory[1] = &other;
    CHECK(gfx3d_jit_span(jit, &st) == NULL);
    gfx3d_jit_close(jit);
}

/* The host's compiler leaves a state with a register combiner to the interpreter. */
static void
test_jit_register_combiner(void)
{
    gfx3d_jit_t  *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t st;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    textured_state(&st, 0);
    CHECK(gfx3d_jit_span(jit, &st) != NULL);
    st.register_combine = 1;
    CHECK(gfx3d_jit_span(jit, &st) == NULL);
    gfx3d_jit_close(jit);
}

/* The host's compiler draws what the interpreter does, or leaves the draw to it, under the keys it does not
   compile: the second key, a key on an opaque texture's stored alpha, a key on the nearest texel, and the two rules
   that leave the texels' colour as it is. Each keys the ARGB1555 texels whose alpha is 0. A key on a CI8 texel's
   palette colour it compiles. */
static void
test_jit_texel_keys(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0, 0xffffffff);
    v[1] = vertex(48, 0, 0, 0xffffffff);
    v[2] = vertex(0, 48, 0, 0xffffffff);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = (k == 1) ? 1.25f : -0.25f;
        v[k].attr.tex[0].t = (k == 2) ? 1.25f : -0.25f;
    }
    for (int variant = 0; variant < 5; variant++) {
        gfx3d_state_t      st;
        gfx3d_texture_t   *tex = &st.texture[0];
        gfx3d_texel_key_t *key = &tex->key[(variant == 0) ? 1 : 0];

        compiled_texture_state(&st);
        tex->format      = GFX3D_FMT_ARGB1555;
        tex->mag_filter  = (variant >= 2) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
        tex->min_filter  = tex->mag_filter;
        tex->opaque      = variant == 1;
        tex->key_nearest = variant == 2;
        if (variant >= 3)
            tex->key_rule = (variant == 3) ? GFX3D_KEY_RULE_ANY : GFX3D_KEY_RULE_NEARER_LEVEL;
        key->func        = GFX3D_CMP_EQUAL;
        key->key         = 0;
        key->mask        = 0xff000000;
        if (compiled_draw_matches(jit, &st, v) == 0) {
            fprintf(stderr, "compiled keys differ: variant %d\n", variant);
            failures++;
        }
    }

    /* a CI8 texture keyed on the palette colour of its texel (3, 3): compiled */
    {
        gfx3d_state_t    st;
        gfx3d_texture_t *tex = &st.texture[0];

        compiled_texture_state(&st);
        tex->format    = GFX3D_FMT_CI8;
        tex->palette   = compiled_palette;
        tex->key_color = 1;
        memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
        tex->key[0].key  = gfx3d_fetch_texel(&compiled_mem, tex, 0, 3, 3, NULL);
        tex->key[0].func = GFX3D_CMP_EQUAL;
        CHECK(compiled_draw_matches(jit, &st, v) == 1);
    }
    gfx3d_jit_close(jit);
}

/* The host's compiler combines as the interpreter does: on both products, every scale with and without the signed
   add, each operand as it is, complemented, as its alpha and both, in a texture stage and in the colour unit. */
static void
test_jit_combine_operands(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0, 0x80c04020);
    v[1] = vertex(48, 0, 0, 0x30208010);
    v[2] = vertex(0, 48, 0, 0xf0ff00e0);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = (k == 1) ? 1.0f : 0.0f;
        v[k].attr.tex[0].t = (k == 2) ? 1.0f : 0.0f;
    }
    for (int product = GFX3D_PRODUCT_ROUND; product <= GFX3D_PRODUCT_SHIFT; product++)
        for (unsigned int scale = 0; scale < 3; scale++)
            for (int signed_add = 0; signed_add < 2; signed_add++)
                for (int which = 0; which < 4; which++)
                    for (int form = 1; form < 4; form++) {
                        gfx3d_state_t    st;
                        gfx3d_combine_t  k;
                        gfx3d_operand_t *o[4] = { &k.a, &k.b, &k.c, &k.d };

                        memset(&k, 0, sizeof(k));
                        k.a                  = operand_of(GFX3D_SOURCE_TEXEL);
                        k.b                  = operand_of(GFX3D_SOURCE_ITERATED);
                        k.c                  = operand_of(GFX3D_SOURCE_ITERATED);
                        k.d                  = operand_of(GFX3D_SOURCE_TEXEL);
                        k.scale              = scale;
                        k.signed_add         = signed_add;
                        o[which]->alpha      = form & 1;
                        o[which]->complement = form >> 1;
                        compiled_texture_state(&st);
                        st.gouraud                 = 1;
                        st.combine                 = 1;
                        st.combiner.product        = (gfx3d_product_t) product;
                        st.combiner.stage[0].rgb   = k;
                        st.combiner.stage[0].alpha = k;
                        k.a.source                 = GFX3D_SOURCE_TEXTURE;
                        k.d.source                 = (which == 3) ? GFX3D_SOURCE_TEXTURE : GFX3D_SOURCE_ZERO;
                        st.combiner.color.rgb      = k;
                        st.combiner.color.alpha    = pass_of(GFX3D_SOURCE_TEXTURE);
                        if (compiled_draw_matches(jit, &st, v) != 1) {
                            fprintf(stderr, "compiled combine differs: product %d scale %u signed %d operand %d form %d\n",
                                    product, scale, signed_add, which, form);
                            failures++;
                        }
                    }
    gfx3d_jit_close(jit);
}

/* A colour unit draws as the interpreter draws it under every product, the combiner's or the unit's own, with SELECTED
   looking at other bits of the texture's alpha, and with quantized operands. The x86-64 compiler compiles each but a
   quantized c under a product other than GFX3D_PRODUCT_SHIFT, whose -1 it leaves to the interpreter. */
static void
test_jit_unit_products(void)
{
    static const uint8_t select[] = { 0, 1, 0x40, 0x81 };
    gfx3d_jit_t         *jit      = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t       v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0, 0x80c04020);
    v[1] = vertex(48, 0, 0, 0x30208010);
    v[2] = vertex(0, 48, 0, 0xf0ff00e0);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = (k == 1) ? 1.0f : 0.0f;
        v[k].attr.tex[0].t = (k == 2) ? 1.0f : 0.0f;
    }
    for (int product = GFX3D_PRODUCT_ROUND; product <= GFX3D_PRODUCT_TRUNCATE; product++)
        for (int own = -1; own <= GFX3D_PRODUCT_TRUNCATE; own++)
            for (int variant = 0; variant < 4; variant++) {
                const gfx3d_product_t weighs = (own < 0) ? (gfx3d_product_t) product : (gfx3d_product_t) own;
                gfx3d_state_t         st;
                gfx3d_combine_t       k;
                int                   match;
                int                   want;

                memset(&k, 0, sizeof(k));
                k.a = operand_of(GFX3D_SOURCE_TEXTURE);
                k.c = operand_of(GFX3D_SOURCE_ITERATED);
                if (own >= 0) {
                    k.own_product = 1;
                    k.product     = (gfx3d_product_t) own;
                }
                switch (variant) {
                    case 1: /* the factor's top 4 bits */
                        k.c.quantize = 1;
                        break;
                    case 2: /* the others' */
                        k.a.quantize = 1;
                        k.b          = operand_of(GFX3D_SOURCE_ITERATED);
                        k.b.quantize = 1;
                        k.d          = operand_of(GFX3D_SOURCE_TEXTURE);
                        k.d.quantize = 1;
                        break;
                    case 3:
                        k.a = operand_of(GFX3D_SOURCE_SELECTED);
                        k.c = one();
                        break;
                    default:
                        break;
                }
                compiled_texture_state(&st);
                st.gouraud                 = 1;
                st.combine                 = 1;
                st.combiner.product        = (gfx3d_product_t) product;
                st.combiner.select_bits    = select[(product * 4 + own + 1) & 3];
                st.combiner.color0         = 0x80c04020;
                st.combiner.stage[0].rgb   = pass_of(GFX3D_SOURCE_TEXEL);
                st.combiner.stage[0].alpha = pass_of(GFX3D_SOURCE_TEXEL);
                st.combiner.color.rgb      = k;
                st.combiner.color.alpha    = k;
                match                      = compiled_draw_matches(jit, &st, v);
                want = (defined_x86_64_jit() && !((variant == 1) && (weighs != GFX3D_PRODUCT_SHIFT))) ? 1 : -1;
                if ((match == 0) || (defined_x86_64_jit() && (match != want))) {
                    fprintf(stderr, "compiled unit %s: product %d own %d variant %d select %02x\n",
                            match ? ((match < 0) ? "not compiled" : "compiled where it should not be") : "differs", product, own,
                            variant, st.combiner.select_bits);
                    failures++;
                }
            }
    gfx3d_jit_close(jit);
}

/* A register combiner input. */
static gfx3d_rc_input_t
rc_in(gfx3d_rc_register_t reg, int alpha, gfx3d_rc_mapping_t mapping)
{
    gfx3d_rc_input_t in;

    memset(&in, 0, sizeof(in));
    in.reg     = reg;
    in.alpha   = (uint8_t) alpha;
    in.mapping = (uint8_t) mapping;
    return in;
}

/* A register combiner of no stages whose final stage gives d's colour and g's alpha. */
static void
rc_reset(gfx3d_register_combiner_t *rc, gfx3d_rc_input_t d, gfx3d_rc_input_t g)
{
    memset(rc, 0, sizeof(*rc));
    rc->final.d = d;
    rc->final.g = g;
}

static gfx3d_inputs_t
rc_inputs(uint32_t primary, uint32_t texel0, uint32_t texel1)
{
    gfx3d_inputs_t in;

    memset(&in, 0, sizeof(in));
    in.iterated = primary;
    in.texel[0] = texel0;
    in.texel[1] = texel1;
    return in;
}

/* The register combiner as NV10 has it, in 255ths: a dot product of expanded inputs, a mux on spare 0's alpha
   between a negated constant and a texel, a biased and doubled blue as an alpha, the final stage's lerp with E * F,
   and spare 0 plus the specular colour clamped or not; and three stages, as the Radeon R100 has, the third reading
   texture 2 and constant 2. */
static void
test_register_combiner(void)
{
    const gfx3d_rc_input_t    one = rc_in(GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT);
    gfx3d_register_combiner_t rc;
    gfx3d_inputs_t            in;

    /* (255, 1, -255) . (255, 255, 1) = 65025: 1 on every channel */
    rc_reset(&rc, rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY), rc_in(GFX3D_RC_PRIMARY, 1, 0));
    rc.stages              = 1;
    rc.stage[0].rgb.a      = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_EXPAND_NORMAL);
    rc.stage[0].rgb.b      = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_EXPAND_NORMAL);
    rc.stage[0].rgb.ab_dot = 1;
    rc.stage[0].rgb.ab_out = GFX3D_RC_SPARE0;
    in                     = rc_inputs(0x80ffff80, 0x00ff8000, 0);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0x80ffffff);
    /* (-255, 1, 255) . (255, 255, 1) = -64770: held to 0 at the end */
    in = rc_inputs(0x80ffff80, 0x000080ff, 0);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0x80000000);

    /* the sum muxed by spare 0's alpha, texture 0's at first: texel 1 from 128 up, the negated constant below */
    rc_reset(&rc, rc_in(GFX3D_RC_SPARE1, 0, GFX3D_RC_UNSIGNED_IDENTITY), rc_in(GFX3D_RC_SPARE1, 1, 0));
    rc.stages               = 1;
    rc.constant[0]          = 0x10203040;
    rc.stage[0].rgb.a       = rc_in(GFX3D_RC_CONSTANT0, 0, GFX3D_RC_SIGNED_NEGATE);
    rc.stage[0].rgb.b       = one;
    rc.stage[0].rgb.c       = rc_in(GFX3D_RC_TEXTURE1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[0].rgb.d       = one;
    rc.stage[0].rgb.mux     = 1;
    rc.stage[0].rgb.sum_out = GFX3D_RC_SPARE1;
    rc.stage[0].alpha       = rc.stage[0].rgb;
    rc.stage[0].alpha.a     = rc_in(GFX3D_RC_TEXTURE1, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[0].alpha.mux   = 0;
    in                      = rc_inputs(0, 0x80000000, 0x40aabbcc);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0xffaabbcc); /* alpha: 0x40 plus texel 1's blue, held */
    in = rc_inputs(0, 0x7f000000, 0x40aabbcc);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0xff000000);

    /* an alpha of the primary colour's blue less 128, doubled: 144 from 200, and from 50 -156 held to 0 */
    rc_reset(&rc, rc_in(GFX3D_RC_ZERO, 0, 0), rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_SIGNED_IDENTITY));
    rc.stages                = 1;
    rc.stage[0].alpha.a      = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[0].alpha.b      = one;
    rc.stage[0].alpha.bias   = 1;
    rc.stage[0].alpha.scale  = GFX3D_RC_SCALE_TWO;
    rc.stage[0].alpha.ab_out = GFX3D_RC_SPARE0;
    in                       = rc_inputs(0xff0000c8, 0, 0);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0x90000000);
    in = rc_inputs(0xff000032, 0, 0);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0x00000000);
    /* halved: (50 - 128) / 2 rounds down to -39, and 39 negated */
    rc.stage[0].alpha.scale = GFX3D_RC_SCALE_HALF;
    rc.final.g              = rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_SIGNED_NEGATE);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0x27000000);

    /* constant 0's alpha 64 lerps texel 0 (200, 100, 0) and the primary colour (0, 100, 200), plus the specular
       colour (10, 20, 30) times constant 1 (255, 128, 0): 50 + 10, 100 + 10, 150 + 0 */
    rc_reset(&rc, rc_in(GFX3D_RC_E_TIMES_F, 0, 0), rc_in(GFX3D_RC_PRIMARY, 1, 0));
    rc.constant[0] = 0x40000000;
    rc.constant[1] = 0x00ff8000;
    rc.final.a     = rc_in(GFX3D_RC_CONSTANT0, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.final.b     = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.final.c     = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.final.e     = rc_in(GFX3D_RC_SECONDARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.final.f     = rc_in(GFX3D_RC_CONSTANT1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    in             = rc_inputs(0x800064c8, 0x00c86400, 0);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0x0a141e) == 0x803c6e96);

    /* spare 0 (250) plus the specular colour (10) weighs 128 against 255: 260 gives 126, clamped to 255 128 */
    rc_reset(&rc, rc_in(GFX3D_RC_ZERO, 0, 0), rc_in(GFX3D_RC_ZERO, 0, 0));
    rc.stages              = 1;
    rc.constant[0]         = 0xfafafa;
    rc.constant[1]         = 0x808080;
    rc.stage[0].rgb.a      = rc_in(GFX3D_RC_CONSTANT0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[0].rgb.b      = one;
    rc.stage[0].rgb.ab_out = GFX3D_RC_SPARE0;
    rc.final.a             = rc_in(GFX3D_RC_SPARE0_PLUS_SECONDARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.final.b             = rc_in(GFX3D_RC_CONSTANT1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.final.c             = one;
    in                     = rc_inputs(0, 0, 0);
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0x0a0a0a) == 0x007e7e7e);
    rc.final.clamp_sum = 1;
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0x0a0a0a) == 0x00808080);

    /* spare 0 = texel 0 (255, 128, 64), times texel 1 (255, 128, 255): (255, 64, 64); times texel 2 (128, 255, 128)
       plus constant 2 (32, 48, 64): (160, 112, 96); and texel 2's alpha */
    rc_reset(&rc, rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY), rc_in(GFX3D_RC_SPARE0, 1, 0));
    rc.stages                = 3;
    rc.constant[2]           = 0x10203040;
    rc.stage[0].rgb.a        = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[0].rgb.b        = one;
    rc.stage[0].rgb.ab_out   = GFX3D_RC_SPARE0;
    rc.stage[1].rgb.a        = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[1].rgb.b        = rc_in(GFX3D_RC_TEXTURE1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[1].rgb.ab_out   = GFX3D_RC_SPARE0;
    rc.stage[2].rgb.a        = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[2].rgb.b        = rc_in(GFX3D_RC_TEXTURE2, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[2].rgb.c        = rc_in(GFX3D_RC_CONSTANT2, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[2].rgb.d        = one;
    rc.stage[2].rgb.sum_out  = GFX3D_RC_SPARE0;
    rc.stage[2].alpha.a      = rc_in(GFX3D_RC_TEXTURE2, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[2].alpha.b      = one;
    rc.stage[2].alpha.ab_out = GFX3D_RC_SPARE0;
    in                       = rc_inputs(0, 0x00ff8040, 0x00ff80ff);
    in.texel[2]              = 0x5a80ff80;
    CHECK(gfx3d_register_combine_pixel(&rc, &in, 0) == 0x5aa07060);
}

/* NV4's multitexture combiner, as NV4 class 55h has it: two stages of a * b + c * d over 8-bit sources, each
   operand a source, its alpha or not and inverted or not, the sum rounded once, less 128 or not, scaled by 1, 2 or
   4 and held to 0-255, into the source the next stage reads as the previous output. */
typedef struct nv4_operand_t {
    unsigned int source; /* 0 zero, 1 zero, 2 constant, 3 primary, 4 previous output, 5 texel 0, 6 texel 1 */
    int          alpha;
    int          invert;
} nv4_operand_t;

typedef struct nv4_equation_t {
    nv4_operand_t operand[4];
    int           bias; /* 0 or -128 */
    int           scale;
} nv4_equation_t;

static uint32_t
nv4_combine(const nv4_equation_t color[2], const nv4_equation_t alpha[2], uint32_t constant, uint32_t primary,
            uint32_t texel0, uint32_t texel1)
{
    uint32_t sources[7] = { 0, 0, constant, primary, primary, texel0, texel1 };

    for (int s = 0; s < 2; s++) {
        uint32_t out = 0;

        for (int ch = 3; ch >= 0; ch--) {
            const nv4_equation_t *e = (ch == 3) ? &alpha[s] : &color[s];
            int                   x[4];
            int                   sum;

            for (int i = 0; i < 4; i++) {
                const uint32_t v = sources[e->operand[i].source] ^ (e->operand[i].invert ? 0xffffffffu : 0);

                x[i] = (int) (((ch == 3) || e->operand[i].alpha) ? (v >> 24) : ((v >> (16 - 8 * ch)) & 0xff));
            }
            sum = (x[0] * x[1] + x[2] * x[3] + 127) / 255;
            sum = (sum + e->bias) * e->scale;
            sum = (sum < 0) ? 0 : ((sum > 255) ? 255 : sum);
            out |= (uint32_t) sum << ((ch == 3) ? 24 : (16 - 8 * ch));
        }
        sources[4] = out;
    }
    return sources[4];
}

/* The register an NV4 source is in at a stage. */
static gfx3d_rc_register_t
nv4_register(unsigned int source, int stage)
{
    static const gfx3d_rc_register_t reg[7] = { GFX3D_RC_ZERO, GFX3D_RC_ZERO, GFX3D_RC_CONSTANT0, GFX3D_RC_PRIMARY,
                                                GFX3D_RC_SPARE0, GFX3D_RC_TEXTURE0, GFX3D_RC_TEXTURE1 };

    return ((source == 4) && !stage) ? GFX3D_RC_PRIMARY : reg[source];
}

static gfx3d_rc_half_t
nv4_half(const nv4_equation_t *e, int stage, int alpha)
{
    gfx3d_rc_input_t *in[4];
    gfx3d_rc_half_t   h;

    memset(&h, 0, sizeof(h));
    in[0] = &h.a;
    in[1] = &h.b;
    in[2] = &h.c;
    in[3] = &h.d;
    for (int i = 0; i < 4; i++)
        *in[i] = rc_in(nv4_register(e->operand[i].source, stage), alpha || e->operand[i].alpha,
                       e->operand[i].invert ? GFX3D_RC_UNSIGNED_INVERT : GFX3D_RC_UNSIGNED_IDENTITY);
    h.sum_out = GFX3D_RC_SPARE0;
    h.bias    = e->bias != 0;
    h.scale   = (uint8_t) ((e->scale == 4) ? GFX3D_RC_SCALE_FOUR : ((e->scale == 2) ? GFX3D_RC_SCALE_TWO : GFX3D_RC_SCALE_ONE));
    return h;
}

/* A mux by spare 0's alpha, which stage 0 writes from constant 0's, picks for stage 1 the primary colour (c * d) or
   constant 1 (a * b): by its top, from 128 up; under mux_lsb by its lowest bit, odd. 81h is both, 80h the top alone,
   01h the low bit alone, 00h neither. A renderer draws it as the interpreter, its compiler leaving it to it. */
static void
test_register_combiner_mux_lsb(void)
{
    static const struct {
        uint32_t alpha;
        int      top, low;
    } cases[] = {
        { 0x81, 1, 1 },
        { 0x80, 1, 0 },
        { 0x01, 0, 1 },
        { 0x00, 0, 0 }
    };
    const gfx3d_rc_input_t    one = rc_in(GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT);
    gfx3d_register_combiner_t rc;
    gfx3d_inputs_t            in = rc_inputs(0xff112233, 0, 0);

    rc_reset(&rc, rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY), rc_in(GFX3D_RC_ZERO, 0, 0));
    CHECK(rc.mux_lsb == 0);
    rc.stages                 = 2;
    rc.constant[1]            = 0x00445566;
    rc.stage[0].alpha.a       = rc_in(GFX3D_RC_CONSTANT0, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[0].alpha.b       = one;
    rc.stage[0].alpha.ab_out  = GFX3D_RC_SPARE0;
    rc.stage[1].rgb.a         = rc_in(GFX3D_RC_CONSTANT1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[1].rgb.b         = one;
    rc.stage[1].rgb.c         = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc.stage[1].rgb.d         = one;
    rc.stage[1].rgb.mux       = 1;
    rc.stage[1].rgb.sum_out   = GFX3D_RC_SPARE0;
    for (int lsb = 0; lsb < 2; lsb++)
        for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
            const uint32_t want = (lsb ? cases[i].low : cases[i].top) ? 0x00112233 : 0x00445566;

            rc.mux_lsb     = (uint8_t) lsb;
            rc.constant[0] = cases[i].alpha << 24;
            if (gfx3d_register_combine_pixel(&rc, &in, 0) != want) {
                fprintf(stderr, "mux lsb %d alpha %02x: %08x, want %08x\n", lsb, cases[i].alpha,
                        gfx3d_register_combine_pixel(&rc, &in, 0), want);
                failures++;
            }
        }

    /* drawn, the alpha from the primary colour's, shaded through odd and even values: both colours */
    {
        static uint8_t       expected[sizeof(vram)];
        gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
        const gfx3d_vertex_t v[3]     = { vertex(0, 0, 0, 0x81112233), vertex(31, 0, 0, 0x10112233),
                                          vertex(0, 31, 0, 0xfe112233) };
        gfx3d_state_t        st;

        state_rgb565(&st);
        st.color_format             = GFX3D_FMT_ARGB8888;
        st.color_buffer.pitch       = WIDTH * 4;
        st.register_combine         = 1;
        st.register_combiner        = rc;
        st.register_combiner.stage[0].alpha.a = rc_in(GFX3D_RC_PRIMARY, 1, GFX3D_RC_UNSIGNED_IDENTITY);
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
        {
            gfx3d_jit_layout_t layout;

            CHECK(!gfx3d_jit_covered(&st, &layout));
        }
#endif
        for (int pass = 0; renderer && (pass < 3); pass++) {
            memset(vram, 0, sizeof(vram));
            gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
            gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
            if (pass) {
                gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
                gfx3d_synchronize(renderer);
                CHECK(!memcmp(vram, expected, sizeof(vram)));
            } else {
                int seen[2] = { 0, 0 };

                gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
                for (int at = 0; at < (WIDTH * HEIGHT * 4); at += 4) {
                    seen[0] += gfx3d_load_le(vram + at, 4) == 0x00112233;
                    seen[1] += gfx3d_load_le(vram + at, 4) == 0x00445566;
                }
                CHECK((seen[0] > 16) && (seen[1] > 16));
                memcpy(expected, vram, sizeof(vram));
            }
        }
        gfx3d_renderer_close(renderer);
    }
}

/* NV4 class 55h's combiner is a configuration of the register combiner at its own precision: 2000 random
   equations and inputs come out as NV4's formula has them. */
static void
test_register_combiner_nv4(void)
{
    static const int          scales[3] = { 1, 2, 4 };
    uint32_t                  seed      = 55;
    gfx3d_register_combiner_t rc;
    nv4_equation_t            color[2];
    nv4_equation_t            alpha[2];
    gfx3d_inputs_t            in;
    uint32_t                  constant;

    for (int n = 0; n < 2000; n++) {
        for (int s = 0; s < 2; s++)
            for (int k = 0; k < 2; k++) {
                nv4_equation_t *e = k ? &alpha[s] : &color[s];

                for (int i = 0; i < 4; i++) {
                    e->operand[i].source = next_random(&seed) % 7;
                    e->operand[i].alpha  = next_random(&seed) & 1;
                    e->operand[i].invert = next_random(&seed) & 1;
                }
                e->bias  = (next_random(&seed) & 1) ? -128 : 0;
                e->scale = scales[next_random(&seed) % 3];
            }
        constant = next_random(&seed) * 0x101u;
        in       = rc_inputs(next_random(&seed) * 0x101u, next_random(&seed) * 0x101u, next_random(&seed) * 0x101u);
        rc_reset(&rc, rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY), rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_UNSIGNED_IDENTITY));
        rc.precision   = GFX3D_RC_UNSIGNED;
        rc.stages      = 2;
        rc.constant[0] = constant;
        for (int s = 0; s < 2; s++) {
            rc.stage[s].rgb   = nv4_half(&color[s], s, 0);
            rc.stage[s].alpha = nv4_half(&alpha[s], s, 1);
        }
        if (gfx3d_register_combine_pixel(&rc, &in, 0) != nv4_combine(color, alpha, constant, in.iterated, in.texel[0], in.texel[1])) {
            CHECK(!"the register combiner differs from NV4's combiner");
            break;
        }
    }
}

/* A draw with the register combiner: texel 0 times the primary colour, through gfx3d_draw_triangle. */
static void
test_register_combiner_draws(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t a = vertex(0, 0, 0.0f, 0xff804020);
    const gfx3d_vertex_t b = vertex(8, 0, 0.0f, 0xff804020);
    const gfx3d_vertex_t c = vertex(0, 8, 0.0f, 0xff804020);

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.clip_right         = 8;
    st.clip_bottom        = 8;
    st.textures           = 1;
    small_texture(&st.texture[0], PITCH * HEIGHT);
    st.texture[0].format = GFX3D_FMT_ARGB8888;
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + PITCH * HEIGHT + i * 4, 4, 0xff40ff80);
    st.register_combine = 1;
    rc_reset(&st.register_combiner, rc_in(GFX3D_RC_SPARE0, 0, 0), rc_in(GFX3D_RC_TEXTURE0, 1, 0));
    st.register_combiner.stages              = 1;
    st.register_combiner.stage[0].rgb.a      = rc_in(GFX3D_RC_TEXTURE0, 0, 0);
    st.register_combiner.stage[0].rgb.b      = rc_in(GFX3D_RC_PRIMARY, 0, 0);
    st.register_combiner.stage[0].rgb.ab_out = GFX3D_RC_SPARE0;
    CHECK(gfx3d_draw_triangle(&mem, &st, &a, &b, &c, 0.5f) == 28);
    /* 0x40 * 0x80, 0xff * 0x40, 0x80 * 0x20 in 255ths */
    CHECK(gfx3d_load_le(vram + WIDTH * 4 + 4, 4) == 0xff204010);
}

/* Pixel (1, 1) of a triangle st draws into an ARGB8888 target WIDTH pixels across, stage 0 at (s, t) at every pixel. */
static uint32_t
argb8888_at(const gfx3d_state_t *st, float s, float t)
{
    gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0xffffffff), vertex(8, 0, 0, 0xffffffff), vertex(0, 8, 0, 0xffffffff) };

    for (int i = 0; i < 3; i++) {
        v[i].attr.tex[0].s = s;
        v[i].attr.tex[0].t = t;
    }
    memset(vram, 0, WIDTH * 4 * 8);
    gfx3d_draw_triangle(&mem, st, &v[0], &v[1], &v[2], 0.5f);
    return gfx3d_load_le(vram + WIDTH * 4 + 4, 4);
}

/* Texels whose channels are two's complement (signed_channels): each channel's top bit flipped as stored, before
   widening and the filter. An ARGB8888 texel of 10h a byte reads 90h, +16 through HALF_BIAS_NORMAL, and 10h, -112,
   without; texels 10h and F0h halfway read 80h, 0, where a flip after the filter would read 0; RGB and ALPHA flip
   their own channels; an RGB565 texel's red and blue of 2 and green of 4 flip to 18 and 36 and widen to 94h and 92h
   (10h unsigned, 90h had the widened byte flipped); a key compares the texel flipped. The span compiler and the GPU
   backends leave it to the interpreter. */
static void
test_signed_channels(void)
{
    const uint32_t         tex = 2048;
    const gfx3d_rc_input_t one = rc_in(GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT);
    gfx3d_state_t          st;
    gfx3d_state_t          rc;

    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 16; i++) /* columns of 10h, F0h, 10h, F0h */
        gfx3d_store_le(vram + tex + i * 4, 4, (i & 1) ? 0xf0f0f0f0 : 0x10101010);
    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.clip_right         = 8;
    st.clip_bottom        = 8;
    st.gouraud            = 0;
    st.textures           = 1;
    st.texture_function   = GFX3D_TEX_REPLACE;
    small_texture(&st.texture[0], tex);
    st.texture[0].format = GFX3D_FMT_ARGB8888;

    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0x10101010);
    st.texture[0].signed_channels = GFX3D_SIGNED_RGB | GFX3D_SIGNED_ALPHA;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0x90909090);
    CHECK(argb8888_at(&st, 0.375f, 0.125f) == 0x70707070);
    st.texture[0].signed_channels = GFX3D_SIGNED_RGB;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0x10909090);
    st.texture[0].signed_channels = GFX3D_SIGNED_ALPHA;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0x90101010);

    /* halfway between texels 0 and 1 */
    st.texture[0].mag_filter      = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter      = GFX3D_FILTER_LINEAR;
    st.texture[0].signed_channels = GFX3D_SIGNED_RGB | GFX3D_SIGNED_ALPHA;
    CHECK(argb8888_at(&st, 0.25f, 0.125f) == 0x80808080);
    st.texture[0].mag_filter = GFX3D_FILTER_NEAREST;
    st.texture[0].min_filter = GFX3D_FILTER_NEAREST;

    /* through the register combiner: texel 0's colour and alpha less 128/255, +16 signed, held to 0 unsigned and
       -112 negated */
    rc                  = st;
    rc.register_combine = 1;
    rc_reset(&rc.register_combiner, rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY),
             rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_UNSIGNED_IDENTITY));
    rc.register_combiner.stages              = 1;
    rc.register_combiner.stage[0].rgb.a      = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_HALF_BIAS_NORMAL);
    rc.register_combiner.stage[0].rgb.b      = one;
    rc.register_combiner.stage[0].rgb.ab_out = GFX3D_RC_SPARE0;
    rc.register_combiner.stage[0].alpha      = rc.register_combiner.stage[0].rgb;
    rc.register_combiner.stage[0].alpha.a    = rc_in(GFX3D_RC_TEXTURE0, 1, GFX3D_RC_HALF_BIAS_NORMAL);
    CHECK(argb8888_at(&rc, 0.125f, 0.125f) == 0x10101010);
    rc.texture[0].signed_channels = 0;
    CHECK(argb8888_at(&rc, 0.125f, 0.125f) == 0x00000000);
    rc.register_combiner.final.d.mapping = GFX3D_RC_SIGNED_NEGATE;
    rc.register_combiner.final.g.mapping = GFX3D_RC_SIGNED_NEGATE;
    CHECK(argb8888_at(&rc, 0.125f, 0.125f) == 0x70707070);

    /* a key on the texel as it reads */
    st.texture[0].key[0].func = GFX3D_CMP_EQUAL;
    st.texture[0].key[0].key  = 0x90909090;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0);
    st.texture[0].key[0].func = GFX3D_CMP_NEVER;

    /* RGB565: before widening */
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + tex + i * 2, 2, (2 << 11) | (4 << 5) | 2);
    st.texture[0].format          = GFX3D_FMT_RGB565;
    st.texture[0].signed_channels = 0;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0xff101010);
    st.texture[0].signed_channels = GFX3D_SIGNED_RGB;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0xff949294);
    st.texture[0].signed_channels = GFX3D_SIGNED_ALPHA;
    CHECK(argb8888_at(&st, 0.125f, 0.125f) == 0xff101010);

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.texture[0].signed_channels = 0;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* The L6V5U5 bump texel and a luminance bump (gfx3d_bump_t.luminance, Direct3D's BUMPENVMAPLUMINANCE), the map at the
   stage's own coordinates: an L6V5U5 du of 8 moves s half the map as DUDV88's 64 does, and one of -8 back; with
   luminance, L 63 at a scale of 0.5 takes the bumped texel's FFh, alpha included, to 7Fh; L 0 at an offset of 0.25 to
   3Fh; a scale of 2 holds FFh, and takes 40h to 80h, L' not held; a scale of -1 gives 0; a DUDV88 map reads L 1, so a
   scale of 0.5 halves the texel; luminance 0 leaves it. The span compiler refuses a stage sampling L6V5U5 itself, as
   the GPU backends do. */
static void
test_bump_luminance(void)
{
    static const struct {
        gfx3d_format_t format;
        uint32_t       texel; /* of the map */
        int            luminance;
        float          scale, offset;
        float          t; /* row 0: FFh a channel moved onto; row 2: 40h */
        uint32_t       want;
    } cases[] = {
        { GFX3D_FMT_DUDV88, 64,                0, 0.0f,  0.0f,  0.125f, 0xffffffff },
        { GFX3D_FMT_L6V5U5, 8,                 0, 0.0f,  0.0f,  0.125f, 0xffffffff },
        { GFX3D_FMT_L6V5U5, (63 << 10) | 8,    1, 0.5f,  0.0f,  0.125f, 0x7f7f7f7f },
        { GFX3D_FMT_L6V5U5, 8,                 1, 0.5f,  0.25f, 0.125f, 0x3f3f3f3f },
        { GFX3D_FMT_L6V5U5, (63 << 10) | 8,    1, 2.0f,  0.0f,  0.125f, 0xffffffff },
        { GFX3D_FMT_L6V5U5, (63 << 10) | 8,    1, 2.0f,  0.0f,  0.625f, 0x80808080 },
        { GFX3D_FMT_L6V5U5, (63 << 10) | 8,    1, -1.0f, 0.0f,  0.125f, 0x00000000 },
        { GFX3D_FMT_DUDV88, 64,                1, 0.5f,  0.0f,  0.125f, 0x7f7f7f7f },
        { GFX3D_FMT_L6V5U5, (63 << 10) | 8,    0, 0.5f,  0.0f,  0.125f, 0xffffffff },
        { GFX3D_FMT_L6V5U5, (63 << 10) | 0x18, 0, 0.0f,  0.0f,  0.125f, 0x22222222 }, /* -8: from texel 3 to 1 */
    };
    const uint32_t env = 2048;
    const uint32_t map = 2048 + 64;
    gfx3d_state_t  st;

    CHECK(gfx3d_bytes_per_pixel(GFX3D_FMT_L6V5U5) == 2);
    CHECK(gfx3d_unpack_color(GFX3D_FMT_L6V5U5, (63 << 10) | (0x10 << 5) | 0x0f, NULL) == 0xfff800ff);
    CHECK(gfx3d_unpack_color(GFX3D_FMT_L6V5U5, (1 << 5) | 0x1f, NULL) == 0xff788800);

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.clip_right         = 8;
    st.clip_bottom        = 8;
    st.gouraud            = 0;
    st.textures           = 1;
    st.texture_function   = GFX3D_TEX_REPLACE;
    small_texture(&st.texture[0], env);
    st.texture[0].format = GFX3D_FMT_ARGB8888;
    st.texture[0].wrap_s = GFX3D_WRAP_CLAMP; /* a move's sign shows */
    st.bump.enable       = 1;
    st.bump.target       = 0;
    st.bump.coord        = 0;
    st.bump.matrix[0][0] = 1.0f;
    st.bump.matrix[1][1] = 1.0f;
    small_texture(&st.bump.map, map);
    memset(vram, 0, sizeof(vram));
    for (unsigned int v = 0; v < 4; v++) /* column u 11h (u + 1) a byte, but column 2: FFh in row 0, 40h in row 2 */
        for (unsigned int u = 0; u < 4; u++)
            gfx3d_store_le(vram + env + 4 * (4 * v + u), 4, (u != 2) ? 0x11111111 * (u + 1) : ((v == 2) ? 0x40404040 : 0xffffffff));

    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        for (unsigned int i = 0; i < 16; i++)
            gfx3d_store_le(vram + map + 2 * i, 2, cases[k].texel);
        st.bump.map.format = cases[k].format;
        st.bump.luminance  = cases[k].luminance;
        st.bump.lum_scale  = cases[k].scale;
        st.bump.lum_offset = cases[k].offset;
        if (argb8888_at(&st, (cases[k].texel & 0x10) ? 0.875f : 0.125f, cases[k].t) != cases[k].want) {
            fprintf(stderr, "bump luminance: case %u\n", (unsigned int) k);
            failures++;
        }
    }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.bump.enable = 0;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.texture[0].format = GFX3D_FMT_DUDV88;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.texture[0].format = GFX3D_FMT_L6V5U5;
        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* The stencil on pixel (1, 1) of 32-bit depth cells: each operation on the stencil test failing, the depth test
   failing and both passing, masked compares and writes, the stencil above a 24-bit depth or below one in [31:8], an
   alpha-test discard leaving the stencil as it is, and the stencil with the depth test off. The pixel's depth is
   0x7fffff; a stored depth of 0x900000 is behind it, 0x100000 in front. */
static void
test_stencil(void)
{
    static const struct {
        uint32_t           cell;
        int                low; /* the stencil in [7:0] below a depth in [31:8] */
        int                depth_test;
        gfx3d_compare_t    sfunc;
        uint8_t            ref, mask, wmask;
        gfx3d_stencil_op_t fail, zfail, pass;
        int                alpha_never;
        uint32_t           want;
        int                drawn;
    } cases[] = {
        /* both pass: up by one, the depth written beside it */
        { 0x05900000, 0, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_INCR_SAT,  0, 0x067fffff, 1 },
        /* the depth test fails: the reference, nothing drawn */
        { 0x05100000, 0, 1, GFX3D_CMP_ALWAYS, 0x42, 0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_REPLACE, GFX3D_STENCIL_KEEP,      0, 0x42100000, 0 },
        /* the stencil test fails: 5 inverted is fa, of which the write mask takes the low nibble */
        { 0x05900000, 0, 1, GFX3D_CMP_EQUAL,  7,    0xff, 0x0f, GFX3D_STENCIL_INVERT, GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_KEEP,      0, 0x0a900000, 0 },
        /* down by one from 0, wrapping */
        { 0x00900000, 0, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_DECR_WRAP, 0, 0xff7fffff, 1 },
        /* down by one from 0, held */
        { 0x00900000, 0, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_DECR_SAT,  0, 0x007fffff, 1 },
        /* up by one from 255, wrapping and held */
        { 0xff900000, 0, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_INCR_WRAP, 0, 0x007fffff, 1 },
        { 0xff900000, 0, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_INCR_SAT,  0, 0xff7fffff, 1 },
        /* compared through the mask: 13 and 23 agree in the low nibble */
        { 0x23900000, 0, 1, GFX3D_CMP_EQUAL,  0x13, 0x0f, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_ZERO,      0, 0x007fffff, 1 },
        /* the stencil in [7:0] below a depth in [31:8] */
        { 0x90000005, 1, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_INCR_WRAP, 0, 0x7fffff06, 1 },
        /* a pixel the alpha test discards leaves the stencil */
        { 0x05900000, 0, 1, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_ZERO,   GFX3D_STENCIL_ZERO,    GFX3D_STENCIL_ZERO,      1, 0x05900000, 0 },
        /* the depth test off: the pass operation, the depth left as it is */
        { 0x05100000, 0, 0, GFX3D_CMP_ALWAYS, 0,    0xff, 0xff, GFX3D_STENCIL_KEEP,   GFX3D_STENCIL_KEEP,    GFX3D_STENCIL_INCR_SAT,  0, 0x06100000, 1 },
    };
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.5f, 0xff00ff00), vertex(8, 0, 0.5f, 0xff00ff00), vertex(0, 8, 0.5f, 0xff00ff00) };

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
        gfx3d_state_t  st;
        const uint32_t at = PITCH * HEIGHT + (1 * WIDTH + 1) * 4;

        state_rgb565(&st);
        st.gouraud            = 0;
        st.depth_test         = cases[i].depth_test;
        st.depth_write        = cases[i].depth_test;
        st.depth_func         = GFX3D_CMP_LESS;
        st.depth_bits         = 24;
        st.depth_shift        = cases[i].low ? 8 : 0;
        st.depth_buffer.pitch = WIDTH * 4;
        st.stencil_test       = 1;
        st.stencil_shift      = cases[i].low ? 0 : 24;
        st.stencil_func       = cases[i].sfunc;
        st.stencil_ref        = cases[i].ref;
        st.stencil_mask       = cases[i].mask;
        st.stencil_write_mask = cases[i].wmask;
        st.stencil_fail       = cases[i].fail;
        st.stencil_depth_fail = cases[i].zfail;
        st.stencil_pass       = cases[i].pass;
        st.alpha_test         = cases[i].alpha_never;
        st.alpha_func         = GFX3D_CMP_NEVER;
        memset(vram, 0, sizeof(vram));
        gfx3d_store_le(vram + at, 4, cases[i].cell);
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(vram + at, 4) == cases[i].want);
        CHECK((gfx3d_load_le(vram + (1 * WIDTH + 1) * 2, 2) != 0) == cases[i].drawn);
    }

    /* without the stencil, a depth in [31:8] is tested and written as itself, the byte below it kept */
    {
        gfx3d_state_t  st;
        const uint32_t at = PITCH * HEIGHT + (1 * WIDTH + 1) * 4;

        state_rgb565(&st);
        st.depth_test         = 1;
        st.depth_write        = 1;
        st.depth_func         = GFX3D_CMP_LESS;
        st.depth_bits         = 24;
        st.depth_shift        = 8;
        st.depth_buffer.pitch = WIDTH * 4;
        memset(vram, 0, sizeof(vram));
        gfx3d_store_le(vram + at, 4, 0x9000005a);
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(vram + at, 4) == 0x7fffff5a);
        gfx3d_store_le(vram + at, 4, 0x1000005a);
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(vram + at, 4) == 0x1000005a);
    }
}

/* The stipple drops the pixels whose bits are clear, row y & 31 and bit 31 the leftmost column, before the depth
   test, so they write no depth; and the fog from the table, at depth 0.25 between entries 63 and 64 three quarters
   of the way, draws as the interpolated fog of 63 would. */
static void
test_stipple_and_table_fog(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.25f, 0xff4080c0), vertex(16, 0, 0.25f, 0xff4080c0), vertex(0, 16, 0.25f, 0xff4080c0) };
    uint8_t              want[PITCH * 4];

    state_rgb565(&st);
    st.gouraud     = 0;
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_ALWAYS;
    st.stipple     = 1;
    for (int r = 0; r < 32; r++)
        st.stipple_pattern[r] = (r & 1) ? 0x0f0f0f0fu : 0x80000001u; /* even rows: columns 0 and 31 */
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (0 * WIDTH + 0) * 2, 2) != 0); /* row 0, bit 31 */
    CHECK(gfx3d_load_le(vram + (0 * WIDTH + 1) * 2, 2) == 0);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 4) * 2, 2) != 0); /* row 1: bits 27-24 are columns 4-7 */
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 3) * 2, 2) == 0);
    CHECK(gfx3d_load_le(vram + PITCH * HEIGHT + (0 * WIDTH + 1) * 2, 2) == 0); /* no depth where dropped */
    CHECK(gfx3d_load_le(vram + PITCH * HEIGHT + (0 * WIDTH + 0) * 2, 2) != 0);

    /* odd entries 255, even ones 0: at 0.25, (255 * 64 + 0 * 192) >> 8 = 63 */
    state_rgb565(&st);
    st.gouraud        = 0;
    st.fog            = 1;
    st.fog_color      = 0x204060;
    st.fog_from_table = GFX3D_FOG_TABLE_DEPTH;
    for (int i = 0; i < 256; i++)
        st.fog_table[i] = (i & 1) ? 255 : 0;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(want, vram, sizeof(want));
    {
        gfx3d_vertex_t f[3] = { v[0], v[1], v[2] };

        st.fog_from_table = GFX3D_FOG_TABLE_NONE;
        for (int k = 0; k < 3; k++)
            f[k].attr.fog = 63.0f / 255.0f;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &f[0], &f[1], &f[2], 0.5f);
        CHECK(!memcmp(vram, want, sizeof(want)));
        CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 2, 2) != gfx3d_pack_color(GFX3D_FMT_RGB565, 0xff4080c0)); /* fogged */
    }
}

/* A raster operation on each bit of the colour as stored (S) and the destination (D): every one of the sixteen of two
   operands, after the blend and before the write mask. Its read of D counts in the coverage, and the compiled spans
   leave it to the interpreter. */
static void
test_raster_operation(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.5f, 0xff4080c0), vertex(16, 0, 0.5f, 0xff4080c0), vertex(0, 16, 0.5f, 0xff4080c0) };
    const uint32_t       s    = gfx3d_pack_color(GFX3D_FMT_RGB565, 0xff4080c0);
    const uint32_t       d    = 0x5a3c;
    uint8_t *const       at   = vram + (1 * WIDTH + 1) * 2;

    state_rgb565(&st);
    st.gouraud = 0;
    for (unsigned int t = 0; t < 16; t++) {
        uint32_t want = 0;

        for (unsigned int b = 0; b < 16; b++)
            want |= ((t >> ((((s >> b) & 1) << 1) | ((d >> b) & 1))) & 1u) << b;
        st.rop = (uint8_t) (t * 0x11);
        gfx3d_store_le(at, 2, d);
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(at, 2) == want);
    }

    /* the blend keeps D, which the operation then takes from itself */
    st.rop       = 0x66; /* S xor D */
    st.blend     = 1;
    st.blend_src = GFX3D_BLEND_ZERO;
    st.blend_dst = GFX3D_BLEND_ONE;
    gfx3d_store_le(at, 2, d);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(at, 2) == 0);

    /* the write mask keeps D's bits outside green */
    st.blend            = 0;
    st.color_write_mask = 0x07e0;
    gfx3d_store_le(at, 2, d);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(at, 2) == (((s ^ d) & 0x07e0) | (d & ~0x07e0u)));

    st.color_write_mask = 0xffffffff;
    CHECK(gfx3d_coverage_of(&st, 1).bytes == 2 + 2);
    st.rop = 0x33; /* not S: D unread */
    CHECK(gfx3d_coverage_of(&st, 1).bytes == 2);
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.rop = GFX3D_ROP_SRCCOPY;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* Glide's GR_BLEND_PREFOG_COLOR: the destination 0xff8040c0 weighed by the source as it was before the fog, 0x80 on
   each channel: 0x40, 0x20 and 0x60, its alpha by 0xff; the fog, all of a black fog colour, would weigh it by 0. */
static void
test_blend_prefog_color(void)
{
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0xff808080), vertex(8, 0, 0, 0xff808080), vertex(0, 8, 0, 0xff808080) };
    gfx3d_state_t        st;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 0;
    st.fog                = 1;
    st.fog_color          = 0x000000;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_ZERO;
    st.blend_dst          = GFX3D_BLEND_PREFOG_COLOR;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + (1 * WIDTH + 1) * 4, 4, 0xff8040c0);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 4, 4) == 0xff402060);
    st.blend_dst = GFX3D_BLEND_SRC_COLOR;
    gfx3d_store_le(vram + (1 * WIDTH + 1) * 4, 4, 0xff8040c0);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 4, 4) == 0xff000000);
}

/* The products a blend and a combine weigh by: the source by 0x80 and the destination by 0x7f, as in test_blend_ops,
   each term truncated as the 3dfx Voodoo's blend has it: r 0x80 + 0x3f, g 0x20 + 0x5f, b 0x40 + 0x7f, a 0x40 + 0x5f,
   where rounding gives 0xa0c080bf; and a combine's 0x80 * 0x7f / 255, 63 truncated where rounding gives 64, and
   -0x80 * 0x7f / 255 rounded down to -64. */
static void
test_truncating_products(void)
{
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0x80ff4080), vertex(8, 0, 0, 0x80ff4080), vertex(0, 8, 0, 0x80ff4080) };
    gfx3d_state_t        st;
    gfx3d_combiner_t     c;
    gfx3d_inputs_t       in;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 0;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
    st.blend_product      = GFX3D_PRODUCT_TRUNCATE;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + (1 * WIDTH + 1) * 4, 4, 0xc080c0ff);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 4, 4) == 0x9fbf7fbf);

    memset(&c, 0, sizeof(c));
    memset(&in, 0, sizeof(in));
    c.product           = GFX3D_PRODUCT_TRUNCATE;
    c.color0            = 0x7f000000;
    c.color.rgb.a       = operand_of(GFX3D_SOURCE_ITERATED);
    c.color.rgb.c       = operand_of(GFX3D_SOURCE_COLOR0);
    c.color.rgb.c.alpha = 1;
    in.iterated         = 0xff808080;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xffffff) == 0x3f3f3f);
    /* 0 - 0x80 weighed, plus 0x80 back: 0x80 - 64 */
    c.color.rgb.b = c.color.rgb.a;
    c.color.rgb.a = operand_of(GFX3D_SOURCE_ZERO);
    c.color.rgb.d = operand_of(GFX3D_SOURCE_ITERATED);
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xffffff) == 0x404040);
}

/* SELECTED is colour 0 where stage 0's output alpha has bit 7 set, or of select_bits any of those bits, else the
   iterated colour. */
static void
test_select_bits(void)
{
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;

    memset(&c, 0, sizeof(c));
    memset(&in, 0, sizeof(in));
    c.stage[0].alpha.a            = operand_of(GFX3D_SOURCE_TEXEL);
    c.stage[0].alpha.c            = operand_of(GFX3D_SOURCE_ZERO);
    c.stage[0].alpha.c.complement = 1; /* as it is */
    c.color.alpha                 = c.stage[0].alpha;
    c.color.alpha.a.source        = GFX3D_SOURCE_SELECTED;
    c.color0                      = 0xff000000;
    in.iterated                   = 0x30000000;

    for (uint32_t bits = 0; bits <= 0x81; bits += (bits ? 0x80 : 1)) /* 0, 1 and 81h */
        for (uint32_t a = 0; a < 256; a++) {
            c.select_bits = (uint8_t) bits;
            in.texel[0]   = a << 24;
            CHECK((gfx3d_combine_pixel(&c, 1, &in) >> 24) == ((a & (bits ? bits : 0x80)) ? 0xff : 0x30));
        }

    /* the x86-64 compiler compiles a combiner that selects by other bits; the arm64 one leaves it to the interpreter */
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_state_t      st;
        gfx3d_jit_layout_t layout;

        gfx3d_state_reset(&st);
        st.color_format = GFX3D_FMT_RGB565;
        st.combine      = 1;
        st.combiner     = c;
        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
        st.combiner.select_bits = 0;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* The combines of a combiner take products of their own, and the rest the combiner's: a modulate that truncates beside a
   fog that rounds, as the ATI Rage Pro's. An operand quantized to its top 4 bits n, under the shifted product, weighs by
   n + 1 16ths, none of n 0. */
static void
test_unit_products(void)
{
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;

    memset(&c, 0, sizeof(c));
    memset(&in, 0, sizeof(in));
    c.color.rgb.a = operand_of(GFX3D_SOURCE_ITERATED);
    c.color.rgb.c = operand_of(GFX3D_SOURCE_COLOR0);
    c.fog         = c.color;
    c.color0      = 0x00646464;
    in.iterated   = 0xfffefefe;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == 100); /* 254 * 100 / 255 is 99.6: rounded */
    CHECK((gfx3d_fog_pixel(&c, &in, 0) & 0xff) == 100);
    c.color.rgb.own_product = 1;
    c.color.rgb.product     = GFX3D_PRODUCT_TRUNCATE;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == 99);
    CHECK((gfx3d_fog_pixel(&c, &in, 0) & 0xff) == 100);
    c.product         = GFX3D_PRODUCT_TRUNCATE;
    c.fog.rgb.own_product = 1;
    c.fog.rgb.product     = GFX3D_PRODUCT_ROUND;
    CHECK((gfx3d_fog_pixel(&c, &in, 0) & 0xff) == 100);

    /* a unit's alpha takes the combiner's where its colour has its own */
    memset(&c, 0, sizeof(c));
    c.color.rgb.a           = operand_of(GFX3D_SOURCE_ITERATED);
    c.color.rgb.c           = operand_of(GFX3D_SOURCE_COLOR0);
    c.color.alpha           = c.color.rgb;
    c.color.rgb.own_product = 1;
    c.color.rgb.product     = GFX3D_PRODUCT_TRUNCATE;
    c.color0                = 0x64646464;
    in.iterated             = 0xfefefefe;
    CHECK(gfx3d_combine_pixel(&c, 0, &in) == 0x64636363);
    in.iterated = 0xfffefefe;

    /* a stage's, and the texel stage beside it the combiner's */
    memset(&c, 0, sizeof(c));
    c.stage[1]               = c.stage[0];
    c.stage[0].rgb.a         = operand_of(GFX3D_SOURCE_TEXEL);
    c.stage[0].rgb.c         = operand_of(GFX3D_SOURCE_COLOR0);
    c.stage[0].rgb.own_product = 1;
    c.stage[0].rgb.product     = GFX3D_PRODUCT_TRUNCATE;
    c.color0                 = 0x00646464;
    c.color.rgb.a            = operand_of(GFX3D_SOURCE_TEXTURE);
    c.color.rgb.c            = operand_of(GFX3D_SOURCE_ZERO);
    c.color.rgb.c.complement = 1; /* as it is */
    in.texel[0]              = 0x00fefefe;
    CHECK((gfx3d_combine_pixel(&c, 1, &in) & 0xff) == 99);

    /* the quantized operand: 0x7f is n 7, 0x0f n 0 */
    memset(&c, 0, sizeof(c));
    c.product              = GFX3D_PRODUCT_SHIFT;
    c.color.rgb.a          = operand_of(GFX3D_SOURCE_ITERATED);
    c.color.rgb.c          = operand_of(GFX3D_SOURCE_COLOR0);
    c.color.rgb.c.quantize = 1;
    in.iterated            = 0xffc8c8c8; /* 200 */
    c.color0               = 0x007f7f7f;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == ((16 * 8 * 200) >> 8));
    c.color0 = 0x00ffffff;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == 200);
    c.color0 = 0x000f0f0f;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == 0);
    c.color0 = 0x00101010;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == ((16 * 2 * 200) >> 8));
    c.color.rgb.c.quantize = 0;
    CHECK((gfx3d_combine_pixel(&c, 0, &in) & 0xff) == ((17 * 200) >> 8));

    /* the x86-64 compiler compiles either but a quantized c under a rounding product; the arm64 one leaves both to the
       interpreter */
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_state_t      st;
        gfx3d_jit_layout_t layout;

        gfx3d_state_reset(&st);
        st.color_format = GFX3D_FMT_RGB565;
        st.combine      = 1;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.combiner.color.rgb.own_product = 1;
        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
        st.combiner.color.rgb.own_product = 0;
        st.combiner.color.rgb.c.quantize = 1;
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.combiner.color.rgb.c.quantize   = 0;
        st.combiner.color.alpha.b.quantize = 1;
        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
    }
#endif
}

/* Pixel x,y of a flat triangle drawn over rows of RGB565 red 30, green 62 and blue 0. */
static uint32_t
drawn_over_red_green(const gfx3d_state_t *st, int x, int y)
{
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0xff102030), vertex(8, 0, 0, 0xff102030), vertex(0, 8, 0, 0xff102030) };

    memset(vram, 0, sizeof(vram));
    for (int p = 0; p < WIDTH * 8; p++)
        gfx3d_store_le(vram + p * 2, 2, 0xf7c0);
    gfx3d_draw_triangle(&mem, st, &v[0], &v[1], &v[2], 0.5f);
    return gfx3d_load_le(vram + (uint32_t) (y * WIDTH + x) * 2, 2);
}

/* The 3dfx Voodoo's dither subtraction: a blend that keeps the destination reads red 30 and green 62 of an RGB565
   pixel raised by the threshold's part of a step, and blue 0 as it is. At the threshold 0 of the 4x4 matrix, red
   0xf7 + 5 and green 0xfb + 3 carry into the next step; at 15, red 0xf7 - 3 and green 0xfb - 1 do not; at 2 of the
   2x2 matrix, red + 4 and green + 2 carry, and at 14, red - 2 and green - 1 do not. */
static void
test_dither_subtract(void)
{
    static const struct {
        gfx3d_dither_matrix_t matrix;
        int                   x, y;
        uint32_t              want;
    } pixels[] = {
        { GFX3D_DITHER_4X4, 0, 0, 0xffe0 },
        { GFX3D_DITHER_4X4, 0, 3, 0xf7c0 },
        { GFX3D_DITHER_2X2, 0, 0, 0xffe0 },
        { GFX3D_DITHER_2X2, 0, 1, 0xf7c0 },
    };
    gfx3d_state_t st;
    int           wrong = 0;

    state_rgb565(&st);
    st.gouraud         = 0;
    st.dither          = GFX3D_DITHER_NONE;
    st.blend           = 1;
    st.blend_src       = GFX3D_BLEND_ZERO;
    st.blend_dst       = GFX3D_BLEND_ONE;
    st.dither_subtract = 1;
    for (size_t i = 0; i < sizeof(pixels) / sizeof(pixels[0]); i++) {
        st.dither_matrix = pixels[i].matrix;
        wrong += drawn_over_red_green(&st, pixels[i].x, pixels[i].y) != pixels[i].want;
    }
    CHECK(wrong == 0);

    /* without it the destination stays */
    st.dither_subtract = 0;
    st.dither_matrix   = GFX3D_DITHER_4X4;
    CHECK(drawn_over_red_green(&st, 0, 0) == 0xf7c0);
}

/* Pixel 1,1 of a flat triangle of alpha 0x80 drawn over white RGB565 and the depth word depth: the colour and depth
   words it leaves. */
static void
draw_over_depth(const gfx3d_state_t *st, uint16_t depth, uint32_t *color, uint32_t *z)
{
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0.25f, 0x80ff4080), vertex(8, 0, 0.25f, 0x80ff4080), vertex(0, 8, 0.25f, 0x80ff4080) };
    const uint32_t       at   = (1 * WIDTH + 1) * 2;

    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + at, 2, 0xffff);
    gfx3d_store_le(vram + st->depth_buffer.offset + at, 2, depth);
    gfx3d_draw_triangle(&mem, st, &v[0], &v[1], &v[2], 0.5f);
    *color = gfx3d_load_le(vram + at, 2);
    *z     = gfx3d_load_le(vram + st->depth_buffer.offset + at, 2);
}

/* The 3dfx Voodoo's alpha planes: the depth words hold the destination alpha in their low byte. A depth write stores
   the alpha the pixel leaves there, its high byte 0, a blend reads the destination alpha there, and dest_alpha adds
   the two, held to 255. */
static void
test_alpha_in_depth(void)
{
    gfx3d_state_t st;
    uint32_t      color;
    uint32_t      z;

    state_rgb565(&st);
    st.gouraud     = 0;
    st.dither      = GFX3D_DITHER_NONE;
    st.depth_bits  = 16;
    st.depth_write = 1;

    /* without: the depth, 0.25 of 0xffff */
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xfa10) && (z == 0x3fff));

    /* the pixel's alpha in place of the depth */
    st.alpha_in_depth = 1;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xfa10) && (z == 0x0080));

    /* white weighed by the destination alpha 0x34 of the depth word, which the alpha added to it leaves at 0xb4 */
    st.blend      = 1;
    st.blend_src  = GFX3D_BLEND_ZERO;
    st.blend_dst  = GFX3D_BLEND_DST_ALPHA;
    st.dest_alpha = GFX3D_DEST_ALPHA_ADD;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0x31a6) && (z == 0x00b4));

    /* the sum held to 255 */
    draw_over_depth(&st, 0x12f0, &color, &z);
    CHECK(z == 0x00ff);

    /* without the depth write the word stays as it was, still read for the blend */
    st.depth_write = 0;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0x31a6) && (z == 0x1234));
}

/* The destination key of a triangle: a pixel whose stored destination matches is dropped, its depth and colour left
   as they are, and one that does not match is drawn as without it. */
static void
test_dest_key(void)
{
    gfx3d_state_t st;
    uint32_t      color;
    uint32_t      z;

    state_rgb565(&st);
    st.gouraud     = 0;
    st.dither      = GFX3D_DITHER_NONE;
    st.depth_bits  = 16;
    st.depth_write = 1;

    /* equal to the key: dropped, the white and the old depth stay */
    st.dest_key.mode = GFX3D_KEY_EQUAL;
    st.dest_key.mask = 0xffff;
    st.dest_key.key  = 0xffff;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xffff) && (z == 0x1234));

    /* not equal to the key: drawn */
    st.dest_key.key = 0x0000;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xfa10) && (z == 0x3fff));

    /* the mask picks the compared bits: the destination's red differs from the key's 0, so it is drawn */
    st.dest_key.mask = 0xf800;
    st.dest_key.key  = 0x0000;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xfa10) && (z == 0x3fff));

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    /* the x86-64 compiler compiles a keyed state; the arm64 one leaves it to the interpreter */
    {
        gfx3d_jit_layout_t layout;
        gfx3d_state_t      jit_st = st;

        jit_st.depth_write   = 0;
        jit_st.dest_key.mode = GFX3D_KEY_EQUAL;
        CHECK(gfx3d_jit_covered(&jit_st, &layout) == defined_x86_64_jit());
        jit_st.dest_key.mode = GFX3D_KEY_OFF;
        CHECK(gfx3d_jit_covered(&jit_st, &layout));
    }
#endif

    /* NOT_EQUAL: dropped where the destination differs from the key, drawn where it is the same */
    st.dest_key.mode = GFX3D_KEY_NOT_EQUAL;
    st.dest_key.mask = 0xffff;
    st.dest_key.key  = 0x0000;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xffff) && (z == 0x1234));
    st.dest_key.key = 0xffff;
    draw_over_depth(&st, 0x1234, &color, &z);
    CHECK((color == 0xfa10) && (z == 0x3fff));
}

/* A drawn pixel stores the state's constant, through the write mask, in place of its colour: no blend, dither or
   destination alpha applies, and the tests, the keys and the depth write do as without it. */
static void
test_constant_color(void)
{
    gfx3d_state_t st;
    uint32_t      color;
    uint32_t      z;

    state_rgb565(&st);
    st.gouraud        = 0;
    st.dither         = GFX3D_DITHER_TRUNCATED;
    st.depth_bits     = 16;
    st.depth_write    = 1;
    st.blend          = 1;
    st.blend_src      = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst      = GFX3D_BLEND_INV_SRC_ALPHA;
    st.dest_alpha     = GFX3D_DEST_ALPHA_ONE;
    st.color_constant = 1;
    st.constant_color = 0x1234;
    draw_over_depth(&st, 0x5678, &color, &z);
    CHECK((color == 0x1234) && (z == 0x3fff));
    st.color_write_mask = 0x00f0;
    draw_over_depth(&st, 0x5678, &color, &z);
    CHECK((color == 0xff3f) && (z == 0x3fff));
    st.color_write_mask = 0xffff;

    /* the alpha test sees the pixel's own alpha, 80h, and the destination key its stored colour */
    st.alpha_test = 1;
    st.alpha_func = GFX3D_CMP_GREATER;
    st.alpha_ref  = 0x80;
    draw_over_depth(&st, 0x5678, &color, &z);
    CHECK((color == 0xffff) && (z == 0x5678));
    st.alpha_ref = 0x7f;
    draw_over_depth(&st, 0x5678, &color, &z);
    CHECK((color == 0x1234) && (z == 0x3fff));
    st.dest_key.mode = GFX3D_KEY_EQUAL;
    st.dest_key.mask = 0xffff;
    st.dest_key.key  = 0xffff;
    draw_over_depth(&st, 0x5678, &color, &z);
    CHECK((color == 0xffff) && (z == 0x5678));

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    /* the span compilers leave it to the interpreter */
    {
        gfx3d_jit_layout_t layout;

        gfx3d_state_reset(&st);
        st.color_format = GFX3D_FMT_RGB565;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.color_constant = 1;
        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* The Mach64's blend rounds the sum of its two products once: (1 * 100 + 1 * 100 + 127) / 255 is 1, where a sum of the
   two terms, each rounded, is 0. The factors are those of the state; the difference lasts through clamping. */
static void
test_blend_sum_once(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0x64010101), vertex(8, 0, 0, 0x64010101), vertex(0, 8, 0, 0x64010101) };
    const uint32_t       at   = (1 * WIDTH + 1) * 4;
    uint32_t             got;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 0;
    st.dither             = GFX3D_DITHER_NONE;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst          = GFX3D_BLEND_SRC_ALPHA;
    st.blend_op           = GFX3D_BLEND_OP_ADD;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + at, 4, 0x00010101);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    got = gfx3d_load_le(vram + at, 4);
    CHECK((got & 0xffffff) == 0x000000); /* the terms round to 0 */

    st.blend_arithmetic = GFX3D_BLEND_SUM_ONCE;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + at, 4, 0x00010101);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    got = gfx3d_load_le(vram + at, 4);
    CHECK((got & 0xffffff) == 0x010101);

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    /* the x86-64 compiler compiles it; the arm64 one leaves it to the interpreter */
    {
        gfx3d_jit_layout_t layout;

        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
        st.blend_arithmetic = GFX3D_BLEND_TERMS;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.blend_arithmetic = GFX3D_BLEND_SUM_ONCE;
    }
#endif

    /* clamped at 255, not wrapped */
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + at, 4, 0x00ffffff);
    st.blend_src = GFX3D_BLEND_ONE;
    st.blend_dst = GFX3D_BLEND_ONE;
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    got = gfx3d_load_le(vram + at, 4);
    CHECK((got & 0xffffff) == 0xffffff);
}

/* The blend operations on one pixel: the weighed source and destination added, subtracted either way with a
   difference below 0 taken as 0, and the unweighed lesser and greater of the two; wrapped modulo 256 instead; and a
   destination widened with zero low bits. */
static void
test_blend_ops(void)
{
    static const struct {
        gfx3d_blend_op_t op;
        uint32_t         want;
    } ops[] = {
        { GFX3D_BLEND_OP_ADD,              0xa0c080bf }, /* the source by 0x80, the destination by 0x7f: a 0x40 + 0x60 */
        { GFX3D_BLEND_OP_SUBTRACT,         0x00400000 }, /* r 0x80 - 0x40, the rest below 0 */
        { GFX3D_BLEND_OP_REVERSE_SUBTRACT, 0x2000403f }, /* b 0x7f - 0x40 */
        { GFX3D_BLEND_OP_MIN,              0x80804080 }, /* the source 0x80ff4080 and the destination 0xc080c0ff */
        { GFX3D_BLEND_OP_MAX,              0xc0ffc0ff }
    };
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0x80ff4080), vertex(8, 0, 0, 0x80ff4080), vertex(0, 8, 0, 0x80ff4080) };

    for (size_t i = 0; i < (sizeof(ops) / sizeof(ops[0])); i++) {
        state_rgb565(&st);
        st.color_format       = GFX3D_FMT_ARGB8888;
        st.color_buffer.pitch = WIDTH * 4;
        st.gouraud            = 0;
        st.blend              = 1;
        st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
        st.blend_op           = ops[i].op;
        memset(vram, 0, sizeof(vram));
        gfx3d_store_le(vram + (1 * WIDTH + 1) * 4, 4, 0xc080c0ff);
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 4, 4) == ops[i].want);
    }

    /* wrapped: the sum and the difference modulo 256, a 0x40 + 0x60 = 0xa0 and r 0x80 + 0x40 = 0xc0 as clamped,
       b 0x40 + 0x7f = 0xbf; the difference a 0x40 - 0x60 = 0xe0, g 0x20 - 0x60 = 0xc0, b 0x40 - 0x7f = 0xc1 */
    st.blend_wrap = 1;
    st.blend_op   = GFX3D_BLEND_OP_SUBTRACT;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + (1 * WIDTH + 1) * 4, 4, 0xc080c0ff);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 4, 4) == 0xe040c0c1);

    /* the destination widened with zero low bits: an RGB565 white reads 0xf8, 0xfc, 0xf8, which ZERO/DST_COLOR squares
       to 0xf1, 0xf9, 0xf1, packed 0xf7de; widened by its high bits it reads 0xff and stays white */
    state_rgb565(&st);
    st.gouraud          = 0;
    st.dither           = GFX3D_DITHER_NONE;
    st.blend            = 1;
    st.blend_src        = GFX3D_BLEND_ZERO;
    st.blend_dst        = GFX3D_BLEND_DST_COLOR;
    st.dest_zero_extend = 1;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + (1 * WIDTH + 1) * 2, 2, 0xffff);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 2, 2) == 0xf7de);
    st.dest_zero_extend = 0;
    gfx3d_store_le(vram + (1 * WIDTH + 1) * 2, 2, 0xffff);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 2, 2) == 0xffff);
}

/* The constant factors weigh by the state's blend_color as EXT_blend_color weighs: the source 0x80ff4080 and the
   destination 0xc080c0ff by the constant 0x40206080, each channel its own (r 0xff by 0x20 is 0x20, by 0xdf 0xdf), or
   its alpha 0x40 in every channel; under both arithmetics alike. A reset state's constant is 0, which weighs as
   GFX3D_BLEND_ZERO. The x86-64 compiler compiles them; the arm64 one leaves them to the interpreter. */
static void
test_blend_constant(void)
{
    static const struct {
        gfx3d_blend_t src;
        gfx3d_blend_t dst;
        uint32_t      want;
    } pairs[] = {
        { GFX3D_BLEND_CONST_COLOR,     GFX3D_BLEND_INV_CONST_COLOR, 0xb09090bf },
        { GFX3D_BLEND_CONST_ALPHA,     GFX3D_BLEND_INV_CONST_ALPHA, 0xb0a0a0df },
        { GFX3D_BLEND_INV_CONST_COLOR, GFX3D_BLEND_CONST_ALPHA,     0x90ff5880 },
        { GFX3D_BLEND_INV_CONST_ALPHA, GFX3D_BLEND_CONST_COLOR,     0x90cf78e0 }
    };
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0x80ff4080), vertex(8, 0, 0, 0x80ff4080), vertex(0, 8, 0, 0x80ff4080) };
    const uint32_t       at   = (1 * WIDTH + 1) * 4;

    state_rgb565(&st);
    CHECK(st.blend_color == 0);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 0;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_CONST_COLOR;
    st.blend_dst          = GFX3D_BLEND_ONE;
    memset(vram, 0, sizeof(vram));
    gfx3d_store_le(vram + at, 4, 0xc080c0ff);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + at, 4) == 0xc080c0ff);

    st.blend_color = 0x40206080;
    for (int arithmetic = GFX3D_BLEND_TERMS; arithmetic <= GFX3D_BLEND_SUM_ONCE; arithmetic++)
        for (size_t i = 0; i < (sizeof(pairs) / sizeof(pairs[0])); i++) {
            st.blend_arithmetic = (gfx3d_blend_arithmetic_t) arithmetic;
            st.blend_src        = pairs[i].src;
            st.blend_dst        = pairs[i].dst;
            memset(vram, 0, sizeof(vram));
            gfx3d_store_le(vram + at, 4, 0xc080c0ff);
            gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            CHECK(gfx3d_load_le(vram + at, 4) == pairs[i].want);
        }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(gfx3d_jit_covered(&st, &layout) == defined_x86_64_jit());
    }
#endif
}

/* The signed operations add the source to the destination, or take it away, as a two's complement byte, the factors
   unread, each channel held to 0-255 or wrapped: as nxdk_pgraph_tests' SignedAdd and SignedReverseSubtract read them
   on the NV2A, the destination 0xffc08040 under sources of 0x01, 0xff, 0x7f and 0x80 on every channel. Each draw is
   held before the next (SignedAddOrder). No compiler takes them: the interpreter draws them for the JIT. */
static void
test_blend_signed(void)
{
    static const uint32_t sources[4] = { 0x01010101, 0xffffffff, 0x7f7f7f7f, 0x80808080 };
    static const struct {
        gfx3d_blend_op_t op;
        int              wrap;
        uint32_t         want[4];
    } cases[] = {
        { GFX3D_BLEND_OP_ADD_SIGNED,              0, { 0xffc18141, 0xfebf7f3f, 0xffffffbf, 0x7f400000 } },
        { GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED, 0, { 0xfebf7f3f, 0xffc18141, 0x80410100, 0xffffffc0 } },
        { GFX3D_BLEND_OP_ADD_SIGNED,              1, { 0x00c18141, 0xfebf7f3f, 0x7e3fffbf, 0x7f4000c0 } },
        { GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED, 1, { 0xfebf7f3f, 0x00c18141, 0x804101c1, 0x7f4000c0 } }
    };
    static const gfx3d_blend_t factors[3][2] = {
        { GFX3D_BLEND_ONE,       GFX3D_BLEND_ONE           },
        { GFX3D_BLEND_ZERO,      GFX3D_BLEND_ZERO          },
        { GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA }
    };
    const uint32_t at = (1 * WIDTH + 1) * 4;
    gfx3d_state_t  st;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 0;
    st.blend              = 1;
    for (size_t c = 0; c < (sizeof(cases) / sizeof(cases[0])); c++)
        for (size_t f = 0; f < 3; f++)
            for (size_t i = 0; i < 4; i++) {
                const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, sources[i]), vertex(8, 0, 0, sources[i]),
                                              vertex(0, 8, 0, sources[i]) };

                st.blend_op   = cases[c].op;
                st.blend_wrap = cases[c].wrap;
                st.blend_src  = factors[f][0];
                st.blend_dst  = factors[f][1];
                memset(vram, 0, sizeof(vram));
                gfx3d_store_le(vram + at, 4, 0xffc08040);
                gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
                if (gfx3d_load_le(vram + at, 4) != cases[c].want[i]) {
                    fprintf(stderr, "signed blend op %d wrap %d factors %zu source %08x: %08x, want %08x\n", st.blend_op,
                            st.blend_wrap, f, sources[i], gfx3d_load_le(vram + at, 4), cases[c].want[i]);
                    failures++;
                }
            }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.blend_wrap = 0;
        st.blend_src  = GFX3D_BLEND_ONE;
        st.blend_dst  = GFX3D_BLEND_ONE;
        st.blend_op   = GFX3D_BLEND_OP_ADD;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.blend_op = GFX3D_BLEND_OP_ADD_SIGNED;
        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.blend_op = GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED;
        CHECK(!gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* Signed blends drawn over one another by a renderer, compiled or not and on four threads, each held before the next:
   destination 0xfe, then 0x02 and 0xfe added (0xfd, nxdk_pgraph_tests' SignedAddOrder strip 4), and 0x01 less 0x02
   and then 0xfe (0x02, SignedReverseSubtractOrder strip 0), as the interpreter draws them one by one. */
static void
test_renderer_blend_signed(void)
{
    static uint8_t     expected[sizeof(vram)];
    gfx3d_renderer_t  *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    static const struct {
        gfx3d_blend_op_t op;
        uint32_t         destination, first, second, want;
    } strips[2] = {
        { GFX3D_BLEND_OP_ADD_SIGNED,              0xfefefefe, 0x02020202, 0xfefefefe, 0xfdfdfdfd },
        { GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED, 0x01010101, 0x02020202, 0xfefefefe, 0x02020202 }
    };
    gfx3d_state_t st;

    if (!renderer)
        return;
    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.gouraud            = 0;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_ONE;
    st.blend_dst          = GFX3D_BLEND_ONE;
    for (int pass = 0; pass < 3; pass++) {
        memset(vram, 0, sizeof(vram));
        if (pass) {
            gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
            gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        }
        for (int s = 0; s < 2; s++) /* a strip of 16 columns each */
            for (int y = 0; y < HEIGHT; y++)
                for (int x = 16 * s; x < 16 * s + 16; x++)
                    gfx3d_store_le(vram + (y * WIDTH + x) * 4, 4, strips[s].destination);
        for (int s = 0; s < 2; s++) {
            const float    x0        = (float) (16 * s);
            const uint32_t colors[2] = { strips[s].first, strips[s].second };

            st.blend_op = strips[s].op;
            for (int k = 0; k < 2; k++) {
                const gfx3d_vertex_t v[3] = { vertex(x0, 0, 0, colors[k]), vertex(x0 + 16, 0, 0, colors[k]),
                                              vertex(x0, 16, 0, colors[k]) };

                if (pass)
                    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
                else
                    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            }
        }
        if (pass) {
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        } else {
            CHECK(gfx3d_load_le(vram + (1 * WIDTH + 1) * 4, 4) == strips[0].want);
            CHECK(gfx3d_load_le(vram + (1 * WIDTH + 17) * 4, 4) == strips[1].want);
            memcpy(expected, vram, sizeof(vram));
        }
    }
    gfx3d_renderer_close(renderer);
}

/* Targets of a colour's red, its blue, or its green above its blue (ATI's R8, NVIDIA's B8 and G8B8): what a draw stores
   of 0x80c0a060; 0x10203040 added to a destination of 40h in each byte; and, with the source weighed by one less the
   destination's alpha, the destination kept, for the alpha these targets lack reads FFh. The span compiler refuses
   them. */
static void
test_target_channels(void)
{
    static const struct {
        gfx3d_format_t format;
        unsigned int   bytes;
        uint32_t       drawn, read, destination, added;
    } targets[] = {
        { GFX3D_FMT_R8,   1, 0xc0,   0xffc0ffff, 0x40,   0x60   },
        { GFX3D_FMT_B8,   1, 0x60,   0xffffff60, 0x40,   0x80   },
        { GFX3D_FMT_G8B8, 2, 0xa060, 0xffffa060, 0x4040, 0x7080 }
    };
    gfx3d_state_t st;

    for (size_t t = 0; t < (sizeof(targets) / sizeof(targets[0])); t++) {
        const unsigned int bytes = targets[t].bytes;
        const uint32_t     at    = (1 * WIDTH + 1) * bytes;

        CHECK(gfx3d_bytes_per_pixel(targets[t].format) == bytes);
        CHECK(gfx3d_pack_color(targets[t].format, 0x80c0a060) == targets[t].drawn);
        CHECK(gfx3d_unpack_color(targets[t].format, targets[t].drawn, NULL) == targets[t].read);
        for (int c = 0; c < 3; c++) {
            const uint32_t       color = c ? 0x10203040 : 0x80c0a060;
            const uint32_t       want  = (c == 0) ? targets[t].drawn : ((c == 1) ? targets[t].added : targets[t].destination);
            const gfx3d_vertex_t v[3]  = { vertex(0, 0, 0, color), vertex(8, 0, 0, color), vertex(0, 8, 0, color) };

            state_rgb565(&st);
            st.color_format       = targets[t].format;
            st.color_buffer.pitch = WIDTH * bytes;
            st.gouraud            = 0;
            st.blend              = c != 0;
            st.blend_src          = (c == 2) ? GFX3D_BLEND_INV_DST_ALPHA : GFX3D_BLEND_ONE;
            st.blend_dst          = GFX3D_BLEND_ONE;
            memset(vram, 0, sizeof(vram));
            gfx3d_store_le(vram + at, bytes, c ? targets[t].destination : 0);
            gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            if (gfx3d_load_le(vram + at, bytes) != want) {
                fprintf(stderr, "target format %d case %d: %x, want %x\n", targets[t].format, c,
                        gfx3d_load_le(vram + at, bytes), want);
                failures++;
            }
        }

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
        {
            gfx3d_jit_layout_t layout;

            st.color_format = GFX3D_FMT_ARGB8888;
            CHECK(gfx3d_jit_covered(&st, &layout));
            st.color_format = targets[t].format;
            CHECK(!gfx3d_jit_covered(&st, &layout));
        }
#endif
    }
}

/* Shaded triangles blended over one another into each of those targets by a renderer, compiled or not and on four
   threads, as the interpreter draws them. */
static void
test_renderer_target_channels(void)
{
    static const gfx3d_format_t formats[3] = { GFX3D_FMT_R8, GFX3D_FMT_B8, GFX3D_FMT_G8B8 };
    static uint8_t              expected[sizeof(vram)];
    gfx3d_renderer_t           *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t               st;

    if (!renderer)
        return;
    for (size_t f = 0; f < 3; f++) {
        state_rgb565(&st);
        st.color_format       = formats[f];
        st.color_buffer.pitch = WIDTH * gfx3d_bytes_per_pixel(formats[f]);
        st.blend              = 1;
        st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
        for (int pass = 0; pass < 3; pass++) {
            gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
            gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
            memset(vram, 0x5a, sizeof(vram));
            for (int k = 0; k < 4; k++) {
                const gfx3d_vertex_t v[3] = { vertex((float) (3 * k), 0, 0, 0x80ff4020 + 0x10203 * k),
                                              vertex(31, (float) (5 * k), 0, 0x40206080),
                                              vertex(0, 31, 0, 0xc01080f0 - 0x30000 * k) };

                if (pass)
                    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
                else
                    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            }
            if (pass) {
                gfx3d_synchronize(renderer);
                CHECK(!memcmp(vram, expected, sizeof(vram)));
            } else
                memcpy(expected, vram, sizeof(vram));
        }
    }
    gfx3d_renderer_close(renderer);
}

/* A pixel of a smoothed draw into an ARGB8888 target of colour ff102030: n of its sixteenths held, alpha
   (255 * n + 8) / 16, none drawn 0. */
static uint32_t
smooth_pixel(unsigned int n)
{
    return n ? ((((255 * n + 8) >> 4) << 24) | 0x102030) : 0;
}

/* Fails where the pixels of a smoothed draw differ from the sixteenths each holds. */
static void
check_smoothed(const char *name, const int (*at)[3], size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const uint32_t got = gfx3d_load_le(vram + (at[i][1] * WIDTH + at[i][0]) * 4, 4);

        if (got != smooth_pixel((unsigned int) at[i][2])) {
            fprintf(stderr, "smooth %s at %d,%d: %08x, want %08x\n", name, at[i][0], at[i][1], got, smooth_pixel((unsigned int) at[i][2]));
            failures++;
        }
    }
}

/* A flat ARGB8888 state smoothing the primitives of the bits. */
static void
state_smooth(gfx3d_state_t *st, uint8_t smooth)
{
    state_rgb565(st);
    st->color_format       = GFX3D_FMT_ARGB8888;
    st->color_buffer.pitch = WIDTH * 4;
    st->gouraud            = 0;
    st->dest_alpha         = GFX3D_DEST_ALPHA_RESULT;
    st->smooth             = smooth;
}

/* Smoothing, each pixel's alpha weighed by the sixteenths of it a primitive holds: the hypotenuse of (0, 0), (8, 0),
   (0, 8) holds 6 of the pixels it crosses; a line along y = 4.25 4 of row 3's and 12 of row 4's, none past its ends;
   one 2 wide along y = 4.5 8, 16 and 8, one under 1 wide as one 1 wide; a point of size 2 at (4, 4) 13 of each pixel about it. Two triangles sharing
   an edge, wound either way, hold each sample on it once, so that their sixteenths add to 16. The alpha test sees the
   weighed alpha; smoothing of other primitives leaves a triangle as it was; the span compiler takes a smoothing state,
   whose smoothed primitives the interpreter draws. */
static void
test_smooth(void)
{
    static const int triangle[][3] = {
        { 1, 1, 16 },
        { 3, 4, 6  },
        { 4, 3, 6  },
        { 0, 7, 6  },
        { 7, 0, 6  },
        { 4, 4, 0  },
        { 7, 7, 0  }
    };
    static const int line[][3] = {
        { 3,  3, 4  },
        { 3,  4, 12 },
        { 9,  4, 12 },
        { 1,  4, 0  },
        { 10, 4, 0  },
        { 3,  5, 0  }
    };
    static const int wide[][3] = {
        { 3, 2, 0  },
        { 3, 3, 8  },
        { 3, 4, 16 },
        { 3, 5, 8  },
        { 3, 6, 0  }
    };
    static const int point[][3] = {
        { 3, 3, 13 },
        { 4, 3, 13 },
        { 3, 4, 13 },
        { 4, 4, 13 },
        { 2, 3, 0  },
        { 5, 4, 0  },
        { 4, 5, 0  }
    };
    static const int tested[][3] = {
        { 1, 1, 16 },
        { 3, 4, 0  }
    };
    static uint8_t       unsmoothed[sizeof(vram)];
    const uint32_t       color = 0xff102030;
    const gfx3d_vertex_t t[3]  = { vertex(0, 0, 0, color), vertex(8, 0, 0, color), vertex(0, 8, 0, color) };
    gfx3d_state_t        st;

    state_smooth(&st, GFX3D_SMOOTH_POLYGONS);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
    check_smoothed("triangle", triangle, sizeof(triangle) / sizeof(triangle[0]));

    st.alpha_test = 1;
    st.alpha_func = GFX3D_CMP_GREATER;
    st.alpha_ref  = 100;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
    check_smoothed("alpha tested", tested, sizeof(tested) / sizeof(tested[0]));

    {
        /* a square of two triangles, the second wound the other way, its alpha 16 a sixteenth each */
        const gfx3d_vertex_t s[4] = { vertex(0, 0, 0, 0x10000000), vertex(8, 0, 0, 0x10000000), vertex(0, 8, 0, 0x10000000),
                                      vertex(8, 8, 0, 0x10000000) };
        uint8_t              first[8][8];

        state_smooth(&st, GFX3D_SMOOTH_POLYGONS);
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &s[0], &s[1], &s[2], 0.5f);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                first[y][x] = vram[(y * WIDTH + x) * 4 + 3];
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &s[1], &s[2], &s[3], 0.5f);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                if (first[y][x] + vram[(y * WIDTH + x) * 4 + 3] != 16) {
                    fprintf(stderr, "smooth shared edge at %d,%d: %d + %d sixteenths\n", x, y, first[y][x], vram[(y * WIDTH + x) * 4 + 3]);
                    failures++;
                }
    }

    {
        const gfx3d_vertex_t a = vertex(2, 4.25f, 0, color);
        const gfx3d_vertex_t b = vertex(10, 4.25f, 0, color);
        const gfx3d_vertex_t c = vertex(2, 4.5f, 0, color);
        const gfx3d_vertex_t d = vertex(10, 4.5f, 0, color);
        const gfx3d_vertex_t p = vertex(4, 4, 0, color);

        state_smooth(&st, GFX3D_SMOOTH_LINES);
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_line(&mem, &st, &a, &b, 0, 0.5f);
        check_smoothed("line", line, sizeof(line) / sizeof(line[0]));
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_wide_line(&mem, &st, &c, &d, 2.0f, 0.5f);
        check_smoothed("wide line", wide, sizeof(wide) / sizeof(wide[0]));
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_wide_line(&mem, &st, &a, &b, 0.5f, 0.5f);
        check_smoothed("line under 1 wide", line, sizeof(line) / sizeof(line[0]));
        state_smooth(&st, GFX3D_SMOOTH_POINTS);
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_smooth_point(&mem, &st, &p, 2.0f, 0.5f, NULL);
        check_smoothed("point", point, sizeof(point) / sizeof(point[0]));
    }

    state_smooth(&st, 0);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
    memcpy(unsmoothed, vram, sizeof(vram));
    st.smooth = GFX3D_SMOOTH_POINTS | GFX3D_SMOOTH_LINES;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
    CHECK(!memcmp(vram, unsmoothed, sizeof(vram)));

#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        st.smooth = 0;
        CHECK(gfx3d_jit_covered(&st, &layout));
        st.smooth = GFX3D_SMOOTH_POLYGONS | GFX3D_SMOOTH_LINES | GFX3D_SMOOTH_POINTS;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* Fails where the pixels of a smoothed line under a stipple start differ, of rows y0 on, from those holding the
   sixteenths of held at walked pixel i, x = from + i * step, of the 8 the stipple draws, and none at the others. */
static void
check_smooth_stippled(const char *name, const gfx3d_line_stipple_t *start, int from, int step, int y0, const int *held,
                      int rows)
{
    for (int i = 0; i < 8; i++)
        for (int r = 0; r < rows; r++) {
            const int      x    = from + i * step;
            const uint32_t got  = gfx3d_load_le(vram + ((y0 + r) * WIDTH + x) * 4, 4);
            const uint32_t want = smooth_pixel(stipple_bit(start, (unsigned int) i) ? (unsigned int) held[r] : 0);

            if (got != want) {
                fprintf(stderr, "smooth stippled %s at %d,%d: %08x, want %08x\n", name, x, y0 + r, got, want);
                failures++;
            }
        }
}

/* A smoothed line under a stipple holds the samples of the pieces the stipple draws, piece i those i to i + 1 major
   pixels along it from its first end, as the unsmoothed line draws walked pixel i: one along y = 4.25 from x = 2 to 10
   and back, one 2 wide along y = 4.5, in memory and by a renderer, compiled or not and on four threads, which moves the
   stipple on past the line's 8 walked pixels. */
static void
test_smooth_stipple(void)
{
    static const gfx3d_line_stipple_t start   = { 0x5b3, 12, 2, 3, 1 };
    static const int                  thin[2] = { 4, 12 };
    static const int                  wide[3] = { 8, 16, 8 };
    const uint32_t                    color   = 0xff102030;
    const gfx3d_vertex_t              a       = vertex(2, 4.25f, 0, color);
    const gfx3d_vertex_t              b       = vertex(10, 4.25f, 0, color);
    const gfx3d_vertex_t              c       = vertex(2, 4.5f, 0, color);
    const gfx3d_vertex_t              d       = vertex(10, 4.5f, 0, color);
    gfx3d_renderer_t                 *renderer;
    gfx3d_state_t                     st;

    state_smooth(&st, GFX3D_SMOOTH_LINES);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_stippled_line(&mem, &st, &a, &b, 0, 0.5f, &start);
    check_smooth_stippled("line", &start, 2, 1, 3, thin, 2);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_stippled_line(&mem, &st, &b, &a, 0, 0.5f, &start);
    check_smooth_stippled("line back", &start, 9, -1, 3, thin, 2);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_stippled_wide_line(&mem, &st, &c, &d, 2.0f, 0.5f, &start);
    check_smooth_stippled("wide line", &start, 2, 1, 3, wide, 3);

    renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    if (!renderer)
        return;
    for (int pass = 0; pass < 3; pass++) {
        gfx3d_line_stipple_t s = start;
        gfx3d_line_stipple_t past;

        gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        memset(vram, 0, sizeof(vram));
        gfx3d_stippled_line(renderer, &st, &a, &b, 0, 0.5f, &s);
        gfx3d_synchronize(renderer);
        check_smooth_stippled("renderer line", &start, 2, 1, 3, thin, 2);
        stipple_after(&start, 8, &past);
        CHECK((s.position == past.position) && (s.repeated == past.repeated));
        s = start;
        memset(vram, 0, sizeof(vram));
        gfx3d_stippled_wide_line(renderer, &st, &c, &d, 2.0f, 0.5f, &s);
        gfx3d_synchronize(renderer);
        check_smooth_stippled("renderer wide line", &start, 2, 1, 3, wide, 3);
    }
    gfx3d_renderer_close(renderer);
}

/* Smoothed triangles, lines, wide lines and points blended over one another by a renderer, compiled or not and on four
   threads, as the interpreter draws them; and under a state smoothing only the others, triangles and the square of a
   point under polygon smoothing alone, as without smoothing. */
static void
test_renderer_smooth(void)
{
    static uint8_t    expected[sizeof(vram)];
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st;
    gfx3d_state_t     apart;
    gfx3d_state_t     squares;
    gfx3d_state_t     plain;

    if (!renderer)
        return;
    state_smooth(&st, GFX3D_SMOOTH_POINTS | GFX3D_SMOOTH_LINES | GFX3D_SMOOTH_POLYGONS);
    st.gouraud     = 1;
    st.blend       = 1;
    st.blend_src   = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst   = GFX3D_BLEND_INV_SRC_ALPHA;
    apart          = st;
    apart.smooth   = GFX3D_SMOOTH_POINTS | GFX3D_SMOOTH_LINES;
    squares        = st;
    squares.smooth = GFX3D_SMOOTH_POLYGONS;
    plain          = st;
    plain.smooth   = 0;
    for (int pass = 0; pass < 3; pass++) {
        gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
        gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        memset(vram, 0x5a, sizeof(vram));
        for (int k = 0; k < 4; k++) {
            const gfx3d_vertex_t v[3] = { vertex(0.3f + (float) (3 * k), 0.6f, 0, 0x80ff4020 + 0x10203 * k),
                                          vertex(30.7f, 0.2f + (float) (5 * k), 0, 0x40206080),
                                          vertex(0.1f, 30.9f, 0, 0xc01080f0 - 0x30000 * k) };
            const gfx3d_vertex_t p    = vertex(5.5f + (float) (6 * k), 20.25f, 0, 0xe0c08040);
            const gfx3d_vertex_t q    = vertex(4.5f + (float) (7 * k), 27.25f, 0, 0xc0408020);

            if (pass) {
                gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
                gfx3d_line(renderer, &st, &v[0], &v[1], 0, 0.5f);
                gfx3d_wide_line(renderer, &st, &v[1], &v[2], 2.5f, 0.5f);
                gfx3d_point(renderer, &st, &p, 3.0f, 0.5f);
                gfx3d_draw(renderer, &apart, &v[2], &v[1], &q, 0.5f);
                gfx3d_point(renderer, &squares, &q, 3.0f, 0.5f);
            } else {
                gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
                gfx3d_draw_line(&mem, &st, &v[0], &v[1], 0, 0.5f);
                gfx3d_draw_wide_line(&mem, &st, &v[1], &v[2], 2.5f, 0.5f);
                gfx3d_draw_smooth_point(&mem, &st, &p, 3.0f, 0.5f, NULL);
                gfx3d_draw_triangle(&mem, &plain, &v[2], &v[1], &q, 0.5f);
                gfx3d_point(renderer, &plain, &q, 3.0f, 0.5f);
                gfx3d_synchronize(renderer);
            }
        }
        if (pass) {
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        } else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* Every constant factor against every factor the compiler compiles, either way round, each operation, wrapped or
   clamped, under both arithmetics and products and through the four-pixel loop and the one of single pixels (a
   destination key that keys nothing), into every target format, draws as the interpreter draws it on x86-64. A state
   of another constant is another span. */
static void
test_jit_blend_constant(void)
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_ARGB4444, GFX3D_FMT_ARGB8888 };
    gfx3d_jit_t                *jit       = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t              v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0.2f, 0x10ff8000);
    v[1] = vertex(40, 2, 0.6f, 0xf000ff40);
    v[2] = vertex(3, 30, 0.9f, 0x8040a0ff);
    for (size_t f = 0; f < (sizeof(formats) / sizeof(formats[0])); f++)
        for (int k = GFX3D_BLEND_CONST_COLOR; k <= GFX3D_BLEND_INV_CONST_ALPHA; k++)
            for (int other = GFX3D_BLEND_ZERO; other <= GFX3D_BLEND_INV_CONST_ALPHA; other++)
                for (int side = 0; side < 2; side++) {
                    const uint32_t bpp    = gfx3d_bytes_per_pixel(formats[f]);
                    const int      single = (k + other + side) & 1;
                    gfx3d_state_t  st;
                    int            match;

                    if (other == GFX3D_BLEND_PREFOG_COLOR)
                        continue; /* never compiled */
                    gfx3d_state_reset(&st);
                    st.color_format       = formats[f];
                    st.color_buffer.pitch = 64 * bpp;
                    st.clip_right         = 64;
                    st.clip_bottom        = 64;
                    st.gouraud            = 1;
                    st.blend              = 1;
                    st.blend_src          = (gfx3d_blend_t) (side ? other : k);
                    st.blend_dst          = (gfx3d_blend_t) (side ? k : other);
                    st.blend_op           = (gfx3d_blend_op_t) ((k + other) % 5);
                    st.blend_wrap         = (other >> 1) & 1;
                    st.blend_color        = 0x40206080u + (uint32_t) (other * 0x0b170d05);
                    st.dither             = (other & 1) ? GFX3D_DITHER_TRUNCATED : GFX3D_DITHER_NONE;
                    if (single) {
                        st.blend_product    = (gfx3d_product_t) (other % 3);
                        st.blend_arithmetic = (gfx3d_blend_arithmetic_t) ((other >> 2) & 1);
                        st.dest_key.mode    = GFX3D_KEY_NOT_EQUAL;
                        st.dest_key.mask    = 0;
                    }
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
                    CHECK(gfx3d_jit_soa(&st) == !single);
#endif
                    match = compiled_draw_matches(jit, &st, v);
                    if ((match == 0) || (defined_x86_64_jit() && (match != 1))) {
                        fprintf(stderr, "compiled constant blend %s: format %d factors %d %d op %d single %d\n",
                                match ? "not compiled" : "differs", formats[f], st.blend_src, st.blend_dst, st.blend_op, single);
                        failures++;
                    }
                }
    gfx3d_jit_close(jit);
}

/* Draws alike but for their blend constant, by a renderer's compiler and its four threads, draw each by its own
   constant: as the interpreter draws them one by one. */
static void
test_renderer_blend_constant(void)
{
    static uint8_t       expected[sizeof(vram)];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(0, 0, 0, 0x80ff4080), vertex(40, 0, 0, 0x80ff4080), vertex(0, 40, 0, 0x80ff4080) };

    if (!renderer)
        return;
    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_CONST_COLOR;
    st.blend_dst          = GFX3D_BLEND_INV_CONST_ALPHA;
    for (int pass = 0; pass < 3; pass++) {
        memset(vram, 0x5a, sizeof(vram));
        if (pass) {
            gfx3d_renderer_set_jit(renderer, GFX3D_JIT_ON);
            gfx3d_renderer_set_threads(renderer, (pass == 2) ? 4 : 1);
        }
        for (uint32_t i = 0; i < 8; i++) {
            st.blend_color = 0x40206080u + i * 0x1c0b2913u;
            if (pass)
                gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
            else
                gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        }
        if (pass) {
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        } else
            memcpy(expected, vram, sizeof(vram));
    }
    gfx3d_renderer_close(renderer);
}

/* The alpha planes, blended by and adding to the destination alpha in the depth words, draw as the interpreter draws
   them: the host's compiler leaves them to the interpreter. */
static void
test_jit_alpha_in_depth(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format        = GFX3D_FMT_RGB565;
    st.color_buffer.pitch  = 64 * 2;
    st.clip_right          = 64;
    st.clip_bottom         = 64;
    st.depth_write         = 1;
    st.depth_bits          = 16;
    st.depth_buffer.offset = COMPILED_BUFFER;
    st.depth_buffer.pitch  = 64 * 2;
    st.blend               = 1;
    st.blend_src           = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst           = GFX3D_BLEND_DST_ALPHA;
    st.alpha_in_depth      = 1;
    st.dest_alpha          = GFX3D_DEST_ALPHA_ADD;

    v[0] = vertex(0, 0, 0.1f, 0x80406080);
    v[1] = vertex(48, 4, 0.5f, 0x2020c010);
    v[2] = vertex(2, 40, 0.9f, 0x4090ff30);
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    /* the sum alone, into the colour buffer's alpha */
    st.alpha_in_depth = 0;
    st.color_format   = GFX3D_FMT_ARGB4444;
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* A bilinear texture mirrored as the 3dfx TMU mirrors, across odd repeats, draws as the interpreter draws it: the host's
   compiler leaves it to the interpreter. */
static void
test_jit_wrap_mirror_complement(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.textures           = 1;
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].format          = GFX3D_FMT_ARGB8888;
    st.texture[0].log2_width      = 3;
    st.texture[0].log2_height     = 3;
    st.texture[0].levels          = 1;
    st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
    st.texture[0].mag_filter      = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter      = GFX3D_FILTER_LINEAR;
    st.texture[0].wrap_s          = GFX3D_WRAP_MIRROR_COMPLEMENT;
    st.texture[0].wrap_t          = GFX3D_WRAP_MIRROR_COMPLEMENT;
    st.texture_function           = GFX3D_TEX_REPLACE;

    v[0] = vertex(0, 0, 0.5f, 0xff20c040);
    v[1] = vertex(48, 3, 0.5f, 0xff40a020);
    v[2] = vertex(2, 44, 0.5f, 0xff802010);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = 0.3f + 1.7f * (float) k;
        v[k].attr.tex[0].t = 2.6f - 1.1f * (float) k;
    }
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* A texture in an order draws as the interpreter draws it: the host's compiler samples it with a call. */
static void
test_jit_texel_order(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    texel_orders_init();
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.textures           = 1;
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].format          = GFX3D_FMT_RGB565;
    st.texture[0].log2_width      = 3;
    st.texture[0].log2_height     = 3;
    st.texture[0].levels          = 2;
    st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
    st.texture[0].level_offset[1] = COMPILED_BUFFER * 2 + 128;
    st.texture[0].order           = texel_orders;
    st.texture_function           = GFX3D_TEX_REPLACE;

    v[0] = vertex(0, 0, 0.5f, 0xff20c040);
    v[1] = vertex(48, 3, 0.5f, 0xff40a020);
    v[2] = vertex(2, 44, 0.5f, 0xff802010);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = 0.3f + 1.7f * (float) k;
        v[k].attr.tex[0].t = 2.6f - 1.1f * (float) k;
    }
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* A 4444 texel widened with zero bits, in its colours alone, and with its own high bits. */
static void
test_zero_extend_color(void)
{
    gfx3d_texture_t tex;

    memset(vram, 0, sizeof(vram));
    small_texture(&tex, 64);
    tex.format = GFX3D_FMT_ARGB4444;
    gfx3d_store_le(vram + 64, 2, 0x8123);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0x88112233);
    tex.zero_extend = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0x80102030);
    tex.zero_extend = GFX3D_ZERO_EXTEND_COLOR;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0x88102030);
}

/* A VQ8 texture draws as the interpreter draws it: the host's compiler samples it with a call. */
static void
test_jit_vq_texture(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    vq_blocks_init();
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.textures           = 1;
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].format          = GFX3D_FMT_VQ8;
    st.texture[0].log2_width      = 4;
    st.texture[0].log2_height     = 4;
    st.texture[0].levels          = 1;
    st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
    st.texture[0].codebook        = vq_blocks[0];
    st.texture_function           = GFX3D_TEX_REPLACE;

    v[0] = vertex(0, 0, 0.5f, 0xff20c040);
    v[1] = vertex(48, 3, 0.5f, 0xff40a020);
    v[2] = vertex(2, 44, 0.5f, 0xff802010);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = 0.3f + 1.7f * (float) k;
        v[k].attr.tex[0].t = 2.6f - 1.1f * (float) k;
    }
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* Textures of the Rage Pro's filter rule draw as the interpreter draws them: the host's compiler samples them with a
   call. */
static void
test_jit_filter_cells(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.textures           = 1;
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].format          = GFX3D_FMT_ARGB8888;
    st.texture[0].log2_width      = 3;
    st.texture[0].log2_height     = 3;
    st.texture[0].levels          = 1;
    st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
    st.texture[0].mag_filter      = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter      = GFX3D_FILTER_LINEAR;
    st.texture[0].filter_rule     = GFX3D_FILTER_RULE_CELLS;
    st.texture[0].weight_bits     = 4;
    st.texture_function           = GFX3D_TEX_REPLACE;

    v[0] = vertex(0, 0, 0.5f, 0xff20c040);
    v[1] = vertex(48, 3, 0.5f, 0xff40a020);
    v[2] = vertex(2, 44, 0.5f, 0xff802010);
    for (int k = 0; k < 3; k++) {
        v[k].attr.tex[0].s = 0.3f + 1.7f * (float) k;
        v[k].attr.tex[0].t = 2.6f - 1.1f * (float) k;
    }
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* A texture of each level of detail rule draws as the interpreter draws it: the host's compiler samples it with a
   call, with the triangle's own value under GFX3D_LOD_TRIANGLE_W. */
static void
test_jit_lod_rules(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    for (int rule = GFX3D_LOD_FOOTPRINT_LINEAR; rule <= GFX3D_LOD_TRIANGLE_W; rule++) {
        gfx3d_state_reset(&st);
        st.color_format       = GFX3D_FMT_ARGB8888;
        st.color_buffer.pitch = 64 * 4;
        st.clip_right         = 64;
        st.clip_bottom        = 64;
        st.perspective        = 1;
        st.textures           = 1;
        gfx3d_texture_reset(&st.texture[0]);
        st.texture[0].format          = GFX3D_FMT_ARGB8888;
        st.texture[0].log2_width      = 4;
        st.texture[0].log2_height     = 4;
        st.texture[0].levels          = 3;
        st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
        st.texture[0].level_offset[1] = COMPILED_BUFFER * 2 + 1024;
        st.texture[0].level_offset[2] = COMPILED_BUFFER * 2 + 1024 + 256;
        st.texture[0].mag_filter      = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter      = GFX3D_FILTER_NEAREST;
        st.texture[0].mip_filter      = GFX3D_MIP_LINEAR;
        st.texture[0].lod_rule        = (gfx3d_lod_rule_t) rule;
        st.texture_function           = GFX3D_TEX_REPLACE;

        v[0] = vertex(0, 0, 0.5f, 0xff20c040);
        v[1] = vertex(48, 3, 0.5f, 0xff40a020);
        v[2] = vertex(2, 44, 0.5f, 0xff802010);
        for (int k = 0; k < 3; k++) {
            v[k].attr.tex[0].s = 0.3f + 1.7f * (float) k;
            v[k].attr.tex[0].t = 2.6f - 1.1f * (float) k;
            v[k].attr.tex[0].w = 0.4f + 0.4f * (float) k;
            v[k].lod[0]        = 0.75f;
        }
        CHECK(compiled_draw_matches(jit, &st, v) != 0);
    }
    gfx3d_jit_close(jit);
}

/* A level of detail held to min_lod draws as the interpreter draws it, under the footprint's rule and the triangle's,
   mipmaps linear or nearest, triangles minified and magnified: the host's compiler holds it itself. Held past the last
   level, every triangle draws otherwise than unheld. */
static void
test_jit_min_lod(void)
{
    static const float min_lods[3] = { 0.5f, 1.25f, 2.75f };
    static uint8_t     unheld[sizeof(compiled_expected)];
    gfx3d_jit_t       *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t      st;
    gfx3d_vertex_t     v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    for (int c = 0; c < 8; c++) {
        const float span = (c & 4) ? 0.1f : 1.0f; /* minified, or magnified */

        gfx3d_state_reset(&st);
        st.color_format       = GFX3D_FMT_ARGB8888;
        st.color_buffer.pitch = 64 * 4;
        st.clip_right         = 64;
        st.clip_bottom        = 64;
        st.textures           = 1;
        gfx3d_texture_reset(&st.texture[0]);
        st.texture[0].format          = GFX3D_FMT_ARGB8888;
        st.texture[0].log2_width      = 4;
        st.texture[0].log2_height     = 4;
        st.texture[0].levels          = 3;
        st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
        st.texture[0].level_offset[1] = COMPILED_BUFFER * 2 + 1024;
        st.texture[0].level_offset[2] = COMPILED_BUFFER * 2 + 1024 + 256;
        st.texture[0].mag_filter      = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter      = GFX3D_FILTER_NEAREST;
        st.texture[0].mip_filter      = (c & 1) ? GFX3D_MIP_NEAREST : GFX3D_MIP_LINEAR;
        st.texture[0].lod_rule        = (c & 2) ? GFX3D_LOD_TRIANGLE_W : GFX3D_LOD_FOOTPRINT;
        st.texture_function           = GFX3D_TEX_REPLACE;
        v[0]                          = vertex(0, 0, 0.5f, 0xff20c040);
        v[1]                          = vertex(48, 3, 0.5f, 0xff40a020);
        v[2]                          = vertex(2, 44, 0.5f, 0xff802010);
        for (int k = 0; k < 3; k++) {
            v[k].attr.tex[0].s = (0.3f + 1.7f * (float) k) * span;
            v[k].attr.tex[0].t = (2.6f - 1.1f * (float) k) * span;
            v[k].attr.tex[0].w = 0.4f + 0.4f * (float) k;
            v[k].lod[0]        = (c & 4) ? -2.0f : 0.25f;
        }
        CHECK(compiled_draw_matches(jit, &st, v) == 1);
        memcpy(unheld, compiled_expected, sizeof(unheld));
        for (int m = 0; m < 3; m++) {
            st.texture[0].min_lod = min_lods[m];
            if (compiled_draw_matches(jit, &st, v) != 1) {
                fprintf(stderr, "min_lod %g case %d: compiled differs\n", min_lods[m], c);
                failures++;
            }
        }
        CHECK(memcmp(compiled_expected, unheld, sizeof(unheld)) != 0);
    }
    gfx3d_jit_close(jit);
}

/* A blend and a combine weighing by truncated products, and a blend by the colour before the fog, draw as the
   interpreter draws them: the host's compiler leaves them to the interpreter. */
static void
test_jit_truncating_products(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
    st.blend_product      = GFX3D_PRODUCT_TRUNCATE;

    v[0] = vertex(0, 0, 0.1f, 0x80406080);
    v[1] = vertex(48, 4, 0.5f, 0x2020c010);
    v[2] = vertex(2, 40, 0.9f, 0x4090ff30);
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    /* a blend by the colour before the fog */
    st.blend_product = GFX3D_PRODUCT_ROUND;
    st.blend_dst     = GFX3D_BLEND_PREFOG_COLOR;
    st.fog           = 1;
    st.fog_color     = 0x204060;
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    st.fog                        = 0;
    st.blend                      = 0;
    st.combine                    = 1;
    st.combiner.product           = GFX3D_PRODUCT_TRUNCATE;
    st.combiner.color0            = 0x7f204060;
    st.combiner.color.rgb.a       = operand_of(GFX3D_SOURCE_ITERATED);
    st.combiner.color.rgb.c       = operand_of(GFX3D_SOURCE_COLOR0);
    st.combiner.color.alpha       = st.combiner.color.rgb;
    st.combiner.color.rgb.c.alpha = 1;
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* A blend reading the destination with the dither taken back draws as the interpreter draws it: the host's compiler
   leaves it to the interpreter. */
static void
test_jit_dither_subtract(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_RGB565;
    st.color_buffer.pitch = 64 * 2;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.dither             = GFX3D_DITHER_TRUNCATED;
    st.blend              = 1;
    st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
    st.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
    st.dither_subtract    = 1;

    v[0] = vertex(0, 0, 0.1f, 0x80406080);
    v[1] = vertex(48, 4, 0.5f, 0x2020c010);
    v[2] = vertex(2, 40, 0.9f, 0x4090ff30);
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* Every dither draws as the interpreter draws it: each kind, each matrix and the cap on red, into every 15/16-bit
   target and one it leaves be, blended and not. The x86-64 compiler compiles each. */
static void
test_jit_dither_kinds(void)
{
    static const gfx3d_format_t        formats[]  = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555, GFX3D_FMT_ARGB4444,
                                                      GFX3D_FMT_ARGB8888 };
    static const gfx3d_dither_kind_t   kinds[]    = { GFX3D_DITHER_TRUNCATED, GFX3D_DITHER_FULL_RANGE, GFX3D_DITHER_FULL_RANGE_GREEN };
    static const gfx3d_dither_matrix_t matrices[] = { GFX3D_DITHER_4X4, GFX3D_DITHER_4X8, GFX3D_DITHER_2X2 };
    static const uint8_t               red_max[]  = { 0, 3, 6 };
    gfx3d_jit_t                       *jit        = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t                     v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0.2f, 0x10ff0800);
    v[1] = vertex(60, 3, 0.6f, 0xf008f7c4);
    v[2] = vertex(5, 50, 0.9f, 0x803c10fb);
    for (size_t f = 0; f < (sizeof(formats) / sizeof(formats[0])); f++)
        for (size_t k = 0; k < (sizeof(kinds) / sizeof(kinds[0])); k++)
            for (size_t m = 0; m < (sizeof(matrices) / sizeof(matrices[0])); m++)
                for (size_t r = 0; r < (sizeof(red_max) / sizeof(red_max[0])); r++) {
                    const uint32_t bpp = gfx3d_bytes_per_pixel(formats[f]);
                    gfx3d_state_t  st;
                    int            match;

                    gfx3d_state_reset(&st);
                    st.color_format       = formats[f];
                    st.color_buffer.pitch = 64 * bpp;
                    st.clip_right         = 64;
                    st.clip_bottom        = 64;
                    st.gouraud            = 1;
                    st.dither             = kinds[k];
                    st.dither_matrix      = matrices[m];
                    st.dither_red_max     = red_max[r];
                    st.blend              = (f + k + m + r) & 1;
                    st.blend_src          = GFX3D_BLEND_SRC_ALPHA;
                    st.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
                    match                 = compiled_draw_matches(jit, &st, v);
#if defined(GFX3D_JIT_X86_64)
                    if (match != 1) {
#else
                    if (match == 0) {
#endif
                        fprintf(stderr, "compiled dither %s: format %d kind %d matrix %d red max %u blend %d\n",
                                match ? "not compiled" : "differs", formats[f], kinds[k], matrices[m], red_max[r], st.blend);
                        failures++;
                    }
                }
    gfx3d_jit_close(jit);
}

/* A stage weighing its texel by its detail factor draws as the interpreter draws it: the host's compiler leaves it to
   the interpreter. */
static void
test_jit_detail_factor(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.textures           = 1;
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].format          = GFX3D_FMT_ARGB8888;
    st.texture[0].log2_width      = 4;
    st.texture[0].log2_height     = 4;
    st.texture[0].levels          = 1;
    st.texture[0].level_offset[0] = COMPILED_BUFFER * 2;
    st.combine                    = 1;
    st.combiner.product           = GFX3D_PRODUCT_SHIFT;
    st.combiner.stage[0].rgb.a    = operand_of(GFX3D_SOURCE_TEXEL);
    st.combiner.stage[0].rgb.c    = operand_of(GFX3D_SOURCE_DETAIL);
    st.combiner.stage[0].alpha    = st.combiner.stage[0].rgb;
    st.combiner.color.rgb.a       = operand_of(GFX3D_SOURCE_TEXTURE);
    st.combiner.color.rgb.c       = one();
    st.combiner.color.alpha       = st.combiner.color.rgb;
    st.combiner.detail[0]         = (gfx3d_detail_t) { 0x100, 6, 0xc0 }; /* the max: coordinates that stay put are at -16 */

    v[0] = vertex(0, 0, 0.5f, 0xff20c040);
    v[1] = vertex(48, 3, 0.5f, 0xff40a020);
    v[2] = vertex(2, 44, 0.5f, 0xff802010);
    CHECK(compiled_draw_matches(jit, &st, v) != 0);
    gfx3d_jit_close(jit);
}

/* The host's compiler tests and writes a 24-bit depth in [31:8] of its words as the interpreter does, under every
   depth function, over the random words compiled_init leaves, their low bytes kept. */
static void
test_jit_depth_shift(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0.2f, 0xff20c040);
    v[1] = vertex(48, 3, 0.7f, 0xff40a020);
    v[2] = vertex(2, 44, 0.45f, 0xff802010);
    for (int func = GFX3D_CMP_NEVER; func <= GFX3D_CMP_ALWAYS; func++) {
        gfx3d_state_t st;

        gfx3d_state_reset(&st);
        st.color_format        = GFX3D_FMT_ARGB8888;
        st.color_buffer.pitch  = 64 * 4;
        st.clip_right          = 64;
        st.clip_bottom         = 64;
        st.depth_test          = 1;
        st.depth_write         = 1;
        st.depth_func          = (gfx3d_compare_t) func;
        st.depth_bits          = 24;
        st.depth_shift         = 8;
        st.depth_buffer.offset = COMPILED_BUFFER;
        st.depth_buffer.pitch  = 64 * 4;
        if (compiled_draw_matches(jit, &st, v) != 1) {
            fprintf(stderr, "compiled depth in [31:8] differs: function %d\n", func);
            failures++;
        }
    }
    gfx3d_jit_close(jit);
}

/* The host's compiler blends four pixels at a time as the interpreter blends each: every pair of blend factors, each
   blend operation wrapped or clamped, the destination widened either way and every destination alpha, into every
   target format, over a destination of all colours and alphas, from a Gouraud
   triangle whose colours and alphas vary along its rows. */
static void
test_jit_blends(void)
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555,
                                              GFX3D_FMT_ARGB4444, GFX3D_FMT_XRGB8888, GFX3D_FMT_ARGB8888 };
    gfx3d_jit_t                *jit       = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t              v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0.2f, 0x10ff8000);
    v[1] = vertex(40, 2, 0.6f, 0xf000ff40);
    v[2] = vertex(3, 30, 0.9f, 0x8040a0ff);
    for (size_t f = 0; f < (sizeof(formats) / sizeof(formats[0])); f++)
        for (int fsrc = GFX3D_BLEND_ZERO; fsrc <= GFX3D_BLEND_SRC_ALPHA_SATURATE; fsrc++)
            for (int fdst = GFX3D_BLEND_ZERO; fdst <= GFX3D_BLEND_SRC_ALPHA_SATURATE; fdst++) {
                const int      dest = (fsrc + fdst) % 7;
                gfx3d_state_t  st;
                const uint32_t bpp = gfx3d_bytes_per_pixel(formats[f]);

                gfx3d_state_reset(&st);
                st.color_format       = formats[f];
                st.color_buffer.pitch = 64 * bpp;
                st.clip_right         = 64;
                st.clip_bottom        = 64;
                st.blend              = 1;
                st.blend_src          = (gfx3d_blend_t) fsrc;
                st.blend_dst          = (gfx3d_blend_t) fdst;
                st.dest_alpha         = (gfx3d_dest_alpha_t) dest;
                st.blend_op           = (gfx3d_blend_op_t) ((fsrc + 2 * fdst) % 5);
                st.blend_wrap         = fdst & 1;
                st.dest_zero_extend   = (fsrc >> 1) & 1;
                st.dither             = (fsrc & 1) ? GFX3D_DITHER_TRUNCATED : GFX3D_DITHER_NONE;
                if (compiled_draw_matches(jit, &st, v) != 1) {
                    fprintf(stderr, "compiled blend differs: format %d factors %d %d op %d wrap %d zero %d dest alpha %d\n",
                            formats[f], fsrc, fdst, st.blend_op, st.blend_wrap, st.dest_zero_extend, dest);
                    failures++;
                }
            }
    gfx3d_jit_close(jit);
}

/* A blend under every product and both arithmetics, with every pair of factors and every operation, and the
   destination key's two modes on stored colours, draw as the interpreter draws them; the x86-64 compiler compiles each,
   the arm64 one only the rounded terms without a key. */
static void
test_jit_blend_arithmetic(void)
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_ARGB4444, GFX3D_FMT_ARGB8888 };
    gfx3d_jit_t                *jit       = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_vertex_t              v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    v[0] = vertex(0, 0, 0.2f, 0x10ff8000);
    v[1] = vertex(40, 2, 0.6f, 0xf000ff40);
    v[2] = vertex(3, 30, 0.9f, 0x8040a0ff);
    for (size_t f = 0; f < (sizeof(formats) / sizeof(formats[0])); f++)
        for (int product = GFX3D_PRODUCT_ROUND; product <= GFX3D_PRODUCT_TRUNCATE; product++)
            for (int arithmetic = GFX3D_BLEND_TERMS; arithmetic <= GFX3D_BLEND_SUM_ONCE; arithmetic++)
                for (int fsrc = GFX3D_BLEND_ZERO; fsrc <= GFX3D_BLEND_SRC_ALPHA_SATURATE; fsrc++)
                    for (int fdst = GFX3D_BLEND_ZERO; fdst <= GFX3D_BLEND_SRC_ALPHA_SATURATE; fdst += 3) {
                        const uint32_t bpp = gfx3d_bytes_per_pixel(formats[f]);
                        const int      key = (fsrc + fdst + product) % 3; /* none, equal, not equal */
                        gfx3d_state_t  st;
                        int            match;

                        gfx3d_state_reset(&st);
                        st.color_format       = formats[f];
                        st.color_buffer.pitch = 64 * bpp;
                        st.clip_right         = 64;
                        st.clip_bottom        = 64;
                        st.gouraud            = 1;
                        st.blend              = 1;
                        st.blend_src          = (gfx3d_blend_t) fsrc;
                        st.blend_dst          = (gfx3d_blend_t) fdst;
                        st.blend_op           = (gfx3d_blend_op_t) ((fsrc + fdst) % 5);
                        st.blend_wrap         = (fsrc >> 2) & 1;
                        st.blend_product      = (gfx3d_product_t) product;
                        st.blend_arithmetic   = (gfx3d_blend_arithmetic_t) arithmetic;
                        st.dither             = (fdst & 1) ? GFX3D_DITHER_TRUNCATED : GFX3D_DITHER_NONE;
                        st.dest_key.mode      = (key == 0) ? GFX3D_KEY_OFF : ((key == 1) ? GFX3D_KEY_EQUAL : GFX3D_KEY_NOT_EQUAL);
                        st.dest_key.mask      = (bpp == 2) ? 0x0f0f : 0x0000ff00;
                        st.dest_key.key       = (uint32_t) (fsrc * 0x1111);
                        match                 = compiled_draw_matches(jit, &st, v);
                        if ((match == 0) || (defined_x86_64_jit() && (match != 1))) {
                            fprintf(stderr, "compiled blend %s: format %d product %d arithmetic %d factors %d %d op %d key %d\n",
                                    match ? "not compiled" : "differs", formats[f], product, arithmetic, fsrc, fdst, st.blend_op, key);
                            failures++;
                        }
                    }
    gfx3d_jit_close(jit);
}

/* Textures under the ATI Rage Pro's rules draw as the interpreter draws them: GFX3D_FILTER_RULE_CELLS of every
   weighing a span samples, GFX3D_LOD_TRIANGLE_W under every mipmap filter at levels of detail of the triangle's first
   vertex and of w, levels in orders of their own, magnified and minified, wrapped every way, with and without
   perspective and the texel alpha mask. The x86-64 compiler samples each in the span, but for the rules of spans,
   GFX3D_LOD_MAX_DERIVATIVE and GFX3D_MIP_OTHER_ALPHA, which a triangle takes as GFX3D_LOD_FOOTPRINT and GFX3D_MIP_LINEAR
   through the interpreter's sampler. */
static void
test_jit_cells_triangle_w_order(void)
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_ARGB4444, GFX3D_FMT_ARGB8888,
                                              GFX3D_FMT_CI8, GFX3D_FMT_RGB332 };
    static uint32_t             tables[GFX3D_MAX_LEVELS][2][32];
    gfx3d_texel_order_t         order[GFX3D_MAX_LEVELS];
    gfx3d_jit_t                *jit  = gfx3d_jit_create(gfx3d_jit_host_compile);
    uint32_t                    seed = 77;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    memset(order, 0, sizeof(order));
    for (int iter = 0; iter < 600; iter++) {
        gfx3d_state_t    st;
        gfx3d_texture_t *tex = &st.texture[0];
        gfx3d_vertex_t   v[3];
        uint32_t         at  = 2 * COMPILED_BUFFER;
        int              match;
        int              in_span;

        gfx3d_state_reset(&st);
        st.color_format       = GFX3D_FMT_RGB565;
        st.color_buffer.pitch = 64 * 2;
        st.clip_right         = 64;
        st.clip_bottom        = 64;
        st.gouraud            = 1;
        st.textures           = 1;
        st.texture_function   = GFX3D_TEX_MODULATE;
        st.perspective        = next_random(&seed) & 1;
        st.texel_alpha_mask   = (next_random(&seed) % 4) ? GFX3D_TEXEL_ALPHA_OFF : (gfx3d_texel_alpha_mask_t) (1 + next_random(&seed) % 3);
        tex->format           = formats[next_random(&seed) % (sizeof(formats) / sizeof(formats[0]))];
        tex->palette          = compiled_palette;
        tex->log2_width       = 2 + next_random(&seed) % 4;
        tex->log2_height      = 2 + next_random(&seed) % 4;
        tex->levels           = 1 + next_random(&seed) % (((tex->log2_width > tex->log2_height) ? tex->log2_width : tex->log2_height) + 1);
        for (unsigned int l = 0; l < tex->levels; l++) {
            tex->level_offset[l] = at;
            at += gfx3d_level_size(tex->log2_width, l) * gfx3d_level_size(tex->log2_height, l) * gfx3d_bytes_per_pixel(tex->format);
        }
        tex->filter_rule  = (next_random(&seed) % 4) ? GFX3D_FILTER_RULE_CELLS : GFX3D_FILTER_RULE_FLOOR;
        tex->weight_bits  = (next_random(&seed) % 3) ? (3 + next_random(&seed) % 2) : 0;
        tex->lod_rule     = (next_random(&seed) % 4) ? GFX3D_LOD_TRIANGLE_W
                                                     : ((next_random(&seed) % 4) ? GFX3D_LOD_FOOTPRINT : GFX3D_LOD_MAX_DERIVATIVE);
        tex->mip_filter   = (gfx3d_mip_filter_t) (next_random(&seed) % 5); /* GFX3D_MIP_OTHER_ALPHA as LINEAR */
        tex->min_filter   = (gfx3d_filter_t) (next_random(&seed) & 1);
        tex->mag_filter   = (gfx3d_filter_t) (next_random(&seed) & 1);
        tex->wrap_s       = (gfx3d_wrap_t) (next_random(&seed) % 4);
        tex->wrap_t       = (gfx3d_wrap_t) (next_random(&seed) % 4);
        tex->border_color = next_random(&seed);
        tex->lod_bias     = (next_random(&seed) & 1) ? 0.0f : ((float) (next_random(&seed) % 20) / 8.0f - 1.0f);
        tex->texel_offset = (next_random(&seed) % 3) ? 0.0f : 0.5f;
        if ((next_random(&seed) % 3) == 0) { /* each level's texels in an order: rows' bits swapped about */
            for (unsigned int l = 0; l < tex->levels; l++) {
                const uint32_t w    = gfx3d_level_size(tex->log2_width, l);
                const uint32_t h    = gfx3d_level_size(tex->log2_height, l);
                const uint32_t flip = next_random(&seed);

                for (uint32_t u = 0; u < w; u++)
                    tables[l][0][u] = u ^ (flip & (w - 1));
                for (uint32_t y = 0; y < h; y++)
                    tables[l][1][y] = (y ^ ((flip >> 8) & (h - 1))) * w;
                order[l].u = tables[l][0];
                order[l].v = tables[l][1];
            }
            tex->order = order;
        }
        for (int k = 0; k < 3; k++) {
            const float span = (float) (1 + next_random(&seed) % 12) / 2.0f; /* texture repeats across the triangle */

            v[k]               = vertex((k == 1) ? 56.0f : 2.0f, (k == 2) ? 50.0f : 3.0f, 0.5f, 0xff808080 | next_random(&seed));
            v[k].attr.tex[0].w = st.perspective ? ((float) (next_random(&seed) % 400) / 100.0f + 0.01f) : 1.0f;
            v[k].attr.tex[0].s = ((k == 1) ? span : -0.3f) * v[k].attr.tex[0].w;
            v[k].attr.tex[0].t = ((k == 2) ? span : 0.2f) * v[k].attr.tex[0].w;
            v[k].lod[0]        = (float) (next_random(&seed) % 64) / 8.0f - 2.0f;
        }
        in_span = (tex->lod_rule != GFX3D_LOD_MAX_DERIVATIVE) && (tex->mip_filter != GFX3D_MIP_OTHER_ALPHA);
        match   = compiled_draw_matches(jit, &st, v);
        if ((match == 0) || (defined_x86_64_jit() && ((match != 1) || (gfx3d_jit_stage_inline(&st, 0) != in_span)))) {
            fprintf(stderr, "compiled Rage Pro sampling %s: iteration %d format %d rule %d bits %u lod rule %d mip %d filters %d/%d wraps %d/%d order %d perspective %d mask %d\n",
                    !match ? "differs" : ((match < 0) ? "not compiled" : "not in the span"), iter, tex->format, tex->filter_rule,
                    tex->weight_bits, tex->lod_rule, tex->mip_filter, tex->min_filter, tex->mag_filter, tex->wrap_s, tex->wrap_t,
                    tex->order != NULL, st.perspective, st.texel_alpha_mask);
            failures++;
            if (failures > 20)
                break;
        }
    }
    gfx3d_jit_close(jit);
}

/* A row whose 32-bit colours cover its 16-bit depths, each pixel's colour the next pixel's depth, is drawn by the
   compiled span pixel after pixel, as the interpreter draws it, each depth test reading the colour the pixel before
   wrote. */
static void
test_jit_depth_under_color(void)
{
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 64 * 4;
    st.clip_right         = 64;
    st.clip_bottom        = 64;
    st.depth_test         = 1;
    st.depth_write        = 1;
    st.depth_func         = GFX3D_CMP_LESS;
    st.depth_buffer.pitch = 64 * 4;

    v[0] = vertex(0, 0, 0.1f, 0x80406080);
    v[1] = vertex(48, 4, 0.5f, 0xff20c010);
    v[2] = vertex(2, 40, 0.9f, 0x4090ff30);
    CHECK(compiled_draw_matches(jit, &st, v) == 1);
    gfx3d_jit_close(jit);
}

/* A bilinear sample just below a texel's centre lies a whole texel past the one before once rounded, and takes
   none of the next, compiled as interpreted. */
static void
test_jit_bilinear_whole_fraction(void)
{
    const float    s   = nextafterf(0.5f / 8.0f, 0.0f); /* s * 8 - 0.5 is -2^-25: 1 - 2^-25 rounds to 1 */
    gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3];

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    compiled_texture_state(&st);
    st.texture[0].mag_filter = st.texture[0].min_filter = GFX3D_FILTER_LINEAR;

    v[0] = vertex(0, 0, 0, 0xffffffff);
    v[1] = vertex(16, 0, 0, 0xffffffff);
    v[2] = vertex(0, 16, 0, 0xffffffff);
    for (int k = 0; k < 3; k++)
        v[k].attr.tex[0].s = v[k].attr.tex[0].t = s;
    CHECK(compiled_draw_matches(jit, &st, v) == 1);
    gfx3d_jit_close(jit);
}

/* With perspective, a span's NaN w divides its coordinates as one that is not 0 does, and a w of 0 leaves them,
   in a compiled span as in gfx3d_shade_span. */
static void
test_jit_perspective_odd_w(void)
{
    gfx3d_jit_t  *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
    gfx3d_state_t st;
    gfx3d_span_fn fn;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    compiled_texture_state(&st);
    st.perspective = 1;
    fn             = gfx3d_jit_span(jit, &st);
    CHECK(fn != NULL);
    for (int odd = 0; fn && (odd < 2); odd++) {
        gfx3d_attr_t start;
        gfx3d_attr_t dx;
        gfx3d_attr_t dy;

        memset(&start, 0, sizeof(start));
        memset(&dx, 0, sizeof(dx));
        memset(&dy, 0, sizeof(dy));
        start.a = start.r = start.g = start.b = 255.0f;
        start.tex[0].s                        = 0.3f;
        start.tex[0].t                        = 0.6f;
        start.tex[0].w                        = odd ? NAN : 0.0f;
        dx.tex[0].s                           = 0.05f;
        memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
        gfx3d_shade_span(&compiled_mem, &st, 3, 0, 16, &start, &dx, &dy);
        memcpy(compiled_expected, compiled_vram, sizeof(compiled_vram));
        memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
        fn(&compiled_span, &st, 3, 0, 16, &start, &dx, &dy);
        CHECK(!memcmp(compiled_vram, compiled_expected, sizeof(compiled_vram)));
    }
    gfx3d_jit_close(jit);
}

/* A compiled row of a trilinear texture whose pixels each cover ds texels across, at a bias, draws as the
   interpreter's: 1, 0 when it differs, -1 when the state is not compiled. */
static int
footprint_span_matches(gfx3d_jit_t *jit, float ds, unsigned int log2, float bias)
{
    gfx3d_state_t    st;
    gfx3d_texture_t *tex = &st.texture[0];
    gfx3d_attr_t     start;
    gfx3d_attr_t     dx;
    gfx3d_attr_t     dy;
    gfx3d_span_fn    fn;

    compiled_texture_state(&st);
    st.perspective   = 0;
    tex->log2_width  = log2;
    tex->log2_height = log2;
    tex->levels      = log2 + 1;
    for (unsigned int l = 0; l < tex->levels; l++)
        tex->level_offset[l] = 2 * COMPILED_BUFFER + 64 * l;
    tex->mip_filter = GFX3D_MIP_LINEAR;
    tex->min_filter = GFX3D_FILTER_LINEAR;
    tex->lod_bias   = bias;
    fn              = gfx3d_jit_span(jit, &st);
    if (!fn)
        return -1;
    memset(&start, 0, sizeof(start));
    memset(&dx, 0, sizeof(dx));
    memset(&dy, 0, sizeof(dy));
    start.a = start.r = start.g = start.b = 255.0f;
    start.tex[0].s                        = 0.3f;
    start.tex[0].t                        = 0.6f;
    dx.tex[0].s                           = ds / (float) (1u << log2);
    memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
    gfx3d_shade_span(&compiled_mem, &st, 3, 0, 16, &start, &dx, &dy);
    memcpy(compiled_expected, compiled_vram, sizeof(compiled_vram));
    memcpy(compiled_vram, compiled_start, sizeof(compiled_vram));
    fn(&compiled_span, &st, 3, 0, 16, &start, &dx, &dy);
    return !memcmp(compiled_vram, compiled_expected, sizeof(compiled_vram));
}

/* A compiled row takes a footprint's level of detail as gfx3d_footprint_lod does at its edges: a mantissa exactly on
   any threshold reaches it, and the float below it does not, so each level of detail of k/256 minifies by its own
   fraction; and a subnormal footprint counts as the smallest normal float, which a bias of 70 lifts 7 levels up an
   11-level texture. */
static void
test_jit_footprint_edges(void)
{
    gfx3d_jit_t *jit     = gfx3d_jit_create(gfx3d_jit_host_compile);
    int          reached = 0;

    if (!gfx3d_jit_host_compile)
        return; /* no compiler on this host */
    CHECK(jit != NULL);
    if (!jit)
        return;
    compiled_init();
    for (unsigned int k = 1; k < 128; k++)
        for (uint32_t exponent = 127; exponent < 129; exponent++) {
            const uint32_t bits = (exponent << 23) | gfx3d_lod_thresholds[k];
            float          rho;
            float          ds;

            /* a ds whose square is the footprint, among the floats about its square root */
            memcpy(&rho, &bits, 4);
            ds = nextafterf(nextafterf(sqrtf(rho), 0.0f), 0.0f);
            for (int step = 0; (step < 5) && (ds * ds != rho); step++)
                ds = nextafterf(ds, 4.0f);
            if (ds * ds != rho)
                continue;
            reached++;
            CHECK(footprint_span_matches(jit, ds, 3, 0.0f) == 1);
            CHECK(footprint_span_matches(jit, nextafterf(ds, 0.0f), 3, 0.0f) == 1);
            break;
        }
    CHECK(reached > 96);                                        /* the thresholds a square reaches exactly, in [1, 2) or [2, 4) */
    CHECK(footprint_span_matches(jit, 1e-20f, 10, 70.0f) == 1); /* squared, subnormal */
    gfx3d_jit_close(jit);
}

/* The thresholds' buckets hold them: every mantissa reaches as many thresholds as the thresholds themselves say. */
static void
test_footprint_lod_buckets(void)
{
    int          wrong = 0;
    unsigned int k     = 0; /* the mantissas go up, and the thresholds they reach with them */

    for (uint32_t m = 0; m < 0x800000u; m++) {
        const uint32_t bits = 0x3f800000u | m;
        float          rho;

        while ((k < 127) && (m >= gfx3d_lod_thresholds[k + 1]))
            k++;
        memcpy(&rho, &bits, 4);
        wrong += gfx3d_footprint_lod(rho) * 256.0f != (float) k;
    }
    CHECK(wrong == 0);
}

/* The texture functions as the pipeline had them before the combiner, for the presets to match. */
static uint32_t
mul8(uint32_t a, uint32_t b)
{
    return (a * b + 127) / 255;
}

static uint32_t
function_alpha(gfx3d_tex_func_t fn, uint32_t ta, uint32_t da, int has_alpha)
{
    switch (fn) {
        case GFX3D_TEX_REPLACE:
            return ta;
        case GFX3D_TEX_DECAL:
        case GFX3D_TEX_DECAL_ALPHA:
            return da;
        case GFX3D_TEX_MODULATE:
            return has_alpha ? ta : da;
        default:
            return mul8(ta, da);
    }
}

static uint32_t
texture_function(gfx3d_tex_func_t fn, uint32_t tex, uint32_t diffuse, int has_alpha)
{
    const uint32_t ta  = tex >> 24;
    uint32_t       out = function_alpha(fn, ta, diffuse >> 24, has_alpha) << 24;

    for (unsigned int sh = 0; sh < 24; sh += 8) {
        const uint32_t tc = (tex >> sh) & 0xff;
        const uint32_t dc = (diffuse >> sh) & 0xff;
        uint32_t       c  = mul8(tc, dc);

        if ((fn == GFX3D_TEX_REPLACE) || (fn == GFX3D_TEX_DECAL))
            c = tc;
        else if (fn == GFX3D_TEX_DECAL_ALPHA)
            c = (dc * (255 - ta) + tc * ta + 127) / 255;
        else if (fn == GFX3D_TEX_ADD)
            c = (tc + dc > 255) ? 255 : (tc + dc);
        out |= c << sh;
    }
    return out;
}

/* The combiner a texture function stands for makes what the function did. */
static void
test_presets_match_texture_functions(void)
{
    gfx3d_state_t    st;
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;
    int              wrong = 0;

    memset(&in, 0, sizeof(in));
    for (int fn = GFX3D_TEX_REPLACE; fn <= GFX3D_TEX_ADD; fn++)
        for (int has_alpha = 0; has_alpha < 2; has_alpha++) {
            gfx3d_state_reset(&st);
            st.textures          = 1;
            st.texture_function  = (gfx3d_tex_func_t) fn;
            st.texture[0].format = has_alpha ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565;
            gfx3d_combiner_of(&st, &c);
            /* every texel channel against every iterated one, the alphas apart from them */
            for (uint32_t t = 0; t < 256; t++)
                for (uint32_t d = 0; d < 256; d++) {
                    const uint32_t ta = (t * 37 + d * 11) & 0xff;
                    const uint32_t da = (t * 13 + d * 29) & 0xff;

                    in.texel[0] = (ta << 24) | (t << 16) | ((255 - t) << 8) | (t ^ 0x5a);
                    in.iterated = (da << 24) | (d << 16) | (d << 8) | (255 - d);
                    wrong += gfx3d_combine_pixel(&c, 1, &in) != texture_function((gfx3d_tex_func_t) fn, in.texel[0], in.iterated, has_alpha);
                }
        }
    CHECK(wrong == 0);
}

/* The fog unit of the texture functions makes what their fog did: (colour * fog + fog colour * (255 - fog)) / 255,
   rounded. */
static void
test_fog_preset(void)
{
    gfx3d_state_t    st;
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;
    int              wrong = 0;

    gfx3d_state_reset(&st);
    st.fog = 1;
    gfx3d_combiner_of(&st, &c);
    memset(&in, 0, sizeof(in));
    for (uint32_t f = 0; f < 256; f++)
        for (uint32_t fc = 0; fc < 256; fc += 3)
            for (uint32_t cc = 0; cc < 256; cc++) {
                const uint32_t color = 0x5a000000 | (cc << 16) | ((255 - cc) << 8) | (cc ^ 0x5a);
                uint32_t       want  = color & 0xff000000;

                in.fog       = f;
                in.fog_color = (fc << 16) | ((fc ^ 0xa5) << 8) | (255 - fc);
                for (unsigned int sh = 0; sh < 24; sh += 8)
                    want |= ((((color >> sh) & 0xff) * f + ((in.fog_color >> sh) & 0xff) * (255 - f) + 127) / 255) << sh;
                wrong += gfx3d_fog_pixel(&c, &in, color) != want;
            }
    CHECK(wrong == 0);
}

/* The attributes' pad is unread: a triangle, a line and a wide line draw the same bytes whatever the vertices' pad
   holds, NaN too, in a draw that steps every float, its fog from W. */
static void
test_attr_pad_unread(void)
{
    static uint8_t first[sizeof(vram)];
    gfx3d_state_t  st;
    gfx3d_vertex_t v[3] = { vertex(0, 0, 0.5f, 0xff336699), vertex(20, 2, 0.5f, 0xff996633), vertex(3, 18, 0.5f, 0xff669933) };

    state_rgb565(&st);
    st.fog            = 1;
    st.fog_color      = 0x00ff00;
    st.fog_from_table = GFX3D_FOG_TABLE_W;
    for (int i = 0; i < 64; i++)
        st.fog_table[i] = (uint8_t) (i * 4);
    CHECK(gfx3d_attr_floats(&st) == GFX3D_ATTR_FLOATS);
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < 3; i++) {
            v[i].attr.w   = 0.25f * (float) (i + 1);
            v[i].attr.pad = pass ? NAN : 0.0f;
        }
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_draw_line(&mem, &st, &v[1], &v[2], 1, 0.5f);
        gfx3d_draw_wide_line(&mem, &st, &v[0], &v[2], 3.0f, 0.5f);
        if (!pass)
            memcpy(first, vram, sizeof(first));
    }
    CHECK(!memcmp(vram, first, sizeof(vram)));
}

/* A draw steps the attributes' first floats it reads, four at a time: the shared nine and a stage's coordinates each,
   so a draw of two stages or fewer steps no more than the span compiler's 16 floats, nor a bump map's slot past them;
   a third stage, or w for a W depth or W fog, steps them all. */
static void
test_attr_floats(void)
{
    gfx3d_state_t st;

    state_rgb565(&st);
    CHECK(gfx3d_attr_floats(&st) == 12);
    st.textures = 1;
    CHECK(gfx3d_attr_floats(&st) == 12);
    st.textures = 2;
    CHECK(gfx3d_attr_floats(&st) == 16);
    st.textures = 3;
    CHECK(gfx3d_attr_floats(&st) == GFX3D_ATTR_FLOATS);

    st.textures    = 1;
    st.bump.enable = 1;
    st.bump.coord  = 1;
    CHECK(gfx3d_attr_floats(&st) == 16);
    st.bump.coord = 2;
    CHECK(gfx3d_attr_floats(&st) == GFX3D_ATTR_FLOATS);

    state_rgb565(&st);
    st.depth_source = GFX3D_DEPTH_W_FLOAT16;
    CHECK(gfx3d_attr_floats(&st) == GFX3D_ATTR_FLOATS);
    state_rgb565(&st);
    st.fog_from_table = GFX3D_FOG_TABLE_W;
    CHECK(gfx3d_attr_floats(&st) == GFX3D_ATTR_FLOATS);
}

/* Three texture stages, as the Radeon R100's units: stage 2 samples its own texture at its own coordinates, here s
   down and t across, and each stage adds its texel to the next's output, so a pixel holds stage 0's blue and stage 2's
   map transposed, with and without perspective. The span compiler leaves the draw to the interpreter but compiles it
   with two stages; its footprint holds the third texture and its coverage the third texel. */
static void
test_three_textures(void)
{
    const uint32_t tex[3] = { 2048, 2048 + 64, 2048 + 128 };
    gfx3d_state_t  st;
    gfx3d_vertex_t v[4];

    for (int perspective = 0; perspective < 2; perspective++) {
        int wrong = 0;

        memset(vram, 0, sizeof(vram));
        bump_maps(tex[2], tex[1], 0, 0, 0, 0); /* the map on texture 2, texture 1 black */
        for (int i = 0; i < 16; i++) {
            vram[tex[0] + i * 2]     = 0x1f; /* blue */
            vram[tex[0] + i * 2 + 1] = 0x00;
        }
        state_rgb565(&st);
        st.clip_bottom = 16;
        st.textures    = 3;
        st.perspective = perspective;
        for (int i = 0; i < 3; i++)
            small_texture(&st.texture[i], tex[i]);
        st.combine                 = 1;
        st.combiner.stage[2].rgb.d = operand_of(GFX3D_SOURCE_TEXEL);
        for (int i = 0; i < 2; i++) {
            st.combiner.stage[i].rgb   = pass_of(GFX3D_SOURCE_NEXT_STAGE);
            st.combiner.stage[i].rgb.d = operand_of(GFX3D_SOURCE_TEXEL);
        }
        st.combiner.color.rgb = pass_of(GFX3D_SOURCE_TEXTURE);
        for (int i = 0; i < 3; i++)
            st.combiner.stage[i].alpha = st.combiner.stage[i].rgb;
        st.combiner.color.alpha = st.combiner.color.rgb;
        for (int i = 0; i < 4; i++) {
            v[i]               = vertex((float) ((i & 1) * 16), (float) ((i >> 1) * 16), 0.0f, 0xffffffff);
            v[i].attr.tex[0].s = (float) (i & 1);
            v[i].attr.tex[0].t = (float) (i >> 1);
            v[i].attr.tex[1]   = v[i].attr.tex[0];
            v[i].attr.tex[2].s = (float) (i >> 1);
            v[i].attr.tex[2].t = (float) (i & 1);
            v[i].attr.tex[2].w = 1.0f;
        }
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_draw_triangle(&mem, &st, &v[1], &v[3], &v[2], 0.5f);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                wrong += pixel(x, y) != (env_texel(y >> 2, x >> 2) | 0x1f);
        CHECK(!wrong);
    }

    {
        gfx3d_extent_t writes[2];
        gfx3d_extent_t reads[GFX3D_DRAW_READS];
        unsigned int   nreads = 0;
        int            held   = 0;

        gfx3d_draw_footprint(&st, sizeof(vram), 0, 0, 15, 15, writes, reads, &nreads);
        for (unsigned int i = 0; i < nreads; i++)
            held |= (reads[i].offset <= tex[2]) && ((reads[i].offset + reads[i].size) >= (tex[2] + 32));
        CHECK(held);
        CHECK(gfx3d_coverage_of(&st, 1).bytes == 2 + 3 * 2); /* colour and three texels */
    }
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.textures = 2;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* A cube map at CUBE, its faces CUBE_FACE bytes apart, each 4x4 with three levels: face f's texel (x, y) of level l
   holds red f + 1, green l and blue 4y + x, so a pixel names the face, level and texel sampled. */
#define CUBE      2048
#define CUBE_FACE 64

static uint16_t
cube_texel(unsigned int f, unsigned int l, unsigned int x, unsigned int y)
{
    return (uint16_t) (((f + 1) << 11) | (l << 5) | (4 * y + x));
}

/* A direction along each face, its face, and the scales each is drawn at: each samples its face's texel (1, 3). */
static const struct {
    float        d[3];
    unsigned int face;
} cube_faces[] = {
    { { 1.0f, -0.75f, 0.25f },   0 }, /* +X: s -z, t -y */
    { { -1.0f, -0.75f, -0.25f }, 1 }, /* -X: s z, t -y */
    { { -0.25f, 1.0f, 0.75f },   2 }, /* +Y: s x, t z */
    { { -0.25f, -1.0f, -0.75f }, 3 }, /* -Y: s x, t -z */
    { { -0.25f, -0.75f, 1.0f },  4 }, /* +Z: s x, t -y */
    { { 0.25f, -0.75f, -1.0f },  5 }, /* -Z: s -x, t -y */
};
static const float cube_scales[] = { 1.0f, 3.0f, 0.5f };

#define CUBE_SCALES     (sizeof(cube_scales) / sizeof(cube_scales[0]))
#define CUBE_DIRECTIONS (sizeof(cube_faces) / sizeof(cube_faces[0]) * CUBE_SCALES)

/* Direction k of CUBE_DIRECTIONS, into d: face k / CUBE_SCALES's at scale k % CUBE_SCALES. */
static void
cube_direction(size_t k, float d[3])
{
    for (int i = 0; i < 3; i++)
        d[i] = cube_faces[k / CUBE_SCALES].d[i] * cube_scales[k % CUBE_SCALES];
}

static void
cube_map(gfx3d_texture_t *tex, gfx3d_layout_t layout)
{
    static const uint32_t level_offset[3] = { 0, 32, 40 };

    gfx3d_texture_reset(tex);
    tex->log2_width  = 2;
    tex->log2_height = 2;
    tex->levels      = 3;
    tex->layout      = layout;
    tex->wrap_s      = GFX3D_WRAP_CLAMP;
    tex->wrap_t      = GFX3D_WRAP_CLAMP;
    tex->cube        = 1;
    for (unsigned int l = 0; l < 3; l++)
        tex->level_offset[l] = CUBE + level_offset[l];
    for (unsigned int f = 0; f < GFX3D_CUBE_FACES; f++) {
        tex->face_offset[f] = f * CUBE_FACE;
        for (unsigned int l = 0; l < 3; l++)
            for (unsigned int y = 0; y < (4u >> l); y++)
                for (unsigned int x = 0; x < (4u >> l); x++) {
                    const uint32_t i = (layout == GFX3D_LAYOUT_ROWS) ? (y * (4u >> l) + x) : gfx3d_morton_index(layout, x, y, 2 - l, 2 - l);

                    gfx3d_store_le(vram + tex->level_offset[l] + tex->face_offset[f] + 2 * i, 2, cube_texel(f, l, x, y));
                }
    }
}

/* Draws, under st, a 4x4 square at the top left and a line along row 8 whose ends all look along d; returns the
   square's pixel, the line's in *line. */
static uint16_t
cube_drawn(const gfx3d_state_t *st, const float d[3], uint16_t *line)
{
    gfx3d_vertex_t v[4];

    memset(vram, 0, PITCH * HEIGHT);
    for (int i = 0; i < 4; i++) {
        v[i]               = vertex((float) ((i & 1) * 4), (float) ((i >> 1) * 4), 0.0f, 0xffffffff);
        v[i].attr.tex[0].s = d[0];
        v[i].attr.tex[0].t = d[1];
        v[i].attr.tex[0].w = d[2];
    }
    gfx3d_draw_triangle(&mem, st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_draw_triangle(&mem, st, &v[1], &v[3], &v[2], 0.5f);
    v[0].y = 8.5f;
    v[1].y = 8.5f;
    gfx3d_draw_line(&mem, st, &v[0], &v[1], 1, 0.5f);
    *line = pixel(2, 8);
    return pixel(1, 1);
}

/* What stage 0 of st samples at the direction d, its derivatives along x and y ddx and ddy. */
static gfx3d_inputs_t
cube_sampled(const gfx3d_state_t *st, const float d[3], const float ddx[3], const float ddy[3])
{
    gfx3d_attr_t   a[3];
    gfx3d_inputs_t in;
    const float   *from[3] = { d, ddx, ddy };

    memset(a, 0, sizeof(a));
    memset(&in, 0, sizeof(in));
    for (int k = 0; k < 3; k++) {
        a[k].tex[0].s = from[k][0];
        a[k].tex[0].t = from[k][1];
        a[k].tex[0].w = from[k][2];
    }
    CHECK(gfx3d_sample_stage(&mem, st, 0, &a[0], &a[1], &a[2], &in));
    return in;
}

/* The level stage 0 of st samples at d, ddx and ddy, a whole level. */
static unsigned int
cube_level(const gfx3d_state_t *st, const float d[3], const float ddx[3], const float ddy[3])
{
    const gfx3d_inputs_t in = cube_sampled(st, d, ddx, ddy);

    CHECK(in.fraction[0] == 0);
    return in.level[0];
}

/* A cube map samples the face its direction (s, t, w) looks along most, x before y before z on a tie, at OpenGL's face
   coordinates, at any scale, the same with perspective (never divided by w nor taken times it), in a triangle and a
   line, in rows or in a Morton order; a direction of no length, infinite or not a number samples face 0's centre. A
   direction is interpolated across the screen as given, from face to face. The level of detail is that of the face
   coordinates' derivatives, by the quotient rule, or fixed_lod. A level's bytes span its six faces', which a draw's
   footprint holds; neither the span compiler nor a bump takes a cube map, nor a bump a cube map's coordinates. */
static void
test_cube_map(void)
{
    static const struct {
        float        d[3];
        unsigned int face;
    } ties[] = {
        { { 1.0f, 1.0f, 0.5f },   0 },
        { { 1.0f, 1.0f, 1.0f },   0 },
        { { -1.0f, 1.0f, 1.0f },  1 },
        { { 0.5f, 1.0f, 1.0f },   2 },
        { { 0.25f, -1.0f, 1.0f }, 3 },
    };
    static const float none[][3] = {
        { 0.0f, 0.0f, 0.0f },
        { NAN,  0.0f, 1.0f },
        { 0.0f, 1.0f, NAN  },
    };
    static const float infinite[3] = { 0.0f, INFINITY, 0.0f }; /* which no plane carries to a pixel */
    static const float still[3]    = { 0.0f, 0.0f, 0.0f };
    /* a row from (-0.875, -0.375, -0.375) to (0.1875, 0.125, 0.375), through -X and +Z: column, face, texel */
    static const struct {
        int          x;
        unsigned int face, s, t;
    } row[] = {
        { 0,  1, 1, 2 },
        { 10, 1, 3, 2 },
        { 11, 4, 0, 2 },
        { 12, 4, 1, 1 },
        { 15, 4, 2, 1 }
    };
    static const struct {
        float        d[3], ddx[3], ddy[3];
        unsigned int level;
    } lods[] = {
        { { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f },  { 0 },                1 }, /* +Z's s, two texels a pixel */
        { { 0.0f, 0.0f, 1.0f }, { 0 },                 { 0.0f, 1.0f, 0.0f }, 1 }, /* its t along y */
        { { 0.5f, 0.0f, 1.0f }, { 0.0f, 0.0f, -2.0f }, { 0 },                1 }, /* ma alone */
        { { 0.5f, 0.0f, 1.0f }, { 1.0f, 0.0f, 2.0f },  { 0 },                0 }, /* along the direction */
        { { 0.0f, 0.0f, 2.0f }, { 2.0f, 0.0f, 0.0f },  { 0 },                1 }, /* over ma squared */
        { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f },  { 0 },                1 }, /* +X's s is -z */
        { { 1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f },  { 0 },                0 }, /* not x */
    };
    gfx3d_state_t st;
    uint16_t      line;
    int           wrong = 0;

    state_rgb565(&st);
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    for (int layout = 0; layout < 2; layout++)
        for (int perspective = 0; perspective < 2; perspective++) {
            memset(vram, 0, sizeof(vram));
            cube_map(&st.texture[0], layout ? GFX3D_LAYOUT_MORTON : GFX3D_LAYOUT_ROWS);
            st.perspective = perspective;
            for (size_t k = 0; k < CUBE_DIRECTIONS; k++) {
                float d[3];

                cube_direction(k, d);
                wrong += cube_drawn(&st, d, &line) != cube_texel(cube_faces[k / CUBE_SCALES].face, 0, 1, 3);
                wrong += line != cube_texel(cube_faces[k / CUBE_SCALES].face, 0, 1, 3);
            }
            for (size_t k = 0; k < sizeof(ties) / sizeof(ties[0]); k++)
                wrong += (cube_drawn(&st, ties[k].d, &line) >> 11) != (ties[k].face + 1);
            for (size_t k = 0; k < sizeof(none) / sizeof(none[0]); k++)
                wrong += cube_drawn(&st, none[k], &line) != cube_texel(0, 0, 2, 2);
        }
    CHECK(!wrong);
    CHECK(cube_sampled(&st, infinite, still, still).texel[0] == gfx3d_unpack_color(GFX3D_FMT_RGB565, cube_texel(0, 0, 2, 2), NULL));

    for (int perspective = 0; perspective < 2; perspective++) {
        gfx3d_vertex_t v[4];

        memset(vram, 0, PITCH * HEIGHT);
        st.perspective = perspective;
        for (int i = 0; i < 4; i++) {
            v[i]               = vertex((float) ((i & 1) * 16), (float) (16 + (i >> 1) * 16), 0.0f, 0xffffffff);
            v[i].attr.tex[0].s = (i & 1) ? 0.1875f : -0.875f;
            v[i].attr.tex[0].t = (i & 1) ? 0.125f : -0.375f;
            v[i].attr.tex[0].w = (i & 1) ? 0.375f : -0.375f;
        }
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_draw_triangle(&mem, &st, &v[1], &v[3], &v[2], 0.5f);
        for (size_t k = 0; k < sizeof(row) / sizeof(row[0]); k++)
            CHECK(pixel(row[k].x, 20) == cube_texel(row[k].face, 0, row[k].s, row[k].t));
    }

    st.texture[0].mip_filter = GFX3D_MIP_LINEAR;
    for (size_t k = 0; k < sizeof(lods) / sizeof(lods[0]); k++)
        CHECK(cube_level(&st, lods[k].d, lods[k].ddx, lods[k].ddy) == lods[k].level);
    st.texture[0].fixed_lod = 1;
    st.texture[0].lod       = 2.0f;
    CHECK(cube_level(&st, lods[0].d, lods[0].ddx, lods[0].ddy) == 2);
    st.texture[0].fixed_lod = 0;

    {
        gfx3d_texture_t *tex = &st.texture[0];
        gfx3d_extent_t   writes[2];
        gfx3d_extent_t   reads[GFX3D_DRAW_READS];
        unsigned int     nreads = 0;
        int              held   = 0;
        uint64_t         begin;
        uint64_t         end;

        gfx3d_level_bytes(tex, 1, &begin, &end);
        CHECK((begin == (CUBE + 32)) && (end == (CUBE + 32 + 5 * CUBE_FACE + 8)));
        gfx3d_draw_footprint(&st, sizeof(vram), 0, 0, 15, 15, writes, reads, &nreads);
        for (unsigned int i = 0; i < nreads; i++)
            held |= (reads[i].offset <= CUBE) && ((reads[i].offset + reads[i].size) >= (CUBE + 5 * CUBE_FACE + 32));
        CHECK(held);
        /* the faces below the first, as the Radeon R100 keeps them */
        tex->level_offset[0] = CUBE + 5 * CUBE_FACE;
        for (unsigned int f = 0; f < GFX3D_CUBE_FACES; f++)
            tex->face_offset[f] = 0u - f * CUBE_FACE;
        gfx3d_level_bytes(tex, 0, &begin, &end);
        CHECK((begin == CUBE) && (end == (CUBE + 5 * CUBE_FACE + 32)));
    }

    cube_map(&st.texture[0], GFX3D_LAYOUT_ROWS);
    st.bump.enable = 1;
    st.bump.target = 0;
    st.bump.coord  = 1;
    small_texture(&st.bump.map, 0);
    st.bump.map.format = GFX3D_FMT_DUDV88;
    CHECK(!gfx3d_bumps(&st));
    st.bump.map.cube   = 1;
    st.texture[0].cube = 0;
    CHECK(!gfx3d_bumps(&st));
    st.bump.map.cube = 0;
    CHECK(gfx3d_bumps(&st));
    st.textures        = 2; /* onto stage 1 from stage 0's slot, a cube map's */
    st.texture[0].cube = 1;
    small_texture(&st.texture[1], 0);
    st.bump.target = 1;
    st.bump.coord  = 0;
    CHECK(!gfx3d_bumps(&st));
    st.bump.coord = 1;
    CHECK(gfx3d_bumps(&st));
    st.textures    = 1;
    st.bump.enable = 0;
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    {
        gfx3d_jit_layout_t layout;

        CHECK(!gfx3d_jit_covered(&st, &layout));
        st.texture[0].cube = 0;
        CHECK(gfx3d_jit_covered(&st, &layout));
    }
#endif
}

/* Face f's texel (x, y) of test_cube_face_sizes: red f + 1, green y, blue x. */
static uint16_t
sized_face_texel(unsigned int f, unsigned int x, unsigned int y)
{
    return (uint16_t) (((f + 1) << 11) | (y << 5) | x);
}

/* The direction that looks at face coordinates (s, t) of +X (f 0) or +Z (f 4). */
static void
sized_face_direction(unsigned int f, float s, float t, float d[3])
{
    d[0] = f ? (2.0f * s - 1.0f) : 1.0f;
    d[1] = 1.0f - 2.0f * t;
    d[2] = f ? 1.0f : (1.0f - 2.0f * s);
}

/* A cube map whose faces have sizes of their own (face_sizes): a 4x4 +X face among 8x8 faces samples its halves at
   its size, its rows 4 texels apart whatever level_pitch says, and +Z at 8x8; a footprint of 1.5 texels of an 8x8
   face magnifies the 4x4 face, its level of detail its own; of two levels it samples the first, and its bytes end at
   the 4x4 face's last, placed after the others. */
static void
test_cube_face_sizes(void)
{
    static const float still[3] = { 0.0f, 0.0f, 0.0f };
    gfx3d_state_t      st;
    gfx3d_texture_t   *tex = &st.texture[0];
    uint16_t           line;
    uint64_t           begin;
    uint64_t           end;
    float              d[3];
    int                wrong = 0;

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    gfx3d_texture_reset(tex);
    tex->log2_width      = 3;
    tex->log2_height     = 3;
    tex->level_pitch[0]  = 8;
    tex->wrap_s          = GFX3D_WRAP_CLAMP;
    tex->wrap_t          = GFX3D_WRAP_CLAMP;
    tex->cube            = 1;
    tex->face_sizes      = 1;
    tex->level_offset[0] = CUBE;
    for (unsigned int f = 0; f < GFX3D_CUBE_FACES; f++) {
        const unsigned int log2 = f ? 3 : 2;

        tex->face_offset[f]      = f ? ((f - 1) * 128) : (5 * 128); /* +X last */
        tex->face_log2_width[f]  = log2;
        tex->face_log2_height[f] = log2;
        for (unsigned int y = 0; y < (1u << log2); y++)
            for (unsigned int x = 0; x < (1u << log2); x++)
                gfx3d_store_le(vram + CUBE + tex->face_offset[f] + 2 * ((y << log2) + x), 2, sized_face_texel(f, x, y));
    }

    for (unsigned int v = 0; v < 4; v++)
        for (unsigned int u = 0; u < 4; u++) {
            sized_face_direction(0, (u + 0.5f) / 4.0f, (v + 0.5f) / 4.0f, d);
            wrong += cube_drawn(&st, d, &line) != sized_face_texel(0, u, v);
        }
    for (unsigned int k = 0; k < 8; k++) {
        sized_face_direction(4, (k + 0.5f) / 8.0f, (7 - k + 0.5f) / 8.0f, d);
        wrong += cube_drawn(&st, d, &line) != sized_face_texel(4, k, 7 - k);
    }
    CHECK(!wrong);

    /* s 0.5 between texels 1 and 2 of the 4x4 face, 3/16 of it a pixel: 0.75 texels, magnified by the nearest filter */
    {
        const float ddx[3] = { 0.0f, 0.0f, -0.375f };

        tex->min_filter = GFX3D_FILTER_LINEAR;
        sized_face_direction(0, 0.5f, 0.375f, d);
        CHECK(cube_sampled(&st, d, ddx, still).texel[0] == gfx3d_unpack_color(GFX3D_FMT_RGB565, sized_face_texel(0, 2, 1), NULL));
        tex->min_filter = GFX3D_FILTER_NEAREST;
    }

    /* one level */
    tex->levels          = 2;
    tex->level_offset[1] = CUBE + 1024; /* zeros */
    tex->mip_filter      = GFX3D_MIP_NEAREST;
    tex->fixed_lod       = 1;
    tex->lod             = 1.0f;
    sized_face_direction(4, 0.6875f, 0.1875f, d);
    CHECK(cube_drawn(&st, d, &line) == sized_face_texel(4, 5, 1));
    CHECK(gfx3d_last_level(tex) == 0);
    gfx3d_level_bytes(tex, 0, &begin, &end);
    CHECK((begin == CUBE) && (end == (CUBE + 5 * 128 + 32)));

    /* 0: faces of the map's size */
    tex->face_sizes = 0;
    CHECK(gfx3d_last_level(tex) == 1);
    gfx3d_level_bytes(tex, 0, &begin, &end);
    CHECK((begin == CUBE) && (end == (CUBE + 6 * 128)));
}

/* Whether stage 0 of st samples each texel of the 4x4 +X face of test_cube_face_order as sized_face_texel has it. */
static int
order_face_right(const gfx3d_state_t *st)
{
    uint16_t line;
    float    d[3];
    int      wrong = 0;

    for (unsigned int v = 0; v < 4; v++)
        for (unsigned int u = 0; u < 4; u++) {
            sized_face_direction(0, (u + 0.5f) / 4.0f, (v + 0.5f) / 4.0f, d);
            wrong += cube_drawn(st, d, &line) != sized_face_texel(0, u, v);
        }
    return !wrong;
}

/* A cube map face of a size of its own in an order of its own (face_order): a 4x4 +X face in rows 16 texels apart,
   through the order v[y] = 16y, samples its texels, its tiles and the texture's order not read, and spans its 64
   places' bytes; without the order it reads packed rows, as face_sizes alone does; in 2x2-texel tiles it reads right
   through their order; without face_sizes the order is not read, every face of the map's size alike. */
static void
test_cube_face_order(void)
{
    static const uint32_t            col[4]    = { 0, 1, 2, 3 };
    static const uint32_t            row16[4]  = { 0, 16, 32, 48 };
    static const uint32_t            tile_u[4] = { 0, 1, 4, 5 };  /* (x >> 1) * 4 + (x & 1) */
    static const uint32_t            tile_v[4] = { 0, 2, 8, 10 }; /* (y >> 1) * 8 + (y & 1) * 2 */
    static const gfx3d_texel_order_t padded    = { col, row16, 64 };
    static const gfx3d_texel_order_t tiled     = { tile_u, tile_v, 16 };
    static const uint32_t            face_at   = 5 * 128; /* +X last */
    gfx3d_state_t                    st;
    gfx3d_texture_t                 *tex = &st.texture[0];
    uint16_t                         line;
    uint64_t                         begin;
    uint64_t                         end;
    float                            d[3];
    int                              wrong = 0;

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    gfx3d_texture_reset(tex);
    tex->log2_width      = 3;
    tex->log2_height     = 3;
    tex->wrap_s          = GFX3D_WRAP_CLAMP;
    tex->wrap_t          = GFX3D_WRAP_CLAMP;
    tex->cube            = 1;
    tex->face_sizes      = 1;
    tex->level_offset[0] = CUBE;
    for (unsigned int f = 0; f < GFX3D_CUBE_FACES; f++) {
        tex->face_offset[f]      = f ? ((f - 1) * 128) : face_at;
        tex->face_log2_width[f]  = f ? 3 : 2;
        tex->face_log2_height[f] = f ? 3 : 2;
        for (unsigned int i = 0; f && (i < 64); i++)
            gfx3d_store_le(vram + CUBE + tex->face_offset[f] + 2 * i, 2, sized_face_texel(f, i & 7, i >> 3));
    }
    for (unsigned int i = 0; i < 64; i++) /* +X's rows 16 texels apart, its padding red 31 */
        gfx3d_store_le(vram + CUBE + face_at + 2 * i, 2,
                       ((i & 15) < 4) ? sized_face_texel(0, i & 15, i >> 4) : (uint16_t) (0xf800 | (i << 5)));

    tex->face_order[0] = &padded;
    CHECK(order_face_right(&st));
    for (unsigned int k = 0; k < 8; k++) { /* +Z's rows its own width apart */
        sized_face_direction(4, (k + 0.5f) / 8.0f, (7 - k + 0.5f) / 8.0f, d);
        wrong += cube_drawn(&st, d, &line) != sized_face_texel(4, k, 7 - k);
    }
    CHECK(!wrong);
    gfx3d_level_bytes(tex, 0, &begin, &end);
    CHECK((begin == CUBE) && (end == (CUBE + face_at + 2 * 64)));

    /* the texture's tiles and order are not the face's */
    tex->tiled_levels     = 1;
    tex->log2_tile_width  = 2;
    tex->log2_tile_height = 1;
    tex->order            = &tiled;
    CHECK(order_face_right(&st));
    tex->tiled_levels = 0;
    tex->order        = NULL;

    /* NULL: packed rows, texel (u, v) the 4v + u th */
    tex->face_order[0] = NULL;
    for (unsigned int v = 0; v < 4; v++)
        for (unsigned int u = 0; u < 4; u++) {
            sized_face_direction(0, (u + 0.5f) / 4.0f, (v + 0.5f) / 4.0f, d);
            wrong += cube_drawn(&st, d, &line) != gfx3d_load_le(vram + CUBE + face_at + 2 * (4 * v + u), 2);
        }
    CHECK(!wrong);
    gfx3d_level_bytes(tex, 0, &begin, &end);
    CHECK((begin == CUBE) && (end == (CUBE + face_at + 2 * 16)));

    /* 2x2-texel tiles */
    for (unsigned int y = 0; y < 4; y++)
        for (unsigned int x = 0; x < 4; x++)
            gfx3d_store_le(vram + CUBE + face_at + 2 * (tile_u[x] ^ tile_v[y]), 2, sized_face_texel(0, x, y));
    tex->face_order[0] = &tiled;
    CHECK(order_face_right(&st));

    /* without face_sizes: every face of the map's size alike, as without the orders */
    cube_map(tex, GFX3D_LAYOUT_ROWS);
    for (unsigned int f = 0; f < GFX3D_CUBE_FACES; f++)
        tex->face_order[f] = &padded;
    for (size_t k = 0; k < CUBE_DIRECTIONS; k++) {
        cube_direction(k, d);
        wrong += cube_drawn(&st, d, &line) != cube_texel(cube_faces[k / CUBE_SCALES].face, 0, 1, 3);
    }
    CHECK(!wrong);
    gfx3d_level_bytes(tex, 0, &begin, &end);
    CHECK((begin == CUBE) && (end == (CUBE + 5 * CUBE_FACE + 32)));
}

/* A cube stage beside a 2D stage with perspective, either first, as a 2D base and a cube environment map: the cube's
   direction is taken as given, the 2D stage's s and t over its own w, and the texels add, the cube's in red and blue,
   the 2D texture's (texel n green n + 1) in green. */
static void
test_cube_map_beside_texture(void)
{
    const uint32_t flat_map = CUBE + GFX3D_CUBE_FACES * CUBE_FACE;
    const uint16_t flat_at  = (4 * 3 + 1 + 1) << 5; /* texel (1, 3)'s */
    gfx3d_state_t  st;
    gfx3d_vertex_t v[4];

    for (unsigned int cube = 0; cube < 2; cube++) {
        const unsigned int flat  = 1 - cube;
        int                wrong = 0;

        memset(vram, 0, sizeof(vram));
        state_rgb565(&st);
        st.textures    = 2;
        st.perspective = 1;
        cube_map(&st.texture[cube], GFX3D_LAYOUT_ROWS);
        small_texture(&st.texture[flat], flat_map);
        for (unsigned int i = 0; i < 16; i++)
            gfx3d_store_le(vram + flat_map + 2 * i, 2, (i + 1) << 5);
        st.combine                 = 1;
        st.combiner.stage[1].rgb.d = operand_of(GFX3D_SOURCE_TEXEL);
        st.combiner.stage[0].rgb   = pass_of(GFX3D_SOURCE_NEXT_STAGE);
        st.combiner.stage[0].rgb.d = operand_of(GFX3D_SOURCE_TEXEL);
        st.combiner.color.rgb      = pass_of(GFX3D_SOURCE_TEXTURE);
        for (int i = 0; i < 2; i++)
            st.combiner.stage[i].alpha = st.combiner.stage[i].rgb;
        st.combiner.color.alpha = st.combiner.color.rgb;
        for (size_t k = 0; k < CUBE_DIRECTIONS; k++) {
            float d[3];

            cube_direction(k, d);
            memset(vram, 0, PITCH * HEIGHT);
            for (int i = 0; i < 4; i++) {
                v[i]                = vertex((float) ((i & 1) * 4), (float) ((i >> 1) * 4), 0.0f, 0xffffffff);
                v[i].attr.tex[cube] = (gfx3d_coord_t) { d[0], d[1], d[2] };
                v[i].attr.tex[flat] = (gfx3d_coord_t) { 0.375f, 0.875f, 0.5f }; /* texel (1, 3) */
            }
            gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
            gfx3d_draw_triangle(&mem, &st, &v[1], &v[3], &v[2], 0.5f);
            wrong += pixel(1, 1) != (cube_texel(cube_faces[k / CUBE_SCALES].face, 0, 1, 3) | flat_at);
        }
        CHECK(!wrong);
    }
}

/* A batch keeps each draw's own state: four squares, two by two, through four threads, each state differing from the
   one before in a texture (green, then red), past the textures (the diffuse colour for the texel: white) or before
   them (a clip through the fourth square), each draw as its state says. */
static void
test_batch_keeps_each_state(void)
{
    const uint32_t    tex[2]   = { 2048, 2048 + 64 };
    const uint16_t    want[4]  = { 0x07e0, 0xf800, 0xffff, 0xffff };
    gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t     st[4];
    int               wrong = 0;

    if (!renderer)
        return;
    gfx3d_renderer_set_threads(renderer, 4);
    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 16; i++) {
        vram[tex[0] + i * 2]     = 0xe0; /* green, 07E0h */
        vram[tex[0] + i * 2 + 1] = 0x07;
        vram[tex[1] + i * 2]     = 0x00; /* red, F800h */
        vram[tex[1] + i * 2 + 1] = 0xf8;
    }
    state_rgb565(&st[0]);
    st[0].textures         = 1;
    st[0].texture_function = GFX3D_TEX_REPLACE;
    small_texture(&st[0].texture[0], tex[0]);
    st[1]                            = st[0];
    st[1].texture[0].level_offset[0] = tex[1];
    st[2]                            = st[1];
    st[2].diffuse_texel              = 1;
    st[3]                            = st[2];
    st[3].clip_right                 = 24;
    for (int k = 0; k < 4; k++) {
        gfx3d_vertex_t v[4];

        for (int i = 0; i < 4; i++) {
            v[i] = vertex((float) ((k & 1) * 16 + (i & 1) * 16), (float) ((k >> 1) * 16 + (i >> 1) * 16), 0.0f, 0xffffffff);
            v[i].attr.tex[0].s = (float) (i & 1);
            v[i].attr.tex[0].t = (float) (i >> 1);
        }
        gfx3d_draw(renderer, &st[k], &v[0], &v[1], &v[2], 0.5f);
        gfx3d_draw(renderer, &st[k], &v[1], &v[3], &v[2], 0.5f);
    }
    gfx3d_synchronize(renderer);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            const int k = (x >> 4) + 2 * (y >> 4);

            wrong += pixel(x, y) != (((k == 3) && (x >= 24)) ? 0 : want[k]);
        }
    CHECK(!wrong);
    gfx3d_renderer_close(renderer);
}

/* Voodoo-style units: the shifting product of a negative difference, an inverted output, a factor that flips at odd
   levels, and stage 1's output feeding stage 0. */
static void
test_combine_units(void)
{
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;

    memset(&c, 0, sizeof(c));
    memset(&in, 0, sizeof(in));
    c.product = GFX3D_PRODUCT_SHIFT;
    /* stage 1 passes its texel on: 0 * 0 + texel */
    c.stage[1].rgb.d = operand_of(GFX3D_SOURCE_TEXEL);
    c.stage[1].alpha = c.stage[1].rgb;
    /* stage 0 blends towards it by the level of detail fraction, the other way at odd levels */
    c.stage[0].rgb.a = operand_of(GFX3D_SOURCE_NEXT_STAGE);
    c.stage[0].rgb.b = operand_of(GFX3D_SOURCE_TEXEL);
    c.stage[0].rgb.c = operand_of(GFX3D_SOURCE_LOD_FRACTION);
    c.stage[0].rgb.d = operand_of(GFX3D_SOURCE_TEXEL);
    c.stage[0].alpha = c.stage[0].rgb;
    c.stage[0].flip  = GFX3D_FLIP_ODD;
    /* the colour unit passes the texture on, its alpha inverted */
    c.color.rgb.a        = operand_of(GFX3D_SOURCE_TEXTURE);
    c.color.rgb.c        = one();
    c.color.alpha        = c.color.rgb;
    c.color.alpha.invert = 1;

    in.texel[1]    = 0x40102030;
    in.texel[0]    = 0xc0f0e0d0;
    in.fraction[0] = 0x40;
    /* (16 - 240) * 65 >> 8 = -57 (floor), + 240 = 183 */
    CHECK(((gfx3d_combine_pixel(&c, 2, &in) >> 16) & 0xff) == 183);
    /* alpha: (64 - 192) * 65 >> 8 = -33, + 192 = 159, inverted 96 */
    CHECK((gfx3d_combine_pixel(&c, 2, &in) >> 24) == 96);
    /* at an odd level the factor is 255 - 64: (16 - 240) * 192 >> 8 = -168, + 240 = 72 */
    in.level[0] = 1;
    CHECK(((gfx3d_combine_pixel(&c, 2, &in) >> 16) & 0xff) == 72);

    /* the colour weighs by colour 0's alpha on every channel: 0x80 * 0x41 >> 8 */
    memset(&c, 0, sizeof(c));
    c.product           = GFX3D_PRODUCT_SHIFT;
    c.color0            = 0x40000000;
    c.color.rgb.a       = operand_of(GFX3D_SOURCE_ITERATED);
    c.color.rgb.c       = operand_of(GFX3D_SOURCE_COLOR0);
    c.color.rgb.c.alpha = 1;
    in.iterated         = 0xff808080;
    CHECK(((gfx3d_combine_pixel(&c, 0, &in) >> 16) & 0xff) == 0x20);
}

/* A 3dfx TMU's detail factor: from the detail level of detail down to the stage's before its bias and bounds, in
   256ths rounded down, shifted by the scale and held to the max; 0 from the detail level of detail on and at a NaN.
   Each stage reads its own. */
static void
test_detail_factor(void)
{
    static const struct {
        int32_t      lod;
        unsigned int scale;
        uint8_t      max;
        float        at;
        uint32_t     factor;
    } cases[] = {
        { 0x400,  7, 0xff, 3.5f,          64   }, /* (0x400 - 0x380) << 7 >> 8 */
        { 0x400,  6, 0xff, 3.0f,          64   }, /* (0x400 - 0x300) << 6 >> 8 */
        { 0x401,  7, 0xff, 2.998046875f,  129  }, /* 0x2ff and a half, rounded down: 0x102 << 7 >> 8 */
        { 0x101,  7, 0xff, -0.001953125f, 129  }, /* a half below 0, rounded down to -1 */
        { 0x400,  7, 0xff, 4.0f,          0    }, /* at the detail level of detail */
        { 0x200,  2, 0xff, 4.0f,          0    }, /* beyond it */
        { -0x200, 0, 0xff, -2.5f,         0    }, /* below the first level, beyond it */
        { 0x100,  6, 0xff, -2.0f,         192  }, /* below the first level: (0x100 + 0x200) << 6 >> 8 */
        { 0x800,  7, 0x90, 0.0f,          0x90 }, /* held to the max */
        { 0x100,  7, 0xff, -INFINITY,     0xff }, /* no footprint */
        { 0x100,  7, 0xff, NAN,           0    },
    };
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;
    int              wrong = 0;

    memset(&c, 0, sizeof(c));
    memset(&in, 0, sizeof(in));
    c.product        = GFX3D_PRODUCT_SHIFT;
    c.stage[0].rgb.d = operand_of(GFX3D_SOURCE_DETAIL); /* 0 * 0 + detail */
    c.stage[0].alpha = c.stage[0].rgb;
    c.color.rgb.a    = operand_of(GFX3D_SOURCE_TEXTURE);
    c.color.rgb.c    = one();
    c.color.alpha    = c.color.rgb;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        c.detail[0] = (gfx3d_detail_t) { cases[i].lod, cases[i].scale, cases[i].max };
        in.lod[0]   = cases[i].at;
        wrong += gfx3d_combine_pixel(&c, 1, &in) != cases[i].factor * 0x01010101u;
    }
    CHECK(wrong == 0);

    /* stage 1 reads its own, at its own level */
    c.stage[1]       = c.stage[0];
    c.stage[0].rgb.d = operand_of(GFX3D_SOURCE_NEXT_STAGE);
    c.stage[0].alpha = c.stage[0].rgb;
    c.detail[0]      = (gfx3d_detail_t) { 0, 0, 0xff };
    c.detail[1]      = (gfx3d_detail_t) { 0x400, 7, 0xff };
    in.lod[0]        = 0.0f;
    in.lod[1]        = 3.5f;
    CHECK(gfx3d_combine_pixel(&c, 2, &in) == 64 * 0x01010101u);
}

/* A stage's detail factor counts from its level of detail before its bias and bounds, which it derives from its
   coordinates though its sampling needs none: a 4x4 map of one level, unfiltered, across 16x16 pixels is at level
   of detail -2, so a detail level of detail of 1 at scale 6 gives ((256 + 512) << 6) >> 8 = 192, under a bias of 3 as
   without. Counted from the level sampled, the biased one held to level 0, it was 64. */
static void
test_detail_factor_lod(void)
{
    gfx3d_state_t st;

    for (int biased = 0; biased < 2; biased++) {
        int wrong = 0;

        state_rgb565(&st);
        memset(vram, 0, sizeof(vram));
        st.textures = 1;
        small_texture(&st.texture[0], PITCH * HEIGHT);
        st.texture[0].lod_bias     = biased ? 3.0f : 0.0f;
        st.combine                 = 1;
        st.combiner.product        = GFX3D_PRODUCT_SHIFT;
        st.combiner.stage[0].rgb.d = operand_of(GFX3D_SOURCE_DETAIL); /* 0 * 0 + detail */
        st.combiner.stage[0].alpha = st.combiner.stage[0].rgb;
        st.combiner.color.rgb.a    = operand_of(GFX3D_SOURCE_TEXTURE);
        st.combiner.color.rgb.c    = one();
        st.combiner.color.alpha    = st.combiner.color.rgb;
        st.combiner.detail[0]      = (gfx3d_detail_t) { 0x100, 6, 0xff };
        draw_square(&st, 0, 1.0f);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                wrong += pixel(x, y) != 0xc618; /* 192 in each channel */
        CHECK(wrong == 0);
    }
}

/* Direct3D's and OpenGL's combines, on the rounding product: doubled and quadrupled products, a signed add,
   complemented operands, alphas on every channel, and the fog and level fraction as sources. */
static void
test_combine_operands(void)
{
    gfx3d_combiner_t c;
    gfx3d_inputs_t   in;
    uint32_t         out;

    memset(&c, 0, sizeof(c));
    memset(&in, 0, sizeof(in));
    c.product      = GFX3D_PRODUCT_ROUND;
    in.iterated    = 0x80406080;
    in.texel[0]    = 0x40c02010;
    in.fraction[0] = 0x33;
    in.fog         = 0x99;
    /* stage 0, MODULATE2X: texel * iterated, doubled; ADDSIGNED on the alpha: texel + iterated - 128 */
    c.stage[0].rgb              = (gfx3d_combine_t) { .a = operand_of(GFX3D_SOURCE_TEXEL), .c = operand_of(GFX3D_SOURCE_ITERATED), .scale = 1 };
    c.stage[0].alpha            = (gfx3d_combine_t) { .a = operand_of(GFX3D_SOURCE_TEXEL), .c = one(), .d = operand_of(GFX3D_SOURCE_ITERATED) };
    c.stage[0].alpha.signed_add = 1;

    /* stage 0: r 0xc0 * 0x40 / 255 = 48, * 2 = 96; g 0x20 * 0x60 / 255 = 12, 24; b 0x10 * 0x80 / 255 = 8, 16;
       a 0x40 + 0x80 - 128 = 64 */
    c.color.rgb   = (gfx3d_combine_t) { .a = operand_of(GFX3D_SOURCE_TEXTURE), .c = one() };
    c.color.alpha = c.color.rgb;
    CHECK(gfx3d_combine_pixel(&c, 1, &in) == 0x40601810);
    /* MODULATE4X saturates: 96 * 2 = 192, 48, 32 */
    c.stage[0].rgb.scale = 2;
    CHECK((gfx3d_combine_pixel(&c, 1, &in) & 0xffffff) == 0xc03020);
    c.stage[0].rgb.scale = 1;

    /* the colour unit, ADDSIGNED2X of the complemented texture and the fog: r (255 - 96 + 0x99 - 128) * 2 = 368,
       255; g (255 - 24 + 153 - 128) * 2 = 512, 255; b (255 - 16 + 153 - 128) * 2 = 528, 255; with the fog 0,
       r (255 - 96 - 128) * 2 = 62. Its alpha: the level fraction, 0 outside a stage, plus the texture's alpha
       complemented. */
    c.color.rgb                = (gfx3d_combine_t) { .a = operand_of(GFX3D_SOURCE_TEXTURE), .c = one(), .d = operand_of(GFX3D_SOURCE_FOG) };
    c.color.rgb.a.complement   = 1;
    c.color.rgb.signed_add     = 1;
    c.color.rgb.scale          = 1;
    c.color.alpha              = (gfx3d_combine_t) { .a = operand_of(GFX3D_SOURCE_LOD_FRACTION), .c = one(), .d = operand_of(GFX3D_SOURCE_TEXTURE) };
    c.color.alpha.d.complement = 1;
    out                        = gfx3d_combine_pixel(&c, 1, &in);
    CHECK((out & 0xffffff) == 0xffffff);
    /* the alpha: fraction 0 in the colour unit, plus 255 - 64 */
    CHECK((out >> 24) == 191);
    in.fog = 0;
    CHECK(((gfx3d_combine_pixel(&c, 1, &in) >> 16) & 0xff) == 62);

    /* an operand's alpha on every channel, complemented: iterated * (255 - texture alpha) */
    c.color.rgb              = (gfx3d_combine_t) { .a = operand_of(GFX3D_SOURCE_ITERATED), .c = operand_of(GFX3D_SOURCE_TEXTURE) };
    c.color.rgb.c.alpha      = 1;
    c.color.rgb.c.complement = 1;
    /* r 0x40 * 191 / 255 = 47.9 -> 48; g 0x60 * 191 / 255 = 71.9 -> 72; b 0x80 * 191 / 255 = 95.9 -> 96 */
    CHECK((gfx3d_combine_pixel(&c, 1, &in) & 0xffffff) == 0x304860);
}

/* A NaN texture coordinate samples texel 0 of its row or column, a far one samples as if beyond the map's edge,
   and a NaN or infinite level of detail samples the base or the last level, on every host. */
static void
test_far_texture_coordinates(void)
{
    gfx3d_texture_t tex;
    unsigned int    level;
    unsigned int    fraction;

    small_texture(&tex, 64);
    tex.format          = GFX3D_FMT_ARGB8888;
    tex.levels          = 3;
    tex.level_offset[1] = 128;
    tex.level_offset[2] = 160;
    for (int i = 0; i < 64; i++)
        gfx3d_store_le(vram + 64 + 4 * i, 4, 0xff000000u | (uint32_t) (i * 0x010203));

    CHECK(gfx3d_sample_texture(&mem, &tex, NAN, NAN, 0.0f, NULL) == gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL));
    tex.wrap_s = tex.wrap_t = GFX3D_WRAP_CLAMP;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1e30f, -1e30f, 0.0f, NULL) == gfx3d_fetch_texel(&mem, &tex, 0, 3, 0, NULL));
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1e30f, 0.3f, 0.0f, NULL) == gfx3d_sample_texture(&mem, &tex, 1.0f, 0.3f, 0.0f, NULL));
    CHECK(gfx3d_sample_texture(&mem, &tex, -1e30f, 0.3f, 0.0f, NULL) == gfx3d_sample_texture(&mem, &tex, 0.0f, 0.3f, 0.0f, NULL));
    CHECK(gfx3d_sample_texture(&mem, &tex, NAN, 0.3f, 0.0f, NULL) == gfx3d_sample_texture(&mem, &tex, 0.125f, 0.3f, 0.0f, NULL));

    tex.mag_filter = GFX3D_FILTER_NEAREST;
    for (int mip = GFX3D_MIP_NEAREST; mip <= GFX3D_MIP_FLOOR; mip++) {
        tex.mip_filter = (gfx3d_mip_filter_t) mip;
        CHECK(gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, NAN, NULL) == gfx3d_fetch_texel(&mem, &tex, 0, 2, 2, NULL));
        CHECK(gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, INFINITY, NULL) == gfx3d_fetch_texel(&mem, &tex, 2, 0, 0, NULL));
        CHECK(gfx3d_nearest_texel(&mem, &tex, 0.6f, 0.6f, NAN) == gfx3d_fetch_texel(&mem, &tex, 0, 2, 2, NULL));
        CHECK(gfx3d_nearest_texel(&mem, &tex, 0.6f, 0.6f, INFINITY) == gfx3d_fetch_texel(&mem, &tex, 2, 0, 0, NULL));
        gfx3d_texture_detail(&tex, INFINITY, &level, &fraction);
        CHECK((level == 2) && (fraction == 0));
    }
}

/* Whether the clip rectangles of a state let pixel (x, y) through, pixel by pixel as gfx3d.h defines them. */
static int
clip_rects_pass(const gfx3d_state_t *st, int x, int y)
{
    int including = 0;
    int inside    = 0;

    for (unsigned int i = 0; i < st->clip_rects; i++) {
        const gfx3d_clip_rect_t *r  = &st->clip_rect[i];
        const int                in = (x >= r->left) && (x < r->right) && (y >= r->top) && (y < r->bottom);

        if (r->exclude && in)
            return 0;
        if (!r->exclude) {
            including = 1;
            inside |= in;
        }
    }
    return !including || inside;
}

/* Clip rectangles keep a draw inside the including ones and out of the excluding ones, within the clip: drawn one
   triangle at a time, by four threads and by the host's compiler alike. */
static void
test_clip_rects(void)
{
    static uint8_t                 expected[sizeof(vram)];
    gfx3d_renderer_t              *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_state_t                  st;
    const gfx3d_vertex_t           v[3]    = { vertex(-4, -4, 0, 0xff8040c0), vertex(80, -4, 0, 0xff8040c0), vertex(-4, 80, 0, 0xff8040c0) };
    static const gfx3d_clip_rect_t rects[GFX3D_MAX_CLIP_RECTS] = {
        { 2,  3,  20, 25, 0 }, /* including */
        { 10, 10, 30, 14, 0 }, /* including, overlapping the first */
        { 5,  5,  9,  30, 1 }, /* excluding, across the first */
        { 12, 11, 14, 13, 1 }, /* excluding, inside both */
        { 22, 16, 27, 30, 0 }, /* including, apart from the others */
        { 3,  20, 8,  23, 1 }, /* excluding, inside the first, overlapping the third */
        { 24, 18, 26, 20, 1 }, /* excluding, inside the fifth */
        { 0,  27, 32, 29, 0 }  /* including, a band across the bottom rows, past the clip */
    };

    state_rgb565(&st);
    st.clip_left  = 1;
    st.clip_right = 28;
    memcpy(st.clip_rect, rects, sizeof(rects));
    for (st.clip_rects = 0; st.clip_rects <= GFX3D_MAX_CLIP_RECTS; st.clip_rects++) {
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < WIDTH; x++) {
                const int drawn = (x >= st.clip_left) && (x < st.clip_right) && clip_rects_pass(&st, x, y);

                CHECK((gfx3d_load_le(vram + y * PITCH + x * 2, 2) != 0) == drawn);
            }
        memcpy(expected, vram, sizeof(vram));
        if (!renderer)
            continue;
        for (int pass = 0; pass < 2; pass++) {
            memset(vram, 0, sizeof(vram));
            gfx3d_renderer_set_threads(renderer, 4);
            gfx3d_renderer_set_jit(renderer, pass ? GFX3D_JIT_ON : GFX3D_JIT_OFF);
            gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
        }
    }
    gfx3d_renderer_close(renderer);
}

/* A level stored in tiles reads each texel where the tiles put it, across tile columns and bands of rows, and the
   level after it in rows; a 4-bit level by its bytes. */
/* Intensity in all four channels, alpha and intensity in 8 bits each, every texel made opaque but the border, and a
   4:2:2 texel taking its own pair's chroma. */
static void
test_texture_formats_more(void)
{
    gfx3d_texture_t tex;

    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_I8;
    vram[5]    = 0x6c;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, NULL) == 0x6c6c6c6c);
    tex.opaque = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, NULL) == 0xff6c6c6c);

    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_AI88;
    gfx3d_store_le(vram + 10, 2, 0x3c9a);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, NULL) == 0x3c9a9a9a);
    tex.opaque = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, NULL) == 0xff9a9a9a);
    /* the border keeps its own alpha */
    tex.wrap_s       = GFX3D_WRAP_BORDER;
    tex.border_color = 0x40102030;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 9, 1, NULL) == 0x40102030);

    /* 4:2:2, bytes Y0 U Y1 V: texel 1 of the first pair with its own chroma decodes as it does when the next pair has
       the same chroma, whatever the next pair holds; averaged, it changes with the next pair */
    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_YUYV;
    gfx3d_store_le(vram + 0, 4, 0x80408060); /* Y0 60, U 80, Y1 40, V 80 */
    gfx3d_store_le(vram + 4, 4, 0x80608060); /* the same chroma */
    {
        const uint32_t same = gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL);

        gfx3d_store_le(vram + 4, 4, 0xf0601060); /* U 10, V f0 */
        CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) != same);
        tex.pair_chroma = 1;
        CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == same);
    }
}

/* A YUV texture converts by a matrix of its own, 4:2:2 and AYUV8888, and without one by BT.601. */
static void
test_yuv_matrix(void)
{
    /* red = Y, green = U, blue = V + 1 */
    static const gfx3d_yuv_matrix_t own = {
        .coef   = { { 2, 0, 0 }, { 0, 2, 0 }, { 0, 0, 2 } },
        .offset = { 0, 0, 2 },
        .shift  = 1
    };
    gfx3d_texture_t tex;

    memset(vram, 0, sizeof(vram));
    small_texture(&tex, 0);
    gfx3d_store_le(vram, 4, 0x80408060); /* 4:2:2: Y0 60, U 80, Y1 40, V 80 */
    tex.format      = GFX3D_FMT_YUYV;
    tex.pair_chroma = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == gfx3d_yuv_argb(&gfx3d_bt601, 0xff, 0x40, 0x80, 0x80));
    tex.yuv = own;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0xff608081);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == 0xff408081);
    tex.signed_chroma = 1; /* 80 is 128 below 0, which the conversion's unsigned chroma has at 0 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0xff600001);

    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_AYUV8888; /* A 80, Y 40, U 80, V 60 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == gfx3d_yuv_argb(&gfx3d_bt601, 0x80, 0x40, 0x80, 0x60));
    tex.yuv = own;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0x80408061);
}

/* A planar YUV texture: Y a byte a texel in the level's rows, U and V a byte each of 2 x 2 texels, 4 x 4 for 4:1:0, in
   planes of their own, rows chroma_pitch apart or the map's width over 2 or 4; its bytes take in the planes, ahead
   of Y or after it. YUV_PLANAR's U and V cover the texels its chroma_log2 gives on each axis. Under chroma_filtered Y,
   U and V are each filtered in its own plane, then converted. The compiler draws them all as the interpreter does. */
static void
test_planar_yuv_texture(void)
{
    gfx3d_texture_t tex;
    uint64_t        begin;
    uint64_t        end;

    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 16; i++)
        vram[i] = vram[128 + i] = (uint8_t) (0x20 + 9 * i); /* Y */
    for (int i = 0; i < 4; i++) {
        vram[64 + i]                      = (uint8_t) (0x30 + 0x21 * i); /* U: rows 2 apart */
        vram[96 + (i >> 1) * 8 + (i & 1)] = (uint8_t) (0xe0 - 0x1d * i); /* V: rows 8 apart */
    }
    small_texture(&tex, 0);
    tex.format           = GFX3D_FMT_YUV420;
    tex.chroma_offset[0] = 64;
    tex.chroma_offset[1] = 96;
    tex.chroma_pitch[1]  = 8;
    for (int v = 0; v < 4; v++)
        for (int u = 0; u < 4; u++) {
            const int     c  = (v >> 1) * 2 + (u >> 1);
            const uint8_t cv = vram[96 + (c >> 1) * 8 + (c & 1)];

            CHECK(gfx3d_fetch_texel(&mem, &tex, 0, u, v, NULL)
                  == gfx3d_yuv_argb(&gfx3d_bt601, 0xff, vram[v * 4 + u], vram[64 + c], cv));
        }
    gfx3d_level_bytes(&tex, 0, &begin, &end);
    CHECK((begin == 0) && (end == 96 + 8 + 2));
    tex.signed_chroma = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 3, NULL)
          == gfx3d_yuv_argb(&gfx3d_bt601, 0xff, vram[15], vram[64 + 3] ^ 0x80, vram[96 + 8 + 1] ^ 0x80));

    /* 4:1:0, its planes ahead of Y: one U and one V for the 4 x 4 */
    small_texture(&tex, 128);
    tex.format           = GFX3D_FMT_YUV410;
    tex.chroma_offset[0] = 65;
    tex.chroma_offset[1] = 97;
    for (int i = 0; i < 16; i++)
        CHECK(gfx3d_fetch_texel(&mem, &tex, 0, i & 3, i >> 2, NULL)
              == gfx3d_yuv_argb(&gfx3d_bt601, 0xff, vram[128 + i], vram[65], vram[97]));
    gfx3d_level_bytes(&tex, 0, &begin, &end);
    CHECK((begin == 65) && (end == 128 + 16));

    /* a 4 x 2 4:2:0 of Y 80h, U 00h and FFh, V 80h, its matrix putting Y in red, V in green and U in blue: bilinear at
       Y texel 1's centre, without chroma_filtered texel 1 takes chroma texel 0's U, 00h; with it U is read at chroma
       texel 0.75, a quarter of the way to FFh, 3Fh */
    memset(vram, 0, 128);
    memset(vram, 0x80, 8);      /* Y */
    vram[65] = vram[67] = 0xff; /* U: 00h FFh, and again in a second row */
    vram[96] = vram[97] = 0x40; /* V: 40h, and C0h in a second row */
    vram[98] = vram[99] = 0xc0;
    gfx3d_texture_reset(&tex);
    tex.format           = GFX3D_FMT_YUV420;
    tex.log2_width       = 2;
    tex.log2_height      = 1;
    tex.chroma_offset[0] = 64;
    tex.chroma_offset[1] = 96;
    tex.chroma_pitch[0]  = 2;
    tex.chroma_pitch[1]  = 2;
    tex.mag_filter       = GFX3D_FILTER_LINEAR;
    tex.min_filter       = GFX3D_FILTER_LINEAR;
    tex.yuv.coef[0][0]   = 1;
    tex.yuv.coef[1][2]   = 1;
    tex.yuv.coef[2][1]   = 1;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.5f / 4.0f, 0.25f, 0.0f, NULL) == 0xff804000);
    tex.chroma_filtered = 1;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.5f / 4.0f, 0.25f, 0.0f, NULL) == 0xff80403f);

    /* YUV_PLANAR of U and V a byte each of 2 x 1 texels: Y's second row reads their second row, where 4:2:0 reads
       their first, both nearest and filtered; its bytes take in both rows */
    tex.chroma_filtered = 0;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, NULL) == 0xff804000);
    tex.format         = GFX3D_FMT_YUV_PLANAR;
    tex.chroma_log2[0] = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, NULL) == 0xff80c000);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 0, NULL) == 0xff8040ff);
    gfx3d_level_bytes(&tex, 0, &begin, &end);
    CHECK((begin == 0) && (end == 96 + 2 + 2));
    tex.chroma_filtered = 1;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.5f / 4.0f, 0.75f, 0.0f, NULL) == 0xff80c03f);

    if (gfx3d_jit_host_compile) {
        gfx3d_jit_t   *jit = gfx3d_jit_create(gfx3d_jit_host_compile);
        gfx3d_vertex_t v[3];

        compiled_init();
        v[0] = vertex(0, 0, 0, 0xffffffff);
        v[1] = vertex(48, 0, 0, 0xffffffff);
        v[2] = vertex(0, 48, 0, 0xffffffff);
        for (int k = 0; k < 3; k++) {
            v[k].attr.tex[0].s = (k == 1) ? 1.25f : -0.25f;
            v[k].attr.tex[0].t = (k == 2) ? 1.25f : -0.25f;
        }
        for (int format = 0; format < 3; format++)
            for (int filter = 0; filter < 4; filter++) {
                static const gfx3d_format_t formats[3] = { GFX3D_FMT_YUV420, GFX3D_FMT_YUV410, GFX3D_FMT_YUV_PLANAR };
                gfx3d_state_t               st;
                gfx3d_texture_t            *t = &st.texture[0];

                compiled_texture_state(&st); /* 8x8: Y 64 bytes, then U and V 32 bytes each at most */
                t->format           = formats[format];
                t->chroma_log2[0]   = 1; /* YUV_PLANAR's 2 x 1 */
                t->chroma_offset[0] = t->level_offset[0] + 64;
                t->chroma_offset[1] = t->level_offset[0] + 96;
                t->mag_filter       = (filter & 1) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
                t->min_filter       = t->mag_filter;
                t->chroma_filtered  = filter >> 1;
                if (!compiled_draw_matches(jit, &st, v)) {
                    fprintf(stderr, "compiled planar YUV differs: format %d filter %d\n", format, filter);
                    failures++;
                }
            }
        gfx3d_jit_close(jit);
    }
}

/* Anisotropic filtering by EXT_texture_filter_anisotropic's footprint rule, of a 16x16 map whose level 0 is red, of
   03h, 40h, 80h and C0h a column in turn, level 1 green and level 2 blue. A triangle minifying 4:1, s 4 texels a pixel
   across and t 1 down, reads blue at max_aniso 0 (log2 4), green at 2 (log2 4 / 2) and red at 4 and 16 (log2 4 / 4):
   four samples a texel apart across, their mean rounded down, 60h. One minifying 5:2 at max_aniso 16 takes
   ceil(5 / 2) samples 5/3 texels apart, the mean of texels 5x, 5x + 2 and 5x + 4 in column x rounded down. One
   magnifying 4:1 draws as at max_aniso 0, its bilinear magnify short of a texel's centre. The compiler draws a
   minifying one as the interpreter does. */
static void
test_anisotropy(void)
{
    static const unsigned int most[4] = { 0, 2, 4, 16 };
    static const uint32_t     want[4] = { 0xff0000ff, 0xff00ff00, 0xff600000, 0xff600000 };
    static const uint8_t      red[4]  = { 0x03, 0x40, 0x80, 0xc0 };
    static uint8_t            once[16 * 16 * 4];
    gfx3d_state_t             st;
    gfx3d_vertex_t            v[3];
    int                       wrong;

    for (uint32_t i = 0; i < 16 * 16; i++)
        gfx3d_store_le(vram + 2048 + i * 4, 4, 0xff000000u | ((uint32_t) red[i & 3] << 16));
    for (uint32_t i = 0; i < 8 * 8; i++)
        gfx3d_store_le(vram + 3072 + i * 4, 4, 0xff00ff00u);
    for (uint32_t i = 0; i < 4 * 4; i++)
        gfx3d_store_le(vram + 3328 + i * 4, 4, 0xff0000ffu);
    gfx3d_state_reset(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = 16 * 4;
    st.clip_right         = 16;
    st.clip_bottom        = 16;
    st.textures           = 1;
    st.texture_function   = GFX3D_TEX_REPLACE;
    small_texture(&st.texture[0], 2048);
    st.texture[0].format          = GFX3D_FMT_ARGB8888;
    st.texture[0].log2_width      = 4;
    st.texture[0].log2_height     = 4;
    st.texture[0].levels          = 3;
    st.texture[0].level_offset[1] = 3072;
    st.texture[0].level_offset[2] = 3328;
    st.texture[0].mag_filter      = GFX3D_FILTER_NEAREST;
    st.texture[0].min_filter      = GFX3D_FILTER_NEAREST;
    st.texture[0].mip_filter      = GFX3D_MIP_NEAREST;
    v[0]                          = vertex(0, 0, 0, 0xffffffff);
    v[1]                          = vertex(16, 0, 0, 0xffffffff);
    v[2]                          = vertex(0, 16, 0, 0xffffffff);
    v[1].attr.tex[0].s            = 4.0f;
    v[2].attr.tex[0].t            = 1.0f;
    for (unsigned int k = 0; k < 4; k++) {
        wrong = 0;
        memset(vram, 0, 2048);
        st.texture[0].max_aniso = most[k];
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        for (int y = 0; y < 14; y++)
            for (int x = 0; (x + y) < 14; x++)
                wrong += gfx3d_load_le(vram + y * 64 + x * 4, 4) != want[k];
        if (wrong) {
            fprintf(stderr, "anisotropy %u: %d pixels differ, (0, 0) %08x\n", most[k], wrong, gfx3d_load_le(vram, 4));
            failures++;
        }
    }

    /* minifying 5:2 at level 0, unmipmapped: column x samples texels 5x, 5x + 2 and 5x + 4, centred on 5x + 2.5 */
    st.texture[0].mip_filter = GFX3D_MIP_NONE;
    st.texture[0].max_aniso  = 16;
    v[1].attr.tex[0].s       = 5.0f;
    v[2].attr.tex[0].t       = 2.0f;
    memset(vram, 0, 2048);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    wrong = 0;
    for (int y = 0; y < 14; y++)
        for (int x = 0; (x + y) < 14; x++) {
            const uint32_t mean = (2u * red[x & 3] + red[(x + 2) & 3]) / 3;

            wrong += gfx3d_load_le(vram + y * 64 + x * 4, 4) != (0xff000000u | (mean << 16));
        }
    if (wrong) {
        fprintf(stderr, "anisotropy 5:2: %d pixels differ, (1, 0) %08x\n", wrong, gfx3d_load_le(vram + 4, 4));
        failures++;
    }

    /* magnifying 4:1: s a texel a pixel across from 0.625 texels in, t a quarter down */
    st.texture[0].mag_filter = GFX3D_FILTER_LINEAR;
    v[0].attr.tex[0].s       = 0.625f / 16.0f;
    v[1].attr.tex[0].s       = 16.625f / 16.0f;
    v[2].attr.tex[0].s       = 0.625f / 16.0f;
    v[2].attr.tex[0].t       = 0.25f;
    for (unsigned int k = 0; k < 2; k++) {
        memset(vram, 0, 2048);
        st.texture[0].max_aniso = k ? 4 : 0;
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        if (!k)
            memcpy(once, vram, sizeof(once));
    }
    CHECK(!memcmp(once, vram, sizeof(once)));

    if (gfx3d_jit_host_compile) {
        gfx3d_jit_t *jit = gfx3d_jit_create(gfx3d_jit_host_compile);

        compiled_init();
        compiled_texture_state(&st); /* 8x8, then levels of 4x4, 2x2 and 1x1 */
        st.texture[0].levels = 4;
        for (unsigned int l = 1; l < 4; l++)
            st.texture[0].level_offset[l] = st.texture[0].level_offset[l - 1] + (256u >> (2 * (l - 1)));
        st.texture[0].mag_filter = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter = GFX3D_FILTER_LINEAR;
        st.texture[0].mip_filter = GFX3D_MIP_LINEAR;
        st.texture[0].max_aniso  = 4;
        v[0]                     = vertex(0, 0, 0, 0xffffffff);
        v[1]                     = vertex(48, 0, 0, 0xffffffff);
        v[2]                     = vertex(0, 48, 0, 0xffffffff);
        v[1].attr.tex[0].s       = 24.0f; /* 4 texels a pixel across, 1 down */
        v[2].attr.tex[0].t       = 6.0f;
        CHECK(compiled_draw_matches(jit, &st, v) != 0);
        gfx3d_jit_close(jit);
    }
}

/* S3TC blocks of one 4x4 texture: DXT1 with four colours and with three and transparent black, made opaque, DXT3's
   4-bit alphas and DXT5's alphas with six between and with four and 0 and 255. Texel i of a block is (i & 3, i >> 2),
   its selector bits 2i. */
static void
test_texture_blocks(void)
{
    gfx3d_texture_t tex;

    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_DXT1;
    memset(vram, 0, 64);
    gfx3d_store_le(vram + 0, 2, 0xf800); /* c0 red, above c1 blue: four colours */
    gfx3d_store_le(vram + 2, 2, 0x001f);
    gfx3d_store_le(vram + 4, 4, 0x000000e4); /* texels 0-3: selectors 0, 1, 2, 3 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0xffff0000);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == 0xff0000ff);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 2, 0, NULL) == 0xffaa0055); /* (2 * 255 + 0) / 3, (0 + 255) / 3 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 0, NULL) == 0xff5500aa);
    gfx3d_store_le(vram + 0, 2, 0x001f); /* c0 blue, not above c1 red: three colours */
    gfx3d_store_le(vram + 2, 2, 0xf800);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 2, 0, NULL) == 0xff7f007f); /* (0 + 255) / 2 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 0, NULL) == 0x00000000); /* transparent black */
    tex.opaque = 1;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 0, NULL) == 0xff000000);

    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_DXT3;
    memset(vram, 0, 64);
    vram[0] = 0xc3; /* texel 0 alpha 3, texel 1 alpha c */
    gfx3d_store_le(vram + 8, 2, 0x07e0);
    gfx3d_store_le(vram + 10, 2, 0x07e0);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0x3300ff00);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == 0xcc00ff00);

    small_texture(&tex, 0);
    tex.format = GFX3D_FMT_DXT5;
    memset(vram, 0, 64);
    vram[0] = 200; /* a0 above a1: six alphas between */
    vram[1] = 100;
    gfx3d_store_le(vram + 2, 2, 2 | (7 << 3)); /* texel 0 code 2, texel 1 code 7 */
    gfx3d_store_le(vram + 8, 2, 0xffff);
    gfx3d_store_le(vram + 10, 2, 0xffff);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0xb9ffffff); /* (6 * 200 + 100) / 7 = 185 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == 0x72ffffff); /* (200 + 6 * 100) / 7 = 114 */
    vram[0] = 100;                                                     /* a0 not above a1: four between, then 0 and 255 */
    vram[1] = 200;
    gfx3d_store_le(vram + 2, 2, 2 | (6 << 3) | (7 << 6));
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, NULL) == 0x78ffffff); /* (4 * 100 + 200) / 5 = 120 */
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 0, NULL) == 0x00ffffff);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 2, 0, NULL) == 0xffffffff);
}

static void
test_texture_tiled_levels(void)
{
    static uint32_t palette[16];
    gfx3d_texture_t tex;

    for (int i = 0; i < 16; i++)
        palette[i] = 0xff000000u | (uint32_t) (i * 0x0f1e2d);

    /* level 0: 16x8 RGB565, 32-byte rows in tiles of 16 bytes by 4 rows; level 1: 8x4 in rows after it */
    small_texture(&tex, 0);
    tex.format           = GFX3D_FMT_RGB565;
    tex.log2_width       = 4;
    tex.log2_height      = 3;
    tex.levels           = 2;
    tex.level_offset[1]  = 256;
    tex.tiled_levels     = 1;
    tex.log2_tile_width  = 4;
    tex.log2_tile_height = 2;
    memset(vram, 0, 512);
    for (uint32_t v = 0; v < 8; v++)
        for (uint32_t u = 0; u < 16; u++) {
            const uint32_t xb = u * 2;

            gfx3d_store_le(vram + (v >> 2) * 128 + (xb >> 4) * 64 + (v & 3) * 16 + (xb & 15), 2, (v << 11) | u);
        }
    for (uint32_t v = 0; v < 4; v++)
        for (uint32_t u = 0; u < 8; u++)
            gfx3d_store_le(vram + 256 + (v * 8 + u) * 2, 2, 0xf800 | (v << 5) | u);
    for (uint32_t v = 0; v < 8; v++)
        for (uint32_t u = 0; u < 16; u++)
            CHECK(gfx3d_fetch_texel(&mem, &tex, 0, (int) u, (int) v, NULL) == gfx3d_unpack_color(GFX3D_FMT_RGB565, (v << 11) | u, NULL));
    CHECK(gfx3d_fetch_texel(&mem, &tex, 1, 5, 3, NULL) == gfx3d_unpack_color(GFX3D_FMT_RGB565, 0xf800 | (3 << 5) | 5, NULL));

    /* a 4-bit texture, two texels a byte: 32x4 in tiles of 4 bytes by 2 rows */
    small_texture(&tex, 0);
    tex.format           = GFX3D_FMT_CI4;
    tex.log2_width       = 5;
    tex.log2_height      = 2;
    tex.palette          = palette;
    tex.tiled_levels     = 1;
    tex.log2_tile_width  = 2;
    tex.log2_tile_height = 1;
    memset(vram, 0, 512);
    for (uint32_t v = 0; v < 4; v++)
        for (uint32_t u = 0; u < 32; u += 2) {
            const uint32_t xb = u >> 1;

            vram[(v >> 1) * 32 + (xb >> 2) * 8 + (v & 1) * 4 + (xb & 3)] = (uint8_t) ((((u + 1 + v) & 15) << 4) | ((u + v) & 15));
        }
    for (uint32_t v = 0; v < 4; v++)
        for (uint32_t u = 0; u < 32; u++)
            CHECK(gfx3d_fetch_texel(&mem, &tex, 0, (int) u, (int) v, NULL) == palette[(u + v) & 15]);
}

/* Under the border wrap a texel outside the map is the border colour, which no key discards: nearest, and in a
   bilinear sum with the texels inside; each axis wraps by its own mode. */
static void
test_texture_border(void)
{
    const uint32_t  border = 0x80402010;
    gfx3d_texture_t tex;
    int             keyed;

    small_texture(&tex, 64);
    tex.format       = GFX3D_FMT_ARGB8888;
    tex.wrap_s       = GFX3D_WRAP_BORDER;
    tex.wrap_t       = GFX3D_WRAP_BORDER;
    tex.border_color = border;
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + 64 + 4 * i, 4, 0xff000000u | (uint32_t) (i * 0x0f0f0f));

    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, -1, 0, NULL) == border);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 2, 4, NULL) == border);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 3, 3, NULL) == 0xff000000u + 15 * 0x0f0f0f);
    CHECK(gfx3d_sample_texture(&mem, &tex, -0.1f, 0.5f, 0.0f, NULL) == border);
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.5f, 1.1f, 0.0f, NULL) == border);

    /* halfway between the border and texel (0, 1) */
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.0f, 0.375f, 0.0f, NULL) == 0xbf3e2e26);

    /* t clamps while s takes the border */
    tex.mag_filter = GFX3D_FILTER_NEAREST;
    tex.wrap_t     = GFX3D_WRAP_CLAMP;
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.6f, 7.0f, 0.0f, NULL) == gfx3d_fetch_texel(&mem, &tex, 0, 2, 3, NULL));
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.6f, 7.0f, 0.0f, NULL) == border);

    /* a key that discards every texel keeps the border */
    tex.key[0].func = GFX3D_CMP_ALWAYS;
    CHECK((gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.0f, &keyed) == 0) && keyed);
    CHECK((gfx3d_sample_texture(&mem, &tex, 1.6f, 0.6f, 0.0f, &keyed) == border) && !keyed);
}

/* The keys compare a texel as it is stored, alpha included and before opaque, a CI8 texel's index or under
   key_color its palette colour, and either key matches it. Under key_nearest they compare the texel the nearest filter reads in the first level sampled, the border colour
   included: a match discards the pixel, and the filter reads every texel as it is. */
static void
test_texel_keys(void)
{
    const uint32_t  border = 0x80402010;
    gfx3d_texture_t tex;
    int             keyed;
    uint32_t        kept;

    /* ARGB1555: texel (1, 1) red with an alpha of 0, every other one red with an alpha of 1 */
    small_texture(&tex, 64);
    tex.format = GFX3D_FMT_ARGB1555;
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + 64 + 2 * i, 2, (i == 5) ? 0x7c00 : 0xfc00);
    tex.key[0].func = GFX3D_CMP_EQUAL;
    tex.key[0].key  = 0x00ff0000;
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0) && keyed);
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, &keyed) == 0xffff0000) && !keyed);
    tex.opaque = 1;
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0) && keyed);
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, &keyed) == 0xffff0000) && !keyed);
    tex.opaque = 0;

    /* the second key, alone and with the first */
    tex.key[0].func = GFX3D_CMP_NEVER;
    tex.key[1].func = GFX3D_CMP_EQUAL;
    tex.key[1].key  = 0xffff0000;
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, &keyed) == 0) && keyed);
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0x00ff0000) && !keyed);
    tex.key[0].func = GFX3D_CMP_EQUAL;
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, &keyed) == 0) && keyed);
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0) && keyed);

    /* ARGB8888, bilinear, keyed on texel (1, 1) under key_nearest: a texel fetch is never keyed */
    small_texture(&tex, 128);
    tex.format     = GFX3D_FMT_ARGB8888;
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    tex.min_filter = GFX3D_FILTER_LINEAR;
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + 128 + 4 * i, 4, 0xff000000u | (uint32_t) (i * 0x0f0f0f));
    tex.key[0].func = GFX3D_CMP_EQUAL;
    tex.key[0].key  = 0xff000000u | 5 * 0x0f0f0f;
    tex.key_nearest = 1;
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == tex.key[0].key) && !keyed);

    /* nearest (1, 1): discarded, though three of the texels the filter reads do not match */
    gfx3d_sample_texture(&mem, &tex, 1.2f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(keyed);

    /* nearest (0, 1): kept, and texel (1, 1) filtered as it is */
    kept = gfx3d_sample_texture(&mem, &tex, 0.8f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(!keyed);
    tex.key[0].func = GFX3D_CMP_NEVER;
    CHECK(kept == gfx3d_sample_texture(&mem, &tex, 0.8f / 4, 1.7f / 4, 0.0f, NULL));

    /* the border colour, by the second key */
    tex.wrap_s       = GFX3D_WRAP_BORDER;
    tex.border_color = border;
    tex.key[1].func  = GFX3D_CMP_EQUAL;
    tex.key[1].key   = border;
    gfx3d_sample_texture(&mem, &tex, -0.1f, 0.5f, 0.0f, &keyed);
    CHECK(keyed);
    gfx3d_sample_texture(&mem, &tex, 0.1f, 0.5f, 0.0f, &keyed);
    CHECK(!keyed);
    tex.wrap_s      = GFX3D_WRAP_REPEAT;
    tex.key[1].func = GFX3D_CMP_NEVER;

    /* with a 2x2 level 1, at (0.6, 0.6): texel (2, 2) of level 0 and (1, 1) of level 1 are nearest */
    tex.levels          = 2;
    tex.level_offset[1] = 192;
    for (int i = 0; i < 4; i++)
        gfx3d_store_le(vram + 192 + 4 * i, 4, 0xff100000u | (uint32_t) i);
    tex.key[0].func = GFX3D_CMP_EQUAL;

    /* trilinear: level 0, the first sampled, alone */
    tex.mip_filter = GFX3D_MIP_LINEAR;
    tex.key[0].key = 0xff000000u | 10 * 0x0f0f0f;
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.5f, &keyed);
    CHECK(keyed);
    tex.key[0].key = 0xff100003u;
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.5f, &keyed);
    CHECK(!keyed);

    /* nearest mipmap: the level sampled */
    tex.mip_filter = GFX3D_MIP_NEAREST;
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.7f, &keyed);
    CHECK(keyed);
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.3f, &keyed);
    CHECK(!keyed);

    /* CI8: texels (1, 1) and (0, 1) of indices 7 and 9, which the palette gives one colour, every other one of index
       2; the keys compare the index, or under key_color the colour */
    {
        static uint32_t palette[256];

        small_texture(&tex, 64);
        tex.format  = GFX3D_FMT_CI8;
        tex.palette = palette;
        palette[2]  = 0xff123456;
        palette[7] = palette[9] = 0xff00ff00;
        for (int i = 0; i < 16; i++)
            vram[64 + i] = (uint8_t) ((i == 5) ? 7 : ((i == 4) ? 9 : 2));
        CHECK(!tex.key_color);
        tex.key[0].func = GFX3D_CMP_EQUAL;
        tex.key[0].key  = 7;
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0) && keyed);
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, &keyed) == 0xff00ff00) && !keyed);
        tex.key[0].key = 0xff00ff00;
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0xff00ff00) && !keyed);
        tex.key_color = 1;
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0) && keyed);
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 1, &keyed) == 0) && keyed);
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 0, 0, &keyed) == 0xff123456) && !keyed);
        tex.key[0].key = 7;
        CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == 0xff00ff00) && !keyed);
    }
}

/* The rules a keyed texel takes: under ANY the taps keep their colour and one keyed tap of any level discards the
   pixel; under NEARER_LEVEL only the texel nearest the sample counts, in the level the fraction is nearer to. Both
   leave the fetch of a texel as it is, keyed or not. */
static void
test_key_rules(void)
{
    gfx3d_texture_t tex;
    uint32_t        plain;
    int             keyed;

    /* ARGB8888, 4x4, bilinear: texel (1, 1) keyed, at (1.2 / 4, 1.7 / 4) among the four the filter reads */
    small_texture(&tex, 128);
    tex.format     = GFX3D_FMT_ARGB8888;
    tex.mag_filter = GFX3D_FILTER_LINEAR;
    tex.min_filter = GFX3D_FILTER_LINEAR;
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(vram + 128 + 4 * i, 4, 0xff000000u | (uint32_t) (i * 0x0f0f0f));
    tex.key[0].func = GFX3D_CMP_EQUAL;
    tex.key[0].key  = 0xff000000u | 5 * 0x0f0f0f;

    /* ZERO, the default: one keyed tap does not discard */
    gfx3d_sample_texture(&mem, &tex, 1.2f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(!keyed);

    /* ANY: it does, and the fetched texel keeps its colour */
    tex.key_rule = GFX3D_KEY_RULE_ANY;
    gfx3d_sample_texture(&mem, &tex, 1.2f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(keyed);
    CHECK((gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, &keyed) == tex.key[0].key) && keyed);

    /* ANY: no keyed tap draws as the texture without a key would */
    tex.key[0].key = 0x12345678;
    plain          = gfx3d_sample_texture(&mem, &tex, 1.2f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(!keyed);
    tex.key[0].func = GFX3D_CMP_NEVER;
    CHECK(gfx3d_sample_texture(&mem, &tex, 1.2f / 4, 1.7f / 4, 0.0f, NULL) == plain);
    tex.key[0].func = GFX3D_CMP_EQUAL;

    /* with a 2x2 level 1, trilinear at (0.6, 0.6): texel (2, 2) of level 0 and (1, 1) of level 1 are nearest */
    tex.levels          = 2;
    tex.level_offset[1] = 192;
    tex.mip_filter      = GFX3D_MIP_LINEAR;
    for (int i = 0; i < 4; i++)
        gfx3d_store_le(vram + 192 + 4 * i, 4, 0xff100000u | (uint32_t) i);

    /* ANY: a tap of level 1 alone discards */
    tex.key[0].key = 0xff100003u;
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.5f, &keyed);
    CHECK(keyed);

    /* NEARER_LEVEL: level 0 is nearer below the half, level 1 above it */
    tex.key_rule   = GFX3D_KEY_RULE_NEARER_LEVEL;
    tex.key[0].key = 0xff100003u;
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.3f, &keyed);
    CHECK(!keyed);
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.7f, &keyed);
    CHECK(keyed);
    tex.key[0].key = 0xff000000u | 10 * 0x0f0f0f;
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.3f, &keyed);
    CHECK(keyed);
    gfx3d_sample_texture(&mem, &tex, 0.6f, 0.6f, 0.7f, &keyed);
    CHECK(!keyed);

    /* NEARER_LEVEL, one level: the nearest texel alone, not the others the filter reads */
    tex.mip_filter = GFX3D_MIP_NONE;
    tex.levels     = 1;
    tex.key[0].key = 0xff000000u | 5 * 0x0f0f0f;
    gfx3d_sample_texture(&mem, &tex, 1.2f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(keyed);
    gfx3d_sample_texture(&mem, &tex, 0.8f / 4, 1.7f / 4, 0.0f, &keyed);
    CHECK(!keyed);
}

/* A level in a memory of its own is read there, the others in the texture's: by a fetch, by a sample at its level
   of detail, and in a batch after a draw that wrote the level the texture's memory holds, which the batch draws
   first. */
static void
test_level_memory(void)
{
    static uint8_t       other_ram[64];
    const gfx3d_memory_t other = { other_ram, sizeof(other_ram) };
    gfx3d_batch_t       *batch = gfx3d_batch_create(&mem, 4);
    gfx3d_texture_t      tex;
    gfx3d_state_t        rows;
    gfx3d_state_t        st;
    gfx3d_vertex_t       white[3];
    gfx3d_vertex_t       v[3];

    /* ARGB8888: level 0, 4x4, in other memory, all 0xff102030; level 1, 2x2, at 256 here, all 0xff405060 */
    small_texture(&tex, 0);
    tex.format          = GFX3D_FMT_ARGB8888;
    tex.levels          = 2;
    tex.level_offset[1] = 256;
    tex.level_memory[0] = &other;
    tex.mip_filter      = GFX3D_MIP_NEAREST;
    for (int i = 0; i < 16; i++)
        gfx3d_store_le(other_ram + 4 * i, 4, 0xff102030);
    for (int i = 0; i < 4; i++)
        gfx3d_store_le(vram + 256 + 4 * i, 4, 0xff405060);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 1, 1, NULL) == 0xff102030);
    CHECK(gfx3d_fetch_texel(&mem, &tex, 1, 1, 1, NULL) == 0xff405060);
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.4f, 0.4f, 0.0f, NULL) == 0xff102030);
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.4f, 0.4f, 1.0f, NULL) == 0xff405060);

    /* rows 4-11 white, then a draw at level 1, which they hold: the batch draws them first */
    if (!batch)
        return;
    state_rgb565(&rows);
    rows.color_format       = GFX3D_FMT_ARGB8888;
    rows.color_buffer.pitch = 64;
    rows.clip_right         = 16; /* the row */
    white[0]                = vertex(0, 4, 0, 0xffffffff);
    white[1]                = vertex(64, 4, 0, 0xffffffff);
    white[2]                = vertex(0, 12, 0, 0xffffffff);
    st                      = rows;
    st.clip_top             = 16;
    st.textures             = 1;
    st.texture[0]           = tex;
    st.texture[0].fixed_lod = 1;
    st.texture[0].lod       = 1.0f;
    st.texture_function     = GFX3D_TEX_DECAL;
    v[0]                    = vertex(0, 16, 0, 0xff000000);
    v[1]                    = vertex(16, 16, 0, 0xff000000);
    v[2]                    = vertex(0, 31, 0, 0xff000000);
    gfx3d_batch_draw(batch, &rows, NULL, &white[0], &white[1], &white[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_draw(batch, &st, NULL, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_batch_pending(batch) == 1);
    gfx3d_batch_flush(batch);
    CHECK(gfx3d_load_le(vram + 17 * 64 + 2 * 4, 4) == 0xffffffff);
    gfx3d_batch_close(batch);
}

/* A plan takes the magnification filter and the base level at or below the base level of detail, the minification
   filter above it, the nearest level or the one below, two levels and the fraction between for linear mipmaps,
   the last level beyond the last, and the next level where a level's parity holds no texels. */
static void
test_texture_plan(void)
{
    gfx3d_texture_t      tex;
    gfx3d_texture_plan_t plan;

    small_texture(&tex, 0);
    tex.log2_width = tex.log2_height = 3;
    tex.levels                       = 4;
    tex.mag_filter                   = GFX3D_FILTER_LINEAR;
    tex.min_filter                   = GFX3D_FILTER_NEAREST;
    tex.mip_filter                   = GFX3D_MIP_LINEAR;
    gfx3d_texture_plan(&tex, -1.0f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_LINEAR) && (plan.levels == 1) && (plan.level[0] == 0));
    gfx3d_texture_plan(&tex, 1.25f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_NEAREST) && (plan.levels == 2) && (plan.level[0] == 1) && (plan.level[1] == 2)
          && (plan.fraction == 64));
    gfx3d_texture_plan(&tex, 9.0f, &plan);
    CHECK((plan.levels == 1) && (plan.level[0] == 3));
    tex.mip_filter = GFX3D_MIP_NEAREST;
    gfx3d_texture_plan(&tex, 1.6f, &plan);
    CHECK((plan.levels == 1) && (plan.level[0] == 2));
    tex.mip_filter = GFX3D_MIP_FLOOR;
    gfx3d_texture_plan(&tex, 1.6f, &plan);
    CHECK((plan.levels == 1) && (plan.level[0] == 1));
    tex.level_parity = GFX3D_PARITY_ODD;
    gfx3d_texture_plan(&tex, 0.2f, &plan);
    CHECK((plan.levels == 1) && (plan.level[0] == 1));
    tex.lod_bias   = 1.0f;
    tex.fixed_lod  = 1;
    tex.lod        = 1.5f;
    tex.mip_filter = GFX3D_MIP_LINEAR;
    gfx3d_texture_plan(&tex, -5.0f, &plan);
    CHECK((plan.levels == 2) && (plan.level[0] == 3) && (plan.level[1] == 3) && (plan.fraction == 128));
}

/* A level of detail held to min_lod before the magnify or minify choice, as OpenGL's TEXTURE_MIN_LOD holds it: at 1.5
   a magnified pixel, a NaN and a fixed level of detail below it minify between levels 1 and 2, or at level 2 nearest;
   one past it samples as it did; without mipmaps the base minifies; under the triangle's rule the plan starts at its
   level; 0 changes nothing. */
static void
test_texture_min_lod(void)
{
    gfx3d_texture_t      tex;
    gfx3d_texture_plan_t plan;

    small_texture(&tex, 0);
    tex.log2_width = tex.log2_height = 3;
    tex.levels                       = 4;
    tex.mag_filter                   = GFX3D_FILTER_LINEAR;
    tex.min_filter                   = GFX3D_FILTER_NEAREST;
    tex.mip_filter                   = GFX3D_MIP_LINEAR;
    gfx3d_texture_plan(&tex, -1.0f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_LINEAR) && (plan.levels == 1) && (plan.level[0] == 0));
    tex.min_lod = 1.5f;
    for (int k = 0; k < 2; k++) {
        gfx3d_texture_plan(&tex, k ? NAN : -1.0f, &plan);
        CHECK((plan.filter == GFX3D_FILTER_NEAREST) && (plan.levels == 2) && (plan.level[0] == 1) && (plan.level[1] == 2)
              && (plan.fraction == 128));
    }
    gfx3d_texture_plan(&tex, 2.25f, &plan);
    CHECK((plan.levels == 2) && (plan.level[0] == 2) && (plan.level[1] == 3) && (plan.fraction == 64));
    tex.mip_filter = GFX3D_MIP_NEAREST;
    gfx3d_texture_plan(&tex, 0.0f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_NEAREST) && (plan.levels == 1) && (plan.level[0] == 2));
    CHECK(gfx3d_nearest_level(&tex, 0.0f) == 2);
    tex.fixed_lod = 1;
    tex.lod       = 0.0f;
    tex.lod_bias  = 0.25f;
    gfx3d_texture_plan(&tex, 3.0f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_NEAREST) && (plan.levels == 1) && (plan.level[0] == 2));
    tex.fixed_lod  = 0;
    tex.lod_bias   = 0.0f;
    tex.mip_filter = GFX3D_MIP_NONE;
    gfx3d_texture_plan(&tex, -3.0f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_NEAREST) && (plan.levels == 1) && (plan.level[0] == 0));
    tex.mip_filter = GFX3D_MIP_LINEAR;
    tex.lod_rule   = GFX3D_LOD_TRIANGLE_W;
    tex.min_lod    = 1.0f;
    gfx3d_texture_plan(&tex, -0.5f, &plan);
    CHECK((plan.filter == GFX3D_FILTER_NEAREST) && (plan.levels == 2) && (plan.level[0] == 1) && (plan.level[1] == 2)
          && (plan.fraction == 0));
}

/* A level of detail is half the log2 of the texels a pixel covers, rounded down to 1/256 the same on every host,
   not as a host's log2f rounds it: a pixel covering 0x1.1ed502p+0 texels across, whose squared footprint log2f
   takes a step too high, samples 41/256 of a level beyond the base. */
static void
test_level_of_detail_is_exact(void)
{
    gfx3d_state_t  st;
    gfx3d_attr_t   p;
    gfx3d_attr_t   dx;
    gfx3d_attr_t   dy;
    gfx3d_inputs_t in;

    gfx3d_state_reset(&st);
    st.textures = 1;
    small_texture(&st.texture[0], 0);
    st.texture[0].levels     = 3;
    st.texture[0].mip_filter = GFX3D_MIP_LINEAR;
    memset(&p, 0, sizeof(p));
    memset(&dx, 0, sizeof(dx));
    memset(&dy, 0, sizeof(dy));
    memset(&in, 0, sizeof(in));
    dx.tex[0].s = 0x1.1ed502p+0f / 4.0f;
    CHECK(gfx3d_sample_stage(&mem, &st, 0, &p, &dx, &dy, &in));
    CHECK((in.level[0] == 0) && (in.fraction[0] == 41));
}

/* A footprint's level of detail is floor(128 * log2(rho)) / 256 for every normal float, as a double log2 has it,
   whose error is far below the distance of any float from a threshold; a subnormal footprint counts as the smallest
   normal float, infinity as 2^128, and 0, a negative footprint and NaN give -16. */
static void
test_footprint_lod(void)
{
    uint32_t seed  = 17;
    int      wrong = 0;

    for (int i = 0; i < 100000; i++) {
        const uint32_t bits = 0x00800000u + next_random(&seed) * 509u % 0x7f000000u;
        float          rho;

        memcpy(&rho, &bits, 4);
        wrong += gfx3d_footprint_lod(rho) * 256.0f != (float) floor(128.0 * log2((double) rho));
    }
    CHECK(wrong == 0);
    CHECK(gfx3d_footprint_lod(1.0f) == 0.0f);
    CHECK(gfx3d_footprint_lod(4.0f) == 1.0f);
    CHECK(gfx3d_footprint_lod(FLT_MIN / 4.0f) == gfx3d_footprint_lod(FLT_MIN));
    CHECK(gfx3d_footprint_lod(INFINITY) == 64.0f);
    CHECK(gfx3d_footprint_lod(0.0f) == -16.0f);
    CHECK(gfx3d_footprint_lod(-2.0f) == -16.0f);
    CHECK(gfx3d_footprint_lod(NAN) == -16.0f);
}

/* Every texture of more than the buckets hold is found, entries keep the order of use, and one taken out is gone. */
static void
test_texcache_finds_and_orders(void)
{
    enum { COUNT = 5000 };
    static gfx3d_cached_t   entries[COUNT];
    static gfx3d_texcache_t cache;
    gfx3d_texture_t         tex;
    int                     lost = 0;

    memset(entries, 0, sizeof(entries));
    memset(&cache, 0, sizeof(cache));
    for (int i = 0; i < COUNT; i++) {
        small_texture(&tex, (uint32_t) i * 32);
        gfx3d_texcache_add(&cache, &entries[i], &mem, &tex);
    }
    for (int i = 0; i < COUNT; i++) {
        small_texture(&tex, (uint32_t) i * 32);
        lost += gfx3d_texcache_find(&cache, &mem, &tex) != &entries[i];
    }
    CHECK(lost == 0);
    CHECK((cache.oldest == &entries[0]) && (cache.newest == &entries[COUNT - 1]));

    gfx3d_texcache_use(&cache, &entries[0]);
    CHECK((cache.oldest == &entries[1]) && (cache.newest == &entries[0]) && (entries[0].older == &entries[COUNT - 1]));
    gfx3d_texcache_remove(&cache, &entries[1]);
    small_texture(&tex, 32);
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == NULL);
    CHECK((cache.oldest == &entries[2]) && (entries[2].older == NULL));

    /* widened by another rule they are another texture */
    small_texture(&tex, 64);
    tex.format      = GFX3D_FMT_ARGB4444;
    tex.zero_extend = 1;
    gfx3d_texcache_add(&cache, &entries[2], &mem, &tex);
    tex.zero_extend = GFX3D_ZERO_EXTEND_COLOR;
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == NULL);

    /* the same texels in another order are another texture, and so are the same indices by another codebook */
    small_texture(&tex, 64);
    tex.order = texel_orders;
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == NULL);
    small_texture(&tex, 64);
    tex.format = GFX3D_FMT_VQ8;
    gfx3d_texcache_add(&cache, &entries[1], &mem, &tex);
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == &entries[1]);
    tex.codebook_id = 1;
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == NULL);

    /* and so are the same YUV texels by another matrix */
    small_texture(&tex, 96);
    tex.format = GFX3D_FMT_YUYV;
    gfx3d_texcache_remove(&cache, &entries[2]);
    gfx3d_texcache_add(&cache, &entries[2], &mem, &tex);
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == &entries[2]);
    tex.yuv = gfx3d_bt601;
    CHECK(gfx3d_texcache_find(&cache, &mem, &tex) == NULL);
}

/* Texel memory is compared once per epoch, a memory_id names the texels instead, and a palette is compared always. */
static void
test_texcache_changes(void)
{
    static uint32_t palette[256];
    gfx3d_cached_t  e;
    gfx3d_texture_t tex;
    gfx3d_memory_t  other = { vram + 1024, 1024 };

    memset(vram, 0, sizeof(vram));
    memset(&e, 0, sizeof(e));
    small_texture(&tex, 64);
    CHECK(gfx3d_texcache_changed(&e, &mem, &tex, 1));
    CHECK(!gfx3d_texcache_changed(&e, &mem, &tex, 1));
    vram[64 + 5] ^= 0xff;
    CHECK(!gfx3d_texcache_changed(&e, &mem, &tex, 1));
    CHECK(gfx3d_texcache_changed(&e, &mem, &tex, 2));
    CHECK(!gfx3d_texcache_changed(&e, &mem, &tex, 3));
    free(e.bytes);

    memset(&e, 0, sizeof(e));
    tex.memory    = &other;
    tex.memory_id = 7;
    other.base[64] ^= 0xff;
    CHECK(!gfx3d_texcache_changed(&e, &other, &tex, 4));

    memset(&e, 0, sizeof(e));
    small_texture(&tex, 64);
    tex.format  = GFX3D_FMT_CI8;
    tex.palette = palette;
    palette[3]  = 0x123456;
    CHECK(gfx3d_texcache_changed(&e, &mem, &tex, 5));
    CHECK(!gfx3d_texcache_changed(&e, &mem, &tex, 5));
    palette[3] = 0x654321;
    CHECK(gfx3d_texcache_changed(&e, &mem, &tex, 5));
    free(e.bytes);
}

/* A texture with only its even or odd levels takes the next level for a level of detail on another. */
static void
test_level_parity(void)
{
    gfx3d_texture_t tex;
    uint32_t        at = 0;

    gfx3d_texture_reset(&tex);
    tex.format      = GFX3D_FMT_RGB565;
    tex.log2_width  = 3;
    tex.log2_height = 3;
    tex.levels      = 4;
    tex.mip_filter  = GFX3D_MIP_FLOOR;
    tex.fixed_lod   = 1;
    memset(vram, 0, sizeof(vram));
    for (unsigned int level = 0; level < 4; level++) {
        const uint32_t side = 8u >> level;

        tex.level_offset[level] = at;
        for (uint32_t i = 0; i < side * side; i++) {
            vram[at + 2 * i]     = (uint8_t) (level + 1); /* blue 1 to 4 */
            vram[at + 2 * i + 1] = 0;
        }
        at += side * side * 2;
    }
    tex.lod = 1.0f;
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.5f, 0.5f, 0.0f, NULL) == gfx3d_unpack_color(GFX3D_FMT_RGB565, 2, NULL));
    tex.level_parity = GFX3D_PARITY_EVEN;
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.5f, 0.5f, 0.0f, NULL) == gfx3d_unpack_color(GFX3D_FMT_RGB565, 3, NULL));
    tex.level_parity = GFX3D_PARITY_ODD;
    tex.lod          = 0.0f;
    CHECK(gfx3d_sample_texture(&mem, &tex, 0.5f, 0.5f, 0.0f, NULL) == gfx3d_unpack_color(GFX3D_FMT_RGB565, 2, NULL));
}

/* Blocks never overlap, and releasing them all gives back the whole square. */
static void
test_atlas_packs_and_merges(void)
{
    static const int sizes[3][2] = {
        { 16, 32 },
        { 16, 16 },
        { 5,  3  }
    };
    static uint8_t used[64][64];
    gfx3d_atlas_t  atlas;
    gfx3d_block_t  blocks[64];
    int            n = 0;

    memset(used, 0, sizeof(used));
    CHECK(gfx3d_atlas_init(&atlas, 6));
    while ((n < 64) && gfx3d_atlas_allocate(&atlas, sizes[n % 3][0], sizes[n % 3][1], &blocks[n])) {
        const gfx3d_block_t *b = &blocks[n];

        CHECK((gfx3d_block_width(b) >= sizes[n % 3][0]) && (gfx3d_block_height(b) >= sizes[n % 3][1]));
        for (int y = b->y; y < (b->y + gfx3d_block_height(b)); y++)
            for (int x = b->x; x < (b->x + gfx3d_block_width(b)); x++) {
                CHECK((x < 64) && (y < 64) && !used[y & 63][x & 63]);
                used[y & 63][x & 63] = 1;
            }
        n++;
    }
    CHECK(n > 4);
    for (int i = 0; i < n; i += 2)
        gfx3d_atlas_release(&atlas, &blocks[i]);
    for (int i = 1; i < n; i += 2)
        gfx3d_atlas_release(&atlas, &blocks[i]);
    CHECK(gfx3d_atlas_allocate(&atlas, 64, 64, &blocks[0]));
    gfx3d_atlas_close(&atlas);
}

/* The colour operation after the alpha test, before fog: inverted, its alpha inverted, or made opaque, the alpha
   test seeing the alpha before it; and a texel offset, in texels of the level, moving the nearest texel on. Drawn
   by the interpreter and by a renderer of each JIT mode, the same. */
static void
test_color_op_and_texel_offset(void)
{
    static const uint32_t ops_expected[4] = { 0x80336699, 0x7fcc9966, 0x7f336699, 0xff336699 };
    static uint8_t        drawn[sizeof(vram)];
    gfx3d_state_t         st;
    gfx3d_vertex_t        v[3];
    uint32_t              out;

    state_rgb565(&st);
    st.color_format       = GFX3D_FMT_ARGB8888;
    st.color_buffer.pitch = WIDTH * 4;
    st.clip_right         = 8;
    st.clip_bottom        = 8;
    st.alpha_test         = 1;
    st.alpha_func         = GFX3D_CMP_GREATER_EQUAL;
    st.alpha_ref          = 0x80;
    v[0]                  = vertex(0, 0, 0, 0x80336699);
    v[1]                  = vertex(8, 0, 0, 0x80336699);
    v[2]                  = vertex(0, 8, 0, 0x80336699);
    st.gouraud            = 0;
    for (int op = GFX3D_COLOR_AS_IS; op <= GFX3D_COLOR_OPAQUE; op++) {
        st.color_op = (gfx3d_color_op_t) op;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
        out = gfx3d_load_le(vram + 4, 4);
        CHECK(out == ops_expected[op]);
    }
    /* the alpha test sees 80h before the inversion makes it 7Fh */
    st.alpha_ref = 0x81;
    st.color_op  = GFX3D_COLOR_INVERT;
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    CHECK(gfx3d_load_le(vram + 4, 4) == 0);

    /* a 4x4 texture of distinct texels, at a half-texel offset: the pixel at s = t = 1/8 reads texel (1, 1) */
    state_rgb565(&st);
    st.textures = 1;
    small_texture(&st.texture[0], PITCH * HEIGHT + 64);
    st.texture_function = GFX3D_TEX_REPLACE;
    for (int i = 0; i < 16; i++) {
        vram[PITCH * HEIGHT + 64 + i * 2]     = (uint8_t) (i * 17);
        vram[PITCH * HEIGHT + 64 + i * 2 + 1] = (uint8_t) i;
    }
    for (int k = 0; k < 3; k++) {
        v[k]               = vertex((k == 1) ? 8 : 0, (k == 2) ? 8 : 0, 0, 0xffffffff);
        v[k].attr.tex[0].s = (k == 1) ? 1.0f : 0.0f;
        v[k].attr.tex[0].t = (k == 2) ? 1.0f : 0.0f;
    }
    st.texture[0].texel_offset = 0.5f;
    memset(vram, 0, PITCH * HEIGHT);
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.0f);
    CHECK(pixel(1, 1) == ((5 << 8) | 85)); /* s = t = 1/8: texel 0.5 and half a texel on, (1, 1) */
    CHECK(pixel(0, 0) == 0);               /* s = t = 0: texel 0.5, still (0, 0) */
    memcpy(drawn, vram, sizeof(vram));
    for (int jit = GFX3D_JIT_OFF; jit <= GFX3D_JIT_VERIFY; jit++) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);

        CHECK(renderer != NULL);
        if (!renderer)
            return;
        gfx3d_renderer_set_jit(renderer, (gfx3d_jit_mode_t) jit);
        memset(vram, 0, PITCH * HEIGHT);
        gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.0f);
        gfx3d_synchronize(renderer);
        CHECK(!memcmp(vram, drawn, sizeof(vram)));
        gfx3d_renderer_close(renderer);
    }
}

/* The pixels of a wide line as Celsius draws it, from the rule's words, into covered[y][x]. */
static void
ref_wide_line(const gfx3d_state_t *st, const gfx3d_vertex_t *a, const gfx3d_vertex_t *b, double w, double c,
              uint8_t covered[HEIGHT][WIDTH])
{
    const double dx  = (double) b->x - a->x;
    const double dy  = (double) b->y - a->y;
    const int    xm  = fabs(dx) >= fabs(dy);
    const double run = xm ? dx : dy;
    const double ms  = xm ? a->x : a->y;
    const double me  = xm ? b->x : b->y;
    const double ns  = xm ? a->y : a->x;
    const double nr  = xm ? dy : dx;
    const int    lo  = xm ? st->clip_left : st->clip_top;
    const int    hi  = xm ? st->clip_right : st->clip_bottom;
    const int    nlo = xm ? st->clip_top : st->clip_left;
    const int    nhi = xm ? st->clip_bottom : st->clip_right;
    double       first;
    double       last;

    memset(covered, 0, HEIGHT * WIDTH);
    if (run == 0.0)
        return;
    first = (run > 0) ? ceil(fmin(ms, me) - c) : (floor(fmin(ms, me) - c) + 1);
    last  = (run > 0) ? ceil(fmax(ms, me) - c) : (floor(fmax(ms, me) - c) + 1);
    first = fmin(fmax(first, lo), hi);
    last  = fmin(fmax(last, lo), hi);
    for (int p = (int) first; p < (int) last; p++) {
        const double t  = ((double) p + c - ms) / run;
        const double m  = ns + t * nr - c;
        const int    q0 = (int) fmin(fmax(floor(m - w * 0.5) + 1, nlo), nhi);
        const int    q1 = (int) fmin(fmax(floor(m + w * 0.5) + 1, nlo), nhi);

        for (int q = q0; q < q1; q++) {
            const int x = xm ? p : q;
            const int y = xm ? q : p;

            if ((x >= 0) && (x < WIDTH) && (y >= 0) && (y < HEIGHT))
                covered[y][x] = 1;
        }
    }
}

/* Wide lines cover what the rule says, flat-shaded, at random ends, widths and pixel centres, clipped; through a
   renderer of one and of four threads among triangles, as in memory. */
static void
test_wide_line(void)
{
    static uint8_t covered[HEIGHT][WIDTH];
    static uint8_t drawn[sizeof(vram)];
    uint32_t       seed = 12345;
    gfx3d_state_t  st;

    state_rgb565(&st);
    st.gouraud = 0;
    for (int n = 0; n < 2000; n++) {
        gfx3d_vertex_t a;
        gfx3d_vertex_t b;
        float          w;
        float          c;
        unsigned int   pixels;
        unsigned int   count = 0;
        int            ok    = 1;

        seed           = seed * 1103515245u + 12345u;
        a              = vertex((float) ((seed >> 8) % 160) / 4.0f - 4.0f, (float) ((seed >> 16) % 160) / 4.0f - 4.0f, 0, 0xffffffff);
        seed           = seed * 1103515245u + 12345u;
        b              = vertex((n % 7) ? ((float) ((seed >> 8) % 160) / 4.0f - 4.0f) : a.x, (float) ((seed >> 16) % 160) / 4.0f - 4.0f, 0, 0xffffffff);
        w              = (float) (1 + (seed >> 4) % 12) / ((n % 3) ? 1.0f : 2.0f);
        c              = (n % 2) ? 0.5f : 0.0f;
        st.clip_left   = (n % 5) ? 0 : 3;
        st.clip_top    = (n % 5) ? 0 : 2;
        st.clip_right  = (n % 5) ? WIDTH : 27;
        st.clip_bottom = (n % 5) ? HEIGHT : 29;
        ref_wide_line(&st, &a, &b, w, c, covered);
        memset(vram, 0, PITCH * HEIGHT);
        pixels = gfx3d_draw_wide_line(&mem, &st, &a, &b, w, c);
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < WIDTH; x++) {
                count += covered[y][x];
                ok = ok && ((pixel(x, y) == 0xffff) == covered[y][x]);
            }
        if (!ok || (pixels != count)) {
            fprintf(stderr, "wide line %d: (%g, %g) to (%g, %g) width %g not as the rule\n", n, a.x, a.y, b.x, b.y, w);
            failures++;
        }
    }

    /* through renderers, after triangles a batch holds */
    {
        const gfx3d_vertex_t t[3] = { vertex(1, 1, 0, 0xff00ff00), vertex(30, 4, 0, 0xffff0000), vertex(6, 29, 0, 0xff0000ff) };
        const gfx3d_vertex_t a    = vertex(2.5f, 3.0f, 0, 0xff102030);
        const gfx3d_vertex_t b    = vertex(28.0f, 20.25f, 0, 0xff102030);

        state_rgb565(&st);
        memset(vram, 0, PITCH * HEIGHT);
        gfx3d_draw_triangle(&mem, &st, &t[0], &t[1], &t[2], 0.5f);
        gfx3d_draw_wide_line(&mem, &st, &a, &b, 3.0f, 0.5f);
        memcpy(drawn, vram, sizeof(vram));
        for (int threads = 1; threads <= 4; threads += 3) {
            gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);

            CHECK(renderer != NULL);
            if (!renderer)
                return;
            gfx3d_renderer_set_threads(renderer, threads);
            memset(vram, 0, PITCH * HEIGHT);
            gfx3d_draw(renderer, &st, &t[0], &t[1], &t[2], 0.5f);
            gfx3d_wide_line(renderer, &st, &a, &b, 3.0f, 0.5f);
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, drawn, sizeof(vram)));
            gfx3d_renderer_close(renderer);
        }
    }
}

/* FNV-1a of the bytes. */
static uint32_t
bytes_hash(const uint8_t *b, size_t n)
{
    uint32_t h = 2166136261u;

    for (size_t i = 0; i < n; i++)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

/* States from gfx3d_state_reset draw triangles, lines and wide lines as they drew before span states came: the scene's
   bytes as they were, on the interpreter and compiled, on one thread and on four. */
static void
test_triangles_unchanged_by_spans(void)
{
    static const uint32_t before = 0x2c0f3235; /* the scene's hash before span states */

    for (int jit = GFX3D_JIT_OFF; jit <= GFX3D_JIT_ON; jit++)
        for (int threads = 1; threads <= 4; threads += 3) {
            gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
            uint32_t          seed     = 31;
            gfx3d_state_t     st;
            gfx3d_vertex_t    v[3];

            CHECK(renderer != NULL);
            if (!renderer)
                return;
            gfx3d_renderer_set_jit(renderer, (gfx3d_jit_mode_t) jit);
            gfx3d_renderer_set_threads(renderer, threads);
            memset(vram, 0, sizeof(vram));
            for (int i = 0; i < 64; i++)
                vram[sizeof(vram) - 32 + i % 32] = (uint8_t) (i * 37);
            for (int i = 0; i < 300; i++) {
                textured_state(&st, sizeof(vram) - 32);
                st.clip_bottom      = HEIGHT - 1; /* the texture is in the depth buffer's last row */
                st.textures         = (i % 5) != 0;
                st.blend            = (i % 3) == 0;
                st.blend_src        = GFX3D_BLEND_SRC_ALPHA;
                st.blend_dst        = GFX3D_BLEND_INV_SRC_ALPHA;
                st.fog              = (i % 4) == 1;
                st.fog_color        = 0x00406080;
                st.dither           = (i % 7) ? GFX3D_DITHER_NONE : GFX3D_DITHER_TRUNCATED;
                st.alpha_test       = (i % 6) == 2;
                st.alpha_func       = GFX3D_CMP_GREATER;
                st.alpha_ref        = 0x80;
                st.texture_function = (gfx3d_tex_func_t) (i % 4);
                random_triangle(&seed, v);
                v[0].attr.a   = (float) (next_random(&seed) & 0xff);
                v[0].attr.fog = (float) (next_random(&seed) & 0xff) / 255.0f;
                gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
                if ((i % 10) == 0)
                    gfx3d_line(renderer, &st, &v[0], &v[1], i & 1, 0.5f);
                if ((i % 25) == 0)
                    gfx3d_wide_line(renderer, &st, &v[1], &v[2], 2.5f, 0.5f);
            }
            gfx3d_synchronize(renderer);
            if (bytes_hash(vram, sizeof(vram)) != before) {
                fprintf(stderr, "span states: jit %d, %d threads: triangles drew %08x, %08x before\n", jit, threads,
                        bytes_hash(vram, sizeof(vram)), before);
                failures++;
            }
            gfx3d_renderer_close(renderer);
        }
}

/* A state drawing spans as the ATI 3D Rage reads its sums: ARGB8888 colour 16 pixels wide, a 16-bit depth after it. */
static void
span_state(gfx3d_state_t *st)
{
    gfx3d_state_reset(st);
    st->color_format        = GFX3D_FMT_ARGB8888;
    st->color_buffer.pitch  = 16 * 4;
    st->clip_right          = 16;
    st->clip_bottom         = HEIGHT;
    st->depth_buffer.offset = 16 * 4 * HEIGHT;
    st->depth_buffer.pitch  = 16 * 2;
    st->depth_test          = 1;
    st->depth_write         = 1;
    st->depth_func          = GFX3D_CMP_LESS;
    st->span_color          = (gfx3d_fixed_rule_t) { 16, 9, 8 };
    st->span_depth          = (gfx3d_fixed_rule_t) { 12, 17, 16 };
}

/* A sum k pixels on, from its words. */
static int64_t
ref_fixed_at(const gfx3d_fixed_t *f, int64_t k)
{
    int64_t at   = f->at;
    int64_t step = f->step;

    for (int64_t i = 0; i < k; i++) {
        at += step;
        step += f->step2;
    }
    return at;
}

/* A sum read by the 3D Rage's rule of a field from bit shift of bits, 0 where its top bit is set. */
static uint32_t
ref_rage_field(int64_t sum, int shift, int bits)
{
    const uint32_t v = (uint32_t) ((uint64_t) sum >> shift) & ((1u << bits) - 1);

    return (v >> (bits - 1)) ? 0 : v;
}

/* Whether pixel (x, y) is inside the state's clip and clip rectangles. */
static int
ref_clipped_in(const gfx3d_state_t *st, int x, int y)
{
    int including = 0;
    int in        = 0;

    if ((x < st->clip_left) || (x >= st->clip_right) || (y < st->clip_top) || (y >= st->clip_bottom))
        return 0;
    for (unsigned int i = 0; i < st->clip_rects; i++) {
        const gfx3d_clip_rect_t *r      = &st->clip_rect[i];
        const int                inside = (x >= r->left) && (x < r->right) && (y >= r->top) && (y < r->bottom);

        if (r->exclude && inside)
            return 0;
        including |= !r->exclude;
        in |= !r->exclude && inside;
    }
    return !including || in;
}

/* A random sum: anywhere in 40 bits, a step that may carry a channel past its field within a few pixels. */
static gfx3d_fixed_t
random_fixed(uint32_t *seed)
{
    gfx3d_fixed_t f;

    f.at    = ((int64_t) next_random(seed) << 16) ^ next_random(seed);
    f.step  = (int64_t) (next_random(seed) % (1u << 22)) - (1 << 21);
    f.step2 = (next_random(seed) & 1) ? 0 : ((int64_t) (next_random(seed) % 4096) - 2048);
    return f;
}

/* Two buffers of every other row side by side in memory, as the two cards of a pair keep their rows: the same
   triangles drawn into each through the software renderer, on one thread and four, a fill among them, store what the
   interpreter stores. */
static void
test_renderer_interleaved(void)
{
    static uint8_t expected[sizeof(vram)];
    gfx3d_vertex_t v[16][3];
    gfx3d_state_t  st[2];
    gfx3d_fill_t   fill;
    uint32_t       seed = 0x2468ace;

    for (int p = 0; p < 2; p++) {
        state_rgb565(&st[p]);
        st[p].gouraud     = 1;
        st[p].depth_test  = 1;
        st[p].depth_write = 1;
        st[p].depth_func  = GFX3D_CMP_LESS;
        st[p].color_buffer.offset += (uint32_t) p * PITCH * HEIGHT / 2;
        st[p].depth_buffer.offset += (uint32_t) p * PITCH * HEIGHT / 2;
        st[p].color_buffer.log2_interleave = st[p].depth_buffer.log2_interleave = 1;
        st[p].color_buffer.phase = st[p].depth_buffer.phase = (unsigned int) p;
    }
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 3; k++) {
            v[i][k]        = vertex((float) (next_random(&seed) % 40) - 4.0f, (float) (next_random(&seed) % 40) - 4.0f,
                                    (float) (next_random(&seed) % 1000) / 1000.0f, next_random(&seed));
            v[i][k].attr.r = (float) (next_random(&seed) % 256);
        }
    memset(&fill, 0, sizeof(fill));
    fill.buffer = st[1].color_buffer;
    fill.bytes  = 2;
    fill.left   = 3;
    fill.top    = 5;
    fill.right  = 27;
    fill.bottom = 22;
    fill.value  = 0x5a5a;

    memset(vram, 0x33, sizeof(vram));
    for (int i = 0; i < 16; i++) {
        if (i == 8)
            gfx3d_fill_memory(&mem, &fill);
        for (int p = 0; p < 2; p++)
            gfx3d_draw_triangle(&mem, &st[p], &v[i][0], &v[i][1], &v[i][2], 0.5f);
    }
    memcpy(expected, vram, sizeof(vram));
    for (int threads = 1; threads <= 4; threads += 3) {
        gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);

        CHECK(renderer != NULL);
        if (!renderer)
            return;
        gfx3d_renderer_set_threads(renderer, threads);
        memset(vram, 0x33, sizeof(vram));
        for (int i = 0; i < 16; i++) {
            if (i == 8)
                gfx3d_fill(renderer, &fill);
            for (int p = 0; p < 2; p++)
                gfx3d_draw(renderer, &st[p], &v[i][0], &v[i][1], &v[i][2], 0.5f);
        }
        gfx3d_synchronize(renderer);
        CHECK(!memcmp(vram, expected, sizeof(vram)));
        gfx3d_renderer_close(renderer);
    }
}

/* Draws a draw of kind (0 triangle, 1 line, 2 wide line, 3 spans, 4 fill) of st into mem; returns the pixels it
   counts, a fill's 0. */
static unsigned int
interleave_draw(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int kind, const gfx3d_vertex_t v[3],
                const gfx3d_fixed_span_t *spans, unsigned int count, uint32_t value)
{
    gfx3d_fill_t fill;

    switch (kind) {
        case 0:
            return gfx3d_draw_triangle(mem, st, &v[0], &v[1], &v[2], 0.5f);
        case 1:
            return gfx3d_draw_line(mem, st, &v[0], &v[1], 1, 0.5f);
        case 2:
            return gfx3d_draw_wide_line(mem, st, &v[0], &v[1], 3.0f, 0.5f);
        case 3:
            return gfx3d_draw_fixed_spans(mem, st, spans, count, NULL);
        default:
            memset(&fill, 0, sizeof(fill));
            fill.buffer = st->color_buffer;
            fill.bytes  = 2;
            fill.left   = (int) (value % 9);
            fill.top    = (int) ((value >> 4) % 9);
            fill.right  = fill.left + 3 + (int) ((value >> 8) % 20);
            fill.bottom = fill.top + 3 + (int) ((value >> 12) % 20);
            fill.value  = value >> 16;
            gfx3d_fill_memory(mem, &fill);
            return 0;
    }
}

/* A buffer of every other row, or every fourth, holds what a buffer of every row holds in the rows of its phase: a
   triangle, a line, a wide line, spans and a fill drawn into the buffer of each phase, colour and depth interleaved
   alike, store there just what the same draw stores into those rows of the whole buffer, dithered by the screen's
   rows, count the pixels of those rows alone, and leave the memory past the buffer's rows as it was. Such a buffer is
   not the buffer of every row or of another phase, and the rows its workers own are its own rows, every one of them
   working. */
static void
test_interleaved_rows(void)
{
    enum { W     = 32,
           ROWS  = 32,
           CROW  = W * 2,
           DEPTH = CROW * ROWS };
    static uint8_t       start[2 * DEPTH];
    static uint8_t       whole[2 * DEPTH];
    static uint8_t       part[2 * DEPTH];
    const gfx3d_memory_t wmem = { whole, sizeof(whole) };
    const gfx3d_memory_t pmem = { part, sizeof(part) };
    uint32_t             seed = 0x1234567;

    for (int n = 0; n < 400; n++) {
        const unsigned int log2  = 1 + ((n % 7) == 6);
        const int          kind  = n % 5;
        const uint32_t     value = next_random(&seed);
        gfx3d_fixed_span_t spans[12];
        gfx3d_vertex_t     v[3];
        gfx3d_state_t      st;
        unsigned int       counted = 0;
        unsigned int       covered;

        gfx3d_state_reset(&st);
        st.color_format        = GFX3D_FMT_RGB565;
        st.color_buffer.pitch  = CROW;
        st.depth_buffer.offset = DEPTH;
        st.depth_buffer.pitch  = CROW;
        st.depth_test          = (kind != 4);
        st.depth_write         = (kind != 4);
        st.depth_func          = GFX3D_CMP_LESS;
        st.gouraud             = 1;
        st.dither              = (n & 1) ? GFX3D_DITHER_FULL_RANGE : GFX3D_DITHER_NONE;
        st.clip_right          = W;
        st.clip_bottom         = ROWS;
        if (kind == 3) {
            st.span_color = (gfx3d_fixed_rule_t) { 16, 9, 8 };
            st.span_depth = (gfx3d_fixed_rule_t) { 12, 17, 16 };
        }
        for (int k = 0; k < 3; k++) {
            v[k]        = vertex((float) (next_random(&seed) % 40) - 4.0f, (float) (next_random(&seed) % 40) - 4.0f,
                                 (float) (next_random(&seed) % 1000) / 1000.0f, next_random(&seed));
            v[k].attr.r = (float) (next_random(&seed) % 256);
        }
        for (unsigned int i = 0; i < 12; i++) {
            spans[i].y = (int) (next_random(&seed) % ROWS);
            spans[i].x = (int) (next_random(&seed) % W) - 2;
            spans[i].n = (int) (next_random(&seed) % 20);
            spans[i].r = random_fixed(&seed);
            spans[i].g = random_fixed(&seed);
            spans[i].b = random_fixed(&seed);
            spans[i].a = random_fixed(&seed);
            spans[i].z = random_fixed(&seed);
        }
        for (size_t i = 0; i < sizeof(start); i++)
            start[i] = (uint8_t) next_random(&seed);
        memcpy(whole, start, sizeof(whole));
        covered = interleave_draw(&wmem, &st, kind, v, spans, 12, value);

        for (unsigned int phase = 0; phase < (1u << log2); phase++) {
            gfx3d_state_t own  = st;
            const int     held = ROWS >> log2;
            int           same = 1;

            own.color_buffer.log2_interleave = own.depth_buffer.log2_interleave = log2;
            own.color_buffer.phase = own.depth_buffer.phase = phase;
            memcpy(part, start, sizeof(part));
            for (int k = 0; k < held; k++) {
                memcpy(part + k * CROW, start + ((k << log2) + phase) * CROW, CROW);
                memcpy(part + DEPTH + k * CROW, start + DEPTH + ((k << log2) + phase) * CROW, CROW);
            }
            counted += interleave_draw(&pmem, &own, kind, v, spans, 12, value);
            for (int k = 0; k < held; k++)
                same = same && !memcmp(part + k * CROW, whole + ((k << log2) + phase) * CROW, CROW)
                    && !memcmp(part + DEPTH + k * CROW, whole + DEPTH + ((k << log2) + phase) * CROW, CROW);
            same = same && !memcmp(part + held * CROW, start + held * CROW, DEPTH - held * CROW)
                && !memcmp(part + DEPTH + held * CROW, start + DEPTH + held * CROW, DEPTH - held * CROW);
            if (!same) {
                fprintf(stderr, "interleaved rows %d: kind %d, every %u rows from %u, not the whole buffer's rows\n", n, kind,
                        1u << log2, phase);
                failures++;
                return;
            }
        }
        if (counted != covered) {
            fprintf(stderr, "interleaved rows %d: kind %d counts %u pixels, the whole buffer %u\n", n, kind, counted, covered);
            failures++;
            return;
        }
    }
    {
        const gfx3d_buffer_t b = { .offset = 100, .pitch = 64, .log2_interleave = 1, .phase = 1 };
        uint64_t             begin;
        uint64_t             end;
        gfx3d_buffer_t       other = b;
        gfx3d_vertex_t       v[3];
        gfx3d_state_t        st;
        unsigned int         owned[2];

        CHECK(gfx3d_address(&b, 3, 7, 2) == (100 + 3 * 64 + 6));
        CHECK(gfx3d_buffer_holds_row(&b, 7) && !gfx3d_buffer_holds_row(&b, 6));
        gfx3d_buffer_span(&b, 2, 0, 5, 31, 9, &begin, &end);
        CHECK((begin == (100 + 2 * 64)) && (end == (100 + 4 * 64 + 64)));
        other.phase = 0;
        CHECK(!gfx3d_same_buffer(&b, &other));
        other.phase           = 1;
        other.log2_interleave = 2;
        CHECK(!gfx3d_same_buffer(&b, &other));

        /* two workers share a card's rows: each owns every other row the buffer holds */
        gfx3d_state_reset(&st);
        st.color_format       = GFX3D_FMT_RGB565;
        st.color_buffer       = b;
        st.color_buffer.pitch = CROW;
        st.clip_right         = W;
        st.clip_bottom        = ROWS;
        v[0]                  = vertex(0.0f, 0.0f, 0.5f, 0);
        v[1]                  = vertex((float) W, 0.0f, 0.5f, 0);
        v[2]                  = vertex(0.0f, (float) ROWS, 0.5f, 0);
        for (unsigned int row = 0; row < 2; row++)
            owned[row] = gfx3d_draw_triangle_rows(&pmem, &st, &v[0], &v[1], &v[2], 0.5f, row, 2, NULL, NULL);
        CHECK(owned[0] && owned[1]);
        CHECK((owned[0] + owned[1]) == gfx3d_draw_triangle(&pmem, &st, &v[0], &v[1], &v[2], 0.5f));
    }
}

/* Spans draw their sums as the state's rules read them: a channel bits 24:16, 0 where bit 8 of it is set, depth bits
   28:12, 0 where bit 16 of it is set, the sums stepped to second order from the span's first pixel, through the depth
   test, clip and clip rectangles, in the order given; random spans against the words of the rules, in memory and
   through renderers of one and of four threads after a triangle, what they cover counted. */
static void
test_spans_read_their_sums(void)
{
    static uint8_t     expected[sizeof(vram)];
    static uint8_t     depth0[16 * 2 * HEIGHT];
    gfx3d_fixed_span_t spans[24];
    uint32_t           seed = 5;
    gfx3d_state_t      st;

    for (int n = 0; n < 400; n++) {
        unsigned int count   = 1 + next_random(&seed) % 24;
        unsigned int covered = 0;
        unsigned int pixels;

        span_state(&st);
        st.clip_left    = (n % 3) ? 0 : 2;
        st.clip_top     = (n % 3) ? 0 : 3;
        st.clip_right   = (n % 3) ? 16 : 13;
        st.clip_bottom  = (n % 3) ? HEIGHT : 29;
        st.clip_rects   = (n % 4) ? 0 : 2;
        st.clip_rect[0] = (gfx3d_clip_rect_t) { .left = 1, .top = 2, .right = 12, .bottom = 30 };
        st.clip_rect[1] = (gfx3d_clip_rect_t) { .left = 5, .top = 6, .right = 9, .bottom = 20, .exclude = 1 };
        for (unsigned int i = 0; i < 24; i++) {
            spans[i].y = (int) (next_random(&seed) % (HEIGHT + 4)) - 2;
            spans[i].x = (int) (next_random(&seed) % 24) - 4;
            spans[i].n = (int) (next_random(&seed) % 22) - 1;
            spans[i].r = random_fixed(&seed);
            spans[i].g = random_fixed(&seed);
            spans[i].b = random_fixed(&seed);
            spans[i].a = random_fixed(&seed);
            spans[i].z = random_fixed(&seed);
        }
        for (size_t i = 0; i < sizeof(depth0); i++)
            depth0[i] = (uint8_t) next_random(&seed);

        /* the words of the rules */
        memset(expected, 0, sizeof(expected));
        memcpy(expected + st.depth_buffer.offset, depth0, sizeof(depth0));
        for (unsigned int i = 0; i < count; i++)
            for (int k = 0; k < spans[i].n; k++) {
                const int x = spans[i].x + k;
                const int y = spans[i].y;
                uint8_t  *c;
                uint8_t  *d;
                uint32_t  z;

                if (!ref_clipped_in(&st, x, y))
                    continue;
                covered++;
                c = &expected[y * 64 + x * 4];
                d = &expected[st.depth_buffer.offset + y * 32 + x * 2];
                z = ref_rage_field(ref_fixed_at(&spans[i].z, k), 12, 17);
                if (z >= (uint32_t) (d[0] | (d[1] << 8)))
                    continue;
                c[0] = (uint8_t) ref_rage_field(ref_fixed_at(&spans[i].b, k), 16, 9);
                c[1] = (uint8_t) ref_rage_field(ref_fixed_at(&spans[i].g, k), 16, 9);
                c[2] = (uint8_t) ref_rage_field(ref_fixed_at(&spans[i].r, k), 16, 9);
                c[3] = (uint8_t) ref_rage_field(ref_fixed_at(&spans[i].a, k), 16, 9);
                d[0] = (uint8_t) z;
                d[1] = (uint8_t) (z >> 8);
            }

        memset(vram, 0, sizeof(vram));
        memcpy(vram + st.depth_buffer.offset, depth0, sizeof(depth0));
        pixels = gfx3d_draw_fixed_spans(&mem, &st, spans, count, NULL);
        if (memcmp(vram, expected, sizeof(vram)) || (pixels != covered)) {
            fprintf(stderr, "spans %d: not as the rules read them (%u pixels, %u covered)\n", n, pixels, covered);
            failures++;
            return;
        }
    }

    /* through renderers, after a triangle a batch holds */
    {
        const gfx3d_vertex_t t[3] = { vertex(1, 1, 0.25f, 0xff00ff00), vertex(15, 4, 0.25f, 0xffff0000), vertex(3, 29, 0.25f, 0xff0000ff) };
        gfx3d_state_t        tri;

        span_state(&tri);
        tri.span_color = (gfx3d_fixed_rule_t) { 0, 0, 0 };
        tri.span_depth = (gfx3d_fixed_rule_t) { 0, 0, 0 };
        memset(vram, 0xff, sizeof(vram));
        gfx3d_draw_triangle(&mem, &tri, &t[0], &t[1], &t[2], 0.5f);
        gfx3d_draw_fixed_spans(&mem, &st, spans, 24, NULL);
        memcpy(expected, vram, sizeof(vram));
        for (int threads = 1; threads <= 4; threads += 3) {
            gfx3d_renderer_t *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
            gfx3d_coverage_t  c;

            CHECK(renderer != NULL);
            if (!renderer)
                return;
            gfx3d_renderer_set_threads(renderer, threads);
            gfx3d_renderer_set_coverage(renderer, 1);
            memset(vram, 0xff, sizeof(vram));
            gfx3d_draw(renderer, &tri, &t[0], &t[1], &t[2], 0.5f);
            c = gfx3d_draw_spans(renderer, &st, spans, 24, NULL);
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
            CHECK(c.fragments == gfx3d_draw_fixed_spans(&mem, &st, spans, 24, NULL));
            gfx3d_renderer_close(renderer);
        }
    }
}

/* A span of even sums draws what a flat triangle of its colour draws over its pixels: one pipeline after the pixel's
   inputs, through blend, destination key, alpha test, colour operation, write mask, fog and dither. */
static void
test_spans_share_the_pixel_pipeline(void)
{
    static uint8_t dest[sizeof(vram)];
    static uint8_t drawn[sizeof(vram)];
    uint32_t       seed = 8;

    for (size_t i = 0; i < sizeof(dest); i++)
        dest[i] = (uint8_t) next_random(&seed);
    for (int variant = 0; variant < 7; variant++) {
        gfx3d_state_t st;

        state_rgb565(&st);
        st.gouraud = 0;
        switch (variant) {
            case 1:
                st.blend     = 1;
                st.blend_src = GFX3D_BLEND_SRC_ALPHA;
                st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
                break;
            case 2:
                st.dest_key.mode = GFX3D_KEY_EQUAL;
                st.dest_key.mask = 0x0000f800;
                st.dest_key.key  = dest[0] << 8;
                break;
            case 3:
                st.alpha_test = 1;
                st.alpha_func = GFX3D_CMP_GREATER;
                st.alpha_ref  = 0x80;
                break;
            case 4:
                st.color_op         = GFX3D_COLOR_INVERT;
                st.color_write_mask = 0x00f0f0f0;
                break;
            case 5:
                st.fog       = 1;
                st.fog_color = 0x00c08040;
                break;
            case 6:
                st.dither        = GFX3D_DITHER_TRUNCATED;
                st.dither_matrix = GFX3D_DITHER_4X4;
                break;
        }
        for (int span = 0; span < 2; span++) {
            uint32_t colors = 100 + (uint32_t) variant; /* the same colours for both */

            memcpy(vram, dest, sizeof(vram));
            for (int y = 1; y < HEIGHT - 1; y++) {
                const uint32_t argb = next_random(&colors) * 2654435761u;
                const int      x    = y % 5;
                const int      n    = 6 + (y * 7) % 20;

                if (span) {
                    gfx3d_state_t      sp = st;
                    gfx3d_fixed_span_t s;

                    memset(&s, 0, sizeof(s));
                    sp.span_color = (gfx3d_fixed_rule_t) { 16, 9, 8 };
                    s.y           = y;
                    s.x           = x;
                    s.n           = n;
                    s.a.at        = (int64_t) (argb >> 24) << 16;
                    s.r.at        = (int64_t) ((argb >> 16) & 0xff) << 16;
                    s.g.at        = (int64_t) ((argb >> 8) & 0xff) << 16;
                    s.b.at        = (int64_t) (argb & 0xff) << 16;
                    gfx3d_draw_fixed_spans(&mem, &sp, &s, 1, NULL);
                } else {
                    const gfx3d_vertex_t v[4] = { vertex((float) x, (float) y, 0, argb), vertex((float) (x + n), (float) y, 0, argb),
                                                  vertex((float) x, (float) (y + 1), 0, argb),
                                                  vertex((float) (x + n), (float) (y + 1), 0, argb) };

                    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
                    gfx3d_draw_triangle(&mem, &st, &v[1], &v[3], &v[2], 0.5f);
                }
            }
            if (!span)
                memcpy(drawn, vram, sizeof(vram));
            else if (memcmp(vram, drawn, sizeof(vram))) {
                fprintf(stderr, "spans: variant %d draws other than a flat triangle\n", variant);
                failures++;
            }
        }
    }
}

/* The 3D Rage's texture as its rows sample it, transcribed from its row code: ARGB8888 levels from base[l], 2^(pitch_log2
   - l) texels a row and 2^(height_log2 - l) rows, a texel of level l 2^(shift + l) units of S and T; TEX_BLEND_FCN fcn,
   BILINEAR_TEX_EN, MIP_MAP_DISABLE, NEAREST_TEX_VIS, and the texel key EQUAL on the masked colour. */
typedef struct gt_texture_t {
    const uint8_t *mem;
    uint32_t       base[11];
    int            pitch_log2;
    int            height_log2;
    int            shift;
    int            max_lod;
    unsigned int   fcn;
    int            bilinear_en;
    int            mip_disable;
    int            nearest_vis;
    int            keyed;
    uint32_t       key;
    uint32_t       key_mask;
} gt_texture_t;

typedef struct gt_texel_t {
    uint32_t argb;
    int      nearest_inhibits;
    int      any_inhibits;
} gt_texel_t;

static uint64_t
gt_abs(int64_t v)
{
    return (v < 0) ? (uint64_t) -v : (uint64_t) v;
}

static uint32_t
gt_lerp_texel(uint32_t a, uint32_t b, unsigned int f)
{
    const uint32_t rb = ((a & 0x00ff00ff) * (256 - f) + (b & 0x00ff00ff) * f + 0x00800080) >> 8;
    const uint32_t ag = (((a >> 8) & 0x00ff00ff) * (256 - f) + ((b >> 8) & 0x00ff00ff) * f + 0x00800080) >> 8;

    return (rb & 0x00ff00ff) | ((ag & 0x00ff00ff) << 8);
}

static uint32_t
gt_lerp255(uint32_t a, uint32_t b, unsigned int t)
{
    uint32_t out = 0;

    for (int sh = 0; sh < 32; sh += 8)
        out |= ((((a >> sh) & 0xff) * (255 - t) + ((b >> sh) & 0xff) * t + 127) / 255) << sh;
    return out;
}

static gt_texel_t
gt_sample_map(const gt_texture_t *g, int lod, int bilinear, int64_t s, int64_t t)
{
    const int  shift = g->shift + lod;
    const int  wlog  = (g->pitch_log2 > lod) ? (g->pitch_log2 - lod) : 0;
    const int  hlog  = (g->height_log2 > lod) ? (g->height_log2 - lod) : 0;
    const int  wmask = (1 << wlog) - 1;
    const int  hmask = (1 << hlog) - 1;
    uint32_t   c[4];
    int        inh[4];
    int        u;
    int        v;
    gt_texel_t r;

    if (bilinear) {
        s -= (int64_t) 1 << (shift - 1);
        t -= (int64_t) 1 << (shift - 1);
    }
    u = (int) (s >> shift) & wmask;
    v = (int) (t >> shift) & hmask;
    for (int i = 0; i < (bilinear ? 4 : 1); i++) {
        const int      x = (u + (i & 1)) & wmask;
        const int      y = (v + (i >> 1)) & hmask;
        const uint8_t *b = g->mem + g->base[lod] + ((uint32_t) y * (wmask + 1) + (uint32_t) x) * 4;

        c[i]   = (uint32_t) b[0] | ((uint32_t) b[1] << 8) | ((uint32_t) b[2] << 16) | ((uint32_t) b[3] << 24);
        inh[i] = g->keyed && ((c[i] & g->key_mask) == g->key);
    }
    if (!bilinear) {
        r.argb             = c[0];
        r.nearest_inhibits = r.any_inhibits = inh[0];
        return r;
    }
    {
        const unsigned int fu = (unsigned int) (s >> (shift - 8)) & 255;
        const unsigned int fv = (unsigned int) (t >> (shift - 8)) & 255;

        r.argb             = gt_lerp_texel(gt_lerp_texel(c[0], c[1], fu), gt_lerp_texel(c[2], c[3], fu), fv);
        r.any_inhibits     = inh[0] || inh[1] || inh[2] || inh[3];
        r.nearest_inhibits = inh[((fv >= 128) ? 2 : 0) + (fu >= 128)];
    }
    return r;
}

/* The texel at S, T with their derivatives, as the 3D Rage samples it; 0 where it draws no pixel. */
static int
gt_sample(const gt_texture_t *g, int64_t s, int64_t t, int64_t dsdx, int64_t dtdx, int64_t dsdy, int64_t dtdy, uint32_t *argb)
{
    uint64_t   rho   = gt_abs(dsdx);
    uint64_t   scale = (uint64_t) 1 << g->shift;
    int        minifying;
    int        filter; /* 0 none, 1 nearest, 2 bilinear */
    gt_texel_t texel;

    rho       = (gt_abs(dtdx) > rho) ? gt_abs(dtdx) : rho;
    rho       = (gt_abs(dsdy) > rho) ? gt_abs(dsdy) : rho;
    rho       = (gt_abs(dtdy) > rho) ? gt_abs(dtdy) : rho;
    minifying = rho > scale;
    if (!minifying)
        filter = g->bilinear_en ? 2 : (((g->fcn == 2) || (g->fcn == 3)) ? 0 : 1);
    else
        filter = ((g->fcn == 2) || (g->fcn == 3)) ? 2 : 1;
    if (!filter)
        return 0;
    if (!minifying || g->mip_disable)
        texel = gt_sample_map(g, 0, filter == 2, s, t);
    else {
        int floor_lod = 0;
        int fraction  = 0;
        int nearest;

        while ((floor_lod < g->max_lod) && (rho >= (scale * 2))) {
            scale *= 2;
            floor_lod++;
        }
        if ((floor_lod < g->max_lod) && (rho > scale)) {
            fraction = (int) (((rho - scale) * 255 + scale / 2) / scale);
            fraction = (fraction > 255) ? 255 : fraction;
        }
        nearest = floor_lod + ((fraction >= 106) && (floor_lod < g->max_lod));
        if ((g->fcn == 1) && (floor_lod < g->max_lod)) {
            const gt_texel_t a = gt_sample_map(g, floor_lod, 0, s, t);
            const gt_texel_t b = gt_sample_map(g, floor_lod + 1, 0, s, t);

            texel.argb             = gt_lerp255(a.argb, b.argb, (unsigned int) fraction);
            texel.any_inhibits     = a.any_inhibits || b.any_inhibits;
            texel.nearest_inhibits = (nearest == floor_lod) ? a.nearest_inhibits : b.nearest_inhibits;
        } else if (g->fcn == 2)
            texel = gt_sample_map(g, nearest, 1, s, t);
        else if (g->fcn == 3) {
            int      other = (nearest == floor_lod) ? (floor_lod + 1) : floor_lod;
            uint32_t alpha = (nearest == floor_lod) ? (uint32_t) fraction : (uint32_t) (255 - fraction);

            other      = (other > g->max_lod) ? g->max_lod : other;
            texel      = gt_sample_map(g, other, 1, s, t);
            texel.argb = (texel.argb & 0x00ffffff) | (alpha << 24);
        } else
            texel = gt_sample_map(g, nearest, 0, s, t);
    }
    if (g->nearest_vis ? texel.nearest_inhibits : texel.any_inhibits)
        return 0;
    *argb = texel.argb;
    return 1;
}

/* The gfx3d texture of the 3D Rage's. */
static void
gt_texture_of(const gt_texture_t *g, gfx3d_texture_t *tex)
{
    const int fcn23 = (g->fcn == 2) || (g->fcn == 3);

    gfx3d_texture_reset(tex);
    tex->format           = GFX3D_FMT_ARGB8888;
    tex->log2_width       = (unsigned int) g->pitch_log2;
    tex->log2_height      = (unsigned int) g->height_log2;
    tex->levels           = (unsigned int) g->max_lod + 1;
    tex->span_coord_shift = (unsigned int) g->shift;
    tex->lod_rule         = GFX3D_LOD_MAX_DERIVATIVE;
    tex->filter_rule      = GFX3D_FILTER_RULE_CELLS;
    tex->mag_filter       = g->bilinear_en ? GFX3D_FILTER_LINEAR : (fcn23 ? GFX3D_FILTER_DISCARD : GFX3D_FILTER_NEAREST);
    tex->min_filter       = fcn23 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    tex->mip_filter       = g->mip_disable ? GFX3D_MIP_NONE
                                           : ((g->fcn == 1) ? GFX3D_MIP_LINEAR : ((g->fcn == 3) ? GFX3D_MIP_OTHER_ALPHA : GFX3D_MIP_NEAREST));
    tex->key_nearest      = g->nearest_vis;
    tex->key_rule         = GFX3D_KEY_RULE_ANY;
    if (g->keyed) {
        tex->key[0].func = GFX3D_CMP_EQUAL;
        tex->key[0].mask = g->key_mask;
        tex->key[0].key  = g->key;
    }
    for (int l = 0; l <= g->max_lod; l++)
        tex->level_offset[l] = g->base[l];
}

/* A derivative of S or T either way, below 2^(shift + k) for k from -1 to two levels past the last, exactly a power of
   two at times, where the level and the filter change. */
static int64_t
gt_derivative(uint32_t *seed, int shift, int max_lod)
{
    const int k = shift - 1 + (int) (next_random(seed) % (unsigned int) (max_lod + 3));
    int64_t   d;

    if ((next_random(seed) % 6) == 0)
        d = (int64_t) 1 << k;
    else
        d = (int64_t) ((((uint64_t) next_random(seed) << 24) ^ next_random(seed)) % ((uint64_t) 1 << (k + 1)));
    return (next_random(seed) & 1) ? -d : d;
}

/* A sum of a span from at, by a derivative, changing by up to 2^(bits2 - 1) either way a pixel. */
static gfx3d_fixed_t
gt_sum(uint32_t *seed, int64_t at, int64_t step, int bits2)
{
    gfx3d_fixed_t f;

    f.at    = at;
    f.step  = step;
    f.step2 = bits2 ? (((int64_t) next_random(seed) % ((int64_t) 1 << bits2)) - ((int64_t) 1 << (bits2 - 1))) : 0;
    return f;
}

/* Whether a span of 16 pixels on row y of the 3D Rage's texture draws as the 3D Rage samples it. */
static int
gt_span_draws_alike(const gt_texture_t *g, const gfx3d_memory_t *tmem, const gfx3d_fixed_span_t *sp)
{
    static uint8_t     expected[16 * 4 * HEIGHT];
    gfx3d_fixed_span_t q = *sp;
    gfx3d_state_t      st;

    span_state(&st);
    st.depth_test       = 0;
    st.textures         = 1;
    st.texture_function = GFX3D_TEX_REPLACE;
    gt_texture_of(g, &st.texture[0]);
    st.texture[0].memory = tmem;
    memset(expected, 0, sizeof(expected));
    for (int x = 0; x < sp->n; x++) {
        uint32_t argb;

        if (gt_sample(g, q.s.at, q.t.at, q.s.step, q.t.step, q.sy.at, q.ty.at, &argb))
            memcpy(&expected[sp->y * 64 + (sp->x + x) * 4], &argb, 4);
        q.s.at += q.s.step;
        q.s.step += q.s.step2;
        q.t.at += q.t.step;
        q.t.step += q.t.step2;
        q.sy.at += q.sy.step;
        q.ty.at += q.ty.step;
    }
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_fixed_spans(&mem, &st, sp, 1, NULL);
    return !memcmp(vram, expected, sizeof(expected));
}

/* A textured span samples as the 3D Rage does: its level of detail from the largest derivative, its filter by
   minification and TEX_BLEND_FCN (magnified without BILINEAR_TEX_EN, FCN 2 and 3 draw nothing), FCN 1's nearest texels
   of two levels in 255ths, FCN 2's 2x2 filter in the nearest level, FCN 3's in the other level with the distance as
   alpha, the texel key on the nearest texel or on any read; random textures, coordinates and derivatives against the
   3D Rage's own sampling, transcribed, and FCN 1 at a fraction of 0, whose second level's keys still count. */
static void
test_spans_sample_as_the_3d_rage(void)
{
    static uint8_t       texels[1 << 16];
    const gfx3d_memory_t tmem = { texels, sizeof(texels) };
    uint32_t             seed = 17;
    uint32_t             colors[4];
    gt_texture_t         g;
    gfx3d_fixed_span_t   sp;

    for (int i = 0; i < 4; i++)
        colors[i] = next_random(&seed) * 2654435761u;
    for (size_t i = 0; i < sizeof(texels); i += 4) { /* of four colours, so that keys match */
        const uint32_t argb = (next_random(&seed) << 24) | (colors[next_random(&seed) % 4] & 0x00ffffff);

        memcpy(&texels[i], &argb, 4);
    }
    for (int n = 0; n < 6000; n++) {
        int      size_log2;
        uint32_t at = 0;

        memset(&g, 0, sizeof(g));
        g.mem         = texels;
        g.pitch_log2  = (int) (next_random(&seed) % 6);
        g.height_log2 = (int) (next_random(&seed) % 6);
        size_log2     = (int) (next_random(&seed) % 6);
        g.shift       = 26 - size_log2;
        g.max_lod     = (int) (next_random(&seed) % (size_log2 + 1));
        g.fcn         = next_random(&seed) & 3;
        g.bilinear_en = next_random(&seed) & 1;
        g.mip_disable = (next_random(&seed) % 4) == 0;
        g.nearest_vis = next_random(&seed) & 1;
        g.keyed       = (next_random(&seed) % 3) == 0;
        g.key_mask    = 0x00f0f0f0;
        g.key         = colors[next_random(&seed) % 4] & g.key_mask;
        for (int l = 0; l <= g.max_lod; l++) {
            const int w = (g.pitch_log2 > l) ? (g.pitch_log2 - l) : 0;
            const int h = (g.height_log2 > l) ? (g.height_log2 - l) : 0;

            g.base[l] = at;
            at += (4u << (w + h)) + 4 * (next_random(&seed) % 8);
        }
        memset(&sp, 0, sizeof(sp));
        sp.y  = (int) (next_random(&seed) % HEIGHT);
        sp.n  = 16;
        sp.s  = gt_sum(&seed, ((int64_t) next_random(&seed) << 7) - ((int64_t) 1 << 30), gt_derivative(&seed, g.shift, g.max_lod), (n % 2) ? 0 : (g.shift - 4));
        sp.t  = gt_sum(&seed, ((int64_t) next_random(&seed) << 7) - ((int64_t) 1 << 30), gt_derivative(&seed, g.shift, g.max_lod), (n % 3) ? 0 : (g.shift - 4));
        sp.sy = gt_sum(&seed, gt_derivative(&seed, g.shift, g.max_lod), gt_derivative(&seed, g.shift - 6, 0), 0);
        sp.ty = gt_sum(&seed, gt_derivative(&seed, g.shift, g.max_lod), 0, 0);
        if (!gt_span_draws_alike(&g, &tmem, &sp)) {
            fprintf(stderr, "spans: texture %d (FCN %u, bilinear %d, mip off %d, %d levels, shift %d) not as the 3D Rage samples\n", n,
                    g.fcn, g.bilinear_en, g.mip_disable, g.max_lod + 1, g.shift);
            failures++;
            return;
        }
    }

    /* FCN 1 at rho 2^(shift + 1): levels 1 and 2 at a fraction of 0, level 2's texel keyed */
    {
        static const uint32_t level_color[3] = { 0xff112233, 0xff112233, 0xff445566 };
        static uint8_t        own[128];
        const gfx3d_memory_t  omem = { own, sizeof(own) };

        memset(&g, 0, sizeof(g));
        g.mem         = own;
        g.pitch_log2  = 2;
        g.height_log2 = 2;
        g.shift       = 24;
        g.max_lod     = 2;
        g.fcn         = 1;
        g.keyed       = 1;
        g.key_mask    = 0x00f0f0f0;
        g.key         = 0x00405060;
        g.base[1]     = 64;
        g.base[2]     = 80;
        for (int l = 0; l < 3; l++)
            for (uint32_t i = 0; i < (16u >> (2 * l)); i++)
                memcpy(&own[g.base[l] + i * 4], &level_color[l], 4);
        memset(&sp, 0, sizeof(sp));
        sp.y      = 5;
        sp.n      = 16;
        sp.s.step = (int64_t) 1 << 25;
        CHECK(gt_span_draws_alike(&g, &omem, &sp));
        for (int x = 0; x < 16; x++)
            CHECK(!vram[5 * 64 + x * 4 + 3]); /* nothing drawn */
    }
}

/* A span state's texel alpha mask reads the nearest texel's low alpha bit, or with span_mask_filtered the filtered
   texel's: a bilinear sweep between a texel with the bit clear and one with it set, cut where it reads clear. */
static void
test_span_alpha_mask(void)
{
    static const uint32_t texel[2] = { 0xfe204060, 0x01a0c0e0 };
    static uint8_t        texels[64];
    const gfx3d_memory_t  tmem = { texels, sizeof(texels) };

    memcpy(texels, texel, sizeof(texel));
    for (int filtered = 0; filtered < 2; filtered++) {
        gfx3d_state_t      st;
        gfx3d_fixed_span_t sp;
        int                ok = 1;

        span_state(&st);
        st.depth_test         = 0;
        st.textures           = 1;
        st.texture_function   = GFX3D_TEX_REPLACE;
        st.texel_alpha_mask   = GFX3D_TEXEL_ALPHA_CUT;
        st.span_mask_filtered = filtered;
        gfx3d_texture_reset(&st.texture[0]);
        st.texture[0].format           = GFX3D_FMT_ARGB8888;
        st.texture[0].log2_width       = 1;
        st.texture[0].levels           = 1;
        st.texture[0].span_coord_shift = 16;
        st.texture[0].lod_rule         = GFX3D_LOD_MAX_DERIVATIVE;
        st.texture[0].filter_rule      = GFX3D_FILTER_RULE_CELLS;
        st.texture[0].mag_filter       = GFX3D_FILTER_LINEAR;
        st.texture[0].memory           = &tmem;
        memset(&sp, 0, sizeof(sp));
        sp.y      = 3;
        sp.n      = 16;
        sp.a.at   = (int64_t) 0x55 << 16;
        sp.s.at   = (int64_t) 1 << 15; /* texel 0's centre, then a sixteenth of a texel a pixel */
        sp.s.step = (int64_t) 1 << 12;
        memset(vram, 0, sizeof(vram));
        gfx3d_draw_fixed_spans(&mem, &st, &sp, 1, NULL);
        for (int x = 0; x < 16; x++) {
            const uint32_t f     = (uint32_t) x * 16; /* 256ths of the way to texel 1 */
            const uint32_t blend = gt_lerp_texel(texel[0], texel[1], f);
            const uint32_t reads = filtered ? blend : texel[f >= 128];
            const uint32_t want  = ((reads >> 24) & 1) ? ((blend & 0xffffff) | 0x55000000u) : 0;
            uint32_t       drawn;

            memcpy(&drawn, &vram[3 * 64 + x * 4], 4);
            ok = ok && (drawn == want);
        }
        if (!ok) {
            fprintf(stderr, "spans: the texel alpha mask (filtered %d) reads another texel\n", filtered);
            failures++;
        }
    }
}

/* The 3D Rage's reduction of a pixel to its destination, transcribed from its row code (mach64_3d_pack and
   mach64_3d_write_dst), with its X error diffusion's state: SCALE_3D_CNTL's DITHER_EN, SCALE_DITHER, DITHER_INIT,
   ROUND_EN and RED_DITHER_MAX, and whether it blends (ALPHA_FOG_BLEND). */
#define GT_DITHER_EN      1
#define GT_SCALE_DITHER   2
#define GT_DITHER_INIT    4
#define GT_ROUND_EN       8
#define GT_RED_DITHER_MAX 16
#define GT_BLEND          32

typedef struct gt_dither_t {
    int valid;
    int y;
    int err[3];
} gt_dither_t;

static int
gt_quantize(gt_dither_t *d, unsigned int cntl, int v, int bits, int ch, int x, int y)
{
    static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    const int            drop      = 8 - bits;
    const int            max       = (1 << bits) - 1;
    int                  q;

    if ((cntl & GT_DITHER_EN) && (cntl & GT_SCALE_DITHER))
        q = (v + (bayer[((y & 3) << 2) | (x & 3)] * ((1 << drop) - 1) + 7) / 15) >> drop;
    else if (cntl & GT_DITHER_EN) {
        int a = v + d->err[ch];

        a          = (a < 0) ? 0 : ((a > 255) ? 255 : a);
        q          = a >> drop;
        q          = (q > max) ? max : q;
        d->err[ch] = a - (q * 255 + max / 2) / max;
    } else if (cntl & GT_ROUND_EN)
        q = (v + (1 << (drop - 1))) >> drop;
    else
        q = v >> drop;
    return (q > max) ? max : q;
}

static uint32_t
gt_pack(gt_dither_t *d, unsigned int cntl, int format, uint32_t argb, int x, int y)
{
    const int a = (int) (argb >> 24);
    const int r = (int) ((argb >> 16) & 0xff);
    const int g = (int) ((argb >> 8) & 0xff);
    const int b = (int) (argb & 0xff);
    int       qr;

    if (!(cntl & GT_DITHER_EN))
        d->valid = 0;
    else if (!(cntl & GT_SCALE_DITHER)) {
        if (!d->valid) {
            d->valid  = 1;
            d->y      = y;
            d->err[0] = d->err[1] = d->err[2] = 0;
        } else if (y != d->y) {
            if (cntl & GT_DITHER_INIT)
                d->err[0] = d->err[1] = d->err[2] = 0;
            d->y = y;
        }
    }
    switch (format) {
        case 3:
            qr = gt_quantize(d, cntl, r, 5, 0, x, y);
            return ((a >= 128) ? 0x8000u : 0) | ((uint32_t) qr << 10) | ((uint32_t) gt_quantize(d, cntl, g, 5, 1, x, y) << 5)
                | (uint32_t) gt_quantize(d, cntl, b, 5, 2, x, y);
        case 4:
            qr = gt_quantize(d, cntl, r, 5, 0, x, y);
            return ((uint32_t) qr << 11) | ((uint32_t) gt_quantize(d, cntl, g, 6, 1, x, y) << 5) | (uint32_t) gt_quantize(d, cntl, b, 5, 2, x, y);
        case 7:
            qr = gt_quantize(d, cntl, r, 3, 0, x, y) & 7;
            {
                const int qg = gt_quantize(d, cntl, g, 3, 1, x, y);
                const int qb = gt_quantize(d, cntl, b, 2, 2, x, y);

                if ((cntl & GT_DITHER_EN) && (cntl & GT_RED_DITHER_MAX) && (qr > 6))
                    qr = 6;
                return ((uint32_t) qr << 5) | ((uint32_t) qg << 2) | (uint32_t) qb;
            }
        case 15:
            qr = gt_quantize(d, cntl, r, 4, 0, x, y);
            return ((uint32_t) (a >> 4) << 12) | ((uint32_t) qr << 8) | ((uint32_t) gt_quantize(d, cntl, g, 4, 1, x, y) << 4)
                | (uint32_t) gt_quantize(d, cntl, b, 4, 2, x, y);
        default:
            return argb;
    }
}

/* The gfx3d format of a 3D Rage destination type, and its bytes. */
static gfx3d_format_t
gt_format(int format)
{
    switch (format) {
        case 3:
            return GFX3D_FMT_ARGB1555;
        case 4:
            return GFX3D_FMT_RGB565;
        case 7:
            return GFX3D_FMT_RGB332;
        case 15:
            return GFX3D_FMT_ARGB4444;
        default:
            return GFX3D_FMT_ARGB8888;
    }
}

/* Spans reduce their pixels as the 3D Rage does: its table's dither (GFX3D_DITHER_FIFTEENTHS), its X error diffusion
   carried across spans and draws, from no error at a new row under DITHER_INIT and ended by a draw that does not
   dither, RED_DITHER_MAX on RGB332, rounding, and a blended channel of 15 and 16 bits equal to the destination's
   keeping its bits under the table's dither; a constant colour in place of the engine's, as DP_SRC puts one, written
   as it is while the engine's colour is reduced all the same, carrying the diffusion on; random draws of random spans
   against the 3D Rage's own reduction, transcribed. */
static void
test_spans_pack_as_the_3d_rage(void)
{
    static const int     formats[5] = { 3, 4, 7, 15, 6 };
    static uint8_t       expected[sizeof(vram)];
    gfx3d_dither_carry_t carry;
    gt_dither_t          gt;
    uint32_t             seed = 23;

    memset(&carry, 0, sizeof(carry));
    memset(&gt, 0, sizeof(gt));
    for (size_t i = 0; i < sizeof(vram); i++)
        vram[i] = expected[i] = (uint8_t) next_random(&seed);
    for (int n = 0; n < 4000; n++) {
        const int          format = formats[next_random(&seed) % 5];
        const unsigned int bpp    = gfx3d_bytes_per_pixel(gt_format(format));
        const unsigned int cntl   = next_random(&seed) & 63;
        const int          alpha  = next_random(&seed) & 1; /* SRC_ALPHA, INV_SRC_ALPHA; else ONE, ONE */
        const int          dp     = (next_random(&seed) % 6) == 0; /* DP_SRC's constant colour */
        const uint32_t     dp_clr = next_random(&seed) * 2654435761u;
        gfx3d_fixed_span_t spans[3];
        const unsigned int count = 1 + next_random(&seed) % 3;
        gfx3d_state_t      st;

        span_state(&st);
        st.color_format       = gt_format(format);
        st.color_buffer.pitch = 16 * bpp;
        st.depth_test         = 0;
        st.depth_write        = 0;
        if (cntl & GT_BLEND) {
            st.blend            = 1;
            st.blend_arithmetic = GFX3D_BLEND_SUM_ONCE;
            st.blend_src        = alpha ? GFX3D_BLEND_SRC_ALPHA : GFX3D_BLEND_ONE;
            st.blend_dst        = alpha ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_ONE;
        }
        if ((cntl & GT_DITHER_EN) && (cntl & GT_SCALE_DITHER))
            st.dither = GFX3D_DITHER_FIFTEENTHS;
        st.span_diffuse           = (cntl & GT_DITHER_EN) && !(cntl & GT_SCALE_DITHER);
        st.span_diffuse_row_reset = (cntl & GT_DITHER_INIT) != 0;
        st.round                  = !(cntl & GT_DITHER_EN) && (cntl & GT_ROUND_EN);
        st.dither_red_max         = ((format == 7) && (cntl & GT_DITHER_EN) && (cntl & GT_RED_DITHER_MAX)) ? 6 : 0;
        st.span_keep_equal        = (cntl & GT_BLEND) && ((format == 3) || (format == 4)) && (cntl & GT_DITHER_EN) && (cntl & GT_SCALE_DITHER);
        st.color_constant         = dp;
        st.constant_color         = dp_clr;
        for (unsigned int i = 0; i < count; i++) {
            memset(&spans[i], 0, sizeof(spans[i]));
            spans[i].y      = (int) (next_random(&seed) % 4); /* rows repeat and change */
            spans[i].x      = (int) (next_random(&seed) % 8);
            spans[i].n      = 1 + (int) (next_random(&seed) % 8);
            spans[i].r.at   = (int64_t) (next_random(&seed) % 256) << 16;
            spans[i].g.at   = (int64_t) (next_random(&seed) % 256) << 16;
            spans[i].b.at   = (int64_t) (next_random(&seed) % 256) << 16;
            spans[i].a.at   = (int64_t) (next_random(&seed) % 256) << 16;
            spans[i].r.step = (int64_t) (next_random(&seed) % 4096) - 2048;
            spans[i].g.step = (int64_t) (next_random(&seed) % 4096) - 2048;
            spans[i].b.step = (int64_t) (next_random(&seed) % 4096) - 2048;
        }

        /* the 3D Rage's */
        for (unsigned int i = 0; i < count; i++) {
            gfx3d_fixed_span_t q = spans[i];

            for (int k = 0; k < q.n; k++) {
                const int      x   = q.x + k;
                uint8_t       *px  = &expected[q.y * 16 * bpp + x * bpp];
                const uint32_t old = gfx3d_load_le(px, bpp);
                uint32_t       c   = (ref_rage_field(q.a.at, 16, 9) << 24) | (ref_rage_field(q.r.at, 16, 9) << 16)
                    | (ref_rage_field(q.g.at, 16, 9) << 8) | ref_rage_field(q.b.at, 16, 9);
                uint32_t raw;

                if (cntl & GT_BLEND) {
                    const uint32_t d  = gfx3d_unpack_color(gt_format(format), old, NULL);
                    const uint32_t sa = c >> 24;
                    uint32_t       o  = 0;

                    for (int sh = 0; sh < 32; sh += 8) {
                        const uint32_t sc = (c >> sh) & 0xff;
                        const uint32_t dc = (d >> sh) & 0xff;
                        const uint32_t v  = alpha ? ((sc * sa + dc * (255 - sa) + 127) / 255) : ((sc * 255 + dc * 255 + 127) / 255);

                        o |= ((v > 255) ? 255 : v) << sh;
                    }
                    c = o;
                }
                raw = gt_pack(&gt, cntl, format, c, x, q.y);
                if (dp)
                    raw = dp_clr;
                else if (st.span_keep_equal) {
                    const uint32_t d    = gfx3d_unpack_color(gt_format(format), old, NULL);
                    uint32_t       keep = 0;

                    if (((c >> 16) & 0xff) == ((d >> 16) & 0xff))
                        keep |= (format == 3) ? 0x7c00 : 0xf800;
                    if (((c >> 8) & 0xff) == ((d >> 8) & 0xff))
                        keep |= (format == 3) ? 0x03e0 : 0x07e0;
                    if ((c & 0xff) == (d & 0xff))
                        keep |= 0x001f;
                    raw = (raw & ~keep) | (old & keep);
                }
                for (unsigned int byte = 0; byte < bpp; byte++)
                    px[byte] = (uint8_t) (raw >> (8 * byte));
                q.r.at += q.r.step;
                q.g.at += q.g.step;
                q.b.at += q.b.step;
            }
        }
        gfx3d_draw_fixed_spans(&mem, &st, spans, count, &carry);
        if (memcmp(vram, expected, sizeof(vram))) {
            fprintf(stderr, "spans: draw %d (type %d, cntl %02x, alpha %d) not reduced as the 3D Rage reduces\n", n, format, cntl, alpha);
            failures++;
            return;
        }
    }
}

/* Only gfx3d_draw_spans draws a span state, and it draws only a span state it can: a span state draws nothing through
   gfx3d_draw, gfx3d_point, gfx3d_line or gfx3d_wide_line, and gfx3d_draw_spans draws nothing of a triangle state or
   of a span state with specular, a register combiner, a stencil, a stipple or table fog, two textures, or a texture
   of another level of detail rule, a span_coord_shift outside 8 to 32, weight_bits, a wrap past GFX3D_WRAP_BORDER,
   or a cube map; it reads no perspective. */
static void
test_span_states_refused(void)
{
    static const uint8_t zeros[sizeof(vram)];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    const gfx3d_vertex_t v[3]     = { vertex(1, 1, 0.25f, 0xff00ff00), vertex(15, 4, 0.25f, 0xffff0000), vertex(3, 29, 0.25f, 0xff0000ff) };
    gfx3d_fixed_span_t   s;
    gfx3d_state_t        st;
    gfx3d_coverage_t     c[5];

    CHECK(renderer != NULL);
    if (!renderer)
        return;
    gfx3d_renderer_set_coverage(renderer, 1);
    memset(&s, 0, sizeof(s));
    s.y    = 4;
    s.x    = 2;
    s.n    = 8;
    s.g.at = 0x7f0000;
    span_state(&st);
    st.depth_test = 0;
    memset(vram, 0, sizeof(vram));
    c[0] = gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    c[1] = gfx3d_point(renderer, &st, &v[0], 4.0f, 0.5f);
    c[2] = gfx3d_line(renderer, &st, &v[0], &v[1], 1, 0.5f);
    c[3] = gfx3d_wide_line(renderer, &st, &v[0], &v[2], 3.0f, 0.5f);
    gfx3d_synchronize(renderer);
    for (int i = 0; i < 4; i++)
        CHECK(!c[i].fragments && !c[i].bytes);
    CHECK(!memcmp(vram, zeros, sizeof(vram)));

    for (int refusal = 0; refusal < 19; refusal++) {
        gfx3d_texture_t *tex = &st.texture[0];

        span_state(&st);
        st.depth_test = 0;
        if (refusal >= 7) { /* textured, as spans sample */
            st.textures = 1;
            gfx3d_texture_reset(tex);
            tex->lod_rule         = GFX3D_LOD_MAX_DERIVATIVE;
            tex->span_coord_shift = 16;
        }
        switch (refusal) {
            case 0:
                st.span_color = (gfx3d_fixed_rule_t) { 0, 0, 0 };
                break;
            case 1:
                st.textures = 1;
                break;
            case 2:
                st.specular = 1;
                break;
            case 3:
                st.register_combine = 1;
                break;
            case 4:
                st.stencil_test = 1;
                break;
            case 5:
                st.stipple = 1;
                memset(st.stipple_pattern, 0xff, sizeof(st.stipple_pattern));
                break;
            case 6:
                st.fog_from_table = GFX3D_FOG_TABLE_DEPTH;
                break;
            case 7:
                st.textures   = 2;
                st.texture[1] = *tex;
                break;
            case 8:
                tex->lod_rule = GFX3D_LOD_FOOTPRINT;
                break;
            case 9:
                tex->span_coord_shift = 7;
                break;
            case 10:
                tex->span_coord_shift = 33;
                break;
            case 11:
                tex->weight_bits = 4;
                break;
            case 12:
                tex->wrap_s = GFX3D_WRAP_MIRROR_COMPLEMENT;
                break;
            case 13:
                tex->wrap_t = GFX3D_WRAP_MIRROR_COMPLEMENT;
                break;
            case 14:
                tex->cube = 1;
                break;
            case 15:
                tex->wrap_s = GFX3D_WRAP_MIRROR_ONCE;
                break;
            case 16:
                tex->wrap_t = GFX3D_WRAP_MIRROR_ONCE_BORDER;
                break;
            case 17:
                tex->wrap_s = GFX3D_WRAP_CLAMP_GL;
                break;
            case 18:
                tex->wrap_t = GFX3D_WRAP_MIRROR_ONCE_GL;
                break;
        }
        c[4] = gfx3d_draw_spans(renderer, &st, &s, 1, NULL);
        CHECK(!c[4].fragments && !gfx3d_spans_drawn(&st) && !gfx3d_draw_fixed_spans(&mem, &st, &s, 1, NULL));
    }
    gfx3d_synchronize(renderer);
    CHECK(!memcmp(vram, zeros, sizeof(vram)));

    span_state(&st);
    st.depth_test = 0;
    c[4]          = gfx3d_draw_spans(renderer, &st, &s, 1, NULL);
    CHECK((c[4].fragments == 8) && (vram[4 * 64 + 2 * 4 + 1] == 0x7f) && (vram[4 * 64 + 9 * 4 + 1] == 0x7f));
    st.textures = 1; /* textured, perspective as gfx3d_state_reset leaves it */
    gfx3d_texture_reset(&st.texture[0]);
    st.texture[0].lod_rule         = GFX3D_LOD_MAX_DERIVATIVE;
    st.texture[0].span_coord_shift = 32;
    CHECK(st.perspective && gfx3d_spans_drawn(&st));
    st.texture[0].span_coord_shift = 8;
    CHECK(gfx3d_spans_drawn(&st));
    gfx3d_renderer_close(renderer);
}

/* A guard told of spans marks the rows they are on, inside the clip: none for spans that cover nothing. */
static void
test_guard_drew_spans(void)
{
    gfx3d_renderer_t  *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
    gfx3d_fixed_span_t s[3];
    guard_log_t        log;
    gfx3d_guard_t     *guard;
    gfx3d_state_t      st;

    if (!renderer)
        return;
    guard = gfx3d_guard_create(renderer, GFX3D_GUARD_SAME_THREAD, guard_drawn, NULL, &log);
    span_state(&st);
    memset(s, 0, sizeof(s));
    s[0] = (gfx3d_fixed_span_t) { .y = 9, .x = 2, .n = 4 };
    s[1] = (gfx3d_fixed_span_t) { .y = 3, .x = 2, .n = 0 }; /* covers nothing */
    s[2] = (gfx3d_fixed_span_t) { .y = 6, .x = 0, .n = 1 };
    memset(&log, 0, sizeof(log));
    gfx3d_guard_drew_spans(guard, &st, s, 3);
    CHECK(log.told && (log.lo == 6 * 64) && (log.hi == 10 * 64));
    memset(&log, 0, sizeof(log));
    gfx3d_guard_drew_spans(guard, &st, &s[1], 1);
    CHECK(!log.told);
    gfx3d_guard_close(guard);
    gfx3d_renderer_close(renderer);
}

/* A point is the square of its size about it, as two triangles of its attributes: on one thread and on four, of
   sizes whole and not, at pixel centres of 0 and 0.5, what it covers counted. */
static void
test_point(void)
{
    static uint8_t expected[sizeof(vram)];
    gfx3d_state_t  st;

    state_rgb565(&st);
    for (int threads = 1; threads <= 4; threads += 3)
        for (int n = 0; n < 40; n++) {
            gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_SOFTWARE);
            const gfx3d_vertex_t v        = vertex((float) (n % 9) * 3.25f + 1.0f, (float) (n % 7) * 4.5f, 0, 0xff000000 | (uint32_t) n * 0x050301);
            const float          size     = (n % 3) ? (float) (n % 5) + 1.0f : 2.5f;
            const float          center   = (n % 2) ? 0.5f : 0.0f;
            const float          half     = size * 0.5f;
            gfx3d_vertex_t       c[4]     = { v, v, v, v };
            gfx3d_coverage_t     covered;
            unsigned int         pixels;

            CHECK(renderer != NULL);
            if (!renderer)
                return;
            c[0].x -= half;
            c[0].y -= half;
            c[1].x += half;
            c[1].y -= half;
            c[2].x -= half;
            c[2].y += half;
            c[3].x += half;
            c[3].y += half;
            memset(vram, 0, sizeof(vram));
            pixels = gfx3d_draw_triangle(&mem, &st, &c[0], &c[1], &c[2], center);
            pixels += gfx3d_draw_triangle(&mem, &st, &c[1], &c[3], &c[2], center);
            memcpy(expected, vram, sizeof(vram));
            memset(vram, 0, sizeof(vram));
            gfx3d_renderer_set_threads(renderer, threads);
            gfx3d_renderer_set_coverage(renderer, 1);
            covered = gfx3d_point(renderer, &st, &v, size, center);
            gfx3d_synchronize(renderer);
            CHECK(!memcmp(vram, expected, sizeof(vram)));
            CHECK(covered.fragments == pixels);
            gfx3d_renderer_close(renderer);
        }
}

/* The scanout composite against a reference from gfx3d.h's words: cursors of each kind and overlays, over a line
   with a border, random sources in a memory of their own, at random rows. */
#define SCAN      (1 << 16)
#define SCAN_LINE 160
#define SCAN_EDGE 16 /* border pixels before screen column 0 */
static uint8_t  scan[SCAN];
static uint32_t scan_seed = 0x9e3779b9;

static uint32_t
scan_next(void)
{
    scan_seed ^= scan_seed << 13;
    scan_seed ^= scan_seed >> 17;
    scan_seed ^= scan_seed << 5;
    return scan_seed;
}

static int
scan_range(int lo, int hi)
{
    return lo + (int) (scan_next() % (uint32_t) (hi - lo));
}

static uint32_t
scan_load(uint32_t a, unsigned int bytes)
{
    uint32_t v = 0;

    for (unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t) scan[(a + i) % SCAN] << (8 * i);
    return v;
}

static uint32_t
ref_cursor_pixel(const gfx3d_cursor_t *c, int i, int j, uint32_t d)
{
    const uint32_t row = c->buffer.offset + (uint32_t) j * c->buffer.pitch;
    uint32_t       v;
    uint32_t       out = 0;
    int            and_bit;
    int            xor_bit;

    switch (c->kind) {
        case GFX3D_CURSOR_PREMULTIPLIED:
            v = scan_load(row + (uint32_t) i * 4, 4);
            for (int sh = 0; sh < 24; sh += 8) {
                const uint32_t ch = ((v >> sh) & 0xff) + ((d >> sh) & 0xff) * (255 - (v >> 24)) / 255;

                out |= ((ch > 255) ? 255 : ch) << sh;
            }
            return (d & 0xff000000) | out;
        case GFX3D_CURSOR_AND_COLOR:
            v = scan_load(row + (uint32_t) i * 4, 4);
            return (v & 0x80000000) ? (d ^ (v & 0xffffff)) : ((d & 0xff000000) | (v & 0xffffff));
        case GFX3D_CURSOR_STRAIGHT:
            v = scan_load(row + (uint32_t) i * 4, 4);
            for (int sh = 0; sh < 24; sh += 8)
                out |= ((((v >> sh) & 0xff) * (v >> 24) + ((d >> sh) & 0xff) * (255 - (v >> 24))) / 255) << sh;
            return (d & 0xff000000) | out;
        case GFX3D_CURSOR_MASKED:
            v = scan_load(row + (uint32_t) i * 2, 2);
            for (int sh = 0; sh < 15; sh += 5) {
                const uint32_t ch = (v >> sh) & 31;

                out |= (c->widen_repeat ? ((ch << 3) | (ch >> 2)) : (ch * 255 / 31)) << (sh / 5 * 8);
            }
            if (v & 0x8000)
                return (d & 0xff000000) | out;
            return (c->inverts && (v & 0x7fff)) ? (d ^ out) : d;
        case GFX3D_CURSOR_PAIRS: /* the pixel's 2 bits from the byte's low end, AND the high one */
            v       = (scan_load(row + (uint32_t) i / (c->nibbles ? 2 : 4), 1) >> (2 * (i % (c->nibbles ? 2 : 4)))) & 3;
            and_bit = (int) (v >> 1);
            xor_bit = (int) (v & 1);
            break;
        default:
            and_bit = (scan_load(row + (uint32_t) i / 8, 1) >> (7 - i % 8)) & 1;
            xor_bit = (scan_load(row + (c->width + (uint32_t) i) / 8, 1) >> (7 - (c->width + (uint32_t) i) % 8)) & 1;
            break;
    }
    if (c->kind == GFX3D_CURSOR_MASK_SELECT)
        return and_bit ? ((d & 0xff000000) | (c->colors[xor_bit] & 0xffffff)) : d;
    if (!and_bit)
        return (d & 0xff000000) | (c->colors[xor_bit] & 0xffffff);
    return xor_bit ? (d ^ 0xffffff) : d;
}

static void
test_compose_cursor(void)
{
    static const unsigned int sizes[]  = { 32, 64 };
    gfx3d_memory_t            scan_mem = { scan, SCAN };
    uint32_t                  line[SCAN_LINE];
    uint32_t                  expected[SCAN_LINE];

    for (int n = 0; n < 3000; n++) {
        gfx3d_cursor_t     c;
        const unsigned int s     = (n / 4) % 3; /* columns a pixel covers: 1, 2 or 4 */
        const int          left  = scan_range(-(SCAN_EDGE >> s), 1);
        const int          right = scan_range(left, (SCAN_LINE - SCAN_EDGE) >> s);
        int                y;

        memset(&c, 0, sizeof(c));
        c.x_shift = s;
        for (size_t i = 0; i < SCAN; i++)
            scan[i] = (uint8_t) scan_next();
        c.kind          = (gfx3d_cursor_kind_t) (n % 7);
        c.inverts       = scan_next() % 2;
        c.widen_repeat  = scan_next() % 2;
        c.nibbles       = (c.kind == GFX3D_CURSOR_PAIRS) && (scan_next() % 2);
        c.width         = sizes[scan_next() % 2];
        c.height        = sizes[scan_next() % 2];
        c.x             = scan_range(-70, 150);
        c.y             = scan_range(-70, 100);
        switch (c.kind) {
            case GFX3D_CURSOR_AND_XOR:
            case GFX3D_CURSOR_MASK_SELECT:
                c.buffer.pitch = c.width / 4;
                break;
            case GFX3D_CURSOR_PAIRS:
                c.buffer.pitch = c.width / (c.nibbles ? 2 : 4);
                break;
            default:
                c.buffer.pitch = c.width * ((c.kind == GFX3D_CURSOR_MASKED) ? 2 : 4);
                break;
        }
        c.buffer.offset = (uint32_t) scan_range(0, SCAN - 64 * 256);
        c.colors[0]     = scan_next();
        c.colors[1]     = scan_next();
        y               = scan_range(c.y - 4, c.y + (int) c.height + 4);
        for (int x = 0; x < SCAN_LINE; x++)
            line[x] = expected[x] = scan_next();
        for (int x = left; x < right; x++) {
            const int i = x - c.x;
            const int j = y - c.y;

            if ((i >= 0) && (i < (int) c.width) && (j >= 0) && (j < (int) c.height))
                for (int k = 0; k < (1 << s); k++) {
                    const int col = x * (1 << s) + k + SCAN_EDGE;

                    expected[col] = ref_cursor_pixel(&c, i, j, line[col]);
                }
        }
        gfx3d_compose_cursor(&scan_mem, &c, y, line + SCAN_EDGE, left, right);
        if (memcmp(line, expected, sizeof(line))) {
            fprintf(stderr, "compose cursor case %d: kind %d not as the reference\n", n, c.kind);
            failures++;
        }
    }
}

/* The ATI Radeon's colour cursors: mode 1 an AND bit over a colour, the screen ANDed and XORed as a Windows colour
   cursor; mode 3 alpha not premultiplied, rounding down. */
static void
test_cursor_and_color_straight(void)
{
    static const uint32_t and_color[4] = { 0x00123456, 0x80000000, 0x80ffffff, 0x80104020 };
    static const uint32_t straight[3]  = { 0x00ffffff, 0xff102030, 0x80ff0000 };
    gfx3d_memory_t        scan_mem     = { scan, SCAN };
    gfx3d_cursor_t        c;
    uint32_t              line[8];

    memset(&c, 0, sizeof(c));
    c.kind         = GFX3D_CURSOR_AND_COLOR;
    c.width        = 4;
    c.height       = 1;
    c.buffer.pitch = 16;
    memcpy(scan, and_color, sizeof(and_color));
    for (int x = 0; x < 8; x++)
        line[x] = 0x11404040;
    gfx3d_compose_cursor(&scan_mem, &c, 0, line, 0, 8);
    CHECK(line[0] == 0x11123456); /* AND 0: the colour */
    CHECK(line[1] == 0x11404040); /* AND 1, colour 0: the screen */
    CHECK(line[2] == 0x11bfbfbf); /* AND 1, white: the screen inverted */
    CHECK(line[3] == 0x11500060); /* AND 1: the colour XORed on */
    CHECK(line[4] == 0x11404040);

    c.kind         = GFX3D_CURSOR_STRAIGHT;
    c.width        = 3;
    c.buffer.pitch = 12;
    memcpy(scan, straight, sizeof(straight));
    for (int x = 0; x < 8; x++)
        line[x] = 0x11404040;
    gfx3d_compose_cursor(&scan_mem, &c, 0, line, 0, 8);
    CHECK(line[0] == 0x11404040); /* alpha 0 */
    CHECK(line[1] == 0x11102030); /* alpha 255 */
    CHECK(line[2] == 0x119f1f1f); /* (255 * 128 + 64 * 127) / 255, (64 * 127) / 255 */
}

/* A masked cursor that inverts and widens by repeating bits, at values a RIVA 128 shows: an opaque blue, a red
   XORed over 111111h, a clear pixel, and channels of 16, 1 and 30. */
static void
test_cursor_inverts_and_repeats(void)
{
    static const uint16_t texels[4] = { 0x801f, 0x7c00, 0x0000, 0x8000 | (16 << 10) | (1 << 5) | 30 };
    static const uint32_t shown[4]  = { 0x110000ff, 0x11ee1111, 0x11111111, 0x118408f7 };
    gfx3d_memory_t        scan_mem  = { scan, SCAN };
    gfx3d_cursor_t        c;
    uint32_t              line[8];

    memset(&c, 0, sizeof(c));
    memset(scan, 0, 64);
    for (int i = 0; i < 4; i++) {
        scan[2 * i]     = (uint8_t) texels[i];
        scan[2 * i + 1] = (uint8_t) (texels[i] >> 8);
    }
    c.kind         = GFX3D_CURSOR_MASKED;
    c.x            = 2;
    c.width        = 4;
    c.height       = 1;
    c.buffer.pitch = 8;
    c.inverts      = 1;
    c.widen_repeat = 1;
    for (int x = 0; x < 8; x++)
        line[x] = 0x11111111;
    gfx3d_compose_cursor(&scan_mem, &c, 0, line, 0, 8);
    for (int i = 0; i < 4; i++)
        CHECK(line[2 + i] == shown[i]);
    CHECK((line[1] == 0x11111111) && (line[6] == 0x11111111));
    /* without the options the red leaves the screen as it was, and the channels widen as v * 255 / 31 */
    c.inverts      = 0;
    c.widen_repeat = 0;
    for (int x = 0; x < 8; x++)
        line[x] = 0x11111111;
    gfx3d_compose_cursor(&scan_mem, &c, 0, line, 0, 8);
    CHECK((line[3] == 0x11111111) && (line[5] == 0x118308f6));
}

/* The ATI Mach64's 2 bpp cursor, by its codes: 0 and 1 its two colours, 2 the screen, 3 the screen inverted, four to a
   byte from bit 0 up, or in a byte's low nibble in its packed 4 bpp mode. */
static void
test_cursor_pairs(void)
{
    static const uint32_t colors[2] = { 0x00102030, 0x00405060 };
    gfx3d_memory_t        scan_mem  = { scan, SCAN };
    gfx3d_cursor_t        c;
    uint32_t              line[8];

    for (int nibbles = 0; nibbles < 2; nibbles++) {
        memset(&c, 0, sizeof(c));
        memset(scan, 0, 64);
        if (nibbles) {
            scan[0] = 0xf0 | (1 << 2) | 0; /* codes 0 and 1, the high nibble unread */
            scan[1] = 0xf0 | (3 << 2) | 2; /* codes 2 and 3 */
        } else
            scan[0] = (3 << 6) | (2 << 4) | (1 << 2) | 0;
        c.kind         = GFX3D_CURSOR_PAIRS;
        c.nibbles      = nibbles;
        c.width        = 4;
        c.height       = 1;
        c.buffer.pitch = nibbles ? 2 : 1;
        c.colors[0]    = colors[0];
        c.colors[1]    = colors[1];
        for (int x = 0; x < 8; x++)
            line[x] = 0x11abcdef;
        gfx3d_compose_cursor(&scan_mem, &c, 0, line, 0, 8);
        CHECK(line[0] == 0x11102030);
        CHECK(line[1] == 0x11405060);
        CHECK(line[2] == 0x11abcdef);
        CHECK(line[3] == 0x11543210);
        CHECK(line[4] == 0x11abcdef);
    }
}

/* The ATI Rage 128's cursor over a 320-pixel mode it shows doubled: a pixel covers two columns, each composed from
   its own d, so an inverting pixel inverts both of two columns that differ. */
static void
test_cursor_doubled(void)
{
    gfx3d_memory_t scan_mem = { scan, SCAN };
    gfx3d_cursor_t c;
    uint32_t       line[12];

    memset(&c, 0, sizeof(c));
    memset(scan, 0, 64);
    scan[0]        = 0x30; /* AND: pixels 2 and 3 */
    scan[1]        = 0x50; /* XOR: pixels 1 and 3 */
    c.kind         = GFX3D_CURSOR_AND_XOR;
    c.x            = 1;
    c.width        = 8;
    c.height       = 1;
    c.buffer.pitch = 2;
    c.colors[0]    = 0x00102030;
    c.colors[1]    = 0x00405060;
    c.x_shift      = 1;
    for (int x = 0; x < 12; x++)
        line[x] = 0x11000000 | (uint32_t) x;
    gfx3d_compose_cursor(&scan_mem, &c, 0, line, 1, 5);
    CHECK((line[0] == 0x11000000) && (line[1] == 0x11000001)); /* pixel 0 of the screen, not the cursor's */
    CHECK((line[2] == 0x11102030) && (line[3] == 0x11102030)); /* colour 0 */
    CHECK((line[4] == 0x11405060) && (line[5] == 0x11405060)); /* colour 1 */
    CHECK((line[6] == 0x11000006) && (line[7] == 0x11000007)); /* the screen */
    CHECK((line[8] == 0x11fffff7) && (line[9] == 0x11fffff6)); /* the screen inverted, column by column */
    CHECK(line[10] == 0x1100000a);                             /* right of the clip */
}

/* The texel an overlay's axis reads at distance i, as gfx3d.h steps a blit source, before it is held and after. */
static int64_t
ref_overlay_placed(const gfx3d_step_t *s, int origin, int64_t i)
{
    const uint64_t acc = (uint64_t) s->phase + (uint64_t) i * s->step;
    int64_t        t;

    if (!s->clamp)
        return (int) (uint32_t) ((int64_t) origin + (acc & 0xffffffffu) / s->denominator);
    /* held: the phase and step signed, the texel the floor */
    t = (int64_t) (int32_t) s->phase + i * (int64_t) (int32_t) s->step;
    return (int64_t) origin + ((t >= 0) ? (t / s->denominator) : -((-t + s->denominator - 1) / s->denominator));
}

static int
ref_overlay_texel(const gfx3d_step_t *s, int origin, int64_t i)
{
    const int64_t t = ref_overlay_placed(s, origin, i);

    if (!s->clamp)
        return (int) t;
    return (t < 0) ? 0 : ((t > s->limit) ? s->limit : (int) t);
}

/* The texel a filter weighs in after the one at distance i, held to the limit, and its weight of 256. */
static int
ref_overlay_next(const gfx3d_step_t *s, int origin, int64_t i)
{
    int64_t t;

    if (!s->clamp) {
        t = ref_overlay_texel(s, origin, i);
        return (t < s->limit) ? (int) (t + 1) : (int) t;
    }
    t = ref_overlay_placed(s, origin, i);
    t = (t < s->limit) ? (t + 1) : t;
    return (t < 0) ? 0 : ((t > s->limit) ? s->limit : (int) t);
}

static uint32_t
ref_overlay_weight(const gfx3d_step_t *s, int64_t i)
{
    int64_t acc;

    if (!s->clamp)
        return (uint32_t) (((((uint64_t) s->phase + (uint64_t) i * s->step) & 0xffffffffu) % s->denominator) * 256 / s->denominator);
    acc = (int64_t) (int32_t) s->phase + i * (int64_t) (int32_t) s->step;
    acc %= (int64_t) s->denominator;
    if (acc < 0)
        acc += s->denominator;
    return (uint32_t) (acc * 256 / s->denominator);
}

static int64_t
ref_trunc(int64_t a, int64_t b)
{
    return a / b; /* C rounds towards 0 */
}

/* a / b rounded down, b above 0. */
static int64_t
ref_floor_div(int64_t a, int64_t b)
{
    return (a >= 0) ? (a / b) : -((-a + b - 1) / b);
}

/* Whether a matrix is all zero, BT.601. */
static int
ref_matrix_zero(const gfx3d_yuv_matrix_t *m)
{
    static const gfx3d_yuv_matrix_t zero;

    return !memcmp(m, &zero, sizeof(zero));
}

/* A byte of the scan memory, or none outside it. */
static int
ref_scan_byte(int64_t a, int *ok)
{
    if ((a < 0) || (a >= SCAN)) {
        *ok = 0;
        return 0;
    }
    return scan[a];
}

static int
ref_planar(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_YUV420) || (f == GFX3D_FMT_YUV410);
}

/* A byte of the scan memory, or with wrap modulo its size, or none outside it. */
static int
ref_wrapped_byte(int wrap, int64_t a, int *ok)
{
    return wrap ? scan[a & (SCAN - 1)] : ref_scan_byte(a, ok);
}

/* Plane k's row *r as its blank rows place it: 0 where it is blank, else 1 and *r its row in memory. */
static int
ref_blank_row(const gfx3d_overlay_t *o, int k, int *r)
{
    if (!o->active_rows[k])
        return 1;
    if ((*r < o->blank_top[k]) || ((int64_t) *r >= (int64_t) o->blank_top[k] + o->active_rows[k]))
        return 0;
    *r -= o->blank_top[k];
    return 1;
}

/* Channel c (Y, U, V; or red, green, blue) of plane k's blank texel: byte 2 - c of blank[k]. */
static int
ref_blank(const gfx3d_overlay_t *o, int k, int c)
{
    return (int) (o->blank[k] >> (16 - 8 * c)) & 0xff;
}

/* A stored U or V about 128: with signed_chroma its top bit flipped. */
static int
ref_stored_chroma(const gfx3d_overlay_t *o, int stored)
{
    return o->signed_chroma ? (stored ^ 0x80) : stored;
}

/* U (index 0) or V (1) of texel (u, v) of its own plane, about 128. */
static int
ref_plane_chroma(const gfx3d_overlay_t *o, int index, int64_t u, int v, int *ok)
{
    const gfx3d_buffer_t *b = &o->chroma[index];

    return ref_stored_chroma(o, ref_wrapped_byte(o->source.wrap, (int64_t) b->offset + (int64_t) v * b->pitch + u, ok));
}

/* Y (channel 0), U (1) or V (2) of texel u, or of pair u for U and V, of row v. */
static int
ref_overlay_byte(const gfx3d_overlay_t *o, int channel, int u, int v, int *ok)
{
    const gfx3d_surface_t *sf   = &o->source;
    const int              yuyv = sf->format == GFX3D_FMT_YUYV;
    const int              sh   = (sf->format == GFX3D_FMT_YUV410) ? 2 : 1;
    const int              k    = !!channel;
    int64_t                pair;

    if (ref_planar(sf->format)) {
        int r = channel ? (v >> sh) : v; /* the row of Y's plane, or of U's or V's */

        if (!ref_blank_row(o, k, &r))
            return ref_blank(o, k, channel);
        if (!channel)
            return ref_wrapped_byte(sf->wrap, (int64_t) sf->buffer.offset + (int64_t) r * sf->buffer.pitch + u, ok);
        return ref_plane_chroma(o, channel - 1, (2 * (int64_t) u) >> sh, r, ok);
    }
    if (!ref_blank_row(o, k, &v))
        return ref_blank(o, k, channel);
    pair = (int64_t) sf->buffer.offset + (int64_t) v * sf->buffer.pitch + (int64_t) (channel ? (2 * (int64_t) u) : (u & ~1)) * 2;
    if (sf->wrap) {
        if (!channel)
            return scan[(pair + (yuyv ? 0 : 1) + 2 * (u & 1)) & (SCAN - 1)];
        return ref_stored_chroma(o, scan[(pair + ((channel == 1) ? (yuyv ? 1 : 0) : (yuyv ? 3 : 2))) & (SCAN - 1)]);
    }
    if ((pair < 0) || ((pair + 4) > SCAN)) {
        *ok = 0;
        return 0;
    }
    if (!channel)
        return scan[pair + (yuyv ? 0 : 1) + 2 * (u & 1)];
    return ref_stored_chroma(o, scan[pair + ((channel == 1) ? (yuyv ? 1 : 0) : (yuyv ? 3 : 2))]);
}

/* A layer's pixel raw of format as RGB888, as gfx3d.h's scanout composite says: CI8, or AI88's low byte, through the
   palette (a grey without one), a colour's 4-, 5- and 6-bit channels widened by their top bits again, by zero low
   bits or scaled as 86Box's tables scale them, then each channel through the palette. */
static uint32_t
ref_layer_color(gfx3d_format_t format, uint32_t raw, gfx3d_widen_t widen, const uint32_t *palette)
{
    int ch[3];
    int bits[3] = { 5, 5, 5 };

    switch (format) {
        case GFX3D_FMT_CI8:
        case GFX3D_FMT_AI88:
            return palette ? (palette[raw & 0xff] & 0xffffff) : ((raw & 0xff) * 0x010101u);
        case GFX3D_FMT_ARGB4444:
            for (int c = 0; c < 3; c++)
                ch[c] = (int) (raw >> (8 - 4 * c)) & 15;
            bits[0] = bits[1] = bits[2] = 4;
            break;
        case GFX3D_FMT_RGB565:
            ch[0]   = (int) (raw >> 11) & 31;
            ch[1]   = (int) (raw >> 5) & 63;
            ch[2]   = (int) raw & 31;
            bits[1] = 6;
            break;
        case GFX3D_FMT_ARGB1555:
            for (int c = 0; c < 3; c++)
                ch[c] = (int) (raw >> (10 - 5 * c)) & 31;
            break;
        default: /* RGB888, XRGB8888 and ARGB8888 */
            for (int c = 0; c < 3; c++)
                ch[c] = (int) (raw >> (16 - 8 * c)) & 0xff;
            bits[0] = bits[1] = bits[2] = 8;
            break;
    }
    for (int c = 0; c < 3; c++) {
        const int n = bits[c];

        if (n == 8)
            continue;
        switch (widen) {
            case GFX3D_WIDEN_REPEAT:
                ch[c] = (ch[c] << (8 - n)) | (ch[c] >> (2 * n - 8));
                break;
            case GFX3D_WIDEN_ZERO:
                ch[c] <<= 8 - n;
                break;
            case GFX3D_WIDEN_SCALE: /* as 86Box's tables, in floating point */
                ch[c] = (int) (((double) ch[c] / (double) ((1 << n) - 1)) * 255.0);
                break;
        }
    }
    if (palette)
        for (int c = 0; c < 3; c++)
            ch[c] = (int) (palette[ch[c]] >> (16 - 8 * c)) & 0xff;
    return (uint32_t) ((ch[0] << 16) | (ch[1] << 8) | ch[2]);
}

/* Channel c (red 0, green 1, blue 2) of an RGB overlay source's texel (u, v), through the palette but with
   rgb_matrix. */
static int
ref_overlay_rgb(const gfx3d_overlay_t *o, int channel, int u, int v, int *ok)
{
    const gfx3d_surface_t *sf    = &o->source;
    const int              bytes = (sf->format == GFX3D_FMT_ARGB8888) ? 4 : 2;
    uint32_t               raw   = 0;

    if (!ref_blank_row(o, 0, &v))
        return ref_blank(o, 0, channel);
    for (int b = 0; b < bytes; b++)
        raw |= (uint32_t) ref_wrapped_byte(sf->wrap, (int64_t) sf->buffer.offset + (int64_t) v * sf->buffer.pitch + (int64_t) u * bytes + b, ok)
            << (8 * b);
    return (int) (ref_layer_color(sf->format, raw, o->widen, o->rgb_matrix ? NULL : o->palette) >> (16 - 8 * channel)) & 0xff;
}

/* a and b by the top n bits of w of 256, rounding. */
static int
ref_overlay_weigh(const gfx3d_overlay_t *o, int a, int b, uint32_t w)
{
    const int n = (o->weight_bits && (o->weight_bits < 8)) ? (int) o->weight_bits : 8;
    const int f = (int) (w >> (8 - n));

    return (a * ((1 << n) - f) + b * f + (1 << (n - 1))) >> n;
}

static int
ref_key_matches(const gfx3d_color_key_t *k, uint32_t v)
{
    switch (k->mode) {
        case GFX3D_KEY_EQUAL:
            return !((v ^ k->key) & k->mask);
        case GFX3D_KEY_NOT_EQUAL:
            return !!((v ^ k->key) & k->mask);
        default:
            return 0;
    }
}

/* Y, U and V (c) with the subpicture blended at column i of overlay line j, as gfx3d.h says. */
static void
ref_subpicture(const gfx3d_subpicture_t *sp, uint32_t i, uint32_t j, int64_t c[3])
{
    const int64_t su = (uint32_t) (sp->x_phase + i * sp->x_step) >> 16;
    const int64_t sv = (uint32_t) (sp->y_phase + j * sp->y_step) >> 16;
    int           ok = 1;
    uint32_t      cc = sp->color_contrast;
    int           byte;
    int           cl;
    int           k;
    uint32_t      p;

    if ((su < sp->left) || (su > sp->right) || (sv < sp->top) || (sv > sp->bottom))
        return;
    byte = ref_wrapped_byte(sp->wrap, (int64_t) sp->pixels.offset + (sv - sp->top) * (int64_t) sp->pixels.pitch + (su >> 2), &ok);
    if (!ok)
        return;
    cl = (byte >> (2 * (su & 3))) & 3;
    if ((sp->hl_right > sp->hl_left) && (sp->hl_bottom > sp->hl_top) && (su >= sp->hl_left) && (su <= sp->hl_right)
        && (sv >= sp->hl_top) && (sv <= sp->hl_bottom))
        cc = sp->highlight;
    k = (int) ((cc >> (4 * cl)) & 15);
    if (!k)
        return;
    p    = sp->palette[(cc >> (16 + 4 * cl)) & 15];
    c[0] = ref_trunc(c[0] * (15 - k) + (int64_t) ((p >> 16) & 0xff) * k + 7, 15);
    c[1] = ref_trunc(c[1] * (15 - k) + (int64_t) ((p >> 8) & 0xff) * k + 7, 15);
    c[2] = ref_trunc(c[2] * (15 - k) + (int64_t) (p & 0xff) * k + 7, 15);
}

/* An axis's four taps at distance i with kernels, spacing apart, as gfx3d.h places them; returns their phase. */
static int
ref_kernel_taps(const gfx3d_step_t *s, int origin, int64_t i, unsigned int spacing, int t[4])
{
    const int64_t den = s->denominator ? s->denominator : 1;
    int64_t       place;
    int64_t       left;

    if (s->clamp) {
        const int64_t acc = (int64_t) (int32_t) s->phase + i * (int64_t) (int32_t) s->step;

        place = ref_floor_div(acc, den);
        left  = acc - place * den;
    } else {
        const int64_t acc = (int64_t) (((uint64_t) s->phase + (uint64_t) i * s->step) & 0xffffffffu);

        place = acc / den;
        left  = acc % den;
    }
    for (int n = 0; n < 4; n++) {
        const int64_t texel = origin + (place - 1 + n) * ((int64_t) 1 << spacing);

        t[n] = (texel < 0) ? 0 : ((texel > s->limit) ? s->limit : (int) texel);
    }
    return (int) (left * 8 / den);
}

/* floor((s + 16) / 32) clamped to 0 to 255. */
static int
ref_kernel_round(int64_t s)
{
    const int64_t v = ref_floor_div(s + 16, 32);

    return (v < 0) ? 0 : ((v > 255) ? 255 : (int) v);
}

/* Channel c of texel (or pair) (u, v): of an RGB source, of a YUV one, or with planar steps of U's or V's plane. */
static int
ref_kernel_texel(const gfx3d_overlay_t *o, int yuv, int c, int u, int v, int *ok)
{
    const gfx3d_surface_t *sf = &o->source;

    if (!yuv)
        return ref_overlay_rgb(o, c, u, v, ok);
    if (c && o->planar_steps && ref_planar(sf->format))
        return ref_blank_row(o, 1, &v) ? ref_plane_chroma(o, c - 1, u, v, ok) : ref_blank(o, 1, c);
    return ref_overlay_byte(o, c, u, v, ok);
}

/* Channel c of the overlay at distance k along x and source row row through its kernels: Y, U and V of a YUV source,
   red, green and blue of an RGB one. Each x tap's column along y first, a tap of weight 0 read not at all. */
static int
ref_kernel_value(const gfx3d_overlay_t *o, int yuv, int c, int64_t k, int row, int *ok)
{
    const gfx3d_overlay_kernels_t *kn    = o->kernels;
    const int                      plane = yuv && c;
    int                            xt[4];
    int                            yt[4];
    int                            xf;
    int                            yf;
    int64_t                        s = 0;

    if (!plane) {
        xf = ref_kernel_taps(&o->step_x, o->src_x, k, kn->x_spacing_log2[0], xt);
        yf = ref_kernel_taps(&o->step_y, o->src_y, row, 0, yt);
    } else if (o->planar_steps && ref_planar(o->source.format)) {
        xf = ref_kernel_taps(&o->planar_x[c - 1], o->chroma_src_x[c - 1], k, kn->x_spacing_log2[1], xt);
        yf = ref_kernel_taps(&o->planar_y, o->chroma_src_y, row, 0, yt);
    } else {
        if (o->chroma_x.denominator)
            xf = ref_kernel_taps(&o->chroma_x, (int) ref_floor_div(o->src_x, 2), k, kn->x_spacing_log2[1], xt);
        else { /* the pairs of Y's taps */
            xf = ref_kernel_taps(&o->step_x, o->src_x, k, kn->x_spacing_log2[0], xt);
            for (int n = 0; n < 4; n++)
                xt[n] >>= 1;
        }
        yf = ref_kernel_taps(&o->step_y, o->src_y, row, 0, yt);
    }
    for (int a = 0; a < 4; a++) {
        int64_t column = 0;

        if (!kn->taps[0][plane][xf][a])
            continue;
        for (int b = 0; b < 4; b++)
            if (kn->taps[1][plane][yf][b])
                column += kn->taps[1][plane][yf][b] * ref_kernel_texel(o, yuv, c, xt[a], yt[b], ok);
        s += kn->taps[0][plane][xf][a] * ref_kernel_round(column);
    }
    return ref_kernel_round(s);
}

/* Y, U and V of a YUV overlay at distance k along x and source row row, Y at texel (u0, v0), through its two-tap
   filters, U and V of planes of their own nearest at their own steps, which read nothing at the pairs'. */
static void
ref_overlay_two_tap(const gfx3d_overlay_t *o, int64_t k, int row, int u0, int v0, int val[3], int *ok)
{
    const gfx3d_surface_t *sf    = &o->source;
    const int              own   = o->planar_steps && ref_planar(sf->format);
    uint32_t               xw[2] = { 0, 0 };
    int                    v1    = v0;
    uint32_t               vw    = 0;
    int                    xt[2][2]; /* [channel is chroma][tap] */

    xt[0][0] = xt[0][1] = u0;
    if (o->filter_x) {
        xt[0][1] = ref_overlay_next(&o->step_x, o->src_x, k);
        xw[0]    = ref_overlay_weight(&o->step_x, k);
        if (o->halves && ((ref_overlay_texel(&o->step_x, o->src_x, k + 1) - u0) >= 2))
            xw[0] = 128;
    }
    if (o->chroma_x.denominator) {
        const int origin = (int) (((int64_t) o->src_x - (o->src_x & 1)) / 2);

        xt[1][0] = xt[1][1] = ref_overlay_texel(&o->chroma_x, origin, k);
        if (o->filter_x) {
            xt[1][1] = ref_overlay_next(&o->chroma_x, origin, k);
            xw[1]    = ref_overlay_weight(&o->chroma_x, k);
            if (o->halves && ((ref_overlay_texel(&o->chroma_x, origin, k + 1) - xt[1][0]) >= 2))
                xw[1] = 128;
        }
    } else {
        xt[1][0] = u0 >> 1;
        xt[1][1] = xt[0][1] >> 1;
    }
    if (o->filter_y) {
        v1 = ref_overlay_next(&o->step_y, o->src_y, row);
        vw = ref_overlay_weight(&o->step_y, row);
        if (o->halves && ((ref_overlay_texel(&o->step_y, o->src_y, (int64_t) row + 1) - v0) >= 2))
            vw = 128;
    }
    for (int c = 0; c < (own ? 1 : 3); c++) {
        const int h = !!c;
        int       a = ref_overlay_byte(o, c, xt[h][0], v0, ok);

        if (vw)
            a = ref_overlay_weigh(o, a, ref_overlay_byte(o, c, xt[h][0], v1, ok), vw);
        if (xw[h]) {
            int b = ref_overlay_byte(o, c, xt[h][1], v0, ok);

            if (vw)
                b = ref_overlay_weigh(o, b, ref_overlay_byte(o, c, xt[h][1], v1, ok), vw);
            a = ref_overlay_weigh(o, a, b, xw[h]);
        }
        val[c] = a;
    }
    if (own) { /* each plane's nearest, at its own steps */
        int cy = ref_overlay_texel(&o->planar_y, o->chroma_src_y, row);

        if (!ref_blank_row(o, 1, &cy))
            for (int c = 1; c < 3; c++)
                val[c] = ref_blank(o, 1, c);
        else
            for (int c = 1; c < 3; c++)
                val[c] = ref_plane_chroma(o, c - 1, ref_overlay_texel(&o->planar_x[c - 1], o->chroma_src_x[c - 1], k), cy, ok);
    }
}

/* Y, U and V through the overlay's matrix, BT.601 when it is all zero but under the controls, then its palette. */
static uint32_t
ref_overlay_matrix(const gfx3d_overlay_t *o, int controls, int64_t yy, int64_t uu, int64_t vv)
{
    const int bt601 = !controls && ref_matrix_zero(&o->yuv);
    int64_t   rgb[3];

    if (bt601) {
        rgb[0] = 298 * (yy - 16) + 409 * (vv - 128) + 128;
        rgb[1] = 298 * (yy - 16) - 100 * (uu - 128) - 208 * (vv - 128) + 128;
        rgb[2] = 298 * (yy - 16) + 516 * (uu - 128) + 128;
    } else {
        for (int c = 0; c < 3; c++)
            rgb[c] = o->yuv.coef[c][0] * yy + o->yuv.coef[c][1] * uu + o->yuv.coef[c][2] * vv + o->yuv.offset[c];
    }
    for (int c = 0; c < 3; c++) {
        const int64_t shift = bt601 ? 8 : o->yuv.shift;
        const int64_t q     = (rgb[c] < 0) ? 0 : (rgb[c] >> shift);

        rgb[c] = (q > 255) ? 255 : q;
        if (o->palette)
            rgb[c] = (o->palette[rgb[c]] >> (16 - 8 * c)) & 0xff;
    }
    return ((uint32_t) rgb[0] << 16) | ((uint32_t) rgb[1] << 8) | (uint32_t) rgb[2];
}

/* Y, U and V each held to 0 to 255, V in 23:16, Y in 15:8 and U in 7:0: what a video key ahead of the matrix
   compares. */
static uint32_t
ref_lanes(int64_t yy, int64_t uu, int64_t vv)
{
    const int64_t c[3] = { vv, yy, uu };
    uint32_t      out  = 0;

    for (int n = 0; n < 3; n++)
        out |= (uint32_t) ((c[n] < 0) ? 0 : ((c[n] > 255) ? 255 : c[n])) << (16 - 8 * n);
    return out;
}

/* The overlay's pixel (i, j) over screen pixel (x, y) of the line's d; *stores whether it shows. j counts the screen's
   lines from the overlay's top, the source's row j >> y_shift of them. */
static uint32_t
ref_overlay_pixel(const gfx3d_overlay_t *o, int i, int j, int x, int y, uint32_t d, int *stores)
{
    const gfx3d_surface_t *sf  = &o->source;
    const int              yuv = (sf->format == GFX3D_FMT_YUYV) || (sf->format == GFX3D_FMT_UYVY) || ref_planar(sf->format);
    const int64_t          k   = (int64_t) ((uint32_t) i >> o->hold_log2);
    const int              row = (int) ((uint32_t) j >> o->y_shift);
    int                    ok  = 1;
    int                    u0  = ref_overlay_texel(&o->step_x, o->src_x, k);
    int                    v0  = ref_overlay_texel(&o->step_y, o->src_y, row);
    int64_t                yy;
    int64_t                uu;
    int64_t                vv;
    uint32_t               out;
    uint32_t               lanes;

    *stores = 0;
    if (!o->keys.enable && (o->key.mode == GFX3D_KEY_EQUAL) && ((d ^ o->key.key) & o->key.mask))
        return d;
    if (!yuv && o->kernels) {
        out = 0;
        for (int c = 0; c < 3; c++)
            out |= (uint32_t) ref_kernel_value(o, yuv, c, k, row, &ok) << (16 - 8 * c);
    } else if (!yuv) {
        int      u1 = u0;
        uint32_t uw = 0;
        int      v1 = v0;
        uint32_t vw = 0;

        if (o->filter_x) {
            u1 = ref_overlay_next(&o->step_x, o->src_x, k);
            uw = ref_overlay_weight(&o->step_x, k);
            if (o->halves && ((ref_overlay_texel(&o->step_x, o->src_x, k + 1) - u0) >= 2))
                uw = 128;
        }
        if (o->filter_y) {
            v1 = ref_overlay_next(&o->step_y, o->src_y, row);
            vw = ref_overlay_weight(&o->step_y, row);
            if (o->halves && ((ref_overlay_texel(&o->step_y, o->src_y, (int64_t) row + 1) - v0) >= 2))
                vw = 128;
        }
        out = 0;
        for (int c = 0; c < 3; c++) {
            int a = ref_overlay_rgb(o, c, u0, v0, &ok);

            if (vw)
                a = ref_overlay_weigh(o, a, ref_overlay_rgb(o, c, u0, v1, &ok), vw);
            if (uw) {
                int b = ref_overlay_rgb(o, c, u1, v0, &ok);

                if (vw)
                    b = ref_overlay_weigh(o, b, ref_overlay_rgb(o, c, u1, v1, &ok), vw);
                a = ref_overlay_weigh(o, a, b, uw);
            }
            out |= (uint32_t) a << (16 - 8 * c);
        }
    } else {
        int val[3];

        if (o->kernels)
            for (int c = 0; c < 3; c++)
                val[c] = ref_kernel_value(o, yuv, c, k, row, &ok);
        else
            ref_overlay_two_tap(o, k, row, u0, v0, val, &ok);
        yy = val[0];
        uu = val[1];
        vv = val[2];
        if (o->gains.enable) {
            const int64_t l = yy + o->gains.brightness;

            yy = (l < 0) ? 0 : ((l > 255) ? 255 : l);
            uu = 128 + ref_floor_div((uu - 128) * o->gains.u_gain, (int64_t) 1 << o->gains.shift);
            vv = 128 + ref_floor_div((vv - 128) * o->gains.v_gain, (int64_t) 1 << o->gains.shift);
        }
        if (!o->controls.enable || o->gains.enable) {
            if (o->subpicture.enable) {
                int64_t c[3] = { yy, uu, vv };

                ref_subpicture(&o->subpicture, (uint32_t) k, (uint32_t) j, c);
                yy = c[0];
                uu = c[1];
                vv = c[2];
            }
            lanes = ref_lanes(yy, uu, vv);
            out   = ref_overlay_matrix(o, 0, yy, uu, vv);
        } else {
            const int64_t cb = uu - 128;
            const int64_t cr = vv - 128;

            lanes = ref_lanes(yy, uu, vv); /* ahead of the controls */
            yy    = ref_trunc((yy - 16) * o->controls.contrast, 4096) + o->controls.brightness;
            uu    = ref_trunc(cb * o->controls.cosine - cr * o->controls.sine, 4096);
            vv    = ref_trunc(cr * o->controls.cosine + cb * o->controls.sine, 4096);
            out   = ref_overlay_matrix(o, 1, yy, uu, vv);
        }
    }
    if (!yuv) { /* the filtered channels, red V, green Y and blue U */
        lanes = out;
        if (o->rgb_matrix)
            out = ref_overlay_matrix(o, 0, (out >> 8) & 0xff, out & 0xff, (out >> 16) & 0xff);
    }
    if (!ok)
        return d;
    if (o->keys.enable) {
        const gfx3d_overlay_keys_t *kk    = &o->keys;
        const int                   bytes = (int) gfx3d_bytes_per_pixel(kk->frame.format);
        int64_t                     a     = (int64_t) kk->frame.buffer.offset + (int64_t) (y + kk->frame_dy) * kk->frame.buffer.pitch
            + (int64_t) (x + kk->frame_dx) * bytes;
        uint32_t                    raw   = 0;
        int                         in    = 1;
        int                         g;

        for (int b = 0; b < bytes; b++) /* with wrap, each byte modulo the memory's size */
            raw |= (uint32_t) ref_wrapped_byte(kk->frame.wrap, a + b, &in) << (8 * b);
        g = in && ref_key_matches(&kk->graphics, raw);
        if (!((kk->mix >> (g * 2 + ref_key_matches(&kk->video, kk->video_ahead ? lanes : out))) & 1))
            return d;
    }
    *stores = 1;
    return (d & 0xff000000) | out;
}

/* The line's pixel d, the graphics, with the overlay's pixel p merged as gfx3d.h says, where it shows (stores). */
static uint32_t
ref_overlay_merge(const gfx3d_overlay_t *o, uint32_t d, uint32_t p, int stores)
{
    const gfx3d_overlay_merge_t *m   = &o->merge;
    const int                    a   = m->alpha_inv ? (255 - (int) (d >> 24)) : (int) (d >> 24);
    uint32_t                     out = 0;

    if (!stores && (m->mode != GFX3D_MERGE_KEY_ALPHA))
        return d;
    for (int sh = 0; sh < 24; sh += 8) {
        const int g = (int) (d >> sh) & 0xff;
        const int v = (int) (p >> sh) & 0xff;
        int       c = v;

        if (!stores) /* keyed with alphas, where the overlay does not show */
            c = g * m->graphics_alpha / 255;
        else if (m->mode == GFX3D_MERGE_KEY_ALPHA)
            c = v * m->overlay_alpha / 255;
        else if (m->mode == GFX3D_MERGE_PER_PIXEL)
            c = m->premultiplied ? (g + v * (255 - a) / 255) : ((g * a + v * (255 - a)) / 255);
        else if (m->mode == GFX3D_MERGE_GLOBAL)
            c = (v * m->overlay_alpha + g * (255 - m->overlay_alpha)) / 255;
        out |= (uint32_t) ((c > 255) ? 255 : c) << sh;
    }
    return (d & 0xff000000) | out;
}

/* The ATI Mach64 overlay's scaler, transcribed: 4.12 accumulators held at the last texel, a five-bit blender
   (a (32 - alpha) + b alpha + 16) >> 5 of the top five fraction bits, a half where the next sample is two or more on,
   the lines blended first, U and V at half the accumulator from the pairs, ECP_DIV holding each sample two pixels.
   Against compose, on a YUYV source, Y, U and V through the same matrix. */
static int
mach64_alpha(int acc, int next_acc)
{
    return (((next_acc >> 12) - (acc >> 12)) >= 2) ? 16 : ((acc >> 7) & 0x1f);
}

static int
mach64_blend(int a, int b, int alpha)
{
    return ((a * (32 - alpha)) + (b * alpha) + 16) >> 5;
}

static void
test_overlay_mach64_filter(void)
{
    enum { W = 12, H = 3 };
    static const gfx3d_yuv_matrix_t bt601;
    gfx3d_memory_t                  scan_mem = { scan, SCAN };
    int                             wrong    = 0;

    for (int n = 0; n < 300; n++) {
        const int       h_inc = scan_range(0x200, 0x3000);
        const int       v_acc = scan_range(0, 0x2000);
        const int       v_inc = scan_range(0x400, 0x2400);
        const int       hold  = n % 2;
        const int       h_max = W - 1;
        const int       v_max = H - 1;
        const int       v_nx  = (v_acc + v_inc < (v_max << 12)) ? (v_acc + v_inc) : (v_max << 12);
        const int       v_al  = mach64_alpha(v_acc, v_nx);
        const int       v0    = v_acc >> 12;
        const int       v1    = (v0 + 1 < H) ? (v0 + 1) : v0;
        gfx3d_overlay_t o;
        uint32_t        line[32];
        int             yuv[W][3]; /* line v0 blended with v0 + 1, each pixel's Y and its pair's U and V */

        for (int i = 0; i < W * H * 2; i++)
            scan[i] = (uint8_t) scan_next();
        for (int x = 0; x < W; x++)
            for (int c = 0; c < 3; c++) {
                const int off = (x & ~1) * 2 + ((c == 0) ? ((x & 1) * 2) : ((c == 1) ? 1 : 3));

                yuv[x][c] = mach64_blend(scan[v0 * W * 2 + off], scan[v1 * W * 2 + off], v_al);
            }
        memset(&o, 0, sizeof(o));
        o.width               = 24;
        o.height              = 1;
        o.source.format       = GFX3D_FMT_YUYV;
        o.source.buffer.pitch = W * 2;
        o.step_x              = (gfx3d_step_t) { 0, (uint32_t) h_inc, 4096, h_max, 1 };
        o.step_y              = (gfx3d_step_t) { (uint32_t) v_acc, 0, 4096, v_max, 1 };
        o.chroma_x            = (gfx3d_step_t) { 0, (uint32_t) h_inc, 8192, h_max >> 1, 1 };
        o.filter_x = o.filter_y = 1;
        o.weight_bits           = 5;
        o.halves                = 1;
        o.hold_log2             = (unsigned int) hold;
        o.step_y.step           = (uint32_t) v_inc; /* row 0 at v_acc, its next at v_acc + v_inc held */
        memset(line, 0, sizeof(line));
        gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 24);
        for (int x = 0, h_acc = 0; x < 24; x++) {
            const int h_next = (h_acc + h_inc < (h_max << 12)) ? (h_acc + h_inc) : (h_max << 12);
            const int h      = h_acc >> 12;
            const int pair   = h_acc >> 13;
            const int y_al   = mach64_alpha(h_acc, h_next);
            const int c_al   = mach64_alpha(h_acc >> 1, h_next >> 1);
            const int yy     = mach64_blend(yuv[h][0], yuv[(h + 1 < W) ? (h + 1) : h_max][0], y_al);
            const int p1     = ((pair + 1) < (h_max >> 1)) ? (pair + 1) : (h_max >> 1);
            const int uu     = mach64_blend(yuv[pair * 2][1], yuv[p1 * 2][1], c_al);
            const int vv     = mach64_blend(yuv[pair * 2][2], yuv[p1 * 2][2], c_al);

            wrong += (line[x] & 0xffffff) != (gfx3d_yuv_argb(gfx3d_yuv_matrix_of(&bt601), 0, yy, uu, vv) & 0xffffff);
            if (((x + 1) & hold) == 0) {
                h_acc += h_inc;
                h_acc = (h_acc > (h_max << 12)) ? (h_max << 12) : h_acc;
            }
        }
    }
    CHECK(wrong == 0);
}

/* The ATI Rage 128's overlay through compose. A source reaching past the end of memory: with wrap 0 it reads
   nothing there and shows nothing, as NVIDIA's overlays rely on; with wrap its bytes come from the start. Gains with
   a negative U round down: (100 - 128) * 21 / 16 is -37, not -36. A subpicture of contrast 15 replaces the pixel,
   one of 5 blends it, and the highlight's word takes over inside its rectangle. Doubled columns each show their
   pixel. */
/* An overlay's palette is a gamma ramp on every source: a YUV pixel's channels go through it after the matrix, as
   an RGB one's do, an RGB565 texel's after its widening; a ramp that inverts each channel. */
static void
test_compose_overlay_ramp(void)
{
    static uint32_t ramp[256];
    gfx3d_memory_t  scan_mem = { scan, SCAN };
    gfx3d_overlay_t o;
    uint32_t        line[2];

    for (int e = 0; e < 256; e++)
        ramp[e] = (uint32_t) (255 - e) * 0x010101u;
    memset(&o, 0, sizeof(o));
    memset(scan, 0, SCAN);
    o.width               = 1;
    o.height              = 1;
    o.source.format       = GFX3D_FMT_YUYV;
    o.source.buffer.pitch = 64;
    o.step_x              = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    o.step_y              = o.step_x;
    o.palette             = ramp;
    scan[0]               = 100; /* Y */
    scan[1]               = 100; /* U */
    scan[3]               = 200; /* V */
    line[0]               = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 2);
    CHECK(line[0] == 0x112acdd6); /* (100, 100, 200) through BT.601, 213, 50, 41, inverted */
    o.source.format = GFX3D_FMT_RGB565;
    scan[0]         = 0x1f; /* blue 31 */
    scan[1]         = 0x00;
    line[0]         = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 2);
    CHECK(line[0] == 0x11ffff00);
}

static void
test_compose_overlay_rage128(void)
{
    gfx3d_memory_t  scan_mem = { scan, SCAN };
    gfx3d_overlay_t o;
    uint32_t        line[8];

    memset(&o, 0, sizeof(o));
    memset(scan, 0, SCAN);
    o.width                = 1;
    o.height               = 1;
    o.source.format        = GFX3D_FMT_YUYV;
    o.source.buffer.offset = SCAN - 2; /* Y0 U at the end, Y1 V at the start */
    o.source.buffer.pitch  = 64;
    o.step_x               = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    o.step_y               = o.step_x;
    scan[SCAN - 2]         = 100; /* Y */
    scan[SCAN - 1]         = 100; /* U */
    scan[1]                = 200; /* V */
    for (int x = 0; x < 8; x++)
        line[x] = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[0] == 0x11000000);
    o.source.wrap = 1;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[0] == 0x11d53229); /* (100, 100, 200) through BT.601: 213, 50, 41 */

    /* (110, 91, 164) through BT.601: 167, 95, 35 */
    o.gains = (gfx3d_video_gains_t) { 1, 10, 21, 8, 4 };
    line[0] = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[0] == 0x11a75f23);

    /* a grey source under a subpicture of class 1 pixels: entry 3 (Y 235), contrast 15, then 5; the highlight's word
       inside its rectangle */
    memset(&o.gains, 0, sizeof(o.gains));
    scan[SCAN - 2] = scan[SCAN - 1] = scan[1] = 128;
    o.subpicture.enable                       = 1;
    o.subpicture.pixels.offset                = 0x100;
    o.subpicture.pixels.pitch                 = 16;
    o.subpicture.right                        = 15;
    o.subpicture.bottom                       = 15;
    o.subpicture.x_step                       = 1 << 16;
    o.subpicture.y_step                       = 1 << 16;
    o.subpicture.palette[3]                   = 0xeb8080;
    o.subpicture.color_contrast               = (3u << 20) | (15u << 4); /* class 1: entry 3, contrast 15 */
    scan[0x100]                               = 1;                       /* pixel 0: class 1 */
    line[0]                                   = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[0] == 0x11ffffff);
    o.subpicture.color_contrast = (3u << 20) | (5u << 4); /* Y (128 * 10 + 235 * 5 + 7) / 15 = 164, grey 172 */
    line[0]                     = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[0] == 0x11acacac);
    o.subpicture.highlight = (3u << 20) | (15u << 4);
    o.subpicture.hl_right  = 2;
    o.subpicture.hl_bottom = 2;
    line[0]                = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[0] == 0x11ffffff);

    /* held: pixel 1 shows the subpicture's column 0 with the sample it repeats, not column 1 (class 0) */
    o.width     = 2;
    o.hold_log2 = 1;
    line[1]     = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[1] == 0x11ffffff);
    o.width     = 1;
    o.hold_log2 = 0;

    /* doubled: one pixel over columns 2 and 3 */
    memset(&o.subpicture, 0, sizeof(o.subpicture));
    o.x       = 1;
    o.x_shift = 1;
    for (int x = 0; x < 8; x++)
        line[x] = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 8);
    CHECK(line[1] == 0x11000000 && line[2] == 0x11828282 && line[3] == 0x11828282 && line[4] == 0x11000000);

    /* the graphics key reads frame pixel (x + frame_dx, y + frame_dy): only there does the key byte match */
    o.x_shift                  = 0;
    o.x                        = 0;
    o.y                        = 5;
    o.keys.enable              = 1;
    o.keys.frame.format        = GFX3D_FMT_CI8;
    o.keys.frame.buffer.offset = 0x200;
    o.keys.frame.buffer.pitch  = 16;
    o.keys.graphics.mode       = GFX3D_KEY_EQUAL;
    o.keys.graphics.mask       = 0xff;
    o.keys.graphics.key        = 0x5a;
    o.keys.mix                 = 0xc; /* where the graphics key matched */
    o.keys.frame_dx            = 3;
    o.keys.frame_dy            = -2;
    scan[0x200 + 3 * 16 + 3]   = 0x5a; /* frame pixel (3, 3), screen pixel (0, 5) */
    line[0]                    = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 5, line, 0, 8);
    CHECK(line[0] == 0x11828282);
    o.keys.frame_dx = 2;
    line[0]         = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 5, line, 0, 8);
    CHECK(line[0] == 0x11000000);
    o.keys.frame_dx = 3;
    o.keys.frame_dy = -1;
    gfx3d_compose_overlay(&scan_mem, &o, 5, line, 0, 8);
    CHECK(line[0] == 0x11000000);

    /* a frame pixel crossing the end of memory: with wrap its last bytes come from the start, without it no key
       matches there */
    o.source.buffer.offset     = 0x800;
    scan[0x800]                = 128;
    scan[0x801]                = 128;
    scan[0x803]                = 128;
    o.keys.frame.format        = GFX3D_FMT_ARGB8888;
    o.keys.frame.buffer.offset = SCAN - 2;
    o.keys.frame.buffer.pitch  = 0;
    o.keys.frame.wrap          = 1;
    o.keys.frame_dx            = 0;
    o.keys.frame_dy            = 0;
    o.keys.graphics.key        = 0x7f112233;
    o.keys.graphics.mask       = 0xffffffff;
    scan[SCAN - 2]             = 0x33;
    scan[SCAN - 1]             = 0x22;
    scan[0]                    = 0x11;
    scan[1]                    = 0x7f;
    gfx3d_compose_overlay(&scan_mem, &o, 5, line, 0, 8);
    CHECK(line[0] == 0x11828282);
    o.keys.frame.wrap = 0;
    line[0]           = 0x11000000;
    gfx3d_compose_overlay(&scan_mem, &o, 5, line, 0, 8);
    CHECK(line[0] == 0x11000000);
}

/* Blank rows: an ARGB8888 source's 2 rows (greys A0h and C0h) under 2 blank rows of 204060h, and blank again past
   them, each row a source row; filtered between rows half a row down, the edge rows weigh the blank as a texel. A
   YUYV source's U and V blank on their own: their first row blank (U F0h, V 80h), then memory's first, then blank,
   under Y 128 from memory throughout. */
static void
test_compose_overlay_blank_rows(void)
{
    static const uint32_t nearest[6]  = { 0x204060, 0x204060, 0xa0a0a0, 0xc0c0c0, 0x204060, 0x204060 };
    static const uint32_t filtered[5] = { 0x204060, 0x607080, 0xb0b0b0, 0x708090, 0x204060 };
    static const uint32_t chroma[3]   = { 0x8257ff, 0x828282, 0x8257ff };
    gfx3d_memory_t        scan_mem    = { scan, SCAN };
    gfx3d_overlay_t       o;
    uint32_t              line[1];

    memset(&o, 0, sizeof(o));
    memset(scan, 0, SCAN);
    memset(scan, 0xa0, 3);
    memset(scan + 64, 0xc0, 3);
    o.width               = 1;
    o.height              = 6;
    o.source.format       = GFX3D_FMT_ARGB8888;
    o.source.buffer.pitch = 64;
    o.step_x              = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    o.step_y              = o.step_x;
    o.blank_top[0]        = 2;
    o.active_rows[0]      = 2;
    o.blank[0]            = 0x204060;
    for (int y = 0; y < 6; y++) {
        line[0] = 0x11000000;
        gfx3d_compose_overlay(&scan_mem, &o, y, line, 0, 1);
        CHECK(line[0] == (0x11000000 | nearest[y]));
    }
    o.filter_y = 1;
    o.step_y   = (gfx3d_step_t) { 8, 16, 16, INT32_MAX, 0 };
    for (int y = 0; y < 5; y++) {
        line[0] = 0x11000000;
        gfx3d_compose_overlay(&scan_mem, &o, y, line, 0, 1);
        CHECK(line[0] == (0x11000000 | filtered[y]));
    }

    memset(&o.blank_top, 0, sizeof(o.blank_top));
    memset(&o.active_rows, 0, sizeof(o.active_rows));
    memset(scan, 0x80, 3 * 64);
    o.filter_y       = 0;
    o.step_y         = o.step_x;
    o.source.format  = GFX3D_FMT_YUYV;
    o.blank_top[1]   = 1;
    o.active_rows[1] = 1;
    o.blank[1]       = 0x00f080;
    for (int y = 0; y < 3; y++) {
        line[0] = 0x11000000;
        gfx3d_compose_overlay(&scan_mem, &o, y, line, 0, 1);
        CHECK(line[0] == (0x11000000 | chroma[y]));
    }
}

/* An overlay pixel o 204080h merged with the graphics a frame leaves on the line, each channel as a cursor's arithmetic
   rounds down. Global at 80h over white: (o 128 + 255 127) / 255, 8F9FBFh; at 40h, C7CFDFh. Per pixel at a frame's kept alpha 40h
   over white: (255 64 + o 191) / 255, 576F9Fh; inverted, at BFh, C7CFDFh; premultiplied over 102030h, g + o 191 /
   255, 274F8Fh, and at BFh 183050h; white premultiplied holds at FFh; the top byte stays 40h. Keyed with alphas, where
   the key matches o x C0h, 183060h, and elsewhere white x 80h, 808080h; keyed plainly, o and white. Global where the
   key fails keeps the line. A frame scaled by 80h shows white as 808080h in each path, its kept alpha unscaled. */
static void
test_compose_overlay_merge(void)
{
    static const struct {
        gfx3d_merge_mode_t mode;
        int                alpha_inv;
        int                premultiplied;
        uint8_t            overlay_alpha;
        int                keyed;
        uint32_t           frame; /* ARGB8888, its alpha kept */
        uint32_t           want;
    } merges[] = {
        { GFX3D_MERGE_GLOBAL,    0, 0, 0x80, 0, 0xffffffff, 0xff8f9fbf },
        { GFX3D_MERGE_GLOBAL,    0, 0, 0x40, 0, 0xffffffff, 0xffc7cfdf },
        { GFX3D_MERGE_PER_PIXEL, 0, 0, 0x80, 0, 0x40ffffff, 0x40576f9f },
        { GFX3D_MERGE_PER_PIXEL, 1, 0, 0x80, 0, 0x40ffffff, 0x40c7cfdf },
        { GFX3D_MERGE_PER_PIXEL, 0, 1, 0x80, 0, 0x40102030, 0x40274f8f },
        { GFX3D_MERGE_PER_PIXEL, 1, 1, 0x80, 0, 0x40102030, 0x40183050 },
        { GFX3D_MERGE_PER_PIXEL, 0, 1, 0x80, 0, 0x40ffffff, 0x40ffffff },
        { GFX3D_MERGE_KEY_ALPHA, 0, 0, 0xc0, 1, 0xff123456, 0xff183060 },
        { GFX3D_MERGE_KEY_ALPHA, 0, 0, 0xc0, 1, 0xffffffff, 0xff808080 },
        { GFX3D_MERGE_KEY,       0, 0, 0xc0, 1, 0xff123456, 0xff204080 },
        { GFX3D_MERGE_KEY,       0, 0, 0xc0, 1, 0xffffffff, 0xffffffff },
        { GFX3D_MERGE_GLOBAL,    0, 0, 0x80, 1, 0xff102030, 0xff102030 }
    };
    static const struct {
        gfx3d_format_t format;
        uint32_t       raw;
        uint32_t       want;
    } scaled[] = {
        { GFX3D_FMT_XRGB8888, 0x00ffffff, 0xff808080 },
        { GFX3D_FMT_ARGB8888, 0x40ffffff, 0x40808080 },
        { GFX3D_FMT_RGB565,   0xffff,     0xff808080 },
        { GFX3D_FMT_I4,       0xff,       0xff808080 }
    };
    gfx3d_memory_t  scan_mem = { scan, SCAN };
    gfx3d_frame_t   f;
    gfx3d_overlay_t o;
    uint32_t        line[2];

    memset(&f, 0, sizeof(f));
    memset(&o, 0, sizeof(o));
    memset(scan, 0, SCAN);
    f.width                       = 1;
    f.height                      = 1;
    f.source.format               = GFX3D_FMT_ARGB8888;
    f.source.buffer.offset        = 0x100;
    f.keep_alpha                  = 1;
    o.width                       = 1;
    o.height                      = 1;
    o.source.format               = GFX3D_FMT_ARGB8888;
    o.source.buffer.pitch         = 64;
    o.step_x                      = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    o.step_y                      = o.step_x;
    o.merge.graphics_alpha        = 0x80;
    scan[0]                       = 0x80; /* o: 204080h */
    scan[1]                       = 0x40;
    scan[2]                       = 0x20;
    for (size_t n = 0; n < (sizeof(merges) / sizeof(merges[0])); n++) {
        o.merge.mode          = merges[n].mode;
        o.merge.alpha_inv     = merges[n].alpha_inv;
        o.merge.premultiplied = merges[n].premultiplied;
        o.merge.overlay_alpha = merges[n].overlay_alpha;
        o.key.mode            = merges[n].keyed ? GFX3D_KEY_EQUAL : GFX3D_KEY_OFF;
        o.key.mask            = 0xffffff;
        o.key.key             = 0x123456;
        for (int b = 0; b < 4; b++)
            scan[0x100 + b] = (uint8_t) (merges[n].frame >> (8 * b));
        line[0] = 0x5a5a5a5a;
        gfx3d_compose_frame(&scan_mem, &f, 0, line, 0, 1);
        gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
        if (line[0] != merges[n].want) {
            fprintf(stderr, "overlay merge case %zu: %08x\n", n, line[0]);
            failures++;
        }
    }

    f.keep_alpha  = 0;
    f.scaled      = 1;
    f.scale_alpha = 0x80;
    for (size_t n = 0; n < (sizeof(scaled) / sizeof(scaled[0])); n++) {
        f.source.format = scaled[n].format;
        f.keep_alpha    = scaled[n].format == GFX3D_FMT_ARGB8888;
        for (int b = 0; b < 4; b++)
            scan[0x100 + b] = (uint8_t) (scaled[n].raw >> (8 * b));
        for (f.width = 1; f.width <= 2; f.width++) { /* alone, and in a run of memory */
            line[0] = line[1] = 0x5a5a5a5a;
            gfx3d_compose_frame(&scan_mem, &f, 0, line, 0, 2);
            if (line[0] != scaled[n].want) {
                fprintf(stderr, "frame scaled case %zu width %u: %08x\n", n, f.width, line[0]);
                failures++;
            }
        }
    }
}

/* Signed chroma: U and V two's complement, as Apple's 'yuv2' stores them, read with their top bits flipped. A YUYV
   pixel of Y 80h, U and V 00h shows 828282h, the grey of U and V 80h, and without signed_chroma 00FF00h; halfway
   between pairs of U 10h and 30h a bilinear overlay reads U A0h, blue C3h under Y 80h and V 00h (80h), and without
   it U 20h, blue 0. A YUV420 source alike, its U and V in planes of their own. */
static void
test_compose_overlay_signed_chroma(void)
{
    static const gfx3d_format_t formats[2] = { GFX3D_FMT_YUYV, GFX3D_FMT_YUV420 };
    static const struct {
        uint8_t  u[2]; /* of pairs 0 and 1 */
        int      signed_chroma;
        uint32_t mask;
        uint32_t want;
    } cases[] = {
        { { 0x00, 0x00 }, 1, 0xffffff, 0x828282 },
        { { 0x00, 0x00 }, 0, 0xffffff, 0x00ff00 },
        { { 0x10, 0x30 }, 1, 0x0000ff, 0x0000c3 },
        { { 0x10, 0x30 }, 0, 0x0000ff, 0x000000 }
    };
    gfx3d_memory_t  scan_mem = { scan, SCAN };
    gfx3d_overlay_t o;
    uint32_t        line[1];

    memset(&o, 0, sizeof(o));
    o.width            = 1;
    o.height           = 1;
    o.step_x           = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    o.step_y           = o.step_x;
    o.chroma_x         = (gfx3d_step_t) { 1, 2, 2, INT32_MAX, 0 }; /* halfway between pairs 0 and 1 */
    o.filter_x         = 1;
    o.chroma[0].offset = 0x500;
    o.chroma[1].offset = 0x600;
    for (size_t n = 0; n < (sizeof(cases) / sizeof(cases[0])); n++)
        for (int f = 0; f < 2; f++) {
            memset(scan, 0, SCAN);
            memset(scan + 0x400, 0x80, 2); /* YUV420's Y */
            for (int p = 0; p < 2; p++) {
                scan[4 * p]     = 0x80; /* YUYV: Y, U, Y, V */
                scan[4 * p + 1] = cases[n].u[p];
                scan[4 * p + 2] = 0x80;
                scan[0x500 + p] = cases[n].u[p];
            }
            o.source.format        = formats[f];
            o.source.buffer.offset = f ? 0x400 : 0;
            o.signed_chroma        = cases[n].signed_chroma;
            line[0]                = 0x11000000;
            gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
            if ((line[0] & cases[n].mask) != cases[n].want) {
                fprintf(stderr, "overlay signed chroma case %zu format %d: %08x\n", n, f, line[0]);
                failures++;
            }
        }
}

/* An RGB source through the matrix: its widened channels filter, then go through yuv as a YUV pixel of Y its green, U
   its blue and V its red, then the palette. An RGB565 texel F800h shows FF0000h under the lane identity (red from V,
   green from Y, blue from U), 0000FFh with U and V swapped, B80000h under BT.601 (Y and U 0, V FFh), and without
   rgb_matrix FF0000h through neither. Texels 0000h and F800h filtered halfway under a ramp of e^2 / 510 show
   palette[80h]'s red, 20h, with rgb_matrix, and without it the mean of palette[00h]'s and palette[FFh]'s, 40h (the
   ramp twice, 08h). */
static void
test_compose_overlay_rgb_matrix(void)
{
    static const gfx3d_yuv_matrix_t identity = {
        { { 0, 0, 256 }, { 256, 0, 0 }, { 0, 256, 0 } },
        { 0,             0,             0             },
        8
    };
    static const gfx3d_yuv_matrix_t swapped = {
        { { 0, 256, 0 }, { 256, 0, 0 }, { 0, 0, 256 } },
        { 0,             0,             0             },
        8
    };
    static const gfx3d_yuv_matrix_t bt601; /* all zero */
    static const struct {
        const gfx3d_yuv_matrix_t *yuv;
        int                       rgb_matrix;
        int                       filtered;
        uint32_t                  want;
    } cases[] = {
        { &identity, 1, 0, 0xff0000 },
        { &swapped,  1, 0, 0x0000ff },
        { &bt601,    1, 0, 0xb80000 },
        { &swapped,  0, 0, 0xff0000 },
        { &identity, 1, 1, 0x200000 },
        { &identity, 0, 1, 0x400000 }
    };
    static uint32_t ramp[256];
    gfx3d_memory_t  scan_mem = { scan, SCAN };
    gfx3d_overlay_t o;
    uint32_t        line[1];

    for (int e = 0; e < 256; e++)
        ramp[e] = (uint32_t) (e * e / 510) * 0x010101u;
    memset(&o, 0, sizeof(o));
    memset(scan, 0, SCAN);
    o.width               = 1;
    o.height              = 1;
    o.source.format       = GFX3D_FMT_RGB565;
    o.source.buffer.pitch = 64;
    o.step_y              = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    scan[3]               = 0xf8; /* texel 1: F800h */
    for (size_t n = 0; n < (sizeof(cases) / sizeof(cases[0])); n++) {
        const int filtered = cases[n].filtered;

        scan[1]      = filtered ? 0x00 : 0xf8; /* texel 0 */
        o.step_x     = filtered ? (gfx3d_step_t) { 1, 2, 2, INT32_MAX, 0 } : o.step_y;
        o.filter_x   = filtered;
        o.palette    = filtered ? ramp : NULL;
        o.yuv        = *cases[n].yuv;
        o.rgb_matrix = cases[n].rgb_matrix;
        line[0]      = 0x11000000;
        gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
        if (line[0] != (0x11000000 | cases[n].want)) {
            fprintf(stderr, "overlay rgb matrix case %zu: %08x\n", n, line[0]);
            failures++;
        }
    }
}

/* Whether overlay o shows over a line pixel 5A5A5Ah, a colour it never takes. */
static int
video_key_shows(const gfx3d_overlay_t *o)
{
    gfx3d_memory_t scan_mem = { scan, SCAN };
    uint32_t       line[1]  = { 0x115a5a5a };

    gfx3d_compose_overlay(&scan_mem, o, 0, line, 0, 1);
    return line[0] != 0x115a5a5a;
}

/* The video key ahead of the matrix: graphics OFF, mix 0Ah (where video matched), video RANGE 700000h to 90FFFFh,
   V (red) 70h to 90h. A YUYV pixel of Y 10h, U and V 80h shows with video_ahead and not without, as it converts to
   black; halfway between pairs of V 60h and A0h a bilinear overlay keys on the mean 80h, the nearest V 60h not. V
   stored 00h keys under signed_chroma, V A0h under gains taking it to 80h, and V 80h under controls taking it to 0.
   An RGB565 texel F800h under an inverting ramp keys on its pixel 00FFFFh without rgb_matrix (red 00h to 10h), with
   video_ahead or not, and with rgb_matrix on its red FFh (F0h to FFh), not its pixel 47FFFFh. */
static void
test_compose_overlay_video_key(void)
{
    static uint32_t ramp[256];
    gfx3d_overlay_t o;

    for (int e = 0; e < 256; e++)
        ramp[e] = (uint32_t) (255 - e) * 0x010101u;
    memset(&o, 0, sizeof(o));
    memset(scan, 0, SCAN);
    o.width               = 1;
    o.height              = 1;
    o.source.format       = GFX3D_FMT_YUYV;
    o.source.buffer.pitch = 64;
    o.step_x              = (gfx3d_step_t) { 0, 1, 1, INT32_MAX, 0 };
    o.step_y              = o.step_x;
    o.chroma_x            = (gfx3d_step_t) { 1, 2, 2, INT32_MAX, 0 }; /* halfway between pairs 0 and 1 */
    o.keys.enable         = 1;
    o.keys.video          = (gfx3d_color_key_t) { GFX3D_KEY_RANGE, GFX3D_FMT_XRGB8888, 0, 0, 0x700000, 0x90ffff };
    o.keys.mix            = 0x0a;
    for (int p = 0; p < 2; p++) { /* Y, U, Y, V */
        scan[4 * p]     = 0x10;
        scan[4 * p + 1] = 0x80;
        scan[4 * p + 2] = 0x10;
        scan[4 * p + 3] = 0x80;
    }
    CHECK(!video_key_shows(&o));
    o.keys.video_ahead = 1;
    CHECK(video_key_shows(&o));

    scan[3] = 0x60; /* V of pairs 0 and 1 */
    scan[7] = 0xa0;
    CHECK(!video_key_shows(&o));
    o.filter_x = 1;
    CHECK(video_key_shows(&o));
    o.filter_x = 0;

    scan[3] = 0x00;
    CHECK(!video_key_shows(&o));
    o.signed_chroma = 1;
    CHECK(video_key_shows(&o));
    o.signed_chroma = 0;

    scan[3] = 0xa0;
    CHECK(!video_key_shows(&o));
    o.gains = (gfx3d_video_gains_t) { 1, 0, 0, 0, 0 }; /* U and V 128 */
    CHECK(video_key_shows(&o));
    memset(&o.gains, 0, sizeof(o.gains));

    scan[3]    = 0x80;
    o.controls = (gfx3d_video_controls_t) { 1, 4096, 0, 0, 0 }; /* U and V 0 */
    CHECK(video_key_shows(&o));
    memset(&o.controls, 0, sizeof(o.controls));

    o.source.format   = GFX3D_FMT_RGB565;
    o.palette         = ramp;
    scan[0]           = 0x00; /* F800h */
    scan[1]           = 0xf8;
    o.keys.video.low  = 0x000000;
    o.keys.video.high = 0x10ffff;
    CHECK(video_key_shows(&o));
    o.keys.video_ahead = 0;
    CHECK(video_key_shows(&o));
    o.keys.video_ahead = 1;
    o.rgb_matrix       = 1;
    CHECK(!video_key_shows(&o));
    o.keys.video.low  = 0xf00000;
    o.keys.video.high = 0xffffff;
    CHECK(video_key_shows(&o));
    o.keys.video_ahead = 0;
    CHECK(!video_key_shows(&o));
}

/* Grey g at ARGB8888 texel (u, v) of rows 64 bytes apart from base. */
static void
kernel_grey(uint32_t base, int u, int v, int g)
{
    for (int c = 0; c < 3; c++)
        scan[base + (uint32_t) v * 64 + (uint32_t) u * 4 + (uint32_t) c] = (uint8_t) g;
}

/* x's kernel for phase f, and phase 0's of y. */
static void
kernel_set(gfx3d_overlay_kernels_t *kn, int axis, int f, int a, int b, int c, int d)
{
    const int8_t w[4] = { (int8_t) a, (int8_t) b, (int8_t) c, (int8_t) d };

    memcpy(kn->taps[axis][0][f], w, sizeof(w));
}

/* An overlay's four-tap kernels on grey ARGB8888 texels 20 + 10 u, as gfx3d.h says: the phase the top three bits of
   what the step leaves, an exact place phase 0; taps 2^spacing apart, held to 0 to the limit; a column filtered along
   y and rounded and clamped before x; a tap of weight 0 read not at all. */
static void
test_compose_overlay_kernels(void)
{
    static gfx3d_overlay_kernels_t kn;
    gfx3d_memory_t                 scan_mem = { scan, SCAN };
    gfx3d_overlay_t                o;
    uint32_t                       line[1];

    memset(&o, 0, sizeof(o));
    memset(&kn, 0, sizeof(kn));
    memset(scan, 0, SCAN);
    for (int u = 0; u < 16; u++)
        kernel_grey(0, u, 0, 20 + 10 * u);
    for (int f = 0; f < 8; f++) {
        kernel_set(&kn, 0, f, 0, 32 - 4 * f, 4 * f, 0); /* a linear blend along x */
        kernel_set(&kn, 1, f, 0, 32, 0, 0);             /* the row itself along y */
    }
    o.width               = 1;
    o.height              = 1;
    o.source.format       = GFX3D_FMT_ARGB8888;
    o.source.buffer.pitch = 64;
    o.step_x              = (gfx3d_step_t) { 8, 16, 16, 15, 1 }; /* texel 0 and a half: phase 4 */
    o.step_y              = (gfx3d_step_t) { 0, 1, 1, 15, 1 };
    o.kernels             = &kn;
    line[0]               = 0;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x191919); /* (16 * 20 + 16 * 30 + 16) >> 5 */
    o.step_x.phase = 2;         /* an eighth: phase 1, (28 * 20 + 4 * 30 + 16) >> 5 */
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x151515);
    o.step_x.phase = 1; /* a sixteenth: phase 0, texel 0 */
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x141414);
    o.step_x.phase = 24; /* texel 1 and a half, its taps 0 to 3 */
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x232323);
    kn.x_spacing_log2[0] = 1; /* taps 0, 2, 4 and 6: between 2 and 4 */
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x323232);
    kn.x_spacing_log2[0] = 0;

    /* held: tap -1 reads texel 0, (-8 * 20 + 40 * 20 + 16) >> 5; past a limit of 3, tap 4 reads texel 3 */
    kernel_set(&kn, 0, 0, -8, 40, 0, 0);
    o.step_x.phase = 0;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x141414);
    kernel_set(&kn, 0, 0, 0, 0, 32, 0);
    o.step_x.phase = 48;
    o.step_x.limit = 3;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x323232);
    o.step_x.limit = 15;

    /* tap 3, texel 3, lies past the end of memory: read with a weight, so nothing shows, and not with none */
    for (int u = 0; u < 3; u++)
        kernel_grey(SCAN - 12, u, 0, 20 + 10 * u);
    o.source.buffer.offset = SCAN - 12;
    o.step_x.phase         = 16;
    kernel_set(&kn, 0, 0, 0, 32, 0, 0);
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x1e1e1e);
    kernel_set(&kn, 0, 0, 0, 32, 0, 1);
    line[0] = 0;
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0);

    /* column 0, rows 255 and 0, filters to 510 and holds at 255 before x halves it with column 1's 0 */
    memset(scan, 0, SCAN);
    kernel_grey(0, 0, 0, 255);
    o.source.buffer.offset = 0;
    o.step_x.phase         = 0;
    kernel_set(&kn, 0, 0, 0, 16, 16, 0);
    kernel_set(&kn, 1, 0, 0, 64, -32, 0);
    gfx3d_compose_overlay(&scan_mem, &o, 0, line, 0, 1);
    CHECK(line[0] == 0x808080);
}

/* A step of an overlay's axis: 16.16 or of a random denominator, held at times. */
static void
random_overlay_step(gfx3d_step_t *s, int limit)
{
    s->denominator = (scan_next() % 2) ? (1u << 12) : (1u << 20);
    s->phase       = scan_next() % (4 * s->denominator);
    if (scan_next() % 4 == 0)
        s->phase = (uint32_t) -(int32_t) (scan_next() % (3 * s->denominator));
    s->step  = (uint32_t) scan_range((int) (s->denominator / 8), (int) (s->denominator * 3));
    s->limit = limit;
    s->clamp = 1;
}

/* A step of an overlay's axis of any denominator, held, or not held and its accumulator wrapping past 2^32 along
   the line at times. */
static void
random_walk_step(gfx3d_step_t *s, int limit)
{
    s->denominator = (uint32_t) scan_range(2, 1 << 20);
    s->step        = (uint32_t) scan_range((int) (s->denominator / 8) + 1, (int) (s->denominator * 3));
    s->clamp       = scan_next() % 2;
    s->phase       = s->clamp ? (scan_next() % (4 * s->denominator)) : (0u - (uint32_t) scan_range(1, 100 * (int) s->step));
    s->limit       = limit;
}

/* The byte address of a frame's pixel (u, v), bytes wide, in rows or in tiles of 2^tw bytes by 2^th rows side by
   side along bands a pitch apart, as gfx3d.h's buffers lay them. */
static int64_t
ref_frame_address(const gfx3d_buffer_t *b, int u, int v, int bytes)
{
    const int64_t in_row = (int64_t) u * bytes;

    if (b->layout != GFX3D_LAYOUT_TILES)
        return (int64_t) b->offset + (int64_t) v * b->pitch + in_row;
    return (int64_t) b->offset + (int64_t) (v >> b->log2_tile_height) * b->pitch
        + ((in_row >> b->log2_tile_width) << (b->log2_tile_width + b->log2_tile_height))
        + ((int64_t) (v & ((1 << b->log2_tile_height) - 1)) << b->log2_tile_width) + (in_row & ((1 << b->log2_tile_width) - 1));
}

/* The alpha a frame keeps of its pixel raw of format: 1 and 4 bits repeated, 8 as they are, FFh without one. */
static uint32_t
ref_frame_alpha(gfx3d_format_t format, uint32_t raw)
{
    switch (format) {
        case GFX3D_FMT_ARGB1555:
            return (raw & 0x8000) ? 0xff : 0;
        case GFX3D_FMT_ARGB4444:
            return (raw >> 12) * 0x11;
        case GFX3D_FMT_ARGB8888:
            return raw >> 24;
        case GFX3D_FMT_AI88:
            return (raw >> 8) & 0xff;
        default:
            return 0xff;
    }
}

/* Frames of each format against a reference from gfx3d.h's words: in rows or tiles, widened either way, through a
   palette or none, with pixels and rows shown twice or four times, partly outside the source's memory or wrapping
   in it, at random rows of a line with a border; a stored pixel's top byte FFh, the border's as it was. The cases
   from 6000 are I4, either nibble first; from 7000 formats with an alpha, ARGB4444 and AI88 among them, half with
   keep_alpha; from 9000 every format, scaled by a random alpha. */
static void
test_compose_frame(void)
{
    static const gfx3d_format_t formats[9]  = { GFX3D_FMT_CI8, GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_RGB888,
                                                GFX3D_FMT_XRGB8888, GFX3D_FMT_ARGB8888, GFX3D_FMT_I4, GFX3D_FMT_ARGB4444,
                                                GFX3D_FMT_AI88 };
    static const int            bytes_of[9] = { 1, 2, 2, 3, 4, 4, 1, 2, 2 };
    static const int            alphas[4]   = { 7, 8, 2, 5 };
    static uint32_t             palette[256];
    gfx3d_memory_t              scan_mem = { scan, SCAN };
    uint32_t                    line[SCAN_LINE];
    uint32_t                    expected[SCAN_LINE];

    for (int n = 0; n < 10000; n++) {
        gfx3d_frame_t      f;
        const int          kind  = (n < 6000) ? (n % 6) : ((n < 7000) ? 6 : ((n < 9000) ? alphas[n % 4] : (n % 9)));
        const int          bytes = bytes_of[kind];
        const unsigned int s     = (unsigned int) (scan_next() % 3);
        const int          left  = scan_range(-(SCAN_EDGE >> s), 1);
        const int          right = scan_range(left, (SCAN_LINE - SCAN_EDGE) >> s);
        int                y;

        memset(&f, 0, sizeof(f));
        for (size_t i = 0; i < SCAN; i++)
            scan[i] = (uint8_t) scan_next();
        for (int e = 0; e < 256; e++)
            palette[e] = scan_next();
        f.x                    = scan_range(-30, 120);
        f.y                    = scan_range(-30, 100);
        f.width                = (unsigned int) scan_range(1, 200);
        f.height               = (unsigned int) scan_range(1, 100);
        f.source.format        = formats[kind];
        f.source.buffer.offset = (uint32_t) scan_range(0, SCAN);
        f.source.buffer.pitch  = (uint32_t) scan_range(1, 300);
        if (scan_next() % 3 == 0) { /* tiles of 32 to 128 bytes by 4 to 32 rows */
            f.source.buffer.layout           = GFX3D_LAYOUT_TILES;
            f.source.buffer.log2_tile_width  = 5 + scan_next() % 3;
            f.source.buffer.log2_tile_height = 2 + scan_next() % 4;
            f.source.buffer.pitch            = (uint32_t) scan_range(1, 4) << (f.source.buffer.log2_tile_width + f.source.buffer.log2_tile_height);
        }
        f.source.wrap = scan_next() % 2;
        if (f.source.format == GFX3D_FMT_I4)
            f.source.lsb_first = scan_next() % 2;
        f.src_x       = scan_range(-4, 40);
        f.src_y       = scan_range(-4, 40);
        f.widen       = (gfx3d_widen_t) (scan_next() % 3);
        f.palette     = (scan_next() % 2) ? palette : NULL;
        f.x_shift     = s;
        f.y_shift     = scan_next() % 2;
        if (n >= 7000)
            f.keep_alpha = scan_next() % 2;
        if (n >= 9000) {
            f.scaled      = 1;
            f.scale_alpha = (uint8_t) scan_next();
        }
        y = scan_range(f.y - 4, f.y + (int) f.height + 4);
        for (int x = 0; x < SCAN_LINE; x++)
            line[x] = scan_next();
        memcpy(expected, line, sizeof(line));
        for (int x = left; x < right; x++) {
            const int i   = x - f.x;
            const int j   = y - f.y;
            const int u   = f.src_x + i;
            int       ok  = 1;
            uint32_t  raw = 0;
            uint32_t  rgb;
            uint32_t  alpha = 0xff;
            int64_t   a;

            if ((i < 0) || (i >= (int) f.width) || (j < 0) || (j >= (int) f.height))
                continue;
            if (f.source.format == GFX3D_FMT_I4) { /* pixel u in byte floor(u / 2), the even one on top unless lsb_first */
                const int top = f.source.lsb_first ? (u & 1) : !(u & 1);

                a   = ref_frame_address(&f.source.buffer, (u - (u & 1)) / 2, f.src_y + (j >> f.y_shift), 1);
                raw = ref_wrapped_byte(f.source.wrap, a, &ok);
                raw = top ? (raw >> 4) : (raw & 15);
                rgb = f.palette ? f.palette[raw] : raw * 0x111111u;
            } else {
                a = ref_frame_address(&f.source.buffer, u, f.src_y + (j >> f.y_shift), bytes);
                for (int b = 0; b < bytes; b++)
                    raw |= (uint32_t) ref_wrapped_byte(f.source.wrap, a + b, &ok) << (8 * b);
                rgb = ref_layer_color(f.source.format, raw, f.widen, f.palette);
                if (f.keep_alpha)
                    alpha = ref_frame_alpha(f.source.format, raw);
            }
            if (!ok)
                continue;
            if (f.scaled) {
                uint32_t dim = 0;

                for (int sh = 0; sh < 24; sh += 8)
                    dim |= (((rgb >> sh) & 0xff) * f.scale_alpha / 255) << sh;
                rgb = dim;
            }
            for (int c = 0; c < (1 << s); c++) {
                const int col = x * (1 << s) + c + SCAN_EDGE;

                expected[col] = (alpha << 24) | (rgb & 0xffffff);
            }
        }
        gfx3d_compose_frame(&scan_mem, &f, y, line + SCAN_EDGE, left, right);
        if (memcmp(line, expected, sizeof(line))) {
            fprintf(stderr, "compose frame case %d: format %d not as the reference\n", n, f.source.format);
            failures++;
        }
    }

    /* an I4 pixel alone in its byte's run, past the end of memory: with wrap its byte is read from the start, the
       top nibble 9 shown as grey 99h; without wrap it shows nothing */
    {
        gfx3d_frame_t f = { 0 };

        f.width                = 1;
        f.height               = 1;
        f.source.format        = GFX3D_FMT_I4;
        f.source.buffer.offset = SCAN + 3;
        f.source.wrap          = 1;
        scan[3]                = 0x9c;
        line[0]                = 0x5a5a5a5a;
        gfx3d_compose_frame(&scan_mem, &f, 0, line, 0, 1);
        CHECK(line[0] == 0xff999999);
        f.source.wrap = 0;
        line[0]       = 0x5a5a5a5a;
        gfx3d_compose_frame(&scan_mem, &f, 0, line, 0, 1);
        CHECK(line[0] == 0x5a5a5a5a);

        /* nor does one in a Morton order, which holds no nibbles */
        f.source.buffer.offset = 3;
        f.source.buffer.layout = GFX3D_LAYOUT_MORTON;
        line[0]                = 0x5a5a5a5a;
        gfx3d_compose_frame(&scan_mem, &f, 0, line, 0, 1);
        CHECK(line[0] == 0x5a5a5a5a);
    }
}

/* 4-bit channels widen as 5- and 6-bit ones do: ARGB4444 8A5Fh shows AA55FFh repeated or scaled, A050F0h with zero
   low bits, and through a palette each channel's entry. An AI88 pixel is a CI8 index in its low byte and its alpha in
   the high one: 4007h through a palette shows entry 7, without one grey 07h. With keep_alpha the line's top byte
   holds the pixel's alpha: ARGB4444's 8 as 88h, AI88's 40h, ARGB1555's bit as 00h or FFh, ARGB8888's own, FFh for a
   format without one; without keep_alpha FFh. Four pixels read as a run of memory, one alone. */
static void
test_compose_frame_alpha(void)
{
    static uint32_t ramp[256];
    static const struct {
        gfx3d_format_t format;
        uint32_t       raw;
        gfx3d_widen_t  widen;
        int            ramped;
        uint32_t       want; /* with keep_alpha */
    } cases[] = {
        { GFX3D_FMT_ARGB4444, 0x8a5f,     GFX3D_WIDEN_REPEAT, 0, 0x88aa55ff },
        { GFX3D_FMT_ARGB4444, 0x8a5f,     GFX3D_WIDEN_ZERO,   0, 0x88a050f0 },
        { GFX3D_FMT_ARGB4444, 0x8a5f,     GFX3D_WIDEN_SCALE,  0, 0x88aa55ff },
        { GFX3D_FMT_ARGB4444, 0x8a5f,     GFX3D_WIDEN_REPEAT, 1, 0x8855aa00 }, /* the ramp inverts each channel */
        { GFX3D_FMT_AI88,     0x4007,     GFX3D_WIDEN_REPEAT, 1, 0x40345678 },
        { GFX3D_FMT_AI88,     0x4007,     GFX3D_WIDEN_REPEAT, 0, 0x40070707 },
        { GFX3D_FMT_ARGB1555, 0x7fff,     GFX3D_WIDEN_REPEAT, 0, 0x00ffffff },
        { GFX3D_FMT_ARGB1555, 0x8000,     GFX3D_WIDEN_REPEAT, 0, 0xff000000 },
        { GFX3D_FMT_ARGB8888, 0x12345678, GFX3D_WIDEN_REPEAT, 0, 0x12345678 },
        { GFX3D_FMT_XRGB8888, 0x12345678, GFX3D_WIDEN_REPEAT, 0, 0xff345678 },
        { GFX3D_FMT_RGB565,   0xffff,     GFX3D_WIDEN_REPEAT, 0, 0xffffffff },
        { GFX3D_FMT_CI8,      0x07,       GFX3D_WIDEN_REPEAT, 1, 0xff345678 }
    };
    gfx3d_memory_t scan_mem = { scan, SCAN };
    uint32_t       line[4];

    for (int e = 0; e < 256; e++)
        ramp[e] = (uint32_t) (255 - e) * 0x010101u;
    ramp[7] = 0x12345678;
    for (size_t n = 0; n < (sizeof(cases) / sizeof(cases[0])); n++) {
        gfx3d_frame_t      f;
        const unsigned int bytes = gfx3d_bytes_per_pixel(cases[n].format);

        memset(&f, 0, sizeof(f));
        memset(scan, 0, SCAN);
        f.height              = 1;
        f.source.format       = cases[n].format;
        f.source.buffer.pitch = 64;
        f.widen               = cases[n].widen;
        f.palette             = cases[n].ramped ? ramp : NULL;
        for (unsigned int i = 0; i < 4; i++)
            for (unsigned int b = 0; b < bytes; b++)
                scan[i * bytes + b] = (uint8_t) (cases[n].raw >> (8 * b));
        for (f.keep_alpha = 0; f.keep_alpha < 2; f.keep_alpha++) {
            const uint32_t want = f.keep_alpha ? cases[n].want : (0xff000000u | cases[n].want);

            for (f.width = 1; f.width <= 4; f.width += 3) {
                for (int x = 0; x < 4; x++)
                    line[x] = 0x5a5a5a5a;
                gfx3d_compose_frame(&scan_mem, &f, 0, line, 0, 4);
                for (unsigned int x = 0; x < 4; x++)
                    if (line[x] != ((x < f.width) ? want : 0x5a5a5a5a)) {
                        fprintf(stderr, "frame alpha case %zu: keep_alpha %d width %u pixel %u %08x\n", n, f.keep_alpha, f.width, x,
                                line[x]);
                        failures++;
                    }
            }
        }
    }
}

static void
test_compose_overlay(void)
{
    static const gfx3d_format_t sources[] = { GFX3D_FMT_YUYV, GFX3D_FMT_UYVY, GFX3D_FMT_YUV420, GFX3D_FMT_YUV410,
                                              GFX3D_FMT_ARGB1555, GFX3D_FMT_RGB565, GFX3D_FMT_ARGB8888 };
    static const gfx3d_format_t frames[]  = { GFX3D_FMT_CI8, GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888 };
    gfx3d_memory_t              scan_mem  = { scan, SCAN };
    gfx3d_scanout_t            *scanout   = gfx3d_scanout_create(3);
    uint32_t                    line[SCAN_LINE];
    uint32_t                    queued[SCAN_LINE];
    uint32_t                    expected[SCAN_LINE];

    static uint32_t                palette[256];
    static gfx3d_overlay_kernels_t kernels;

    for (int n = 0; n < 33000; n++) {
        gfx3d_overlay_t    o;
        const int          added  = n >= 3000;  /* the cases before keep every field gfx3d.h added for the ATI Mach64 zero */
        const int          r128   = n >= 6000;  /* and those before keep the ATI Rage 128's zero */
        const int          tdfx   = n >= 9000;  /* and those before the 3dfx Banshee's: widen and a palette */
        const int          taps   = n >= 12000; /* and those before four-tap kernels */
        const int          blanks = n >= 15000; /* and those before blank rows */
        const int          merges = n >= 18000; /* and those before a merge */
        const int          signs  = n >= 21000; /* and those before signed chroma */
        const int          lanes  = n >= 24000; /* and those before an RGB source through the matrix */
        const int          ahead  = n >= 27000; /* and those before a video key ahead of the matrix */
        const int          walks  = n >= 30000; /* and those before steps of any denominator, or wrapping along x */
        const unsigned int s     = r128 ? (unsigned int) (scan_next() % 2) : 0;
        const int          left  = scan_range(-(SCAN_EDGE >> s), 1);
        const int          right = scan_range(left, (SCAN_LINE - SCAN_EDGE) >> s);
        int                y;

        memset(&o, 0, sizeof(o));
        for (size_t i = 0; i < SCAN; i++)
            scan[i] = (uint8_t) scan_next();
        o.x                    = scan_range(-30, 120);
        o.y                    = scan_range(-30, 100);
        o.width                = (unsigned int) scan_range(1, 200);
        o.height               = (unsigned int) scan_range(1, 100);
        o.source.format        = added ? sources[(tdfx && !taps) ? (4 + scan_next() % 3) : (scan_next() % 7)] : ((n % 2) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY);
        o.source.buffer.pitch  = (uint32_t) scan_range(1, 200) * 4;
        o.source.buffer.offset = (uint32_t) scan_range(0, SCAN);
        o.src_x                = scan_range(0, 8);
        o.src_y                = scan_range(0, 8);
        o.step_x.denominator = o.step_y.denominator = 1u << 20;
        o.step_x.phase                              = scan_next() & 0xfffff;
        o.step_y.phase                              = scan_next() % (1u << 22);
        o.step_x.step                               = (uint32_t) scan_range(1 << 17, 1 << 22);
        o.step_y.step                               = (scan_next() % 4) ? (uint32_t) scan_range(1 << 17, 1 << 22) : (scan_next() | 0x80000000u);
        o.step_x.limit                              = (scan_next() % 3) ? scan_range(0, 100) : INT32_MAX;
        o.step_y.limit                              = scan_range(0, 100);
        o.step_x.clamp                              = o.step_x.limit != INT32_MAX;
        o.step_y.clamp                              = 1;
        if (scan_next() % 2) {
            o.controls.enable     = 1;
            o.controls.contrast   = scan_range(0, 0x2000);
            o.controls.brightness = (int16_t) scan_next() % 64;
            o.controls.cosine     = (int16_t) scan_range(-0x1800, 0x1800);
            o.controls.sine       = (int16_t) scan_range(-0x1800, 0x1800);
            o.yuv                 = (gfx3d_yuv_matrix_t) {
                { { 298, 0, 459 }, { 298, -55, -136 }, { 298, 541, 0 } },
                { 128,             128,                128             },
                8
            };
        }
        if (added) {
            for (int c = 0; c < 2; c++) {
                o.chroma[c].offset = (uint32_t) scan_range(0, SCAN);
                o.chroma[c].pitch  = (uint32_t) scan_range(1, 100);
            }
            o.filter_x    = scan_next() % 2;
            o.filter_y    = scan_next() % 2;
            o.weight_bits = (unsigned int) scan_range(0, 10);
            o.halves      = scan_next() % 2;
            o.hold_log2   = (unsigned int) scan_range(0, 3);
            if (scan_next() % 2) {
                random_overlay_step(&o.step_x, scan_range(0, 100));
                random_overlay_step(&o.step_y, scan_range(0, 100));
            }
            if (scan_next() % 2)
                random_overlay_step(&o.chroma_x, scan_range(0, 50));
        }
        y = scan_range(o.y - 4, o.y + (int) o.height + 4);
        for (int x = 0; x < SCAN_LINE; x++)
            line[x] = scan_next();
        if (scan_next() % 2) {
            o.key.mode = GFX3D_KEY_EQUAL;
            o.key.mask = 0xffffff;
            o.key.key  = 0x123456;
            for (int x = 0; x < SCAN_LINE; x++)
                if (scan_next() % 2)
                    line[x] = (line[x] & 0xff000000) | 0x123456;
        }
        if (added && (scan_next() % 2)) {
            static const gfx3d_key_mode_t modes[3] = { GFX3D_KEY_OFF, GFX3D_KEY_EQUAL, GFX3D_KEY_NOT_EQUAL };

            o.keys.enable              = 1;
            o.keys.frame.format        = frames[scan_next() % 4];
            o.keys.frame.buffer.offset = (uint32_t) scan_range(0, SCAN);
            o.keys.frame.buffer.pitch  = (uint32_t) scan_range(1, 400);
            o.keys.frame.wrap          = scan_next() % 2;
            o.keys.graphics.mode       = modes[scan_next() % 3];
            o.keys.graphics.mask       = (scan_next() % 2) ? 0xffffff : 0x0f0f0f;
            o.keys.graphics.key        = scan_next() & 0x0f0f0f;
            o.keys.video.mode          = modes[scan_next() % 3];
            o.keys.video.mask          = (scan_next() % 2) ? 0xffffff : 0x808080;
            o.keys.video.key           = scan_next() & 0x808080;
            o.keys.mix                 = (uint8_t) (scan_next() & 15);
            o.keys.frame_dx            = r128 ? scan_range(-8, 8) : 0;
            o.keys.frame_dy            = r128 ? scan_range(-8, 8) : 0;
        }
        if (tdfx) {
            o.widen = (gfx3d_widen_t) (scan_next() % 3);
            if (scan_next() % 2) {
                for (int e = 0; e < 256; e++)
                    palette[e] = scan_next();
                o.palette = palette;
            }
        }
        if (r128) {
            o.x_shift     = s;
            o.y_shift     = scan_next() % 2;
            o.source.wrap = scan_next() % 2;
            if (ref_planar(o.source.format) && (scan_next() % 2)) {
                o.planar_steps = 1;
                for (int c = 0; c < 2; c++) {
                    o.chroma_src_x[c] = scan_range(0, 8);
                    random_overlay_step(&o.planar_x[c], scan_range(0, 50));
                }
                o.chroma_src_y = scan_range(0, 8);
                random_overlay_step(&o.planar_y, scan_range(0, 50));
            }
            if (scan_next() % 2) {
                o.gains.enable     = 1;
                o.gains.brightness = scan_range(-64, 64);
                o.gains.u_gain     = scan_range(0, 32);
                o.gains.v_gain     = scan_range(0, 32);
                o.gains.shift      = 4;
            }
            if (scan_next() % 2) {
                gfx3d_subpicture_t *sp = &o.subpicture;

                sp->enable         = 1;
                sp->pixels.offset  = (uint32_t) scan_range(0, SCAN);
                sp->pixels.pitch   = (uint32_t) scan_range(1, 64);
                sp->wrap           = scan_next() % 2;
                sp->x_phase        = scan_next() % (16u << 16);
                sp->x_step         = (uint32_t) scan_range(1 << 14, 1 << 17);
                sp->y_phase        = scan_next() % (16u << 16);
                sp->y_step         = (uint32_t) scan_range(1 << 14, 1 << 17);
                sp->left           = scan_range(0, 20);
                sp->right          = sp->left + scan_range(-2, 60);
                sp->top            = scan_range(0, 20);
                sp->bottom         = sp->top + scan_range(-2, 60);
                sp->color_contrast = scan_next();
                sp->highlight      = scan_next();
                sp->hl_left        = scan_range(0, 40);
                sp->hl_right       = sp->hl_left + scan_range(-4, 30);
                sp->hl_top         = scan_range(0, 40);
                sp->hl_bottom      = sp->hl_top + scan_range(-4, 30);
                for (int e = 0; e < 16; e++)
                    sp->palette[e] = scan_next() & 0xffffff;
            }
        }
        if (taps && (scan_next() % 4)) { /* weights -16 to 48, a quarter of them 0, so sums run past 0 to 255 */
            int8_t *w = &kernels.taps[0][0][0][0];

            for (size_t t = 0; t < sizeof(kernels.taps); t++)
                w[t] = (int8_t) ((scan_next() % 4) ? scan_range(-16, 49) : 0);
            for (int p = 0; p < 2; p++)
                kernels.x_spacing_log2[p] = (unsigned int) scan_range(0, 3);
            o.kernels = &kernels;
        }
        if (blanks)
            for (int k = 0; k < 2; k++)
                if (scan_next() % 4) {
                    o.blank_top[k]   = scan_range(-8, 9);
                    o.active_rows[k] = (unsigned int) scan_range(1, 40);
                    o.blank[k]       = scan_next() & 0xffffff;
                }
        if (merges) {
            o.merge.mode           = (gfx3d_merge_mode_t) (scan_next() % 4);
            o.merge.graphics_alpha = (uint8_t) scan_next();
            o.merge.overlay_alpha  = (uint8_t) scan_next();
            o.merge.alpha_inv      = scan_next() % 2;
            o.merge.premultiplied  = scan_next() % 2;
        }
        if (signs)
            o.signed_chroma = scan_next() % 2;
        if (lanes)
            o.rgb_matrix = scan_next() % 2;
        if (ahead)
            o.keys.video_ahead = scan_next() % 2;
        if (walks) {
            gfx3d_step_t *axes[4] = { &o.step_x, &o.chroma_x, &o.planar_x[0], &o.planar_x[1] };

            for (int a = 0; a < 4; a++)
                if (scan_next() % 2)
                    random_walk_step(axes[a], scan_range(0, 100));
        }
        memcpy(expected, line, sizeof(line));
        memcpy(queued, line, sizeof(line));
        for (int x = left; x < right; x++) {
            const int i = x - o.x;
            const int j = y - o.y;
            int       stores;

            if ((i >= 0) && (i < (int) o.width) && (j >= 0) && (j < (int) o.height))
                for (int c = 0; c < (1 << o.x_shift); c++) {
                    const int      col = x * (1 << o.x_shift) + c + SCAN_EDGE;
                    const uint32_t p   = ref_overlay_pixel(&o, i, j, x, y, line[col], &stores);

                    expected[col] = ref_overlay_merge(&o, line[col], p, stores);
                }
        }
        gfx3d_compose_overlay(&scan_mem, &o, y, line + SCAN_EDGE, left, right);
        if (memcmp(line, expected, sizeof(line))) {
            fprintf(stderr, "compose overlay case %d: not as the reference\n", n);
            failures++;
        }
        if (!(n % 4)) { /* on a worker, the description and its tables changed once queued */
            gfx3d_scanout_overlay(scanout, &scan_mem, &o, y, queued + SCAN_EDGE, left, right);
            memset(&o, 0xa5, sizeof(o));
            memset(palette, 0x5a, sizeof(palette));
            memset(&kernels, 0x5a, sizeof(kernels));
            gfx3d_scanout_finish(scanout);
            if (memcmp(queued, expected, sizeof(queued))) {
                fprintf(stderr, "compose overlay case %d: not as the reference through the scanout\n", n);
                failures++;
            }
        }
    }
    gfx3d_scanout_close(scanout);
}

/* A frame's overlay lines queued on three workers at once, keyed and through kernels or two taps, each as
   gfx3d_compose_overlay composes it, the caller's memory struct its source names gone once queued; composed at once
   without workers; and deferred, untouched until the finish composes them. */
static void
test_scanout_lines(void)
{
    enum { SO_ROWS = 120, SO_WIDTH = 160 };
    static uint32_t                lines[SO_ROWS][SO_WIDTH];
    static uint32_t                expected[SO_ROWS][SO_WIDTH];
    static uint32_t                before[SO_ROWS][SO_WIDTH];
    static gfx3d_overlay_kernels_t kernels;
    const gfx3d_memory_t           mem = { scan, SCAN };

    for (int round = 0; round < 10; round++) {
        const int        defer  = round >= 8;
        gfx3d_scanout_t *s      = gfx3d_scanout_create(defer ? GFX3D_SCANOUT_DEFERRED : (round < 6) ? 3 : 0);
        gfx3d_memory_t   caller = mem;
        gfx3d_overlay_t  o;
        gfx3d_cursor_t   c;

        for (size_t i = 0; i < SCAN; i++)
            scan[i] = (uint8_t) scan_next();
        memset(&o, 0, sizeof(o));
        o.x                    = scan_range(-10, 40);
        o.y                    = scan_range(-10, 40);
        o.width                = (unsigned int) scan_range(40, 200);
        o.height               = (unsigned int) scan_range(20, 100);
        o.source.format        = (round % 2) ? GFX3D_FMT_YUV420 : GFX3D_FMT_YUYV;
        o.source.buffer.pitch  = 256;
        o.source.buffer.offset = 0x1000;
        o.chroma[0].offset     = 0x8000;
        o.chroma[0].pitch      = 128;
        o.chroma[1].offset     = 0xc000;
        o.chroma[1].pitch      = 128;
        o.step_x.denominator = o.step_y.denominator = 1u << 20;
        o.step_x.step                               = (uint32_t) scan_range(1 << 18, 1 << 21);
        o.step_y.step                               = (uint32_t) scan_range(1 << 18, 1 << 21);
        o.step_x.limit = o.step_y.limit = 100;
        o.step_x.clamp = o.step_y.clamp = 1;
        o.filter_x = o.filter_y = 1;
        o.key.mode              = GFX3D_KEY_EQUAL;
        o.key.mask              = 0x0f;
        o.key.key               = 0x05;
        o.source.buffer.memory  = &caller;
        if (round % 4 >= 2) {
            int8_t *w = &kernels.taps[0][0][0][0];

            for (size_t t = 0; t < sizeof(kernels.taps); t++)
                w[t] = (int8_t) scan_range(-16, 49);
            o.kernels = &kernels;
        }
        for (int y = 0; y < SO_ROWS; y++)
            for (int x = 0; x < SO_WIDTH; x++)
                lines[y][x] = expected[y][x] = before[y][x] = scan_next();
        /* a cursor over the overlay's rows, its rows from the caller's memory or from the one composed from */
        memset(&c, 0, sizeof(c));
        c.kind          = (round % 2) ? GFX3D_CURSOR_PREMULTIPLIED : GFX3D_CURSOR_AND_XOR;
        c.x             = scan_range(-20, 120);
        c.y             = scan_range(0, 60);
        c.width         = 64;
        c.height        = 32;
        c.buffer.offset = 0xe000;
        c.buffer.pitch  = 256;
        c.buffer.memory = (round % 4 < 2) ? &caller : NULL;
        c.colors[0]     = scan_next();
        c.colors[1]     = scan_next();
        for (int y = 0; y < SO_ROWS; y++) {
            gfx3d_compose_overlay(&caller, &o, y, expected[y], 0, SO_WIDTH);
            gfx3d_scanout_overlay(s, &caller, &o, y, lines[y], 0, SO_WIDTH);
            if (round % 3) {
                gfx3d_compose_cursor(&caller, &c, y, expected[y], 0, SO_WIDTH);
                gfx3d_scanout_cursor(s, &caller, &c, y, lines[y], 0, SO_WIDTH);
            }
        }
        memset(&caller, 0, sizeof(caller));
        if (defer)
            CHECK(!memcmp(lines, before, sizeof(lines)) && memcmp(lines, expected, sizeof(lines)));
        gfx3d_scanout_finish(s);
        CHECK(!memcmp(lines, expected, sizeof(lines)));
        gfx3d_scanout_close(s);
    }
}

int
main(void)
{
    test_shared_edge_covers_once();
    test_huge_triangle_covers_the_clip();
    test_coverage();
    test_guard();
    test_guard_sampled();
    test_guard_reads();
    test_triangle_planes();
    test_dudv88_texel();
    test_rgba8888();
    test_bump_moves_coordinates();
    test_attr_floats();
    test_attr_pad_unread();
    test_three_textures();
    test_cube_map();
    test_cube_face_sizes();
    test_cube_face_order();
    test_cube_map_beside_texture();
    test_batch_keeps_each_state();
    test_guard_drew_triangle();
    test_dither_full_range();
    test_dither_rage_pro();
    test_dither_red_max();
    test_fog_table_w();
    test_fog_table_w_unit();
    test_combine_keys();
    test_w_float();
    test_depth_sources();
    test_z_float();
    test_byte_xor();
    test_depth_slope_bias();
    test_depth_slope_outline();
    test_depth_w_fixed();
    test_paged_memory();
    test_morton_index();
    test_morton_texture();
    test_texel_order();
    test_texel_order_places();
    test_block_order();
    test_vq_texture();
    test_zero_extend_color();
    test_yuv_matrix();
    test_planar_yuv_texture();
    test_anisotropy();
    test_filter_cells();
    test_lod_rules();
    test_triangle_lod();
    test_morton_buffers();
    test_swizzle_address();
    test_swizzle_run();
    test_swizzle_span();
    test_swizzle_buffers();
    test_swizzle_copies();
    test_memory_written();
    test_batch_other_pages();
    test_nan_attributes_draw_zero();
    test_steps_are_not_fused();
    test_depth_keeps_nearer();
    test_count_passed();
    test_count_pixels();
    test_wrap_modes();
    test_jit_refuses_wraps();
    test_wrap_mirror_complement();
    test_rgb565_round_trip();
    test_fill();
    test_fill_stays_in_memory();
    test_fill_paged();
    test_tiled_buffer();
    test_interleaved_rows();
    test_renderer_software();
    test_renderer_fill();
    test_renderer_interleaved();
    test_compose_cursor();
    test_cursor_doubled();
    test_cursor_inverts_and_repeats();
    test_cursor_and_color_straight();
    test_cursor_pairs();
    test_compose_overlay();
    test_scanout_lines();
    test_compose_frame();
    test_compose_frame_alpha();
    test_compose_overlay_rage128();
    test_compose_overlay_ramp();
    test_compose_overlay_kernels();
    test_compose_overlay_blank_rows();
    test_compose_overlay_merge();
    test_compose_overlay_signed_chroma();
    test_compose_overlay_rgb_matrix();
    test_compose_overlay_video_key();
    test_overlay_mach64_filter();
    test_point();
    test_color_op_and_texel_offset();
    test_wide_line();
    test_triangles_unchanged_by_spans();
    test_spans_read_their_sums();
    test_spans_share_the_pixel_pipeline();
    test_spans_sample_as_the_3d_rage();
    test_span_alpha_mask();
    test_spans_pack_as_the_3d_rage();
    test_span_states_refused();
    test_guard_drew_spans();
    test_batch_matches_serial();
    test_batch_flushes_before_overlap();
    test_batch_flushes_across_buffers();
    test_batch_flushes_after_stencil();
    test_buffer_memory();
    test_line_walk();
    test_line_attributes();
    test_line_renderer();
    test_line_stipple();
    test_batch_flushes_on_target_change();
    test_batch_draws_past_the_row_at_once();
    test_batch_tiled_level_bands();
    test_batch_keeps_palette();
    test_batch_keeps_palettes_of_many_states();
    test_jit_cache();
    test_unread_stages();
    test_jit_keeps_held_spans();
    test_jit_verify();
    test_compiled_rows();
    test_texel_fast_path();
    test_jit_host_matches_interpreter();
#if defined(GFX3D_JIT_X86_64) || defined(GFX3D_JIT_ARM64)
    test_jit_tiled_levels_inline();
#endif
    test_jit_texture_formats();
    test_jit_color_op_and_texel_offset();
    test_jit_texel_keys();
    test_jit_buffer_memory();
    test_jit_level_memory();
    test_jit_register_combiner();
    test_jit_bilinear_whole_fraction();
    test_jit_combine_operands();
    test_jit_unit_products();
    test_jit_depth_shift();
    test_jit_blends();
    test_jit_blend_arithmetic();
    test_jit_blend_constant();
    test_jit_cells_triangle_w_order();
    test_jit_depth_under_color();
    test_jit_perspective_odd_w();
    test_jit_footprint_edges();
    test_jit_depth_written_before_color();
    test_atlas_packs_and_merges();
    test_presets_match_texture_functions();
    test_fog_preset();
    test_combine_units();
    test_detail_factor();
    test_detail_factor_lod();
    test_jit_detail_factor();
    test_jit_alpha_in_depth();
    test_jit_dither_subtract();
    test_jit_dither_kinds();
    test_jit_truncating_products();
    test_jit_wrap_mirror_complement();
    test_jit_texel_order();
    test_jit_vq_texture();
    test_jit_filter_cells();
    test_jit_lod_rules();
    test_jit_min_lod();
    test_blend_ops();
    test_blend_constant();
    test_renderer_blend_constant();
    test_blend_signed();
    test_renderer_blend_signed();
    test_target_channels();
    test_renderer_target_channels();
    test_smooth();
    test_renderer_smooth();
    test_smooth_stipple();
    test_blend_sum_once();
    test_alpha_in_depth();
    test_dest_key();
    test_constant_color();
    test_dither_subtract();
    test_truncating_products();
    test_unit_products();
    test_select_bits();
    test_blend_prefog_color();
    test_register_combiner();
    test_register_combiner_nv4();
    test_register_combiner_mux_lsb();
    test_register_combiner_draws();
    test_signed_channels();
    test_bump_luminance();
    test_stencil();
    test_stipple_and_table_fog();
    test_raster_operation();
    test_combine_operands();
    test_far_texture_coordinates();
    test_texture_border();
    test_texel_keys();
    test_key_rules();
    test_texture_formats_more();
    test_texture_blocks();
    test_texture_tiled_levels();
    test_clip_rects();
    test_texture_plan();
    test_texture_min_lod();
    test_level_memory();
    test_level_of_detail_is_exact();
    test_footprint_lod();
    test_footprint_lod_buckets();
    test_texcache_finds_and_orders();
    test_texcache_changes();
    test_level_parity();

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
