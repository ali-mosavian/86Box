/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- OV0 video overlay.
 *
 *          The overlay's register latch and scaler are the block the
 *          Radeon shares (vid_ati_ov0.c); this file gives the Rage 128's
 *          fields to it and adds what is the Rage 128's own: the colour
 *          controls of OV0_COLOUR_CNTL, the masked colour keys and the
 *          DVD subpicture registers, which blend into the overlay's
 *          pixels.
 *
 *          The Pro register guide describes only OV0_COL_CONV from this
 *          block. The field layouts come from the Multimedia Registers
 *          supplement [2] and from the XFree86 driver (the DDX), which
 *          drives the block for Xv in xf86-video-r128 r128_video.c
 *          (R128DisplayVideo422, R128DisplayVideo420, R128ResetVideo).
 *          The DDX's register header names the registers and some fields
 *          as macros, such as R128_OV0_KEY_CNTL. Where the supplement and
 *          the DDX disagree, the comment at that spot says so. No public
 *          document gives the subpicture register layout; it is modeled
 *          from what the driver writes.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [2] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Multimedia Registers", 1999 (the OV0 field layouts). It has
 *              no page numbers; cited as "Multimedia supplement:
 *              <register>".
 *
 *          [3] ATI Technologies, "RAGE 128 VR / RAGE 128 GL Graphics
 *              Controller Specifications", GCS-C04100 Rev 0.05, November
 *              1998 (the subpicture unit). Cited as "GCS: ...".
 *
 * Authors: skiretic.
 *
 *          Copyright 2026 skiretic.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

#define OV0_ACT(dev, off) ((dev)->ov0.active[RAGE128_OV0_REG(off)])

/* Log, at most 16 times in all, an OV0 setting the compositor does not
   model, so a guest that uses one shows in the log instead of failing
   silently. */
static void
ov0_log_unhandled(const char *what, uint32_t val)
{
    static int logged = 0;

    if (logged++ < 16)
        rage128_log("[r128 OV0] unhandled: %s = %08x\n", what, val);
}

/* ------------------------------------------------------------------ */
/* Latch model (vid_ati_ov0.c).                                        */
/* ------------------------------------------------------------------ */

/* The double-buffered fields of the block, which the vertical blank
   takes while OV0_DOUBLE_BUFFER_REGS is set (Multimedia supplement:
   OV0_SCALE_CNTL). The supplement's list of double-buffered fields
   omits the window start and end coordinates. Buffering them is modeled
   on the SDK's statement that the overlay position can be changed
   autonomously, like the scale ratio (SDK: Overlay Autonomous Updating,
   p. 7-12 / PDF 182). The same list includes the deinterlace pattern,
   but the field's own description says it is not double buffered
   (Multimedia supplement: OV0_DEINTERLACE_PATTERN). The table follows
   the field description, so only the length field is buffered. */
static const ati_ov0_field_t rage128_ov0_buffered[] = {
    { RAGE128_OV0_Y_X_START,              0x07ff07ff                  },
    { RAGE128_OV0_Y_X_END,                0x07ff07ff                  },
    { RAGE128_OV0_SCALE_CNTL,             0x00ff8000                  }, /* smart switch and burst */
    { RAGE128_OV0_V_INC,                  0x03ffff00                  },
    { RAGE128_OV0_P1_V_ACCUM_INIT,        0x03ff8003                  },
    { RAGE128_OV0_P23_V_ACCUM_INIT,       0x01ff8003                  },
    { RAGE128_OV0_P1_BLANK_LINES_AT_TOP,  0x0fff0fff                  },
    { RAGE128_OV0_P23_BLANK_LINES_AT_TOP, 0x07ff07ff                  },
    { RAGE128_OV0_AUTO_FLIP_CNTL,         RAGE128_OV0_SOFT_EOF_TOGGLE },
    { RAGE128_OV0_DEINTERLACE_PATTERN,    0xf0000000                  }, /* pattern length */
    { RAGE128_OV0_H_INC,                  0x3fff3fff                  },
    { RAGE128_OV0_STEP_BY,                0x00000707                  },
    { RAGE128_OV0_P1_H_ACCUM_INIT,        0xf00f8000                  },
    { RAGE128_OV0_P23_H_ACCUM_INIT,       0x700f8000                  },
    { RAGE128_OV0_P1_X_START_END,         0x000f07ff                  },
    { RAGE128_OV0_P2_X_START_END,         0x000f03ff                  },
    { RAGE128_OV0_P3_X_START_END,         0x000f03ff                  },
};

static void rage128_ov0_flip_high(void *priv);
static void rage128_ov0_changed(void *priv);

/* The Rage 128's fields (Multimedia supplement). The window has 12-bit
   coordinates, the buffer addresses and the pitch fields reach bit 25
   and bit 31, and OV0_PIX_EXPAND, bit 0 of OV0_SCALE_CNTL, picks how 15
   and 16 bpp sources widen. OV0_REG_LOAD_CNTL has no flip readback. */
static const ati_ov0_chip_t rage128_ov0_chip = {
    .buffered      = rage128_ov0_buffered,
    .nbuffered     = sizeof(rage128_ov0_buffered) / sizeof(rage128_ov0_buffered[0]),
    .window        = 0x0fff0fff,
    .p1_end        = 0x07ff,
    .p23_end       = 0x03ff,
    .buf_addr      = 0xfffffff0,
    .pitch         = 0x03fffff0,
    .pix_expand    = RAGE128_OV0_SCALER_PIX_EXPAND,
    .flip_readback = 0,
    .update        = rage128_ov0_changed,
    .flip_high     = rage128_ov0_flip_high,
};

/* OV0_FLIP went high: the WAIT_UNTIL stall it held can end. */
static void
rage128_ov0_flip_high(void *priv)
{
    rage128_pm4_flip_notify((rage128_t *) priv);
}

static void
rage128_ov0_changed(void *priv)
{
    rage128_ov0_update((rage128_t *) priv);
}

/* Called from rage128_vblank_start after the completed frame's CRC
   capture, since that frame was composed from the old working set. */
void
rage128_ov0_vblank(rage128_t *dev)
{
    ati_ov0_vblank(&dev->ov0);
}

/* Refresh the svga core's overlay window, which it latches once per
   frame and calls overlay_draw for each scanline it covers. The model
   shows the overlay only while the extended display path is on
   (CRTC_EXT_DISP_EN), as it does the hardware cursor. The DDX writes the
   exclusive edge of its clip box to the inclusive OV0_Y_X_END
   (R128DisplayVideo422), one past the end; that extra column and line
   lie outside the area it paints with the color key, so graphics shows
   there. */
void
rage128_ov0_update(rage128_t *dev)
{
    svga_t          *svga = &dev->svga;
    ati_ov0_window_t w;

    svga->overlay.ena       = ati_ov0_window(&dev->ov0, 0, &w) && (dev->crtc_gen_cntl & RAGE128_CRTC_EXT_DISP_EN);
    svga->overlay.x         = w.x;
    svga->overlay.y         = w.y;
    svga->overlay.xoff      = 0;
    svga->overlay.yoff      = 0;
    svga->overlay.cur_ysize = w.lines;
}

int
rage128_ov0_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    return ati_ov0_read(&dev->ov0, off, val);
}

int
rage128_ov0_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    return ati_ov0_write(&dev->ov0, off, val, mask);
}

void
rage128_ov0_reset(rage128_t *dev)
{
    memset(&dev->subpic, 0, sizeof(dev->subpic));
    ati_ov0_init(&dev->ov0, &rage128_ov0_chip, dev);
}

/* ------------------------------------------------------------------ */
/* DVD subpicture block (0x0540-0x0588).                               */
/* ------------------------------------------------------------------ */

/* No public document gives this block's register layout. The GCS lists
   the unit: a 2 bpp DVD subpicture decoder with button support, and a
   scaler (GCS: DVD Subpicture Decoder and Scaler, p. 4-4 / PDF 52). The
   registers here are modeled from what the driver writes.

   Reads return the programmed value. The driver read-modify-writes
   RAGE128_SUBPIC_CNTL around each update, so a read that returned
   anything else would make it drop the display enable. Writes collect in
   subpic.regs, and the compositor copies them to subpic.active once per
   frame. The supplement's OV0_LOCK text has the subpicture registers
   updated at vertical blank along with the scaler's (Multimedia
   supplement: OV0_REG_LOAD_CNTL), and the driver rewrites the pixel data
   pointer and flips its double buffer mid-frame without a strobe, so
   reading the registers live on each line would tear the subtitle.
   RAGE128_SUBPIC_CNTL_NEW_FRAME reads back clear, like a strobe that has
   been taken. */

int
rage128_subpic_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    if (off < RAGE128_SUBPIC_BLOCK_BASE || off > RAGE128_SUBPIC_BLOCK_END)
        return 0;

    if (off == RAGE128_SUBPIC_PALETTE_DATA)
        *val = dev->subpic.pal[dev->subpic.regs[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PALETTE_INDEX)] & 0xf];
    else if (off == RAGE128_SUBPIC_CNTL)
        *val = dev->subpic.regs[0] & ~RAGE128_SUBPIC_CNTL_NEW_FRAME;
    else
        *val = dev->subpic.regs[RAGE128_SUBPIC_REG(off)];
    return 1;
}

int
rage128_subpic_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    uint32_t idx;

    if (off < RAGE128_SUBPIC_BLOCK_BASE || off > RAGE128_SUBPIC_BLOCK_END)
        return 0;

    idx                   = RAGE128_SUBPIC_REG(off);
    dev->subpic.regs[idx] = (dev->subpic.regs[idx] & ~mask) | (val & mask);

    if (off == RAGE128_SUBPIC_PALETTE_DATA)
        dev->subpic.pal[dev->subpic.regs[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PALETTE_INDEX)] & 0xf] = dev->subpic.regs[idx];

    return 1;
}

/* Blend the subpicture into one video pixel, in YCbCr before the
   conversion to RGB. Output pixel (out_x, out_row) maps into subpicture
   space through the block's own 16.16 step and start registers; the
   model takes the nearest subpicture pixel, where the GCS lists a
   two-tap scaler. The pixel's 2 bpp class n picks a palette index from
   bits [19+4n:16+4n] of RAGE128_SUBPIC_COLOR_CONTRAST and a contrast
   from bits [3+4n:4n], so class 0 (background) is the low nibble of each
   half, the order of the DVD subpicture color and contrast commands.
   Contrast 0 to 15 is modeled as a linear blend from transparent to
   opaque. */
static void
ov0_subpicture(const rage128_t *dev, gfx3d_subpicture_t *sp)
{
    const uint32_t *r     = dev->subpic.active;
    const uint32_t  pitch = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PITCH_LENGTH)] & 0xffff;
    const uint32_t  das   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_DAREA_START)];
    const uint32_t  dae   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_DAREA_END)];
    const uint32_t  hlt   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_HL_TOP)];
    const uint32_t  hlb   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_HL_BOTTOM)];

    memset(sp, 0, sizeof(*sp));
    if (!(r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_CNTL)] & RAGE128_SUBPIC_CNTL_DISPLAY_EN) || !pitch)
        return;
    /* 2 bpp, least significant pair first: pixel n of a byte is bits
       [2n+1:2n]. This order is the one that decodes a captured subtitle
       correctly; most significant first decodes solid menu rectangles
       the same way but garbles text. RAGE128_SUBPIC_PXD_A points at the
       display area's first row, y0, not at row 0: the driver's buffer
       holds exactly the display-area rows and other data follows it, so
       the row index is taken relative to y0. Button highlight: inside the
       rectangle given by RAGE128_SUBPIC_HL_TOP and
       RAGE128_SUBPIC_HL_BOTTOM, RAGE128_SUBPIC_HL_COLOR_CONTRAST replaces
       the global color and contrast word. */
    sp->enable         = 1;
    sp->pixels.offset  = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PXD_A)];
    sp->pixels.pitch   = pitch;
    sp->wrap           = 1;
    sp->x_phase        = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_H_ACC)];
    sp->x_step         = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_H_STEP)];
    sp->y_phase        = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_V_ACC)];
    sp->y_step         = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_V_STEP)];
    sp->left           = (int) (das & 0x3ff);
    sp->top            = (int) ((das >> 16) & 0x3ff);
    sp->right          = (int) (dae & 0x3ff);
    sp->bottom         = (int) ((dae >> 16) & 0x3ff);
    sp->color_contrast = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_COLOR_CONTRAST)];
    sp->highlight      = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_HL_COLOR_CONTRAST)];
    sp->hl_left        = (int) (hlt & 0x3ff);
    sp->hl_top         = (int) ((hlt >> 16) & 0x3ff);
    sp->hl_right       = (int) (hlb & 0x3ff);
    sp->hl_bottom      = (int) ((hlb >> 16) & 0x3ff);
    memcpy(sp->palette, dev->subpic.apal, sizeof(sp->palette));
}

/* ------------------------------------------------------------------ */
/* Compositor.                                                         */
/* ------------------------------------------------------------------ */

/* Graphics key: the model compares the framebuffer pixel as stored,
   ahead of the palette and DAC. The DDX sets OV0_GRAPHICS_KEY_MSK to
   (1 << depth) - 1 (R128ResetVideo), a mask that fits the stored pixel,
   and the supplement widens the key and mask to 32 bits for the spare
   byte of 32 bpp modes (Multimedia supplement: OV0_GRAPHICS_KEY_CLR).
   So at 8 bpp the compare is on the palette index, not its color, and
   loading a gamma ramp does not change which pixels match. The scanline renderer has already advanced
   svga->memaddr, but memaddr_backup holds this line's start address
   until the end-of-line advance, so screen x maps linearly from it to the
   same bytes the renderer read. */
static void
ov0_frame(rage128_t *dev, gfx3d_overlay_keys_t *k)
{
    static int     odd_seen = 0;
    const svga_t  *svga     = &dev->svga;
    const int      bpb      = (svga->bpp == 15) ? 2 : ((svga->bpp + 7) >> 3);
    static const gfx3d_format_t formats[4] = { GFX3D_FMT_CI8, GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888 };

    k->frame.format = formats[(bpb - 1) & 3];
    k->frame.wrap   = 1;
    if (!dev->scanout_tiled) { /* this line's bytes, x * bpb on, where the scan address hook moves them */
        k->frame.buffer.offset = svga->remap_required ? svga->remap_func((svga_t *) svga, svga->memaddr_backup) : svga->memaddr_backup;
        return;
    }
    /* A tiled frame: the line's position through the tile transform
       (rage128_scan_remap), its column in whole pixels. */
    {
        uint32_t xb;
        uint32_t line;

        rage128_scanout_tile_pos(dev, dev->scan_remap_orig((svga_t *) svga, svga->memaddr_backup), &xb, &line);
        k->frame.buffer = rage128_gfx3d_buffer(dev->scanout_tile_c0, dev->scanout_tile_pitch, 1);
        k->frame_dx     = (int) (xb / (uint32_t) bpb);
        k->frame_dy     = (int) line - svga->displine;
        if ((xb % (uint32_t) bpb) && !odd_seen) {
            odd_seen = 1;
            rage128_log("RAGE128 OV0: graphics key of a tiled frame starting %u bytes into a pixel, taken from the pixel\n",
                        xb % (uint32_t) bpb);
        }
    }
}

/* One key function from OV0_KEY_CNTL, OV0_VIDEO_KEY_FN [2:0] or
   OV0_GRAPHICS_KEY_FN [6:4]: returns 1 when the key lets video through.
   In the supplement 0 is false, 1 is true, 4 is true where the masked
   pixel differs from the masked key, 5 is true where they are equal, and
   2 and 3 are reserved (Multimedia supplement: OV0_KEY_CNTL).
   OV0_CMP_MIX then ORs or ANDs the two results. The supplement does not
   say which layer a true result selects; the model shows video, which
   is what the drivers' values need. The Windows 98 DirectX HAL builds
   its value from 0x11 (both true: no key), 0x114 (source key) and an OR
   of 0x50 (destination key), and writes 0 to hide the overlay (RE:
   ati3draa.dll @b00bd970). The DDX header has 4 and 5 the other way
   round (R128_GRAPHIC_KEY_FN_EQ is 0x40, R128_GRAPHIC_KEY_FN_NE is
   0x50), but the DDX only ever writes 0x50 and paints the key color
   where video should show, which matches the supplement. The Windows
   2000 driver writes video key function 3, a reserved code, for its
   source key (RE: ati2dvaa.dll @24cd8); the model treats 3 as 4, a guess
   from that use. */
static inline int
ov0_key_fn(uint32_t fn, int eq)
{
    switch (fn & 7) {
        case 1:
            return 1;
        case 3:
        case 4:
            return !eq;
        case 5:
            return eq;
        default: /* FALSE + reserved encodings */
            return 0;
    }
}

/* The keys and OV0_CMP_MIX, which ORs or ANDs their functions' results,
   as a truth table over whether the graphics and the video pixel equal
   their keys. The video key compares the RGB output after color adjust
   and subpicture blending; replicating OV0_VIDEO_KEY_MSK[7:0] across the
   three channels excludes alpha and reserved mask bits (Multimedia
   supplement: OV0_VIDEO_KEY_CLR, OV0_VIDEO_KEY_MSK). A true mix result
   shows video over graphics. The DDX paints its clip region with the key
   color and sets OV0_KEY_CNTL to 0x50 (R128ResetVideo, R128PutImage), so
   video shows exactly where the graphics pixel equals the key. */
static void
ov0_keys(rage128_t *dev, gfx3d_overlay_keys_t *k)
{
    const uint32_t key_cntl = OV0_ACT(dev, RAGE128_OV0_KEY_CNTL);
    const uint32_t vkey_fn  = key_cntl & RAGE128_OV0_VIDEO_KEY_FN_MASK;
    const uint32_t gkey_fn  = (key_cntl & RAGE128_OV0_GRAPHIC_KEY_FN_MASK) >> RAGE128_OV0_GRAPHIC_KEY_FN_SHIFT;
    const int      mix_and  = !!(key_cntl & RAGE128_OV0_CMP_MIX_AND);

    memset(k, 0, sizeof(*k));
    k->enable = 1;
    ov0_frame(dev, k);
    k->graphics.mode = GFX3D_KEY_EQUAL;
    k->graphics.key  = OV0_ACT(dev, RAGE128_OV0_GRAPHICS_KEY_CLR);
    k->graphics.mask = OV0_ACT(dev, RAGE128_OV0_GRAPHICS_KEY_MSK);
    k->video.mode    = GFX3D_KEY_EQUAL;
    k->video.key     = OV0_ACT(dev, RAGE128_OV0_VIDEO_KEY_CLR);
    k->video.mask    = (OV0_ACT(dev, RAGE128_OV0_VIDEO_KEY_MSK) & 0xff) * 0x010101;
    for (int g = 0; g < 2; g++)
        for (int v = 0; v < 2; v++) {
            const int gp = ov0_key_fn(gkey_fn, g);
            const int vp = ov0_key_fn(vkey_fn, v);

            if (mix_and ? (gp && vp) : (gp || vp))
                k->mix |= (uint8_t) (1u << (g * 2 + v));
        }
}

void
rage128_overlay_draw(svga_t *svga, int displine)
{
    rage128_t              *dev = (rage128_t *) svga->priv;
    gfx3d_overlay_t         o;
    gfx3d_overlay_kernels_t kernels;
    const gfx3d_memory_t    vram = { svga->vram, dev->vram_mask + 1u };
    const int               sh   = rage128_hdbl_shift(dev);
    ati_ov0_shown_t         shown;

    /* The overlay is mixed in ahead of the DAC. With the DAC powered down,
       DAC_PDWN (RRG: DAC_CNTL, p. 3-125 / PDF 143), or its inputs forced,
       DAC_FORCE_DATA_EN (RRG: DAC_EXT_CNTL, p. 3-217 / PDF 235), none of
       it reaches the screen. */
    if (dev->dac_const_on || (svga->displine < svga->overlay_latch.y))
        return;

    /* In the doubled 320-pixel presentation (rage128_hdbl_shift)
       svga->hdisp holds the doubled width, so the clip undoes the shift
       and each pixel covers two columns. The scaler makes one output
       pixel per ECP clock (RRG: VCLK_ECP_CNTL, p. 3-95 / PDF 113). */
    const ati_ov0_scan_t scan = {
        .y         = svga->overlay_latch.y,
        .x_delay   = 0,
        .ecp_div   = (dev->pll_regs[RAGE128_PLL_VCLK_ECP_CNTL] >> RAGE128_ECP_DIV_SHIFT) & 3,
        .x_shift   = (unsigned int) sh,
        .interlace = svga->interlace,
        .base      = 0,
    };

    shown = ati_ov0_describe(&dev->ov0, &scan, &o, &kernels);
    if (shown == ATI_OV0_UNKNOWN_FORMAT) {
        ov0_log_unhandled("SCALE_CNTL surface format", OV0_ACT(dev, RAGE128_OV0_SCALE_CNTL));
        return;
    }

    /* Copy the subpicture registers to the active set once per frame (see
       the subpicture block above). */
    if (dev->subpic.frame_stamp != dev->frame_count) {
        dev->subpic.frame_stamp = dev->frame_count;
        memcpy(dev->subpic.active, dev->subpic.regs, sizeof(dev->subpic.active));
        memcpy(dev->subpic.apal, dev->subpic.pal, sizeof(dev->subpic.apal));
    }
    if (shown == ATI_OV0_EMPTY)
        return;

    /* Color adjust (Multimedia supplement: OV0_COLOUR_CNTL).
       OV0_BRIGHTNESS [6:0] is a signed offset added to Y, and
       OV0_SATURATION_U [12:8] and OV0_SATURATION_V [20:16] are 1.4 gains
       on Cb and Cr, 16 being 1.0. YCbCr goes through them, the
       subpicture and the BT.601 matrix (gfx3d's when the matrix is
       zero). The programmable matrix in OV0_COL_CONV (RRG: OV0_COL_CONV,
       p. 3-217 / PDF 235) and the color temperature bit OV0_Y2R_TEMP are
       not modeled. */
    const uint32_t colour = OV0_ACT(dev, RAGE128_OV0_COLOUR_CNTL);
    const int      bright = (int) ((int8_t) ((colour & 0x7f) << 1)) >> 1; /* sign-extend 7 bit */

    o.gains = (gfx3d_video_gains_t) { 1, bright, (int) ((colour >> 8) & 0x1f), (int) ((colour >> 16) & 0x1f), 4 };
    ov0_subpicture(dev, &o.subpicture);
    ov0_keys(dev, &o.keys);
    gfx3d_compose_overlay(&vram, &o, svga->displine, buffer32->line[displine] + svga->x_add, 0, svga->hdisp >> sh);
}
