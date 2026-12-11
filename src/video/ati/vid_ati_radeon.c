/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the Radeon 7000 PCI (RV100) and the
 *          Radeon 7200 AGP (R100).
 *
 *          The board as far as ATI's firmware and drivers have shown
 *          it: the configuration space, the video BIOS, the VGA core,
 *          the register file with its MM_INDEX and PLL windows, and
 *          video memory. A register no block models keeps what is
 *          written, and under BOX_VIDEO_TRACE every access is logged
 *          with the guest's CS:EIP (vid_ati_trace.c), so a run shows
 *          the next register the model has to learn.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000. Cited as "M6
 *              RRG".
 *
 *          [2] xf86-video-ati, src/radeon_reg.h (MIT licence): register
 *              offsets and fields.
 *
 *          [3] lspci listings of Radeon 7000 boards: linux-hardware.org
 *              probes and Red Hat bugzilla attachment 301902 (the raw
 *              configuration space of a Diamond Radeon 7000 PCI).
 *
 *          [4] radeontool register dumps of an RV100 (Launchpad bug
 *              272991) and an M6 (kernel bugzilla 196563): the CONFIG
 *              block's values on running boards.
 *
 *          [5] lspci listings of R100 AGP boards: linux-hardware.org probe
 *              0AC85F39C0 (1002:008A) and Red Hat bugzilla attachment
 *              17647 (1002:0538); X logs of R100 QD boards (Launchpad bugs
 *              148314 and 15219) for the 512 KB register aperture.
 *
 *          [6] Wikipedia, "Radeon R100 series": the R100's two pixel
 *              pipelines of three texture units, the RV100's one.
 *
 *          [7] AnandTech, "ATI Radeon VE 32MB" (2001), p. 2: the Radeon
 *              VE's single rendering pipeline, three texels a clock.
 *
 *          [8] Linux drivers/gpu/drm/radeon/radeon_state.c (GPL-2.0),
 *              radeon_cp_dispatch_clear: the R100's and RV100's
 *              3D_CLEAR_ZMASK units, and the R100's mask, whose bits 15,
 *              16, 31 and 32 alone "indicate clear".
 *
 *          [9] Mesa, src/mesa/drivers/dri/radeon/radeon_screen.c
 *              (RADEON_CHIPSET_BROKEN_STENCIL on "all original radeons
 *              (7200)", QD to QG, with RADEON_CHIPSET_DEPTH_ALWAYS_TILED,
 *              which the RV100 lacks) and radeon_state.c
 *              (radeonStencilOpSeparate: the R100's stencil-op bug).
 *
 *          [10] ATI Technologies, "Mobility M6 Pinout Specifications",
 *               June 2000: the pin and ROM straps (Tables 2-25 to 2-27).
 *
 *          [11] xf86-video-ati 6.9.0, src/radeon_driver.c
 *               RADEONChangeSurfaces (MIT licence): a depth surface for
 *               DRI on the R100, none on the RV100, "rv100 and probably
 *               the derivative igps don't have depth tiling on all the
 *               time?".
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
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
#include <86box/pci.h>
#include <86box/plat_unused.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

/* The chips. The RV100 reports revision 1 in CONFIG_CNTL, as a Radeon
   7000's register dump shows [4]. No R100 dump is public: the retail
   board's revision is 3. ATI's 7189 VXD maps PCI revision << 8 |
   CFG_ATI_REV_ID to a revision its OpenGL driver names by: 0 and 1
   "Prototype", A13 (2) "LE", 3 plain "Radeon", PCI revision 1 "SE"
   (RE: ATI2VXAG.VXD table at 7F60h, ATIO9XXX.DLL 69022B60h); Linux
   expects an R100 above A13 too (radeon_clocks.c). The R100 has two pixel
   pipelines, the RV100 one, each with three texture units [6][7]. The
   R100's memory is 128 bits wide in two channels, the RV100's 64 in
   one (vid_ati_radeon_mc.c). The RV100's Z mask has an entry a 16x16
   tile, which any mask bit keeps, its first entry counted 32 a tile
   (Catalyst 6.2 traces; the DRM's clear [8]); the R100's a dword of two
   8x8 tiles, each kept by its state bits [15:14] or [31:30] (00:
   cleared; the rest HiZ data), its first entry counted in tiles (the
   7189 driver's clears; the DRM's [8]). The R100's stencil ops have
   the bug Mesa works around [9], and it always writes its depth tiled,
   the RV100 in rows [9][11]. With DAC_8BIT_EN clear the R100's
   PALETTE_DATA takes 6 bits a channel in every mode [1], the RV100's only
   while the VGA drives the display: its BIOS writes 8-bit values there in
   extended modes (vid_ati_radeon_display.c). */
static const radeon_chip_t radeon_rv100 = {
    .ati_rev = 1, .pipes = 1, .channels = 1, .half_mode = 1, .ov0_coef = 12, .zmask = { 16, 16, 1, 32, 0xffffffff },
                     .pal6_vga = 1
};
static const radeon_chip_t radeon_r100 = {
    .ati_rev     = 3,
    .pipes       = 2,
    .channels    = 2,
    .tcl         = 1,
    .ov0_coef    = 15,
    .zmask       = { 16, 8, 2, 2, 0xc000 },
    .stencil_bug = 1,
    .depth_tiled = 1,
};

static const video_timings_t timing_radeon_pci = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
static const video_timings_t timing_radeon_agp = { .type = VIDEO_AGP, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

/* The boards: the chip, the BIOS image, the PCI identity, the bus, the
   clock, and the pad pair the monitor's connector has its DDC lines on. */
typedef struct radeon_board_t {
    const radeon_chip_t   *chip;
    const char            *rom_path;
    ati_pci_desc_t         pci;
    const video_timings_t *timing;
    int                    agp;         /* the memory controller's AGP window reaches the bus */
    double                 ref_freq_hz; /* Xtalin, as the BIOS's PLL table gives it */
    uint32_t               monitor_pad; /* GPIO_*_DDC */
    uint32_t               pin_straps;  /* CONFIG_XSTRAP: BUSCFG and ROMIDCFG */
} radeon_board_t;

enum {
    RADEON_BOARD_7000_PCI,
    RADEON_BOARD_7200_AGP
};

/* The Radeon 7000 PCI as lspci and the raw configuration bytes of a
   Diamond board show it [3]: STATUS 0290h, power management at 50h ending
   the list, the AGP block at 58h unlinked and without rates, SBA_EN
   reading 1 in AGP_COMMAND, PMC 0602h. ADAPTER_ID_W at 4Ch reads back the
   subsystem. COMMAND's high byte: SERR_EN and FAST_B2B_EN (M6 RRG:
   COMMAND). The BIOS's PLL table (the ROM header at word 48h, its PLL
   table at header + 30h) gives a 27.00 MHz reference. Its connector
   table (header + 50h) has the VGA connector on the primary DAC with DDC
   on GPIO_VGA_DDC, and a DVI-I connector on the TV DAC with DDC on
   GPIO_DVI_DDC; the monitor is on the VGA connector. */
static const radeon_board_t radeon_boards[] = {
    [RADEON_BOARD_7000_PCI] = {
                               .chip     = &radeon_rv100,
                               .rom_path = "roms/video/ati_radeon/radeon7000_pci.bin",
                               .pci      = {
                 .device_id       = 0x5159,
                 .status          = PCI_STATUS_L_CAPAB | PCI_STATUS_L_FAST_B2B,
                 .command_h       = PCI_COMMAND_H_SERR | PCI_COMMAND_H_FAST_B2B,
                 .adapter_id_w_rd = 1,
                 .lfb_size        = RADEON_LFB_SIZE,
                 .reg_size        = RADEON_REGS_SIZE,
                 .caps            = {
                                .agp_at           = ATI_PCI_RADEON_AGP_CAP,
                                .pm_at            = ATI_PCI_RADEON_PM_CAP,
                                .agp_rev          = 0x20,
                                .agp_unlinked     = 1,
                                .agp_status       = 0x2f000200,
                                .agp_command      = 0xff000107,
                                .agp_command_ones = 0x00000200,
                                .pmc              = 0x0602,
            },
        },
                               .timing      = &timing_radeon_pci,
                               .ref_freq_hz = 27000000.0,
                               .monitor_pad = RADEON_GPIO_VGA_DDC,
                               .pin_straps  = RADEON_XSTRAP_BUSCFG_PCI33 | RADEON_XSTRAP_ROMIDCFG_ST,
                               },
    /* The Radeon 7200 AGP (the retail Radeon 64MB DDR, BIOS 113-70702-100)
       as R100 AGP boards show it [5]: STATUS 02B0h, adding 66 MHz, the
       AGP block at 58h first in the list with x1, x2 and x4, a 512 KB
       register aperture. Its BIOS's PLL table gives a 27.00 MHz reference
       and its connector table the CRT on GPIO_VGA_DDC. */
    [RADEON_BOARD_7200_AGP] = {
                               .chip     = &radeon_r100,
                               .rom_path = "roms/video/ati_radeon/radeon7200_agp.bin",
                               .pci      = {
                 .device_id       = 0x5144,
                 .status          = PCI_STATUS_L_CAPAB | PCI_STATUS_L_66MHZ | PCI_STATUS_L_FAST_B2B,
                 .command_h       = PCI_COMMAND_H_SERR | PCI_COMMAND_H_FAST_B2B,
                 .adapter_id_w_rd = 1,
                 .lfb_size        = RADEON_LFB_SIZE,
                 .reg_size        = RADEON_R100_REGS_SIZE,
                 .caps            = {
                                .agp_at           = ATI_PCI_RADEON_AGP_CAP,
                                .pm_at            = ATI_PCI_RADEON_PM_CAP,
                                .agp_rev          = 0x20,
                                .agp_status       = 0x2f000207,
                                .agp_command      = 0xff000107,
                                .agp_command_ones = 0x00000200,
                                .pmc              = 0x0602,
            },
        },
                               .timing      = &timing_radeon_agp,
                               .agp         = 1,
                               .ref_freq_hz = 27000000.0,
                               .monitor_pad = RADEON_GPIO_VGA_DDC,
                               .pin_straps  = RADEON_XSTRAP_ROMIDCFG_ST,
                               },
};

/* ------------------------------------------------------------------ */
/* Video memory through BAR0, which mirrors it across its 128 MB.      */
/* ------------------------------------------------------------------ */
/* A host access reaches video memory through the surfaces
   (vid_ati_radeon_surface.c), which keep each octword whole: an access
   inside one reaches consecutive bytes, one across two goes a byte at a
   time. A byte swap moves each byte to another lane of its dword, so a
   swapped access goes a byte at a time too. */
static int
radeon_fb_split(radeon_t *dev, uint32_t addr, unsigned size)
{
    return (dev->surfaces && (((addr & 15) + size) > 16)) || ((size > 1) && dev->swaps && radeon_surface_swap(dev, addr));
}

/* The video memory byte a host access at addr reaches first. */
static uint32_t
radeon_fb_to(radeon_t *dev, uint32_t addr)
{
    const uint32_t offset = radeon_aper_offset(dev, addr);
    const uint32_t to     = dev->surfaces ? radeon_surface_translate(dev, offset) : offset;

    return (dev->swaps ? (to ^ radeon_surface_swap(dev, addr)) : to) & dev->vram_mask;
}

static uint32_t
radeon_fb_read(radeon_t *dev, uint32_t addr, unsigned size)
{
    uint32_t val = 0;
    uint32_t to;

    if (radeon_fb_split(dev, addr, size)) {
        for (unsigned i = 0; i < size; i++)
            val |= radeon_fb_read(dev, addr + i, 1) << (i * 8);
        return val;
    }
    radeon_surface_access(dev, addr, 0);
    to = radeon_fb_to(dev, addr);
    radeon_2d_read_access(dev, to, size);
    for (unsigned i = 0; i < size; i++)
        val |= (uint32_t) dev->svga.vram[(to + i) & dev->vram_mask] << (i * 8);
    if (dev->trace_fb)
        ati_trace_access(&dev->trace, ATI_TRACE_FB, 0, addr, size, val, 0);
    return val;
}

static void
radeon_fb_write(radeon_t *dev, uint32_t addr, uint32_t val, unsigned size)
{
    uint32_t to;

    if (radeon_fb_split(dev, addr, size)) {
        for (unsigned i = 0; i < size; i++)
            radeon_fb_write(dev, addr + i, (val >> (i * 8)) & 0xff, 1);
        return;
    }
    if (dev->trace_fb)
        ati_trace_access(&dev->trace, ATI_TRACE_FB, 1, addr, size, val, 0);
    radeon_surface_access(dev, addr, 1);
    to = radeon_fb_to(dev, addr);
    radeon_2d_access(dev, to, size);
    for (unsigned i = 0; i < size; i++)
        dev->svga.vram[(to + i) & dev->vram_mask] = (uint8_t) (val >> (i * 8));
    radeon_2d_written(dev, to, size);
    ati_mark_changed(&dev->svga, dev->vram_mask, to, size);
}

static uint8_t
radeon_lfb_readb(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return radeon_fb_read(dev, addr - dev->pci.bar[ATI_PCI_LFB], 1);
}

static uint16_t
radeon_lfb_readw(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return radeon_fb_read(dev, addr - dev->pci.bar[ATI_PCI_LFB], 2);
}

static uint32_t
radeon_lfb_readl(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return radeon_fb_read(dev, addr - dev->pci.bar[ATI_PCI_LFB], 4);
}

static void
radeon_lfb_writeb(uint32_t addr, uint8_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    radeon_fb_write(dev, addr - dev->pci.bar[ATI_PCI_LFB], val, 1);
}

static void
radeon_lfb_writew(uint32_t addr, uint16_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    radeon_fb_write(dev, addr - dev->pci.bar[ATI_PCI_LFB], val, 2);
}

static void
radeon_lfb_writel(uint32_t addr, uint32_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    radeon_fb_write(dev, addr - dev->pci.bar[ATI_PCI_LFB], val, 4);
}

/* The VGA window: the SVGA core's, the access flags told first
   (vid_ati_radeon_surface.c). While CRTC_EXT_CNTL's VGA_MEM_PS_EN pages
   it, A0000h-AFFFFh goes through the pages (vid_ati_vga.c) as long as
   MISC's RAM enable is on; the B0000h half of a 128 KB window keeps the
   VGA's decode (VGA_128KAP_PAGING, not modelled). */
static svga_t *
radeon_vga_access(radeon_t *dev, int write)
{
    radeon_surface_vga_access(dev, write);
    return &dev->svga;
}

static void
radeon_vga_window_access(void *priv, uint32_t addr, unsigned size, int write)
{
    (void) addr;
    (void) size;
    radeon_vga_access((radeon_t *) priv, write);
}

static int
radeon_vga_paged(const radeon_t *dev, uint32_t addr)
{
    return dev->vga_win.paged && (addr < 0xb0000) && (dev->svga.miscout & 0x02);
}

static uint8_t
radeon_vga_readb(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (radeon_vga_paged(dev, addr))
        return ati_vga_window_readb(addr, &dev->vga_win);
    return svga_read(addr, radeon_vga_access(dev, 0));
}

static uint16_t
radeon_vga_readw(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (radeon_vga_paged(dev, addr))
        return ati_vga_window_readw(addr, &dev->vga_win);
    return svga_readw(addr, radeon_vga_access(dev, 0));
}

static uint32_t
radeon_vga_readl(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (radeon_vga_paged(dev, addr))
        return ati_vga_window_readl(addr, &dev->vga_win);
    return svga_readl(addr, radeon_vga_access(dev, 0));
}

static void
radeon_vga_writeb(uint32_t addr, uint8_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (radeon_vga_paged(dev, addr))
        ati_vga_window_writeb(addr, val, &dev->vga_win);
    else
        svga_write(addr, val, radeon_vga_access(dev, 1));
}

static void
radeon_vga_writew(uint32_t addr, uint16_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (radeon_vga_paged(dev, addr))
        ati_vga_window_writew(addr, val, &dev->vga_win);
    else
        svga_writew(addr, val, radeon_vga_access(dev, 1));
}

static void
radeon_vga_writel(uint32_t addr, uint32_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (radeon_vga_paged(dev, addr))
        ati_vga_window_writel(addr, val, &dev->vga_win);
    else
        svga_writel(addr, val, radeon_vga_access(dev, 1));
}

/* VGA_MEM_PS_EN puts MEM_VGA_WP_SEL and _RP_SEL in force, each half of
   the window on a 32 KB page of video memory (M6 RRG: CRTC_EXT_CNTL and
   MEM_VGA_WP_SEL, pp. 2-213, 2-336). The BIOSes' VBE window function
   pages 64 KB window N as 2N and 2N+1 with VGA_ATI_LINEAR, 8N and 8N+4
   without (RE: Radeon 7000 PCI 113-85534-101 @c000:4fca, Radeon 7200
   113-70702-100 @c000:4789): a page is 32 KB of the window linear, 8 KB
   of it planar, which the core spreads over the four planes. */
void
radeon_vga_page(radeon_t *dev)
{
    const uint32_t ext = ati_regs_stored(&dev->regs, RADEON_CRTC_EXT_CNTL);

    ati_vga_window_page(&dev->vga_win, !!(ext & RADEON_VGA_MEM_PS_EN), ati_regs_stored(&dev->regs, RADEON_MEM_VGA_WP_SEL),
                        ati_regs_stored(&dev->regs, RADEON_MEM_VGA_RP_SEL), 0xfff,
                        (ext & RADEON_VGA_ATI_LINEAR) ? 0x8000 : 0x2000);
}

/* ------------------------------------------------------------------ */
/* The bus interface's registers: MM_INDEX, the configuration         */
/* registers and the configuration mirror.                             */
/* ------------------------------------------------------------------ */
/* MM_DATA reaches the register or, with MM_APER set, the video memory
   byte at MM_INDEX's address (M6 RRG: MM_INDEX). The index is a byte
   address; the access keeps MM_DATA's lanes. A write goes through the
   command FIFO as one to the register's own offset does
   (vid_ati_radeon_fifo.c). */
static int
radeon_mm_data_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    radeon_t      *dev   = (radeon_t *) regs->priv;
    const uint32_t index = ati_regs_stored(regs, RADEON_MM_INDEX);
    uint32_t       first;
    unsigned       size;

    (void) off;
    if (!(index & RADEON_MM_APER)) {
        *val = ati_regs_read(regs, ATI_TRACE_INDEX, index & RADEON_MM_ADDR, mask);
        return 1;
    }
    ati_regs_span(mask, &first, &size);
    *val = radeon_fb_read(dev, (index & RADEON_MM_ADDR & ~3u) + first, size) << (first * 8);
    return 1;
}

static int
radeon_mm_data_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t      *dev   = (radeon_t *) regs->priv;
    const uint32_t index = ati_regs_stored(regs, RADEON_MM_INDEX);
    uint32_t       first;
    unsigned       size;

    (void) off;
    if (!(index & RADEON_MM_APER)) {
        ati_regs_host_write(regs, ATI_TRACE_INDEX, index & RADEON_MM_ADDR, val, mask);
        return 1;
    }
    ati_regs_span(mask, &first, &size);
    radeon_fb_write(dev, (index & RADEON_MM_ADDR & ~3u) + first, val >> (first * 8), size);
    return 1;
}

/* The configuration space reads at F00h-FFFh (xf86-video-ati
   radeon_reg.h: the PCI mirror); writes there, as to the other read-only
   blocks, change nothing. */
static int
radeon_mirror_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = 0;
    for (int i = 0; i < 4; i++)
        *val |= (uint32_t) ati_pci_read(&dev->pci, (int) (off - RADEON_CONFIG_MIRROR + i)) << (i * 8);
    return 1;
}

static int
radeon_mirror_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    (void) regs;
    (void) off;
    (void) val;
    (void) mask;
    return 1;
}

static void radeon_vga_decode_update(radeon_t *dev);
static void radeon_rom_update(radeon_t *dev);

/* BUS_CNTL's BIOS_DIS_ROM hides the expansion ROM, and BUS_MASTER_DIS
   stops bus mastering (M6 RRG: BUS_CNTL, p. 2-10): a command stream that
   waits on the bus goes on once it clears (vid_ati_radeon_mc.c). */
static int
radeon_bus_cntl_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    radeon_rom_update(dev);
    radeon_cp_wait_check(dev);
    return 1;
}

/* CONFIG_CNTL: CFG_ATI_REV_ID is the chip's, CFG_VGA_RAM_EN mirrors
   MISC's RAM enable, and CFG_VGA_IO_DIS turns the legacy VGA I/O decode
   off (M6 RRG: CONFIG_CNTL, p. 2-6). */
static int
radeon_config_cntl_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = ati_regs_stored(regs, off) | ((uint32_t) dev->chip->ati_rev << RADEON_CFG_ATI_REV_SHIFT);
    if (dev->svga.miscout & 0x02)
        *val |= RADEON_CFG_VGA_RAM_EN;
    return 1;
}

static int
radeon_config_cntl_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_regs_store(regs, off, val, mask);
    radeon_vga_decode_update((radeon_t *) regs->priv);
    return 1;
}

static int
radeon_vga_page_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_regs_store(regs, off, val, mask);
    radeon_vga_page((radeon_t *) regs->priv);
    return 1;
}

/* The apertures as the BARs place them: frame buffer aperture 1 half of
   BAR0 above aperture 0, register aperture 1 in BAR2's upper half (REG_1_BASE
   with REG_APER_1_SELECT), no embedded memory (M6 RRG: CONFIG_APER_0_BASE
   to CONFIG_REG_APER_SIZE, pp. 2-6-2-7; the dumps [4] read APER_SIZE
   4000000h and REG_APER_SIZE 8000h on a 32 MB and a 64 MB board). */
static int
radeon_config_aper_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    switch (off) {
        case RADEON_CONFIG_APER_0_BASE:
            *val = dev->pci.bar[ATI_PCI_LFB];
            break;
        case RADEON_CONFIG_APER_1_BASE:
            *val = dev->pci.bar[ATI_PCI_LFB] + radeon_aper_size(dev);
            break;
        case RADEON_CONFIG_APER_SIZE:
            *val = radeon_aper_size(dev);
            break;
        case RADEON_CONFIG_REG_1_BASE:
            *val = dev->pci.bar[ATI_PCI_REGS] + RADEON_REG_APER_SIZE;
            break;
        case RADEON_CONFIG_REG_APER_SIZE:
            *val = RADEON_REG_APER_SIZE;
            break;
        default: /* CONFIG_MEMSIZE_EMBEDDED */
            *val = 0;
            break;
    }
    return 1;
}

/* CONFIG_XSTRAP reads the pin straps latched at reset, VGA_DISABLE on a
   secondary card, and the ROM's AP_SIZE; CONFIG_BONDS reads 0, as on
   every dump [4] [10]. */
int
radeon_rom_strap(const radeon_t *dev, uint32_t at)
{
    if (!dev->pci.has_rom || !dev->bios_rom.rom || (dev->bios_rom.sz <= (int) at))
        return -1;
    return dev->bios_rom.rom[at];
}

/* AP_SIZE, ROM 73h [5:4]; 00 with no ROM (M6 pinout Tables 2-25, 2-27). */
static unsigned
radeon_ap_size(const radeon_t *dev)
{
    const int strap = radeon_rom_strap(dev, RADEON_ROM_STRAP_AP_SIZE);

    return (strap < 0) ? 0 : (((unsigned) strap >> 4) & 3u);
}

/* BAR0's size by AP_SIZE: 00 128 MB, 01 256 MB, 10 64 MB (M6 pinout
   Table 2-25); the reserved 11 as 00 (modelled). Each aperture is half
   of it, as CONFIG_APER_SIZE reads on the dumps [4]. */
static const uint32_t ap_sizes[4] = { 0x08000000, 0x10000000, 0x04000000, 0x08000000 };

uint32_t
radeon_aper_size(const radeon_t *dev)
{
    return dev->pci.desc.lfb_size / 2;
}

static int
radeon_config_strap_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = 0;
    if (off != RADEON_CONFIG_XSTRAP)
        return 1;
    *val = dev->pin_straps;
    if (dev->pci.vga_disabled)
        *val |= RADEON_XSTRAP_VGA_DISABLE;
    *val |= radeon_ap_size(dev) << RADEON_XSTRAP_AP_SIZE_SHIFT;
    return 1;
}

static const ati_regs_block_t bus_blocks[] = {
    { RADEON_MM_DATA,            RADEON_MM_DATA,                 radeon_mm_data_read,      radeon_mm_data_write     },
    { RADEON_BUS_CNTL,           RADEON_BUS_CNTL,                NULL,                     radeon_bus_cntl_write    },
    { RADEON_MEM_VGA_WP_SEL,     RADEON_MEM_VGA_RP_SEL,          NULL,                     radeon_vga_page_write    },
    { RADEON_CONFIG_CNTL,        RADEON_CONFIG_CNTL,             radeon_config_cntl_read,  radeon_config_cntl_write },
    { RADEON_CONFIG_XSTRAP,      RADEON_CONFIG_BONDS,            radeon_config_strap_read, radeon_mirror_write      },
    { RADEON_CONFIG_APER_0_BASE, RADEON_CONFIG_MEMSIZE_EMBEDDED, radeon_config_aper_read,  radeon_mirror_write      },
    { RADEON_CONFIG_MIRROR,      RADEON_CONFIG_MIRROR_END,       radeon_mirror_read,       radeon_mirror_write      },
};

/* BIOS_0_SCRATCH to BIOS_7_SCRATCH are the BIOS's and the drivers'
   scratch pad (M6 RRG: BIOS_0_SCRATCH, p. 2-389), MEDIA_0_SCRATCH and
   MEDIA_1_SCRATCH two more (p. 2-391). CONFIG_MEMSIZE reads 0 until the
   video BIOS has sized video memory and written it (M6 RRG:
   CONFIG_MEMSIZE, p. 2-6); Linux and xf86-video-ati take 0 for a card the
   BIOS has not run on. HOST_PATH_CNTL resets to 0, as both dumps [4]
   read it, and keeps its fields, HP_TEST_RST_CNTL [31] among them (M6
   RRG: HOST_PATH_CNTL, p. 2-335). BUS_CNTL resets with bus
   mastering off; BUS_MSTR_RESET and BUS_FLUSH_BUF are write only and
   act on nothing the model buffers. BUS_CNTL1 resets with
   BUS2_STALE_DATA_TIMER Fh; [25:12] are no fields. HI_STAT's AGP_BUSY
   and BM_STATUS read 0: the bus interface is idle (pp. 2-10 to 2-12).
   SEPROM_CNTL1 resets with BYTE_CNT FFh and SCK_PRESCALE 4; its status
   bits read the serial ROM idle (p. 2-394). PAD_CTLR_STRENGTH resets to
   manual strengths, its readbacks [7:0] and [18:17] reading 0;
   PAD_CTLR_UPDATE to its rate, delay and thresholds (pp. 2-15, 2-16).
   SW_SEMAPHORE keeps 16 bits for software, HDP_DEBUG eight spare bits,
   MEM_VGA_WP_SEL and _RP_SEL two 12-bit pages (p. 2-336). */
static const ati_regs_def_t bus_defs[] = {
    { RADEON_MM_INDEX,            0,          0xffffffff               },
    { RADEON_BUS_CNTL,            0x880f4041, 0xfffffff9               },
    { RADEON_BUS_CNTL1,           0x000000f0, 0xfc000fff               },
    { RADEON_MEM_VGA_WP_SEL,      0,          0x0fff0fff               },
    { RADEON_MEM_VGA_RP_SEL,      0,          0x0fff0fff               },
    { RADEON_HI_STAT,             0,          0x00000007               },
    { RADEON_BM_STATUS,           0,          0                        },
    { RADEON_SEPROM_CNTL1,        0x04ff0000, 0xffff0e3f               },
    { RADEON_PAD_AGPINPUT_DELAY,  0,          0xffffffff               },
    { RADEON_PAD_CTLR_STRENGTH,   0x00010000, 0x1ff9ff00               },
    { RADEON_PAD_CTLR_UPDATE,     0x08180616, 0x1f1f1f1f               },
    { RADEON_BIOS_0_SCRATCH,      0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 4,  0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 8,  0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 12, 0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 16, 0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 20, 0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 24, 0,          0xffffffff               },
    { RADEON_BIOS_0_SCRATCH + 28, 0,          0xffffffff               },
    { RADEON_MEDIA_0_SCRATCH,     0,          0xffffffff               },
    { RADEON_MEDIA_0_SCRATCH + 4, 0,          0xffffffff               },
    { RADEON_CONFIG_CNTL,         0,          RADEON_CONFIG_CNTL_RW    },
    { RADEON_CONFIG_MEMSIZE,      0,          RADEON_CONFIG_MEMSIZE_RW },
    { RADEON_HOST_PATH_CNTL,      0,          RADEON_HOST_PATH_CNTL_RW },
    { RADEON_HDP_DEBUG,           0,          0x000000ff               },
    { RADEON_SW_SEMAPHORE,        0,          0x0000ffff               },
};

static const ati_regs_table_t radeon_bus_regs = {
    bus_blocks, sizeof(bus_blocks) / sizeof(bus_blocks[0]), bus_defs, sizeof(bus_defs) / sizeof(bus_defs[0])
};

/* The register file and the PLL file, each block's table. */
static const ati_regs_table_t *const radeon_reg_tables[] = { &radeon_bus_regs, &radeon_clock_regs, &radeon_mc_regs, &radeon_gpio_regs, &radeon_i2c_regs,
                                                             &radeon_irq_regs, &radeon_gart_regs, &radeon_dma_regs, &radeon_cp_regs,
                                                             &radeon_2d_regs, &radeon_3d_regs, &radeon_tcl_regs, &radeon_surface_regs, &radeon_display_regs, &radeon_ov0_regs,
                                                             &radeon_mpeg_regs };
static const ati_regs_table_t *const radeon_pll_tables[] = { &radeon_clock_pll };

/* ------------------------------------------------------------------ */
/* The register apertures: BAR2, and the I/O BAR's 256 bytes.           */
/* ------------------------------------------------------------------ */
/* BAR2's two halves both reach the register file. */
static uint32_t
radeon_reg_off(const radeon_t *dev, uint32_t addr)
{
    return (addr - dev->pci.bar[ATI_PCI_REGS]) & (RADEON_REG_APER_SIZE - 1);
}

static uint8_t
radeon_mmio_readb(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return ati_regs_cpu_read(&dev->regs, ATI_TRACE_MMIO, radeon_reg_off(dev, addr), 1);
}

static uint16_t
radeon_mmio_readw(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return ati_regs_cpu_read(&dev->regs, ATI_TRACE_MMIO, radeon_reg_off(dev, addr), 2);
}

static uint32_t
radeon_mmio_readl(uint32_t addr, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return ati_regs_cpu_read(&dev->regs, ATI_TRACE_MMIO, radeon_reg_off(dev, addr), 4);
}

static void
radeon_mmio_writeb(uint32_t addr, uint8_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_cpu_write(&dev->regs, ATI_TRACE_MMIO, radeon_reg_off(dev, addr), val, 1);
}

static void
radeon_mmio_writew(uint32_t addr, uint16_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_cpu_write(&dev->regs, ATI_TRACE_MMIO, radeon_reg_off(dev, addr), val, 2);
}

static void
radeon_mmio_writel(uint32_t addr, uint32_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_cpu_write(&dev->regs, ATI_TRACE_MMIO, radeon_reg_off(dev, addr), val, 4);
}

static uint8_t
radeon_io_inb(uint16_t port, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return ati_regs_cpu_read(&dev->regs, ATI_TRACE_IO, (uint32_t) (port - dev->io_mapped), 1);
}

static uint16_t
radeon_io_inw(uint16_t port, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return ati_regs_cpu_read(&dev->regs, ATI_TRACE_IO, (uint32_t) (port - dev->io_mapped), 2);
}

static uint32_t
radeon_io_inl(uint16_t port, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    return ati_regs_cpu_read(&dev->regs, ATI_TRACE_IO, (uint32_t) (port - dev->io_mapped), 4);
}

static void
radeon_io_outb(uint16_t port, uint8_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_cpu_write(&dev->regs, ATI_TRACE_IO, (uint32_t) (port - dev->io_mapped), val, 1);
}

static void
radeon_io_outw(uint16_t port, uint16_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_cpu_write(&dev->regs, ATI_TRACE_IO, (uint32_t) (port - dev->io_mapped), val, 2);
}

static void
radeon_io_outl(uint16_t port, uint32_t val, void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_cpu_write(&dev->regs, ATI_TRACE_IO, (uint32_t) (port - dev->io_mapped), val, 4);
}

/* ------------------------------------------------------------------ */
/* The VGA core.                                                       */
/* ------------------------------------------------------------------ */
/* Every CRTC index answers until a trace shows which do not. */
#define RADEON_VGA_CRTC_LAST 0x3f

static uint8_t
radeon_vga_in(uint16_t addr, void *priv)
{
    radeon_t *dev  = (radeon_t *) priv;
    svga_t   *svga = &dev->svga;
    uint8_t   val;

    addr = ati_vga_port(svga, addr);
    switch (addr) {
        case 0x3c7:
        case 0x3c8:
        case 0x3c9:
            val = radeon_display_vga_dac(dev) ? svga_in(addr, svga) : 0xff;
            break;
        case 0x3d4:
            val = svga->crtcreg;
            break;
        case 0x3d5:
            val = ati_vga_crtc_read(svga, RADEON_VGA_CRTC_LAST);
            break;
        default:
            val = svga_in(addr, svga);
            break;
    }
    ati_trace_access(&dev->trace, ATI_TRACE_VGA, 0, addr, 1, val, 0);
    return val;
}

static void
radeon_vga_out(uint16_t addr, uint8_t val, void *priv)
{
    radeon_t *dev  = (radeon_t *) priv;
    svga_t   *svga = &dev->svga;

    addr = ati_vga_port(svga, addr);
    ati_trace_access(&dev->trace, ATI_TRACE_VGA, 1, addr, 1, val, 0);
    switch (addr) {
        case 0x3d4:
            svga->crtcreg = val & RADEON_VGA_CRTC_LAST;
            break;
        case 0x3d5:
            ati_vga_crtc_write(svga, val, RADEON_VGA_CRTC_LAST);
            radeon_display_vga_crtc(dev, svga->crtcreg);
            break;
        case 0x3c7:
        case 0x3c8:
        case 0x3c9:
            if (!radeon_display_vga_dac(dev))
                break;
            svga_out(addr, val, svga);
            if (addr == 0x3c9)
                radeon_display_palette_touched(dev);
            break;
        default:
            svga_out(addr, val, svga);
            break;
    }
}

/* D3hot: the chip answers configuration cycles only (PCI Bus Power
   Management Interface 1.1), so every other decode closes until D0. */
static int
radeon_d3hot(const radeon_t *dev)
{
    return ati_pci_power_state(&dev->pci) == ATI_PCI_D3HOT;
}

/* The legacy VGA decodes, the ports and the window: on unless the board
   is a secondary one or in D3hot; the ports also off with
   CONFIG_CNTL.CFG_VGA_IO_DIS. */
static void
radeon_vga_decode_update(radeon_t *dev)
{
    const int vga = !dev->pci.vga_disabled && !radeon_d3hot(dev);

    ati_vga_decode(&dev->svga, vga && !(ati_regs_stored(&dev->regs, RADEON_CONFIG_CNTL) & RADEON_CFG_VGA_IO_DIS),
                   radeon_vga_in, radeon_vga_out, dev);
    if (vga)
        mem_mapping_enable(&dev->svga.mapping);
    else
        mem_mapping_disable(&dev->svga.mapping);
}

/* ------------------------------------------------------------------ */
/* The PCI decodes.                                                    */
/* ------------------------------------------------------------------ */
static void
radeon_update_mappings(radeon_t *dev)
{
    const uint8_t command = radeon_d3hot(dev) ? 0 : dev->pci.regs[PCI_REG_COMMAND];
    const int     mem     = command & PCI_COMMAND_MEM;

    if (mem && dev->pci.bar[ATI_PCI_LFB])
        mem_mapping_set_addr(&dev->lfb_mapping, dev->pci.bar[ATI_PCI_LFB], dev->pci.desc.lfb_size);
    else
        mem_mapping_disable(&dev->lfb_mapping);
    if (mem && dev->pci.bar[ATI_PCI_REGS])
        mem_mapping_set_addr(&dev->mmio_mapping, dev->pci.bar[ATI_PCI_REGS], dev->pci.desc.reg_size);
    else
        mem_mapping_disable(&dev->mmio_mapping);

    if (dev->io_mapped)
        io_removehandler(dev->io_mapped, RADEON_IO_SIZE, radeon_io_inb, radeon_io_inw, radeon_io_inl, radeon_io_outb,
                         radeon_io_outw, radeon_io_outl, dev);
    dev->io_mapped = 0;
    if ((command & PCI_COMMAND_IO) && dev->pci.bar[ATI_PCI_IO]) {
        dev->io_mapped = dev->pci.bar[ATI_PCI_IO];
        io_sethandler(dev->io_mapped, RADEON_IO_SIZE, radeon_io_inb, radeon_io_inw, radeon_io_inl, radeon_io_outb,
                      radeon_io_outw, radeon_io_outl, dev);
    }
}

/* The expansion ROM follows its BAR while BUS_CNTL's BIOS_DIS_ROM is
   clear; Linux clears it to read the ROM (radeon_bios.c,
   legacy_read_disabled_bios). */
static void
radeon_rom_update(radeon_t *dev)
{
    uint32_t base = ati_pci_rom_base(&dev->pci);

    if (!dev->pci.has_rom)
        return;
    if ((ati_regs_stored(&dev->regs, RADEON_BUS_CNTL) & RADEON_BIOS_DIS_ROM) || radeon_d3hot(dev))
        base = 0;
    if (base) {
        mem_mapping_set_addr(&dev->bios_rom.mapping, base, RADEON_ROM_SIZE);
        mem_mapping_enable(&dev->bios_rom.mapping);
    } else
        mem_mapping_disable(&dev->bios_rom.mapping);
}

static uint8_t
radeon_pci_read(UNUSED(int func), int addr, UNUSED(int len), void *priv)
{
    const radeon_t *dev = (radeon_t *) priv;

    return ati_pci_read(&dev->pci, addr);
}

static void
radeon_pci_write(UNUSED(int func), int addr, UNUSED(int len), uint8_t val, void *priv)
{
    radeon_t *dev     = (radeon_t *) priv;
    const int changed = ati_pci_write(&dev->pci, addr, val);

    if (changed & ATI_PCI_DECODE)
        radeon_update_mappings(dev);
    if (changed & ATI_PCI_ROM)
        radeon_rom_update(dev);
    /* BUS_MASTER_EN: a command stream that waits on the bus goes on once
       it is set (vid_ati_radeon_mc.c). */
    if (changed & ATI_PCI_COMMAND)
        radeon_cp_wait_check(dev);
    /* The power state: the decodes in D3hot, the DAC outside D0. */
    if (changed & ATI_PCI_POWER) {
        radeon_update_mappings(dev);
        radeon_rom_update(dev);
        radeon_vga_decode_update(dev);
        radeon_display_power(dev);
    }
}

/* ------------------------------------------------------------------ */
/* Lifecycle.                                                          */
/* ------------------------------------------------------------------ */
static void
radeon_reset(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_pci_subsys_straps(&dev->pci, 0, dev->pci.has_rom ? dev->bios_rom.rom : NULL,
                          dev->pci.has_rom ? dev->bios_rom.sz : 0, RADEON_ROM_STRAP_SUBSYS);
    dev->pci.desc.lfb_size = ap_sizes[radeon_ap_size(dev)];
    ati_pci_reset(&dev->pci);
    radeon_update_mappings(dev);
    radeon_rom_update(dev);
    ati_trace_flush(&dev->trace);
    ati_regs_reset(&dev->regs);
    ati_regs_reset(&dev->pll);
    radeon_vga_page(dev);
    radeon_mc_reset(dev);
    radeon_vga_decode_update(dev);
    radeon_clock_reset(dev);
    radeon_gpio_reset(dev);
    radeon_i2c_reset(dev);
    radeon_irq_reset(dev);
    radeon_gart_reset(dev);
    radeon_dma_reset(dev);
    radeon_cp_reset(dev);
    radeon_fifo_reset(dev);
    radeon_engine_reset(dev);
    radeon_2d_reset(dev);
    radeon_surface_reset(dev);
    radeon_display_reset(dev);
    radeon_ov0_reset(dev);
    radeon_mpeg_reset(dev);
}

static void *
radeon_init(const device_t *info)
{
    radeon_t             *dev   = calloc(1, sizeof(radeon_t));
    const radeon_board_t *board = &radeon_boards[info->local];
    const char           *trace = getenv("BOX_VIDEO_TRACE");

    dev->chip             = board->chip;
    dev->pci.desc         = board->pci;
    dev->ref_freq_hz      = board->ref_freq_hz;
    dev->agp              = board->agp;
    dev->pin_straps       = board->pin_straps;
    dev->pci.has_rom      = 1;
    dev->pci.vga_disabled = device_get_instance() > 1;
    dev->vram_size        = (uint32_t) device_get_config_int("memory") << 20;
    dev->vram_mask        = dev->vram_size - 1;
    dev->render_threads   = device_get_config_int("render_threads");
    if (dev->render_threads < 1)
        dev->render_threads = 1;

    /* BOX_VIDEO_TRACE logs every access; with "fb" in it, video memory's
       too. */
    dev->trace.chip = "RADEON";
    dev->trace.on   = trace != NULL;
    dev->trace_fb   = trace && strstr(trace, "fb");
    if (!ati_regs_init(&dev->regs, RADEON_REGS_SIZE, radeon_reg_tables,
                       sizeof(radeon_reg_tables) / sizeof(radeon_reg_tables[0]), dev)
        || !ati_regs_init(&dev->pll, RADEON_PLL_SIZE, radeon_pll_tables,
                          sizeof(radeon_pll_tables) / sizeof(radeon_pll_tables[0]), dev)) {
        ati_regs_close(&dev->regs);
        free(dev);
        return NULL;
    }
    dev->regs.trace = &dev->trace;
    dev->regs.queue = radeon_fifo_write;
    dev->pll.trace  = &dev->trace;

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, board->timing);
    svga_init(info, &dev->svga, dev, dev->vram_size, radeon_recalctimings, radeon_vga_in, radeon_vga_out, NULL, radeon_ov0_draw);
    mem_mapping_set_handler(&dev->svga.mapping, radeon_vga_readb, radeon_vga_readw, radeon_vga_readl, radeon_vga_writeb,
                            radeon_vga_writew, radeon_vga_writel);
    mem_mapping_set_p(&dev->svga.mapping, dev);
    ati_vga_window_init(&dev->vga_win, &dev->svga, radeon_vga_window_access, NULL, dev);
    if (!radeon_2d_init(dev))
        fatal("Radeon: no gfx3d backend for the 2D engine\n");
    radeon_engine_init(dev);
    radeon_cp_init(dev);
    radeon_display_init(dev);
    if (dev->pci.vga_disabled)
        mem_mapping_disable(&dev->svga.mapping);

    mem_mapping_add(&dev->lfb_mapping, 0, 0, radeon_lfb_readb, radeon_lfb_readw, radeon_lfb_readl, radeon_lfb_writeb,
                    radeon_lfb_writew, radeon_lfb_writel, NULL, MEM_MAPPING_EXTERNAL, dev);
    mem_mapping_add(&dev->mmio_mapping, 0, 0, radeon_mmio_readb, radeon_mmio_readw, radeon_mmio_readl,
                    radeon_mmio_writeb, radeon_mmio_writew, radeon_mmio_writel, NULL, MEM_MAPPING_EXTERNAL, dev);
    mem_mapping_disable(&dev->lfb_mapping);
    mem_mapping_disable(&dev->mmio_mapping);

    /* The video BIOS behind the expansion ROM BAR, loaded with its
       mapping off: the system BIOS maps it through the BAR during POST,
       then shadows and runs it. */
    rom_init(&dev->bios_rom, board->rom_path, 0xc0000, RADEON_ROM_SIZE, RADEON_ROM_SIZE - 1, 0, MEM_MAPPING_EXTERNAL);
    mem_mapping_disable(&dev->bios_rom.mapping);

    radeon_gpio_init(dev, board->monitor_pad);
    radeon_i2c_init(dev);
    radeon_ov0_init(dev);
    /* No slot yet: the reset's INTA update must reach no card. */
    dev->pci_slot = PCI_CARD_INVALID;
    radeon_reset(dev);
    pci_add_card(dev->agp ? PCI_ADD_AGP : PCI_ADD_NORMAL, radeon_pci_read, radeon_pci_write, dev, &dev->pci_slot);
    return dev;
}

static void
radeon_close(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_trace_flush(&dev->trace);
    radeon_gpio_close(dev);
    radeon_i2c_close(dev);
    radeon_2d_close(dev);
    radeon_3d_close(dev);
    radeon_ov0_close(dev);
    svga_close(&dev->svga);
    ati_regs_close(&dev->regs);
    ati_regs_close(&dev->pll);
    free(dev);
}

static int
radeon_7000_pci_available(void)
{
    return rom_present(radeon_boards[RADEON_BOARD_7000_PCI].rom_path);
}

static int
radeon_7200_agp_available(void)
{
    return rom_present(radeon_boards[RADEON_BOARD_7200_AGP].rom_path);
}

static void
radeon_speed_changed(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    svga_recalctimings(&dev->svga);
}

static void
radeon_force_redraw(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    dev->svga.fullchange = dev->svga.monitor->mon_changeframecount;
}

/* clang-format off */
static const device_config_t radeon_7000_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 32,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "32 MB", .value = 32 },
            { .description = "64 MB", .value = 64 },
            { .description = ""                   }
        },
        .bios           = { { 0 } }
    },
    ATI_RENDER_THREADS_CONFIG
    { .name = "", .description = "", .type = CONFIG_END }
};

static const device_config_t radeon_7200_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 64,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "32 MB", .value = 32 },
            { .description = "64 MB", .value = 64 },
            { .description = ""                   }
        },
        .bios           = { { 0 } }
    },
    ATI_RENDER_THREADS_CONFIG
    { .name = "", .description = "", .type = CONFIG_END }
};

const device_t ati_radeon7000_pci_device = {
    .name          = "ATI Radeon 7000 PCI",
    .internal_name = "ati_radeon7000_pci",
    .flags         = DEVICE_PCI,
    .local         = RADEON_BOARD_7000_PCI,
    .init          = radeon_init,
    .close         = radeon_close,
    .reset         = radeon_reset,
    .available     = radeon_7000_pci_available,
    .speed_changed = radeon_speed_changed,
    .force_redraw  = radeon_force_redraw,
    .config        = radeon_7000_config
};

const device_t ati_radeon7200_agp_device = {
    .name          = "ATI Radeon 7200 AGP",
    .internal_name = "ati_radeon7200_agp",
    .flags         = DEVICE_AGP,
    .local         = RADEON_BOARD_7200_AGP,
    .init          = radeon_init,
    .close         = radeon_close,
    .reset         = radeon_reset,
    .available     = radeon_7200_agp_available,
    .speed_changed = radeon_speed_changed,
    .force_redraw  = radeon_force_redraw,
    .config        = radeon_7200_config
};
/* clang-format on */
