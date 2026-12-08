/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon -- the 2D GUI engine they share.
 *
 *          C interpreter for the 2D datapath: solid and pattern paints,
 *          screen-to-screen and host-data blits, mono expansion, lines,
 *          polyscanlines, color compare and the ROP3 stage. It runs from
 *          direct register writes and from CCE/CP type-3 packets, and
 *          draws through gfx3d. Where the chips differ (surface layout,
 *          memory reach, the defaults, the scissor, the color compare's
 *          functions, timing) it asks the chip's ati_2d_chip_t
 *          (vid_ati_rage128_2d.c, vid_ati_radeon_2d.c).
 *
 *          Written by skiretic as the Rage 128's engine; moved here and
 *          split from the Rage 128's own blocks (the scaler, the gradient
 *          fills, the engine timeline) for the Radeon.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [2] ATI Technologies, "RAGE 128 Software Development Guide",
 *              SDK-G04000 Rev 0.01, August 1999 (the CCE packet
 *              layouts). Cited as "SDK: ...".
 *
 *          [3] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Registers for CCE 3D Packets", 1999. Cited as "CCE 3D
 *              supplement" with the register name; it has no page numbers.
 *
 *          [4] ATI Technologies, "RAGE PRO and Derivatives Programmer's
 *              Guide", PRG-215R3-00-10 Rev 1.0, 2000. The Rage 128 guides
 *              leave a few datapath details out (the packed YUV byte
 *              order, the YUV to RGB equations, what DST_X_TILE and
 *              DST_Y_TILE do to the destination position); where this
 *              file takes them from the earlier chip's guide it says so,
 *              cited as "Rage Pro guide, sec. ...".
 *
 *          [5] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000. Cited as
 *              "M6 RRG: <register>, p. <page>".
 *
 *          [6] Chad Jablonski, ati-tests (GPL-2.0-or-later), bare-metal
 *              tests with video memory fixtures dumped from real Rage
 *              128 and R100 cards: rop3.c (overlapping blits) and
 *              host_data.c (the host-data row direction),
 *              https://codeberg.org/cjab/ati-tests. Cited as ati-tests.
 *
 * Authors: skiretic, Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/gfx3d.h>
#include "vid_ati.h"
#include "vid_ati_2d.h"

/* The executors read the datapath registers DP_MIX and DP_DATATYPE, not
   DP_GUI_MASTER_CNTL. Several GMC fields are documented as "Mapped to"
   a DP_MIX or DP_DATATYPE field (RRG: DP_GUI_MASTER_CNTL,
   pp. 3-171-3-174 / PDF 189-192), so ati_2d_apply_gmc copies them
   there on every GMC write, and a driver that programs DP_MIX or
   DP_DATATYPE directly gets the same result. A GMC read returns the
   value last written. The DP_DATATYPE accessors are in vid_ati_2d.h. */

/* Brush types 8 and 9 are the 32x32 mono pattern (RRG: DP_DATATYPE,
   p. 3-169 / PDF 187). The mono pointer then points at 32 dwords, one
   per row, each read like the 32x1 line pattern, with BRUSH_Y_X taken
   mod 32. */
static inline int
ati_2d_brush_32x32(const ati_2d_t *e)
{
    int bt = ati_2d_brush_dt(e);

    return bt == 8 || bt == 9;
}

/* Brush types 6 to 9 are the 32-pixel-wide mono patterns: 6 and 7 the
   32x1 pattern, 8 and 9 the 32x32 one (RRG: DP_DATATYPE, p. 3-169 /
   PDF 187). A rectangle fill started from the registers hands either
   one to the mono reader. */
static inline int
ati_2d_brush_mono32(const ati_2d_t *e)
{
    int bt = ati_2d_brush_dt(e);

    return bt >= 6 && bt <= 9;
}

/* Bytes per pixel of a destination datatype (GMC_DST_DATATYPE values,
   RRG: DP_GUI_MASTER_CNTL, p. 3-173 / PDF 191). */
int
ati_2d_bpp(uint32_t dst_datatype)
{
    switch (dst_datatype) {
        case 3: /* aRGB 1555 */
        case 4: /* RGB 565   */
        case 15:
            return 2;
        case 5: /* 24 bpp RGB */
            return 3;
        case 6:  /* aRGB 8888  */
        case 14: /* aYUV 8888  */
            return 4;
        case 11: /* YUV 422 packed VYUY */
        case 12: /* YUV 422 packed YVYU */
            return 2;
        default: /* 2/7/8/9 are the 8 bpp types */
            return 1;
    }
}

/* Color compare, tested per pixel at the output stage (RRG:
   CLR_CMP_CNTL, pp. 3-178-3-179 / PDF 196-197). CLR_CMP_SRC picks the
   comparators that take part: 0 the destination, 1 the source, 2 both.
   With both, "the final decision is based on the agreement between
   decisions made separately" (SDK: Table F-37, p. F-44 / PDF 334), so
   either one can block the store. That keeps mode 2 working with one
   function left at 0 (always draw): in captured Windows 2000 traffic
   the display driver's color-keyed blits write 0x02000005, mode 2 with
   CLR_CMP_FN_SRC 5 and CLR_CMP_FN_DST 0. Function 4 draws when the
   color equals the key, 5 when it differs, 1 never. (The SDK's table
   describes destination functions 4 and 5 the other way round; the
   code follows the RRG.) Source function 7 writes a source pixel equal
   to the key XORed with the foreground color, DP_SRC_FRGD_CLR cut to
   the pixel width, and writes every other source pixel as it is (SDK:
   Table F-37, p. F-44 / PDF 334: "destPixel = srcPixel XOR
   foregrndColor if srcPixel is equal to" the reference). The reserved
   function codes and CLR_CMP_SRC 3 act as always-draw. The keys are
   compared under CLR_CMP_MSK cut to the pixel width. A chip with
   clr_cmp_4_unequal (the R100) swaps functions 4 and 5; setup turns its
   codes into the RRG's. */
typedef struct ati_2d_ccmp_t {
    int      src_on, dst_on;
    int      fn_src, fn_dst;
    uint32_t key_src, key_dst;
    uint32_t smask, dmask;
    uint32_t flip;
} ati_2d_ccmp_t;

/* has_src: whether the op has a source (memory, host data or the 3D
   pipe). An op without one has no source color to compare, so only the
   destination comparator can take part. Returns nonzero when a
   comparator that takes part can skip or change a store. */
static int
ati_2d_ccmp_fn(const ati_2d_t *e, int fn)
{
    if (e->chip->clr_cmp_4_unequal && (fn == 4 || fn == 5))
        return fn ^ 1;
    return fn;
}

static int
ati_2d_ccmp_setup(const ati_2d_t *e, int has_src, int sbpp, int dbpp,
                  ati_2d_ccmp_t *cc)
{
    int      sel = (e->clr_cmp_cntl >> 24) & 3;
    int      fs  = ati_2d_ccmp_fn(e, e->clr_cmp_cntl & 7);
    int      fd  = ati_2d_ccmp_fn(e, (e->clr_cmp_cntl >> 8) & 7);
    uint32_t spm = (sbpp >= 4) ? 0xffffffffu : ((1u << (sbpp * 8)) - 1u);
    uint32_t dpm = (dbpp >= 4) ? 0xffffffffu : ((1u << (dbpp * 8)) - 1u);

    cc->fn_src  = (fs == 1 || fs == 4 || fs == 5 || fs == 7) ? fs : 0;
    cc->fn_dst  = (fd == 1 || fd == 4 || fd == 5) ? fd : 0;
    cc->src_on  = has_src && (sel == 1 || sel == 2);
    cc->dst_on  = (sel == 0 || sel == 2);
    cc->smask   = e->clr_cmp_mask & spm;
    cc->dmask   = e->clr_cmp_mask & dpm;
    cc->key_src = e->clr_cmp_clr_src & cc->smask;
    cc->key_dst = e->clr_cmp_clr_dst & cc->dmask;
    cc->flip    = e->dp_src_frgd_clr & dpm;
    return (cc->src_on && cc->fn_src != 0) || (cc->dst_on && cc->fn_dst != 0);
}

/* What the comparators make of a pixel whose source and destination
   colors equal their keys (s_eq, d_eq) or not: 0 = skip the store, 1 =
   store the datapath result, 2 = store the compared source color XORed
   with flip (CLR_CMP_FN_SRC 7 on a key match). */
static int
ati_2d_ccmp_decide(const ati_2d_ccmp_t *cc, int s_eq, int d_eq)
{
    int flip = 0;

    if (cc->src_on) {
        if (cc->fn_src == 1 || (cc->fn_src == 4 && !s_eq)
            || (cc->fn_src == 5 && s_eq))
            return 0;
        if (cc->fn_src == 7 && s_eq)
            flip = 1;
    }
    if (cc->dst_on) {
        if (cc->fn_dst == 1 || (cc->fn_dst == 4 && !d_eq)
            || (cc->fn_dst == 5 && d_eq))
            return 0;
    }
    return flip ? 2 : 1;
}

void
ati_2d_reset(ati_2d_t *e)
{
    e->dp_gui_master_cntl      = 0;
    e->sc_top_left             = 0;
    e->sc_bottom_right         = 0x1fff1fff;
    e->default_sc_bottom_right = 0x1fff1fff;
    e->dp_write_mask           = 0xffffffff;
    /* The color compare registers, the mask included, default to 0
       (RRG: CLR_CMP_CNTL, pp. 3-178-3-179 / PDF 196-197). Function 0
       is always draw, so the zero mask has no effect until a
       comparator is enabled. */
    e->clr_cmp_cntl    = 0;
    e->clr_cmp_clr_src = 0;
    e->clr_cmp_clr_dst = 0;
    e->clr_cmp_mask    = 0;
    /* The AUX1_SC_ENB, AUX2_SC_ENB and AUX3_SC_ENB bits are "set to 0
       on Chip Reset" (RRG: AUX_SC_CNTL, pp. 3-156-3-157 / PDF
       174-175). */
    e->aux_sc_cntl = 0;
    memset(e->aux_sc_rect, 0, sizeof(e->aux_sc_rect));
}

/* Apply a DP_GUI_MASTER_CNTL value: load the defaults its control bits
   ask for, run its clear and set actions, and copy its mapped fields to
   DP_MIX and DP_DATATYPE (RRG: DP_GUI_MASTER_CNTL, pp. 3-171-3-174 /
   PDF 189-192). Every GMC write, from a register write or a packet,
   comes through here. */
void
ati_2d_apply_gmc(ati_2d_t *e, uint32_t gmc)
{
    const uint32_t src_dt_mask = e->chip->src_clut ? 7u : 3u;
    const uint32_t src_dt      = (uint32_t) ATI_2D_GMC_SRC_DATATYPE(gmc)
        | ((e->chip->src_clut && (gmc & ATI_2D_GMC_3D_FCN_EN)) ? 4u : 0u);

    e->dp_gui_master_cntl = gmc;

    /* The chip's own reaction first: the Rage 128 loads the default
       surfaces here and clears its 3D function state. */
    if (e->chip->gmc_written)
        e->chip->gmc_written(e, gmc);

    /* A chip that resolves the defaults as an op uses them leaves the
       scissors alone (ati_2d_clip). */
    if (!e->chip->defaults_at_use && !(gmc & ATI_2D_GMC_SRC_CLIP_LEAVE)) {
        /* "(SRC_SC_RIGHT, SRC_SC_BOTTOM) = (DEFAULT_SC_BOTTOM_RIGHT)"
           (RRG: DP_GUI_MASTER_CNTL, p. 3-172 / PDF 190). */
        e->src_sc_right  = e->default_sc_bottom_right & 0x3fff;
        e->src_sc_bottom = (e->default_sc_bottom_right >> 16) & 0x3fff;
    }
    if (!e->chip->defaults_at_use && !(gmc & ATI_2D_GMC_DST_CLIP_LEAVE)) {
        e->sc_top_left     = 0;
        e->sc_bottom_right = e->default_sc_bottom_right;
    }
    if (gmc & ATI_2D_GMC_WR_MSK_DIS) {
        /* GMC_WR_MSK_DIS: "set DP_WRITE_MSK/CLR_CMP_MSK to 0xffffffff",
           both masks (RRG: DP_GUI_MASTER_CNTL, p. 3-174 / PDF 192). */
        e->dp_write_mask = 0xffffffff;
        e->clr_cmp_mask  = 0xffffffff;
    }
    if (gmc & ATI_2D_GMC_CLR_CMP_CNTL_DIS)
        /* GMC_CLR_CMP_CNTL_DIS: "clear CLR_CMP_FCN_DST, CLR_CMP_FCN_SRC",
           only the two function fields; CLR_CMP_SRC is kept (RRG:
           DP_GUI_MASTER_CNTL, p. 3-174 / PDF 192). */
        e->clr_cmp_cntl &= ~0x00000707u;
    if (gmc & ATI_2D_GMC_AUX_CLIP_DIS)
        /* GMC_AUX_CLIP_DIS: "clear all AUXn_SC_ENB bits", bits 0, 2 and
           4; the mode bits 1, 3 and 5 are kept (RRG: DP_GUI_MASTER_CNTL,
           p. 3-174 / PDF 192). */
        e->aux_sc_cntl &= ~ATI_2D_AUX_SC_ENB_MASK;

    /* Copy the mapped GMC fields to the registers the executors read:
       GMC_ROP3 and DP_SRC_SOURCE to DP_MIX; the destination, brush and
       source datatypes to DP_DATATYPE [3:0], [11:8] and [17:16], with a
       source CLUT GMC_SRC_DATATYPE2 to [18] (M6 RRG: DP_GUI_MASTER_CNTL,
       p. 2-94); GMC_BYTE_PIX_ORDER and GMC_CONVERSION_TEMP to
       DP_DATATYPE [30] and [31] (RRG: DP_GUI_MASTER_CNTL, pp.
       3-173-3-174 / PDF 191-192). */
    e->dp_mix = (e->dp_mix & ~0x00ff0700u)
        | (gmc & 0x00ff0000u)
        | ((uint32_t) ATI_2D_GMC_SRC_SOURCE(gmc) << 8);
    e->dp_datatype = (e->dp_datatype & ~(0xc0000f0fu | (src_dt_mask << 16)))
        | (uint32_t) ATI_2D_GMC_DST_DATATYPE(gmc)
        | ((uint32_t) ATI_2D_GMC_BRUSH_TYPE(gmc) << 8)
        | (src_dt << 16)
        | (((gmc >> 14) & 1u) << 30)
        | (((gmc >> 15) & 1u) << 31);

    /* A GMC write sets DP_CNTL DST_X_DIR, DST_Y_DIR and POLY_LINE to 1
       (RRG: DP_CNTL, pp. 3-165-3-166 / PDF 183-184), so a draw after a
       reverse-direction copy runs left to right and top to bottom
       unless DP_CNTL is written again. */
    e->dp_cntl |= ATI_2D_DP_CNTL_DST_X_DIR | ATI_2D_DP_CNTL_DST_Y_DIR
        | ATI_2D_DP_CNTL_POLY_LINE;
}

/* Scissor decode: SC_TOP_LEFT and SC_BOTTOM_RIGHT hold x (left, right)
   in [13:0] and y (top, bottom) in [29:16] (RRG: SC_TOP_LEFT, p. 3-162
   / PDF 180). On the Rage 128 both bounds are inclusive, as the X driver
   programs them (xf86-video-r128 r128_accel.c, XAA version,
   R128SubsequentScanlineCPUToScreenColorExpandFill writes the last
   column and row, x2 - 1 and y + h - 1). The R100's bottom-right corner
   lies outside (xf86-video-ati radeon_accelfuncs.c
   RADEONSetClippingRectangle writes xb + 1 and yb + 1; Catalyst 6.2 on
   Windows 98 writes DEFAULT_SC_BOTTOM_RIGHT 0x01e00280 for its 640x480
   desktop), so it is moved in by one here. Where the chip takes the
   defaults as an op uses them, GMC_DST_CLIPPING clear selects the
   default scissor with top-left 0 (M6 RRG: DP_GUI_MASTER_CNTL,
   pp. 2-92-2-93). */
static void
ati_2d_clip(ati_2d_t *e, int *x0, int *y0, int *x1, int *y1)
{
    const int      dflt = e->chip->defaults_at_use && !(e->dp_gui_master_cntl & ATI_2D_GMC_DST_CLIP_LEAVE);
    const uint32_t tl   = dflt ? 0 : e->sc_top_left;
    const uint32_t br   = dflt ? e->default_sc_bottom_right : e->sc_bottom_right;
    const int      in   = e->chip->scissor_exclusive ? 1 : 0;

    /* Each bound is signed 14 bits, "range -8192 to 8191" (RRG:
       SC_LEFT, p. 3-155 / PDF 173), so a negative left or top edge
       clips nothing on that side. */
    *x0 = ati_2d_sx14(tl);
    *y0 = ati_2d_sx14(tl >> 16);
    *x1 = ati_2d_sx14(br) - in;
    *y1 = ati_2d_sx14(br >> 16) - in;
}

/* The latched destination and source surfaces an op uses: where the
   chip takes the defaults as an op uses them, GMC_DST_PITCH_OFFSET_CNTL
   and GMC_SRC_PITCH_OFFSET_CNTL clear select DEFAULT_PITCH_OFFSET (M6
   RRG: DP_GUI_MASTER_CNTL, p. 2-92). */
static const ati_2d_surface_t *
ati_2d_dst_surface(const ati_2d_t *e)
{
    return (e->chip->defaults_at_use && !(e->dp_gui_master_cntl & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE))
        ? &e->def
        : &e->dst;
}

static const ati_2d_surface_t *
ati_2d_src_surface(const ati_2d_t *e)
{
    return (e->chip->defaults_at_use && !(e->dp_gui_master_cntl & ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE))
        ? &e->def
        : &e->src;
}

/* The coordinate fields are signed 14 bits, range -8192 to 8191 (RRG:
   DST_X_Y, pp. 3-138-3-139 / PDF 156-157). ati_2d_sx14, in
   vid_ati_2d.h, sign-extends them for the 2D and 3D code alike. */

/* Auxiliary scissor test for one pixel, as the 3D path uses it: the
   enabled additive rects form a union the draw is restricted to, and
   each subtractive rect cuts its area out. The main scissor is applied
   separately and always clips. This is how the open-source GL stack
   uses the registers: Mesa sets the main scissor to the drawable (Mesa
   r128 r128_state.c r128UpdateClipping), and the DRM writes each visible
   cliprect as an additive aux rect (linux r128 DRM r128_state.c
   r128_emit_clip_rects). Bounds are inclusive and signed 14 bits.
   Callers test ATI_2D_AUX_SC_ENB_MASK first. */
int
ati_2d_aux_sc_pass(uint32_t cntl, const uint32_t rect[3][4], int x, int y)
{
    int have_add = 0;
    int in_add   = 0;

    for (int i = 0; i < 3; i++) {
        if (!(cntl & (1u << (i * 2))))
            continue;
        int in = x >= ati_2d_sx14(rect[i][0]) && x <= ati_2d_sx14(rect[i][1])
            && y >= ati_2d_sx14(rect[i][2]) && y <= ati_2d_sx14(rect[i][3]);

        if (cntl & (2u << (i * 2))) {
            if (in)
                return 0; /* subtractive: inside an excluded rect */
        } else {
            have_add = 1;
            if (in)
                in_add = 1;
        }
    }
    return have_add ? in_add : 1;
}

/* A ROP3 that does not depend on the destination: for every pattern and
   source bit pair the result is the same whether the destination bit is
   0 or 1 (each even bit of the code equals the odd bit above it): the
   stores of such an op depend only on its operands. */
static int
ati_2d_rop_dindep(uint8_t rop)
{
    return ((rop ^ (rop >> 1)) & 0x55) == 0;
}

/* A datatype (RRG: DP_GUI_MASTER_CNTL, p. 3-173 / PDF 191) as gfx3d
   stores it, of the bytes a pixel ati_2d_bpp gives. The scaler's
   YUV to RGB path reads the packed 4:2:2 types' bytes as 11 Y0 U Y1 V
   and 12 U Y0 V Y1, which is modeled. The 8 bpp types gfx3d has no
   format for take CI8. */
gfx3d_format_t
ati_2d_format(uint32_t dst_datatype)
{
    switch (dst_datatype) {
        case 3:
            return GFX3D_FMT_ARGB1555;
        case 4:
            return GFX3D_FMT_RGB565;
        case 5:
            return GFX3D_FMT_RGB888;
        case 6:
            return GFX3D_FMT_ARGB8888;
        case 7:
            return GFX3D_FMT_RGB332;
        case 8:
            return GFX3D_FMT_Y8;
        case 11:
            return GFX3D_FMT_YUYV;
        case 12:
            return GFX3D_FMT_UYVY;
        case 14:
            return GFX3D_FMT_AYUV8888;
        case 15:
            return GFX3D_FMT_ARGB4444;
        default:
            return GFX3D_FMT_CI8;
    }
}

/* The color compare (ati_2d_ccmp_setup) as gfx3d's keys and the
   outcome of each pair of matches, rop where the datapath stores. */
void
ati_2d_compare(const ati_2d_t *e, int has_src, int sbpp, int dbpp, uint8_t rop, gfx3d_blit_t *op)
{
    static const gfx3d_blit_action_t action[3] = { GFX3D_BLIT_STORE_NOTHING, GFX3D_BLIT_STORE_ROP,
                                                   GFX3D_BLIT_STORE_KEY_XOR };
    ati_2d_ccmp_t                    cc;

    ati_2d_ccmp_setup(e, has_src, sbpp, dbpp, &cc);
    op->source_key.mode = cc.src_on ? GFX3D_KEY_EQUAL : GFX3D_KEY_OFF;
    op->source_key.mask = cc.smask;
    op->source_key.key  = cc.key_src;
    op->dest_key.mode   = cc.dst_on ? GFX3D_KEY_EQUAL : GFX3D_KEY_OFF;
    op->dest_key.mask   = cc.dmask;
    op->dest_key.key    = cc.key_dst;
    op->xor_value       = cc.flip;
    for (int i = 0; i < 4; i++) {
        op->outcome[i].action = action[ati_2d_ccmp_decide(&cc, i >> 1, i & 1)];
        op->outcome[i].rop    = rop;
    }
}

/* The brush's bit order: DP_BYTE_PIX_ORDER's, except that the 8x8 mono
   brush (types 0 and 1) of a chip whose brush_8x8_lsb_first is set has
   its leftmost pixel in bit 0 either way. */
static int
ati_2d_brush_lsb_first(const ati_2d_t *e)
{
    return ati_2d_lsb_first(e) || (e->chip->brush_8x8_lsb_first && (ati_2d_brush_dt(e) <= 1));
}

/* The brush of ati_2d_brush_regs as gfx3d's pattern: an 8x8 mono
   tile, the 32x1 or 32x32 mono pattern, an 8x8 color tile of
   destination pixels, or the solid foreground when both are NULL.
   BRUSH_Y_X sets where it starts: x [4:0] and y [12:8] are the brush
   alignment, and [20:16] is the start of the line pattern pointer (SDK:
   Table F-1, p. F-16 / PDF 306; the RRG names the register only through
   GMC_LD_BRUSH_Y_X). The X driver writes it the same way
   (xf86-video-r128 r128_accel.c, XAA version,
   R128SubsequentMono8x8PatternFillRect and
   R128SubsequentDashedBresenhamLine). The alignment is added to the
   screen coordinate before the mod 8 (mod 32 for the 32-pixel
   patterns); that direction is modeled, not documented. In captured
   Windows 2000 traffic the display driver writes 8 - (origin & 7),
   always 1..8, so 8 acts as 0. The 32x1 pattern is the same on every
   row.
   DP_BYTE_PIX_ORDER "reverses the pixel order within each byte in
   monochrome modes" (RRG: DP_DATATYPE, p. 3-170 / PDF 188). The code
   applies it to the brush as well as the source: the X driver sets the
   bit for its stipples and dashes and passes the pattern bits
   LSB-first. So a row byte reads bit c instead of bit 7 - c, and a
   32-pixel row is four such bytes in memory order, pixels 0-7 from the
   low byte of the dword. With the bit set that is what the X driver's
   dashed line expects (xf86-video-r128 r128_accel.c, XAA version,
   R128SetupForDashedLine). A chip's brush_8x8_lsb_first reads the 8x8
   mono brush from bit 0 whatever the bit (ati_2d_brush_lsb_first). */
void
ati_2d_pattern(const ati_2d_t *e, int bpp, const uint8_t *mono, const uint8_t *col, int mono_la,
               gfx3d_pattern_t *p)
{
    const uint32_t pm = ati_2d_pixel_mask(bpp);

    p->kind        = GFX3D_PATTERN_SOLID;
    p->foreground  = e->dp_brush_frgd_clr & pm;
    p->background  = e->dp_brush_bkgd_clr & pm;
    p->origin_x    = (int) (e->brush_yx & 0x1f);
    p->origin_y    = (int) ((e->brush_yx >> 8) & 0x1f);
    p->lsb_first   = ati_2d_brush_lsb_first(e);
    p->transparent = mono_la;
    p->log2_width  = 3;
    p->log2_height = 3;
    if (mono && ati_2d_brush_mono32(e)) {
        p->kind        = GFX3D_PATTERN_MONO;
        p->log2_width  = 5;
        p->log2_height = ati_2d_brush_32x32(e) ? 5 : 0;
        memcpy(p->rows, mono, sizeof(uint32_t) << p->log2_height);
    } else if (mono) {
        p->kind = GFX3D_PATTERN_MONO;
        for (int r = 0; r < 8; r++)
            p->rows[r] = mono[r];
    } else if (col) {
        p->kind = GFX3D_PATTERN_COLOR;
        for (int i = 0; i < 64; i++) {
            p->pixels[i] = 0;
            memcpy(&p->pixels[i], &col[i * bpp], (size_t) bpp);
        }
    }
}

/* The state of a 2D operation in the latched destination's format: the
   scissor and the subtractive auxiliary scissors as its clip, the write
   mask, and the color compare with rop where the datapath stores,
   has_src whether the op has a source the compare can see. The
   destination, pattern and source are the caller's.
   An additive aux rect combines "with other destination SCISSORs with
   'OR'" (RRG: AUX_SC_CNTL, pp. 3-156-3-157 / PDF 174-175), so it can
   only add to the area the main scissor allows; it never clips a 2D op,
   and the code does not let it widen the area past the main scissor
   either. In captured Windows traffic the OpenGL driver clears the Z
   buffer of each Quake 3 frame with an 801x609 2D paint while an
   additive AUX3 rect covering the screen is still enabled; rows 600-608
   of the paint lie outside that rect and must still be cleared. Only
   the subtractive rects cut, bounds inclusive. */
static void
ati_2d_blit_state(ati_2d_t *e, int has_src, uint8_t rop, gfx3d_blit_t *op)
{
    const uint32_t dt  = (uint32_t) ati_2d_dst_dt(e);
    const int      bpp = ati_2d_bpp(dt);
    int            cx0, cy0, cx1, cy1;

    gfx3d_blit_reset(op);
    ati_2d_clip(e, &cx0, &cy0, &cx1, &cy1);
    op->dst.format  = ati_2d_format(dt);
    op->write_mask  = e->dp_write_mask & ati_2d_pixel_mask(bpp);
    op->clip_left   = cx0;
    op->clip_top    = cy0;
    op->clip_right  = cx1 + 1;
    op->clip_bottom = cy1 + 1;
    if (e->aux_sc_cntl & ATI_2D_AUX_SC_ENB_MASK)
        for (int i = 0; i < 3; i++) {
            gfx3d_clip_rect_t *c = &op->clip_rect[op->clip_rects];

            if (!(e->aux_sc_cntl & (1u << (i * 2))) || !(e->aux_sc_cntl & (2u << (i * 2))))
                continue;
            c->left    = ati_2d_sx14(e->aux_sc_rect[i][0]);
            c->right   = ati_2d_sx14(e->aux_sc_rect[i][1]) + 1;
            c->top     = ati_2d_sx14(e->aux_sc_rect[i][2]);
            c->bottom  = ati_2d_sx14(e->aux_sc_rect[i][3]) + 1;
            c->exclude = 1;
            op->clip_rects++;
        }
    ati_2d_compare(e, has_src, bpp, bpp, rop, op);
}

/* Cuts the pixels x0 to x1, y0 to y1 (inclusive) to the op's clip
   bounds; 0 when none are left. */
static int
ati_2d_clip_box(const gfx3d_blit_t *op, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = (*x0 > op->clip_left) ? *x0 : op->clip_left;
    *y0 = (*y0 > op->clip_top) ? *y0 : op->clip_top;
    *x1 = (*x1 < (op->clip_right - 1)) ? *x1 : (op->clip_right - 1);
    *y1 = (*y1 < (op->clip_bottom - 1)) ? *y1 : (op->clip_bottom - 1);
    return (*x0 <= *x1) && (*y0 <= *y1);
}

/* The op's destination: the window of the latched destination over the
   pixels x0 to x1, y0 to y1 (clipped). Returns 0 when the op cannot be
   drawn there. */
static int
ati_2d_blit_dst(ati_2d_t *e, int x0, int y0, int x1, int y1, ati_2d_window_t *win, gfx3d_blit_t *op)
{
    if (!e->chip->window(e, ATI_2D_DST, ati_2d_dst_surface(e), ati_2d_bpp(ati_2d_dst_dt(e)), op->dst.format, x0,
                         y0, x1, y1, win))
        return 0;
    op->dst = win->surface;
    return 1;
}

/* The blit of a 2D operation over the rect at (x, y), w by h: its state
   (ati_2d_blit_state) and its destination over the part the clip
   leaves. Returns 0 when nothing is drawn. */
int
ati_2d_blit_begin(ati_2d_t *e, int x, int y, int w, int h, int has_src, uint8_t rop,
                  ati_2d_window_t *win, gfx3d_blit_t *op, gfx3d_blit_rect_t *rect)
{
    int x0 = x;
    int y0 = y;
    int x1 = x + w - 1;
    int y1 = y + h - 1;

    if ((w <= 0) || (h <= 0))
        return 0;
    ati_2d_blit_state(e, has_src, rop, op);
    if (!ati_2d_clip_box(op, &x0, &y0, &x1, &y1) || !ati_2d_blit_dst(e, x0, y0, x1, y1, win, op))
        return 0;
    memset(rect, 0, sizeof(gfx3d_blit_rect_t));
    rect->left     = x;
    rect->top      = y;
    rect->right    = x + w;
    rect->bottom   = y + h;
    op->rects      = rect;
    op->rect_count = 1;
    return 1;
}

/* A line's pattern from position phase (mod 32), one pixel a position,
   of 32 positions: the brush pointer's range (BRUSH_Y_X [20:16]). Solid
   foreground until the caller picks a kind. */
static void
ati_2d_line_pattern(const ati_2d_t *e, int bpp, int phase, gfx3d_line_pattern_t *p)
{
    const uint32_t pm = ati_2d_pixel_mask(bpp);

    memset(p, 0, sizeof(gfx3d_line_pattern_t));
    p->kind       = GFX3D_PATTERN_SOLID;
    p->length     = 32;
    p->repeat     = 1;
    p->position   = (unsigned int) phase & 31u;
    p->lsb_first  = ati_2d_lsb_first(e);
    p->foreground = e->dp_brush_frgd_clr & pm;
    p->background = e->dp_brush_bkgd_clr & pm;
}

/* Draws a line's walk through the lane; 0 when its window cannot be
   mapped or the clip leaves none of its box x0 to x1, y0 to y1, in which
   case nothing is drawn. The pattern's position is then the caller's to
   advance. */
static int
ati_2d_line_draw(ati_2d_t *e, gfx3d_blit_t *op, int x0, int y0, int x1, int y1, const gfx3d_line_walk_t *walk,
                 gfx3d_line_pattern_t *pat)
{
    ati_2d_window_t win;

    op->source.kind = GFX3D_BLIT_SRC_NONE;
    if (!ati_2d_clip_box(op, &x0, &y0, &x1, &y1) || !ati_2d_blit_dst(e, x0, y0, x1, y1, &win, op))
        return 0;
    e->chip->blit_line(e, op, walk, pat);
    if (win.stage)
        e->chip->commit(e, &win);
    return 1;
}

/* The pixels of a color source as the latched source datatype has them,
   set on op's source: the destination's (datatype 3, and the mono ones a
   memory source reads as color), or 8 bpp ones translated through the
   chip's source CLUT (5), which gfx3d widens through src_palette and
   packs to the destination format. The entries are destination pixels
   (AMD R5xx Acceleration 6.2.2.12, LOAD_PALETTE: "in destination
   format"); a destination gfx3d stores as CI8, whose pixels it does not
   pack from a color, is drawn as RGB332, a byte format whose every
   value packs back as it unpacks. Returns a source pixel's bytes; 0
   when the op is not drawn: the other CLUT datatypes (4, 6 and 7, not
   modeled), and a CLUT whose entries the destination format does not
   pack back as the CLUT holds them (the YUV formats).
   ati_2d_color_source_bytes is a source pixel's bytes alone. */
static int
ati_2d_color_source_bytes(const ati_2d_t *e)
{
    return (ati_2d_src_dt(e) == ATI_2D_SRC_DT_CLUT8) ? 1 : ati_2d_bpp(ati_2d_dst_dt(e));
}

static int
ati_2d_color_source(ati_2d_t *e, gfx3d_blit_t *op)
{
    const int       dt = ati_2d_src_dt(e);
    const uint32_t  pm = ati_2d_pixel_mask(ati_2d_bpp(ati_2d_dst_dt(e)));
    const uint32_t *clut;

    op->source.surface.format = op->dst.format;
    if (dt <= ATI_2D_SRC_DT_COLOR)
        return ati_2d_color_source_bytes(e);
    if (dt != ATI_2D_SRC_DT_CLUT8)
        return 0;
    clut = e->chip->src_clut(e);
    if (op->dst.format == GFX3D_FMT_CI8)
        op->dst.format = GFX3D_FMT_RGB332;
    for (int i = 0; i < 256; i++) {
        e->src_palette[i] = gfx3d_unpack_color(op->dst.format, clut[i] & pm, NULL);
        if (gfx3d_pack_color(op->dst.format, e->src_palette[i]) != (clut[i] & pm))
            return 0;
    }
    op->source.surface.format = GFX3D_FMT_CI8;
    op->source.convert        = GFX3D_CONVERT_CHANNELS;
    op->source.palette        = e->src_palette;
    return ati_2d_color_source_bytes(e);
}

/* The source of a blit from the latched source surface, the rect's
   top left at (sx, sy), in the source datatype's pixels: its window over
   the texels the part of the rect the clip leaves reads (the source is
   not scissored). Returns 0 when the op cannot be drawn. */
static int
ati_2d_blit_source(ati_2d_t *e, int sx, int sy, gfx3d_blit_t *op, gfx3d_blit_rect_t *rect,
                   ati_2d_window_t *win)
{
    const int bpp = ati_2d_color_source(e, op);
    const int x0  = ((rect->left > op->clip_left) ? rect->left : op->clip_left) - rect->left + sx;
    const int y0  = ((rect->top > op->clip_top) ? rect->top : op->clip_top) - rect->top + sy;
    const int x1  = ((rect->right < op->clip_right) ? rect->right : op->clip_right) - 1 - rect->left + sx;
    const int y1  = ((rect->bottom < op->clip_bottom) ? rect->bottom : op->clip_bottom) - 1 - rect->top + sy;

    if (!bpp || !e->chip->window(e, ATI_2D_SRC, ati_2d_src_surface(e), bpp, op->source.surface.format, x0, y0, x1, y1, win))
        return 0;
    op->source.kind    = GFX3D_BLIT_SRC_SURFACE;
    op->source.surface = win->surface;
    rect->src_x        = sx;
    rect->src_y        = sy;
    return 1;
}

/* Drops a window of an op that is not drawn, its staged copy unwritten. */
void
ati_2d_window_release(ati_2d_t *e, ati_2d_window_t *win)
{
    if (win->stage)
        e->chip->release(e, win);
}

/* Draws the blit through the lane, drops a staged source window and
   writes a staged destination window back. src may be NULL. */
void
ati_2d_blit_end(ati_2d_t *e, ati_2d_window_t *dst, ati_2d_window_t *src, const gfx3d_blit_t *op)
{
    e->chip->blit(e, op);
    if (src)
        ati_2d_window_release(e, src);
    if (dst->stage)
        e->chip->commit(e, dst);
}

/* Fill one rectangle through the current ROP3. Brush types 13 and 15
   paint the solid foreground color; brush types 0 and 1 expand the 8x8
   mono pattern (0 = foreground and background, 1 = foreground and leave
   alone); brush type 10 is an 8x8 color pattern in the destination
   pixel format (RRG: DP_GUI_MASTER_CNTL, p. 3-173 / PDF 191).
   The mono pattern pointer points at the two 8x8 pattern dwords, byte
   n holding row n, MSB first within the row (the Windows 98 display
   driver packs rows 0-3 into the first dword, RE: ati2draa.drv @6f9a,
   a file offset), at the one row dword of brush types 6 and 7, or at
   the 32 row dwords of brush types 8 and 9 (RRG: DP_DATATYPE, p. 3-169
   / PDF 187). The color pattern pointer points at 64
   destination-format pixels, row by row. Both are NULL for a solid
   brush. Patterns line up with the screen, offset by BRUSH_Y_X. */
static void
ati_2d_paint_rect(ati_2d_t *e, int x, int y, int w, int h,
                  const uint8_t *mono8x8, const uint8_t *col8x8, int mono_la)
{
    ati_2d_window_t   win;
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rect;

    if (!ati_2d_blit_begin(e, x, y, w, h, 0, ati_2d_rop3(e), &win, &op, &rect))
        return;
    op.source.kind = GFX3D_BLIT_SRC_NONE;
    ati_2d_pattern(e, ati_2d_bpp(ati_2d_dst_dt(e)), mono8x8, col8x8, mono_la, &op.pattern);
    ati_2d_blit_end(e, &win, NULL, &op);
}

/* Line segment from two endpoints (Bresenham), with the brush as the
   ROP3 pattern operand, clipped by the scissor. The last pixel follows
   DP_CNTL.DST_LAST_PEL (RRG: DP_CNTL, p. 3-165 / PDF 183). At its
   default of 0 the last pixel is not drawn, so the joint between two
   polyline segments is drawn once (which matters under XOR), and the
   endpoint Windows GDI treats as excluded is never drawn. At 1 the last
   pixel is drawn and uses a pattern bit like any other pixel.
   Brush types 6 and 7 are a 32x1 line pattern: each bit, in the
   byte-wise pixel order of the 32-pixel pattern reader, picks
   foreground or background (6) or foreground or leave alone (7).
   The pattern position advances per pixel and carries on into the next
   segment (POLY_LINE "implies BRUSH tiling", RRG: DP_CNTL, p. 3-166 /
   PDF 184). pat_en 0 = solid foreground. *phase is left past the walk
   for every brush. */
static void
ati_2d_line(ati_2d_t *e, int x0, int y0, int x1, int y1,
            uint32_t pat32, int pat_en, int pat_la, int *phase)
{
    const int            dx     = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    const int            dy     = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    const int            ymajor = dy > dx;
    const int            major  = ymajor ? dy : dx;
    const int            minor  = ymajor ? dx : dy;
    gfx3d_blit_t         op;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pat;

    /* The walk in major-axis form: the minor axis steps when the error
       is positive, from 2m - M, by 2m a pixel and -2M a step. */
    memset(&walk, 0, sizeof(walk));
    walk.x         = x0;
    walk.y         = y0;
    walk.pixels    = (unsigned int) major + ((e->dp_cntl & ATI_2D_DP_CNTL_DST_LAST_PEL) ? 1u : 0u);
    walk.y_major   = ymajor;
    walk.x_step    = (x0 < x1) ? 1 : -1;
    walk.y_step    = (y0 < y1) ? 1 : -1;
    walk.error     = 2 * minor - major;
    walk.increment = 2 * minor;
    walk.decrement = -2 * major;
    ati_2d_line_pattern(e, ati_2d_bpp(ati_2d_dst_dt(e)), *phase, &pat);
    if (pat_en) {
        pat.kind        = GFX3D_PATTERN_MONO;
        pat.bits        = pat32;
        pat.transparent = pat_la;
    }
    ati_2d_blit_state(e, 0, ati_2d_rop3(e), &op);
    if (!ati_2d_line_draw(e, &op, (x0 < x1) ? x0 : x1, (y0 < y1) ? y0 : y1, (x0 > x1) ? x0 : x1,
                          (y0 > y1) ? y0 : y1, &walk, &pat))
        pat.position += walk.pixels; /* the walk still uses up its pattern bits */
    *phase = (int) pat.position;
}

/* Bresenham line started by register writes, as the X server's 2D
   driver draws lines (xf86-video-r128 r128_accel.c, XAA version,
   R128SubsequentSolidBresenhamLine and
   R128SubsequentDashedBresenhamLine). It walks the latched setup
   (DST_BRES_ERR, DST_BRES_INC, DST_BRES_DEC, DST_BRES_LNTH; RRG:
   DST_BRES_ERR, pp. 3-142-3-143 / PDF 160-161): the major axis steps
   every pixel; when the error term is positive (or zero, see the
   BRES_SIGN note below) the minor axis steps too and DST_BRES_DEC is
   added; DST_BRES_INC is added every pixel. The
   brush goes through the ROP3, scissor and write mask as in
   ati_2d_line. The guide lists five brush types for patterned
   lines (SDK: Drawing Lines, p. 4-15 / PDF 89): types 2 and 3, the 8x1
   mono pattern in the low byte of BRUSH_DATA0; types 6 and 7, the 32x1
   mono pattern in BRUSH_DATA0; and type 11, the 8x1 color pattern of
   destination-format pixels packed from BRUSH_DATA0 on. Types 2 and 6
   expand to foreground and background, 3 and 7 to foreground and leave
   alone. Any other brush type draws the solid foreground. A pattern is
   read along the line, not by screen position: the pointer starts at
   BRUSH_Y_X [20:16], "initial value used for BRUSH_X pointer in drawing
   Lines" (SDK: Table F-1, p. F-16 / PDF 306), and advances by one for
   every pixel of the walk. A 32-pixel pattern takes it mod 32; an
   8-pixel pattern taking it mod 8 is modeled, not documented. Under
   POLY_LINE the line leaves that position advanced; otherwise it is
   left alone (the X driver's dashed line writes it before every
   segment). */
/* DP_CNTL_XDIR_YDIR_YMAJOR holds the DP_CNTL [2:0] direction bits at
   other positions: DST_X_DIR [31], DST_Y_DIR [15], DST_Y_MAJOR [2]
   (RRG: DP_CNTL_XDIR_YDIR_YMAJOR, p. 3-170 / PDF 188; RRG: DP_CNTL,
   p. 3-165 / PDF 183). */
static uint32_t
ati_2d_line_dir(const ati_2d_t *e)
{
    return ((e->dp_cntl & ATI_2D_DP_CNTL_DST_X_DIR) ? ATI_2D_DP_LINE_X_DIR : 0)
        | ((e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_DIR) ? ATI_2D_DP_LINE_Y_DIR : 0)
        | ((e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_MAJOR) ? ATI_2D_DP_LINE_Y_MAJOR : 0);
}

/* End of a line: with POLY_LINE on, BRUSH_Y_X [20:16] "is reloaded from
   the current Brush pointer at the end of the line"; with it off it
   keeps its start value (SDK: Table F-1, p. F-16 / PDF 306). The walk's
   pattern position is stored whether the segment was walked or clipped
   away completely: a clipped segment still uses up its pattern
   bits, so the next dash starts where the driver expects. */
static void
ati_2d_line_phase_done(ati_2d_t *e, int pat_en, int phase)
{
    if (pat_en && (e->dp_cntl & ATI_2D_DP_CNTL_POLY_LINE))
        e->brush_yx = (e->brush_yx & ~0x001f0000u)
            | (((uint32_t) phase & 0x1fu) << 16);
}

static void
ati_2d_bres_line(ati_2d_t *e, uint32_t dir)
{
    const int bpp    = ati_2d_bpp(ati_2d_dst_dt(e));
    const int bt     = ati_2d_brush_dt(e);
    const int pat_en = (bt == 2 || bt == 3 || bt == 6 || bt == 7);
    const int col_en = (bt == 11);
    const int ptr_en = pat_en || col_en; /* the line pointer is in use */
    const int phase  = (int) ((e->brush_yx >> 16) & 0x1f);
    const int n      = (int) (e->bres_lnth & 0x3fff);
    /* The error, increment and decrement fields are [19:0] (RRG:
       DST_BRES_ERR, pp. 3-142-3-143 / PDF 160-161); << 12 then >> 12
       keeps the field and sign-extends it. */
    const int32_t        inc = (int32_t) (e->bres_inc << 12) >> 12;
    const int32_t        dec = (int32_t) (e->bres_dec << 12) >> 12;
    gfx3d_blit_t         op;
    gfx3d_line_walk_t    walk;
    gfx3d_line_pattern_t pat;
    int                  xa, ya, xb, yb;

    if (n <= 0)
        return;
    memset(&walk, 0, sizeof(walk));
    walk.x         = e->gui_dst_x;
    walk.y         = e->gui_dst_y;
    walk.pixels    = (unsigned int) n;
    walk.y_major   = (dir & ATI_2D_DP_LINE_Y_MAJOR) != 0;
    walk.x_step    = (dir & ATI_2D_DP_LINE_X_DIR) ? 1 : -1;
    walk.y_step    = (dir & ATI_2D_DP_LINE_Y_DIR) ? 1 : -1;
    walk.error     = (int32_t) (e->bres_err << 12) >> 12;
    walk.increment = inc;
    walk.decrement = dec;
    /* BRES_SIGN (RRG: DP_CNTL, p. 3-166 / PDF 184) lists two cases in
       which a zero error term counts as positive: an X-major line with
       DST_Y_DIR 0 and a Y-major line with DST_X_DIR 0. The code applies
       that rule from the direction bits; in every other case a zero
       error term does not step the minor axis. This makes a line and
       its reverse plot the same pixels, so closed outlines meet. */
    walk.step_on_zero = (!walk.y_major && (walk.y_step < 0)) || (walk.y_major && (walk.x_step < 0));

    /* The bounding box of the walk, so a destination that may live in
       AGP memory is mapped once for the whole line. */
    {
        int     px = walk.x;
        int     py = walk.y;
        int32_t pe = walk.error;

        xa = xb = px;
        ya = yb = py;
        for (int i = 0; i < n; i++) {
            xa = (px < xa) ? px : xa;
            xb = (px > xb) ? px : xb;
            ya = (py < ya) ? py : ya;
            yb = (py > yb) ? py : yb;
            if (walk.step_on_zero ? (pe >= 0) : (pe > 0)) {
                if (walk.y_major)
                    px += walk.x_step;
                else
                    py += walk.y_step;
                pe += dec;
            }
            pe += inc;
            if (walk.y_major)
                py += walk.y_step;
            else
                px += walk.x_step;
        }
    }

    /* The pattern is read along the line: types 2 and 3 the 8x1 mono row
       in the low byte of BRUSH_DATA0, which repeated in all four bytes
       reads through the 32-pixel reader as pixel (pointer mod 8) of that
       byte under either byte order; 6 and 7 the 32x1 pattern; 11 the 8x1
       color pattern, 8 destination-format pixels packed from BRUSH_DATA0
       on, the packet layout (SDK: Table F-2, pp. F-16-F-17 / PDF
       306-307), the pointer mod 8 picking one, which is modeled, not
       documented. */
    ati_2d_line_pattern(e, bpp, phase, &pat);
    if (pat_en) {
        pat.kind        = GFX3D_PATTERN_MONO;
        pat.bits        = (bt == 2 || bt == 3) ? (e->brush_data[0] & 0xffu) * 0x01010101u : e->brush_data[0];
        pat.transparent = (bt == 3 || bt == 7);
    } else if (col_en) {
        pat.kind = GFX3D_PATTERN_COLOR;
        for (int i = 0; i < 8; i++)
            memcpy(&pat.colors[i], (const uint8_t *) e->brush_data + i * bpp, (size_t) bpp);
    }
    ati_2d_blit_state(e, 0, ati_2d_rop3(e), &op);
    if (!ati_2d_line_draw(e, &op, xa, ya, xb, yb, &walk, &pat))
        pat.position += walk.pixels; /* the walk still uses up its pattern bits */
    ati_2d_line_phase_done(e, ptr_en, (int) pat.position);
}

/* Screen-to-screen blit through the ROP3. A register-started copy
   (walked) walks from its start corners in DP_CNTL's directions and
   reads what the walk has already written, with no buffer, so a copy
   whose directions go against the overlap repeats rows (ati-tests'
   overlapping-blit fixtures: video memory dumped from real cards, one
   set its Rage 128 and R100 tests both compare against; rop3.c
   test_r128_overlapping_mem_blit, test_r100_overlapping_mem_blit). A
   packet blit carries no direction; it reads the source as card memory
   held it before the rect (GFX3D_BLIT_AS_COPIED), its hardware order
   not known. A ROP that uses the pattern takes it from the brush:
   pat8x8 or col8x8 gives the pattern value per destination pixel, lined
   up with the screen as in the paint executors (both NULL = solid
   foreground). The source window is staged even for a ROP that does
   not read it, so the op is skipped whenever it cannot be. */
static void
ati_2d_blit_rect_pat(ati_2d_t *e, int sx, int sy, int dx, int dy,
                     int w, int h, const uint8_t *pat8x8,
                     const uint8_t *col8x8, int mono_la, int walked)
{
    ati_2d_window_t   dst;
    ati_2d_window_t   src;
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rect;

    if (!ati_2d_blit_begin(e, dx, dy, w, h, 1, ati_2d_rop3(e), &dst, &op, &rect))
        return;
    if (!ati_2d_blit_source(e, sx, sy, &op, &rect, &src)) {
        ati_2d_window_release(e, &dst); /* nothing written yet */
        return;
    }
    ati_2d_pattern(e, ati_2d_bpp(ati_2d_dst_dt(e)), pat8x8, col8x8, mono_la, &op.pattern);
    op.order = walked ? GFX3D_BLIT_WALKED : GFX3D_BLIT_AS_COPIED;
    if (walked) {
        op.x_reverse = !(e->dp_cntl & ATI_2D_DP_CNTL_DST_X_DIR);
        op.y_reverse = !(e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_DIR);
    }
    ati_2d_blit_end(e, &dst, &src, &op);
}

/* Transparent (color-keyed) screen-to-screen blit, packet 0x9c
   (R128_CCE_PACKET3_CNTL_TRANS_BITBLT in xf86-video-r128).
   Same datapath as ati_2d_blit_rect_pat, plus a per-pixel key test
   from the color compare values the packet carries: a source pixel
   that equals the key (under the mask) is skipped (key_eq_skip = 1, as
   CLR_CMP_FN_SRC 5, draw when not equal) or is the only kind drawn
   (key_eq_skip = 0, as CLR_CMP_FN_SRC 4) (RRG: CLR_CMP_CNTL,
   pp. 3-178-3-179 / PDF 196-197). Overlapping rects are walked pixel
   by pixel, top to bottom and left to right, each reading what the
   pixels before it wrote (GFX3D_BLIT_WALKED): in captured Windows 98
   traffic (Age of Empires II) the packet copies an on-screen area to a
   separate offscreen buffer.
   The packet is built by the Windows 98 Direct3D/DirectDraw driver
   with a fixed 12-dword payload (RE: ati3draa.dll @b00ba268). */
static void
ati_2d_blit_rect_key(ati_2d_t *e, int sx, int sy, int dx, int dy, int w, int h,
                     uint32_t key, uint32_t kmask, int key_eq_skip)
{
    ati_2d_window_t   dst;
    ati_2d_window_t   src;
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rect;
    const int         bpp = ati_2d_bpp(ati_2d_dst_dt(e));

    if (!ati_2d_blit_begin(e, dx, dy, w, h, 1, ati_2d_rop3(e), &dst, &op, &rect))
        return;
    if (!ati_2d_blit_source(e, sx, sy, &op, &rect, &src)) {
        ati_2d_window_release(e, &dst); /* nothing written yet */
        return;
    }
    /* the key in place of the color compare: a matching source pixel is
       skipped, or is the only kind drawn */
    op.source_key.mode = GFX3D_KEY_EQUAL;
    op.source_key.mask = kmask & ati_2d_pixel_mask(bpp);
    op.source_key.key  = key & op.source_key.mask;
    op.dest_key.mode   = GFX3D_KEY_OFF;
    for (int i = 0; i < 4; i++)
        op.outcome[i].action = ((i >> 1) == key_eq_skip) ? GFX3D_BLIT_STORE_NOTHING : GFX3D_BLIT_STORE_ROP;
    ati_2d_pattern(e, bpp, NULL, NULL, 0, &op.pattern);
    op.order = GFX3D_BLIT_WALKED;
    ati_2d_blit_end(e, &dst, &src, &op);
}

/* Bits per row of mono host data whose rows start on a byte boundary:
   the width rounded up to 8. This is the layout of DP_SRC_SOURCE 4,
   "loaded thru hosdata (linear trajectory & byte-aligned)" (RRG:
   DP_MIX, p. 3-171 / PDF 189): rows back to back, each padded to a
   byte, with a dword pad only at the end of the data. The 0x94 packet
   and the register-started host-data op both read it. */
static uint32_t
ati_2d_mono_byte_row_bits(int w)
{
    return ((uint32_t) w + 7) & ~7u;
}

/* Begins a blit of h host-data rows whose first row is on line y and
   whose rows go down the screen, or up it with up set: the rect runs
   from its top line, and under up the source is read from its last row
   there, so that its first row lands on the bottom line. A
   register-started host-data op walks DP_CNTL DST_Y_DIR's way from DST_Y
   (ati_2d_hostdata_paint); a packet's rows go down. */
static int
ati_2d_host_begin(ati_2d_t *e, int x, int y, int w, int h, int up,
                  ati_2d_window_t *dst, gfx3d_blit_t *op, gfx3d_blit_rect_t *rect)
{
    if (!ati_2d_blit_begin(e, x, up ? y - h + 1 : y, w, h, 1, ati_2d_rop3(e), dst, op, rect))
        return 0;
    if (up) {
        op->source.y.phase = (uint32_t) (h - 1);
        op->source.y.step  = UINT32_MAX; /* a row back each line down */
    }
    return 1;
}

/* Mono expansion: set bits paint the source foreground color; clear
   bits paint the source background or are left alone, by
   GMC_SRC_DATATYPE (0 = foreground and background, 1 = foreground and
   leave alone; RRG: DP_GUI_MASTER_CNTL, p. 3-174 / PDF 192). bitpitch
   is in bits (glyphs are bit-packed, host bitmaps byte-aligned). The
   bit order within each byte follows GMC_BYTE_PIX_ORDER, bit 14 (0 =
   MSB to LSB, 1 = LSB to MSB, same page). In captured Windows traffic
   the bit is always 0; the X driver sets it. The pattern operand comes
   from the brush: solid foreground, or a screen-aligned 8x8 mono or
   color pattern (pat8x8 and patcol as in ati_2d_paint_rect; both
   NULL = solid). pat_la: brush type 1, a clear pattern cell leaves the
   destination alone. The rows go down from y, or up from it with up set
   (ati_2d_host_begin). */
static void
ati_2d_mono_rect(ati_2d_t *e, int x, int y, int w, int h, int up,
                 const uint8_t *bits, uint32_t bitpitch,
                 const uint8_t *pat8x8, const uint8_t *patcol, int pat_la)
{
    const int         bpp = ati_2d_bpp(ati_2d_dst_dt(e));
    const uint32_t    pm  = ati_2d_pixel_mask(bpp);
    ati_2d_window_t   dst;
    gfx3d_memory_t    host;
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rect;

    if (!ati_2d_host_begin(e, x, y, w, h, up, &dst, &op, &rect))
        return;
    /* The expanded mono is the source operand and the brush the pattern
       operand. They must stay separate for ROP 0xB8 (S ? D : P), which
       in captured traffic draws transparent stamps through packet 0x94
       with GMC 0x74b802d8. */
    memset(&host, 0, sizeof(host));
    host.base                       = (uint8_t *) bits;
    host.size                       = (uint32_t) (((uint64_t) (h - 1) * bitpitch + (uint64_t) w + 7) >> 3);
    op.source.kind                  = GFX3D_BLIT_SRC_MONO;
    op.source.surface.buffer.memory = &host;
    op.source.surface.format        = op.dst.format;
    op.source.bit_pitch             = bitpitch;
    op.source.lsb_first             = ati_2d_lsb_first(e);
    op.source.transparent           = ati_2d_src_dt(e) != 0;
    op.source.foreground            = e->dp_src_frgd_clr & pm;
    op.source.background            = e->dp_src_bkgd_clr & pm;
    ati_2d_pattern(e, bpp, pat8x8, patcol, pat_la, &op.pattern);
    ati_2d_blit_end(e, &dst, NULL, &op);
}

/* Color host data: the source pixels come inline in the packet, as the
   source datatype has them (ati_2d_color_source), as rows of exactly w
   pixels back to back, with dword padding only at the end of the data (the layout the
   Windows 98 display driver builds; RE: ati2draa.drv @5805, a file
   offset). They are combined through the ROP3, with the brush as the
   pattern operand: solid foreground, or a screen-aligned 8x8 mono or
   color pattern (pat8x8 and patcol as in ati_2d_mono_rect); pat_la
   = brush type 1, a clear cell leaves the destination alone.
   The payload length is a second clip. In captured Windows 98 Direct3D
   traffic the uploads of the smallest mipmap levels give the 8-pixel
   tile in the size fields but carry only the level's real pixels (8
   pixels wide, 1 row, one data dword, scissor fully open), so pixels
   whose source bytes lie past avail are not written. The rows go down
   from y, or up from it with up set (ati_2d_host_begin). */
static void
ati_2d_host_color_rect(ati_2d_t *e, int x, int y, int w, int h, int up,
                       const uint8_t *px, uint32_t avail,
                       const uint8_t *pat8x8, const uint8_t *patcol,
                       int pat_la)
{
    const int         bpp = ati_2d_bpp(ati_2d_dst_dt(e));
    ati_2d_window_t   dst;
    gfx3d_memory_t    host;
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rect;
    int               sbytes;

    if (!ati_2d_host_begin(e, x, y, w, h, up, &dst, &op, &rect))
        return;
    sbytes = ati_2d_color_source(e, &op);
    if (!sbytes) {
        ati_2d_window_release(e, &dst); /* nothing written yet */
        return;
    }
    memset(&host, 0, sizeof(host));
    host.base      = (uint8_t *) px;
    host.size      = avail;
    op.source.kind = GFX3D_BLIT_SRC_SURFACE;
    memset(&op.source.surface.buffer, 0, sizeof(op.source.surface.buffer));
    op.source.surface.buffer.pitch  = (uint32_t) w * (uint32_t) sbytes; /* rows back to back */
    op.source.surface.buffer.memory = &host;
    op.source.bounded               = 1; /* the payload's length clips */
    ati_2d_pattern(e, bpp, pat8x8, patcol, pat_la, &op.pattern);
    ati_2d_blit_end(e, &dst, NULL, &op);
}

/* Span fill for packet 0x98 (R128_CCE_PACKET3_CNTL_POLYSCANLINES): rows
   of the solid or pattern brush through the ROP3. Each entry is a span
   count, (h << 16) | y, then (x_right << 16) | x_left per span (SDK:
   Table F-28, p. F-39 / PDF 329), with x_right excluded. The SDK does
   not say whether the end is included; the exclusive end is taken from
   captured Windows traffic: a window's 3D frame drawn as nested 1-pixel
   spans (top edge 230..617 in one color, right edge column 617 in
   another, inner area 231..616) fits only if x_right is excluded. */
static void
ati_2d_span_rect(ati_2d_t *e, int y, int h, int xl, int xr,
                 const uint8_t *mono8x8, const uint8_t *col8x8, int mono_la)
{
    if (xr <= xl || h <= 0)
        return;
    ati_2d_paint_rect(e, xl, y, xr - xl, h, mono8x8, col8x8, mono_la);
}

/* The pattern of the latched brush type (DP_DATATYPE DP_BRUSH_DATATYPE,
   RRG: DP_DATATYPE, p. 3-168 / PDF 186), from BRUSH_DATA0-63 in the
   layout of the brush packet (SDK: Table F-2, pp. F-16-F-17 / PDF
   306-307), for an op that draws with it: one started by a register
   write, a packet with no GMC dword (0x11, 0x1d), or a packet whose
   brush data the parser has just loaded into the registers.
     0, 1 -> the 8x8 mono pattern, BRUSH_DATA0 and BRUSH_DATA1
     2, 3 -> the 8x1 mono row in the low byte of BRUSH_DATA0
     4, 5 -> the 1x8 mono column in the low byte of BRUSH_DATA0
     6, 7 -> the 32x1 mono pattern, BRUSH_DATA0
     8, 9 -> the 32x32 mono pattern, BRUSH_DATA0-31
       10 -> the 8x8 color pattern in the destination format; at 24 bpp
             a pixel in the low 3 bytes of each dword, as the packet
             sends it, so BRUSH_DATA0-63
   11, 12 -> 8 destination-format pixels, an 8x1 row or a 1x8 column
     13, 15 and the reserved 14 -> no pattern, the solid foreground
   The 8x1 and 1x8 patterns and the 24 bpp tile are expanded into
   brush_tile, the 8x8 mono rows or color tile they repeat as. Even mono
   types expand clear bits to the background color and odd ones leave
   the destination alone. The packet sends the brush data in this
   layout; that the registers hold it the same way for an op started by
   register writes is modeled. */
static void
ati_2d_brush_regs(ati_2d_t *e, const uint8_t **mono, const uint8_t **col, int *mono_la)
{
    uint32_t bt  = (uint32_t) ati_2d_brush_dt(e);
    uint32_t bpp = (uint32_t) ati_2d_bpp(ati_2d_dst_dt(e));

    *mono    = NULL;
    *col     = NULL;
    *mono_la = (bt <= 9) && (bt & 1);
    switch (bt) {
        case 0:
        case 1:
        case 6:
        case 7:
        case 8:
        case 9:
            *mono = (const uint8_t *) e->brush_data;
            break;
        case 2:
        case 3:
        case 4:
        case 5:
            {
                /* 8 pixels in the low bits of the pattern dword ("the
                   pixels take the lower bits", SDK: Table F-4, p. F-18 /
                   PDF 308). The 1x8 column runs down rows 0-7 in the bit
                   order a row byte uses. */
                uint32_t m = e->brush_data[0] & 0xffu;

                for (int r = 0; r < 8; r++) {
                    int sh = ati_2d_lsb_first(e) ? r : 7 - r;

                    e->brush_tile[r] = (bt <= 3) ? (uint8_t) m
                                                 : (uint8_t) (((m >> sh) & 1u) ? 0xffu : 0x00u);
                }
                *mono = e->brush_tile;
                break;
            }
        case 10:
            if (bpp == 3) {
                /* "a 24-BPP pixel is still represented by 4 bytes" (SDK:
                   Table F-2, p. F-17 / PDF 307); the pixel is the low 3
                   bytes of its dword, blue in [7:0] as in the color
                   fields of Table F-4. */
                for (uint32_t i = 0; i < 64 * 3; i++)
                    e->brush_tile[i] = (uint8_t) (e->brush_data[i / 3] >> ((i % 3) * 8));
                *col = e->brush_tile;
            } else
                *col = (const uint8_t *) e->brush_data;
            break;
        case 11:
        case 12:
            {
                const uint8_t *src = (const uint8_t *) e->brush_data;

                for (uint32_t r = 0; r < 8; r++)
                    for (uint32_t c = 0; c < 8; c++)
                        memcpy(&e->brush_tile[(r * 8 + c) * bpp],
                               &src[(bt == 11 ? c : r) * bpp], bpp);
                *col = e->brush_tile;
                break;
            }
        default:
            break;
    }
}

/* The brush of a packet with no SETTINGS, or whose brush data the
   parser has just loaded: the latched one, with the line pattern of
   brush types 6 and 7 for a polyline. */
static void
ati_2d_brush_latched(ati_2d_t *e, const uint8_t **mono, const uint8_t **col,
                     int *mono_la, uint32_t *linepat, int *line_en)
{
    uint32_t bt = (uint32_t) ati_2d_brush_dt(e);

    ati_2d_brush_regs(e, mono, col, mono_la);
    *linepat = e->brush_data[0];
    *line_en = (bt == 6 || bt == 7);
}

/* Parse the brush data that follows the setup dwords. The dword count
   and order per brush type are those of the SDK (SDK: Table F-2,
   pp. F-16-F-17 / PDF 306-307); the Windows 98 display driver uses
   types 0, 1, 6, 7, 10, 13 and 15 (RE: ati2draa.drv @6b95, a file
   offset):
       15 -> nothing      13 -> foreground
     0, 1 -> [background] foreground, two 8x8 mono pattern dwords
     2, 3 -> [background] foreground, one 8x1 mono row
     4, 5 -> [background] foreground, one 1x8 mono column
     6, 7 -> [background] foreground, one 32x1 line pattern dword
     8, 9 -> [background] foreground, 32 rows of the 32x32 mono pattern
       10 -> 16 * bytes per pixel dwords: 8x8 color pattern in the
             destination format (64 dwords at 24 bpp)
   11, 12 -> 2 * bytes per pixel dwords: 8x1 or 1x8 color pattern
   The background color is sent only for the even type; the odd type
   leaves clear cells alone. The colors go to DP_BRUSH_BKGD_CLR and
   DP_BRUSH_FRGD_CLR and the pattern dwords to BRUSH_DATA0 on, where an
   op drawn later from the latched state finds them (packets 0x11 and
   0x1d, or a register trigger); the pattern is then read back from
   there (ati_2d_brush_regs). Type 14 takes the foreground as 13 does on
   a chip whose brush_14_solid is set. Returns 0 when the packet is too
   short and for a reserved type 14. */
static int
ati_2d_brush_data(ati_2d_t *e, uint32_t g, const uint32_t *pl,
                  uint32_t count, uint32_t *pp,
                  const uint8_t **mono, const uint8_t **col,
                  int *mono_la, uint32_t *linepat, int *line_en)
{
    uint32_t p   = *pp;
    uint32_t bt  = ATI_2D_GMC_BRUSH_TYPE(g);
    uint32_t bpp = (uint32_t) ati_2d_bpp(ATI_2D_GMC_DST_DATATYPE(g));
    uint32_t npat;

    if ((bt == 14) && e->chip->brush_14_solid)
        bt = 13;
    switch (bt) {
        case 15:
        case 13:
            npat = 0;
            break;
        case 0:
        case 1:
            npat = 2;
            break;
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
            npat = 1;
            break;
        case 8:
        case 9:
            npat = 32;
            break;
        case 10:
            npat = (bpp == 3) ? 64u : (64u * bpp + 3) / 4;
            break;
        case 11:
        case 12:
            npat = 2u * bpp;
            break;
        default:
            return 0;
    }
    if (bt == 13) {
        if (p >= count)
            return 0;
        e->dp_brush_frgd_clr = pl[p++];
    } else if (bt <= 9) {
        /* the background for the even mono types, then the foreground */
        if (p + ((bt & 1) ? 0u : 1u) >= count)
            return 0;
        if (!(bt & 1))
            e->dp_brush_bkgd_clr = pl[p++];
        e->dp_brush_frgd_clr = pl[p++];
    }
    if (p + npat > count)
        return 0;
    memcpy(e->brush_data, &pl[p], npat * sizeof(uint32_t));
    p += npat;
    ati_2d_brush_latched(e, mono, col, mono_la, linepat, line_en);
    /* GMC_LD_BRUSH_Y_X (bit 31): a BRUSH_Y_X dword follows the brush data,
       before the geometry, and the register is loaded from it (RRG:
       DP_GUI_MASTER_CNTL, p. 3-175 / PDF 193; SDK: Table F-1, p. F-16 /
       PDF 306). Without the bit the latched value stays. */
    if (g & ATI_2D_GMC_LD_BRUSH_Y_X) {
        if (p >= count)
            return 0;
        e->brush_yx = pl[p++];
    }
    *pp = p;
    return 1;
}

int
ati_2d_brush_block(ati_2d_t *e, uint32_t gmc, const uint32_t *pl, uint32_t count, uint32_t *pp)
{
    const uint8_t *mono;
    const uint8_t *col;
    int            mono_la;
    uint32_t       linepat;
    int            line_en;

    return ati_2d_brush_data(e, gmc, pl, count, pp, &mono, &col, &mono_la, &linepat, &line_en);
}

/* --- CCE type-3 packet parsers, one per opcode family ---
   What follows the leading GMC dword depends on that dword. A setup
   dword is present only when its GMC control bit says the packet
   supplies that state: bit 0 the source pitch and offset, bit 1 the
   destination pitch and offset, bit 2 one source scissor bottom-right
   dword, bit 3 the destination scissor pair (SDK: Table 4-16 and Table
   F-1, pp. F-12-F-16 / PDF 302-306). Then comes the brush data for the
   GMC brush type, then the geometry. Coordinates are x [13:0] and
   y [29:16], signed 14 bits, as in DST_Y_X and SC_TOP_LEFT (RRG:
   DST_Y_X, p. 3-139 / PDF 157; RRG: SC_TOP_LEFT, p. 3-162 / PDF 180).
   The layouts also match the packets the Windows 98 display driver
   builds.
   A parser returns 1 = consumed, 0 = malformed (the dispatcher then
   logs one UNHANDLED line). cntl says whether the packet starts with
   the GMC dword; the forms with bit 7 of the opcode clear carry none and
   start with the DATA_BLOCK. */

/* 0x91 PAINT / 0x9a PAINT_MULTI / 0x95 POLYLINE / 0x98 SPANLIST, and
   without cntl their forms with no GMC: 0x11, 0x1a, 0x15 and 0x18, drawn
   with the latched state. In captured Windows 98 traffic the display
   driver sends 0x11 with 2 dwords, one corner pair, while the latched
   GMC has bits 1 and 3 set; the form carries no setup dwords whatever
   those bits say. Captured Quake III traffic clears the screen with
   0x11. op is the CNTL opcode. */
static int
pkt3_paint(ati_2d_t *e, uint32_t op, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t       p   = 1;
    const uint8_t *pat = NULL;
    const uint8_t *col = NULL;
    int            mono_la, line_en;
    uint32_t       linepat;

    if (cntl) {
        uint32_t g = pl[0];

        ati_2d_apply_gmc(e, g);
        if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE) {
            if (p >= count)
                return 0;
            e->chip->pitch_offset(e, ATI_2D_DST, pl[p++]);
        }
        if (g & ATI_2D_GMC_DST_CLIP_LEAVE) {
            if (p + 1 >= count)
                return 0;
            e->sc_top_left     = pl[p++];
            e->sc_bottom_right = pl[p++];
        }
        if (!ati_2d_brush_data(e, g, pl, count, &p,
                               &pat, &col, &mono_la, &linepat, &line_en))
            return 0;
    } else {
        p = 0;
        ati_2d_brush_latched(e, &pat, &col, &mono_la, &linepat, &line_en);
    }
    if (op == ATI_2D_OP_POLYLINE) {
        /* Connected points, y << 16 | x (x in [13:0]). The Windows
           98 display driver copies them straight from GDI, one dword
           per point, with no closing point and no endpoint
           adjustment (RE: ati2draa.drv @82c6, a file offset). */
        int phase = (int) ((e->brush_yx >> 16) & 0x1f);

        for (; p + 1 < count; p++)
            ati_2d_line(e,
                        ati_2d_sx14(pl[p]),
                        ati_2d_sx14(pl[p] >> 16),
                        ati_2d_sx14(pl[p + 1]),
                        ati_2d_sx14(pl[p + 1] >> 16),
                        linepat, line_en, mono_la, &phase);
        ati_2d_line_phase_done(e, line_en, phase);
        return 1;
    }
    if (op == ATI_2D_OP_SPANLIST) {
        /* An entry count, then per entry: a span count,
           (h << 16) | y, and (x_right << 16) | x_left per span
           (SDK: Tables F-27 and F-28, p. F-39 / PDF 329), x_right
           excluded. The Windows 98 display driver sends
           either one entry of height 1 with up to wCount - 1 spans
           (its style 4) or several entries with h = y1 - y0 (its
           style 5); a span count of 0 is allowed (RE: ati2draa.drv
           @bb8d and @bea6, file offsets). */
        uint32_t nent;

        if (p >= count)
            return 1; /* a setup-only 0x98 (the Windows 2000 driver's
                         DrvFillPath sends one): it latches the state for
                         the 0x1d packets that follow; nothing to draw,
                         and not an UNHANDLED */
        nent = pl[p++];
        for (uint32_t n = 0; n < nent && p + 1 < count; n++) {
            uint32_t nspan = pl[p++];
            int      yy    = ati_2d_sx14(pl[p]);
            int      hh    = (pl[p] >> 16) & 0x3fff;

            p++;
            for (uint32_t s = 0; s < nspan && p < count; s++, p++)
                ati_2d_span_rect(e, yy, hh,
                                 ati_2d_sx14(pl[p]),
                                 ati_2d_sx14(pl[p] >> 16),
                                 pat, col, mono_la);
        }
        return 1;
    }
    for (; p + 1 < count; p += 2) {
        int x, y, w, h;

        if (op == ATI_2D_OP_PAINT) {
            /* Corner pair: top-left and bottom-right, each
               y << 16 | x (x in [13:0]) (SDK: Table F-7, p. F-20 /
               PDF 310). The SDK does not say whether the bottom-right
               corner is included; it is excluded here. In captured
               traffic both ATI 3D drivers (Direct3D and
               OpenGL) clear a W x H surface with bottom-right (W, H)
               and place the next allocation right after it; reading
               the corner as inclusive paints row H over that
               allocation, which showed as stripes across Quake 3
               textures. The scissor stays inclusive (the display
               driver's builders subtract 1 only from it).
               Each coordinate is read as a signed 16-bit field. The
               SDK gives the range as -8192 to 8191 and asks for bits
               14 and 15 to be copies of bit 13, so any value in range
               reads the same as a 14-bit field. The Windows 95 display
               driver breaks that rule on purpose: to erase a text line
               it sends 0x7fff as the right edge, meaning "as far as the
               scissor allows". Cut to 14 bits, that value is 0x3fff, or
               -1, so the rect would have a negative width and nothing
               would be erased; read as 16 bits it is 32767, and the
               scissor trims it to the line. Reading the sign from bit
               15 is modeled, not documented. */
            x = (int16_t) (pl[p] & 0xffff);
            y = (int16_t) (pl[p] >> 16);
            w = (int16_t) (pl[p + 1] & 0xffff) - x;
            h = (int16_t) (pl[p + 1] >> 16) - y;
        } else {
            /* Position x << 16 | y and size w << 16 | h (SDK: Table
               F-32, pp. F-41-F-42 / PDF 331-332), exact sizes: in
               captured traffic all 368 such rects fit the scissor
               sent with them. */
            x = ati_2d_sx14(pl[p] >> 16);
            y = ati_2d_sx14(pl[p]);
            w = (pl[p + 1] >> 16) & 0x3fff;
            h = pl[p + 1] & 0x3fff;
        }
        ati_2d_paint_rect(e, x, y, w, h, pat, col, mono_la);
    }
    return 1;
}

/* The SETTINGS of a 2D packet (SDK: Tables 4-15 and F-1, pp. F-12-F-16 /
   PDF 302-306): with cntl, the GMC dword, the setup dwords its bits ask
   for in the SDK's order and the brush data for its brush type; *pp is
   left at the DATA_BLOCK. Without cntl, the packet is a form with bit 7
   of its opcode clear, which carries no SETTINGS: *pp is 0 and the
   latched GUI state draws, with the latched brush. Returns 0 for a
   short packet. */
static int
pkt3_settings(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count, uint32_t *pp,
              const uint8_t **pat, const uint8_t **col, int *mono_la, uint32_t *linepat,
              int *line_en)
{
    uint32_t p = 1;
    uint32_t g;

    if (!cntl) {
        *pp = 0;
        ati_2d_brush_latched(e, pat, col, mono_la, linepat, line_en);
        return 1;
    }
    if (count < 1)
        return 0;
    g = pl[0];
    ati_2d_apply_gmc(e, g);
    if (g & ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE) {
        if (p >= count)
            return 0;
        e->chip->pitch_offset(e, ATI_2D_SRC, pl[p++]);
    }
    if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE) {
        if (p >= count)
            return 0;
        e->chip->pitch_offset(e, ATI_2D_DST, pl[p++]);
    }
    if (g & ATI_2D_GMC_SRC_CLIP_LEAVE) {
        /* One dword: the source scissor bottom-right. The source
           scissor has no top-left: its default load sets only
           SRC_SC_RIGHT and SRC_SC_BOTTOM (RRG: DP_GUI_MASTER_CNTL,
           p. 3-172 / PDF 190), and the packet carries one dword for
           it (SDK: Table F-1, p. F-15 / PDF 305).
           The Windows 98 display driver always sends the source
           origin plus the size, without subtracting 1 (RE:
           ati2draa.drv @4e70, a file offset), so it never clips
           inside the blit; it is only latched. */
        if (p >= count)
            return 0;
        e->src_sc_right  = pl[p] & 0x3fff;
        e->src_sc_bottom = (pl[p] >> 16) & 0x3fff;
        p++;
    }
    if (g & ATI_2D_GMC_DST_CLIP_LEAVE) {
        /* Destination scissor pair. Unlike its 0x94, 0x95 and 0x98
           builders, the Windows 98 display driver's blit builder
           does not subtract 0x10001 (RE: ati2draa.drv @4e8b, a file
           offset): the bottom-right it sends is the destination plus
           the size, one past the rect. Read as inclusive, that is one
           pixel of slack, never a wrong clip. */
        if (p + 1 >= count)
            return 0;
        e->sc_top_left     = pl[p++];
        e->sc_bottom_right = pl[p++];
    }
    /* ROPs that use both pattern and source (0xB8 and 0xE2, for
       example) carry brush data before the blit triples (RE:
       ati2draa.drv @4fe2, a file offset); the parsed mono or color
       pattern is the blit's pattern operand per destination pixel. */
    if (!ati_2d_brush_data(e, g, pl, count, &p, pat, col, mono_la, linepat, line_en))
        return 0;
    *pp = p;
    return 1;
}

/* Packets 0x28 (the Rage 128's BLIT_MULTI), 0x92
   (ATI_2D_OP_BITBLT) and 0x9b (ATI_2D_OP_BITBLT_MULTI),
   and their forms without the GMC, 0x12 and 0x1b: the SETTINGS, then
   (src x_y, dst x_y, width_height) triples. The Windows 2000 OpenGL
   driver presents every frame with 0x1b, after type-0 writes of
   DP_GUI_MASTER_CNTL, SRC_PITCH_OFFSET and DST_PITCH_OFFSET (RE:
   atioglaa.dll @69005e1c and @69063a44, header 0xc0021b00); if the
   packet is dropped, the driver's swap chain stalls and the game
   stops. */
int
ati_2d_blit_multi(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t       p;
    const uint8_t *pat, *col;
    int            mono_la, line_en;
    uint32_t       linepat;

    if (!pkt3_settings(e, cntl, pl, count, &p, &pat, &col, &mono_la, &linepat, &line_en))
        return 0;
    if ((count - p) % 3)
        return 0;
    /* (src x_y, dst x_y, width_height) triples, x and width in [29:16]
       (SDK: Table F-34, p. F-42 / PDF 332). */
    for (; p + 2 < count; p += 3) {
        int sx = ati_2d_sx14(pl[p] >> 16);
        int sy = ati_2d_sx14(pl[p]);
        int dx = ati_2d_sx14(pl[p + 1] >> 16);
        int dy = ati_2d_sx14(pl[p + 1]);
        int w  = (pl[p + 2] >> 16) & 0x3fff;
        int h  = pl[p + 2] & 0x3fff;

        ati_2d_blit_rect_pat(e, sx, sy, dx, dy, w, h,
                             pat, col, mono_la, 0);
    }
    return 1;
}

/* Packet 0x9c (R128_CCE_PACKET3_CNTL_TRANS_BITBLT in xf86-video-r128):
   a transparent, color-keyed blit. The payload is the GMC, the setup
   dwords its bits ask for, the brush block for its brush type, then
   six dwords: CLR_CMP_CNTL, the source reference color, the
   destination reference color, the source and destination positions
   and the size (SDK: Table 4-16, Table F-1, pp. F-12-F-16 / PDF
   302-306; SDK: Table F-36, p. F-43 / PDF 333). The setup and brush
   parse is the one every other 2D packet uses, so the data block
   starts where the GMC puts it and a length alone never changes which
   slot is which. The forms the Windows drivers send all meet that
   grammar: the Windows 98 DirectDraw/Direct3D driver sets all four
   setup bits with no brush, 12 dwords (RE: ati3draa.dll @b00ba268,
   header 0xc00b9c00; the slots are filled by @b00bb3e0); the Windows
   2000 display driver sets bits 0 and 1 for its DirectDraw source-keyed
   blit, 9 dwords (RE: ati2dvaa.dll @18824, header 0xc0089c00), and
   bits 0, 1 and 3 for DrvTransparentBlt, 11 dwords, one packet per
   clip rect with the scissor pair set to that rect, bottom-right
   inclusive (RE: ati2dvaa.dll @2a55c, header 0xc00a9c00).
   The SDK puts x in [15:0] of the two positions; both drivers put x in
   [29:16], as SRC_X_Y and DST_X_Y do, and the code follows them. The
   key test comes from the CLR_CMP_CNTL value in the payload
   (0x01000005 from the Windows 98 driver: source compare, function 5,
   draw when not equal), not from the GMC, whose GMC_CLR_CMP_CNTL_DIS
   clears the compare functions first; GMC_WR_MSK_DIS leaves CLR_CMP_MSK
   all ones. The Windows 2000 driver leaves leftover data or 0 in the
   destination reference slot, which is harmless while its destination
   compare function is 0. 0x1c is the form without the GMC. */
static int
pkt3_trans_bitblt(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t       p;
    const uint8_t *pat, *col;
    int            mono_la, line_en;
    uint32_t       linepat;
    int            sx, sy, dx, dy, w, h;

    if (!pkt3_settings(e, cntl, pl, count, &p, &pat, &col, &mono_la, &linepat, &line_en))
        return 0;
    if (count != p + 6)
        return 0;
    e->clr_cmp_cntl    = pl[p];
    e->clr_cmp_clr_src = pl[p + 1]; /* the key */
    e->clr_cmp_clr_dst = pl[p + 2];
    sx                 = ati_2d_sx14(pl[p + 3] >> 16);
    sy                 = ati_2d_sx14(pl[p + 3]);
    dx                 = ati_2d_sx14(pl[p + 4] >> 16);
    dy                 = ati_2d_sx14(pl[p + 4]);
    w                  = (pl[p + 5] >> 16) & 0x3fff;
    h                  = pl[p + 5] & 0x3fff;
    if (w <= 0 || h <= 0)
        return 1;
    /* A source-only compare with function 4 or 5 takes the keyed
       walk (its rule of no row buffer for overlap was checked against
       captured traffic); any other latched
       compare state runs through the ordinary blit, whose output
       stage applies the same test, with the packet's brush as the
       pattern operand the way pkt3_bitblt runs it. */
    {
        int kb = ati_2d_bpp(
            ati_2d_dst_dt(e));
        ati_2d_ccmp_t cc;
        int           cca = ati_2d_ccmp_setup(e, 1, kb, kb, &cc);

        if (cca && cc.src_on && (cc.fn_src == 4 || cc.fn_src == 5)
            && (!cc.dst_on || cc.fn_dst == 0))
            ati_2d_blit_rect_key(e, sx, sy, dx, dy, w, h,
                                 cc.key_src, cc.smask,
                                 cc.fn_src == 5);
        else
            ati_2d_blit_rect_pat(e, sx, sy, dx, dy, w, h,
                                 pat, col, mono_la, 0);
    }
    return 1;
}

/* Packet 0x93 (ATI_2D_OP_SMALLTEXT): the foreground color, the
   base position y << 16 | x (y is the text baseline), then per glyph a
   geometry dword (dX [7:0], the step from the previous glyph; dY [15:8],
   the glyph top's distance above the baseline; W [23:16]; H [31:24],
   which the SDK prints as [31:25]) and ceil(W * H / 32) dwords of
   bit-packed rows, MSB first (SDK: Tables F-9 and F-10, pp. F-21-F-22 /
   PDF 311-312). Some R100 microcode builds take a second header dword
   after the geometry (the chip's glyph_headers): ATI's 4.13.7189 Windows
   98 driver sends the geometry with dX and dY swapped there, and +1 where
   the first has -1 for a leading space. The first places the glyphs
   inside the scissor the driver sets round the text, so it is the one
   read; what the chip takes from the second is not known. The SDK does
   not say dX and dY are signed; they are read as signed bytes because
   in captured Windows 98 traffic 0xff means -1 (a kerning step, or ink
   below the baseline: an underscore is a 6x1 glyph with dY -1). Read
   unsigned, they put the pen or the glyph outside the scissor and the
   text disappears. 0x13 is the form without the GMC. */
static int
pkt3_smalltext(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t p       = cntl ? 1 : 0;
    unsigned headers = e->chip->glyph_headers ? e->chip->glyph_headers(e) : 1;
    int      x, y;

    if (cntl) {
        uint32_t g = pl[0];

        ati_2d_apply_gmc(e, g);
        if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE) {
            if (p >= count)
                return 0;
            e->chip->pitch_offset(e, ATI_2D_DST, pl[p++]);
        }
        if (g & ATI_2D_GMC_DST_CLIP_LEAVE) {
            if (p + 1 >= count)
                return 0;
            e->sc_top_left     = pl[p++];
            e->sc_bottom_right = pl[p++];
        }
    }
    if (p + 1 >= count)
        return 0;
    e->dp_src_frgd_clr = pl[p++]; /* glyph color: DP_SRC_FRGD_CLR */
    x                  = ati_2d_sx14(pl[p]);
    y                  = ati_2d_sx14(pl[p] >> 16);
    p++;
    while ((count - p) >= headers) {
        uint32_t geom   = pl[p];
        int      adv    = (int8_t) (geom & 0xff);
        int      ascent = (int8_t) ((geom >> 8) & 0xff);
        int      w      = (geom >> 16) & 0xff;
        int      h      = (geom >> 24) & 0xff;
        uint32_t nd     = ((uint32_t) w * h + 31) / 32;

        p += headers;
        x += adv;
        if (w == 0 || h == 0) /* space: pen advance, no bitmap */
            continue;
        if (count - p < nd) {
            break;
        }
        ati_2d_mono_rect(e, x, y - ascent, w, h, 0,
                         (const uint8_t *) &pl[p], (uint32_t) w,
                         NULL, NULL, 0);
        p += nd;
    }
    return 1;
}

/* Packet 0x94 (R128_CCE_PACKET3_CNTL_HOSTDATA_BLT in xf86-video-r128):
   bitmaps sent inline, mono or color (SDK: Tables F-12 and
   F-13, pp. F-24-F-25 / PDF 314-315). */
static int
pkt3_hostdata_blt(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t       p = 1;
    uint32_t       g = cntl ? pl[0] : e->dp_gui_master_cntl;
    int            x, y, w, h;
    uint32_t       nd;
    uint32_t       srcdt;
    const uint8_t *bpat = NULL;
    const uint8_t *bcol = NULL;
    int            bmono_la, bline_en;
    uint32_t       blinepat;

    if (cntl) {
        ati_2d_apply_gmc(e, g);
        if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE) {
            if (p >= count)
                return 0;
            e->chip->pitch_offset(e, ATI_2D_DST, pl[p++]);
        }
        if (g & ATI_2D_GMC_SRC_CLIP_LEAVE) {
            /* One dword, the source scissor bottom-right, the same slot
               the blit packets carry. The Windows 98 display driver's
               upload of a device-independent bitmap to 8 bpp (a
               palette-index image staged for the scaler) sends it; the
               stamp forms do not. If it were not read, the destination
               scissor pair and the color pair would shift by one dword
               and the size would read as 0x0. */
            if (p >= count)
                return 0;
            e->src_sc_right  = pl[p] & 0x3fff;
            e->src_sc_bottom = (pl[p] >> 16) & 0x3fff;
            p++;
        }
        if (g & ATI_2D_GMC_DST_CLIP_LEAVE) {
            if (p + 1 >= count)
                return 0;
            e->sc_top_left     = pl[p++];
            e->sc_bottom_right = pl[p++];
        }
    } else
        p = 0;
    /* The source datatype and the source as latched: the GMC's, or for
       the form without it (0x14) the state before, as its drawing does. */
    srcdt = (uint32_t) ati_2d_src_dt(e);
    if (ati_2d_src_source(e) == 3 && srcdt == 1) {
        /* The large-glyph text form (the Windows 98 display driver's
           ExtTextOut path for large fonts, RE: ati2draa.drv @7b2e, a
           file offset). The foreground color, then the background
           color slot (unused for leave-alone mono, and sent as 0),
           then per glyph: y << 16 | x, (h << 16) | w, the dword
           count, and that many dwords of rows packed one after
           another with no row padding (SDK: Tables F-12 and F-13,
           pp. F-24-F-25 / PDF 314-315). The test is srcdt == 1 rather
           than srcdt != 3: srcdt 0 is the BitBlt mono stamp, which
           carries its own layout and takes the path below. A 6-dword
           srcdt 1 setup packet from the Windows 2000 display driver,
           sent before its 0x19 rows, also lands here: the colors are
           latched and there are no glyph records. */
        if (p + 1 >= count)
            return 0;
        e->dp_src_frgd_clr = pl[p++];
        p++; /* background color slot, unused here */
        while (p + 2 < count) {
            x  = ati_2d_sx14(pl[p]);
            y  = ati_2d_sx14(pl[p] >> 16);
            h  = (pl[p + 1] >> 16) & 0x3fff;
            w  = pl[p + 1] & 0x3fff;
            nd = pl[p + 2];
            p += 3;
            if (w <= 0 || h <= 0 || count - p < nd)
                return 0;
            ati_2d_mono_rect(e, x, y, w, h, 0,
                             (const uint8_t *) &pl[p], (uint32_t) w,
                             NULL, NULL, 0);
            p += nd;
        }
        return 1;
    }
    /* BitBlt stamp forms. The brush data comes before the color
       pair and goes through the shared parser for every brush type.
       The common stamps carry type 13 (one solid pattern dword) or
       15 (none); in captured Windows 98 traffic at 16 bpp, patterned
       window fills arrive as type 10 stamps with ROP 0xE2 (GMC
       0x74e204aa). The form without the GMC uses the latched brush. */
    if (!cntl)
        ati_2d_brush_latched(e, &bpat, &bcol, &bmono_la, &blinepat, &bline_en);
    else if (!ati_2d_brush_data(e, g, pl, count, &p,
                                &bpat, &bcol, &bmono_la,
                                &blinepat, &bline_en))
        return 0;
    if (p + 4 >= count)
        return 0;
    /* Source color pair, foreground first (SDK: Table F-12, p. F-24 /
       PDF 314). The Windows 98 display driver stores DRAWMODE.bkColor
       then TextColor there (RE: ati2draa.drv @5988, a file offset):
       GDI expands mono 1 bits to bkColor, and the engine expands 1
       bits to DP_SRC_FRGD_CLR, so the first slot is the foreground. */
    e->dp_src_frgd_clr = pl[p++];
    e->dp_src_bkgd_clr = pl[p++];
    x                  = ati_2d_sx14(pl[p]);
    y                  = ati_2d_sx14(pl[p] >> 16);
    /* The size dword is height << 16 | width (SDK: Table F-13, p. F-24
       / PDF 314). The Windows 98 display driver builds it by rotating
       (w << 16) | h by 16 bits (RE: ati2draa.drv @59a1, a file
       offset), and the one non-square case in captured traffic
       confirms the order (GMC 0x742202fa, size 0x00140398, scissor
       (0,0)-(919,19), 575 dwords = 920 x 20 bits). */
    h  = (pl[p + 1] >> 16) & 0x3fff;
    w  = pl[p + 1] & 0x3fff;
    nd = pl[p + 2];
    p += 3;
    if (w <= 0 || h <= 0)
        return 0;
    if (!ati_2d_src_dt_mono((int) srcdt)) {
        /* Color rows, in the source datatype's pixels. The data is sized
           by the geometry, not by the dword-count slot: the Windows
           display drivers and the Linux DRM write the count in
           dwords (linux r128 DRM r128_state.c r128_cce_dispatch_blit),
           the Windows 98 Direct3D driver writes it in pixels, and
           both are shipping drivers, so the count is not used as a
           length in either unit. The scissor is the op's
           (ati_2d_clip): on the R100, GMC_DST_CLIPPING clear selects
           the default one, whatever SC_BOTTOM_RIGHT holds. The XP
           in-box driver at 32 bpp sends its taskbar this way (GMC
           54CC36F2h) right after a SET_SCISSORS round an offscreen
           icon. */
        /* A payload shorter than the clipped geometry is the Windows
           98 Direct3D driver's small-mipmap upload (the size gives
           the 8-pixel tile, the data only the level's real pixels);
           ati_2d_host_color_rect limits the write to the dwords
           present. */
        ati_2d_host_color_rect(e, x, y, w, h, 0,
                               (const uint8_t *) &pl[p],
                               (count - p) * 4, bpat, bcol, bmono_la);
    } else {
        /* Mono rows, each starting on a byte boundary. Every mono
           0x94 stamp from the Windows 98 display driver has srcdt 0
           (GMC_SRC_DATATYPE; value 2 is not defined, RRG:
           DP_GUI_MASTER_CNTL, p. 3-174 / PDF 192). Here the count
           slot is the number of packed dwords, as the 920 x 20 case
           above shows (575 dwords). */
        uint32_t rowbits = ati_2d_mono_byte_row_bits(w);

        if (count - p < nd
            || (uint64_t) nd * 4 < (uint64_t) (rowbits / 8) * (uint32_t) h)
            return 0;
        ati_2d_mono_rect(e, x, y, w, h, 0, (const uint8_t *) &pl[p],
                         rowbits, bpat, bcol, bmono_la);
    }
    return 1;
}

/* Packet 0x19 (ATI_2D_OP_HOSTROW; NEXTCHAR in the SDK,
   R128_CCE_PACKET3_NEXT_CHAR in xf86-video-r128): one bitmap
   for the host-data packet before it (0x9a with DP_SRC_SOURCE 4, color,
   from the Windows 98 display driver; 0x94 with DP_SRC_SOURCE 3, mono or
   color, from the Windows 2000 one). The payload is y << 16 | x,
   (h << 16) | w, then the raw data dwords (SDK: Table F-30, p. F-40 /
   PDF 330). There is no GMC dword: the state latched by that earlier
   packet applies. Color rows (DP_SRC_DATATYPE 3) are pixels in the
   destination format. Mono rows (0 or 1) are bit-packed glyphs, w bits
   per row packed one after another with no row padding, MSB first in
   each byte, as captured Windows 2000 glyph traffic shows (GMC
   0x73cc12fa). Packet 0x99 (R128_CCE_PACKET3_CNTL_NEXT_CHAR in
   xf86-video-r128) is the form with the SETTINGS in front, which load
   that state first. */
static int
pkt3_hostrow(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count)
{
    int            x, y, w, h;
    uint32_t       nd, srcdt, p;
    const uint8_t *pat, *col;
    int            mono_la, line_en;
    uint32_t       linepat;

    if (!pkt3_settings(e, cntl, pl, count, &p, &pat, &col, &mono_la, &linepat, &line_en))
        return 0;
    pl += p;
    count -= p;
    if (count < 2)
        return 0;
    srcdt = ati_2d_src_dt(e);
    x     = ati_2d_sx14(pl[0]);
    y     = ati_2d_sx14(pl[0] >> 16);
    h     = (pl[1] >> 16) & 0x3fff;
    w     = pl[1] & 0x3fff;
    nd    = count - 2;
    if (w <= 0 || h <= 0)
        return 0;
    if (!ati_2d_src_dt_mono((int) srcdt)) {
        if (nd * 4 < (uint32_t) w * (uint32_t) h * (uint32_t) ati_2d_color_source_bytes(e))
            return 0;
        ati_2d_host_color_rect(e, x, y, w, h, 0,
                               (const uint8_t *) &pl[2],
                               (count - 2) * 4, NULL, NULL, 0);
    } else {
        /* mono glyph: w bits per row, rows packed back to back */
        if ((uint64_t) nd * 32 < (uint64_t) w * (uint64_t) h)
            return 0;
        ati_2d_mono_rect(e, x, y, w, h, 0,
                         (const uint8_t *) &pl[2], (uint32_t) w,
                         NULL, NULL, 0);
    }
    return 1;
}

/* Packet 0x1d (R128_CCE_PACKET3_PLY_NEXTSCAN in xf86-video-r128):
   HEIGHT << 16 | TOP, then one END << 16 | START dash per
   remaining dword (SDK: Table F-38, p. F-45 / PDF 335), END excluded as
   for 0x98, drawn with the latched state; there is no GMC dword. The
   Windows 2000 display driver's DrvFillPath sends one dash of height 1
   (RE: ati2dvaa.dll @21af8, which ORs in 0x10000). The brush is the
   latched one, as for the paint started by register writes
   (ati_2d_brush_regs). */
static int
pkt3_ply_nextscan(ati_2d_t *e, const uint32_t *pl, uint32_t count)
{
    const uint8_t *mono, *col;
    int            mono_la;
    int            y, h;

    if (count < 2)
        return 0;
    ati_2d_brush_regs(e, &mono, &col, &mono_la);
    y = (int) (pl[0] & 0xffff);
    h = (int) (pl[0] >> 16);
    for (uint32_t i = 1; i < count; i++)
        ati_2d_span_rect(e, y, h, (int) (pl[i] & 0xffff),
                         (int) (pl[i] >> 16), mono, col, mono_la);
    return 1;
}

/* --- CCE / CP type-3 packet dispatch --- */

int
ati_2d_packet3(ati_2d_t *e, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    uint32_t op = ATI_PM4_T3_OPCODE(hdr);
    int      cntl;

    /* The 2D operations 0x11-0x18 and 0x1a-0x1c are the CNTL ones
       0x91-0x98 and 0x9a-0x9c without the GUI_CONTROL dword and its
       SETUP_BODY (xf86-video-r128 r128_reg.h names R128_CCE_PACKET3_PAINT
       0x11 next to R128_CCE_PACKET3_CNTL_PAINT 0x91, and so on): they
       carry only the DATA_BLOCK and draw with the latched GUI state.
       Each parser takes both forms; cntl says which. 0x19 NEXTCHAR,
       which the SDK lists in this form, and 0x99 pair the same way. Every
       other 2D operation carries the GMC dword. */
    cntl = !(op >= 0x11 && op <= 0x1c);
    if (!cntl && op != ATI_2D_OP_HOSTROW)
        op |= 0x80;
    if (cntl && count < 1)
        return 0;

    switch (op) {
        case ATI_2D_OP_PAINT:
        case ATI_2D_OP_PAINT_MULTI:
        case ATI_2D_OP_POLYLINE:
        case ATI_2D_OP_SPANLIST:
            return pkt3_paint(e, op, cntl, pl, count);

        case ATI_2D_OP_BITBLT:
            /* The Windows 98 Direct3D driver's present blit, back
               buffer to front (in captured traffic: GMC 0x32cc34ff,
               one triple, a 640x480 SRCCOPY). The Windows 98 display
               driver itself does not send 0x92. */
            /* FALLTHROUGH */
        case ATI_2D_OP_BITBLT_MULTI:
            /* 0x9b: the Linux DRM's SwapBuffers present blit, one
               (src x_y, dst x_y, width_height) triple per clip rect,
               back buffer to front (linux r128 DRM r128_state.c
               r128_cce_dispatch_swap). In captured Linux traffic it
               carries GMC 0x72cc36f3, source pitch-offset 0x14025940
               (back buffer at 0x4b2800) and destination 0x14000000
               (front buffer at 0), 300x300. */
            return ati_2d_blit_multi(e, cntl, pl, count);

        case ATI_2D_OP_TRANS_BITBLT: /* transparent color-keyed blit */
            return pkt3_trans_bitblt(e, cntl, pl, count);

        case ATI_2D_OP_SMALLTEXT:
            return pkt3_smalltext(e, cntl, pl, count);

        case ATI_2D_OP_HOSTDATA: /* inline bitmap stamp (mono or color) */
            return pkt3_hostdata_blt(e, cntl, pl, count);

        case ATI_2D_OP_HOSTROW:   /* 0x19: one host-data bitmap */
        case ATI_2D_OP_NEXT_CHAR: /* 0x99: CNTL_NEXT_CHAR */
            return pkt3_hostrow(e, cntl, pl, count);

        case ATI_2D_OP_PLY_NEXTSCAN: /* one scanline's dashes, latched state */
            return pkt3_ply_nextscan(e, pl, count);

        case ATI_2D_OP_SET_SCISSORS: /* sets the clip rectangle only */
            /* Two dwords: p0 to SC_TOP_LEFT, p1 to SC_BOTTOM_RIGHT, x in
               [13:0] and y in [29:16] (SDK: Table F-40, p. F-47 / PDF
               337; R128_CCE_PACKET3_SET_SCISSORS in
               xf86-video-r128), the same decode as the GMC bit 3
               scissor pair; the mapping matches captured Windows 2000
               traffic. There is no GMC dword and no other state
               changes. */
            if (count < 2)
                return 0;
            e->sc_top_left     = pl[0];
            e->sc_bottom_right = pl[1];
            return 1;

        default:
            return 0;
    }
}

/* --- Direct register file interface (MMIO / IOR / MM_INDEX) --- */

int
ati_2d_reg_read(ati_2d_t *e, uint32_t off, uint32_t *val)
{
    /* BRUSH_DATA0 to BRUSH_DATA63 (0x1480-0x157c) hold the brush
       pattern of every type (ati_2d_brush_regs); the 32x32 mono
       pattern takes the first 32 and the 8x8 color one at 32 bpp all 64.
       The DRM loads a polygon stipple as one type-0 burst of the first 32
       (linux r128 DRM r128_state.c r128_cce_dispatch_stipple). */
    if (off >= ATI_2D_BRUSH_DATA0 && off < ATI_2D_BRUSH_DATA0 + 64 * 4) {
        *val = e->brush_data[(off - ATI_2D_BRUSH_DATA0) >> 2];
        return 1;
    }
    /* clang-format off */
    switch (off) {
        case ATI_2D_DP_GUI_MASTER_CNTL: *val = e->dp_gui_master_cntl; return 1;
        case ATI_2D_DP_BRUSH_BKGD_CLR:  *val = e->dp_brush_bkgd_clr; return 1;
        case ATI_2D_DP_BRUSH_FRGD_CLR:  *val = e->dp_brush_frgd_clr; return 1;
        case ATI_2D_BRUSH_Y_X:          *val = e->brush_yx;          return 1;
        case ATI_2D_DP_SRC_FRGD_CLR:    *val = e->dp_src_frgd_clr; return 1;
        case ATI_2D_DP_SRC_BKGD_CLR:    *val = e->dp_src_bkgd_clr; return 1;
        case ATI_2D_CLR_CMP_CLR_SRC:    *val = e->clr_cmp_clr_src; return 1;
        case ATI_2D_CLR_CMP_CLR_DST:    *val = e->clr_cmp_clr_dst; return 1;
        case ATI_2D_CLR_CMP_CNTL:       *val = e->clr_cmp_cntl; return 1;
        case ATI_2D_CLR_CMP_MASK:       *val = e->clr_cmp_mask; return 1;
        case ATI_2D_AUX_SC_CNTL:        *val = e->aux_sc_cntl; return 1;
        case ATI_2D_AUX1_SC_LEFT ... ATI_2D_AUX3_SC_BOTTOM: {
            uint32_t idx = (off - ATI_2D_AUX1_SC_LEFT) >> 2;

            *val = e->aux_sc_rect[idx >> 2][idx & 3];
            return 1;
        }
        case ATI_2D_DP_CNTL:            *val = e->dp_cntl; return 1;
        case ATI_2D_DP_CNTL_XDIR_YDIR_YMAJOR: *val = ati_2d_line_dir(e); return 1;
        case ATI_2D_DP_DATATYPE:        *val = e->dp_datatype; return 1;
        case ATI_2D_DP_MIX:             *val = e->dp_mix; return 1;
        case ATI_2D_DP_WRITE_MASK:      *val = e->dp_write_mask; return 1;
        case ATI_2D_DEFAULT_SC_BOTTOM_RIGHT: *val = e->default_sc_bottom_right; return 1;
        case ATI_2D_SC_TOP_LEFT:        *val = e->sc_top_left; return 1;
        case ATI_2D_SC_BOTTOM_RIGHT:    *val = e->sc_bottom_right; return 1;
        /* The single-field registers read the same latches the packed
           forms use, each with its own field mask (RRG: SC_LEFT,
           pp. 3-155-3-156 / PDF 173-174). */
        case ATI_2D_DST_WIDTH:   *val = e->gui_dst_w; return 1;
        case ATI_2D_DST_HEIGHT:  *val = e->gui_dst_h; return 1;
        case ATI_2D_DST_X:       *val = (uint32_t) e->gui_dst_x & 0x3fff; return 1;
        case ATI_2D_DST_Y:       *val = (uint32_t) e->gui_dst_y & 0x3fff; return 1;
        case ATI_2D_SRC_X:       *val = (uint32_t) e->gui_src_x & 0x3fff; return 1;
        case ATI_2D_SRC_Y:       *val = (uint32_t) e->gui_src_y & 0x3fff; return 1;
        case ATI_2D_SC_LEFT:     *val = e->sc_top_left & 0x3fff; return 1;
        case ATI_2D_SC_TOP:      *val = (e->sc_top_left >> 16) & 0x3fff; return 1;
        case ATI_2D_SC_RIGHT:    *val = e->sc_bottom_right & 0x3fff; return 1;
        case ATI_2D_SC_BOTTOM:   *val = (e->sc_bottom_right >> 16) & 0x3fff; return 1;
        case ATI_2D_SRC_SC_RIGHT:  *val = e->src_sc_right; return 1;
        case ATI_2D_SRC_SC_BOTTOM: *val = e->src_sc_bottom; return 1;
        default:
            break;
    }
    /* clang-format on */
    return 0;
}

/* Bit k of a mono bit stream: byte k / 8 in memory order, and within the
   byte from the MSB on, or from the LSB with DP_BYTE_PIX_ORDER set. */
static inline int
ati_2d_bit_get(const uint8_t *b, uint32_t k, int lsb)
{
    return (b[k >> 3] >> (lsb ? (k & 7) : 7 - (k & 7))) & 1;
}

static inline void
ati_2d_bit_put(uint8_t *b, uint32_t k, int lsb, int v)
{
    uint8_t m = (uint8_t) (1u << (lsb ? (k & 7) : 7 - (k & 7)));

    b[k >> 3] = v ? (uint8_t) (b[k >> 3] | m) : (uint8_t) (b[k >> 3] & ~m);
}

/* The line the waiting op's next row lands on. */
static int
ati_2d_hostdata_line(const ati_2d_t *e)
{
    return e->hostdata_y + (e->hostdata_up ? -e->hostdata_row : e->hostdata_row);
}

/* Paint the rows of a register-started host-data op whose data is in.
   The op latched the destination rect, the source and the source
   datatype; the data arrives through HOST_DATA0 to HOST_DATA7 and
   HOST_DATA_LAST (RRG: HOST_DATA0, pp. 3-151-3-153 / PDF 169-171) and
   the engine draws it as it comes, through its FIFO. Source 3 is
   "loaded thru hostdata (linear trajectory)" (RRG: DP_MIX, p. 3-171 /
   PDF 189): mono data is then one bit stream, w bits per row and rows
   back to back with no padding, as the 0x19 packet path reads it. The X
   driver always pads the blit width to a multiple of 32 and cuts the
   extra pixels with the scissor (xf86-video-r128 r128_accel.c, XAA
   version, R128SubsequentScanlineCPUToScreenColorExpandFill), so each
   of its rows ends on a dword and the stream gives the same bits as
   rows padded to a dword boundary. Source 4 adds "byte-aligned" to the
   same text: each mono row starts on a byte boundary, the layout the
   0x94 packet reads (ati_2d_mono_byte_row_bits). Sources 5 to 7 are
   not documented; their mono rows are padded to a dword boundary, which
   is modeled. Color pixels are the source datatype's, rows of exactly w
   pixels back to back, as in the packet. A row
   is drawn once all of it is in (the pixels of a row still arriving
   wait: modeled); at the end of the data, last set, a color row that
   came in short is drawn as far as its pixels go, and a short mono row
   is not drawn (a chip with the host-data ring has completed the op
   from it by then). The mono and color executors do the drawing.
   The first row lands on DST_Y and the rows after it go down, or up
   under DP_CNTL DST_Y_DIR 0, cut by the scissor as ever: ati-tests'
   host_data_ltr_btt fixtures (Chad Jablonski's ati-tests, GPL-2.0-or-
   later; host_data.c do_clipping, video memory dumped from real cards,
   the set its Rage 128 and R100 tests share) are the top-to-bottom
   mono picture upside down. Color rows take the same walk; ati-tests
   calls bottom-to-top color "strange" on hardware and has no fixture
   of it. Under DST_X_DIR 0 the rows still go right from DST_X: the
   right-to-left fixtures follow no rule found. */
static void
ati_2d_hostdata_paint(ati_2d_t *e, int last)
{
    int      rows = e->hostdata_rowbits ? (int) (e->hostdata_nbits / e->hostdata_rowbits) : 0;
    uint32_t done;

    if (rows > e->hostdata_h - e->hostdata_row)
        rows = e->hostdata_h - e->hostdata_row;
    if (rows > 0) {
        if (!ati_2d_src_dt_mono(e->hostdata_srcdt))
            ati_2d_host_color_rect(e, e->hostdata_x, ati_2d_hostdata_line(e), e->hostdata_w, rows,
                                   e->hostdata_up, e->hostdata_buf,
                                   (uint32_t) rows * e->hostdata_rowbits / 8, NULL, NULL, 0);
        else
            ati_2d_mono_rect(e, e->hostdata_x, ati_2d_hostdata_line(e), e->hostdata_w, rows,
                             e->hostdata_up, e->hostdata_buf, e->hostdata_rowbits, NULL, NULL, 0);
        e->hostdata_row += rows;
    }
    done = (uint32_t) rows * e->hostdata_rowbits;
    if (last && !ati_2d_src_dt_mono(e->hostdata_srcdt) && e->hostdata_row < e->hostdata_h
        && e->hostdata_nbits > done)
        ati_2d_host_color_rect(e, e->hostdata_x, ati_2d_hostdata_line(e), e->hostdata_w, 1,
                               e->hostdata_up, e->hostdata_buf + done / 8,
                               (e->hostdata_nbits - done) / 8, NULL, NULL, 0);
    /* Drop the bits drawn; the rest starts the next row. */
    if (!done)
        return;
    e->hostdata_nbits -= done;
    if (!(done & 7))
        memmove(e->hostdata_buf, e->hostdata_buf + done / 8, (e->hostdata_nbits + 7) / 8);
    else
        for (uint32_t k = 0; k < e->hostdata_nbits; k++)
            ati_2d_bit_put(e->hostdata_buf, k, e->hostdata_lsb,
                           ati_2d_bit_get(e->hostdata_buf, done + k, e->hostdata_lsb));
}

/* What a finished draw leaves in the destination position. DST_X_TILE
   and DST_Y_TILE enable "rectangular tiling" in x and y (RRG: DP_CNTL,
   p. 3-165 / PDF 183); the Rage 128 guide says no more. The Rage Pro
   guide gives the rule: after a blit, with the tile bit set the position
   moves by the width (or height), forward or back by the direction bit;
   with it clear the position goes back to its value before the draw
   (Rage Pro guide, sec. 6.2.4). Leaving the latch alone already does
   the second case. "Blit" there means the rectangle draws as opposed to
   lines. The move applies to the latched coordinate, offset included: a
   reverse walk starts at the far edge and steps back from there. No
   captured traffic sets either bit, so two readings here are this
   code's own: that a fill with no source also moves, and that the move
   adds to the y step DST_WIDTH_X_INCY makes (the Rage Pro has no such
   register, so no guide covers the pair). The result wraps to the
   signed 14-bit field, "range -8192 to 8191" (RRG: DST_X, p. 3-138 /
   PDF 156), so the next draw starts from what the register holds, not
   from an int that ran past it. */
static void
ati_2d_dst_traj_advance(ati_2d_t *e, int w, int h)
{
    if (e->dp_cntl & ATI_2D_DP_CNTL_DST_X_TILE)
        e->gui_dst_x = ati_2d_sx14((uint32_t) (e->gui_dst_x
                                               + ((e->dp_cntl & ATI_2D_DP_CNTL_DST_X_DIR) ? w : -w)));
    if (e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_TILE)
        e->gui_dst_y = ati_2d_sx14((uint32_t) (e->gui_dst_y
                                               + ((e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_DIR) ? h : -h)));
}

/* The bytes of memory a 2D op moves for each pixel it draws: the
   destination write, a source read from the frame buffer when from_mem
   is set and the ROP uses the source, and the destination read of a ROP
   that uses it. A ROP3 code holds one result bit per pattern, source
   and destination bit triple, the source at weight 2 of the index, so it
   ignores the source when every bit equals the bit two places up. */
static double
ati_2d_pixel_bytes(const ati_2d_t *e, int from_mem)
{
    const uint8_t rop = ati_2d_rop3(e);

    return (double) ati_2d_bpp((uint32_t) ati_2d_dst_dt(e))
        * (double) (1 + ((from_mem && ((rop ^ (rop >> 2)) & 0x33)) ? 1 : 0) + (ati_2d_rop_dindep(rop) ? 0 : 1));
}

/* Engine clocks of a register-started 2D op over w x h pixels: 16 bytes
   a clock. */
static double
ati_2d_rect_clocks(const ati_2d_t *e, int w, int h, int from_mem)
{
    if (w <= 0 || h <= 0)
        return 0.0;
    return (double) w * (double) h * ati_2d_pixel_bytes(e, from_mem) / 16.0;
}

/* Puts a register-started op's clocks on the chip's engine time. */
static void
ati_2d_charge(ati_2d_t *e, double clocks)
{
    if (e->chip->charge)
        e->chip->charge(e, clocks);
}

/* What the chip must draw before an op a register write starts. */
static void
ati_2d_flush(ati_2d_t *e)
{
    if (e->chip->flush)
        e->chip->flush(e);
}

void
ati_2d_reg_line(ati_2d_t *e, int x0, int y0, int x1, int y1, int *phase)
{
    const int      dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    const int      dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    const uint8_t *mono;
    const uint8_t *col;
    int            mono_la;
    uint32_t       linepat;
    int            line_en;

    ati_2d_flush(e);
    ati_2d_brush_latched(e, &mono, &col, &mono_la, &linepat, &line_en);
    ati_2d_line(e, x0, y0, x1, y1, linepat, line_en, mono_la, phase);
    ati_2d_charge(e, ati_2d_rect_clocks(e, (dx > dy) ? dx : dy, 1, 0));
}

/* One dword of the waiting op's data: it joins the stream, and the rows
   it completes are painted. Data past the op's last row is ignored. */
static void
ati_2d_hostdata_take(ati_2d_t *e, uint32_t val)
{
    if (e->hostdata_row >= e->hostdata_h)
        return;
    e->hostdata_slot[e->hostdata_dwords++ & 7] = val;
    if (e->hostdata_nbits + 32 <= e->hostdata_cap * 8) {
        uint8_t b[4] = { (uint8_t) val, (uint8_t) (val >> 8), (uint8_t) (val >> 16),
                         (uint8_t) (val >> 24) };

        if (!(e->hostdata_nbits & 7))
            memcpy(e->hostdata_buf + e->hostdata_nbits / 8, b, 4);
        else
            for (uint32_t k = 0; k < 32; k++)
                ati_2d_bit_put(e->hostdata_buf, e->hostdata_nbits + k, e->hostdata_lsb,
                               ati_2d_bit_get(b, k, e->hostdata_lsb));
        e->hostdata_nbits += 32;
    }
    if (e->hostdata_nbits >= e->hostdata_rowbits)
        ati_2d_hostdata_paint(e, 0);
}

/* DP_DATATYPE [29] HOST_BIG_ENDIAN_EN: "big endian data translation
   for 15 bpp, 16 bpp, and 32 bpp pixel width", the bytes within each
   16-bit word swapped in 15 and 16 bpp and the four bytes of each dword
   reversed in 32 bpp (RAGE 128 VR/GL Register Reference Manual:
   DP_DATATYPE, p. 7-36). The R100 keeps the bit (the DDX's
   RADEONEngineRestore and radeonfb set it on big-endian hosts). Mono
   and 8 bpp host data pass as written. */
static uint32_t
ati_2d_host_big_endian(const ati_2d_t *e, uint32_t val)
{
    if (!(e->dp_datatype & ATI_2D_DP_HOST_BIG_ENDIAN_EN) || ati_2d_src_dt_mono(e->hostdata_srcdt))
        return val;
    switch (ati_2d_color_source_bytes(e)) {
        case 2:
            return ((val & 0x00ff00ffu) << 8) | ((val >> 8) & 0x00ff00ffu);
        case 4:
            return (val << 24) | ((val & 0xff00u) << 8) | ((val >> 8) & 0xff00u) | (val >> 24);
        default:
            return val;
    }
}

/* One dword written to HOST_DATA0-7 or HOST_DATA_LAST, taken by the
   waiting op; writes with no op waiting are ignored. The HOST_DATA_LAST
   write ends the data and closes the op: on a chip with the host-data
   ring the op's missing dwords come from the ring's slots in turn. */
static void
ati_2d_hostdata_word(ati_2d_t *e, uint32_t off, uint32_t val)
{
    if (!e->hostdata_active)
        return;
    ati_2d_hostdata_take(e, ati_2d_host_big_endian(e, val));
    if (off != ATI_2D_HOST_DATA_LAST)
        return;
    if (e->chip->hostdata_ring && e->hostdata_rowbits)
        while (e->hostdata_row < e->hostdata_h)
            ati_2d_hostdata_take(e, e->hostdata_slot[e->hostdata_dwords & 7]);
    ati_2d_hostdata_paint(e, 1);
    e->hostdata_nbits  = 0;
    e->hostdata_active = 0;
    ati_2d_dst_traj_advance(e, e->hostdata_w, e->hostdata_h);
    ati_2d_charge(e, ati_2d_rect_clocks(e, e->hostdata_w, e->hostdata_h, 0));
}

/* GMC_3D_FCN_EN set on a chip whose bit 27 means it: an op a register
   write starts fills from the 3D/scaler pipe. */
static int
ati_2d_pipe_op(const ati_2d_t *e)
{
    return (e->dp_gui_master_cntl & ATI_2D_GMC_3D_FCN_EN) && e->chip->pipe_fill;
}

/* The length of [a0, a1) inside [b0, b1); 0 when they do not meet. */
static int
ati_2d_overlap(int a0, int a1, int b0, int b1)
{
    const int lo = (a0 > b0) ? a0 : b0;
    const int hi = (a1 < b1) ? a1 : b1;

    return (hi > lo) ? hi - lo : 0;
}

double
ati_2d_op_bytes(const ati_2d_t *e, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    double pixels = 0.0;

    if (walk)
        pixels = (double) walk->pixels;
    else
        for (unsigned i = 0; i < op->rect_count; i++) {
            const gfx3d_blit_rect_t *r = &op->rects[i];

            pixels += (double) ati_2d_overlap(r->left, r->right, op->clip_left, op->clip_right)
                * (double) ati_2d_overlap(r->top, r->bottom, op->clip_top, op->clip_bottom);
        }
    return pixels * ati_2d_pixel_bytes(e, !ati_2d_pipe_op(e) && (ati_2d_src_source(e) == 2));
}

/* 1 = the draw finished here, so its destination-position update
   (ati_2d_dst_traj_advance) is due now; 0 = nothing was drawn, or a
   host-data op was only set up and finishes on its HOST_DATA_LAST
   write. */
static int
ati_2d_gui_op_run(ati_2d_t *e, int w, int h)
{
    int src = ati_2d_src_source(e);

    if (w <= 0 || h <= 0)
        return 0;

    /* With GMC_3D_FCN_EN (bit 27) set on the Rage 128 the source is the
       3D/scaler pipe, not memory, so DP_SRC_SOURCE is ignored: "during
       3D/Scalar Operations ... data is always loaded from the 3D/Scalar
       pipeline" (RRG: DP_MIX, p. 3-171 / PDF 189). The op is a fill of
       the latched destination rect, never a screen-to-screen copy; the
       chip draws it. */
    if (ati_2d_pipe_op(e)) {
        e->chip->pipe_fill(e, e->gui_dst_x, e->gui_dst_y, w, h);
        return 1;
    }

    if (src == 2) {
        /* The driver sets the blit direction in DP_CNTL (DST_X_DIR 1 =
           left to right, DST_Y_DIR 1 = top to bottom; RRG: DP_CNTL,
           p. 3-165 / PDF 183). For a reverse walk it moves the start
           coordinates to the far edge of the rect, adding w - 1 to the
           source and destination x when going right to left and h - 1 to
           y when going bottom to top, so an overlapping copy comes out
           right (xf86-video-r128 r128_exa.c R128Copy; r128_accel.c, XAA
           version, R128SubsequentScreenToScreenCopy). The top-left
           corner is worked back out here; ati_2d_blit_rect_pat walks
           the rect in DP_CNTL's directions. */
        int sx = e->gui_src_x, sy = e->gui_src_y;
        int dx = e->gui_dst_x, dy = e->gui_dst_y;

        if (!(e->dp_cntl & ATI_2D_DP_CNTL_DST_X_DIR)) {
            sx -= w - 1;
            dx -= w - 1;
        }
        if (!(e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_DIR)) {
            sy -= h - 1;
            dy -= h - 1;
        }
        /* the brush from the brush registers, as for the
           register-started paint below */
        {
            const uint8_t *mono, *col;
            int            mono_la;

            ati_2d_brush_regs(e, &mono, &col, &mono_la);
            ati_2d_blit_rect_pat(e, sx, sy, dx, dy, w, h, mono, col, mono_la, 1);
        }
    } else if (src >= 3) {
        /* Set up a host-data op (the X driver's color expansion). The
           destination rect, the source and the source datatype are
           latched; the data dwords then arrive through HOST_DATA0-7 and
           HOST_DATA_LAST (ati_2d_reg_write) and are painted on the
           HOST_DATA_LAST write. */
        uint32_t cap;

        e->hostdata_active = 1;
        e->hostdata_x      = e->gui_dst_x;
        e->hostdata_y      = e->gui_dst_y;
        e->hostdata_w      = w;
        e->hostdata_h      = h;
        e->hostdata_src    = src;
        e->hostdata_srcdt  = (uint32_t) ati_2d_src_dt(e);
        e->hostdata_lsb    = ati_2d_lsb_first(e);
        e->hostdata_up     = !(e->dp_cntl & ATI_2D_DP_CNTL_DST_Y_DIR);
        e->hostdata_row    = 0;
        e->hostdata_nbits  = 0;
        e->hostdata_dwords = 0; /* the ring's slots stay */
        /* bits per row: color w source pixels; mono w bits for the
           source-3 stream, the width padded to a byte for source 4 and
           to a dword otherwise */
        if (w <= 0)
            e->hostdata_rowbits = 0;
        else if (!ati_2d_src_dt_mono(e->hostdata_srcdt))
            e->hostdata_rowbits = (uint32_t) w * (uint32_t) ati_2d_color_source_bytes(e) * 8;
        else if (src == 3)
            e->hostdata_rowbits = (uint32_t) w;
        else if (src == 4)
            e->hostdata_rowbits = ati_2d_mono_byte_row_bits(w);
        else
            e->hostdata_rowbits = ((uint32_t) w + 31) & ~31u;
        /* room for one row and the dword that completes it */
        cap = e->hostdata_rowbits / 8 + 8;
        if (cap > e->hostdata_cap) {
            free(e->hostdata_buf);
            e->hostdata_buf = malloc(cap);
            e->hostdata_cap = e->hostdata_buf ? cap : 0;
        }
        return 0;
    } else {
        /* A register-started op uses what the brush registers hold
           (ati_2d_brush_regs). */
        const uint8_t *mono, *col;
        int            mono_la;

        ati_2d_brush_regs(e, &mono, &col, &mono_la);
        ati_2d_paint_rect(e, e->gui_dst_x, e->gui_dst_y, w, h, mono, col, mono_la);
    }
    return 1;
}

static void
ati_2d_gui_op(ati_2d_t *e, int w, int h)
{
    /* A host-data op is only set up here: it draws, and is charged, on
       its HOST_DATA_LAST write. */
    int from_mem = !ati_2d_pipe_op(e) && ati_2d_src_source(e) == 2;
    int drawn;

    ati_2d_flush(e);
    drawn = ati_2d_gui_op_run(e, w, h);
    if (drawn)
        ati_2d_dst_traj_advance(e, w, h);
    ati_2d_charge(e, drawn ? ati_2d_rect_clocks(e, w, h, from_mem) : 0.0);
}

int
ati_2d_reg_write(ati_2d_t *e, uint32_t off, uint32_t val, uint32_t mask)
{
#define MERGE(field) ((field) = ((field) & ~mask) | (val & mask))
    /* BRUSH_DATA0 to BRUSH_DATA63: see ati_2d_reg_read. */
    if (off >= ATI_2D_BRUSH_DATA0 && off < ATI_2D_BRUSH_DATA0 + 64 * 4) {
        MERGE(e->brush_data[(off - ATI_2D_BRUSH_DATA0) >> 2]);
        return 1;
    }
    switch (off) {
        case ATI_2D_DP_GUI_MASTER_CNTL:
            ati_2d_apply_gmc(e, (e->dp_gui_master_cntl & ~mask) | (val & mask));
            return 1;
        case ATI_2D_SRC_PITCH_OFFSET:
            e->chip->pitch_offset(e, ATI_2D_SRC, val & mask);
            return 1;
        case ATI_2D_DST_PITCH_OFFSET:
            e->chip->pitch_offset(e, ATI_2D_DST, val & mask);
            return 1;
        /* Ops started by register writes (the X server's 2D path): the
           position registers only latch; a write to a size register
           starts the op. SRC_Y_X and DST_Y_X hold x in [13:0] and y in
           [29:16] (RRG: DST_Y_X, p. 3-139 / PDF 157). */
        case ATI_2D_SRC_Y_X:
            e->gui_src_x = ati_2d_sx14(val & mask);
            e->gui_src_y = ati_2d_sx14((val & mask) >> 16);
            return 1;
        case ATI_2D_DST_Y_X:
            e->gui_dst_x = ati_2d_sx14(val & mask);
            e->gui_dst_y = ati_2d_sx14((val & mask) >> 16);
            return 1;
        /* SRC_X_Y and DST_X_Y hold the same two coordinates the other way
           round: x in [29:16] and y in [13:0] (RRG: DST_X_Y,
           pp. 3-138-3-139 / PDF 156-157). The Windows 2000 display
           driver's caption gradient fill sends its destination position
           here; if the write were dropped, the position would stay at
           (0,0) and the caption would not be redrawn. */
        case ATI_2D_SRC_X_Y:
            e->gui_src_x = ati_2d_sx14((val & mask) >> 16);
            e->gui_src_y = ati_2d_sx14(val & mask);
            return 1;
        case ATI_2D_DST_X_Y:
            e->gui_dst_x = ati_2d_sx14((val & mask) >> 16);
            e->gui_dst_y = ati_2d_sx14(val & mask);
            return 1;
        /* HOST_DATA0-7 and HOST_DATA_LAST: the data of a host-data op
           set up by ati_2d_gui_op_run arrives here; the HOST_DATA_LAST
           write ends it and paints it. */
        case ATI_2D_HOST_DATA0 ... ATI_2D_HOST_DATA_LAST:
            ati_2d_hostdata_word(e, off, e->chip->host_word ? e->chip->host_word(e, val & mask) : (val & mask));
            return 1;
        case ATI_2D_DST_WIDTH_HEIGHT: /* w << 16 | h, starts the op (the X driver's fills) */
            e->gui_dst_w = ((val & mask) >> 16) & 0x3fff;
            e->gui_dst_h = (val & mask) & 0x3fff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            return 1;
        case ATI_2D_DST_HEIGHT_WIDTH: /* h << 16 | w, starts the op (the X driver's copies) */
            e->gui_dst_w = (val & mask) & 0x3fff;
            e->gui_dst_h = ((val & mask) >> 16) & 0x3fff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            return 1;
        /* Width [23:16] and height [31:24], 8 bits each, [15:0] reserved
           (M6 RRG: DST_HEIGHT_WIDTH_8, p. 2-109; RAGE 128 VR/GL Register
           Reference Manual p. 7-5). */
        case ATI_2D_DST_HEIGHT_WIDTH_8:
            e->gui_dst_w = ((val & mask) >> 16) & 0xff;
            e->gui_dst_h = ((val & mask) >> 24) & 0xff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            return 1;
            /* Single-field registers: the same state the packed forms set,
               each with its own field mask. Setup registers only latch; the
               write-only registers below that carry a size start the op. */
            /* clang-format off */
        case ATI_2D_DST_WIDTH:  e->gui_dst_w = (val & mask) & 0x3fff; return 1;
        case ATI_2D_DST_HEIGHT: e->gui_dst_h = (val & mask) & 0x3fff; return 1;
        case ATI_2D_DST_X: e->gui_dst_x = ati_2d_sx14(val & mask); return 1;
        case ATI_2D_DST_Y: e->gui_dst_y = ati_2d_sx14(val & mask); return 1;
        case ATI_2D_SRC_X: e->gui_src_x = ati_2d_sx14(val & mask); return 1;
        case ATI_2D_SRC_Y: e->gui_src_y = ati_2d_sx14(val & mask); return 1;
        /* clang-format on */
        case ATI_2D_SC_LEFT:
            e->sc_top_left = (e->sc_top_left & ~0x3fffu)
                | ((val & mask) & 0x3fff);
            return 1;
        case ATI_2D_SC_TOP:
            e->sc_top_left = (e->sc_top_left & ~(0x3fffu << 16))
                | (((val & mask) & 0x3fff) << 16);
            return 1;
        case ATI_2D_SC_RIGHT:
            e->sc_bottom_right = (e->sc_bottom_right & ~0x3fffu)
                | ((val & mask) & 0x3fff);
            return 1;
        case ATI_2D_SC_BOTTOM:
            e->sc_bottom_right = (e->sc_bottom_right & ~(0x3fffu << 16))
                | (((val & mask) & 0x3fff) << 16);
            return 1;
            /* clang-format off */
        case ATI_2D_SRC_SC_RIGHT:  e->src_sc_right  = (val & mask) & 0x3fff; return 1;
        case ATI_2D_SRC_SC_BOTTOM: e->src_sc_bottom = (val & mask) & 0x3fff; return 1;
        /* clang-format on */
        case ATI_2D_SRC_SC_BOTTOM_RIGHT:
            e->src_sc_right  = (val & mask) & 0x3fff;
            e->src_sc_bottom = ((val & mask) >> 16) & 0x3fff;
            return 1;
        /* Other registers that carry a size and start the op (RRG:
           DST_HEIGHT_Y, pp. 3-141-3-142 / PDF 159-160). Each latches its
           fields, then starts the op with the other size as latched.
           After DST_WIDTH_X_INCY the code also moves y down by the
           height, for drivers that draw scanline by scanline; the guide
           gives the register no description, so that step is modeled
           from its name. */
        case ATI_2D_DST_WIDTH_X:
            e->gui_dst_x = ati_2d_sx14(val & mask);
            e->gui_dst_w = ((val & mask) >> 16) & 0x3fff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            return 1;
        case ATI_2D_DST_WIDTH_X_INCY:
            e->gui_dst_x = ati_2d_sx14(val & mask);
            e->gui_dst_w = ((val & mask) >> 16) & 0x3fff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            e->gui_dst_y = ati_2d_sx14((uint32_t) (e->gui_dst_y
                                                   + (int32_t) e->gui_dst_h));
            return 1;
        case ATI_2D_DST_HEIGHT_Y:
            e->gui_dst_y = ati_2d_sx14(val & mask);
            e->gui_dst_h = ((val & mask) >> 16) & 0x3fff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            return 1;
        case ATI_2D_DST_WIDTH_BW:
            /* Block-write fill, "valid for all memory types" (RRG:
               DST_WIDTH_BW, p. 3-236 / PDF 254). The emulated memory is
               byte-maskable, so it is an ordinary fill. */
            e->gui_dst_w = (val & mask) & 0x3fff;
            ati_2d_gui_op(e, (int) e->gui_dst_w, (int) e->gui_dst_h);
            return 1;
            /* clang-format off */
        /* Bresenham lines. The driver writes the direction, DST_Y_X,
           DST_BRES_ERR, DST_BRES_INC and DST_BRES_DEC, then DST_BRES_LNTH
           last, and that write starts the line (xf86-video-r128
           r128_accel.c, XAA version, R128SubsequentSolidBresenhamLine). */
        case ATI_2D_DST_BRES_ERR:  MERGE(e->bres_err);  return 1;
        case ATI_2D_DST_BRES_INC:  MERGE(e->bres_inc);  return 1;
        case ATI_2D_DST_BRES_DEC:  MERGE(e->bres_dec);  return 1;
        /* clang-format on */
        case ATI_2D_DP_CNTL_XDIR_YDIR_YMAJOR:
            {
                /* another view of DP_CNTL [2:0], not a register of its own:
                   the line setup writes the three direction bits here in one
                   write, and a GMC or DP_CNTL write changes the same bits */
                uint32_t v = (ati_2d_line_dir(e) & ~mask) | (val & mask);

                e->dp_cntl = (e->dp_cntl & ~7u)
                    | ((v & ATI_2D_DP_LINE_X_DIR) ? ATI_2D_DP_CNTL_DST_X_DIR : 0)
                    | ((v & ATI_2D_DP_LINE_Y_DIR) ? ATI_2D_DP_CNTL_DST_Y_DIR : 0)
                    | ((v & ATI_2D_DP_LINE_Y_MAJOR) ? ATI_2D_DP_CNTL_DST_Y_MAJOR : 0);
                return 1;
            }
        case ATI_2D_DST_BRES_LNTH:
            MERGE(e->bres_lnth);
            ati_2d_flush(e);
            ati_2d_bres_line(e, ati_2d_line_dir(e));
            ati_2d_charge(e, ati_2d_rect_clocks(e, (int) (e->bres_lnth & 0x3fff), 1, 0));
            return 1;
            /* clang-format off */
        case ATI_2D_DP_BRUSH_BKGD_CLR: MERGE(e->dp_brush_bkgd_clr); return 1;
        case ATI_2D_DP_BRUSH_FRGD_CLR: MERGE(e->dp_brush_frgd_clr); return 1;
        case ATI_2D_BRUSH_Y_X:         MERGE(e->brush_yx);          return 1;
        case ATI_2D_DP_SRC_FRGD_CLR:   MERGE(e->dp_src_frgd_clr); return 1;
        case ATI_2D_DP_SRC_BKGD_CLR:   MERGE(e->dp_src_bkgd_clr); return 1;
        case ATI_2D_CLR_CMP_CLR_SRC:   MERGE(e->clr_cmp_clr_src); return 1;
        case ATI_2D_CLR_CMP_CLR_DST:   MERGE(e->clr_cmp_clr_dst); return 1;
        case ATI_2D_CLR_CMP_CNTL:      MERGE(e->clr_cmp_cntl); return 1;
        case ATI_2D_CLR_CMP_MASK:      MERGE(e->clr_cmp_mask); return 1;
        case ATI_2D_AUX_SC_CNTL:       MERGE(e->aux_sc_cntl); return 1;
        /* clang-format on */
        /* The three aux scissor rects: 12 consecutive registers, left,
           right, top and bottom for each, every bound signed in [13:0],
           "range -8192 to 8191" (RRG: AUX1_SC_LEFT, pp. 3-157-3-158 / PDF
           175-176); the bounds are treated as inclusive. */
        case ATI_2D_AUX1_SC_LEFT ... ATI_2D_AUX3_SC_BOTTOM:
            {
                uint32_t  idx = (off - ATI_2D_AUX1_SC_LEFT) >> 2;
                uint32_t *r   = &e->aux_sc_rect[idx >> 2][idx & 3];

                *r = ((*r & ~mask) | (val & mask)) & 0x3fff;
                return 1;
            }
            /* clang-format off */
        case ATI_2D_DP_CNTL:           MERGE(e->dp_cntl); return 1;
        case ATI_2D_DP_DATATYPE:       MERGE(e->dp_datatype); return 1;
        case ATI_2D_DP_MIX:            MERGE(e->dp_mix); return 1;
        case ATI_2D_DP_WRITE_MASK:     MERGE(e->dp_write_mask); return 1;
        case ATI_2D_DEFAULT_SC_BOTTOM_RIGHT: MERGE(e->default_sc_bottom_right); return 1;
        case ATI_2D_SC_TOP_LEFT:       MERGE(e->sc_top_left); return 1;
        case ATI_2D_SC_BOTTOM_RIGHT:   MERGE(e->sc_bottom_right); return 1;
        /* clang-format on */
        default:
            break;
    }
#undef MERGE
    return 0;
}

void
ati_2d_init(ati_2d_t *e, const ati_2d_chip_t *chip, void *priv)
{
    memset(e, 0, sizeof(ati_2d_t));
    e->chip = chip;
    e->priv = priv;
    ati_2d_reset(e);
}

void
ati_2d_close(ati_2d_t *e)
{
    free(e->hostdata_buf);
    e->hostdata_buf = NULL;
    e->hostdata_cap = 0;
}
