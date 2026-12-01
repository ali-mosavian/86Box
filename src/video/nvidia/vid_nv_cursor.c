/*
 * 86Box NVIDIA NV10 and NV15 hardware cursor.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/video.h>
#include "vid_nv.h"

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
    const int bpp32 = (config & NV10_CURSOR_BPP32) && d->board->chipset > 0x10;
    cursor->cur_xsize = (config & NV10_CURSOR_WIDTH_64) ? 64 : 32;
    cursor->cur_ysize = (config & NV10_CURSOR_HEIGHT_64) ? 64 : 32;
    cursor->pitch = cursor->cur_xsize * (bpp32 ? 4 : 2);
    cursor->addr = d->cursor_offset;
    cursor->ena = ((config & NV10_CURSOR_ENABLE) || (svga->crtc[0x31] & 1)) &&
                  (config & NV10_CURSOR_VRAM) && (bpp32 || !(config & NV10_CURSOR_BPP32));
    if (cursor->ena || was_enabled)
        svga->fullchange = svga->monitor->mon_changeframecount;
}

/* Composites a premultiplied ARGB8888 cursor pixel over the screen. */
static uint32_t
nv10_cursor_blend(uint32_t screen, uint32_t cursor)
{
    const unsigned keep = 255 - (cursor >> 24);
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const unsigned color = ((cursor >> shift) & 255) + ((screen >> shift) & 255) * keep / 255;
        result |= MIN(color, 255u) << shift;
    }
    return result;
}

void
nv10_cursor_draw(svga_t *svga, int displine)
{
    const nv_t *d = svga->priv;
    const hwcursor_t *cursor = &svga->hwcursor_latch;
    bitmap_t *target = svga->monitor->target_buffer;
    const int line = cursor->cur_ysize - svga->hwcursor_on;
    // The shared cursor hook subtracts the hidden rows from the output line.
    const int target_y = (displine + cursor->yoff) & 2047;
    if (target_y >= target->h)
        return;

    const int start = MAX(cursor->x, MAX(0, -svga->x_add));
    const int end = MIN(cursor->x + cursor->cur_xsize, MIN(svga->hdisp, target->w - svga->x_add));
    const uint32_t row = cursor->addr + line * cursor->pitch;
    const unsigned bytes = cursor->pitch / cursor->cur_xsize;
    uint32_t *pixels = target->line[target_y];
    for (int x = start; x < end; x++) {
        const uint32_t addr = nv_pfb_aperture_address(d, row + (x - cursor->x) * bytes);
        uint32_t *screen = &pixels[x + svga->x_add];
        if (bytes == 4) {
            const uint8_t *argb = &svga->vram[addr];
            *screen = nv10_cursor_blend(*screen, argb[0] | ((uint32_t) argb[1] << 8) |
                                                 ((uint32_t) argb[2] << 16) | ((uint32_t) argb[3] << 24));
            continue;
        }
        const uint16_t pixel = svga->vram[addr] | ((uint16_t) svga->vram[addr + 1] << 8);
        if (pixel & 0x8000)
            *screen = video_15to32[pixel & 0x7fff];
    }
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
