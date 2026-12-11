/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A bus master descriptor's move, which the Rage Pro and the
 *          Rage 128 share (vid_ati_bm.c): both directions, the source's
 *          byte offset, the frame buffer offset held, a run wrapping past
 *          the end of video memory, moves longer than a bounce buffer,
 *          the end of system memory, and what the chip is told and the
 *          display marked.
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

/* System memory: 64K from 0, and the last 64K below 4 GB. */
#define HIGH 0xffff0000u

static uint8_t low[0x10000];
static uint8_t high[0x10000];
static uint8_t vram[0x10000];
static uint8_t marks[16];

static uint8_t *
sys_at(uint32_t addr)
{
    if (addr < sizeof(low))
        return &low[addr];
    if (addr >= HIGH)
        return &high[addr - HIGH];
    return NULL;
}

void
dma_bm_read(uint32_t addr, uint8_t *buf, uint32_t len, int width)
{
    (void) width;
    for (uint32_t i = 0; i < len; i++) {
        const uint8_t *at = sys_at(addr + i);

        CHECK(at && ((addr + i) >= addr));
        buf[i] = at ? *at : 0;
    }
}

void
dma_bm_write(uint32_t addr, const uint8_t *buf, uint32_t len, int width)
{
    (void) width;
    for (uint32_t i = 0; i < len; i++) {
        uint8_t *at = sys_at(addr + i);

        CHECK(at && ((addr + i) >= addr));
        if (at)
            *at = buf[i];
    }
}

/* What the chip is told: each access and each write, in order. */
static struct {
    char     what;
    uint32_t addr;
    uint32_t size;
} told[16];
static int tells;
static int reads;

static void
tell(char what, uint32_t addr, uint32_t size)
{
    if (tells < 16) {
        told[tells].what = what;
        told[tells].addr = addr;
        told[tells].size = size;
    }
    tells++;
}

static void
on_access(void *priv, uint32_t addr, uint32_t size)
{
    (void) priv;
    tell('a', addr, size);
}

static void
on_written(void *priv, uint32_t addr, uint32_t size)
{
    (void) priv;
    tell('w', addr, size);
}

static void
chip_read(void *priv, uint32_t addr, uint8_t *buf, uint32_t size)
{
    reads++;
    dma_bm_read(addr, buf, size, *(int *) priv);
}

static monitor_t monitor;
static svga_t    svga;
static ati_bm_t  bm = { &svga, 0xffff, NULL, on_access, on_written, NULL };

static void
fill(void)
{
    for (uint32_t i = 0; i < sizeof(low); i++) {
        low[i]  = (uint8_t) (i * 7 + 3);
        high[i] = (uint8_t) (i * 13 + 5);
        vram[i] = (uint8_t) (i * 11 + 1);
    }
    memset(marks, 0, sizeof(marks));
    tells = 0;
}

static int
told_is(int n, char what, uint32_t addr, uint32_t size)
{
    return (told[n].what == what) && (told[n].addr == addr) && (told[n].size == size);
}

static void
to_frame_buffer_tests(void)
{
    uint8_t want[16];

    /* Aligned: the bytes, told before and after, the page marked. */
    fill();
    ati_bm_move(&bm, 1, 0x2000, 0x100, 16, 0);
    CHECK(!memcmp(&vram[0x2000], &low[0x100], 16));
    CHECK(tells == 2 && told_is(0, 'a', 0x2000, 16) && told_is(1, 'w', 0x2000, 16));
    CHECK(marks[2] == 9 && !marks[1] && !marks[3]);

    /* The system address's bits 1:0 replace the frame buffer's. */
    fill();
    ati_bm_move(&bm, 1, 0x2000, 0x103, 8, 0);
    CHECK(!memcmp(&vram[0x2003], &low[0x103], 8) && (vram[0x2002] == (uint8_t) (0x2002 * 11 + 1)));

    /* Past the end of video memory the run wraps to its start, each part
       told. */
    fill();
    ati_bm_move(&bm, 1, 0xfffe, 0x202, 8, 0);
    CHECK(!memcmp(&vram[0xfffe], &low[0x202], 2) && !memcmp(&vram[0], &low[0x204], 6));
    CHECK(tells == 4 && told_is(0, 'a', 0xfffe, 2) && told_is(1, 'w', 0xfffe, 2) && told_is(2, 'a', 0, 6)
          && told_is(3, 'w', 0, 6));
    CHECK(marks[15] == 9 && marks[0] == 9 && !marks[1]);

    /* Held: every dword to the same four bytes, the last part of one
       over the first bytes. */
    fill();
    memcpy(want, &low[0x308], 4);
    memcpy(want, &low[0x30c], 2);
    ati_bm_move(&bm, 1, 0x4000, 0x300, 14, 1);
    CHECK(!memcmp(&vram[0x4000], want, 4) && (vram[0x4004] == (uint8_t) (0x4004 * 11 + 1)));
    CHECK(tells == 8 && told_is(6, 'a', 0x4000, 2) && told_is(7, 'w', 0x4000, 2));

    /* Longer than the bounce buffer. */
    fill();
    ati_bm_move(&bm, 1, 0x1000, 0x10, 10000, 0);
    CHECK(!memcmp(&vram[0x1000], &low[0x10], 10000));
    CHECK(tells == 6 && told_is(4, 'a', 0x3000, 10000 - 8192));

    /* Nothing to move. */
    fill();
    ati_bm_move(&bm, 1, 0x1000, 0x10, 0, 0);
    CHECK(tells == 0);
}

static void
to_host_tests(void)
{
    /* The frame buffer offset's bits 1:0 replace the system address's;
       nothing is told written. */
    fill();
    ati_bm_move(&bm, 0, 0x3002, 0x200, 16, 0);
    CHECK(!memcmp(&low[0x202], &vram[0x3002], 16) && (low[0x201] == (uint8_t) (0x201 * 7 + 3)));
    CHECK(tells == 1 && told_is(0, 'a', 0x3002, 16));
    CHECK(!marks[3]);

    /* Wrapping. */
    fill();
    ati_bm_move(&bm, 0, 0xfffc, 0x400, 8, 0);
    CHECK(!memcmp(&low[0x400], &vram[0xfffc], 4) && !memcmp(&low[0x404], &vram[0], 4));
    CHECK(tells == 2 && told_is(0, 'a', 0xfffc, 4) && told_is(1, 'a', 0, 4));

    /* Held: the same four bytes to every dword. */
    fill();
    ati_bm_move(&bm, 0, 0x5000, 0x500, 12, 1);
    for (int i = 0; i < 12; i += 4)
        CHECK(!memcmp(&low[0x500 + i], &vram[0x5000], 4));
    CHECK(low[0x50c] == (uint8_t) (0x50c * 7 + 3));

    /* Longer than the bounce buffer. */
    fill();
    ati_bm_move(&bm, 0, 0x100, 0x800, 9000, 0);
    CHECK(!memcmp(&low[0x800], &vram[0x100], 9000));
}

static void
system_end_tests(void)
{
    /* A move that would pass 4 GB ends there. */
    fill();
    ati_bm_move(&bm, 1, 0x6000, 0xfffffff0u, 32, 0);
    CHECK(!memcmp(&vram[0x6000], &high[0xfff0], 16) && (vram[0x6010] == (uint8_t) (0x6010 * 11 + 1)));
    fill();
    ati_bm_move(&bm, 0, 0x6000, 0xfffffff8u, 32, 0);
    CHECK(!memcmp(&high[0xfff8], &vram[0x6000], 8) && (tells == 1) && told_is(0, 'a', 0x6000, 8));
}

/* A chip's own system read, the Rage 128's that records a capture. */
static void
read_hook_tests(void)
{
    int width = 4;

    fill();
    bm.read = chip_read;
    bm.priv = &width;
    ati_bm_move(&bm, 1, 0x7000, 0x600, 9000, 0);
    CHECK((reads == 3) && !memcmp(&vram[0x7000], &low[0x600], 9000));
    bm.read = NULL;
    bm.priv = NULL;
}

int
main(void)
{
    svga.vram                    = vram;
    svga.changedvram             = marks;
    svga.monitor                 = &monitor;
    monitor.mon_changeframecount = 9;
    to_frame_buffer_tests();
    to_host_tests();
    system_end_tests();
    read_hook_tests();
    printf("ATI bus master move: %u failures\n", failures);
    return failures != 0;
}
