/*
 * 86Box NVIDIA NV10 and NV15 hardware cursor.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/video.h>
#include "vid_nv.h"

/* The composite of an svga cursor: ARGB8888 premultiplied or A1R5G5B5, its rows from `addr` on; scanout gives the
   row. */
static void
nv10_cursor_describe(const hwcursor_t *cursor, gfx3d_cursor_t *composite)
{
    *composite = (gfx3d_cursor_t) {
        .kind   = cursor->pitch == (uint32_t) cursor->cur_xsize * 4 ? GFX3D_CURSOR_PREMULTIPLIED : GFX3D_CURSOR_MASKED,
        .x      = cursor->x,
        .width  = cursor->cur_xsize,
        .height = cursor->cur_ysize,
        .buffer = { .offset = cursor->addr, .pitch = cursor->pitch },
    };
}

/* Whether two svga cursors compose alike. */
static int
nv10_cursor_alike(const hwcursor_t *a, const hwcursor_t *b)
{
    return a->x == b->x && a->cur_xsize == b->cur_xsize && a->cur_ysize == b->cur_ysize && a->addr == b->addr &&
           a->pitch == b->pitch;
}

void
nv10_cursor_update(nv_t *d)
{
    svga_t *svga = &d->svga;
    hwcursor_t *cursor = &svga->hwcursor;
    const uint32_t config = d->cursor_config;
    const int was_enabled = cursor->ena;
    const int x = d->cursor_position & 0xfff;
    const int y = (d->cursor_position >> 16) & 0xfff;

    cursor->x = x - ((x & 0x800) ? 0x1000 : 0);
    cursor->y = y - ((y & 0x800) ? 0x1000 : 0);
    cursor->yoff = MAX(0, -cursor->y);
    // GeForce 256 has no 32-bit cursor; NVIDIA's XP drivers use it on NV15.
    const int bpp32 = (config & NV10_CURSOR_BPP32) && d->chip->cursor_argb;
    cursor->cur_xsize = (config & NV10_CURSOR_WIDTH_64) ? 64 : 32;
    cursor->cur_ysize = (config & NV10_CURSOR_HEIGHT_64) ? 64 : 32;
    cursor->pitch = cursor->cur_xsize * (bpp32 ? 4 : 2);
    cursor->addr = d->cursor_offset;
    cursor->ena = ((config & NV10_CURSOR_ENABLE) || (svga->crtc[0x31] & 1)) &&
                  (config & NV10_CURSOR_VRAM) && (bpp32 || !(config & NV10_CURSOR_BPP32));
    if (cursor->ena || was_enabled)
        svga->fullchange = svga->monitor->mon_changeframecount;
    d->cursor.described = *cursor;
    nv10_cursor_describe(cursor, &d->cursor.composite);
}

void
nv10_cursor_draw(svga_t *svga, int displine)
{
    const nv_t *d = svga->priv;
    const hwcursor_t *latch = &svga->hwcursor_latch;
    bitmap_t *target = svga->monitor->target_buffer;
    // The shared cursor hook subtracts the hidden rows from the output line.
    const int target_y = (displine + latch->yoff) & 2047;
    if (target_y >= target->h)
        return;
    // A cursor latched before its registers changed composes as it was.
    gfx3d_cursor_t latched;
    const gfx3d_cursor_t *cursor = &d->cursor.composite;
    if (!nv10_cursor_alike(latch, &d->cursor.described)) {
        nv10_cursor_describe(latch, &latched);
        cursor = &latched;
    }
    nv_gfx3d_compose_cursor(d, cursor, latch->cur_ysize - svga->hwcursor_on, target->line[target_y] + svga->x_add,
                            MAX(0, -svga->x_add), MIN(svga->hdisp, target->w - svga->x_add));
}

int
nv10_cursor_read(const nv_t *d, uint32_t addr, uint32_t *value)
{
    switch (addr) {
        case NV10_CURSOR_OFFSET: *value = d->cursor_offset; return 1;
        case NV10_CURSOR_CONFIG: *value = d->cursor_config; return 1;
        case NV10_CURSOR_POSITION: *value = d->cursor_position; return 1;
        default: return 0;
    }
}

int
nv10_cursor_write(nv_t *d, uint32_t addr, uint32_t value)
{
    switch (addr) {
        case NV10_CURSOR_OFFSET:
            d->cursor_offset = value & d->svga.vram_mask & ~1u;
            nv10_cursor_update(d);
            return 1;
        case NV10_CURSOR_CONFIG:
            d->cursor_config = value;
            nv10_cursor_update(d);
            return 1;
        case NV10_CURSOR_POSITION:
            d->cursor_position = value & 0x0fff0fff;
            nv10_cursor_update(d);
            return 1;
        default: return 0;
    }
}
