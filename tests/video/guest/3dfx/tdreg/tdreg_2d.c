/* tdreg_2d.c: suites 2d and 2dfifo, the Banshee and Voodoo3 2D engine (tdreg_2d.h). Each case sets the 2D
   registers, draws into a canvas of frame buffer memory away from the display, and compares every pixel of the
   canvas with a model of the engine written from the specification: clipping, the colorkey tests, the four ternary
   ROPs, mono and colour patterns, format conversion, host data packing, stretching, stippled lines and polygon
   edges. Suite 2d writes the registers by MMIO; suite 2dfifo sends the same cases through CMDFIFO 0 as packets of
   types 1 and 2, as 3dfx's drivers send all their 2D work, and adds the packets of types 4 and 5.

   Sources: Banshee spec r1.1 "2D Register Map" to "Launch Area", "Tiled Frame Buffer Access" and "CMDFIFO" (the
   Voodoo3 spec r1.0 chapters are the same). */
#include "tdreg_2d.h"

#define STATUS_BUSY 0x200
#define POLLS       1000000
#define FIFO_BASE   0x700000u /* CMDFIFO 0 for suite 2dfifo, small enough to wrap */
#define FIFO_BYTES  0x4000u

canvas_t dst_cv = { 0x400000, 512, F8, 0, { 0 } };
canvas_t src_cv = { 0x600000, 512, F8, 0, { 0 } };
uint32_t mirror[REGS / 4];
uint8_t  host[HOST_BYTES];

/* ---- pixel formats */

static const struct {
    const char *name;
    uint8_t     bytes;
    uint8_t     code;
    uint8_t     shift[3]; /* red, green, blue; widths of 0 for a palette index */
    uint8_t     width[3];
} formats[] = {
    [MONO] = { "mono", 0, 0, { 0, 0, 0 },  { 0, 0, 0 } },
    [F8]   = { "8",    1, 1, { 0, 0, 0 },  { 0, 0, 0 } },
    [F15]  = { "15",   2, 2, { 10, 5, 0 }, { 5, 5, 5 } },
    [F16]  = { "16",   2, 3, { 11, 5, 0 }, { 5, 6, 5 } },
    [F24]  = { "24",   3, 4, { 16, 8, 0 }, { 8, 8, 8 } },
    [F32]  = { "32",   4, 5, { 16, 8, 0 }, { 8, 8, 8 } },
};

unsigned
fmt_bytes(pixfmt_t f)
{
    return formats[f].bytes;
}

unsigned
fmt_bits(pixfmt_t f)
{
    return formats[f].bytes ? 8u * formats[f].bytes : 1u;
}

const char *
fmt_name(pixfmt_t f)
{
    return formats[f].name;
}

uint32_t
fmt_code(pixfmt_t f)
{
    return (uint32_t) formats[f].code << 16;
}

uint32_t
fmt_mask(pixfmt_t f)
{
    return (formats[f].bytes == 4) ? 0xffffffffu : ((1u << (8 * formats[f].bytes)) - 1);
}

/* Colour translation between RGB formats: each channel widened to 8 bits by repeating its top bits, then narrowed by
   dropping low bits; the bits no channel holds (15 bpp's top bit, 32 bpp's top byte) come out clear. */
uint32_t
convert(uint32_t v, pixfmt_t from, pixfmt_t to)
{
    uint32_t r = 0;

    if (from == to)
        return v;
    for (unsigned c = 0; c < 3; c++) {
        const unsigned wf = formats[from].width[c];
        uint32_t       ch = (v >> formats[from].shift[c]) & ((1u << wf) - 1);

        ch = (ch << (8 - wf)) | (ch >> (2 * wf - 8));
        r |= (ch >> (8 - formats[to].width[c])) << formats[to].shift[c];
    }
    return r;
}

/* A colorkey test: a palette index whole, RGB formats channel by channel, ignoring the bits no channel holds. */
static int
key_pass(uint32_t c, uint32_t lo, uint32_t hi, pixfmt_t f)
{
    if (!formats[f].width[0])
        return (c & 0xff) >= (lo & 0xff) && (c & 0xff) <= (hi & 0xff);
    for (unsigned ch = 0; ch < 3; ch++) {
        const uint32_t m = ((1u << formats[f].width[ch]) - 1) << formats[f].shift[ch];

        if ((c & m) < (lo & m) || (c & m) > (hi & m))
            return 0;
    }
    return 1;
}

uint32_t
xy(int x, int y)
{
    return ((uint32_t) x & 0x1fff) | (((uint32_t) y & 0x1fff) << 16);
}

uint32_t
hash(int x, int y, uint32_t seed)
{
    uint32_t v = ((uint32_t) x * 0x9e3779b1u) ^ ((uint32_t) y * 0x85ebca77u) ^ seed;

    v ^= v >> 15;
    v *= 0x2c1b3c6du;
    v ^= v >> 12;
    return v;
}

/* ---- the transport */

int via_fifo;

enum { PK_NONE,
       PK_REGS,
       PK_LAUNCH,
       PK_RUN };
#define PK_MAX   64
#define PK2_LAST 0x078u /* the last register packet 2 reaches */

/* The packet being gathered: 2 (registers 08h-78h, each above the last), 1 to the launch area, or 1 to a run of
   registers one after another. */
static struct {
    int      kind;
    uint32_t first;
    uint32_t last;
    uint32_t mask; /* packet 2: bit n for register 8 + 4n */
    unsigned n;
    uint32_t v[PK_MAX];
} pk;

static unsigned launch_slot;

void
flush(const board_t *b)
{
    uint32_t header;

    if (!pk.n)
        return;
    if (pk.kind == PK_REGS)
        header = (pk.mask << 3) | 2;
    else
        header = ((uint32_t) pk.n << 16) | ((pk.kind == PK_RUN) ? (1u << 15) : 0) | ((SPACE_2D | (pk.first >> 2)) << 3)
            | 1;
    cf_room(b, pk.n + 1);
    cf_put(b, header);
    for (unsigned i = 0; i < pk.n; i++)
        cf_put(b, pk.v[i]);
    pk.n    = 0;
    pk.kind = PK_NONE;
}

void
send(const board_t *b, uint32_t reg, uint32_t v)
{
    int kind;

    if (!via_fifo) {
        /* the launch area's every word, as the drivers' copies of host data walk it */
        if (reg == LAUNCH)
            reg += 4 * (launch_slot++ & 31);
        reg_write(b, TWOD + reg, v);
        return;
    }
    if (reg >= CLIP0_MIN && reg <= PK2_LAST)
        kind = PK_REGS;
    else if (reg == LAUNCH)
        kind = PK_LAUNCH;
    else
        kind = PK_RUN;
    if (pk.kind != kind || pk.n == PK_MAX || (kind == PK_REGS && reg <= pk.last)
        || (kind == PK_RUN && reg != pk.first + 4 * pk.n))
        flush(b);
    if (!pk.n) {
        pk.kind  = kind;
        pk.first = reg;
        pk.mask  = 0;
    }
    if (kind == PK_REGS)
        pk.mask |= 1u << (reg / 4 - 2);
    pk.last      = reg;
    pk.v[pk.n++] = v;
}

void
put(const board_t *b, uint32_t reg, uint32_t v)
{
    send(b, reg, v);
    if (reg < LAUNCH || reg >= PATTERN)
        M(reg) = v;
    if (reg == PATTERN0_ALIAS || reg == PATTERN1_ALIAS)
        M(PATTERN + reg - PATTERN0_ALIAS) = v;
}

void
launch(const board_t *b, uint32_t v)
{
    send(b, LAUNCH, v);
}

int
engine_idle(const board_t *b)
{
    flush(b);
    for (int i = 0; i < POLLS; i++)
        if (!(reg_read(b, STATUS) & STATUS_BUSY))
            return 1;
    return 0;
}

uint32_t
get(const board_t *b, uint32_t reg)
{
    if (via_fifo)
        engine_idle(b);
    return reg_read(b, TWOD + reg);
}

/* ---- canvases: their pixels through the LFB, below the tile aperture */

static uint32_t
pixel_addr(const canvas_t *c, int x, int y)
{
    const uint32_t xb = (uint32_t) x * fmt_bytes(c->fmt);

    if (c->tiled)
        return c->addr + ((uint32_t) y >> 5) * c->stride * 4096 + (xb >> 7) * 4096 + ((uint32_t) y & 31) * 128
            + (xb & 127);
    return c->addr + (uint32_t) y * c->stride + xb;
}

static uint32_t
fb_get(const board_t *b, const canvas_t *c, int x, int y)
{
    const uint32_t a = pixel_addr(c, x, y);
    uint32_t       v = 0;

    for (unsigned i = 0; i < fmt_bytes(c->fmt); i++)
        v |= (uint32_t) b->lfb[a + i] << (8 * i);
    return v;
}

void
canvas_set(const board_t *b, canvas_t *c, int x, int y, uint32_t v)
{
    const uint32_t a = pixel_addr(c, x, y);

    c->px[y * CW + x] = v & fmt_mask(c->fmt);
    for (unsigned i = 0; i < fmt_bytes(c->fmt); i++)
        b->lfb[a + i] = (uint8_t) (v >> (8 * i));
}

/* Tiled, a canvas row of 32 bpp spans two tiles and its rows two bands of them. */
void
canvas_tile(canvas_t *c, int tiled)
{
    c->tiled  = tiled;
    c->stride = tiled ? (CW * 4 / 128) : 512;
}

static void
canvas_init(const board_t *b, canvas_t *c, pixfmt_t f, uint32_t seed)
{
    c->fmt = f;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++)
            canvas_set(b, c, x, y, hash(x, y, seed));
}

/* One check per case: the pixels of the canvas that differ from the model, with the first few named. */
void
canvas_check(const board_t *b, const canvas_t *c, const char *what)
{
    unsigned bad = 0;

    if (!engine_idle(b)) {
        tdr_check("engine idle", 1, 0);
        return;
    }
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            const uint32_t want = c->px[y * CW + x];
            const uint32_t got  = fb_get(b, c, x, y);

            if (want != got && bad++ < 4)
                tdr_note("  pixel %d,%d want %08x got %08x", x, y, want, got);
        }
    tdr_check(what, 0, bad);
}

/* ---- the engine's model */

/* The ternary ROP: result bit i of each pixel is bit (p s d) of the code. */
static uint32_t
rop3(uint32_t code, uint32_t p, uint32_t s, uint32_t d)
{
    uint32_t r = 0;

    for (unsigned i = 0; i < 8; i++)
        if (code & (1u << i))
            r |= ((i & 4) ? p : ~p) & ((i & 2) ? s : ~s) & ((i & 1) ? d : ~d);
    return r;
}

static int
clip_in(int x, int y)
{
    const int      set = (M(COMMAND) & CMD_CLIP1) ? 1 : 0;
    const uint32_t lo  = set ? M(CLIP1_MIN) : M(CLIP0_MIN);
    const uint32_t hi  = set ? M(CLIP1_MAX) : M(CLIP0_MAX);

    return x >= (int) (lo & 0xfff) && x < (int) (hi & 0xfff) && y >= (int) ((lo >> 16) & 0xfff)
        && y < (int) ((hi >> 16) & 0xfff);
}

/* The pattern pixel for destination (x, y): pattern pixel (x + x offset, y + y offset); 0 when a transparent mono
   pattern leaves the pixel alone. */
static int
pattern_px(int x, int y, pixfmt_t f, uint32_t *p)
{
    const uint32_t cmd   = M(COMMAND);
    const unsigned bytes = fmt_bytes(f);
    const int      px    = (x + (int) ((cmd >> 17) & 7)) & 7;
    int            py    = (y + (int) ((cmd >> 20) & 7)) & 7;

    if (M(COMMAND_EXTRA) & EXTRA_PAT_ROW0)
        py = 0;
    if (cmd & CMD_PAT_MONO) {
        const int on = (M(PATTERN + (py >> 2) * 4) >> (8 * (py & 3) + 7 - px)) & 1;

        *p = on ? M(COLOR_FORE) : M(COLOR_BACK);
        return on || !(cmd & CMD_TRANSPARENT);
    }
    *p = 0;
    for (unsigned i = 0; i < bytes; i++) {
        const unsigned byte = (unsigned) (py * 8 + px) * bytes + i;

        *p |= ((M(PATTERN + (byte & ~3u)) >> (8 * (byte & 3))) & 0xff) << (8 * i);
    }
    return 1;
}

/* One destination pixel: clipping, a transparent mono pattern, the colorkey tests picking the ROP, then the ROP of
   the 8 x 8 pattern, the source and the destination. */
void
ref_pixel(int x, int y, uint32_t s, int src_pass)
{
    canvas_t *c = &dst_cv;
    uint32_t  p;
    uint32_t  d;
    uint32_t  code;
    int       k;

    if (x < 0 || y < 0 || x >= CW || y >= CH || !clip_in(x, y) || !pattern_px(x, y, c->fmt, &p))
        return;
    d = c->px[y * CW + x];
    k = (src_pass ? 2 : 0)
        | (((M(COMMAND_EXTRA) & EXTRA_DST_KEY) && key_pass(d, M(DST_CK_MIN), M(DST_CK_MAX), c->fmt)) ? 1 : 0);
    code              = k ? ((M(ROP) >> (8 * (k - 1))) & 0xff) : (M(COMMAND) >> 24);
    c->px[y * CW + x] = rop3(code, p, s, d) & fmt_mask(c->fmt);
}

/* A mono source pixel: colorFore where set, colorBack where clear unless the command is transparent. */
void
ref_mono(int x, int y, int on)
{
    if (on || !(M(COMMAND) & CMD_TRANSPARENT))
        ref_pixel(x, y, on ? M(COLOR_FORE) : M(COLOR_BACK), 0);
}

int
src_key(uint32_t raw, pixfmt_t f)
{
    return (M(COMMAND_EXTRA) & EXTRA_SRC_KEY) && key_pass(raw, M(SRC_CK_MIN), M(SRC_CK_MAX), f);
}

/* Command bits 11:10: dstXY moves on by the rectangle after a blt or fill. */
void
ref_advance(void)
{
    const uint32_t size = M(DST_SIZE);
    int            x    = (int) (M(DST_XY) & 0x1fff);
    int            y    = (int) ((M(DST_XY) >> 16) & 0x1fff);

    if (M(COMMAND) & CMD_INC_X)
        x += (int) (size & 0x1fff);
    if (M(COMMAND) & CMD_INC_Y)
        y += (int) ((size >> 16) & 0x1fff);
    M(DST_XY) = xy(x, y);
}

/* ---- set-up */

void
bind(const board_t *b, uint32_t base_reg, uint32_t format_reg, const canvas_t *c)
{
    put(b, base_reg, c->addr | (c->tiled ? BASE_TILED : 0));
    put(b, format_reg, c->stride | fmt_code(c->fmt));
}

/* Every register a case may lean on back to a neutral value, in ascending order, and both canvases bound. */
static void
engine_reset(const board_t *b)
{
    static const uint32_t neutral[][2] = {
        { CLIP0_MIN,     0          },
        { CLIP0_MAX,     0x0fff0fff },
        { SRC_CK_MIN,    0          },
        { SRC_CK_MAX,    0          },
        { DST_CK_MIN,    0          },
        { DST_CK_MAX,    0          },
        { BRES_ERROR0,   0          },
        { BRES_ERROR1,   0          },
        { ROP,           0          },
        { COMMAND_EXTRA, 0          },
        { LINE_STIPPLE,  0xffffffff },
        { LINE_STYLE,    0x1f00     },
        { CLIP1_MIN,     0          },
        { CLIP1_MAX,     0x0fff0fff },
        { SRC_SIZE,      0          },
        { SRC_XY,        0          },
        { COLOR_BACK,    0          },
        { COLOR_FORE,    0          },
        { DST_SIZE,      0          },
        { DST_XY,        0          },
        { COMMAND,       CMD_NOP    },
    };

    for (unsigned i = 0; i < sizeof(neutral) / sizeof(neutral[0]); i++)
        put(b, neutral[i][0], neutral[i][1]);
    bind(b, DST_BASE, DST_FORMAT, &dst_cv);
    bind(b, SRC_BASE, SRC_FORMAT, &src_cv);
}

void
case_open(const char *id, const char *source)
{
    static char name[48];

    if (via_fifo && !strncmp(id, "2d-", 3))
        fmt(name, sizeof(name), "2d-fifo-%s", id + 3);
    else
        fmt(name, sizeof(name), "%s", id);
    tdr_case(name, source);
}

void
begin(const board_t *b, const char *id, const char *source, pixfmt_t dst, pixfmt_t src)
{
    engine_idle(b);
    case_open(id, source);
    canvas_init(b, &dst_cv, dst, hash((int) dst, (int) src, 0x2d));
    canvas_init(b, &src_cv, src, hash((int) src, (int) dst, 0x5c));
    engine_reset(b);
}

void
set_pattern(const board_t *b, uint32_t seed)
{
    for (unsigned i = 0; i < 64; i++)
        put(b, PATTERN + 4 * i, hash((int) i, 0, seed));
}

void
fill_host(uint32_t seed)
{
    for (unsigned i = 0; i < HOST_BYTES; i++)
        host[i] = (uint8_t) hash((int) i, 4, seed);
}

/* ---- operations */

/* Rectangle fill, started by the command register or by a launch-area write of its position. */
void
fill(const board_t *b, uint32_t cmd, int x, int y, int w, int h, start_t start)
{
    put(b, DST_SIZE, xy(w, h));
    if (start == BY_LAUNCH) {
        put(b, COMMAND, cmd | CMD_FILL);
        launch(b, xy(x, y));
        M(DST_XY) = xy(x, y);
    } else {
        put(b, DST_XY, xy(x, y));
        put(b, COMMAND, cmd | CMD_FILL | CMD_INITIATE);
    }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            ref_pixel(x + i, y + j, M(COLOR_FORE), 0);
    ref_advance();
}

/* Screen-to-screen blt of w x h from (sx, sy) to (dx, dy) of the top-left corners; the direction bits pick the
   corner the registers name and the order the pixels go in. Started by a launch, the launch is srcXY. The model reads
   each source pixel as the walk finds it: a copy onto itself in the direction it moves repeats the rows it has just
   written, as 3dfx's 2000 driver repeats a gradient's rows. */
void
blt(const board_t *b, uint32_t cmd, int sx, int sy, int dx, int dy, int w, int h, const canvas_t *src, start_t start)
{
    const int cx = (cmd & CMD_RTL) ? w - 1 : 0;
    const int cy = (cmd & CMD_BTT) ? h - 1 : 0;

    put(b, DST_SIZE, xy(w, h));
    if (start == BY_LAUNCH) {
        put(b, DST_XY, xy(dx + cx, dy + cy));
        put(b, COMMAND, cmd | CMD_BLT);
        launch(b, xy(sx + cx, sy + cy));
        M(SRC_XY) = xy(sx + cx, sy + cy);
    } else {
        put(b, SRC_XY, xy(sx + cx, sy + cy));
        put(b, DST_XY, xy(dx + cx, dy + cy));
        put(b, COMMAND, cmd | CMD_BLT | CMD_INITIATE);
    }
    for (int n = 0; n < h; n++)
        for (int m = 0; m < w; m++) {
            const int      j   = cy ? h - 1 - n : n;
            const int      i   = cx ? w - 1 - m : m;
            const uint32_t raw = src->px[(sy + j) * CW + sx + i];

            ref_pixel(dx + i, dy + j, convert(raw, src->fmt, dst_cv.fmt), src_key(raw, src->fmt));
        }
    ref_advance();
}

/* Screen-to-screen stretch of sw x sh at (sx, sy) onto dw x dh at (dx, dy): ratios whose every rounding picks the
   same source pixels (whole multiples, one source row, or a source of uniform blocks). Bottom to top, srcXY and dstXY
   name the bottom rows. */
void
stretch(const board_t *b, uint32_t cmd, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh)
{
    const int btt = (cmd & CMD_BTT) ? 1 : 0;

    put(b, SRC_SIZE, xy(sw, sh));
    put(b, DST_SIZE, xy(dw, dh));
    put(b, SRC_XY, xy(sx, sy + btt * (sh - 1)));
    put(b, DST_XY, xy(dx, dy + btt * (dh - 1)));
    put(b, COMMAND, cmd | CMD_STRETCH | CMD_INITIATE);
    for (int j = 0; j < dh; j++)
        for (int i = 0; i < dw; i++) {
            const uint32_t raw = src_cv.px[(sy + j * sh / dh) * CW + sx + i * sw / dw];

            ref_pixel(dx + i, dy + j, convert(raw, src_cv.fmt, dst_cv.fmt), src_key(raw, src_cv.fmt));
        }
    ref_advance();
}

/* Screen-to-screen blt of a mono bitmap in frame buffer memory at addr, its rows byte-packed (srcFormat 23:22 = 1),
   as the NT and 2000 drivers draw their cached glyphs. */
void
mono_blt(const board_t *b, uint32_t cmd, uint32_t addr, const uint8_t *bits, int pitch, int dx, int dy, int w,
         int h)
{
    engine_idle(b);
    for (int i = 0; i < pitch * h; i++)
        b->lfb[addr + (uint32_t) i] = bits[i];
    put(b, SRC_BASE, addr);
    put(b, SRC_FORMAT, PACK_BYTE | fmt_code(MONO));
    put(b, SRC_XY, 0);
    put(b, DST_SIZE, xy(w, h));
    put(b, DST_XY, xy(dx, dy));
    put(b, COMMAND, cmd | CMD_BLT | CMD_INITIATE);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            ref_mono(dx + i, dy + j, (bits[j * pitch + i / 8] >> (7 - (i & 7))) & 1);
    ref_advance();
}

static uint32_t
host_dword(unsigned i, uint32_t format)
{
    uint32_t v = (uint32_t) host[4 * i] | ((uint32_t) host[4 * i + 1] << 8) | ((uint32_t) host[4 * i + 2] << 16)
        | ((uint32_t) host[4 * i + 3] << 24);

    /* the model reads swizzled data as the chip sees it after undoing the swizzle */
    if (format & SWIZZLE_WORDS)
        v = (v >> 16) | (v << 16);
    if (format & SWIZZLE_BYTES)
        v = ((v & 0xff) << 24) | ((v & 0xff00) << 8) | ((v >> 8) & 0xff00) | (v >> 24);
    return v;
}

/* Host-to-screen blt. Packed, the rows follow each other in the words sent. By the stride, each span starts a word
   of its own, its first pixel as far into it as the last span's plus the stride: the host sends the words of its
   bitmap that hold each row, as its rows lie stride bytes apart. The rows of a stretch are the destination's: the
   host repeats them. Bottom to top, dstXY names the bottom row and the first span lands there. Repeated, only the
   command is written, the blt landing where the last one moved dstXY. */
void
host_blt(const board_t *b, const host_op_t *op)
{
    const uint32_t packing = op->format & PACK_MASK;
    const unsigned bits    = fmt_bits(op->src);
    const unsigned start   = (op->src == MONO) ? ((unsigned) op->align & 31) : 8 * ((unsigned) op->align & 3);
    const int      sw      = op->sw ? op->sw : op->w;
    const int      btt     = (op->cmd & CMD_BTT) ? 1 : 0;
    unsigned       stride  = op->stride;
    int            dx      = op->dx;
    int            dy      = op->dy;
    unsigned       end;

    if (packing == PACK_BYTE)
        stride = ((unsigned) sw * bits + 7) / 8;
    else if (packing == PACK_DWORD)
        stride = ((unsigned) sw * bits + 31) / 32 * 4;
    end = start + (unsigned) (op->h - 1) * stride * 8 + (unsigned) sw * bits;
    if (op->repeat) {
        dx = (int) (M(DST_XY) & 0x1fff);
        dy = (int) ((M(DST_XY) >> 16) & 0x1fff) - btt * (op->h - 1);
    } else {
        put(b, SRC_FORMAT, op->format | fmt_code(op->src) | (packing ? 0 : stride));
        put(b, SRC_SIZE, xy(sw, op->h));
        put(b, SRC_XY, xy(op->align, 0));
        put(b, DST_SIZE, xy(op->w, op->h));
        put(b, DST_XY, xy(dx, dy + btt * (op->h - 1)));
    }
    put(b, COMMAND, op->cmd | ((sw != op->w) ? CMD_HOST_STRETCH : CMD_HOST));
    for (unsigned j = 0; j < (packing ? 1u : (unsigned) op->h); j++) {
        const unsigned row   = start + j * stride * 8;
        const unsigned first = packing ? 0 : row / 32;
        const unsigned last  = packing ? (end - 1) / 32 : (row + (unsigned) sw * bits - 1) / 32;

        for (unsigned i = first; i <= last; i++)
            launch(b, host_dword(i, op->format));
    }
    for (int j = 0; j < op->h; j++) {
        const int y = dy + (btt ? op->h - 1 - j : j);

        for (int i = 0; i < op->w; i++) {
            const unsigned pos = start + (unsigned) j * stride * 8 + (unsigned) (i * sw / op->w) * bits;
            uint32_t       raw = 0;

            if (op->src == MONO) {
                ref_mono(dx + i, y, (host[pos >> 3] >> (7 - (pos & 7))) & 1);
                continue;
            }
            for (unsigned k = 0; k < fmt_bytes(op->src); k++)
                raw |= (uint32_t) host[(pos >> 3) + k] << (8 * k);
            ref_pixel(dx + i, y, convert(raw, op->src, dst_cv.fmt), src_key(raw, op->src));
        }
    }
    ref_advance();
}

/* The stipple state of lineStyle, stepped one pixel as the specification's pseudo-code steps it. */
static int
stipple_step(void)
{
    uint32_t       style  = M(LINE_STYLE);
    const unsigned repeat = style & 0xff;
    const unsigned size   = (style >> 8) & 0x1f;
    unsigned       frac   = (style >> 16) & 0xff;
    unsigned       bit    = (style >> 24) & 0x1f;
    const int      on     = (M(LINE_STIPPLE) >> bit) & 1;

    if (frac == repeat) {
        frac = 0;
        bit  = (bit == size) ? 0 : bit + 1;
    } else
        frac++;
    M(LINE_STYLE) = (style & 0x1fff) | (frac << 16) | (bit << 24);
    return on;
}

/* A line from (x0, y0) to (x1, y1): horizontal, vertical or diagonal, so every pixel is the specification's own.
   Line mode draws both ends, polyline all but the last; srcXY then moves to the end. Started by a launch, it is the
   end; started by the command, dstXY is. The source is colorFore, or a stipple's colorFore and colorBack as 3dfx's 9x
   driver draws styled pens with source ROPs; the pattern stays the 8 x 8 pattern. */
void
line(const board_t *b, uint32_t cmd, int x0, int y0, int x1, int y1, start_t start)
{
    const int dx   = (x1 > x0) - (x1 < x0);
    const int dy   = (y1 > y0) - (y1 < y0);
    const int n    = (x1 - x0) * dx > (y1 - y0) * dy ? (x1 - x0) * dx : (y1 - y0) * dy;
    const int last = (cmd & CMD_MODE) == CMD_LINE;

    /* a segment that starts where the last ended leans on the chip having moved srcXY there */
    if (M(SRC_XY) != xy(x0, y0))
        put(b, SRC_XY, xy(x0, y0));
    if (start == BY_COMMAND) {
        put(b, DST_XY, xy(x1, y1));
        put(b, COMMAND, cmd | CMD_INITIATE);
    } else {
        if (M(COMMAND) != cmd)
            put(b, COMMAND, cmd);
        launch(b, xy(x1, y1));
    }
    M(DST_XY) = xy(x1, y1);
    M(SRC_XY) = xy(x1, y1);
    for (int i = 0; i <= n - !last; i++)
        ref_mono(x0 + i * dx, y0 + i * dy, (cmd & CMD_STIPPLE) ? stipple_step() : 1);
}

/* Where a side of a polygon crosses row y. */
static int
edge_x(const vertex_t *v, int n, int y)
{
    for (int k = 0; k + 1 < n; k++)
        if (y >= v[k].y && y < v[k + 1].y)
            return v[k].x + (v[k + 1].x - v[k].x) * (y - v[k].y) / (v[k + 1].y - v[k].y);
    return v[n - 1].x;
}

/* A polygon: srcXY the top-left vertex, dstXY the top-right one (or the command's bit 8 copying srcXY there), then
   the vertices to the launch area, the left side's next while its last is no lower than the right side's. Spans run
   from the left edge, drawn, to the right edge, not drawn; the top edge is drawn, the bottom edge not. */
void
polygon(const board_t *b, uint32_t cmd, const vertex_t *left, int nl, const vertex_t *right, int nr)
{
    int il = 1;
    int ir = 1;

    put(b, SRC_XY, xy(left[0].x, left[0].y));
    if (left[0].x == right[0].x)
        put(b, COMMAND, cmd | CMD_POLYFILL | CMD_INITIATE);
    else {
        put(b, DST_XY, xy(right[0].x, right[0].y));
        put(b, COMMAND, cmd | CMD_POLYFILL);
    }
    while (il < nl || ir < nr) {
        if (il < nl && (ir >= nr || left[il - 1].y <= right[ir - 1].y)) {
            launch(b, xy(left[il].x, left[il].y));
            il++;
        } else {
            launch(b, xy(right[ir].x, right[ir].y));
            ir++;
        }
    }
    M(SRC_XY) = xy(left[nl - 1].x, left[nl - 1].y);
    M(DST_XY) = xy(right[nr - 1].x, right[nr - 1].y);
    for (int y = left[0].y; y < left[nl - 1].y; y++)
        for (int x = edge_x(left, nl, y); x < edge_x(right, nr, y); x++)
            ref_pixel(x, y, M(COLOR_FORE), 0);
}

/* ---- the suites */

static void
run(board_t *b, int fifo)
{
    const uint32_t lfb_config = reg_read(b, 0x0c);

    /* lfbMemoryConfig 12:0: the tile aperture starts at the top of the LFB, so the canvases are linear */
    reg_write(b, 0x0c, lfb_config | 0x1fff);
    if (fifo)
        cf_open(b, FIFO_BASE, FIFO_BYTES);
    via_fifo = fifo;
    cases_2d_spec(b);
    cases_2d_drv(b);
    if (fifo)
        cases_2d_fifo(b);
    engine_idle(b);
    via_fifo = 0;
    if (fifo)
        cf_close(b);
    reg_write(b, 0x0c, lfb_config);
}

static void
run_mmio(board_t *b)
{
    run(b, 0);
}

static void
run_fifo(board_t *b)
{
    run(b, 1);
}

const suite_t suite_2d     = { "2d", CHIPS_H3, run_mmio };
const suite_t suite_2dfifo = { "2dfifo", CHIPS_H3, run_fifo };
