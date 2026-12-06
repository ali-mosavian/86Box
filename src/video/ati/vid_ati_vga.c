/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI VGA core ports: the CRTC index and data ports as the Rage
 *          128 and the Radeon decode them, which the svga core leaves to
 *          its devices. The colour and mono port blocks follow the I/O
 *          address select in MISC, CRTC 0-7 obey the protect bit in CRTC
 *          11h, a start address change moves the latch and any other
 *          change redoes the timings. Each chip adds its own registers
 *          around these.
 *
 *          Ported from the Rage 128's VGA ports (skiretic).
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati.h"

#define CRTC_PROTECT 0x80 /* CRTC 11h [7]: CRTC 0-7 read only */
#define CRTC_LC8     0x10 /* CRTC 7 [4]: line compare bit 8, never protected */

uint16_t
ati_vga_port(const svga_t *svga, uint16_t addr)
{
    if ((((addr & 0xfff0) == 0x3d0) || ((addr & 0xfff0) == 0x3b0)) && !(svga->miscout & 1))
        return addr ^ 0x60;
    return addr;
}

uint8_t
ati_vga_crtc_read(const svga_t *svga, uint8_t last)
{
    return (svga->crtcreg > last) ? 0xff : svga->crtc[svga->crtcreg];
}

void
ati_vga_crtc_write(svga_t *svga, uint8_t val, uint8_t last)
{
    const uint8_t reg = svga->crtcreg;
    uint8_t       old;

    if (reg > last)
        return;
    if (svga->crtc[0x11] & CRTC_PROTECT) {
        if (reg < 7)
            return;
        if (reg == 7)
            val = (svga->crtc[7] & ~CRTC_LC8) | (val & CRTC_LC8);
    }
    old             = svga->crtc[reg];
    svga->crtc[reg] = val;
    if ((old == val) || ((reg >= 0x0e) && (reg <= 0x10)))
        return;
    if ((reg == 0x0c) || (reg == 0x0d)) {
        svga->fullchange    = 3;
        svga->memaddr_latch = ((svga->crtc[0xc] << 8) | svga->crtc[0xd]) + ((svga->crtc[8] & 0x60) >> 5);
    } else {
        svga->fullchange = svga->monitor->mon_changeframecount;
        svga_recalctimings(svga);
    }
}
