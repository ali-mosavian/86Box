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
/*Current issues :
  - missing wait for vsync
  - missing reversible lines

  Notes :
  - 16 bpp runs with tiled framebuffer - to aid 3D?
    8 and 32 bpp use linear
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
#include <86box/timer.h>
#include <86box/device.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h> /* before the renderer's shorthands, which name its fields */
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_regs.h>
#include <86box/vid_voodoo_banshee_blitter.h>
#include <86box/vid_voodoo_render.h>
#include <86box/vid_voodoo_scanout.h>

#define COMMAND_CMD_MASK                         (0xf)
#define COMMAND_CMD_NOP                          (0 << 0)
#define COMMAND_CMD_SCREEN_TO_SCREEN_BLT         (1 << 0)
#define COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT (2 << 0)
#define COMMAND_CMD_HOST_TO_SCREEN_BLT           (3 << 0)
#define COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT   (4 << 0)
#define COMMAND_CMD_RECTFILL                     (5 << 0)
#define COMMAND_CMD_LINE                         (6 << 0)
#define COMMAND_CMD_POLYLINE                     (7 << 0)
#define COMMAND_CMD_POLYFILL                     (8 << 0)
#define COMMAND_INITIATE                         (1 << 8)
#define COMMAND_INC_X_START                      (1 << 10)
#define COMMAND_INC_Y_START                      (1 << 11)
#define COMMAND_STIPPLE_LINE                     (1 << 12)
#define COMMAND_PATTERN_MONO                     (1 << 13)
#define COMMAND_DX                               (1 << 14)
#define COMMAND_DY                               (1 << 15)
#define COMMAND_TRANS_MONO                       (1 << 16)
#define COMMAND_PATOFF_X_MASK                    (7 << 17)
#define COMMAND_PATOFF_X_SHIFT                   (17)
#define COMMAND_PATOFF_Y_MASK                    (7 << 20)
#define COMMAND_PATOFF_Y_SHIFT                   (20)
#define COMMAND_CLIP_SEL                         (1 << 23)

#define CMDEXTRA_SRC_COLORKEY                    (1 << 0)
#define CMDEXTRA_DST_COLORKEY                    (1 << 1)
#define CMDEXTRA_FORCE_PAT_ROW0                  (1 << 3)

#define SRC_FORMAT_STRIDE_MASK                   (0x1fff)
#define SRC_FORMAT_COL_MASK                      (0xf << 16)
#define SRC_FORMAT_COL_1_BPP                     (0 << 16)
#define SRC_FORMAT_COL_8_BPP                     (1 << 16)
#define SRC_FORMAT_COL_15_BPP                    (2 << 16)
#define SRC_FORMAT_COL_16_BPP                    (3 << 16)
#define SRC_FORMAT_COL_24_BPP                    (4 << 16)
#define SRC_FORMAT_COL_32_BPP                    (5 << 16)
#define SRC_FORMAT_COL_YUYV                      (8 << 16)
#define SRC_FORMAT_COL_UYVY                      (9 << 16)
#define SRC_FORMAT_BYTE_SWIZZLE                  (1 << 20)
#define SRC_FORMAT_WORD_SWIZZLE                  (1 << 21)
#define SRC_FORMAT_PACKING_MASK                  (3 << 22)
#define SRC_FORMAT_PACKING_STRIDE                (0 << 22)
#define SRC_FORMAT_PACKING_BYTE                  (1 << 22)
#define SRC_FORMAT_PACKING_WORD                  (2 << 22)
#define SRC_FORMAT_PACKING_DWORD                 (3 << 22)

#define DST_FORMAT_STRIDE_MASK                   (0x1fff)
#define DST_FORMAT_COL_MASK                      (0xf << 16)
#define DST_FORMAT_COL_8_BPP                     (1 << 16)
#define DST_FORMAT_COL_15_BPP                    (2 << 16)
#define DST_FORMAT_COL_16_BPP                    (3 << 16)
#define DST_FORMAT_COL_24_BPP                    (4 << 16)
#define DST_FORMAT_COL_32_BPP                    (5 << 16)

#define BRES_ERROR_MASK                          (0xffff)
#define BRES_ERROR_USE                           (1 << 31)

#ifdef ENABLE_BANSHEEBLT_LOG
int bansheeblt_do_log = ENABLE_BANSHEEBLT_LOG;

static void
bansheeblt_log(const char *fmt, ...)
{
    va_list ap;

    if (bansheeblt_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define bansheeblt_log(fmt, ...)
#endif

/* Whether the source's pixels are 4:2:2's, two to a pair that shares its chroma. */
static int
src_pairs(const voodoo_t *voodoo)
{
    const uint32_t format = voodoo->banshee_blt.srcFormat & SRC_FORMAT_COL_MASK;

    return (format == SRC_FORMAT_COL_YUYV) || (format == SRC_FORMAT_COL_UYVY);
}

/* The bits of a pixel of the source's format. */
static int
src_bits(const voodoo_t *voodoo)
{
    switch (voodoo->banshee_blt.srcFormat & SRC_FORMAT_COL_MASK) {
        case SRC_FORMAT_COL_1_BPP:
            return 1;
        case SRC_FORMAT_COL_8_BPP:
            return 8;
        case SRC_FORMAT_COL_24_BPP:
            return 24;
        case SRC_FORMAT_COL_32_BPP:
            return 32;

        default: /* 15 and 16 bpp, and a 4:2:2 pixel */
            return 16;
    }
}

/* A host blit's rows: the bytes of a row's pixels, srcSize's width for a stretch and dstSize's for a blit, and the
   bytes from one row to the next, srcFormat's stride or packed, the row's bytes rounded up to a byte, a word or a
   double word (Banshee r1.1 srcFormat bits 23:22). */
static void
update_src_stride(voodoo_t *voodoo)
{
    const int bpp     = src_bits(voodoo);
    const int packing = (int) ((voodoo->banshee_blt.srcFormat & SRC_FORMAT_PACKING_MASK) >> 22);
    const int unit    = packing ? (1 << (packing - 1)) : 1; /* bytes, packed to 1, 2 or 4 */

    voodoo->banshee_blt.host_data_size_src  = (voodoo->banshee_blt.srcSizeX * bpp + 7) >> 3;
    voodoo->banshee_blt.host_data_size_dest = (voodoo->banshee_blt.dstSizeX * bpp + 7) >> 3;
    if (packing) {
        voodoo->banshee_blt.src_stride_src  = (voodoo->banshee_blt.host_data_size_src + unit - 1) & ~(unit - 1);
        voodoo->banshee_blt.src_stride_dest = (voodoo->banshee_blt.host_data_size_dest + unit - 1) & ~(unit - 1);
    } else {
        voodoo->banshee_blt.src_stride_src  = voodoo->banshee_blt.src_stride;
        voodoo->banshee_blt.src_stride_dest = voodoo->banshee_blt.src_stride;
    }
}

/* The signed 13 bits of a corner's x, and of its y from bit 16. */
static int
corner_x(uint32_t xy)
{
    return ((int32_t) (xy << 19)) >> 19;
}

static int
corner_y(uint32_t xy)
{
    return ((int32_t) (xy << 3)) >> 19;
}

/* Sets srcXY, and dstXY, as a write to the register does, and one to the launch area for the commands that take
   the corner there. */
static void
set_src_corner(voodoo_t *voodoo, uint32_t xy)
{
    voodoo->banshee_blt.srcXY = xy;
    voodoo->banshee_blt.srcX  = corner_x(xy);
    voodoo->banshee_blt.srcY  = corner_y(xy);
}

static void
set_dst_corner(voodoo_t *voodoo, uint32_t xy)
{
    voodoo->banshee_blt.dstXY = xy;
    voodoo->banshee_blt.dstX  = corner_x(xy);
    voodoo->banshee_blt.dstY  = corner_y(xy);
}

static void
end_command(voodoo_t *voodoo)
{
    /* command bits 11:10: after a blt or a fill dstXY moves on by dstSize (Banshee r1.1 command register) */
    const uint32_t command = voodoo->banshee_blt.command;
    uint32_t       xy      = voodoo->banshee_blt.dstXY;

    if (command & COMMAND_INC_X_START)
        xy = (xy & 0xffff0000u) | ((xy + (uint32_t) voodoo->banshee_blt.dstSizeX) & 0xffffu);
    if (command & COMMAND_INC_Y_START)
        xy = (xy & 0xffffu) | ((xy + ((uint32_t) voodoo->banshee_blt.dstSizeY << 16)) & 0xffff0000u);
    if (command & (COMMAND_INC_X_START | COMMAND_INC_Y_START))
        set_dst_corner(voodoo, xy);
}

/* A format of whole pixels as gfx3d names it, by the code srcFormat and dstFormat share for it: indices of 8 bits,
   15 bits whose top bit no key compares, RGB565, RGB888 packed in 3 bytes, or 32 bits whose top byte no key
   compares. 0 for a code that is none of them.

   Code 2 is 15 bpp, ARRR_RRGG_GGGB_BBBB: the specification's code table leaves it out, but its text ("8, 15, 16,
   24, or 32") and its conversion table have it, and 3dfx's NT 4.0 and 2000 drivers write it for a 15 bpp desktop.
   A pixel converted to it has a top bit of 0 ("alpha dropped"). */
static int
pixel_format(uint32_t code, gfx3d_format_t *format)
{
    switch (code) {
        case DST_FORMAT_COL_8_BPP:
            *format = GFX3D_FMT_CI8;
            return 1;
        case DST_FORMAT_COL_15_BPP:
            *format = GFX3D_FMT_XRGB1555;
            return 1;
        case DST_FORMAT_COL_16_BPP:
            *format = GFX3D_FMT_RGB565;
            return 1;
        case DST_FORMAT_COL_24_BPP:
            *format = GFX3D_FMT_RGB888;
            return 1;
        case DST_FORMAT_COL_32_BPP:
            *format = GFX3D_FMT_XRGB8888;
            return 1;

        default:
            return 0;
    }
}

/* A buffer of the engine's in video memory: pixels from a base in rows a stride of bytes apart, or with the base's
   tiled bit in tiles of 128 bytes by 32 rows, a stride of bytes from a band of them to the next. */
static void
buffer_of(gfx3d_buffer_t *b, uint32_t base, int stride, int tiled)
{
    memset(b, 0, sizeof(gfx3d_buffer_t));
    b->offset = base;
    b->pitch  = (uint32_t) stride;
    if (tiled) {
        b->layout           = GFX3D_LAYOUT_TILES;
        b->log2_tile_width  = 7;
        b->log2_tile_height = 5;
    }
}

/* Whether a pixel of a surface in video memory may lie past its end, where an address wraps: one of columns left
   to right in rows top to bottom, the last of each not among them, of bytes each. A surface none of whose pixels
   does is left to say so, for a renderer that copies only such. */
static int
past_memory(const voodoo_t *voodoo, const gfx3d_buffer_t *b, unsigned int bytes, int left, int top, int right, int bottom)
{
    const uint64_t row_end = (uint64_t) right * bytes;
    uint64_t       end;

    if ((left < 0) || (top < 0))
        return 1;
    if ((right <= left) || (bottom <= top))
        return 0;
    if (b->layout == GFX3D_LAYOUT_TILES)
        end = b->offset + (uint64_t) ((uint32_t) (bottom - 1) >> b->log2_tile_height) * b->pitch
            + ((((row_end - 1) >> b->log2_tile_width) + 1) << (b->log2_tile_width + b->log2_tile_height));
    else
        end = b->offset + (uint64_t) (bottom - 1) * b->pitch + row_end;
    return end > ((uint64_t) voodoo->fb_mask + 1);
}

/* The command's pattern, 8 pixels by 8: its pixel 0, 0 lies at the command's offsets from the destination's, and
   with FORCE_PAT_ROW0 every row is row 0. A monochrome one takes a row from each byte of the first two pattern
   registers, the leftmost pixel in the byte's top bit: a set bit is the foreground and a clear one the background,
   or with TRANS_MONO a pixel left as it is. A colour one is the destination's pixels as the registers pack them. */
static void
pattern_of(const voodoo_t *voodoo, gfx3d_pattern_t *p)
{
    const uint32_t  command = voodoo->banshee_blt.command;
    const int       row0    = (voodoo->banshee_blt.commandExtra & CMDEXTRA_FORCE_PAT_ROW0) != 0;
    const uint32_t *pixels  = voodoo->banshee_blt.colorPattern;

    p->log2_width  = 3;
    p->log2_height = row0 ? 0 : 3;
    p->origin_x    = voodoo->banshee_blt.patoff_x;
    p->origin_y    = row0 ? 0 : voodoo->banshee_blt.patoff_y;
    if (command & COMMAND_PATTERN_MONO) {
        p->kind        = GFX3D_PATTERN_MONO;
        p->transparent = (command & COMMAND_TRANS_MONO) != 0;
        p->foreground  = voodoo->banshee_blt.colorFore;
        p->background  = voodoo->banshee_blt.colorBack;
        for (int row = 0; row < 8; row++)
            p->rows[row] = (voodoo->banshee_blt.colorPattern[row >> 2] >> ((row & 3) * 8)) & 0xff;
        return;
    }
    switch (voodoo->banshee_blt.dstFormat & DST_FORMAT_COL_MASK) {
        case DST_FORMAT_COL_8_BPP:
            pixels = voodoo->banshee_blt.colorPattern8;
            break;
        case DST_FORMAT_COL_15_BPP:
        case DST_FORMAT_COL_16_BPP:
            pixels = voodoo->banshee_blt.colorPattern16;
            break;
        case DST_FORMAT_COL_24_BPP:
            pixels = voodoo->banshee_blt.colorPattern24;
            break;

        default:
            break;
    }
    p->kind = GFX3D_PATTERN_COLOR;
    memcpy(p->pixels, pixels, sizeof(p->pixels));
}

/* Whether a pixel the command draws depends on its pattern: a raster operation its keys may choose reads the pattern,
   or a monochrome pattern's clear bits leave pixels as they are. A command none of whose pixels does is given no
   pattern, which gfx3d draws faster. */
static int
pattern_shows(const voodoo_t *voodoo)
{
    const uint32_t command = voodoo->banshee_blt.command;
    const int      keyed   = (voodoo->banshee_blt.commandExtra & (CMDEXTRA_SRC_COLORKEY | CMDEXTRA_DST_COLORKEY)) != 0;

    if ((command & (COMMAND_PATTERN_MONO | COMMAND_TRANS_MONO)) == (COMMAND_PATTERN_MONO | COMMAND_TRANS_MONO))
        return 1;
    for (int key = 0; key < (keyed ? 4 : 1); key++)
        if (gfx3d_rop_operands(voodoo->banshee_blt.rops[key]) & GFX3D_ROP_P)
            return 1;
    return 0;
}

/* A blit of the command's into its destination: inside the clip rectangle the command selects, with its pattern,
   and by ROP0 where the destination's pixel is outside the destination key's range and ROP1 where it is inside,
   the key's bit of commandExtra set. 0 when the engine does not draw at the destination's depth. */
static int
blit_begin(const voodoo_t *voodoo, gfx3d_blit_t *op)
{
    const clip_t  *clip = &voodoo->banshee_blt.clip[(voodoo->banshee_blt.command & COMMAND_CLIP_SEL) ? 1 : 0];
    gfx3d_format_t format;

    if (!pixel_format(voodoo->banshee_blt.dstFormat & DST_FORMAT_COL_MASK, &format))
        return 0;
    gfx3d_blit_reset(op);
    op->dst.format = format;
    buffer_of(&op->dst.buffer, voodoo->banshee_blt.dstBaseAddr, voodoo->banshee_blt.dst_stride, voodoo->banshee_blt.dstBaseAddr_tiled != 0);
    op->clip_left   = clip->x_min;
    op->clip_top    = clip->y_min;
    op->clip_right  = clip->x_max;
    op->clip_bottom = clip->y_max;
    if (pattern_shows(voodoo))
        pattern_of(voodoo, &op->pattern);
    for (int key = 0; key < 4; key++)
        op->outcome[key].rop = voodoo->banshee_blt.rops[key];
    if (voodoo->banshee_blt.commandExtra & CMDEXTRA_DST_COLORKEY) {
        op->dest_key.mode   = GFX3D_KEY_RANGE;
        op->dest_key.format = format;
        op->dest_key.low    = voodoo->banshee_blt.dstColorkeyMin;
        op->dest_key.high   = voodoo->banshee_blt.dstColorkeyMax;
    }
    return 1;
}

/* blit_begin() for a blit of the foreground colour, as a fill, a line and a polygon are. */
static int
fill_begin(const voodoo_t *voodoo, gfx3d_blit_t *op)
{
    if (!blit_begin(voodoo, op))
        return 0;
    op->source.kind  = GFX3D_BLIT_SRC_SOLID;
    op->source.value = voodoo->banshee_blt.colorFore;
    return 1;
}

/* Has the display draw again the pages first to last of video memory, their addresses wrapping at its end. */
static void
mark_pages(voodoo_t *voodoo, uint32_t first, uint32_t last)
{
    const uint32_t pages = (voodoo->fb_mask >> 12) + 1;
    uint32_t       count = ((last - (first & ~0xfffu)) >> 12) + 1;

    if ((last < first) || (count > pages))
        count = pages;
    for (uint32_t page = first >> 12; count; page++, count--)
        voodoo->changedvram[page & (pages - 1)] = changeframecount;
}

/* Has the display draw again what a blit's rectangles cover of the destination: the rows of each inside the clip
   rectangle, or the bands of tiles those rows lie in. */
static void
mark_drawn(voodoo_t *voodoo, const gfx3d_blit_t *op)
{
    const gfx3d_buffer_t *b     = &op->dst.buffer;
    const unsigned int    bytes = gfx3d_bytes_per_pixel(op->dst.format);

    for (unsigned int i = 0; i < op->rect_count; i++) {
        const int left   = (op->rects[i].left > op->clip_left) ? op->rects[i].left : op->clip_left;
        const int top    = (op->rects[i].top > op->clip_top) ? op->rects[i].top : op->clip_top;
        const int right  = (op->rects[i].right < op->clip_right) ? op->rects[i].right : op->clip_right;
        const int bottom = (op->rects[i].bottom < op->clip_bottom) ? op->rects[i].bottom : op->clip_bottom;

        if ((right <= left) || (bottom <= top))
            continue;
        if (b->layout == GFX3D_LAYOUT_TILES)
            mark_pages(voodoo, b->offset + ((uint32_t) top >> b->log2_tile_height) * b->pitch,
                       b->offset + ((((uint32_t) bottom - 1) >> b->log2_tile_height) + 1) * b->pitch - 1);
        else
            mark_pages(voodoo, gfx3d_address_rows(b, left, top, bytes), gfx3d_address_rows(b, right, bottom - 1, bytes) - 1);
    }
}

/* Has a blit's destination wrap at the end of video memory where a pixel its rectangles cover inside the clip
   rectangle may lie past it. */
static void
bound_destination(const voodoo_t *voodoo, gfx3d_blit_t *op)
{
    const unsigned int bytes = gfx3d_bytes_per_pixel(op->dst.format);

    for (unsigned int i = 0; (i < op->rect_count) && !op->dst.wrap; i++)
        op->dst.wrap = past_memory(voodoo, &op->dst.buffer, bytes, MAX(op->rects[i].left, op->clip_left), MAX(op->rects[i].top, op->clip_top),
                                   MIN(op->rects[i].right, op->clip_right), MIN(op->rects[i].bottom, op->clip_bottom));
}

/* The engine's clocks for a draw: its 128-bit datapath moves 16 bytes a clock, 8 16-bit pixels filled (Banshee r1.1
   and Voodoo3 r1.0, Memory Architecture), each pixel written and, from a source in video memory, read, a monochrome
   source's a bit; a line takes a pixel a clock. */
#define B2D_DATAPATH_BITS 128

static uint32_t
blit_source_bits(const gfx3d_blit_t *op)
{
    if (op->source.surface.buffer.memory) /* from the host, not video memory */
        return 0;
    switch (op->source.kind) {
        case GFX3D_BLIT_SRC_MONO:
            return 1;
        case GFX3D_BLIT_SRC_SURFACE:
            return 8 * gfx3d_bytes_per_pixel(op->source.surface.format);
        default:
            return 0;
    }
}

static uint32_t
blit_clocks(const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    const uint64_t bits   = 8 * gfx3d_bytes_per_pixel(op->dst.format) + blit_source_bits(op);
    uint64_t       pixels = 0;

    if (walk)
        return walk->pixels;
    for (unsigned int i = 0; i < op->rect_count; i++) {
        const gfx3d_blit_rect_t *r = &op->rects[i];

        if ((r->right > r->left) && (r->bottom > r->top))
            pixels += (uint64_t) (r->right - r->left) * (uint64_t) (r->bottom - r->top);
    }
    return (uint32_t) ((pixels * bits + B2D_DATAPATH_BITS - 1) / B2D_DATAPATH_BITS);
}

/* Draws a blit, or a line of one along walk with its stipple when walk is not NULL, after the triangles queued
   before it, with which the renderer orders it; the display draws it again once video memory holds it. */
static void
blit_draw(voodoo_t *voodoo, gfx3d_blit_t *op, const gfx3d_line_walk_t *walk, const gfx3d_line_pattern_t *stipple)
{
    voodoo_timing_charge(&voodoo->timing, blit_clocks(op, walk));
    bound_destination(voodoo, op);
    voodoo_wait_for_render_thread_idle(voodoo);
    if (walk ? voodoo_gfx3d_blit_line(voodoo, op, walk, stipple) : voodoo_gfx3d_blit(voodoo, op))
        mark_drawn(voodoo, op);
}

/* A blit's source from the registers, but for the buffer its pixels lie in. 0 for one the engine does not draw from.

   One of a bit a pixel is the foreground colour where the bit is set and the background elsewhere, or with
   TRANS_MONO a pixel left as it is, and no key compares it. One of the destination's format is read as it is.
   Between 16, 24 and 32 bits a pixel the engine converts: fewer bits a channel widen by their top bits again
   below them, more are cut, and a pixel made 32 bits has a top byte of 0. A 4:2:2 pixel, 16 bits with the chroma
   of the pair it is in, becomes those formats' red, green and blue by ITU-R BT.601 over the whole of 0 to 255.
   Indices of 8 bits convert neither way.

   With the source key's bit of commandExtra set, a pixel inside the key's range as the source's own format holds
   it draws by ROP2 and ROP3; no key compares a 4:2:2 one. */
static int
source_begin(const voodoo_t *voodoo, gfx3d_blit_t *op)
{
    switch (voodoo->banshee_blt.srcFormat & SRC_FORMAT_COL_MASK) {
        case SRC_FORMAT_COL_1_BPP:
            op->source.kind        = GFX3D_BLIT_SRC_MONO;
            op->source.foreground  = voodoo->banshee_blt.colorFore;
            op->source.background  = voodoo->banshee_blt.colorBack;
            op->source.transparent = (voodoo->banshee_blt.command & COMMAND_TRANS_MONO) != 0;
            return 1;
        case SRC_FORMAT_COL_YUYV:
            op->source.surface.format = GFX3D_FMT_YUYV;
            break;
        case SRC_FORMAT_COL_UYVY:
            op->source.surface.format = GFX3D_FMT_UYVY;
            break;

        default:
            if (!pixel_format(voodoo->banshee_blt.srcFormat & SRC_FORMAT_COL_MASK, &op->source.surface.format))
                return 0;
            break;
    }
    op->source.kind = GFX3D_BLIT_SRC_SURFACE;
    if (op->source.surface.format != op->dst.format) {
        if ((op->source.surface.format == GFX3D_FMT_CI8) || (op->dst.format == GFX3D_FMT_CI8))
            return 0;
        op->source.convert = GFX3D_CONVERT_CHANNELS;
        op->source.yuv     = voodoo_yuv;
    }
    if ((voodoo->banshee_blt.commandExtra & CMDEXTRA_SRC_COLORKEY) && !src_pairs(voodoo)) {
        op->source_key.mode   = GFX3D_KEY_RANGE;
        op->source_key.format = op->source.surface.format;
        op->source_key.low    = voodoo->banshee_blt.srcColorkeyMin;
        op->source_key.high   = voodoo->banshee_blt.srcColorkeyMax;
    }
    return 1;
}

/* How far along its count an axis of a stretch starts a blit, in dst_size a texel: the error falls by src_size a
   pixel and each time it is below 0 takes dst_size and steps the source, so from an error of e the count starts
   dst_size - 1 - e along. The engine's own term starts it half a texel along, at the first pixel's centre, as 3dfx's
   drivers stretch on the CPU: every pixel reads the texel under its centre, inside the source whatever the sizes, and
   a stretch of one row repeats that row, as the NT 4.0 driver's StretchBlt has it. The register's term, where its
   bit 31 says to use it, is held below dst_size. */
static uint32_t
stretch_phase(uint32_t reg, int src_size, int dst_size)
{
    const int term = (int) (reg & BRES_ERROR_MASK);

    if (!(reg & BRES_ERROR_USE))
        return (uint32_t) (src_size / 2);
    return (uint32_t) (dst_size - 1 - ((term < dst_size) ? term : (dst_size - 1)));
}

/* An axis of a stretch as gfx3d steps a source along it, src_size texels over dst_size pixels by the engine's
   count. */
static void
stretch_step(gfx3d_step_t *step, uint32_t error_reg, int src_size, int dst_size)
{
    step->phase       = (dst_size > 0) ? stretch_phase(error_reg, src_size, dst_size) : 0;
    step->step        = (uint32_t) src_size;
    step->denominator = (uint32_t) dst_size;
}

/* Turns a step that counts its texels over count pixels from the last pixel back into the step from the first pixel
   on that reads the same texels, as gfx3d steps a source; returns how many texels the first pixel's lies before
   the last one's, 0 or below. */
static int
step_from_far_end(gfx3d_step_t *step, int count)
{
    const int64_t denominator = step->denominator ? step->denominator : 1;
    const int64_t far         = denominator - 1 - ((int64_t) (count - 1) * step->step + step->phase);
    const int64_t texels      = (far >= 0) ? (far / denominator) : -((denominator - 1 - far) / denominator);

    step->phase = (uint32_t) (far - texels * denominator);
    return (int) texels;
}

/* The texels a step reads along count pixels, the first among them. */
static int
step_span(const gfx3d_step_t *step, int count)
{
    const uint32_t denominator = step->denominator ? step->denominator : 1;

    return (count > 0) ? ((int) (((uint64_t) (count - 1) * step->step + step->phase) / denominator) + 1) : 0;
}

/* Draws rows of the blit under way from dstXY's column and row dst_y on, dstSize's width of pixels each: the first
   pixel from texel src_x, src_y of the source, the others along the row by x_dir and along the column by y_dir,
   the source's texels the same way by its steps. Each pixel reads what those before it wrote. A source in video
   memory wraps at its end as the destination does. */
static void
blit_rows(voodoo_t *voodoo, gfx3d_blit_t *op, int dst_y, int rows, int src_x, int src_y, int x_dir, int y_dir)
{
    const int         mono = op->source.kind == GFX3D_BLIT_SRC_MONO;
    gfx3d_surface_t  *from = &op->source.surface;
    gfx3d_blit_rect_t r;
    int               right;

    voodoo_gfx3d_rect(&r, voodoo->banshee_blt.dstX, x_dir, voodoo->banshee_blt.dstSizeX, dst_y, y_dir, rows);
    r.src_x = src_x + (r.left - voodoo->banshee_blt.dstX);
    r.src_y = src_y + (r.top - dst_y);
    right   = r.src_x + step_span(&op->source.x, r.right - r.left);
    if (!from->buffer.memory)
        from->wrap = past_memory(voodoo, &from->buffer, mono ? 1 : gfx3d_bytes_per_pixel(from->format), mono ? (r.src_x >> 3) : r.src_x, r.src_y,
                                 mono ? ((right + 7) >> 3) : right, r.src_y + step_span(&op->source.y, rows));
    op->order      = GFX3D_BLIT_WALKED;
    op->x_reverse  = x_dir < 0;
    op->y_reverse  = y_dir < 0;
    op->rects      = &r;
    op->rect_count = 1;
    blit_draw(voodoo, op, NULL, NULL);
}

/* A rectangle of the foreground colour, dstSize pixels from dstXY: to the right and down, or with the command's
   direction bits to the left and up. */
static void
banshee_do_rectfill(voodoo_t *voodoo)
{
    gfx3d_blit_rect_t r;
    gfx3d_blit_t      op;

    if (fill_begin(voodoo, &op)) {
        voodoo_gfx3d_rect(&r, voodoo->banshee_blt.dstX, (voodoo->banshee_blt.command & COMMAND_DX) ? -1 : 1, voodoo->banshee_blt.dstSizeX,
                          voodoo->banshee_blt.dstY, (voodoo->banshee_blt.command & COMMAND_DY) ? -1 : 1, voodoo->banshee_blt.dstSizeY);
        op.rects      = &r;
        op.rect_count = 1;
        blit_draw(voodoo, &op, NULL, NULL);
    }
    end_command(voodoo);
}

/* A rectangle of video memory onto the destination, dstSize pixels from srcXY onto dstXY: to the right and down, or
   with the command's direction bits to the left and up, both rectangles from the corner the bits name. The
   source's rows are the stride a row of the blit has by srcFormat's packing bits apart. The destination's row moves
   past the blit for the next one, whose source corner its launch gives. */
static void
banshee_do_screen_to_screen_blt(voodoo_t *voodoo)
{
    const int    rows  = voodoo->banshee_blt.dstSizeY;
    const int    y_dir = (voodoo->banshee_blt.command & COMMAND_DY) ? -1 : 1;
    gfx3d_blit_t op;

    if (blit_begin(voodoo, &op) && source_begin(voodoo, &op)) {
        buffer_of(&op.source.surface.buffer, voodoo->banshee_blt.srcBaseAddr, voodoo->banshee_blt.src_stride_dest,
                  voodoo->banshee_blt.srcBaseAddr_tiled != 0);
        blit_rows(voodoo, &op, voodoo->banshee_blt.dstY, rows, voodoo->banshee_blt.srcX, voodoo->banshee_blt.srcY,
                  (voodoo->banshee_blt.command & COMMAND_DX) ? -1 : 1, y_dir);
    }
    voodoo->banshee_blt.dstY += y_dir * rows;
    end_command(voodoo);
}

/* A rectangle of video memory stretched onto the destination: srcSize texels from srcXY over dstSize pixels from
   dstXY, to the right whatever the command's DX, and down the screen or with its DY up it, the source's rows the
   same way from srcXY. The source's rows are srcFormat's stride apart. */
static void
banshee_do_screen_to_screen_stretch_blt(voodoo_t *voodoo)
{
    const int    rows  = voodoo->banshee_blt.dstSizeY;
    const int    y_dir = (voodoo->banshee_blt.command & COMMAND_DY) ? -1 : 1;
    int          src_y = voodoo->banshee_blt.srcY;
    gfx3d_blit_t op;

    if ((rows > 0) && blit_begin(voodoo, &op) && source_begin(voodoo, &op)) {
        buffer_of(&op.source.surface.buffer, voodoo->banshee_blt.srcBaseAddr, voodoo->banshee_blt.src_stride_src,
                  voodoo->banshee_blt.srcBaseAddr_tiled != 0);
        stretch_step(&op.source.x, voodoo->banshee_blt.bresError1, voodoo->banshee_blt.srcSizeX, voodoo->banshee_blt.dstSizeX);
        stretch_step(&op.source.y, voodoo->banshee_blt.bresError0, voodoo->banshee_blt.srcSizeY, rows);
        /* up the screen the count runs from the bottom row, and gfx3d's from the top one: blit_rows() takes the
           bottom row's texel row, rows - 1 below the top one's when the source steps a row a row */
        if (y_dir < 0)
            src_y += step_from_far_end(&op.source.y, rows) + (rows - 1);
        blit_rows(voodoo, &op, voodoo->banshee_blt.dstY, rows, voodoo->banshee_blt.srcX, src_y, 1, y_dir);
    }
    voodoo->banshee_blt.dstY += y_dir * rows;
    end_command(voodoo);
}

/* Whether the command under way stretches rows from the host. */
static int
host_stretches(const voodoo_t *voodoo)
{
    return (voodoo->banshee_blt.command & COMMAND_CMD_MASK) == COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT;
}

/* How a host blit steps its source along a row: a texel a pixel, or a stretch's srcSize's width of texels over
   dstSize's width of pixels. */
static void
host_step(const voodoo_t *voodoo, gfx3d_step_t *step)
{
    if (host_stretches(voodoo))
        stretch_step(step, voodoo->banshee_blt.bresError1, voodoo->banshee_blt.srcSizeX, voodoo->banshee_blt.dstSizeX);
}

/* The way a host blit's rows go: down the screen, or up it with the command's DY. */
static int
host_direction(const voodoo_t *voodoo)
{
    return (voodoo->banshee_blt.command & COMMAND_DY) ? -1 : 1;
}

/* Draws rows of a host blit from memory that holds them a pitch of bytes apart, the first from row dst_y of the
   destination and the pixel src_x of row src_y of the memory, left to right. */
static void
host_rows_draw(voodoo_t *voodoo, const gfx3d_memory_t *mem, int pitch, int dst_y, int rows, int src_x, int src_y)
{
    gfx3d_blit_t op;

    if (!blit_begin(voodoo, &op) || !source_begin(voodoo, &op))
        return;
    op.source.surface.buffer.memory = mem;
    op.source.surface.buffer.pitch  = (uint32_t) pitch;
    host_step(voodoo, &op.source.x);
    blit_rows(voodoo, &op, dst_y, rows, src_x, src_y, 1, host_direction(voodoo));
}

void
voodoo_2d_flush(voodoo_t *voodoo)
{
    const int      rows  = voodoo->banshee_blt.host_rows;
    const int      pitch = voodoo->banshee_blt.host_rows_pitch;
    gfx3d_memory_t mem;

    if (!rows)
        return;
    voodoo->banshee_blt.host_rows = 0;
    memset(&mem, 0, sizeof(mem));
    mem.base = voodoo->banshee_blt.host_rows_data;
    mem.size = sizeof(voodoo->banshee_blt.host_rows_data);
    /* rows that go up the screen wait from the last of the memory back, so that they lie as the screen's do */
    host_rows_draw(voodoo, &mem, pitch, voodoo->banshee_blt.host_rows_y, rows, voodoo->banshee_blt.host_rows_x,
                   (host_direction(voodoo) > 0) ? 0 : ((int) (mem.size / (size_t) pitch) - 1));
}

/* The bytes of a host blit's row that its pixels read, the first pixel the src_x th of them: a stretch's by its
   step, and both pixels of a 4:2:2 pair for either. */
static size_t
host_row_bytes(const voodoo_t *voodoo, int src_x)
{
    gfx3d_step_t step = { 0, 1, 1, INT32_MAX, 0 };
    int          texels;

    host_step(voodoo, &step);
    texels = src_x + step_span(&step, voodoo->banshee_blt.dstSizeX);
    texels += src_pairs(voodoo) ? (texels & 1) : 0;
    return (size_t) (texels * src_bits(voodoo) + 7) >> 3;
}

/* The row a host blit holds in host_data from byte offset on, its first pixel the src_x th of those bytes, waits to
   be drawn with the rows after it, and the blit moves on a row. As many rows wait as the engine has room for, all
   of one size from one pixel of their bytes, as a blit's are while no register is written; a row too long to wait
   is drawn at once. */
static void
host_row(voodoo_t *voodoo, int offset, int src_x)
{
    const int    y_dir = host_direction(voodoo);
    const size_t room  = sizeof(voodoo->banshee_blt.host_rows_data);
    const size_t held  = (size_t) voodoo->banshee_blt.host_rows;
    const size_t bytes = host_row_bytes(voodoo, src_x);

    if (bytes > room) {
        gfx3d_memory_t row;

        memset(&row, 0, sizeof(row));
        row.base = voodoo->banshee_blt.host_data + offset;
        row.size = sizeof(voodoo->banshee_blt.host_data) - (size_t) offset;
        host_rows_draw(voodoo, &row, (int) row.size, voodoo->banshee_blt.dstY, 1, src_x, 0);
    } else if (bytes) {
        if (!held) {
            voodoo->banshee_blt.host_rows_y     = voodoo->banshee_blt.dstY;
            voodoo->banshee_blt.host_rows_x     = src_x;
            voodoo->banshee_blt.host_rows_pitch = (int) bytes;
        }
        memcpy(voodoo->banshee_blt.host_rows_data + ((y_dir > 0) ? held : (room / bytes - 1 - held)) * bytes,
               voodoo->banshee_blt.host_data + offset, bytes);
        voodoo->banshee_blt.host_rows++;
        if ((held + 1) == (room / bytes))
            voodoo_2d_flush(voodoo);
    }
    voodoo->banshee_blt.dstY += y_dir;
}

/* A row of a host blit is complete: it is drawn while the blit has rows left, and the last ends the command, with
   every row that waited drawn. */
static void
host_row_complete(voodoo_t *voodoo, int offset, int src_x)
{
    if (voodoo->banshee_blt.cur_y >= voodoo->banshee_blt.dstSizeY)
        return;
    host_row(voodoo, offset, src_x);
    voodoo->banshee_blt.cur_y++;
    if (voodoo->banshee_blt.cur_y == voodoo->banshee_blt.dstSizeY) {
        voodoo_2d_flush(voodoo);
        end_command(voodoo);
    }
}

/* A word of a host blit's or a host stretch's data, its bytes and then its halves swapped where srcFormat says. It
   joins the row under way, dstSize's width of pixels or a stretch's srcSize's, and a row it completes is drawn.

   A blit's first pixel lies in the first word where srcXY's x says, a bit of the 32 or a byte of the 4. Packed by
   srcFormat's stride, a row ends with the word that holds its last pixel, whose other bytes are dropped, and the
   next row's first pixel lies a stride further on in the word that follows. Packed to bytes, words or double words,
   a row is its pixels' bytes rounded up to that many, and the next row follows on from its end, in the same word.

   The engine holds a row of host_data's size: the words of a longer one are dropped, and those of a row packed to
   no bytes. */
/* The bytes from one packed row of a host blit to the next: a stretch's of srcSize's width, a blit's of dstSize's. */
static int
host_packed_stride(const voodoo_t *voodoo)
{
    return host_stretches(voodoo) ? voodoo->banshee_blt.src_stride_src : voodoo->banshee_blt.src_stride_dest;
}

/* The row of a host blit under way in the words held: the bytes before its first byte, the bit of that byte it
   starts at, and the bytes it waits for. A packed row but the last waits for its padding too, which comes ahead of
   the next row's bytes; the last row's is never sent. */
static int
host_row_wait(const voodoo_t *voodoo, int *lead, int *bit)
{
    const int stretch = host_stretches(voodoo);
    const int mono    = (voodoo->banshee_blt.srcFormat & SRC_FORMAT_COL_MASK) == SRC_FORMAT_COL_1_BPP;
    const int width   = stretch ? voodoo->banshee_blt.srcSizeX : voodoo->banshee_blt.dstSizeX;
    const int bytes   = stretch ? voodoo->banshee_blt.host_data_size_src : voodoo->banshee_blt.host_data_size_dest;
    const int need    = mono ? (((voodoo->banshee_blt.srcX & 31) + width + 7) >> 3) : ((voodoo->banshee_blt.srcX & 3) + bytes);

    *lead = mono ? ((voodoo->banshee_blt.srcX >> 3) & 3) : (voodoo->banshee_blt.srcX & 3);
    *bit  = mono ? (voodoo->banshee_blt.srcX & 7) : 0;
    if (!(voodoo->banshee_blt.srcFormat & SRC_FORMAT_PACKING_MASK) || ((voodoo->banshee_blt.cur_y + 1) >= voodoo->banshee_blt.dstSizeY))
        return need;
    return MAX(need, *lead + host_packed_stride(voodoo));
}

static void
banshee_host_data(voodoo_t *voodoo, uint32_t data)
{
    const int packed = (voodoo->banshee_blt.srcFormat & SRC_FORMAT_PACKING_MASK) != SRC_FORMAT_PACKING_STRIDE;
    const int mono   = (voodoo->banshee_blt.srcFormat & SRC_FORMAT_COL_MASK) == SRC_FORMAT_COL_1_BPP;
    const int stride = host_packed_stride(voodoo);
    int       lead;
    int       bit;

    if ((host_row_wait(voodoo, &lead, &bit) > ((int) sizeof(voodoo->banshee_blt.host_data) - 4)) || (packed && (stride <= 0)))
        return;
    if (voodoo->banshee_blt.srcFormat & SRC_FORMAT_BYTE_SWIZZLE)
        data = (data >> 24) | ((data >> 8) & 0xff00) | ((data << 8) & 0xff0000) | (data << 24);
    if (voodoo->banshee_blt.srcFormat & SRC_FORMAT_WORD_SWIZZLE)
        data = (data >> 16) | (data << 16);

    *(uint32_t *) &voodoo->banshee_blt.host_data[voodoo->banshee_blt.host_data_count] = data;
    voodoo->banshee_blt.host_data_count += 4;
    while (voodoo->banshee_blt.host_data_count >= host_row_wait(voodoo, &lead, &bit)) {
        host_row_complete(voodoo, lead, bit);
        if (!packed) {
            voodoo->banshee_blt.srcX += (voodoo->banshee_blt.srcFormat & SRC_FORMAT_STRIDE_MASK) << (mono ? 3 : 0);
            voodoo->banshee_blt.host_data_count = 0;
            return;
        }
        if (voodoo->banshee_blt.cur_y >= voodoo->banshee_blt.dstSizeY) {
            voodoo->banshee_blt.host_data_count = 0; /* the blit has its rows */
            return;
        }
        /* the next row starts where this one's stride ends, at the same bit of a byte */
        voodoo->banshee_blt.host_data_count -= lead + stride;
        memmove(voodoo->banshee_blt.host_data, voodoo->banshee_blt.host_data + lead + stride,
                (size_t) voodoo->banshee_blt.host_data_count);
        voodoo->banshee_blt.srcX = bit;
    }
}

/* A line from srcXY to dstXY, which takes its place as the next line's start: a pixel a step along the longer of
   its two extents, the other stepping where an error that starts at half the longer falls below 0. A line draws its
   last pixel and a polyline's segment leaves it to the next.

   The stipple picks the source ("colorFore will be used in the ROP in place of source data"): the bit of lineStipple
   at the stipple's position (every bit set without STIPPLE_LINE) gives the foreground or the background, or with
   TRANS_MONO a clear bit leaves the pixel as it is; P is the pattern at the pixel, as a fill's. 3dfx's Windows 9x
   driver draws styled pens by ROPs of S. A bit lasts the repeat count's pixels and one more, and the bit after the mask's
   last is bit 0. The position moves on past the pixels drawn, a polyline segment's last pixel not among them, and
   stays for the next line (Banshee r1.1 lineStyle's pseudo-code steps it a pixel generated). */
static void
banshee_do_line(voodoo_t *voodoo, int draw_last_pixel)
{
    const int            dx      = ABS(voodoo->banshee_blt.dstX - voodoo->banshee_blt.srcX);
    const int            dy      = ABS(voodoo->banshee_blt.dstY - voodoo->banshee_blt.srcY);
    const int            y_major = dx <= dy;
    const int            major   = y_major ? dy : dx;
    const int            minor   = y_major ? dx : dy;
    const unsigned int   repeat  = (unsigned int) voodoo->banshee_blt.line_rep_cnt + 1;
    const unsigned int   bits    = (unsigned int) voodoo->banshee_blt.line_bit_mask_size + 1;
    const unsigned int   counted = (unsigned int) voodoo->banshee_blt.line_pix_pos + (unsigned int) major + (draw_last_pixel ? 1 : 0);
    gfx3d_line_pattern_t stipple;
    gfx3d_line_walk_t    walk;
    gfx3d_blit_rect_t    bounds;
    gfx3d_blit_t         op;

    if (fill_begin(voodoo, &op)) {
        /* gfx3d steps the other extent where its error is above 0 */
        memset(&walk, 0, sizeof(walk));
        walk.x         = voodoo->banshee_blt.srcX;
        walk.y         = voodoo->banshee_blt.srcY;
        walk.pixels    = (unsigned int) major + (draw_last_pixel ? 1 : 0);
        walk.y_major   = y_major;
        walk.x_step    = (voodoo->banshee_blt.dstX > voodoo->banshee_blt.srcX) ? 1 : -1;
        walk.y_step    = (voodoo->banshee_blt.dstY > voodoo->banshee_blt.srcY) ? 1 : -1;
        walk.error     = minor - major / 2;
        walk.increment = minor;
        walk.decrement = -major;
        memset(&stipple, 0, sizeof(stipple));
        stipple.kind        = GFX3D_PATTERN_MONO;
        stipple.bits        = (voodoo->banshee_blt.command & COMMAND_STIPPLE_LINE) ? voodoo->banshee_blt.lineStipple : ~0u;
        stipple.lsb_first   = 1;
        stipple.length      = bits;
        stipple.repeat      = repeat;
        stipple.position    = (unsigned int) voodoo->banshee_blt.line_bit_pos;
        stipple.repeated    = (unsigned int) voodoo->banshee_blt.line_pix_pos;
        stipple.transparent = (voodoo->banshee_blt.command & COMMAND_TRANS_MONO) != 0;
        stipple.foreground  = voodoo->banshee_blt.colorFore;
        stipple.background  = voodoo->banshee_blt.colorBack;
        stipple.operand     = GFX3D_LINE_SOURCE;
        /* the line's bounds, for the rows the display draws again */
        voodoo_gfx3d_rect(&bounds, MIN(voodoo->banshee_blt.srcX, voodoo->banshee_blt.dstX), 1, dx + 1,
                          MIN(voodoo->banshee_blt.srcY, voodoo->banshee_blt.dstY), 1, dy + 1);
        op.rects      = &bounds;
        op.rect_count = 1;
        blit_draw(voodoo, &op, &walk, &stipple);
    }
    voodoo->banshee_blt.line_pix_pos = (int) (counted % repeat);
    voodoo->banshee_blt.line_bit_pos = (int) (((unsigned int) voodoo->banshee_blt.line_bit_pos + counted / repeat) % bits);
    voodoo->banshee_blt.srcX         = voodoo->banshee_blt.dstX;
    voodoo->banshee_blt.srcY         = voodoo->banshee_blt.dstY;
    voodoo->banshee_blt.srcXY        = ((uint32_t) voodoo->banshee_blt.srcX & 0xffff) | ((uint32_t) voodoo->banshee_blt.srcY << 16);
}

static void
banshee_polyfill_start(voodoo_t *voodoo)
{
    voodoo->banshee_blt.lx[0]  = voodoo->banshee_blt.srcX;
    voodoo->banshee_blt.ly[0]  = voodoo->banshee_blt.srcY;
    voodoo->banshee_blt.rx[0]  = voodoo->banshee_blt.dstX;
    voodoo->banshee_blt.ry[0]  = voodoo->banshee_blt.dstY;
    voodoo->banshee_blt.lx[1]  = voodoo->banshee_blt.srcX;
    voodoo->banshee_blt.ly[1]  = voodoo->banshee_blt.srcY;
    voodoo->banshee_blt.rx[1]  = voodoo->banshee_blt.dstX;
    voodoo->banshee_blt.ry[1]  = voodoo->banshee_blt.dstY;
    voodoo->banshee_blt.lx_cur = voodoo->banshee_blt.srcX;
    voodoo->banshee_blt.rx_cur = voodoo->banshee_blt.dstX;
}

/* A polygon's next vertex, and the spans it completes: the rows from the lower of the two edges' tops to the higher
   of their ends, each of the foreground colour from the left edge up to the right one, a blit's rectangle a span. */
static void
banshee_polyfill_continue(voodoo_t *voodoo, uint32_t data)
{
    gfx3d_blit_rect_t spans[64];
    gfx3d_blit_t      op;
    const int         draws = fill_begin(voodoo, &op);
    int               y     = MAX(voodoo->banshee_blt.ly[0], voodoo->banshee_blt.ry[0]);
    int               y_end;

    op.rects      = spans;
    op.rect_count = 0;

#if 0
    bansheeblt_log("Polyfill : data %08x\n", data);
#endif
    /*if r1.y>=l1.y, next vertex is left*/
    if (voodoo->banshee_blt.ry[1] >= voodoo->banshee_blt.ly[1]) {
        voodoo->banshee_blt.lx[1]    = corner_x(data);
        voodoo->banshee_blt.ly[1]    = corner_y(data);
        voodoo->banshee_blt.dx[0]    = ABS(voodoo->banshee_blt.lx[1] - voodoo->banshee_blt.lx[0]);
        voodoo->banshee_blt.dy[0]    = ABS(voodoo->banshee_blt.ly[1] - voodoo->banshee_blt.ly[0]);
        voodoo->banshee_blt.x_inc[0] = (voodoo->banshee_blt.lx[1] > voodoo->banshee_blt.lx[0]) ? 1 : -1;
        voodoo->banshee_blt.error[0] = voodoo->banshee_blt.dy[0] / 2;
    } else {
        voodoo->banshee_blt.rx[1]    = corner_x(data);
        voodoo->banshee_blt.ry[1]    = corner_y(data);
        voodoo->banshee_blt.dx[1]    = ABS(voodoo->banshee_blt.rx[1] - voodoo->banshee_blt.rx[0]);
        voodoo->banshee_blt.dy[1]    = ABS(voodoo->banshee_blt.ry[1] - voodoo->banshee_blt.ry[0]);
        voodoo->banshee_blt.x_inc[1] = (voodoo->banshee_blt.rx[1] > voodoo->banshee_blt.rx[0]) ? 1 : -1;
        voodoo->banshee_blt.error[1] = voodoo->banshee_blt.dy[1] / 2;
    }

#if 0
    bansheeblt_log("   verts now : %03i,%03i    %03i,%03i\n", voodoo->banshee_blt.lx[0], voodoo->banshee_blt.ly[0], voodoo->banshee_blt.rx[0], voodoo->banshee_blt.ry[0]);
    bansheeblt_log("               %03i,%03i    %03i,%03i\n", voodoo->banshee_blt.lx[1], voodoo->banshee_blt.ly[1], voodoo->banshee_blt.rx[1], voodoo->banshee_blt.ry[1]);
    bansheeblt_log("        left  dx=%i dy=%i x_inc=%i error=%i\n", voodoo->banshee_blt.dx[0],voodoo->banshee_blt.dy[0],voodoo->banshee_blt.x_inc[0],voodoo->banshee_blt.error[0]);
    bansheeblt_log("        right dx=%i dy=%i x_inc=%i error=%i\n", voodoo->banshee_blt.dx[1],voodoo->banshee_blt.dy[1],voodoo->banshee_blt.x_inc[1],voodoo->banshee_blt.error[1]);
#endif
    y_end = MIN(voodoo->banshee_blt.ly[1], voodoo->banshee_blt.ry[1]);
#if 0
    bansheeblt_log("Polyfill : draw spans from %i-%i\n", y, y_end);
#endif
    for (; y < y_end; y++) {
#if 0
        bansheeblt_log("   %i:  %i %i\n", y, voodoo->banshee_blt.lx_cur, voodoo->banshee_blt.rx_cur);
#endif
        /*Draw span from lx_cur to rx_cur*/
        if (draws && (voodoo->banshee_blt.lx_cur < voodoo->banshee_blt.rx_cur)) {
            voodoo_gfx3d_rect(&spans[op.rect_count++], voodoo->banshee_blt.lx_cur, 1, voodoo->banshee_blt.rx_cur - voodoo->banshee_blt.lx_cur, y, 1, 1);
            if (op.rect_count == (sizeof(spans) / sizeof(spans[0]))) {
                blit_draw(voodoo, &op, NULL, NULL);
                op.rect_count = 0;
            }
        }

        voodoo->banshee_blt.error[0] -= voodoo->banshee_blt.dx[0];
        while (voodoo->banshee_blt.error[0] < 0) {
            voodoo->banshee_blt.error[0] += voodoo->banshee_blt.dy[0];
            voodoo->banshee_blt.lx_cur += voodoo->banshee_blt.x_inc[0];
        }
        voodoo->banshee_blt.error[1] -= voodoo->banshee_blt.dx[1];
        while (voodoo->banshee_blt.error[1] < 0) {
            voodoo->banshee_blt.error[1] += voodoo->banshee_blt.dy[1];
            voodoo->banshee_blt.rx_cur += voodoo->banshee_blt.x_inc[1];
        }
    }
    if (op.rect_count)
        blit_draw(voodoo, &op, NULL, NULL);

    if (voodoo->banshee_blt.ry[1] == voodoo->banshee_blt.ly[1]) {
        voodoo->banshee_blt.lx[0] = voodoo->banshee_blt.lx[1];
        voodoo->banshee_blt.ly[0] = voodoo->banshee_blt.ly[1];
        voodoo->banshee_blt.rx[0] = voodoo->banshee_blt.rx[1];
        voodoo->banshee_blt.ry[0] = voodoo->banshee_blt.ry[1];
    } else if (voodoo->banshee_blt.ry[1] >= voodoo->banshee_blt.ly[1]) {
        voodoo->banshee_blt.lx[0] = voodoo->banshee_blt.lx[1];
        voodoo->banshee_blt.ly[0] = voodoo->banshee_blt.ly[1];
    } else {
        voodoo->banshee_blt.rx[0] = voodoo->banshee_blt.rx[1];
        voodoo->banshee_blt.ry[0] = voodoo->banshee_blt.ry[1];
    }
}

static inline void
banshee_do_2d_launch(voodoo_t *voodoo)
{
    voodoo->launch_pending                  = 0;
    voodoo->banshee_blt.rops[0]             = voodoo->banshee_blt.command >> 24;
    voodoo->banshee_blt.patoff_x            = (voodoo->banshee_blt.command & COMMAND_PATOFF_X_MASK) >> COMMAND_PATOFF_X_SHIFT;
    voodoo->banshee_blt.patoff_y            = (voodoo->banshee_blt.command & COMMAND_PATOFF_Y_MASK) >> COMMAND_PATOFF_Y_SHIFT;
    voodoo->banshee_blt.cur_y               = 0;
    set_dst_corner(voodoo, voodoo->banshee_blt.dstXY);
    set_src_corner(voodoo, voodoo->banshee_blt.srcXY);
    voodoo->banshee_blt.host_data_count     = 0;
}

/* Starts the command the registers hold, as its initiate bit does: one that takes nothing more to draw. */
static void
banshee_do_2d_blit(voodoo_t *voodoo)
{
    if (voodoo->launch_pending) {
        banshee_do_2d_launch(voodoo);
    }
    switch (voodoo->banshee_blt.command & COMMAND_CMD_MASK) {
        case COMMAND_CMD_NOP:
            break;

        case COMMAND_CMD_SCREEN_TO_SCREEN_BLT:
            banshee_do_screen_to_screen_blt(voodoo);
            break;

        case COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT:
            banshee_do_screen_to_screen_stretch_blt(voodoo);
            break;

        case COMMAND_CMD_RECTFILL:
            banshee_do_rectfill(voodoo);
            break;

        case COMMAND_CMD_LINE:
            banshee_do_line(voodoo, 1);
            break;

        case COMMAND_CMD_POLYLINE:
            banshee_do_line(voodoo, 0);
            break;

        default:
            bansheeblt_log("banshee_do_2d_blit: unknown command=%08x\n", voodoo->banshee_blt.command);
    }
}

/* A read of a 2D register but status and intCtrl: what was last written, but for what the engine moves, srcXY,
   dstXY and lineStyle's stipple position (Banshee r1.1 lineStyle: a read while idle gives the position the next line
   starts at). The pattern aliases are colorPattern 0 and 1. */
uint32_t
voodoo_2d_reg_readl(voodoo_t *voodoo, uint32_t addr)
{
    const uint32_t reg = addr & 0x1fc;

    switch (reg) {
        case 0x40:
            return (voodoo->banshee_blt.regs[0x40 >> 2] & ~0x1fff0000u) | ((uint32_t) voodoo->banshee_blt.line_pix_pos << 16)
                | ((uint32_t) voodoo->banshee_blt.line_bit_pos << 24);
        case 0x44:
        case 0x48:
            return voodoo->banshee_blt.colorPattern[(reg - 0x44) >> 2];
        case 0x5c:
            return voodoo->banshee_blt.srcXY;
        case 0x6c:
            return voodoo->banshee_blt.dstXY;
        default:
            if (reg >= 0x100)
                return voodoo->banshee_blt.colorPattern[(reg - 0x100) >> 2];
            if (reg < 0x80)
                return voodoo->banshee_blt.regs[reg >> 2];
            return 0xffffffff; /* the launch area */
    }
}

void
voodoo_2d_reg_writel(voodoo_t *voodoo, uint32_t addr, uint32_t val)
{
#if 0
    if ((addr & 0x1fc) != 0x80)
        bansheeblt_log("2D reg write %03x %08x\n", addr & 0x1fc, val);
#endif

    /* a host blit's rows that wait are drawn by the registers as they stood */
    if (((addr & 0x1fc) < 0x80) || ((addr & 0x1fc) >= 0x100))
        voodoo_2d_flush(voodoo);
    if ((addr & 0x1fc) < 0x80)
        voodoo->banshee_blt.regs[(addr & 0x7c) >> 2] = val;
    switch (addr & 0x1fc) {
        case 0x08:
            voodoo->banshee_blt.clip[0].x_min = val & 0xfff;
            voodoo->banshee_blt.clip[0].y_min = (val >> 16) & 0xfff;
            break;
        case 0x0c:
            voodoo->banshee_blt.clip[0].x_max = val & 0xfff;
            voodoo->banshee_blt.clip[0].y_max = (val >> 16) & 0xfff;
            break;
        case 0x10:
            voodoo->banshee_blt.dstBaseAddr       = val & 0xffffff;
            voodoo->banshee_blt.dstBaseAddr_tiled = val & 0x80000000;
            if (voodoo->banshee_blt.dstBaseAddr_tiled)
                voodoo->banshee_blt.dst_stride = (voodoo->banshee_blt.dstFormat & DST_FORMAT_STRIDE_MASK) * 128 * 32;
            else
                voodoo->banshee_blt.dst_stride = voodoo->banshee_blt.dstFormat & DST_FORMAT_STRIDE_MASK;
#if 0
            bansheeblt_log("dstBaseAddr=%08x\n", val);
#endif
            break;
        case 0x14:
            voodoo->banshee_blt.dstFormat = val;
            if (voodoo->banshee_blt.dstBaseAddr_tiled)
                voodoo->banshee_blt.dst_stride = (voodoo->banshee_blt.dstFormat & DST_FORMAT_STRIDE_MASK) * 128 * 32;
            else
                voodoo->banshee_blt.dst_stride = voodoo->banshee_blt.dstFormat & DST_FORMAT_STRIDE_MASK;
#if 0
            bansheeblt_log("dstFormat=%08x\n", val);
#endif
            break;

        case 0x18:
            voodoo->banshee_blt.srcColorkeyMin = val & 0xffffff;
            break;
        case 0x1c:
            voodoo->banshee_blt.srcColorkeyMax = val & 0xffffff;
            break;
        case 0x20:
            voodoo->banshee_blt.dstColorkeyMin = val & 0xffffff;
            break;
        case 0x24:
            voodoo->banshee_blt.dstColorkeyMax = val & 0xffffff;
            break;

        case 0x28:
            voodoo->banshee_blt.bresError0 = val;
            break;
        case 0x2c:
            voodoo->banshee_blt.bresError1 = val;
            break;

        case 0x30:
            voodoo->banshee_blt.rops[1] = val & 0xff;
            voodoo->banshee_blt.rops[2] = (val >> 8) & 0xff;
            voodoo->banshee_blt.rops[3] = (val >> 16) & 0xff;
#if 0
            bansheeblt_log("rop=%08x\n", val);
#endif
            break;
        case 0x34:
            voodoo->banshee_blt.srcBaseAddr       = val & 0xffffff;
            voodoo->banshee_blt.srcBaseAddr_tiled = val & 0x80000000;
            if (voodoo->banshee_blt.srcBaseAddr_tiled)
                voodoo->banshee_blt.src_stride = (voodoo->banshee_blt.srcFormat & SRC_FORMAT_STRIDE_MASK) * 128 * 32;
            else
                voodoo->banshee_blt.src_stride = voodoo->banshee_blt.srcFormat & SRC_FORMAT_STRIDE_MASK;
            update_src_stride(voodoo);
#if 0
            bansheeblt_log("srcBaseAddr=%08x\n", val);
#endif
            break;
        case 0x38:
            voodoo->banshee_blt.commandExtra = val;
#if 0
            bansheeblt_log("commandExtra=%08x\n", val);
#endif
            break;
        case 0x3c:
            voodoo->banshee_blt.lineStipple = val;
            break;
        case 0x40:
            voodoo->banshee_blt.line_rep_cnt       = val & 0xff;
            voodoo->banshee_blt.line_bit_mask_size = (val >> 8) & 0x1f;
            voodoo->banshee_blt.line_pix_pos       = (val >> 16) & 0xff;
            voodoo->banshee_blt.line_bit_pos       = (val >> 24) & 0x1f;
            break;
        case 0x44:
            voodoo->banshee_blt.colorPattern[0] = val;
#if 0
            bansheeblt_log("colorPattern0=%08x\n", val);
#endif
            voodoo->banshee_blt.colorPattern24[0] = val & 0xffffff;
            voodoo->banshee_blt.colorPattern24[1] = (voodoo->banshee_blt.colorPattern24[1] & 0xffff00) | (val >> 24);
            voodoo->banshee_blt.colorPattern16[0] = val & 0xffff;
            voodoo->banshee_blt.colorPattern16[1] = (val >> 16) & 0xffff;
            voodoo->banshee_blt.colorPattern8[0]  = val & 0xff;
            voodoo->banshee_blt.colorPattern8[1]  = (val >> 8) & 0xff;
            voodoo->banshee_blt.colorPattern8[2]  = (val >> 16) & 0xff;
            voodoo->banshee_blt.colorPattern8[3]  = (val >> 24) & 0xff;
            break;
        case 0x48:
            voodoo->banshee_blt.colorPattern[1] = val;
#if 0
            bansheeblt_log("colorPattern1=%08x\n", val);
#endif
            voodoo->banshee_blt.colorPattern24[1] = (voodoo->banshee_blt.colorPattern24[1] & 0xff) | ((val & 0xffff) << 8);
            voodoo->banshee_blt.colorPattern24[2] = (voodoo->banshee_blt.colorPattern24[2] & 0xff0000) | (val >> 16);
            voodoo->banshee_blt.colorPattern16[2] = val & 0xffff;
            voodoo->banshee_blt.colorPattern16[3] = (val >> 16) & 0xffff;
            voodoo->banshee_blt.colorPattern8[4]  = val & 0xff;
            voodoo->banshee_blt.colorPattern8[5]  = (val >> 8) & 0xff;
            voodoo->banshee_blt.colorPattern8[6]  = (val >> 16) & 0xff;
            voodoo->banshee_blt.colorPattern8[7]  = (val >> 24) & 0xff;
            break;
        case 0x4c:
            voodoo->banshee_blt.clip[1].x_min = val & 0xfff;
            voodoo->banshee_blt.clip[1].y_min = (val >> 16) & 0xfff;
            break;
        case 0x50:
            voodoo->banshee_blt.clip[1].x_max = val & 0xfff;
            voodoo->banshee_blt.clip[1].y_max = (val >> 16) & 0xfff;
            break;
        case 0x54:
            voodoo->banshee_blt.srcFormat = val;
            if (voodoo->banshee_blt.srcBaseAddr_tiled)
                voodoo->banshee_blt.src_stride = (voodoo->banshee_blt.srcFormat & SRC_FORMAT_STRIDE_MASK) * 128 * 32;
            else
                voodoo->banshee_blt.src_stride = voodoo->banshee_blt.srcFormat & SRC_FORMAT_STRIDE_MASK;
            update_src_stride(voodoo);
#if 0
            bansheeblt_log("srcFormat=%08x\n", val);
#endif
            break;
        case 0x58:
            voodoo->banshee_blt.srcSize  = val;
            voodoo->banshee_blt.srcSizeX = voodoo->banshee_blt.srcSize & 0x1fff;
            voodoo->banshee_blt.srcSizeY = (voodoo->banshee_blt.srcSize >> 16) & 0x1fff;
            update_src_stride(voodoo);
#if 0
            bansheeblt_log("srcSize=%08x\n", val);
#endif
            break;
        case 0x5c:
            set_src_corner(voodoo, val);
            update_src_stride(voodoo);
#if 0
            bansheeblt_log("srcXY=%08x\n", val);
#endif
            break;
        case 0x60:
            voodoo->banshee_blt.colorBack = val;
            break;
        case 0x64:
            voodoo->banshee_blt.colorFore = val;
            break;
        case 0x68:
            voodoo->banshee_blt.dstSize  = val;
            voodoo->banshee_blt.dstSizeX = voodoo->banshee_blt.dstSize & 0x1fff;
            voodoo->banshee_blt.dstSizeY = (voodoo->banshee_blt.dstSize >> 16) & 0x1fff;
            update_src_stride(voodoo);
#if 0
            bansheeblt_log("dstSize=%08x\n", val);
#endif
            break;
        case 0x6c:
            set_dst_corner(voodoo, val);
#if 0
            bansheeblt_log("dstXY=%08x\n", val);
#endif
            break;
        case 0x70:
            /* what the command draws waits for the triangles queued before it as it is drawn */
            voodoo->banshee_blt.command = val;
            voodoo->launch_pending = 1;
            switch (voodoo->banshee_blt.command & COMMAND_CMD_MASK) {
                case COMMAND_CMD_POLYFILL:
                    banshee_do_2d_launch(voodoo);
                    if (val & COMMAND_INITIATE) {
                        voodoo->banshee_blt.dstXY = voodoo->banshee_blt.srcXY;
                        voodoo->banshee_blt.dstX  = voodoo->banshee_blt.srcX;
                        voodoo->banshee_blt.dstY  = voodoo->banshee_blt.srcY;
                    }
                    banshee_polyfill_start(voodoo);
                    break;

                case COMMAND_CMD_HOST_TO_SCREEN_BLT:
                case COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT:
                    break;

                default:
                    if (val & COMMAND_INITIATE) {
                        banshee_do_2d_blit(voodoo);
#if 0
                        fatal("Initiate command!\n");
#endif
                    }
                    break;
            }
            break;

        case 0x80:
        case 0x84:
        case 0x88:
        case 0x8c:
        case 0x90:
        case 0x94:
        case 0x98:
        case 0x9c:
        case 0xa0:
        case 0xa4:
        case 0xa8:
        case 0xac:
        case 0xb0:
        case 0xb4:
        case 0xb8:
        case 0xbc:
        case 0xc0:
        case 0xc4:
        case 0xc8:
        case 0xcc:
        case 0xd0:
        case 0xd4:
        case 0xd8:
        case 0xdc:
        case 0xe0:
        case 0xe4:
        case 0xe8:
        case 0xec:
        case 0xf0:
        case 0xf4:
        case 0xf8:
        case 0xfc:
#if 0
            bansheeblt_log("launch %08x  %08x %08x %08x\n", voodoo->banshee_blt.command,  voodoo->banshee_blt.commandExtra, voodoo->banshee_blt.srcColorkeyMin, voodoo->banshee_blt.srcColorkeyMax);
#endif
            if (voodoo->launch_pending) {
                banshee_do_2d_launch(voodoo);
            }
            switch (voodoo->banshee_blt.command & COMMAND_CMD_MASK) {
                case COMMAND_CMD_SCREEN_TO_SCREEN_BLT:
                    set_src_corner(voodoo, val);
                    banshee_do_screen_to_screen_blt(voodoo);
                    break;

                case COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT:
                    set_src_corner(voodoo, val);
                    banshee_do_screen_to_screen_stretch_blt(voodoo);
                    break;

                case COMMAND_CMD_HOST_TO_SCREEN_BLT:
                case COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT:
                    banshee_host_data(voodoo, val);
                    break;

                case COMMAND_CMD_RECTFILL:
                    set_dst_corner(voodoo, val);
                    banshee_do_rectfill(voodoo);
                    break;

                case COMMAND_CMD_LINE:
                    set_dst_corner(voodoo, val);
                    banshee_do_line(voodoo, 1);
                    break;

                case COMMAND_CMD_POLYLINE:
                    set_dst_corner(voodoo, val);
                    banshee_do_line(voodoo, 0);
                    break;

                case COMMAND_CMD_POLYFILL:
                    banshee_polyfill_continue(voodoo, val);
                    break;

                default:
                    bansheeblt_log("launch area write, command=%08x\n", voodoo->banshee_blt.command);
            }
            break;

        case 0x100:
        case 0x104:
        case 0x108:
        case 0x10c:
        case 0x110:
        case 0x114:
        case 0x118:
        case 0x11c:
        case 0x120:
        case 0x124:
        case 0x128:
        case 0x12c:
        case 0x130:
        case 0x134:
        case 0x138:
        case 0x13c:
        case 0x140:
        case 0x144:
        case 0x148:
        case 0x14c:
        case 0x150:
        case 0x154:
        case 0x158:
        case 0x15c:
        case 0x160:
        case 0x164:
        case 0x168:
        case 0x16c:
        case 0x170:
        case 0x174:
        case 0x178:
        case 0x17c:
        case 0x180:
        case 0x184:
        case 0x188:
        case 0x18c:
        case 0x190:
        case 0x194:
        case 0x198:
        case 0x19c:
        case 0x1a0:
        case 0x1a4:
        case 0x1a8:
        case 0x1ac:
        case 0x1b0:
        case 0x1b4:
        case 0x1b8:
        case 0x1bc:
        case 0x1c0:
        case 0x1c4:
        case 0x1c8:
        case 0x1cc:
        case 0x1d0:
        case 0x1d4:
        case 0x1d8:
        case 0x1dc:
        case 0x1e0:
        case 0x1e4:
        case 0x1e8:
        case 0x1ec:
        case 0x1f0:
        case 0x1f4:
        case 0x1f8:
        case 0x1fc:
            voodoo->banshee_blt.colorPattern[(addr >> 2) & 63] = val;
            if ((addr & 0x1fc) < 0x1c0) {
                int       base_addr = (addr & 0xfc) / 0xc;
                uintptr_t src_p     = (uintptr_t) &voodoo->banshee_blt.colorPattern[base_addr * 3];
                int       col24     = base_addr * 4;

                voodoo->banshee_blt.colorPattern24[col24]     = *(uint32_t *) src_p & 0xffffff;
                voodoo->banshee_blt.colorPattern24[col24 + 1] = *(uint32_t *) (src_p + 3) & 0xffffff;
                voodoo->banshee_blt.colorPattern24[col24 + 2] = *(uint32_t *) (src_p + 6) & 0xffffff;
                voodoo->banshee_blt.colorPattern24[col24 + 3] = *(uint32_t *) (src_p + 9) & 0xffffff;
            }
            if ((addr & 0x1fc) < 0x180) {
                voodoo->banshee_blt.colorPattern16[(addr >> 1) & 62]       = val & 0xffff;
                voodoo->banshee_blt.colorPattern16[((addr >> 1) & 62) + 1] = (val >> 16) & 0xffff;
            }
            if ((addr & 0x1fc) < 0x140) {
                voodoo->banshee_blt.colorPattern8[addr & 60]       = val & 0xff;
                voodoo->banshee_blt.colorPattern8[(addr & 60) + 1] = (val >> 8) & 0xff;
                voodoo->banshee_blt.colorPattern8[(addr & 60) + 2] = (val >> 16) & 0xff;
                voodoo->banshee_blt.colorPattern8[(addr & 60) + 3] = (val >> 24) & 0xff;
            }
#if 0
            bansheeblt_log("colorPattern%02x=%08x\n", (addr >> 2) & 63, val);
#endif
            break;

        default:
            bansheeblt_log("Unknown 2D reg write %03x %08x\n", addr & 0x1fc, val);
    }
}
