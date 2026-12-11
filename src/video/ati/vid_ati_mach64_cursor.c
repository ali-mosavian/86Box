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

#include <limits.h>
#include "vid_ati_mach64.h"

/*
 * The cursor's display line (vid_ati_cursor.c): 2 bits a pixel, four to a
 * byte from its bit 0 up, or two to a byte in its low nibble in a packed
 * 4 bpp mode: 0 CUR_CLR0, 1 CUR_CLR1, 2 the screen, 3 the screen inverted.
 * The cursor works as the mach32's does (Programmer's Guide 2-49), whose
 * vertical counter counts twice a line when interlaced (Programmer's Guide
 * to the mach32 Registers 9-1).
 */
void
mach64_int_hwcursor_draw(svga_t *svga, int displine)
{
    const mach64_t    *mach64 = (mach64_t *) svga->priv;
    const int          packed = !!svga->packed_4bpp;
    const ati_cursor_t cur    = {
           .kind      = GFX3D_CURSOR_PAIRS,
           .nibbles   = packed,
           .row       = (uint32_t) (svga->hwcursor_latch.cur_xsize / (8 >> packed)) * 2,
           .colors    = { makecol32((mach64->cur_clr0 >> 24) & 0xff, (mach64->cur_clr0 >> 16) & 0xff, (mach64->cur_clr0 >> 8) & 0xff),
                         makecol32((mach64->cur_clr1 >> 24) & 0xff, (mach64->cur_clr1 >> 16) & 0xff, (mach64->cur_clr1 >> 8) & 0xff) },
           .right     = INT_MAX,
           .vram_mask = mach64->vram_mask,
           .fields    = svga->interlace
    };

    ati_cursor_draw(svga, &cur, displine);
}
