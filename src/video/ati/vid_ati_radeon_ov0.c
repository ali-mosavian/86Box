/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the OV0 video overlay.
 *
 *          The scaler is the Rage 128 Pro's (vid_ati_ov0.c) with wider
 *          fields [1]: its registers at 400h, their lock and
 *          double-buffered fields, the flips and the four-tap filters.
 *          This file gives the R100's fields and adds what is its own:
 *
 *          - OV0_BASE_ADDR, added to every buffer address [1], in the
 *            memory controller's space: Catalyst writes the frame
 *            buffer's start there and offsets into it (trace: E0000000h
 *            with MC_FB_LOCATION at E000h). Buffers outside video memory
 *            (the AGP aperture, the PCI GART) are read through the memory
 *            controller as the textures are (vid_ati_radeon_gfx3d.c),
 *            copied in once a frame: a change to them shows from the
 *            next frame. ATI's drivers and the DDX keep the overlay in
 *            video memory.
 *          - OV0_PIPELINE_CNTL's OV0_DISP_PIPE_DELAY, the window's
 *            position: the window starts DELAY - 8 pixels right of
 *            OV0_X_START. Catalyst leaves the reset value 8 and writes the
 *            window as it is; the DDX writes 0 and adds 8 [2].
 *          - The linear transform OV0_LIN_TRANS_A to _F, YCbCr to RGB in
 *            10-bit space: coefficients at [31:17] and [15:1], S3.11 on
 *            the R100, of which the RV100 keeps S3.8 ([31:20], [15:4]),
 *            and offsets at [12:0], S11.1 [1][2]. Its three lanes are
 *            "Cr or red", "Y or green" and "Cb or blue" (the video key's
 *            limits [1]): an RGB source goes through it too, its red as
 *            Cr, green as Y and blue as Cb, unless OV0_LIN_TRANS_BYPASS
 *            takes each lane straight to its channel, for any source [1];
 *            the DDX bypasses RGB sources only [2]. OV0_TEST's
 *            OV0_SWAP_UV swaps the Cb and Cr lanes, an RGB source's blue
 *            and red [1].
 *          - OV0_SIGNED_UV, "the signed UV source format needed by Apple"
 *            [1]: Cb and Cr two's complement, as Apple's 'yuv2' stores
 *            them, read with the top bit flipped ahead of the filters (the
 *            encoding and the place inferred). No PC driver sets it.
 *          - The gamma unit after the transform: OV0_GAMMA_SEL's curve
 *            with the programmable end segments OV0_GAMMA_0_F to
 *            _3C0_3FF [1], as gfx3d's overlay palette ramp, for RGB
 *            sources too, so after the filters: the guide's order is
 *            filter, key, transform, gamma [1]. Catalyst
 *            selects gamma 1.1 with the DDX's segments for it [3]; the
 *            DDX leaves it linear.
 *          - Range keys: OV0_GRPH_KEY_CLR_LOW and _HIGH on the frame's
 *            pixel after the DAC widens it to 8 bits a channel
 *            (DAC_EXPAND_MODE; a 1- or 4-bit alpha by repeat), each
 *            channel in range; OV0_KEY_CNTL's functions false, true, in
 *            range and not in range, and OV0_CMP_MIX's OR or AND [1]. At
 *            8 bpp and in aIndex 88 the index is each colour channel, as
 *            the DDX keys it at 8 bpp [2]. OV0_VID_KEY_CLR_LOW and _HIGH
 *            on the filtered pixel's lanes ahead of the transform, 10 bits
 *            each, the 8-bit value times four (the DDX's transform offsets
 *            [2]) [1]; OV0_SWAP_UV, which the guide does not place, swaps
 *            after them (inferred). Neither driver uses the video key.
 *          - OV0_P1_BLANK_LINES_AT_TOP and _P23_: blank source lines
 *            above and below the surface's, scaled with them [1], each
 *            the source's black, YCbCr or RGB (inferred).
 *          - DISP_MERGE_CNTL's merge [1]: key mode shows the overlay
 *            where the key mix is true; per-pixel alpha mode weighs the
 *            graphics over it by the frame's alpha (aRGB 1555, 4444,
 *            8888, aIndex 88; FFh in the others), inverted or
 *            premultiplied; global alpha mode weighs it over the graphics
 *            by OV0_ALPHA, and the graphics outside its window, all of
 *            them while it is off (inferred), by GRPH_ALPHA. The alpha
 *            modes do not key. DISP_RGB_OFFSET_EN lets the mixing pipe
 *            leave 0 to 1 for a YCbCr TV-out; an RGB output is clamped
 *            either way [1], so it shows nothing here.
 *          - The DVD subpicture unit at 540h to 588h (vid_ati_subpic.c),
 *            with its fields [1]: BTN_HLI_ON shows the button highlight,
 *            SP_BUF_SELECT fetches from SUBPIC_BUF1_OFFSET, palette
 *            entries hold Cb at [7:0] and Cr at [15:8]. Its registers go
 *            into force at a vertical blank with OV0_LOCK clear, as the
 *            scaler's do [1], and its buffers lie from OV0_BASE_ADDR on,
 *            the base the guide adds to all overlay requests [1].
 *            OV0_TEST's OV0_SUBPIC_ONLY shows "pure subpicture data"
 *            [1]: the model shows each pixel class at full contrast and
 *            leaves the video out.
 *
 *          Catalyst writes DISP_MERGE_CNTL FF000000h, a graphics alpha
 *          of 0 in key mode, which by the guide would blank graphics
 *          where the key is false [1]; its keyed overlays would then show
 *          black around the video. The model shows key mode as a plain
 *          key mix, the global alphas left out.
 *
 *          Not modelled: OV0_TEST's OV0_SUBPIC_ONLY and the subpicture on
 *          an RGB source; with BOX_VIDEO_TRACE set, the first use of each
 *          logs. OV0_CRTC_SEL 1 puts the overlay on CRTC2, in OV1's
 *          window: kept, not shown, as only CRTC1 is (by design).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: OV0_Y_X_START to
 *              OV0_TEST (pp. 2-227 to 2-248), OV0_LIN_TRANS_A to
 *              OV0_GAMMA_3C0_3FF (pp. 2-249 to 2-252), SUBPIC_CNTL to
 *              SUBPIC_V_ACCUM_INIT (pp. 2-265 to 2-273), DISP_MERGE_CNTL
 *              (pp. 2-143, 2-144), CRTC_GEN_CNTL (p. 2-209),
 *              VCLK_ECP_CNTL.
 *
 *          [2] xf86-video-ati 6.9.0, src/radeon_video.c (X.Org
 *              Foundation): RADEONResetVideo, RADEONSetTransform,
 *              RADEONSetColorKey, RADEONSetOverlayAlpha,
 *              RADEONDisplayVideo.
 *
 *          [3] xf86-video-ati 6.13.1, src/radeon_video.c (X.Org
 *              Foundation): gamma_curve_r100, RADEONSetOverlayGamma.
 *
 * Authors: Ali Mosavian.
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/plat_unused.h>
#include "vid_ati.h"
#include "vid_ati_radeon.h"

#define OV0_PIPELINE_CNTL  0x0408
#define OV0_BASE_ADDR      0x043c
#define OV0_VID_KEY_LOW    0x04e4
#define OV0_VID_KEY_HIGH   0x04e8
#define OV0_GRPH_KEY_LOW   0x04ec
#define OV0_GRPH_KEY_HIGH  0x04f0
#define OV0_TEST           0x04f8
#define OV0_LIN_TRANS_A    0x0d20 /* to _F at 0D34h */
#define OV0_GAMMA_0_F      0x0d40 /* to _3C0_3FF at 0D54h */
#define DISP_MERGE_CNTL    0x0d60
#define OV1_Y_X_START      0x0600
#define OV1_Y_X_END        0x0604
#define OV1_PIPELINE_CNTL  0x0608

#define DISP_PIPE_DELAY    0x0000000f /* OV0_PIPELINE_CNTL */
#define SIGNED_UV          0x00000010 /* OV0_SCALE_CNTL */
#define GAMMA_SEL          0x000000e0
#define CRTC_SEL           0x00004000
#define LIN_TRANS_BYPASS   0x10000000
#define VIDEO_KEY_FN       0x00000003 /* OV0_KEY_CNTL */
#define GRAPHICS_KEY_FN    0x00000030
#define GRAPHICS_KEY_SHIFT 4
#define CMP_MIX_AND        0x00000100
#define SUBPIC_ONLY        0x00000008 /* OV0_TEST */
#define SWAP_UV            0x00000020
#define DISP_ALPHA_MODE    0x00000003 /* DISP_MERGE_CNTL */
#define DISP_ALPHA_INV     0x00000004
#define DISP_ALPHA_PREMULT 0x00000008
#define GRPH_ALPHA_SHIFT   16
#define OV0_ALPHA_SHIFT    24
#define ALPHA_KEY          0 /* DISP_ALPHA_MODE's modes */
#define ALPHA_PER_PIXEL    1
#define ALPHA_GLOBAL       2
#define ECP_DIV_SHIFT      8          /* VCLK_ECP_CNTL [9:8] */
#define BTN_HLI_ON         0x00000002 /* SUBPIC_CNTL */
#define SP_BUF_SELECT      0x00000200

/* ------------------------------------------------------------------ */
/* The chip's fields.                                                  */
/* ------------------------------------------------------------------ */
/* The double-buffered fields [1] (OV0_SCALE_CNTL's OV0_DOUBLE_BUFFER_REGS):
   the scale steps and starts, the blank and active lines, the source's
   x start and end, the burst, the flip toggle and the deinterlace
   pattern. Unlike the Rage 128's list, the window is not on it. */
static const ati_ov0_field_t radeon_ov0_buffered[] = {
    { ATI_OV0_SCALE_CNTL,          0x007f8000              }, /* smart switch and burst */
    { ATI_OV0_V_INC,               0x03ffff00              },
    { ATI_OV0_P1_V_ACCUM_INIT,     0x03ff8003              },
    { ATI_OV0_P23_V_ACCUM_INIT,    0x01ff8003              },
    { ATI_OV0_P1_BLANK_LINES,      0x0fff0fff              },
    { ATI_OV0_P23_BLANK_LINES,     0x07ff07ff              },
    { ATI_OV0_AUTO_FLIP_CNTL,      ATI_OV0_SOFT_EOF_TOGGLE },
    { ATI_OV0_DEINTERLACE_PATTERN, 0xf00fffff              },
    { ATI_OV0_H_INC,               0x3fff3fff              },
    { ATI_OV0_STEP_BY,             0x00000707              },
    { ATI_OV0_P1_H_ACCUM_INIT,     0xf00f8000              },
    { ATI_OV0_P23_H_ACCUM_INIT,    0x700f8000              },
    { ATI_OV0_P1_X_START_END,      0x000f0fff              },
    { ATI_OV0_P2_X_START_END,      0x000f07ff              },
    { ATI_OV0_P3_X_START_END,      0x000f07ff              },
};

/* The block's registers not 0 at reset [1]. */
static const ati_ov0_field_t radeon_ov0_resets[] = {
    { OV0_PIPELINE_CNTL,        0x00000008 },
    { ATI_OV0_SCALE_CNTL,       0x807f0000 }, /* OV0_SOFT_RESET, the burst */
    { ATI_OV0_P1_V_ACCUM_INIT,  0x00000001 },
    { ATI_OV0_P23_V_ACCUM_INIT, 0x00000001 },
    { ATI_OV0_P1_BLANK_LINES,   0x00000fff },
    { ATI_OV0_P23_BLANK_LINES,  0x000007ff },
    { ATI_OV0_P1_H_ACCUM_INIT,  0x20000000 },
    { ATI_OV0_P23_H_ACCUM_INIT, 0x20000000 },
    { 0x04dc,                   0x00000008 }, /* OV0_FLAG_CNTRL */
};

/* The registers that keep only their fields [1]; the other bits read 0. */
static const ati_ov0_field_t radeon_ov0_fields[] = {
    { ATI_OV0_Y_X_START,            0x1fff1fff      },
    { ATI_OV0_Y_X_END,              0x1fff1fff      },
    { OV0_PIPELINE_CNTL,            DISP_PIPE_DELAY },
    { ATI_OV0_SCALE_CNTL,           0xfbffffff      }, /* OV0_BANDWIDTH (26) is status, 0 NORMAL */
    { OV0_BASE_ADDR,                0xffc00000      }, /* 4 MB aligned */
    { ATI_OV0_FOUR_TAP_COEF_0,      0x0f7f7f0f      }, /* the four taps */
    { ATI_OV0_FOUR_TAP_COEF_0 + 4,  0x0f7f7f0f      },
    { ATI_OV0_FOUR_TAP_COEF_0 + 8,  0x0f7f7f0f      },
    { ATI_OV0_FOUR_TAP_COEF_0 + 12, 0x0f7f7f0f      },
    { ATI_OV0_FOUR_TAP_COEF_0 + 16, 0x0f7f7f0f      },
};

static void radeon_ov0_update(void *priv);
static void radeon_ov0_flip_high(void *priv);

static const ati_ov0_chip_t radeon_ov0_chip = {
    .buffered       = radeon_ov0_buffered,
    .nbuffered      = sizeof(radeon_ov0_buffered) / sizeof(radeon_ov0_buffered[0]),
    .resets         = radeon_ov0_resets,
    .nresets        = sizeof(radeon_ov0_resets) / sizeof(radeon_ov0_resets[0]),
    .fields         = radeon_ov0_fields,
    .nfields        = sizeof(radeon_ov0_fields) / sizeof(radeon_ov0_fields[0]),
    .window         = 0x1fff1fff,
    .p1_end         = 0x0fff,
    .p23_end        = 0x07ff,
    .buf_addr       = 0x07fffff0,
    .pitch          = 0x000ffff0,
    .pix_expand     = 0,
    .flip_readback  = 0x00000010,
    .submit_history = 1,
    .packed_p23     = 1,
    .predownscale   = 1,
    .update         = radeon_ov0_update,
    .flip_high      = radeon_ov0_flip_high,
};

/* The subpicture registers' fields [1]; SUBPIC_DEFCOLCON and
   SUBPIC_BTN_HLI_COLCON keep every bit. SUBPIC_CNTL has SUBPIC_ON (0),
   BTN_HLI_ON (1), SP_HORZ_MODE and SP_VERT_MODE (4, 5), SP_ODD_FIELD (8),
   SP_BUF_SELECT (9) and SP_NO_R_EDGE_BLEND (10); the buffer offsets and
   pitches have bits [5:0] hardwired to 0. */
static const ati_ov0_field_t radeon_subpic_fields[] = {
    { ATI_SUBPIC_CNTL,              0x00000733 },
    { ATI_SUBPIC_Y_X_START,         0x03ff03ff },
    { ATI_SUBPIC_Y_X_END,           0x03ff03ff },
    { ATI_SUBPIC_V_INC,             0x000ffff0 },
    { ATI_SUBPIC_H_INC,             0x000ffff0 },
    { ATI_SUBPIC_BUF0_OFFSET,       0xffffffc0 },
    { ATI_SUBPIC_BUF1_OFFSET,       0xffffffc0 },
    { ATI_SUBPIC_LC0_OFFSET,        0xffffffc0 },
    { ATI_SUBPIC_LC1_OFFSET,        0xffffffc0 },
    { ATI_SUBPIC_PITCH,             0x0fc00fc0 }, /* SUBPIC_BUF_PITCH, SUBPIC_LC_PITCH */
    { ATI_SUBPIC_BTN_HLI_Y_X_START, 0x03ff03ff },
    { ATI_SUBPIC_BTN_HLI_Y_X_END,   0x03ff03ff },
    { ATI_SUBPIC_PALETTE_INDEX,     0x0000000f },
    { ATI_SUBPIC_PALETTE_DATA,      0x00ffffff },
    { ATI_SUBPIC_H_ACCUM_INIT,      0x07fffff0 },
    { ATI_SUBPIC_V_ACCUM_INIT,      0x07fffff0 },
};

static const ati_subpic_chip_t radeon_subpic_chip = {
    .fields     = radeon_subpic_fields,
    .nfields    = sizeof(radeon_subpic_fields) / sizeof(radeon_subpic_fields[0]),
    .hli_on     = BTN_HLI_ON,
    .buf_select = SP_BUF_SELECT,
    .pitch      = 0x00000fff,
    .cb_low     = 1,
};

static uint32_t
stored(const radeon_t *dev, uint32_t off)
{
    return ati_regs_stored(&dev->regs, off);
}

static uint32_t
active(const radeon_t *dev, uint32_t off)
{
    return dev->ov0.active[ATI_OV0_REG(off)];
}

/* A setting the model does not show, logged once with BOX_VIDEO_TRACE. */
static void
unmodelled(const radeon_t *dev, unsigned int what, const char *name, uint32_t val)
{
    static unsigned int noted;

    if (dev->trace.on && !(noted & (1u << what))) {
        noted |= 1u << what;
        pclog("RADEON OV0: %s %08x not modelled\n", name, val);
    }
}

/* The window x of OV0_X_START 0. */
static int
x_delay(const radeon_t *dev)
{
    return (int) (active(dev, OV0_PIPELINE_CNTL) & DISP_PIPE_DELAY) - 8;
}

/* The window in force, for the svga core, which draws the lines it
   covers. */
static void
radeon_ov0_update(void *priv)
{
    radeon_t        *dev  = (radeon_t *) priv;
    svga_t          *svga = &dev->svga;
    ati_ov0_window_t w;

    svga->overlay.ena       = ati_ov0_window(&dev->ov0, x_delay(dev), &w);
    svga->overlay.x         = w.x;
    svga->overlay.y         = w.y;
    svga->overlay.xoff      = 0;
    svga->overlay.yoff      = 0;
    svga->overlay.cur_ysize = w.lines;
}

/* OV0_SURFACE_IS_FREE went high: a CP stream WAIT_OV0_FLIP held goes
   on. */
static void
radeon_ov0_flip_high(void *priv)
{
    radeon_cp_wait_check((radeon_t *) priv);
}

/* ------------------------------------------------------------------ */
/* Colour and keys.                                                    */
/* ------------------------------------------------------------------ */
/* A coefficient field of OV0_LIN_TRANS, [31:17] or [15:1] at shift: S3.11,
   the chip's bits of it kept. */
static int32_t
lin_coef(const radeon_t *dev, uint32_t reg, unsigned int shift)
{
    const uint32_t keep = 0x7fffu & ~((1u << (15 - dev->chip->ov0_coef)) - 1);

    return (int32_t) (((reg >> shift) & keep) ^ 0x4000) - 0x4000;
}

/* OV0_LIN_TRANS_BYPASS's transform as OV0_LIN_TRANS_A to _F would hold
   it: each lane at 1.0 on its own channel, Cr or red on red, Y or green
   on green, Cb or blue on blue (the lanes the video key names [1]), no
   offsets. */
static const uint32_t lin_trans_lanes[6] = { 0, 0x10000000, 0x10000000, 0, 0x00001000, 0 };

/* Register k of OV0_LIN_TRANS_A to _F as the transform in force has it:
   the lane identity under OV0_LIN_TRANS_BYPASS, for any source [1]. */
static uint32_t
lin_reg(const radeon_t *dev, uint32_t scale, int k)
{
    return (scale & LIN_TRANS_BYPASS) ? lin_trans_lanes[k] : stored(dev, OV0_LIN_TRANS_A + 4 * k);
}

/* The transform as gfx3d's matrix on 8-bit Y, Cb and Cr, or an RGB
   source's green, blue and red in their lanes (rgb_matrix). The unit
   works in 10-bit space, each input four times the 8-bit one, the output
   four times the 8-bit one too, so a coefficient carries over and an S11.1
   offset o adds o / 8 [1]. Its offsets fold in the inputs' biases: the
   DDX gives them as the black level less each coefficient times 64 for Y
   and 512 for Cb and Cr [2]. OV0_SWAP_UV swaps the Cb and Cr lanes, "and
   also the R and B components in RGB modes" [1]. */
static void
lin_trans(const radeon_t *dev, uint32_t scale, gfx3d_yuv_matrix_t *m)
{
    const int swap = !!(active(dev, OV0_TEST) & SWAP_UV);

    for (int c = 0; c < 3; c++) {
        const uint32_t a   = lin_reg(dev, scale, 2 * c);
        const uint32_t b   = lin_reg(dev, scale, 2 * c + 1);
        const int32_t  off = (int32_t) ((b & 0x1fff) ^ 0x1000) - 0x1000;

        m->coef[c][0]        = lin_coef(dev, a, 17);
        m->coef[c][1 + swap] = lin_coef(dev, a, 1);
        m->coef[c][2 - swap] = lin_coef(dev, b, 17);
        m->offset[c]         = off * 256;
    }
    m->shift = 11;
}

/* The gamma unit, on the transform's 10-bit output [1]: inputs 80h to 37Fh
   on OV0_GAMMA_SEL's hard-coded curve, the rest on six programmable
   segments, each an offset at its base input and a slope. Offsets are 8.1
   or 9.1 at [9:0], the top two segments' with 300h added; slopes are x.8
   at [26:16]; the register file keeps each field's bits. OV0_GAMMA_3C0_3FF's
   offset is at 380h, as OV0_GAMMA_380_3BF's is: the reset values are the
   identity that way, and the DDX's curves run on through it [3]. */
typedef struct gamma_segment_t {
    uint16_t start; /* its first input */
    uint16_t base;  /* the input its offset is at */
    uint16_t add;   /* what the chip adds to its offset */
} gamma_segment_t;

static const gamma_segment_t gamma_segments[6] = {
    { 0x000, 0x000, 0     },
    { 0x010, 0x010, 0     },
    { 0x020, 0x020, 0     },
    { 0x040, 0x040, 0     },
    { 0x380, 0x380, 0x300 },
    { 0x3c0, 0x380, 0x300 },
};

#define GAMMA_CURVE_START 0x080
#define GAMMA_CURVE_END   0x380

/* OV0_GAMMA_SEL's curves [1], 1023 (x / 1023) ^ (1 / gamma): the DDX's end
   segments for each continue them [3]. The chip's own table is not
   documented. */
static const double gamma_sel[8] = { 1.0, 0.85, 1.1, 1.2, 1.45, 1.7, 2.2, 2.5 };

/* The unit's output at 10-bit input x, in 512ths. */
static uint32_t
gamma_out(const uint32_t *segment, double gamma, unsigned int x)
{
    unsigned int s = 5;

    if ((x >= GAMMA_CURVE_START) && (x < GAMMA_CURVE_END))
        return (uint32_t) lround(1023.0 * pow(x / 1023.0, 1.0 / gamma) * 512.0);
    while (gamma_segments[s].start > x)
        s--;
    return ((gamma_segments[s].add * 2u + (segment[s] & 0x3ff)) << 8)
        + ((segment[s] >> 16) & 0x7ff) * (x - gamma_segments[s].base) * 2u;
}

/* The gamma unit as a ramp on gfx3d's 8-bit channels, whose 10-bit value
   is four times theirs, as the transform's is: built when its registers
   change. NULL when it gives every channel back. */
static const uint32_t *
gamma_ramp(radeon_t *dev, uint32_t scale)
{
    uint32_t regs[7];
    double   gamma;

    regs[0] = scale & GAMMA_SEL;
    for (int s = 0; s < 6; s++)
        regs[1 + s] = stored(dev, OV0_GAMMA_0_F + 4 * s);
    if (!dev->ov0_gamma.built || memcmp(regs, dev->ov0_gamma.regs, sizeof(regs))) {
        memcpy(dev->ov0_gamma.regs, regs, sizeof(regs));
        dev->ov0_gamma.built  = 1;
        dev->ov0_gamma.linear = 1;
        gamma                 = gamma_sel[regs[0] >> 5];
        for (unsigned int c = 0; c < 256; c++) {
            const uint32_t v = MIN((gamma_out(&regs[1], gamma, c * 4) + 1024) >> 11, 255);

            dev->ov0_gamma.ramp[c] = v * 0x010101;
            dev->ov0_gamma.linear &= (v == c);
        }
    }
    return dev->ov0_gamma.linear ? NULL : dev->ov0_gamma.ramp;
}

/* A frame pixel's channel of bits bits, at shift in the pixel. */
typedef struct channel_t {
    unsigned int shift;
    unsigned int bits;
} channel_t;

/* An n-bit channel at 8 bits as the DAC widens it: its top bits again
   below it, or zeros; one bit is 0 or FFh. */
static unsigned int
widen8(unsigned int c, unsigned int n, gfx3d_widen_t widen)
{
    unsigned int v = 0;

    if ((n >= 8) || !n)
        return c;
    if (n == 1)
        return c ? 0xff : 0;
    if (widen == GFX3D_WIDEN_ZERO)
        return c << (8 - n);
    for (int s = 8 - (int) n; s > -(int) n; s -= (int) n)
        v |= (s >= 0) ? (c << s) : (c >> -s);
    return v & 0xff;
}

/* The channel values whose widened value is in low to high: lo to hi. 0
   when none is. */
static int
channel_range(unsigned int n, gfx3d_widen_t widen, unsigned int low, unsigned int high, unsigned int *lo, unsigned int *hi)
{
    const unsigned int s = 8 - n;
    unsigned int       l = low >> s;
    int                h = (int) (high >> s);

    if (widen8(l, n, widen) < low)
        l++;
    if (widen8((unsigned int) h, n, widen) > high)
        h--;
    *lo = l;
    *hi = (unsigned int) h;
    return (h >= 0) && (l <= (unsigned int) h) && (l < (1u << n));
}

/* The frame formats' channels the keyer compares [1]: alpha, red, green
   and blue, none where bits is 0. An index stands in every colour
   channel, as the DDX keys it at 8 bpp [2]. */
typedef struct key_channels_t {
    gfx3d_format_t format;
    channel_t      ch[4];
} key_channels_t;

static const key_channels_t key_channels[] = {
    { GFX3D_FMT_CI8,      { { 0, 0 }, { 0, 8 }, { 0, 8 }, { 0, 8 } }   },
    { GFX3D_FMT_AI88,     { { 8, 8 }, { 0, 8 }, { 0, 8 }, { 0, 8 } }   },
    { GFX3D_FMT_ARGB1555, { { 15, 1 }, { 10, 5 }, { 5, 5 }, { 0, 5 } } },
    { GFX3D_FMT_ARGB4444, { { 12, 4 }, { 8, 4 }, { 4, 4 }, { 0, 4 } }  },
    { GFX3D_FMT_RGB565,   { { 0, 0 }, { 11, 5 }, { 5, 6 }, { 0, 5 } }  },
    { GFX3D_FMT_RGB888,   { { 0, 0 }, { 16, 8 }, { 8, 8 }, { 0, 8 } }  },
    { GFX3D_FMT_ARGB8888, { { 24, 8 }, { 16, 8 }, { 8, 8 }, { 0, 8 } } },
};

/* OV0_GRPH_KEY_CLR_LOW and _HIGH, 8-bit ARGB limits on the widened pixel
   [1], as a range key on the stored pixel of the frame's format: each
   channel's lowest and highest value that widens into its limits. Every
   channel is in range just where every widened one is, since widening
   keeps the order. The colour channels widen as DAC_EXPAND_MODE says, a
   1- or 4-bit alpha by repeat [1]; a pixel with no alpha has the full
   one, FFh. An index takes the range its channels share. 0 when no pixel
   is in range. */
static int
graphics_range(gfx3d_format_t format, gfx3d_widen_t widen, uint32_t low, uint32_t high, gfx3d_color_key_t *key)
{
    const channel_t *ch  = NULL;
    uint32_t         set = 0;
    unsigned int     lo;
    unsigned int     hi;

    key->mode   = GFX3D_KEY_RANGE;
    key->format = format;
    key->low = key->high = 0;
    for (size_t f = 0; f < (sizeof(key_channels) / sizeof(key_channels[0])); f++) {
        if (key_channels[f].format == format)
            ch = key_channels[f].ch;
    }
    if (!ch || (!ch[0].bits && ((high >> 24) < 0xff)))
        return 0;
    for (int c = 0; c < 4; c++) {
        const uint32_t field = ((1u << ch[c].bits) - 1) << ch[c].shift;

        if (!ch[c].bits)
            continue;
        if (!channel_range(ch[c].bits, c ? widen : GFX3D_WIDEN_REPEAT, (low >> (24 - 8 * c)) & 0xff,
                           (high >> (24 - 8 * c)) & 0xff, &lo, &hi))
            return 0;
        if (set & field) {
            lo = MAX(lo, (key->low & field) >> ch[c].shift);
            hi = MIN(hi, (key->high & field) >> ch[c].shift);
            if (lo > hi)
                return 0;
        }
        key->low  = (key->low & ~field) | (lo << ch[c].shift);
        key->high = (key->high & ~field) | (hi << ch[c].shift);
        set |= field;
    }
    return 1;
}

/* OV0_VID_KEY_CLR_LOW and _HIGH, 10-bit limits on the lanes ahead of the
   transform and gamma, Cb or blue at [9:0], Y or green at [19:10], Cr or
   red at [29:20] [1], as a range key on gfx3d's bytes the matrix takes, U
   (blue) at 7:0, Y (green) at 15:8, V (red) at 23:16 (video_ahead). A
   lane holds the 8-bit value times four, as the DDX's transform offsets
   take Y 16 at 64 and chroma 128 at 512 [2], so the 8-bit value v is in
   range where low <= 4v <= high: from ceil(low / 4) to floor(high / 4).
   0 when no pixel is in range. */
static int
video_range(uint32_t low, uint32_t high, gfx3d_color_key_t *key)
{
    key->mode   = GFX3D_KEY_RANGE;
    key->format = GFX3D_FMT_XRGB8888;
    key->low = key->high = 0;
    for (unsigned int lane = 0; lane < 3; lane++) {
        const uint32_t lo = (((low >> (10 * lane)) & 0x3ff) + 3) >> 2;
        const uint32_t hi = ((high >> (10 * lane)) & 0x3ff) >> 2;

        if (lo > hi)
            return 0;
        key->low |= lo << (8 * lane);
        key->high |= hi << (8 * lane);
    }
    return 1;
}

/* One of OV0_KEY_CNTL's functions on whether its pixel is in range:
   false, true, in range, not in range [1]. */
static int
key_fn(uint32_t fn, int in_range)
{
    switch (fn & 3) {
        case 1:
            return 1;
        case 2:
            return in_range;
        case 3:
            return !in_range;
        default:
            return 0;
    }
}

/* The keys and their mix: the overlay shows where OV0_CMP_MIX's OR or AND
   of the two functions is true (DISP_MERGE_CNTL's key mode) [1]. The
   video key compares the filtered pixel, "the overlay/subpicture blend
   unit output", ahead of the transform [1]; the guide keeps two more
   filter bits with OV0_FLAG_CNTRL's LUMA_ and CHROMA_10BIT_EN, which no
   driver sets and gfx3d's 8-bit filter drops. */
static int
keys(const radeon_t *dev, gfx3d_overlay_keys_t *k)
{
    const uint32_t cntl = active(dev, ATI_OV0_KEY_CNTL);
    const uint32_t gfn  = (cntl & GRAPHICS_KEY_FN) >> GRAPHICS_KEY_SHIFT;
    const uint32_t vfn  = cntl & VIDEO_KEY_FN;
    gfx3d_widen_t  widen;
    int            any;

    memset(k, 0, sizeof(*k));
    if (!radeon_display_key_frame(dev, k, &widen))
        return 0;
    k->enable = 1;
    any       = graphics_range(k->frame.format, widen, active(dev, OV0_GRPH_KEY_LOW), active(dev, OV0_GRPH_KEY_HIGH),
                               &k->graphics);
    if (!any)
        k->graphics.mode = GFX3D_KEY_OFF;
    k->video_ahead = 1;
    if (!video_range(active(dev, OV0_VID_KEY_LOW), active(dev, OV0_VID_KEY_HIGH), &k->video))
        k->video.mode = GFX3D_KEY_OFF;
    for (int g = 0; g < 2; g++)
        for (int v = 0; v < 2; v++) {
            const int gk = key_fn(gfn, g);
            const int vk = key_fn(vfn, v);

            if ((cntl & CMP_MIX_AND) ? (gk && vk) : (gk || vk))
                k->mix |= (uint8_t) (1u << (g * 2 + v));
        }
    return 1;
}

/* OV0_TEST's OV0_SUBPIC_ONLY: "pure subpicture data" [1]. The model
   shows each pixel class at full contrast and leaves the video out: the
   scaler's pixels go into the blend as Y 0, Cb and Cr 80h, black through
   the driver's transform. The guide says no more. */
static void
subpic_only(gfx3d_overlay_t *o)
{
    o->subpicture.color_contrast |= 0xffff;
    o->subpicture.highlight |= 0xffff;
    o->gains = (gfx3d_video_gains_t) { 1, -255, 0, 0, 0 };
}

/* ------------------------------------------------------------------ */
/* Merge.                                                              */
/* ------------------------------------------------------------------ */
/* How the overlay merges with the graphics under its window,
   DISP_MERGE_CNTL [1]. Key mode shows it where the key mix is true, the
   global alphas left out (see above). Per-pixel alpha mode weighs the
   graphics by its pixel's alpha, or 1 less it with DISP_ALPHA_INV, over
   the overlay, as premultiplied with DISP_ALPHA_PREMULT; global alpha
   mode weighs the overlay by OV0_ALPHA over the graphics. The key mix
   serves key mode only [1]; the DDX sets both key functions false for
   its global mode [2]. Mode 3 is reserved: shown as key mode. */
static void
merge(const radeon_t *dev, gfx3d_overlay_t *o)
{
    const uint32_t m = stored(dev, DISP_MERGE_CNTL);

    switch (m & DISP_ALPHA_MODE) {
        case ALPHA_KEY:
            return;
        case ALPHA_PER_PIXEL:
            o->merge.mode = GFX3D_MERGE_PER_PIXEL;
            break;
        case ALPHA_GLOBAL:
            o->merge.mode = GFX3D_MERGE_GLOBAL;
            break;
        default:
            unmodelled(dev, 5, "DISP_MERGE_CNTL alpha mode 3", m);
            return;
    }
    o->merge.overlay_alpha = (uint8_t) (m >> OV0_ALPHA_SHIFT);
    o->merge.alpha_inv     = !!(m & DISP_ALPHA_INV);
    o->merge.premultiplied = !!(m & DISP_ALPHA_PREMULT);
    memset(&o->keys, 0, sizeof(o->keys));
}

/* The overlay's window on the line being drawn: columns *x0 to *x1. 0
   when it is not on the line or on CRTC2. */
static int
window_columns(const radeon_t *dev, int *x0, int *x1)
{
    ati_ov0_window_t w;

    if (!dev->svga.overlay_on || (active(dev, ATI_OV0_SCALE_CNTL) & CRTC_SEL)
        || !ati_ov0_window(&dev->ov0, x_delay(dev), &w))
        return 0;
    *x0 = w.x;
    *x1 = w.x + w.width;
    return 1;
}

void
radeon_ov0_compose_frame(const radeon_t *dev, const gfx3d_memory_t *vram, const gfx3d_frame_t *f, uint32_t *line)
{
    const uint32_t m       = stored(dev, DISP_MERGE_CNTL);
    const int      right   = (int) f->width;
    gfx3d_frame_t  outside = *f;
    gfx3d_frame_t  under   = *f;
    int            x0      = 0;
    int            x1      = 0;

    /* Global alpha mode weighs the graphics outside the window by
       GRPH_ALPHA [1], all of them while the overlay is off (inferred);
       per-pixel alpha mode merges by the alpha of those under it. */
    outside.scale_alpha = (uint8_t) (m >> GRPH_ALPHA_SHIFT);
    outside.scaled      = ((m & DISP_ALPHA_MODE) == ALPHA_GLOBAL) && (outside.scale_alpha != 0xff);
    under.keep_alpha    = (m & DISP_ALPHA_MODE) == ALPHA_PER_PIXEL;
    if (!outside.scaled && !under.keep_alpha) {
        gfx3d_compose_frame(vram, f, 0, line, 0, right);
        return;
    }
    if (window_columns(dev, &x0, &x1)) {
        x0 = MIN(MAX(x0, 0), right);
        x1 = MIN(MAX(x1, x0), right);
    }
    gfx3d_compose_frame(vram, &outside, 0, line, 0, x0);
    gfx3d_compose_frame(vram, &under, 0, line, x0, x1);
    gfx3d_compose_frame(vram, &outside, 0, line, x1, right);
}

/* ------------------------------------------------------------------ */
/* Blank lines.                                                        */
/* ------------------------------------------------------------------ */
/* OV0_P1_BLANK_LINES_AT_TOP and OV0_P23_BLANK_LINES_AT_TOP, each field
   bits wide [1]. */
typedef struct blank_reg_t {
    uint32_t     reg;
    unsigned int bits;
} blank_reg_t;

static const blank_reg_t blank_regs[2] = {
    { ATI_OV0_P1_BLANK_LINES,  12 },
    { ATI_OV0_P23_BLANK_LINES, 11 },
};

/* YCbCr black: Y, Cb, Cr. */
#define YUV_BLACK 0x108080

/* For DVD letterboxing the scaler shows BLNK_LN_AT_TOP_M1 + 1 blank
   source lines, a signed field (-1 for none), then ACTIVE_LINES_M1 + 1
   lines of the surface, then blank lines to the window's end, scaling
   them all [1]: its taps reach across the edges. P23 holds a planar
   source's U and V; a packed source's chroma lies in its P1 lines (the
   DDX writes P23 7FFh for YUY2 [2], 7189 007707FFh). The guide says
   "black": the source's black in the lanes, YCbCr black, which the
   transform makes black, or RGB 0, which bypassed stays black (inferred);
   either goes on through the transform and gamma as a texel. */
static void
blank_lines(const radeon_t *dev, gfx3d_overlay_t *o, int yuv)
{
    const uint32_t black = yuv ? YUV_BLACK : 0;

    for (int k = 0; k < 2; k++) {
        const blank_reg_t *b    = &blank_regs[k && o->planar_steps];
        const uint32_t     reg  = active(dev, b->reg);
        const uint32_t     mask = (1u << b->bits) - 1;
        const uint32_t     sign = 1u << (b->bits - 1);

        o->blank_top[k]   = (int) ((reg & mask) ^ sign) - (int) sign + 1;
        o->active_rows[k] = ((reg >> 16) & mask) + 1;
        o->blank[k]       = black;
    }
    o->step_y.limit = o->planar_y.limit = INT32_MAX;
}

/* ------------------------------------------------------------------ */
/* Buffers.                                                            */
/* ------------------------------------------------------------------ */
/* The most bytes of buffers copied in: no driver's overlay is near it. */
#define STAGE_MAX (64u << 20)

/* A buffer the scaler reads, at an engine address, and its bytes from
   the first. */
typedef struct ov0_buffer_t {
    gfx3d_buffer_t *buffer;
    uint64_t        bytes;
} ov0_buffer_t;

/* Buffer b as the scaler reads it: last_row + 1 rows its pitch apart,
   the last row_bytes long. */
static ov0_buffer_t
buffer(gfx3d_buffer_t *b, int32_t last_row, uint64_t row_bytes)
{
    return (ov0_buffer_t) { b, (last_row < 0) ? 0 : (uint64_t) last_row * b->pitch + row_bytes };
}

/* The buffers o reads, as far as their active lines and its steps'
   limits reach: the source (a 4:2:2 one's chroma pairs on their own
   steps), a planar source's U and V planes, the subpicture. How many. */
static unsigned
buffers(gfx3d_overlay_t *o, ov0_buffer_t *b)
{
    const gfx3d_subpicture_t *sp  = &o->subpicture;
    uint64_t                  row = ((uint64_t) o->step_x.limit + 1) * gfx3d_bytes_per_pixel(o->source.format);
    unsigned                  n   = 0;

    if (o->chroma_x.denominator)
        row = MAX(row, ((uint64_t) o->chroma_x.limit + 1) * 4);
    b[n++] = buffer(&o->source.buffer, (int32_t) o->active_rows[0] - 1, row);
    for (int k = 0; o->planar_steps && (k < 2); k++)
        b[n++] = buffer(&o->chroma[k], (int32_t) o->active_rows[1] - 1, (uint64_t) o->planar_x[k].limit + 1);
    if (sp->enable)
        b[n++] = buffer(&o->subpicture.pixels, sp->bottom - sp->top, (uint64_t) (sp->right >> 2) + 1);
    return n;
}

/* The buffers copied in one after another through the memory controller,
   once a frame: again when a vertical blank passed or they moved. 0 when
   they cannot be. */
static int
stage(radeon_t *dev, const ov0_buffer_t *b, unsigned n)
{
    const uint32_t seq   = atomic_load_explicit(&dev->ov0.vblank_seq, memory_order_relaxed);
    uint64_t       total = 0;
    int            same  = (dev->ov0_stage.n == n) && (dev->ov0_stage.seq == seq);

    for (unsigned i = 0; i < n; i++) {
        total += b[i].bytes;
        same &= (dev->ov0_stage.addr[i] == b[i].buffer->offset) && (dev->ov0_stage.bytes[i] == b[i].bytes);
    }
    if (same)
        return 1;
    /* the lines queued still read the copies */
    gfx3d_scanout_finish(dev->ov0_scanout);
    if (total > STAGE_MAX) {
        unmodelled(dev, 1, "buffers outside video memory over 64 MB, bytes", (uint32_t) MIN(total, UINT32_MAX));
        return 0;
    }
    if (total > dev->ov0_stage.room) {
        uint8_t *buf = (uint8_t *) realloc(dev->ov0_stage.memory.base, (size_t) total);

        if (!buf)
            return 0;
        dev->ov0_stage.memory.base = buf;
        dev->ov0_stage.room        = (uint32_t) total;
    }
    dev->ov0_stage.memory.size = (uint32_t) total;
    for (unsigned i = 0, at = 0; i < n; at += (uint32_t) b[i++].bytes) {
        dev->ov0_stage.addr[i]  = b[i].buffer->offset;
        dev->ov0_stage.bytes[i] = (uint32_t) b[i].bytes;
        radeon_mc_read(dev, b[i].buffer->offset, dev->ov0_stage.memory.base + at, (uint32_t) b[i].bytes);
    }
    dev->ov0_stage.n   = n;
    dev->ov0_stage.seq = seq;
    return 1;
}

/* The buffers o names by engine address, OV0_BASE_ADDR added [1], as
   gfx3d's: in video memory when MC_FB_LOCATION's window holds each one's
   start, wrapping there as video memory repeats through the window;
   else every one copied in through the memory controller (the AGP
   aperture, the PCI GART: vid_ati_radeon_mc.c), read as far as it lies.
   0 when they cannot be. */
static int
place_buffers(radeon_t *dev, gfx3d_overlay_t *o)
{
    ov0_buffer_t   b[RADEON_OV0_BUFFERS];
    uint32_t       vram[RADEON_OV0_BUFFERS];
    const unsigned n       = buffers(o, b);
    int            in_vram = 1;

    for (unsigned i = 0; i < n; i++)
        in_vram &= radeon_mc_vram(dev, b[i].buffer->offset, &vram[i]);
    if (in_vram) {
        for (unsigned i = 0; i < n; i++)
            b[i].buffer->offset = vram[i];
        return 1;
    }
    if (!stage(dev, b, n))
        return 0;
    for (unsigned i = 0, at = 0; i < n; at += (uint32_t) b[i++].bytes) {
        b[i].buffer->offset = at;
        b[i].buffer->memory = &dev->ov0_stage.memory;
    }
    o->source.wrap = o->subpicture.wrap = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* The overlay on a line.                                              */
/* ------------------------------------------------------------------ */
void
radeon_ov0_draw(svga_t *svga, int displine)
{
    radeon_t               *dev   = (radeon_t *) svga->priv;
    const uint32_t          scale = active(dev, ATI_OV0_SCALE_CNTL);
    const uint32_t          test  = active(dev, OV0_TEST);
    const uint32_t          fmt   = ati_ov0_format(&dev->ov0);
    const int               yuv   = (fmt >= ATI_OV0_SOURCE_YUV9);
    const gfx3d_memory_t    vram  = { svga->vram, dev->vram_mask + 1u };
    gfx3d_overlay_t         o;
    gfx3d_overlay_kernels_t kernels;
    ati_ov0_scan_t          scan;

    if ((svga->displine < svga->overlay_latch.y) || (scale & CRTC_SEL))
        return;
    memset(&scan, 0, sizeof(scan));
    scan.y         = svga->overlay_latch.y;
    scan.x_delay   = x_delay(dev);
    scan.ecp_div   = (ati_regs_stored(&dev->pll, RADEON_PLL_VCLK_ECP_CNTL << 2) >> ECP_DIV_SHIFT) & 3;
    scan.interlace = svga->interlace;
    scan.base      = active(dev, OV0_BASE_ADDR);
    switch (ati_ov0_describe(&dev->ov0, &scan, &o, &kernels)) {
        case ATI_OV0_UNKNOWN_FORMAT:
            unmodelled(dev, 2, "OV0_SCALE_CNTL surface format", scale);
            return;
        case ATI_OV0_EMPTY:
            return;
        default:
            break;
    }
    /* The display's line under it: none while the display is blank. */
    if (!keys(dev, &o.keys))
        return;
    /* Every source takes the guide's order: filters, key, transform,
       gamma [1]; an RGB source enters the transform in its lanes. */
    lin_trans(dev, scale, &o.yuv);
    o.rgb_matrix    = 1;
    o.palette       = gamma_ramp(dev, scale);
    o.signed_chroma = !!(scale & SIGNED_UV);
    blank_lines(dev, &o, yuv);
    ati_subpic_describe(&dev->subpic, scan.base, &o.subpicture);
    if (yuv && (test & SUBPIC_ONLY))
        subpic_only(&o);
    if (!yuv && (test & SUBPIC_ONLY))
        unmodelled(dev, 4, "OV0_SUBPIC_ONLY on an RGB source", test);
    if (!yuv && o.subpicture.enable)
        unmodelled(dev, 6, "SUBPIC_CNTL on an RGB source", dev->subpic.active[ATI_SUBPIC_REG(ATI_SUBPIC_CNTL)]);
    merge(dev, &o);
    if (!place_buffers(dev, &o))
        return;
    /* on a worker, but at once where a cursor draws over the line next */
    if (svga->hwcursor_on || svga->dac_hwcursor_on)
        gfx3d_compose_overlay(&vram, &o, svga->displine, buffer32->line[displine] + svga->x_add, 0, svga->hdisp);
    else
        gfx3d_scanout_overlay(dev->ov0_scanout, &vram, &o, svga->displine, buffer32->line[displine] + svga->x_add, 0,
                              svga->hdisp);
}

void
radeon_ov0_finish(radeon_t *dev)
{
    gfx3d_scanout_finish(dev->ov0_scanout);
}

/* ------------------------------------------------------------------ */
/* Registers.                                                          */
/* ------------------------------------------------------------------ */
void
radeon_ov0_vblank(radeon_t *dev)
{
    /* OV0_LOCK holds the subpicture's registers too [1]. */
    if (!(dev->ov0.reg_load_cntl & ATI_OV0_LOCK))
        ati_subpic_latch(&dev->subpic);
    ati_ov0_vblank(&dev->ov0);
}

void
radeon_ov0_init(radeon_t *dev)
{
    dev->ov0_scanout = gfx3d_scanout_create(GFX3D_SCANOUT_SETTING);
}

void
radeon_ov0_reset(radeon_t *dev)
{
    ati_ov0_init(&dev->ov0, &radeon_ov0_chip, dev);
    ati_subpic_init(&dev->subpic, &radeon_subpic_chip);
    dev->ov0_gamma.built = 0;
    dev->ov0_stage.n     = 0;
}

void
radeon_ov0_close(radeon_t *dev)
{
    gfx3d_scanout_close(dev->ov0_scanout);
    dev->ov0_scanout = NULL;
    free(dev->ov0_stage.memory.base);
    memset(&dev->ov0_stage, 0, sizeof(dev->ov0_stage));
}

static int
ov0_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    return ati_ov0_read(&((radeon_t *) regs->priv)->ov0, off, val);
}

static int
ov0_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;
    int       ret = ati_ov0_write(&dev->ov0, off, val, mask);

    /* OV0_PIPELINE_CNTL moves the window; it takes effect at the write. */
    if (off == OV0_PIPELINE_CNTL)
        radeon_ov0_update(dev);
    return ret;
}

/* DISP_MERGE_CNTL sets how the display shows its frame
   (radeon_ov0_compose_frame). */
static int
merge_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_regs_store(regs, off, val, mask);
    radeon_display_redraw((radeon_t *) regs->priv);
    return 1;
}

static int
subpic_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    return ati_subpic_read(&((radeon_t *) regs->priv)->subpic, off, val);
}

static int
subpic_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    return ati_subpic_write(&((radeon_t *) regs->priv)->subpic, off, val, mask);
}

/* The scaler, the subpicture around 548h, which is none of its
   registers, and the merge [1]. */
static const ati_regs_block_t ov0_blocks[] = {
    { ATI_OV0_BASE,         ATI_OV0_BASE + 4 * ATI_OV0_REGS - 4, ov0_read,    ov0_write    },
    { ATI_SUBPIC_BASE,      ATI_SUBPIC_DEFCOLCON,                subpic_read, subpic_write },
    { ATI_SUBPIC_Y_X_START, ATI_SUBPIC_LAST,                     subpic_read, subpic_write },
    { DISP_MERGE_CNTL,      DISP_MERGE_CNTL,                     NULL,        merge_write  },
};

/* The transform, gamma and merge, kept by the register file, their reset
   values the guide's: BT.601 at 1.164 (the DDX's R100 values too [2]),
   gamma 1.0, both global alphas FFh [1]. OV1's window and delay, OV0's
   fields for CRTC2, are kept and not shown. */
static const ati_regs_def_t ov0_defs[] = {
    { OV0_LIN_TRANS_A,      0x12a00000, 0xfffefffe },
    { OV0_LIN_TRANS_A + 4,  0x1990190e, 0xfffe1fff },
    { OV0_LIN_TRANS_A + 8,  0x12a0f9c0, 0xfffefffe },
    { OV0_LIN_TRANS_A + 12, 0xf3000442, 0xfffe1fff },
    { OV0_LIN_TRANS_A + 16, 0x12a02040, 0xfffefffe },
    { OV0_LIN_TRANS_A + 20, 0x0000175f, 0xfffe1fff },
    { OV0_GAMMA_0_F,        0x01000000, 0x07ff01ff },
    { OV0_GAMMA_0_F + 4,    0x01000020, 0x07ff01ff },
    { OV0_GAMMA_0_F + 8,    0x01000040, 0x03ff03ff },
    { OV0_GAMMA_0_F + 12,   0x01000080, 0x01ff03ff },
    { OV0_GAMMA_0_F + 16,   0x01000100, 0x01ff01ff },
    { OV0_GAMMA_0_F + 20,   0x01000100, 0x01ff01ff },
    { DISP_MERGE_CNTL,      0xffff0000, 0xffff010f },
    { OV1_Y_X_START,        0,          0x1fff1fff },
    { OV1_Y_X_END,          0,          0x1fff1fff },
    { OV1_PIPELINE_CNTL,    8,          0x0000000f },
};

const ati_regs_table_t radeon_ov0_regs = {
    ov0_blocks, sizeof(ov0_blocks) / sizeof(ov0_blocks[0]), ov0_defs, sizeof(ov0_defs) / sizeof(ov0_defs[0])
};
