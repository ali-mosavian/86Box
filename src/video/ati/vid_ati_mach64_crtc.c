/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 CRTC: display timing and modes, the vertical blank and line
 *          interrupts, display power management and the 4 bpp renderer.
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

/* CRTC_PIX_WIDTH 4 bpp (CRTC_GEN_CNTL bits 10:8): two pixels in each byte,
   the high nibble first, or the low one first when CRTC_BYTE_PIX_ORDER
   (bit 11) is set (RRG 3-20). The accelerator CRTC reads memory linearly;
   the VGA planar shifter takes no part. gfx3d draws the line as an I4
   frame, through a palette whose entry n is the DAC's entry for n under
   DAC_MASK. */
static void
mach64_render_4bpp(svga_t *svga)
{
    mach64_t      *mach64 = (mach64_t *) svga->priv;
    const int      y      = svga->displine + svga->y_add;
    const uint32_t count  = ((uint32_t) svga->hdisp + 1) & ~1u; /* whole bytes */
    uint32_t       palette[256];                                /* an I4 frame reads entries 0 to 15 */
    gfx3d_frame_t  f;

    if ((y < 0) || (svga->monitor->target_buffer == NULL) || (svga->monitor->target_buffer->line[y] == NULL))
        return;

    if (!svga->changedvram[svga->memaddr >> 12] && !svga->changedvram[(svga->memaddr >> 12) + 1] && !svga->fullchange)
        return;

    if (svga->firstline_draw == 2000)
        svga->firstline_draw = svga->displine;
    svga->lastline_draw = svga->displine;

    for (uint32_t n = 0; n < 16; n++)
        palette[n] = svga->map8[n & svga->dac_mask];
    memset(&f, 0, sizeof(f));
    f.width                = count;
    f.height               = 1;
    f.source.format        = GFX3D_FMT_I4;
    f.source.wrap          = 1;
    f.source.lsb_first     = !!(mach64->crtc_gen_cntl & (1 << 11));
    f.source.buffer.offset = svga->memaddr & svga->vram_display_mask;
    f.palette              = palette;
    mach64_gfx3d_compose_frame(mach64->gfx3d, &f, 0, &svga->monitor->target_buffer->line[y][svga->x_add], 0, (int) count);
    svga->memaddr = (svga->memaddr + count / 2) & svga->vram_display_mask;
}

/* The accelerator CRTC's border (RRG 3-72 to 3-74): OVR_WID_LEFT (3:0)
   and OVR_WID_RIGHT (19:16) characters, OVR_WID_TOP (7:0) and
   OVR_WID_BOTTOM (23:16) lines, in OVR_CLR -- the palette entry
   OVR_CLR_8 (7:0) at 4 and 8 bpp, OVR_CLR_B/G/R (15:8, 23:16, 31:24)
   above that. Outside it the display is blank. */
void
mach64_update_overscan(mach64_t *mach64)
{
    svga_t *svga = &mach64->svga;

    if (((mach64->crtc_gen_cntl >> 24) & 3) != 3) {
        svga->border_override = 0;
        svga->overscan_color  = svga->pallook[svga->attrregs[0x11]];
        return;
    }

    if (svga->bpp <= 8)
        svga->overscan_color = svga->pallook[mach64->ovr_clr & 0xff];
    else
        svga->overscan_color = makecol32((mach64->ovr_clr >> 24) & 0xff, (mach64->ovr_clr >> 16) & 0xff, (mach64->ovr_clr >> 8) & 0xff);
}

void
mach64_recalctimings(svga_t *svga)
{
    mach64_t *mach64 = (mach64_t *) svga->priv;

    svga->adv_flags &= ~FLAG_NO_SHIFT3;

    if (((mach64->crtc_gen_cntl >> 24) & 3) == 3) {
        /* CRTC_INTERLACE_EN (CRTC_GEN_CNTL bit 1): the vertical registers
           count the lines of the whole frame, and each field scans half of
           them -- ATI's 800x600 89 Hz interlaced mode programs V_DISP 257h
           and V_TOTAL 2BCh (Programmer's Guide C-3). */
        const int ilace = !!(mach64->crtc_gen_cntl & 2);

        /* CRTC_PIX_BY_2_EN (bit 5): the CRTC advances two pixels on each
           pixel clock, so a character of 8 pixels takes 4 clocks. */
        svga->char_width = (mach64->crtc_gen_cntl & 0x20) ? 4 : 8;
        svga->interlace  = ilace;
        svga->vtotal     = ((mach64->crtc_v_total_disp & 2047) + 1) >> ilace;
        svga->dispend    = (((mach64->crtc_v_total_disp >> 16) & 2047) + 1) >> ilace;
        /* CRTC_H_TOTAL is 8 bits on the GX, CX and CT (RRG 3-20) and 9 from
           the VT, where CRTC_H_SYNC_STRT gains CRTC_H_SYNC_STRT_HI in bit 12;
           CRTC_H_DISP stays 8 (VT/RAGE RRG 4-20, 4-21). */
        svga->htotal     = (mach64->crtc_h_total_disp & (mach64->chip->crtc_h_9bit ? 0x1ff : 0xff)) + 1;
        svga->hdisp_time = svga->hdisp = ((mach64->crtc_h_total_disp >> 16) & 255) + 1;
        /* CRTC_H_SYNC_STRT (7:0) is in characters; CRTC_H_SYNC_DLY (10:8)
           delays the sync by pixels within that character (RRG 3-22), finer
           than the character counter this blanking runs on. */
        svga->hblankstart              = (mach64->crtc_h_sync_strt_wid & 255) |
                                         (mach64->chip->crtc_h_9bit ? ((mach64->crtc_h_sync_strt_wid >> 4) & 0x100) : 0);
        svga->hblank_end_val           = (svga->hblankstart +
                                         ((mach64->crtc_h_sync_strt_wid >> 16) & 31) - 1) & 63;
        svga->vsyncstart               = ((mach64->crtc_v_sync_strt_wid & 2047) + 1) >> ilace;
        svga->rowoffset                = (mach64->crtc_off_pitch >> 22);
        {
            double freq = ics2595_getclock(svga->clock_gen);

            /* CLOCK_DIV (bits 5:4): divide by 1, 2 or 4 (RRG 3-4). A clock
               entry nothing has programmed is 0 Hz: keep the last timing. */
            if ((mach64->chip->pll == MACH64_PLL_ICS2595) && (((mach64->clock_cntl >> 4) & 3) < 3))
                freq /= (double) (1 << ((mach64->clock_cntl >> 4) & 3));
            if (freq > 0.0)
                svga->clock = (cpuclock * (double) (1ULL << 32)) / freq;
        }
        /* CRTC_OFFSET is 19:0, in qwords (RRG 3-23). */
        svga->memaddr_latch            = (mach64->crtc_off_pitch & 0xfffff) * 2;
        svga->linedbl = svga->rowcount = 0;
        svga->split                    = 0xffffff;
        svga->vblankstart              = svga->dispend;
        svga->rowcount                 = mach64->crtc_gen_cntl & 1;
        svga->lut_map                  = mach64->chip->palette_hicolor;
        svga->rowoffset <<= 1;

        if (mach64->chip->dac == MACH64_DAC_68860)
            ati68860_ramdac_set_render(svga->ramdac, svga);

        svga->packed_4bpp = !!(((mach64->crtc_gen_cntl >> 8) & 7) == BPP_4);

        switch ((mach64->crtc_gen_cntl >> 8) & 7) {
            case BPP_4:
                /* CRTC_PITCH counts 8 pixels, 4 bytes here: an odd pitch is
                   a line of a whole number of dwords but not of qwords, so
                   the start and the pitch are counted in bytes. (svga's
                   interlaced odd field then starts two lines down, not one:
                   interlace at 4 bpp is not modelled.) */
                svga->render = mach64_render_4bpp;
                svga->hdisp <<= 3;
                svga->bpp = 4;
                svga->adv_flags |= FLAG_NO_SHIFT3;
                svga->rowoffset     = (mach64->crtc_off_pitch >> 22) << 2;
                svga->memaddr_latch = (mach64->crtc_off_pitch & 0xfffff) * 8;
                break;
            case BPP_8:
                if (mach64->chip->dac == MACH64_DAC_INTERNAL)
                    svga->render = svga_render_8bpp_clone_highres;
                svga->hdisp <<= 3;
                svga->rowoffset >>= 1;
                svga->bpp = 8;
                break;
            case BPP_15:
                if (mach64->chip->dac == MACH64_DAC_INTERNAL)
                    svga->render = svga_render_15bpp_highres;
                svga->hdisp <<= 3;
                svga->bpp = 15;
                break;
            case BPP_16:
                if (mach64->chip->dac == MACH64_DAC_INTERNAL)
                    svga->render = svga_render_16bpp_highres;
                svga->hdisp <<= 3;
                svga->bpp = 16;
                break;
            case BPP_24:
                if (mach64->chip->dac == MACH64_DAC_INTERNAL)
                    svga->render = svga_render_24bpp_highres;
                svga->hdisp <<= 3;
                svga->rowoffset = (svga->rowoffset * 3) >> 1;
                svga->bpp = 24;
                break;
            case BPP_32:
                if (mach64->chip->dac == MACH64_DAC_INTERNAL)
                    svga->render = svga_render_32bpp_highres;
                svga->hdisp <<= 3;
                svga->rowoffset <<= 1;
                svga->bpp = 32;
                break;

            default:
                break;
        }

        svga->vram_display_mask = mach64->vram_mask;

        svga->border_override         = 1;
        svga->border_left             = (mach64->ovr_wid_left_right & 0x0f) * 8;
        svga->border_top              = mach64->ovr_wid_top_bottom & 0xff;
        svga->monitor->mon_overscan_x = svga->border_left + ((mach64->ovr_wid_left_right >> 16) & 0x0f) * 8;
        svga->monitor->mon_overscan_y = svga->border_top + ((mach64->ovr_wid_top_bottom >> 16) & 0xff);
    } else {
        /* The VGA display address counter covers 256K of memory, 64K a plane,
           unless ATI36 bit 0 on the GX (VGA Register Guide 5-21) or, from the
           CT, VGA_XCRT_CNT_EN (CRTC_GEN_CNTL bit 30, RRG 3-18, VT/RAGE RRG
           4-28) extends it: the VESA 16-colour modes past 800x600 need it. */
        svga->vram_display_mask = ((mach64->chip->ati_vga_ext && (mach64->regs[0x36] & 0x01)) ||
                                   (!mach64->chip->ati_vga_ext && (mach64->crtc_gen_cntl & (1u << 30)))) ?
                                      mach64->vram_mask : 0x3ffff;
        svga->lut_map           = 0;
        svga->bpp               = 8;

        /* ATI extended modes: start address bits 16 (ATI30 bit 6) and 17
           (ATI23 bit 4), the 256-colour mode (ATI30 bit 5) and interlace
           (ATI3E bit 1) (VGA Register Guide 5-8, 5-15, 5-27). The CT and
           later have none of these registers (VT/RAGE RRG 9-14). */
        if (!mach64->chip->ati_vga_ext)
            svga->interlace = 0;
        else if (mach64->regs[0x30] & 0x40)
            svga->memaddr_latch |= 0x10000;
        if (mach64->regs[0x23] & 0x10)
            svga->memaddr_latch |= 0x20000;
        if ((mach64->regs[0x30] & 0x20) && ((svga->gdcreg[6] & 1) || (svga->attrregs[0x10] & 1)) &&
            (svga->render != svga_render_blank) && !(svga->gdcreg[5] & 0x40)) {
            svga->map8   = svga->pallook;
            svga->render = svga->lowres ? svga_render_8bpp_lowres : svga_render_8bpp_highres;
        }
        if (mach64->chip->ati_vga_ext)
            svga->interlace = !!(mach64->regs[0x3e] & 0x02);
        if (svga->interlace)
            svga->dispend >>= 1;

        if (mach64->chip->ati_vga_ext) {
            /* The dot clock is one of the clock chip's 16 entries: GENMO bits
               3:2 are select bits 1:0, ATI39 bit 1 select bit 2 and ATI3E bit 4
               select bit 3 (VGA Register Guide 4-2, 5-23, 5-27); ATI38 bit 6
               halves it (5-22). The BIOS kit's PCLK table 2 (D-3) has the VGA
               clocks at entries 0 and 1. */
            const int idx  = ((svga->miscout >> 2) & 3) | ((mach64->regs[0x39] & 0x02) ? 4 : 0) |
                             ((mach64->regs[0x3e] & 0x10) ? 8 : 0);
            double    freq = ics2595_getclock_entry(svga->clock_gen, idx);

            if (mach64->regs[0x38] & 0x40)
                freq /= 2.0;
            if (freq > 0.0)
                svga->clock = (cpuclock * (double) (1ULL << 32)) / freq;

            /* ATI31 bits 5:3 = 001 or 101 double-scan in place of CRT09 bit 7,
               as does ATI33 bit 7 (5-16, 5-18). 010 and 110, three of four
               scanning, are not modelled. ATI31 bit 6 halves the vertical
               timings. */
            if ((((mach64->regs[0x31] >> 3) & 0x03) == 0x01) || (mach64->regs[0x33] & 0x80))
                svga->linedbl = 1;
            if (mach64->regs[0x31] & 0x40) {
                svga->vtotal >>= 1;
                svga->dispend >>= 1;
                svga->vsyncstart >>= 1;
                svga->vblankstart >>= 1;
            }
        } else if (mach64->chip->pll != MACH64_PLL_ICS2595) {
            /* From the CT the dot clock is the PLL's VCLK that GENMO bits
               3:2 pick; CLOCK_SEL picks it only outside VGA modes (VT/RAGE
               RRG 4-38). A clock nothing has programmed keeps the last
               timing. */
            const double freq = mach64_pll_vga_clock(mach64);

            if (freq > 0.0)
                svga->clock = (cpuclock * (double) (1ULL << 32)) / freq;
        }
    }

    mach64_update_overscan(mach64);

    /* CRTC_DISPLAY_DIS (CRTC_GEN_CNTL bit 6) holds the blanking signal
       active, whichever CRTC mode is running (RRG 3-20). */
    if (mach64->crtc_gen_cntl & 0x40)
        svga->render = svga_render_blank;
}

/* CRTC_INT_CNTL (RRG 3-21): each interrupt's status bit sits one above its
   enable bit, and writing 1 to a status bit acknowledges it. The GX has the
   vertical blank (enable 1, status 2) and the vertical line (3, 4); the CT
   and later add the snapshot, I2C, capture, overlay and one-shot ones. The
   VT's are the vertical blank and line, video-in even and odd field
   (16, 18), overlay end of frame (20) and VMC exception (22), with 15:7
   reserved (VT RRG 4-26). */
uint32_t
mach64_crtc_int_en(const mach64_t *mach64)
{
    return mach64->chip->crtc_int_mask;
}

/* The line of the frame at svga's line count vc: in an interlaced mode
   each field scans every other one (CRTC_CRNT_VLINE, RRG 3-25). */
static uint32_t
mach64_vline(const svga_t *svga, int vc)
{
    if (svga->interlace)
        return ((vc << 1) | (svga->oddeven & 1)) & 0x7ff;
    return vc & 0x7ff;
}

/* CRTC_ENABLE clear holds the CRTC in reset. From the CT on the VGA shares
   it, so then there is no picture, its line count stays at 0 and it raises
   no blank or line status or interrupts (VT/RAGE RRG 4-27). The GX's VGA
   has a CRTC of its own. */
static int
mach64_crtc_in_reset(const mach64_t *mach64)
{
    return !mach64->chip->ati_vga_ext && !(mach64->crtc_gen_cntl & CRTC_ENABLE);
}

/* The line of the frame the CRTC is on. */
uint32_t
mach64_crnt_vline(const mach64_t *mach64)
{
    if (mach64_crtc_in_reset(mach64))
        return 0;
    return mach64_vline(&mach64->svga, mach64->svga.vc);
}

uint32_t
mach64_crtc_int_cntl_read(const mach64_t *mach64)
{
    uint32_t ret = mach64->crtc_int_cntl & ~0x61;

    if (mach64_crtc_in_reset(mach64))
        return ret;
    if (!mach64->svga.dispon)
        ret |= 0x01; /* CRTC_VBLANK */
    if (mach64_crnt_vline(mach64) & 1)
        ret |= 0x20; /* CRTC_VLINE_SYNC: odd scan line */
    if (mach64->svga.interlace && (mach64->svga.oddeven & 1))
        ret |= 0x40; /* CRTC_FRAME: odd frame */
    return ret;
}

/* CRTC_VLINE_INT (CRTC_INT_CNTL bit 4) sets when the CRTC reaches the line
   in CRTC_VLINE (RRG 3-25). */
void
mach64_line_callback(svga_t *svga)
{
    mach64_t *mach64 = (mach64_t *) svga->priv;
    /* svga starts a frame's first line with its count still at vtotal and
       wraps it after this call. */
    const int vc = (svga->vc == svga->vtotal) ? 0 : svga->vc;

    if (mach64_crtc_in_reset(mach64) || (mach64_vline(svga, vc) != (mach64->crtc_vline & 0x7ff)))
        return;
    mach64->crtc_int_cntl |= 0x10;
    mach64_update_irqs(mach64);
}

/* CRTC_VBLANK_INT (CRTC_INT_CNTL bit 2) sets as the display ends. */
void
mach64gx_vblank_start(svga_t *svga)
{
    mach64_t *mach64 = (mach64_t *) svga->priv;

    mach64->crtc_int_cntl |= 4;
    mach64_update_irqs(mach64);
    mach64_update_overscan(mach64);
}

/* A frame starts: what the triangle pipeline holds over the memory it shows, the display, the cursor and the overlay's
   source, goes there first. The rows are the accelerator's; a VGA mode's bytes are not known, and it shows all. */
void
mach64_vsync(svga_t *svga)
{
    mach64_t *mach64 = (mach64_t *) svga->priv;

    if (((mach64->crtc_gen_cntl >> 24) & 3) != 3) {
        mach64_vram_access_all(mach64);
        return;
    }
    mach64_vram_access(mach64, svga->memaddr, ((uint32_t) svga->dispend << svga->interlace) * mach64_crtc_line_bytes(svga));
    if (svga->hwcursor.ena)
        mach64_vram_access(mach64, svga->hwcursor.addr, 64 * 16);
    if (svga->overlay.ena)
        mach64_overlay_access(mach64);
}

void
mach64_vblank_start(svga_t *svga)
{
    mach64_t *mach64          = (mach64_t *) svga->priv;
    int       overlay_cmp_mix = (mach64->overlay_key_cntl >> 8) & 0xf;

    if (!mach64_crtc_in_reset(mach64)) {
        mach64->crtc_int_cntl |= 4;
        /* The Rage Pro's second vertical blank flag, CRTC_VBLANK_BIT2_INT
           (31), which ATI's DirectDraw driver for it waits on after a flip
           instead of CRTC_VBLANK_INT. */
        if (mach64->chip->vblank_bit2_int)
            mach64->crtc_int_cntl |= 0x80000000;
        mach64_update_irqs(mach64);
    }
    mach64_update_overscan(mach64);

    /* The window is taken at the vertical sync unless OVERLAY_Y_X_LOCK holds
       the last one (VT/RAGE RRG 5-6). "The start and end coordinates are
       inclusive" (5-7). */
    if (!mach64->overlay_locked) {
        svga->overlay.x         = (mach64->overlay_y_x_start >> 16) & 0x7ff;
        svga->overlay.y         = mach64->overlay_y_x_start & 0x7ff;
        svga->overlay.cur_xsize = ((mach64->overlay_y_x_end >> 16) & 0x7ff) - svga->overlay.x + 1;
        svga->overlay.cur_ysize = (mach64->overlay_y_x_end & 0x7ff) - svga->overlay.y + 1;
    }

    if (mach64->chip->overlay >= MACH64_OVERLAY_VTB) {
        svga->overlay.addr  = mach64->scaler_buf_offset[0] & 0x3fffff;
        svga->overlay.pitch = mach64->scaler_buf_pitch & 0xfff;
    } else {
        svga->overlay.addr  = mach64->buf_offset[0] & 0x3ffff8;
        svga->overlay.pitch = mach64->buf_pitch[0] & 0xfff;
    }

    /* OVERLAY_CMP_MIX 1 hides the overlay; the GT-B's mixer, bit 8 alone
       (mach64_overlay_draw), has no such function. */
    svga->overlay.ena = (mach64->overlay_scale_cntl & OVERLAY_EN) && ((mach64->chip->overlay == MACH64_OVERLAY_GTB) || (overlay_cmp_mix != 1));

    mach64->overlay_line = 0;
    mach64->overlay_base = svga->overlay.addr;
}

/* The picture is off while CRTC_HSYNC_DIS or CRTC_VSYNC_DIS (CRTC_GEN_CNTL
   2, 3) stops a sync or the CRTC is held in reset, while DAC_PDWN (DAC_CNTL 15) powers the internal DAC
   down (VT RRG 4-34), or in the LT's power management states. */
void
mach64_update_dpms(mach64_t *mach64)
{
    const int sync_off = !!(mach64->crtc_gen_cntl & 0x0c) || mach64_crtc_in_reset(mach64);
    const int dac_off  = (mach64->chip->dac == MACH64_DAC_INTERNAL) && (mach64->dac_cntl & (1u << 15));
    const int pm_off   = mach64->chip->lt_pm && mach64_lt_pm_status(mach64);

    mach64->svga.dpms = sync_off || dac_off || pm_off;
}

uint32_t
mach64_conv_16to32(svga_t* svga, uint16_t color, uint8_t bpp)
{
    uint32_t ret = 0x00000000;

    /* Each component goes through its own channel of the palette, as in
       svga_lookup_lut_ram(): red through the red LUT, blue through the
       blue (VBE 4F09h loads them apart). */
    if (svga->lut_map) {
        if (bpp == 15) {
            uint8_t b = getcolb(svga->pallook[(color & 0x1f) << 3]);
            uint8_t g = getcolg(svga->pallook[(color & 0x3e0) >> 2]);
            uint8_t r = getcolr(svga->pallook[(color & 0x7c00) >> 7]);
            ret = (video_15to32[color] & 0xFF000000) | makecol(r, g, b);
        } else {
            uint8_t b = getcolb(svga->pallook[(color & 0x1f) << 3]);
            uint8_t g = getcolg(svga->pallook[(color & 0x7e0) >> 3]);
            uint8_t r = getcolr(svga->pallook[(color & 0xf800) >> 8]);
            ret = (video_16to32[color] & 0xFF000000) | makecol(r, g, b);
        }
    } else
        ret = (bpp == 15) ? video_15to32[color] : video_16to32[color];

    return ret;
}
