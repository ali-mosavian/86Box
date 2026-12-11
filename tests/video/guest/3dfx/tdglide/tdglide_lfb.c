/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Linear frame buffer writes for tdglide: the values an LFB case writes at each pixel, which the Glide layer lays
   out in the words it writes and the model reads back, and what a format's colour bits mean under each RGB lane
   order (SST-1 spec 5.20 and 5.20.1, lfbMode's formats and lanes). */
#include "tdglide.h"

int
tdg_lfb_carries(int format)
{
    switch (format) {
        case GR_LFBWRITEMODE_565:
        case GR_LFBWRITEMODE_555:
        case GR_LFBWRITEMODE_888:
            return TDG_LFB_COLOR;
        case GR_LFBWRITEMODE_1555:
        case GR_LFBWRITEMODE_8888:
            return TDG_LFB_COLOR | TDG_LFB_ALPHA;
        case GR_LFBWRITEMODE_565_DEPTH:
        case GR_LFBWRITEMODE_555_DEPTH:
            return TDG_LFB_COLOR | TDG_LFB_DEPTH;
        case GR_LFBWRITEMODE_1555_DEPTH:
            return TDG_LFB_COLOR | TDG_LFB_ALPHA | TDG_LFB_DEPTH;
        case GR_LFBWRITEMODE_ZA16:
            return TDG_LFB_DEPTH;
        default:
            return 0;
    }
}

int
tdg_lfb_color_bits(int format)
{
    if (!(tdg_lfb_carries(format) & TDG_LFB_COLOR))
        return 0;
    return (format == GR_LFBWRITEMODE_888 || format == GR_LFBWRITEMODE_8888) ? 32 : 16;
}

int
tdg_lfb_pixel_bytes(int format)
{
    const int carries = tdg_lfb_carries(format);

    /* 8:8:8(:8), or a colour with its depth */
    return (tdg_lfb_color_bits(format) == 32 || ((carries & TDG_LFB_COLOR) && (carries & TDG_LFB_DEPTH))) ? 4 : 2;
}

/* The hash input for a pixel: its own, or one of kinds repeating along the diagonals. */
static u32
pixel_key(const tdg_lfb *l, int x, int y)
{
    return l->seed * 0x10001UL + (l->kinds ? (u32) ((x + y) % l->kinds) : (u32) x + ((u32) y << 8));
}

u32
tdg_lfb_color(const tdg_lfb *l, int x, int y)
{
    u32 v = tdg_mix(pixel_key(l, x, y));

    return tdg_lfb_color_bits(l->format) == 16 ? (v & 0xffffUL) : v;
}

u16
tdg_lfb_depth(const tdg_lfb *l, int x, int y)
{
    return (u16) tdg_mix(pixel_key(l, x, y) + 0x5000UL);
}

/* An n-bit field widened to 8 bits by repeating its top bits, as the 1-bit alpha is (5.20.1). */
static u32
widen(u32 v, int n)
{
    u32 out = 0;
    int have;

    v &= (1UL << n) - 1;
    for (have = 0; have < 8; have += n)
        out = (out << n) | v;
    return (out >> (have - 8)) & 0xff;
}

u32
tdg_lfb_decode(const tdg_lfb *l, u32 c)
{
    /* lanes 1 and 3 swap red and blue; lanes 2 and 3 put alpha (or the ignored bits) at the bottom */
    int bgr    = l->lanes == GR_COLORFORMAT_ABGR || l->lanes == GR_COLORFORMAT_BGRA;
    int a_last = l->lanes == GR_COLORFORMAT_RGBA || l->lanes == GR_COLORFORMAT_BGRA;
    u32 a = 0xff, hi, mid, lo;

    switch (l->format) {
        case GR_LFBWRITEMODE_565:
        case GR_LFBWRITEMODE_565_DEPTH:
            /* the lanes' alpha position does not apply to 5:6:5 */
            hi  = widen(c >> 11, 5);
            mid = widen(c >> 5, 6);
            lo  = widen(c, 5);
            break;
        case GR_LFBWRITEMODE_555:
        case GR_LFBWRITEMODE_555_DEPTH:
        case GR_LFBWRITEMODE_1555:
        case GR_LFBWRITEMODE_1555_DEPTH:
            if (a_last) {
                hi  = widen(c >> 11, 5);
                mid = widen(c >> 6, 5);
                lo  = widen(c >> 1, 5);
                a   = widen(c, 1);
            } else {
                hi  = widen(c >> 10, 5);
                mid = widen(c >> 5, 5);
                lo  = widen(c, 5);
                a   = widen(c >> 15, 1);
            }
            if (!(tdg_lfb_carries(l->format) & TDG_LFB_ALPHA))
                a = 0xff;
            break;
        default: /* 8:8:8 and 8:8:8:8, 32 bits */
            if (a_last) {
                hi  = (c >> 24) & 0xff;
                mid = (c >> 16) & 0xff;
                lo  = (c >> 8) & 0xff;
                a   = c & 0xff;
            } else {
                a   = (c >> 24) & 0xff;
                hi  = (c >> 16) & 0xff;
                mid = (c >> 8) & 0xff;
                lo  = c & 0xff;
            }
            if (!(tdg_lfb_carries(l->format) & TDG_LFB_ALPHA))
                a = 0xff;
            break;
    }
    return bgr ? TDG_ARGB(a, lo, mid, hi) : TDG_ARGB(a, hi, mid, lo);
}
