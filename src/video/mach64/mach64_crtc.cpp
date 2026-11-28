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
#include <algorithm>

#include "mach64_crtc.h"

#include "mach64_card.h"
#include "mach64_regs.h"

namespace Mach64 {

namespace {

const double   kFallbackClock   = 25175000.0;
const uint32_t OFF_PITCH_OFFSET = 0xFFFFFu;
const unsigned OFF_PITCH_SHIFT  = 22;

unsigned int
PixelWidthCode(uint32_t gen_cntl)
{
    return (gen_cntl >> CRTC_PIX_WIDTH_SHIFT) & 7u;
}

bool
ExtendedDisplay(uint32_t gen_cntl)
{
    return (gen_cntl & (CRTC_EXT_DISP_EN | CRTC_EN)) == (CRTC_EXT_DISP_EN | CRTC_EN);
}

uint32_t
RgbColor(uint32_t clr)
{
    return clr >> 8;
}

} // namespace

/* Horizontal registers count 8-pixel characters minus one, vertical ones lines minus one. OFFSET counts 8-byte
   units, PITCH 8-pixel units. */
Display
DescribeDisplay(const Card &card)
{
    static const unsigned int bpp[8] = { 0, 4, 8, 15, 16, 24, 32, 0 };
    const uint32_t            gen    = card.reg(CRTC_GEN_CNTL);
    const uint32_t            h      = card.reg(CRTC_H_TOTAL_DISP);
    const uint32_t            v      = card.reg(CRTC_V_TOTAL_DISP);
    const uint32_t            off    = card.reg(CRTC_OFF_PITCH);
    Display                   d;

    d.extended    = ExtendedDisplay(gen);
    d.blanked     = (gen & CRTC_DISPLAY_DIS) != 0;
    d.bpp         = bpp[PixelWidthCode(gen)];
    d.low_nibble_first = (gen & CRTC_BYTE_PIX_ORDER) != 0;
    d.h_total     = ((h & 0x1FFu) + 1u) * 8u;
    d.h_disp      = (((h >> 16) & 0x1FFu) + 1u) * 8u;
    d.v_total     = (v & 0x7FFu) + 1u;
    d.v_disp      = ((v >> 16) & 0x7FFu) + 1u;
    d.v_sync      = card.reg(CRTC_V_SYNC_STRT_WID) & 0x7FFu;
    d.interlaced  = (gen & CRTC_INTERLACE_EN) != 0;
    d.double_scan = (gen & CRTC_DBL_SCAN_EN) != 0;
    d.vga_full_memory = (gen & CRTC_CNT_EN) != 0;
    d.start       = (off & OFF_PITCH_OFFSET) * 8u;
    d.pitch       = ((off >> OFF_PITCH_SHIFT) * 8u * (d.bpp == 15 ? 16u : d.bpp)) / 8u;
    d.pixel_clock = card.pixelClock() > 0.0 ? card.pixelClock() : kFallbackClock;
    for (unsigned i = 0; i < 4; i++)
        d.vga_clock[i] = card.vgaClock(i);
    return d;
}

Span
DisplayedBytes(const Display &display)
{
    Span span;

    span.offset = display.start;
    span.size   = display.pitch * display.v_disp;
    return span;
}

Cursor
DescribeCursor(const Card &card, const uint32_t *palette)
{
    const uint32_t posn = card.reg(CUR_HORZ_VERT_POSN);
    const uint32_t off  = card.reg(CUR_HORZ_VERT_OFF);
    /* an integrated DAC takes the RGB fields in every mode; CUR_CLRn_8 only drives the feature connector */
    const bool     lut  = !card.chip().hasIntegratedDac() && DescribeDisplay(card).bpp <= 8;
    Cursor         c;

    c.enabled  = (card.reg(GEN_TEST_CNTL) & GEN_CUR_EN) != 0;
    c.offset   = (card.reg(CUR_OFFSET) & 0xFFFFFu) * 8u;
    c.x        = posn & 0x7FFu;
    c.y        = (posn >> 16) & 0x7FFu;
    c.h_off    = std::min(63u, off & 0x7Fu);
    c.v_off    = std::min(63u, (off >> 16) & 0x7Fu);
    c.color[0] = lut ? palette[card.reg(CUR_CLR0) & 0xFFu] & 0xFFFFFFu : RgbColor(card.reg(CUR_CLR0));
    c.color[1] = lut ? palette[card.reg(CUR_CLR1) & 0xFFu] & 0xFFFFFFu : RgbColor(card.reg(CUR_CLR1));
    return c;
}

/* Codes: 0 colour 0, 1 colour 1, 2 transparent, 3 inverted screen; the first pixel is in bits 1:0. V_OFF only
   shortens the cursor, drivers move CUR_OFFSET past the hidden rows themselves. */
void
DrawCursorLine(const Cursor &cursor, const uint8_t *vram, uint32_t vram_mask, uint32_t *line, unsigned int y,
               unsigned int width)
{
    if (!cursor.enabled || y < cursor.y || y >= cursor.y + kCursorSize - cursor.v_off)
        return;
    const uint32_t row = cursor.offset + (y - cursor.y) * kCursorRowBytes;

    for (unsigned int i = cursor.h_off; i < kCursorSize; i++) {
        const unsigned int x = cursor.x + i - cursor.h_off;
        if (x >= width)
            break;
        const unsigned int code = (vram[(row + i / 4u) & vram_mask] >> ((i & 3u) * 2u)) & 3u;
        if (code == 2)
            continue;
        line[x] = code == 3 ? line[x] ^ 0x00FFFFFFu : cursor.color[code];
    }
}

} // namespace Mach64
