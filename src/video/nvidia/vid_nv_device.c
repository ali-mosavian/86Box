/*
 * 86Box NVIDIA NV4 to NV15 boards: device glue, BARs and recorded inputs.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#include "cpu.h"
#include "vid_nv.h"

#define NV4_ROM "roms/video/nvidia/nv4/creative-tnt-agp.rom"
#define NV5_ROM "roms/video/nvidia/nv5/asus-v3800-ultra.rom"
#define NV10_ROM "roms/video/nvidia/nv10/asus-v6600-sdram.rom"
#define NV15_ROM "roms/video/nvidia/nv15/asus-v7700-tvr.rom"

static const nv_board_t nv4_boards[] = {
    [NV4_CT6710] = { NV4_ROM, 0x8000, 0x1000000, 0x1000000, 0x0020, 0x04, 0, 0x00044000, 0x17, 0x00fffff0, 4 },
    [NV5_V3800_ULTRA] = { NV5_ROM, 0x10000, 0x2000000, 0x2000000, 0x0029, 0x11, 1, 0x00114000, 0x14, 0x01fffff0, 5 },
    [NV10_V6600] = { NV10_ROM, 0x10000, 0x2000000, 0x8000000, 0x0100, 0x10, 1, 0x01000010, 0x1c, 0x07fffff0, 0x10 },
    [NV15_V7700_TVR] = { NV15_ROM, 0x10000, 0x2000000, 0x8000000, 0x0150, 0xa3, 1, 0x015000a3, 0x1c, 0x07fffff0, 0x15 }
};

static video_timings_t nv4_timings = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2,
                                      .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

static uint8_t
nv4_bar0_readb(uint32_t addr, void *priv)
{
    nv_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    const uint8_t value = nv_mmio_read_register(d, offset);
    if (d->trace_bus)
        always_log("NV MMIO R BAR0 off=%08x size=1 value=%02x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 0, offset, 1, value);
    return value;
}

static uint32_t
nv4_bar0_readl(uint32_t addr, void *priv)
{
    nv_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    // The byte-addressed mirrors and unaligned accesses retain lane semantics.
    uint32_t value = 0;
    if ((offset & 3) || offset - 0x300000u < d->board->rom_size ||
        offset - NV4_PRAMIN_BASE < NV4_PRAMIN_SIZE || nv_vga_alias(offset) || nv_vga_alias(offset + 3)) {
        for (unsigned i = 0; i < 4; i++)
            value |= (uint32_t) nv_mmio_read_register(d, offset + i) << (8 * i);
    } else
        value = nv_mmio_read(d, offset, 4);
    if (d->trace_bus)
        always_log("NV MMIO R BAR0 off=%08x size=4 value=%08x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 0, offset, 4, value);
    return value;
}

static void
nv4_bar0_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=1 value=%02x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, 1, value);
    if (offset >= NV4_PRAMIN_BASE && offset < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE) {
        nv_pfb_vram_writeb(d, nv_ramin_address(d, offset - NV4_PRAMIN_BASE), value);
        return;
    }
    const uint16_t port = nv_vga_alias(offset);
    if (port)
        nv_vga_out(port, value, d);
}

static void
nv4_bar0_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace)
        pclog("NV4 BAR0 WRITE %08x %08x\n", offset, value);
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=4 value=%08x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, 4, value);
    nv_mmio_write(d, offset, value);
}

static uint8_t
nv4_bar1_readb(uint32_t addr, void *priv)
{
    nv_t *d = priv;
    const uint32_t bar_offset = addr - d->bar[1];
    const uint32_t offset = nv_pfb_aperture_address(d, bar_offset);
    nv10_raster_gpu_flush_read(d->raster_gpu, offset, 1);
    const uint8_t value = d->svga.vram[offset];
    if (d->trace_bus)
        always_log("NV MMIO R BAR1 off=%08x size=1 value=%02x\n", bar_offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR1, 0, bar_offset, 1, value);
    return value;
}

static void
nv4_bar1_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv_t *d = priv;
    const uint32_t bar_offset = addr - d->bar[1];
    const uint32_t offset = nv_pfb_aperture_address(d, bar_offset);
    if (d->trace_bus)
        always_log("NV MMIO W BAR1 off=%08x size=1 value=%02x\n", bar_offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR1, 1, bar_offset, 1, value);
    nv10_raster_gpu_flush_read(d->raster_gpu, offset, 1);
    nv_pfb_vram_writeb(d, offset, value);
    if (d->raster_gpu_defer)
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
}

/* Every host-side input recorded with NV_TRACE_RECORD enters through these. */
enum {
    NV4_EVENT_DMA,
    NV4_EVENT_PTIMER,
    NV4_EVENT_GRAPH,
    NV4_EVENT_VBLANK
};

static uint8_t
nv4_port_in(uint16_t port, void *priv)
{
    nv_t *d = priv;
    const uint8_t value = nv_vga_in(port, d);
    nv_trace_access(d->inputs, NV_TRACE_PORT, 0, port, 1, value);
    return value;
}

static void
nv4_port_out(uint16_t port, uint8_t value, void *priv)
{
    nv_t *d = priv;
    nv_trace_access(d->inputs, NV_TRACE_PORT, 1, port, 1, value);
    nv_vga_out(port, value, d);
}

static uint8_t
nv4_config_read(int func, int addr, int len, void *priv)
{
    nv_t *d = priv;
    const uint8_t value = nv_pci_read(func, addr, len, d);
    nv_trace_access(d->inputs, NV_TRACE_PCI, 0, ((uint32_t) func << 8) | addr, 1, value);
    return value;
}

static void
nv4_config_write(int func, int addr, int len, uint8_t value, void *priv)
{
    nv_t *d = priv;
    nv_trace_access(d->inputs, NV_TRACE_PCI, 1, ((uint32_t) func << 8) | addr, 1, value);
    nv_pci_write(func, addr, len, value, d);
}

static uint8_t
nv4_vga_readb(uint32_t addr, void *priv)
{
    svga_t *s = priv;
    const uint8_t value = s->read(addr, s);
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 1, value);
    return value;
}

static uint16_t
nv4_vga_readw(uint32_t addr, void *priv)
{
    svga_t *s = priv;
    const uint16_t value = s->readw(addr, s);
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 2, value);
    return value;
}

static uint32_t
nv4_vga_readl(uint32_t addr, void *priv)
{
    svga_t *s = priv;
    const uint32_t value = s->readl(addr, s);
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 4, value);
    return value;
}

static void
nv4_vga_writeb(uint32_t addr, uint8_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 1, value);
    s->write(addr, value, s);
}

static void
nv4_vga_writew(uint32_t addr, uint16_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 2, value);
    s->writew(addr, value, s);
}

static void
nv4_vga_writel(uint32_t addr, uint32_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 4, value);
    s->writel(addr, value, s);
}

static void
nv4_dma_timer(void *priv)
{
    nv_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_DMA);
    nv_pfifo_dma_start(d);
}

static void
nv4_ptimer_timer(void *priv)
{
    nv_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_PTIMER);
    nv_ptimer_fire(d);
}

static void
nv4_graph_timer(void *priv)
{
    nv_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_GRAPH);
    nv_pgraph_finish_work(d);
}

static void
nv4_vblank_event(svga_t *s)
{
    nv_trace_event(((nv_t *) s->priv)->inputs, NV4_EVENT_VBLANK);
    nv_pcrtc_vblank(s);
}

/* Replay side: inputs go to the same handlers the recording saw. */
static uint32_t
nv4_replay_read(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size)
{
    nv_t *d = priv;
    svga_t *s = &d->svga;
    switch (space) {
        case NV_TRACE_BAR0: return size == 4 ? nv4_bar0_readl(d->bar[0] + addr, d) : nv4_bar0_readb(d->bar[0] + addr, d);
        case NV_TRACE_BAR1: return nv4_bar1_readb(d->bar[1] + addr, d);
        case NV_TRACE_PORT: return nv_vga_in(addr, d);
        case NV_TRACE_PCI: return nv_pci_read(addr >> 8, addr & 0xff, 1, d);
        case NV_TRACE_VGA: return size == 4 ? s->readl(addr, s) : size == 2 ? s->readw(addr, s) : s->read(addr, s);
    }
    return 0;
}

static void
nv4_replay_write(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size, uint32_t value)
{
    nv_t *d = priv;
    svga_t *s = &d->svga;
    switch (space) {
        case NV_TRACE_BAR0:
            if (size == 4)
                nv4_bar0_writel(d->bar[0] + addr, value, d);
            else
                nv4_bar0_writeb(d->bar[0] + addr, value, d);
            break;
        case NV_TRACE_BAR1: nv4_bar1_writeb(d->bar[1] + addr, value, d); break;
        case NV_TRACE_PORT: nv_vga_out(addr, value, d); break;
        case NV_TRACE_PCI: nv_pci_write(addr >> 8, addr & 0xff, 1, value, d); break;
        case NV_TRACE_VGA:
            if (size == 4)
                s->writel(addr, value, s);
            else if (size == 2)
                s->writew(addr, value, s);
            else
                s->write(addr, value, s);
            break;
    }
}

/* Runs a handler as the timer queue does: the timer is idle while it runs. */
static void
nv4_replay_event(void *priv, unsigned id)
{
    nv_t *d = priv;
    switch (id) {
        case NV4_EVENT_DMA:
            timer_disable(&d->fifo.dma_timer);
            nv_pfifo_dma_start(d);
            break;
        case NV4_EVENT_PTIMER:
            timer_disable(&d->ptimer_event);
            nv_ptimer_fire(d);
            break;
        case NV4_EVENT_GRAPH:
            timer_disable(&d->graph_event);
            nv_pgraph_finish_work(d);
            break;
        case NV4_EVENT_VBLANK: nv_pcrtc_vblank(&d->svga); break;
    }
}

static void
nv4_replay_flush(void *priv)
{
    nv10_pgraph_flush_raster(priv);
}

void
nv_device_update_mappings(nv_t *d)
{
    const int powered = !d->pci[NV10_PCI_PM_CONTROL];
    const int memory = powered && (d->pci[4] & PCI_COMMAND_MEM);
    if (memory)
        mem_mapping_enable(&d->svga.mapping);
    else
        mem_mapping_disable(&d->svga.mapping);
    mem_mapping_t *maps[] = { &d->mmio, &d->linear };
    const uint32_t sizes[] = { NV4_APERTURE_SIZE, d->board->bar1_size };
    for (unsigned i = 0; i < 2; i++) {
        if (memory && d->bar[i])
            mem_mapping_set_addr(maps[i], d->bar[i], sizes[i]);
        else
            mem_mapping_disable(maps[i]);
    }

    const uint32_t rom_base = ((uint32_t) d->pci[0x33] << 24) |
                              ((uint32_t) d->pci[0x32] << 16) |
                              ((uint32_t) d->pci[0x31] << 8);
    if (memory && (d->pci[0x30] & 1) && rom_base)
        mem_mapping_set_addr(&d->rom.mapping, rom_base, d->board->rom_size);
    else
        mem_mapping_disable(&d->rom.mapping);

    io_removehandler(0x3b0, 0x30, nv4_port_in, NULL, NULL, nv4_port_out, NULL, NULL, d);
    if (powered && (d->pci[4] & PCI_COMMAND_IO))
        io_sethandler(0x3b0, 0x30, nv4_port_in, NULL, NULL, nv4_port_out, NULL, NULL, d);
}

static void *
nv4_init(const device_t *info)
{
    nv_t *d = calloc(1, sizeof(*d));
    const nv_board_t *board = &nv4_boards[info->local];
    if (!d)
        return NULL;
    d->board = board;
    if (board->chipset >= 0x10) {
        const unsigned blocks = board->vram_size / NV10_TILE_BLOCK;
        d->fb_map.blocks = malloc(2 * blocks * sizeof(*d->fb_map.blocks));
        if (!d->fb_map.blocks) {
            free(d);
            return NULL;
        }
        d->graph_map.blocks = d->fb_map.blocks + blocks;
    }
    d->fifo.channel_mask = board->chipset >= 0x10 ? 31 : 15;
    if (board->chipset >= 0x10)
        d->fifo.dma_ctl = NV4_PFIFO_DMA_CTL_VALID;
    if (rom_init(&d->rom, board->rom, 0xc0000, board->rom_size, board->rom_size - 1, 0,
                 MEM_MAPPING_EXTERNAL) < 0) {
        free(d->fb_map.blocks);
        free(d);
        return NULL;
    }

    const char *trace = getenv("NV4_TRACE");
    d->trace_errors = trace != NULL;
    d->trace = trace && strcmp(trace, "errors");
    d->trace_bus = getenv("BOX_VIDEO_TRACE") != NULL;
    d->ptimer_tsc = tsc;
    d->pci[0x00] = 0xde;
    d->pci[0x01] = 0x10;
    d->pci[0x02] = board->pci_device & 0xff;
    d->pci[0x03] = board->pci_device >> 8;
    d->pci[0x04] = PCI_COMMAND_IO | PCI_COMMAND_MEM;
    d->pci[0x08] = board->pci_revision;
    d->pci[0x0b] = 3;
    d->pci[0x14] = 8;
    for (unsigned i = 0; i < 4; i++)
        d->pci[0x2c + i] = d->rom.rom[0x54 + i];
    d->pci[0x30] = 1;
    d->pci[0x32] = 0x0c;
    d->pci[0x3d] = PCI_INTA;
    if (board->chipset >= 0x10) {
        d->pci[0x06] = 0xb0;
        d->pci[0x07] = 0x02;
        d->pci[0x34] = NV10_PCI_PM_CAP;
        d->pci[NV10_PCI_PM_CAP] = 0x01;
        d->pci[NV10_PCI_PM_CAP + 1] = NV10_PCI_AGP_CAP;
        d->pci[NV10_PCI_PM_CAP + 2] = 0x01;
        d->pci[NV10_PCI_AGP_CAP] = 0x02;
        d->pci[NV10_PCI_AGP_CAP + 2] = 0x20;
        d->pci[NV10_PCI_AGP_CAP + 4] = 0x17;
        d->pci[NV10_PCI_AGP_CAP + 7] = 0x1f;
    }

    d->ddc_gpio = i2c_gpio_init("ddc_nv4");
    d->ddc = ddc_init(i2c_gpio_get_bus(d->ddc_gpio));
    if (board->secondary_ddc)
        d->secondary_ddc_gpio = i2c_gpio_init("ddc_nv5_secondary");
    svga_init(info, &d->svga, d, board->vram_size, nv_vga_recalc, nv4_port_in, nv4_port_out,
              board->chipset >= 0x10 ? nv10_cursor_draw : NULL,
              board->chipset >= 0x10 ? nv10_pvideo_draw : NULL);
    const nv_trace_device_t inputs = {
        .priv      = d,
        .board     = ((uint32_t) board->chipset << 16) | board->pci_device,
        .read      = nv4_replay_read,
        .write     = nv4_replay_write,
        .event     = nv4_replay_event,
        .flush     = nv4_replay_flush,
        .vram      = d->svga.vram,
        .vram_size = d->svga.vram_mask + 1
    };
    d->inputs = nv_trace_open(&inputs);
    if (d->inputs)
        mem_mapping_set_handler(&d->svga.mapping, nv4_vga_readb, nv4_vga_readw, nv4_vga_readl, nv4_vga_writeb,
                                nv4_vga_writew, nv4_vga_writel);
    if (board->chipset >= 0x10) {
        nv10_pvideo_reset(d);
        const int sdl3 = board->chipset >= 0x15;
        const char *backend = getenv("NV15_GFX3D");
        /* Recordings and replays draw in software, which is deterministic. */
        if (!d->inputs && (sdl3 ? !backend || strcmp(backend, "software") : getenv("NV10_OPENGL") != NULL)) {
            d->raster_gpu = nv10_raster_gpu_create(sdl3);
            d->raster_gpu_defer = d->raster_gpu && (sdl3 || getenv("NV10_OPENGL_DEFER"));
            if (d->raster_gpu_defer)
                d->svga.display_start_latched = nv10_pcrtc_sync_scanout;
        }
    }
    d->svga.vblank_start = nv4_vblank_event;
    timer_add(&d->fifo.dma_timer, nv4_dma_timer, d, 0);
    timer_add(&d->ptimer_event, nv4_ptimer_timer, d, 0);
    timer_add(&d->graph_event, nv4_graph_timer, d, 0);
    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &nv4_timings);
    mem_mapping_add(&d->mmio, 0, 0, nv4_bar0_readb, NULL, nv4_bar0_readl, nv4_bar0_writeb, NULL, nv4_bar0_writel,
                    NULL, MEM_MAPPING_EXTERNAL, d);
    mem_mapping_add(&d->linear, 0, 0, nv4_bar1_readb, NULL, NULL, nv4_bar1_writeb, NULL, NULL,
                    NULL, MEM_MAPPING_EXTERNAL, d);
    pci_add_card(PCI_ADD_AGP, nv4_config_read, nv4_config_write, d, &d->slot);
    nv_device_update_mappings(d);
    if (nv_trace_replaying(d->inputs))
        exit(nv_trace_replay(d->inputs) ? EXIT_FAILURE : EXIT_SUCCESS);
    return d;
}

static void
nv4_close(void *priv)
{
    nv_t *d = priv;
    nv_trace_close(d->inputs);
    pci_clear_irq(d->slot, PCI_INTA, &d->irq);
    timer_disable(&d->fifo.dma_timer);
    timer_disable(&d->ptimer_event);
    timer_disable(&d->graph_event);
    ddc_close(d->ddc);
    if (d->secondary_ddc_gpio)
        i2c_gpio_close(d->secondary_ddc_gpio);
    i2c_gpio_close(d->ddc_gpio);
    nv10_raster_batch_destroy(d->raster_batch);
    nv10_raster_gpu_destroy(d->raster_gpu);
    svga_close(&d->svga);
    free(d->rom.rom);
    free(d->fb_map.blocks);
    free(d);
}

static int
nv4_available(void)
{
    return rom_present(NV4_ROM);
}

static int
nv5_available(void)
{
    return rom_present(NV5_ROM);
}

static int
nv10_available(void)
{
    return rom_present(NV10_ROM);
}

static int
nv15_available(void)
{
    return rom_present(NV15_ROM);
}

static void
nv4_speed_changed(void *priv)
{
    nv_t *d = priv;
    nv_ptimer_update(d);
    nv_ptimer_schedule(d);
    svga_recalctimings(&d->svga);
}

static void
nv4_redraw(void *priv)
{
    nv_t *d = priv;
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

const device_t nv5_asus_v3800_ultra_device = {
    .name = "ASUS AGP-V3800 Ultra Deluxe (RIVA TNT2 Ultra)",
    .internal_name = "nv5_asus_v3800_ultra",
    .flags = DEVICE_AGP,
    .local = NV5_V3800_ULTRA,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv5_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};

const device_t nv10_asus_v6600_device = {
    .name = "ASUS AGP-V6600 SDRAM (GeForce 256)",
    .internal_name = "nv10_asus_v6600",
    .flags = DEVICE_AGP,
    .local = NV10_V6600,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv10_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};

const device_t nv15_asus_v7700_tvr_device = {
    .name = "ASUS AGP-V7700/32M TVR (GeForce2 GTS)",
    .internal_name = "nv15_asus_v7700_tvr",
    .flags = DEVICE_AGP,
    .local = NV15_V7700_TVR,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv15_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};
