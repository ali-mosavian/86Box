/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon: the extended CRTC's display geometry.
 *          Both chips' CRTC_H_TOTAL_DISP, CRTC_H_SYNC_STRT_WID,
 *          CRTC_V_TOTAL_DISP and CRTC_V_SYNC_STRT_WID have the same
 *          fields at the same places; the R100's are a bit wider each
 *          (Rage 128 RRG: CRTC registers, pp. 3-61 to 3-67; M6 RRG:
 *          CRTC_H_TOTAL_DISP to CRTC_V_SYNC_STRT_WID, pp. 2-199 to 2-201).
 *          This turns them into the svga core's geometry, once the chip
 *          has taken the display over from the VGA core, and turns the
 *          overscan registers into its border.
 *
 *          Ported from the Rage 128's extended mode timings and overscan
 *          (skiretic).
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

void
ati_crtc_extended(svga_t *svga)
{
    /* Take over the border geometry. The CRTC has no blank start or end
       registers, so the core is given sync start and width, and its own
       border calculation would turn the back porch into a left border
       that is not there and overflow the 2048-pixel render buffer on
       modes wider than about 1696 pixels. A border exists only when the
       OVR_WID_LEFT_RIGHT and OVR_WID_TOP_BOTTOM registers set one
       (usually they are zero); the chip works it out once hdisp and
       dispend are final. */
    svga->hoverride               = 1;
    svga->hblank_sub              = 0;
    svga->monitor->mon_overscan_x = 0;
    svga->monitor->mon_overscan_y = 0;
    /* The VGA attribute controller's pixel panning (ATTR13) is not in
       the extended-mode pixel path. The core's per-line ATI panning
       update reads the VGA registers even with hoverride set, and a VGA
       core left in its power-on text state, as on the Rage Fury MAXX's
       second chip, would shift every line after the first by one pixel. */
    svga->adv_flags &= ~FLAG_PANNING_ATI;

    /* Extended mode fetches linearly from CRTC_OFFSET and CRTC_PITCH,
       without the VGA byte, word, doubleword or chain-4 address
       rearranging. packed_chain4 is the svga core's packed-linear
       addressing mode, for the A0000 window and for the scan address
       alike. */
    svga->packed_chain4 = 1;
}

void
ati_crtc_geometry(svga_t *svga, const ati_crtc_layout_t *layout, const ati_crtc_timing_t *t)
{
    uint32_t hblank_strt;

    /* Horizontal fields count 8-pixel characters and vertical fields
       count lines. Each holds the count minus one, as xf86-video-r128
       r128_crtc.c R128InitCrtcRegisters programs them; the sync starts
       hold the exact character and line, which the core counts one on as
       it does VGA's. */
    svga->char_width = 8;
    svga->htotal     = (t->h_total_disp & layout->h_total) + 1;
    svga->hdisp_time = svga->hdisp = ((t->h_total_disp >> 16) & layout->h_disp) + 1;
    svga->vtotal                   = (t->v_total_disp & layout->v_total) + 1;
    svga->dispend                  = ((t->v_total_disp >> 16) & layout->v_total) + 1;
    svga->vsyncstart               = (t->v_sync_strt_wid & layout->v_total) + 1;

    /* The horizontal blank is taken to be the sync pulse,
       CRTC_H_SYNC_STRT_CHAR from bit 3 for CRTC_H_SYNC_WID [21:16]
       characters, since the CRTC has no blank start or end registers. */
    hblank_strt          = (t->h_sync_strt_wid >> 3) & layout->h_sync;
    svga->hblankstart    = hblank_strt;
    svga->hblank_end_val = (hblank_strt + ((t->h_sync_strt_wid >> 16) & 0x3f) - 1) & 0x3f;

    svga->rowcount  = t->dbl_scan ? 1 : 0;
    svga->interlace = !!t->interlace;
    svga->linedbl   = 0;
    svga->split     = 0xffffff;

    /* In interlaced modes CRTC_V_TOTAL_DISP and CRTC_V_SYNC_STRT_WID
       hold whole-frame line counts. The guide does not say so; it is
       what the Rage 128's Windows XP driver programs for an interlaced
       800x600 mode at 36 MHz (total 703, display 600, sync start 611),
       and what Linux's radeon programs on the R100 (radeon_legacy_crtc.c
       radeon_set_crtc_timing, its mode's timings not halved). The svga
       core counts lines per field, so it gets half of each. */
    if (svga->interlace) {
        svga->vtotal     = (svga->vtotal + 1) >> 1;
        svga->dispend    = (svga->dispend + 1) >> 1;
        svga->vsyncstart = (svga->vsyncstart + 1) >> 1;
    }
    svga->vblankstart = svga->dispend;
}

void
ati_crtc_overscan(svga_t *svga, const ati_crtc_layout_t *layout, uint32_t wid_left_right, uint32_t wid_top_bottom,
                  uint32_t color, uint32_t *left, uint32_t *top)
{
    uint32_t l      = ((wid_left_right >> 16) & layout->ovr_h) * 8;
    uint32_t r      = (wid_left_right & layout->ovr_h) * 8;
    uint32_t t      = (wid_top_bottom >> 16) & layout->ovr_v;
    uint32_t b      = wid_top_bottom & layout->ovr_v;
    uint32_t budget = (svga->hdisp < 2048) ? (2048u - (uint32_t) svga->hdisp) : 0;

    /* Any nonzero width enables the border. Left and right widths count
       8-pixel characters, top and bottom count lines, and the border lies
       outside the active display: CRTC_H_DISP and CRTC_V_DISP do not
       include it (Rage 128 RRG: Overscan, p. 3-79 / PDF 97; M6 RRG:
       OVR_WID_LEFT_RIGHT, OVR_WID_TOP_BOTTOM, p. 2-288). The core's own
       border calculation stays off (hoverride), because the core is
       given sync start and width and would take the back porch for a
       left border. The totals are clamped to the 2048-pixel render
       buffer. */
    l      = MIN(l, budget);
    r      = MIN(r, budget - l);
    budget = (svga->dispend < 2048) ? (2048u - (uint32_t) svga->dispend) : 0;
    t      = MIN(t, budget);
    b      = MIN(b, budget - t);
    *left  = l;
    *top   = t;

    if ((svga->monitor->mon_overscan_x != (int) (l + r)) || (svga->monitor->mon_overscan_y != (int) (t + b)))
        video_force_resize_set_monitor(1, svga->monitor_index);
    svga->monitor->mon_overscan_x = (int) (l + r);
    svga->monitor->mon_overscan_y = (int) (t + b);
    svga->overscan_color          = color;
}
