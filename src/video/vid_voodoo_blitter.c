/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>
#include <wchar.h>
#include <math.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/machine.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/pci.h>
#include <86box/timer.h>
#include <86box/device.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h> /* before the renderer's shorthands, which name its fields */
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_blitter.h>
#include <86box/vid_voodoo_dither.h>
#include <86box/vid_voodoo_regs.h>
#include <86box/vid_voodoo_render.h>

enum {
    BLIT_COMMAND_SCREEN_TO_SCREEN = 0,
    BLIT_COMMAND_CPU_TO_SCREEN    = 1,
    BLIT_COMMAND_RECT_FILL        = 2,
    BLIT_COMMAND_SGRAM_FILL       = 3
};

enum {
    BLIT_SRC_1BPP             = (0 << 3),
    BLIT_SRC_1BPP_BYTE_PACKED = (1 << 3),
    BLIT_SRC_16BPP            = (2 << 3),
    BLIT_SRC_24BPP            = (3 << 3),
    BLIT_SRC_24BPP_DITHER_2X2 = (4 << 3),
    BLIT_SRC_24BPP_DITHER_4X4 = (5 << 3)
};

enum {
    BLIT_SRC_RGB_ARGB = (0 << 6),
    BLIT_SRC_RGB_ABGR = (1 << 6),
    BLIT_SRC_RGB_RGBA = (2 << 6),
    BLIT_SRC_RGB_BGRA = (3 << 6)
};

enum {
    BLIT_COMMAND_MASK     = 7,
    BLIT_SRC_FORMAT       = (7 << 3),
    BLIT_SRC_RGB_FORMAT   = (3 << 6),
    BLIT_SRC_CHROMA       = (1 << 10),
    BLIT_DST_CHROMA       = (1 << 12),
    BLIT_CLIPPING_ENABLED = (1 << 16)
};

enum {
    BLIT_ROP_DST_PASS = (1 << 0),
    BLIT_ROP_SRC_PASS = (1 << 1)
};

#ifdef ENABLE_VOODOOBLT_LOG
int voodooblt_do_log = ENABLE_VOODOOBLT_LOG;

static void
voodooblt_log(const char *fmt, ...)
{
    va_list ap;

    if (voodooblt_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define voodooblt_log(fmt, ...)
#endif

/* The rows of a blit's source or destination: 16-bit pixels from a base, a stride apart, both in bytes, or with the
   command's tiled bit in pages of 4096 bytes and rows of 64. Base, stride and position all come from the guest, and a
   pixel's address wraps at the end of video memory. */
static void
v2_surface(const voodoo_t *voodoo, int dst, gfx3d_surface_t *s)
{
    const int      tiled  = (voodoo->bltCommand & (dst ? BLTCMD_DST_TILED : BLTCMD_SRC_TILED)) != 0;
    const uint32_t base   = dst ? voodoo->bltDstBaseAddr : voodoo->bltSrcBaseAddr;
    const int      stride = dst ? voodoo->bltDstXYStride : voodoo->bltSrcXYStride;

    memset(s, 0, sizeof(gfx3d_surface_t));
    s->buffer.offset = tiled ? ((base & 0x3ff) << 12) : (base & 0x3ffff8);
    s->buffer.pitch  = (uint32_t) (tiled ? ((stride & 0x3f) * 32 * 2) : (stride & 0xff8));
    s->format        = GFX3D_FMT_RGB565;
    s->wrap          = 1;
}

/* A blit into the command's destination, inside the clip rectangle when the command has it on. */
static void
v2_blit_reset(const voodoo_t *voodoo, gfx3d_blit_t *op)
{
    gfx3d_blit_reset(op);
    v2_surface(voodoo, 1, &op->dst);
    if (voodoo->bltCommand & BLIT_CLIPPING_ENABLED) {
        op->clip_left   = voodoo->bltClipLeft;
        op->clip_top    = voodoo->bltClipLowY;
        op->clip_right  = voodoo->bltClipRight;
        op->clip_bottom = voodoo->bltClipHighY;
    }
}

/* How a source pixel goes onto the destination's: by one of bltRop's four raster operations, chosen by whether the
   source pixel lies in its chroma range and the destination's in its own, each range a register of two RGB565
   bounds. A raster operation holds the results of source and destination bits 11, 10, 01 and 00. */
static void
v2_blit_mix(const voodoo_t *voodoo, gfx3d_blit_t *op)
{
    if (voodoo->bltCommand & BLIT_SRC_CHROMA) {
        op->source_key.mode   = GFX3D_KEY_RANGE;
        op->source_key.format = GFX3D_FMT_RGB565;
        op->source_key.low    = voodoo->bltSrcChromaRange & 0xffff;
        op->source_key.high   = voodoo->bltSrcChromaRange >> 16;
    }
    if (voodoo->bltCommand & BLIT_DST_CHROMA) {
        op->dest_key.mode   = GFX3D_KEY_RANGE;
        op->dest_key.format = GFX3D_FMT_RGB565;
        op->dest_key.low    = voodoo->bltDstChromaRange & 0xffff;
        op->dest_key.high   = voodoo->bltDstChromaRange >> 16;
    }
    for (int pass = 0; pass < 4; pass++) /* BLIT_ROP_SRC_PASS and BLIT_ROP_DST_PASS, as the outcomes count them */
        op->outcome[pass].rop = (uint8_t) (voodoo->bltRop[pass] * 0x11);
}

/* Whether the other board of an SLI pair draws row y. */
static int
v2_other_boards_row(const voodoo_t *voodoo, int y)
{
    return SLI_ENABLED && (((voodoo->initEnable & INITENABLE_SLI_MASTER_SLAVE) != 0) == !(y & 1));
}

/* The engine's clocks for a blit's pixels (Voodoo2 r1.16's performance table and 5.47): a pixel a clock filled or
   from the CPU, a pixel every 2 clocks screen to screen, and 16 a clock by SGRAM fill. */
#define V2_CLOCKS_SCREEN_PIXEL  2
#define V2_SGRAM_PIXELS_A_CLOCK 16

void
voodoo_v2_blit_start(voodoo_t *voodoo)
{
    const int         size_x = ABS(voodoo->bltSizeX);
    const int         size_y = ABS(voodoo->bltSizeY);
    const int         x_dir  = (voodoo->bltSizeX > 0) ? 1 : -1;
    const int         y_dir  = (voodoo->bltSizeY > 0) ? 1 : -1;
    gfx3d_blit_rect_t r;
    gfx3d_blit_t      op;

#if 0
    voodooblt_log("blit_start: command=%08x srcX=%i srcY=%i dstX=%i dstY=%i sizeX=%i sizeY=%i color=%04x,%04x\n",
                  voodoo->bltCommand, voodoo->bltSrcX, voodoo->bltSrcY, voodoo->bltDstX, voodoo->bltDstY, voodoo->bltSizeX, voodoo->bltSizeY, voodoo->bltColorFg, voodoo->bltColorBg);
#endif

    /* after the triangles queued before it; the renderer orders the blit with what it holds of them */
    voodoo_wait_for_render_thread_idle(voodoo);
    if (voodoo->gfx3d)
        memset(voodoo->dirty_line, 1, sizeof(voodoo->dirty_line));

    v2_blit_reset(voodoo, &op);
    op.rects      = &r;
    op.rect_count = 1;
    op.x_reverse  = x_dir < 0;
    op.y_reverse  = y_dir < 0;
    switch (voodoo->bltCommand & BLIT_COMMAND_MASK) {
        case BLIT_COMMAND_SCREEN_TO_SCREEN:
            /* size + 1 pixels each way, each reading what the pixels before it wrote */
            voodoo_gfx3d_rect(&r, voodoo->bltDstX, x_dir, size_x + 1, voodoo->bltDstY & 0x7ff, y_dir, size_y + 1);
            r.src_x        = voodoo->bltSrcX + (r.left - voodoo->bltDstX);
            r.src_y        = (voodoo->bltSrcY & 0x7ff) + (r.top - (voodoo->bltDstY & 0x7ff));
            op.source.kind = GFX3D_BLIT_SRC_SURFACE;
            v2_surface(voodoo, 0, &op.source.surface);
            op.order = GFX3D_BLIT_WALKED;
            v2_blit_mix(voodoo, &op);
            voodoo_gfx3d_blit(voodoo, &op);
            voodoo_timing_charge(&voodoo->timing, V2_CLOCKS_SCREEN_PIXEL * (uint32_t) ((size_x + 1) * (size_y + 1)));
            break;

        case BLIT_COMMAND_CPU_TO_SCREEN:
            voodoo->launch_pending = 1;
            break;

        case BLIT_COMMAND_RECT_FILL:
            /* size + 1 rows of size pixels of the foreground; of an SLI pair's rows this board's, a row apart */
            op.source.kind  = GFX3D_BLIT_SRC_SOLID;
            op.source.value = voodoo->bltColorFg;
            if (!SLI_ENABLED) {
                voodoo_gfx3d_rect(&r, voodoo->bltDstX, x_dir, size_x, voodoo->bltDstY & 0x7ff, y_dir, size_y + 1);
                voodoo_gfx3d_blit(voodoo, &op);
                voodoo_timing_charge(&voodoo->timing, (uint32_t) (size_x * (size_y + 1)));
                break;
            }
            op.clip_top    = INT32_MIN; /* the clip rectangle's rows are the fill's, not the board's */
            op.clip_bottom = INT32_MAX;
            for (int y = 0; y <= size_y; y++) {
                const int dst_y   = (voodoo->bltDstY & 0x7ff) + y * y_dir;
                const int clipped = (voodoo->bltCommand & BLIT_CLIPPING_ENABLED)
                    && ((dst_y < voodoo->bltClipLowY) || (dst_y >= voodoo->bltClipHighY));

                if (v2_other_boards_row(voodoo, dst_y) || clipped)
                    continue;
                voodoo_gfx3d_rect(&r, voodoo->bltDstX, x_dir, size_x, dst_y >> 1, 1, 1);
                voodoo_gfx3d_blit(voodoo, &op);
                voodoo_timing_charge(&voodoo->timing, (uint32_t) size_x);
            }
            break;

        case BLIT_COMMAND_SGRAM_FILL:
            /* Glide uses SGRAM fill for whole pages: 512 64-bit words of the foreground each, from page Y, size + 1
               of them, whatever the clip rectangle */
            gfx3d_blit_reset(&op);
            op.dst.format       = GFX3D_FMT_RGB565;
            op.dst.buffer.pitch = 4096;
            op.dst.wrap         = 1;
            op.source.kind      = GFX3D_BLIT_SRC_SOLID;
            op.source.value     = voodoo->bltColorFg;
            op.rects            = &r;
            op.rect_count       = 1;
            voodoo_gfx3d_rect(&r, 0, 1, 4096 / 2, voodoo->bltDstY & 0x3ff, 1, (voodoo->bltSizeY & 0x3ff) + 1);
            voodoo_gfx3d_blit(voodoo, &op);
            voodoo_timing_charge(&voodoo->timing, ((voodoo->bltSizeY & 0x3ff) + 1) * (4096 / 2) / V2_SGRAM_PIXELS_A_CLOCK);
            break;

        default:
            voodooblt_log("bad blit command %08x\n", voodoo->bltCommand);
    }
}

/* The RGB565 pixel of a word's 24 bits in the order the command names: truncated, or dithered by the 2x2 or the 4x4
   matrix at the destination's column and row. */
static uint16_t
v2_pixel_of_24(const voodoo_t *voodoo, uint32_t data, int x, int y)
{
    int r = 0;
    int g = 0;
    int b = 0;

    switch (voodoo->bltCommand & BLIT_SRC_RGB_FORMAT) {
        case BLIT_SRC_RGB_ARGB:
            r = (data >> 16) & 0xff;
            g = (data >> 8) & 0xff;
            b = data & 0xff;
            break;
        case BLIT_SRC_RGB_ABGR:
            r = data & 0xff;
            g = (data >> 8) & 0xff;
            b = (data >> 16) & 0xff;
            break;
        case BLIT_SRC_RGB_RGBA:
            r = (data >> 24) & 0xff;
            g = (data >> 16) & 0xff;
            b = (data >> 8) & 0xff;
            break;
        case BLIT_SRC_RGB_BGRA:
            r = (data >> 8) & 0xff;
            g = (data >> 16) & 0xff;
            b = (data >> 24) & 0xff;
            break;

        default:
            break;
    }
    switch (voodoo->bltCommand & BLIT_SRC_FORMAT) {
        case BLIT_SRC_24BPP_DITHER_2X2:
            r = dither_rb2x2[r][y & 1][x & 1];
            g = dither_g2x2[g][y & 1][x & 1];
            b = dither_rb2x2[b][y & 1][x & 1];
            break;
        case BLIT_SRC_24BPP_DITHER_4X4:
            r = dither_rb[r][y & 3][x & 3];
            g = dither_g[g][y & 3][x & 3];
            b = dither_rb[b][y & 3][x & 3];
            break;

        default:
            break;
    }
    return (uint16_t) ((b >> 3) | ((g & 0xfc) << 3) | ((r & 0xf8) << 8));
}

void
voodoo_v2_blit_flush(voodoo_t *voodoo)
{
    const int         held = voodoo->blt.held;
    gfx3d_memory_t    row;
    gfx3d_blit_rect_t r;
    gfx3d_blit_t      op;

    if (!held)
        return;
    voodoo->blt.held = 0;
    if (v2_other_boards_row(voodoo, voodoo->blt.dst_y))
        return;
    memset(&row, 0, sizeof(row));
    row.base = (uint8_t *) voodoo->blt.row;
    row.size = sizeof(voodoo->blt.row);
    v2_blit_reset(voodoo, &op);
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.buffer.memory = &row;
    op.source.surface.buffer.pitch  = sizeof(voodoo->blt.row);
    op.source.surface.format        = GFX3D_FMT_RGB565;
    v2_blit_mix(voodoo, &op);
    /* the clip rectangle's rows are the blit's own, which an SLI pair's board keeps a row apart */
    if ((voodoo->bltCommand & BLIT_CLIPPING_ENABLED) && SLI_ENABLED) {
        op.clip_top    = (voodoo->blt.dst_y >= voodoo->bltClipLowY) ? INT32_MIN : INT32_MAX;
        op.clip_bottom = (voodoo->blt.dst_y < voodoo->bltClipHighY) ? INT32_MAX : INT32_MIN;
    }
    voodoo_gfx3d_rect(&r, voodoo->blt.dst_x + voodoo->blt.cur_x - held, 1, held, voodoo->blt.dst_y >> (SLI_ENABLED ? 1 : 0), 1, 1);
    op.rects      = &r;
    op.rect_count = 1;
    voodoo_gfx3d_blit(voodoo, &op);
    voodoo_timing_charge(&voodoo->timing, (uint32_t) held);
}

/* A word of a CPU-to-screen blit: its pixels join the row under way, which is drawn as one blit when it ends; a row
   takes the pixels 0 to its size, the word that passes it ends it, and a size below 0 takes none. */
void
voodoo_v2_blit_data(voodoo_t *voodoo, uint32_t data)
{
    int      src_bits  = 32;
    uint32_t base_addr = (voodoo->bltCommand & BLTCMD_DST_TILED) ? ((voodoo->bltDstBaseAddr & 0x3ff) << 12) : (voodoo->bltDstBaseAddr & 0x3ffff8);
    uint32_t addr;

    if ((voodoo->bltCommand & BLIT_COMMAND_MASK) != BLIT_COMMAND_CPU_TO_SCREEN)
        return;

    if (voodoo->launch_pending) {
        voodoo->blt.dst_x      = voodoo->bltDstX;
        voodoo->blt.dst_y      = voodoo->bltDstY;
        voodoo->blt.cur_x      = 0;
        voodoo->blt.size_x     = voodoo->bltSizeX;
        voodoo->blt.size_y     = voodoo->bltSizeY;
        voodoo->blt.x_dir      = (voodoo->bltSizeX > 0) ? 1 : -1;
        voodoo->blt.y_dir      = (voodoo->bltSizeY > 0) ? 1 : -1;
        voodoo->blt.dst_stride = (voodoo->bltCommand & BLTCMD_DST_TILED) ? ((voodoo->bltDstXYStride & 0x3f) * 32 * 2) : (voodoo->bltDstXYStride & 0xff8);
        voodoo->launch_pending = 0;
    }

    if (SLI_ENABLED)
        addr = base_addr + (voodoo->blt.dst_y >> 1) * voodoo->blt.dst_stride;
    else
        addr = base_addr + voodoo->blt.dst_y * voodoo->blt.dst_stride;

    if (addr >= voodoo->front_offset && voodoo->row_width) {
        int y = (addr - voodoo->front_offset) / voodoo->row_width;
        if (y < voodoo->v_disp)
            voodoo->dirty_line[y] = 2;
    }

    while (src_bits && (voodoo->blt.cur_x <= voodoo->blt.size_x)) {
        uint16_t *pixel = &voodoo->blt.row[voodoo->blt.held];

        switch (voodoo->bltCommand & BLIT_SRC_FORMAT) {
            case BLIT_SRC_1BPP:
            case BLIT_SRC_1BPP_BYTE_PACKED:
                *pixel = (data & 1) ? voodoo->bltColorFg : voodoo->bltColorBg;
                data >>= 1;
                src_bits--;
                break;
            case BLIT_SRC_16BPP:
                switch (voodoo->bltCommand & BLIT_SRC_RGB_FORMAT) {
                    case BLIT_SRC_RGB_ARGB:
                    case BLIT_SRC_RGB_RGBA:
                        *pixel = data & 0xffff;
                        break;
                    case BLIT_SRC_RGB_ABGR:
                    case BLIT_SRC_RGB_BGRA:
                        *pixel = ((data & 0xf800) >> 11) | (data & 0x07c0) | ((data & 0x0038) << 11);
                        break;

                    default:
                        break;
                }
                data >>= 16;
                src_bits -= 16;
                break;
            case BLIT_SRC_24BPP:
            case BLIT_SRC_24BPP_DITHER_2X2:
            case BLIT_SRC_24BPP_DITHER_4X4:
                *pixel   = v2_pixel_of_24(voodoo, data, voodoo->blt.dst_x + voodoo->blt.cur_x, voodoo->blt.dst_y);
                src_bits = 0;
                break;

            default: /* no format: black */
                *pixel = 0;
                break;
        }
        voodoo->blt.held++;
        voodoo->blt.cur_x++;
    }

    if (voodoo->blt.cur_x > voodoo->blt.size_x) {
        voodoo_v2_blit_flush(voodoo);
        voodoo->blt.size_y--;
        if (voodoo->blt.size_y >= 0) {
            voodoo->blt.cur_x = 0;
            voodoo->blt.dst_y += voodoo->blt.y_dir;
        }
    }
}

void
voodoo_fastfill_rows(const voodoo_t *voodoo, const voodoo_params_t *params, int *low_y, int *high_y)
{
    if (params->fbzMode & FBZ_Y_ORIGIN) {
        int y_origin = (voodoo->type >= VOODOO_BANSHEE) ? (voodoo->y_origin_swap + 1) : voodoo->v_disp;

        *high_y = y_origin - params->clipLowY;
        *low_y  = y_origin - params->clipHighY;
    } else {
        *low_y  = params->clipLowY;
        *high_y = params->clipHighY;
    }
}

/* Glide's grBufferClear loads zaColor's alpha byte to clear the alpha planes and its depth half to clear the depth
   buffer (5.23 names only the depth); the planes hold the alpha as a triangle writes it, in the low byte. */
uint16_t
voodoo_fastfill_aux(const voodoo_params_t *params)
{
    return (params->fbzMode & FBZ_ALPHA_ENABLE) ? (params->zaColor >> 24) : (params->zaColor & 0xffff);
}

/* fbiPixelsOut counts a FASTFILL's pixels whatever the RGB mask (5.35): the clip's, a board of an SLI pair the rows
   of it it keeps. */
uint32_t
voodoo_fastfill_pixels(const voodoo_t *voodoo, const voodoo_params_t *params)
{
    const int phase = (voodoo->initEnable & INITENABLE_SLI_MASTER_SLAVE) ? 1 : 0;
    int       low_y;
    int       high_y;
    uint32_t  rows = 0;

    if (params->clipRight <= params->clipLeft)
        return 0;
    voodoo_fastfill_rows(voodoo, params, &low_y, &high_y);
    for (int y = low_y; y < high_y; y++)
        rows += !SLI_ENABLED || (y & 1) == phase;
    return rows * (uint32_t) (params->clipRight - params->clipLeft);
}

void
voodoo_fastfill(voodoo_t *voodoo, voodoo_params_t *params)
{
    int            y;
    int            low_y;
    int            high_y;
    const uint16_t aux = voodoo_fastfill_aux(params);

    voodoo_fastfill_rows(voodoo, params, &low_y, &high_y);

    if (params->fbzMode & FBZ_RGB_WMASK) {
        int      r;
        int      g;
        int      b;
        uint16_t col;

        r   = ((params->color1 >> 16) >> 3) & 0x1f;
        g   = ((params->color1 >> 8) >> 2) & 0x3f;
        b   = (params->color1 >> 3) & 0x1f;
        col = b | (g << 5) | (r << 11);

        if (SLI_ENABLED) {
            for (y = low_y; y < high_y; y += 2) {
                uint16_t *cbuf = (uint16_t *) &voodoo->fb_mem[(params->draw_offset + (y >> 1) * voodoo->row_width) & voodoo->fb_mask];

                for (int x = params->clipLeft; x < params->clipRight; x++)
                    cbuf[x] = col;
            }
        } else {
            for (y = low_y; y < high_y; y++) {
                if (voodoo->col_tiled) {
                    uint16_t *cbuf = (uint16_t *) &voodoo->fb_mem[(params->draw_offset + (y >> 5) * voodoo->row_width + (y & 31) * 128) & voodoo->fb_mask];

                    for (int x = params->clipLeft; x < params->clipRight; x++) {
                        int x2   = (x & 63) | ((x >> 6) * 128 * 32 / 2);
                        cbuf[x2] = col;
                    }
                } else {
                    uint16_t *cbuf = (uint16_t *) &voodoo->fb_mem[(params->draw_offset + y * voodoo->row_width) & voodoo->fb_mask];

                    for (int x = params->clipLeft; x < params->clipRight; x++)
                        cbuf[x] = col;
                }
                /* Mark line dirty for single buffer mode */
                if (params->draw_offset == params->front_offset && y >= 0 && y < 2048)
                    voodoo->dirty_line[y] = 1;
            }
        }
    }
    if (params->fbzMode & FBZ_DEPTH_WMASK) {
        if (SLI_ENABLED) {
            for (y = low_y; y < high_y; y += 2) {
                uint16_t *abuf = (uint16_t *) &voodoo->fb_mem[(params->aux_offset + (y >> 1) * voodoo->row_width) & voodoo->fb_mask];

                for (int x = params->clipLeft; x < params->clipRight; x++)
                    abuf[x] = aux;
            }
        } else {
            for (y = low_y; y < high_y; y++) {
                if (voodoo->aux_tiled) {
                    uint16_t *abuf = (uint16_t *) &voodoo->fb_mem[(params->aux_offset + (y >> 5) * voodoo->aux_row_width + (y & 31) * 128) & voodoo->fb_mask];

                    for (int x = params->clipLeft; x < params->clipRight; x++) {
                        int x2   = (x & 63) | ((x >> 6) * 128 * 32 / 2);
                        abuf[x2] = aux;
                    }
                } else {
                    uint16_t *abuf = (uint16_t *) &voodoo->fb_mem[(params->aux_offset + y * voodoo->aux_row_width) & voodoo->fb_mask];

                    for (int x = params->clipLeft; x < params->clipRight; x++)
                        abuf[x] = aux;
                }
            }
        }
    }
}
