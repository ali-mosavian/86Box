/* tdreg_2d.c: suite 2d, the Banshee and Voodoo3 2D engine. Each case sets the 2D registers, draws into a canvas of
   frame buffer memory away from the display, and compares every pixel of the canvas with a model of the engine
   written from the specification: clipping, the colorkey tests, the four ternary ROPs, mono and colour patterns,
   format conversion, host data packing, stretching, stippled lines and polygon edges. The register read-back case
   holds the registers to the bit fields the specification gives them.

   Sources: Banshee spec r1.1 "2D Register Map" to "Launch Area" (the Voodoo3 spec r1.0 chapter is the same). */
#include "tdreg.h"

#define TWOD             0x100000u /* the 2D registers in BAR0 */
#define STATUS           0x000
#define CLIP0_MIN        0x008
#define CLIP0_MAX        0x00c
#define DST_BASE         0x010
#define DST_FORMAT       0x014
#define SRC_CK_MIN       0x018
#define SRC_CK_MAX       0x01c
#define DST_CK_MIN       0x020
#define DST_CK_MAX       0x024
#define BRES_ERROR0      0x028
#define BRES_ERROR1      0x02c
#define ROP              0x030
#define SRC_BASE         0x034
#define COMMAND_EXTRA    0x038
#define LINE_STIPPLE     0x03c
#define LINE_STYLE       0x040
#define PATTERN0_ALIAS   0x044
#define PATTERN1_ALIAS   0x048
#define CLIP1_MIN        0x04c
#define CLIP1_MAX        0x050
#define SRC_FORMAT       0x054
#define SRC_SIZE         0x058
#define SRC_XY           0x05c
#define COLOR_BACK       0x060
#define COLOR_FORE       0x064
#define DST_SIZE         0x068
#define DST_XY           0x06c
#define COMMAND          0x070
#define LAUNCH           0x080
#define PATTERN          0x100
#define REGS             0x200

#define CMD_NOP          0u
#define CMD_BLT          1u
#define CMD_STRETCH      2u
#define CMD_HOST         3u
#define CMD_HOST_STRETCH 4u
#define CMD_FILL         5u
#define CMD_LINE         6u
#define CMD_POLYLINE     7u
#define CMD_POLYFILL     8u
#define CMD_INITIATE     (1u << 8)
#define CMD_REVERSIBLE   (1u << 9)
#define CMD_INC_X        (1u << 10)
#define CMD_INC_Y        (1u << 11)
#define CMD_STIPPLE      (1u << 12)
#define CMD_PAT_MONO     (1u << 13)
#define CMD_RTL          (1u << 14)
#define CMD_BTT          (1u << 15)
#define CMD_TRANSPARENT  (1u << 16)
#define CMD_PAT_X(x)     ((uint32_t) (x) << 17)
#define CMD_PAT_Y(y)     ((uint32_t) (y) << 20)
#define CMD_CLIP1        (1u << 23)
#define CMD_ROP(r)       ((uint32_t) (r) << 24)

#define EXTRA_SRC_KEY    0x1u
#define EXTRA_DST_KEY    0x2u
#define EXTRA_PAT_ROW0   0x8u

#define SRC_MONO         0u
#define SWIZZLE_BYTES    (1u << 20)
#define SWIZZLE_WORDS    (1u << 21)
#define PACK_BYTE        (1u << 22)
#define PACK_DWORD       (3u << 22)
#define PACK_MASK        (3u << 22)

#define ROP_SRCCOPY      0xcc
#define ROP_PATCOPY      0xf0
#define ROP_DST          0xaa
#define ROP_SRCINVERT    0x66

#define STATUS_BUSY      0x200
#define POLLS            1000000

/* The canvas: CW x CH pixels of a surface in frame buffer memory, and the pixels the engine should leave there. */
#define CW 64
#define CH 24

typedef struct canvas_t {
    uint32_t addr;   /* frame buffer offset of pixel (0, 0) */
    uint32_t stride; /* bytes */
    unsigned bpp;    /* bytes per pixel */
    uint32_t px[CW * CH];
} canvas_t;

static canvas_t dst_cv = { 0x400000, 512, 1, { 0 } };
static canvas_t src_cv = { 0x600000, 512, 1, { 0 } };
static uint32_t mirror[REGS / 4]; /* the registers as this suite wrote them, and as the model leaves them */

#define M(reg) mirror[(reg) >> 2]

static uint32_t
xy(int x, int y)
{
    return ((uint32_t) x & 0x1fff) | (((uint32_t) y & 0x1fff) << 16);
}

static uint32_t
mask_of(unsigned bpp)
{
    return (bpp == 4) ? 0xffffffffu : ((1u << (8 * bpp)) - 1);
}

/* dstFormat and srcFormat 19:16 */
static uint32_t
format_code(unsigned bpp)
{
    static const uint8_t codes[5] = { 0, 1, 3, 4, 5 };
    return (uint32_t) codes[bpp] << 16;
}

static void
put(const board_t *b, uint32_t reg, uint32_t v)
{
    reg_write(b, TWOD + reg, v);
    if (reg < LAUNCH || reg >= PATTERN)
        M(reg) = v;
    if (reg == PATTERN0_ALIAS || reg == PATTERN1_ALIAS)
        M(PATTERN + reg - PATTERN0_ALIAS) = v;
}

static uint32_t
get(const board_t *b, uint32_t reg)
{
    return reg_read(b, TWOD + reg);
}

static int
engine_idle(const board_t *b)
{
    for (int i = 0; i < POLLS; i++)
        if (!(reg_read(b, STATUS) & STATUS_BUSY))
            return 1;
    return 0;
}

/* ---- frame buffer pixels through the LFB, below the tile aperture */

static uint32_t
fb_get(const board_t *b, const canvas_t *c, int x, int y)
{
    const uint32_t a = c->addr + (uint32_t) y * c->stride + (uint32_t) x * c->bpp;
    uint32_t       v = 0;

    for (unsigned i = 0; i < c->bpp; i++)
        v |= (uint32_t) b->lfb[a + i] << (8 * i);
    return v;
}

static void
fb_put(const board_t *b, const canvas_t *c, int x, int y, uint32_t v)
{
    const uint32_t a = c->addr + (uint32_t) y * c->stride + (uint32_t) x * c->bpp;

    for (unsigned i = 0; i < c->bpp; i++)
        b->lfb[a + i] = (uint8_t) (v >> (8 * i));
}

static uint32_t
hash(int x, int y, uint32_t seed)
{
    uint32_t v = ((uint32_t) x * 0x9e3779b1u) ^ ((uint32_t) y * 0x85ebca77u) ^ seed;

    v ^= v >> 15;
    v *= 0x2c1b3c6du;
    v ^= v >> 12;
    return v;
}

/* Fills the canvas with noise, in the frame buffer and in the model. */
static void
canvas_init(const board_t *b, canvas_t *c, unsigned bpp, uint32_t seed)
{
    c->bpp = bpp;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            c->px[y * CW + x] = hash(x, y, seed) & mask_of(bpp);
            fb_put(b, c, x, y, c->px[y * CW + x]);
        }
}

/* One check per case: the pixels of the canvas that differ from the model, with the first few named. */
static void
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

/* A colorkey test: an 8 bpp index directly, RGB formats channel by channel, 32 bpp without its top byte. */
static int
key_pass(uint32_t c, uint32_t lo, uint32_t hi, unsigned bpp)
{
    static const uint32_t index[]  = { 0xff, 0 };
    static const uint32_t rgb565[] = { 0xf800, 0x07e0, 0x001f, 0 };
    static const uint32_t rgb888[] = { 0xff0000, 0x00ff00, 0x0000ff, 0 };
    const uint32_t       *m        = (bpp == 1) ? index : ((bpp == 2) ? rgb565 : rgb888);

    for (; *m; m++)
        if ((c & *m) < (lo & *m) || (c & *m) > (hi & *m))
            return 0;
    return 1;
}

/* Colour translation: 16 bpp widens by replicating each channel's top bits, narrowing drops low bits, 32 bpp gets a
   zero alpha. */
static uint32_t
convert(uint32_t v, unsigned from, unsigned to)
{
    uint32_t r, g, bl;

    if (from == to)
        return v;
    if (from == 2) {
        r  = (v >> 11) & 0x1f;
        g  = (v >> 5) & 0x3f;
        bl = v & 0x1f;
        r  = (r << 3) | (r >> 2);
        g  = (g << 2) | (g >> 4);
        bl = (bl << 3) | (bl >> 2);
    } else {
        r  = (v >> 16) & 0xff;
        g  = (v >> 8) & 0xff;
        bl = v & 0xff;
    }
    if (to == 2)
        return ((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3);
    return (r << 16) | (g << 8) | bl;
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
pattern_px(int x, int y, unsigned bpp, uint32_t *p)
{
    const uint32_t cmd = M(COMMAND);
    const int      px  = (x + (int) ((cmd >> 17) & 7)) & 7;
    int            py  = (y + (int) ((cmd >> 20) & 7)) & 7;

    if (M(COMMAND_EXTRA) & EXTRA_PAT_ROW0)
        py = 0;
    if (cmd & CMD_PAT_MONO) {
        const int on = (M(PATTERN + (py >> 2) * 4) >> (8 * (py & 3) + 7 - px)) & 1;

        *p = on ? M(COLOR_FORE) : M(COLOR_BACK);
        return on || !(cmd & CMD_TRANSPARENT);
    }
    *p = 0;
    for (unsigned i = 0; i < bpp; i++) {
        const unsigned byte = (unsigned) (py * 8 + px) * bpp + i;

        *p |= ((M(PATTERN + (byte & ~3u)) >> (8 * (byte & 3))) & 0xff) << (8 * i);
    }
    return 1;
}

/* One destination pixel: clipping, transparency, the colorkey tests picking the ROP, then the ROP. The pattern is
   the 8 x 8 pattern's pixel, or a stippled line's colour where line_p is given. */
static void
ref_pixel(int x, int y, uint32_t s, int src_pass, const uint32_t *line_p)
{
    canvas_t *c = &dst_cv;
    uint32_t  p;
    uint32_t  d;
    uint32_t  code;
    int       k;

    if (x < 0 || y < 0 || x >= CW || y >= CH || !clip_in(x, y))
        return;
    if (line_p)
        p = *line_p;
    else if (!pattern_px(x, y, c->bpp, &p))
        return;
    d = c->px[y * CW + x];
    k = (src_pass ? 2 : 0)
        | (((M(COMMAND_EXTRA) & EXTRA_DST_KEY) && key_pass(d, M(DST_CK_MIN), M(DST_CK_MAX), c->bpp)) ? 1 : 0);
    code              = k ? ((M(ROP) >> (8 * (k - 1))) & 0xff) : (M(COMMAND) >> 24);
    c->px[y * CW + x] = rop3(code, p, s, d) & mask_of(c->bpp);
}

static int
src_key(uint32_t raw, unsigned bpp)
{
    return (M(COMMAND_EXTRA) & EXTRA_SRC_KEY) && key_pass(raw, M(SRC_CK_MIN), M(SRC_CK_MAX), bpp);
}

/* Command bits 11:10: dstXY moves on by the rectangle after a blt or fill. */
static void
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

static void
bind(const board_t *b, uint32_t base_reg, uint32_t format_reg, const canvas_t *c)
{
    put(b, base_reg, c->addr);
    put(b, format_reg, c->stride | format_code(c->bpp));
}

/* Every register a case may lean on back to a neutral value, and both canvases bound. */
static void
engine_reset(const board_t *b)
{
    static const uint32_t neutral[][2] = {
        { CLIP0_MIN,     0          },
        { CLIP0_MAX,     0x0fff0fff },
        { CLIP1_MIN,     0          },
        { CLIP1_MAX,     0x0fff0fff },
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
        { SRC_XY,        0          },
        { DST_XY,        0          },
        { SRC_SIZE,      0          },
        { DST_SIZE,      0          },
        { COLOR_BACK,    0          },
        { COLOR_FORE,    0          },
        { COMMAND,       CMD_NOP    },
    };

    for (unsigned i = 0; i < sizeof(neutral) / sizeof(neutral[0]); i++)
        put(b, neutral[i][0], neutral[i][1]);
    bind(b, DST_BASE, DST_FORMAT, &dst_cv);
    bind(b, SRC_BASE, SRC_FORMAT, &src_cv);
}

/* A case: canvases of the given depths filled with noise, the engine neutral. */
static void
begin(const board_t *b, const char *id, const char *source, unsigned dst_bpp, unsigned src_bpp)
{
    tdr_case(id, source);
    canvas_init(b, &dst_cv, dst_bpp, hash(dst_bpp, src_bpp, 0x2d));
    canvas_init(b, &src_cv, src_bpp, hash(src_bpp, dst_bpp, 0x5c));
    engine_reset(b);
}

static void
set_pattern(const board_t *b, uint32_t seed)
{
    for (unsigned i = 0; i < 64; i++)
        put(b, PATTERN + 4 * i, hash((int) i, 0, seed));
}

/* ---- operations: each drives the chip and the model alike */

/* Rectangle fill, started by the command register or by a launch-area write of its position. */
static void
fill(const board_t *b, uint32_t cmd, int x, int y, int w, int h, int launch)
{
    put(b, DST_SIZE, xy(w, h));
    if (launch) {
        put(b, COMMAND, cmd | CMD_FILL);
        reg_write(b, TWOD + LAUNCH, xy(x, y));
        M(DST_XY) = xy(x, y);
    } else {
        put(b, DST_XY, xy(x, y));
        put(b, COMMAND, cmd | CMD_FILL | CMD_INITIATE);
    }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            ref_pixel(x + i, y + j, M(COLOR_FORE), 0, NULL);
    ref_advance();
}

/* Screen-to-screen blt of w x h from (sx, sy) to (dx, dy) of the top-left corners; the direction bits pick the
   corner the registers name. The model reads the whole source first, as the directions make the chip do. */
static void
blt(const board_t *b, uint32_t cmd, int sx, int sy, int dx, int dy, int w, int h, const canvas_t *src)
{
    static uint32_t tmp[CW * CH];
    const int       cx = (cmd & CMD_RTL) ? w - 1 : 0;
    const int       cy = (cmd & CMD_BTT) ? h - 1 : 0;

    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            tmp[j * w + i] = src->px[(sy + j) * CW + sx + i];
    put(b, DST_SIZE, xy(w, h));
    put(b, SRC_XY, xy(sx + cx, sy + cy));
    put(b, DST_XY, xy(dx + cx, dy + cy));
    put(b, COMMAND, cmd | CMD_BLT | CMD_INITIATE);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const uint32_t raw = tmp[j * w + i];

            ref_pixel(dx + i, dy + j, convert(raw, src->bpp, dst_cv.bpp), src_key(raw, src->bpp), NULL);
        }
    ref_advance();
}

/* Screen-to-screen stretch of sw x sh at (sx, sy) onto dw x dh at (dx, dy), whole multiples only. */
static void
stretch(const board_t *b, uint32_t cmd, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh)
{
    put(b, SRC_SIZE, xy(sw, sh));
    put(b, DST_SIZE, xy(dw, dh));
    put(b, SRC_XY, xy(sx, sy));
    put(b, DST_XY, xy(dx, dy));
    put(b, COMMAND, cmd | CMD_STRETCH | CMD_INITIATE);
    for (int j = 0; j < dh; j++)
        for (int i = 0; i < dw; i++) {
            const uint32_t raw = src_cv.px[(sy + j * sh / dh) * CW + sx + i * sw / dw];

            ref_pixel(dx + i, dy + j, convert(raw, src_cv.bpp, dst_cv.bpp), src_key(raw, src_cv.bpp), NULL);
        }
}

/* Host data: the bytes a host blt sends, in launch-area order. */
#define HOST_BYTES 2048
static uint8_t host[HOST_BYTES];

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

/* Host-to-screen blt of w x h to (dx, dy) from sw source pixels a row: source format src_bpp (0 mono), the first
   pixel at bit or byte align of the first dword. Packed, the rows follow each other in the words sent. By the stride,
   each span starts a word of its own, its first pixel as far into it as the last span's plus the stride: the host
   sends the words of its bitmap that hold each row, as its rows lie stride bytes apart. The rows of a stretch are the
   destination's: the host repeats them. Bottom to top, dstXY names the bottom row and the first span lands there. */
static void
host_blt(const board_t *b, uint32_t cmd, uint32_t pack, unsigned src_bpp, int align, unsigned stride, int dx,
         int dy, int w, int h, int sw)
{
    const uint32_t packing = pack & PACK_MASK;
    const uint32_t format  = pack | (src_bpp ? format_code(src_bpp) : SRC_MONO) | (packing ? 0 : stride);
    const unsigned bits    = src_bpp ? 8 * src_bpp : 1;
    const unsigned start   = src_bpp ? 8 * (unsigned) align : (unsigned) align;
    unsigned       end;

    if (packing == PACK_BYTE)
        stride = ((unsigned) sw * bits + 7) / 8;
    else if (packing == PACK_DWORD)
        stride = ((unsigned) sw * bits + 31) / 32 * 4;
    end = start + (unsigned) (h - 1) * stride * 8 + (unsigned) sw * bits;
    put(b, SRC_FORMAT, format);
    put(b, SRC_SIZE, xy(sw, h));
    put(b, DST_SIZE, xy(w, h));
    put(b, SRC_XY, xy(align, 0));
    put(b, DST_XY, xy(dx, dy + ((cmd & CMD_BTT) ? h - 1 : 0)));
    put(b, COMMAND, cmd | ((sw != w) ? CMD_HOST_STRETCH : CMD_HOST));
    for (unsigned j = 0, sent = 0; j < (packing ? 1u : (unsigned) h); j++) {
        const unsigned first = packing ? 0 : (start + j * stride * 8) / 32;
        const unsigned last  = packing ? (end - 1) / 32 : (start + j * stride * 8 + (unsigned) sw * bits - 1) / 32;

        for (unsigned i = first; i <= last; i++, sent++)
            reg_write(b, TWOD + LAUNCH + ((4 * sent) & 0x7c), host_dword(i, format));
    }
    for (int j = 0; j < h; j++) {
        const int row = (cmd & CMD_BTT) ? h - 1 - j : j;

        for (int i = 0; i < w; i++) {
            const unsigned pos = start + (unsigned) j * stride * 8 + (unsigned) (i * sw / w) * bits;
            uint32_t       raw = 0;

            if (!src_bpp) {
                const int on = (host[pos >> 3] >> (7 - (pos & 7))) & 1;

                if (on || !(cmd & CMD_TRANSPARENT))
                    ref_pixel(dx + i, dy + row, on ? M(COLOR_FORE) : M(COLOR_BACK), 0, NULL);
                continue;
            }
            for (unsigned k = 0; k < src_bpp; k++)
                raw |= (uint32_t) host[(pos >> 3) + k] << (8 * k);
            ref_pixel(dx + i, dy + row, convert(raw, src_bpp, dst_cv.bpp), src_key(raw, src_bpp), NULL);
        }
    }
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

/* A line from srcXY to (x1, y1): horizontal, vertical or diagonal, so every pixel is the specification's own.
   Line mode draws both ends, polyline all but the last; dstXY then moves to srcXY. */
static void
line(const board_t *b, uint32_t cmd, int x0, int y0, int x1, int y1)
{
    const int dx   = (x1 > x0) - (x1 < x0);
    const int dy   = (y1 > y0) - (y1 < y0);
    const int n    = (x1 - x0) * dx > (y1 - y0) * dy ? (x1 - x0) * dx : (y1 - y0) * dy;
    const int last = (cmd & 0xf) == CMD_LINE;

    /* a segment that starts where the last ended leans on the chip having moved dstXY to srcXY */
    if (M(SRC_XY) != xy(x0, y0))
        put(b, SRC_XY, xy(x0, y0));
    if (M(COMMAND) != cmd)
        put(b, COMMAND, cmd);
    reg_write(b, TWOD + LAUNCH, xy(x1, y1));
    M(DST_XY) = xy(x1, y1);
    M(SRC_XY) = xy(x1, y1);
    /* colorFore is the source; a stipple is the pattern, the foreground or the background colour */
    for (int i = 0; i <= n - !last; i++) {
        const int      on = (cmd & CMD_STIPPLE) ? stipple_step() : 1;
        const uint32_t p  = on ? M(COLOR_FORE) : M(COLOR_BACK);

        if (on || !(cmd & CMD_TRANSPARENT))
            ref_pixel(x0 + i * dx, y0 + i * dy, M(COLOR_FORE), 0, (cmd & CMD_STIPPLE) ? &p : NULL);
    }
}

/* ---- cases */

static const char *const SRC_2D   = "Banshee r1.1 2D register map";
static const char *const SRC_ROP  = "Banshee r1.1 rop register and command 31:24";
static const char *const SRC_BLT  = "Banshee r1.1 srcXY/dstXY, command 15:14, Launch Area";
static const char *const SRC_HOST = "Banshee r1.1 srcFormat, srcXY, Host-to-screen Blt Mode";
static const char *const SRC_LINE = "Banshee r1.1 lineStyle, lineStipple, Line and Polyline Mode: colorFore the source";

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

    tdr_case("2d-regs", SRC_2D);
    if (!engine_idle(b)) {
        tdr_skip("engine busy");
        return;
    }
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        const uint32_t probe = hash((int) i, 1, 0x7e9) & regs[i].mask;

        reg_write(b, TWOD + regs[i].reg, probe);
        tdr_check(regs[i].name, probe, get(b, regs[i].reg) & regs[i].mask);
    }
    for (unsigned i = 0; i < 64; i++) {
        const uint32_t probe = hash((int) i, 2, 0x7e9);

        reg_write(b, TWOD + PATTERN + 4 * i, probe);
        if (get(b, PATTERN + 4 * i) != probe && bad++ < 2)
            tdr_note("  colorPattern %u", i);
    }
    tdr_check("colorPattern 0-63 differing", 0, bad);
    reg_write(b, TWOD + COMMAND, CMD_NOP);
}

static void
check_fills(const board_t *b)
{
    static const char *const ids[5] = { "", "2d-fill-8", "2d-fill-16", "2d-fill-24", "2d-fill-32" };

    for (unsigned bpp = 1; bpp <= 4; bpp++) {
        begin(b, ids[bpp], "Banshee r1.1 Rectangle Fill Mode, colorFore", bpp, bpp);
        put(b, COLOR_FORE, 0x89abcdef & mask_of(bpp));
        fill(b, CMD_ROP(ROP_SRCCOPY), 5, 3, 21, 9, 0);
        canvas_check(b, &dst_cv, "pixels differing");
    }

    begin(b, "2d-fill-launch", "Banshee r1.1 command bit 8, rectFillLaunch", 2, 2);
    put(b, COLOR_FORE, 0x1234);
    fill(b, CMD_ROP(ROP_SRCCOPY), 7, 2, 9, 5, 1);
    fill(b, CMD_ROP(ROP_SRCCOPY), 30, 12, 4, 3, 1);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("dstXY from the launch", M(DST_XY), get(b, DST_XY));

    begin(b, "2d-fill-advance", "Banshee r1.1 command bits 11:10", 2, 2);
    put(b, COLOR_FORE, 0x4321);
    put(b, DST_SIZE, xy(6, 4));
    put(b, DST_XY, xy(2, 1));
    for (int i = 0; i < 3; i++) {
        const int x = (int) (M(DST_XY) & 0x1fff);
        const int y = (int) ((M(DST_XY) >> 16) & 0x1fff);

        put(b, COMMAND, CMD_ROP(ROP_SRCCOPY) | CMD_INC_X | CMD_INC_Y | CMD_FILL | CMD_INITIATE);
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < 6; k++)
                ref_pixel(x + k, y + j, M(COLOR_FORE), 0, NULL);
        ref_advance();
    }
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("dstXY after three fills", M(DST_XY), get(b, DST_XY));

    begin(b, "2d-clip", "Banshee r1.1 clip registers: min inclusive, max exclusive; command bit 23", 2, 2);
    put(b, CLIP0_MIN, xy(4, 2));
    put(b, CLIP0_MAX, xy(20, 9));
    put(b, CLIP1_MIN, xy(33, 11));
    put(b, CLIP1_MAX, xy(41, 20));
    put(b, COLOR_FORE, 0x7bef);
    fill(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 30, 14, 0);
    put(b, COLOR_FORE, 0xf00f);
    fill(b, CMD_ROP(ROP_SRCCOPY) | CMD_CLIP1, 28, 8, 30, 15, 0);
    canvas_check(b, &dst_cv, "pixels differing");
}

/* All 256 ternary ROPs, each on a strip of four 8 bpp pixels: a colour pattern, colorFore and the destination. */
static void
check_rops(const board_t *b)
{
    begin(b, "2d-rop-all", SRC_ROP, 1, 1);
    set_pattern(b, 0x3a);
    for (unsigned rop = 0; rop < 256; rop++) {
        put(b, COLOR_FORE, hash((int) rop, 3, 0x11) & 0xff);
        fill(b, CMD_ROP(rop), (int) (rop & 15) * 4, (int) (rop >> 4), 4, 1, 0);
    }
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_patterns(const board_t *b)
{
    static const char *const ids[5] = { "", "2d-pat-color-8", "2d-pat-color-16", "2d-pat-color-24",
                                        "2d-pat-color-32" };

    for (unsigned bpp = 1; bpp <= 4; bpp++) {
        begin(b, ids[bpp], "Banshee r1.1 Pattern Registers, command 22:17", bpp, bpp);
        set_pattern(b, 0x51 + bpp);
        fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_X(3) | CMD_PAT_Y(5), 3, 2, 19, 13, 0);
        canvas_check(b, &dst_cv, "pixels differing");
    }

    begin(b, "2d-pat-mono", "Banshee r1.1 Pattern Registers, command bit 13", 2, 2);
    put(b, PATTERN0_ALIAS, 0x3c66c381);
    put(b, PATTERN1_ALIAS, 0x0ff05aa5);
    put(b, COLOR_FORE, 0xffe0);
    put(b, COLOR_BACK, 0x001f);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_PAT_X(6) | CMD_PAT_Y(1), 1, 1, 25, 18, 0);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_TRANSPARENT, 30, 3, 25, 18, 0);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-pat-row0", "Banshee r1.1 commandExtra bit 3", 4, 4);
    set_pattern(b, 0x77);
    put(b, COMMAND_EXTRA, EXTRA_PAT_ROW0);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_Y(3), 2, 2, 20, 12, 0);
    put(b, PATTERN0_ALIAS, 0x5aa5c33c);
    put(b, COLOR_FORE, 0x00ff8000);
    put(b, COLOR_BACK, 0x000080ff);
    fill(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_MONO | CMD_PAT_Y(6), 30, 2, 20, 12, 0);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_blts(const board_t *b)
{
    static const char *const ids[5] = { "", "2d-blt-8", "2d-blt-16", "2d-blt-24", "2d-blt-32" };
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

    for (unsigned bpp = 1; bpp <= 4; bpp++) {
        begin(b, ids[bpp], SRC_BLT, bpp, bpp);
        blt(b, CMD_ROP(ROP_SRCCOPY), 2, 3, 30, 5, 17, 11, &src_cv);
        canvas_check(b, &dst_cv, "pixels differing");
    }

    for (unsigned i = 0; i < sizeof(overlaps) / sizeof(overlaps[0]); i++) {
        begin(b, "2d-blt-overlap", SRC_BLT, 2, 2);
        put(b, SRC_BASE, dst_cv.addr);
        put(b, SRC_FORMAT, dst_cv.stride | format_code(2));
        blt(b, CMD_ROP(ROP_SRCCOPY) | overlaps[i].dir, 20, 8, 20 + overlaps[i].dx, 8 + overlaps[i].dy, 15, 9,
            &dst_cv);
        canvas_check(b, &dst_cv, overlaps[i].what);
    }

    begin(b, "2d-blt-rop", SRC_ROP, 4, 4);
    set_pattern(b, 0x19);
    blt(b, CMD_ROP(ROP_SRCINVERT), 0, 0, 3, 2, 26, 9, &src_cv);
    blt(b, CMD_ROP(0xb8) | CMD_PAT_X(2), 4, 10, 33, 12, 22, 10, &src_cv); /* (P & S) | (~P & D) by S */
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-blt-clip", "Banshee r1.1 clip registers", 2, 2);
    put(b, CLIP0_MIN, xy(10, 4));
    put(b, CLIP0_MAX, xy(25, 12));
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 5, 2, 30, 18, &src_cv);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_convert(const board_t *b)
{
    static const struct {
        unsigned    from, to;
        const char *id;
    } pairs[] = {
        { 2, 4, "2d-convert-16-32" },
        { 4, 2, "2d-convert-32-16" },
        { 2, 3, "2d-convert-16-24" },
        { 3, 4, "2d-convert-24-32" },
        { 4, 3, "2d-convert-32-24" },
        { 3, 2, "2d-convert-24-16" },
    };

    for (unsigned i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        begin(b, pairs[i].id, "Banshee r1.1 srcFormat: Methods of color translation used for Blts", pairs[i].to,
              pairs[i].from);
        blt(b, CMD_ROP(ROP_SRCCOPY), 1, 2, 6, 4, 40, 15, &src_cv);
        canvas_check(b, &dst_cv, "pixels differing");
    }
}

static void
check_colorkeys(const board_t *b)
{
    /* source pixels in the key keep the destination (ROP 2); others are copied */
    begin(b, "2d-key-src", "Banshee r1.1 colorkey registers, rop register, commandExtra bit 0", 2, 2);
    put(b, SRC_CK_MIN, 0x2000);
    put(b, SRC_CK_MAX, 0xbfff);
    put(b, ROP, (uint32_t) ROP_DST << 8);
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY);
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 4, 3, 50, 18, &src_cv);
    canvas_check(b, &dst_cv, "pixels differing");

    /* destination pixels in the key take the source (ROP 1); others are kept */
    begin(b, "2d-key-dst", "Banshee r1.1 colorkey registers, rop register, commandExtra bit 1", 4, 4);
    put(b, DST_CK_MIN, 0x00204060);
    put(b, DST_CK_MAX, 0x00e0c0a0);
    put(b, ROP, ROP_SRCCOPY);
    put(b, COMMAND_EXTRA, EXTRA_DST_KEY);
    blt(b, CMD_ROP(ROP_DST), 1, 1, 6, 2, 50, 18, &src_cv);
    canvas_check(b, &dst_cv, "pixels differing");

    /* both keys on: each of the four ROPs takes its share of an 8 bpp blt */
    begin(b, "2d-key-both", "Banshee r1.1 rop register: ROP 0-3 by the two colorkey tests", 1, 1);
    put(b, SRC_CK_MIN, 0x40);
    put(b, SRC_CK_MAX, 0xbf);
    put(b, DST_CK_MIN, 0x60);
    put(b, DST_CK_MAX, 0xdf);
    put(b, ROP, 0x33 | (0x66 << 8) | (0x55 << 16)); /* ~S, S ^ D, ~D */
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY | EXTRA_DST_KEY);
    blt(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 2, 1, 60, 22, &src_cv);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-key-fill", "Banshee r1.1 colorkey registers: fills take the destination key", 2, 2);
    put(b, DST_CK_MIN, 0x0000);
    put(b, DST_CK_MAX, 0x7fff);
    put(b, ROP, ROP_DST);
    put(b, COMMAND_EXTRA, EXTRA_DST_KEY | EXTRA_SRC_KEY);
    put(b, COLOR_FORE, 0xaaaa);
    fill(b, CMD_ROP(ROP_SRCCOPY), 3, 3, 50, 15, 0);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
fill_host(uint32_t seed)
{
    for (unsigned i = 0; i < HOST_BYTES; i++)
        host[i] = (uint8_t) hash((int) i, 4, seed);
}

static void
check_host(const board_t *b)
{
    begin(b, "2d-host-mono", SRC_HOST, 2, 2);
    fill_host(0x31);
    put(b, COLOR_FORE, 0xf800);
    put(b, COLOR_BACK, 0x07e0);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_BYTE, 0, 0, 3, 2, 1, 21, 7, 21);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_BYTE, 0, 13, 3, 30, 1, 21, 7, 21);
    host_blt(b, CMD_ROP(ROP_SRCCOPY) | CMD_TRANSPARENT, 0, 0, 5, 6, 2, 12, 27, 9, 27);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-16", SRC_HOST, 2, 2);
    fill_host(0x32);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD, 2, 2, 0, 3, 2, 11, 6, 11);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), 0, 2, 2, 52, 20, 9, 23, 10, 23);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-8-24-32", SRC_HOST, 4, 4);
    fill_host(0x33);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), 0, 4, 0, 64, 1, 1, 13, 5, 13);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_BYTE, 3, 1, 0, 20, 1, 13, 5, 13);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD, 2, 2, 0, 40, 1, 13, 5, 13);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-swizzle", "Banshee r1.1 srcFormat bits 21:20", 4, 4);
    fill_host(0x34);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD | SWIZZLE_BYTES, 4, 0, 0, 2, 2, 12, 5, 12);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD | SWIZZLE_WORDS, 4, 0, 0, 20, 2, 12, 5, 12);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD | SWIZZLE_BYTES | SWIZZLE_WORDS, 4, 0, 0, 40, 2, 12, 5, 12);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-flip", "Banshee r1.1 command bit 15 on host blts", 2, 2);
    fill_host(0x35);
    host_blt(b, CMD_ROP(ROP_SRCCOPY) | CMD_BTT, PACK_DWORD, 2, 0, 0, 5, 4, 14, 9, 14);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-key", "Banshee r1.1 colorkey registers on a colour host blt", 2, 2);
    fill_host(0x36);
    put(b, SRC_CK_MIN, 0x0000);
    put(b, SRC_CK_MAX, 0x7fff);
    put(b, ROP, (uint32_t) ROP_DST << 8);
    put(b, COMMAND_EXTRA, EXTRA_SRC_KEY);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD, 2, 0, 0, 4, 4, 30, 12, 30);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
check_stretch(const board_t *b)
{
    /* Twice the size only: the spec leaves the rounding of the automatic error term to the chip, and any rounding
       draws each texel twice at that ratio. */
    begin(b, "2d-stretch", "Banshee r1.1 Screen-to-screen Stretch Blt Mode, srcSize", 2, 2);
    stretch(b, CMD_ROP(ROP_SRCCOPY), 3, 2, 5, 4, 2, 2, 10, 8);
    stretch(b, CMD_ROP(ROP_SRCCOPY), 10, 5, 4, 3, 20, 4, 8, 6);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-stretch-convert", "Banshee r1.1 stretch blts with colour translation", 4, 2);
    stretch(b, CMD_ROP(ROP_SRCCOPY), 0, 0, 7, 5, 4, 3, 14, 10);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-host-stretch", "Banshee r1.1 Host-to-screen Stretch Blt Mode", 2, 2);
    fill_host(0x37);
    host_blt(b, CMD_ROP(ROP_SRCCOPY), PACK_DWORD, 2, 0, 0, 4, 3, 16, 6, 8);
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

    begin(b, "2d-line", SRC_LINE, 2, 2);
    put(b, COLOR_FORE, 0xffff);
    for (unsigned i = 0; i < sizeof(seg) / sizeof(seg[0]); i++)
        line(b, CMD_ROP(ROP_SRCCOPY) | CMD_LINE, seg[i][0], seg[i][1], seg[i][2], seg[i][3]);
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("srcXY takes the endpoint", M(SRC_XY), get(b, SRC_XY));

    begin(b, "2d-polyline", SRC_LINE, 2, 2);
    put(b, COLOR_FORE, 0xffff); /* XOR: a pixel drawn twice would come back */
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 4, 4, 30, 4);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 30, 4, 30, 16);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 30, 16, 18, 4);
    line(b, CMD_ROP(ROP_SRCINVERT) | CMD_POLYLINE, 18, 4, 18, 20);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-line-stipple", SRC_LINE, 2, 2);
    put(b, COLOR_FORE, 0xf81f);
    put(b, COLOR_BACK, 0x07e0);
    put(b, LINE_STIPPLE, 0x2b7);    /* 1010110111b */
    put(b, LINE_STYLE, 0x07020904); /* the specification's example */
    line(b, CMD_ROP(ROP_PATCOPY) | CMD_LINE | CMD_STIPPLE, 1, 1, 62, 1);
    line(b, CMD_ROP(ROP_PATCOPY) | CMD_LINE | CMD_STIPPLE, 1, 3, 40, 3);
    line(b, CMD_ROP(0x5a) | CMD_LINE | CMD_STIPPLE, 1, 5, 40, 5); /* P ^ D */
    canvas_check(b, &dst_cv, "pixels differing");
    tdr_check("lineStyle keeps the stipple position", M(LINE_STYLE), get(b, LINE_STYLE) & 0x1fff1fff);
    put(b, LINE_STIPPLE, 0x6);
    put(b, LINE_STYLE, 0x02010202);
    line(b, CMD_ROP(ROP_PATCOPY) | CMD_LINE | CMD_STIPPLE | CMD_TRANSPARENT, 3, 7, 50, 7);
    line(b, CMD_ROP(ROP_SRCCOPY) | CMD_LINE | CMD_STIPPLE | CMD_TRANSPARENT, 5, 8, 20, 23);
    canvas_check(b, &dst_cv, "transparent pixels differing");
}

/* A polygon whose edges are vertical or diagonal: spans from the left edge, drawn, to the right edge, not drawn; the
   top edge drawn, the bottom edge not. */
static void
polygon(const board_t *b, uint32_t cmd, int top, int xl, int xr, int h, int sl, int sr)
{
    put(b, SRC_XY, xy(xl, top));
    if (xl == xr)
        put(b, COMMAND, cmd | CMD_POLYFILL | CMD_INITIATE); /* srcXY to dstXY */
    else {
        put(b, DST_XY, xy(xr, top));
        put(b, COMMAND, cmd | CMD_POLYFILL);
    }
    reg_write(b, TWOD + LAUNCH, xy(xl + sl * h, top + h));
    reg_write(b, TWOD + LAUNCH, xy(xr + sr * h, top + h));
    for (int j = 0; j < h; j++)
        for (int x = xl + sl * j; x < xr + sr * j; x++)
            ref_pixel(x, top + j, M(COLOR_FORE), 0, NULL);
}

static void
check_polygons(const board_t *b)
{
    begin(b, "2d-polyfill", "Banshee r1.1 Polygon Fill Mode", 2, 2);
    put(b, COLOR_FORE, 0x39e7);
    polygon(b, CMD_ROP(ROP_SRCCOPY), 2, 4, 20, 10, 0, 0);
    polygon(b, CMD_ROP(ROP_SRCCOPY), 3, 32, 40, 9, -1, 1);
    polygon(b, CMD_ROP(ROP_SRCCOPY), 14, 52, 52, 8, -1, 1);
    canvas_check(b, &dst_cv, "pixels differing");

    begin(b, "2d-polyfill-pattern", "Banshee r1.1 Polygon Fill Mode with a pattern", 4, 4);
    set_pattern(b, 0x44);
    polygon(b, CMD_ROP(ROP_PATCOPY) | CMD_PAT_X(1), 1, 10, 30, 10, 1, -1);
    canvas_check(b, &dst_cv, "pixels differing");
}

static void
run(board_t *b)
{
    const uint32_t lfb_config = reg_read(b, 0x0c);

    /* lfbMemoryConfig 12:0: the tile aperture starts at the top of the LFB, so the canvases are linear */
    reg_write(b, 0x0c, lfb_config | 0x1fff);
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
    engine_idle(b);
    reg_write(b, 0x0c, lfb_config);
}

const suite_t suite_2d = { "2d", CHIPS_H3, run };
