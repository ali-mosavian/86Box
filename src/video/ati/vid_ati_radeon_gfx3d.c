/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the pixel pipe and the render backend
 *          on gfx3d. The registers are translated into a gfx3d_state_t at
 *          each draw packet, and the setup engine's primitives
 *          (vid_ati_radeon_3d.c) draw through the lane the 2D engine
 *          draws through (vid_ati_radeon_2d.c).
 *
 *          Colour: RB3D_COLOROFFSET and RB3D_COLORPITCH (pixels [12:3],
 *          macro tiled [16], micro tiled [17]) in video memory, laid out
 *          as every block lays a colour surface (radeon_tile_buffer);
 *          COLOR_FORMAT 3 ARGB1555, 4 RGB565, 6 ARGB8888, 7 RGB332,
 *          8 Y8, 15 ARGB4444. RB3D_PLANEMASK masks the colour writes with
 *          RB3D_CNTL's PLANE_MASK. A buffer outside video memory or of
 *          another format draws nothing.
 *
 *          Depth: RB3D_DEPTHOFFSET and RB3D_DEPTHPITCH (pixels [12:3]) in
 *          rows: the RV100 keeps its depth linear without HyperZ, and
 *          its HyperZ tiling is not described anywhere (modelled linear
 *          whatever DEPTH_HYPERZ says). DEPTH_FORMAT 0 is 16 bits, 2 24
 *          bits under 8 of stencil, 4 32 bits. RB3D_CNTL's Z_ENABLE tests
 *          and ZSTENCILCNTL's Z_WRITE_ENABLE writes.
 *
 *          Textures: a TXOFFSET in MC_FB_LOCATION's window is read in
 *          place; one elsewhere, in the AGP aperture or behind the PCI
 *          GART, is copied in through the memory controller at each draw
 *          packet that samples it (vid_ati_stage.c), its whole chain.
 *
 *          The rasterizer draws inside RE_TOP_LEFT and RE_WIDTH_HEIGHT,
 *          its bottom-right corner inclusive, always (modelled), and
 *          inside each auxiliary scissor AUX_SCISSOR_CNTL enables
 *          (SCISSOR_ENABLE_n [28 + n]), or outside it when EXCLUSIVE_n
 *          [24 + n] is set, its corners inclusive (Catalyst sets
 *          SCISSOR_BR_0 to 17F01FFh for 512x384).
 *
 *          The blend stages: stage n runs with PP_CNTL's TEX_BLEND_n,
 *          A * B + C (ADD), A * B - C, A * B + C - 1/2, A * (1 - C) +
 *          B * C (BLEND) or the dot of A and B expanded (DOT3), each
 *          argument complemented by COMP_ARG, scaled by SCALE [1]. CURRENT
 *          is the stage before's output, the diffuse colour in stage 0;
 *          TFACTOR the stage's own. They become gfx3d register combiner
 *          stages writing SPARE0, the final stage passing it on;
 *          PP_CNTL's SPECULAR adds the specular colour after them, its
 *          FOG blends towards PP_FOG_COLOR by the specular or diffuse
 *          alpha. gfx3d has two stages and two textures: a third stage
 *          and texture unit 2 are not drawn, but under PP_CNTL's
 *          PLANAR_YUV [20] units 1 and 2 give unit 0 its U and V (the X
 *          server's planar video [2]), one gfx3d planar YUV texture.
 *
 *          RB3D_BLENDCNTL takes its factors as GL's (32 to 42) or as
 *          Direct3D's D3DBLEND values (1 to 13): Catalyst's Direct3D
 *          driver writes 01020000h (ONE, ZERO), 06050000h (SRCALPHA,
 *          INVSRCALPHA), 02020000h and 01090000h, its OpenGL driver
 *          27260000h, 21240000h and others (traces).
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h
 *              (PP_CNTL to RB3D_ZSTENCILCNTL and the texture units) and
 *              radeon_texstate.c (the blend stages' functions).
 *
 *          [2] xf86-video-ati 6.13.1, src/radeon_textured_videofuncs.c
 *              (the R100 textured video: the 4:2:2 formats, and the
 *              planar ones through three units under PLANAR_YUV).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon_3d.h"

/* The compare functions of the Z, stencil and alpha tests [1]. */
static const gfx3d_compare_t compares[8] = {
    GFX3D_CMP_NEVER, GFX3D_CMP_LESS, GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_EQUAL,
    GFX3D_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER, GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_ALWAYS
};

static const gfx3d_stencil_op_t stencil_ops[8] = {
    GFX3D_STENCIL_KEEP, GFX3D_STENCIL_ZERO, GFX3D_STENCIL_REPLACE, GFX3D_STENCIL_INCR_SAT,
    GFX3D_STENCIL_DECR_SAT, GFX3D_STENCIL_INVERT, GFX3D_STENCIL_INCR_WRAP, GFX3D_STENCIL_DECR_WRAP
};

static uint32_t
reg(const radeon_t *dev, uint32_t off)
{
    return ati_regs_stored(&dev->regs, off);
}

/* The gfx3d format of a colour buffer's COLOR_FORMAT; 0 for one it does
   not have. */
static int
color_format(unsigned f, gfx3d_format_t *out)
{
    switch (f) {
        case 3:
            *out = GFX3D_FMT_ARGB1555;
            return 1;
        case 4:
            *out = GFX3D_FMT_RGB565;
            return 1;
        case 6:
            *out = GFX3D_FMT_ARGB8888;
            return 1;
        case 7:
            *out = GFX3D_FMT_RGB332;
            return 1;
        case 8:
            *out = GFX3D_FMT_Y8;
            return 1;
        case 15:
            *out = GFX3D_FMT_ARGB4444;
            return 1;
        default:
            return 0;
    }
}

static unsigned
color_bytes(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_ARGB8888) ? 4 : (((f == GFX3D_FMT_RGB332) || (f == GFX3D_FMT_Y8)) ? 1 : 2);
}

static radeon_tiling_t
color_tiling(uint32_t pitch)
{
    if (pitch & COLOR_MACRO)
        return RADEON_TILE_MACRO;
    return (pitch & COLOR_MICRO) ? RADEON_TILE_MICRO : RADEON_TILE_LINEAR;
}

/* A blend factor in GL's encoding or in Direct3D's; both are the
   other's partner where Direct3D's BOTHSRCALPHA and BOTHINVSRCALPHA name
   the pair. */
static gfx3d_blend_t
blend_factor(unsigned f, int *both)
{
    static const gfx3d_blend_t gl[11] = {
        GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
        GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA,
        GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA, GFX3D_BLEND_SRC_ALPHA_SATURATE
    };
    static const gfx3d_blend_t d3d[11] = {
        GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
        GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA,
        GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA_SATURATE
    };

    *both = 0;
    if ((f >= 32) && (f <= 42))
        return gl[f - 32];
    if ((f >= 1) && (f <= 11))
        return d3d[f - 1];
    if ((f == 12) || (f == 13)) {
        *both = (int) f;
        return (f == 12) ? GFX3D_BLEND_SRC_ALPHA : GFX3D_BLEND_INV_SRC_ALPHA;
    }
    return GFX3D_BLEND_ZERO;
}

static void
blending(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t b = reg(dev, R3D_RB3D_BLENDCNTL);
    int            src_both;
    int            dst_both;

    st->blend     = !!(reg(dev, R3D_RB3D_CNTL) & RB3D_ALPHA_BLEND);
    st->blend_src = blend_factor((b >> 16) & 0x3f, &src_both);
    st->blend_dst = blend_factor((b >> 24) & 0x3f, &dst_both);
    if (src_both)
        st->blend_dst = (src_both == 12) ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_SRC_ALPHA;
    st->blend_op = (((b >> 12) & 3) >= 2) ? GFX3D_BLEND_OP_SUBTRACT : GFX3D_BLEND_OP_ADD;
}

/* The buffers, or 0 when the colour buffer is one the pipe cannot draw. */
static int
buffers(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t cntl   = reg(dev, R3D_RB3D_CNTL);
    const uint32_t cpitch = reg(dev, R3D_RB3D_COLORPITCH);
    const uint32_t zs     = reg(dev, R3D_RB3D_ZSTENCILCNTL);
    uint32_t       off;
    unsigned       zbytes;

    if (!color_format((cntl >> RB3D_FORMAT_SHIFT) & 0xf, &st->color_format)
        || !radeon_mc_vram(dev, reg(dev, R3D_RB3D_COLOROFFSET) & ~0xfu, &off))
        return 0;
    radeon_tile_buffer(&st->color_buffer, color_tiling(cpitch), off,
                       (cpitch & PITCH_PIXELS) * color_bytes(st->color_format));
    if (cntl & RB3D_PLANE_MASK)
        st->color_write_mask = reg(dev, R3D_RB3D_PLANEMASK);

    st->depth_test = !!(cntl & RB3D_Z);
    if (!st->depth_test && !(cntl & RB3D_STENCIL))
        return 1;
    switch (zs & ZS_FORMAT_MASK) {
        case 2:
            st->depth_bits    = 24;
            st->stencil_shift = 24;
            zbytes            = 4;
            break;
        case 4:
            st->depth_bits = 32;
            zbytes         = 4;
            break;
        default:
            st->depth_bits = 16;
            zbytes         = 2;
            break;
    }
    if (!radeon_mc_vram(dev, reg(dev, R3D_RB3D_DEPTHOFFSET) & ~0xfu, &off)) {
        st->depth_test = 0;
        return 1;
    }
    radeon_tile_buffer(&st->depth_buffer, RADEON_TILE_LINEAR, off,
                       (reg(dev, R3D_RB3D_DEPTHPITCH) & PITCH_PIXELS) * zbytes);
    st->depth_func  = compares[(zs >> ZS_Z_TEST_SHIFT) & 7];
    st->depth_write = st->depth_test && (zs & ZS_Z_WRITE);
    if ((cntl & RB3D_STENCIL) && (st->depth_bits == 24)) {
        const uint32_t ref = reg(dev, R3D_RB3D_STENCILREFMASK);

        st->stencil_test       = 1;
        st->stencil_func       = compares[(zs >> ZS_STENCIL_TEST_SHIFT) & 7];
        st->stencil_fail       = stencil_ops[(zs >> ZS_STENCIL_FAIL_SHIFT) & 7];
        st->stencil_pass       = stencil_ops[(zs >> ZS_STENCIL_ZPASS_SHIFT) & 7];
        st->stencil_depth_fail = stencil_ops[(zs >> ZS_STENCIL_ZFAIL_SHIFT) & 7];
        st->stencil_ref        = (uint8_t) ref;
        st->stencil_mask       = (uint8_t) (ref >> 16);
        st->stencil_write_mask = (uint8_t) (ref >> 24);
    }
    return 1;
}

/* An inclusive corner pair, y [26:16] and x [10:0]. */
static void
corner(uint32_t v, int *x, int *y)
{
    *x = (int) (v & 0x7ff);
    *y = (int) ((v >> 16) & 0x7ff);
}

static void
clipping(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t aux = reg(dev, R3D_AUX_SCISSOR_CNTL);

    corner(reg(dev, R3D_RE_TOP_LEFT), &st->clip_left, &st->clip_top);
    corner(reg(dev, R3D_RE_WIDTH_HEIGHT), &st->clip_right, &st->clip_bottom);
    st->clip_right++;
    st->clip_bottom++;
    for (unsigned n = 0; n < R3D_SCISSORS; n++) {
        gfx3d_clip_rect_t *r;

        if (!(aux & (0x10000000u << n)))
            continue;
        r = &st->clip_rect[st->clip_rects++];
        corner(reg(dev, R3D_SCISSOR_TL(n)), &r->left, &r->top);
        corner(reg(dev, R3D_SCISSOR_BR(n)), &r->right, &r->bottom);
        r->right++;
        r->bottom++;
        r->exclude = !!(aux & (0x01000000u << n));
    }
}

/* The gfx3d format of TXFORMAT's format; 0 for one it does not have. A
   format without ALPHA_IN_MAP reads opaque; I8 without it is luminance
   [1]. VYUY422 is bytes Y0 U Y1 V, YVYU422 U Y0 V Y1, their names the
   dword's bytes from the top: the X server draws YUY2 with the first
   and UYVY with the second [2]. */
static int
texel_format(unsigned f, int alpha, gfx3d_format_t *out)
{
    static const struct {
        int8_t  ok;
        uint8_t fmt;
    } formats[16] = {
        { 1, GFX3D_FMT_I8       },
        { 1, GFX3D_FMT_AI88     },
        { 1, GFX3D_FMT_RGB332   },
        { 1, GFX3D_FMT_ARGB1555 },
        { 1, GFX3D_FMT_RGB565   },
        { 1, GFX3D_FMT_ARGB4444 },
        { 1, GFX3D_FMT_ARGB8888 },
        { 0, 0                  },
        { 1, GFX3D_FMT_Y8       },
        { 0, 0                  },
        { 1, GFX3D_FMT_YUYV     },
        { 1, GFX3D_FMT_UYVY     },
        { 1, GFX3D_FMT_DXT1     },
        { 0, 0                  },
        { 1, GFX3D_FMT_DXT3     },
        { 1, GFX3D_FMT_DXT5     },
    };

    if ((f >= 16) || !formats[f].ok)
        return 0;
    *out = ((f == 0) && !alpha) ? GFX3D_FMT_Y8 : (gfx3d_format_t) formats[f].fmt;
    return 1;
}

static gfx3d_wrap_t
wrap(unsigned clamp)
{
    /* wrap, mirror, clamp to the last texel, mirror once, clamp to the
       border, mirror once to it, GL's clamp, mirror once to it: the
       mirror-once modes and GL's clamp as their nearest kin (modelled) */
    static const gfx3d_wrap_t modes[8] = { GFX3D_WRAP_REPEAT, GFX3D_WRAP_MIRROR, GFX3D_WRAP_CLAMP, GFX3D_WRAP_CLAMP,
                                           GFX3D_WRAP_BORDER, GFX3D_WRAP_BORDER, GFX3D_WRAP_CLAMP, GFX3D_WRAP_CLAMP };

    return modes[clamp & 7];
}

/* TXFILTER's LOD_BIAS: a signed byte, -1 at -128 and 4 at 127 [1]. */
static float
lod_bias(uint32_t filter)
{
    const int8_t b = (int8_t) (filter >> 8);

    return (b < 0) ? ((float) b * 2.0f / 255.0f) : ((float) b * 8.0f / 255.0f);
}

/* The places of a texture's texels in its levels, as gfx3d's texel
   orders give them: element (x, y) of level l, a texel or a 4x4 block,
   at u[x] ^ v[y] elements from the level's offset. A tiled level's byte
   address is a sum of a column's part and a row's, and the levels'
   power-of-two pitches keep their bits apart, so the sum is the XOR. A
   level spans its tiles' places, padding included (16-byte micro tile
   rows, rows to the tile's height), up to the next level. One
   set a shape (format, size, tiling), built at its first use and kept
   unchanged until the card closes, so a draw still pending reads it. */
struct radeon_orders {
    struct radeon_orders *next;
    uint32_t              shape;
    gfx3d_texel_order_t   level[GFX3D_MAX_LEVELS];
    uint32_t              entries[];
};

/* The elements across 2^log2 texels at level l: blocks of 4 with block. */
static unsigned
elements(unsigned log2, unsigned l, int block)
{
    const unsigned n = 1u << ((log2 > l) ? (log2 - l) : 0);

    return block ? ((n + 3) >> 2) : n;
}

static const gfx3d_texel_order_t *
orders(radeon_t *dev, unsigned f, unsigned lw, unsigned lh, uint32_t tiling)
{
    const uint32_t        shape  = f | (lw << 5) | (lh << 9) | (tiling << 13);
    const unsigned        levels = MAX(lw, lh) + 1;
    int                   block;
    const unsigned        bytes = radeon_3d_texel_bytes(f, &block);
    struct radeon_orders *o;
    uint32_t             *e;
    size_t                n = 0;

    for (o = dev->r3d.orders; o; o = o->next)
        if (o->shape == shape)
            return o->level;
    for (unsigned l = 0; l < levels; l++)
        n += elements(lw, l, block) + elements(lh, l, block);
    o = calloc(1, sizeof(*o) + n * sizeof(uint32_t));
    if (!o)
        return NULL;
    o->shape = shape;
    e        = o->entries;
    for (unsigned l = 0; l < levels; l++) {
        const radeon_level_t lv   = radeon_3d_level(f, lw, lh, tiling, l);
        const unsigned       cols = elements(lw, l, block);
        const unsigned       rows = elements(lh, l, block);
        gfx3d_buffer_t       b;

        radeon_tile_buffer(&b, lv.tiling, 0, lv.pitch);
        for (unsigned x = 0; x < cols; x++)
            e[x] = gfx3d_address_rows(&b, (int) x, 0, bytes) / bytes;
        for (unsigned y = 0; y < rows; y++)
            e[cols + y] = gfx3d_address_rows(&b, 0, (int) y, bytes) / bytes;
        o->level[l].u      = e;
        o->level[l].v      = e + cols;
        o->level[l].places = (radeon_3d_level(f, lw, lh, tiling, l + 1).offset - lv.offset) / bytes;
        e += cols + rows;
    }
    o->next         = dev->r3d.orders;
    dev->r3d.orders = o;
    return o->level;
}

void
radeon_gfx3d_close(radeon_t *dev)
{
    while (dev->r3d.orders) {
        struct radeon_orders *o = dev->r3d.orders;

        dev->r3d.orders = o->next;
        free(o);
    }
    ati_stage_close(&dev->r3d.stage);
}

/* Where the size bytes of a texture at engine address addr lie for gfx3d
   texture slot: at *base in video memory when MC_FB_LOCATION's window
   holds it, else copied in through the memory controller (the AGP
   aperture, the PCI GART) as t's memory, from *base 0. 0 without
   memory. */
static int
texels(radeon_t *dev, uint32_t addr, uint32_t size, unsigned slot, gfx3d_texture_t *t, uint32_t *base)
{
    uint8_t *bytes;

    if (radeon_mc_vram(dev, addr, base))
        return 1;
    if (!(bytes = ati_stage_fetch(&dev->r3d.stage, &dev->lane, size)))
        return 0;
    radeon_mc_read(dev, addr, bytes, size);
    t->memory = ati_stage_keep(&dev->r3d.stage, &dev->lane, slot, size, &t->memory_id);
    *base     = 0;
    return 1;
}

/* The smallest power of two at least n, as its log2. */
static unsigned
log2_at_least(uint32_t n)
{
    unsigned l = 0;

    while ((1u << l) < n)
        l++;
    return l;
}

/* A unit's base level as rows: at addr, pitch bytes apart, w by h
   texels. NON_POWER2 [7]: PP_TEX_SIZE's (width - 1) [10:0] by (height -
   1) [26:16], in rows PP_TEX_PITCH + 32 bytes apart [1], whatever
   TXOFFSET's tiling says; else TXFORMAT's powers of two in rows. */
typedef struct unit_rows_t {
    uint32_t addr;
    uint32_t pitch;
    uint32_t w;
    uint32_t h;
} unit_rows_t;

static void
unit_rows(const radeon_t *dev, unsigned u, unit_rows_t *r)
{
    const uint32_t format = reg(dev, R3D_PP_TXFORMAT(u));
    const uint32_t size   = reg(dev, R3D_PP_TEX_SIZE(u));
    const unsigned lw     = (format >> 8) & 0xf;
    const unsigned lh     = (format >> 12) & 0xf;

    r->addr = reg(dev, R3D_PP_TXOFFSET(u)) & ~0x1fu;
    if (format & 0x80) {
        r->w     = (size & 0x7ff) + 1;
        r->h     = ((size >> 16) & 0x7ff) + 1;
        r->pitch = reg(dev, R3D_PP_TEX_PITCH(u)) + 32;
    } else {
        r->w     = 1u << lw;
        r->h     = 1u << lh;
        r->pitch = radeon_3d_level(format & 0x1f, lw, lh, 0, 0).pitch;
    }
}

/* One level of w by h texels as gfx3d's map of the next powers of two
   clamped to it, the coordinates scaled into it (to_gfx3d). */
static void
one_level(gfx3d_texture_t *t, uint32_t w, uint32_t h)
{
    t->clamp_width  = w;
    t->clamp_height = h;
    t->log2_width   = log2_at_least(w);
    t->log2_height  = log2_at_least(h);
    t->levels       = 1;
    t->mip_filter   = GFX3D_MIP_NONE;
}

/* A texture of no power-of-two size, NON_POWER2 [7]: one level of
   unit_rows's. A DXT one is not drawn (modelled); a wrap but the clamps
   wraps at the map's edge (not modelled: the X server's textured video
   clamps). */
static int
npot_texture(radeon_t *dev, unsigned u, unsigned slot, unsigned bytes, gfx3d_texture_t *t)
{
    unit_rows_t r;
    uint32_t    base;

    unit_rows(dev, u, &r);
    one_level(t, r.w, r.h);
    if (r.pitch % bytes)
        return 0;
    if (!texels(dev, r.addr, (r.h - 1) * r.pitch + r.w * bytes, slot, t, &base))
        return 0;
    t->level_offset[0] = base;
    t->level_pitch[0]  = r.pitch / bytes;
    return 1;
}

/* PP_CNTL's PLANAR_YUV [20] with units 0 to 2 enabled: units 1 and 2
   give unit 0 its U and V [2], and only unit 0 is sampled. */
static int
planar(const radeon_t *dev)
{
    const uint32_t pp    = reg(dev, R3D_PP_CNTL);
    const uint32_t units = PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_TEX_ENABLE(2);

    return (pp & PP_PLANAR_YUV) && ((pp & units) == units);
}

/* Unit 0 under PLANAR_YUV: its Y8 texels with the U and V of units 1 and
   2, each Y8 of its own size and pitch, as one gfx3d planar texture, its
   three planes read as one span. U and V at half unit 0's size, rounded
   up, as the X server draws YV12 and I420 [2], are gfx3d's YUV420, at a
   quarter its YUV410; others are not drawn. U and V are filtered at Y's
   texels, not at their own (not modelled). */
static int
planar_texture(radeon_t *dev, unsigned slot, gfx3d_texture_t *t)
{
    unit_rows_t p[3];
    unsigned    shift = 0;
    uint32_t    lo    = UINT32_MAX;
    uint32_t    hi    = 0;
    uint32_t    base;

    for (unsigned u = 0; u < 3; u++) {
        if ((reg(dev, R3D_PP_TXFORMAT(u)) & 0x1f) != 8) /* Y8 */
            return 0;
        unit_rows(dev, u, &p[u]);
        lo = MIN(lo, p[u].addr);
        hi = MAX(hi, p[u].addr + (p[u].h - 1) * p[u].pitch + p[u].w);
    }
    for (unsigned s = 2; s > 0; s--)
        if ((p[1].w == p[2].w) && (p[1].h == p[2].h) && (p[1].w == ((p[0].w + (1u << s) - 1) >> s))
            && (p[1].h == ((p[0].h + (1u << s) - 1) >> s)))
            shift = s;
    if (!shift)
        return 0;
    t->format = (shift == 1) ? GFX3D_FMT_YUV420 : GFX3D_FMT_YUV410;
    one_level(t, p[0].w, p[0].h);
    if (!texels(dev, lo, hi - lo, slot, t, &base))
        return 0;
    t->level_offset[0] = base + (p[0].addr - lo);
    t->level_pitch[0]  = p[0].pitch;
    for (unsigned k = 0; k < 2; k++) {
        t->chroma_offset[k] = base + (p[1 + k].addr - lo);
        t->chroma_pitch[k]  = p[1 + k].pitch;
    }
    return 1;
}

/* Texture unit u as gfx3d texture slot t; 0 when it cannot be sampled. A
   texture with a tiled level is read through its shape's orders, which
   place an S3TC level's blocks as the tiles do. */
static int
texture(radeon_t *dev, unsigned u, unsigned slot, gfx3d_texture_t *t)
{
    const uint32_t filter = reg(dev, R3D_PP_TXFILTER(u));
    const uint32_t format = reg(dev, R3D_PP_TXFORMAT(u));
    const uint32_t offset = reg(dev, R3D_PP_TXOFFSET(u));
    const uint32_t tiling = (offset >> 2) & 7;
    const unsigned f      = format & 0x1f;
    const unsigned lw     = (format >> 8) & 0xf;
    const unsigned lh     = (format >> 12) & 0xf;
    const unsigned min    = (filter >> 1) & 0xf;
    int            block;
    const unsigned bytes = radeon_3d_texel_bytes(f, &block);
    uint32_t       base;
    int            tiled = 0;

    gfx3d_texture_reset(t);
    if (!texel_format(f, !!(format & 0x40), &t->format))
        return 0;
    t->log2_width  = lw;
    t->log2_height = lh;
    t->levels      = MIN(((filter >> 16) & 0xf), MAX(lw, lh)) + 1;
    t->opaque      = !(format & 0x40) && (f != 0);
    /* a 4:2:2 texel takes its own pair's chroma, as ATI's Rage 128 and
       Mach64 texels do (modelled); it converts by BT.601 whatever
       TXFILTER's YUV_TO_RGB [20] and YUV_TEMPERATURE [21] say, every
       driver traced setting YUV_TO_RGB with it (not modelled) */
    t->pair_chroma = (t->format == GFX3D_FMT_YUYV) || (t->format == GFX3D_FMT_UYVY);
    t->mag_filter  = (filter & 1) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    /* MIN_FILTER: <texel>, or <mip>_MIP_<texel> from 2, the anisotropic
       ones from 8 as their plain kin (modelled) */
    t->min_filter = ((min == 1) || (min == 3) || (min == 7) || (min == 9) || (min == 11)) ? GFX3D_FILTER_LINEAR
                                                                                          : GFX3D_FILTER_NEAREST;
    t->mip_filter = ((min == 6) || (min == 7) || (min == 11)) ? GFX3D_MIP_LINEAR
                                                              : (((min >= 2) && (min != 8) && (min != 9)) ? GFX3D_MIP_NEAREST : GFX3D_MIP_NONE);
    if (t->mip_filter == GFX3D_MIP_NONE)
        t->levels = 1;
    t->lod_bias     = lod_bias(filter);
    t->wrap_s       = wrap(filter >> 23);
    t->wrap_t       = wrap(filter >> 27);
    t->border_color = reg(dev, R3D_PP_BORDER_COLOR(u));
    if (planar(dev))
        return planar_texture(dev, slot, t);
    if (format & 0x80)
        return !block && npot_texture(dev, u, slot, bytes, t);
    if (!texels(dev, offset & ~0x1fu, radeon_3d_level(f, lw, lh, tiling << 2, t->levels).offset, slot, t, &base))
        return 0;
    for (unsigned l = 0; l < t->levels; l++) {
        const radeon_level_t lv = radeon_3d_level(f, lw, lh, tiling << 2, l);

        t->level_offset[l] = base + lv.offset;
        t->level_pitch[l]  = block ? (lv.pitch / bytes * 4) : (lv.pitch / bytes);
        tiled |= lv.tiling != RADEON_TILE_LINEAR;
    }
    if (tiled)
        t->order = orders(dev, f, lw, lh, tiling << 2);
    return !tiled || t->order;
}

/* The inputs a stage's arithmetic needs besides its arguments. */
static const gfx3d_rc_input_t rc_one       = { GFX3D_RC_ZERO, 0, GFX3D_RC_UNSIGNED_INVERT }; /* 1 */
static const gfx3d_rc_input_t rc_minus_one = { GFX3D_RC_ZERO, 0, GFX3D_RC_EXPAND_NORMAL };   /* -1 */

/* An argument complemented the other way: 1 - x for x, x for 1 - x. */
static gfx3d_rc_input_t
complement(gfx3d_rc_input_t in)
{
    in.mapping = (in.mapping == GFX3D_RC_UNSIGNED_INVERT) ? GFX3D_RC_UNSIGNED_IDENTITY : GFX3D_RC_UNSIGNED_INVERT;
    return in;
}

/* An argument expanded to -1 to 1, as DOT3 reads it. */
static gfx3d_rc_input_t
expanded(gfx3d_rc_input_t in)
{
    in.mapping = (in.mapping == GFX3D_RC_UNSIGNED_INVERT) ? GFX3D_RC_EXPAND_NEGATE : GFX3D_RC_EXPAND_NORMAL;
    return in;
}

/* A blend stage's argument as a register combiner input, complemented
   with COMP_ARG. Colour arguments: 0 zero, then a colour and an alpha
   each of current, diffuse, specular, TFACTOR, T0 to T3 from 2; alpha
   arguments: 0 zero, 1 current, 2 diffuse, 3 specular, 4 TFACTOR, 5 to
   8 T0 to T3 [1]. CURRENT is the diffuse colour in the first stage that
   runs, SPARE0 after it; TFACTOR the stage's constant; texture unit u
   the gfx3d texture slot[u], none for -1. */
static gfx3d_rc_input_t
argument(unsigned code, int alpha_half, unsigned stage, const int8_t *slot, int comp)
{
    gfx3d_rc_input_t in  = { GFX3D_RC_ZERO, 1, comp ? GFX3D_RC_UNSIGNED_INVERT : GFX3D_RC_UNSIGNED_IDENTITY };
    const unsigned   src = alpha_half ? code : (code >> 1);

    if (!alpha_half)
        in.alpha = code & 1;
    switch (src) {
        case 1:
            in.reg = stage ? GFX3D_RC_SPARE0 : GFX3D_RC_PRIMARY;
            break;
        case 2:
            in.reg = GFX3D_RC_PRIMARY;
            break;
        case 3:
            in.reg = GFX3D_RC_SECONDARY;
            break;
        case 4:
            in.reg = stage ? GFX3D_RC_CONSTANT1 : GFX3D_RC_CONSTANT0;
            break;
        case 5:
        case 6:
        case 7:
        case 8:
            if ((src - 5 < R3D_UNITS) && (slot[src - 5] >= 0))
                in.reg = slot[src - 5] ? GFX3D_RC_TEXTURE1 : GFX3D_RC_TEXTURE0;
            break;
        default:
            break;
    }
    return in;
}

/* A stage's colour half (TXCBLEND) or alpha half (TXABLEND) [1]: A * B
   + C (ADD), A * B - C (SUBTRACT), A * B + C - 1/2 (ADDSIGNED), A * (1
   - C) + B * C (BLEND), or the dot product of A and B each expanded to
   -1 to 1 (DOT3, a product alone in the alpha half), scaled by SCALE
   [22:21]. */
static void
stage_half(uint32_t v, int alpha_half, unsigned stage, const int8_t *slot, gfx3d_rc_half_t *h)
{
    const unsigned         width = alpha_half ? 4 : 5;
    const unsigned         mask  = (1u << width) - 1;
    const gfx3d_rc_input_t a     = argument(v & mask, alpha_half, stage, slot, !!(v & (1u << 15)));
    const gfx3d_rc_input_t b     = argument((v >> width) & mask, alpha_half, stage, slot, !!(v & (1u << 16)));
    const gfx3d_rc_input_t c     = argument((v >> (2 * width)) & mask, alpha_half, stage, slot, !!(v & (1u << 17)));

    memset(h, 0, sizeof(*h));
    h->a       = a;
    h->b       = b;
    h->c       = c;
    h->d       = rc_one;
    h->sum_out = GFX3D_RC_SPARE0;
    h->scale   = (uint8_t) MIN((v >> 21) & 3, GFX3D_RC_SCALE_FOUR);
    switch ((v >> 18) & 7) {
        case 1: /* SUBTRACT */
            h->d = rc_minus_one;
            break;
        case 2: /* ADDSIGNED */
            h->bias = 1;
            break;
        case 3: /* BLEND */
            h->b = complement(c);
            h->c = b;
            h->d = c;
            break;
        case 4: /* DOT3 */
            h->a      = expanded(a);
            h->b      = expanded(b);
            h->ab_dot = !alpha_half;
            break;
        default: /* ADD */
            break;
    }
}

/* Whether unit u divides its coordinates by its own W per pixel:
   TXFORMAT's PERSPECTIVE_ENABLE. */
static int
divides(const radeon_t *dev, unsigned u)
{
    return !!(reg(dev, R3D_PP_TXFORMAT(u)) & TXFORMAT_PERSPECTIVE);
}

/* The textures the enabled units read, in gfx3d's slots from 0: slot[u]
   unit u's, -1 for none, as for units 1 and 2 under PLANAR_YUV;
   perspective if one of them divides. A unit past gfx3d's slots is not
   drawn. */
static void
texturing(radeon_t *dev, gfx3d_state_t *st, int8_t *slot)
{
    const uint32_t pp = reg(dev, R3D_PP_CNTL);

    for (unsigned u = 0; u < R3D_UNITS; u++) {
        slot[u] = -1;
        if (!(pp & PP_TEX_ENABLE(u)) || (u && planar(dev)) || (st->textures >= GFX3D_MAX_TEXTURES))
            continue;
        if (texture(dev, u, st->textures, &st->texture[st->textures])) {
            slot[u] = (int8_t) st->textures++;
            st->perspective |= divides(dev, u);
        } else
            gfx3d_texture_reset(&st->texture[st->textures]);
    }
}

/* The blend stages PP_CNTL enables, as general stages from 0, each
   writing SPARE0 with its TFACTOR as its constant; the final stage
   passes the last one's out, or the diffuse colour without one. A stage
   past gfx3d's is not drawn. */
static void
combining(const radeon_t *dev, gfx3d_state_t *st, const int8_t *slot)
{
    const uint32_t             pp  = reg(dev, R3D_PP_CNTL);
    gfx3d_register_combiner_t *rc  = &st->register_combiner;
    gfx3d_rc_input_t           out = { GFX3D_RC_PRIMARY, 0, GFX3D_RC_UNSIGNED_IDENTITY };

    st->register_combine = 1;
    rc->precision        = GFX3D_RC_UNSIGNED;
    for (unsigned s = 0; (s < R3D_UNITS) && (rc->stages < GFX3D_RC_STAGES); s++) {
        if (!(pp & PP_BLEND_ENABLE(s)))
            continue;
        rc->constant[rc->stages] = reg(dev, R3D_PP_TFACTOR(s));
        stage_half(reg(dev, R3D_PP_TXCBLEND(s)), 0, rc->stages, slot, &rc->stage[rc->stages].rgb);
        stage_half(reg(dev, R3D_PP_TXABLEND(s)), 1, rc->stages, slot, &rc->stage[rc->stages].alpha);
        rc->stages++;
        out.reg = GFX3D_RC_SPARE0;
    }
    rc->final.a       = rc_one;
    rc->final.b       = out;
    rc->final.g       = out;
    rc->final.g.alpha = 1;
    st->specular      = !!(pp & PP_SPECULAR);
}

int
radeon_gfx3d_begin(radeon_t *dev)
{
    gfx3d_state_t *st   = &dev->r3d.state;
    const uint32_t pp   = reg(dev, R3D_PP_CNTL);
    const uint32_t cntl = reg(dev, R3D_RB3D_CNTL);
    const uint32_t misc = reg(dev, R3D_PP_MISC);

    gfx3d_state_reset(st);
    if (!buffers(dev, st))
        return 0;
    clipping(dev, st);
    blending(dev, st);
    texturing(dev, st, dev->r3d.slot);
    combining(dev, st, dev->r3d.slot);
    st->dither            = (cntl & RB3D_DITHER) ? GFX3D_DITHER_TRUNCATED : GFX3D_DITHER_NONE;
    st->round             = !!(cntl & RB3D_ROUND);
    st->alpha_test        = !!(pp & PP_ALPHA_TEST);
    st->alpha_func        = compares[(misc >> 8) & 7];
    st->alpha_ref         = (uint8_t) misc;
    st->fog               = !!(pp & PP_FOG);
    st->fog_color         = reg(dev, R3D_PP_FOG_COLOR) & 0xffffff;
    dev->r3d.pixel_center = (reg(dev, R3D_SE_CNTL) & SE_PIX_CENTER_OGL) ? 0.5f : 0.0f;
    return 1;
}

/* The fog a vertex carries, 0 to 1, by PP_FOG_COLOR's source: 2 the
   diffuse alpha, 3 the specular alpha, an FPFOG field in place of either
   (modelled); the depth (0) is not modelled. */
static float
fog_of(const radeon_t *dev, const radeon_vertex_t *v)
{
    const unsigned src = (reg(dev, R3D_PP_FOG_COLOR) >> 25) & 3;

    if (v->fog >= 0.0f)
        return v->fog;
    if (src == 2)
        return v->color[3] / 255.0f;
    if (src == 3)
        return v->spec[3] / 255.0f;
    return 1.0f;
}

/* The coordinate set a texture unit reads: TXFORMAT's ST_ROUTE [25:24]. */
static unsigned
route(const radeon_t *dev, unsigned u)
{
    return (reg(dev, R3D_PP_TXFORMAT(u)) >> 24) & 3;
}

static void
to_gfx3d(const radeon_t *dev, const radeon_vertex_t *v, gfx3d_vertex_t *g)
{
    const uint32_t coord = reg(dev, R3D_SE_COORD_FMT);

    memset(g, 0, sizeof(*g));
    g->x        = v->x;
    g->y        = v->y;
    g->attr.z   = v->z;
    g->attr.r   = v->color[0];
    g->attr.g   = v->color[1];
    g->attr.b   = v->color[2];
    g->attr.a   = v->color[3];
    g->attr.sr  = v->spec[0];
    g->attr.sg  = v->spec[1];
    g->attr.sb  = v->spec[2];
    g->attr.fog = fog_of(dev, v);
    g->attr.w   = v->rhw;
    /* The setup engine's S, T and Q times 1/W, which a unit that divides
       takes per pixel as S/Q at its W, Q/W, and gfx3d as the projected
       coordinate and its w; one that does not reads them as they are. */
    for (unsigned u = 0; u < R3D_UNITS; u++) {
        const int      t   = dev->r3d.slot[u];
        const unsigned set = route(dev, u);
        const float   *st  = v->st[set];
        float          ss  = 1.0f;
        float          ts  = 1.0f;
        float          q;
        const gfx3d_texture_t *tex;

        if (t < 0)
            continue;
        tex = &dev->r3d.state.texture[t];
        q = (divides(dev, u) && (st[2] != 0.0f)) ? st[2] : 1.0f;
        /* coordinates 0 to 1 span the texture's texels, those in texels
           (ST_NONPARAMETRIC) a texel each; gfx3d's span its map, of the
           next powers of two for a NON_POWER2 texture */
        if (coord & (1u << (SE_ST_NONPARAM_SHIFT + set))) {
            ss = 1.0f / (float) (1u << tex->log2_width);
            ts = 1.0f / (float) (1u << tex->log2_height);
        } else if (tex->clamp_width) {
            ss = (float) tex->clamp_width / (float) (1u << tex->log2_width);
            ts = (float) tex->clamp_height / (float) (1u << tex->log2_height);
        }
        g->attr.tex[t].s = st[0] / q * ss;
        g->attr.tex[t].t = st[1] / q * ts;
        g->attr.tex[t].w = q;
    }
}

gfx3d_coverage_t
radeon_gfx3d_triangle(radeon_t *dev, const radeon_vertex_t *v0, const radeon_vertex_t *v1, const radeon_vertex_t *v2)
{
    gfx3d_vertex_t   v[3];
    gfx3d_coverage_t c;

    to_gfx3d(dev, v0, &v[0]);
    to_gfx3d(dev, v1, &v[1]);
    to_gfx3d(dev, v2, &v[2]);
    gfx3d_guard_take(dev->lane.guard);
    c = gfx3d_draw(dev->lane.renderer, &dev->r3d.state, &v[0], &v[1], &v[2], dev->r3d.pixel_center);
    gfx3d_guard_drew_triangle(dev->lane.guard, &dev->r3d.state, &v[0], &v[1], &v[2]);
    gfx3d_guard_give(dev->lane.guard);
    return c;
}

/* A line's width: SE_LINE_WIDTH, U6.4 pixels, with WIDELINE_ENABLE. */
gfx3d_coverage_t
radeon_gfx3d_line(radeon_t *dev, const radeon_vertex_t *v0, const radeon_vertex_t *v1)
{
    const float      width = (float) (reg(dev, R3D_SE_LINE_WIDTH) & 0x3ff) / 16.0f;
    gfx3d_vertex_t   v[2];
    gfx3d_coverage_t c;

    to_gfx3d(dev, v0, &v[0]);
    to_gfx3d(dev, v1, &v[1]);
    gfx3d_guard_take(dev->lane.guard);
    if ((reg(dev, R3D_SE_CNTL) & SE_WIDELINE) && (width > 1.0f))
        c = gfx3d_wide_line(dev->lane.renderer, &dev->r3d.state, &v[0], &v[1], width, dev->r3d.pixel_center);
    else
        c = gfx3d_line(dev->lane.renderer, &dev->r3d.state, &v[0], &v[1], 0, dev->r3d.pixel_center);
    gfx3d_guard_drew(dev->lane.guard, &dev->r3d.state, (int) floorf(fminf(v[0].y, v[1].y)) - (int) width,
                     (int) ceilf(fmaxf(v[0].y, v[1].y)) + (int) width + 1);
    gfx3d_guard_give(dev->lane.guard);
    return c;
}

gfx3d_coverage_t
radeon_gfx3d_point(radeon_t *dev, const radeon_vertex_t *p)
{
    gfx3d_vertex_t   v;
    gfx3d_coverage_t c;

    to_gfx3d(dev, p, &v);
    gfx3d_guard_take(dev->lane.guard);
    c = gfx3d_point(dev->lane.renderer, &dev->r3d.state, &v, 1.0f, dev->r3d.pixel_center);
    gfx3d_guard_drew(dev->lane.guard, &dev->r3d.state, (int) floorf(v.y) - 1, (int) ceilf(v.y) + 1);
    gfx3d_guard_give(dev->lane.guard);
    return c;
}

/* Inside the rasterizer's window only: nothing draws outside it, and the
   memory past a buffer the Z-mask's last tiles reach may hold other
   data, which the chip's Z-mask leaves alone. */
gfx3d_coverage_t
radeon_gfx3d_clear_depth(radeon_t *dev, int left, int top, int right, int bottom)
{
    const uint32_t zs = reg(dev, R3D_RB3D_ZSTENCILCNTL) & ZS_FORMAT_MASK;
    gfx3d_fill_t   fill;
    uint32_t       off;
    int            r, b;

    memset(&fill, 0, sizeof(fill));
    corner(reg(dev, R3D_RE_TOP_LEFT), &fill.left, &fill.top);
    corner(reg(dev, R3D_RE_WIDTH_HEIGHT), &r, &b);
    fill.left   = MAX(fill.left, left);
    fill.top    = MAX(fill.top, top);
    fill.right  = MIN(r + 1, right);
    fill.bottom = MIN(b + 1, bottom);
    if ((fill.left >= fill.right) || (fill.top >= fill.bottom)
        || !radeon_mc_vram(dev, reg(dev, R3D_RB3D_DEPTHOFFSET) & ~0xfu, &off))
        return (gfx3d_coverage_t) { 0, 0 };
    fill.bytes = (zs == 0) ? 2 : 4;
    fill.value = reg(dev, R3D_RB3D_DEPTHCLEARVALUE) & ((zs == 0) ? 0xffff : 0xffffffff);
    radeon_tile_buffer(&fill.buffer, RADEON_TILE_LINEAR, off, (reg(dev, R3D_RB3D_DEPTHPITCH) & PITCH_PIXELS) * fill.bytes);
    gfx3d_guard_take(dev->lane.guard);
    (void) gfx3d_fill(dev->lane.renderer, &fill);
    gfx3d_guard_filled(dev->lane.guard, &fill);
    gfx3d_guard_give(dev->lane.guard);
    return gfx3d_fill_coverage(&fill);
}
