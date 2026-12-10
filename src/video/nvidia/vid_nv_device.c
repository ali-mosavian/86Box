/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 device: init, BARs and recorded inputs.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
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

/* A wider access on handlers that take bytes: its bytes in address order, as mem.c splits it. */
static uint32_t
nv_bus_read_bytes(uint8_t (*readb)(uint32_t addr, void *priv), uint32_t addr, unsigned size, void *priv)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < size; i++)
        value |= (uint32_t) readb(addr + i, priv) << (8 * i);
    return value;
}

static void
nv_bus_write_bytes(void (*writeb)(uint32_t addr, uint8_t value, void *priv), uint32_t addr, uint32_t value,
                   unsigned size, void *priv)
{
    for (unsigned i = 0; i < size; i++)
        writeb(addr + i, (uint8_t) (value >> (8 * i)), priv);
}

/* A host access looks at VRAM or the engines, or changes them, once the stream data PGRAPH holds is drawn; a write
   to a channel's FIFO only queues a method, which settles it if it must. */
static void
nv4_bar_settle(nv_t *d, uint32_t offset, int fifo_write)
{
    if (!fifo_write || offset < NV4_PFIFO_USER_BASE || offset > NV4_PFIFO_USER_END)
        nv_pgraph_settle(d);
    if (d->chip->engines->service)
        d->chip->engines->service(d);
}

static uint8_t
nv4_bar0_readb(uint32_t addr, void *priv)
{
    nv_t          *d      = priv;
    const uint32_t offset = addr - d->bar[0];
    nv4_bar_settle(d, offset, 0);
    const uint8_t value = nv_mmio_read_register(d, offset);
    if (d->trace_bus)
        always_log("NV MMIO R BAR0 off=%08x size=1 value=%02x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 0, offset, 1, value);
    return value;
}

static uint32_t
nv4_bar0_readl(uint32_t addr, void *priv)
{
    nv_t          *d      = priv;
    const uint32_t offset = addr - d->bar[0];
    nv4_bar_settle(d, offset, 0);
    // The byte-addressed mirrors and unaligned accesses retain lane semantics.
    uint32_t value = 0;
    if ((offset & 3) || nv_mmio_bytewise(d, offset) || nv_mmio_bytewise(d, offset + 3)) {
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
    nv_t          *d      = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=1 value=%02x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, 1, value);
    nv4_bar_settle(d, offset, 1);
    if (offset >= NV4_PRAMIN_BASE && offset < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE) {
        nv_pfb_vram_writeb(d, nv_ramin_address(d, offset - NV4_PRAMIN_BASE), value);
        return;
    }
    nv_mmio_write_byte(d, offset, value);
}

static void
nv4_bar0_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv_t          *d      = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace)
        pclog("NV4 BAR0 WRITE %08x %08x\n", offset, value);
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=4 value=%08x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, 4, value);
    nv4_bar_settle(d, offset, 1);
    nv_mmio_write(d, offset, value);
}

/* BAR0 of a chip whose registers take byte and word accesses, each its size, at an offset. */
uint32_t
nv_bar0_read(nv_t *d, uint32_t offset, unsigned size)
{
    nv4_bar_settle(d, offset, 0);
    const uint32_t value = nv_mmio_read_lanes(d, offset, size);
    if (d->trace_bus)
        always_log("NV MMIO R BAR0 off=%08x size=%u value=%08x\n", offset, size, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 0, offset, size, value);
    return value;
}

void
nv_bar0_write(nv_t *d, uint32_t offset, uint32_t value, unsigned size)
{
    if (d->trace)
        pclog("NV4 BAR0 WRITE %08x %08x size %u\n", offset, value, size);
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=%u value=%08x\n", offset, size, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, size, value);
    nv4_bar_settle(d, offset, 1);
    nv_mmio_write_lanes(d, offset, value, size);
}

static uint32_t
nv_bar0_read_lanes(nv_t *d, uint32_t addr, unsigned size)
{
    return nv_bar0_read(d, addr - d->bar[0], size);
}

static void
nv_bar0_write_lanes(nv_t *d, uint32_t addr, uint32_t value, unsigned size)
{
    nv_bar0_write(d, addr - d->bar[0], value, size);
}

static uint8_t
nv_bar0_lanes_readb(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 1);
    return nv_bar0_read_lanes(priv, addr, 1);
}

static uint16_t
nv_bar0_lanes_readw(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 2);
    return nv_bar0_read_lanes(priv, addr, 2);
}

static uint32_t
nv_bar0_lanes_readl(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 4);
    return nv_bar0_read_lanes(priv, addr, 4);
}

static void
nv_bar0_lanes_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv_bus_wait(priv, 1, 1);
    nv_bar0_write_lanes(priv, addr, value, 1);
}

static void
nv_bar0_lanes_writew(uint32_t addr, uint16_t value, void *priv)
{
    nv_bus_wait(priv, 1, 2);
    nv_bar0_write_lanes(priv, addr, value, 2);
}

static void
nv_bar0_lanes_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv_bus_wait(priv, 1, 4);
    nv_bar0_write_lanes(priv, addr, value, 4);
}

/* The VRAM byte at a BAR1 offset: the aperture, or instance memory from bar1_ramin on. */
static uint32_t
nv_bar1_address(const nv_t *d, uint32_t bar_offset)
{
    const uint32_t ramin = d->chip->bar1_ramin;
    if (ramin && bar_offset >= ramin)
        return nv_ramin_address(d, (bar_offset - ramin) & d->svga.vram_mask);
    return nv_pfb_aperture_address(d, bar_offset);
}

uint8_t
nv_bar1_read(nv_t *d, uint32_t bar_offset)
{
    const uint32_t offset = nv_bar1_address(d, bar_offset);
    nv_pgraph_settle(d);
    nv_gfx3d_cpu_access(d, offset, 1);
    return d->svga.vram[offset];
}

void
nv_bar1_write(nv_t *d, uint32_t bar_offset, uint8_t value)
{
    const uint32_t offset = nv_bar1_address(d, bar_offset);
    nv_pgraph_settle(d);
    if (nv_pfb_write_protected(d, offset))
        return;
    nv_gfx3d_cpu_access(d, offset, 1);
    nv_pfb_vram_writeb(d, offset, value);
    nv_gfx3d_cpu_written(d, offset, 1);
}

static uint8_t
nv4_bar1_readb(uint32_t addr, void *priv)
{
    nv_t          *d          = priv;
    const uint32_t bar_offset = addr - d->bar[1];
    const uint8_t  value      = nv_bar1_read(d, bar_offset);
    if (d->trace_bus)
        always_log("NV MMIO R BAR1 off=%08x size=1 value=%02x\n", bar_offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR1, 0, bar_offset, 1, value);
    return value;
}

static void
nv4_bar1_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv_t          *d          = priv;
    const uint32_t bar_offset = addr - d->bar[1];
    if (d->trace_bus)
        always_log("NV MMIO W BAR1 off=%08x size=1 value=%02x\n", bar_offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR1, 1, bar_offset, 1, value);
    nv_bar1_write(d, bar_offset, value);
}

/* The mappings of BAR0 (registers of chips that take whole registers) and BAR1: each access waits for the bus once. */
static uint8_t
nv4_bar0_bus_readb(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 1);
    return nv4_bar0_readb(addr, priv);
}

static uint16_t
nv4_bar0_bus_readw(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 2);
    return (uint16_t) nv_bus_read_bytes(nv4_bar0_readb, addr, 2, priv);
}

static uint32_t
nv4_bar0_bus_readl(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 4);
    return nv4_bar0_readl(addr, priv);
}

static void
nv4_bar0_bus_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv_bus_wait(priv, 1, 1);
    nv4_bar0_writeb(addr, value, priv);
}

static void
nv4_bar0_bus_writew(uint32_t addr, uint16_t value, void *priv)
{
    nv_bus_wait(priv, 1, 2);
    nv_bus_write_bytes(nv4_bar0_writeb, addr, value, 2, priv);
}

static void
nv4_bar0_bus_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv_bus_wait(priv, 1, 4);
    nv4_bar0_writel(addr, value, priv);
}

static uint8_t
nv4_bar1_bus_readb(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 1);
    return nv4_bar1_readb(addr, priv);
}

static uint16_t
nv4_bar1_bus_readw(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 2);
    return (uint16_t) nv_bus_read_bytes(nv4_bar1_readb, addr, 2, priv);
}

static uint32_t
nv4_bar1_bus_readl(uint32_t addr, void *priv)
{
    nv_bus_wait(priv, 0, 4);
    return nv_bus_read_bytes(nv4_bar1_readb, addr, 4, priv);
}

static void
nv4_bar1_bus_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv_bus_wait(priv, 1, 1);
    nv4_bar1_writeb(addr, value, priv);
}

static void
nv4_bar1_bus_writew(uint32_t addr, uint16_t value, void *priv)
{
    nv_bus_wait(priv, 1, 2);
    nv_bus_write_bytes(nv4_bar1_writeb, addr, value, 2, priv);
}

static void
nv4_bar1_bus_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv_bus_wait(priv, 1, 4);
    nv_bus_write_bytes(nv4_bar1_writeb, addr, value, 4, priv);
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
    nv_t         *d     = priv;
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
    nv_t         *d     = priv;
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
    svga_t       *s     = priv;
    const uint8_t value = s->read(addr, s);
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 1, value);
    return value;
}

static uint16_t
nv4_vga_readw(uint32_t addr, void *priv)
{
    svga_t        *s     = priv;
    const uint16_t value = s->readw(addr, s);
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 2, value);
    return value;
}

static uint32_t
nv4_vga_readl(uint32_t addr, void *priv)
{
    svga_t        *s     = priv;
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

/* CR1C bit 7 (vga_ramin_window chips): the window's writes in A0000h-AFFFFh go to instance memory at their window
   offset, as Bochs's GeForce model (geforce.cc, mem_write) has it; the board ROM's POST copies its image to PRAMIN 0
   this way for the ROM shadow. The rest of the window, and every read, take the usual path. */
static int
nv_vga_ramin_window(const nv_t *d)
{
    return d->chip->vga_ramin_window && (d->svga.crtc[0x1c] & NV4_CR1C_RAMIN_WINDOW);
}

static void
nv_vga_ramin_write(nv_t *d, uint32_t addr, uint32_t value, unsigned size)
{
    svga_t *s = &d->svga;
    for (unsigned i = 0; i < size; i++, addr++, value >>= 8) {
        if (addr - 0xa0000u < 0x10000u)
            nv_pfb_vram_writeb(d, nv_ramin_address(d, addr & 0xffff), value);
        else
            s->write(addr, value, s);
    }
}

static void
nv4_vga_ramin_writeb(uint32_t addr, uint8_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 1, value);
    nv_vga_ramin_write(s->priv, addr, value, 1);
}

static void
nv4_vga_ramin_writew(uint32_t addr, uint16_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 2, value);
    nv_vga_ramin_write(s->priv, addr, value, 2);
}

static void
nv4_vga_ramin_writel(uint32_t addr, uint32_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 4, value);
    nv_vga_ramin_write(s->priv, addr, value, 4);
}

/* The A0000h window's handlers: the svga core's, the recorder's around them while inputs are recorded, and the
   instance memory writes above while CR1C bit 7 asks for them. */
void
nv_device_update_vga_window(nv_t *d)
{
    svga_t   *s     = &d->svga;
    const int trace = d->inputs != NULL;
    const int ramin = nv_vga_ramin_window(d);
    mem_mapping_set_handler(&s->mapping, trace ? nv4_vga_readb : s->read, trace ? nv4_vga_readw : s->readw,
                            trace ? nv4_vga_readl : s->readl,
                            ramin ? nv4_vga_ramin_writeb : trace ? nv4_vga_writeb
                                                                 : s->write,
                            ramin ? nv4_vga_ramin_writew : trace ? nv4_vga_writew
                                                                 : s->writew,
                            ramin ? nv4_vga_ramin_writel : trace ? nv4_vga_writel
                                                                 : s->writel);
}

static void
nv4_dma_timer(void *priv)
{
    nv_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_DMA);
    if (d->chip->engines->fifo_timer)
        d->chip->engines->fifo_timer(d);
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
    d->chip->engines->graph_timer(d);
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
    nv_t   *d = priv;
    svga_t *s = &d->svga;
    switch (space) {
        case NV_TRACE_BAR0:
            if (d->chip->bar0_lanes)
                return nv_bar0_read_lanes(d, d->bar[0] + addr, size);
            return size == 4 ? nv4_bar0_readl(d->bar[0] + addr, d) : nv4_bar0_readb(d->bar[0] + addr, d);
        case NV_TRACE_BAR1:
            return nv4_bar1_readb(d->bar[1] + addr, d);
        case NV_TRACE_PORT:
            return nv_vga_in(addr, d);
        case NV_TRACE_PCI:
            return nv_pci_read(addr >> 8, addr & 0xff, 1, d);
        case NV_TRACE_VGA:
            return size == 4 ? s->readl(addr, s) : size == 2 ? s->readw(addr, s)
                                                             : s->read(addr, s);
    }
    return 0;
}

static void
nv4_replay_write(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size, uint32_t value)
{
    nv_t   *d = priv;
    svga_t *s = &d->svga;
    switch (space) {
        case NV_TRACE_BAR0:
            if (d->chip->bar0_lanes)
                nv_bar0_write_lanes(d, d->bar[0] + addr, value, size);
            else if (size == 4)
                nv4_bar0_writel(d->bar[0] + addr, value, d);
            else
                nv4_bar0_writeb(d->bar[0] + addr, value, d);
            break;
        case NV_TRACE_BAR1:
            nv4_bar1_writeb(d->bar[1] + addr, value, d);
            break;
        case NV_TRACE_PORT:
            nv_vga_out(addr, value, d);
            break;
        case NV_TRACE_PCI:
            nv_pci_write(addr >> 8, addr & 0xff, 1, value, d);
            break;
        case NV_TRACE_VGA:
            if (nv_vga_ramin_window(d))
                nv_vga_ramin_write(d, addr, value, size);
            else if (size == 4)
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
            timer_disable(&d->dma_event);
            if (d->chip->engines->fifo_timer)
                d->chip->engines->fifo_timer(d);
            break;
        case NV4_EVENT_PTIMER:
            timer_disable(&d->ptimer_event);
            nv_ptimer_fire(d);
            break;
        case NV4_EVENT_GRAPH:
            timer_disable(&d->graph_event);
            d->chip->engines->graph_timer(d);
            break;
        case NV4_EVENT_VBLANK:
            nv_pcrtc_vblank(&d->svga);
            break;
    }
}

static void
nv4_replay_flush(void *priv)
{
    nv_pgraph_settle(priv);
    nv_gfx3d_flush(priv);
    nv_gfx3d_finish(priv);
}

static void
nv4_replay_frame(void *priv, const char *prefix)
{
    nv_gfx3d_write_frames(priv, prefix);
}

void
nv_device_update_mappings(nv_t *d)
{
    const int powered = !d->pci[NV10_PCI_PM_CONTROL];
    const int memory  = powered && (d->pci[4] & PCI_COMMAND_MEM);
    // VGA_ENABLE (54h) bit 0 clear: no legacy VGA memory or ports; the BAR0 aliases of the VGA registers still work.
    const int vga = !d->chip->pci_vga_enable || (d->pci[NV4_PCI_VGA_ENABLE] & 1);
    if (memory && vga)
        mem_mapping_enable(&d->svga.mapping);
    else
        mem_mapping_disable(&d->svga.mapping);
    // BAR0 decodes in D3 too: NVIDIA's drivers leave D3 by writing D0 to PMCSR's mirror at 1864h.
    mem_mapping_t *maps[]    = { &d->mmio, &d->linear };
    const uint32_t sizes[]   = { NV4_APERTURE_SIZE, d->chip->bar1_size };
    const int      decodes[] = { d->pci[4] & PCI_COMMAND_MEM, memory };
    for (unsigned i = 0; i < 2; i++) {
        if (decodes[i] && d->bar[i])
            mem_mapping_set_addr(maps[i], d->bar[i], sizes[i]);
        else
            mem_mapping_disable(maps[i]);
    }

    const uint32_t rom_base = ((uint32_t) d->pci[0x33] << 24) | ((uint32_t) d->pci[0x32] << 16) | ((uint32_t) d->pci[0x31] << 8);
    if (memory && (d->pci[0x30] & 1) && rom_base)
        mem_mapping_set_addr(&d->rom.mapping, rom_base, d->chip->rom_size);
    else
        mem_mapping_disable(&d->rom.mapping);

    io_removehandler(0x3b0, 0x30, nv4_port_in, NULL, NULL, nv4_port_out, NULL, NULL, d);
    if (powered && vga && (d->pci[4] & PCI_COMMAND_IO))
        io_sethandler(0x3b0, 0x30, nv4_port_in, NULL, NULL, nv4_port_out, NULL, NULL, d);
}

/* A binary option of the board's configuration, or `otherwise` where it has none. */
static int
nv_device_option(const device_t *info, const char *name, int otherwise)
{
    for (const device_config_t *option = info->config; option && option->type != CONFIG_END; option++)
        if (!strcmp(option->name, name))
            return device_get_config_int(name);
    return otherwise;
}

/* The registers' power-on values that are not 0, as PCIRST# leaves them. */
static void
nv_device_power_on(nv_t *d)
{
    const nv_chip_t *chip = d->chip;
    d->ptimer_tsc         = tsc;
    d->ptimer_div         = chip->ptimer_divider;
    d->ptimer_mul         = chip->ptimer_multiplier;
    d->pmc_enable         = chip->pmc_enable_reset;
    d->strap              = chip->strap;
    d->fb_boot            = chip->pfb_boot;
    d->fb_config[0]       = chip->pfb_config_reset;
    // CR1F's power-on state is not documented: the model starts unlocked. SR06 starts locked.
    d->crtc_unlocked = chip->crtc_lock == NV_CRTC_LOCK_CR1F ? 3 : 0;
    for (unsigned i = 0; i < 4; i++)
        d->pll[i] = chip->pll_reset[i];
    if (chip->fifo_dma_ctl_valid)
        d->fifo.dma_ctl = NV4_PFIFO_DMA_CTL_VALID;
    d->pci[0x00] = chip->pci_vendor & 0xff;
    d->pci[0x01] = chip->pci_vendor >> 8;
    d->pci[0x02] = chip->pci_device & 0xff;
    d->pci[0x03] = chip->pci_device >> 8;
    d->pci[0x04] = PCI_COMMAND_IO | PCI_COMMAND_MEM;
    d->pci[0x08] = chip->pci_revision;
    d->pci[0x0b] = 3;
    d->pci[0x14] = 8;
    for (unsigned i = 0; i < 4; i++)
        d->pci[0x2c + i] = d->rom.rom[0x54 + i];
    d->pci[0x30] = 1;
    d->pci[0x32] = 0x0c;
    d->pci[0x3d] = PCI_INTA;
    d->pci[0x3e] = chip->pci_min_grant;
    d->pci[0x3f] = chip->pci_max_latency;
    // The board starts as the boot VGA: the video BIOS's POST reaches the VGA ports before any write to 54h.
    d->pci[NV4_PCI_VGA_ENABLE] = chip->pci_vga_enable;
    nv_pci_capabilities(d);
}

void *
nv_device_init(const device_t *info, const nv_chip_t *chip)
{
    nv_t *d = calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->chip = chip;
    if (!nv_pfb_init(d)) {
        free(d);
        return NULL;
    }
    d->channel_mask = chip->fifo_channels - 1;
    nv_mmio_init(d);
    if (chip->engines->init)
        chip->engines->init(d);
    if (rom_init(&d->rom, chip->rom, 0xc0000, chip->rom_size, chip->rom_size - 1, 0,
                 MEM_MAPPING_EXTERNAL)
        < 0) {
        nv_pfb_close(d);
        free(d);
        return NULL;
    }

    // NV4_TRACE, or the RIVA 128's old name for it.
    const char *trace = getenv("NV4_TRACE") ? getenv("NV4_TRACE") : getenv("NV3_TRACE");
    d->trace_errors   = trace != NULL;
    d->trace          = trace && strcmp(trace, "errors");
    d->trace_bus      = getenv("BOX_VIDEO_TRACE") != NULL;
    nv_device_power_on(d);

    if (chip->ddc) {
        d->ddc_gpio = i2c_gpio_init("ddc_nv4");
        d->ddc      = ddc_init(i2c_gpio_get_bus(d->ddc_gpio));
    }
    if (chip->secondary_ddc)
        d->secondary_ddc_gpio = i2c_gpio_init("ddc_nv5_secondary");
    svga_init(info, &d->svga, d, chip->vram_size, nv_vga_recalc, nv4_port_in, nv4_port_out,
              nv_has_cursor(d) ? nv10_cursor_draw : NULL, chip->pvideo ? nv10_pvideo_draw : NULL);
    nv_vga_extended_reset(&d->svga);
    const nv_trace_device_t inputs = {
        .priv      = d,
        .board     = ((uint32_t) chip->id << 16) | chip->pci_device,
        .read      = nv4_replay_read,
        .write     = nv4_replay_write,
        .event     = nv4_replay_event,
        .flush     = nv4_replay_flush,
        .frame     = nv4_replay_frame,
        .vram      = d->svga.vram,
        .vram_size = d->svga.vram_mask + 1
    };
    d->inputs = nv_trace_open(&inputs);
    nv_device_update_vga_window(d);
    if (chip->pvideo)
        chip->pvideo->reset(d);
    d->software_3d = !nv_device_option(info, "gpu", 1);
    nv_gfx3d_init(d);
    d->svga.conv_16to32    = nv_vga_direct_color;
    d->svga.vsync_callback = nv_vga_vsync;
    d->svga.line_callback  = nv_vga_line;
    d->svga.vblank_start   = nv4_vblank_event;
    timer_add(&d->dma_event, nv4_dma_timer, d, 0);
    timer_add(&d->ptimer_event, nv4_ptimer_timer, d, 0);
    timer_add(&d->graph_event, nv4_graph_timer, d, 0);
    nv_bus_init(d);
    if (chip->bar0_lanes)
        mem_mapping_add(&d->mmio, 0, 0, nv_bar0_lanes_readb, nv_bar0_lanes_readw, nv_bar0_lanes_readl,
                        nv_bar0_lanes_writeb, nv_bar0_lanes_writew, nv_bar0_lanes_writel, NULL, MEM_MAPPING_EXTERNAL, d);
    else
        mem_mapping_add(&d->mmio, 0, 0, nv4_bar0_bus_readb, nv4_bar0_bus_readw, nv4_bar0_bus_readl,
                        nv4_bar0_bus_writeb, nv4_bar0_bus_writew, nv4_bar0_bus_writel, NULL, MEM_MAPPING_EXTERNAL, d);
    mem_mapping_add(&d->linear, 0, 0, nv4_bar1_bus_readb, nv4_bar1_bus_readw, nv4_bar1_bus_readl, nv4_bar1_bus_writeb,
                    nv4_bar1_bus_writew, nv4_bar1_bus_writel, NULL, MEM_MAPPING_EXTERNAL, d);
    pci_add_card((info->flags & DEVICE_AGP) ? PCI_ADD_AGP : PCI_ADD_NORMAL, nv4_config_read, nv4_config_write, d,
                 &d->slot);
    nv_device_update_mappings(d);
    if (nv_trace_replaying(d->inputs))
        exit(nv_trace_replay(d->inputs) ? EXIT_FAILURE : EXIT_SUCCESS);
    return d;
}

/* As the board closes, with a trace: the chip's trace registers and what scanout shows. */
static void
nv_device_trace_close(nv_t *d)
{
    const svga_t *s = &d->svga;

    for (const uint32_t *reg = d->chip->trace_registers; reg && *reg; reg++)
        pclog("NV FINAL %06x=%08x\n", *reg, nv_mmio_read(d, *reg, 4));
    pclog("NV STATE bpp=%d pitch=%d rowcount=%d start=%08x split=%x hdisp=%d dispend=%d cr17=%02x\n", s->bpp,
          s->rowoffset * 8, s->rowcount, s->memaddr_latch, s->split, s->hdisp, s->dispend, s->crtc[0x17]);
}

/* NV_VRAM_DUMP, or the RIVA 128's old NV3_VRAM_DUMP: the file video memory goes to as the board closes, once
   drawing has reached it. */
static void
nv_device_dump_vram(nv_t *d)
{
    const char *path = getenv("NV_VRAM_DUMP") ? getenv("NV_VRAM_DUMP") : getenv("NV3_VRAM_DUMP");
    FILE       *file = path ? fopen(path, "wb") : NULL;

    if (!file)
        return;
    nv_gfx3d_finish(d);
    fwrite(d->svga.vram, 1, (size_t) d->svga.vram_mask + 1, file);
    fclose(file);
}

/* PCIRST#, which a warm restart asserts through the chipset: every register returns to its power-on value, as
   nv_device_init leaves it; memory, the mappings' handlers and the renderer stay. */
void
nv_device_reset(void *priv)
{
    nv_t               *d       = priv;
    const nv_engines_t *engines = d->chip->engines;
    nv_pgraph_settle(d);
    nv_gfx3d_flush(d);
    nv_gfx3d_finish(d);
    nv_gfx3d_texture_cache_clear(d);
    timer_disable(&d->dma_event);
    d->bus_free = 0;
    timer_disable(&d->ptimer_event);
    timer_disable(&d->graph_event);
    pci_clear_irq(d->slot, PCI_INTA, &d->irq);

    memset(d->pci, 0, sizeof(d->pci));
    memset(d->bar, 0, sizeof(d->bar));
    d->rma_address = d->rma_data = 0;
    memset(d->pbus_post, 0, sizeof(d->pbus_post));
    memset(d->pfb, 0, sizeof(d->pfb));
    memset(d->kept, 0, sizeof(d->kept));
    d->pbus_intr = d->pbus_intr_enable = d->pmc_soft_intr = 0;
    d->crtc_unlocked                                      = 0;
    d->ar13                                               = 0;
    d->pramdac_video_intr = d->pramdac_video_intr_enable = 0;
    memset(d->nv3.prm, 0, sizeof(d->nv3.prm));
    memset(d->pmedia, 0, sizeof(d->pmedia));
    d->ramdac_general = d->ramdac_test_control = d->fp_tg_control = d->fp_debug_0 = 0;
    d->pmc_intr_enable = d->ptimer_alarm = d->ptimer_intr = d->ptimer_intr_enable = 0;
    d->ptimer_ticks                                                               = 0;
    d->ptimer_fraction                                                            = 0.0;
    d->pcrtc_intr = d->pcrtc_intr_enable = d->pcrtc_start = d->pcrtc_config = d->pcrtc_gpio = 0;
    d->cursor_offset = d->cursor_config = d->cursor_position = d->cursor_sync = 0;
    if (engines->fifo_reset)
        engines->fifo_reset(d);
    if (engines->graph_reset)
        engines->graph_reset(d);
    nv_device_power_on(d);
    nv_pfb_reset(d);
    if (d->chip->pvideo)
        d->chip->pvideo->reset(d);
    // The extended CRTC registers; the BIOS sets the VGA ones as it starts.
    nv_vga_extended_reset(&d->svga);
    nv_vga_pixel_format_changed(&d->svga);
    nv_device_update_vga_window(d);
    if (nv_has_cursor(d))
        nv10_cursor_update(d);
    nv_device_update_mappings(d);
    nv_vga_recalctimings(d);
}

void
nv_device_close(void *priv)
{
    nv_t *d = priv;
    nv_pgraph_settle(d);
    if (d->trace)
        nv_device_trace_close(d);
    nv_device_dump_vram(d);
    nv_trace_close(d->inputs);
    pci_clear_irq(d->slot, PCI_INTA, &d->irq);
    timer_disable(&d->dma_event);
    timer_disable(&d->ptimer_event);
    timer_disable(&d->graph_event);
    if (d->ddc)
        ddc_close(d->ddc);
    if (d->secondary_ddc_gpio)
        i2c_gpio_close(d->secondary_ddc_gpio);
    if (d->ddc_gpio)
        i2c_gpio_close(d->ddc_gpio);
    if (d->chip->engines->close)
        d->chip->engines->close(d);
    nv_gfx3d_close(d);
    svga_close(&d->svga);
    free(d->rom.rom);
    nv_pfb_close(d);
    free(d);
}

void
nv_device_speed_changed(void *priv)
{
    nv_t *d = priv;
    nv_ptimer_update(d);
    nv_ptimer_schedule(d);
    nv_vga_recalctimings(d);
}

void
nv_device_force_redraw(void *priv)
{
    nv_t *d            = priv;
    d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}
