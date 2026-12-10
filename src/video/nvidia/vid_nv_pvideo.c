/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV10 and NV15 video overlay (PVIDEO).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

int
nv10_pvideo_pending(const nv_t *d)
{
    return (d->pvideo.intr & d->pvideo.intr_enable) != 0;
}

/* Whether a buffer waits for the next vblank. */
int
nv10_pvideo_queued(const nv_t *d)
{
    return d->pvideo.pending != 0;
}

uint32_t
nv10_pvideo_read(nv_t *d, uint32_t addr, int completes)
{
    const nv10_pvideo_t *video  = &d->pvideo;
    const unsigned       offset = addr - NV10_PVIDEO_BASE;
    if (offset < PVIDEO_REG_COUNT * 8)
        return video->buffer[(offset >> 2) & 1][offset >> 3];
    switch (addr) {
        case NV10_PVIDEO_INTR:
            return video->intr;
        case NV10_PVIDEO_INTR_ENABLE:
            return video->intr_enable;
        case NV10_PVIDEO_BUFFER:
            return video->pending | (video->display ? 1u << (video->slot * 4) : 0);
        case NV10_PVIDEO_STOP:
            return video->stop;
        case NV10_PVIDEO_COLOR_KEY:
            return video->key;
        default:
            return nv_kept_read(d, addr);
    }
}

void
nv10_pvideo_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv10_pvideo_t *video  = &d->pvideo;
    const unsigned offset = addr - NV10_PVIDEO_BASE;
    if (offset < PVIDEO_REG_COUNT * 8) {
        video->buffer[(offset >> 2) & 1][offset >> 3] = value;
    } else {
        switch (addr) {
            case NV10_PVIDEO_INTR:
                video->intr &= ~value;
                nv_pmc_update_irq(d);
                return;
            case NV10_PVIDEO_INTR_ENABLE:
                video->intr_enable = value & NV10_PVIDEO_BUFFER_MASK;
                nv_pmc_update_irq(d);
                return;
            case NV10_PVIDEO_BUFFER:
                video->pending = value & NV10_PVIDEO_BUFFER_MASK & ~video->scanning;
                if ((value & NV10_PVIDEO_BUFFER_MASK) == NV10_PVIDEO_BUFFER_MASK && video->display)
                    video->pending &= ~(1u << (video->slot * 4));
                if (!(value & NV10_PVIDEO_BUFFER_MASK))
                    video->display = 0;
                break;
            case NV10_PVIDEO_STOP:
                video->stop = value & 0x11;
                if (video->stop) {
                    // Bit 0 or bit 4 (3.68 writes 10h where 29.57 writes 1, both 11h for the other kind of stop): the
                    // buffers BUFFER shows, in use or queued, end at the next vblank with their interrupts, which the
                    // RMs wait on before they give the overlay back (videoStopOverlay_NV10, videoServiceEvent_NV10).
                    video->stopping = video->scanning | nv10_pvideo_read(d, NV10_PVIDEO_BUFFER, 0);
                    video->pending  = 0;
                    video->scanning = 0;
                    if (!video->stopping)
                        video->display = 0;
                } else if (!video->pending && !video->scanning)
                    video->display = 0;
                break;
            case NV10_PVIDEO_COLOR_KEY:
                video->key = value & 0xffffff;
                break;
            default:
                nv_kept_write(d, addr, value);
                return;
        }
    }
    video->dirty = 1;
}

void
nv10_pvideo_reset(nv_t *d)
{
    nv10_pvideo_t *video = &d->pvideo;
    memset(video, 0, sizeof(*video));
    for (unsigned i = 0; i < 2; i++) {
        video->buffer[i][PVIDEO_LIMIT]       = d->svga.vram_mask;
        video->buffer[i][PVIDEO_LUMINANCE]   = 0x1000;
        video->buffer[i][PVIDEO_CHROMINANCE] = 0x1000;
    }
    video->dirty = 1;
}

/* A color key, which drivers give as a raw pixel of the screen, as scanout shows it. */
uint32_t
nv_pvideo_key(nv_t *d, uint32_t key)
{
    svga_t *svga = &d->svga;
    if (svga->bpp == 8)
        key = svga->pallook[key & 0xff];
    else if (svga->bpp == 15 || svga->bpp == 16)
        key = svga->conv_16to32(svga, key & 0xffff, svga->bpp);
    else
        key = svga_lookup_lut_ram(svga, key);
    return key & 0xffffff;
}

/* The composite of the active buffer, shown in the svga overlay window `window`: YUYV or UYVY texels at its steps
   from its source point, through its video controls, BT.601 or BT.709 matrix and color key. */
static void
nv10_pvideo_describe(nv_t *d, const hwcursor_t *window, gfx3d_overlay_t *overlay)
{
    const uint32_t *buffer = d->pvideo.active;
    const unsigned  width  = buffer[PVIDEO_SIZE_IN] & 0xffff;
    const unsigned  height = buffer[PVIDEO_SIZE_IN] >> 16;
    const unsigned  pitch  = buffer[PVIDEO_FORMAT] & 0xfffc;
    const uint32_t  format = buffer[PVIDEO_FORMAT];
    // The source point, X 15:0 and Y 31:16 in 12.4 with Y signed, takes the increments' 20 fractional bits; a Y
    // before the first row (71.89 starts a 2x scale a quarter line up) holds it.
    const uint64_t start_x = (uint64_t) (buffer[PVIDEO_POINT_IN] & 0xffff) << 16;
    const int32_t  start_y = (int32_t) (int16_t) (buffer[PVIDEO_POINT_IN] >> 16) * 65536;
    const int      bt709   = (format & NV10_PVIDEO_FORMAT_BT709) != 0;
    // The window's rows end where scanout stops composing them.
    *overlay = (gfx3d_overlay_t) {
        .x      = window->x,
        .y      = window->y,
        .width  = window->cur_xsize,
        .height = UINT16_MAX,
        .source = {
                   .buffer = { .offset = buffer[PVIDEO_BASE] + buffer[PVIDEO_OFFSET], .pitch = pitch },
                   .format = (format & NV10_PVIDEO_FORMAT_YUYV) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY,
                   },
        .src_x    = (int) (start_x >> 20),
        .src_y    = 0,
        .step_x   = { (uint32_t) (start_x & 0xfffff), buffer[PVIDEO_DS_DX], 1u << 20, (int32_t) MIN(width - 1, pitch / 2 - 1), 1 },
        .step_y   = { (uint32_t) start_y, buffer[PVIDEO_DT_DY], 1u << 20, (int32_t) height - 1, 1 },
        .controls = {
                   .enable     = 1,
                   .contrast   = (int32_t) (buffer[PVIDEO_LUMINANCE] & 0xffff),
                   .brightness = (int16_t) (buffer[PVIDEO_LUMINANCE] >> 16),
                   .cosine     = (int16_t) buffer[PVIDEO_CHROMINANCE],
                   .sine       = (int16_t) (buffer[PVIDEO_CHROMINANCE] >> 16),
                   },
        .yuv = { { { 298, 0, bt709 ? 459 : 409 }, { 298, bt709 ? -55 : -100, bt709 ? -136 : -208 }, { 298, bt709 ? 541 : 516, 0 } }, { 128, 128, 128 }, 8 },
    };
    if (format & NV10_PVIDEO_FORMAT_KEY)
        overlay->key = (gfx3d_color_key_t) { .mode = GFX3D_KEY_EQUAL, .mask = 0xffffff, .key = nv_pvideo_key(d, d->pvideo.active_key) };
    d->pvideo.limit    = MIN(buffer[PVIDEO_LIMIT], d->svga.vram_mask);
    d->pvideo.drawable = !(format & NV10_PVIDEO_FORMAT_PLANAR) && width >= 2 && height && pitch >= 4;
}

void
nv10_pvideo_latch(nv_t *d)
{
    nv10_pvideo_t *video = &d->pvideo;
    svga_t        *svga  = &d->svga;
    if (video->stopping) {
        video->intr |= video->stopping;
        video->stopping = 0;
        video->display  = 0;
        video->dirty    = 1;
        nv_pmc_update_irq(d);
    }
    if (video->scanning) {
        video->intr |= video->scanning;
        video->scanning = 0;
        nv_pmc_update_irq(d);
    }
    if (video->pending && nv_pmc_enabled(d, NV10_PVIDEO_ENABLE) && !video->stop) {
        video->scanning = (video->pending & 1) ? 1 : 0x10;
        video->pending &= ~video->scanning;
        video->slot    = video->scanning == 0x10;
        video->display = 1;
        video->dirty   = 1;
    }
    video->composite.key.key = nv_pvideo_key(d, video->active_key); // the palette may have changed
    if (!video->dirty)
        return;
    const uint32_t *buffer = video->buffer[video->slot];
    const uint32_t  size   = buffer[PVIDEO_SIZE_OUT];
    if (svga->overlay.ena || video->display)
        svga->fullchange = svga->monitor->mon_changeframecount;
    memcpy(video->active, buffer, sizeof(video->active));
    video->active_key       = video->key;
    svga->overlay.x         = buffer[PVIDEO_POINT_OUT] & 0xffff;
    svga->overlay.y         = buffer[PVIDEO_POINT_OUT] >> 16;
    svga->overlay.cur_xsize = size & 0xffff;
    svga->overlay.cur_ysize = size >> 16;
    svga->overlay.ena       = video->display && nv_pmc_enabled(d, NV10_PVIDEO_ENABLE) && (size & 0xffff) && (size >> 16);
    nv10_pvideo_describe(d, &svga->overlay, &video->composite);
    video->dirty = 0;
}

/* The bytes of VRAM the active buffer's composition reads: its rows from its first texel, up to its limit. Returns 0
   for none. */
int
nv10_pvideo_source(const nv_t *d, uint32_t *start, uint32_t *size)
{
    const gfx3d_overlay_t *overlay = &d->pvideo.composite;
    const uint32_t         first   = overlay->source.buffer.offset;
    const uint64_t         rows    = (uint64_t) (overlay->step_y.limit + 1) * overlay->source.buffer.pitch;
    if (!d->pvideo.drawable || first > d->pvideo.limit)
        return 0;
    *start = first;
    *size  = (uint32_t) MIN(rows, (uint64_t) d->pvideo.limit - first + 1);
    return 1;
}

void
nv10_pvideo_draw(svga_t *svga, int displine)
{
    const nv_t            *d       = svga->priv;
    const hwcursor_t      *window  = &svga->overlay_latch;
    const gfx3d_overlay_t *overlay = &d->pvideo.composite;
    bitmap_t              *target  = svga->monitor->target_buffer;
    const int              y       = displine - svga->y_add;
    if (!d->pvideo.drawable || y < window->y || displine < 0 || displine >= target->h)
        return;
    // A window latched apart from the active buffer's composes where it lies.
    gfx3d_overlay_t shown = *overlay;
    shown.x               = window->x;
    shown.y               = window->y;
    shown.width           = window->cur_xsize;
    shown.x_shift         = nv_pixel_shift(d);
    const int origin      = nv_scanout_origin(svga);
    nv_gfx3d_compose_overlay(d, &shown, d->pvideo.limit, y, target->line[displine] + origin,
                             -(origin >> shown.x_shift), MIN(svga->hdisp, target->w - origin) >> shown.x_shift);
}

const nv_overlay_t nv10_pvideo = { nv10_pvideo_reset, nv10_pvideo_latch, NULL };

const nv_register_block_t nv10_pvideo_registers = { 0x008000, 0x008fff, nv10_pvideo_read, nv10_pvideo_write };
