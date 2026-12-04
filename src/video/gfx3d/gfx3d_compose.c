/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the scanout composite, which draws a video
 *          overlay and a hardware cursor over a line of a display as
 *          scanout shows it, pixel by pixel from memory.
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

/* A 5-bit channel v widened to 8 as v * 255 / 31, rounding down, or with repeat its top bits repeated below it. */
static uint32_t
widen5(uint32_t v, int repeat)
{
    return repeat ? ((v << 3) | (v >> 2)) : (v * 255 / 31);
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
            for (unsigned int sh = 0; sh < 24; sh += 8) {
                const uint32_t ch = ((v >> sh) & 0xff) + ((d >> sh) & 0xff) * (255 - (v >> 24)) / 255;

                out |= ((ch > 255) ? 255 : ch) << sh;
            }
            return (d & 0xff000000) | out;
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

/* Y, U and V through an overlay's controls and matrix to RGB888. */
static uint32_t
overlay_rgb(const gfx3d_overlay_t *o, int32_t y, int32_t u, int32_t v)
{
    const gfx3d_video_controls_t *c = &o->controls;
    int64_t                       cb;
    int64_t                       cr;

    if (!c->enable)
        return gfx3d_yuv_argb(gfx3d_yuv_matrix_of(&o->yuv), 0, y, u, v) & 0xffffff;
    cb = (int64_t) u - 128;
    cr = (int64_t) v - 128;
    /* C's division rounds towards 0, as the controls do */
    y = (int32_t) (((int64_t) y - 16) * c->contrast / 4096 + c->brightness);
    u = (int32_t) ((cb * c->cosine - cr * c->sine) / 4096);
    v = (int32_t) ((cr * c->cosine + cb * c->sine) / 4096);
    return gfx3d_yuv_argb(&o->yuv, 0, y, u, v) & 0xffffff;
}

/* Whether an overlay shows its source: 4:2:2 pairs, planes of 4:2:0 and 4:1:0, or RGB. */
static int
overlay_yuv(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_YUYV) || (f == GFX3D_FMT_UYVY) || (f == GFX3D_FMT_YUV420) || (f == GFX3D_FMT_YUV410);
}

static int
overlay_rgb_source(gfx3d_format_t f)
{
    return (f == GFX3D_FMT_ARGB1555) || (f == GFX3D_FMT_RGB565) || (f == GFX3D_FMT_ARGB8888);
}

/* bytes of memory at a, which lie wholly inside it; ok cleared where they do not. */
static uint32_t
overlay_read(const gfx3d_memory_t *m, uint32_t a, unsigned int bytes, int *ok)
{
    if ((a >= m->size) || ((m->size - a) < bytes)) {
        *ok = 0;
        return 0;
    }
    return gfx3d_read_mem(m, a, bytes);
}

/* The bytes of 4:2:2 pair p of row v, its two texels read apart. */
static uint32_t
overlay_pair(const gfx3d_memory_t *m, const gfx3d_surface_t *sf, int p, int v, int *ok)
{
    const int u = (int) ((uint32_t) p * 2);

    return overlay_read(m, gfx3d_address(&sf->buffer, u, v, 2), 2, ok)
        | (overlay_read(m, gfx3d_address(&sf->buffer, (int) ((uint32_t) u | 1u), v, 2), 2, ok) << 16);
}

/* Y of texel (u, v). */
static int32_t
overlay_luma(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, int u, int v, int *ok)
{
    const gfx3d_surface_t *sf = &o->source;

    if ((sf->format == GFX3D_FMT_YUV420) || (sf->format == GFX3D_FMT_YUV410))
        return (int32_t) overlay_read(m, gfx3d_address(&sf->buffer, u, v, 1), 1, ok);
    return (int32_t) gfx3d_pair_luma(sf->format, overlay_pair(m, sf, u >> 1, v, ok), (unsigned int) u & 1);
}

/* U (index 0) or V (1) of pair p of row v: those of its first pixel. */
static int32_t
overlay_chroma(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, int p, int v, unsigned int index, int *ok)
{
    const gfx3d_surface_t *sf    = &o->source;
    const int              shift = (sf->format == GFX3D_FMT_YUV410) ? 2 : 1;

    if ((sf->format == GFX3D_FMT_YUV420) || (sf->format == GFX3D_FMT_YUV410))
        return (int32_t) overlay_read(m, gfx3d_address(&o->chroma[index], (int) ((uint32_t) p * 2) >> shift, v >> shift, 1), 1, ok);
    return (int32_t) ((gfx3d_pair_chroma(sf->format, overlay_pair(m, sf, p, v, ok)) >> (8 * index)) & 0xff);
}

/* An axis's taps at distance k: its texel, and where it filters the next and the next's weight of 256, a half with
   halves where the next pixel's texel is two or more on. */
typedef struct overlay_tap_t {
    int      t;
    int      t1;
    uint32_t w;
} overlay_tap_t;

static overlay_tap_t
overlay_tap(const gfx3d_overlay_t *o, const gfx3d_step_t *s, int origin, uint32_t k, int filter)
{
    overlay_tap_t tap;

    tap.t  = gfx3d_step_texel(s, origin, k);
    tap.t1 = tap.t;
    tap.w  = 0;
    if (filter) {
        tap.t1 = gfx3d_step_next(s, origin, k);
        tap.w  = gfx3d_step_weight(s, k);
        if (o->halves && (((int64_t) gfx3d_step_texel(s, origin, k + 1) - tap.t) >= 2))
            tap.w = 128;
    }
    return tap;
}

/* a and b weighed by the top weight_bits of w of 256, rounding. */
static int32_t
overlay_weigh(const gfx3d_overlay_t *o, int32_t a, int32_t b, uint32_t w)
{
    const unsigned int n = (o->weight_bits && (o->weight_bits < 8)) ? o->weight_bits : 8;
    const int32_t      f = (int32_t) (w >> (8 - n));

    return (a * ((1 << n) - f) + b * f + (1 << (n - 1))) >> n;
}

/* Y (channel 0), U (1) or V (2) of the source at taps x and y: between the rows first, then along x. */
static int32_t
overlay_value(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, unsigned int channel, const overlay_tap_t *x,
              const overlay_tap_t *y, int *ok)
{
    int32_t a = channel ? overlay_chroma(m, o, x->t, y->t, channel - 1, ok) : overlay_luma(m, o, x->t, y->t, ok);
    int32_t b;

    if (y->w)
        a = overlay_weigh(o, a, channel ? overlay_chroma(m, o, x->t, y->t1, channel - 1, ok) : overlay_luma(m, o, x->t, y->t1, ok), y->w);
    if (!x->w)
        return a;
    b = channel ? overlay_chroma(m, o, x->t1, y->t, channel - 1, ok) : overlay_luma(m, o, x->t1, y->t, ok);
    if (y->w)
        b = overlay_weigh(o, b, channel ? overlay_chroma(m, o, x->t1, y->t1, channel - 1, ok) : overlay_luma(m, o, x->t1, y->t1, ok), y->w);
    return overlay_weigh(o, a, b, x->w);
}

/* The overlay's RGB888 at pixel distance k of its row along x, row taps y; 0 where a texel it reads lies outside
   memory. */
static int
overlay_sample(const gfx3d_memory_t *m, const gfx3d_overlay_t *o, uint32_t k, const overlay_tap_t *y, uint32_t *rgb)
{
    const gfx3d_surface_t *sf = &o->source;
    const int              yuv = overlay_yuv(sf->format);
    const overlay_tap_t    x   = overlay_tap(o, &o->step_x, o->src_x, k, yuv && o->filter_x);
    overlay_tap_t          c;
    int                    ok  = 1;
    int32_t                luma;
    int32_t                u;
    int32_t                v;

    if (!yuv) { /* the nearest texel, its colour */
        const unsigned int bytes = gfx3d_bytes_per_pixel(sf->format);

        *rgb = gfx3d_unpack_color(sf->format, overlay_read(m, gfx3d_address(&sf->buffer, x.t, y->t, bytes), bytes, &ok), NULL) & 0xffffff;
        return ok;
    }
    if (o->chroma_x.denominator) /* the pairs at steps of their own */
        c = overlay_tap(o, &o->chroma_x, (int) (((int64_t) o->src_x - (o->src_x & 1)) / 2), k, o->filter_x);
    else {
        c.t  = x.t >> 1;
        c.t1 = x.t1 >> 1;
        c.w  = 0;
    }
    luma = overlay_value(m, o, 0, &x, y, &ok);
    u    = overlay_value(m, o, 1, &c, y, &ok);
    v    = overlay_value(m, o, 2, &c, y, &ok);
    *rgb = overlay_rgb(o, luma, u, v);
    return ok;
}

/* Whether the overlay shows over screen pixel (x, y), the line's pixel d, its own pixel rgb: by its key, or by its
   keys' mix. */
static int
overlay_shows(const gfx3d_memory_t *mem, const gfx3d_overlay_t *o, int x, int y, uint32_t d, uint32_t rgb)
{
    const gfx3d_overlay_keys_t *k = &o->keys;
    int                         g = 0;

    if (!k->enable)
        return shows_over(&o->key, d);
    if (k->graphics.mode != GFX3D_KEY_OFF) {
        const gfx3d_memory_t *fm    = gfx3d_buffer_memory(mem, &k->frame.buffer);
        const unsigned int    bytes = gfx3d_bytes_per_pixel(k->frame.format);
        uint32_t              a     = gfx3d_address(&k->frame.buffer, x, y, bytes);
        int                   ok    = 1;
        uint32_t              raw;

        if (k->frame.wrap)
            a &= fm->size - 1;
        raw = overlay_read(fm, a, bytes, &ok);
        g   = ok && gfx3d_color_key_matches(&k->graphics, raw);
    }
    return (k->mix >> (g * 2 + ((k->video.mode != GFX3D_KEY_OFF) && gfx3d_color_key_matches(&k->video, rgb)))) & 1;
}

void
gfx3d_compose_overlay(const gfx3d_memory_t *mem, const gfx3d_overlay_t *overlay, int y, uint32_t *line, int left,
                      int right)
{
    const gfx3d_surface_t *sf  = &overlay->source;
    const gfx3d_memory_t  *src = gfx3d_buffer_memory(mem, &sf->buffer);
    const int64_t          j   = (int64_t) y - overlay->y;
    overlay_tap_t          row;
    int                    x0;
    int                    x1;

    if ((j < 0) || (j >= overlay->height) || (!overlay_yuv(sf->format) && !overlay_rgb_source(sf->format))
        || !columns(overlay->x, overlay->width, left, right, &x0, &x1))
        return;
    row = overlay_tap(overlay, &overlay->step_y, overlay->src_y, (uint32_t) j, overlay_yuv(sf->format) && overlay->filter_y);
    for (int x = x0; x < x1; x++) {
        const uint32_t k = ((uint32_t) x - (uint32_t) overlay->x) >> overlay->hold_log2;
        uint32_t       rgb;

        if ((!overlay->keys.enable && !shows_over(&overlay->key, line[x])) || !overlay_sample(src, overlay, k, &row, &rgb)
            || !overlay_shows(mem, overlay, x, y, line[x], rgb))
            continue;
        line[x] = (line[x] & 0xff000000) | rgb;
    }
}
