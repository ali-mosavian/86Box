/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon: an extended mode's display line,
 *          drawn by gfx3d's frame layer in place of the svga core's
 *          renderer for the depth. The walk stays as the core's renderer
 *          has it, so the core's scan state moves as it would: one
 *          remap_func call at line start, the same changed-page test, as
 *          many pixels, and the same memaddr step.
 *
 *          A line the hardware cursor or an overlay is drawn over is
 *          drawn this frame and the next, as the core keeps it: the core
 *          marks the pages at its scan address, which is not where a
 *          Radeon line reads, so the line marks the pages it reads. A
 *          line left as last frame's would take a translucent cursor
 *          pixel again each frame, and keep it once the cursor left.
 *
 *          Ported from the Rage 128's frame line (skiretic).
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati.h"

uint32_t
ati_frame_bits(gfx3d_format_t format)
{
    return (format == GFX3D_FMT_I4) ? 4 : (8 * gfx3d_bytes_per_pixel(format));
}

/* The core's renderers take a group of pixels at a time up to the group
   that holds pixel n: one pixel at 32 bpp, 4 at 24 bpp and 8 below that,
   or a dword where remap_required has them fetch each through remap_func
   (a tiled frame): 4 pixels at 8 bpp, 2 at 15 and 16 bpp. A 4 bpp line
   walks a dword, 8 pixels, at a time either way. */
uint32_t
ati_frame_walk(gfx3d_format_t format, uint32_t n, int remap)
{
    uint32_t group;

    switch (format) {
        case GFX3D_FMT_I4:
            group = 8;
            break;
        case GFX3D_FMT_CI8:
            group = remap ? 4 : 8;
            break;
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_RGB565:
        case GFX3D_FMT_ARGB4444:
        case GFX3D_FMT_AI88:
            group = remap ? 2 : 8;
            break;
        case GFX3D_FMT_RGB888:
            group = 4;
            break;
        default:
            group = 1;
            break;
    }
    return (n / group + 1) * group;
}

/* The pages a line reads, as the core's renderers take them: the page of
   its first byte and the next, and any further page it reaches. */
static uint32_t
ati_frame_last_page(uint32_t first, uint32_t len)
{
    return MAX((first + MAX(len, 1) - 1) >> 12, (first >> 12) + 1);
}

/* A line is drawn when a page it reads changed. */
static int
ati_frame_changed(const svga_t *svga, uint32_t first, uint32_t len)
{
    const uint32_t pages = (svga->vram_display_mask >> 12) + 1;

    if (svga->fullchange)
        return 1;
    for (uint32_t page = first >> 12; page <= ati_frame_last_page(first, len); page++) {
        if (svga->changedvram[page % pages])
            return 1;
    }
    return 0;
}

/* Something is drawn over the line: its pages are marked as svga_poll
   marks those at its scan address, for this frame and the next. */
static void
ati_frame_drawn_over(svga_t *svga, uint32_t first, uint32_t len)
{
    const uint32_t pages = (svga->vram_display_mask >> 12) + 1;

    if (!svga->hwcursor_on && !svga->dac_hwcursor_on && !svga->overlay_on)
        return;
    for (uint32_t page = first >> 12; page <= ati_frame_last_page(first, len); page++)
        svga->changedvram[page % pages] = svga->interlace ? 3 : 2;
}

uint32_t *
ati_frame_target(svga_t *svga, uint32_t first, uint32_t len)
{
    const int y = svga->displine + svga->y_add;

    if ((y < 0) || (svga->monitor->target_buffer == NULL) || (svga->monitor->target_buffer->line[y] == NULL))
        return NULL;
    ati_frame_drawn_over(svga, first, len);
    if (!ati_frame_changed(svga, first, len))
        return NULL;
    if (svga->firstline_draw == 2000)
        svga->firstline_draw = svga->displine;
    svga->lastline_draw = svga->displine;
    return &svga->monitor->target_buffer->line[y][svga->x_add];
}

void
ati_frame_linear(const svga_t *svga, gfx3d_format_t format, uint32_t addr, uint32_t count, int shift, int lsb_first,
                 const uint32_t *palette, uint32_t *line)
{
    const gfx3d_memory_t vram = { svga->vram, svga->vram_display_mask + 1u };
    gfx3d_frame_t        f;

    memset(&f, 0, sizeof(f));
    f.width                = count;
    f.height               = 1;
    f.source.format        = format;
    f.source.wrap          = 1;
    f.source.lsb_first     = lsb_first;
    f.source.buffer.offset = addr & svga->vram_display_mask;
    f.widen                = GFX3D_WIDEN_ZERO;
    f.palette              = palette;
    f.x_shift              = (unsigned int) shift;
    gfx3d_compose_frame(&vram, &f, 0, line, 0, (int) count);
}
