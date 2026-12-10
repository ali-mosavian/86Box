/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a host GPU backend of the triangle pipeline, named on
 *          the command line: what it puts into video memory against what
 *          the software pipeline does. Skipped on hosts that cannot run
 *          it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <86box/gfx3d.h>
#include "gfx3d_queue.h"
#include "gfx3d_swizzle_blocks.h"

#define SKIPPED 77 /* the exit code ctest counts as skipped */
#define WIDTH   96
#define HEIGHT  80
#define VRAM    (1 << 20)
#define DEPTH   (VRAM / 2)
#define TEXELS  (VRAM / 4) /* where textures start */
/* pixels a case may differ in by more than its steps: a texel or a rounding right on a boundary may go the other
   way in single precision */
#define OUTLIERS 4

static int failures;

void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}
static uint8_t        gpu_vram[VRAM];
static uint8_t        cpu_vram[VRAM];
static uint8_t        texture_ram[1 << 16]; /* memory of the chip's own that both read */
static uint8_t        other_ram[VRAM];      /* and that both draw to */
static uint32_t       palette[256];
static gfx3d_memory_t gpu_mem     = { gpu_vram, VRAM };
static gfx3d_memory_t cpu_mem     = { cpu_vram, VRAM };
static gfx3d_memory_t texture_mem = { texture_ram, sizeof(texture_ram) };
static gfx3d_memory_t other_mem   = { other_ram, VRAM };
static uint32_t       rng         = 12345;

static uint32_t
next(void)
{
    rng = rng * 1103515245 + 12345;
    return rng >> 8;
}

static float
coord(int range)
{
    return (float) (next() % (uint32_t) (range * 16)) / 16.0f - 4.0f;
}

static gfx3d_vertex_t
random_vertex(void)
{
    gfx3d_vertex_t v;

    memset(&v, 0, sizeof(v));
    v.x        = coord(WIDTH + 8);
    v.y        = coord(HEIGHT + 8);
    v.attr.z   = (float) (next() % 1000) / 1000.0f;
    v.attr.r   = (float) (next() % 256);
    v.attr.g   = (float) (next() % 256);
    v.attr.b   = (float) (next() % 256);
    v.attr.a   = (float) (next() % 256);
    v.attr.fog = (float) (next() % 1000) / 1000.0f;
    v.attr.w   = v.attr.fog; /* a W of 0 to 1, as random as the fog, the draws the same */
    for (int i = 0; i < GFX3D_GPU_TEXTURES; i++) { /* the stages a GPU draw samples */
        v.attr.tex[i].w = 0.5f + (float) (next() % 1000) / 666.0f;
        v.attr.tex[i].s = (float) (next() % 3000) / 1000.0f - 1.0f;
        v.attr.tex[i].t = (float) (next() % 3000) / 1000.0f - 1.0f;
    }
    return v;
}

static void
target(gfx3d_state_t *st, gfx3d_format_t format)
{
    gfx3d_state_reset(st);
    st->color_format        = format;
    st->color_buffer.pitch  = WIDTH * gfx3d_bytes_per_pixel(format);
    st->clip_right          = WIDTH;
    st->clip_bottom         = HEIGHT;
    st->depth_buffer.offset = DEPTH;
    st->depth_buffer.pitch  = WIDTH * 2;
}

/* A 24-bit depth, tested and written, beside a stencil byte in 32-bit words: the stencil below the depth in [31:8],
   or above it in [23:0]. */
static void
depth_stencil(gfx3d_state_t *st, int below)
{
    st->depth_bits         = 24;
    st->depth_shift        = below ? 8 : 0;
    st->stencil_shift      = below ? 0 : 24;
    st->depth_buffer.pitch = WIDTH * 4;
    st->depth_test         = 1;
    st->depth_write        = 1;
    st->depth_func         = GFX3D_CMP_LESS;
}

static unsigned int
depth_bytes(const gfx3d_state_t *st)
{
    return (st->depth_bits == 16) ? 2 : 4;
}

/* Tiles of 128 bytes by 32 rows, as the Voodoo 3 keeps them. */
static void
tile(gfx3d_buffer_t *b, unsigned int bytes)
{
    b->layout           = GFX3D_LAYOUT_TILES;
    b->log2_tile_width  = 7;
    b->log2_tile_height = 5;
    b->pitch            = ((WIDTH * bytes + 127) / 128) * 128 * 32;
}

/* A buffer of 128 x 128 pixels in a Morton order. */
static void
morton(gfx3d_buffer_t *b, gfx3d_layout_t layout)
{
    b->layout      = layout;
    b->log2_width  = 7;
    b->log2_height = 7;
}

/* A square texture whose levels follow one another from at. */
static void
texture(gfx3d_state_t *st, gfx3d_format_t format, unsigned int log2_size, unsigned int levels, uint32_t at)
{
    gfx3d_texture_t *tex = &st->texture[0];

    st->textures     = 1;
    tex->format      = format;
    tex->log2_width  = log2_size;
    tex->log2_height = log2_size;
    tex->levels      = levels;
    tex->palette     = palette;
    for (unsigned int level = 0; level < levels; level++) {
        const uint32_t side = 1u << ((log2_size > level) ? (log2_size - level) : 0);

        tex->level_offset[level] = at;
        at += side * side * gfx3d_bytes_per_pixel(format);
    }
}

/* An order of a level of 8x8 texels, 4x4 tiles of rows with a row's third bit turned by a column's third. */
static const gfx3d_texel_order_t *
order_of_8(void)
{
    static uint32_t            u[8];
    static uint32_t            v[8];
    static gfx3d_texel_order_t order = { u, v };

    for (uint32_t c = 0; c < 8; c++) {
        u[c] = (c & 3) | ((c & 4) << 2);
        v[c] = ((c & 3) << 2) | ((c & 4) << 3) | ((c & 4) << 2);
    }
    return &order;
}

/* One of two codebooks of 256 blocks of 4 colours. */
static const uint32_t *
codebook_of(int k)
{
    static uint32_t blocks[2][1024];

    for (uint32_t i = 0; i < 1024; i++)
        blocks[k][i] = (i * 0x01040b13u) ^ (k ? 0x7f3a0055u : 0);
    return blocks[k];
}

/* Stage 1 on a texture of its own, after stage 0's. */
static void
second_texture(gfx3d_state_t *st, gfx3d_format_t format, unsigned int log2_size, unsigned int levels)
{
    gfx3d_state_t two = *st;

    texture(&two, format, log2_size, levels, TEXELS + 0x8000);
    st->texture[1] = two.texture[0];
    st->textures   = 2;
}

/* (a - b) * c + d, of sources as they are. */
static gfx3d_combine_t
combine_of(gfx3d_source_t a, gfx3d_source_t b, gfx3d_source_t c, gfx3d_source_t d)
{
    gfx3d_combine_t k;

    memset(&k, 0, sizeof(k));
    k.a.source = a;
    k.b.source = b;
    k.c.source = c;
    k.d.source = d;
    return k;
}

/* A source as it is: weighed by 255. */
static gfx3d_combine_t
pass(gfx3d_source_t s)
{
    gfx3d_combine_t c = combine_of(s, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_ZERO);

    c.c.complement = 1;
    return c;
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

/* Register combiners as NV10 programs them: the dot product of the expanded texels into spare 0 and the primary
   colour times a half-biased alpha into spare 1, doubled; then spare 1 muxed against the negated constant on spare
   0's alpha, and a halved, biased alpha; then fog lerped over spare 1 times the primary colour, plus spare 0 and the
   specular colour. */
static void
nv10_combiners(gfx3d_state_t *st)
{
    gfx3d_register_combiner_t *rc  = &st->register_combiner;
    const gfx3d_rc_input_t     one = rc_in(GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT);

    st->register_combine = 1;
    memset(rc, 0, sizeof(*rc));
    rc->stages                 = 2;
    rc->constant[0]            = 0x60a04020;
    rc->constant[1]            = 0x20406080;
    rc->stage[0].rgb.a         = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_EXPAND_NORMAL);
    rc->stage[0].rgb.b         = rc_in(GFX3D_RC_TEXTURE1, 0, GFX3D_RC_EXPAND_NORMAL);
    rc->stage[0].rgb.ab_dot    = 1;
    rc->stage[0].rgb.c         = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.d         = rc_in(GFX3D_RC_CONSTANT1, 1, GFX3D_RC_HALF_BIAS_NEGATE);
    rc->stage[0].rgb.ab_out    = GFX3D_RC_SPARE0;
    rc->stage[0].rgb.cd_out    = GFX3D_RC_SPARE1;
    rc->stage[0].rgb.scale     = GFX3D_RC_SCALE_TWO;
    rc->stage[0].alpha.a       = rc_in(GFX3D_RC_TEXTURE0, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].alpha.b       = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_INVERT);
    rc->stage[0].alpha.sum_out = GFX3D_RC_SPARE0;
    rc->stage[1].rgb.a         = rc_in(GFX3D_RC_CONSTANT0, 0, GFX3D_RC_SIGNED_NEGATE);
    rc->stage[1].rgb.b         = one;
    rc->stage[1].rgb.c         = rc_in(GFX3D_RC_SPARE1, 0, GFX3D_RC_SIGNED_IDENTITY);
    rc->stage[1].rgb.d         = one;
    rc->stage[1].rgb.mux       = 1;
    rc->stage[1].rgb.sum_out   = GFX3D_RC_SPARE1;
    rc->stage[1].alpha.a       = rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_EXPAND_NEGATE);
    rc->stage[1].alpha.b       = rc_in(GFX3D_RC_TEXTURE1, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[1].alpha.bias    = 1;
    rc->stage[1].alpha.scale   = GFX3D_RC_SCALE_HALF;
    rc->stage[1].alpha.ab_out  = GFX3D_RC_SPARE1;
    rc->final.a                = rc_in(GFX3D_RC_FOG, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.b                = rc_in(GFX3D_RC_E_TIMES_F, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.c                = rc_in(GFX3D_RC_FOG, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.d                = rc_in(GFX3D_RC_SPARE0_PLUS_SECONDARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.e                = rc_in(GFX3D_RC_SPARE1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.f                = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.g                = rc_in(GFX3D_RC_SPARE1, 1, GFX3D_RC_SIGNED_IDENTITY);
}

/* NV4 class 55h's combiner on the register combiner: texel 0 times the primary colour plus the constant times
   texel 1's alpha inverted; then that less a half, doubled, plus texel 1 times the primary alpha. */
static void
nv4_combiners(gfx3d_state_t *st)
{
    gfx3d_register_combiner_t *rc = &st->register_combiner;

    st->register_combine = 1;
    memset(rc, 0, sizeof(*rc));
    rc->precision              = GFX3D_RC_UNSIGNED;
    rc->stages                 = 2;
    rc->constant[0]            = 0x80c04020;
    rc->stage[0].rgb.a         = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.b         = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.c         = rc_in(GFX3D_RC_CONSTANT0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.d         = rc_in(GFX3D_RC_TEXTURE1, 1, GFX3D_RC_UNSIGNED_INVERT);
    rc->stage[0].rgb.sum_out   = GFX3D_RC_SPARE0;
    rc->stage[0].alpha         = rc->stage[0].rgb;
    rc->stage[0].alpha.a.alpha = 1;
    rc->stage[0].alpha.b.alpha = 1;
    rc->stage[0].alpha.c.alpha = 1;
    rc->stage[1].rgb.a         = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[1].rgb.b         = rc_in(GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT);
    rc->stage[1].rgb.c         = rc_in(GFX3D_RC_TEXTURE1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[1].rgb.d         = rc_in(GFX3D_RC_PRIMARY, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[1].rgb.sum_out   = GFX3D_RC_SPARE0;
    rc->stage[1].rgb.bias      = 1;
    rc->stage[1].rgb.scale     = GFX3D_RC_SCALE_TWO;
    rc->stage[1].alpha         = rc->stage[1].rgb;
    rc->stage[1].alpha.a.alpha = 1;
    rc->stage[1].alpha.c.alpha = 1;
    rc->final.d                = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.g                = rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_UNSIGNED_IDENTITY);
}

/* Register combiners as the Radeon R100's three blend stages are put on them: texel 0 times the primary colour plus
   texel 1; that times constant 1 less a half, doubled; that times constant 2 plus texel 1's alpha, a stage's
   constant each. */
static void
r100_combiners(gfx3d_state_t *st)
{
    gfx3d_register_combiner_t *rc  = &st->register_combiner;
    const gfx3d_rc_input_t     one = rc_in(GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT);

    st->register_combine = 1;
    memset(rc, 0, sizeof(*rc));
    rc->precision            = GFX3D_RC_UNSIGNED;
    rc->stages               = 3;
    rc->constant[1]          = 0xc0e0a060;
    rc->constant[2]          = 0x40608040;
    rc->stage[0].rgb.a       = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.b       = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.c       = rc_in(GFX3D_RC_TEXTURE1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[0].rgb.d       = one;
    rc->stage[0].rgb.sum_out = GFX3D_RC_SPARE0;
    rc->stage[0].alpha       = rc->stage[0].rgb;
    rc->stage[1].rgb.a       = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[1].rgb.b       = rc_in(GFX3D_RC_CONSTANT1, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[1].rgb.ab_out  = GFX3D_RC_SPARE0;
    rc->stage[1].rgb.bias    = 1;
    rc->stage[1].rgb.scale   = GFX3D_RC_SCALE_TWO;
    rc->stage[1].alpha       = rc->stage[1].rgb;
    rc->stage[2].rgb.a       = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[2].rgb.b       = rc_in(GFX3D_RC_CONSTANT2, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[2].rgb.c       = rc_in(GFX3D_RC_TEXTURE1, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->stage[2].rgb.d       = one;
    rc->stage[2].rgb.sum_out = GFX3D_RC_SPARE0;
    rc->stage[2].alpha       = rc->stage[2].rgb;
    rc->stage[2].alpha.b     = rc_in(GFX3D_RC_CONSTANT2, 1, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.a              = one;
    rc->final.b              = rc_in(GFX3D_RC_SPARE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
    rc->final.g              = rc_in(GFX3D_RC_SPARE0, 1, GFX3D_RC_UNSIGNED_IDENTITY);
}

/* Combine units with the Voodoo's product: stage 1 passes its texel to stage 0. */
static void
voodoo_units(gfx3d_state_t *st)
{
    st->combine                 = 1;
    st->combiner.product        = GFX3D_PRODUCT_SHIFT;
    st->combiner.stage[1].rgb   = pass(GFX3D_SOURCE_TEXEL);
    st->combiner.stage[1].alpha = pass(GFX3D_SOURCE_TEXEL);
    st->combiner.stage[0].rgb   = pass(GFX3D_SOURCE_TEXEL);
    st->combiner.stage[0].alpha = pass(GFX3D_SOURCE_TEXEL);
    st->combiner.color.rgb      = pass(GFX3D_SOURCE_TEXTURE);
    st->combiner.color.alpha    = pass(GFX3D_SOURCE_ITERATED);
}

static uint32_t
load(const uint8_t *p, unsigned int bytes)
{
    uint32_t v = 0;

    for (unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t) p[i] << (8 * i);
    return v;
}

static void
store(uint8_t *p, unsigned int bytes, uint32_t v)
{
    for (unsigned int i = 0; i < bytes; i++)
        p[i] = (uint8_t) (v >> (8 * i));
}

/* Where pixel (x, y) of a buffer lies in the GPU's memory m: where its layout puts it, through m's pages. */
static uint32_t
gpu_place(const gfx3d_memory_t *m, const gfx3d_buffer_t *b, int x, int y, unsigned int bytes)
{
    const uint32_t at = swizzle_place(b, x, y, bytes);

    return m->pages ? (m->pages[at >> m->page_shift] + (at & ((1u << m->page_shift) - 1))) : at;
}

/* The bits of 8 that each channel of format drops, b g r a: a step at its precision is 1 << that. */
static void
dropped_bits(gfx3d_format_t format, int bits[4])
{
    for (unsigned int i = 0; i < 4; i++) {
        int width = 0;

        for (uint32_t held = gfx3d_pack_color(format, 0xffu << (8 * i)); held; held &= held - 1)
            width++;
        bits[i] = (width < 8) ? (8 - width) : 0;
    }
}

/* Pixels whose depth differs by more than 1 at 16 bits, whose depth word differs in any other bit, as a stencil's, or
   whose colour differs by more than steps in a channel at the format's precision, between the GPU's buffers of gst in
   its memory gm and software's of st, of one format and depth. The GPU interpolates in single precision where the
   software pipeline sets up its planes in double, so values right on a step may round the other way. */
static int
differences_between(const gfx3d_memory_t *gm, const gfx3d_state_t *gst, const gfx3d_state_t *st, int steps)
{
    const gfx3d_format_t format = st->color_format;
    const unsigned int   bpp    = gfx3d_bytes_per_pixel(format);
    const unsigned int   zbytes = depth_bytes(st);
    const uint32_t       zmax   = (st->depth_bits >= 32) ? 0xffffffff : ((1u << st->depth_bits) - 1);
    const uint32_t       zmask  = zmax << st->depth_shift;
    const unsigned int   zdrop  = st->depth_bits - 16;
    int                  bits[4];
    int                  count = 0;

    dropped_bits(format, bits);
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            const uint32_t za  = gfx3d_address(&st->depth_buffer, x, y, zbytes);
            const uint32_t ca  = gfx3d_address(&st->color_buffer, x, y, bpp);
            const uint32_t gz  = load(gpu_vram + gpu_place(gm, &gst->depth_buffer, x, y, zbytes), zbytes);
            const uint32_t cz  = load(cpu_vram + za, zbytes);
            const int      d   = (int) (((gz & zmask) >> st->depth_shift) >> zdrop) - (int) (((cz & zmask) >> st->depth_shift) >> zdrop);
            const uint32_t g   = gfx3d_unpack_color(format, load(gpu_vram + gpu_place(gm, &gst->color_buffer, x, y, bpp), bpp), NULL);
            const uint32_t c   = gfx3d_unpack_color(format, load(cpu_vram + ca, bpp), NULL);
            int            off = (d > 1) || (d < -1) || (((gz ^ cz) & ~zmask) != 0);

            for (unsigned int i = 0; i < 4; i++) {
                const int e = (int) (((g >> (8 * i)) & 0xff) >> bits[i]) - (int) (((c >> (8 * i)) & 0xff) >> bits[i]);

                off = off || (e > steps) || (e < -steps);
            }
            count += off;
        }
    return count;
}

/* differences of the GPU's buffers and software's, both of st, in memories unpaged. */
static int
differences(const gfx3d_state_t *st, int steps)
{
    return differences_between(&gpu_mem, st, st, steps);
}

/* Stores a value in the top byte of 16 pixels of row y of a buffer, as the CPU would: the same in both memories,
   which may hold a step apart where the draws rounded apart. */
static void
cpu_write(gfx3d_renderer_t *gpu, const gfx3d_buffer_t *b, unsigned int bytes, int y)
{
    for (int x = 66; x < 82; x++) {
        const uint32_t at = gfx3d_address(b, x, y, bytes) + bytes - 1;

        gpu_vram[at] = cpu_vram[at] = (uint8_t) (0x5a + y);
        gfx3d_cpu_written(gpu, at, 1);
    }
}

/* Fills a rectangle of both memories, the GPU's through the renderer when it takes the fill. */
static void
fill_both(gfx3d_renderer_t *gpu, const gfx3d_buffer_t *b, unsigned int bytes, const int rect[4], uint32_t value)
{
    gfx3d_fill_t f;

    memset(&f, 0, sizeof(f));
    f.buffer = *b;
    f.bytes  = bytes;
    f.left   = rect[0];
    f.top    = rect[1];
    f.right  = rect[2];
    f.bottom = rect[3];
    f.value  = value;
    gfx3d_fill_memory(&cpu_mem, &f);
    gfx3d_fill(gpu, &f);
}

/* A rectangle of one 565 buffer into another, its corner from (src_x, src_y), under a raster operation, drawn both
   ways in the memories given; a guard is told of it. What the renderer made of it. */
static int
copy_both(gfx3d_renderer_t *gpu, const gfx3d_memory_t *cpu, gfx3d_guard_t *guard, const gfx3d_buffer_t *from,
          const gfx3d_buffer_t *to, const int rect[4], int src_x, int src_y, uint8_t rop)
{
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t r;
    int               taken;

    gfx3d_blit_reset(&op);
    op.dst.buffer            = *to;
    op.dst.format            = GFX3D_FMT_RGB565;
    op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer = *from;
    op.source.surface.format = GFX3D_FMT_RGB565;
    for (int i = 0; i < 4; i++)
        op.outcome[i].rop = rop;
    r.left        = rect[0];
    r.top         = rect[1];
    r.right       = rect[2];
    r.bottom      = rect[3];
    r.src_x       = src_x;
    r.src_y       = src_y;
    op.rects      = &r;
    op.rect_count = 1;
    gfx3d_blit_memory(cpu, &op);
    taken = gfx3d_blit(gpu, &op);
    if (guard)
        gfx3d_guard_blitted(guard, &op, NULL);
    return taken;
}

/* A depth fill's word, a step deeper each round: a 16-bit depth, or a 24-bit one beside a stencil byte. */
static uint32_t
depth_fill(const gfx3d_state_t *st, int round)
{
    if (depth_bytes(st) == 2)
        return 0x4000u + (uint32_t) round * 0x1000u;
    return ((0x400000u + (uint32_t) round * 0x100000u) << st->depth_shift) | ((0x5au + (uint32_t) round) << st->stencil_shift);
}

/* Changes the texels a state draws with, as the CPU or the chip would between draws. */
static void
touch(gfx3d_renderer_t *gpu, gfx3d_state_t *st, int round)
{
    gfx3d_texture_t *tex = &st->texture[0];
    const uint32_t   at  = tex->level_offset[0] + 64 * (uint32_t) round;

    if (!st->textures)
        return;
    if (tex->format == GFX3D_FMT_CI8) {
        for (int i = 0; i < 64; i++)
            palette[(round * 64 + i) & 0xff] ^= 0x00ff00ff;
        return;
    }
    if (tex->memory) {
        for (uint32_t i = 0; i < 64; i++)
            texture_ram[at + i] ^= 0x5a;
        tex->memory_id++;
        return;
    }
    /* as the CPU writes: after what is drawn over the bytes, which the renderer is told of after */
    gfx3d_synchronize_range(gpu, at, 64);
    for (uint32_t i = 0; i < 64; i++) {
        gpu_vram[at + i] ^= 0x5a;
        cpu_vram[at + i] ^= 0x5a;
    }
    gfx3d_cpu_written(gpu, at, 64);
}

/* Draws the same random triangles both ways over a few synchronizes, the CPU writing before each, and fills and
   texel changes within them. Draws alternate between st and other. */
static void
check(gfx3d_renderer_t *gpu, const char *name, gfx3d_state_t *st, gfx3d_state_t *other, int steps)
{
    int diff;

    for (int round = 0; round < 3; round++) {
        /* CPU writes, after the last round's synchronize, which the copies must pick up: past the first tile and
           band, where draws read */
        cpu_write(gpu, &st->color_buffer, gfx3d_bytes_per_pixel(st->color_format), 40 + round);
        cpu_write(gpu, &st->depth_buffer, depth_bytes(st), 40 + round);
        for (int i = 0; i < 24; i++) {
            const gfx3d_vertex_t a = random_vertex();
            const gfx3d_vertex_t b = random_vertex();
            const gfx3d_vertex_t c = random_vertex();
            gfx3d_state_t       *s = (other && (i & 1)) ? other : st;

            static const int color_fill[4] = { 8, 4, 40, 30 };
            static const int depth_rect[4] = { 20, 10, 90, 70 };

            if (i == 6)
                fill_both(gpu, &st->color_buffer, gfx3d_bytes_per_pixel(st->color_format), color_fill,
                          gfx3d_pack_color(st->color_format, 0x80c08040u + (uint32_t) round));
            if (i == 12)
                touch(gpu, st, round);
            if (i == 18)
                fill_both(gpu, &st->depth_buffer, depth_bytes(st), depth_rect, depth_fill(st, round));
            gfx3d_draw(gpu, s, &a, &b, &c, 0.5f);
            gfx3d_draw_triangle(&cpu_mem, s, &a, &b, &c, 0.5f);
        }
        gfx3d_synchronize(gpu);
    }
    diff = differences(st, steps);
    if (diff > OUTLIERS) {
        fprintf(stderr, "%s: %d pixels differ\n", name, diff);
        failures++;
    }
}

/* check, of draws the device must run: one it refused would be drawn in memory, as software draws it. */
static void
check_on_device(gfx3d_renderer_t *gpu, const char *name, gfx3d_state_t *st, gfx3d_state_t *other, int steps)
{
    const gfx3d_transfers_t before = gfx3d_transfers(gpu);

    check(gpu, name, st, other, steps);
    if (gfx3d_transfers(gpu).draws == before.draws) {
        fprintf(stderr, "%s: not drawn by the device\n", name);
        failures++;
    }
}

static void
reset_memory(void)
{
    for (size_t i = 0; i < VRAM; i++)
        gpu_vram[i] = cpu_vram[i] = (uint8_t) (i * 7 + (i >> 9));
    for (size_t i = 0; i < sizeof(texture_ram); i++)
        texture_ram[i] = (uint8_t) (i * 13 + (i >> 7));
    for (int i = 0; i < 256; i++)
        palette[i] = 0x01000193u * (uint32_t) i;
}

/* Video memory of 256-byte pages in a scrambled order, the odd ones swapping the 16-byte halves of every 32 bytes. */
#define PAGE_LOG2 8
static uint32_t pages[VRAM >> PAGE_LOG2];

/* Pages both memories, which share the page table. */
static void
page_both(gfx3d_memory_t *gpu_paged, gfx3d_memory_t *cpu_paged)
{
    for (uint32_t i = 0; i < (VRAM >> PAGE_LOG2); i++)
        pages[i] = (((i * 173u + 5u) % (VRAM >> PAGE_LOG2)) << PAGE_LOG2) | ((i & 1) << 4);
    gpu_paged->pages = cpu_paged->pages = pages;
    gpu_paged->page_shift = cpu_paged->page_shift = PAGE_LOG2;
}

/* Puts both memories' bytes back in the order of their addresses, as gfx3d_memory_t pages them. */
static void
unpage(void)
{
    static uint8_t scratch[VRAM];
    const uint32_t mask = (1u << PAGE_LOG2) - 1;

    for (int k = 0; k < 2; k++) {
        uint8_t *ram = k ? cpu_vram : gpu_vram;

        for (uint32_t a = 0; a < VRAM; a++) {
            const uint32_t e = pages[a >> PAGE_LOG2];

            scratch[a] = ram[(e & ~mask) + ((a & mask) ^ (e & mask))];
        }
        memcpy(ram, scratch, VRAM);
    }
}

/* A paged video memory, some pages swapping blocks: textured, depth-tested draws and a fill land where its pages put
   them, as software draws them, and the renderer stays on its backend. */
static void
test_paged_memory(gfx3d_backend_t backend)
{
    gfx3d_memory_t    gpu_paged = gpu_mem;
    gfx3d_memory_t    cpu_paged = cpu_mem;
    gfx3d_renderer_t *gpu;
    gfx3d_state_t     st;
    gfx3d_fill_t      fill;
    int               diff;

    page_both(&gpu_paged, &cpu_paged);
    gpu = gfx3d_renderer_create(&gpu_paged, backend);
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    memset(&fill, 0, sizeof(fill));
    fill.buffer = st.color_buffer;
    fill.bytes  = 2;
    fill.left   = 9;
    fill.top    = 5;
    fill.right  = 71;
    fill.bottom = 33;
    fill.value  = 0x8410;
    for (int i = 0; i < 48; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        if (i == 24) {
            gfx3d_fill(gpu, &fill);
            gfx3d_fill_memory(&cpu_paged, &fill);
        }
        gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_paged, &st, &a, &b, &c, 0.5f);
    }
    gfx3d_synchronize(gpu);
    if (gfx3d_renderer_backend(gpu) != backend) {
        fprintf(stderr, "paged memory: now drawing with %s\n", gfx3d_backend_name(gfx3d_renderer_backend(gpu)));
        failures++;
    }
    gfx3d_renderer_close(gpu);
    unpage();
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "paged memory: %d pixels differ\n", diff);
        failures++;
    }
}

/* A copy held on the device over a paged video memory lands where the pages put its destination's pixels, as a CPU
   that reads them finds. */
static void
test_copy_on_paged_memory(gfx3d_backend_t backend)
{
    static const int  rect[4]   = { 6, 3, 70, 60 };
    gfx3d_memory_t    gpu_paged = gpu_mem;
    gfx3d_memory_t    cpu_paged = cpu_mem;
    gfx3d_renderer_t *gpu;
    gfx3d_state_t     first;
    gfx3d_state_t     second;
    int               taken;
    int               diff;

    page_both(&gpu_paged, &cpu_paged);
    gpu = gfx3d_renderer_create(&gpu_paged, backend);
    reset_memory();
    target(&first, GFX3D_FMT_RGB565);
    target(&second, GFX3D_FMT_RGB565);
    second.color_buffer.offset = TEXELS;
    for (int i = 0; i < 12; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        gfx3d_draw(gpu, &first, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_paged, &first, &a, &b, &c, 0.5f);
    }
    taken = copy_both(gpu, &cpu_paged, NULL, &first.color_buffer, &second.color_buffer, rect, 9, 7, 0xcc);
    gfx3d_synchronize_range(gpu, second.color_buffer.offset, (uint32_t) second.color_buffer.pitch * HEIGHT);
    gfx3d_synchronize(gpu);
    gfx3d_renderer_close(gpu);
    unpage();
    if (taken != GFX3D_BLIT_HELD) {
        fprintf(stderr, "copy on paged memory: taken as %d\n", taken);
        failures++;
    }
    diff = differences(&first, 1) + differences(&second, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "copy on paged memory: %d pixels differ\n", diff);
        failures++;
    }
}

/* 24-bit depths of odd value in the upper half of the range, which a draw's test keeps, come back from the copy as
   they were: past 2^23 a float holds no half. */
static void
test_odd_upper_depth_kept(gfx3d_renderer_t *gpu)
{
    static const uint32_t kept[] = { 0x800001a5, 0xffc607a5, 0xfffffda5 };
    gfx3d_state_t         st;
    gfx3d_vertex_t        a;
    gfx3d_vertex_t        b;
    gfx3d_vertex_t        c;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_bits         = 24;
    st.depth_shift        = 8;
    st.depth_buffer.pitch = WIDTH * 4;
    st.depth_test         = 1;
    st.depth_write        = 1;
    st.depth_func         = GFX3D_CMP_GREATER;
    memset(&a, 0, sizeof(a));
    a.attr.z = 0.25f;
    a.attr.g = 255.0f;
    b        = a;
    c        = a;
    b.x      = 10;
    c.y      = 10;
    for (unsigned int i = 0; i < (sizeof(kept) / sizeof(kept[0])); i++) {
        const uint32_t at = gfx3d_address(&st.depth_buffer, 1 + (int) i, 1, 4);

        for (unsigned int k = 0; k < 4; k++)
            gpu_vram[at + k] = cpu_vram[at + k] = (uint8_t) (kept[i] >> (8 * k));
    }
    gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
    gfx3d_synchronize(gpu);
    for (unsigned int i = 0; i < (sizeof(kept) / sizeof(kept[0])); i++) {
        const uint32_t at = gfx3d_address(&st.depth_buffer, 1 + (int) i, 1, 4);

        if ((load(gpu_vram + at, 4) != kept[i]) || (load(cpu_vram + at, 4) != kept[i])) {
            fprintf(stderr, "odd upper depth kept: %08x, software %08x, expected %08x\n", load(gpu_vram + at, 4),
                    load(cpu_vram + at, 4), kept[i]);
            failures++;
        }
    }
}

/* A 24-bit depth in bits 31:8 of its word, under a byte the draws keep: one pixel's depth passes and is written
   above the byte, another's fails and leaves the word. */
static void
test_depth_above_a_byte(gfx3d_renderer_t *gpu)
{
    static const uint8_t above[4] = { 0x7d, 0x00, 0x00, 0x90 };
    static const uint8_t below[4] = { 0xa5, 0x00, 0x00, 0x70 };
    gfx3d_state_t        st;
    gfx3d_vertex_t       a;
    gfx3d_vertex_t       b;
    gfx3d_vertex_t       c;
    uint32_t             pass;
    uint32_t             fail;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_bits         = 24;
    st.depth_shift        = 8;
    st.depth_buffer.pitch = WIDTH * 4;
    st.depth_test         = 1;
    st.depth_write        = 1;
    st.depth_func         = GFX3D_CMP_LESS;
    memset(&a, 0, sizeof(a));
    a.attr.z = 0.5f;
    a.attr.g = 255.0f;
    b        = a;
    c        = a;
    b.x      = 10;
    c.y      = 10;
    pass     = gfx3d_address(&st.depth_buffer, 1, 1, 4);
    fail     = gfx3d_address(&st.depth_buffer, 2, 1, 4);
    memcpy(gpu_vram + pass, above, 4);
    memcpy(cpu_vram + pass, above, 4);
    memcpy(gpu_vram + fail, below, 4);
    memcpy(cpu_vram + fail, below, 4);
    gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
    gfx3d_synchronize(gpu);
    if ((load(gpu_vram + pass, 4) != 0x7fffff7d) || (load(gpu_vram + fail, 4) != 0x700000a5)
        || (load(cpu_vram + pass, 4) != 0x7fffff7d) || (load(cpu_vram + fail, 4) != 0x700000a5)) {
        fprintf(stderr, "depth above a byte: %08x and %08x, software %08x and %08x\n", load(gpu_vram + pass, 4),
                load(gpu_vram + fail, 4), load(cpu_vram + pass, 4), load(cpu_vram + fail, 4));
        failures++;
    }
    if (gfx3d_renderer_backend(gpu) == GFX3D_BACKEND_SOFTWARE) {
        fprintf(stderr, "depth above a byte: drawn by software\n");
        failures++;
    }
}

/* A renderer's first draw, a stencil test under a 24-bit depth as a GeForce probe lays them: an X8R8G8B8 target of 16
   pixels a row from 0x2100, the depth 32 a row from 0x2200, an 8 by 8 clip. Its vertex buffer is made after the small
   images of the copies, beside them in the device's memory, and the draw takes its vertices as they were uploaded: the
   word that passes both tests takes the reference and the depth, the one whose depth fails is inverted and the one
   whose stencil fails zeroed, through the write mask, and the pixel that passes is drawn. The process's first device,
   as an emulator's renderer finds its memory. */
static void
test_first_draw_beside_small_copies(gfx3d_backend_t backend)
{
    static const struct {
        int      x, y;
        uint32_t before, after;
    } pixels[] = {
        { 2, 2, 0x9000007d, 0x7fffff4d },
        { 3, 2, 0x7000005d, 0x700000ad },
        { 2, 3, 0x9000007c, 0x9000000c },
    };
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;
    gfx3d_vertex_t    a;
    gfx3d_vertex_t    b;
    gfx3d_vertex_t    c;
    uint32_t          at;

    if (!gpu || (gfx3d_renderer_backend(gpu) != backend)) {
        gfx3d_renderer_close(gpu);
        return; /* main skips the backend */
    }
    reset_memory();
    target(&st, GFX3D_FMT_XRGB8888);
    depth_stencil(&st, 1);
    st.color_buffer.offset = 0x2100;
    st.color_buffer.pitch  = 0x40;
    st.depth_buffer.offset = 0x2200;
    st.depth_buffer.pitch  = 0x80;
    st.clip_right = st.clip_bottom = 8;
    st.stencil_test       = 1;
    st.stencil_func       = GFX3D_CMP_EQUAL;
    st.stencil_ref        = 0x4d;
    st.stencil_mask       = 0x0f;
    st.stencil_write_mask = 0xf0;
    st.stencil_fail       = GFX3D_STENCIL_ZERO;
    st.stencil_depth_fail = GFX3D_STENCIL_INVERT;
    st.stencil_pass       = GFX3D_STENCIL_REPLACE;
    memset(&a, 0, sizeof(a));
    a.attr.z = 0.5f;
    a.attr.g = 255.0f;
    a.attr.a = 255.0f;
    a.x = a.y = 2.0f;
    b         = a;
    c         = a;
    b.x       = 6.0f;
    c.y       = 6.0f;
    for (unsigned int i = 0; i < (sizeof(pixels) / sizeof(pixels[0])); i++) {
        at = gfx3d_address(&st.depth_buffer, pixels[i].x, pixels[i].y, 4);
        for (unsigned int k = 0; k < 4; k++)
            gpu_vram[at + k] = cpu_vram[at + k] = (uint8_t) (pixels[i].before >> (8 * k));
    }
    gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
    gfx3d_synchronize(gpu);
    gfx3d_renderer_close(gpu);
    for (unsigned int i = 0; i < (sizeof(pixels) / sizeof(pixels[0])); i++) {
        at = gfx3d_address(&st.depth_buffer, pixels[i].x, pixels[i].y, 4);
        if ((load(gpu_vram + at, 4) != pixels[i].after) || (load(cpu_vram + at, 4) != pixels[i].after)) {
            fprintf(stderr, "first draw beside small copies, depth %d,%d: %08x, software %08x, expected %08x\n", pixels[i].x,
                    pixels[i].y, load(gpu_vram + at, 4), load(cpu_vram + at, 4), pixels[i].after);
            failures++;
        }
    }
    at = gfx3d_address(&st.color_buffer, 2, 2, 4);
    if (((load(gpu_vram + at, 4) & 0xffffff) != 0x00ff00) || ((load(cpu_vram + at, 4) & 0xffffff) != 0x00ff00)) {
        fprintf(stderr, "first draw beside small copies, colour 2,2: %08x, software %08x\n", load(gpu_vram + at, 4),
                load(cpu_vram + at, 4));
        failures++;
    }
}

/* What a guard told: the colour bytes drawn of its last telling, and whether drawing is held. */
typedef struct guard_log_t {
    uint32_t offset, size;
    int      told;
    int      holding;
} guard_log_t;

static void
guard_drawn(void *priv, uint32_t offset, uint32_t size)
{
    guard_log_t *log = (guard_log_t *) priv;

    log->offset = offset;
    log->size   = size;
    log->told++;
}

static void
guard_holding(void *priv, int holding)
{
    ((guard_log_t *) priv)->holding = holding;
}

/* A guard over a GPU backend holding draws to two buffers: a CPU read of one buffer's pixel puts that buffer's
   drawing in memory and tells just the bytes read drawn while the other's waits; a synchronize tells the rest; a
   held fill lands before a read; a CPU store over held drawing stays. */
static void
test_guard(gfx3d_renderer_t *gpu)
{
    guard_log_t    log;
    gfx3d_guard_t *guard = gfx3d_guard_create(gpu, GFX3D_GUARD_OTHER_THREAD, guard_drawn, guard_holding, &log);
    gfx3d_state_t  st[2];
    gfx3d_vertex_t v[3];
    uint32_t       at;

    if (!guard)
        return;
    memset(&log, 0, sizeof(log));
    reset_memory();
    memset(v, 0, sizeof(v));
    v[1].x = 40;
    v[2].y = 40;
    for (int i = 0; i < 2; i++) {
        target(&st[i], GFX3D_FMT_RGB565);
        st[i].gouraud             = 0;
        st[i].color_buffer.offset = i ? TEXELS : 0;
        v[0].attr.b = v[1].attr.b = v[2].attr.b = 255.0f;
        gfx3d_guard_take(guard);
        gfx3d_draw(gpu, &st[i], &v[0], &v[1], &v[2], 0.5f);
        gfx3d_guard_drew(guard, &st[i], 0, 40);
        gfx3d_guard_give(guard);
    }
    at = gfx3d_address(&st[0].color_buffer, 4, 4, 2);
    gfx3d_guard_cpu_access(guard, at, 2);
    if (!log.holding || (log.told != 1) || (log.offset != at) || (log.size != 2) || (load(gpu_vram + at, 2) != 0x001f)) {
        fprintf(stderr, "guard: told %d times of %x+%x, holding %d, pixel %04x\n", log.told, log.offset, log.size,
                log.holding, load(gpu_vram + at, 2));
        failures++;
    }
    gfx3d_guard_synchronize(guard);
    if (log.holding || (log.offset != 0) || (log.size != (TEXELS + 41 * WIDTH * 2))) {
        fprintf(stderr, "guard: synchronized, told %x+%x, holding %d\n", log.offset, log.size, log.holding);
        failures++;
    }

    /* a fill into the copy the backend keeps of the first buffer is held, and lands before a read of its bytes */
    {
        gfx3d_fill_t fill;

        memset(&fill, 0, sizeof(fill));
        fill.buffer = st[0].color_buffer;
        fill.bytes  = 2;
        fill.left   = 2;
        fill.top    = 2;
        fill.right  = 8;
        fill.bottom = 8;
        fill.value  = 0x1234;
        gfx3d_guard_take(guard);
        gfx3d_fill(gpu, &fill);
        gfx3d_guard_filled(guard, &fill);
        gfx3d_guard_give(guard);
        gfx3d_guard_cpu_access(guard, at, 2);
        if (load(gpu_vram + at, 2) != 0x1234) {
            fprintf(stderr, "guard: a held fill read %04x\n", load(gpu_vram + at, 2));
            failures++;
        }
    }

    /* a CPU store over drawing the backend holds lands after it, and the backend's write-back keeps it */
    gfx3d_guard_take(guard);
    gfx3d_draw(gpu, &st[0], &v[0], &v[1], &v[2], 0.5f);
    gfx3d_guard_drew(guard, &st[0], 0, 40);
    gfx3d_guard_give(guard);
    at = gfx3d_address(&st[0].color_buffer, 6, 6, 2);
    gfx3d_guard_cpu_access(guard, at, 2);
    gpu_vram[at] ^= 0xff;
    gfx3d_guard_cpu_written(guard, at, 2);
    gfx3d_guard_synchronize(guard);
    if (load(gpu_vram + at, 2) != (0x001f ^ 0xff)) {
        fprintf(stderr, "guard: a CPU store over held drawing read back %04x\n", load(gpu_vram + at, 2));
        failures++;
    }
    gfx3d_guard_close(guard);
}

/* Lines drawn on the backend as software draws them: Gouraud, perspective-textured and depth-tested, one in every
   pair beside a triangle of the same state, all in one batch with no upload after the first. */
static void
test_lines(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t     st;
    gfx3d_transfers_t before;
    gfx3d_transfers_t after;
    int               diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    gfx3d_synchronize(gpu);
    before = gfx3d_transfers(gpu);
    for (int i = 0; i < 50; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
        gfx3d_line(gpu, &st, &a, &b, i & 1, 0.5f);
        gfx3d_draw_line(&cpu_mem, &st, &a, &b, i & 1, 0.5f);
    }
    gfx3d_synchronize(gpu);
    after = gfx3d_transfers(gpu);
    if (((after.draws - before.draws) != 1) || ((after.uploaded - before.uploaded) > (WIDTH * HEIGHT * 4))) {
        fprintf(stderr, "lines: %d draws and %d bytes uploaded\n", (int) (after.draws - before.draws),
                (int) (after.uploaded - before.uploaded));
        failures++;
    }
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "lines: %d pixels differ\n", diff);
        failures++;
    }
}

/* A device copies a rectangle of one colour image into another at a place of its own, and leaves the rest of it. */
static void
test_copy_to_a_position(gfx3d_backend_t backend)
{
    enum { SIZE = 16 };
    static const gfx3d_rect_t all     = { 0, 0, SIZE, SIZE };
    static const gfx3d_rect_t part    = { 2, 3, 10, 9 };
    static const uint8_t      rest[4] = { 1, 2, 3, 4 };
    const int                 x       = 5;
    const int                 y       = 6;
    const gfx3d_device_t     *device  = (backend == GFX3D_BACKEND_OPENGL) ? &gfx3d_gl_device : &gfx3d_sdl_gpu_device;
    void                     *dev     = device->open((backend == GFX3D_BACKEND_VULKAN) ? "vulkan" : ((backend == GFX3D_BACKEND_METAL) ? "metal" : NULL), 0);
    uint8_t                   from[SIZE * SIZE * 4];
    uint8_t                   to[SIZE * SIZE * 4];
    void                     *source;
    void                     *other;
    int                       wrong = 0;

    if (!dev) {
        fprintf(stderr, "copy to a position: the device did not open\n");
        failures++;
        return;
    }
    source = device->image(dev, GFX3D_IMAGE_COLOR, SIZE, SIZE);
    other  = device->image(dev, GFX3D_IMAGE_COLOR, SIZE, SIZE);
    for (int i = 0; i < SIZE * SIZE; i++) {
        from[i * 4]     = (uint8_t) (16 * (i % SIZE));
        from[i * 4 + 1] = (uint8_t) (16 * (i / SIZE));
        from[i * 4 + 2] = (uint8_t) i;
        from[i * 4 + 3] = 255;
        memcpy(&to[i * 4], rest, 4);
    }
    device->upload(dev, source, &all, from);
    device->upload(dev, other, &all, to);
    device->copy(dev, source, other, &part, x, y);
    device->download(dev, other, &all, to);
    device->finish(dev);
    for (int py = 0; py < SIZE; py++)
        for (int px = 0; px < SIZE; px++) {
            const int      inside = (px >= x) && (px < (x + part.right - part.left)) && (py >= y) && (py < (y + part.bottom - part.top));
            const uint8_t *want   = inside ? &from[((py - y + part.top) * SIZE + (px - x + part.left)) * 4] : rest;

            wrong += memcmp(&to[(py * SIZE + px) * 4], want, 4) != 0;
        }
    if (wrong) {
        fprintf(stderr, "copy to a position: %d pixels differ\n", wrong);
        failures++;
    }
    device->release(dev, source);
    device->release(dev, other);
    device->close(dev);
}

/* The comparison counts steps at each format's own precision. It took only RGB565's, so a pixel of ARGB1555 or
   RGB332 a step apart counted as 8 or more, and a GPU rounding one edge the other way failed a case. */
static void
test_differences_at_precision(void)
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_RGB565, GFX3D_FMT_ARGB1555, GFX3D_FMT_RGB332,
                                              GFX3D_FMT_ARGB4444, GFX3D_FMT_ARGB8888 };

    for (size_t f = 0; f < (sizeof(formats) / sizeof(formats[0])); f++) {
        const unsigned int bpp = gfx3d_bytes_per_pixel(formats[f]);
        int                bits[4];

        dropped_bits(formats[f], bits);
        for (unsigned int i = 0; i < 4; i++)
            for (uint32_t apart = 1; (apart <= 2) && ((apart << bits[i]) <= 0xff); apart++) {
                gfx3d_state_t st;
                int           diff;

                reset_memory();
                target(&st, formats[f]);
                store(gpu_vram + gpu_place(&gpu_mem, &st.color_buffer, 3, 2, bpp), bpp,
                      gfx3d_pack_color(formats[f], (apart << bits[i]) << (8 * i)));
                store(cpu_vram + gfx3d_address(&st.color_buffer, 3, 2, bpp), bpp, gfx3d_pack_color(formats[f], 0));
                diff = differences(&st, 1);
                if (diff != (int) (apart - 1)) {
                    fprintf(stderr, "format %d, channel %u %u steps apart: %d pixels differ\n", (int) formats[f], i, apart,
                            diff);
                    failures++;
                }
            }
    }
}

/* Draws queued past the queue's first growth, each with its own uniforms: a backend records each draw's uniforms
   from its batch, which must still name that draw's own bytes once the operations have moved. */
static void
test_queue_growth(void)
{
    static const float vertices[3 * GFX3D_VERTEX_FLOATS];
    gfx3d_queue_t      q;
    gfx3d_batch_t      batch;
    uint8_t            uniforms[16];
    int                stale = 0;

    memset(&q, 0, sizeof(q));
    memset(&batch, 0, sizeof(batch));
    batch.vertices      = vertices;
    batch.vertex_count  = 3;
    batch.uniforms      = uniforms;
    batch.uniform_bytes = sizeof(uniforms);
    for (int i = 0; i < 200; i++) {
        memset(uniforms, i, sizeof(uniforms));
        if (!gfx3d_queue_draw(&q, &batch)) {
            fprintf(stderr, "queue growth: draw %d not queued\n", i);
            failures++;
            break;
        }
    }
    for (size_t i = 0; i < q.nops; i++) {
        const gfx3d_op_t *op = &q.ops[i];

        memset(uniforms, (int) i, sizeof(uniforms));
        if ((op->batch.uniforms != op->uniforms) || memcmp(op->uniforms, uniforms, sizeof(uniforms)))
            stale++;
    }
    if (stale) {
        fprintf(stderr, "queue growth: %d of %d draws name uniforms other than their own\n", stale, (int) q.nops);
        failures++;
    }
    gfx3d_queue_free(&q);
}

static float
inside(float v, int size)
{
    return (v < 0.0f) ? 0.0f : ((v > (float) (size - 1)) ? (float) (size - 1) : v);
}

/* Triangles inside the target under a clip of a whole 2048 x 8192 canvas, as a chip that clips to its canvas gives
   them, textured from just past the target, with and without a depth buffer that the clip's rows reach: a pair over
   the target first, as a frame's clear, then all in one batch with no upload beyond the target's, as software draws
   them. The clip's rows reach the texels and the depth buffer, which the draws do not. */
static void
test_wide_clip(gfx3d_renderer_t *gpu)
{
    for (int depth = 0; depth < 2; depth++) {
        static const float corner[4][2] = {
            { 0,     0      },
            { WIDTH, 0      },
            { 0,     HEIGHT },
            { WIDTH, HEIGHT }
        };
        const uint32_t    texels = WIDTH * HEIGHT * 2;
        gfx3d_state_t     st;
        gfx3d_vertex_t    q[4];
        gfx3d_transfers_t before;
        gfx3d_transfers_t after;
        int               diff;

        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, texels);
        st.clip_right  = 2048;
        st.clip_bottom = 8192;
        st.depth_test  = depth;
        st.depth_write = depth;
        st.depth_func  = GFX3D_CMP_LESS;
        for (int k = 0; k < 4; k++) {
            q[k]   = random_vertex();
            q[k].x = corner[k][0];
            q[k].y = corner[k][1];
        }
        gfx3d_synchronize(gpu);
        before = gfx3d_transfers(gpu);
        gfx3d_draw(gpu, &st, &q[0], &q[1], &q[2], 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &q[0], &q[1], &q[2], 0.5f);
        gfx3d_draw(gpu, &st, &q[1], &q[3], &q[2], 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &q[1], &q[3], &q[2], 0.5f);
        for (int i = 0; i < 50; i++) {
            gfx3d_vertex_t t[3];

            for (int k = 0; k < 3; k++) {
                t[k]   = random_vertex();
                t[k].x = inside(t[k].x, WIDTH);
                t[k].y = inside(t[k].y, HEIGHT);
            }
            gfx3d_draw(gpu, &st, &t[0], &t[1], &t[2], 0.5f);
            gfx3d_draw_triangle(&cpu_mem, &st, &t[0], &t[1], &t[2], 0.5f);
        }
        gfx3d_synchronize(gpu);
        after = gfx3d_transfers(gpu);
        if (((after.draws - before.draws) != 1) || ((after.uploaded - before.uploaded) > (WIDTH * HEIGHT * 4))) {
            fprintf(stderr, "wide clip, depth %d: %d draws and %d bytes uploaded\n", depth, (int) (after.draws - before.draws),
                    (int) (after.uploaded - before.uploaded));
            failures++;
        }
        diff = differences(&st, 1);
        if ((diff > OUTLIERS) || memcmp(gpu_vram + texels, cpu_vram + texels, DEPTH - texels)
            || memcmp(gpu_vram + DEPTH + texels, cpu_vram + DEPTH + texels, VRAM - DEPTH - texels)) {
            fprintf(stderr, "wide clip, depth %d: %d pixels differ, or memory past the target does\n", depth, diff);
            failures++;
        }
    }
}

/* Draws blended in the shader under a clip of the whole canvas, as NV3 clips, after a draw over the whole target: each
   copy of the target covers what the shader-blended draws reach, a corner of 16 by 16 pixels, never the clip or the
   target, and the draws blend as software does. */
static void
test_wide_clip_shader_blend(gfx3d_renderer_t *gpu)
{
    static const float corner[4][2] = {
        { 0,     0      },
        { WIDTH, 0      },
        { 0,     HEIGHT },
        { WIDTH, HEIGHT }
    };
    gfx3d_state_t     st;
    gfx3d_state_t     blend;
    gfx3d_vertex_t    q[4];
    gfx3d_transfers_t before;
    gfx3d_transfers_t after;
    int               diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.clip_right    = 2048;
    st.clip_bottom   = 8192;
    st.gouraud       = 0; /* flat, as a colour a step off by interpolation could wrap */
    blend            = st;
    blend.blend      = 1;
    blend.blend_src  = GFX3D_BLEND_ONE;
    blend.blend_dst  = GFX3D_BLEND_ONE;
    blend.blend_op   = GFX3D_BLEND_OP_SUBTRACT;
    blend.blend_wrap = 1;
    for (int k = 0; k < 4; k++) {
        q[k]   = random_vertex();
        q[k].x = corner[k][0];
        q[k].y = corner[k][1];
    }
    gfx3d_draw(gpu, &st, &q[0], &q[1], &q[2], 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &q[0], &q[1], &q[2], 0.5f);
    gfx3d_draw(gpu, &st, &q[1], &q[3], &q[2], 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &q[1], &q[3], &q[2], 0.5f);
    before = gfx3d_transfers(gpu);
    for (int i = 0; i < 20; i++) {
        gfx3d_vertex_t t[3];

        for (int k = 0; k < 3; k++) {
            t[k]   = random_vertex();
            t[k].x = inside(t[k].x * 0.125f, 16); /* spread over it: clamped to it alone, few have an area */
            t[k].y = inside(t[k].y * 0.125f, 16);
        }
        gfx3d_draw(gpu, &blend, &t[0], &t[1], &t[2], 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &blend, &t[0], &t[1], &t[2], 0.5f);
    }
    gfx3d_synchronize(gpu);
    after = gfx3d_transfers(gpu);
    if ((after.copies == before.copies) || ((after.copied - before.copied) > (after.copies - before.copies) * 16 * 16)) {
        fprintf(stderr, "wide clip shader blend: %d copies of %d pixels\n", (int) (after.copies - before.copies),
                (int) (after.copied - before.copied));
        failures++;
    }
    diff = differences(&st, 0);
    if (diff) {
        fprintf(stderr, "wide clip shader blend: %d pixels differ\n", diff);
        failures++;
    }
}

/* Points of a size drawn on the backend as software draws them, their two triangles each, among triangles of the
   same state, depth-tested. */
static void
test_points(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t st;
    int           diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    for (int i = 0; i < 50; i++) {
        const gfx3d_vertex_t a    = random_vertex();
        const gfx3d_vertex_t b    = random_vertex();
        const gfx3d_vertex_t c    = random_vertex();
        const float          size = (float) (1 + i % 6) * ((i % 3) ? 1.0f : 1.25f);
        const float          half = size * 0.5f;
        gfx3d_vertex_t       q[4] = { a, a, a, a };

        for (int k = 0; k < 4; k++) {
            q[k].x += (k & 1) ? half : -half;
            q[k].y += (k & 2) ? half : -half;
        }
        gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
        gfx3d_point(gpu, &st, &a, size, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &q[0], &q[1], &q[2], 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &q[1], &q[3], &q[2], 0.5f);
    }
    gfx3d_synchronize(gpu);
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "points: %d pixels differ\n", diff);
        failures++;
    }
}

/* NV3's colour operation and texel offset drawn by the backend itself, as software draws them: each operation, with
   fog and without, the alpha test reading the colour, nearest and linear texels half a texel on. */
static void
test_color_op_and_texel_offset(gfx3d_renderer_t *gpu)
{
    for (int op = GFX3D_COLOR_AS_IS; op <= GFX3D_COLOR_OPAQUE; op++)
        for (int k = 0; k < 4; k++) {
            gfx3d_state_t     st;
            gfx3d_transfers_t before;
            gfx3d_transfers_t after;
            int               diff;

            reset_memory();
            target(&st, GFX3D_FMT_ARGB8888);
            texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
            st.texture_function        = GFX3D_TEX_MODULATE;
            st.texture[0].texel_offset = 0.5f;
            st.texture[0].mag_filter   = (k & 1) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
            st.texture[0].min_filter   = st.texture[0].mag_filter;
            st.color_op                = (gfx3d_color_op_t) op;
            st.fog                     = k >> 1;
            st.fog_color               = 0x3060a0;
            st.alpha_test              = 1;
            st.alpha_func              = GFX3D_CMP_GREATER_EQUAL;
            st.alpha_ref               = 0x60;
            gfx3d_synchronize(gpu);
            before = gfx3d_transfers(gpu);
            for (int i = 0; i < 20; i++) {
                const gfx3d_vertex_t a = random_vertex();
                const gfx3d_vertex_t b = random_vertex();
                const gfx3d_vertex_t c = random_vertex();

                gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
                gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
            }
            gfx3d_synchronize(gpu);
            after = gfx3d_transfers(gpu);
            diff  = differences(&st, 1);
            if ((after.draws == before.draws) || (diff > OUTLIERS)) {
                fprintf(stderr, "colour operation %d, fog %d, filter %d: %d draws, %d pixels differ\n", op, k >> 1, k & 1,
                        (int) (after.draws - before.draws), diff);
                failures++;
            }
        }
}

/* Texture coordinates far past an 8 x 8 map drawn as software reads them: the texel held at GFX3D_TEXEL_LIMIT, the
   filter's fraction 0, under each wrap and filter, where the texel's index no longer fits an int. */
static void
test_far_texel_coordinates(gfx3d_renderer_t *gpu)
{
    static const float        far[]   = { 268435456.0f, -268435456.0f, 1.0e30f };
    static const gfx3d_wrap_t wraps[] = { GFX3D_WRAP_CLAMP, GFX3D_WRAP_REPEAT, GFX3D_WRAP_MIRROR };
    const int                 n       = (int) (sizeof(far) / sizeof(far[0]));

    for (int w = 0; w < (int) (sizeof(wraps) / sizeof(wraps[0])); w++)
        for (int linear = 0; linear < 2; linear++) {
            gfx3d_state_t st;
            int           diff;

            reset_memory();
            target(&st, GFX3D_FMT_ARGB8888);
            texture(&st, GFX3D_FMT_ARGB8888, 3, 1, TEXELS);
            st.texture_function      = GFX3D_TEX_REPLACE;
            st.texture[0].mag_filter = linear ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
            st.texture[0].min_filter = st.texture[0].mag_filter;
            st.texture[0].wrap_s     = wraps[w];
            st.texture[0].wrap_t     = wraps[w];
            for (int f = 0; f < n; f++) {
                gfx3d_vertex_t v[3];

                for (int k = 0; k < 3; k++) {
                    v[k]               = random_vertex();
                    v[k].attr.tex[0].s = far[f];
                    v[k].attr.tex[0].t = far[(f + 1) % n];
                    v[k].attr.tex[0].w = 1.0f;
                }
                v[0].x = 0.0f;
                v[0].y = 0.0f;
                v[1].x = (float) WIDTH;
                v[1].y = 0.0f;
                v[2].x = 0.0f;
                v[2].y = (float) HEIGHT;
                gfx3d_draw(gpu, &st, &v[0], &v[1], &v[2], 0.5f);
                gfx3d_draw_triangle(&cpu_mem, &st, &v[0], &v[1], &v[2], 0.5f);
            }
            gfx3d_synchronize(gpu);
            diff = differences(&st, 1);
            if (diff > OUTLIERS) {
                fprintf(stderr, "far texel coordinates, wrap %d, filter %d: %d pixels differ\n", (int) wraps[w], linear,
                        diff);
                failures++;
            }
        }
}

/* Stippled lines drawn on the backend as software draws them: Gouraud and depth-tested, each from a place of its own,
   drawn by the backend itself, then in memory under a raster operation it refuses. */
static void
test_stippled_lines(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t     st;
    gfx3d_transfers_t before;
    gfx3d_transfers_t after;
    int               diff;

    for (int refused = 0; refused < 2; refused++) {
        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        st.rop         = refused ? 0x66 : GFX3D_ROP_SRCCOPY; /* S xor D */
        gfx3d_synchronize(gpu);
        before = gfx3d_transfers(gpu);
        for (unsigned int i = 0; i < 50; i++) {
            const gfx3d_vertex_t       a = random_vertex();
            const gfx3d_vertex_t       b = random_vertex();
            const gfx3d_line_stipple_t s = { 0x3c5au + i * 0x1111u, 3 + i % 14, 1 + i % 4, i % 3, i % 2 };
            gfx3d_line_stipple_t       g = s;

            gfx3d_stippled_line(gpu, &st, &a, &b, (int) (i & 1), 0.5f, &g);
            gfx3d_draw_stippled_line(&cpu_mem, &st, &a, &b, (int) (i & 1), 0.5f, &s);
        }
        gfx3d_synchronize(gpu);
        after = gfx3d_transfers(gpu);
        if (!refused && (after.draws == before.draws)) {
            fprintf(stderr, "stippled lines: the backend drew none\n");
            failures++;
        }
        diff = differences(&st, 1);
        if (diff > OUTLIERS) {
            fprintf(stderr, "stippled lines%s: %d pixels differ\n", refused ? ", refused" : "", diff);
            failures++;
        }
    }
}

/* Wide lines, which every backend draws in memory, land between the triangles the backend draws as on software. */
static void
test_wide_lines(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t st;
    int           diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    for (int i = 0; i < 30; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
        gfx3d_wide_line(gpu, &st, &b, &c, (float) (1 + i % 5), 0.5f);
        gfx3d_draw_wide_line(&cpu_mem, &st, &b, &c, (float) (1 + i % 5), 0.5f);
    }
    gfx3d_synchronize(gpu);
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "wide lines: %d pixels differ\n", diff);
        failures++;
    }
}

/* A random fixed-point sum of a span: a value of a field from bit shift, stepping by up to a sixteenth of a unit. */
static gfx3d_fixed_t
random_fixed(int shift, uint32_t range)
{
    gfx3d_fixed_t f;

    f.at    = (int64_t) (next() % range) << shift;
    f.step  = (int64_t) (next() % (2u << (shift - 4))) - ((int64_t) 1 << (shift - 4));
    f.step2 = 0;
    return f;
}

/* Spans, which every backend draws in memory, land between the triangles the backend draws as on software. */
static void
test_spans(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t      st;
    gfx3d_state_t      sp;
    gfx3d_fixed_span_t s[8];
    int                diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    sp             = st;
    sp.span_color  = (gfx3d_fixed_rule_t) { 16, 9, 8 };
    sp.span_depth  = (gfx3d_fixed_rule_t) { 12, 17, 16 };
    for (int i = 0; i < 30; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        for (int k = 0; k < 8; k++) {
            s[k].y = (int) (next() % HEIGHT);
            s[k].x = (int) (next() % WIDTH) - 8;
            s[k].n = (int) (next() % 64);
            s[k].r = random_fixed(16, 256);
            s[k].g = random_fixed(16, 256);
            s[k].b = random_fixed(16, 256);
            s[k].a = random_fixed(16, 256);
            s[k].z = random_fixed(12, 65536);
        }
        gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_spans(gpu, &sp, s, 8, NULL);
        gfx3d_draw_fixed_spans(&cpu_mem, &sp, s, 8, NULL);
    }
    gfx3d_synchronize(gpu);
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "spans: %d pixels differ\n", diff);
        failures++;
    }
}

/* A GPU backend counts what draws cover as software draws them: random triangles, clipped by rectangles, and lines,
   which it draws in memory. */
static void
test_coverage(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t st;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.clip_rects          = 1;
    st.clip_rect[0].left   = 20;
    st.clip_rect[0].top    = 10;
    st.clip_rect[0].right  = 70;
    st.clip_rect[0].bottom = 60;
    gfx3d_renderer_set_coverage(gpu, 1);
    for (int i = 0; i < 32; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();
        const uint64_t       t = gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f).fragments;
        const uint64_t       l = gfx3d_line(gpu, &st, &a, &b, 1, 0.5f).fragments;

        if ((t != gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f)) || (l != gfx3d_draw_line(&cpu_mem, &st, &a, &b, 1, 0.5f))) {
            fprintf(stderr, "coverage: %d and %d pixels, not as software\n", (int) t, (int) l);
            failures++;
            break;
        }
    }
    gfx3d_renderer_set_coverage(gpu, 0);
    gfx3d_synchronize(gpu);
}

/* Synchronizing the bytes of one pixel of a buffer in a Morton order puts what was drawn there into video memory,
   though the pixel lies past where the rows of a buffer of its pitch would end. */
static void
test_morton_synchronize_range(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t  st;
    gfx3d_vertex_t a;
    gfx3d_vertex_t b;
    gfx3d_vertex_t c;
    uint32_t       at;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    morton(&st.color_buffer, GFX3D_LAYOUT_MORTON);
    st.gouraud = 0;
    memset(&a, 0, sizeof(a));
    a.attr.r = 255.0f;
    a.x      = 60;
    a.y      = 50;
    b        = a;
    c        = a;
    b.x      = 96;
    c.y      = 80;
    c.x      = 96;
    at       = gfx3d_address(&st.color_buffer, 94, 75, 2);
    gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
    gfx3d_synchronize_range(gpu, at, 2);
    if (load(gpu_vram + at, 2) != 0xf800) {
        fprintf(stderr, "morton synchronize range: %04x, not red\n", load(gpu_vram + at, 2));
        failures++;
    }
    gfx3d_synchronize(gpu);
}

/* Texels in memory of the chip's own without a memory_id to name them are read anew by every draw: one draw takes
   them red, the next blue, with no synchronize or CPU write between. */
static void
test_texels_without_identity(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t  st;
    gfx3d_vertex_t a;
    gfx3d_vertex_t b;
    gfx3d_vertex_t c;
    uint32_t       red;
    uint32_t       blue;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 0, 1, 0);
    st.texture[0].memory = &texture_mem;
    st.texture_function  = GFX3D_TEX_DECAL;
    memset(&a, 0, sizeof(a));
    b              = a;
    c              = a;
    b.x            = 20;
    c.y            = 20;
    texture_ram[0] = 0x00;
    texture_ram[1] = 0xf8;
    gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
    a.x += 40;
    b.x += 40;
    c.x += 40;
    texture_ram[0] = 0x1f;
    texture_ram[1] = 0x00;
    gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
    gfx3d_synchronize(gpu);
    red  = load(gpu_vram + gfx3d_address(&st.color_buffer, 1, 1, 2), 2);
    blue = load(gpu_vram + gfx3d_address(&st.color_buffer, 41, 1, 2), 2);
    if ((red != 0xf800) || (blue != 0x001f)) {
        fprintf(stderr, "texels without identity: %04x and %04x, not red and blue\n", red, blue);
        failures++;
    }
}

/* Synchronizing bytes no drawing waits over, as scan-out of another buffer does, leaves the batch to grow. */
static void
test_unrelated_range_keeps_batch(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t     st;
    gfx3d_transfers_t before;
    gfx3d_transfers_t after;
    int               diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    gfx3d_synchronize(gpu);
    before = gfx3d_transfers(gpu);
    for (int i = 0; i < 2; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        gfx3d_draw(gpu, &st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &a, &b, &c, 0.5f);
        for (uint32_t at = TEXELS; !i && (at < (TEXELS + 0x1000)); at += 4)
            if (!gfx3d_synchronize_range(gpu, at, 4)) {
                fprintf(stderr, "unrelated range: the drawing waiting elsewhere is not waiting\n");
                failures++;
                break;
            }
    }
    if (gfx3d_synchronize_range(gpu, st.color_buffer.offset, st.color_buffer.pitch * HEIGHT)) {
        fprintf(stderr, "unrelated range: drawing still waits after its bytes were synchronized\n");
        failures++;
    }
    after = gfx3d_transfers(gpu);
    if ((after.draws - before.draws) != 1) {
        fprintf(stderr, "unrelated range: %d draws, not 1\n", (int) (after.draws - before.draws));
        failures++;
    }
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "unrelated range: %d pixels differ\n", diff);
        failures++;
    }
}

/* A triangle of the state from the top left corner, its legs of a length, drawn both ways. */
static void
draw_corner(gfx3d_renderer_t *gpu, const gfx3d_state_t *st, float leg)
{
    gfx3d_vertex_t v[3];

    memset(v, 0, sizeof(v));
    v[1].x      = leg;
    v[2].y      = leg;
    v[0].attr.g = v[1].attr.g = v[2].attr.g = 200.0f;
    gfx3d_draw(gpu, st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_draw_triangle(&cpu_mem, st, &v[0], &v[1], &v[2], 0.5f);
}

/* A read-back takes the rectangle drawn into since the last, not all that the copy holds. */
static void
test_read_back_of_what_was_drawn(gfx3d_renderer_t *gpu)
{
    enum { LEFT   = 8,
           TOP    = 8,
           RIGHT  = 16,
           BOTTOM = 12 };
    gfx3d_state_t     st;
    gfx3d_transfers_t before;
    gfx3d_transfers_t after;
    uint64_t          taken;
    int               diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    draw_corner(gpu, &st, 60.0f);
    gfx3d_synchronize(gpu); /* the copy stays, as wide as the triangle */
    st.clip_left   = LEFT;
    st.clip_top    = TOP;
    st.clip_right  = RIGHT;
    st.clip_bottom = BOTTOM;
    st.gouraud     = 0;
    before         = gfx3d_transfers(gpu);
    draw_corner(gpu, &st, 40.0f);
    gfx3d_synchronize(gpu);
    after = gfx3d_transfers(gpu);
    taken = after.read_back - before.read_back;
    if (taken != (uint64_t) ((RIGHT - LEFT) * (BOTTOM - TOP) * 2)) {
        fprintf(stderr, "read-back of what was drawn: %d bytes, not the %d of the rectangle\n", (int) taken, (RIGHT - LEFT) * (BOTTOM - TOP) * 2);
        failures++;
    }
    diff = differences(&st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "read-back of what was drawn: %d pixels differ\n", diff);
        failures++;
    }
}

/* Each term of a blend weighed and truncated, as Glide's blend equation has the 3dfx Voodoo's, over one layer: the
   device's own blending, within a step, and so without a copy of the target for each batch, as a shader blend takes. */
static void
test_truncated_blend(gfx3d_renderer_t *gpu)
{
    for (int f = 0; f < 2; f++) {
        gfx3d_state_t     st;
        gfx3d_vertex_t    v[3];
        gfx3d_transfers_t before;
        gfx3d_transfers_t after;
        int               diff;

        reset_memory();
        target(&st, f ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
        st.gouraud       = 0;
        st.blend         = 1;
        st.blend_src     = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst     = GFX3D_BLEND_INV_SRC_ALPHA;
        st.blend_product = GFX3D_PRODUCT_TRUNCATE;
        memset(v, 0, sizeof(v));
        for (int i = 0; i < 3; i++) {
            v[i].attr.r = 90.0f;
            v[i].attr.g = 200.0f;
            v[i].attr.b = 30.0f;
            v[i].attr.a = 128.0f;
        }
        v[0].x = v[0].y = v[1].y = v[2].x = -4.0f;
        v[1].x                            = 4.0f * WIDTH;
        v[2].y                            = 4.0f * HEIGHT;
        before                            = gfx3d_transfers(gpu);
        gfx3d_draw(gpu, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_draw_triangle(&cpu_mem, &st, &v[0], &v[1], &v[2], 0.5f);
        gfx3d_synchronize(gpu);
        after = gfx3d_transfers(gpu);
        diff  = differences(&st, f ? 2 : 1);
        if ((diff > OUTLIERS) || (after.copies != before.copies) || (after.draws == before.draws)) {
            fprintf(stderr, "truncated blend %d: %d pixels differ, %d copies of the target, %d draws\n", f, diff,
                    (int) (after.copies - before.copies), (int) (after.draws - before.draws));
            failures++;
        }
    }
}

/* Random triangles of the state drawn both ways. */
static void
draw_both(gfx3d_renderer_t *gpu, const gfx3d_state_t *st)
{
    for (int i = 0; i < 12; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();

        gfx3d_draw(gpu, st, &a, &b, &c, 0.5f);
        gfx3d_draw_triangle(&cpu_mem, st, &a, &b, &c, 0.5f);
    }
}

static void
drawn_as_software(const char *what, const gfx3d_state_t *st)
{
    const int diff = differences(st, 1);

    if (diff > OUTLIERS) {
        fprintf(stderr, "synchronize begin, %s: %d pixels differ\n", what, diff);
        failures++;
    }
}

/* A read-back begun without waiting: what is drawn after it elsewhere goes on, its bytes land at the next synchronize
   that covers any of them, the renderer holds drawing until then, and what is drawn over them after it waits for it.
   A renderer closed with one in flight drops it. */
static void
test_synchronize_begin(gfx3d_renderer_t *gpu, gfx3d_backend_t backend)
{
    const int         begins = backend != GFX3D_BACKEND_OPENGL;
    gfx3d_state_t     first;
    gfx3d_state_t     second;
    gfx3d_transfers_t before;
    static const int  filled[4] = { 8, 4, 40, 30 };
    gfx3d_renderer_t *closed;
    gfx3d_guard_t    *guard;
    uint32_t          size;
    uint32_t          at;

    reset_memory();
    target(&first, GFX3D_FMT_RGB565);
    target(&second, GFX3D_FMT_RGB565);
    second.color_buffer.offset = TEXELS;
    size                       = (uint32_t) first.color_buffer.pitch * HEIGHT;
    gfx3d_synchronize(gpu);

    before = gfx3d_transfers(gpu);
    draw_both(gpu, &first);
    gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
    if (gfx3d_transfers(gpu).started != (before.started + (uint64_t) begins)) {
        fprintf(stderr, "synchronize begin: %d read-backs started\n", (int) (gfx3d_transfers(gpu).started - before.started));
        failures++;
    }
    if (!gfx3d_deferred(gpu)) {
        fprintf(stderr, "synchronize begin: nothing held while it is in flight\n");
        failures++;
    }
    draw_both(gpu, &second);
    gfx3d_synchronize_range(gpu, first.color_buffer.offset, size);
    drawn_as_software("range", &first);
    gfx3d_synchronize(gpu);
    drawn_as_software("the buffer beside", &second);
    if (gfx3d_deferred(gpu)) {
        fprintf(stderr, "synchronize begin: drawing held after everything landed\n");
        failures++;
    }

    /* over its bytes after it */
    draw_both(gpu, &first);
    gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
    draw_both(gpu, &first);
    gfx3d_synchronize(gpu);
    drawn_as_software("drawn over", &first);

    /* a reader of part of them */
    draw_both(gpu, &first);
    gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
    at = gfx3d_address(&first.color_buffer, 8, 8, 2);
    gfx3d_synchronize_range(gpu, at, 2);
    if (load(gpu_vram + at, 2) != load(cpu_vram + at, 2)) {
        fprintf(stderr, "synchronize begin: a reader of one pixel read %04x, not %04x\n", load(gpu_vram + at, 2), load(cpu_vram + at, 2));
        failures++;
    }
    gfx3d_synchronize(gpu);
    drawn_as_software("after a partial read", &first);

    /* sampled by a draw after it */
    draw_both(gpu, &first);
    gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
    second.textures                   = 1;
    second.texture[0].format          = GFX3D_FMT_RGB565;
    second.texture[0].log2_width      = 6;
    second.texture[0].log2_height     = 6;
    second.texture[0].level_offset[0] = first.color_buffer.offset;
    second.texture[0].level_pitch[0]  = WIDTH;
    second.texture[0].wrap_s          = GFX3D_WRAP_CLAMP;
    second.texture[0].wrap_t          = GFX3D_WRAP_CLAMP;
    draw_both(gpu, &second);
    gfx3d_synchronize(gpu);
    drawn_as_software("sampled", &second);
    drawn_as_software("sampled buffer", &first);
    second.textures = 0;

    /* it lands once: what the CPU writes into a depth buffer after it stays where drawing after that does not reach */
    first.depth_test  = 1;
    first.depth_write = 1;
    first.depth_func  = GFX3D_CMP_ALWAYS;
    draw_corner(gpu, &first, 2.0f * WIDTH);
    gfx3d_synchronize_begin(gpu, DEPTH, (uint32_t) first.depth_buffer.pitch * HEIGHT);
    gfx3d_synchronize_range(gpu, DEPTH, (uint32_t) first.depth_buffer.pitch * HEIGHT);
    cpu_write(gpu, &first.depth_buffer, 2, 60);
    draw_corner(gpu, &first, 8.0f);
    gfx3d_synchronize(gpu);
    drawn_as_software("after a CPU write", &first);
    first.depth_test  = 0;
    first.depth_write = 0;

    /* a fill over its bytes after it */
    draw_both(gpu, &first);
    gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
    fill_both(gpu, &first.color_buffer, 2, filled, 0x1234);
    gfx3d_synchronize(gpu);
    drawn_as_software("filled over", &first);

    /* a guard's CPU access */
    guard = gfx3d_guard_create(gpu, GFX3D_GUARD_OTHER_THREAD, NULL, NULL, NULL);
    if (guard) {
        gfx3d_guard_take(guard);
        draw_both(gpu, &first);
        gfx3d_guard_drew(guard, &first, 0, HEIGHT);
        gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
        gfx3d_guard_give(guard);
        gfx3d_guard_cpu_access(guard, at, 2);
        if (load(gpu_vram + at, 2) != load(cpu_vram + at, 2)) {
            fprintf(stderr, "synchronize begin: a guard's access read %04x, not %04x\n", load(gpu_vram + at, 2), load(cpu_vram + at, 2));
            failures++;
        }
        gfx3d_guard_synchronize(guard);
        gfx3d_guard_close(guard);
    }

    closed = gfx3d_renderer_create(&gpu_mem, backend);
    if (closed) {
        draw_both(closed, &first);
        gfx3d_synchronize_begin(closed, first.color_buffer.offset, size);
        gfx3d_renderer_close(closed);
    }
}

/* Drawing over the bytes of a read-back in flight does not wait for it: a draw and a fill over them land nothing,
   and a begin with one in flight starts no other. Video memory ends as software draws it however it is read then,
   by a range or through a guard, which tells of the rows drawn after; and what the CPU stores once it has read
   stays, no landing after it putting older pixels back. */
static void
test_drawing_over_a_read_back(gfx3d_renderer_t *gpu, gfx3d_backend_t backend)
{
    const int         begins    = backend != GFX3D_BACKEND_OPENGL;
    static const int  filled[4] = { 8, 4, 40, 30 };
    gfx3d_state_t     st;
    gfx3d_transfers_t begun;
    gfx3d_transfers_t after;
    guard_log_t       log;
    gfx3d_guard_t    *guard;
    uint32_t          size;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    size = (uint32_t) st.color_buffer.pitch * HEIGHT;
    gfx3d_synchronize(gpu);

    draw_both(gpu, &st);
    gfx3d_synchronize_begin(gpu, st.color_buffer.offset, size);
    begun = gfx3d_transfers(gpu);
    draw_both(gpu, &st);
    fill_both(gpu, &st.color_buffer, 2, filled, 0x1234);
    gfx3d_synchronize_begin(gpu, st.color_buffer.offset, size);
    after = gfx3d_transfers(gpu);
    if (begins && ((after.read_back != begun.read_back) || (after.started != begun.started))) {
        fprintf(stderr, "drawing over a read-back: %d bytes landed and %d read-backs started with one in flight\n",
                (int) (after.read_back - begun.read_back), (int) (after.started - begun.started));
        failures++;
    }
    gfx3d_synchronize(gpu);
    drawn_as_software("drawn and filled over one in flight", &st);

    draw_both(gpu, &st);
    gfx3d_synchronize_begin(gpu, st.color_buffer.offset, size);
    draw_both(gpu, &st);
    gfx3d_synchronize_range(gpu, st.color_buffer.offset, size);
    drawn_as_software("drawn over one in flight and read by a range", &st);
    gfx3d_synchronize(gpu);

    guard = gfx3d_guard_create(gpu, GFX3D_GUARD_OTHER_THREAD, guard_drawn, guard_holding, &log);
    if (!guard)
        return;
    for (int stored = 0; stored < 2; stored++) {
        memset(&log, 0, sizeof(log));
        gfx3d_guard_take(guard);
        draw_both(gpu, &st);
        gfx3d_guard_drew(guard, &st, 0, HEIGHT - 1);
        gfx3d_synchronize_begin(gpu, st.color_buffer.offset, size);
        draw_both(gpu, &st);
        gfx3d_guard_drew(guard, &st, 0, HEIGHT - 1);
        gfx3d_guard_give(guard);
        gfx3d_guard_cpu_access(guard, st.color_buffer.offset, size);
        if (!stored) {
            drawn_as_software("drawn over one in flight and read through a guard", &st);
            if (!log.told || (log.offset != st.color_buffer.offset) || (log.size != size)) {
                fprintf(stderr, "drawing over a read-back: the guard told of %x+%x, not of the rows drawn\n", log.offset, log.size);
                failures++;
            }
            continue;
        }
        cpu_write(gpu, &st.color_buffer, 2, 20);
        gfx3d_guard_take(guard);
        draw_corner(gpu, &st, 8.0f);
        gfx3d_guard_drew(guard, &st, 0, 8);
        gfx3d_synchronize_begin(gpu, st.color_buffer.offset, size);
        gfx3d_guard_give(guard);
        gfx3d_guard_synchronize(guard);
        drawn_as_software("stored by the CPU after one in flight", &st);
    }
    gfx3d_guard_close(guard);
}

/* Asks for the bytes again and again, as scan-out does a frame after another, until drawing over them is in video
   memory or ten seconds of asking have gone: GFX3D_SYNC_BEHIND when it never was, GFX3D_SYNC_LANDED when memory took
   pixels on the way. */
static int
ask_until_landed(gfx3d_renderer_t *gpu, gfx3d_guard_t *guard, uint32_t offset, uint32_t size)
{
    const clock_t end   = clock() + 10 * CLOCKS_PER_SEC;
    int           state = GFX3D_SYNC_BEHIND;
    int           all   = 0;

    while ((state & GFX3D_SYNC_BEHIND) && (clock() < end)) {
        state = guard ? gfx3d_guard_cpu_access_try(guard, offset, size) : gfx3d_synchronize_try(gpu, offset, size);
        all |= state;
    }
    return (state & GFX3D_SYNC_BEHIND) | (all & GFX3D_SYNC_LANDED);
}

/* A synchronize that does not wait: with nothing held over the bytes it takes and begins nothing; with drawing held
   over them it begins a read-back and says it is behind, then takes it once the device has run it, with what was
   drawn over them meanwhile after it; one in flight elsewhere lands on the way. Through a guard it tells of what
   landed and holds nothing after, and what the CPU stores after a read stays. A backend that begins none waits. */
static void
test_synchronize_try(gfx3d_renderer_t *gpu, gfx3d_backend_t backend)
{
    const int         begins = backend != GFX3D_BACKEND_OPENGL;
    gfx3d_state_t     first;
    gfx3d_state_t     second;
    gfx3d_transfers_t before;
    guard_log_t       log;
    gfx3d_guard_t    *guard;
    uint32_t          size;
    int               state;

    reset_memory();
    target(&first, GFX3D_FMT_RGB565);
    target(&second, GFX3D_FMT_RGB565);
    second.color_buffer.offset = TEXELS;
    size                       = (uint32_t) first.color_buffer.pitch * HEIGHT;
    gfx3d_synchronize(gpu);

    if (gfx3d_synchronize_try(gpu, first.color_buffer.offset, size)) {
        fprintf(stderr, "synchronize try: a state with nothing held\n");
        failures++;
    }
    before = gfx3d_transfers(gpu);
    draw_both(gpu, &second);
    if (gfx3d_synchronize_try(gpu, first.color_buffer.offset, size) || (gfx3d_transfers(gpu).started != before.started)) {
        fprintf(stderr, "synchronize try: took or began something for bytes nothing is held over\n");
        failures++;
    }

    draw_both(gpu, &first);
    state = gfx3d_synchronize_try(gpu, first.color_buffer.offset, size);
    if (state != (begins ? GFX3D_SYNC_BEHIND : GFX3D_SYNC_LANDED)) {
        fprintf(stderr, "synchronize try: state %d with drawing held over the bytes\n", state);
        failures++;
    }
    if (gfx3d_transfers(gpu).started != (before.started + (uint64_t) begins)) {
        fprintf(stderr, "synchronize try: %d read-backs started\n", (int) (gfx3d_transfers(gpu).started - before.started));
        failures++;
    }
    state = ask_until_landed(gpu, NULL, first.color_buffer.offset, size);
    if (begins && (state != GFX3D_SYNC_LANDED)) {
        fprintf(stderr, "synchronize try: state %d, the read-back did not land\n", state);
        failures++;
    }
    drawn_as_software("try", &first);
    if (!gfx3d_deferred(gpu)) {
        fprintf(stderr, "synchronize try: the drawing held elsewhere went\n");
        failures++;
    }

    /* one in flight elsewhere, and drawing over these bytes while theirs is */
    gfx3d_synchronize_try(gpu, second.color_buffer.offset, size);
    draw_both(gpu, &first);
    ask_until_landed(gpu, NULL, first.color_buffer.offset, size);
    draw_both(gpu, &first);
    gfx3d_synchronize_try(gpu, first.color_buffer.offset, size);
    draw_both(gpu, &first);
    if (ask_until_landed(gpu, NULL, first.color_buffer.offset, size) & GFX3D_SYNC_BEHIND) {
        fprintf(stderr, "synchronize try: behind after ten seconds of asking\n");
        failures++;
    }
    ask_until_landed(gpu, NULL, second.color_buffer.offset, size);
    drawn_as_software("try, drawn over while in flight", &first);
    drawn_as_software("try, the buffer beside", &second);
    if (gfx3d_deferred(gpu)) {
        fprintf(stderr, "synchronize try: drawing held after everything landed\n");
        failures++;
    }

    guard = gfx3d_guard_create(gpu, GFX3D_GUARD_OTHER_THREAD, guard_drawn, guard_holding, &log);
    if (!guard)
        return;
    memset(&log, 0, sizeof(log));
    gfx3d_guard_take(guard);
    draw_both(gpu, &first);
    gfx3d_guard_drew(guard, &first, 0, HEIGHT - 1);
    gfx3d_guard_give(guard);
    state = ask_until_landed(gpu, guard, first.color_buffer.offset, size);
    if ((state != GFX3D_SYNC_LANDED) || !log.told || (log.offset != first.color_buffer.offset) || (log.size != size) || log.holding) {
        fprintf(stderr, "synchronize try: a guard's gave state %d, told %d times of %x+%x, holding %d\n", state, log.told, log.offset,
                log.size, log.holding);
        failures++;
    }
    drawn_as_software("try through a guard", &first);

    gfx3d_guard_take(guard);
    draw_both(gpu, &first);
    gfx3d_guard_drew(guard, &first, 0, HEIGHT - 1);
    gfx3d_guard_give(guard);
    gfx3d_guard_cpu_access_try(guard, first.color_buffer.offset, size);
    gfx3d_guard_cpu_access(guard, first.color_buffer.offset, size);
    cpu_write(gpu, &first.color_buffer, 2, 20);
    if (gfx3d_guard_cpu_access_try(guard, first.color_buffer.offset, size)) {
        fprintf(stderr, "synchronize try: a guard's took or began something after everything was read\n");
        failures++;
    }
    drawn_as_software("stored by the CPU after a try", &first);
    gfx3d_guard_close(guard);
}

/* A plain copy from a buffer that holds drawing video memory lacks goes from one image to another on the device:
   it is held, nothing lands for it, and the destination ends as a copy in memory leaves it. So does one from a
   buffer with a read-back in flight, into one with a read-back in flight, and of more than was drawn, the rest
   from memory. Overlapping rectangles, another raster operation and a destination whose bytes swap are drawn in
   memory, the second reading what a held copy wrote. A draw samples a held copy's pixels, and a CPU store to the
   source after it leaves the copy. */
static void
test_copy_on_the_device(gfx3d_renderer_t *gpu, gfx3d_backend_t backend)
{
    static const int  part[4]  = { 10, 8, 50, 40 };
    static const int  most[4]  = { 2, 4, 54, 44 };
    static const int  again[4] = { 20, 12, 60, 44 };
    const int         begins   = backend != GFX3D_BACKEND_OPENGL;
    gfx3d_state_t     first;
    gfx3d_state_t     second;
    gfx3d_transfers_t before;
    gfx3d_renderer_t *fresh;
    gfx3d_guard_t    *guard;
    gfx3d_buffer_t    swapped;
    uint32_t          size;
    int               taken;

    reset_memory();
    target(&first, GFX3D_FMT_RGB565);
    target(&second, GFX3D_FMT_RGB565);
    second.color_buffer.offset = TEXELS;
    size                       = (uint32_t) first.color_buffer.pitch * HEIGHT;
    gfx3d_synchronize(gpu);

    draw_both(gpu, &first);
    before = gfx3d_transfers(gpu);
    taken  = copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, part, 4, 6, 0xcc);
    if ((taken != GFX3D_BLIT_HELD) || (gfx3d_transfers(gpu).read_back != before.read_back)) {
        fprintf(stderr, "copy on the device: taken as %d, %d bytes landed for it\n", taken, (int) (gfx3d_transfers(gpu).read_back - before.read_back));
        failures++;
    }
    /* another raster operation reads what the held copy wrote */
    taken = copy_both(gpu, &cpu_mem, NULL, &second.color_buffer, &first.color_buffer, part, 12, 10, 0x66);
    if (taken != GFX3D_BLIT_LANDED) {
        fprintf(stderr, "copy on the device: a raster operation over the source taken as %d\n", taken);
        failures++;
    }
    gfx3d_synchronize(gpu);
    drawn_as_software("copy, its source", &first);
    drawn_as_software("copy, its destination", &second);

    /* from a buffer whose drawing is in memory, nothing is gained on the device */
    taken = copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, again, 8, 2, 0xcc);
    if (taken != GFX3D_BLIT_LANDED) {
        fprintf(stderr, "copy on the device: from a buffer with nothing held taken as %d\n", taken);
        failures++;
    }

    /* into a buffer whose bytes swap, which no device copies, by a renderer holding no copy of it */
    fresh = gfx3d_renderer_create(&gpu_mem, backend);
    if (fresh) {
        draw_both(fresh, &first);
        swapped          = second.color_buffer;
        swapped.byte_xor = 1;
        taken            = copy_both(fresh, &cpu_mem, NULL, &first.color_buffer, &swapped, part, 4, 6, 0xcc);
        gfx3d_synchronize(fresh);
        gfx3d_renderer_close(fresh);
        if (taken != GFX3D_BLIT_LANDED) {
            fprintf(stderr, "copy on the device: into swapped bytes taken as %d\n", taken);
            failures++;
        }
        drawn_as_software("copy into swapped bytes, its source", &first);
        drawn_as_software("copy into swapped bytes, its destination", &second);
    }

    /* inside one buffer, the rectangles overlapping */
    draw_both(gpu, &first);
    taken = copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &first.color_buffer, part, 14, 12, 0xcc);
    if (taken != GFX3D_BLIT_LANDED) {
        fprintf(stderr, "copy on the device: overlapping rectangles taken as %d\n", taken);
        failures++;
    }
    gfx3d_synchronize(gpu);
    drawn_as_software("copy over itself", &first);

    /* from a buffer with a read-back in flight, then into one with a read-back in flight */
    draw_both(gpu, &first);
    gfx3d_synchronize_begin(gpu, first.color_buffer.offset, size);
    taken = copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, part, 4, 6, 0xcc);
    gfx3d_synchronize(gpu);
    draw_both(gpu, &first);
    copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, part, 4, 6, 0xcc);
    gfx3d_synchronize_begin(gpu, second.color_buffer.offset, size);
    before = gfx3d_transfers(gpu);
    draw_both(gpu, &first);
    if ((copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, again, 30, 20, 0xcc) != GFX3D_BLIT_HELD)
        || (taken != GFX3D_BLIT_HELD) || (begins && (gfx3d_transfers(gpu).read_back != before.read_back))) {
        fprintf(stderr, "copy on the device: with a read-back in flight, from its buffer taken as %d, into its buffer %d bytes landed\n",
                taken, (int) (gfx3d_transfers(gpu).read_back - before.read_back));
        failures++;
    }
    gfx3d_synchronize(gpu);
    drawn_as_software("copy from and into a read-back in flight, its source", &first);
    drawn_as_software("copy from and into a read-back in flight, its destination", &second);

    /* a draw samples the pixels of a held copy */
    draw_both(gpu, &second);
    copy_both(gpu, &cpu_mem, NULL, &second.color_buffer, &first.color_buffer, most, 3, 5, 0xcc);
    second.textures                   = 1;
    second.texture[0].format          = GFX3D_FMT_RGB565;
    second.texture[0].log2_width      = 6;
    second.texture[0].log2_height     = 6;
    second.texture[0].level_offset[0] = first.color_buffer.offset;
    second.texture[0].level_pitch[0]  = WIDTH;
    second.texture[0].wrap_s          = GFX3D_WRAP_CLAMP;
    second.texture[0].wrap_t          = GFX3D_WRAP_CLAMP;
    draw_both(gpu, &second);
    gfx3d_synchronize(gpu);
    drawn_as_software("copy sampled, the draw", &second);
    drawn_as_software("copy sampled, the copy", &first);
    second.textures = 0;

    /* blended pixels are not as memory holds them once landed: the destination's copy takes them from memory again */
    first.blend         = 1;
    first.blend_src     = GFX3D_BLEND_SRC_ALPHA;
    first.blend_dst     = GFX3D_BLEND_INV_SRC_ALPHA;
    first.blend_product = GFX3D_PRODUCT_TRUNCATE;
    draw_corner(gpu, &first, 60.0f);
    first.blend = 0;
    copy_both(gpu, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, most, 3, 5, 0xcc);
    gfx3d_synchronize(gpu);
    before = gfx3d_transfers(gpu);
    draw_corner(gpu, &second, 8.0f);
    gfx3d_synchronize(gpu);
    if (gfx3d_transfers(gpu).uploaded == before.uploaded) {
        fprintf(stderr, "copy on the device: a copy of blended pixels drawn on as the device held them\n");
        failures++;
    }
    drawn_as_software("copy of blended pixels, its source", &first);
    drawn_as_software("copy of blended pixels, its destination", &second);

    /* a CPU store to the source after it, read before and after through a guard */
    guard = gfx3d_guard_create(gpu, GFX3D_GUARD_OTHER_THREAD, NULL, NULL, NULL);
    if (guard) {
        gfx3d_guard_take(guard);
        draw_both(gpu, &first);
        gfx3d_guard_drew(guard, &first, 0, HEIGHT - 1);
        copy_both(gpu, &cpu_mem, guard, &first.color_buffer, &second.color_buffer, most, 40, 10, 0xcc);
        gfx3d_guard_give(guard);
        gfx3d_guard_cpu_access(guard, first.color_buffer.offset, size);
        cpu_write(gpu, &first.color_buffer, 2, 20);
        gfx3d_guard_cpu_access(guard, first.color_buffer.offset, size);
        gfx3d_guard_synchronize(guard);
        drawn_as_software("copy and a CPU store to its source, the source", &first);
        drawn_as_software("copy and a CPU store to its source, the copy", &second);
        gfx3d_guard_close(guard);
    }

    /* more than was drawn: the rest as memory holds it */
    fresh = gfx3d_renderer_create(&gpu_mem, backend);
    if (fresh) {
        draw_corner(fresh, &first, 20.0f);
        taken = copy_both(fresh, &cpu_mem, NULL, &first.color_buffer, &second.color_buffer, most, 0, 0, 0xcc);
        gfx3d_synchronize(fresh);
        gfx3d_renderer_close(fresh);
        if (taken != GFX3D_BLIT_HELD) {
            fprintf(stderr, "copy on the device: more than was drawn taken as %d\n", taken);
            failures++;
        }
        drawn_as_software("copy of more than was drawn, its source", &first);
        drawn_as_software("copy of more than was drawn, its destination", &second);
    }
}

/* Copies the device would take, but selected, averaged, of 4-bit pixels, bounded, of packed 24 bpp, filtered as 4:2:2,
   into 4:2:2, diffused into a carry, through a transparent pattern or masked by their texels' alpha, which no device
   draws: each lands in memory after the drawing in its source and its destination, as software draws it, the carry's
   errors left by the time it returns, and the backend keeps drawing. */
static void
test_selected_copy_lands(gfx3d_renderer_t *gpu, gfx3d_backend_t backend)
{
    static const char *const names[10] = { "selected copy", "averaged copy", "copy of 4-bit pixels", "bounded copy",
                                           "copy of packed 24 bpp", "YUV filtered", "into YUYV", "diffused",
                                           "copy through a transparent pattern", "copy masked by alpha" };
    const gfx3d_blit_rect_t  r        = { 10, 8, 50, 40, 4, 6, 0, 0 };

    for (int variant = 0; variant < 10; variant++) {
        /* drawn, as copied */
        const gfx3d_format_t format = (variant == 4) ? GFX3D_FMT_RGB332 : ((variant == 9) ? GFX3D_FMT_ARGB1555 : GFX3D_FMT_RGB565);
        gfx3d_state_t        first;
        gfx3d_state_t        second;
        gfx3d_blit_t         op;
        gfx3d_dither_carry_t carry;
        gfx3d_dither_carry_t cpu_carry;
        char                 what[64];
        int                  taken;

        reset_memory();
        target(&first, format);
        target(&second, format);
        second.color_buffer.offset = TEXELS;
        draw_both(gpu, &first);
        gfx3d_blit_reset(&op);
        op.dst.buffer            = second.color_buffer;
        op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.buffer = first.color_buffer;
        if (variant == 0) {
            op.pattern.kind                 = GFX3D_PATTERN_MONO;
            op.select.kind                  = GFX3D_SELECT_PATTERN;
            op.select.branch[0].source      = GFX3D_BRANCH_SOURCE;
            op.select.branch[0].outcome.rop = 0xcc;
            op.select.branch[1].value       = 0xf81f;
            op.select.branch[1].outcome.rop = 0xcc;
            for (int i = 0; i < 32; i++)
                op.pattern.rows[i] = 0x5a3c00ffu >> (i & 7);
        } else if (variant == 1) {
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
            op.average_breaks    = 0x0821; /* 565's channels */
        } else if (variant == 2) {
            op.dst.format            = GFX3D_FMT_I4;
            op.source.surface.format = GFX3D_FMT_I4;
        } else if (variant == 3) { /* by the bits of the source's own drawing */
            op.boundary.enable         = 1;
            op.boundary.surface.buffer = first.color_buffer;
        } else if (variant == 4) { /* its bytes as 8 bpp, the write mask's taken by turns */
            op.dst.format            = GFX3D_FMT_RGB332;
            op.source.surface.format = GFX3D_FMT_RGB332;
            op.write_mask            = 0x00ff00ff;
            op.triples.enable        = 1;
        } else if (variant == 6) { /* into the drawing as 4:2:2: each pixel the source colour's Y and its U or V */
            op.dst.format     = GFX3D_FMT_YUYV;
            op.source.convert = GFX3D_CONVERT_CHANNELS;
        } else if (variant == 7) { /* its colours by X error diffusion, the errors into the caller's carry */
            op.source.convert  = GFX3D_CONVERT_CHANNELS;
            op.reduce.diffuse  = 1;
            op.carry           = &cpu_carry;
        } else if (variant == 8) { /* the pixels under the pattern's clear bits stay as they are */
            op.pattern.kind        = GFX3D_PATTERN_MONO;
            op.pattern.transparent = 1;
            for (int i = 0; i < 32; i++)
                op.pattern.rows[i] = 0x5a3c00ffu >> (i & 7);
        } else if (variant == 9) { /* the pixels whose source alpha is 0 stay as they are */
            op.dst.format            = GFX3D_FMT_ARGB1555;
            op.source.surface.format = GFX3D_FMT_ARGB1555;
            op.source.alpha_mask     = GFX3D_ALPHA_MASK_DROP_ZERO;
        } else { /* the drawing read as 4:2:2: its Y of one column, its chroma along pairs to the right of it alone */
            static const gfx3d_step_t still = { 0, 0, 1, INT32_MAX, 0 };

            op.source.surface.format = GFX3D_FMT_YUYV;
            op.source.convert        = GFX3D_CONVERT_YUV_FILTERED;
            op.source.x              = still;
        }
        op.rects      = &r;
        op.rect_count = 1;
        memset(&cpu_carry, 0, sizeof(cpu_carry));
        gfx3d_blit_memory(&cpu_mem, &op);
        memset(&carry, 0, sizeof(carry));
        op.carry = (variant == 7) ? &carry : NULL;
        taken    = gfx3d_blit(gpu, &op);
        if ((variant == 7) && memcmp(&carry, &cpu_carry, sizeof(carry))) { /* left on return, as in memory */
            fprintf(stderr, "%s: the carry not as software leaves it on return\n", names[variant]);
            failures++;
        }
        gfx3d_synchronize(gpu);
        if ((taken != GFX3D_BLIT_LANDED) || (gfx3d_renderer_backend(gpu) != backend)) {
            fprintf(stderr, "%s: taken as %d, drawing with %s\n", names[variant], taken, gfx3d_backend_name(gfx3d_renderer_backend(gpu)));
            failures++;
        }
        snprintf(what, sizeof(what), "%s, its source", names[variant]);
        drawn_as_software(what, &first);
        snprintf(what, sizeof(what), "%s, its destination", names[variant]);
        drawn_as_software(what, &second);
    }
}

/* A blit and a line of one the backend does not draw land in memory after the triangle it holds, which they read
   and write over, and before the one drawn after them, which draws over what they wrote; the backend keeps
   drawing. */
static void
test_blit_lands_between_draws(gfx3d_renderer_t *gpu, gfx3d_backend_t backend)
{
    /* corners on whole pixels, so no pixel centre lies on an edge */
    static const float corners[6][2] = {
        { 2,  1  },
        { 60, 5  },
        { 7,  50 },
        { 50, 8  },
        { 94, 20 },
        { 64, 78 }
    };
    const gfx3d_blit_rect_t copy = { 40, 12, 90, 60, 3, 2 };
    gfx3d_state_t           st;
    gfx3d_vertex_t          v[6];
    gfx3d_blit_t            op;
    gfx3d_blit_t            line;
    gfx3d_line_walk_t       walk;
    gfx3d_line_pattern_t    pattern;
    gfx3d_line_pattern_t    along;
    int                     diff;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.gouraud = 0;
    for (int i = 0; i < 6; i++) {
        v[i]   = random_vertex();
        v[i].x = corners[i][0];
        v[i].y = corners[i][1];
    }
    gfx3d_blit_reset(&op);
    op.dst.buffer            = st.color_buffer;
    op.source.kind           = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer = st.color_buffer;
    op.outcome[0].rop        = 0x66; /* S ^ D */
    op.rects                 = &copy;
    op.rect_count            = 1;
    /* a line across both triangles, its source the texel (20, 10) the first draws */
    line                = op;
    line.outcome[0].rop = 0x96; /* P ^ S ^ D */
    line.source.x.phase = 20;
    line.source.y.phase = 10;
    walk.x              = 5;
    walk.y              = 45;
    walk.pixels         = 86;
    walk.y_major        = 0;
    walk.x_step         = 1;
    walk.y_step         = -1;
    walk.error          = 2 * 30 - 85;
    walk.increment      = 2 * 30;
    walk.decrement      = -2 * 85;
    walk.step_on_zero   = 0;
    memset(&pattern, 0, sizeof(pattern));
    pattern.kind        = GFX3D_PATTERN_MONO;
    pattern.bits        = 0x0f0f0f0f;
    pattern.length      = 24;
    pattern.repeat      = 2;
    pattern.transparent = 1;
    pattern.foreground  = 0x07e0;
    along               = pattern;

    gfx3d_draw(gpu, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &v[0], &v[1], &v[2], 0.5f);
    if (gfx3d_blit_line(gpu, &line, &walk, &along) != GFX3D_BLIT_LANDED) {
        fprintf(stderr, "line between draws: not landed\n");
        failures++;
    }
    gfx3d_blit_line_memory(&cpu_mem, &line, &walk, &pattern);
    /* 86 pixels, 2 a position: 43 positions on from 0, 19 of 24 */
    if ((along.position != 19) || (along.repeated != 0)) {
        fprintf(stderr, "line between draws: pattern at %u, %u\n", along.position, along.repeated);
        failures++;
    }
    if (gfx3d_blit(gpu, &op) != GFX3D_BLIT_LANDED) {
        fprintf(stderr, "blit between draws: not landed\n");
        failures++;
    }
    gfx3d_blit_memory(&cpu_mem, &op);
    gfx3d_draw(gpu, &st, &v[3], &v[4], &v[5], 0.5f);
    gfx3d_draw_triangle(&cpu_mem, &st, &v[3], &v[4], &v[5], 0.5f);
    gfx3d_synchronize(gpu);
    if (gfx3d_renderer_backend(gpu) != backend) {
        fprintf(stderr, "blit between draws: now drawing with %s\n", gfx3d_backend_name(gfx3d_renderer_backend(gpu)));
        failures++;
    }
    diff = differences(&st, 0);
    if (diff) {
        fprintf(stderr, "blit between draws: %d pixels differ\n", diff);
        failures++;
    }
}

/* A draw no device runs is drawn in memory, that draw alone, between what the backend drew before and after it, and the
   renderer stays on its backend: one with its colour and depth in the same bytes, one keyed on the nearest texel, one
   sampling a level in a memory of its own, one to a buffer outside video memory, one with a stencil and its destination
   alpha in a draw of its own, one whose blend rounds its sum once, one dithered as the Rage Pro dithers, one with a
   destination key, one with a bump map, one with three textures, one with a cube map, one with a raster
   operation, one held to a map short of its level, one fogged from a table at W, one filtering a planar texture's
   chroma in its planes, one filtered anisotropically, one counting the fragments it passes, whose count is
   software's, one with a float depth of z or of a W in widths given, one whose colour, depth or texture bytes
   swap (byte_xor), one with a texture of signed channels, and one sampling an L6V5U5 bump texture. The device runs
   the other two
   draws alone, which its count of draws says where the pixels differ by no more than the steps allowed. A line between
   two draws is drawn by the device as runs, and is checked by its pixels. */
static void
refused_draw_lands_in_memory(gfx3d_backend_t backend, const char *name, const gfx3d_state_t *st,
                             const gfx3d_state_t *refused, int line)
{
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_renderer_t *cpu = gfx3d_renderer_create(&cpu_mem, GFX3D_BACKEND_SOFTWARE);
    uint64_t          draws;
    int               diff;

    gfx3d_renderer_set_jit(cpu, GFX3D_JIT_OFF);
    for (int i = 0; i < 3; i++) {
        const gfx3d_vertex_t a = random_vertex();
        const gfx3d_vertex_t b = random_vertex();
        const gfx3d_vertex_t c = random_vertex();
        const gfx3d_state_t *s = (i == 1) ? refused : st;

        if ((i == 1) && line) {
            gfx3d_line(gpu, s, &a, &b, 1, 0.5f);
            gfx3d_line(cpu, s, &a, &b, 1, 0.5f);
            continue;
        }
        gfx3d_draw(gpu, s, &a, &b, &c, 0.5f);
        gfx3d_draw(cpu, s, &a, &b, &c, 0.5f);
    }
    gfx3d_synchronize(gpu);
    gfx3d_synchronize(cpu);
    if (gfx3d_renderer_passed(gpu) != gfx3d_renderer_passed(cpu)) {
        fprintf(stderr, "%s: %llu fragments passed, software %llu\n", name, (unsigned long long) gfx3d_renderer_passed(gpu),
                (unsigned long long) gfx3d_renderer_passed(cpu));
        failures++;
    }
    if (gfx3d_renderer_backend(gpu) != backend) {
        fprintf(stderr, "%s: now drawing with %s\n", name, gfx3d_backend_name(gfx3d_renderer_backend(gpu)));
        failures++;
    }
    draws = gfx3d_transfers(gpu).draws;
    if ((draws > 2) && !line) {
        fprintf(stderr, "%s: %d draws on the device\n", name, (int) draws);
        failures++;
    }
    diff = differences(st, 1);
    if (diff > OUTLIERS) {
        fprintf(stderr, "%s: %d pixels differ\n", name, diff);
        failures++;
    }
    gfx3d_renderer_close(cpu);
    gfx3d_renderer_close(gpu);
}

static void
test_refused_draws_land_in_memory(gfx3d_backend_t backend)
{
    gfx3d_state_t st;
    gfx3d_state_t refused;

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused                     = st;
    refused.depth_test          = 1;
    refused.depth_write         = 1;
    refused.depth_func          = GFX3D_CMP_ALWAYS;
    refused.depth_buffer.offset = st.color_buffer.offset;
    refused_draw_lands_in_memory(backend, "refused overlap", &st, &refused, 0);

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.texture[0].mag_filter       = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter       = GFX3D_FILTER_LINEAR;
    st.texture[0].key[0].func      = GFX3D_CMP_EQUAL;
    st.texture[0].key[0].key       = 0x40;
    st.texture[0].key[0].mask      = 0xc0;
    refused                        = st;
    refused.texture[0].key_nearest = 1;
    refused_draw_lands_in_memory(backend, "refused nearest key", &st, &refused, 0);

    /* the same keys under the rules that leave the texels' colour as it is */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.texture[0].mag_filter    = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter    = GFX3D_FILTER_LINEAR;
    st.texture[0].key[0].func   = GFX3D_CMP_EQUAL;
    st.texture[0].key[0].key    = 0x40;
    st.texture[0].key[0].mask   = 0xc0;
    refused                     = st;
    refused.texture[0].key_rule = GFX3D_KEY_RULE_ANY;
    refused_draw_lands_in_memory(backend, "refused any key", &st, &refused, 0);
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.texture[0].mag_filter    = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter    = GFX3D_FILTER_LINEAR;
    st.texture[0].key[0].func   = GFX3D_CMP_EQUAL;
    st.texture[0].key[0].key    = 0x40;
    st.texture[0].key[0].mask   = 0xc0;
    refused                     = st;
    refused.texture[0].key_rule = GFX3D_KEY_RULE_NEARER_LEVEL;
    refused_draw_lands_in_memory(backend, "refused nearer level key", &st, &refused, 0);

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    refused                            = st;
    refused.texture[0].level_memory[0] = &texture_mem;
    refused_draw_lands_in_memory(backend, "refused split chain", &st, &refused, 0);

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused                     = st;
    refused.color_buffer.memory = &other_mem;
    refused_draw_lands_in_memory(backend, "refused other memory", &st, &refused, 0);

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused     = st;
    refused.rop = 0x66; /* S xor D */
    refused_draw_lands_in_memory(backend, "refused raster operation", &st, &refused, 0);

    /* the stencil would count twice in two draws */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    depth_stencil(&st, 1);
    refused                    = st;
    refused.stencil_test       = 1;
    refused.stencil_func       = GFX3D_CMP_ALWAYS;
    refused.stencil_pass       = GFX3D_STENCIL_INCR_WRAP;
    refused.stencil_write_mask = 0xff;
    refused.blend              = 1;
    refused.blend_src          = GFX3D_BLEND_SRC_ALPHA;
    refused.blend_dst          = GFX3D_BLEND_INV_SRC_ALPHA;
    refused.dest_alpha         = GFX3D_DEST_ALPHA_ONE;
    refused_draw_lands_in_memory(backend, "refused stencil with alpha apart", &st, &refused, 0);

    /* the alpha planes, whose destination alpha the blend reads from the depth words */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_write         = 1;
    refused                = st;
    refused.alpha_in_depth = 1;
    refused.blend          = 1;
    refused.blend_src      = GFX3D_BLEND_SRC_ALPHA;
    refused.blend_dst      = GFX3D_BLEND_DST_ALPHA;
    refused.dest_alpha     = GFX3D_DEST_ALPHA_ADD;
    refused_draw_lands_in_memory(backend, "refused alpha planes read", &st, &refused, 0);

    /* a blend that rounds the sum of its two products once */
    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    refused                  = st;
    refused.blend            = 1;
    refused.blend_src        = GFX3D_BLEND_SRC_ALPHA;
    refused.blend_dst        = GFX3D_BLEND_INV_SRC_ALPHA;
    refused.blend_arithmetic = GFX3D_BLEND_SUM_ONCE;
    refused_draw_lands_in_memory(backend, "refused sum-once blend", &st, &refused, 0);

    /* the Rage Pro's dither: its matrix, under a dither and a dither taken back, and its green */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused               = st;
    refused.dither        = GFX3D_DITHER_TRUNCATED;
    refused.dither_matrix = GFX3D_DITHER_4X8;
    refused_draw_lands_in_memory(backend, "refused 4x8 dither", &st, &refused, 0);
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused                 = st;
    refused.dither_matrix   = GFX3D_DITHER_4X8;
    refused.dither_subtract = 1;
    refused.blend           = 1;
    refused.blend_src       = GFX3D_BLEND_SRC_ALPHA;
    refused.blend_dst       = GFX3D_BLEND_INV_SRC_ALPHA;
    refused_draw_lands_in_memory(backend, "refused 4x8 dither subtract", &st, &refused, 0);
    reset_memory();
    target(&st, GFX3D_FMT_XRGB1555);
    refused        = st;
    refused.dither = GFX3D_DITHER_FULL_RANGE_GREEN;
    refused_draw_lands_in_memory(backend, "refused green dither", &st, &refused, 0);

    /* a combiner with a unit's own product, and one with a quantized operand */
    for (int k = 0; k < 2; k++) {
        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        refused                             = st;
        refused.combine                     = 1;
        refused.combiner.color.rgb.a.source = GFX3D_SOURCE_ITERATED;
        refused.combiner.color.rgb.c.source = GFX3D_SOURCE_ITERATED;
        if (k)
            refused.combiner.color.rgb.c.quantize = 1;
        else
            refused.combiner.color.rgb.own_product = 1;
        refused_draw_lands_in_memory(backend, k ? "refused quantized operand" : "refused unit product", &st, &refused, 0);
    }

    /* a combiner that selects a colour by other bits than the shader */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_ARGB8888, 4, 1, TEXELS);
    refused                                  = st;
    refused.combine                          = 1;
    refused.combiner.stage[0].alpha.a.source = GFX3D_SOURCE_TEXEL;
    refused.combiner.stage[0].alpha.c.source = GFX3D_SOURCE_TEXEL;
    refused.combiner.color.rgb.a.source      = GFX3D_SOURCE_SELECTED;
    refused.combiner.color.rgb.c.source      = GFX3D_SOURCE_SELECTED;
    refused.combiner.color0                  = 0x00ff8040;
    refused.combiner.select_bits             = 1;
    refused_draw_lands_in_memory(backend, "refused selecting bits", &st, &refused, 0);

    /* an environment bump map, which only the interpreter draws */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    refused                          = st;
    refused.bump.enable              = 1;
    refused.bump.coord               = 1;
    refused.bump.matrix[0][0]        = 0.25f;
    refused.bump.matrix[1][1]        = 0.25f;
    refused.bump.map.log2_width      = 5;
    refused.bump.map.log2_height     = 5;
    refused.bump.map.levels          = 1;
    refused.bump.map.level_offset[0] = TEXELS + 32 * 32 * 2;
    refused_draw_lands_in_memory(backend, "refused bump map", &st, &refused, 0);

    /* three textures, which only the interpreter draws */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    refused            = st;
    refused.textures   = 3;
    refused.texture[1] = refused.texture[0];
    refused.texture[2] = refused.texture[0];
    refused_draw_lands_in_memory(backend, "refused three textures", &st, &refused, 0);

    /* a cube map, which only the interpreter draws */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    refused                 = st;
    refused.texture[0].cube = 1;
    refused_draw_lands_in_memory(backend, "refused cube map", &st, &refused, 0);

    /* a texture of the Rage Pro's filter rule */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.texture[0].mag_filter       = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter       = GFX3D_FILTER_LINEAR;
    refused                        = st;
    refused.texture[0].filter_rule = GFX3D_FILTER_RULE_CELLS;
    refused.texture[0].weight_bits = 4;
    refused_draw_lands_in_memory(backend, "refused filter cells", &st, &refused, 0);
    for (int rule = GFX3D_LOD_FOOTPRINT_LINEAR; rule <= GFX3D_LOD_MAX_DERIVATIVE; rule++) {
        static const char *const names[] = { "refused linear lod", "refused triangle lod", "refused span lod" };

        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        texture(&st, GFX3D_FMT_RGB565, 5, 4, TEXELS);
        st.texture[0].mip_filter    = GFX3D_MIP_LINEAR;
        refused                     = st;
        refused.texture[0].lod_rule = (gfx3d_lod_rule_t) rule;
        refused_draw_lands_in_memory(backend, names[rule - GFX3D_LOD_FOOTPRINT_LINEAR], &st, &refused, 0);
    }
    /* a rule of spans, which a triangle takes as GFX3D_MIP_LINEAR */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 4, TEXELS);
    st.texture[0].mip_filter      = GFX3D_MIP_LINEAR;
    refused                       = st;
    refused.texture[0].mip_filter = GFX3D_MIP_OTHER_ALPHA;
    refused_draw_lands_in_memory(backend, "refused span mip filter", &st, &refused, 0);

    /* a destination key, which compares the colours stored at each pixel */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused               = st;
    refused.dest_key.mode = GFX3D_KEY_NOT_EQUAL;
    refused.dest_key.mask = 0xffff;
    refused.dest_key.key  = 0x0000;
    refused_draw_lands_in_memory(backend, "refused destination key", &st, &refused, 0);

    /* a constant in place of the pixel's colour */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused                = st;
    refused.color_constant = 1;
    refused.constant_color = 0x1234;
    refused_draw_lands_in_memory(backend, "refused constant colour", &st, &refused, 0);

    /* a dither that holds the red to a largest */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused                = st;
    refused.dither         = GFX3D_DITHER_TRUNCATED;
    refused.dither_red_max = 6;
    refused_draw_lands_in_memory(backend, "refused red limit", &st, &refused, 0);

    /* a coordinate held to a map short of its level */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    st.texture[0].mag_filter       = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter       = GFX3D_FILTER_LINEAR;
    st.texture[0].wrap_s           = GFX3D_WRAP_CLAMP_GL;
    refused                        = st;
    refused.texture[0].clamp_width = 20;
    refused_draw_lands_in_memory(backend, "refused short clamp gl", &st, &refused, 0);

    /* a planar texture whose chroma is filtered in its planes, which the decode converts before the shader filters */
    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    texture(&st, GFX3D_FMT_YUV420, 3, 1, TEXELS);
    st.texture[0].chroma_offset[0]     = TEXELS + 64;
    st.texture[0].chroma_offset[1]     = TEXELS + 128;
    st.texture[0].mag_filter           = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter           = GFX3D_FILTER_LINEAR;
    refused                            = st;
    refused.texture[0].chroma_filtered = 1;
    refused_draw_lands_in_memory(backend, "refused filtered chroma", &st, &refused, 0);

    /* a float depth: z, in the IEEE single's layout and in half floats, and W in widths given, under the stencil byte */
    for (int k = 0; k < 3; k++) {
        static const char *names[3] = { "refused float z", "refused half float z", "refused float w widths" };

        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        if (k == 2)
            depth_stencil(&st, 1);
        else {
            st.depth_test  = 1;
            st.depth_write = 1;
            st.depth_func  = GFX3D_CMP_LESS;
        }
        if (k == 0) {
            st.depth_bits         = 32;
            st.depth_buffer.pitch = WIDTH * 4;
        }
        refused              = st;
        refused.depth_source = (k == 2) ? GFX3D_DEPTH_W_FLOAT : GFX3D_DEPTH_Z_FLOAT;
        if (k) {
            refused.depth_float.exponent_bits = (k == 2) ? 8 : 5;
            refused.depth_float.mantissa_bits = (k == 2) ? 16 : 10;
            refused.depth_float.bias          = (k == 2) ? 127 : 15;
        }
        refused_draw_lands_in_memory(backend, names[k], &st, &refused, 0);
    }

    /* a count of the fragments passed, which software keeps */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.depth_test        = 1;
    st.depth_write       = 1;
    st.depth_func        = GFX3D_CMP_LESS;
    refused              = st;
    refused.count_pixels = 1;
    refused_draw_lands_in_memory(backend, "refused passed count", &st, &refused, 0);

    /* bytes that swap: of the colour, of the depth and of a texture */
    for (int k = 0; k < 3; k++) {
        static const char *names[3] = { "refused swapped colour", "refused swapped depth", "refused swapped texture" };

        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        st.depth_test  = k == 1;
        st.depth_write = k == 1;
        st.depth_func  = GFX3D_CMP_LESS;
        if (k == 2)
            texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        refused = st;
        if (k == 0)
            refused.color_buffer.byte_xor = 3;
        else if (k == 1)
            refused.depth_buffer.byte_xor = 1;
        else
            refused.texture[0].byte_xor = 1;
        refused_draw_lands_in_memory(backend, names[k], &st, &refused, 0);
    }

    /* a texture of signed channels */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    refused                            = st;
    refused.texture[0].signed_channels = GFX3D_SIGNED_RGB;
    refused_draw_lands_in_memory(backend, "refused signed texture", &st, &refused, 0);

    /* a stage sampling an L6V5U5 bump texture itself */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    refused                   = st;
    refused.texture[0].format = GFX3D_FMT_L6V5U5;
    refused_draw_lands_in_memory(backend, "refused L6V5U5 texture", &st, &refused, 0);

    /* a texture filtered anisotropically */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_RGB565, 5, 4, TEXELS);
    st.texture[0].mag_filter     = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter     = GFX3D_FILTER_LINEAR;
    st.texture[0].mip_filter     = GFX3D_MIP_LINEAR;
    refused                      = st;
    refused.texture[0].max_aniso = 4;
    refused_draw_lands_in_memory(backend, "refused anisotropy", &st, &refused, 0);

    /* fog from the depth table's rule at W */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused                = st;
    refused.fog            = 1;
    refused.fog_color      = 0x204060;
    refused.fog_from_table = GFX3D_FOG_TABLE_W_UNIT;
    for (int i = 0; i < 256; i++)
        refused.fog_table[i] = (uint8_t) i;
    refused_draw_lands_in_memory(backend, "refused W fog table", &st, &refused, 0);

    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    refused_draw_lands_in_memory(backend, "line", &st, &st, 1);
}

/* A fill outside video memory lands there at once. */
static void
test_fill_other_memory(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t st;
    gfx3d_fill_t  fill;

    target(&st, GFX3D_FMT_RGB565);
    memset(&fill, 0, sizeof(fill));
    fill.buffer        = st.color_buffer;
    fill.buffer.memory = &other_mem;
    fill.bytes         = 2;
    fill.right         = 8;
    fill.bottom        = 8;
    fill.value         = 0x5aa5;
    if ((gfx3d_fill(gpu, &fill) != GFX3D_BLIT_LANDED) || (load(other_mem.base + gfx3d_address(&fill.buffer, 7, 7, 2), 2) != 0x5aa5)) {
        fprintf(stderr, "fill other memory: not landed\n");
        failures++;
    }
}

/* YUV texels by BT.601 and by a matrix in its place, as the interpreter converts them. */
static void
test_yuv_matrix(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t st;

    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    texture(&st, GFX3D_FMT_YUYV, 4, 1, TEXELS);
    st.texture_function = GFX3D_TEX_REPLACE;
    check_on_device(gpu, "yuv", &st, NULL, 1);
    st.texture[0].yuv.coef[0][0] = 1;
    st.texture[0].yuv.coef[1][1] = 1;
    st.texture[0].yuv.coef[2][2] = 1;
    check_on_device(gpu, "yuv of a matrix", &st, NULL, 1);
}

/* Planar YUV texels, 4:2:0, 4:1:0 and YUV_PLANAR's U and V of 2 x 1 texels, as the interpreter converts them: their U
   and V planes follow Y, where touch changes them in the second and third rounds, and a state with the planes swapped
   draws between. */
static void
test_planar_yuv(gfx3d_renderer_t *gpu)
{
    static const gfx3d_format_t formats[3] = { GFX3D_FMT_YUV420, GFX3D_FMT_YUV410, GFX3D_FMT_YUV_PLANAR };
    static const char *const    names[3]   = { "yuv 4:2:0", "yuv 4:1:0", "yuv planar 2 x 1" };

    for (int f = 0; f < 3; f++) {
        gfx3d_state_t st;
        gfx3d_state_t swapped;

        reset_memory();
        target(&st, GFX3D_FMT_ARGB8888);
        texture(&st, formats[f], 3, 1, TEXELS); /* Y 64 bytes, U and V 32, 16 or 4 */
        st.texture_function                 = GFX3D_TEX_REPLACE;
        st.texture[0].chroma_log2[0]        = 1;
        st.texture[0].chroma_offset[0]      = TEXELS + 64;
        st.texture[0].chroma_offset[1]      = TEXELS + 128;
        swapped                             = st;
        swapped.texture[0].chroma_offset[0] = TEXELS + 128;
        swapped.texture[0].chroma_offset[1] = TEXELS + 64;
        check_on_device(gpu, names[f], &st, &swapped, 1);
    }
}

/* Buffers of every other row, as each card of a Voodoo 2 pair keeps its rows, at 16 and 32 bits: the device refuses
   them, and the renderer draws them in memory as software does. */
static void
test_interleaved_rows(gfx3d_renderer_t *gpu)
{
    gfx3d_state_t st;

    for (int f = 0; f < 2; f++) {
        gfx3d_transfers_t before;

        reset_memory();
        target(&st, f ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
        st.depth_test                   = 1;
        st.depth_write                  = 1;
        st.depth_func                   = GFX3D_CMP_LESS;
        st.dither                       = GFX3D_DITHER_FULL_RANGE;
        st.color_buffer.log2_interleave = 1;
        st.depth_buffer.log2_interleave = 1;
        st.color_buffer.phase           = 1;
        st.depth_buffer.phase           = 1;
        before                          = gfx3d_transfers(gpu);
        check(gpu, "every other row", &st, NULL, 0);
        if (gfx3d_transfers(gpu).draws != before.draws) {
            fprintf(stderr, "every other row: drawn by the device\n");
            failures++;
        }
    }
}

/* The constant factors of EXT_blend_color, by the device's blend constant, which changes from draw to draw: its
   colour; its alpha alone, as a constant of that alpha in every channel; both, of a constant whose channels are its
   alpha; and wrapped, blended in the shader, exactly. The constants keep the destination's weight at three quarters
   or less, so the device's rounding, a step a layer, does not pile up. Fixed function by its colour and by an alpha
   unlike it is refused and drawn in memory. Run last: its random draws leave the other checks' as they were. */
static void
test_blend_constant(gfx3d_backend_t backend)
{
    static const struct {
        const char   *name;
        gfx3d_blend_t src;
        gfx3d_blend_t dst;
        uint32_t      color[2]; /* the constant of the draws, and of every other draw */
        int           wrap;
    } cases[] = {
        { "blend constant colour",  GFX3D_BLEND_CONST_COLOR, GFX3D_BLEND_INV_CONST_COLOR, { 0x80406080, 0xc0a08060 }, 0 },
        { "blend constant alpha",   GFX3D_BLEND_SRC_ALPHA,   GFX3D_BLEND_INV_CONST_ALPHA, { 0x80406080, 0xc0a08060 }, 0 },
        { "blend constant grey",    GFX3D_BLEND_CONST_COLOR, GFX3D_BLEND_CONST_ALPHA,     { 0x60606060, 0xa0a0a0a0 }, 0 },
        { "blend constant wrapped", GFX3D_BLEND_CONST_COLOR, GFX3D_BLEND_INV_CONST_ALPHA, { 0x80406080, 0xc0a08060 }, 1 }
    };
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;
    gfx3d_state_t     other;

    for (int f = 0; gpu && (f < 2); f++)
        for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
            reset_memory();
            target(&st, f ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
            st.gouraud        = !cases[i].wrap; /* flat where a step off by interpolation could wrap */
            st.blend          = 1;
            st.blend_src      = cases[i].src;
            st.blend_dst      = cases[i].dst;
            st.blend_wrap     = cases[i].wrap;
            st.blend_color    = cases[i].color[0];
            other             = st;
            other.blend_color = cases[i].color[1];
            check_on_device(gpu, cases[i].name, &st, &other, cases[i].wrap ? 0 : 2);
        }
    gfx3d_renderer_close(gpu);

    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    other             = st;
    other.blend       = 1;
    other.blend_src   = GFX3D_BLEND_CONST_COLOR;
    other.blend_dst   = GFX3D_BLEND_INV_CONST_ALPHA;
    other.blend_color = 0x40206080;
    refused_draw_lands_in_memory(backend, "refused constant colour and alpha", &st, &other, 0);
}

/* The signed operations, the source a two's complement byte added to the destination or taken from it, factors
   unread, which fixed function has not: blended in the shader as software blends them, flat, as a source a step off
   by interpolation could change sign, held and wrapped. Run last, as test_blend_constant. */
static void
test_blend_signed(gfx3d_backend_t backend)
{
    static const struct {
        const char      *name;
        gfx3d_blend_op_t op;
        int              wrap;
    } cases[] = {
        { "blend signed add",                      GFX3D_BLEND_OP_ADD_SIGNED,              0 },
        { "blend signed reverse subtract",         GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED, 0 },
        { "blend signed add wrapped",              GFX3D_BLEND_OP_ADD_SIGNED,              1 },
        { "blend signed reverse subtract wrapped", GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED, 1 }
    };
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;

    for (int f = 0; gpu && (f < 2); f++)
        for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
            reset_memory();
            target(&st, f ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
            st.gouraud    = 0;
            st.blend      = 1;
            st.blend_src  = GFX3D_BLEND_SRC_ALPHA;
            st.blend_dst  = GFX3D_BLEND_ZERO;
            st.blend_op   = cases[i].op;
            st.blend_wrap = cases[i].wrap;
            check_on_device(gpu, cases[i].name, &st, NULL, 0);
        }
    gfx3d_renderer_close(gpu);
}

/* Targets of a colour's red, its blue, or its green above its blue, drawn by the device as in memory: shaded, and
   blended over what is there by the destination's alpha, which these targets lack and read as FFh. */
static void
test_target_channels(gfx3d_backend_t backend)
{
    static const struct {
        const char    *name;
        gfx3d_format_t format;
    } targets[] = {
        { "r8",   GFX3D_FMT_R8   },
        { "b8",   GFX3D_FMT_B8   },
        { "g8b8", GFX3D_FMT_G8B8 }
    };
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;
    char              name[32];

    for (size_t t = 0; gpu && (t < (sizeof(targets) / sizeof(targets[0]))); t++)
        for (int blend = 0; blend < 2; blend++) {
            reset_memory();
            target(&st, targets[t].format);
            st.blend     = blend;
            st.blend_src = GFX3D_BLEND_DST_ALPHA;
            st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
            snprintf(name, sizeof(name), "%s%s", targets[t].name, blend ? " blended" : "");
            check_on_device(gpu, name, &st, NULL, blend ? 2 : 1);
        }
    gfx3d_renderer_close(gpu);
}

/* RGBA8888, ARGB8888 rotated right by 8, drawn by the device as in memory: texels of it replaced, nearest and
   filtered, from the decode's rows as they lie in memory, and a target of it shaded and blended over by its
   destination's alpha. */
static void
test_rgba8888(gfx3d_backend_t backend)
{
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;

    if (!gpu)
        return;
    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    texture(&st, GFX3D_FMT_RGBA8888, 4, 1, TEXELS);
    st.texture_function = GFX3D_TEX_REPLACE;
    check_on_device(gpu, "rgba8888 texels", &st, NULL, 1);
    st.texture[0].mag_filter = GFX3D_FILTER_LINEAR;
    st.texture[0].min_filter = GFX3D_FILTER_LINEAR;
    check_on_device(gpu, "rgba8888 texels filtered", &st, NULL, 1);
    for (int blend = 0; blend < 2; blend++) {
        reset_memory();
        target(&st, GFX3D_FMT_RGBA8888);
        st.blend     = blend;
        st.blend_src = GFX3D_BLEND_DST_ALPHA;
        st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
        check_on_device(gpu, blend ? "rgba8888 target blended" : "rgba8888 target", &st, NULL, blend ? 2 : 1);
    }
    gfx3d_renderer_close(gpu);
}

/* A level of detail held to min_lod, drawn by the device as in memory: mipmaps linear and nearest, held to 1.5 and past
   the last level, over triangles the texture both magnifies and minifies into. */
static void
test_min_lod(gfx3d_backend_t backend)
{
    static const char *names[4] = { "min lod linear", "min lod nearest", "min lod linear past the last",
                                    "min lod nearest past the last" };
    gfx3d_renderer_t  *gpu      = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t      st;

    for (int k = 0; gpu && (k < 4); k++) {
        reset_memory();
        target(&st, GFX3D_FMT_ARGB8888);
        texture(&st, GFX3D_FMT_RGB565, 6, 7, TEXELS);
        st.texture[0].min_filter = GFX3D_FILTER_LINEAR;
        st.texture[0].mip_filter = (k & 1) ? GFX3D_MIP_NEAREST : GFX3D_MIP_LINEAR;
        st.texture[0].min_lod    = (k & 2) ? 9.0f : 1.5f;
        check_on_device(gpu, names[k], &st, NULL, 1);
    }
    gfx3d_renderer_close(gpu);
}

/* NV10's register combiners with the mux on the lowest bit of spare 0's alpha, as the TNT classes' MASK_BIT LSB
   sets it, drawn by the device as in memory: flat, so the bit is the same in both. */
static void
test_rc_mux_lsb(gfx3d_backend_t backend)
{
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;

    if (!gpu)
        return;
    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    second_texture(&st, GFX3D_FMT_ARGB4444, 4, 1);
    nv10_combiners(&st);
    st.gouraud                   = 0; /* spare 0's alpha the same in memory and on the device, as its lowest bit */
    st.register_combiner.mux_lsb = 1;
    st.fog_color                 = 0x2080c0;
    check_on_device(gpu, "register combiner mux lsb", &st, NULL, 1);
    gfx3d_renderer_close(gpu);
}

/* Smoothing, which the device has not: a smoothed triangle refused and drawn in memory, and a smoothed line, which the
   renderer draws in memory. A triangle under a state smoothing only lines and points stays the device's. */
static void
test_smooth(gfx3d_backend_t backend)
{
    static const uint8_t kinds[2] = { GFX3D_SMOOTH_POLYGONS, GFX3D_SMOOTH_LINES };
    static const char   *names[2] = { "refused smooth", "refused smooth line" };
    gfx3d_renderer_t    *gpu      = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t        st;
    gfx3d_state_t        refused;

    if (!gpu)
        return;
    reset_memory();
    target(&st, GFX3D_FMT_ARGB8888);
    st.smooth = GFX3D_SMOOTH_LINES | GFX3D_SMOOTH_POINTS;
    check_on_device(gpu, "smooth lines and points, a triangle", &st, NULL, 1);
    gfx3d_renderer_close(gpu);

    for (int line = 0; line < 2; line++) {
        reset_memory();
        target(&st, GFX3D_FMT_ARGB8888);
        st.blend       = 1;
        st.blend_src   = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst   = GFX3D_BLEND_INV_SRC_ALPHA;
        refused        = st;
        refused.smooth = kinds[line];
        refused_draw_lands_in_memory(backend, names[line], &st, &refused, line);
    }
}

/* A slope term in the depth bias, which the depth the shader writes leaves the device's own no part in: refused and
   drawn in memory, triangle, line, and a line outlining a polygon of its own slope. Run last, as test_blend_constant. */
static void
test_depth_slope_bias(gfx3d_backend_t backend)
{
    static const char *names[3] = { "refused slope bias", "refused slope bias line", "refused slope bias outline" };
    gfx3d_state_t      st;
    gfx3d_state_t      refused;

    for (int line = 0; line < 3; line++) {
        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        st.depth_test            = 1;
        st.depth_write           = 1;
        st.depth_func            = GFX3D_CMP_LESS;
        refused                  = st;
        refused.depth_slope_bias = 0.5f;
        refused.depth_slope      = (line == 2) ? 0.015625f : 0.0f;
        refused_draw_lands_in_memory(backend, names[line], &st, &refused, line != 0);
    }
}

/* A depth of W = 1 / w held to 0 to 1, the triangles' w here 1 to 8, drawn by the device as in memory, within a step:
   tested and written, in 16 bits and in 24 above a stencil byte. Run last, as test_blend_constant. */
static void
test_depth_w_fixed(gfx3d_backend_t backend)
{
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;

    for (int bits24 = 0; gpu && (bits24 < 2); bits24++) {
        const gfx3d_transfers_t before = gfx3d_transfers(gpu);
        int                     diff;

        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        if (bits24)
            depth_stencil(&st, 1);
        st.depth_source = GFX3D_DEPTH_W_FIXED;
        for (int i = 0; i < 48; i++) {
            gfx3d_vertex_t v[3];

            for (int k = 0; k < 3; k++) {
                v[k]        = random_vertex();
                v[k].attr.w = 1.0f + 7.0f * v[k].attr.w;
            }
            gfx3d_draw(gpu, &st, &v[0], &v[1], &v[2], 0.5f);
            gfx3d_draw_triangle(&cpu_mem, &st, &v[0], &v[1], &v[2], 0.5f);
        }
        gfx3d_synchronize(gpu);
        diff = differences(&st, 1);
        if ((diff > OUTLIERS) || (gfx3d_transfers(gpu).draws == before.draws)) {
            fprintf(stderr, "depth from w fixed, %d bits: %d pixels differ, %s\n", bits24 ? 24 : 16, diff,
                    (gfx3d_transfers(gpu).draws == before.draws) ? "not drawn by the device" : "drawn by the device");
            failures++;
        }
    }
    gfx3d_renderer_close(gpu);
}

/* A CI8 texture keyed by one key on its texels' palette colour, which two indices share, and on their index, the
   draws alternating, drawn by the device as in memory: texels decoded under one are not taken for the other. Run
   last, as test_blend_constant. */
static void
test_key_color(gfx3d_backend_t backend)
{
    gfx3d_renderer_t *gpu = gfx3d_renderer_create(&gpu_mem, backend);
    gfx3d_state_t     st;
    gfx3d_state_t     other;

    if (!gpu)
        return;
    reset_memory();
    palette[0x50] = palette[0x51] = 0x40; /* reset_memory sets the palette */
    target(&st, GFX3D_FMT_RGB565);
    texture(&st, GFX3D_FMT_CI8, 5, 1, TEXELS);
    st.texture[0].key[0].func = GFX3D_CMP_EQUAL;
    st.texture[0].key[0].key  = 0x40;
    other                     = st;
    st.texture[0].key_color   = 1;
    check_on_device(gpu, "key on the palette colour and on the index", &st, &other, 1);
    gfx3d_renderer_close(gpu);
}

/* A colour and a depth buffer in a block swizzle, of 16-bit pixels and of 32-bit ones, in video memory unpaged and
   paged: drawn by the device, filled and copied, each pixel where the swizzle's formula puts it holds what software
   leaves in the same buffers in rows. */
static void
test_swizzled_buffers(gfx3d_backend_t backend)
{
    static const int color_rect[4] = { 8, 4, 40, 30 };
    static const int depth_rect[4] = { 20, 10, 90, 70 };

    for (uint32_t i = 0; i < (VRAM >> PAGE_LOG2); i++)
        pages[i] = ((i * 173u + 5u) % (VRAM >> PAGE_LOG2)) << PAGE_LOG2;
    for (int paged = 0; paged < 2; paged++)
        for (int wide = 0; wide < 2; wide++) {
            gfx3d_memory_t    memory = gpu_mem;
            gfx3d_renderer_t *gpu;
            gfx3d_state_t     rows;
            gfx3d_state_t     swizzled;
            gfx3d_transfers_t before;
            gfx3d_blit_t      op[2];
            gfx3d_blit_rect_t rect = { 30, 20, 80, 60, 4, 6 };
            unsigned int      cbytes;
            int               diff;

            if (paged) {
                memory.pages      = pages;
                memory.page_shift = PAGE_LOG2;
            }
            gpu = gfx3d_renderer_create(&memory, backend);
            if (!gpu)
                continue;
            reset_memory();
            target(&rows, wide ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565);
            rows.depth_test  = 1;
            rows.depth_write = 1;
            rows.depth_func  = GFX3D_CMP_LESS;
            if (wide)
                depth_stencil(&rows, 0);
            cbytes   = gfx3d_bytes_per_pixel(rows.color_format);
            swizzled = rows;
            for (int z = 0; z < 2; z++) {
                gfx3d_buffer_t *b = z ? &swizzled.depth_buffer : &swizzled.color_buffer;

                b->layout  = GFX3D_LAYOUT_SWIZZLE;
                b->swizzle = wide ? &depth32_blocks : &depth16_blocks;
            }
            /* each pixel alike where each layout puts it */
            for (int y = 0; y < HEIGHT; y++)
                for (int x = 0; x < WIDTH; x++)
                    for (int z = 0; z < 2; z++) {
                        const unsigned int bytes = z ? depth_bytes(&rows) : cbytes;
                        const uint32_t     value = ((uint32_t) (x * 131 + y * 71 + z * 29) * 2654435761u) >> 5;

                        store(cpu_vram + gfx3d_address(z ? &rows.depth_buffer : &rows.color_buffer, x, y, bytes), bytes, value);
                        store(gpu_vram + gpu_place(&memory, z ? &swizzled.depth_buffer : &swizzled.color_buffer, x, y, bytes), bytes, value);
                    }
            /* a copy of the colour over itself, which the device may take */
            for (int k = 0; k < 2; k++) {
                gfx3d_blit_reset(&op[k]);
                op[k].dst.buffer            = k ? swizzled.color_buffer : rows.color_buffer;
                op[k].dst.format            = rows.color_format;
                op[k].source.kind           = GFX3D_BLIT_SRC_SURFACE;
                op[k].source.surface.buffer = op[k].dst.buffer;
                op[k].source.surface.format = rows.color_format;
                op[k].rects                 = &rect;
                op[k].rect_count            = 1;
            }
            before = gfx3d_transfers(gpu);
            for (int i = 0; i < 48; i++) {
                const gfx3d_vertex_t a = random_vertex();
                const gfx3d_vertex_t b = random_vertex();
                const gfx3d_vertex_t c = random_vertex();

                if ((i == 16) || (i == 32)) {
                    const int      depth = i == 32;
                    const int     *r     = depth ? depth_rect : color_rect;
                    const uint32_t value = depth ? depth_fill(&rows, 1) : gfx3d_pack_color(rows.color_format, 0x80c08040u);
                    gfx3d_fill_t   f;

                    memset(&f, 0, sizeof(f));
                    f.bytes  = depth ? depth_bytes(&rows) : cbytes;
                    f.left   = r[0];
                    f.top    = r[1];
                    f.right  = r[2];
                    f.bottom = r[3];
                    f.value  = value;
                    f.buffer = depth ? rows.depth_buffer : rows.color_buffer;
                    gfx3d_fill_memory(&cpu_mem, &f);
                    f.buffer = depth ? swizzled.depth_buffer : swizzled.color_buffer;
                    gfx3d_fill(gpu, &f);
                }
                if (i == 24) {
                    gfx3d_blit_memory(&cpu_mem, &op[0]);
                    gfx3d_blit(gpu, &op[1]);
                }
                gfx3d_draw(gpu, &swizzled, &a, &b, &c, 0.5f);
                gfx3d_draw_triangle(&cpu_mem, &rows, &a, &b, &c, 0.5f);
            }
            gfx3d_synchronize(gpu);
            if (gfx3d_transfers(gpu).draws == before.draws) {
                fprintf(stderr, "swizzled buffers: not drawn by the device\n");
                failures++;
            }
            gfx3d_renderer_close(gpu);
            diff = differences_between(&memory, &swizzled, &rows, 1);
            if (diff > OUTLIERS) {
                fprintf(stderr, "swizzled buffers, %u-byte pixels%s: %d pixels differ\n", cbytes, paged ? ", paged" : "", diff);
                failures++;
            }
        }
}

int
main(int argc, char **argv)
{
    const gfx3d_backend_t backend = gfx3d_backend_named((argc > 1) ? argv[1] : NULL);
    gfx3d_renderer_t     *gpu;
    gfx3d_state_t         st;
    gfx3d_state_t         other;

    test_differences_at_precision();
    test_queue_growth();
    test_first_draw_beside_small_copies(backend);
    gpu = gfx3d_renderer_create(&gpu_mem, backend);
    if (!gpu || (gfx3d_renderer_backend(gpu) != backend)) {
        printf("%s cannot run here: skipped\n", gfx3d_backend_name(backend));
        gfx3d_renderer_close(gpu);
        return failures ? 1 : SKIPPED;
    }

    for (int f = 0; f < 2; f++) {
        const gfx3d_format_t format = f ? GFX3D_FMT_ARGB8888 : GFX3D_FMT_RGB565;

        reset_memory();
        target(&st, format);
        st.gouraud = 0;
        check(gpu, "flat", &st, NULL, 0);

        reset_memory();
        target(&st, format);
        check(gpu, "gouraud", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        check(gpu, "depth", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        st.dither = GFX3D_DITHER_TRUNCATED;
        check(gpu, "dither", &st, NULL, 1);

        /* the ATI 3D Rage's table, which the shaders take as the truncated dither: within a step */
        reset_memory();
        target(&st, format);
        st.dither = GFX3D_DITHER_FIFTEENTHS;
        check(gpu, "dither fifteenths", &st, NULL, 1);

        /* flat, so that every pixel is exact: dithered over the destination's whole range, by either matrix */
        for (int m = GFX3D_DITHER_4X4; m <= GFX3D_DITHER_2X2; m++) {
            reset_memory();
            target(&st, format);
            st.gouraud           = 0;
            st.dither            = GFX3D_DITHER_FULL_RANGE;
            st.dither_matrix     = (gfx3d_dither_matrix_t) m;
            check(gpu, m ? "dither full range 2x2" : "dither full range", &st, NULL, 0);
        }

        reset_memory();
        target(&st, format);
        st.fog       = 1;
        st.fog_color = 0x204080;
        check(gpu, "fog", &st, NULL, 1);

        /* a depth from w as the 3dfx Voodoo's W buffer stores it, a biased depth, and a depth test on a constant that
           writes no depth, drawn by the device */
        reset_memory();
        target(&st, format);
        st.depth_test   = 1;
        st.depth_write  = 1;
        st.depth_func   = GFX3D_CMP_LESS;
        st.depth_source = GFX3D_DEPTH_W_FLOAT16;
        check_on_device(gpu, "depth from w", &st, NULL, 1);
        st.depth_source = GFX3D_DEPTH_Z;
        st.depth_bias   = -3000;
        check_on_device(gpu, "depth bias", &st, NULL, 1);
        st.depth_bias          = 0;
        st.depth_write         = 0;
        st.depth_test_constant = 1;
        st.depth_constant      = 0x8000;
        check_on_device(gpu, "depth test on a constant", &st, NULL, 1);

        /* the 3dfx Voodoo's alpha planes: the alpha the pixel leaves in place of its depth, as it is, and as one, its
           complement, zero and itself under a blend that reads no destination alpha, which rounds as "blend" does;
           drawn by the device */
        st.depth_test          = 0;
        st.depth_test_constant = 0;
        st.depth_write         = 1;
        st.alpha_in_depth      = 1;
        check_on_device(gpu, "alpha in depth", &st, NULL, 1);
        st.blend     = 1;
        st.blend_src = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
        {
            static const struct {
                gfx3d_dest_alpha_t mode;
                const char        *name;
            } planes[] = {
                { GFX3D_DEST_ALPHA_ONE,     "alpha in depth one"      },
                { GFX3D_DEST_ALPHA_INV_SRC, "alpha in depth inverted" },
                { GFX3D_DEST_ALPHA_ZERO,    "alpha in depth zero"     },
                { GFX3D_DEST_ALPHA_SRC,     "alpha in depth blended"  },
            };

            for (size_t i = 0; i < sizeof(planes) / sizeof(planes[0]); i++) {
                st.dest_alpha = planes[i].mode;
                check_on_device(gpu, planes[i].name, &st, NULL, 2);
            }
        }

        /* the destination alpha the alpha going into the blend adds to, held to 255 */
        st.alpha_in_depth = 0;
        st.depth_write    = 0;
        st.dest_alpha     = GFX3D_DEST_ALPHA_ADD;
        check_on_device(gpu, "dest alpha add", &st, NULL, 2);

        /* flat pixels dropped by combine keys on bit 7 of the iterated red and bit 0 of its alpha, drawn by the device */
        reset_memory();
        target(&st, format);
        st.gouraud                   = 0;
        st.combine                   = 1;
        st.combiner.color.rgb        = pass(GFX3D_SOURCE_ITERATED);
        st.combiner.color.alpha      = pass(GFX3D_SOURCE_ITERATED);
        st.combiner.key[0].source    = GFX3D_SOURCE_ITERATED;
        st.combiner.key[0].test.func = GFX3D_CMP_EQUAL;
        st.combiner.key[0].test.mask = 0x00800000;
        st.combiner.key[1].source    = GFX3D_SOURCE_ITERATED;
        st.combiner.key[1].test.func = GFX3D_CMP_EQUAL;
        st.combiner.key[1].test.key  = 0x01000000;
        st.combiner.key[1].test.mask = 0x01000000;
        check_on_device(gpu, "combine keys", &st, NULL, 0);

        reset_memory();
        target(&st, format);
        st.fog       = 1;
        st.fog_color = 0x204080;

        /* the 3dfx Voodoo's fog table at W, drawn by the device */
        st.fog_from_table = GFX3D_FOG_TABLE_W;
        for (int i = 0; i < 64; i++) {
            st.fog_table[i]       = (uint8_t) (255 - i * 4);
            st.fog_table_delta[i] = (uint8_t) (i * 37);
        }
        check_on_device(gpu, "fog table w", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        st.alpha_test = 1;
        st.alpha_func = GFX3D_CMP_GREATER;
        st.alpha_ref  = 0x80;
        check(gpu, "alpha test", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        st.color_write_mask = f ? 0x00ff00ff : 0x07e0;
        check(gpu, "write mask", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        st.clip_left   = 10;
        st.clip_top    = 7;
        st.clip_right  = 70;
        st.clip_bottom = 50;
        check(gpu, "clip", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        {
            static const gfx3d_clip_rect_t rects[GFX3D_MAX_CLIP_RECTS] = {
                { 6,  4,  50, 40, 0 }, /* including */
                { 30, 20, 90, 60, 0 }, /* including, overlapping the first */
                { 20, 10, 40, 30, 1 }, /* excluding, across both */
                { 60, 2,  80, 16, 0 }, /* including, apart */
                { 64, 6,  70, 12, 1 }, /* excluding, inside the fourth */
                { 2,  44, 24, 62, 0 }, /* including, apart */
                { 44, 34, 56, 46, 1 }, /* excluding, across the first two */
                { 82, 40, 94, 64, 1 }  /* excluding, across the second's right edge */
            };

            st.clip_rects = GFX3D_MAX_CLIP_RECTS;
            memcpy(st.clip_rect, rects, sizeof(rects));
        }
        check_on_device(gpu, "clip rectangles", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        st.blend     = 1;
        st.blend_src = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
        check(gpu, "blend", &st, NULL, 2);

        /* NV3's colour operation and texel offset, which the backend draws in memory */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        st.color_op                = GFX3D_COLOR_INVERT;
        st.texture[0].texel_offset = 0.5f;
        check(gpu, "colour operation and texel offset", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        tile(&st.color_buffer, gfx3d_bytes_per_pixel(format));
        tile(&st.depth_buffer, 2);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        check(gpu, "tiled", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        check(gpu, "texture nearest", &st, NULL, 1);

        /* a colour and a depth buffer in Morton orders, and a texture in a compact one that is not square */
        reset_memory();
        target(&st, format);
        morton(&st.color_buffer, GFX3D_LAYOUT_MORTON);
        morton(&st.depth_buffer, GFX3D_LAYOUT_COMPACT_MORTON);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        texture(&st, GFX3D_FMT_ARGB4444, 5, 1, TEXELS);
        st.texture[0].log2_height = 3;
        st.texture[0].layout      = GFX3D_LAYOUT_COMPACT_MORTON;
        check(gpu, "morton", &st, NULL, 1);

        /* a texture in an order of its own, after the same texels in rows */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB8888, 3, 1, TEXELS);
        st.texture_function = GFX3D_TEX_REPLACE;
        check(gpu, "rows before an order", &st, NULL, 1);
        st.texture[0].order = order_of_8();
        check_on_device(gpu, "texel order", &st, NULL, 1);

        /* indices of 2 x 2 texels by a codebook, and by another */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_VQ8, 4, 1, TEXELS);
        st.texture_function = GFX3D_TEX_REPLACE;
        for (int k = 0; k < 2; k++) {
            st.texture[0].codebook    = codebook_of(k);
            st.texture[0].codebook_id = (uint64_t) k + 1;
            check_on_device(gpu, k ? "another codebook" : "codebook", &st, NULL, 1);
        }

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB4444, 4, 1, TEXELS);
        st.texture_function      = GFX3D_TEX_REPLACE;
        st.texture[0].mag_filter = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter = GFX3D_FILTER_LINEAR;
        st.texture[0].wrap_s     = GFX3D_WRAP_MIRROR;
        st.texture[0].wrap_t     = GFX3D_WRAP_MIRROR;
        check(gpu, "texture bilinear mirror", &st, NULL, 1);

        st.texture[0].weight_bits = 4;
        check(gpu, "texture bilinear four-tap", &st, NULL, 1);

        /* mirrored as the 3dfx TMU mirrors: odd repeats complemented, the taps repeating */
        st.texture[0].wrap_s = GFX3D_WRAP_MIRROR_COMPLEMENT;
        st.texture[0].wrap_t = GFX3D_WRAP_MIRROR_COMPLEMENT;
        check_on_device(gpu, "texture bilinear mirror complement", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB8888, 5, 1, TEXELS);
        st.texture[0].mag_filter   = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter   = GFX3D_FILTER_LINEAR;
        st.texture[0].wrap_s       = GFX3D_WRAP_CLAMP;
        st.texture[0].wrap_t       = GFX3D_WRAP_CLAMP;
        st.texture[0].clamp_width  = 20;
        st.texture[0].clamp_height = 12;
        check(gpu, "texture clamp", &st, NULL, 1);

        /* the same texels clamped and repeated */
        reset_memory();
        other                   = st;
        other.texture[0].wrap_s = GFX3D_WRAP_REPEAT;
        other.texture[0].wrap_t = GFX3D_WRAP_REPEAT;
        check(gpu, "texture clamp and repeat", &st, &other, 1);

        /* outside the map the border colour, each draw its own */
        reset_memory();
        st.texture[0].wrap_s          = GFX3D_WRAP_BORDER;
        st.texture[0].wrap_t          = GFX3D_WRAP_BORDER;
        st.texture[0].border_color    = 0x80c04020;
        other                         = st;
        other.texture[0].border_color = 0xff20e060;
        check(gpu, "texture border", &st, &other, 1);

        /* mirrored once, then the edge texel or the border, of the map the clamp keeps to */
        reset_memory();
        st.texture[0].wrap_s = GFX3D_WRAP_MIRROR_ONCE;
        st.texture[0].wrap_t = GFX3D_WRAP_MIRROR_ONCE_BORDER;
        check_on_device(gpu, "texture mirror once", &st, NULL, 1);
        reset_memory();
        st.texture[0].wrap_s = GFX3D_WRAP_MIRROR_ONCE_BORDER;
        st.texture[0].wrap_t = GFX3D_WRAP_MIRROR_ONCE;
        check_on_device(gpu, "texture mirror once border", &st, NULL, 1);

        /* held to the map, the level, the border weighing in at its edges; |s| first; nearest and bilinear */
        st.texture[0].clamp_width  = 0;
        st.texture[0].clamp_height = 0;
        for (int nearest = 0; nearest < 2; nearest++) {
            st.texture[0].mag_filter = nearest ? GFX3D_FILTER_NEAREST : GFX3D_FILTER_LINEAR;
            st.texture[0].min_filter = st.texture[0].mag_filter;
            reset_memory();
            st.texture[0].wrap_s = GFX3D_WRAP_CLAMP_GL;
            st.texture[0].wrap_t = GFX3D_WRAP_MIRROR_ONCE_GL;
            check_on_device(gpu, nearest ? "texture nearest clamp gl" : "texture clamp gl", &st, NULL, 1);
            reset_memory();
            st.texture[0].wrap_s = GFX3D_WRAP_MIRROR_ONCE_GL;
            st.texture[0].wrap_t = GFX3D_WRAP_CLAMP_GL;
            check_on_device(gpu, nearest ? "texture nearest mirror once gl" : "texture mirror once gl", &st, NULL, 1);
        }

        /* the same bytes with the base level in tiles, and in rows */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB8888, 5, 2, TEXELS);
        st.texture[0].tiled_levels     = 1;
        st.texture[0].log2_tile_width  = 5;
        st.texture[0].log2_tile_height = 2;
        other                          = st;
        other.texture[0].tiled_levels  = 0;
        check(gpu, "texture tiled levels", &st, &other, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 6, 7, TEXELS);
        st.texture[0].min_filter = GFX3D_FILTER_LINEAR;
        st.texture[0].mip_filter = GFX3D_MIP_LINEAR;
        check(gpu, "texture trilinear", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB1555, 6, 7, TEXELS);
        st.texture[0].mip_filter = GFX3D_MIP_NEAREST;
        st.texture[0].lod_bias   = 0.5f;
        st.texel_alpha_mask      = GFX3D_TEXEL_ALPHA_CUT;
        check(gpu, "texture mip nearest alpha mask", &st, NULL, 1);

        st.texture[0].mip_filter = GFX3D_MIP_FLOOR;
        check(gpu, "texture mip floor alpha mask", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        st.texture[0].mag_filter  = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter  = GFX3D_FILTER_LINEAR;
        st.texture[0].key[0].func = GFX3D_CMP_EQUAL;
        st.texture[0].key[0].key  = 0x40;
        st.texture[0].key[0].mask = 0xc0;
        check(gpu, "texture key", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_CI8, 5, 1, TEXELS);
        st.texture_function = GFX3D_TEX_DECAL_ALPHA;
        check(gpu, "texture palette", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB8888, 5, 1, 0);
        st.texture[0].memory    = &texture_mem;
        st.texture[0].memory_id = 1;
        st.texture_function     = GFX3D_TEX_ADD;
        check(gpu, "texture memory", &st, NULL, 1);

        /* textures that share a batch */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        other = st;
        texture(&other, GFX3D_FMT_ARGB4444, 4, 1, TEXELS + 0x4000);
        check(gpu, "texture switch", &st, &other, 1);

        /* a texture that other draws into: a texel's Gouraud colour may round a step of RGB565 the other way on the
           GPU, which every pixel it magnifies into takes, 8 steps of an ARGB8888 target */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        target(&other, GFX3D_FMT_RGB565);
        other.color_buffer.offset = TEXELS;
        other.color_buffer.pitch  = 64;
        other.clip_right          = 32;
        other.clip_bottom         = 32;
        check(gpu, "texture drawn into", &st, &other, f ? 8 : 1);

        /* stage 0 times stage 1, times the iterated colour */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        second_texture(&st, GFX3D_FMT_ARGB4444, 4, 1);
        voodoo_units(&st);
        st.combiner.stage[0].rgb   = combine_of(GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_ZERO);
        st.combiner.stage[0].alpha = st.combiner.stage[0].rgb;
        st.combiner.color.rgb      = combine_of(GFX3D_SOURCE_TEXTURE, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_ZERO);
        check(gpu, "stages modulate", &st, NULL, 1);

        /* register combiners, NV10's and NV4's, on two textures and the specular colour and fog */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        second_texture(&st, GFX3D_FMT_ARGB4444, 4, 1);
        nv10_combiners(&st);
        st.fog_color = 0x2080c0;
        check(gpu, "register combiner", &st, NULL, 1);

        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB8888, 5, 1, TEXELS);
        second_texture(&st, GFX3D_FMT_ARGB4444, 4, 1);
        nv4_combiners(&st);
        /* its stage 1 doubles: an interpolated colour the GPU rounds a level apart comes out two apart, four through
           both stages, of an ARGB8888 target */
        check(gpu, "register combiner as NV4's", &st, NULL, f ? 4 : 1);

        /* registers past the last read 0 and take no writes, here and in software: 15 in the final colour, 17 written
           by stage 1 */
        st.register_combiner.final.a             = rc_in(GFX3D_RC_TEXTURE1, 1, GFX3D_RC_UNSIGNED_IDENTITY);
        st.register_combiner.final.b             = rc_in(GFX3D_RC_CONSTANT0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
        st.register_combiner.final.c             = rc_in(15, 0, GFX3D_RC_UNSIGNED_INVERT);
        st.register_combiner.final.e             = rc_in(GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY);
        st.register_combiner.final.f             = rc_in(GFX3D_RC_TEXTURE0, 0, GFX3D_RC_UNSIGNED_IDENTITY);
        st.register_combiner.stage[1].rgb.ab_out = 17;
        check(gpu, "register combiner past its registers", &st, NULL, 1);

        /* three stages, the third reading constant 2; its stage 1 doubles, as NV4's does */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB8888, 5, 1, TEXELS);
        second_texture(&st, GFX3D_FMT_ARGB4444, 4, 1);
        r100_combiners(&st);
        check(gpu, "register combiner of three stages", &st, NULL, f ? 4 : 1);

        /* stage 1 blended into stage 0 by the fraction of the level of detail, the other way at odd levels */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 6, 7, TEXELS);
        second_texture(&st, GFX3D_FMT_RGB565, 6, 7);
        voodoo_units(&st);
        for (int i = 0; i < 2; i++) {
            st.texture[i].min_filter = GFX3D_FILTER_LINEAR;
            st.texture[i].mip_filter = GFX3D_MIP_FLOOR;
        }
        st.combiner.stage[0].rgb   = combine_of(GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_LOD_FRACTION, GFX3D_SOURCE_TEXEL);
        st.combiner.stage[0].alpha = st.combiner.stage[0].rgb;
        st.combiner.stage[0].flip  = GFX3D_FLIP_ODD;
        check(gpu, "stages trilinear", &st, NULL, 1);

        /* the same with the even levels on stage 0 and the odd ones on stage 1 */
        st.texture[0].level_parity = GFX3D_PARITY_EVEN;
        st.texture[1].level_parity = GFX3D_PARITY_ODD;
        check(gpu, "stages trilinear split", &st, NULL, 1);

        /* each stage blended towards its texel by its own detail factor, as a 3dfx TMU fades in a detail texture */
        st.texture[0].level_parity = GFX3D_PARITY_ANY;
        st.texture[1].level_parity = GFX3D_PARITY_ANY;
        st.combiner.stage[1].rgb   = combine_of(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_DETAIL, GFX3D_SOURCE_ZERO);
        st.combiner.stage[1].alpha = st.combiner.stage[1].rgb;
        st.combiner.stage[0].rgb   = combine_of(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_DETAIL, GFX3D_SOURCE_NEXT_STAGE);
        st.combiner.stage[0].alpha = st.combiner.stage[0].rgb;
        st.combiner.stage[0].flip  = GFX3D_FLIP_NEVER;
        st.combiner.detail[0]      = (gfx3d_detail_t) { 0x300, 4, 0xe0 };
        st.combiner.detail[1]      = (gfx3d_detail_t) { 0x200, 6, 0xff };
        check_on_device(gpu, "detail factor", &st, NULL, 1);

        /* the same under a bias, on one level each, unfiltered: the factor counts from the level of detail before
           the bias, which the stages derive though their sampling needs none */
        for (int i = 0; i < 2; i++) {
            st.texture[i].lod_bias   = 1.5f;
            st.texture[i].levels     = 1;
            st.texture[i].mip_filter = GFX3D_MIP_NONE;
            st.texture[i].min_filter = st.texture[i].mag_filter;
        }
        check_on_device(gpu, "detail factor before the bias", &st, NULL, 1);
        for (int i = 0; i < 2; i++)
            st.texture[i].lod_bias = 0.0f;
        memset(st.combiner.detail, 0, sizeof(st.combiner.detail));

        /* the colour unit on constant colours, colour 0 where the texture alpha's top bit is set, and the depth as
           an alpha, its outputs inverted */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB4444, 4, 1, TEXELS);
        voodoo_units(&st);
        st.combiner.color0             = 0x80402010;
        st.combiner.color1             = 0x40c08020;
        st.combiner.color.rgb          = combine_of(GFX3D_SOURCE_COLOR1, GFX3D_SOURCE_SELECTED, GFX3D_SOURCE_DEPTH, GFX3D_SOURCE_SELECTED);
        st.combiner.color.rgb.c.alpha  = 1;
        st.combiner.color.rgb.invert   = 1;
        st.combiner.color.alpha        = combine_of(GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_DEPTH);
        st.combiner.color.alpha.invert = 1;
        check(gpu, "combiner sources", &st, NULL, 1);

        /* operands complemented and as alphas, a signed add and scales: the texture's complement weighed by the
           iterated alpha, plus colour 0, less 128, doubled; the iterated alpha less the texture's, plus colour 1,
           times 4; stage 0's texel weighed by its level's complemented fraction, doubled */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_ARGB4444, 4, 1, TEXELS);
        voodoo_units(&st);
        st.combiner.product                   = GFX3D_PRODUCT_ROUND;
        st.combiner.color0                    = 0x30a05010;
        st.combiner.color1                    = 0x10204080;
        st.combiner.stage[0].rgb              = combine_of(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_LOD_FRACTION, GFX3D_SOURCE_ZERO);
        st.combiner.stage[0].rgb.c.complement = 1;
        st.combiner.stage[0].rgb.scale        = 1;
        st.combiner.color.rgb                 = combine_of(GFX3D_SOURCE_TEXTURE, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_COLOR0);
        st.combiner.color.rgb.a.complement    = 1;
        st.combiner.color.rgb.c.alpha         = 1;
        st.combiner.color.rgb.signed_add      = 1;
        st.combiner.color.rgb.scale           = 1;
        st.combiner.color.alpha               = combine_of(GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_TEXTURE, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_COLOR1);
        st.combiner.color.alpha.c.complement  = 1;
        st.combiner.color.alpha.scale         = 2;
        check(gpu, "combiner operands", &st, NULL, 1);

        /* fog as the Voodoo has it: colour + (fog colour - colour) * (fog + 1) >> 8 */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        voodoo_units(&st);
        st.fog                = 1;
        st.fog_color          = 0x2080c0;
        st.combiner.fog.rgb   = combine_of(GFX3D_SOURCE_FOG_COLOR, GFX3D_SOURCE_COLOR, GFX3D_SOURCE_FOG, GFX3D_SOURCE_COLOR);
        st.combiner.fog.alpha = pass(GFX3D_SOURCE_COLOR);
        check(gpu, "combiner fog", &st, NULL, 1);

        /* every blend operation, with factors that differ */
        for (int op = GFX3D_BLEND_OP_SUBTRACT; op <= GFX3D_BLEND_OP_MAX; op++) {
            static const char *names[] = { "", "blend subtract", "blend reverse subtract", "blend min", "blend max" };

            reset_memory();
            target(&st, format);
            st.blend     = 1;
            st.blend_src = GFX3D_BLEND_ONE;
            st.blend_dst = GFX3D_BLEND_SRC_ALPHA;
            st.blend_op  = (gfx3d_blend_op_t) op;
            check(gpu, names[op], &st, NULL, 2);
        }

        /* a subtraction that wraps modulo 256, which the device's fixed-function blend cannot do, blended in the
           shader as software blends it, flat, as a colour a step off by interpolation could wrap; a destination
           widened with zero bits, which a copy of its own holds so, drawn by the device, within two steps as every
           blend fixed function draws */
        reset_memory();
        target(&st, format);
        st.gouraud    = 0;
        st.blend      = 1;
        st.blend_src  = GFX3D_BLEND_ONE;
        st.blend_dst  = GFX3D_BLEND_ONE;
        st.blend_op   = GFX3D_BLEND_OP_SUBTRACT;
        st.blend_wrap = 1;
        check_on_device(gpu, "blend wrap", &st, NULL, 0);

        /* each term weighed by shifts, as the ATI Rage Pro weighs its source alpha, in the shader and exactly */
        st.blend_wrap    = 0;
        st.blend_op      = GFX3D_BLEND_OP_ADD;
        st.blend_src     = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst     = GFX3D_BLEND_INV_SRC_ALPHA;
        st.blend_product = GFX3D_PRODUCT_SHIFT;
        check_on_device(gpu, "blend shifted", &st, NULL, 0);

        st.blend_product = GFX3D_PRODUCT_ROUND;

        /* the destination weighed by the source as it was before the fog, as Glide's GR_BLEND_PREFOG_COLOR, in the
           shader */
        st.fog       = 1;
        st.fog_color = 0x204060;
        st.blend_src = GFX3D_BLEND_ONE;
        st.blend_dst = GFX3D_BLEND_PREFOG_COLOR;
        check_on_device(gpu, "blend prefog colour", &st, NULL, 0);
        st.fog = 0;

        /* a stipple, each row its own pattern, a pixel drawn where the row's bit for its column is set, in the shader */
        st.blend   = 0;
        st.stipple = 1;
        for (int y = 0; y < 32; y++)
            st.stipple_pattern[y] = (0x9b5a3c71u * (uint32_t) (y + 1)) ^ (0x0f0f0f0fu << (y & 7));
        check_on_device(gpu, "stipple", &st, NULL, 0);
        st.stipple = 0;
        st.blend   = 1;

        /* a combine weighing by truncated products: the iterated colour by colour 0's alpha */
        st.blend                      = 0;
        st.combine                    = 1;
        st.combiner.product           = GFX3D_PRODUCT_TRUNCATE;
        st.combiner.color0            = 0x7f204060;
        st.combiner.color.rgb         = combine_of(GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_ZERO, GFX3D_SOURCE_COLOR0, GFX3D_SOURCE_ZERO);
        st.combiner.color.rgb.c.alpha = 1;
        st.combiner.color.alpha       = st.combiner.color.rgb;
        check_on_device(gpu, "combine truncated", &st, NULL, 0);
        memset(&st.combiner, 0, sizeof(st.combiner));
        st.combine          = 0;
        st.blend            = 1;
        st.gouraud          = 1;
        st.blend_wrap       = 0;
        st.blend_op         = GFX3D_BLEND_OP_ADD;
        st.dest_zero_extend = 1;
        check_on_device(gpu, "blend zero-extended destination", &st, NULL, 2);

        /* a stencil above a 24-bit depth and below one: draws that count where both tests pass and put the
           reference where the depth test fails, between draws that test the stencil through a mask, invert it
           where that fails and count down where both pass, through a write mask */
        for (int below = 0; below < 2; below++) {
            reset_memory();
            target(&st, format);
            depth_stencil(&st, below);
            st.stencil_test          = 1;
            st.stencil_func          = GFX3D_CMP_ALWAYS;
            st.stencil_ref           = 0x3c;
            st.stencil_mask          = 0xff;
            st.stencil_write_mask    = 0xff;
            st.stencil_depth_fail    = GFX3D_STENCIL_REPLACE;
            st.stencil_pass          = GFX3D_STENCIL_INCR_WRAP;
            other                    = st;
            other.stencil_func       = GFX3D_CMP_LESS;
            other.stencil_ref        = 0x80;
            other.stencil_mask       = 0xf0;
            other.stencil_write_mask = 0x7e;
            other.stencil_fail       = GFX3D_STENCIL_INVERT;
            other.stencil_depth_fail = GFX3D_STENCIL_KEEP;
            other.stencil_pass       = GFX3D_STENCIL_DECR_SAT;
            check_on_device(gpu, below ? "stencil below depth" : "stencil above depth", &st, &other, 1);
        }

        /* the depth alone, which keeps the stencil, between draws that test the stencil and zero it where they pass */
        reset_memory();
        target(&st, format);
        depth_stencil(&st, 1);
        other                    = st;
        other.stencil_test       = 1;
        other.stencil_func       = GFX3D_CMP_GREATER;
        other.stencil_ref        = 0x90;
        other.stencil_mask       = 0xff;
        other.stencil_write_mask = 0xff;
        other.stencil_pass       = GFX3D_STENCIL_ZERO;
        check_on_device(gpu, "stencil and depth alone", &st, &other, 1);

        /* alpha and intensity, opaque in every other draw */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_AI88, 5, 1, TEXELS);
        st.blend                = 1;
        st.blend_src            = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst            = GFX3D_BLEND_INV_SRC_ALPHA;
        other                   = st;
        other.texture[0].opaque = 1;
        check(gpu, "texture opaque alpha and intensity", &st, &other, 2);

        /* S3TC blocks: DXT1 and, in every other draw, DXT5 over the same bytes */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_DXT1, 5, 1, TEXELS);
        other                   = st;
        other.texture[0].format = GFX3D_FMT_DXT5;
        check(gpu, "texture blocks", &st, &other, 1);

        /* both keys, the second keying other texels in every other draw */
        reset_memory();
        target(&st, format);
        texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
        st.texture[0].mag_filter    = GFX3D_FILTER_LINEAR;
        st.texture[0].min_filter    = GFX3D_FILTER_LINEAR;
        st.texture[0].key[0].func   = GFX3D_CMP_EQUAL;
        st.texture[0].key[0].key    = 0x40;
        st.texture[0].key[0].mask   = 0xc0;
        st.texture[0].key[1].func   = GFX3D_CMP_EQUAL;
        st.texture[0].key[1].key    = 0x800000;
        st.texture[0].key[1].mask   = 0xc00000;
        other                       = st;
        other.texture[0].key[1].key = 0x400000;
        check(gpu, "texture keys", &st, &other, 1);
    }
    /* a depth from w as the ATI Radeon R100's W buffer stores it, in 16 bits and in 24 below the stencil byte, drawn
       by the device; after the loop above, so its draws' random vertices stay as they were */
    for (int wide = 0; wide < 2; wide++) {
        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        st.depth_test  = 1;
        st.depth_write = 1;
        st.depth_func  = GFX3D_CMP_LESS;
        if (wide)
            depth_stencil(&st, 0);
        st.depth_source = GFX3D_DEPTH_W_FLOAT;
        check_on_device(gpu, wide ? "depth from w as a 24-bit float" : "depth from w as a float", &st, NULL, 1);
    }

    /* texels decoded after a target upload of an odd number of pixels, which leaves the staged bytes short of the
       alignment a texel upload needs */
    reset_memory();
    target(&st, GFX3D_FMT_RGB565);
    st.clip_right  = WIDTH - 1;
    st.clip_bottom = HEIGHT - 1;
    texture(&st, GFX3D_FMT_RGB565, 5, 1, TEXELS);
    check(gpu, "texture after an odd target upload", &st, NULL, 1);

    /* the bits a target's format packs as 0, XRGB8888's top byte and XRGB1555's bit 15, which the device stores as
       software stores them: 0 where drawn */
    for (int f = 0; f < 2; f++) {
        const gfx3d_format_t format = f ? GFX3D_FMT_XRGB1555 : GFX3D_FMT_XRGB8888;
        const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);
        const uint32_t       unused = ~gfx3d_pack_color(format, 0xffffffff) & ((bytes == 4) ? 0xffffffff : 0xffff);
        int                  off    = 0;

        reset_memory();
        target(&st, format);
        check_on_device(gpu, "unused bits", &st, NULL, 1);
        for (uint32_t a = 0; a < (uint32_t) (WIDTH * HEIGHT) * bytes; a += bytes)
            off += ((load(gpu_vram + a, bytes) ^ load(cpu_vram + a, bytes)) & unused) != 0;
        if (off > OUTLIERS) {
            fprintf(stderr, "unused bits of format %d: %d pixels differ\n", format, off);
            failures++;
        }
    }

    /* targets of 10 bits a channel, which the backend draws in memory, their low bits as software stores them */
    for (int f = 0; f < 2; f++) {
        const gfx3d_transfers_t before = gfx3d_transfers(gpu);

        reset_memory();
        target(&st, f ? GFX3D_FMT_ARGB2101010 : GFX3D_FMT_XRGB8888_LOW2);
        st.blend     = 1;
        st.blend_src = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst = GFX3D_BLEND_INV_SRC_ALPHA;
        check(gpu, "10-bit target", &st, NULL, 0);
        if ((gfx3d_transfers(gpu).draws != before.draws) || memcmp(gpu_vram, cpu_vram, (size_t) WIDTH * HEIGHT * 4)) {
            fprintf(stderr, "10-bit target %d: drawn by the device, or not as in memory\n", f);
            failures++;
        }
    }

    /* a blend reading the destination with the dither taken back, which fixed function cannot do, blended in the
       shader as software blends it, by either matrix */
    for (int two = 0; two < 2; two++) {
        reset_memory();
        target(&st, GFX3D_FMT_RGB565);
        st.dither          = GFX3D_DITHER_TRUNCATED;
        st.dither_matrix   = two ? GFX3D_DITHER_2X2 : GFX3D_DITHER_4X4;
        st.blend           = 1;
        st.blend_src       = GFX3D_BLEND_SRC_ALPHA;
        st.blend_dst       = GFX3D_BLEND_INV_SRC_ALPHA;
        st.dither_subtract = 1;
        check_on_device(gpu, two ? "dither subtract 2x2" : "dither subtract", &st, NULL, 0);
    }
    test_wide_clip_shader_blend(gpu);
    test_truncated_blend(gpu);

    test_texels_without_identity(gpu);
    test_coverage(gpu);
    test_lines(gpu);
    test_stippled_lines(gpu);
    test_wide_clip(gpu);
    test_points(gpu);
    test_wide_lines(gpu);
    test_spans(gpu);
    test_color_op_and_texel_offset(gpu);
    test_far_texel_coordinates(gpu);
    test_guard(gpu);
    test_morton_synchronize_range(gpu);
    test_depth_above_a_byte(gpu);
    test_odd_upper_depth_kept(gpu);
    test_unrelated_range_keeps_batch(gpu);
    test_read_back_of_what_was_drawn(gpu);
    test_synchronize_begin(gpu, backend);
    test_drawing_over_a_read_back(gpu, backend);
    test_synchronize_try(gpu, backend);
    test_copy_on_the_device(gpu, backend);
    test_blit_lands_between_draws(gpu, backend);
    test_selected_copy_lands(gpu, backend);
    test_fill_other_memory(gpu);
    test_yuv_matrix(gpu);
    test_planar_yuv(gpu);
    test_interleaved_rows(gpu);
    gfx3d_renderer_close(gpu);
    test_refused_draws_land_in_memory(backend);
    test_paged_memory(backend);
    test_copy_on_paged_memory(backend);
    test_copy_to_a_position(backend);
    test_blend_constant(backend);
    test_depth_slope_bias(backend);
    test_depth_w_fixed(backend);
    test_key_color(backend);
    test_swizzled_buffers(backend);
    test_blend_signed(backend);
    test_target_channels(backend);
    test_rgba8888(backend);
    test_min_lod(backend);
    test_rc_mux_lsb(backend);
    test_smooth(backend);

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
