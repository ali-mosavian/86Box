/*
 * 86Box NVIDIA NV4 to NV15 CRTC (PCRTC): start address, vblank and scanout.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vid_nv.h"

void
nv_pcrtc_scanout_latch(nv_t *d)
{
    svga_t *svga = &d->svga;
    if (d->pcrtc_config)
        svga->memaddr_latch = d->pcrtc_start >> 2;
    else
        svga->memaddr_latch = ((svga->crtc[0xc] << 8) | svga->crtc[0xd]) + ((svga->crtc[8] & 0x60) >> 5);
    svga->fullchange = svga->monitor->mon_changeframecount;
}

/* The VGA or PCRTC start address changed: PCRTC_CONFIG says whether scanout latches it now. */
void
nv_pcrtc_start_changed(nv_t *d)
{
    if (d->pcrtc_config)
        nv_pcrtc_scanout_latch(d);
}

int
nv_pcrtc_pending(const nv_t *d)
{
    return (d->pcrtc_intr & d->pcrtc_intr_enable) != 0;
}

uint32_t
nv_pcrtc_read(const nv_t *d, uint32_t addr)
{
    switch (addr) {
        case 0x600100: return d->pcrtc_intr;
        case 0x600140: return d->pcrtc_intr_enable;
        case 0x600800: return d->pcrtc_start;
        case 0x600804: return d->pcrtc_config;
        case 0x600808: {
            const int line = d->svga.vc;
            const int blank = line >= d->svga.vblankstart && line < d->svga.vblankend;
            return (line & 0x7ff) | (blank ? 0x10000 : 0);
        }
        default: return 0;
    }
}

void
nv_pcrtc_write(nv_t *d, uint32_t addr, uint32_t value)
{
    switch (addr) {
        case 0x600100:
            d->pcrtc_intr &= ~value;
            nv_pmc_update_irq(d);
            break;
        case 0x600140:
            d->pcrtc_intr_enable = value & 1;
            nv_pmc_update_irq(d);
            break;
        case 0x600800:
            d->pcrtc_start = value & d->svga.vram_mask & ~3u;
            if (d->pcrtc_config)
                nv_pcrtc_scanout_latch(d);
            nv_trace_checkpoint(d->inputs);
            break;
        case 0x600804:
            // Celsius moves the HSYNC start-address selection from bit 2 to bit 1.
            d->pcrtc_config = value & (d->chip->chipset >= 0x10 ? 3u : 5u);
            d->svga.display_start_at_frame = d->chip->chipset >= 0x10 && (d->pcrtc_config & 2);
            nv_pcrtc_scanout_latch(d);
            break;
        default: break;
    }
}

void
nv10_pcrtc_sync_scanout(svga_t *s)
{
    nv_t *d = s->priv;
    const int matching_map = d->fb_map.active == d->graph_map.active &&
                             (!d->fb_map.active || (s->remap_scanout && !s->force_old_addr &&
                              !memcmp(d->fb_tile, d->graph.tile, sizeof(d->fb_tile))));
    if (s->bpp < 15 || !matching_map || s->rowoffset <= 0 || s->dispend <= 0 || s->hdisp <= 0 ||
        s->interlace || !(s->crtc[0x28] & 3) || (s->split > 0 && s->split < s->dispend) ||
        s->overlay.ena || d->pvideo.pending || s->hwcursor.ena || s->dac_hwcursor.ena ||
        (s->adv_flags & FLAG_NO_SHIFT3) || s->hblank_sub || s->scrollcache ||
        (s->remap_required && !s->remap_scanout && !s->force_old_addr)) {
        nv10_raster_gpu_flush(d->raster_gpu);
        return;
    }

    // The packed SVGA renderer can read one group past the last visible pixel.
    const unsigned pitch = s->rowoffset << 3;
    const uint64_t extent = (uint64_t) (s->dispend - 1) * pitch + (s->hdisp + 8) * ((s->bpp + 7) / 8);
    const uint64_t start = (uint64_t) s->memaddr_latch << 2;
    if (start + extent > (uint64_t) s->vram_display_mask + 1) {
        nv10_raster_gpu_flush(d->raster_gpu);
        return;
    }
    nv10_raster_gpu_synchronize(d->raster_gpu, start, extent);
}

void
nv_pcrtc_vblank(svga_t *s)
{
    nv_t *d = s->priv;
    if (d->chip->chipset >= 0x10)
        nv10_pvideo_latch(d);
    if (s->remap_scanout)
        s->fullchange = s->monitor->mon_changeframecount;
    if ((d->pmc_enable & NV4_PCRTC_ENABLE) && !d->pcrtc_intr) {
        d->pcrtc_intr = 1;
        nv_pmc_update_irq(d);
    }
}
