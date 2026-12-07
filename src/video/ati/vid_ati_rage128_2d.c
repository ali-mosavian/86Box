/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- the 2D GUI engine's Rage 128 parts.
 *
 *          The datapath is the engine the Rage 128 shares with the
 *          Radeon (vid_ati_2d.c). Here are the parts only the Rage 128
 *          has: its surface latches and their pitch encoding, the
 *          windows over local and AGP memory and tiled surfaces, the
 *          front-end scaler (packets 0x96 and 0x97 and the
 *          register-started stretch), the scaler-pipe gradient fill, the
 *          engine timeline behind GUI_STAT, its other packets and
 *          registers, and the chip descriptor that binds them to the
 *          shared engine.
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
 * Authors: skiretic, Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h>
#include <86box/plat_unused.h>
#include "vid_ati_2d.h"
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

/* Row stride in bytes from a latched pitch (the pitch field times 8).
   The field counts pixels, except at 24 bpp, where it "is programmed in
   bytes*8" (RRG: DST_PITCH, p. 3-137 / PDF 155), as the X driver does
   (xf86-video-r128 r128_accel.c R128EngineInit and r128_exa.c
   R128GetPixmapOffsetPitch). So at 3 bytes per pixel the value is
   already the byte stride and is not multiplied again. X still steps 3
   bytes per pixel. */
static inline uint32_t
rage128_2d_stride(uint32_t pitch, int bpp)
{
    return (bpp == 3) ? pitch : pitch * (uint32_t) bpp;
}

/* DST_PITCH in pixels: the [9:0] field times 8, times the DST_PITCH_ADJ
   [18:17] multiplier (RRG: DST_PITCH, pp. 3-137-3-138 / PDF 155-156).
   The DST_PITCH page says only that the pitch "should be multiplied
   prior to use"; the values used here, 1 = x2 and 2 = x4, are the ones
   the guide gives for SECONDARY_SCALE_PITCH_ADJ (RRG:
   SECONDARY_SCALE_PITCH, p. 3-160 / PDF 178). The multiplier belongs to
   the register, so it applies to every load of the pitch field: a
   DST_PITCH write, a DST_PITCH_OFFSET write and the GMC default reload.
   The value read back and the stride in use then agree. */
uint32_t
rage128_2d_dst_pitch(const rage128_t *dev)
{
    uint32_t adj = (dev->gui.dst.pitch >> 17) & 3;

    return (dev->gui.dst.pitch & 0x3ff) * 8u
        * (adj == 1 ? 2u : adj == 2 ? 4u
                                    : 1u);
}

/* SRC_PITCH in pixels: the [9:0] field times 8 (RRG: SRC_OFFSET to
   SRC_PITCH_OFFSET, pp. 3-146-3-148 / PDF 164-166). */
static uint32_t
rage128_2d_src_pitch(const rage128_t *dev)
{
    return (dev->gui.src.pitch & 0x3ff) * 8u;
}

/* SRC_PITCH_OFFSET and DST_PITCH_OFFSET: offset [20:0] in 32-byte
   units, pitch [30:21] in units of 8 pixels, tile bit [31] (RRG:
   DST_PITCH_OFFSET, p. 3-137 / PDF 155). Not static: the 3D context
   register DST_PITCH_OFFSET_C uses the same layout. */
void
rage128_2d_set_pitch_offset(rage128_t *dev, int is_dst, uint32_t val)
{
    uint32_t off = (val & 0x001fffff) << 5;

    if (is_dst) {
        dev->gui.dst.offset = off;
        /* Keep the DST_PITCH value in step: pitch/8 in [9:0], DST_TILE
           in [16] from packed bit 31. DST_PITCH_ADJ has no field in the
           packed form, so it is kept. */
        dev->gui.dst.pitch = ((val >> 21) & 0x3ff)
            | (((val >> 31) & 1u) << 16)
            | (dev->gui.dst.pitch & 0x00060000u);
    } else {
        dev->gui.src.offset = off;
        dev->gui.src.pitch  = ((val >> 21) & 0x3ff)
            | (((val >> 31) & 1u) << 16);
    }
}

/* Row stride of the latched destination or source surface: the
   programmed pitch, or that pitch cut to whole tile columns when the
   surface is tiled (r128_tile_stride). Every address the executors form
   for these surfaces goes through here, so the cut cannot be applied in
   one place and missed in another. A window of its own that only has
   the same pitch value goes through rage128_2d_span_stride instead:
   only the latched surface itself follows its tile bit. */
static uint32_t
rage128_2d_dst_stride(const rage128_t *dev, int bpp)
{
    return r128_tile_stride(rage128_2d_stride(rage128_2d_dst_pitch(dev), bpp),
                            (dev->gui.dst.pitch >> 16) & 1u);
}

static uint32_t
rage128_2d_src_stride(const rage128_t *dev, int bpp)
{
    return r128_tile_stride(rage128_2d_stride(rage128_2d_src_pitch(dev), bpp),
                            (dev->gui.src.pitch >> 16) & 1u);
}

/* Latched 2D tile state. The tile bit of the packed *_PITCH_OFFSET form
   [31] and of the DST_PITCH / SRC_PITCH form [16] both land in bit 16 of
   *_pitch_reg, and the GMC default reload copies DEFAULT_TILE there. The
   bit is honored only under the pitch rule the 2D and 3D code share
   (r128_tiled_ok in vid_ati_rage128.h). */
static int
rage128_2d_dst_tiled(rage128_t *dev, int bpp)
{
    return r128_tiled_ok((dev->gui.dst.pitch >> 16) & 1u,
                         rage128_2d_dst_stride(dev, bpp));
}

static int
rage128_2d_src_tiled(rage128_t *dev, int bpp)
{
    return r128_tiled_ok((dev->gui.src.pitch >> 16) & 1u,
                         rage128_2d_src_stride(dev, bpp));
}

/* A window follows a tile bit only when it is the latched destination
   or source surface itself (base and pitch both match). The scaler's
   own source windows therefore stay linear unless they are the latched
   source surface. This is worked out here rather than passed in, so the
   mapping and the executor's row walk cannot disagree about it. */
static int
rage128_2d_span_tiled(rage128_t *dev, const struct rage128_span_stage *st,
                      uint32_t surf_base, uint32_t pitch_px, int bpp)
{
    return (st == &dev->s2d_dst)
        ? (surf_base == dev->gui.dst.offset && pitch_px == rage128_2d_dst_pitch(dev)
           && rage128_2d_dst_tiled(dev, bpp))
        : (surf_base == dev->gui.src.offset && pitch_px == rage128_2d_src_pitch(dev)
           && rage128_2d_src_tiled(dev, bpp));
}

/* The stride that window's rows are addressed at: what the mapping
   stages and what every address formed against it must use. */
static uint32_t
rage128_2d_span_stride(rage128_t *dev, const struct rage128_span_stage *st,
                       uint32_t surf_base, uint32_t pitch_px, int bpp)
{
    return r128_tile_stride(rage128_2d_stride(pitch_px, bpp),
                            rage128_2d_span_tiled(dev, st, surf_base,
                                                  pitch_px, bpp));
}

/* The window of a 2D operation over columns x0 to x1 and rows y0 to y1
   (inclusive, after clipping) of a surface. A local surface is drawn in
   place, tiled or not, and its addresses wrap through video memory as
   the chip's do through vram_mask. A window that touches the AGP half
   is staged (r128_surf_map), a tiled one as an untiled copy
   (r128_surf_map_tiled), its stage the span stage st, and
   ati_2d_blit_end writes it back. With a
   negative scissor a rect can start left of column 0 or above row 0,
   and the window opens there: a local one wraps to the top of video
   memory, which is modeled, as the guide does not say what is stored at
   a negative coordinate. Returns 0 when the operation cannot be drawn:
   a tiled surface has no transform above its origin, an AGP window that
   starts below card address 0 would wrap onto local memory, and a span
   that cannot be staged must never be redirected onto local memory. */
static int
rage128_2d_window(rage128_t *dev, struct rage128_span_stage *st, uint32_t surf_base,
                  uint32_t pitch_px, int bpp, gfx3d_format_t format,
                  int x0, int y0, int x1, int y1, ati_2d_window_t *w)
{
    const int      tiled = rage128_2d_span_tiled(dev, st, surf_base, pitch_px, bpp);
    const uint32_t pb    = rage128_2d_span_stride(dev, st, surf_base, pitch_px, bpp);
    const int64_t  start = (int64_t) y0 * pb + (int64_t) (x0 < 0 ? x0 : 0) * bpp;
    const uint32_t len   = (uint32_t) ((int64_t) y1 * pb + ((int64_t) x1 + 1) * bpp - start);
    const uint32_t lo    = surf_base + (uint32_t) start;
    const int      below = ((int64_t) surf_base + start) < 0;
    r128_surf_t    staged;
    int            mapped;

    memset(w, 0, sizeof(ati_2d_window_t));
    w->surface.format = format;
    w->surface.wrap   = 1;
    if ((tiled && (start < 0)) || (below && r128_card_is_agp(surf_base)))
        return 0;
    if (below || r128_card_span_local(lo, len)) {
        w->surface.buffer = rage128_gfx3d_buffer(surf_base, pb, tiled);
        return 1;
    }
    mapped = tiled ? r128_surf_map_tiled(dev, &staged, st, surf_base, pb, lo, len)
                   : r128_surf_map(dev, &staged, st, lo, len);
    if (!mapped)
        return 0;
    w->stage                 = staged.st;
    w->memory.base           = staged.base;
    w->memory.size           = staged.mask + 1u;
    w->surface.buffer        = rage128_gfx3d_buffer((surf_base - staged.rel) & staged.mask, pb, 0);
    w->surface.buffer.memory = &w->memory;
    return 1;
}

/* Alpha blend state of one scaler block (packets 0x96 and 0x97), taken
   when the block's TEX_CNTL sets ALPHA_EN, bit 9 (SDK: Table F-19,
   p. F-31 / PDF 321). misc is the block's MISC_3D_STATE: ALPHA_COMB_FCN
   [13:12], ALPHA_BLND_SRC [19:16] and ALPHA_BLND_DST [23:20] (SDK: Table
   F-18, pp. F-28-F-30 / PDF 318-320). afn is ALPHA_LIGHT_FN, TEX_CNTL
   [20:18], which "determines the src alpha to be used for alpha
   blending" and "is valid and used for scaling" (CCE 3D supplement,
   TEX_CNTL_C). tex_aen is TEX_MAP_AEN, SCALE_3D_CNTL [30]: when it is
   clear the texel alpha is taken as 0xff (CCE 3D supplement,
   SCALE_3D_CNTL). */
typedef struct r128_sblend_t {
    uint32_t misc;
    uint32_t afn;
    int      tex_aen;
} r128_sblend_t;

/* Stretch blit (packet 0x96, R128_CCE_PACKET3_CNTL_SCALING). The walk
   runs over the destination and steps the source by 16.16 increments
   from (sx0, sy0), starting at the 16.16 fractions (xph, yph).
   SCALE_PIX_REP picks pixel replication or a bilinear blend (RRG:
   MISC_3D_STATE_CNTL_REG, p. 3-256 / PDF 274); the blend weights are
   the fractions of the same walk, and the neighbor texels are clamped
   to the SCALE_SCR_HEIGHT_WIDTH extent. How the chip places and rounds
   the blend is not documented. The source datatype is converted to the
   destination format; the ROP3, scissor and destination follow the
   latched state.
   The color compare state adds a key test (packet 0x97,
   R128_CCE_PACKET3_CNTL_TRANS_SCALING): the raw source texel under the
   mask is compared to the key, and the nearest texel decides even when
   blending. Captured Windows 98 traffic sends 0x97 only with
   replication, so blend plus key has not been observed.
   ab, when not NULL, blends each stretched pixel with the destination
   before the ROP3 and write mask stage, with the factors, equation and
   ALPHA_COMB_FCN of the 3D raster and the source alpha of ALPHA_LIGHT_FN
   (rage128_gfx3d_light_alpha). Its input alpha Ai is the interpolator
   alpha at 0x1a88-0x1a90: start plus slope times the pixel's distance
   from the destination rect's top left, as for the color gradient (the
   slopes are modeled, every captured write of them is 0). The Windows
   2000 display driver's AlphaBlend selects copy input with the constant
   alpha in the interpolator start, so the blend ignores the texel alpha,
   as AlphaBlend without per-pixel alpha must. The chip's channel
   precision and rounding are not documented; gfx3d's blend unit rounds
   each product. */
static void
rage128_2d_stretch_rect(rage128_t *dev, uint32_t soff, uint32_t spitch_px,
                        int sx0, int sy0, uint32_t xph, uint32_t yph,
                        uint32_t xinc, uint32_t yinc,
                        int dx, int dy, int w, int h, int sdt, int blend,
                        const r128_sblend_t *ab)
{
    const int           ddt  = ati_2d_dst_dt(&dev->gui);
    const int           bpp  = ati_2d_bpp(ddt);
    const int           sbpp = ati_2d_bpp(sdt);
    const int           yuv  = ((sdt == 11) || (sdt == 12)) && (sdt != ddt);
    const int           pal  = (sdt == 2) && (bpp != 1);
    ati_2d_window_t     dst;
    ati_2d_window_t     src;
    gfx3d_blit_t        op;
    gfx3d_blit_rect_t   rect;
    uint32_t            palette[256];
    int                 xskip, yskip, cw, ch;
    int                 symax, sxmax, sxlim, sylim, sxmap;

    if (!ati_2d_blit_begin(&dev->gui, dx, dy, w, h, 1, ati_2d_rop3(&dev->gui), &dst, &op, &rect))
        return;
    /* the compare sees the raw source texel, of the source's size: in
       captured Windows 98 traffic (Age of Empires II, packet 0x97) an
       8 bpp palette index is keyed against an 8 bpp key while being
       converted to a wider format */
    ati_2d_compare(&dev->gui, 1, sbpp, bpp, ati_2d_rop3(&dev->gui), &op);

    /* The rightmost and bottom source texels the 16.16 walk over the
       clipped rect can reach (the increments are never negative, so the
       maxima are at its last column and row). A blend reads one texel
       further, limited by the source extent in SCALE_SCR_HEIGHT_WIDTH.
       The YUV to RGB path reads the chroma from the aligned pixel pair,
       so the rightmost texel is rounded up to the odd one of its pair. */
    xskip = ((op.clip_left > dx) ? op.clip_left : dx) - dx;
    yskip = ((op.clip_top > dy) ? op.clip_top : dy) - dy;
    cw    = (((op.clip_right < (dx + w)) ? op.clip_right : (dx + w)) - dx) - xskip;
    ch    = (((op.clip_bottom < (dy + h)) ? op.clip_bottom : (dy + h)) - dy) - yskip;
    symax = sy0 + (int) ((yph + (uint32_t) (ch - 1 + yskip) * yinc) >> 16);
    sxmax = sx0 + (int) ((xph + (uint32_t) (cw - 1 + xskip) * xinc) >> 16);
    sxlim = (dev->scale_scr_height_width & 0xffff) ? (int) (dev->scale_scr_height_width & 0xffff) - 1 : sxmax;
    sylim = (dev->scale_scr_height_width >> 16) ? (int) (dev->scale_scr_height_width >> 16) - 1 : symax;
    sxmap = (blend && (sxmax < sxlim)) ? (sxmax + 1) : ((sxmax < 0) ? 0 : sxmax);
    if (yuv)
        sxmap |= 1;
    /* The source window opens at column 0 of the first row, as the
       chip's walk addresses it; a negative texel column wraps inside it. */
    if (!rage128_2d_window(dev, &dev->s2d_src, soff, spitch_px, sbpp, ati_2d_format((uint32_t) sdt), 0,
                           (sy0 < 0) ? 0 : sy0, sxmap,
                           (blend && (symax < sylim)) ? (symax + 1) : ((symax < 0) ? 0 : symax), &src)) {
        ati_2d_window_release(&dev->gui, &dst); /* nothing written yet */
        return;
    }

    /* The walk steps the source by 16.16 increments from (sx0, sy0),
       starting at the 16.16 fractions (xph, yph); SCALE_PIX_REP picks
       the nearest texel or a bilinear blend, whose weights are the
       fractions of the same walk and whose neighbor texels stop at the
       SCALE_SCR_HEIGHT_WIDTH extent. A texel converts to the destination
       format through ARGB8888, each channel widened by repeating its top
       bits and packed back by truncation, except one copied as it is: an
       8 bpp source into an 8 bpp destination, and a YUV source into its
       own format. A palette index into a wider format takes the scaler
       palette (loaded by the LOAD_PALETTE packet, 0x2c) as opaque RGB,
       and packed YUV 4:2:2 into RGB the YUV to RGB converter. */
    op.source.kind                = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface             = src.surface;
    op.source.x.phase             = xph;
    op.source.x.step              = xinc;
    op.source.x.denominator       = 0x10000;
    op.source.x.limit             = sxlim;
    op.source.y.phase             = yph;
    op.source.y.step              = yinc;
    op.source.y.denominator       = 0x10000;
    op.source.y.limit             = sylim;
    op.source.filter              = blend ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    op.source.convert             = ((bpp == 1) || (sdt == 14) || ((sdt == ddt) && ((sdt == 11) || (sdt == 12))))
                                        ? GFX3D_CONVERT_BYTES
                                        : GFX3D_CONVERT_CHANNELS;
    if (pal) {
        for (int i = 0; i < 256; i++)
            palette[i] = 0xff000000u | (dev->scl_palette[i] & 0x00ffffffu);
        op.source.palette = palette;
    }
    if (yuv) {
        /* R = (144 Y + 400 V - 53504) >> 7, or with DP_DATATYPE [31]
           (144 Y + 200 V - 27904) >> 7; G = (144 Y - 50 U - 104 V +
           17408) >> 7; B = (144 Y + 256 U - 35072) >> 7 */
        const int half = (dev->gui.dp_datatype & 0x80000000u) != 0;

        op.source.yuv.coef[0][0] = 144;
        op.source.yuv.coef[0][2] = half ? 200 : 400;
        op.source.yuv.offset[0]  = half ? -27904 : -53504;
        op.source.yuv.coef[1][0] = 144;
        op.source.yuv.coef[1][1] = -50;
        op.source.yuv.coef[1][2] = -104;
        op.source.yuv.offset[1]  = 17408;
        op.source.yuv.coef[2][0] = 144;
        op.source.yuv.coef[2][1] = 256;
        op.source.yuv.offset[2]  = -35072;
        op.source.yuv.shift      = 7;
    }
    rect.src_x = sx0;
    rect.src_y = sy0;
    if (ab) {
        op.blend.enable = 1;
        rage128_gfx3d_blend((ab->misc >> 16) & 0xf, (ab->misc >> 20) & 0xf, (ab->misc >> 12) & 3, &op.blend.src,
                            &op.blend.dst, &op.blend.op, &op.blend.wrap);
        op.blend.alpha         = rage128_gfx3d_light_alpha(ab->afn);
        op.blend.texel_alpha   = ab->tex_aen;
        op.blend.alpha_start   = dev->alpha_start & 0x00ffffffu; /* 8.16 in [23:0] */
        op.blend.alpha_slope_x = dev->alpha_slope_x;
        op.blend.alpha_slope_y = dev->alpha_slope_y;
    }
    ati_2d_pattern(&dev->gui, bpp, NULL, NULL, 0, &op.pattern);
    op.order = GFX3D_BLIT_WALKED; /* the source is read as the walk stores */
    ati_2d_blit_end(&dev->gui, &dst, &src, &op);
}

/* The source pitch in pixels from a SCALE_PITCH value: [8:0] in units of
   8 pixels, times SCALE_PITCH_ADJ [31:30], 1 = x2 and 2 = x4 (SDK: Table
   F-21, pp. F-32-F-33 / PDF 322-323). */
static uint32_t
rage128_2d_scale_pitch_px(uint32_t v)
{
    uint32_t spitch = (v & 0x1ff) * 8;

    if ((v >> 30) == 1)
        spitch *= 2;
    else if ((v >> 30) == 2)
        spitch *= 4;
    return spitch;
}

/* 1 = the scaler can read source datatype depth at byte offset soff
   into the current destination format. */
static int
rage128_2d_scale_pair_ok(rage128_t *dev, uint32_t depth, uint32_t soff)
{
    /* RGB sources convert. An 8 bpp palette-index source (2) is copied
       raw to an 8 bpp destination, or looked up in the scaler palette
       (loaded by the LOAD_PALETTE packet, 0x2c) for a wider one. The
       other 8 bpp source types need an 8 bpp destination. A YUV source
       into the same YUV format is resampled as raw units; packed YUV
       4:2:2 into an RGB destination goes through the YUV to RGB
       converter. An RGB source into a YUV destination is left unhandled:
       the guides do not give the RGB to YUV equations, and in captured
       driver traffic only a packed YUV 4:2:2 source is ever scaled into
       another format. Mixed YUV formats and 16-bit palette sources are
       unhandled too. */
    switch (ati_2d_dst_dt(&dev->gui)) {
        case 11:
        case 12:
        case 14:
            if (depth != ati_2d_dst_dt(&dev->gui))
                return 0;
            break;
        default:
            break;
    }
    switch (depth) {
        case 2:
            break;
        case 7:
        case 8:
        case 9:
            if (ati_2d_bpp(ati_2d_dst_dt(&dev->gui)) != 1)
                return 0;
            break;
        case 3:
        case 4:
        case 5:
        case 6:
        case 15:
            if (ati_2d_bpp(ati_2d_dst_dt(&dev->gui)) == 1)
                return 0;
            break;
        case 11:
        case 12:
            /* The YUV to RGB path reads the chroma from aligned pixel
               pairs; a source base off that alignment would take the
               chroma from the wrong pixels, so it is refused (the
               guide requires source lines of whole qwords, RRG:
               SECONDARY_SCALE_PITCH, p. 3-160 / PDF 178). */
            if (soff & 3)
                return 0;
            if (depth != ati_2d_dst_dt(&dev->gui)
                && ati_2d_bpp(ati_2d_dst_dt(&dev->gui)) == 1)
                return 0;
            break;
        case 14:
            if (depth != ati_2d_dst_dt(&dev->gui))
                return 0;
            break;
        default:
            return 0;
    }
    return 1;
}

/* Decode and run the 11-dword scaler data block of packets 0x96 and
   0x97 (SDK: Table F-17, pp. F-27-F-28 / PDF 317-318). b[0] is
   MISC_3D_STATE, b[1] and b[2] TEX_CNTL and TEX_COMB_CTL; when b[1] sets
   ALPHA_EN the stretch is blended with the destination (the scaler
   alpha blend above; the Windows 2000 display driver's AlphaBlend sends
   MISC_3D_STATE 0x00540500 and TEX_CNTL 0x00880200, RE: ati2dvaa.dll
   @00010ab7). b[3] is the
   source datatype, b[4] the source byte offset, b[5] the source pitch:
   SCALE_PITCH in [8:0], units of 8 pixels, with [16:9] reserved and
   SCALE_PITCH_ADJ in [31:30], 1 = x2 and 2 = x4 (SDK: Table F-21,
   pp. F-32-F-33 / PDF 322-323).
   b[6] is the source start, y in [29:16] and x in [13:0], read in half
   pixels. The SDK calls this slot reserved and says to write 0, and the
   Windows 98 display driver does. The Windows 2000 display driver
   writes x << 1 | y << 17 (RE: ati2dvaa.dll @1096b), and the Windows 98
   Direct3D driver's antialiasing resize writes 0x10001, half a pixel in
   each direction (RE: ati3draa.dll @b00d28c0); half-pixel units are the
   reading that fits both. The fraction bit starts the 16.16 walk at
   0x8000.
   b[7] and b[8] are the X and Y increments, 4.12 in [19:4] with [3:0]
   and [31:20] reserved (SDK Table F-17; RRG: SECONDARY_SCALE_X_INC,
   p. 3-160 / PDF 178, for the same layout). They are masked here,
   before any walk path reads them; the register-started stretch masks
   SCALE_X_INC and SCALE_Y_INC the same way (rage128_2d_scale_reg_op).
   b[9] is the destination position as SCALE_DST_X_Y lays it out, x in
   [29:16] and y in [13:0]; both Windows 98 drivers build it as
   left << 16 | top (RE: ati3draa.dll @b00bb3e0, from the DirectDraw
   blit's destination rect; RE: ati2draa.drv @9017, a file offset, whose
   bottom-to-top arm offsets the low word by the height). b[10] is
   (height << 16) | width.
   Returns 0 when the source datatype cannot be paired with the
   destination format (the caller then reports the packet as
   unhandled). */
static int
rage128_2d_scale_block(rage128_t *dev, const uint32_t *b)
{
    uint32_t      depth = b[3];
    r128_sblend_t ab    = { b[0], (b[1] >> 18) & 7,
                            (int) ((dev->t3d.scale_3d_cntl >> 30) & 1) };

    if (!rage128_2d_scale_pair_ok(dev, depth, b[4]))
        return 0;
    rage128_2d_stretch_rect(dev, b[4], rage128_2d_scale_pitch_px(b[5]),
                            (int) ((b[6] & 0x3fff) >> 1),
                            (int) (((b[6] >> 16) & 0x3fff) >> 1),
                            (b[6] & 1u) << 15,
                            ((b[6] >> 16) & 1u) << 15,
                            b[7] & 0x000ffff0u, b[8] & 0x000ffff0u,
                            ati_2d_sx14(b[9] >> 16), /* SCALE_DST_X_Y: X high */
                            ati_2d_sx14(b[9]),
                            (int) (b[10] & 0x3fff),
                            (int) ((b[10] >> 16) & 0x3fff),
                            (int) depth,
                            !((b[0] >> 10) & 1) /* SCALE_PIX_REP, bit 10 */,
                            (b[1] & (1u << 9)) ? &ab : NULL);
    return 1;
}

/* Packet 0x96 (R128_CCE_PACKET3_CNTL_SCALING in xf86-video-r128): a
   stretch blit, sent by the drivers' StretchBlt paths.
   After the setup dwords the GMC asks for comes the fixed 11-dword
   scaler block that rage128_2d_scale_block decodes (SDK: Table F-17,
   pp. F-27-F-28 / PDF 317-318). As the Windows 98 display driver
   builds it (RE: ati2draa.drv @8f46, a file offset):
     +0 MISC_3D_STATE (0x100 blend, 0x500 replicate)
     +1 0x00800000, +2 0x02180840 (fixed scaler settings)
     +3 source datatype (4 = RGB 565, 6 = aRGB 8888)
     +4 source byte offset   +5 source pitch in units of 8 pixels
     +6 source start, half-pixel units (0 from this driver)
     +7 X increment          +8 Y increment
     +9 destination x_y (x high)   +10 (h << 16) | w
   The increments are (source size << 16) / destination size with the
   low 4 bits cleared; in captured traffic a 48x48 to 16x16 shrink
   carries 0x30000. 0x16 is the form without the GMC. */
static int
pkt3_scaling(rage128_t *dev, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t p = cntl ? 1 : 0;

    if (cntl) {
        uint32_t g = pl[0];

        ati_2d_apply_gmc(&dev->gui, g);
        if (g & ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE) {
            if (p >= count)
                return 0;
            rage128_2d_set_pitch_offset(dev, 0, pl[p++]);
        }
        if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE) {
            if (p >= count)
                return 0;
            rage128_2d_set_pitch_offset(dev, 1, pl[p++]);
        }
        if (g & ATI_2D_GMC_SRC_CLIP_LEAVE) {
            if (p >= count)
                return 0;
            p++; /* source scissor bottom-right, unused (one dword, in
                    the same place as in the 0x28 blit) */
        }
        if (g & ATI_2D_GMC_DST_CLIP_LEAVE) {
            if (p + 1 >= count)
                return 0;
            dev->gui.sc_top_left     = pl[p++];
            dev->gui.sc_bottom_right = pl[p++];
        }
    }
    if (count - p < 11)
        return 0;
    if (!rage128_2d_scale_block(dev, &pl[p]))
        return 0;
    return 1;
}

/* Packet 0x97 (R128_CCE_PACKET3_CNTL_TRANS_SCALING in xf86-video-r128):
   a color-keyed stretch blit; it is to 0x96 what 0x9c is to 0x92. The
   body is the GMC, then the setup dwords its bits 0-3 ask for (source
   pitch/offset, destination pitch/offset, the source scissor's
   bottom-right, the destination scissor pair), the brush data its brush
   type asks for and BRUSH_Y_X when bit 31 is set (SDK: Table 4-16,
   pp. F-12-F-14 / PDF 302-304; SDK: Table F-1, pp. F-14-F-16 / PDF
   304-306), then CLR_CMP_CNTL, the source and destination reference
   colors and the 11-dword scaler block of 0x96 (SDK: Table F-24,
   pp. F-36-F-37 / PDF 326-327). With no setup bits and brush type 15
   that is 15 dwords; a clear setup bit leaves the value the GMC write
   reloads.
   The Windows 98 DirectDraw/Direct3D driver sends the packet when a
   DirectDraw blit asks for a source color key and a stretch at once,
   always with all four setup bits, brush type 15 and no BRUSH_Y_X: 20
   dwords (RE: ati3draa.dll @b00ba7ea, header 0xc0139700). The slot map
   comes from the shared slot builder (RE: ati3draa.dll @b00bb3e0): p2
   is the destination surface in every form, and p1, the source surface,
   is written only by the 0x92 and 0x9c paths. The stretch paths leave
   p1 holding an earlier blit's source, so the source pitch/offset dword
   is skipped, not latched; the scaler reads its source from p13 and
   p14, never from SRC_PITCH_OFFSET. The source scissor dword is skipped
   as well, as in 0x96. Skipping both is modeled: no document says
   whether the chip latches them. In the driver's form:
     p0 GMC                p1  (stale SRC_PITCH_OFFSET)
     p2 DST_PITCH_OFFSET   p3  SRC_SC_BOTTOM_RIGHT
     p4 SC_TOP_LEFT (0)    p5  SC_BOTTOM_RIGHT (destination rect)
     p6 CLR_CMP_CNTL       p7  CLR_CMP_CLR_SRC (raw source texel)
     p8 CLR_CMP_CLR_DST; CLR_CMP_MSK comes from its register or
        GMC_WR_MSK_DIS, not from the packet
     p9..p19 the 0x96 scaler block
   p6 is 0x01000005 (CLR_CMP_SRC 1, CLR_CMP_FN_SRC 5, draw when not
   equal) in the form the driver sends without p8; the form with p8 ORs
   in 0x400 (CLR_CMP_FN_DST 4) and sets CLR_CMP_SRC 2. The driver always
   writes 0x500 (replicate) in the scaler block's MISC_3D_STATE. The
   executor uses the latched color compare state directly.
   The length the setup bits need is checked before anything is
   latched, so a packet too short for its bits changes no state. Brush
   data is sized by its type, so brush data that runs into the last 14
   dwords is found only after the GMC and the setup dwords are latched,
   and, when only the BRUSH_Y_X dword is missing, after the brush
   colors of the types that carry them are latched as well. */
static int
pkt3_trans_scaling(rage128_t *dev, int cntl, const uint32_t *pl, uint32_t count)
{
    uint32_t       p    = 1;
    uint32_t       need = 1 + 3 + 11;
    uint32_t       g;

    if (!cntl) {
        /* The form without the GMC (0x17): the compare and scaler
           dwords alone. */
        if (count < 3 + 11)
            return 0;
        p = 0;
        goto data;
    }
    g = pl[0];
    if (g & ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE)
        need++;
    if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE)
        need++;
    if (g & ATI_2D_GMC_SRC_CLIP_LEAVE)
        need++;
    if (g & ATI_2D_GMC_DST_CLIP_LEAVE)
        need += 2;
    if (count < need)
        return 0;
    ati_2d_apply_gmc(&dev->gui, g);
    if (g & ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE)
        p++; /* stale source surface, not latched */
    if (g & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE)
        rage128_2d_set_pitch_offset(dev, 1, pl[p++]);
    if (g & ATI_2D_GMC_SRC_CLIP_LEAVE)
        p++; /* source scissor bottom-right, not latched */
    if (g & ATI_2D_GMC_DST_CLIP_LEAVE) {
        dev->gui.sc_top_left     = pl[p++];
        dev->gui.sc_bottom_right = pl[p++];
    }
    /* The brush data must end before the 14 compare and scaler dwords.
       The stretch takes its pattern operand from DP_BRUSH_FRGD_CLR, so
       only the latched brush state matters. */
    if (!ati_2d_brush_block(&dev->gui, g, pl, count - 14, &p))
        return 0;
data:
    dev->gui.clr_cmp_cntl    = pl[p];
    dev->gui.clr_cmp_clr_src = pl[p + 1];
    dev->gui.clr_cmp_clr_dst = pl[p + 2];
    if (!rage128_2d_scale_block(dev, &pl[p + 3]))
        return 0;
    return 1;
}

/* GUI engine ops started by register writes, as the X server's 2D
   driver uses them. The driver writes the setup (GMC, brush, colors,
   SRC_PITCH_OFFSET and DST_PITCH_OFFSET, scissor, SRC_Y_X, DST_Y_X) and
   then a size register, which starts the op (xf86-video-r128 r128_exa.c
   R128Solid and R128Copy; r128_accel.c, XAA version,
   R128SubsequentSolidFillRect and R128SubsequentScreenToScreenCopy).
   DP_SRC_SOURCE picks the op: 2 is a screen-to-screen copy, 3 or 4 a
   host-data op (set up here, its data then streamed through HOST_DATA0
   to HOST_DATA_LAST), anything else a brush fill. The packet path's
   executors do the drawing. */

/* Solid fill of a destination rect with a given color, clipped to the
   scissor. It is the fallback of the scaler-pipe fill (GMC_3D_FCN_EN
   set). There the source pixels come from the 3D/scaler pipe, not from
   memory, so DP_SRC_SOURCE is ignored (RRG: DP_MIX, p. 3-171 / PDF 189).
   The ROP3 of these ops is 0xcc (copy source), so the result is the
   pipe color, written directly; going through ati_2d_paint_rect
   would apply 0xcc to its fixed source of 0 and paint black. */
static void
rage128_2d_fill_solid(rage128_t *dev, int x, int y, int w, int h, uint32_t color)
{
    ati_2d_window_t     win;
    gfx3d_blit_t        op;
    gfx3d_blit_rect_t   rect;

    if (!ati_2d_blit_begin(&dev->gui, x, y, w, h, 0, 0xcc, &win, &op, &rect))
        return;
    op.source.kind  = GFX3D_BLIT_SRC_SOLID;
    op.source.value = color & ati_2d_pixel_mask(ati_2d_bpp(ati_2d_dst_dt(&dev->gui)));
    ati_2d_blit_end(&dev->gui, &win, NULL, &op);
}

/* Gradient fill of a destination rect, as the Windows 2000 display
   driver's DrvGradientFill draws it through the scaler pipe. The color
   per pixel is start + slope_x * kx + slope_y * ky (8.16 fixed point),
   and ROP3 0xcc copies it to the destination. The driver sends the
   gradient values again for each clip rect, so the gradient starts at
   the rect's own top-left before clipping, and k is measured from
   there even when the scissor cuts the rect. In captured traffic,
   horizontal title bars set only the x slopes (y slopes 0) and vertical
   fills set the y slopes. */
static void
rage128_2d_fill_gradient(rage128_t *dev, int x, int y, int w, int h)
{
    ati_2d_window_t     win;
    gfx3d_blit_t        op;
    gfx3d_blit_rect_t   rect;

    if (!ati_2d_blit_begin(&dev->gui, x, y, w, h, 1, 0xcc, &win, &op, &rect))
        return;
    switch (ati_2d_dst_dt(&dev->gui)) {
        case 3:  /* aRGB 1555 */
        case 4:  /* RGB 565 */
        case 5:  /* 24 bpp */
        case 6:  /* aRGB 8888 */
        case 15: /* aRGB 4444 */
            op.source.kind     = GFX3D_BLIT_SRC_GRADIENT;
            op.source.start[0] = 0xff << 16; /* opaque */
            for (int c = 0; c < 3; c++) {
                op.source.start[c + 1]   = dev->grad_start[c];
                op.source.slope_x[c + 1] = dev->grad_slope_x[c];
                op.source.slope_y[c + 1] = dev->grad_slope_y[c];
            }
            break;
        default: /* no RGB packing: the brush color */
            op.source.kind  = GFX3D_BLIT_SRC_SOLID;
            op.source.value = dev->gui.dp_brush_frgd_clr & ati_2d_pixel_mask(ati_2d_bpp(ati_2d_dst_dt(&dev->gui)));
            break;
    }
    ati_2d_blit_end(&dev->gui, &win, NULL, &op);
}

/* Engine time for ops started by CPU register writes.

   An op started by a register write is drawn to the end inside that
   write, so its pixels are in memory at once. The chip takes time over
   the same op, and programs pace themselves on that time: before each
   group of register writes they poll GUI_STAT until GUI_FIFOCNT, the
   "Number of free CMDFIFO entries", is large enough, and before they
   touch the frame buffer they wait for GUI_ACTIVE to clear (RRG:
   GUI_STAT, p. 3-244 / PDF 262; SDK: Engine Command Queue Maintenance,
   pp. 4-2-4-3 / PDF 76-77). A program that draws in an endless loop with
   only the FIFO wait between two ops runs as fast as the engine lets
   it. With an engine that is never busy, such a loop starts hundreds of
   thousands of ops in an emulated second, and the host has to draw
   every one of them.

   So the device keeps a timeline in emulated time. Nothing here delays
   a pixel; the timeline only decides what the status registers report.
   - eng_done is when the engine finishes the work accepted so far. An
     op starts when the engine is free and adds its length.
   - A CPU write to a FIFO'd register, the GUI block from 0x1400 up,
     that arrives while the engine is busy waits in the command FIFO
     until the engine gets to it, and holds one of the 64 entries until
     then. GUI_FIFOCNT is 64 minus the writes still waiting. A write that
     arrives with all 64 entries taken is applied like any other and the
     count stays 0; what the chip does with such a write is not
     documented.
   - GUI_ACTIVE, ENG_2D_BUSY and ENG_2D_SM_BUSY read 1 until eng_done.
     Which of the busy bits the chip sets for which op is not
     documented; the two 2D engine bits are modeled for every
     register-started op, the scaler op included.
   - The busy-to-idle event behind GUI_IDLE_INT is raised at eng_done.

   How long an op takes is modeled from two documented figures. The 2D
   engine has a "128-bits wide" pixel datapath "drawing multiple pixels
   per clock" (GCS: 2D Engine, p. 4-3 / PDF 51), taken here as 16 bytes of
   frame-buffer traffic per cycle of the engine clock MCLK (RRG:
   MCLK_CNTL, p. 3-103 / PDF 121): the destination bytes written, the
   same number again when the ROP uses a source that is read from the
   frame buffer, and again when the ROP uses the destination. The X
   driver leaves the source select on the frame buffer for its solid
   fills, whose ROP uses the brush alone; such a fill is charged for
   its destination only. At the 120 MHz the video
   BIOS programs this is 1.92 gigabytes a second, the memory bandwidth
   the controller specification gives for the 128-bit interface (GCS:
   Memory Support, p. 2-6 / PDF 20). The scaler op goes through the 3D
   pixel pipeline, taken as two pixels per engine clock. Solid fills by
   SGRAM block write, which the 2D engine can do faster, are charged
   like any other fill, and an op is charged for the rectangle it asks
   for, clipped or not.

   Ops run by the CCE thread, from the ring or an indirect buffer, are
   not on this timeline: that thread's own progress is what the status
   registers report for them.

   Emulated time is the processor's cycle count, which a guest can set
   to any value. When it is found behind the last value seen here, the
   times on the timeline mean nothing any more, so the queued work is
   taken as done. The count times 256 does not fit 64 bits for ever, so
   two times are compared by the sign of their difference, which stays
   right across the wrap. */
static inline int
rage128_2d_eng_after(uint64_t a, uint64_t b)
{
    return (int64_t) (a - b) > 0;
}

static uint64_t
rage128_2d_eng_now(rage128_t *dev)
{
    uint64_t now = tsc << 8;

    if (rage128_2d_eng_after(dev->eng_seen, now)) {
        dev->eng_done   = now;
        dev->eng_fifo_n = 0;
    }
    dev->eng_seen = now;
    return now;
}

static void
rage128_2d_eng_retire(rage128_t *dev, uint64_t now)
{
    while (dev->eng_fifo_n && !rage128_2d_eng_after(dev->eng_fifo_pop[dev->eng_fifo_head], now)) {
        dev->eng_fifo_head = (dev->eng_fifo_head + 1) % RAGE128_GUI_STAT_FIFO_ENTRIES;
        dev->eng_fifo_n--;
    }
}

void
rage128_2d_eng_reset(rage128_t *dev)
{
    dev->eng_done      = tsc << 8;
    dev->eng_seen      = dev->eng_done;
    dev->eng_fifo_head = 0;
    dev->eng_fifo_n    = 0;
    dev->eng_idle_due  = 0;
}

int
rage128_2d_eng_busy(rage128_t *dev)
{
    uint64_t now = rage128_2d_eng_now(dev);

    return rage128_2d_eng_after(dev->eng_done, now);
}

void
rage128_2d_eng_poll(rage128_t *dev)
{
    if (dev->eng_idle_due && !rage128_2d_eng_busy(dev)) {
        dev->eng_idle_due = 0;
        atomic_store(&dev->gui_idle_event, 1);
    }
}

uint32_t
rage128_2d_eng_stat(rage128_t *dev)
{
    uint64_t now = rage128_2d_eng_now(dev);

    rage128_2d_eng_retire(dev, now);
    rage128_2d_eng_poll(dev);
    return (RAGE128_GUI_STAT_FIFO_ENTRIES - dev->eng_fifo_n)
        | (rage128_2d_eng_after(dev->eng_done, now) ? RAGE128_GUI_STAT_ENG_2D : 0);
}

void
rage128_2d_eng_fifo_write(rage128_t *dev)
{
    uint64_t now = rage128_2d_eng_now(dev);

    rage128_2d_eng_retire(dev, now);
    if (!rage128_2d_eng_after(dev->eng_done, now))
        return; /* a free engine takes the write at once */
    if (dev->eng_fifo_n == RAGE128_GUI_STAT_FIFO_ENTRIES) {
        dev->eng_fifo_head = (dev->eng_fifo_head + 1) % RAGE128_GUI_STAT_FIFO_ENTRIES;
        dev->eng_fifo_n--;
    }
    dev->eng_fifo_pop[(dev->eng_fifo_head + dev->eng_fifo_n) % RAGE128_GUI_STAT_FIFO_ENTRIES]
        = dev->eng_done;
    dev->eng_fifo_n++;
}

/* An op that takes this many engine clocks has just been drawn. On the
   CPU thread it goes on the timeline; on the CCE thread, or inside an
   indirect-buffer parse, the busy-to-idle event is raised at once, as
   that thread does for its own work. A stopped engine clock adds no
   time (modeled). */
static void
rage128_2d_eng_op(rage128_t *dev, double clocks)
{
    uint64_t now;
    double   hz;

    if (rage128_on_cce_thread || rage128_in_indirect) {
        atomic_store(&dev->gui_idle_event, 1);
        return;
    }
    /* An earlier op whose time ran out with nobody looking went idle
       before this one starts: that event is raised first. */
    rage128_2d_eng_poll(dev);
    now = rage128_2d_eng_now(dev);
    hz  = rage128_mclk_hz(dev);
    if (!rage128_2d_eng_after(dev->eng_done, now))
        dev->eng_done = now;
    if (hz > 0.0 && clocks > 0.0)
        dev->eng_done += (uint64_t) (clocks * (double) TIMER_USEC
                                     * (1000000.0 * 256.0 / 4294967296.0) / hz);
    dev->eng_idle_due = 1;
}

/* Entry point of an op started by a register write. The op runs to the
   end on the thread that wrote the register. A CPU write to the engine
   registers first waits for the CCE executor thread to go idle and then
   applies the value (rage128_reg_write in vid_ati_rage128.c;
   rage128_pm4_drain_wait in vid_ati_rage128_pm4.c), so the executor
   never sees this op. Each caller then puts the op on the engine
   timeline (rage128_2d_eng_op), which raises the busy-to-idle event
   behind GUI_IDLE_INT when the op's time is up. */
static void
rage128_2d_reg_op_flush(rage128_t *dev)
{
    /* Started from the ring (a type-0 register write run by the CCE
       thread): the op uses the same surfaces as any 3D batch still
       waiting to be rendered, so that batch is rendered first. On the
       CPU thread the CCE is already idle (see above). */
    if (rage128_on_cce_thread)
        rage128_raster_flush(dev);
}

/* The front-end scaler started by register writes: the stretch the 0x96
   packet runs, with each value taken from the register of the same name
   instead of the packet slot. The SDK's scaled-blit example programs the
   scaler this way and comments the SCALE_DST_HEIGHT_WIDTH write "Perform
   the blt" (SDK: Drawing Rectangles, pp. 4-12-4-13 / PDF 86-87), so that
   write starts the op, as a write to DST_HEIGHT_WIDTH starts a fill or a
   copy.
   - Source: the byte offset in SCALE_OFFSET_0, the pitch in SCALE_PITCH
     (8-pixel units of the source format, x2 or x4 by [31:30], as in the
     packet), the format in SCALE_3D_DATATYPE [3:0], the extent for the
     blend's edge texels in SCALE_SCR_HEIGHT_WIDTH. The source position
     is the offset alone: SRC_Y_X only latches here, because a program
     that writes both puts the source row into SCALE_OFFSET_0 already,
     and adding SRC_Y_X would read that far down a second time
     (modeled; no guide says which one the scaler reads).
   - Steps: SCALE_X_INC and SCALE_Y_INC, 4 integer and 12 fraction bits
     in [19:4] (SDK: Drawing Rectangles, p. 4-12 / PDF 86; RRG:
     SECONDARY_SCALE_Y_INC, p. 3-161 / PDF 179, for the same layout).
     SCALE_HACC and SCALE_VACC set where the walk starts, as 16.16
     values in the field widths of SECONDARY_SCALE_HACC [27:4] and
     SECONDARY_SCALE_VACC [26:4] (RRG: SECONDARY_SCALE_HACC to
     SECONDARY_SCALE_VACC, p. 3-161 / PDF 179); the guides give no page
     for SCALE_HACC or SCALE_VACC, so these widths are modeled.
   - Destination: x in SCALE_DST_X_Y [29:16] and y in [13:0], the same
     layout the packet's destination slot uses; (height << 16) | width in
     SCALE_DST_HEIGHT_WIDTH; the base, pitch, format, ROP, scissors and
     write mask from the 2D engine's registers.
   - SCALE_PIX_REP, MISC_3D_STATE_CNTL_REG bit 10, picks replication (1)
     or a bilinear blend (0) (RRG: MISC_3D_STATE_CNTL_REG, p. 3-256 /
     PDF 274).
   The op runs only while the scale function is selected, SCALE_3D_CNTL
   [7:6] = 1: the SDK's example writes that value before it programs the
   scaler (SDK: Drawing Rectangles, p. 4-12 / PDF 86), and no guide
   describes these registers acting with the field at another value. A
   DP_GUI_MASTER_CNTL write with GMC_3D_FCN_EN clear zeroes the field
   (ati_2d_apply_gmc). The gate is modeled; the packets are not
   gated on the field. */
static void
rage128_2d_scale_reg_op(rage128_t *dev)
{
    uint32_t sdt   = dev->t3d.scale_3d_datatype & 0xf;
    uint32_t dhw   = dev->scale_dst_height_width;
    int      drawn = 0;

    if (((dev->t3d.scale_3d_cntl >> 6) & 3) != 1)
        return;
    /* A started op flushes and goes on the engine timeline like any
       other register-started op, also when its source and destination
       formats are a pair the stretch does not draw. */
    rage128_2d_reg_op_flush(dev);
    if (rage128_2d_scale_pair_ok(dev, sdt, dev->scale_offset_0)) {
        drawn = 1;
        rage128_2d_stretch_rect(dev, dev->scale_offset_0,
                                rage128_2d_scale_pitch_px(dev->mc.scale_pitch),
                                0, 0,
                                dev->scale_hacc & 0x0ffffff0u,
                                dev->scale_vacc & 0x07fffff0u,
                                dev->scale_x_inc & 0x000ffff0u,
                                dev->scale_y_inc & 0x000ffff0u,
                                ati_2d_sx14(dev->scale_dst_x_y >> 16),
                                ati_2d_sx14(dev->scale_dst_x_y),
                                (int) (dhw & 0x3fff), (int) ((dhw >> 16) & 0x3fff),
                                (int) sdt,
                                !((dev->t3d.misc_3d_state_cntl >> 10) & 1), NULL);
    }
    /* two pixels per engine clock; a pair that is not drawn takes no time */
    rage128_2d_eng_op(dev, drawn ? (double) (dhw & 0x3fff) * (double) ((dhw >> 16) & 0x3fff) / 2.0
                                 : 0.0);
}
/* --- The Rage 128's chip descriptor --- */

static rage128_t *
rage128_2d_dev(ati_2d_t *e)
{
    return (rage128_t *) e->priv;
}

static void
rage128_2d_pitch_offset_op(ati_2d_t *e, ati_2d_side_t side, uint32_t val)
{
    rage128_2d_set_pitch_offset(rage128_2d_dev(e), side == ATI_2D_DST, val);
}

/* The latched destination or source surface's window. The surface is
   always the latched one: the Rage 128 loads the defaults into the
   latches at the GMC write (rage128_2d_gmc_written). */
static int
rage128_2d_window_op(ati_2d_t *e, ati_2d_side_t side, const ati_2d_surface_t *s, int bpp, gfx3d_format_t format,
                     int x0, int y0, int x1, int y1, ati_2d_window_t *w)
{
    rage128_t *dev = rage128_2d_dev(e);

    return (side == ATI_2D_DST)
        ? rage128_2d_window(dev, &dev->s2d_dst, s->offset, rage128_2d_dst_pitch(dev), bpp, format, x0, y0, x1, y1, w)
        : rage128_2d_window(dev, &dev->s2d_src, s->offset, rage128_2d_src_pitch(dev), bpp, format, x0, y0, x1, y1, w);
}

/* A staged window written back, or dropped unwritten (r128_surf_commit
   and r128_surf_release in vid_ati_rage128_mem.c). */
static void
rage128_2d_commit_op(ati_2d_t *e, ati_2d_window_t *w)
{
    r128_span_stage_writeback(rage128_2d_dev(e), (struct rage128_span_stage *) w->stage);
    w->stage = NULL;
}

static void
rage128_2d_release_op(UNUSED(ati_2d_t *e), ati_2d_window_t *w)
{
    struct rage128_span_stage *st = (struct rage128_span_stage *) w->stage;

    st->active = 0;
    st->tiled  = 0;
    w->stage   = NULL;
}

static void
rage128_2d_blit_op(ati_2d_t *e, const gfx3d_blit_t *op)
{
    rage128_gfx3d_blit(rage128_2d_dev(e), op);
}

static void
rage128_2d_blit_line_op(ati_2d_t *e, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                        gfx3d_line_pattern_t *pattern)
{
    rage128_gfx3d_blit_line(rage128_2d_dev(e), op, walk, pattern);
}

/* A GMC write with its control bits 0 and 1 clear loads the default
   surface into the latches (RRG: DP_GUI_MASTER_CNTL, p. 3-172 / PDF
   190), and with GMC_3D_FCN_EN clear it drops the 3D function state. */
static void
rage128_2d_gmc_written(ati_2d_t *e, uint32_t gmc)
{
    rage128_t *dev = rage128_2d_dev(e);

    /* The gradient values (grad_*) apply only while a scaler-pipe fill is
       set up. A GMC write with GMC_3D_FCN_EN clear drops them, so an old
       gradient cannot reach a later plain fill. */
    if (!(gmc & ATI_2D_GMC_3D_FCN_EN)) {
        dev->grad_valid = 0;
        /* GMC_3D_FCN_EN "0 = clear SCALE_3D_FCN, Z_EN, STENCIL_EN"
           (RRG: DP_GUI_MASTER_CNTL, p. 3-174 / PDF 192). The function
           field has two copies, SCALE_3D_FN in SCALE_3D_CNTL [7:6] (CCE
           3D supplement) and in MISC_3D_STATE_CNTL_REG [9:8] (RRG:
           MISC_3D_STATE_CNTL_REG, p. 3-256 / PDF 274); Z_EN [0] and
           STENCIL_EN [3] are in TEX_CNTL_C (CCE 3D supplement). The 3D
           draw path reads these values when the next draw starts, so
           every render path sees the clear. */
        dev->t3d.scale_3d_cntl &= ~0x000000c0u;
        dev->t3d.misc_3d_state_cntl &= ~0x00000300u;
        dev->t3d.tex_cntl &= ~0x00000009u;
    }

    /* DEFAULT_OFFSET is a byte offset in [25:0] with bits 3:0 hardwired
       to zero (RRG: DEFAULT_OFFSET, p. 3-243 / PDF 261). Like DST_OFFSET
       it is a 64 MB card address whose upper half, bit 25 set, maps to
       AGP memory (RRG: DST_OFFSET, p. 3-137 / PDF 155), so the whole
       field is kept. */
    if (!(gmc & ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE)) {
        e->src.offset = e->def.offset & 0x03fffff0;
        /* The reload "SRC_PITCH = DEFAULT_PITCH" copies DEFAULT_TILE
           [16] as well (RRG: DEFAULT_PITCH, p. 3-243 / PDF 261), so a
           tile bit left from an earlier tiled op does not survive it.
           The guide gives the bit no description; carrying it with the
           pitch is modeled. */
        e->src.pitch = e->def.pitch & 0x000103ffu;
    }
    if (!(gmc & ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE)) {
        e->dst.offset = e->def.offset & 0x03fffff0;
        e->dst.pitch  = (e->def.pitch & 0x000103ffu)
            | (e->dst.pitch & 0x00060000u); /* DST_PITCH_ADJ kept */
    }
}

/* Started from the ring (a type-0 register write run by the CCE
   thread): the op uses the same surfaces as any 3D batch still waiting
   to be rendered, so that batch is rendered first (rage128_2d_reg_op_flush). */
static void
rage128_2d_flush_op(ati_2d_t *e)
{
    rage128_2d_reg_op_flush(rage128_2d_dev(e));
}

static void
rage128_2d_charge_op(ati_2d_t *e, double clocks)
{
    rage128_2d_eng_op(rage128_2d_dev(e), clocks);
}

/* Scaler-pipe fill (the Windows 2000 display driver's DrvGradientFill,
   used for window captions): GMC_3D_FCN_EN set, the source the
   3D/scaler pipe. Treated as a copy it would paint the screen contents
   at (0,0) over the caption. The pipe color comes from the gradient
   registers at 0x1a40-0x1a60, not the brush. In captured traffic the
   driver writes them all to zero after each gradient op, and a later
   caption fill can run on those zeros; an all-zero gradient would paint
   black, so it counts as unset and the brush foreground is used. */
static void
rage128_2d_pipe_fill_op(ati_2d_t *e, int x, int y, int w, int h)
{
    rage128_t *dev = rage128_2d_dev(e);
    uint32_t   gnz = dev->grad_start[0] | dev->grad_start[1] | dev->grad_start[2]
        | (uint32_t) dev->grad_slope_x[0] | (uint32_t) dev->grad_slope_x[1]
        | (uint32_t) dev->grad_slope_x[2] | (uint32_t) dev->grad_slope_y[0]
        | (uint32_t) dev->grad_slope_y[1] | (uint32_t) dev->grad_slope_y[2];

    if (dev->grad_valid && gnz)
        rage128_2d_fill_gradient(dev, x, y, w, h);
    else
        rage128_2d_fill_solid(dev, x, y, w, h, e->dp_brush_frgd_clr);
}

static const ati_2d_chip_t rage128_2d_chip = {
    .defaults_at_use   = 0,
    .scissor_exclusive = 0,
    .pitch_offset      = rage128_2d_pitch_offset_op,
    .window            = rage128_2d_window_op,
    .commit            = rage128_2d_commit_op,
    .release           = rage128_2d_release_op,
    .blit              = rage128_2d_blit_op,
    .blit_line         = rage128_2d_blit_line_op,
    .gmc_written       = rage128_2d_gmc_written,
    .flush             = rage128_2d_flush_op,
    .charge            = rage128_2d_charge_op,
    .pipe_fill         = rage128_2d_pipe_fill_op,
};

void
rage128_2d_init(rage128_t *dev)
{
    ati_2d_init(&dev->gui, &rage128_2d_chip, dev);
}

void
rage128_2d_reset(rage128_t *dev)
{
    ati_2d_reset(&dev->gui);
    rage128_2d_eng_reset(dev);
}

/* --- CCE type-3 packets --- */

/* The Rage 128's own packets first, then the shared 2D set. As there,
   an operation outside 0x11-0x1c starts with the GMC dword. */
void
rage128_2d_packet3(rage128_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    uint32_t op   = ATI_PM4_T3_OPCODE(hdr);
    int      cntl = !(op >= 0x11 && op <= 0x1c);
    int      done;

    if (op == RAGE128_PM4_OP_NOP)
        return;
    if (cntl && count < 1)
        done = 0;
    else
        switch (op) {
            case RAGE128_PM4_OP_BLIT_MULTI:
                /* 0x28: (src x_y, dst x_y, width_height) triples after
                   the GMC and its setup dwords, the layout of 0x92 and
                   0x9b. On the R100 this opcode is 3D_DRAW_VBUF. */
                done = ati_2d_blit_multi(&dev->gui, 1, pl, count);
                break;
            case 0x2d: /* PURGE, "Purge the pixel cache"; here before a 0x96 */
            case 0x26: /* not in the SDK; before a 0x96, payload 0x11111111 */
                /* Neither changes state this model keeps. The Windows 98
                   display driver sends both only as the fixed 6-dword
                   opening before every 0x96 (RE: ati2draa.drv @8ebd, a
                   file offset); 0x2d is PURGE in the SDK packet list
                   (SDK: Table 4-13, pp. F-10-F-11 / PDF 300-301). */
                return;
            case 0x96: /* SCALE: stretch blit (the drivers' StretchBlt paths) */
            case 0x16:
                done = pkt3_scaling(dev, cntl, pl, count);
                break;
            case 0x97: /* TRANS_SCALE: color-keyed stretch blit */
            case 0x17:
                done = pkt3_trans_scaling(dev, cntl, pl, count);
                break;
            default:
                done = ati_2d_packet3(&dev->gui, hdr, pl, count);
                break;
        }
    if (!done)
        /* Unknown or malformed packet: logged and skipped. */
        pclog("[r128 UNHANDLED] op=%02x count=%u g=%08x\n", op, count, (count >= 1) ? pl[0] : 0);
}

/* --- The Rage 128's registers around the shared block --- */

int
rage128_2d_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    if (ati_2d_reg_read(&dev->gui, off, val))
        return 1;
    /* clang-format off */
    switch (off) {
        case RAGE128_DEFAULT_OFFSET: *val = dev->gui.def.offset; return 1;
        case RAGE128_DEFAULT_PITCH:  *val = dev->gui.def.pitch; return 1;
        /* The single-field registers read the same latches the packed
           forms use, each with its own field mask (RRG: DST_OFFSET,
           pp. 3-137-3-142 / PDF 155-160; RRG: SRC_OFFSET,
           pp. 3-146-3-148 / PDF 164-166). */
        case RAGE128_DST_OFFSET: *val = dev->gui.dst.offset & 0x03fffff0u; return 1;
        case RAGE128_SRC_OFFSET: *val = dev->gui.src.offset & 0x03fffff0u; return 1;
        case RAGE128_DST_PITCH:  *val = dev->gui.dst.pitch; return 1;
        case RAGE128_SRC_PITCH:  *val = dev->gui.src.pitch; return 1;
        case RAGE128_PC_GUI_CTLSTAT:
            /* Pixel cache status: PC_BUSY [31] and PC_BUSY_GUI [29] are
               set while the CCE thread has fetched or running work or a
               register-started op has engine time left, and clear
               otherwise (RRG: PC_GUI_CTLSTAT, p. 3-253 / PDF 271).
               The guide gives these bits no description; treating
               PC_BUSY as an OR of the busy bits follows GUI_ACTIVE, "'OR'
               of the above bits" (RRG: GUI_STAT, p. 3-244 / PDF 262).
               The CCE thread awake with no work is not busy. */
            *val = (rage128_pm4_busy(dev)
                    || (!rage128_on_cce_thread && rage128_2d_eng_busy(dev)))
                ? 0xa0000000u : 0;
            return 1;
        case RAGE128_SCALE_SCR_HEIGHT_WIDTH: *val = dev->scale_scr_height_width; return 1;
        /* The register-started scale's registers read back as written
           (modeled; the guides give them no page). */
        case RAGE128_SCALE_OFFSET_0:         *val = dev->scale_offset_0; return 1;
        case RAGE128_SCALE_X_INC:            *val = dev->scale_x_inc; return 1;
        case RAGE128_SCALE_Y_INC:            *val = dev->scale_y_inc; return 1;
        case RAGE128_SCALE_HACC:             *val = dev->scale_hacc; return 1;
        case RAGE128_SCALE_VACC:             *val = dev->scale_vacc; return 1;
        case RAGE128_SCALE_DST_X_Y:          *val = dev->scale_dst_x_y; return 1;
        case RAGE128_SCALE_DST_HEIGHT_WIDTH: *val = dev->scale_dst_height_width; return 1;
        /* Readback of the gradient registers at 0x1a40-0x1a60 (not
           named in the guides; see grad_start in vid_ati_rage128.h).
           The Windows 2000 display driver's gradient fill reads them
           back and writes the same values again for each clip rect
           (RE: ati2dvaa.dll @00022184), so a read of 0 here would turn
           every clip rect after the first gray. */
        case 0x1a40: *val = (uint32_t) dev->grad_slope_x[0]; return 1;
        case 0x1a44: *val = (uint32_t) dev->grad_slope_y[0]; return 1;
        case 0x1a48: *val = dev->grad_start[0];              return 1;
        case 0x1a4c: *val = (uint32_t) dev->grad_slope_x[1]; return 1;
        case 0x1a50: *val = (uint32_t) dev->grad_slope_y[1]; return 1;
        case 0x1a54: *val = dev->grad_start[1];              return 1;
        case 0x1a58: *val = (uint32_t) dev->grad_slope_x[2]; return 1;
        case 0x1a5c: *val = (uint32_t) dev->grad_slope_y[2]; return 1;
        case 0x1a60: *val = dev->grad_start[2];              return 1;
        /* The interpolator alpha registers read back as written, like
           the gradient registers they are modeled on. */
        case 0x1a88: *val = (uint32_t) dev->alpha_slope_x;   return 1;
        case 0x1a8c: *val = (uint32_t) dev->alpha_slope_y;   return 1;
        case 0x1a90: *val = dev->alpha_start;                return 1;
        default:
            break;
    }
    /* clang-format on */
    if (off >= RAGE128_GUI_SCRATCH_REG0 && off < RAGE128_GUI_SCRATCH_REG0 + 6 * 4) {
        *val = dev->gui_scratch[(off - RAGE128_GUI_SCRATCH_REG0) >> 2];
        return 1;
    }
    return 0;
}

int
rage128_2d_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
#define MERGE(field) ((field) = ((field) & ~mask) | (val & mask))
    if (ati_2d_reg_write(&dev->gui, off, val, mask))
        return 1;
    switch (off) {
        /* Single-field registers: the same state the packed forms set,
           each with its own field mask; they only latch. */
        case RAGE128_DST_OFFSET:
            dev->gui.dst.offset = (val & mask) & 0x03fffff0u;
            return 1;
        case RAGE128_SRC_OFFSET:
            dev->gui.src.offset = (val & mask) & 0x03fffff0u;
            return 1;
        case RAGE128_DST_PITCH:
            /* pitch / 8 in [9:0], DST_TILE [16], DST_PITCH_ADJ [18:17]
               (see rage128_2d_dst_pitch) */
            dev->gui.dst.pitch = (val & mask) & 0x000703ffu;
            return 1;
        case RAGE128_SRC_PITCH:
            dev->gui.src.pitch = (val & mask) & 0x000103ffu;
            return 1;
        case RAGE128_DEFAULT_OFFSET:
            MERGE(dev->gui.def.offset);
            return 1;
        case RAGE128_DEFAULT_PITCH:
            MERGE(dev->gui.def.pitch);
            return 1;
            /* clang-format off */
        /* The gradient registers at 0x1a40-0x1a60, not named in the
           guides. The Windows 2000 display driver's DrvGradientFill
           writes them as one 9-dword type-0 burst (header 0x80690): per
           channel a slope along x, a slope along y and a start value, all
           8.16 fixed point (RE: ati2dvaa.dll @00021f28). The scaler-pipe
           fill (GMC_3D_FCN_EN set, rage128_2d_pipe_fill_op) uses them;
           without them the caption gradients would fall back to the gray
           brush color. */
        case 0x1a40: MERGE(dev->grad_slope_x[0]); dev->grad_valid = 1; return 1;
        case 0x1a44: MERGE(dev->grad_slope_y[0]); return 1;
        case 0x1a48: MERGE(dev->grad_start[0]); return 1;
        case 0x1a4c: MERGE(dev->grad_slope_x[1]); dev->grad_valid = 1; return 1;
        case 0x1a50: MERGE(dev->grad_slope_y[1]); return 1;
        case 0x1a54: MERGE(dev->grad_start[1]); return 1;
        case 0x1a58: MERGE(dev->grad_slope_x[2]); dev->grad_valid = 1; return 1;
        case 0x1a5c: MERGE(dev->grad_slope_y[2]); return 1;
        case 0x1a60: MERGE(dev->grad_start[2]); return 1;
        /* The scaler's interpolator alpha at 0x1a88-0x1a90, not named
           in the guides; see alpha_start in vid_ati_rage128.h. */
        case 0x1a88: MERGE(dev->alpha_slope_x); return 1;
        case 0x1a8c: MERGE(dev->alpha_slope_y); return 1;
        case 0x1a90: MERGE(dev->alpha_start); return 1;
        /* clang-format on */
        case RAGE128_PC_GUI_CTLSTAT:
            return 1; /* flush request; each op is drawn at once, so
                         nothing is waiting to be flushed */
        case RAGE128_SCALE_SCR_HEIGHT_WIDTH:
            MERGE(dev->scale_scr_height_width);
            return 1;
        /* The register-started scale (rage128_2d_scale_reg_op). SCALE_PITCH
           (0x199c), written in the same sequence, belongs to the
           motion-compensation block, which is offered a write after this
           one, so it is read from there and not claimed here. */
        case RAGE128_SCALE_OFFSET_0:
            MERGE(dev->scale_offset_0);
            return 1;
        case RAGE128_SCALE_X_INC:
            MERGE(dev->scale_x_inc);
            return 1;
        case RAGE128_SCALE_Y_INC:
            MERGE(dev->scale_y_inc);
            return 1;
        case RAGE128_SCALE_HACC:
            MERGE(dev->scale_hacc);
            return 1;
        case RAGE128_SCALE_VACC:
            MERGE(dev->scale_vacc);
            return 1;
        case RAGE128_SCALE_DST_X_Y:
            MERGE(dev->scale_dst_x_y);
            return 1;
        case RAGE128_SCALE_DST_HEIGHT_WIDTH:
            MERGE(dev->scale_dst_height_width);
            rage128_2d_scale_reg_op(dev);
            return 1;
        default:
            break;
    }
#undef MERGE
    if (off >= RAGE128_GUI_SCRATCH_REG0 && off < RAGE128_GUI_SCRATCH_REG0 + 6 * 4) {
        uint32_t  n = (off - RAGE128_GUI_SCRATCH_REG0) >> 2;
        uint32_t *r = &dev->gui_scratch[n];

        /* A command-stream write behind a deferred draw is held until
           the draw is in memory (rage128_pm4_scratch_hold). */
        if (rage128_pm4_scratch_hold(dev, n, val, mask))
            return 1;
        *r = (*r & ~mask) | (val & mask);
        return 1;
    }
    return 0;
}
