/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 video overlay and its scaler (VT and later): the source
 *          formats, YUV conversion, filters and keys of the overlay window,
 *          as gfx3d composes a display line.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *          Ali Mosavian
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 *          Copyright 2026 Ali Mosavian.
 */

#include "vid_ati_mach64.h"

/* OVERLAY_SCALE_CNTL (VT/RAGE RRG 5-8): how a 15 or 16-bit source widens
   (set, "dynamic range correct", each channel's top bits repeated below
   it; clear, zero low bits), the temperature of the YUV conversion
   (mach64_y2r()), and pixel and line replication in place of the
   horizontal and vertical blends. */
#define SCALE_PIX_EXPAND (1 << 0)
#define SCALE_Y2R_TEMP   (1 << 1)
#define SCALE_HORZ_MODE  (1 << 2)
#define SCALE_VERT_MODE  (1 << 3)

/* The GT-B's video key or mask, in the source's 15 or 16 bits, as RGB888:
   each channel's bits at the top of its byte and the low bits clear. The
   overlay's pixel holds the source's bits there however SCALE_PIX_EXPAND
   widens it, and the mask leaves out the rest. */
static uint32_t
mach64_overlay_rgb888(uint16_t v, int format)
{
    const int green = (format == 3) ? 5 : 6;

    return ((uint32_t) ((v >> (5 + green)) & 0x1f) << 19) | ((uint32_t) ((v >> 5) & ((1u << green) - 1)) << (16 - green))
        | ((uint32_t) (v & 0x1f) << 3);
}

/* YUV9 and YUV12 are planar from the Rage Pro on (PRG-215R3 8.6), their U and V planes at
   SCALER_BUF0_OFFSET_U and _V, a half or a quarter of the Y plane's pitch. The VT's and the 3D Rage's reach memory
   through the host aperture's planar-to-packed conversion (HOST_MEM_MODE, RRG-G02700 5-16), which is not modelled:
   they show nothing. */
static int
mach64_overlay_planar(const mach64_t *m)
{
    return ((m->scaler_format == 0x9) || (m->scaler_format == 0xa)) && (m->chip->engine3d == MACH64_3D_PRO);
}

/* The source's pixel type as gfx3d reads it; 0 for one the overlay does not show. */
static int
mach64_overlay_format(const mach64_t *m, gfx3d_format_t *format)
{
    switch (m->scaler_format) {
        case 0x3:
            *format = GFX3D_FMT_ARGB1555;
            return 1;
        case 0x4:
            *format = GFX3D_FMT_RGB565;
            return 1;
        case 0x6:
            *format = GFX3D_FMT_ARGB8888;
            return 1;
        case 0x9:
        case 0xa:
            *format = (m->scaler_format == 0x9) ? GFX3D_FMT_YUV410 : GFX3D_FMT_YUV420;
            return mach64_overlay_planar(m);
        case 0xb:
            *format = GFX3D_FMT_YUYV;
            return 1;
        case 0xc:
            *format = GFX3D_FMT_UYVY;
            return 1;
        default:
            return 0;
    }
}

/* The bytes between the source's lines: its pitch in pixels of 2 bytes, 4 for ARGB8888, or of the Y plane's byte. */
static uint32_t
mach64_overlay_line_bytes(const mach64_t *m)
{
    const uint32_t pitch = m->svga.overlay.pitch;

    if (mach64_overlay_planar(m))
        return pitch;
    return pitch * ((m->scaler_format == 6) ? 4 : 2);
}

/* Before the overlay's source is read: its lines, and those of its U and V planes. */
void
mach64_overlay_access(mach64_t *mach64)
{
    const svga_t  *svga  = &mach64->svga;
    const uint32_t lines = mach64->scaler_height_width & 0x3ff;
    const uint32_t pitch = svga->overlay.pitch;

    mach64_vram_access(mach64, svga->overlay.addr, (lines + 1) * mach64_overlay_line_bytes(mach64));
    if (mach64_overlay_planar(mach64)) {
        const unsigned int sh = (mach64->scaler_format == 0x9) ? 2 : 1;

        mach64_vram_access(mach64, mach64->rp.blk1[RP1_SCALER_BUF0_OFFSET_U >> 2], ((lines + 1) >> sh) * (pitch >> sh));
        mach64_vram_access(mach64, mach64->rp.blk1[RP1_SCALER_BUF0_OFFSET_V >> 2], ((lines + 1) >> sh) * (pitch >> sh));
    }
}

/* OVERLAY_KEY_CNTL's functions of a key: 0 never, 1 always, 4 where the value differs from the key in the mask's bits,
   5 where it does not. */
static void
mach64_overlay_key(int fn, uint32_t key, uint32_t mask, gfx3d_color_key_t *k)
{
    k->mode = GFX3D_KEY_OFF;
    k->key  = key;
    k->mask = mask;
    if (fn == 1) { /* of no bits */
        k->mode = GFX3D_KEY_EQUAL;
        k->mask = 0;
    } else if ((fn == 4) || (fn == 5))
        k->mode = (fn == 4) ? GFX3D_KEY_NOT_EQUAL : GFX3D_KEY_EQUAL;
}

/* The keys: the graphics key on the frame buffer's pixel as stored, the video key on the scaled one, mixed by
   OVERLAY_CMP_MIX's 16 functions, which the overlay shows by (VT/RAGE RRG 5-10). The GT-B's mixer is
   OVERLAY_KEY_CNTL bit 8 alone: the graphics key, or the graphics and the video key (functions 0h and Ch). It
   compares 15 and 16-bit video in that format, the one its key is written in. */
static void
mach64_overlay_keys(const mach64_t *m, int y, gfx3d_overlay_keys_t *keys)
{
    /* by function, the bits (graphics matched * 2 + video matched) that show the overlay */
    static const uint8_t mixes[16] = { 0xc, 0x0, 0xf, 0x3, 0x5, 0x6, 0x9, 0xa, 0x7, 0xd, 0xb, 0xe, 0x8, 0x2, 0x4, 0x1 };
    const svga_t        *svga      = &m->svga;
    const int            video_fn  = m->overlay_key_cntl & 5;
    int                  mix       = (m->overlay_key_cntl >> 8) & 0xf;
    uint32_t             video_clr = m->overlay_video_key_clr;
    uint32_t             video_msk = m->overlay_video_key_msk;

    if (m->chip->overlay == MACH64_OVERLAY_GTB) {
        mix = (m->overlay_key_cntl & 0x100) ? 0xc : 0x0;
        if ((((m->overlay_key_cntl & 7) == 4) || ((m->overlay_key_cntl & 7) == 5)) && ((m->scaler_format == 3) || (m->scaler_format == 4))) {
            video_clr = mach64_overlay_rgb888(video_clr, m->scaler_format);
            video_msk = mach64_overlay_rgb888(video_msk, m->scaler_format);
        }
    }
    keys->enable = 1;
    keys->mix    = mixes[mix];
    switch (svga->bpp) {
        case 8:
            keys->frame.format = GFX3D_FMT_CI8;
            break;
        case 15:
        case 16:
            keys->frame.format = GFX3D_FMT_RGB565;
            break;
        case 24:
            keys->frame.format = GFX3D_FMT_RGB888;
            break;
        default:
            keys->frame.format = GFX3D_FMT_ARGB8888;
            break;
    }
    /* the frame's row y as the screen's: the display line less the border */
    keys->frame.buffer.pitch  = mach64_crtc_line_bytes(svga);
    keys->frame.buffer.offset = mach64_crtc_start_bytes(svga) + (uint32_t) (y - svga->y_add - m->overlay_line) * keys->frame.buffer.pitch;
    keys->frame.wrap          = 1;
    mach64_overlay_key((m->overlay_key_cntl >> 4) & 5, m->overlay_graphics_key_clr, m->overlay_graphics_key_msk & 0xffffff, &keys->graphics);
    mach64_overlay_key(video_fn, video_clr, video_msk, &keys->video);
}

/*
 * A display line of the overlay. Its source, SCALER_HEIGHT_WIDTH, is read at
 * the 4.12 accumulators, each line one OVERLAY_SCALE_INC step on and each
 * pixel too, ECP_DIV (PLL_VCLK_CNTL 5:4, VT/RAGE RRG B-2; 3 is reserved)
 * holding a step for two or four display pixels, as the scaler runs at VCLK/2
 * or VCLK/4 and drivers multiply HORZ_INC to match. Past its last pixel or
 * line the source repeats it (VT/RAGE RRG 5-12). The scaler blends YUV only
 * and replicates RGB (5-9): a five-bit multiplier, (1 - alpha) times a pixel
 * or line plus alpha times the next one, alpha the top five fraction bits of
 * the accumulator, giving way to a 50-50 blend where the next pixel or line
 * fetched is two or more on (RAGE PRO and derivatives guide 8-6), the lines
 * first; U and V at half the accumulator, from the pairs. How the blender
 * rounds is not given.
 */
void
mach64_overlay_draw(svga_t *svga, int displine)
{
    mach64_t       *mach64 = (mach64_t *) svga->priv;
    const int       src_w  = (mach64->scaler_height_width >> 16) & 0x3ff;
    const int       src_h  = mach64->scaler_height_width & 0x3ff;
    const int       h_max  = (src_w > 0) ? (src_w - 1) : 0;
    const int       v_max  = (src_h > 0) ? (src_h - 1) : 0;
    const uint32_t  h_inc  = mach64->overlay_scale_inc >> 16;
    const uint32_t  v_inc  = mach64->overlay_scale_inc & 0xffff;
    const int       ecp    = (mach64->pll_regs[5] >> 4) & 3;
    const int       yuv    = (mach64->scaler_format >= 0x9) && (mach64->scaler_format <= 0xc);
    const uint32_t  pitch  = svga->overlay.pitch;
    gfx3d_overlay_t o;

    memset(&o, 0, sizeof(o));
    if (mach64_overlay_format(mach64, &o.source.format)) {
        o.x                    = svga->overlay_latch.x;
        o.width                = (unsigned int) svga->overlay_latch.cur_xsize;
        o.height               = 1u << 30;
        o.source.buffer.offset = mach64->overlay_base;
        o.source.buffer.pitch  = mach64_overlay_line_bytes(mach64);
        o.step_x               = (gfx3d_step_t) { 0, h_inc, 1u << 12, h_max, 1 };
        o.step_y               = (gfx3d_step_t) { 0, v_inc, 1u << 12, v_max, 1 };
        o.chroma_x             = (gfx3d_step_t) { 0, h_inc, 1u << 13, h_max >> 1, 1 };
        o.yuv                  = *mach64_y2r(mach64->overlay_scale_cntl & SCALE_Y2R_TEMP);
        o.filter_x             = yuv && !(mach64->overlay_scale_cntl & SCALE_HORZ_MODE);
        o.filter_y             = yuv && !(mach64->overlay_scale_cntl & SCALE_VERT_MODE);
        o.weight_bits          = 5;
        o.halves               = 1;
        o.hold_log2            = (ecp == 3) ? 0 : (unsigned int) ecp;
        o.widen                = (mach64->overlay_scale_cntl & SCALE_PIX_EXPAND) ? GFX3D_WIDEN_REPEAT : GFX3D_WIDEN_ZERO;
        if (mach64_overlay_planar(mach64)) {
            const unsigned int sh = (mach64->scaler_format == 0x9) ? 2 : 1;

            o.chroma[0] = (gfx3d_buffer_t) { .offset = mach64->rp.blk1[RP1_SCALER_BUF0_OFFSET_U >> 2], .pitch = pitch >> sh };
            o.chroma[1] = (gfx3d_buffer_t) { .offset = mach64->rp.blk1[RP1_SCALER_BUF0_OFFSET_V >> 2], .pitch = pitch >> sh };
        }
        mach64_overlay_keys(mach64, displine, &o.keys);
        mach64_gfx3d_compose_overlay(mach64->gfx3d, &o, (int) mach64->overlay_line, buffer32->line[displine] + svga->x_add, o.x,
                                     o.x + (int) o.width);
    }
    mach64->overlay_line++;
}
