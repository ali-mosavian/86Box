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
        default:
            bit     = (unsigned int) i;
            and_bit = (gfx3d_read_mem(mem, row + bit / 8, 1) >> (7 - bit % 8)) & 1;
            bit += c->width;
            xor_bit = (gfx3d_read_mem(mem, row + bit / 8, 1) >> (7 - bit % 8)) & 1;
            if (!and_bit)
                return (d & 0xff000000) | (c->colors[xor_bit] & 0xffffff);
            return xor_bit ? (d ^ 0xffffff) : d;
    }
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
        line[x] = cursor_pixel(src, cursor, x - cursor->x, (int) j, line[x]);
}

/* Whether a key matches the line's pixel d, as a blit's destination key; OFF matches every pixel. */
static int
shows_over(const gfx3d_color_key_t *key, uint32_t d)
{
    switch (key->mode) {
        case GFX3D_KEY_EQUAL:
            return !((d ^ key->key) & key->mask);
        case GFX3D_KEY_RANGE:
            for (unsigned int sh = 0; sh < 32; sh += 8) {
                const uint32_t c    = (gfx3d_unpack_color(key->format, d, NULL) >> sh) & 0xff;
                const uint32_t low  = (gfx3d_unpack_color(key->format, key->low, NULL) >> sh) & 0xff;
                const uint32_t high = (gfx3d_unpack_color(key->format, key->high, NULL) >> sh) & 0xff;

                if ((c < low) || (c > high))
                    return 0;
            }
            return 1;
        default:
            return 1;
    }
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

void
gfx3d_compose_overlay(const gfx3d_memory_t *mem, const gfx3d_overlay_t *overlay, int y, uint32_t *line, int left,
                      int right)
{
    const gfx3d_surface_t *sf  = &overlay->source;
    const gfx3d_memory_t  *src = gfx3d_buffer_memory(mem, &sf->buffer);
    const int64_t          j   = (int64_t) y - overlay->y;
    int                    v;
    int                    x0;
    int                    x1;

    if ((j < 0) || (j >= overlay->height) || ((sf->format != GFX3D_FMT_YUYV) && (sf->format != GFX3D_FMT_UYVY))
        || !columns(overlay->x, overlay->width, left, right, &x0, &x1))
        return;
    v = gfx3d_step_texel(&overlay->step_y, overlay->src_y, (uint32_t) j);
    for (int x = x0; x < x1; x++) {
        const int      u    = gfx3d_step_texel(&overlay->step_x, overlay->src_x, (uint32_t) x - (uint32_t) overlay->x);
        const uint32_t even = gfx3d_address(&sf->buffer, (int) ((uint32_t) u & ~1u), v, 2);
        const uint32_t odd  = gfx3d_address(&sf->buffer, (int) ((uint32_t) u | 1u), v, 2);
        uint32_t       pair;
        uint32_t       uv;

        if (!shows_over(&overlay->key, line[x]) || (even >= src->size) || ((src->size - even) < 2) || (odd >= src->size)
            || ((src->size - odd) < 2))
            continue;
        pair    = gfx3d_read_mem(src, even, 2) | (gfx3d_read_mem(src, odd, 2) << 16);
        uv      = gfx3d_pair_chroma(sf->format, pair);
        line[x] = (line[x] & 0xff000000)
            | overlay_rgb(overlay, (int32_t) gfx3d_pair_luma(sf->format, pair, (unsigned int) u & 1), (int32_t) (uv & 0xff),
                          (int32_t) (uv >> 8));
    }
}
