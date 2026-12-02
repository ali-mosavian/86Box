/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 video overlay and its scaler (VT and later): the source
 *          formats, YUV conversion, filters and keys of the overlay window.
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

/* OVERLAY_SCALE_CNTL (VT/RAGE RRG 5-8): pixel and line replication in place
   of the horizontal and vertical blends. */
#define SCALE_HORZ_MODE (1 << 2)
#define SCALE_VERT_MODE (1 << 3)

#define CLAMP(x)                      \
    do {                              \
        if ((x) & ~0xff)              \
            x = ((x) < 0) ? 0 : 0xff; \
    } while (0)

#define DECODE_ARGB1555()                                            \
    do {                                                             \
        for (x = 0; x < src_w; x++) {                                \
            uint16_t dat = ((uint16_t *) src)[x];                    \
                                                                     \
            int b = dat & 0x1f;                                      \
            int g = (dat >> 5) & 0x1f;                               \
            int r = (dat >> 10) & 0x1f;                              \
                                                                     \
            b = (b << 3) | (b >> 2);                                 \
            g = (g << 3) | (g >> 2);                                 \
            r = (r << 3) | (r >> 2);                                 \
                                                                     \
            out[x] = (r << 16) | (g << 8) | b;                       \
        }                                                            \
    } while (0)

#define DECODE_RGB565()                                              \
    do {                                                             \
        for (x = 0; x < src_w; x++) {                                \
            uint16_t dat = ((uint16_t *) src)[x];                    \
                                                                     \
            int b = dat & 0x1f;                                      \
            int g = (dat >> 5) & 0x3f;                               \
            int r = (dat >> 11) & 0x1f;                              \
                                                                     \
            b = (b << 3) | (b >> 2);                                 \
            g = (g << 2) | (g >> 4);                                 \
            r = (r << 3) | (r >> 2);                                 \
                                                                     \
            out[x] = (r << 16) | (g << 8) | b;                       \
        }                                                            \
    } while (0)

#define DECODE_ARGB8888()                                            \
    do {                                                             \
        for (x = 0; x < src_w; x++) {                                \
            int b = src[0];                                          \
            int g = src[1];                                          \
            int r = src[2];                                          \
            src += 4;                                                \
                                                                     \
            out[x] = (r << 16) | (g << 8) | b;                       \
        }                                                            \
    } while (0)

/* The YUV decoders keep each pixel's Y in bits 7:0 and its pair's U and V in
   15:8 and 23:16, for the blender; mach64_overlay_y2r converts after it. */
#define DECODE_VYUY422()                                  \
    do {                                                  \
        for (x = 0; x < ((src_w + 1) >> 1); x++) {        \
            uint32_t uv = (src[1] << 8) | (src[3] << 16); \
                                                          \
            out[x * 2]       = src[0] | uv;               \
            out[(x * 2) + 1] = src[2] | uv;               \
            src += 4;                                     \
        }                                                 \
    } while (0)

#define DECODE_YVYU422()                                  \
    do {                                                  \
        for (x = 0; x < ((src_w + 1) >> 1); x++) {        \
            uint32_t uv = (src[0] << 8) | (src[2] << 16); \
                                                          \
            out[x * 2]       = src[1] | uv;               \
            out[(x * 2) + 1] = src[3] | uv;               \
            src += 4;                                     \
        }                                                 \
    } while (0)

#define DECODE_YUV12_PACKED()                                 \
    do {                                                      \
        for (x = 0; x < ((src_w + 1) >> 1); x++) {            \
            uint32_t uv = (uvsrc[3] << 8) | (uvsrc[2] << 16); \
                                                              \
            out[x * 2]       = src[0] | uv;                   \
            out[(x * 2) + 1] = src[1] | uv;                   \
            src += 4;                                         \
            uvsrc += 4;                                       \
        }                                                     \
    } while (0)

/* A 15 or 16-bit pixel, or each bit of a mask of them, as the overlay
   decoders widen it to 24 bits. */
static uint32_t
mach64_overlay_rgb888(uint16_t pixel, int format)
{
    uint32_t r = (format == 3) ? ((pixel >> 10) & 0x1f) : ((pixel >> 11) & 0x1f);
    uint32_t g = (format == 3) ? ((pixel >> 5) & 0x1f) : ((pixel >> 5) & 0x3f);
    uint32_t b = pixel & 0x1f;

    r = (r << 3) | (r >> 2);
    g = (format == 3) ? ((g << 3) | (g >> 2)) : ((g << 2) | (g >> 4));
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

static uint32_t
mach64_overlay_mask888(uint16_t mask, int format)
{
    uint32_t expanded = 0;

    for (int bit = 0; bit < ((format == 3) ? 15 : 16); bit++) {
        if (mask & (1 << bit))
            expanded |= mach64_overlay_rgb888(1 << bit, format);
    }
    return expanded;
}

/* XL's native DVD surfaces program independent chroma-plane addresses.
   Leave the older packed YUV12 path in use when those are not supplied. */
static int
mach64_overlay_planar(const mach64_t *m)
{
    return m->idct && m->scaler_format == 0xa &&
           (m->rp.blk1[0x1d4 >> 2] || m->rp.blk1[0x1d8 >> 2]);
}

/* One line of the source: RGB widened to 24 bits, YUV as decoded. */
static void
mach64_overlay_decode(mach64_t *mach64, uint32_t *out, uint8_t *src, uint8_t *uvsrc, int src_w)
{
    int x;

    switch (mach64->scaler_format) {
        case 0x3:
            DECODE_ARGB1555();
            break;
        case 0x4:
            DECODE_RGB565();
            break;
        case 0x6:
            DECODE_ARGB8888();
            break;
        case 0xa:
            if (mach64_overlay_planar(mach64)) {
                const uint8_t *vram = mach64->svga.vram;
                uint32_t mask = mach64->vram_mask;
                uint32_t pitch = mach64->svga.overlay.pitch;
                uint32_t y = pitch ? ((uint32_t) (src - vram) - mach64->overlay_base) / pitch : 0;
                uint32_t u = mach64->rp.blk1[0x1d4 >> 2] + (y >> 1) * (pitch >> 1);
                uint32_t v = mach64->rp.blk1[0x1d8 >> 2] + (y >> 1) * (pitch >> 1);
                for (x = 0; x < src_w; x++)
                    out[x] = vram[((uint32_t) (src - vram) + x) & mask] |
                             ((uint32_t) vram[(u + (x >> 1)) & mask] << 8) |
                             ((uint32_t) vram[(v + (x >> 1)) & mask] << 16);
            } else {
                DECODE_YUV12_PACKED();
            }
            break;
        case 0xb:
            DECODE_VYUY422();
            break;
        case 0xc:
            DECODE_YVYU422();
            break;
        default:
            pclog("Unknown Mach64 scaler format %x\n", mach64->scaler_format);
            /*Fill buffer with something recognisably wrong*/
            for (x = 0; x < mach64->svga.overlay_latch.cur_xsize; x++)
                out[x] = 0xff00ff;
            break;
    }
}

/* Where YUV12 packed takes the U and V of source line y. */
static uint8_t *
mach64_overlay_uv_line(mach64_t *mach64, uint8_t *src, uint32_t y)
{
    /* Avoid corrupt UV data on YUV12 packed modes */
    if (y >= 2)
        return &mach64->svga.vram[mach64->overlay_base + mach64->svga.overlay.pitch * 2 * (!(y & 1) ? (y + 1) : y)];
    return src;
}

/* Before the overlay's source is read: its lines, and those of its U and V planes, or of the packed ones after them. */
void
mach64_overlay_access(mach64_t *mach64)
{
    const svga_t  *svga  = &mach64->svga;
    const uint32_t lines = mach64->scaler_height_width & 0x3ff;
    const uint32_t pitch = svga->overlay.pitch;

    if (mach64_overlay_planar(mach64)) {
        mach64_vram_access(mach64, svga->overlay.addr, lines * pitch);
        mach64_vram_access(mach64, mach64->rp.blk1[0x1d4 >> 2], ((lines + 1) >> 1) * (pitch >> 1));
        mach64_vram_access(mach64, mach64->rp.blk1[0x1d8 >> 2], ((lines + 1) >> 1) * (pitch >> 1));
    } else
        mach64_vram_access(mach64, svga->overlay.addr, (lines + 1) * pitch * ((mach64->scaler_format == 6) ? 4 : 2));
}

static uint32_t
mach64_overlay_y2r(uint32_t yuv)
{
    int y  = yuv & 0xff;
    int u  = ((yuv >> 8) & 0xff) - 0x80;
    int v  = ((yuv >> 16) & 0xff) - 0x80;
    int dR = (359 * v) >> 8;
    int dG = (88 * u + 183 * v) >> 8;
    int dB = (453 * u) >> 8;
    int r  = y + dR;
    int g  = y - dG;
    int b  = y + dB;

    CLAMP(r);
    CLAMP(g);
    CLAMP(b);
    return (r << 16) | (g << 8) | b;
}

/*
 * The scaler blends YUV only and replicates RGB (VT/RAGE RRG 5-9). Its
 * blender is a five-bit multiplier: (1 - alpha) times a pixel or line plus
 * alpha times the next one, alpha the top five fraction bits of the
 * accumulator. Where the next pixel or line fetched is two or more on, alpha
 * gives way to "either a 50-50 blend or alpha = 0"; this takes the 50-50
 * blend. (RAGE PRO and derivatives guide 8-6, of the VT's scaler.) How the
 * blender rounds is not given.
 */
static int
mach64_overlay_alpha(int acc, int next_acc)
{
    if (((next_acc >> 12) - (acc >> 12)) >= 2)
        return 16;
    return (acc >> 7) & 0x1f;
}

/* Bytes 0 to 2 of two pixels, blended. */
static uint32_t
mach64_overlay_blend(uint32_t first, uint32_t second, int alpha)
{
    uint32_t blended = 0;

    for (int shift = 0; shift < 24; shift += 8) {
        int a = (first >> shift) & 0xff;
        int b = (second >> shift) & 0xff;

        blended |= (uint32_t) (((a * (32 - alpha)) + (b * alpha) + 16) >> 5) << shift;
    }
    return blended;
}

/*
 * One scaler output from a line of YUV: Y from pixel h_acc and the next, U
 * and V from the pair at half of h_acc and the next pair, as subsampled U
 * and V are scaled apart from Y (8-6 again).
 */
static uint32_t
mach64_overlay_yuv(const uint32_t *line, int h_acc, int h_next, int h_max, int blend)
{
    int      h       = h_acc >> 12;
    int      pair    = h_acc >> 13;
    int      y_alpha = blend ? mach64_overlay_alpha(h_acc, h_next) : 0;
    int      c_alpha = blend ? mach64_overlay_alpha(h_acc >> 1, h_next >> 1) : 0;
    uint32_t y       = mach64_overlay_blend(line[h], line[MIN(h + 1, h_max)], y_alpha) & 0xff;
    uint32_t uv      = mach64_overlay_blend(line[pair * 2], line[MIN(pair + 1, h_max >> 1) * 2], c_alpha) & 0xffff00;

    return mach64_overlay_y2r(y | uv);
}

void
mach64_overlay_draw(svga_t *svga, int displine)
{
    mach64_t *mach64 = (mach64_t *) svga->priv;
    int       x;
    int       h_acc = 0;
    int       src_w = (mach64->scaler_height_width >> 16) & 0x3ff;
    int       src_h = mach64->scaler_height_width & 0x3ff;
    /* Past its last pixel or line the source repeats it (VT/RAGE RRG 5-12). */
    int       h_max = (src_w > 0) ? (src_w - 1) : 0;
    int       h_inc = mach64->overlay_scale_inc >> 16;
    int       v_max = (src_h > 0) ? (src_h - 1) : 0;
    int       v_inc = mach64->overlay_scale_inc & 0xffff;
    /* ECP_DIV (PLL_VCLK_CNTL 5:4, VT/RAGE RRG B-2; 3 is reserved) clocks
       the scaler at VCLK/2 or VCLK/4. It then takes one HORZ_INC step per
       two or four display pixels, and drivers multiply HORZ_INC to match. */
    int       ecp_div  = (mach64->pll_regs[5] >> 4) & 3;
    int       ecp_mask = (ecp_div == 3) ? 0 : ((1 << ecp_div) - 1);
    /* YUV formats, the ones blended (mach64_overlay_alpha). */
    int       yuv        = (mach64->scaler_format >= 0xa) && (mach64->scaler_format <= 0xc);
    int       horz_blend = yuv && !(mach64->overlay_scale_cntl & SCALE_HORZ_MODE);
    int       vert_blend = yuv && !(mach64->overlay_scale_cntl & SCALE_VERT_MODE);
    int       v_acc      = mach64->overlay_v_acc;
    int       v_next     = MIN(v_acc + v_inc, v_max << 12);
    int       v_alpha    = vert_blend ? mach64_overlay_alpha(v_acc, v_next) : 0;
    uint32_t  line_bytes = svga->overlay.pitch * (mach64_overlay_planar(mach64) ? 1 : ((mach64->scaler_format == 6) ? 4 : 2));
    uint32_t *line       = mach64->overlay_dat;
    uint32_t  blended[2048];
    uint32_t  scaled[2048];
    uint32_t  pixel = 0;
    uint32_t *p;
    uint8_t  *src = &svga->vram[svga->overlay.addr];
    int       y_diff;
    int       video_key_fn    = mach64->overlay_key_cntl & 5;
    int       graphics_key_fn = (mach64->overlay_key_cntl >> 4) & 5;
    int       overlay_cmp_mix = (mach64->overlay_key_cntl >> 8) & 0xf;
    uint32_t  video_key_clr   = mach64->overlay_video_key_clr;
    uint32_t  video_key_msk   = mach64->overlay_video_key_msk;
    int       gfx_src         = 0;
    int       desktop_x = mach64->svga.overlay_latch.x;
    int       desktop_y = displine - svga->y_add;

    p = &buffer32->line[displine][svga->x_add + mach64->svga.overlay_latch.x];

    if (mach64->chip->overlay == MACH64_OVERLAY_GTB) {
        /* The GT-B's mixer is OVERLAY_KEY_CNTL bit 8 alone: the graphics
           key, or the graphics and the video key (functions 0h and Ch). It
           compares 15 and 16-bit video in that format, the one its key is
           written in. */
        overlay_cmp_mix = (mach64->overlay_key_cntl & 0x100) ? 0xc : 0x0;
        if ((((mach64->overlay_key_cntl & 7) == 4) || ((mach64->overlay_key_cntl & 7) == 5)) &&
            ((mach64->scaler_format == 3) || (mach64->scaler_format == 4))) {
            video_key_clr = mach64_overlay_rgb888(video_key_clr, mach64->scaler_format);
            video_key_msk = mach64_overlay_mask888(video_key_msk, mach64->scaler_format);
        }
    }

    /* The vertical blend takes the next line with this one. */
    if (mach64->scaler_update) {
        mach64_overlay_decode(mach64, mach64->overlay_dat, src,
                              mach64_overlay_uv_line(mach64, src, mach64->overlay_cur_y), src_w);
        if (vert_blend && ((v_acc >> 12) < v_max))
            mach64_overlay_decode(mach64, mach64->overlay_dat_next, src + line_bytes,
                                  mach64_overlay_uv_line(mach64, src + line_bytes, mach64->overlay_cur_y + 1), src_w);
    }
    if (v_alpha) {
        for (x = 0; x <= h_max; x++)
            blended[x] = mach64_overlay_blend(mach64->overlay_dat[x], mach64->overlay_dat_next[x], v_alpha);
        line = blended;
    }

    for (x = 0; x < mach64->svga.overlay_latch.cur_xsize; x++) {
        if (!(x & ecp_mask)) {
            if (yuv)
                pixel = mach64_overlay_yuv(line, h_acc, MIN(h_acc + h_inc, h_max << 12), h_max, horz_blend);
            else
                pixel = line[h_acc >> 12];
        }
        scaled[x] = pixel;

        if (((x + 1) & ecp_mask) == 0) {
            h_acc += h_inc;
            if (h_acc > (h_max << 12))
                h_acc = (h_max << 12);
        }
    }

    if (overlay_cmp_mix == 2) {
        for (x = 0; x < mach64->svga.overlay_latch.cur_xsize; x++)
            p[x] = scaled[x];
    } else {
        for (x = 0; x < mach64->svga.overlay_latch.cur_xsize; x++) {
            int gr_cmp    = 0;
            int vid_cmp   = 0;
            int use_video = 0;

            switch (video_key_fn) {
                case 0:
                    vid_cmp = 0;
                    break;
                case 1:
                    vid_cmp = 1;
                    break;
                case 4:
                    vid_cmp = ((scaled[x] ^ video_key_clr) & video_key_msk);
                    break;
                case 5:
                    vid_cmp = !((scaled[x] ^ video_key_clr) & video_key_msk);
                    break;
                default:
                    break;
            }
            switch (svga->bpp) {
                case 8:
                    gfx_src = svga->vram[desktop_y * (svga->rowoffset * 8) + (desktop_x + x) * 1 + svga->memaddr_latch * 4];
                    break;
                case 15:
                case 16:
                    gfx_src = *(uint16_t*)&svga->vram[desktop_y * (svga->rowoffset * 8) + (desktop_x + x) * 2 + svga->memaddr_latch * 4];
                    break;
                case 24:
                    gfx_src = svga->vram[desktop_y * (svga->rowoffset * 8) + (desktop_x + x) * 3 + svga->memaddr_latch * 4]
                            | (svga->vram[desktop_y * (svga->rowoffset * 8) + (desktop_x + x) * 3 + 1 + svga->memaddr_latch * 4] << 8)
                            | (svga->vram[desktop_y * (svga->rowoffset * 8) + (desktop_x + x) * 3 + 2 + svga->memaddr_latch * 4] << 16);
                    break;
                case 32:
                    gfx_src = *(uint32_t*)&svga->vram[desktop_y * (svga->rowoffset * 8) + (desktop_x + x) * 4 + svga->memaddr_latch * 4];
                    break;
            }
            switch (graphics_key_fn) {
                case 0:
                    gr_cmp = 0;
                    break;
                case 1:
                    gr_cmp = 1;
                    break;
                case 4:
                    gr_cmp = ((gfx_src ^ mach64->overlay_graphics_key_clr) & mach64->overlay_graphics_key_msk & 0xffffff);
                    break;
                case 5:
                    gr_cmp = !((gfx_src ^ mach64->overlay_graphics_key_clr) & mach64->overlay_graphics_key_msk & 0xffffff);
                    break;
                default:
                    break;
            }
            vid_cmp = vid_cmp ?-1 : 0;
            gr_cmp  = gr_cmp ? -1 : 0;

            switch (overlay_cmp_mix) {
                case 0x0:
                    use_video = gr_cmp;
                    break;
                case 0x1:
                    use_video = 0;
                    break;
                case 0x2:
                    use_video = ~0;
                    break;
                case 0x3:
                    use_video = ~gr_cmp;
                    break;
                case 0x4:
                    use_video = ~vid_cmp;
                    break;
                case 0x5:
                    use_video = gr_cmp ^ vid_cmp;
                    break;
                case 0x6:
                    use_video = ~gr_cmp ^ vid_cmp;
                    break;
                case 0x7:
                    use_video = vid_cmp;
                    break;
                case 0x8:
                    use_video = ~gr_cmp | ~vid_cmp;
                    break;
                case 0x9:
                    use_video = gr_cmp | ~vid_cmp;
                    break;
                case 0xa:
                    use_video = ~gr_cmp | vid_cmp;
                    break;
                case 0xb:
                    use_video = gr_cmp | vid_cmp;
                    break;
                case 0xc:
                    use_video = gr_cmp & vid_cmp;
                    break;
                case 0xd:
                    use_video = ~gr_cmp & vid_cmp;
                    break;
                case 0xe:
                    use_video = gr_cmp & ~vid_cmp;
                    break;
                case 0xf:
                    use_video = ~gr_cmp & ~vid_cmp;
                    break;
                default:
                    break;
            }

            if (use_video)
                p[x] = scaled[x];
        }
    }

    mach64->overlay_v_acc = v_next;

    y_diff = (v_next >> 12) - (v_acc >> 12);

    svga->overlay.addr += line_bytes * y_diff;

    mach64->scaler_update = y_diff;
    mach64->overlay_cur_y += y_diff;
}
