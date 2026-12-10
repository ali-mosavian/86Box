/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA 128 (NV3) PGRAPH classes: the state objects (beta,
 *          ROP, chroma, plane, clip, pattern and surface), rectangles,
 *          points, lines, LIN and triangles, GDI rectangles and text,
 *          blits, images from the CPU, bitmaps and stretched images,
 *          scaled images from memory, images to memory, memory to memory
 *          copies and Z points. The draw-time checks follow envytools
 *          nvhw/pgraph.c pgraph_prep_draw. The pixels are vid_nv_2d.c
 *          operations on gfx3d through NV3's pipeline: colours at 10 bits
 *          a channel, dithered into 15, the raster operation's result
 *          keyed and its high bit from the context, and beta blends at 5
 *          bits.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv.h"

#define NV3_VALID_COLOR (1u << 16)
#define NV3_VALID_OCLIP (1u << 20)
#define NV3_VALID_FIRST (1u << 21)
#define NV3_STATUS_M2MF (1u << 4)
#define NV3_STATUS_DMA  (1u << 16)

/* How the pipeline holds colours. */
typedef enum {
    NV3_MODE_RGB5,
    NV3_MODE_RGB8,
    NV3_MODE_RGB10,
    NV3_MODE_Y8,
    NV3_MODE_Y16
} nv3_mode_t;

/* A colour at 10 bits a channel, its index bytes, and its alpha. */
typedef struct {
    uint32_t   r, g, b, a, i, i16;
    nv3_mode_t mode;
} nv3_color_t;

typedef struct {
    int32_t x, y;
} nv3_point_t;

/* What one draw of the current object does to a pixel. */
typedef struct {
    nv_2d_pixel_t   pixel;
    nv_2d_pattern_t pattern;
    uint8_t         rop;
    nv3_mode_t      mode;
    int             wide;
    unsigned        format; /* the destination's SURF_FORMAT nibble */
    unsigned        bytes;
    uint8_t         alpha_table[256];
} nv3_draw_t;

/* NV3's ordered dither of a 10-bit channel into 5 bits, by the fraction of a step its bits 4-2 hold. */
static gfx3d_dither_t nv3_dither;

static int
nv3_dither_bit(unsigned fraction, int x, int y, int green)
{
    static const int blocks[4][4] = {
        { 0, 1, 1, 0 },
        { 0, 0, 1, 0 },
        { 0, 0, 1, 1 },
        { 1, 1, 1, 1 }
    };
    const int tx = x & 1, ty = y & 1;
    int       z = blocks[(y >> 2) & 3][(x >> 2) & 3] ^ green;

    if (fraction & 1)
        z ^= ((x ^ y) >> 1) & 1;
    switch (fraction) {
        case 1:
            return !tx && !ty && z;
        case 2:
            return !(tx ^ ty) && (tx ^ z);
        case 3:
            return !(tx ^ ty) && (!tx || z);
        case 4:
            return !(tx ^ ty);
        case 5:
            return !(tx ^ ty) || (tx && !ty && z);
        case 6:
            return !(tx ^ ty) || (ty ^ z);
        case 7:
            return tx || !ty || z;
        default:
            return 0;
    }
}

static uint32_t
nv3_get(const nv_t *d, uint32_t reg)
{
    return nv3_pgraph_get(d, reg);
}

static uint32_t *
nv3_reg(nv_t *d, uint32_t reg)
{
    return nv3_pgraph_reg(d, reg);
}

static uint32_t
nv3_context(const nv_t *d)
{
    return nv3_get(d, NV3_CTX_SWITCH);
}

static uint32_t
nv3_current_class(const nv_t *d)
{
    return (nv3_get(d, NV3_CTX_USER) >> 16) & 0x1f;
}

static int32_t
nv3_s16(uint32_t value)
{
    return (int16_t) (value & 0xffff);
}

static void
nv3_set_valid(nv_t *d, uint32_t bits)
{
    *nv3_reg(d, NV3_VALID) |= bits;
}

static nv3_point_t
nv3_vertex(const nv_t *d, unsigned slot)
{
    return (nv3_point_t) { (int32_t) nv3_get(d, NV3_VTX_X + 4 * slot), (int32_t) nv3_get(d, NV3_VTX_Y + 4 * slot) };
}

static int
nv3_fits_s16(int32_t value)
{
    return value >= -0x8000 && value < 0x8000;
}

static void
nv3_set_misc(nv_t *d, uint32_t reg, uint32_t bit, int on)
{
    if (on)
        *nv3_reg(d, reg) |= bit;
    else
        *nv3_reg(d, reg) &= ~bit;
}

/* A vertex; the first four note in X_MISC and Y_MISC whether they fit in 16 bits. */
static void
nv3_set_vertex(nv_t *d, unsigned slot, int32_t x, int32_t y)
{
    *nv3_reg(d, NV3_VTX_X + 4 * slot) = (uint32_t) x;
    *nv3_reg(d, NV3_VTX_Y + 4 * slot) = (uint32_t) y;
    if (slot < 4) {
        nv3_set_misc(d, NV3_X_MISC, 0x10u << slot, !nv3_fits_s16(x));
        nv3_set_misc(d, NV3_Y_MISC, 0x10u << slot, !nv3_fits_s16(y));
    }
}

static int32_t
nv3_saturating_add(int32_t a, int32_t b)
{
    const int64_t sum = (int64_t) a + b;

    return sum > INT32_MAX ? INT32_MAX : sum < INT32_MIN ? INT32_MIN
                                                         : (int32_t) sum;
}

/* A size method's far corner from vertex 0, into vertex `slot`: 1 for the rectangles, 2 for ITM (envytools'
   hwtest). */
static nv3_point_t
nv3_set_corner(nv_t *d, unsigned slot, uint32_t size)
{
    const nv3_point_t p = nv3_vertex(d, 0);
    const nv3_point_t q = { nv3_saturating_add(p.x, (int32_t) (size & 0xffff)),
                            nv3_saturating_add(p.y, (int32_t) (size >> 16)) };

    nv3_set_vertex(d, slot, q.x, q.y);
    return q;
}

/* DMA_PITCH's low half: the pitch M2MF reads with, SIFM reads its source with and ITM writes with. */
static void
nv3_set_dma_pitch(nv_t *d, uint32_t pitch)
{
    *nv3_reg(d, NV3_DMA_PITCH) = (nv3_get(d, NV3_DMA_PITCH) & 0xffff0000u) | (pitch & 0xffff);
}

/* Bytes a pixel of a surface format holds. */
static unsigned
nv3_bytes_of(unsigned format)
{
    return (format & 3) == 1 ? 1 : (format & 3) == 3 ? 4
                                                     : 2;
}

static unsigned
nv3_surface_format(const nv_t *d, unsigned surface)
{
    return (nv3_get(d, NV3_SURF_FORMAT) >> (4 * surface)) & 0xf;
}

static unsigned
nv3_surface_mask(const nv_t *d)
{
    return (nv3_context(d) >> 20) & 0xf;
}

/* The format of the first surface the object draws into, or surface 3's. */
static unsigned
nv3_destination_format(const nv_t *d)
{
    for (unsigned j = 0; j < 4; j++)
        if ((nv3_surface_mask(d) >> j) & 1)
            return nv3_surface_format(d, j);
    return nv3_surface_format(d, 3);
}

/* Surface j at `bytes` a pixel: its offset and pitch, its addresses wrapping round VRAM. */
static nv_2d_surface_t
nv3_surface(const nv_t *d, unsigned j, unsigned bytes)
{
    return (nv_2d_surface_t) {
        .offset = nv3_get(d, NV3_SURF_OFFSET + 4 * j),
        .pitch  = nv3_get(d, NV3_SURF_PITCH + 4 * j),
        .limit  = UINT32_MAX,
        .bytes  = bytes,
        .wrap   = 1,
    };
}

/* Bytes a pixel the CPU or a DMA object sends in the object's colour format holds. */
static unsigned
nv3_bytes_in(const nv_t *d)
{
    switch (nv3_context(d) & 7) {
        case 1:
        case 2:
        case 7:
            return 4;
        case 3:
            return 1;
        case 4:
            return nv3_current_class(d) == NV3_CLASS_D3D0 ? 1 : 4;
        default:
            return 2;
    }
}

/* A colour in the object's colour format (CTX_SWITCH bits 2-0), its alpha FFh without bit 3. */
static nv3_color_t
nv3_expand_color(const nv_t *d, uint32_t color)
{
    nv3_color_t c = { 0 };

    switch (nv3_context(d) & 7) {
        case 0:
            c.a    = ((color >> 15) & 1) * 0xff;
            c.r    = ((color >> 10) & 0x1f) * 0x20;
            c.g    = ((color >> 5) & 0x1f) * 0x20;
            c.b    = (color & 0x1f) * 0x20;
            c.mode = NV3_MODE_RGB5;
            break;
        case 2:
            c.a    = ((color >> 30) & 3) * 0x55;
            c.r    = (color >> 20) & 0x3ff;
            c.g    = (color >> 10) & 0x3ff;
            c.b    = color & 0x3ff;
            c.mode = NV3_MODE_RGB10;
            break;
        case 3:
            c.a = (color >> 8) & 0xff;
            c.r = c.g = c.b = (color & 0xff) << 2;
            c.mode          = NV3_MODE_Y8;
            break;
        case 4:
            c.a = (color >> 24) & 0xff;
            c.r = c.g = c.b = (color & 0xffff) >> 6;
            c.mode          = NV3_MODE_Y16;
            break;
        default:
            c.a    = color >> 24;
            c.r    = ((color >> 16) & 0xff) << 2;
            c.g    = ((color >> 8) & 0xff) << 2;
            c.b    = (color & 0xff) << 2;
            c.mode = NV3_MODE_RGB8;
            break;
    }
    c.i   = color & 0xff;
    c.i16 = color & 0xffff;
    if (!(nv3_context(d) & 8))
        c.a = 0xff;
    return c;
}

/* The mode the pixels of a surface format take as a source. */
static nv3_mode_t
nv3_surface_mode(unsigned format)
{
    switch (format & 3) {
        case 1:
            return NV3_MODE_Y8;
        case 0:
            return NV3_MODE_Y16;
        case 2:
            return NV3_MODE_RGB5;
        default:
            return NV3_MODE_RGB10;
    }
}

/* The ROP3 an operation of 0 to 15h makes of ROP, switching its operands; 17h copies the source. */
static uint8_t
nv3_translate_rop(unsigned op, uint8_t rop)
{
    static const int swaps[6][3] = {
        { 0, 1, 2 },
        { 1, 0, 2 },
        { 0, 2, 1 },
        { 2, 0, 1 },
        { 1, 2, 0 },
        { 2, 1, 0 }
    };
    int     sw[3];
    uint8_t result = 0;

    if (op == NV3_OP_SRCCOPY)
        return 0xcc;
    if (op < 8)
        for (int i = 0; i < 3; i++)
            sw[i] = (op >> i) & 1;
    else if (op < 0x10)
        for (int i = 0; i < 3; i++)
            sw[i] = ((op >> i) & 1) + 1;
    else if (op <= 0x15)
        for (int i = 0; i < 3; i++)
            sw[i] = swaps[op - 0x10][i];
    else
        return rop;
    if (op == 0)
        return (uint8_t) (((rop & 0x01) ? 0x11 : 0) | ((rop & 0x16) ? 0x44 : 0) | ((rop & 0x68) ? 0x22 : 0) | ((rop & 0x80) ? 0x88 : 0));
    if (op == 0xf)
        return (uint8_t) (((rop & 0x01) ? 0x03 : 0) | ((rop & 0x16) ? 0x0c : 0) | ((rop & 0x68) ? 0x30 : 0) | ((rop & 0x80) ? 0xc0 : 0));
    for (int i = 0; i < 8; i++) {
        const int s = (((i >> sw[2]) & 1) << 2) | (((i >> sw[1]) & 1) << 1) | ((i >> sw[0]) & 1);
        if ((rop >> s) & 1)
            result |= (uint8_t) (1u << i);
    }
    return result;
}

/* A 30-bit colour register (pattern, chroma) as the mode holds it. */
static uint32_t
nv3_downconvert(nv3_mode_t mode, uint32_t value)
{
    if (mode == NV3_MODE_Y8)
        return (value >> 2) & 0xff;
    if (mode == NV3_MODE_RGB5 || mode == NV3_MODE_Y16)
        return (((value >> 25) & 0x1f) << 10) | (((value >> 15) & 0x1f) << 5) | ((value >> 5) & 0x1f);
    return value & 0x3fffffff;
}

static uint32_t
nv3_blend_factor(uint32_t a, uint32_t b)
{
    if (b == 0xff)
        return a;
    if (a == 0xff)
        return b;
    return ((a >> 4) * (b >> 3)) >> 1;
}

/* The bounds an object draws in: the destination canvas, or with CTX_SWITCH bit 15 the user clip, or for GDI, SIFC
   and SIFM the object clip but where only the canvas counts; right and bottom exclusive. */
nv_2d_rect_t
nv3_clip_bounds(const nv_t *d, int canvas_only)
{
    const uint32_t cls    = nv3_current_class(d);
    const int      oce    = cls == NV3_CLASS_GDI || cls == NV3_CLASS_SIFM || cls == NV3_CLASS_SIFC;
    const int      uce    = (nv3_context(d) >> 15) & 1;
    const uint32_t y_mask = (d->chip->graph_canvas_mask >> 16) & 0xffff;
    int            low[2], high[2];

    for (unsigned i = 0; i < 2; i++) {
        const uint32_t mask   = i ? y_mask : 0x7ff;
        uint32_t       lo     = (nv3_get(d, NV3_DST_CANVAS_MIN) >> (16 * i)) & 0xffff;
        uint32_t       hi     = (nv3_get(d, NV3_DST_CANVAS_MAX) >> (16 * i)) & 0xffff;
        const uint32_t user   = (nv3_get(d, NV3_XY_MISC_1) >> (12 + 4 * i)) & 3;
        const uint32_t object = (nv3_get(d, NV3_XY_MISC_1 + 4) >> (12 + 4 * i)) & 3;
        if (!oce && uce && (user & 1))
            lo = nv3_get(d, NV3_UCLIP_XMIN + 4 * i);
        if (!oce && uce && (user & 2))
            hi = nv3_get(d, NV3_UCLIP_XMAX + 4 * i);
        if (oce && !canvas_only && (object & 1))
            lo = nv3_get(d, NV3_OCLIP_XMIN + 4 * i);
        if (oce && !canvas_only && (object & 2))
            hi = nv3_get(d, NV3_OCLIP_XMAX + 4 * i);
        low[i]  = (int) (lo & mask);
        high[i] = (int) (hi & mask);
    }
    return (nv_2d_rect_t) { low[0], low[1], high[0], high[1] };
}

/* Whether a pixel passes the clip rectangles: inside one of them, or with CLIPRECT_CTRL bit 4 outside all. */
static int
nv3_cliprect_pass(const nv_t *d, int x, int y)
{
    const uint32_t control = nv3_get(d, NV3_CLIPRECT_CTRL);
    const unsigned n       = (control & 3) == 3 ? 2 : control & 3;
    int            covered = 0;

    if (!n)
        return 1;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t lo = nv3_get(d, NV3_CLIPRECT_MIN0 + 8 * i), hi = nv3_get(d, NV3_CLIPRECT_MAX0 + 8 * i);
        if (x >= (int) (lo & 0xffff) && y >= (int) (lo >> 16) && x < (int) (hi & 0xffff) && y < (int) (hi >> 16))
            covered = 1;
    }
    return covered != (int) ((control >> 4) & 1);
}

/* The work of `pixels` pixels of a 2D method: their source bytes, and each surface drawn's bytes, twice where the
   operation reads the destination. */
static void
nv3_charge_2d(nv_t *d, uint64_t pixels, unsigned source_bytes)
{
    const uint32_t mask  = nv3_surface_mask(d);
    const unsigned op    = (nv3_context(d) >> 24) & 31;
    unsigned       bytes = source_bytes;

    if (!pixels || !mask)
        return;
    const uint8_t logic            = nv3_translate_rop(op, (uint8_t) nv3_get(d, NV3_ROP));
    const int     read_destination = op > NV3_OP_SRCCOPY || ((logic ^ (logic >> 1)) & 0x55);
    for (unsigned j = 0; j < 4; j++)
        if (mask & (1u << j))
            bytes += nv3_bytes_of(nv3_surface_format(d, j)) * (read_destination ? 2 : 1);
    nv3_pgraph_charge(d, pixels, pixels * bytes, 0);
}

/* The work of image pixels, charged a pixel at a time as they come. */
static void
nv3_charge_each(nv_t *d, unsigned pixels)
{
    for (unsigned i = 0; i < pixels; i++)
        nv3_charge_2d(d, 1, 0);
}

/* The checks before a draw, which raise the interrupts that suppress it: a software clip, coordinates past 16 bits,
   a missing clip or VALID bit, and with DEBUG_3 bit 22 formats that do not go together. A draw clears `clear_after`
   of VALID. */
int
nv3_prep_draw(nv_t *d, uint32_t required, int noclip, uint32_t clear_after)
{
    const uint32_t cls   = nv3_current_class(d);
    const uint32_t valid = nv3_get(d, NV3_VALID);
    const uint32_t ctx   = nv3_context(d);
    uint32_t       intr  = 0;

    if (nv3_get(d, NV3_CLIPRECT_CTRL) & 0x100)
        intr |= NV3_INTR_CLIP_SW;
    if (cls != NV3_CLASS_D3D0 && ((nv3_get(d, NV3_X_MISC) | nv3_get(d, NV3_Y_MISC)) & 0xf0))
        intr |= NV3_INTR_XY_RANGE;
    if (cls == NV3_CLASS_GDI || cls == NV3_CLASS_SIFM || cls == NV3_CLASS_SIFC) {
        if (!noclip && (valid & 0xa0000000u))
            intr |= NV3_INTR_MISSING;
    } else if (cls != NV3_CLASS_M2MF && (valid & 0x50000000u) && ((ctx >> 15) & 1))
        intr |= NV3_INTR_MISSING;

    if (((nv3_get(d, NV3_DEBUG_3) >> 22) & 1) && cls != NV3_CLASS_M2MF) {
        const unsigned cfmt = ctx & 7;
        const unsigned mask = (ctx >> 20) & 0xf;
        int            bad  = 0;
        if (cls == NV3_CLASS_ITM) {
            const unsigned sfmt = nv3_surface_format(d, (ctx >> 16) & 3) & 7;
            const unsigned dfmt = cfmt == 0 ? 2 : cfmt == 3 ? 1
                                                            : 3;
            bad                 = cfmt == 4 || (sfmt & 3) != dfmt;
            for (unsigned j = 0; j < 4; j++)
                if (((mask >> j) & 1) && !(nv3_surface_format(d, j) & 4))
                    bad = 1;
        } else {
            const int passthru = ((ctx >> 24) & 0x1f) == NV3_OP_SRCCOPY && ((ctx >> 13) & 3) == 0;
            int       fmt = -1, count = 0;
            for (unsigned j = 0; j < 4; j++) {
                if (((mask >> j) & 1) || (!mask && j == 3)) {
                    count++;
                    if (fmt == -1)
                        fmt = (int) (nv3_surface_format(d, j) & 7);
                    else if (fmt != (int) (nv3_surface_format(d, j) & 7))
                        bad = 1;
                }
            }
            if (fmt == 0 && mask)
                bad = 1;
            if (cls == NV3_CLASS_D3D0 || cls == NV3_CLASS_ZPOINT) {
                if (fmt != 6 && fmt != 2)
                    bad = 1;
                if (fmt == 2 && mask)
                    bad = 1;
            }
            if (cls == NV3_CLASS_SIFM) {
                if (fmt < 4 && mask)
                    bad = 1;
            } else if (cls == NV3_CLASS_BLIT) {
                const int sfmt = (int) (nv3_surface_format(d, (ctx >> 16) & 3) & 7);
                if (count == 1 ? (sfmt & 3) != (fmt & 3) : (sfmt != (fmt & 3) && sfmt != fmt))
                    bad = 1;
                if (fmt < 4 && mask)
                    bad = 1;
            } else if (fmt == 0 || fmt == 4) {
                if (cls == NV3_CLASS_GDI || !passthru || cfmt != 4)
                    bad = 1;
            }
            if ((fmt == 5 || fmt == 1) && (cfmt != 3 || cls == NV3_CLASS_SIFM))
                bad = 1;
        }
        if (bad)
            intr |= NV3_INTR_FORMAT;
    }
    if ((valid & required) != required)
        intr |= NV3_INTR_MISSING;
    if (intr)
        nv3_pgraph_raise(d, intr);
    if (intr & NV3_INTR_DRAW_CHECK)
        return 0;
    *nv3_reg(d, NV3_VALID) &= ~clear_after;
    return 1;
}

/* The pipeline of the current object drawing colours of `source` mode and a source alpha of `alpha` (-1: each
   image pixel's own, through the table): the destination format and the mode the ROP works in, the pattern, the
   ROP or the beta blend, the chroma key on the result, the high bit and the clip rectangles. 0 when it stores
   nothing. */
static int
nv3_draw_setup(nv_t *d, nv3_mode_t source, int alpha, nv3_draw_t *draw)
{
    const uint32_t ctx   = nv3_context(d);
    const unsigned op    = (ctx >> 24) & 0x1f;
    const int      blend = op > NV3_OP_SRCCOPY;
    gfx3d_blit_t   reset;

    memset(draw, 0, sizeof(*draw));
    draw->format = nv3_destination_format(d);
    draw->bytes  = nv3_bytes_of(draw->format);
    switch (draw->format & 3) {
        case 1:
            draw->mode = NV3_MODE_Y8;
            break;
        case 3:
            draw->mode = NV3_MODE_RGB10;
            break;
        default:
            draw->mode = (draw->format & 3) == 0 && source == NV3_MODE_Y16 ? NV3_MODE_Y16
                : source == NV3_MODE_RGB5                                  ? NV3_MODE_RGB5
                                                                           : NV3_MODE_RGB10;
            break;
    }
    draw->wide            = draw->mode == NV3_MODE_RGB10 || blend;
    draw->pixel.format    = (draw->format & 3) == 1 ? GFX3D_FMT_Y8
           : (draw->format & 3) == 3                ? GFX3D_FMT_XRGB8888_LOW2
                                                    : GFX3D_FMT_XRGB1555;
    draw->pixel.precision = draw->wide ? GFX3D_BLIT_RGB10 : GFX3D_BLIT_STORED;
    draw->pixel.dither    = draw->wide && (draw->format & 3) != 3 ? &nv3_dither : NULL;
    draw->pixel.convert   = GFX3D_CONVERT_BYTES;
    gfx3d_blit_reset(&reset);
    draw->pixel.blend = reset.blend;

    // The pattern: under operations 9 to 15h its colours of alpha 0 store nothing.
    const int transparent_ops = op >= 9 && op < 0x16;
    const int clear0          = transparent_ops && !(nv3_get(d, NV3_PATT_MONO_A0) & 0xff);
    const int clear1          = transparent_ops && !(nv3_get(d, NV3_PATT_MONO_A1) & 0xff);
    if (clear0 && clear1)
        return 0;
    draw->pattern.config      = nv3_get(d, NV3_PATTERN_SHAPE) & 3;
    draw->pattern.color[0]    = nv3_downconvert(draw->mode, nv3_get(d, NV3_PATT_MONO_RGB0));
    draw->pattern.color[1]    = nv3_downconvert(draw->mode, nv3_get(d, NV3_PATT_MONO_RGB1));
    draw->pattern.bitmap[0]   = nv3_get(d, NV3_PATT_MONO_BMP0);
    draw->pattern.bitmap[1]   = nv3_get(d, NV3_PATT_MONO_BMP1);
    draw->pattern.transparent = clear0 ? 1 : clear1 ? 2
                                                    : 0;

    if (!blend) {
        draw->rop = nv3_translate_rop(op, (uint8_t) nv3_get(d, NV3_ROP));
        // The chip leaves the destination alone rather than write it back.
        if (draw->rop == 0xaa && ((nv3_get(d, NV3_DEBUG_0) >> 20) & 1) && !((ctx >> 14) & 1))
            return 0;
        if (((ctx >> 13) & 1) && ((nv3_get(d, NV3_CHROMA) >> 30) & 1)) {
            draw->pixel.result_key.mode = GFX3D_KEY_EQUAL;
            draw->pixel.result_key.key  = nv3_downconvert(draw->mode, nv3_get(d, NV3_CHROMA));
            draw->pixel.result_key.mask = draw->mode == NV3_MODE_Y8 ? 0xff
                : draw->mode == NV3_MODE_Y16                        ? 0xffff
                : draw->mode == NV3_MODE_RGB5                       ? 0x7fff
                                                                    : 0x3fffffff;
        }
    } else {
        // The source over the destination by the source alpha, times beta or its complement, at 5 bits.
        const uint32_t beta = (nv3_get(d, NV3_BETA) >> 23) & 0xff;
        if ((op == NV3_OP_BLEND_DS && !beta) || (op == NV3_OP_BLEND_SD && beta == 0xff))
            return 0;
        for (unsigned a = 0; a < 256; a++)
            draw->alpha_table[a] = (uint8_t) (op == NV3_OP_BLEND_DS       ? nv3_blend_factor(a, beta)
                                                  : op == NV3_OP_BLEND_SD ? nv3_blend_factor(a, 0xff - beta)
                                                                          : a);
        draw->rop                        = 0xcc;
        draw->pixel.blend.enable         = 1;
        draw->pixel.blend.factor_bits    = 5;
        draw->pixel.blend.src            = GFX3D_BLEND_SRC_ALPHA;
        draw->pixel.blend.dst            = GFX3D_BLEND_INV_SRC_ALPHA;
        draw->pixel.blend.alpha.a.source = alpha < 0 ? GFX3D_SOURCE_TEXEL : GFX3D_SOURCE_COLOR0;
        draw->pixel.blend.color0         = alpha < 0 ? 0 : (uint32_t) draw->alpha_table[alpha] << 24;
        draw->pixel.blend.alpha_table    = alpha < 0 ? draw->alpha_table : NULL;
    }

    // The high bit of a 16- or 32-bit pixel is context bit 9.
    const uint32_t high = (ctx >> 9) & 1;
    if ((draw->format & 3) == 3) {
        draw->pixel.result_clear = 0x80000000u;
        draw->pixel.result_set   = high << 31;
    } else if ((draw->format & 3) != 1 && draw->mode != NV3_MODE_Y16) {
        draw->pixel.result_clear = 0x8000;
        draw->pixel.result_set   = high << 15;
    }

    const uint32_t control = nv3_get(d, NV3_CLIPRECT_CTRL);
    const unsigned rects   = (control & 3) == 3 ? 2 : control & 3;
    for (unsigned i = 0; i < rects; i++) {
        const uint32_t lo = nv3_get(d, NV3_CLIPRECT_MIN0 + 8 * i), hi = nv3_get(d, NV3_CLIPRECT_MAX0 + 8 * i);
        draw->pixel.clip_rect[i] = (gfx3d_clip_rect_t) { (int) (lo & 0xffff), (int) (lo >> 16), (int) (hi & 0xffff),
                                                         (int) (hi >> 16), (int) ((control >> 4) & 1) };
    }
    draw->pixel.clip_rects = rects;
    return 1;
}

/* A colour as the draw's ROP takes it. */
static uint32_t
nv3_source_value(const nv3_draw_t *draw, const nv3_color_t *c)
{
    if (draw->mode == NV3_MODE_Y8)
        return c->i;
    if (draw->mode == NV3_MODE_Y16)
        return c->i16;
    if (!draw->wide)
        return ((c->r >> 5) << 10) | ((c->g >> 5) << 5) | (c->b >> 5);
    return (c->r << 20) | (c->g << 10) | c->b;
}

/* A fill of surface j with `color`. */
static nv_2d_fill_t
nv3_fill_of(const nv_t *d, unsigned j, const nv3_draw_t *draw, uint32_t color)
{
    return (nv_2d_fill_t) {
        .surface    = nv3_surface(d, j, draw->bytes),
        .color      = color,
        .combine    = { .mode = NV_2D_ROP, .rop = draw->rop, .pattern = &draw->pattern },
        .past_pitch = 1,
        .pixel      = &draw->pixel,
    };
}

/* A rectangle of `color` in the object's colour format on each surface drawn, inside `bounds`. */
static void
nv3_draw_rect(nv_t *d, uint32_t color, nv_2d_rect_t rect, nv_2d_rect_t bounds)
{
    const nv3_color_t s = nv3_expand_color(d, color);
    nv3_draw_t        draw;

    rect.left   = MAX(rect.left, bounds.left);
    rect.top    = MAX(rect.top, bounds.top);
    rect.right  = MIN(rect.right, bounds.right);
    rect.bottom = MIN(rect.bottom, bounds.bottom);
    if (rect.left >= rect.right || rect.top >= rect.bottom || !s.a || !nv3_draw_setup(d, s.mode, (int) s.a, &draw))
        return;
    for (unsigned j = 0; j < 4; j++)
        if (nv3_surface_mask(d) & (1u << j)) {
            const nv_2d_fill_t fill = nv3_fill_of(d, j, &draw, nv3_source_value(&draw, &s));
            nv_2d_fill(d, &fill, rect);
        }
}

/* The solid colour MISC32_0 holds over a rectangle, clipped to the bounds. */
static void
nv3_fill_rect(nv_t *d, int x0, int y0, int x1, int y1, nv_2d_rect_t bounds)
{
    const nv_2d_rect_t rect = { MAX(x0, bounds.left), MAX(y0, bounds.top), MIN(x1, bounds.right),
                                MIN(y1, bounds.bottom) };

    if (rect.left >= rect.right || rect.top >= rect.bottom || !nv3_expand_color(d, nv3_get(d, NV3_MISC32_0)).a)
        return;
    nv3_charge_2d(d, (uint64_t) (rect.right - rect.left) * (rect.bottom - rect.top), 0);
    nv3_draw_rect(d, nv3_get(d, NV3_MISC32_0), rect, bounds);
}

/* A pixel of `color` in the object's colour format at (x, y), inside `bounds`. */
static void
nv3_draw_pixel(nv_t *d, int x, int y, uint32_t color, nv_2d_rect_t bounds)
{
    nv3_draw_rect(d, color, (nv_2d_rect_t) { x, y, x + 1, y + 1 }, bounds);
}

/* A line from a to p, both ends drawn but for LIN's p. It walks from the end with the lesser minor coordinate, a
   pixel a step along the major axis (x where it runs further than in y), the minor one stepping where its error
   reaches half a pixel. */
static void
nv3_draw_line(nv_t *d, nv3_point_t a, nv3_point_t p, int lin)
{
    const nv_2d_rect_t bounds  = nv3_clip_bounds(d, 0);
    const nv3_color_t  s       = nv3_expand_color(d, nv3_get(d, NV3_MISC32_0));
    const int          x_major = abs(p.x - a.x) > abs(p.y - a.y);
    nv3_point_t        start = a, end = p;
    int                end_is_p = 1;
    nv3_draw_t         draw;

    if ((x_major ? end.y : end.x) < (x_major ? start.y : start.x)) {
        start    = p;
        end      = a;
        end_is_p = 0;
    }
    const int64_t dmin  = (int64_t) (x_major ? end.y - start.y : end.x - start.x);
    const int64_t dmaj  = llabs((int64_t) (x_major ? end.x - start.x : end.y - start.y));
    const int     step  = (x_major ? end.x >= start.x : end.y >= start.y) ? 1 : -1;
    int64_t       major = x_major ? start.x : start.y;
    int64_t       minor = x_major ? start.y : start.x;

    nv3_charge_2d(d, (uint64_t) dmaj + !lin, 0);
    if (!s.a || !nv3_draw_setup(d, s.mode, (int) s.a, &draw))
        return;
    // LIN leaves out p, which is the walk's last pixel or its first.
    int64_t  error  = 2 * dmin - dmaj;
    uint32_t pixels = (uint32_t) dmaj + 1;
    if (lin) {
        pixels--;
        if (!end_is_p && pixels) {
            const int stepped = error >= 0;
            major += step;
            minor += stepped;
            error += (stepped ? -2 * dmaj : 0) + 2 * dmin;
        }
    }
    if (!pixels)
        return;
    const gfx3d_line_walk_t walk = {
        .x            = (int) (x_major ? major : minor),
        .y            = (int) (x_major ? minor : major),
        .pixels       = pixels,
        .y_major      = !x_major,
        .x_step       = x_major ? step : 1,
        .y_step       = x_major ? 1 : step,
        .error        = (int32_t) error,
        .increment    = (int32_t) (2 * dmin),
        .decrement    = (int32_t) (-2 * dmaj),
        .step_on_zero = 1,
    };
    for (unsigned j = 0; j < 4; j++)
        if (nv3_surface_mask(d) & (1u << j)) {
            const nv_2d_fill_t fill = nv3_fill_of(d, j, &draw, nv3_source_value(&draw, &s));
            nv_2d_walk(d, &fill, &walk, bounds);
        }
}

static void
nv3_draw_triangle(nv_t *d, nv3_point_t a, nv3_point_t p, nv3_point_t q)
{
    const int64_t      cross  = (int64_t) (p.x - a.x) * (q.y - a.y) - (int64_t) (q.x - a.x) * (p.y - a.y);
    const nv_2d_rect_t bounds = nv3_clip_bounds(d, 0);
    const nv3_color_t  s      = nv3_expand_color(d, nv3_get(d, NV3_MISC32_0));
    const int32_t      x[3]   = { a.x, p.x, q.x };
    const int32_t      y[3]   = { a.y, p.y, q.y };
    nv3_draw_t         draw;

    if (!cross)
        return;
    nv3_charge_2d(d, ((uint64_t) llabs(cross) + 1) / 2, 0);
    if (!s.a || !nv3_draw_setup(d, s.mode, (int) s.a, &draw))
        return;
    for (unsigned j = 0; j < 4; j++)
        if (nv3_surface_mask(d) & (1u << j)) {
            const nv_2d_fill_t fill = nv3_fill_of(d, j, &draw, nv3_source_value(&draw, &s));
            nv_2d_triangle(d, &fill, x, y, &bounds);
        }
}

/* `count` bytes of VRAM from `address`, wrapping round it, once drawing has reached them. */
static void
nv3_vram_read(nv_t *d, uint32_t address, uint8_t *dest, uint32_t count)
{
    const uint32_t mask = d->svga.vram_mask;

    while (count) {
        address &= mask;
        const uint32_t piece = MIN(count, mask + 1 - address);
        nv_gfx3d_cpu_access(d, address, piece);
        memcpy(dest, d->svga.vram + address, piece);
        dest += piece;
        address += piece;
        count -= piece;
    }
}

/* A rectangle of the source surface onto the destination: each pixel of the source canvas as the destination
   format holds it, 0 outside it, all read before any is written. */
static void
nv3_blit(nv_t *d)
{
    const nv3_point_t  src = nv3_vertex(d, 0), dst = nv3_vertex(d, 1);
    const uint32_t     size = nv3_get(d, NV3_VTX_X + 4 * 2);
    const int          w = (int) (size & 0xffff), h = (int) (size >> 16);
    const unsigned     source  = (nv3_context(d) >> 16) & 3;
    const unsigned     mask    = nv3_surface_mask(d);
    const nv_2d_rect_t bounds  = nv3_clip_bounds(d, 0);
    const uint32_t     canvas0 = nv3_get(d, NV3_SRC_CANVAS_MIN), canvas1 = nv3_get(d, NV3_SRC_CANVAS_MAX);
    nv3_draw_t         draw;

    if (w <= 0 || h <= 0)
        return;
    const nv_2d_rect_t box    = { MAX(dst.x, bounds.left), MAX(dst.y, bounds.top),
                                  (int) MIN((int64_t) dst.x + w, bounds.right),
                                  (int) MIN((int64_t) dst.y + h, bounds.bottom) };
    const int64_t      width  = MAX(0, box.right - box.left);
    const int64_t      height = MAX(0, box.bottom - box.top);
    nv3_charge_2d(d, (uint64_t) (width * height), nv3_bytes_of(nv3_surface_format(d, source)));
    if (!width || !height || !nv3_draw_setup(d, nv3_surface_mode(nv3_destination_format(d)), 0xff, &draw))
        return;

    // The destination pixels whose source lies in the source canvas.
    const int    cx0 = (int) (canvas0 & 0x7ff), cy0 = (int) ((canvas0 >> 16) & 0x7fff);
    const int    cx1 = (int) (canvas1 & 0x7ff), cy1 = (int) ((canvas1 >> 16) & 0x7fff);
    nv_2d_rect_t inner = { MAX(box.left, dst.x + (cx0 - src.x)), MAX(box.top, dst.y + (cy0 - src.y)),
                           MIN(box.right, dst.x + (cx1 - src.x)), MIN(box.bottom, dst.y + (cy1 - src.y)) };
    if (inner.left >= inner.right || inner.top >= inner.bottom)
        inner = (nv_2d_rect_t) { box.left, box.top, box.left, box.top };
    const int inner_w = inner.right - inner.left, inner_h = inner.bottom - inner.top;

    // Several surfaces read the source as it was before any of them was drawn.
    nv_2d_surface_t from   = nv3_surface(d, source, draw.bytes);
    int             from_x = src.x + (inner.left - dst.x), from_y = src.y + (inner.top - dst.y);
    uint8_t        *staged = NULL;
    gfx3d_memory_t  memory = { 0 };
    if ((mask & (mask - 1)) && inner_w > 0) {
        const uint32_t row = (uint32_t) inner_w * draw.bytes;
        staged             = malloc((size_t) row * inner_h);
        if (!staged)
            return;
        for (int y = 0; y < inner_h; y++)
            nv3_vram_read(d, from.offset + (uint32_t) (from_y + y) * from.pitch + (uint32_t) from_x * draw.bytes,
                          staged + (size_t) y * row, row);
        memory.base = staged;
        memory.size = row * (uint32_t) inner_h;
        from        = (nv_2d_surface_t) { .pitch = row, .limit = UINT32_MAX, .bytes = draw.bytes };
        from_x = from_y = 0;
    }
    for (unsigned j = 0; j < 4; j++) {
        if (!(mask & (1u << j)))
            continue;
        if (inner_w > 0) {
            const nv_2d_blit_t blit = {
                .source        = from,
                .destination   = nv3_surface(d, j, draw.bytes),
                .source_x      = from_x,
                .source_y      = from_y,
                .x             = inner.left,
                .y             = inner.top,
                .width         = inner_w,
                .height        = inner_h,
                .combine       = { .mode = NV_2D_ROP, .rop = draw.rop, .pattern = &draw.pattern },
                .pixel         = &draw.pixel,
                .as_copied     = 1,
                .source_memory = staged ? &memory : NULL,
            };
            nv_2d_blit(d, &blit);
        }
        // The pixels from outside the source canvas, as 0.
        const nv_2d_rect_t parts[4] = {
            { box.left,    box.top,      box.right,  inner.top    },
            { box.left,    inner.bottom, box.right,  box.bottom   },
            { box.left,    inner.top,    inner.left, inner.bottom },
            { inner.right, inner.top,    box.right,  inner.bottom },
        };
        const nv_2d_fill_t fill = nv3_fill_of(d, j, &draw, 0);
        for (unsigned i = 0; i < 4; i++)
            if (parts[i].left < parts[i].right && parts[i].top < parts[i].bottom)
                nv_2d_fill(d, &fill, parts[i]);
    }
    free(staged);
}

/* Images

   An image streams in through PGRAPH's registers, where the resource manager's channel switch
   (grUnloadCurrentChannelContext, grLoadChannelContext) saves and restores it with the rest of a channel's state,
   and where envytools' hwtest finds the methods put it: the point in vertex 4 (a stretched image's 12.4 point
   shifted up to 12.20), the size drawn in vertex 5 (a stretched image's steps instead), the size sent in vertex 3
   (the width, and the height negated) with the height again in VTX_Y[7] and the width in MISC24_0. envytools leaves
   how the chip steps through an image open (nvhw/pgraph.c: "this steps the IFC machine"); the cursor sits in
   vertex 6, its row NV3_IMAGE_IDLE when no image is streaming in. */
#define NV3_IMAGE_CURSOR 6
#define NV3_IMAGE_IDLE   0xffffffffu

typedef struct {
    int     x, y, w_in, h_in, w_out;
    int     cx, cy;               /* cy -1: idle */
    int32_t fx, fy, dx_du, dy_dv; /* stretched: the point in 12.4, the steps in 12.20 */
} nv3_stream_t;

static nv3_stream_t
nv3_stream(const nv_t *d)
{
    const uint32_t px = nv3_get(d, NV3_VTX_X + 4 * 4), py = nv3_get(d, NV3_VTX_Y + 4 * 4);
    const uint32_t row = nv3_get(d, NV3_VTX_Y + 4 * NV3_IMAGE_CURSOR);

    return (nv3_stream_t) {
        .x     = (int32_t) px,
        .y     = (int32_t) py,
        .w_in  = (int) (nv3_get(d, NV3_VTX_X + 4 * 3) & 0xffff),
        .h_in  = (int) (nv3_get(d, NV3_VTX_Y + 4 * 7) & 0xffff),
        .w_out = (int) (nv3_get(d, NV3_VTX_X + 4 * 5) & 0xffff),
        .cx    = (int) (nv3_get(d, NV3_VTX_X + 4 * NV3_IMAGE_CURSOR) & 0xffff),
        .cy    = row > 0xffff ? -1 : (int) row,
        .fx    = (int32_t) px >> 16,
        .fy    = (int32_t) py >> 16,
        .dx_du = (int32_t) nv3_get(d, NV3_VTX_X + 4 * 5),
        .dy_dv = (int32_t) nv3_get(d, NV3_VTX_Y + 4 * 5),
    };
}

static int
nv3_stream_active(const nv3_stream_t *s)
{
    return s->cy >= 0 && s->cy < s->h_in && s->w_in > 0;
}

static void
nv3_set_cursor(nv_t *d, uint32_t column, uint32_t row)
{
    *nv3_reg(d, NV3_VTX_X + 4 * NV3_IMAGE_CURSOR) = column;
    *nv3_reg(d, NV3_VTX_Y + 4 * NV3_IMAGE_CURSOR) = row;
}

static void
nv3_set_size_out(nv_t *d, uint32_t size)
{
    *nv3_reg(d, NV3_VTX_X + 4 * 5) = size & 0xffff;
    *nv3_reg(d, NV3_VTX_Y + 4 * 5) = size >> 16;
}

/* The size sent; with `out`, the size drawn too, and MISC24_0 then keeps its value (envytools' MthdIfcSize). */
static void
nv3_set_size_in(nv_t *d, uint32_t size, int out)
{
    *nv3_reg(d, NV3_VTX_X + 4 * 3) = size & 0xffff;
    *nv3_reg(d, NV3_VTX_Y + 4 * 3) = (uint32_t) - (int32_t) (size >> 16);
    *nv3_reg(d, NV3_VTX_Y + 4 * 7) = size >> 16;
    if (out)
        nv3_set_size_out(d, size);
    else
        *nv3_reg(d, NV3_MISC24_0) = size & 0xffff;
}

/* An image starts at its cursor's first pixel, or not at all when the draw is refused or its area is null. */
static void
nv3_start_image(nv_t *d, int drawable)
{
    const nv3_stream_t s    = nv3_stream(d);
    const int          null = !s.w_in || !s.h_in;

    nv3_set_misc(d, NV3_XY_MISC_0, 1u << 20, null);
    if (drawable && !null)
        nv3_set_cursor(d, 0, 0);
    else
        nv3_set_cursor(d, 0, NV3_IMAGE_IDLE);
}

/* The pixels left of an image, at most `count`. */
static unsigned
nv3_image_left(const nv3_stream_t *s, unsigned count)
{
    if (!nv3_stream_active(s))
        return 0;
    const uint64_t left = (uint64_t) (s->h_in - s->cy) * (unsigned) s->w_in - (unsigned) s->cx;
    return (unsigned) MIN((uint64_t) count, left);
}

/* Moves the cursor of image `s` over `count` pixels; returns those inside w_out, which are drawn. */
static unsigned
nv3_image_advance(nv_t *d, nv3_stream_t s, unsigned count)
{
    unsigned inside = 0;

    for (unsigned i = 0; i < count && nv3_stream_active(&s); i++) {
        inside += s.cx < s.w_out;
        if (++s.cx >= s.w_in) {
            s.cx = 0;
            s.cy++;
        }
    }
    if (nv3_stream_active(&s))
        nv3_set_cursor(d, (uint32_t) s.cx, (uint32_t) s.cy);
    else
        nv3_set_cursor(d, 0, NV3_IMAGE_IDLE);
    return inside;
}

/* The gfx3d format of image pixels. */
static gfx3d_format_t
nv3_pixels_format(unsigned kind)
{
    static const gfx3d_format_t formats[] = {
        [NV_2D_PIXELS_Y8]          = GFX3D_FMT_Y8,
        [NV_2D_PIXELS_R5G6B5]      = GFX3D_FMT_RGB565,
        [NV_2D_PIXELS_X8R8G8B8]    = GFX3D_FMT_XRGB8888,
        [NV_2D_PIXELS_A8R8G8B8]    = GFX3D_FMT_ARGB8888,
        [NV_2D_PIXELS_A1R5G5B5]    = GFX3D_FMT_ARGB1555,
        [NV_2D_PIXELS_X1R5G5B5]    = GFX3D_FMT_XRGB1555,
        [NV_2D_PIXELS_A2R10G10B10] = GFX3D_FMT_ARGB2101010,
        [NV_2D_PIXELS_Y16]         = GFX3D_FMT_Y16,
    };

    return formats[kind];
}

/* How pixels of the object's colour format convert, packed as they come: indices by their bytes, 15 bits by
   theirs short of 10-bit precision, colours by their channels, a 16-bit index from the low half of its word; where
   a pixel has an alpha, one of 0 stores nothing and a blend weighs by it. */
static unsigned
nv3_image_pixels(const nv_t *d, const nv3_draw_t *draw, nv_2d_pixel_t *pixel)
{
    static const unsigned formats[8][2] = {
        { NV_2D_PIXELS_X1R5G5B5,    NV_2D_PIXELS_A1R5G5B5    },
        { NV_2D_PIXELS_X8R8G8B8,    NV_2D_PIXELS_A8R8G8B8    },
        { NV_2D_PIXELS_A2R10G10B10, NV_2D_PIXELS_A2R10G10B10 },
        { NV_2D_PIXELS_Y8,          NV_2D_PIXELS_Y8          },
        { NV_2D_PIXELS_Y16,         NV_2D_PIXELS_Y16         },
        { NV_2D_PIXELS_X8R8G8B8,    NV_2D_PIXELS_A8R8G8B8    },
        { NV_2D_PIXELS_X8R8G8B8,    NV_2D_PIXELS_A8R8G8B8    },
        { NV_2D_PIXELS_X8R8G8B8,    NV_2D_PIXELS_A8R8G8B8    },
    };
    const unsigned cf       = nv3_context(d) & 7;
    const int      alpha_on = (nv3_context(d) >> 3) & 1;
    const int      index    = draw->mode == NV3_MODE_Y8 || draw->mode == NV3_MODE_Y16;
    const unsigned kind     = formats[cf][alpha_on];

    *pixel         = draw->pixel;
    pixel->convert = index || (!draw->wide && draw->mode == NV3_MODE_RGB5) ? GFX3D_CONVERT_BYTES
                                                                           : GFX3D_CONVERT_CHANNELS;
    if (alpha_on && cf != 3 && cf != 4) {
        pixel->source_key.mode   = cf == 2 ? GFX3D_KEY_EQUAL : GFX3D_KEY_RANGE;
        pixel->source_key.format = nv3_pixels_format(kind);
        pixel->source_key.mask   = 0xc0000000u;
        pixel->source_key.key    = 0;
        pixel->source_key.low    = 0;
        pixel->source_key.high   = cf == 0 ? 0x7fff : 0x00ffffff;
    }
    pixel->blend.texel_alpha = alpha_on || cf != 2;
    return kind;
}

/* Whether images of the object's colour format draw whole: not a 16-bit index with an alpha in its word's high
   byte, which draws pixel by pixel. *visible: a pixel can store, which a byte with an alpha (of 0) cannot. */
static int
nv3_image_whole(const nv_t *d, int *visible)
{
    const unsigned cf       = nv3_context(d) & 7;
    const int      alpha_on = (nv3_context(d) >> 3) & 1;

    *visible = !(alpha_on && cf == 3);
    return !(alpha_on && cf == 4);
}

/* Image pixels as they are packed, the low `bytes` of each value. */
static void
nv3_pack(const uint32_t *values, size_t count, unsigned bytes, uint8_t *out)
{
    for (size_t i = 0; i < count; i++)
        for (unsigned k = 0; k < bytes; k++)
            out[i * bytes + k] = (uint8_t) (values[i] >> (8 * k));
}

/* `count` pixels of a colour image. */
static void
nv3_image_colors(nv_t *d, const uint32_t *values, unsigned count)
{
    const nv3_stream_t   s      = nv3_stream(d);
    const nv_2d_rect_t   bounds = nv3_clip_bounds(d, 0);
    const nv_2d_cursor_t cursor = {
        .point    = ((uint32_t) (s.y & 0xffff) << 16) | (uint32_t) (s.x & 0xffff),
        .out_size = ((uint32_t) s.h_in << 16) | (uint32_t) (s.w_out & 0xffff),
        .in_size  = ((uint32_t) s.h_in << 16) | (uint32_t) (s.w_in & 0xffff),
        .column   = (unsigned) s.cx,
        .row      = (unsigned) s.cy,
    };
    const int     x = s.x + s.cx, y = s.y + s.cy, inside = s.cx < s.w_out;
    int           visible;
    nv3_draw_t    draw;
    nv_2d_pixel_t pixel;
    uint8_t       packed[16];

    count = nv3_image_left(&s, count);
    nv3_charge_each(d, nv3_image_advance(d, s, count));
    if (!count)
        return;
    if (!nv3_image_whole(d, &visible)) {
        // A word holds one such pixel.
        if (inside)
            nv3_draw_pixel(d, x, y, values[0], bounds);
        return;
    }
    if (!visible || !nv3_draw_setup(d, nv3_expand_color(d, 0).mode, -1, &draw))
        return;
    const unsigned kind = nv3_image_pixels(d, &draw, &pixel);
    nv3_pack(values, count, nv_2d_pixel_bytes(kind), packed);
    for (unsigned j = 0; j < 4; j++)
        if (nv3_surface_mask(d) & (1u << j)) {
            const nv_2d_image_t target = {
                .surface = nv3_surface(d, j, draw.bytes),
                .combine = { .mode = NV_2D_ROP, .rop = draw.rop, .pattern = &draw.pattern },
                .clipped = 1,
                .clip    = bounds,
                .pixels  = kind,
                .pixel   = &pixel,
            };
            nv_2d_cursor_t at = cursor;
            nv_2d_upload(d, &target, &at, packed, count);
        }
}

/* Colour 0 for drawing, from BITMAP_COLOR_0: its alpha one bit (the object switch's reset clears it), its mode the
   object's colour format's, and into Y8 and Y16 surfaces the register's value as the pattern and chroma colours
   give it (nv3_downconvert). */
static nv3_color_t
nv3_bitmap_color0(const nv_t *d)
{
    const uint32_t reg = nv3_get(d, NV3_BITMAP_COLOR_0);
    nv3_color_t    c   = nv3_expand_color(d, 0);
    c.r                = (reg >> 20) & 0x3ff;
    c.g                = (reg >> 10) & 0x3ff;
    c.b                = reg & 0x3ff;
    c.a                = (nv3_context(d) & 8) && !(reg & (1u << 30)) ? 0 : 0xff;
    c.i                = nv3_downconvert(NV3_MODE_Y8, reg);
    c.i16              = nv3_downconvert(NV3_MODE_Y16, reg);
    return c;
}

/* 32 bits of a monochrome image: set bits colour 1, clear ones colour 0 or nothing; a colour of alpha 0 stores
   nothing. */
static void
nv3_image_bits(nv_t *d, uint32_t bits, int opaque)
{
    const nv3_stream_t s         = nv3_stream(d);
    const nv_2d_rect_t bounds    = nv3_clip_bounds(d, 0);
    const unsigned     from      = (unsigned) (s.cy * s.w_in + s.cx);
    const nv3_color_t  colors[2] = { nv3_bitmap_color0(d),
                                     nv3_expand_color(d, nv3_get(d, NV3_MISC32_1)) };
    const nv_2d_mono_t mono      = {
             .width      = (unsigned) s.w_in,
             .height     = (unsigned) s.h_in,
             .stride     = (unsigned) s.w_in,
             .out_width  = (unsigned) s.w_out,
             .out_height = (unsigned) s.h_in,
             .x          = s.x,
             .y          = s.y,
             .clip       = bounds,
    };
    const unsigned count = nv3_image_left(&s, 32);

    nv3_charge_each(d, nv3_image_advance(d, s, count));
    if (!count)
        return;
    // Each colour that stores anything: one pass for both where they weigh alike, else one each.
    const int draws[2] = { opaque && colors[0].a, colors[1].a != 0 };
    const int together = draws[0] && draws[1] && colors[0].a == colors[1].a;
    for (unsigned set = 0; set < 2; set++) {
        nv3_draw_t draw;
        if (!draws[set] || (together && !set) || !nv3_draw_setup(d, colors[set].mode, (int) colors[set].a, &draw))
            continue;
        // A pass of colour 0 alone draws the clear bits as the set ones of the turned bits.
        const uint32_t word   = set ? bits : ~bits;
        nv_2d_mono_t   target = mono;
        target.combine        = (nv_2d_combine_t) { .mode = NV_2D_ROP, .rop = draw.rop, .pattern = &draw.pattern };
        target.colors[0]      = nv3_source_value(&draw, &colors[0]);
        target.colors[1]      = nv3_source_value(&draw, &colors[set]);
        target.opaque         = together;
        target.pixel          = &draw.pixel;
        for (unsigned j = 0; j < 4; j++)
            if (nv3_surface_mask(d) & (1u << j)) {
                target.surface = nv3_surface(d, j, draw.bytes);
                nv_2d_mono(d, &target, &word, from, from + count);
            }
    }
}

/* The first destination pixel of a stretched image to sample texel `texel` or one past it, from the 12.4 point at
   the 12.20 step: pixel x samples floor((16 x + 8 - point) * 2^16 / step). */
static int64_t
nv3_stretch_first(int32_t point, int64_t step, int64_t texel)
{
    const int64_t units      = (texel * step + 0xffff) / 0x10000;
    const int64_t sixteenths = units + point - 8;

    return sixteenths >= 0 ? (sixteenths + 15) / 16 : -((-sixteenths) / 16);
}

/* `count` pixels of a stretched image as they come, the cursor's row from its column on: pixel (u, v) covers the
   destination pixels whose centres lie within it, from the 12.4 point at the 12.20 steps. */
static void
nv3_draw_stretched(nv_t *d, const nv3_stream_t *s, const uint32_t *values, unsigned count)
{
    const nv_2d_rect_t bounds = nv3_clip_bounds(d, 0);
    const int64_t      dx = s->dx_du, dy = s->dy_dv;
    int                visible;
    nv3_draw_t         draw;
    nv_2d_pixel_t      pixel;
    uint8_t            texels[16];

    if (dx <= 0 || dy <= 0)
        return;
    // The pixels that sample these texels, inside the bounds.
    const int64_t x0 = MAX((int64_t) bounds.left, nv3_stretch_first(s->fx, dx, s->cx));
    const int64_t x1 = MIN((int64_t) bounds.right, nv3_stretch_first(s->fx, dx, (int64_t) s->cx + count));
    const int64_t y0 = MAX((int64_t) bounds.top, nv3_stretch_first(s->fy, dy, s->cy));
    const int64_t y1 = MIN((int64_t) bounds.bottom, nv3_stretch_first(s->fy, dy, (int64_t) s->cy + 1));
    if (x0 >= x1 || y0 >= y1)
        return;
    nv3_charge_2d(d, (uint64_t) ((x1 - x0) * (y1 - y0)), 0);
    const int64_t phase_x = (16 * x0 + 8 - s->fx) * 0x10000;
    if (!nv3_image_whole(d, &visible)) {
        for (int64_t y = y0; y < y1; y++)
            for (int64_t x = x0; x < x1; x++)
                nv3_draw_pixel(d, (int) x, (int) y, values[(phase_x + (x - x0) * 0x100000) / dx - s->cx], bounds);
        return;
    }
    if (!visible || !nv3_draw_setup(d, nv3_expand_color(d, 0).mode, -1, &draw))
        return;
    const unsigned kind  = nv3_image_pixels(d, &draw, &pixel);
    const unsigned bytes = nv_2d_pixel_bytes(kind);
    nv3_pack(values, count, bytes, texels);
    const gfx3d_memory_t memory = { .base = texels, .size = count * bytes };
    for (unsigned j = 0; j < 4; j++)
        if (nv3_surface_mask(d) & (1u << j)) {
            const nv_2d_resample_t resample = {
                .image  = { .surface = nv3_surface(d, j, draw.bytes),
                           .combine = { .mode = NV_2D_ROP, .rop = draw.rop, .pattern = &draw.pattern },
                           .clipped = 1,
                           .clip    = bounds,
                           .pixels  = kind,
                           .pixel   = &pixel },
                .texels = &memory,
                .pitch  = count * bytes,
                .format = nv3_pixels_format(kind),
                .filter = GFX3D_FILTER_NEAREST,
                .rect   = { (int) x0, (int) y0, (int) x1, (int) y1 },
                .src_x  = (int) (phase_x / dx - s->cx),
                .src_y  = 0,
                .x      = { (uint32_t) (phase_x % dx), 0x100000, (uint32_t) dx, (int32_t) count - 1, 1 },
                .y      = { 0, 0, 1, 0, 1 },
            };
            nv_2d_resample(d, &resample);
        }
}

/* Bytes MSB first with the object's bit 8, as it was before the method's switch. */
static uint32_t
nv3_bit_order(const nv_t *d, uint32_t data)
{
    uint32_t value = 0;

    if (!(d->nv3.graph.previous_context & (1u << 8)))
        return data;
    for (unsigned i = 0; i < 32; i++)
        value |= ((data >> i) & 1) << (i ^ 7);
    return value;
}

/* A word of image data, as an image of `kind` takes it. */
static void
nv3_image_data(nv_t *d, uint32_t data, unsigned kind)
{
    const unsigned bytes = nv3_bytes_in(d);
    const unsigned count = 4 / bytes;
    uint32_t       values[4];

    for (unsigned i = 0; i < count; i++)
        values[i] = bytes == 4 ? data : (data >> (8 * bytes * i)) & ((1u << (8 * bytes)) - 1);
    switch (kind) {
        case NV3_IMAGE_COLOR:
            nv3_image_colors(d, values, count);
            break;
        case NV3_IMAGE_MONO_TRANSPARENT:
        case NV3_IMAGE_MONO_OPAQUE:
            {
                const uint32_t bits       = nv3_bit_order(d, data);
                *nv3_reg(d, NV3_MISC32_0) = bits;
                nv3_image_bits(d, bits, kind == NV3_IMAGE_MONO_OPAQUE);
                break;
            }
        case NV3_IMAGE_STRETCHED:
            // Row by row: a word's pixels may end one row and start the next.
            for (unsigned i = 0; i < count;) {
                const nv3_stream_t s = nv3_stream(d);
                const unsigned     n = nv3_image_left(&s, MIN(count - i, (unsigned) (s.w_in - s.cx)));
                if (!n)
                    break;
                nv3_draw_stretched(d, &s, values + i, n);
                nv3_image_advance(d, s, n);
                i += n;
            }
            break;
        default:
            break;
    }
}

/* Clips: the user clip (`which` 0) or the object clip (1), by its corner (`idx` 0), its far corner (1) or its size
   from the corner (2), with the VALID and XY_MISC bits each sets. */
static void
nv3_set_clip(nv_t *d, unsigned which, unsigned idx, uint32_t value)
{
    uint32_t      *valid = nv3_reg(d, NV3_VALID);
    uint32_t      *misc  = nv3_reg(d, NV3_XY_MISC_1 + 4 * which);
    const uint32_t vmin  = which ? NV3_OCLIP_XMIN : NV3_UCLIP_XMIN;
    const uint32_t vmax  = which ? NV3_OCLIP_XMAX : NV3_UCLIP_XMAX;

    *misc &= ~0x00177000u;
    if (idx) {
        const int n = (*valid >> (28 + which)) & 1;
        *valid &= ~(1u << (28 + which));
        if (!n)
            *valid |= 1u << (30 + which);
        else
            *valid &= ~(1u << (30 + which));
        *misc &= ~0x330u;
    } else {
        *valid &= ~(1u << 19);
        *valid |= 1u << (28 + which);
        *valid &= ~(1u << (30 + which));
    }
    if (which)
        *valid |= 1u << 20;

    const uint32_t canvas_min = nv3_get(d, NV3_DST_CANVAS_MIN), canvas_max = nv3_get(d, NV3_DST_CANVAS_MAX);
    for (unsigned axis = 0; axis < 2; axis++) {
        const uint32_t v16  = (value >> (16 * axis)) & 0xffff;
        uint32_t      *base = nv3_reg(d, NV3_VTX_X + 0x80 * axis + 4 * 13);
        int64_t        coord;
        if (idx == 2) {
            coord = (int64_t) (int32_t) *base + v16;
            if (coord > 0x7fffffff)
                coord = 0x7fffffff;
        } else
            coord = (int16_t) v16;
        *base = (uint32_t) (int32_t) coord;

        const uint32_t old_max       = nv3_get(d, vmax + 4 * axis);
        *nv3_reg(d, vmin + 4 * axis) = old_max;
        *nv3_reg(d, vmax + 4 * axis) = (uint32_t) coord & 0x3ffff;
        const int     cmin           = (int) ((canvas_min >> (16 * axis)) & (axis ? 0x7fff : 0x7ff));
        const int     cmax           = (int) ((canvas_max >> (16 * axis)) & (axis ? 0x7fff : 0x7ff));
        const int32_t vtx0           = ((int32_t) (old_max << 14)) >> 14;
        const int32_t vtx1           = (int32_t) coord;
        if (idx) {
            if (vtx0 > cmax || vtx1 < cmin)
                *misc |= 1u << (8 + axis);
            if (!(vtx0 < cmin))
                *misc |= 1u << (12 + 4 * axis);
            if (!(vtx1 > cmax))
                *misc |= 1u << (13 + 4 * axis);
        }
    }
}

/* A colour register of 30 bits, bit 30 the colour's alpha not 0. */
static uint32_t
nv3_color_register(const nv_t *d, uint32_t data)
{
    const nv3_color_t k = nv3_expand_color(d, data);

    return (k.a ? 1u << 30 : 0) | (k.r << 20) | (k.g << 10) | k.b;
}

/* The state classes */

static int
nv3_beta_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method != NV3_BETA_BETA_1D31)
        return 0;
    *nv3_reg(d, NV3_BETA) = (data & 0x80000000u) ? 0 : data & 0x7f800000u;
    return 1;
}

static int
nv3_rop_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method != NV3_ROP_ROP)
        return 0;
    *nv3_reg(d, NV3_ROP) = data & 0xff;
    return 1;
}

static int
nv3_chroma_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                  uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method != NV3_CHROMA_COLOR)
        return 0;
    *nv3_reg(d, NV3_CHROMA) = nv3_color_register(d, data);
    return 1;
}

static int
nv3_plane_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                 uint32_t data)
{
    (void) d;
    (void) cls;
    (void) channel;
    (void) subchannel;
    (void) data;
    return method == NV3_PLANE_COLOR;
}

static int
nv3_clip_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method != NV3_CLIP_POINT && method != NV3_CLIP_SIZE)
        return 0;
    nv3_set_clip(d, 0, method == NV3_CLIP_POINT ? 0 : 2, data);
    return 1;
}

static int
nv3_pattern_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                   uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_PATTERN_BITMAP_SHAPE:
            *nv3_reg(d, NV3_PATTERN_SHAPE) = data & 3;
            return 1;
        case NV3_PATTERN_BITMAP_COLOR_0:
        case NV3_PATTERN_BITMAP_COLOR_1:
            {
                const nv3_color_t k                     = nv3_expand_color(d, data);
                const uint32_t    i                     = (method - NV3_PATTERN_BITMAP_COLOR_0) / 4;
                *nv3_reg(d, NV3_PATT_MONO_RGB0 + 8 * i) = (k.r << 20) | (k.g << 10) | k.b;
                *nv3_reg(d, NV3_PATT_MONO_A0 + 8 * i)   = k.a;
                return 1;
            }
        case NV3_PATTERN_BITMAP_0:
        case NV3_PATTERN_BITMAP_1:
            *nv3_reg(d, NV3_PATT_MONO_BMP0 + (method - NV3_PATTERN_BITMAP_0)) = nv3_bit_order(d, data);
            return 1;
        default:
            return 0;
    }
}

/* Method 300h: the surface's format, as SURF_FORMAT keeps it with bit 2 set. */
static int
nv3_surface_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                   uint32_t data)
{
    const uint32_t s = (nv3_context(d) >> 16) & 3;

    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_SURFACE_FORMAT:
            {
                uint32_t f = 1;
                if (data & 1)
                    f = 0;
                if (!(data & 0x10000))
                    f = 2;
                if (!(data & 0x1000000))
                    f = 3;
                uint32_t *format = nv3_reg(d, NV3_SURF_FORMAT);
                *format          = (*format & ~(0xfu << (4 * s))) | ((f | 4) << (4 * s));
                return 1;
            }
        case NV3_SURFACE_PITCH:
            *nv3_reg(d, NV3_SURF_PITCH + 4 * s) = data & 0x1ff0;
            return 1;
        case NV3_SURFACE_OFFSET:
            *nv3_reg(d, NV3_SURF_OFFSET + 4 * s) = data & d->chip->surface_offset_mask;
            return 1;
        default:
            return 0;
    }
}

/* The solid classes */

static void
nv3_solid_color(nv_t *d, uint32_t data)
{
    *nv3_reg(d, NV3_MISC32_0) = data;
    nv3_set_valid(d, NV3_VALID_COLOR);
}

/* The vertex index, XY_MISC_0 bits 31:28 (envytools' vtxid, nvhw pgraph_bump_vtxid): the slot the next vertex of a
   line or triangle object takes, stepped by every vertex, 0 and 1 for lines and 0 to 2 for triangles. With it in a
   register the RM saves per channel, a polyline or mesh goes on after another channel drew. VALID bits 4-6 and 12-14
   mark the slots that hold a vertex, as envytools sets them for every vertex of those classes. */
static unsigned
nv3_vtxid(const nv_t *d)
{
    return nv3_get(d, NV3_XY_MISC_0) >> 28;
}

static void
nv3_bump_vtxid(nv_t *d, unsigned slots)
{
    unsigned id                = nv3_vtxid(d) + 1;
    id                         = slots == 2 ? id & 1 : id == slots ? 0
                                                                   : id & 15;
    *nv3_reg(d, NV3_XY_MISC_0) = (nv3_get(d, NV3_XY_MISC_0) & 0x0fffffffu) | (id << 28);
}

/* The first vertex of a line, triangle or mesh: the vertex index and the slots start over. */
static void
nv3_first_vertex(nv_t *d)
{
    *nv3_reg(d, NV3_VALID) &= ~0xffffu;
    *nv3_reg(d, NV3_VALID) |= NV3_VALID_FIRST;
    *nv3_reg(d, NV3_XY_MISC_0) &= 0x0fffffffu;
}

enum {
    NV3_PART_X  = 1,
    NV3_PART_Y  = 2,
    NV3_PART_XY = 3
};

/* A vertex of a line or triangle object, or its X or Y (envytools hwtest MthdVtxXy, MthdVtxX32, MthdVtxY32): a first
   one starts over; it takes the slot the vertex index names, and its Y steps the index. VALID: the slot's X and Y
   bits (0-3, 8-11) unless it is a polyline or mesh vertex, its held-vertex bits (4-7, 12-15) always; a polyline or
   mesh vertex while X or Y bits are set clears bit 21, so it does not draw from half a pair. The slot it took. */
static unsigned
nv3_line_vertex(nv_t *d, unsigned parts, int first, int poly, int32_t x, int32_t y, unsigned slots)
{
    if (first)
        nv3_first_vertex(d);
    const unsigned slot = nv3_vtxid(d) & 3;
    nv3_point_t    p    = nv3_vertex(d, slot);
    if (poly && (nv3_get(d, NV3_VALID) & 0xf0f))
        *nv3_reg(d, NV3_VALID) &= ~NV3_VALID_FIRST;
    if (parts & NV3_PART_X) {
        p.x = x;
        nv3_set_valid(d, (poly ? 0 : 1u << slot) | (0x10u << slot));
    }
    if (parts & NV3_PART_Y) {
        p.y = y;
        nv3_set_valid(d, (poly ? 0 : 0x100u << slot) | (0x1000u << slot));
        nv3_bump_vtxid(d, slots);
    }
    nv3_set_vertex(d, slot, p.x, p.y);
    return slot;
}

static int
nv3_rect_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method == NV3_RECT_COLOR) {
        nv3_solid_color(d, data);
        return 1;
    }
    if (method < NV3_RECT_RECTANGLE || method >= NV3_RECT_RECTANGLE_END)
        return 0;
    if (!(method & 4)) {
        nv3_set_vertex(d, 0, nv3_s16(data), nv3_s16(data >> 16));
        nv3_set_valid(d, 0x101);
        return 1;
    }
    const nv3_point_t p = nv3_vertex(d, 0), q = nv3_set_corner(d, 1, data);
    nv3_set_valid(d, 0x202);
    if (nv3_prep_draw(d, 0x10203, 0, 0x20ffff))
        nv3_fill_rect(d, p.x, p.y, q.x, q.y, nv3_clip_bounds(d, 0));
    return 1;
}

static int
nv3_point_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                 uint32_t data)
{
    int draw = 0;

    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method == NV3_POINT_COLOR) {
        nv3_solid_color(d, data);
        return 1;
    }
    if (method >= NV3_POINT_POINT && method < NV3_POINT_POINT32) {
        nv3_set_vertex(d, 0, nv3_s16(data), nv3_s16(data >> 16));
        nv3_set_valid(d, 0x101);
        draw = 1;
    } else if (method >= NV3_POINT_POINT32 && method < NV3_POINT_CPOINT) {
        nv3_point_t p = nv3_vertex(d, 0);
        if (method & 4)
            p.y = (int32_t) data;
        else
            p.x = (int32_t) data;
        nv3_set_vertex(d, 0, p.x, p.y);
        nv3_set_valid(d, (method & 4) ? 0x100 : 0x1);
        draw = (method & 4) != 0;
    } else if (method >= NV3_POINT_CPOINT && method < NV3_POINT_CPOINT_END) {
        if (!(method & 4))
            nv3_solid_color(d, data);
        else {
            nv3_set_vertex(d, 0, nv3_s16(data), nv3_s16(data >> 16));
            nv3_set_valid(d, 0x101);
            draw = 1;
        }
    } else
        return 0;
    if (draw && nv3_prep_draw(d, 0x010101, 0, 0x20ffff)) {
        const nv3_point_t p = nv3_vertex(d, 0);
        nv3_charge_2d(d, 1, 0);
        nv3_draw_pixel(d, p.x, p.y, nv3_get(d, NV3_MISC32_0), nv3_clip_bounds(d, 0));
    }
    return 1;
}

/* Draws the line of a LINE or LINE32 pair; its X and Y bits go, the slots stay held, so a polyline goes on from its
   end. */
static void
nv3_line_pair(nv_t *d, int lin)
{
    if (nv3_prep_draw(d, 0x210303, 0, 0x0f0f))
        nv3_draw_line(d, nv3_vertex(d, 0), nv3_vertex(d, 1), lin);
}

/* A polyline point draws from the other slot's vertex, whose held bits it then clears (envytools nvhw
   pgraph_prep_draw): a point needs a pair or a point before it, else PGRAPH raises its missing-data interrupt. */
static void
nv3_polyline_point(nv_t *d, unsigned slot, int lin)
{
    const unsigned other = nv3_vtxid(d) & 1;
    if (nv3_prep_draw(d, 0x213030, 0, 0x1010u << other))
        nv3_draw_line(d, nv3_vertex(d, other), nv3_vertex(d, slot), lin);
}

static int
nv3_line_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    const int lin = cls->id == NV3_CLASS_LIN;

    (void) channel;
    (void) subchannel;
    if (method == NV3_LINE_COLOR) {
        nv3_solid_color(d, data);
        return 1;
    }
    if (method >= NV3_LINE_LINE && method < NV3_LINE_LINE32) {
        const int end = (method & 4) != 0;
        nv3_line_vertex(d, NV3_PART_XY, !end, 0, nv3_s16(data), nv3_s16(data >> 16), 2);
        if (end)
            nv3_line_pair(d, lin);
        return 1;
    }
    if (method >= NV3_LINE_LINE32 && method < NV3_LINE_POLYLINE) {
        const unsigned which = (method >> 2) & 3;
        nv3_line_vertex(d, (which & 1) ? NV3_PART_Y : NV3_PART_X, !which, 0, (int32_t) data, (int32_t) data, 2);
        if (which == 3)
            nv3_line_pair(d, lin);
        return 1;
    }
    if (method < NV3_LINE_POLYLINE || method >= NV3_LINE_CPOLYLINE_END)
        return 0;
    unsigned slot;
    if (method < NV3_LINE_POLYLINE32)
        slot = nv3_line_vertex(d, NV3_PART_XY, 0, 1, nv3_s16(data), nv3_s16(data >> 16), 2);
    else if (method < NV3_LINE_CPOLYLINE) {
        const int y = (method & 4) != 0;
        slot        = nv3_line_vertex(d, y ? NV3_PART_Y : NV3_PART_X, 0, 1, (int32_t) data, (int32_t) data, 2);
        if (!y)
            return 1;
    } else {
        if (!(method & 4)) {
            nv3_solid_color(d, data);
            return 1;
        }
        slot = nv3_line_vertex(d, NV3_PART_XY, 0, 1, nv3_s16(data), nv3_s16(data >> 16), 2);
    }
    nv3_polyline_point(d, slot, lin);
    return 1;
}

static void
nv3_triangle_draw(nv_t *d, uint32_t required, uint32_t clear)
{
    if (nv3_prep_draw(d, required, 0, clear))
        nv3_draw_triangle(d, nv3_vertex(d, 0), nv3_vertex(d, 1), nv3_vertex(d, 2));
}

static int
nv3_triangle_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                    uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method == NV3_TRI_COLOR) {
        nv3_solid_color(d, data);
        return 1;
    }
    if (method >= NV3_TRI_TRIANGLE && method < NV3_TRI_TRIANGLE_END) {
        const unsigned k = (method - NV3_TRI_TRIANGLE) / 4;
        nv3_line_vertex(d, NV3_PART_XY, !k, 0, nv3_s16(data), nv3_s16(data >> 16), 3);
        if (k == 2)
            nv3_triangle_draw(d, 0x210707, 0x0f0f);
        return 1;
    }
    if (method >= NV3_TRI_TRIANGLE32 && method < NV3_TRI_TRIANGLE32_END) {
        const unsigned k    = (method - NV3_TRI_TRIANGLE32) / 8;
        const int      is_y = (method & 4) != 0;
        nv3_line_vertex(d, is_y ? NV3_PART_Y : NV3_PART_X, !k && !is_y, 0, (int32_t) data, (int32_t) data, 3);
        if (k == 2 && is_y)
            nv3_triangle_draw(d, 0x210707, 0x0f0f);
        return 1;
    }
    if (method >= NV3_TRI_CTRIANGLE && method < NV3_TRI_CTRIMESH) {
        const unsigned k = (method >> 2) & 3;
        if (!k) {
            nv3_solid_color(d, data);
            return 1;
        }
        nv3_line_vertex(d, NV3_PART_XY, k == 1, 0, nv3_s16(data), nv3_s16(data >> 16), 3);
        if (k == 3)
            nv3_triangle_draw(d, 0x210707, 0x0f0f);
        return 1;
    }
    if (method >= NV3_TRI_TRIMESH && method < NV3_TRI_TRIMESH32)
        nv3_line_vertex(d, NV3_PART_XY, 0, 1, nv3_s16(data), nv3_s16(data >> 16), 3);
    else if (method >= NV3_TRI_TRIMESH32 && method < NV3_TRI_CTRIANGLE) {
        const int y = (method & 4) != 0;
        nv3_line_vertex(d, y ? NV3_PART_Y : NV3_PART_X, 0, 1, (int32_t) data, (int32_t) data, 3);
        if (!y)
            return 1;
    } else if (method >= NV3_TRI_CTRIMESH && method < NV3_TRI_CTRIMESH_END) {
        if (!(method & 4)) {
            nv3_solid_color(d, data);
            return 1;
        }
        nv3_line_vertex(d, NV3_PART_XY, 0, 1, nv3_s16(data), nv3_s16(data >> 16), 3);
    } else
        return 0;
    // A mesh vertex replaces the oldest of the three and draws; then the next oldest's held bits go (envytools nvhw
    // pgraph_prep_draw), so a mesh needs a triangle or two vertices before it, else the missing-data interrupt.
    nv3_triangle_draw(d, 0x217070, 0x1010u << (nv3_vtxid(d) & 3));
    return 1;
}

/* The bitmap colour 0 of GDI type E and BITMAP, which PGRAPH keeps only as BITMAP_COLOR_0: A1R10G10B10 of the
   colour in the object's format (envytools hwtest MthdBitmapColor0, nvhw pgraph_to_a1r10g10b10). */
static void
nv3_color0(nv_t *d, uint32_t data)
{
    *nv3_reg(d, NV3_BITMAP_COLOR_0) = nv3_color_register(d, data);
    nv3_set_valid(d, 1u << 17);
}

static int
nv3_gdi_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method == NV3_GDI_COLOR1_A || method == NV3_GDI_COLOR1_B) {
        nv3_solid_color(d, data);
        return 1;
    }
    if (method >= NV3_GDI_UNCLIPPED_RECTANGLE_POINT && method < NV3_GDI_UNCLIPPED_RECTANGLE_END) {
        // Type A: unclipped rectangles, X and W in the high half.
        if (!(method & 4)) {
            nv3_set_vertex(d, 0, nv3_s16(data >> 16), nv3_s16(data));
            nv3_set_valid(d, 0x101);
            return 1;
        }
        const nv3_point_t p  = nv3_vertex(d, 0);
        const int32_t     x1 = nv3_saturating_add(p.x, (int32_t) (data >> 16));
        const int32_t     y1 = nv3_saturating_add(p.y, (int32_t) (data & 0xffff));
        nv3_set_vertex(d, 1, x1, y1);
        nv3_set_valid(d, 0x202);
        if (nv3_prep_draw(d, 0x10203, 1, 0x303 | NV3_VALID_FIRST))
            nv3_fill_rect(d, p.x, p.y, x1, y1, nv3_clip_bounds(d, 1));
        return 1;
    }
    if (method == NV3_GDI_CLIP_POINT0_B || method == NV3_GDI_CLIP_POINT1_B || method == NV3_GDI_CLIP_C_POINT0
        || method == NV3_GDI_CLIP_C_POINT1 || method == NV3_GDI_CLIP_D_POINT0 || method == NV3_GDI_CLIP_D_POINT1
        || method == NV3_GDI_CLIP_E_POINT0 || method == NV3_GDI_CLIP_E_POINT1) {
        const int top_left = method == NV3_GDI_CLIP_POINT0_B || method == NV3_GDI_CLIP_C_POINT0
            || method == NV3_GDI_CLIP_D_POINT0 || method == NV3_GDI_CLIP_E_POINT0;
        nv3_set_clip(d, 1, top_left ? 0 : 1, data);
        return 1;
    }
    if (method >= NV3_GDI_CLIPPED_RECTANGLE_POINT_0 && method < NV3_GDI_CLIPPED_RECTANGLE_END) {
        // Type B: rectangles from two corners, clipped.
        if (!(method & 4)) {
            nv3_set_vertex(d, 0, nv3_s16(data), nv3_s16(data >> 16));
            nv3_set_valid(d, 0x101);
            return 1;
        }
        nv3_set_vertex(d, 1, nv3_s16(data), nv3_s16(data >> 16));
        nv3_set_valid(d, 0x202);
        if (nv3_prep_draw(d, 0x10203 | NV3_VALID_OCLIP, 0, 0x303 | NV3_VALID_FIRST)) {
            const nv3_point_t p = nv3_vertex(d, 0), q = nv3_vertex(d, 1);
            nv3_fill_rect(d, p.x, p.y, q.x, q.y, nv3_clip_bounds(d, 0));
        }
        return 1;
    }
    switch (method) {
        case NV3_GDI_COLOR1_C:
        case NV3_GDI_COLOR1_D:
        case NV3_GDI_COLOR1_E:
            *nv3_reg(d, NV3_MISC32_1) = data;
            return 1;
        case NV3_GDI_COLOR0_E:
            nv3_color0(d, data);
            return 1;
        case NV3_GDI_SIZE_C:
            nv3_set_size_in(d, data, 1);
            return 1;
        case NV3_GDI_SIZE_IN_D:
        case NV3_GDI_SIZE_IN_E:
            nv3_set_size_in(d, data, 0);
            return 1;
        case NV3_GDI_SIZE_OUT_D:
        case NV3_GDI_SIZE_OUT_E:
            nv3_set_size_out(d, data);
            return 1;
        case NV3_GDI_POINT_C:
        case NV3_GDI_POINT_D:
        case NV3_GDI_POINT_E:
            nv3_set_vertex(d, 4, nv3_s16(data), nv3_s16(data >> 16));
            nv3_start_image(d, nv3_prep_draw(d, 0, 0, 0));
            return 1;
        default:
            break;
    }
    if ((method >= NV3_GDI_MONOCHROME_COLOR1_C && method < NV3_GDI_MONOCHROME_COLOR1_C_END)
        || (method >= NV3_GDI_MONOCHROME_COLOR1_D && method < NV3_GDI_MONOCHROME_COLOR1_D_END)) {
        nv3_image_data(d, data, NV3_IMAGE_MONO_TRANSPARENT);
        return 1;
    }
    if (method >= NV3_GDI_MONOCHROME_COLOR01_E && method < NV3_GDI_MONOCHROME_COLOR01_E_END) {
        nv3_image_data(d, data, NV3_IMAGE_MONO_OPAQUE);
        return 1;
    }
    return 0;
}

static int
nv3_blit_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_BLIT_POINT_IN:
            nv3_set_vertex(d, 0, nv3_s16(data), nv3_s16(data >> 16));
            nv3_set_valid(d, 0x1);
            return 1;
        case NV3_BLIT_POINT_OUT:
            nv3_set_vertex(d, 1, nv3_s16(data), nv3_s16(data >> 16));
            nv3_set_valid(d, 0x2);
            return 1;
        case NV3_BLIT_SIZE:
            *nv3_reg(d, NV3_VTX_X + 4 * 2) = data;
            if (nv3_prep_draw(d, 0x3, 0, 0x20ffff))
                nv3_blit(d);
            return 1;
        default:
            return 0;
    }
}

/* IFC and BITMAP: the point, the size drawn and the size sent, then the pixels or bits. */
static int
nv3_image_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                 uint32_t data)
{
    const int      ifc   = cls->id == NV3_CLASS_IFC;
    const uint32_t point = ifc ? NV3_IFC_POINT : NV3_BITMAP_POINT;

    (void) channel;
    (void) subchannel;
    if (method == point) {
        nv3_set_vertex(d, 4, nv3_s16(data), nv3_s16(data >> 16));
        return 1;
    }
    if (method == point + 4) {
        nv3_set_size_out(d, data);
        return 1;
    }
    if (method == point + 8) {
        nv3_set_size_in(d, data, 0);
        nv3_start_image(d, nv3_prep_draw(d, 0, 0, 0));
        return 1;
    }
    if (!ifc && method == NV3_BITMAP_COLOR0) {
        nv3_color0(d, data);
        return 1;
    }
    if (!ifc && method == NV3_BITMAP_COLOR1) {
        *nv3_reg(d, NV3_MISC32_1) = data;
        return 1;
    }
    if (method >= (ifc ? NV3_IFC_COLOR : NV3_BITMAP_BITMAP)
        && method < (ifc ? NV3_IFC_COLOR_END : NV3_BITMAP_BITMAP_END)) {
        nv3_image_data(d, data, ifc ? NV3_IMAGE_COLOR : NV3_IMAGE_MONO_OPAQUE);
        return 1;
    }
    return 0;
}

static int
nv3_sifc_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_SIFC_SIZE_IN:
            nv3_set_size_in(d, data, 0);
            return 1;
        case NV3_SIFC_DX_DU:
            *nv3_reg(d, NV3_VTX_X + 4 * 5) = data;
            return 1;
        case NV3_SIFC_DY_DV:
            *nv3_reg(d, NV3_VTX_Y + 4 * 5) = data;
            return 1;
        case NV3_SIFC_CLIP_POINT:
            nv3_set_clip(d, 1, 0, data);
            return 1;
        case NV3_SIFC_CLIP_SIZE:
            nv3_set_clip(d, 1, 2, data);
            return 1;
        case NV3_SIFC_POINT12D4:
            // The 12.4 point shifted up to 12.20 (envytools' MthdSifcXy).
            *nv3_reg(d, NV3_VTX_X + 4 * 4) = data << 16;
            *nv3_reg(d, NV3_VTX_Y + 4 * 4) = data & 0xffff0000u;
            nv3_start_image(d, nv3_prep_draw(d, 0, 0, 0));
            return 1;
        default:
            if (method >= NV3_SIFC_COLOR && method < NV3_SIFC_COLOR_END) {
                nv3_image_data(d, data, NV3_IMAGE_STRETCHED);
                return 1;
            }
            return 0;
    }
}

/* Memory: DMA objects read and written in runs that stay inside a page. */

/* The bytes [offset, offset + size) of a DMA object into `dest`, those it faults on 0. */
void
nv3_dma_read(nv_t *d, const nv3_dma_t *dma, uint32_t offset, uint8_t *dest, uint32_t size)
{
    for (uint32_t done = 0; done < size;) {
        uint32_t address;
        int      vram;
        if (!nv3_dma_translate(d, dma, offset + done, 0, &address, &vram)) {
            dest[done++] = 0;
            continue;
        }
        const uint32_t adjusted = offset + done + (dma->flags & 0xfff);
        uint32_t       count    = MIN(size - done, 0x1000 - (adjusted & 0xfff));
        count                   = (uint32_t) MIN((uint64_t) count, (uint64_t) dma->limit - (offset + done) + 1);
        if (vram)
            nv3_vram_read(d, address, dest + done, count);
        else
            nv_dma_bus_read(d, address, dest + done, count);
        done += count;
    }
}

/* SIFM's parameters, in the PGRAPH registers the chip keeps them in (envytools' hwtest): the output's X in VTX_X[0],
   its far X in VTX_X[1], its Y in VTX_Y[4] and its height in VTX_Y[1]; the steps in MISC32_0 and VTX_Y[3]; the source
   size in MISC24_1 at 11 bits each, its pitch in DMA_PITCH, its planes in the DMA offsets and its point in MISC32_1.
   The resource manager's channel switch saves and restores them with the rest of PGRAPH. */
typedef struct {
    int      ox, oy, ow, oh, sw, sh;
    int64_t  du, dv, u0, v0;
    uint32_t pitch, offset[3];
} nv3_sifm_t;

static nv3_sifm_t
nv3_sifm(const nv_t *d)
{
    const int32_t  x     = (int32_t) nv3_get(d, NV3_VTX_X);
    const uint32_t size  = nv3_get(d, NV3_MISC24_1);
    const uint32_t point = nv3_get(d, NV3_MISC32_1);

    return (nv3_sifm_t) {
        .ox     = x,
        .oy     = (int32_t) nv3_get(d, NV3_VTX_Y + 4 * 4),
        .ow     = (int32_t) nv3_get(d, NV3_VTX_X + 4) - x,
        .oh     = (int32_t) nv3_get(d, NV3_VTX_Y + 4),
        .sw     = (int) (size & 0x7ff),
        .sh     = (int) ((size >> 11) & 0x7ff),
        .du     = (int32_t) nv3_get(d, NV3_MISC32_0),
        .dv     = (int32_t) nv3_get(d, NV3_VTX_Y + 4 * 3),
        .u0     = (int64_t) nv3_s16(point) * 0x10000,
        .v0     = (int64_t) nv3_s16(point >> 16) * 0x10000,
        .pitch  = nv3_get(d, NV3_DMA_PITCH) & 0x1fff,
        .offset = { nv3_get(d, NV3_DMA_OFFSET), nv3_get(d, NV3_DMA_OFFSET + 0x10), nv3_get(d, NV3_DMA_OFFSET + 0x20) }
    };
}

/* SIFM: a scaled image read through the object's DMA, or three planes of 4:2:0 YUV, each pixel the texel at its
   steps held to the image. */
static void
nv3_scaled_from_memory(nv_t *d)
{
    const nv3_sifm_t   t      = nv3_sifm(d);
    const nv3_dma_t    dma    = nv3_dma_object(d, nv3_get(d, NV3_CTX_SWITCH_B));
    const nv_2d_rect_t bounds = nv3_clip_bounds(d, 0);
    const int          ox = t.ox, oy = t.oy, ow = t.ow, oh = t.oh, sw = t.sw, sh = t.sh;
    const int          yuv   = (nv3_context(d) & 7) == 7;
    const unsigned     bytes = yuv ? 1 : nv3_bytes_in(d);
    const int64_t      du = t.du, dv = t.dv, u0 = t.u0, v0 = t.v0;
    int                visible = 1, whole = 1;
    nv3_draw_t         draw;

    if (sw <= 0 || sh <= 0)
        return;
    const int x0 = MAX(ox, bounds.left), x1 = MIN(ox + ow, bounds.right);
    const int y0 = MAX(oy, bounds.top), y1 = MIN(oy + oh, bounds.bottom);
    nv3_charge_2d(d, (uint64_t) MAX(0, x1 - x0) * MAX(0, y1 - y0), yuv ? 3 : bytes);
    if (x0 >= x1 || y0 >= y1)
        return;

    // The texels the pixels sample, read once each into a grid of those they reach.
    int *columns = malloc((size_t) (x1 - x0) * sizeof(int)), *rows = malloc((size_t) (y1 - y0) * sizeof(int));
    if (!columns || !rows) {
        free(columns);
        free(rows);
        return;
    }
    int su0 = sw, su1 = 0, sv0 = sh, sv1 = 0;
    for (int x = x0; x < x1; x++) {
        columns[x - x0] = (int) MIN(MAX((u0 + du * (x - ox)) >> 20, 0), sw - 1);
        su0             = MIN(su0, columns[x - x0]);
        su1             = MAX(su1, columns[x - x0]);
    }
    for (int y = y0; y < y1; y++) {
        rows[y - y0] = (int) MIN(MAX((v0 + dv * (y - oy)) >> 20, 0), sh - 1);
        sv0          = MIN(sv0, rows[y - y0]);
        sv1          = MAX(sv1, rows[y - y0]);
    }
    su0 &= ~1;
    sv0 &= ~1;
    const unsigned width = (unsigned) (su1 - su0 + 1), height = (unsigned) (sv1 - sv0 + 1);
    const unsigned c_width = width / 2 + 1, c_height = height / 2 + 1;
    const size_t   texels = (size_t) width * height;
    const size_t   chroma = yuv ? (size_t) c_width * c_height : 0;
    uint32_t      *values = calloc(texels, sizeof(*values));
    uint8_t       *seen   = calloc(1, texels + chroma);
    uint8_t       *planes = calloc(1, texels * 4 + 2 * chroma);
    if (!values || !seen || !planes) {
        free(values);
        free(seen);
        free(planes);
        free(columns);
        free(rows);
        return;
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const int    su = columns[x - x0], sv = rows[y - y0];
            const size_t at = (size_t) (sv - sv0) * width + (su - su0);
            if (!seen[at]) {
                uint8_t texel[4] = { 0 };
                seen[at]         = 1;
                nv3_dma_read(d, &dma, t.offset[0] + (uint32_t) sv * t.pitch + (uint32_t) su * bytes,
                             texel, bytes);
                values[at] = (uint32_t) texel[0] | ((uint32_t) texel[1] << 8) | ((uint32_t) texel[2] << 16) | ((uint32_t) texel[3] << 24);
            }
            if (yuv) {
                const size_t c = (size_t) (sv / 2 - sv0 / 2) * c_width + (su / 2 - su0 / 2);
                if (!seen[texels + c]) {
                    const uint32_t from = (uint32_t) (sv / 2) * (t.pitch / 2) + (uint32_t) (su / 2);
                    seen[texels + c]    = 1;
                    nv3_dma_read(d, &dma, t.offset[1] + from, planes + texels + c, 1);
                    nv3_dma_read(d, &dma, t.offset[2] + from, planes + texels + chroma + c, 1);
                }
            }
        }
    free(seen);
    // The window's texels take the bus as one transfer, as the rows NV4's scaled images read.
    nv_bus_master(d, nv3_dma_target(&dma), (uint32_t) (texels * bytes + 2 * chroma));

    if (!yuv)
        whole = nv3_image_whole(d, &visible);
    if (!whole) {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                nv3_draw_pixel(d, x, y, values[(size_t) (rows[y - y0] - sv0) * width + (columns[x - x0] - su0)],
                               bounds);
    } else if (visible && nv3_draw_setup(d, yuv ? NV3_MODE_RGB8 : nv3_expand_color(d, 0).mode, yuv ? 0xff : -1, &draw)) {
        nv_2d_pixel_t pixel = draw.pixel;
        unsigned      kind  = NV_2D_PIXELS_Y8;
        if (yuv) {
            pixel.convert = GFX3D_CONVERT_CHANNELS;
            for (size_t i = 0; i < texels; i++)
                planes[i] = (uint8_t) values[i];
        } else {
            kind = nv3_image_pixels(d, &draw, &pixel);
            nv3_pack(values, texels, nv_2d_pixel_bytes(kind), planes);
        }
        const unsigned       texel  = nv_2d_pixel_bytes(kind);
        const gfx3d_memory_t memory = { .base = planes, .size = (uint32_t) (texels * 4 + 2 * chroma) };
        for (unsigned j = 0; j < 4; j++) {
            if (!(nv3_surface_mask(d) & (1u << j)))
                continue;
            // A colour of YUV is no index: an 8-bit surface takes 0.
            if (yuv && draw.mode == NV3_MODE_Y8) {
                const nv_2d_fill_t fill = nv3_fill_of(d, j, &draw, 0);
                nv_2d_fill(d, &fill, (nv_2d_rect_t) { x0, y0, x1, y1 });
                continue;
            }
            nv_2d_resample_t resample = {
                .image  = { .surface = nv3_surface(d, j, draw.bytes),
                           .combine = { .mode = NV_2D_ROP, .rop = draw.rop, .pattern = &draw.pattern },
                           .clipped = 1,
                           .clip    = bounds,
                           .pixels  = kind,
                           .pixel   = &pixel },
                .texels = &memory,
                .pitch  = width * texel,
                .format = yuv ? GFX3D_FMT_YUV420 : nv3_pixels_format(kind),
                .filter = GFX3D_FILTER_NEAREST,
                .rect   = { ox, oy, ox + ow, oy + oh },
                .src_x  = (int) ((u0 >> 20) - su0),
                .src_y  = (int) ((v0 >> 20) - sv0),
                .x      = { (uint32_t) (u0 & 0xfffff), (uint32_t) du, 0x100000, sw - 1 - su0, 1 },
                .y      = { (uint32_t) (v0 & 0xfffff), (uint32_t) dv, 0x100000, sh - 1 - sv0, 1 },
            };
            if (yuv) {
                // ITU-R BT.601 as the chip converts: (298 (Y - 16) + c (U or V - 128) + 128) >> 8.
                resample.chroma[0] = (gfx3d_buffer_t) { .offset = (uint32_t) texels, .pitch = c_width };
                resample.chroma[1] = (gfx3d_buffer_t) { .offset = (uint32_t) (texels + chroma), .pitch = c_width };
            }
            nv_2d_resample(d, &resample);
        }
    }
    free(planes);
    free(values);
    free(columns);
    free(rows);
}

/* ITM: the source surface's rectangle at vertex 0, its size in vertex 3, to memory through the object's DMA at
   DMA_PITCH, a byte at a time as the DMA object lets it. */
static void
nv3_image_to_memory(nv_t *d)
{
    const nv3_dma_t   dma    = nv3_dma_object(d, nv3_get(d, NV3_CTX_SWITCH_B));
    const unsigned    source = (nv3_context(d) >> 16) & 3;
    const unsigned    bytes  = nv3_bytes_of(nv3_surface_format(d, source));
    const nv3_point_t p      = nv3_vertex(d, 0);
    const int         px = p.x, py = p.y;
    const int         w = (int) nv3_get(d, NV3_VTX_X + 4 * 3), h = (int) nv3_get(d, NV3_VTX_Y + 4 * 3);
    const uint32_t    pitch   = nv3_get(d, NV3_DMA_PITCH) & 0x1fff;
    const uint32_t    offset  = nv3_get(d, NV3_DMA_OFFSET);
    const unsigned    target  = nv3_dma_target(&dma);
    const int         to_vram = target == NV_DMA_TARGET_VRAM;
    const uint32_t    mask    = d->svga.vram_mask;

    nv3_pgraph_charge(d, 0, (uint64_t) w * h * bytes * (to_vram ? 2 : 1), NV3_STATUS_DMA);
    if (w <= 0 || h <= 0)
        return;
    nv_2d_copier_t *copier = nv_2d_copier_open(NV_DMA_TARGET_VRAM, target);
    if (!copier)
        return;
    for (int y = 0; y < h; y++) {
        const uint32_t row = nv3_get(d, NV3_SURF_OFFSET + 4 * source) + (uint32_t) (py + y) * nv3_get(d, NV3_SURF_PITCH + 4 * source) + (uint32_t) px * bytes;
        const uint32_t out = offset + (uint32_t) y * pitch;
        for (uint32_t done = 0; done < (uint32_t) w * bytes;) {
            uint32_t address;
            int      vram;
            if (!nv3_dma_translate(d, &dma, out + done, 1, &address, &vram)) {
                done++;
                continue;
            }
            const uint32_t from     = (row + done) & mask;
            const uint32_t adjusted = out + done + (dma.flags & 0xfff);
            uint32_t       count    = MIN((uint32_t) w * bytes - done, 0x1000 - (adjusted & 0xfff));
            count                   = (uint32_t) MIN((uint64_t) count, (uint64_t) dma.limit - (out + done) + 1);
            count                   = MIN(count, mask + 1 - from);
            if (vram)
                count = MIN(count, mask + 1 - address);
            nv_2d_copier_add(d, copier, from, address, count);
            done += count;
        }
    }
    nv_2d_copier_close(d, copier);
}

/* The address of byte `offset` through a DMA object, or of VRAM on the side of a copy that is not the object's. */
static int
nv3_copy_address(nv_t *d, const nv3_dma_t *dma, int raw, uint32_t offset, int write, uint32_t *address)
{
    int vram;

    if (raw) {
        *address = offset & d->svga.vram_mask;
        return 1;
    }
    return nv3_dma_translate(d, dma, offset, write, address, &vram);
}

/* M2MF: lines of bytes through the main DMA object, from VRAM with CTX_SWITCH_C bit 16 or into it, each byte in
   steps of the formats' increments. A fault stops the copy without its notifier. */
static void
nv3_memory_to_memory(nv_t *d)
{
    const int       from_vram = (nv3_get(d, NV3_CTX_SWITCH_C) & 0x10000) != 0;
    const nv3_dma_t dma       = nv3_dma_object(d, nv3_get(d, NV3_CTX_SWITCH_B));
    const uint32_t  length    = nv3_get(d, NV3_MISC24_0);
    const uint32_t  lines     = nv3_get(d, NV3_M2MF_LINE_COUNT);
    const uint32_t  pitch     = nv3_get(d, NV3_DMA_PITCH);
    const uint32_t  in = nv3_get(d, NV3_DMA_OFFSET), out = nv3_get(d, NV3_DMA_OFFSET + 0x10);
    const uint32_t  format   = nv3_get(d, NV3_M2MF_FORMAT);
    const uint32_t  step_in  = (format & 7) ? format & 7 : 1;
    const uint32_t  step_out = ((format >> 8) & 7) ? (format >> 8) & 7 : 1;
    const unsigned  target   = nv3_dma_target(&dma);
    const int       system   = target != NV_DMA_TARGET_VRAM;

    if (lines && length) {
        const uint64_t first = from_vram ? out : in;
        const uint64_t last  = first + (uint64_t) (lines - 1) * (from_vram ? pitch >> 16 : pitch & 0xffff) + (uint64_t) (length - 1) * (from_vram ? step_out : step_in);
        if (!dma.ok || last > dma.limit) {
            *nv3_reg(d, NV3_DMA_INTR) |= !dma.ok ? 1 : 1u << 12;
            return;
        }
    }
    nv_2d_copier_t *copier = nv_2d_copier_open(from_vram ? NV_DMA_TARGET_VRAM : target,
                                               from_vram ? target : NV_DMA_TARGET_VRAM);
    uint32_t *sources = malloc(MAX(length, 1) * sizeof(*sources));
    int       faulted = !copier || !sources;
    for (uint32_t l = 0; l < lines && !faulted; l++) {
        // A line's sources all translate before any byte is written: a fault on either side stops the copy there.
        for (uint32_t i = 0; i < length && !faulted; i++)
            faulted = !nv3_copy_address(d, &dma, from_vram, in + l * (pitch & 0xffff) + i * step_in, 0, &sources[i]);
        uint32_t run_from = 0, run_to = 0, run = 0;
        for (uint32_t i = 0; i < length && !faulted; i++) {
            uint32_t destination;
            faulted = !nv3_copy_address(d, &dma, !from_vram, out + l * (pitch >> 16) + i * step_out, 1, &destination);
            if (faulted)
                break;
            if (run && sources[i] == run_from + run && destination == run_to + run && run_to + run != 0)
                run++;
            else {
                if (run)
                    nv_2d_copier_add(d, copier, run_from, run_to, run);
                run_from = sources[i];
                run_to   = destination;
                run      = 1;
            }
        }
        if (run)
            nv_2d_copier_add(d, copier, run_from, run_to, run);
    }
    if (copier)
        nv_2d_copier_close(d, copier);
    free(sources);
    if (faulted)
        return;
    // The buffer notify, which with 328h bit 0 (write then awaken) raises DMA_INTR bit 16, not PGRAPH's NOTIFY.
    const uint32_t buffer_notify = nv3_get(d, NV3_CTX_SWITCH_C) & 0xffff;
    nv3_pgraph_charge(d, 0, (uint64_t) length * lines * (system ? 1 : 2), NV3_STATUS_M2MF | NV3_STATUS_DMA);
    nv3_pgraph_notify(d, buffer_notify ? buffer_notify : nv3_get(d, NV3_NOTIFY) & 0xffff, 0,
                      (nv3_get(d, NV3_DMA_OFFSET + 0x20) & 1) ? NV3_AWAKEN_BUFFER : NV3_AWAKEN_NONE);
}

static int
nv3_m2mf_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_M2MF_OFFSET_IN:
            *nv3_reg(d, NV3_DMA_OFFSET) = data;
            break;
        case NV3_M2MF_OFFSET_OUT:
            *nv3_reg(d, NV3_DMA_OFFSET + 0x10) = data;
            break;
        case NV3_M2MF_PITCH_IN:
            nv3_set_dma_pitch(d, data);
            break;
        case NV3_M2MF_PITCH_OUT:
            *nv3_reg(d, NV3_DMA_PITCH) = (nv3_get(d, NV3_DMA_PITCH) & 0xffff) | (data << 16);
            break;
        case NV3_M2MF_LINE_LENGTH_IN:
            *nv3_reg(d, NV3_MISC24_0) = data & 0xffffff;
            break;
        case NV3_M2MF_SET_LINE_COUNT:
            *nv3_reg(d, NV3_M2MF_LINE_COUNT) = data & 0x7ff;
            break;
        case NV3_M2MF_SET_FORMAT:
            *nv3_reg(d, NV3_M2MF_FORMAT) = data & 0x707;
            break;
        case NV3_M2MF_BUF_NOTIFY:
            *nv3_reg(d, NV3_DMA_OFFSET + 0x20) = data;
            nv3_set_valid(d, 1u << 7);
            if (nv3_prep_draw(d, 0xff, 0, 0))
                nv3_memory_to_memory(d);
            return 1;
        default:
            return 0;
    }
    nv3_set_valid(d, 1u << ((method - NV3_M2MF_OFFSET_IN) / 4));
    return 1;
}

static int
nv3_itm_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_ITM_POINT:
            nv3_set_vertex(d, 0, nv3_s16(data), nv3_s16(data >> 16));
            return 1;
        case NV3_ITM_SIZE:
            nv3_set_corner(d, 2, data);
            *nv3_reg(d, NV3_VTX_X + 4 * 3) = data & 0xffff;
            *nv3_reg(d, NV3_VTX_Y + 4 * 3) = data >> 16;
            *nv3_reg(d, NV3_MISC24_0)      = data & 0xffff;
            return 1;
        case NV3_ITM_PITCH:
            nv3_set_dma_pitch(d, data);
            return 1;
        case NV3_ITM_OFFSET:
            *nv3_reg(d, NV3_DMA_OFFSET) = data;
            if (nv3_prep_draw(d, 0, 0, 0))
                nv3_image_to_memory(d);
            return 1;
        default:
            return 0;
    }
}

static int
nv3_sifm_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    const int yuv = (nv3_context(d) & 7) == 7;

    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_SIFM_CLIP_POINT:
            nv3_set_clip(d, 1, 0, data);
            return 1;
        case NV3_SIFM_CLIP_SIZE:
            nv3_set_clip(d, 1, 2, data);
            return 1;
        case NV3_SIFM_OUT_POINT:
            *nv3_reg(d, NV3_VTX_X)         = (uint32_t) nv3_s16(data);
            *nv3_reg(d, NV3_VTX_Y + 4 * 4) = (uint32_t) nv3_s16(data >> 16);
            return 1;
        case NV3_SIFM_OUT_SIZE:
            *nv3_reg(d, NV3_VTX_X + 4) = (uint32_t) nv3_saturating_add((int32_t) nv3_get(d, NV3_VTX_X),
                                                                       (int32_t) (data & 0xffff));
            *nv3_reg(d, NV3_VTX_Y + 4) = data >> 16;
            return 1;
        case NV3_SIFM_DU_DX:
            *nv3_reg(d, NV3_MISC32_0) = data;
            return 1;
        case NV3_SIFM_DV_DY:
            *nv3_reg(d, NV3_VTX_Y + 4 * 3) = data;
            return 1;
        case NV3_SIFM_SIZE:
            *nv3_reg(d, NV3_MISC24_0) = data & 0xffff;
            *nv3_reg(d, NV3_MISC24_1) = (data & 0x7ff) | ((data >> 16) & 0x7ff) << 11;
            return 1;
        case NV3_SIFM_FORMAT:
            nv3_set_dma_pitch(d, data);
            return 1;
        case NV3_SIFM_OFFSET:
            *nv3_reg(d, NV3_DMA_OFFSET) = data;
            return 1;
        case NV3_SIFM_POINT:
            if (yuv) {
                *nv3_reg(d, NV3_DMA_OFFSET + 0x10) = data;
                return 1;
            }
            *nv3_reg(d, NV3_MISC32_1) = data;
            if (nv3_prep_draw(d, NV3_VALID_OCLIP, 0, 0))
                nv3_scaled_from_memory(d);
            return 1;
        case NV3_SIFM_OFFSET_YUV420_2:
            if (!yuv)
                return 0;
            *nv3_reg(d, NV3_DMA_OFFSET + 0x20) = data;
            return 1;
        case NV3_SIFM_POINT_YUV420:
            if (!yuv)
                return 0;
            *nv3_reg(d, NV3_MISC32_1) = data;
            if (nv3_prep_draw(d, NV3_VALID_OCLIP, 0, 0))
                nv3_scaled_from_memory(d);
            return 1;
        default:
            return 0;
    }
}

/* Z points */

/* A D3D0 comparison: 0 and 4 less or equal, 1 never, 2 less, 3 equal, 5 greater, 6 not equal, 7 greater or equal,
   8 and above always. */
static gfx3d_compare_t
nv3_compare(unsigned func)
{
    switch (func) {
        case 1:
            return GFX3D_CMP_NEVER;
        case 2:
            return GFX3D_CMP_LESS;
        case 3:
            return GFX3D_CMP_EQUAL;
        case 0:
        case 4:
            return GFX3D_CMP_LESS_EQUAL;
        case 5:
            return GFX3D_CMP_GREATER;
        case 6:
            return GFX3D_CMP_NOT_EQUAL;
        case 7:
            return GFX3D_CMP_GREATER_EQUAL;
        default:
            return GFX3D_CMP_ALWAYS;
    }
}

/* Whether a write condition of D3D0_CONFIG holds: 1 lit, 2 lit and passed, 3 passed, 4 always. */
static int
nv3_write_enable(unsigned func, int passed, int lit)
{
    switch (func) {
        case 1:
            return lit;
        case 2:
            return lit && passed;
        case 3:
            return passed;
        case 4:
            return 1;
        default:
            return 0;
    }
}

/* A point of MISC32_0's colour and MISC32_1's zeta at vertex 0: its zeta test against surface 3 and its alpha test,
   then its colour into 15 bits, blended at 4 bits by its dithered alpha or the destination, or added. */
static void
nv3_zpoint(nv_t *d)
{
    const nv3_point_t  p       = nv3_vertex(d, 0);
    const nv_2d_rect_t bounds  = nv3_clip_bounds(d, 0);
    const nv3_color_t  s       = nv3_expand_color(d, nv3_get(d, NV3_MISC32_0));
    const uint32_t     config  = nv3_get(d, NV3_D3D0_CONFIG);
    const uint32_t     alpha   = nv3_get(d, NV3_D3D0_ALPHA);
    const int          zeta_on = (nv3_context(d) >> 12) & 1;
    const unsigned     mask    = nv3_surface_mask(d);
    nv_2d_pixel_t      pixel;
    gfx3d_blit_t       reset;

    if (p.x < bounds.left || p.x >= bounds.right || p.y < bounds.top || p.y >= bounds.bottom || !nv3_cliprect_pass(d, p.x, p.y))
        return;
    nv3_charge_2d(d, 1, zeta_on ? 4 : 0);
    // The alpha test compares the colour's top byte as sent.
    if (!gfx3d_compare(nv3_compare((alpha >> 8) & 0xf), nv3_get(d, NV3_MISC32_0) >> 24, alpha & 0xff))
        return;

    memset(&pixel, 0, sizeof(pixel));
    gfx3d_blit_reset(&reset);
    pixel.format               = GFX3D_FMT_XRGB1555;
    pixel.precision            = GFX3D_BLIT_RGB10;
    pixel.dither               = ((nv3_get(d, NV3_DEBUG_3) >> 15) & 1) ? &nv3_dither : NULL;
    pixel.convert              = GFX3D_CONVERT_BYTES;
    pixel.blend                = reset.blend;
    pixel.blend.enable         = 1;
    pixel.blend.factor_bits    = 4;
    pixel.blend.at_destination = 1;
    pixel.blend.alpha_dither   = &nv3_dither;
    pixel.blend.alpha.a.source = GFX3D_SOURCE_COLOR0;
    pixel.blend.color0         = s.a << 24;
    if ((config >> 28) & 1) {
        pixel.blend.src = GFX3D_BLEND_ONE;
        pixel.blend.dst = GFX3D_BLEND_ONE;
    } else {
        // Weighed by the dithered alpha or with bit 29 the destination; bit 31 drops the source, bit 30 the
        // destination.
        const int destination = (config >> 29) & 1;
        pixel.blend.src       = ((config >> 31) & 1) ? GFX3D_BLEND_ZERO
                  : destination                      ? GFX3D_BLEND_DST_COLOR
                                                     : GFX3D_BLEND_SRC_ALPHA;
        pixel.blend.dst       = ((config >> 30) & 1) ? GFX3D_BLEND_ZERO
                  : destination                      ? GFX3D_BLEND_INV_DST_COLOR
                                                     : GFX3D_BLEND_INV_SRC_ALPHA;
    }
    pixel.depth.enable = 1;
    pixel.depth.buffer = (gfx3d_buffer_t) { .offset = nv3_get(d, NV3_SURF_OFFSET + 12),
                                            .pitch  = nv3_get(d, NV3_SURF_PITCH + 12) };
    pixel.depth.func   = zeta_on ? nv3_compare((config >> 16) & 0xf) : GFX3D_CMP_ALWAYS;
    pixel.depth.value  = (uint16_t) (nv3_get(d, NV3_MISC32_1) >> 16);
    for (unsigned k = 0; k < 4; k++)
        pixel.depth.stores[k] = (uint8_t) nv3_write_enable((config >> 24) & 7, k >> 1, k & 1);

    unsigned last = 4;
    for (unsigned j = 0; j < 4; j++)
        if (mask & (1u << j))
            last = j;
    // The zeta is written once, with the last surface's colour: every surface tests the zeta from before it, and
    // surface 3, the zeta's, takes its colour over the zeta written.
    for (unsigned j = 0; j < 4; j++) {
        if (!(mask & (1u << j)))
            continue;
        for (unsigned k = 0; k < 4; k++)
            pixel.depth.writes[k] = (uint8_t) (zeta_on && j == last && nv3_write_enable((config >> 20) & 7, k >> 1, k & 1));
        const nv_2d_fill_t fill = {
            .surface    = nv3_surface(d, j, 2),
            .color      = (s.r << 20) | (s.g << 10) | s.b,
            .combine    = { .mode = NV_2D_ROP, .rop = 0xcc },
            .past_pitch = 1,
            .pixel      = &pixel,
        };
        nv_2d_fill(d, &fill, (nv_2d_rect_t) { p.x, p.y, p.x + 1, p.y + 1 });
    }
}

static int
nv3_zpoint_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method,
                  uint32_t data)
{
    (void) cls;
    (void) channel;
    (void) subchannel;
    if (method == NV3_ZPOINT_CONFIG) {
        *nv3_reg(d, NV3_D3D0_CONFIG) = data & 0xf77fbdf3u;
        nv3_set_valid(d, 1u << 26);
        return 1;
    }
    if (method == NV3_ZPOINT_ALPHA) {
        *nv3_reg(d, NV3_D3D0_ALPHA) = data & 0xfff;
        return 1;
    }
    if (method == NV3_ZPOINT_POINT) {
        nv3_set_vertex(d, 0, (int16_t) (data & 0xffff), (int16_t) (data >> 16));
        nv3_set_valid(d, 1u << 21);
        return 1;
    }
    if (method < NV3_ZPOINT_COLOR || method >= NV3_ZPOINT_COLOR_END)
        return 0;
    if (!(method & 4)) {
        *nv3_reg(d, NV3_MISC32_0) = data;
        nv3_set_valid(d, 1u << 16);
        return 1;
    }
    *nv3_reg(d, NV3_MISC32_1) = (nv3_get(d, NV3_MISC32_1) & 0xffff) | (data & 0xffff0000u);
    if (nv3_prep_draw(d, 0x4210000, 0, 0))
        nv3_zpoint(d);
    const nv3_point_t p = nv3_vertex(d, 0);
    nv3_set_vertex(d, 0, p.x + 1, p.y);
    return 1;
}

/* No image streams in after a reset: a full one clears the registers, the image's height with them; DEBUG_0's
   leaves the vertices, so the cursor goes idle. */
void
nv3_classes_reset(nv_t *d, int full)
{
    if (!full)
        nv3_set_cursor(d, 0, NV3_IMAGE_IDLE);
}

void
nv3_classes_init(nv_t *d)
{
    (void) d;
    for (unsigned c = 0; c < 4; c++)
        for (unsigned f = 0; f < 8; f++)
            for (unsigned y = 0; y < 16; y++) {
                uint16_t row = 0;
                for (unsigned x = 0; x < 16; x++)
                    row |= (uint16_t) (nv3_dither_bit(f, (int) x, (int) y, c == 2) << x);
                nv3_dither.pattern[c][f][y] = row;
            }
}

#define NV3_CLASS(name, class_id, fn) const nv_class_t name = { .id = class_id, .method = fn }

NV3_CLASS(nv3_beta_class, NV3_CLASS_BETA, nv3_beta_method);
NV3_CLASS(nv3_rop_class, NV3_CLASS_ROP, nv3_rop_method);
NV3_CLASS(nv3_chroma_class, NV3_CLASS_CHROMA, nv3_chroma_method);
NV3_CLASS(nv3_plane_class, NV3_CLASS_PLANE, nv3_plane_method);
NV3_CLASS(nv3_clip_class, NV3_CLASS_CLIP, nv3_clip_method);
NV3_CLASS(nv3_pattern_class, NV3_CLASS_PATTERN, nv3_pattern_method);
NV3_CLASS(nv3_rect_class, NV3_CLASS_RECT, nv3_rect_method);
NV3_CLASS(nv3_point_class, NV3_CLASS_POINT, nv3_point_method);
NV3_CLASS(nv3_line_class, NV3_CLASS_LINE, nv3_line_method);
NV3_CLASS(nv3_lin_class, NV3_CLASS_LIN, nv3_line_method);
NV3_CLASS(nv3_triangle_class, NV3_CLASS_TRI, nv3_triangle_method);
NV3_CLASS(nv3_gdi_class, NV3_CLASS_GDI, nv3_gdi_method);
NV3_CLASS(nv3_m2mf_class, NV3_CLASS_M2MF, nv3_m2mf_method);
NV3_CLASS(nv3_sifm_class, NV3_CLASS_SIFM, nv3_sifm_method);
NV3_CLASS(nv3_blit_class, NV3_CLASS_BLIT, nv3_blit_method);
NV3_CLASS(nv3_ifc_class, NV3_CLASS_IFC, nv3_image_method);
NV3_CLASS(nv3_bitmap_class, NV3_CLASS_BITMAP, nv3_image_method);
NV3_CLASS(nv3_itm_class, NV3_CLASS_ITM, nv3_itm_method);
NV3_CLASS(nv3_sifc_class, NV3_CLASS_SIFC, nv3_sifc_method);
NV3_CLASS(nv3_zpoint_class, NV3_CLASS_ZPOINT, nv3_zpoint_method);
NV3_CLASS(nv3_surface_class, NV3_CLASS_SURFACE, nv3_surface_method);
