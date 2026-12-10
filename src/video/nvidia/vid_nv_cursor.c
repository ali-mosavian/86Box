/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA hardware cursor: the RIVA 128's and the TNT's in
 *          instance memory or video memory, the GeForce's.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/video.h>
#include "vid_nv.h"

/* The composite of an svga cursor: ARGB8888 premultiplied or A1R5G5B5, its rows from `addr` on, or from the start of
   the instance memory pages of a cursor there. Every chip's A1R5G5B5 pixel with a clear alpha bit XORs its colour
   (Haiku's and Bochs' NV10 encoding; the Windows I-beam is all such pixels). NV3's and NV4's channels widen by
   repeating their top bits; scanout gives the row. */
static void
nv10_cursor_describe(const nv_t *d, const hwcursor_t *cursor, gfx3d_cursor_t *composite)
{
    *composite = (gfx3d_cursor_t) {
        .kind    = cursor->pitch == (uint32_t) cursor->cur_xsize * 4 ? GFX3D_CURSOR_PREMULTIPLIED : GFX3D_CURSOR_MASKED,
        .x       = cursor->x,
        .width   = cursor->cur_xsize,
        .height  = cursor->cur_ysize >> cursor->v_acc,
        .buffer  = { .offset = cursor->addr, .pitch = cursor->pitch },
        .inverts = 1,
    };
    if (d->chip->cursor_ramin || d->chip->cursor_crtc)
        composite->widen_repeat = 1;
    if (d->cursor.in_ramin) {
        composite->buffer.offset = 0;
        composite->buffer.memory = &d->cursor.ramin;
    }
}

int
nv_has_cursor(const nv_t *d)
{
    return d->chip->cursor || d->chip->cursor_ramin || d->chip->cursor_crtc;
}

/* The video memory address CR2F (bits 31:24), CR30 (23:17) and CR31 (16:11) give. */
static uint32_t
nv_cursor_crtc_address(const svga_t *svga)
{
    return (((uint32_t) svga->crtc[0x2f] << 24) | ((uint32_t) (svga->crtc[0x30] & 0x7f) << 17) | ((uint32_t) (svga->crtc[0x31] & 0xfc) << 9)) & svga->vram_mask;
}

static void nv_cursor_ramin_update(nv_t *d, uint32_t offset);

/* A 32x32 A1R5G5B5 cursor at the CRTC's address: in video memory with CR30 bit 7 set, an instance memory offset with
   it clear, where nvidiafb's nv_hw.c and rivafb's riva_hw.c (NV_ARCH_04) keep the TNT's. */
static void
nv_cursor_crtc_update(nv_t *d)
{
    svga_t     *svga   = &d->svga;
    hwcursor_t *cursor = &svga->hwcursor;

    if (svga->crtc[0x30] & 0x80) {
        cursor->cur_xsize = cursor->cur_ysize = 32;
        cursor->pitch                         = 64;
        cursor->addr                          = nv_cursor_crtc_address(svga);
        d->cursor.in_ramin                    = 0;
    } else
        nv_cursor_ramin_update(d, nv_cursor_crtc_address(svga));
    cursor->ena = svga->crtc[0x31] & 1;
}

/* NV10's cursor address is 60080Ch's, which a write of CR2F or CR30 replaces with the CRTC's address; CR31 alone
   (bit 0, the enable) leaves it. */
void
nv10_cursor_crtc_write(nv_t *d, uint8_t index)
{
    if (index == 0x2f || index == 0x30)
        d->cursor_offset = nv_cursor_crtc_address(&d->svga) & ~1u;
    nv10_cursor_update(d);
}

/* A 32x32 A1R5G5B5 cursor at an instance memory offset, whose 16-byte blocks run down video memory: its pages, and
   the svga cursor over the video memory they span. */
static void
nv_cursor_ramin_update(nv_t *d, uint32_t offset)
{
    svga_t     *svga   = &d->svga;
    hwcursor_t *cursor = &svga->hwcursor;

    for (unsigned page = 0; page < NV_CURSOR_RAMIN_PAGES; page++)
        d->cursor.ramin_pages[page] = nv_ramin_address(d, offset + 16 * page) & ~15u;
    d->cursor.ramin = (gfx3d_memory_t) {
        .base       = svga->vram,
        .size       = 16 * NV_CURSOR_RAMIN_PAGES,
        .pages      = d->cursor.ramin_pages,
        .page_shift = 4,
    };
    cursor->cur_xsize = cursor->cur_ysize = 32;
    cursor->pitch                         = 64;
    cursor->addr                          = d->cursor.ramin_pages[NV_CURSOR_RAMIN_PAGES - 1];
    d->cursor.in_ramin                    = 1;
}

/* Whether two svga cursors compose alike. */
static int
nv10_cursor_alike(const hwcursor_t *a, const hwcursor_t *b)
{
    return a->x == b->x && a->cur_xsize == b->cur_xsize && a->cur_ysize == b->cur_ysize && a->v_acc == b->v_acc && a->addr == b->addr && a->pitch == b->pitch;
}

void
nv10_cursor_update(nv_t *d)
{
    svga_t        *svga        = &d->svga;
    hwcursor_t    *cursor      = &svga->hwcursor;
    const uint32_t config      = d->cursor_config;
    const int      was_enabled = cursor->ena;
    const int      x           = d->cursor_position & 0xfff;
    const int      y           = (d->cursor_position >> 16) & 0xfff;

    cursor->x = x - ((x & 0x800) ? 0x1000 : 0);
    if (d->chip->cursor_ramin) {
        // The RIVA 128's: CR30-31 give the offset.
        nv_cursor_ramin_update(d, ((uint32_t) (svga->crtc[0x30] & 0x7f) << 16) | ((uint32_t) (svga->crtc[0x31] & 0xf8) << 8));
        cursor->ena = svga->crtc[0x31] & 1;
    } else if (d->chip->cursor_crtc)
        nv_cursor_crtc_update(d);
    else {
        // A chip without the 32-bit cursor shows none when it is asked for one.
        const int bpp32   = (config & NV10_CURSOR_BPP32) && d->chip->cursor_argb;
        cursor->cur_xsize = (config & NV10_CURSOR_WIDTH_64) ? 64 : 32;
        cursor->cur_ysize = (config & NV10_CURSOR_HEIGHT_64) ? 64 : 32;
        cursor->pitch     = cursor->cur_xsize * (bpp32 ? 4 : 2);
        cursor->addr      = d->cursor_offset;
        cursor->ena       = ((config & NV10_CURSOR_ENABLE) || (svga->crtc[0x31] & 1)) && (config & NV10_CURSOR_VRAM) && (bpp32 || !(config & NV10_CURSOR_BPP32));
    }
    // A double-scanned mode's cursor shows each row on two lines from twice the position's line, whose unit is the
    // mode's line: CR31 bit 1 on the TNT and later, or CURSOR_CONFIG bit 4 on the GeForce (71.89 sets only CR31's on
    // an NV10, nouveau both); v_acc keeps the shift.
    cursor->v_acc = (d->chip->cursor_crtc || d->chip->cursor) && ((svga->crtc[0x31] & 2) || (d->chip->cursor && (config & NV10_CURSOR_DOUBLE_SCAN)));
    cursor->y     = (y - ((y & 0x800) ? 0x1000 : 0)) * (1 << cursor->v_acc);
    cursor->cur_ysize <<= cursor->v_acc;
    cursor->yoff = MAX(0, -cursor->y);
    if (cursor->ena || was_enabled)
        svga->fullchange = svga->monitor->mon_changeframecount;
    d->cursor.described = *cursor;
    nv10_cursor_describe(d, cursor, &d->cursor.composite);
}

int
nv10_cursor_row(const hwcursor_t *cursor, int line)
{
    return line >> cursor->v_acc;
}

void
nv10_cursor_draw(svga_t *svga, int displine)
{
    const nv_t       *d      = svga->priv;
    const hwcursor_t *latch  = &svga->hwcursor_latch;
    bitmap_t         *target = svga->monitor->target_buffer;
    // The shared cursor hook subtracts the hidden rows from the output line.
    const int target_y = (displine + latch->yoff) & 2047;
    if (target_y >= target->h)
        return;
    // A cursor latched before its registers changed composes as it was.
    gfx3d_cursor_t cursor = d->cursor.composite;
    if (!nv10_cursor_alike(latch, &d->cursor.described))
        nv10_cursor_describe(d, latch, &cursor);
    cursor.x_shift   = nv_pixel_shift(d);
    const int origin = nv_scanout_origin(svga);
    nv_gfx3d_compose_cursor(d, &cursor, nv10_cursor_row(latch, latch->cur_ysize - svga->hwcursor_on),
                            target->line[target_y] + origin, MAX(0, -origin) >> cursor.x_shift,
                            MIN(svga->hdisp, target->w - origin) >> cursor.x_shift);
}

int
nv10_cursor_read(const nv_t *d, uint32_t addr, uint32_t *value)
{
    if (!d->chip->cursor && addr != NV10_CURSOR_POSITION)
        return 0;
    if (addr == NV10_PCRTC_GPIO && d->chip->pcrtc_gpio == NV_PCRTC_GPIO_ALIAS)
        addr = NV10_CURSOR_CONFIG;
    switch (addr) {
        case NV10_CURSOR_OFFSET:
            *value = d->cursor_offset;
            return 1;
        case NV10_CURSOR_CONFIG:
            *value = d->cursor_config;
            return 1;
        case NV10_CURSOR_POSITION:
            *value = d->cursor_position;
            return 1;
        case NV10_CURSYNC:
            *value = d->cursor_sync;
            return 1;
        default:
            return 0;
    }
}

int
nv10_cursor_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (!d->chip->cursor && addr != NV10_CURSOR_POSITION)
        return 0;
    // NV10 has no GPIO register: 600818h reaches CURSOR_CONFIG, double scan and width included (nouveau
    // dispnv04/nvreg.h line 168, Linux 6.12). NVIDIA's drivers write it only with the cursor off.
    if (addr == NV10_PCRTC_GPIO && d->chip->pcrtc_gpio == NV_PCRTC_GPIO_ALIAS)
        addr = NV10_CURSOR_CONFIG;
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
            {
                const uint32_t position = d->cursor_position;
                d->cursor_position      = value & 0x0fff0fff;
                nv10_cursor_update(d);
                // The instance memory cursor's host learns of a move as of a display change.
                if (d->chip->cursor_ramin && position != d->cursor_position)
                    nv_vga_recalctimings(d);
                return 1;
            }
        // Storage: the svga core latches the cursor at each frame's start, so updates apply between frames whatever
        // bit 25 says, as with it set.
        case NV10_CURSYNC:
            d->cursor_sync = value;
            return 1;
        default:
            return 0;
    }
}
