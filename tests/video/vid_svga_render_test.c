/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Unit tests for the svga renderers (vid_svga_render.c) drawing
 *          a line that starts left of its buffer: a VGA pel pan with no
 *          left overscan sets x_add = -scrollcache, and the first line's
 *          first pixels land in the guard band create_bitmap keeps before
 *          line 0 (BITMAP_GUARD). A bitmap made without a band (guard 0)
 *          must not be written before its first line.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/mem.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>

monitor_t monitors[MONITORS_NUM];
int       monitor_index_global;

#define WIDTH    1024
#define BEFORE   32 /* sentinel pixels before the band */
#define SENTINEL 0x5a5a5a5au

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static uint32_t  store[BEFORE + BITMAP_GUARD + 2 * WIDTH];
static uint8_t   vram[1 << 16];
static uint8_t   changed[32];
static svga_t    svga;
static bitmap_t  bitmap;
static monitor_t monitor;

/* A 640-wide line at buffer line 0, panned `pan` pixels: x_add = -pan, the svga core's x_add with no left overscan.
   `guard` is the band the bitmap has, as create_bitmap gives one (BITMAP_GUARD) or a bitmap made elsewhere (0). */
static void
setup(int bpp, int pan, int guard)
{
    for (unsigned i = 0; i < sizeof(store) / sizeof(store[0]); i++)
        store[i] = SENTINEL;
    for (unsigned i = 0; i < sizeof(vram); i++)
        vram[i] = (uint8_t) (i * 37 + (i >> 8) * 101);
    memset(&svga, 0, sizeof(svga));
    memset(&bitmap, 0, sizeof(bitmap));
    bitmap.w               = WIDTH;
    bitmap.h               = 2;
    bitmap.dat             = &store[BEFORE + BITMAP_GUARD];
    bitmap.line[0]         = bitmap.dat;
    bitmap.line[1]         = bitmap.dat + WIDTH;
    bitmap.guard           = guard;
    monitor.target_buffer  = &bitmap;
    svga.monitor           = &monitor;
    svga.vram              = vram;
    svga.changedvram       = changed;
    svga.vram_display_mask = sizeof(vram) - 1;
    svga.fullchange        = 1;
    svga.force_old_addr    = 1; /* linear addresses, no remap */
    svga.map8              = svga.pallook;
    for (unsigned i = 0; i < 256; i++)
        svga.pallook[i] = 0x10000u * i + 0x100u * (255 - i) + (i ^ 0x5a);
    svga.dac_mask       = 0xff;
    svga.plane_mask     = 0x0f;
    svga.bpp            = bpp;
    svga.hdisp          = 640;
    svga.scrollcache    = pan;
    svga.x_add          = -pan;
    svga.crtc[0x17]     = 0xe3;
    svga.crtc[0x14]     = 0x40;
    svga.gdcreg[5]      = 0x40;
    svga.attrregs[0x10] = 0x41;
    svga.seqregs[1]     = 0x01;
}

/* The band's pixels the line did not reach, and the sentinels before it, are as they were. */
static int
untouched_before(int first)
{
    for (int i = 0; i < BEFORE + BITMAP_GUARD + first; i++)
        if (store[i] != SENTINEL)
            return 0;
    return 1;
}

static void
test_8bpp(void)
{
    setup(8, 3, BITMAP_GUARD);
    svga_render_8bpp_highres(&svga);
    unsigned wrong = 0, first = 0;
    for (int x = -3; x < 640; x++)
        if (bitmap.line[0][x] != svga.pallook[vram[x + 3]] && !wrong++)
            first = (unsigned) (x + 3);
    CHECK(!wrong, "8 bpp, pan 3: %u of 643 pixels not drawn as panned, the first at %u", wrong, first);
    CHECK(untouched_before(-3), "8 bpp, pan 3: written before the pan's 3 pixels");
}

static void
test_32bpp(void)
{
    setup(32, 5, BITMAP_GUARD);
    svga_render_32bpp_highres(&svga);
    unsigned wrong = 0, first = 0;
    for (int x = -5; x < 640; x++)
        if (bitmap.line[0][x] != (*(const uint32_t *) &vram[4 * (x + 5)] & 0xffffff) && !wrong++)
            first = (unsigned) (x + 5);
    CHECK(!wrong, "32 bpp, pan 5: %u of 645 pixels not drawn as panned, the first at %u", wrong, first);
    CHECK(untouched_before(-5), "32 bpp, pan 5: written before the pan's 5 pixels");
}

/* A bitmap made without a band: the 8 bpp renderer keeps out of the memory before its first line, as before. */
static void
test_8bpp_no_band(void)
{
    setup(8, 3, 0);
    svga_render_8bpp_highres(&svga);
    CHECK(untouched_before(0), "8 bpp, pan 3, no band: written before line 0");
}

static const struct {
    const char *name;
    void (*run)(void);
} tests[] = {
    { "8 bpp line 0 left of its buffer",  test_8bpp         },
    { "32 bpp line 0 left of its buffer", test_32bpp        },
    { "8 bpp line 0 without a band",      test_8bpp_no_band },
};

int
main(int argc, char **argv)
{
    for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        if (argc > 1 && strcmp(argv[1], tests[i].name))
            continue;
        const int before = failures;
        tests[i].run();
        printf("%s: %s\n", tests[i].name, failures == before ? "ok" : "FAILED");
    }
    return failures ? 1 : 0;
}
