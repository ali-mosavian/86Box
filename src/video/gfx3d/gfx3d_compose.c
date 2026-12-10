/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the scanout composite, which draws a frame,
 *          a video overlay and a hardware cursor over a line of a display
 *          as scanout shows it, pixel by pixel from memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

/* Screen columns x0 <= x < x1 of a layer at column at, width wide, inside left <= x < right; 0 when none. */
static int
columns(int at, unsigned int width, int left, int right, int *x0, int *x1)
{
    const int64_t end = (int64_t) at + width;

    *x0 = (at > left) ? at : left;
    *x1 = (int) ((end < right) ? end : right);
    return *x0 < *x1;
}

/* c over d at alpha a, each of the low three bytes: (c a + d (255 - a)) / 255, rounding down, as alpha not
   premultiplied blends (Porter and Duff's "over"); the top byte 0. */
static inline uint32_t
blend_straight(uint32_t c, uint32_t a, uint32_t d)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 24; sh += 8)
        out |= ((((c >> sh) & 0xff) * a + ((d >> sh) & 0xff) * (255 - a)) / 255) << sh;
    return out;
}

/* c, premultiplied by its alpha a, over d, each of the low three bytes: c + d (255 - a) / 255, rounding down, held to
   255 (Porter and Duff's "over" on premultiplied colours); the top byte 0. */
static inline uint32_t
blend_premultiplied(uint32_t c, uint32_t a, uint32_t d)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 24; sh += 8) {
        const uint32_t ch = ((c >> sh) & 0xff) + ((d >> sh) & 0xff) * (255 - a) / 255;

        out |= ((ch > 255) ? 255 : ch) << sh;
    }
    return out;
}

/* A 5-bit channel v widened to 8 as v * 255 / 31, rounding down, or with repeat its top bits repeated below it. */
static uint32_t
widen5(uint32_t v, int repeat)
{
    return repeat ? ((v << 3) | (v >> 2)) : (v * 255 / 31);
}

/* A channel of bits bits (4, 5 or 6) widened to 8 as widen says. */
static inline uint32_t
widen_channel(uint32_t v, unsigned int bits, gfx3d_widen_t widen)
{
    const uint32_t up = v << (8 - bits);

    switch (widen) {
        case GFX3D_WIDEN_ZERO:
            return up;
        case GFX3D_WIDEN_SCALE:
            return v * 255 / ((1u << bits) - 1);
        default:
            return up | (v >> (2 * bits - 8));
    }
}

/* An 8-bit channel c (red 2, green 1, blue 0, as its byte) through a palette as a gamma ramp, or as it is without
   one. */
static inline uint32_t
ramp_channel(uint32_t v, unsigned int c, const uint32_t *palette)
{
    return palette ? ((palette[v] >> (8 * c)) & 0xff) : v;
}

/* An RGB888 colour's channels each through a palette as a gamma ramp, or as it is without one. */
static inline uint32_t
ramp_rgb(uint32_t rgb, const uint32_t *palette)
{
    return (ramp_channel((rgb >> 16) & 0xff, 2, palette) << 16) | (ramp_channel((rgb >> 8) & 0xff, 1, palette) << 8)
        | ramp_channel(rgb & 0xff, 0, palette);
}

/* The red, green and blue fields of a packed colour whose channels widen: each one's shift and bits. */
typedef struct packed_rgb_t {
    unsigned int shift[3];
    unsigned int bits[3];
} packed_rgb_t;

/* Whether a format is a packed colour whose channels widen, RGB565, ARGB1555 or ARGB4444, and its fields. */
static inline int
packed_rgb(gfx3d_format_t format, packed_rgb_t *p)
{
    switch (format) {
        case GFX3D_FMT_RGB565:
            *p = (packed_rgb_t) { { 11, 5, 0 }, { 5, 6, 5 } };
            return 1;
        case GFX3D_FMT_ARGB1555:
            *p = (packed_rgb_t) { { 10, 5, 0 }, { 5, 5, 5 } };
            return 1;
        case GFX3D_FMT_ARGB4444:
            *p = (packed_rgb_t) { { 8, 4, 0 }, { 4, 4, 4 } };
            return 1;
        default:
            return 0;
    }
}

/* Channel c (red 0, green 1, blue 2) of a packed colour raw, as its fields hold it. */
static inline uint32_t
packed_channel(const packed_rgb_t *p, uint32_t raw, unsigned int c)
{
    return (raw >> p->shift[c]) & ((1u << p->bits[c]) - 1);
}

/* A layer's pixel raw of format as RGB888: a CI8 index, or AI88's low byte, through palette, or a grey of it; a
   colour's channels widened as widen says, then each through palette. Inlined, so that a frame's pixel loop decides
   nothing. */
__attribute__((always_inline)) static inline uint32_t
layer_color(gfx3d_format_t format, uint32_t raw, gfx3d_widen_t widen, const uint32_t *palette)
{
    packed_rgb_t p;
    uint32_t     rgb = raw & 0xffffff; /* RGB888, XRGB8888 and ARGB8888 */

    if ((format == GFX3D_FMT_CI8) || (format == GFX3D_FMT_AI88))
        return gfx3d_unpack_color(GFX3D_FMT_CI8, raw & 0xff, palette) & 0xffffff;
    if (packed_rgb(format, &p)) {
        rgb = 0;
        for (unsigned int c = 0; c < 3; c++)
            rgb |= widen_channel(packed_channel(&p, raw, c), p.bits[c], widen) << (16 - 8 * c);
    }
    return ramp_rgb(rgb, palette);
}

/* A cursor's pixel (i, j) over d. */
static uint32_t
cursor_pixel(const gfx3d_memory_t *mem, const gfx3d_cursor_t *c, int i, int j, uint32_t d)
{
    const uint32_t row = gfx3d_address_rows(&c->buffer, 0, j, 1);
    uint32_t       v;
    uint32_t       out = 0;
    unsigned int   bit;
    uint32_t       and_bit;
    uint32_t       xor_bit;
    unsigned int   per;

    switch (c->kind) {
        case GFX3D_CURSOR_PREMULTIPLIED:
            v = gfx3d_read_mem(mem, gfx3d_address(&c->buffer, i, j, 4), 4);
            return (d & 0xff000000) | blend_premultiplied(v, v >> 24, d);
        case GFX3D_CURSOR_AND_COLOR:
            v = gfx3d_read_mem(mem, gfx3d_address(&c->buffer, i, j, 4), 4);
            return (v & 0x80000000) ? (d ^ (v & 0xffffff)) : ((d & 0xff000000) | (v & 0xffffff));
        case GFX3D_CURSOR_STRAIGHT:
            v = gfx3d_read_mem(mem, gfx3d_address(&c->buffer, i, j, 4), 4);
            return (d & 0xff000000) | blend_straight(v, v >> 24, d);
        case GFX3D_CURSOR_MASKED:
            v = gfx3d_read_mem(mem, gfx3d_address(&c->buffer, i, j, 2), 2);
            for (unsigned int sh = 0; sh < 3; sh++)
                out |= widen5((v >> (5 * sh)) & 31, c->widen_repeat) << (8 * sh);
            if (v & 0x8000)
                return (d & 0xff000000) | out;
            return (c->inverts && (v & 0x7fff)) ? (d ^ out) : d;
        case GFX3D_CURSOR_PAIRS: /* AND the high bit, XOR the low */
            per     = c->nibbles ? 2 : 4;
            v       = (gfx3d_read_mem(mem, row + (uint32_t) i / per, 1) >> (2 * ((unsigned int) i % per))) & 3;
            and_bit = v >> 1;
            xor_bit = v & 1;
            break;
        default:
            bit     = (unsigned int) i;
            and_bit = (gfx3d_read_mem(mem, row + bit / 8, 1) >> (7 - bit % 8)) & 1;
            bit += c->width;
            xor_bit = (gfx3d_read_mem(mem, row + bit / 8, 1) >> (7 - bit % 8)) & 1;
            break;
    }
    if (c->kind == GFX3D_CURSOR_MASK_SELECT) /* the AND bit a mask, the XOR bit the colour's */
        return and_bit ? ((d & 0xff000000) | (c->colors[xor_bit] & 0xffffff)) : d;
    if (!and_bit)
        return (d & 0xff000000) | (c->colors[xor_bit] & 0xffffff);
    return xor_bit ? (d ^ 0xffffff) : d;
}

void
gfx3d_compose_cursor(const gfx3d_memory_t *mem, const gfx3d_cursor_t *cursor, int y, uint32_t *line, int left, int right)
{
    const gfx3d_memory_t *src = gfx3d_buffer_memory(mem, &cursor->buffer);
    const int64_t         j   = (int64_t) y - cursor->y;
    int                   x0;
    int                   x1;

    if ((j < 0) || (j >= cursor->height) || !columns(cursor->x, cursor->width, left, right, &x0, &x1))
        return;
    for (int x = x0; x < x1; x++)
        for (int k = 0; k < (1 << cursor->x_shift); k++) {
            const int column = x * (1 << cursor->x_shift) + k;

            line[column] = cursor_pixel(src, cursor, x - cursor->x, (int) j, line[column]);
        }
}

/* Whether a key matches the line's pixel d, as a blit's destination key; OFF matches every pixel. */
static int
shows_over(const gfx3d_color_key_t *key, uint32_t d)
{
    return (key->mode == GFX3D_KEY_OFF) || gfx3d_color_key_matches(key, d);
}

/* Whether an overlay shows its source: 4:2:2 pairs, planes of 4:2:0 and 4:1:0, or RGB. */
static int
overlay_yuv(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_YUYV) || (f == GFX3D_FMT_UYVY) || gfx3d_chroma_log2(f);
}

static int
overlay_rgb_source(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_ARGB1555) || (f == GFX3D_FMT_RGB565) || (f == GFX3D_FMT_ARGB8888);
}

/* Whether a source reads U and V from planes of their own at their own steps. */
static int
overlay_planar_steps(const gfx3d_overlay_t *o)
{
    return o->planar_steps && gfx3d_chroma_log2(o->source.format);
}

/* The pair chroma_x steps from: src_x / 2, rounded down. */
static int
overlay_pair_origin(const gfx3d_overlay_t *o)
{
    return (int) (((int64_t) o->src_x - (o->src_x & 1)) / 2);
}

/* bytes of memory at a, which lie wholly inside it, or with wrap each modulo its size; ok cleared where they do not. */
static uint32_t
overlay_read(const gfx3d_memory_t *m, uint32_t a, unsigned int bytes, int wrap, int *ok)
{
    uint32_t v = 0;

    if (wrap && m->size) {
        for (unsigned int i = 0; i < bytes; i++)
            v |= gfx3d_read_mem(m, (a + i) & (m->size - 1), 1) << (8 * i);
        return v;
    }
    if ((a >= m->size) || ((m->size - a) < bytes)) {
        *ok = 0;
        return 0;
    }
    return gfx3d_read_mem(m, a, bytes);
}

/* Plane k's source row *r as its blank rows place it: 0 where active_rows[k] leaves it blank, else 1 and *r the row
   of memory it reads, r - blank_top[k]. */
static inline int
overlay_active_row(const gfx3d_overlay_t *o, unsigned int k, int *r)
{
    const int64_t row = (int64_t) *r - o->blank_top[k];

    if (!o->active_rows[k])
        return 1;
    if ((row < 0) || (row >= o->active_rows[k]))
        return 0;
    *r = (int) row;
    return 1;
}

/* Channel c (Y, U, V; or red, green, blue) of plane k's blank texel: byte 2 - c of blank[k]. */
static inline int32_t
overlay_blank(const gfx3d_overlay_t *o, unsigned int k, unsigned int c)
{
    return (int32_t) ((o->blank[k] >> (16 - 8 * c)) & 0xff);
}

/* A YUV source's stored U or V as the filters take it, about 128: with signed_chroma two's complement, as Apple's
   'yuv2' stores them, its top bit flipped. */
static inline int32_t
overlay_stored_chroma(const gfx3d_overlay_t *o, uint32_t stored)
{
    return (int32_t) (stored ^ (o->signed_chroma ? 0x80 : 0));
}

/* U (index 0) or V (1) of texel (u, v) of its own plane, or its blank. */
static int32_t
overlay_plane_byte(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, unsigned int index, int u, int v, int *ok)
{
    if (!overlay_active_row(o, 1, &v))
        return overlay_blank(o, 1, 1 + index);
    return overlay_stored_chroma(o, overlay_read(m, gfx3d_address(&o->chroma[index], u, v, 1), 1, o->source.wrap, ok));
}

/* floor(a / 2^n). */
static int32_t
floor_shift(int64_t a, unsigned int n)
{
    return (int32_t) ((a >= 0) ? (a >> n) : -((-a + ((int64_t) 1 << n) - 1) >> n));
}

/* v held to 0 to 255. */
static inline int32_t
hold_byte(int64_t v)
{
    return (int32_t) ((v < 0) ? 0 : ((v > 255) ? 255 : v));
}

/* An overlay's pixel: its RGB888, and the bytes its matrix takes, V (or red) in 23:16, Y (green) in 15:8 and U (blue)
   in 7:0, for a video key ahead of the matrix; an RGB source without rgb_matrix its RGB888 again. */
typedef struct overlay_pixel_t {
    uint32_t rgb;
    uint32_t lanes;
} overlay_pixel_t;

/* Y, U and V, each held to 0 to 255, as a pixel's lanes. */
static uint32_t
overlay_lanes(int32_t y, int32_t u, int32_t v)
{
    return ((uint32_t) hold_byte(v) << 16) | ((uint32_t) hold_byte(y) << 8) | (uint32_t) hold_byte(u);
}

/* The subpicture's blend into Y, U and V (c) at column i of overlay line j, as gfx3d_subpicture_t says. */
static void
overlay_subpicture(const gfx3d_memory_t *mem, const gfx3d_subpicture_t *sp, uint32_t i, uint32_t j, int32_t c[3])
{
    const int             su = (int) ((sp->x_phase + i * sp->x_step) >> 16);
    const int             sv = (int) ((sp->y_phase + j * sp->y_step) >> 16);
    const gfx3d_memory_t *m  = gfx3d_buffer_memory(mem, &sp->pixels);
    uint32_t              cc = sp->color_contrast;
    int                   ok = 1;
    uint32_t              entry;
    int                   n;
    int                   k;

    if ((su < sp->left) || (su > sp->right) || (sv < sp->top) || (sv > sp->bottom))
        return;
    n = (int) (overlay_read(m, gfx3d_address(&sp->pixels, su >> 2, sv - sp->top, 1), 1, sp->wrap, &ok) >> ((su & 3) * 2)) & 3;
    if (!ok)
        return;
    if ((sp->hl_right > sp->hl_left) && (sp->hl_bottom > sp->hl_top) && (su >= sp->hl_left) && (su <= sp->hl_right)
        && (sv >= sp->hl_top) && (sv <= sp->hl_bottom))
        cc = sp->highlight;
    k = (int) (cc >> (4 * n)) & 15;
    if (!k)
        return;
    entry = sp->palette[(cc >> (16 + 4 * n)) & 15];
    for (int ch = 0; ch < 3; ch++)
        c[ch] = (c[ch] * (15 - k) + (int32_t) ((entry >> (16 - 8 * ch)) & 0xff) * k + 7) / 15;
}

/* Y, U and V through matrix m to RGB888, then the overlay's palette as a gamma ramp. */
static uint32_t
overlay_matrix(const gfx3d_overlay_t *o, const gfx3d_yuv_matrix_t *m, int32_t y, int32_t u, int32_t v)
{
    return ramp_rgb(gfx3d_yuv_argb(m, 0, y, u, v) & 0xffffff, o->palette);
}

/* Y, U and V of overlay pixel i of line j through its gains and subpicture, or its controls, and its matrix to RGB888,
   then its palette as a gamma ramp; its lanes the matrix's bytes, ahead of the controls. */
static overlay_pixel_t
overlay_rgb(const gfx3d_memory_t *mem, const gfx3d_overlay_t *o, uint32_t i, uint32_t j, int32_t y, int32_t u, int32_t v)
{
    const gfx3d_video_controls_t *c = &o->controls;
    const gfx3d_video_gains_t    *g = &o->gains;
    overlay_pixel_t               p;
    int64_t                       cb;
    int64_t                       cr;

    if (g->enable || !c->enable) {
        int32_t yuv[3] = { y, u, v };

        if (g->enable) {
            yuv[0] = hold_byte((int64_t) y + g->brightness);
            yuv[1] = 128 + floor_shift((int64_t) (u - 128) * g->u_gain, g->shift);
            yuv[2] = 128 + floor_shift((int64_t) (v - 128) * g->v_gain, g->shift);
        }
        if (o->subpicture.enable)
            overlay_subpicture(mem, &o->subpicture, i >> o->hold_log2, j, yuv);
        p.lanes = overlay_lanes(yuv[0], yuv[1], yuv[2]);
        p.rgb   = overlay_matrix(o, gfx3d_yuv_matrix_of(&o->yuv), yuv[0], yuv[1], yuv[2]);
        return p;
    }
    p.lanes = overlay_lanes(y, u, v);
    cb      = (int64_t) u - 128;
    cr      = (int64_t) v - 128;
    /* C's division rounds towards 0, as the controls do */
    y     = (int32_t) (((int64_t) y - 16) * c->contrast / 4096 + c->brightness);
    u     = (int32_t) ((cb * c->cosine - cr * c->sine) / 4096);
    v     = (int32_t) ((cr * c->cosine + cb * c->sine) / 4096);
    p.rgb = overlay_matrix(o, &o->yuv, y, u, v);
    return p;
}

/* An RGB source's filtered RGB888 rgb as it shows: with rgb_matrix through the matrix as a YUV pixel of Y its green, U
   its blue and V its red, and the palette; else as it is, its palette met ahead of the filters. Its lanes are rgb. */
static overlay_pixel_t
overlay_rgb_matrix(const gfx3d_overlay_t *o, uint32_t rgb)
{
    overlay_pixel_t p = { rgb, rgb };

    if (o->rgb_matrix)
        p.rgb = overlay_matrix(o, gfx3d_yuv_matrix_of(&o->yuv), (int32_t) ((rgb >> 8) & 0xff), (int32_t) (rgb & 0xff),
                               (int32_t) ((rgb >> 16) & 0xff));
    return p;
}

/* The bytes of 4:2:2 pair p of row v, its two texels read apart. */
static uint32_t
overlay_pair(const gfx3d_memory_t *m, const gfx3d_surface_t *sf, int p, int v, int *ok)
{
    const int u = (int) ((uint32_t) p * 2);

    return overlay_read(m, gfx3d_address(&sf->buffer, u, v, 2), 2, sf->wrap, ok)
        | (overlay_read(m, gfx3d_address(&sf->buffer, (int) ((uint32_t) u | 1u), v, 2), 2, sf->wrap, ok) << 16);
}

/* Y of texel (u, v). */
static int32_t
overlay_luma(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, int u, int v, int *ok)
{
    const gfx3d_surface_t *sf = &o->source;

    if (!overlay_active_row(o, 0, &v))
        return overlay_blank(o, 0, 0);
    if (gfx3d_chroma_log2(sf->format))
        return (int32_t) overlay_read(m, gfx3d_address(&sf->buffer, u, v, 1), 1, sf->wrap, ok);
    return (int32_t) gfx3d_pair_luma(sf->format, overlay_pair(m, sf, u >> 1, v, ok), (unsigned int) u & 1);
}

/* U (index 0) or V (1) of pair p of row v: those of its first pixel. */
static int32_t
overlay_chroma(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, int p, int v, unsigned int index, int *ok)
{
    const gfx3d_surface_t *sf    = &o->source;
    const unsigned int     shift = gfx3d_chroma_log2(sf->format);

    if (shift)
        return overlay_plane_byte(m, o, index, (int) ((uint32_t) p * 2) >> shift, v >> shift, ok);
    if (!overlay_active_row(o, 1, &v))
        return overlay_blank(o, 1, 1 + index);
    return overlay_stored_chroma(o, (gfx3d_pair_chroma(sf->format, overlay_pair(m, sf, p, v, ok)) >> (8 * index)) & 0xff);
}

/* a / d rounded down, d above 0. */
static int64_t
floor_div(int64_t a, int64_t d)
{
    return (a >= 0) ? (a / d) : -((d - 1 - a) / d);
}

/* An axis walked along a line: at distance k its place, the accumulator over the denominator rounded down as
   gfx3d_step_place gives it, and what is left; carried from k to k + 1 without a division, but afresh where an
   accumulator that is not held wraps. */
typedef struct overlay_walk_t {
    const gfx3d_step_t *s;
    int                 at; /* whether k is placed */
    uint32_t            k;
    uint32_t            acc; /* not held: the accumulator modulo 2^32 */
    int64_t             place;
    uint64_t            left;
    uint64_t            den;
    int                 den_log2; /* of a denominator a power of 2, else -1 */
    int64_t             whole;    /* the step over den, rounded down, and what is left */
    uint64_t            part;
} overlay_walk_t;

static void
overlay_walk_init(overlay_walk_t *w, const gfx3d_step_t *s)
{
    const int64_t den  = s->denominator ? s->denominator : 1;
    const int64_t step = s->clamp ? (int64_t) (int32_t) s->step : (int64_t) s->step;

    memset(w, 0, sizeof(*w));
    w->s        = s;
    w->den      = (uint64_t) den;
    w->den_log2 = -1;
    for (int n = 0; n < 33; n++)
        if (((int64_t) 1 << n) == den)
            w->den_log2 = n;
    w->whole = floor_div(step, den);
    w->part  = (uint64_t) (step - w->whole * den);
}

/* Places distance k afresh, by division. */
__attribute__((noinline)) static void
overlay_walk_place(overlay_walk_t *w, uint32_t k)
{
    const gfx3d_step_t *s = w->s;

    if (s->clamp) {
        const int64_t acc = (int64_t) (int32_t) s->phase + (int64_t) k * (int32_t) s->step;

        w->place = floor_div(acc, (int64_t) w->den);
        w->left  = (uint64_t) (acc - w->place * (int64_t) w->den);
    } else {
        w->acc   = s->phase + k * s->step;
        w->place = (int64_t) (w->acc / w->den);
        w->left  = w->acc % w->den;
    }
    w->k  = k;
    w->at = 1;
}

/* Places distance k: from k - 1 on, else afresh. */
static inline void
overlay_walk_to(overlay_walk_t *w, uint32_t k)
{
    const gfx3d_step_t *s = w->s;

    if (w->at && (k == w->k))
        return;
    if (!w->at || (k != (w->k + 1)) || (!s->clamp && ((uint32_t) (w->acc + s->step) < w->acc))) {
        overlay_walk_place(w, k);
        return;
    }
    w->acc += s->step;
    w->place += w->whole;
    w->left += w->part;
    if (w->left >= w->den) {
        w->left -= w->den;
        w->place++;
    }
    w->k = k;
}

/* The weight of 256 of the place's next texel, as gfx3d_step_weight gives it. */
static uint32_t
overlay_walk_weight(const overlay_walk_t *w)
{
    return (uint32_t) ((w->den_log2 >= 0) ? ((w->left << 8) >> w->den_log2) : ((w->left << 8) / w->den));
}

/* An axis's taps at distance k: its texel, and where it filters the next and the next's weight of 256, a half with
   halves where the next pixel's texel is two or more on. */
typedef struct overlay_tap_t {
    int      t;
    int      t1;
    uint32_t w;
} overlay_tap_t;

/* The texel an axis reads at its walker's distance, as gfx3d_step_texel gives it, and its place before a held axis
   holds it. */
static inline int
overlay_walk_texel(const overlay_walk_t *w, int origin, int64_t *placed)
{
    if (w->s->clamp) {
        *placed = origin + w->place;
        return gfx3d_step_hold(w->s, *placed);
    }
    *placed = (int) ((uint32_t) origin + (uint32_t) w->place);
    return (int) *placed;
}

/* An axis's taps at distance k from its walkers, w[1] a distance ahead for halves. */
static inline overlay_tap_t
overlay_walk_tap(const gfx3d_overlay_t *o, overlay_walk_t w[2], int origin, uint32_t k, int filter)
{
    const gfx3d_step_t *s = w[0].s;
    overlay_tap_t       tap;
    int64_t             t;

    overlay_walk_to(&w[0], k);
    tap.t  = overlay_walk_texel(&w[0], origin, &t);
    tap.t1 = tap.t;
    tap.w  = 0;
    if (!filter)
        return tap;
    tap.t1 = s->clamp ? gfx3d_step_hold(s, t + 1) : ((tap.t < s->limit) ? (tap.t + 1) : tap.t);
    tap.w  = overlay_walk_weight(&w[0]);
    if (o->halves) {
        int64_t ahead;

        overlay_walk_to(&w[1], k + 1);
        if (((int64_t) overlay_walk_texel(&w[1], origin, &ahead) - tap.t) >= 2)
            tap.w = 128;
    }
    return tap;
}

static void
overlay_walks_init(overlay_walk_t w[2], const gfx3d_step_t *s)
{
    overlay_walk_init(&w[0], s);
    overlay_walk_init(&w[1], s);
}

static overlay_tap_t
overlay_tap(const gfx3d_overlay_t *o, const gfx3d_step_t *s, int origin, uint32_t k, int filter)
{
    overlay_walk_t w[2];

    overlay_walks_init(w, s);
    return overlay_walk_tap(o, w, origin, k, filter);
}

/* a and b weighed by the top weight_bits of w of 256, rounding. */
static int32_t
overlay_weigh(const gfx3d_overlay_t *o, int32_t a, int32_t b, uint32_t w)
{
    const unsigned int n = (o->weight_bits && (o->weight_bits < 8)) ? o->weight_bits : 8;
    const int32_t      f = (int32_t) (w >> (8 - n));

    return (a * ((1 << n) - f) + b * f + (1 << (n - 1))) >> n;
}

/* The RGB888 of an RGB source's texel (u, v) as the filters take it, through the palette but with rgb_matrix, or its
   blank. */
static uint32_t
overlay_color(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, int u, int v, int *ok)
{
    const gfx3d_surface_t *sf    = &o->source;
    const unsigned int     bytes = gfx3d_bytes_per_pixel(sf->format);

    if (!overlay_active_row(o, 0, &v))
        return o->blank[0] & 0xffffff;
    return layer_color(sf->format, overlay_read(m, gfx3d_address(&sf->buffer, u, v, bytes), bytes, sf->wrap, ok), o->widen,
                       o->rgb_matrix ? NULL : o->palette);
}

/* Channel c of texel t (pair t for U and V) of row v: Y (0), U (1) or V (2) of a YUV source, red (0), green (1) or
   blue (2) of an RGB one. */
static int32_t
overlay_texel(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, unsigned int channel, int t, int v, int *ok)
{
    if (!overlay_yuv(o->source.format))
        return (int32_t) ((overlay_color(m, o, t, v, ok) >> (16 - 8 * channel)) & 0xff);
    return channel ? overlay_chroma(m, o, t, v, channel - 1, ok) : overlay_luma(m, o, t, v, ok);
}

/* Channel c of the source at taps x and y: between the rows first, then along x. */
static int32_t
overlay_value(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, unsigned int channel, const overlay_tap_t *x,
              const overlay_tap_t *y, int *ok)
{
    int32_t a = overlay_texel(m, o, channel, x->t, y->t, ok);
    int32_t b;

    if (y->w)
        a = overlay_weigh(o, a, overlay_texel(m, o, channel, x->t, y->t1, ok), y->w);
    if (!x->w)
        return a;
    b = overlay_texel(m, o, channel, x->t1, y->t, ok);
    if (y->w)
        b = overlay_weigh(o, b, overlay_texel(m, o, channel, x->t1, y->t1, ok), y->w);
    return overlay_weigh(o, a, b, x->w);
}

/* An axis's four taps at distance k with kernels: their texels and phase. */
typedef struct overlay_taps_t {
    int          t[4];
    unsigned int phase;
} overlay_taps_t;

static inline overlay_taps_t
overlay_walk_taps(overlay_walk_t *w, int origin, uint32_t k, unsigned int spacing)
{
    overlay_taps_t taps;
    int64_t        n;

    overlay_walk_to(w, k);
    n          = w->place - 1;
    taps.phase = overlay_walk_weight(w) >> 5;
    for (int t = 0; t < 4; t++)
        taps.t[t] = gfx3d_step_hold(w->s, origin + (n + t) * ((int64_t) 1 << spacing));
    return taps;
}

static overlay_taps_t
overlay_taps(const gfx3d_step_t *s, int origin, uint32_t k, unsigned int spacing)
{
    overlay_walk_t w;

    overlay_walk_init(&w, s);
    return overlay_walk_taps(&w, origin, k, spacing);
}

/* floor((s + 2^(n - 1)) / 2^n) clamped to 0 to 255: a kernel's sum of 32nds (n 5), or a two-tap blend's of 2^n. */
static int32_t
overlay_round(int64_t s, unsigned int n)
{
    return hold_byte(floor_shift(s + ((int64_t) 1 << (n - 1)), n));
}

static int32_t
overlay_kernel_round(int64_t s)
{
    return overlay_round(s, 5);
}

/* What a column of the source gives: Y, U and V of a pair, the channels of an RGB texel, or U or V of its plane. */
typedef enum overlay_plane_t {
    OVERLAY_PLANE_Y,
    OVERLAY_PLANE_UV,
    OVERLAY_PLANE_RGB,
    OVERLAY_PLANE_U,
    OVERLAY_PLANE_V
} overlay_plane_t;

#define OVERLAY_COLUMNS 64

/* Column t of a plane filtered along y, and whether the texels it read lie inside memory. */
typedef struct overlay_column_t {
    int     filled;
    int     t;
    int     ok;
    int32_t v[3];
} overlay_column_t;

/* A channel of a plane read a byte a texel: texel t of row r at base[r] + t * stride, its stored byte flipped by
   flip, or blank[r] (not -1) where the row is blank. */
typedef struct overlay_bytes_t {
    unsigned int stride;
    uint32_t     flip;
    uint32_t     base[4];
    int32_t      blank[4];
} overlay_bytes_t;

#define OVERLAY_SPAN 4096

/* A plane's columns of the whole line filtered along y ahead of its pixels, texels lo to lo + n - 1; n 0 where the
   line's taps reach further, or a texel lies outside memory. */
typedef struct overlay_span_t {
    int     lo;
    int     n;
    uint8_t v[2][OVERLAY_SPAN];
} overlay_span_t;

/* A plane's columns filtered along y at rows of weights w, those of reads read, the sum rounded at shift, for the
   line's pixels to look up again: a span of the line's, or a cache. Its channels read a byte a texel where bytes is
   set. */
typedef struct overlay_columns_t {
    overlay_plane_t  plane;
    unsigned int     spacing;
    int              rows[4];
    int32_t          w[4];
    int              reads[4];
    unsigned int     shift;
    int              bytes;
    overlay_bytes_t  ch[2];
    overlay_span_t   span;
    overlay_column_t c[OVERLAY_COLUMNS];
} overlay_columns_t;

static unsigned int
overlay_plane_values(overlay_plane_t plane)
{
    return (plane == OVERLAY_PLANE_RGB) ? 3 : ((plane == OVERLAY_PLANE_UV) ? 2 : 1);
}

/* The values of texel (or pair) t of row v. */
static void
overlay_plane_texel(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, overlay_plane_t plane, int t, int v, int32_t out[3],
                    int *ok)
{
    switch (plane) {
        case OVERLAY_PLANE_RGB:
            {
                const uint32_t c = overlay_color(m, o, t, v, ok);

                for (unsigned int ch = 0; ch < 3; ch++)
                    out[ch] = (int32_t) ((c >> (16 - 8 * ch)) & 0xff);
                break;
            }
        case OVERLAY_PLANE_UV:
            out[0] = overlay_texel(m, o, 1, t, v, ok);
            out[1] = overlay_texel(m, o, 2, t, v, ok);
            break;
        case OVERLAY_PLANE_U:
        case OVERLAY_PLANE_V:
            out[0] = overlay_plane_byte(m, o, plane - OVERLAY_PLANE_U, t, v, ok);
            break;
        default:
            out[0] = overlay_texel(m, o, 0, t, v, ok);
            break;
    }
}

/* Channel b's texel t of row r, as overlay_luma, overlay_chroma and overlay_plane_byte read it. */
static inline int32_t
overlay_bytes_texel(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, const overlay_bytes_t *b, unsigned int r, int t,
                    int *ok)
{
    if (b->blank[r] >= 0)
        return b->blank[r];
    return (int32_t) (overlay_read(m, b->base[r] + (uint32_t) t * b->stride, 1, o->source.wrap, ok) ^ b->flip);
}

/* Column t of a plane filtered along y, from its cache or read and filtered into it. */
static const int32_t *
overlay_column(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, overlay_columns_t *cols, int t, int *ok)
{
    const unsigned int n = overlay_plane_values(cols->plane);
    overlay_column_t  *c = &cols->c[((uint32_t) t >> cols->spacing) % OVERLAY_COLUMNS];

    if (!c->filled || (c->t != t)) {
        int64_t s[3] = { 0, 0, 0 };

        c->filled = 1;
        c->t      = t;
        c->ok     = 1;
        for (unsigned int r = 0; r < 4; r++) {
            int32_t texel[3];

            if (!cols->reads[r])
                continue;
            if (!cols->bytes)
                overlay_plane_texel(m, o, cols->plane, t, cols->rows[r], texel, &c->ok);
            else
                for (unsigned int ch = 0; ch < n; ch++)
                    texel[ch] = overlay_bytes_texel(m, o, &cols->ch[ch], r, t, &c->ok);
            for (unsigned int ch = 0; ch < n; ch++)
                s[ch] += (int64_t) cols->w[r] * texel[ch];
        }
        for (unsigned int ch = 0; ch < n; ch++)
            c->v[ch] = overlay_round(s[ch], cols->shift);
    }
    if (!c->ok)
        *ok = 0;
    return c->v;
}

/* A plane's values at x taps x of weights w through its columns' cache. */
__attribute__((noinline)) static void
overlay_kernel_cached(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, overlay_columns_t *cols, const overlay_taps_t *x,
                      const int8_t *w, int32_t out[3], int *ok)
{
    const unsigned int n    = overlay_plane_values(cols->plane);
    int64_t            s[3] = { 0, 0, 0 };

    for (unsigned int t = 0; t < 4; t++) {
        const int32_t *v;

        if (!w[t])
            continue;
        v = overlay_column(m, o, cols, x->t[t], ok);
        for (unsigned int ch = 0; ch < n; ch++)
            s[ch] += (int64_t) w[t] * v[ch];
    }
    for (unsigned int ch = 0; ch < n; ch++)
        out[ch] = overlay_kernel_round(s[ch]);
}

/* A plane's values at x taps x of weights w, the columns filtered along y first: from the line's span where the
   taps lie in it, which every texel of read, else through the cache. */
static inline void
overlay_kernel_value(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, overlay_columns_t *cols, const overlay_taps_t *x,
                     const int8_t *w, int32_t out[3], int *ok)
{
    const overlay_span_t *sp = &cols->span;
    const uint32_t        n  = (uint32_t) sp->n;

    if (((uint32_t) (x->t[0] - sp->lo) < n) && ((uint32_t) (x->t[1] - sp->lo) < n) && ((uint32_t) (x->t[2] - sp->lo) < n)
        && ((uint32_t) (x->t[3] - sp->lo) < n)) {
        for (unsigned int ch = 0; ch < overlay_plane_values(cols->plane); ch++) {
            const uint8_t *v = sp->v[ch] - sp->lo;

            out[ch] = overlay_kernel_round(w[0] * v[x->t[0]] + w[1] * v[x->t[1]] + w[2] * v[x->t[2]] + w[3] * v[x->t[3]]);
        }
        return;
    }
    overlay_kernel_cached(m, o, cols, x, w, out, ok);
}

/* The line's columns of the overlay's planes with kernels: Y or RGB, and U and V, or U and V apart; and its axes
   along x, Y's and the chroma's. */
typedef struct overlay_kernel_line_t {
    overlay_columns_t luma;
    overlay_columns_t chroma[2];
    overlay_walk_t    x;
    overlay_walk_t    c[2];
} overlay_kernel_line_t;

static void
overlay_columns_init(overlay_columns_t *cols, overlay_plane_t plane, unsigned int spacing)
{
    memset(cols->c, 0, sizeof(cols->c));
    cols->plane   = plane;
    cols->spacing = spacing;
    cols->bytes   = 0;
    cols->span.n  = 0;
}

/* Through a kernel at rows' phase, the rows of weight 0 read not at all. */
static void
overlay_columns_kernel(overlay_columns_t *cols, overlay_plane_t plane, unsigned int spacing, const overlay_taps_t *rows,
                       const int8_t (*kernel)[4])
{
    overlay_columns_init(cols, plane, spacing);
    cols->shift = 5;
    for (unsigned int r = 0; r < 4; r++) {
        cols->rows[r]  = rows->t[r];
        cols->w[r]     = kernel[rows->phase][r];
        cols->reads[r] = cols->w[r] != 0;
    }
}

/* Through a two-tap blend of row's texel and, where it weighs one, its next (overlay_value), at weight_bits. */
static void
overlay_columns_two_tap(overlay_columns_t *cols, const gfx3d_overlay_t *o, overlay_plane_t plane, const overlay_tap_t *row)
{
    const unsigned int n = (o->weight_bits && (o->weight_bits < 8)) ? o->weight_bits : 8;
    const int32_t      f = (int32_t) (row->w >> (8 - n));

    overlay_columns_init(cols, plane, 0);
    cols->shift = n;
    for (unsigned int r = 0; r < 4; r++) {
        cols->rows[r]  = r ? row->t1 : row->t;
        cols->w[r]     = (r > 1) ? 0 : (r ? f : ((1 << n) - f));
        cols->reads[r] = !r || ((r == 1) && row->w);
    }
}

/* Channel ch of a plane as bytes stride apart from byte at of buffer b's rows, its blank rows plane k's
   (overlay_active_row) of value blank, its stored bytes flipped by flip. A buffer not of plain rows reads as its
   plane does. */
static void
overlay_columns_bytes(overlay_columns_t *cols, const gfx3d_overlay_t *o, unsigned int ch, const gfx3d_buffer_t *b,
                      unsigned int stride, uint32_t at, unsigned int k, int32_t blank, uint32_t flip)
{
    overlay_bytes_t *c = &cols->ch[ch];

    if ((b->layout != GFX3D_LAYOUT_ROWS) || (ch && !cols->bytes))
        return;
    cols->bytes = 1;
    c->stride   = stride;
    c->flip     = flip;
    for (unsigned int r = 0; r < 4; r++) {
        int v = cols->rows[r];

        c->blank[r] = overlay_active_row(o, k, &v) ? -1 : blank;
        c->base[r]  = gfx3d_address(b, 0, v, 1) + at;
    }
}

/* The texels the taps of distances k0 to k1 along an axis read, as lo and hi: from its place at each end, which the
   others lie between unless an accumulator that is not held wraps (their pixels then read through the cache), its
   taps from place - 1 to place + 2 spacing apart, held. */
static void
overlay_reach(overlay_walk_t *w, int origin, unsigned int spacing, uint32_t k0, uint32_t k1, int *lo, int *hi)
{
    const gfx3d_step_t *s = w->s;
    int64_t             p0;
    int64_t             p1;

    overlay_walk_to(w, k1);
    p1 = w->place;
    overlay_walk_to(w, k0);
    p0 = w->place;
    if (p0 > p1) {
        const int64_t t = p0;

        p0 = p1;
        p1 = t;
    }
    *lo = gfx3d_step_hold(s, origin + (p0 - 1) * ((int64_t) 1 << spacing));
    *hi = gfx3d_step_hold(s, origin + (p1 + 2) * ((int64_t) 1 << spacing));
}

/* A plane's span of texels lo to hi, filtered along y once for the line from its byte channels; none where it is
   longer than a span holds or a texel it reads lies outside memory. */
static void
overlay_span_fill(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, overlay_columns_t *cols, int lo, int hi)
{
    const unsigned int n  = overlay_plane_values(cols->plane);
    overlay_span_t    *sp = &cols->span;
    int                ok = 1;
    int32_t            sum[OVERLAY_SPAN];
    int                count;

    sp->n = 0;
    if (!cols->bytes || (hi < lo) || (((int64_t) hi - lo) >= OVERLAY_SPAN))
        return;
    count = hi - lo + 1;
    for (unsigned int ch = 0; ch < n; ch++) {
        const overlay_bytes_t *b = &cols->ch[ch];

        memset(sum, 0, sizeof(sum[0]) * (size_t) count);
        for (unsigned int r = 0; r < 4; r++) {
            const int32_t  w     = cols->w[r];
            const uint32_t first = b->base[r] + (uint32_t) lo * b->stride;
            const uint32_t at    = (o->source.wrap && m->size) ? (first & (m->size - 1)) : first;
            const uint64_t bytes = (uint64_t) (count - 1) * b->stride + 1;

            if (!cols->reads[r])
                continue;
            if (b->blank[r] >= 0) {
                for (int t = 0; t < count; t++)
                    sum[t] += w * b->blank[r];
            } else if (!m->pages && (at < m->size) && (((uint64_t) m->size - at) >= bytes)) {
                const uint8_t *p = m->base + at; /* the row's texels as they lie */

                for (int t = 0; t < count; t++)
                    sum[t] += w * (int32_t) (p[(size_t) t * b->stride] ^ b->flip);
            } else
                for (int t = 0; t < count; t++)
                    sum[t] += w * overlay_bytes_texel(m, o, b, r, lo + t, &ok);
        }
        for (int t = 0; t < count; t++)
            sp->v[ch][t] = (uint8_t) overlay_round(sum[t], cols->shift);
    }
    if (ok) {
        sp->lo = lo;
        sp->n  = count;
    }
}

/* The byte channels of a YUV source's Y (luma) and of its pairs' U and V (chroma, not with planar steps), where they
   read a byte a texel: a plane of its own; a 4:2:2 source's bytes where it wraps, as its pairs then read byte by
   byte. */
static void
overlay_source_bytes(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, overlay_columns_t *luma, overlay_columns_t *chroma)
{
    const gfx3d_format_t f      = o->source.format;
    const int            packed = (f == GFX3D_FMT_YUYV) || (f == GFX3D_FMT_UYVY);
    const uint32_t       uyvy   = f == GFX3D_FMT_UYVY;

    if (!packed) {
        overlay_columns_bytes(luma, o, 0, &o->source.buffer, 1, 0, 0, overlay_blank(o, 0, 0), 0);
        return;
    }
    if (!o->source.wrap || !m->size)
        return;
    overlay_columns_bytes(luma, o, 0, &o->source.buffer, 2, uyvy, 0, overlay_blank(o, 0, 0), 0);
    for (unsigned int c = 0; c < 2; c++) /* U, then V, of each pair */
        overlay_columns_bytes(chroma, o, c, &o->source.buffer, 4, 2 * c + !uyvy, 1, overlay_blank(o, 1, 1 + c),
                              (uint32_t) overlay_stored_chroma(o, 0));
}

/* The line's planes for its distances k0 to k1 along x of source memory m: their rows, their byte channels, and
   their spans. */
static void
overlay_kernel_line_init(overlay_kernel_line_t *l, const gfx3d_memory_t *m, const gfx3d_overlay_t *o, uint32_t row, uint32_t k0,
                         uint32_t k1)
{
    const gfx3d_overlay_kernels_t *kn   = o->kernels;
    const overlay_taps_t           rows = overlay_taps(&o->step_y, o->src_y, row, 0);
    const uint32_t                 flip = (uint32_t) overlay_stored_chroma(o, 0);
    int                            lo;
    int                            hi;

    overlay_walk_init(&l->x, &o->step_x);
    if (!overlay_yuv(o->source.format)) {
        overlay_columns_kernel(&l->luma, OVERLAY_PLANE_RGB, kn->x_spacing_log2[0], &rows, kn->taps[1][0]);
        return;
    }
    overlay_columns_kernel(&l->luma, OVERLAY_PLANE_Y, kn->x_spacing_log2[0], &rows, kn->taps[1][0]);
    overlay_columns_kernel(&l->chroma[0], OVERLAY_PLANE_UV, kn->x_spacing_log2[1], &rows, kn->taps[1][1]);
    overlay_source_bytes(m, o, &l->luma, &l->chroma[0]);
    overlay_reach(&l->x, o->src_x, kn->x_spacing_log2[0], k0, k1, &lo, &hi);
    overlay_span_fill(m, o, &l->luma, lo, hi);
    if (overlay_planar_steps(o)) {
        const overlay_taps_t chroma_rows = overlay_taps(&o->planar_y, o->chroma_src_y, row, 0);

        for (unsigned int p = 0; p < 2; p++) {
            overlay_columns_kernel(&l->chroma[p], (overlay_plane_t) (OVERLAY_PLANE_U + p), kn->x_spacing_log2[1], &chroma_rows,
                                   kn->taps[1][1]);
            overlay_columns_bytes(&l->chroma[p], o, 0, &o->chroma[p], 1, 0, 1, overlay_blank(o, 1, 1 + p), flip);
            overlay_walk_init(&l->c[p], &o->planar_x[p]);
            overlay_reach(&l->c[p], o->chroma_src_x[p], kn->x_spacing_log2[1], k0, k1, &lo, &hi);
            overlay_span_fill(m, o, &l->chroma[p], lo, hi);
        }
        return;
    }
    overlay_walk_init(&l->c[0], &o->chroma_x);
    if (o->chroma_x.denominator)
        overlay_reach(&l->c[0], overlay_pair_origin(o), kn->x_spacing_log2[1], k0, k1, &lo, &hi);
    else { /* the pairs of Y's taps */
        overlay_reach(&l->x, o->src_x, kn->x_spacing_log2[0], k0, k1, &lo, &hi);
        lo >>= 1;
        hi >>= 1;
    }
    overlay_span_fill(m, o, &l->chroma[0], lo, hi);
}

/* The overlay's pixel at pixel i of line j, k = i >> hold_log2, through its kernels; 0 where a texel it reads lies
   outside memory. */
static int
overlay_kernel_sample(const gfx3d_memory_t *mem, const gfx3d_memory_t *m, const gfx3d_overlay_t *o, uint32_t i, uint32_t k,
                      uint32_t j, overlay_kernel_line_t *l, overlay_pixel_t *px)
{
    const gfx3d_overlay_kernels_t *kn = o->kernels;
    const overlay_taps_t           x  = overlay_walk_taps(&l->x, o->src_x, k, kn->x_spacing_log2[0]);
    int                            ok = 1;
    int32_t                        luma[3];
    int32_t                        uv[3];

    overlay_kernel_value(m, o, &l->luma, &x, kn->taps[0][0][x.phase], luma, &ok);
    if (!overlay_yuv(o->source.format)) {
        *px = overlay_rgb_matrix(o, ((uint32_t) luma[0] << 16) | ((uint32_t) luma[1] << 8) | (uint32_t) luma[2]);
        return ok;
    }
    if (overlay_planar_steps(o)) {
        for (unsigned int p = 0; p < 2; p++) {
            const overlay_taps_t c = overlay_walk_taps(&l->c[p], o->chroma_src_x[p], k, kn->x_spacing_log2[1]);

            overlay_kernel_value(m, o, &l->chroma[p], &c, kn->taps[0][1][c.phase], &uv[p], &ok);
        }
    } else {
        overlay_taps_t c = x;

        if (o->chroma_x.denominator)
            c = overlay_walk_taps(&l->c[0], overlay_pair_origin(o), k, kn->x_spacing_log2[1]);
        else
            for (unsigned int t = 0; t < 4; t++)
                c.t[t] = x.t[t] >> 1;
        overlay_kernel_value(m, o, &l->chroma[0], &c, kn->taps[0][1][c.phase], uv, &ok);
    }
    *px = overlay_rgb(mem, o, i, j, luma[0], uv[0], uv[1]);
    return ok;
}

/* The line's columns of a two-tap overlay's planes, Y and U and V of the pairs, blended along y between its row taps,
   and its axes along x: Y's, the pairs', the planes' with planar steps at their row cy, each with a walker a distance
   ahead for halves. */
typedef struct overlay_two_tap_line_t {
    overlay_tap_t     row;
    int               cy;
    overlay_columns_t luma;
    overlay_columns_t chroma;
    overlay_walk_t    x[2];
    overlay_walk_t    c[2];
    overlay_walk_t    p[2][2];
} overlay_two_tap_line_t;

/* The texels the taps of distances k0 to k1 along an axis read, as lo and hi: those of each end, which the others
   lie between unless an accumulator that is not held wraps (their pixels then read as they do without a span). */
static void
overlay_reach_tap(const gfx3d_overlay_t *o, overlay_walk_t w[2], int origin, uint32_t k0, uint32_t k1, int *lo, int *hi)
{
    const overlay_tap_t b = overlay_walk_tap(o, w, origin, k1, 1);
    const overlay_tap_t a = overlay_walk_tap(o, w, origin, k0, 1);

    *lo = (a.t < b.t) ? a.t : b.t;
    *hi = (a.t > b.t) ? a.t : b.t;
    *hi = (a.t1 > *hi) ? a.t1 : *hi;
    *hi = (b.t1 > *hi) ? b.t1 : *hi;
}

static void
overlay_two_tap_line_init(overlay_two_tap_line_t *l, const gfx3d_memory_t *m, const gfx3d_overlay_t *o, uint32_t row, uint32_t k0,
                          uint32_t k1)
{
    int lo;
    int hi;

    l->row = overlay_tap(o, &o->step_y, o->src_y, row, o->filter_y);
    overlay_walks_init(l->x, &o->step_x);
    overlay_walks_init(l->c, &o->chroma_x);
    overlay_columns_two_tap(&l->luma, o, OVERLAY_PLANE_Y, &l->row);
    overlay_columns_two_tap(&l->chroma, o, OVERLAY_PLANE_UV, &l->row);
    if (!overlay_yuv(o->source.format))
        return;
    if (overlay_planar_steps(o)) {
        l->cy = gfx3d_step_texel(&o->planar_y, o->chroma_src_y, row);
        for (unsigned int p = 0; p < 2; p++)
            overlay_walks_init(l->p[p], &o->planar_x[p]);
    }
    overlay_source_bytes(m, o, &l->luma, &l->chroma);
    overlay_reach_tap(o, l->x, o->src_x, k0, k1, &lo, &hi);
    overlay_span_fill(m, o, &l->luma, lo, hi);
    if (overlay_planar_steps(o) || !l->chroma.bytes)
        return;
    if (o->chroma_x.denominator)
        overlay_reach_tap(o, l->c, overlay_pair_origin(o), k0, k1, &lo, &hi);
    else { /* the pairs of Y's taps */
        lo >>= 1;
        hi >>= 1;
    }
    overlay_span_fill(m, o, &l->chroma, lo, hi);
}

/* Channel c of the source at taps x and y through the line's columns cols: from its span where x's taps lie in it,
   else as overlay_value reads it. */
static inline int32_t
overlay_two_tap_value(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, const overlay_columns_t *cols, unsigned int channel,
                      const overlay_tap_t *x, const overlay_tap_t *y, int *ok)
{
    const overlay_span_t *sp = &cols->span;
    const uint32_t        n  = (uint32_t) sp->n;

    if (((uint32_t) (x->t - sp->lo) < n) && (!x->w || ((uint32_t) (x->t1 - sp->lo) < n))) {
        const uint8_t *v = sp->v[channel ? (channel - 1) : 0] - sp->lo;

        return x->w ? overlay_weigh(o, v[x->t], v[x->t1], x->w) : v[x->t];
    }
    return overlay_value(m, o, channel, x, y, ok);
}

/* The overlay's pixel at pixel i of line j, k = i >> hold_log2, through its two-tap filters and the line's columns
   l; 0 where a texel it reads lies outside memory. m is the source's memory, mem the memory composed from. */
static int
overlay_sample(const gfx3d_memory_t *mem, const gfx3d_memory_t *m, const gfx3d_overlay_t *o, uint32_t i, uint32_t k, uint32_t j,
               overlay_two_tap_line_t *l, overlay_pixel_t *px)
{
    const overlay_tap_t *y = &l->row;
    const overlay_tap_t  x = overlay_walk_tap(o, l->x, o->src_x, k, o->filter_x);
    overlay_tap_t        c;
    int                  ok = 1;
    int32_t              luma;
    int32_t              u;
    int32_t              v;

    if (!overlay_yuv(o->source.format)) {
        uint32_t rgb = 0;

        if (!x.w && !y->w) /* the nearest texel, its colour */
            rgb = overlay_color(m, o, x.t, y->t, &ok);
        else
            for (unsigned int channel = 0; channel < 3; channel++)
                rgb |= (uint32_t) overlay_value(m, o, channel, &x, y, &ok) << (16 - 8 * channel);
        *px = overlay_rgb_matrix(o, rgb);
        return ok;
    }
    luma = overlay_two_tap_value(m, o, &l->luma, 0, &x, y, &ok);
    if (overlay_planar_steps(o)) {
        int32_t uv[2];

        for (unsigned int p = 0; p < 2; p++) {
            int64_t placed;

            overlay_walk_to(&l->p[p][0], k);
            uv[p] = overlay_plane_byte(m, o, p, overlay_walk_texel(&l->p[p][0], o->chroma_src_x[p], &placed), l->cy, &ok);
        }
        u = uv[0];
        v = uv[1];
    } else {
        if (o->chroma_x.denominator) /* the pairs at steps of their own */
            c = overlay_walk_tap(o, l->c, overlay_pair_origin(o), k, o->filter_x);
        else {
            c.t  = x.t >> 1;
            c.t1 = x.t1 >> 1;
            c.w  = 0;
        }
        u = overlay_two_tap_value(m, o, &l->chroma, 1, &c, y, &ok);
        v = overlay_two_tap_value(m, o, &l->chroma, 2, &c, y, &ok);
    }
    *px = overlay_rgb(mem, o, i, j, luma, u, v);
    return ok;
}

/* Whether the overlay shows over screen pixel (x, y), the line's pixel d, its own pixel p: by its key, or by its keys'
   mix, video comparing p's RGB888 or with video_ahead its lanes. */
static int
overlay_shows(const gfx3d_memory_t *mem, const gfx3d_overlay_t *o, int x, int y, uint32_t d, const overlay_pixel_t *p)
{
    const gfx3d_overlay_keys_t *k     = &o->keys;
    const uint32_t              video = k->video_ahead ? p->lanes : p->rgb;
    int                         g     = 0;

    if (!k->enable)
        return shows_over(&o->key, d);
    if (k->graphics.mode != GFX3D_KEY_OFF) {
        const gfx3d_memory_t *fm    = gfx3d_buffer_memory(mem, &k->frame.buffer);
        const unsigned int    bytes = gfx3d_bytes_per_pixel(k->frame.format);
        int                   ok    = 1;
        const uint32_t        raw   = overlay_read(fm, gfx3d_address(&k->frame.buffer, x + k->frame_dx, y + k->frame_dy, bytes), bytes,
                                                   k->frame.wrap, &ok);

        g = ok && gfx3d_color_key_matches(&k->graphics, raw);
    }
    return (k->mix >> (g * 2 + ((k->video.mode != GFX3D_KEY_OFF) && gfx3d_color_key_matches(&k->video, video)))) & 1;
}

/* The line's pixel d, the graphics g, with the overlay's pixel o merged as merge says where the overlay shows, and
   under KEY_ALPHA where it does not; the top byte d's. */
static uint32_t
overlay_merge(const gfx3d_overlay_merge_t *m, uint32_t d, uint32_t o, int shows)
{
    uint32_t a = d >> 24;

    if (!shows)
        return (m->mode == GFX3D_MERGE_KEY_ALPHA) ? ((d & 0xff000000u) | blend_straight(d, m->graphics_alpha, 0)) : d;
    switch (m->mode) {
        case GFX3D_MERGE_KEY_ALPHA:
            o = blend_straight(o, m->overlay_alpha, 0);
            break;
        case GFX3D_MERGE_PER_PIXEL:
            if (m->alpha_inv)
                a = 255 - a;
            o = m->premultiplied ? blend_premultiplied(d, a, o) : blend_straight(d, a, o);
            break;
        case GFX3D_MERGE_GLOBAL:
            o = blend_straight(o, m->overlay_alpha, d);
            break;
        default:
            break;
    }
    return (d & 0xff000000u) | o;
}

void
gfx3d_compose_overlay(const gfx3d_memory_t *mem, const gfx3d_overlay_t *overlay, int y, uint32_t *line, int left,
                      int right)
{
    const gfx3d_surface_t *sf     = &overlay->source;
    const gfx3d_memory_t  *src    = gfx3d_buffer_memory(mem, &sf->buffer);
    const int64_t          j      = (int64_t) y - overlay->y;
    const int              covers = 1 << overlay->x_shift;
    union {
        overlay_kernel_line_t  kernel;
        overlay_two_tap_line_t two_tap;
    } l;
    overlay_pixel_t        px        = { 0, 0 };
    int                    sampled   = -1;
    uint32_t               sampled_k = 0;
    uint32_t               k0;
    uint32_t               k1;
    int                    x0;
    int                    x1;

    if ((j < 0) || (j >= overlay->height) || (!overlay_yuv(sf->format) && !overlay_rgb_source(sf->format))
        || !columns(overlay->x, overlay->width, left, right, &x0, &x1))
        return;
    k0 = ((uint32_t) x0 - (uint32_t) overlay->x) >> overlay->hold_log2; /* the distances along x the line reads */
    k1 = ((uint32_t) (x1 - 1) - (uint32_t) overlay->x) >> overlay->hold_log2;
    if (overlay->kernels)
        overlay_kernel_line_init(&l.kernel, src, overlay, (uint32_t) j >> overlay->y_shift, k0, k1);
    else
        overlay_two_tap_line_init(&l.two_tap, src, overlay, (uint32_t) j >> overlay->y_shift, k0, k1);
    /* a pixel sampled when a column first needs it, once a distance k: the pixels it holds over show it all */
    for (int x = x0; x < x1; x++) {
        const uint32_t i = (uint32_t) x - (uint32_t) overlay->x;
        const uint32_t k = i >> overlay->hold_log2;

        if (k != sampled_k)
            sampled = -1;
        for (int n = 0; n < covers; n++) {
            uint32_t *d     = &line[x * covers + n];
            int       shows = 0;

            if (overlay->keys.enable || shows_over(&overlay->key, *d)) {
                if (sampled < 0) {
                    sampled   = overlay->kernels ? overlay_kernel_sample(mem, src, overlay, i, k, (uint32_t) j, &l.kernel, &px)
                                                 : overlay_sample(mem, src, overlay, i, k, (uint32_t) j, &l.two_tap, &px);
                    sampled_k = k;
                }
                shows = sampled && overlay_shows(mem, overlay, x, y, *d, &px);
            }
            if (shows || (overlay->merge.mode == GFX3D_MERGE_KEY_ALPHA))
                *d = overlay_merge(&overlay->merge, *d, px.rgb, shows);
        }
    }
}

/* Whether a frame shows its source: one of whole pixels and a colour or an index, or I4. */
static int
frame_source(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_CI8) || (f == GFX3D_FMT_RGB565) || (f == GFX3D_FMT_ARGB1555) || (f == GFX3D_FMT_ARGB4444)
        || (f == GFX3D_FMT_RGB888) || (f == GFX3D_FMT_XRGB8888) || (f == GFX3D_FMT_ARGB8888) || (f == GFX3D_FMT_AI88)
        || (f == GFX3D_FMT_I4);
}

/* A frame's colour rgb as it shows: each channel c x scale_alpha with scaled. */
__attribute__((always_inline)) static inline uint32_t
frame_scaled(const gfx3d_frame_t *f, uint32_t rgb, int scaled)
{
    return scaled ? blend_straight(rgb, f->scale_alpha, 0) : rgb;
}

/* A frame's colours ahead of a line: those of each value of a packed colour's channels, as layer_color makes them,
   scaled as they show. */
typedef struct frame_colors_t {
    uint32_t channel[3][64]; /* red, green and blue */
} frame_colors_t;

static void
frame_colors(const gfx3d_frame_t *f, const packed_rgb_t *p, frame_colors_t *t)
{
    for (unsigned int c = 0; c < 3; c++)
        for (uint32_t v = 0; v < (1u << p->bits[c]); v++)
            t->channel[c][v] = ramp_channel(widen_channel(v, p->bits[c], f->widen), 2 - c, f->palette) << (16 - 8 * c);
    if (f->scaled)
        for (unsigned int c = 0; c < 3; c++)
            for (uint32_t v = 0; v < (1u << p->bits[c]); v++)
                t->channel[c][v] = frame_scaled(f, t->channel[c][v], 1);
}

/* The pixel a frame stores for its pixel raw of format: its colour, by the channels' colours for a packed colour, else
   as layer_color scaled with scaled (f->scaled), under its alpha with keep (keep_alpha), as gfx3d_unpack_color
   widens it (FFh for a format without one), or FFh. */
__attribute__((always_inline)) static inline uint32_t
frame_color(const gfx3d_frame_t *f, const frame_colors_t *t, gfx3d_format_t format, uint32_t raw, int keep, int scaled)
{
    packed_rgb_t p;
    uint32_t     rgb;

    if (packed_rgb(format, &p))
        rgb = t->channel[0][packed_channel(&p, raw, 0)] | t->channel[1][packed_channel(&p, raw, 1)]
            | t->channel[2][packed_channel(&p, raw, 2)];
    else
        rgb = frame_scaled(f, layer_color(format, raw, f->widen, f->palette), scaled);
    return (keep ? (gfx3d_unpack_color(format, raw, NULL) & 0xff000000u) : 0xff000000u) | rgb;
}

/* Stores pixel v over the columns pixel x covers. */
static inline void
frame_store(uint32_t *line, int x, int covers, uint32_t v)
{
    for (int n = 0; n < covers; n++)
        line[x * covers + n] = v;
}

/* n pixels from p in memory, of format, over pixels x on of the line, keeping their alpha with keep and scaled with
   scaled; inlined for each format, so that the pixel loop decides nothing. */
__attribute__((always_inline)) static inline void
frame_pixels(const gfx3d_frame_t *f, const frame_colors_t *t, gfx3d_format_t format, unsigned int bytes, const uint8_t *p,
             int n, uint32_t *line, int x, int covers, int keep, int scaled)
{
    for (int k = 0; k < n; k++) {
        const uint32_t v = frame_color(f, t, format, gfx3d_load_le(p + (size_t) k * bytes, bytes), keep, scaled);

        if (covers == 1)
            line[x + k] = v;
        else
            frame_store(line, x + k, covers, v);
    }
}

/* A run of n pixels of the frame's from p over pixels x on of the line, keep and scaled as frame_color takes them. */
__attribute__((always_inline)) static inline void
frame_run_as(const gfx3d_frame_t *f, const frame_colors_t *t, const uint8_t *p, int n, uint32_t *line, int x, int covers,
             int keep, int scaled)
{
    switch (f->source.format) {
        case GFX3D_FMT_RGB565:
            if (covers == 1)
                frame_pixels(f, t, GFX3D_FMT_RGB565, 2, p, n, line, x, 1, keep, scaled);
            else
                frame_pixels(f, t, GFX3D_FMT_RGB565, 2, p, n, line, x, covers, keep, scaled);
            break;
        case GFX3D_FMT_ARGB1555:
            frame_pixels(f, t, GFX3D_FMT_ARGB1555, 2, p, n, line, x, covers, keep, scaled);
            break;
        case GFX3D_FMT_ARGB4444:
            frame_pixels(f, t, GFX3D_FMT_ARGB4444, 2, p, n, line, x, covers, keep, scaled);
            break;
        case GFX3D_FMT_AI88:
            frame_pixels(f, t, GFX3D_FMT_AI88, 2, p, n, line, x, covers, keep, scaled);
            break;
        case GFX3D_FMT_CI8:
            frame_pixels(f, t, GFX3D_FMT_CI8, 1, p, n, line, x, covers, keep, scaled);
            break;
        case GFX3D_FMT_RGB888:
            frame_pixels(f, t, GFX3D_FMT_RGB888, 3, p, n, line, x, covers, keep, scaled);
            break;
        case GFX3D_FMT_XRGB8888:
            frame_pixels(f, t, GFX3D_FMT_XRGB8888, 4, p, n, line, x, covers, keep, scaled);
            break;
        default: /* ARGB8888 */
            frame_pixels(f, t, GFX3D_FMT_ARGB8888, 4, p, n, line, x, covers, keep, scaled);
            break;
    }
}

/* A run as frame_run_as takes it: one copy for a frame that keeps no alpha and scales nothing, the plain one, another
   for the rest, so that neither weighs on the other's code. */
__attribute__((noinline)) static void
frame_run_plain(const gfx3d_frame_t *f, const frame_colors_t *t, const uint8_t *p, int n, uint32_t *line, int x, int covers)
{
    frame_run_as(f, t, p, n, line, x, covers, 0, 0);
}

__attribute__((noinline)) static void
frame_run_flagged(const gfx3d_frame_t *f, const frame_colors_t *t, const uint8_t *p, int n, uint32_t *line, int x,
                  int covers)
{
    frame_run_as(f, t, p, n, line, x, covers, f->keep_alpha, f->scaled);
}

static void
frame_run(const gfx3d_frame_t *f, const frame_colors_t *t, const uint8_t *p, int n, uint32_t *line, int x, int covers)
{
    if (f->keep_alpha || f->scaled)
        frame_run_flagged(f, t, p, n, line, x, covers);
    else
        frame_run_plain(f, t, p, n, line, x, covers);
}

/* Where n bytes from a frame source's address addr lie as they are in memory, with its wrap; NULL in paged memory or
   where they leave it. */
static inline const uint8_t *
frame_span(const gfx3d_memory_t *src, const gfx3d_surface_t *sf, uint32_t addr, uint64_t n)
{
    const uint32_t at = (sf->wrap && src->size) ? (addr & (src->size - 1)) : addr;

    if (src->pages || (at >= src->size) || (((uint64_t) src->size - at) < n))
        return NULL;
    return gfx3d_memory_ptr(src, at);
}

/* The pixel an I4 frame stores for its pixel u from its byte, opaque: the top nibble of an even u and the low one of
   an odd, or the other way round with lsb_first, through the palette, or without one as its grey, times 11h; scaled
   with scaled. */
static inline uint32_t
frame_nibble(const gfx3d_frame_t *f, uint32_t byte, int u)
{
    const uint32_t n = (byte >> (((u & 1) == !!f->source.lsb_first) ? 4 : 0)) & 15;

    return 0xff000000u | frame_scaled(f, f->palette ? f->palette[n] : (n * 0x111111u), f->scaled);
}

/* An I4 frame's pixels x0 to x1 of source row v, two a byte; the bytes that follow one another in memory, inside
   it, read from it as they lie. */
static void
frame_nibbles(const gfx3d_memory_t *src, const gfx3d_frame_t *f, int v, uint32_t *line, int x0, int x1, int covers)
{
    const gfx3d_surface_t *sf = &f->source;

    for (int x = x0; x < x1;) {
        const int      u    = (int) ((uint32_t) f->src_x + ((uint32_t) x - (uint32_t) f->x));
        const int      b    = floor_shift(u, 1);
        const uint32_t addr = gfx3d_address(&sf->buffer, b, v, 1);
        const int      run  = gfx3d_run(&sf->buffer, b, floor_shift((int64_t) u + (x1 - x) - 1, 1) + 1, 1);
        const uint8_t *p    = (run > 1) ? frame_span(src, sf, addr, (uint64_t) run) : NULL;
        int            n    = 1;
        int            ok   = 1;
        uint32_t       raw;

        if (p) {
            n = run * 2 - (u & 1);
            if (n > (x1 - x))
                n = x1 - x;
            for (int k = 0; k < n; k++)
                frame_store(line, x + k, covers, frame_nibble(f, p[((u & 1) + k) >> 1], u + k));
        } else {
            raw = overlay_read(src, addr, 1, sf->wrap, &ok);
            if (ok)
                frame_store(line, x, covers, frame_nibble(f, raw, u));
        }
        x += n;
    }
}

void
gfx3d_compose_frame(const gfx3d_memory_t *mem, const gfx3d_frame_t *frame, int y, uint32_t *line, int left, int right)
{
    const gfx3d_surface_t *sf     = &frame->source;
    const gfx3d_memory_t  *src    = gfx3d_buffer_memory(mem, &sf->buffer);
    const unsigned int     bytes  = gfx3d_bytes_per_pixel(sf->format);
    const int64_t          j      = (int64_t) y - frame->y;
    const int              covers = 1 << frame->x_shift;
    frame_colors_t         colors;
    packed_rgb_t           packed;
    int                    v;
    int                    x0;
    int                    x1;

    if ((j < 0) || (j >= frame->height) || !frame_source(sf->format) || !columns(frame->x, frame->width, left, right, &x0, &x1))
        return;
    if (packed_rgb(sf->format, &packed))
        frame_colors(frame, &packed, &colors);
    v = (int) ((uint32_t) frame->src_y + ((uint32_t) j >> frame->y_shift));
    if (sf->format == GFX3D_FMT_I4) {
        if (gfx3d_layout_rows(sf->buffer.layout))
            frame_nibbles(src, frame, v, line, x0, x1, covers);
        return;
    }
    for (int x = x0; x < x1;) {
        const int      u    = (int) ((uint32_t) frame->src_x + ((uint32_t) x - (uint32_t) frame->x));
        const uint32_t addr = gfx3d_address(&sf->buffer, u, v, bytes);
        const int      run  = gfx3d_run(&sf->buffer, u, u + (x1 - x), bytes);
        const uint8_t *p    = (run > 1) ? frame_span(src, sf, addr, (uint64_t) run * bytes) : NULL;
        int            ok   = 1;
        uint32_t       raw;

        /* the pixels that follow one another in memory, inside it, read from it as they lie */
        if (p) {
            frame_run(frame, &colors, p, run, line, x, covers);
            x += run;
            continue;
        }
        raw = overlay_read(src, addr, bytes, sf->wrap, &ok);
        if (ok)
            frame_store(line, x, covers, frame_color(frame, &colors, sf->format, raw, frame->keep_alpha, frame->scaled));
        x++;
    }
}
