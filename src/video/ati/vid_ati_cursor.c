/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64, Rage 128 and Radeon: the hardware cursor's display
 *          lines, composed through gfx3d, and the Rage 128's and the
 *          Radeon's cursor registers behind CUR_LOCK.
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati.h"

/* Row n of the cursor shows on display line CUR_VERT_POSN + n: a cursor
   moved up by n lines starts n rows on (Mach64 Programmer's Guide 2-49;
   Rage 128 RRG: CUR_HORZ_VERT_OFF, p. 3-82 / PDF 100). In an interlaced
   mode those are lines of the frame, as the vertical registers count them,
   and a field draws every other one, so it shows every other row: the field
   without line CUR_VERT_POSN starts at the second. Its pixels from
   CUR_HORZ_OFF on show, the first at CUR_HORZ_POSN. */
void
ati_cursor_draw(struct svga_t *svga, const ati_cursor_t *cur, int displine)
{
    const gfx3d_memory_t vram = { svga->vram, cur->vram_mask + 1 };
    gfx3d_cursor_t       c;

    if (cur->fields && svga->hwcursor_oddeven)
        svga->hwcursor_latch.addr += cur->row;

    memset(&c, 0, sizeof(c));
    c.kind          = cur->kind;
    c.nibbles       = cur->nibbles;
    c.x             = svga->hwcursor_latch.x - svga->hwcursor_latch.xoff;
    c.y             = displine;
    c.width         = (unsigned int) svga->hwcursor_latch.cur_xsize;
    c.height        = 1;
    c.buffer.offset = svga->hwcursor_latch.addr & cur->vram_mask;
    c.buffer.pitch  = cur->row;
    c.colors[0]     = cur->colors[0];
    c.colors[1]     = cur->colors[1];
    c.x_shift       = cur->x_shift;
    gfx3d_scanout_cursor(cur->scanout, &vram, &c, displine, buffer32->line[displine] + svga->x_add, svga->hwcursor_latch.x,
                         cur->right);

    if (!cur->hold)
        svga->hwcursor_latch.addr += cur->row;
    if (cur->fields && !svga->hwcursor_oddeven)
        svga->hwcursor_latch.addr += cur->row;
}

/* CUR_LOCK is one flag that reads as bit 31 of CUR_OFFSET,
   CUR_HORZ_VERT_POSN and CUR_HORZ_VERT_OFF and locks all three (Rage 128
   RRG: CUR_OFFSET, p. 3-81 / PDF 99; M6 RRG: CUR_OFFSET to
   CUR_HORZ_VERT_OFF, pp. 2-280 to 2-281). A write of the byte holding
   bit 31 sets or clears it, so the drivers' sequence unlocks: Linux
   radeon_cursor.c and xf86-video-r128 r128_cursor.c write
   CUR_HORZ_VERT_OFF and CUR_HORZ_VERT_POSN with the lock set and then
   CUR_OFFSET without it. While locked, writes change only the programmed
   copies; the write that clears the lock puts all three in effect
   together, so the svga core, which latches the cursor once a frame,
   never shows half old and half new. */
uint32_t
ati_cursor_regs_read(const ati_cursor_regs_t *c, ati_cursor_reg_t reg)
{
    return c->prog[reg] | (c->lock ? ATI_CURSOR_LOCK : 0);
}

int
ati_cursor_regs_write(ati_cursor_regs_t *c, ati_cursor_reg_t reg, uint32_t val, uint32_t mask, uint32_t writable)
{
    if (mask & ATI_CURSOR_LOCK)
        c->lock = !!(val & ATI_CURSOR_LOCK);
    c->prog[reg] = ((c->prog[reg] & ~mask) | (val & mask)) & writable & ~ATI_CURSOR_LOCK;
    if (c->lock)
        return 0;
    memcpy(c->act, c->prog, sizeof(c->act));
    return 1;
}
