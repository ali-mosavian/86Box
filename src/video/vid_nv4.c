/*
 * 86Box NVIDIA NV4 VGA and firmware bring-up.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/io.h>
#include <86box/i2c.h>
#include <86box/mem.h>
#include <86box/pci.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_ddc.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "cpu.h"

#define NV4_ROM "roms/video/nvidia/nv4/creative-tnt-agp.rom"
#define NV4_PCI_REVISION 4u
#define NV4_ROM_SIZE 0x8000u
#define NV4_APERTURE_SIZE 0x1000000u
#define NV4_ROM_SHADOW_REGISTER 0x1850u
#define NV4_PTIMER_ENABLE 0x10000u
#define NV4_PTIMER_MASK ((1ULL << 56) - 1)

typedef struct {
    svga_t svga;
    rom_t rom;
    mem_mapping_t mmio;
    mem_mapping_t linear;
    uint8_t pci[256];
    uint8_t slot;
    uint32_t bar[2];
    uint32_t rma_address, rma_data;
    uint32_t shadow_control, strap, fb_config[2];
    uint32_t pll[4];
    uint32_t pmc_enable, ptimer_alarm;
    uint16_t ptimer_div, ptimer_mul;
    uint64_t ptimer_tsc, ptimer_ticks;
    double ptimer_fraction;
    int trace;
    unsigned trace_reads;
    void *ddc_gpio, *ddc;
} nv4_t;

static video_timings_t nv4_timings = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2,
                                      .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

static uint8_t nv4_in(uint16_t port, void *priv);
static void nv4_out(uint16_t port, uint8_t value, void *priv);

static uint8_t
nv4_pci_read(int func, int addr, int len, void *priv)
{
    nv4_t *d = priv;
    if (func)
        return 0xff;
    return d->pci[addr];
}

static double
nv4_pll_frequency(uint32_t coefficients)
{
    const unsigned m = coefficients & 0xff, n = (coefficients >> 8) & 0xff;
    const unsigned p = (coefficients >> 16) & 7;
    return m ? 13500000.0 * n / (m << p) : 0.0;
}

static void
nv4_ptimer_update(nv4_t *d)
{
    const uint64_t now = tsc;
    if (now > d->ptimer_tsc && d->ptimer_div && (d->pmc_enable & NV4_PTIMER_ENABLE)) {
        const double nvclk = nv4_pll_frequency(d->pll[0]);
        const double elapsed = (double) (now - d->ptimer_tsc) / cpuclock;
        const double accumulated = d->ptimer_fraction + elapsed * nvclk * d->ptimer_mul / d->ptimer_div;
        const uint64_t whole_ticks = (uint64_t) accumulated;
        d->ptimer_ticks = (d->ptimer_ticks + whole_ticks) & NV4_PTIMER_MASK;
        d->ptimer_fraction = accumulated - whole_ticks;
    }
    d->ptimer_tsc = now;
}

static uint32_t
nv4_mmio_read(nv4_t *d, uint32_t addr)
{
    if (addr >= 0x1800 && addr < 0x1840) {
        uint32_t data = 0;
        for (unsigned i = 0; i < 4; i++)
            data |= (uint32_t) nv4_pci_read(0, addr - 0x1800 + i, 1, d) << (i * 8);
        return data;
    }
    if (addr >= 0x680500 && addr < 0x680510)
        return d->pll[(addr - 0x680500) / 4];

    switch (addr) {
        case 0: return 0x00004000 | (NV4_PCI_REVISION << 16);
        case 0x0200: return d->pmc_enable;
        case 0x9200: return d->ptimer_div;
        case 0x9210: return d->ptimer_mul;
        case 0x9400:
            nv4_ptimer_update(d);
            return (uint32_t) (d->ptimer_ticks << 5);
        case 0x9410:
            nv4_ptimer_update(d);
            return (uint32_t) (d->ptimer_ticks >> 27);
        case 0x9420: return d->ptimer_alarm;
        case NV4_ROM_SHADOW_REGISTER: return d->shadow_control;
        case 0x100000: return 0x17; /* 16 MiB, 128-bit bus */
        case 0x100200: return d->fb_config[0];
        case 0x100204: return d->fb_config[1];
        case 0x101000: return d->strap;
        default: return 0;
    }
}

static void
nv4_mmio_write(nv4_t *d, uint32_t addr, uint32_t value)
{
    if (addr >= 0x680500 && addr < 0x680510) {
        if (addr == 0x680500)
            nv4_ptimer_update(d);
        d->pll[(addr - 0x680500) / 4] = value;
        svga_recalctimings(&d->svga);
        return;
    }
    switch (addr) {
        case 0x0200:
            nv4_ptimer_update(d);
            d->pmc_enable = value;
            break;
        case 0x9200:
            nv4_ptimer_update(d);
            d->ptimer_div = value & 0xffff;
            break;
        case 0x9210:
            nv4_ptimer_update(d);
            d->ptimer_mul = value & 0xffff;
            break;
        case 0x9420: d->ptimer_alarm = value & ~31u; break;
        case NV4_ROM_SHADOW_REGISTER: d->shadow_control = value & 1; break;
        case 0x100200: d->fb_config[0] = value; break;
        case 0x100204: d->fb_config[1] = value; break;
        case 0x101000: d->strap = value; break;
        default: break;
    }
}

static uint16_t
nv4_vga_alias(uint32_t addr)
{
    if ((addr >= 0x6013b0 && addr <= 0x6013df) ||
        (addr >= 0x0c03c0 && addr <= 0x0c03cf))
        return addr & 0xfff;
    return 0;
}

static uint8_t
nv4_read_register(nv4_t *d, uint32_t addr)
{
    if (addr >= 0x300000 && addr < 0x300000 + NV4_ROM_SIZE)
        return d->rom.rom[addr - 0x300000];
    const uint16_t port = nv4_vga_alias(addr);
    if (port)
        return nv4_in(port, d);
    const uint32_t value = nv4_mmio_read(d, addr & ~3u);
    if (d->trace && !(addr & 3) && d->trace_reads < 256) {
        pclog("NV4 REG READ %08x %08x\n", addr, value);
        d->trace_reads++;
    }
    return value >> ((addr & 3) * 8);
}

static void
nv4_recalc(svga_t *s)
{
    nv4_t *d = s->priv;
    const unsigned bank_shift = s->chain4 ? 15 : 13;
    s->read_bank = (uint32_t) s->crtc[0x1e] << bank_shift;
    s->write_bank = (uint32_t) s->crtc[0x1d] << bank_shift;
    const unsigned pixel_format = s->crtc[0x28] & 3;
    if (pixel_format) {
        s->lowres = 0;
        s->bpp = pixel_format == 1 ? 8 : pixel_format == 2 ? 16 : 32;
        s->render = pixel_format == 1 ? svga_render_8bpp_highres :
                    pixel_format == 2 ? svga_render_16bpp_highres : svga_render_32bpp_highres;
        s->rowoffset |= (s->crtc[0x19] & 0xe0) << 3;
    }
    const double frequency = nv4_pll_frequency(d->pll[2]);
    if ((s->miscout & 8) && frequency > 0.0)
        s->clock = cpuclock * (double) (1ULL << 32) / frequency;
}

static uint8_t
nv4_in(uint16_t port, void *priv)
{
    nv4_t *d = priv;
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
            if (address < NV4_APERTURE_SIZE)
                return nv4_read_register(d, address);
            return svga_read_linear(address & s->vram_mask, s);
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
        if (s->crtcreg == 0x3e)
            return (i2c_gpio_get_scl(d->ddc_gpio) << 2) | (i2c_gpio_get_sda(d->ddc_gpio) << 3);
        return s->crtcreg >= 0x19 ? s->crtc[s->crtcreg] : svga_crtc_read(s);
    }
    return svga_in(port, s);
}

static void
nv4_out(uint16_t port, uint8_t value, void *priv)
{
    nv4_t *d = priv;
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
                if (address < NV4_APERTURE_SIZE)
                    nv4_mmio_write(d, address, d->rma_data);
                else
                    svga_writel_linear(address & s->vram_mask, d->rma_data, s);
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
        if (s->crtcreg < 0x19)
            svga_crtc_write(s, value);
        else {
            s->crtc[s->crtcreg] = value;
            if (s->crtcreg == 0x3f)
                i2c_gpio_set(d->ddc_gpio, !!(value & 0x20), !!(value & 0x10));
            else if (s->crtcreg != 0x38 && s->crtcreg != 0x3e)
                svga_recalctimings(s);
        }
    } else
        svga_out(port, value, s);
}

static uint8_t
nv4_bar0_readb(uint32_t addr, void *priv)
{
    nv4_t *d = priv;
    return nv4_read_register(d, addr - d->bar[0]);
}

static void
nv4_bar0_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    const uint16_t port = nv4_vga_alias(addr - d->bar[0]);
    if (port)
        nv4_out(port, value, d);
}

static void
nv4_bar0_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv4_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace)
        pclog("NV4 BAR0 WRITE %08x %08x\n", offset, value);
    nv4_mmio_write(d, offset, value);
}

static void
nv4_update_mappings(nv4_t *d)
{
    const int memory = d->pci[4] & PCI_COMMAND_MEM;
    if (memory)
        mem_mapping_enable(&d->svga.mapping);
    else
        mem_mapping_disable(&d->svga.mapping);
    mem_mapping_t *maps[] = { &d->mmio, &d->linear };
    for (unsigned i = 0; i < 2; i++) {
        if (memory && d->bar[i])
            mem_mapping_set_addr(maps[i], d->bar[i], NV4_APERTURE_SIZE);
        else
            mem_mapping_disable(maps[i]);
    }

    const uint32_t rom_base = ((uint32_t) d->pci[0x33] << 24) |
                              ((uint32_t) d->pci[0x32] << 16) |
                              ((uint32_t) d->pci[0x31] << 8);
    if (memory && (d->pci[0x30] & 1) && rom_base)
        mem_mapping_set_addr(&d->rom.mapping, rom_base, NV4_ROM_SIZE);
    else
        mem_mapping_disable(&d->rom.mapping);

    io_removehandler(0x3b0, 0x30, nv4_in, NULL, NULL, nv4_out, NULL, NULL, d);
    if (d->pci[4] & PCI_COMMAND_IO)
        io_sethandler(0x3b0, 0x30, nv4_in, NULL, NULL, nv4_out, NULL, NULL, d);
}

static void
nv4_pci_write(int func, int addr, int len, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    if (func)
        return;
    switch (addr) {
        case 0x04: value &= 0x07; break;
        case 0x13: d->bar[0] = (uint32_t) value << 24; break;
        case 0x17: d->bar[1] = (uint32_t) value << 24; break;
        case 0x30: value &= 1; break;
        case 0x31: value &= 0x80; break;
        case 0x0c:
        case 0x0d:
        case 0x32:
        case 0x33:
        case 0x3c:
            break;
        default: return;
    }
    d->pci[addr] = value;
    nv4_update_mappings(d);
}

static void *
nv4_init(const device_t *info)
{
    nv4_t *d = calloc(1, sizeof(*d));
    if (rom_init(&d->rom, NV4_ROM, 0xc0000, NV4_ROM_SIZE, NV4_ROM_SIZE - 1, 0,
                 MEM_MAPPING_EXTERNAL) < 0) {
        free(d);
        return NULL;
    }

    d->trace = getenv("NV4_TRACE") != NULL;
    d->ptimer_tsc = tsc;
    d->pci[0x00] = 0xde;
    d->pci[0x01] = 0x10;
    d->pci[0x02] = 0x20;
    d->pci[0x04] = PCI_COMMAND_IO | PCI_COMMAND_MEM;
    d->pci[0x08] = NV4_PCI_REVISION;
    d->pci[0x0b] = 3;
    d->pci[0x14] = 8;
    for (unsigned i = 0; i < 4; i++)
        d->pci[0x2c + i] = d->rom.rom[0x54 + i];
    d->pci[0x30] = 1;
    d->pci[0x32] = 0x0c;
    d->pci[0x3d] = PCI_INTA;

    d->ddc_gpio = i2c_gpio_init("ddc_nv4");
    d->ddc = ddc_init(i2c_gpio_get_bus(d->ddc_gpio));
    svga_init(info, &d->svga, d, NV4_APERTURE_SIZE, nv4_recalc, nv4_in, nv4_out, NULL, NULL);
    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &nv4_timings);
    mem_mapping_add(&d->mmio, 0, 0, nv4_bar0_readb, NULL, NULL, nv4_bar0_writeb, NULL, nv4_bar0_writel,
                    NULL, MEM_MAPPING_EXTERNAL, d);
    mem_mapping_add(&d->linear, 0, 0, svga_read_linear, svga_readw_linear, svga_readl_linear,
                    svga_write_linear, svga_writew_linear, svga_writel_linear, NULL,
                    MEM_MAPPING_EXTERNAL, &d->svga);
    pci_add_card(PCI_ADD_AGP, nv4_pci_read, nv4_pci_write, d, &d->slot);
    nv4_update_mappings(d);
    return d;
}

static void
nv4_close(void *priv)
{
    nv4_t *d = priv;
    ddc_close(d->ddc);
    i2c_gpio_close(d->ddc_gpio);
    svga_close(&d->svga);
    free(d->rom.rom);
    free(d);
}

static int
nv4_available(void)
{
    return rom_present(NV4_ROM);
}

static void
nv4_speed_changed(void *priv)
{
    nv4_t *d = priv;
    nv4_ptimer_update(d);
    svga_recalctimings(&d->svga);
}

static void
nv4_redraw(void *priv)
{
    nv4_t *d = priv;
    d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}

const device_t nv4_creative_tnt_device = {
    .name = "Creative Graphics Blaster RIVA TNT (CT6710)",
    .internal_name = "nv4_creative_tnt",
    .flags = DEVICE_AGP,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv4_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};
