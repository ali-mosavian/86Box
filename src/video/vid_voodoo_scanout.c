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

void
voodoo_scanout_line(const voodoo_t *voodoo, int line, int width, uint32_t *p)
{
    gfx3d_memory_t mem;
    gfx3d_frame_t  frame;

    video_memory(voodoo, &mem);
    memset(&frame, 0, sizeof(frame));
    frame.width                = (unsigned int) width;
    frame.height               = (unsigned int) line + 1;
    frame.source.format        = GFX3D_FMT_RGB565;
    frame.source.buffer.offset = voodoo->front_offset & voodoo->fb_mask;
    frame.source.buffer.pitch  = (uint32_t) voodoo->row_width;
    frame.source.wrap          = 1;
    frame.widen                = GFX3D_WIDEN_ZERO;
    frame.palette              = voodoo->clut_ramp;
    gfx3d_compose_frame(&mem, &frame, line, p, 0, width);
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
