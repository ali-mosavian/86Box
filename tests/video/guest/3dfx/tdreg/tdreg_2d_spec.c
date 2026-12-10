/* tdreg_2d_spec.c: the 2D suites' cases from the specification (tdreg_2d.h): every register's read-back, fills,
   pattern fills and blts at each depth, every ROP3, the clip windows, colour conversion, both colorkeys, host blts of
   each source format, packing, swizzle and alignment, stretches, lines, polylines and stipples, and polygon fills.

   Sources: Banshee spec r1.1 "2D Register Map" to "Launch Area"; format code 2 (15 bpp), which its table leaves out,
   as 3dfx's NT 4.0 and 2000 drivers set it. */
#include "tdreg_2d.h"

static const char *const SRC_2D      = "Banshee r1.1 2D register map";
static const char *const SRC_ROP     = "Banshee r1.1 rop register and command 31:24";
static const char *const SRC_BLT     = "Banshee r1.1 srcXY/dstXY, command 15:14, Launch Area";
static const char *const SRC_HOST    = "Banshee r1.1 srcFormat, srcXY, Host-to-screen Blt Mode";
static const char *const SRC_LINE    = "Banshee r1.1 lineStyle, lineStipple, Line and Polyline Mode: colorFore the source";
static const char *const SRC_STIPPLE = "Banshee r1.1 lineStyle, lineStipple; 3dfx 9x driver 1.04.00 styled pens: the stipple's colours the source";

static const pixfmt_t depths[] = { F8, F15, F16, F24, F32 };

#define DEPTHS (sizeof(depths) / sizeof(depths[0]))

/* "stem-depth", as the depth loops name their cases. */
static const char *
named(const char *stem, pixfmt_t f)
{
    static char id[32];

    fmt(id, sizeof(id), "%s-%s", stem, fmt_name(f));
    return id;
}

/* Every register the map gives R/W reads back its defined bits. */
static void
check_regs(const board_t *b)
{
    static const struct {
        uint16_t    reg;
        uint32_t    mask;
        const char *name;
    } regs[] = {
        { CLIP0_MIN,      0x0fff0fff, "clip0Min"       },
        { CLIP0_MAX,      0x0fff0fff, "clip0Max"       },
        { DST_BASE,       0x80ffffff, "dstBaseAddr"    },
        { DST_FORMAT,     0x00073fff, "dstFormat"      },
        { SRC_CK_MIN,     0x00ffffff, "srcColorkeyMin" },
        { SRC_CK_MAX,     0x00ffffff, "srcColorkeyMax" },
        { DST_CK_MIN,     0x00ffffff, "dstColorkeyMin" },
        { DST_CK_MAX,     0x00ffffff, "dstColorkeyMax" },
        { BRES_ERROR0,    0x8000ffff, "bresError0"     },
        { BRES_ERROR1,    0x8000ffff, "bresError1"     },
        { ROP,            0x00ffffff, "rop"            },
        { SRC_BASE,       0x80ffffff, "srcBaseAddr"    },
        { COMMAND_EXTRA,  0x0000000f, "commandExtra"   },
        { LINE_STIPPLE,   0xffffffff, "lineStipple"    },
        { LINE_STYLE,     0x1fff1fff, "lineStyle"      },
        { PATTERN0_ALIAS, 0xffffffff, "pattern0Alias"  },
        { PATTERN1_ALIAS, 0xffffffff, "pattern1Alias"  },
        { CLIP1_MIN,      0x0fff0fff, "clip1Min"       },
        { CLIP1_MAX,      0x0fff0fff, "clip1Max"       },
        { SRC_FORMAT,     0x00ff3fff, "srcFormat"      },
        { SRC_SIZE,       0x1fff1fff, "srcSize"        },
        { SRC_XY,         0x1fff1fff, "srcXY"          },
        { COLOR_BACK,     0xffffffff, "colorBack"      },
        { COLOR_FORE,     0xffffffff, "colorFore"      },
        { DST_SIZE,       0x1fff1fff, "dstSize"        },
        { DST_XY,         0x1fff1fff, "dstXY"          },
        { COMMAND,        0xffffff00, "command"        },
    };
    unsigned bad = 0;

    case_open("2d-regs", SRC_2D);
    if (!engine_idle(b)) {
        tdr_skip("engine busy");
        return;
    }
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        const uint32_t probe = hash((int) i, 1, 0x7e9) & regs[i].mask;

        send(b, regs[i].reg, probe);
        tdr_check(regs[i].name, probe, get(b, regs[i].reg) & regs[i].mask);
    }
    for (unsigned i = 0; i < 64; i++) {
        const uint32_t probe = hash((int) i, 2, 0x7e9);

        send(b, PATTERN + 4 * i, probe);
        if (get(b, PATTERN + 4 * i) != probe && bad++ < 2)
            tdr_note("  colorPattern %u", i);
    }
    tdr_check("colorPattern 0-63 differing", 0, bad);
    send(b, COMMAND, CMD_NOP);
}

static void
check_fills(const board_t *b)
{
    for (unsigned i = 0; i < DEPTHS; i++) {
        begin(b, named("2d-fill", depths[i]), "Banshee r1.1 Rectangle Fill Mode, colorFore", depths[i], depths[i]);
        put(b, COLOR_FORE, 0x89abcdef & fmt_mask(depths[i]));
        fill(b, CMD_ROP(ROP_SRCCOPY), 5, 3, 21, 9, BY_COMMAND);
        canvas_check(b, &dst_cv, "pixels differing");
    }

    begin(b, "2d-fill-launch", "Banshee r1.1 command bit 8, rectFillLaunch", F16, F16);
    put(b, COLOR_FORE, 0x1234);
    fill(b, CMD_ROP(ROP_SRCCOPY), 7, 2, 9, 5, BY_LAUNCH);
    fill(b, CMD_ROP(ROP_SRCCOPY), 30, 12, 4, 3, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("dstXY from the launch", M(DST_XY), get(b, DST_XY));

    begin(b, "2d-fill-advance", "Banshee r1.1 command bits 11:10", F16, F16);
    put(b, COLOR_FORE, 0x4321);
    put(b, DST_SIZE, xy(6, 4));
    put(b, DST_XY, xy(2, 1));
    for (int i = 0; i < 3; i++) {
        const int x = (int) (M(DST_XY) & 0x1fff);
        const int y = (int) ((M(DST_XY) >> 16) & 0x1fff);

        put(b, COMMAND, CMD_ROP(ROP_SRCCOPY) | CMD_INC_X | CMD_INC_Y | CMD_FILL | CMD_INITIATE);
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < 6; k++)
                ref_pixel(x + k, y + j, M(COLOR_FORE), 0);
        ref_advance();
    }
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("dstXY after three fills", M(DST_XY), get(b, DST_XY));

    begin(b, "2d-clip", "Banshee r1.1 clip registers: min inclusive, max exclusive; command bit 23", F16, F16);
    put(b, CLIP0_MIN, xy(4, 2));
    put(b, CLIP0_MAX, xy(20, 9));
    put(b, CLIP1_MIN, xy(33, 11));
    put(b, CLIP1_MAX, xy(41, 20));
    put(b, COLOR_FORE, 0x7bef);
    fill(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 30, 14, BY_COMMAND);
    put(b, COLOR_FORE, 0xf00f);
    fill(b, CMD_ROP(ROP_SRCCOPY) | CMD_CLIP1, 28, 8, 30, 15, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
}

/* All 256 ternary ROPs, each on a strip of four 8 bpp pixels: a colour pattern, colorFore and the destination. */
static void
check_rops(const board_t *b)
{
    begin(b, "2d-rop-all", SRC_ROP, F8, F8);
    set_pattern(b, 0x3a);
    for (unsigned rop = 0; rop < 256; rop++) {
        put(b, COLOR_FORE, hash((int) rop, 3, 0x11) & 0xff);
        fill(b, CMD_ROP(rop), (int) (rop & 15) * 4, (int) (rop >> 4), 4, 1, BY_COMMAND);
    }
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_patterns(const board_t *b)
{
    for (unsigned i = 0; i < DEPTHS; i++) {
        begin(b, named("2d-pat-color", depths[i]), "Banshee r1.1 Pattern Registers, command 22:17", depths[i],
              depths[i]);
        set_pattern(b, 0x51 + (uint32_t) depths[i]);
        fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_X(3) | CMD_PAT_Y(5), 3, 2, 19, 13, BY_COMMAND);
        canvas_check(b, &dst_cv, "pixels differing");
    }

    begin(b, "2d-pat-mono", "Banshee r1.1 Pattern Registers, command bit 13", F16, F16);
    put(b, PATTERN0_ALIAS, 0x3c66c381);
    put(b, PATTERN1_ALIAS, 0x0ff05aa5);
    put(b, COLOR_FORE, 0xffe0);
    put(b, COLOR_BACK, 0x001f);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_PAT_X(6) | CMD_PAT_Y(1), 1, 1, 25, 18, BY_COMMAND);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_TRANSPARENT, 30, 3, 25, 18, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-pat-row0", "Banshee r1.1 commandExtra bit 3", F32, F32);
    set_pattern(b, 0x77);
    put(b, COMMAND_EXTRA, EXTRA_PAT_ROW0);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_Y(3), 2, 2, 20, 12, BY_COMMAND);
    put(b, PATTERN0_ALIAS, 0x5aa5c33c);
    put(b, COLOR_FORE, 0x00ff8000);
    put(b, COLOR_BACK, 0x000080ff);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_PAT_Y(6), 30, 2, 20, 12, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_blts(const board_t *b)
{
    static const struct {
        int         dx, dy;
        uint32_t    dir;
        const char *what;
    } overlaps[] = {
        { 3,  2,  CMD_RTL | CMD_BTT, "down right, right to left, bottom to top" },
        { -3, -2, 0,                 "up left, left to right, top to bottom"    },
        { 4,  -1, CMD_RTL,           "up right, right to left"                  },
        { -4, 1,  CMD_BTT,           "down left, bottom to top"                 },
    };

    for (unsigned i = 0; i < DEPTHS; i++) {
        begin(b, named("2d-blt", depths[i]), SRC_BLT, depths[i], depths[i]);
        blt(b, CMD_ROP(ROP_SRCCOPY), 2, 3, 30, 5, 17, 11, &src_cv, BY_COMMAND);
        canvas_check(b, &dst_cv, "pixels differing");
    }

    for (unsigned i = 0; i < sizeof(overlaps) / sizeof(overlaps[0]); i++) {
        begin(b, "2d-blt-overlap", SRC_BLT, F16, F16);
        bind(b, SRC_BASE, SRC_FORMAT, &dst_cv);
        blt(b, CMD_ROP(ROP_SRCCOPY) | overlaps[i].dir, 20, 8, 20 + overlaps[i].dx, 8 + overlaps[i].dy, 15, 9, &dst_cv,
            BY_COMMAND);
        canvas_check(b, &dst_cv, overlaps[i].what);
    }

    begin(b, "2d-blt-rop", SRC_ROP, F32, F32);
    set_pattern(b, 0x19);
    blt(b, CMD_ROP(ROP_SRCINVERT), 0, 0, 3, 2, 26, 9, &src_cv, BY_COMMAND);
    blt(b, CMD_ROP(0xb8) | CMD_PAT_X(2), 4, 10, 33, 12, 22, 10, &src_cv, BY_COMMAND); /* (P & S) | (~P & D) by S */
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-blt-clip", "Banshee r1.1 clip registers", F16, F16);
    put(b, CLIP0_MIN, xy(10, 4));
    put(b, CLIP0_MAX, xy(25, 12));
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 5, 2, 30, 18, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_convert(const board_t *b)
{
    static const struct {
        pixfmt_t from, to;
    } pairs[] = {
        { F16, F32 },
        { F32, F16 },
        { F16, F24 },
        { F24, F32 },
        { F32, F24 },
        { F24, F16 },
        { F15, F16 },
        { F16, F15 },
        { F15, F32 },
        { F32, F15 },
        { F15, F24 },
        { F24, F15 },
    };

    for (unsigned i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        char id[32];

        fmt(id, sizeof(id), "2d-convert-%s-%s", fmt_name(pairs[i].from), fmt_name(pairs[i].to));
        begin(b, id, "Banshee r1.1 srcFormat: Methods of color translation used for Blts", pairs[i].to,
              pairs[i].from);
        blt(b, CMD_ROP(ROP_SRCCOPY), 1, 2, 6, 4, 40, 15, &src_cv, BY_COMMAND);
        canvas_check(b, &dst_cv, "pixels differing");
    }
}

static void
check_colorkeys(const board_t *b)
{
    /* source pixels in the key keep the destination (ROP 2); others are copied */
    begin(b, "2d-key-src", "Banshee r1.1 colorkey registers, rop register, commandExtra bit 0", F16, F16);
    put(b, SRC_CK_MIN, 0x2000);
    put(b, SRC_CK_MAX, 0xbfff);
    put(b, ROP, (uint32_t) ROP_DST << 8);
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY);
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 4, 3, 50, 18, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    /* 15 bpp keys channel by channel, the top bit in neither */
    begin(b, "2d-key-src-15", "Banshee r1.1 colorkey registers at 15 bpp", F15, F15);
    put(b, SRC_CK_MIN, 0x8c63);
    put(b, SRC_CK_MAX, 0x5ef7);
    put(b, ROP, (uint32_t) ROP_DST << 8);
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY);
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 4, 3, 50, 18, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    /* destination pixels in the key take the source (ROP 1); others are kept */
    begin(b, "2d-key-dst", "Banshee r1.1 colorkey registers, rop register, commandExtra bit 1", F32, F32);
    put(b, DST_CK_MIN, 0x00204060);
    put(b, DST_CK_MAX, 0x00e0c0a0);
    put(b, ROP, ROP_SRCCOPY);
    put(b, COMMAND_EXTRA, EXTRA_DST_KEY);
    blt(b, CMD_ROP(ROP_DST), 1, 1, 6, 2, 50, 18, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    /* both keys on: each of the four ROPs takes its share of an 8 bpp blt */
    begin(b, "2d-key-both", "Banshee r1.1 rop register: ROP 0-3 by the two colorkey tests", F8, F8);
    put(b, SRC_CK_MIN, 0x40);
    put(b, SRC_CK_MAX, 0xbf);
    put(b, DST_CK_MIN, 0x60);
    put(b, DST_CK_MAX, 0xdf);
    put(b, ROP, 0x33 | (0x66 << 8) | (0x55 << 16)); /* ~S, S ^ D, ~D */
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY | EXTRA_DST_KEY);
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 2, 1, 60, 22, &src_cv, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-key-fill", "Banshee r1.1 colorkey registers: fills take the destination key", F16, F16);
    put(b, DST_CK_MIN, 0x0000);
    put(b, DST_CK_MAX, 0x7fff);
    put(b, ROP, ROP_DST);
    put(b, COMMAND_EXTRA, EXTRA_DST_KEY | EXTRA_SRC_KEY);
    put(b, COLOR_FORE, 0xaaaa);
    fill(b, CMD_ROP(ROP_SRCCOPY), 3, 3, 50, 15, BY_COMMAND);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_host(const board_t *b)
{
    const uint32_t copy = CMD_ROP(ROP_SRCCOPY);

    begin(b, "2d-host-mono", SRC_HOST, F16, F16);
    fill_host(0x31);
    put(b, COLOR_FORE, 0xf800);
    put(b, COLOR_BACK, 0x07e0);
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_BYTE, .src = MONO, .dx = 2, .dy = 1, .w = 21, .h = 7 });
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_BYTE, .src = MONO, .align = 13, .dx = 30, .dy = 1, .w = 21, .h = 7 });
    host_blt(b, &(host_op_t) { .cmd = copy | CMD_TRANSPARENT, .src = MONO, .align = 5, .stride = 6, .dx = 2, .dy = 12, .w = 27, .h = 9 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-16", SRC_HOST, F16, F16);
    fill_host(0x32);
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_DWORD, .src = F16, .align = 2, .dx = 3, .dy = 2, .w = 11, .h = 6 });
    host_blt(b, &(host_op_t) { .cmd = copy, .src = F16, .align = 2, .stride = 52, .dx = 20, .dy = 9, .w = 23, .h = 10 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-8-24-32", SRC_HOST, F32, F32);
    fill_host(0x33);
    host_blt(b, &(host_op_t) { .cmd = copy, .src = F32, .stride = 64, .dx = 1, .dy = 1, .w = 13, .h = 5 });
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_BYTE, .src = F24, .align = 1, .dx = 20, .dy = 1, .w = 13, .h = 5 });
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_DWORD, .src = F16, .align = 2, .dx = 40, .dy = 1, .w = 13, .h = 5 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-swizzle", "Banshee r1.1 srcFormat bits 21:20", F32, F32);
    fill_host(0x34);
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_DWORD | SWIZZLE_BYTES, .src = F32, .dx = 2, .dy = 2, .w = 12, .h = 5 });
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_DWORD | SWIZZLE_WORDS, .src = F32, .dx = 20, .dy = 2, .w = 12, .h = 5 });
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_DWORD | SWIZZLE_BYTES | SWIZZLE_WORDS, .src = F32, .dx = 40, .dy = 2, .w = 12, .h = 5 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-flip", "Banshee r1.1 command bit 15 on host blts", F16, F16);
    fill_host(0x35);
    host_blt(b, &(host_op_t) { .cmd = copy | CMD_BTT, .format = PACK_DWORD, .src = F16, .dx = 5, .dy = 4, .w = 14, .h = 9 });
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-key", "Banshee r1.1 colorkey registers on a colour host blt", F16, F16);
    fill_host(0x36);
    put(b, SRC_CK_MIN, 0x0000);
    put(b, SRC_CK_MAX, 0x7fff);
    put(b, ROP, (uint32_t) ROP_DST << 8);
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY);
    host_blt(b, &(host_op_t) { .cmd = copy, .format = PACK_DWORD, .src = F16, .dx = 4, .dy = 4, .w = 30, .h = 12 });
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_stretch(const board_t *b)
{
    /* Twice the size only: the spec leaves the rounding of the automatic error term to the chip, and any rounding
       draws each texel twice at that ratio. */
    begin(b, "2d-stretch", "Banshee r1.1 Screen-to-screen Stretch Blt Mode, srcSize", F16, F16);
    stretch(b, CMD_ROP(ROP_SRCCOPY), 3, 2, 5, 4, 2, 2, 10, 8);
    stretch(b, CMD_ROP(ROP_SRCCOPY), 10, 5, 4, 3, 20, 4, 8, 6);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-stretch-convert", "Banshee r1.1 stretch blts with colour translation", F32, F16);
    stretch(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 7, 5, 4, 3, 14, 10);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-stretch", "Banshee r1.1 Host-to-screen Stretch Blt Mode", F16, F16);
    fill_host(0x37);
    host_blt(b, &(host_op_t) { .cmd = CMD_ROP(ROP_SRCCOPY), .format = PACK_DWORD, .src = F16, .dx = 4, .dy = 3, .w = 16, .h = 6, .sw = 8 });
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_lines(const board_t *b)
{
    static const int seg[][4] = {
        { 2,  2,  30, 2  },
        { 40, 4,  10, 4  },
        { 50, 1,  50, 20 },
        { 55, 20, 55, 3  },
        { 3,  6,  15, 18 },
        { 30, 20, 18, 8  },
        { 20, 21, 32, 9  },
        { 45, 8,  35, 18 },
    };

    begin(b, "2d-line", SRC_LINE, F16, F16);
    put(b, COLOR_FORE, 0xffff);
    for (unsigned i = 0; i < sizeof(seg) / sizeof(seg[0]); i++)
        line(b, CMD_ROP(ROP_SRCCOPY) | CMD_LINE, seg[i][0], seg[i][1], seg[i][2], seg[i][3], BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("srcXY takes the endpoint", M(SRC_XY), get(b, SRC_XY));

    begin(b, "2d-polyline", SRC_LINE, F16, F16);
    put(b, COLOR_FORE, 0xffff); /* XOR: a pixel drawn twice would come back */
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 4, 4, 30, 4, BY_LAUNCH);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 30, 4, 30, 16, BY_LAUNCH);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 30, 16, 18, 4, BY_LAUNCH);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 18, 4, 18, 20, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");

    /* the stipple's colours are the source, as 3dfx's 9x driver draws styled pens with source ROPs */
    begin(b, "2d-line-stipple", SRC_STIPPLE, F16, F16);
    put(b, COLOR_FORE, 0xf81f);
    put(b, COLOR_BACK, 0x07e0);
    put(b, LINE_STIPPLE, 0x2b7);    /* 1010110111b */
    put(b, LINE_STYLE, 0x07020904); /* the specification's example */
    line(b, CMD_ROP(ROP_SRCCOPY) | CMD_LINE | CMD_STIPPLE, 1, 1, 62, 1, BY_LAUNCH);
    line(b, CMD_ROP(ROP_SRCCOPY) | CMD_LINE | CMD_STIPPLE, 1, 3, 40, 3, BY_LAUNCH);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_LINE | CMD_STIPPLE, 1, 5, 40, 5, BY_LAUNCH);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("lineStyle keeps the stipple position", M(LINE_STYLE), get(b, LINE_STYLE) & 0x1fff1fff);
    /* transparent, the pattern where the stipple is set */
    set_pattern(b, 0x6d);
    put(b, LINE_STIPPLE, 0x6);
    put(b, LINE_STYLE, 0x02010202);
    line(b, CMD_ROP(ROP_PATCOPY) | CMD_LINE | CMD_STIPPLE | CMD_TRANSPARENT, 3, 7, 50, 7, BY_LAUNCH);
    line(b, CMD_ROP(ROP_SRCCOPY) | CMD_LINE | CMD_STIPPLE | CMD_TRANSPARENT, 5, 8, 20, 23, BY_LAUNCH);
    canvas_check(b, &dst_cv, "transparent pixels differing");
}

/* A trapezoid of two straight sides, h rows from row top, its sides moving sl and sr a row. */
static void
trapezoid(const board_t *b, uint32_t cmd, int top, int xl, int xr, int h, int sl, int sr)
{
    const vertex_t left[2] = {
        { xl,          top     },
        { xl + sl * h, top + h }
    };
    const vertex_t right[2] = {
        { xr,          top     },
        { xr + sr * h, top + h }
    };

    polygon(b, cmd, left, 2, right, 2);
}

static void
check_polygons(const board_t *b)
{
    begin(b, "2d-polyfill", "Banshee r1.1 Polygon Fill Mode", F16, F16);
    put(b, COLOR_FORE, 0x39e7);
    trapezoid(b, CMD_ROP(ROP_SRCCOPY), 2, 4, 20, 10, 0, 0);
    trapezoid(b, CMD_ROP(ROP_SRCCOPY), 3, 32, 40, 9, -1, 1);
    trapezoid(b, CMD_ROP(ROP_SRCCOPY), 14, 52, 52, 8, -1, 1);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-polyfill-pattern", "Banshee r1.1 Polygon Fill Mode with a pattern", F32, F32);
    set_pattern(b, 0x44);
    trapezoid(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_X(1), 1, 10, 30, 10, 1, -1);
    canvas_check(b, &dst_cv, "pixels differing");
}

void
cases_2d_spec(const board_t *b)
{
    check_regs(b);
    check_fills(b);
    check_rops(b);
    check_patterns(b);
    check_blts(b);
    check_convert(b);
    check_colorkeys(b);
    check_host(b);
    check_stretch(b);
    check_lines(b);
    check_polygons(b);
}
