/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 hardware cursor of the integrated DAC (CT and later).
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 */

#include "vid_ati_mach64.h"

/*
 * The cursor's display line: 2 bits a pixel, four to a byte from its bit 0 up,
 * or two to a byte in its low nibble in a packed 4 bpp mode: 0 CUR_CLR0, 1
 * CUR_CLR1, 2 the screen, 3 the screen inverted. Its pixels from
 * CUR_HORZ_OFF on are shown, the first at CUR_HORZ_POSN.
 */
void
mach64_int_hwcursor_draw(svga_t *svga, int displine)
{
    const mach64_t *mach64 = (mach64_t *) svga->priv;
    const int       packed = !!svga->packed_4bpp;
    const int       line   = (svga->hwcursor_latch.cur_xsize / (8 >> packed)) * 2;
    gfx3d_cursor_t  c;

    /* Line n of the cursor definition is on display line CUR_VERT_POSN + n
       (a cursor moved up by n lines starts n lines further on, Programmer's
       Guide 2-49), and in an interlaced mode the display lines are those of
       the frame, as the vertical registers count them. The cursor works as
       the mach32's does (2-49), whose vertical counter counts twice a line
       when interlaced (Programmer's Guide to the mach32 Registers 9-1). A
       field scans every other line, so it shows every other line of the
       cursor: the field without line CUR_VERT_POSN starts at the second. */
    if (svga->interlace && svga->hwcursor_oddeven)
        svga->hwcursor_latch.addr += line;

    memset(&c, 0, sizeof(c));
    c.kind          = GFX3D_CURSOR_PAIRS;
    c.nibbles       = packed;
    c.x             = svga->hwcursor_latch.x - svga->hwcursor_latch.xoff;
    c.y             = displine;
    c.width         = (unsigned int) svga->hwcursor_latch.cur_xsize;
    c.height        = 1;
    c.buffer.offset = svga->hwcursor_latch.addr & mach64->vram_mask;
    c.buffer.pitch  = (uint32_t) line;
    c.colors[0]     = makecol32((mach64->cur_clr0 >> 24) & 0xff, (mach64->cur_clr0 >> 16) & 0xff, (mach64->cur_clr0 >> 8) & 0xff);
    c.colors[1]     = makecol32((mach64->cur_clr1 >> 24) & 0xff, (mach64->cur_clr1 >> 16) & 0xff, (mach64->cur_clr1 >> 8) & 0xff);
    mach64_gfx3d_compose_cursor(mach64->gfx3d, &c, displine, buffer32->line[displine] + svga->x_add, svga->hwcursor_latch.x,
                                c.x + (int) c.width);
    svga->hwcursor_latch.addr += line;

    if (svga->interlace && !svga->hwcursor_oddeven)
        svga->hwcursor_latch.addr += line;
}
