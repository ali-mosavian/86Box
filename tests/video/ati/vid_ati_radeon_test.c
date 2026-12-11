/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Radeon 7000 PCI (vid_ati_radeon.c) through its bus hooks,
 *          on the Rage 128 harness's host stubs: the configuration space
 *          the board shows, the decodes its BARs open, the register file
 *          with the MM_INDEX, PLL and configuration windows, video memory
 *          mirrored across BAR0, the clock generator's test counter
 *          (vid_ati_radeon_clock.c), the memory controller's status
 *          (vid_ati_radeon_mc.c), the DDC pads (vid_ati_radeon_gpio.c),
 *          the multimedia I2C master (vid_ati_i2c_master.c), the
 *          interrupt block (vid_ati_radeon_irq.c), the engines' address
 *          space and the PCI GART (vid_ati_radeon_mc.c,
 *          vid_ati_radeon_gart.c), the host apertures' surfaces
 *          (vid_ati_radeon_surface.c), the DMA channels
 *          (vid_ati_radeon_dma.c), the command processor
 *          (vid_ati_radeon_cp.c), and the trace.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/i2c.h>
#include <86box/pci.h>
#include "../../../src/video/ati/vid_ati_radeon_3d.h"
#include <86box/vid_svga_render.h>
#include "cpu.h"

cpu_state_t cpu_state;

/* From the harness's host stubs. */
extern uint8_t (*harness_pci_read)(int func, int addr, int len, void *priv);
extern void (*harness_pci_write)(int func, int addr, int len, uint8_t val, void *priv);
extern int      harness_cfg_memory_mb;
extern int      harness_cfg_render_threads;
extern int      harness_cfg_instance;
extern int      harness_io_count(uint16_t port);
extern int      harness_irq_level;
extern uint64_t harness_svga_port_calls;
extern uint8_t  harness_pci_add_type;
extern uint8_t *ram;
extern void     harness_ram_alloc(void);

extern const device_t ati_radeon7000_pci_device;
extern const device_t ati_radeon7200_agp_device;

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

static char     lines[256][160];
static unsigned nlines;

void
always_log(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    if (nlines < (sizeof(lines) / sizeof(lines[0])))
        vsnprintf(lines[nlines++], sizeof(lines[0]), fmt, ap);
    va_end(ap);
}

static int
logged(const char *want)
{
    for (unsigned i = 0; i < nlines; i++) {
        if (!strcmp(lines[i], want))
            return 1;
    }
    fprintf(stderr, "not logged: \"%s\"", want);
    return 0;
}

#define LFB  0xe0000000
#define REGS 0xe8000000
#define IO   0xd000

static radeon_t *dev;

static uint32_t
cfg32(int addr)
{
    uint32_t v = 0;

    for (int i = 0; i < 4; i++)
        v |= (uint32_t) harness_pci_read(0, addr + i, 1, dev) << (i * 8);
    return v;
}

static void
cfg_wr32(int addr, uint32_t val)
{
    for (int i = 0; i < 4; i++)
        harness_pci_write(0, addr + i, 1, (uint8_t) (val >> (i * 8)), dev);
}

static uint32_t
rd(uint32_t off)
{
    return dev->mmio_mapping.read_l(REGS + off, dev);
}

static void
wr(uint32_t off, uint32_t val)
{
    dev->mmio_mapping.write_l(REGS + off, val, dev);
}

/* Bus mastering on as POST and the drivers leave it: the machine BIOS
   sets COMMAND's BUS_MASTER_EN, and the video BIOS and every traced
   driver write BUS_CNTL with BUS_MASTER_DIS clear. */
static void
bus_master_on(void)
{
    harness_pci_write(0, 0x04, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM | PCI_COMMAND_L_BM, dev);
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) & ~RADEON_BUS_MASTER_DIS);
}

static void
open_sized_card(const device_t *card, const char *trace, int memory_mb)
{
    if (trace)
        setenv("BOX_VIDEO_TRACE", trace, 1);
    else
        unsetenv("BOX_VIDEO_TRACE");
    nlines                = 0;
    harness_cfg_memory_mb = memory_mb;
    dev                   = card->init(card);
}

static void
open_card(const device_t *card, const char *trace)
{
    open_sized_card(card, trace, 32);
}

static void
open_board(const char *trace)
{
    open_card(&ati_radeon7000_pci_device, trace);
}

/* The board as lspci shows a Radeon 7000 PCI, and the decodes its BARs
   size to. */
static void
config_tests(void)
{
    open_board(NULL);
    CHECK(harness_pci_add_type == PCI_ADD_NORMAL);
    CHECK(cfg32(0x00) == 0x51591002 && cfg32(0x08) == 0x03000000);
    CHECK(cfg32(0x04) == 0x02900080);
    CHECK(cfg32(0x2c) == 0x51591002 && cfg32(0x4c) == 0x51591002);
    CHECK(cfg32(0x34) == 0x50 && cfg32(0x50) == 0x06020001 && cfg32(0x58) == 0x00205002);
    CHECK(cfg32(0x5c) == 0x2f000200 && cfg32(0x60) == 0x00000200);
    CHECK(cfg32(0x3c) == 0x000801ff);

    for (int addr = 0x10; addr <= 0x18; addr += 4)
        cfg_wr32(addr, 0xffffffff);
    cfg_wr32(0x30, 0xffffffff);
    CHECK(cfg32(0x10) == 0xf8000008 && cfg32(0x14) == 0xffffff01 && cfg32(0x18) == 0xffff0000);
    CHECK(cfg32(0x30) == 0xfffe0001);

    /* The decodes open with COMMAND. */
    cfg_wr32(0x10, LFB);
    cfg_wr32(0x14, IO | 1);
    cfg_wr32(0x18, REGS);
    CHECK(!dev->lfb_mapping.enable && !dev->mmio_mapping.enable && !harness_io_count(IO));
    harness_pci_write(0, 0x04, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, dev);
    CHECK(dev->lfb_mapping.enable && dev->lfb_mapping.base == LFB && dev->lfb_mapping.size == RADEON_LFB_SIZE);
    CHECK(dev->mmio_mapping.enable && dev->mmio_mapping.base == REGS && dev->mmio_mapping.size == RADEON_REGS_SIZE);
    CHECK(harness_io_count(IO) == 1 && harness_io_count(IO + 0xff) == 1 && !harness_io_count(IO + 0x100));
    harness_pci_write(0, 0x04, 1, 0, dev);
    CHECK(!dev->lfb_mapping.enable && !dev->mmio_mapping.enable && !harness_io_count(IO));
    ati_radeon7000_pci_device.close(dev);
}

/* The Radeon 7200 (R100) on AGP, as lspci shows R100 AGP boards: STATUS
   02B0h with 66 MHz, the AGP block at 58h first in the list with x1, x2
   and x4 and SBA, power management after it, and a 512 KB register
   aperture, the register file repeating through it. Its memory
   controller's AGP window reaches the bus at AGP_BASE. Its chip is the
   retail board's: CFG_ATI_REV_ID 3 under PCI revision 0, which ATI's
   7189 drivers name "Radeon"; A13 (2) they name "Radeon LE". */
static void
r100_agp_tests(void)
{
    uint8_t b[2];

    open_card(&ati_radeon7200_agp_device, NULL);
    CHECK(harness_pci_add_type == PCI_ADD_AGP);
    CHECK(cfg32(0x00) == 0x51441002 && cfg32(0x08) == 0x03000000);
    CHECK(cfg32(0x04) == 0x02b00080);
    CHECK(cfg32(0x34) == 0x58 && cfg32(0x58) == 0x00205002 && cfg32(0x50) == 0x06020001);
    CHECK(cfg32(0x5c) == 0x2f000207 && cfg32(0x60) == 0x00000200);
    cfg_wr32(0x18, 0xffffffff);
    CHECK(cfg32(0x18) == 0xfff80000);
    cfg_wr32(0x10, LFB);
    cfg_wr32(0x14, IO | 1);
    cfg_wr32(0x18, REGS);
    harness_pci_write(0, 0x04, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, dev);
    CHECK(dev->mmio_mapping.enable && dev->mmio_mapping.size == 0x80000);
    wr(RADEON_BIOS_0_SCRATCH, 0x1234);
    CHECK(dev->mmio_mapping.read_l(REGS + 0x48000 + RADEON_BIOS_0_SCRATCH, dev) == 0x1234);
    CHECK((rd(RADEON_CONFIG_CNTL) >> RADEON_CFG_ATI_REV_SHIFT & 0xf) == 3);

    /* AGP_BASE [21:0] are hardwired 0 (M6 RRG p. 2-69). */
    harness_ram_alloc();
    bus_master_on();
    ram[0x400010] = 0x77;
    wr(RADEON_MC_FB_LOCATION, 0xe3ffe000);
    wr(RADEON_MC_AGP_LOCATION, 0xefffe800);
    wr(RADEON_AGP_BASE, 0x12345678);
    CHECK(rd(RADEON_AGP_BASE) == 0x12000000);
    wr(RADEON_AGP_BASE, 0x00400000);
    radeon_mc_read(dev, 0xe8000010, b, 1);
    CHECK(b[0] == 0x77);
    b[1] = 0x5a;
    radeon_mc_write(dev, 0xe8000020, &b[1], 1);
    CHECK(ram[0x400020] == 0x5a);

    /* Bus mastering off, the AGP window is out of reach too. */
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) | RADEON_BUS_MASTER_DIS);
    radeon_mc_read(dev, 0xe8000010, b, 1);
    CHECK(b[0] == 0);
    ati_radeon7200_agp_device.close(dev);
}

static void
decode_bars(void)
{
    cfg_wr32(0x10, LFB);
    cfg_wr32(0x14, IO | 1);
    cfg_wr32(0x18, REGS);
    harness_pci_write(0, 0x04, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, dev);
}

static void
open_decoded_card(const device_t *card, const char *trace)
{
    open_card(card, trace);
    decode_bars();
}

/* The video BIOSes' memory sizing (Radeon 7200 113-70702-100 @c000:a2e2,
   its table at c000:0349; the 7000's runs the same walk): for each of
   the table's mappings, MEM_CNTL's byte at lane set to it, a pattern
   every 2 MB of what it maps through MM_INDEX and MM_DATA; the first
   whose patterns all read back sizes the channel, in MB. */
static unsigned
bios_sized_mb(uint32_t cntl, unsigned lane)
{
    static const uint8_t table[][2] = {
        { 0x20, 0x2e },
        { 0x20, 0xad },
        { 0x10, 0x2d },
        { 0x10, 0xa9 },
        { 0x08, 0x29 },
        { 0x08, 0xa5 },
        { 0x08, 0x25 },
        { 0x10, 0x8d },
        { 0x08, 0x0d },
        { 0x08, 0x89 },
        { 0x04, 0x09 },
    };

    for (unsigned t = 0; t < sizeof(table) / sizeof(table[0]); t++) {
        unsigned k;

        wr(RADEON_MEM_CNTL, (cntl & ~(0xffu << (lane * 8))) | ((uint32_t) table[t][1] << (lane * 8)));
        for (k = 0; k < table[t][0]; k++) {
            wr(RADEON_MM_INDEX, RADEON_MM_APER | (k << 21));
            wr(RADEON_MM_DATA, 0xaaaaaaaa + k * 0x11111111);
        }
        for (k = 0; k < table[t][0]; k++) {
            wr(RADEON_MM_INDEX, RADEON_MM_APER | (k << 21));
            if (rd(RADEON_MM_DATA) != 0xaaaaaaaa + k * 0x11111111)
                break;
        }
        if (k == table[t][0])
            return 2 * k;
    }
    return 0;
}

/* The memory MEM_CNTL's channels reach. The R100's BIOS sizes channel A
   alone (MEM_CNTL as its init leaves it, 20002000h), then B alone
   (MEM_USE_B_CH_ONLY), each holding half the board's memory, and writes
   the sum to CONFIG_MEMSIZE: a board of 64 MB must size as 64, not as
   two channels of 64 (T21: the driver then placed textures past the
   memory). With both channels every address up to the memory's top is
   its own. The RV100's one channel holds all of it. */
static void
mc_channel_tests(void)
{
    static const struct {
        const device_t *card;
        int             memory_mb;
        unsigned        a_mb, b_mb;
    } boards[] = {
        { &ati_radeon7200_agp_device, 64, 32, 32 },
        { &ati_radeon7200_agp_device, 32, 16, 16 },
        { &ati_radeon7000_pci_device, 64, 64, 0  },
        { &ati_radeon7000_pci_device, 32, 32, 0  },
    };

    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) {
        const int r100 = boards[i].card == &ati_radeon7200_agp_device;

        open_sized_card(boards[i].card, NULL, boards[i].memory_mb);
        decode_bars();
        CHECK(rd(RADEON_MEM_CNTL) == 0);
        CHECK(bios_sized_mb(0x20002000, 1) == boards[i].a_mb);
        if (r100) {
            CHECK(bios_sized_mb(0x20000002 | (rd(RADEON_MEM_CNTL) & 0xff00), 3) == boards[i].b_mb);
            /* Both channels: the first mapping's 64 MB of patterns read back
               only where the board has 64 MB. */
            CHECK(bios_sized_mb(0x2d002d01, 1) == (unsigned) boards[i].memory_mb);
        }
        boards[i].card->close(dev);
    }
}

static void
open_decoded(const char *trace)
{
    open_decoded_card(&ati_radeon7000_pci_device, trace);
}

/* The register file, its windows, and video memory. */
static void
register_tests(void)
{
    open_decoded(NULL);

    /* An unmodelled register keeps what is written, lane by lane. */
    wr(0x0154, 0x12345678);
    dev->mmio_mapping.write_b(REGS + 0x0155, 0xab, dev);
    CHECK(rd(0x0154) == 0x1234ab78);

    /* MM_DATA reaches the register at MM_INDEX, or with MM_APER the video
       memory there. */
    wr(RADEON_MM_INDEX, 0x0154);
    CHECK(rd(RADEON_MM_DATA) == 0x1234ab78);
    wr(RADEON_MM_DATA, 0xcafef00d);
    CHECK(rd(0x0154) == 0xcafef00d);
    wr(RADEON_MM_INDEX, RADEON_MM_APER | 0x100);
    wr(RADEON_MM_DATA, 0x44332211);
    dev->mmio_mapping.write_b(REGS + RADEON_MM_DATA + 2, 0x99, dev);
    CHECK(dev->svga.vram[0x100] == 0x11 && dev->svga.vram[0x102] == 0x99 && dev->svga.vram[0x103] == 0x44);
    CHECK(dev->mmio_mapping.read_w(REGS + RADEON_MM_DATA + 2, dev) == 0x4499);

    /* CLOCK_CNTL_DATA reaches the PLL register CLOCK_CNTL_INDEX selects,
       and takes a write only with PLL_WR_EN. */
    wr(RADEON_CLOCK_CNTL_INDEX, 0x0d);
    wr(RADEON_CLOCK_CNTL_DATA, 0);
    CHECK(rd(RADEON_CLOCK_CNTL_DATA) == 0xfffffff8);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_INDEX, 0x0d | RADEON_PLL_WR_EN, dev);
    wr(RADEON_CLOCK_CNTL_DATA, 0x00ff8000);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_DATA + 3, 0x07, dev);
    CHECK(rd(RADEON_CLOCK_CNTL_DATA) == 0x07ff8000 && ati_regs_stored(&dev->pll, 0x0d << 2) == 0x07ff8000);
    dev->mmio_mapping.write_w(REGS + RADEON_CLOCK_CNTL_INDEX, 0x0302, dev);
    CHECK((rd(RADEON_CLOCK_CNTL_INDEX) & 0xffff) == 0x0302);
    wr(RADEON_CLOCK_CNTL_INDEX, 0xffffffff);
    CHECK(rd(RADEON_CLOCK_CNTL_INDEX) == RADEON_PLL_INDEX_RW);

    /* The BIOS scratch registers keep what is written. */
    for (uint32_t off = RADEON_BIOS_0_SCRATCH; off <= RADEON_BIOS_0_SCRATCH + 28; off += 4)
        wr(off, 0xa5000000 | off);
    CHECK(rd(RADEON_BIOS_0_SCRATCH) == 0xa5000010 && rd(RADEON_BIOS_0_SCRATCH + 28) == 0xa500002c);

    /* The configuration space at F00h, read only. */
    CHECK(rd(0x0f00) == 0x51591002 && rd(0x0f34) == 0x50 && rd(0x0f10) == LFB + 8);
    wr(0x0f2c, 0);
    CHECK(rd(0x0f2c) == 0x51591002);

    /* Video memory through BAR0, mirrored past the memory fitted. */
    dev->lfb_mapping.write_l(LFB + 0x200, 0x87654321, dev);
    CHECK(dev->svga.vram[0x200] == 0x21 && dev->svga.vram[0x203] == 0x87);
    CHECK(dev->lfb_mapping.read_l(LFB + (32 << 20) + 0x200, dev) == 0x87654321);
    CHECK(dev->lfb_mapping.read_w(LFB + 0x201, dev) == 0x6543);
    ati_radeon7000_pci_device.close(dev);
}

/* The CONFIG block as the Catalyst 6.2 VXD reads it before it maps the
   frame buffer, with the values of running boards (radeontool dumps):
   the apertures after the BARs, the chip's revision, MISC's RAM enable,
   the legacy VGA decode CFG_VGA_IO_DIS switches off, and the second
   register aperture in BAR2's upper half. */
static void
config_block_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_CONFIG_APER_0_BASE) == LFB && rd(RADEON_CONFIG_APER_1_BASE) == LFB + 0x04000000);
    CHECK(rd(RADEON_CONFIG_APER_SIZE) == 0x04000000 && rd(RADEON_CONFIG_REG_APER_SIZE) == 0x8000);
    CHECK(rd(RADEON_CONFIG_REG_1_BASE) == REGS + 0x8000 && rd(RADEON_CONFIG_MEMSIZE_EMBEDDED) == 0);
    wr(RADEON_CONFIG_APER_SIZE, 0);
    CHECK(rd(RADEON_CONFIG_APER_SIZE) == 0x04000000);

    dev->svga.miscout = 0x63; /* the harness's svga_out keeps nothing */
    CHECK(rd(RADEON_CONFIG_CNTL) == 0x00010100);
    CHECK(harness_io_count(0x3c0) == 1 && harness_io_count(0x3df) == 1);
    wr(RADEON_CONFIG_CNTL, 0xffffffff);
    CHECK(rd(RADEON_CONFIG_CNTL) == 0x00010330);
    CHECK(!harness_io_count(0x3c0) && !harness_io_count(0x3d4));
    wr(RADEON_CONFIG_CNTL, 0);
    CHECK(rd(RADEON_CONFIG_CNTL) == 0x00010100 && harness_io_count(0x3c0) == 1);

    wr(RADEON_HOST_PATH_CNTL, 0xffffffff);
    CHECK(rd(RADEON_HOST_PATH_CNTL) == RADEON_HOST_PATH_CNTL_RW);

    wr(RADEON_BIOS_0_SCRATCH, 0x1234);
    CHECK(rd(0x8000 + RADEON_BIOS_0_SCRATCH) == 0x1234);
    ati_radeon7000_pci_device.close(dev);
}

/* CONFIG_XSTRAP reads the straps latched at reset: the board's pins
   (BUSCFG PCI 33 MHz on the 7000, AGP on the 7200; ROMIDCFG the serial
   ROM), VGA_DISABLE on a secondary card and AP_SIZE from ROM 73h [5:4]
   (M6 pinout Tables 2-25 and 2-27). It and CONFIG_BONDS ignore writes. */
static void
strap_tests(void)
{
    static uint8_t rom[RADEON_ROM_SIZE];

    open_decoded(NULL);
    CHECK(rd(RADEON_CONFIG_XSTRAP) == 0x05600000);
    wr(RADEON_CONFIG_XSTRAP, 0xfa9fffff);
    CHECK(rd(RADEON_CONFIG_XSTRAP) == 0x05600000);
    wr(RADEON_CONFIG_BONDS, 0xffffffff);
    CHECK(rd(RADEON_CONFIG_BONDS) == 0);

    rom[0x73]             = 0x20; /* AP_SIZE 10: 64 MB */
    dev->bios_rom.rom     = rom;
    dev->bios_rom.sz      = sizeof(rom);
    dev->pci.vga_disabled = 1;
    ati_radeon7000_pci_device.reset(dev);
    CHECK(rd(RADEON_CONFIG_XSTRAP) == 0x05620001);
    dev->bios_rom.rom = NULL;
    ati_radeon7000_pci_device.close(dev);

    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    CHECK(rd(RADEON_CONFIG_XSTRAP) == 0x00600000);
    ati_radeon7200_agp_device.close(dev);
}

/* A second board is the secondary card, its VGA_DISABLE strap set:
   CONFIG_XSTRAP [0] reads 1 (M6 RRG p. 2-386), SUB_CLASS_INF 80h, an
   extended graphics controller (p. 2-5), and it decodes no VGA ports or
   memory, with CFG_VGA_IO_DIS clear too; its ROM answers at its BAR. */
static void
secondary_card_tests(void)
{
    harness_cfg_instance = 2;
    open_decoded(NULL);
    CHECK(harness_pci_read(0, 0x0a, 1, dev) == 0x80 && (rd(RADEON_CONFIG_XSTRAP) & 1));
    CHECK(!harness_io_count(0x3c0) && !harness_io_count(0x3d4) && !dev->svga.mapping.enable);
    wr(RADEON_CONFIG_CNTL, 0);
    CHECK(!harness_io_count(0x3c0) && !dev->svga.mapping.enable);
    cfg_wr32(0x30, 0x000e0001);
    CHECK(dev->bios_rom.mapping.enable && dev->bios_rom.mapping.base == 0x000e0000);
    ati_radeon7000_pci_device.close(dev);

    harness_cfg_instance = 1;
    open_decoded(NULL);
    CHECK(harness_pci_read(0, 0x0a, 1, dev) == 0x00 && !(rd(RADEON_CONFIG_XSTRAP) & 1));
    CHECK(harness_io_count(0x3c0) == 1 && dev->svga.mapping.enable);
    ati_radeon7000_pci_device.close(dev);
}

#define AGP_CNTL 0x0174

/* AGP_COMMAND keeps DATA_RATE [2:0], AGP_EN [8] and RQ_DEPTH [31:24],
   SBA_EN [9] reads 1, and its MMIO mirror at F60h is read only (M6 RRG
   p. 2-13). AGP_CNTL resets to 0 and keeps every field, [31:0]
   (p. 2-13); Linux ORs 000E0000h into it on chips before the R200
   (radeon_agp.c, radeon_agp_init). */
static void
agp_regs_tests(void)
{
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    CHECK(cfg32(0x60) == 0x00000200);
    cfg_wr32(0x60, 0xffffffff);
    CHECK(cfg32(0x60) == 0xff000307);
    wr(0x0f60, 0);
    CHECK(rd(0x0f60) == 0xff000307);
    cfg_wr32(0x60, 0);
    CHECK(cfg32(0x60) == 0x00000200 && rd(0x0f60) == 0x00000200);

    CHECK(rd(AGP_CNTL) == 0);
    wr(AGP_CNTL, rd(AGP_CNTL) | 0x000e0000);
    CHECK(rd(AGP_CNTL) == 0x000e0000);
    wr(AGP_CNTL, 0xffffffff);
    CHECK(rd(AGP_CNTL) == 0xffffffff);
    ati_radeon7200_agp_device.close(dev);
}

/* ROM 73h AP_SIZE [5:4] sizes BAR0 at reset (M6 pinout Tables 2-25,
   2-27): 00 128 MB, 01 256 MB, 10 64 MB; the shipped ROMs hold 00.
   CONFIG_APER_SIZE reads half of it, aperture 1 starting there (dumps:
   4000000h under 00). Both apertures reach the same memory: on a 64 MB
   board under the 64 MB BAR, aperture 1 at 32 MB reaches offset 0, and
   the memory's upper half none. */
static void
ap_size_tests(void)
{
    static uint8_t rom[RADEON_ROM_SIZE];
    static const struct {
        uint8_t  strap;
        uint32_t bar;
    } sizes[] = {
        { 0x00, 0xf8000008 },
        { 0x10, 0xf0000008 },
        { 0x20, 0xfc000008 },
    };

    open_sized_card(&ati_radeon7000_pci_device, NULL, 64);
    dev->bios_rom.rom = rom;
    dev->bios_rom.sz  = sizeof(rom);
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        const uint32_t size = ~(sizes[i].bar & ~0xfu) + 1;

        rom[0x73] = sizes[i].strap;
        ati_radeon7000_pci_device.reset(dev);
        cfg_wr32(0x10, 0xffffffff);
        CHECK(cfg32(0x10) == sizes[i].bar);
        decode_bars();
        CHECK(dev->lfb_mapping.size == size);
        CHECK(rd(RADEON_CONFIG_APER_SIZE) == size / 2 && rd(RADEON_CONFIG_APER_1_BASE) == LFB + size / 2);
    }
    dev->lfb_mapping.write_l(LFB + 0x02000040, 0x5252b033, dev);
    CHECK(dev->lfb_mapping.read_l(LFB + 0x40, dev) == 0x5252b033 && dev->svga.vram[0x02000040] == 0);
    dev->bios_rom.rom = NULL;
    ati_radeon7000_pci_device.close(dev);
}

/* HOST_PATH_CNTL's HDP_APER_CNTL puts aperture 1 above aperture 0, one
   aperture of BAR0's size, and the surfaces' bounds take its offsets; 0
   maps both from MC_FB_START (M6 RRG p. 2-335). A 64 MB board under the
   64 MB BAR: its upper 32 MB only through aperture 1 with the bit set. */
static void
hdp_aper_tests(void)
{
    static uint8_t rom[RADEON_ROM_SIZE];
    const uint32_t flags = RADEON_SURFACE_ACCESS_FLAGS;

    open_sized_card(&ati_radeon7000_pci_device, NULL, 64);
    rom[0x73]         = 0x20;
    dev->bios_rom.rom = rom;
    dev->bios_rom.sz  = sizeof(rom);
    ati_radeon7000_pci_device.reset(dev);
    cfg_wr32(0x10, 0xffffffff);
    decode_bars();
    wr(RADEON_SURFACE0_LOWER_BOUND, 0x02000000);
    wr(RADEON_SURFACE0_LOWER_BOUND + 4, 0x020007ff);
    wr(RADEON_HOST_PATH_CNTL, 0x00800000);
    dev->lfb_mapping.write_l(LFB + 0x02000010, 0x5252b023, dev);
    CHECK(dev->svga.vram[0x02000010] == 0x23 && dev->svga.vram[0x10] == 0);
    CHECK(rd(flags) == 0x201);
    CHECK(dev->lfb_mapping.read_l(LFB + 0x10, dev) == 0);
    wr(RADEON_SURFACE_ACCESS_CLR, 0xffffffff);
    wr(RADEON_HOST_PATH_CNTL, 0);
    dev->lfb_mapping.write_l(LFB + 0x02000820, 0x5252b024, dev);
    CHECK(dev->svga.vram[0x820] == 0x24 && dev->svga.vram[0x02000820] == 0);
    CHECK(rd(flags) == 0x300);
    dev->bios_rom.rom = NULL;
    ati_radeon7000_pci_device.close(dev);
}

/* BUS_CNTL1 resets with BUS2_STALE_DATA_TIMER Fh; [25:12] are not
   fields (M6 RRG p. 2-11). The 7000's ASIC_INIT_2 ANDs 73FFFFFFh and ORs
   84000000h into it. */
static void
bus_cntl1_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_BUS_CNTL1) == 0x000000f0);
    wr(RADEON_BUS_CNTL1, (rd(RADEON_BUS_CNTL1) & 0x73ffffff) | 0x84000000);
    CHECK(rd(RADEON_BUS_CNTL1) == 0x840000f0);
    wr(RADEON_BUS_CNTL1, 0xffffffff);
    CHECK(rd(RADEON_BUS_CNTL1) == 0xfc000fff);
    ati_radeon7000_pci_device.close(dev);
}

/* BUS_CNTL resets as the RRG gives it, bus mastering off; MSTR_RESET
   and FLUSH_BUF are write only. HI_STAT [2:0] keeps writes, AGP_BUSY
   reads 0 while idle; BM_STATUS reads 0 (M6 RRG pp. 2-10 to 2-12). */
static void
bus_cntl_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_BUS_CNTL) == 0x880f4041);
    wr(RADEON_BUS_CNTL, 0xffffffff);
    CHECK(rd(RADEON_BUS_CNTL) == 0xfffffff9);
    wr(RADEON_HI_STAT, 0xffffffff);
    CHECK(rd(RADEON_HI_STAT) == 7);
    wr(RADEON_BM_STATUS, 0xffffffff);
    CHECK(rd(RADEON_BM_STATUS) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* BUS_CNTL's BIOS_DIS_ROM hides the expansion ROM whatever its BAR says;
   Linux clears it, and sets SEPROM_CNTL1's SCK_PRESCALE 0Ch, to read the
   ROM (radeon_bios.c). SEPROM_CNTL1 resets with BYTE_CNT FFh and
   SCK_PRESCALE 4; READY_BUSY, SEPROM_BUSY and STATE_IDLEb read only (M6
   RRG pp. 2-10, 2-394). */
static void
bios_dis_rom_tests(void)
{
    open_decoded(NULL);
    cfg_wr32(0x30, 0x000c0001);
    CHECK(dev->bios_rom.mapping.enable && dev->bios_rom.mapping.base == 0x000c0000);
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) | RADEON_BIOS_DIS_ROM);
    CHECK(!dev->bios_rom.mapping.enable);
    cfg_wr32(0x30, 0x000e0001);
    CHECK(!dev->bios_rom.mapping.enable);
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) & ~RADEON_BIOS_DIS_ROM);
    CHECK(dev->bios_rom.mapping.enable && dev->bios_rom.mapping.base == 0x000e0000);

    CHECK(rd(RADEON_SEPROM_CNTL1) == 0x04ff0000);
    wr(RADEON_SEPROM_CNTL1, 0xffffffff);
    CHECK(rd(RADEON_SEPROM_CNTL1) == 0xffff0e3f);
    ati_radeon7000_pci_device.close(dev);
}

/* The pad controller: PAD_CTLR_STRENGTH resets to manual strengths
   (PAD_MANUAL_OVERRIDE), its readbacks [7:0] and [18:17] read only;
   PAD_CTLR_UPDATE resets to its rate, delay and thresholds; both
   BIOSes' ASIC_INIT_1 clears the override and sets strengths 12h (M6 RRG
   pp. 2-15, 2-16). */
static void
pad_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_PAD_CTLR_STRENGTH) == 0x00010000 && rd(RADEON_PAD_CTLR_UPDATE) == 0x08180616);
    CHECK(rd(RADEON_PAD_AGPINPUT_DELAY) == 0);
    wr(RADEON_PAD_CTLR_STRENGTH, (rd(RADEON_PAD_CTLR_STRENGTH) & ~0x00010000u) | 0x1200);
    CHECK(rd(RADEON_PAD_CTLR_STRENGTH) == 0x00001200);
    wr(RADEON_PAD_CTLR_STRENGTH, 0xffffffff);
    wr(RADEON_PAD_CTLR_UPDATE, 0xffffffff);
    wr(RADEON_PAD_AGPINPUT_DELAY, 0xffffffff);
    CHECK(rd(RADEON_PAD_CTLR_STRENGTH) == 0x1ff9ff00 && rd(RADEON_PAD_CTLR_UPDATE) == 0x1f1f1f1f);
    CHECK(rd(RADEON_PAD_AGPINPUT_DELAY) == 0xffffffff);
    ati_radeon7000_pci_device.close(dev);
}

/* SW_SEMAPHORE is software's scratch in [15:0], HDP_DEBUG eight spare
   bits (M6 RRG p. 2-336). */
static void
hdp_scratch_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_SW_SEMAPHORE) == 0 && rd(RADEON_HDP_DEBUG) == 0);
    wr(RADEON_SW_SEMAPHORE, 0xffffffff);
    wr(RADEON_HDP_DEBUG, 0xffffffff);
    CHECK(rd(RADEON_SW_SEMAPHORE) == 0xffff && rd(RADEON_HDP_DEBUG) == 0xff);
    ati_radeon7000_pci_device.close(dev);
}

/* MEDIA_0_SCRATCH and MEDIA_1_SCRATCH: RW, [31:0], reset 0 (M6 RRG
   p. 2-391); declared, so the trace does not take them for a gap. */
static void
media_scratch_tests(void)
{
    CS           = 0xc000;
    cpu_state.pc = 0x0042;
    open_decoded("1");
    nlines = 0;
    CHECK(rd(0x01f0) == 0 && rd(0x01f4) == 0);
    wr(0x01f0, 0x12345678);
    wr(0x01f4, 0xfedcba98);
    CHECK(rd(0x01f0) == 0x12345678 && rd(0x01f4) == 0xfedcba98);
    CHECK(logged("RADEON MMIO R [c000:00000042] off=01f0 size=4 value=00000000\n"));
    CHECK(logged("RADEON MMIO R [c000:00000042] off=01f4 size=4 value=00000000\n"));
    ati_radeon7000_pci_device.close(dev);
}

/* An I2C master bit-banging a pad pair as the video BIOS does
   (c000:597b): both output bits 0, a pin pulled low by enabling its
   output, the data pin read in bit 8. */
static uint32_t bb_pad;

static void
bb_pins(int scl, int sda)
{
    wr(bb_pad, (scl ? 0 : 0x00020000) | (sda ? 0 : 0x00010000));
}

static int
bb_sda(void)
{
    return !!(rd(bb_pad) & 0x100);
}

static void
bb_start(void)
{
    bb_pins(1, 1);
    bb_pins(1, 0);
    bb_pins(0, 0);
}

static void
bb_stop(void)
{
    bb_pins(0, 0);
    bb_pins(1, 0);
    bb_pins(1, 1);
}

/* A byte out; 1 if the slave acknowledged it. */
static int
bb_out(uint8_t b)
{
    int ack;

    for (int i = 7; i >= 0; i--) {
        bb_pins(0, (b >> i) & 1);
        bb_pins(1, (b >> i) & 1);
    }
    bb_pins(0, 1);
    bb_pins(1, 1);
    ack = !bb_sda();
    bb_pins(0, 1);
    return ack;
}

static uint8_t
bb_in(int ack)
{
    uint8_t b = 0;

    for (int i = 0; i < 8; i++) {
        bb_pins(1, 1);
        b = (uint8_t) ((b << 1) | bb_sda());
        bb_pins(0, 1);
    }
    bb_pins(0, !ack);
    bb_pins(1, !ack);
    bb_pins(0, 1);
    return b;
}

/* The monitor's EDID answers at 50h on the VGA connector's pads, the
   board's connector table pair; the DVI-I connector's pads carry nothing.
   Released pins read high. */
static void
ddc_tests(void)
{
    static const uint8_t header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    uint8_t              edid[8];

    open_decoded(NULL);
    CHECK((rd(RADEON_GPIO_VGA_DDC) & 0x300) == 0x300 && (rd(RADEON_GPIO_DVI_DDC) & 0x300) == 0x300);

    bb_pad = RADEON_GPIO_VGA_DDC;
    bb_start();
    CHECK(bb_out(0xa0) && bb_out(0x00));
    bb_start();
    CHECK(bb_out(0xa1));
    for (int i = 0; i < 8; i++)
        edid[i] = bb_in(i < 7);
    bb_stop();
    CHECK(!memcmp(edid, header, sizeof(header)));

    bb_pad = RADEON_GPIO_DVI_DDC;
    bb_start();
    CHECK(!bb_out(0xa0));
    bb_stop();

    /* The pad keeps its outputs and enables only. */
    wr(RADEON_GPIO_MONID, 0xffffffff);
    CHECK(rd(RADEON_GPIO_MONID) == 0x00030303);
    ati_radeon7000_pci_device.close(dev);
}

/* PLL_TEST_CNTL's count byte, read as the BIOS polls it. */
static uint8_t
test_count(void)
{
    return dev->mmio_mapping.read_b(REGS + RADEON_CLOCK_CNTL_DATA + 3, dev);
}

/* Reads of the count until it reaches ticks, at most limit. */
static unsigned
reads_to(uint8_t ticks, unsigned limit)
{
    unsigned reads = 1;

    while ((reads < limit) && (test_count() < ticks))
        reads++;
    return reads;
}

/* The clock generator as the video BIOS's delay routine uses it
   (c000:6ef9): the reference clock on the test mux, PLL_MASK_READ_B
   cleared, the count restarted with a write of 0 to its byte, then polled
   until it reaches 27 within 160 reads or 135 within 800. */
static void
clock_tests(void)
{
    open_decoded(NULL);
    /* At reset no clock is on the test mux. */
    wr(RADEON_CLOCK_CNTL_INDEX, RADEON_PLL_TEST_CNTL);
    CHECK(rd(RADEON_CLOCK_CNTL_DATA) == RADEON_PLL_MASK_READ_B);
    CHECK(reads_to(1, 50) == 50);

    wr(RADEON_TEST_DEBUG_MUX, 0x100);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_INDEX, RADEON_PLL_TEST_CNTL | RADEON_PLL_WR_EN, dev);
    wr(RADEON_CLOCK_CNTL_DATA, 0);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_DATA + 3, 0, dev);
    CHECK(reads_to(27, 160) < 160);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_DATA + 3, 0, dev);
    CHECK(reads_to(135, 800) < 800);

    /* PLL_MASK_READ_B masks the count's three low bits; the count runs
       on (M6 RRG: PLL_TEST_CNTL). */
    dev->mmio_mapping.write_w(REGS + RADEON_CLOCK_CNTL_DATA, RADEON_PLL_MASK_READ_B, dev);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_DATA + 3, 5, dev);
    {
        unsigned odd = 0;
        unsigned reads;

        for (reads = 0; (reads < 400) && (test_count() < 64); reads++)
            odd |= test_count() & 7;
        CHECK(reads < 400 && !odd);
    }
    dev->mmio_mapping.write_w(REGS + RADEON_CLOCK_CNTL_DATA, 0, dev);

    /* With no clock on the mux the count holds. */
    wr(RADEON_TEST_DEBUG_MUX, 0);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_DATA + 3, 5, dev);
    CHECK(reads_to(6, 50) == 50 && test_count() == 5);

    /* The registers keep their fields only. */
    wr(RADEON_TEST_DEBUG_MUX, 0xffffffff);
    CHECK(rd(RADEON_TEST_DEBUG_MUX) == 0x009f9f3f);
    wr(RADEON_CLOCK_CNTL_DATA, 0x00ffffff);
    CHECK((rd(RADEON_CLOCK_CNTL_DATA) & 0x00ffffff) == 0x00ff93ff);
    ati_radeon7000_pci_device.close(dev);
}

static uint32_t
pll_rd(uint32_t index)
{
    wr(RADEON_CLOCK_CNTL_INDEX, index | RADEON_PLL_WR_EN | (3 << 8));
    return rd(RADEON_CLOCK_CNTL_DATA);
}

static void
pll_wr(uint32_t index, uint32_t val)
{
    wr(RADEON_CLOCK_CNTL_INDEX, index | RADEON_PLL_WR_EN | (3 << 8));
    wr(RADEON_CLOCK_CNTL_DATA, val);
}

/* In extended modes CLOCK_CNTL_INDEX.PPLL_DIV_SEL [9:8] picks the PPLL's
   set [M6 RRG p. 2-42]: a new selection alone retimes the raster. Set 3
   runs 27 MHz * 38h / 5 / 12 = 25.2 MHz and set 2 the same over 6. */
static void
ppll_select_tests(void)
{
    double clock;

    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    pll_wr(RADEON_PLL_PPLL_CNTL, 0x0000a700);
    pll_wr(RADEON_PLL_PPLL_REF_DIV, 5);
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 2, 0x00060038);
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 3, 0x00070038);
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, 0x83);
    clock = dev->svga.clock;
    wr(RADEON_CLOCK_CNTL_INDEX, 2 << 8);
    CHECK((dev->svga.clock * 2.0 > clock - 1.0) && (dev->svga.clock * 2.0 < clock + 1.0));
    wr(RADEON_CLOCK_CNTL_INDEX, 3 << 8);
    CHECK(dev->svga.clock == clock);
    ati_radeon7000_pci_device.close(dev);
}

/* HTOTAL_CNTL.HTOT_PIX_SLIP adds pixel clocks to each line, always in
   extended modes and in VGA modes with HTOT_CNTL_VGA_EN; under
   SEQ_PCLKBY2 a step is half a character pixel [M6 RRG p. 2-45]. The
   core's htotal multiplier carries the longer line. */
static void
htotal_slip_tests(void)
{
    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.multiplier == 1.0);
    pll_wr(RADEON_PLL_HTOTAL_CNTL, 0xffffffff);
    CHECK(pll_rd(RADEON_PLL_HTOTAL_CNTL) == 0x11070f0f);
    pll_wr(RADEON_PLL_HTOTAL_CNTL, 15);
    CHECK(dev->svga.multiplier == 815.0 / 800.0);

    /* A VGA mode: 9-dot characters, the clock halved. */
    wr(RADEON_CRTC_GEN_CNTL, 0);
    dev->svga.htotal     = 50;
    dev->svga.char_width = 9;
    dev->svga.seqregs[1] = 0x08;
    pll_wr(RADEON_PLL_HTOTAL_CNTL, 15);
    CHECK(dev->svga.multiplier == 1.0);
    pll_wr(RADEON_PLL_HTOTAL_CNTL, 0x1000000f);
    CHECK(dev->svga.multiplier == 915.0 / 900.0);
    ati_radeon7000_pci_device.close(dev);
}

/* CRTC_MORE_CNTL's CRTC_H_CUTOFF_ACTIVE_EN [4] and CRTC_V_CUTOFF_ACTIVE_EN
   [5] force the active size to the panel's: FP_HORZ_STRETCH's
   FP_HORZ_PANEL_SIZE [24:16] characters and FP_VERT_STRETCH's
   FP_VERT_PANEL_SIZE [23:12] lines, each less one [M6 RRG pp. 2-208,
   2-296, 2-297]. A smaller panel cuts the active area off. */
static void
cutoff_tests(void)
{
    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_CRTC_MORE_CNTL, 0xffffffff);
    CHECK(rd(RADEON_CRTC_MORE_CNTL) == 0x3f);
    wr(RADEON_CRTC_MORE_CNTL, 0);
    wr(RADEON_FP_HORZ_STRETCH, 39u << 16);
    wr(RADEON_FP_VERT_STRETCH, 239u << 12);
    CHECK(dev->svga.dispend == 480 && dev->svga.hdisp == 640);
    wr(RADEON_CRTC_MORE_CNTL, 0x20);
    CHECK(dev->svga.dispend == 240 && dev->svga.hdisp == 640);
    wr(RADEON_CRTC_MORE_CNTL, 0x10);
    CHECK(dev->svga.dispend == 480 && dev->svga.hdisp == 320);
    wr(RADEON_CRTC_MORE_CNTL, 0x30);
    CHECK(dev->svga.dispend == 240 && dev->svga.hdisp == 320);

    /* A panel size written with the cut on takes effect. A larger panel
       is met by stretching (the RMX, not modelled): the size stays. */
    wr(RADEON_FP_VERT_STRETCH, 99u << 12);
    CHECK(dev->svga.dispend == 100);
    wr(RADEON_FP_HORZ_STRETCH, 99u << 16);
    CHECK(dev->svga.hdisp == 640);
    wr(RADEON_FP_VERT_STRETCH, 599u << 12);
    CHECK(dev->svga.dispend == 480);
    ati_radeon7000_pci_device.close(dev);
}

/* CLK_PWRMGT_CNTL's status bits, which the R100 BIOS's memory init script
   waits on (opcodes 3 and 4, RE: 113-70702-100 @c000:5e9a), as Linux's
   PLL table interpreter does (radeon_combios.c, combios_parse_pll_table
   waits 3 and 4): the memory controller idle (MC_BUSY 0) and the memory
   DLL locked (DLL_READY 1). Neither takes a write. The other fields
   reset as the RRG gives them, ENGINE_DYNCLK_MODE [12] 1,
   ACTIVE_HILO_LAT [14:13] 3 and DYN_STOP_MODE [23:21] 7, and keep what
   is written; [8] and [11] are no field (M6 RRG p. 2-30). */
#define CLK_PWRMGT_FIELDS    0xfff6f6ff
#define CLK_PWRMGT_STATUS    0x00090000 /* MC_BUSY [16], DLL_READY [19] */
#define CLK_PWRMGT_DLL_READY 0x00080000
static void
clk_pwrmgt_tests(void)
{
    const uint32_t seen = CLK_PWRMGT_FIELDS | CLK_PWRMGT_STATUS;

    open_decoded(NULL);
    CHECK(pll_rd(RADEON_PLL_CLK_PWRMGT_CNTL) == (0x00e07000 | CLK_PWRMGT_DLL_READY));
    pll_wr(RADEON_PLL_CLK_PWRMGT_CNTL, 0xffffffff);
    CHECK((pll_rd(RADEON_PLL_CLK_PWRMGT_CNTL) & seen) == (CLK_PWRMGT_FIELDS | CLK_PWRMGT_DLL_READY));
    pll_wr(RADEON_PLL_CLK_PWRMGT_CNTL, 0);
    CHECK((pll_rd(RADEON_PLL_CLK_PWRMGT_CNTL) & seen) == CLK_PWRMGT_DLL_READY);
    ati_radeon7000_pci_device.close(dev);
}

/* The engine and memory clock registers' resets (M6 RRG pp. 2-33 to
   2-54): both clocks on source 0, every block forced on; CLK_PIN_CNTL
   with the oscillator on, low gain and SCLK_DYN_START_CNTL, which the
   7000's BIOS ORs DONT_USE_XTALIN into a byte at a time (trace); SPLL
   and MPLL held in reset and asleep. The clocks still read 0. */
static void
pll_reset_tests(void)
{
    open_decoded(NULL);
    CHECK(pll_rd(RADEON_PLL_SCLK_CNTL) == 0xfffffff8 && pll_rd(RADEON_PLL_MCLK_CNTL) == 0x00350000);
    CHECK(pll_rd(RADEON_PLL_SPLL_CNTL) == 0x04006403 && pll_rd(RADEON_PLL_MPLL_CNTL) == 0x04006403);
    CHECK(pll_rd(RADEON_PLL_CLK_PIN_CNTL) == 0x00008005);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_INDEX, RADEON_PLL_CLK_PIN_CNTL | RADEON_PLL_WR_EN, dev);
    dev->mmio_mapping.write_b(REGS + RADEON_CLOCK_CNTL_DATA, dev->mmio_mapping.read_b(REGS + RADEON_CLOCK_CNTL_DATA, dev) | 0x10, dev);
    CHECK(pll_rd(RADEON_PLL_CLK_PIN_CNTL) == 0x00008015);
    CHECK(radeon_engine_clock_hz(dev) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* AGP_PLL_CNTL resets with REF_SKEW 4 and the gains the RRG gives, or
   with a ROM the gains of its byte 70h: VCO [2:0], charge pump [6:4]
   (M6 pinout Tables 2-25 and 2-27; both boards' ROMs hold 47h).
   MCLK_MISC's CGM_SPARE_RD and the test macros' DATA and MISMATCH read
   only, the macros' WRITE [27:0] (M6 RRG pp. 2-38, 2-55, 2-56, 2-301). */
static void
pll_storage_tests(void)
{
    static uint8_t rom[RADEON_ROM_SIZE];

    open_decoded(NULL);
    CHECK(pll_rd(RADEON_PLL_AGP_PLL_CNTL) == 0x58000200);
    pll_wr(RADEON_PLL_MCLK_MISC, 0xffffffff);
    CHECK(pll_rd(RADEON_PLL_MCLK_MISC) == 0x0007010f);
    for (uint32_t macro = RADEON_PLL_CG_TEST_MACRO; macro <= RADEON_PLL_DISP_TEST_MACRO; macro += 4) {
        for (uint32_t i = 0; i < 4; i++)
            pll_wr(macro + i, 0xffffffff);
        CHECK(pll_rd(macro) == 0x0fffffff && pll_rd(macro + 1) == 0xffffffff);
        CHECK(pll_rd(macro + 2) == 0 && pll_rd(macro + 3) == 0x00037fff);
    }

    rom[0x70]         = 0x47;
    dev->bios_rom.rom = rom;
    dev->bios_rom.sz  = sizeof(rom);
    ati_radeon7000_pci_device.reset(dev);
    CHECK(pll_rd(RADEON_PLL_AGP_PLL_CNTL) == 0x78000200);
    dev->bios_rom.rom = NULL;
    ati_radeon7000_pci_device.close(dev);
}

/* Whether a traced access fell on a register the chip does not declare. */
static int
unclaimed_logged(void)
{
    for (unsigned i = 0; i < nlines; i++) {
        if (strstr(lines[i], " unclaimed"))
            return 1;
    }
    return 0;
}

/* The PLL registers the model keeps without running them, declared with
   their resets and writable bits: M_SPLL_REF_FB_DIV (M6 RRG p. 2-46);
   MDLL_CKO's MCKOA half and MDLL_RDCKA (p. 2-53), MDLL_CKO's MCKOB half
   and MDLL_RDCKB as radeonfb's include/video/radeon.h gives their
   fields, resetting to 0 as no source gives them; the TV PLL and its DTO
   (pp. 2-39, 2-40), whose TV_MNFLIP_DONE and TV_SLIP_DONE read 0; the
   P2PLL (pp. 2-41, 2-47), whose ATOMIC_UPDATE_R reads 0, the update
   done; HTOTAL2_CNTL (p. 2-48). */
static void
pll_declared_tests(void)
{
    static const struct {
        uint32_t index, reset, rw;
    } regs[] = {
        { RADEON_PLL_M_SPLL_REF_FB_DIV,    0,          0x01ffffff },
        { RADEON_PLL_MDLL_CKO,             0x0000805b, 0xf7fff7ff },
        { RADEON_PLL_MDLL_RDCKA,           0x800b800b, 0xffffffff },
        { RADEON_PLL_MDLL_RDCKB,           0,          0xffffffff },
        { RADEON_PLL_TV_PLL_FINE_CNTL,     0x10000000, 0xfaffffff },
        { RADEON_PLL_TV_PLL_FINE_CNTL + 1, 0x0300f939, 0x7ffdffff },
        { RADEON_PLL_TV_PLL_FINE_CNTL + 2, 0x8000640a, 0xc000fffa },
        { RADEON_PLL_TV_PLL_FINE_CNTL + 3, 0,          0xffffffff },
        { RADEON_PLL_P2PLL_CNTL,           0x00006403, 0x0005fff7 },
        { RADEON_PLL_P2PLL_CNTL + 1,       0,          0x000303ff },
        { RADEON_PLL_P2PLL_CNTL + 2,       0,          0x000707ff },
        { RADEON_PLL_HTOTAL2_CNTL,         0,          0x11070f0f },
    };

    open_decoded("1");
    for (size_t i = 0; i < (sizeof(regs) / sizeof(regs[0])); i++) {
        nlines = 0;
        CHECK(pll_rd(regs[i].index) == regs[i].reset);
        CHECK(!unclaimed_logged());
        pll_wr(regs[i].index, 0xffffffff);
        CHECK(pll_rd(regs[i].index) == regs[i].rw);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* PLL_PWRMGT_CNTL resets with the suspend and state-change conditions
   on (bits 14-18); APM_PWRSTATE_RD [12:11] and TCL_CLOCK_ACTIVE_RD [21]
   read only, [23:22] undefined (M6 RRG p. 2-31). TCL_BYPASS_DISABLE
   [20] turns the TCL clock's power management off, so the clock runs
   and TCL_CLOCK_ACTIVE_RD reads 1 (p. 2-32), on the R100 only: the
   RV100 has no TCL. Clear, the idle TCL's clock is stopped. */
static void
pll_pwrmgt_tests(void)
{
    open_decoded(NULL);
    CHECK(pll_rd(RADEON_PLL_PLL_PWRMGT_CNTL) == 0x0007c000);
    pll_wr(RADEON_PLL_PLL_PWRMGT_CNTL, 0xffffffff);
    CHECK(pll_rd(RADEON_PLL_PLL_PWRMGT_CNTL) == 0xff1fe7ff);
    ati_radeon7000_pci_device.close(dev);

    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    pll_wr(RADEON_PLL_PLL_PWRMGT_CNTL, 0x01100007);
    CHECK(pll_rd(RADEON_PLL_PLL_PWRMGT_CNTL) == 0x01300007);
    pll_wr(RADEON_PLL_PLL_PWRMGT_CNTL, 0x01000007); /* the 7200 BIOS's */
    CHECK(pll_rd(RADEON_PLL_PLL_PWRMGT_CNTL) == 0x01000007);
    ati_radeon7200_agp_device.close(dev);
}

/* MCLKA_SRC_SEL 0 is PCICLK (M6 RRG p. 2-54), the bus clock: PCI's on
   the 7000, the AGP clock on the 7200 (M6 pinout Tables 2-2, 2-4). A 2D
   fill's time follows it. SCLK_SRC_SEL 0 reads as its PLL undivided. */
static void
bus_clock_tests(void)
{
    open_decoded(NULL);
    pll_wr(RADEON_PLL_M_SPLL_REF_FB_DIV, 0x0142420c);
    pll_wr(RADEON_PLL_SCLK_CNTL, 0);
    pll_wr(RADEON_PLL_MCLK_CNTL, 0);
    CHECK(radeon_memory_clock_hz(dev) == cpu_pci_speed);
    CHECK(fabs(radeon_engine_clock_hz(dev) - 297e6) < 1.0);
    ati_radeon7000_pci_device.close(dev);

    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    pll_wr(RADEON_PLL_M_SPLL_REF_FB_DIV, 0x0151510c);
    pll_wr(RADEON_PLL_MCLK_CNTL, 0);
    CHECK(radeon_memory_clock_hz(dev) == cpu_agp_speed);
    ati_radeon7200_agp_device.close(dev);
}

/* A PLL gives no clock while its SLEEP or RESET bit is set: SPLL_CNTL
   [0] and [1], MPLL_CNTL [1] and [0], both set at reset (M6 RRG
   pp. 2-35, 2-52). The source codes that take a PLL, 1-4 and 7 (the
   other PLL), read 0 until PLL_INIT wakes it, SLEEP then RESET (ROM);
   MCLK code 0, PCICLK, runs on. */
static void
pll_power_tests(void)
{
    open_decoded(NULL);
    pll_wr(RADEON_PLL_M_SPLL_REF_FB_DIV, 0x0142420c);
    pll_wr(RADEON_PLL_SCLK_CNTL, 2);
    pll_wr(RADEON_PLL_MCLK_CNTL, 0x0a350012);
    CHECK(radeon_engine_clock_hz(dev) == 0.0 && radeon_memory_clock_hz(dev) == 0.0);
    pll_wr(RADEON_PLL_MPLL_CNTL, 0x0400fc31); /* awake, in reset */
    CHECK(radeon_memory_clock_hz(dev) == 0.0);
    pll_wr(RADEON_PLL_MPLL_CNTL, 0x0400fc30);
    CHECK(fabs(radeon_memory_clock_hz(dev) - 148.5e6) < 1.0 && radeon_engine_clock_hz(dev) == 0.0);
    pll_wr(RADEON_PLL_SPLL_CNTL, 0x0400bc32); /* awake, in reset */
    CHECK(radeon_engine_clock_hz(dev) == 0.0);
    pll_wr(RADEON_PLL_SPLL_CNTL, 0x0400bc31); /* asleep, out of reset */
    CHECK(radeon_engine_clock_hz(dev) == 0.0);
    pll_wr(RADEON_PLL_SPLL_CNTL, 0x0400bc30);
    CHECK(fabs(radeon_engine_clock_hz(dev) - 148.5e6) < 1.0);

    /* SCLK code 7 follows the MPLL alone. */
    pll_wr(RADEON_PLL_SCLK_CNTL, 7);
    pll_wr(RADEON_PLL_SPLL_CNTL, 0x0400bc33);
    CHECK(fabs(radeon_engine_clock_hz(dev) - 148.5e6) < 1.0);
    pll_wr(RADEON_PLL_MPLL_CNTL, 0x0400fc32);
    CHECK(radeon_engine_clock_hz(dev) == 0.0);
    pll_wr(RADEON_PLL_MCLK_CNTL, 0x0a350010);
    CHECK(radeon_memory_clock_hz(dev) == cpu_pci_speed);
    ati_radeon7000_pci_device.close(dev);
}

/* The pixel clock PLL as Catalyst 6.2's Windows 98 mode set programs it
   for 640x480 (trace): the pixel clock on the CPU clock, the atomic update
   enabled, PPLL_REF_DIV 5 and PPLL_DIV_3 38038h then 78038h, the update
   asked for again, and PPLL_REF_DIV polled until bit 15 reads 0. 27 MHz *
   38h / 5 / 12 = 25.2 MHz. */
static void
ppll_tests(void)
{
    open_decoded(NULL);
    CHECK(pll_rd(RADEON_PLL_PPLL_CNTL) == 0x00006403);
    CHECK(pll_rd(RADEON_PLL_PPLL_REF_DIV) == 0x3f && pll_rd(RADEON_PLL_PPLL_DIV_0) == 0x1bb);
    CHECK(pll_rd(RADEON_PLL_PPLL_DIV_0 + 1) == 0x1f2 && pll_rd(RADEON_PLL_PPLL_DIV_0 + 3) == 0x1bb);

    wr(RADEON_CRTC_GEN_CNTL, RADEON_CRTC_EXT_DISP_EN); /* the set PPLL_DIV_SEL picks */
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, 0x80);
    pll_wr(RADEON_PLL_PPLL_CNTL, 0x0001a701);
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, 0x83);
    pll_wr(RADEON_PLL_PPLL_REF_DIV, 5);
    /* Held until asked for: 27 MHz * 1BBh / 3Fh. */
    CHECK((uint32_t) radeon_pixel_clock_hz(dev) == 189857142);
    /* PPLL_DIV_n's bit 15 is ATOMIC_UPDATE_W's mirror: the write asks. */
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 3, 0x00038038);
    CHECK((uint32_t) radeon_pixel_clock_hz(dev) == 37800000);
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 3, 0x00078038);
    pll_wr(RADEON_PLL_PPLL_REF_DIV, 0x8005);
    CHECK(pll_rd(RADEON_PLL_PPLL_REF_DIV) == 5 && pll_rd(RADEON_PLL_PPLL_DIV_0 + 3) == 0x00070038);
    CHECK((uint32_t) radeon_pixel_clock_hz(dev) == 25200000);

    /* Under ATOMIC_UPDATE_SYNC the update waits for vertical sync. */
    pll_wr(RADEON_PLL_PPLL_CNTL, 0x0005a701);
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 3, 0x00068038);
    pll_wr(RADEON_PLL_PPLL_REF_DIV, 0x8005);
    CHECK(pll_rd(RADEON_PLL_PPLL_REF_DIV) == 0x8005 && pll_rd(RADEON_PLL_PPLL_DIV_0) == 0x81bb);
    CHECK((uint32_t) radeon_pixel_clock_hz(dev) == 25200000);
    radeon_clock_vsync(dev);
    CHECK(pll_rd(RADEON_PLL_PPLL_REF_DIV) == 5 && (uint32_t) radeon_pixel_clock_hz(dev) == 50400000);

    /* With the update off, writes reach the PLL at once. VGA modes pick
       the set with MISC's clock select; post code 5 divides by 16. */
    pll_wr(RADEON_PLL_PPLL_CNTL, 0x0000a700);
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 1, 0x00050038);
    dev->svga.miscout = 0x67;
    wr(RADEON_CRTC_GEN_CNTL, 0);
    CHECK((uint32_t) radeon_pixel_clock_hz(dev) == 18900000);
    pll_wr(RADEON_PLL_PPLL_DIV_0, 0xffffffff);
    pll_wr(RADEON_PLL_PPLL_REF_DIV, 0xffffffff);
    CHECK(pll_rd(RADEON_PLL_PPLL_DIV_0) == 0x000707ff && pll_rd(RADEON_PLL_PPLL_REF_DIV) == 0x000303ff);
    ati_radeon7000_pci_device.close(dev);
}

/* VCLK_ECP_CNTL resets to 0 and is declared; VCLK_INVERT [4],
   PIXCLK_ALWAYS_ONb [6], PIXCLK_DAC_ALWAYS_ONb [7], ECP_DIV [9:8],
   ECP_FORCE_ON [18] and SUBCLK_FORCE_ON [19] keep what is written (M6
   RRG p. 2-62). Linux's DAC load detection sets the two ALWAYS_ONb bits
   (radeon_legacy_encoders.c). The model gates no clock: the pixel clock
   keeps its rate. */
static void
vclk_ecp_tests(void)
{
    double hz;

    CS           = 0xc000;
    cpu_state.pc = 0x0042;
    open_decoded("1");
    nlines = 0;
    CHECK(pll_rd(RADEON_PLL_VCLK_ECP_CNTL) == 0);
    CHECK(logged("RADEON PLL R [c000:00000042] index=08 size=4 value=00000000\n"));
    wr(RADEON_CRTC_GEN_CNTL, RADEON_CRTC_EXT_DISP_EN);
    pll_wr(RADEON_PLL_PPLL_CNTL, 0x0000a700);
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, 3);
    pll_wr(RADEON_PLL_PPLL_REF_DIV, 5);
    pll_wr(RADEON_PLL_PPLL_DIV_0 + 3, 0x00070038);
    hz = radeon_pixel_clock_hz(dev);
    CHECK((uint32_t) hz == 25200000);
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, 0x000c03d3);
    CHECK(pll_rd(RADEON_PLL_VCLK_ECP_CNTL) == 0x000c03d3 && radeon_pixel_clock_hz(dev) == hz);
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, 3);
    CHECK(pll_rd(RADEON_PLL_VCLK_ECP_CNTL) == 3);
    ati_radeon7000_pci_device.close(dev);
}

/* The host apertures' surfaces as Catalyst 6.2 maps its Windows 98
   desktop: 640x480 at 8 bpp from 118000h, macro tiled at a 768-byte
   pitch. A byte the CPU writes at row y, column x of the surface lands
   in the 2 KB tile of band y / 8 and column x / 256, row y % 8 of it. */
static void
surface_tests(void)
{
    const uint32_t base = 0x118000;

    open_decoded(NULL);
    CHECK(rd(RADEON_SURFACE_CNTL) == 0x100 && rd(RADEON_SURFACE0_LOWER_BOUND + 4) == 0x7ff);
    wr(RADEON_SURFACE_CNTL, 0);
    wr(RADEON_SURFACE0_LOWER_BOUND, base);
    wr(RADEON_SURFACE0_LOWER_BOUND + 4, 0x00171fff);
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, 0x30);
    CHECK(rd(RADEON_SURFACE0_LOWER_BOUND + 4) == 0x00171fff);
    /* Row 10, column 300: band 1, tile 1, row 2 of it, byte 44. */
    dev->lfb_mapping.write_b(LFB + base + 10 * 768 + 300, 0x5a, dev);
    CHECK(dev->svga.vram[base + 6144 + 2048 + 512 + 44] == 0x5a);
    CHECK(dev->lfb_mapping.read_b(LFB + base + 10 * 768 + 300, dev) == 0x5a);
    /* The second aperture's surface is the first's. */
    CHECK(dev->lfb_mapping.read_b(LFB + radeon_aper_size(dev) + base + 10 * 768 + 300, dev) == 0x5a);
    /* A dword across two tiles goes a byte at a time. */
    dev->lfb_mapping.write_l(LFB + base + 254, 0x44332211, dev);
    CHECK(dev->svga.vram[base + 254] == 0x11 && dev->svga.vram[base + 255] == 0x22);
    CHECK(dev->svga.vram[base + 2048] == 0x33 && dev->svga.vram[base + 2049] == 0x44);
    CHECK(dev->lfb_mapping.read_l(LFB + base + 254, dev) == 0x44332211);
    /* Outside the bounds, and with translation off, addresses pass. */
    dev->lfb_mapping.write_b(LFB + 0x172000 + 300, 0x77, dev);
    CHECK(dev->svga.vram[0x172000 + 300] == 0x77);
    wr(RADEON_SURFACE_CNTL, 0x100);
    CHECK(dev->lfb_mapping.read_b(LFB + base + 2048, dev) == 0x33);
    ati_radeon7000_pci_device.close(dev);
}

/* The host apertures' byte swaps (M6 RRG: SURFACE_CNTL, SURFn_INFO):
   inside a surface its AP0_SWP or AP1_SWP, outside every surface
   NONSURF_AP0_SWP or NONSURF_AP1_SWP; 1 swaps each word's bytes, 2
   reverses each dword's. A surface with PITCHSEL 0 still swaps, as the
   DDX's big-endian front buffer surface does, and so does one while
   SURF_TRANSLATION_DIS is set. */
static void
surface_swap_tests(void)
{
    const uint32_t base = 0x120000;
    const uint8_t *v    = NULL;

    open_decoded(NULL);
    v = dev->svga.vram + base;
    wr(RADEON_SURFACE0_LOWER_BOUND, base);
    wr(RADEON_SURFACE0_LOWER_BOUND + 4, base + 0x7ff);
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, (2u << 20) | (1u << 22)); /* AP0 32-bit, AP1 16-bit, no pitch */
    wr(RADEON_SURFACE_CNTL, (1u << 20) | (2u << 22));             /* outside: AP0 16-bit, AP1 32-bit */
    dev->lfb_mapping.write_l(LFB + base, 0x11223344, dev);
    CHECK(v[0] == 0x11 && v[1] == 0x22 && v[2] == 0x33 && v[3] == 0x44);
    CHECK(dev->lfb_mapping.read_l(LFB + base, dev) == 0x11223344);
    dev->lfb_mapping.write_l(LFB + radeon_aper_size(dev) + base + 4, 0x11223344, dev);
    CHECK(v[4] == 0x33 && v[5] == 0x44 && v[6] == 0x11 && v[7] == 0x22);
    /* A byte and a word take the lanes the dword's bytes take. */
    dev->lfb_mapping.write_b(LFB + base + 8, 0xab, dev);
    dev->lfb_mapping.write_w(LFB + base + 12, 0xbeef, dev);
    CHECK(v[11] == 0xab && v[15] == 0xef && v[14] == 0xbe);
    CHECK(dev->lfb_mapping.read_w(LFB + base + 12, dev) == 0xbeef);
    dev->lfb_mapping.write_l(LFB + base + 0x1000, 0x11223344, dev);
    CHECK(v[0x1000] == 0x33 && v[0x1001] == 0x44 && v[0x1002] == 0x11 && v[0x1003] == 0x22);
    dev->lfb_mapping.write_l(LFB + radeon_aper_size(dev) + base + 0x1004, 0x11223344, dev);
    CHECK(v[0x1004] == 0x11 && v[0x1005] == 0x22 && v[0x1006] == 0x33 && v[0x1007] == 0x44);
    /* Translation off leaves the swaps to the surfaces. */
    wr(RADEON_SURFACE_CNTL, 0x100);
    dev->lfb_mapping.write_l(LFB + base + 16, 0x11223344, dev);
    CHECK(v[16] == 0x11 && v[19] == 0x44);
    dev->lfb_mapping.write_l(LFB + base + 0x1008, 0x11223344, dev);
    CHECK(v[0x1008] == 0x44 && v[0x100b] == 0x11);
    /* With the swaps cleared the bytes read as they lie. */
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, 0);
    CHECK(dev->lfb_mapping.read_l(LFB + base, dev) == 0x44332211);
    /* NONSURF alone swaps; a dword across the surface's end takes each
       side's swap, as the CPU's two bus cycles do. */
    wr(RADEON_SURFACE_CNTL, 2u << 20);
    CHECK(dev->lfb_mapping.read_l(LFB + base + 0x1000, dev) == 0x33441122);
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, 2u << 20);
    wr(RADEON_SURFACE_CNTL, 1u << 20);
    dev->lfb_mapping.write_l(LFB + base + 0x7fe, 0xddccbbaa, dev);
    CHECK(v[0x7fd] == 0xaa && v[0x7fc] == 0xbb && v[0x801] == 0xcc && v[0x800] == 0xdd);
    ati_radeon7000_pci_device.close(dev);
}

/* SURFACE_ACCESS_FLAGS (M6 RRG pp. 2-357 to 2-359): a write or read
   through BAR0 raises the flag of the surface that holds it, or
   NONSURF's, and LINEAR's; one through the VGA window VGA's. Each
   surface's two flags read in SURFn_INFO [24] and [25];
   SURFACE_ACCESS_CLR clears the flags its ones name. */
static void
surface_flags_tests(void)
{
    const uint32_t base  = 0x120000;
    svga_t        *svga  = NULL;
    const uint32_t flags = RADEON_SURFACE_ACCESS_FLAGS;

    open_decoded(NULL);
    svga = &dev->svga;
    CHECK(rd(flags) == 0);
    wr(RADEON_SURFACE0_LOWER_BOUND + 16, base); /* SURFACE1, no pitch */
    wr(RADEON_SURFACE0_LOWER_BOUND + 20, base + 0x7ff);
    dev->lfb_mapping.write_l(LFB + radeon_aper_size(dev) + base + 0x10, 1, dev);
    CHECK(rd(flags) == 0x202);
    CHECK((rd(RADEON_SURFACE0_LOWER_BOUND + 24) & 0x03000000) == 0x01000000);
    (void) dev->lfb_mapping.read_b(LFB + base + 0x800, dev);
    CHECK(rd(flags) == 0x03000202);
    svga->mapping.write_b(0xa0000, 0x12, svga->mapping.priv);
    (void) svga->mapping.read_b(0xa0000, svga->mapping.priv);
    CHECK(rd(flags) == 0x07000602);
    /* The writes do nothing to the flags; the clear's ones do. */
    wr(flags, 0);
    wr(RADEON_SURFACE0_LOWER_BOUND + 24, 0x03000000);
    CHECK(rd(flags) == 0x07000602 && (rd(RADEON_SURFACE0_LOWER_BOUND + 24) & 0x03000000) == 0x01000000);
    wr(RADEON_SURFACE_ACCESS_CLR, 0x01000002);
    CHECK(rd(flags) == 0x06000600 && !(rd(RADEON_SURFACE0_LOWER_BOUND + 24) & 0x03000000));
    (void) dev->lfb_mapping.read_w(LFB + base + 2, dev);
    CHECK(rd(flags) == 0x06020600 && (rd(RADEON_SURFACE0_LOWER_BOUND + 24) & 0x03000000) == 0x02000000);
    wr(RADEON_SURFACE_ACCESS_CLR, 0xffffffff);
    CHECK(rd(flags) == 0);
    /* Moved bounds hold other addresses at once. */
    wr(RADEON_SURFACE0_LOWER_BOUND + 16, base + 0x800);
    wr(RADEON_SURFACE0_LOWER_BOUND + 20, base + 0xfff);
    dev->lfb_mapping.write_b(LFB + base, 1, dev);
    dev->lfb_mapping.write_b(LFB + base + 0x800, 1, dev);
    CHECK(rd(flags) == 0x302);
    ati_radeon7000_pci_device.close(dev);
}

/* A target for the display's lines, as the emulator's monitor has. */
static bitmap_t *
target_alloc(void)
{
    bitmap_t *bm = calloc(1, sizeof(bitmap_t));

    bm->w   = 1024;
    bm->h   = 600;
    bm->dat = calloc((size_t) bm->w * bm->h, sizeof(uint32_t));
    for (int y = 0; y < bm->h; y++)
        bm->line[y] = bm->dat + (size_t) y * bm->w;
    dev->svga.monitor->target_buffer = bm;
    return bm;
}

static void
target_free(bitmap_t *bm)
{
    dev->svga.monitor->target_buffer = NULL;
    free(bm->dat);
    free(bm);
}

/* Display line y as the core draws it, at the border's offsets. */
static const uint32_t *
draw_line(int y)
{
    svga_t *svga = &dev->svga;

    svga->displine   = y;
    svga->memaddr    = (uint32_t) y * 8;
    svga->fullchange = 1;
    svga->render(svga);
    return svga->monitor->target_buffer->line[y + svga->y_add] + svga->x_add;
}

/* The core's frame end: each page's mark counts down (svga_poll). */
static void
frame_end(void)
{
    svga_t *svga = &dev->svga;

    for (uint32_t page = 0; page < ((svga->vram_mask + 1) >> 12); page++) {
        if (svga->changedvram[page])
            svga->changedvram[page]--;
    }
    svga->fullchange = 0;
}

/* The vertical retrace: the leading edge of VSYNC, then the start of its
   last line, where CRTC_VSTAT_MODE 0x takes the offset. */
static void
retrace(void)
{
    dev->svga.vsync_callback(&dev->svga);
    dev->disp.take_timer.callback(dev->disp.take_timer.priv);
}

/* Display line y on a frame that is not a full redraw, as svga_poll has
   it: with the cursor on the line, the pages at the core's scan address
   are marked and the cursor, latched at the frame's start, is drawn after
   the line. */
static void
later_line(int y, int cursor)
{
    svga_t        *svga = &dev->svga;
    const uint32_t scan = (uint32_t) y * 8;

    svga->displine    = y;
    svga->memaddr     = scan;
    svga->hwcursor_on = cursor;
    if (cursor)
        svga->changedvram[scan >> 12] = svga->changedvram[(scan >> 12) + 1] = 2;
    svga->render(svga);
    if (cursor) {
        svga->hwcursor_latch = svga->hwcursor;
        svga->hwcursor_draw(svga, y + svga->y_add);
        radeon_ov0_finish(dev);
    }
    svga->hwcursor_on = 0;
}

static uint8_t
rd8(uint32_t off)
{
    return dev->mmio_mapping.read_b(REGS + off, dev);
}

static void
wr8(uint32_t off, uint8_t val)
{
    dev->mmio_mapping.write_b(REGS + off, val, dev);
}

#define I2C_CNTL_0 0x0090
#define I2C_CNTL_1 0x0094
#define I2C_DATA   0x0098
#define I2C_DONE   0x00000001
#define I2C_NACK   0x00000002
#define I2C_START  0x00000100
#define I2C_STOP   0x00000200
#define I2C_RECV   0x00000400
#define I2C_GO     0x00001000
#define I2C_EN     0x00020000

/* The multimedia I2C master at 90h (vid_ati_i2c_master.c). */
static void
i2c_tests(void)
{
    uint8_t rom[256];
    void   *eeprom;

    open_board(NULL);

    /* ATI 4.13.7189's miniVDD on the 7200 (trace): it enables the
       engine, clears the status with a soft reset, then aborts with
       ABORT|GO in byte 1 and polls that byte until GO falls. */
    wr8(I2C_CNTL_1 + 2, 0x03);
    wr8(I2C_CNTL_1 + 2, 0x02);
    wr8(I2C_CNTL_0, 0xa7);
    CHECK(!(rd8(I2C_CNTL_0) & 0x07));
    wr8(I2C_CNTL_0, 0xa0);
    wr8(I2C_CNTL_0 + 1, 0x18);
    CHECK(!(rd8(I2C_CNTL_0 + 1) & (I2C_GO >> 8)));

    /* Nothing answers on the board's bus: the address byte is not
       acknowledged. */
    wr(I2C_CNTL_0, 0x27);
    wr(I2C_DATA, 0xa0);
    wr(I2C_DATA, 0x00);
    wr(I2C_CNTL_1, I2C_EN | (1 << 8) | 1);
    wr(I2C_CNTL_0, I2C_GO | I2C_START | I2C_STOP);
    CHECK((rd(I2C_CNTL_0) & (I2C_GO | I2C_DONE | I2C_NACK)) == I2C_NACK);

    /* A part on the bus answers: a random read of two bytes at 10h. */
    for (unsigned i = 0; i < sizeof(rom); i++)
        rom[i] = (uint8_t) (i ^ 0x5a);
    eeprom = i2c_eeprom_init(dev->mm_i2c.bus, 0x50, rom, sizeof(rom), 0);
    wr(I2C_CNTL_0, 0x27);
    wr(I2C_DATA, 0xa0);
    wr(I2C_DATA, 0x10);
    wr(I2C_CNTL_1, I2C_EN | (1 << 8) | 1);
    wr(I2C_CNTL_0, I2C_GO | I2C_START);
    CHECK((rd(I2C_CNTL_0) & (I2C_GO | I2C_DONE | I2C_NACK)) == I2C_DONE);
    wr(I2C_CNTL_0, 0x27);
    wr(I2C_DATA, 0xa1);
    wr(I2C_CNTL_1, I2C_EN | (1 << 8) | 2);
    wr(I2C_CNTL_0, I2C_GO | I2C_START | I2C_STOP | I2C_RECV);
    CHECK((rd(I2C_CNTL_0) & (I2C_GO | I2C_DONE | I2C_NACK)) == I2C_DONE);
    CHECK(rd8(I2C_DATA) == (0x10 ^ 0x5a));
    CHECK(rd8(I2C_DATA) == (0x11 ^ 0x5a));
    i2c_eeprom_close(eeprom);
    ati_radeon7000_pci_device.close(dev);
}

/* CRTC_EN clear holds the CRTC in reset: its counters stop, so it raises
   no vertical blank, sync or line events and counts no frames, and the
   core keeps a blank 640x480 raster whatever the timing registers hold.
   Linux's X server (xf86-video-ati, UMS) writes CRTC_GEN_CNTL 05000000h
   and CRTC_EXT_CNTL 700h while the timing registers still hold their
   reset zeros; read as a 1x1 frame, the vertical blank interrupt it had
   enabled came every 2 us (trace). */
static void
crtc_reset_tests(void)
{
    const uint32_t raster = RADEON_INT_VBLANK | RADEON_INT_VLINE | RADEON_INT_VSYNC;
    uint32_t       frame;

    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_EVENTS);
    wr(RADEON_GEN_INT_CNTL, RADEON_INT_VBLANK);
    dev->svga.vblank_start(&dev->svga);
    CHECK((rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VBLANK) && harness_irq_level);
    wr(RADEON_GEN_INT_STATUS, raster);

    wr(RADEON_CRTC_GEN_CNTL, 0x05000000);
    wr(RADEON_CRTC_EXT_CNTL, 0x00000700);
    for (uint32_t r = 0; r < 4; r++)
        wr(RADEON_CRTC_H_TOTAL_DISP + 4 * r, 0);
    CHECK(dev->svga.htotal == 100 && dev->svga.vtotal == 525 && dev->svga.dispend == 480);
    CHECK(dev->svga.render == svga_render_blank);
    frame = rd(RADEON_CRTC_CRNT_FRAME);
    dev->svga.vblank_start(&dev->svga);
    retrace();
    CHECK(!(rd(RADEON_GEN_INT_STATUS) & raster) && !harness_irq_level);
    CHECK(rd(RADEON_CRTC_CRNT_FRAME) == frame && !timer_is_on(&dev->disp.vline_timer));

    /* The held vertical counter is CRTC_V_DISP, wherever the core's raster
       is [M6 RRG p. 2-212]; the line trigger window sees it. Sitting at
       the display's end, CRTC_STATUS reads it in vertical blank on an odd
       line. */
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    dev->svga.vc     = 100;
    dev->svga.dispon = 1;
    CHECK(((rd(RADEON_CRTC_VLINE_CRNT_VLINE) >> 16) & 0xfff) == 479);
    CHECK((rd(RADEON_CRTC_STATUS) & 5) == 5);
    wr(RADEON_CRTC_GUI_TRIG_VLINE, 0x01ea01d6);
    CHECK(rd(RADEON_CRTC_GUI_TRIG_VLINE) & 0x80000000);
    wr(RADEON_CRTC_GUI_TRIG_VLINE, 0x00c80000);
    CHECK(!(rd(RADEON_CRTC_GUI_TRIG_VLINE) & 0x80000000));

    /* Running again, it raises them again, and the raster's line is
       read. */
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    dev->svga.vc     = 100;
    dev->svga.dispon = 1;
    CHECK(!(rd(RADEON_CRTC_STATUS) & 5));
    dev->svga.vblank_start(&dev->svga);
    CHECK((rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VBLANK) && harness_irq_level);
    ati_radeon7000_pci_device.close(dev);
}

/* The primary display as Catalyst 6.2's Windows 98 driver sets its
   640x480 8 bpp desktop (trace): video memory at E0000000h, the tiled
   desktop at 118000h with a 768-byte pitch, an 8-bit DAC, a border of a
   character and 8 lines, and its 64x64 cursors 16 KB apart from 14000h.
   The CPU draws through SURFACE0 as rows. */
static void
display_tests(void)
{
    const uint32_t  base = 0x118000;
    bitmap_t       *bm;
    const uint32_t *line;

    open_decoded(NULL);
    CHECK(rd(RADEON_CRTC_GEN_CNTL) == 0x04000000 && rd(RADEON_DAC_CNTL) == 0xff00000a);
    CHECK(rd(RADEON_DAC_CNTL2) == 0x80 && rd(RADEON_CRTC_OFFSET_CNTL) == 0x10000000);
    CHECK(dev->svga.render == svga_render_blank || !(dev->svga.hoverride));

    wr(RADEON_MC_FB_LOCATION, 0xe3ffe000);
    wr(RADEON_DISPLAY_BASE_ADDR, 0xe0000000);
    wr(RADEON_SURFACE_CNTL, 0);
    wr(RADEON_SURFACE0_LOWER_BOUND, base);
    wr(RADEON_SURFACE0_LOWER_BOUND + 4, 0x00171fff);
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, 0x30);
    wr(RADEON_DAC_CNTL, 0x00604102);
    CHECK(dev->svga.dac_mask == 0 && (rd(RADEON_DAC_CNTL) >> 24) == 0);
    wr(RADEON_DAC_CNTL, 0xff604102);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_PITCH, 0x60);
    wr(RADEON_OVR_WID_LEFT_RIGHT, 0x00010001);
    wr(RADEON_OVR_WID_LEFT_RIGHT + 4, 0x00080008);
    /* The offset is locked in CRTC_OFFSET_CNTL, then written unlocked. */
    wr(RADEON_CRTC_OFFSET_CNTL, 0x80008000);
    CHECK(rd(RADEON_CRTC_OFFSET) == 0x80000000);
    wr(RADEON_CRTC_OFFSET, base);
    CHECK(rd(RADEON_CRTC_OFFSET) == (0x40000000 | base) && rd(RADEON_CRTC_OFFSET_CNTL) == 0x40008000);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.hdisp == 640 && dev->svga.dispend == 480 && dev->svga.htotal == 100 && dev->svga.vtotal == 525);
    CHECK(dev->svga.render != svga_render_blank);
    CHECK(dev->svga.monitor->mon_overscan_x == 16 && dev->svga.monitor->mon_overscan_y == 16);

    /* Vertical blank, then sync: the events, the offset taken, the frame
       counted. */
    nlines = 0;
    dev->svga.vblank_start(&dev->svga);
    CHECK((rd(RADEON_CRTC_STATUS) & 2) && (rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VBLANK));
    wr(RADEON_CRTC_STATUS, 2);
    CHECK(!(rd(RADEON_CRTC_STATUS) & 2));
    retrace();
    CHECK(rd(RADEON_CRTC_OFFSET) == base && (rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VSYNC));
    CHECK(rd(RADEON_CRTC_CRNT_FRAME) == 1 && dev->svga.x_add == 8 && dev->svga.y_add == 8);

    /* Palette entries 1 and 2, drawn through the surface at (300, 10)
       and (0, 9): rows 2 and 1 of the second band's tiles. */
    wr(RADEON_PALETTE_INDEX, 1);
    wr(RADEON_PALETTE_DATA, 0x00ff0000);
    wr(RADEON_PALETTE_DATA, 0x0000ff00);
    wr8(RADEON_PALETTE_INDEX + 2, 1);
    CHECK(rd(RADEON_PALETTE_DATA) == 0x00ff0000);
    dev->lfb_mapping.write_b(LFB + base + 10 * 768 + 300, 1, dev);
    dev->lfb_mapping.write_b(LFB + base + 9 * 768, 2, dev);
    bm   = target_alloc();
    line = draw_line(10);
    CHECK(line[300] == 0xffff0000 && line[299] == 0xff000000);
    line = draw_line(9);
    CHECK(line[0] == 0xff00ff00);

    /* A tiled start inside a tile: row 1, byte 0 of the second band's
       first tile shows line 9 at the top. */
    wr(RADEON_CRTC_OFFSET, base + 6144 + 256);
    retrace();
    line = draw_line(0);
    CHECK(line[0] == 0xff00ff00);
    line = draw_line(1);
    CHECK(line[300] == 0xffff0000);

    /* The same bytes scanned as rows. Without CRTC_OFFSET_FLIP_CNTL a
       line's end does not take the offset. */
    wr(RADEON_CRTC_OFFSET_CNTL, 0);
    wr(RADEON_CRTC_OFFSET, base + 6144);
    dev->svga.line_callback(&dev->svga);
    CHECK(rd(RADEON_CRTC_OFFSET) == ((base + 6144) | 0x40000000));
    retrace();
    line = draw_line(0);
    CHECK(line[256] == 0xff00ff00);

    /* With CRTC_OFFSET_FLIP_CNTL an offset is taken at the end of the
       line, not of the frame; CRTC_GUI_TRIG_OFFSET reads 1 until then.
       The rows from base show the pixel at line 8. */
    wr(RADEON_CRTC_OFFSET_CNTL, 0x00010000);
    wr(RADEON_CRTC_OFFSET, base);
    CHECK(rd(RADEON_CRTC_OFFSET) == (base | 0x40000000));
    line = draw_line(0);
    CHECK(line[256] == 0xff00ff00);
    dev->svga.line_callback(&dev->svga);
    CHECK(rd(RADEON_CRTC_OFFSET) == base);
    line = draw_line(8);
    CHECK(line[256] == 0xff00ff00);

    /* At four tiles a band the tiles of each pair swap on odd bands
       (macro_pair_tests): a start on band 1's first tile with
       CRTC_TILE_LINE 8, as the DDX computes it for line 8, shows row 8,
       its first 256 bytes in the band's second tile. */
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, 0x40);
    wr(RADEON_CRTC_PITCH, 0x80);
    dev->lfb_mapping.write_b(LFB + base + 8 * 1024 + 4, 1, dev);
    dev->lfb_mapping.write_b(LFB + base + 8 * 1024 + 260, 2, dev);
    CHECK(dev->svga.vram[base + 5 * 2048 + 4] == 1 && dev->svga.vram[base + 4 * 2048 + 4] == 2);
    wr(RADEON_CRTC_OFFSET_CNTL, 0x00008008);
    wr(RADEON_CRTC_OFFSET, base + 4 * 2048);
    retrace();
    line = draw_line(0);
    CHECK(line[4] == 0xffff0000 && line[260] == 0xff00ff00);
    wr(RADEON_SURFACE0_LOWER_BOUND + 8, 0x30);
    wr(RADEON_CRTC_PITCH, 0x60);
    wr(RADEON_CRTC_OFFSET_CNTL, 0x00010000);
    wr(RADEON_CRTC_OFFSET, base);
    retrace();

    /* Blanked by CRTC_DISPLAY_DIS and by DAC_PDWN. */
    wr(RADEON_CRTC_EXT_CNTL, 0x400);
    CHECK(dev->svga.render == svga_render_blank);
    wr(RADEON_CRTC_EXT_CNTL, 0);
    wr(RADEON_DAC_CNTL, 0xff60c102);
    CHECK(dev->svga.render == svga_render_blank);
    wr(RADEON_DAC_CNTL, 0xff604102);
    CHECK(dev->svga.render != svga_render_blank);

    /* The cursor: its registers wait for CUR_LOCK to clear, CRTC_CUR_EN
       with them. A premultiplied ARGB cursor (mode 2) at (100, 20). */
    wr(RADEON_CUR_HORZ_VERT_OFF, 0x80000000);
    wr(RADEON_CUR_HORZ_VERT_POSN, 0x80640014);
    wr(RADEON_CRTC_GEN_CNTL, 0x03210200);
    CHECK(!dev->svga.hwcursor.ena && rd(RADEON_CUR_HORZ_VERT_POSN) == 0x80640014);
    wr(RADEON_CUR_OFFSET, 0x14000);
    CHECK(dev->svga.hwcursor.ena && dev->svga.hwcursor.addr == 0x14000);
    CHECK(dev->svga.hwcursor.x == 100 && dev->svga.hwcursor.y == 20);
    dev->svga.vram[0x14000]  = 0x00;
    dev->svga.vram[0x14001]  = 0xff;
    dev->svga.vram[0x14002]  = 0x00;
    dev->svga.vram[0x14003]  = 0xff;
    dev->svga.hwcursor_latch = dev->svga.hwcursor;
    draw_line(20);
    dev->svga.hwcursor_draw(&dev->svga, 20 + dev->svga.y_add);
    radeon_ov0_finish(dev); /* the cursor's line queued, as the vertical blank finishes it */
    CHECK(bm->line[20 + dev->svga.y_add][dev->svga.x_add + 100] == 0xff00ff00);

    /* A line under the cursor is drawn again each frame, video memory
       changed or not, and once more after the cursor leaves it: a
       translucent pixel (XP's in-box driver's arrow shadow) blends over the
       frame once, and leaves no trail. */
    {
        const uint32_t *row = bm->line[20 + dev->svga.y_add] + dev->svga.x_add;
        uint32_t        bare;
        uint32_t        once;

        dev->svga.vram[base + 20 * 768 + 101] = 1;
        bare                                  = draw_line(20)[101];
        CHECK(bare == 0xffff0000);

        dev->svga.vram[0x14007]  = 0x80;
        dev->svga.hwcursor_latch = dev->svga.hwcursor;
        draw_line(20);
        dev->svga.hwcursor_draw(&dev->svga, 20 + dev->svga.y_add);
        radeon_ov0_finish(dev);
        once = row[101];
        CHECK(once != bare);
        for (int f = 0; f < 4; f++)
            frame_end();
        later_line(20, 1);
        CHECK(row[101] == once);
        frame_end();
        later_line(20, 0);
        CHECK(row[101] == bare);

        /* Catalyst 6.2's colour cursors (mode 1), the guide's colour
           AND/XOR: bit 31 is the AND bit, 0 shows the colour, 1 XORs it
           onto the screen. Mode 3's alpha is not premultiplied [M6 RRG
           p. 2-211]. */
        wr(RADEON_CRTC_GEN_CNTL, 0x03110200);
        dev->svga.vram[0x14004] = 0xff;
        dev->svga.vram[0x14005] = 0xff;
        dev->svga.vram[0x14006] = 0xff;
        dev->svga.vram[0x14007] = 0x80;
        dev->svga.vram[0x14003] = 0x00;
        later_line(20, 1);
        CHECK(row[100] == 0xff00ff00);
        CHECK(row[101] == (bare ^ 0xffffff));
        wr(RADEON_CRTC_GEN_CNTL, 0x03310200);
        dev->svga.vram[0x14007] = 0x80;
        later_line(20, 1);
        CHECK(row[101] == 0xffff8080);

        /* Mode 2's colour comes premultiplied by its alpha [p. 2-211]:
           Linux's ARGB cursor, which DCE4 shows as CURSOR_24_8_PRE_MULT
           (radeon_cursor.c). 20h + FFh * 7Fh / FFh = 9Fh on red. */
        wr(RADEON_CRTC_GEN_CNTL, 0x03210200);
        dev->svga.vram[0x14004] = 0x60;
        dev->svga.vram[0x14005] = 0x40;
        dev->svga.vram[0x14006] = 0x20;
        dev->svga.vram[0x14007] = 0x80;
        later_line(20, 1);
        CHECK(row[101] == 0xff9f4060);
    }

    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

static void
vga_out(uint16_t port, uint8_t val)
{
    dev->svga.video_out(port, val, dev);
}

static uint8_t
vga_in(uint16_t port)
{
    return dev->svga.video_in(port, dev);
}

/* The VGA core's ports against the extended registers: CRTC_EXT_CNTL's
   VCRTC_IDX_MASTER [29:24] is the VGA CRTC index, which ports 3B4h and
   3D4h reach six bits of; bit 30 picks the master or shadow set
   [M6 RRG p. 2-213]. */
static void
vga_port_tests(void)
{
    open_decoded(NULL);
    dev->svga.miscout = 0x67; /* colour ports; the harness stubs svga_out */
    vga_out(0x3d4, 0x15);
    CHECK(rd(RADEON_CRTC_EXT_CNTL) == 0x15000000);
    wr(RADEON_CRTC_EXT_CNTL, 0x4e000040);
    CHECK(vga_in(0x3d4) == 0x0e && rd(RADEON_CRTC_EXT_CNTL) == 0x4e000040);
    vga_out(0x3d4, 0x7f);
    CHECK(rd(RADEON_CRTC_EXT_CNTL) == 0x7f000040);
    ati_radeon7000_pci_device.close(dev);
}

/* The VGA CRTC's ports: MISC's GENMO_MONO_ADDRESS_B [0] puts them at
   3D4h and 3D5h, clear at 3B4h and 3B5h (M6 RRG p. 2-16); the index has
   six bits, VCRTC_IDX [5:0] (p. 2-172); CRT11's C0T7_WR_ONLY [7]
   protects CRT00 to CRT06, and CRT07 but its bit 4, LINE_CMP_B8
   (pp. 2-174, 2-178). */
static void
vga_crtc_tests(void)
{
    uint8_t before[8];

    open_decoded(NULL);
    dev->svga.miscout = 0x67;
    vga_out(0x3d4, 0x0e);
    vga_out(0x3d5, 0x12);
    CHECK(vga_in(0x3d5) == 0x12);
    dev->svga.miscout = 0x66;
    vga_out(0x3d4, 0x0f); /* the colour index port, gone */
    CHECK(vga_in(0x3b4) == 0x0e && vga_in(0x3b5) == 0x12);
    vga_out(0x3b4, 0x0f);
    vga_out(0x3b5, 0x34);
    CHECK(dev->svga.crtc[0x0f] == 0x34 && (rd(RADEON_CRTC_EXT_CNTL) >> 24) == 0x0f);
    dev->svga.miscout = 0x67;
    vga_out(0x3d4, 0xff);
    CHECK(vga_in(0x3d4) == 0x3f);

    for (uint8_t i = 0; i < 8; i++) {
        vga_out(0x3d4, i);
        before[i] = vga_in(0x3d5);
    }
    vga_out(0x3d4, 0x11);
    vga_out(0x3d5, 0x80);
    for (uint8_t i = 0; i < 8; i++) {
        vga_out(0x3d4, i);
        vga_out(0x3d5, (uint8_t) ~before[i]);
        CHECK(vga_in(0x3d5) == ((i < 7) ? before[i] : (before[7] ^ 0x10)));
    }
    vga_out(0x3d4, 0x08);
    vga_out(0x3d5, 0x5a);
    CHECK(vga_in(0x3d5) == 0x5a);
    vga_out(0x3d4, 0x11);
    vga_out(0x3d5, 0x00);
    vga_out(0x3d4, 0x00);
    vga_out(0x3d5, (uint8_t) ~before[0]);
    CHECK(vga_in(0x3d5) == (uint8_t) ~before[0]);
    ati_radeon7000_pci_device.close(dev);
}

/* CR0C and CR0D, the VGA start address, move a VGA mode's frame only:
   an extended frame starts at CRTC_OFFSET [M6 RRG pp. 2-204, 2-209]. */
static void
vga_start_tests(void)
{
    open_decoded(NULL);
    dev->svga.miscout = 0x67;
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    vga_out(0x3d4, 0x0c);
    vga_out(0x3d5, 0x01);
    vga_out(0x3d4, 0x0d);
    vga_out(0x3d5, 0x40);
    CHECK(dev->svga.memaddr_latch == 0);
    wr(RADEON_CRTC_GEN_CNTL, 0);
    vga_out(0x3d5, 0x50);
    CHECK(dev->svga.memaddr_latch == 0x150);
    ati_radeon7000_pci_device.close(dev);
}

/* The svga core picks its renderer for a VGA 256-colour mode by
   svga->bpp, which an extended mode must not leave behind: after X-VESA's
   last VBE mode (0124h, 1280x1024x32) the 7000 BIOS's mode 3 and Quake's
   mode 13h write CRTC_GEN_CNTL 02000200h (c000:6ccb, trace), and a depth
   of 32 had the core draw mode 13h with its 32 bpp renderer, four
   squeezed copies. */
static void
vga_depth_tests(void)
{
    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x009f00d3);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x03ff0429);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000600);
    CHECK(dev->disp.bits == 32);
    wr(RADEON_CRTC_GEN_CNTL, 0x02000200);
    CHECK(dev->svga.bpp == 8);
    ati_radeon7000_pci_device.close(dev);
}

/* The VGA CRTC's timing registers are mirror bits of the extended CRTC's
   [M6 RRG pp. 2-172 to 2-179]: CRT00 and CRT01 the low bytes of
   CRTC_H_TOTAL and CRTC_H_DISP, CRT04 of CRTC_H_SYNC_STRT_CHAR, CRT05
   [4:0] of CRTC_H_SYNC_WID, CRT06, CRT12 and CRT10 of CRTC_V_TOTAL,
   CRTC_V_DISP and CRTC_V_SYNC_STRT, whose bits 8 and 9 are CRT07's, and
   CRT11 [3:0] of CRTC_V_SYNC_WID. One register under two addresses, so
   each reads back what the other wrote. Both BIOSes' INT 10h AH=00 relies
   on it: it writes CRT12 = V_DISP - 1 and reads CRTC_V_TOTAL_DISP back
   (Radeon 7000 PCI 113-85534-101 @c000:2192, Radeon 7200 113-70702-100
   @c000:52da). */
static void
vga_crtc_mirror_tests(void)
{
    static const uint8_t mode_12h[][2] = {
        { 0x11, 0x0c },
        { 0x00, 0x5f },
        { 0x01, 0x4f },
        { 0x04, 0x54 },
        { 0x05, 0x80 },
        { 0x06, 0x0b },
        { 0x07, 0x3e },
        { 0x10, 0xea },
        { 0x12, 0xdf },
        { 0x11, 0x8c }
    };

    open_decoded(NULL);
    dev->svga.miscout = 0x67;

    /* The BIOS's probe after VBE mode 010Eh. */
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x018f01c0);
    vga_out(0x3d4, 0x12);
    CHECK(vga_in(0x3d5) == 0x8f);
    vga_out(0x3d5, 0x8e);
    CHECK(rd(RADEON_CRTC_H_TOTAL_DISP + 8) == 0x018e01c0);

    /* A VGA mode's table (mode 12h, as the trace shows it) sets the mirror
       bits, the extended fields' other bits kept. */
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x01ff03ff);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x003f1fff);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0);
    for (unsigned i = 0; i < sizeof(mode_12h) / sizeof(mode_12h[0]); i++) {
        vga_out(0x3d4, mode_12h[i][0]);
        vga_out(0x3d5, mode_12h[i][1]);
    }
    CHECK(rd(RADEON_CRTC_H_TOTAL_DISP) == 0x014f035f);
    CHECK(rd(RADEON_CRTC_H_TOTAL_DISP + 4) == 0x00201aa7);
    CHECK(rd(RADEON_CRTC_H_TOTAL_DISP + 8) == 0x01df020b);
    CHECK(rd(RADEON_CRTC_H_TOTAL_DISP + 12) == 0x000c01ea);

    /* An extended mode's registers read back through the VGA's, the
       other bits of CRT05, CRT07 and CRT11 kept. */
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0288);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x02ff030c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008203e9);
    {
        static const uint8_t want[][2] = {
            { 0x00, 0x63 },
            { 0x01, 0x4f },
            { 0x04, 0x51 },
            { 0x05, 0x8c },
            { 0x06, 0x0c },
            { 0x07, 0xfd },
            { 0x10, 0xe9 },
            { 0x11, 0x82 },
            { 0x12, 0xff }
        };

        for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
            vga_out(0x3d4, want[i][0]);
            CHECK(vga_in(0x3d5) == want[i][1]);
        }
    }

    /* CRT11's protect holds CRT00 to CRT06 against the VGA port only. */
    vga_out(0x3d4, 0x11);
    vga_out(0x3d5, 0x82 | 0x80);
    vga_out(0x3d4, 0x00);
    vga_out(0x3d5, 0x5f);
    CHECK(rd(RADEON_CRTC_H_TOTAL_DISP) == 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f005f);
    CHECK(vga_in(0x3d5) == 0x5f);

    /* In an extended mode a VGA write moves the extended display. */
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.dispend == 768);
    vga_out(0x3d4, 0x12);
    vga_out(0x3d5, 0xdf);
    CHECK(dev->svga.dispend == 736);

    /* A reset clears both, one register. */
    ati_radeon7000_pci_device.reset(dev);
    vga_out(0x3d4, 0x12);
    CHECK(!rd(RADEON_CRTC_H_TOTAL_DISP + 8) && !vga_in(0x3d5));
    ati_radeon7000_pci_device.close(dev);
}

/* The VGA window as the CPU reaches it, and video memory's dwords. */
static void
vga_wb(uint32_t addr, uint8_t val)
{
    dev->svga.mapping.write_b(addr, val, dev->svga.mapping.priv);
}

static void
vga_wl(uint32_t addr, uint32_t val)
{
    dev->svga.mapping.write_l(addr, val, dev->svga.mapping.priv);
}

static uint32_t
vga_rl(uint32_t addr)
{
    return dev->svga.mapping.read_l(addr, dev->svga.mapping.priv);
}

static uint32_t
vram32(uint32_t addr)
{
    uint32_t v;

    memcpy(&v, &dev->svga.vram[addr], 4);
    return v;
}

/* MEM_VGA_WP_SEL and MEM_VGA_RP_SEL page the VGA window's two 32 KB
   halves, A0000h with [11:0] and A8000h with [27:16], while
   CRTC_EXT_CNTL's VGA_MEM_PS_EN uses them [M6 RRG pp. 2-213, 2-336]; the
   extended display alone does not. A page is 32 KB of video memory:
   VGA_ATI_LINEAR packs chain 4, so the window's bytes are memory's and 64
   KB window N is pages 2N and 2N+1; without it the core spreads the
   window over four planes and window N is pages 8N and 8N+4 (both BIOSes'
   VBE 4F05h). A 64 MB board shows all twelve bits. A paged access raises
   the VGA's access flags. The harness's core keeps the CPU address, so
   an unpaged access lands there. */
static void
vga_page_tests(void)
{
    const uint32_t ext = 0x00080008; /* VGA_MEM_PS_EN, VGA_ATI_LINEAR */

    open_sized_card(&ati_radeon7000_pci_device, NULL, 64);
    decode_bars();
    dev->svga.miscout   = 0x67;
    dev->svga.gdcreg[6] = 0x04; /* 64 KB at A0000h; the harness stubs svga_out */
    dev->svga.gdcreg[8] = 0xff;
    dev->svga.chain4    = 0x08;
    wr(RADEON_MEM_VGA_WP_SEL, 0xffffffff);
    CHECK(rd(RADEON_MEM_VGA_WP_SEL) == 0x0fff0fff);
    wr(RADEON_MEM_VGA_WP_SEL, 0x00050004);
    dev->mmio_mapping.write_w(REGS + RADEON_MEM_VGA_WP_SEL + 2, 0x0405, dev); /* the BIOS's word write */
    wr(RADEON_MEM_VGA_RP_SEL, 0x00090008);
    memcpy(&dev->svga.vram[0x8 * 0x8000 + 0x30], &(uint32_t) { 0x5252b380 }, 4);
    memcpy(&dev->svga.vram[0x9 * 0x8000 + 0x40], &(uint32_t) { 0x5252b381 }, 4);
    memcpy(&dev->svga.vram[0x8 * 0x2000 + 0x30], &(uint32_t) { 0x5252b382 }, 4);

    /* Unpaged, in a VGA mode and in an extended one. */
    vga_wl(0xa0010, 0x5252b300);
    CHECK(vram32(0xa0010) == 0x5252b300 && !vga_rl(0xa0030));
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    vga_wl(0xa0010, 0x5252b301);
    CHECK(vram32(0xa0010) == 0x5252b301 && !vga_rl(0xa0030));
    wr(RADEON_CRTC_GEN_CNTL, 0);
    CHECK(!vram32(0x4 * 0x8000 + 0x10));

    wr(RADEON_CRTC_EXT_CNTL, ext);
    CHECK(dev->svga.packed_chain4 && dev->svga.fast);
    wr(RADEON_SURFACE_ACCESS_CLR, 0xffffffff);
    vga_wl(0xa0010, 0x5252b310);
    vga_wl(0xa8020, 0x5252b311);
    CHECK(vram32(0x4 * 0x8000 + 0x10) == 0x5252b310 && vram32(0x405 * 0x8000 + 0x20) == 0x5252b311);
    CHECK(vga_rl(0xa0030) == 0x5252b380 && vga_rl(0xa8040) == 0x5252b381);
    CHECK(rd(RADEON_SURFACE_ACCESS_FLAGS) == 0x04000400); /* the VGA's, as unpaged */
    wr(RADEON_MEM_VGA_WP_SEL, 0x00060004);                /* VBE 4F05h, pages already on */
    vga_wb(0xa8018, 0x5a);
    CHECK(dev->svga.vram[0x6 * 0x8000 + 0x18] == 0x5a);

    /* An extended mode as the 7000 BIOS's VBE 4F02h leaves it once the
       CR12 probe has found the mirror: CRTC_EXT_CNTL 00088048h (the
       7200's 00080048h), paged. */
    wr(RADEON_CRTC_EXT_CNTL, 0x00088048);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000400);
    vga_wb(0xa8019, 0x5b);
    CHECK(dev->svga.vram[0x6 * 0x8000 + 0x19] == 0x5b);
    wr(RADEON_CRTC_GEN_CNTL, 0);

    wr(RADEON_CRTC_EXT_CNTL, ext & ~0x8u);
    CHECK(!dev->svga.packed_chain4 && !dev->svga.fast);
    vga_wb(0xa0010, 0x77);
    CHECK(dev->svga.vram[0x4 * 0x2000 + 0x10] == 0x77 && vga_rl(0xa0030) == 0x5252b382);

    /* A 128 KB window's B0000h half and a window MISC does not decode
       keep the VGA's decode. */
    dev->svga.gdcreg[6] = 0x00;
    vga_wb(0xb0010, 0x78);
    CHECK(dev->svga.vram[0xb0010] == 0x78);
    dev->svga.miscout = 0x65;
    vga_wb(0xa0011, 0x79);
    CHECK(dev->svga.vram[0xa0011] == 0x79 && !dev->svga.vram[0x4 * 0x2000 + 0x11]);

    /* A reset clears the selects and VGA_MEM_PS_EN. */
    ati_radeon7000_pci_device.reset(dev);
    dev->svga.miscout   = 0x67;
    dev->svga.gdcreg[6] = 0x04;
    CHECK(!rd(RADEON_MEM_VGA_WP_SEL) && !rd(RADEON_MEM_VGA_RP_SEL));
    vga_wb(0xa0012, 0x7a);
    CHECK(dev->svga.vram[0xa0012] == 0x7a);
    ati_radeon7000_pci_device.close(dev);
}

/* CRTC_GEN_CNTL.CRTC_VSTAT_MODE's upper bit picks where in the retrace
   a written CRTC_OFFSET is taken: clear, at the start of the retrace's
   last line; set, at the leading edge of VSYNC [M6 RRG p. 2-210]. The
   harness's lines take 2000 ticks; VSYNC starts on line 490 of 525. */
static void
vstat_mode_tests(void)
{
    pc_timer_t *t;

    open_decoded(NULL);
    t = &dev->disp.take_timer;
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_CRTC_OFFSET, 0x1000);
    dev->svga.vsync_callback(&dev->svga);
    CHECK((rd(RADEON_CRTC_OFFSET) & 0x40000000) && (t->ts_integer - tsc == 34 * 2000));
    t->callback(t->priv);
    CHECK(!(rd(RADEON_CRTC_OFFSET) & 0x40000000) && dev->disp.taken == 0x1000);

    wr(RADEON_CRTC_GEN_CNTL, 0x03040200);
    wr(RADEON_CRTC_OFFSET, 0x2000);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(!(rd(RADEON_CRTC_OFFSET) & 0x40000000) && dev->disp.taken == 0x2000);
    ati_radeon7000_pci_device.close(dev);
}

/* CRTC_OFFSET_LOCK [31] is one bit: CRTC_OFFSET_RIGHT's and
   CRTC_OFFSET_CNTL's are mirrors of CRTC_OFFSET's (M6 RRG pp. 2-203 to
   2-206). A write to any of the three sets or clears it in all. */
static void
offset_lock_tests(void)
{
    static const uint32_t offs[3] = { RADEON_CRTC_OFFSET_RIGHT, RADEON_CRTC_OFFSET, RADEON_CRTC_OFFSET_CNTL };

    open_decoded(NULL);
    for (unsigned i = 0; i < 3; i++) {
        wr(offs[i], rd(offs[i]) | 0x80000000);
        for (unsigned j = 0; j < 3; j++)
            CHECK(rd(offs[j]) & 0x80000000);
        wr(offs[i], rd(offs[i]) & ~0x80000000u);
        for (unsigned j = 0; j < 3; j++)
            CHECK(!(rd(offs[j]) & 0x80000000));
    }
    ati_radeon7000_pci_device.close(dev);
}

/* CRTC_VLINE [11:0] names the line whose start raises CRTC_VLINE_STAT,
   GEN_INT_STATUS [1]; CRTC_CRNT_VLINE [27:16] reads the raster's line
   (M6 RRG pp. 2-86, 2-202), which Linux reads for the scan position
   (radeon_display.c, radeon_get_crtc_scanoutpos). The harness's lines
   take 2000 ticks and VSYNC starts on line 490 of 525: line 100 comes
   135 lines after it. A line past the total never comes. */
static void
vline_tests(void)
{
    pc_timer_t *t;

    open_decoded(NULL);
    t = &dev->disp.vline_timer;
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_CRTC_VLINE_CRNT_VLINE, 0xffffffff);
    dev->svga.vc = 200;
    CHECK(rd(RADEON_CRTC_VLINE_CRNT_VLINE) == ((200u << 16) | 0xfff));
    wr(RADEON_CRTC_VLINE_CRNT_VLINE, 100);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_EVENTS);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(t->ts_integer - tsc == 135 * 2000);
    CHECK(!(rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VLINE));
    t->callback(t->priv);
    CHECK(rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VLINE);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_VLINE);
    CHECK(!(rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VLINE));
    t->ts_integer = 1; /* the harness's timers keep no enable flag */
    wr(RADEON_CRTC_VLINE_CRNT_VLINE, 600);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(t->ts_integer == 1);
    ati_radeon7000_pci_device.close(dev);
}

/* Stereo: with CRTC_STEREO_OFFSET_EN frames alternate between the left
   eye and the right's offset, pitch and tiling; CRTC_STEREO_SYNC reads
   STEREOSYNC as CRTC_STEREO_SYNC_EN drives it: 0 low, 1 high on the
   left, 2 high, 3 high on the right [M6 RRG pp. 2-203, 2-205, 2-207].
   The even frames show the left eye (modelled). */
static void
stereo_tests(void)
{
    uint32_t left;

    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_CRTC_PITCH, 0x00a00050);
    wr(RADEON_CRTC_OFFSET_RIGHT, 0x20000);
    wr(RADEON_CRTC_OFFSET_CNTL, 0x10164000);
    wr(RADEON_CRTC_OFFSET, 0x1000);
    retrace();
    if (dev->disp.frame & 1)
        retrace();
    left = dev->disp.scan_vram;
    CHECK((rd(RADEON_CRTC_OFFSET_CNTL) & 0x00200000) && !dev->disp.tiled && dev->disp.pitch == 0x50 * 8);
    retrace();
    CHECK(!(rd(RADEON_CRTC_OFFSET_CNTL) & 0x00200000) && dev->disp.tiled && dev->disp.pitch == 0xa0 * 8);
    CHECK(dev->disp.scan_vram == left - 0x1000 + 0x20000);
    wr(RADEON_CRTC_OFFSET_CNTL, 0x101c0000);
    CHECK(rd(RADEON_CRTC_OFFSET_CNTL) & 0x00200000);
    CHECK(dev->disp.scan_vram == left && dev->disp.pitch == 0x50 * 8);
    wr(RADEON_CRTC_OFFSET_CNTL, 0x10180000);
    CHECK(rd(RADEON_CRTC_OFFSET_CNTL) & 0x00200000);
    wr(RADEON_CRTC_OFFSET_CNTL, 0x10100000);
    CHECK(!(rd(RADEON_CRTC_OFFSET_CNTL) & 0x00200000));
    ati_radeon7000_pci_device.close(dev);
}

/* Waking from CRTC_HSYNC_DIS or CRTC_VSYNC_DIS: while the display slept
   the core blacked the screen and kept its size back (svga_doblit), so
   the wake asks for the size again and redraws every line. Mode sets
   wake this way (Linux radeon_crtc_dpms; the first switch from VGA text
   to an extended mode stayed black). */
static void
dpms_wake_tests(void)
{
    open_decoded(NULL);
    dev->svga.monitor->mon_changeframecount = 2;
    wr(RADEON_CRTC_EXT_CNTL, 0x00000740);
    CHECK(dev->svga.dpms);
    video_force_resize_set_monitor(0, dev->svga.monitor_index);
    dev->svga.fullchange = 0;
    wr(RADEON_CRTC_EXT_CNTL, 0x00008040);
    CHECK(!dev->svga.dpms && video_force_resize_get_monitor(dev->svga.monitor_index) && (dev->svga.fullchange == 2));
    video_force_resize_set_monitor(0, dev->svga.monitor_index);
    wr(RADEON_CRTC_PITCH, 0x00500050);
    CHECK(!video_force_resize_get_monitor(dev->svga.monitor_index));
    ati_radeon7000_pci_device.close(dev);
}

/* The DPMS states as the drivers set them on CRTC 1. DDX 6.9.0
   (legacy_crtc.c): standby CRTC_DISPLAY_DIS and CRTC_HSYNC_DIS, suspend
   CRTC_DISPLAY_DIS and CRTC_VSYNC_DIS, off all three and
   CRTC_DISP_REQ_EN_B. Linux and DDX 6.13 (radeon_crtc_dpms,
   legacy_crtc_dpms): each state CRTC_EN clear, CRTC_DISP_REQ_EN_B and
   all three; the primary DAC's DAC_PDWN and DAC_PDWN_R, _G and _B
   (radeon_legacy_primary_dac_dpms). Each blanks the screen and stops the
   syncs it names; on undoes it. */
#define CRTC_DISP_REQ_EN_B 0x04000000
#define CRTC_EN            0x02000000
#define CRTC_DPMS_MASK     0x00000700 /* CRTC_DISPLAY_DIS, CRTC_VSYNC_DIS, CRTC_HSYNC_DIS */
#define DAC_PDWN           0x00008000
#define DAC_PDWN_RGB       0x00070000
static void
dpms_modes_tests(void)
{
    static const struct {
        uint32_t gen;
        uint32_t ext;
    } ddx69[] = {
        { 0,                  0x00000500 }, /* standby */
        { 0,                  0x00000600 }, /* suspend */
        { CRTC_DISP_REQ_EN_B, 0x00000700 }, /* off */
    };

    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.render != svga_render_blank && !dev->svga.dpms);
    for (unsigned i = 0; i < sizeof(ddx69) / sizeof(ddx69[0]); i++) {
        wr(RADEON_CRTC_GEN_CNTL, (rd(RADEON_CRTC_GEN_CNTL) & ~CRTC_DISP_REQ_EN_B) | ddx69[i].gen);
        wr(RADEON_CRTC_EXT_CNTL, (rd(RADEON_CRTC_EXT_CNTL) & ~CRTC_DPMS_MASK) | ddx69[i].ext);
        CHECK(dev->svga.render == svga_render_blank && dev->svga.dpms);
        wr(RADEON_CRTC_GEN_CNTL, rd(RADEON_CRTC_GEN_CNTL) & ~CRTC_DISP_REQ_EN_B);
        wr(RADEON_CRTC_EXT_CNTL, rd(RADEON_CRTC_EXT_CNTL) & ~CRTC_DPMS_MASK);
        CHECK(dev->svga.render != svga_render_blank && !dev->svga.dpms);
    }

    /* Linux: the CRTC, then the DAC. */
    wr(RADEON_CRTC_GEN_CNTL, (rd(RADEON_CRTC_GEN_CNTL) & ~CRTC_EN) | CRTC_DISP_REQ_EN_B);
    wr(RADEON_CRTC_EXT_CNTL, rd(RADEON_CRTC_EXT_CNTL) | CRTC_DPMS_MASK);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | DAC_PDWN);
    wr(RADEON_DAC_MACRO_CNTL, rd(RADEON_DAC_MACRO_CNTL) | DAC_PDWN_RGB);
    CHECK(dev->svga.render == svga_render_blank && dev->svga.dpms);
    wr(RADEON_CRTC_GEN_CNTL, (rd(RADEON_CRTC_GEN_CNTL) & ~CRTC_DISP_REQ_EN_B) | CRTC_EN);
    wr(RADEON_CRTC_EXT_CNTL, rd(RADEON_CRTC_EXT_CNTL) & ~CRTC_DPMS_MASK);
    CHECK(dev->svga.render == svga_render_blank && !dev->svga.dpms);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) & ~DAC_PDWN);
    wr(RADEON_DAC_MACRO_CNTL, rd(RADEON_DAC_MACRO_CNTL) & ~DAC_PDWN_RGB);
    CHECK(dev->svga.render != svga_render_blank);
    ati_radeon7000_pci_device.close(dev);
}

/* CRTC_GEN_CNTL's scan bits on an 800x600 frame, its vertical registers
   703 lines, 600 shown, sync at 611. CRTC_DBL_SCAN_EN [0] adds the pitch
   every second line and leaves the vertical programming as it is (M6
   RRG p. 2-209): the core shows each row twice. Under CRTC_INTERLACE_EN
   [1] the registers hold whole-frame counts, as Linux programs them
   (radeon_legacy_mode_fixup sets the mode's timings without
   CRTC_INTERLACE_HALVE_V; radeon_set_crtc_timing writes crtc_vtotal - 1):
   each field has half. CRTC_DISP_REQ_EN_B [26] stops the graphics'
   memory requests (p. 2-212): the screen blanks. */
static void
crtc_gen_cntl_tests(void)
{
    open_decoded(NULL);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x00630083);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x025702be);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x00020262);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.vtotal == 703 && dev->svga.dispend == 600 && dev->svga.vsyncstart == 611);
    CHECK(!dev->svga.rowcount && !dev->svga.interlace && dev->svga.render != svga_render_blank);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000201);
    CHECK(dev->svga.vtotal == 703 && dev->svga.dispend == 600 && dev->svga.vsyncstart == 611);
    CHECK(dev->svga.rowcount == 1);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000202);
    CHECK(dev->svga.vtotal == 352 && dev->svga.dispend == 300 && dev->svga.vsyncstart == 306);
    CHECK(!dev->svga.rowcount && dev->svga.interlace);
    wr(RADEON_CRTC_GEN_CNTL, 0x07000200);
    CHECK(dev->svga.render == svga_render_blank);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.render != svga_render_blank);
    ati_radeon7000_pci_device.close(dev);
}

/* DISP_PWR_MAN [M6 RRG p. 2-147] resets with the D3 CRTC enables and the
   D3 and D1/D2 reset bits set. DISP_PWR_MAN_DPMS [9:8] blocks HSYNC (1),
   VSYNC (2) or both (3), as CRTC_EXT_CNTL's CRTC_HSYNC_DIS and
   CRTC_VSYNC_DIS do, which the guide recommends it over (p. 2-213); the
   DAC CRC's controls see the blocked sync alike. Catalyst 6.11's XP
   miniport reads it at start and clears the D3 CRTC enables for the
   monitor's power states (sub_4E5C2). */
static void
disp_pwr_man_tests(void)
{
    bitmap_t *bm;
    uint32_t  sync;
    uint32_t  hsync_dis;

    open_decoded(NULL);
    bm = target_alloc();
    CHECK(rd(RADEON_DISP_PWR_MAN) == 0x03ff0011);
    wr(RADEON_DISP_PWR_MAN, 0xffffffff);
    CHECK(rd(RADEON_DISP_PWR_MAN) == 0x07ff0311);
    wr(RADEON_DISP_PWR_MAN, 0x03ff0011);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(!dev->svga.dpms);
    for (uint32_t dpms = 1; dpms <= 3; dpms++) {
        wr(RADEON_DISP_PWR_MAN, 0x03ff0011 | dpms << 8);
        CHECK(dev->svga.dpms);
        video_force_resize_set_monitor(0, dev->svga.monitor_index);
        wr(RADEON_DISP_PWR_MAN, 0x03ff0011);
        CHECK(!dev->svga.dpms && video_force_resize_get_monitor(dev->svga.monitor_index));
    }

    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0xc0000);
    retrace();
    retrace();
    sync = rd(RADEON_DAC_CRC_SIG1 + 4);
    wr(RADEON_CRTC_EXT_CNTL, 0x100);
    retrace();
    hsync_dis = rd(RADEON_DAC_CRC_SIG1 + 4);
    wr(RADEON_CRTC_EXT_CNTL, 0);
    wr(RADEON_DISP_PWR_MAN, 0x03ff0111);
    retrace();
    CHECK(hsync_dis != sync && rd(RADEON_DAC_CRC_SIG1 + 4) == hsync_dis);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* The CRTC scans the whole frame each refresh [M6 RRG p. 2-209], but the
   core draws a line again only where the video memory under it changed:
   an offset taken, or a register write that changes what the display
   shows, redraws every line. Without it the guest's screenshots after a
   flip, a DAC_EXPAND_MODE or a DBL_SCAN_EN write kept the old frame. */
static void
redraw_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *row;

    open_decoded(NULL);
    bm                                      = target_alloc();
    dev->svga.monitor->mon_changeframecount = 2;
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_CRTC_PITCH, 0x50);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x100);
    wr8(RADEON_PALETTE_INDEX, 1);
    wr(RADEON_PALETTE_DATA, 0x00ff0000);
    wr(RADEON_PALETTE_DATA, 0x0000ff00);
    wr(RADEON_PALETTE_DATA, 0x000000ff);
    dev->svga.vram[0]                 = 1;
    dev->svga.vram[0x10000]           = 2;
    dev->svga.vram[0x10000 + 2 * 640] = 3;

    /* Line 0 drawn: palette entry 1. */
    row = draw_line(0);
    CHECK(row[0] == 0xffff0000);

    /* An offset taken: line 0 shows the other frame's row 0. */
    for (int f = 0; f < 3; f++)
        frame_end();
    wr(RADEON_CRTC_OFFSET, 0x10000);
    retrace();
    later_line(0, 0);
    CHECK(row[0] == 0xff00ff00);

    /* A pitch twice as wide: line 1 reads what was row 2. */
    row = draw_line(1);
    CHECK(row[0] == 0xff000000);
    for (int f = 0; f < 3; f++)
        frame_end();
    wr(RADEON_CRTC_PITCH, 0xa0);
    later_line(1, 0);
    CHECK(row[0] == 0xff0000ff);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* DAC_PDWN powers the DAC down in a VGA mode too: black, the border
   with it [M6 RRG p. 2-151]. Powered up again, the border is AR11's
   colour and the core's VGA renderer stays. */
static void
dac_pdwn_vga_tests(void)
{
    open_decoded(NULL);
    dev->svga.attrregs[0x11] = 5;
    dev->svga.pallook[5]     = 0x00123456;
    dev->svga.render         = NULL;
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x8000);
    CHECK(dev->svga.render == svga_render_blank && dev->svga.overscan_color == 0);
    dev->svga.render = NULL;
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) & ~0x8000);
    CHECK(dev->svga.render == NULL && dev->svga.overscan_color == 0x00123456);
    ati_radeon7000_pci_device.close(dev);
}

/* The PCI power state. Outside D0 the DAC powers down by itself [M6
   RRG p. 2-20], blanking the display and its border as DAC_PDWN does; in
   D3hot the chip answers configuration cycles only [PCI PM 1.1], so the
   BARs, the expansion ROM and the VGA ports and window close until D0.
   The harness counts the handlers each port has, other tests' among
   them, and its svga_init maps no VGA window: open it as the core's
   does. */
static void
power_state_tests(void)
{
    int io;
    int vga;

    open_decoded(NULL);
    cfg_wr32(0x30, 0x000c0001);
    io                       = harness_io_count(IO);
    vga                      = harness_io_count(0x3c0);
    dev->svga.mapping.enable = 1;
    dev->svga.attrregs[0x11] = 5;
    dev->svga.pallook[5]     = 0x00123456;
    dev->svga.render         = NULL;
    harness_pci_write(0, 0x54, 1, 1, dev);
    CHECK(dev->svga.render == svga_render_blank && dev->svga.overscan_color == 0);
    CHECK(dev->mmio_mapping.enable && dev->lfb_mapping.enable && (harness_io_count(IO) == io));
    CHECK(!(rd(RADEON_DAC_CNTL) & 0x8000));

    dev->svga.render                        = NULL;
    dev->svga.fullchange                    = 0;
    dev->svga.monitor->mon_changeframecount = 2;
    harness_pci_write(0, 0x54, 1, 0, dev);
    CHECK(dev->svga.render == NULL && dev->svga.overscan_color == 0x00123456 && dev->svga.fullchange);

    harness_pci_write(0, 0x54, 1, 3, dev);
    CHECK(cfg32(0x54) == 3 && dev->svga.render == svga_render_blank);
    CHECK(!dev->mmio_mapping.enable && !dev->lfb_mapping.enable && (harness_io_count(IO) == io - 1));
    CHECK(!dev->bios_rom.mapping.enable && !dev->svga.mapping.enable && (harness_io_count(0x3c0) == vga - 1));
    harness_pci_write(0, 0x54, 1, 0, dev);
    CHECK(dev->mmio_mapping.enable && dev->lfb_mapping.enable && (harness_io_count(IO) == io));
    CHECK(dev->bios_rom.mapping.enable && dev->svga.mapping.enable && (harness_io_count(0x3c0) == vga));
    ati_radeon7000_pci_device.close(dev);
}

/* PMI_STATUS (PCI 54h) keeps POWER_STATE [1:0] alone; PMI_PMC_REG 0602h
   lists D1 and D2, so both are taken (PCI PM 1.1 3.2.4). Its reserved
   bits, PME_EN [8], DATA_SELECT [12:9], DATA_SCALE [14:13], PME_STATUS
   [15] and PMI_DATA (57h) read 0; the MMIO mirror F54h reads it and
   is read only (M6 RRG pp. 2-28, 2-29). */
static void
pmcsr_tests(void)
{
    for (int r100 = 0; r100 < 2; r100++) {
        const device_t *card = r100 ? &ati_radeon7200_agp_device : &ati_radeon7000_pci_device;

        open_decoded_card(card, NULL);
        CHECK(cfg32(0x50) == 0x06020001 && cfg32(0x54) == 0);
        for (uint32_t state = 1; state <= 3; state++) {
            cfg_wr32(0x54, state);
            CHECK(cfg32(0x54) == state);
            cfg_wr32(0x54, 0);
        }
        cfg_wr32(0x54, 0xfffffffc);
        CHECK(cfg32(0x54) == 0);
        cfg_wr32(0x54, 1);
        wr(0x0f54, 2);
        CHECK(cfg32(0x54) == 1 && rd(0x0f54) == 1);
        card->close(dev);
    }
}

/* The VGA DAC ports and PALETTE_DATA reach one palette RAM of 8 bits a
   channel; with DAC_8BIT_EN clear a 6-bit write at 3C9h shifts left by
   2 and a read right by 2 [M6 RRG p. 2-152]. The harness stubs the
   core's ports, so this checks what the core's 3C9h path acts on: an
   8-bit RAMDAC, and its shift while DAC_8BIT_EN is clear, from reset. */
static void
vga_dac_tests(void)
{
    open_decoded(NULL);
    CHECK(dev->svga.ramdac_type == RAMDAC_8BIT && (dev->svga.adv_flags & FLAG_RAMDAC_SHIFT));
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x100);
    CHECK(dev->svga.ramdac_type == RAMDAC_8BIT && !(dev->svga.adv_flags & FLAG_RAMDAC_SHIFT));
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) & ~0x100);
    CHECK(dev->svga.adv_flags & FLAG_RAMDAC_SHIFT);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x100);
    ati_radeon7000_pci_device.reset(dev);
    CHECK(dev->svga.adv_flags & FLAG_RAMDAC_SHIFT);
    ati_radeon7000_pci_device.close(dev);
}

/* In extended modes the VGA DAC ports reach the palette only with
   DAC_CNTL.DAC_VGA_ADR_EN [M6 RRG p. 2-151]: without it 3C7h to 3C9h
   pass nothing to the core and read FFh; the pel mask at 3C6h is not
   the palette. VGA modes reach it whatever the bit says. */
static void
vga_dac_gate_tests(void)
{
    static const uint16_t dac[] = { 0x3c7, 0x3c8, 0x3c9 };
    uint64_t              calls;

    open_decoded(NULL);
    dev->svga.miscout = 0x67;
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    calls = harness_svga_port_calls;
    for (unsigned i = 0; i < 3; i++) {
        vga_out(dac[i], 7);
        CHECK(vga_in(dac[i]) == 0xff);
    }
    CHECK(harness_svga_port_calls == calls);
    vga_out(0x3c6, 0xff);
    CHECK(harness_svga_port_calls == calls + 1);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x2000);
    for (unsigned i = 0; i < 3; i++) {
        vga_out(dac[i], 7);
        (void) vga_in(dac[i]);
    }
    CHECK(harness_svga_port_calls == calls + 7);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) & ~0x2000);
    wr(RADEON_CRTC_GEN_CNTL, 0);
    for (unsigned i = 0; i < 3; i++) {
        vga_out(dac[i], 7);
        (void) vga_in(dac[i]);
    }
    CHECK(harness_svga_port_calls == calls + 13);
    ati_radeon7000_pci_device.close(dev);
}

/* The DAC's output: DAC_EXT_CNTL's DAC_FORCE_DATA_EN puts DAC_FORCE_DATA
   [17:8], 10 bits, on the channels DAC_FORCE_DATA_SEL picks and black on
   the others [M6 RRG p. 2-155]; DAC_MACRO_CNTL's DAC_PDWN_R, _G and _B
   [18:16] power a gun down [M6 RRG pp. 2-151, 2-159; Linux
   radeon_legacy_primary_dac_dpms]. Both the VGA renderers and the frame
   see it through the core's palette lookup, borders too; the palette
   keeps its entries. */
static void
dac_output_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_DAC_MACRO_CNTL) == 0x00000808);
    wr(RADEON_DAC_MACRO_CNTL, 0xffffffff);
    CHECK(rd(RADEON_DAC_MACRO_CNTL) == 0x00070f0f);
    wr(RADEON_DAC_MACRO_CNTL, 0x00000808);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x100);
    wr8(RADEON_PALETTE_INDEX, 5);
    wr(RADEON_PALETTE_DATA, 0x00102030);
    dev->svga.attrregs[0x11] = 5;

    wr(RADEON_DAC_EXT_CNTL, 0x20 | 0xc0 | 0x200u << 8);
    CHECK(dev->svga.pallook[5] == makecol32(0x80, 0x80, 0x80) && dev->svga.pallook[0] == dev->svga.pallook[5]);
    CHECK(dev->svga.overscan_color == makecol32(0x80, 0x80, 0x80));
    wr(RADEON_DAC_EXT_CNTL, 0x20 | 0x00 | 0x3ffu << 8);
    CHECK(dev->svga.pallook[5] == makecol32(0xff, 0, 0));
    wr(RADEON_DAC_EXT_CNTL, 0x20 | 0x40 | 0x3ffu << 8);
    CHECK(dev->svga.pallook[5] == makecol32(0, 0xff, 0));
    wr(RADEON_DAC_EXT_CNTL, 0x20 | 0x80 | 0x3ffu << 8);
    CHECK(dev->svga.pallook[5] == makecol32(0, 0, 0xff));
    wr8(RADEON_PALETTE_INDEX, 6);
    wr(RADEON_PALETTE_DATA, 0x00405060);
    CHECK(dev->svga.pallook[6] == makecol32(0, 0, 0xff));
    wr8(RADEON_PALETTE_INDEX + 2, 6);
    CHECK(rd(RADEON_PALETTE_DATA) == 0x00405060);
    wr(RADEON_DAC_EXT_CNTL, 0);
    CHECK(dev->svga.pallook[5] == makecol32(0x10, 0x20, 0x30) && dev->svga.pallook[6] == makecol32(0x40, 0x50, 0x60));
    CHECK(dev->svga.overscan_color == makecol32(0x10, 0x20, 0x30));

    /* A gun powered down. The harness's VGA port is a stub, so the entry
       a 3C9h write would set is set here. */
    wr(RADEON_DAC_MACRO_CNTL, 0x00010808);
    CHECK(dev->svga.pallook[5] == makecol32(0, 0x20, 0x30) && dev->svga.overscan_color == dev->svga.pallook[5]);
    dev->svga.vgapal[7].r = 0x70;
    dev->svga.vgapal[7].g = 0x71;
    dev->svga.vgapal[7].b = 0x72;
    vga_out(0x3c9, 0x70);
    CHECK(dev->svga.pallook[7] == makecol32(0, 0x71, 0x72));
    wr(RADEON_DAC_MACRO_CNTL, 0x00060808);
    CHECK(dev->svga.pallook[5] == makecol32(0x10, 0, 0));
    wr(RADEON_DAC_MACRO_CNTL, 0x00070808);
    CHECK(dev->svga.pallook[5] == makecol32(0, 0, 0));

    /* An extended mode's border. */
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    wr(RADEON_OVR_CLR, 0x00405060);
    wr(RADEON_DAC_MACRO_CNTL, 0x00020808);
    CHECK(dev->svga.overscan_color == makecol32(0x40, 0, 0x60));
    wr(RADEON_DAC_MACRO_CNTL, 0x00000808);
    CHECK(dev->svga.overscan_color == makecol32(0x40, 0x50, 0x60) && dev->svga.pallook[5] == makecol32(0x10, 0x20, 0x30));

    /* A reset clears both. */
    wr(RADEON_DAC_EXT_CNTL, 0x20 | 0xc0);
    ati_radeon7000_pci_device.reset(dev);
    CHECK(dev->svga.pallook[5] == makecol32(0x10, 0x20, 0x30));
    ati_radeon7000_pci_device.close(dev);
}

/* DAC_CNTL resets to FF00000Ah, DAC_RANGE_CNTL 2 with DAC_CMP_EN and
   DAC_MASK FFh, and keeps its RW fields (M6 RRG p. 2-151); [10] and [23],
   where the guide's fields and the model's mask disagree, are left out.
   DAC_RANGE_CNTL [1:0] and DAC_BLANKING [2] set the DAC's analogue
   levels: the colours are unchanged. Linux's mode set keeps both while
   it writes DAC_MASK, DAC_VGA_ADR_EN and DAC_8BIT_EN
   (radeon_legacy_primary_dac_mode_set). */
#define DAC_CNTL_FIELDS 0xff7ee30f
static void
dac_cntl_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_DAC_CNTL) == 0xff00000a);
    wr(RADEON_DAC_CNTL, 0xffffffff);
    CHECK((rd(RADEON_DAC_CNTL) & DAC_CNTL_FIELDS) == DAC_CNTL_FIELDS);
    wr(RADEON_DAC_CNTL, 0);
    CHECK((rd(RADEON_DAC_CNTL) & DAC_CNTL_FIELDS) == 0);

    wr(RADEON_DAC_CNTL, 0xff000100);
    wr8(RADEON_PALETTE_INDEX, 5);
    wr(RADEON_PALETTE_DATA, 0x00102030);
    for (uint32_t v = 0; v < 8; v++) {
        wr(RADEON_DAC_CNTL, (rd(RADEON_DAC_CNTL) & ~7u) | v);
        wr(RADEON_DAC_CNTL, (rd(RADEON_DAC_CNTL) & 7u) | 0xff002100);
        CHECK((rd(RADEON_DAC_CNTL) & DAC_CNTL_FIELDS) == (0xff002100 | v));
        CHECK(dev->svga.pallook[5] == makecol32(0x10, 0x20, 0x30));
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Linux loads all 256 palette entries at every depth (radeon_display.c
   legacy_crtc_load_lut, from radeon_crtc_dpms and the gamma set): the
   direct depths show through the palette, each channel indexing its own
   channel of the entries. An inverted ramp inverts a 32 bpp pixel, and
   a 16 bpp white that DAC_EXPAND_MODE widens to FFh (M6 RRG p. 2-151). */
static void
direct_palette_tests(void)
{
    bitmap_t *bm;

    open_decoded(NULL);
    bm = target_alloc();
    wr(RADEON_MC_FB_LOCATION, 0xe3ffe000);
    wr(RADEON_DISPLAY_BASE_ADDR, 0xe0000000);
    wr(RADEON_DAC_CNTL, 0xff604102);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_PITCH, 0x50);
    wr(RADEON_CRTC_OFFSET_CNTL, 0);
    wr(RADEON_CRTC_OFFSET, 0);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000600);
    retrace();
    wr8(RADEON_PALETTE_INDEX, 0);
    for (uint32_t i = 0; i < 256; i++)
        wr(RADEON_PALETTE_DATA, (255 - i) * 0x010101u);
    dev->svga.vram[0] = 0x30;
    dev->svga.vram[1] = 0x20;
    dev->svga.vram[2] = 0x10;
    CHECK(draw_line(0)[0] == 0xffefdfcf);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000400);
    retrace();
    dev->svga.vram[0] = 0xff;
    dev->svga.vram[1] = 0xff;
    CHECK(draw_line(0)[0] == 0xff000000);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* The DAC's CRC [M6 RRG pp. 2-152, 2-155]: DAC_CRC_EN starts it at the
   first pixel of the line where VSYNC goes active, for one frame, or for
   each with DAC_CRC_CONT_EN. DAC_CRC_SIG1 holds blue [9:0] and green
   [25:16], DAC_CRC_SIG2 red [9:0] and the controls [21:16]; each starts
   at all ones and takes, a pixel clock, CRC(9:1) = CRC(8:0) ^ d(9:1) and
   CRC(0) = CRC(9) ^ CRC(2) ^ d(0). One-shot results hold until DAC_CRC_EN
   is cleared. */
static uint32_t
crc10(uint32_t s, uint32_t d, unsigned n)
{
    while (n--)
        s = (((s << 1) ^ d) & 0x3fe) | (((s >> 9) ^ (s >> 2) ^ d) & 1);
    return s;
}

static void
dac_crc_tests(void)
{
    const unsigned clocks = 800 * 525;
    const unsigned before = 800 * (525 - 489); /* the lines from VSYNC on */
    const uint32_t black  = crc10(0x3ff, 0, clocks);
    const uint32_t red    = crc10(crc10(crc10(0x3ff, 0, before), 0xff << 2, 1), 0, clocks - before - 1);
    bitmap_t      *bm;
    uint32_t       ctl;
    uint32_t       blue;

    open_decoded(NULL);
    bm = target_alloc();
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1) == 0 && rd(RADEON_DAC_CRC_SIG1 + 4) == 0);
    wr(RADEON_DAC_CRC_SIG1, 0xffffffff);
    CHECK(rd(RADEON_DAC_CRC_SIG1) == 0);

    /* A black frame, then one red pixel. */
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x80000);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1) == 0);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1) == (black << 16 | black) && (rd(RADEON_DAC_CRC_SIG1 + 4) & 0x3ff) == black);
    ctl = rd(RADEON_DAC_CRC_SIG1 + 4) >> 16;
    CHECK(ctl != 0 && ctl <= 0x3f);
    bm->line[dev->svga.y_add][dev->svga.x_add] = 0x00ff0000;
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1 + 4) == (ctl << 16 | black));
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) & ~0x80000);
    CHECK(rd(RADEON_DAC_CRC_SIG1) == 0 && rd(RADEON_DAC_CRC_SIG1 + 4) == 0);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0xc0000);
    retrace();
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1) == (black << 16 | black) && rd(RADEON_DAC_CRC_SIG1 + 4) == (ctl << 16 | red));

    /* Continuous: each frame. DISPLAY_DIS blanks the data and the
       controls' blank signals; a wider HSYNC changes the controls only. */
    bm->line[dev->svga.y_add][dev->svga.x_add] = 0;
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1 + 4) == (ctl << 16 | black));
    bm->line[dev->svga.y_add][dev->svga.x_add] = 0x00ff0000;
    wr(RADEON_CRTC_EXT_CNTL, 0x400);
    retrace();
    CHECK((rd(RADEON_DAC_CRC_SIG1 + 4) & 0x3ff) == black && (rd(RADEON_DAC_CRC_SIG1 + 4) >> 16) != ctl);
    wr(RADEON_CRTC_EXT_CNTL, 0);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008d0290);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1 + 4) != (ctl << 16 | red) && (rd(RADEON_DAC_CRC_SIG1 + 4) & 0x3ff) == red);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008301e9);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1 + 4) != (ctl << 16 | red) && (rd(RADEON_DAC_CRC_SIG1 + 4) & 0x3ff) == red);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_OFFSET_CNTL, rd(RADEON_CRTC_OFFSET_CNTL) | 0x80000); /* STEREOSYNC high */
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1 + 4) != (ctl << 16 | red) && (rd(RADEON_DAC_CRC_SIG1 + 4) & 0x3ff) == red);
    wr(RADEON_CRTC_OFFSET_CNTL, rd(RADEON_CRTC_OFFSET_CNTL) & ~0x80000);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1 + 4) == (ctl << 16 | red));

    /* A blue border a character wide each side: after the active area,
       and before the next line's. */
    wr(RADEON_OVR_CLR, 0x000000ff);
    wr(RADEON_OVR_WID_LEFT_RIGHT, 0x00010001);
    retrace();
    blue = 0x3ff;
    for (unsigned n = 0; n < 525; n++)
        for (unsigned x = 0; x < 800; x++)
            blue = crc10(blue, (((489 + n) % 525 < 480) && ((x >= 640 && x < 648) || (x >= 792))) ? 0xff << 2 : 0, 1);
    CHECK(rd(RADEON_DAC_CRC_SIG1) == (black << 16 | blue));
    wr(RADEON_CRTC_EXT_CNTL, 0x400);
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1) == (black << 16 | black));

    /* A reset stops it. */
    ati_radeon7000_pci_device.reset(dev);
    CHECK(rd(RADEON_DAC_CRC_SIG1) == 0 && rd(RADEON_DAC_CRC_SIG1 + 4) == 0);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    retrace();
    retrace();
    CHECK(rd(RADEON_DAC_CRC_SIG1) == 0 && rd(RADEON_DAC_CRC_SIG1 + 4) == 0);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* ICON_OFFSET's BLANK_SCREEN1 blanks the screen but for the hardware
   icon [M6 RRG p. 2-260]; bits 4:0 of the offset are hardwired to 0. */
static void
blank_screen_tests(void)
{
    open_decoded(NULL);
    wr(RADEON_ICON_OFFSET, 0xffffffff);
    CHECK(rd(RADEON_ICON_OFFSET) == 0x9fffffe0);
    wr(RADEON_ICON_OFFSET, 0);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
    CHECK(dev->svga.render != svga_render_blank);
    wr(RADEON_ICON_OFFSET, 0x08000000);
    CHECK(dev->svga.render == svga_render_blank);
    wr(RADEON_ICON_OFFSET, 0);
    CHECK(dev->svga.render != svga_render_blank);
    ati_radeon7000_pci_device.close(dev);
}

/* PALETTE_DATA with DAC_8BIT_EN clear. The R100 takes 6 bits a channel,
   shifted into the 8-bit RAM, in every mode [M6 RRG p. 2-152]: the 7200's
   BIOS writes its 6-bit tables and VBE 4F09h data as they are (Radeon
   7200 113-70702-100 @c000:6402, c000:4723). The RV100 does so only
   while the VGA drives the display: the 7000's BIOS shifts them left by
   2 itself in extended modes and writes them as they are in VGA ones
   (Radeon 7000 PCI 113-85534-101 @c000:7043, c000:52d5). Reads follow
   the writes' width; the 7000 BIOS's DAC state save and restore read and
   write PALETTE_DATA as it is (@c000:70a1, c000:70cc). */
static void
palette_6bit_tests(void)
{
    static const device_t *const cards[] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    for (unsigned c = 0; c < 2; c++) {
        const int rv100 = (c == 0);

        open_decoded_card(cards[c], NULL);
        CHECK(!(rd(RADEON_DAC_CNTL) & 0x100));
        /* One entry whose channels are Quake's grey entries 1, 4 and 5,
           as each BIOS's VBE 4F09h writes them in 640x480x8. */
        wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
        wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
        wr(RADEON_CRTC_GEN_CNTL, 0x03000200);
        wr8(RADEON_PALETTE_INDEX, 1);
        wr(RADEON_PALETTE_DATA, rv100 ? 0x000c3c48 : 0x00030f12);
        CHECK(dev->svga.vgapal[1].r == 0x0c && dev->svga.vgapal[1].g == 0x3c && dev->svga.vgapal[1].b == 0x48);
        CHECK(dev->svga.pallook[1] == makecol32(0x0c, 0x3c, 0x48));
        wr8(RADEON_PALETTE_INDEX + 2, 1);
        CHECK(rd(RADEON_PALETTE_DATA) == (rv100 ? 0x000c3c48u : 0x00030f12u));

        /* A VGA mode: 6 bits on both. */
        wr(RADEON_CRTC_GEN_CNTL, 0);
        wr8(RADEON_PALETTE_INDEX, 2);
        wr(RADEON_PALETTE_DATA, 0x00030f12);
        CHECK(dev->svga.pallook[2] == makecol32(0x0c, 0x3c, 0x48));
        wr8(RADEON_PALETTE_INDEX + 2, 2);
        CHECK(rd(RADEON_PALETTE_DATA) == 0x00030f12);

        /* DAC_8BIT_EN: 8 bits on both, in either mode. */
        wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x100);
        wr8(RADEON_PALETTE_INDEX, 3);
        wr(RADEON_PALETTE_DATA, 0x00030f12);
        CHECK(dev->svga.pallook[3] == makecol32(0x03, 0x0f, 0x12));
        cards[c]->close(dev);
    }
}

/* PALETTE_INDEX: one internal index, which W_INDEX and R_INDEX both
   read; a byte write of either sets it, a write of both sets the write
   index's, and each PALETTE_DATA or PALETTE_30_DATA access moves it on
   [M6 RRG p. 2-303]. */
static void
palette_index_tests(void)
{
    open_decoded(NULL);
    wr(RADEON_DAC_CNTL, rd(RADEON_DAC_CNTL) | 0x100);
    wr8(RADEON_PALETTE_INDEX, 10);
    CHECK(rd(RADEON_PALETTE_INDEX) == 0x000a000a);
    wr(RADEON_PALETTE_DATA, 0x00112233);
    wr(RADEON_PALETTE_DATA, 0x00445566);
    CHECK(rd(RADEON_PALETTE_INDEX) == 0x000c000c);
    wr8(RADEON_PALETTE_INDEX + 2, 10);
    CHECK(rd(RADEON_PALETTE_DATA) == 0x00112233 && rd(RADEON_PALETTE_INDEX) == 0x000b000b);
    wr(RADEON_PALETTE_INDEX, 0x000c000a);
    CHECK(rd(RADEON_PALETTE_DATA) == 0x00112233);
    wr8(RADEON_PALETTE_INDEX + 2, 11);
    wr(RADEON_PALETTE_DATA, 0x00abcdef);
    wr8(RADEON_PALETTE_INDEX + 2, 11);
    CHECK(rd(RADEON_PALETTE_DATA) == 0x00abcdef);
    wr8(RADEON_PALETTE_INDEX, 20);
    wr(RADEON_PALETTE_30_DATA, 0x3ff00000);
    CHECK(rd(RADEON_PALETTE_INDEX) == 0x00150015);
    wr8(RADEON_PALETTE_INDEX + 2, 20);
    CHECK(rd(RADEON_PALETTE_30_DATA) == 0x3ff00000 && rd(RADEON_PALETTE_INDEX) == 0x00150015);
    ati_radeon7000_pci_device.close(dev);
}

/* The display FIFO's GRPH_BUFFER_CNTL: the guide's field defaults at
   reset, no video BIOS write having been traced; START_REQ's and
   STOP_REQ's bits 1:0 are hardwired to 0 [M6 RRG p. 2-163]. */
static void
display_fifo_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_GRPH_BUFFER_CNTL) == 0x20205c5c);
    wr(RADEON_GRPH_BUFFER_CNTL, 0xffffffff);
    CHECK(rd(RADEON_GRPH_BUFFER_CNTL) == 0xf07f7c7c);
    ati_radeon7000_pci_device.close(dev);
}

/* Load detection as Linux senses the monitor on the primary DAC
   (radeon_legacy_primary_dac_detect): DAC_EXT_CNTL forces 1ACh on the
   channels DAC_FORCE_DATA_SEL picks, 0 R, 1 G, 2 B, 3 all three, and with
   DAC_CMP_EN each forced channel's comparator sees the monitor's load;
   DAC_CMP_OUTPUT is their AND [M6 RRG pp. 2-151, 2-155]. The monitor
   detection circuit reports it too. */
static void
load_detect_tests(void)
{
    open_decoded(NULL);
    CHECK(!(rd(RADEON_DAC_CNTL) & 0xf0));
    wr(RADEON_DAC_CNTL, 0xff60410a);
    wr(RADEON_DAC_EXT_CNTL, 0x0001ace0);
    CHECK((rd(RADEON_DAC_CNTL) & 0xf0) == 0xf0);
    wr(RADEON_DAC_EXT_CNTL, 0x0001ac20);
    CHECK((rd(RADEON_DAC_CNTL) & 0xf0) == 0x10);
    wr(RADEON_DAC_EXT_CNTL, 0x0001ac60);
    CHECK((rd(RADEON_DAC_CNTL) & 0xf0) == 0x20);
    wr(RADEON_DAC_EXT_CNTL, 0x0001aca0);
    CHECK((rd(RADEON_DAC_CNTL) & 0xf0) == 0x40);
    /* Without DAC_CMP_EN the comparators read 0. */
    wr(RADEON_DAC_CNTL, 0xff604102);
    CHECK(!(rd(RADEON_DAC_CNTL) & 0xf0));
    /* CRT_DETECTION_ON [17]: CRT_SENSE [16] reads the monitor connected;
       off, it reads 0 [M6 RRG p. 2-152]. */
    wr(RADEON_DAC_EXT_CNTL, 0);
    CHECK(!(rd(RADEON_DAC_CNTL) & 0x00010000));
    wr(RADEON_DAC_CNTL, 0xff624102);
    CHECK((rd(RADEON_DAC_CNTL) & 0x00030000) == 0x00030000);
    wr(RADEON_DAC_CNTL, 0xff614102);
    CHECK(!(rd(RADEON_DAC_CNTL) & 0x00010000));
    ati_radeon7000_pci_device.close(dev);
}

/* The OV0 overlay as the Radeon 7200's Windows 98 driver (Catalyst 7189)
   shows a 320x240 YUY2 surface at (0, 0) for DirectDraw: lock, the
   scaler's registers, a buffer flip, unlock (traced). */
static const uint32_t ov0_show[][2] = {
    { 0x04f4, 0x00000010 },
    { 0x0410, 0x00000001 },
    { 0x0420, 0x41000b40 },
    { 0x0470, 0x00000200 },
    { 0x0474, 0x000aaaaa },
    { 0x04f8, 0x00000000 },
    { 0x0400, 0x00000000 },
    { 0x0404, 0x00ef013f },
    { 0x0480, 0x08001000 },
    { 0x0484, 0x00000000 },
    { 0x0488, 0x30000000 },
    { 0x048c, 0x200c0000 },
    { 0x0424, 0x00100000 },
    { 0x0428, 0x00300002 },
    { 0x042c, 0x00300002 },
    { 0x0494, 0x0000013f },
    { 0x0498, 0x0000009f },
    { 0x049c, 0x0000009f },
    { 0x0460, 0x00000280 },
    { 0x0440, 0x00070000 },
    { 0x0444, 0x00070000 },
    { 0x0448, 0x00070000 },
    { 0x0430, 0x00ef0fff },
    { 0x0434, 0x007707ff },
    { 0x04a0, 0x00000000 },
    { 0x04b0, 0x00002000 },
    { 0x04b4, 0x0d071d0f },
    { 0x04b8, 0x0c0c1a0e },
    { 0x04bc, 0x0c10170d },
    { 0x04c0, 0x0d13130d },
    { 0x0470, 0x00000240 },
    { 0x0410, 0x00000000 },
};
/* Its OV0_LIN_TRANS_A to _F, OV0_BASE_ADDR and DISP_MERGE_CNTL. */
static const uint32_t ov0_lin_trans_7189[6] = { 0x12700000, 0x1946191a, 0x1270f9ca, 0xf31e0431, 0x12701ff2, 0x0000176f };
/* Its OV0_GAMMA_0_F to _3C0_3FF with OV0_GAMMA_SEL 2, gamma 1.1: the DDX's
   gamma_curve_r100 for 1.1 (traced). */
static const uint32_t ov0_gamma_7189[6] = { 0x01800000, 0x013c0030, 0x013c0057, 0x012300a5, 0x00ea0116, 0x00ea0116 };

#define OV0_REG_LOAD_CNTL 0x0410
#define OV0_SCALE_CNTL    0x0420
#define OV0_BASE_ADDR     0x043c
#define OV0_LIN_TRANS_A   0x0d20
#define OV0_GAMMA_0_F     0x0d40
#define DISP_MERGE_CNTL   0x0d60

/* Line y with the overlay handed over, as svga_poll draws it: queued
   (main sets GFX3D_SCANOUT=defer, so a queued line waits for the finish). */
static const uint32_t *
overlay_queue(int y)
{
    svga_t         *svga = &dev->svga;
    const uint32_t *line;

    svga->overlay_latch = svga->overlay;
    svga->overlay_on    = 1;
    line                = draw_line(y);
    svga->overlay_draw(svga, y + svga->y_add);
    svga->overlay_on = 0;
    return line;
}

/* Line y with the overlay over it, finished as the vertical blank finishes
   it before the frame is shown. */
static const uint32_t *
overlay_line(int y)
{
    const uint32_t *line = overlay_queue(y);

    radeon_ov0_finish(dev);
    return line;
}

/* A 640x480 display of pix_width's depth at video memory 0, palette
   entry 5 blue, and the 7189 driver's overlay of a 320x240 YUY2 surface at
   70000h: white on its left half, red on its right. */
static void
overlay_open(const device_t *card, uint32_t pix_width)
{
    open_decoded_card(card, NULL);
    wr(RADEON_MC_FB_LOCATION, 0xe3ffe000);
    wr(RADEON_DISPLAY_BASE_ADDR, 0xe0000000);
    wr(RADEON_DAC_CNTL, 0xff604102);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_PITCH, 0x50);
    wr(RADEON_CRTC_OFFSET_CNTL, 0);
    wr(RADEON_CRTC_OFFSET, 0);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000000 | (pix_width << 8));
    retrace();
    wr(RADEON_PALETTE_INDEX, 5);
    wr(RADEON_PALETTE_DATA, 0x000000ff);
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x += 2) {
            uint8_t *p = &dev->svga.vram[0x70000 + y * 640 + x * 2];

            p[0] = p[2] = (x < 160) ? 235 : 81;
            p[1]        = (x < 160) ? 128 : 90;
            p[3]        = (x < 160) ? 128 : 240;
        }
    for (int i = 0; i < 6; i++)
        wr(OV0_LIN_TRANS_A + 4 * i, ov0_lin_trans_7189[i]);
    wr(DISP_MERGE_CNTL, 0xff000000);
    wr(OV0_BASE_ADDR, 0xe0000000);
    for (unsigned i = 0; i < sizeof(ov0_show) / sizeof(ov0_show[0]); i++)
        wr(ov0_show[i][0], ov0_show[i][1]);
}

/* The gamma unit on a grey ramp through a unit transform (Y to each
   channel), blocks of 16 pixels of Y 2, 8, 16, 128 and 240: 10-bit inputs
   8, 20h and 40h in the segments from 0, 20h and 40h, 200h on the
   hard-coded curve 1023 (x / 1023) ^ (1 / 1.1), and 3C0h in
   OV0_GAMMA_3C0_3FF, whose offset is at 380h. Linear (OV0_GAMMA_SEL 0, the
   reset segments) leaves them; the driver's gamma 1.1 lifts them. */
static void
overlay_gamma_tests(void)
{
    static const uint8_t grey[5][2] = {
        { 2,   3   },
        { 8,   11  },
        { 16,  21  },
        { 128, 136 },
        { 240, 241 }
    };
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    for (int c = 0; c < 3; c++) {
        wr(OV0_LIN_TRANS_A + 8 * c, 0x10000000);
        wr(OV0_LIN_TRANS_A + 8 * c + 4, 0);
    }
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 80; x += 2) {
            uint8_t *p = &dev->svga.vram[0x70000 + y * 640 + x * 2];

            p[0] = p[2] = grey[x / 16][0];
            p[1] = p[3] = 128;
        }
    for (int gamma = 0; gamma < 2; gamma++) {
        wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0xe0u) | (gamma ? 0x40 : 0));
        if (gamma)
            for (int s = 0; s < 6; s++)
                wr(OV0_GAMMA_0_F + 4 * s, ov0_gamma_7189[s]);
        line = overlay_line(10);
        for (int i = 0; i < 5; i++)
            CHECK((line[16 * i + 8] & 0xffffff) == grey[i][gamma] * 0x010101u);
    }
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

static void
overlay_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    /* The scaler's reset values (M6 RRG). */
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    CHECK(rd(0x0408) == 8 && rd(0x0420) == 0x807f0000 && rd(0x0430) == 0x00000fff && rd(0x0488) == 0x20000000);
    CHECK(rd(OV0_LIN_TRANS_A) == 0x12a00000 && rd(OV0_LIN_TRANS_A + 4) == 0x1990190e && rd(DISP_MERGE_CNTL) == 0xffff0000);
    CHECK(dev->svga.overlay_draw != NULL);
    ati_radeon7200_agp_device.close(dev);
    if (failures)
        return;

    /* The driver's sequence: the lock reads back taken, the flip is taken
       at the vertical blank, the window is the one written, inclusive. */
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    wr(OV0_REG_LOAD_CNTL, 1);
    CHECK((rd(OV0_REG_LOAD_CNTL) & 0xf) == 9);
    wr(OV0_REG_LOAD_CNTL, 0);
    ati_radeon7200_agp_device.close(dev);
    overlay_open(&ati_radeon7200_agp_device, 2);
    CHECK(!(rd(OV0_REG_LOAD_CNTL) & 0x10));
    CHECK(dev->svga.overlay.ena && dev->svga.overlay.x == 0 && dev->svga.overlay.y == 0 && dev->svga.overlay.cur_ysize == 240);
    dev->svga.vblank_start(&dev->svga);
    CHECK(rd(OV0_REG_LOAD_CNTL) & 0x10);

    /* Through the driver's linear transform (an S3.11 R100's): its white
       is 252, its red 251. */
    bm   = target_alloc();
    line = overlay_line(10);
    CHECK(line[50] == 0xfffcfcfc && line[250] == 0xfffb0000 && line[330] == 0xff000000);

    /* The window starts DISP_PIPE_DELAY - 8 pixels to the right of
       OV0_X_START: the DDX writes 0 there and adds 8. */
    wr(0x0408, 0);
    wr(0x0400, 108);
    CHECK(dev->svga.overlay.x == 100);
    wr(0x0408, 8);
    wr(0x0400, 0);

    /* The graphics key in range, as the driver keys a destination colour
       at 8 bpp: index 0 in every channel, any alpha. The overlay shows over
       index 0, graphics over index 5. */
    wr(0x04ec, 0x00000000);
    wr(0x04f0, 0xff000000);
    wr(0x04f4, 0x00000020);
    dev->svga.vram[10 * 640 + 250] = 5;
    line                           = overlay_line(10);
    CHECK(line[50] == 0xfffcfcfc && line[250] == 0xff0000ff);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);

    /* At 16 bpp the keyer compares the DAC's 8-bit channels: white 565
       is F8FCF8h zero extended, FFFFFFh with DAC_EXPAND_MODE. */
    overlay_open(&ati_radeon7200_agp_device, 4);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    wr(RADEON_DAC_CNTL, 0xff600102);
    wr(0x04ec, 0x00f8fcf8);
    wr(0x04f0, 0xfff8fcf8);
    wr(0x04f4, 0x00000020);
    dev->svga.vram[10 * 1280 + 200] = dev->svga.vram[10 * 1280 + 201] = 0xff;
    line                                                              = overlay_line(10);
    CHECK(line[50] == 0xff000000 && line[100] == 0xfffcfcfc);
    /* Graphics shows through the palette, a linear ramp here. */
    wr(RADEON_DAC_CNTL, 0xff604102);
    wr(RADEON_PALETTE_INDEX, 0);
    for (uint32_t i = 0; i < 256; i++)
        wr(RADEON_PALETTE_DATA, i * 0x010101);
    line = overlay_line(10);
    CHECK(line[100] == 0xffffffff);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);

    /* The RV100's coefficients are S3.8: it drops the R100's three low
       bits. Y + U * 7/2048 + 0.5 is 101 on the R100 and 100 on the RV100
       for Y 100, U 255, with linear gamma. */
    for (int rv100 = 0; rv100 < 2; rv100++) {
        const device_t *card = rv100 ? &ati_radeon7000_pci_device : &ati_radeon7200_agp_device;

        overlay_open(card, 2);
        bm = target_alloc();
        dev->svga.vblank_start(&dev->svga);
        wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) & ~0xe0u);
        wr(OV0_LIN_TRANS_A, 0x1000000e);
        wr(OV0_LIN_TRANS_A + 4, 0x00000004);
        for (int y = 0; y < 240; y++)
            for (int x = 0; x < 4; x++)
                dev->svga.vram[0x70000 + y * 640 + x] = (x & 1) ? 255 : 100;
        line = overlay_line(10);
        CHECK(((line[0] >> 16) & 0xff) == (rv100 ? 100u : 101u));
        target_free(bm);
        card->close(dev);
    }

    overlay_gamma_tests();
}

/* OV0_FLIP_READBACK reads 0 after reset: no flip has occurred yet (M6
   RRG p. 2-228). */
static void
overlay_flip_readback_tests(void)
{
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    CHECK(rd(OV0_REG_LOAD_CNTL) == 0);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_SUBMIT_HISTORY reads the last three fields submitted: NEXT at
   [2:0], CURR at [10:8] and PREV at [18:16], each with its odd flag four
   bits up (M6 RRG p. 2-240). It is read only. Buffers 1, 2 (odd) and 3,
   each with OV0_SOFT_EOF_TOGGLE changed, taken at the write while
   OV0_DOUBLE_BUFFER_REGS is clear. */
static void
overlay_submit_history_tests(void)
{
    static const uint32_t flips[3] = { 0x241, 0x212, 0x243 };

    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    for (int i = 0; i < 3; i++)
        wr(0x0470, flips[i]);
    CHECK(rd(0x0478) == 0x00011203);
    wr(0x0478, 0);
    CHECK(rd(0x0478) == 0x00011203);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_Y_X_START and OV0_Y_X_END keep X [12:0] and Y [28:16],
   OV0_PIPELINE_CNTL OV0_DISP_PIPE_DELAY [3:0] (M6 RRG p. 2-227). */
static void
overlay_window_fields_tests(void)
{
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    for (uint32_t off = 0x0400; off <= 0x0408; off += 4)
        wr(off, 0xffffffff);
    CHECK(rd(0x0400) == 0x1fff1fff && rd(0x0404) == 0x1fff1fff && rd(0x0408) == 0xf);
    ati_radeon7200_agp_device.close(dev);
}

/* OV1_Y_X_START and OV1_Y_X_END keep X [12:0] and Y [28:16],
   OV1_PIPELINE_CNTL OV1_DISP_PIPE_DELAY [3:0], reset 8 (M6 RRG p. 2-252). */
static void
ov1_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(0x0600) == 0 && rd(0x0604) == 0 && rd(0x0608) == 8);
    for (uint32_t off = 0x0600; off <= 0x0608; off += 4)
        wr(off, 0xffffffff);
    CHECK(rd(0x0600) == 0x1fff1fff && rd(0x0604) == 0x1fff1fff && rd(0x0608) == 0xf);
    ati_radeon7000_pci_device.close(dev);
}

/* OV0_BASE_ADDR is 4 MB aligned (M6 RRG p. 2-234): [21:0] read 0 and
   move no buffer. The source's rows from 14 down are black; F00h added,
   six rows of 640 bytes, line 10 would show row 16. */
static void
overlay_base_addr_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    for (int y = 14; y < 240; y++)
        for (int x = 0; x < 640; x += 2) {
            dev->svga.vram[0x70000 + y * 640 + x]     = 16;
            dev->svga.vram[0x70000 + y * 640 + x + 1] = 128;
        }
    wr(OV0_BASE_ADDR, 0xe0000f00);
    line = overlay_line(10);
    CHECK(line[50] == 0xfffcfcfc);
    wr(OV0_BASE_ADDR, 0xffffffff);
    CHECK(rd(OV0_BASE_ADDR) == 0xffc00000);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_FOUR_TAP_COEF_0 to _4 keep their taps: [3:0], [14:8], [22:16] and
   [27:24] (M6 RRG pp. 2-244, 2-245). */
static void
overlay_coef_fields_tests(void)
{
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    for (uint32_t off = 0x04b0; off <= 0x04c0; off += 4) {
        wr(off, 0xffffffff);
        CHECK(rd(off) == 0x0f7f7f0f);
    }
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_SCALE_CNTL's OV0_BANDWIDTH (26) is read-only status, 0 NORMAL
   (M6 RRG p. 2-231): a write of 1 reads 0. */
static void
overlay_bandwidth_tests(void)
{
    open_decoded_card(&ati_radeon7200_agp_device, NULL);
    wr(OV0_SCALE_CNTL, 0x847f0000);
    CHECK(rd(OV0_SCALE_CNTL) == 0x807f0000);
    ati_radeon7200_agp_device.close(dev);
}

/* The 7189 driver's overlay of overlay_open on a ramp: Y of pixel x is x,
   Cb of pair p is p, Cr 128, through a transform that gives G = Y and
   B = Cb with linear gamma, both horizontal starts at 3.0 (phase 0 on
   COEF_0, which passes one tap). */
static void
overlay_ramp_open(void)
{
    overlay_open(&ati_radeon7200_agp_device, 2);
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x += 2) {
            uint8_t *p = &dev->svga.vram[0x70000 + y * 640 + x * 2];

            p[0] = (uint8_t) x;
            p[1] = (uint8_t) (x / 2);
            p[2] = (uint8_t) (x + 1);
            p[3] = 128;
        }
    for (int i = 0; i < 6; i++)
        wr(OV0_LIN_TRANS_A + 4 * i, 0);
    wr(OV0_LIN_TRANS_A + 8, 0x10000000);  /* C: Y to G */
    wr(OV0_LIN_TRANS_A + 16, 0x00001000); /* E: Cb to B */
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) & ~0xe0u);
    wr(0x0488, 0x30000000);
    wr(0x048c, 0x30000000);
}

/* A packed YUV source's chroma steps on the P23 fields the guide gives
   for U and V: P23_H_STEP_BY, P23_H_INC, P23_H_ACCUM_INIT and the end at
   P2_X_END (M6 RRG pp. 2-240 to 2-242). Luma by 2 and chroma by 1 take
   luma 2i and chroma pair i; P23_H_INC 2.0 from 4.0 takes pair 2i + 1,
   held at P2_X_END. */
static void
overlay_packed_chroma_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_ramp_open();
    bm = target_alloc();
    wr(0x0484, 0x0102);
    wr(0x0480, 0x10001000);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[11] & 0xffff) == 0x160b);
    wr(0x0484, 0x0101);
    wr(0x0480, 0x20001000);
    wr(0x048c, 0x40000000);
    wr(0x0498, 99);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[10] & 0xffff) == 0x0a15 && (line[60] & 0xff) == 99);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_P1_PREDWNSC_RATIO and OV0_P23_PREDWNSC_RATIO halve the source ahead
   of the step (M6 RRG p. 2-240), the H_INC counting in what is left: at
   1.0 output i takes luma 2i and chroma pair 2i. */
static void
overlay_predownscale_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_ramp_open();
    bm = target_alloc();
    wr(0x0484, 0x1111);
    wr(0x0480, 0x10001000);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[10] & 0xffff) == 0x1414);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* The luma, G on the ramp's transform, of output pixel x on line y. */
static int
overlay_g(int y, int x)
{
    return (int) ((overlay_line(y)[x] >> 8) & 0xff);
}

/* OV0_HORZ_PICK_NEAREST and OV0_VERT_PICK_NEAREST, OV0_SCALE_CNTL [2] and
   [3], fix the horizontal and the vertical filter phase at 0 (M6 RRG
   p. 2-229: "1=FIX H_ALPHA = 0"). No driver sets them: the DDX leaves
   them clear and the 7189 driver writes OV0_SCALE_CNTL 41000B40h. A
   checkerboard of luma 16 and 235 scaled up 2:1 both ways from 3.0: the
   odd outputs fall halfway, phase 4, where COEF_4 blends two pixels or
   lines; with a bit set they take the phase-0 tap, the pixel or line the
   output before them took. */
static void
overlay_pick_nearest_tests(void)
{
    bitmap_t *bm;

    overlay_ramp_open();
    bm = target_alloc();
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x++)
            dev->svga.vram[0x70000 + y * 640 + x * 2] = ((x ^ y) & 1) ? 235 : 16;
    wr(0x0480, 0x04000800);
    wr(0x0424, 0x00080000);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_g(10, 20) == 235);
    CHECK(overlay_g(10, 21) > 16 && overlay_g(10, 21) < 235);
    CHECK(overlay_g(11, 20) > 16 && overlay_g(11, 20) < 235);
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) | 0x4);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_g(10, 21) == 235);
    CHECK(overlay_g(11, 20) > 16 && overlay_g(11, 20) < 235);
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) | 0x8);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_g(11, 20) == 235 && overlay_g(11, 21) == 235);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* Cb, B on the ramp's transform, of output pixel x on line y. */
static int
overlay_b(int y, int x)
{
    return (int) (overlay_line(y)[x] & 0xff);
}

/* OV0_P1_BLANK_LINES_AT_TOP (M6 RRG p. 2-233): BLNK_LN_AT_TOP_M1 + 1
   blank source lines, a signed field (-1 for none), ACTIVE_LINES_M1 + 1
   lines of the surface, then blank lines to the window's end, scaled
   with them. Blank is YCbCr black, Y 10h and Cb Cr 80h (inferred: the
   guide says "black"), G and B on the ramp's transform. P23 holds a
   planar source's chroma: a packed source's lies in its P1 lines and
   keeps its colour under the DDX's P23 7FFh (radeon_video.c
   RADEONDisplayVideo). Luma 235 on every line, 100 on line 2. */
static void
overlay_blank_lines_tests(void)
{
    bitmap_t *bm;
    int       cb;

    overlay_ramp_open();
    bm = target_alloc();
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x++)
            dev->svga.vram[0x70000 + y * 640 + x * 2] = (y == 2) ? 100 : 235;
    wr(0x0434, 0x000007ff);
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) | 0x8);
    dev->svga.vblank_start(&dev->svga);
    cb = overlay_b(10, 100);
    CHECK(overlay_b(200, 100) == cb && cb != 0x80);

    /* Two blank lines, two of the surface, then blank. */
    wr(0x0430, 0x00010001);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_g(0, 100) == 0x10 && overlay_b(0, 100) == 0x80 && overlay_g(1, 100) == 0x10);
    CHECK(overlay_g(2, 100) == 235 && overlay_g(3, 100) == 235 && overlay_b(3, 100) == cb);
    CHECK(overlay_g(4, 100) == 0x10 && overlay_b(4, 100) == 0x80 && overlay_g(200, 100) == 0x10);

    /* Below -1 the surface starts that many lines in: line 2 at the top. */
    wr(0x0430, 0x00ef0ffd);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_g(0, 100) == 100 && overlay_g(1, 100) == 235);

    /* Filtered, scaled up 2:1: the lines across an edge blend. */
    wr(0x0430, 0x00010001);
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) & ~0x8u);
    wr(0x0424, 0x00080000);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_g(4, 100) == 235 && overlay_g(6, 100) == 235 && overlay_g(8, 100) == 0x10);
    CHECK(overlay_g(3, 100) > 0x10 && overlay_g(3, 100) < 235 && overlay_g(7, 100) > 0x10 && overlay_g(7, 100) < 235);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_TEST's OV0_SWAP_UV swaps Cb and Cr ahead of the transform (M6 RRG
   p. 2-248): on the ramp, B = Cb of pair 10 reads Cr, 128. */
static void
overlay_swap_uv_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_ramp_open();
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[20] & 0xff) == 10);
    wr(0x04f8, 0x20);
    line = overlay_line(10);
    CHECK((line[20] & 0xff) == 128);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_SCALE_CNTL's OV0_SIGNED_UV (4) reads Cb and Cr as two's complement,
   "the signed UV source format needed by Apple" (M6 RRG p. 2-229), as
   'yuv2' stores them: each byte with its top bit flipped, ahead of the
   filters. On the ramp, B = Cb of pair 10, 0Ah, reads 8Ah; luma stays. */
static void
overlay_signed_uv_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_ramp_open();
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) | 0x10);
    line = overlay_line(10);
    CHECK((line[20] & 0xffff) == 0x148a);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* The DVD subpicture registers (M6 RRG pp. 2-265 to 2-273). */
#define SUBPIC_CNTL              0x0540
#define SUBPIC_DEFCOLCON         0x0544
#define SUBPIC_Y_X_START         0x054c
#define SUBPIC_Y_X_END           0x0550
#define SUBPIC_V_INC             0x0554
#define SUBPIC_H_INC             0x0558
#define SUBPIC_BUF0_OFFSET       0x055c
#define SUBPIC_BUF1_OFFSET       0x0560
#define SUBPIC_PITCH             0x056c
#define SUBPIC_BTN_HLI_COLCON    0x0570
#define SUBPIC_BTN_HLI_Y_X_START 0x0574
#define SUBPIC_BTN_HLI_Y_X_END   0x0578
#define SUBPIC_PALETTE_INDEX     0x057c
#define SUBPIC_PALETTE_DATA      0x0580
#define SUBPIC_ON                0x00000001
#define BTN_HLI_ON               0x00000002
#define SP_BUF_SELECT            0x00000200

/* The subpicture registers read 0 from reset and keep only their fields
   (M6 RRG pp. 2-265 to 2-273); SUBPIC_PALETTE_DATA reads the entry
   SUBPIC_PALETTE_INDEX picks, [23:0]. */
static void
overlay_subpic_regs_tests(void)
{
    static const uint32_t fields[][2] = {
        { SUBPIC_CNTL,              0x00000733 },
        { SUBPIC_DEFCOLCON,         0xffffffff },
        { SUBPIC_Y_X_START,         0x03ff03ff },
        { SUBPIC_Y_X_END,           0x03ff03ff },
        { SUBPIC_V_INC,             0x000ffff0 },
        { SUBPIC_H_INC,             0x000ffff0 },
        { SUBPIC_BUF0_OFFSET,       0xffffffc0 },
        { SUBPIC_BUF1_OFFSET,       0xffffffc0 },
        { 0x0564,                   0xffffffc0 }, /* SUBPIC_LC0_OFFSET */
        { 0x0568,                   0xffffffc0 }, /* SUBPIC_LC1_OFFSET */
        { SUBPIC_PITCH,             0x0fc00fc0 },
        { SUBPIC_BTN_HLI_COLCON,    0xffffffff },
        { SUBPIC_BTN_HLI_Y_X_START, 0x03ff03ff },
        { SUBPIC_BTN_HLI_Y_X_END,   0x03ff03ff },
        { SUBPIC_PALETTE_INDEX,     0x0000000f },
        { 0x0584,                   0x07fffff0 }, /* SUBPIC_H_ACCUM_INIT */
        { 0x0588,                   0x07fffff0 }, /* SUBPIC_V_ACCUM_INIT */
    };

    for (int rv100 = 0; rv100 < 2; rv100++) {
        const device_t *card = rv100 ? &ati_radeon7000_pci_device : &ati_radeon7200_agp_device;

        open_decoded_card(card, NULL);
        for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
            CHECK(rd(fields[i][0]) == 0);
            wr(fields[i][0], 0xffffffff);
            CHECK(rd(fields[i][0]) == fields[i][1]);
        }
        wr(SUBPIC_PALETTE_INDEX, 3);
        wr(SUBPIC_PALETTE_DATA, 0xffd08040);
        wr(SUBPIC_PALETTE_INDEX, 4);
        wr(SUBPIC_PALETTE_DATA, 0x00123456);
        wr(SUBPIC_PALETTE_INDEX, 3);
        CHECK(rd(SUBPIC_PALETTE_DATA) == 0x00d08040);
        wr(SUBPIC_PALETTE_INDEX, 4);
        CHECK(rd(SUBPIC_PALETTE_DATA) == 0x00123456);
        card->close(dev);
    }
}

/* overlay_open's overlay through a transform that puts Cr, Y and Cb
   straight on R, G and B, with linear gamma: its white shows 80EB80h.
   Over it a subpicture of 64x240 at (0, 0), 1:1, 64 bytes a line: BUF0
   holds class 2 (EMPH_PIX1) everywhere, BUF1 class 0. Class 2 is entry 5
   (Y 60h, Cb 30h, Cr D0h: D06030h) at contrast 15, and entry 6 (A02070h)
   under the button highlight, columns 0 to 31. */
static void
overlay_subpic_open(void)
{
    static const uint32_t probe[6] = { 0, 0x10000000, 0x10000000, 0, 0x00001000, 0 };

    overlay_open(&ati_radeon7200_agp_device, 2);
    for (int i = 0; i < 6; i++)
        wr(OV0_LIN_TRANS_A + 4 * i, probe[i]);
    wr(OV0_SCALE_CNTL, rd(OV0_SCALE_CNTL) & ~0xe0u);
    memset(&dev->svga.vram[0xa0000], 0xaa, 64 * 240);
    memset(&dev->svga.vram[0xa4000], 0x00, 64 * 240);
    wr(SUBPIC_Y_X_START, 0);
    wr(SUBPIC_Y_X_END, (239u << 16) | 63u);
    wr(SUBPIC_V_INC, 0x10000);
    wr(SUBPIC_H_INC, 0x10000);
    wr(SUBPIC_BUF0_OFFSET, 0xa0000);
    wr(SUBPIC_BUF1_OFFSET, 0xa4000);
    wr(SUBPIC_PITCH, 64);
    wr(SUBPIC_DEFCOLCON, (5u << 24) | (15u << 8));
    wr(SUBPIC_BTN_HLI_COLCON, (6u << 24) | (15u << 8));
    wr(SUBPIC_BTN_HLI_Y_X_START, 0);
    wr(SUBPIC_BTN_HLI_Y_X_END, (239u << 16) | 31u);
    wr(SUBPIC_PALETTE_INDEX, 5);
    wr(SUBPIC_PALETTE_DATA, 0x0060d030);
    wr(SUBPIC_PALETTE_INDEX, 6);
    wr(SUBPIC_PALETTE_DATA, 0x0020a070);
}

/* The subpicture over the overlay (M6 RRG pp. 2-265 to 2-273): its
   registers take effect at a vertical blank with OV0_LOCK clear (p.
   2-228); SUBPIC_ON shows it, BTN_HLI_ON the highlight, SP_BUF_SELECT
   picks BUF1. OV0_TEST's OV0_SUBPIC_ONLY shows pure subpicture data
   (p. 2-248): every class at full contrast, the video left out (Y 0, Cb
   and Cr 80h: 800080h through the transform). */
static void
overlay_subpic_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_subpic_open();
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0x80eb80);

    wr(SUBPIC_CNTL, SUBPIC_ON);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0x80eb80);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[10] & 0xffffff) == 0xd06030 && (line[50] & 0xffffff) == 0xd06030
          && (line[100] & 0xffffff) == 0x80eb80);

    wr(SUBPIC_CNTL, SUBPIC_ON | BTN_HLI_ON);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[10] & 0xffffff) == 0xa02070 && (line[50] & 0xffffff) == 0xd06030);

    wr(SUBPIC_CNTL, SUBPIC_ON | SP_BUF_SELECT);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0x80eb80);

    /* Under OV0_LOCK the vertical blank leaves them. */
    wr(SUBPIC_CNTL, SUBPIC_ON);
    dev->svga.vblank_start(&dev->svga);
    wr(OV0_REG_LOAD_CNTL, 1);
    wr(SUBPIC_CNTL, 0);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0xd06030);
    wr(OV0_REG_LOAD_CNTL, 0);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0x80eb80);

    /* Class 2 at contrast 0 leaves the video; OV0_SUBPIC_ONLY shows it
       whole and nothing of the video. */
    wr(SUBPIC_DEFCOLCON, 5u << 24);
    wr(SUBPIC_CNTL, SUBPIC_ON);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0x80eb80);
    wr(0x04f8, 0x08);
    line = overlay_line(10);
    CHECK((line[50] & 0xffffff) == 0xd06030 && (line[100] & 0xffffff) == 0x800080);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* The R100 has no overlay tiling (M6 RRG pp. 2-234 to 2-237): bit 1 and
   [31:28] of OV0_VID_BUFn_BASE_ADRS are reserved for tiling info,
   OV0_PITCH_SKIP_LINES applies to tiled surfaces only and
   OV0_PITCH_IN_TILES_LSBS is unused. All set, the source stays put:
   pixel 250 keeps the red half, whose chroma a two-byte shift would
   swap, and line 10 its row, not a black one from 14 down. */
static void
overlay_untiled_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    for (int y = 14; y < 240; y++)
        for (int x = 0; x < 640; x += 2) {
            dev->svga.vram[0x70000 + y * 640 + x]     = 16;
            dev->svga.vram[0x70000 + y * 640 + x + 1] = 128;
        }
    wr(0x0440, 0xf0070002);
    wr(0x0460, 0xfc000280);
    wr(0x0464, 0xfc000280);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK(line[50] == 0xfffcfcfc && line[250] == 0xfffb0000);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_SURFACE_FORMAT 3 aRGB1555, 4 RGB565 and 6 aRGB8888 (M6 RRG
   p. 2-230), through OV0_LIN_TRANS_BYPASS as the DDX sets it for RGB
   images (radeon_video.c RADEONDisplayVideo), with linear gamma; 15 and
   16 bpp step by 1, as the guide asks (p. 2-240). The 5- and 6-bit
   channels are below 4 and 16, where repeating the top bits and zero
   fill widen alike: the guide does not say which the chip does. */
static void
overlay_rgb_format_tests(void)
{
    static const struct {
        uint32_t fmt;
        uint32_t step;
        uint32_t bytes;
        uint32_t pixel;
        uint32_t rgb;
    } fmts[3] = {
        { 3, 0x0101, 2, 0x8c22,     0x180810 },
        { 4, 0x0101, 2, 0x19e2,     0x183c10 },
        { 6, 0,      4, 0x00123456, 0x123456 },
    };
    bitmap_t       *bm;
    const uint32_t *line;

    for (int f = 0; f < 3; f++) {
        overlay_ramp_open();
        bm = target_alloc();
        for (uint32_t a = 0x70000; a < 0x70000 + 256 * 640; a += fmts[f].bytes)
            for (uint32_t b = 0; b < fmts[f].bytes; b++)
                dev->svga.vram[a + b] = (uint8_t) (fmts[f].pixel >> (8 * b));
        wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0xf00u) | (fmts[f].fmt << 8) | 0x10000000);
        wr(0x0484, fmts[f].step);
        dev->svga.vblank_start(&dev->svga);
        line = overlay_line(10);
        CHECK((line[50] & 0xffffff) == fmts[f].rgb);
        target_free(bm);
        ati_radeon7200_agp_device.close(dev);
    }
}

/* Pixel 20 of line 10 on the ramp's transform (G = Y, B = Cb, R 0) under
   OV0_SCALE_CNTL's colour bits and OV0_TEST. */
static uint32_t
overlay_colour(uint32_t scale, uint32_t test)
{
    wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0x10000000u) | scale);
    wr(0x04f8, test);
    return overlay_line(10)[20] & 0xffffff;
}

/* Every source goes through the transform, or with OV0_LIN_TRANS_BYPASS
   (28) past it (M6 RRG p. 2-231), an RGB source's red, green and blue in
   the lanes of Cr, Y and Cb, as the video key names them (pp. 2-246,
   2-247): bypassed, each lane shows on its own channel. OV0_SWAP_UV swaps
   Cb and Cr, "and also the R and B components in RGB modes" (p. 2-248).
   Pixel 20 of the ramp is Y 14h, Cb 0Ah, Cr 80h; aRGB8888 12 34 56h. The
   gamma unit follows the transform, so an RGB source meets it after the
   filters (the guide's order: filter, key, transform, gamma): halfway
   between rows of black and white, scaled up 2:1, at 128 it shows 136
   under the 7189 driver's gamma 1.1, not the mean of 0 and 255. */
static void
overlay_bypass_tests(void)
{
    static const uint32_t want[2][4] = {
        { 0x00140a, 0x80140a, 0x001480, 0x0a1480 }, /* YUY2 */
        { 0x003456, 0x123456, 0x003412, 0x563412 }, /* aRGB8888 */
    };
    bitmap_t *bm;
    uint32_t *p;

    for (int rgb = 0; rgb < 2; rgb++) {
        overlay_ramp_open();
        bm = target_alloc();
        if (rgb) {
            for (uint32_t a = 0x70000; a < 0x70000 + 256 * 640; a += 4)
                *(uint32_t *) &dev->svga.vram[a] = 0x00123456;
            wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0xf00u) | 0x600);
            wr(0x0484, 0);
        }
        dev->svga.vblank_start(&dev->svga);
        for (int c = 0; c < 4; c++)
            CHECK(overlay_colour((c & 1) ? 0x10000000 : 0, (c & 2) ? 0x20 : 0) == want[rgb][c]);
        target_free(bm);
        ati_radeon7200_agp_device.close(dev);
    }

    overlay_ramp_open();
    bm = target_alloc();
    for (uint32_t y = 0; y < 240; y++)
        for (p = (uint32_t *) &dev->svga.vram[0x70000 + y * 640]; p < (uint32_t *) &dev->svga.vram[0x70000 + y * 640 + 640]; p++)
            *p = (y & 1) ? 0x00ffffff : 0;
    wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0xfe0u) | 0x10000640);
    for (int s = 0; s < 6; s++)
        wr(OV0_GAMMA_0_F + 4 * s, ov0_gamma_7189[s]);
    wr(0x0484, 0);
    wr(0x0424, 0x00080000);
    dev->svga.vblank_start(&dev->svga);
    CHECK((overlay_line(11)[20] & 0xffffff) == 0x888888);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* One field submitted on the software port: OV0_AUTO_FLIP_CNTRL with
   flip's buffer and flags and OV0_SOFT_EOF_TOGGLE changed, taken at the
   vertical blank. Returns OV0_DEINT_PAT_PNTR. */
static uint32_t
overlay_field(uint32_t *toggle, uint32_t flip)
{
    *toggle ^= 0x40;
    wr(0x0470, 0x200 | *toggle | flip);
    dev->svga.vblank_start(&dev->svga);
    return (rd(0x0474) >> 24) & 15;
}

/* The scaler's fields (M6 RRG pp. 2-237 to 2-239). OV0_SOFT_BUF_NUM
   takes effect only with an OV0_SOFT_EOF_TOGGLE change. Directive 2 bobs
   the newest field, 3 the one before. OV0_DEINT_PAT_PNTR steps per field
   and wraps after OV0_DEINT_PAT_LEN_M1; on the software port every
   field is a repeat unless OV0_IGNORE_REPEAT_FIELD, and the field after
   a repeat uses entry 0. Buffer 0 is white on its left half, buffer 1
   red. The DDX's METHOD_SINGLE pattern, EEEEEh with LEN_M1 9
   (radeon_video.c RADEONSetPortAttribute), bobs the newest field on even
   entries and the one before on odd ones: fields 1, 0, 1, 0 from entry
   0 all show buffer 1. */
static void
overlay_deinterlace_tests(void)
{
    static const uint32_t ptr[4] = { 0, 1, 2, 0 };
    bitmap_t             *bm;
    uint32_t              toggle = 0x40;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 640; x++)
            dev->svga.vram[0xb0000 + y * 640 + x] = dev->svga.vram[0x70000 + y * 640 + (x + 320) % 640];
    wr(0x0444, 0x000b0000);
    wr(0x0470, 0x241);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_line(10)[50] == 0xfffcfcfc);
    overlay_field(&toggle, 1);
    CHECK(overlay_line(10)[50] == 0xfffb0000);
    wr(0x0474, 0x000fffff);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_line(10)[50] == 0xfffcfcfc);

    wr(0x0474, 0x200aaaaa);
    dev->svga.vblank_start(&dev->svga);
    for (int k = 0; k < 4; k++)
        CHECK(overlay_field(&toggle, 0x20) == ptr[k]);
    overlay_field(&toggle, 0);
    CHECK(overlay_field(&toggle, 0x20) == 0);

    wr(0x0474, 0x900eeeee);
    dev->svga.vblank_start(&dev->svga);
    overlay_field(&toggle, 0);
    for (uint32_t k = 0; k < 4; k++) {
        overlay_field(&toggle, 0x20 | (~k & 1));
        CHECK(overlay_line(10)[50] == 0xfffb0000);
    }
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* VCLK_ECP_CNTL's ECP_DIV 1 runs the scaler at half the pixel clock, so
   each output covers two pixels (M6 RRG p. 2-63); the DDX doubles H_INC
   for it (radeon_video.c RADEONDisplayVideo). On the ramp at 1.0 output i
   is luma i: pixel 21 shows 21, then 10 with the divider. */
static void
overlay_ecp_div_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_ramp_open();
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK(((line[21] >> 8) & 0xff) == 21);
    pll_wr(RADEON_PLL_VCLK_ECP_CNTL, pll_rd(RADEON_PLL_VCLK_ECP_CNTL) | 0x100);
    line = overlay_line(10);
    CHECK(((line[20] >> 8) & 0xff) == 10 && ((line[21] >> 8) & 0xff) == 10 && ((line[22] >> 8) & 0xff) == 11);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* The vertical accumulator steps once per line the CRTC scans: the DDX
   doubles V_INC for an interlaced mode and halves it for a double-scanned
   one (radeon_video.c RADEONDisplayVideo), so at 1.0 each field's line
   k shows row k, and under CRTC_DBL_SCAN_EN line k does. Luma is the row
   here, shown as G. */
static void
overlay_vscan_tests(void)
{
    static const uint32_t gen[3]     = { 0, 2, 1 };
    static const uint8_t  rows[3][2] = {
        { 10, 11 },
        { 5,  5  },
        { 10, 11 }
    };
    bitmap_t *bm;

    overlay_ramp_open();
    bm = target_alloc();
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 640; x += 2)
            dev->svga.vram[0x70000 + y * 640 + x] = (uint8_t) y;
    dev->svga.vblank_start(&dev->svga);
    for (int m = 0; m < 3; m++) {
        wr(RADEON_CRTC_GEN_CNTL, 0x03000200 | gen[m]);
        CHECK(dev->svga.interlace == (m == 1));
        for (int i = 0; i < 2; i++)
            CHECK(((overlay_line(10 + i)[50] >> 8) & 0xff) == rows[m][i]);
    }
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* At 8 bpp the graphics key compares the pixel's index: the DDX's
   RADEONSetColorKey puts the index in each channel of both limits, the
   high one with alpha FFh (radeon_video.c). Keyed on index 5, blue in
   the palette, the overlay shows over index 5 and graphics, index 0,
   elsewhere. */
static void
overlay_index_key_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    wr(0x04ec, 0x00050505);
    wr(0x04f0, 0xff050505);
    wr(0x04f4, 0x00000020);
    dev->svga.vram[10 * 640 + 250] = 5;
    line                           = overlay_line(10);
    CHECK(line[50] == 0xff000000 && line[250] == 0xfffb0000);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* OV0_KEY_CNTL's OV0_CMP_MIX shows the overlay where the OR (0) or the
   AND (1) of the graphics and video key functions is true (M6 RRG
   p. 2-248); the DDX's key mode is graphics EQ, video FALSE, OR
   (radeon_video.c RADEONSetOverlayAlpha). Keyed on index 0: pixel 50 is
   index 0, white overlay or black graphics; pixel 250 index 5, red
   overlay or blue graphics. */
static void
overlay_key_mix_tests(void)
{
    static const uint32_t mix[4][3] = {
        { 0x020, 0xfffcfcfc, 0xff0000ff }, /* EQ or FALSE */
        { 0x120, 0xff000000, 0xff0000ff }, /* EQ and FALSE */
        { 0x121, 0xfffcfcfc, 0xff0000ff }, /* EQ and TRUE */
        { 0x031, 0xfffcfcfc, 0xfffb0000 }, /* NE or TRUE */
    };
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    wr(0x04ec, 0x00000000);
    wr(0x04f0, 0xff000000);
    dev->svga.vram[10 * 640 + 250] = 5;
    for (int m = 0; m < 4; m++) {
        wr(0x04f4, mix[m][0]);
        line = overlay_line(10);
        CHECK(line[50] == mix[m][1] && line[250] == mix[m][2]);
    }
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* Whether the overlay shows at pixel x of line 10, over black graphics,
   under OV0_KEY_CNTL key and OV0_VID_KEY_CLR_LOW and _HIGH. */
static int
overlay_video_keyed(uint32_t key, uint32_t low, uint32_t high, int x)
{
    wr(0x04e4, low);
    wr(0x04e8, high);
    wr(0x04f4, key);
    return overlay_line(10)[x] != 0xff000000;
}

/* The video key: OV0_VID_KEY_CLR_LOW and _HIGH, 10-bit limits on the
   lanes Cr or red [29:20], Y or green [19:10] and Cb or blue [9:0] ahead
   of the transform and gamma (M6 RRG pp. 2-246, 2-247); VIDEO_KEY_FN 2 in
   range, 3 not (p. 2-248). A lane holds the 8-bit value times four, as
   the DDX's transform offsets take Y 16 at 64 and chroma 128 at 512
   (radeon_video.c RADEONSetTransform): Y 401 to 803 holds luma 101 to
   200. On the ramp pixel x has Y x, Cb x / 2 and Cr 80h, which the
   transform drops from red: the key still sees Cr 512. An aRGB8888 source
   keys its red in the Cr lane. Graphics key false, OR. */
static void
overlay_video_key_tests(void)
{
    static const struct {
        uint32_t fn;
        uint32_t low;
        uint32_t high;
        int      x;
        int      shows;
    } keys[] = {
        { 2, 0x00064400, 0x3ffc8fff, 100, 0 },
        { 2, 0x00064400, 0x3ffc8fff, 101, 1 },
        { 2, 0x00064400, 0x3ffc8fff, 200, 1 },
        { 2, 0x00064400, 0x3ffc8fff, 201, 0 },
        { 3, 0x00064400, 0x3ffc8fff, 100, 1 },
        { 3, 0x00064400, 0x3ffc8fff, 101, 0 },
        { 2, 0x20000000, 0x200fffff, 50,  1 }, /* Cr 512 */
        { 2, 0x20400000, 0x204fffff, 50,  0 }, /* Cr 516 */
        { 2, 0x3ff00000, 0x3fffffff, 50,  0 }, /* 3FFh: past 255 x 4 */
    };
    bitmap_t *bm;

    overlay_ramp_open();
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++)
        CHECK(overlay_video_keyed(keys[k].fn, keys[k].low, keys[k].high, keys[k].x) == keys[k].shows);
    for (uint32_t a = 0x70000; a < 0x70000 + 256 * 640; a += 4)
        *(uint32_t *) &dev->svga.vram[a] = 0x00123456;
    wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0xf00u) | 0x10000600);
    wr(0x0484, 0);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_video_keyed(2, 0x04800000, 0x048fffff, 50) && !overlay_video_keyed(2, 0x15800000, 0x158fffff, 50));
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* Pixel (x, y) of a 640-pixel 16 bpp frame at video memory 0. */
static void
frame16(int x, int y, uint16_t v)
{
    dev->svga.vram[y * 1280 + x * 2]     = (uint8_t) v;
    dev->svga.vram[y * 1280 + x * 2 + 1] = (uint8_t) (v >> 8);
}

/* A linear palette ramp, entry 5 blue. */
static void
palette_ramp(void)
{
    wr(RADEON_PALETTE_INDEX, 0);
    for (uint32_t i = 0; i < 256; i++)
        wr(RADEON_PALETTE_DATA, (i == 5) ? 0x0000ff : i * 0x010101);
}

/* CRTC_PIX_WIDTH 7, aRGB 4444, and 8, aIndex 88 (M6 RRG p. 2-209): the
   4-bit colour channels widen as DAC_EXPAND_MODE says, zero filled or
   repeated, then go through the palette; aIndex 88's low byte is an
   index; the alpha is not shown. The overlay's keyer compares the
   widened channels and the 4-bit alpha repeated whatever DAC_EXPAND_MODE
   says; aIndex 88's index stands in every colour channel. Pixel 400 of
   line 10 lies outside the overlay's window, 250 under its red half. */
static void
alpha_depth_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7000_pci_device, 7);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    palette_ramp();
    frame16(400, 10, 0x8a5f);
    frame16(250, 10, 0x8a5f);
    wr(RADEON_DAC_CNTL, 0xff600102);
    CHECK(draw_line(10)[400] == 0xffa050f0);
    wr(RADEON_DAC_CNTL, 0xff604102);
    CHECK(draw_line(10)[400] == 0xffaa55ff);
    wr(RADEON_DAC_CNTL, 0xff600102);
    wr(0x04ec, 0x88a050f0);
    wr(0x04f0, 0x88a050f0);
    wr(0x04f4, 0x00000020);
    line = overlay_line(10);
    CHECK(line[250] == 0xfffb0000 && line[50] == 0xff000000);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);

    overlay_open(&ati_radeon7000_pci_device, 8);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    palette_ramp();
    frame16(400, 10, 0x7f05);
    frame16(250, 10, 0x7f05);
    frame16(260, 10, 0x7e05);
    CHECK(draw_line(10)[400] == 0xff0000ff);
    wr(0x04ec, 0x7f050505);
    wr(0x04f0, 0x7f050505);
    wr(0x04f4, 0x00000020);
    line = overlay_line(10);
    CHECK(line[250] == 0xfffb0000 && line[260] == 0xff0000ff && line[50] == 0xff000000);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* Colour c over d at alpha a, straight or premultiplied, each channel
   rounding down (Porter and Duff's "over"). */
static uint32_t
merged(uint32_t c, uint32_t a, uint32_t d, int premultiplied)
{
    uint32_t v = 0;

    for (int s = 0; s < 24; s += 8) {
        const uint32_t cc = (c >> s) & 0xff;
        const uint32_t dc = (d >> s) & 0xff;

        v |= (premultiplied ? MIN(cc + dc * (255 - a) / 255, 255) : (cc * a + dc * (255 - a)) / 255) << s;
    }
    return v;
}

/* DISP_MERGE_CNTL's alpha modes (M6 RRG pp. 2-143, 2-144) at 32 bpp
   aRGB8888: global, the overlay at OV0_ALPHA over the graphics inside
   its window, the graphics at GRPH_ALPHA over black outside it and on
   lines without it; per pixel, the graphics at its alpha (1 less it with
   ALPHA_INV) over the overlay, premultiplied with ALPHA_PREMULT, and
   unweighed outside the window. Neither mode keys: the DDX sets both key
   functions false for its global mode (radeon_video.c
   RADEONSetOverlayAlpha). Pixel 50 of line 10 is under the overlay's
   white, 400 outside its window; a write redraws every line. */
static void
merge_alpha_tests(void)
{
    static const struct {
        uint32_t merge;
        uint32_t a;
        int      premultiplied;
    } pixel[3] = {
        { 0xffff0001, 0x80, 0 },
        { 0xffff0005, 0x7f, 0 },
        { 0xffff0009, 0x80, 1 },
    };
    const uint32_t  g = 0x80406080;
    const uint32_t  o = 0xfcfcfc;
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7200_agp_device, 6);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    wr(RADEON_PALETTE_INDEX, 0);
    for (uint32_t i = 0; i < 256; i++)
        wr(RADEON_PALETTE_DATA, i * 0x010101);
    for (int i = 0; i < 4; i++) {
        dev->svga.vram[10 * 2560 + 50 * 4 + i]  = (uint8_t) (g >> (8 * i));
        dev->svga.vram[10 * 2560 + 400 * 4 + i] = (uint8_t) (g >> (8 * i));
        dev->svga.vram[300 * 2560 + 50 * 4 + i] = (uint8_t) (g >> (8 * i));
    }
    wr(0x04f4, 0x00000100);
    dev->svga.monitor->mon_changeframecount = 2;
    frame_end();
    wr(DISP_MERGE_CNTL, 0x80400002);
    CHECK(dev->svga.fullchange);
    line = overlay_line(10);
    CHECK(line[50] == (0xff000000 | merged(o, 0x80, g, 0)) && line[400] == (0xff000000 | merged(g, 0x40, 0, 0)));
    CHECK(draw_line(300)[50] == (0xff000000 | merged(g, 0x40, 0, 0)));
    for (int m = 0; m < 3; m++) {
        wr(DISP_MERGE_CNTL, pixel[m].merge);
        line = overlay_line(10);
        CHECK((line[50] & 0xffffff) == merged(g, pixel[m].a, o, pixel[m].premultiplied));
        CHECK(line[400] == (0xff000000 | g));
    }
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* The memory controller as the video BIOS's memory init waits for it,
   powered up and idle, and CONFIG_MEMSIZE as POST leaves it: 0 until the
   BIOS writes the size's high word. */
static void
memory_tests(void)
{
    open_decoded(NULL);
    CHECK((rd(RADEON_MC_STATUS) & 3) == 3 && rd(RADEON_MC_STATUS) == 7);
    wr(RADEON_MC_STATUS, 0);
    CHECK(rd(RADEON_MC_STATUS) == 7);

    CHECK(rd(RADEON_CONFIG_MEMSIZE) == 0);
    dev->mmio_mapping.write_w(REGS + RADEON_CONFIG_MEMSIZE + 2, 0x0200, dev);
    CHECK(rd(RADEON_CONFIG_MEMSIZE) == 0x02000000);
    wr(RADEON_CONFIG_MEMSIZE, 0xffffffff);
    CHECK(rd(RADEON_CONFIG_MEMSIZE) == RADEON_CONFIG_MEMSIZE_RW);
    ati_radeon7000_pci_device.close(dev);
}

/* The memory timing, pad and debug registers reset to 0 as the M6 RRG
   gives them (EXT_MEM_CNTL, MEM_INIT_LATENCY_TIMER, MEM_SDRAM_MODE_REG,
   MEM_IO_CNTL_A0, MC_DEBUG, MEM_IO_OE_CNTL, pp. 2-67 to 2-73) and NB_TOM
   as the dumps read it, and keep what the video BIOSes' tables write:
   the 7000's, and the 7200's with its channel B pads as channel A's
   (the 7000 writes no channel B, which reads 0). */
static void
mc_storage_tests(void)
{
    static const uint32_t zero[] = { 0x0144, 0x0154, 0x0158, 0x015c, 0x0178, 0x0188, 0x018c };
    static const struct {
        uint32_t reg, v7000, v7200;
    } post[] = {
        { 0x0144, 0x1205356b, 0x1605356a }, /* EXT_MEM_CNTL */
        { 0x0154, 0x77777777, 0x44334244 }, /* MEM_INIT_LATENCY_TIMER */
        { 0x0158, 0x50320032, 0x403a0000 }, /* MEM_SDRAM_MODE_REG */
        { 0x0178, 0xff1f7fff, 0xff1f2ddd }, /* MEM_IO_CNTL_A0 */
        { 0x017c, 0xfecfbfff, 0xfecf0fff }, /* MEM_IO_CNTL_A1 */
        { 0x0180, 0,          0xff1f2ddd }, /* MEM_IO_CNTL_B0, the R100's */
        { 0x0184, 0,          0xfecf0fff }, /* MEM_IO_CNTL_B1 */
        { 0x018c, 0x00010066, 0x00006666 }, /* MEM_IO_OE_CNTL */
    };

    for (int r100 = 0; r100 < 2; r100++) {
        const device_t *card = r100 ? &ati_radeon7200_agp_device : &ati_radeon7000_pci_device;

        open_decoded_card(card, NULL);
        for (unsigned i = 0; i < sizeof(zero) / sizeof(zero[0]); i++)
            CHECK(rd(zero[i]) == 0);
        for (unsigned i = 0; i < sizeof(post) / sizeof(post[0]); i++)
            if (r100 || post[i].v7000)
                wr(post[i].reg, r100 ? post[i].v7200 : post[i].v7000);
        for (unsigned i = 0; i < sizeof(post) / sizeof(post[0]); i++)
            CHECK(rd(post[i].reg) == (r100 ? post[i].v7200 : post[i].v7000));
        card->close(dev);
    }
}

/* The interrupt block as Linux's r100_irq_set and r100_irq_ack drive it:
   GUI_IDLE latched at reset, enables onto INTA bit for bit, a write of 1
   acknowledging an event, and SW_INT_SET raising the software event. */
static void
irq_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_GEN_INT_STATUS) == RADEON_INT_GUI_IDLE);
    CHECK(rd(RADEON_GEN_INT_CNTL) == 0 && !harness_irq_level);

    /* Enabling a latched event asserts INTA; acknowledging it releases it. */
    wr(RADEON_GEN_INT_CNTL, RADEON_INT_GUI_IDLE);
    CHECK(harness_irq_level);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_GUI_IDLE);
    CHECK(rd(RADEON_GEN_INT_STATUS) == 0 && !harness_irq_level);

    /* A block's event latches whether enabled or not, and INTA follows the
       enables. */
    radeon_irq_raise(dev, RADEON_INT_VBLANK | RADEON_INT_VSYNC);
    CHECK(rd(RADEON_GEN_INT_STATUS) == (RADEON_INT_VBLANK | RADEON_INT_VSYNC) && !harness_irq_level);
    wr(RADEON_GEN_INT_CNTL, RADEON_INT_VSYNC);
    CHECK(harness_irq_level);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_VBLANK);
    CHECK(rd(RADEON_GEN_INT_STATUS) == RADEON_INT_VSYNC && harness_irq_level);
    wr(RADEON_GEN_INT_STATUS, 0xffffffff & ~0x04000000);
    CHECK(rd(RADEON_GEN_INT_STATUS) == 0 && !harness_irq_level);

    /* SW_INT_SET [26] raises SW_INT [25]; the bit itself reads 0. */
    wr(RADEON_GEN_INT_CNTL, RADEON_INT_SW);
    wr(RADEON_GEN_INT_STATUS, 0x04000000);
    CHECK(rd(RADEON_GEN_INT_STATUS) == RADEON_INT_SW && harness_irq_level);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_SW);
    CHECK(rd(RADEON_GEN_INT_STATUS) == 0 && !harness_irq_level);

    /* The enables keep the event bits only. */
    wr(RADEON_GEN_INT_CNTL, 0xffffffff);
    CHECK(rd(RADEON_GEN_INT_CNTL) == RADEON_INT_EVENTS);
    wr(RADEON_GEN_INT_CNTL, 0);
    ati_radeon7000_pci_device.close(dev);
}

static void
put32(uint32_t phys, uint32_t v)
{
    memcpy(&ram[phys], &v, 4);
}

/* The engines' address space as Catalyst 6.2's VXD lays it out: video
   memory at E0000000h, a PCI GART window at E4000000h, and the bus
   elsewhere. */
#define FB_LOC   0xe3ffe000
#define GART_LO  0xe4000000
#define PT       0x10000 /* the page table, in system memory */
#define DMA_GUI  RADEON_DMA_GUI_TABLE_ADDR
#define DMA_VID  RADEON_DMA_VID_TABLE_ADDR
#define EOL      0x80000000
#define INTDIS   0x40000000
#define DAS_DAIC 0x28000000
#define SWAP32   (2u << 22)

static void
address_space_tests(void)
{
    uint8_t b[4];

    open_decoded(NULL);
    harness_ram_alloc();
    bus_master_on();

    /* Each window's start reads 0 in bits 5:0 and its top 1. */
    CHECK(rd(RADEON_MC_FB_LOCATION) == 0x003f0000 && rd(RADEON_MC_AGP_LOCATION) == 0x003f0000);
    wr(RADEON_MC_FB_LOCATION, 0xffffffff);
    CHECK(rd(RADEON_MC_FB_LOCATION) == 0xffffffc0);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(RADEON_MC_AGP_LOCATION, 0x0000ffff); /* no AGP window */
    CHECK(rd(RADEON_MC_FB_LOCATION) == FB_LOC);

    /* Video memory in its window, repeating past the 32 MB fitted. */
    dev->svga.vram[0x40] = 0x5a;
    radeon_mc_read(dev, 0xe0000040, b, 1);
    CHECK(b[0] == 0x5a);
    radeon_mc_read(dev, 0xe2000040, b, 1);
    CHECK(b[0] == 0x5a);

    /* A window over all 4 GB, as the video BIOS leaves it (FFFF0000h):
       its first byte, MC address 0, is video memory too. */
    {
        uint32_t off = 1;

        wr(RADEON_MC_FB_LOCATION, 0xffff0000);
        dev->svga.vram[0] = 0xa5;
        CHECK(radeon_mc_vram(dev, 0, &off) && off == 0);
        radeon_mc_read(dev, 0, b, 1);
        CHECK(b[0] == 0xa5);
        wr(RADEON_MC_FB_LOCATION, FB_LOC);
    }

    /* The GART: two pages, the second elsewhere. */
    put32(PT, 0x20000);
    put32(PT + 4, 0x30000);
    ram[0x20ffc] = 0x11;
    ram[0x30000] = 0x22;
    wr(RADEON_AIC_PT_BASE, PT);
    wr(RADEON_AIC_LO_ADDR, GART_LO);
    wr(RADEON_AIC_HI_ADDR, 0xe7ffffff);
    CHECK(rd(RADEON_AIC_HI_ADDR) == 0xe7fff000 && !rd(RADEON_AIC_STAT));
    radeon_mc_read(dev, GART_LO + 0xffc, b, 1); /* off: the bus, untranslated */
    CHECK(b[0] == 0xff);
    wr(RADEON_AIC_CNTL, 3);
    radeon_mc_read(dev, GART_LO + 0xffc, b, 4);
    radeon_mc_read(dev, GART_LO + 0x1000, &b[1], 1);
    CHECK(b[0] == 0x11 && b[1] == 0x22);
    CHECK(rd(RADEON_AIC_STAT) == 1 && rd(RADEON_AIC_TLB_ADDR) == GART_LO + 0x1000 && rd(RADEON_AIC_TLB_DATA) == 0x30000);

    /* DIS_OUT_OF_PCI_GART_ACCESS: the bus outside the window is gone. */
    ram[0x40000] = 0x33;
    radeon_mc_read(dev, 0x40000, b, 1);
    CHECK(b[0] == 0);
    wr(RADEON_AIC_CNTL, 1);
    radeon_mc_read(dev, 0x40000, b, 1);
    CHECK(b[0] == 0x33);
    ati_radeon7000_pci_device.close(dev);
}

/* The host's bus as the harness has it: its RAM answers, nothing else
   (mem.c's mem_bus_unbacked for the emulator). */
int
mem_bus_unbacked(uint32_t base, uint32_t size)
{
    return !ram || ((uint64_t) base + size > ((uint64_t) mem_size << 10));
}

/* A bus-master cycle no target claims ends in a master abort, which
   STATUS's RECEIVED_MASTER_ABORT [13] latches until a 1 is written to it
   (M6 RRG: STATUS, p. 2-3; PCI 2.2, 6.2.3). Here the PCI GART is off, so
   an MC address outside video memory's window goes to the bus as it is:
   40000h to the harness's RAM, 40000000h above it. */
static void
master_abort_tests(void)
{
    uint8_t b[4];

    open_decoded(NULL);
    harness_ram_alloc();
    bus_master_on();
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(RADEON_MC_AGP_LOCATION, 0x0000ffff); /* no AGP window */
    radeon_mc_read(dev, 0x40000, b, 4);
    CHECK(cfg32(0x04) == 0x02900087);
    radeon_mc_read(dev, 0x40000000, b, 4);
    CHECK(cfg32(0x04) == 0x22900087);
    harness_pci_write(0, 0x07, 1, 0xdf, dev);
    CHECK(cfg32(0x04) == 0x22900087);
    harness_pci_write(0, 0x07, 1, 0x20, dev);
    CHECK(cfg32(0x04) == 0x02900087);
    radeon_mc_write(dev, 0x40000000, b, 4);
    CHECK(cfg32(0x04) == 0x22900087);
    ati_radeon7000_pci_device.close(dev);
}

/* Overlay buffers outside video memory: OV0_BASE_ADDR is added to every
   overlay request to the memory controller (M6 RRG p. 2-234), so with
   it at the PCI GART's window the scaler reads its buffers through the
   GART (AIC_*, pp. 2-24 to 2-27). The window's pages lie in system
   memory in reverse order. */
#define OVL_RAM   0x100000 /* the overlay's GART pages in system memory */
#define OVL_PAGES 0xc0

static uint8_t *
ovl_gart(uint32_t off)
{
    return &ram[OVL_RAM + (OVL_PAGES - 1 - (off >> 12)) * 0x1000 + (off & 0xfff)];
}

/* The PCI GART on, OV0_BASE_ADDR at its window: buffer offsets name
   GART offsets. */
static void
ovl_gart_on(void)
{
    harness_ram_alloc();
    bus_master_on();
    for (uint32_t p = 0; p < OVL_PAGES; p++)
        put32(PT + p * 4, OVL_RAM + (OVL_PAGES - 1 - p) * 0x1000);
    wr(RADEON_AIC_PT_BASE, PT);
    wr(RADEON_AIC_LO_ADDR, GART_LO);
    wr(RADEON_AIC_HI_ADDR, GART_LO + OVL_PAGES * 0x1000 - 1);
    wr(RADEON_AIC_CNTL, 1);
    wr(OV0_BASE_ADDR, GART_LO);
}

/* Video memory from off, n bytes, moved to the same GART offsets. */
static void
ovl_to_gart(uint32_t off, uint32_t n)
{
    for (uint32_t a = off; a < off + n; a++) {
        *ovl_gart(a)      = dev->svga.vram[a];
        dev->svga.vram[a] = 0;
    }
}

/* Display lines 10 and 239, the window's last, as the overlay shows them. */
typedef struct ovl_lines_t {
    uint32_t px[2][640];
} ovl_lines_t;

static void
ovl_lines(ovl_lines_t *l)
{
    memcpy(l->px[0], overlay_line(10), sizeof(l->px[0]));
    memcpy(l->px[1], overlay_line(239), sizeof(l->px[1]));
}

static int
ovl_lines_same(const ovl_lines_t *want)
{
    ovl_lines_t got;

    ovl_lines(&got);
    return !memcmp(&got, want, sizeof(got));
}

/* The 7189 driver's 320x240 YUY2 surface, white on the left and red on
   the right, shows from the GART as from video memory, to its last row
   and column; a change in system memory shows from the next frame; and
   the same picture as planar YUV12, Y at 70000h and U and V at 83000h
   and 88000h, 160 bytes a line through PITCH1, to its last chroma line
   on line 238 and its last luma line on 239. Line 239's chroma falls
   between that line and the blank one below it, which the filter weighs
   in (M6 RRG p. 2-233): its white, whose chroma is the blank's, stays. */
static void
overlay_gart_tests(void)
{
    ovl_lines_t     want;
    bitmap_t       *bm;
    const uint32_t *line;

    overlay_open(&ati_radeon7000_pci_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    ovl_lines(&want);
    CHECK(want.px[0][50] != want.px[0][250]);
    ovl_gart_on();
    ovl_to_gart(0x70000, 240 * 640);
    dev->svga.vblank_start(&dev->svga);
    CHECK(ovl_lines_same(&want));

    for (uint32_t a = 0x70000; a < 0x70000 + 240 * 640; a++)
        if (((a - 0x70000) % 640) < 320)
            *ovl_gart(a) = *ovl_gart(a + 320);
    dev->svga.vblank_start(&dev->svga);
    CHECK(overlay_line(10)[50] == want.px[0][250]);

    for (uint32_t y = 0; y < 240; y++)
        for (uint32_t x = 0; x < 320; x++) {
            *ovl_gart(0x70000 + y * 320 + x) = (x < 160) ? 235 : 81;
            if ((y < 120) && (x < 160)) {
                *ovl_gart(0x83000 + y * 160 + x) = (x < 80) ? 128 : 90;
                *ovl_gart(0x88000 + y * 160 + x) = (x < 80) ? 128 : 240;
            }
        }
    wr(OV0_SCALE_CNTL, (rd(OV0_SCALE_CNTL) & ~0xf00u) | 0xa00);
    wr(0x0444, 0x83001);
    wr(0x0448, 0x88001);
    wr(0x0460, 320);
    wr(0x0464, 160);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_line(10);
    CHECK(line[50] == want.px[0][50] && line[250] == want.px[0][250]);
    line = overlay_line(238);
    CHECK(line[50] == want.px[1][50] && line[250] == want.px[1][250]);
    CHECK(overlay_line(239)[50] == want.px[1][50]);
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* Overlay lines compose off the emulation thread: a queued line is the
   frame's until the vertical blank, which finishes it before the frame
   is shown and its CRC taken; the hardware cursor's line queues after
   it and composes over it; and a stage taken again mid-frame lets the
   lines queued read the copy they were queued from first. */
static void
overlay_queue_tests(void)
{
    bitmap_t       *bm;
    const uint32_t *line;
    const uint32_t *next;
    uint32_t        frame;

    overlay_open(&ati_radeon7200_agp_device, 2);
    bm = target_alloc();
    dev->svga.vblank_start(&dev->svga);
    frame = draw_line(10)[50];
    CHECK(frame != 0xfffcfcfc);
    line = overlay_queue(10);
    CHECK(line[50] == frame);
    dev->svga.vblank_start(&dev->svga);
    CHECK(line[50] == 0xfffcfcfc && line[250] == 0xfffb0000);

    /* an opaque green premultiplied ARGB cursor pixel at (50, 12) */
    wr(RADEON_CUR_HORZ_VERT_OFF, 0x80000000);
    wr(RADEON_CUR_HORZ_VERT_POSN, 0x80000000 | (50u << 16) | 12u);
    wr(RADEON_CRTC_GEN_CNTL, rd(RADEON_CRTC_GEN_CNTL) | (1u << 16) | (2u << 20)); /* CRTC_CUR_EN, CUR_MODE 2 */
    wr(RADEON_CUR_OFFSET, 0xf0000);
    memcpy(&dev->svga.vram[0xf0000], &(uint32_t) { 0xff00ff00 }, 4);
    dev->svga.hwcursor_latch = dev->svga.hwcursor;
    dev->svga.hwcursor_on    = 1;
    line                     = overlay_queue(12);
    dev->svga.hwcursor_draw(&dev->svga, 12 + dev->svga.y_add);
    dev->svga.hwcursor_on = 0;
    CHECK(line[50] == draw_line(12)[50] && line[50] != 0xff00ff00);
    radeon_ov0_finish(dev);
    CHECK(line[50] == 0xff00ff00 && line[51] == 0xfffcfcfc && line[250] == 0xfffb0000);
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);

    overlay_open(&ati_radeon7000_pci_device, 2);
    bm = target_alloc();
    ovl_gart_on();
    ovl_to_gart(0x70000, 240 * 640);
    dev->svga.vblank_start(&dev->svga);
    line = overlay_queue(10);
    for (uint32_t a = 0x70000; a < 0x70000 + 240 * 640; a++)
        if (((a - 0x70000) % 640) < 320)
            *ovl_gart(a) = *ovl_gart(a + 320);
    radeon_ov0_vblank(dev);
    next = overlay_queue(11);
    radeon_ov0_finish(dev);
    CHECK((line[50] != line[250]) && (next[50] == line[250]) && (next[250] == line[250]));
    target_free(bm);
    ati_radeon7000_pci_device.close(dev);
}

/* The DVD subpicture's buffers lie from OV0_BASE_ADDR on as well (M6
   RRG pp. 2-234, 2-265): overlay_subpic_open's from the GART show as
   from video memory. */
static void
overlay_gart_subpic_tests(void)
{
    ovl_lines_t want;
    bitmap_t   *bm;

    overlay_subpic_open();
    bm = target_alloc();
    wr(SUBPIC_CNTL, SUBPIC_ON);
    dev->svga.vblank_start(&dev->svga);
    ovl_lines(&want);
    CHECK(want.px[0][10] != want.px[0][100] && want.px[1][10] == want.px[0][10]);
    ovl_gart_on();
    ovl_to_gart(0x70000, 240 * 640);
    ovl_to_gart(0xa0000, 240 * 64);
    dev->svga.vblank_start(&dev->svga);
    CHECK(ovl_lines_same(&want));
    target_free(bm);
    ati_radeon7200_agp_device.close(dev);
}

/* The DMA channels: idle, each reports its queue's depth, as Catalyst
   6.2's VXD waits for; a table runs to its EOL and raises the channel's
   interrupt. */
static void
dma_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    bus_master_on();
    CHECK((rd(DMA_GUI + RADEON_DMA_STATUS) & 0x1f) == 2 && (rd(DMA_VID + RADEON_DMA_STATUS) & 0x1f) == 8);

    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(RADEON_MC_AGP_LOCATION, 0x0000ffff);
    put32(PT, 0x20000);
    put32(PT + 4, 0x30000);
    wr(RADEON_AIC_PT_BASE, PT);
    wr(RADEON_AIC_LO_ADDR, GART_LO);
    wr(RADEON_AIC_HI_ADDR, 0xe7ffffff);
    wr(RADEON_AIC_CNTL, 1);
    for (unsigned i = 0; i < 32; i++)
        ram[(i < 16) ? (0x20ff0 + i) : (0x30000 + i - 16)] = (uint8_t) (0x80 + i);

    /* System memory through the GART, across its page, to video memory;
       then four dwords to one register, each swapped end for end. */
    put32(0x40000, GART_LO + 0xff0);
    put32(0x40004, 0xe0000100);
    put32(0x40008, 32);
    put32(0x40010, 0x50000);
    put32(0x40014, RADEON_BIOS_0_SCRATCH);
    put32(0x40018, EOL | DAS_DAIC | SWAP32 | 16);
    put32(0x50000, 0x11223344);
    put32(0x5000c, 0xaabbccdd);
    wr(RADEON_GEN_INT_CNTL, RADEON_INT_GUIDMA);
    wr(DMA_GUI, 0x40000);
    for (unsigned i = 0; i < 32; i++)
        CHECK(dev->svga.vram[0x100 + i] == (uint8_t) (0x80 + i));
    CHECK(rd(RADEON_BIOS_0_SCRATCH) == 0xddccbbaa);
    CHECK((rd(RADEON_GEN_INT_STATUS) & RADEON_INT_GUIDMA) && harness_irq_level);
    CHECK(rd(DMA_GUI + RADEON_DMA_SRC_ADDR) == 0x50010 && rd(DMA_GUI + RADEON_DMA_DST_ADDR) == RADEON_BIOS_0_SCRATCH);
    CHECK(rd(DMA_GUI + RADEON_DMA_COMMAND) == (EOL | DAS_DAIC | SWAP32) && rd(DMA_GUI + RADEON_DMA_ACT_DSCRPTR) == 0x40010);
    CHECK(rd(DMA_GUI + RADEON_DMA_STATUS) == 0x00000002);
    wr(RADEON_GEN_INT_STATUS, RADEON_INT_GUIDMA);

    /* INTDIS: the video channel's table ends quietly. */
    put32(0x40020, 0x50000);
    put32(0x40024, 0xe0000200);
    put32(0x40028, EOL | INTDIS | 4);
    wr(DMA_VID, 0x40020);
    CHECK(dev->svga.vram[0x200] == 0x44 && !(rd(RADEON_GEN_INT_STATUS) & RADEON_INT_VIDDMA));
    CHECK(rd(DMA_VID + RADEON_DMA_STATUS) == 0x00000008);
    wr(RADEON_GEN_INT_CNTL, 0);
    ati_radeon7000_pci_device.close(dev);
}

/* DMA_GUI_STATUS and DMA_VID_STATUS keep ABORT_EN [20] and SWAP
   [23:22]; DTAQ_AVAIL, the table numbers and ACTIVE are read only (M6
   RRG p. 2-136). The queues stay empty, so DTAQ_AVAIL reads the depths
   Catalyst 6.2's VXD waits for, 2 and 8, before and after a table, and
   ACTIVE 0. TABLE_ADDR is write only (p. 2-135) and reads 0; after the
   table ACT_DSCRPTR reads its last descriptor and COMMAND no bytes left. */
static void
dma_regs_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    bus_master_on();
    CHECK(rd(DMA_GUI + RADEON_DMA_STATUS) == 2 && rd(DMA_VID + RADEON_DMA_STATUS) == 8);
    wr(DMA_GUI + RADEON_DMA_STATUS, 0xffffffff);
    wr(DMA_VID + RADEON_DMA_STATUS, 0xffffffff);
    CHECK(rd(DMA_GUI + RADEON_DMA_STATUS) == 0x00d00002 && rd(DMA_VID + RADEON_DMA_STATUS) == 0x00d00008);
    wr(DMA_GUI + RADEON_DMA_STATUS, 0);
    wr(DMA_VID + RADEON_DMA_STATUS, 0);

    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(RADEON_MC_AGP_LOCATION, 0x0000ffff);
    put32(0x40000, 0x50000);
    put32(0x40004, 0xe0000100);
    put32(0x40008, EOL | INTDIS | 4);
    put32(0x50000, 0x11223344);
    wr(DMA_GUI, 0x40000);
    CHECK(vram32(0x100) == 0x11223344 && rd(DMA_GUI) == 0);
    CHECK(rd(DMA_GUI + RADEON_DMA_ACT_DSCRPTR) == 0x40000 && rd(DMA_GUI + RADEON_DMA_COMMAND) == (EOL | INTDIS));
    CHECK((rd(DMA_GUI + RADEON_DMA_STATUS) & 0x0020001f) == 2);
    ati_radeon7000_pci_device.close(dev);
}

/* The command processor, set up as Catalyst 6.2's VXD sets it up: the
   ring at E4100000h in the GART window, the read pointer and scratch
   copies at E4000020h and E4000000h. */
#define RING        0x60000 /* the ring's pages, in system memory */
#define RING_PAGES  4       /* room for a long packet: 4096 dwords */
#define RING_DWORDS (RING_PAGES * 1024)
#define WB          0x20000    /* the copies' page */
#define IB          0x22000    /* an indirect buffer's */
#define CP_ON       0x80000000 /* CSQ_MODE 8: both streams bus master */
#define ME_MODE     0x40000000

static void
ring_put(uint32_t i, uint32_t v)
{
    put32(RING + i * 4, v);
}

static uint32_t
get32(uint32_t phys)
{
    uint32_t v;

    memcpy(&v, &ram[phys], 4);
    return v;
}

/* The address space and the ring as the VXD sets them up; the ring
   runs once CSQ_MODE turns it on. */
static void
cp_setup(void)
{
    bus_master_on();
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(RADEON_MC_AGP_LOCATION, 0x0000ffff);
    put32(PT, WB);
    put32(PT + 8, IB);
    for (uint32_t i = 0; i < RING_PAGES; i++)
        put32(PT + 0x400 + i * 4, RING + i * 0x1000);
    wr(RADEON_AIC_PT_BASE, PT);
    wr(RADEON_AIC_LO_ADDR, GART_LO);
    wr(RADEON_AIC_HI_ADDR, 0xe7ffffff);
    wr(RADEON_AIC_CNTL, 3);

    wr(RADEON_CP_RB_CNTL, 0x00080f0b); /* a 16 KB ring: its pages */
    wr(RADEON_CP_RB_BASE, GART_LO + 0x100000);
    wr(RADEON_SCRATCH_UMSK, 0xff);
    wr(RADEON_SCRATCH_ADDR, GART_LO);
    wr(RADEON_CP_RB_RPTR_ADDR, GART_LO + 0x20);
}

static void
cp_tests(void)
{
    CS           = 0xc000;
    cpu_state.pc = 0x0042;
    open_decoded("1");
    harness_ram_alloc();

    /* Idle at reset: the command FIFO's 64 entries free, at both of
       RBBM_STATUS's offsets; the micro engine free running. */
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140 && rd(RADEON_RBBM_STATUS_MIRROR) == 0x140);
    CHECK(rd(RADEON_CP_STAT) == 0 && rd(RADEON_CP_ME_CNTL) == ME_MODE && rd(RADEON_CP_RB_RPTR) == 0);
    wr(RADEON_RBBM_SOFT_RESET, 0xffffffff);
    CHECK(rd(RADEON_RBBM_SOFT_RESET) == 0x1fff && rd(RADEON_RBBM_SOFT_RESET_MIRROR) == 0x1fff);
    wr(RADEON_RBBM_SOFT_RESET_MIRROR, 0);
    CHECK(rd(RADEON_RBBM_SOFT_RESET) == 0);
    wr(RADEON_WAIT_UNTIL, 0xffffffff);
    wr(RADEON_ISYNC_CNTL, 0xffffffff);
    CHECK(rd(RADEON_WAIT_UNTIL) == 0x000fdbf1 && rd(RADEON_ISYNC_CNTL) == 0x3f);

    cp_setup();
    CHECK(rd(RADEON_SCRATCH_UMSK) == 0x3f);

    /* A scratch register's write is copied out, the CPU's too. */
    wr(RADEON_SCRATCH_REG0 + 12, 1);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 1 && get32(WB + 12) == 1);

    /* The micro engine's RAM: a 6-bit high half. */
    wr(RADEON_CP_ME_RAM_ADDR, 0);
    wr(RADEON_CP_ME_RAM_DATAL - 4, 0xff);
    wr(RADEON_CP_ME_RAM_DATAL, 0x12345678);
    wr(RADEON_CP_ME_RAM_ADDR + 4, 0);
    CHECK(rd(RADEON_CP_ME_RAM_DATAL - 4) == 0x3f && rd(RADEON_CP_ME_RAM_DATAL) == 0x12345678);

    /* Its hash: FNV-1a over the entries from 0, each its high half then
       its low, little-endian; entries past those hashed do not count. */
    CHECK(ati_pm4_ucode_hash(&dev->cp.ucode, 0) == 0x811c9dc5);
    wr(RADEON_CP_ME_RAM_ADDR, 0);
    wr(RADEON_CP_ME_RAM_DATAL - 4, 1);
    wr(RADEON_CP_ME_RAM_DATAL, 2);
    wr(RADEON_CP_ME_RAM_DATAL - 4, 0x3f);
    wr(RADEON_CP_ME_RAM_DATAL, 0xffffffff);
    CHECK(ati_pm4_ucode_hash(&dev->cp.ucode, 1) == 0xded89066);

    /* A scratch register, two registers from one type-0 header, a
       filler, a NOP, and an indirect buffer that writes a scratch
       register in turn. Nothing runs until CSQ_MODE turns the ring on. */
    ring_put(0, 0x00000579); /* SCRATCH_REG1 */
    ring_put(1, 0xcafe0001);
    ring_put(2, 0x00010004); /* BIOS_0_SCRATCH, two */
    ring_put(3, 0x11);
    ring_put(4, 0x22);
    ring_put(5, 0x80000000);
    ring_put(6, 0xc0001000);
    ring_put(7, 0);
    ring_put(8, 0x000101ce); /* CP_IB_BASE, CP_IB_BUFSZ */
    ring_put(9, GART_LO + 0x2000);
    ring_put(10, 2);
    put32(IB, 0x0000057a); /* SCRATCH_REG2 */
    put32(IB + 4, 0xbeef0002);
    wr(RADEON_CP_RB_WPTR, 11);
    CHECK(rd(RADEON_CP_RB_RPTR) == 0 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    nlines = 0;
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == (CP_ON | 0x7f7f));
    CHECK(rd(RADEON_CP_RB_RPTR) == 11 && get32(WB + 0x20) == 11);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001 && get32(WB + 4) == 0xcafe0001);
    CHECK(rd(RADEON_BIOS_0_SCRATCH) == 0x11 && rd(RADEON_BIOS_0_SCRATCH + 4) == 0x22);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xbeef0002 && get32(WB + 8) == 0xbeef0002);
    CHECK(logged("RADEON CP R [c000:00000042] addr=e4100000 size=4 value=00000579\n"));
    CHECK(logged("RADEON CP R [c000:00000042] addr=e4002004 size=4 value=beef0002\n"));

    /* A packet waits until its last dword is behind the write pointer. */
    ring_put(11, 0x00010004);
    ring_put(12, 0x33);
    ring_put(13, 0x44);
    wr(RADEON_CP_RB_WPTR, 13);
    CHECK(rd(RADEON_CP_RB_RPTR) == 11 && rd(RADEON_BIOS_0_SCRATCH) == 0x11);
    wr(RADEON_CP_RB_WPTR, 14);
    CHECK(rd(RADEON_CP_RB_RPTR) == 14 && rd(RADEON_BIOS_0_SCRATCH + 4) == 0x44 && get32(WB + 0x20) == 14);

    /* The micro engine single stepping runs nothing. */
    ring_put(14, 0x00000004);
    ring_put(15, 0x55);
    wr(RADEON_CP_ME_CNTL, 0);
    wr(RADEON_CP_RB_WPTR, 16);
    CHECK(rd(RADEON_CP_RB_RPTR) == 14);
    wr(RADEON_CP_ME_CNTL, ME_MODE);
    CHECK(rd(RADEON_CP_RB_RPTR) == 16 && rd(RADEON_BIOS_0_SCRATCH) == 0x55);

    /* As Linux sets a ring up: RB_RPTR_WR_ENA moves the read pointer at
       the WPTR write, here to the end of an 8-dword ring, where a packet
       wraps; RB_NO_UPDATE leaves the copy; BUF_SWAP 2 swaps each dword
       end for end. */
    wr(RADEON_CP_RB_CNTL, 0x88020002);
    wr(RADEON_CP_RB_RPTR_WR, 6);
    wr(RADEON_CP_RB_WPTR, 6);
    CHECK(rd(RADEON_CP_RB_RPTR) == 6);
    ring_put(6, 0x04000100); /* 00010004h */
    ring_put(7, 0x66000000);
    ring_put(0, 0x77000000);
    wr(RADEON_CP_RB_WPTR, 1);
    CHECK(rd(RADEON_CP_RB_RPTR) == 1 && get32(WB + 0x20) == 16);
    CHECK(rd(RADEON_BIOS_0_SCRATCH) == 0x66 && rd(RADEON_BIOS_0_SCRATCH + 4) == 0x77);
    ati_radeon7000_pci_device.close(dev);
}

/* The chip masters the bus only with COMMAND's BUS_MASTER_EN set (M6
   RRG: COMMAND, p. 2-2; PCI 2.2: with it clear a device makes no access
   as a master) and BUS_CNTL's BUS_MASTER_DIS clear (p. 2-10), which
   resets set. Either closed, nothing reaches system memory, the PCI
   GART's page table included, while video memory, not on the bus, is
   reached. The CP holds before a packet it would fetch from the bus,
   the ring's or an indirect buffer's, and goes on once both open. */
static void
bus_master_gate_tests(void)
{
    /* Ring dwords 2-6: the indirect buffer, then SCRATCH_REG3. */
    const uint32_t vring[] = { 0x000101ce, GART_LO + 0x2000, 2, 0x0000057b, 0x33 };
    const uint8_t  one     = 0x44;
    uint8_t        b       = 0;

    open_decoded(NULL);
    harness_ram_alloc();
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(RADEON_MC_AGP_LOCATION, 0x0000ffff); /* no AGP window: the bus as it is */
    ram[0x40000]         = 0x33;
    dev->svga.vram[0x40] = 0x5a;
    radeon_mc_read(dev, 0x40000, &b, 1);
    CHECK(b == 0);
    radeon_mc_read(dev, 0xe0000040, &b, 1);
    CHECK(b == 0x5a);
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) & ~RADEON_BUS_MASTER_DIS);
    radeon_mc_read(dev, 0x40000, &b, 1);
    CHECK(b == 0);
    bus_master_on();
    radeon_mc_read(dev, 0x40000, &b, 1);
    CHECK(b == 0x33);
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) | RADEON_BUS_MASTER_DIS);
    radeon_mc_read(dev, 0x40000, &b, 1);
    radeon_mc_write(dev, 0x40000, &one, 1);
    CHECK(b == 0 && ram[0x40000] == 0x33);

    /* No page table read: the TLB stays empty. */
    cp_setup();
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) | RADEON_BUS_MASTER_DIS);
    radeon_mc_read(dev, GART_LO + 0x1000, &b, 1);
    CHECK(b == 0 && !rd(RADEON_AIC_STAT) && !rd(RADEON_AIC_TLB_ADDR));

    /* BUS_MASTER_EN clear: the ring in the GART waits, then runs. */
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) & ~RADEON_BUS_MASTER_DIS);
    harness_pci_write(0, 0x04, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, dev);
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_put(0, 0x00000579); /* SCRATCH_REG1 */
    ring_put(1, 0xcafe0001);
    wr(RADEON_CP_RB_WPTR, 2);
    CHECK(rd(RADEON_CP_RB_RPTR) == 0 && !rd(RADEON_SCRATCH_REG0 + 4) && (rd(RADEON_RBBM_STATUS) & 0x80000000));
    harness_pci_write(0, 0x04, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM | PCI_COMMAND_L_BM, dev);
    CHECK(rd(RADEON_CP_RB_RPTR) == 2 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001 && get32(WB + 4) == 0xcafe0001);
    CHECK(get32(WB + 0x20) == 2 && !(rd(RADEON_RBBM_STATUS) & 0x80000000));

    /* BUS_MASTER_DIS: from a ring in video memory, an indirect buffer in
       the GART waits, and the ring behind it, then both run. */
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) | RADEON_BUS_MASTER_DIS);
    wr(RADEON_CP_RB_BASE, 0xe0100000);
    put32(IB, 0x0000057a); /* SCRATCH_REG2 */
    put32(IB + 4, 0xbeef0002);
    memcpy(&dev->svga.vram[0x100008], vring, sizeof(vring));
    wr(RADEON_CP_RB_WPTR, 7);
    CHECK(rd(RADEON_CP_RB_RPTR) == 5 && !rd(RADEON_SCRATCH_REG0 + 8) && !rd(RADEON_SCRATCH_REG0 + 12));
    CHECK(rd(RADEON_RBBM_STATUS) & 0x80000000);
    wr(RADEON_BUS_CNTL, rd(RADEON_BUS_CNTL) & ~RADEON_BUS_MASTER_DIS);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xbeef0002 && rd(RADEON_SCRATCH_REG0 + 12) == 0x33);
    CHECK(rd(RADEON_CP_RB_RPTR) == 7 && get32(WB + 8) == 0xbeef0002 && !(rd(RADEON_RBBM_STATUS) & 0x80000000));
    ati_radeon7000_pci_device.close(dev);
}

/* BUF_SWAP swaps only a buffer in system memory (M6 RRG p. 2-126): under
   BUF_SWAP 2 a ring in video memory runs its dwords as they are, and the
   indirect buffer it starts in the GART runs swapped. */
static void
buf_swap_vram_tests(void)
{
    /* SCRATCH_REG1, then the indirect buffer. */
    const uint32_t vring[] = { 0x00000579, 0xcafe0001, 0x000101ce, GART_LO + 0x2000, 2 };

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_RB_CNTL, 0x000a0f0b);
    wr(RADEON_CP_RB_BASE, 0xe0100000);
    memcpy(&dev->svga.vram[0x100000], vring, sizeof(vring));
    put32(IB, 0x7a050000);     /* 0000057Ah, SCRATCH_REG2, swapped */
    put32(IB + 4, 0x0200efbe); /* BEEF0002h */
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(RADEON_CP_RB_WPTR, 5);
    CHECK(rd(RADEON_CP_RB_RPTR) == 5 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xbeef0002);
    ati_radeon7000_pci_device.close(dev);
}

/* The GART maps each of the ring's pages on its own (M6 RRG: AIC_PT_BASE,
   p. 2-36): a packet across a page boundary takes its dwords from each
   page's own system page, here not the one after. The CP reads nothing
   past the write pointer: with it at a page's end, the next page, mapped
   above RAM, ends no read in a master abort. */
static void
ring_page_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    put32(PT + 0x404, 0x40000000); /* the ring's second page, above RAM */
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(RADEON_CP_RB_CNTL, 0x80080f0b); /* RB_RPTR_WR_ENA */
    wr(RADEON_CP_RB_RPTR_WR, 1020);
    wr(RADEON_CP_RB_WPTR, 1020);
    ring_put(1020, 0x00020578); /* SCRATCH_REG0 to 2, to the page's end */
    wr(RADEON_CP_RB_WPTR, 1024);
    CHECK(rd(RADEON_CP_RB_RPTR) == 1024 && !(cfg32(0x04) & 0x20000000));

    put32(PT + 0x404, 0x70000);
    wr(RADEON_CP_RB_RPTR_WR, 1022);
    wr(RADEON_CP_RB_WPTR, 1022);
    ring_put(1022, 0x00030578); /* SCRATCH_REG0 to 3 */
    ring_put(1023, 0xcafe0000);
    for (uint32_t i = 0; i < 3; i++) {
        put32(0x70000 + i * 4, 0xcafe0001 + i);
        ring_put(1024 + i, 0xdead0001 + i);
    }
    wr(RADEON_CP_RB_WPTR, 1027);
    CHECK(rd(RADEON_CP_RB_RPTR) == 1027 && rd(RADEON_SCRATCH_REG0) == 0xcafe0000);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001 && rd(RADEON_SCRATCH_REG0 + 12) == 0xcafe0003);
    ati_radeon7000_pci_device.close(dev);
}

/* Twelve dwords at phys: SCRATCH_REG3, type 2 fillers, then
   SCRATCH_REG1 from dword 11, where REG3's copy lands with SCRATCH_ADDR
   at dword 8. */
static void
fetch_program(uint32_t phys)
{
    put32(phys, 0x0000057b);
    put32(phys + 4, 0xcafe0003);
    for (uint32_t i = 2; i < 10; i++)
        put32(phys + i * 4, 0x80000000);
    put32(phys + 40, 0x00000579);
    put32(phys + 44, 0xdead0001);
}

/* The CP fetches each packet as it starts (modeled: no queue reads
   ahead of the micro engine), from the ring and from an indirect
   buffer: a packet runs the dword an earlier packet's scratch copy
   wrote there. */
static void
ring_fetch_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(RADEON_SCRATCH_ADDR, GART_LO + 0x100020);
    fetch_program(RING);
    wr(RADEON_CP_RB_WPTR, 12);
    CHECK(rd(RADEON_CP_RB_RPTR) == 12 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0003);

    wr(RADEON_SCRATCH_REG0 + 4, 0);
    wr(RADEON_SCRATCH_ADDR, GART_LO + 0x2020);
    fetch_program(IB);
    ring_put(12, 0x000101ce); /* CP_IB_BASE, CP_IB_BUFSZ */
    ring_put(13, GART_LO + 0x2000);
    ring_put(14, 12);
    wr(RADEON_CP_RB_WPTR, 15);
    CHECK(rd(RADEON_CP_RB_RPTR) == 15 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0003);
    ati_radeon7000_pci_device.close(dev);
}

/* RBBM_CNTL: one register at ECh and E44h, its fields only, RB_SETTLE
   Fh at reset (M6 RRG p. 2-77). */
static void
rbbm_cntl_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_RBBM_CNTL) == 0xf && rd(RADEON_RBBM_CNTL_MIRROR) == 0xf);
    wr(RADEON_RBBM_CNTL_MIRROR, 0x4441);
    CHECK(rd(RADEON_RBBM_CNTL) == 0x4441);
    wr(RADEON_RBBM_CNTL, 0xffffffff);
    CHECK(rd(RADEON_RBBM_CNTL) == 0xffe2777f && rd(RADEON_RBBM_CNTL_MIRROR) == 0xffe2777f);
    ati_radeon7000_pci_device.close(dev);
}

/* CP_DEBUG (7ECh): RW, [31:0] reserved for debug, reset 0 (M6 RRG
   p. 2-134). No driver writes it. Declared, so the trace does not take
   it for a gap; it keeps what is written and acts on nothing. */
static void
cp_debug_tests(void)
{
    CS           = 0xc000;
    cpu_state.pc = 0x0042;
    open_decoded("1");
    nlines = 0;
    CHECK(rd(RADEON_CP_DEBUG) == 0);
    CHECK(logged("RADEON MMIO R [c000:00000042] off=07ec size=4 value=00000000\n"));
    wr(RADEON_CP_DEBUG, 0xffffffff);
    CHECK(rd(RADEON_CP_DEBUG) == 0xffffffff);
    ati_radeon7000_pci_device.close(dev);
}

/* The ring held at WAIT_CRTC_PFLIP behind a flip, with n scratch writes
   queued behind the wait; the ring as cp_setup leaves it. */
static void
cp_hold(uint32_t n)
{
    ring_put(0, 0x00000089); /* CRTC_OFFSET */
    ring_put(1, 0x00034000);
    ring_put(2, 0x000005c8); /* WAIT_UNTIL: WAIT_CRTC_PFLIP */
    ring_put(3, 1);
    for (uint32_t i = 0; i < n; i++) {
        ring_put(4 + 2 * i, 0x0000057a); /* SCRATCH_REG2 */
        ring_put(5 + 2 * i, i);
    }
    wr(RADEON_CP_RB_WPTR, 4 + 2 * n);
}

/* From ring dword at on: a flip, then an indirect buffer that waits for
   it before a scratch write, then a scratch write on the ring. */
static void
cp_hold_ib(uint32_t at)
{
    ring_put(at, 0x00000089); /* CRTC_OFFSET */
    ring_put(at + 1, 0x00034000);
    ring_put(at + 2, 0x000101ce); /* CP_IB_BASE, CP_IB_BUFSZ */
    ring_put(at + 3, GART_LO + 0x2000);
    ring_put(at + 4, 4);
    ring_put(at + 5, 0x00000579);
    ring_put(at + 6, 0x12);
    put32(IB, 0x000005c8); /* WAIT_UNTIL: WAIT_CRTC_PFLIP */
    put32(IB + 4, 1);
    put32(IB + 8, 0x0000057a);
    put32(IB + 12, 0x13);
    wr(RADEON_CP_RB_WPTR, at + 7);
}

/* CP_CSQ_CNTL's counts: the free dwords of each queue CSQ_MODE turns on,
   7Fh while it is empty (40007F7Fh after mode 4 in RV100 and M6 dumps),
   0 while it is off (ati-tests on an RV100). The dwords behind a wait
   fill the primary queue. */
static void
csq_count_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0);
    wr(RADEON_CP_CSQ_CNTL, 0x40000000);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0x40007f7f);
    wr(RADEON_CP_CSQ_CNTL, 0x20000000); /* the ring alone */
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0x2000007f);
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    cp_hold(5);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == (CP_ON | 0x7f00 | (0x7f - 10)));
    cp_hold(100);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == (CP_ON | 0x7f00));
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 204 && rd(RADEON_CP_CSQ_CNTL) == (CP_ON | 0x7f7f));

    /* A packet whose last dword has not come is the micro engine's. */
    ring_put(204, 0x00000579);
    wr(RADEON_CP_RB_WPTR, 205);
    CHECK(rd(RADEON_CP_RB_RPTR) == 204 && rd(RADEON_CP_CSQ_CNTL) == (CP_ON | 0x7f7f));

    /* An indirect buffer held at its wait: its last write waits in the
       indirect queue, the ring's after it in the primary. */
    ring_put(205, 0x11);
    cp_hold_ib(206);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == (CP_ON | ((0x7f - 2) << 8) | (0x7f - 2)));
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 213 && rd(RADEON_CP_CSQ_CNTL) == (CP_ON | 0x7f7f));
    ati_radeon7000_pci_device.close(dev);
}

/* CP_CSQ_STAT's pointers into each queue (M6 RRG p. 2-132): the read
   pointer moves as the micro engine takes a dword, the write pointer is
   ahead of it by the dwords waiting; equal while the queue is empty.
   They wrap at the queue's 128 dwords, as kdrive's free count assumes. */
static void
csq_stat_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0);
    cp_hold(5);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0x0e04);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0x0e0e);
    cp_hold_ib(14);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0x04021513);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 21 && rd(RADEON_CP_CSQ_STAT) == 0x04041515);

    /* The pointers wrap at the queue's 128 dwords. */
    for (uint32_t i = 0; i < 60; i++) {
        ring_put(21 + 2 * i, 0x0000057a);
        ring_put(22 + 2 * i, i);
    }
    wr(RADEON_CP_RB_WPTR, 141);
    CHECK(rd(RADEON_CP_RB_RPTR) == 141 && rd(RADEON_CP_CSQ_STAT) == 0x04040d0d);
    ati_radeon7000_pci_device.close(dev);
}

/* CP_STAT's queue bits, CSQ_PRIMARY_BUSY and CSQ_INDIRECT_BUSY, while
   dwords wait in the queue (M6 RRG p. 2-134). */
static void
cp_stat_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    cp_hold(5);
    CHECK(rd(RADEON_CP_STAT) == 0xc0000800);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_STAT) == 0);
    cp_hold_ib(14);
    CHECK(rd(RADEON_CP_STAT) == 0xc0001800);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 21 && rd(RADEON_CP_STAT) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* CP_RB_CNTL MAX_FETCH [19:18], the largest read the CP makes, 16, 32
   or 64 bytes (M6 RRG p. 2-126; Linux 2.6.32 r100_cp_init writes 1,
   Catalyst 6.2 2), is kept. The CP fetches whole packets, so a ring runs
   alike under each. */
static void
max_fetch_tests(void)
{
    for (uint32_t f = 0; f < 3; f++) {
        open_decoded(NULL);
        harness_ram_alloc();
        cp_setup();
        wr(RADEON_CP_RB_CNTL, 0x00000f0b | (f << 18));
        CHECK(rd(RADEON_CP_RB_CNTL) == (0x00000f0b | (f << 18)));
        wr(RADEON_CP_CSQ_CNTL, CP_ON);
        ring_put(0, 0x00000579); /* SCRATCH_REG1 */
        ring_put(1, 0xcafe0000 + f);
        wr(RADEON_CP_RB_WPTR, 2);
        CHECK(rd(RADEON_CP_RB_RPTR) == 2 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0000 + f);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* The read pointer's copy is written as each block of 2^RB_BLKSZ qwords
   is read (M6 RRG p. 2-126) and, as the R5xx guide has it (hint), when
   the ring empties; between, it keeps what was written. */
static void
rptr_copy_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_RB_CNTL, 0x0008010b); /* RB_BLKSZ 1: 4 dwords */
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    put32(WB + 0x20, 0x5eadbeef);
    ring_put(0, 0x80000000); /* type 2 */
    ring_put(1, 0x00000089); /* CRTC_OFFSET */
    ring_put(2, 0x00034000);
    ring_put(3, 0x000005c8); /* WAIT_UNTIL: WAIT_CRTC_PFLIP */
    ring_put(4, 1);
    ring_put(5, 0x0000057a); /* SCRATCH_REG2 */
    ring_put(6, 0x31);
    ring_put(7, 0x80000000);
    wr(RADEON_CP_RB_WPTR, 8);
    CHECK(rd(RADEON_CP_RB_RPTR) == 5 && get32(WB + 0x20) == 4);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 8 && get32(WB + 0x20) == 8);

    /* A block longer than the ring: a copy only as it empties. */
    wr(RADEON_CP_RB_CNTL, 0x0008140b); /* RB_BLKSZ 20 */
    ring_put(8, 0x0000057b);           /* SCRATCH_REG3 */
    ring_put(9, 0x32);
    ring_put(10, 0x00000089);
    ring_put(11, 0x00034000);
    ring_put(12, 0x000005c8);
    ring_put(13, 1);
    ring_put(14, 0x0000057a);
    ring_put(15, 0x33);
    wr(RADEON_CP_RB_WPTR, 16);
    CHECK(rd(RADEON_CP_RB_RPTR) == 14 && get32(WB + 0x20) == 8);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 16 && get32(WB + 0x20) == 16);
    ati_radeon7000_pci_device.close(dev);
}

/* CP_ME_CNTL's ME_BUSY while the micro engine has packets left or is held
   (M6 RRG p. 2-130). */
static void
me_busy_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    CHECK(rd(RADEON_CP_ME_CNTL) == ME_MODE);
    cp_hold(1);
    CHECK(rd(RADEON_CP_ME_CNTL) == (ME_MODE | 0x20000000));
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 6 && rd(RADEON_CP_ME_CNTL) == ME_MODE);
    ati_radeon7000_pci_device.close(dev);
}

/* ME_MODE 0 single steps the micro engine: nothing runs but what each
   ME_STEP write steps (M6 RRG p. 2-130). The model's micro engine runs
   packets, so a step runs the ring's next packet, and an IB it starts
   runs whole. */
static void
me_step_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(RADEON_CP_ME_CNTL, 0);
    ring_put(0, 0x0000057a); /* SCRATCH_REG2 */
    ring_put(1, 0x41);
    ring_put(2, 0x0000057b); /* SCRATCH_REG3 */
    ring_put(3, 0x42);
    wr(RADEON_CP_RB_WPTR, 4);
    CHECK(rd(RADEON_CP_RB_RPTR) == 0);
    wr(RADEON_CP_ME_CNTL, 0x80000000); /* ME_STEP */
    CHECK(rd(RADEON_CP_RB_RPTR) == 2 && rd(RADEON_SCRATCH_REG0 + 8) == 0x41 && rd(RADEON_SCRATCH_REG0 + 12) == 0);
    CHECK(rd(RADEON_CP_ME_CNTL) == 0);
    wr(RADEON_CP_ME_CNTL, 0x80000000);
    CHECK(rd(RADEON_CP_RB_RPTR) == 4 && rd(RADEON_SCRATCH_REG0 + 12) == 0x42);

    ring_put(4, 0x000101ce); /* CP_IB_BASE, CP_IB_BUFSZ */
    ring_put(5, GART_LO + 0x2000);
    ring_put(6, 2);
    ring_put(7, 0x00000579); /* SCRATCH_REG1 */
    ring_put(8, 0x43);
    put32(IB, 0x0000057a);
    put32(IB + 4, 0x44);
    wr(RADEON_CP_RB_WPTR, 9);
    wr(RADEON_CP_ME_CNTL, 0x80000000);
    CHECK(rd(RADEON_CP_RB_RPTR) == 7 && rd(RADEON_SCRATCH_REG0 + 8) == 0x44 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    wr(RADEON_CP_ME_CNTL, 0x80000000);
    CHECK(rd(RADEON_CP_RB_RPTR) == 9 && rd(RADEON_SCRATCH_REG0 + 4) == 0x43);

    /* ME_MODE 1 runs free: ME_STEP steps nothing more. */
    ring_put(9, 0x0000057a);
    ring_put(10, 0x45);
    ring_put(11, 0x0000057b);
    ring_put(12, 0x46);
    wr(RADEON_CP_RB_WPTR, 13);
    wr(RADEON_CP_ME_CNTL, 0xc0000000); /* ME_STEP, ME_MODE */
    CHECK(rd(RADEON_CP_RB_RPTR) == 13 && rd(RADEON_SCRATCH_REG0 + 12) == 0x46);
    ati_radeon7000_pci_device.close(dev);
}

/* CSQ_MODE 1 feeds the primary stream by PIO: each dword written to
   CP_CSQ_APER_PRIMARY (1000h to 11FCh) goes on the primary queue, and
   the micro engine runs its whole packets (M6 RRG pp. 2-129, 2-133; X.org
   kdrive writes 1000h + 4n, wrapping at 11FCh). CSQ_MODE 15 feeds the
   indirect stream too: a CP_IB_BUFSZ write from the primary takes that
   many dwords from CP_CSQ_APER_INDIRECT (1300h to 13FCh). */
static void
pio_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    wr(RADEON_CP_CSQ_CNTL, 0x10000000);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0x1000007f);
    wr(0x1000, 0x0000057a); /* SCRATCH_REG2 */
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0 && rd(RADEON_CP_CSQ_CNTL) == 0x1000007e);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0x0100 && rd(RADEON_CP_STAT) == 0xc0000800);
    wr(0x1004, 0x51);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x51 && rd(RADEON_CP_CSQ_CNTL) == 0x1000007f);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0x0202 && rd(RADEON_CP_STAT) == 0);

    /* Held at a flip: what follows waits in the queue. */
    wr(0x1008, 0x00000089); /* CRTC_OFFSET */
    wr(0x100c, 0x00034000);
    wr(0x1010, 0x000005c8); /* WAIT_UNTIL: WAIT_CRTC_PFLIP */
    wr(0x1014, 1);
    wr(0x1018, 0x0000057b); /* SCRATCH_REG3 */
    wr(0x101c, 0x52);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 0 && rd(RADEON_CP_CSQ_CNTL) == 0x1000007d);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 0x52 && rd(RADEON_CP_CSQ_STAT) == 0x0808);

    /* The queue holds 7Fh dwords: one more is lost. The indirect aperture
       takes nothing while the indirect stream is not PIO. */
    wr(0x1020, 0x00000089);
    wr(0x1024, 0x00034000);
    wr(0x1028, 0x000005c8);
    wr(0x102c, 1);
    for (uint32_t i = 0; i < 128; i++)
        wr(0x1000 + 4 * i, 0x80000000); /* type 2 */
    wr(0x1300, 0x0000057b);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0x10000000 && rd(RADEON_CP_CSQ_STAT) == 0x0b0c);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0x1000007f && rd(RADEON_CP_CSQ_STAT) == 0x0b0b);

    /* Mode 15: the IB's dwords from the indirect aperture; the primary
       waits for its end. */
    wr(RADEON_CP_CSQ_CNTL, 0xf0000000);
    wr(0x1000, RADEON_CP_IB_BUFSZ >> 2);
    wr(0x1004, 2);
    wr(0x1008, 0x00000579); /* SCRATCH_REG1 */
    wr(0x100c, 0x62);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0 && rd(RADEON_CP_CSQ_CNTL) == 0xf0007f7d);
    wr(0x1300, 0x0000057b); /* SCRATCH_REG3 */
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0xf0007e7d);
    wr(0x1304, 0x61);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 0x61 && rd(RADEON_SCRATCH_REG0 + 4) == 0x62);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0xf0007f7f && rd(RADEON_CP_CSQ_STAT) == 0x02020f0f);

    /* The next IB takes the indirect queue's dwords from where the last
       one ended. */
    wr(0x1010, RADEON_CP_IB_BUFSZ >> 2);
    wr(0x1014, 2);
    wr(0x1308, 0x0000057c); /* SCRATCH_REG4 */
    wr(0x130c, 0x63);
    CHECK(rd(RADEON_SCRATCH_REG0 + 16) == 0x63 && rd(RADEON_CP_CSQ_STAT) == 0x04041111);
    ati_radeon7000_pci_device.close(dev);
}

/* A stream has one queue, with one read and one write pointer, whether
   the bus master or the aperture fills it (CP_CSQ_STAT, M6 RRG p.
   2-132): after the ring and an IB ran, the PIO modes find both queues
   empty and run the apertures' packets. */
static void
pio_after_bus_master_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    ring_put(0, 0x0000057a); /* SCRATCH_REG2 */
    ring_put(1, 0x21);
    ring_put(2, 0x000101ce); /* CP_IB_BASE, CP_IB_BUFSZ */
    ring_put(3, GART_LO + 0x2000);
    ring_put(4, 3);
    put32(IB, 0x0000057b); /* SCRATCH_REG3 */
    put32(IB + 4, 0x22);
    put32(IB + 8, 0x80000000); /* type 2 */
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(RADEON_CP_RB_WPTR, 5);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x21 && rd(RADEON_SCRATCH_REG0 + 12) == 0x22);
    CHECK(rd(RADEON_CP_CSQ_STAT) == 0x03030505);

    /* Mode 1: the primary queue empty, its packets run. */
    wr(RADEON_CP_CSQ_CNTL, 0x10000000);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0x1000007f && rd(RADEON_CP_CSQ_STAT) == 0x03030505);
    wr(0x1000, 0x0000057a);
    wr(0x1004, 0x31);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x31 && rd(RADEON_CP_CSQ_STAT) == 0x03030707);

    /* Mode 15: the indirect queue empty, an IB from its aperture. */
    wr(RADEON_CP_CSQ_CNTL, 0xf0000000);
    CHECK(rd(RADEON_CP_CSQ_CNTL) == 0xf0007f7f);
    wr(0x1008, RADEON_CP_IB_BUFSZ >> 2);
    wr(0x100c, 2);
    wr(0x1300, 0x0000057b);
    wr(0x1304, 0x32);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 0x32 && rd(RADEON_CP_CSQ_STAT) == 0x05050909);
    ati_radeon7000_pci_device.close(dev);
}

/* RBBM_STATUS's ENG_EV_BUSY while the stream waits at a WAIT_UNTIL (M6
   RRG p. 2-79). */
static void
eng_ev_busy_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    cp_hold(1);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x80018140);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_CP_RB_RPTR) == 6 && rd(RADEON_RBBM_STATUS) == 0x140);
    ati_radeon7000_pci_device.close(dev);
}

/* The raster's lines up to line to, one at a time, as the svga core
   starts each. */
static void
raster_to(int to)
{
    svga_t *svga = &dev->svga;

    while (svga->vc != to) {
        svga->vc++;
        if (svga->line_callback)
            svga->line_callback(svga);
    }
}

/* From ring dword at: WAIT_UNTIL wait, then a scratch write of val. */
static void
cp_wait_scratch(uint32_t at, uint32_t wait, uint32_t val)
{
    ring_put(at, 0x000005c8); /* WAIT_UNTIL */
    ring_put(at + 1, wait);
    ring_put(at + 2, 0x0000057a); /* SCRATCH_REG2 */
    ring_put(at + 3, val);
    wr(RADEON_CP_RB_WPTR, at + 4);
}

/* WAIT_CRTC_VLINE holds the stream until CRTC_GUI_TRIG_VLINE's signal is
   on (START <= line <= END, or outside with INV), WAIT_RE_CRTC_VLINE
   until it rises and WAIT_FE_CRTC_VLINE until it falls (M6 RRG p. 2-82,
   p. 2-202). With ENG_DISPLAY_SELECT they are the second CRTC's. */
static void
wait_vline_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    CHECK(dev->svga.line_callback != NULL);
    dev->svga.vtotal = 525; /* a 640x480 raster */
    dev->svga.vc     = 0;
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (40 << 16) | 20);
    cp_wait_scratch(0, 8, 0x30); /* WAIT_CRTC_VLINE */
    raster_to(19);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0 && rd(RADEON_RBBM_STATUS) == 0x80018140);
    raster_to(20);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x30 && rd(RADEON_CP_RB_RPTR) == 4);

    /* The signal is on: a rising edge waits for it to go off and on. */
    cp_wait_scratch(4, 2, 0x31); /* WAIT_RE_CRTC_VLINE */
    raster_to(41);
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (80 << 16) | 60);
    raster_to(59);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x30);
    raster_to(60);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x31);

    cp_wait_scratch(8, 4, 0x32); /* WAIT_FE_CRTC_VLINE */
    raster_to(80);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x31);
    raster_to(81);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x32);

    /* INV: on outside the window. */
    wr(RADEON_CRTC_GUI_TRIG_VLINE, 0x8000 | (120 << 16) | 90);
    cp_wait_scratch(12, 8, 0x33);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x33);
    raster_to(90);
    cp_wait_scratch(16, 8, 0x34);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x33);
    raster_to(121);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x34);

    /* The second CRTC's, not modelled: met. */
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (130 << 16) | 125);
    cp_wait_scratch(20, 0x8000000e, 0x35);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x35 && rd(RADEON_CP_RB_RPTR) == 24);

    /* A frame's first line is line 0, the core's count still at vtotal. */
    wr(RADEON_CRTC_GUI_TRIG_VLINE, 5 << 16);
    cp_wait_scratch(24, 8, 0x36);
    raster_to(524);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x35);
    raster_to(525);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x36);
    dev->svga.vc = 0;

    /* An edge counts only once the wait is written: the signal turned on
       while no wait looked is no rise. */
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (20 << 16) | 10);
    cp_wait_scratch(28, 0x8000000e, 0x37);
    wr(RADEON_CRTC_GUI_TRIG_VLINE, 5 << 16);
    cp_wait_scratch(32, 2, 0x38);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x37 && rd(RADEON_CP_RB_RPTR) == 34);
    raster_to(525);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x38);
    dev->svga.vc = 0;

    /* Written while the signal is off, a falling edge waits for it to go
       on and off. */
    raster_to(6);
    cp_wait_scratch(36, 4, 0x39);
    raster_to(525);
    dev->svga.vc = 0;
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x38);
    raster_to(6);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x39);
    ati_radeon7000_pci_device.close(dev);
}

/* RBBM_SOFT_RESET's SOFT_RESET_CP holds the CP in reset: it runs nothing
   while the bit is set (M6 RRG p. 2-78), and goes on when it clears. The
   reset drops a hold, as Linux's r100_cp_reset expects, waiting after it
   for CP_CMDSTRM_BUSY to clear: its sequence (CSQ 0, the reset, RPTR =
   WPTR, the mode) then starts the stream afresh. */
static void
soft_reset_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(RADEON_RBBM_SOFT_RESET, 1);
    ring_put(0, 0x00000579); /* SCRATCH_REG1 */
    ring_put(1, 0x11);
    wr(RADEON_CP_RB_WPTR, 2);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0 && rd(RADEON_CP_RB_RPTR) == 0);
    wr(RADEON_RBBM_SOFT_RESET_MIRROR, 0);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0x11 && rd(RADEON_CP_RB_RPTR) == 2);

    cp_hold_ib(2);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x80018140);
    wr(RADEON_CP_CSQ_CNTL, 0);
    wr(RADEON_RBBM_SOFT_RESET, 1);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140);
    wr(RADEON_RBBM_SOFT_RESET, 0);
    wr(RADEON_CP_RB_CNTL, 0x80080f0b); /* RB_RPTR_WR_ENA */
    wr(RADEON_CP_RB_RPTR_WR, 9);
    wr(RADEON_CP_RB_WPTR, 9);
    wr(RADEON_CP_RB_CNTL, 0x00080f0b);
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_put(9, 0x0000057b); /* SCRATCH_REG3 */
    ring_put(10, 0x14);
    wr(RADEON_CP_RB_WPTR, 11);
    CHECK(radeon_display_flip_pending(dev) && rd(RADEON_SCRATCH_REG0 + 12) == 0x14);
    dev->svga.vsync_callback(&dev->svga);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0 && rd(RADEON_SCRATCH_REG0 + 4) == 0x11 && rd(RADEON_CP_RB_RPTR) == 11);
    ati_radeon7000_pci_device.close(dev);
}

/* WAIT_UNTIL reads 000FDBF1h, not what the CPU or the stream wrote: the
   RV100 and M6 dumps' value (bits 3 and 10 vary on the RV100). */
static void
wait_readback_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    CHECK(rd(RADEON_WAIT_UNTIL) == 0x000fdbf1);
    wr(RADEON_WAIT_UNTIL, 0);
    CHECK(rd(RADEON_WAIT_UNTIL) == 0x000fdbf1);
    ring_put(0, 0x000005c8); /* WAIT_UNTIL: the KMS fence's 2D and 3D idle-clean */
    ring_put(1, 0x00030000);
    wr(RADEON_CP_RB_WPTR, 2);
    CHECK(rd(RADEON_CP_RB_RPTR) == 2 && rd(RADEON_WAIT_UNTIL) == 0x000fdbf1);
    ati_radeon7000_pci_device.close(dev);
}

/* WAIT_UNTIL holds the stream until its conditions are met. Windows XP's
   Direct3D driver writes CRTC_OFFSET from the ring at the end of a frame
   and starts the next frame's indirect buffer with WAIT_CRTC_PFLIP, so
   it draws into the old front buffer only once the CRTC has taken the
   new one (trace). */
static void
cp_wait_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);

    ring_put(0, 0x00000089); /* CRTC_OFFSET */
    ring_put(1, 0x0013b000);
    ring_put(2, 0x000101ce); /* CP_IB_BASE, CP_IB_BUFSZ */
    ring_put(3, GART_LO + 0x2000);
    ring_put(4, 4);
    ring_put(5, 0x00000579); /* SCRATCH_REG1 */
    ring_put(6, 0xcafe0001);
    put32(IB, 0x000005c8); /* WAIT_UNTIL: WAIT_CRTC_PFLIP */
    put32(IB + 4, 1);
    put32(IB + 8, 0x0000057a); /* SCRATCH_REG2 */
    put32(IB + 12, 0xbeef0002);
    wr(RADEON_CP_RB_WPTR, 7);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x80018140 && rd(RADEON_CP_STAT) == 0xc0001800);

    /* Work queued behind the wait waits too. */
    ring_put(7, 0x00000004); /* BIOS_0_SCRATCH */
    ring_put(8, 0x55);
    wr(RADEON_CP_RB_WPTR, 9);
    CHECK(rd(RADEON_BIOS_0_SCRATCH) == 0);

    /* The flip is taken at vertical sync: the buffer's rest, then the
       ring's. */
    retrace();
    CHECK(rd(RADEON_CRTC_OFFSET) == 0x0013b000);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xbeef0002 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001);
    CHECK(rd(RADEON_BIOS_0_SCRATCH) == 0x55 && rd(RADEON_CP_RB_RPTR) == 9 && get32(WB + 0x20) == 9);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140 && rd(RADEON_CP_STAT) == 0);

    /* With no flip pending the wait is met at once; so is a wait on the
       second CRTC's flip (ENG_DISPLAY_SELECT), which this model lacks. */
    ring_put(9, 0x000005c8);
    ring_put(10, 1);
    ring_put(11, 0x00000089);
    ring_put(12, 0x00034000);
    ring_put(13, 0x000005c8);
    ring_put(14, 0x80000001);
    ring_put(15, 0x00000579);
    ring_put(16, 0xcafe0002);
    wr(RADEON_CP_RB_WPTR, 17);
    CHECK(rd(RADEON_CP_RB_RPTR) == 17 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0002);
    ati_radeon7000_pci_device.close(dev);
}

/* WAIT_UNTIL's WAIT_OV0_FLIP waits while the overlay's
   OV0_SURFACE_IS_FREE is low: from an unlock with
   OV0_STALL_GUI_UNTIL_FLIP set under the lock to the vertical blank that
   takes the fields. It is a level: high, nothing waits (M6 RRG pp. 2-82,
   2-228). */
static void
ov0_flip_wait_tests(void)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    cp_wait_scratch(0, 0x800, 0x40);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x40);
    wr(OV0_REG_LOAD_CNTL, 5);
    wr(0x0470, 0x240);
    wr(OV0_REG_LOAD_CNTL, 4);
    cp_wait_scratch(4, 0x800, 0x41);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x40 && rd(RADEON_RBBM_STATUS) == 0x80018140);
    dev->svga.vblank_start(&dev->svga);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x41 && rd(RADEON_CP_RB_RPTR) == 8);
    ati_radeon7000_pci_device.close(dev);
}

/* The 2D engine as Catalyst 6.2 drives it on Windows 98, through CP
   packets: the desktop is a macro-tiled 8 bpp surface, 768 bytes a line
   at E0118000h, in DEFAULT_PITCH_OFFSET, and the default scissor is
   640x480 with its bottom-right corner outside. */
#define DESKTOP  0x43380460 /* DEFAULT_PITCH_OFFSET */
#define DESK     0x118000   /* its video memory offset */
#define LINEAR   0x04380000 /* a linear 1024-byte pitch at E0000000h */
#define SRC_PAGE 0x24000    /* GART page 3: a source surface, 256 bytes a line */
#define DST_PAGE 0x25000    /* GART page 4: a destination */
#define GMC_FILL 0x72f032d0 /* the desktop fill's: defaults, solid brush, 8 bpp, PATCOPY */
#define GMC_COPY 0x72cc32f3 /* a copy's: both pitch-offsets given, no brush, SRCCOPY */

static uint32_t ring_end;

/* Puts n dwords on the ring after the last, wrapping at its end as a
   driver does, and moves the write pointer past them. */
static void
cp_put(uint32_t n, const uint32_t *p)
{
    for (uint32_t i = 0; i < n; i++) {
        ring_put(ring_end, p[i]);
        ring_end = (ring_end + 1) % RING_DWORDS;
    }
    wr(RADEON_CP_RB_WPTR, ring_end);
}

/* Byte (x, y) of the desktop: 256-byte by 8-line tiles. */
static uint8_t
desk(int x, int y)
{
    return dev->svga.vram[DESK + (y >> 3) * 768 * 8 + (x >> 8) * 2048 + (y & 7) * 256 + (x & 255)];
}

#define MIP 0x40000 /* a texture's video memory offset */

static uint32_t
mip_word(uint32_t i)
{
    return 0x01010101u * (i + 1);
}

static void
twod_tests(void)
{
    const uint32_t paint[]   = { 0x00000000 | (0x16e0 >> 2), DESKTOP, 0x00000000 | (0x16e8 >> 2), 0x01e00280,
                                 0xc0039a00, GMC_FILL, 0x06060606, 0, (700u << 16) | 500 };
    const uint32_t to_desk[] = { 0xc0059b00, GMC_COPY, 0x01000000 | ((GART_LO + 0x3000) >> 10), DESKTOP,
                                 (0u << 16) | 0, (100u << 16) | 50, (8u << 16) | 4 };
    const uint32_t to_gart[] = { 0xc0059b00, GMC_COPY, DESKTOP, 0x01000000 | ((GART_LO + 0x4000) >> 10),
                                 (630u << 16) | 470, (0u << 16) | 0, (16u << 16) | 16 };
    int            ok;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    put32(PT + 12, SRC_PAGE);
    put32(PT + 16, DST_PAGE);
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;

    /* The desktop's fill: a rect past the scissor stops at its
       bottom-right corner, which it leaves out. */
    cp_put(sizeof(paint) / 4, paint);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    CHECK(desk(0, 0) == 6 && desk(639, 479) == 6 && desk(320, 240) == 6);
    CHECK(desk(640, 0) == 0 && desk(0, 480) == 0 && desk(767, 479) == 0);

    /* GART to the desktop and back: windows outside video memory. */
    for (unsigned y = 0; y < 4; y++)
        for (unsigned x = 0; x < 8; x++)
            ram[SRC_PAGE + y * 256 + x] = (uint8_t) (0x40 + y * 8 + x);
    cp_put(sizeof(to_desk) / 4, to_desk);
    ok = 1;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 8; x++)
            ok &= desk(100 + x, 50 + y) == 0x40 + y * 8 + x;
    CHECK(ok && desk(108, 50) == 6 && desk(100, 54) == 6);
    memset(&ram[DST_PAGE], 0xee, 0x1000);
    cp_put(sizeof(to_gart) / 4, to_gart);
    CHECK(ram[DST_PAGE] == 6 && ram[DST_PAGE + 9 * 256 + 9] == 6);              /* desktop (639, 479) */
    CHECK(ram[DST_PAGE + 10] == 0 && ram[DST_PAGE + 10 * 256] == 0);            /* past its scissor */
    CHECK(ram[DST_PAGE + 16] == 0xee && ram[DST_PAGE + 15 * 256 + 16] == 0xee); /* the page holds 16 lines */

    /* A register-started fill takes DEFAULT_PITCH_OFFSET as it starts,
       not as the GMC was written. */
    wr(0x146c, GMC_FILL);
    wr(0x147c, 0x09);
    wr(0x16e0, LINEAR);
    wr(0x1438, (10u << 16) | 20);
    wr(0x143c, (2u << 16) | 3);
    CHECK(dev->svga.vram[10 * 1024 + 20] == 9 && dev->svga.vram[11 * 1024 + 22] == 9);
    CHECK(dev->svga.vram[10 * 1024 + 23] == 0 && dev->svga.vram[12 * 1024 + 20] == 0);
    CHECK(desk(20, 10) == 6);

    /* The surface registers are views of one surface each: an offset
       keeps bits 31:4, its packed view bits 31:10, a pitch bits 13:4,
       the source its macro tiling only. */
    wr(0x142c, 0xc1390010);
    CHECK(rd(0x1404) == 0xe4004000 && rd(0x1408) == 256 && rd(0x1700) == 3);
    wr(0x1404, 0xe00003ff);
    wr(0x1408, 0x0000ffff);
    wr(0x1700, 1);
    CHECK(rd(0x1404) == 0xe00003f0 && rd(0x142c) == 0x7ff80000 && rd(0x1408) == 0x3ff0);
    wr(0x1428, 0xc1390010);
    CHECK(rd(0x1704) == 1 && rd(0x1428) == 0x41390010);

    /* ATI's 7189 driver uploads each mip level of a texture with host
       data at the level's own offset and pitch, 16-byte units both:
       3DMark2000's shadow, 16 bpp and micro tiled, puts its 8x8 level at
       E309F200h, 16 bytes a line. */
    memset(&dev->svga.vram[MIP], 0, 0x400);
    wr(0x146c, 0x53cc34ff);
    wr(0x1404, 0xe0000000 + MIP + 0x200);
    wr(0x1408, 16);
    wr(0x1700, 2);
    wr(0x1640, 0);
    wr(0x1644, 8);
    wr(0x1648, 0);
    wr(0x164c, 8);
    wr(0x1438, 0);
    wr(0x143c, (8u << 16) | 8);
    for (uint32_t i = 0; i < 32; i++)
        wr(0x17c0, mip_word(i));
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (uint32_t i = 0; i < 32; i++)
        ok &= vram32(MIP + 0x200 + i * 4) == mip_word(i);
    CHECK(ok && vram32(MIP) == 0 && vram32(MIP + 0x280) == 0);
    ati_radeon7000_pci_device.close(dev);
}

#define HDP_SOFT_RESET             0x04000000
#define HDP_READ_BUFFER_INVALIDATE 0x08000000
#define HDP_WC_TIMEOUT_28          0x70000000

/* HOST_PATH_CNTL resets to 0 and keeps HDP_APER_CNTL [23] to
   HDP_SOFT_RESET [26] and [31:28] (M6 RRG p. 2-335). The host data path
   holds no read buffer, so a BAR0 read after an engine write sees the
   engine's bytes with HP_LIN_RD_CACHE_DIS clear and no flush between,
   as the drivers' flushes intend; the DDX's HDP_SOFT_RESET pulse loses
   nothing. Linux's flush from the ring, HOST_PATH_CNTL with
   HDP_READ_BUFFER_INVALIDATE [27] (no RRG field) and then as it was
   (r100_ring_hdp_flush), leaves the value it saved. */
static void
hdp_tests(void)
{
    const uint32_t flush[] = { RADEON_HOST_PATH_CNTL >> 2, HDP_WC_TIMEOUT_28 | HDP_READ_BUFFER_INVALIDATE,
                               RADEON_HOST_PATH_CNTL >> 2, HDP_WC_TIMEOUT_28 };

    open_decoded(NULL);
    harness_ram_alloc();
    CHECK(rd(RADEON_HOST_PATH_CNTL) == 0);
    wr(RADEON_HOST_PATH_CNTL, 0xffffffff);
    CHECK(rd(RADEON_HOST_PATH_CNTL) == 0xf7800000);
    wr(RADEON_HOST_PATH_CNTL, 0);

    cp_setup();
    CHECK(dev->lfb_mapping.read_l(LFB + 10 * 1024 + 20, dev) == 0);
    wr(0x146c, GMC_FILL);
    wr(0x147c, 0x09);
    wr(0x16e0, LINEAR);
    wr(0x1438, (10u << 16) | 20);
    wr(0x143c, (1u << 16) | 4);
    CHECK(dev->lfb_mapping.read_l(LFB + 10 * 1024 + 20, dev) == 0x09090909);
    wr(RADEON_HOST_PATH_CNTL, HDP_SOFT_RESET);
    wr(RADEON_HOST_PATH_CNTL, 0);
    CHECK(dev->lfb_mapping.read_l(LFB + 10 * 1024 + 20, dev) == 0x09090909);

    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    cp_put(sizeof(flush) / 4, flush);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end && rd(RADEON_HOST_PATH_CNTL) == HDP_WC_TIMEOUT_28);
    ati_radeon7000_pci_device.close(dev);
}

/* A tiled surface outside video memory: the engine reaches it through
   the MC as a linear one (M6 RRG p. 2-91: the tiling is the surface's,
   the offset an MC address). A copy into a macro-tiled GART page, 512
   bytes a line (two 256-byte by 8-line tiles a band), across the tiles'
   edge, and back out of it as a tiled source into video memory. */
static uint8_t
gart_tiled_src(int x, int y)
{
    return (uint8_t) (0x40 + y * 16 + x);
}

static void
gart_tiled_tests(void)
{
    const uint32_t tiled  = (1u << 30) | (8u << 22) | ((GART_LO + 0x4000) >> 10);
    const uint32_t to[]   = { 0xc0059b00, GMC_COPY, 0x01000000 | ((GART_LO + 0x3000) >> 10), tiled,
                              (0u << 16) | 0, (250u << 16) | 2, (16u << 16) | 4 };
    const uint32_t back[] = { 0xc0059b00, GMC_COPY, tiled, LINEAR, (250u << 16) | 2, (0u << 16) | 0, (16u << 16) | 4 };
    int            ok     = 1;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    put32(PT + 12, SRC_PAGE);
    put32(PT + 16, DST_PAGE);
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    wr(0x16e8, 0x1fff1fff); /* DEFAULT_SC_BOTTOM_RIGHT */
    ring_end = 0;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 16; x++)
            ram[SRC_PAGE + y * 256 + x] = gart_tiled_src(x, y);
    memset(&ram[DST_PAGE], 0xee, 0x1000);
    cp_put(sizeof(to) / 4, to);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    for (int y = 0; y < 8; y++)
        for (int x = 240; x < 272; x++) {
            int in = (x >= 250) && (x < 266) && (y >= 2) && (y < 6);

            ok &= ram[DST_PAGE + (x >> 8) * 2048 + y * 256 + (x & 255)] == (in ? gart_tiled_src(x - 250, y - 2) : 0xee);
        }
    CHECK(ok);

    memset(dev->svga.vram, 0, 8 * 1024);
    cp_put(sizeof(back) / 4, back);
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < 20; x++)
            ok &= dev->svga.vram[y * 1024 + x] == (((x < 16) && (y < 4)) ? gart_tiled_src(x, y) : 0);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* A register-started copy walks in DP_CNTL's directions from its start
   corners and reads what it has already written, with no buffer:
   ati-tests' overlapping-blit fixtures, video memory dumped from real
   cards (rop3.c, test_r100_overlapping_mem_blit). Its four cases move a
   32x32 box by 16 pixels; DP_CNTL 3 and 2 walk against the overlap and
   copy rows they have written. The fifth moves the box 16 pixels right
   within its rows, right to left, and comes out whole. 8 bpp, linear,
   1024 bytes a line. */
#define OVL_Y 128 /* the box's first line */

static void
overlap_blit_tests(void)
{
    static const struct {
        uint32_t dp_cntl;
        int      sx, sy, dx, dy; /* the start corners */
    } cases[] = {
        { 3, 0,  0,  16, 16 },
        { 1, 0,  31, 16, 48 },
        { 0, 31, 31, 48, 48 },
        { 2, 31, 0,  48, 16 },
        { 2, 31, 0,  47, 0  }
    };
    static uint8_t want[80][80];

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC); /* video memory at E0000000h, as LINEAR has it */
    wr(0x16e8, 0x1fff1fff);            /* DEFAULT_SC_BOTTOM_RIGHT, as the fixtures' */
    for (unsigned c = 0; c < 5; c++) {
        const int xs = (cases[c].dp_cntl & 1) ? 1 : -1;
        const int ys = (cases[c].dp_cntl & 2) ? 1 : -1;
        int       ok = 1;

        memset(want, 0, sizeof(want));
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++)
                want[y][x] = (uint8_t) (x * 7 + y * 13 + 1);
        for (int y = 0; y < 80; y++)
            memcpy(&dev->svga.vram[(OVL_Y + y) * 1024], want[y], 80);
        for (int j = 0; j < 32; j++)
            for (int i = 0; i < 32; i++)
                want[cases[c].dy + j * ys][cases[c].dx + i * xs] = want[cases[c].sy + j * ys][cases[c].sx + i * xs];
        wr(0x146c, GMC_COPY);
        wr(0x1428, LINEAR);
        wr(0x142c, LINEAR);
        wr(0x16c0, cases[c].dp_cntl); /* after the GMC, whose write sets both directions */
        wr(0x1434, ((uint32_t) (OVL_Y + cases[c].sy) << 16) | (uint32_t) cases[c].sx);
        wr(0x1438, ((uint32_t) (OVL_Y + cases[c].dy) << 16) | (uint32_t) cases[c].dx);
        wr(0x143c, (32u << 16) | 32);
        gfx3d_guard_synchronize(dev->lane.guard);
        for (int y = 0; y < 80; y++)
            ok &= !memcmp(&dev->svga.vram[(OVL_Y + y) * 1024], want[y], 80);
        CHECK(ok);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* The source CLUT, as the XP in-box Direct3D driver uploads a palettized
   texture: LOAD_PALETTE (2Ch) with 256 RGB565 entries, then 0x94 packets
   of 8 bpp indices, GMC 5CCC14F2h (source datatype 5 through
   GMC_SRC_DATATYPE2). The destination is linear, 512 bytes a line. */
#define CLUT_DST     0x02380800 /* DST_PITCH_OFFSET: E0200000h, 512 bytes a line */
#define CLUT_SRC     0x00b80c00 /* E0300000h, 128 bytes a line */
#define GMC_CLUT_HD  0x5ccc14f2 /* the driver's: host data, byte aligned, datatype 5 */
#define GMC_CLUT_MEM 0x5acc14f3 /* the same from memory, both pitch-offsets given */

static uint32_t
clut_entry(unsigned i)
{
    return (i * 0x0123u + 0x8421u) & 0xffffu;
}

static uint16_t
clut_px(int x, int y)
{
    uint16_t v;

    gfx3d_guard_synchronize(dev->lane.guard);
    memcpy(&v, &dev->svga.vram[0x200000 + y * 512 + x * 2], 2);
    return v;
}

static void
clut_tests(void)
{
    static uint32_t load[258];
    const uint8_t   idx[8]  = { 0x00, 0x01, 0x7f, 0xff, 0x10, 0x20, 0x30, 0x40 };
    uint32_t        host[]  = { 0xc0089400, GMC_CLUT_HD, CLUT_DST, 0, 0, (1u << 16) | 2, (2u << 16) | 4, 2, 0, 0 };
    const uint32_t  blit[]  = { 0xc0059b00, GMC_CLUT_MEM, CLUT_SRC, CLUT_DST, (0u << 16) | 0, (10u << 16) | 5,
                                (4u << 16) | 2 };
    const uint32_t  blit8[] = { 0xc0059b00, (GMC_CLUT_MEM & ~0xf00u) | 0x200, CLUT_SRC, CLUT_DST, (0u << 16) | 0,
                                (40u << 16) | 12, (4u << 16) | 2 };
    const uint32_t  gamma[] = { 0xc0079400, GMC_CLUT_HD ^ 0x3000, CLUT_DST, 0, 0, (8u << 16) | 0, (1u << 16) | 1, 1,
                                0x12345678 };
    int             ok;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;

    load[0] = 0xc1002c00;
    load[1] = 2; /* SCALE_DATATYPE: 256 entries */
    for (unsigned i = 0; i < 256; i++)
        load[2 + i] = clut_entry(i);
    cp_put(258, load);
    memcpy(&host[8], idx, 8);
    cp_put(sizeof(host) / 4, host);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    ok = 1;
    for (int i = 0; i < 8; i++)
        ok &= clut_px(2 + (i & 3), 1 + (i >> 2)) == clut_entry(idx[i]);
    CHECK(ok && clut_px(1, 1) == 0 && clut_px(6, 1) == 0 && clut_px(2, 3) == 0);

    /* From memory: a byte a source pixel. */
    memcpy(&dev->svga.vram[0x300000], idx, 4);
    memcpy(&dev->svga.vram[0x300000 + 128], idx + 4, 4);
    cp_put(sizeof(blit) / 4, blit);
    ok = 1;
    for (int i = 0; i < 8; i++)
        ok &= clut_px(10 + (i & 3), 5 + (i >> 2)) == clut_entry(idx[i]);
    CHECK(ok && clut_px(14, 5) == 0);

    /* Onto an 8 bpp pseudocolor destination: the entries are in the
       destination's format (R5xx Acceleration 6.2.2.12), its low byte. */
    cp_put(sizeof(blit8) / 4, blit8);
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (int i = 0; i < 8; i++)
        ok &= dev->svga.vram[0x200000 + (12 + (i >> 2)) * 512 + 40 + (i & 3)] == (clut_entry(idx[i]) & 0xff);
    CHECK(ok && dev->svga.vram[0x200000 + 12 * 512 + 44] == 0);

    /* Datatype 6, a 32 bpp source through the CLUT as a gamma ramp, is
       not drawn. */
    cp_put(sizeof(gamma) / 4, gamma);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end && clut_px(0, 8) == 0);

    /* The registers: SRC_CLUT_DATA steps the address, and so does
       SRC_CLUT_DATA_RD. */
    wr(0x1780, 0x10);
    wr(0x1784, 0x1234);
    wr(0x1784, 0x5678);
    CHECK(rd(0x1780) == 0x12);
    wr(0x1780, 0x0f);
    CHECK(rd(0x1788) == clut_entry(0x0f) && rd(0x1788) == 0x1234 && rd(0x1788) == 0x5678);
    ati_radeon7000_pci_device.close(dev);
}

/* A macro-tiled byte's place as ATI's XP OpenGL driver reads its colour
   buffer back (6.13.3276's atioglxx.dll, its colour address function,
   decompiled): 2 KB tiles of 256 bytes by 8 lines along bands of
   pitch / 256 tiles, and where a band holds an even number of them, the
   tiles of each pair swapped on odd bands, the guide's 16-line
   checkerboard (M6 RRG p. 2-205). */
static uint32_t
icd_macro(uint32_t pitch, uint32_t xb, uint32_t y)
{
    const uint32_t tiles = pitch >> 8;
    uint32_t       tile  = (xb >> 8) + tiles * (y >> 3);

    if (!(tiles & 1) && (y & 8))
        tile ^= 1;
    return (tile << 11) + ((y & 7) << 8) + (xb & 0xff);
}

/* The XP in-box driver's taskbar at 1024x768x32: GDI renders the band
   and sends it as 0x94 color host data, byte aligned (GMC 54CC36F2h),
   to the macro-tiled desktop, 4096 bytes a line. Its GMC leaves
   GMC_DST_CLIPPING clear, so the default scissor applies, not the one a
   SET_SCISSORS (1Eh) round an offscreen icon left just before. */
#define DESK32     0x100000   /* the desktop's video memory offset */
#define DESKTOP32  0x50380400 /* its DST_PITCH_OFFSET: tiled, 4096 bytes a line */
#define GMC_HOST32 0x54cc36f2 /* the driver's: host data, byte aligned, ARGB8888, SRCCOPY */

static uint32_t
desk32(int x, int y)
{
    const uint32_t b = (uint32_t) x * 4;
    uint32_t       v;

    gfx3d_guard_synchronize(dev->lane.guard);
    memcpy(&v, &dev->svga.vram[DESK32 + icd_macro(4096, b, (uint32_t) y)], 4);
    return v;
}

static void
hostdata32_tests(void)
{
    const uint32_t  icon[] = { 0xc0011e00, (0x1e1u << 16) | 0, (0x1eeu << 16) | 0x0c };
    static uint32_t band[8 + 256 * 15];
    int             ok;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;

    cp_put(sizeof(icon) / 4, icon);
    band[0] = 0xc0009400 | ((uint32_t) (sizeof(band) / 4 - 2) << 16);
    band[1] = GMC_HOST32;
    band[2] = DESKTOP32;
    band[3] = 0;
    band[4] = 0;
    band[5] = (738u << 16) | 106;
    band[6] = (15u << 16) | 256;
    band[7] = 256 * 15;
    for (unsigned i = 0; i < 256 * 15; i++)
        band[8 + i] = 0x003168d5 + i;
    cp_put(sizeof(band) / 4, band);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    ok = 1;
    for (int y = 0; y < 15; y++)
        for (int x = 0; x < 256; x += 17)
            ok &= desk32(106 + x, 738 + y) == 0x003168d5 + (uint32_t) (y * 256 + x);
    CHECK(ok && desk32(105, 738) == 0 && desk32(362, 738) == 0 && desk32(106, 753) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* Host data passes through a ring of eight dwords, kept from op to op:
   dword i of an op is slot i mod 8, and an op that HOST_DATA_LAST ends
   short takes the rest from the slots as they stand. ati-tests'
   host_data_256_bit_buffer fixture, video memory dumped from a real
   R100 (host_data.c): a 256-pixel mono row of zeros, a 384-pixel row of
   AAh to EEh ended at the fifth dword, four writes with no op waiting,
   then a 384-pixel row at y 5 of one dword, 55h. 32 bpp, 2560 bytes a
   line, red for set bits and green for clear, LSB first. */
#define HD_SURF 0x0a380000 /* DEFAULT_PITCH_OFFSET: E0000000h, 2560 bytes a line */

static int
hostdata_row_is(int y, const uint32_t *words)
{
    int ok = 1;

    for (int x = 0; x < 384; x++)
        ok &= vram32((uint32_t) (y * 2560 + x * 4)) == (((words[x / 32] >> (x & 31)) & 1) ? 0x00ff0000 : 0x0000ff00);
    return ok && vram32((uint32_t) (y * 2560 + 384 * 4)) == 0;
}

static void
hostdata_ring_tests(void)
{
    static const uint32_t row0[12] = { 0xaaaaaaaa, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd, 0xeeeeeeee, 0, 0, 0,
                                       0xaaaaaaaa, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd };
    static const uint32_t row5[12] = { 0x55555555, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd, 0xeeeeeeee, 0, 0, 0,
                                       0x55555555, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd };

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    memset(dev->svga.vram, 0, 8 * 2560);
    wr(0x15d8, 0x00ff0000); /* DP_SRC_FRGD_CLR */
    wr(0x15dc, 0x0000ff00); /* DP_SRC_BKGD_CLR */
    wr(0x16e0, HD_SURF);
    wr(0x16e8, 0x1fff1fff);
    wr(0x16cc, 0xffffffff);
    wr(0x146c, 0x03cc46f0); /* defaults, no brush, 32 bpp, mono, LSB first, SRCCOPY, host data */
    wr(0x1438, 0);
    wr(0x143c, (1u << 16) | 256);
    for (uint32_t i = 0; i < 8; i++)
        wr(0x17c0 + i * 4, 0);
    wr(0x1438, 0);
    wr(0x143c, (1u << 16) | 384);
    for (uint32_t i = 0; i < 4; i++)
        wr(0x17c0 + i * 4, row0[i]);
    wr(0x17e0, 0xeeeeeeee);
    for (uint32_t i = 0; i < 4; i++)
        wr(0x17c0 + i * 4, 0xffffffff); /* no op waiting */
    wr(0x1438, 5u << 16);
    wr(0x143c, (1u << 16) | 384);
    wr(0x17e0, 0x55555555);
    gfx3d_guard_synchronize(dev->lane.guard);
    CHECK(hostdata_row_is(0, row0));
    CHECK(hostdata_row_is(5, row5));
    CHECK(vram32(2560) == 0 && vram32(4 * 2560) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* Under DP_CNTL DST_Y_DIR 0 a host-data op's first row lands on DST_Y and
   the rows after it go up the screen, cut by the scissor as ever: the
   host_data_ltr_btt fixtures of Chad Jablonski's ati-tests (GPL-2.0-or-
   later; host_data.c do_clipping, video memory dumped from real cards,
   the set its Rage 128 and R100 tests share), each the top-to-bottom
   picture upside down. Their 32x32 box, ati-tests' mono_box_word, one
   dword a row, LSB first, from DST_Y_X (41, 10): whole (no_clip) and
   with 3 pixels cut from each side (clip_all). An 8-pixel-wide box, four
   rows a dword, has the engine draw several rows at once. 32 bpp, 2560
   bytes a line, as the fixtures' 640x480 screen. */
#define BTT_FG 0x00cc3355 /* the fixtures' DP_SRC_FRGD_CLR */
#define BTT_BG 0x0055cc33 /* and DP_SRC_BKGD_CLR */

/* Whether the 64x64 corner of the screen holds row r of a w-wide box's
   bits on line y0 - r, inside the scissor (l, t) to (r, b) exclusive, and
   0 everywhere else. */
static int
hostdata_up_is(int x0, int y0, int w, int h, const uint32_t *bits, int l, int t, int rt, int b)
{
    int ok = 1;

    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            const int row  = y0 - y;
            uint32_t  want = 0;

            if ((x >= x0) && (x < x0 + w) && (row >= 0) && (row < h) && (x >= l) && (x < rt) && (y >= t) && (y < b)) {
                const uint32_t k = (uint32_t) (row * w + x - x0);

                want = ((bits[k >> 5] >> (k & 31)) & 1) ? BTT_FG : BTT_BG;
            }
            ok &= vram32((uint32_t) (y * 2560 + x * 4)) == want;
        }
    return ok;
}

static void
hostdata_btt_tests(void)
{
    static const uint32_t box[32] = {
        0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xf000000f, 0xf000000f, 0xf000000f, 0xf000000f,
        0xf0f0010f, 0xf0f0030f, 0xf0f0070f, 0xf0f00f0f, 0xf0001f0f, 0xf0003f0f, 0xf0007f0f, 0xf000ff0f,
        0xf001ff0f, 0xf003ff0f, 0xf007ff0f, 0xf00fff0f, 0xf01fff0f, 0xf03fff0f, 0xf07fff0f, 0xf0ffff0f,
        0xf000000f, 0xf000000f, 0xf000000f, 0xf000000f, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff
    };
    static const uint32_t narrow[2] = { 0x0f070301, 0xff7f3f1f };
    static const struct {
        int             x, y, w, h; /* DST_X, DST_Y: the first row's line */
        int             l, t, r, b; /* SC_TOP_LEFT, SC_BOTTOM_RIGHT */
        const uint32_t *bits;
    } cases[] = {
        { 10, 41, 32, 32, 10, 10, 42,     42,     box    }, /* no_clip */
        { 10, 41, 32, 32, 13, 13, 39,     39,     box    }, /* clip_all */
        { 20, 50, 8,  8,  0,  0,  0x1fff, 0x1fff, narrow }
    };

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(0x15d8, BTT_FG);
    wr(0x15dc, BTT_BG);
    wr(0x16e0, HD_SURF);
    wr(0x16e8, 0x1fff1fff);
    wr(0x16cc, 0xffffffff);
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const uint32_t n = (uint32_t) (cases[c].w * cases[c].h + 31) / 32;

        memset(dev->svga.vram, 0, 64 * 2560);
        wr(0x146c, 0x03cc46f8); /* defaults but the scissor, no brush, 32 bpp, mono, LSB first, SRCCOPY, host data */
        wr(0x16c0, 1);          /* left to right, bottom to top: after the GMC, whose write sets both */
        wr(0x16ec, ((uint32_t) cases[c].t << 16) | (uint32_t) cases[c].l);
        wr(0x16f0, ((uint32_t) cases[c].b << 16) | (uint32_t) cases[c].r);
        wr(0x1438, ((uint32_t) cases[c].y << 16) | (uint32_t) cases[c].x);
        wr(0x143c, ((uint32_t) cases[c].h << 16) | (uint32_t) cases[c].w);
        for (uint32_t i = 0; i + 1 < n; i++)
            wr(0x17c0 + (i & 7) * 4, cases[c].bits[i]);
        wr(0x17e0, cases[c].bits[n - 1]);
        gfx3d_guard_synchronize(dev->lane.guard);
        CHECK(hostdata_up_is(cases[c].x, cases[c].y, cases[c].w, cases[c].h, cases[c].bits,
                             cases[c].l, cases[c].t, cases[c].r, cases[c].b));
    }
    ati_radeon7000_pci_device.close(dev);
}

/* RBBM_GUICNTL HOST_DATA_SWAP [1:0] swaps each dword written to the
   host-data registers: 0AABBCCDDh becomes 0BBAADDCCh under 1, 0DDCCBBAAh
   under 2 and 0CCDDAABBh under 3 (M6 RRG p. 2-81). A 32 bpp colour row of
   one dword per mode, linear, 2560 bytes a line. */
static void
hostdata_swap_tests(void)
{
    static const uint32_t want[4] = { 0xaabbccdd, 0xbbaaddcc, 0xddccbbaa, 0xccddaabb };

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(0x16e0, HD_SURF);
    wr(0x16e8, 0x1fff1fff);
    wr(0x16cc, 0xffffffff);
    wr(0x146c, 0x03cc36f0); /* defaults, no brush, 32 bpp, colour source, SRCCOPY, host data */
    for (uint32_t m = 0; m < 4; m++) {
        wr(0x172c, m);
        wr(0x1438, m << 16);
        wr(0x143c, (1u << 16) | 1);
        wr(0x17e0, 0xaabbccdd);
    }
    wr(0x172c, 0);
    gfx3d_guard_synchronize(dev->lane.guard);
    for (uint32_t m = 0; m < 4; m++)
        CHECK(vram32(m * 2560) == want[m]);
    ati_radeon7000_pci_device.close(dev);
}

/* DP_SRC_ENDIAN and DP_DST_ENDIAN [1:0] swap each memory dword the 2D
   engine reads from the source or writes to the destination, the four
   swaps of HOST_DATA_SWAP (M6 RRG p. 2-113): a 32 bpp copy of the RRG's
   example dword through each swap of the source, then of the
   destination; and two 16 bpp pixels at x = 1 under the half-dword swap,
   which land at x = 0 and 3. Linear, 1024 bytes a line, the source at
   E0008000h. */
static void
endian_tests(void)
{
    static const uint32_t want[4] = { 0xaabbccdd, 0xbbaaddcc, 0xddccbbaa, 0xccddaabb };
    uint16_t              px[4];

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    memset(dev->svga.vram, 0, 64 * 1024);
    for (int x = 0; x < 4; x++)
        memcpy(&dev->svga.vram[0x8000 + x * 4], &want[0], 4);
    wr(0x16e8, 0x1fff1fff);
    wr(0x146c, (GMC_COPY & ~0xf00u) | 0x600);
    wr(0x1428, 0x04380020); /* SRC_PITCH_OFFSET: E0008000h, 1024 bytes a line */
    wr(0x142c, LINEAR);
    for (uint32_t i = 0; i < 8; i++) {
        wr(0x15d4, (i < 4) ? i : 0);     /* DP_SRC_ENDIAN */
        wr(0x15d0, (i < 4) ? 0 : i - 4); /* DP_DST_ENDIAN */
        wr(0x1434, 0);
        wr(0x1438, i << 16);
        wr(0x143c, (1u << 16) | 4);
    }
    gfx3d_guard_synchronize(dev->lane.guard);
    for (uint32_t i = 0; i < 8; i++)
        CHECK(vram32(i * 1024) == want[i & 3] && vram32(i * 1024 + 12) == want[i & 3] && vram32(i * 1024 + 16) == 0);
    CHECK(vram32(0x8000) == want[0]);

    wr(0x15d4, 0);
    wr(0x15d0, 3);
    wr(0x146c, (GMC_FILL & ~0xf00u) | 0x400);
    wr(0x147c, 0x1234);
    wr(0x16e0, LINEAR);
    wr(0x1438, (10u << 16) | 1);
    wr(0x143c, (1u << 16) | 2);
    gfx3d_guard_synchronize(dev->lane.guard);
    memcpy(px, &dev->svga.vram[10 * 1024], 8);
    CHECK(px[0] == 0x1234 && px[1] == 0 && px[2] == 0 && px[3] == 0x1234);
    ati_radeon7000_pci_device.close(dev);
}

/* DST_HEIGHT_WIDTH_8 (158Ch) starts a register op of width [23:16] and
   height [31:24] at DST_X and DST_Y (M6 RRG p. 2-109; RAGE 128 VR/GL
   Register Reference Manual p. 7-5): a 9x5 solid fill at (3, 2), 8 bpp,
   linear, 1024 bytes a line. */
static void
height_width_8_tests(void)
{
    int ok = 1;

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    memset(dev->svga.vram, 0, 8 * 1024);
    wr(0x146c, GMC_FILL);
    wr(0x147c, 0x5a); /* DP_BRUSH_FRGD_CLR */
    wr(0x16e0, LINEAR);
    wr(0x16e8, 0x1fff1fff);
    wr(0x1438, (2u << 16) | 3);
    wr(0x158c, (5u << 24) | (9u << 16));
    gfx3d_guard_synchronize(dev->lane.guard);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 16; x++)
            ok &= dev->svga.vram[y * 1024 + x] == ((x >= 3 && x < 12 && y >= 2 && y < 7) ? 0x5a : 0);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* DST_LINE_START, DST_LINE_END and DST_LINE_PATCOUNT (M6 RRG pp. 2-114,
   2-115): a START write latches the start and clears the pattern
   counter; an END write draws from the start to the end, which it leaves
   out (the DDX draws it apart unless OMIT_LAST), and moves the start to
   the end. PATCOUNT written after START is where a 32x1 pattern starts,
   as the DDX's dashed lines write it; a chained END takes the count on
   (modelled). 8 bpp, linear, 1024 bytes a line. */
#define DST_LINE_START    0x1600
#define DST_LINE_END      0x1604
#define DST_LINE_PATCOUNT 0x1608

static uint32_t
yx(int x, int y)
{
    return ((uint32_t) y << 16) | (uint32_t) x;
}

static void
dst_line_tests(void)
{
    int ok = 1;

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    memset(dev->svga.vram, 0, 32 * 1024);
    wr(0x146c, GMC_FILL);
    wr(0x147c, 0x5a); /* DP_BRUSH_FRGD_CLR */
    wr(0x16e0, LINEAR);
    wr(0x16e8, 0x1fff1fff);
    wr(DST_LINE_PATCOUNT, 5);
    CHECK(rd(DST_LINE_PATCOUNT) == 5);
    wr(DST_LINE_START, yx(2, 2));
    CHECK(rd(DST_LINE_PATCOUNT) == 0);
    wr(DST_LINE_END, yx(12, 2));
    wr(DST_LINE_END, yx(12, 10));
    CHECK(rd(DST_LINE_START) == yx(12, 10));
    wr(DST_LINE_START, yx(3, 14));
    wr(DST_LINE_END, yx(11, 22));
    CHECK(rd(DST_LINE_START) == yx(11, 22) && rd(DST_LINE_END) == yx(11, 22));
    CHECK(rd(DST_LINE_PATCOUNT) == 8); /* a solid line counts too */
    gfx3d_guard_synchronize(dev->lane.guard);
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 16; x++) {
            int on = ((y == 2) && (x >= 2) && (x <= 12)) || ((x == 12) && (y >= 2) && (y < 10))
                || ((x - 3 == y - 14) && (x >= 3) && (x < 11));

            ok &= dev->svga.vram[y * 1024 + x] == (on ? 0x5a : 0);
        }
    CHECK(ok);

    /* The DDX's dashed line: brush 7, bits LSB first, the pattern
       0011b repeated, from count 1; the second segment goes on from 8. */
    wr(0x146c, (GMC_FILL & ~0xf0u) | 0x70 | 0x4000);
    wr(0x1480, 0x33333333); /* BRUSH_DATA0 */
    wr(DST_LINE_START, yx(0, 30));
    wr(DST_LINE_PATCOUNT, 1);
    wr(DST_LINE_END, yx(7, 30));
    wr(DST_LINE_END, yx(16, 30));
    CHECK(rd(DST_LINE_PATCOUNT) == 17);
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (int x = 0; x < 20; x++)
        ok &= dev->svga.vram[30 * 1024 + x] == (((x < 16) && (((x + 1) & 3) < 2)) ? 0x5a : 0);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* DP_CNTL [4:3] is DST_TILE (M6 RRG p. 2-117; DDX DP_DST_TILE_*): each
   write sets the other, and a fill after DP_CNTL 0Bh is macro tiled and
   leaves DST_X where it was, with no Rage 128 position advance. 8 bpp,
   1024 bytes a line, 256-byte by 8-line tiles in pairs (icd_macro). */
static void
dp_cntl_tile_tests(void)
{
    int ok = 1;

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    memset(dev->svga.vram, 0, 32 * 1024);
    wr(0x1700, 3); /* DST_TILE */
    CHECK((rd(0x16c0) & 0x18) == 0x18);
    wr(0x146c, GMC_FILL | 2);
    wr(0x147c, 0x5a);
    wr(0x142c, LINEAR); /* DST_PITCH_OFFSET, linear */
    wr(0x16c0, 0x0b);
    CHECK(rd(0x1700) == 1 && (rd(0x142c) >> 30) == 1 && (rd(0x16c0) & 0x1f) == 0x0b);
    wr(0x16e8, 0x1fff1fff);
    wr(0x1438, (5u << 16) | 60);
    wr(0x143c, (6u << 16) | 10);
    gfx3d_guard_synchronize(dev->lane.guard);
    for (int y = 0; y < 16; y++)
        for (int x = 56; x < 74; x++)
            ok &= dev->svga.vram[icd_macro(1024, (uint32_t) x, (uint32_t) y)]
                == ((x >= 60 && x < 70 && y >= 5 && y < 11) ? 0x5a : 0);
    CHECK(ok && dev->svga.vram[5 * 1024 + 60] == 0);
    CHECK(rd(0x141c) == 60); /* DST_X */
    ati_radeon7000_pci_device.close(dev);
}

/* Brush type 14, "solid color for lines (use frgd)" (M6 RRG p. 2-94),
   carries one foreground dword in a packet, as 13 does (AMD R5xx
   Acceleration 6.2.2, BRUSH_TYPE): a PAINT_MULTI with it fills. 8 bpp,
   linear, 1024 bytes a line. */
static void
brush_14_tests(void)
{
    const uint32_t paint[] = { 0x00000000 | (0x16e0 >> 2), LINEAR, 0x00000000 | (0x16e8 >> 2), 0x1fff1fff,
                               0xc0039a00, (GMC_FILL & ~0xf0u) | 0xe0, 0x5a, (3u << 16) | 2, (5u << 16) | 4 };
    int            ok      = 1;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    memset(dev->svga.vram, 0, 8 * 1024);
    cp_put(sizeof(paint) / 4, paint);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    gfx3d_guard_synchronize(dev->lane.guard);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 12; x++)
            ok &= dev->svga.vram[y * 1024 + x] == ((x >= 3 && x < 8 && y >= 2 && y < 6) ? 0x5a : 0);
    CHECK(ok && rd(0x147c) == 0x5a);
    ati_radeon7000_pci_device.close(dev);
}

/* The 8x8 mono brush takes its leftmost pixel from bit 0 of each row on
   the R100 and RV100 with GMC [14] clear: ATI's XP 2D driver (6.13.3276
   ati2dvag) draws it so and bit-reverses GDI's rows for them, and the
   DDX flags the bits LSB first before the RV200 (RADEONAccelInit). With
   the bit set, bit 0 too (M6 RRG p. 2-94). Row r holds r + 1 pixels from
   the leftmost; a register fill of 16x16, 8 bpp, 1024 bytes a line. */
static void
brush_8x8_order_tests(void)
{
    for (uint32_t lsb = 0; lsb < 2; lsb++) {
        int ok = 1;

        open_decoded(NULL);
        wr(RADEON_MC_FB_LOCATION, FB_LOC);
        memset(dev->svga.vram, 0, 32 * 1024);
        wr(0x16e0, LINEAR);
        wr(0x16e8, 0x1fff1fff);
        wr(0x16c0, 3); /* DP_CNTL: left to right, top to bottom */
        wr(0x146c, (GMC_FILL & ~0xf0u) | (lsb << 14));
        wr(0x1478, 0x11); /* DP_BRUSH_BKGD_CLR */
        wr(0x147c, 0x5a);
        wr(0x1480, 0x0f070301); /* BRUSH_DATA0, rows 0-3 */
        wr(0x1484, 0xff7f3f1f); /* BRUSH_DATA1, rows 4-7 */
        wr(0x1438, 0);
        wr(0x143c, (16u << 16) | 16);
        gfx3d_guard_synchronize(dev->lane.guard);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                ok &= dev->svga.vram[y * 1024 + x] == (((x & 7) <= (y & 7)) ? 0x5a : 0x11);
        CHECK(ok);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* A DP_GUI_MASTER_CNTL write sets DP_CNTL DST_X_DIR [0], DST_Y_DIR [1]
   and POLY_LINE [15] and leaves its other bits (M6 RRG: DP_CNTL, p.
   2-116, DST_Y_DIR; RAGE 128 VR/GL RRG: DP_CNTL, pp. 7-33-7-34, all
   three). Catalyst 6.2's packets rely on it: it never writes DP_CNTL. */
static void
gmc_dp_cntl_tests(void)
{
    open_decoded(NULL);
    wr(0x16c0, 0x20); /* DST_LAST_PEL only */
    CHECK(rd(0x16c0) == 0x20);
    wr(0x146c, GMC_FILL);
    CHECK(rd(0x16c0) == 0x8023);
    ati_radeon7000_pci_device.close(dev);
}

/* A 9Bh BITBLT_MULTI carries no direction: ATI's XP 2D driver (6.13.3276
   ati2dvag, sub_18CBA and sub_114B0) writes DP_CNTL 3 once and sends
   every copy as top-left rects whatever its overlap, so a packet copy
   reads its source as memory held it before the rect. A 32x32 box moved
   16 pixels right and down, against the walk, comes out whole. 8 bpp,
   linear, 1024 bytes a line. */
static void
packet_overlap_blit_tests(void)
{
    const uint32_t copy[] = { 0xc0059b00, GMC_COPY, LINEAR, LINEAR, OVL_Y, (16u << 16) | (OVL_Y + 16),
                              (32u << 16) | 32 };
    static uint8_t want[48][48];
    int            ok = 1;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(0x16e8, 0x1fff1fff);
    wr(0x16c0, 3);
    memset(want, 0, sizeof(want));
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++)
            want[y][x] = (uint8_t) (x * 7 + y * 13 + 1);
    for (int y = 0; y < 48; y++)
        memcpy(&dev->svga.vram[(OVL_Y + y) * 1024], want[y], 48);
    for (int y = 31; y >= 0; y--)
        for (int x = 31; x >= 0; x--)
            want[16 + y][16 + x] = want[y][x];
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    cp_put(sizeof(copy) / 4, copy);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    gfx3d_guard_synchronize(dev->lane.guard);
    for (int y = 0; y < 48; y++)
        ok &= !memcmp(&dev->svga.vram[(OVL_Y + y) * 1024], want[y], 48);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* A 9Ah PAINT_MULTI with GMC_LD_BRUSH_Y_X [31] loads BRUSH_Y_X from the
   dword after the brush data, and its x [4:0] and y [12:8] are added to
   the screen position before the mod 8. ATI's XP 2D driver (6.13.3276
   ati2dvag, sub_1BF50 and sub_114B0) sends 8 - (origin & 7) in each,
   which puts the brush's pixel (0, 0) on GDI's origin; for origin (0, 0)
   that is 0808h, which acts as 0. The brush is a diagonal, row r holding
   pixel r; a 16x16 fill, 8 bpp, linear, 1024 bytes a line. */
static void
brush_origin_tests(void)
{
    static const int org[2][2] = {
        { 3, 5 },
        { 0, 0 }
    };

    for (unsigned c = 0; c < 2; c++) {
        const uint32_t yx      = (uint32_t) (8 - org[c][0]) | ((uint32_t) (8 - org[c][1]) << 8);
        const uint32_t paint[] = { 0x00000000 | (0x16e0 >> 2), LINEAR, 0x00000000 | (0x16e8 >> 2), 0x1fff1fff,
                                   0xc0079a00, (GMC_FILL & ~0xf0u) | 0x80000000u, 0x11, 0x5a, 0x08040201,
                                   0x80402010, yx, 0, (16u << 16) | 16 };
        int            ok      = 1;

        open_decoded(NULL);
        harness_ram_alloc();
        cp_setup();
        wr(RADEON_CP_CSQ_CNTL, CP_ON);
        ring_end = 0;
        memset(dev->svga.vram, 0, 16 * 1024);
        cp_put(sizeof(paint) / 4, paint);
        CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
        gfx3d_guard_synchronize(dev->lane.guard);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                ok &= dev->svga.vram[y * 1024 + x] == ((((x - org[c][0]) & 7) == ((y - org[c][1]) & 7)) ? 0x5a : 0x11);
        CHECK(ok && rd(0x1474) == yx);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* 95h POLYLINE joins each point to the next, with no closing segment.
   DP_CNTL DST_LAST_PEL 0 leaves each segment's last pixel out, so a
   joint is drawn once, by the segment it starts, and the end not at all;
   1 draws the end (RAGE 128 VR/GL RRG: DP_CNTL, p. 7-33). Catalyst 6.2
   and ATI's XP 2D driver (6.13.3276 ati2dvag, sub_1DD4E) send it. Under
   XOR a joint drawn twice would vanish. With the GMC's POLY_LINE the
   32x1 pattern's pointer runs on from segment to segment and is left in
   BRUSH_Y_X [20:16] (SDK: Table F-1, p. F-16). 8 bpp, linear, 1024
   bytes a line. */
static void
polyline_tests(void)
{
    const uint32_t patinv = (GMC_FILL & ~0x00ff0000u) | 0x005a0000u;  /* PATINVERT */
    const uint32_t dash   = (GMC_FILL & ~0xf0u) | 0x70 | 0x80000000u; /* brush 7, BRUSH_Y_X given */
    const uint32_t pkt[]  = { 0x00000000 | (0x16e0 >> 2), LINEAR, 0x00000000 | (0x16e8 >> 2), 0x1fff1fff,
                              0xc0049500, patinv, 0x5a, yx(2, 2), yx(10, 2), yx(10, 8),
                              0x00000000 | (0x16c0 >> 2), 0x23,
                              0xc0039500, GMC_FILL, 0x5a, yx(2, 12), yx(10, 12),
                              0x00000000 | (0x16c0 >> 2), 0x03,
                              0xc0079500, dash, 0x5a, 0x00ff00ff, 0, yx(0, 20), yx(8, 20), yx(16, 20), yx(16, 26) };
    int            ok     = 1;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    memset(dev->svga.vram, 0, 32 * 1024);
    cp_put(sizeof(pkt) / 4, pkt);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    gfx3d_guard_synchronize(dev->lane.guard);
    for (int y = 0; y < 28; y++)
        for (int x = 0; x < 20; x++) {
            int on = ((y == 2) && (x >= 2) && (x < 10)) || ((x == 10) && (y >= 2) && (y < 8))
                || ((y == 12) && (x >= 2) && (x <= 10))
                || ((y == 20) && (x < 8)) || ((x == 16) && (y >= 20) && (y < 26));

            ok &= dev->svga.vram[y * 1024 + x] == (on ? 0x5a : 0);
        }
    CHECK(ok);
    CHECK(rd(0x1474) == (22u << 16));
    ati_radeon7000_pci_device.close(dev);
}

/* RB2D_DSTCACHE_MODE (3428h) reads 300h after POST on an RV100
   (radeontool dump, Launchpad bug 272991; the video BIOS does not write
   it, so it is the reset value) and keeps the 0 radeonfb writes. */
static void
dstcache_mode_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(0x3428) == 0x300);
    wr(0x3428, 0);
    CHECK(rd(0x3428) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* DSTCACHE_CTLSTAT (1714h) and RB2D_DSTCACHE_CTLSTAT (342Ch): Fh flushes
   and frees the 2D destination cache and DC_BUSY [31] reads 1 until that
   is done, which radeonfb polls (DDX radeon_reg.h; Linux radeonfb
   radeon_engine_flush). The model keeps no cache: both read 0, DC_BUSY
   clear, after a write of 8000000Fh. */
static void
dstcache_ctlstat_tests(void)
{
    open_decoded(NULL);
    wr(0x1714, 0x8000000f);
    wr(0x342c, 0x8000000f);
    CHECK(rd(0x1714) == 0);
    CHECK(rd(0x342c) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* RB3D_DSTCACHE_CTLSTAT (325Ch) and RB3D_ZCACHE_CTLSTAT (3254h) as Linux
   flushes the 3D caches from the ring, DC_FLUSH_ALL Fh then ZC_FLUSH_ALL 5
   (r100_fence_ring_emit), and as its idle wait and the DDX poll DC_BUSY
   and ZC_BUSY [31] (radeon_reg.h). The UMS DRM's pixel cache flush reads
   the first, ORs in FLUSH_ALL and polls DC_BUSY until clear; its CP start
   and idle write ZCACHE_CTLSTAT 05h (Linux radeon_cp.c,
   radeon_do_pixcache_flush, radeon_do_cp_start, radeon_do_cp_idle). The
   model keeps neither cache: both read 0 after a write, by the ring or
   the CPU, busy clear on both boards, so a poll ends at its first read. */
static void
threed_cache_ctlstat_tests(void)
{
    const uint32_t  flush[] = { R3D_RB3D_DSTCACHE_CTLSTAT >> 2, 0x0000000f, R3D_RB3D_ZCACHE_CTLSTAT >> 2, 0x00000005 };
    const device_t *cards[] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    cp_put(sizeof(flush) / 4, flush);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    CHECK(rd(R3D_RB3D_DSTCACHE_CTLSTAT) == 0 && rd(R3D_RB3D_ZCACHE_CTLSTAT) == 0);
    wr(R3D_RB3D_DSTCACHE_CTLSTAT, 0x8000000f);
    wr(R3D_RB3D_ZCACHE_CTLSTAT, 0x80000005);
    CHECK(rd(R3D_RB3D_DSTCACHE_CTLSTAT) == 0 && rd(R3D_RB3D_ZCACHE_CTLSTAT) == 0);
    ati_radeon7000_pci_device.close(dev);

    for (unsigned c = 0; c < 2; c++) {
        open_decoded_card(cards[c], NULL);
        wr(R3D_RB3D_DSTCACHE_CTLSTAT, rd(R3D_RB3D_DSTCACHE_CTLSTAT) | 0xf);
        CHECK(rd(R3D_RB3D_DSTCACHE_CTLSTAT) == 0);
        wr(R3D_RB3D_ZCACHE_CTLSTAT, 0x80000005);
        CHECK(rd(R3D_RB3D_ZCACHE_CTLSTAT) == 0);
        cards[c]->close(dev);
    }
}

/* DP_DATATYPE [29] HOST_BIG_ENDIAN_EN reverses the bytes of each 32 bpp
   host-data pixel and swaps those of each 16 bpp one (RAGE 128 VR/GL
   Register Reference Manual: DP_DATATYPE, p. 7-36), and leaves 8 bpp
   pixels as written. One dword at each depth, linear, 2560 bytes a
   line. */
static void
host_big_endian_tests(void)
{
    static const struct {
        uint32_t gmc, pixels, want;
    } depth[3] = {
        { 0x03cc36f0, 1, 0xddccbbaa }, /* 32 bpp */
        { 0x03cc34f0, 2, 0xbbaaddcc }, /* 16 bpp */
        { 0x03cc32f0, 4, 0xaabbccdd }  /* 8 bpp */
    };

    open_decoded(NULL);
    wr(RADEON_MC_FB_LOCATION, FB_LOC);
    wr(0x16e0, HD_SURF);
    wr(0x16e8, 0x1fff1fff);
    wr(0x16cc, 0xffffffff);
    for (uint32_t d = 0; d < 3; d++) {
        wr(0x146c, depth[d].gmc);
        wr(0x16c4, rd(0x16c4) | (1u << 29));
        wr(0x1438, d << 16);
        wr(0x143c, (1u << 16) | depth[d].pixels);
        wr(0x17e0, 0xaabbccdd);
    }
    gfx3d_guard_synchronize(dev->lane.guard);
    for (uint32_t d = 0; d < 3; d++)
        CHECK(vram32(d * 2560) == depth[d].want);
    ati_radeon7000_pci_device.close(dev);
}

/* SMALLTEXT (93h) as the micro engine build the driver loaded lays a
   glyph out (vid_ati_radeon_cp.c): GMC 73CC12FAh, an 8 bpp surface 256
   bytes wide at 135000h, a scissor, the colour, the baseline, then per
   glyph its header and rows: two copies of the drivers' boot-time 8x7
   cross (traces), 10 pixels apart, ascent 9 over the baseline at y 12.
   Catalyst 6.2 on the 7000 sends one header, as the Rage 128 does, and
   a build the model does not know is read so; ATI 4.13.7189 on the 7200
   sends two, the second the first with its low bytes swapped. */
static const radeon_ucode_build_t two_glyph_headers = { .name = "two glyph headers", .glyph_headers = 2 };

/* The string drawn: both crosses and nothing round them. */
static int
smalltext_drawn(const uint32_t *text, uint32_t dwords)
{
    static const uint8_t rows[7] = { 0xc3, 0x66, 0x3c, 0x18, 0x3c, 0x66, 0xc3 };
    uint8_t             *vram    = dev->svga.vram + 0x135000;
    int                  ok;

    memset(vram, 0, 16 * 256);
    cp_put(dwords, text);
    ok = rd(RADEON_CP_RB_RPTR) == ring_end;
    for (int g = 0; g < 2; g++)
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 8; x++)
                ok &= vram[(3 + y) * 256 + 11 + g * 10 + x] == (((rows[y] << x) & 0x80) ? 0xfc : 0x00);
    return ok && (vram[2 * 256 + 11] == 0) && (vram[10 * 256 + 11] == 0) && (vram[3 * 256 + 29] == 0);
}

static void
smalltext_tests(void)
{
    static const uint32_t one[] = { 0xc00b9300, 0x73cc12fa, 0x013804d4, 0x00000000, 0x00100040, 0xffff00fc, 0x000c000a,
                                    0x07080901, 0x183c66c3, 0x00c3663c,
                                    0x0708090a, 0x183c66c3, 0x00c3663c };
    static const uint32_t two[] = { 0xc00d9300, 0x73cc12fa, 0x013804d4, 0x00000000, 0x00100040, 0xffff00fc, 0x000c000a,
                                    0x07080901, 0x07080109, 0x183c66c3, 0x00c3663c,
                                    0x0708090a, 0x07080a09, 0x183c66c3, 0x00c3663c };

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    CHECK(radeon_cp_ucode_build(dev)->glyph_headers == 1);
    CHECK(smalltext_drawn(one, sizeof(one) / 4));
    dev->cp.build = &two_glyph_headers;
    CHECK(smalltext_drawn(two, sizeof(two) / 4));
    /* A write of the RAM drops the build: this RAM holds none known. */
    wr(RADEON_CP_ME_RAM_ADDR, 0);
    wr(RADEON_CP_ME_RAM_DATAL, 0);
    CHECK(radeon_cp_ucode_build(dev)->glyph_headers == 1);
    ati_radeon7000_pci_device.close(dev);
}

/* The MPEG-2 engine through packet 31h, as ATI's DirectX VA driver for
   the R100 sends it (ati2dvag.dll 6.13.3276): its prefix and frame
   preamble as type-0 writes, one packet a macroblock with every block
   ended by a code-0 record, and the trailer. Its surfaces are offsets from
   the base at 19E4h. The luma pitch, 704, written >> 4 to DST_PITCH, has
   low bits the R100's DST_PITCH drops; RB3D_COLORPITCH holds the base
   pitch, 352. */
#define MPEG_PITCH 704
#define MPEG_Y     0x100000 /* the picture's planes, from the base */
#define MPEG_U     (MPEG_Y + MPEG_PITCH * 64)
#define MPEG_V     (MPEG_U + MPEG_PITCH / 2 * 32)
#define MPEG_REF   0x200000    /* a reference picture's */
#define MPEG_8X8   0x20000000u /* MC_START_CNTL's geometry; 16x16 is C0000000h */
#define MPEG_PRED  0x02000000u /* ALPHA_EN: prediction plus residual */

static uint32_t mpeg_n;
static uint32_t mpeg_buf[256];

static void
mpeg_reg(uint32_t reg, uint32_t val)
{
    mpeg_buf[mpeg_n++] = reg >> 2;
    mpeg_buf[mpeg_n++] = val;
}

/* The six blocks' records: a DC of dc[i] in block i, none for 0, each run
   word scrambled under the key when it is on, which steps once a block. */
static void
mpeg_blocks(const int dc[6], int scrambled, uint32_t *key)
{
    for (int b = 0; b < 6; b++) {
        if (dc[b]) {
            const uint32_t level = ((uint32_t) dc[b] << 16) | ((uint32_t) dc[b] & 0xffff);

            mpeg_buf[mpeg_n++] = 1;
            mpeg_buf[mpeg_n++] = 0x003f3f3fu ^ (scrambled ? (*key & 0x7f7f7f7fu) : 0); /* run 0, then padding */
            mpeg_buf[mpeg_n++] = level;
            mpeg_buf[mpeg_n++] = level;
        }
        mpeg_buf[mpeg_n++] = 0;
        if (scrambled)
            *key = ati_mia_step(*key);
    }
}

static void
mpeg_header(uint32_t at)
{
    mpeg_buf[at] = 0xc0003100u | ((mpeg_n - at - 2) << 16);
}

/* An intra macroblock's packet at (x, y) under the mode word, up to its
   blocks: the luma 16x16, U and V 8x8 each. Returns where its header
   goes. */
static uint32_t
mpeg_intra_open(unsigned x, unsigned y, uint32_t mode)
{
    const uint32_t at = mpeg_n;

    mpeg_n += 1;
    mpeg_buf[mpeg_n++] = mode;
    mpeg_buf[mpeg_n++] = 7;
    mpeg_buf[mpeg_n++] = y | (x << 16) | (1u << 30);
    mpeg_buf[mpeg_n++] = MPEG_Y | 0xc0000000u;
    mpeg_buf[mpeg_n++] = 7;
    mpeg_buf[mpeg_n++] = (y / 2) | ((x / 2) << 16);
    mpeg_buf[mpeg_n++] = MPEG_U | MPEG_8X8;
    mpeg_buf[mpeg_n++] = 3;
    mpeg_buf[mpeg_n++] = MPEG_V | MPEG_8X8;
    return at;
}

/* An intra macroblock at (x, y), a DC a block. */
static void
mpeg_intra(unsigned x, unsigned y, const int dc[6], int scrambled, uint32_t *key)
{
    const uint32_t at = mpeg_intra_open(x, y, scrambled ? 0x420 : 0x20);

    mpeg_blocks(dc, scrambled, key);
    mpeg_header(at);
}

/* An inter macroblock at (x, y), copied from the reference at the same
   place: code 6 for luma then U, code 3 for V, all six blocks empty. */
static void
mpeg_inter(unsigned x, unsigned y)
{
    static const int none[6] = { 0 };
    const uint32_t   at      = mpeg_n;

    mpeg_n += 1;
    mpeg_buf[mpeg_n++] = 0;
    mpeg_buf[mpeg_n++] = 6;
    mpeg_buf[mpeg_n++] = 0x50000000u | ((2 * y) << 16) | (2 * x); /* IDCT_EN, pitch x2, half pels */
    mpeg_buf[mpeg_n++] = y | (x << 16) | (1u << 30);
    mpeg_buf[mpeg_n++] = MPEG_PRED | 0xc0000000u | MPEG_Y; /* slot 0: the reference's Y */
    mpeg_buf[mpeg_n++] = 0x10000000u | (y << 16) | x;
    mpeg_buf[mpeg_n++] = (y / 2) | ((x / 2) << 16);
    mpeg_buf[mpeg_n++] = 2 | MPEG_PRED | MPEG_8X8 | MPEG_U; /* slot 2: its U */
    mpeg_buf[mpeg_n++] = 3;
    mpeg_buf[mpeg_n++] = 4 | MPEG_PRED | MPEG_8X8 | MPEG_V; /* slot 4: its V */
    mpeg_blocks(none, 0, NULL);
    mpeg_header(at);
}

/* A byte of the decoded picture as the CPU reads it: the lane lands what it
   holds first, as the guard does for an aperture read. */
static uint8_t
mpeg_px(uint32_t plane, uint32_t pitch, unsigned x, unsigned y)
{
    gfx3d_guard_synchronize(dev->lane.guard);
    return dev->svga.vram[plane + y * pitch + x];
}

/* A card with the ring on and the picture's planes cleared; the buffer
   opens with the prefix and the preamble: the pixel pipe in Y8 at the
   base pitch, its texture units 0-2 too (PP_TEX_PITCH, 32 bytes short),
   the base, the reference's planes (at MPEG_REF, then ref_u and ref_v) in
   slots 0, 2 and 4, and the base pitch >> 3 in the 2D engine's pitch and,
   with scaler set as 6.13.3276 does, the scaler's. XP's in-box driver
   writes no scaler pitch. */
static void
mpeg_open(uint32_t ref_u, uint32_t ref_v, int scaler)
{
    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    memset(&dev->svga.vram[MPEG_Y], 0, 0x100000);
    mpeg_n = 0;
    mpeg_reg(0x1c38, 0x80000000u); /* PP_CNTL: MC_ENABLE */
    mpeg_reg(0x1c3c, 0x00002000u); /* RB3D_CNTL: Y8 */
    mpeg_reg(0x1c48, MPEG_PITCH / 2);
    for (int u = 0; u < 3; u++)
        mpeg_reg(R3D_PP_TEX_PITCH(u), MPEG_PITCH / 2 - 32);
    mpeg_reg(0x19e4, 0xe0000000u);
    mpeg_reg(0x19d8, 0x10000000u); /* MC_SRC1_CNTL: IDCT_EN */
    mpeg_reg(0x1840, MPEG_REF);
    mpeg_reg(0x1848, ref_u);
    mpeg_reg(0x1850, ref_v);
    if (scaler) {
        mpeg_reg(0x199c, MPEG_PITCH >> 4);
        mpeg_reg(0x1980, MPEG_PITCH >> 4);
    }
    mpeg_reg(0x1408, MPEG_PITCH >> 4);
}

/* A reference picture at MPEG_REF whose every pixel differs from the ones
   a row away. */
static void
mpeg_ref_fill(void)
{
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < MPEG_PITCH; x++)
            dev->svga.vram[MPEG_REF + y * MPEG_PITCH + x] = (uint8_t) (x + 3 * y);
}

static void
mpeg_tests(void)
{
    static const int intra[6] = { 800, 0, 0, 0, 400, 0 };
    static const int both[6]  = { 800, 400, 0, 0, 0, 0 };
    const uint32_t   ref_u    = MPEG_REF + MPEG_PITCH * 64;
    const uint32_t   ref_v    = ref_u + MPEG_PITCH / 2 * 32;
    uint32_t         challenge;
    uint32_t         key;
    int              ok = 1;

    mpeg_open(ref_u, ref_v, 1);
    mpeg_ref_fill();
    for (unsigned i = 0; i < MPEG_PITCH * 32; i++)
        dev->svga.vram[ref_u + i] = (uint8_t) (i * 7);
    mpeg_intra(16, 32, intra, 0, NULL);
    mpeg_inter(48, 32);
    mpeg_buf[mpeg_n++] = 0xc0003100u; /* the trailer: flush, reset, 0 */
    mpeg_buf[mpeg_n++] = 0x40;
    mpeg_buf[mpeg_n++] = 0xc0003100u;
    mpeg_buf[mpeg_n++] = 0x100;
    mpeg_buf[mpeg_n++] = 0xc0003100u;
    mpeg_buf[mpeg_n++] = 0;
    cp_put(mpeg_n, mpeg_buf);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);

    /* Intra: the DC's +128 picture, a line a luma pitch down. */
    CHECK(mpeg_px(MPEG_Y, MPEG_PITCH, 16, 32) == 228 && mpeg_px(MPEG_Y, MPEG_PITCH, 23, 39) == 228);
    CHECK(mpeg_px(MPEG_Y, MPEG_PITCH, 24, 32) == 128 && mpeg_px(MPEG_Y, MPEG_PITCH, 31, 47) == 128);
    CHECK(mpeg_px(MPEG_Y, MPEG_PITCH, 15, 32) == 0 && mpeg_px(MPEG_Y, MPEG_PITCH, 16, 48) == 0);
    CHECK(mpeg_px(MPEG_U, MPEG_PITCH / 2, 8, 16) == 178 && mpeg_px(MPEG_U, MPEG_PITCH / 2, 15, 23) == 178);
    CHECK(mpeg_px(MPEG_V, MPEG_PITCH / 2, 8, 16) == 128 && mpeg_px(MPEG_V, MPEG_PITCH / 2, 16, 16) == 0);

    /* Inter: the reference's macroblock, from the slots. */
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++)
            ok &= mpeg_px(MPEG_Y, MPEG_PITCH, 48 + x, 32 + y) == mpeg_px(MPEG_REF, MPEG_PITCH, 48 + x, 32 + y);
    for (unsigned y = 0; y < 8; y++)
        for (unsigned x = 0; x < 8; x++) {
            ok &= mpeg_px(MPEG_U, MPEG_PITCH / 2, 24 + x, 16 + y) == mpeg_px(ref_u, MPEG_PITCH / 2, 24 + x, 16 + y);
            ok &= mpeg_px(MPEG_V, MPEG_PITCH / 2, 24 + x, 16 + y) == mpeg_px(ref_v, MPEG_PITCH / 2, 24 + x, 16 + y);
        }
    CHECK(ok && mpeg_px(MPEG_Y, MPEG_PITCH, 64, 32) == 0);

    /* The authentication port as the driver opens a session: STATUS 0
       while held in reset, then 8, 1, 9 and 1Ah. */
    wr(0x1f88, 4);
    CHECK(rd(0x1f88) == 0);
    wr(0x1f88, 0);
    CHECK(rd(0x1f88) == 8);
    challenge = rd(0x1f8c);
    wr(0x1f8c, ati_mia_hash(challenge));
    CHECK((rd(0x1f88) & 3) == 1);
    wr(0x1f8c, 0x2468ace0u);
    CHECK((rd(0x1f88) & 0xf) == 9);
    CHECK(rd(0x1f8c) == ati_mia_hash(0x2468ace0u) && rd(0x1f88) == 0x1a);
    key = ati_mia_hash(ati_mia_hash(0x2468ace0u) ^ (ati_mia_hash(challenge) & 0x9009000cu));

    /* Scrambled intra macroblocks with an inter one between: each block's
       run words under the key stepped once a block, and each macroblock
       packet six steps on. */
    mpeg_n = 0;
    mpeg_intra(80, 0, both, 1, &key);
    mpeg_inter(96, 0);
    for (int i = 0; i < 6; i++)
        key = ati_mia_step(key);
    mpeg_intra(112, 0, both, 1, &key);
    cp_put(mpeg_n, mpeg_buf);
    CHECK(mpeg_px(MPEG_Y, MPEG_PITCH, 80, 0) == 228 && mpeg_px(MPEG_Y, MPEG_PITCH, 88, 0) == 178);
    CHECK(mpeg_px(MPEG_Y, MPEG_PITCH, 112, 0) == 228 && mpeg_px(MPEG_Y, MPEG_PITCH, 127, 7) == 178);
    CHECK(mpeg_px(MPEG_Y, MPEG_PITCH, 112, 8) == 128);
    ati_radeon7000_pci_device.close(dev);
}

/* XP's in-box driver (6.14.10.6462) runs DVD playback without writing
   SCALE_PITCH or SECONDARY_SCALE_PITCH; it writes the texture units'
   PP_TEX_PITCH, as 6.13.3276 does. An inter macroblock with the scaler's
   pitches left 0 copies the reference's rows: the sources' pitches are
   units 0 and 1's PP_TEX_PITCH + 32. */
static void
mpeg_source_pitch_tests(void)
{
    int ok = 1;

    mpeg_open(MPEG_REF + MPEG_PITCH * 64, MPEG_REF + MPEG_PITCH * 96, 0);
    mpeg_ref_fill();
    mpeg_inter(48, 32);
    cp_put(mpeg_n, mpeg_buf);
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++)
            ok &= mpeg_px(MPEG_Y, MPEG_PITCH, 48 + x, 32 + y) == mpeg_px(MPEG_REF, MPEG_PITCH, 48 + x, 32 + y);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* The mode word's row orders, laid out as IDCT_CONTROL (M6 RRG p.
   2-124): LUMA_RD_FORMAT [1:0] 1 takes rows 0, 2 ... 14 then 1, 3 ... 15
   and 2 rows 0, 8, 1, 9 ... 7, 15; CHROMA_RD_FORMAT [3:2] 1 takes rows
   0, 2, 4, 6 then 1, 3, 5, 7, which ATI's DXVA driver (ati2dvag.dll
   6.13.3276) sends as bit 2. Luma: blocks 0 and 2 of DC 800 and 400
   (rows 228 and 178), so a row's left half shows which block it came
   from. Chroma: U's DC and one vertical AC coefficient (zigzag position
   2) give eight rows that differ; under order 1 output row r holds the
   sequential row the RRG's list names. */
static void
mpeg_row_order_tests(void)
{
    static const int     luma[6]     = { 800, 0, 400, 0, 0, 0 };
    static const uint8_t even_odd[8] = { 0, 2, 4, 6, 1, 3, 5, 7 };
    uint8_t              seq[8];
    int                  ok = 1;

    mpeg_open(MPEG_REF, MPEG_REF, 1);
    for (uint32_t order = 0; order < 3; order++) {
        const uint32_t at = mpeg_intra_open(16 * order, 0, 0x20 | order);

        mpeg_blocks(luma, 0, NULL);
        mpeg_header(at);
    }
    for (uint32_t c = 0; c < 2; c++) {
        const uint32_t at = mpeg_intra_open(48 + 16 * c, 0, 0x20 | (c << 2));

        for (int b = 0; b < 6; b++) {
            if (b == 4) {
                mpeg_buf[mpeg_n++] = 1;
                mpeg_buf[mpeg_n++] = 0x00013f3f; /* runs 0 and 1: zigzag positions 0 and 2 */
                mpeg_buf[mpeg_n++] = 0;
                mpeg_buf[mpeg_n++] = (200u << 16) | 300u; /* DC 200, AC 300 */
            }
            mpeg_buf[mpeg_n++] = 0;
        }
        mpeg_header(at);
    }
    cp_put(mpeg_n, mpeg_buf);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    for (unsigned r = 0; r < 16; r++) {
        const int top = (r < 4) || ((r >= 8) && (r < 12)); /* order 1's rows from block 0 */

        ok &= mpeg_px(MPEG_Y, MPEG_PITCH, 0, r) == ((r < 8) ? 228 : 178);
        ok &= mpeg_px(MPEG_Y, MPEG_PITCH, 16, r) == (top ? 228 : 178);
        ok &= mpeg_px(MPEG_Y, MPEG_PITCH, 32, r) == ((r & 1) ? 178 : 228);
    }
    CHECK(ok);
    ok = 1;
    for (unsigned r = 0; r < 8; r++)
        seq[r] = mpeg_px(MPEG_U, MPEG_PITCH / 2, 24, r);
    for (unsigned r = 1; r < 8; r++)
        ok &= seq[r] != seq[r - 1];
    for (unsigned r = 0; r < 8; r++)
        ok &= mpeg_px(MPEG_U, MPEG_PITCH / 2, 32, r) == seq[even_odd[r]];
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* TRANS_BITBLT (9Ch) as Catalyst 6.11 sends it on XP (traces): CLR_CMP_MSK
   00FFFFFFh in a register write, then GMC 02CC36FBh (both pitch-offsets,
   the destination scissor, no brush, 32 bpp, SRCCOPY from memory) and
   CLR_CMP_CNTL 01000004h, the transparent colour 005A7EDCh in
   CLR_CMP_CLR_SRC: a GDI transparent blit. On the R100 function 4 skips
   the source pixels equal to the key and 5 the others, the Rage 128's
   reverse (ATI's radeon.h names 4 COMPARE_SRC_NOT_EQUAL; the DDX keys
   with 4). A row of four pixels, linear, 256 bytes a line, from 200000h
   to 210000h; the key pixels carry an alpha byte the mask leaves out. */
static void
trans_blit_tests(void)
{
    static const uint32_t row[4] = { 0xff5a7edc, 0x00123456, 0x805a7edc, 0x00abcdef };
    uint32_t              blit[] = { 0x00000000 | (0x15cc >> 2), 0x00ffffff,
                                     0xc00a9c00, 0x02cc36fb, 0x01380800, 0x01380840, 0x00000000, 0x00400040,
                                     0, 0x005a7edc, 0, 0, 0, (4u << 16) | 1 };
    uint32_t              want[2][4];

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    memcpy(&dev->svga.vram[0x200000], row, sizeof(row));
    for (unsigned i = 0; i < 4; i++) {
        want[0][i] = (i & 1) ? row[i] : 0x11111111; /* function 4: the key skipped */
        want[1][i] = (i & 1) ? 0x11111111 : row[i]; /* function 5: only the key */
    }
    for (unsigned f = 0; f < 2; f++) {
        int ok;

        memset(&dev->svga.vram[0x210000], 0x11, 16);
        blit[8] = 0x01000004 + f;
        cp_put(sizeof(blit) / 4, blit);
        ok = rd(RADEON_CP_RB_RPTR) == ring_end;
        for (unsigned i = 0; i < 4; i++)
            ok &= vram32(0x210000 + i * 4) == want[f][i];
        CHECK(ok);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* The 2D packets without the GMC, 11h PAINT, 12h BITBLT, 13h SMALLTEXT,
   14h HOSTDATA_BLT, 15h POLYLINE, 18h POLYSCANLINES, 1Ah PAINT_MULTI, 1Bh
   BITBLT_MULTI and 1Ch TRANS_BITBLT, are the CNTL packets 91h to 9Ch less
   the GMC dword and its setup, drawn with the latched GUI state
   (xf86-video-r128 r128_reg.h: R128_CCE_PACKET3_PAINT 11h beside
   R128_CCE_PACKET3_CNTL_PAINT 91h, and so on; the R5xx guide keeps the
   pairs, a hint). No R100 driver sends them. Each is drawn on a cleared
   corner of a linear 8 bpp surface, 1024 bytes a line, with its GMC and
   brush latched by MMIO, then as its CNTL form carrying them: the same
   pixels, and some. The blits read a pattern at x 40 to 55 whose odd
   pixels are 1Ch's key. */
static void
twod_no_gmc_tests(void)
{
    const uint32_t copy = GMC_COPY & ~3u; /* default pitch-offsets */
    const uint32_t text = 0x73cc12f0;     /* host data, mono leaving the background */
    const struct {
        uint8_t  op;
        uint32_t gmc;
        uint32_t n;
        uint32_t data[8];
    } pkt[] = {
        { 0x11, GMC_FILL, 2, { yx(2, 2), yx(10, 6) }                                                             },
        { 0x12, copy,     3, { 40u << 16, (2u << 16) | 8, (8u << 16) | 4 }                                       },
        { 0x13, text,     5, { 0xfc, yx(4, 12), 0x07080901, 0x183c66c3, 0x00c3663c }                             },
        { 0x14, text,     7, { 0xfc, 0, yx(16, 2), (7u << 16) | 8, 2, 0x183c66c3, 0x00c3663c }                   },
        { 0x15, GMC_FILL, 3, { yx(2, 12), yx(10, 12), yx(10, 15) }                                               },
        { 0x18, GMC_FILL, 5, { 1, 2, (3u << 16) | 4, (8u << 16) | 2, (20u << 16) | 12 }                          },
        { 0x1a, GMC_FILL, 4, { (2u << 16) | 3, (6u << 16) | 4, (20u << 16) | 8, (5u << 16) | 2 }                 },
        { 0x1b, copy,     6, { 40u << 16, 0, (4u << 16) | 4, (44u << 16) | 4, (20u << 16) | 10, (6u << 16) | 3 } },
        { 0x1c, copy,     6, { 0x01000004, 0x33, 0, 40u << 16, (4u << 16) | 4, (16u << 16) | 8 }                 }
    };

    for (unsigned i = 0; i < sizeof(pkt) / sizeof(pkt[0]); i++) {
        const int brush = ((pkt[i].gmc >> 4) & 0xf) == 13; /* solid: a colour dword */
        uint8_t   got[2][16][32];
        uint8_t   drawn = 0;
        int       ok    = 1;

        open_decoded(NULL);
        harness_ram_alloc();
        cp_setup();
        wr(RADEON_CP_CSQ_CNTL, CP_ON);
        ring_end = 0;
        wr(0x16e0, LINEAR);
        wr(0x16e8, 0x1fff1fff);
        for (int y = 0; y < 8; y++)
            for (int x = 40; x < 56; x++)
                dev->svga.vram[y * 1024 + x] = ((x + y) & 1) ? 0x33 : (uint8_t) (0x80 + y * 16 + x - 40);
        for (int cntl = 0; cntl < 2; cntl++) {
            uint32_t ring[12];
            uint32_t n = 1;

            for (int y = 0; y < 16; y++)
                memset(&dev->svga.vram[y * 1024], 0, 32);
            if (cntl) {
                ring[n++] = pkt[i].gmc;
                if (brush)
                    ring[n++] = 0x5a;
            } else {
                wr(0x146c, pkt[i].gmc);
                wr(0x147c, 0x5a);
            }
            memcpy(&ring[n], pkt[i].data, pkt[i].n * 4);
            n += pkt[i].n;
            ring[0] = 0xc0000000 | ((n - 2) << 16) | ((pkt[i].op | (cntl ? 0x80u : 0)) << 8);
            cp_put(n, ring);
            ok &= rd(RADEON_CP_RB_RPTR) == ring_end;
            gfx3d_guard_synchronize(dev->lane.guard);
            for (int y = 0; y < 16; y++)
                memcpy(got[cntl][y], &dev->svga.vram[y * 1024], 32);
        }
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 32; x++)
                drawn |= got[0][y][x];
        ok &= drawn && !memcmp(got[0], got[1], sizeof(got[0]));
        if (!ok)
            fprintf(stderr, "packet %02xh: ", pkt[i].op);
        CHECK(ok);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* The 3D engine (vid_ati_radeon_3d.c, vid_ati_radeon_gfx3d.c) as
   Catalyst 6.2 drives it on Windows 98: inline vertices in its OpenGL
   driver's packet 25h and its Direct3D driver's 29h, Z-mask clears in
   32h. The buffers are 256 pixels a line, linear but for the R100's
   depth, which is always tiled. */
#define FB        0xe0000000 /* video memory's engine address */
#define R3D_COLOR 0x200000   /* RGB565 */
#define R3D_DEPTH 0x300000   /* 16 bits */
#define R3D_TEX   0x380000
#define R3D_VTX   0x3c0000   /* vertex arrays */
#define SE_D3D    0x2000aa3e /* Direct3D's SE_CNTL: both faces solid, Gouraud, round to even */
#define SE_OGL    0x1b00aadf /* OpenGL's: its pixel centres and the viewport, CCW fronts, flat from the last */
#define VF_TRIS   0x000001b4 /* a list of triangles of the packet's vertices, B, G, R, A packed */
#define VF_D3D    (VF_Z | VF_W0 | VF_PKCOLOR | VF_PKSPEC)
#define VF_OGL    (VF_Z | VF_W0 | VF_FPCOLOR | VF_FPALPHA)

static uint32_t
fl(float f)
{
    uint32_t v;

    memcpy(&v, &f, 4);
    return v;
}

static void
packet3(unsigned op, uint32_t n, const uint32_t *p)
{
    uint32_t pkt[96];

    pkt[0] = 0xc0000000 | ((n - 1) << 16) | (op << 8);
    memcpy(&pkt[1], p, n * 4);
    cp_put(n + 1, pkt);
}

/* Colour pixel (x, y), bytes wide, of the buffer at R3D_COLOR, 256
   pixels a line, as video memory holds it. */
static uint32_t
color_of(int x, int y, unsigned bytes)
{
    uint32_t v = 0;

    gfx3d_guard_synchronize(dev->lane.guard);
    memcpy(&v, &dev->svga.vram[R3D_COLOR + (uint32_t) (y * 256 + x) * bytes], bytes);
    return v;
}

static uint16_t
px(int x, int y)
{
    return (uint16_t) color_of(x, y, 2);
}

/* Whether the open card writes its depth tiled: the R100 (7200) does
   always, the RV100 (7000) not (Mesa radeon_screen.c gives
   RADEON_CHIPSET_DEPTH_ALWAYS_TILED to the R100's QD to QG alone). */
static int r3d_depth_tiled;

/* Where Mesa's radeon_fbo.c (get_depth_z32, get_depth_z16) finds depth
   pixel (x, y) of the R100's tiled depth buffer, pitch bytes a row, from
   its start. */
static uint32_t
mesa_depth_z32(uint32_t pitch, uint32_t x, uint32_t y)
{
    const uint32_t ba = (y >> 4) * (pitch >> 6) + (x >> 4);

    return ((x & 0x7) << 2) | ((y & 0x3) << 5) | ((((x & 0x10) >> 2) ^ (y & 0x4)) << 5) | ((ba & 3) << 8)
        | ((y & 0x8) << 7) | ((((x & 0x8) << 1) ^ (y & 0x10)) << 7) | ((ba & ~0x3u) << 10);
}

static uint32_t
mesa_depth_z16(uint32_t pitch, uint32_t x, uint32_t y)
{
    const uint32_t ba = (y / 16) * (pitch >> 6) + (x / 32);

    return ((x & 0x7) << 1) | ((y & 0x7) << 4) | ((x & 0x8) << 4) | ((ba & 0x3) << 8) | ((y & 0x8) << 7)
        | (((x & 0x10) ^ (y & 0x10)) << 7) | ((ba & ~0x3u) << 10);
}

/* Depth pixel (x, y), bytes wide, of the depth buffer at R3D_DEPTH, 256
   pixels a line: in rows, or where Mesa finds it on the R100. */
static uint32_t
depth_of(int x, int y, unsigned bytes)
{
    const uint32_t pitch = 256 * bytes;
    uint32_t       at    = (uint32_t) y * pitch + (uint32_t) x * bytes;
    uint32_t       v     = 0;

    if (r3d_depth_tiled)
        at = (bytes == 4) ? mesa_depth_z32(pitch, (uint32_t) x, (uint32_t) y) : mesa_depth_z16(pitch, (uint32_t) x, (uint32_t) y);
    gfx3d_guard_synchronize(dev->lane.guard);
    memcpy(&v, &dev->svga.vram[R3D_DEPTH + at], bytes);
    return v;
}

static uint16_t
depth(int x, int y)
{
    return (uint16_t) depth_of(x, y, 2);
}

static uint32_t
depth32(int x, int y)
{
    return depth_of(x, y, 4);
}

/* Whether the lane draws on a host GPU (RADEON_GFX3D names one). */
static int
lane_gpu(void)
{
    return gfx3d_renderer_backend(dev->lane.renderer) != GFX3D_BACKEND_SOFTWARE;
}

/* A 32-bit depth word as the lane keeps it: a GPU keeps depth past 24 bits
   to 24 (doc/gfx3d/gpu-coverage.md, Approximations), the word rounded to
   24 significant bits as a float rounds it. */
static uint32_t
depth32_kept(uint32_t v)
{
    return lane_gpu() ? (uint32_t) (float) v : v;
}

/* n bytes of video memory from off set to c, as the CPU stores them
   through the aperture: the lane lands what it holds there first and
   hears of the store after, so a backend's copy of them is not stale. */
static void
vram_set(uint32_t off, int c, uint32_t n)
{
    ati_lane_access(&dev->lane, off, n);
    memset(&dev->svga.vram[off], c, n);
    ati_lane_written(&dev->lane, off, n);
}

/* A Direct3D triangle, its corners at (x, y), (x + w, y), (x, y + w),
   at depth z and 1/W rhw in colour argb, its specular colour and fog
   spec. */
static void
d3d_vertex_w(float x, float y, float w, float z, float rhw, uint32_t argb, uint32_t spec)
{
    const uint32_t p[] = { VF_D3D, VF_TRIS | (3u << VF_NUM_SHIFT),
                           fl(x), fl(y), fl(z), fl(rhw), argb, spec,
                           fl(x + w), fl(y), fl(z), fl(rhw), argb, spec,
                           fl(x), fl(y + w), fl(z), fl(rhw), argb, spec };

    packet3(0x29, sizeof(p) / 4, p);
}

/* As d3d_vertex_w at W 1. */
static void
d3d_lit(float x, float y, float w, float z, uint32_t argb, uint32_t spec)
{
    d3d_vertex_w(x, y, w, z, 1.0f, argb, spec);
}

/* Unfogged and without a specular colour. */
static void
d3d_triangle(float x, float y, float w, float z, uint32_t argb)
{
    d3d_lit(x, y, w, z, argb, 0xff000000);
}

/* An RGB565 pixel within a step of each 8-bit channel. */
static int
near565(uint16_t v, int r, int g, int b)
{
    return (abs((v >> 11) - (r >> 3)) <= 1) && (abs(((v >> 5) & 63) - (g >> 2)) <= 1) && (abs((v & 31) - (b >> 3)) <= 1);
}

/* An RGB565 pixel within a step of each channel of the mean of RGB565
   colours a and b. */
static int
mean565(uint16_t v, uint16_t a, uint16_t b)
{
    return near565(v, ((a >> 11) + (b >> 11)) * 4, (((a >> 5) & 63) + ((b >> 5) & 63)) * 2, ((a & 31) + (b & 31)) * 4);
}

/* An RGB565 pixel within a step of each channel of Y, U and V by
   BT.601's studio swing, each channel rounded and held to 0-255. */
static int
near_yuv(uint16_t pixel, int y, int u, int v)
{
    const float l      = 1.164f * (float) (y - 16);
    const float rgb[3] = { l + 1.596f * (float) (v - 128), l - 0.391f * (float) (u - 128) - 0.813f * (float) (v - 128),
                           l + 2.018f * (float) (u - 128) };
    int         c[3];

    for (unsigned k = 0; k < 3; k++)
        c[k] = (rgb[k] < 0.0f) ? 0 : ((rgb[k] > 255.0f) ? 255 : (int) (rgb[k] + 0.5f));
    return near565(pixel, c[0], c[1], c[2]);
}

static void
threed_open_card(const device_t *card)
{
    CS              = 0xc000;
    cpu_state.pc    = 0x0042;
    r3d_depth_tiled = card == &ati_radeon7200_agp_device;
    open_decoded_card(card, NULL);
    harness_ram_alloc();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    ring_end = 0;
    wr(R3D_RB3D_COLOROFFSET, FB + R3D_COLOR);
    wr(R3D_RB3D_COLORPITCH, 256);
    wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
    wr(R3D_RE_TOP_LEFT, 0);
    wr(R3D_RE_WIDTH_HEIGHT, (255u << 16) | 255);
    wr(R3D_SE_CNTL, SE_D3D);
    wr(R3D_SE_COORD_FMT, SE_XY_PRE_MULT | SE_Z_PRE_MULT);
}

static void
threed_open(void)
{
    threed_open_card(&ati_radeon7000_pci_device);
}

/* RE_WIDTH_HEIGHT reads 07FF07FFh after POST on an RV100, the whole
   2048x2048 window (radeontool dump, Launchpad bug 272991); the video
   BIOS leaves the 3D registers alone, so it is the reset value, on both
   boards. A write is kept. */
static void
threed_reset_tests(void)
{
    const device_t *cards[] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    for (unsigned c = 0; c < 2; c++) {
        open_decoded_card(cards[c], NULL);
        CHECK(rd(R3D_RE_WIDTH_HEIGHT) == 0x07ff07ff);
        wr(R3D_RE_WIDTH_HEIGHT, 0x00ff00ff);
        CHECK(rd(R3D_RE_WIDTH_HEIGHT) == 0x00ff00ff);
        cards[c]->close(dev);
    }
}

/* RB3D_DSTCACHE_MODE reads 300h after POST on an RV100, 2D and 3D
   autoflush [9:8], as RB2D_DSTCACHE_MODE does (radeontool dump,
   Launchpad bug 272991), on both boards; a write is kept. */
static void
threed_dstcache_mode_tests(void)
{
    const device_t *cards[] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    for (unsigned c = 0; c < 2; c++) {
        open_decoded_card(cards[c], NULL);
        CHECK(rd(R3D_RB3D_DSTCACHE_MODE) == 0x300);
        wr(R3D_RB3D_DSTCACHE_MODE, 0x00010003);
        CHECK(rd(R3D_RB3D_DSTCACHE_MODE) == 0x00010003);
        cards[c]->close(dev);
    }
}

/* Direct3D's vertices come on the screen; OpenGL's in clip space, which
   the setup engine divides by W and takes through the viewport. */
static void
threed_setup_tests(void)
{
    const float ndc[3][2] = {
        { -0.5f, 0.5f  },
        { 0.5f,  0.5f  },
        { -0.5f, -0.5f }
    };
    const float rgb[3][3] = {
        { 0, 0, 1 },
        { 0, 1, 0 },
        { 1, 0, 0 }
    };
    uint32_t       gl[2 + 3 * 8];
    const uint32_t vport[] = { fl(128.0f), fl(128.0f), fl(-128.0f), fl(128.0f), fl(0.5f), fl(0.5f) };
    const uint32_t flat    = (SE_OGL & ~(3u << SE_DIFFUSE_SHIFT)) | (1u << SE_DIFFUSE_SHIFT);

    threed_open();
    d3d_triangle(10.0f, 10.0f, 40.0f, 0.5f, 0xff00ff00);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    CHECK(px(20, 20) == 0x07e0 && px(10, 10) == 0x07e0 && px(48, 10) == 0x07e0);
    CHECK(px(45, 45) == 0 && px(9, 20) == 0 && px(20, 9) == 0);

    /* (-0.5, 0.5), (0.5, 0.5), (-0.5, -0.5) at W 2: (64, 64), (192, 64),
       (64, 192), red from the last vertex. */
    for (unsigned r = 0; r < 6; r++)
        wr(R3D_SE_VPORT_XSCALE + 4 * r, vport[r]);
    wr(R3D_SE_CNTL, flat);
    wr(R3D_SE_COORD_FMT, SE_W0_IS_W);
    gl[0] = VF_OGL;
    gl[1] = 0x00000174 | (3u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 3; v++) {
        uint32_t *d = &gl[2 + 8 * v];

        d[0] = fl(ndc[v][0] * 2.0f);
        d[1] = fl(ndc[v][1] * 2.0f);
        d[2] = fl(0.0f);
        d[3] = fl(2.0f);
        d[4] = fl(rgb[v][0]);
        d[5] = fl(rgb[v][1]);
        d[6] = fl(rgb[v][2]);
        d[7] = fl(1.0f);
    }
    packet3(0x25, sizeof(gl) / 4, gl);
    CHECK(px(100, 100) == 0xf800 && px(64, 64) == 0xf800 && px(189, 65) == 0xf800);
    CHECK(px(30, 30) == 0 && px(180, 180) == 0 && px(63, 100) == 0);

    /* Its fronts wind counter-clockwise: this one is a back. Culling the
       backs leaves it out; the fronts, not. */
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    wr(R3D_SE_CNTL, flat & ~(3u << SE_BFACE_SHIFT));
    packet3(0x25, sizeof(gl) / 4, gl);
    CHECK(px(100, 100) == 0);
    wr(R3D_SE_CNTL, flat & ~(3u << SE_FFACE_SHIFT));
    packet3(0x25, sizeof(gl) / 4, gl);
    CHECK(px(100, 100) == 0xf800);
    ati_radeon7000_pci_device.close(dev);
}

/* An RGB565 pixel of the buffer at off in video memory as it is, with
   nothing the lane holds put there first. */
static uint16_t
held_px(uint32_t off, int x, int y)
{
    uint16_t v;

    memcpy(&v, &dev->svga.vram[off + (y * 256 + x) * 2], 2);
    return v;
}

/* Whether the lane holds draws: with render threads, but not under
   RADEON_JIT=verify, which draws each on one thread as it comes to compare
   the span compiler with the interpreter (gfx3d_software.c). */
static int
lane_batches(void)
{
    return (harness_cfg_render_threads > 1) && (ati_lane_jit_mode("RADEON_JIT", ATI_HAVE_RECOMPILER) != GFX3D_JIT_VERIFY);
}

/* The lane holds the pixel's draw: nothing at it in video memory yet. */
static int
held(uint32_t off, int x, int y)
{
    return !lane_batches() || (gfx3d_guard_holds(dev->lane.guard) && (held_px(off, x, y) == 0));
}

/* With render threads the lane batches draws (gfx3d_batch.c): a draw
   waits in it, and lands when the display starts a frame that scans its
   bytes, or when the CPU reads them; a draw outside the frame waits on
   over the frame's start. The display: 640x480 RGB565 from the colour
   buffer, 256 pixels a line. */
static void
threed_threads_tests(void)
{
    const uint32_t other = 0x280000; /* past the frame's 480 lines */

    harness_cfg_render_threads = 2;
    threed_open();
    wr(RADEON_DISPLAY_BASE_ADDR, FB);
    wr(RADEON_DAC_CNTL, 0xff604102);
    wr(RADEON_CRTC_H_TOTAL_DISP, 0x004f0063);
    wr(RADEON_CRTC_H_TOTAL_DISP + 4, 0x008c0290);
    wr(RADEON_CRTC_H_TOTAL_DISP + 8, 0x01df020c);
    wr(RADEON_CRTC_H_TOTAL_DISP + 12, 0x008201e9);
    wr(RADEON_CRTC_PITCH, 256 / 8);
    wr(RADEON_CRTC_OFFSET_CNTL, 0);
    wr(RADEON_CRTC_OFFSET, R3D_COLOR);
    wr(RADEON_CRTC_GEN_CNTL, 0x03000400);
    retrace();

    d3d_triangle(10.0f, 10.0f, 40.0f, 0.5f, 0xff00ff00);
    CHECK(held(R3D_COLOR, 20, 20));
    retrace();
    CHECK(!gfx3d_guard_holds(dev->lane.guard) && held_px(R3D_COLOR, 20, 20) == 0x07e0);

    wr(R3D_RB3D_COLOROFFSET, FB + other);
    d3d_triangle(10.0f, 10.0f, 40.0f, 0.5f, 0xffff0000);
    retrace();
    CHECK(held(other, 20, 20));
    CHECK(dev->lfb_mapping.read_w(LFB + other + (20 * 256 + 20) * 2, dev) == 0xf800);
    CHECK(!gfx3d_guard_holds(dev->lane.guard));
    ati_radeon7000_pci_device.close(dev);
    harness_cfg_render_threads = 1;
}

/* The Z-mask's clear fills its tiles with the clear value, 16x16 pixels
   in rows over the depth pitch; the depth test and write. */
static void
threed_depth_tests(void)
{
    const uint32_t clear[] = { 0, 16 * 16, 0 };
    const uint32_t keep[]  = { 0, 16 * 16, 0xffffffff };

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0xffff);
    memset(&dev->svga.vram[R3D_DEPTH], 0x11, 256 * 256 * 2);
    packet3(0x32, 3, clear);
    CHECK(depth(0, 0) == 0xffff && depth(255, 255) == 0xffff && depth(100, 37) == 0xffff);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0x1234);
    packet3(0x32, 3, keep);
    CHECK(depth(100, 37) == 0xffff);

    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, ZS_Z_WRITE | (1u << ZS_Z_TEST_SHIFT)); /* 16 bits, LESS */
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.75f, 0xff00ff00);
    CHECK(px(20, 20) == 0xf800 && depth(20, 20) >= 0x7ffe && depth(20, 20) <= 0x8000);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.25f, 0xff0000ff);
    CHECK(px(20, 20) == 0x001f && depth(20, 20) >= 0x3ffe && depth(20, 20) <= 0x4000);
    CHECK(depth(150, 150) == 0xffff);
    ati_radeon7000_pci_device.close(dev);

    /* The R100's Z mask: a dword an entry, two 8x8 tiles side by side,
       the first entry counted in tiles; a tile is cleared while its
       state bits, [15:14] and [31:30], are 00, the others its HiZ data.
       The 7189 GL driver clears 512x384 with 1536 entries and a mask of
       3FC03FC0h (T21 trace); here four rows of 8 lines. */
    threed_open_card(&ati_radeon7200_agp_device);
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0xffff);
    {
        const uint32_t rows[]  = { 0, 16 * 4, 0x3fc03fc0 };
        const uint32_t right[] = { 2 * 16 * 4, 16, 0x0000c000 }; /* the fifth row, left tiles kept */
        const uint32_t keep[]  = { 2 * 16 * 5, 16, 0xc000c000 };

        memset(&dev->svga.vram[R3D_DEPTH], 0x11, 256 * 256 * 2);
        packet3(0x32, 3, rows);
        CHECK(depth(0, 0) == 0xffff && depth(255, 31) == 0xffff && depth(100, 17) == 0xffff);
        CHECK(depth(0, 32) == 0x1111);
        packet3(0x32, 3, right);
        CHECK(depth(7, 32) == 0x1111 && depth(8, 32) == 0xffff && depth(15, 39) == 0xffff && depth(16, 39) == 0x1111);
        CHECK(depth(255, 39) == 0xffff && depth(8, 40) == 0x1111);
        packet3(0x32, 3, keep);
        CHECK(depth(8, 40) == 0x1111 && depth(100, 47) == 0x1111);

        /* The 7189 driver writes its clear value only at 1C30h, after
           ZSTENCILCNTL in its context block, and 0 at 1C34h; Catalyst
           6.2 writes 1C30h and 3230h alike (traces): the clear value
           and the Z-mask offset at both addresses. */
        wr(R3D_RB3D_CLEAR_ALIAS, 0xabcd);
        wr(R3D_RB3D_ZMASKOFFSET, 0x40);
        CHECK(rd(R3D_RB3D_DEPTHCLEARVALUE) == 0xabcd && rd(R3D_RB3D_CLEAR_ALIAS_LAST) == 0x40);
        packet3(0x32, 3, rows);
        CHECK(depth(0, 0) == 0xabcd && depth(255, 31) == 0xabcd);
    }
    ati_radeon7200_agp_device.close(dev);
}

/* A Z-mask clear is no draw: the clip window does not bound it. Under
   3DMark 2000 Game 2 Catalyst 6.2 (Windows 98) and 6.11 (XP) on the
   RV100 clear each 1024x768 frame with 32h (0, C00h, 0) while the last
   frame's scissored draw is still in PP_CNTL 3032h, RE_TOP_LEFT
   01C70000h and RE_WIDTH_HEIGHT 020F0015h, then draw the whole frame
   under LEQUAL with ZSTENCILCNTL C0007020h; the in-box XP driver clears
   with the whole window set (traces). Here on a 256x256 buffer. */
static void
threed_zmask_window_tests(void)
{
    const uint32_t clear[] = { 0, 16 * 16, 0 };

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0xffff);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, 0xc0007020);
    memset(&dev->svga.vram[R3D_DEPTH], 0x11, 256 * 256 * 2);
    wr(R3D_PP_CNTL, 0x3032);
    wr(R3D_RE_TOP_LEFT, 0x01c70000);
    wr(R3D_RE_WIDTH_HEIGHT, 0x020f0015);
    packet3(0x32, 3, clear);
    CHECK(depth(0, 0) == 0xffff && depth(100, 37) == 0xffff && depth(255, 255) == 0xffff);

    wr(R3D_PP_CNTL, 0);
    wr(R3D_RE_WIDTH_HEIGHT, (255u << 16) | 255);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.9f, 0xffff0000);
    CHECK(px(20, 20) == 0xf800);
    ati_radeon7000_pci_device.close(dev);
}

/* Z_HIERARCHY_ENABLE, RB3D_ZSTENCILCNTL [8] (Mesa radeon_reg.h), turns on
   the R100's hierarchical Z, which rejects blocks whose pixels would all
   fail the depth test (Morein, "ATI Radeon HyperZ Technology"): it skips
   only work the depth test throws away, so colour and depth come out the
   same with it. No driver sets it: Mesa leaves it off for "slight
   rendering errors with glxgears" (radeon_state_init.c) and the 7189
   driver's ZSTENCILCNTL, C0000070h, lacks it (trace). A far triangle
   half behind a near one under LESS, drawn with and without the bit. */
#define ZS_Z_HIERARCHY 0x00000100

static void
threed_hiz_tests(void)
{
    static uint8_t got[2][2][96 * 512];

    for (int hiz = 0; hiz < 2; hiz++) {
        threed_open_card(&ati_radeon7200_agp_device);
        wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
        wr(R3D_RB3D_DEPTHPITCH, 256);
        memset(&dev->svga.vram[R3D_DEPTH], 0xff, 256 * 256 * 2);
        wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
        wr(R3D_RB3D_ZSTENCILCNTL, ZS_Z_WRITE | (1u << ZS_Z_TEST_SHIFT) | (hiz ? ZS_Z_HIERARCHY : 0));
        d3d_triangle(0.0f, 0.0f, 64.0f, 0.25f, 0xffff0000);
        d3d_triangle(16.0f, 16.0f, 64.0f, 0.75f, 0xff00ff00);
        CHECK(px(20, 20) == 0xf800 && px(60, 30) == 0x07e0);
        memcpy(got[hiz][0], &dev->svga.vram[R3D_COLOR], sizeof(got[hiz][0]));
        memcpy(got[hiz][1], &dev->svga.vram[R3D_DEPTH], sizeof(got[hiz][1]));
        ati_radeon7200_agp_device.close(dev);
    }
    CHECK(!memcmp(got[0], got[1], sizeof(got[0])));
}

/* The stencil ops ZSTENCILCNTL's ZPASS [22:20] names, on the 24-bit
   depth's stencil byte: the RV100 as Mesa's radeon_reg.h has them; the
   R100's with the bug Mesa works around, DEC and INC_WRAP doing
   DEC_WRAP and DEC_WRAP and INVERT doing INVERT [Mesa radeon_state.c,
   radeonStencilOpSeparate]. */
static void
threed_stencil_tests(void)
{
    static const struct {
        unsigned op;
        uint8_t  from;
        uint8_t  to[2]; /* RV100, R100 */
    } cases[] = {
        { 3, 0xff, { 0xff, 0xff } }, /* INC */
        { 4, 0x00, { 0x00, 0xff } }, /* DEC */
        { 5, 0x05, { 0xfa, 0xfa } }, /* INVERT */
        { 6, 0x05, { 0x06, 0x04 } }, /* INC_WRAP */
        { 6, 0xff, { 0x00, 0xfe } },
        { 7, 0x05, { 0x04, 0xfa } }, /* DEC_WRAP */
    };
    const device_t *cards[2] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    for (unsigned c = 0; c < 2; c++) {
        int ok = 1;

        threed_open_card(cards[c]);
        wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
        wr(R3D_RB3D_DEPTHPITCH, 256);
        wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_STENCIL);
        wr(R3D_RB3D_STENCILREFMASK, 0xffff0000);
        for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            const uint32_t from = (uint32_t) cases[k].from << 24;

            gfx3d_guard_synchronize(dev->lane.guard);
            for (unsigned i = 0; i < 256 * 256; i++)
                memcpy(&dev->svga.vram[R3D_DEPTH + i * 4], &from, 4);
            wr(R3D_RB3D_ZSTENCILCNTL, 2 | (7u << ZS_STENCIL_TEST_SHIFT) | (cases[k].op << ZS_STENCIL_ZPASS_SHIFT));
            d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000);
            ok &= (depth32(20, 20) >> 24) == cases[k].to[c];
        }
        CHECK(ok);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* A Direct3D rectangle over pixels x0 to x1 - 1 and y0 to y1 - 1 at
   depth z, its corners in the DRM's depth clear's order. */
static void
d3d_rect(int x0, int y0, int x1, int y1, float z)
{
    const float    l = (float) x0 - 0.5f, t = (float) y0 - 0.5f, r = (float) x1 - 0.5f, b = (float) y1 - 0.5f;
    const uint32_t p[] = { VF_D3D, (VF_TRIS & ~0xfu) | 8 | (3u << VF_NUM_SHIFT),
                           fl(l), fl(t), fl(z), fl(1.0f), 0xffffffff, 0xff000000,
                           fl(l), fl(b), fl(z), fl(1.0f), 0xffffffff, 0xff000000,
                           fl(r), fl(b), fl(z), fl(1.0f), 0xffffffff, 0xff000000 };

    packet3(0x29, sizeof(p) / 4, p);
}

/* The R100 writes its depth tiled where Mesa's radeon_fbo.c reads it
   (get_depth_z16, get_depth_z32), in each depth format, its Z-mask
   clears too; the RV100 in rows (Mesa radeon_screen.c gives it no
   DEPTH_ALWAYS_TILED, xf86-video-ati radeon_driver.c no depth surface:
   "rv100 ... don't have depth tiling on all the time"). Blocks of 8 x 4
   pixels at depths k / 80, as rreg-e-depth-tiled draws them. */
static void
threed_depth_tiling_tests(void)
{
    static const struct {
        unsigned format, bytes, bits;
    } formats[3] = {
        { 0, 2, 16 },
        { 2, 4, 24 },
        { 4, 4, 32 },
    };
    const device_t *cards[2] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    for (unsigned c = 0; c < 2; c++) {
        const uint32_t clear[] = { 0, 16, 0 }; /* a row of entries: 16 lines on the RV100, 8 on the R100 */
        const int      lines   = (c == 0) ? 16 : 8;
        int            ok      = 1;

        threed_open_card(cards[c]);
        wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
        wr(R3D_RB3D_DEPTHPITCH, 256);
        wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
        for (unsigned f = 0; f < 3; f++) {
            const uint32_t mask = 0xffffffffu >> (32 - formats[f].bits);
            unsigned       bad  = 0;

            wr(R3D_RB3D_ZSTENCILCNTL, formats[f].format | ZS_Z_WRITE | (7u << ZS_Z_TEST_SHIFT)); /* ALWAYS */
            for (int b = 0; b < 64; b++)
                d3d_rect(8 * (b % 8), 4 * (b / 8), 8 * (b % 8) + 8, 4 * (b / 8) + 4, (float) (b + 1) / 80.0f);
            for (int y = 0; y < 32; y++) {
                for (int x = 0; x < 64; x++) {
                    const int want = (int) ((float) ((y / 4) * 8 + x / 8 + 1) / 80.0f * 65535.0f + 0.5f);
                    const int got  = (int) ((depth_of(x, y, formats[f].bytes) & mask) >> (formats[f].bits - 16));

                    bad += abs(got - want) > 2;
                }
            }
            CHECK(bad == 0);
        }
        wr(R3D_RB3D_ZSTENCILCNTL, 0);
        wr(R3D_RB3D_DEPTHCLEARVALUE, 0xabcd);
        gfx3d_guard_synchronize(dev->lane.guard);
        memset(&dev->svga.vram[R3D_DEPTH], 0x11, 256 * 32 * 2);
        packet3(0x32, 3, clear);
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 256; x++)
                ok &= depth(x, y) == ((y < lines) ? 0xabcd : 0x1111);
        CHECK(ok);
        cards[c]->close(dev);
    }
}

/* The Z bias: Mesa writes glPolygonOffset's factor to SE_ZBIAS_FACTOR and
   its units over the depth's maximum to SE_ZBIAS_CONSTANT
   (radeonPolygonOffset), so the factor weighs GL's depth slope, which GL
   1.2.1 (3.5.5) lets be the larger of |dz/dx| and |dz/dy|: gfx3d's
   slope-scaled depth bias, under ZBIAS_ENABLE_TRI. Z 0.25 to 0.75 across
   56 pixels, factor 2: 2 x 0.5 / 56 of the range above the plain depth. */
static void
threed_zbias_tests(void)
{
    const uint32_t tri[] = { VF_D3D, VF_TRIS | (3u << VF_NUM_SHIFT),
                             fl(4.0f), fl(4.0f), fl(0.25f), fl(1.0f), 0xffffffff, 0xff000000,
                             fl(60.0f), fl(4.0f), fl(0.75f), fl(1.0f), 0xffffffff, 0xff000000,
                             fl(4.0f), fl(60.0f), fl(0.25f), fl(1.0f), 0xffffffff, 0xff000000 };
    const double   plain = 0.5 * 65535.0;
    const double   slope = 2.0 * 0.5 / 56.0 * 65535.0;

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, ZS_Z_WRITE | (7u << ZS_Z_TEST_SHIFT));
    wr(R3D_SE_ZBIAS_FACTOR, fl(2.0f));
    wr(R3D_SE_CNTL, SE_D3D | SE_ZBIAS_TRI);
    packet3(0x29, sizeof(tri) / 4, tri);
    CHECK(dev->r3d.state.depth_slope_bias == 2.0f);
    CHECK(fabs(depth(32, 10) - (plain + slope)) <= 2.0);
    wr(R3D_SE_ZBIAS_CONSTANT, fl(0.125f));
    packet3(0x29, sizeof(tri) / 4, tri);
    CHECK(fabs(depth(32, 10) - (plain + slope + 0.125 * 65535.0)) <= 2.0);
    wr(R3D_SE_CNTL, SE_D3D | SE_ZBIAS_LINE | SE_ZBIAS_POINT);
    packet3(0x29, sizeof(tri) / 4, tri);
    CHECK(dev->r3d.state.depth_slope_bias == 0.0f);
    CHECK(fabs(depth(32, 10) - plain) <= 2.0);
    ati_radeon7000_pci_device.close(dev);
}

/* A depth surface, SURFn_INFO TILE_MODE 2 (32-bit) or 3 (16-bit), shows
   the CPU the depth tiles as rows of PITCHSEL octwords: the DDX gives
   the R100's DRI depth buffer one and relies on it to translate
   (xf86-video-ati 6.9.0 radeon_driver.c, radeon_dri.c), where Mesa
   without one reads radeon_fbo.c's addresses. PITCHSEL's bits below a
   tiling's step, 2 octwords for 32-bit depth, are ignored (M6 RRG p.
   2-365). The R100's 3D depth reads back in rows through one. */
static void
surface_depth_tests(void)
{
    static uint8_t  rows[256 * 4 * 32];
    const device_t *cards[2] = { &ati_radeon7000_pci_device, &ati_radeon7200_agp_device };

    for (unsigned c = 0; c < 2; c++) {
        int ok = 1;

        threed_open_card(cards[c]);
        wr(RADEON_SURFACE_CNTL, 0);
        wr(RADEON_SURFACE0_LOWER_BOUND, R3D_DEPTH);
        wr(RADEON_SURFACE0_LOWER_BOUND + 4, R3D_DEPTH + sizeof(rows) - 1);
        for (uint32_t mode = 2; mode <= 3; mode++) {
            const unsigned bytes = (mode == 2) ? 4 : 2;
            const uint32_t pitch = 256 * bytes;

            wr(RADEON_SURFACE0_LOWER_BOUND + 8, (mode << 16) | (pitch / 16) | (mode == 2));
            for (uint32_t i = 0; i < pitch * 32; i += 4) {
                const uint32_t v = (i * 0x9e3779b1u) ^ mode;

                memcpy(&rows[i], &v, 4);
                dev->lfb_mapping.write_l(LFB + R3D_DEPTH + i, v, dev);
            }
            dev->lfb_mapping.write_b(LFB + R3D_DEPTH + 3 * pitch + 65, 0xa5, dev);
            rows[3 * pitch + 65] = 0xa5;
            for (uint32_t i = 0; i < pitch * 32; i += bytes) {
                const uint32_t x = (i % pitch) / bytes, y = i / pitch;
                const uint32_t at = (bytes == 4) ? mesa_depth_z32(pitch, x, y) : mesa_depth_z16(pitch, x, y);

                ok &= !memcmp(&dev->svga.vram[R3D_DEPTH + at], &rows[i], bytes);
                ok &= (i & 3) || (dev->lfb_mapping.read_l(LFB + R3D_DEPTH + i, dev) == *(const uint32_t *) &rows[i]);
            }
        }
        CHECK(ok);
        if (c == 1) {
            int back = 1;

            wr(RADEON_SURFACE0_LOWER_BOUND + 8, (3u << 16) | (512 / 16));
            wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
            wr(R3D_RB3D_DEPTHPITCH, 256);
            wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
            wr(R3D_RB3D_ZSTENCILCNTL, ZS_Z_WRITE | (7u << ZS_Z_TEST_SHIFT));
            d3d_rect(0, 0, 64, 16, 0.25f);
            d3d_rect(64, 0, 256, 16, 0.75f);
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 256; x++) {
                    const int got = dev->lfb_mapping.read_w(LFB + R3D_DEPTH + y * 512 + x * 2, dev);

                    back &= abs(got - ((x < 64) ? 0x4000 : 0xc000)) <= 1;
                }
            CHECK(back);
        }
        cards[c]->close(dev);
    }
}

/* A byte for (x, y) that differs from tile to tile. */
static uint8_t
macro_byte(uint32_t x, uint32_t y)
{
    return (uint8_t) ((x * 0x9e3779b1u + y * 0x85ebca6bu) >> 24);
}

/* Every block lays macro tiles as icd_macro does: the CPU through a
   SURFACEn at three tiles a band (Catalyst 6.2's 640x480 8 bpp desktop),
   four and ten (6.13.3276's 640x480 32 bpp one); the 3D engine's colour
   buffer at 32 bpp, 256 pixels a line (GLSTATE.EXE's back buffer under
   6.13.3276); and a 2D copy out of a tiled source across a pair and a
   band. */
static void
macro_pair_tests(void)
{
    static const uint32_t pitches[3] = { 768, 1024, 2560 };
    const uint32_t        src[]      = { 0xc0059b00, GMC_COPY, (1u << 30) | (16u << 22) | ((FB + R3D_COLOR) >> 10), LINEAR,
                                         (250u << 16) | 6, (0u << 16) | 0, (16u << 16) | 6 };
    int                   ok         = 1;

    threed_open_card(&ati_radeon7200_agp_device);
    wr(RADEON_SURFACE_CNTL, 0);
    wr(RADEON_SURFACE0_LOWER_BOUND, R3D_COLOR);
    for (unsigned p = 0; p < 3; p++) {
        const uint32_t pitch = pitches[p];

        wr(RADEON_SURFACE0_LOWER_BOUND + 4, R3D_COLOR + pitch * 32 - 1);
        wr(RADEON_SURFACE0_LOWER_BOUND + 8, pitch / 16);
        for (uint32_t i = 0; i < pitch * 32; i += 4)
            dev->lfb_mapping.write_l(LFB + R3D_COLOR + i, (i * 0x9e3779b1u) ^ p, dev);
        for (uint32_t i = 0; i < pitch * 32; i += 4) {
            uint32_t v;

            memcpy(&v, &dev->svga.vram[R3D_COLOR + icd_macro(pitch, i % pitch, i / pitch)], 4);
            ok &= v == ((i * 0x9e3779b1u) ^ p);
        }
    }
    CHECK(ok);
    wr(RADEON_SURFACE_CNTL, 0x100);

    /* Pixels 60 to 69 of lines 4 to 19 over two tiles and three bands. */
    memset(&dev->svga.vram[R3D_COLOR], 0, 1024 * 24);
    wr(R3D_RB3D_COLORPITCH, 256 | COLOR_MACRO);
    wr(R3D_RB3D_CNTL, 6 << RB3D_FORMAT_SHIFT);
    d3d_rect(60, 4, 70, 20, 0.5f);
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (uint32_t y = 0; y < 24; y++)
        for (uint32_t x = 0; x < 128; x++) {
            uint32_t v;

            memcpy(&v, &dev->svga.vram[R3D_COLOR + icd_macro(1024, x * 4, y)], 4);
            ok &= v == (((x >= 60) && (x < 70) && (y >= 4) && (y < 20)) ? 0xffffffff : 0);
        }
    CHECK(ok);

    /* At 8 bpp, 1024 bytes a line, bytes 250 to 265 of lines 6 to 11. */
    for (uint32_t y = 0; y < 16; y++)
        for (uint32_t x = 0; x < 1024; x++)
            dev->svga.vram[R3D_COLOR + icd_macro(1024, x, y)] = macro_byte(x, y);
    memset(dev->svga.vram, 0, 8 * 1024);
    wr(0x16e8, 0x1fff1fff); /* DEFAULT_SC_BOTTOM_RIGHT */
    cp_put(sizeof(src) / 4, src);
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (uint32_t y = 0; y < 6; y++)
        for (uint32_t x = 0; x < 16; x++)
            ok &= dev->svga.vram[y * 1024 + x] == macro_byte(250 + x, 6 + y);
    CHECK(ok);
    ati_radeon7200_agp_device.close(dev);
}

/* ATI's XP OpenGL driver's place for a byte of a colour buffer both
   macro and micro tiled (6.13.3276's atioglxx.dll, its general address
   function, decompiled): micro tiles of 16 bytes by 2 lines, their two
   lines side by side, laid out as icd_macro lays a buffer of twice the
   pitch and half the lines. */
static uint32_t
icd_macro_micro(uint32_t pitch, uint32_t xb, uint32_t y)
{
    return icd_macro(pitch * 2, (xb & 15) | ((xb & ~15u) << 1) | ((y & 1) << 4), y >> 1);
}

/* Every block lays micro tiles in macro tiles as icd_macro_micro does:
   the CPU through a SURFACEn in TILE_MODE 1 at 768 and 1024 bytes a
   line; the 3D engine's colour buffer under COLOR_MACRO and COLOR_MICRO
   at 96 pixels of 32 bits (three tiles a band, unpaired) and 256
   (paired); and the 2D engine's DST_TILE 3, as Catalyst 6.2 uploads
   Quake III's textures (trace), across a tile and a band. */
static void
macro_micro_tests(void)
{
    static const uint32_t pitches[2] = { 768, 1024 };
    static const uint32_t widths[2]  = { 96, 256 };
    const uint32_t        dst[]      = { 0xc0059b00, GMC_COPY, LINEAR, (3u << 30) | (16u << 22) | ((FB + R3D_COLOR) >> 10),
                                         (0u << 16) | 0, (120u << 16) | 14, (16u << 16) | 6 };
    int                   ok         = 1;

    threed_open_card(&ati_radeon7200_agp_device);
    wr(RADEON_SURFACE_CNTL, 0);
    wr(RADEON_SURFACE0_LOWER_BOUND, R3D_COLOR);
    for (unsigned p = 0; p < 2; p++) {
        const uint32_t pitch = pitches[p];

        wr(RADEON_SURFACE0_LOWER_BOUND + 4, R3D_COLOR + pitch * 64 - 1);
        wr(RADEON_SURFACE0_LOWER_BOUND + 8, (pitch / 16) | (1u << 16));
        for (uint32_t i = 0; i < pitch * 64; i += 4)
            dev->lfb_mapping.write_l(LFB + R3D_COLOR + i, (i * 0x9e3779b1u) ^ p, dev);
        for (uint32_t i = 0; i < pitch * 64; i += 4) {
            uint32_t v;

            memcpy(&v, &dev->svga.vram[R3D_COLOR + icd_macro_micro(pitch, i % pitch, i / pitch)], 4);
            ok &= v == ((i * 0x9e3779b1u) ^ p);
        }
    }
    CHECK(ok);
    wr(RADEON_SURFACE_CNTL, 0x100);

    /* Pixels 28 to 69 of lines 3 to 34: three tiles, three bands. */
    for (unsigned w = 0; w < 2; w++) {
        const uint32_t pitch = widths[w] * 4;

        memset(&dev->svga.vram[R3D_COLOR], 0, pitch * 48);
        wr(R3D_RB3D_COLORPITCH, widths[w] | COLOR_MACRO | COLOR_MICRO);
        wr(R3D_RB3D_CNTL, 6 << RB3D_FORMAT_SHIFT);
        d3d_rect(28, 3, 70, 35, 0.5f);
        gfx3d_guard_synchronize(dev->lane.guard);
        ok = 1;
        for (uint32_t y = 0; y < 48; y++)
            for (uint32_t x = 0; x < widths[w]; x++) {
                uint32_t v;

                memcpy(&v, &dev->svga.vram[R3D_COLOR + icd_macro_micro(pitch, x * 4, y)], 4);
                ok &= v == (((x >= 28) && (x < 70) && (y >= 3) && (y < 35)) ? 0xffffffff : 0);
            }
        CHECK(ok);
    }

    /* At 8 bpp, 1024 bytes a line: 16x6 bytes to bytes 120 to 135 of
       lines 14 to 19. */
    memset(&dev->svga.vram[R3D_COLOR], 0, 1024 * 32);
    for (uint32_t y = 0; y < 6; y++)
        for (uint32_t x = 0; x < 16; x++)
            dev->svga.vram[y * 1024 + x] = macro_byte(x, y);
    wr(0x16e8, 0x1fff1fff); /* DEFAULT_SC_BOTTOM_RIGHT */
    cp_put(sizeof(dst) / 4, dst);
    gfx3d_guard_synchronize(dev->lane.guard);
    ok = 1;
    for (uint32_t y = 0; y < 32; y++)
        for (uint32_t x = 0; x < 1024; x++) {
            const int in = (x >= 120) && (x < 136) && (y >= 14) && (y < 20);

            ok &= dev->svga.vram[R3D_COLOR + icd_macro_micro(1024, x, y)] == (in ? macro_byte(x - 120, y - 14) : 0);
        }
    CHECK(ok);
    ati_radeon7200_agp_device.close(dev);
}

/* The RV100's depth in the colour tilings RB3D_DEPTHPITCH's bits 16 and
   17 give: ATI's drivers set both on the 7000 (Catalyst 6.2's Quake III
   30200h, 6.11's OpenGL 30100h, traces) and read the buffer back at the
   colour buffer's addresses (6.13.3276's atioglxx.dll, decompiled). 16-bit
   depth, 256 pixels a line, macro, micro and both: blocks of 8 x 4 pixels
   at depths k / 80. */
static void
rv100_depth_tiling_tests(void)
{
    static const uint32_t bits[3] = { COLOR_MACRO, COLOR_MICRO, COLOR_MACRO | COLOR_MICRO };

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, ZS_Z_WRITE | (7u << ZS_Z_TEST_SHIFT)); /* 16 bits, ALWAYS */
    for (unsigned t = 0; t < 3; t++) {
        unsigned bad = 0;

        wr(R3D_RB3D_DEPTHPITCH, 256 | bits[t]);
        memset(&dev->svga.vram[R3D_DEPTH], 0, 512 * 32);
        for (int b = 0; b < 64; b++)
            d3d_rect(8 * (b % 8), 4 * (b / 8), 8 * (b % 8) + 8, 4 * (b / 8) + 4, (float) (b + 1) / 80.0f);
        gfx3d_guard_synchronize(dev->lane.guard);
        for (uint32_t y = 0; y < 32; y++)
            for (uint32_t x = 0; x < 64; x++) {
                const int      want = (int) ((float) ((y / 4) * 8 + x / 8 + 1) / 80.0f * 65535.0f + 0.5f);
                const uint32_t at   = (t == 0) ? icd_macro(512, x * 2, y)
                      : (t == 1)               ? (y >> 1) * 1024 + (x * 2 >> 4) * 32 + (y & 1) * 16 + (x * 2 & 15)
                                               : icd_macro_micro(512, x * 2, y);
                uint16_t       got;

                memcpy(&got, &dev->svga.vram[R3D_DEPTH + at], 2);
                bad += abs((int) got - want) > 2;
            }
        CHECK(bad == 0);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Direct3D's W buffer as ATI's drivers set it (XP 6.13.3276 decompiled,
   its and Windows 98 4.13.7189's traces): DEPTH_FORMAT 7, 9 or 11 under
   ZENABLE D3DZB_USEW, W0 as 1/W, the depth W = 1/W0 as a float, divided
   by SE_W0_RANGE under SE_COORD_FMT's W0_NORMALIZE (16 bits past W far
   256: W far / 256; 24 and 32 bits: W far). Red at z 0.2 and W 80, then
   green at z 0.8 and W 5: the W buffer keeps green where a Z buffer
   keeps red. The drivers' clears: W 100, D900h in 16 bits, 16-bit
   words; 4242C800h in 24 (WDEPTH.EXE). */
static void
threed_w_buffer_tests(void)
{
    const uint32_t clear[] = { 0, 16 * 16, 0 };
    const uint32_t zs      = ZS_Z_WRITE | (1u << ZS_Z_TEST_SHIFT); /* LESS */

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, zs | 7);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0xd900);
    packet3(0x32, 3, clear);
    CHECK(depth(0, 0) == 0xd900 && depth(1, 0) == 0xd900 && depth(255, 255) == 0xd900);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.2f, 1.0f / 80, 0xffff0000, 0xff000000);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.8f, 1.0f / 5, 0xff00ff00, 0xff000000);
    CHECK(px(20, 20) == 0x07e0 && depth(20, 20) == 0x9400); /* W 5: 1.25 x 2^2 */

    wr(R3D_RB3D_ZSTENCILCNTL, zs);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0xffff);
    packet3(0x32, 3, clear);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.2f, 1.0f / 80, 0xffff0000, 0xff000000);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.8f, 1.0f / 5, 0xff00ff00, 0xff000000);
    CHECK(px(20, 20) == 0xf800);

    /* W far 1000 in 16 bits: W 900 and 950 over 1000 / 256 are 230.4
       and 243.2; unscaled, both would be past 2^9 and alike */
    wr(R3D_RB3D_ZSTENCILCNTL, zs | 7);
    wr(R3D_SE_COORD_FMT, SE_XY_PRE_MULT | SE_Z_PRE_MULT | SE_W0_NORMALIZE);
    wr(R3D_SE_W0_RANGE, fl(1000.0f / 256));
    packet3(0x32, 3, clear);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.2f, 1.0f / 950, 0xffff0000, 0xff000000);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.8f, 1.0f / 900, 0xff00ff00, 0xff000000);
    CHECK(px(20, 20) == 0x07e0 && depth(20, 20) == 0xeccc);

    /* 24 bits beside the stencil byte, W far 100: W 5 over 100 is 0.05 */
    wr(R3D_RB3D_ZSTENCILCNTL, zs | 9);
    wr(R3D_SE_W0_RANGE, fl(100.0f));
    ati_lane_access(&dev->lane, R3D_DEPTH, 256 * 128 * 4);
    for (int i = 0; i < 256 * 128; i++)
        memcpy(&dev->svga.vram[R3D_DEPTH + i * 4], &(uint32_t) { 0x4242c800 }, 4);
    ati_lane_written(&dev->lane, R3D_DEPTH, 256 * 128 * 4);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.2f, 1.0f / 80, 0xffff0000, 0xff000000);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.8f, 1.0f / 5, 0xff00ff00, 0xff000000);
    CHECK(px(20, 20) == 0x07e0 && (depth32(20, 20) & 0xffffff) == 0x3d4ccc && depth32(200, 20) == 0x4242c800);

    /* 32 bits: the IEEE single */
    wr(R3D_RB3D_ZSTENCILCNTL, zs | 11);
    vram_set(R3D_DEPTH, 0xff, 256 * 128 * 4);
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.8f, 1.0f / 5, 0xff00ff00, 0xff000000);
    CHECK(depth32(20, 20) == depth32_kept(0x3d4ccccd));
    ati_radeon7000_pci_device.close(dev);
}

/* DEPTH_FORMAT 5 and 3 store Z as a float: Mesa names them 32BIT_FLOAT_Z
   and 24BIT_FLOAT_Z, nothing gives their layout, taken as the IEEE
   single and its top 24 bits under the stencil byte, as the W buffer's
   floats (inferred). Stored values order as Z does, so LESS keeps the
   nearer of two triangles. */
static void
threed_float_z_tests(void)
{
    const uint32_t write = ZS_Z_WRITE | (7u << ZS_Z_TEST_SHIFT); /* ALWAYS */
    const uint32_t less  = ZS_Z_WRITE | (1u << ZS_Z_TEST_SHIFT);

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, write | 5);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000);
    CHECK(depth32(20, 20) == 0x3f000000);
    wr(R3D_RB3D_ZSTENCILCNTL, less | 5);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.25f, 0xff00ff00);
    CHECK(px(20, 20) == 0x07e0 && depth32(20, 20) == 0x3e800000);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.75f, 0xff0000ff);
    CHECK(px(20, 20) == 0x07e0 && depth32(20, 20) == 0x3e800000);

    wr(R3D_RB3D_ZSTENCILCNTL, write | 3);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000);
    CHECK((depth32(20, 20) & 0xffffff) == 0x3f0000);
    wr(R3D_RB3D_ZSTENCILCNTL, less | 3);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.75f, 0xff0000ff);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.25f, 0xff00ff00);
    CHECK(px(20, 20) == 0x07e0 && (depth32(20, 20) & 0xffffff) == 0x3e8000);
    ati_radeon7000_pci_device.close(dev);
}

/* DEPTHPITCH's DEPTH_ENDIAN [19:18] swaps the depth's bytes in memory,
   1 within each 16-bit word, 2 end for end (Mesa radeon_reg.h; the M6
   RRG's endian converters): the depth is stored swapped, read back
   through the swap by the test, and the Z-mask's clear value too. */
static void
threed_depth_endian_tests(void)
{
    const uint32_t clear[] = { 0, 16 * 16, 0 };
    const uint32_t write   = ZS_Z_WRITE | (7u << ZS_Z_TEST_SHIFT); /* ALWAYS */
    const uint32_t less    = 1u << ZS_Z_TEST_SHIFT;
    uint16_t       d;
    uint32_t       z;

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256 | (1u << 18));
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, write);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.25f, 0xffff0000);
    d = (uint16_t) ((depth(20, 20) << 8) | (depth(20, 20) >> 8));
    CHECK(d >= 0x3ffe && d <= 0x4000);
    wr(R3D_RB3D_ZSTENCILCNTL, less);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff0000ff);
    CHECK(px(20, 20) == 0xf800);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.125f, 0xff00ff00);
    CHECK(px(20, 20) == 0x07e0);
    wr(R3D_RB3D_DEPTHCLEARVALUE, 0x1234);
    packet3(0x32, 3, clear);
    CHECK(depth(20, 20) == 0x3412);

    wr(R3D_RB3D_DEPTHPITCH, 256 | (2u << 18));
    wr(R3D_RB3D_ZSTENCILCNTL, write | 4);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.25f, 0xffff0000);
    z = depth32(20, 20);
    z = (z << 24) | ((z & 0xff00) << 8) | ((z >> 8) & 0xff00) | (z >> 24);
    CHECK(z >= 0x3fff0000 && z <= 0x40000100);
    wr(R3D_RB3D_ZSTENCILCNTL, less | 4);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff0000ff);
    CHECK(px(20, 20) == 0xf800);
    ati_radeon7000_pci_device.close(dev);
}

/* RB3D_ZPASS_DATA counts the pixels that pass the depth test from a write
   that sets it, and a write to RB3D_ZPASS_ADDR stores the count there:
   Mesa's occlusion query writes 0, draws, and gives the address of its
   next dword at each flush, adding up the dwords stored
   (radeon_queryobj.c, r100_emit_query_finish). The R3xx's ZB_ZPASS_DATA
   takes the value written as its count. Draws after the store do not
   count until the next write (modelled). */
static void
threed_zpass_tests(void)
{
    const uint32_t at   = 0x3f0000;
    uint32_t       v[3] = { 0, 0, 0 };

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    for (unsigned i = 0; i < 256 * 256; i++)
        memcpy(&dev->svga.vram[R3D_DEPTH + i * 2], &(uint16_t) { 0x8000 }, 2);
    memset(&dev->svga.vram[at], 0xee, 12);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, 1u << ZS_Z_TEST_SHIFT); /* 16 bits, LESS */
    wr(R3D_RB3D_ZPASS_DATA, 0);
    d3d_rect(8, 8, 16, 16, 0.25f);  /* 64 pass */
    d3d_rect(32, 8, 40, 16, 0.75f); /* 64 fail */
    CHECK(rd(R3D_RB3D_ZPASS_DATA) == 64);
    wr(R3D_RB3D_ZPASS_ADDR, FB + at);
    d3d_rect(8, 8, 16, 16, 0.25f);
    wr(R3D_RB3D_ZPASS_DATA, 5);
    d3d_rect(0, 0, 4, 4, 0.25f);
    wr(R3D_RB3D_ZPASS_ADDR, FB + at + 4);
    wr(R3D_RB3D_ZPASS_DATA, 0);
    wr(R3D_RB3D_ZSTENCILCNTL, 0); /* NEVER */
    d3d_rect(8, 8, 16, 16, 0.25f);
    wr(R3D_RB3D_ZPASS_ADDR, FB + at + 8);
    gfx3d_guard_synchronize(dev->lane.guard);
    memcpy(v, &dev->svga.vram[at], 12);
    CHECK(v[0] == 64 && v[1] == 21 && v[2] == 0);
    CHECK(rd(R3D_RB3D_ZPASS_ADDR) == FB + at + 8);
    ati_radeon7000_pci_device.close(dev);
}

/* Rectangle lists take three corners in any order. The 7189 GL
   driver's Z clear (ZSTENCILCNTL C0000070h: ALWAYS, written; packet
   25h, format 80000006h, VF_CNTL 30138h) lists (x1, y1), (x1, y2),
   (x2, y1); the XP in-box driver's (x2, y1), (x1, y1), (x1, y2); the
   DRM's clears (x1, y1), (x1, y2), (x2, y2). Each fills the rectangle
   and nothing past it. */
static void
threed_rect_tests(void)
{
    static const float corners[3][3][2] = {
        { { 0.0f, 0.0f },   { 0.0f, 64.0f }, { 128.0f, 0.0f }  },
        { { 128.0f, 0.0f }, { 0.0f, 0.0f },  { 0.0f, 64.0f }   },
        { { 0.0f, 0.0f },   { 0.0f, 64.0f }, { 128.0f, 64.0f } },
    };

    threed_open();
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, 0xc0000070);
    for (unsigned r = 0; r < 3; r++) {
        uint32_t p[2 + 3 * 7] = { 0x80000006, 0x00030138 };

        for (unsigned k = 0; k < 3; k++) {
            uint32_t *v = &p[2 + k * 7];

            v[0] = fl(corners[r][k][0]);
            v[1] = fl(corners[r][k][1]);
            v[2] = fl(1.0f);
            v[3] = v[4] = v[5] = fl(0.5f);
            v[6]               = fl(1.0f);
        }
        memset(&dev->svga.vram[R3D_DEPTH], 0, 256 * 256 * 2);
        packet3(0x25, sizeof(p) / 4, p);
        CHECK(depth(1, 1) == 0xffff && depth(126, 1) == 0xffff && depth(1, 62) == 0xffff && depth(126, 62) == 0xffff);
        CHECK(depth(130, 10) == 0 && depth(10, 66) == 0);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* The blend factors in either encoding, the alpha test, the auxiliary
   scissors, fog and a blend stage of TFACTOR. */
static void
threed_pixel_tests(void)
{
    static const uint32_t over[2] = { 0x06050000, 0x27260000 }; /* SRCALPHA, INVSRCALPHA: Direct3D's, GL's */

    threed_open();
    for (unsigned e = 0; e < 2; e++) {
        wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
        d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000);
        wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_ALPHA_BLEND);
        wr(R3D_RB3D_BLENDCNTL, over[e]);
        d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0x8000ff00);
        CHECK(near565(px(20, 20), 127, 128, 0));
    }

    /* PP_MISC: GREATER than 80h */
    wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
    wr(R3D_PP_CNTL, PP_ALPHA_TEST);
    wr(R3D_PP_MISC, 0x00000580);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0x40ffffff);
    CHECK(near565(px(20, 20), 127, 128, 0));
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xc0ffffff);
    CHECK(px(20, 20) == 0xffff);

    /* Inside scissor 0, its corners inclusive; then outside it. */
    wr(R3D_PP_CNTL, 0);
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    wr(R3D_SCISSOR_TL(0), (10u << 16) | 10);
    wr(R3D_SCISSOR_BR(0), (19u << 16) | 19);
    wr(R3D_AUX_SCISSOR_CNTL, 0x10000000);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(px(10, 10) == 0xffff && px(19, 19) == 0xffff && px(9, 10) == 0 && px(20, 19) == 0 && px(15, 20) == 0);
    wr(R3D_AUX_SCISSOR_CNTL, 0x11000000);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff0000ff);
    CHECK(px(15, 15) == 0xffff && px(9, 10) == 0x001f && px(20, 19) == 0x001f);
    wr(R3D_AUX_SCISSOR_CNTL, 0);

    /* RE_TOP_LEFT under PP_CNTL's SCISSOR_ENABLE only, RE_WIDTH_HEIGHT
       always: Catalyst 7189 clears the bit with a small draw's corner
       left in RE_TOP_LEFT, then draws 3DMark2000's scene (register
       snapshots). */
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    wr(R3D_RE_TOP_LEFT, (10u << 16) | 10);
    wr(R3D_RE_WIDTH_HEIGHT, (19u << 16) | 19);
    wr(R3D_PP_CNTL, PP_SCISSOR);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(px(10, 10) == 0xffff && px(19, 19) == 0xffff && px(9, 10) == 0 && px(10, 9) == 0 && px(20, 19) == 0);
    wr(R3D_PP_CNTL, 0);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff0000ff);
    CHECK(px(5, 5) == 0x001f && px(19, 19) == 0x001f && px(20, 19) == 0 && px(19, 20) == 0);
    wr(R3D_RE_TOP_LEFT, 0);
    wr(R3D_RE_WIDTH_HEIGHT, (255u << 16) | 255);

    /* Direct3D's fog in the specular alpha, towards PP_FOG_COLOR. */
    wr(R3D_PP_CNTL, PP_FOG);
    wr(R3D_PP_FOG_COLOR, 0x060000ff);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000, 0x00000000);
    CHECK(px(20, 20) == 0x001f);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000, 0xff000000);
    CHECK(px(20, 20) == 0xf800);

    /* Stage 0: TFACTOR times the diffuse colour. */
    wr(R3D_PP_CNTL, PP_BLEND_ENABLE(0));
    wr(R3D_PP_TFACTOR(0), 0xff804020);
    wr(R3D_PP_TXCBLEND(0), 0x00800088);
    wr(R3D_PP_TXABLEND(0), 0x00800024);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(near565(px(20, 20), 0x80, 0x40, 0x20));
    ati_radeon7000_pci_device.close(dev);
}

/* Vertex fog under FOG_USE 0: Mesa writes PP_FOG_COLOR's source 0 for
   its vertex fog, "unused for vertex fog" [Mesa radeon_state_init.c],
   and puts the fog factor in the specular alpha [radeon_swtcl.c], so
   the factor is the specular alpha there. */
static void
threed_fog_source_tests(void)
{
    threed_open();
    wr(R3D_PP_CNTL, PP_FOG);
    wr(R3D_PP_FOG_COLOR, 0x000000ff);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000, 0x00000000);
    CHECK(px(20, 20) == 0x001f);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000, 0xff000000);
    CHECK(px(20, 20) == 0xf800);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.5f, 0xffff0000, 0x80000000);
    CHECK(near565(px(20, 20), 0x80, 0, 0x7f));
    ati_radeon7000_pci_device.close(dev);
}

/* Table fog as ATI's XP Direct3D driver loads it (SetupFogTable and
   Rad1SetRenderStateToHw, decompiled): FOG_TABLE_INDEX (1D50h) 0, then
   the 256 entries a FOG_TABLE_DATA (1D54h) write each, the index moving
   on, and PP_FOG_COLOR's FOG_TABLE [24] with FOG_USE 0. Under a Z
   buffer entry i is the fog at depth i/255, FFh none. Entries 0-127 FFh,
   the rest 0: red at z 0.25 though the specular alpha says fog, the
   fog's blue at 0.75 though it says none. Index 64 and 64 entries of 0
   fog z 0.375 too, not 0.125. FOG_USE 3 keeps the specular alpha
   (modelled: no driver sets it with FOG_TABLE). Under its W buffer
   (DEPTH_FORMAT 7, 9, 11) the driver fills entry i for W = i/255 of the
   far plane, writes the far plane to SE_W0_RANGE and sets SE_COORD_FMT's
   W0_NORMALIZE: the table read at W over SE_W0_RANGE. Linear fog from W
   0 to 100 (entry i 255 - i): W 25 and 75 at one z fog a quarter and
   three quarters, and a triangle from W 10 to W 90 across 128 pixels
   its perspective-correct W 18 at the middle, not 50. */
static void
threed_fog_table_tests(void)
{
    const uint32_t ramp[] = { VF_D3D, VF_TRIS | (3u << VF_NUM_SHIFT),
                              fl(0.0f), fl(0.0f), fl(0.5f), fl(1.0f / 10), 0xffff0000, 0xff000000,
                              fl(128.0f), fl(0.0f), fl(0.5f), fl(1.0f / 90), 0xffff0000, 0xff000000,
                              fl(0.0f), fl(128.0f), fl(0.5f), fl(1.0f / 10), 0xffff0000, 0xff000000 };

    threed_open();
    wr(R3D_FOG_TABLE_INDEX, 0);
    for (unsigned i = 0; i < 256; i++)
        wr(R3D_FOG_TABLE_DATA, (i < 128) ? 0xff : 0);
    wr(R3D_PP_CNTL, PP_FOG);
    wr(R3D_PP_FOG_COLOR, 0x010000ff);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.25f, 0xffff0000, 0x00000000);
    CHECK(px(20, 20) == 0xf800);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.75f, 0xffff0000, 0xff000000);
    CHECK(px(20, 20) == 0x001f);

    wr(R3D_FOG_TABLE_INDEX, 64);
    for (unsigned i = 0; i < 64; i++)
        wr(R3D_FOG_TABLE_DATA, 0);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.125f, 0xffff0000, 0xff000000);
    CHECK(px(20, 20) == 0xf800);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.375f, 0xffff0000, 0xff000000);
    CHECK(px(20, 20) == 0x001f);
    wr(R3D_PP_FOG_COLOR, 0x070000ff);
    d3d_lit(0.0f, 0.0f, 100.0f, 0.375f, 0xffff0000, 0xff000000);
    CHECK(px(20, 20) == 0xf800);

    wr(R3D_FOG_TABLE_INDEX, 0);
    for (unsigned i = 0; i < 256; i++)
        wr(R3D_FOG_TABLE_DATA, 255 - i);
    wr(R3D_PP_FOG_COLOR, 0x010000ff);
    wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
    wr(R3D_RB3D_DEPTHPITCH, 256);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_Z);
    wr(R3D_RB3D_ZSTENCILCNTL, (7u << ZS_Z_TEST_SHIFT) | 9); /* ALWAYS, 24-bit W */
    wr(R3D_SE_COORD_FMT, SE_XY_PRE_MULT | SE_Z_PRE_MULT | SE_W0_NORMALIZE);
    wr(R3D_SE_W0_RANGE, fl(100.0f));
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.5f, 1.0f / 25, 0xffff0000, 0xff000000);
    CHECK(near565(px(20, 20), 0xbf, 0, 0x40));
    d3d_vertex_w(0.0f, 0.0f, 100.0f, 0.5f, 1.0f / 75, 0xffff0000, 0xff000000);
    CHECK(near565(px(20, 20), 0x40, 0, 0xbf));
    packet3(0x29, sizeof(ramp) / 4, ramp);
    CHECK(near565(px(63, 2), 0xd1, 0, 0x2e));
    ati_radeon7000_pci_device.close(dev);
}

/* Every pixel of the RGB565 colour buffer as v. */
static void
fill565(uint16_t v)
{
    gfx3d_guard_synchronize(dev->lane.guard);
    for (unsigned i = 0; i < 256 * 256; i++)
        memcpy(&dev->svga.vram[R3D_COLOR + i * 2], &v, 2);
}

/* The polygon stipple: the RAM's 32 rows, loaded from RE_STIPPLE_ADDR
   through RE_STIPPLE_DATA, a pixel kept where row (y + Y_OFFSET) & 31
   has column (x + X_OFFSET) & 31's bit set (RE_MISC [12:8] and [4:0]),
   bit c for column c, or bit 31 - c in big bit order [16]. */

static void
threed_stipple_tests(void)
{
    uint32_t gl[4 + 32] = { 0x00010731, 0, 0, 0x001f8733 };

    threed_open();

    /* As ATI's Direct3D driver loads D3DRS_STIPPLEPATTERN00-31: the
       address, 0, then each row by itself, RE_MISC as reset. Row r keeps
       column r alone. */
    wr(R3D_RE_STIPPLE_ADDR, 0);
    for (unsigned r = 0; r < 32; r++)
        wr(R3D_RE_STIPPLE_DATA, 1u << r);
    fill565(0);
    wr(R3D_PP_CNTL, PP_STIPPLE);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(px(5, 5) == 0xffff && px(37, 5) == 0xffff && px(6, 38) == 0xffff);
    CHECK(px(6, 5) == 0 && px(26, 5) == 0 && px(5, 6) == 0);

    /* Big bit order, offset 2 across and 3 down: row 8 at y 5 keeps bit
       8, column 23, at x 21. */
    wr(R3D_RE_MISC, 0x00010302);
    fill565(0);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(px(21, 5) == 0xffff && px(53, 5) == 0xffff);
    CHECK(px(5, 5) == 0 && px(22, 5) == 0 && px(26, 5) == 0);

    /* As ATI's OpenGL driver draws a glBitmap at (40, 20): the offsets
       at 1CC4h with the address, -40 and -20, the bitmap's top row at 0
       sent in one burst, bit 31 its first column. Row k keeps column k. */
    gl[1] = 0x00010000 | ((-20u & 31) << 8) | (-40u & 31);
    for (unsigned r = 0; r < 32; r++)
        gl[4 + r] = 0x80000000u >> r;
    cp_put(36, gl);
    CHECK(rd(R3D_RE_MISC) == gl[1]);
    fill565(0);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(px(40, 20) == 0xffff && px(47, 27) == 0xffff && px(8, 20) == 0xffff);
    CHECK(px(41, 20) == 0 && px(40, 21) == 0 && px(21, 5) == 0);

    /* Off, every pixel. */
    wr(R3D_PP_CNTL, 0);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xffffffff);
    CHECK(px(41, 20) == 0xffff);
    ati_radeon7000_pci_device.close(dev);
}

/* A white Direct3D line from (x0, y) to (x1, y), without its last
   pixel. */
static void
d3d_line(float x0, float x1, float y)
{
    const uint32_t p[] = { VF_D3D, (VF_TRIS & ~0xfu) | 2 | (2u << VF_NUM_SHIFT),
                           fl(x0), fl(y), fl(0.5f), fl(1.0f), 0xffffffff, 0xff000000,
                           fl(x1), fl(y), fl(0.5f), fl(1.0f), 0xffffffff, 0xff000000 };

    packet3(0x29, sizeof(p) / 4, p);
}

/* Whether pixel i of the line from x = 4 on row y is lit for i < n
   exactly where want(i) is set. */
static int
line_lit(int y, unsigned n, int (*want)(unsigned))
{
    int ok = 1;

    for (unsigned i = 0; i < n; i++)
        ok &= (px(4 + (int) i, y) == 0xffff) == !!want(i);
    return ok;
}

static int
want_little(unsigned i)
{
    return (0x00f3 >> ((i / 2 + 4) % 16)) & 1; /* pattern F3h, each bit 2 pixels, from pointer 4 */
}

static int
want_big_3(unsigned i)
{
    return ((3 + i) % 16) == 15 || ((3 + i) % 16) <= 1; /* C001h big: pointers 0, 1 and 15, from 3 */
}

static int
want_big_1(unsigned i)
{
    return ((1 + i) % 16) == 15 || ((1 + i) % 16) <= 1; /* the same from 1 */
}

static int
want_count(unsigned i)
{
    return i == 0; /* pointer 0 alone, its third pixel first */
}

static int
want_all(unsigned i)
{
    (void) i;
    return 1;
}

/* PP_CNTL's PATTERN_ENABLE: pointer p reading RE_LINE_PATTERN's bit p,
   or 15 - p in big order, for its repeat count of pixels (0: 256), from
   RE_LINE_STATE's pointer and count, the count n the pointer's n-th
   pixel, or from the start pointer at each line under AUTO_RESET;
   RE_LINE_STATE keeps the place a line leaves for the next. */
static void
threed_line_pattern_tests(void)
{
    threed_open();
    fill565(0);
    wr(R3D_PP_CNTL, PP_PATTERN);

    /* AUTO_RESET from start pointer 4, repeat 2: 32 pixels, back to 4. */
    wr(R3D_RE_LINE_PATTERN, RE_LINE_AUTO_RESET | (4 << 24) | (2 << 16) | 0x00f3);
    wr(R3D_RE_LINE_STATE, 0x0507);
    d3d_line(4.25f, 36.25f, 10.25f);
    CHECK(line_lit(10, 32, want_little) && px(36, 10) == 0);
    CHECK(rd(R3D_RE_LINE_STATE) == 0x0104);

    /* Big order from RE_LINE_STATE's pointer 3, count 1: 30 pixels leave
       pointer 1, where the next line goes on. */
    wr(R3D_RE_LINE_PATTERN, RE_LINE_BIG_ORDER | (1 << 16) | 0xc001);
    wr(R3D_RE_LINE_STATE, 0x0103);
    d3d_line(4.25f, 34.25f, 20.25f);
    CHECK(line_lit(20, 30, want_big_3));
    CHECK(rd(R3D_RE_LINE_STATE) == 0x0101);
    d3d_line(4.25f, 34.25f, 22.25f);
    CHECK(line_lit(22, 30, want_big_1));

    /* Count 3 of repeat 3: one pixel left at pointer 0; 32 pixels leave
       pointer 11, count 2. */
    wr(R3D_RE_LINE_PATTERN, (3 << 16) | 0x0001);
    wr(R3D_RE_LINE_STATE, 0x0300);
    d3d_line(4.25f, 36.25f, 30.25f);
    CHECK(line_lit(30, 32, want_count));
    CHECK(rd(R3D_RE_LINE_STATE) == 0x020b);

    /* Repeat 0 holds pointer 0 for 256 pixels: count 33 after 32. */
    wr(R3D_RE_LINE_PATTERN, RE_LINE_AUTO_RESET | 0x0001);
    d3d_line(4.25f, 36.25f, 34.25f);
    CHECK(line_lit(34, 32, want_all));
    CHECK(rd(R3D_RE_LINE_STATE) == 0x2100);

    /* Off: every pixel under any pattern, RE_LINE_STATE as it was. */
    wr(R3D_RE_LINE_PATTERN, RE_LINE_AUTO_RESET | (1 << 16) | 0x5555);
    wr(R3D_PP_CNTL, 0);
    d3d_line(4.25f, 36.25f, 40.25f);
    CHECK(line_lit(40, 32, want_all));
    CHECK(rd(R3D_RE_LINE_STATE) == 0x2100);
    ati_radeon7000_pci_device.close(dev);
}

/* A white Direct3D point at (x, y). */
static void
d3d_point(float x, float y)
{
    const uint32_t p[] = { VF_D3D, (VF_TRIS & ~0xfu) | 1 | (1u << VF_NUM_SHIFT),
                           fl(x), fl(y), fl(0.5f), fl(1.0f), 0xffffffff, 0xff000000 };

    packet3(0x29, sizeof(p) / 4, p);
}

/* An RGB565 pixel neither black nor white. */
static int
partial565(uint16_t v)
{
    return (v != 0) && (v != 0xffff);
}

/* PP_CNTL's ANTI_ALIAS [25:24] as Mesa's radeonEnable sets it for
   GL_LINE_SMOOTH (1) and GL_POLYGON_SMOOTH (2), under GL's SRC_ALPHA,
   ONE_MINUS_SRC_ALPHA blend: white over black, a pixel the edge or line
   half covers draws grey, where the hard edge draws it whole or not at
   all. Each code smooths its own primitives; no code smooths points. */
static void
threed_anti_alias_tests(void)
{
    threed_open();
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_ALPHA_BLEND);
    wr(R3D_RB3D_BLENDCNTL, 0x27260000);

    /* Hard: the diagonal x + y = 48 through (24, 24)'s centre and the top
       edge through row 4's centres draw those pixels whole or not. */
    fill565(0);
    d3d_triangle(4.0f, 4.0f, 40.0f, 0.5f, 0xffffffff);
    CHECK(!partial565(px(24, 24)) && px(10, 4) == 0xffff && px(23, 23) == 0xffff && px(25, 25) == 0);

    /* Polygons: half of each such pixel, inside white, outside black. */
    wr(R3D_PP_CNTL, PP_AA_POLYGONS);
    fill565(0);
    d3d_triangle(4.0f, 4.0f, 40.0f, 0.5f, 0xffffffff);
    CHECK(partial565(px(24, 24)) && near565(px(10, 4), 128, 128, 128) && near565(px(4, 10), 128, 128, 128));
    CHECK(px(23, 23) == 0xffff && px(25, 25) == 0);

    /* A line along y = 10.5 between rows 10 and 11: polygon smoothing
       leaves it one hard row; line smoothing gives each row its half. */
    fill565(0);
    d3d_line(4.0f, 36.0f, 10.5f);
    CHECK(!partial565(px(20, 10)) && !partial565(px(20, 11)) && (px(20, 10) != px(20, 11)));
    wr(R3D_PP_CNTL, PP_AA_LINES);
    fill565(0);
    d3d_line(4.0f, 36.0f, 10.5f);
    CHECK(near565(px(20, 10), 128, 128, 128) && near565(px(20, 11), 128, 128, 128) && px(20, 9) == 0 && px(20, 12) == 0);

    /* Line smoothing leaves polygons hard. */
    fill565(0);
    d3d_triangle(4.0f, 4.0f, 40.0f, 0.5f, 0xffffffff);
    CHECK(!partial565(px(24, 24)) && px(10, 4) == 0xffff);

    /* Both codes: a point is its one pixel. */
    wr(R3D_PP_CNTL, PP_AA_LINES | PP_AA_POLYGONS);
    fill565(0);
    d3d_point(50.0f, 50.0f);
    CHECK(px(50, 50) == 0xffff && px(49, 50) == 0 && px(51, 50) == 0 && px(50, 49) == 0 && px(50, 51) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* RB3D_CNTL's ROP_ENABLE with RB3D_ROPCNTL [11:8] as ATI's OpenGL driver
   writes glLogicOp: bit (s << 1 | d) of the operation on each bit of
   the colour and the destination, XOR 6, COPY_INVERTED 3, COPY 12. */
static void
threed_rop_tests(void)
{
    const uint16_t d = 0x5a3c;
    const uint16_t s = 0x07e0; /* green */

    threed_open();
    fill565(d);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_ROP);
    wr(R3D_RB3D_ROPCNTL, 6u << 8);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff00ff00);
    CHECK(px(20, 20) == (s ^ d) && px(120, 120) == d);
    wr(R3D_RB3D_ROPCNTL, 3u << 8);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff00ff00);
    CHECK(px(20, 20) == (uint16_t) ~s);
    wr(R3D_RB3D_ROPCNTL, 12u << 8);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff00ff00);
    CHECK(px(20, 20) == s);

    /* Off: the colour, whatever RB3D_ROPCNTL says. */
    fill565(d);
    wr(R3D_RB3D_ROPCNTL, 6u << 8);
    wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
    d3d_triangle(0.0f, 0.0f, 100.0f, 0.5f, 0xff00ff00);
    CHECK(px(20, 20) == s);
    ati_radeon7000_pci_device.close(dev);
}

/* RB3D_CNTL COLOR_FORMAT [13:10] 3 ARGB1555, 7 RGB332, 8 Y8, 9 RGB8 and
   15 ARGB4444 (Mesa radeon_reg.h, RADEON_COLOR_FORMAT_*; the DDX renders
   to 1555, radeon_exa_render.c RADEONGetDestFormat): a flat triangle's
   colour packed as each names its fields, alpha included, a grey's
   level in Y8, the red byte in RGB8. Values every format holds
   exactly. */
static void
threed_color_format_tests(void)
{
    static const struct {
        unsigned f, bytes;
        uint32_t argb[2], want[2];
    } cases[] = {
        { 3,  2, { 0xffff0000, 0x0000ffff }, { 0xfc00, 0x03ff } },
        { 7,  1, { 0xffff0000, 0x0000ffff }, { 0xe0, 0x1f }     },
        { 8,  1, { 0xff808080, 0xff404040 }, { 0x80, 0x40 }     },
        { 9,  1, { 0xff336699, 0x00ccaa55 }, { 0x33, 0xcc }     },
        { 15, 2, { 0xffff0000, 0x0000ffff }, { 0xff00, 0x00ff } },
    };

    threed_open();
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        wr(R3D_RB3D_CNTL, cases[k].f << RB3D_FORMAT_SHIFT);
        for (unsigned c = 0; c < 2; c++) {
            uint32_t got = 0;

            d3d_triangle(0.0f, 0.0f, 40.0f, 0.5f, cases[k].argb[c]);
            gfx3d_guard_synchronize(dev->lane.guard);
            memcpy(&got, &dev->svga.vram[R3D_COLOR + (10 * 256 + 10) * cases[k].bytes], cases[k].bytes);
            CHECK(got == cases[k].want[c]);
        }
    }
    ati_radeon7000_pci_device.close(dev);
}

/* COLORPITCH's COLOR_ENDIAN [19:18] swaps the colour's bytes in memory,
   1 within each 16-bit word, 2 end for end (Mesa radeon_reg.h; the M6
   RRG's endian converters), a blend reading the destination back
   through the swap. An RGB565 pixel under the dword swap lies in the
   other half of its dword, its bytes turned. */
static void
threed_color_endian_tests(void)
{
    static const uint32_t want[2][2] = {
        { 0x40ff4040, 0x80ff8080 }, /* word swap: ARGB 40h, then 80h */
        { 0x404040ff, 0x808080ff }  /* dword swap */
    };
    int ok = 1;

    threed_open();
    wr(R3D_RB3D_BLENDCNTL, 0x21210000); /* ONE, ONE */
    for (unsigned k = 0; k < 2; k++) {
        wr(R3D_RB3D_COLORPITCH, 256 | ((k + 1) << 18));
        wr(R3D_RB3D_CNTL, 6 << RB3D_FORMAT_SHIFT);
        d3d_triangle(0.0f, 0.0f, 40.0f, 0.5f, 0xff404040);
        ok &= color_of(10, 10, 4) == want[k][0];
        wr(R3D_RB3D_CNTL, (6 << RB3D_FORMAT_SHIFT) | RB3D_ALPHA_BLEND);
        d3d_triangle(0.0f, 0.0f, 40.0f, 0.5f, 0x7f404040);
        ok &= color_of(10, 10, 4) == want[k][1];
    }
    CHECK(ok);

    wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 4);
    d3d_rect(10, 10, 11, 11, 0.5f);
    CHECK(px(10, 10) == 0 && px(11, 10) == 0xffff);
    wr(R3D_RB3D_COLORPITCH, 256 | (1u << 18));
    d3d_triangle(0.0f, 0.0f, 40.0f, 0.5f, 0xffff0000);
    CHECK(px(5, 5) == 0x00f8);
    ati_radeon7000_pci_device.close(dev);
}

/* EXA's composite rectangle as the DDX sends it (radeon_exa_render.c,
   RadeonCompositeTile; trace VF_CNTL 004E01B8h): a 3D_DRAW_IMMD
   RECT_LIST of the corners (x0, y1), (x1, y1) and (x1, y0), each X, Y
   and the sets' S and T, every set spanning 0 to 1 over the
   rectangle. */
static void
exa_rect(float x0, float y0, float x1, float y1, unsigned sets)
{
    static const int c[3][2] = {
        { 0, 1 },
        { 1, 1 },
        { 1, 0 }
    };
    const unsigned size = 2 + 2 * sets;
    uint32_t       p[2 + 3 * 6];

    p[0] = VF_ST0 | ((sets > 1) ? VF_ST1 : 0);
    p[1] = (VF_TRIS & ~VF_PRIM_MASK) | 8 | (3u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 3; v++) {
        uint32_t *d = &p[2 + size * v];

        d[0] = fl(c[v][0] ? x1 : x0);
        d[1] = fl(c[v][1] ? y1 : y0);
        for (unsigned k = 0; k < sets; k++) {
            d[2 + 2 * k] = fl((float) c[v][0]);
            d[3 + 2 * k] = fl((float) c[v][1]);
        }
    }
    packet3(0x29, 2 + 3 * size, p);
}

/* Byte (x, y) of threed_a8_mask_tests' 16x8 mask after its glyph: the
   glyph's 8x4 coverage, 32 u + 8 v, added at (4, 2) to the 20h it
   held, held at FFh. */
static unsigned
a8_mask_byte(unsigned x, unsigned y)
{
    if ((x < 4) || (x >= 12) || (y < 2) || (y >= 6))
        return 0x20;
    return MIN(0xff, (x - 4) * 32 + (y - 2) * 8 + 0x20);
}

/* An anti-aliased glyph as the X server's EXA draws it on the R100
   (xf86-video-ati 6.13.1 radeon_exa_render.c, R100PrepareComposite;
   trace of an Xft xterm). The glyph's coverage, an A8 picture read as
   I8 with ALPHA_IN_MAP, is added (RB3D_BLENDCNTL 21210000h) into an A8
   mask in COLOR_FORMAT 9 (RB3D_CNTL 2401h), the DDX routing its alpha
   into the colour (TXCBLEND 0081000Bh); then a solid source times the
   mask on unit 1 (TXFORMAT_1 010000C0h, TXCBLEND 008001AAh) goes over
   an RGB565 target (27210000h). The mask holds the coverage plus what
   it held, and each pixel the source weighed by the mask. */
static void
threed_a8_mask_tests(void)
{
    const uint32_t mask  = R3D_TEX + 0x10000; /* 64 bytes a line */
    const uint32_t solid = R3D_TEX + 0x20000;
    const uint32_t red   = 0xffff0000;
    int            ok    = 1;

    threed_open();
    for (unsigned v = 0; v < 4; v++)
        for (unsigned u = 0; u < 8; u++)
            dev->svga.vram[R3D_TEX + v * 32 + u] = (uint8_t) (u * 32 + v * 8);
    memset(&dev->svga.vram[mask], 0x20, 64 * 8);
    memcpy(&dev->svga.vram[solid], &red, 4);
    fill565(0x001f);

    wr(R3D_SE_CNTL, 0x9800021e); /* the DDX's */
    wr(R3D_SE_COORD_FMT, SE_XY_PRE_MULT);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0x11000000); /* clamp to the last texel */
    wr(R3D_PP_TXFORMAT(0), 0xc0);       /* I8, ALPHA_IN_MAP, NON_POWER2 */
    wr(R3D_PP_TEX_SIZE(0), 7 | (3u << 16));
    wr(R3D_PP_TEX_PITCH(0), 32 - 32);
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
    wr(R3D_PP_TXCBLEND(0), 0x0081000b); /* T0 alpha times 1 */
    wr(R3D_PP_TXABLEND(0), 0x00810005);
    wr(R3D_RB3D_CNTL, (9 << RB3D_FORMAT_SHIFT) | RB3D_ALPHA_BLEND);
    wr(R3D_RB3D_COLOROFFSET, FB + mask);
    wr(R3D_RB3D_COLORPITCH, 64);
    wr(R3D_RB3D_BLENDCNTL, 0x21210000); /* ONE, ONE: PictOpAdd */
    wr(R3D_RE_WIDTH_HEIGHT, (8u << 16) | 64);
    exa_rect(4.0f, 2.0f, 12.0f, 6.0f, 1);
    gfx3d_guard_synchronize(dev->lane.guard);
    for (unsigned y = 0; y < 8; y++)
        for (unsigned x = 0; x < 64; x++)
            ok &= dev->svga.vram[mask + y * 64 + x] == ((x < 16) ? a8_mask_byte(x, y) : 0x20);
    CHECK(ok);

    /* Unit 0 the 1x1 source, repeated; unit 1 the mask, from set 1. */
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 0x46); /* ARGB8888, ALPHA_IN_MAP, 1x1 */
    wr(R3D_PP_TXOFFSET(0), FB + solid);
    wr(R3D_PP_TXFILTER(1), 0x11000000);
    wr(R3D_PP_TXFORMAT(1), 0x010000c0); /* I8, ALPHA_IN_MAP, NON_POWER2, set 1 */
    wr(R3D_PP_TEX_SIZE(1), 15 | (7u << 16));
    wr(R3D_PP_TEX_PITCH(1), 64 - 32);
    wr(R3D_PP_TXOFFSET(1), FB + mask);
    wr(R3D_PP_TXCBLEND(0), 0x008001aa); /* T0 colour times T1 alpha */
    wr(R3D_PP_TXABLEND(0), 0x00800065);
    wr(R3D_RB3D_CNTL, (4 << RB3D_FORMAT_SHIFT) | RB3D_ALPHA_BLEND);
    wr(R3D_RB3D_COLOROFFSET, FB + R3D_COLOR);
    wr(R3D_RB3D_COLORPITCH, 256);
    wr(R3D_RB3D_BLENDCNTL, 0x27210000); /* ONE, INV_SRC_ALPHA: PictOpOver */
    wr(R3D_RE_WIDTH_HEIGHT, (255u << 16) | 255);
    exa_rect(20.0f, 10.0f, 36.0f, 18.0f, 2);
    ok = 1;
    for (unsigned y = 0; y < 8; y++)
        for (unsigned x = 0; x < 16; x++) {
            const int m = (int) a8_mask_byte(x, y);

            ok &= near565(px((int) x + 20, (int) y + 10), m, 0, 255 - m);
        }
    CHECK(ok && (px(19, 10) == 0x001f) && (px(36, 17) == 0x001f));
    ati_radeon7000_pci_device.close(dev);
}

/* A white quad from (0, 0) to (side, side) of two Direct3D triangles,
   each corner at a reciprocal W of rhw, with sets coordinate sets: set
   k's S and T the corner's, 0 or 1, plus off[k]. */
static void
d3d_textured_quad(float side, unsigned sets, const float *off, float rhw)
{
    static const float c[6][2] = {
        { 0, 0 },
        { 1, 0 },
        { 0, 1 },
        { 1, 0 },
        { 1, 1 },
        { 0, 1 }
    };
    static const uint32_t set_bits[3] = { VF_ST0, VF_ST1, VF_ST2 };
    const unsigned        size        = 6 + 2 * sets;
    uint32_t              p[2 + 6 * 12];

    p[0] = VF_D3D;
    for (unsigned k = 0; k < sets; k++)
        p[0] |= set_bits[k];
    p[1] = VF_TRIS | (6u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 6; v++) {
        uint32_t *d = &p[2 + size * v];

        d[0] = fl(c[v][0] * side);
        d[1] = fl(c[v][1] * side);
        d[2] = fl(0.5f);
        d[3] = fl(rhw);
        d[4] = 0xffffffff;
        d[5] = 0xff000000;
        for (unsigned k = 0; k < sets; k++) {
            d[6 + 2 * k] = fl(c[v][0] + off[k]);
            d[7 + 2 * k] = fl(c[v][1] + off[k]);
        }
    }
    packet3(0x29, 2 + 6 * size, p);
}

/* Texel (u, v) of a texture of side texels as RGB565: u, v and 1, red
   halved past 32. */
static uint16_t
texel565(unsigned u, unsigned v, unsigned side)
{
    return (uint16_t) ((((side > 32) ? (u >> 1) : u) << 11) | (v << 5) | 1);
}

/* An RGB565 level of side x side texels at offset in 16-byte by 2-line
   micro tiles, a row 16 bytes at least. */
static void
micro_level(uint32_t offset, unsigned side)
{
    const uint32_t pitch = MAX(side * 2, 16);

    for (unsigned v = 0; v < side; v++)
        for (unsigned u = 0; u < side; u++) {
            const uint16_t texel = texel565(u, v, side);
            const uint32_t at    = (v >> 1) * pitch * 2 + (u * 2 / 16) * 32 + (v & 1) * 16 + (u * 2) % 16;

            memcpy(&dev->svga.vram[offset + at], &texel, 2);
        }
}

/* Each pixel of the side x side square has the texel it covers. */
static int
level_drawn(unsigned side)
{
    int ok = 1;

    for (unsigned y = 0; y < side; y++)
        for (unsigned x = 0; x < side; x++)
            ok &= px((int) x, (int) y) == texel565(x, y, side);
    return ok;
}

/* Texture unit 0 through blend stage 0: a 16x16 RGB565 texture tiled in
   16-byte by 2-line micro tiles, each texel read where it lies. */
static void
threed_texture_tests(void)
{
    const float off[1] = { 0.0f };

    threed_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12)); /* RGB565, 16x16 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);        /* micro tiled */
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);                 /* T0 colour times 1 */
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(level_drawn(16));
    ati_radeon7000_pci_device.close(dev);
}

/* FPSPEC and FPFOG sit after the diffuse colour and before the texture
   sets, as Mesa's TCL arrays send them: the position and normal, colour
   0, FPSPEC, FPFOG, then the coordinates (Mesa radeon_maos_arrays.c,
   radeonEmitArrays). A vertex of X Y Z W, R G B A, the specular R G B,
   the fog and S T. Under PP_SPECULAR, diffuse (0.5, 0, 0) and specular
   (0, 0.5, 0) draw (128, 128, 0); with unit 0 on, S and T after the fog
   pick texel (5, 9) of the 16x16 texture. */
static void
threed_vertex_order_tests(void)
{
    uint32_t p[2 + 3 * 14];

    threed_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12));
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    p[0] = VF_Z | VF_W0 | VF_FPCOLOR | VF_FPALPHA | VF_FPSPEC | VF_FPFOG | VF_ST0;
    p[1] = VF_TRIS | (3u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 3; v++) {
        const uint32_t d[14] = { fl((v == 1) ? 64.0f : 0.0f), fl((v == 2) ? 64.0f : 0.0f), fl(0.5f), fl(1.0f),
                                 fl(0.5f), 0, 0, fl(1.0f), /* diffuse */
                                 0, fl(0.5f), 0,           /* specular */
                                 fl(0.25f),                /* fog */
                                 fl(5.5f / 16.0f), fl(9.5f / 16.0f) };

        memcpy(&p[2 + 14 * v], d, sizeof(d));
    }
    wr(R3D_PP_CNTL, PP_SPECULAR);
    packet3(0x29, sizeof(p) / 4, p);
    CHECK(near565(px(10, 10), 128, 128, 0));
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    packet3(0x29, sizeof(p) / 4, p);
    CHECK(px(10, 10) == texel565(5, 9, 16));
    ati_radeon7000_pci_device.close(dev);
}

/* A triangle strip's odd triangles keep its winding: Mesa sends GL
   strips as TRI_STRIP (radeon_swtcl.c, hw_prim) with the GL front face
   and cull mode in SE_CNTL (radeon_state.c, radeonFrontFace,
   radeonCullFace), so a culled strip on the card draws all its
   triangles or none. Five vertices, three triangles, front clockwise:
   all three are back faces, none drawn with backs culled and all with
   fronts culled. */
static void
threed_strip_winding_tests(void)
{
    static const float pos[5][2] = {
        { 8,  8  },
        { 8,  56 },
        { 32, 8  },
        { 32, 56 },
        { 56, 8  }
    };
    static const int inside[3][2] = {
        { 14, 20 },
        { 26, 46 },
        { 38, 20 }
    };
    uint32_t p[2 + 5 * 6];

    threed_open();
    p[0] = VF_D3D;
    p[1] = (VF_TRIS & ~0xfu) | 6 | (5u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 5; v++) {
        const uint32_t d[6] = { fl(pos[v][0]), fl(pos[v][1]), fl(0.5f), fl(1.0f), 0xffff0000, 0xff000000 };

        memcpy(&p[2 + 6 * v], d, sizeof(d));
    }
    for (unsigned k = 0; k < 2; k++) {
        int ok = 1;

        fill565(0x1234);
        wr(R3D_SE_CNTL, SE_D3D & ~(3u << (k ? SE_FFACE_SHIFT : SE_BFACE_SHIFT)));
        packet3(0x29, sizeof(p) / 4, p);
        for (unsigned t = 0; t < 3; t++)
            ok &= px(inside[t][0], inside[t][1]) == (k ? 0xf800 : 0x1234);
        CHECK(ok);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* SE_CNTL ROUND_MODE [29:28] (0 truncate, 1 round, 2 round to even, 3
   round to odd) and ROUND_PREC [31:30] (steps of 1/16, 1/8, 1/4 and 1/2
   pixel) snap X and Y (Mesa radeon_reg.h, RADEON_ROUND_MODE_*,
   RADEON_ROUND_PREC_*). A triangle's left edge at x: pixel 10 of a row,
   its Direct3D centre at 10.0, is drawn when x snaps to 10.0 or below.
   10.25 is a tie at 1/2: truncate and even give 10.0, round and odd
   10.5; at 1/4 it stays. 10.0625 at 1/8 truncates to 10.0, rounds to
   10.125, and stays at 1/16. */
static void
threed_snap_tests(void)
{
    static const struct {
        float    x;
        unsigned mode, prec;
        int      drawn;
    } cases[] = {
        { 10.25f,   0, 3, 1 },
        { 10.25f,   1, 3, 0 },
        { 10.25f,   2, 3, 1 },
        { 10.25f,   3, 3, 0 },
        { 10.25f,   0, 2, 0 },
        { 10.0625f, 0, 1, 1 },
        { 10.0625f, 1, 1, 0 },
        { 10.0625f, 0, 0, 0 },
    };

    threed_open();
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        fill565(0x1234);
        wr(R3D_SE_CNTL, (SE_D3D & 0x0fffffffu) | (cases[k].mode << SE_ROUND_MODE_SHIFT) | (cases[k].prec << SE_ROUND_PREC_SHIFT));
        d3d_triangle(cases[k].x, 0.0f, 40.0f, 0.5f, 0xffff0000);
        CHECK(px(10, 5) == (cases[k].drawn ? 0xf800 : 0x1234) && px(11, 5) == 0xf800);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* A Direct3D triangle of the corners t. */
static void
d3d_corners(const float t[6], uint32_t argb)
{
    uint32_t p[2 + 3 * 6] = { VF_D3D, VF_TRIS | (3u << VF_NUM_SHIFT) };

    for (unsigned v = 0; v < 3; v++) {
        const uint32_t d[6] = { fl(t[2 * v]), fl(t[2 * v + 1]), fl(0.5f), fl(1.0f), argb, 0xff000000 };

        memcpy(&p[2 + 6 * v], d, sizeof(d));
    }
    packet3(0x29, sizeof(p) / 4, p);
}

/* The fill convention is Direct3D's top-left rule, which the part's
   Direct3D drivers must meet (DirectX 7 SDK, Rasterization Rules): a
   pixel whose centre lies on a top or left edge is drawn, on a right or
   bottom edge not, so two triangles sharing an edge draw its pixels
   once. Centres at the integers; the edges of each triangle run through
   them. */
static void
threed_fill_rule_tests(void)
{
    static const float tl[6]      = { 8, 8, 40, 8, 8, 40 };     /* top, left and a bottom-right diagonal */
    static const float br[6]      = { 60, 30, 60, 60, 30, 60 }; /* right, bottom and a top-left diagonal */
    static const float half[2][6] = {
        { 44, 4, 60, 4,  44, 20 },
        { 60, 4, 60, 20, 44, 20 }
    };

    threed_open();
    fill565(0x1234);
    d3d_corners(tl, 0xffff0000);
    CHECK(px(20, 8) == 0xf800 && px(8, 20) == 0xf800 && px(20, 28) == 0x1234 && px(19, 28) == 0xf800);
    d3d_corners(br, 0xffff0000);
    CHECK(px(60, 45) == 0x1234 && px(45, 60) == 0x1234 && px(45, 45) == 0xf800 && px(59, 59) == 0xf800);
    for (unsigned k = 0; k < 2; k++) {
        fill565(0x1234);
        d3d_corners(half[k], 0xffff0000);
        CHECK(px(52, 12) == (k ? 0xf800 : 0x1234));
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Texture colour keys as ATI's Direct3D driver sets them: the unit's
   TXFORMAT CHROMA_KEY_ENABLE, PP_MISC CHROMA_FUNC 3, the surface's key
   at 1D38h and its format's colour masks at 1D3Ch. CHROMA_KEY 0 drops a
   pixel whose nearest texel is keyed; 1 reads keyed texels as 0 and
   drops a pixel only when all it reads are. */
static void
threed_color_key_tests(void)
{
    const float    off[1] = { 0.0f };
    const uint16_t bg     = 0x1234;

    threed_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12) | TXFORMAT_CHROMA_KEY);
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    wr(R3D_PP_CHROMA_COLOR, texel565(3, 5, 16));
    wr(R3D_PP_CHROMA_MASK, 0xffff);

    /* Equal: the key's texel alone dropped. */
    wr(R3D_PP_MISC, 0x00030000);
    fill565(bg);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(px(3, 5) == bg && px(4, 5) == texel565(4, 5, 16) && px(3, 6) == texel565(3, 6, 16));

    /* Not equal: every other texel. */
    wr(R3D_PP_MISC, 0x00020000);
    fill565(bg);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(px(3, 5) == texel565(3, 5, 16) && px(4, 5) == bg);

    /* Magnified twice, filtered: pixel (7, 11)'s nearest texel is the key's,
       the other three it reads are not. */
    wr(R3D_PP_MISC, 0x00030000);
    wr(R3D_PP_TXFILTER(0), 1);
    fill565(bg);
    d3d_textured_quad(32.0f, 1, off, 1.0f);
    CHECK(px(7, 11) == bg && px(9, 11) != bg);
    wr(R3D_PP_MISC, 0x00070000);
    fill565(bg);
    d3d_textured_quad(32.0f, 1, off, 1.0f);
    CHECK(px(7, 11) != bg);

    /* Off on the unit. */
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_MISC, 0x00030000);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(px(3, 5) == texel565(3, 5, 16));
    ati_radeon7000_pci_device.close(dev);
}

/* I8 reads (I, I, I, I) with or without ALPHA_IN_MAP: the chip forces
   alpha 1 for formats without alpha, but not for I8 [Mesa
   radeon_texstate.c, radeonUpdateTextureEnv]. Its alpha through an
   alpha test, GREATER than 80h. */
static void
threed_i8_alpha_tests(void)
{
    static const uint8_t i[2]   = { 0x40, 0xc0 };
    const float          off[1] = { 0.0f };
    const uint16_t       bg     = 0x1234;

    threed_open();
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | PP_ALPHA_TEST);
    wr(R3D_PP_MISC, 0x00000580);
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned map = 0; map < 2; map++)
        for (unsigned k = 0; k < 2; k++) {
            memset(&dev->svga.vram[R3D_TEX], i[k], 1024);
            wr(R3D_PP_TXFORMAT(0), 0 | (4u << 8) | (4u << 12) | (map ? 0x40 : 0)); /* I8, 16x16 */
            fill565(bg);
            d3d_textured_quad(16.0f, 1, off, 1.0f);
            CHECK(px(5, 5) == (k ? 0xc618 : bg));
        }
    ati_radeon7000_pci_device.close(dev);
}

/* A 16x16 ARGB8888 texture of one colour at offset, in rows, on unit u. */
static void
plain_texture(unsigned u, uint32_t offset, uint32_t argb)
{
    for (unsigned i = 0; i < 16 * 16; i++)
        memcpy(&dev->svga.vram[offset + i * 4], &argb, 4);
    wr(R3D_PP_TXFILTER(u), 0);
    wr(R3D_PP_TXFORMAT(u), 6 | (4u << 8) | (4u << 12));
    wr(R3D_PP_TXOFFSET(u), FB + offset);
}

/* TXFORMAT 7, RGBA8888: red in [31:24], alpha in [7:0] (Mesa
   radeon_reg.h; radeon_tex.h maps A8B8G8R8 to it), into an ARGB8888
   colour buffer. */
static void
threed_rgba8888_tests(void)
{
    const float off[1] = { 0.0f };

    threed_open();
    plain_texture(0, R3D_TEX, 0x11223344);
    wr(R3D_PP_TXFORMAT(0), 7 | 0x40 | (4u << 8) | (4u << 12)); /* RGBA8888, ALPHA_IN_MAP, 16x16 */
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0081000a); /* T0's colour */
    wr(R3D_PP_TXABLEND(0), 0x00811005); /* and alpha */
    wr(R3D_RB3D_CNTL, 6 << RB3D_FORMAT_SHIFT);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(color_of(5, 5, 4) == 0x44112233);
    ati_radeon7000_pci_device.close(dev);
}

/* TXFORMAT's ENDIAN [27:26] and TXOFFSET's [1:0] swap the texels' bytes
   as they are read: 1 within each 16-bit word, 2 end for end, 3 the
   halves (Mesa radeon_reg.h; the M6 RRG's endian converters); both set,
   one after the other (inferred). ARGB8888 texels of 11223344h stored
   swapped read right, and RGB565 texels whose bytes are turned. */
static void
threed_texture_endian_tests(void)
{
    static const struct {
        uint32_t format, offset; /* ENDIAN codes */
        uint32_t stored;
    } cases[] = {
        { 2, 0, 0x44332211 },
        { 3, 0, 0x33441122 },
        { 0, 2, 0x44332211 },
        { 1, 3, 0x44332211 },
    };
    const float off[1] = { 0.0f };
    int         ok     = 1;

    threed_open();
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned v = 0; v < 16; v++)
        for (unsigned u = 0; u < 16; u++) {
            const uint16_t texel = texel565(u, v, 16);

            dev->svga.vram[R3D_TEX + v * 32 + u * 2]     = (uint8_t) (texel >> 8);
            dev->svga.vram[R3D_TEX + v * 32 + u * 2 + 1] = (uint8_t) texel;
        }
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12) | (1u << TXFORMAT_ENDIAN_SHIFT));
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(level_drawn(16));

    wr(R3D_RB3D_CNTL, 6 << RB3D_FORMAT_SHIFT);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        plain_texture(0, R3D_TEX, cases[k].stored);
        wr(R3D_PP_TXFORMAT(0), 6 | 0x40 | (4u << 8) | (4u << 12) | (cases[k].format << TXFORMAT_ENDIAN_SHIFT));
        wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + cases[k].offset);
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        ok &= color_of(5, 5, 4) == 0x11223344;
    }
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* PP_TEX_SIZE's SIGNED_RGB [30] and SIGNED_ALPHA [31] (Mesa radeon_reg.h): the texels' colour channels, their alpha
   or both two's complement, each read biased by half (gfx3d's signed channels; how the chip's stages read them
   inferred), on a texture of either size rule (inferred). An ARGB8888 texel of alpha 10h (+16), red F0h (-16), green
   7Fh and blue 80h, read into an ARGB8888 buffer; then a signed normal (+40h, 0, 0) through DOT3 with the diffuse
   colour, as its biased (C0h, 80h, 80h) reads unsigned (threed_combine_tests). */
static void
threed_signed_texel_tests(void)
{
    static const struct {
        uint32_t bits; /* SIGNED_RGB, SIGNED_ALPHA */
        uint32_t read;
    } cases[] = {
        { 0x00000000, 0x10f07f80 },
        { 0x40000000, 0x1070ff00 },
        { 0x80000000, 0x90f07f80 },
        { 0xc0000000, 0x9070ff00 },
    };
    const float off[1] = { 0.0f };
    int         ok     = 1;

    threed_open();
    plain_texture(0, R3D_TEX, 0x10f07f80);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0081000a); /* T0's colour */
    wr(R3D_PP_TXABLEND(0), 0x00811005); /* and alpha */
    wr(R3D_RB3D_CNTL, 6 << RB3D_FORMAT_SHIFT);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        wr(R3D_PP_TXFORMAT(0), 6 | 0x40 | (4u << 8) | (4u << 12)); /* ARGB8888, ALPHA_IN_MAP, 16x16 */
        wr(R3D_PP_TEX_SIZE(0), 0x000f000f | cases[k].bits);
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        ok &= color_of(5, 5, 4) == cases[k].read;
        wr(R3D_PP_TXFORMAT(0), 6 | 0x40 | 0x80); /* NON_POWER2: 16x16 in rows of 64 bytes */
        wr(R3D_PP_TEX_PITCH(0), 64 - 32);
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        ok &= color_of(5, 5, 4) == cases[k].read;
    }
    CHECK(ok);

    wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
    plain_texture(0, R3D_TEX, 0xff400000);
    wr(R3D_PP_TEX_SIZE(0), 0x000f000f | 0x40000000);
    wr(R3D_PP_TXCBLEND(0), 0x00d0008a); /* DOT3 of T0 and the diffuse colour */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(near565(px(8, 8), 0x80, 0x80, 0x80));
    ati_radeon7000_pci_device.close(dev);
}

/* TXFILTER's BORDER_MODE [31] under the GL clamps: Mesa writes
   GL_CLAMP_TO_BORDER as CLAMP 6 with it and GL_MIRROR_CLAMP_TO_BORDER
   as 7 with it, GL_CLAMP and GL_MIRROR_CLAMP as 6 and 7 without [Mesa
   radeon_tex.c, radeonSetTexWrap]. A green texture, a red border, S and
   T from 0.5 to 1.5, nearest: past S or T 1 the border, or without
   BORDER_MODE the last texel. */
static void
threed_border_mode_tests(void)
{
    static const struct {
        uint32_t filter;
        uint16_t past;
    } cases[] = {
        { (6u << 23) | (6u << 27) | 0x80000000u, 0xf800 },
        { (7u << 23) | (7u << 27) | 0x80000000u, 0xf800 },
        { (6u << 23) | (6u << 27),               0x07e0 },
    };
    const float off[1] = { 0.5f };

    threed_open();
    plain_texture(0, R3D_TEX, 0xff00ff00);
    wr(R3D_PP_BORDER_COLOR(0), 0xffff0000);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        wr(R3D_PP_TXFILTER(0), cases[k].filter);
        d3d_textured_quad(32.0f, 1, off, 1.0f);
        CHECK((px(4, 4) == 0x07e0) && (px(24, 4) == cases[k].past) && (px(4, 24) == cases[k].past));
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Texel (u, v) of a 16x16 RGB565 texture whose neighbours differ by two
   steps of red across and four of green down. */
static uint16_t
wide565(unsigned u, unsigned v)
{
    return (uint16_t) (((2 * u) << 11) | ((4 * v) << 5) | 16);
}

/* TXFILTER's CLAMP_S [25:23] and CLAMP_T [29:27] codes 3, 5, 6 and 7,
   without and with BORDER_MODE [31] [Mesa radeon_reg.h; radeon_tex.c,
   radeonSetTexWrap]: 3 mirrors once and holds to the last texel
   (GL_MIRROR_CLAMP_TO_EDGE, and Direct3D's MIRRORONCE under the
   BORDER_MODE ATI's XP driver sets on every unit [ati3d1ag.dll
   6.13.3276, InitD3DDevice and InitHWRegistersToD3DRenderStates,
   decompiled]); 5 mirrors once and reads the border past the map; 6 is
   GL_CLAMP, the coordinate held to the map before the filter, so a
   bilinear tap past it reads the border, and under BORDER_MODE
   GL_CLAMP_TO_BORDER; 7 is GL_MIRROR_CLAMP, mirrored once and then as
   6, and under BORDER_MODE GL_MIRROR_CLAMP_TO_BORDER. A 16x16 texture,
   bilinear, a texel a pixel, its border white, drawn a map before it
   and a map past it on the axis under test, the other axis clamped to
   its last texel: pixel 3 reads texel -13, then texel 19. */
static void
threed_wrap_once_tests(void)
{
    enum {
        BORDER = -1, /* the border */
        HALF   = -2  /* half the border, half the edge texel */
    };
    static const struct {
        uint32_t code;
        uint32_t border_mode;
        int      before; /* the texel read at -13 */
        int      past;   /* at 19 */
    } cases[] = {
        { 3, 0, 12,     15     },
        { 3, 1, 12,     15     },
        { 5, 0, 12,     BORDER },
        { 5, 1, 12,     BORDER },
        { 6, 0, HALF,   HALF   },
        { 6, 1, BORDER, BORDER },
        { 7, 0, 12,     HALF   },
        { 7, 1, 12,     BORDER },
    };
    static const float off[2] = { -1.0f, 1.0f };

    threed_open();
    for (unsigned v = 0; v < 16; v++)
        for (unsigned u = 0; u < 16; u++)
            memcpy(&dev->svga.vram[R3D_TEX + v * 32 + u * 2], &(uint16_t) { wide565(u, v) }, 2);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12)); /* RGB565, 16x16, in rows */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
    wr(R3D_PP_BORDER_COLOR(0), 0xffffffff);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++)
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned side = 0; side < 2; side++) {
                const int      at    = side ? cases[k].past : cases[k].before;
                const unsigned edge  = side ? 15 : 0;
                const unsigned along = (at >= 0) ? (unsigned) at : edge;
                const uint16_t texel = axis ? wide565(edge, along) : wide565(along, edge);
                const uint32_t codes = axis ? ((2u << 23) | (cases[k].code << 27)) : ((cases[k].code << 23) | (2u << 27));

                wr(R3D_PP_TXFILTER(0), codes | (cases[k].border_mode << 31) | 3); /* bilinear */
                d3d_textured_quad(16.0f, 1, &off[side], 1.0f);
                CHECK(mean565(px(3, 3), (at == BORDER) ? 0xffff : texel, (at >= 0) ? texel : 0xffff));
            }
    ati_radeon7000_pci_device.close(dev);
}

/* TXFILTER's WRAPEN_S [22] and WRAPEN_T [26]: ATI's Direct3D driver
   sets them for D3DRS_WRAPn's U and V [ati3d1ag.dll 6.13.3276,
   SetWrapModeByCoordSet, decompiled], Direct3D's texture wrapping: S
   and T take the shorter way round the map between the vertices. A
   16x16 quad of a 32x32 micro-tiled RGB565 texture, S and T from 0.875
   at the top left to 0.125: wrapped, they run up through 1.0. Pixel
   (x, y) reads column (S at x + 0.5) * 32 and row (T at y + 0.5) * 32. */
static void
threed_wrapen_tests(void)
{
    static const float c[6][2] = {
        { 0, 0 },
        { 1, 0 },
        { 0, 1 },
        { 1, 0 },
        { 1, 1 },
        { 0, 1 }
    };
    uint32_t p[2 + 6 * 8];
    uint32_t line[2 + 2 * 8];

    threed_open();
    micro_level(R3D_TEX, 32);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFORMAT(0), 4 | (5u << 8) | (5u << 12)); /* RGB565, 32x32 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);        /* micro tiled */
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    p[0] = VF_D3D | VF_ST0;
    p[1] = VF_TRIS | (6u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 6; v++) {
        uint32_t *d = &p[2 + 8 * v];

        d[0] = fl(c[v][0] * 16.0f);
        d[1] = fl(c[v][1] * 16.0f);
        d[2] = fl(0.5f);
        d[3] = fl(1.0f);
        d[4] = 0xffffffff;
        d[5] = 0xff000000;
        d[6] = fl(c[v][0] ? 0.125f : 0.875f);
        d[7] = fl(c[v][1] ? 0.125f : 0.875f);
    }
    line[0] = p[0];
    for (unsigned v = 0; v < 2; v++) {
        uint32_t *d = &line[2 + 8 * v];

        memcpy(d, &p[2 + 8 * v], 8 * 4);
        d[1] = fl(20.5f);
        d[7] = fl(0.25f);
    }
    for (unsigned k = 0; k < 4; k++) {
        const int      ws     = k & 1;
        const int      wt     = !!(k & 2);
        const unsigned near_s = ws ? 29 : 24; /* at x 2: (0.875 + 0.25 * 2.5 / 16) * 32, or less 0.75 * 2.5 / 16 */
        const unsigned far_s  = ws ? 2 : 7;   /* at x 13: 34 & 31, or 7 */
        const unsigned near_t = wt ? 29 : 24;
        const unsigned far_t  = wt ? 2 : 7;

        wr(R3D_PP_TXFILTER(0), (ws ? 0x00400000u : 0) | (wt ? 0x04000000u : 0));
        packet3(0x29, 2 + 6 * 8, p);
        CHECK((px(2, 13) == texel565(near_s, far_t, 32)) && (px(13, 2) == texel565(far_s, near_t, 32)));
        /* a line along y 20, T 0.25: at x 13, S 34 to 34.75 texels
           wrapped, else 8.5 to 7.75 (a line's sample point aside) */
        line[1] = (VF_TRIS & ~VF_PRIM_MASK) | 2 | (2u << VF_NUM_SHIFT);
        packet3(0x29, 2 + 2 * 8, line);
        CHECK(ws ? (px(13, 20) == texel565(2, 8, 32)) : ((px(13, 20) == texel565(7, 8, 32)) || (px(13, 20) == texel565(8, 8, 32))));
    }
    ati_radeon7000_pci_device.close(dev);
}

/* With render threads the bytes a held draw only samples are read
   without landing it: its texture, read through the aperture or by the
   engines as vertices, indices or the ring are, and bytes between its
   colour buffer and the texture, as XP's vertex arrays lie. A read of
   the colour it draws lands it. A store to its texture does not change
   what it drew: software lands it first, a GPU drew from its own copy. */
static void
threed_reads_tests(void)
{
    const float    off[1]  = { 0.0f };
    const uint32_t between = 0x340000; /* past the colour buffer, before the texture */
    uint8_t        b[4];

    harness_cfg_render_threads = 2;
    threed_open();
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0081000a); /* T0 colour times 1 */
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (int store = 0; store < 2; store++) {
        plain_texture(0, R3D_TEX, 0xff00ff00);
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        CHECK(!lane_batches() || gfx3d_guard_holds(dev->lane.guard));
        radeon_mc_read(dev, FB + R3D_TEX, b, 4);
        (void) dev->lfb_mapping.read_l(LFB + R3D_TEX, dev);
        radeon_mc_read(dev, FB + between, b, 4);
        CHECK(held(R3D_COLOR, 8, 8));
        if (store) {
            dev->lfb_mapping.write_l(LFB + R3D_TEX + (8 * 16 + 8) * 4, 0xffff0000, dev); /* the texel (8, 8) samples */
            CHECK(px(8, 8) == 0x07e0);
        } else {
            CHECK(dev->lfb_mapping.read_w(LFB + R3D_COLOR + (8 * 256 + 8) * 2, dev) == 0x07e0);
            CHECK(!gfx3d_guard_holds(dev->lane.guard) && held_px(R3D_COLOR, 8, 8) == 0x07e0);
        }
        vram_set(R3D_COLOR, 0, 256 * 256 * 2);
    }
    ati_radeon7000_pci_device.close(dev);
    harness_cfg_render_threads = 1;
}

/* The blend stages run on gfx3d's combine units, which the span compiler
   draws, where they fit: Catalyst's two modulating stages, a texture
   each, stage 0's texture on the texture stage evaluated first; 3DMark
   2000's stage adding two textures, the second passed on by a unit of
   its own; BLEND and ADDSIGNED. SUBTRACT and DOT3, its sum in alpha
   too, stay on the register combiners, which read the textures the
   stages read, the third unit's too. T0 is grey, T1 magenta, T2 white, the diffuse colour white,
   TFACTOR 40404040h. */
static void
threed_combine_tests(void)
{
    const float    off[1] = { 0.0f };
    gfx3d_state_t *st;

    threed_open();
    st = &dev->r3d.state;
    plain_texture(0, R3D_TEX, 0xff808080);
    plain_texture(1, R3D_TEX + 0x1000, 0xffff00ff);
    wr(R3D_PP_TFACTOR(0), 0x40404040);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_BLEND_ENABLE(0) | PP_BLEND_ENABLE(1));
    wr(R3D_PP_TXCBLEND(0), 0x0080008a); /* T0 * diffuse */
    wr(R3D_PP_TXABLEND(0), 0x00800025);
    wr(R3D_PP_TXCBLEND(1), 0x00800182); /* current * T1 */
    wr(R3D_PP_TXABLEND(1), 0x00800061);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->combine && !st->register_combine && (dev->r3d.slot[0] == 1) && (dev->r3d.slot[1] == 0));
    CHECK(near565(px(8, 8), 0x80, 0x00, 0x80));
    plain_texture(1, R3D_TEX + 0x1000, 0xff200010);
    wr(R3D_PP_TFACTOR(1), 0x80808080);
    wr(R3D_PP_TXCBLEND(0), 0x0081300a); /* 3DMark 2000's T0 * 1 + T1 */
    wr(R3D_PP_TXABLEND(0), 0x00800100);
    wr(R3D_PP_TXCBLEND(1), 0x00800102); /* current * TFACTOR */
    wr(R3D_PP_TXABLEND(1), 0x00800100);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->combine && !st->register_combine && near565(px(8, 8), 0x50, 0x40, 0x48));

    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x008c248a); /* BLEND: T0 * (1 - TFACTOR alpha) + diffuse * TFACTOR alpha */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->combine && !st->register_combine && near565(px(8, 8), 0xa0, 0xa0, 0xa0));
    wr(R3D_PP_TXCBLEND(0), 0x0089200a); /* ADDSIGNED: T0 * 1 + TFACTOR - 1/2 */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->combine && !st->register_combine && near565(px(8, 8), 0x40, 0x40, 0x40));
    wr(R3D_PP_TXCBLEND(0), 0x0085200a); /* SUBTRACT: T0 * 1 - TFACTOR */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(!st->combine && st->register_combine && near565(px(8, 8), 0x40, 0x40, 0x40));
    /* the third unit's texture, white, on the register combiners beside unit 0's, unit 1's unread */
    plain_texture(2, R3D_TEX + 0x2000, 0xffffffff);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_TEX_ENABLE(2) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXCBLEND(0), 0x0085280e); /* SUBTRACT: T2 * 1 - T0 */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(!st->combine && st->register_combine && near565(px(8, 8), 0x7f, 0x7f, 0x7f));
    /* ATI's DOTPRODUCT3 of T0 (C0h, 80h, 80h) and the diffuse colour: 4 (40h / FFh)(7Fh / FFh) */
    plain_texture(0, R3D_TEX, 0xffc08080);
    wr(R3D_PP_TXCBLEND(0), 0x00d0008a);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(!st->combine && st->register_combine && near565(px(8, 8), 0x80, 0x80, 0x80));
    /* The sum in the stage's alpha too, from the last stage or the one
       before, but with DOT_ALPHA_DONT_REPLICATE: T0's alpha 0, the alpha
       test GREATER than 40h. */
    plain_texture(0, R3D_TEX, 0x00c08080);
    wr(R3D_PP_TXFORMAT(0), 6 | (1u << 6) | (4u << 8) | (4u << 12)); /* ALPHA_IN_MAP */
    wr(R3D_PP_TXABLEND(0), 0x00810005);                             /* T0's alpha */
    wr(R3D_PP_MISC, 0x00000540);
    for (unsigned stages = 1; stages <= 2; stages++) {
        wr(R3D_PP_TXCBLEND(1), 0x00800800); /* current */
        wr(R3D_PP_TXABLEND(1), 0x00810001);
        wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | ((stages > 1) ? PP_BLEND_ENABLE(1) : 0) | PP_ALPHA_TEST);
        memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        CHECK(near565(px(8, 8), 0x80, 0x80, 0x80));
    }
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(px(8, 8) == 0);
    ati_radeon7000_pci_device.close(dev);
}

/* Each enabled unit's coordinates reach the gfx3d texture it became,
   from the set its ST_ROUTE names: unit 0 samples the GART's window and
   stage 0 takes unit 1, which reads set 1. */
static void
threed_route_tests(void)
{
    const float off[2] = { 0.5f, 0.0f };

    threed_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12));
    wr(R3D_PP_TXOFFSET(0), 0xe4000000); /* the GART window */
    wr(R3D_PP_TXFILTER(1), 0);
    wr(R3D_PP_TXFORMAT(1), 4 | (4u << 8) | (4u << 12) | (1u << 24));
    wr(R3D_PP_TXOFFSET(1), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(0), 0x0081000c); /* T1 colour times 1 */
    wr(R3D_PP_TXABLEND(0), 0x00811006);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(16.0f, 2, off, 1.0f);
    CHECK(level_drawn(16));
    ati_radeon7000_pci_device.close(dev);
}

#define BUS_TEX 0x40000 /* a texture behind the GART, past the ring's pages */

/* A 16x16 bump map of TXFORMAT format 20 in rows on unit 2, at engine address at, reading coordinate set `set`;
   its V8U8 texels (du in byte 0, dv in byte 1, as ATI's XP driver stores them) put at texels: du and dv in columns
   below cols, 0 past them. */
static void
bump_map(uint8_t *texels, uint32_t at, unsigned set, int du, int dv, unsigned cols)
{
    for (unsigned v = 0; v < 16; v++)
        for (unsigned u = 0; u < 16; u++) {
            texels[(v * 16 + u) * 2]     = (u < cols) ? (uint8_t) du : 0;
            texels[(v * 16 + u) * 2 + 1] = (u < cols) ? (uint8_t) dv : 0;
        }
    wr(R3D_PP_TXFILTER(2), 0);
    wr(R3D_PP_TXFORMAT(2), 20 | (4u << 8) | (4u << 12) | (set << 24));
    wr(R3D_PP_TXOFFSET(2), at);
}

/* Each pixel of the 16x16 square has micro_level's texel moved from the one it covers by mu, mv, wrapping, and by
   mu_left more in columns below 8. */
static int
level_moved(int mu, int mv, int mu_left)
{
    int ok = 1;

    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            ok &= px(x, y) == texel565((unsigned) (x + mu + ((x < 8) ? mu_left : 0)) & 15, (unsigned) (y + mv) & 15, 16);
    return ok;
}

/* Environment bump mapping as ATI's XP driver lays it out (traces): unit 2's du/dv texel moves the coordinates of
   the unit PP_CNTL's BUMPED_MAP names by PP_ROT_MATRIX_0 and _1, each holding a row of Direct3D's matrix, M00 and
   M10, then M01 and M11. The bump map (set 0) and the environment map (unit 0, set 1) on sets of their own
   (04002050h): each matrix moves the environment map by whole texels, the bump map read at set 0's coordinates,
   and from behind the GART. 3DMark 2000's layout, a base on unit 0 and the environment map on unit 1 sharing set 1
   with the bump map (0C002070h). With three sets in use the bump map's own takes gfx3d's third slot. */
static void
threed_bump_tests(void)
{
    static const struct {
        uint32_t rot0, rot1;
        int      du, dv;
        int      mu, mv;
    } cases[] = {
        { 0x09000000, 0x08000100, 64, 0,   8, 0  }, /* the identity, du 0.5 */
        { 0x01000000, 0x00000100, 64, -64, 4, -4 }, /* half the identity */
        { 0x098000c0, 0x0d8004c0, 32, 0,   6, -6 }, /* (1.5, -1.5, 0.75, -0.75): du by M00 and M01 */
        { 0x098000c0, 0x0d8004c0, 0,  32,  3, -3 }, /* dv by M10 and M11 */
    };
    const float zero[3] = { 0.0f, 0.0f, 0.0f };
    const float half[3] = { 0.0f, 0.5f, 0.0f };

    threed_open();
    put32(PT + (BUS_TEX >> 12) * 4, 0x40000);
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12) | (1u << 24)); /* RGB565, 16x16, set 1 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(1), 0x0081000a); /* T0 colour times 1 */
    wr(R3D_PP_TXABLEND(1), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        bump_map(&dev->svga.vram[R3D_TEX + 0x1000], FB + R3D_TEX + 0x1000, 0, cases[k].du, cases[k].dv, 16);
        wr(R3D_PP_ROT_MATRIX_0, cases[k].rot0);
        wr(R3D_PP_ROT_MATRIX_1, cases[k].rot1);
        wr(R3D_PP_CNTL, 0x04002050);
        d3d_textured_quad(16.0f, 2, zero, 1.0f);
        CHECK(level_moved(cases[k].mu, cases[k].mv, 0));
    }
    /* the left half's du at set 0's coordinates, the environment map's set 1 half a map on */
    wr(R3D_PP_ROT_MATRIX_0, 0x09000000);
    wr(R3D_PP_ROT_MATRIX_1, 0x08000100);
    bump_map(&dev->svga.vram[R3D_TEX + 0x1000], FB + R3D_TEX + 0x1000, 0, 64, 0, 8);
    d3d_textured_quad(16.0f, 2, half, 1.0f);
    CHECK(level_moved(8, 8, 8));
    bump_map(&ram[0x40000], GART_LO + BUS_TEX, 0, 64, 0, 16);
    d3d_textured_quad(16.0f, 2, zero, 1.0f);
    CHECK(level_moved(8, 0, 0));

    /* 3DMark 2000's: base (set 0), environment map (unit 1, set 1), the bump map on set 1 too */
    bump_map(&dev->svga.vram[R3D_TEX + 0x1000], FB + R3D_TEX + 0x1000, 1, 0, -64, 16);
    plain_texture(0, R3D_TEX + 0x2000, 0xff000000);
    wr(R3D_PP_TXFILTER(1), 0);
    wr(R3D_PP_TXFORMAT(1), 4 | (4u << 8) | (4u << 12) | (1u << 24));
    wr(R3D_PP_TXOFFSET(1), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(1), 0x0081000c); /* T1 colour times 1 */
    wr(R3D_PP_CNTL, 0x0c002070);
    d3d_textured_quad(16.0f, 2, zero, 1.0f);
    CHECK(level_moved(0, -8, 0));
    /* the environment map on set 2: the bump map's set 1 on gfx3d's third slot */
    wr(R3D_PP_TXFORMAT(1), 4 | (4u << 8) | (4u << 12) | (2u << 24));
    d3d_textured_quad(16.0f, 3, zero, 1.0f);
    CHECK(level_moved(0, -8, 0));
    ati_radeon7000_pci_device.close(dev);
}

/* Whether each pixel of the 16x16 square has micro_level's texel 8 texels on along S, each 8-bit channel taken
   times lum, rounded down. */
static int
level_lit(float lum)
{
    int ok = 1;

    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const uint16_t t = texel565((unsigned) (x + 8) & 15, (unsigned) y, 16);
            const int      r = (t >> 11) << 3 | (t >> 13);
            const int      g = ((t >> 5) & 63) << 2 | ((t >> 9) & 3);
            const int      b = (t & 31) << 3 | ((t >> 2) & 7);

            ok &= near565(px(x, y), (int) ((float) r * lum), (int) ((float) g * lum), (int) ((float) b * lum));
        }
    return ok;
}

/* A luminance bump map, TXFORMAT 21. ATI's Windows 98 (4.13.7189) and XP (6.13.3276) Direct3D drivers' surface
   tables give L6V5U5 21 and V8U8 20, which their traces show; for 21 or 22 both write blend stage 0 as the bumped
   unit's colour times T2's alpha into that unit (018001EAh for unit 0, decompiled), and every bump map's
   BUMPENVLSCALE and BUMPENVLOFFSET to PP_LUM_MATRIX: [7:0] in sixteenths, [15:8] in 256ths, two's complement
   (inferred of the offset). That layout (04003050h): an L6V5U5 du of 8 moves the environment map as a V8U8 du of 64,
   L 63 at scale 1 leaves its colour, at 0.5 halves it, at -1 blacks it; L 0 at offset 0.25 quarters it; offset
   -0.25 at scale 1 leaves three quarters. A V8U8 map, stage 0 off (04002050h), keeps its colour whatever the
   register holds, as every traced draw (format 20, the register 0 to 9904h). */
static void
threed_bump_luminance_tests(void)
{
    static const struct {
        uint16_t texel; /* L [15:10], V [9:5], U [4:0] */
        uint32_t lum;   /* PP_LUM_MATRIX */
        float    times;
    } cases[] = {
        { 0xfc08, 0x0010, 1.0f  },
        { 0xfc08, 0x0008, 0.5f  },
        { 0xfc08, 0x00f0, 0.0f  },
        { 0x0008, 0x4000, 0.25f },
        { 0xfc08, 0xc010, 0.75f },
    };
    const float zero[2] = { 0.0f, 0.0f };
    int         ok      = 1;

    threed_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12) | (1u << 24)); /* RGB565, 16x16, set 1 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(0), 0x018001ea); /* T0 colour times T2 alpha, into T0 too */
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_PP_TXCBLEND(1), 0x0081000a); /* T0 colour times 1 */
    wr(R3D_PP_TXABLEND(1), 0x00811005);
    wr(R3D_PP_ROT_MATRIX_0, 0x09000000);
    wr(R3D_PP_ROT_MATRIX_1, 0x08000100);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    wr(R3D_PP_TXFILTER(2), 0);
    wr(R3D_PP_TXFORMAT(2), 21 | (4u << 8) | (4u << 12)); /* L6V5U5, 16x16, set 0 */
    wr(R3D_PP_TXOFFSET(2), FB + R3D_TEX + 0x1000);
    wr(R3D_PP_CNTL, 0x04003050);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        for (unsigned i = 0; i < 16 * 16; i++)
            memcpy(&dev->svga.vram[R3D_TEX + 0x1000 + i * 2], &cases[k].texel, 2);
        wr(R3D_PP_LUM_MATRIX, cases[k].lum);
        d3d_textured_quad(16.0f, 2, zero, 1.0f);
        ok &= level_lit(cases[k].times);
    }
    CHECK(ok);

    bump_map(&dev->svga.vram[R3D_TEX + 0x1000], FB + R3D_TEX + 0x1000, 0, 64, 0, 16);
    wr(R3D_PP_LUM_MATRIX, 0x0008);
    wr(R3D_PP_CNTL, 0x04002050);
    d3d_textured_quad(16.0f, 2, zero, 1.0f);
    CHECK(level_moved(8, 0, 0));
    ati_radeon7000_pci_device.close(dev);
}

/* Three texels of RGB565 added on each channel as 8-bit values, held to 255, back to RGB565. */
static uint16_t
sum565(uint16_t a, uint16_t b, uint16_t c)
{
    static const unsigned shift[3] = { 11, 5, 0 };
    static const unsigned bits[3]  = { 5, 6, 5 };
    const uint16_t        texel[3] = { a, b, c };
    uint16_t              out      = 0;

    for (unsigned i = 0; i < 3; i++) {
        unsigned sum = 0;

        for (unsigned k = 0; k < 3; k++) {
            const unsigned x = (texel[k] >> shift[i]) & ((1u << bits[i]) - 1);

            sum += (x << (8 - bits[i])) | (x >> (2 * bits[i] - 8));
        }
        out |= (uint16_t) ((MIN(sum, 255) >> (8 - bits[i])) << shift[i]);
    }
    return out;
}

/* Three texture units, as 3DMark 2000's multi-texturing fill rate test draws (traces): one RGB565 texture on units 0,
   1 and 2 over coordinate sets 0, 1 and 2 (00003070h), stage 0 adding T0 and T1 (0081300Ah), stage 1 adding T2 to
   it (0081080Eh). Each pixel is the sum of the texels the three sets cover, here two and four texels apart. */
static void
threed_three_units_tests(void)
{
    const float off[3] = { 0.0f, 2.0f / 16.0f, 4.0f / 16.0f };
    int         ok     = 1;

    threed_open();
    micro_level(R3D_TEX, 16);
    for (unsigned u = 0; u < 3; u++) {
        wr(R3D_PP_TXFILTER(u), 0);
        wr(R3D_PP_TXFORMAT(u), 4 | (4u << 8) | (4u << 12) | (u << 24)); /* RGB565, 16x16, set u */
        wr(R3D_PP_TXOFFSET(u), FB + R3D_TEX + 0x08);
    }
    wr(R3D_PP_TXCBLEND(0), 0x0081300a);
    wr(R3D_PP_TXABLEND(0), 0x00800100);
    wr(R3D_PP_TXCBLEND(1), 0x0081080e);
    wr(R3D_PP_TXABLEND(1), 0x00800100);
    wr(R3D_PP_CNTL, 0x00003070);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(16.0f, 3, off, 1.0f);
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++)
            ok &= px((int) x, (int) y)
                == sum565(texel565(x, y, 16), texel565((x + 2) & 15, (y + 2) & 15, 16), texel565((x + 4) & 15, (y + 4) & 15, 16));
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* All three blend stages. As both of ATI's drivers fold three Direct3D
   stages (MSTAGE probe traces): stage 0 T0 * diffuse + T1, stage 1 T2 *
   current with T1's alpha, a texture two stages read, on the register
   combiners; then a third stage adding its TFACTOR, which no other stage
   reads. On combine units, two textures' and the colour unit: three
   stages a texel or none each, TFACTORs of two values; of three, the
   register combiners. T0 is grey, T1 (20h, 0, 10h), T2 (80h, FFh, 40h),
   the diffuse colour white. */
static void
threed_three_stages_tests(void)
{
    const float    off[1] = { 0.0f };
    gfx3d_state_t *st;

    threed_open();
    st = &dev->r3d.state;
    plain_texture(0, R3D_TEX, 0xff808080);
    plain_texture(1, R3D_TEX + 0x1000, 0xff200010);
    plain_texture(2, R3D_TEX + 0x2000, 0xff80ff40);
    for (unsigned s = 0; s < 3; s++)
        wr(R3D_PP_TFACTOR(s), 0x80080000);
    wr(R3D_PP_CNTL, 0x00007070);
    wr(R3D_PP_TXCBLEND(0), 0x0080308a); /* T0 * diffuse + T1 */
    wr(R3D_PP_TXABLEND(0), 0x00800025);
    wr(R3D_PP_TXCBLEND(1), 0x0080004e); /* T2 * current */
    wr(R3D_PP_TXABLEND(1), 0x00810006); /* T1's alpha */
    wr(R3D_PP_TXCBLEND(2), 0x00800800); /* current */
    wr(R3D_PP_TXABLEND(2), 0x00810001);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(!st->combine && st->register_combine && near565(px(8, 8), 0x50, 0x80, 0x24));
    wr(R3D_PP_TFACTOR(2), 0x00102030);
    wr(R3D_PP_TXCBLEND(2), 0x00812002); /* current * 1 + TFACTOR */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->register_combine && near565(px(8, 8), 0x60, 0xa0, 0x54));

    wr(R3D_PP_TXCBLEND(0), 0x0080008a); /* T0 * diffuse */
    wr(R3D_PP_TXCBLEND(1), 0x00800182); /* current * T1 */
    wr(R3D_PP_TXABLEND(1), 0x00800061);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->combine && !st->register_combine && near565(px(8, 8), 0x20, 0x20, 0x38));
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_BLEND_ENABLE(0) | PP_BLEND_ENABLE(1) | PP_BLEND_ENABLE(2));
    wr(R3D_PP_TFACTOR(1), 0x80808080);
    wr(R3D_PP_TXCBLEND(1), 0x00800102); /* current * TFACTOR */
    wr(R3D_PP_TXABLEND(1), 0x00810001);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->combine && !st->register_combine && near565(px(8, 8), 0x50, 0x60, 0x70));
    wr(R3D_PP_TFACTOR(0), 0x00080808);
    wr(R3D_PP_TXCBLEND(0), 0x0081200a); /* T0 * 1 + TFACTOR */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(!st->combine && st->register_combine && near565(px(8, 8), 0x54, 0x64, 0x74));
    ati_radeon7000_pci_device.close(dev);
}

/* TXCBLEND's and TXABLEND's T0_EQ_TCUR to T2_EQ_TCUR [26:24] (DDX
   radeon_reg.h): the stage's colour or alpha goes to texture register n
   as well as on, the stages after reading it for Tn. ATI's XP Direct3D
   driver sets one for D3DTA_TEMP and reads TEMP as that Tn, CURRENT
   after it as the saved diffuse or register (GetColorBlenderOutputReg,
   GetAlphaBlenderOutputReg, decompiled). T0 green, TFACTOR 0 (80h, 0,
   0) with alpha 40h, TFACTOR 1 blue 80h: stage 0 passes TFACTOR 0 into
   T0, stage 1 T0 + TFACTOR 1 reads it, not the texel; CURRENT holds it
   too; T0 keeps it past a stage that writes CURRENT alone; T1, which has
   no texture, takes it; the alpha half alone puts only the alpha in T0,
   which stage 1 reads as grey 40h over T0's green. A DOT3 stage's sum
   (80h, T0 (C0h, 80h, 80h) by white) put in T0's alpha alone is T0's
   alpha two stages on: the alpha test GREATER than 40h keeps the red. */
static void
threed_temp_tests(void)
{
    const float    off[1] = { 0.0f };
    gfx3d_state_t *st;

    threed_open();
    st = &dev->r3d.state;
    plain_texture(0, R3D_TEX, 0xff00ff00);
    wr(R3D_PP_TFACTOR(0), 0x40800000);
    wr(R3D_PP_TFACTOR(1), 0x00000080);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | PP_BLEND_ENABLE(1));
    wr(R3D_PP_TXCBLEND(0), 0x01810008); /* TFACTOR, T0_EQ_TCUR */
    wr(R3D_PP_TXABLEND(0), 0x01810004);
    wr(R3D_PP_TXCBLEND(1), 0x0081200a); /* T0 * 1 + TFACTOR */
    wr(R3D_PP_TXABLEND(1), 0x00810001);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(st->register_combine && near565(px(8, 8), 0x80, 0x00, 0x80));
    wr(R3D_PP_TXCBLEND(1), 0x00812002); /* current * 1 + TFACTOR */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(near565(px(8, 8), 0x80, 0x00, 0x80));

    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | PP_BLEND_ENABLE(1) | PP_BLEND_ENABLE(2));
    wr(R3D_PP_TXCBLEND(1), 0x00810008); /* TFACTOR */
    wr(R3D_PP_TXABLEND(1), 0x00810004);
    wr(R3D_PP_TXCBLEND(2), 0x0081080a); /* T0 * 1 + current */
    wr(R3D_PP_TXABLEND(2), 0x00810001);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(near565(px(8, 8), 0x80, 0x00, 0x80));

    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | PP_BLEND_ENABLE(1));
    wr(R3D_PP_TXCBLEND(0), 0x02810008); /* TFACTOR, T1_EQ_TCUR */
    wr(R3D_PP_TXABLEND(0), 0x02810004);
    wr(R3D_PP_TXCBLEND(1), 0x0081200c); /* T1 * 1 + TFACTOR */
    wr(R3D_PP_TXABLEND(1), 0x00810001);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(near565(px(8, 8), 0x80, 0x00, 0x80));

    wr(R3D_PP_TXCBLEND(0), 0x00810008); /* TFACTOR; its alpha alone T0_EQ_TCUR */
    wr(R3D_PP_TXABLEND(0), 0x01810004);
    wr(R3D_PP_TXCBLEND(1), 0x0081280b); /* T0's alpha * 1 + T0 */
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(near565(px(8, 8), 0x40, 0xff, 0x40));

    plain_texture(0, R3D_TEX, 0xffc08080);
    wr(R3D_PP_TFACTOR(1), 0x00ff0000);
    wr(R3D_PP_MISC, 0x00000540);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | PP_BLEND_ENABLE(1) | PP_BLEND_ENABLE(2) | PP_ALPHA_TEST);
    wr(R3D_PP_TXCBLEND(0), 0x00d0008a); /* DOT3 of T0 and diffuse */
    wr(R3D_PP_TXABLEND(0), 0x01810002); /* its alpha, the sum, T0_EQ_TCUR */
    wr(R3D_PP_TXCBLEND(1), 0x00810008); /* TFACTOR */
    wr(R3D_PP_TXABLEND(1), 0x00810004);
    wr(R3D_PP_TXCBLEND(2), 0x00800800); /* current */
    wr(R3D_PP_TXABLEND(2), 0x00810005); /* T0's alpha */
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    CHECK(px(8, 8) == 0xf800);
    ati_radeon7000_pci_device.close(dev);
}

/* Texel (u, v) of a 64x64 RGB565 texture in rows (128 bytes a row) at
   BUS_TEX in the GART's window, its two pages apart in system memory. */
static void
bus_texel(unsigned u, unsigned v, uint16_t texel)
{
    const uint32_t at = v * 128 + u * 2;

    memcpy(&ram[((at < 0x1000) ? 0x40000 : 0x50000) + (at & 0xfff)], &texel, 2);
}

/* A texture outside video memory, behind the PCI GART: its bytes are
   read through the memory controller at each draw, so a change between
   two draws shows. */
static void
threed_bus_texture_tests(void)
{
    const float off[1] = { 0.0f };

    threed_open();
    put32(PT + (BUS_TEX >> 12) * 4, 0x40000);
    put32(PT + (BUS_TEX >> 12) * 4 + 4, 0x50000);
    for (unsigned v = 0; v < 64; v++)
        for (unsigned u = 0; u < 64; u++)
            bus_texel(u, v, texel565(u, v, 64));
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (6u << 8) | (6u << 12)); /* RGB565, 64x64 */
    wr(R3D_PP_TXOFFSET(0), GART_LO + BUS_TEX);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(64.0f, 1, off, 1.0f);
    CHECK(level_drawn(64));
    bus_texel(40, 50, 0xf800);
    d3d_textured_quad(64.0f, 1, off, 1.0f);
    CHECK(px(40, 50) == 0xf800 && px(41, 50) == texel565(41, 50, 64));
    ati_radeon7000_pci_device.close(dev);
}

/* Texture unit 0 through blend stage 0 with a square texture micro tiled
   at R3D_TEX: TXFORMAT format f, 2^log2 texels a side. */
static void
micro_texture(unsigned f, unsigned log2)
{
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), f | (log2 << 8) | (log2 << 12));
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
}

/* A DXT1 level in micro tiles, as Catalyst lays Quake III's: a 16x16
   texture of 4x4 blocks, 32 bytes a row of blocks, each block one colour
   (both endpoints it, every index 0), placed by the tiles. */
static void
threed_dxt_tiled_tests(void)
{
    const float off[1] = { 0.0f };
    int         ok     = 1;

    threed_open();
    for (unsigned by = 0; by < 4; by++)
        for (unsigned bx = 0; bx < 4; bx++) {
            const uint16_t c    = texel565(bx, by, 4);
            const uint8_t  b[8] = { c & 0xff, c >> 8, c & 0xff, c >> 8, 0, 0, 0, 0 };
            const uint32_t at   = (by >> 1) * 32 * 2 + (bx * 8 / 16) * 32 + (by & 1) * 16 + (bx * 8) % 16;

            memcpy(&dev->svga.vram[R3D_TEX + at], b, 8);
        }
    micro_texture(12, 4);
    d3d_textured_quad(16.0f, 1, off, 1.0f);
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++)
            ok &= px((int) x, (int) y) == texel565(x >> 2, y >> 2, 4);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* DXT23 (14) and DXT45 (15) (Mesa radeon_reg.h, radeon_tex.h) read
   S3TC's DXT3 and DXT5 blocks: 16 bytes a 4x4 block, alpha then a colour
   block whose four colours are c0, c1, (2c0 + c1)/3 and (c0 + 2c1)/3
   even when c0 <= c1 (Microsoft DirectX 7 SDK, Compressed Texture
   Formats). DXT3's alpha is 4 bits a texel from bit 0; DXT5's two
   endpoints and 3-bit indices, 0 the first, 1 the second, 2 to 7 between
   when the first is larger. An 8x8 texture of four like blocks, rows of
   blocks 32 bytes; texel i of a block takes colour index i & 3, blue,
   red, then two thirds and one third red; alpha i * 17 in DXT3, index
   i & 7 of 255 and 0 in DXT5: 255, 0, 218, 182, 145, 109, 72, 36, with
   TXFORMAT's ALPHA_IN_MAP as Mesa sets it. Drawn 1:1, then through an
   alpha test, GREATER than 80h. */
static void
threed_dxt35_tests(void)
{
    static const uint8_t colour[8] = { 0x1f, 0x00, 0x00, 0xf8, 0xe4, 0xe4, 0xe4, 0xe4 };
    const float          off[1]    = { 0.0f };
    const uint16_t       bg        = 0x1234;

    threed_open();
    for (unsigned f = 14; f < 16; f++) {
        uint8_t  block[16];
        uint64_t idx = 0;
        int      ok  = 1;

        if (f == 14) {
            for (unsigned k = 0; k < 8; k++)
                block[k] = (uint8_t) ((2 * k) | ((2 * k + 1) << 4));
        } else {
            for (unsigned i = 0; i < 16; i++)
                idx |= (uint64_t) (i & 7) << (3 * i);
            block[0] = 0xff;
            block[1] = 0x00;
            for (unsigned k = 0; k < 6; k++)
                block[2 + k] = (uint8_t) (idx >> (8 * k));
        }
        memcpy(&block[8], colour, 8);
        for (unsigned b = 0; b < 4; b++)
            memcpy(&dev->svga.vram[R3D_TEX + (b >> 1) * 32 + (b & 1) * 16], block, 16);
        wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
        wr(R3D_PP_TXFILTER(0), 0);
        wr(R3D_PP_TXFORMAT(0), f | 0x40 | (3u << 8) | (3u << 12)); /* ALPHA_IN_MAP, as Mesa sets it */
        wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
        wr(R3D_PP_TXCBLEND(0), 0x0081000a);
        wr(R3D_PP_TXABLEND(0), 0x00811005);
        wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
        d3d_textured_quad(8.0f, 1, off, 1.0f);
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++) {
                static const int rgb[4][3] = {
                    { 0,   0, 255 },
                    { 255, 0, 0   },
                    { 85,  0, 170 },
                    { 170, 0, 85  }
                };

                ok &= near565(px((int) x, (int) y), rgb[x & 3][0], rgb[x & 3][1], rgb[x & 3][2]);
            }
        CHECK(ok);

        wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0) | PP_ALPHA_TEST);
        wr(R3D_PP_MISC, 0x00000580);
        fill565(bg);
        d3d_textured_quad(8.0f, 1, off, 1.0f);
        ok = 1;
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++) {
                const unsigned i    = (y & 3) * 4 + (x & 3);
                const int      over = (f == 14) ? (i * 17 > 0x80) : ((i & 7) == 0 || ((i & 7) >= 2 && (i & 7) <= 4));

                ok &= (px((int) x, (int) y) == bg) == !over;
            }
        CHECK(ok);
        wr(R3D_PP_MISC, 0);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Texel (u, v) of face f of a cube map as RGB565: red f + 1, green v, blue u. */
static uint16_t
cube565(unsigned f, unsigned u, unsigned v)
{
    return (uint16_t) (((f + 1) << 11) | (v << 5) | u);
}

#define XP_FACES  (-0x1000) /* ATI's XP Direct3D driver: faces descending from face 0, 4 KB apart */
#define W98_FACES 0x2000    /* its Windows 98 driver: ascending, 8 KB apart */

/* A 4x4 RGB565 cube map on unit u, set 0, through blend stage 0, its faces in rows from bytes, engine address at,
   face f step * f bytes from face 0, the lowest face at at, as XP_FACES or W98_FACES lay one out; faces 1-4 of
   CUBIC_FACES' sizes and face 5 of f5's. */
static void
cube_map(unsigned u, uint8_t *bytes, uint32_t at, int32_t step, uint32_t sizes, uint32_t f5)
{
    static const uint32_t cubic[3] = { 0x1dd0, 0x1e00, 0x1e14 }; /* PP_CUBIC_OFFSET_Tu_0, Mesa radeon_reg.h */
    const uint32_t        pitch    = radeon_3d_level(4, 2, 2, 0, 0).pitch;
    const int32_t         first    = (step < 0) ? -5 * step : 0;

    for (unsigned f = 0; f < 6; f++) {
        const uint32_t face = (uint32_t) (first + (int32_t) f * step);

        for (unsigned v = 0; v < 4; v++)
            for (unsigned u = 0; u < 4; u++) {
                const uint16_t texel = cube565(f, u, v);

                memcpy(&bytes[face + v * pitch + u * 2], &texel, 2);
            }
        wr((f < 5) ? (cubic[u] + 4 * f) : R3D_PP_TXOFFSET(u), at + face);
    }
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(u) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(u), 0);
    wr(R3D_PP_TXFORMAT(u), 4 | (0x22u << 8) | (f5 << 16) | TXFORMAT_CUBIC | TXFORMAT_PERSPECTIVE); /* RGB565, 4x4 */
    wr(R3D_PP_TXOFFSET(u), at + (uint32_t) (first + 5 * step));
    wr(R3D_PP_CUBIC_FACES(u), sizes);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a + 2 * u); /* Tu colour times 1 */
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
}

/* A 4x4 quad at the top left of two Direct3D triangles whose corners look along d, set 0's S, T and Q, corner k at
   a reciprocal W of rhw[k]; its pixel at (1, 1). */
static uint16_t
d3d_cube_quad(const float d[3], const float rhw[4])
{
    static const unsigned corner[6] = { 0, 1, 2, 1, 3, 2 };
    uint32_t              p[2 + 6 * 9];

    p[0] = VF_D3D | VF_ST0 | VF_Q0;
    p[1] = VF_TRIS | (6u << VF_NUM_SHIFT);
    for (unsigned v = 0; v < 6; v++) {
        uint32_t      *q = &p[2 + 9 * v];
        const unsigned k = corner[v];

        q[0] = fl((float) ((k & 1) * 4));
        q[1] = fl((float) ((k >> 1) * 4));
        q[2] = fl(0.5f);
        q[3] = fl(rhw[k]);
        q[4] = 0xffffffff;
        q[5] = 0xff000000;
        for (unsigned i = 0; i < 3; i++)
            q[6 + i] = fl(d[i]);
    }
    packet3(0x29, 2 + 6 * 9, p);
    return px(1, 1);
}

/* Cube maps as ATI's XP (6.13.3276) and Windows 98 (4.13.7189) Direct3D drivers draw them (traces and video memory):
   TXFORMAT's CUBIC_MAP_ENABLE [30], faces 0-4 (+X, -X, +Y, -Y, +Z) at PP_CUBIC_OFFSET_T0_0-4, face 5 (-Z) at
   TXOFFSET, the direction set 0's S, T and Q. Each face's direction draws its texel (1, 3), at any reciprocal W,
   corner by corner, on each unit (its faces at PP_CUBIC_OFFSET_T0, T1 or T2), with the faces descending as XP lays
   them or ascending as Windows 98 does; a face of another size draws at its size, its rows still 32 bytes apart;
   faces behind the GART are read through it. A bump map on a cube map's set
   reads the set at the slot of a 2D unit that reads it alike, not at the cube map's. */
static void
threed_cube_map_tests(void)
{
    static const float dirs[6][3] = {
        { 1.0f,   -0.75f, 0.25f  },
        { -1.0f,  -0.75f, -0.25f },
        { -0.25f, 1.0f,   0.75f  },
        { -0.25f, -1.0f,  -0.75f },
        { -0.25f, -0.75f, 1.0f   },
        { 0.25f,  -0.75f, -1.0f  },
    };
    static const float one[4]   = { 1.0f, 1.0f, 1.0f, 1.0f };
    static const float mixed[4] = { 1.0f, 0.5f, 2.0f, 0.25f };
    static const float zero[2]  = { 0.0f, 0.0f };
    int                ok       = 1;

    threed_open();
    for (unsigned l = 0; l < 2; l++)
        for (unsigned u = 0; u < R3D_UNITS; u++) {
            cube_map(u, &dev->svga.vram[R3D_TEX], FB + R3D_TEX, l ? W98_FACES : XP_FACES, 0x22222222, 0x22);
            for (unsigned f = 0; f < 6; f++)
                ok &= (d3d_cube_quad(dirs[f], one) == cube565(f, 1, 3)) && (d3d_cube_quad(dirs[f], mixed) == cube565(f, 1, 3));
        }
    CHECK(ok);
    cube_map(0, &dev->svga.vram[R3D_TEX], FB + R3D_TEX, XP_FACES, 0x22222222, 0x22);
    wr(R3D_PP_CUBIC_FACES(0), 0x22212222); /* face 3 2x4: s 0.375, t 0.875 */
    CHECK(d3d_cube_quad(dirs[3], one) == cube565(3, 0, 3));
    cube_map(0, &dev->svga.vram[R3D_TEX], FB + R3D_TEX, XP_FACES, 0x22222222, 0x12); /* face 5 4x2 */
    CHECK(d3d_cube_quad(dirs[5], one) == cube565(5, 1, 1));

    /* 3DMark 2000's bump layout with the cube map on unit 0, set 1, as the environment map and the bump map */
    cube_map(0, &dev->svga.vram[R3D_TEX + 0x10000], FB + R3D_TEX + 0x10000, XP_FACES, 0x22222222, 0x22);
    wr(R3D_PP_TXFORMAT(0), 4 | (0x2222u << 8) | (1u << 24) | TXFORMAT_CUBIC);
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_TXFILTER(1), 0);
    wr(R3D_PP_TXFORMAT(1), 4 | (4u << 8) | (4u << 12) | (1u << 24));
    wr(R3D_PP_TXOFFSET(1), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(1), 0x0081000c); /* T1 colour times 1 */
    wr(R3D_PP_TXABLEND(1), 0x00811005);
    bump_map(&dev->svga.vram[R3D_TEX + 0x1000], FB + R3D_TEX + 0x1000, 1, 0, -64, 16);
    wr(R3D_PP_ROT_MATRIX_0, 0x09000000);
    wr(R3D_PP_ROT_MATRIX_1, 0x08000100);
    wr(R3D_PP_CNTL, 0x0c002070);
    d3d_textured_quad(16.0f, 2, zero, 1.0f);
    CHECK(level_moved(0, -8, 0));

    for (unsigned k = 0; k < 11; k++) /* the pages of either layout's faces */
        put32(PT + ((BUS_TEX >> 12) + k) * 4, 0x40000 + k * 0x1000);
    ok = 1;
    for (unsigned l = 0; l < 2; l++) {
        cube_map(0, &ram[0x40000], GART_LO + BUS_TEX, l ? W98_FACES : XP_FACES, 0x22222222, 0x22);
        ok &= (d3d_cube_quad(dirs[0], one) == cube565(0, 1, 3)) && (d3d_cube_quad(dirs[5], one) == cube565(5, 1, 3));
    }
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* Face f of threed_cube_face_size_tests, 2^lw x 2^lh RGB565 texels at offset, as the chip lays out a texture of that
   size: in rows padded to 32 bytes, or micro tiled in 16-byte by 2-line tiles, a row 16 bytes at least. */
static void
sized_cube_face(uint32_t offset, unsigned f, unsigned lw, unsigned lh, int micro)
{
    const uint32_t row   = 2u << lw;
    const uint32_t pitch = micro ? ((MAX(row, 16) + 15) & ~15u) : ((row + 31) & ~31u);

    for (unsigned v = 0; v < (1u << lh); v++)
        for (unsigned u = 0; u < (1u << lw); u++) {
            const uint16_t texel = cube565(f, u, v);
            const uint32_t at    = micro ? ((v >> 1) * pitch * 2 + (u * 2 / 16) * 32 + (v & 1) * 16 + (u * 2) % 16)
                                         : (v * pitch + u * 2);

            memcpy(&dev->svga.vram[offset + at], &texel, 2);
        }
}

/* Cube faces of sizes of their own (Mesa radeon_reg.h): face 0 of TXFORMAT's WIDTH and HEIGHT, faces 1-4 of
   PP_CUBIC_FACES' four, face 5 of TXFORMAT's F5_WIDTH and F5_HEIGHT, each sampled at its own size and laid out as a
   texture of that size in TXOFFSET's tiles. RGB565 faces 4 KB apart: +X 16x16, -X 32x32, +Y 16x32, -Y 32x16, +Z
   16x16, -Z 32x16. Each face's direction reads it at face coordinates (27/64, 55/64): texel (6, 13) of 16, (13, 27)
   of 32, (3, 6) of 8. The faces draw in rows, micro tiled, and with -X 8x8, its rows of 16 bytes padded to 32. */
static void
threed_cube_face_size_tests(void)
{
    static const unsigned lw[6]      = { 4, 5, 4, 5, 4, 5 };
    static const unsigned lh[6]      = { 4, 5, 5, 4, 4, 4 };
    static const float    sc         = -0.15625f; /* 2 (27/64) - 1 */
    static const float    tc         = 0.71875f;  /* 2 (55/64) - 1 */
    static const float    one[4]     = { 1.0f, 1.0f, 1.0f, 1.0f };
    const float           dirs[6][3] = {
        { 1.0f,  -tc,   -sc   },
        { -1.0f, -tc,   sc    },
        { sc,    1.0f,  tc    },
        { sc,    -1.0f, -tc   },
        { sc,    -tc,   1.0f  },
        { -sc,   -tc,   -1.0f },
    };
    uint32_t faces = 0;

    threed_open();
    for (unsigned f = 0; f < 6; f++) {
        if (f < 5)
            wr(R3D_PP_CUBIC_OFFSET(0, f), FB + R3D_TEX + f * 0x1000);
        if ((f >= 1) && (f <= 4))
            faces |= (lw[f] | (lh[f] << 4)) << (8 * (f - 1));
    }
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (lw[0] << 8) | (lh[0] << 12) | (lw[5] << 16) | (lh[5] << 20) | TXFORMAT_CUBIC | TXFORMAT_PERSPECTIVE);
    wr(R3D_PP_CUBIC_FACES(0), faces);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a); /* T0 colour times 1 */
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (int micro = 0; micro < 2; micro++) {
        int ok = 1;

        for (unsigned f = 0; f < 6; f++)
            sized_cube_face(R3D_TEX + f * 0x1000, f, lw[f], lh[f], micro);
        wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 5 * 0x1000 + (micro ? 0x08 : 0)); /* MICRO_TILE_X2 */
        for (unsigned f = 0; f < 6; f++)
            ok &= d3d_cube_quad(dirs[f], one) == cube565(f, (27u << lw[f]) >> 6, (55u << lh[f]) >> 6);
        CHECK(ok);
    }
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 5 * 0x1000);
    wr(R3D_PP_CUBIC_FACES(0), (faces & ~0xffu) | 0x33); /* -X 8x8 */
    sized_cube_face(R3D_TEX + 0x1000, 1, 3, 3, 0);
    CHECK(d3d_cube_quad(dirs[1], one) == cube565(1, 3, 6));
    ati_radeon7000_pci_device.close(dev);
}

/* A texture of no power-of-two size, as the X server's textured video
   and EXA's composite draw them: NON_POWER2 [7] takes its size from
   PP_TEX_SIZE (12x6, each less one) and its row pitch from PP_TEX_PITCH
   (bytes less 32), coordinates 0 to 1 spanning it. A 12x12 quad: pixel
   (x, y) has texel (x, y / 2). */
static void
threed_npot_texture_tests(void)
{
    const float off[1] = { 0.0f };
    int         ok     = 1;

    threed_open();
    for (unsigned v = 0; v < 6; v++)
        for (unsigned u = 0; u < 12; u++) {
            const uint16_t texel = texel565(u, v, 16);

            memcpy(&dev->svga.vram[R3D_TEX + v * 64 + u * 2], &texel, 2);
        }
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0x11000000); /* clamp to the last texel */
    wr(R3D_PP_TXFORMAT(0), 4 | 0x80);   /* RGB565, NON_POWER2 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
    wr(R3D_PP_TEX_SIZE(0), 11 | (5u << 16));
    wr(R3D_PP_TEX_PITCH(0), 64 - 32);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(12.0f, 1, off, 1.0f);
    for (unsigned y = 0; y < 12; y++)
        for (unsigned x = 0; x < 12; x++)
            ok &= px((int) x, (int) y) == texel565(x, y >> 1, 16);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* A 4:2:2 texture as the X server's textured video draws YUY2 (VYUY422,
   bytes Y0 U Y1 V) and UYVY (YVYU422, bytes U Y0 V Y1) through
   TXFILTER's YUV_TO_RGB: 16x16 texels in rows, the pairs red and blue
   in turn by BT.601, each texel its own pair's chroma. */
static void
threed_yuv_texture_tests(void)
{
    static const struct {
        unsigned format;
        uint8_t  pair[2][4]; /* red, blue */
    } cases[2] = {
        { 10, { { 81, 90, 81, 240 }, { 41, 240, 41, 110 } } },
        { 11, { { 90, 81, 240, 81 }, { 240, 41, 110, 41 } } },
    };
    const float off[1] = { 0.0f };

    for (unsigned c = 0; c < 2; c++) {
        int ok = 1;

        threed_open();
        for (unsigned v = 0; v < 16; v++)
            for (unsigned p = 0; p < 8; p++)
                memcpy(&dev->svga.vram[R3D_TEX + v * 32 + p * 4], cases[c].pair[p & 1], 4);
        wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
        wr(R3D_PP_TXFILTER(0), 0x00100000);                               /* YUV_TO_RGB */
        wr(R3D_PP_TXFORMAT(0), cases[c].format | (4u << 8) | (4u << 12)); /* 16x16 */
        wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
        wr(R3D_PP_TXCBLEND(0), 0x0081000a);
        wr(R3D_PP_TXABLEND(0), 0x00811005);
        wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        for (unsigned y = 0; y < 16; y++)
            for (unsigned x = 0; x < 16; x++)
                ok &= px((int) x, (int) y) == ((x & 2) ? 0x001f : 0xf800);
        CHECK(ok);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* Planar video as the X server draws YV12 and I420 [xf86-video-ati
   6.13.1 radeon_textured_videofuncs.c]: PP_CNTL 00107070h (PLANAR_YUV
   [20] and three units and stages), unit 0 a Y8 plane of w x h at
   R3D_TEX, linear, YUV_TO_RGB (11100003h), units 1 and 2 the U and V Y8
   planes of cw x ch at R3D_TEX + 400h and + 800h on coordinate set 1,
   clamped to the last texel with filter's MAG_FILTER and MIN_FILTER,
   the X server's 3 linear; each NON_POWER2, in rows 64 bytes apart,
   every stage passing T0 (C = T0_COLOR, A = B = 0). */
static void
planar_video(unsigned w, unsigned h, unsigned cw, unsigned ch, uint32_t filter)
{
    wr(R3D_PP_CNTL, 0x00107070);
    for (unsigned n = 0; n < 3; n++) {
        wr(R3D_PP_TXFILTER(n), n ? (0x11000000 | filter) : 0x11100003);
        wr(R3D_PP_TXFORMAT(n), 8 | 0x80 | (n ? (1u << 24) : 0)); /* Y8, NON_POWER2, set 1 */
        wr(R3D_PP_TXOFFSET(n), FB + R3D_TEX + 0x400 * n);
        wr(R3D_PP_TEX_SIZE(n), n ? ((cw - 1) | ((ch - 1) << 16)) : ((w - 1) | ((h - 1) << 16)));
        wr(R3D_PP_TEX_PITCH(n), 64 - 32);
        wr(R3D_PP_TXCBLEND(n), 0x00802800);
        wr(R3D_PP_TXABLEND(n), 0x00800500);
    }
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
}

/* Planar video's 4:2:0: units 1 and 2 hold U and V of each 2x2 at half
   unit 0's size, rounded up. A 12x6 Y of columns of two texels red and
   blue in turn, by BT.601, drawn on a 12x12 quad, as one gfx3d texture,
   U and V nearest. */
static void
threed_planar_yuv_texture_tests(void)
{
    static const uint8_t yuv[2][3] = {
        { 81, 90,  240 },
        { 41, 240, 110 }
    }; /* red, blue */
    const float off[2] = { 0.0f, 0.0f };
    int         ok     = 1;

    threed_open();
    for (unsigned v = 0; v < 6; v++)
        for (unsigned u = 0; u < 12; u++) {
            const unsigned c = (u >> 1) & 1;

            dev->svga.vram[R3D_TEX + v * 64 + u]                       = yuv[c][0];
            dev->svga.vram[R3D_TEX + 0x400 + (v >> 1) * 64 + (u >> 1)] = yuv[c][1];
            dev->svga.vram[R3D_TEX + 0x800 + (v >> 1) * 64 + (u >> 1)] = yuv[c][2];
        }
    planar_video(12, 6, 6, 3, 0);
    d3d_textured_quad(12.0f, 2, off, 1.0f);
    for (unsigned y = 0; y < 12; y++)
        for (unsigned x = 0; x < 12; x++)
            ok &= px((int) x, (int) y) == ((x & 2) ? 0x001f : 0xf800);
    CHECK(ok);
    CHECK((dev->r3d.state.textures == 1) && (dev->r3d.state.texture[0].format == GFX3D_FMT_YUV_PLANAR)
          && (dev->r3d.state.texture[0].chroma_log2[0] == 1) && (dev->r3d.state.texture[0].chroma_log2[1] == 1));
    ati_radeon7000_pci_device.close(dev);
}

/* A chroma edge in planar video: an 8x8 Y of 10h, V 80h, U of columns
   80h, 80h, E0h and E0h, drawn 1:1. Units 1 and 2 linear, as the X
   server sets them, filter U and V at their own texels, pixel x's U
   (x + 0.5) / 2 - 0.5 chroma texels in: pixels 3 and 4 a quarter and
   three quarters from column 1 to 2. Nearest, each Y texel takes the U
   it lies in, column x / 2. */
static void
threed_planar_chroma_tests(void)
{
    static const struct {
        uint32_t filter; /* units 1 and 2's */
        uint8_t  u[8];   /* the U pixel column x reads */
    } cases[] = {
        { 3, { 0x80, 0x80, 0x80, 0x98, 0xc8, 0xe0, 0xe0, 0xe0 } },
        { 0, { 0x80, 0x80, 0x80, 0x80, 0xe0, 0xe0, 0xe0, 0xe0 } },
    };
    const float off[2] = { 0.0f, 0.0f };

    threed_open();
    memset(&dev->svga.vram[R3D_TEX], 0x10, 0x400);
    memset(&dev->svga.vram[R3D_TEX + 0x800], 0x80, 0x400);
    for (unsigned v = 0; v < 4; v++)
        for (unsigned c = 0; c < 4; c++)
            dev->svga.vram[R3D_TEX + 0x400 + v * 64 + c] = (c < 2) ? 0x80 : 0xe0;
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        int ok = 1;

        planar_video(8, 8, 4, 4, cases[k].filter);
        d3d_textured_quad(8.0f, 2, off, 1.0f);
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++)
                ok &= near_yuv(px((int) x, (int) y), 0x10, cases[k].u[x], 0x80);
        CHECK(ok);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Planar U and V of a size per axis, the units' sizes against Y's: an
   8x8 Y of 10h, U 80h + 20h a chroma column and V 80h + 10h a chroma
   row, nearest; 4x8 (half across, full down, as YV16) and 2x4 (a
   quarter across, half down). Pixel (x, y) reads column x >> sx, row
   y >> sy. */
static void
threed_planar_subsampling_tests(void)
{
    static const struct {
        unsigned cw;
        unsigned ch;
        unsigned sx;
        unsigned sy;
    } cases[] = {
        { 4, 8, 1, 0 },
        { 2, 4, 2, 1 },
    };
    const float off[2] = { 0.0f, 0.0f };

    threed_open();
    memset(&dev->svga.vram[R3D_TEX], 0x10, 0x400);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        int ok = 1;

        for (unsigned v = 0; v < cases[k].ch; v++)
            for (unsigned c = 0; c < cases[k].cw; c++) {
                dev->svga.vram[R3D_TEX + 0x400 + v * 64 + c] = (uint8_t) (0x80 + 0x20 * c);
                dev->svga.vram[R3D_TEX + 0x800 + v * 64 + c] = (uint8_t) (0x80 + 0x10 * v);
            }
        planar_video(8, 8, cases[k].cw, cases[k].ch, 0);
        d3d_textured_quad(8.0f, 2, off, 1.0f);
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++)
                ok &= near_yuv(px((int) x, (int) y), 0x10, (int) (0x80 + 0x20 * (x >> cases[k].sx)),
                               (int) (0x80 + 0x10 * (y >> cases[k].sy)));
        CHECK(ok);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* A level its tiles pad: a 4x4 RGB565 texture micro tiled has 8 bytes a
   row in 16-byte tiles, 64 bytes for its 16 texels, so its order spans
   32 places, which gfx3d's guard and caches read. */
static void
threed_padded_level_tests(void)
{
    const float off[1] = { 0.0f };

    threed_open();
    micro_level(R3D_TEX, 4);
    micro_texture(4, 2);
    d3d_textured_quad(4.0f, 1, off, 1.0f);
    CHECK(level_drawn(4));
    CHECK(dev->r3d.state.texture[0].order && (dev->r3d.state.texture[0].order[0].places == 32));
    ati_radeon7000_pci_device.close(dev);
}

/* A level of another tiling than the first's: a 128x128 RGB565 texture
   macro and micro tiled, its level 0 in macro tiles (256-byte rows), its
   level 1 in micro tiles (128-byte rows) at +8000h, drawn half size. */
static void
threed_mixed_level_tests(void)
{
    const float off[1] = { 0.0f };

    threed_open();
    memset(&dev->svga.vram[R3D_TEX], 0xff, 0x8000);
    micro_level(R3D_TEX + 0x8000, 64);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), (2u << 1) | (1u << 16));     /* nearest, the nearest level, to level 1 */
    wr(R3D_PP_TXFORMAT(0), 4 | (7u << 8) | (7u << 12)); /* RGB565, 128x128 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x0c);        /* macro and micro tiled */
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(64.0f, 1, off, 1.0f);
    CHECK(level_drawn(64));
    ati_radeon7000_pci_device.close(dev);
}

/* A texel of a 128x128 RGB565 texture, each its own. */
static uint16_t
mm_texel(unsigned u, unsigned v)
{
    return (uint16_t) ((u << 9) | (v << 2) | 1);
}

/* A 128x128 RGB565 texture under TXOFFSET 0Ch, its level 0 in micro
   tiles in macro tiles (256-byte rows) as icd_macro_micro lays them,
   each texel read where it lies. */
static void
threed_macro_micro_texture_tests(void)
{
    const float off[1] = { 0.0f };
    int         ok     = 1;

    threed_open();
    for (unsigned v = 0; v < 128; v++)
        for (unsigned u = 0; u < 128; u++) {
            const uint16_t t = mm_texel(u, v);

            memcpy(&dev->svga.vram[R3D_TEX + icd_macro_micro(256, u * 2, v)], &t, 2);
        }
    wr(R3D_RB3D_COLORPITCH, 256);
    wr(R3D_RB3D_CNTL, 4 << RB3D_FORMAT_SHIFT);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (7u << 8) | (7u << 12)); /* RGB565, 128x128 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x0c);        /* macro and micro tiled */
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    d3d_textured_quad(128.0f, 1, off, 1.0f);
    for (unsigned y = 0; y < 128; y++)
        for (unsigned x = 0; x < 128; x++)
            ok &= px((int) x, (int) y) == mm_texel(x, y);
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);
}

/* Anisotropic filtering: TXFILTER's MIN_FILTER 8-11 under MAX_ANISO
   [7:5], 0-4 for 1:1 to 16:1, as Mesa writes them for
   EXT_texture_filter_anisotropic [radeon_tex.c radeonSetTexFilter],
   drawn by gfx3d's footprint rule. A 64x16 ARGB8888 map on a 16x16
   quad, s 4 texels a pixel across and t 1 down; level 0 red of 10h,
   10h, 10h and F0h a column in turn, level 1 green, level 2 blue. At 1:1
   a pixel reads level 2 (log2 4), at 2:1 level 1, at 4:1 and 16:1 level
   0, the mean of the four texels it spans, 48h; the bilinear 9, of one
   level, reads 10h, columns 1 and 2, in one sample. A plain filter
   takes no anisotropy whatever MAX_ANISO says. */
static void
threed_anisotropy_tests(void)
{
    static const uint8_t red[4] = { 0x10, 0x10, 0x10, 0xf0 };
    static const struct {
        uint32_t min;
        uint32_t aniso;
        uint16_t want;
    } cases[] = {
        { 10, 0, 0x001f }, /* ANISO_NEAREST_MIP_NEAREST */
        { 10, 1, 0x07e0 },
        { 10, 2, 0x4800 },
        { 10, 4, 0x4800 },
        { 2,  2, 0x001f }, /* NEAREST_MIP_NEAREST */
        { 9,  0, 0x1000 }, /* ANISO_LINEAR */
        { 9,  2, 0x4800 },
        { 11, 0, 0x001f }, /* ANISO_NEAREST_MIP_LINEAR */
        { 11, 2, 0x4800 },
    };
    const float off[1] = { 0.0f };

    threed_open();
    for (unsigned l = 0; l < 3; l++) {
        const radeon_level_t lv = radeon_3d_level(6, 6, 4, 0, l);

        for (unsigned v = 0; v < (16u >> l); v++)
            for (unsigned u = 0; u < (64u >> l); u++) {
                const uint32_t texel = l ? ((l == 1) ? 0xff00ff00 : 0xff0000ff) : (0xff000000u | ((uint32_t) red[u & 3] << 16));

                memcpy(&dev->svga.vram[R3D_TEX + lv.offset + v * lv.pitch + u * 4], &texel, 4);
            }
    }
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFORMAT(0), 6 | (6u << 8) | (4u << 12)); /* ARGB8888, 64x16, in rows */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        int ok = 1;

        wr(R3D_PP_TXFILTER(0), (cases[k].min << 1) | (cases[k].aniso << 5) | (2u << 16)); /* to level 2, repeating */
        d3d_textured_quad(16.0f, 1, off, 1.0f);
        for (unsigned y = 0; y < 16; y++)
            for (unsigned x = 0; x < 16; x++)
                ok &= px((int) x, (int) y) == cases[k].want;
        if (!ok)
            fprintf(stderr, "anisotropy: MIN_FILTER %u, MAX_ANISO %u: (0, 0) %04x\n", cases[k].min, cases[k].aniso, px(0, 0));
        CHECK(ok);
    }
    ati_radeon7000_pci_device.close(dev);
}

/* Corners (10, 10), (50, 10), (10, 50), (50, 50) at R3D_VTX, Direct3D
   vertices in red, and a draw's VF_CNTL of a triangle list: its count,
   its walk (1 indices, 2 a list), TCL. */
#define VF_WALK(n)          ((n) << VF_WALK_SHIFT)
#define VF_BUF(walk, count) (0x104u | VF_WALK(walk) | ((count) << VF_NUM_SHIFT))

static void
vbuf_open(void)
{
    static const float xy[4][2] = {
        { 10, 10 },
        { 50, 10 },
        { 10, 50 },
        { 50, 50 }
    };

    threed_open();
    for (unsigned v = 0; v < 4; v++) {
        const uint32_t d[6] = { fl(xy[v][0]), fl(xy[v][1]), fl(0.5f), fl(1.0f), 0xffff0000, 0xff000000 };

        memcpy(&dev->svga.vram[R3D_VTX + v * sizeof(d)], d, sizeof(d));
    }
}

/* The first triangle's pixels, and the second's, drawn red, or not. */
static int
halves(int first, int second)
{
    return (px(15, 15) == (first ? 0xf800 : 0)) && (px(45, 45) == (second ? 0xf800 : 0));
}

/* Vertex buffers [Mesa radeon_ioctl.c, Linux radeon_state.c]: the
   arrays LOAD_VBPNTR loads feed DRAW_VBUF in order and DRAW_INDX by its
   16-bit indices, the first in a dword's low half; two arrays make a
   vertex of their parts one after the other; RNDR_GEN_INDX_PRIM reads
   whole vertices at its own address, in order or by index; its second
   dword, the highest index the DRM's checker allows (Linux r100.c,
   r100_packet3_check), does not limit the draw: Mesa sends its
   vertex_max there (radeon_ioctl.c, radeonAllocEltsOpenEnded), 0 in the
   7.7.1 trace, and draws on the card. The RV100 has no TCL: a TCL draw
   draws nothing there (not modelled further). */
static void
threed_vertex_buffer_tests(void)
{
    const uint32_t one[]     = { 1, 6 | (6u << 8), FB + R3D_VTX };
    const uint32_t list[]    = { VF_D3D, VF_BUF(2, 3) };
    const uint32_t indexed[] = { VF_D3D, VF_BUF(1, 3), 0x00030001, 0x00000002 };
    const uint32_t tcl[]     = { VF_D3D, VF_BUF(2, 3) | VF_TCL };
    uint32_t       gen[]     = { FB + R3D_VTX, 4, VF_D3D, VF_BUF(2, 3) };
    uint32_t       gen_ind[] = { FB + R3D_VTX, 4, VF_D3D, VF_BUF(1, 3), 0x00030001, 0x00000002 };
    uint32_t       two[4];

    vbuf_open();
    packet3(0x2f, 3, one);
    packet3(0x28, 2, list);
    CHECK(halves(1, 0));
    ati_radeon7000_pci_device.close(dev);

    vbuf_open();
    packet3(0x2f, 3, one);
    packet3(0x2a, 4, indexed);
    CHECK(halves(0, 1));
    ati_radeon7000_pci_device.close(dev);

    /* positions (four dwords) and colours (two) apart */
    vbuf_open();
    for (unsigned v = 0; v < 3; v++) {
        memcpy(&dev->svga.vram[R3D_VTX + 0x1000 + v * 16], &dev->svga.vram[R3D_VTX + v * 24], 16);
        memcpy(&dev->svga.vram[R3D_VTX + 0x2000 + v * 8], &dev->svga.vram[R3D_VTX + v * 24 + 16], 8);
    }
    memset(&dev->svga.vram[R3D_VTX], 0, 4 * 24);
    two[0] = 2;
    two[1] = 4 | (4u << 8) | (2u << 16) | (2u << 24);
    two[2] = FB + R3D_VTX + 0x1000;
    two[3] = FB + R3D_VTX + 0x2000;
    packet3(0x2f, 4, two);
    packet3(0x28, 2, list);
    CHECK(halves(1, 0));
    ati_radeon7000_pci_device.close(dev);

    vbuf_open();
    packet3(0x23, 4, gen);
    CHECK(halves(1, 0));
    packet3(0x23, 6, gen_ind);
    CHECK(halves(1, 1));
    ati_radeon7000_pci_device.close(dev);

    vbuf_open();
    gen[1]     = 0;
    gen_ind[1] = 0;
    packet3(0x23, 4, gen);
    CHECK(halves(1, 0));
    packet3(0x23, 6, gen_ind);
    CHECK(halves(1, 1));
    ati_radeon7000_pci_device.close(dev);

    vbuf_open();
    packet3(0x2f, 3, one);
    packet3(0x28, 2, tcl);
    CHECK(halves(0, 0) && (rd(RADEON_CP_RB_RPTR) == ring_end));
    ati_radeon7000_pci_device.close(dev);
}

/* 33h INDX_BUFFER, 34h to 36h 3D_DRAW_VBUF_2, _IMMD_2 and _INDX_2 (28h
   to 2Ah without VTX_FMT, which SE_VTX_FMT gives) and 37h 3D_CLEAR_HIZ
   are the R200 microcode's: the Linux DRM refuses them unless R200
   microcode is loaded, "r100 ... have no high-level z-buffer"
   (radeon_drv.h; radeon_state.c, radeon_check_and_fixup_packet3). No R100
   driver sends them. Each in its R200 form, with SE_VTX_FMT set, the
   arrays loaded and a depth buffer: the engines take none, nothing is
   drawn, the depth is kept and the stream goes on past it. */
static void
threed_r200_packets_tests(void)
{
    const uint32_t one[] = { 1, 6 | (6u << 8), FB + R3D_VTX };
    struct {
        uint8_t  op;
        uint32_t n;
        uint32_t body[20];
    } pkt[] = {
        { 0x33, 3,  { 0x80000810, FB + R3D_VTX, 3 }          },
        { 0x34, 1,  { VF_BUF(2, 3) }                         },
        { 0x35, 19, { VF_TRIS | (3u << VF_NUM_SHIFT) }       },
        { 0x36, 3,  { VF_BUF(1, 3), 0x00010000, 0x00000002 } },
        { 0x37, 3,  { 0, 16 * 16, 0 }                        }
    };

    for (unsigned i = 0; i < sizeof(pkt) / sizeof(pkt[0]); i++) {
        const uint32_t fence[] = { (RADEON_SCRATCH_REG0 + 8) >> 2, 0x52520000u | pkt[i].op };

        vbuf_open();
        memcpy(&pkt[2].body[1], &dev->svga.vram[R3D_VTX], 18 * 4);
        wr(R3D_RB3D_DEPTHOFFSET, FB + R3D_DEPTH);
        wr(R3D_RB3D_DEPTHPITCH, 256);
        wr(R3D_RB3D_DEPTHCLEARVALUE, 0xffff);
        memset(&dev->svga.vram[R3D_DEPTH], 0x11, 256 * 256 * 2);
        wr(R3D_SE_VTX_FMT, VF_D3D);
        packet3(0x2f, 3, one);
        packet3(pkt[i].op, pkt[i].n, pkt[i].body);
        cp_put(2, fence);
        if (!halves(0, 0) || (depth(0, 0) != 0x1111) || (rd(RADEON_SCRATCH_REG0 + 8) != fence[1]))
            fprintf(stderr, "packet %02xh: ", pkt[i].op);
        CHECK(halves(0, 0) && depth(0, 0) == 0x1111 && rd(RADEON_SCRATCH_REG0 + 8) == fence[1]);
        CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* v swapped as the engines' swap fields 1, 2 and 3 swap: bytes in
   words, bytes in the dword, words [M6 RRG, RBBM_GUICNTL]. */
static uint32_t
swap_dword(uint32_t v, unsigned mode)
{
    switch (mode) {
        case 1:
            return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu);
        case 2:
            return (v << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | (v >> 24);
        default:
            return (v << 16) | (v >> 16);
    }
}

/* SE_CNTL_STATUS VC_SWAP [1:0] swaps the vertex dwords the vertex fetch
   reads from memory, as a big-endian host writes them: Mesa sets
   VC_32BIT_SWAP there for its DMA vertex arrays [Mesa
   radeon_state_init.c]. A packet's own vertices come through the CP's own swap, not this. */
static void
threed_vc_swap_tests(void)
{
    const uint32_t one[]  = { 1, 6 | (6u << 8), FB + R3D_VTX };
    const uint32_t list[] = { VF_D3D, VF_BUF(2, 3) };
    uint32_t       own[2 + 3 * 6];

    for (unsigned m = 1; m < 4; m++) {
        vbuf_open();
        memcpy(&own[2], &dev->svga.vram[R3D_VTX], 3 * 6 * 4);
        for (unsigned i = 0; i < 3 * 6; i++) {
            const uint32_t v = swap_dword(own[2 + i], m);

            memcpy(&dev->svga.vram[R3D_VTX + i * 4], &v, 4);
        }
        wr(R3D_SE_CNTL_STATUS, m);
        packet3(0x2f, 3, one);
        packet3(0x28, 2, list);
        CHECK(halves(1, 0));
        ati_radeon7000_pci_device.close(dev);
    }

    vbuf_open();
    own[0] = VF_D3D;
    own[1] = VF_BUF(3, 3);
    memcpy(&own[2], &dev->svga.vram[R3D_VTX], 3 * 6 * 4);
    wr(R3D_SE_CNTL_STATUS, 2);
    packet3(0x29, 2 + 3 * 6, own);
    CHECK(halves(1, 0));
    ati_radeon7000_pci_device.close(dev);
}

/* MMIO draws as the X server's EXA composite draws without the CP
   [xf86-video-ati 6.9.0 radeon_exa_render.c, RadeonCompositeTile]:
   SE_VTX_FMT, SE_VF_CNTL with WALK 3, then each vertex dword to
   SE_PORT_DATA0; the primitive draws at its last dword. A new
   SE_VF_CNTL starts a new draw; one of another walk none (modelled). */
static void
threed_mmio_draw_tests(void)
{
    static const float xy[4][2] = {
        { 10, 10 },
        { 50, 10 },
        { 10, 50 },
        { 50, 50 }
    };
    uint32_t d[4][6];

    threed_open();
    for (unsigned v = 0; v < 4; v++) {
        const uint32_t c[6] = { fl(xy[v][0]), fl(xy[v][1]), fl(0.5f), fl(1.0f), 0xffff0000, 0xff000000 };

        memcpy(d[v], c, sizeof(c));
    }
    wr(R3D_SE_VTX_FMT, VF_D3D);
    wr(R3D_SE_VF_CNTL, (VF_TRIS & ~VF_WALK(3)) | VF_WALK(2) | (3u << VF_NUM_SHIFT));
    for (unsigned i = 0; i < 18; i++)
        wr(R3D_SE_PORT_DATA0, d[i / 6][i % 6]);
    CHECK(halves(0, 0));
    wr(R3D_SE_VF_CNTL, VF_TRIS | (3u << VF_NUM_SHIFT));
    for (unsigned i = 0; i < 17; i++)
        wr(R3D_SE_PORT_DATA0, d[i / 6][i % 6]);
    CHECK(halves(0, 0));
    wr(R3D_SE_PORT_DATA0, d[2][5]);
    CHECK(halves(1, 0));

    /* a draw cut short by the next SE_VF_CNTL draws nothing */
    wr(R3D_SE_VF_CNTL, VF_TRIS | (3u << VF_NUM_SHIFT));
    for (unsigned i = 6; i < 18; i++)
        wr(R3D_SE_PORT_DATA0, d[i / 6][i % 6]);
    wr(R3D_SE_VF_CNTL, VF_TRIS | (3u << VF_NUM_SHIFT));
    for (unsigned i = 6; i < 24; i++)
        wr(R3D_SE_PORT_DATA0, d[i / 6][i % 6]);
    CHECK(halves(1, 1));
    ati_radeon7000_pci_device.close(dev);
}

/* PRIM_WALK 0 draws nothing, from the arrays or the packet's own
   vertices: no walk 0 is valid [Linux r100.c, r100_cs_track_check]. */
static void
threed_walk0_tests(void)
{
    const uint32_t one[]  = { 1, 6 | (6u << 8), FB + R3D_VTX };
    const uint32_t list[] = { VF_D3D, VF_BUF(0, 3) };
    uint32_t       own[2 + 3 * 6];

    vbuf_open();
    packet3(0x2f, 3, one);
    packet3(0x28, 2, list);
    CHECK(halves(0, 0));
    own[0] = VF_D3D;
    own[1] = VF_BUF(0, 3);
    memcpy(&own[2], &dev->svga.vram[R3D_VTX], 3 * 6 * 4);
    packet3(0x29, 2 + 3 * 6, own);
    CHECK(halves(0, 0));
    own[1] = VF_BUF(3, 3);
    packet3(0x29, 2 + 3 * 6, own);
    CHECK(halves(1, 0));
    ati_radeon7000_pci_device.close(dev);
}

/* The TCL as ATI's 4.13.7189 OpenGL driver drives it on the Radeon 7200
   for Quake III (trace): its registers, the scalars 48 to 51 at 1.0
   through the scalar port, the projection in MODELPROJECT_0's slot 4 at
   octword 16 through a one-register PACKET0 to the vector port, then
   3D_DRAW_VBUF of TCL vertices from two arrays, positions and colours. */
#define TCL_VECTOR_INDX 0x2200
#define TCL_VECTOR_DATA 0x2204
#define TCL_SCALAR_INDX 0x2208
#define TCL_SCALAR_DATA 0x220c
#define TCL_OUT_FMT     0x2254
#define TCL_OUT_SEL     0x2258
#define TCL_MAT_SEL_0   0x225c
#define TCL_MAT_SEL_1   0x2260
#define TCL_UCP_BLEND   0x2264
#define TCL_TEX_PROC    0x2268
#define TCL_LIGHT_MODEL 0x226c
#define TCL_PER_LIGHT_0 0x2270
#define TCL_SHININESS   0x2250
#define TCL_DRAW(p, n)  (0x000003d0u | (p) | ((n) << VF_NUM_SHIFT)) /* the driver's: a list by index, RGBA, TCL */
#define TCL_LINES       2
#define TCL_TRIS        4
#define RED_RGBA        0xff0000ff

static void
tcl_matrix(unsigned octword, const float m[16])
{
    uint32_t pkt[1 + 16];

    wr(TCL_VECTOR_INDX, octword | (1u << 16));
    pkt[0] = (15u << 16) | 0x8000 | (TCL_VECTOR_DATA >> 2); /* ONE_REG_WR */
    for (unsigned i = 0; i < 16; i++)
        pkt[1 + i] = fl(m[i]);
    cp_put(17, pkt);
}

/* A 7200 set up as the driver leaves it, the projection m: rows, x and y
   of a 256x256 viewport, depth 0 to 1. */
static void
tcl_open(const float m[16])
{
    const uint32_t vport[] = { fl(128.0f), fl(128.0f), fl(-128.0f), fl(128.0f), fl(0.5f), fl(0.5f) };

    threed_open_card(&ati_radeon7200_agp_device);
    for (unsigned r = 0; r < 6; r++)
        wr(R3D_SE_VPORT_XSCALE + 4 * r, vport[r]);
    wr(R3D_SE_CNTL, SE_OGL);
    wr(R3D_SE_COORD_FMT, 0x04010000);
    wr(TCL_OUT_FMT, 0x80000009);
    wr(TCL_OUT_SEL, 0x32100001);
    wr(TCL_MAT_SEL_0, 0xeb85fc96);
    wr(TCL_MAT_SEL_1, 0x3210da74);
    wr(TCL_UCP_BLEND, 0x10000000);
    wr(TCL_SCALAR_INDX, 48 | (1u << 16));
    for (unsigned i = 0; i < 4; i++)
        wr(TCL_SCALAR_DATA, fl(1.0f));
    tcl_matrix(16, m);
}

/* Vertices of format fmt: n of floats each, then a packed colour, then
   with after its floats each (texture coordinates, or the secondary
   position and normal), apart, as the drivers lay them out, drawn by the
   indices idx as a list of primitives prim. */
static void
tcl_draw_arrays(uint32_t prim, uint32_t fmt, unsigned floats, const float *pos, const float *after,
                unsigned after_floats, unsigned n, const uint16_t *idx, unsigned count)
{
    uint32_t vb[6] = { after ? 3 : 2, floats | (floats << 8) | (1u << 16) | (1u << 24),
                       FB + R3D_VTX, FB + R3D_VTX + 0x1000,
                       after_floats | (after_floats << 8), FB + R3D_VTX + 0x2000 };
    uint32_t pkt[2 + 16];

    for (unsigned v = 0; v < n; v++) {
        const uint32_t c = RED_RGBA;

        for (unsigned k = 0; k < floats; k++) {
            const uint32_t d = fl(pos[v * floats + k]);

            memcpy(&dev->svga.vram[R3D_VTX + (v * floats + k) * 4], &d, 4);
        }
        memcpy(&dev->svga.vram[R3D_VTX + 0x1000 + v * 4], &c, 4);
        for (unsigned k = 0; after && (k < after_floats); k++) {
            const uint32_t d = fl(after[v * after_floats + k]);

            memcpy(&dev->svga.vram[R3D_VTX + 0x2000 + (v * after_floats + k) * 4], &d, 4);
        }
    }
    packet3(0x2f, after ? 6 : 4, vb);
    pkt[0] = fmt;
    pkt[1] = TCL_DRAW(prim, count);
    for (unsigned i = 0; i < count; i += 2)
        pkt[2 + i / 2] = idx[i] | ((i + 1 < count) ? ((uint32_t) idx[i + 1] << 16) : 0);
    packet3(0x28, 2 + (count + 1) / 2, pkt);
}

static void
tcl_draw_format(uint32_t fmt, unsigned floats, const float *pos, unsigned n, const uint16_t *idx, unsigned count)
{
    tcl_draw_arrays(TCL_TRIS, fmt, floats, pos, NULL, 0, n, idx, count);
}

/* Positions of n floats each (x, y, z, and w for 4). */
static void
tcl_draw(unsigned floats, const float *pos, unsigned n, const uint16_t *idx, unsigned count)
{
    tcl_draw_format((floats == 4) ? (VF_Z | VF_W0 | VF_PKCOLOR) : (VF_Z | VF_PKCOLOR), floats, pos, n, idx, count);
}

static void
tcl_vector(unsigned octword, float x, float y, float z, float w)
{
    wr(TCL_VECTOR_INDX, octword | (1u << 16));
    wr(TCL_VECTOR_DATA, fl(x));
    wr(TCL_VECTOR_DATA, fl(y));
    wr(TCL_VECTOR_DATA, fl(z));
    wr(TCL_VECTOR_DATA, fl(w));
}

static const float tcl_identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

/* The TCL as the 7189 Direct3D driver drives it for 3DMark2000 (trace):
   MATRIX_SELECT_0 76543210h and _1 FEDCBA98h, MODELVIEW_0,
   IT_MODELVIEW_0 and MODELPROJECT_0 in slots 0, 4 and 8, the eye looking
   down +z (VS_EYE_VECTOR 0, 0, 1), UCP_VERT_BLEND_CTL 80408001h. Every
   matrix the identity here: eye space is clip space. */
static void
tcl_d3d_open(void)
{

    tcl_open(tcl_identity);
    wr(TCL_MAT_SEL_0, 0x76543210);
    wr(TCL_MAT_SEL_1, 0xfedcba98);
    wr(TCL_UCP_BLEND, 0x80408001);
    tcl_matrix(0, tcl_identity);
    tcl_matrix(32, tcl_identity);
    tcl_vector(124, 0.0f, 0.0f, 1.0f, 0.0f);
}

static void
tcl_port_tests(void)
{
    static const float ortho[16] = { 1.0f / 128, 0, 0, -1, 0, -1.0f / 128, 0, 1, 0, 0, -2, -1, 0, 0, 0, 1 };

    tcl_open(ortho);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    CHECK(dev->tcl.vector[16][0] == 1.0f / 128 && dev->tcl.vector[17][1] == -1.0f / 128 && dev->tcl.vector[19][3] == 1.0f);
    CHECK(dev->tcl.scalar[48] == 1.0f && dev->tcl.scalar[51] == 1.0f && dev->tcl.scalar[52] == 0.0f);

    /* Mesa's light upload: 24 dwords at stride 8 fill six arrays; six
       scalars at stride 8 one of each; reads walk as writes do. */
    wr(TCL_VECTOR_INDX, 64 | (8u << 16));
    for (unsigned i = 0; i < 24; i++)
        wr(TCL_VECTOR_DATA, fl((float) i));
    CHECK(dev->tcl.vector[64][0] == 0.0f && dev->tcl.vector[72][1] == 5.0f && dev->tcl.vector[104][3] == 23.0f);
    CHECK(dev->tcl.vector[65][0] == 0.0f);
    wr(TCL_SCALAR_INDX, 1 | (8u << 16));
    for (unsigned i = 0; i < 6; i++)
        wr(TCL_SCALAR_DATA, fl((float) (10 + i)));
    CHECK(dev->tcl.scalar[1] == 10.0f && dev->tcl.scalar[41] == 15.0f && dev->tcl.scalar[2] == 0.0f);
    wr(TCL_VECTOR_INDX, 72 | (8u << 16));
    CHECK(rd(TCL_VECTOR_DATA) == fl(4.0f) && rd(TCL_VECTOR_DATA) == fl(5.0f));
    wr(TCL_SCALAR_INDX, 9 | (8u << 16));
    CHECK(rd(TCL_SCALAR_DATA) == fl(11.0f) && rd(TCL_SCALAR_DATA) == fl(12.0f));

    /* The specular exponent: ATI's driver writes scalar 60, Mesa
       SHININESS; one word. */
    wr(TCL_SHININESS, fl(8.0f));
    CHECK(dev->tcl.scalar[60] == 8.0f);
    wr(TCL_SCALAR_INDX, 60 | (1u << 16));
    wr(TCL_SCALAR_DATA, fl(2.0f));
    CHECK(rd(TCL_SHININESS) == fl(2.0f));

    /* Mesa writes 2250h as the last of a 17-register run from 2210h
       (radeon_state_init.c's packet table), a plain register: a second
       write lands on scalar 60 again and moves neither port. */
    wr(TCL_VECTOR_INDX, 72 | (8u << 16));
    wr(TCL_SCALAR_INDX, 9 | (8u << 16));
    wr(TCL_SHININESS, fl(3.0f));
    wr(TCL_SHININESS, fl(5.0f));
    CHECK(dev->tcl.scalar[60] == 5.0f && dev->tcl.scalar[61] == 0.0f);
    CHECK(rd(TCL_VECTOR_DATA) == fl(4.0f) && rd(TCL_SCALAR_DATA) == fl(11.0f));
    ati_radeon7200_agp_device.close(dev);
}

/* Writing VECTOR_INDX restarts the dword count. The 7189 Direct3D driver
   writes 11 dwords at stride 8 from octword 88 (DIRPOS, HWVSPOT and three
   of ATTENUATION), then VS_FOG_PARAM (0, 3, -1/150, 0) and VS_EYE_VECTOR
   from octword 123, from their first dword (trace). */
static void
tcl_vector_restart_tests(void)
{
    static const float fog_eye[8] = { 0, 3, -1.0f / 150, 0, 0, 0, 1, 0 };

    tcl_d3d_open();
    tcl_vector(124, 0, 0, 0, 0);
    wr(TCL_VECTOR_INDX, 88 | (8u << 16));
    for (unsigned i = 0; i < 11; i++)
        wr(TCL_VECTOR_DATA, fl((float) (i + 1)));
    wr(TCL_VECTOR_INDX, 123 | (1u << 16));
    for (unsigned i = 0; i < 8; i++)
        wr(TCL_VECTOR_DATA, fl(fog_eye[i]));
    CHECK(dev->tcl.vector[96][0] == 5.0f && dev->tcl.vector[104][2] == 11.0f);
    CHECK(dev->tcl.vector[123][1] == 3.0f && dev->tcl.vector[123][2] == -1.0f / 150 && dev->tcl.vector[124][2] == 1.0f);
    ati_radeon7200_agp_device.close(dev);
}

/* STATE_FLUSH needs nothing: the 7189 GL driver never writes it and loads
   its projection right before a draw (trace); Mesa writes 0 ahead of each
   vector upload only (radeon_state_init.c OUT_VEC) and counts on earlier
   uploads staying. Quake III's 2D quad, its projection loaded over the
   identity without STATE_FLUSH, lands where that projection puts it, and
   again after Mesa's flush and a light upload. */
static void
tcl_state_flush_tests(void)
{
    static const float    ortho[16] = { 1.0f / 128, 0, 0, -1, 0, -1.0f / 128, 0, 1, 0, 0, -2, -1, 0, 0, 0, 1 };
    static const float    quad[]    = { 10, 10, 0, 50, 10, 0, 10, 50, 0, 50, 50, 0 };
    static const uint16_t idx[]     = { 0, 1, 2, 2, 1, 3 };

    tcl_open(tcl_identity);
    tcl_matrix(16, ortho);
    tcl_draw(3, quad, 4, idx, 6);
    CHECK(px(15, 15) == 0xf800 && px(45, 45) == 0xf800 && px(55, 30) == 0);
    fill565(0);
    wr(0x2284, 0);
    wr(TCL_VECTOR_INDX, 64 | (8u << 16));
    for (unsigned i = 0; i < 24; i++)
        wr(TCL_VECTOR_DATA, fl(0.5f));
    tcl_draw(3, quad, 4, idx, 6);
    CHECK(px(15, 15) == 0xf800 && px(45, 45) == 0xf800 && px(55, 30) == 0);
    CHECK(rd(0x2284) == 0);
    ati_radeon7200_agp_device.close(dev);
}

/* A triangle over the whole viewport at z 0.5, its vertices floats
   apart: position, then any normal. */
static const uint16_t tcl_tri[] = { 0, 1, 2 };

/* Linear TCL fog as the 7189 Direct3D driver sets it (trace):
   UCP_VERT_BLEND_CTL's TCL_FOG 3, VS_FOG_PARAM (0, C, D, 0) at octword
   123, f = C + D d, d the eye-space depth along VS_EYE_VECTOR; f goes to
   the specular alpha COMPUTE_SPECULAR gives, lighting off, which
   PP_FOG_COLOR's source 3 reads. Without COMPUTE_SPECULAR the input's
   specular alpha passes. */
static void
tcl_fog_tests(void)
{
    static const float tri[] = { -1, -1, 0.5f, 3, -1, 0.5f, -1, 3, 0.5f };

    tcl_d3d_open();
    wr(R3D_PP_CNTL, PP_FOG);
    wr(R3D_PP_FOG_COLOR, 0x060000ff); /* blue, by the specular alpha */
    tcl_vector(123, 0.0f, 1.0f, -0.5f, 0.0f);
    wr(TCL_UCP_BLEND, 0x80408301);
    wr(TCL_OUT_FMT, 0x800000c9);
    wr(TCL_OUT_SEL, 0x00000005);
    tcl_draw(3, tri, 3, tcl_tri, 3); /* f = 0.75 */
    CHECK(near565(px(128, 128), 191, 0, 64) && near565(px(10, 245), 191, 0, 64));
    wr(TCL_OUT_SEL, 0x00000001);
    tcl_draw(3, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == 0x001f);
    ati_radeon7200_agp_device.close(dev);
}

/* TCL lighting as the 7189 Direct3D driver sets it (trace):
   LIGHT_MODEL_CTL 20Dh (lighting in eye space, a local viewer, normals
   normalised, every colour source STATE_PREMULT: the light colours and
   VS_GLOBAL_AMBIENT come already times the material), PER_LIGHT_CTL 27h
   for a directional light: its ambient, diffuse and specular colours at
   octwords 64, 72 and 80 + i, the direction towards it at 88 + i.
   COMPUTE_DIFFUSE replaces the input colour; a normal facing away keeps
   the ambient terms. With SPECULAR_LIGHTS, an infinite viewer's
   specular takes the light's half vector at 96 + i, and
   DIFFUSE_SPECULAR_COMBINE adds it to the diffuse colour. */
static void
tcl_light_open(void)
{
    tcl_d3d_open();
    wr(TCL_LIGHT_MODEL, 0x20d);
    wr(TCL_PER_LIGHT_0, 0x27);
    tcl_vector(122, 0.1f, 0.0f, 0.0f, 1.0f);
    tcl_vector(64, 0.0f, 0.1f, 0.0f, 0.0f);
    tcl_vector(72, 0.5f, 0.25f, 1.0f, 0.0f);
    tcl_vector(80, 0.25f, 0.25f, 0.25f, 0.0f);
    tcl_vector(88, 0.0f, 0.0f, 1.0f, 0.0f);
    tcl_vector(96, 0.0f, 0.0f, 1.0f, 0.0f);
    wr(TCL_OUT_FMT, 0x80000089);
    wr(TCL_OUT_SEL, 0x00000003);
}

static void
tcl_light_tests(void)
{
    float lit[] = { -1, -1, 0.5f, 0, 0, 2, 3, -1, 0.5f, 0, 0, 2, -1, 3, 0.5f, 0, 0, 2 };

    tcl_light_open();
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, lit, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 153, 89, 255) && near565(px(10, 245), 153, 89, 255));

    for (unsigned v = 0; v < 3; v++)
        lit[v * 6 + 5] = -2.0f;
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, lit, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 25, 25, 0));

    for (unsigned v = 0; v < 3; v++)
        lit[v * 6 + 5] = 2.0f;
    wr(TCL_LIGHT_MODEL, 0x269); /* SPECULAR_LIGHTS, DIFFUSE_SPECULAR_COMBINE, no local viewer */
    wr(TCL_SHININESS, fl(4.0f));
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, lit, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 217, 153, 255));
    ati_radeon7200_agp_device.close(dev);
}

/* Two-sided lighting, UCP_VERT_BLEND_CTL's LIGHT_TWOSIDE [11], as Mesa
   sets it for GL_LIGHT_MODEL_TWO_SIDE (radeon_reg.h, radeon_state.c,
   which keeps the TCL only while the front and back materials match): a
   back face's colours are lit with the normal reversed (GL 1.2.1
   2.13.1), its facing the TCL's culling's, CULL_FRONT_IS_CCW naming the
   front. With tcl_light_tests' light along +z the counter-clockwise
   triangles, normal +z, take the diffuse (153, 89, 255) as fronts and
   the ambient (25, 25, 0) as backs; normal -z, as backs, the diffuse.
   One inside the planes, one cut, and that one flat-shaded. A line is
   front. */
static void
tcl_twoside_tests(void)
{
    float          small[] = { -0.5f, -0.5f, 0.5f, 0, 0, 2, 0.5f, -0.5f, 0.5f, 0, 0, 2, -0.5f, 0.5f, 0.5f, 0, 0, 2 };
    float          big[]   = { -1, -1, 0.5f, 0, 0, 2, 3, -1, 0.5f, 0, 0, 2, -1, 3, 0.5f, 0, 0, 2 };
    float          line[]  = { -0.5f, -1.0f / 256, 0.5f, 0, 0, 2, 0.5f, -1.0f / 256, 0.5f, 0, 0, 2 };
    const uint32_t flat    = (SE_OGL & ~(3u << SE_DIFFUSE_SHIFT)) | (1u << SE_DIFFUSE_SHIFT);

    tcl_light_open();
    wr(TCL_UCP_BLEND, 0x90408801); /* LIGHT_TWOSIDE, CCW fronts */
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, small, 3, tcl_tri, 3);
    CHECK(near565(px(96, 160), 153, 89, 255));
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, big, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 153, 89, 255));

    wr(TCL_UCP_BLEND, 0x80408801); /* CW fronts */
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, small, 3, tcl_tri, 3);
    CHECK(near565(px(96, 160), 25, 25, 0));
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, big, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 25, 25, 0));
    tcl_draw_arrays(TCL_LINES, VF_Z | VF_N0 | VF_PKCOLOR, 6, line, NULL, 0, 2, tcl_tri, 2);
    CHECK(near565(px(128, 128), 153, 89, 255));

    for (unsigned v = 0; v < 3; v++)
        small[v * 6 + 5] = big[v * 6 + 5] = -2.0f;
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, small, 3, tcl_tri, 3);
    CHECK(near565(px(96, 160), 153, 89, 255));
    wr(R3D_SE_CNTL, flat);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, big, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 153, 89, 255));
    wr(R3D_SE_CNTL, SE_OGL);
    wr(TCL_UCP_BLEND, 0x80408001); /* one-sided */
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, small, 3, tcl_tri, 3);
    CHECK(near565(px(96, 160), 25, 25, 0));
    ati_radeon7200_agp_device.close(dev);
}

/* Lighting with every source STATE_PREMULT, alpha 1, and light 0 an
   infinite one down +z, diffuse red 0.25, nothing else (Mesa's layout,
   radeon_state.c); every light's range cutoff FLT_MAX, as Mesa sets it
   (radeon_state_init.c). */
static void
tcl_red_light_open(void)
{
    tcl_d3d_open();
    wr(TCL_LIGHT_MODEL, 0x001);
    wr(TCL_PER_LIGHT_0, 0x01);
    tcl_vector(122, 0, 0, 0, 1);
    tcl_vector(72, 0.25f, 0, 0, 0);
    tcl_vector(88, 0, 0, 1, 0);
    wr(TCL_SCALAR_INDX, 32 | (1u << 16));
    for (unsigned i = 0; i < 8; i++)
        wr(TCL_SCALAR_DATA, fl(FLT_MAX));
    wr(TCL_OUT_FMT, 0x80000089);
    wr(TCL_OUT_SEL, 0x00000003);
}

/* The big triangle at z 0.5, normal (0, 0, 1). A local light at (1, 1,
   1.5) is 3 from each corner, at N.L 1/3. */
static const float tcl_lit[] = { -1, -1, 0.5f, 0, 0, 1, 3, -1, 0.5f, 0, 0, 1, -1, 3, 0.5f, 0, 0, 1 };

/* LIGHT_IN_MODELSPACE lights the position and normal as fetched: Mesa
   sets it when GL needs no eye coordinates, its lights then given in
   object space (radeon_state.c update_light). IT_MODELVIEW_0 turning +z
   to +x leaves the normal at N.L 0 in eye space and 1 in model space:
   red 0, then 0.25. A local light at (1, 1, 1.5), diffuse 0.75, with
   MODELVIEW_0 moving x by 100: N.L 1/3 in model space, red 0.25, about
   1/100 in eye space. */
static void
tcl_light_space_tests(void)
{
    static const float turn[16]  = { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1 };
    static const float moved[16] = { 1, 0, 0, 100, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

    tcl_red_light_open();
    tcl_matrix(16, turn);
    for (int model = 0; model < 2; model++) {
        wr(TCL_LIGHT_MODEL, 0x001 | (model ? 0x002 : 0));
        tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
        CHECK(near565(px(128, 128), model ? 64 : 0, 0, 0));
    }
    tcl_matrix(16, tcl_identity);
    tcl_matrix(0, moved);
    wr(TCL_PER_LIGHT_0, 0x09);
    tcl_vector(72, 0.75f, 0, 0, 0);
    tcl_vector(88, 1, 1, 1.5f, 1);
    for (int model = 0; model < 2; model++) {
        wr(TCL_LIGHT_MODEL, 0x001 | (model ? 0x002 : 0));
        tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
        CHECK(near565(px(128, 128), model ? 64 : 0, 0, 0));
    }
    ati_radeon7200_agp_device.close(dev);
}

/* RESCALE_NORMALS scales the normal by VS_EYE_VECTOR's w, where Mesa puts
   EYE_RESCALE_FACTOR, GL's normal rescale (radeon_state.c update_light,
   radeonLightingSpaceChange): w 2 doubles N.L, red 0.25 to 0.5;
   NORMALIZE_NORMALS then takes it back to unit length. */
static void
tcl_rescale_tests(void)
{
    static const uint32_t model[3] = { 0x001, 0x011, 0x019 };
    static const int      red[3]   = { 64, 128, 64 };

    tcl_red_light_open();
    tcl_vector(124, 0, 0, 1, 2);
    for (int m = 0; m < 3; m++) {
        wr(TCL_LIGHT_MODEL, model[m]);
        tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
        CHECK(near565(px(128, 128), red[m], 0, 0));
    }
    ati_radeon7200_agp_device.close(dev);
}

/* A local light's attenuation on Mesa's light block (radeon_context.h
   LIT_ATTEN_QUADRATIC to _CONST, LIT_ATTEN_CONST_INV; radeon_state.c
   radeonLightfv): octword 104 + i holds (q, l, c), and with
   CONSTANT_RANGE_ATTEN, which Mesa sets for a constant term alone,
   scalar 40 + i holds 1/c. Light 1 at (1, 1, 1.5), diffuse red 3:
   (1/18, 1/6, 1) gives 1 / (1 + 0.5 + 0.5), red 0.5; c 4 alone, 1/c
   0.25. */
static void
tcl_attenuation_tests(void)
{
    tcl_red_light_open();
    wr(TCL_PER_LIGHT_0, 0x00490000);
    tcl_vector(73, 3, 0, 0, 0);
    tcl_vector(89, 1, 1, 1.5f, 1);
    tcl_vector(105, 1.0f / 18, 1.0f / 6, 1, 0);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 128, 0, 0));
    wr(TCL_PER_LIGHT_0, 0x00c90000);
    tcl_vector(105, 0, 0, 4, 0);
    wr(TCL_SCALAR_INDX, 41 | (1u << 16));
    wr(TCL_SCALAR_DATA, fl(0.25f));
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 64, 0, 0));
    ati_radeon7200_agp_device.close(dev);
}

/* tcl_lit lit by light 0 at h above (1, 1, 0.5), the point its corners
   are all equally far from, with every scalar memory word light 0's spot
   and range read. */
static void
tcl_spot_light(float h, uint32_t ctl, float dcd, float exponent, float cutoff, float range)
{
    const float scalars[5] = { dcd, exponent, cutoff, 0, range };

    wr(TCL_PER_LIGHT_0, ctl);
    tcl_vector(88, 1, 1, 0.5f + h, 1);
    wr(TCL_SCALAR_INDX, 0 | (8u << 16));
    for (unsigned i = 0; i < 5; i++)
        wr(TCL_SCALAR_DATA, fl(scalars[i]));
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
}

/* A local light as ATI's Direct3D drivers send it (7189 and XP 6.13.3276
   traces of the light probe): octword 104 + i (0, 0, 1), scalar 40 + i
   1/c 1, the colours premultiplied, and PER_LIGHT_CTL EFh for a point
   light, FFh for a spot. */
static void
tcl_d3d_local_light_open(float red, float green)
{
    tcl_red_light_open();
    tcl_vector(64, 0, green, 0, 0);
    tcl_vector(72, red, 0, 0, 0);
    tcl_vector(96, 0, 0, 1, 0);
    tcl_vector(104, 0, 0, 1, 0);
    wr(TCL_SCALAR_INDX, 40 | (1u << 16));
    wr(TCL_SCALAR_DATA, fl(1.0f));
}

/* Direct3D's spot light on the TCL (7189 and XP traces): IS_SPOT with
   DUAL_CONE (bit 5), HWVSPOT the spot's direction negated, and the two
   cones as a line on L.S: for theta 0.4 and phi 1.0 scalar 16 + i holds
   1 / (cos(theta / 2) - cos(phi / 2)), 9.75762 (411C1F35h), scalar i
   (SS_LIGHT_DCD) -cos(phi / 2) times that, -8.56312 (C1090286h), scalar
   8 + i the falloff. The spot factor is that line held to 0 to 1, to the
   falloff, Direct3D 7's: 7 above, L.S = N.L = 0.92717, the line 0.48388,
   red 1 x 0.92717 x 0.48388 = 114, falloff 2 55; 2 above, outside the
   outer cone, 0, falloff 2 too; 50 above, inside the inner cone, the line
   past 1 but the spot 1, red 0.6 x 0.9984 = 153 (180 unheld). Without
   DUAL_CONE (Mesa, radeon_state.c) the cutoff is GL's cosine: 0.9 lets 7
   above through, red 0.92717 x 0.92717 = 219, 0.95 not. */
static void
tcl_dual_cone_tests(void)
{
    const float dcd = -8.563116f, cutoff = 9.757619f;

    tcl_d3d_local_light_open(1, 0);
    tcl_spot_light(7, 0xff, dcd, 1, cutoff, 10000);
    CHECK(near565(px(128, 128), 114, 0, 0));
    tcl_spot_light(7, 0xff, dcd, 2, cutoff, 10000);
    CHECK(near565(px(128, 128), 55, 0, 0));
    tcl_spot_light(2, 0xff, dcd, 2, cutoff, 10000);
    CHECK(near565(px(128, 128), 0, 0, 0));
    tcl_vector(72, 0.6f, 0, 0, 0);
    tcl_spot_light(50, 0xff, dcd, 1, cutoff, 10000);
    CHECK(near565(px(128, 128), 153, 0, 0));

    tcl_vector(72, 1, 0, 0, 0);
    tcl_spot_light(7, 0xdf, 0, 1, 0.9f, 10000);
    CHECK(near565(px(128, 128), 219, 0, 0));
    tcl_spot_light(7, 0xdf, 0, 1, 0.95f, 10000);
    CHECK(near565(px(128, 128), 0, 0, 0));
    ati_radeon7200_agp_device.close(dev);
}

/* Direct3D's light range on the TCL (7189 and XP traces): scalar 32 + i,
   SS_LIGHT_RANGE_CUTOFF, holds the range squared (0.81 for 0.9, 10000 for
   100; nearer, where the attenuation falls to 1/255), 0 for a directional
   light. A local light reaches no vertex farther than that, nor does its
   ambient; Mesa writes FLT_MAX there (radeon_state_init.c). tcl_lit's
   corners are 3 from the light, 1.5 above (1, 1, 0.5): red 0.75 x 1/3 =
   64 and green 128 with a cutoff of 10000 or 9.5, none with 4, which a
   cutoff on the distance would keep. A directional light down +z with a
   cutoff of 0 stays lit: red 191, green 128. */
static void
tcl_range_tests(void)
{
    static const float cutoffs[3] = { 10000, 9.5f, 4 };

    tcl_d3d_local_light_open(0.75f, 0.5f);
    for (unsigned k = 0; k < 3; k++) {
        tcl_spot_light(1, 0xef, 0, 0, 0, cutoffs[k]);
        CHECK(near565(px(128, 128), (k < 2) ? 64 : 0, (k < 2) ? 128 : 0, 0));
    }
    tcl_vector(88, 0, 0, 1, 0);
    wr(TCL_SCALAR_INDX, 32 | (1u << 16));
    wr(TCL_SCALAR_DATA, 0);
    wr(TCL_PER_LIGHT_0, 0x27);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tcl_lit, 3, tcl_tri, 3);
    CHECK(near565(px(128, 128), 191, 128, 0));
    ati_radeon7200_agp_device.close(dev);
}

/* A rectangle from x -1 to 0 over the viewport's height at z 0.5, each
   vertex's position followed by the n floats of tail; returns the floats
   a vertex. */
static unsigned
tcl_rect(float *rect, const float *tail, unsigned n)
{
    for (unsigned v = 0; v < 4; v++) {
        rect[v * (3 + n)]     = (v & 1) ? 0.0f : -1.0f;
        rect[v * (3 + n) + 1] = (v & 2) ? 1.0f : -1.0f;
        rect[v * (3 + n) + 2] = 0.5f;
        memcpy(&rect[v * (3 + n) + 3], tail, n * sizeof(float));
    }
    return 3 + n;
}

/* Whether row 128 is red from x0 to x1 and clear just outside them. */
static int
tcl_covers(unsigned x0, unsigned x1)
{
    return ((x0 < 4) || (px(x0 - 4, 128) == 0)) && (px(x0 + 4, 128) == 0xf800) && (px(x1 - 4, 128) == 0xf800)
        && ((x1 + 4 >= 256) || (px(x1 + 4, 128) == 0));
}

/* Vertex blending as ATI's XP Direct3D driver (6.13.3276) sets it for
   D3DVBLEND_1WEIGHT to _3WEIGHTS (trace): MATRIX_SELECT_0 76543210h and
   _1 FEDCBA98h, blend matrix n MODELVIEW_n in slot n, IT_MODELVIEW_n in
   4 + n, MODELPROJECT_n in 8 + n; the weights after each vertex's
   position, WEIGHT_COUNT of them, and UCP_VERT_BLEND_CTL's
   BLEND_OP_COUNT as many, POSITION and NORMAL_BLEND_OP_ENABLE and
   WGT_MINUS_ONE. Matrix n takes weight n, the last one less the others;
   without WGT_MINUS_ONE, which the driver always sets, its own weight
   (inferred). MODELPROJECT_1 to _3 move x by 0.5, 1 and -0.25, so a rectangle from
   x -1 to 0 moves by their blend. With no blend operations, as the
   driver draws D3DVBLEND_DISABLE with weights in the vertices, or with
   positions not blended, MODELPROJECT_0 places it alone; the colour
   after the weights reads red either way. Normals blend through
   IT_MODELVIEW_n: (1, 0, 0) and a quarter turn of it, (0, 1, 0), weight
   0.25, lit along x with normals not normalised (LIGHT_MODEL_CTL 205h,
   the driver's), give N.L 0.25. Eye-space positions blend through
   MODELVIEW_n: linear fog f = 1 - 0.5 d of the depth, MODELVIEW_1
   moving z by 1, weight 0.25: d = 0.5 + 0.75, f 0.375. */
static void
tcl_blend_tests(void)
{
    static const float    turn[16]   = { 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float    deeper[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1 };
    static const float    moves[]    = { 0.5f, 1.0f, -0.25f };
    static const uint16_t idx[]      = { 0, 1, 2, 2, 1, 3 };
    static const struct {
        uint32_t ctl;
        unsigned weights;
        float    w[3];
        unsigned shift; /* pixels the rectangle moves right */
    } cases[] = {
        { 0x80439001, 1, { 0.25f },               48 },
        { 0x8043a001, 2, { 0.25f, 0.5f },         64 },
        { 0x8043b001, 3, { 0.5f, 0.25f, 0.125f }, 28 },
        { 0x80408001, 3, { 0.5f, 0.25f, 0.125f }, 0  },
        { 0x80429001, 1, { 0.25f },               0  },
        { 0x00039001, 2, { 0.25f, 0.25f },        32 }, /* no WGT_MINUS_ONE: shares 0.25, w 0.5 */
    };
    static const float normal[] = { 0.25f, 1, 0, 0 }; /* a weight, then the normal */
    float              rect[4 * 7];

    tcl_d3d_open();
    for (unsigned n = 0; n < 3; n++) {
        const float move[16] = { 1, 0, 0, moves[n], 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

        tcl_matrix(4 * (9 + n), move);
    }
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const unsigned floats = tcl_rect(rect, cases[c].w, cases[c].weights);

        memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
        wr(TCL_UCP_BLEND, cases[c].ctl);
        tcl_draw_format(VF_Z | (cases[c].weights << 15) | VF_PKCOLOR, floats, rect, 4, idx, 6);
        CHECK(tcl_covers(cases[c].shift, 128 + cases[c].shift));
    }

    tcl_matrix(20, turn);
    wr(TCL_LIGHT_MODEL, 0x205);
    wr(TCL_PER_LIGHT_0, 0x27);
    tcl_vector(72, 1.0f, 1.0f, 1.0f, 0.0f);
    tcl_vector(88, 1.0f, 0.0f, 0.0f, 0.0f);
    wr(TCL_UCP_BLEND, 0x80439001);
    wr(TCL_OUT_FMT, 0x80000089);
    wr(TCL_OUT_SEL, 0x00000003);
    tcl_draw_format(VF_Z | (1u << 15) | VF_N0 | VF_PKCOLOR, tcl_rect(rect, normal, 4), rect, 4, idx, 6);
    CHECK(near565(px(128, 128), 64, 64, 64));

    tcl_matrix(4, deeper);
    wr(TCL_LIGHT_MODEL, 0);
    wr(R3D_PP_CNTL, PP_FOG);
    wr(R3D_PP_FOG_COLOR, 0x060000ff);
    tcl_vector(123, 0.0f, 1.0f, -0.5f, 0.0f);
    wr(TCL_UCP_BLEND, 0x80439301);
    wr(TCL_OUT_FMT, 0x800000c9);
    wr(TCL_OUT_SEL, 0x00000005);
    tcl_draw_format(VF_Z | (1u << 15) | VF_PKCOLOR, tcl_rect(rect, normal, 1), rect, 4, idx, 6);
    CHECK(near565(px(128, 128), 96, 0, 159));
    ati_radeon7200_agp_device.close(dev);
}

/* The weight the chip keeps, set as ATI's Direct3D drivers set the tween
   factor (XP 6.13.3276 and Windows 98 4.13.7189 traces): with
   UCP_VERT_BLEND_CTL 80408001h, a TCL draw of six vertices at one point,
   X, Y and the one weight each (VTX_FMT 00008000h, VF_CNTL 000603B4h). */
static void
tcl_weight(float t)
{
    uint32_t pkt[2 + 6 * 3] = { 1u << 15, 0x000603b4 };

    for (unsigned v = 0; v < 6; v++) {
        pkt[2 + v * 3] = fl(1.0f);
        pkt[3 + v * 3] = fl(1.0f);
        pkt[4 + v * 3] = fl(t);
    }
    wr(TCL_UCP_BLEND, 0x80408001);
    packet3(0x29, sizeof(pkt) / sizeof(pkt[0]), pkt);
}

/* Tweening as ATI's Direct3D drivers draw it (XP 6.13.3276 and Windows
   98 4.13.7189 traces): the tween factor t is a weight the chip keeps
   (tcl_weight) for the vertices after it that carry none. The tween
   draw's vertices carry their second position and normal after the
   first's and the colour (VTX_FMT D8040008h: XY1, Z1, N1), and
   UCP_VERT_BLEND_CTL 80479001h blends two matrices, the first taking the
   secondary input (VERTEX_BLEND_SRC_0) by t, the second the primary by
   1 - t: Direct3D's (1 - t) POSITION + t POSITION2, W1 1 where the
   vertex has none. A kept weight serves blending too: weight 0.25, then
   vertices with none, MODELPROJECT_1 moving x by 0.5, move the rectangle
   48 pixels. Tweened to a second position 1 to the right by 0.25, it
   moves 32; normals (1, 0, 0) and (0, 1, 0) tweened by 0.25, lit along x
   with normals not normalised, give N.L 0.75. */
static void
tcl_tween_tests(void)
{
    static const float    move[16] = { 1, 0, 0, 0.5f, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float    n0[]     = { 1, 0, 0 };
    static const float    n1[]     = { 0, 1, 0 };
    static const uint16_t idx[]    = { 0, 1, 2, 2, 1, 3 };
    const uint32_t        tween    = VF_Z | VF_N0 | VF_PKCOLOR | VF_XY1 | VF_Z1 | VF_N1;
    float                 rect[4 * 6];
    float                 second[4 * 6];

    tcl_d3d_open();
    tcl_matrix(36, move);
    tcl_weight(0.25f);
    wr(TCL_UCP_BLEND, 0x80439001);
    tcl_draw_format(VF_Z | VF_PKCOLOR, tcl_rect(rect, n0, 0), rect, 4, idx, 6);
    CHECK(tcl_covers(48, 176));

    tcl_matrix(4, tcl_identity);
    tcl_matrix(20, tcl_identity);
    tcl_matrix(36, tcl_identity);
    tcl_rect(rect, n0, 3);
    tcl_rect(second, n1, 3);
    for (unsigned v = 0; v < 4; v++)
        second[v * 6] += 1.0f;
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    wr(TCL_UCP_BLEND, 0x80479001);
    tcl_draw_arrays(TCL_TRIS, tween, 6, rect, second, 6, 4, idx, 6);
    CHECK(tcl_covers(32, 160));

    wr(TCL_LIGHT_MODEL, 0x205);
    wr(TCL_PER_LIGHT_0, 0x27);
    tcl_vector(72, 1.0f, 1.0f, 1.0f, 0.0f);
    tcl_vector(88, 1.0f, 0.0f, 0.0f, 0.0f);
    wr(TCL_OUT_FMT, 0x80000089);
    wr(TCL_OUT_SEL, 0x00000003);
    tcl_draw_arrays(TCL_TRIS, tween, 6, rect, second, 6, 4, idx, 6);
    CHECK(near565(px(128, 128), 191, 191, 191));
    ati_radeon7200_agp_device.close(dev);
}

/* Texture generation as ATI's XP Direct3D driver sets it for a cube map
   (trace): TEXTURE_PROC_CTL's TEXGEN_TEXMAT_0_ENABLE with TEXGEN_0_INPUT
   6, the eye-space normal, or 7, the view reflected about it, and
   TEXMAT_0_ENABLE with TEXMAT_0 in slot 12 (MATRIX_SELECT_1 FEDCBA98h);
   output set 0 from computed set 0 (OUTPUT_VTX_SEL 00080001h). Here
   unit 0 samples a 16x16 texture, nearest, with every vertex's normal
   alike, so each pixel shows the texel of the set computed: (S, T) the
   normal's x and y; then through a TEXMAT that moves them by its fourth
   column, the input's w 1; the reflection of the view along
   VS_EYE_VECTOR (0, 0, 1) about the normal (0, 0.6, 0.8), (0, -0.96,
   -0.28); with LOCAL_VIEWER the unit vector from the eye to each vertex,
   interpolated; and input set 0 as a TEXCOORD input, S and T swapped by
   the TEXMAT. The normal comes through IT_MODELVIEW_0 (slot 4). */
static void
tcl_texgen_tests(void)
{
    static const float texmat[16]  = { 1, 0, 0, 0.25f, 0, 1, 0, -0.5f, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float reflect[16] = { 0, 0, 1, 0.5f, 0, -0.5f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    static const float offset[16]  = { 1, 0, 0, 0.53125f, 0, 1, 0, 0.53125f, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float swap[16]    = { 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float st[]        = { 0.28125f, 0.78125f, 0.28125f, 0.78125f, 0.28125f, 0.78125f };
    static const float pos[]       = { -1, -1, 0.5f, 3, -1, 0.5f, -1, 3, 0.5f };
    float              tri[]       = { -1, -1, 0.5f, 0.28125f, 0.78125f, 0, 3, -1, 0.5f, 0.28125f, 0.78125f, 0,
                                       -1, 3, 0.5f, 0.28125f, 0.78125f, 0 };

    tcl_d3d_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12)); /* RGB565, 16x16 */
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);        /* micro tiled */
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(TCL_OUT_FMT, 0x80000089);
    wr(TCL_OUT_SEL, 0x00080001);
    wr(TCL_TEX_PROC, 0x00060001);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(4, 12, 16) && px(10, 245) == texel565(4, 12, 16));
    tcl_matrix(16, swap);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(12, 4, 16));
    tcl_matrix(16, tcl_identity);

    tcl_matrix(48, texmat);
    wr(TCL_TEX_PROC, 0x00060011);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(8, 4, 16));

    for (unsigned v = 0; v < 3; v++) {
        tri[v * 6 + 3] = 0.0f;
        tri[v * 6 + 4] = 0.6f;
        tri[v * 6 + 5] = 0.8f;
    }
    tcl_matrix(48, reflect);
    wr(TCL_TEX_PROC, 0x00070011);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(3, 7, 16));

    tcl_matrix(48, offset);
    wr(TCL_TEX_PROC, 0x00080011);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(8, 8, 16));
    wr(TCL_LIGHT_MODEL, 0x4);
    tcl_draw_format(VF_Z | VF_N0 | VF_PKCOLOR, 6, tri, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(5, 5, 16) && px(64, 192) == texel565(1, 1, 16));

    tcl_matrix(48, swap);
    wr(TCL_TEX_PROC, 0x00000011);
    tcl_draw_arrays(TCL_TRIS, VF_Z | VF_PKCOLOR | VF_ST0, 3, pos, st, 2, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(12, 4, 16));
    wr(TCL_TEX_PROC, 0);
    tcl_draw_arrays(TCL_TRIS, VF_Z | VF_PKCOLOR | VF_ST0, 3, pos, st, 2, 3, tcl_tri, 3);
    CHECK(px(128, 128) == texel565(4, 12, 16));
    ati_radeon7200_agp_device.close(dev);
}

/* Texgen's OBJ and EYE inputs as Mesa sets OBJECT_LINEAR and EYE_LINEAR
   (radeon_texstate.c radeon_validate_texgen): the planes in TEXMAT_0's
   rows, times the position as fetched or through MODELVIEW_0. Planes
   S = x + 0.28125 and T = y + 0.78125 take texel (4, 12) at the
   viewport's centre; MODELVIEW_0 moving x by 0.25 takes EYE's S to texel
   8 and leaves OBJ's. */
static void
tcl_texgen_obj_eye_tests(void)
{
    static const float planes[16] = { 1, 0, 0, 0.28125f, 0, 1, 0, 0.78125f, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float moved[16]  = { 1, 0, 0, 0.25f, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float pos[]      = { -1, -1, 0.5f, 3, -1, 0.5f, -1, 3, 0.5f };

    tcl_d3d_open();
    micro_level(R3D_TEX, 16);
    wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
    wr(R3D_PP_TXFILTER(0), 0);
    wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12));
    wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
    wr(R3D_PP_TXCBLEND(0), 0x0081000a);
    wr(R3D_PP_TXABLEND(0), 0x00811005);
    wr(TCL_OUT_FMT, 0x80000089);
    wr(TCL_OUT_SEL, 0x00080001);
    tcl_matrix(48, planes);
    for (int eye = 0; eye < 2; eye++) {
        wr(TCL_TEX_PROC, eye ? 0x00050011 : 0x00040011);
        tcl_matrix(0, tcl_identity);
        tcl_draw_format(VF_Z | VF_PKCOLOR, 3, pos, 3, tcl_tri, 3);
        CHECK(px(128, 128) == texel565(4, 12, 16));
        tcl_matrix(0, moved);
        tcl_draw_format(VF_Z | VF_PKCOLOR, 3, pos, 3, tcl_tri, 3);
        CHECK(px(128, 128) == texel565(eye ? 8 : 4, 12, 16));
    }
    ati_radeon7200_agp_device.close(dev);
}

/* Quake III's 2D draw: its projection maps pixels to clip space at z
   -w, on the near plane, which is inside. */
static void
tcl_draw_tests(void)
{
    static const float    ortho[16] = { 1.0f / 128, 0, 0, -1, 0, -1.0f / 128, 0, 1, 0, 0, -2, -1, 0, 0, 0, 1 };
    static const float    quad[]    = { 10, 10, 0, 50, 10, 0, 10, 50, 0, 50, 50, 0 };
    static const uint16_t idx[]     = { 0, 1, 2, 2, 1, 3 };

    tcl_open(ortho);
    tcl_draw(3, quad, 4, idx, 6);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end);
    CHECK(px(15, 15) == 0xf800 && px(45, 45) == 0xf800 && px(11, 49) == 0xf800);
    CHECK(px(55, 30) == 0 && px(30, 55) == 0 && px(5, 5) == 0);
    ati_radeon7200_agp_device.close(dev);
}

/* In clip space: a triangle behind the eye draws nothing; one across the
   near plane z = -w loses the corner past it, cut at a third of its two
   edges from the inside; a user plane cuts too. */
static void
tcl_clip_tests(void)
{
    static const float    ortho[16] = { 1.0f / 128, 0, 0, -1, 0, -1.0f / 128, 0, 1, 0, 0, -2, -1, 0, 0, 0, 1 };
    static const float    behind[]  = { 0.5f, 0.5f, 0, -1, -0.5f, 0.5f, 0, -1, 0, -0.5f, 0, -1 };
    static const float    across[]  = { -0.5f, -0.5f, -3, 1, 0.5f, -0.5f, 0, 1, -0.5f, 0.5f, 0, 1 };
    static const float    beyond[]  = { -0.5f, -0.5f, 3, 1, 0.5f, -0.5f, 0, 1, -0.5f, 0.5f, 0, 1 };
    static const float    quad[]    = { 100, 100, 0, 156, 100, 0, 100, 156, 0, 156, 156, 0 };
    static const uint16_t tri[]     = { 0, 1, 2 };
    static const uint16_t idx[]     = { 0, 1, 2, 2, 1, 3 };

    tcl_open(tcl_identity);
    tcl_draw(4, behind, 3, tri, 3);
    CHECK(px(128, 150) == 0 && px(128, 180) == 0);
    tcl_draw(4, across, 3, tri, 3);
    CHECK(px(115, 140) == 0xf800 && px(166, 179) == 0xf800);
    CHECK(px(77, 179) == 0 && px(70, 185) == 0);
    /* and z = w, GL's far side of the clip volume (GL 1.2.1 2.11) */
    fill565(0);
    tcl_draw(4, beyond, 3, tri, 3);
    CHECK(px(115, 140) == 0xf800 && px(166, 179) == 0xf800);
    CHECK(px(77, 179) == 0 && px(70, 185) == 0);
    ati_radeon7200_agp_device.close(dev);

    /* plane 0 at octword 116, -x >= 0: the quad's left half */
    tcl_open(ortho);
    wr(TCL_VECTOR_INDX, 116 | (1u << 16));
    wr(TCL_VECTOR_DATA, fl(-1.0f));
    wr(TCL_VECTOR_DATA, fl(0.0f));
    wr(TCL_VECTOR_DATA, fl(0.0f));
    wr(TCL_VECTOR_DATA, fl(0.0f));
    wr(TCL_UCP_BLEND, 0x10000005);
    tcl_draw(3, quad, 4, idx, 6);
    CHECK(px(110, 128) == 0xf800 && px(126, 110) == 0xf800);
    CHECK(px(131, 128) == 0 && px(146, 150) == 0);
    ati_radeon7200_agp_device.close(dev);
}

/* A user plane under UCP_IN_MODEL_SPACE tests the position as fetched,
   not as MODELPROJECT_0 takes it to clip space (the bit's name, Mesa
   radeon_reg.h; no driver sets it). MODELPROJECT_0 takes object x -1 to
   1 to clip x 0 to 1, pixels 128 to 256. Plane 0 (-1, 0, 0, 0) keeps
   object x <= 0: a quad from x -1 to 1 is cut at pixel 192, which in
   clip space leaves nothing; one from -0.8 to -0.4, clip x 0.1 to 0.3,
   draws whole, and a line along row 128 is cut there too. Plane
   (1, 0, 0, 0) drops that quad, which clip space keeps whole. */
static void
tcl_ucp_model_tests(void)
{
    static const float    half[16] = { 0.5f, 0, 0, 0.5f, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float    wide[]   = { -1, -1, 0.5f, 1, -1, 0.5f, -1, 1, 0.5f, 1, 1, 0.5f };
    static const float    left[]   = { -0.8f, -1, 0.5f, -0.4f, -1, 0.5f, -0.8f, 1, 0.5f, -0.4f, 1, 0.5f };
    static const float    line[]   = { -1, -1.0f / 256, 0.5f, 1, -1.0f / 256, 0.5f };
    static const uint16_t idx[]    = { 0, 1, 2, 2, 1, 3 };

    tcl_open(half);
    tcl_vector(116, -1.0f, 0.0f, 0.0f, 0.0f);
    wr(TCL_UCP_BLEND, 0x10000006); /* IN_MODEL_SPACE, plane 0 */
    tcl_draw(3, wide, 4, idx, 6);
    CHECK(tcl_covers(128, 192));
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    tcl_draw_arrays(TCL_LINES, VF_Z | VF_PKCOLOR, 3, line, NULL, 0, 2, idx, 2);
    CHECK(tcl_covers(128, 192));
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    wr(TCL_UCP_BLEND, 0x10000005); /* IN_CLIP_SPACE */
    tcl_draw(3, wide, 4, idx, 6);
    tcl_draw_arrays(TCL_LINES, VF_Z | VF_PKCOLOR, 3, line, NULL, 0, 2, idx, 2);
    CHECK(px(132, 128) == 0 && px(188, 128) == 0 && px(250, 128) == 0);

    wr(TCL_UCP_BLEND, 0x10000006);
    tcl_draw(3, left, 4, idx, 6);
    CHECK(tcl_covers(141, 166));
    memset(&dev->svga.vram[R3D_COLOR], 0, 256 * 256 * 2);
    tcl_vector(116, 1.0f, 0.0f, 0.0f, 0.0f);
    tcl_draw(3, left, 4, idx, 6);
    CHECK(px(144, 128) == 0 && px(160, 128) == 0);
    wr(TCL_UCP_BLEND, 0x10000005);
    tcl_draw(3, left, 4, idx, 6);
    CHECK(tcl_covers(141, 166));
    ati_radeon7200_agp_device.close(dev);
}

/* The guard band, as the R5xx's VAP_GB_* describe it: with the
   horizontal clip at 2 w and the discard at w, a triangle wholly past w
   is dropped, one across 2 w cut there. The viewport takes x -1 to 1 to
   pixels 0 to 128, so both would show. */
static void
tcl_guard_tests(void)
{
    static const float    past[]  = { 1.2f, -0.5f, 0, 1, 1.9f, -0.5f, 0, 1, 1.2f, 0.5f, 0, 1 };
    static const float    wide[]  = { 0, -0.5f, 0, 1, 3, -0.5f, 0, 1, 0, 0.5f, 0, 1 };
    static const float    guard[] = { 1.0f, 1.0f, 2.0f, 1.0f };
    static const uint16_t tri[]   = { 0, 1, 2 };

    tcl_open(tcl_identity);
    wr(R3D_SE_VPORT_XSCALE, fl(64.0f));
    wr(R3D_SE_VPORT_XOFFSET, fl(64.0f));
    wr(TCL_SCALAR_INDX, 48 | (1u << 16));
    for (unsigned i = 0; i < 4; i++)
        wr(TCL_SCALAR_DATA, fl(guard[i]));
    tcl_draw(4, past, 3, tri, 3);
    CHECK(px(160, 180) == 0 && px(150, 100) == 0);
    tcl_draw(4, wide, 3, tri, 3);
    CHECK(px(100, 180) == 0xf800 && px(160, 180) == 0xf800 && px(190, 180) == 0xf800);
    CHECK(px(194, 180) == 0 && px(200, 180) == 0);
    ati_radeon7200_agp_device.close(dev);
}

/* The TCL culls a triangle by its winding in clip space, y up, under
   UCP_VERT_BLEND_CTL's CULL_FRONT [29] and CULL_BACK [30], CULL_FRONT_IS_CCW
   [28] naming the front (Mesa radeon_reg.h; radeon_state.c,
   radeonCullFace and radeonFrontFace). Setup draws both faces (SE_OGL),
   then culls back faces as Mesa sets it beside the TCL's, which must
   agree. A winds counter-clockwise on the left, B clockwise on the right. */
static void
tcl_cull_tests(void)
{
    static const float    faces[] = { -1, -1, 0.5f, 0, -1, 0.5f, -1, 1, 0.5f,
                                      1, 1, 0.5f, 1, -1, 0.5f, 0, 1, 0.5f };
    static const uint16_t idx[]   = { 0, 1, 2, 3, 4, 5 };
    static const uint32_t se_back = SE_OGL & ~(3u << SE_BFACE_SHIFT);
    static const struct {
        uint32_t ucp, se;
        int      a, b;
    } cases[] = {
        { 0x10000000, SE_OGL,  1, 1 }, /* no culling */
        { 0x50000000, SE_OGL,  1, 0 }, /* CULL_BACK, CCW fronts: B */
        { 0x30000000, SE_OGL,  0, 1 }, /* CULL_FRONT, CCW fronts: A */
        { 0x40000000, SE_OGL,  0, 1 }, /* CULL_BACK, CW fronts: A */
        { 0x70000000, SE_OGL,  0, 0 }, /* both */
        { 0x50000000, se_back, 1, 0 }, /* Mesa's back-face culling: B */
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        tcl_open(tcl_identity);
        wr(R3D_SE_CNTL, cases[c].se);
        wr(TCL_UCP_BLEND, cases[c].ucp);
        tcl_draw(3, faces, 6, idx, 6);
        CHECK(px(32, 192) == (cases[c].a ? 0xf800 : 0) && px(224, 64) == (cases[c].b ? 0xf800 : 0));
        ati_radeon7200_agp_device.close(dev);
    }
}

/* The setup engine's 1/W reaches a unit as its own W: a quad at W 4 has
   each texel where W 1 puts it under TXFORMAT's PERSPECTIVE_ENABLE, which
   both Catalyst drivers set on every unit (traces); without it the unit
   reads S and T times 1/W as they come (modelled). SE_COORD_FMT's
   ST0_PRE_MULT_1_OVER_W0 [17] says S and T come already multiplied by
   1/W (Mesa radeon_reg.h), so the setup engine leaves them and the
   divide gives S / (1/W): at 1/W 0.5, with S and T a sixty-fourth past
   the corner's, pixel x reads texel 2x + 1, wrapped. No driver sets it
   (the traced SE_COORD_FMT values). */
static void
threed_perspective_tests(void)
{
    static const struct {
        int   divide, pre_mult;
        float rhw, off;
    } cases[3] = {
        { 1, 0, 0.25f, 0.0f         },
        { 0, 0, 0.25f, 0.0f         },
        { 1, 1, 0.5f,  1.0f / 64.0f }
    };

    for (unsigned c = 0; c < 3; c++) {
        int ok = 1;

        threed_open();
        micro_level(R3D_TEX, 16);
        wr(R3D_PP_CNTL, PP_TEX_ENABLE(0) | PP_BLEND_ENABLE(0));
        wr(R3D_PP_TXFILTER(0), 0);
        wr(R3D_PP_TXFORMAT(0), 4 | (4u << 8) | (4u << 12) | (cases[c].divide ? TXFORMAT_PERSPECTIVE : 0));
        wr(R3D_PP_TXOFFSET(0), FB + R3D_TEX + 0x08);
        wr(R3D_PP_TXCBLEND(0), 0x0081000a);
        wr(R3D_PP_TXABLEND(0), 0x00811005);
        wr(R3D_SE_CNTL, SE_D3D | SE_PIX_CENTER_OGL);
        if (cases[c].pre_mult)
            wr(R3D_SE_COORD_FMT, SE_XY_PRE_MULT | SE_Z_PRE_MULT | SE_ST_PRE_MULT(0));
        d3d_textured_quad(16.0f, 1, &cases[c].off, cases[c].rhw);
        if (cases[c].pre_mult) {
            for (unsigned y = 0; y < 16; y++)
                for (unsigned x = 0; x < 16; x++)
                    ok &= px((int) x, (int) y) == texel565((2 * x + 1) & 15, (2 * y + 1) & 15, 16);
        } else if (cases[c].divide)
            ok = level_drawn(16);
        else
            ok = px(8, 8) == texel565(2, 2, 16); /* 8.5 / 16 / 4 of 16 texels */
        CHECK(ok);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* A texture's levels follow each other from TXOFFSET, a level in micro
   tiles in macro tiles where a row fills a macro tile, in micro tiles
   below that, as Catalyst uploads them in Quake III (trace: DST_TILE 3,
   then 2). */
static void
threed_level_tests(void)
{
    radeon_level_t l;

    /* 256x256 DXT1 at E01DB00Ch: rows of 4x4 blocks, uploaded at +0,
       +8000h, +A000h, ... +AAE0h */
    l = radeon_3d_level(12, 8, 8, 0x0c, 0);
    CHECK(l.offset == 0 && l.pitch == 512 && l.tiling == RADEON_TILE_MACRO_MICRO);
    l = radeon_3d_level(12, 8, 8, 0x0c, 1);
    CHECK(l.offset == 0x8000 && l.pitch == 256 && l.tiling == RADEON_TILE_MACRO_MICRO);
    l = radeon_3d_level(12, 8, 8, 0x0c, 2);
    CHECK(l.offset == 0xa000 && l.pitch == 128 && l.tiling == RADEON_TILE_MICRO);
    l = radeon_3d_level(12, 8, 8, 0x0c, 8);
    CHECK(l.offset == 0xaae0 && l.pitch == 16 && l.tiling == RADEON_TILE_MICRO);
    /* 32x32 ARGB4444 at E0206008h: +0, +800h, +A00h, +A80h, +AC0h, +AE0h */
    l = radeon_3d_level(5, 5, 5, 0x08, 1);
    CHECK(l.offset == 0x800 && l.pitch == 32 && l.tiling == RADEON_TILE_MICRO);
    l = radeon_3d_level(5, 5, 5, 0x08, 5);
    CHECK(l.offset == 0xae0 && l.pitch == 16 && l.tiling == RADEON_TILE_MICRO);
    /* linear: rows of 32 bytes, as Mesa lays them */
    l = radeon_3d_level(6, 3, 3, 0, 1);
    CHECK(l.offset == 256 && l.pitch == 32 && l.tiling == RADEON_TILE_LINEAR);
}

/* The clocks and memory bus the Radeon 7000 PCI's BIOS sets up (T1
   trace): SCLK and MCLK at 148.5 MHz from the 27 MHz reference, both
   PLLs woken, a 64-bit DDR bus, 16 bytes a memory clock. */
static void
bios_clocks(void)
{
    pll_wr(RADEON_PLL_M_SPLL_REF_FB_DIV, 0x0142420c);
    pll_wr(RADEON_PLL_MPLL_CNTL, 0x0400fc30);
    pll_wr(RADEON_PLL_SPLL_CNTL, 0x0400bc30);
    pll_wr(RADEON_PLL_SCLK_CNTL, 2);
    pll_wr(RADEON_PLL_MCLK_CNTL, 0x0a350012);
    wr(RADEON_MEM_CNTL, 0x2d00);
    wr(RADEON_MEM_SDRAM_MODE_REG, 0x50320032);
}

#define PLL_PIXCLKS_CNTL 0x2d

/* Dynamic clock gating as the 7000's DYN_CLK_1 table turns it on (ROM;
   Linux radeon_combios.c runs it): SCLK_CNTL 00000002h, every FORCE bit
   clear, CLK_PIN_CNTL's SCLK_DYN_START_CNTL [15] set, PIXCLKS_CNTL
   F8C0h. SCLK_CNTL's per-block MAX_DYN_STOP_LAT [14:3] and FORCE bits
   [31:15], MCLK_CNTL's FORCE bits (FORCE_MCLKB [17] and FORCE_YCLKB [19]
   the R100's, DDX radeon_reg.h), SCLK_DYN_START_CNTL and PIXCLKS_CNTL's
   fields keep what is written; PIXCLKS_CNTL resets to 0 and is declared
   (M6 RRG pp. 2-33, 2-36, 2-54, 2-63). A gated block's clock starts as
   work reaches it: the engine and memory clocks keep their rates. */
static void
dynclk_tests(void)
{
    CS           = 0xc000;
    cpu_state.pc = 0x0042;
    for (int r100 = 0; r100 < 2; r100++) {
        const device_t *card  = r100 ? &ati_radeon7200_agp_device : &ati_radeon7000_pci_device;
        const uint32_t  force = r100 ? 0x003f0000 : 0x00350000;
        double          sclk;
        double          mclk;

        open_decoded_card(card, "1");
        nlines = 0;
        CHECK(pll_rd(PLL_PIXCLKS_CNTL) == 0);
        CHECK(logged("RADEON PLL R [c000:00000042] index=2d size=4 value=00000000\n"));
        bios_clocks();
        sclk = radeon_engine_clock_hz(dev);
        mclk = radeon_memory_clock_hz(dev);
        CHECK(sclk > 0.0 && mclk > 0.0);
        pll_wr(RADEON_PLL_SCLK_CNTL, 0xffff8002);
        CHECK(pll_rd(RADEON_PLL_SCLK_CNTL) == 0xffff8002 && radeon_engine_clock_hz(dev) == sclk);
        pll_wr(RADEON_PLL_SCLK_CNTL, 0x00007ffa);
        CHECK(pll_rd(RADEON_PLL_SCLK_CNTL) == 0x00007ffa && radeon_engine_clock_hz(dev) == sclk);
        pll_wr(RADEON_PLL_MCLK_CNTL, 0x0a000012 | force);
        CHECK(pll_rd(RADEON_PLL_MCLK_CNTL) == (0x0a000012 | force) && radeon_memory_clock_hz(dev) == mclk);
        pll_wr(RADEON_PLL_MCLK_CNTL, 0x0a000012);
        CHECK(pll_rd(RADEON_PLL_MCLK_CNTL) == 0x0a000012 && radeon_memory_clock_hz(dev) == mclk);
        pll_wr(RADEON_PLL_CLK_PIN_CNTL, 0x00000005);
        CHECK(pll_rd(RADEON_PLL_CLK_PIN_CNTL) == 0x00000005);
        pll_wr(RADEON_PLL_CLK_PIN_CNTL, 0x00008005);
        CHECK(pll_rd(RADEON_PLL_CLK_PIN_CNTL) == 0x00008005);
        pll_wr(PLL_PIXCLKS_CNTL, 0x0000f9d3);
        CHECK(pll_rd(PLL_PIXCLKS_CNTL) == 0x0000f9d3);
        pll_wr(PLL_PIXCLKS_CNTL, 0x0000f8c0);
        CHECK(pll_rd(PLL_PIXCLKS_CNTL) == 0x0000f8c0);
        card->close(dev);
    }
}

/* MC_IDLE reads 0 while frame buffer requests are pending or in
   process (M6 RRG p. 2-76): the engine's work, for the time the
   bandwidth model gives it. 307,200 bytes written at 16 bytes a
   148.5 MHz clock take 129.3 us, 1,293 cycles of the harness's 10 MHz
   processor. */
static void
mc_idle_tests(void)
{
    const gfx3d_coverage_t fill = { 0, 307200 };
    uint64_t               t0;

    open_decoded(NULL);
    bios_clocks();
    t0 = tsc;
    radeon_engine_draw(dev, RADEON_ENGINE_2D, fill);
    CHECK(rd(RADEON_MC_STATUS) == 3);
    tsc = t0 + 1292;
    CHECK(rd(RADEON_MC_STATUS) == 3);
    tsc = t0 + 1293;
    CHECK(rd(RADEON_MC_STATUS) == 7);
    ati_radeon7000_pci_device.close(dev);
}

/* A WAIT_UNTIL the CPU writes stalls at the bottom of the command FIFO
   until its conditions are met, and the CPU's later writes to queued
   registers wait behind it, in order; RBBM_STATUS reads GUI_ACTIVE and
   ENG_EV_BUSY meanwhile (M6 RRG pp. 2-79, 2-83). A write outside the
   queued range, 1400h-1EFFh and 2000h up, goes at once (R5xx guide
   10.1.14); one through MM_DATA queues as well. The DDX's WAIT_UNTIL by MMIO after a fill waits out the 2D
   engine's time (xf86-video-ati RADEONDoneSolid). A write to a full
   FIFO lets the bottom one go first (modeled). */
static void
cpu_wait_tests(void)
{
    const gfx3d_coverage_t fill = { 0, 307200 };
    uint64_t               t0;

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    put32(WB + 8, 0);

    /* A flip pending: WAIT_CRTC_PFLIP holds until vertical sync takes it. */
    wr(RADEON_CRTC_OFFSET, 0x0013b000);
    wr(RADEON_WAIT_UNTIL, 1);
    wr(RADEON_SCRATCH_REG0 + 8, 0xcafe0001);
    wr(RADEON_SCRATCH_REG0 + 8, 0xcafe0002);
    wr(RADEON_BIOS_0_SCRATCH, 0x55);
    wr(RADEON_MM_INDEX, RADEON_SCRATCH_REG0 + 12);
    wr(RADEON_MM_DATA, 0x77);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0 && get32(WB + 8) == 0 && rd(RADEON_BIOS_0_SCRATCH) == 0x55);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 0);
    CHECK((rd(RADEON_RBBM_STATUS) & 0x80018000) == 0x80008000);
    retrace();
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0002 && get32(WB + 8) == 0xcafe0002);
    CHECK(rd(RADEON_SCRATCH_REG0 + 12) == 0x77);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140);

    /* The VLINE conditions look at each line, a wait's edges from when it
       reaches the bottom: a fall written with the signal off waits for it
       to go on and off. */
    dev->svga.vtotal = 525;
    dev->svga.vc     = 0;
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (40 << 16) | 20);
    wr(RADEON_WAIT_UNTIL, 2); /* WAIT_RE_CRTC_VLINE */
    wr(RADEON_SCRATCH_REG0 + 8, 0xcafe0003);
    raster_to(19);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0002);
    raster_to(20);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0003);
    raster_to(41);
    wr(RADEON_WAIT_UNTIL, 4); /* WAIT_FE_CRTC_VLINE */
    wr(RADEON_SCRATCH_REG0 + 8, 0xcafe0004);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0003);
    raster_to(525);
    dev->svga.vc = 0;
    raster_to(40);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0003);
    raster_to(41);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0004);

    /* The engines' conditions: while the 2D engine works, a 3D wait is
       met and the DDX's 2D_IDLECLEAN | DMA_GUI_IDLE holds until the
       engine's time is done. */
    bios_clocks();
    t0 = tsc;
    radeon_engine_draw(dev, RADEON_ENGINE_2D, fill);
    wr(RADEON_WAIT_UNTIL, 0x00020000);
    wr(RADEON_SCRATCH_REG0 + 8, 0xcafe0005);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0005);
    wr(RADEON_WAIT_UNTIL, 0x00010200);
    wr(RADEON_SCRATCH_REG0 + 8, 0xcafe0006);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0005 && dev->eng.timer.ts_integer == t0 + 1293);
    tsc = t0 + 1293;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0006 && rd(RADEON_RBBM_STATUS) == 0x140);

    /* The wait and 63 writes fill the FIFO; the next write lets the wait
       go, and the writes behind it follow. */
    wr(RADEON_CRTC_OFFSET, 0x00034000);
    wr(RADEON_WAIT_UNTIL, 1);
    for (uint32_t i = 0; i < 63; i++)
        wr(RADEON_SCRATCH_REG0 + 8, i);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0xcafe0006);
    wr(RADEON_SCRATCH_REG0 + 8, 63);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 63 && rd(RADEON_RBBM_STATUS) == 0x140);
    ati_radeon7000_pci_device.close(dev);
}

/* RBBM_STATUS's CMDFIFO_AVAIL [6:0] reads the command FIFO's free
   entries: 40h less the writes held, at both offsets (M6 RRG p. 2-79).
   The DDX and Linux poll it before a group of writes
   (RADEONWaitForFifoFunction, r100_rbbm_fifo_wait_for_entry). */
static void
cmdfifo_avail_tests(void)
{
    open_decoded(NULL);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140);
    wr(RADEON_CRTC_OFFSET, 0x0013b000);
    wr(RADEON_WAIT_UNTIL, 1);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x8000813f && rd(RADEON_RBBM_STATUS_MIRROR) == 0x8000813f);
    for (uint32_t i = 0; i < 8; i++)
        wr(RADEON_SCRATCH_REG0 + 8, i);
    CHECK((rd(RADEON_RBBM_STATUS) & 0x7f) == 0x37);
    for (uint32_t i = 8; i < 63; i++)
        wr(RADEON_SCRATCH_REG0 + 8, i);
    CHECK((rd(RADEON_RBBM_STATUS) & 0x7f) == 0);
    retrace();
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140 && rd(RADEON_SCRATCH_REG0 + 8) == 62);
    ati_radeon7000_pci_device.close(dev);
}

/* ISYNC_CNTL isync, the engines busy with the blocks' work, then a host
   write of val to reg: 1 when the command FIFO holds the write until the
   work is done, the engines' timer armed for it; 0 when it goes at once;
   -1 otherwise. */
static int
isync_held(uint32_t isync, uint32_t blocks, uint32_t reg, uint32_t val)
{
    const gfx3d_coverage_t work = { 0, 307200 };
    const uint64_t         t0   = tsc;
    int                    held;
    int                    armed;

    wr(RADEON_ISYNC_CNTL, isync);
    radeon_engine_draw(dev, blocks, work);
    wr(reg, val);
    held  = (rd(RADEON_RBBM_STATUS) & 0x7f) == 0x3f;
    armed = dev->eng.timer.ts_integer == t0 + 1293;
    tsc   = t0 + 1293;
    dev->eng.timer.callback(dev->eng.timer.priv);
    if (rd(RADEON_RBBM_STATUS) != 0x140)
        return -1;
    return held ? (armed ? 1 : -1) : 0;
}

/* ISYNC_CNTL's bits 0 to 3 hold a host write in the command FIFO while
   the other engine works: one to any 2D engine register, or a 2D
   trigger, while the 3D engine is busy; one to any 3D engine register,
   or a 3D trigger, while the 2D engine is (M6 RRG pp. 2-80, 2-81).
   Catalyst writes 3. A WAIT_UNTIL behind a held write counts its VLINE
   edges from when it reaches the bottom. */
static void
isync_engine_tests(void)
{
    const gfx3d_coverage_t work = { 0, 307200 };

    open_decoded(NULL);
    bios_clocks();
    CHECK(isync_held(0, RADEON_ENGINE_3D, 0x16e0, LINEAR) == 0); /* DEFAULT_PITCH_OFFSET */
    CHECK(isync_held(1, RADEON_ENGINE_3D, 0x16e0, DESKTOP) == 1);
    CHECK(rd(0x16e0) == DESKTOP);
    CHECK(isync_held(1, RADEON_ENGINE_2D, 0x16e0, LINEAR) == 0);
    CHECK(isync_held(1, RADEON_ENGINE_3D, 0x342c, 0) == 1); /* RB2D_DSTCACHE_CTLSTAT */
    CHECK(isync_held(1, RADEON_ENGINE_3D, R3D_PP_MISC, 0) == 0);
    CHECK(isync_held(1, RADEON_ENGINE_3D, RADEON_SCRATCH_REG0, 0) == 0);
    CHECK(isync_held(1, RADEON_ENGINE_3D, RADEON_WAIT_UNTIL, 0) == 0);
    CHECK(isync_held(2, RADEON_ENGINE_2D, R3D_PP_MISC, 0) == 1);
    CHECK(isync_held(2, RADEON_ENGINE_2D, R3D_RB3D_ZCACHE_MODE, 0) == 1);
    CHECK(isync_held(2, RADEON_ENGINE_3D, R3D_PP_MISC, 0) == 0);
    CHECK(isync_held(2, RADEON_ENGINE_2D, 0x16e0, DESKTOP) == 0);
    CHECK(isync_held(4, RADEON_ENGINE_3D, 0x16e0, DESKTOP) == 0);
    CHECK(isync_held(4, RADEON_ENGINE_3D, 0x146c, GMC_FILL) == 1); /* DP_GUI_MASTER_CNTL */
    CHECK(isync_held(8, RADEON_ENGINE_2D, R3D_PP_MISC, 0) == 0);
    CHECK(isync_held(8, RADEON_ENGINE_2D, R3D_RB3D_CNTL, 0) == 1);

    /* The signal falls while a held 2D write is at the bottom: no fall
       for the wait behind it. */
    dev->svga.vtotal = 525;
    dev->svga.vc     = 0;
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (40 << 16) | 20);
    raster_to(30);
    wr(RADEON_ISYNC_CNTL, 1);
    radeon_engine_draw(dev, RADEON_ENGINE_3D, work);
    wr(0x16e0, LINEAR);
    wr(RADEON_WAIT_UNTIL, 4); /* WAIT_FE_CRTC_VLINE */
    wr(RADEON_SCRATCH_REG0 + 8, 0x5a);
    raster_to(41);
    tsc = dev->eng.timer.ts_integer;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(0x16e0) == LINEAR && rd(RADEON_SCRATCH_REG0 + 8) == 0);
    raster_to(525);
    dev->svga.vc = 0;
    raster_to(40);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0);
    raster_to(41);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x5a);
    ati_radeon7000_pci_device.close(dev);
}

/* ISYNC_CNTL's TRIG3D_IDLE2D (8) holds a host write to a 3D trigger
   while the 2D engine works, and only then: SE_VF_CNTL, PP_CNTL,
   RB3D_CNTL, RB3D_PLANEMASK, RB3D_BLENDCNTL, RB3D_ROPCNTL and
   RB3D_DSTCACHE_CTLSTAT (M6 RRG p. 2-80; offsets Mesa radeon_reg.h).
   In the ring the CP holds each packet until the engines are done, so a
   3D trigger behind a 2D fill lands after the fill's time with
   ISYNC_CNTL 0 too. */
static void
isync_trig3d_tests(void)
{
    static const uint32_t trig[]  = { R3D_SE_VF_CNTL, R3D_PP_CNTL, R3D_RB3D_CNTL, R3D_RB3D_PLANEMASK,
                                      R3D_RB3D_BLENDCNTL, R3D_RB3D_ROPCNTL, R3D_RB3D_DSTCACHE_CTLSTAT };
    const uint32_t        paint[] = { 0x00000000 | (0x16e0 >> 2), DESKTOP, 0x00000000 | (0x16e8 >> 2), 0x01e00280,
                                      0xc0039a00, GMC_FILL, 0x06060606, 0, (700u << 16) | 500,
                                      0x00000000 | (R3D_PP_CNTL >> 2), PP_FOG };
    int                   ok      = 1;

    open_decoded(NULL);
    bios_clocks();
    for (unsigned i = 0; i < sizeof(trig) / sizeof(trig[0]); i++) {
        ok &= isync_held(8, RADEON_ENGINE_2D, trig[i], 0) == 1;
        ok &= isync_held(8, RADEON_ENGINE_3D, trig[i], 0) == 0;
    }
    CHECK(ok);
    ati_radeon7000_pci_device.close(dev);

    threed_open();
    bios_clocks();
    wr(RADEON_ISYNC_CNTL, 0);
    cp_put(sizeof(paint) / 4, paint);
    CHECK(rd(R3D_PP_CNTL) == 0 && rd(RADEON_RBBM_STATUS) == 0x80070140);
    tsc = dev->eng.timer.ts_integer;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(R3D_PP_CNTL) == PP_FOG && rd(RADEON_CP_RB_RPTR) == ring_end);
    ati_radeon7000_pci_device.close(dev);
}

/* ISYNC_CNTL's ISYNC_WAIT_IDLEGUI (4) holds a host WAIT_UNTIL, and
   ISYNC_CPSCRATCH_IDLEGUI (5) a host scratch register write, while the
   2D or the 3D engine works (M6 RRG p. 2-81); Linux writes 33h
   (r100_ring_start). The scratch copy is made as the write leaves. */
static void
isync_idlegui_tests(void)
{
    const gfx3d_coverage_t work = { 0, 307200 };

    open_decoded(NULL);
    harness_ram_alloc();
    cp_setup();
    bios_clocks();
    put32(WB + 20, 0);
    CHECK(isync_held(0x10, RADEON_ENGINE_2D, RADEON_WAIT_UNTIL, 0) == 1);
    CHECK(isync_held(0x10, RADEON_ENGINE_3D, RADEON_WAIT_UNTIL, 0) == 1);
    CHECK(isync_held(0x10, RADEON_ENGINE_2D, RADEON_SCRATCH_REG0, 1) == 0);
    CHECK(isync_held(0x20, RADEON_ENGINE_2D, RADEON_WAIT_UNTIL, 0) == 0);
    CHECK(isync_held(0x20, RADEON_ENGINE_3D, RADEON_SCRATCH_REG0, 2) == 1);
    CHECK(isync_held(0x20, RADEON_ENGINE_2D, RADEON_SCRATCH_REG0 + 20, 0xcafe0005) == 1);
    CHECK(rd(RADEON_SCRATCH_REG0 + 20) == 0xcafe0005 && get32(WB + 20) == 0xcafe0005);
    CHECK(isync_held(0x33, RADEON_ENGINE_3D, RADEON_SCRATCH_REG0 + 4, 3) == 1);
    CHECK(isync_held(0x33, RADEON_ENGINE_2D, RADEON_WAIT_UNTIL, 0) == 1);
    CHECK(isync_held(0x0f, RADEON_ENGINE_2D | RADEON_ENGINE_3D, RADEON_SCRATCH_REG0, 4) == 0);

    /* Held by ISYNC_CNTL, a WAIT_UNTIL is not yet made: no ENG_EV_BUSY,
       and its VLINE edges count from when it goes on. */
    dev->svga.vtotal = 525;
    dev->svga.vc     = 0;
    wr(RADEON_CRTC_GUI_TRIG_VLINE, (40 << 16) | 20);
    raster_to(30);
    wr(RADEON_ISYNC_CNTL, 0x10);
    radeon_engine_draw(dev, RADEON_ENGINE_2D, work);
    wr(RADEON_WAIT_UNTIL, 4); /* WAIT_FE_CRTC_VLINE */
    wr(RADEON_SCRATCH_REG0 + 8, 0x5b);
    CHECK((rd(RADEON_RBBM_STATUS) & 0x8000807f) == 0x8000003e);
    raster_to(41);
    tsc = dev->eng.timer.ts_integer;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK((rd(RADEON_RBBM_STATUS) & 0x8000807f) == 0x8000803e && rd(RADEON_SCRATCH_REG0 + 8) == 0);
    raster_to(525);
    dev->svga.vc = 0;
    raster_to(40);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0);
    raster_to(41);
    CHECK(rd(RADEON_SCRATCH_REG0 + 8) == 0x5b);
    ati_radeon7000_pci_device.close(dev);
}

/* The engines take time, and the CP waits for them before its next
   packet: the desktop fill (640x480 at 8 bpp, PATCOPY: 307,200 bytes
   written, 19,200 clocks at 16 bytes a clock) lasts 129.3 us, 1,292.9
   cycles of the harness's 10 MHz processor. The scratch write behind it
   lands only then, when the timer the CP armed fires. A 3D draw shows
   the 3D blocks busy. */
static void
engine_time_tests(void)
{
    const uint32_t paint[] = { 0x00000000 | (0x16e0 >> 2), DESKTOP, 0x00000000 | (0x16e8 >> 2), 0x01e00280,
                               0xc0039a00, GMC_FILL, 0x06060606, 0, (700u << 16) | 500,
                               0x00000579, 0xcafe0001 };
    const uint32_t fence[] = { 0x00000579, 0xcafe0002 };
    uint64_t       t0;

    threed_open();
    CHECK(radeon_engine_clock_hz(dev) == 0.0 && radeon_mc_bytes_per_clock(dev) == 8.0);
    bios_clocks();
    CHECK(fabs(radeon_engine_clock_hz(dev) - 148.5e6) < 1.0 && fabs(radeon_memory_clock_hz(dev) - 148.5e6) < 1.0);
    CHECK(radeon_mc_bytes_per_clock(dev) == 16.0);

    t0 = tsc;
    cp_put(sizeof(paint) / 4, paint);
    CHECK(desk(639, 479) == 6 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    /* The copy waits for the ring to empty: its RB_BLKSZ block is longer
       than the ring. */
    CHECK(rd(RADEON_CP_RB_RPTR) == 9 && get32(WB + 0x20) == 0);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x80070140 && rd(RADEON_CP_STAT) == 0xc0000800);
    CHECK(dev->eng.timer.ts_integer == t0 + 1293);
    tsc = t0 + 1292;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0 && rd(RADEON_RBBM_STATUS) == 0x80070140);
    tsc = t0 + 1293;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001 && get32(WB + 4) == 0xcafe0001);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end && get32(WB + 0x20) == ring_end);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x140 && rd(RADEON_CP_STAT) == 0);

    /* A triangle: the setup engine, the raster engine, the pixel pipe
       and the 3D render backend, until its fragments are done. */
    d3d_triangle(10.0f, 10.0f, 64.0f, 0.5f, 0xff00ff00);
    cp_put(sizeof(fence) / 4, fence);
    CHECK(rd(RADEON_RBBM_STATUS) == (0x80010140 | RADEON_ENGINE_3D) && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001);
    tsc = dev->eng.timer.ts_integer;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0002 && rd(RADEON_RBBM_STATUS) == 0x140);
    ati_radeon7000_pci_device.close(dev);

    /* The R100's memory controller: MEM_NUM_CHANNELS doubles the bus. */
    open_card(&ati_radeon7200_agp_device, NULL);
    ati_regs_store(&dev->regs, RADEON_MEM_CNTL, 1, 0xffffffff);
    ati_regs_store(&dev->regs, RADEON_MEM_SDRAM_MODE_REG, 0x40000000, 0xffffffff);
    CHECK(radeon_mc_bytes_per_clock(dev) == 32.0);

    /* The Radeon 7200's BIOS runs the engines from the MPLL (SCLK_SRC_SEL
       7) and memory at MPLL/2: 182.25 MHz each, its PLL table's 183/183
       (trace, ROM 113-70702-100). */
    pll_wr(RADEON_PLL_M_SPLL_REF_FB_DIV, 0x0151510c);
    pll_wr(RADEON_PLL_MPLL_CNTL, 0x0400fc30);
    pll_wr(RADEON_PLL_MCLK_CNTL, 0xaa3f1212);
    pll_wr(RADEON_PLL_SCLK_CNTL, 0x1fff0007);
    CHECK(fabs(radeon_memory_clock_hz(dev) - 182.25e6) < 1.0);
    CHECK(fabs(radeon_engine_clock_hz(dev) - 182.25e6) < 1.0);
    ati_radeon7200_agp_device.close(dev);
}

/* PACKET3 26h WAIT_FOR_IDLE (Linux radeon_drv.h; allowed by the UMS
   checker, radeon_state.c), which ATI's XP 2D, Direct3D and OpenGL
   drivers emit: the stream goes on once the engines are idle. The CP
   holds each packet until the engine work before it has taken its time,
   so a 26h is met as it runs: the scratch write behind it lands with the
   desktop fill's 1,293 cycles, the engines idle. So is a ring write of
   NQWAIT_UNTIL (E50h) WAIT_GUI_IDLE [0], which stalls at the top of the
   command FIFO until the 2D and 3D engines are idle and the FIFO is
   empty, a register only the CP's address space has (M6 RRG p. 2-84);
   no driver writes it. */
static void
wait_for_idle_packet_tests(void)
{
    static const uint32_t waits[2][2] = {
        { 0xc0002600,      0 }, /* 26h WAIT_FOR_IDLE */
        { 0x00000e50 >> 2, 1 }  /* NQWAIT_UNTIL WAIT_GUI_IDLE */
    };

    for (unsigned w = 0; w < 2; w++) {
        const uint32_t paint[] = { 0x00000000 | (0x16e0 >> 2), DESKTOP, 0x00000000 | (0x16e8 >> 2), 0x01e00280,
                                   0xc0039a00, GMC_FILL, 0x06060606, 0, (700u << 16) | 500,
                                   waits[w][0], waits[w][1], 0x00000579, 0xcafe0001 };
        uint64_t       t0;

        threed_open();
        bios_clocks();
        t0 = tsc;
        cp_put(sizeof(paint) / 4, paint);
        CHECK(desk(639, 479) == 6 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
        tsc = t0 + 1292;
        dev->eng.timer.callback(dev->eng.timer.priv);
        CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0);
        tsc = t0 + 1293;
        dev->eng.timer.callback(dev->eng.timer.priv);
        CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001 && rd(RADEON_CP_RB_RPTR) == ring_end);
        CHECK(rd(RADEON_RBBM_STATUS) == 0x140);
        ati_radeon7000_pci_device.close(dev);
    }
}

/* 26h WAIT_FOR_IDLE as ATI's XP drivers send it, one dword: the 2D
   driver's fence, 26h of 0 then SCRATCH_REG0 and 1 (6.13.3276 ati2dvag,
   sub_360DA), the Direct3D driver's 26h of 11111111h after a Z clear
   (ati3d1ag, FastZClear). The CP holds each packet until the engines are
   done with what it gave them, so the fence behind the desktop fill
   lands only when the fill's time is up. */
static void
wait_for_idle_tests(void)
{
    const uint32_t paint[] = { 0x00000000 | (0x16e0 >> 2), DESKTOP, 0x00000000 | (0x16e8 >> 2), 0x01e00280,
                               0xc0039a00, GMC_FILL, 0x06060606, 0, (700u << 16) | 500,
                               0xc0002600, 0, 0x00010578, 0xcafe0001, 0xcafe0002,
                               0xc0002600, 0x11111111 };

    threed_open();
    bios_clocks();
    cp_put(sizeof(paint) / 4, paint);
    CHECK(rd(RADEON_SCRATCH_REG0) == 0 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    CHECK(rd(RADEON_RBBM_STATUS) == 0x80070140);
    tsc = dev->eng.timer.ts_integer;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(RADEON_SCRATCH_REG0) == 0xcafe0001 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0002);
    CHECK(rd(RADEON_CP_RB_RPTR) == ring_end && rd(RADEON_RBBM_STATUS) == 0x140);
    ati_radeon7000_pci_device.close(dev);
}

/* DMA_GUI_TABLE_ADDR's CP_SYNC [0] keeps the micro engine off the
   register backbone while the table runs, and TABLE_ADDR is [31:4] (M6
   RRG p. 2-135). No driver sets it. The table runs whole inside the
   write, so the ME cannot come between its descriptors: with the CP
   holding a scratch write behind the desktop fill's time, a table in the
   GART written with CP_SYNC moves its bytes to video memory and to
   SCRATCH_REG2 at the write, the held write still waiting; that lands
   with the fill's time. */
static void
dma_cp_sync_tests(void)
{
    const uint32_t paint[] = { 0x00000000 | (0x16e0 >> 2), DESKTOP, 0x00000000 | (0x16e8 >> 2), 0x01e00280,
                               0xc0039a00, GMC_FILL, 0x06060606, 0, (700u << 16) | 500,
                               0x00000579, 0xcafe0001 };

    threed_open();
    bios_clocks();
    put32(IB, GART_LO + 0x2100);
    put32(IB + 4, FB + 0x100);
    put32(IB + 8, 16);
    put32(IB + 16, GART_LO + 0x2110);
    put32(IB + 20, RADEON_SCRATCH_REG0 + 8);
    put32(IB + 24, EOL | INTDIS | DAS_DAIC | 4);
    for (uint32_t i = 0; i < 5; i++)
        put32(IB + 0x100 + i * 4, 0x11111111u * (i + 1));
    cp_put(sizeof(paint) / 4, paint);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0);
    wr(DMA_GUI, (GART_LO + 0x2000) | 1);
    CHECK(vram32(0x100) == 0x11111111 && vram32(0x10c) == 0x44444444 && rd(RADEON_SCRATCH_REG0 + 8) == 0x55555555);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0 && rd(DMA_GUI + RADEON_DMA_ACT_DSCRPTR) == GART_LO + 0x2010);
    tsc = dev->eng.timer.ts_integer;
    dev->eng.timer.callback(dev->eng.timer.priv);
    CHECK(rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0001);
    ati_radeon7000_pci_device.close(dev);
}

/* Type-0 BASE_INDEX is [12:0] on the R100 (Linux r100d.h,
   R100_CP_PACKET0_GET_REG, 1FFFh; the DDX's radeon_reg.h masks 11 bits,
   as on the Rage 128): a write to index 1578h, MMIO 55E0h, does not reach
   SCRATCH_REG0 at 15E0h, as it would with bit 12 dropped, and the stream
   goes on. No driver writes an index of 1000h or more. */
static void
type0_index_tests(void)
{
    const uint32_t pkt[] = { (0x4000 | RADEON_SCRATCH_REG0) >> 2, 0xcafe0090, (RADEON_SCRATCH_REG0 + 4) >> 2, 0xcafe0091 };

    threed_open();
    cp_put(sizeof(pkt) / 4, pkt);
    CHECK(rd(RADEON_SCRATCH_REG0) == 0 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0091);
    ati_radeon7000_pci_device.close(dev);
}

/* CP_RB_WPTR_DELAY (M6 RRG p. 2-128): a WPTR write takes effect
   PRE_WRITE_TIMER SCLKs later, each write starting the timer again, and
   at once when more than PRE_WRITE_LIMIT writes came while one was held
   (Linux r100_cp_init: limit 0 forces the second). 1485 clocks at the
   7000 BIOS's 148.5 MHz are 10 us, 100 cycles of the harness's
   processor. Timer 0 holds nothing. */
static void
wptr_delay_tests(void)
{
    uint64_t t0;

    open_decoded(NULL);
    harness_ram_alloc();
    bios_clocks();
    cp_setup();
    wr(RADEON_CP_CSQ_CNTL, CP_ON);
    for (uint32_t i = 0; i < 8; i++) {
        ring_put(2 * i, 0x00000579); /* SCRATCH_REG1 */
        ring_put(2 * i + 1, 0xcafe0000 + i);
    }
    wr(RADEON_CP_RB_WPTR_DELAY, 1485);
    t0 = tsc;
    wr(RADEON_CP_RB_WPTR, 2);
    CHECK(rd(RADEON_CP_RB_WPTR) == 0 && rd(RADEON_CP_RB_RPTR) == 0 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    CHECK(dev->cp.wptr_timer.ts_integer == t0 + 100);
    tsc = t0 + 99;
    dev->cp.wptr_timer.callback(dev->cp.wptr_timer.priv);
    CHECK(rd(RADEON_CP_RB_RPTR) == 0);
    tsc = t0 + 100;
    dev->cp.wptr_timer.callback(dev->cp.wptr_timer.priv);
    CHECK(rd(RADEON_CP_RB_WPTR) == 2 && rd(RADEON_CP_RB_RPTR) == 2 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0000);

    /* Limit 1: a second write 50 cycles on starts the timer again; the
       third takes effect at once, and the timer then finds none held: no
       second RB_RPTR_WR_ENA move to run the ring again. */
    wr(RADEON_CP_RB_WPTR_DELAY, 0x10000000 | 1485);
    t0 = tsc;
    wr(RADEON_CP_RB_WPTR, 4);
    tsc = t0 + 50;
    wr(RADEON_CP_RB_WPTR, 6);
    CHECK(dev->cp.wptr_timer.ts_integer == t0 + 150 && rd(RADEON_CP_RB_RPTR) == 2);
    wr(RADEON_CP_RB_WPTR, 8);
    CHECK(rd(RADEON_CP_RB_RPTR) == 8 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0003);
    wr(RADEON_CP_RB_CNTL, 0x80080f0b);
    wr(RADEON_CP_RB_RPTR_WR, 2);
    wr(RADEON_SCRATCH_REG0 + 4, 0);
    tsc = t0 + 150;
    dev->cp.wptr_timer.callback(dev->cp.wptr_timer.priv);
    CHECK(rd(RADEON_CP_RB_WPTR) == 8 && rd(RADEON_CP_RB_RPTR) == 8 && rd(RADEON_SCRATCH_REG0 + 4) == 0);
    wr(RADEON_CP_RB_CNTL, 0x00080f0b);

    /* Limit 0, as Linux sets it: the second write at once. */
    wr(RADEON_CP_RB_WPTR_DELAY, 1485);
    wr(RADEON_CP_RB_WPTR, 10);
    CHECK(rd(RADEON_CP_RB_RPTR) == 8);
    wr(RADEON_CP_RB_WPTR, 12);
    CHECK(rd(RADEON_CP_RB_RPTR) == 12 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0005);

    /* Timer 0, whatever the limit, as the drivers run the ring. */
    wr(RADEON_CP_RB_WPTR_DELAY, 0xf0000000);
    wr(RADEON_CP_RB_WPTR, 14);
    CHECK(rd(RADEON_CP_RB_RPTR) == 14 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0006);

    /* SCLK stopped: no clock to count, at once. */
    wr(RADEON_CP_RB_WPTR_DELAY, 1485);
    pll_wr(RADEON_PLL_M_SPLL_REF_FB_DIV, 0);
    wr(RADEON_CP_RB_WPTR, 16);
    CHECK(rd(RADEON_CP_RB_RPTR) == 16 && rd(RADEON_SCRATCH_REG0 + 4) == 0xcafe0007);
    ati_radeon7000_pci_device.close(dev);
}

/* Under BOX_VIDEO_TRACE each access is a line; video memory only with
   "fb" in it. */
static void
trace_tests(void)
{
    CS           = 0xc000;
    cpu_state.pc = 0x0042;
    open_decoded("1");
    nlines = 0;
    wr(0x3ff0, 7);                     /* an offset no guide names */
    wr(RADEON_CLOCK_CNTL_INDEX, 0x3e); /* a PLL index no guide names */
    (void) rd(RADEON_CLOCK_CNTL_DATA);
    dev->lfb_mapping.write_b(LFB, 1, dev);
    dev->svga.video_out(0x3c2, 0x01, dev);
    wr(RADEON_BIOS_0_SCRATCH + 4, 0x48); /* declared: no gap */
    CHECK(logged("RADEON MMIO W [c000:00000042] off=3ff0 size=4 value=00000007 unclaimed\n"));
    CHECK(logged("RADEON MMIO W [c000:00000042] off=0014 size=4 value=00000048\n"));
    CHECK(logged("RADEON MMIO W [c000:00000042] off=0008 size=4 value=0000003e\n"));
    CHECK(logged("RADEON PLL R [c000:00000042] index=3e size=4 value=00000000 unclaimed\n"));
    CHECK(logged("RADEON MMIO R [c000:00000042] off=000c size=4 value=00000000\n"));
    CHECK(logged("RADEON VGA W [c000:00000042] port=3c2 size=1 value=01\n"));
    for (unsigned i = 0; i < nlines; i++)
        CHECK(!strstr(lines[i], " FB "));
    ati_radeon7000_pci_device.close(dev);

    open_decoded("fb");
    nlines = 0;
    dev->lfb_mapping.write_b(LFB + 0x10, 0x5a, dev);
    CHECK(logged("RADEON FB W [c000:00000042] addr=00000010 size=1 value=5a\n"));
    ati_radeon7000_pci_device.close(dev);
}

int
main(void)
{
    setenv("GFX3D_SCANOUT", "defer", 1);
    config_tests();
    r100_agp_tests();
    mc_channel_tests();
    register_tests();
    config_block_tests();
    strap_tests();
    secondary_card_tests();
    agp_regs_tests();
    ap_size_tests();
    hdp_aper_tests();
    bus_cntl1_tests();
    bus_cntl_tests();
    bios_dis_rom_tests();
    pad_tests();
    hdp_scratch_tests();
    media_scratch_tests();
    ddc_tests();
    i2c_tests();
    clock_tests();
    ppll_tests();
    vclk_ecp_tests();
    ppll_select_tests();
    htotal_slip_tests();
    cutoff_tests();
    clk_pwrmgt_tests();
    pll_reset_tests();
    pll_storage_tests();
    pll_declared_tests();
    pll_pwrmgt_tests();
    bus_clock_tests();
    pll_power_tests();
    memory_tests();
    mc_storage_tests();
    surface_tests();
    surface_swap_tests();
    surface_flags_tests();
    display_tests();
    load_detect_tests();
    vga_port_tests();
    vga_crtc_tests();
    vga_start_tests();
    vga_depth_tests();
    vga_crtc_mirror_tests();
    vga_page_tests();
    dac_pdwn_vga_tests();
    power_state_tests();
    pmcsr_tests();
    dpms_wake_tests();
    dpms_modes_tests();
    crtc_gen_cntl_tests();
    redraw_tests();
    disp_pwr_man_tests();
    vstat_mode_tests();
    offset_lock_tests();
    vline_tests();
    stereo_tests();
    vga_dac_tests();
    vga_dac_gate_tests();
    palette_index_tests();
    palette_6bit_tests();
    dac_output_tests();
    dac_cntl_tests();
    direct_palette_tests();
    dac_crc_tests();
    blank_screen_tests();
    display_fifo_tests();
    crtc_reset_tests();
    overlay_tests();
    overlay_flip_readback_tests();
    overlay_submit_history_tests();
    overlay_window_fields_tests();
    ov1_tests();
    overlay_base_addr_tests();
    overlay_coef_fields_tests();
    overlay_bandwidth_tests();
    overlay_packed_chroma_tests();
    overlay_predownscale_tests();
    overlay_pick_nearest_tests();
    overlay_blank_lines_tests();
    overlay_swap_uv_tests();
    overlay_signed_uv_tests();
    overlay_subpic_regs_tests();
    overlay_subpic_tests();
    overlay_untiled_tests();
    overlay_rgb_format_tests();
    overlay_bypass_tests();
    overlay_deinterlace_tests();
    overlay_ecp_div_tests();
    overlay_vscan_tests();
    overlay_index_key_tests();
    overlay_key_mix_tests();
    overlay_video_key_tests();
    alpha_depth_tests();
    merge_alpha_tests();
    irq_tests();
    address_space_tests();
    master_abort_tests();
    overlay_gart_tests();
    overlay_queue_tests();
    overlay_gart_subpic_tests();
    dma_tests();
    dma_regs_tests();
    cp_tests();
    bus_master_gate_tests();
    buf_swap_vram_tests();
    ring_page_tests();
    ring_fetch_tests();
    rbbm_cntl_tests();
    cp_debug_tests();
    csq_count_tests();
    cp_stat_tests();
    csq_stat_tests();
    me_busy_tests();
    max_fetch_tests();
    rptr_copy_tests();
    me_step_tests();
    pio_tests();
    pio_after_bus_master_tests();
    eng_ev_busy_tests();
    wait_readback_tests();
    soft_reset_tests();
    wait_vline_tests();
    cp_wait_tests();
    ov0_flip_wait_tests();
    twod_tests();
    hdp_tests();
    gart_tiled_tests();
    overlap_blit_tests();
    clut_tests();
    hostdata32_tests();
    hostdata_ring_tests();
    hostdata_btt_tests();
    hostdata_swap_tests();
    endian_tests();
    host_big_endian_tests();
    height_width_8_tests();
    dst_line_tests();
    dp_cntl_tile_tests();
    brush_14_tests();
    brush_8x8_order_tests();
    gmc_dp_cntl_tests();
    packet_overlap_blit_tests();
    brush_origin_tests();
    polyline_tests();
    dstcache_mode_tests();
    dstcache_ctlstat_tests();
    threed_cache_ctlstat_tests();
    smalltext_tests();
    trans_blit_tests();
    twod_no_gmc_tests();
    mpeg_tests();
    mpeg_row_order_tests();
    mpeg_source_pitch_tests();
    threed_reset_tests();
    threed_dstcache_mode_tests();
    threed_setup_tests();
    threed_threads_tests();
    threed_reads_tests();
    threed_depth_tests();
    threed_zmask_window_tests();
    threed_w_buffer_tests();
    threed_float_z_tests();
    threed_depth_endian_tests();
    threed_zpass_tests();
    threed_stencil_tests();
    threed_depth_tiling_tests();
    threed_zbias_tests();
    surface_depth_tests();
    macro_pair_tests();
    macro_micro_tests();
    rv100_depth_tiling_tests();
    threed_rect_tests();
    threed_pixel_tests();
    threed_fog_source_tests();
    threed_fog_table_tests();
    threed_stipple_tests();
    threed_rop_tests();
    threed_color_format_tests();
    threed_color_endian_tests();
    threed_a8_mask_tests();
    threed_line_pattern_tests();
    threed_anti_alias_tests();
    threed_texture_tests();
    threed_rgba8888_tests();
    threed_texture_endian_tests();
    threed_signed_texel_tests();
    threed_vertex_order_tests();
    threed_strip_winding_tests();
    threed_snap_tests();
    threed_fill_rule_tests();
    threed_color_key_tests();
    threed_i8_alpha_tests();
    threed_border_mode_tests();
    threed_wrap_once_tests();
    threed_wrapen_tests();
    threed_route_tests();
    threed_combine_tests();
    threed_bus_texture_tests();
    threed_bump_tests();
    threed_bump_luminance_tests();
    threed_three_units_tests();
    threed_three_stages_tests();
    threed_temp_tests();
    threed_mixed_level_tests();
    threed_macro_micro_texture_tests();
    threed_dxt_tiled_tests();
    threed_dxt35_tests();
    threed_padded_level_tests();
    threed_yuv_texture_tests();
    threed_npot_texture_tests();
    threed_cube_map_tests();
    threed_cube_face_size_tests();
    threed_planar_yuv_texture_tests();
    threed_planar_chroma_tests();
    threed_planar_subsampling_tests();
    threed_level_tests();
    threed_anisotropy_tests();
    threed_perspective_tests();
    threed_vertex_buffer_tests();
    threed_r200_packets_tests();
    threed_hiz_tests();
    threed_walk0_tests();
    threed_vc_swap_tests();
    threed_mmio_draw_tests();
    tcl_port_tests();
    tcl_vector_restart_tests();
    tcl_state_flush_tests();
    tcl_draw_tests();
    tcl_clip_tests();
    tcl_ucp_model_tests();
    tcl_guard_tests();
    tcl_cull_tests();
    tcl_fog_tests();
    tcl_light_tests();
    tcl_twoside_tests();
    tcl_light_space_tests();
    tcl_rescale_tests();
    tcl_attenuation_tests();
    tcl_dual_cone_tests();
    tcl_range_tests();
    tcl_blend_tests();
    tcl_tween_tests();
    tcl_texgen_tests();
    tcl_texgen_obj_eye_tests();
    engine_time_tests();
    wait_for_idle_packet_tests();
    wait_for_idle_tests();
    dma_cp_sync_tests();
    type0_index_tests();
    wptr_delay_tests();
    mc_idle_tests();
    dynclk_tests();
    cpu_wait_tests();
    cmdfifo_avail_tests();
    isync_engine_tests();
    isync_trig3d_tests();
    isync_idlegui_tests();
    trace_tests();
    printf("ATI Radeon 7000 PCI: %u failures\n", failures);
    return failures != 0;
}
