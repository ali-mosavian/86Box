/*
 * 86Box NVIDIA NV4 to NV15 VGA core: extended CRTC, RMA window and DDC.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/i2c.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "vid_nv.h"

uint16_t
nv_vga_alias(uint32_t addr)
{
    if ((addr >= 0x6013b0 && addr <= 0x6013df) ||
        (addr >= 0x0c03c0 && addr <= 0x0c03cf) ||
        (addr >= 0x6813c6 && addr <= 0x6813c9))
        return addr & 0xfff;
    return 0;
}

static uint32_t
nv10_scanout_address(svga_t *s, uint32_t address)
{
    return nv_pfb_aperture_address(s->priv, address);
}

void
nv_vga_recalc(svga_t *s)
{
    nv_t *d = s->priv;
    if (d->pcrtc_config)
        nv_pcrtc_scanout_latch(d);
    const unsigned bank_shift = s->chain4 ? 15 : 13;
    s->read_bank = (uint32_t) s->crtc[0x1e] << bank_shift;
    s->write_bank = (uint32_t) s->crtc[0x1d] << bank_shift;
    const unsigned pixel_format = s->crtc[0x28] & 3;
    s->remap_scanout = pixel_format && d->fb_map.active ? nv10_scanout_address : NULL;
    if (pixel_format) {
        const int rgb555 = d->board->chipset >= 0x10 && !(d->ramdac_general & NV10_PRAMDAC_RGB565);
        s->lowres = 0;
        s->bpp = pixel_format == 1 ? 8 : pixel_format == 2 ? (rgb555 ? 15 : 16) : 32;
        s->render = pixel_format == 1 ? svga_render_8bpp_highres :
                    pixel_format == 2 ? (rgb555 ? svga_render_15bpp_highres : svga_render_16bpp_highres) :
                    svga_render_32bpp_highres;
        s->rowoffset |= (s->crtc[0x19] & 0xe0) << 3;
    }
    const double frequency = nv_pramdac_pll_frequency(d->pll[2]);
    if ((s->miscout & 8) && frequency > 0.0)
        s->clock = cpuclock * (double) (1ULL << 32) / frequency;
}

uint8_t
nv_vga_in(uint16_t port, void *priv)
{
    nv_t *d = priv;
    svga_t *s = &d->svga;
    if (port >= 0x3d0 && port <= 0x3d3) {
        const unsigned window = s->crtc[0x38] & 0xf;
        const unsigned lane = port & 3;
        if (window == 1)
            return 0x2b16d065u >> (lane * 8);
        if (window == 3)
            return d->rma_address >> (lane * 8);
        if (window == 5) {
            const uint32_t address = (d->rma_address & ~3u) + lane;
            const uint8_t value = address < NV4_APERTURE_SIZE ? nv_mmio_read_register(d, address) :
                                  s->vram[nv_pfb_aperture_address(d, address - NV4_APERTURE_SIZE)];
            if (d->trace_bus)
                always_log("NV MMIO R RMA off=%08x size=1 value=%02x\n", address, value);
            return value;
        }
        return 0;
    }
    if ((port & 0xfff0) == 0x3b0 || (port & 0xfff0) == 0x3d0) {
        if (((port & 0xfff0) == 0x3d0) != !!(s->miscout & 1))
            return 0xff;
        if (!(s->miscout & 1))
            port ^= 0x60;
    }
    if (port == 0x3d4)
        return s->crtcreg;
    if (port == 0x3d5) {
        void *ddc_gpio = s->crtcreg == 0x3e ? d->ddc_gpio : s->crtcreg == 0x36 ? d->secondary_ddc_gpio : NULL;
        if (ddc_gpio)
            return (i2c_gpio_get_scl(ddc_gpio) << 2) | (i2c_gpio_get_sda(ddc_gpio) << 3);
        return s->crtcreg >= 0x19 ? s->crtc[s->crtcreg] : svga_crtc_read(s);
    }
    return svga_in(port, s);
}

void
nv_vga_out(uint16_t port, uint8_t value, void *priv)
{
    nv_t *d = priv;
    svga_t *s = &d->svga;
    if (port >= 0x3d0 && port <= 0x3d3) {
        const unsigned window = s->crtc[0x38] & 0xf;
        const unsigned lane = port & 3;
        const unsigned shift = lane * 8;
        if (window == 3)
            d->rma_address = (d->rma_address & ~(0xffu << shift)) | ((uint32_t) value << shift);
        else if (window == 7) {
            d->rma_data = (d->rma_data & ~(0xffu << shift)) | ((uint32_t) value << shift);
            if (lane == 3) {
                const uint32_t address = d->rma_address & ~3u;
                if (d->trace)
                    pclog("NV4 RMA WRITE %08x %08x\n", address, d->rma_data);
                if (d->trace_bus)
                    always_log("NV MMIO W RMA off=%08x size=4 value=%08x\n", address, d->rma_data);
                if (address < NV4_APERTURE_SIZE)
                    nv_mmio_write(d, address, d->rma_data);
                else
                    nv_pfb_vram_writel(d, nv_pfb_aperture_address(d, address - NV4_APERTURE_SIZE), d->rma_data);
            }
        }
        return;
    }
    if ((port & 0xfff0) == 0x3b0 || (port & 0xfff0) == 0x3d0) {
        if (((port & 0xfff0) == 0x3d0) != !!(s->miscout & 1))
            return;
        if (!(s->miscout & 1))
            port ^= 0x60;
    }
    if (port == 0x3d4)
        s->crtcreg = value;
    else if (port == 0x3d5) {
        if (s->crtcreg < 0x19) {
            svga_crtc_write(s, value);
            if ((s->crtcreg == 0x0c || s->crtcreg == 0x0d) && d->pcrtc_config)
                nv_pcrtc_scanout_latch(d);
        } else {
            s->crtc[s->crtcreg] = value;
            if (d->board->chipset >= 0x10 && s->crtcreg == 0x31) {
                nv10_cursor_update(d);
                return;
            }
            void *ddc_gpio = s->crtcreg == 0x3f ? d->ddc_gpio : s->crtcreg == 0x37 ? d->secondary_ddc_gpio : NULL;
            if (ddc_gpio)
                i2c_gpio_set(ddc_gpio, !!(value & 0x20), !!(value & 0x10));
            else if (s->crtcreg != 0x38 && s->crtcreg != 0x3e)
                svga_recalctimings(s);
        }
    } else
        svga_out(port, value, s);
}
