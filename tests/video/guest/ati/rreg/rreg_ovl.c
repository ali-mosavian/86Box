/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's overlay block (rreg-ov0-*, rreg-ov1-regs): the OV0
 *          back-end scaler of the R100 family, the matrix's O rows, and
 *          OV0_CRTC_SEL with the OV1 window registers. It runs last,
 *          after the display block, on a board in VGA text mode.
 *
 *          The block reads the OV0 resets first, saves the display state
 *          (rreg_mode.h), narrows MC_FB_LOCATION to video memory as Linux
 *          does, sets a 640x480 extended mode the way the display block
 *          does, draws a graphics frame and the overlay's source surfaces
 *          with the CPU, and programs the scaler as ATI's 7189 driver and
 *          the DDX do: lock, poll LOCK_READBACK, the registers,
 *          OV0_SCALE_CNTL, a SOFT_EOF_TOGGLE flip, unlock. Register rules
 *          are checked in the log. What only the screen shows goes to
 *          plat_shot: before each shot the block logs the register set
 *          the documented rules put in force ("ovregs" and "ovscr" lines
 *          under the case), and the ATI test library's host checker
 *          rregshots/ovl.py recomputes the screen from those values by
 *          the display chapter's rules (fetch, scaling, filters, colour
 *          transform, gamma, keys and merge) and decides each shot. The
 *          subpicture's blend has no shot rule there; its case checks it
 *          by DAC CRC. At the end the scaler goes back to its resets,
 *          MC_FB_LOCATION to POST's window and the console returns.
 *
 *          Sources: ATI "Mobility M6 Register Reference Guide"
 *          (RRG-216M6-00-01OEM, cited by page); xf86-video-ati 6.13.1
 *          radeon_video.c (RADEONDisplayVideo, RADEONResetVideo,
 *          gamma_curve_r100) and radeon_reg.h; Linux
 *          drivers/gpu/drm/radeon (radeon_reg.h, r100.c); ATI's Windows
 *          98 driver 4.13.7189 as traced (its overlay update,
 *          OV0_LIN_TRANS and gamma values);
 *          doc/hardware/ati-radeon-display.md, which collects them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg_mode.h"

/* ---- registers only this block uses (M6 RRG pp. 2-227 to 2-252 and 2-143; DDX radeon_reg.h) ---- */

#define OV0_Y_X_START              0x0400
#define OV0_Y_X_END                0x0404
#define OV0_PIPELINE_CNTL          0x0408
#define OV0_REG_LOAD_CNTL          0x0410
#define OV0_SCALE_CNTL             0x0420
#define OV0_V_INC                  0x0424
#define OV0_P1_V_ACCUM_INIT        0x0428
#define OV0_P23_V_ACCUM_INIT       0x042c
#define OV0_P1_BLANK_LINES_AT_TOP  0x0430
#define OV0_P23_BLANK_LINES_AT_TOP 0x0434
#define OV0_BASE_ADDR              0x043c
#define OV0_VID_BUF0_BASE_ADRS     0x0440 /* BUFn at + 4n, n 0 to 5 */
#define OV0_VID_BUF_PITCH0_VALUE   0x0460
#define OV0_VID_BUF_PITCH1_VALUE   0x0464
#define OV0_AUTO_FLIP_CNTRL        0x0470
#define OV0_DEINTERLACE_PATTERN    0x0474
#define OV0_SUBMIT_HISTORY         0x0478
#define OV0_H_INC                  0x0480
#define OV0_STEP_BY                0x0484
#define OV0_P1_H_ACCUM_INIT        0x0488
#define OV0_P23_H_ACCUM_INIT       0x048c
#define OV0_P1_X_START_END         0x0494
#define OV0_P2_X_START_END         0x0498
#define OV0_P3_X_START_END         0x049c
#define OV0_FILTER_CNTL            0x04a0
#define OV0_FOUR_TAP_COEF_0        0x04b0 /* COEF_n at + 4n, n 0 to 4 */
#define OV0_FLAG_CNTRL             0x04dc
#define OV0_SLICE_CNTL             0x04e0
#define OV0_VID_KEY_CLR_LOW        0x04e4
#define OV0_VID_KEY_CLR_HIGH       0x04e8
#define OV0_GRPH_KEY_CLR_LOW       0x04ec
#define OV0_GRPH_KEY_CLR_HIGH      0x04f0
#define OV0_KEY_CNTL               0x04f4
#define OV0_TEST                   0x04f8
#define OV1_Y_X_START              0x0600 /* p. 2-252: the window on CRTC2 */
#define OV1_Y_X_END                0x0604
#define OV1_PIPELINE_CNTL          0x0608
#define OV0_LIN_TRANS_A            0x0d20 /* A to F at + 4n */
#define OV0_GAMMA_0_F              0x0d40 /* 0_F, 10_1F, 20_3F, 40_7F, 380_3BF, 3C0_3FF at + 4n */
#define DISP_MERGE_CNTL            0x0d60
#define AIC_CNTL                   0x01d0 /* the PCI GART (pp. 2-25 to 2-27; Linux r100_pci_gart_enable) */
#define AIC_PT_BASE                0x01d8
#define AIC_LO_ADDR                0x01dc
#define AIC_HI_ADDR                0x01e0
#define AIC_TLB_ADDR               0x01e4 /* the last page translated (p. 2-26) */
#define AIC_TLB_DATA               0x01e8
#define SUBPIC_CNTL                0x0540 /* pp. 2-265 to 2-273: the DVD subpicture */
#define SUBPIC_DEFCOLCON           0x0544
#define SUBPIC_Y_X_START           0x054c
#define SUBPIC_Y_X_END             0x0550
#define SUBPIC_V_INC               0x0554
#define SUBPIC_H_INC               0x0558
#define SUBPIC_BUF0_OFFSET         0x055c
#define SUBPIC_BUF1_OFFSET         0x0560
#define SUBPIC_LC0_OFFSET          0x0564
#define SUBPIC_LC1_OFFSET          0x0568
#define SUBPIC_PITCH               0x056c
#define SUBPIC_BTN_HLI_COLCON      0x0570
#define SUBPIC_BTN_HLI_Y_X_START   0x0574
#define SUBPIC_BTN_HLI_Y_X_END     0x0578
#define SUBPIC_PALETTE_INDEX       0x057c
#define SUBPIC_PALETTE_DATA        0x0580
#define SUBPIC_H_ACCUM_INIT        0x0584
#define SUBPIC_V_ACCUM_INIT        0x0588

/* OV0_REG_LOAD_CNTL (p. 2-228) */
#define OV_LOCK               0x01
#define OV_VBLANK_DURING_LOCK 0x02
#define OV_STALL_GUI          0x04
#define OV_LOCK_READBACK      0x08
#define OV_FLIP_READBACK      0x10

/* OV0_SCALE_CNTL (p. 2-229; DDX names for 13, 15, 27) */
#define SC_NO_READ_BEHIND   0x00000002u
#define SC_HORZ_PICK        0x00000004u
#define SC_VERT_PICK        0x00000008u
#define SC_SIGNED_UV        0x00000010u
#define SC_GAMMA_SEL(n)     ((u32) (n) << 5)
#define SC_FMT(f)           ((u32) (f) << 8)
#define SC_FMT_MASK         0x00000f00u
#define SC_ADAPTIVE_DEINT   0x00001000u
#define SC_TEMPORAL_DEINT   0x00002000u
#define SC_CRTC_SEL         0x00004000u
#define SC_SMART_SWITCH     0x00008000u
#define SC_BURST(n)         ((u32) (n) << 16)
#define SC_DOUBLE_BUF       0x01000000u
#define SC_BANDWIDTH        0x04000000u
#define SC_DIS_LIMIT        0x08000000u
#define SC_LIN_TRANS_BYPASS 0x10000000u
#define SC_INT_EMU          0x20000000u
#define SC_OVERLAY_EN       0x40000000u
#define SC_SOFT_RESET       0x80000000u

/* SURFACE_FORMAT */
#define FMT_ARGB1555 3
#define FMT_RGB565   4
#define FMT_ARGB8888 6
#define FMT_YUV12    10
#define FMT_VYUY422  11
#define FMT_YUV12_2P 13

/* OV0_AUTO_FLIP_CNTRL (p. 2-237) */
#define AF_IGNORE_REPEAT 0x00000020u
#define AF_EOF_TOGGLE    0x00000040u
#define AF_PORT_SW       0x00000200u /* VID_PORT_SELECT 2: software */

/* OV0_TEST (p. 2-248) */
#define TEST_SUBPIC_ONLY 0x08u
#define TEST_SWAP_UV     0x20u
#define TEST_NOROUNDUP   0x40u

#define WAIT_OV0_FLIP    0x00000800u /* WAIT_UNTIL bit 11 (p. 2-82) */
#define GART_LO          0xe4000000u /* where the case puts the PCI GART, as rreg_bus.c does */

/* SUBPIC_CNTL (p. 2-265) */
#define SUBPIC_ON 0x01u

/* ---- video memory: the frame, then the sources (below the CP ring at 3F0000h) ---- */

#define FB0     0x00100000u                         /* the 640x480 graphics frame */
#define SLOT(n) (0x00240000u + (u32) (n) * 0xa000u) /* source surfaces, 40 KB apart */
enum {
    S_PROBE = 0, /* 0 to 5: 160x120 VYUY422, pitch 320, probe pattern n */
    S_PAIRS = 6, /* 160x120 VYUY422: luma equal in pixel pairs */
    S_TAPSH,     /* 32x32 VYUY422, pitch 64: luma 16 + 48 (x & 3) */
    S_TAPSV,     /* 32x32: luma 16 + 48 (y & 3) */
    S_RAMP,      /* 256x16 VYUY422, pitch 512: luma x */
    S_RGB32,     /* 160x120 aRGB8888, pitch 640 (two slots) */
    S_RGB565 = 12,
    S_RGB1555,
    S_Y12,   /* YUV12 Y plane 160x120, pitch 256 */
    S_UV12,  /* its U plane 80x60, pitch 128; V at + UV12_V */
    S_NVY,   /* two-plane YUV12: Y plane, pitch 256 */
    S_NVUV,  /* the interleaved UV plane, 80 pairs a line, pitch 256 */
    S_TILED, /* 160x120 VYUY422 probe 0 in macro tiles, pitch 512 (two slots) */
    /* rreg-ov0-subpic's 160x120 2 bpp subpicture, pitch SUBPIC_PITCH_B */
    S_SUBPIC = 20,
    /* rreg-ov0-base-outside's 32x32 aRGB8888 picture, pitch 128 */
    S_GART = 21,
};
#define UV12_V         0x2000u
#define SUBPIC_PITCH_B 64u

/* the graphics frames and the key rectangle they carry */
enum { BG32,
       BG16,
       BG8 };
#define KR_X0 200u
#define KR_X1 360u
#define KR_Y0 120u
#define KR_Y1 240u

/* ---- one overlay set-up: the registers in this order, logged in this order for rregshots/ovl.py ---- */

enum {
    O_START,
    O_END,
    O_PIPE,
    O_VINC,
    O_P1V,
    O_P23V,
    O_P1BL,
    O_P23BL,
    O_BASE,
    O_BUF0,
    O_BUF1,
    O_BUF2,
    O_BUF3,
    O_BUF4,
    O_BUF5,
    O_PITCH0,
    O_PITCH1,
    O_DEINT,
    O_HINC,
    O_STEP,
    O_P1H,
    O_P23H,
    O_P1X,
    O_P2X,
    O_P3X,
    O_FILTER,
    O_COEF0,
    O_COEF1,
    O_COEF2,
    O_COEF3,
    O_COEF4,
    O_VKLO,
    O_VKHI,
    O_GKLO,
    O_GKHI,
    O_KEY,
    O_TEST,
    O_LT0,
    O_LT1,
    O_LT2,
    O_LT3,
    O_LT4,
    O_LT5,
    O_G0,
    O_G1,
    O_G2,
    O_G3,
    O_G4,
    O_G5,
    O_MERGE,
    O_SCALE,
    O_FLIP,
    O_N
};

static const u16 ov_reg[O_N] = {
    OV0_Y_X_START,
    OV0_Y_X_END,
    OV0_PIPELINE_CNTL,
    OV0_V_INC,
    OV0_P1_V_ACCUM_INIT,
    OV0_P23_V_ACCUM_INIT,
    OV0_P1_BLANK_LINES_AT_TOP,
    OV0_P23_BLANK_LINES_AT_TOP,
    OV0_BASE_ADDR,
    OV0_VID_BUF0_BASE_ADRS,
    OV0_VID_BUF0_BASE_ADRS + 4,
    OV0_VID_BUF0_BASE_ADRS + 8,
    OV0_VID_BUF0_BASE_ADRS + 12,
    OV0_VID_BUF0_BASE_ADRS + 16,
    OV0_VID_BUF0_BASE_ADRS + 20,
    OV0_VID_BUF_PITCH0_VALUE,
    OV0_VID_BUF_PITCH1_VALUE,
    OV0_DEINTERLACE_PATTERN,
    OV0_H_INC,
    OV0_STEP_BY,
    OV0_P1_H_ACCUM_INIT,
    OV0_P23_H_ACCUM_INIT,
    OV0_P1_X_START_END,
    OV0_P2_X_START_END,
    OV0_P3_X_START_END,
    OV0_FILTER_CNTL,
    OV0_FOUR_TAP_COEF_0,
    OV0_FOUR_TAP_COEF_0 + 4,
    OV0_FOUR_TAP_COEF_0 + 8,
    OV0_FOUR_TAP_COEF_0 + 12,
    OV0_FOUR_TAP_COEF_0 + 16,
    OV0_VID_KEY_CLR_LOW,
    OV0_VID_KEY_CLR_HIGH,
    OV0_GRPH_KEY_CLR_LOW,
    OV0_GRPH_KEY_CLR_HIGH,
    OV0_KEY_CNTL,
    OV0_TEST,
    OV0_LIN_TRANS_A,
    OV0_LIN_TRANS_A + 4,
    OV0_LIN_TRANS_A + 8,
    OV0_LIN_TRANS_A + 12,
    OV0_LIN_TRANS_A + 16,
    OV0_LIN_TRANS_A + 20,
    OV0_GAMMA_0_F,
    OV0_GAMMA_0_F + 4,
    OV0_GAMMA_0_F + 8,
    OV0_GAMMA_0_F + 12,
    OV0_GAMMA_0_F + 16,
    OV0_GAMMA_0_F + 20,
    DISP_MERGE_CNTL,
    OV0_SCALE_CNTL,
    OV0_AUTO_FLIP_CNTRL,
};

typedef struct ovl {
    u32 v[O_N];
} ovl;

#define YX(y, x)     ((u32) (y) << 16 | (u32) (x))
#define VACC(a32, n) ((u32) (a32) << 15 | (u32) (n))       /* V_ACCUM_INIT: start x 32 (6.5), MAX_LN_IN_PER_LN_OUT */
#define HACC(i, f32) ((u32) (i) << 28 | (u32) (f32) << 15) /* H_ACCUM_INIT: PRESHIFT, fraction x 32 */
#define INC(p1, p23) ((u32) (p23) << 16 | (u32) (p1))      /* H_INC: 2.12 each */
#define VINC(x)      ((u32) (x) << 8)                      /* V_INC: 6.12 at [25:8] */
#define COEF(t0, t1, t2, t3) \
    (((u32) (t0) & 15) | ((u32) (t1) & 127) << 8 | ((u32) (t2) & 127) << 16 | ((u32) (t3) & 15) << 24)

/* OV0_LIN_TRANS_A..F sets: PROBE puts Cr, Y, Cb straight on R, G, B (coefficient 1.0 encodes the same in S3.11 and
   S3.8); GREY puts Y on all three; 7189 is the trace's set; LOWBITS uses only S3.11 low bits on R; ROTATE takes R
   from Y, G from Cb, B from Cr. */
static const u32 LT_PROBE[6]   = { 0, 0x10000000, 0x10000000, 0, 0x00001000, 0 };
static const u32 LT_GREY[6]    = { 0x10000000, 0, 0x10000000, 0, 0x10000000, 0 };
static const u32 LT_7189[6]    = { 0x12700000, 0x1946191a, 0x1270f9ca, 0xf31e0431, 0x12701ff2, 0x0000176f };
static const u32 LT_LOWBITS[6] = { 0x000e000e, 0x000e0320, 0x10000000, 0, 0x00001000, 0 };
static const u32 LT_ROTATE[6]  = { 0x10000000, 0, 0x00001000, 0, 0, 0x10000000 };
/* gamma segments: the resets (straight line), the 7189 trace's 1.1 set, the DDX's 2.2 set (gamma_curve_r100), and a
   set of the block's own whose 3C0h segment shows where it is based */
static const u32 G_RESET[6] = { 0x01000000, 0x01000020, 0x01000040, 0x01000080, 0x01000100, 0x01000100 };
static const u32 G_7189[6]  = { 0x01800000, 0x013c0030, 0x013c0057, 0x012300a5, 0x00ea0116, 0x00ea0116 };
static const u32 G_DDX22[6] = { 0x07ff0000, 0x06250100, 0x01e401c4, 0x01bd023d, 0x00790187, 0x00760188 };
static const u32 G_PROG[6]  = { 0x02000040, 0x00800100, 0x01000300, 0x01800080, 0x00800040, 0x00400100 };
/* taps: NEAR picks the left pixel up to phase 4/8 and the right one from 5/8 (by either pairing); TAPS differs in
   every phase, so the guide's pairing (5/8 COEF_1 swapped, 7/8 COEF_3 swapped) and a mirror (5/8 from COEF_3) part */
static const u32 CF_NEAR[5] = { 0x00002000, 0x00002000, 0x00002000, 0x00002000, 0x00002000 };
static const u32 CF_TAPS[5] = { COEF(0, 32, 0, 0), COEF(-1, 29, 5, -1), COEF(-2, 24, 12, -2), COEF(-1, 18, 16, -1),
                                COEF(-2, 18, 18, -2) };

/* ---- state ---- */

static int began;                                 /* begin() ran: the console is saved, the frame and sources drawn */
static u32 eof;                                   /* the SOFT_EOF_TOGGLE last written */
static u32 scr_kind = ~0u, scr_gen, scr_exp, ecp; /* the screen set: frame kind, CRTC_GEN_CNTL flags, DAC expand */
static u32 drawn    = ~0u;                        /* the frame kind FB0 holds */
static u32 post_fb;                               /* MC_FB_LOCATION as POST left it (FFFF0000h, a 4 GB window) */

static u32
rw(rr *r, u32 reg, u32 v)
{
    wr(r, reg, v);
    return rd(r, reg);
}

static u32
mc_off(rr *r, u32 off)
{
    return r->fb_mc - dba + off;
}

/* ---- the source surfaces (rregshots/ovl.py draws the same) ---- */

enum { K_PROBE,
       K_PAIRS,
       K_TAPSH,
       K_TAPSV,
       K_RAMP };

static void
yuv_at(u32 kind, u32 n, u32 x, u32 y, u8 *Y, u8 *U, u8 *V)
{
    u32 k = x >> 1;
    switch (kind) {
        case K_PROBE:
            *Y = (u8) (5 * x + 3 * y + 17 + 40 * n);
            *U = (u8) (11 * k + 7 * y + 40 + 30 * n);
            *V = (u8) (13 * k + 5 * y + 90 + 50 * n);
            return;
        case K_PAIRS:
            *Y = (u8) (10 * k + 3 * y + 17);
            *U = (u8) (7 * y + 40);
            *V = (u8) (5 * y + 90);
            return;
        case K_TAPSH:
            *Y = (u8) (16 + 48 * (x & 3));
            *U = *V = 128;
            return;
        case K_TAPSV:
            *Y = (u8) (16 + 48 * (y & 3));
            *U = *V = 128;
            return;
        default:
            *Y = (u8) x;
            *U = *V = 128;
            return;
    }
}

/* A VYUY422 surface (bytes Y0 U Y1 V a pixel pair; the pair's chroma from its first pixel). */
static void
draw_yuy2(rr *r, u32 off, u32 pitch, u32 w, u32 h, u32 kind, u32 n, int tiled)
{
    for (u32 y = 0; y < h; y++)
        for (u32 k = 0; k < w / 2; k++) {
            u8 y0, y1, u, v, u1, v1;
            yuv_at(kind, n, 2 * k, y, &y0, &u, &v);
            yuv_at(kind, n, 2 * k + 1, y, &y1, &u1, &v1);
            u32 o = tiled ? rr_tile_macro(pitch, 4 * k, y) : y * pitch + 4 * k;
            vwr32(r, off + o, y0 | (u32) u << 8 | (u32) y1 << 16 | (u32) v << 24);
        }
}

static u32
rgb_at(u32 x, u32 y)
{
    u32 R = (5 * x + 3 * y + 17) & 255, G = (7 * x + 2 * y + 60) & 255, B = (3 * x + 11 * y + 100) & 255;
    return (x * y & 255) << 24 | R << 16 | G << 8 | B;
}

static void
draw_sources(rr *r)
{
    for (u32 n = 0; n < 6; n++)
        draw_yuy2(r, SLOT(S_PROBE + n), 320, 160, 120, K_PROBE, n, 0);
    draw_yuy2(r, SLOT(S_PAIRS), 320, 160, 120, K_PAIRS, 0, 0);
    draw_yuy2(r, SLOT(S_TAPSH), 64, 32, 32, K_TAPSH, 0, 0);
    draw_yuy2(r, SLOT(S_TAPSV), 64, 32, 32, K_TAPSV, 0, 0);
    draw_yuy2(r, SLOT(S_RAMP), 512, 256, 16, K_RAMP, 0, 0);
    draw_yuy2(r, SLOT(S_TILED), 512, 160, 120, K_PROBE, 0, 1);
    for (u32 y = 0; y < 120; y++)
        for (u32 x = 0; x < 160; x++) {
            u32 c = rgb_at(x, y), R = c >> 16 & 255, G = c >> 8 & 255, B = c & 255;
            vwr32(r, SLOT(S_RGB32) + y * 640 + 4 * x, c);
            vwr16(r, SLOT(S_RGB565) + y * 320 + 2 * x, (u16) ((R >> 3) << 11 | (G >> 2) << 5 | B >> 3));
            vwr16(r, SLOT(S_RGB1555) + y * 320 + 2 * x, (u16) ((x & 1) << 15 | (R >> 3) << 10 | (G >> 3) << 5 | B >> 3));
            u8 Y, U, V;
            yuv_at(K_PROBE, 0, x, y, &Y, &U, &V);
            vwr8(r, SLOT(S_Y12) + y * 256 + x, Y);
            vwr8(r, SLOT(S_NVY) + y * 256 + x, Y);
        }
    /* chroma C(cx, cy): U = 11 cx + 7 cy + 40, V = 13 cx + 5 cy + 90; the two-plane surface carries U in both bytes,
       so the order of U and V in its pairs does not matter */
    for (u32 cy = 0; cy < 60; cy++)
        for (u32 cx = 0; cx < 80; cx++) {
            u8 U = (u8) (11 * cx + 7 * cy + 40), V = (u8) (13 * cx + 5 * cy + 90);
            vwr8(r, SLOT(S_UV12) + cy * 128 + cx, U);
            vwr8(r, SLOT(S_UV12) + UV12_V + cy * 128 + cx, V);
            vwr8(r, SLOT(S_NVUV) + cy * 256 + 2 * cx, U);
            vwr8(r, SLOT(S_NVUV) + cy * 256 + 2 * cx + 1, U);
        }
}

/* ---- the graphics frame ---- */

static int
in_kr(u32 x, u32 y)
{
    return x >= KR_X0 && x < KR_X1 && y >= KR_Y0 && y < KR_Y1;
}

/* 32 bpp: A (0 or FFh in 40-pixel stripes), R x, G y, B 80h, the key rectangle magenta; 16 bpp RGB565: R x & 31,
   G y & 63, B 10h, the rectangle white; 8 bpp: index (x + 7y) mod 250, the rectangle 252. */
static void
draw_bg(rr *r, u32 kind)
{
    for (u32 y = 0; y < 480; y++)
        for (u32 x = 0; x < 640; x += 4) {
            if (kind == BG32) {
                for (u32 i = 0; i < 4; i++) {
                    u32 a = ((x + i) / 40 & 1) ? 0xff000000u : 0;
                    vwr32(r, FB0 + (y * 640 + x + i) * 4,
                          a | (in_kr(x + i, y) ? 0xff00ffu : ((x + i) & 255) << 16 | (y & 255) << 8 | 0x80));
                }
            } else if (kind == BG16) {
                for (u32 i = 0; i < 4; i += 2) {
                    u32 p[2];
                    for (u32 j = 0; j < 2; j++)
                        p[j] = in_kr(x + i + j, y) ? 0xffff : ((x + i + j) & 31) << 11 | (y & 63) << 5 | 0x10;
                    vwr32(r, FB0 + (y * 640 + x + i) * 2, p[0] | p[1] << 16);
                }
            } else {
                u32 d = 0;
                for (u32 i = 0; i < 4; i++)
                    d |= (in_kr(x + i, y) ? 252u : (x + i + 7 * y) % 250) << (8 * i);
                vwr32(r, FB0 + y * 640 + x, d);
            }
        }
}

/* The screen: frame kind, extra CRTC_GEN_CNTL flags (double scan), DAC_EXPAND_MODE at 16 bpp. An identity palette at
   32 and 16 bpp; at 8 bpp entry i is (i, 3i + 64, 255 - i). */
static void
screen(rr *r, u32 kind, u32 flags, u32 expand)
{
    static const u32 fmt_of[3] = { 6, 4, 2 };
    if (kind == scr_kind && flags == scr_gen && expand == scr_exp)
        return;
    mode_set(r, &T640, fmt_of[kind], FB0, 640, flags);
    if (drawn != kind) {
        draw_bg(r, kind);
        drawn = kind;
    }
    if (expand)
        wr(r, DAC_CNTL, rd(r, DAC_CNTL) | DAC_EXPAND_MODE);
    wr8(r, PALETTE_INDEX, 0);
    for (u32 i = 0; i < 256; i++)
        wr(r, PALETTE_DATA, kind == BG8 ? i << 16 | ((3 * i + 64) & 255) << 8 | (255 - i) : i * 0x010101u);
    wait_frames(r, 2, 200);
    scr_kind = kind;
    scr_gen  = flags;
    scr_exp  = expand;
}

/* Linux r100_mc_program's FB window: video memory only (bus doc, MC_FB_LOCATION). */
static u32
fb_window(const rr *r)
{
    return ((r->fb_mc + r->vram_size - 1) & 0xffff0000u) | r->fb_mc >> 16;
}

/* The console saved, the FB window narrowed to video memory as Linux sets it, the sources drawn, the 32 bpp screen on:
   once, by the first case that shows the overlay. rreg-ov0-base-outside checks POST's 4 GB window apart. */
static void
begin(rr *r)
{
    if (began)
        return;
    began = 1;
    save_state(r, "ovl", "ovl-console");
    post_fb = rd(r, MC_FB_LOCATION);
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    wr(r, MC_FB_LOCATION, fb_window(r));
    draw_sources(r);
    screen(r, BG32, 0, 0);
}

/* ---- programming the scaler ---- */

/* OV0_LOCK (with extra bits), then LOCK_READBACK polled as the guide and the DDX do; the register as last read. */
static u32
ov_lock(rr *r, u32 extra)
{
    wr(r, OV0_REG_LOAD_CNTL, OV_LOCK | extra);
    u32 t0 = plat_ms(), v;
    while (!((v = rd(r, OV0_REG_LOAD_CNTL)) & OV_LOCK_READBACK) && plat_ms() - t0 < 100)
        ;
    return v;
}

/* OV0_AUTO_FLIP_CNTRL with SOFT_EOF_TOGGLE changed: a field submitted. */
static void
ov_flip(rr *r, u32 flip)
{
    eof ^= AF_EOF_TOGGLE;
    wr(r, OV0_AUTO_FLIP_CNTRL, (flip & ~AF_EOF_TOGGLE) | eof);
}

/* The whole set as the drivers write it: lock, the registers, OV0_SCALE_CNTL, a flip, unlock; two frames on. */
static void
ov_show(rr *r, const ovl *c)
{
    ov_lock(r, 0);
    for (u32 i = 0; i < O_FLIP; i++)
        wr(r, ov_reg[i], c->v[i]);
    ov_flip(r, c->v[O_FLIP]);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    wait_frames(r, 2, 200);
}

/* Logs the set the documented rules put on the screen, and the screen, then shoots it. */
static void
ov_shot(rr *r, const char *what, const ovl *c)
{
    for (u32 i = 0; i < O_N; i += 13) {
        char line[200];
        int  n = rr_sprintf(line, sizeof line, "ovregs %s %u", what, i / 13);
        for (u32 j = i; j < i + 13 && j < O_N; j++)
            n += rr_sprintf(line + n, (int) sizeof line - n, " %08x", c->v[j]);
        rr_note(r, "%s", line);
    }
    rr_note(r, "ovscr %s bg %u gen %08x expand %u ecp %u fb %08x tcl %u", what, scr_kind, scr_gen, scr_exp, ecp,
            r->fb_mc, (u32) r->tcl);
    shot(r, what);
}

/* The CRCs of two frames match. */
static int
crc_same(const u32 *a, const u32 *b)
{
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static void
set6(ovl *c, u32 first, const u32 *v)
{
    for (u32 i = 0; i < 6; i++)
        c->v[first + i] = v[i];
}

static void
win(ovl *c, u32 x, u32 y, u32 w, u32 h)
{
    c->v[O_START] = YX(y, x);
    c->v[O_END]   = YX(y + h - 1, x + w - 1);
}

/* The standard set: probe 0 (160x120 VYUY422) at 1:1 in a 160x120 window at (100, 80), 7189's scaler values (four-tap
   vertical, accumulators 3.0, OV0_PIPELINE_CNTL 8, DEINTERLACE_PATTERN 000AAAAAh), nearest taps, the PROBE transform,
   straight gamma, no key (GRAPHICS_KEY_FN true), DISP_MERGE_CNTL at reset. BUFn holds probe n. */
static void
cfg_std(rr *r, ovl *c)
{
    memset(c, 0, sizeof *c);
    win(c, 100, 80, 160, 120);
    c->v[O_PIPE]  = 8;
    c->v[O_VINC]  = VINC(0x1000);
    c->v[O_P1V]   = VACC(96, 2);
    c->v[O_P23V]  = VACC(96, 2);
    c->v[O_P1BL]  = 119u << 16 | 0xfff;
    c->v[O_P23BL] = 59u << 16 | 0x7ff;
    c->v[O_BASE]  = dba;
    for (u32 n = 0; n < 6; n++)
        c->v[O_BUF0 + n] = mc_off(r, SLOT(S_PROBE + n));
    c->v[O_PITCH0] = c->v[O_PITCH1] = 320;
    c->v[O_DEINT]                   = 0x000aaaaa;
    c->v[O_HINC]                    = INC(0x1000, 0x800);
    c->v[O_P1H]                     = HACC(3, 0);
    c->v[O_P23H]                    = HACC(3, 0);
    c->v[O_P1X]                     = 159;
    c->v[O_P2X] = c->v[O_P3X] = 79;
    for (u32 i = 0; i < 5; i++)
        c->v[O_COEF0 + i] = CF_NEAR[i];
    c->v[O_KEY] = 0x10;
    set6(c, O_LT0, LT_PROBE);
    set6(c, O_G0, G_RESET);
    c->v[O_MERGE] = 0xffff0000u;
    c->v[O_SCALE] = SC_OVERLAY_EN | SC_DOUBLE_BUF | SC_BURST(0x7f) | SC_FMT(FMT_VYUY422);
    c->v[O_FLIP]  = AF_PORT_SW;
}

/* A VYUY422 source of w x h at slot s in buffer 0. */
static void
src_yuy2(rr *r, ovl *c, u32 s, u32 w, u32 h, u32 pitch)
{
    c->v[O_BUF0]   = mc_off(r, SLOT(s));
    c->v[O_PITCH0] = c->v[O_PITCH1] = pitch;
    c->v[O_P1X]                     = w - 1;
    c->v[O_P2X] = c->v[O_P3X] = w / 2 - 1;
    c->v[O_P1BL]              = (h - 1) << 16 | 0xfff;
    c->v[O_P23BL]             = (h / 2 - 1) << 16 | 0x7ff;
    c->v[O_FLIP]              = AF_PORT_SW;
}

/* An RGB source (M6 RRG p. 2-240: P1 is G in RGB32 and all of RGB15/16, P23 R and B in RGB32; RGB15/16 do not take
   STEP_BY 0, so two-tap with start 2.0 there), LIN_TRANS_BYPASS set as the DDX sets it for RGB. */
static void
src_rgb(rr *r, ovl *c, u32 fmt)
{
    u32 s          = fmt == FMT_ARGB8888 ? S_RGB32 : fmt == FMT_RGB565 ? S_RGB565
                                                                       : S_RGB1555;
    c->v[O_BUF0]   = mc_off(r, SLOT(s));
    c->v[O_PITCH0] = c->v[O_PITCH1] = fmt == FMT_ARGB8888 ? 640 : 320;
    c->v[O_SCALE]                   = (c->v[O_SCALE] & ~SC_FMT_MASK) | SC_FMT(fmt) | SC_LIN_TRANS_BYPASS;
    c->v[O_HINC]                    = INC(0x1000, 0x1000);
    c->v[O_P23H]                    = c->v[O_P1H];
    c->v[O_P2X] = c->v[O_P3X] = 159;
    c->v[O_P23BL]             = 119u << 16 | 0x7ff;
    if (fmt != FMT_ARGB8888) {
        c->v[O_STEP] = 0x0101;
        c->v[O_P1V] = c->v[O_P23V] = VACC(64, 1);
    }
    c->v[O_FLIP] = AF_PORT_SW;
}

/* YUV12: Y in BUF0, U and V in BUF1 and BUF2 with PITCH1 (DDX: VIF_BUF0_PITCH_SEL on the chroma buffers). */
static void
src_yuv12(rr *r, ovl *c)
{
    c->v[O_SCALE]  = (c->v[O_SCALE] & ~SC_FMT_MASK) | SC_FMT(FMT_YUV12);
    c->v[O_BUF0]   = mc_off(r, SLOT(S_Y12));
    c->v[O_BUF1]   = mc_off(r, SLOT(S_UV12)) | 1;
    c->v[O_BUF2]   = mc_off(r, SLOT(S_UV12) + UV12_V) | 1;
    c->v[O_PITCH0] = 256;
    c->v[O_PITCH1] = 128;
    c->v[O_FLIP]   = AF_PORT_SW;
}

/* 32x32 tap sources: luma steps every pixel (TAPSH) or line (TAPSV), chroma flat. */
static void
src_taps(rr *r, ovl *c, int vertical)
{
    src_yuy2(r, c, vertical ? S_TAPSV : S_TAPSH, 32, 32, 64);
    for (u32 i = 0; i < 5; i++)
        c->v[O_COEF0 + i] = CF_TAPS[i];
    if (vertical) {
        c->v[O_VINC] = VINC(0x200);
        win(c, 100, 80, 32, 216);
    } else {
        c->v[O_HINC] = INC(0x200, 0x100);
        win(c, 100, 80, 216, 32);
    }
}

/* ---- the cases ---- */

static const struct {
    u16         reg;
    u32         v;
    const char *name;
} resets_t[] = {
    { OV0_Y_X_START,               0,           "OV0_Y_X_START"              },
    { OV0_Y_X_END,                 0,           "OV0_Y_X_END"                },
    { OV0_PIPELINE_CNTL,           8,           "OV0_PIPELINE_CNTL"          },
    { OV0_REG_LOAD_CNTL,           0,           "OV0_REG_LOAD_CNTL"          },
    { OV0_SCALE_CNTL,              0x807f0000u, "OV0_SCALE_CNTL"             },
    { OV0_V_INC,                   0,           "OV0_V_INC"                  },
    { OV0_P1_V_ACCUM_INIT,         1,           "OV0_P1_V_ACCUM_INIT"        },
    { OV0_P23_V_ACCUM_INIT,        1,           "OV0_P23_V_ACCUM_INIT"       },
    { OV0_P1_BLANK_LINES_AT_TOP,   0xfff,       "OV0_P1_BLANK_LINES_AT_TOP"  },
    { OV0_P23_BLANK_LINES_AT_TOP,  0x7ff,       "OV0_P23_BLANK_LINES_AT_TOP" },
    { OV0_BASE_ADDR,               0,           "OV0_BASE_ADDR"              },
    { OV0_VID_BUF0_BASE_ADRS,      0,           "OV0_VID_BUF0_BASE_ADRS"     },
    { OV0_VID_BUF0_BASE_ADRS + 4,  0,           "OV0_VID_BUF1_BASE_ADRS"     },
    { OV0_VID_BUF0_BASE_ADRS + 8,  0,           "OV0_VID_BUF2_BASE_ADRS"     },
    { OV0_VID_BUF0_BASE_ADRS + 12, 0,           "OV0_VID_BUF3_BASE_ADRS"     },
    { OV0_VID_BUF0_BASE_ADRS + 16, 0,           "OV0_VID_BUF4_BASE_ADRS"     },
    { OV0_VID_BUF0_BASE_ADRS + 20, 0,           "OV0_VID_BUF5_BASE_ADRS"     },
    { OV0_VID_BUF_PITCH0_VALUE,    0,           "OV0_VID_BUF_PITCH0_VALUE"   },
    { OV0_VID_BUF_PITCH1_VALUE,    0,           "OV0_VID_BUF_PITCH1_VALUE"   },
    { OV0_AUTO_FLIP_CNTRL,         0,           "OV0_AUTO_FLIP_CNTRL"        },
    { OV0_DEINTERLACE_PATTERN,     0,           "OV0_DEINTERLACE_PATTERN"    },
    { OV0_SUBMIT_HISTORY,          0,           "OV0_SUBMIT_HISTORY"         },
    { OV0_H_INC,                   0,           "OV0_H_INC"                  },
    { OV0_STEP_BY,                 0,           "OV0_STEP_BY"                },
    { OV0_P1_H_ACCUM_INIT,         0x20000000u, "OV0_P1_H_ACCUM_INIT"        },
    { OV0_P23_H_ACCUM_INIT,        0x20000000u, "OV0_P23_H_ACCUM_INIT"       },
    { OV0_P1_X_START_END,          0,           "OV0_P1_X_START_END"         },
    { OV0_P2_X_START_END,          0,           "OV0_P2_X_START_END"         },
    { OV0_P3_X_START_END,          0,           "OV0_P3_X_START_END"         },
    { OV0_FILTER_CNTL,             0,           "OV0_FILTER_CNTL"            },
    { OV0_FOUR_TAP_COEF_0,         0,           "OV0_FOUR_TAP_COEF_0"        },
    { OV0_FOUR_TAP_COEF_0 + 4,     0,           "OV0_FOUR_TAP_COEF_1"        },
    { OV0_FOUR_TAP_COEF_0 + 8,     0,           "OV0_FOUR_TAP_COEF_2"        },
    { OV0_FOUR_TAP_COEF_0 + 12,    0,           "OV0_FOUR_TAP_COEF_3"        },
    { OV0_FOUR_TAP_COEF_0 + 16,    0,           "OV0_FOUR_TAP_COEF_4"        },
    /* reset 8; both VBIOSes read 8 and write 108h (FORCE) at POST (traced, MM_INDEX 4DCh) */
    { OV0_FLAG_CNTRL,              0x108,       "OV0_FLAG_CNTRL"             },
    { OV0_SLICE_CNTL,              0,           "OV0_SLICE_CNTL"             },
    { OV0_VID_KEY_CLR_LOW,         0,           "OV0_VID_KEY_CLR_LOW"        },
    { OV0_VID_KEY_CLR_HIGH,        0,           "OV0_VID_KEY_CLR_HIGH"       },
    { OV0_GRPH_KEY_CLR_LOW,        0,           "OV0_GRPH_KEY_CLR_LOW"       },
    { OV0_GRPH_KEY_CLR_HIGH,       0,           "OV0_GRPH_KEY_CLR_HIGH"      },
    { OV0_KEY_CNTL,                0,           "OV0_KEY_CNTL"               },
    { OV0_TEST,                    0,           "OV0_TEST"                   },
    { OV0_LIN_TRANS_A,             0x12a00000u, "OV0_LIN_TRANS_A"            },
    { OV0_LIN_TRANS_A + 4,         0x1990190eu, "OV0_LIN_TRANS_B"            },
    { OV0_LIN_TRANS_A + 8,         0x12a0f9c0u, "OV0_LIN_TRANS_C"            },
    { OV0_LIN_TRANS_A + 12,        0xf3000442u, "OV0_LIN_TRANS_D"            },
    { OV0_LIN_TRANS_A + 16,        0x12a02040u, "OV0_LIN_TRANS_E"            },
    { OV0_LIN_TRANS_A + 20,        0x0000175fu, "OV0_LIN_TRANS_F"            },
    { OV0_GAMMA_0_F,               0x01000000u, "OV0_GAMMA_0_F"              },
    { OV0_GAMMA_0_F + 4,           0x01000020u, "OV0_GAMMA_10_1F"            },
    { OV0_GAMMA_0_F + 8,           0x01000040u, "OV0_GAMMA_20_3F"            },
    { OV0_GAMMA_0_F + 12,          0x01000080u, "OV0_GAMMA_40_7F"            },
    { OV0_GAMMA_0_F + 16,          0x01000100u, "OV0_GAMMA_380_3BF"          },
    { OV0_GAMMA_0_F + 20,          0x01000100u, "OV0_GAMMA_3C0_3FF"          },
    { DISP_MERGE_CNTL,             0xffff0000u, "DISP_MERGE_CNTL"            },
};
#define N_RESETS (sizeof(resets_t) / sizeof(resets_t[0]))

static void
resets(rr *r)
{
    if (!rr_case(r, "rreg-ov0-resets",
                 "M6 RRG pp. 2-143, 2-227 to 2-252: register defaults, the display doc's OV0 table (before any write "
                 "to the scaler in the run)"))
        return;
    for (u32 i = 0; i < N_RESETS; i++) {
        char what[64];
        rr_sprintf(what, sizeof what, "%s after POST", resets_t[i].name);
        rr_check(r, what, resets_t[i].v, rd(r, resets_t[i].reg));
    }
}

static void
lock(rr *r)
{
    if (!rr_case(r, "rreg-ov0-lock",
                 "M6 RRG p. 2-228: OV0_LOCK, LOCK_READBACK, VBLANK_DURING_LOCK (updated when the lock goes from 1 to "
                 "0); a locked vertical blank leaves the double-buffered set; 7189 trace"))
        return;
    begin(r);
    ovl c, n, w;
    cfg_std(r, &c);
    ov_show(r, &c);
    wait_line(r, 100);
    u32 rb = ov_lock(r, 0);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    u32 st = rd(r, OV0_REG_LOAD_CNTL);
    rr_check_mask(r, "LOCK_READBACK once locked", OV_LOCK_READBACK, OV_LOCK_READBACK, rb);
    rr_check_mask(r, "a lock inside one frame: VBLANK_DURING_LOCK 0, LOCK_READBACK 0 after it",
                  OV_VBLANK_DURING_LOCK | OV_LOCK_READBACK, 0, st);
    /* locked over vertical blanks with a double-buffered field changed: start 8.0, five lines further down */
    n          = c;
    n.v[O_P1V] = n.v[O_P23V] = VACC(256, 2);
    ov_lock(r, 0);
    wr(r, OV0_P1_V_ACCUM_INIT, n.v[O_P1V]);
    wr(r, OV0_P23_V_ACCUM_INIT, n.v[O_P23V]);
    wait_frames(r, 2, 200);
    st = rd(r, OV0_REG_LOAD_CNTL);
    rr_check_mask(r, "locked over vertical blanks: VBLANK_DURING_LOCK not yet 1 (updated at unlock)",
                  OV_VBLANK_DURING_LOCK, 0, st);
    ov_shot(r, "lock-held", &c);
    /* the window, not in the guide's double-buffered list, moved under the lock */
    n.v[O_START] += 40;
    n.v[O_END] += 40;
    wr(r, OV0_Y_X_START, n.v[O_START]);
    wr(r, OV0_Y_X_END, n.v[O_END]);
    w            = c;
    w.v[O_START] = n.v[O_START];
    w.v[O_END]   = n.v[O_END];
    ov_shot(r, "lock-win", &w);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    st = rd(r, OV0_REG_LOAD_CNTL);
    rr_check_mask(r, "unlocked after vertical blanks: VBLANK_DURING_LOCK 1", OV_VBLANK_DURING_LOCK,
                  OV_VBLANK_DURING_LOCK, st);
    wait_frames(r, 2, 200);
    ov_shot(r, "lock-free", &n);
    wait_line(r, 100);
    ov_lock(r, 0);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    rr_check_mask(r, "a second lock inside one frame: VBLANK_DURING_LOCK 0 again", OV_VBLANK_DURING_LOCK, 0,
                  rd(r, OV0_REG_LOAD_CNTL));
    rr_note(r, "lock-held, lock-free decided; lock-win INFO: the guide lists the window outside the double-buffered "
               "set, the display doc's model holds it under the lock (rregshots/ovl.py)");
}

static void
latch(rr *r)
{
    if (!rr_case(r, "rreg-ov0-latch",
                 "M6 RRG pp. 2-228, 2-230: with DOUBLE_BUFFER_REGS the listed fields go in at the start of a vertical "
                 "blank with LOCK clear; without it they are not double-buffered"))
        return;
    begin(r);
    ovl c, n, o, ol;
    cfg_std(r, &c);
    ov_show(r, &c);
    n          = c;
    n.v[O_P1V] = n.v[O_P23V] = VACC(256, 2);
    ov_lock(r, 0);
    wr(r, OV0_P1_V_ACCUM_INIT, n.v[O_P1V]);
    wr(r, OV0_P23_V_ACCUM_INIT, n.v[O_P23V]);
    wait_line(r, 100);
    wr(r, OV0_REG_LOAD_CNTL, 0); /* unlocked for a few lines, no vertical blank in them */
    wr(r, OV0_REG_LOAD_CNTL, OV_LOCK);
    wait_frames(r, 2, 200);
    ov_shot(r, "latch-held", &c);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    wait_frames(r, 2, 200);
    ov_shot(r, "latch-taken", &n);
    o = c;
    o.v[O_SCALE] &= ~SC_DOUBLE_BUF;
    wr(r, OV0_SCALE_CNTL, o.v[O_SCALE]);
    wr(r, OV0_P1_V_ACCUM_INIT, o.v[O_P1V]);
    wr(r, OV0_P23_V_ACCUM_INIT, o.v[O_P23V]);
    wait_frames(r, 2, 200);
    ov_shot(r, "latch-off", &o);
    ol          = o;
    ol.v[O_P1V] = ol.v[O_P23V] = VACC(256, 2);
    ov_lock(r, 0);
    wr(r, OV0_P1_V_ACCUM_INIT, ol.v[O_P1V]);
    wr(r, OV0_P23_V_ACCUM_INIT, ol.v[O_P23V]);
    ov_shot(r, "latch-off-locked", &ol);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    rr_note(r, "latch-held, latch-taken, latch-off decided; latch-off-locked INFO: the guide's lock holds the "
               "double-buffered update only, the display doc's model holds every write until unlock");
}

static void
flip(rr *r)
{
    if (!rr_case(r, "rreg-ov0-flip",
                 "M6 RRG pp. 2-228, 2-237, 2-240: a change of SOFT_EOF_TOGGLE submits SOFT_BUF_NUM, taken at the start "
                 "of a vertical blank with LOCK clear; FLIP_READBACK 0 until then; SUBMIT_HISTORY NEXT, CURR, PREV"))
        return;
    begin(r);
    ovl c, b;
    cfg_std(r, &c);
    ov_show(r, &c);
    wait_line(r, 100);
    ov_flip(r, AF_PORT_SW | 1);
    rr_check_mask(r, "FLIP_READBACK just after the toggle: 0", OV_FLIP_READBACK, 0, rd(r, OV0_REG_LOAD_CNTL));
    wait_frames(r, 2, 200);
    rr_check_mask(r, "FLIP_READBACK after the vertical blank: 1", OV_FLIP_READBACK, OV_FLIP_READBACK,
                  rd(r, OV0_REG_LOAD_CNTL));
    b           = c;
    b.v[O_FLIP] = AF_PORT_SW | 1;
    ov_shot(r, "flip-1", &b);
    for (u32 k = 2; k <= 3; k++) {
        ov_flip(r, AF_PORT_SW | k);
        wait_frames(r, 2, 200);
    }
    rr_check_mask(r, "OV0_SUBMIT_HISTORY after buffers 1, 2, 3: NEXT 3, CURR 2, PREV 1, all even", 0x00171717u,
                  0x00010203u, rd(r, OV0_SUBMIT_HISTORY));
    ov_lock(r, 0);
    ov_flip(r, AF_PORT_SW | 0);
    wait_frames(r, 2, 200);
    rr_check_mask(r, "a toggle under the lock: FLIP_READBACK still 0 over vertical blanks", OV_FLIP_READBACK, 0,
                  rd(r, OV0_REG_LOAD_CNTL));
    b.v[O_FLIP] = AF_PORT_SW | 3;
    ov_shot(r, "flip-locked", &b);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    wait_frames(r, 2, 200);
    rr_check_mask(r, "unlocked: the flip taken, FLIP_READBACK 1", OV_FLIP_READBACK, OV_FLIP_READBACK,
                  rd(r, OV0_REG_LOAD_CNTL));
    ov_shot(r, "flip-0", &c);
}

static void
window(rr *r)
{
    if (!rr_case(r, "rreg-ov0-window",
                 "M6 RRG p. 2-227: Y_X_START/END [12:0] X, [28:16] Y, END inclusive; PIPELINE_CNTL [3:0]; display "
                 "doc: x on screen = X_START + DISP_PIPE_DELAY - 8 (DDX: delay 0, x + 8; 7189: delay 8)"))
        return;
    begin(r);
    rr_check(r, "OV0_Y_X_START all ones", 0x1fff1fffu, rw(r, OV0_Y_X_START, ~0u));
    rr_check(r, "OV0_Y_X_END all ones", 0x1fff1fffu, rw(r, OV0_Y_X_END, ~0u));
    rr_check(r, "OV0_PIPELINE_CNTL all ones: DISP_PIPE_DELAY", 0xf, rw(r, OV0_PIPELINE_CNTL, ~0u));
    ovl c, d;
    cfg_std(r, &c);
    ov_show(r, &c);
    ov_shot(r, "win-base", &c);
    d           = c;
    d.v[O_PIPE] = 4;
    ov_show(r, &d);
    ov_shot(r, "win-delay4", &d);
    d = c;
    d.v[O_START] |= 0xe000e000u;
    d.v[O_END] |= 0xe000e000u;
    ov_show(r, &d);
    ov_shot(r, "win-mask", &d);
    d = c;
    win(&d, 560, 420, 160, 140);
    ov_show(r, &d);
    ov_shot(r, "win-edge", &d);
}

static void
enable(rr *r)
{
    if (!rr_case(r, "rreg-ov0-enable",
                 "M6 RRG p. 2-229: OVERLAY_EN, SOFT_RESET; display doc: the overlay shows while OVERLAY_EN is set, "
                 "SOFT_RESET clear and the window has lines"))
        return;
    begin(r);
    ovl c, d;
    cfg_std(r, &c);
    ov_show(r, &c);
    ov_shot(r, "en-on", &c);
    d = c;
    d.v[O_SCALE] &= ~SC_OVERLAY_EN;
    ov_show(r, &d);
    ov_shot(r, "en-off", &d);
    d = c;
    d.v[O_SCALE] |= SC_SOFT_RESET;
    ov_show(r, &d);
    ov_shot(r, "en-reset", &d);
    d          = c;
    d.v[O_END] = YX(79, 259);
    ov_show(r, &d);
    ov_shot(r, "en-nolines", &d);
}

static void
buffers(rr *r)
{
    if (!rr_case(r, "rreg-ov0-buffers",
                 "M6 RRG pp. 2-234 to 2-237: BASE_ADDR [21:0] hardwired 0; BUFn [26:4] address, bit 0 PITCH1; PITCHn "
                 "[19:4], [27:26] SKIP_LINES; buffer = BASE_ADDR [31:22] + (BUFn & 07FFFFF0h); SOFT_BUF_NUM 0 to 5"))
        return;
    begin(r);
    rr_check(r, "OV0_BASE_ADDR all ones: [21:0] read 0", 0xffc00000u, rw(r, OV0_BASE_ADDR, ~0u));
    u32 b = rw(r, OV0_VID_BUF0_BASE_ADRS, ~0u);
    rr_check_mask(r, "OV0_VID_BUF0_BASE_ADRS all ones: [26:4] and bit 0", 0x07fffff1u, 0x07fffff1u, b);
    rr_info(r, "OV0_VID_BUF0_BASE_ADRS all ones reads (bit 1 tiling, [31:27] reserved)", b);
    u32 p = rw(r, OV0_VID_BUF_PITCH0_VALUE, ~0u);
    rr_check_mask(r, "OV0_VID_BUF_PITCH0_VALUE all ones: [19:4] and [27:26]", 0x0c0ffff0u, 0x0c0ffff0u, p);
    rr_info(r, "OV0_VID_BUF_PITCH0_VALUE all ones reads", p);
    ovl c, d;
    cfg_std(r, &c);
    d           = c;
    d.v[O_BASE] = dba | 0xf00;
    d.v[O_BUF0] |= 0xc;
    ov_show(r, &d);
    ov_shot(r, "buf-mask", &d);
    d = c;
    d.v[O_BUF0] |= 1;
    d.v[O_PITCH0] = 0x100;
    d.v[O_PITCH1] = 0xf000000fu | 320;
    ov_show(r, &d);
    ov_shot(r, "buf-pitch1", &d);
    d           = c;
    d.v[O_FLIP] = AF_PORT_SW | 5;
    ov_show(r, &d);
    ov_shot(r, "buf-5", &d);
}

static void
base_outside(rr *r)
{
    if (!rr_case(r, "rreg-ov0-base-outside",
                 "M6 RRG p. 2-234: OV0_BASE_ADDR adds to every overlay request to the MC, so surfaces can sit outside "
                 "video memory; bus doc: MC addresses outside the FB and AGP windows reach memory through the PCI GART; "
                 "p. 2-26: AIC_TLB_ADDR/DATA show the last translation; POST's MC_FB_LOCATION FFFF0000h makes MC 0 to "
                 "FFFFFFFFh video memory from 0"))
        return;
    begin(r);
    volatile u32 *pt = (volatile u32 *) rr_sys_alloc(r, 4096);
    volatile u32 *pg = (volatile u32 *) rr_sys_alloc(r, 4096);
    if (!pt || !pg) {
        rr_skip(r, "no locked system memory");
        return;
    }
    for (u32 y = 0; y < 32; y++)
        for (u32 x = 0; x < 32; x++) {
            pg[y * 32 + x] = rgb_at(x, y);
            vwr32(r, SLOT(S_GART) + y * 128 + 4 * x, rgb_at(x, y));
        }
    pt[0] = rr_sys_bus(r, pg);
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    u32 fb = rd(r, MC_FB_LOCATION), cntl = rd(r, AIC_CNTL), ptb = rd(r, AIC_PT_BASE), lo = rd(r, AIC_LO_ADDR);
    u32 hi = rd(r, AIC_HI_ADDR);
    /* Linux r100_mc_program's FB window (begin set it), then r100_pci_gart_enable's order */
    wr(r, MC_FB_LOCATION, fb_window(r));
    wr(r, AIC_CNTL, cntl | 2);
    wr(r, AIC_LO_ADDR, GART_LO);
    wr(r, AIC_HI_ADDR, GART_LO);
    wr(r, AIC_PT_BASE, rr_sys_bus(r, pt));
    wr(r, AIC_CNTL, rd(r, AIC_CNTL) | 1);
    ovl c;
    cfg_std(r, &c);
    src_rgb(r, &c, FMT_ARGB8888);
    c.v[O_BASE]   = GART_LO;
    c.v[O_BUF0]   = 0;
    c.v[O_PITCH0] = c.v[O_PITCH1] = 128;
    c.v[O_P1X] = c.v[O_P2X] = c.v[O_P3X] = 31;
    c.v[O_P1BL]                          = 31u << 16 | 0xfff;
    c.v[O_P23BL]                         = 31u << 16 | 0x7ff;
    win(&c, 400, 300, 32, 32);
    ov_show(r, &c);
    ov_shot(r, "outside-gart", &c);
    rr_note(r, "page at bus %08x through the PCI GART at %08x; the AGP window is left out: on the 7200 it reaches "
               "memory through the chipset's GART, which no driver set up (as rreg-bus-agp-window)",
            rr_sys_bus(r, pg), GART_LO);
    /* The CP fetches from video memory here, so the overlay's fetch is the last the GART translates. */
    u32 tlb_addr = rd(r, AIC_TLB_ADDR), tlb_data = rd(r, AIC_TLB_DATA), gart[3], vram[3], none[3];
    crc_frame(r, gart);
    c.v[O_SCALE] &= ~SC_OVERLAY_EN;
    ov_show(r, &c);
    crc_frame(r, none);
    wr(r, AIC_CNTL, cntl);
    wr(r, AIC_PT_BASE, ptb);
    wr(r, AIC_LO_ADDR, lo);
    wr(r, AIC_HI_ADDR, hi);
    /* the same picture from video memory */
    c.v[O_BASE] = dba;
    c.v[O_BUF0] = mc_off(r, SLOT(S_GART));
    c.v[O_SCALE] |= SC_OVERLAY_EN;
    ov_show(r, &c);
    crc_frame(r, vram);
    c.v[O_SCALE] &= ~SC_OVERLAY_EN;
    ov_show(r, &c);
    rr_check_mask(r, "AIC_TLB_ADDR after the overlay's fetch: its GART page", 0xfffff000u, GART_LO, tlb_addr);
    rr_check(r, "AIC_TLB_DATA: the page's bus address", rr_sys_bus(r, pg), tlb_data);
    rr_note(r, "CRC 2CCh/D18h/D1Ch: GART %x/%x/%x, video memory %x/%x/%x, no overlay %x/%x/%x", gart[0], gart[1],
            gart[2], vram[0], vram[1], vram[2], none[0], none[1], none[2]);
    rr_check(r, "the overlay from the GART: the screen changes", 0, crc_same(gart, none));
    rr_check(r, "the same picture from video memory: the same screen", 1, crc_same(gart, vram));

    /* POST's window, FFFF0000h: MC 0 to FFFFFFFFh is video memory from 0 (bus doc), so OV0_BASE_ADDR 0 is VRAM 0 */
    u32 narrow[3], post[3];
    cfg_std(r, &c);
    ov_show(r, &c);
    crc_frame(r, narrow);
    wr(r, MC_FB_LOCATION, post_fb);
    ov_show(r, &c);
    rr_note(r, "MC_FB_LOCATION %08x (POST's), OV0_BASE_ADDR %08x", rd(r, MC_FB_LOCATION), c.v[O_BASE]);
    ov_shot(r, "base-post-window", &c);
    crc_frame(r, post);
    rr_check(r, "POST's window: the standard overlay as under the narrowed one", 1, crc_same(narrow, post));
    c.v[O_SCALE] &= ~SC_OVERLAY_EN;
    ov_show(r, &c);
    wr(r, MC_FB_LOCATION, fb);
}

static void
tiled(rr *r)
{
    if (!rr_case(r, "rreg-ov0-tiled",
                 "M6 RRG p. 2-236: PITCHn SKIP_LINES applies to tiled sources only; BUFn bit 1 reserved ('no overlay "
                 "tiling in this ASIC', an RV100-class part); DDX radeon_reg.h VIF_BUF0_TILE_ADRS"))
        return;
    begin(r);
    ovl c, d;
    cfg_std(r, &c);
    d             = c;
    d.v[O_PITCH0] = d.v[O_PITCH1] = 320 | 3u << 26;
    ov_show(r, &d);
    ov_shot(r, "skip-lines", &d);
    d             = c;
    d.v[O_BUF0]   = mc_off(r, SLOT(S_TILED)) | 2;
    d.v[O_PITCH0] = d.v[O_PITCH1] = 512;
    ov_show(r, &d);
    ov_shot(r, "tiled", &d);
    rr_note(r, "skip-lines decided; tiled INFO: the M6 guide has no overlay tiling and no source gives the R100's "
               "overlay tile layout (the frame holds probe 0 in the CRTC's macro tiles)");
}

static void
format_rgb(rr *r)
{
    if (!rr_case(r, "rreg-ov0-format-rgb",
                 "M6 RRG pp. 2-229, 2-240: SURFACE_FORMAT 3 aRGB1555, 4 RGB565, 6 aRGB8888; P1 G or RGB, P23 R and B; "
                 "RGB15/16 need STEP_BY above 0; DDX: LIN_TRANS_BYPASS for RGB sources"))
        return;
    begin(r);
    static const u32         fmts[3] = { FMT_ARGB8888, FMT_RGB565, FMT_ARGB1555 };
    static const char *const what[3] = { "rgb-32", "rgb-16", "rgb-15" };
    for (u32 i = 0; i < 3; i++) {
        ovl c;
        cfg_std(r, &c);
        src_rgb(r, &c, fmts[i]);
        ov_show(r, &c);
        ov_shot(r, what[i], &c);
    }
    rr_note(r, "rgb-15, rgb-16: the guide does not say how 5 and 6 bits widen; ovl.py takes zero fill to repeat");
}

static void
format_nv12(rr *r)
{
    if (!rr_case(r, "rreg-ov0-format-nv12",
                 "M6 RRG pp. 2-229, 2-234: SURFACE_FORMAT 13 two-plane YUV12 (a Y plane and an interleaved UV plane); "
                 "5 reserved"))
        return;
    begin(r);
    ovl c, d;
    cfg_std(r, &c);
    src_yuv12(r, &c);
    c.v[O_SCALE]  = (c.v[O_SCALE] & ~SC_FMT_MASK) | SC_FMT(FMT_YUV12_2P);
    c.v[O_BUF0]   = mc_off(r, SLOT(S_NVY));
    c.v[O_BUF1]   = mc_off(r, SLOT(S_NVUV)) | 1;
    c.v[O_BUF2]   = mc_off(r, SLOT(S_NVUV)) | 1;
    c.v[O_PITCH1] = 256;
    ov_show(r, &c);
    ov_shot(r, "nv12", &c);
    cfg_std(r, &d);
    d.v[O_SCALE] = (d.v[O_SCALE] & ~SC_FMT_MASK) | SC_FMT(5);
    ov_show(r, &d);
    ov_shot(r, "fmt-5", &d);
    rr_note(r, "nv12 decided (Y in BUF0, the UV plane in BUF1 and BUF2 with PITCH1; U = V in its pairs); fmt-5 INFO "
               "(reserved code)");
}

/* DEINT_PAT_PNTR after a field is submitted and a frame has started. */
static u32
deint_field(rr *r, u32 flip)
{
    ov_flip(r, flip);
    wait_frames(r, 3, 300);
    return rd(r, OV0_DEINTERLACE_PATTERN) >> 24 & 15;
}

/* Fields of buffer 0 then 1 (repeats: pattern 0), under directive pattern pat. */
static void
deint_two(rr *r, u32 pat)
{
    ov_lock(r, 0);
    wr(r, OV0_DEINTERLACE_PATTERN, pat);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    deint_field(r, AF_PORT_SW | 0);
    deint_field(r, AF_PORT_SW | 1);
}

static void
deinterlace(rr *r)
{
    if (!rr_case(r, "rreg-ov0-deinterlace",
                 "M6 RRG pp. 2-237 to 2-239: VID_PORT_SELECT 2 makes every field a repeat unless IGNORE_REPEAT_FIELD; "
                 "after a repeat the next field uses pattern 0; DEINT_PAT_PNTR, LEN_M1; directives 0 weave NEXT and "
                 "CURR, 2 bob NEXT, 3 bob CURR"))
        return;
    begin(r);
    ovl c, d;
    cfg_std(r, &c);
    c.v[O_DEINT] = 2u << 28 | 0x000aaaaa;
    ov_show(r, &c); /* a field of buffer 0, a repeat */
    wait_frames(r, 1, 100);
    static const u32 want[4] = { 0, 1, 2, 0 };
    for (u32 k = 0; k < 4; k++) {
        char what[96];
        rr_sprintf(what, sizeof what, "DEINT_PAT_PNTR, LEN_M1 2, field %u past a repeat with IGNORE_REPEAT_FIELD",
                   k + 1);
        rr_check(r, what, want[k], deint_field(r, AF_PORT_SW | AF_IGNORE_REPEAT | (k & 1)));
    }
    rr_info(r, "DEINT_PAT_PNTR for a repeat field (the guide: it shows with the current pattern)",
            deint_field(r, AF_PORT_SW | 0));
    rr_check(r, "DEINT_PAT_PNTR: the field after a repeat uses pattern 0", 0,
             deint_field(r, AF_PORT_SW | AF_IGNORE_REPEAT | 1));
    ov_lock(r, 0);
    wr(r, OV0_DEINTERLACE_PATTERN, 15u << 28 | 0x000aaaaa);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    u32 mx = 0;
    for (u32 k = 0; k < 12; k++) {
        u32 p = deint_field(r, AF_PORT_SW | AF_IGNORE_REPEAT | (k & 1));
        mx    = p > mx ? p : mx;
    }
    rr_info(r, "DEINT_PAT_PNTR highest over 12 fields with LEN_M1 15 (the guide: 9 cycles all ten)", mx);
    /* the directives on the screen: buffer 0 then 1 submitted, both repeats, so pattern 0 */
    deint_two(r, 0x000fffff);
    d            = c;
    d.v[O_DEINT] = 0x000fffff;
    d.v[O_FLIP]  = AF_PORT_SW | 0;
    ov_shot(r, "deint-bob-curr", &d);
    deint_two(r, 0x000aaaaa);
    d.v[O_DEINT] = 0x000aaaaa;
    d.v[O_FLIP]  = AF_PORT_SW | 1;
    ov_shot(r, "deint-bob-next", &d);
    deint_two(r, 0);
    d.v[O_DEINT] = 0;
    ov_shot(r, "deint-weave", &d);
    rr_note(r, "deint-bob-curr shows buffer 0, deint-bob-next buffer 1 (decided); deint-weave INFO (the weave of "
               "two even fields is not given)");
}

static void
hscale(rr *r)
{
    if (!rr_case(r, "rreg-ov0-hscale",
                 "M6 RRG pp. 2-240 to 2-243: H_INC 2.12, STEP_BY 2 even pixels, PREDWNSC 2:1, H_ACCUM_INIT, "
                 "X_START_END; display doc: x = fetch group's first pixel + acc - 3.0 + i x step; DDX radeon_video.c"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_HINC] = INC(0xc00, 0x600);
    win(&c, 100, 80, 213, 120);
    ov_show(r, &c);
    ov_shot(r, "hs-075", &c);
    cfg_std(r, &c);
    c.v[O_STEP] = 0x0102;
    c.v[O_HINC] = INC(0x1000, 0x1000);
    c.v[O_P1V] = c.v[O_P23V] = VACC(64, 2);
    win(&c, 100, 80, 80, 120);
    ov_show(r, &c);
    ov_shot(r, "hs-step2", &c);
    cfg_std(r, &c);
    src_yuy2(r, &c, S_PAIRS, 160, 120, 320);
    c.v[O_STEP] = 0x0111;
    c.v[O_HINC] = INC(0x1000, 0x1000);
    c.v[O_P1V] = c.v[O_P23V] = VACC(64, 2);
    win(&c, 100, 80, 80, 120);
    ov_show(r, &c);
    ov_shot(r, "hs-predwnsc", &c);
    cfg_std(r, &c);
    c.v[O_P1X] = 159 | 4u << 16;
    c.v[O_P2X] = c.v[O_P3X] = 79 | 2u << 16;
    c.v[O_P1H]              = HACC(4, 0);
    c.v[O_P23H]             = HACC(3, 16);
    win(&c, 100, 80, 150, 120);
    ov_show(r, &c);
    ov_shot(r, "hs-accum", &c);
    rr_note(r, "hs-predwnsc: luma equal in pixel pairs, so a 2:1 average and a 2:1 drop agree");
}

static void
ecp_div(rr *r)
{
    if (!rr_case(r, "rreg-ov0-ecp-div",
                 "M6 RRG p. 2-62 VCLK_ECP_CNTL ECP_DIV; display doc: one output a ECP clock, over 2^ECP_DIV screen "
                 "pixels; DDX radeon_video.c doubles H_INC at ECP_DIV 1"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    win(&c, 100, 80, 320, 120);
    u32 e = rr_pll_rd(r, VCLK_ECP_CNTL);
    rr_pll_wr(r, VCLK_ECP_CNTL, (e & ~0x300u) | 0x100u);
    rr_check_mask(r, "VCLK_ECP_CNTL ECP_DIV 1 reads back", 0x300, 0x100, rr_pll_rd(r, VCLK_ECP_CNTL));
    ecp = 1;
    ov_show(r, &c);
    ov_shot(r, "ecp-div1", &c);
    rr_pll_wr(r, VCLK_ECP_CNTL, e);
    ecp = 0;
}

static void
vscale(rr *r)
{
    if (!rr_case(r, "rreg-ov0-vscale",
                 "M6 RRG pp. 2-232, 2-233, 2-240: V_INC 6.12, V_ACCUM_INIT 6.5, STEP_BY 0 four-tap else two-tap; "
                 "display doc: line = acc - 3.0 (four-tap) or - 2.0 (two-tap) + o x V_INC, YUV12 chroma at V_INC / 2, "
                 "one step a scanned line (DDX: V_INC << 19 under double scan)"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_VINC] = VINC(0xc00);
    win(&c, 100, 80, 160, 160);
    ov_show(r, &c);
    ov_shot(r, "vs-075", &c);
    cfg_std(r, &c);
    c.v[O_STEP] = 0x0101;
    c.v[O_P1V] = c.v[O_P23V] = VACC(64, 2);
    c.v[O_VINC]              = VINC(0x800);
    win(&c, 100, 80, 160, 240);
    ov_show(r, &c);
    ov_shot(r, "vs-blend", &c);
    cfg_std(r, &c);
    src_yuv12(r, &c);
    c.v[O_VINC] = VINC(0x800);
    win(&c, 100, 80, 160, 240);
    ov_show(r, &c);
    ov_shot(r, "vs-yuv12", &c);
    screen(r, BG32, DBL_SCAN_EN, 0);
    cfg_std(r, &c);
    c.v[O_VINC] = VINC(0x800);
    win(&c, 100, 160, 160, 240);
    ov_show(r, &c);
    ov_shot(r, "vs-dblscan", &c);
    screen(r, BG32, 0, 0);
    rr_note(r, "vs-blend's two-tap blend rounding is open: ovl.py allows floor to ceiling; interlace not shot");
}

static void
blank_lines(rr *r)
{
    if (!rr_case(r, "rreg-ov0-blank-lines",
                 "M6 RRG p. 2-233: BLNK_LN_AT_TOP_M1 (signed, -1 for none) blank lines, ACTIVE_LINES_M1 + 1 lines of "
                 "the surface, then blank lines to the window's end (DVD letterbox borders)"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_P1BL]  = 59u << 16 | 9;
    c.v[O_P23BL] = 29u << 16 | 4;
    ov_show(r, &c);
    ov_shot(r, "blank-lines", &c);
    c.v[O_P23BL] = 0x7ff;
    ov_show(r, &c);
    ov_shot(r, "blank-lines-p23", &c);
    rr_note(r, "rows 0-9 and 70-119 of the window blank (one colour, open; the model shows Y 10h, Cb Cr 80h through the "
               "transform), rows 10-69 source lines 0-59; blank-lines-p23 is the same with P23 at the DDX's 7FFh for "
               "this packed source, which the model ignores, keeping the chroma on every P1 line");
}

static void
taps(rr *r)
{
    if (!rr_case(r, "rreg-ov0-taps",
                 "M6 RRG pp. 2-243 to 2-245, 2-248: FOUR_TAP_COEF_0..4 (taps 0 and 3 4-bit signed, 1 and 2 7-bit), "
                 "phases 1/8-3/8 and swapped 5/8-7/8; FILTER_CNTL hard-coded taps; NOROUNDUP; display doc: two-tap "
                 "blend 32 - 4f, 4f"))
        return;
    begin(r);
    rr_check(r, "OV0_FOUR_TAP_COEF_1 all ones: [3:0], [14:8], [22:16], [27:24]", 0x0f7f7f0fu,
             rw(r, OV0_FOUR_TAP_COEF_0 + 4, ~0u));
    rr_check_mask(r, "OV0_FILTER_CNTL all ones: bits 0-3", 0xf, 0xf, rw(r, OV0_FILTER_CNTL, ~0u));
    wr(r, OV0_FILTER_CNTL, 0);
    ovl c, d;
    cfg_std(r, &c);
    src_taps(r, &c, 0);
    ov_show(r, &c);
    ov_shot(r, "taps-h", &c);
    d             = c;
    d.v[O_FILTER] = 0xf;
    ov_show(r, &d);
    ov_shot(r, "taps-hc", &d);
    d           = c;
    d.v[O_TEST] = TEST_NOROUNDUP;
    ov_show(r, &d);
    ov_shot(r, "noroundup", &d);
    cfg_std(r, &c);
    src_taps(r, &c, 1);
    ov_show(r, &c);
    ov_shot(r, "taps-v", &c);
    d           = c;
    d.v[O_STEP] = 0x0101;
    d.v[O_P1V] = d.v[O_P23V] = VACC(64, 2);
    ov_show(r, &d);
    ov_shot(r, "taps-blend", &d);
    rr_note(r, "taps-h, taps-v: phases 5/8-7/8 by the guide's pairing; rounding open (floor to ceiling) but "
               "noroundup (floor); taps-hc INFO (the hard-coded set is not given); taps at the surface's edges open");
}

static void
pick_nearest(rr *r)
{
    if (!rr_case(r, "rreg-ov0-pick-nearest",
                 "M6 RRG p. 2-229: HORZ_PICK_NEAREST fixes H_ALPHA at 0, VERT_PICK_NEAREST V_ALPHA at 0"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    src_taps(r, &c, 0);
    c.v[O_SCALE] |= SC_HORZ_PICK;
    ov_show(r, &c);
    ov_shot(r, "pick-h", &c);
    cfg_std(r, &c);
    src_taps(r, &c, 1);
    c.v[O_SCALE] |= SC_VERT_PICK;
    ov_show(r, &c);
    ov_shot(r, "pick-v", &c);
}

static void
lin_trans(rr *r)
{
    if (!rr_case(r, "rreg-ov0-lin-trans",
                 "M6 RRG pp. 2-249, 2-250: LIN_TRANS_A..F S3.8 coefficients [31:20], [15:4], S11.1 offsets [12:0]; DDX "
                 "radeon_video.c: S3.11 at [31:17], [15:1] on the R100; display doc masks; 7189 trace values"))
        return;
    begin(r);
    for (u32 k = 0; k < 6; k++) {
        char what[96];
        u32  v = rw(r, OV0_LIN_TRANS_A + 4 * k, ~0u);
        rr_sprintf(what, sizeof what, "OV0_LIN_TRANS_%c all ones", 'A' + k);
        if (r->tcl)
            rr_check(r, what, (k & 1) ? 0xfffe1fffu : 0xfffefffeu, v);
        else {
            u32 m = (k & 1) ? 0xfff01fffu : 0xfff0fff0u;
            rr_check_mask(r, what, m, m, v);
            rr_info(r, what, v);
        }
    }
    ovl c;
    cfg_std(r, &c);
    set6(&c, O_LT0, LT_7189);
    ov_show(r, &c);
    ov_shot(r, "lt-7189", &c);
    cfg_std(r, &c);
    set6(&c, O_LT0, LT_LOWBITS);
    ov_show(r, &c);
    ov_shot(r, "lt-lowbits", &c);
    rr_note(r, "R100 S3.11, RV100 S3.8 (the low three bits dropped); the 10-bit to 8-bit rounding is open: ovl.py "
               "allows one step; on the RV100 the guide's reserved bits are INFO");
}

static void
swap_uv(rr *r)
{
    if (!rr_case(r, "rreg-ov0-swap-uv", "M6 RRG p. 2-248: OV0_TEST SWAP_UV swaps U and V"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_TEST] = TEST_SWAP_UV;
    ov_show(r, &c);
    ov_shot(r, "swap-uv", &c);
}

static void
signed_uv(rr *r)
{
    if (!rr_case(r, "rreg-ov0-signed-uv",
                 "M6 RRG p. 2-229: SIGNED_UV, chroma read as signed (Apple's format); display doc: two's complement, "
                 "as Apple's 'yuv2' stores it, each byte's top bit flipped ahead of the filters"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_SCALE] |= SC_SIGNED_UV;
    ov_show(r, &c);
    ov_shot(r, "signed-uv", &c);
    rr_note(r, "signed-uv decided as 'chroma read otherwise than unsigned'; the match to chroma ^ 80h, the model's "
               "two's complement, is INFO (nearest taps: the flip's place ahead of the filters does not show here)");
}

static void
bypass(rr *r)
{
    if (!rr_case(r, "rreg-ov0-bypass",
                 "M6 RRG pp. 2-231, 2-248: LIN_TRANS_BYPASS skips the colour conversion, any source; SWAP_UV also "
                 "swaps R and B in RGB modes; pp. 2-246, 2-247: the lanes Cr or red, Y or green, Cb or blue, keyed "
                 "before the transform and gamma; display doc: an RGB source through the transform as Cr red, Y green, "
                 "Cb blue, bypassed each lane on its own channel, gamma after the filters; DDX radeon_reg.h "
                 "DISP_MERGE_CNTL bit 9 LIN_TRANS_BYPASS"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    set6(&c, O_LT0, LT_7189);
    c.v[O_SCALE] |= SC_LIN_TRANS_BYPASS;
    ov_show(r, &c);
    ov_shot(r, "bypass-yuv", &c);
    cfg_std(r, &c);
    src_rgb(r, &c, FMT_ARGB8888);
    c.v[O_SCALE] &= ~SC_LIN_TRANS_BYPASS;
    set6(&c, O_LT0, LT_ROTATE);
    ov_show(r, &c);
    ov_shot(r, "bypass-rgb-off", &c);
    cfg_std(r, &c);
    src_rgb(r, &c, FMT_ARGB8888);
    c.v[O_TEST] = TEST_SWAP_UV;
    ov_show(r, &c);
    ov_shot(r, "bypass-rgb-swap", &c);
    cfg_std(r, &c);
    src_rgb(r, &c, FMT_ARGB8888);
    c.v[O_SCALE] &= ~SC_LIN_TRANS_BYPASS;
    set6(&c, O_LT0, LT_ROTATE);
    c.v[O_TEST] = TEST_SWAP_UV;
    ov_show(r, &c);
    ov_shot(r, "bypass-rgb-off-swap", &c);
    cfg_std(r, &c);
    src_rgb(r, &c, FMT_RGB565);
    c.v[O_VINC] = VINC(0x800);
    win(&c, 100, 80, 160, 240);
    set6(&c, O_G0, G_PROG);
    ov_show(r, &c);
    ov_shot(r, "bypass-rgb-gamma", &c);
    cfg_std(r, &c);
    set6(&c, O_LT0, LT_7189);
    c.v[O_MERGE] |= 0x200;
    ov_show(r, &c);
    ov_shot(r, "merge-bit9", &c);
    rr_note(r, "bypass-yuv, bypass-rgb-off decided as 'not the other path's picture' (the model: Cr, Y, Cb straight on "
               "R, G, B; the transform on G as Y, B as Cb, R as Cr); bypass-rgb-swap, bypass-rgb-off-swap decided (R "
               "and B swapped, bypassed and through ROTATE); bypass-rgb-gamma decided (RGB565 2:1 down the lines, the "
               "programmed segments on the filtered value); merge-bit9 INFO (the guide has no bit 9: closed, the DDX "
               "header's graphics transform)");
}

static void
gamma(rr *r)
{
    if (!rr_case(r, "rreg-ov0-gamma",
                 "M6 RRG pp. 2-229, 2-250 to 2-252: GAMMA_SEL curves on 80h-37Fh, six segments elsewhere; display doc: "
                 "out = add + offset / 2 + slope / 256 x (x - base), 3C0h segment based at 380h; DDX gamma_curve_r100; "
                 "7189 trace"))
        return;
    begin(r);
    static const u32         mask[6] = { 0x07ff01ffu, 0x07ff01ffu, 0x03ff03ffu, 0x01ff03ffu, 0x01ff01ffu, 0x01ff01ffu };
    static const char *const name[6] = { "0_F", "10_1F", "20_3F", "40_7F", "380_3BF", "3C0_3FF" };
    for (u32 k = 0; k < 6; k++) {
        char what[64];
        rr_sprintf(what, sizeof what, "OV0_GAMMA_%s all ones", name[k]);
        rr_check(r, what, mask[k], rw(r, OV0_GAMMA_0_F + 4 * k, ~0u));
    }
    static const u32         sel[3]  = { 2, 6, 0 };
    static const u32 *const  segs[3] = { G_7189, G_DDX22, G_PROG };
    static const char *const what[3] = { "gamma-sel2", "gamma-sel6", "gamma-prog" };
    for (u32 i = 0; i < 3; i++) {
        ovl c;
        cfg_std(r, &c);
        src_yuy2(r, &c, S_RAMP, 256, 16, 512);
        win(&c, 100, 80, 256, 16);
        set6(&c, O_LT0, LT_GREY);
        set6(&c, O_G0, segs[i]);
        c.v[O_SCALE] |= SC_GAMMA_SEL(sel[i]);
        ov_show(r, &c);
        ov_shot(r, what[i], &c);
    }
    rr_note(r, "a luma ramp through Y on R, G and B: the segments decided (one step of rounding), the GAMMA_SEL 2 "
               "and 6 curves INFO (the chip's curves are not documented), GAMMA_SEL 0's straight line decided");
}

static void
grph_key(rr *r)
{
    if (!rr_case(r, "rreg-ov0-grph-key",
                 "M6 RRG pp. 2-247, 2-248: GRPH_KEY_CLR_LOW/HIGH on 8-bit A, R, G, B after the DAC widens them, "
                 "GRAPHICS_KEY_FN 2 in range, 3 not; DDX radeon_video.c (8 bpp: the index in every channel); 7189"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_KEY]  = 0x20;
    c.v[O_GKLO] = 0x00ff00ffu;
    c.v[O_GKHI] = 0xffff00ffu;
    ov_show(r, &c);
    ov_shot(r, "gkey-in", &c);
    c.v[O_KEY] = 0x30;
    ov_show(r, &c);
    ov_shot(r, "gkey-out", &c);
    c.v[O_KEY]  = 0x20;
    c.v[O_GKLO] = 0x00800080u;
    c.v[O_GKHI] = 0xffbfff80u;
    ov_show(r, &c);
    ov_shot(r, "gkey-range", &c);
    c.v[O_GKLO] = 0x00f8fcf8u;
    c.v[O_GKHI] = 0xfff8fcf8u;
    screen(r, BG16, 0, 0);
    ov_show(r, &c);
    ov_shot(r, "gkey16-e0", &c);
    screen(r, BG16, 0, 1);
    ov_show(r, &c);
    ov_shot(r, "gkey16-e1", &c);
    c.v[O_GKLO] = 0x00fcfcfcu;
    c.v[O_GKHI] = 0xfffcfcfcu;
    screen(r, BG8, 0, 0);
    ov_show(r, &c);
    ov_shot(r, "gkey8", &c);
    screen(r, BG32, 0, 0);
    rr_note(r, "the key rectangle (%u-%u, %u-%u) is magenta at 32 bpp, white at 16 bpp (F8 FC F8 widened by zero "
               "fill, FF FF FF by repeat), index 252 at 8 bpp",
            KR_X0, KR_X1 - 1, KR_Y0, KR_Y1 - 1);
}

static void
vid_key(rr *r)
{
    if (!rr_case(r, "rreg-ov0-vid-key",
                 "M6 RRG pp. 2-246, 2-248: VID_KEY_CLR_LOW/HIGH on the source before the transform (Cb [9:0], Y "
                 "[19:10], Cr [29:20], 10 bits), VIDEO_KEY_FN 2 in range, 3 not; display doc: a lane is the 8-bit "
                 "value times four (the DDX's transform offsets), an RGB source's red, green, blue in the Cr, Y, Cb "
                 "lanes"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_KEY]  = 0x02;
    c.v[O_VKLO] = 0x00064000u; /* Y 400 (100 in 8 bits), Cb and Cr from 0 */
    c.v[O_VKHI] = 0x3ffc83ffu; /* Y 800 (200), Cb and Cr to 3FFh */
    ov_show(r, &c);
    ov_shot(r, "vkey-in", &c);
    c.v[O_KEY] = 0x03;
    ov_show(r, &c);
    ov_shot(r, "vkey-out", &c);
    cfg_std(r, &c);
    set6(&c, O_LT0, LT_GREY);
    c.v[O_KEY]  = 0x02;
    c.v[O_VKLO] = 400u << 20;            /* Cr 400 (100), Y and Cb from 0 */
    c.v[O_VKHI] = 720u << 20 | 0xfffffu; /* Cr 720 (180), Y and Cb to 3FFh */
    ov_show(r, &c);
    ov_shot(r, "vkey-cr", &c);
    cfg_std(r, &c);
    src_rgb(r, &c, FMT_ARGB8888);
    c.v[O_KEY]  = 0x02;
    c.v[O_VKLO] = 400u << 20; /* red 100 to 180 */
    c.v[O_VKHI] = 720u << 20 | 0xfffffu;
    ov_show(r, &c);
    ov_shot(r, "vkey-rgb", &c);
    rr_note(r, "vkey-cr keys Cr through GREY, which shows Y alone: a key after the transform would see no Cr; vkey-rgb "
               "keys an aRGB8888 source's red in the Cr lane; nearest taps, so the filtered pixel is the texel");
}

static void
key_mix(rr *r)
{
    if (!rr_case(r, "rreg-ov0-key-mix",
                 "M6 RRG p. 2-248: KEY_CNTL CMP_MIX 0 OR, 1 AND of the graphics and video key results; key functions 0 "
                 "false, 1 true"))
        return;
    begin(r);
    static const u32         key[3]  = { 0x121, 0x120, 0x021 };
    static const char *const what[3] = { "mix-and-1", "mix-and-0", "mix-or-1" };
    for (u32 i = 0; i < 3; i++) {
        ovl c;
        cfg_std(r, &c);
        c.v[O_KEY]  = key[i];
        c.v[O_GKLO] = 0x00ff00ffu;
        c.v[O_GKHI] = 0xffff00ffu;
        ov_show(r, &c);
        ov_shot(r, what[i], &c);
    }
}

static void
merge(rr *r)
{
    if (!rr_case(r, "rreg-ov0-merge",
                 "M6 RRG p. 2-143: DISP_MERGE_CNTL [1:0], 2, 3, 8, [23:16], [31:24]; key mode: graphics x GRPH_ALPHA "
                 "where the key is false, overlay x OV0_ALPHA where true (7189 writes FF000000h)"))
        return;
    begin(r);
    rr_check(r, "DISP_MERGE_CNTL all ones", 0xffff010fu, rw(r, DISP_MERGE_CNTL, ~0u));
    wr(r, DISP_MERGE_CNTL, 0xffff0000u);
    static const u32         m[2]    = { 0x80800000u, 0xff000000u };
    static const char *const what[2] = { "merge-alpha80", "merge-7189" };
    for (u32 i = 0; i < 2; i++) {
        ovl c;
        cfg_std(r, &c);
        c.v[O_KEY]   = 0x20;
        c.v[O_GKLO]  = 0x00ff00ffu;
        c.v[O_GKHI]  = 0xffff00ffu;
        c.v[O_MERGE] = m[i];
        ov_show(r, &c);
        ov_shot(r, what[i], &c);
    }
    rr_note(r, "merge-alpha80, merge-7189 INFO: the guide weights by the global alphas in key mode; 7189's FF000000h "
               "would then black out the desktop, which its trace does not suggest");
}

static void
merge_alpha(rr *r)
{
    if (!rr_case(r, "rreg-ov0-merge-alpha",
                 "M6 RRG p. 2-143: DISP_ALPHA_MODE 2 global (inside the window (1 - OV0_ALPHA) G + OV0_ALPHA O, outside "
                 "GRPH_ALPHA G), 1 per pixel (A G + (1 - A) O; INV 1 - A; PREMULT G + (1 - A) O)"))
        return;
    begin(r);
    static const u32         m[4]    = { 0x80ff0002u, 0xffff0001u, 0xffff0005u, 0xffff0009u };
    static const char *const what[4] = { "malpha-global", "malpha-pixel", "malpha-inv", "malpha-premult" };
    ovl                      c;
    for (u32 i = 0; i < 4; i++) {
        cfg_std(r, &c);
        c.v[O_MERGE] = m[i];
        ov_show(r, &c);
        ov_shot(r, what[i], &c);
    }
    cfg_std(r, &c);
    c.v[O_MERGE] = m[0];
    c.v[O_SCALE] &= ~SC_OVERLAY_EN;
    ov_show(r, &c);
    ov_shot(r, "malpha-global-off", &c);
    wr(r, DISP_MERGE_CNTL, 0xffff0000u);
    rr_note(r, "the frame's alpha is 0 or FFh in 40-pixel stripes; per-pixel modes decided inside the window, "
               "outside INFO; the global alpha's rounding open (one step); malpha-global-off: global mode with the "
               "overlay off, which the model shows as GRPH_ALPHA on every pixel (inferred)");
}

/* The subpicture registers and the fields they keep (pp. 2-265 to 2-273): the buffer offsets and pitches have bits
   [5:0] hardwired to 0. SUBPIC_PALETTE_DATA reads the entry SUBPIC_PALETTE_INDEX picks. */
static const struct {
    u16         reg;
    u32         fields;
    const char *name;
} subpic_fields[] = {
    { SUBPIC_CNTL,              0x00000733u, "SUBPIC_CNTL"              },
    { SUBPIC_DEFCOLCON,         0xffffffffu, "SUBPIC_DEFCOLCON"         },
    { SUBPIC_Y_X_START,         0x03ff03ffu, "SUBPIC_Y_X_START"         },
    { SUBPIC_Y_X_END,           0x03ff03ffu, "SUBPIC_Y_X_END"           },
    { SUBPIC_V_INC,             0x000ffff0u, "SUBPIC_V_INC"             },
    { SUBPIC_H_INC,             0x000ffff0u, "SUBPIC_H_INC"             },
    { SUBPIC_BUF0_OFFSET,       0xffffffc0u, "SUBPIC_BUF0_OFFSET"       },
    { SUBPIC_BUF1_OFFSET,       0xffffffc0u, "SUBPIC_BUF1_OFFSET"       },
    { SUBPIC_LC0_OFFSET,        0xffffffc0u, "SUBPIC_LC0_OFFSET"        },
    { SUBPIC_LC1_OFFSET,        0xffffffc0u, "SUBPIC_LC1_OFFSET"        },
    { SUBPIC_PITCH,             0x0fc00fc0u, "SUBPIC_PITCH"             },
    { SUBPIC_BTN_HLI_COLCON,    0xffffffffu, "SUBPIC_BTN_HLI_COLCON"    },
    { SUBPIC_BTN_HLI_Y_X_START, 0x03ff03ffu, "SUBPIC_BTN_HLI_Y_X_START" },
    { SUBPIC_BTN_HLI_Y_X_END,   0x03ff03ffu, "SUBPIC_BTN_HLI_Y_X_END"   },
    { SUBPIC_PALETTE_INDEX,     0x0000000fu, "SUBPIC_PALETTE_INDEX"     },
    { SUBPIC_H_ACCUM_INIT,      0x07fffff0u, "SUBPIC_H_ACCUM_INIT"      },
    { SUBPIC_V_ACCUM_INIT,      0x07fffff0u, "SUBPIC_V_ACCUM_INIT"      },
};
#define N_SUBPIC_FIELDS (sizeof subpic_fields / sizeof subpic_fields[0])

static void
subpic(rr *r)
{
    if (!rr_case(r, "rreg-ov0-subpic",
                 "M6 RRG pp. 2-265 to 2-273: SUBPIC_* resets 0 and their fields, the palette behind "
                 "SUBPIC_PALETTE_INDEX/_DATA, SUBPIC_ON, the colour and contrast fields; p. 2-248: OV0_TEST "
                 "SUBPIC_ONLY forces pure subpicture data"))
        return;
    for (u32 i = 0; i < N_SUBPIC_FIELDS; i++) {
        char what[64];
        rr_sprintf(what, sizeof what, "%s reset", subpic_fields[i].name);
        rr_check(r, what, 0, rd(r, subpic_fields[i].reg));
        rr_sprintf(what, sizeof what, "%s all ones: its fields", subpic_fields[i].name);
        rr_check(r, what, subpic_fields[i].fields, rw(r, subpic_fields[i].reg, ~0u));
    }
    wr(r, SUBPIC_PALETTE_INDEX, 3);
    wr(r, SUBPIC_PALETTE_DATA, 0xffd08040u);
    wr(r, SUBPIC_PALETTE_INDEX, 4);
    wr(r, SUBPIC_PALETTE_DATA, 0x00123456u);
    wr(r, SUBPIC_PALETTE_INDEX, 3);
    rr_check(r, "SUBPIC_PALETTE_DATA entry 3: SP_DATA [23:0]", 0x00d08040u, rd(r, SUBPIC_PALETTE_DATA));
    wr(r, SUBPIC_PALETTE_INDEX, 4);
    rr_check(r, "SUBPIC_PALETTE_DATA entry 4", 0x00123456u, rd(r, SUBPIC_PALETTE_DATA));
    for (u32 i = 0; i < N_SUBPIC_FIELDS; i++)
        wr(r, subpic_fields[i].reg, 0);

    /* The blend, by DAC CRC: the standard overlay with a subpicture of one pixel class over the whole window, at
       contrast 0 and 15. Where the pixels lie and how they scale does not matter here; the M6 guide gives no
       meaning to the contrast, and the DVD convention's (0 none of the subpicture, 15 all of it) is the one checked. */
    begin(r);
    ovl c;
    cfg_std(r, &c);
    ov_show(r, &c);
    for (u32 y = 0; y < 120; y++)
        for (u32 x = 0; x < SUBPIC_PITCH_B; x += 4)
            vwr32(r, SLOT(S_SUBPIC) + y * SUBPIC_PITCH_B + x, 0xaaaaaaaau); /* class 2 (EMPH_PIX1) */
    wr(r, SUBPIC_PALETTE_INDEX, 5);
    wr(r, SUBPIC_PALETTE_DATA, 0x00ff00ffu); /* Y FFh, Cr 0, Cb FFh */
    wr(r, SUBPIC_Y_X_START, 0);
    wr(r, SUBPIC_Y_X_END, YX(119, 159));
    wr(r, SUBPIC_V_INC, 0x10000);
    wr(r, SUBPIC_H_INC, 0x10000);
    wr(r, SUBPIC_BUF0_OFFSET, mc_off(r, SLOT(S_SUBPIC)));
    wr(r, SUBPIC_PITCH, SUBPIC_PITCH_B);
    u32 off[3], k0[3], k15[3];
    crc_frame(r, off);
    wr(r, SUBPIC_DEFCOLCON, 5u << 24);
    wr(r, SUBPIC_CNTL, SUBPIC_ON);
    wait_frames(r, 2, 200); /* in force from a vertical blank (p. 2-228) */
    crc_frame(r, k0);
    wr(r, SUBPIC_DEFCOLCON, 5u << 24 | 15u << 8);
    wait_frames(r, 2, 200);
    crc_frame(r, k15);
    rr_note(r, "CRC 2CCh/D18h/D1Ch: no subpicture %x/%x/%x, contrast 0 %x/%x/%x, contrast 15 %x/%x/%x", off[0], off[1],
            off[2], k0[0], k0[1], k0[2], k15[0], k15[1], k15[2]);
    rr_check(r, "SUBPIC_ON, class 2 at contrast 0: the screen as without it", 1, crc_same(off, k0));
    rr_check(r, "class 2 at contrast 15: the screen changes", 0, crc_same(off, k15));
    for (u32 i = 0; i < N_SUBPIC_FIELDS; i++)
        wr(r, subpic_fields[i].reg, 0);
    for (u32 e = 3; e <= 5; e++) {
        wr(r, SUBPIC_PALETTE_INDEX, e);
        wr(r, SUBPIC_PALETTE_DATA, 0);
    }
    wr(r, SUBPIC_PALETTE_INDEX, 0);

    c.v[O_TEST] = TEST_SUBPIC_ONLY;
    ov_show(r, &c);
    ov_shot(r, "subpic", &c);
    rr_note(r, "subpic decided as 'the video is not shown' (no subpicture is set up); the blend itself is not "
               "decided from a shot");
}

static void
storage(rr *r)
{
    if (!rr_case(r, "rreg-ov0-storage",
                 "M6 RRG pp. 2-229, 2-246, 2-248: OV0_TEST fields 1, 3, 5, 6, [13:12], [22:16]; FLAG_CNTRL [3:0], 8, "
                 "12, 13; SLICE_CNTL [6:0], 30 (R), 31; SCALE_CNTL storage bits; BANDWIDTH (26) read only"))
        return;
    u32 scale = rd(r, OV0_SCALE_CNTL), test = rd(r, OV0_TEST), flag = rd(r, OV0_FLAG_CNTRL);
    u32 slice = rd(r, OV0_SLICE_CNTL);
    u32 v     = rw(r, OV0_TEST, ~0u);
    rr_check_mask(r, "OV0_TEST all ones: its fields", 0x007f306au, 0x007f306au, v);
    rr_info(r, "OV0_TEST all ones reads", v);
    v = rw(r, OV0_FLAG_CNTRL, ~0u);
    rr_check_mask(r, "OV0_FLAG_CNTRL all ones: its fields", 0x0000310fu, 0x0000310fu, v);
    rr_info(r, "OV0_FLAG_CNTRL all ones reads", v);
    v = rw(r, OV0_SLICE_CNTL, ~0u);
    rr_check_mask(r, "OV0_SLICE_CNTL all ones: [6:0] and 31", 0x8000007fu, 0x8000007fu, v);
    rr_info(r, "OV0_SLICE_CNTL all ones reads (30 read only)", v);
    u32 w = SC_SOFT_RESET | SC_INT_EMU | SC_BANDWIDTH | SC_BURST(0x55) | SC_ADAPTIVE_DEINT | SC_NO_READ_BEHIND
        | SC_TEMPORAL_DEINT | SC_SMART_SWITCH | SC_DIS_LIMIT;
    wr(r, OV0_SCALE_CNTL, w);
    if (in_ext(r))
        wait_frames(r, 2, 200);
    v = rd(r, OV0_SCALE_CNTL);
    rr_check_mask(r, "OV0_SCALE_CNTL storage bits 1, 12, [22:16], 29, 31 read back", 0xa07f1002u, w & 0xa07f1002u, v);
    rr_check_mask(r, "OV0_SCALE_CNTL BANDWIDTH (26) written 1, overlay off: reads 0", SC_BANDWIDTH, 0, v);
    rr_info(r, "OV0_SCALE_CNTL DDX bits 13, 15, 27 written 1 read", v & (SC_TEMPORAL_DEINT | SC_SMART_SWITCH | SC_DIS_LIMIT));
    wr(r, OV0_SCALE_CNTL, scale);
    wr(r, OV0_TEST, test);
    wr(r, OV0_FLAG_CNTRL, flag);
    wr(r, OV0_SLICE_CNTL, slice);
}

static void
crtc_sel(rr *r)
{
    if (!rr_case(r, "rreg-ov0-crtc-sel",
                 "M6 RRG pp. 2-229, 2-252: OV0_CRTC_SEL 1 puts the overlay on the secondary CRTC2 path, placed by "
                 "OV1_Y_X_START/END; CRTC1 then shows none, and OV1_* do not move the overlay on CRTC1"))
        return;
    begin(r);
    ovl c;
    cfg_std(r, &c);
    c.v[O_SCALE] |= SC_CRTC_SEL;
    ov_show(r, &c);
    ov_shot(r, "crtc-sel1", &c);
    wr(r, OV1_Y_X_START, YX(300, 400));
    wr(r, OV1_Y_X_END, YX(419, 559));
    cfg_std(r, &c);
    ov_show(r, &c);
    ov_shot(r, "crtc-sel0-ov1", &c);
    wr(r, OV1_Y_X_START, 0);
    wr(r, OV1_Y_X_END, 0);
    if (r->tcl)
        rr_note(r, "the R100 has one CRTC; the guide (an RV100-class part) gives the rule for two");
}

static void
ov1_regs(rr *r)
{
    if (!rr_case(r, "rreg-ov1-regs",
                 "M6 RRG p. 2-252: OV1_Y_X_START, OV1_Y_X_END [12:0], [28:16]; OV1_PIPELINE_CNTL [3:0] reset 8 (the "
                 "display doc's table gives 0)"))
        return;
    static const u16         reg[3]   = { OV1_Y_X_START, OV1_Y_X_END, OV1_PIPELINE_CNTL };
    static const u32         reset[3] = { 0, 0, 8 }, ones[3] = { 0x1fff1fffu, 0x1fff1fffu, 0xf };
    static const char *const name[3] = { "OV1_Y_X_START", "OV1_Y_X_END", "OV1_PIPELINE_CNTL" };
    for (u32 k = 0; k < 3; k++) {
        char what[64], what2[64];
        rr_sprintf(what, sizeof what, "%s reset", name[k]);
        rr_sprintf(what2, sizeof what2, "%s all ones", name[k]);
        u32 v0 = rd(r, reg[k]), v1 = rw(r, reg[k], ~0u);
        if (r->tcl) {
            rr_info(r, what, v0);
            rr_info(r, what2, v1);
        } else {
            rr_check(r, what, reset[k], v0);
            rr_check(r, what2, ones[k], v1);
        }
        wr(r, reg[k], reset[k]);
    }
    if (r->tcl)
        rr_note(r, "INFO on the R100: no CRTC2, and the guide's OV1 registers are an RV100-class part's");
}

/* WAIT_UNTIL WAIT_OV0_FLIP and a scratch write from the ring; 1 if the write landed within ms. */
static int
ring_wait_flip(rr *r, u32 marker, u32 ms)
{
    wr(r, SCRATCH_REG0 + 8, 0);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_OV0_FLIP);
    rr_pkt0_one(r, SCRATCH_REG0 + 8, marker);
    rr_cp_kick(r);
    u32 t0 = plat_ms();
    while (rd(r, SCRATCH_REG0 + 8) != marker)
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
stall_gui(rr *r)
{
    if (!rr_case(r, "rreg-ov0-stall-gui",
                 "M6 RRG pp. 2-82, 2-228: STALL_GUI_UNTIL_FLIP set at lock and unlock: OV0_SURFACE_IS_FREE low at "
                 "unlock, high in the vertical blank that flips; WAIT_OV0_FLIP waits while it is low, not at all when "
                 "it is high"))
        return;
    begin(r);
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "the CP did not start");
        return;
    }
    ovl c;
    cfg_std(r, &c);
    ov_show(r, &c);
    int ok = ring_wait_flip(r, 0x5252f001u, 50);
    rr_check(r, "WAIT_OV0_FLIP with no stall asked for: the write behind it lands", 1, (u32) ok);
    if (!ok)
        cp_recover(r);
    wait_line(r, 100);
    ov_lock(r, OV_STALL_GUI);
    ov_flip(r, AF_PORT_SW | 1);
    wr(r, OV0_REG_LOAD_CNTL, OV_STALL_GUI);
    wr(r, GEN_INT_STATUS, INT_VBLANK);
    u32 l0 = crnt_vline(r);
    wr(r, SCRATCH_REG0 + 8, 0);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_OV0_FLIP);
    rr_pkt0_one(r, SCRATCH_REG0 + 8, 0x5252f002u);
    rr_cp_kick(r);
    hold(2);
    u32 early = rd(r, SCRATCH_REG0 + 8), vb_early = rd(r, GEN_INT_STATUS) & INT_VBLANK, l1 = crnt_vline(r);
    u32 t0 = plat_ms();
    while (rd(r, SCRATCH_REG0 + 8) != 0x5252f002u && plat_ms() - t0 < 100)
        ;
    u32 got = rd(r, SCRATCH_REG0 + 8), vb = rd(r, GEN_INT_STATUS) & INT_VBLANK, l2 = crnt_vline(r);
    rr_note(r, "unlocked on line %u; 2 ms on, line %u, scratch %x; scratch %x on line %u", l0, l1, early, got, l2);
    if (vb_early)
        rr_note(r, "a vertical blank came within the 2 ms: no early read");
    else
        rr_check(r, "with STALL_GUI_UNTIL_FLIP: the write behind WAIT_OV0_FLIP waits before the vertical blank", 0,
                 early);
    rr_check(r, "... lands after the vertical blank that takes the flip", 0x5252f002u, got);
    rr_check(r, "... only once the vertical blank came", INT_VBLANK, vb);
    ov_lock(r, 0);
    wr(r, OV0_REG_LOAD_CNTL, 0);
    if (got != 0x5252f002u)
        cp_recover(r);
}

/* The scaler back to its resets, the overlay off. */
static void
ov_reset(rr *r)
{
    ov_lock(r, 0);
    for (u32 i = 0; i < N_RESETS; i++)
        if (resets_t[i].reg != OV0_REG_LOAD_CNTL && resets_t[i].reg != OV0_SUBMIT_HISTORY)
            wr(r, resets_t[i].reg, resets_t[i].v);
    eof = 0;
    wr(r, OV0_REG_LOAD_CNTL, 0);
    wait_frames(r, 2, 200);
}

void
rr_cases_ovl(rr *r)
{
    resets(r); /* first: before any write to the scaler */
    lock(r);
    latch(r);
    flip(r);
    window(r);
    enable(r);
    buffers(r);
    base_outside(r);
    tiled(r);
    format_rgb(r);
    format_nv12(r);
    deinterlace(r);
    hscale(r);
    ecp_div(r);
    vscale(r);
    blank_lines(r);
    taps(r);
    pick_nearest(r);
    lin_trans(r);
    swap_uv(r);
    signed_uv(r);
    bypass(r);
    gamma(r);
    grph_key(r);
    vid_key(r);
    key_mix(r);
    merge(r);
    merge_alpha(r);
    subpic(r);
    storage(r);
    crtc_sel(r);
    ov1_regs(r);
    stall_gui(r); /* last: a CP left waiting is reset */
    if (began) {
        ov_reset(r);
        wr(r, MC_FB_LOCATION, post_fb);
        restore_state(r, "ovl", "ovl-console-back");
    }
}
