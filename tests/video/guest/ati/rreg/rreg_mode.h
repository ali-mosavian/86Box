/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's display set-up, shared by the display block
 *          (rreg_disp.c) and the overlay block (rreg_ovl.c): the CRTC1,
 *          DAC, palette and pixel clock register names, the waits on the
 *          raster, a frame's DAC CRC, an extended mode set the way Linux
 *          and the DDX set CRTC1 (radeon_legacy_crtc.c
 *          radeon_set_crtc_timing and radeon_set_pll, xf86-video-ati
 *          legacy_crtc.c), and the display state a block saves before it
 *          sets modes and puts back at its end, which brings the
 *          console's VGA text mode back. Each block that includes this
 *          keeps its own copy of the state below. Sources as rreg_disp.c
 *          gives them: the M6 Register Reference Guide
 *          (RRG-216M6-00-01OEM, by page), Linux drivers/gpu/drm/radeon
 *          and doc/hardware/ati-radeon-display.md.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef RREG_MODE_H
#define RREG_MODE_H
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers (M6 RRG; Linux radeon_reg.h) ---- */

#define CRTC_GEN_CNTL         0x0050
#define CRTC_EXT_CNTL         0x0054
#define DAC_CNTL              0x0058
#define GPIO_VGA_DDC          0x0060
#define GPIO_DVI_DDC          0x0064
#define GPIO_MONID            0x0068
#define GPIO_CRT2_DDC         0x006c
#define DAC_CNTL2             0x007c
#define I2C_CNTL_1            0x0094
#define PALETTE_INDEX         0x00b0
#define PALETTE_DATA          0x00b4
#define CRTC_H_TOTAL_DISP     0x0200
#define CRTC_H_SYNC_STRT_WID  0x0204
#define CRTC_V_TOTAL_DISP     0x0208
#define CRTC_V_SYNC_STRT_WID  0x020c
#define CRTC_VLINE_CRNT_VLINE 0x0210
#define CRTC_CRNT_FRAME       0x0214
#define CRTC_GUI_TRIG_VLINE   0x0218
#define CRTC_OFFSET_RIGHT     0x0220
#define CRTC_OFFSET           0x0224
#define CRTC_OFFSET_CNTL      0x0228
#define CRTC_PITCH            0x022c
#define OVR_CLR               0x0230
#define OVR_WID_LEFT_RIGHT    0x0234
#define OVR_WID_TOP_BOTTOM    0x0238
#define DISPLAY_BASE_ADDR     0x023c
#define CUR_OFFSET            0x0260
#define CUR_HORZ_VERT_POSN    0x0264
#define CUR_HORZ_VERT_OFF     0x0268
#define CUR_CLR0              0x026c
#define CUR_CLR1              0x0270
#define CRTC_MORE_CNTL        0x027c
#define DAC_EXT_CNTL          0x0280
#define FP_VERT_STRETCH       0x0290
#define ICON_OFFSET           0x02b0
#define ICON_HORZ_VERT_POSN   0x02b4
#define ICON_HORZ_VERT_OFF    0x02b8
#define ICON_CLR0             0x02bc
#define ICON_CLR1             0x02c0
#define DAC_CRC_SIG           0x02cc /* Linux radeon_reg.h, NetBSD radeonfbreg.h */
#define GRPH_BUFFER_CNTL      0x02f0
#define SURF0_LOWER_BOUND     0x0b04
#define SURF0_UPPER_BOUND     0x0b08
#define SURF0_INFO            0x0b0c
#define DAC_CRC_SIG1          0x0d18
#define DAC_CRC_SIG2          0x0d1c

/* PLL registers through CLOCK_CNTL_INDEX (M6 RRG pp. 2-34 to 2-45) */
#define PPLL_CNTL     0x02
#define PPLL_REF_DIV  0x03
#define PPLL_DIV_0    0x04
#define PPLL_DIV_3    0x07
#define VCLK_ECP_CNTL 0x08
#define HTOTAL_CNTL   0x09

/* CRTC_GEN_CNTL (M6 RRG p. 2-209) */
#define DBL_SCAN_EN   0x00000001
#define INTERLACE_EN  0x00000002
#define BYPASS_LUT_EN 0x00004000 /* radeonfb's name; not in the guide */
#define ICON_EN       0x00008000
#define CUR_EN        0x00010000
#define VSTAT_MODE    0x00060000
#define CUR_MODE(m)   ((u32) (m) << 20)
#define EXT_DISP_EN   0x01000000
#define CRTC_EN       0x02000000
#define DISP_REQ_EN_B 0x04000000

/* CRTC_EXT_CNTL (p. 2-212) */
#define XCRT_CNT_EN    0x00000040
#define HSYNC_DIS      0x00000100
#define VSYNC_DIS      0x00000200
#define DISPLAY_DIS    0x00000400
#define SYNC_TRISTATE  0x00000800
#define HSYNC_TRISTATE 0x00001000
#define VSYNC_TRISTATE 0x00002000
#define CRT_ON         0x00008000
#define VGA_MEM_PS_EN  0x00080000
#define DPMS_BITS      (HSYNC_DIS | VSYNC_DIS | DISPLAY_DIS)

/* DAC_CNTL (p. 2-151) */
#define DAC_RANGE_BLANK 0x00000007
#define DAC_CMP_EN      0x00000008
#define DAC_CMP_OUTS    0x000000f0
#define DAC_8BIT_EN     0x00000100
#define DAC_4BPP_ORDER  0x00000200
#define DAC_VGA_ADR_EN  0x00002000
#define DAC_EXPAND_MODE 0x00004000
#define DAC_PDWN        0x00008000
#define DAC_CRT_SENSE   0x00010000
#define DAC_CRT_DET_ON  0x00020000
#define DAC_CRC_CONT_EN 0x00040000
#define DAC_CRC_EN      0x00080000
#define DAC_MASK_ALL    0xff000000

/* CRTC_OFFSET and CRTC_OFFSET_CNTL (pp. 2-203 to 2-206) */
#define OFFSET_LOCK     0x80000000
#define GUI_TRIG_OFFSET 0x40000000
#define TILE_EN         0x00008000
#define FLIP_CNTL       0x00010000
#define STEREO_OFFSET   0x00020000
#define STEREO_SYNC     0x00200000
#define GUI_TRIG_LEFT   0x10000000

/* GEN_INT_STATUS (p. 2-86; Linux r100d.h) */
#define INT_VBLANK 0x00000001
#define INT_VLINE  0x00000002
#define INT_VSYNC  0x00000004
#define INT_I2C    0x00020000
#define INT_RASTER (INT_VBLANK | INT_VLINE | INT_VSYNC)

/* PPLL_CNTL (p. 2-34, Linux radeon_reg.h) */
#define PPLL_RESET      0x00000001
#define PPLL_SLEEP      0x00000002
#define PPLL_PVG_MASK   0x00003800
#define PPLL_ATOMIC_EN  0x00010000
#define PPLL_VGA_ATOMIC 0x00020000
#define PPLL_ATOMIC_SYN 0x00040000
#define PPLL_UPDATE     0x00008000 /* PPLL_REF_DIV and PPLL_DIV_n bit 15: ATOMIC_UPDATE_W / _R */

/* the CRTC_PIX_WIDTH formats' bits a pixel */
static const u32 fmt_bits[9] = { 0, 4, 8, 16, 16, 24, 32, 16, 16 };

/* ---- state ---- */

static u32 dba;      /* DISPLAY_BASE_ADDR the block uses: MC_FB_START, so offsets are video memory offsets */
static u32 post_ref; /* PPLL_REF_DIV as POST left it */

/* Busy for ms of guest time. */
static inline void
hold(u32 ms)
{
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < ms)
        ;
}

/* ---- waits ---- */

static inline int
in_ext(rr *r)
{
    return !!(rd(r, CRTC_GEN_CNTL) & EXT_DISP_EN);
}

/* n changes of CRTC_CRNT_FRAME, at most ms milliseconds; 1 if they came. */
static inline int
wait_frames(rr *r, u32 n, u32 ms)
{
    u32 f = rd(r, CRTC_CRNT_FRAME), t0 = plat_ms();
    while (n) {
        u32 g = rd(r, CRTC_CRNT_FRAME);
        if (g != f) {
            f = g;
            n--;
        } else if (plat_ms() - t0 > ms)
            return 0;
    }
    return 1;
}

/* One CRC of the next frame (one shot): sig[0] DAC_CRC_SIG (2CCh, Linux), sig[1], sig[2] DAC_CRC_SIG1, _SIG2 (D18h,
   D1Ch, the M6 guide); which the R100 has is open. */
static inline void
crc_frame(rr *r, u32 *sig)
{
    u32 d = rd(r, DAC_CNTL) & ~(DAC_CRC_EN | DAC_CRC_CONT_EN);
    wr(r, DAC_CNTL, d);
    wr(r, DAC_CNTL, d | DAC_CRC_EN);
    wait_frames(r, 3, 200);
    sig[0] = rd(r, DAC_CRC_SIG);
    sig[1] = rd(r, DAC_CRC_SIG1);
    sig[2] = rd(r, DAC_CRC_SIG2);
    wr(r, DAC_CNTL, d);
}

/* Three frames so the screen shows what is set, then the screenshot. */
static inline void
shot(rr *r, const char *what)
{
    if (in_ext(r))
        wait_frames(r, 3, 300);
    else
        rr_vga_retraces(3, 300);
    rr_note(r, "shot %s", what);
    plat_shot(what);
}

static inline u32
crnt_vline(rr *r)
{
    return (rd(r, CRTC_VLINE_CRNT_VLINE) >> 16) & 0xfff;
}

/* Waits until the raster is on line l, or at most 4 lines on (at most 100 ms). */
static inline void
wait_line(rr *r, u32 l)
{
    u32 t0 = plat_ms(), v;
    while (((v = crnt_vline(r)) < l || v > l + 4) && plat_ms() - t0 < 100)
        ;
}

/* ---- the pixel clock (M6 RRG pp. 2-34 to 2-45; Linux radeon_set_pll) ---- */

static const u32 post_div[8] = { 1, 2, 4, 8, 3, 16, 6, 12 };

static inline u32
pix_hz(u32 ref, u32 fb, u32 code)
{
    u32 q = 27000000u / ref, rem = 27000000u % ref;
    return (q * fb + rem * fb / ref) / post_div[code & 7];
}

static inline int
ppll_update(rr *r)
{
    u32 i;
    for (i = 0; i < 10000 && (rr_pll_rd(r, PPLL_REF_DIV) & PPLL_UPDATE); i++)
        ;
    rr_pll_wr(r, PPLL_REF_DIV, rr_pll_rd(r, PPLL_REF_DIV) | PPLL_UPDATE);
    for (i = 0; i < 10000 && (rr_pll_rd(r, PPLL_REF_DIV) & PPLL_UPDATE); i++)
        ;
    return i < 10000;
}

static inline void
div_sel(rr *r, u32 sel)
{
    wr8(r, CLOCK_CNTL_INDEX + 1, (u8) ((rd8(r, CLOCK_CNTL_INDEX + 1) & ~3u) | sel));
}

/* PPLL_DIV_3 = fb, post code; REF_DIV ref; the pixel clock on the PPLL. Linux radeon_set_pll's order. */
static inline void
ppll_set(rr *r, u32 ref, u32 fb, u32 code)
{
    u32 vco = pix_hz(ref, fb, 0) / 1000000u;
    u32 pvg = vco >= 300 ? 7 : vco >= 180 ? 4
                                          : 1;
    if ((rr_pll_rd(r, PPLL_DIV_3) & 0x707ff) == (fb | code << 16) && (rr_pll_rd(r, PPLL_REF_DIV) & 0x3ff) == ref
        && (rr_pll_rd(r, VCLK_ECP_CNTL) & 3) == 3 && ((rd(r, CLOCK_CNTL_INDEX) >> 8) & 3) == 3
        && !(rr_pll_rd(r, PPLL_CNTL) & (PPLL_RESET | PPLL_SLEEP | PPLL_ATOMIC_EN | PPLL_VGA_ATOMIC))
        && !rr_pll_rd(r, HTOTAL_CNTL))
        return;
    rr_pll_wr(r, VCLK_ECP_CNTL, rr_pll_rd(r, VCLK_ECP_CNTL) & ~3u);
    u32 c = (rr_pll_rd(r, PPLL_CNTL) & ~PPLL_PVG_MASK) | PPLL_RESET | PPLL_ATOMIC_EN | PPLL_VGA_ATOMIC | pvg << 11;
    rr_pll_wr(r, PPLL_CNTL, c);
    div_sel(r, 3);
    rr_pll_wr(r, PPLL_REF_DIV, (rr_pll_rd(r, PPLL_REF_DIV) & ~(0x3ffu | PPLL_UPDATE)) | ref);
    u32 d = rr_pll_rd(r, PPLL_DIV_3) & ~PPLL_UPDATE;
    rr_pll_wr(r, PPLL_DIV_3, (d & ~0x7ffu) | fb);
    rr_pll_wr(r, PPLL_DIV_3, (d & ~0x707ffu) | fb | code << 16);
    ppll_update(r);
    rr_pll_wr(r, HTOTAL_CNTL, 0);
    rr_pll_wr(r, PPLL_CNTL, c & ~(PPLL_RESET | PPLL_SLEEP | PPLL_ATOMIC_EN | PPLL_VGA_ATOMIC));
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < 5) /* lock (radeonfb waits 5 ms) */
        ;
    rr_pll_wr(r, VCLK_ECP_CNTL, (rr_pll_rd(r, VCLK_ECP_CNTL) & ~3u) | 3);
}

typedef struct timing {
    u32 w, h, ht, hss, hse, vt, vss, vse; /* pixels and lines */
    u32 khz;                              /* pixel clock */
} timing;

/* VESA 640x480 at 60 Hz (the display chapter's worked example) */
static const timing T640 = { 640, 480, 800, 656, 752, 525, 490, 492, 25175 };

/* The PPLL for khz with REF_DIV ref: the largest legacy post divider that keeps the VCO at 350 MHz or less. */
static inline void
pll_for(u32 khz, u32 ref, u32 *fb, u32 *code)
{
    static const u32 codes[] = { 5, 7, 6, 3, 2, 4, 1, 0 }; /* 16, 12, 6, 8, 4, 3, 2, 1 */
    for (u32 i = 0; i < 8; i++) {
        u32 vco = khz * post_div[codes[i]];
        if (vco <= 350000 && vco >= 125000) {
            *code = codes[i];
            *fb   = (vco * ref + 13500) / 27000;
            return;
        }
    }
    *code = 7;
    *fb   = (khz * 12 * ref + 13500) / 27000;
}

/* The reference divider the block uses: POST's, unless its feedback divider would not fit. */
static inline u32
mode_ref(const timing *t)
{
    u32 fb, code;
    pll_for(t->khz, post_ref, &fb, &code);
    return (post_ref >= 2 && fb >= 4 && fb <= 0x7ff) ? post_ref : 27;
}

static u32 cur_ref, cur_fb, cur_code; /* the PPLL the last mode set programmed */

/* An extended mode as Linux and the DDX set CRTC1 (display chapter, "Mode set"): fmt CRTC_PIX_WIDTH, the frame at
   video memory off with pitch_px pixels a row, flags extra CRTC_GEN_CNTL bits. DPMS on, the 8-bit DAC with the
   palette reachable from the VGA ports, the cursor and icon off. */
static inline void
mode_set(rr *r, const timing *t, u32 fmt, u32 off, u32 pitch_px, u32 flags)
{
    u32 gen = EXT_DISP_EN | CRTC_EN | fmt << 8 | flags;
    wr(r, OVR_CLR, 0);
    wr(r, OVR_WID_LEFT_RIGHT, 0);
    wr(r, OVR_WID_TOP_BOTTOM, 0);
    wr(r, CRTC_GEN_CNTL, gen | DISP_REQ_EN_B);
    wr(r, CRTC_EXT_CNTL, rd(r, CRTC_EXT_CNTL) | XCRT_CNT_EN | DPMS_BITS);
    wr(r, CRTC_H_TOTAL_DISP, ((t->ht / 8 - 1) & 0x3ff) | (t->w / 8 - 1) << 16);
    wr(r, CRTC_H_SYNC_STRT_WID, ((t->hss - 8) & 0x1fff) | ((t->hse - t->hss) / 8) << 16 | 0x00800000);
    wr(r, CRTC_V_TOTAL_DISP, (t->vt - 1) | (t->h - 1) << 16);
    wr(r, CRTC_V_SYNC_STRT_WID, (t->vss - 1) | (t->vse - t->vss) << 16 | 0x00800000);
    wr(r, DISPLAY_BASE_ADDR, dba);
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT);
    wr(r, CRTC_OFFSET, r->fb_mc - dba + off);
    wr(r, CRTC_PITCH, (pitch_px / 8) | (pitch_px / 8) << 16);
    wr(r, CRTC_GEN_CNTL, gen);
    cur_ref = mode_ref(t);
    pll_for(t->khz, cur_ref, &cur_fb, &cur_code);
    ppll_set(r, cur_ref, cur_fb, cur_code);
    /* GRPH_BUFFER_CNTL as Linux r100_bandwidth_update fills it: start = stop = the line's 16-byte units, capped */
    u32 limit = r->tcl ? 0x7c : 0x5c, req = t->w * fmt_bits[fmt] / 128;
    req = (req > limit ? limit : req) & ~3u;
    wr(r, GRPH_BUFFER_CNTL, 0x20000000u | (req >= limit - 4 ? 0 : req / 2) << 16 | req << 8 | req);
    wr(r, CRTC_EXT_CNTL, (rd(r, CRTC_EXT_CNTL) & ~DPMS_BITS) | CRT_ON);
    wr(r, DAC_EXT_CNTL, 0);
    wr(r, DAC_CNTL, (rd(r, DAC_CNTL) & DAC_RANGE_BLANK) | DAC_MASK_ALL | DAC_VGA_ADR_EN | DAC_8BIT_EN);
}

/* ---- saved state ---- */

static const u32 saved_mmio[] = {
    CRTC_GEN_CNTL,
    CRTC_EXT_CNTL,
    DAC_CNTL,
    DAC_CNTL2,
    DAC_EXT_CNTL,
    CRTC_H_TOTAL_DISP,
    CRTC_H_SYNC_STRT_WID,
    CRTC_V_TOTAL_DISP,
    CRTC_V_SYNC_STRT_WID,
    CRTC_VLINE_CRNT_VLINE,
    CRTC_GUI_TRIG_VLINE,
    CRTC_OFFSET_RIGHT,
    CRTC_PITCH,
    OVR_CLR,
    OVR_WID_LEFT_RIGHT,
    OVR_WID_TOP_BOTTOM,
    DISPLAY_BASE_ADDR,
    CUR_HORZ_VERT_OFF,
    CUR_HORZ_VERT_POSN,
    CUR_CLR0,
    CUR_CLR1,
    CRTC_MORE_CNTL,
    FP_VERT_STRETCH,
    ICON_HORZ_VERT_POSN,
    ICON_HORZ_VERT_OFF,
    ICON_CLR0,
    ICON_CLR1,
    GRPH_BUFFER_CNTL,
    GEN_INT_CNTL,
    GPIO_VGA_DDC,
    GPIO_DVI_DDC,
    GPIO_MONID,
    GPIO_CRT2_DDC,
    I2C_CNTL_1,
    SURFACE_CNTL,
    SURF0_LOWER_BOUND,
    SURF0_UPPER_BOUND,
    SURF0_INFO,
};
#define N_SAVED (sizeof(saved_mmio) / sizeof(saved_mmio[0]))

static struct {
    u32 mmio[N_SAVED];
    u32 offset, offset_cntl, cur_offset, icon_offset, clock_index;
    u32 pll[8];   /* PPLL_CNTL .. HTOTAL_CNTL */
    u8  pal[768]; /* the VGA palette as the VGA ports read it, 6 bits a channel */
    u8  misc;
} saved;

/* Saves the display state and shoots the console as the block found it (shot_name); restore_state's shot is
   compared with it. block names the block in the log line. */
static inline void
save_state(rr *r, const char *block, const char *shot_name)
{
    for (u32 i = 0; i < N_SAVED; i++)
        saved.mmio[i] = rd(r, saved_mmio[i]);
    saved.offset      = rd(r, CRTC_OFFSET) & 0x07fffff8;
    saved.offset_cntl = rd(r, CRTC_OFFSET_CNTL) & ~(OFFSET_LOCK | GUI_TRIG_OFFSET | STEREO_SYNC);
    saved.cur_offset  = rd(r, CUR_OFFSET) & 0x07ffffff;
    saved.icon_offset = rd(r, ICON_OFFSET) & 0x7fffffff;
    saved.clock_index = rd(r, CLOCK_CNTL_INDEX);
    for (u32 i = 0; i < 8; i++)
        saved.pll[i] = rr_pll_rd(r, PPLL_CNTL + i);
    plat_outb(0x3c7, 0);
    for (u32 i = 0; i < 768; i++)
        saved.pal[i] = plat_inb(0x3c9);
    saved.misc = plat_inb(0x3cc);
    post_ref   = saved.pll[PPLL_REF_DIV - PPLL_CNTL] & 0x3ff;
    dba        = r->fb_mc & 0xffc00000u;
    rr_logf("%s: saved CRTC_GEN_CNTL %08x CRTC_EXT_CNTL %08x DAC_CNTL %08x PPLL_REF_DIV %x DIV_0..3 %x %x %x %x "
            "VCLK_ECP_CNTL %x MISC %x",
            block, saved.mmio[0], saved.mmio[1], saved.mmio[2], saved.pll[1], saved.pll[2], saved.pll[3], saved.pll[4],
            saved.pll[5], saved.pll[6], saved.misc);
    rr_vga_retraces(3, 300);
    plat_shot(shot_name);
}

/* ---- back to the console ---- */

/* Puts back what save_state saved, the console's VGA text mode with it, and shoots the console (shot_name). */
static inline void
restore_state(rr *r, const char *block, const char *shot_name)
{
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~(CUR_EN | ICON_EN));
    wr(r, CRTC_GEN_CNTL, saved.mmio[0]);
    /* the PPLL: writes straight through, then the saved controls */
    rr_pll_wr(r, VCLK_ECP_CNTL, saved.pll[6] & ~3u);
    rr_pll_wr(r, PPLL_CNTL, saved.pll[0] & ~(PPLL_ATOMIC_EN | PPLL_VGA_ATOMIC));
    rr_pll_wr(r, PPLL_REF_DIV, saved.pll[1] & ~PPLL_UPDATE);
    for (u32 i = 0; i < 4; i++)
        rr_pll_wr(r, PPLL_DIV_0 + i, saved.pll[2 + i] & ~PPLL_UPDATE);
    rr_pll_wr(r, PPLL_CNTL, saved.pll[0]);
    rr_pll_wr(r, HTOTAL_CNTL, saved.pll[7]);
    rr_pll_wr(r, VCLK_ECP_CNTL, saved.pll[6]);
    wr8(r, CLOCK_CNTL_INDEX + 1, (u8) (saved.clock_index >> 8));
    for (u32 i = 0; i < N_SAVED; i++)
        wr(r, saved_mmio[i], saved.mmio[i]);
    wr(r, CRTC_OFFSET_CNTL, saved.offset_cntl);
    wr(r, CRTC_OFFSET, saved.offset);
    wr(r, CUR_OFFSET, saved.cur_offset);
    wr(r, ICON_OFFSET, saved.icon_offset);
    wr(r, GEN_INT_STATUS, INT_RASTER | INT_I2C);
    plat_outb(0x3c2, saved.misc);
    plat_outb(0x3c8, 0); /* DAC_CNTL is POST's again: 6-bit VGA DAC writes */
    for (u32 i = 0; i < 768; i++)
        plat_outb(0x3c9, saved.pal[i]);
    u32 bad = 0;
    for (u32 i = 0; i < N_SAVED; i++)
        bad += rd(r, saved_mmio[i]) != saved.mmio[i];
    rr_logf("%s: restored; %u of %u saved registers read back otherwise; CRTC_GEN_CNTL %08x CRTC_EXT_CNTL %08x "
            "PPLL_DIV_0..3 %x %x %x %x",
            block, bad, (u32) N_SAVED, rd(r, CRTC_GEN_CNTL), rd(r, CRTC_EXT_CNTL), rr_pll_rd(r, PPLL_DIV_0),
            rr_pll_rd(r, PPLL_DIV_0 + 1), rr_pll_rd(r, PPLL_DIV_0 + 2), rr_pll_rd(r, PPLL_DIV_0 + 3));
    rr_vga_retraces(3, 300);
    plat_shot(shot_name);
}

#endif
