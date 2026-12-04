/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: what scan-out shows, through the
 *          triangle pipeline's scanout composite. The chip's part is
 *          which pixels and which CLUT; gfx3d converts the pixels.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/machine.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h> /* before the renderer's shorthands, which name its fields */
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_scanout.h>

const gfx3d_yuv_matrix_t voodoo_yuv = {
    .coef   = { { 256, 0, 359 }, { 256, -88, -183 }, { 256, 453, 0 } },
    .offset = { -359 * 128,      (88 + 183) * 128,   -453 * 128      },
    .shift  = 8
};

void
voodoo_scanout_clut(voodoo_t *voodoo)
{
    for (int c = 0; c < 256; c++) {
        const rgbvoodoo_t *lo = &voodoo->clutData[c >> 3];
        const rgbvoodoo_t *hi = &voodoo->clutData[(c >> 3) + 1];
        const int          w  = c & 7;
        rgbvoodoo_t       *to = &voodoo->clutData256[c];

        to->r                = (uint8_t) ((lo->r * (8 - w) + hi->r * w) >> 3);
        to->g                = (uint8_t) ((lo->g * (8 - w) + hi->g * w) >> 3);
        to->b                = (uint8_t) ((lo->b * (8 - w) + hi->b * w) >> 3);
        voodoo->clut_ramp[c] = ((uint32_t) to->r << 16) | ((uint32_t) to->g << 8) | to->b;
    }
}

/* The board's video memory, as scan-out reads it. */
static void
video_memory(const voodoo_t *voodoo, gfx3d_memory_t *mem)
{
    memset(mem, 0, sizeof(gfx3d_memory_t));
    mem->base = voodoo->fb_mem;
    mem->size = voodoo->fb_mask + 1;
}

/* Composes row of a frame's source, the frame width pixels from screen column 0, over line's columns left to
   right - 1. */
static void
frame_row(const voodoo_t *voodoo, gfx3d_frame_t *frame, int row, int width, uint32_t *line, int left, int right)
{
    gfx3d_memory_t mem;

    video_memory(voodoo, &mem);
    frame->width  = (unsigned int) width;
    frame->height = (unsigned int) row + 1;
    gfx3d_compose_frame(&mem, frame, row, line, left, right);
}

/* Row line of the board's front buffer, width pixels of RGB565 widened by zero low bits and through palette, into p. */
static void
front_row(const voodoo_t *voodoo, int line, int width, const uint32_t *palette, uint32_t *p)
{
    gfx3d_frame_t frame;

    memset(&frame, 0, sizeof(frame));
    frame.source.format        = GFX3D_FMT_RGB565;
    frame.source.buffer.offset = voodoo->front_offset & voodoo->fb_mask;
    frame.source.buffer.pitch  = (uint32_t) voodoo->row_width;
    frame.source.wrap          = 1;
    frame.widen                = GFX3D_WIDEN_ZERO;
    frame.palette              = palette;
    frame_row(voodoo, &frame, line, width, p, 0, width);
}

void
voodoo_scanout_line(const voodoo_t *voodoo, int line, int width, uint32_t *p)
{
    front_row(voodoo, line, width, voodoo->clut_ramp, p);
}

void
voodoo_scanout_texels(const voodoo_t *voodoo, int line, int width, uint32_t *out)
{
    front_row(voodoo, line, width, NULL, out);
}

void
voodoo_scanout_filtered(const voodoo_t *voodoo, const uint8_t *rgb, int width, uint32_t *p)
{
    gfx3d_memory_t own;
    gfx3d_frame_t  frame;

    memset(&own, 0, sizeof(own));
    own.base = (uint8_t *) rgb;
    own.size = (uint32_t) width * 3;
    memset(&frame, 0, sizeof(frame));
    frame.source.format        = GFX3D_FMT_RGB888;
    frame.source.buffer.memory = &own;
    frame.source.buffer.pitch  = own.size;
    frame.palette              = voodoo->clut_ramp;
    frame_row(voodoo, &frame, 0, width, p, 0, width);
}

void
voodoo_scanout_cursor(const voodoo_t *voodoo, const voodoo_cursor_row_t *row, uint32_t *line, int left, int right)
{
    gfx3d_memory_t mem;
    gfx3d_cursor_t cursor;

    video_memory(voodoo, &mem);
    memset(&cursor, 0, sizeof(cursor));
    cursor.kind          = row->x11 ? GFX3D_CURSOR_MASK_SELECT : GFX3D_CURSOR_AND_XOR;
    cursor.x             = row->x;
    cursor.width         = 64;
    cursor.height        = 1;
    cursor.buffer.offset = row->addr;
    cursor.buffer.pitch  = 16;
    cursor.colors[0]     = row->colors[0];
    cursor.colors[1]     = row->colors[1];
    gfx3d_compose_cursor(&mem, &cursor, 0, line, left, right);
}

int
voodoo_scanout_overlay_shows(const voodoo_overlay_t *overlay)
{
    return (overlay->format == 1) || (overlay->format == 7) || (overlay->format == 5) || (overlay->format == 6);
}

/* A buffer of the Banshee's: rows a pitch apart, or tiles of 128 bytes by 32 rows in bands a pitch apart. */
static void
banshee_buffer(gfx3d_buffer_t *b, uint32_t addr, uint32_t pitch, int tiled)
{
    memset(b, 0, sizeof(gfx3d_buffer_t));
    b->offset = addr;
    b->pitch  = pitch;
    if (tiled) {
        b->layout           = GFX3D_LAYOUT_TILES;
        b->log2_tile_width  = 7;
        b->log2_tile_height = 5;
    }
}

/* The desktop as a surface of gfx3d's, wrapping at the end of video memory. */
static void
desktop_surface(const voodoo_desktop_t *desktop, gfx3d_surface_t *s)
{
    static const gfx3d_format_t formats[4] = { GFX3D_FMT_CI8, GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_XRGB8888 };

    s->format = formats[desktop->format & 3];
    s->wrap   = 1;
    banshee_buffer(&s->buffer, desktop->addr, desktop->pitch, desktop->tiled);
}

void
voodoo_scanout_desktop(const voodoo_t *voodoo, const voodoo_desktop_t *desktop, int width, uint32_t *line, int left, int right)
{
    gfx3d_frame_t frame;

    memset(&frame, 0, sizeof(frame));
    desktop_surface(desktop, &frame.source);
    frame.widen   = desktop->clut ? GFX3D_WIDEN_ZERO : GFX3D_WIDEN_SCALE;
    frame.palette = desktop->clut;
    frame_row(voodoo, &frame, desktop->row, width, line, left, right);
}

/* The overlay's chroma key as gfx3d's keys: a range on the desktop's pixel at the screen's, as its format holds it. */
static void
overlay_key(const voodoo_overlay_t *ov, gfx3d_overlay_keys_t *k)
{
    if (!ov->key)
        return;
    k->enable = 1;
    desktop_surface(&ov->desktop, &k->frame);
    k->frame_dy        = ov->desktop.row;
    k->graphics.mode   = GFX3D_KEY_RANGE;
    k->graphics.format = k->frame.format;
    k->graphics.low    = ov->key_min & 0xffffff;
    k->graphics.high   = ov->key_max & 0xffffff;
    k->mix             = ov->key_invert ? 0x3 : 0xc; /* shown where the desktop's pixel matches, or where it does not */
}

/* The overlay row as gfx3d's overlay, one row high at screen row 0, its source row and columns by its steps. */
static void
overlay_of(const voodoo_overlay_t *ov, gfx3d_overlay_t *o)
{
    const gfx3d_step_t x = { 0, ov->dudx, 1u << 20, INT32_MAX, 0 };
    const gfx3d_step_t y = { ov->src_y, 0, 1u << 20, INT32_MAX, 0 };

    memset(o, 0, sizeof(gfx3d_overlay_t));
    o->source.format = (ov->format == 5) ? GFX3D_FMT_YUYV : ((ov->format == 6) ? GFX3D_FMT_UYVY : GFX3D_FMT_RGB565);
    o->source.wrap   = 1;
    banshee_buffer(&o->source.buffer, ov->addr, ov->pitch, ov->tiled);
    o->x          = ov->x;
    o->width      = (unsigned int) ov->width;
    o->height     = 1;
    o->step_x     = x;
    o->step_y     = y;
    o->filter_x   = ov->filter_x;
    o->filter_y   = ov->filter_y;
    o->yuv        = voodoo_yuv;
    o->widen      = GFX3D_WIDEN_ZERO;
    o->palette    = ov->clut;
    overlay_key(ov, &o->keys);
}

void
voodoo_scanout_overlay(const voodoo_t *voodoo, const voodoo_overlay_t *overlay, uint32_t *line, int left, int right)
{
    gfx3d_memory_t  mem;
    gfx3d_overlay_t o;

    if (!voodoo_scanout_overlay_shows(overlay))
        return;
    video_memory(voodoo, &mem);
    overlay_of(overlay, &o);
    gfx3d_compose_overlay(&mem, &o, 0, line, left, right);
}

void
voodoo_scanout_overlay_texels(const voodoo_t *voodoo, const voodoo_overlay_t *overlay, int rows_on, uint32_t *out, int count)
{
    gfx3d_memory_t  mem;
    gfx3d_overlay_t o;

    if (!voodoo_scanout_overlay_shows(overlay))
        return;
    video_memory(voodoo, &mem);
    overlay_of(overlay, &o);
    o.x            = 0;
    o.width        = (unsigned int) count;
    o.step_x.step  = 1u << 20;
    o.step_y.phase = (overlay->src_y & ~0xfffffu) + ((uint32_t) rows_on << 20);
    o.filter_x     = 0;
    o.filter_y     = 0;
    o.keys.enable  = 0;
    gfx3d_compose_overlay(&mem, &o, 0, out, 0, count);
}

void
voodoo_scanout_overlay_pixels(const voodoo_t *voodoo, const voodoo_overlay_t *overlay, const uint32_t *pixels, uint32_t *line, int left,
                              int right)
{
    /* the pixels as an overlay of their own, ARGB8888 in host memory, one a screen pixel; its key on video memory */
    gfx3d_memory_t  mem;
    gfx3d_memory_t  own;
    gfx3d_overlay_t o;

    video_memory(voodoo, &mem);
    memset(&own, 0, sizeof(own));
    own.base = (uint8_t *) pixels;
    own.size = (uint32_t) overlay->width * 4;
    memset(&o, 0, sizeof(o));
    o.source.format        = GFX3D_FMT_ARGB8888;
    o.source.buffer.memory = &own;
    o.source.buffer.pitch  = own.size;
    o.x                    = overlay->x;
    o.width                = (unsigned int) overlay->width;
    o.height               = 1;
    o.step_x.step          = 1;
    o.step_x.denominator   = 1;
    o.step_x.limit         = INT32_MAX;
    o.step_y.denominator   = 1;
    o.step_y.limit         = INT32_MAX;
    overlay_key(overlay, &o.keys);
    gfx3d_compose_overlay(&mem, &o, 0, line, left, right);
}
