/*
 * 86Box NV3 PCI/VGA adapter. The chip core is in video/nv3.
 * Copyright (C) 2026. GPL-2.0-or-later.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/io.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/pci.h>
#include <86box/rom.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "nv3/nv3_card_api.h"
#include "cpu.h"

#define NV3_ROM    "roms/video/nvidia/nv3/ver15500._rv"
#define NV3T_ROM   "roms/video/nvidia/nv3/nv3t182b.rom"
#define CT6730_ROM "roms/video/nvidia/nv3/creative-ct6730.vbi"

static video_timings_t nv3_pci_timing = {
    .type = VIDEO_PCI, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21
};

typedef struct nv3_t {
    svga_t        svga;
    nv3_card_t   *card;
    rom_t         rom;
    mem_mapping_t mmio, linear;
    pc_timer_t    alarm;
    uint8_t       pci[256], slot, irq, zx, agp;
    int           trace;
    uint32_t      bar[2];
    uint32_t      scanout_offset, scanout_size;
    uint64_t      last_tsc;
    double        now_ns;
} nv3_t;

static void    nv3_out(uint16_t, uint8_t, void *);
static uint8_t nv3_in(uint16_t, void *);
static void    nv3_mappings(nv3_t *);
static uint8_t nv3_pci_read(int, int, int, void *);
static void    nv3_pci_write(int, int, int, uint8_t, void *);

static void
nv3_recalc(svga_t *s)
{
    nv3_t        *d = s->priv;
    nv3_display_t state;
    if (!d->card)
        return;
    nv3_card_display(d->card, &state, (s->miscout & 4) ? 28322000 : 25175000);
    s->hwcursor.ena       = state.cursor_enabled;
    s->hwcursor.x         = 0;
    s->hwcursor.y         = state.cursor_y;
    s->hwcursor.cur_xsize = 32;
    s->hwcursor.cur_ysize = 32;
    s->read_bank          = state.read_bank;
    s->write_bank         = state.write_bank;
    s->memaddr_latch |= state.start_high;
    s->rowoffset |= state.offset_high;
    s->htotal += (state.hextra & 1) << 8;
    s->hdisp += (state.hextra & 2) << 10;
    s->hdisp_time += (state.hextra & 2) << 7;
    s->vtotal += (state.extra & 1) << 10;
    s->dispend += (state.extra & 2) << 9;
    s->vsyncstart += (state.extra & 4) << 8;
    s->vblankstart += (state.extra & 8) << 7;
    if (state.pixel_clock)
        s->clock = cpuclock * (double) (1ULL << 32) / state.pixel_clock;
    svga_set_ramdac_type(s, state.dac8 ? RAMDAC_8BIT : RAMDAC_6BIT);
    if (state.depth) {
        s->bpp    = state.depth == 1 ? 8 : state.depth == 2 ? (state.rgb565 ? 16 : 15)
                                                            : 32;
        s->render = s->bpp == 8 ? svga_render_8bpp_highres : s->bpp == 15 ? svga_render_15bpp_highres
            : s->bpp == 16                                                ? svga_render_16bpp_highres
                                                                          : svga_render_32bpp_highres;
    }
    uint32_t scanout_bandwidth = 0;
    if (state.depth && !s->scrblank && (s->crtc[0x17] & 0x80) && s->attr_palette_enable
        && s->htotal > 0 && s->hdisp_time > 0 && s->vtotal > 0 && s->dispend > 0) {
        const unsigned hactive = s->hdisp_time < s->htotal ? s->hdisp_time : s->htotal;
        const unsigned vactive = s->dispend < s->vtotal ? s->dispend : s->vtotal;
        scanout_bandwidth = (uint32_t) ((uint64_t) state.pixel_clock * ((s->bpp + 7) / 8)
                                       * hactive * vactive / ((uint64_t) s->htotal * s->vtotal));
    }
    nv3_card_set_scanout_bandwidth(d->card, scanout_bandwidth);
}

static uint8_t
nv3_in(uint16_t addr, void *priv)
{
    nv3_t  *d = priv;
    svga_t *s = &d->svga;
    if (!(s->miscout & 1) && ((addr & 0xfff0) == 0x3b0 || (addr & 0xfff0) == 0x3d0))
        addr ^= 0x60;
    if (d->card) {
        if ((addr == 0x3c5 && s->seqaddr == 6) || (addr == 0x3d5 && s->crtcreg >= 0x19))
            return nv3_card_port_read(d->card, addr, s->crtcreg, s->displine);
        if (addr >= 0x3d0 && addr <= 0x3d3)
            return nv3_card_port_read(d->card, addr, s->crtcreg, s->displine);
    }
    if (addr == 0x3d4)
        return s->crtcreg;
    if (addr == 0x3d5)
        return svga_crtc_read(s);
    return svga_in(addr, s);
}

static void
nv3_out(uint16_t addr, uint8_t val, void *priv)
{
    nv3_t  *d = priv;
    svga_t *s = &d->svga;
    if (!(s->miscout & 1) && ((addr & 0xfff0) == 0x3b0 || (addr & 0xfff0) == 0x3d0))
        addr ^= 0x60;
    if (d->trace && ((addr >= 0x3d0 && addr <= 0x3d5) || addr == 0x3c5))
        pclog("NV3 OUT %04x %02x CR=%02x SR=%02x\n", addr, val, s->crtcreg, s->seqaddr);
    if (addr == 0x3d4) {
        s->crtcreg = val;
        return;
    }
    if (d->card && ((addr == 0x3c5 && s->seqaddr == 6) || (addr == 0x3d5 && s->crtcreg >= 0x19) || (addr >= 0x3d0 && addr <= 0x3d3))) {
        if (nv3_card_port_write(d->card, addr, s->crtcreg, val))
            return;
    }
    if (addr == 0x3d5) {
        svga_crtc_write(s, val);
        return;
    }
    svga_out(addr, val, s);
}

static uint8_t
host_port_read(void *p, uint16_t a)
{
    return nv3_in(a, p);
}
static void
host_port_write(void *p, uint16_t a, uint8_t v)
{
    nv3_out(a, v, p);
}
static uint8_t
host_rom(void *p, uint32_t a)
{
    nv3_t *d = p;
    return d->rom.rom[a & 0x7fff];
}
static void
host_display(void *p)
{
    nv3_t *d = p;
    if (d->card)
        svga_recalctimings(&d->svga);
}
static void
host_irq(void *p, int v)
{
    nv3_t *d = p;
    if (v)
        pci_set_irq(d->slot, PCI_INTA, &d->irq);
    else
        pci_clear_irq(d->slot, PCI_INTA, &d->irq);
}
static uint64_t
host_time(void *p)
{
    nv3_t *d = p;
    if (tsc >= d->last_tsc)
        d->now_ns += (double) (tsc - d->last_tsc) * 1000000000.0 / cpuclock;
    d->last_tsc = tsc;
    return (uint64_t) d->now_ns;
}
static void
host_schedule(void *p, uint64_t ns)
{
    nv3_t *d = p;
    if (!ns) {
        timer_disable(&d->alarm);
        return;
    }
    /* timer_process compares the integer TSC only. A fractional or zero
       cycle wakeup can rearm itself indefinitely on the same TSC. */
    const double ticks = (double) TIMER_USEC * ns / (1000.0 * (1ULL << 32));
    timer_set_delay_u64(&d->alarm, (uint64_t) nv3_timer_whole_ticks(ticks) << 32);
}
static void
nv3_alarm(void *p)
{
    nv3_t *d = p;
    nv3_card_timer(d->card);
}
static uint8_t
host_system_read(void *p, uint32_t a)
{
    nv3_t *d = p;
    if (a >= 0xa0000 && a < 0xc0000) {
        nv3_card_synchronize(d->card);
        return svga_read(a, &d->svga);
    }
    return (d->pci[4] & PCI_COMMAND_L_BM) ? mem_readb_phys(a) : 0xff;
}
static void
host_system_read_block(void *p, uint32_t address, uint8_t *dest, uint32_t bytes)
{
    nv3_t *d = p;
    uint32_t done = 0;
    if (address >= 0xc0000 || (uint64_t) address + bytes <= 0xa0000) {
        if (!(d->pci[4] & PCI_COMMAND_L_BM)) {
            memset(dest, 0xff, bytes);
            return;
        }
        done = mem_read_phys_block(dest, address, bytes);
    }
    for (; done < bytes; done++)
        dest[done] = host_system_read(p, address + done);
}

static void
host_system_write(void *p, uint32_t a, uint8_t v)
{
    nv3_t *d = p;
    if (d->trace && (a & 0xfff) < 0x40)
        pclog("NV3 DMA WRITE %08x %02x PCI_COMMAND=%02x\n", a, v, d->pci[4]);
    if (a >= 0xa0000 && a < 0xc0000) {
        nv3_card_synchronize(d->card);
        svga_write(a, v, &d->svga);
    } else if (d->pci[4] & PCI_COMMAND_L_BM)
        mem_writeb_phys(a, v);
}
static uint32_t
host_config_read(void *p, uint8_t a, unsigned n)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < n; i++)
        v |= (uint32_t) nv3_pci_read(0, (a + i) & 255, 1, p) << (i * 8);
    return v;
}
static void
host_config_write(void *p, uint8_t a, unsigned n, uint32_t v)
{
    for (unsigned i = 0; i < n; i++)
        nv3_pci_write(0, (a + i) & 255, 1, v >> (i * 8), p);
}

static uint32_t
nv3_read(nv3_t *d, int bar, uint32_t a, unsigned n)
{
    const monitor_t *monitor = d->svga.monitor;
    sub_cycles(n == 4 ? monitor->mon_video_timing_read_l : n == 2 ? monitor->mon_video_timing_read_w
                                                                  : monitor->mon_video_timing_read_b);
    uint32_t v = nv3_card_read(d->card, bar, a - d->bar[bar], n);
    if (d->trace && !bar)
        pclog("NV3 R%u %06x %08x\n", n, a - d->bar[bar], v);
    return v;
}
static void
nv3_write(nv3_t *d, int bar, uint32_t a, uint32_t v, unsigned n)
{
    const monitor_t *monitor = d->svga.monitor;
    sub_cycles(n == 4 ? monitor->mon_video_timing_write_l : n == 2 ? monitor->mon_video_timing_write_w
                                                                   : monitor->mon_video_timing_write_b);
    if (d->trace && !bar)
        pclog("NV3 W%u %06x %08x pc=%08x\n", n, a - d->bar[bar], v, cpu_use_dynarec ? cpu_exec_start_pc : cpu_state.seg_cs.base + cpu_state.pc);
    nv3_card_write(d->card, bar, a - d->bar[bar], v, n);
    if (d->trace && !bar && (a - d->bar[0]) >= 0x800000 && ((a - d->bar[0]) & 0x1fff) >= 0x30c && ((a - d->bar[0]) & 0x1fff) <= 0x328)
        pclog("NV3 METHOD state m=%04x VALID=%08x CTX_USER=%08x CTX_SWITCH=%08x INTR=%08x\n",
              (a - d->bar[0]) & 0x1fff, nv3_card_read(d->card, 0, 0x400508, 4),
              nv3_card_read(d->card, 0, 0x400194, 4), nv3_card_read(d->card, 0, 0x400180, 4), nv3_card_read(d->card, 0, 0x400100, 4));
    if (d->trace && !bar && ((a - d->bar[0]) & 0xfff) == 0x328) {
        const uint32_t b       = nv3_card_read(d->card, 0, 0x400680, 4);
        const uint32_t c       = nv3_card_read(d->card, 0, 0x40068c, 4);
        const uint32_t notify  = nv3_card_read(d->card, 0, 0x400684, 4);
        const uint32_t inst[3] = { b & 0xffff, c & 0xffff, notify & 0xffff };
        pclog("NV3 M2MF B=%08x C=%08x notify=%08x DMA_INTR=%08x\n", b, c, notify, nv3_card_read(d->card, 0, 0x401100, 4));
        for (int i = 0; i < 3; i++)
            pclog("NV3 DMA %04x %08x %08x %08x %08x\n", inst[i],
                  nv3_card_ramin_read(d->card, inst[i] * 16), nv3_card_ramin_read(d->card, inst[i] * 16 + 4),
                  nv3_card_ramin_read(d->card, inst[i] * 16 + 8), nv3_card_ramin_read(d->card, inst[i] * 16 + 12));
    }
    d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}
static uint8_t
nv3_mmio_readb(uint32_t a, void *p)
{
    return nv3_read(p, 0, a, 1);
}
static void
nv3_mmio_writeb(uint32_t a, uint8_t v, void *p)
{
    nv3_write(p, 0, a, v, 1);
}
static uint16_t
nv3_mmio_readw(uint32_t a, void *p)
{
    return nv3_read(p, 0, a, 2);
}
static void
nv3_mmio_writew(uint32_t a, uint16_t v, void *p)
{
    nv3_write(p, 0, a, v, 2);
}
static uint32_t
nv3_mmio_readl(uint32_t a, void *p)
{
    return nv3_read(p, 0, a, 4);
}
static void
nv3_mmio_writel(uint32_t a, uint32_t v, void *p)
{
    nv3_write(p, 0, a, v, 4);
}
static uint8_t
nv3_linear_readb(uint32_t a, void *p)
{
    return nv3_read(p, 1, a, 1);
}
static void
nv3_linear_writeb(uint32_t a, uint8_t v, void *p)
{
    nv3_write(p, 1, a, v, 1);
}
static uint16_t
nv3_linear_readw(uint32_t a, void *p)
{
    return nv3_read(p, 1, a, 2);
}
static void
nv3_linear_writew(uint32_t a, uint16_t v, void *p)
{
    nv3_write(p, 1, a, v, 2);
}
static uint32_t
nv3_linear_readl(uint32_t a, void *p)
{
    return nv3_read(p, 1, a, 4);
}
static void
nv3_linear_writel(uint32_t a, uint32_t v, void *p)
{
    nv3_write(p, 1, a, v, 4);
}

static uint8_t
nv3_vga_readb(uint32_t a, void *p)
{
    nv3_t *d = p;
    nv3_card_synchronize(d->card);
    return svga_read(a, &d->svga);
}
static void
nv3_vga_writeb(uint32_t a, uint8_t v, void *p)
{
    nv3_t *d = p;
    nv3_card_synchronize(d->card);
    svga_write(a, v, &d->svga);
}
static uint16_t
nv3_vga_readw(uint32_t a, void *p)
{
    nv3_t *d = p;
    nv3_card_synchronize(d->card);
    return svga_readw(a, &d->svga);
}
static void
nv3_vga_writew(uint32_t a, uint16_t v, void *p)
{
    nv3_t *d = p;
    nv3_card_synchronize(d->card);
    svga_writew(a, v, &d->svga);
}
static uint32_t
nv3_vga_readl(uint32_t a, void *p)
{
    nv3_t *d = p;
    nv3_card_synchronize(d->card);
    return svga_readl(a, &d->svga);
}
static void
nv3_vga_writel(uint32_t a, uint32_t v, void *p)
{
    nv3_t *d = p;
    nv3_card_synchronize(d->card);
    svga_writel(a, v, &d->svga);
}
static void
nv3_cursor(svga_t *s, int line)
{
    nv3_t *d = s->priv;
    nv3_card_cursor(d->card, (uint8_t *) &s->monitor->target_buffer->line[line][s->x_add], s->displine, s->hdisp);
}

static void
nv3_mappings(nv3_t *d)
{
    mem_mapping_t *maps[2] = { &d->mmio, &d->linear };
    for (int b = 0; b < 2; b++) {
        if ((d->pci[4] & PCI_COMMAND_MEM) && d->bar[b])
            mem_mapping_set_addr(maps[b], d->bar[b], 0x1000000);
        else
            mem_mapping_disable(maps[b]);
    }
    if (d->pci[4] & PCI_COMMAND_MEM)
        mem_mapping_enable(&d->svga.mapping);
    else
        mem_mapping_disable(&d->svga.mapping);
    io_removehandler(0x3b0, 0x30, nv3_in, NULL, NULL, nv3_out, NULL, NULL, d);
    if (d->pci[4] & PCI_COMMAND_IO)
        io_sethandler(0x3b0, 0x30, nv3_in, NULL, NULL, nv3_out, NULL, NULL, d);
    if ((d->pci[4] & PCI_COMMAND_MEM) && (d->pci[0x30] & 1))
        mem_mapping_set_addr(&d->rom.mapping, ((uint32_t) (d->pci[0x31] & 0x80) << 8) | (d->pci[0x32] << 16) | ((uint32_t) d->pci[0x33] << 24), 0x8000);
    else
        mem_mapping_disable(&d->rom.mapping);
}
static uint8_t
nv3_pci_read(int func, int a, int len, void *p)
{
    nv3_t *d = p;
    (void) len;
    if (func)
        return 0xff;
    switch (a) {
        case 0:
            return 0xd2;
        case 1:
            return 0x12;
        case 2:
            return d->zx && !d->agp ? 0x19 : 0x18;
        case 8:
            return d->zx ? 0x20 : 0x10;
        case 0xb:
            return 3;
        case 0x13:
            return d->bar[0] >> 24;
        case 0x14:
            return 8;
        case 0x17:
            return d->bar[1] >> 24;
        case 0x40:
        case 0x41:
        case 0x42:
        case 0x43:
            return d->pci[a - 0x14];
        case 0x3d:
            return PCI_INTA;
        case 0x3e:
            return 3;
        case 0x3f:
            return 1;
        default:
            return d->pci[a];
    }
}
static void
nv3_pci_write(int func, int a, int len, uint8_t v, void *p)
{
    nv3_t *d = p;
    (void) len;
    if (func)
        return;
    switch (a) {
        case 0x40:
        case 0x41:
        case 0x42:
        case 0x43:
            d->pci[a - 0x14] = v;
            return;
        case 4:
            d->pci[a] = v & 0x27;
            break;
        case 0x13:
            d->bar[0] = (uint32_t) v << 24;
            break;
        case 0x17:
            d->bar[1] = (uint32_t) v << 24;
            break;
        case 0x30:
            d->pci[a] = v & 1;
            break;
        case 0x31:
            d->pci[a] = v & 0x80;
            break;
        case 0x32:
        case 0x33:
        case 0x3c:
            d->pci[a] = v;
            break;
        default:
            return;
    }
    nv3_mappings(d);
}
/* The packed-pixel modes use a contiguous span when SVGA does not remap, repeat, or split rows. */
static uint32_t
nv3_scanout_size(const svga_t *s, uint32_t offset)
{
    const int packed16 = s->render == svga_render_15bpp_highres || s->render == svga_render_16bpp_highres;
    if ((!packed16 && s->render != svga_render_32bpp_highres) || s->remap_required ||
        s->rowcount || s->interlace || s->linedbl || s->split < s->dispend ||
        (s->crtc[0x17] & 4) || s->hdisp <= 0 || s->dispend <= 0)
        return 0;

    const uint32_t pitch = s->rowoffset << ((s->adv_flags & FLAG_NO_SHIFT3) ? 0 : 3);
    // Include the SVGA renderer's final pixel group and the maximum latched pel panning.
    const uint32_t width = s->hdisp + 16;
    const uint32_t row_bytes = packed16 ? ((width & ~7u) + 8) * 2 : (width + 1) * 4;
    const uint64_t size = (uint64_t) (s->dispend - 1) * pitch + row_bytes;
    return offset + size <= (uint64_t) s->vram_display_mask + 1u ? (uint32_t) size : 0;
}

static void
nv3_vblank(svga_t *s)
{
    nv3_t *d = s->priv;
    uint32_t offset = s->memaddr_latch + s->hblank_sub;
    if (!(s->adv_flags & FLAG_NO_SHIFT3))
        offset <<= 2;
    d->scanout_offset = offset & s->vram_display_mask;
    d->scanout_size = nv3_scanout_size(s, d->scanout_offset);
    nv3_card_vblank(d->card, d->scanout_offset, d->scanout_size);
    s->fullchange = s->monitor->mon_changeframecount;
}

static void
nv3_vsync(svga_t *s)
{
    nv3_t *d = s->priv;
    const uint32_t offset = s->memaddr & s->vram_display_mask;
    const uint32_t size = nv3_scanout_size(s, offset);
    // The guest can flip in response to vblank, before SVGA latches the next display start.
    if (size != d->scanout_size || (size && offset != d->scanout_offset))
        nv3_card_synchronize_scanout(d->card, offset, size);
}
static void *
nv3_init(const device_t *info)
{
    nv3_t           *d    = calloc(1, sizeof(*d));
    const uint32_t   size = (info->local ? 8 : 4) << 20;
    const nv3_host_t host = {
        .priv = d, .interrupt = host_irq, .time_ns = host_time, .port_read = host_port_read, .port_write = host_port_write, .config_read = host_config_read, .config_write = host_config_write, .system_read = host_system_read, .system_read_block = host_system_read_block, .system_write = host_system_write, .rom_read = host_rom, .display_changed = host_display, .schedule = host_schedule
    };
    d->zx        = info->local;
    d->agp       = !!(info->flags & DEVICE_AGP);
    d->trace     = getenv("NV3_TRACE") != NULL;
    d->last_tsc  = tsc;
    d->pci[4]    = 3;
    d->pci[0x30] = 1;
    d->pci[0x32] = 0xc;
    rom_init(&d->rom, d->agp ? CT6730_ROM : d->zx ? NV3T_ROM
                                                  : NV3_ROM,
             0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    svga_init(info, &d->svga, d, size, nv3_recalc, nv3_in, nv3_out, nv3_cursor, NULL);

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &nv3_pci_timing);
    d->svga.vblank_start = nv3_vblank;
    d->svga.vsync_callback = nv3_vsync;
    timer_add(&d->alarm, nv3_alarm, d, 0);
    pci_add_card(d->agp ? PCI_ADD_AGP : PCI_ADD_NORMAL, nv3_pci_read, nv3_pci_write, d, &d->slot);
    d->card = nv3_card_create(&host, d->zx, d->svga.vram, size, device_get_config_int("gpu"));
    memcpy(&d->pci[0x2c], &d->rom.rom[0x54], 4);
    mem_mapping_set_handler(&d->svga.mapping, nv3_vga_readb, nv3_vga_readw, nv3_vga_readl,
                            nv3_vga_writeb, nv3_vga_writew, nv3_vga_writel);
    mem_mapping_set_p(&d->svga.mapping, d);
    mem_mapping_add(&d->mmio, 0, 0, nv3_mmio_readb, nv3_mmio_readw, nv3_mmio_readl,
                    nv3_mmio_writeb, nv3_mmio_writew, nv3_mmio_writel, NULL, MEM_MAPPING_EXTERNAL, d);
    mem_mapping_add(&d->linear, 0, 0, nv3_linear_readb, nv3_linear_readw, nv3_linear_readl,
                    nv3_linear_writeb, nv3_linear_writew, nv3_linear_writel, NULL, MEM_MAPPING_EXTERNAL, d);
    nv3_mappings(d);
    return d;
}
static void
nv3_close(void *p)
{
    nv3_t *d = p;
    if (d->trace) {
        const uint32_t regs[] = { 0x2100, 0x2140, 0x3280, 0x3284, 0x3210, 0x3270, 0x3240, 0x400100, 0x400104, 0x400140, 0x400190, 0x400194, 0x400508, 0x400684, 0x4006a4, 0x401100 };
        for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
            pclog("NV3 FINAL %06x=%08x\n", regs[i], nv3_card_read(d->card, 0, regs[i], 4));
        pclog("NV3 STATE bpp=%d pitch=%d rowcount=%d start=%08x split=%x hdisp=%d dispend=%d remap=%d cr17=%02x\n",
              d->svga.bpp, d->svga.rowoffset * 8, d->svga.rowcount, d->svga.memaddr_latch,
              d->svga.split, d->svga.hdisp, d->svga.dispend, d->svga.remap_required, d->svga.crtc[0x17]);
        for (int i = 0; i < 4; i++)
            pclog("NV3 SURFACE %d offset=%08x pitch=%08x format=%08x\n", i,
                  nv3_card_read(d->card, 0, 0x400630 + i * 4, 4), nv3_card_read(d->card, 0, 0x400650 + i * 4, 4),
                  nv3_card_read(d->card, 0, 0x4006a8, 4));
    }
    const char *dump_path = getenv("NV3_VRAM_DUMP");
    if (dump_path) {
        FILE *fp = fopen(dump_path, "wb");
        if (fp) {
            nv3_card_synchronize(d->card);
            fwrite(d->svga.vram, 1, d->svga.vram_mask + 1u, fp);
            fclose(fp);
        }
    }
    timer_disable(&d->alarm);
    nv3_card_destroy(d->card);
    svga_close(&d->svga);
    free(d);
}
static int
nv3_available(void)
{
    return rom_present(NV3_ROM);
}
static int
nv3t_available(void)
{
    return rom_present(NV3T_ROM);
}
static int
nv3_ct6730_available(void)
{
    return rom_present(CT6730_ROM);
}

static void
nv3_speed(void *p)
{
    nv3_t *d = p;
    host_time(d);
    svga_recalctimings(&d->svga);
}
static void
nv3_redraw(void *p)
{
    nv3_t *d           = p;
    d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}
static const device_config_t nv3_config[] = {
    { .name = "gpu", .description = "Draw 3D on the host GPU", .type = CONFIG_BINARY, .default_int = 1 },
    { .name = "", .description = "", .type = CONFIG_END }
};
const device_t nv3_pci_device = {
    .name = "NVIDIA RIVA 128 PCI (Gfx3D)", .internal_name = "nv3_pci", .flags = DEVICE_PCI, .init = nv3_init, .close = nv3_close, .available = nv3_available, .speed_changed = nv3_speed, .force_redraw = nv3_redraw, .config = nv3_config
};
const device_t nv3t_pci_device = {
    .name = "NVIDIA RIVA 128ZX PCI (Gfx3D)", .internal_name = "nv3t_pci", .flags = DEVICE_PCI, .local = 1, .init = nv3_init, .close = nv3_close, .available = nv3t_available, .speed_changed = nv3_speed, .force_redraw = nv3_redraw, .config = nv3_config
};

const device_t nv3_ct6730_device = {
    .name = "Creative Graphics Blaster RIVA 128ZX (CT6730)", .internal_name = "nv3_ct6730", .flags = DEVICE_AGP, .local = 1, .init = nv3_init, .close = nv3_close, .available = nv3_ct6730_available, .speed_changed = nv3_speed, .force_redraw = nv3_redraw, .config = nv3_config
};
