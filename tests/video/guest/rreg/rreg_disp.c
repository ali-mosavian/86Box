/* SPDX-License-Identifier: GPL-2.0-or-later */
/* rreg's display block (rreg-disp-*, and rreg-pm-dpms for DPMS through CRTC_EXT_CNTL): the VGA core's CRTC ports,
   CRTC1's timing, scanout, status and raster events, the DAC and palette, the hardware cursor and icon, the pixel
   clock PLL, the DDC pads and the multimedia I2C master. It runs late (before the overlay block) on a board the video
   BIOS left in VGA text mode.

   The block saves the display registers, the PLL registers and the VGA palette first, runs the register cases in
   VGA mode, then sets extended modes the way the open drivers do (Linux radeon_legacy_crtc.c radeon_set_crtc_timing
   and radeon_set_pll, xf86-video-ati legacy_crtc.c) and draws known frames with the CPU. Raster, clock and status
   rules are checked in the log against the documented values; what only the screen shows goes to plat_shot, and the
   ATI test library's host checker rregshots/disp.py decides those shots from the same pattern rules (pat, pal_rgb,
   the cursor images below). At the end the saved state goes back and the console's VGA text mode returns.

   Sources: ATI "Mobility M6 Register Reference Guide" (RRG-216M6-00-01OEM, cited by page), Linux drivers/gpu/drm/
   radeon (radeon_legacy_crtc.c, radeon_legacy_encoders.c, radeon_i2c.c, radeon_cursor.c, r100.c, r100d.h,
   radeon_reg.h), xf86-video-ati (legacy_crtc.c, radeon_cursor.c), NetBSD radeonfb (radeonfb.c, radeonfbreg.h), ATI
   driver traces as doc/hardware/ati-radeon-display.md quotes them, and that chapter, which collects the rest. */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers only this block uses (M6 RRG; Linux radeon_reg.h) ---- */

#define CRTC_GEN_CNTL         0x0050
#define CRTC_EXT_CNTL         0x0054
#define CRTC_EXT_CNTL_DPMS    0x0055 /* byte alias of [15:8] (DDX radeon_reg.h CRTC_EXT_CNTL_DPMS_BYTE) */
#define DAC_CNTL              0x0058
#define CRTC_STATUS           0x005c
#define GPIO_VGA_DDC          0x0060
#define GPIO_DVI_DDC          0x0064
#define GPIO_MONID            0x0068
#define GPIO_CRT2_DDC         0x006c
#define DAC_CNTL2             0x007c
#define I2C_CNTL_0            0x0090
#define I2C_CNTL_1            0x0094
#define I2C_DATA              0x0098
#define PALETTE_INDEX         0x00b0
#define PALETTE_DATA          0x00b4
#define PALETTE_30_DATA       0x00b8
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
#define GRPH_BUFFER_CNTL      0x02f0
#define SURF0_LOWER_BOUND     0x0b04
#define SURF0_UPPER_BOUND     0x0b08
#define SURF0_INFO            0x0b0c
#define DAC_CRC_SIG           0x02cc /* Linux radeon_reg.h, NetBSD radeonfbreg.h */
#define DAC_MACRO_CNTL        0x0d04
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

#define CUR_LOCK        0x80000000

/* I2C_CNTL_0 and I2C_CNTL_1 (pp. 2-287, 2-288; Linux radeon_i2c.c) */
#define I2C_DONE     0x00000001
#define I2C_NACK     0x00000002
#define I2C_HALT     0x00000004
#define I2C_SOFT_RST 0x00000020
#define I2C_DRIVE_EN 0x00000040
#define I2C_START    0x00000100
#define I2C_STOP     0x00000200
#define I2C_RECEIVE  0x00000400
#define I2C_ABORT    0x00000800
#define I2C_GO       0x00001000
#define I2C_EN       0x00020000

/* WAIT_UNTIL (CP chapter, M6 RRG pp. 2-82, 2-83) */
#define WAIT_CRTC_PFLIP 0x00000001
#define WAIT_CRTC_VLINE 0x00000008

/* ---- where the block keeps its frames (the cases keep the first 4 MB; the VGA planes are in the first 256 KB) ---- */

#define FB0      0x00100000u /* the standard frame */
#define FB1      0x00280000u /* a second frame: starts, tiles, flips */
#define ICON_IMG 0x003dc000u
#define CUR_IMG  0x003e0000u /* cursor images 16 KB apart */
#define LOW_SAVE 0x00050000u /* bytes of low video memory (the VGA planes) start-wrap writes and puts back */

/* ---- the test frames (the host checker computes the same) ---- */

static const u32 fmt_bits[9] = { 0, 4, 8, 16, 16, 24, 32, 16, 16 };

static u32
pat_b(u32 x, u32 y)
{
    return ((x >> 8) * 64 + (y >> 8) * 16 + 0x25) & 255;
}

/* The stored value of surface pixel (x, y) in CRTC_PIX_WIDTH format fmt: every pixel of a 1024 x 1024 surface
   differs from its neighbours, so a shift by a pixel or a line shows. */
static u32
pat(u32 fmt, u32 x, u32 y)
{
    switch (fmt) {
        case 1:
            return (x + 3 * y) & 15;
        case 2:
            return (x + 7 * y) & 255;
        case 3:
            return ((x ^ y) & 1) << 15 | (x & 31) << 10 | (y & 31) << 5 | (((x >> 5) + 2 * (y >> 5)) & 31);
        case 4:
            return (x & 31) << 11 | (y & 63) << 5 | (((x >> 5) + 3 * (y >> 6)) & 31);
        case 5:
            return (x & 255) << 16 | (y & 255) << 8 | pat_b(x, y);
        case 6:
            return ((x * y) & 255) << 24 | (x & 255) << 16 | (y & 255) << 8 | pat_b(x, y);
        case 7:
            return 0xf000 | (x & 15) << 8 | (y & 15) << 4 | (((x >> 4) + (y >> 4)) & 15);
        default:
            return ((x * y) & 255) << 8 | ((x + 7 * y) & 255);
    }
}

/* Palette entry i for the indexed formats: 00RRGGBBh. */
static u32
pal_rgb(u32 i)
{
    return i << 16 | ((i * 3 + 64) & 255) << 8 | (255 - i);
}

/* w x h pixels of pat in format fmt at video memory off, pitch_px pixels a row. Rows go out a dword at a time. */
static void
draw(rr *r, u32 off, u32 fmt, u32 w, u32 h, u32 pitch_px)
{
    static u8 row[8192 + 8];
    u32       bits = fmt_bits[fmt], pitch = pitch_px * bits / 8, n = (w * bits / 8 + 3) & ~3u;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            u32 v = pat(fmt, x, y);
            if (bits == 4) {
                if (x & 1)
                    row[x >> 1] |= (u8) (v << 4);
                else
                    row[x >> 1] = (u8) v;
            } else
                for (u32 b = 0; b < bits / 8; b++)
                    row[x * (bits / 8) + b] = (u8) (v >> (8 * b));
        }
        for (u32 i = 0; i < n; i += 4)
            vwr32(r, off + y * pitch + i,
                  row[i] | (u32) row[i + 1] << 8 | (u32) row[i + 2] << 16 | (u32) row[i + 3] << 24);
    }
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
    u32 low[LOW_SAVE / 4];
    u8  misc;
} saved;

/* Busy for ms of guest time. */
static void
hold(u32 ms)
{
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < ms)
        ;
}

static int wait_vga_retraces(u32 n, u32 ms);

static u32 dba;       /* DISPLAY_BASE_ADDR the block uses: MC_FB_START, so offsets are video memory offsets */
static u32 post_ref;  /* PPLL_REF_DIV as POST left it */
static u32 frame_key; /* what FB0 holds: fmt | width << 8, 0 for not the standard frame */

static void
save_state(rr *r)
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
    frame_key  = 0;
    rr_logf("disp: saved CRTC_GEN_CNTL %08x CRTC_EXT_CNTL %08x DAC_CNTL %08x PPLL_REF_DIV %x DIV_0..3 %x %x %x %x "
            "VCLK_ECP_CNTL %x MISC %x",
            saved.mmio[0], saved.mmio[1], saved.mmio[2], saved.pll[1], saved.pll[2], saved.pll[3], saved.pll[4],
            saved.pll[5], saved.pll[6], saved.misc);
    wait_vga_retraces(3, 300);
    plat_shot("vga-saved"); /* the console as the block found it; vga-restored is compared with it */
}

/* ---- waits ---- */

static int
in_ext(rr *r)
{
    return !!(rd(r, CRTC_GEN_CNTL) & EXT_DISP_EN);
}

/* n changes of CRTC_CRNT_FRAME, at most ms milliseconds; 1 if they came. */
static int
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

/* n starts of the VGA core's vertical retrace (input status 1, port 3DAh bit 3), at most ms milliseconds. */
static int
wait_vga_retraces(u32 n, u32 ms)
{
    u32 t0  = plat_ms();
    int was = !!(plat_inb(0x3da) & 8);
    while (n) {
        int now = !!(plat_inb(0x3da) & 8);
        if (now && !was)
            n--;
        was = now;
        if (plat_ms() - t0 > ms)
            return 0;
    }
    return 1;
}

/* Three frames so the screen shows what is set, then the screenshot. */
static void
shot(rr *r, const char *what)
{
    if (in_ext(r))
        wait_frames(r, 3, 300);
    else
        wait_vga_retraces(3, 300);
    rr_note(r, "shot %s", what);
    plat_shot(what);
}

/* Waits for a raster event in GEN_INT_STATUS after clearing it; 1 if it came within ms. */
static int
wait_event(rr *r, u32 bit, u32 ms)
{
    wr(r, GEN_INT_STATUS, bit);
    u32 t0 = plat_ms();
    while (!(rd(r, GEN_INT_STATUS) & bit))
        if (plat_ms() - t0 > ms)
            return 0;
    return 1;
}

static u32
crnt_vline(rr *r)
{
    return (rd(r, CRTC_VLINE_CRNT_VLINE) >> 16) & 0xfff;
}

/* Waits until the raster is on line l, or at most 4 lines on (at most 100 ms). */
static void
wait_line(rr *r, u32 l)
{
    u32 t0 = plat_ms(), v;
    while (((v = crnt_vline(r)) < l || v > l + 4) && plat_ms() - t0 < 100)
        ;
}

/* The CRTC's frame rate over n frames in mHz, from the guest clock; 0 if the frame counter stops. */
static u32
frame_mhz(rr *r, u32 n)
{
    if (!wait_frames(r, 1, 300))
        return 0;
    u32 t0 = plat_ms();
    if (!wait_frames(r, n, n * 100 + 500))
        return 0;
    u32 dt = plat_ms() - t0;
    return dt ? n * 1000000u / dt : 0;
}

/* The VGA core's frame rate over n retraces in mHz. */
static u32
vga_mhz(u32 n)
{
    if (!wait_vga_retraces(1, 300))
        return 0;
    u32 t0 = plat_ms();
    if (!wait_vga_retraces(n, n * 100 + 500))
        return 0;
    u32 dt = plat_ms() - t0;
    return dt ? n * 1000000u / dt : 0;
}

/* A rate against its reference within tol per mille: logged in decimal, one RESULT. */
static int
check_rate(rr *r, const char *what, u32 want, u32 got, u32 tol)
{
    u32 d = want > got ? want - got : got - want;
    rr_note(r, "%s: want %u mHz, got %u mHz (tolerance %u per mille)", what, want, got, tol);
    return rr_check(r, what, 1, d * 1000u <= want * tol);
}

/* ---- the pixel clock (M6 RRG pp. 2-34 to 2-45; Linux radeon_set_pll) ---- */

static const u32 post_div[8] = { 1, 2, 4, 8, 3, 16, 6, 12 };

static u32
pix_hz(u32 ref, u32 fb, u32 code)
{
    u32 q = 27000000u / ref, rem = 27000000u % ref;
    return (q * fb + rem * fb / ref) / post_div[code & 7];
}

/* Frame rate in mHz of a raster of ht x vt at pixel clock hz. */
static u32
raster_mhz(u32 hz, u32 ht, u32 vt)
{
    return hz / ht * 1000u / vt;
}

static int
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

static void
div_sel(rr *r, u32 sel)
{
    wr8(r, CLOCK_CNTL_INDEX + 1, (u8) ((rd8(r, CLOCK_CNTL_INDEX + 1) & ~3u) | sel));
}

/* PPLL_DIV_3 = fb, post code; REF_DIV ref; the pixel clock on the PPLL. Linux radeon_set_pll's order. */
static void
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

/* ---- modes ---- */

typedef struct timing {
    u32 w, h, ht, hss, hse, vt, vss, vse; /* pixels and lines */
    u32 khz;                              /* pixel clock */
} timing;

/* VESA 640x480 at 60 Hz and 800x600 at 60 Hz (the display chapter's worked example for the first) */
static const timing T640 = { 640, 480, 800, 656, 752, 525, 490, 492, 25175 };
static const timing T800 = { 800, 600, 1056, 840, 968, 628, 601, 605, 40000 };

/* The PPLL for khz with REF_DIV ref: the largest legacy post divider that keeps the VCO at 350 MHz or less. */
static void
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
static u32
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
static void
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

static void
load_palette(rr *r, int indexed)
{
    wr8(r, PALETTE_INDEX, 0);
    for (u32 i = 0; i < 256; i++)
        wr(r, PALETTE_DATA, indexed ? pal_rgb(i) : i * 0x010101u);
}

/* The standard 640x480 screen of format fmt from FB0, drawn if FB0 holds something else. */
static void
std_screen(rr *r, u32 fmt)
{
    mode_set(r, &T640, fmt, FB0, 640, 0);
    if (frame_key != (fmt | 640u << 8)) {
        draw(r, FB0, fmt, 640, 480, 640);
        frame_key = fmt | 640u << 8;
    }
    load_palette(r, fmt == 1 || fmt == 2 || fmt == 8);
    wait_frames(r, 2, 200);
}

static u32
mode_mhz(const timing *t)
{
    return raster_mhz(pix_hz(cur_ref, cur_fb, cur_code), t->ht, t->vt);
}

/* ---- VGA ports ---- */

static u8
vga_rd(u16 port, u8 index)
{
    plat_outb(port, index);
    return plat_inb((u16) (port + 1));
}

static void
vga_wr(u16 port, u8 index, u8 v)
{
    plat_outb(port, index);
    plat_outb((u16) (port + 1), v);
}

static u16
crtc_port(void)
{
    return (plat_inb(0x3cc) & 1) ? 0x3d4 : 0x3b4;
}

/* ==== cases in VGA mode ==== */

static void
crtc_regs(rr *r)
{
    if (!rr_case(r, "rreg-disp-crtc-regs", "M6 RRG pp. 2-209 to 2-213: CRTC_GEN_CNTL and CRTC_EXT_CNTL fields"))
        return;
    u32 gen = rd(r, CRTC_GEN_CNTL), ext = rd(r, CRTC_EXT_CNTL);
    rr_info(r, "CRTC_GEN_CNTL as POST left it", gen);
    rr_info(r, "CRTC_EXT_CNTL as POST left it", ext);
    rr_note(r, "the reset values (04000000h, 0) are not visible after POST");
    wr(r, CRTC_GEN_CNTL, 0xffffffff);
    u32 g1 = rd(r, CRTC_GEN_CNTL);
    wr(r, CRTC_GEN_CNTL, 0);
    u32 g0 = rd(r, CRTC_GEN_CNTL);
    wr(r, CRTC_GEN_CNTL, gen);
    wr(r, CRTC_EXT_CNTL, 0xffffffff);
    u32 e1 = rd(r, CRTC_EXT_CNTL);
    wr(r, CRTC_EXT_CNTL, ext);
    rr_check(r, "CRTC_GEN_CNTL all ones reads the guide's fields", 0x07778f13, g1);
    rr_check(r, "CRTC_GEN_CNTL zero reads zero", 0, g0);
    rr_check(r, "CRTC_EXT_CNTL all ones reads the guide's fields", 0x7f0ebf7f, e1);
    rr_check(r, "CRTC_GEN_CNTL restored", gen, rd(r, CRTC_GEN_CNTL));
}

static void
vga_crtc(rr *r)
{
    if (!rr_case(r, "rreg-disp-vga-crtc", "VGA MISC port swap, CR11 write protect; M6 RRG p. 2-171 CRTC8_IDX [5:0]"))
        return;
    u8  misc = plat_inb(0x3cc);
    u16 cb = (misc & 1) ? 0x3d4 : 0x3b4, ob = (misc & 1) ? 0x3b4 : 0x3d4;
    rr_info(r, "MISC as POST left it", misc);
    u8 c0e = vga_rd(cb, 0x0e), c0f = vga_rd(cb, 0x0f);
    plat_outb(0x3c2, misc ^ 1);
    u8 s0e = vga_rd(ob, 0x0e), s0f = vga_rd(ob, 0x0f);
    plat_outb(cb, 0x0e);
    u8 gone = plat_inb((u16) (cb + 1));
    plat_outb(0x3c2, misc);
    rr_check(r, "MISC bit 0 flipped: CR0E at the other port", c0e, s0e);
    rr_check(r, "MISC bit 0 flipped: CR0F at the other port", c0f, s0f);
    rr_check(r, "MISC bit 0 flipped: the old data port reads FFh", 0xff, gone);
    rr_check(r, "MISC restored", misc, plat_inb(0x3cc));

    u8 c11 = vga_rd(cb, 0x11), c00 = vga_rd(cb, 0x00), c07 = vga_rd(cb, 0x07);
    vga_wr(cb, 0x11, c11 | 0x80);
    vga_wr(cb, 0x00, c00 ^ 0x01);
    u8 p00 = vga_rd(cb, 0x00);
    vga_wr(cb, 0x07, c07 ^ 0x11);
    u8 p07 = vga_rd(cb, 0x07);
    vga_wr(cb, 0x07, c07);
    vga_wr(cb, 0x11, c11 & 0x7f);
    vga_wr(cb, 0x00, c00 ^ 0x01);
    u8 u00 = vga_rd(cb, 0x00);
    vga_wr(cb, 0x00, c00);
    vga_wr(cb, 0x07, c07);
    vga_wr(cb, 0x11, c11);
    rr_check(r, "CR11 bit 7 set: CR00 keeps its value", c00, p00);
    rr_check(r, "CR11 bit 7 set: CR07 takes bit 4 only", c07 ^ 0x10, p07);
    rr_check(r, "CR11 bit 7 clear: CR00 takes the write", c00 ^ 0x01, u00);
    rr_check(r, "CR00 restored", c00, vga_rd(cb, 0x00));

    plat_outb(cb, 0xff);
    u8 idx = plat_inb(cb);
    rr_check(r, "CRTC index written FFh reads 3Fh (VCRTC_IDX [5:0])", 0x3f, idx);
    u8 c3f = vga_rd(cb, 0x3f);
    vga_wr(cb, 0x3f, 0x5a);
    rr_info(r, "CR3F after a write of 5Ah", vga_rd(cb, 0x3f));
    vga_wr(cb, 0x3f, c3f);
    plat_outb(cb, 0x0e);
}

static void
ext_cntl_vga(rr *r)
{
    if (!rr_case(r, "rreg-disp-ext-cntl-vga", "M6 RRG pp. 2-212, 2-213, 2-171: CRTC_EXT_CNTL VGA fields, VCRTC_IDX"))
        return;
    u32 ext = rd(r, CRTC_EXT_CNTL);
    u16 cb  = crtc_port();
    wr(r, CRTC_EXT_CNTL, ext | 0x000e007f);
    u32 got = rd(r, CRTC_EXT_CNTL);
    wr(r, CRTC_EXT_CNTL, ext & ~0x000e007fu);
    u32 clr = rd(r, CRTC_EXT_CNTL);
    wr(r, CRTC_EXT_CNTL, ext);
    rr_check_mask(r, "VGA fields [6:0], 17, 18, 19 set", 0x000e007f, 0x000e007f, got);
    rr_check_mask(r, "VGA fields [6:0], 17, 18, 19 clear", 0x000e007f, 0, clr);
    plat_outb(cb, 0x15);
    rr_check_mask(r, "VCRTC_IDX_MASTER [29:24] mirrors the CRTC index (15h)", 0x3f000000, 0x15000000,
                  rd(r, CRTC_EXT_CNTL));
    wr(r, CRTC_EXT_CNTL, (ext & ~0x7f000000u) | 0x0e000000);
    rr_check(r, "the CRTC index reads VCRTC_IDX_MASTER (0Eh)", 0x0e, plat_inb(cb));
    wr(r, CRTC_EXT_CNTL, ext);
    rr_note(r, "the fields' effects on VGA modes (blink rate, 132 columns, paging) are not observed here");
}

static void
dac_cntl(rr *r)
{
    if (!rr_case(r, "rreg-disp-dac-cntl", "M6 RRG pp. 2-151 to 2-153: DAC_CNTL fields, RANGE_CNTL and BLANKING kept"))
        return;
    u32 d = rd(r, DAC_CNTL);
    rr_info(r, "DAC_CNTL as POST left it", d);
    wr(r, DAC_CNTL, 0xffffffff);
    u32 one = rd(r, DAC_CNTL);
    wr(r, DAC_CNTL, 0x00000005);
    u32 low = rd(r, DAC_CNTL);
    wr(r, DAC_CNTL, d);
    /* writable: [3:0], 8, 9, 13, 14, 15, [22:17], [31:24]; read only: [7:4] comparators, 16 CRT_SENSE. The guide
       (M6) lists bit 23 DAC_LUT_READ_SEL and no bit 10; Linux radeon_reg.h names bit 10 DAC_TVO_EN. */
    rr_check_mask(r, "DAC_CNTL all ones reads the fields both sources list", ~0x008104f0u, 0xff7ee30f, one);
    rr_info(r, "DAC_CNTL bits 10 (Linux DAC_TVO_EN) and 23 (guide DAC_LUT_READ_SEL) after all ones", one & 0x00800400);
    rr_check_mask(r, "DAC_RANGE_CNTL 1 and DAC_BLANKING kept", 0x7, 0x5, low);
    rr_check(r, "DAC_CNTL restored", d, rd(r, DAC_CNTL));
    rr_note(r, "the range and the blanking pedestal are analogue levels; not observed here");
}

static void
dac_cntl2(rr *r)
{
    if (!rr_case(r, "rreg-disp-dac-cntl2", "M6 RRG p. 2-157: DAC_CNTL2 fields"))
        return;
    u32 d = rd(r, DAC_CNTL2);
    rr_info(r, "DAC_CNTL2 as POST left it (reset 80h)", d);
    wr(r, DAC_CNTL2, 0xffffffff);
    u32 one = rd(r, DAC_CNTL2);
    wr(r, DAC_CNTL2, 0);
    u32 zero = rd(r, DAC_CNTL2);
    wr(r, DAC_CNTL2, d);
    rr_check_mask(r, "DAC_CNTL2 all ones reads the guide's writable fields", ~0x00010f00u, 0x007e40a3, one);
    rr_check_mask(r, "DAC_CNTL2 zero reads zero", ~0x00010f00u, 0, zero);
}

static void
ppll_regs(rr *r)
{
    if (!rr_case(r, "rreg-disp-ppll-regs", "M6 RRG pp. 2-34 to 2-44: PPLL_CNTL, PPLL_REF_DIV, PPLL_DIV_n fields"))
        return;
    static const char *names[4] = { "PPLL_DIV_0", "PPLL_DIV_1", "PPLL_DIV_2", "PPLL_DIV_3" };
    u32                cntl = rr_pll_rd(r, PPLL_CNTL), ref = rr_pll_rd(r, PPLL_REF_DIV);
    rr_info(r, "PPLL_CNTL as POST left it", cntl);
    rr_info(r, "PPLL_REF_DIV as POST left it", ref);
    for (u32 i = 0; i < 4; i++)
        rr_info(r, names[i], rr_pll_rd(r, PPLL_DIV_0 + i));
    rr_note(r, "the reset values (6403h, 3Fh, 1BBh, 1F2h, 1BBh, 1BBh) are not visible after POST");
    /* the divider set the VGA mode does not use: MISC [3:2] selects one of 0..3 */
    u32 unused = ((plat_inb(0x3cc) >> 2) & 3) == 3 ? 2 : 3;
    u32 dsave  = rr_pll_rd(r, PPLL_DIV_0 + unused);
    rr_pll_wr(r, PPLL_CNTL, cntl & ~(PPLL_ATOMIC_EN | PPLL_VGA_ATOMIC));
    rr_pll_wr(r, PPLL_DIV_0 + unused, 0xffff7fff);
    rr_check(r, "the unused PPLL_DIV_n all ones (bar bit 15) reads [18:16] and [10:0]", 0x000707ff,
             rr_pll_rd(r, PPLL_DIV_0 + unused));
    rr_pll_wr(r, PPLL_DIV_0 + unused, dsave & ~PPLL_UPDATE);
    rr_pll_wr(r, PPLL_CNTL, 0xfffffff4);
    u32 c1 = rr_pll_rd(r, PPLL_CNTL);
    rr_pll_wr(r, PPLL_CNTL, cntl & ~(PPLL_ATOMIC_EN | PPLL_VGA_ATOMIC));
    rr_check(r, "PPLL_CNTL all ones (bar RESET, SLEEP) reads [18:4] and TST_EN", 0x0007fff4, c1);
    rr_pll_wr(r, PPLL_REF_DIV, (ref & ~0x3ffu & ~PPLL_UPDATE) | 0x3fe | 0x00030000);
    u32 r1 = rr_pll_rd(r, PPLL_REF_DIV);
    rr_pll_wr(r, PPLL_REF_DIV, ref & ~PPLL_UPDATE);
    rr_pll_wr(r, PPLL_CNTL, cntl);
    rr_check(r, "PPLL_REF_DIV 3FEh with REF_DIV_SRC 3 reads back", 0x000303fe, r1);
    rr_check(r, "PPLL_REF_DIV restored", ref & 0x303ff, rr_pll_rd(r, PPLL_REF_DIV) & 0x303ff);
}

static void
palette_index(rr *r)
{
    if (!rr_case(r, "rreg-disp-palette-index", "M6 RRG p. 2-303: PALETTE_INDEX W_INDEX, R_INDEX; data moves them on"))
        return;
    wr(r, DAC_CNTL, rd(r, DAC_CNTL) | DAC_8BIT_EN);
    wr8(r, PALETTE_INDEX, 10);
    wr(r, PALETTE_DATA, 0x00112233);
    wr(r, PALETTE_DATA, 0x00445566);
    wr(r, PALETTE_DATA, 0x00778899);
    wr8(r, PALETTE_INDEX + 2, 10);
    u32 a = rd(r, PALETTE_DATA), b = rd(r, PALETTE_DATA), c = rd(r, PALETTE_DATA);
    rr_check_mask(r, "entry 10 after a byte write of W_INDEX and three data writes", 0xffffff, 0x112233, a);
    rr_check_mask(r, "entry 11 (the write index moved on)", 0xffffff, 0x445566, b);
    rr_check_mask(r, "entry 12, read with R_INDEX moving on", 0xffffff, 0x778899, c);
    /* The guide (p. 2-303): a dword write of both indices leaves the write index in force, and there is only one
       internal index, so setting either moves both. */
    wr(r, PALETTE_INDEX, 12u << 16 | 10);
    rr_check_mask(r, "read after a dword write of R 12, W 10: entry 10 (the write index wins)", 0xffffff, 0x112233,
                  rd(r, PALETTE_DATA));
    wr8(r, PALETTE_INDEX + 2, 11);
    wr(r, PALETTE_DATA, 0x00abcdef);
    wr8(r, PALETTE_INDEX + 2, 11);
    rr_check_mask(r, "R_INDEX 11 then a data write: the write lands in entry 11 (one index)", 0xffffff, 0xabcdef,
                  rd(r, PALETTE_DATA));
}

static void
palette_6bit(rr *r)
{
    if (!rr_case(r, "rreg-disp-palette-6bit", "M6 RRG p. 2-152 DAC_8BIT_EN: 6-bit writes shift left by 2, reads right"))
        return;
    u32 d = rd(r, DAC_CNTL);
    wr(r, DAC_CNTL, d & ~DAC_8BIT_EN);
    wr8(r, PALETTE_INDEX, 20);
    wr(r, PALETTE_DATA, 0x003f2010);
    wr8(r, PALETTE_INDEX + 2, 20);
    u32 six = rd(r, PALETTE_DATA);
    wr(r, DAC_CNTL, d | DAC_8BIT_EN);
    wr8(r, PALETTE_INDEX + 2, 20);
    u32 eight = rd(r, PALETTE_DATA);
    wr(r, DAC_CNTL, d);
    rr_check_mask(r, "6-bit write 3F2010h reads back 3F2010h", 0xffffff, 0x3f2010, six);
    rr_check_mask(r, "the same entry with DAC_8BIT_EN reads FC8040h", 0xffffff, 0xfc8040, eight);
    /* the VGA DAC ports reach the same RAM: a 6-bit write at 3C9h lands shifted left by 2 */
    wr(r, DAC_CNTL, d & ~DAC_8BIT_EN);
    plat_outb(0x3c8, 21);
    plat_outb(0x3c9, 0x2a);
    plat_outb(0x3c9, 0x15);
    plat_outb(0x3c9, 0x3f);
    wr8(r, PALETTE_INDEX + 2, 21);
    six = rd(r, PALETTE_DATA);
    wr(r, DAC_CNTL, d | DAC_8BIT_EN);
    wr8(r, PALETTE_INDEX + 2, 21);
    eight = rd(r, PALETTE_DATA);
    wr(r, DAC_CNTL, d);
    rr_check_mask(r, "6-bit 2A153Fh at 3C9h: PALETTE_DATA reads 2A153Fh", 0xffffff, 0x2a153f, six);
    rr_check_mask(r, "... with DAC_8BIT_EN A854FCh", 0xffffff, 0xa854fc, eight);
}

static void
palette30(rr *r)
{
    if (!rr_case(r, "rreg-disp-palette30", "M6 RRG p. 2-303: PALETTE_30_DATA 10 bits a channel"))
        return;
    u32 d = rd(r, DAC_CNTL);
    wr(r, DAC_CNTL, d | DAC_8BIT_EN);
    u32 v = 0x3ffu << 20 | 0x201u << 10 | 0x0ab;
    wr8(r, PALETTE_INDEX, 30);
    wr(r, PALETTE_30_DATA, v);
    wr8(r, PALETTE_INDEX + 2, 30);
    u32 got30 = rd(r, PALETTE_30_DATA);
    wr8(r, PALETTE_INDEX + 2, 30);
    u32 got8 = rd(r, PALETTE_DATA);
    wr(r, DAC_CNTL, d);
    rr_check_mask(r, "PALETTE_30_DATA reads its 10-bit channels back", 0x3fffffff, v, got30);
    rr_check_mask(r, "PALETTE_DATA reads the top 8 bits (FF802Ah)", 0xffffff, 0xff802a, got8);
    /* an entry the VGA ports wrote in 6 bits: 10 bits with the two low bits of each 8-bit channel 0 */
    wr(r, DAC_CNTL, d & ~DAC_8BIT_EN);
    plat_outb(0x3c8, 31);
    plat_outb(0x3c9, 0x2a);
    plat_outb(0x3c9, 0x15);
    plat_outb(0x3c9, 0x3f);
    wr8(r, PALETTE_INDEX + 2, 31);
    u32 vga30 = rd(r, PALETTE_30_DATA);
    wr(r, DAC_CNTL, d);
    rr_check_mask(r, "6-bit 2A153Fh at 3C9h: PALETTE_30_DATA reads 2A0h, 150h, 3F0h", 0x3fffffff,
                  0x2a0u << 20 | 0x150u << 10 | 0x3f0, vga30);
}

/* ---- DDC (Linux radeon_i2c.c: A cleared, EN toggled; Y read) ---- */

static u32 ddc_pad;

static void
ddc_pins(rr *r, int scl, int sda)
{
    wr(r, ddc_pad, (scl ? 0 : 0x00020000u) | (sda ? 0 : 0x00010000u));
    for (int i = 0; i < 4; i++) /* a few microseconds on a board */
        (void) rd(r, ddc_pad);
}

static int
ddc_sda(rr *r)
{
    return !!(rd(r, ddc_pad) & 0x100);
}

static void
ddc_start(rr *r)
{
    ddc_pins(r, 1, 1);
    ddc_pins(r, 1, 0);
    ddc_pins(r, 0, 0);
}

static void
ddc_stop(rr *r)
{
    ddc_pins(r, 0, 0);
    ddc_pins(r, 1, 0);
    ddc_pins(r, 1, 1);
}

static int
ddc_out(rr *r, u8 b)
{
    for (int i = 7; i >= 0; i--) {
        ddc_pins(r, 0, (b >> i) & 1);
        ddc_pins(r, 1, (b >> i) & 1);
    }
    ddc_pins(r, 0, 1);
    ddc_pins(r, 1, 1);
    int ack = !ddc_sda(r);
    ddc_pins(r, 0, 1);
    return ack;
}

static u8
ddc_in(rr *r, int ack)
{
    u8 b = 0;
    for (int i = 0; i < 8; i++) {
        ddc_pins(r, 1, 1);
        b = (u8) (b << 1 | ddc_sda(r));
        ddc_pins(r, 0, 1);
    }
    ddc_pins(r, 0, !ack);
    ddc_pins(r, 1, !ack);
    ddc_pins(r, 0, 1);
    return b;
}

static void
ddc_pads(rr *r)
{
    if (!rr_case(r, "rreg-disp-ddc-pads", "M6 RRG pp. 2-224 to 2-226 GPIO_*_DDC; Linux radeon_reg.h GPIO_MASK_0/1"))
        return;
    static const u32 pads[4] = { GPIO_VGA_DDC, GPIO_DVI_DDC, GPIO_MONID, GPIO_CRT2_DDC };
    for (u32 i = 0; i < 4; i++) {
        u32 p = pads[i], s = rd(r, p);
        wr(r, p, 0);
        u32 released = rd(r, p);
        wr(r, p, 0x00030000);
        u32 low = rd(r, p);
        wr(r, p, 0xfc8cfcfc | 0x00030003); /* not MASK [25:24], not the DVI pad's arbitration [22:20] */
        u32 one = rd(r, p);
        wr(r, p, 0x03000000);
        u32 mask = rd(r, p);
        wr(r, p, s);
        rr_note(r, "pad %x: released %x, driven low %x, all ones %x", p, released, low, one);
        rr_check_mask(r, "released lines read high (Y_0, Y_1)", 0x300, 0x300, released);
        rr_check_mask(r, "EN_0, EN_1 with A clear pull both lines low", 0x300, 0, low);
        rr_check_mask(r, "all ones reads A, EN and the high lines", ~0x03700000u, 0x00030303, one);
        rr_check_mask(r, "MASK_0, MASK_1 (bits 24, 25) kept", 0x03000000, 0x03000000, mask);
    }
}

/* EDID (VESA E-EDID): header 00 FF FF FF FF FF FF 00, 128 bytes summing to 0. */
static int
edid_read(rr *r, u32 pad, u8 *e)
{
    ddc_pad = pad;
    ddc_start(r);
    int ok = ddc_out(r, 0xa0) && ddc_out(r, 0x00);
    if (ok) {
        ddc_start(r);
        ok = ddc_out(r, 0xa1);
    }
    if (ok)
        for (int i = 0; i < 128; i++)
            e[i] = ddc_in(r, i < 127);
    ddc_stop(r);
    wr(r, pad, 0);
    return ok;
}

static void
ddc_edid(rr *r)
{
    if (!rr_case(r, "rreg-disp-ddc-edid", "Linux radeon_combios.c connector table; VESA E-EDID; XP in-box trace"))
        return;
    static const u32 pads[4] = { GPIO_VGA_DDC, GPIO_DVI_DDC, GPIO_MONID, GPIO_CRT2_DDC };
    u8               e[128];
    u32              s[4];
    for (u32 i = 0; i < 4; i++)
        s[i] = rd(r, pads[i]);
    int ack = edid_read(r, GPIO_VGA_DDC, e);
    rr_check(r, "GPIO_VGA_DDC: EEPROM 50h acknowledges", 1, ack);
    if (ack) {
        u32             hdr = 0, sum = 0;
        static const u8 want[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
        for (u32 i = 0; i < 8; i++)
            hdr += e[i] != want[i];
        for (u32 i = 0; i < 128; i++)
            sum += e[i];
        rr_check(r, "EDID header bytes wrong", 0, hdr);
        rr_check(r, "EDID checksum (sum of 128 bytes mod 256)", 0, sum & 255);
        rr_info(r, "EDID manufacturer and product (bytes 8 to 11)",
                (u32) e[8] << 24 | (u32) e[9] << 16 | (u32) e[10] << 8 | e[11]);
        rr_info(r, "EDID version (bytes 18, 19)", (u32) e[18] << 8 | e[19]);
    }
    for (u32 i = 1; i < 4; i++) {
        ddc_pad = pads[i];
        ddc_start(r);
        int a = ddc_out(r, 0xa0);
        ddc_stop(r);
        rr_note(r, "pad %x: address A0h %s", pads[i], a ? "acknowledged" : "not acknowledged");
        rr_check(r, "the other pads: no EEPROM at 50h", 0, a);
    }
    for (u32 i = 0; i < 4; i++)
        wr(r, pads[i], s[i]);
}

/* One transfer on the multimedia I2C master as Linux r100_hw_i2c_xfer does it; I2C_CNTL_0 when GO falls. */
static u32
i2c_xfer(rr *r, u8 addr, int receive, u32 count)
{
    wr(r, I2C_CNTL_0, I2C_DONE | I2C_NACK | I2C_HALT | I2C_SOFT_RST);
    wr(r, I2C_DATA, (u32) addr << 1 | (receive ? 1 : 0));
    if (!receive)
        wr(r, I2C_DATA, 0);
    wr(r, I2C_CNTL_1, (receive ? count : 1) | 1u << 8 | I2C_EN | 48u << 24);
    wr(r, I2C_CNTL_0, 0x1a19u << 16 | I2C_DRIVE_EN | I2C_START | I2C_STOP | I2C_GO | (receive ? I2C_RECEIVE : 0));
    u32 t0 = plat_ms(), c;
    while ((c = rd(r, I2C_CNTL_0)) & I2C_GO)
        if (plat_ms() - t0 > 50)
            break;
    return c;
}

static void
i2c_master(rr *r)
{
    if (!rr_case(r, "rreg-disp-i2c-master", "M6 RRG pp. 2-287, 2-288; Linux radeon_i2c.c, r100d.h I2C_INT; 7189 trace"))
        return;
    u32 c1 = rd(r, I2C_CNTL_1);
    wr(r, I2C_CNTL_1, 0xffffffff);
    rr_check(r, "I2C_CNTL_1 all ones reads its fields", 0xff03070f, rd(r, I2C_CNTL_1));
    wr(r, I2C_CNTL_1, 0);
    wr(r, I2C_CNTL_0, 0xffff0fc0 & ~I2C_ABORT);
    rr_check_mask(r, "I2C_CNTL_0 prescale and line controls kept", 0xffff07c0, 0xffff07c0, rd(r, I2C_CNTL_0));
    wr(r, I2C_CNTL_0, 0);
    /* the 7189 miniVDD's stop: enable, clear the status with a soft reset, ABORT | GO, GO falls */
    wr8(r, I2C_CNTL_1 + 2, 0x03);
    wr8(r, I2C_CNTL_1 + 2, 0x02);
    wr8(r, I2C_CNTL_0, 0xa7);
    rr_check_mask(r, "SOFT_RST clears DONE, NACK, HALT", 0x07, 0, rd8(r, I2C_CNTL_0));
    wr8(r, I2C_CNTL_0, 0xa0);
    wr8(r, I2C_CNTL_0 + 1, 0x18);
    u32 t0 = plat_ms();
    while ((rd8(r, I2C_CNTL_0 + 1) & 0x10) && plat_ms() - t0 < 50)
        ;
    rr_check_mask(r, "ABORT | GO: GO falls", 0x10, 0, rd8(r, I2C_CNTL_0 + 1));
    /* GO with I2C_EN clear does nothing */
    wr(r, I2C_CNTL_1, 0);
    wr(r, I2C_CNTL_0, I2C_DONE | I2C_NACK | I2C_HALT | I2C_SOFT_RST);
    wr(r, I2C_CNTL_0, I2C_GO | I2C_START | I2C_STOP);
    u32 idle = rd(r, I2C_CNTL_0);
    rr_info(r, "GO with I2C_EN clear: I2C_CNTL_0", idle);
    /* a write to 50h: nothing on these boards' bus answers */
    wr(r, GEN_INT_STATUS, INT_I2C);
    u32 c = i2c_xfer(r, 0x50, 0, 1);
    rr_check_mask(r, "write to 50h: GO falls, NACK set, DONE clear", I2C_GO | I2C_NACK | I2C_DONE, I2C_NACK, c);
    rr_info(r, "GEN_INT_STATUS I2C_INT (bit 17) after the NACKed transfer", rd(r, GEN_INT_STATUS) & INT_I2C);
    rr_note(r, "Linux r100d.h names I2C_INT; no source says whether a transfer that ends in NACK raises it");
    wr(r, GEN_INT_STATUS, INT_I2C);
    u32 acked = 0;
    for (u32 a = 0x08; a < 0x78; a++)
        if (!(i2c_xfer(r, (u8) a, 1, 1) & (I2C_NACK | I2C_HALT)))
            acked++;
    rr_info(r, "addresses 08h-77h that acknowledge a read", acked);
    wr(r, I2C_CNTL_0, I2C_DONE | I2C_NACK | I2C_HALT | I2C_SOFT_RST);
    wr(r, I2C_CNTL_0, 0);
    wr(r, I2C_CNTL_1, c1);
    wr(r, GEN_INT_STATUS, INT_I2C);
}

static void
load_detect(rr *r)
{
    if (!rr_case(r, "rreg-disp-load-detect", "Linux radeon_legacy_primary_dac_detect; M6 RRG pp. 2-151, 2-155"))
        return;
    u32 vclk = rr_pll_rd(r, VCLK_ECP_CNTL), ext = rd(r, CRTC_EXT_CNTL), dext = rd(r, DAC_EXT_CNTL),
        d = rd(r, DAC_CNTL), macro = rd(r, DAC_MACRO_CNTL);
    u32 level = r->tcl ? 0x180 : 0x1ac;
    rr_pll_wr(r, VCLK_ECP_CNTL, vclk & ~0xc0u);
    wr(r, CRTC_EXT_CNTL, ext | CRT_ON);
    wr(r, DAC_EXT_CNTL, 0x30 | 0xc0 | level << 8);
    wr(r, DAC_CNTL, (d & ~(DAC_PDWN | 0x3u)) | 2 | DAC_CMP_EN);
    wr(r, DAC_MACRO_CNTL, macro & ~0x00070000u); /* DAC_PDWN_R, _G, _B clear */
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < 2)
        ;
    u32 all = rd(r, DAC_CNTL);
    wr(r, DAC_EXT_CNTL, 0x30 | 0x00 | level << 8);
    t0 = plat_ms();
    while (plat_ms() - t0 < 2)
        ;
    u32 red = rd(r, DAC_CNTL);
    wr(r, DAC_EXT_CNTL, 0);
    wr(r, DAC_CNTL, (d & ~DAC_PDWN) | DAC_CRT_DET_ON);
    t0 = plat_ms();
    while (plat_ms() - t0 < 2)
        ;
    u32 sense = rd(r, DAC_CNTL);
    wr(r, DAC_CNTL, d);
    wr(r, DAC_MACRO_CNTL, macro);
    wr(r, DAC_EXT_CNTL, dext);
    wr(r, CRTC_EXT_CNTL, ext);
    rr_pll_wr(r, VCLK_ECP_CNTL, vclk);
    rr_check_mask(r, "all three channels forced: CMP_OUT_R/G/B and CMP_OUTPUT (monitor present)", 0xf0, 0xf0, all);
    rr_check_mask(r, "red forced (G, B at 0): CMP_OUT_R only", 0xf0, 0x10, red);
    rr_check_mask(r, "CRT_DETECTION_ON: CRT_SENSE reads connected", DAC_CRT_SENSE, DAC_CRT_SENSE, sense);
}

static void
grph_buffer(rr *r)
{
    if (!rr_case(r, "rreg-disp-grph-buffer", "M6 RRG p. 2-163 GRPH_BUFFER_CNTL defaults; Linux r100_bandwidth_update"))
        return;
    u32 g = rd(r, GRPH_BUFFER_CNTL);
    rr_check(r, "GRPH_BUFFER_CNTL as POST left it: the guide's defaults (no BIOS write traced)", 0x20205c5c, g);
    wr(r, GRPH_BUFFER_CNTL, 0xf07f7c7f); /* START_REQ and STOP_REQ [1:0] stay 0 */
    rr_check(r, "every field set reads back", 0xf07f7c7c, rd(r, GRPH_BUFFER_CNTL));
    wr(r, GRPH_BUFFER_CNTL, g);
    rr_note(r, "underflow is not observable from the host");
}

static void
overscan(rr *r)
{
    if (!rr_case(r, "rreg-disp-overscan", "M6 RRG pp. 2-259, 2-260: OVR_CLR, OVR_WID_LEFT_RIGHT, OVR_WID_TOP_BOTTOM"))
        return;
    static const u32 regs[3]  = { OVR_CLR, OVR_WID_LEFT_RIGHT, OVR_WID_TOP_BOTTOM };
    static const u32 masks[3] = { 0x00ffffff, 0x007f007f, 0x03ff03ff };
    for (u32 i = 0; i < 3; i++) {
        u32 s = rd(r, regs[i]);
        wr(r, regs[i], 0xffffffff);
        u32 one = rd(r, regs[i]);
        wr(r, regs[i], s);
        rr_check(r, i == 0 ? "OVR_CLR all ones" : i == 1 ? "OVR_WID_LEFT_RIGHT all ones"
                                                         : "OVR_WID_TOP_BOTTOM all ones",
                 masks[i], one);
    }
    rr_note(r, "the border is outside the active area, which the runner's screenshots leave out");
}

/* ==== extended modes ==== */

static void
ext_disp_en(rr *r)
{
    if (!rr_case(r, "rreg-disp-ext-disp-en", "M6 RRG p. 2-210 CRTC_EXT_DISP_EN; Linux radeon_set_crtc_timing"))
        return;
    std_screen(r, 2);
    rr_check(r, "CRTC_GEN_CNTL after the mode set", EXT_DISP_EN | CRTC_EN | 2u << 8, rd(r, CRTC_GEN_CNTL));
    shot(r, "ext-on");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~EXT_DISP_EN);
    shot(r, "ext-off");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | EXT_DISP_EN);
    shot(r, "ext-back");
    rr_note(r, "ext-on, ext-back: 640x480 8 bpp frame; ext-off: the VGA core's text mode (rregshots/disp.py)");
}

static void
timing_case(rr *r)
{
    if (!rr_case(r, "rreg-disp-timing", "M6 RRG pp. 2-200, 2-201: timing fields; DDX legacy_crtc.c formulas"))
        return;
    static const u32 regs[4]  = { CRTC_H_TOTAL_DISP, CRTC_H_SYNC_STRT_WID, CRTC_V_TOTAL_DISP, CRTC_V_SYNC_STRT_WID };
    static const u32 masks[4] = { 0x01ff03ff, 0x17bf1fff, 0x0fff0fff, 0x009f0fff };
    u32              got[4];
    std_screen(r, 2);
    for (u32 i = 0; i < 4; i++) {
        u32 s = rd(r, regs[i]);
        wr(r, regs[i], 0xffffffff);
        got[i] = rd(r, regs[i]);
        wr(r, regs[i], s);
    }
    rr_check(r, "CRTC_H_TOTAL_DISP all ones", masks[0], got[0]);
    rr_check(r, "CRTC_H_SYNC_STRT_WID all ones", masks[1], got[1]);
    rr_check(r, "CRTC_V_TOTAL_DISP all ones", masks[2], got[2]);
    rr_check(r, "CRTC_V_SYNC_STRT_WID all ones", masks[3], got[3]);
    rr_check(r, "640x480 CRTC_H_TOTAL_DISP (chapter's worked example)", 0x004f0063, rd(r, CRTC_H_TOTAL_DISP));
    rr_check(r, "640x480 CRTC_V_TOTAL_DISP", 0x01df020c, rd(r, CRTC_V_TOTAL_DISP));
    check_rate(r, "640x480: frame rate = pixel clock / (800 x 525)", mode_mhz(&T640), frame_mhz(r, 60), 5);
    mode_set(r, &T800, 2, FB0, 800, 0);
    draw(r, FB0, 2, 800, 600, 800);
    frame_key = 0;
    check_rate(r, "800x600: frame rate = pixel clock / (1056 x 628)", mode_mhz(&T800), frame_mhz(r, 60), 5);
    shot(r, "timing-800");
}

static void
sync_start(rr *r)
{
    if (!rr_case(r, "rreg-disp-sync-start", "M6 RRG p. 2-200 (exact start) against Linux, DDX (start - 1)"))
        return;
    std_screen(r, 2);
    wait_line(r, 100);
    int seen = wait_event(r, INT_VSYNC, 100);
    u32 l    = crnt_vline(r);
    rr_check(r, "VSYNC_STAT came", 1, seen);
    rr_note(r, "CRTC_V_SYNC_STRT holds 489 (the DDX's 490 - 1); VSYNC_STAT seen on line %u", l);
    rr_info(r, "line at which VSYNC_STAT was seen (489: guide exact, 490: start + 1)", l);
    u32 s = rd(r, CRTC_H_SYNC_STRT_WID);
    wr(r, CRTC_H_SYNC_STRT_WID, (s & ~0x17800007u) | 0x07000005 | 0x10000000);
    u32 skew = rd(r, CRTC_H_SYNC_STRT_WID);
    wr(r, CRTC_H_SYNC_STRT_WID, s);
    rr_check_mask(r, "H sync pixel start, skew and skew mode kept", 0x17800007, 0x17000005, skew);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | 0x10);
    rr_check_mask(r, "CRTC_C_SYNC_EN kept", 0x10, 0x10, rd(r, CRTC_GEN_CNTL));
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~0x10u);
    rr_note(r, "sync polarity, skew and composite sync act on the connector only");
}

static void
ppll_freq(rr *r)
{
    if (!rr_case(r, "rreg-disp-ppll-freq", "M6 RRG pp. 2-35, 2-42: f = 27 MHz x FB / REF / post; Linux post table"))
        return;
    static const u32 vco_mhz[8] = { 150, 160, 200, 160, 300, 320, 302, 302 }; /* per post code, in range */
    std_screen(r, 2);
    u32 ref = cur_ref;
    for (u32 code = 0; code < 8; code++) {
        u32 fb = (vco_mhz[code] * ref + 13) / 27;
        ppll_set(r, ref, fb, code);
        u32  want = raster_mhz(pix_hz(ref, fb, code), 800, 525);
        char what[96];
        rr_sprintf(what, sizeof(what), "post code %u (/%u), FB %u, REF %u", code, post_div[code], fb, ref);
        check_rate(r, what, want, frame_mhz(r, want / 2000 + 10), 5);
    }
    ppll_set(r, cur_ref, cur_fb, cur_code);
}

static void
ppll_sel(rr *r)
{
    if (!rr_case(r, "rreg-disp-ppll-sel", "M6 RRG p. 2-42: PPLL_DIV_SEL in extended modes, MISC [3:2] in VGA"))
        return;
    std_screen(r, 2);
    u32 d2 = rr_pll_rd(r, PPLL_DIV_0 + 2), d1 = rr_pll_rd(r, PPLL_DIV_0 + 1), ref = cur_ref;
    u32 fb2 = (302 * ref + 13) / 27; /* 302 MHz / 6: twice the mode's clock */
    rr_pll_wr(r, PPLL_DIV_0 + 2, fb2 | 6u << 16);
    div_sel(r, 2);
    check_rate(r, "PPLL_DIV_SEL 2 (post /6)", raster_mhz(pix_hz(ref, fb2, 6), 800, 525), frame_mhz(r, 60), 5);
    div_sel(r, 3);
    check_rate(r, "PPLL_DIV_SEL 3 again", mode_mhz(&T640), frame_mhz(r, 60), 5);
    /* VGA: MISC [3:2] picks the set, whatever PPLL_DIV_SEL holds */
    u8  misc = plat_inb(0x3cc);
    u16 cb   = crtc_port();
    u8  sr1 = vga_rd(0x3c4, 1), c00 = vga_rd(cb, 0), c06 = vga_rd(cb, 6), c07 = vga_rd(cb, 7);
    u32 ht  = (c00 + 5u) * ((sr1 & 1) ? 8 : 9);
    u32 vt  = c06 + ((c07 & 1u) << 8) + ((c07 & 0x20u) << 4) + 2;
    u32 fb1 = (160 * ref + 13) / 27; /* 160 MHz / 6 */
    rr_pll_wr(r, PPLL_DIV_0 + 1, fb1 | 6u << 16);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~EXT_DISP_EN);
    plat_outb(0x3c2, (u8) ((misc & ~0x0cu) | 0x08)); /* clock select 2 */
    rr_note(r, "VGA raster %u x %u (CR00 %x, SR01 %x, CR06 %x, CR07 %x)", ht, vt, c00, sr1, c06, c07);
    check_rate(r, "VGA with MISC clock select 2 (PPLL_DIV_2, /6)", raster_mhz(pix_hz(ref, fb2, 6), ht, vt), vga_mhz(30),
               10);
    plat_outb(0x3c2, (u8) ((misc & ~0x0cu) | 0x04)); /* clock select 1 */
    check_rate(r, "VGA with MISC clock select 1 (PPLL_DIV_1, /6)", raster_mhz(pix_hz(ref, fb1, 6), ht, vt), vga_mhz(30),
               10);
    plat_outb(0x3c2, misc);
    rr_pll_wr(r, PPLL_DIV_0 + 1, d1 & ~PPLL_UPDATE);
    rr_pll_wr(r, PPLL_DIV_0 + 2, d2 & ~PPLL_UPDATE);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | EXT_DISP_EN);
}

static void
ppll_atomic(rr *r)
{
    if (!rr_case(r, "rreg-disp-ppll-atomic", "M6 RRG pp. 2-34, 2-35: atomic update, bit 15, ATOMIC_UPDATE_SYNC"))
        return;
    std_screen(r, 2);
    u32 c = rr_pll_rd(r, PPLL_CNTL), ref = cur_ref, base = mode_mhz(&T640);
    u32 fb2 = (302 * ref + 13) / 27;
    rr_pll_wr(r, PPLL_CNTL, c | PPLL_ATOMIC_EN);
    rr_pll_wr(r, PPLL_DIV_3, fb2 | 6u << 16); /* pending: twice the clock */
    check_rate(r, "written with ATOMIC_UPDATE_EN, not asked for: the old clock", base, frame_mhz(r, 30), 5);
    rr_pll_wr(r, PPLL_REF_DIV, (rr_pll_rd(r, PPLL_REF_DIV) & 0x303ff) | PPLL_UPDATE);
    u32 t0 = plat_ms();
    while ((rr_pll_rd(r, PPLL_REF_DIV) & PPLL_UPDATE) && plat_ms() - t0 < 50)
        ;
    rr_check_mask(r, "bit 15 falls once the update is done", PPLL_UPDATE, 0, rr_pll_rd(r, PPLL_REF_DIV));
    check_rate(r, "after the update: the new clock", raster_mhz(pix_hz(ref, fb2, 6), 800, 525), frame_mhz(r, 60), 5);
    /* With ATOMIC_UPDATE_SYNC the request waits for vertical sync. */
    rr_pll_wr(r, PPLL_CNTL, c | PPLL_ATOMIC_EN | PPLL_ATOMIC_SYN);
    rr_pll_wr(r, PPLL_DIV_3, cur_fb | cur_code << 16);
    wait_line(r, 100);
    wr(r, GEN_INT_STATUS, INT_VSYNC);
    rr_pll_wr(r, PPLL_DIV_3, cur_fb | cur_code << 16 | PPLL_UPDATE);
    u32 pend = rr_pll_rd(r, PPLL_REF_DIV);
    t0       = plat_ms();
    while ((rr_pll_rd(r, PPLL_REF_DIV) & PPLL_UPDATE) && plat_ms() - t0 < 100)
        ;
    u32 vs2 = rd(r, GEN_INT_STATUS) & INT_VSYNC;
    rr_check_mask(r, "SYNC: bit 15 reads 1 before vertical sync", PPLL_UPDATE, PPLL_UPDATE, pend);
    rr_check(r, "SYNC: vertical sync has passed when bit 15 falls", INT_VSYNC, vs2);
    check_rate(r, "after the synchronous update: the mode's clock", base, frame_mhz(r, 60), 5);
    rr_pll_wr(r, PPLL_CNTL, c);
}

static void
vclk_src(rr *r)
{
    if (!rr_case(r, "rreg-disp-vclk-src", "M6 RRG p. 2-62 VCLK_SRC_SEL: 0 CPUCLK, 1 PSCANCLK, 2 BYTE_CLK, 3 PPLL"))
        return;
    std_screen(r, 2);
    u32 v = rr_pll_rd(r, VCLK_ECP_CNTL);
    for (u32 s = 0; s < 3; s++) {
        rr_pll_wr(r, VCLK_ECP_CNTL, (v & ~3u) | s);
        u32  m = frame_mhz(r, 30);
        char what[80];
        rr_sprintf(what, sizeof(what), "VCLK_SRC_SEL %u: frame rate in mHz (pixel clock %u kHz)", s,
                   m / 1000 * 420 + (m % 1000) * 420 / 1000);
        rr_info(r, what, m);
    }
    rr_pll_wr(r, VCLK_ECP_CNTL, (v & ~3u) | 3);
    check_rate(r, "VCLK_SRC_SEL 3: the PPLL's clock", mode_mhz(&T640), frame_mhz(r, 60), 5);
    rr_note(r, "the guide names the sources but not their rates on these boards");
}

static void
htotal_cntl(rr *r)
{
    if (!rr_case(r, "rreg-disp-htotal-cntl", "M6 RRG p. 2-45 HTOTAL_CNTL HTOT_PIX_SLIP: pixels added to each line"))
        return;
    std_screen(r, 2);
    rr_pll_wr(r, HTOTAL_CNTL, 15);
    rr_check_mask(r, "HTOT_PIX_SLIP reads 15", 0xf, 15, rr_pll_rd(r, HTOTAL_CNTL));
    check_rate(r, "HTOT_PIX_SLIP 15: lines of 815 pixels", raster_mhz(pix_hz(cur_ref, cur_fb, cur_code), 815, 525),
               frame_mhz(r, 120), 4);
    rr_pll_wr(r, HTOTAL_CNTL, 0);
    check_rate(r, "HTOT_PIX_SLIP 0 again", mode_mhz(&T640), frame_mhz(r, 120), 4);
}

static void
status(rr *r)
{
    if (!rr_case(r, "rreg-disp-status", "M6 RRG p. 2-223 CRTC_STATUS: VBLANK_CUR, VBLANK_SAVE (W1C), VLINE_SYNC, FRAME"))
        return;
    std_screen(r, 2);
    wait_line(r, 100);
    wr(r, CRTC_STATUS, 2);
    u32 mid = rd(r, CRTC_STATUS);
    u32 t0 = plat_ms(), seen = 0;
    while (!((seen = rd(r, CRTC_STATUS)) & 1) && plat_ms() - t0 < 50)
        ;
    u32 l = crnt_vline(r);
    rr_check_mask(r, "line 100: VBLANK_CUR 0, VBLANK_SAVE 0 after the clear", 3, 0, mid);
    rr_check_mask(r, "vertical blank: VBLANK_CUR and VBLANK_SAVE 1", 3, 3, seen);
    rr_note(r, "VBLANK_CUR seen on line %u (V_DISP 479)", l);
    rr_check(r, "VBLANK_CUR rises at the end of the display (line 480 to 482)", 1, l >= 480 && l <= 482);
    wait_line(r, 100);
    rr_check_mask(r, "VBLANK_SAVE holds after the blank", 2, 2, rd(r, CRTC_STATUS));
    wr(r, CRTC_STATUS, 2);
    rr_check_mask(r, "VBLANK_SAVE written 1 clears", 2, 0, rd(r, CRTC_STATUS));
    u32 agree = 0, flips = 0, frames = 0;
    u32 last = rd(r, CRTC_STATUS) & 8, f = rd(r, CRTC_CRNT_FRAME);
    for (u32 i = 0; i < 200; i++) {
        u32 s = rd(r, CRTC_STATUS), v = crnt_vline(r);
        agree += ((s >> 2) & 1) == (v & 1);
    }
    t0 = plat_ms();
    while (frames < 6 && plat_ms() - t0 < 300) {
        u32 s = rd(r, CRTC_STATUS) & 8, g = rd(r, CRTC_CRNT_FRAME);
        if (s != last) {
            flips++;
            last = s;
        }
        if (g != f) {
            frames++;
            f = g;
        }
    }
    rr_note(r, "VLINE_SYNC agreed with CRNT_VLINE bit 0 in %u of 200 reads; FRAME flipped %u times in %u frames",
            agree, flips, frames);
    rr_check(r, "VLINE_SYNC is the line's parity (180 or more of 200 reads)", 1, agree >= 180);
    rr_check(r, "CRTC_FRAME flips once a frame", 1, flips + 1 >= frames && flips <= frames + 1 && frames >= 6);
}

static void
vline(rr *r)
{
    if (!rr_case(r, "rreg-disp-vline", "M6 RRG pp. 2-86, 2-202: CRTC_VLINE raises CRTC_VLINE_STAT; CRNT_VLINE"))
        return;
    std_screen(r, 2);
    u32 s = rd(r, CRTC_VLINE_CRNT_VLINE);
    wr(r, CRTC_VLINE_CRNT_VLINE, 0xffffffff);
    rr_check_mask(r, "CRTC_VLINE [11:0] all ones", 0xfff, 0xfff, rd(r, CRTC_VLINE_CRNT_VLINE));
    u32 maxl = 0;
    for (u32 i = 0; i < 20000; i++) {
        u32 l = crnt_vline(r);
        maxl  = l > maxl ? l : maxl;
    }
    rr_note(r, "highest CRNT_VLINE seen %u", maxl);
    rr_check(r, "CRNT_VLINE stays below the vertical total (525)", 1, maxl < 525 && maxl >= 500);
    wr(r, CRTC_VLINE_CRNT_VLINE, 200);
    wait_line(r, 100);
    int seen = wait_event(r, INT_VLINE, 100);
    u32 l    = crnt_vline(r);
    rr_check(r, "CRTC_VLINE 200: CRTC_VLINE_STAT latches", 1, seen);
    rr_note(r, "CRTC_VLINE_STAT seen on line %u", l);
    rr_check(r, "... on line 200 (to 202)", 1, l >= 200 && l <= 202);
    wr(r, CRTC_VLINE_CRNT_VLINE, s & 0xfff);
    wr(r, GEN_INT_STATUS, INT_VLINE);
}

static void
frame_count(rr *r)
{
    if (!rr_case(r, "rreg-disp-frame-count", "M6 RRG p. 2-202 CRTC_CRNT_FRAME; DDX radeon_driver.c crystal measure"))
        return;
    std_screen(r, 2);
    u32 f = rd(r, CRTC_CRNT_FRAME);
    rr_info(r, "CRTC_CRNT_FRAME", f);
    rr_check_mask(r, "CRTC_CRNT_FRAME has 21 bits", 0xffe00000, 0, f);
    check_rate(r, "frames counted against the guest clock", mode_mhz(&T640), frame_mhz(r, 120), 4);
    wr(r, CRTC_CRNT_FRAME, 0);
    u32 g = rd(r, CRTC_CRNT_FRAME);
    rr_check(r, "read only: a write of 0 leaves the count (within 2 frames)", 1, ((g - f) & 0x1fffff) < 200 && g);
}

static void
gui_trig_vline(rr *r)
{
    if (!rr_case(r, "rreg-disp-gui-trig-vline", "M6 RRG p. 2-202 CRTC_GUI_TRIG_VLINE: START, END, INV, bit 31"))
        return;
    std_screen(r, 2);
    u32 s = rd(r, CRTC_GUI_TRIG_VLINE);
    wr(r, CRTC_GUI_TRIG_VLINE, 0x7fffffff);
    rr_check_mask(r, "all ones (bar 31) reads START, INV, END, STALL", 0x7fffffff, 0x4fff8fff,
                  rd(r, CRTC_GUI_TRIG_VLINE));
    wr(r, CRTC_GUI_TRIG_VLINE, 0x0fff0000);
    rr_check_mask(r, "window 0 to FFFh: bit 31 set", 0x80000000, 0x80000000, rd(r, CRTC_GUI_TRIG_VLINE));
    wr(r, CRTC_GUI_TRIG_VLINE, 0x0fff8000);
    rr_check_mask(r, "the same window with INV: bit 31 clear", 0x80000000, 0, rd(r, CRTC_GUI_TRIG_VLINE));
    /* two frames of reads a window setting, kept where the line did not move between them */
    u32 agree[2] = { 0, 0 }, n[2] = { 0, 0 }, inside[2] = { 0, 0 };
    for (u32 inv = 0; inv < 2; inv++) {
        wr(r, CRTC_GUI_TRIG_VLINE, 200u << 16 | 100 | inv << 15);
        u32 t0 = plat_ms();
        while (plat_ms() - t0 < 40) {
            u32 l = crnt_vline(r), v = rd(r, CRTC_GUI_TRIG_VLINE) >> 31, l2 = crnt_vline(r);
            if (l != l2)
                continue;
            u32 in = l >= 100 && l <= 200;
            n[inv]++;
            inside[inv] += in;
            agree[inv] += v == (in ^ inv);
        }
    }
    rr_note(r, "window 100 to 200: bit 31 agreed in %u of %u reads (%u inside), with INV %u of %u (%u inside)", agree[0],
            n[0], inside[0], agree[1], n[1], inside[1]);
    rr_check(r, "reads inside and outside the window", 1, inside[0] && inside[0] < n[0] && inside[1] && inside[1] < n[1]);
    rr_check(r, "bit 31 = START <= line <= END (97% of reads)", 1, agree[0] * 100 >= n[0] * 97);
    rr_check(r, "bit 31 with INV = outside (97% of reads)", 1, agree[1] * 100 >= n[1] * 97);
    wr(r, CRTC_GUI_TRIG_VLINE, s & 0x4fff8fff);
}

static void
irq_events(rr *r)
{
    if (!rr_case(r, "rreg-disp-irq-events", "M6 RRG p. 2-86 GEN_INT_STATUS CRTC_VBLANK_STAT, CRTC_VSYNC_STAT"))
        return;
    std_screen(r, 2);
    wait_line(r, 100);
    wr(r, GEN_INT_STATUS, INT_VBLANK | INT_VSYNC);
    rr_check_mask(r, "line 100: both clear after W1C", INT_VBLANK | INT_VSYNC, 0, rd(r, GEN_INT_STATUS));
    u32 t0 = plat_ms(), st;
    while (!((st = rd(r, GEN_INT_STATUS)) & INT_VBLANK) && plat_ms() - t0 < 50)
        ;
    u32 l = crnt_vline(r);
    rr_check_mask(r, "vertical blank: VBLANK_STAT before VSYNC_STAT", INT_VBLANK | INT_VSYNC, INT_VBLANK, st);
    rr_note(r, "VBLANK_STAT seen on line %u", l);
    u32 f = rd(r, CRTC_CRNT_FRAME);
    while (!((st = rd(r, GEN_INT_STATUS)) & INT_VSYNC) && plat_ms() - t0 < 50)
        ;
    u32 g = rd(r, CRTC_CRNT_FRAME);
    rr_check_mask(r, "VSYNC_STAT follows", INT_VSYNC, INT_VSYNC, st);
    rr_info(r, "frames counted from vertical blank to vertical sync (where it counts is open)", (g - f) & 0x1fffff);
    wr(r, GEN_INT_STATUS, INT_VBLANK | INT_VSYNC);
    rr_check_mask(r, "W1C clears both", INT_VBLANK | INT_VSYNC, 0, rd(r, GEN_INT_STATUS));
}

/* CRTC_OFFSET of video memory offset off */
static u32
offset_of(rr *r, u32 off)
{
    return r->fb_mc - dba + off;
}

/* Polls GUI_TRIG_OFFSET until it falls (ms at most); the line it fell on, or FFFFFFFFh. */
static u32
wait_take(rr *r, u32 ms)
{
    u32 t0 = plat_ms();
    while (rd(r, CRTC_OFFSET) & GUI_TRIG_OFFSET)
        if (plat_ms() - t0 > ms)
            return 0xffffffffu;
    return crnt_vline(r);
}

static void
offset_take(rr *r)
{
    if (!rr_case(r, "rreg-disp-offset-take", "M6 RRG pp. 2-204, 2-205: offset taken at vertical sync, GUI_TRIG_OFFSET"))
        return;
    std_screen(r, 2);
    u32 oc = rd(r, CRTC_OFFSET_CNTL);
    rr_info(r, "CRTC_OFFSET_CNTL after the mode set (reset 10000000h)", oc);
    wr(r, CRTC_OFFSET_CNTL, 0x7fffffff);
    u32 one = rd(r, CRTC_OFFSET_CNTL);
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT);
    rr_check_mask(r, "CRTC_OFFSET_CNTL all ones (bar the lock) reads its fields", ~(GUI_TRIG_OFFSET | STEREO_SYNC),
                  0x301fc0ff, one);
    wait_line(r, 100);
    wr(r, GEN_INT_STATUS, INT_VSYNC);
    wr(r, CRTC_OFFSET, offset_of(r, FB0 + 8 * 640));
    u32 o  = rd(r, CRTC_OFFSET);
    u32 l  = wait_take(r, 100);
    u32 vs = rd(r, GEN_INT_STATUS) & INT_VSYNC;
    rr_check(r, "after the write: the offset with GUI_TRIG_OFFSET", GUI_TRIG_OFFSET | offset_of(r, FB0 + 8 * 640), o);
    rr_note(r, "GUI_TRIG_OFFSET fell on line %u", l);
    rr_check(r, "GUI_TRIG_OFFSET falls at the next vertical sync", INT_VSYNC, vs);
    rr_check(r, "... within the frame", 1, l != 0xffffffffu);
    wr(r, CRTC_OFFSET, offset_of(r, FB0));
    wait_take(r, 100);
}

static void
offset_lock(rr *r)
{
    if (!rr_case(r, "rreg-disp-offset-lock", "M6 RRG pp. 2-203 to 2-206: CRTC_OFFSET_LOCK and its two mirrors"))
        return;
    std_screen(r, 2);
    wr(r, CRTC_OFFSET, offset_of(r, FB0) | OFFSET_LOCK);
    rr_check_mask(r, "lock set in CRTC_OFFSET: CRTC_OFFSET_RIGHT bit 31", OFFSET_LOCK, OFFSET_LOCK,
                  rd(r, CRTC_OFFSET_RIGHT));
    rr_check_mask(r, "... and CRTC_OFFSET_CNTL bit 31", OFFSET_LOCK, OFFSET_LOCK, rd(r, CRTC_OFFSET_CNTL));
    wr(r, CRTC_OFFSET, offset_of(r, FB0 + 16 * 640) | OFFSET_LOCK);
    wait_frames(r, 3, 200);
    rr_check_mask(r, "locked: three frames on, GUI_TRIG_OFFSET still 1", GUI_TRIG_OFFSET, GUI_TRIG_OFFSET,
                  rd(r, CRTC_OFFSET));
    wr(r, CRTC_OFFSET, offset_of(r, FB0 + 16 * 640));
    rr_check_mask(r, "a write with bit 31 clear unlocks (CRTC_OFFSET_CNTL bit 31 0)", OFFSET_LOCK, 0,
                  rd(r, CRTC_OFFSET_CNTL));
    rr_check(r, "unlocked: taken within a frame", 1, wait_take(r, 100) != 0xffffffffu);
    /* Catalyst 6.2: lock in CRTC_OFFSET_CNTL, then the offset */
    wr(r, CRTC_OFFSET_CNTL, OFFSET_LOCK | GUI_TRIG_LEFT);
    rr_check_mask(r, "lock set in CRTC_OFFSET_CNTL: CRTC_OFFSET bit 31", OFFSET_LOCK, OFFSET_LOCK, rd(r, CRTC_OFFSET));
    wr(r, CRTC_OFFSET, offset_of(r, FB0));
    rr_check(r, "then the offset written: taken within a frame", 1, wait_take(r, 100) != 0xffffffffu);
}

static void
flip_cntl(rr *r)
{
    if (!rr_case(r, "rreg-disp-flip-cntl", "M6 RRG p. 2-205 CRTC_OFFSET_FLIP_CNTL: taken at any horizontal blank"))
        return;
    std_screen(r, 2);
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT | FLIP_CNTL);
    wait_line(r, 100);
    wr(r, GEN_INT_STATUS, INT_VSYNC);
    wr(r, CRTC_OFFSET, offset_of(r, FB0 + 8 * 640));
    u32 first = rd(r, CRTC_OFFSET) & GUI_TRIG_OFFSET;
    u32 l     = wait_take(r, 100);
    u32 vs    = rd(r, GEN_INT_STATUS) & INT_VSYNC;
    rr_info(r, "GUI_TRIG_OFFSET on the first read after the write", first >> 30);
    rr_note(r, "written on line 100, taken by line %u", l);
    rr_check(r, "taken before vertical sync", 0, vs);
    rr_check(r, "... within two lines", 1, l <= 102);
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT);
    wr(r, CRTC_OFFSET, offset_of(r, FB0));
    wait_take(r, 100);
}

static void
vstat_mode(rr *r)
{
    if (!rr_case(r, "rreg-disp-vstat-mode", "M6 RRG p. 2-210 CRTC_VSTAT_MODE: offset loads at vtotal (0x) or VSYNC (1x)"))
        return;
    std_screen(r, 2);
    u32 lines[2];
    for (u32 m = 0; m < 2; m++) {
        wr(r, CRTC_GEN_CNTL, (rd(r, CRTC_GEN_CNTL) & ~VSTAT_MODE) | (m ? 0x00040000u : 0));
        wait_line(r, 100);
        wr(r, CRTC_OFFSET, offset_of(r, m ? FB0 : FB0 + 8 * 640));
        lines[m] = wait_take(r, 100);
    }
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~VSTAT_MODE);
    rr_note(r, "taken on line %u with VSTAT_MODE 0, %u with 2 (V_SYNC_STRT 489, V_TOTAL 524)", lines[0], lines[1]);
    rr_check(r, "VSTAT_MODE 0: the last line of the retrace (522 to 524, or 0 to 1)", 1,
             (lines[0] >= 522 && lines[0] <= 524) || lines[0] <= 1);
    rr_check(r, "VSTAT_MODE 2: the leading edge of VSYNC (489 to 492)", 1, lines[1] >= 489 && lines[1] <= 492);
}

static void
vga_adr_en(rr *r)
{
    if (!rr_case(r, "rreg-disp-vga-adr-en", "M6 RRG p. 2-151 DAC_VGA_ADR_EN: VGA DAC ports in extended modes"))
        return;
    std_screen(r, 2);
    u32 d = rd(r, DAC_CNTL);
    wr8(r, PALETTE_INDEX, 7);
    wr(r, PALETTE_DATA, 0x00102030);
    wr(r, DAC_CNTL, d & ~DAC_VGA_ADR_EN);
    plat_outb(0x3c8, 7);
    plat_outb(0x3c9, 0x3c);
    plat_outb(0x3c9, 0x2c);
    plat_outb(0x3c9, 0x1c);
    wr8(r, PALETTE_INDEX + 2, 7);
    u32 off = rd(r, PALETTE_DATA) & 0xffffff;
    wr(r, DAC_CNTL, d | DAC_VGA_ADR_EN);
    plat_outb(0x3c8, 7);
    plat_outb(0x3c9, 0x3c);
    plat_outb(0x3c9, 0x2c);
    plat_outb(0x3c9, 0x1c);
    wr8(r, PALETTE_INDEX + 2, 7);
    u32 on = rd(r, PALETTE_DATA) & 0xffffff;
    wr(r, DAC_CNTL, d);
    load_palette(r, 1);
    rr_check(r, "DAC_VGA_ADR_EN clear: a 3C8h/3C9h write leaves entry 7", 0x102030, off);
    rr_check(r, "DAC_VGA_ADR_EN set: the write reaches entry 7 (8-bit DAC)", 0x3c2c1c, on);
}

static void
dac_mask(rr *r)
{
    if (!rr_case(r, "rreg-disp-dac-mask", "M6 RRG p. 2-153 DAC_MASK: mirror of the VGA pel mask, no effect in extended"))
        return;
    std_screen(r, 2);
    u32 d = rd(r, DAC_CNTL);
    plat_outb(0x3c6, 0x5a);
    rr_check_mask(r, "pel mask 5Ah at 3C6h: DAC_CNTL [31:24]", DAC_MASK_ALL, 0x5a000000, rd(r, DAC_CNTL));
    wr(r, DAC_CNTL, (d & 0x00ffffff) | 0x3c000000);
    rr_check(r, "DAC_CNTL [31:24] 3Ch: 3C6h reads it", 0x3c, plat_inb(0x3c6));
    wr(r, DAC_CNTL, (d & 0x00ffffff) | 0x0f000000);
    shot(r, "dacmask");
    wr(r, DAC_CNTL, d);
    rr_note(r, "dacmask: pel mask 0Fh, the 8 bpp frame must show unmasked");
}

static void
vga_pan(rr *r)
{
    if (!rr_case(r, "rreg-disp-vga-pan", "M6 RRG p. 2-209: VGA start address and panning act in VGA modes only"))
        return;
    std_screen(r, 2);
    u16 cb  = crtc_port();
    u8  c0c = vga_rd(cb, 0x0c), c0d = vga_rd(cb, 0x0d);
    (void) plat_inb(0x3da);
    plat_outb(0x3c0, 0x33);
    u8 ar13 = plat_inb(0x3c1);
    vga_wr(cb, 0x0c, 0x01);
    vga_wr(cb, 0x0d, 0x40);
    (void) plat_inb(0x3da);
    plat_outb(0x3c0, 0x33);
    plat_outb(0x3c0, 0x04);
    shot(r, "vgapan-ext");
    vga_wr(cb, 0x0c, c0c);
    vga_wr(cb, 0x0d, c0d);
    (void) plat_inb(0x3da);
    plat_outb(0x3c0, 0x33);
    plat_outb(0x3c0, ar13);
    /* In VGA mode (the VGA address counter too, as POST left it) the start address moves the text a row */
    u32 ext = rd(r, CRTC_EXT_CNTL);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~EXT_DISP_EN);
    wr(r, CRTC_EXT_CNTL, ext & ~XCRT_CNT_EN);
    u32 d = rd(r, DAC_CNTL);
    wr(r, DAC_CNTL, saved.mmio[2]);
    shot(r, "vgapan-vga-a");
    u32 start = (u32) c0c << 8 | c0d;
    vga_wr(cb, 0x0c, (u8) ((start + 80) >> 8));
    vga_wr(cb, 0x0d, (u8) (start + 80));
    shot(r, "vgapan-vga-b");
    vga_wr(cb, 0x0c, c0c);
    vga_wr(cb, 0x0d, c0d);
    wr(r, DAC_CNTL, d);
    wr(r, CRTC_EXT_CNTL, ext);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | EXT_DISP_EN);
    rr_note(r, "vgapan-ext: CR0C/CR0D 0140h and AR13 4 must not move the frame; vgapan-vga-b is vgapan-vga-a a text "
               "row up");
}

static void
format(rr *r)
{
    if (!rr_case(r, "rreg-disp-format", "M6 RRG p. 2-209 CRTC_PIX_WIDTH 1 to 8; p. 2-151 DAC_4BPP_PIX_ORDER"))
        return;
    static const char *names[9] = { "", "fmt-1-o0", "fmt-2", "fmt-3", "fmt-4", "fmt-5", "fmt-6", "fmt-7", "fmt-8" };
    for (u32 fmt = 1; fmt <= 8; fmt++) {
        std_screen(r, fmt);
        rr_check_mask(r, "CRTC_PIX_WIDTH", 0xf00, fmt << 8, rd(r, CRTC_GEN_CNTL));
        shot(r, names[fmt]);
        if (fmt == 1) {
            wr(r, DAC_CNTL, rd(r, DAC_CNTL) | DAC_4BPP_ORDER);
            shot(r, "fmt-1-o1");
            wr(r, DAC_CNTL, rd(r, DAC_CNTL) & ~DAC_4BPP_ORDER);
        }
    }
    rr_note(r, "fmt-n: the 640x480 pattern at CRTC_PIX_WIDTH n, DAC_EXPAND_MODE 0 (rregshots/disp.py)");
}

static void
pitch(rr *r)
{
    if (!rr_case(r, "rreg-disp-pitch", "M6 RRG p. 2-207 CRTC_PITCH: units of 8 pixels, CRTC_PITCH_RIGHT [26:16]"))
        return;
    mode_set(r, &T640, 2, FB1, 1024, 0);
    draw(r, FB1, 2, 1024, 480, 1024);
    load_palette(r, 1);
    rr_check(r, "CRTC_PITCH 128 a side", 0x00800080, rd(r, CRTC_PITCH));
    shot(r, "pitch-1024");
    u32 p = rd(r, CRTC_PITCH);
    wr(r, CRTC_PITCH, 0xffffffff);
    rr_check(r, "CRTC_PITCH all ones", 0x07ff07ff, rd(r, CRTC_PITCH));
    wr(r, CRTC_PITCH, p);
}

static void
expand(rr *r)
{
    if (!rr_case(r, "rreg-disp-expand", "M6 RRG pp. 2-152, 2-209 DAC_EXPAND_MODE: dynamic expansion of 4, 5, 6 bits"))
        return;
    static const u32   fmts[3]  = { 3, 4, 7 };
    static const char *names[3] = { "expand-3", "expand-4", "expand-7" };
    for (u32 i = 0; i < 3; i++) {
        std_screen(r, fmts[i]);
        wr(r, DAC_CNTL, rd(r, DAC_CNTL) | DAC_EXPAND_MODE);
        shot(r, names[i]);
        wr(r, DAC_CNTL, rd(r, DAC_CNTL) & ~DAC_EXPAND_MODE);
    }
}

static void
start(rr *r)
{
    if (!rr_case(r, "rreg-disp-start", "M6 RRG pp. 2-142, 2-204: DISPLAY_BASE_ADDR + CRTC_OFFSET; Linux"))
        return;
    /* a start inside a wider surface: (8, 4) of 1024 pixels a row */
    mode_set(r, &T640, 2, FB1 + 4 * 1024 + 8, 1024, 0);
    draw(r, FB1, 2, 1024, 490, 1024);
    load_palette(r, 1);
    shot(r, "start-xy");
    rr_check(r, "DISPLAY_BASE_ADDR [31:22]", dba, rd(r, DISPLAY_BASE_ADDR));
    /* the start 16 rows before the end of video memory: the frame wraps to video memory 0 */
    u32 top = r->vram_size - 16 * 640;
    for (u32 i = 0; i < LOW_SAVE / 4; i++)
        saved.low[i] = vrd32(r, 4 * i);
    for (u32 y = 0; y < 480; y++) {
        u32 at = y < 16 ? top + y * 640 : (y - 16) * 640;
        for (u32 x = 0; x < 640; x += 4)
            vwr32(r, at + x,
                  pat(2, x, y) | pat(2, x + 1, y) << 8 | pat(2, x + 2, y) << 16 | pat(2, x + 3, y) << 24);
    }
    wr(r, CRTC_PITCH, 0x00500050);
    wr(r, CRTC_OFFSET, offset_of(r, top));
    wait_take(r, 100);
    shot(r, "start-wrap");
    for (u32 i = 0; i < LOW_SAVE / 4; i++)
        vwr32(r, 4 * i, saved.low[i]);
    /* DISPLAY_BASE_ADDR outside the frame buffer's MC window. POST leaves the window over the whole MC space, so it
       shrinks to video memory for the shot, as Linux r100_mc_program sets it (FB_TOP [31:16], FB_START [15:0]). */
    u32 loc = rd(r, MC_FB_LOCATION), win = loc;
    if ((loc >> 16) == 0xffff && r->fb_mc + r->vram_size <= 0xfc000000u) {
        rr_flush_idle(r);
        win = ((r->fb_mc + r->vram_size - 1) & 0xffff0000u) | (r->fb_mc >> 16);
        wr(r, MC_FB_LOCATION, win);
    }
    u32 topmc = (win & 0xffff0000u) | 0xffff;
    wr(r, DISPLAY_BASE_ADDR, (topmc + 1 + 0x3fffff) & 0xffc00000u);
    wr(r, CRTC_OFFSET, 0);
    wait_take(r, 100);
    rr_note(r, "DISPLAY_BASE_ADDR %x, outside MC_FB_LOCATION %x", rd(r, DISPLAY_BASE_ADDR), rd(r, MC_FB_LOCATION));
    shot(r, "start-out");
    rr_info(r, "start outside the FB window: see shot start-out; DISPLAY_BASE_ADDR", rd(r, DISPLAY_BASE_ADDR));
    wr(r, DISPLAY_BASE_ADDR, dba);
    if (win != loc) {
        rr_flush_idle(r);
        wr(r, MC_FB_LOCATION, loc);
    }
    frame_key = 0;
    rr_note(r, "start-xy: pattern from (8, 4) of a 1024-pixel surface; start-wrap: the 640x480 pattern, its first 16 "
               "rows at the top of video memory");
}

/* Tiled through SURFACE0 so the CPU's linear writes land in the chip's own macro-tile layout. */
static void
tiled(rr *r)
{
    if (!rr_case(r, "rreg-disp-tiled-scanout", "M6 RRG p. 2-205 CRTC_TILE_EN, CRTC_TILE_LINE; DDX RADEONInitCrtcBase"))
        return;
    const u32 pitch = 768, rows = 520;
    wr(r, SURFACE_CNTL, rd(r, SURFACE_CNTL) & ~0x100u);
    wr(r, SURF0_LOWER_BOUND, FB1);
    wr(r, SURF0_UPPER_BOUND, FB1 + pitch * rows - 1);
    wr(r, SURF0_INFO, pitch / 16);
    mode_set(r, &T640, 2, FB1, pitch, 0);
    draw(r, FB1, 2, pitch, rows, pitch);
    load_palette(r, 1);
    wr(r, SURF0_INFO, saved.mmio[N_SAVED - 1]);
    wr(r, SURF0_LOWER_BOUND, saved.mmio[N_SAVED - 3]);
    wr(r, SURF0_UPPER_BOUND, saved.mmio[N_SAVED - 2]);
    wr(r, SURFACE_CNTL, saved.mmio[N_SAVED - 4]);
    /* starts 8-byte aligned (CRTC_OFFSET [2:0] are 0 at 8 bpp); (104, 10) is the chapter's (100, 10) example so */
    static const u32 starts[4][2] = {
        { 0,   0  },
        { 104, 10 },
        { 0,   8  },
        { 0,   24 }
    };
    static const char *names[4] = { "tiled", "tiled-104-10", "tiled-0-8", "tiled-0-24" };
    for (u32 i = 0; i < 4; i++) {
        u32 x = starts[i][0], y = starts[i][1];
        u32 tile = ((y >> 3) * pitch + x) >> 8;
        u32 off  = FB1 + (tile << 11) + (x % 256) + ((y % 8) << 8);
        wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT | TILE_EN | (y % 16));
        wr(r, CRTC_OFFSET, offset_of(r, off));
        wait_take(r, 100);
        rr_note(r, "start (%u, %u): CRTC_OFFSET %x, CRTC_TILE_LINE %u", x, y, off, y % 16);
        shot(r, names[i]);
    }
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT);
    rr_note(r, "tiled*: the 768-pixel surface from each start; the swizzle is the chip's (drawn through SURFACE0)");
}

static void
stereo(rr *r)
{
    if (!rr_case(r, "rreg-disp-stereo", "M6 RRG pp. 2-203, 2-205: CRTC_STEREO_OFFSET_EN, STEREO_SYNC_EN, STEREO_SYNC"))
        return;
    std_screen(r, 2);
    wr(r, CRTC_OFFSET_RIGHT, 0xffffffff & ~OFFSET_LOCK);
    rr_check_mask(r, "CRTC_OFFSET_RIGHT all ones (bar the lock) reads [26:3]", ~GUI_TRIG_OFFSET, 0x07fffff8,
                  rd(r, CRTC_OFFSET_RIGHT));
    wr(r, CRTC_OFFSET_RIGHT, offset_of(r, FB0 + 8 * 640));
    rr_check_mask(r, "CRTC_OFFSET_RIGHT", 0x07fffff8, offset_of(r, FB0 + 8 * 640), rd(r, CRTC_OFFSET_RIGHT));
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT | STEREO_OFFSET | 1u << 18 | 1u << 20);
    u32 flips = 0, frames = 0, last = rd(r, CRTC_OFFSET_CNTL) & STEREO_SYNC, f = rd(r, CRTC_CRNT_FRAME);
    u32 t0 = plat_ms();
    while (frames < 8 && plat_ms() - t0 < 300) {
        u32 s = rd(r, CRTC_OFFSET_CNTL) & STEREO_SYNC, g = rd(r, CRTC_CRNT_FRAME);
        if (s != last) {
            flips++;
            last = s;
        }
        if (g != f) {
            frames++;
            f = g;
        }
    }
    rr_note(r, "STEREO_SYNC changed %u times in %u frames", flips, frames);
    rr_check(r, "STEREO_SYNC_EN 1: STEREO_SYNC alternates each frame", 1, flips + 1 >= frames && frames >= 8);
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT | 2u << 18);
    wait_frames(r, 2, 100);
    rr_check_mask(r, "STEREO_SYNC_EN 2: STEREO_SYNC always high", STEREO_SYNC, STEREO_SYNC, rd(r, CRTC_OFFSET_CNTL));
    wr(r, CRTC_OFFSET_CNTL, GUI_TRIG_LEFT);
    wr(r, CRTC_OFFSET_RIGHT, 0);
}

static void
dblscan(rr *r)
{
    if (!rr_case(r, "rreg-disp-dblscan", "M6 RRG p. 2-209 CRTC_DBL_SCAN_EN: the pitch added every second line"))
        return;
    std_screen(r, 2);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | DBL_SCAN_EN);
    check_rate(r, "double scan leaves the vertical timing", mode_mhz(&T640), frame_mhz(r, 30), 5);
    shot(r, "dblscan");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~DBL_SCAN_EN);
    rr_note(r, "dblscan: lines 2n and 2n+1 show pattern row n");
}

static void
interlace(rr *r)
{
    if (!rr_case(r, "rreg-disp-interlace", "M6 RRG p. 2-209 CRTC_INTERLACE_EN; model: whole-frame counts per field"))
        return;
    std_screen(r, 2);
    u32 base = mode_mhz(&T640);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | INTERLACE_EN);
    wait_frames(r, 2, 200);
    u32 n = 0, t0;
    wait_event(r, INT_VSYNC, 100);
    t0 = plat_ms();
    while (n < 60 && plat_ms() - t0 < 2000)
        if (wait_event(r, INT_VSYNC, 100))
            n++;
    u32 dt = plat_ms() - t0;
    rr_info(r, "vertical syncs a second in mHz (interlaced 525-line frame)", dt ? n * 1000000u / dt : 0);
    rr_info(r, "frames a second in mHz (CRTC_CRNT_FRAME)", frame_mhz(r, 30));
    rr_note(r, "progressive rate %u mHz; no R100 source gives the interlaced counts (display chapter)", base);
    shot(r, "interlace");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~INTERLACE_EN);
}

static void
more_cntl(rr *r)
{
    if (!rr_case(r, "rreg-disp-more-cntl", "M6 RRG p. 2-208 CRTC_MORE_CNTL; FP_VERT_STRETCH FP_VERT_PANEL_SIZE"))
        return;
    std_screen(r, 2);
    u32 m = rd(r, CRTC_MORE_CNTL), fs = rd(r, FP_VERT_STRETCH);
    wr(r, CRTC_MORE_CNTL, 0x3f);
    rr_check_mask(r, "CRTC_MORE_CNTL [5:0] kept", 0x3f, 0x3f, rd(r, CRTC_MORE_CNTL));
    wr(r, CRTC_MORE_CNTL, 0);
    wr(r, FP_VERT_STRETCH, 239u << 12);
    wr(r, CRTC_MORE_CNTL, 0x20); /* CRTC_V_CUTOFF_ACTIVE_EN */
    shot(r, "more-cutoff");
    wr(r, CRTC_MORE_CNTL, m);
    wr(r, FP_VERT_STRETCH, fs);
    rr_note(r, "more-cutoff: V_CUTOFF_ACTIVE_EN with a 240-line panel size: rows 240 and on cut off");
}

static void
icon(rr *r)
{
    if (!rr_case(r, "rreg-disp-icon", "M6 RRG pp. 2-209, 2-260, 2-261: CRTC_ICON_EN, ICON_*, BLANK_SCREEN1"))
        return;
    std_screen(r, 2);
    rr_vfill32(r, ICON_IMG, 0x4000, 0);
    wr(r, ICON_OFFSET, (ICON_IMG - dba + r->fb_mc) | 0x08000000); /* BLANK_SCREEN1 */
    wr(r, ICON_HORZ_VERT_POSN, 50u << 16 | 50);
    wr(r, ICON_HORZ_VERT_OFF, 0);
    wr(r, ICON_CLR0, 0x00ff0000);
    wr(r, ICON_CLR1, 0x0000ff00);
    rr_check(r, "ICON_HORZ_VERT_POSN", 50u << 16 | 50, rd(r, ICON_HORZ_VERT_POSN));
    rr_check_mask(r, "ICON_OFFSET [26:5] and BLANK_SCREEN1", 0x0fffffe0, (ICON_IMG - dba + r->fb_mc) | 0x08000000,
                  rd(r, ICON_OFFSET));
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | ICON_EN);
    shot(r, "icon-blank");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~ICON_EN);
    wr(r, ICON_OFFSET, saved.icon_offset);
    rr_note(r, "icon-blank: BLANK_SCREEN1 blanks all but the icon at (50, 50); its format is not in the guide");
}

static void
bypass_lut(rr *r)
{
    if (!rr_case(r, "rreg-disp-bypass-lut", "radeonfb CRTC_GEN_CNTL bit 14 BYPASS_LUT_EN (not in the M6 RRG)"))
        return;
    std_screen(r, 6);
    wr8(r, PALETTE_INDEX, 0);
    for (u32 i = 0; i < 256; i++)
        wr(r, PALETTE_DATA, (255 - i) * 0x010101u);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | BYPASS_LUT_EN);
    rr_check_mask(r, "bit 14 kept", BYPASS_LUT_EN, BYPASS_LUT_EN, rd(r, CRTC_GEN_CNTL));
    shot(r, "bypass-lut");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~BYPASS_LUT_EN);
    load_palette(r, 0);
    rr_note(r, "bypass-lut: 32 bpp, inverted palette, BYPASS_LUT_EN: the frame must show uninverted");
}

static void
palette_ramp(rr *r)
{
    if (!rr_case(r, "rreg-disp-palette-ramp", "Linux radeon_crtc_load_lut: direct depths go through the palette"))
        return;
    static const u32   fmts[2]  = { 6, 4 };
    static const char *names[2] = { "ramp-6", "ramp-4" };
    for (u32 i = 0; i < 2; i++) {
        std_screen(r, fmts[i]);
        wr8(r, PALETTE_INDEX, 0);
        for (u32 e = 0; e < 256; e++)
            wr(r, PALETTE_DATA, (255 - e) * 0x010101u);
        shot(r, names[i]);
        load_palette(r, 0);
    }
    rr_info(r, "ramp-6, ramp-4: inverted palette at 32 and 16 bpp; the checker reports which way", 0);
    rr_note(r, "the guide does not say the direct depths use the palette (open in the display chapter)");
}

static void
blank(rr *r)
{
    if (!rr_case(r, "rreg-disp-blank", "M6 RRG p. 2-211 CRTC_DISP_REQ_EN_B: no graphics requests"))
        return;
    std_screen(r, 2);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | DISP_REQ_EN_B);
    shot(r, "blank-req");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~DISP_REQ_EN_B);
    rr_note(r, "blank-req: no graphics on screen");
}

static void
force_data(rr *r)
{
    if (!rr_case(r, "rreg-disp-force-data", "M6 RRG p. 2-155 DAC_EXT_CNTL DAC_FORCE_DATA_EN, _SEL, DAC_FORCE_DATA"))
        return;
    std_screen(r, 2);
    wr(r, DAC_EXT_CNTL, 0xffffffff);
    rr_check(r, "DAC_EXT_CNTL all ones", 0x0003fff3, rd(r, DAC_EXT_CNTL));
    wr(r, DAC_EXT_CNTL, 0x20 | 0xc0 | 0x200u << 8);
    shot(r, "force-grey");
    wr(r, DAC_EXT_CNTL, 0x20 | 0x00 | 0x3ffu << 8);
    shot(r, "force-red");
    wr(r, DAC_EXT_CNTL, 0);
    rr_note(r, "force-grey: R = G = B = 200h (80h) everywhere; force-red: R 3FFh, G = B = 0");
}

/* One CRC of the next frame (one shot): sig[0] DAC_CRC_SIG (2CCh, Linux), sig[1], sig[2] DAC_CRC_SIG1, _SIG2 (D18h,
   D1Ch, the M6 guide); which the R100 has is open. */
static void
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

static void
dac_crc(rr *r)
{
    if (!rr_case(r, "rreg-disp-dac-crc", "M6 RRG pp. 2-152, 2-153: DAC_CRC_EN one shot; DAC_CRC_SIG1/2 (D18h, D1Ch)"))
        return;
    std_screen(r, 2);
    u32 a[3], b[3], c[3];
    crc_frame(r, a);
    crc_frame(r, b);
    wr(r, CRTC_OFFSET, offset_of(r, FB0 + 8 * 640));
    wait_take(r, 100);
    crc_frame(r, c);
    wr(r, CRTC_OFFSET, offset_of(r, FB0));
    wait_take(r, 100);
    rr_note(r, "2CCh/D18h/D1Ch: frame %x/%x/%x, again %x/%x/%x, moved 8 rows %x/%x/%x", a[0], a[1], a[2], b[0], b[1],
            b[2], c[0], c[1], c[2]);
    rr_check(r, "a CRC is there (a signature register non-zero)", 1, (a[0] | a[1] | a[2]) != 0);
    rr_check(r, "the same frame gives the same CRC", 1, a[0] == b[0] && a[1] == b[1] && a[2] == b[2]);
    rr_check(r, "another frame gives another CRC", 1, a[0] != c[0] || a[1] != c[1] || a[2] != c[2]);
}

/* ---- the cursor (M6 RRG pp. 2-209, 2-253 to 2-255; Linux radeon_cursor.c) ---- */

#define CUR_MONO  (CUR_IMG + 0x0000)
#define CUR_ARGB1 (CUR_IMG + 0x1000)
#define CUR_ARGB2 (CUR_IMG + 0x5000)
#define CUR_ARGB3 (CUR_IMG + 0x9000)
#define CUR_OPAQ  (CUR_IMG + 0xd000)

static const u32 cur_clr0 = 0x00ff2010, cur_clr1 = 0x0010e0f0;

/* The ARGB cursor images, 64 x 64 dwords: kind 1 (AND bit), 2 (premultiplied), 3 (unmultiplied), 4 opaque. */
static u32
cur_px(u32 kind, u32 x, u32 y)
{
    u32 a = (x * 8) & 255;
    if (kind == 4)
        return 0xff000000u | (x * 4) << 16 | (y * 4) << 8 | 0x55;
    if (x >= 32)
        return kind == 1 ? 0x80000000u : 0;
    if (kind == 1)
        return y < 32 ? ((x * 8) << 16 | (y * 8) << 8 | 0x80) : (x < 16 ? 0x80ffffffu : 0x80000000u);
    if (kind == 2)
        return a << 24 | (0xe0 * a / 255) << 16 | (0x40 * a / 255) << 8 | (0x90 * a / 255);
    return a << 24 | 0xe04090u;
}

static void
cursor_images(rr *r)
{
    /* mono: rows 0-15 AND 0 XOR 0 (CUR_CLR0), 16-31 XOR 1 (CUR_CLR1), 32-47 AND 1 (screen), 48-63 both (inverted) */
    for (u32 y = 0; y < 64; y++) {
        u32 andv = y >= 32 ? 0xffffffffu : 0, xorv = ((y >> 4) & 1) ? 0xffffffffu : 0;
        vwr32(r, CUR_MONO + y * 16, andv);
        vwr32(r, CUR_MONO + y * 16 + 4, andv);
        vwr32(r, CUR_MONO + y * 16 + 8, xorv);
        vwr32(r, CUR_MONO + y * 16 + 12, xorv);
    }
    static const u32 at[4] = { CUR_ARGB1, CUR_ARGB2, CUR_ARGB3, CUR_OPAQ };
    for (u32 k = 0; k < 4; k++)
        for (u32 y = 0; y < 64; y++)
            for (u32 x = 0; x < 64; x++)
                vwr32(r, at[k] + y * 256 + x * 4, cur_px(k + 1, x, y));
    wr(r, CUR_CLR0, cur_clr0);
    wr(r, CUR_CLR1, cur_clr1);
}

/* Linux radeon_cursor_move_locked: OFF and POSN written locked, CUR_OFFSET (moved down the hidden rows) unlocks. */
static void
cursor_show(rr *r, u32 img, u32 mode, u32 x, u32 y, u32 xo, u32 yo)
{
    u32 row = mode ? 256 : 16;
    wr(r, CUR_HORZ_VERT_OFF, CUR_LOCK | xo << 16 | yo);
    wr(r, CUR_HORZ_VERT_POSN, CUR_LOCK | x << 16 | y);
    wr(r, CUR_OFFSET, (img - dba + r->fb_mc) + yo * row);
    wr(r, CRTC_GEN_CNTL, (rd(r, CRTC_GEN_CNTL) & ~CUR_MODE(7)) | CUR_EN | CUR_MODE(mode));
}

static void
cursor_hide(rr *r)
{
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~(CUR_EN | CUR_MODE(7)));
}

static void
cursor_regs(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-regs", "M6 RRG pp. 2-253 to 2-255: CUR_OFFSET, CUR_HORZ_VERT_POSN, CUR_CLR0/1"))
        return;
    std_screen(r, 6);
    static const u32 regs[4]  = { CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF, CUR_CLR0, CUR_CLR1 };
    static const u32 masks[4] = { 0x3fff0fff, 0x003f003f, 0x00ffffff, 0x00ffffff };
    for (u32 i = 0; i < 4; i++) {
        wr(r, regs[i], 0x7fffffff);
        rr_check(r, i == 0 ? "CUR_HORZ_VERT_POSN all ones (bar the lock)" : i == 1 ? "CUR_HORZ_VERT_OFF all ones"
                     : i == 2                                                      ? "CUR_CLR0 all ones"
                                                                                   : "CUR_CLR1 all ones",
                 masks[i], rd(r, regs[i]));
        wr(r, regs[i], 0);
    }
    wr(r, CUR_OFFSET, 0x7fffffff);
    rr_check(r, "CUR_OFFSET all ones (bar the lock) reads [26:0]", 0x07ffffff, rd(r, CUR_OFFSET));
    wr(r, CUR_OFFSET, 0);
    cursor_images(r);
    cursor_show(r, CUR_MONO, 0, 100, 100, 0, 0);
    shot(r, "cur-mono");
    cursor_hide(r);
    rr_note(r, "cur-mono: the mono cursor at (100, 100) on the 32 bpp frame");
}

static void
cursor_lock(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-lock", "M6 RRG p. 2-253 CUR_LOCK holds the cursor registers and CRTC_CUR_EN"))
        return;
    std_screen(r, 6);
    cursor_images(r);
    cursor_show(r, CUR_MONO, 0, 100, 100, 0, 0);
    wr(r, CUR_OFFSET, rd(r, CUR_OFFSET) | CUR_LOCK);
    rr_check_mask(r, "CUR_LOCK reads in CUR_HORZ_VERT_POSN", CUR_LOCK, CUR_LOCK, rd(r, CUR_HORZ_VERT_POSN));
    rr_check_mask(r, "... and CUR_HORZ_VERT_OFF", CUR_LOCK, CUR_LOCK, rd(r, CUR_HORZ_VERT_OFF));
    wr(r, CUR_HORZ_VERT_POSN, CUR_LOCK | 300u << 16 | 200);
    shot(r, "cur-lock-held");
    wr(r, CUR_OFFSET, rd(r, CUR_OFFSET) & ~CUR_LOCK);
    shot(r, "cur-lock-free");
    /* CRTC_CUR_EN waits for the lock too */
    wr(r, CUR_OFFSET, rd(r, CUR_OFFSET) | CUR_LOCK);
    cursor_hide(r);
    shot(r, "cur-lock-en");
    wr(r, CUR_OFFSET, rd(r, CUR_OFFSET) & ~CUR_LOCK);
    shot(r, "cur-lock-off");
    rr_note(r, "cur-lock-held: still at (100, 100); cur-lock-free: at (300, 200); cur-lock-en: still shown; "
               "cur-lock-off: gone");
}

static void
cursor_off(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-off", "M6 RRG p. 2-254 CUR_HORZ_VERT_OFF; Linux radeon_cursor_move_locked"))
        return;
    std_screen(r, 6);
    cursor_images(r);
    cursor_show(r, CUR_OPAQ, 3, 0, 0, 8, 6);
    shot(r, "cur-off");
    cursor_hide(r);
    wr(r, CUR_HORZ_VERT_OFF, 0);
    rr_note(r, "cur-off: opaque image, OFF (8, 6), CUR_OFFSET down 6 rows: image (8 + i, 6 + j) at (i, j)");
}

static void
cursor_mono(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-mono", "M6 RRG p. 2-209 CUR_MODE 0: AND/XOR; NetBSD radeonfb.c"))
        return;
    std_screen(r, 6);
    cursor_images(r);
    cursor_show(r, CUR_MONO, 0, 200, 300, 0, 0);
    rr_check_mask(r, "CRTC_GEN_CNTL CUR_EN, CUR_MODE 0", CUR_EN | CUR_MODE(7), CUR_EN, rd(r, CRTC_GEN_CNTL));
    shot(r, "cur-mono-b");
    cursor_hide(r);
    rr_note(r, "cur-mono-b: rows of CUR_CLR0, CUR_CLR1, screen, inverted screen at (200, 300)");
}

static void
cursor_argb(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-argb", "M6 RRG p. 2-209 CUR_MODE 1 to 3; Linux radeon_cursor.c; Cat 6.2 trace"))
        return;
    static const u32   imgs[3]  = { CUR_ARGB1, CUR_ARGB2, CUR_ARGB3 };
    static const char *names[3] = { "cur-argb1", "cur-argb2", "cur-argb3" };
    std_screen(r, 6);
    cursor_images(r);
    for (u32 m = 1; m <= 3; m++) {
        cursor_show(r, imgs[m - 1], m, 100, 100, 0, 0);
        shot(r, names[m - 1]);
    }
    cursor_hide(r);
    rr_note(r, "cur-argbN: CUR_MODE N at (100, 100); mode 1's AND = 1 pixels are the model's XOR (INFO)");
}

static void
cursor_mode(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-mode", "M6 RRG p. 2-210: CUR_MODE 4 to 7 not listed"))
        return;
    std_screen(r, 6);
    cursor_images(r);
    cursor_show(r, CUR_ARGB3, 4, 100, 100, 0, 0);
    shot(r, "cur-mode4");
    cursor_hide(r);
    rr_info(r, "CUR_MODE 4: see shot cur-mode4 (the guide lists modes 0 to 3)", 4);
}

static void
cursor_dblscan(rr *r)
{
    if (!rr_case(r, "rreg-disp-cursor-dblscan",
                 "M6 RRG p. 2-209: double scan adds the cursor pitch every second line; the cursor stops after 64 lines"))
        return;
    std_screen(r, 6);
    cursor_images(r);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | DBL_SCAN_EN);
    cursor_show(r, CUR_OPAQ, 3, 100, 100, 0, 0);
    shot(r, "cur-dblscan");
    cursor_hide(r);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~DBL_SCAN_EN);
    rr_note(r, "cur-dblscan: frame rows doubled, the opaque cursor at line 100: its first 32 rows, each twice");
}

/* ---- DPMS through CRTC_EXT_CNTL (P10, P11, P13) ---- */

static void
dpms(rr *r)
{
    if (!rr_case(r, "rreg-pm-dpms", "M6 RRG p. 2-212 CRTC_EXT_CNTL; Linux radeon_crtc_dpms, primary DAC dpms"))
        return;
    std_screen(r, 2);
    u32                ext      = rd(r, CRTC_EXT_CNTL);
    static const u32   bits[4]  = { HSYNC_DIS, VSYNC_DIS, DISPLAY_DIS, HSYNC_DIS | VSYNC_DIS | DISPLAY_DIS };
    static const char *names[4] = { "dpms-hsync", "dpms-vsync", "dpms-display", "dpms-off" };
    for (u32 i = 0; i < 4; i++) {
        wr(r, CRTC_EXT_CNTL, ext | bits[i]);
        shot(r, names[i]);
        wr(r, CRTC_EXT_CNTL, ext);
    }
    wr8(r, CRTC_EXT_CNTL_DPMS, (u8) ((ext >> 8) | 0x02));
    rr_check_mask(r, "byte 55h bit 1 is CRTC_VSYNC_DIS", 0xff00, (ext & 0xff00) | VSYNC_DIS, rd(r, CRTC_EXT_CNTL));
    shot(r, "dpms-byte");
    wr(r, CRTC_EXT_CNTL, ext);
    wr(r, CRTC_EXT_CNTL, ext | SYNC_TRISTATE | HSYNC_TRISTATE | VSYNC_TRISTATE | VGA_MEM_PS_EN);
    rr_check_mask(r, "tristate bits and VGA_MEM_PS_EN kept", 0x00083800, 0x00083800, rd(r, CRTC_EXT_CNTL));
    shot(r, "dpms-tristate");
    wr(r, CRTC_EXT_CNTL, ext & ~CRT_ON);
    shot(r, "dpms-crt-off");
    wr(r, CRTC_EXT_CNTL, ext);
    shot(r, "dpms-on");
    rr_note(r, "dpms-*: black but dpms-tristate (INFO) and dpms-on (the 8 bpp frame)");
}

/* ---- the command processor and the raster (pm4) ---- */

static int
cp_ready(rr *r)
{
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "CP did not start");
        return 0;
    }
    return 1;
}

/* Polls a scratch register for v; 0 on time-out. */
static int
wait_scratch(rr *r, u32 reg, u32 v, u32 ms)
{
    u32 t0 = plat_ms();
    while (rd(r, reg) != v)
        if (plat_ms() - t0 > ms)
            return 0;
    return 1;
}

/* A CP left waiting: reset it and start again. */
static void
cp_recover(rr *r)
{
    rr_note(r, "the CP is still waiting: soft reset and a new ring");
    rr_engine_reset(r);
    rr_cp_start(r, 4096);
}

static void
pflip_wait(rr *r)
{
    if (!rr_case(r, "rreg-disp-pflip-wait", "M6 RRG pp. 2-82, 2-204 WAIT_CRTC_PFLIP; XP in-box flip from the ring"))
        return;
    std_screen(r, 2);
    if (!cp_ready(r))
        return;
    wr(r, SCRATCH_REG0 + 8, 0);
    wait_line(r, 100);
    wr(r, GEN_INT_STATUS, INT_VSYNC);
    rr_pkt0_one(r, CRTC_OFFSET, offset_of(r, FB0 + 8 * 640));
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_CRTC_PFLIP);
    rr_pkt0_one(r, SCRATCH_REG0 + 8, 0x5252f11b);
    rr_cp_kick(r);
    int ok = wait_scratch(r, SCRATCH_REG0 + 8, 0x5252f11b, 100);
    u32 vs = rd(r, GEN_INT_STATUS) & INT_VSYNC, l = crnt_vline(r), o = rd(r, CRTC_OFFSET);
    rr_check(r, "the scratch write after the wait lands", 1, ok);
    rr_note(r, "kicked on line 100, the scratch seen on line %u", l);
    rr_check(r, "... only after vertical sync took the offset", INT_VSYNC, vs);
    rr_check(r, "CRTC_OFFSET taken (GUI_TRIG_OFFSET 0)", offset_of(r, FB0 + 8 * 640), o);
    if (!ok)
        cp_recover(r);
    else
        rr_cp_wait(r, 200);
    wr(r, CRTC_OFFSET, offset_of(r, FB0));
    wait_take(r, 100);
    rr_note(r, "pending engine writes landing at the take is the 2D block's");
}

static void
gui_trig_stall(rr *r)
{
    if (!rr_case(r, "rreg-disp-gui-trig-stall", "M6 RRG pp. 2-82, 2-202: CRTC_GUI_TRIG_VLINE STALL, WAIT_CRTC_VLINE"))
        return;
    std_screen(r, 2);
    if (!cp_ready(r))
        return;
    u32 s = rd(r, CRTC_GUI_TRIG_VLINE);
    wr(r, SCRATCH_REG0 + 12, 0);
    wait_line(r, 50);
    u32 lo = 300, hi = 320;
    rr_pkt0_one(r, CRTC_GUI_TRIG_VLINE, hi << 16 | lo | 0x40000000);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_CRTC_VLINE);
    rr_pkt0_one(r, SCRATCH_REG0 + 12, 0x52525354);
    rr_cp_kick(r);
    int ok = wait_scratch(r, SCRATCH_REG0 + 12, 0x52525354, 100);
    u32 l  = crnt_vline(r);
    rr_check(r, "the scratch write after WAIT_CRTC_VLINE lands", 1, ok);
    rr_note(r, "window %u to %u, kicked on line 50, the scratch landed by line %u", lo, hi, l);
    rr_check(r, "... once the raster is inside the window", 1, l >= lo && l <= hi + 2);
    if (!ok)
        cp_recover(r);
    else
        rr_cp_wait(r, 200);
    wr(r, CRTC_GUI_TRIG_VLINE, s & 0x0fff8fff);
}

/* ---- held CRTC and stopped clocks: last ---- */

static void
crtc_hold(rr *r)
{
    if (!rr_case(r, "rreg-disp-crtc-hold", "M6 RRG p. 2-211 CRTC_EN: counters reset, V counter at CRTC_V_DISP"))
        return;
    std_screen(r, 2);
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) & ~CRTC_EN);
    wr(r, GEN_INT_STATUS, INT_RASTER);
    u32 f = rd(r, CRTC_CRNT_FRAME), t0 = plat_ms(), moved = 0;
    while (plat_ms() - t0 < 100)
        moved |= rd(r, CRTC_CRNT_FRAME) != f;
    rr_check(r, "CRTC_EN clear: the frame counter stops (100 ms)", 0, moved);
    rr_check_mask(r, "... no raster events latch", INT_RASTER, 0, rd(r, GEN_INT_STATUS));
    u32 l0 = crnt_vline(r);
    hold(5);
    u32 l1 = crnt_vline(r);
    hold(5);
    u32 l2 = crnt_vline(r);
    rr_note(r, "held: CRNT_VLINE %u, 5 ms on %u, 10 ms on %u", l0, l1, l2);
    rr_check(r, "... CRNT_VLINE holds CRTC_V_DISP (479)", 1, l0 == 479 && l1 == 479 && l2 == 479);
    rr_info(r, "CRTC_STATUS while held (VBLANK_CUR open)", rd(r, CRTC_STATUS));
    wr(r, CRTC_OFFSET, offset_of(r, FB0 + 8 * 640));
    t0 = plat_ms();
    while ((rd(r, CRTC_OFFSET) & GUI_TRIG_OFFSET) && plat_ms() - t0 < 100)
        ;
    rr_info(r, "held: CRTC_OFFSET 100 ms after a write (GUI_TRIG_OFFSET open)", rd(r, CRTC_OFFSET));
    u32 c = rr_pll_rd(r, PPLL_CNTL);
    rr_pll_wr(r, PPLL_CNTL, c | PPLL_ATOMIC_EN | PPLL_ATOMIC_SYN);
    rr_pll_wr(r, PPLL_DIV_3, cur_fb | cur_code << 16 | PPLL_UPDATE);
    t0 = plat_ms();
    while ((rr_pll_rd(r, PPLL_REF_DIV) & PPLL_UPDATE) && plat_ms() - t0 < 100)
        ;
    rr_info(r, "held: PPLL_REF_DIV 100 ms after a synchronous update (bit 15 open)", rr_pll_rd(r, PPLL_REF_DIV));
    shot(r, "hold");
    wr(r, CRTC_GEN_CNTL, rd(r, CRTC_GEN_CNTL) | CRTC_EN);
    wait_frames(r, 2, 200);
    rr_pll_wr(r, PPLL_CNTL, c);
    wr(r, CRTC_OFFSET, offset_of(r, FB0));
    wait_take(r, 100);
    rr_check(r, "CRTC_EN set again: frames count", 1, wait_frames(r, 2, 200));
    rr_note(r, "hold: blank");
}

static void
ppll_stop(rr *r)
{
    if (!rr_case(r, "rreg-disp-ppll-stop", "M6 RRG pp. 2-35, 2-42: REF_DIV 0, 1 and FB below 4 not allowed"))
        return;
    std_screen(r, 2);
    rr_pll_wr(r, PPLL_REF_DIV, (rr_pll_rd(r, PPLL_REF_DIV) & ~(0x3ffu | PPLL_UPDATE)) | 1);
    u32 f = rd(r, CRTC_CRNT_FRAME), t0 = plat_ms(), n = 0, g;
    while (plat_ms() - t0 < 100)
        if ((g = rd(r, CRTC_CRNT_FRAME)) != f) {
            n++;
            f = g;
        }
    rr_note(r, "REF_DIV 1: %u frames in 100 ms", n);
    rr_check(r, "REF_DIV 1: the PPLL stops, no frames", 0, n);
    rr_pll_wr(r, PPLL_REF_DIV, (rr_pll_rd(r, PPLL_REF_DIV) & ~(0x3ffu | PPLL_UPDATE)) | cur_ref);
    rr_pll_wr(r, PPLL_DIV_3, 3 | cur_code << 16);
    f = rd(r, CRTC_CRNT_FRAME), t0 = plat_ms(), n = 0;
    while (plat_ms() - t0 < 100)
        if ((g = rd(r, CRTC_CRNT_FRAME)) != f) {
            n++;
            f = g;
        }
    rr_note(r, "FB 3: %u frames in 100 ms", n);
    rr_check(r, "FB 3: the PPLL stops, no frames", 0, n);
    rr_pll_wr(r, PPLL_DIV_3, cur_fb | cur_code << 16);
    rr_check(r, "the mode's dividers again: frames count", 1, wait_frames(r, 2, 200));
}

static void
ppll_reset(rr *r)
{
    if (!rr_case(r, "rreg-disp-ppll-reset", "M6 RRG p. 2-34 PPLL_RESET, PPLL_SLEEP; Linux names; Cat 6.2 leaves 1A701h"))
        return;
    std_screen(r, 2);
    u32 c = rr_pll_rd(r, PPLL_CNTL);
    rr_pll_wr(r, PPLL_CNTL, c | PPLL_RESET);
    rr_info(r, "PPLL_RESET set: frame rate in mHz", frame_mhz(r, 10));
    rr_pll_wr(r, PPLL_CNTL, c | PPLL_SLEEP);
    rr_info(r, "PPLL_SLEEP set: frame rate in mHz", frame_mhz(r, 10));
    rr_pll_wr(r, PPLL_CNTL, c);
    check_rate(r, "both clear again: the mode's clock", mode_mhz(&T640), frame_mhz(r, 30), 5);
    rr_note(r, "the guide's text for bits 0 and 1 reads swapped and Catalyst 6.2 leaves RESET set on a working display: "
               "open in the display chapter");
}

/* ---- back to the console ---- */

static void
restore_state(rr *r)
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
    rr_logf("disp: restored; %u of %u saved registers read back otherwise; CRTC_GEN_CNTL %08x CRTC_EXT_CNTL %08x "
            "PPLL_DIV_0..3 %x %x %x %x",
            bad, (u32) N_SAVED, rd(r, CRTC_GEN_CNTL), rd(r, CRTC_EXT_CNTL), rr_pll_rd(r, PPLL_DIV_0),
            rr_pll_rd(r, PPLL_DIV_0 + 1), rr_pll_rd(r, PPLL_DIV_0 + 2), rr_pll_rd(r, PPLL_DIV_0 + 3));
    wait_vga_retraces(3, 300);
    plat_shot("vga-restored");
}

void
rr_cases_disp(rr *r)
{
    save_state(r);
    /* VGA text mode as POST left it */
    crtc_regs(r);
    vga_crtc(r);
    ext_cntl_vga(r);
    dac_cntl(r);
    dac_cntl2(r);
    ppll_regs(r);
    palette_index(r);
    palette_6bit(r);
    palette30(r);
    ddc_pads(r);
    ddc_edid(r);
    i2c_master(r);
    load_detect(r);
    grph_buffer(r);
    overscan(r);
    /* extended modes */
    ext_disp_en(r);
    timing_case(r);
    sync_start(r);
    ppll_freq(r);
    ppll_sel(r);
    ppll_atomic(r);
    vclk_src(r);
    htotal_cntl(r);
    status(r);
    vline(r);
    frame_count(r);
    gui_trig_vline(r);
    irq_events(r);
    offset_take(r);
    offset_lock(r);
    flip_cntl(r);
    vstat_mode(r);
    vga_adr_en(r);
    dac_mask(r);
    vga_pan(r);
    format(r);
    pitch(r);
    expand(r);
    start(r);
    tiled(r);
    stereo(r);
    dblscan(r);
    interlace(r);
    more_cntl(r);
    icon(r);
    bypass_lut(r);
    palette_ramp(r);
    blank(r);
    force_data(r);
    dac_crc(r);
    cursor_regs(r);
    cursor_lock(r);
    cursor_off(r);
    cursor_mono(r);
    cursor_argb(r);
    cursor_mode(r);
    cursor_dblscan(r);
    dpms(r);
    /* the CP held by the raster, then the CRTC held and its clock stopped */
    pflip_wait(r);
    gui_trig_stall(r);
    crtc_hold(r);
    ppll_stop(r);
    ppll_reset(r);
    restore_state(r);
}
