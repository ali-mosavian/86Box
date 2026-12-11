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
 *          its devices, and the legacy decode both chips switch off
 *          through CONFIG_CNTL. The colour and mono port blocks follow
 *          the I/O address select in MISC, CRTC 0-7 obey the protect bit
 *          in CRTC 11h, a start address change moves the latch and any
 *          other change redoes the timings. Each chip adds its own
 *          registers around these.
 *
 *          The paged A0000h window both chips have: MEM_VGA_WP_SEL and
 *          MEM_VGA_RP_SEL page its two 32 KB halves for writes and for
 *          reads (Rage 128 RRG: MEM_VGA_WP_SEL, p. 3-110; M6 RRG
 *          p. 2-336), the split-bank shape of vid_ati_mach64.c. The chip
 *          says when the pages are in force and what a page is.
 *
 *          Ported from the Rage 128's VGA ports and window (skiretic).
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
#include <86box/io.h>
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

/* The svga core installs the mono block itself on a MISC write, so the
   removal covers all of 3A0-3DF; otherwise a mono handler could survive
   a disable. */
void
ati_vga_decode(svga_t *svga, int on, ati_vga_in_t in, ati_vga_out_t out, void *priv)
{
    io_removehandler(0x03a0, 0x0040, in, NULL, NULL, out, NULL, NULL, priv);
    if (!on)
        return;
    if (!(svga->miscout & 0x01))
        io_sethandler(0x03a0, 0x0020, in, NULL, NULL, out, NULL, NULL, priv);
    io_sethandler(0x03c0, 0x0020, in, NULL, NULL, out, NULL, NULL, priv);
}

/* The svga core lets a CPU store to the VGA window go straight to VRAM,
   skipping its byte-at-a-time planar write path, under an identity
   graphics controller (bit mask FFh, no logical operation, no
   set/reset) and packed addressing, either chain-4 in the packed layout
   or the framebuffer-only addressing of an extended mode. With write
   mode 0, no rotate and all four planes enabled, which is how a packed
   mode is set up, both paths store the same bytes; the core's test does
   not look at those three. The core works the test out again only when
   the graphics controller or sequencer memory mode register is written,
   so a chip that changes the packed or framebuffer-only input works it
   out again with the core's own expression (the same recompute the
   Mach64 and Banshee models make on their own extended-mode switches).
   Without it a mode switch keeps the byte path the last mode left, or
   packed stores where the planes interleave. */
void
ati_vga_fast_write(svga_t *svga)
{
    svga->fast = (svga->gdcreg[8] == 0xff && !(svga->gdcreg[3] & 0x18) && !svga->gdcreg[1])
        && ((svga->chain4 && (svga->packed_chain4 || svga->force_old_addr)) || svga->fb_only)
        && !(svga->adv_flags & FLAG_ADDR_BY8);
}

void
ati_vga_window_init(ati_vga_window_t *win, svga_t *svga,
                    void (*access)(void *priv, uint32_t addr, unsigned size, int write),
                    void (*written)(void *priv), void *priv)
{
    win->svga    = svga;
    win->access  = access;
    win->written = written;
    win->priv    = priv;
    ati_vga_window_page(win, 0, 0, 0, 0, 0);
}

void
ati_vga_window_page(ati_vga_window_t *win, int paged, uint32_t wp_sel, uint32_t rp_sel, uint32_t field,
                    uint32_t unit)
{
    win->paged = paged;
    for (int half = 0; half < 2; half++) {
        if (paged) {
            win->bank_w[half] = ((wp_sel >> (half * 16)) & field) * unit;
            win->bank_r[half] = ((rp_sel >> (half * 16)) & field) * unit;
        } else
            win->bank_w[half] = win->bank_r[half] = (uint32_t) half * 0x8000;
    }
}

/* An address in the window, in its half's page. */
static uint32_t
window_addr(const uint32_t *bank, uint32_t addr)
{
    return (addr & 0x7fff) + bank[(addr >> 15) & 1];
}

/* The access goes to the svga core's linear path at the paged address,
   where the core still applies the chain and plane modes. */
uint8_t
ati_vga_window_readb(uint32_t addr, void *priv)
{
    const ati_vga_window_t *win = (ati_vga_window_t *) priv;

    addr = window_addr(win->bank_r, addr);
    win->access(win->priv, addr, 1, 0);
    return svga_read_linear(addr, win->svga);
}

uint16_t
ati_vga_window_readw(uint32_t addr, void *priv)
{
    const ati_vga_window_t *win = (ati_vga_window_t *) priv;

    addr = window_addr(win->bank_r, addr);
    win->access(win->priv, addr, 2, 0);
    return svga_readw_linear(addr, win->svga);
}

uint32_t
ati_vga_window_readl(uint32_t addr, void *priv)
{
    const ati_vga_window_t *win = (ati_vga_window_t *) priv;

    addr = window_addr(win->bank_r, addr);
    win->access(win->priv, addr, 4, 0);
    return svga_readl_linear(addr, win->svga);
}

void
ati_vga_window_writeb(uint32_t addr, uint8_t val, void *priv)
{
    const ati_vga_window_t *win = (ati_vga_window_t *) priv;

    addr = window_addr(win->bank_w, addr);
    win->access(win->priv, addr, 1, 1);
    svga_write_linear(addr, val, win->svga);
    if (win->written)
        win->written(win->priv);
}

void
ati_vga_window_writew(uint32_t addr, uint16_t val, void *priv)
{
    const ati_vga_window_t *win = (ati_vga_window_t *) priv;

    addr = window_addr(win->bank_w, addr);
    win->access(win->priv, addr, 2, 1);
    svga_writew_linear(addr, val, win->svga);
    if (win->written)
        win->written(win->priv);
}

void
ati_vga_window_writel(uint32_t addr, uint32_t val, void *priv)
{
    const ati_vga_window_t *win = (ati_vga_window_t *) priv;

    addr = window_addr(win->bank_w, addr);
    win->access(win->priv, addr, 4, 1);
    svga_writel_linear(addr, val, win->svga);
    if (win->written)
        win->written(win->priv);
}
