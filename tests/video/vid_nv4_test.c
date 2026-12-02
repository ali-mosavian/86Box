/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the RIVA TNT (NV4) at register level, through the
 *          rig in vid_nv3_rig.h with Creative's TNT board: what its BIOS
 *          and NVIDIA's drivers program, as their traces show it.
 *
 *          Run with a group name (card, pfifo, 2d, 3d, display) for one group, or without for
 *          all of them.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vid_nv3_driver.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;

/* Card */

/* The TNT BIOS's memory sizing (C000:75AEh) writes PFB_BOOT_0 = 1Fh (RAM_TYPE 3, 128 bits wide, 16 MB), checks a
   pattern at the start of video memory and writes the result back; the drivers read what it left. NVIDIA's nv4ref.h
   marks PFB_BOOT_0 read-write. */
static void
test_card_bios_memory_config(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    CHECK(rd(r, PFB_BOOT_0) == 0x17, "PFB_BOOT_0 at reset %08x", rd(r, PFB_BOOT_0));
    wr(r, PFB_BOOT_0, 0x1f);
    CHECK(rd(r, PFB_BOOT_0) == 0x1f, "PFB_BOOT_0 keeps the BIOS's 1Fh: %08x", rd(r, PFB_BOOT_0));
    nv3_rig_destroy(r);
}

/* The RIVA TNT datasheet (NVIDIA, 1997-98): straps on TVD[10:0], bit 5 AGP; with it, STATUS has CAP_LIST, the
   66 MHz bit follows strap bit 0, and an AGP 1.0 capability at 44h ends the list, with RQ 4. riva_hw.c takes the
   memory width from strap bit 4. NVIDIA's resource managers (Detonator 3.68 for Win9x, XP's in-box 5.6.7.3) take the
   bus as AGP only when PBUS 1860h, PCI 60h, has 44h in bits 15:8: the next pointer of a capability at 60h, power
   management, as on NV10. Without it both ran the TNT as a PCI card: DxDiag "AGP Texture Acceleration: Not
   Available", Quake III "RIVA TNT/PCI". */
static void
test_card_agp(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    const uint32_t straps = rd(r, PEXTDEV_STRAPS);
    CHECK(straps & 0x20, "AGP strap: %08x", straps);
    CHECK(straps & 0x10, "128-bit memory strap: %08x", straps);
    CHECK(nv3_rig_config_read(r, 0x06, 2) == 0x0230, "STATUS %04x", nv3_rig_config_read(r, 0x06, 2));
    CHECK(nv3_rig_config_read(r, 0x34, 1) == 0x60, "capability pointer %02x", nv3_rig_config_read(r, 0x34, 1));
    CHECK((nv3_rig_config_read(r, 0x60, 4) & 0xffff) == 0x4401, "power management, then AGP: %08x",
          nv3_rig_config_read(r, 0x60, 4));
    CHECK((rd(r, 0x1860) & 0xff00) == 0x4400, "PBUS 1860h %08x: the drivers' AGP test", rd(r, 0x1860));
    CHECK(nv3_rig_config_read(r, 0x44, 4) == 0x00100002, "AGP 1.0, last in the list: %08x",
          nv3_rig_config_read(r, 0x44, 4));
    CHECK(nv3_rig_config_read(r, 0x48, 4) == 0x04000203, "AGP_STATUS %08x", nv3_rig_config_read(r, 0x48, 4));
    nv3_rig_config_write(r, 0x4c, 0x04000302, 4);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x04000302, "AGP_COMMAND %08x", nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_destroy(r);
}

/* NVIDIA's nv4ref.h: PMC_BOOT_0 bits 31:28 are the foundry, TSMC (2) on the TNT, bits 23:20 the mask revision (A) and
   15:12 the architecture (4). nouveau takes (BOOT_0 & FF00FFF0h) == 20004000h with mask revision 0 as an NV04. */
static void
test_card_boot_0(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    CHECK(rd(r, PMC_BOOT_0) == 0x20044000, "PMC_BOOT_0 %08x", rd(r, PMC_BOOT_0));
    CHECK((rd(r, PMC_BOOT_0) & 0xff00fff0) == 0x20004000 && !(rd(r, PMC_BOOT_0) & 0x00f00000),
          "nouveau's NV04 test fails on %08x", rd(r, PMC_BOOT_0));
    nv3_rig_destroy(r);
}

/* NVIDIA's nv4ref.h: PMC_INTR_0 bit 31 SOFTWARE is read-write, and PMC_INTR_EN_0 = 2 (INTA_SOFTWARE) lets it reach
   INTA. NVIDIA's Linux 71.86 resource manager checks the interrupt line that way at start-up: INTR_EN 2, then
   INTR_0 = 80000000h, and expects an interrupt. */
static void
test_card_software_interrupt(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, PMC_INTR_EN_0, 2);
    wr(r, PMC_INTR_0, 0x80000000);
    CHECK(rd(r, PMC_INTR_0) == 0x80000000, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(nv3_rig_irq(r), "the software interrupt reaches INTA");
    wr(r, PMC_INTR_0, 0);
    CHECK(!nv3_rig_irq(r) && !rd(r, PMC_INTR_0), "cleared: INTA %d, PMC_INTR_0 %08x", nv3_rig_irq(r), rd(r, PMC_INTR_0));
    nv3_rig_destroy(r);
}

/* A warm restart (XP's Start > Restart) resets the chipset, which asserts PCIRST#: the board starts from its power-on
   state. Without a reset, the extended CRTC and PRAMDAC kept the NVIDIA driver's mode, and XP's VGA boot logo showed
   as a 1280x480 frame in two grey levels. */
static void
test_card_reset(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x680600, 0x00101100);  /* PRAMDAC_GENERAL_CONTROL: 8-bit DAC, RGB565 */
    wr(r, 0x600804, 2);           /* PCRTC_CONFIG */
    wr(r, 0x400720, 0);           /* PGRAPH_FIFO: method access off */
    wr(r, 0x002500, 1);           /* PFIFO_CACHES */
    crtc_write(r, 0x28, 0x03);    /* 32 bpp extended scanout */
    crtc_write(r, 0x1a, 0xc4);    /* syncs off */
    nv3_rig_reset(r);
    CHECK(rd(r, PMC_ENABLE) == 0 && rd(r, 0x680600) == 0 && rd(r, 0x600804) == 0,
          "PMC_ENABLE %08x, GENERAL_CONTROL %08x, PCRTC_CONFIG %08x", rd(r, PMC_ENABLE), rd(r, 0x680600),
          rd(r, 0x600804));
    wr(r, PMC_ENABLE, 0xffffffff);
    CHECK(rd(r, 0x400720) == 1 && rd(r, 0x002500) == 0, "PGRAPH_FIFO %08x, PFIFO_CACHES %08x", rd(r, 0x400720),
          rd(r, 0x002500));
    CHECK(crtc_read(r, 0x28) == 0 && crtc_read(r, 0x1a) == 0, "CR28 %02x, CR1A %02x", crtc_read(r, 0x28),
          crtc_read(r, 0x1a));
    nv3_rig_destroy(r);
}

/* PFIFO */

#define NV4_PFIFO_CACHES        0x002500u
#define NV4_PFIFO_CACHE1_PUSH0  0x003200u
#define NV4_PFIFO_CACHE1_PUSH1  0x003204u
#define NV4_PFIFO_CACHE1_DMA_CTL 0x003230u

/* XP's in-box resource manager (nv4_mini.sys 5.6.7.3) loads channel 15 as a PIO channel by hand with the caches
   off: PUSH1 = 0Fh, then DMA_CTL = 0, and polls DMA_CTL for bit 31 (VALID), 250,000 times over about 6 s, before it
   enables PFIFO and its interrupts. */
static void
test_pfifo_pio_channel_dma_ctl_valid(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, NV4_PFIFO_CACHES, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x0f);
    wr(r, NV4_PFIFO_CACHE1_DMA_CTL, 0);
    CHECK(rd(r, NV4_PFIFO_CACHE1_DMA_CTL) & 0x80000000u, "a PIO channel's DMA_CTL reads VALID: %08x",
          rd(r, NV4_PFIFO_CACHE1_DMA_CTL));
    nv3_rig_destroy(r);
}

/* nouveau (Linux 2.6.32 and 3.2) and xf86-video-nv write a linear pushbuffer object's PTE with bit 1 (writable) and bit
   0 (present) clear, and their DMA channels run on the hardware: the pusher reads a linear object without looking at
   the present bit. Here a channel 0 in DMA mode, its pushbuffer in system memory at 1000h (PCI), binds a ROP object
   and sets its ROP. */
static void
test_pfifo_linear_pushbuffer_pte(void)
{
    nv3_rig_t *r      = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    uint8_t   *system = nv3_rig_system(r);
    const uint32_t words[] = { 0x00040000, 0x1004, 0x00040300, 0xab };

    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    const unsigned slot = (0x1004 & 0x7ff) ^ (0x1004 >> 11); /* RAMHT's hash: 11-bit chunks of the handle, channel 0 */
    wr(r, 0x700000 + 0x10000 + slot * 8, 0x1004);
    wr(r, 0x700000 + 0x10000 + slot * 8 + 4, 0x80000000u | (1u << 16) | (0x14800 >> 4));
    wr(r, 0x700000 + 0x14800, 0x43);
    wr(r, 0x700000 + 0x14900, 0x0002303d); /* PCI, page table present, linear */
    wr(r, 0x700000 + 0x14904, 0xfff);
    wr(r, 0x700000 + 0x14908, 0x00001002); /* writable, present clear, as nouveau writes it */
    wr(r, 0x700000 + 0x1490c, 0x00001002);
    for (unsigned i = 0; i < 16; i++)
        system[0x1000 + i] = (uint8_t) (words[i / 4] >> (8 * (i % 4)));
    wr(r, 0x400170, 0x10010000);
    wr(r, 0x400720, 1);
    wr(r, 0x2504, 1);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x100);
    wr(r, 0x322c, 0x1490);
    wr(r, 0x3220, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    wr(r, 0x800040, 16);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    CHECK(!(rd(r, 0x2100) & 0x00010000), "PFIFO_INTR %08x: DMA_PTE", rd(r, 0x2100));
    CHECK(rd(r, 0x3244) == 16, "DMA_GET %x", rd(r, 0x3244));
    CHECK(rd(r, 0x400604) == 0xab, "ROP %02x", rd(r, 0x400604));
    nv3_rig_destroy(r);
}

/* 2D, set up as the TNT probes (nv4_bios_smoke.asm) set it up, through PIO on channel 0: RAMHT at PRAMIN 10000h
   (03020100h: 2K entries), a DMA object over the first 64 KB of video memory, a class 42 surface pair and the
   drawing object, their instances at PRAMIN 14xxxh. */

#define NV4_PRAMIN       0x700000u
#define NV4_RAMHT        0x10000u
#define NV4_USER         0x800000u
#define H_SURFACE        0x1001u
#define H_VRAM           0x1002u
#define H_DRAW           0x1003u
#define SURFACE_PITCH    256u

static void
nv4_ramht(nv3_rig_t *r, uint32_t handle, uint32_t instance)
{
    const unsigned bits = 11;
    unsigned       index = 0;

    for (uint32_t chunk = handle; chunk; chunk >>= bits)
        index ^= chunk & ((1u << bits) - 1);
    wr(r, NV4_PRAMIN + NV4_RAMHT + index * 8, handle);
    wr(r, NV4_PRAMIN + NV4_RAMHT + index * 8 + 4, 0x80000000u | (1u << 16) | (instance >> 4));
}

static void
nv4_method(nv3_rig_t *r, unsigned subchannel, uint32_t method, uint32_t data)
{
    wr(r, NV4_USER + (subchannel << 13) + method, data);
}

/* A PIO channel 0 with a surface pair of `format` (class 42 method 300h) at 0, SURFACE_PITCH bytes a row, on
   subchannel 0, and the object of instance words draw0/draw1 on subchannel 1. */
static nv3_rig_t *
nv4_2d_setup(uint32_t format, uint32_t draw0, uint32_t draw1)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    wr(r, 0x2504, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    wr(r, 0x400170, 0x10010000);
    wr(r, 0x400720, 1);
    nv4_ramht(r, H_VRAM, 0x14730);
    wr(r, NV4_PRAMIN + 0x14730, 0x0000303d);
    wr(r, NV4_PRAMIN + 0x14734, 0xffff);
    wr(r, NV4_PRAMIN + 0x14738, 3);
    nv4_ramht(r, H_SURFACE, 0x14770);
    wr(r, NV4_PRAMIN + 0x14770, 0x42);
    nv4_ramht(r, H_DRAW, 0x147e0);
    wr(r, NV4_PRAMIN + 0x147e0, draw0);
    wr(r, NV4_PRAMIN + 0x147e4, draw1);
    nv4_method(r, 0, 0, H_SURFACE);
    nv4_method(r, 0, 0x184, H_VRAM);
    nv4_method(r, 0, 0x188, H_VRAM);
    nv4_method(r, 0, 0x300, format);
    nv4_method(r, 0, 0x304, SURFACE_PITCH << 16 | SURFACE_PITCH);
    nv4_method(r, 0, 0x308, 0);
    nv4_method(r, 0, 0x30c, 0);
    nv4_method(r, 1, 0, H_DRAW);
    return r;
}

static uint32_t
vram32(nv3_rig_t *r, uint32_t address)
{
    const uint8_t *bytes = nv3_rig_vram(r);

    return bytes[address] | (bytes[address + 1] << 8) | (bytes[address + 2] << 16) | ((uint32_t) bytes[address + 3] << 24);
}

/* XP's in-box nv4_disp at 32 bpp draws images from the CPU with class 61, X8R8G8B8 (instance word 1 0E00h) into an
   X8R8G8B8 surface pair (SURFACE_FORMAT 77h); the TNT does 32-bit 2D. */
static void
test_2d_ifc_xrgb_into_32_bit(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018061, 0x0e00);

    nv4_method(r, 1, 0x304, 0x00010002);
    nv4_method(r, 1, 0x308, 0x00010002);
    nv4_method(r, 1, 0x30c, 0x00010002);
    nv4_method(r, 1, 0x400, 0x00ff8040);
    nv4_method(r, 1, 0x404, 0x00102030);
    CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0xff8040 && (vram32(r, SURFACE_PITCH + 12) & 0xffffff) == 0x102030,
          "pixels %08x %08x", vram32(r, SURFACE_PITCH + 8), vram32(r, SURFACE_PITCH + 12));
    CHECK(vram32(r, SURFACE_PITCH + 4) == 0 && vram32(r, SURFACE_PITCH + 16) == 0, "neighbours %08x %08x",
          vram32(r, SURFACE_PITCH + 4), vram32(r, SURFACE_PITCH + 16));
    nv3_rig_destroy(r);
}

/* The blit (class 5F) moves 32-bit pixels in an X8R8G8B8 surface pair. */
static void
test_2d_blit_32_bit(void)
{
    nv3_rig_t *r    = nv4_2d_setup(6, 0x0101805f, 0);
    uint8_t   *vram = nv3_rig_vram(r);

    for (unsigned i = 0; i < 8; i++)
        vram[i] = (uint8_t) (0x11 * (i + 1));
    nv4_method(r, 1, 0x300, 0x00000000);
    nv4_method(r, 1, 0x304, 0x00020004);
    nv4_method(r, 1, 0x308, 0x00010002);
    CHECK(vram32(r, 2 * SURFACE_PITCH + 16) == 0x44332211 && vram32(r, 2 * SURFACE_PITCH + 20) == 0x88776655,
          "copied %08x %08x", vram32(r, 2 * SURFACE_PITCH + 16), vram32(r, 2 * SURFACE_PITCH + 20));
    CHECK(vram32(r, 2 * SURFACE_PITCH + 24) == 0, "past the copy %08x", vram32(r, 2 * SURFACE_PITCH + 24));
    nv3_rig_destroy(r);
}

/* GDI's monochrome expansion (class 4A, XP's text) of X8R8G8B8 colours into a 32-bit surface. */
static void
test_2d_gdi_mono_32_bit(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101804a, 0x0e01);

    nv4_method(r, 1, 0x7ec, 0);
    nv4_method(r, 1, 0x7f0, 0x00640064);
    nv4_method(r, 1, 0x7f4, 0x00336699);
    nv4_method(r, 1, 0x7f8, 0x00010008);
    nv4_method(r, 1, 0x7fc, 0x00010000);
    nv4_method(r, 1, 0x800, 0xffffffff);
    CHECK((vram32(r, SURFACE_PITCH) & 0xffffff) == 0x336699 && (vram32(r, SURFACE_PITCH + 28) & 0xffffff) == 0x336699,
          "glyph row %08x .. %08x", vram32(r, SURFACE_PITCH), vram32(r, SURFACE_PITCH + 28));
    CHECK(vram32(r, SURFACE_PITCH + 32) == 0, "past the glyph %08x", vram32(r, SURFACE_PITCH + 32));
    nv3_rig_destroy(r);
}

static uint16_t
vram16_at(nv3_rig_t *r, uint32_t address)
{
    const uint8_t *bytes = nv3_rig_vram(r);

    return (uint16_t) (bytes[address] | (bytes[address + 1] << 8));
}

/* Detonator 3.68's 16-bit desktop draws lines with class 5C: colour (304h), then a point pair (400h, 404h). */
static void
test_2d_line(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101805c, 0x0c00);

    nv4_method(r, 1, 0x304, 0xf800);
    nv4_method(r, 1, 0x400, 0x00010000);
    nv4_method(r, 1, 0x404, 0x00010004);
    CHECK(vram16_at(r, SURFACE_PITCH) == 0xf800 && vram16_at(r, SURFACE_PITCH + 6) == 0xf800, "line %04x .. %04x",
          vram16_at(r, SURFACE_PITCH), vram16_at(r, SURFACE_PITCH + 6));
    CHECK(vram16_at(r, SURFACE_PITCH + 10) == 0 && vram16_at(r, 0) == 0, "around the line %04x %04x",
          vram16_at(r, SURFACE_PITCH + 10), vram16_at(r, 0));
    nv3_rig_destroy(r);
}

/* XP's in-box driver at 32 bpp also uploads A8R8G8B8 images (class 61 format word 0D00h) into an A8R8G8B8 surface
   pair (class 42 format 10, SURFACE_FORMAT CCh). */
static void
test_2d_ifc_argb_into_argb(void)
{
    nv3_rig_t *r = nv4_2d_setup(10, 0x01018061, 0x0d00);

    nv4_method(r, 1, 0x304, 0x00010001);
    nv4_method(r, 1, 0x308, 0x00010001);
    nv4_method(r, 1, 0x30c, 0x00010001);
    nv4_method(r, 1, 0x400, 0x80ff8040);
    CHECK(vram32(r, SURFACE_PITCH + 4) == 0x80ff8040, "pixel %08x", vram32(r, SURFACE_PITCH + 4));
    nv3_rig_destroy(r);
}

/* ... and clears with GDI rectangles (class 4A, colour format word 0C01h; points and sizes x in the high half) into a
   Y32 surface pair (class 42 format 11, SURFACE_FORMAT DDh). */
static void
test_2d_gdi_rect_y32(void)
{
    nv3_rig_t *r = nv4_2d_setup(11, 0x0101804a, 0x0c01);

    nv4_method(r, 1, 0x3fc, 0x12345678);
    nv4_method(r, 1, 0x400, 0x00020001); /* x 2, y 1 */
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram32(r, SURFACE_PITCH + 8) == 0x12345678, "pixel %08x", vram32(r, SURFACE_PITCH + 8));
    CHECK(vram32(r, SURFACE_PITCH + 12) == 0 && vram32(r, SURFACE_PITCH + 4) == 0, "around %08x %08x",
          vram32(r, SURFACE_PITCH + 4), vram32(r, SURFACE_PITCH + 12));
    nv3_rig_destroy(r);
}

/* XP's in-box driver at 32 bpp also draws indexed images (class 60) with an A8R8G8B8 palette (format word 0D00h)
   into R5G6B5 surfaces. */
static void
test_2d_indexed_argb_palette_into_565(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01018060, 0x0d00);

    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* the palette's DMA object: the VRAM one */
    nv4_method(r, 1, 0, H_DRAW);           /* bound again, with it */
    const uint32_t palette[] = { 0x00ffffff, 0x00ff0000, 0x0000ff00, 0x000000ff };
    uint8_t       *vram      = nv3_rig_vram(r);
    for (unsigned i = 0; i < 16; i++)
        vram[0x8000 + i] = (uint8_t) (palette[i / 4] >> (8 * (i % 4)));
    nv4_method(r, 1, 0x3ec, 0);
    nv4_method(r, 1, 0x3f0, 0x8000);
    nv4_method(r, 1, 0x3f4, 0x00010000);
    nv4_method(r, 1, 0x3f8, 0x00010004);
    nv4_method(r, 1, 0x3fc, 0x00010004);
    nv4_method(r, 1, 0x400, 0x03020100);
    CHECK(vram16_at(r, SURFACE_PITCH) == 0xffff && vram16_at(r, SURFACE_PITCH + 2) == 0xf800 &&
              vram16_at(r, SURFACE_PITCH + 4) == 0x07e0 && vram16_at(r, SURFACE_PITCH + 6) == 0x001f,
          "pixels %04x %04x %04x %04x", vram16_at(r, SURFACE_PITCH), vram16_at(r, SURFACE_PITCH + 2),
          vram16_at(r, SURFACE_PITCH + 4), vram16_at(r, SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
}

#define H_ROP     0x1004u
#define H_PATTERN 0x1005u

/* A ROP object (class 43) on subchannel 2 set to `rop`, and a monochrome 8x8 pattern (class 44) on subchannel 3,
   every bit set, colour 1 `color`. */
static void
nv4_2d_pattern_rop(nv3_rig_t *r, uint32_t rop, uint32_t color)
{
    nv4_ramht(r, H_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_ramht(r, H_PATTERN, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x44);
    wr(r, NV4_PRAMIN + 0x14814, 0x0001);
    nv4_method(r, 2, 0, H_ROP);
    nv4_method(r, 2, 0x300, rop);
    nv4_method(r, 3, 0, H_PATTERN);
    nv4_method(r, 3, 0x304, 1);
    nv4_method(r, 3, 0x308, 0);
    nv4_method(r, 3, 0x30c, 1);
    nv4_method(r, 3, 0x310, 0);
    nv4_method(r, 3, 0x314, color);
    nv4_method(r, 3, 0x318, 0xffffffff);
    nv4_method(r, 3, 0x31c, 0xffffffff);
}

/* Detonator 3.68's 32-bit desktop fills GDI rectangles (class 4A, operation ROP_AND) with pattern ROPs into an
   X8R8G8B8 surface pair. */
static void
test_2d_gdi_pattern_rop_32_bit(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0100804a, 0x0e01);

    nv4_2d_pattern_rop(r, 0xf0, 0x00445566);
    nv4_method(r, 1, 0x3fc, 0x00112233);
    nv4_method(r, 1, 0x400, 0x00020001);
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x445566, "PATCOPY pixel %08x", vram32(r, SURFACE_PITCH + 8));
    nv3_rig_destroy(r);
}

/* ... and blits with them: DSTINVERT is no pattern ROP, but PATINVERT (5Ah) is. */
static void
test_2d_blit_pattern_rop_32_bit(void)
{
    nv3_rig_t *r    = nv4_2d_setup(6, 0x0100805f, 0);
    uint8_t   *vram = nv3_rig_vram(r);

    nv4_2d_pattern_rop(r, 0x5a, 0x00ffffff);
    vram[2 * SURFACE_PITCH + 16] = 0x0f;
    nv4_method(r, 1, 0x300, 0x00000000);
    nv4_method(r, 1, 0x304, 0x00020004);
    nv4_method(r, 1, 0x308, 0x00010001);
    CHECK((vram32(r, 2 * SURFACE_PITCH + 16) & 0xffffff) == 0xfffff0, "PATINVERT pixel %08x",
          vram32(r, 2 * SURFACE_PITCH + 16));
    nv3_rig_destroy(r);
}

/* rivafb 0.9.2a (Linux 2.4.18) sets its pattern through the NV1-style class 18 on the TNT: shape (308h), colours
   (310h, 314h) and bitmap (318h, 31Ch), which a pattern ROP then draws. */
static void
test_2d_nv1_pattern(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0100804a, 0x0c01);

    nv4_ramht(r, H_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_ramht(r, H_PATTERN, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x01008018);
    wr(r, NV4_PRAMIN + 0x14814, 0x0202);
    nv4_method(r, 2, 0, H_ROP);
    nv4_method(r, 2, 0x300, 0xf0);
    nv4_method(r, 3, 0, H_PATTERN);
    nv4_method(r, 3, 0x308, 0);
    nv4_method(r, 3, 0x310, 0);
    nv4_method(r, 3, 0x314, 0xffffffff);
    nv4_method(r, 3, 0x318, 0xffffffff);
    nv4_method(r, 3, 0x31c, 0xffffffff);
    nv4_method(r, 1, 0x3fc, 0);
    nv4_method(r, 1, 0x400, 0x00020001);
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram16_at(r, SURFACE_PITCH + 4) == 0xffff, "PATCOPY pixel %04x", vram16_at(r, SURFACE_PITCH + 4));
    nv3_rig_destroy(r);
}

/* Detonator 3.68's 8-bit desktop draws lines (class 5C, colour format word 0E00h, X8R8G8B8) into a Y8 surface pair
   (class 42 format 1): the colour's low byte. */
static void
test_2d_line_y8(void)
{
    nv3_rig_t *r = nv4_2d_setup(1, 0x0101805c, 0x0e00);

    nv4_method(r, 1, 0x304, 0x000000ab);
    nv4_method(r, 1, 0x400, 0x00010000);
    nv4_method(r, 1, 0x404, 0x00010004);
    const uint8_t *vram = nv3_rig_vram(r);
    CHECK(vram[SURFACE_PITCH] == 0xab && vram[SURFACE_PITCH + 3] == 0xab, "line %02x .. %02x", vram[SURFACE_PITCH],
          vram[SURFACE_PITCH + 3]);
    CHECK(vram[SURFACE_PITCH + 5] == 0, "past the line %02x", vram[SURFACE_PITCH + 5]);
    nv3_rig_destroy(r);
}

/* xf86-video-nv 2.1.17's NV4 setup binds no DMA object to its class 42 surfaces (no 184h or 188h): it writes
   CTX_VALID (400710h) = FFFFFFFFh and relies on the surfaces' reset state. NVIDIA's nv4ref.h resets BBASE to 0 and
   BLIMIT's TYPE to NULL, no limit. Its first draw is a 1024x768 GDI clear at 32 bpp, 4096 bytes a row. */
static void
test_2d_unbound_surfaces(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    CHECK(rd(r, 0x400684) & 0x80000000u, "BLIMIT0 at reset %08x: TYPE_NULL", rd(r, 0x400684));
    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    wr(r, 0x2504, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    wr(r, 0x400170, 0x10010100);
    wr(r, 0x400710, 0xffffffff);
    wr(r, 0x400720, 1);
    nv4_ramht(r, 0x80000010, 0x12010);
    wr(r, NV4_PRAMIN + 0x12010, 0x01008042);
    wr(r, NV4_PRAMIN + 0x12018, 0x12001200);
    nv4_ramht(r, 0x80000016, 0x12070);
    wr(r, NV4_PRAMIN + 0x12070, 0x0101804a);
    wr(r, NV4_PRAMIN + 0x12074, 0x00000e02);
    nv4_method(r, 0, 0, 0x80000010);
    nv4_method(r, 0, 0x300, 6);
    nv4_method(r, 0, 0x304, 0x10001000);
    nv4_method(r, 0, 0x308, 0);
    nv4_method(r, 0, 0x30c, 0);
    nv4_method(r, 6, 0, 0x80000016);
    nv4_method(r, 6, 0x3fc, 0x00123456);
    nv4_method(r, 6, 0x400, 0);
    nv4_method(r, 6, 0x404, 0x04000300);
    CHECK(vram32(r, 0) == 0x00123456 && vram32(r, 767 * 4096 + 1023 * 4) == 0x00123456, "cleared %08x .. %08x",
          vram32(r, 0), vram32(r, 767 * 4096 + 1023 * 4));
    nv3_rig_destroy(r);
}

/* PBUS mirrors PCI configuration space at 1800h: XP's in-box resource manager reads the AGP capability at 1844h and
   AGP_STATUS at 1848h through it and writes AGP_COMMAND at 184Ch; reading 0 there, it ran the board without AGP. */
static void
test_card_pbus_agp_mirror(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    CHECK(rd(r, 0x1844) == 0x00100002, "AGP capability through PBUS %08x", rd(r, 0x1844));
    CHECK(rd(r, 0x1848) == 0x04000203, "AGP_STATUS through PBUS %08x", rd(r, 0x1848));
    wr(r, 0x184c, 0x1f000302);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x1f000302, "AGP_COMMAND written through PBUS %08x",
          nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_destroy(r);
}

/* 3D */

#define H_SURFACE_3D 0x1006u

static uint32_t
f32(float value)
{
    uint32_t bits;

    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/* nv4_2d_setup's channel with an object of class `id` (54h or 55h) on subchannel 1, drawing into a class 53 surface
   pair on subchannel 2: R5G6B5 colour at 0, 64x64, 128 bytes a row, no Z. */
static nv3_rig_t *
nv4_3d_setup(uint32_t id)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01000000u | id, 0);

    nv4_ramht(r, H_SURFACE_3D, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x53);
    nv4_method(r, 2, 0, H_SURFACE_3D);
    nv4_method(r, 2, 0x184, H_VRAM);
    nv4_method(r, 2, 0x188, H_VRAM);
    nv4_method(r, 2, 0x300, 0x00000103);
    nv4_method(r, 2, 0x304, 0x00400040);
    nv4_method(r, 2, 0x308, 0x00800080);
    nv4_method(r, 2, 0x30c, 0);
    nv4_method(r, 2, 0x310, 0x2000);
    nv4_method(r, 1, 0x18c, H_SURFACE_3D);
    return r;
}

/* A class 54h triangle from (8, 8) to (40, 8) and (8, 40), red, on subchannel 1 of nv4_3d_setup's channel: the
   object of class `id` with its CONTROL method at `control`, `words` words a vertex and its draw method at `draw`. */
static void
nv4_d3d_triangle(nv3_rig_t *r, uint32_t control, uint32_t words, uint32_t draw)
{
    static const float corners[3][2] = { { 8, 8 }, { 40, 8 }, { 8, 40 } };

    nv4_method(r, 1, control, 0x00100000);
    for (unsigned v = 0; v < 3; v++) {
        const uint32_t base = 0x400 + v * words * 4;
        nv4_method(r, 1, base, f32(corners[v][0]));
        nv4_method(r, 1, base + 4, f32(corners[v][1]));
        nv4_method(r, 1, base + 8, f32(0.5f));
        nv4_method(r, 1, base + 12, f32(1.0f));
        nv4_method(r, 1, base + 16, 0xffff0000);
    }
    nv4_method(r, 1, draw, 0x210);
}

/* On a host GPU the Direct3D classes' state, vertex and draw methods leave VRAM with the renderer: each one that gave
   it back waited for the GPU and copied colour and depth back (49 times slower glxgears under NVIDIA 71.86); CPU and
   scanout reads synchronize their own bytes. */
static void
test_3d_held_across_methods(void)
{
    static const struct {
        uint32_t id, control, words, draw;
    } classes[] = {
        { 0x54, 0x314, 8,  0x600 },
        { 0x55, 0x33c, 10, 0x540 }
    };

    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        nv3_rig_t *r = nv4_3d_setup(classes[c].id);

        nv3_rig_hold_drawing(r);
        nv4_d3d_triangle(r, classes[c].control, classes[c].words, classes[c].draw);
        CHECK(nv3_rig_holding(r), "class %02x: the triangle is not held", classes[c].id);
        nv4_method(r, 1, 0x400, f32(9.0f));
        CHECK(nv3_rig_holding(r), "class %02x: a vertex method gave VRAM back", classes[c].id);
        nv4_method(r, 1, classes[c].control, 0x00100000);
        CHECK(nv3_rig_holding(r), "class %02x: a state method gave VRAM back", classes[c].id);
        nv4_method(r, 1, classes[c].draw, 0x210);
        CHECK(nv3_rig_holding(r), "class %02x: a draw method gave VRAM back", classes[c].id);
        if (classes[c].id == 0x54) {
            const uint8_t *vram = nv3_rig_vram(r);
            CHECK((vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8) == 0xf800 && !nv3_rig_holding(r),
                  "a read sees %04x, held %d", vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8,
                  nv3_rig_holding(r));
        }
        nv3_rig_destroy(r);
    }
}

#define H_HELD_2D 0x1007u

/* nv4_3d_setup's channel holding a class 54h triangle, with an object of instance words word0/word1 on subchannel 3
   that draws into the class 42 surface pair (R5G6B5, SURFACE_PITCH bytes a row, at 0). */
static nv3_rig_t *
nv4_held_setup(uint32_t word0, uint32_t word1)
{
    nv3_rig_t *r = nv4_3d_setup(0x54);

    nv3_rig_hold_drawing(r);
    nv4_ramht(r, H_HELD_2D, 0x14840);
    wr(r, NV4_PRAMIN + 0x14840, word0);
    wr(r, NV4_PRAMIN + 0x14844, word1);
    nv4_method(r, 3, 0, H_HELD_2D);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    return r;
}

/* Sends `count` methods of {method, data} on subchannel 3; returns 0 when drawing was not held before them or one
   gave VRAM back, the first such method in `gave_back` (0: none was held). */
static int
nv4_held_through(nv3_rig_t *r, const uint32_t (*methods)[2], unsigned count, uint32_t *gave_back)
{
    int held = nv3_rig_holding(r);

    *gave_back = 0;
    for (unsigned i = 0; i < count; i++) {
        nv4_method(r, 3, methods[i][0], methods[i][1]);
        if (held && !nv3_rig_holding(r)) {
            *gave_back = methods[i][0];
            held = 0;
        }
    }
    return held;
}

/* XP's and the Detonators' desktops send their icons and glyphs as images from the CPU (classes 61h and 60h), a method
   a dword; on a host GPU each one that gave VRAM back waited for the GPU. They draw only through gfx3d, so none
   needs to. */
static void
test_3d_held_across_images(void)
{
    static const uint32_t image[][2] = {
        { 0x304, 0x00640002 }, { 0x308, 0x00010002 }, { 0x30c, 0x00010002 }, { 0x400, 0x00ff0000 }, { 0x404, 0x0000ff00 }
    };
    static const uint32_t indexed[][2] = { { 0x3ec, 0 }, { 0x3f4, 0x00640002 }, { 0x3f8, 0x00010004 } };
    nv3_rig_t *r = nv4_held_setup(0x01018061, 0x0e00);
    uint32_t   gave_back;

    CHECK(nv4_held_through(r, image, 5, &gave_back), "class 61: method %03x gave VRAM back", gave_back);
    CHECK(vram16_at(r, 100 * SURFACE_PITCH + 4) == 0xf800 && vram16_at(r, 100 * SURFACE_PITCH + 6) == 0x07e0,
          "image %04x %04x", vram16_at(r, 100 * SURFACE_PITCH + 4), vram16_at(r, 100 * SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
    r = nv4_held_setup(0x01018060, 0x0d00);
    CHECK(nv4_held_through(r, indexed, 3, &gave_back), "class 60: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* The TNT's drivers upload textures with the scaled image from memory (class 77h) into swizzled surfaces; its state
   methods, like its upload, need nothing back from a host GPU: the upload reads its source through the DMA engine,
   which synchronizes, and draws through gfx3d. */
static void
test_3d_held_across_scaled_images(void)
{
    static const uint32_t scaled[][2] = {
        { 0x308, 0x00640000 }, { 0x30c, 0x00100010 }, { 0x310, 0x00640000 }, { 0x314, 0x00100010 },
        { 0x318, 0x00100000 }, { 0x31c, 0x00100000 }, { 0x400, 0x00100010 }, { 0x404, 0x01010040 },
        { 0x408, 0x8000 }
    };
    nv3_rig_t *r = nv4_held_setup(0x0101c077, 0x0a00);
    uint32_t   gave_back;

    CHECK(nv4_held_through(r, scaled, sizeof(scaled) / sizeof(scaled[0]), &gave_back),
          "class 77: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* Detonator 3.68 draws its desktop's lines with class 5Ch, and triangles come through class 5Dh; both draw only
   through gfx3d, so on a host GPU none of their methods needs VRAM back. */
static void
test_3d_held_across_lines_and_triangles(void)
{
    static const uint32_t line[][2] = { { 0x304, 0x07e0 }, { 0x400, 0x00640000 }, { 0x404, 0x00640004 } };
    static const uint32_t triangle[][2] = {
        { 0x304, 0x001f }, { 0x310, 0x00700000 }, { 0x314, 0x00700008 }, { 0x318, 0x00780000 }
    };
    nv3_rig_t *r = nv4_held_setup(0x0101805c, 0x0c00);
    uint32_t   gave_back;

    CHECK(nv4_held_through(r, line, 3, &gave_back), "class 5C: method %03x gave VRAM back", gave_back);
    CHECK(vram16_at(r, 100 * SURFACE_PITCH) == 0x07e0 && vram16_at(r, 100 * SURFACE_PITCH + 6) == 0x07e0,
          "line %04x .. %04x", vram16_at(r, 100 * SURFACE_PITCH), vram16_at(r, 100 * SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
    r = nv4_held_setup(0x0101805d, 0x0c00);
    CHECK(nv4_held_through(r, triangle, 4, &gave_back), "class 5D: method %03x gave VRAM back", gave_back);
    CHECK(vram16_at(r, 0x71 * SURFACE_PITCH + 2) == 0x001f, "triangle %04x", vram16_at(r, 0x71 * SURFACE_PITCH + 2));
    nv3_rig_destroy(r);
}

/* The texture from CPU class (7Bh) takes its format method on the TNT, and NV10's draws its texels through gfx3d:
   on a host GPU none of its methods needs VRAM back. */
static void
test_3d_held_across_texture_from_cpu(void)
{
    static const uint32_t tfc[][2] = { { 0x300, 1 }, { 0x300, 4 } };
    nv3_rig_t *r = nv4_held_setup(0x0101807b, 0);
    uint32_t   gave_back;

    CHECK(nv4_held_through(r, tfc, 2, &gave_back), "class 7B: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* The surface classes set where later drawing goes and the swizzled surface of a texture upload (52h); what is
   already held drew with its own surfaces, so on a host GPU none of their methods needs VRAM back. */
static void
test_3d_held_across_surfaces(void)
{
    static const uint32_t swizzled[][2] = { { 0x184, H_VRAM }, { 0x300, 0x04040004 }, { 0x304, 0x8000 } };
    static const uint32_t surfaces[][2] = {
        { 0x184, H_VRAM }, { 0x300, 0x00000103 }, { 0x304, 0x00400040 }, { 0x308, 0x00800080 }, { 0x30c, 0x4000 }
    };
    nv3_rig_t *r = nv4_held_setup(0x52, 0);
    uint32_t   gave_back;

    CHECK(nv4_held_through(r, swizzled, 3, &gave_back), "class 52: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
    r = nv4_held_setup(0x53, 0);
    CHECK(nv4_held_through(r, surfaces, 5, &gave_back), "class 53: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* The context classes (ROP 43h, patterns 44h and 18h, chroma key 57h, beta 72h) set state later drawing combines
   with; on a host GPU none of their methods needs VRAM back. */
static void
test_3d_held_across_contexts(void)
{
    static const struct {
        uint32_t word0, word1;
        unsigned count;
        uint32_t methods[6][2];
    } contexts[] = {
        { 0x43, 0, 1, { { 0x300, 0xcc } } },
        { 0x44, 2, 6, { { 0x300, 3 }, { 0x304, 1 }, { 0x308, 0 }, { 0x30c, 1 }, { 0x310, 0x00ff0000 }, { 0x318, 0xaa55aa55 } } },
        { 0x18, 2, 3, { { 0x308, 0 }, { 0x314, 0x0000ff00 }, { 0x31c, 0x55aa55aa } } },
        { 0x57, 0, 2, { { 0x300, 1 }, { 0x304, 0x00123456 } } },
        { 0x72, 0, 1, { { 0x300, 0x7f7f7f7f } } },
    };

    for (unsigned c = 0; c < sizeof(contexts) / sizeof(contexts[0]); c++) {
        nv3_rig_t *r = nv4_held_setup(contexts[c].word0, contexts[c].word1);
        uint32_t   gave_back;

        CHECK(nv4_held_through(r, contexts[c].methods, contexts[c].count, &gave_back),
              "class %02x: method %03x gave VRAM back", contexts[c].word0, gave_back);
        nv3_rig_destroy(r);
    }
}

#define H_SYSTEM      0x1008u
#define H_IN_TRIANGLE 0x1009u
#define H_COPY_BLIT   0x100au

/* nv4_held_setup's channel with an M2MF object (class 39h) on subchannel 3, a DMA object over the first 64 KB of
   system memory and one whose bytes start at row 12 of the held triangle's surface (its notifier slot 1 under the
   triangle from x = 8), and the card a bus master. */
static nv3_rig_t *
nv4_held_m2mf_setup(void)
{
    nv3_rig_t *r = nv4_held_setup(0x39, 0);

    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    nv4_ramht(r, H_SYSTEM, 0x14880);
    wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14884, 0xffff);
    wr(r, NV4_PRAMIN + 0x14888, 3);
    nv4_ramht(r, H_IN_TRIANGLE, 0x148c0);
    wr(r, NV4_PRAMIN + 0x148c0, ((12 * 128) << 20) | 0x303d); /* VRAM, linear, from row 12 */
    wr(r, NV4_PRAMIN + 0x148c4, 0xff);
    wr(r, NV4_PRAMIN + 0x148c8, 3);
    return r;
}

/* M2MF moves bytes between VRAM and system memory through gfx3d copies, and writes its notifier itself. On a host GPU
   its methods keep VRAM with the renderer: a copy out of VRAM sees the held triangle, a copy into VRAM is what a later
   blit reads, and the notifier, written after the triangle drew under it, keeps its bytes. */
static void
test_3d_held_across_m2mf(void)
{
    const uint32_t out[][2] = {
        { 0x180, H_IN_TRIANGLE }, { 0x184, H_VRAM }, { 0x188, H_SYSTEM }, { 0x30c, 12 * 128 + 16 * 2 },
        { 0x310, 0x100 }, { 0x314, 128 }, { 0x318, 128 }, { 0x31c, 4 }, { 0x320, 1 }, { 0x324, 0x101 }
    };
    const uint32_t in[][2] = {
        { 0x180, H_IN_TRIANGLE }, { 0x184, H_SYSTEM }, { 0x188, H_VRAM }, { 0x30c, 0x200 }, { 0x310, 120 * SURFACE_PITCH },
        { 0x314, 4 }, { 0x318, SURFACE_PITCH }, { 0x31c, 4 }, { 0x320, 1 }, { 0x324, 0x101 }
    };
    nv3_rig_t *r = nv4_held_m2mf_setup();
    uint8_t   *system = nv3_rig_system(r);
    uint32_t   gave_back;

    CHECK(nv4_held_through(r, out, sizeof(out) / sizeof(out[0]), &gave_back), "class 39 out: method %03x gave VRAM back",
          gave_back);
    nv4_method(r, 3, 0x328, 0);
    CHECK((system[0x100] | system[0x101] << 8) == 0xf800 && (system[0x102] | system[0x103] << 8) == 0xf800,
          "copied out %02x%02x %02x%02x", system[0x101], system[0x100], system[0x103], system[0x102]);
    nv3_rig_destroy(r);

    r = nv4_held_m2mf_setup();
    system = nv3_rig_system(r);
    system[0x200] = system[0x202] = 0x1f;
    nv4_ramht(r, H_COPY_BLIT, 0x14900);
    wr(r, NV4_PRAMIN + 0x14900, 0x0101805f);
    nv4_method(r, 4, 0, H_COPY_BLIT);
    CHECK(nv4_held_through(r, in, sizeof(in) / sizeof(in[0]), &gave_back), "class 39 in: method %03x gave VRAM back",
          gave_back);
    nv4_method(r, 3, 0x328, 0);
    nv4_method(r, 4, 0x300, 0x00780000);
    nv4_method(r, 4, 0x304, 0x00790000);
    nv4_method(r, 4, 0x308, 0x00010002);
    CHECK(vram16_at(r, 121 * SURFACE_PITCH) == 0x001f && vram16_at(r, 121 * SURFACE_PITCH + 2) == 0x001f,
          "a blit of the bytes copied in reads %04x %04x", vram16_at(r, 121 * SURFACE_PITCH),
          vram16_at(r, 121 * SURFACE_PITCH + 2));
    CHECK(!vram16_at(r, 12 * 128 + 16 + 14), "notifier status %04x under the triangle", vram16_at(r, 12 * 128 + 16 + 14));
    nv3_rig_destroy(r);
}

/* NVIDIA 72.14 on XP keeps NFS III's menu textures in AGP memory and changes texture between draws. Each held draw
   samples the DMA texture it was drawn with. Before, the last texture fetched replaced it, which garbled the menus. */
static void
test_3d_held_dma_textures(void)
{
    static const float corners[2][3][2] = { { { 8, 8 }, { 40, 8 }, { 8, 40 } }, { { 48, 8 }, { 60, 8 }, { 48, 20 } } };
    nv3_rig_t *r = nv4_3d_setup(0x54);
    uint8_t   *system = nv3_rig_system(r);

    nv3_rig_hold_drawing(r);
    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    nv4_ramht(r, H_SYSTEM, 0x14880);
    wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14884, 0xffff);
    wr(r, NV4_PRAMIN + 0x14888, 3);
    system[0x000] = 0x1f; /* R5G6B5 blue */
    system[0x001] = 0x00;
    system[0x100] = 0xe0; /* green */
    system[0x101] = 0x07;
    nv4_method(r, 1, 0x184, H_SYSTEM);
    nv4_method(r, 1, 0x308, 0x00001501); /* DMA A, R5G6B5, one level, 1x1 */
    nv4_method(r, 1, 0x310, 1);          /* decal */
    nv4_method(r, 1, 0x314, 0x00100000);
    for (unsigned t = 0; t < 2; t++) {
        nv4_method(r, 1, 0x304, t * 0x100);
        for (unsigned v = 0; v < 3; v++) {
            const uint32_t base = 0x400 + v * 32;
            nv4_method(r, 1, base, f32(corners[t][v][0]));
            nv4_method(r, 1, base + 4, f32(corners[t][v][1]));
            nv4_method(r, 1, base + 8, f32(0.5f));
            nv4_method(r, 1, base + 12, f32(1.0f));
            nv4_method(r, 1, base + 16, 0xffff0000);
        }
        nv4_method(r, 1, 0x600, 0x210);
        CHECK(nv3_rig_holding(r), "triangle %u is not held", t);
    }
    CHECK(vram16_at(r, 12 * 128 + 12 * 2) == 0x001f && vram16_at(r, 10 * 128 + 50 * 2) == 0x07e0,
          "triangles %04x %04x", vram16_at(r, 12 * 128 + 12 * 2), vram16_at(r, 10 * 128 + 50 * 2));
    nv3_rig_destroy(r);
}

/* BLEND's texture map (bits 3-0) is Direct3D 5's TEXTUREMAPBLEND: 1 DECAL and 7 COPY take the texel's colour and
   alpha, 2 MODULATE multiplies the colours and takes the texel's alpha, 3 DECALALPHA blends the vertex colour towards
   the texel by its alpha and keeps the vertex alpha, 4 MODULATEALPHA multiplies both, 5 DECALMASK and 6 MODULATEMASK
   pick by the texel's mask bit and keep the vertex alpha, 8 ADD adds the colours and keeps the vertex alpha. Each case
   draws over grey with SRCALPHA/INVSRCALPHA blending, so the pixel shows the alpha too. 3DMark2000 draws its smoke
   puffs with DECAL, A4R4G4B4 texels fading in alpha over an opaque vertex colour: with the vertex alpha, each puff
   drew as an opaque square. The model ignores the mask: those cases use a texel with its mask bit set. */
static void
test_3d_texture_map(void)
{
    static const float corners[3][2] = { { 8, 8 }, { 40, 8 }, { 8, 40 } };
    enum { BLUE = 0xf00f, CLEAR_BLUE = 0x000f };                           /* A4R4G4B4 texels: opaque, alpha 0 */
    enum { RED_CLEAR = 0x00ff0000, RED = 0xffff0000, WHITE = 0xffffffff }; /* vertex colours */
    static const struct {
        uint32_t map;
        uint16_t texel;
        uint32_t vertex;
        uint16_t pixel; /* R5G6B5 over grey 8410h */
    } cases[] = {
        { 1, BLUE, RED_CLEAR, 0x001f }, { 1, CLEAR_BLUE, RED, 0x8410 }, /* DECAL: Ct, At */
        { 2, BLUE, WHITE, 0x001f },     { 2, CLEAR_BLUE, RED, 0x8410 }, /* MODULATE: Ct x Cv, At */
        { 3, BLUE, RED_CLEAR, 0x8410 }, { 3, CLEAR_BLUE, RED, 0xf800 }, /* DECALALPHA: Cv + (Ct - Cv) x At, Av */
        { 4, BLUE, WHITE, 0x001f },     { 4, BLUE, RED_CLEAR, 0x8410 }, /* MODULATEALPHA: Ct x Cv, At x Av */
        { 5, BLUE, RED, 0x001f },       { 5, BLUE, RED_CLEAR, 0x8410 }, /* DECALMASK, mask set: Ct, Av */
        { 6, BLUE, WHITE, 0x001f },     { 6, BLUE, RED_CLEAR, 0x8410 }, /* MODULATEMASK, mask set: Ct x Cv, Av */
        { 7, BLUE, RED_CLEAR, 0x001f }, { 7, CLEAR_BLUE, RED, 0x8410 }, /* COPY: Ct, At */
        { 8, BLUE, RED, 0xf81f },       { 8, BLUE, RED_CLEAR, 0x8410 }, /* ADD: Ct + Cv, Av */
        { 8, CLEAR_BLUE, RED, 0xf81f },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r      = nv4_3d_setup(0x54);
        uint8_t   *system = nv3_rig_system(r);
        uint8_t   *vram   = nv3_rig_vram(r);

        for (unsigned i = 0; i < 64 * 128; i += 2) {
            vram[i]     = 0x10; /* R5G6B5 grey */
            vram[i + 1] = 0x84;
        }
        nv3_rig_config_write(r, 0x04, 0x0007, 2);
        nv4_ramht(r, H_SYSTEM, 0x14880);
        wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
        wr(r, NV4_PRAMIN + 0x14884, 0xffff);
        wr(r, NV4_PRAMIN + 0x14888, 3);
        system[0] = cases[c].texel & 0xff;
        system[1] = cases[c].texel >> 8;
        nv4_method(r, 1, 0x184, H_SYSTEM);
        nv4_method(r, 1, 0x304, 0);
        nv4_method(r, 1, 0x308, 0x000014a1);                /* DMA A, A4R4G4B4, one level, 1x1 */
        nv4_method(r, 1, 0x310, 0x651001a0 | cases[c].map); /* alpha blend SRCALPHA/INVSRCALPHA */
        nv4_method(r, 1, 0x314, 0x00100000);
        for (unsigned v = 0; v < 3; v++) {
            const uint32_t base = 0x400 + v * 32;
            nv4_method(r, 1, base, f32(corners[v][0]));
            nv4_method(r, 1, base + 4, f32(corners[v][1]));
            nv4_method(r, 1, base + 8, f32(0.5f));
            nv4_method(r, 1, base + 12, f32(1.0f));
            nv4_method(r, 1, base + 16, cases[c].vertex);
        }
        nv4_method(r, 1, 0x600, 0x210);
        CHECK(vram16_at(r, 12 * 128 + 12 * 2) == cases[c].pixel, "map %u, texel %04x, vertex %08x: %04x, not %04x",
              cases[c].map, cases[c].texel, cases[c].vertex, vram16_at(r, 12 * 128 + 12 * 2), cases[c].pixel);
        nv3_rig_destroy(r);
    }
}

/* nouveau's NV04 PGRAPH init never writes PGRAPH_FIFO (400720h): it takes method access as reset leaves it,
   enabled (NVIDIA's nv4ref.h). With access off at reset its kernel channel's first method waited in CACHE1 for good,
   126 methods filled the cache, and fbcon logged a GPU lockup. */
static void
test_2d_fifo_access_at_reset(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    CHECK(rd(r, 0x400720) == 1, "PGRAPH_FIFO at reset %08x", rd(r, 0x400720));
    nv3_rig_destroy(r);
}

/* nouveau's NV04 EXA (Debian 7) creates NV1's beta class (12h) and sets BETA_1D31 (300h) to 7F800000h; refused, the
   method stayed in CACHE1 and its X server stopped there. */
static void
test_2d_beta1_class(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x00000012, 0);

    nv4_method(r, 1, 0x300, 0x7f800000);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x: BETA_1D31 waits", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* nouveau's NV04 EXA (Debian 7) binds a notifier (180h) to its pattern object (class 44h), as nouveau's class headers
   give it for the ROP and pattern classes; refused, the method stayed in CACHE1 and X hung. */
static void
test_2d_context_notify_bind(void)
{
    static const uint32_t classes[] = { 0x43, 0x44, 0x18 };

    for (unsigned c = 0; c < 3; c++) {
        nv3_rig_t *r = nv4_2d_setup(4, classes[c], 0);

        nv4_method(r, 1, 0x180, H_VRAM);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "class %02x: CACHE1 PUT %03x GET %03x: the notifier bind waits",
              classes[c], rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* NVIDIA 71.86's glReadPixels on the TNT walks the back buffer bottom-up with M2MF (class 39h): PITCH_IN FFFFFB00h,
   -1280 bytes a line. The pitch is signed. Taken as 7B00h, every line read 31488 bytes on instead of 1280 back, and
   Quake III's screenshots came out black with bands of unrelated VRAM. */
static void
test_2d_m2mf_negative_pitch(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x39, 0);
    uint8_t   *vram;

    vram = nv3_rig_vram(r);
    for (unsigned line = 0; line < 3; line++)
        for (unsigned i = 0; i < 4; i++)
            vram[0x1000 + line * 0x100 + i] = (uint8_t) (0x10 * (line + 1) + i);
    nv4_method(r, 1, 0x180, H_VRAM);
    nv4_method(r, 1, 0x184, H_VRAM);
    nv4_method(r, 1, 0x188, H_VRAM);
    nv4_method(r, 1, 0x30c, 0x1200);
    nv4_method(r, 1, 0x310, 0x2000);
    nv4_method(r, 1, 0x314, 0xffffff00);
    nv4_method(r, 1, 0x318, 0x100);
    nv4_method(r, 1, 0x31c, 4);
    nv4_method(r, 1, 0x320, 3);
    nv4_method(r, 1, 0x324, 0x101);
    nv4_method(r, 1, 0x328, 0);
    CHECK(vram32(r, 0x2000) == 0x33323130 && vram32(r, 0x2100) == 0x23222120 && vram32(r, 0x2200) == 0x13121110,
          "lines copied bottom-up %08x %08x %08x", vram32(r, 0x2000), vram32(r, 0x2100), vram32(r, 0x2200));
    nv3_rig_destroy(r);
}

#define H_NOTIFY_LINEAR 0x100bu

/* nouveau's NV04 notifier is a linear DMA object over 32 bytes of VRAM whose one PTE, 00040002h, leaves the present
   bit clear, as its pushbuffer object's does (0a7ed783a5). NOTIFY then NOP completes into it; refusing the PTE, PGRAPH
   wrote no record and held the next method for good. */
static void
test_2d_linear_notifier_pte(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101804a, 0x0c01);
    uint8_t   *vram;

    nv4_ramht(r, H_NOTIFY_LINEAR, 0x14a00);
    wr(r, NV4_PRAMIN + 0x14a00, 0x0000303d);
    wr(r, NV4_PRAMIN + 0x14a04, 0x1f);
    wr(r, NV4_PRAMIN + 0x14a08, 0x00040002);
    wr(r, NV4_PRAMIN + 0x14a0c, 0x00040002);
    vram = nv3_rig_vram(r);
    memset(vram + 0x40000, 0xff, 16);
    nv4_method(r, 1, 0x180, H_NOTIFY_LINEAR);
    nv4_method(r, 1, 0x104, 0);
    nv4_method(r, 1, 0x100, 0);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    vram = nv3_rig_vram(r);
    CHECK(!vram[0x4000e] && !vram[0x4000f], "notification status %02x%02x", vram[0x4000f], vram[0x4000e]);
    nv4_method(r, 1, 0x3fc, 0xf800);
    nv4_method(r, 1, 0x400, 0x00080000); /* x 8, y 0 */
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram16_at(r, 16) == 0xf800, "a rectangle after it %04x", vram16_at(r, 16));
    nv3_rig_destroy(r);
}

/* Display */

/* The TNT BIOS's VBE mode 107h (1280x1024, 8 bpp) sets CR25 to 15h: vertical total bit 10 (a total of 1066 lines),
   vertical retrace start bit 10 and horizontal blank end bit 6. */
static void
test_display_extended_timing(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x2d, 0x0f);
    crtc_write(r, 0x25, 0x0f);
    nv3_rig_display(r, &display);
    CHECK(display.htotal == 256 + 5 && display.hdisp == 256, "CR2D extends htotal %u and hdisp %u", display.htotal,
          display.hdisp);
    CHECK(display.vtotal == 1024 && display.dispend == 1024 && display.vsyncstart == 1024 && display.vblankstart == 1024,
          "CR25 extends the vertical timings: %u %u %u %u", display.vtotal, display.dispend, display.vsyncstart,
          display.vblankstart);
    nv3_rig_destroy(r);
}

/* NVIDIA's drivers end the horizontal blank at the line's last character, a seven-bit end with bit 6 in CR25 bit 4.
   XP's in-box 1600x1200 blanks from 199 to 269 (0x10D) in a 270-character line, CR25 bit 4 clear. On six bits the
   blank ended at 205, and the svga core drew the rest of the line as a 512-pixel left border, past its 2048-pixel
   lines: Windows' 1600-wide modes lost their right 64 pixels. VGA text's end fits six bits only. */
static void
test_display_long_horizontal_blank(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x00, 0x5f); /* mode 3 */
    crtc_write(r, 0x02, 0x55);
    crtc_write(r, 0x03, 0x81);
    crtc_write(r, 0x05, 0xbf);
    nv3_rig_display(r, &display);
    CHECK(display.hblank_start == 0x55 && display.hblank_end == 0x21 && display.hblank_bits == 6,
          "VGA blank %x to %x on %u bits", display.hblank_start, display.hblank_end, display.hblank_bits);
    crtc_write(r, 0x28, 0x02);
    crtc_write(r, 0x2d, 0x11);
    crtc_write(r, 0x25, 0x0f);
    crtc_write(r, 0x00, 0x09);
    crtc_write(r, 0x01, 0xc7);
    crtc_write(r, 0x02, 0xc7);
    crtc_write(r, 0x03, 0x8d);
    crtc_write(r, 0x05, 0x09);
    nv3_rig_display(r, &display);
    CHECK(display.htotal == 270 && display.hblank_start == 0xc7 && display.hblank_end == 0x0d &&
              display.hblank_bits == 7,
          "1600x1200 blank %x to %x on %u bits, htotal %u", display.hblank_start, display.hblank_end,
          display.hblank_bits, display.htotal);
    nv3_rig_destroy(r);
}

/* The TNT BIOS's display start (C000:048Eh) puts start address bits 16-20 in CR19 bits 0-4 and bit 21 in CR2D
   bit 5, next to the offset's bits 8-10 in CR19 bits 5-7. */
static void
test_display_start_and_offset(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x19, 0xa5);
    crtc_write(r, 0x2d, 0x20);
    nv3_rig_display(r, &display);
    CHECK(display.start_high == 0x250000, "start %08x", display.start_high);
    CHECK(display.offset_high == 0x500, "offset %08x", display.offset_high);
    nv3_rig_destroy(r);
}

/* NVIDIA's drivers (Detonator 71.84 for Win9x, XP's 5.6.7.3 and 72.14) and nouveau write PCRTC_CONFIG = 2 on the
   TNT, then PCRTC_START: 71.84 puts its desktop at 97000h after DirectDraw's page-flipping test and scans it out from
   there. nouveau's NV04 define for the same latch is 4. */
static void
test_display_pcrtc_config(void)
{
    static const uint32_t configs[] = { 1, 2, 4 };

    for (unsigned i = 0; i < 3; i++) {
        nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
        nv3_rig_display_t display;

        wr(r, 0x600804, configs[i]);
        wr(r, 0x600800, 0x97000);
        nv3_rig_display(r, &display);
        CHECK(display.start == 0x97000 / 4, "PCRTC_CONFIG %u: scanout from %08x", configs[i], display.start * 4);
        CHECK(rd(r, 0x600804) == configs[i], "PCRTC_CONFIG reads %08x", rd(r, 0x600804));
        nv3_rig_destroy(r);
    }
}

/* The TNT BIOS's write pixel (INT 10h 0Ch) in VBE mode 104h (1024x768, 4 bpp planar) sets CR1D-1E to 2 from line
   512, 64 KB into each plane, as the RIVA 128's does: the banks count 32 KB of plane address in planar modes too. */
static void
test_display_planar_banks(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    nv3_rig_out(r, 0x3c4, 4);
    nv3_rig_out(r, 0x3c5, 0x06); /* chain 4 off */
    crtc_write(r, 0x1d, 2);
    crtc_write(r, 0x1e, 3);
    nv3_rig_display(r, &display);
    CHECK(display.write_bank == 0x10000 && display.read_bank == 0x18000, "planar banks at %x and %x",
          display.write_bank, display.read_bank);
    nv3_rig_out(r, 0x3c4, 4);
    nv3_rig_out(r, 0x3c5, 0x0e); /* chain 4 */
    crtc_write(r, 0x1d, 1);
    nv3_rig_display(r, &display);
    CHECK(display.write_bank == 0x8000, "chained bank at %x", display.write_bank);
    nv3_rig_destroy(r);
}

/* NVIDIA's nv4ref.h: PRAMDAC_GENERAL_CONTROL bit 20 picks an 8-bit DAC and bit 12 RGB565 for 16-bit scanout. The TNT
   BIOS writes 00101100h for its 16-bit VBE modes, 00100100h for 32-bit ones and 00000110h for 8-bit ones;
   Detonator 3.68 loads an 8-bit palette for its 8-bit desktop. */
static void
test_display_general_control(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    wr(r, 0x680600, 0x00101100);
    crtc_write(r, 0x28, 2);
    nv3_rig_display(r, &display);
    CHECK(display.dac8 && display.rgb565, "16-bit VBE mode: DAC 8 %d, RGB565 %d", display.dac8, display.rgb565);
    CHECK(rd(r, 0x680600) == 0x00101100, "GENERAL_CONTROL reads %08x", rd(r, 0x680600));
    wr(r, 0x680600, 0x00000110);
    nv3_rig_display(r, &display);
    CHECK(!display.dac8 && !display.rgb565, "8-bit VBE mode: DAC 8 %d, RGB565 %d", display.dac8, display.rgb565);
    nv3_rig_destroy(r);
}

static unsigned
ar13_read(nv3_rig_t *r)
{
    nv3_rig_in(r, 0x3da);
    nv3_rig_out(r, 0x3c0, 0x33);
    const unsigned value = nv3_rig_in(r, 0x3c1);
    nv3_rig_in(r, 0x3da);
    return value;
}

static void
ar13_write(nv3_rig_t *r, uint8_t value)
{
    nv3_rig_in(r, 0x3da);
    nv3_rig_out(r, 0x3c0, 0x33);
    nv3_rig_out(r, 0x3c0, value);
}

/* NVIDIA's Linux 71.86 leaves AR13 at 8 from text mode in its 32 bpp mode. The svga core's 32 bpp renderer panned by
   3 pixels into a left border of 0 and wrote before its line buffer (ASan). Extended scanout (CR28 bits 1:0 set) does
   not pan by AR13; VGA scanout does, and AR13 reads back what was written. */
static void
test_display_extended_pel_panning(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    ar13_write(r, 8);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 8, "VGA scanout pans by %u", display.pel_panning);
    crtc_write(r, 0x28, 3);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 0, "32 bpp scanout pans by %u", display.pel_panning);
    CHECK(ar13_read(r) == 8, "AR13 reads %02x", ar13_read(r));
    ar13_write(r, 4);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 0 && ar13_read(r) == 4, "AR13 4 at 32 bpp: pans by %u, reads %02x",
          display.pel_panning, ar13_read(r));
    crtc_write(r, 0x28, 0);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 4, "VGA scanout again pans by %u", display.pel_panning);
    nv3_rig_destroy(r);
}

/* nouveau's DPMS writes CR1A bits 7:6, the sync disables: 80h standby (no horizontal sync), 40h suspend (no vertical
   sync), C0h off; for every state but on it also sets SR01 bit 5 (screen off), and for off clears CR17 bit 7. The
   640x480x16 mode's timings stay. Any sync off puts the svga core in its DPMS state (a black frame), and a screen that
   is off keeps the mode's width. Before, the core kept the last picture as the CRTC stopped, and with the screen off
   took the width in character clocks: 80 pixels, a size its DPMS state then kept. */
static void
test_display_dpms(void)
{
    static const struct {
        uint8_t sr01, cr17, cr1a;
    } states[] = { { 0x01, 0xc3, 0x04 }, { 0x21, 0xc3, 0x84 }, { 0x21, 0xc3, 0x44 }, { 0x21, 0x43, 0xc4 } };
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x01, 0x4f);
    crtc_write(r, 0x28, 0x02);
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        nv3_rig_out(r, 0x3c4, 1);
        nv3_rig_out(r, 0x3c5, states[i].sr01);
        crtc_write(r, 0x17, states[i].cr17);
        crtc_write(r, 0x1a, states[i].cr1a);
        nv3_rig_display(r, &display);
        CHECK(display.dpms == (i != 0) && display.width == 640, "SR01 %02x CR17 %02x CR1A %02x: DPMS %d, %u pixels",
              states[i].sr01, states[i].cr17, states[i].cr1a, display.dpms, display.width);
    }
    nv3_rig_destroy(r);
}

/* Detonator 6.50 for Windows 2000 leaves CR17 at A3h (word mode) in its 1024x768x32 mode, where 72.14 writes E3h;
   both show their desktops on a TNT, so extended scanout reads video memory linearly whatever CR17 and CR14 say.
   Before, the svga core applied word-mode addressing to it: two side-by-side copies of the desktop, lines doubled. */
static void
test_display_extended_linear(void)
{
    nv3_rig_t        *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x17, 0xa3);
    nv3_rig_display(r, &display);
    CHECK(!display.linear, "VGA scanout with CR17 A3h addresses linearly");
    crtc_write(r, 0x28, 0x03);
    nv3_rig_display(r, &display);
    CHECK(display.linear, "32 bpp scanout with CR17 A3h does not address linearly");
    nv3_rig_destroy(r);
}

typedef struct {
    const char *name;
    void (*run)(void);
} test_t;

static const test_t card_tests[] = {
    { "BIOS memory config", test_card_bios_memory_config },
    { "PMC_BOOT_0",         test_card_boot_0             },
    { "software interrupt", test_card_software_interrupt },
    { "reset",              test_card_reset              },
    { "PBUS AGP mirror",    test_card_pbus_agp_mirror    },
    { "AGP",                test_card_agp                },
    { NULL,                 NULL                         }
};

static const test_t pfifo_tests[] = {
    { "PIO channel DMA_CTL valid", test_pfifo_pio_channel_dma_ctl_valid },
    { "linear pushbuffer PTE",     test_pfifo_linear_pushbuffer_pte     },
    { NULL,                        NULL                                 }
};

static const test_t twod_tests[] = {
    { "IFC X8R8G8B8 into 32 bits", test_2d_ifc_xrgb_into_32_bit },
    { "blit 32 bits",              test_2d_blit_32_bit          },
    { "GDI mono 32 bits",          test_2d_gdi_mono_32_bit      },
    { "line",                      test_2d_line                 },
    { "IFC A8R8G8B8 into A8R8G8B8", test_2d_ifc_argb_into_argb  },
    { "GDI rectangle into Y32",    test_2d_gdi_rect_y32         },
    { "indexed A8R8G8B8 palette into R5G6B5", test_2d_indexed_argb_palette_into_565 },
    { "GDI pattern ROP 32 bits",   test_2d_gdi_pattern_rop_32_bit  },
    { "blit pattern ROP 32 bits",  test_2d_blit_pattern_rop_32_bit },
    { "NV1 pattern (class 18)",    test_2d_nv1_pattern             },
    { "line into Y8",              test_2d_line_y8                 },
    { "unbound surfaces",          test_2d_unbound_surfaces        },
    { "linear notifier PTE",       test_2d_linear_notifier_pte     },
    { "FIFO access at reset",      test_2d_fifo_access_at_reset    },
    { "beta1 class (12h)",         test_2d_beta1_class             },
    { "context notifier binds",    test_2d_context_notify_bind     },
    { "M2MF negative pitch",       test_2d_m2mf_negative_pitch     },
    { NULL,                        NULL                         }
};

static const test_t threed_tests[] = {
    { "held across methods", test_3d_held_across_methods },
    { "held across images",  test_3d_held_across_images  },
    { "held across scaled images", test_3d_held_across_scaled_images },
    { "held across lines and triangles", test_3d_held_across_lines_and_triangles },
    { "held across texture from CPU", test_3d_held_across_texture_from_cpu },
    { "held across surfaces", test_3d_held_across_surfaces },
    { "held across contexts", test_3d_held_across_contexts },
    { "held across M2MF", test_3d_held_across_m2mf },
    { "held DMA textures", test_3d_held_dma_textures },
    { "texture map", test_3d_texture_map },
    { NULL,                  NULL                        }
};

static const test_t display_tests[] = {
    { "extended timing",  test_display_extended_timing  },
    { "start and offset", test_display_start_and_offset },
    { "planar banks",     test_display_planar_banks     },
    { "general control",  test_display_general_control  },
    { "extended pel panning", test_display_extended_pel_panning },
    { "PCRTC config",     test_display_pcrtc_config     },
    { "long horizontal blank", test_display_long_horizontal_blank },
    { "DPMS",             test_display_dpms             },
    { "extended linear",  test_display_extended_linear  },
    { NULL,               NULL                          }
};

static const struct {
    const char   *name;
    const test_t *tests;
} groups[] = {
    { "card",    card_tests    },
    { "pfifo",   pfifo_tests   },
    { "2d",      twod_tests    },
    { "3d",      threed_tests  },
    { "display", display_tests }
};

/* nv4_tests [group] */
int
main(int argc, char **argv)
{
    int ran = 0;

    for (size_t g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
        if (argc > 1 && strcmp(argv[1], groups[g].name))
            continue;
        for (const test_t *t = groups[g].tests; t->name; t++) {
            const int before = failures;
            t->run();
            printf("%s %s: %s\n", groups[g].name, t->name, failures == before ? "ok" : "FAILED");
            ran++;
        }
    }
    if (!ran) {
        fprintf(stderr, "no group %s\n", argc > 1 ? argv[1] : "");
        return 2;
    }
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
