/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 CRTC (PCRTC): start address, vblank and
 *          scanout.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include "vid_nv.h"

/* Whether scanout starts at PCRTC_START: CONFIG's bits select it for an extended pixel format (CR28 bits 1:0). The VGA's
   own modes start at CR0C-0D whatever CONFIG says: Detonator 3.68 leaves CONFIG 1 as it sets one. */
int
nv_pcrtc_selects_start(const nv_t *d)
{
    return d->pcrtc_config && (d->svga.crtc[0x28] & 3);
}

/* Celsius's PCRTC_CONFIG bit 1: the start address is latched at the HSYNC before the frame's first active line,
   rather than at vertical sync (nv_vga_line). */
int
nv_pcrtc_start_at_frame(const nv_t *d)
{
    return (d->pcrtc_config & 2) != 0;
}

void
nv_pcrtc_scanout_latch(nv_t *d)
{
    svga_t *svga = &d->svga;
    if (nv_pcrtc_selects_start(d))
        svga->memaddr_latch = d->pcrtc_start >> 2;
    else
        svga->memaddr_latch = ((svga->crtc[0xc] << 8) | svga->crtc[0xd]) + ((svga->crtc[8] & 0x60) >> 5);
    svga->fullchange = svga->monitor->mon_changeframecount;
}

/* The VGA or PCRTC start address changed: PCRTC_CONFIG says whether scanout latches it now. */
void
nv_pcrtc_start_changed(nv_t *d)
{
    if (nv_pcrtc_selects_start(d))
        nv_pcrtc_scanout_latch(d);
}

/* The dot the scanout is at in its line: the time into the line over the line's time, of the line's dots. The svga
   core runs a line in two parts, the display (linepos 0) and the rest. */
static uint32_t
nv_pcrtc_horizontal(const svga_t *s)
{
    const uint64_t line = s->dispontime + s->dispofftime;
    if (!line)
        return 0;
    const uint64_t left     = (uint64_t) timer_get_remaining_u64((pc_timer_t *) &s->timer);
    const uint64_t part_end = s->linepos ? line : s->dispontime;
    const uint64_t into     = left < part_end ? part_end - left : 0;
    return (uint32_t) ((double) into / (double) line * (double) (s->htotal * s->dots_per_clock));
}

int
nv_pcrtc_pending(const nv_t *d)
{
    return (d->pcrtc_intr & d->pcrtc_intr_enable) != 0;
}

uint32_t
nv_pcrtc_read(nv_t *d, uint32_t addr, int completes)
{
    switch (addr) {
        case NV4_PCRTC_INTR:
            return d->pcrtc_intr;
        case NV4_PCRTC_INTR_ENABLE:
            return d->pcrtc_intr_enable;
        case NV4_PCRTC_START:
            return d->pcrtc_start;
        case NV4_PCRTC_CONFIG:
            return d->pcrtc_config;
        case NV4_PCRTC_RASTER:
            {
                const int line  = d->svga.vc;
                const int blank = line >= d->svga.vblankstart && line < d->svga.vblankend;
                return (line & 0x7ff) | (blank ? 0x10000 : 0);
            }
        case NV10_PCRTC_GPIO:
            return d->chip->pcrtc_gpio == NV_PCRTC_GPIO_REGISTER ? d->pcrtc_gpio : 0;
        // nouveau's nv04 head rgpos, NV4 to NV40: whether NV15 has it is not documented.
        case NV4_PCRTC_RASTER_POSITION:
            return (d->svga.vc & 0xffff) | (MIN(nv_pcrtc_horizontal(&d->svga), 0xffff) << 16);
        default:
            return nv_kept_read(d, addr);
    }
}

void
nv_pcrtc_write(nv_t *d, uint32_t addr, uint32_t value)
{
    switch (addr) {
        case NV4_PCRTC_INTR:
            d->pcrtc_intr &= ~value;
            nv_pmc_update_irq(d);
            break;
        case NV4_PCRTC_INTR_ENABLE:
            d->pcrtc_intr_enable = value & 1;
            nv_pmc_update_irq(d);
            break;
        case NV4_PCRTC_START:
            d->pcrtc_start = value & d->svga.vram_mask & ~3u;
            if (nv_pcrtc_selects_start(d))
                nv_pcrtc_scanout_latch(d);
            nv_trace_checkpoint(d->inputs);
            break;
        case NV4_PCRTC_CONFIG:
            // Celsius moves the HSYNC start-address selection from bit 2 to bit 1.
            d->pcrtc_config = value & d->chip->pcrtc_config_mask;
            nv_pcrtc_scanout_latch(d);
            break;
        case NV10_PCRTC_GPIO:
            // No source gives the bits: every one is kept, the lines drive nothing.
            if (d->chip->pcrtc_gpio == NV_PCRTC_GPIO_REGISTER)
                d->pcrtc_gpio = value;
            break;
        default:
            nv_kept_write(d, addr, value);
            break;
    }
}

void
nv10_pcrtc_sync_scanout(svga_t *s)
{
    nv_t     *d            = s->priv;
    const int matching_map = nv10_pfb_graph_map_matches(d) && (!nv10_pfb_aperture_tiled(d) || (d->scanout_remap && !s->force_old_addr));
    if (s->bpp < 15 || !matching_map || s->rowoffset <= 0 || s->dispend <= 0 || s->hdisp <= 0 || s->interlace || !(s->crtc[0x28] & 3) || (s->split > 0 && s->split < s->dispend) || nv10_pvideo_queued(d) || s->dac_hwcursor.ena || (s->adv_flags & FLAG_NO_SHIFT3) || s->hblank_sub || s->scrollcache || (s->remap_required && !d->scanout_remap && !s->force_old_addr)) {
        nv_gfx3d_finish(d);
        return;
    }

    // The packed SVGA renderer can read one group past the last visible pixel.
    const unsigned pitch  = s->rowoffset << 3;
    const uint64_t extent = (uint64_t) (s->dispend - 1) * pitch + (s->hdisp + 8) * ((s->bpp + 7) / 8);
    const uint64_t start  = s->memaddr;
    if (start + extent > (uint64_t) s->vram_display_mask + 1) {
        nv_gfx3d_finish(d);
        return;
    }
    nv_gfx3d_scanout(d, start, extent);
    // The cursor's and the overlay's sources too, once a frame: their composition reads VRAM as it is.
    if (s->hwcursor.ena)
        nv_gfx3d_scanout(d, s->hwcursor.addr, s->hwcursor.pitch * s->hwcursor.cur_ysize);
    uint32_t source, size;
    if (s->overlay.ena && nv10_pvideo_source(d, &source, &size))
        nv_gfx3d_scanout(d, source, size);
}

void
nv_pcrtc_vblank(svga_t *s)
{
    nv_t *d = s->priv;
    nv_pgraph_settle(d);
    if (d->chip->pvideo)
        d->chip->pvideo->vblank(d);
    if (d->scanout_remap)
        s->fullchange = s->monitor->mon_changeframecount;
    if (nv_pmc_enabled(d, NV4_PCRTC_ENABLE) && !d->pcrtc_intr) {
        d->pcrtc_intr = 1;
        nv_pmc_update_irq(d);
    }
    if (d->chip->engines->graph_vblank)
        d->chip->engines->graph_vblank(d);
}

const nv_register_block_t nv_pcrtc_registers = { 0x600000, 0x600fff, nv_pcrtc_read, nv_pcrtc_write };
