/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ATI VGA core ports (vid_ati_vga.c): the mono and colour
 *          port swap, CRTC registers past the last, the protect bit, what
 *          a CRTC change redoes, and the legacy decode; the fast write
 *          test and the paged A0000h window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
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

/* The I/O handler table: how many handlers each port has. */
static int handlers[0x10000];

void
io_sethandler(uint16_t base, uint16_t size, uint8_t (*inb)(uint16_t, void *), uint16_t (*inw)(uint16_t, void *),
              uint32_t (*inl)(uint16_t, void *), void (*outb)(uint16_t, uint8_t, void *),
              void (*outw)(uint16_t, uint16_t, void *), void (*outl)(uint16_t, uint32_t, void *), void *priv)
{
    (void) inb, (void) inw, (void) inl, (void) outb, (void) outw, (void) outl, (void) priv;
    for (uint32_t p = base; p < (uint32_t) base + size; p++)
        handlers[p]++;
}

void
io_removehandler(uint16_t base, uint16_t size, uint8_t (*inb)(uint16_t, void *), uint16_t (*inw)(uint16_t, void *),
                 uint32_t (*inl)(uint16_t, void *), void (*outb)(uint16_t, uint8_t, void *),
                 void (*outw)(uint16_t, uint16_t, void *), void (*outl)(uint16_t, uint32_t, void *), void *priv)
{
    (void) inb, (void) inw, (void) inl, (void) outb, (void) outw, (void) outl, (void) priv;
    for (uint32_t p = base; p < (uint32_t) base + size; p++)
        handlers[p] -= handlers[p] > 0;
}

static uint8_t
vga_in(uint16_t addr, void *priv)
{
    (void) addr, (void) priv;
    return 0;
}

static void
vga_out(uint16_t addr, uint8_t val, void *priv)
{
    (void) addr, (void) val, (void) priv;
}

void
svga_recalctimings(svga_t *svga)
{
    (void) svga;
    recalcs++;
}

/* The core's linear path: the last access, and the bytes it reaches. */
static uint8_t  vram[0x100000];
static uint32_t last_addr;
static unsigned last_size;

static uint32_t
vram_get(uint32_t addr, unsigned size)
{
    uint32_t v = 0;

    last_addr = addr;
    last_size = size;
    for (unsigned i = 0; i < size; i++)
        v |= (uint32_t) vram[(addr + i) % sizeof(vram)] << (i * 8);
    return v;
}

static void
vram_put(uint32_t addr, uint32_t val, unsigned size)
{
    last_addr = addr;
    last_size = size;
    for (unsigned i = 0; i < size; i++)
        vram[(addr + i) % sizeof(vram)] = (uint8_t) (val >> (i * 8));
}

uint8_t
svga_read_linear(uint32_t addr, void *priv)
{
    (void) priv;
    return (uint8_t) vram_get(addr, 1);
}

uint16_t
svga_readw_linear(uint32_t addr, void *priv)
{
    (void) priv;
    return (uint16_t) vram_get(addr, 2);
}

uint32_t
svga_readl_linear(uint32_t addr, void *priv)
{
    (void) priv;
    return vram_get(addr, 4);
}

void
svga_write_linear(uint32_t addr, uint8_t val, void *priv)
{
    (void) priv;
    vram_put(addr, val, 1);
}

void
svga_writew_linear(uint32_t addr, uint16_t val, void *priv)
{
    (void) priv;
    vram_put(addr, val, 2);
}

void
svga_writel_linear(uint32_t addr, uint32_t val, void *priv)
{
    (void) priv;
    vram_put(addr, val, 4);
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

/* The decode: 3C0-3DF, the mono block too while MISC selects it, and
   nothing while off, whatever the svga core installed on a MISC write. */
static void
decode_tests(void)
{
    fresh();
    ati_vga_decode(&svga, 1, vga_in, vga_out, NULL);
    CHECK(handlers[0x3c0] == 1 && handlers[0x3df] == 1 && !handlers[0x3b4] && !handlers[0x3e0]);
    svga.miscout = 0;
    ati_vga_decode(&svga, 1, vga_in, vga_out, NULL);
    CHECK(handlers[0x3c0] == 1 && handlers[0x3a0] == 1 && handlers[0x3bf] == 1);
    /* The svga core's own MISC write: the mono block again. */
    io_removehandler(0x03a0, 0x0020, vga_in, NULL, NULL, vga_out, NULL, NULL, NULL);
    io_sethandler(0x03a0, 0x0020, vga_in, NULL, NULL, vga_out, NULL, NULL, NULL);
    ati_vga_decode(&svga, 1, vga_in, vga_out, NULL);
    CHECK(handlers[0x3a0] == 1 && handlers[0x3c0] == 1);
    ati_vga_decode(&svga, 0, vga_in, vga_out, NULL);
    CHECK(!handlers[0x3a0] && !handlers[0x3b4] && !handlers[0x3c0] && !handlers[0x3df]);
}

/* The fast write test, as the core works it out: an identity graphics
   controller and packed addressing, chain 4 packed or framebuffer only. */
static void
fast_write_tests(void)
{
    fresh();
    svga.gdcreg[8] = 0xff;
    svga.chain4    = 0x08;
    ati_vga_fast_write(&svga);
    CHECK(!svga.fast);
    svga.packed_chain4 = 1;
    ati_vga_fast_write(&svga);
    CHECK(svga.fast);
    svga.gdcreg[3] = 0x08;
    ati_vga_fast_write(&svga);
    CHECK(!svga.fast);
    svga.gdcreg[3] = 0;
    svga.chain4    = 0;
    ati_vga_fast_write(&svga);
    CHECK(!svga.fast);
    svga.fb_only = 1;
    ati_vga_fast_write(&svga);
    CHECK(svga.fast);
}

/* The chip's hooks: what each saw. */
static uint32_t hook_addr;
static unsigned hook_size;
static int      hook_write;
static unsigned hook_calls;
static unsigned stores;
static unsigned hook_order; /* the core's access was made after the hook */

static void
window_access(void *priv, uint32_t addr, unsigned size, int write)
{
    (void) priv;
    hook_addr  = addr;
    hook_size  = size;
    hook_write = write;
    hook_calls++;
    last_addr = 0xffffffff;
}

static void
window_written(void *priv)
{
    (void) priv;
    hook_order = last_addr != 0xffffffff;
    stores++;
}

/* The window's halves: unpaged, their own 0 and 8000h; paged, each
   select's field times the unit, writes and reads apart. Each access
   reaches the core at its paged address after the access hook, and each
   store calls the written hook after it, when the chip has one. */
static void
window_tests(void)
{
    ati_vga_window_t win;

    fresh();
    memset(vram, 0, sizeof(vram));
    ati_vga_window_init(&win, &svga, window_access, window_written, &win);
    CHECK(!win.paged && !win.bank_w[0] && win.bank_w[1] == 0x8000 && !win.bank_r[0] && win.bank_r[1] == 0x8000);
    ati_vga_window_writeb(0xa8010, 0x5a, &win);
    CHECK(vram[0x8010] == 0x5a && hook_addr == 0x8010 && hook_size == 1 && hook_write && stores == 1);
    CHECK(hook_order);

    ati_vga_window_page(&win, 1, 0x04050302, 0x00090008, 0x3ff, 0x2000);
    CHECK(win.paged && win.bank_w[0] == 0x302 * 0x2000 && win.bank_w[1] == 0x5 * 0x2000);
    CHECK(win.bank_r[0] == 0x8 * 0x2000 && win.bank_r[1] == 0x9 * 0x2000);
    ati_vga_window_writel(0xa0010, 0x12345678, &win);
    CHECK(last_addr == 0x302 * 0x2000 + 0x10 && last_size == 4 && hook_size == 4 && hook_write && stores == 2);
    ati_vga_window_writew(0xa8020, 0x9abc, &win);
    CHECK(last_addr == 0x5 * 0x2000 + 0x20 && last_size == 2 && stores == 3);
    vram[0x8 * 0x2000 + 0x30] = 0x11;
    vram[0x9 * 0x2000 + 0x40] = 0x22;
    vram[0x9 * 0x2000 + 0x41] = 0x33;
    CHECK(ati_vga_window_readb(0xa0030, &win) == 0x11 && hook_addr == 0x8 * 0x2000 + 0x30 && !hook_write);
    CHECK(ati_vga_window_readw(0xa8040, &win) == 0x3322 && hook_size == 2);
    CHECK(ati_vga_window_readl(0xa8040, &win) == 0x3322 && hook_size == 4 && stores == 3);

    /* A 128 KB window's B0000h segment takes the halves again. */
    ati_vga_window_writeb(0xb8001, 0x66, &win);
    CHECK(last_addr == 0x5 * 0x2000 + 1);

    /* Paging off, and no written hook. */
    ati_vga_window_page(&win, 0, 0x04050302, 0x00090008, 0x3ff, 0x2000);
    win.written = NULL;
    ati_vga_window_writeb(0xa0003, 0x77, &win);
    CHECK(!win.paged && vram[3] == 0x77 && hook_calls == 8 && stores == 4);
}

int
main(void)
{
    port_tests();
    crtc_tests();
    decode_tests();
    fast_write_tests();
    window_tests();
    printf("ATI VGA ports and window: %u failures\n", failures);
    return failures != 0;
}
