/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          CPU reference of the 2D pixel pipeline, from
 *          doc/hardware/nvidia-nv15-2d.md: color formats and widening,
 *          operations 0-5, ROP3 with patterns, chroma key, user clip,
 *          lines, triangles and rectangles. Where the document leaves
 *          arithmetic open (beta blending, BETA4 rounding) the scripts
 *          compare with a tolerance and say so.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

static u32
expand5(u32 v)
{
    return (v << 3) | (v >> 2);
}
static u32
expand6(u32 v)
{
    return (v << 2) | (v >> 4);
}

static u32
rgb555(u32 v)
{
    return expand5((v >> 10) & 31) << 16 | expand5((v >> 5) & 31) << 8 | expand5(v & 31);
}

static u32
rgb565(u32 v)
{
    return expand5((v >> 11) & 31) << 16 | expand6((v >> 5) & 63) << 8 | expand5(v & 31);
}

u32
nvc_color_argb(u32 kind, u32 v)
{
    switch (kind) {
        case NVC_K_Y8:
            return 0xFF000000u | (v & 0xFF) * 0x010101u;
        case NVC_K_X16A8Y8:
            return ((v >> 8) & 0xFF) << 24 | (v & 0xFF) * 0x010101u;
        case NVC_K_X24Y8:
            return 0xFF000000u | (v & 0xFF) * 0x010101u;
        case NVC_K_A1R5G5B5:
        case NVC_K_X16A1R5G5B5:
            return (v & 0x8000 ? 0xFF000000u : 0) | rgb555(v);
        case NVC_K_X1R5G5B5:
        case NVC_K_X17R5G5B5:
            return 0xFF000000u | rgb555(v);
        case NVC_K_R5G6B5:
        case NVC_K_X16R5G6B5:
            return 0xFF000000u | rgb565(v);
        case NVC_K_A16R5G6B5:
            return (v >> 24) << 24 | rgb565(v);
        case NVC_K_A8R8G8B8:
            return v;
        case NVC_K_X8R8G8B8:
            return 0xFF000000u | (v & 0xFFFFFF);
        case NVC_K_X16Y16:
            return 0xFF000000u | ((v >> 8) & 0xFF) * 0x010101u;
        default:
            return v;
    }
}

void
nvc_pipe_init(nvc_pipe *p)
{
    nvc_fill(p, 0, sizeof(*p));
    p->op         = 3;
    p->rop        = 0xCC;
    p->pat_select = 1;
}

u32
nvc_rop3(u32 rop, u32 p, u32 s, u32 d)
{
    u32      r = 0;
    unsigned i;
    for (i = 0; i < 8; i++)
        if ((rop >> i) & 1)
            r |= ((i & 4) ? p : ~p) & ((i & 2) ? s : ~s) & ((i & 1) ? d : ~d);
    return r;
}

static u32
pattern_argb(const nvc_pipe *p, int x, int y)
{
    u32 index, bit;
    if (p->pat_select == 2)
        return 0xFF000000u | p->pat_cells[((y & 7) << 3) | (x & 7)];
    switch (p->pat_shape) {
        case 1:
            index = (u32) x & 63;
            break;
        case 2:
            index = (u32) y & 63;
            break;
        default:
            index = (u32) ((y & 7) << 3 | (x & 7));
            break;
    }
    bit = (p->pat_bits[index >> 5] >> (index & 31)) & 1;
    return p->pat_color[bit];
}

static u32
mix(u32 s, u32 d, u32 f)
{
    u32 r = 0, sh;
    for (sh = 0; sh < 32; sh += 8) {
        u32 a = (s >> sh) & 0xFF, b = (d >> sh) & 0xFF;
        r |= ((a * f + b * (255 - f) + 127) / 255) << sh;
    }
    return r;
}

static u32
premult(u32 s, u32 f4)
{
    u32 r = 0, sh;
    for (sh = 0; sh < 32; sh += 8)
        r |= ((((s >> sh) & 0xFF) * ((f4 >> sh) & 0xFF) + 127) / 255) << sh;
    return r;
}

static u32
over(u32 s, u32 d)
{
    u32 r = 0, sh, a = s >> 24;
    for (sh = 0; sh < 32; sh += 8) {
        u32 v = ((s >> sh) & 0xFF) + (((d >> sh) & 0xFF) * (255 - a) + 127) / 255;
        r |= (v > 255 ? 255 : v) << sh;
    }
    return r;
}

void
nvc_ref_raw(nvc_target *t, int x, int y, u32 raw)
{
    if (x < 0 || y < 0 || x >= (int) t->w || y >= (int) t->h)
        return;
    t->ref[y * t->w + x] = raw & nvc_fmt_mask(t->fmt);
}

void
nvc_ref_plot(nvc_target *t, const nvc_pipe *p, int x, int y, u32 s)
{
    u32 k, d_raw, out, m = nvc_fmt_mask(t->fmt);
    if (x < 0 || y < 0 || x >= (int) t->w || y >= (int) t->h)
        return;
    if (p->clip && (x < p->cx0 || x >= p->cx1 || y < p->cy0 || y >= p->cy1))
        return;
    k     = (u32) y * t->w + (u32) x;
    d_raw = t->ref[k];
    switch (p->op) {
        case 0: /* SRCCOPY_AND: alpha 0 is discarded */
            if (!(s >> 24))
                return;
            /* fall through */
        case 3:
            if (p->key && (nvc_encode(t->fmt, s) & m) == (nvc_encode(t->fmt, p->key_argb) & m))
                return;
            out = nvc_encode(t->fmt, s);
            break;
        case 1:
            if (p->key && (nvc_encode(t->fmt, s) & m) == (nvc_encode(t->fmt, p->key_argb) & m))
                return;
            out = nvc_rop3(p->rop, nvc_encode(t->fmt, pattern_argb(p, x, y)), nvc_encode(t->fmt, s), d_raw);
            break;
        case 2:
            out = nvc_encode(t->fmt, mix(s, nvc_decode(t->fmt, d_raw), p->beta));
            break;
        case 4:
            out = nvc_encode(t->fmt, premult(s, p->beta4));
            break;
        default:
            out = nvc_encode(t->fmt, over(premult(s, p->beta4), nvc_decode(t->fmt, d_raw)));
            break;
    }
    t->ref[k] = out & m;
}

void
nvc_ref_rect(nvc_target *t, const nvc_pipe *p, int x, int y, int w, int h, u32 argb)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            nvc_ref_plot(t, p, i, j, argb);
}

/* Bresenham as the 2D chapter gives it: first endpoint drawn, second not; minor = minor0 + (rise*i + length/2) /
   length. Scripts avoid exact ties, whose direction the chapter fixes only for increasing minor coordinates. */
void
nvc_ref_line(nvc_target *t, const nvc_pipe *p, int x0, int y0, int x1, int y1, u32 argb)
{
    int dx = x1 - x0, dy = y1 - y0, sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy, i;
    if (adx >= ady) {
        for (i = 0; i < adx; i++)
            nvc_ref_plot(t, p, x0 + i * sx, y0 + sy * ((ady * i + adx / 2) / adx), argb);
    } else {
        for (i = 0; i < ady; i++)
            nvc_ref_plot(t, p, x0 + sx * ((adx * i + ady / 2) / ady), y0 + i * sy, argb);
    }
}

static int
edge(int ax, int ay, int bx, int by, int px, int py)
{
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

static int
top_left(int ax, int ay, int bx, int by)
{
    return (by == ay && bx > ax) || by < ay;
}

/* Pixel centers on integer coordinates; an edge through a center belongs to the triangle for top and left edges. */
void
nvc_ref_triangle(nvc_target *t, const nvc_pipe *p, const int *xy, u32 argb)
{
    int v[6], x, y, i;
    for (i = 0; i < 6; i++)
        v[i] = xy[i];
    if (edge(v[0], v[1], v[2], v[3], v[4], v[5]) == 0)
        return;
    if (edge(v[0], v[1], v[2], v[3], v[4], v[5]) < 0) {
        int tx = v[2], ty = v[3];
        v[2] = v[4];
        v[3] = v[5];
        v[4] = tx;
        v[5] = ty;
    }
    for (y = 0; y < (int) t->h; y++)
        for (x = 0; x < (int) t->w; x++) {
            int inside = 1;
            for (i = 0; i < 3 && inside; i++) {
                int ax = v[2 * i], ay = v[2 * i + 1], bx = v[(2 * i + 2) % 6], by = v[(2 * i + 3) % 6];
                int w  = edge(ax, ay, bx, by, x, y);
                inside = w > 0 || (w == 0 && top_left(ax, ay, bx, by));
            }
            if (inside)
                nvc_ref_plot(t, p, x, y, argb);
        }
}
