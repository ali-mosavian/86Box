/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI 3D Rage Pro on the Mach64 card of src/video/mach64, whose
 *          3D engine draws through Gfx3D: on the host GPU where it can.
 *
 *          This file is the bus side: PCI configuration, the VGA core,
 *          the linear, VGA and register apertures, the I/O decoders and
 *          the screen. The card's registers and engines are behind
 *          mach64_card_api.h.
 *
 *          3D drawing on the GPU reaches video memory only when something
 *          else needs it: every CPU access to video memory goes through
 *          the handlers here, which put it there first, and scan-out takes
 *          what the screen shows at the start of each frame.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/io.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/pci.h>
#include <86box/rom.h>
#include <86box/plat_unused.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "mach64/mach64_card_api.h"

#define BIOS_RAGEPRO_PCI_PATH "roms/video/mach64/ragepro_pci_113-41901-104.bin"

#define LINEAR_SIZE           (16 << 20) /* little- and big-endian halves */
#define AUX_SIZE              0x1000
#define BLOCK_IO_SIZE         0x100
#define VGA_REGISTERS_BASE    0xb0000 /* the register blocks end the window B0000h-BFFFFh */
#define VGA_PAGE_SIZE         0x8000

/* PCI configuration 40h: sparse I/O base in bits 1:0 (2ECh, 1CCh, 1C8h, off), block I/O in bit 2. */
#define PCI_USER_CONFIG       0x40
#define USER_CONFIG_DEFAULT   0x04
#define USER_CONFIG_BLOCK_IO  0x04

static const uint16_t sparse_bases[3] = { 0x2ec, 0x1cc, 0x1c8 };

static video_timings_t timing_mach64_gfx3d_pci = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

typedef struct mach64_gfx3d_t {
    svga_t svga;

    mach64_card_t    *card;
    mach64_chip_t     chip;
    mach64_decoding_t decoding;

    rom_t         bios_rom;
    mem_mapping_t linear_mapping;
    mem_mapping_t aux_mapping;

    uint8_t  pci_regs[256];
    uint8_t  pci_slot;
    uint8_t  irq_state;
    uint32_t linear_base;
    uint32_t aux_base;
    uint16_t block_io_base;
    uint16_t block_io_mapped; /* where the decoders are installed, 0 for none */
    uint16_t sparse_io_mapped;

    int      extended; /* the accelerator CRTC drives the display */
    int      low_nibble_first; /* 4 bpp: the left pixel of a byte is its low nibble */
    int      deferred; /* 3D drawing waits in the renderer */
    uint32_t palette[256];
} mach64_gfx3d_t;

#ifdef ENABLE_MACH64_GFX3D_LOG
int mach64_gfx3d_do_log = ENABLE_MACH64_GFX3D_LOG;

static void
mach64_gfx3d_log(const char *fmt, ...)
{
    va_list ap;

    if (mach64_gfx3d_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define mach64_gfx3d_log(fmt, ...)
#endif

static void mach64_gfx3d_update_mappings(mach64_gfx3d_t *dev);

/* ---- Video memory ---- */

static inline void
mach64_gfx3d_charge_read(const svga_t *svga, int width)
{
    const monitor_t *m = svga->monitor;

    sub_cycles(width == 4 ? m->mon_video_timing_read_l : (width == 2 ? m->mon_video_timing_read_w : m->mon_video_timing_read_b));
}

static inline void
mach64_gfx3d_charge_write(const svga_t *svga, int width)
{
    const monitor_t *m = svga->monitor;

    sub_cycles(width == 4 ? m->mon_video_timing_write_l : (width == 2 ? m->mon_video_timing_write_w : m->mon_video_timing_write_b));
}

/* Puts deferred 3D drawing into video memory before anything else touches it. */
static inline void
mach64_gfx3d_settle(mach64_gfx3d_t *dev)
{
    if (dev->deferred) {
        dev->deferred = 0;
        mach64_card_synchronize(dev->card);
    }
}

static inline void
mach64_gfx3d_vram_changed(svga_t *svga, uint32_t addr)
{
    svga->changedvram[(addr & svga->vram_mask) >> 12] = svga->monitor->mon_changeframecount;
}

static uint32_t
mach64_gfx3d_vram_read(mach64_gfx3d_t *dev, uint32_t addr, int width)
{
    const svga_t *svga = &dev->svga;
    uint32_t      val  = 0;

    mach64_gfx3d_settle(dev);
    for (int i = 0; i < width; i++)
        val |= svga->vram[(addr + i) & svga->vram_mask] << (i * 8);
    return val;
}

static void
mach64_gfx3d_vram_write(mach64_gfx3d_t *dev, uint32_t addr, uint32_t val, int width)
{
    svga_t *svga = &dev->svga;

    mach64_gfx3d_settle(dev);
    for (int i = 0; i < width; i++)
        svga->vram[(addr + i) & svga->vram_mask] = val >> (i * 8);
    mach64_gfx3d_vram_changed(svga, addr);
    mach64_gfx3d_vram_changed(svga, addr + width - 1);
}

/* ---- Register windows ---- */

typedef int (*mach64_gfx3d_index_t)(const mach64_card_t *card, uint32_t offset);

/* A register access at offset into a window; one straddling dwords goes byte by byte. Returns 0 when the
   window holds no register there. */
static int
mach64_gfx3d_reg_read(mach64_gfx3d_t *dev, mach64_gfx3d_index_t index_of, uint32_t offset, int width, uint32_t *val)
{
    int index;

    if (((offset & 3) + width) > 4) {
        uint32_t byte;

        *val = 0;
        for (int i = 0; i < width; i++) {
            if (!mach64_gfx3d_reg_read(dev, index_of, offset + i, 1, &byte))
                return 0;
            *val |= byte << (i * 8);
        }
        return 1;
    }
    index = index_of(dev->card, offset);
    if (index < 0)
        return 0;
    *val = mach64_card_read(dev->card, index, offset, width);
    return 1;
}

static int
mach64_gfx3d_reg_write(mach64_gfx3d_t *dev, mach64_gfx3d_index_t index_of, uint32_t offset, uint32_t val, int width)
{
    int index;

    if (((offset & 3) + width) > 4) {
        for (int i = 0; i < width; i++) {
            if (!mach64_gfx3d_reg_write(dev, index_of, offset + i, (val >> (i * 8)) & 0xff, 1))
                return 0;
        }
        return 1;
    }
    index = index_of(dev->card, offset);
    if (index < 0)
        return 0;
    mach64_card_write(dev->card, index, offset, val, width);
    return 1;
}

/* ---- Linear aperture: video memory, with the register blocks at the top of each half ---- */

static uint32_t
mach64_gfx3d_linear_read(mach64_gfx3d_t *dev, uint32_t addr, int width)
{
    const uint32_t offset = addr - dev->linear_base;
    uint32_t       val;

    mach64_gfx3d_charge_read(&dev->svga, width);
    if (mach64_gfx3d_reg_read(dev, mach64_card_aperture_index, offset, width, &val))
        return val;
    return mach64_gfx3d_vram_read(dev, offset & (dev->decoding.aperture_size - 1), width);
}

static void
mach64_gfx3d_linear_write(mach64_gfx3d_t *dev, uint32_t addr, uint32_t val, int width)
{
    const uint32_t offset = addr - dev->linear_base;

    mach64_gfx3d_charge_write(&dev->svga, width);
    if (!mach64_gfx3d_reg_write(dev, mach64_card_aperture_index, offset, val, width))
        mach64_gfx3d_vram_write(dev, offset & (dev->decoding.aperture_size - 1), val, width);
}

static uint8_t
mach64_gfx3d_linear_readb(uint32_t addr, void *priv)
{
    return mach64_gfx3d_linear_read(priv, addr, 1);
}

static uint16_t
mach64_gfx3d_linear_readw(uint32_t addr, void *priv)
{
    return mach64_gfx3d_linear_read(priv, addr, 2);
}

static uint32_t
mach64_gfx3d_linear_readl(uint32_t addr, void *priv)
{
    return mach64_gfx3d_linear_read(priv, addr, 4);
}

static void
mach64_gfx3d_linear_writeb(uint32_t addr, uint8_t val, void *priv)
{
    mach64_gfx3d_linear_write(priv, addr, val, 1);
}

static void
mach64_gfx3d_linear_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_gfx3d_linear_write(priv, addr, val, 2);
}

static void
mach64_gfx3d_linear_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_gfx3d_linear_write(priv, addr, val, 4);
}

/* ---- BAR 2: the register blocks alone ---- */

static uint32_t
mach64_gfx3d_aux_read(mach64_gfx3d_t *dev, uint32_t addr, int width)
{
    uint32_t val;

    if (mach64_gfx3d_reg_read(dev, mach64_card_aux_index, addr - dev->aux_base, width, &val))
        return val;
    return 0xffffffff;
}

static void
mach64_gfx3d_aux_write(mach64_gfx3d_t *dev, uint32_t addr, uint32_t val, int width)
{
    mach64_gfx3d_reg_write(dev, mach64_card_aux_index, addr - dev->aux_base, val, width);
}

static uint8_t
mach64_gfx3d_aux_readb(uint32_t addr, void *priv)
{
    return mach64_gfx3d_aux_read(priv, addr, 1);
}

static uint16_t
mach64_gfx3d_aux_readw(uint32_t addr, void *priv)
{
    return mach64_gfx3d_aux_read(priv, addr, 2);
}

static uint32_t
mach64_gfx3d_aux_readl(uint32_t addr, void *priv)
{
    return mach64_gfx3d_aux_read(priv, addr, 4);
}

static void
mach64_gfx3d_aux_writeb(uint32_t addr, uint8_t val, void *priv)
{
    mach64_gfx3d_aux_write(priv, addr, val, 1);
}

static void
mach64_gfx3d_aux_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_gfx3d_aux_write(priv, addr, val, 2);
}

static void
mach64_gfx3d_aux_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_gfx3d_aux_write(priv, addr, val, 4);
}

/* ---- VGA window ---- */

/* With the VGA aperture enabled the window pages linear video memory in 32 KB pages and ends in the register
   blocks; otherwise it is the VGA core's. */
static uint32_t
mach64_gfx3d_vga_read(mach64_gfx3d_t *dev, uint32_t addr, int width)
{
    svga_t  *svga = &dev->svga;
    uint32_t val;

    if (!dev->decoding.vga_aperture) {
        mach64_gfx3d_settle(dev);
        if (width == 1)
            return svga_read(addr, svga);
        return (width == 2) ? svga_readw(addr, svga) : svga_readl(addr, svga);
    }
    if ((addr >= VGA_REGISTERS_BASE) && mach64_gfx3d_reg_read(dev, mach64_card_vga_window_index, addr - VGA_REGISTERS_BASE, width, &val))
        return val;
    mach64_gfx3d_charge_read(&dev->svga, width);
    return mach64_gfx3d_vram_read(dev, dev->decoding.vga_read_page[(addr >> 15) & 1] + (addr & (VGA_PAGE_SIZE - 1)), width);
}

static void
mach64_gfx3d_vga_write(mach64_gfx3d_t *dev, uint32_t addr, uint32_t val, int width)
{
    svga_t *svga = &dev->svga;

    if (!dev->decoding.vga_aperture) {
        mach64_gfx3d_settle(dev);
        if (width == 1)
            svga_write(addr, val, svga);
        else if (width == 2)
            svga_writew(addr, val, svga);
        else
            svga_writel(addr, val, svga);
        return;
    }
    if ((addr >= VGA_REGISTERS_BASE) && mach64_gfx3d_reg_write(dev, mach64_card_vga_window_index, addr - VGA_REGISTERS_BASE, val, width))
        return;
    mach64_gfx3d_charge_write(&dev->svga, width);
    mach64_gfx3d_vram_write(dev, dev->decoding.vga_write_page[(addr >> 15) & 1] + (addr & (VGA_PAGE_SIZE - 1)), val, width);
}

static uint8_t
mach64_gfx3d_vga_readb(uint32_t addr, void *priv)
{
    return mach64_gfx3d_vga_read(priv, addr, 1);
}

static uint16_t
mach64_gfx3d_vga_readw(uint32_t addr, void *priv)
{
    return mach64_gfx3d_vga_read(priv, addr, 2);
}

static uint32_t
mach64_gfx3d_vga_readl(uint32_t addr, void *priv)
{
    return mach64_gfx3d_vga_read(priv, addr, 4);
}

static void
mach64_gfx3d_vga_writeb(uint32_t addr, uint8_t val, void *priv)
{
    mach64_gfx3d_vga_write(priv, addr, val, 1);
}

static void
mach64_gfx3d_vga_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_gfx3d_vga_write(priv, addr, val, 2);
}

static void
mach64_gfx3d_vga_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_gfx3d_vga_write(priv, addr, val, 4);
}

/* ---- I/O ports ---- */

static uint8_t
mach64_gfx3d_sparse_inb(uint16_t port, void *priv)
{
    mach64_gfx3d_t *dev = priv;

    return mach64_card_read(dev->card, mach64_card_sparse_index(dev->card, port), port, 1);
}

static uint16_t
mach64_gfx3d_sparse_inw(uint16_t port, void *priv)
{
    return mach64_gfx3d_sparse_inb(port, priv) | (mach64_gfx3d_sparse_inb(port + 1, priv) << 8);
}

static uint32_t
mach64_gfx3d_sparse_inl(uint16_t port, void *priv)
{
    return mach64_gfx3d_sparse_inw(port, priv) | (mach64_gfx3d_sparse_inw(port + 2, priv) << 16);
}

static void
mach64_gfx3d_sparse_outb(uint16_t port, uint8_t val, void *priv)
{
    mach64_gfx3d_t *dev = priv;

    mach64_card_write(dev->card, mach64_card_sparse_index(dev->card, port), port, val, 1);
}

static void
mach64_gfx3d_sparse_outw(uint16_t port, uint16_t val, void *priv)
{
    mach64_gfx3d_sparse_outb(port, val & 0xff, priv);
    mach64_gfx3d_sparse_outb(port + 1, val >> 8, priv);
}

static void
mach64_gfx3d_sparse_outl(uint16_t port, uint32_t val, void *priv)
{
    mach64_gfx3d_sparse_outw(port, val & 0xffff, priv);
    mach64_gfx3d_sparse_outw(port + 2, val >> 16, priv);
}

/* Block I/O: the 256 bytes of BAR 1 are block 0, dword by dword. */
static uint32_t
mach64_gfx3d_block_in(mach64_gfx3d_t *dev, uint16_t port, int width)
{
    const uint32_t offset = port & (BLOCK_IO_SIZE - 1);

    return mach64_card_read(dev->card, offset >> 2, offset, width);
}

static uint8_t
mach64_gfx3d_block_inb(uint16_t port, void *priv)
{
    return mach64_gfx3d_block_in(priv, port, 1);
}

static uint16_t
mach64_gfx3d_block_inw(uint16_t port, void *priv)
{
    return mach64_gfx3d_block_in(priv, port, 2);
}

static uint32_t
mach64_gfx3d_block_inl(uint16_t port, void *priv)
{
    return mach64_gfx3d_block_in(priv, port, 4);
}

static void
mach64_gfx3d_block_out(mach64_gfx3d_t *dev, uint16_t port, uint32_t val, int width)
{
    const uint32_t offset = port & (BLOCK_IO_SIZE - 1);

    mach64_card_write(dev->card, offset >> 2, offset, val, width);
}

static void
mach64_gfx3d_block_outb(uint16_t port, uint8_t val, void *priv)
{
    mach64_gfx3d_block_out(priv, port, val, 1);
}

static void
mach64_gfx3d_block_outw(uint16_t port, uint16_t val, void *priv)
{
    mach64_gfx3d_block_out(priv, port, val, 2);
}

static void
mach64_gfx3d_block_outl(uint16_t port, uint32_t val, void *priv)
{
    mach64_gfx3d_block_out(priv, port, val, 4);
}

static void
mach64_gfx3d_out(uint16_t addr, uint8_t val, void *priv)
{
    mach64_gfx3d_t *dev  = priv;
    svga_t         *svga = &dev->svga;

    if (((addr & 0xfff0) == 0x3d0 || (addr & 0xfff0) == 0x3b0) && !(svga->miscout & 1))
        addr ^= 0x60;

    switch (addr) {
        case 0x1ce:
            mach64_card_set_ati_index(dev->card, val);
            return;
        case 0x1cf:
            mach64_card_ati_write(dev->card, val);
            return;
        case 0x3d4:
            svga->crtcreg = val & 0x3f;
            return;
        case 0x3d5:
            svga_crtc_write(svga, val);
            return;
        case 0x3c6 ... 0x3c9:
            if (!dev->decoding.vga_dac)
                return;
            break;
        default:
            break;
    }
    svga_out(addr, val, svga);
}

static uint8_t
mach64_gfx3d_in(uint16_t addr, void *priv)
{
    mach64_gfx3d_t *dev  = priv;
    svga_t         *svga = &dev->svga;

    if (((addr & 0xfff0) == 0x3d0 || (addr & 0xfff0) == 0x3b0) && !(svga->miscout & 1))
        addr ^= 0x60;

    switch (addr) {
        case 0x1ce:
            return mach64_card_ati_index(dev->card);
        case 0x1cf:
            return mach64_card_ati_read(dev->card);
        case 0x3d4:
            return svga->crtcreg;
        case 0x3d5:
            return svga_crtc_read(svga);
        case 0x3c6 ... 0x3c9:
            if (!dev->decoding.vga_dac)
                return 0xff;
            break;
        default:
            break;
    }
    return svga_in(addr, svga);
}

/* ---- Decoding ---- */

static void
mach64_gfx3d_io_set(mach64_gfx3d_t *dev, uint16_t sparse, uint16_t block)
{
    if (dev->sparse_io_mapped != sparse) {
        for (int c = 0; dev->sparse_io_mapped && (c < 32); c++)
            io_removehandler((c << 10) + dev->sparse_io_mapped, 4,
                             mach64_gfx3d_sparse_inb, mach64_gfx3d_sparse_inw, mach64_gfx3d_sparse_inl,
                             mach64_gfx3d_sparse_outb, mach64_gfx3d_sparse_outw, mach64_gfx3d_sparse_outl, dev);
        for (int c = 0; sparse && (c < 32); c++)
            io_sethandler((c << 10) + sparse, 4,
                          mach64_gfx3d_sparse_inb, mach64_gfx3d_sparse_inw, mach64_gfx3d_sparse_inl,
                          mach64_gfx3d_sparse_outb, mach64_gfx3d_sparse_outw, mach64_gfx3d_sparse_outl, dev);
        dev->sparse_io_mapped = sparse;
    }
    if (dev->block_io_mapped != block) {
        if (dev->block_io_mapped)
            io_removehandler(dev->block_io_mapped, BLOCK_IO_SIZE,
                             mach64_gfx3d_block_inb, mach64_gfx3d_block_inw, mach64_gfx3d_block_inl,
                             mach64_gfx3d_block_outb, mach64_gfx3d_block_outw, mach64_gfx3d_block_outl, dev);
        if (block)
            io_sethandler(block, BLOCK_IO_SIZE,
                          mach64_gfx3d_block_inb, mach64_gfx3d_block_inw, mach64_gfx3d_block_inl,
                          mach64_gfx3d_block_outb, mach64_gfx3d_block_outw, mach64_gfx3d_block_outl, dev);
        dev->block_io_mapped = block;
    }
}

/* Places every decoder where the PCI configuration and the card's registers put it. */
static void
mach64_gfx3d_update_mappings(mach64_gfx3d_t *dev)
{
    const uint8_t command = dev->pci_regs[PCI_REG_COMMAND];
    const uint8_t user    = dev->pci_regs[PCI_USER_CONFIG];
    uint16_t      sparse  = 0;
    uint16_t      block   = 0;

    mach64_card_decoding(dev->card, &dev->decoding);

    if ((command & PCI_COMMAND_MEM) && dev->linear_base)
        mem_mapping_set_addr(&dev->linear_mapping, dev->linear_base, LINEAR_SIZE);
    else
        mem_mapping_disable(&dev->linear_mapping);
    mach64_card_aperture_moved(dev->card, (command & PCI_COMMAND_MEM) ? dev->linear_base : 0);

    if (dev->chip.has_aux_aperture && (command & PCI_COMMAND_MEM) && dev->aux_base)
        mem_mapping_set_addr(&dev->aux_mapping, dev->aux_base, AUX_SIZE);
    else
        mem_mapping_disable(&dev->aux_mapping);

    if ((dev->pci_regs[0x30] & 0x01) && dev->decoding.rom_enabled)
        mem_mapping_set_addr(&dev->bios_rom.mapping, (dev->pci_regs[0x32] << 16) | (dev->pci_regs[0x33] << 24), 0x10000);
    else
        mem_mapping_disable(&dev->bios_rom.mapping);

    if (command & PCI_COMMAND_IO) {
        if (dev->chip.has_block_io && (user & USER_CONFIG_BLOCK_IO))
            block = dev->block_io_base;
        else if (dev->chip.has_sparse_io && ((user & 3) < 3))
            sparse = sparse_bases[user & 3];
    }
    mach64_gfx3d_io_set(dev, sparse, block);
}

/* ---- Display ---- */

/* The accelerator's 4 bpp: two palette indices a byte, read linearly. */
static void
mach64_gfx3d_render_4bpp(svga_t *svga)
{
    const mach64_gfx3d_t *dev = (mach64_gfx3d_t *) svga->priv;
    const unsigned        lo  = dev->low_nibble_first ? 0 : 4;
    uint32_t             *p;

    if (((svga->displine + svga->y_add) < 0) || (svga->monitor->target_buffer == NULL) ||
        (svga->monitor->target_buffer->line[svga->displine + svga->y_add] == NULL))
        return;
    if (!svga->fullchange && !svga->changedvram[svga->memaddr >> 12] && !svga->changedvram[(svga->memaddr >> 12) + 1])
        return;

    p = &svga->monitor->target_buffer->line[svga->displine + svga->y_add][svga->x_add];
    if (svga->firstline_draw == 2000)
        svga->firstline_draw = svga->displine;
    svga->lastline_draw = svga->displine;
    for (int x = 0; x < svga->hdisp; x += 2) {
        const uint8_t dat = svga->vram[svga->memaddr++ & svga->vram_display_mask];

        p[x]     = svga->map8[svga->dac_mask & ((dat >> lo) & 0x0f)];
        p[x + 1] = svga->map8[svga->dac_mask & ((dat >> (4 - lo)) & 0x0f)];
    }
    svga->memaddr &= svga->vram_display_mask;
}

static void
mach64_gfx3d_recalctimings(svga_t *svga)
{
    mach64_gfx3d_t  *dev = (mach64_gfx3d_t *) svga->priv;
    mach64_display_t d;

    mach64_card_display(dev->card, &d);
    dev->extended = d.extended;
    /* The accelerator CRTC scans video memory linearly, whatever addressing the VGA CRTC was left in. */
    svga->fb_only = d.extended;
    mach64_gfx3d_log("Mach64 Gfx3D: %s %ux%u %u bpp, start %08X, pitch %u, %.3f MHz%s\n",
                     d.extended ? "accelerator" : "VGA", d.h_disp, d.v_disp, d.bpp, d.start, d.pitch,
                     d.pixel_clock / 1e6, d.blanked ? ", blanked" : "");

    if (!d.extended) {
        const double vga_clock = d.vga_clock[(svga->miscout >> 2) & 3];

        if (vga_clock > 0.0)
            svga->clock = (cpuclock * (double) (1ULL << 32)) / vga_clock;
        svga->vram_display_mask = d.vga_full_memory ? svga->vram_mask : 0x3ffff;
        svga->lut_map           = 0;
        return;
    }

    svga->char_width       = 8;
    svga->interlace        = d.interlaced;
    svga->htotal           = d.h_total / 8;
    svga->hdisp_time       = d.h_disp / 8;
    svga->hdisp            = d.h_disp;
    svga->hblankstart      = svga->hdisp_time;
    svga->hblank_end_val   = svga->htotal & 63;
    svga->vtotal           = d.v_total >> d.interlaced;
    svga->dispend          = d.v_disp >> d.interlaced;
    svga->vsyncstart       = (d.v_sync + 1) >> d.interlaced;
    svga->vblankstart      = svga->dispend;
    svga->split            = 0xffffff;
    svga->linedbl          = 0;
    svga->rowcount         = d.double_scan;
    svga->memaddr_latch    = d.start >> 2;
    svga->rowoffset        = d.pitch >> 3;
    svga->clock            = (cpuclock * (double) (1ULL << 32)) / d.pixel_clock;
    svga->bpp              = d.bpp;
    svga->lut_map          = 1;
    svga->vram_display_mask = svga->vram_mask;
    svga->border_override  = 1;
    svga->border_left      = 0;
    svga->border_top       = 0;
    svga->monitor->mon_overscan_x = 0;
    svga->monitor->mon_overscan_y = 0;

    dev->low_nibble_first = d.low_nibble_first;
    switch (d.bpp) {
        case 4:
            svga->render = mach64_gfx3d_render_4bpp;
            break;
        case 8:
            svga->render = svga_render_8bpp_clone_highres;
            break;
        case 15:
            svga->render = svga_render_15bpp_highres;
            break;
        case 16:
            svga->render = svga_render_16bpp_highres;
            break;
        case 24:
            svga->render = svga_render_24bpp_highres;
            break;
        case 32:
            svga->render = svga_render_32bpp_highres;
            break;
        default:
            svga->render = svga_render_blank;
            break;
    }
    if (d.blanked)
        svga->render = svga_render_blank;
}

/* The card draws the cursor; svga only needs the rows it covers. */
static void
mach64_gfx3d_update_cursor(mach64_gfx3d_t *dev)
{
    svga_t          *svga = &dev->svga;
    mach64_display_t d;
    mach64_cursor_t  c;

    mach64_card_display(dev->card, &d);
    mach64_card_cursor(dev->card, &c);
    svga->hwcursor.ena       = d.extended && c.enabled;
    svga->hwcursor.x         = c.x;
    svga->hwcursor.y         = c.y;
    svga->hwcursor.xoff      = 0;
    svga->hwcursor.yoff      = 0;
    svga->hwcursor.cur_xsize = c.width;
    svga->hwcursor.cur_ysize = c.height;
}

/* The card latches the overlay window at vertical sync; svga draws the rows it covers. */
static void
mach64_gfx3d_update_overlay(mach64_gfx3d_t *dev)
{
    svga_t          *svga = &dev->svga;
    mach64_overlay_t o;

    mach64_card_overlay(dev->card, &o);
    svga->overlay.ena       = o.enabled;
    svga->overlay.x         = o.x;
    svga->overlay.y         = o.y;
    svga->overlay.xoff      = 0;
    svga->overlay.yoff      = 0;
    svga->overlay.cur_xsize = o.width;
    svga->overlay.cur_ysize = o.height;
}

static void
mach64_gfx3d_overlay_draw(svga_t *svga, int displine)
{
    mach64_gfx3d_t *dev = (mach64_gfx3d_t *) svga->priv;

    mach64_card_draw_overlay(dev->card, &svga->monitor->target_buffer->line[displine][svga->x_add], svga->displine, svga->hdisp);
}

static void
mach64_gfx3d_hwcursor_draw(svga_t *svga, int displine)
{
    mach64_gfx3d_t *dev = (mach64_gfx3d_t *) svga->priv;

    mach64_card_draw_cursor(dev->card, &svga->monitor->target_buffer->line[displine][svga->x_add], svga->displine, svga->hdisp);
}

/* svga latched the next frame's start address: what that frame shows must be in video memory. The engines
   write it behind svga's dirty tracking, so the accelerator display redraws whole frames. */
static void
mach64_gfx3d_vsync_callback(svga_t *svga)
{
    mach64_gfx3d_t *dev = (mach64_gfx3d_t *) svga->priv;

    if (dev->deferred)
        dev->deferred = mach64_card_synchronize_scan_out(dev->card);
    if (dev->extended)
        svga->fullchange = svga->monitor->mon_changeframecount;
}

static void
mach64_gfx3d_line_callback(svga_t *svga)
{
    mach64_gfx3d_t *dev = (mach64_gfx3d_t *) svga->priv;

    mach64_card_scanline_started(dev->card, svga->vc);
}

static void
mach64_gfx3d_vblank_start(svga_t *svga)
{
    mach64_gfx3d_t *dev = (mach64_gfx3d_t *) svga->priv;

    mach64_card_vblank_started(dev->card);
    mach64_gfx3d_update_overlay(dev);
}

/* ---- Card host ---- */

static unsigned int
mach64_gfx3d_host_scanline(void *priv)
{
    const mach64_gfx3d_t *dev = priv;

    return dev->svga.vc & 0x7ff;
}

static int
mach64_gfx3d_host_vertical_blanking(void *priv)
{
    const mach64_gfx3d_t *dev = priv;

    return !dev->svga.dispon;
}

static const uint16_t dac_ports[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };

static uint8_t
mach64_gfx3d_host_dac_read(void *priv, unsigned int rs)
{
    mach64_gfx3d_t *dev = priv;

    return svga_in(dac_ports[rs & 3], &dev->svga);
}

static void
mach64_gfx3d_host_dac_write(void *priv, unsigned int rs, uint8_t val)
{
    mach64_gfx3d_t *dev = priv;

    svga_out(dac_ports[rs & 3], val, &dev->svga);
}

static int
mach64_gfx3d_host_dac_8bit(void *priv)
{
    const mach64_gfx3d_t *dev = priv;

    return dev->svga.ramdac_type == RAMDAC_8BIT;
}

static void
mach64_gfx3d_host_set_dac_8bit(void *priv, int enable)
{
    mach64_gfx3d_t *dev = priv;

    svga_set_ramdac_type(&dev->svga, enable ? RAMDAC_8BIT : RAMDAC_6BIT);
}

static const uint32_t *
mach64_gfx3d_host_palette(void *priv)
{
    mach64_gfx3d_t *dev = priv;

    for (int i = 0; i < 256; i++)
        dev->palette[i] = 0xff000000 | (dev->svga.pallook[i] & 0xffffff);
    return dev->palette;
}

static void
mach64_gfx3d_host_display_changed(void *priv)
{
    mach64_gfx3d_t *dev = priv;

    mach64_gfx3d_update_cursor(dev);
    svga_recalctimings(&dev->svga);
}

static void
mach64_gfx3d_host_decoding_changed(void *priv)
{
    mach64_gfx3d_update_mappings(priv);
}

static void
mach64_gfx3d_host_set_interrupt(void *priv, int asserted)
{
    mach64_gfx3d_t *dev = priv;

    if (asserted)
        pci_set_irq(dev->pci_slot, PCI_INTA, &dev->irq_state);
    else
        pci_clear_irq(dev->pci_slot, PCI_INTA, &dev->irq_state);
}

static void
mach64_gfx3d_host_drawing_deferred(void *priv)
{
    mach64_gfx3d_t *dev = priv;

    dev->deferred = 1;
}

static int
mach64_gfx3d_host_bus_master_enabled(void *priv)
{
    const mach64_gfx3d_t *dev = priv;

    return !!(dev->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_L_BM);
}

static uint32_t
mach64_gfx3d_host_read_system(UNUSED(void *priv), uint32_t addr)
{
    return mem_readl_phys(addr);
}

static void
mach64_gfx3d_host_write_system(UNUSED(void *priv), uint32_t addr, uint32_t val)
{
    mem_writel_phys(addr, val);
}

/* ---- PCI ---- */

static uint8_t
mach64_gfx3d_pci_read(int func, int addr, UNUSED(int len), void *priv)
{
    const mach64_gfx3d_t *dev = priv;

    if (func)
        return 0xff;

    switch (addr) {
        case 0x00:
        case 0x2c:
            return 0x02; /* ATI */
        case 0x01:
        case 0x2d:
            return 0x10;
        case 0x02:
        case 0x2e:
            return dev->chip.pci_device & 0xff;
        case 0x03:
        case 0x2f:
            return dev->chip.pci_device >> 8;
        case 0x06:
            return 0x80; /* fast back-to-back */
        case 0x07:
            return 0x02; /* medium DEVSEL */
        case 0x08:
            return dev->chip.revision;
        case 0x0a:
            return 0x00; /* VGA compatible */
        case 0x0b:
            return 0x03; /* display controller */

        case 0x13:
            return dev->linear_base >> 24; /* 16 MB */
        case 0x14:
            return dev->chip.has_block_io ? 0x01 : 0x00;
        case 0x15:
            return dev->block_io_base >> 8;
        case 0x19:
            return (dev->aux_base >> 8) & 0xf0;
        case 0x1a:
            return dev->aux_base >> 16;
        case 0x1b:
            return dev->aux_base >> 24;

        case 0x30:
            return dev->pci_regs[0x30] & 0x01;
        case 0x32:
        case 0x33:
            return dev->pci_regs[addr];

        case 0x3c:
            return dev->pci_regs[0x3c];
        case 0x3d:
            return PCI_INTA;

        case PCI_REG_COMMAND:
        case PCI_USER_CONFIG:
            return dev->pci_regs[addr];

        default:
            return 0x00;
    }
}

static void
mach64_gfx3d_pci_write(int func, int addr, UNUSED(int len), uint8_t val, void *priv)
{
    mach64_gfx3d_t *dev = priv;

    if (func)
        return;

    switch (addr) {
        case PCI_REG_COMMAND:
            dev->pci_regs[addr] = val & (PCI_COMMAND_IO | PCI_COMMAND_MEM | PCI_COMMAND_L_BM | 0x20);
            break;

        case 0x13:
            dev->linear_base = val << 24;
            break;
        case 0x15:
            if (dev->chip.has_block_io)
                dev->block_io_base = val << 8;
            break;
        case 0x19:
        case 0x1a:
        case 0x1b:
            if (dev->chip.has_aux_aperture) {
                const int shift = (addr & 3) * 8;

                dev->aux_base = ((dev->aux_base & ~(0xff << shift)) | (val << shift)) & 0xfffff000;
            }
            break;

        case 0x30:
        case 0x32:
        case 0x33:
            dev->pci_regs[addr] = val;
            break;

        case 0x3c:
            dev->pci_regs[0x3c] = val;
            return;

        case PCI_USER_CONFIG:
            if (dev->chip.has_block_io)
                dev->pci_regs[addr] = val & 0x07;
            break;

        default:
            return;
    }
    mach64_gfx3d_update_mappings(dev);
}

/* ---- Device ---- */

static void *
mach64_gfx3d_init(const device_t *info)
{
    mach64_gfx3d_t           *dev  = calloc(1, sizeof(mach64_gfx3d_t));
    svga_t                   *svga = &dev->svga;
    const uint32_t            vram = device_get_config_int("memory") << 20;
    const mach64_card_host_t  host = {
         .priv               = dev,
         .scanline           = mach64_gfx3d_host_scanline,
         .vertical_blanking  = mach64_gfx3d_host_vertical_blanking,
         .dac_read           = mach64_gfx3d_host_dac_read,
         .dac_write          = mach64_gfx3d_host_dac_write,
         .dac_8bit           = mach64_gfx3d_host_dac_8bit,
         .set_dac_8bit       = mach64_gfx3d_host_set_dac_8bit,
         .palette            = mach64_gfx3d_host_palette,
         .display_changed    = mach64_gfx3d_host_display_changed,
         .decoding_changed   = mach64_gfx3d_host_decoding_changed,
         .set_interrupt      = mach64_gfx3d_host_set_interrupt,
         .drawing_deferred   = mach64_gfx3d_host_drawing_deferred,
         .bus_master_enabled = mach64_gfx3d_host_bus_master_enabled,
         .read_system        = mach64_gfx3d_host_read_system,
         .write_system       = mach64_gfx3d_host_write_system,
    };

    dev->card = mach64_card_create((mach64_model_t) info->local, &host, device_get_config_int("gpu"));
    mach64_card_chip(dev->card, &dev->chip);

    rom_init(&dev->bios_rom, BIOS_RAGEPRO_PCI_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    mem_mapping_disable(&dev->bios_rom.mapping);

    svga_init(info, svga, dev, vram, mach64_gfx3d_recalctimings, mach64_gfx3d_in, mach64_gfx3d_out,
              mach64_gfx3d_hwcursor_draw, mach64_gfx3d_overlay_draw);
    svga->line_callback  = mach64_gfx3d_line_callback;
    svga->vblank_start   = mach64_gfx3d_vblank_start;
    svga->vsync_callback = mach64_gfx3d_vsync_callback;
    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_gfx3d_pci);

    mem_mapping_set_handler(&svga->mapping,
                            mach64_gfx3d_vga_readb, mach64_gfx3d_vga_readw, mach64_gfx3d_vga_readl,
                            mach64_gfx3d_vga_writeb, mach64_gfx3d_vga_writew, mach64_gfx3d_vga_writel);
    mem_mapping_set_p(&svga->mapping, dev);
    mem_mapping_add(&dev->linear_mapping, 0, 0,
                    mach64_gfx3d_linear_readb, mach64_gfx3d_linear_readw, mach64_gfx3d_linear_readl,
                    mach64_gfx3d_linear_writeb, mach64_gfx3d_linear_writew, mach64_gfx3d_linear_writel,
                    NULL, MEM_MAPPING_EXTERNAL, dev);
    mem_mapping_disable(&dev->linear_mapping);
    mem_mapping_add(&dev->aux_mapping, 0, 0,
                    mach64_gfx3d_aux_readb, mach64_gfx3d_aux_readw, mach64_gfx3d_aux_readl,
                    mach64_gfx3d_aux_writeb, mach64_gfx3d_aux_writew, mach64_gfx3d_aux_writel,
                    NULL, MEM_MAPPING_EXTERNAL, dev);
    mem_mapping_disable(&dev->aux_mapping);

    io_sethandler(0x01ce, 0x0002, mach64_gfx3d_in, NULL, NULL, mach64_gfx3d_out, NULL, NULL, dev);
    io_sethandler(0x03c0, 0x0020, mach64_gfx3d_in, NULL, NULL, mach64_gfx3d_out, NULL, NULL, dev);

    mach64_card_reset(dev->card, svga->vram, vram);

    dev->pci_regs[PCI_REG_COMMAND] = PCI_COMMAND_IO | PCI_COMMAND_MEM;
    dev->pci_regs[PCI_USER_CONFIG] = USER_CONFIG_DEFAULT;
    dev->pci_regs[0x32]            = 0x0c;
    pci_add_card(PCI_ADD_NORMAL, mach64_gfx3d_pci_read, mach64_gfx3d_pci_write, dev, &dev->pci_slot);

    mach64_gfx3d_update_mappings(dev);
    mach64_gfx3d_update_cursor(dev);

    return dev;
}

static void
mach64_gfx3d_close(void *priv)
{
    mach64_gfx3d_t *dev = priv;

    svga_close(&dev->svga);
    mach64_card_close(dev->card);
    free(dev);
}

static int
mach64_gfx3d_ragepro_available(void)
{
    return rom_present(BIOS_RAGEPRO_PCI_PATH);
}

static void
mach64_gfx3d_speed_changed(void *priv)
{
    mach64_gfx3d_t *dev = priv;

    svga_recalctimings(&dev->svga);
}

static void
mach64_gfx3d_force_redraw(void *priv)
{
    mach64_gfx3d_t *dev = priv;

    dev->svga.fullchange = dev->svga.monitor->mon_changeframecount;
}

static const device_config_t mach64_gfx3d_config[] = {
  // clang-format off
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "2 MB", .value = 2 },
            { .description = "4 MB", .value = 4 },
            { .description = "8 MB", .value = 8 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "gpu",
        .description    = "Draw 3D on the host GPU",
        .type           = CONFIG_BINARY,
        .default_string = NULL,
        .default_int    = 1,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
  // clang-format on
};

const device_t mach64_gfx3d_ragepro_pci_device = {
    .name          = "ATI 3D Rage Pro PCI (Gfx3D)",
    .internal_name = "mach64_gfx3d_ragepro_pci",
    .flags         = DEVICE_PCI,
    .local         = MACH64_MODEL_RAGE_PRO,
    .init          = mach64_gfx3d_init,
    .close         = mach64_gfx3d_close,
    .reset         = NULL,
    .available     = mach64_gfx3d_ragepro_available,
    .speed_changed = mach64_gfx3d_speed_changed,
    .force_redraw  = mach64_gfx3d_force_redraw,
    .config        = mach64_gfx3d_config
};
