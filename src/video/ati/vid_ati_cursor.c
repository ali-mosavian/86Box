/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64 and Rage 128: the 2 bpp hardware cursor's display
 *          lines, composed through gfx3d.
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
    gfx3d_compose_cursor(&vram, &c, displine, buffer32->line[displine] + svga->x_add, svga->hwcursor_latch.x, cur->right);

    if (!cur->hold)
        svga->hwcursor_latch.addr += cur->row;
    if (cur->fields && !svga->hwcursor_oddeven)
        svga->hwcursor_latch.addr += cur->row;
}
