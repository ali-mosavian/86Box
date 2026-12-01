/*
 * 86Box NVIDIA NV10 and NV15 video overlay (PVIDEO).
 * SPDX-License-Identifier: GPL-2.0-or-later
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
    const nv10_pvideo_t *video = &d->pvideo;
    const unsigned offset = addr - NV10_PVIDEO_BASE;
    if (offset < PVIDEO_REG_COUNT * 8)
        return video->buffer[(offset >> 2) & 1][offset >> 3];
    switch (addr) {
        case NV10_PVIDEO_INTR: return video->intr;
        case NV10_PVIDEO_INTR_ENABLE: return video->intr_enable;
        case NV10_PVIDEO_BUFFER: return video->pending | (video->display ? 1u << (video->slot * 4) : 0);
        case NV10_PVIDEO_STOP: return video->stop;
        case NV10_PVIDEO_COLOR_KEY: return video->key;
        default: return 0;
    }
}

void
nv10_pvideo_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv10_pvideo_t *video = &d->pvideo;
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
                if (video->stop & 1) {
                    video->pending = 0;
                    video->scanning = 0;
                    video->display = 0;
                } else if (video->stop & 0x10)
                    video->pending = 0;
                else if (!video->pending && !video->scanning)
                    video->display = 0;
                break;
            case NV10_PVIDEO_COLOR_KEY:
                video->key = value & 0xffffff;
                break;
            default:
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
        video->buffer[i][PVIDEO_LIMIT] = d->svga.vram_mask;
        video->buffer[i][PVIDEO_LUMINANCE] = 0x1000;
        video->buffer[i][PVIDEO_CHROMINANCE] = 0x1000;
    }
    video->dirty = 1;
}

void
nv10_pvideo_latch(nv_t *d)
{
    nv10_pvideo_t *video = &d->pvideo;
    svga_t *svga = &d->svga;
    if (video->scanning) {
        video->intr |= video->scanning;
        video->scanning = 0;
        nv_pmc_update_irq(d);
    }
    if ((video->stop & 0x10) && video->display) {
        video->display = 0;
        video->dirty = 1;
    }
    if (video->pending && nv_pmc_enabled(d, NV10_PVIDEO_ENABLE) && !(video->stop & 1)) {
        video->scanning = (video->pending & 1) ? 1 : 0x10;
        video->pending &= ~video->scanning;
        video->slot = video->scanning == 0x10;
        video->display = 1;
        video->dirty = 1;
    }
    if (!video->dirty)
        return;
    const uint32_t *buffer = video->buffer[video->slot];
    const uint32_t size = buffer[PVIDEO_SIZE_OUT];
    if (svga->overlay.ena || video->display)
        svga->fullchange = svga->monitor->mon_changeframecount;
    memcpy(video->active, buffer, sizeof(video->active));
    video->active_key = video->key;
    svga->overlay.x = buffer[PVIDEO_POINT_OUT] & 0xffff;
    svga->overlay.y = buffer[PVIDEO_POINT_OUT] >> 16;
    svga->overlay.cur_xsize = size & 0xffff;
    svga->overlay.cur_ysize = size >> 16;
    svga->overlay.ena = video->display && nv_pmc_enabled(d, NV10_PVIDEO_ENABLE) &&
                        (size & 0xffff) && (size >> 16);
    video->dirty = 0;
}

static uint32_t
nv10_pvideo_rgb(const uint32_t *buffer, const uint8_t *pair, unsigned x)
{
    const unsigned yuyv = !!(buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_YUYV);
    const uint32_t lum = buffer[PVIDEO_LUMINANCE];
    const uint32_t chroma = buffer[PVIDEO_CHROMINANCE];
    const int cb = pair[yuyv] - 128;
    const int cr = pair[2 + yuyv] - 128;
    const int cosine = (int16_t) chroma;
    const int sine = (int16_t) (chroma >> 16);
    const int u = (cb * cosine - cr * sine) / 4096;
    const int v = (cr * cosine + cb * sine) / 4096;
    const int luma = (pair[(x & 1) * 2 + !yuyv] - 16) * (int) (lum & 0xffff) / 4096;
    const int y = 298 * (luma + (int16_t) (lum >> 16));
    const int bt709 = buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_BT709;
    const int r = (y + (bt709 ? 459 : 409) * v + 128) >> 8;
    const int g = (y - (bt709 ? 55 : 100) * u - (bt709 ? 136 : 208) * v + 128) >> 8;
    const int b = (y + (bt709 ? 541 : 516) * u + 128) >> 8;
    return (MAX(0, MIN(r, 255)) << 16) | (MAX(0, MIN(g, 255)) << 8) | MAX(0, MIN(b, 255));
}

void
nv10_pvideo_draw(svga_t *svga, int displine)
{
    const nv_t *d = svga->priv;
    const uint32_t *buffer = d->pvideo.active;
    const hwcursor_t *overlay = &svga->overlay_latch;
    const unsigned width = buffer[PVIDEO_SIZE_IN] & 0xffff;
    const unsigned height = buffer[PVIDEO_SIZE_IN] >> 16;
    const unsigned pitch = buffer[PVIDEO_FORMAT] & 0xfffc;
    bitmap_t *target = svga->monitor->target_buffer;
    const int line = displine - svga->y_add - overlay->y;
    if (buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_PLANAR)
        return;
    if (width < 2 || !height || pitch < 4 || line < 0 || displine < 0 || displine >= target->h)
        return;

    // Convert the source point to the same 20 fractional bits as the increments.
    const uint32_t point = buffer[PVIDEO_POINT_IN];
    const uint64_t start_x = (uint64_t) (point & 0xffff) << 16;
    const uint64_t start_y = (uint64_t) (point >> 16) << 17;
    const uint64_t y = (start_y + (uint64_t) line * buffer[PVIDEO_DT_DY]) >> 20;
    const uint64_t row = (uint64_t) buffer[PVIDEO_BASE] + buffer[PVIDEO_OFFSET] + MIN(y, height - 1) * pitch;
    const uint32_t limit = MIN(buffer[PVIDEO_LIMIT], svga->vram_mask);
    const int start = overlay->x;
    const int end = MIN(start + overlay->cur_xsize, MIN(svga->hdisp, target->w - svga->x_add));
    uint32_t *pixels = target->line[displine];
    for (int x = MAX(start, -svga->x_add); x < end; x++) {
        uint32_t *pixel = &pixels[x + svga->x_add];
        if ((buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_KEY) &&
            ((*pixel & 0xffffff) != d->pvideo.active_key))
            continue;
        const uint64_t s = (start_x + (uint64_t) (x - start) * buffer[PVIDEO_DS_DX]) >> 20;
        const unsigned sample = MIN(s, MIN(width - 1, pitch / 2 - 1));
        const uint64_t address = row + (sample & ~1u) * 2;
        if (address + 3 <= limit)
            *pixel = nv10_pvideo_rgb(buffer, &svga->vram[nv_pfb_aperture_address(d, address)], sample);
    }
}

const nv_register_block_t nv10_pvideo_registers = { 0x008000, 0x008fff, nv10_pvideo_read, nv10_pvideo_write };
