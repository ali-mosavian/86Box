/* The ATI VGA core ports (vid_ati_vga.c): the mono and colour port
   swap, CRTC registers past the last, the protect bit, and what a CRTC
   change redoes. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "../../../src/video/ati/vid_ati.h"

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

static unsigned recalcs;

void
svga_recalctimings(svga_t *svga)
{
    (void) svga;
    recalcs++;
}

static svga_t    svga;
static monitor_t monitor;

static void
fresh(void)
{
    memset(&svga, 0, sizeof(svga));
    monitor.mon_changeframecount = 2;
    svga.monitor                 = &monitor;
    svga.miscout                 = 1;
    recalcs                      = 0;
}

static void
crtc(uint8_t reg, uint8_t val)
{
    svga.crtcreg = reg;
    ati_vga_crtc_write(&svga, val, 0x20);
}

static void
port_tests(void)
{
    fresh();
    CHECK(ati_vga_port(&svga, 0x3d4) == 0x3d4 && ati_vga_port(&svga, 0x3b4) == 0x3b4);
    svga.miscout = 0;
    CHECK(ati_vga_port(&svga, 0x3d4) == 0x3b4 && ati_vga_port(&svga, 0x3ba) == 0x3da);
    CHECK(ati_vga_port(&svga, 0x3c0) == 0x3c0 && ati_vga_port(&svga, 0x3cf) == 0x3cf);
}

static void
crtc_tests(void)
{
    fresh();
    /* Past the last register nothing answers. */
    crtc(0x21, 0x55);
    CHECK(svga.crtc[0x21] == 0 && ati_vga_crtc_read(&svga, 0x20) == 0xff);
    crtc(0x20, 0x55);
    CHECK(ati_vga_crtc_read(&svga, 0x20) == 0x55 && recalcs == 1);
    recalcs = 0;

    /* A change redoes the timings; the same value or the cursor
       registers do not. */
    crtc(0x01, 0x4f);
    CHECK(recalcs == 1 && svga.fullchange == 2);
    crtc(0x01, 0x4f);
    crtc(0x0e, 0x12);
    crtc(0x10, 0x34);
    CHECK(recalcs == 1);

    /* The start address moves the latch, with the byte pan of CRTC 8. */
    svga.crtc[8] = 0x40;
    crtc(0x0c, 0x12);
    crtc(0x0d, 0x34);
    CHECK(recalcs == 1 && svga.fullchange == 3 && svga.memaddr_latch == 0x1236);

    /* Protected: CRTC 0-6 keep their values, 7 only its line compare
       bit. */
    crtc(0x11, 0x80);
    recalcs = 0;
    crtc(0x03, 0xff);
    CHECK(svga.crtc[3] == 0 && recalcs == 0);
    svga.crtc[7] = 0x01;
    crtc(0x07, 0xff);
    CHECK(svga.crtc[7] == 0x11 && recalcs == 1);
    crtc(0x12, 0xdf);
    CHECK(svga.crtc[0x12] == 0xdf && recalcs == 2);
}

int
main(void)
{
    port_tests();
    crtc_tests();
    printf("ATI VGA ports: %u failures\n", failures);
    return failures != 0;
}
