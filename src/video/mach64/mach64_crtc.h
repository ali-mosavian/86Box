/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Mach64 accelerator CRTC and hardware cursor, decoded from the
 *          registers.
 */
#ifndef VIDEO_MACH64_CRTC_H
#define VIDEO_MACH64_CRTC_H

#include <stdint.h>

namespace Mach64 {

class Card;

/* What the accelerator CRTC shows. */
struct Display {
    bool     extended    = false; /* the accelerator CRTC drives the display, not the VGA registers */
    bool     blanked     = false;
    unsigned bpp         = 0; /* 4, 8, 15, 16, 24 or 32; 0 for an invalid pixel width */
    bool     low_nibble_first = false; /* 4 bpp: CRTC_BYTE_PIX_ORDER */
    unsigned h_total     = 0; /* pixels */
    unsigned h_disp      = 0;
    unsigned v_total     = 0; /* lines */
    unsigned v_disp      = 0;
    unsigned v_sync      = 0;
    bool     interlaced  = false;
    bool     double_scan = false;
    bool     vga_full_memory = false; /* CRTC_CNT_EN: VGA modes scan past 256 KB */
    uint32_t start       = 0; /* bytes */
    uint32_t pitch       = 0; /* bytes per line */
    double   pixel_clock = 0.0; /* Hz */
    double   vga_clock[4] = {}; /* Hz of VCLK0-3, which GENMO[3:2] picks in VGA modes */
};

Display DescribeDisplay(const Card &card);

/* The video memory a frame shows. */
struct Span {
    uint32_t offset = 0;
    uint32_t size   = 0;
};

Span DisplayedBytes(const Display &display);

const unsigned int kCursorSize     = 64;
const unsigned int kCursorRowBytes = 16;
const uint32_t     kCursorBytes    = kCursorSize * kCursorRowBytes;

struct Cursor {
    bool     enabled = false;
    uint32_t offset  = 0; /* bytes */
    unsigned x = 0, y = 0;
    unsigned h_off = 0, v_off = 0;
    uint32_t color[2] = {}; /* XRGB8888 */
};

/* palette: the DAC as XRGB8888, which gives the colours in palette modes */
Cursor DescribeCursor(const Card &card, const uint32_t *palette);

/* Draws row y of the screen's cursor over line, XRGB8888 pixels of a screen width wide. */
void DrawCursorLine(const Cursor &cursor, const uint8_t *vram, uint32_t vram_mask, uint32_t *line, unsigned int y,
                    unsigned int width);

} // namespace Mach64

#endif
