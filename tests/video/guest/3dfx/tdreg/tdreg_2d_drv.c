/* tdreg_2d_drv.c: the 2D suites' cases from the paths 3dfx's Banshee drivers take (tdreg_2d.h), as their
   decompiles show them: the command words, the order of the registers and the launch-area use of the Windows 9x
   display driver and DirectDraw HAL, and of the NT 4.0 and 2000 display drivers, each checked pixel by pixel against
   the specification's model. Suite 2dfifo adds the CMDFIFO packets only it sends: type 4 (a register and the launch
   area under one mask; the 3D nopCMD between 2D work), type 5 (frame buffer writes in the command stream), and
   enough packets to wrap the FIFO.

   Sources: 3dfx Banshee drivers 1.04.00 (Windows 9x display driver and DirectDraw HAL, NT 4.0) and 1.02.02 beta
   (Windows 2000); the Banshee spec r1.1 for what they leave to the chip. */
#include "tdreg_2d.h"

#define GLYPHS 0x680000u /* the cached glyphs the NT and 2000 drivers' text blts read */

static const uint32_t copy = CMD_ROP(ROP_SRCCOPY);

static void
check_blt_paths(const board_t *b)
{
    begin(b, "2d-blt-launch", "3dfx Banshee drivers: s2s blts started by a srcXY launch, 0xCC00C001", F16, F16);
    blt(b, copy | CMD_RTL | CMD_BTT, 2, 3, 30, 5, 17, 11, &src_cv, BY_LAUNCH);
    blt(b, copy, 40, 20, 4, 22, 20, 9, &src_cv, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-blt-launch-scroll", "3dfx Banshee drivers: scrolls, overlapping s2s blts started by a launch", F16, F16);
    bind(b, SRC_BASE, SRC_FORMAT, &dst_cv);
    blt(b, copy | CMD_RTL | CMD_BTT, 10, 6, 13, 9, 40, 25, &dst_cv, BY_LAUNCH);
    blt(b, copy, 12, 10, 8, 4, 40, 25, &dst_cv, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-blt-pat-mono", "3dfx Banshee drivers: mono-pattern blts rop | 0x2001, fills 0x5A002105", F16, F16);
    put(b, PATTERN0_ALIAS, 0x18244281);
    put(b, PATTERN1_ALIAS, 0x81422418);
    put(b, COLOR_FORE, 0xf800);
    put(b, COLOR_BACK, 0x001f);
    blt(b, CMD_ROP(0xb8) | CMD_PAT_MONO | CMD_PAT_X(2) | CMD_PAT_Y(5), 3, 4, 8, 2, 30, 14, &src_cv, BY_LAUNCH);
    fill(b, CMD_ROP(ROP_PATINVERT) | CMD_PAT_MONO, 36, 6, 22, 20, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-blt-pat-row0", "3dfx Banshee drivers: s2s blts through the pattern's row 0, commandExtra bit 3", F32,
          F32);
    set_pattern(b, 0x29);
    put(b, COMMAND_EXTRA, EXTRA_PAT_ROW0);
    blt(b, CMD_ROP(0xb8) | CMD_PAT_Y(3), 1, 1, 5, 3, 40, 20, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_glyph_paths(const board_t *b)
{
    static const int widths[6] = { 9, 12, 7, 16, 10, 13 };
    static uint8_t   bits[96];

    for (unsigned i = 0; i < sizeof(bits); i++)
        bits[i] = (uint8_t) hash((int) i, 6, 0x61);
    begin(b, "2d-glyph-cache", "3dfx NT 4.0 and 2000 drivers: cached glyphs, s2s 0xCC010101 from srcFormat 0x400000",
          F16, F16);
    put(b, COLOR_FORE, 0x7e0f);
    put(b, COLOR_BACK, 0x1234);
    mono_blt(b, copy | CMD_TRANSPARENT, GLYPHS, bits, 2, 5, 3, 11, 9);
    mono_blt(b, copy | CMD_TRANSPARENT, GLYPHS + 0x100, bits + 18, 3, 20, 5, 21, 12);
    mono_blt(b, copy, GLYPHS + 0x200, bits + 54, 1, 45, 7, 7, 15);
    canvas_check(b, &dst_cv, "pixels differing");

    /* one after another along a line of text, the last ones past clip1 */
    begin(b, "2d-glyph-host", "3dfx Banshee 9x driver 1.04.00: glyphs as host blts 0xCC810003", F16, F16);
    put(b, CLIP1_MIN, xy(6, 2));
    put(b, CLIP1_MAX, xy(58, 30));
    put(b, COLOR_FORE, 0xffe0);
    for (int i = 0, x = 1; i < 6; x += widths[i++] - 1) {
        fill_host(0x70 + (uint32_t) i);
        host_blt(b, &(host_op_t) { .cmd = copy | CMD_CLIP1 | CMD_TRANSPARENT, .format = PACK_BYTE, .src = MONO, .dx = x, .dy = 3 + 3 * i, .w = widths[i], .h = 13 });
    }
    canvas_check(b, &dst_cv, "pixels differing");

    /* sent from the byte holding its first pixel, the pixels before it cropped by clip0Min */
    begin(b, "2d-glyph-crop", "3dfx NT 4.0 and 2000 drivers: mono host blts from a byte boundary, cropped by clip0Min",
          F16, F16);
    fill_host(0x78);
    put(b, COLOR_FORE, 0xf800);
    put(b, COLOR_BACK, 0x07e0);
    put(b, CLIP0_MIN, xy(13, 0));
    put(b, CLIP0_MAX, xy(34, CH));
    host_blt(b, &(host_op_t) { .cmd = copy, .src = MONO, .stride = 4, .dx = 8, .dy = 2, .w = 26, .h = 10 });
    put(b, CLIP0_MIN, xy(43, 0));
    put(b, CLIP0_MAX, xy(60, CH));
    host_blt(b, &(host_op_t) { .cmd = copy | CMD_TRANSPARENT, .src = MONO, .stride = 4, .dx = 40, .dy = 14, .w = 20, .h = 12 });
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_host_paths(const board_t *b)
{
    begin(b, "2d-host-24-offset", "3dfx Banshee drivers: 24 bpp host bitmaps by their stride, srcXY a byte offset", F24,
          F24);
    fill_host(0x81);
    host_blt(b, &(host_op_t) { .cmd = copy, .src = F24, .align = 3 * 7, .stride = 72, .dx = 2, .dy = 2, .w = 17, .h = 8 });
    host_blt(b, &(host_op_t) { .cmd = copy, .src = F24, .align = 3 * 5, .stride = 60, .dx = 30, .dy = 12, .w = 19, .h = 9 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-32-16", "3dfx Banshee 9x driver 1.04.00: 32 bpp host bitmaps onto 16 bpp, srcFormat 0x50000 | 4w",
          F16, F16);
    fill_host(0x82);
    host_blt(b, &(host_op_t) { .cmd = copy, .src = F32, .stride = 4 * 19, .dx = 3, .dy = 4, .w = 19, .h = 7 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-swizzle-offset", "3dfx Banshee 9x driver 1.04.00: word-swizzled 16 bpp host rows, srcXY 2", F16,
          F16);
    fill_host(0x83);
    host_blt(b, &(host_op_t) { .cmd = copy, .format = SWIZZLE_WORDS, .src = F16, .align = 2, .stride = 32, .dx = 5, .dy = 3, .w = 13, .h = 6 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-mono-offset", "Banshee r1.1 srcXY: bits 4:0 alone place a mono host bitmap; 3dfx's drivers", F16,
          F16);
    fill_host(0x84);
    put(b, COLOR_FORE, 0x001f);
    put(b, COLOR_BACK, 0xffe0);
    host_blt(b, &(host_op_t) { .cmd = copy, .src = MONO, .align = 37, .stride = 8, .dx = 3, .dy = 2, .w = 29, .h = 9 });
    host_blt(b, &(host_op_t) { .cmd = copy | CMD_TRANSPARENT, .src = MONO, .align = 0x47, .stride = 6, .dx = 34, .dy = 14, .w = 25, .h = 11 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-pattern", "3dfx Banshee drivers: host blts through a pattern ROP, 0xB8", F32, F32);
    fill_host(0x85);
    set_pattern(b, 0x3e);
    host_blt(b, &(host_op_t) { .cmd = CMD_ROP(0xb8) | CMD_PAT_X(3) | CMD_PAT_Y(1), .format = PACK_DWORD, .src = F32, .dx = 6, .dy = 5, .w = 21, .h = 11 });
    canvas_check(b, &dst_cv, "pixels differing");

    /* GradientFill: four dithered rows by host blts, dstXY moving down a row after each and only the command written
       again; then the rows copied down, twice as many each time, or above 192 pixels by one copy onto itself */
    for (int wide = 0; wide < 2; wide++) {
        begin(b, wide ? "2d-gradient-wide" : "2d-gradient",
              "3dfx Banshee 2000 driver 1.02.02 beta: GradientFill, host rows 0xCC000803, then s2s copies down", F16,
              F16);
        for (int i = 0; i < 4; i++) {
            fill_host(0x86 + (uint32_t) i);
            host_blt(b, &(host_op_t) { .cmd = copy | CMD_INC_Y, .format = PACK_DWORD, .src = F16, .dx = 6, .dy = 3, .w = 40, .h = 1, .repeat = i > 0 });
        }
        tdr_check("dstXY four rows down", xy(6, 7), get(b, DST_XY));
        bind(b, SRC_BASE, SRC_FORMAT, &dst_cv);
        if (wide)
            blt(b, copy, 6, 3, 6, 7, 40, 30, &dst_cv, BY_COMMAND);
        else
            for (int n = 4; n < 32; n *= 2)
                blt(b, copy, 6, 3, 6, 3 + n, 40, n, &dst_cv, BY_COMMAND);
        canvas_check(b, &dst_cv, "pixels differing");
    }
}

static void
check_line_paths(const board_t *b)
{
    const uint32_t strip  = CMD_ROP(ROP_PATINVERT) | CMD_PAT_MONO | CMD_REVERSIBLE | CMD_INITIATE | CMD_POLYLINE;
    const uint32_t pen    = CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE;
    const uint32_t styled = copy | CMD_STIPPLE | CMD_REVERSIBLE | CMD_POLYLINE;
    const uint32_t clip1  = copy | CMD_CLIP1;

    /* the first segment by the command, the rest by launches, right to left and upwards too */
    begin(b, "2d-line-strip", "3dfx NT 4.0 and 2000 drivers: strips as polylines, rop | 0x2307", F16, F16);
    put(b, PATTERN0_ALIAS, 0x3cc3a55a);
    put(b, PATTERN1_ALIAS, 0x0ff0f00f);
    put(b, COLOR_FORE, 0xffff);
    put(b, COLOR_BACK, 0x8410);
    line(b, strip, 40, 4, 10, 4, BY_COMMAND);
    line(b, strip, 10, 4, 10, 24, BY_LAUNCH);
    line(b, strip, 10, 24, 30, 4, BY_LAUNCH);
    line(b, strip, 30, 4, 30, 34, BY_LAUNCH);
    line(b, strip, 30, 34, 55, 9, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("srcXY at the strip's end", M(SRC_XY), get(b, SRC_XY));

    begin(b, "2d-line-pen", "3dfx Banshee 9x driver 1.04.00: two-point lines rop | 0x107, longer ones rop | 7 and launches",
          F16, F16);
    put(b, COLOR_FORE, 0xffff); /* XOR: a pixel drawn twice would come back */
    line(b, pen, 3, 3, 25, 3, BY_COMMAND);
    line(b, pen, 25, 3, 25, 15, BY_COMMAND);
    line(b, pen, 40, 20, 28, 8, BY_COMMAND);
    line(b, pen, 45, 2, 60, 2, BY_LAUNCH);
    line(b, pen, 60, 2, 60, 17, BY_LAUNCH);
    line(b, pen, 60, 17, 45, 32, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");

    /* the driver's PS_DOT, opaque, then PS_DASH, transparent: the stipple goes on from segment to segment */
    begin(b, "2d-line-styled", "3dfx Banshee 9x driver 1.04.00: styled pens, lineStipple and lineStyle, rop | 0x1207",
          F16, F16);
    put(b, COLOR_FORE, 0x07ff);
    put(b, COLOR_BACK, 0xf800);
    put(b, LINE_STIPPLE, 0xf);
    put(b, LINE_STYLE, 0x700);
    line(b, styled, 2, 2, 40, 2, BY_LAUNCH);
    line(b, styled, 40, 2, 40, 20, BY_LAUNCH);
    line(b, styled, 40, 20, 22, 38, BY_LAUNCH);
    put(b, LINE_STIPPLE, 0xffffff);
    put(b, LINE_STYLE, 0x08001f00);
    line(b, styled | CMD_TRANSPARENT, 50, 3, 50, 30, BY_LAUNCH);
    line(b, styled | CMD_TRANSPARENT, 50, 30, 60, 20, BY_LAUNCH);
    line(b, styled | CMD_TRANSPARENT, 60, 20, 60, 38, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("lineStyle's position", M(LINE_STYLE), get(b, LINE_STYLE) & 0x1fff1fff);

    begin(b, "2d-line-clipped", "Banshee r1.1 srcXY and dstXY signed; 3dfx drivers' lines under clip1", F16, F16);
    put(b, CLIP1_MIN, xy(0, 0));
    put(b, CLIP1_MAX, xy(CW, CH));
    put(b, COLOR_FORE, 0xf00f);
    line(b, clip1 | CMD_POLYLINE, 30, 10, -20, 10, BY_COMMAND);
    line(b, clip1 | CMD_POLYLINE, 12, 5, -18, 35, BY_COMMAND);
    line(b, clip1 | CMD_LINE, 40, 25, 40, -12, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_polygon_paths(const board_t *b)
{
    static const vertex_t left[] = {
        { 20, 2  },
        { 14, 8  },
        { 14, 14 },
        { 20, 20 },
        { 20, 26 }
    };
    static const vertex_t right[] = {
        { 28, 2  },
        { 34, 8  },
        { 34, 12 },
        { 28, 18 },
        { 30, 20 },
        { 36, 26 }
    };
    static const vertex_t peak_l[] = {
        { 48, 4  },
        { 40, 12 },
        { 40, 18 },
        { 46, 24 }
    };
    static const vertex_t peak_r[] = {
        { 48, 4  },
        { 56, 12 },
        { 52, 16 },
        { 60, 24 }
    };

    begin(b, "2d-polyfill-vertices", "3dfx Banshee drivers: polygons, command | 8, both sides' vertices launched", F16,
          F16);
    put(b, COLOR_FORE, 0x2945);
    polygon(b, copy, left, 5, right, 6);
    polygon(b, copy, peak_l, 4, peak_r, 4);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-polyfill-mono", "3dfx Banshee drivers: polygons through a transparent mono pattern, | 0x12000", F16, F16);
    put(b, PATTERN0_ALIAS, 0x99663cc3);
    put(b, PATTERN1_ALIAS, 0x5a5a0ff0);
    put(b, COLOR_FORE, 0xfc1f);
    polygon(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_TRANSPARENT, left, 5, right, 6);
    polygon(b, CMD_ROP(ROP_PATINVERT) | CMD_PAT_MONO | CMD_TRANSPARENT, peak_l, 4, peak_r, 4);
    canvas_check(b, &dst_cv, "pixels differing");
}

/* A source of uniform blocks, so that every rounding of a shrink picks the same colour. */
static void
blocks(const board_t *b, canvas_t *c, int bw, int bh, uint32_t seed)
{
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++)
            canvas_set(b, c, x, y, hash(x / bw, y / bh, seed));
}

static void
check_stretch_paths(const board_t *b)
{
    begin(b, "2d-stretch-shrink", "3dfx Banshee 2000 driver 1.02.02 beta: shrinking stretches 0xCC000302", F16, F16);
    blocks(b, &src_cv, 2, 2, 0x91);
    stretch(b, copy | CMD_REVERSIBLE, 4, 2, 20, 12, 3, 3, 10, 6);
    stretch(b, copy | CMD_REVERSIBLE, 30, 10, 32, 24, 20, 14, 16, 12);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-stretch-row", "3dfx Banshee 2000 driver 1.02.02 beta: StretchBlt, one row onto many, 0xCC000102", F16,
          F16);
    stretch(b, copy, 5, 7, 30, 1, 10, 4, 30, 20);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-stretch-btt", "3dfx Banshee DirectDraw HAL 1.04.00: overlapping stretches up the screen, command | 0x8000", F16, F16);
    stretch(b, copy | CMD_BTT, 3, 2, 12, 9, 6, 4, 24, 18);
    canvas_check(b, &dst_cv, "pixels differing");

    /* the source key picking ROP 2, which keeps the destination, under clip1 */
    begin(b, "2d-stretch-key",
          "3dfx Banshee DirectDraw HAL 1.04.00: keyed stretches 0xCC800102 and 0xCC800004, rop 0xAAAACC, commandExtra 1",
          F16, F16);
    put(b, CLIP1_MIN, xy(4, 3));
    put(b, CLIP1_MAX, xy(50, 30));
    put(b, SRC_CK_MIN, 0x2000);
    put(b, SRC_CK_MAX, 0x9fff);
    put(b, ROP, 0xaaaacc);
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY);
    stretch(b, copy | CMD_CLIP1, 2, 2, 14, 10, 1, 2, 28, 20);
    fill_host(0x92);
    host_blt(b, &(host_op_t) { .cmd = copy | CMD_CLIP1, .format = PACK_DWORD, .src = F16, .dx = 30, .dy = 24, .w = 32, .h = 12, .sw = 16 });
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_ddraw_paths(const board_t *b)
{
    /* the destination key picking ROP 1, the copy; ROP 0 keeps the destination */
    begin(b, "2d-ddraw-dst-key",
          "3dfx Banshee DirectDraw HAL 1.04.00: destination keys, rop 0xAAAA00 | ROP, command ROP 0xAA, clip1", F16, F16);
    put(b, CLIP1_MIN, xy(2, 1));
    put(b, CLIP1_MAX, xy(60, 36));
    put(b, DST_CK_MIN, 0x4000);
    put(b, DST_CK_MAX, 0xbfff);
    put(b, ROP, 0xaaaa00 | ROP_SRCCOPY);
    put(b, COMMAND_EXTRA, EXTRA_DST_KEY);
    blt(b, CMD_ROP(ROP_DST) | CMD_CLIP1, 1, 1, 5, 3, 50, 30, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    /* a row of the canvas spans two tiles, its rows two bands of them */
    canvas_tile(&dst_cv, 1);
    begin(b, "2d-tiled-dst", "Banshee r1.1 dstBaseAddr bit 31, Tiled Frame Buffer Access; the DirectDraw HAL's surfaces",
          F32, F32);
    put(b, COLOR_FORE, 0x00c08040);
    fill(b, copy, 3, 20, 50, 16, BY_COMMAND);
    blt(b, copy, 2, 3, 20, 2, 40, 25, &src_cv, BY_COMMAND);
    set_pattern(b, 0x5f);
    fill(b, CMD_ROP(ROP_PATCOPY), 50, 28, 12, 10, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
    canvas_tile(&dst_cv, 0);

    canvas_tile(&src_cv, 1);
    begin(b, "2d-tiled-src", "Banshee r1.1 srcBaseAddr bit 31, Tiled Frame Buffer Access", F16, F16);
    blt(b, copy, 4, 20, 2, 3, 50, 18, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
    canvas_tile(&src_cv, 0);
}

void
cases_2d_drv(const board_t *b)
{
    check_blt_paths(b);
    check_glyph_paths(b);
    check_host_paths(b);
    check_line_paths(b);
    check_polygon_paths(b);
    check_stretch_paths(b);
    check_ddraw_paths(b);
}

/* ---- the packets only the CMDFIFO carries */

/* Packet 4: the registers of mask's set bits, from register number reg up. */
static void
packet4(const board_t *b, uint32_t reg, uint32_t mask, const uint32_t *v, unsigned n)
{
    flush(b);
    cf_room(b, n + 1);
    cf_put(b, (mask << 15) | (reg << 3) | 4);
    for (unsigned i = 0; i < n; i++)
        cf_put(b, v[i]);
}

/* Packet 5: n words to the linear frame buffer from addr, the first word's bytes in first_off and the last word's
   in last_off left alone. */
static void
packet5(const board_t *b, uint32_t addr, const uint32_t *v, unsigned n, uint32_t first_off, uint32_t last_off)
{
    flush(b);
    cf_room(b, n + 2);
    cf_put(b, (first_off << 26) | (last_off << 22) | ((uint32_t) n << 3) | 5);
    cf_put(b, addr);
    for (unsigned i = 0; i < n; i++)
        cf_put(b, v[i]);
}

void
cases_2d_fifo(const board_t *b)
{
    static const uint32_t nop = 0;
    static uint32_t       words[10];
    const unsigned        wraps = cf_wraps();

    /* fills by dstSize and a launch under one mask (0x0020C0D4), a 3D nopCMD (0x8244) after each */
    begin(b, "2d-pkt4", "3dfx Banshee drivers: packet 4, dstSize and a launch, 0x0020C0D4; the 3D nopCMD, 0x8244", F16,
          F16);
    put(b, COLOR_FORE, 0x5aa5);
    put(b, COMMAND, copy | CMD_FILL);
    for (int i = 0; i < 4; i++) {
        const int      x    = 3 + 14 * i;
        const int      y    = 2 + 7 * i;
        const int      w    = 9 + i;
        const int      h    = 5 + 2 * i;
        const uint32_t v[2] = { xy(w, h), xy(x, y) };

        packet4(b, SPACE_2D | (DST_SIZE >> 2), 0x41, v, 2);
        packet4(b, 0x120 >> 2, 1, &nop, 1);
        M(DST_SIZE) = v[0];
        M(DST_XY)   = v[1];
        for (int j = 0; j < h; j++)
            for (int k = 0; k < w; k++)
                ref_pixel(x + k, y + j, M(COLOR_FORE), 0);
    }
    canvas_check(b, &dst_cv, "pixels differing");

    /* a source row rewritten in the command stream, its first and last pixel kept by the byte enables, then copied */
    begin(b, "2d-pkt5", "Banshee r1.1 CMDFIFO packet 5: frame buffer writes, the first and last words' byte enables", F16,
          F16);
    for (int i = 0; i < 10; i++) {
        words[i] = hash(i, 7, 0x5b);
        if (i > 0)
            src_cv.px[5 * CW + 4 + 2 * i] = words[i] & 0xffff;
        if (i < 9)
            src_cv.px[5 * CW + 5 + 2 * i] = words[i] >> 16;
    }
    packet5(b, src_cv.addr + 5 * src_cv.stride + 4 * 2, words, 10, 0x3, 0xc);
    blt(b, copy, 0, 2, 2, 10, 40, 8, &src_cv, BY_COMMAND);
    canvas_check(b, &src_cv, "frame buffer pixels differing");
    canvas_check(b, &dst_cv, "pixels differing");

    /* a fill a pixel, XOR, enough packets to go round the FIFO several times */
    begin(b, "2d-wrap", "Banshee r1.1 CMDFIFO packet 0: a jump back to the base, as the drivers wrap", F16, F16);
    for (int i = 0; i < CW * CH; i++) {
        put(b, COLOR_FORE, hash(i, 8, 0x77) & 0xffff);
        fill(b, CMD_ROP(ROP_SRCINVERT), i % CW, i / CW, 1, 1, BY_LAUNCH);
    }
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("the FIFO wrapped", 1, cf_wraps() > wraps);
}
