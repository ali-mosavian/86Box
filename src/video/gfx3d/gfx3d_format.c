/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: pixel formats and comparisons.
 *
 *          L6V5U5's layout is Direct3D's [1].
 *
 *          Relevant literature:
 *
 *          [1] Microsoft, Direct3D 9 documentation, "D3DFORMAT"
 *              (D3DFMT_L6V5U5).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include "gfx3d_internal.h"

static inline uint32_t
expand3(uint32_t v)
{
    return (v << 5) | (v << 2) | (v >> 1);
}

static inline uint32_t
expand5(uint32_t v)
{
    return (v << 3) | (v >> 2);
}

static inline uint32_t
expand6(uint32_t v)
{
    return (v << 2) | (v >> 4);
}

static inline uint32_t
argb(uint32_t a, uint32_t r, uint32_t g, uint32_t b)
{
    return (a << 24) | (r << 16) | (g << 8) | b;
}

unsigned int
gfx3d_bytes_per_pixel(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_RGB332:
        case GFX3D_FMT_CI8:
        case GFX3D_FMT_AI44:
        case GFX3D_FMT_A8:
        case GFX3D_FMT_Y8:
        case GFX3D_FMT_I8:
        case GFX3D_FMT_YUV420: /* its Y */
        case GFX3D_FMT_YUV410:
        case GFX3D_FMT_YUV_PLANAR:
        case GFX3D_FMT_R8:
        case GFX3D_FMT_B8:
            return 1;
        case GFX3D_FMT_AI88:
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_XRGB1555:
        case GFX3D_FMT_RGB565:
        case GFX3D_FMT_ARGB4444:
        case GFX3D_FMT_YUYV:
        case GFX3D_FMT_UYVY:
        case GFX3D_FMT_Y16:
        case GFX3D_FMT_DUDV88:
        case GFX3D_FMT_G8B8:
        case GFX3D_FMT_L6V5U5:
            return 2;
        case GFX3D_FMT_RGB888:
            return 3;
        case GFX3D_FMT_ARGB8888:
        case GFX3D_FMT_XRGB8888:
        case GFX3D_FMT_AYUV8888:
        case GFX3D_FMT_XRGB8888_LOW2:
        case GFX3D_FMT_ARGB2101010:
        case GFX3D_FMT_RGBA8888:
            return 4;
        default:
            return 0;
    }
}

uint32_t
gfx3d_pack_color(gfx3d_format_t format, uint32_t color)
{
    const uint32_t a = color >> 24;
    const uint32_t r = (color >> 16) & 0xff;
    const uint32_t g = (color >> 8) & 0xff;
    const uint32_t b = color & 0xff;

    switch (format) {
        case GFX3D_FMT_RGB332:
            return (r & 0xe0) | ((g >> 3) & 0x1c) | (b >> 6);
        case GFX3D_FMT_ARGB1555:
            return ((a >> 7) << 15) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        case GFX3D_FMT_XRGB1555:
            return ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        case GFX3D_FMT_RGB565:
            return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
        case GFX3D_FMT_ARGB4444:
            return ((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4);
        case GFX3D_FMT_RGB888:
        case GFX3D_FMT_XRGB8888:
        case GFX3D_FMT_XRGB8888_LOW2:
            return color & 0xffffff;
        case GFX3D_FMT_ARGB8888:
            return color;
        case GFX3D_FMT_RGBA8888:
            return (color << 8) | a;
        case GFX3D_FMT_ARGB2101010:
            return ((a >> 6) << 30) | (r << 22) | (g << 12) | (b << 2);
        case GFX3D_FMT_AI44:
            return ((a >> 4) << 4) | (r >> 4);
        case GFX3D_FMT_A8:
            return a;
        case GFX3D_FMT_Y8:
            return (r * 77 + g * 151 + b * 28) >> 8;
        case GFX3D_FMT_Y16:
            return ((r * 77 + g * 151 + b * 28) >> 8) * 0x101;
        case GFX3D_FMT_R8:
            return r;
        case GFX3D_FMT_B8:
            return b;
        case GFX3D_FMT_G8B8:
            return color & 0xffff;
        default:
            return 0;
    }
}

uint32_t
gfx3d_unpack_color(gfx3d_format_t format, uint32_t p, const uint32_t *palette)
{
    uint32_t i;

    switch (format) {
        case GFX3D_FMT_RGB332:
            return argb(0xff, expand3((p >> 5) & 7), expand3((p >> 2) & 7), (p & 3) * 0x55);
        case GFX3D_FMT_ARGB1555:
            return argb((p & 0x8000) ? 0xff : 0, expand5((p >> 10) & 31), expand5((p >> 5) & 31), expand5(p & 31));
        case GFX3D_FMT_XRGB1555:
            return argb(0xff, expand5((p >> 10) & 31), expand5((p >> 5) & 31), expand5(p & 31));
        case GFX3D_FMT_RGB565:
            return argb(0xff, expand5((p >> 11) & 31), expand6((p >> 5) & 63), expand5(p & 31));
        case GFX3D_FMT_ARGB4444:
            return argb(((p >> 12) & 15) * 17, ((p >> 8) & 15) * 17, ((p >> 4) & 15) * 17, (p & 15) * 17);
        case GFX3D_FMT_RGB888:
        case GFX3D_FMT_XRGB8888:
        case GFX3D_FMT_XRGB8888_LOW2:
            return 0xff000000 | (p & 0xffffff);
        case GFX3D_FMT_ARGB8888:
            return p;
        case GFX3D_FMT_RGBA8888:
            return (p >> 8) | (p << 24);
        case GFX3D_FMT_ARGB2101010:
            return argb((p >> 30) * 0x55, (p >> 22) & 0xff, (p >> 12) & 0xff, (p >> 2) & 0xff);
        case GFX3D_FMT_CI4:
        case GFX3D_FMT_CI8:
            return palette ? palette[p & 0xff] : argb(0xff, p & 0xff, p & 0xff, p & 0xff);
        case GFX3D_FMT_AI44:
            i = (p & 15) * 17;
            return argb(((p >> 4) & 15) * 17, i, i, i);
        case GFX3D_FMT_A8:
            return argb(p & 0xff, 0xff, 0xff, 0xff);
        case GFX3D_FMT_Y8:
            return argb(0xff, p & 0xff, p & 0xff, p & 0xff);
        case GFX3D_FMT_Y16:
            return argb(0xff, (p >> 8) & 0xff, (p >> 8) & 0xff, (p >> 8) & 0xff);
        case GFX3D_FMT_I8:
            return (p & 0xff) * 0x01010101u;
        case GFX3D_FMT_DXT1:
        case GFX3D_FMT_DXT3:
        case GFX3D_FMT_DXT5:
        case GFX3D_FMT_VQ8:
            return p; /* decoded from its block as it is fetched */
        case GFX3D_FMT_AI88:
            i = p & 0xff;
            return argb((p >> 8) & 0xff, i, i, i);
        case GFX3D_FMT_DUDV88:
            return argb(0xff, (p & 0xff) ^ 0x80, ((p >> 8) & 0xff) ^ 0x80, 0xff);
        case GFX3D_FMT_L6V5U5: /* U and V's top bits flipped, x 8: U x 8 + 128 */
            return argb(0xff, ((p & 31) ^ 16) << 3, (((p >> 5) & 31) ^ 16) << 3, expand6((p >> 10) & 63));
        case GFX3D_FMT_R8:
            return 0xff00ffff | ((p & 0xff) << 16);
        case GFX3D_FMT_B8:
            return 0xffffff00 | (p & 0xff);
        case GFX3D_FMT_G8B8:
            return 0xffff0000 | (p & 0xffff);
        default:
            return 0;
    }
}

/* r = (298 (y - 16) + 409 (v - 128) + 128) >> 8, and so on, the constants gathered into the offsets */
const gfx3d_yuv_matrix_t gfx3d_bt601 = {
    .coef   = { { 298, 0, 409 }, { 298, -100, -208 }, { 298, 516, 0 } },
    .offset = { -56992,          34784,               -70688          },
    .shift  = 8
};

const gfx3d_yuv_matrix_t *
gfx3d_yuv_matrix_of(const gfx3d_yuv_matrix_t *m)
{
    for (unsigned int c = 0; c < 3; c++)
        if (m->coef[c][0] || m->coef[c][1] || m->coef[c][2] || m->offset[c])
            return m;
    return m->shift ? m : &gfx3d_bt601;
}

uint32_t
gfx3d_yuv_argb(const gfx3d_yuv_matrix_t *m, uint32_t a, int32_t y, int32_t u, int32_t v)
{
    uint32_t out = a << 24;

    for (unsigned int c = 0; c < 3; c++) {
        const int64_t sum = (int64_t) m->coef[c][0] * y + (int64_t) m->coef[c][1] * u + (int64_t) m->coef[c][2] * v
            + m->offset[c];
        /* a negative sum shifts down to a negative channel, which clamps to 0 */
        const int64_t x = ((sum < 0) || (m->shift > 63)) ? 0 : (sum >> m->shift);

        out |= (uint32_t) ((x > 255) ? 255 : x) << (16 - 8 * c);
    }
    return out;
}

uint32_t
gfx3d_pair_luma(gfx3d_format_t format, uint32_t pair, unsigned int odd)
{
    return (pair >> (((format == GFX3D_FMT_YUYV) ? 0 : 8) + 16 * (odd & 1))) & 0xff;
}

uint32_t
gfx3d_pair_chroma(gfx3d_format_t format, uint32_t pair)
{
    const unsigned int at = (format == GFX3D_FMT_YUYV) ? 8 : 0;

    return ((pair >> at) & 0xff) | (((pair >> (at + 16)) & 0xff) << 8);
}

/* y = ((66 r + 129 g + 25 b + 128) >> 8) + 16, and so on, the offsets gathered: the inverse of gfx3d_bt601 */
const gfx3d_rgb_yuv_matrix_t gfx3d_rgb_bt601 = {
    .coef   = { { 66, 129, 25, 0 }, { -38, -74, 112, 0 }, { 112, -94, -18, 0 } },
    .offset = { 4224,               32896,              32896              },
    .shift  = 8
};

const gfx3d_rgb_yuv_matrix_t *
gfx3d_rgb_yuv_matrix_of(const gfx3d_rgb_yuv_matrix_t *m)
{
    for (unsigned int c = 0; c < 3; c++)
        if (m->coef[c][0] || m->coef[c][1] || m->coef[c][2] || m->coef[c][3] || m->offset[c])
            return m;
    return m->shift ? m : &gfx3d_rgb_bt601;
}

uint32_t
gfx3d_rgb_yuv(const gfx3d_rgb_yuv_matrix_t *m, uint32_t argb)
{
    const int64_t rgb[3] = { (argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff };
    uint32_t      out    = argb & 0xff000000;
    int64_t       y      = 0;

    for (unsigned int c = 0; c < 3; c++) {
        const int64_t sum = m->coef[c][0] * rgb[0] + m->coef[c][1] * rgb[1] + m->coef[c][2] * rgb[2]
            + (c ? (m->coef[c][3] * y) : 0) + m->offset[c];
        /* a negative sum shifts down to a negative channel, which clamps to 0 */
        const int64_t x = ((sum < 0) || (m->shift > 63)) ? 0 : (sum >> m->shift);
        const int64_t v = (x > 255) ? 255 : x;

        y = c ? y : v;
        out |= (uint32_t) v << (16 - 8 * c);
    }
    return out;
}

uint32_t
gfx3d_pair_pixel(gfx3d_format_t format, uint32_t yuv, unsigned int odd)
{
    const uint32_t y = (yuv >> 16) & 0xff;
    const uint32_t c = (odd & 1) ? (yuv & 0xff) : ((yuv >> 8) & 0xff);

    return (format == GFX3D_FMT_YUYV) ? (y | (c << 8)) : (c | (y << 8));
}

uint32_t
gfx3d_pair_color(gfx3d_format_t format, uint32_t pixel, unsigned int odd)
{
    const uint32_t y = (format == GFX3D_FMT_YUYV) ? (pixel & 0xff) : ((pixel >> 8) & 0xff);
    const uint32_t c = (format == GFX3D_FMT_YUYV) ? ((pixel >> 8) & 0xff) : (pixel & 0xff);

    return 0xff000000 | (y << 16) | ((odd & 1) ? (0x8000 | c) : ((c << 8) | 0x80));
}

int
gfx3d_format_has_alpha(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_ARGB4444:
        case GFX3D_FMT_ARGB8888:
        case GFX3D_FMT_RGBA8888:
        case GFX3D_FMT_AYUV8888:
        case GFX3D_FMT_ARGB2101010:
        case GFX3D_FMT_AI44:
        case GFX3D_FMT_A8:
        case GFX3D_FMT_I8:
        case GFX3D_FMT_AI88:
        case GFX3D_FMT_CI4:
        case GFX3D_FMT_CI8:
        case GFX3D_FMT_DXT1:
        case GFX3D_FMT_DXT3:
        case GFX3D_FMT_DXT5:
        case GFX3D_FMT_VQ8:
            return 1;
        default:
            return 0;
    }
}

uint32_t
gfx3d_dither_adds(gfx3d_format_t format, gfx3d_dither_kind_t kind, uint32_t t)
{
    unsigned int bits[3];
    uint32_t     adds = 0;

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return 0;
    for (unsigned int i = 0; i < 3; i++) {
        const uint32_t step = 256u >> bits[i];

        adds |= ((kind == GFX3D_DITHER_FIFTEENTHS) ? ((t * (step - 1) + 7) / 15) : ((t * step) >> 4)) << (16 - 8 * i);
    }
    return adds;
}

int
gfx3d_format_ten_bits(gfx3d_format_t format)
{
    return (format == GFX3D_FMT_XRGB8888_LOW2) || (format == GFX3D_FMT_ARGB2101010) || (format == GFX3D_FMT_Y16);
}

int
gfx3d_dither_bits(gfx3d_format_t format, unsigned int *r, unsigned int *g, unsigned int *b)
{
    switch (format) {
        case GFX3D_FMT_RGB565:
            *r = 5;
            *g = 6;
            *b = 5;
            return 1;
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_XRGB1555:
            *r = *g = *b = 5;
            return 1;
        case GFX3D_FMT_ARGB4444:
            *r = *g = *b = 4;
            return 1;
        case GFX3D_FMT_RGB332:
            *r = 3;
            *g = 3;
            *b = 2;
            return 1;
        default:
            return 0;
    }
}

int
gfx3d_compare(gfx3d_compare_t func, uint32_t value, uint32_t reference)
{
    switch (func) {
        case GFX3D_CMP_NEVER:
            return 0;
        case GFX3D_CMP_LESS:
            return value < reference;
        case GFX3D_CMP_EQUAL:
            return value == reference;
        case GFX3D_CMP_LESS_EQUAL:
            return value <= reference;
        case GFX3D_CMP_GREATER:
            return value > reference;
        case GFX3D_CMP_NOT_EQUAL:
            return value != reference;
        case GFX3D_CMP_GREATER_EQUAL:
            return value >= reference;
        default:
            return 1;
    }
}

uint32_t
gfx3d_zero_extend_mask(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_RGB332:
            return 0xffe0e0c0;
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_XRGB1555:
            return 0xfff8f8f8;
        case GFX3D_FMT_RGB565:
            return 0xfff8fcf8;
        case GFX3D_FMT_ARGB4444:
            return 0xf0f0f0f0;
        default:
            return 0xffffffff;
    }
}

uint32_t
gfx3d_signed_bits(gfx3d_format_t format, unsigned int channels)
{
    static const struct {
        uint32_t color; /* the top bits of red, green and blue, or of the intensity or luminance */
        uint32_t alpha;
    } top[] = {
        [GFX3D_FMT_RGB332]        = { 0x92,       0          },
        [GFX3D_FMT_ARGB1555]      = { 0x4210,     0x8000     },
        [GFX3D_FMT_XRGB1555]      = { 0x4210,     0          },
        [GFX3D_FMT_RGB565]        = { 0x8410,     0          },
        [GFX3D_FMT_ARGB4444]      = { 0x888,      0x8000     },
        [GFX3D_FMT_RGB888]        = { 0x808080,   0          },
        [GFX3D_FMT_ARGB8888]      = { 0x808080,   0x80000000 },
        [GFX3D_FMT_XRGB8888]      = { 0x808080,   0          },
        [GFX3D_FMT_AI44]          = { 0x08,       0x80       },
        [GFX3D_FMT_A8]            = { 0,          0x80       },
        [GFX3D_FMT_Y8]            = { 0x80,       0          },
        [GFX3D_FMT_I8]            = { 0x80,       0x80       }, /* one byte, colour and alpha */
        [GFX3D_FMT_AI88]          = { 0x80,       0x8000     },
        [GFX3D_FMT_XRGB8888_LOW2] = { 0x808080,   0          },
        [GFX3D_FMT_ARGB2101010]   = { 0x20080200, 0x80000000 },
        [GFX3D_FMT_Y16]           = { 0x8000,     0          },
        [GFX3D_FMT_R8]            = { 0x80,       0          },
        [GFX3D_FMT_B8]            = { 0x80,       0          },
        [GFX3D_FMT_G8B8]          = { 0x8080,     0          },
        [GFX3D_FMT_RGBA8888]      = { 0x80808000, 0x80       },
    };

    if ((size_t) format >= (sizeof(top) / sizeof(top[0])))
        return 0;
    return ((channels & GFX3D_SIGNED_RGB) ? top[format].color : 0) | ((channels & GFX3D_SIGNED_ALPHA) ? top[format].alpha : 0);
}

unsigned int
gfx3d_block_bytes(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_DXT1:
            return 8;
        case GFX3D_FMT_DXT3:
        case GFX3D_FMT_DXT5:
            return 16;
        default:
            return 0;
    }
}
