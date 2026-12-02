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
 *          Run with a group name (display) for one group, or without for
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

typedef struct {
    const char *name;
    void (*run)(void);
} test_t;

static const test_t display_tests[] = {
    { "extended timing",  test_display_extended_timing  },
    { "start and offset", test_display_start_and_offset },
    { NULL,               NULL                          }
};

static const struct {
    const char   *name;
    const test_t *tests;
} groups[] = {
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
