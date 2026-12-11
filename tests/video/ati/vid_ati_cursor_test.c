/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The 2 bpp hardware cursor the Mach64 and the Rage 128 share
 *          (vid_ati_cursor.c): a line of each chip's layout, the clips,
 *          doubled columns, the rows an interlaced field and double scan
 *          walk, and a row address past the end of video memory.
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
#include <86box/gfx3d.h>
#include "../../../src/video/ati/vid_ati.h"

monitor_t monitors[MONITORS_NUM];
int       monitor_index_global;

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

#define SCREEN 0x00abcdef
#define C0     0x00102030
#define C1     0x00405060

static uint8_t  vram[0x10000];
static uint32_t screen[4][256];
static bitmap_t bitmap;
static svga_t   svga;

/* The latch of a cursor of width pixels with its rows at addr, shown from
   screen pixel x and its pixel xoff on. */
static void
latch(uint32_t addr, int x, int xoff, int width)
{
    for (int y = 0; y < 4; y++)
        for (int i = 0; i < 256; i++)
            screen[y][i] = SCREEN;
    memset(&svga.hwcursor_latch, 0, sizeof(svga.hwcursor_latch));
    svga.hwcursor_latch.addr      = addr;
    svga.hwcursor_latch.x         = x;
    svga.hwcursor_latch.xoff      = xoff;
    svga.hwcursor_latch.cur_xsize = width;
    svga.interlace                = 0;
    svga.hwcursor_oddeven         = 0;
}

/* The Rage 128's: 8 AND bytes, then 8 XOR bytes, bit 7 first. Each row's
   pixels are colour 0, colour 1, the screen and the screen inverted, then
   colour 0 to the end. */
static void
and_xor_rows(uint32_t addr, int rows)
{
    for (int r = 0; r < rows; r++) {
        uint8_t *row = &vram[(addr + (uint32_t) r * 16) & 0xffff];

        memset(row, 0, 16);
        row[0] = 0x30;
        row[8] = 0x50;
    }
}

static const ati_cursor_t rage128 = {
    .kind      = GFX3D_CURSOR_AND_XOR,
    .row       = 16,
    .colors    = { C0, C1 },
    .right     = 1 << 20,
    .vram_mask = 0xffff
};

static void
line_tests(void)
{
    ati_cursor_t cur = rage128;

    /* A line: the pixels, the row address on by one row. */
    latch(0x100, 10, 0, 64);
    and_xor_rows(0x100, 1);
    ati_cursor_draw(&svga, &cur, 0);
    CHECK(screen[0][9] == SCREEN && screen[0][10] == C0 && screen[0][11] == C1);
    CHECK(screen[0][12] == SCREEN && screen[0][13] == (SCREEN ^ 0xffffff) && screen[0][73] == C0);
    CHECK(screen[0][74] == SCREEN && svga.hwcursor_latch.addr == 0x110);

    /* CUR_HORZ_OFF hides the first pixels; right stops it. */
    latch(0x100, 10, 2, 64);
    cur.right = 40;
    ati_cursor_draw(&svga, &cur, 1);
    CHECK(screen[1][9] == SCREEN && screen[1][10] == SCREEN && screen[1][11] == (SCREEN ^ 0xffffff));
    CHECK(screen[1][39] == C0 && screen[1][40] == SCREEN);
    cur.right = rage128.right;

    /* Doubled: each pixel over two columns. */
    latch(0x100, 10, 0, 64);
    cur.x_shift = 1;
    ati_cursor_draw(&svga, &cur, 2);
    CHECK(screen[2][19] == SCREEN && screen[2][20] == C0 && screen[2][21] == C0 && screen[2][22] == C1
          && screen[2][23] == C1 && screen[2][27] == (SCREEN ^ 0xffffff));

    /* Rows past the end of video memory wrap to its start. */
    latch(0x1fff0, 0, 0, 64);
    cur = rage128;
    and_xor_rows(0xfff0, 1);
    ati_cursor_draw(&svga, &cur, 3);
    CHECK(screen[3][0] == C0 && screen[3][1] == C1);
}

/* The Mach64's: 2 bits a pixel, four to a byte from bit 0, or two in a
   byte's low nibble. */
static void
pairs_tests(void)
{
    ati_cursor_t cur = {
        .kind = GFX3D_CURSOR_PAIRS, .row = 16, .colors = { C0, C1 },
                .right = 1 << 20, .vram_mask = 0xffff
    };

    memset(&vram[0x200], 0, 32);
    vram[0x200] = (3 << 6) | (2 << 4) | (1 << 2) | 0;
    latch(0x200, 0, 0, 64);
    ati_cursor_draw(&svga, &cur, 0);
    CHECK(screen[0][0] == C0 && screen[0][1] == C1 && screen[0][2] == SCREEN && screen[0][3] == (SCREEN ^ 0xffffff));
    vram[0x200] = 0xf0 | (1 << 2) | 0;
    vram[0x201] = 0xf0 | (3 << 2) | 2;
    cur.nibbles = 1;
    cur.row     = 32;
    latch(0x200, 0, 0, 64);
    ati_cursor_draw(&svga, &cur, 0);
    CHECK(screen[0][0] == C0 && screen[0][1] == C1 && screen[0][2] == SCREEN && screen[0][3] == (SCREEN ^ 0xffffff));
    CHECK(svga.hwcursor_latch.addr == 0x220);
}

/* Interlaced, a field shows every other row: the even field rows 0, 2...,
   the odd field 1, 3... . With hold a line shows its row and the next line
   shows it again. */
static void
row_tests(void)
{
    ati_cursor_t cur = rage128;

    cur.fields = 1;
    latch(0x100, 0, 0, 64);
    ati_cursor_draw(&svga, &cur, 0);
    CHECK(svga.hwcursor_latch.addr == 0x120);
    latch(0x100, 0, 0, 64);
    svga.hwcursor_oddeven = 1;
    and_xor_rows(0x100, 2);
    vram[0x110] = 0xff; /* row 1: the screen, where row 0 draws colour 0 */
    vram[0x118] = 0x00;
    ati_cursor_draw(&svga, &cur, 0);
    CHECK(screen[0][0] == SCREEN && svga.hwcursor_latch.addr == 0x120);

    cur.fields = 0;
    cur.hold   = 1;
    latch(0x100, 0, 0, 64);
    ati_cursor_draw(&svga, &cur, 0);
    CHECK(svga.hwcursor_latch.addr == 0x100);
}

int
main(void)
{
    for (int y = 0; y < 4; y++)
        bitmap.line[y] = screen[y];
    monitors[0].target_buffer = &bitmap;
    svga.vram                 = vram;
    row_tests();
    line_tests();
    pairs_tests();
    printf("ATI cursor: %u failures\n", failures);
    return failures != 0;
}
