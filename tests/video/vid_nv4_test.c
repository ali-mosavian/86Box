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
 *          Run with a group name (card, pfifo, display) for one group, or without for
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
   66 MHz bit follows strap bit 0, and CAP_PTR names an AGP 1.0 capability at 44h, the last in the list, with RQ 4.
   NVIDIA's drivers take the bus type from strap bit 5, and riva_hw.c the memory width from bit 4. */
static void
test_card_agp(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_TNT, 0, 0);

    const uint32_t straps = rd(r, PEXTDEV_STRAPS);
    CHECK(straps & 0x20, "AGP strap: %08x", straps);
    CHECK(straps & 0x10, "128-bit memory strap: %08x", straps);
    CHECK(nv3_rig_config_read(r, 0x06, 2) == 0x0230, "STATUS %04x", nv3_rig_config_read(r, 0x06, 2));
    CHECK(nv3_rig_config_read(r, 0x34, 1) == 0x44, "capability pointer %02x", nv3_rig_config_read(r, 0x34, 1));
    CHECK(nv3_rig_config_read(r, 0x44, 4) == 0x00100002, "AGP 1.0, last in the list: %08x",
          nv3_rig_config_read(r, 0x44, 4));
    CHECK(nv3_rig_config_read(r, 0x48, 4) == 0x04000203, "AGP_STATUS %08x", nv3_rig_config_read(r, 0x48, 4));
    nv3_rig_config_write(r, 0x4c, 0x04000302, 4);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x04000302, "AGP_COMMAND %08x", nv3_rig_config_read(r, 0x4c, 4));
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
    CHECK(display.htotal == 256 && display.hdisp == 256, "CR2D extends htotal %u and hdisp %u", display.htotal,
          display.hdisp);
    CHECK(display.vtotal == 1024 && display.dispend == 1024 && display.vsyncstart == 1024 && display.vblankstart == 1024,
          "CR25 extends the vertical timings: %u %u %u %u", display.vtotal, display.dispend, display.vsyncstart,
          display.vblankstart);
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

typedef struct {
    const char *name;
    void (*run)(void);
} test_t;

static const test_t card_tests[] = {
    { "BIOS memory config", test_card_bios_memory_config },
    { "AGP",                test_card_agp                },
    { NULL,                 NULL                         }
};

static const test_t pfifo_tests[] = {
    { "PIO channel DMA_CTL valid", test_pfifo_pio_channel_dma_ctl_valid },
    { NULL,                        NULL                                 }
};

static const test_t display_tests[] = {
    { "extended timing",  test_display_extended_timing  },
    { "start and offset", test_display_start_and_offset },
    { "planar banks",     test_display_planar_banks     },
    { NULL,               NULL                          }
};

static const struct {
    const char   *name;
    const test_t *tests;
} groups[] = {
    { "card",    card_tests    },
    { "pfifo",   pfifo_tests   },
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
