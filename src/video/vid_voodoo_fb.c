/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>
#include <wchar.h>
#include <math.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/machine.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/device.h>
#include <86box/plat.h>
#include <86box/bswap.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_dither.h>
#include <86box/vid_voodoo_regs.h>
#include <86box/vid_voodoo_render.h>
#include <86box/vid_voodoo_fb.h>

#ifdef ENABLE_VOODOO_FB_LOG
int voodoo_fb_do_log = ENABLE_VOODOO_FB_LOG;

static void
voodoo_fb_log(const char *fmt, ...)
{
    va_list ap;

    if (voodoo_fb_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define voodoo_fb_log(fmt, ...)
#endif

/* The row an LFB read reaches: reads take the Y origin from lfbMode alone,
   whatever the pixel pipeline setting (SST-1 and Voodoo2 specs, lfbMode
   bit 13); writes flip in lfb_y_origin_flip. Negative when the row is
   above the origin. */
int
voodoo_fb_read_y(const voodoo_t *voodoo, int y)
{
    if (voodoo->lfbMode & LFB_Y_ORIGIN)
        return ((voodoo->type >= VOODOO_BANSHEE) ? voodoo->y_origin_swap : (voodoo->v_disp - 1)) - y;
    return y;
}

/* lfbMode's read swaps, on the 32 bits read: words, then bytes. */
static inline uint32_t
lfb_read_swap(const voodoo_t *voodoo, uint32_t val)
{
    if (voodoo->lfbMode & LFB_READ_WORD_SWAP)
        val = (val << 16) | (val >> 16);
    if (voodoo->lfbMode & LFB_READ_BYTE_SWIZZLE)
        val = bswap32(val);
    return val;
}

uint16_t
voodoo_fb_readw(uint32_t addr, void *priv)
{
    voodoo_t *voodoo = (voodoo_t *) priv;
    int       x;
    int       y;
    uint32_t  read_addr;
    uint16_t  temp;

    if (voodoo->type >= VOODOO_BANSHEE) {
        x = addr & 0xffe;
        y = (addr >> 12) & 0x3ff;
    } else {
        x = addr & 0x7fe;
        y = (addr >> 11) & 0x3ff;
    }

    y = voodoo_fb_read_y(voodoo, y);
    if (y < 0)
        return 0xffff;

    if (SLI_ENABLED) {
        const voodoo_set_t *set = voodoo->set;

        if (y & 1)
            voodoo = set->voodoos[1];
        else
            voodoo = set->voodoos[0];

        y >>= 1;
    }

    if (voodoo->col_tiled)
        read_addr = voodoo->fb_read_offset + (x & 127) + (x >> 7) * 128 * 32 + (y & 31) * 128 + (y >> 5) * voodoo->row_width;
    else
        read_addr = voodoo->fb_read_offset + x + (y * voodoo->row_width);

    if (read_addr > voodoo->fb_mask)
        return 0xffff;
    if (voodoo->gfx3d)
        voodoo_gfx3d_cpu_access(voodoo->gfx3d, voodoo, read_addr & ~3, 4);

    if (voodoo->lfbMode & (LFB_READ_WORD_SWAP | LFB_READ_BYTE_SWIZZLE)) {
        /* The swaps work on the 32 bits holding the pixel; this is half */
        uint32_t val = lfb_read_swap(voodoo, *(uint32_t *) (&voodoo->fb_mem[read_addr & ~3 & voodoo->fb_mask]));

        return (read_addr & 2) ? (val >> 16) : (val & 0xffff);
    }

    temp = *(uint16_t *) (&voodoo->fb_mem[read_addr & voodoo->fb_mask]);

    //        voodoo_fb_log("voodoo_fb_readw : %08X %08X  %i %i  %08X %08X  %08x:%08x %i\n", addr, temp, x, y, read_addr, *(uint32_t *)(&voodoo->fb_mem[4]), cs, pc, fb_reads++);
    return temp;
}
uint32_t
voodoo_fb_readl(uint32_t addr, void *priv)
{
    voodoo_t *voodoo = (voodoo_t *) priv;
    int       x;
    int       y;
    uint32_t  read_addr;
    uint32_t  temp;

    if (voodoo->type >= VOODOO_BANSHEE) {
        x = addr & 0xffe;
        y = (addr >> 12) & 0x3ff;
    } else {
        x = addr & 0x7fe;
        y = (addr >> 11) & 0x3ff;
    }

    y = voodoo_fb_read_y(voodoo, y);
    if (y < 0)
        return 0xffffffff;

    if (SLI_ENABLED) {
        const voodoo_set_t *set = voodoo->set;

        if (y & 1)
            voodoo = set->voodoos[1];
        else
            voodoo = set->voodoos[0];

        y >>= 1;
    }

    if (voodoo->col_tiled)
        read_addr = voodoo->fb_read_offset + (x & 127) + (x >> 7) * 128 * 32 + (y & 31) * 128 + (y >> 5) * voodoo->row_width;
    else
        read_addr = voodoo->fb_read_offset + x + (y * voodoo->row_width);

    if (read_addr > voodoo->fb_mask)
        return 0xffffffff;
    if (voodoo->gfx3d)
        voodoo_gfx3d_cpu_access(voodoo->gfx3d, voodoo, read_addr, 4);

    temp = lfb_read_swap(voodoo, *(uint32_t *) (&voodoo->fb_mem[read_addr & voodoo->fb_mask]));

    //        voodoo_fb_log("voodoo_fb_readl : %08X %08x %08X  x=%i y=%i  %08X %08X  %08x:%08x %i ro=%08x rw=%i\n", addr, read_addr, temp, x, y, read_addr, *(uint32_t *)(&voodoo->fb_mem[4]), cs, pc, fb_reads++, voodoo->fb_read_offset, voodoo->row_width);
    return temp;
}

static inline uint16_t
do_dither(voodoo_params_t *params, rgba8_t col, int x, int y)
{
    int r;
    int g;
    int b;

    if (dither) {
        if (dither2x2) {
            r = dither_rb2x2[col.r][y & 1][x & 1];
            g = dither_g2x2[col.g][y & 1][x & 1];
            b = dither_rb2x2[col.b][y & 1][x & 1];
        } else {
            r = dither_rb[col.r][y & 3][x & 3];
            g = dither_g[col.g][y & 3][x & 3];
            b = dither_rb[col.b][y & 3][x & 3];
        }
    } else {
        r = col.r >> 3;
        g = col.g >> 2;
        b = col.b >> 3;
    }

    return b | (g << 5) | (r << 11);
}

static inline rgba8_t
lfb_decode_565(const voodoo_t *voodoo, uint16_t val)
{
    /*RGB565 has no alpha, so ABGR/BGRA and ARGB/RGBA only differ in R/B order*/
    if (voodoo->lfbMode & LFB_RGBCHANNEL_ABGR)
        return bgr565[val];
    return rgb565[val];
}

static inline rgba8_t
lfb_decode_1555(const voodoo_t *voodoo, uint16_t val)
{
    switch (voodoo->lfbMode & LFB_RGBCHANNEL_MASK) {
        default:
        case LFB_RGBCHANNEL_ARGB:
            return argb1555[val];
        case LFB_RGBCHANNEL_ABGR:
            return abgr1555[val];
        case LFB_RGBCHANNEL_RGBA:
            return rgba1555[val];
        case LFB_RGBCHANNEL_BGRA:
            return bgra1555[val];
    }
}

static inline void
lfb_decode_8888(const voodoo_t *voodoo, uint32_t val, rgba8_t *col, uint8_t *alpha)
{
    switch (voodoo->lfbMode & LFB_RGBCHANNEL_MASK) {
        default:
        case LFB_RGBCHANNEL_ARGB:
            col->b = val & 0xff;
            col->g = (val >> 8) & 0xff;
            col->r = (val >> 16) & 0xff;
            *alpha = (val >> 24) & 0xff;
            break;
        case LFB_RGBCHANNEL_ABGR:
            col->r = val & 0xff;
            col->g = (val >> 8) & 0xff;
            col->b = (val >> 16) & 0xff;
            *alpha = (val >> 24) & 0xff;
            break;
        case LFB_RGBCHANNEL_RGBA:
            *alpha = val & 0xff;
            col->b = (val >> 8) & 0xff;
            col->g = (val >> 16) & 0xff;
            col->r = (val >> 24) & 0xff;
            break;
        case LFB_RGBCHANNEL_BGRA:
            *alpha = val & 0xff;
            col->r = (val >> 8) & 0xff;
            col->g = (val >> 16) & 0xff;
            col->b = (val >> 24) & 0xff;
            break;
    }
}

static inline int
lfb_y_origin_flip(const voodoo_t *voodoo, int y)
{
    int y_origin = (voodoo->type >= VOODOO_BANSHEE) ? voodoo->y_origin_swap : (voodoo->v_disp - 1);

    if ((voodoo->lfbMode & LFB_PIPELINE) ? (voodoo->params.fbzMode & FBZ_Y_ORIGIN) : (voodoo->lfbMode & LFB_Y_ORIGIN))
        return y_origin - y;
    return y;
}

/* Whether the stipple drops a pixel that a write puts through the pixel pipeline, at column x of row y. In pattern mode
   it reads byte y & 3 of the register at bit 7 - (x & 7), as a triangle's pixel does; in rotate mode the register
   turns for every pixel written, and its top bit is read. */
static inline int
lfb_stipple_drops(voodoo_t *voodoo, int x, int y)
{
    const voodoo_params_t *params = &voodoo->params;

    if (!(params->fbzMode & FBZ_STIPPLE))
        return 0;
    if (params->fbzMode & FBZ_STIPPLE_PATT)
        return !(params->stipple & (1u << (((y & 3) << 3) | (~x & 7))));
    voodoo->params.stipple = (voodoo->params.stipple << 1) | (voodoo->params.stipple >> 31);
    return !(voodoo->params.stipple & 0x80000000);
}

/* The fog of a pixel a write puts through the pixel pipeline, as APPLY_FOG applies it to a triangle's: on its Z,
   its W and W's float, and on the alpha written, which is the iterated one, not the alpha combine's; in int, where
   the sum with a constant fog colour is held to 255, which in the pixel's bytes wrapped first. */
static inline void
lfb_fog(const voodoo_params_t *params, rgba8_t *colour, int32_t z, int64_t w, int32_t w_depth, uint8_t alpha)
{
    const int32_t ia = alpha << 12;
    int           r  = colour->r;
    int           g  = colour->g;
    int           b  = colour->b;

    APPLY_FOG(r, g, b, z, ia, w);
    colour->r = (uint8_t) r;
    colour->g = (uint8_t) g;
    colour->b = (uint8_t) b;
}

/*Colour combine for LFB writes with the pixel pipeline enabled. This isn't
  obviously documented in any 3dfx/Glide documentation, but has been verified
  on hardware. It functions as in normal rendering, except the written colour
  data is unconditionally used as Cother/Aother. The Glide 2 reference
  (grLfbLock) also says the written colour, alpha and depth are processed as if
  generated by the triangle iterators, so they are the iterated values too.*/
static inline void
voodoo_fb_cca_process(const voodoo_params_t *params, rgba8_t *write_data, uint16_t new_depth)
{
    int     src_r;
    int     src_g;
    int     src_b;
    int     src_a;
    int     msel_r;
    int     msel_g;
    int     msel_b;
    int     msel_a;
    uint8_t clocal_r;
    uint8_t clocal_g;
    uint8_t clocal_b;
    uint8_t alocal;
    uint8_t cother_r = write_data->r;
    uint8_t cother_g = write_data->g;
    uint8_t cother_b = write_data->b;
    uint8_t aother   = write_data->a;
    int     sel;

    if (cc_localselect_override)
        sel = (aother & 0x80) ? 1 : 0;
    else
        sel = cc_localselect;

    if (sel) {
        clocal_r = (params->color0 >> 16) & 0xff;
        clocal_g = (params->color0 >> 8) & 0xff;
        clocal_b = params->color0 & 0xff;
    } else {
        clocal_r = cother_r;
        clocal_g = cother_g;
        clocal_b = cother_b;
    }

    switch (cca_localselect) {
        case CCA_LOCALSELECT_ITER_A:
            alocal = aother;
            break;
        case CCA_LOCALSELECT_COLOR0:
            alocal = (params->color0 >> 24) & 0xff;
            break;
        case CCA_LOCALSELECT_ITER_Z:
            alocal = new_depth >> 8; /*FIXME*/
            break;
        default:
            voodoo_fb_log("Bad cca_localselect %i\n", cca_localselect);
            alocal = 0xff;
            break;
    }

    if (cc_zero_other) {
        src_r = 0;
        src_g = 0;
        src_b = 0;
    } else {
        src_r = cother_r;
        src_g = cother_g;
        src_b = cother_b;
    }

    if (cca_zero_other)
        src_a = 0;
    else
        src_a = aother;

    if (cc_sub_clocal) {
        src_r -= clocal_r;
        src_g -= clocal_g;
        src_b -= clocal_b;
    }

    if (cca_sub_clocal)
        src_a -= alocal;

    switch (cc_mselect) {
        case CC_MSELECT_ZERO:
            msel_r = 0;
            msel_g = 0;
            msel_b = 0;
            break;
        case CC_MSELECT_CLOCAL:
            msel_r = clocal_r;
            msel_g = clocal_g;
            msel_b = clocal_b;
            break;
        case CC_MSELECT_AOTHER:
        case CC_MSELECT_TEX:
            msel_r = aother;
            msel_g = aother;
            msel_b = aother;
            break;
        case CC_MSELECT_ALOCAL:
            msel_r = alocal;
            msel_g = alocal;
            msel_b = alocal;
            break;
        case CC_MSELECT_TEXRGB:
            msel_r = cother_r;
            msel_g = cother_g;
            msel_b = cother_b;
            break;
        default:
            voodoo_fb_log("Bad cc_mselect %i\n", cc_mselect);
            msel_r = 0;
            msel_g = 0;
            msel_b = 0;
            break;
    }

    switch (cca_mselect) {
        case CCA_MSELECT_ZERO:
            msel_a = 0;
            break;
        case CCA_MSELECT_ALOCAL:
        case CCA_MSELECT_ALOCAL2:
            msel_a = alocal;
            break;
        case CCA_MSELECT_AOTHER:
        case CCA_MSELECT_TEX:
            msel_a = aother;
            break;
        default:
            voodoo_fb_log("Bad cca_mselect %i\n", cca_mselect);
            msel_a = 0;
            break;
    }

    if (!cc_reverse_blend) {
        msel_r ^= 0xff;
        msel_g ^= 0xff;
        msel_b ^= 0xff;
    }
    msel_r++;
    msel_g++;
    msel_b++;

    if (!cca_reverse_blend)
        msel_a ^= 0xff;
    msel_a++;

    src_r = (src_r * msel_r) >> 8;
    src_g = (src_g * msel_g) >> 8;
    src_b = (src_b * msel_b) >> 8;
    src_a = (src_a * msel_a) >> 8;

    switch (cc_add) {
        case CC_ADD_CLOCAL:
            src_r += clocal_r;
            src_g += clocal_g;
            src_b += clocal_b;
            break;
        case CC_ADD_ALOCAL:
            src_r += alocal;
            src_g += alocal;
            src_b += alocal;
            break;
        case 0:
            break;
        default:
            voodoo_fb_log("Bad cc_add %i\n", cc_add);
    }

    if (cca_add)
        src_a += alocal;

    write_data->r = CLAMP(src_r);
    write_data->g = CLAMP(src_g);
    write_data->b = CLAMP(src_b);
    write_data->a = CLAMP(src_a);

    if (cc_invert_output) {
        write_data->r ^= 0xff;
        write_data->g ^= 0xff;
        write_data->b ^= 0xff;
    }
    if (cca_invert_output)
        write_data->a ^= 0xff;
}

/* What a write carries for a pixel, by lfbMode's format (SST-1 spec 5.20.1), and what the pipeline takes where the
   format has none: color1's colour, zaColor's alpha and depth. */
typedef struct lfb_pixel_t {
    int      x, y;    /* as addressed: the row before the Y origin */
    int      carries; /* LFB_WRITE_* */
    rgba8_t  colour;
    uint8_t  alpha;
    uint16_t depth;
} lfb_pixel_t;

/* Whether a format takes four bytes of the address space a pixel: 8:8:8(:8), or a colour with its depth. */
static int
lfb_wide(int format)
{
    return (format == LFB_FORMAT_XRGB8888) || (format == LFB_FORMAT_ARGB8888) || (format == LFB_FORMAT_DEPTH_RGB565)
        || (format == LFB_FORMAT_DEPTH_RGB555) || (format == LFB_FORMAT_DEPTH_ARGB1555);
}

/* A 16-bit colour of the format, with its alpha where it has one. */
static void
lfb_take_colour(const voodoo_t *voodoo, int format, uint16_t half, lfb_pixel_t *px)
{
    switch (format) {
        case LFB_FORMAT_RGB565:
        case LFB_FORMAT_DEPTH_RGB565:
            px->colour = lfb_decode_565(voodoo, half);
            break;
        case LFB_FORMAT_ARGB1555:
        case LFB_FORMAT_DEPTH_ARGB1555:
            px->colour = lfb_decode_1555(voodoo, half);
            px->alpha  = px->colour.a;
            px->carries |= LFB_WRITE_ALPHA;
            break;
        default:
            px->colour = lfb_decode_1555(voodoo, half);
            break;
    }
    px->carries |= LFB_WRITE_COLOUR;
}

/* The pixels of a write at addr of the 32-bit word data, of whose 16-bit halves the bus carries those in halves (bit
   0 the low one, as the byte enables have it): lfbMode swizzles its bytes, then swaps its halves (never for formats
   4 and 5), then the format splits it into pixels (5.20). A 16-bit write is its half of the word. */
static int
lfb_unpack(const voodoo_t *voodoo, uint32_t addr, uint32_t data, int halves, lfb_pixel_t px[2])
{
    const voodoo_params_t *params = &voodoo->params;
    const int              format = voodoo->lfbMode & LFB_FORMAT_MASK;
    const int              wide   = lfb_wide(format);
    const uint32_t         a      = wide ? (addr >> 1) : addr;
    const int              x      = (int) (a & ((voodoo->type >= VOODOO_BANSHEE) ? 0xffe : 0x7fe)) >> 1;
    const int              y      = (int) (a >> ((voodoo->type >= VOODOO_BANSHEE) ? 12 : 11)) & 0x3ff;
    int                    n      = 0;

    if (voodoo->lfbMode & LFB_WRITE_BYTE_SWIZZLE) {
        data   = bswap32(data);
        halves = ((halves & 1) << 1) | (halves >> 1);
    }
    if ((voodoo->lfbMode & LFB_WRITE_WORD_SWAP) && (format != LFB_FORMAT_XRGB8888) && (format != LFB_FORMAT_ARGB8888)) {
        data   = (data >> 16) | (data << 16);
        halves = ((halves & 1) << 1) | (halves >> 1);
    }
    for (int i = 0; i < 2; i++) {
        px[i].x        = x + (wide ? 0 : i);
        px[i].y        = y;
        px[i].carries  = 0;
        px[i].colour.r = (params->color1 >> 16) & 0xff;
        px[i].colour.g = (params->color1 >> 8) & 0xff;
        px[i].colour.b = params->color1 & 0xff;
        px[i].colour.a = 0xff;
        px[i].alpha    = params->zaColor >> 24;
        px[i].depth    = params->zaColor & 0xffff;
    }
    switch (format) {
        case LFB_FORMAT_RGB565:
        case LFB_FORMAT_RGB555:
        case LFB_FORMAT_ARGB1555:
        case LFB_FORMAT_DEPTH:
            /* two pixels, the left one in the low half */
            for (int i = 0; i < 2; i++) {
                const uint16_t half = (uint16_t) (data >> (16 * i));

                if (!((halves >> i) & 1))
                    continue;
                if (format == LFB_FORMAT_DEPTH) {
                    px[n]         = px[i];
                    px[n].depth   = half;
                    px[n].carries = LFB_WRITE_DEPTH;
                } else {
                    px[n] = px[i];
                    lfb_take_colour(voodoo, format, half, &px[n]);
                }
                n++;
            }
            return n;
        case LFB_FORMAT_XRGB8888:
        case LFB_FORMAT_ARGB8888:
            if (halves != 3) {
                voodoo_fb_log("voodoo_fb_writew : 16 bits of a 32-bit LFB format %08X\n", voodoo->lfbMode);
                return 0;
            }
            if (format == LFB_FORMAT_ARGB8888) {
                lfb_decode_8888(voodoo, data, &px[0].colour, &px[0].alpha);
                px[0].carries = LFB_WRITE_COLOUR | LFB_WRITE_ALPHA;
            } else {
                uint8_t unused_alpha;

                lfb_decode_8888(voodoo, data, &px[0].colour, &unused_alpha);
                px[0].carries = LFB_WRITE_COLOUR;
            }
            return 1;
        case LFB_FORMAT_DEPTH_RGB565:
        case LFB_FORMAT_DEPTH_RGB555:
        case LFB_FORMAT_DEPTH_ARGB1555:
            /* the colour in the low half, the depth in the high one */
            if (halves & 1)
                lfb_take_colour(voodoo, format, (uint16_t) data, &px[0]);
            if (halves & 2) {
                px[0].depth = (uint16_t) (data >> 16);
                px[0].carries |= LFB_WRITE_DEPTH;
            }
            return 1;
        default:
            voodoo_fb_log("voodoo_fb_write : bad LFB format %08X\n", voodoo->lfbMode);
            return 0;
    }
}

/* A pixel written around the pixel pipeline: into the buffers its format names, unclipped and unmasked, dithered as
   fbzMode says; its alpha into the alpha planes when they are on, else its depth into the aux buffer (5.20). It
   counts as written into the colour buffer (5.35). */
static void
lfb_pixel_direct(voodoo_t *voodoo, const lfb_pixel_t *px, int y, uint16_t *fb, uint16_t *aux)
{
    if (px->carries & LFB_WRITE_COLOUR) {
        *fb = do_dither(&voodoo->params, px->colour, px->x, y);
        voodoo->pixel_counters[VOODOO_FIFO_COUNTERS][VOODOO_PIXELS_OUT]++;
    }
    if ((px->carries & LFB_WRITE_ALPHA) && (voodoo->params.fbzMode & FBZ_ALPHA_ENABLE))
        *aux = px->alpha;
    else if (px->carries & LFB_WRITE_DEPTH)
        *aux = px->depth;
}

/* The W of a pixel through the pixel pipeline, 16.32: the top of its fraction the depth written, or zaColor's with
   lfbMode bit 14 (5.20). */
static int64_t
lfb_w(const voodoo_t *voodoo, const lfb_pixel_t *px)
{
    return (int64_t) ((voodoo->lfbMode & LFB_WRITE_W_ZACOLOR) ? (voodoo->params.zaColor & 0xffff) : px->depth) << 16;
}

/* A pixel written through the pixel pipeline, as a triangle's pixel goes through it: its colour and alpha the
   iterated ones (the Glide 2 reference, grLfbLock), its depth Z and the top of W's fraction (or zaColor's, lfbMode bit
   14), past the depth test, the chroma key, the colour combine, fog, the alpha test and the blend into the buffers
   (5.20). */
static void
lfb_pixel_pipeline(voodoo_t *voodoo, const lfb_pixel_t *px, int y, uint16_t *fb, uint16_t *aux)
{
    const voodoo_params_t *params     = &voodoo->params;
    const int32_t          z          = px->depth << 12;
    const int64_t          w          = lfb_w(voodoo, px);
    const int32_t          w_depth    = voodoo_w_depth(w);
    const int32_t          new_depth  = voodoo_pixel_depth(params, z, w_depth);
    rgba8_t                write_data = px->colour;
    uint32_t              *counts     = voodoo->pixel_counters[VOODOO_FIFO_COUNTERS];
    int                    colbfog_r;
    int                    colbfog_g;
    int                    colbfog_b;

    write_data.a = px->alpha;

    if (params->fbzMode & FBZ_DEPTH_ENABLE) {
        uint16_t old_depth = *aux;

        DEPTH_TEST(voodoo_depth_compared(params, new_depth), counts[VOODOO_Z_FAIL]);
    }

    if ((params->fbzMode & FBZ_CHROMAKEY) && write_data.r == params->chromaKey_r && write_data.g == params->chromaKey_g && write_data.b == params->chromaKey_b) {
        counts[VOODOO_CHROMA_FAIL]++;
        goto skip_pixel;
    }

    voodoo_fb_cca_process(params, &write_data, new_depth);

    colbfog_r = write_data.r;
    colbfog_g = write_data.g;
    colbfog_b = write_data.b;

    if (params->fogMode & FOG_ENABLE)
        lfb_fog(params, &write_data, z, w, w_depth, px->alpha);

    if (params->alphaMode & 1)
        ALPHA_TEST(write_data.a, counts[VOODOO_A_FAIL]);

    if (params->alphaMode & (1 << 4)) {
        const uint16_t dat    = *fb;
        int            dest_r = (dat >> 8) & 0xf8;
        int            dest_g = (dat >> 3) & 0xfc;
        int            dest_b = (dat << 3) & 0xf8;
        const int      dest_a = voodoo_dest_alpha(params, *aux);
        int            src_r  = write_data.r;
        int            src_g  = write_data.g;
        int            src_b  = write_data.b;

        dest_r |= (dest_r >> 5);
        dest_g |= (dest_g >> 6);
        dest_b |= (dest_b >> 5);
        ALPHA_BLEND(src_r, src_g, src_b, write_data.a);
        write_data.r = src_r;
        write_data.g = src_g;
        write_data.b = src_b;
        write_data.a = voodoo_blend_alpha(params, write_data.a, dest_a);
    }

    if (params->fbzMode & FBZ_RGB_WMASK)
        *fb = do_dither(&voodoo->params, write_data, px->x, y);
    switch (voodoo_aux_write(params)) {
        case VOODOO_AUX_ALPHA:
            *aux = write_data.a;
            break;
        case VOODOO_AUX_DEPTH:
            *aux = new_depth;
            break;
        default:
            break;
    }
    counts[VOODOO_PIXELS_OUT]++;

skip_pixel:
    return;
}

/* A pixel through the pixel pipeline as gfx3d draws it, with what the iterators would hand it: the colour and alpha
   written, the depth the pipeline forms from Z or W and zaColor, and the fog fogMode takes, which gfx3d holds to
   255. */
static void
lfb_pixel_through_gfx3d(voodoo_t *voodoo, const lfb_pixel_t *px, int y)
{
    const voodoo_params_t *params  = &voodoo->params;
    const int32_t          z       = px->depth << 12;
    const int64_t          w       = lfb_w(voodoo, px);
    const int32_t          w_depth = voodoo_w_depth(w);
    const int              fog     = voodoo_fog_alpha(params, z, px->alpha << 12, w, w_depth);
    voodoo_gfx3d_lfb_t     lfb;

    lfb.x     = px->x;
    lfb.y     = y;
    lfb.color = ((uint32_t) px->alpha << 24) | ((uint32_t) px->colour.r << 16) | ((uint32_t) px->colour.g << 8) | px->colour.b;
    lfb.depth = (uint16_t) voodoo_pixel_depth(params, z, w_depth);
    lfb.fog   = (uint8_t) ((fog > 255) ? 255 : fog);
    voodoo_gfx3d_lfb_pixel(voodoo->gfx3d, voodoo, &lfb);
}

/* Whether the clip window drops a pixel through the pixel pipeline, on its position as addressed, as a triangle's
   (fbzMode bit 0). */
static int
lfb_clipped(const voodoo_params_t *params, const lfb_pixel_t *px)
{
    return (params->fbzMode & FBZ_CLIP)
        && ((px->x < params->clipLeft) || (px->x >= params->clipRight) || (px->y < params->clipLowY) || (px->y >= params->clipHighY));
}

/* A pixel where lfbMode's buffer holds it: past the Y origin (lfbMode's, or fbzMode's through the pipeline) and an
   SLI board's other lines; written as it is, or past the clip window and the stipple through the pipeline. */
static void
lfb_land(voodoo_t *voodoo, const lfb_pixel_t *px)
{
    int       y  = lfb_y_origin_flip(voodoo, px->y);
    const int bx = px->x << 1;
    uint32_t  write_addr;
    uint32_t  write_addr_aux;
    uint16_t *fb;
    uint16_t *aux;

    if (y < 0)
        return;
    if (SLI_ENABLED) {
        if ((!(voodoo->initEnable & INITENABLE_SLI_MASTER_SLAVE) && (y & 1)) || ((voodoo->initEnable & INITENABLE_SLI_MASTER_SLAVE) && !(y & 1)))
            return;
        y >>= 1;
    }
    if (voodoo->lfbMode & LFB_PIPELINE) {
        if (lfb_clipped(&voodoo->params, px) || lfb_stipple_drops(voodoo, px->x, y))
            return;
    }

    if (voodoo->fb_write_offset == voodoo->params.front_offset && y < 2048)
        voodoo->dirty_line[y] = 1;

    if (voodoo->col_tiled)
        write_addr = voodoo->fb_write_offset + (bx & 127) + (bx >> 7) * 128 * 32 + (y & 31) * 128 + (y >> 5) * voodoo->row_width;
    else
        write_addr = voodoo->fb_write_offset + bx + (y * voodoo->row_width);
    if (voodoo->aux_tiled)
        write_addr_aux = voodoo->params.aux_offset + (bx & 127) + (bx >> 7) * 128 * 32 + (y & 31) * 128 + (y >> 5) * voodoo->row_width;
    else
        write_addr_aux = voodoo->params.aux_offset + bx + (y * voodoo->row_width);
    fb  = (uint16_t *) &voodoo->fb_mem[write_addr & voodoo->fb_mask];
    aux = (uint16_t *) &voodoo->fb_mem[write_addr_aux & voodoo->fb_mask];

    if (!(voodoo->lfbMode & LFB_PIPELINE))
        lfb_pixel_direct(voodoo, px, y, fb, aux);
    else if (voodoo->gfx3d)
        lfb_pixel_through_gfx3d(voodoo, px, y);
    else
        lfb_pixel_pipeline(voodoo, px, y, fb, aux);
}

/* A write as the bus delivers it: a 32-bit word at addr, its halves those the write carries. The frame buffer
   interface takes a pixel a clock, after the commands before it. */
static void
lfb_write(voodoo_t *voodoo, uint32_t addr, uint32_t data, int halves)
{
    lfb_pixel_t px[2];
    const int   n = lfb_unpack(voodoo, addr, data, halves, px);

    for (int i = 0; i < n; i++)
        lfb_land(voodoo, &px[i]);
    voodoo_timing_charge(&voodoo->timing, (uint32_t) n);
}

void
voodoo_fb_writew(uint32_t addr, uint16_t val, void *priv)
{
    const int half = (addr >> 1) & 1;

    lfb_write((voodoo_t *) priv, addr & ~3u, (uint32_t) val << (16 * half), 1 << half);
}

void
voodoo_fb_writel(uint32_t addr, uint32_t val, void *priv)
{
    lfb_write((voodoo_t *) priv, addr & ~3u, val, 3);
}
