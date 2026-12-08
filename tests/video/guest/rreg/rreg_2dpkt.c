/* SPDX-License-Identifier: GPL-2.0-or-later */
/* rreg's 2D packet block (rr_cases_2dpkt), rows D81 to D158 of the R100 matrix: host data through HOST_DATA0-7 and
   HOST_DATA_LAST and its 256-bit buffer, the colour compare, the source CLUT, the position and trigger registers, lines,
   the endian swaps, the destination cache, every 2D type-3 packet (PAINT to TRANS_BITBLT, SMALLTEXT as Linux's
   R100_cp.bin build lays it out, HOSTDATA_BLT, NEXT_CHAR, POLYLINE, POLYSCANLINES, PLY_NEXTSCAN, SET_SCISSORS,
   LOAD_PALETTE and the forms without a GMC) and the engine's time. It runs after the 2d block (rreg_2d.c, D1 to D80).
   Each image check draws into a heap surface and compares it with a CPU reference built from the rule in
   doc/hardware/ati-radeon-2d.md and the sources it cites: ATI's Mobility M6 Register Reference Guide (M6 RRG), the
   Rage 128 RRG and SDK, xf86-video-ati 6.13.1 (DDX), Linux r100.c and include/video/radeon.h, Chad Jablonski's
   ati-tests (tests/r100/host_data.c and its hardware fixtures, codeberg.org/cjab/ati-tests) and ATI driver traces.
   Its helpers are static; the 2d block has its own until the two files are merged. */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers only this block uses (M6 RRG pp. 2-89 to 2-123; DDX radeon_reg.h) ---- */

#define DST_WIDTH                0x140c
#define DST_HEIGHT               0x1410
#define SRC_X                    0x1414
#define SRC_Y                    0x1418
#define DST_X                    0x141c
#define DST_Y                    0x1420
#define SRC_PITCH_OFFSET         0x1428
#define DST_PITCH_OFFSET         0x142c
#define SRC_Y_X                  0x1434
#define DST_Y_X                  0x1438
#define DST_HEIGHT_WIDTH         0x143c
#define DP_GUI_MASTER_CNTL       0x146c
#define BRUSH_SCALE              0x1470
#define BRUSH_Y_X                0x1474
#define DP_BRUSH_BKGD_CLR        0x1478
#define DP_BRUSH_FRGD_CLR        0x147c
#define BRUSH_DATA0              0x1480
#define DST_WIDTH_X              0x1588
#define DST_HEIGHT_WIDTH_8       0x158c
#define SRC_X_Y                  0x1590
#define DST_X_Y                  0x1594
#define DST_WIDTH_HEIGHT         0x1598
#define DST_WIDTH_X_INCY         0x159c
#define DST_HEIGHT_Y             0x15a0
#define DST_WIDTH_BW             0x15b4
#define CLR_CMP_CNTL             0x15c0 /* then CLR_CMP_CLR_SRC, CLR_CMP_CLR_DST, CLR_CMP_MSK */
#define CLR_CMP_CLR_SRC          0x15c4
#define CLR_CMP_CLR_DST          0x15c8
#define CLR_CMP_MSK              0x15cc
#define DP_DST_ENDIAN            0x15d0
#define DP_SRC_ENDIAN            0x15d4
#define DP_SRC_FRGD_CLR          0x15d8
#define DP_SRC_BKGD_CLR          0x15dc
#define DST_LINE_START           0x1600
#define DST_LINE_END             0x1604
#define DST_LINE_PATCOUNT        0x1608
#define DST_BRES_ERR             0x1628
#define DST_BRES_INC             0x162c
#define DST_BRES_DEC             0x1630
#define DST_BRES_LNTH            0x1634
#define DST_BRES_LNTH_SUB        0x1638
#define SC_LEFT                  0x1640
#define SC_RIGHT                 0x1644
#define SC_TOP                   0x1648
#define SC_BOTTOM                0x164c
#define AUX_SC_CNTL              0x1660
#define DP_CNTL                  0x16c0
#define DP_CNTL_XDIR_YDIR_YMAJOR 0x16d0
#define DP_WRITE_MSK             0x16cc
#define DEFAULT_PITCH_OFFSET     0x16e0
#define DEFAULT_SC_BOTTOM_RIGHT  0x16e8
#define SC_TOP_LEFT              0x16ec
#define SC_BOTTOM_RIGHT          0x16f0
#define DSTCACHE_MODE            0x1710
#define DSTCACHE_CTLSTAT         0x1714
#define PD2_DATA                 0x1718
#define RBBM_GUICNTL             0x172c
#define SRC_CLUT_ADDRESS         0x1780
#define SRC_CLUT_DATA            0x1784
#define SRC_CLUT_DATA_RD         0x1788
#define HOST_DATA0               0x17c0
#define HOST_DATA_LAST           0x17e0
#define DP_XOP                   0x17f8
#define RB2D_DSTCACHE_MODE       0x3428

/* DP_GUI_MASTER_CNTL (M6 RRG pp. 2-93 to 2-95; DDX radeon_reg.h) */
#define GMC_SRC_PO   0x00000001u
#define GMC_DST_PO   0x00000002u
#define GMC_SRC_CLIP 0x00000004u
#define GMC_DST_CLIP 0x00000008u
#define GMC_ALL4     0x0000000fu
#define GMC_LSB      0x00004000u /* GMC_BYTE_PIX_ORDER: leftmost pixel in bit 0 */
#define GMC_SRCDT2   0x08000000u
#define GMC_CMP_DIS  0x10000000u
#define GMC_AUX_DIS  0x20000000u
#define GMC_WMSK_DIS 0x40000000u
#define GMC_LD_BRUSH 0x80000000u
#define GMC_PLAIN    (GMC_CMP_DIS | GMC_WMSK_DIS)

#define BRUSH_8X8    0
#define BRUSH_32X1   6
#define BRUSH_COLOR8 10
#define BRUSH_SOLID  13
#define BRUSH_NONE   15
#define SRCDT_MONO   0 /* 1 bits foreground, 0 bits background */
#define SRCDT_LEAVE  1 /* 1 bits foreground, 0 bits leave the destination */
#define SRCDT_COLOR  3
#define SRCDT_CLUT   5 /* GMC_SRC_DATATYPE 1 with GMC_SRC_DATATYPE2 */
#define SRC_BRUSH    0 /* DP_SRC_SOURCE: anything but 2 to 4 paints the brush */
#define SRC_MEM      2
#define SRC_HOST     3
#define SRC_HOST_B   4 /* host data, byte-aligned rows */
#define ROP_S        0xcc
#define ROP_P        0xf0
#define ROP_PSX      0x3c
#define ROP_DSX      0x66
#define ROP_DPX      0x5a

/* type-3 opcodes (DDX radeon_reg.h; R128 SDK) */
#define OP_PAINT         0x91
#define OP_BITBLT        0x92
#define OP_SMALLTEXT     0x93
#define OP_HOSTDATA_BLT  0x94
#define OP_POLYLINE      0x95
#define OP_POLYSCANLINES 0x98
#define OP_NEXT_CHAR_GMC 0x99
#define OP_PAINT_MULTI   0x9a
#define OP_BITBLT_MULTI  0x9b
#define OP_TRANS_BITBLT  0x9c
#define OP_NEXT_CHAR     0x19
#define OP_PLY_NEXTSCAN  0x1d
#define OP_SET_SCISSORS  0x1e
#define OP_LOAD_PALETTE  0x2c

#define WAIT_2D_IDLECLEAN 0x00010000u /* WAIT_UNTIL */
#define WAIT_DMA_GUI_IDLE 0x00000200u
#define DC_BUSY           0x80000000u /* RB2D_DSTCACHE_CTLSTAT */
#define DC_FLUSH_ALL      0x0000000fu
#define CMDFIFO_AVAIL     0x0000007fu /* RBBM_STATUS */

/* ---- helpers ---- */

typedef struct {
    int l, t, r, b; /* x in [l, r), y in [t, b) */
} box;

static u32
hash(u32 x, u32 y, u32 seed)
{
    u32 v = x * 0x9e3779b1u + y * 0x85ebca6bu + seed * 0xc2b2ae35u;
    v ^= v >> 15;
    v *= 0x2c1b3c6du;
    v ^= v >> 12;
    v *= 0x297a2d39u;
    v ^= v >> 15;
    return v;
}

static u32
pmask(u32 bpp)
{
    return bpp == 4 ? 0xffffffffu : bpp == 2 ? 0xffffu : 0xffu;
}

/* DP_DATATYPE destination formats: 2 CI8, 4 RGB565, 6 ARGB8888 (M6 RRG p. 2-117) */
static u32
dtype(u32 bpp)
{
    return bpp == 1 ? 2 : bpp == 2 ? 4 : 6;
}

/* The packed surface: offset >> 10 in [21:0], pitch / 64 in [29:22] (M6 RRG p. 2-91). */
static u32
po(rr *r, const rr_surf *s)
{
    return ((s->pitch / 64) << 22) | (rr_mc(r, s->off) >> 10);
}

static u32
gmc(u32 bits, u32 brush, u32 bpp, u32 srcdt, u32 rop, u32 src)
{
    return bits | (brush << 4) | (dtype(bpp) << 8) | ((srcdt & 3) << 12) | ((srcdt & 4) ? GMC_SRCDT2 : 0) | (rop << 16)
        | (src << 24);
}

static u32
yx(int y, int x)
{
    return ((u32) (y & 0xffff) << 16) | (u32) (x & 0xffff);
}

static box
whole(const rr_surf *s)
{
    box b = { 0, 0, (int) s->w, (int) s->h };
    return b;
}

/* A surface of w x h whose pixel (x, y) is hash(x, y, seed). */
static rr_surf
canvas(rr *r, u32 w, u32 h, u32 bpp, u32 seed)
{
    rr_surf s = rr_surface(r, w, h, bpp, 64);
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++)
            rr_put(r, &s, x, y, hash(x, y, seed));
    return s;
}

/* The reference of a canvas as canvas() left it. */
static u32 *
ref_of(const rr_surf *s, u32 seed)
{
    u32 *ref = rr_ref_buffer(s->w * s->h);
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++)
            ref[y * s->w + x] = hash(x, y, seed) & pmask(s->bpp);
    return ref;
}

static int
inside(const rr_surf *s, const box *c, int x, int y)
{
    if (x < 0 || y < 0 || x >= (int) s->w || y >= (int) s->h)
        return 0;
    return !c || (x >= c->l && x < c->r && y >= c->t && y < c->b);
}

static void
ref_set(u32 *ref, const rr_surf *s, const box *c, int x, int y, u32 v)
{
    if (inside(s, c, x, y))
        ref[y * (int) s->w + x] = v & pmask(s->bpp);
}

static void
ref_rect(u32 *ref, const rr_surf *s, const box *c, int x, int y, int w, int h, u32 v)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            ref_set(ref, s, c, x + i, y + j, v);
}

/* Bit k of a mono stream: bytes in address order, the leftmost pixel in bit 7 of each, or bit 0 with
   GMC_BYTE_PIX_ORDER (M6 RRG p. 2-117). */
static int
bit_of(const u32 *d, u32 k, int lsb)
{
    u32 byte = (d[k >> 5] >> (8 * ((k >> 3) & 3))) & 0xff;
    return (int) ((byte >> (lsb ? (k & 7) : 7 - (k & 7))) & 1);
}

/* A mono expansion of w x h at (x, y): row j starts at bit j * rowbits; 1 bits fg, 0 bits bg or, with leave, the
   destination as it was. */
static void
ref_mono(u32 *ref, const rr_surf *s, const box *c, int x, int y, int w, int h, const u32 *d, u32 rowbits, int lsb,
         u32 fg, u32 bg, int leave)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int b = bit_of(d, (u32) j * rowbits + (u32) i, lsb);
            if (b || !leave)
                ref_set(ref, s, c, x + i, y + j, b ? fg : bg);
        }
}

/* Pixel i of a stream of bpp-byte pixels packed back to back in dwords. */
static u32
stream_px(const u32 *d, u32 i, u32 bpp)
{
    u32 v = 0;
    for (u32 k = 0; k < bpp; k++) {
        u32 at = i * bpp + k;
        v |= ((d[at >> 2] >> (8 * (at & 3))) & 0xff) << (8 * k);
    }
    return v;
}

/* Colour host data: w pixels a row, rows back to back (ati-radeon-2d.md, Host data). */
static void
ref_color(u32 *ref, const rr_surf *s, const box *c, int x, int y, int w, int h, const u32 *d)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            ref_set(ref, s, c, x + i, y + j, stream_px(d, (u32) (j * w + i), s->bpp));
}

/* A copy of w x h from (sx, sy) of src to (dx, dy), src a canvas of seed sseed. */
static void
ref_copy(u32 *ref, const rr_surf *d, const box *c, int dx, int dy, int sx, int sy, int w, int h, u32 sseed)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            ref_set(ref, d, c, dx + i, dy + j, hash((u32) (sx + i), (u32) (sy + j), sseed));
}

/* Pixels of s that differ from ref, not logged: for INFO. */
static u32
differ(rr *r, const rr_surf *s, const u32 *ref)
{
    u32 n = 0;
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++)
            n += rr_px(r, s, x, y) != (ref[y * s->w + x] & pmask(s->bpp));
    return n;
}

/* Bytes swapped as BUF_SWAP encodes it: 1 bytes within each 16-bit half, 2 the whole dword, 3 the 16-bit halves
   (ati-radeon-cp.md, CP_RB_CNTL; RBBM_GUICNTL and the DP endian registers use the same encoding). */
static u32
swapped(u32 v, u32 mode)
{
    switch (mode) {
        case 1:
            return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu);
        case 2:
            return (v >> 24) | ((v >> 8) & 0xff00u) | ((v & 0xff00u) << 8) | (v << 24);
        case 3:
            return (v << 16) | (v >> 16);
        default:
            return v;
    }
}

/* Waits for n free command FIFO entries (RBBM_STATUS [6:0]) before a burst of MMIO writes, as the DDX's
   BEGIN_ACCEL does. */
static void
fifo(rr *r, u32 n)
{
    u32 t0 = plat_ms();
    while ((rd(r, RBBM_STATUS) & CMDFIFO_AVAIL) < n)
        if (plat_ms() - t0 > 2000) {
            rr_stuck(r, "command FIFO");
            return;
        }
}

/* The 2D state every case starts from: the DDX's engine set-up (RADEONEngineInit) with the scissors open, the
   compare off, both masks set and AUX_SC_CNTL 0 (ati-radeon-2d.md, Engine set-up). */
static void
reset2d(rr *r)
{
    static const u32 regs[][2] = {
        { DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fff },
        { SC_TOP_LEFT, 0 },
        { SC_BOTTOM_RIGHT, 0x1fff1fff },
        { DP_WRITE_MSK, 0xffffffff },
        { CLR_CMP_CNTL, 0 },
        { CLR_CMP_CLR_SRC, 0 },
        { CLR_CMP_CLR_DST, 0 },
        { CLR_CMP_MSK, 0xffffffff },
        { AUX_SC_CNTL, 0 },
        { DP_BRUSH_FRGD_CLR, 0xffffffff },
        { DP_BRUSH_BKGD_CLR, 0 },
        { DP_SRC_FRGD_CLR, 0xffffffff },
        { DP_SRC_BKGD_CLR, 0 },
        { BRUSH_Y_X, 0 },
        { RBBM_GUICNTL, 0 },
        { DP_CNTL, 3 },
    };
    rr_idle(r, 2000);
    fifo(r, 16);
    for (u32 i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
        wr(r, regs[i][0], regs[i][1]);
}

static int
open_case(rr *r, const char *id, const char *source)
{
    if (!rr_case(r, id, source))
        return 0;
    reset2d(r);
    return 1;
}

/* The CP for a pm4 case: the core's ring, or started here when -only left the core out. */
static int
cp(rr *r)
{
    if (rr_cp_start(r, 4096))
        return 1;
    rr_skip(r, "CP did not start");
    return 0;
}

/* Everything sent drawn and in video memory. */
static int
settle(rr *r)
{
    if (r->cp_on && !rr_cp_wait(r, 2000))
        return 0;
    return rr_flush_idle(r);
}

/* An op set up by MMIO: the GMC, DP_CNTL after it (the GMC write sets both direction bits; the DDX writes DP_CNTL
   next), the destination surface when GMC [1] asks for it. */
static void
mm_op(rr *r, u32 g, const rr_surf *dst)
{
    fifo(r, 3);
    wr(r, DP_GUI_MASTER_CNTL, g);
    wr(r, DP_CNTL, 3);
    if (g & GMC_DST_PO)
        wr(r, DST_PITCH_OFFSET, po(r, dst));
}

/* The DDX's EXA solid fill (GMC 10F036D2h at 32 bpp): nothing drawn until a trigger. */
static void
mm_fill(rr *r, const rr_surf *s, u32 colour)
{
    mm_op(r, gmc(GMC_DST_PO | GMC_CMP_DIS, BRUSH_SOLID, s->bpp, SRCDT_COLOR, ROP_P, SRC_BRUSH), s);
    fifo(r, 1);
    wr(r, DP_BRUSH_FRGD_CLR, colour);
}

static void
mm_scissor(rr *r, int l, int t, int rt, int b)
{
    fifo(r, 2);
    wr(r, SC_TOP_LEFT, yx(t, l));
    wr(r, SC_BOTTOM_RIGHT, yx(b, rt));
}

/* DST_Y_X, then DST_HEIGHT_WIDTH, which starts the op (M6 RRG pp. 2-92, 2-93). */
static void
start_rect(rr *r, int x, int y, int w, int h)
{
    fifo(r, 2);
    wr(r, DST_Y_X, yx(y, x));
    wr(r, DST_HEIGHT_WIDTH, yx(h, w));
}

enum { HD_ATI, HD_DATA0, HD_DDX };

/* n dwords of host data. HD_ATI: dword i to HOST_DATA0 + 4 (i mod 8), the last to HOST_DATA_LAST (ati-tests
   host_data.c). HD_DATA0: all to HOST_DATA0, no HOST_DATA_LAST (MorphOS, ati-tests). HD_DDX: bursts of eight to
   HOST_DATA0-7, the rest at consecutive addresses ending at HOST_DATA_LAST (DDX RADEONSubsequentScanline). */
static void
host_write(rr *r, const u32 *d, u32 n, int style)
{
    u32 i = 0;
    if (!n)
        return;
    if (style == HD_DATA0) {
        for (; i < n; i++) {
            if (!(i & 7))
                fifo(r, 8);
            wr(r, HOST_DATA0, d[i]);
        }
        return;
    }
    if (style == HD_ATI) {
        for (; i + 1 < n; i++) {
            if (!(i & 7))
                fifo(r, 8);
            wr(r, HOST_DATA0 + 4 * (i & 7), d[i]);
        }
        fifo(r, 1);
        wr(r, HOST_DATA_LAST, d[n - 1]);
        return;
    }
    while (n - i > 8) {
        fifo(r, 8);
        for (u32 k = 0; k < 8; k++)
            wr(r, HOST_DATA0 + 4 * k, d[i++]);
    }
    u32 left = n - i;
    fifo(r, left);
    for (u32 k = 0; k < left; k++)
        wr(r, HOST_DATA_LAST - 4 * (left - 1 - k), d[i++]);
}

static void
fill_words(u32 *d, u32 n, u32 seed)
{
    for (u32 i = 0; i < n; i++)
        d[i] = hash(i, 17, seed);
}

/* ---- packets ---- */

static u32 pk[1024];
static u32 pn;

static void
pk_add(u32 v)
{
    if (pn < sizeof(pk) / sizeof(pk[0]))
        pk[pn++] = v;
}

/* The body built so far as one type-3 packet on the ring. */
static void
pk_go(rr *r, u32 op)
{
    rr_pkt3(r, op, pn, pk);
    pn = 0;
}

/* The same in an indirect buffer, as Catalyst 6.11 and the DDX under KMS send their packets. */
static void
pk_ib(rr *r, u32 op)
{
    static u32 ib[1028];
    ib[0] = RR_PKT3(op, pn);
    for (u32 i = 0; i < pn; i++)
        ib[1 + i] = pk[i];
    rr_ib(r, ib, pn + 1);
    pn = 0;
}

/* SMALLTEXT and NEXT_CHAR glyphs: rows of w bits back to back, MSB first (R128 SDK Tables F-9, F-10). */
typedef struct {
    int        dx, dy, w, h;
    const u32 *bits; /* ceil(w * h / 32) dwords */
} glyph;

static u32
glyph_dwords(const glyph *g)
{
    return ((u32) g->w * (u32) g->h + 31) / 32;
}

/* dX [7:0] and dY [15:8] signed, W [23:16], H [31:24] (ati-radeon-2d.md, SMALLTEXT). */
static void
text_body(const glyph *g, u32 n)
{
    for (u32 i = 0; i < n; i++) {
        pk_add(((u32) g[i].dx & 0xff) | (((u32) g[i].dy & 0xff) << 8) | ((u32) g[i].w << 16) | ((u32) g[i].h << 24));
        for (u32 k = 0; k < glyph_dwords(&g[i]); k++)
            pk_add(g[i].bits[k]);
    }
}

/* The pen steps by dX before each glyph; a glyph's top-left is (pen x, baseline - dY); W or H 0 moves the pen only;
   only 1 bits are written. */
static void
text_ref(u32 *ref, const rr_surf *s, const box *c, int penx, int base, const glyph *g, u32 n, u32 colour)
{
    for (u32 i = 0; i < n; i++) {
        penx += g[i].dx;
        if (g[i].w && g[i].h)
            ref_mono(ref, s, c, penx, base - g[i].dy, g[i].w, g[i].h, g[i].bits, (u32) g[i].w, 0, colour, 0, 1);
    }
}

/* The packet line (ati-radeon-2d.md, Lines): M = max(|dx|, |dy|) pixels from (x0, y0), M + 1 with last; error
   2m - M, +2m a pixel, -2M on a minor step, the minor axis stepping while the error is positive. */
static u32
walk(int x0, int y0, int x1, int y1, int last, int *px, int *py)
{
    int dx = x1 - x0, dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int ymaj = ay > ax, M = ymaj ? ay : ax, m = ymaj ? ax : ay;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    int err = 2 * m - M, x = x0, y = y0;
    u32 n = (u32) M + (last ? 1u : 0u);
    for (u32 i = 0; i < n; i++) {
        px[i] = x;
        py[i] = y;
        if (err > 0) {
            if (ymaj)
                x += sx;
            else
                y += sy;
            err -= 2 * M;
        }
        err += 2 * m;
        if (ymaj)
            y += sy;
        else
            x += sx;
    }
    return n;
}

/* ---- brush data (D81) ---- */

/* An 8x8 pattern from BRUSH_DATA0-63 painted by MMIO (PATCOPY) over a 29x17 rectangle at (5, 3): the pattern pixel is
   the screen coordinate mod 8 with BRUSH_Y_X 0. Colour (type 10): 64 pixels packed in the destination format. Mono
   (type 0): BRUSH_DATA0 rows 0-3, BRUSH_DATA1 rows 4-7, a byte a row, the leftmost pixel in bit 7. */
static void
brush_data(rr *r)
{
    if (!open_case(r, "rreg-2d-brush-data",
                   "M6 RRG pp. 2-94, 2-96 to 2-108: BRUSH_DATA0-63 hold the 8x8 pattern, colour packed, mono a byte a row"))
        return;
    static const char *what[3] = { "colour 8x8 at 32 bpp", "colour 8x8 at 16 bpp", "mono 8x8 at 32 bpp" };
    static u32         pat[64];
    for (u32 k = 0; k < 3; k++) {
        u32     bpp = k == 1 ? 2 : 4, mono = k == 2, n = mono ? 2 : 16 * bpp;
        u32     fg = 0x00ff00ff, bg = 0x0000ffff;
        rr_surf s   = canvas(r, 40, 24, bpp, 810 + k);
        u32    *ref = ref_of(&s, 810 + k);
        box     all = whole(&s);
        fill_words(pat, n, 815 + k);
        mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, mono ? BRUSH_8X8 : BRUSH_COLOR8, bpp, SRCDT_COLOR, ROP_P, SRC_BRUSH), &s);
        fifo(r, 2);
        wr(r, DP_BRUSH_FRGD_CLR, fg);
        wr(r, DP_BRUSH_BKGD_CLR, bg);
        for (u32 i = 0; i < n; i++) {
            if (!(i & 15))
                fifo(r, 16);
            wr(r, BRUSH_DATA0 + 4 * i, pat[i]);
        }
        start_rect(r, 5, 3, 29, 17);
        settle(r);
        for (int y = 3; y < 20; y++)
            for (int x = 5; x < 34; x++) {
                u32 v;
                if (mono) {
                    u32 row = (pat[(y & 7) >> 2] >> (8 * (y & 3))) & 0xff;
                    v       = ((row >> (7 - (x & 7))) & 1) ? fg : bg;
                } else
                    v = stream_px(pat, (u32) ((y & 7) * 8 + (x & 7)), bpp);
                ref_set(ref, &s, &all, x, y, v);
            }
        rr_compare(r, what[k], &s, ref, 0);
    }
}

/* ---- host data (D83 to D94) ---- */

static u32 hd[512];

static void
hostdata_regs(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-regs",
                   "DDX radeon_accelfuncs.c; ati-tests host_data.c: HOST_DATA0-7 and HOST_DATA_LAST feed one stream"))
        return;
    rr_surf s   = canvas(r, 48, 24, 4, 83);
    u32    *ref = ref_of(&s, 83);
    box     all = whole(&s);

    fill_words(hd, 24, 831);
    mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST), &s);
    start_rect(r, 2, 1, 6, 4);
    host_write(r, hd, 24, HD_ATI);
    settle(r);
    ref_color(ref, &s, &all, 2, 1, 6, 4, hd);
    rr_compare(r, "colour HOST_DATA0-7 ending at LAST", &s, ref, 0);

    fill_words(hd, 6, 832);
    mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_MONO, ROP_S, SRC_HOST), &s);
    fifo(r, 2);
    wr(r, DP_SRC_FRGD_CLR, 0x00ff0000);
    wr(r, DP_SRC_BKGD_CLR, 0x0000ff00);
    start_rect(r, 12, 6, 32, 6);
    host_write(r, hd, 6, HD_DATA0);
    settle(r);
    ref_mono(ref, &s, &all, 12, 6, 32, 6, hd, 32, 0, 0x00ff0000, 0x0000ff00, 0);
    rr_compare(r, "mono all to HOST_DATA0", &s, ref, 0);

    fill_words(hd, 12, 833);
    mm_op(r, gmc(GMC_DST_PO | GMC_LSB | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_LEAVE, ROP_S, SRC_HOST), &s);
    fifo(r, 1);
    wr(r, DP_SRC_FRGD_CLR, 0x00123456);
    start_rect(r, 4, 14, 40, 9);
    host_write(r, hd, 12, HD_DDX);
    settle(r);
    ref_mono(ref, &s, &all, 4, 14, 40, 9, hd, 40, 1, 0x00123456, 0, 1);
    rr_compare(r, "mono DDX bursts", &s, ref, 0);
}

static void
hostdata_last(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-last", "M6 RRG p. 2-122; ati-tests host_data.c: HOST_DATA_LAST ends the op"))
        return;
    rr_surf s    = canvas(r, 24, 12, 4, 84);
    u32    *ref  = ref_of(&s, 84);
    u8     *mask = rr_mask_buffer(s.w * s.h);
    box     all  = whole(&s);
    u32     stray = 0x00abcdef, hits = 0;

    fill_words(hd, 8, 841);
    mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST), &s);
    start_rect(r, 2, 2, 4, 2);
    host_write(r, hd, 8, HD_ATI);
    settle(r);
    ref_color(ref, &s, &all, 2, 2, 4, 2, hd);
    rr_compare(r, "the last dword on HOST_DATA_LAST", &s, ref, 0);

    /* 9 of 12 dwords, the ninth on HOST_DATA_LAST: rows 0 and 1 and the ninth pixel are the op's; the rest of row 2
       comes from the buffer (rreg-2d-hostdata-buffer) */
    fill_words(hd, 9, 842);
    start_rect(r, 10, 4, 4, 3);
    host_write(r, hd, 9, HD_ATI);
    fifo(r, 2);
    wr(r, HOST_DATA0, stray);
    wr(r, HOST_DATA0 + 4, stray);
    settle(r);
    ref_color(ref, &s, &all, 10, 4, 4, 2, hd);
    ref_set(ref, &s, &all, 10, 6, hd[8]);
    for (u32 i = 0; i < s.w * s.h; i++)
        mask[i] = 1;
    for (int i = 1; i < 4; i++)
        mask[6 * s.w + 10 + (u32) i] = 0;
    rr_compare(r, "an early HOST_DATA_LAST", &s, ref, mask);
    for (u32 y = 0; y < s.h; y++)
        for (u32 x = 0; x < s.w; x++)
            hits += rr_px(r, &s, x, y) == stray;
    rr_check(r, "pixels of dwords written after HOST_DATA_LAST", 0, hits);
    rr_note(r, "the M6 RRG calls HOST_DATA_LAST a mirror of HOST_DATA0; what a read returns is open");
    rr_info(r, "HOST_DATA0 read", rd(r, HOST_DATA0));
    rr_info(r, "HOST_DATA_LAST read", rd(r, HOST_DATA_LAST));
}

/* ati-tests test_r100_host_data_has_a_256_bit_buffer, as its hardware fixture host_data_256_bit_buffer shows it: an
   op starts at buffer position 0 and keeps the data; an early HOST_DATA_LAST completes the op from the buffer,
   wrapping every eight dwords; writes outside an op are ignored. */
static void
hostdata_buffer(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-buffer",
                   "ati-tests host_data.c (256-bit buffer) and fixture host_data_256_bit_buffer"))
        return;
    static const u32 row0[12] = { 0xaaaaaaaa, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd, 0xeeeeeeee, 0, 0, 0,
                                  0xaaaaaaaa, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd };
    static const u32 row5[12] = { 0x55555555, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd, 0xeeeeeeee, 0, 0, 0,
                                  0x55555555, 0xbbbbbbbb, 0xcccccccc, 0xdddddddd };
    rr_surf          s        = canvas(r, 384, 6, 4, 85);
    u32             *ref      = ref_of(&s, 85);
    box              all      = whole(&s);

    mm_op(r, GMC_DST_PO | (BRUSH_NONE << 4) | (6u << 8) | GMC_LSB | (ROP_S << 16) | (SRC_HOST << 24), &s);
    fifo(r, 4);
    wr(r, DP_SRC_FRGD_CLR, 0x00ff0000);
    wr(r, DP_SRC_BKGD_CLR, 0x0000ff00);
    wr(r, DST_X_Y, 0);
    wr(r, DST_WIDTH_HEIGHT, (256u << 16) | 1);
    fifo(r, 8);
    for (u32 k = 0; k < 8; k++)
        wr(r, HOST_DATA0 + 4 * k, 0);
    fifo(r, 7);
    wr(r, DST_X_Y, 0);
    wr(r, DST_WIDTH_HEIGHT, (384u << 16) | 1);
    for (u32 k = 0; k < 4; k++)
        wr(r, HOST_DATA0 + 4 * k, row0[k]);
    wr(r, HOST_DATA_LAST, 0xeeeeeeee);
    fifo(r, 7);
    for (u32 k = 0; k < 4; k++)
        wr(r, HOST_DATA0 + 4 * k, 0xffffffff);
    wr(r, DST_Y_X, yx(5, 0));
    wr(r, DST_WIDTH_HEIGHT, (384u << 16) | 1);
    wr(r, HOST_DATA_LAST, 0x55555555);
    settle(r);
    ref_mono(ref, &s, &all, 0, 0, 384, 1, row0, 384, 1, 0x00ff0000, 0x0000ff00, 0);
    ref_mono(ref, &s, &all, 0, 5, 384, 1, row5, 384, 1, 0x00ff0000, 0x0000ff00, 0);
    rr_compare(r, "rows 0 and 5 completed from the buffer", &s, ref, 0);
}

static void
hostdata_idle(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-idle", "ati-tests host_data.c: host data with no op waiting is ignored"))
        return;
    rr_surf s   = canvas(r, 40, 8, 4, 86);
    u32    *ref = ref_of(&s, 86);
    box     all = whole(&s);

    mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_MONO, ROP_S, SRC_HOST), &s);
    fifo(r, 9);
    wr(r, DP_SRC_FRGD_CLR, 0x00ff00ff);
    wr(r, DP_SRC_BKGD_CLR, 0x00000080);
    wr(r, DST_Y_X, yx(2, 2));
    for (u32 k = 0; k < 6; k++)
        wr(r, HOST_DATA0 + 4 * k, 0xffffffff);
    fifo(r, 3);
    wr(r, HOST_DATA0 + 24, 0xffffffff);
    wr(r, HOST_DATA0 + 28, 0xffffffff);
    wr(r, HOST_DATA_LAST, 0xffffffff);
    settle(r);
    rr_compare(r, "host data with no op", &s, ref, 0);
    fill_words(hd, 2, 861);
    fifo(r, 1);
    wr(r, DST_HEIGHT_WIDTH, yx(2, 32));
    host_write(r, hd, 2, HD_ATI);
    settle(r);
    ref_mono(ref, &s, &all, 2, 2, 32, 2, hd, 32, 0, 0x00ff00ff, 0x80, 0);
    rr_compare(r, "the next op takes only its own data", &s, ref, 0);
}

/* A 5 x 7 mono op of source sel: rows of rowbits. */
static void
mono_rows(rr *r, const char *what, u32 sel, int lsb, u32 rowbits, u32 seed)
{
    rr_surf s   = canvas(r, 24, 12, 2, seed);
    u32    *ref = ref_of(&s, seed);
    box     all = whole(&s);
    u32     n   = (rowbits * 7 + 31) / 32;

    fill_words(hd, n, seed);
    mm_op(r, gmc(GMC_DST_PO | (lsb ? GMC_LSB : 0) | GMC_PLAIN, BRUSH_NONE, 2, SRCDT_MONO, ROP_S, sel), &s);
    fifo(r, 2);
    wr(r, DP_SRC_FRGD_CLR, 0x0000f800);
    wr(r, DP_SRC_BKGD_CLR, 0x000007e0);
    start_rect(r, 3, 2, 5, 7);
    host_write(r, hd, n, HD_ATI);
    settle(r);
    ref_mono(ref, &s, &all, 3, 2, 5, 7, hd, rowbits, lsb, 0xf800, 0x07e0, 0);
    rr_compare(r, what, &s, ref, 0);
}

static void
hostdata_mono_packed(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-mono-packed",
                   "ati-tests host_data.c (bit-packed); M6 RRG p. 2-118: SRC_SOURCE 3 rows of W bits back to back"))
        return;
    mono_rows(r, "5x7 source 3 bit-packed MSB first", SRC_HOST, 0, 5, 87);
}

static void
hostdata_mono_byte(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-mono-byte", "M6 RRG p. 2-118: SRC_SOURCE 4, each row starts on a byte"))
        return;
    mono_rows(r, "5x7 source 4 byte rows LSB first", SRC_HOST_B, 1, 8, 88);
}

static void
hostdata_color(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-color", "DDX radeon_accel.c: colour host data, W pixels a row back to back"))
        return;
    static const u32 bpps[2] = { 2, 1 };
    static const int ws[2] = { 5, 7 }, hs[2] = { 4, 3 };
    for (int k = 0; k < 2; k++) {
        rr_surf s   = canvas(r, 20, 8, bpps[k], 890 + (u32) k);
        u32    *ref = ref_of(&s, 890 + (u32) k);
        box     all = whole(&s);
        u32     n   = ((u32) (ws[k] * hs[k]) * bpps[k] + 3) / 4;
        fill_words(hd, n, 891 + (u32) k);
        mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, bpps[k], SRCDT_COLOR, ROP_S, SRC_HOST), &s);
        start_rect(r, 2, 1, ws[k], hs[k]);
        host_write(r, hd, n, HD_ATI);
        settle(r);
        ref_color(ref, &s, &all, 2, 1, ws[k], hs[k], hd);
        rr_compare(r, k ? "8 bpp 7x3" : "16 bpp 5x4", &s, ref, 0);
    }
}

static void
hostdata_clip(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-clip",
                   "DDX radeon_accelfuncs.c: host pixels outside the scissor are consumed, not written"))
        return;
    rr_surf s   = canvas(r, 48, 12, 4, 90);
    u32    *ref = ref_of(&s, 90);
    box     c1 = { 5, 4, 20, 8 }, c2 = { 28, 2, 40, 5 };

    fill_words(hd, 6, 901);
    mm_op(r, gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_LSB | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_LEAVE, ROP_S, SRC_HOST), &s);
    fifo(r, 1);
    wr(r, DP_SRC_FRGD_CLR, 0x00c0ffee);
    mm_scissor(r, c1.l, c1.t, c1.r, c1.b);
    start_rect(r, 2, 3, 32, 6);
    host_write(r, hd, 6, HD_DDX);
    settle(r);
    ref_mono(ref, &s, &c1, 2, 3, 32, 6, hd, 32, 1, 0x00c0ffee, 0, 1);
    rr_compare(r, "mono 32x6 under the scissor", &s, ref, 0);

    fill_words(hd, 24, 902);
    mm_op(r, gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST), &s);
    mm_scissor(r, c2.l, c2.t, c2.r, c2.b);
    start_rect(r, 26, 2, 6, 4);
    host_write(r, hd, 24, HD_ATI);
    settle(r);
    ref_color(ref, &s, &c2, 26, 2, 6, 4, hd);
    rr_compare(r, "colour 6x4 under the scissor", &s, ref, 0);
}

static void
no_advance(rr *r)
{
    if (!open_case(r, "rreg-2d-no-advance",
                   "ati-tests host_data.c, rop3.c: DST_X, DST_Y not advanced by a host-data or memory blit"))
        return;
    rr_surf s   = canvas(r, 32, 16, 4, 92);
    rr_surf src = canvas(r, 16, 8, 4, 921);
    u32    *ref = ref_of(&s, 92);
    box     all = whole(&s);

    fill_words(hd, 6, 922);
    mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST), &s);
    start_rect(r, 7, 5, 3, 2);
    host_write(r, hd, 6, HD_ATI);
    settle(r);
    ref_color(ref, &s, &all, 7, 5, 3, 2, hd);
    rr_check(r, "DST_X after host data", 7, rd(r, DST_X));
    rr_check(r, "DST_Y after host data", 5, rd(r, DST_Y));

    mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM), &s);
    fifo(r, 4);
    wr(r, SRC_PITCH_OFFSET, po(r, &src));
    wr(r, SRC_Y_X, yx(2, 1));
    wr(r, DST_Y_X, yx(9, 12));
    wr(r, DST_HEIGHT_WIDTH, yx(3, 4));
    settle(r);
    ref_copy(ref, &s, &all, 12, 9, 1, 2, 4, 3, 921);
    rr_check(r, "DST_X after a memory blit", 12, rd(r, DST_X));
    rr_check(r, "DST_Y after a memory blit", 9, rd(r, DST_Y));
    rr_compare(r, "both ops drawn", &s, ref, 0);
}

static void
hostdata_swap(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-swap",
                   "DDX radeon_reg.h; ati-radeon-cp.md RBBM_GUICNTL: HOST_DATA_SWAP [1:0] encoded as BUF_SWAP"))
        return;
    static const char *what[4] = { "HOST_DATA_SWAP 0", "HOST_DATA_SWAP 1 16-bit", "HOST_DATA_SWAP 2 32-bit",
                                   "HOST_DATA_SWAP 3 halves" };
    for (u32 m = 0; m < 4; m++) {
        rr_surf s   = canvas(r, 8, 2, 4, 930 + m);
        u32    *ref = ref_of(&s, 930 + m);
        box     all = whole(&s);
        u32     d[4];
        fill_words(d, 4, 935 + m);
        mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST), &s);
        fifo(r, 1);
        wr(r, RBBM_GUICNTL, m);
        rr_check_mask(r, "RBBM_GUICNTL [1:0] reads back", 3, m, rd(r, RBBM_GUICNTL));
        start_rect(r, 2, 1, 4, 1);
        host_write(r, d, 4, HD_ATI);
        settle(r);
        for (u32 i = 0; i < 4; i++)
            ref_set(ref, &s, &all, 2 + (int) i, 1, swapped(d[i], m));
        rr_compare(r, what[m], &s, ref, 0);
    }
    wr(r, RBBM_GUICNTL, 0);
}

/* ---- colour compare (D95 to D102), through the CP ---- */

/* The compare's verdict for a pixel: 0 skip, 1 store, 2 store the source XOR the flip mask (ati-radeon-2d.md, Colour
   compare: 0 always, 1 never, 4 where the colour differs from its key, 5 where it equals it, 7 flip on equal; source
   [2:0], destination [10:8], CLR_CMP_SRC [25:24] 0 destination, 1 source, 2 both). */
static int
cmp_rule(u32 cntl, u32 s, u32 d, u32 ks, u32 kd, u32 m)
{
    u32 fs = cntl & 7, fd = (cntl >> 8) & 7, sel = (cntl >> 24) & 3;
    int seq = ((s ^ ks) & m) == 0, deq = ((d ^ kd) & m) == 0, flip = 0;
    if (sel == 1 || sel == 2) {
        if (fs == 1 || (fs == 4 && seq) || (fs == 5 && !seq))
            return 0;
        flip = fs == 7 && seq;
    }
    if (sel == 0 || sel == 2) {
        if (fd == 1 || (fd == 4 && deq) || (fd == 5 && !deq))
            return 0;
    }
    return flip ? 2 : 1;
}

/* One compared copy: the four CLR_CMP registers by one type-0 packet (DP_SRC_FRGD_CLR too for a flip), then a
   BITBLT_MULTI of a 32x12 source whose every third pixel is the source key, onto a destination whose every fourth is
   the destination key, each key pixel differing from its key in the bits the mask leaves out. The GMC leaves the
   compare and the masks alone (no CLR_CMP_CNTL_DIS, no WR_MSK_DIS). info: log the pixels drawn instead of comparing. */
static void
cmp_copy(rr *r, const char *what, u32 bpp, u32 cntl, u32 ks, u32 kd, u32 m, u32 flip, int info)
{
    rr_surf src = rr_surface(r, 32, 12, bpp, 64), dst = rr_surface(r, 32, 12, bpp, 64);
    u32    *ref = rr_ref_buffer(32 * 12);
    u32     pm = pmask(bpp), mm = m & pm, drawn = 0;
    u32     regs[4] = { cntl, ks, kd, m };

    for (u32 y = 0; y < 12; y++)
        for (u32 x = 0; x < 32; x++) {
            u32 sv = (((x + 2 * y) % 3) == 0 ? ((ks & mm) | (hash(x, y, 951) & ~mm)) : hash(x, y, 952)) & pm;
            u32 dv = (((x + y) % 4) == 0 ? ((kd & mm) | (hash(x, y, 953) & ~mm)) : hash(x, y, 954)) & pm;
            int v  = cmp_rule(cntl, sv, dv, ks, kd, mm);
            rr_put(r, &src, x, y, sv);
            rr_put(r, &dst, x, y, dv);
            ref[y * 32 + x] = v == 0 ? dv : v == 1 ? sv : (sv ^ flip) & pm;
        }
    rr_pkt0(r, CLR_CMP_CNTL, 4, regs);
    if (flip)
        rr_pkt0_one(r, DP_SRC_FRGD_CLR, flip);
    pk_add(gmc(GMC_SRC_PO | GMC_DST_PO, BRUSH_NONE, bpp, SRCDT_COLOR, ROP_S, SRC_MEM));
    pk_add(po(r, &src));
    pk_add(po(r, &dst));
    pk_add(0);
    pk_add(0);
    pk_add((32u << 16) | 12);
    pk_go(r, OP_BITBLT_MULTI);
    settle(r);
    if (!info) {
        rr_compare(r, what, &dst, ref, 0);
        return;
    }
    for (u32 y = 0; y < 12; y++)
        for (u32 x = 0; x < 32; x++) {
            u32 sv = rr_px(r, &src, x, y);
            drawn += rr_px(r, &dst, x, y) == sv;
        }
    rr_info(r, what, drawn);
}

static void
cmp_always_never(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-always-never", "M6 RRG p. 2-112: CLR_CMP_FCN_SRC 0 always draws, 1 never") || !cp(r))
        return;
    cmp_copy(r, "source function 0", 4, 0x01000000, 0x00345678, 0, 0xffffffff, 0, 0);
    cmp_copy(r, "source function 1", 4, 0x01000001, 0x00345678, 0, 0xffffffff, 0, 0);
}

static void
cmp_src_4(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-src-4",
                   "XP in-box and Cat 6.11 TRANS_BITBLT traces; radeon.h COMPARE_SRC_NOT_EQUAL: 4 draws where the source differs from the key")
        || !cp(r))
        return;
    cmp_copy(r, "function 4 32 bpp mask 00FFFFFF", 4, 0x01000004, 0x005a7edc, 0, 0x00ffffff, 0, 0);
    cmp_copy(r, "function 4 16 bpp", 2, 0x01000004, 0x0000abcd, 0, 0xffffffff, 0, 0);
}

static void
cmp_src_5(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-src-5", "radeon.h COMPARE_SRC_EQUAL; DDX: 5 draws where the source equals the key")
        || !cp(r))
        return;
    cmp_copy(r, "function 5 32 bpp mask 00FFFFFF", 4, 0x01000005, 0x005a7edc, 0, 0x00ffffff, 0, 0);
    cmp_copy(r, "function 5 16 bpp", 2, 0x01000005, 0x0000abcd, 0, 0xffffffff, 0, 0);
}

static void
cmp_src_7(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-src-7",
                   "M6 RRG p. 2-112: function 7 stores a key-equal source XOR DP_SRC_FRGD_CLR, cut to the pixel")
        || !cp(r))
        return;
    cmp_copy(r, "function 7 16 bpp", 2, 0x01000007, 0x00001234, 0, 0xffffffff, 0x00ff00ff, 0);
    cmp_copy(r, "function 7 32 bpp", 4, 0x01000007, 0x00123456, 0, 0xffffffff, 0x80808080, 0);
}

static void
cmp_dst(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-dst",
                   "M6 RRG p. 2-112; radeon.h COMPARE_DST_*: CLR_CMP_FCN_DST 0, 1, 4, 5 on the destination key")
        || !cp(r))
        return;
    rr_note(r, "functions 4 and 5 follow the source's sense (ati-radeon-2d.md); an open hardware check there");
    cmp_copy(r, "destination function 0", 4, 0x00000000, 0, 0x00654321, 0xffffffff, 0, 0);
    cmp_copy(r, "destination function 1", 4, 0x00000100, 0, 0x00654321, 0xffffffff, 0, 0);
    cmp_copy(r, "destination function 4", 4, 0x00000400, 0, 0x00654321, 0xffffffff, 0, 0);
    cmp_copy(r, "destination function 5", 4, 0x00000500, 0, 0x00654321, 0xffffffff, 0, 0);
}

static void
cmp_select(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-select",
                   "M6 RRG p. 2-112; R128 SDK: CLR_CMP_SRC 0 destination, 1 source, 2 both, either blocking")
        || !cp(r))
        return;
    cmp_copy(r, "select 0 ignores the source function", 4, 0x00000001, 0x00345678, 0x00654321, 0xffffffff, 0, 0);
    cmp_copy(r, "select 1 ignores the destination", 4, 0x01000104, 0x00345678, 0x00654321, 0xffffffff, 0, 0);
    cmp_copy(r, "select 2 destination blocks", 4, 0x02000104, 0x00345678, 0x00654321, 0xffffffff, 0, 0);
    cmp_copy(r, "select 2 source decides", 4, 0x02000004, 0x00345678, 0x00654321, 0xffffffff, 0, 0);
}

static void
cmp_mask(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-mask",
                   "M6 RRG pp. 2-112, 2-113: CLR_CMP_MSK cut to the pixel width; keys CLR_CMP_CLR_SRC and _DST")
        || !cp(r))
        return;
    rr_note(r, "the registers are write-only, so their reset values are not read");
    cmp_copy(r, "source key under mask ABCD00FF at 16 bpp", 2, 0x01000004, 0x5a5a0042, 0, 0xabcd00ff, 0, 0);
    cmp_copy(r, "destination key under mask 1234FF00 at 16 bpp", 2, 0x00000400, 0, 0x77771100, 0x1234ff00, 0, 0);
    cmp_copy(r, "source key under mask 00FF00FF at 32 bpp", 4, 0x01000005, 0x99420042, 0, 0x00ff00ff, 0, 0);
}

static void
cmp_reserved(rr *r)
{
    if (!open_case(r, "rreg-2d-cmp-reserved", "M6 RRG p. 2-112 lists 0, 1, 4, 5, 7: functions 2, 3, 6 and select 3")
        || !cp(r))
        return;
    rr_note(r, "the docs give no rule for reserved functions; the pixels drawn as the source (of 384) are logged");
    cmp_copy(r, "source function 2 drawn", 4, 0x01000002, 0x00345678, 0, 0xffffffff, 0, 1);
    cmp_copy(r, "source function 3 drawn", 4, 0x01000003, 0x00345678, 0, 0xffffffff, 0, 1);
    cmp_copy(r, "source function 6 drawn", 4, 0x01000006, 0x00345678, 0, 0xffffffff, 0, 1);
    cmp_copy(r, "select 3 with function 1 drawn", 4, 0x03000101, 0x00345678, 0x00654321, 0xffffffff, 0, 1);
}

/* ---- source CLUT (D103 to D106) ---- */

static void
clut_addr(rr *r)
{
    if (!open_case(r, "rreg-2d-clut-addr", "M6 RRG p. 2-120: SRC_CLUT_ADDRESS [7:0], the CLUT index"))
        return;
    wr(r, SRC_CLUT_ADDRESS, 0x1a5);
    rr_check_mask(r, "SRC_CLUT_ADDRESS [7:0] after 1A5h", 0xff, 0xa5, rd(r, SRC_CLUT_ADDRESS));
    wr(r, SRC_CLUT_ADDRESS, 0x3c);
    rr_check_mask(r, "SRC_CLUT_ADDRESS [7:0] after 3Ch", 0xff, 0x3c, rd(r, SRC_CLUT_ADDRESS));
}

/* An MMIO blit of an 8 bpp source of indices through the CLUT (source datatype 5) onto a 16 bpp destination. */
static void
clut_blit_mm(rr *r, const rr_surf *src, const rr_surf *dst, int w, int h)
{
    mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, dst->bpp, SRCDT_CLUT, ROP_S, SRC_MEM), dst);
    fifo(r, 4);
    wr(r, SRC_PITCH_OFFSET, po(r, src));
    wr(r, SRC_Y_X, 0);
    wr(r, DST_Y_X, yx(1, 2));
    wr(r, DST_HEIGHT_WIDTH, yx(h, w));
    settle(r);
}

static void
clut_data(rr *r)
{
    if (!open_case(r, "rreg-2d-clut-data",
                   "M6 RRG p. 2-120; ati-radeon-2d.md: an SRC_CLUT_DATA write stores the entry and steps the index"))
        return;
    static const u8 idx[4] = { 0x10, 0x11, 0x12, 0x10 };
    rr_surf         src    = rr_surface(r, 4, 1, 1, 64);
    rr_surf         dst    = canvas(r, 8, 3, 2, 104);
    u32            *ref    = ref_of(&dst, 104);
    box             all    = whole(&dst);
    u32             e[3]   = { 0x1234, 0x5678, 0x9abc };

    for (u32 i = 0; i < 4; i++)
        rr_put(r, &src, i, 0, idx[i]);
    wr(r, SRC_CLUT_ADDRESS, 0x10);
    for (u32 i = 0; i < 3; i++)
        wr(r, SRC_CLUT_DATA, e[i]);
    rr_check_mask(r, "SRC_CLUT_ADDRESS after three writes", 0xff, 0x13, rd(r, SRC_CLUT_ADDRESS));
    clut_blit_mm(r, &src, &dst, 4, 1);
    for (int i = 0; i < 4; i++)
        ref_set(ref, &dst, &all, 2 + i, 1, e[idx[i] - 0x10]);
    rr_compare(r, "entries 10h-12h drawn", &dst, ref, 0);
}

static void
clut_read(rr *r)
{
    if (!open_case(r, "rreg-2d-clut-read",
                   "M6 RRG p. 2-120; ati-radeon-2d.md: an SRC_CLUT_DATA_RD read returns the entry and steps the index"))
        return;
    u32 e[4] = { 0x11112222, 0x33334444, 0x55556666, 0x77778888 };
    wr(r, SRC_CLUT_ADDRESS, 0x20);
    for (u32 i = 0; i < 4; i++)
        wr(r, SRC_CLUT_DATA, e[i]);
    wr(r, SRC_CLUT_ADDRESS, 0x20);
    for (u32 i = 0; i < 4; i++)
        rr_check(r, "SRC_CLUT_DATA_RD in turn", e[i], rd(r, SRC_CLUT_DATA_RD));
    rr_check_mask(r, "SRC_CLUT_ADDRESS after four reads", 0xff, 0x24, rd(r, SRC_CLUT_ADDRESS));
}

/* A 16x16 8 bpp source holding every index once, copied through the CLUT by BITBLT_MULTI (XP in-box's GMC 5ACC14F3h
   in shape). */
static void
clut_blit_pk(rr *r, const rr_surf *idx, const rr_surf *dst)
{
    pk_add(gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, dst->bpp, SRCDT_CLUT, ROP_S, SRC_MEM));
    pk_add(po(r, idx));
    pk_add(po(r, dst));
    pk_add(0);
    pk_add(0);
    pk_add((16u << 16) | 16);
    pk_go(r, OP_BITBLT_MULTI);
    settle(r);
}

static rr_surf
index_surface(rr *r)
{
    rr_surf s = rr_surface(r, 16, 16, 1, 64);
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 16; x++)
            rr_put(r, &s, x, y, y * 16 + x);
    return s;
}

static u32 clut_e[256];

static void
clut_format(rr *r)
{
    if (!open_case(r, "rreg-2d-clut-format",
                   "M6 RRG p. 2-117; XP in-box trace: 256 CLUT entries in the destination format, copied as they are")
        || !cp(r))
        return;
    rr_surf idx = index_surface(r);
    for (u32 i = 0; i < 256; i++)
        clut_e[i] = hash(i, 106, 1060);
    rr_pkt0_one(r, SRC_CLUT_ADDRESS, 0);
    rr_pkt0_same(r, SRC_CLUT_DATA, 256, clut_e);
    for (u32 k = 0; k < 2; k++) {
        u32     bpp = k ? 4 : 2;
        rr_surf d   = canvas(r, 16, 16, bpp, 1061 + k);
        u32    *ref = rr_ref_buffer(256);
        clut_blit_pk(r, &idx, &d);
        for (u32 i = 0; i < 256; i++)
            ref[i] = clut_e[i] & pmask(bpp);
        rr_compare(r, k ? "256 entries onto 32 bpp" : "256 entries onto 16 bpp", &d, ref, 0);
    }
}

/* ---- positions and triggers (D107 to D118) ---- */

static void
dst_width(rr *r)
{
    if (!open_case(r, "rreg-2d-dst-width",
                   "M6 RRG p. 2-89 and p. 2-80 trigger list: DST_WIDTH latches only, no Y advance"))
        return;
    rr_surf s   = canvas(r, 24, 12, 4, 107);
    u32    *ref = ref_of(&s, 107);
    rr_note(r, "the M6 RRG's DST_WIDTH text calls it an initiator; its trigger list (p. 2-80) leaves it out");
    mm_fill(r, &s, 0x00ff8000);
    fifo(r, 3);
    wr(r, DST_Y_X, yx(2, 3));
    wr(r, DST_HEIGHT, 4);
    wr(r, DST_WIDTH, 6);
    settle(r);
    rr_compare(r, "nothing drawn by DST_WIDTH", &s, ref, 0);
    rr_check(r, "DST_WIDTH reads back", 6, rd(r, DST_WIDTH));
    rr_check(r, "DST_Y unchanged", 2, rd(r, DST_Y));
}

static void
coord_regs(rr *r)
{
    if (!open_case(r, "rreg-2d-coord-regs", "M6 RRG pp. 2-90: DST_HEIGHT, SRC_X, SRC_Y, DST_X, DST_Y latch [13:0]"))
        return;
    rr_surf s   = canvas(r, 24, 12, 4, 108);
    rr_surf src = canvas(r, 16, 8, 4, 1081);
    u32    *ref = ref_of(&s, 108);
    box     all = whole(&s);
    mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_CMP_DIS, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM), &s);
    fifo(r, 6);
    wr(r, SRC_PITCH_OFFSET, po(r, &src));
    wr(r, SRC_X, 0x8001);
    wr(r, SRC_Y, 0x4002);
    wr(r, DST_X, 0xc005);
    wr(r, DST_Y, 0x4003);
    wr(r, DST_HEIGHT, 0x4004);
    rr_check(r, "SRC_X reads [13:0]", 1, rd(r, SRC_X));
    rr_check(r, "SRC_Y reads [13:0]", 2, rd(r, SRC_Y));
    rr_check(r, "DST_X reads [13:0]", 5, rd(r, DST_X));
    rr_check(r, "DST_Y reads [13:0]", 3, rd(r, DST_Y));
    rr_check(r, "DST_HEIGHT reads [13:0]", 4, rd(r, DST_HEIGHT));
    fifo(r, 1);
    wr(r, DST_HEIGHT_WIDTH, yx(4, 7));
    settle(r);
    ref_copy(ref, &s, &all, 5, 3, 1, 2, 7, 4, 1081);
    rr_compare(r, "a copy from the latched positions", &s, ref, 0);
}

/* A copy started by DST_HEIGHT_WIDTH after the two position writes given. */
static void
packed_pos(rr *r, u32 src_reg, u32 src_val, u32 dst_reg, u32 dst_val, u32 seed)
{
    rr_surf s   = canvas(r, 24, 12, 4, seed);
    rr_surf src = canvas(r, 16, 8, 4, seed + 1);
    u32    *ref = ref_of(&s, seed);
    box     all = whole(&s);
    mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_CMP_DIS, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM), &s);
    fifo(r, 3);
    wr(r, SRC_PITCH_OFFSET, po(r, &src));
    wr(r, src_reg, src_val);
    wr(r, dst_reg, dst_val);
    rr_check(r, "SRC_X", 1, rd(r, SRC_X));
    rr_check(r, "SRC_Y", 2, rd(r, SRC_Y));
    rr_check(r, "DST_X", 5, rd(r, DST_X));
    rr_check(r, "DST_Y", 3, rd(r, DST_Y));
    fifo(r, 1);
    wr(r, DST_HEIGHT_WIDTH, yx(4, 7));
    settle(r);
    ref_copy(ref, &s, &all, 5, 3, 1, 2, 7, 4, seed + 1);
    rr_compare(r, "a copy from the packed positions", &s, ref, 0);
    fifo(r, 1);
    wr(r, dst_reg, dst_reg == DST_Y_X ? ((0x3ffeu << 16) | 0x3ffd) : ((0x3ffdu << 16) | 0x3ffe));
    rr_check(r, "DST_X of a negative x", 0x3ffd, rd(r, DST_X));
    rr_check(r, "DST_Y of a negative y", 0x3ffe, rd(r, DST_Y));
}

static void
y_x(rr *r)
{
    if (!open_case(r, "rreg-2d-y-x", "M6 RRG p. 2-92: SRC_Y_X and DST_Y_X hold x [13:0], y [29:16]"))
        return;
    packed_pos(r, SRC_Y_X, (2u << 16) | 1, DST_Y_X, (3u << 16) | 5, 109);
}

static void
x_y(rr *r)
{
    if (!open_case(r, "rreg-2d-x-y", "M6 RRG pp. 2-109, 2-110: SRC_X_Y and DST_X_Y hold y [13:0], x [29:16]"))
        return;
    packed_pos(r, SRC_X_Y, (1u << 16) | 2, DST_X_Y, (5u << 16) | 3, 110);
}

/* A solid fill whose trigger is run by go; the 9x5 rectangle at (2, 3) is expected. */
static void
trigger(rr *r, const char *what, void (*go)(rr *r), u32 seed)
{
    rr_surf s   = canvas(r, 24, 12, 4, seed);
    u32    *ref = ref_of(&s, seed);
    box     all = whole(&s);
    mm_fill(r, &s, 0x0000ff80 + seed);
    go(r);
    settle(r);
    ref_rect(ref, &s, &all, 2, 3, 9, 5, 0x0000ff80 + seed);
    rr_compare(r, what, &s, ref, 0);
}

static void
go_height_width(rr *r)
{
    start_rect(r, 2, 3, 9, 5);
}

static void
go_width_height(rr *r)
{
    fifo(r, 2);
    wr(r, DST_Y_X, yx(3, 2));
    wr(r, DST_WIDTH_HEIGHT, (9u << 16) | 5);
}

static void
go_width_x(rr *r)
{
    fifo(r, 3);
    wr(r, DST_Y_X, yx(3, 0));
    wr(r, DST_HEIGHT, 5);
    wr(r, DST_WIDTH_X, (9u << 16) | 2);
}

static void
go_height_y(rr *r)
{
    fifo(r, 4);
    wr(r, DST_Y_X, yx(0, 2));
    wr(r, DST_HEIGHT, 0);
    wr(r, DST_WIDTH, 9);
    wr(r, DST_HEIGHT_Y, (5u << 16) | 3);
}

static void
go_hw8(rr *r)
{
    fifo(r, 2);
    wr(r, DST_Y_X, yx(3, 2));
    wr(r, DST_HEIGHT_WIDTH_8, (5u << 24) | (9u << 16));
}

static void
trig_height_width(rr *r)
{
    if (!open_case(r, "rreg-2d-trig-height-width", "M6 RRG p. 2-93: DST_HEIGHT_WIDTH, width [13:0], height [29:16], starts the op"))
        return;
    trigger(r, "DST_HEIGHT_WIDTH 9x5", go_height_width, 111);
}

static void
trig_width_height(rr *r)
{
    if (!open_case(r, "rreg-2d-trig-width-height",
                   "M6 RRG p. 2-110; DDX XAA: DST_WIDTH_HEIGHT, height [13:0], width [29:16], starts the op"))
        return;
    trigger(r, "DST_WIDTH_HEIGHT 9x5", go_width_height, 112);
}

static void
trig_width_x(rr *r)
{
    if (!open_case(r, "rreg-2d-trig-width-x",
                   "M6 RRG p. 2-109: DST_WIDTH_X, x [13:0], width [29:16], starts the op with the latched height"))
        return;
    trigger(r, "DST_WIDTH_X 9x5", go_width_x, 113);
}

static void
trig_height_y(rr *r)
{
    if (!open_case(r, "rreg-2d-trig-height-y",
                   "M6 RRG p. 2-111: DST_HEIGHT_Y, y [13:0], height [29:16], starts the op with the latched width"))
        return;
    trigger(r, "DST_HEIGHT_Y 9x5", go_height_y, 115);
}

static void
trig_hw8(rr *r)
{
    if (!open_case(r, "rreg-2d-trig-hw8",
                   "M6 RRG p. 2-109: DST_HEIGHT_WIDTH_8, width [23:16], height [31:24], starts the op"))
        return;
    trigger(r, "DST_HEIGHT_WIDTH_8 9x5", go_hw8, 116);
}

static void
trig_width_x_incy(rr *r)
{
    if (!open_case(r, "rreg-2d-trig-width-x-incy",
                   "M6 RRG p. 2-110: DST_WIDTH_X_INCY starts the op, then Y is incremented by the height"))
        return;
    rr_surf s   = canvas(r, 24, 12, 4, 114);
    u32    *ref = ref_of(&s, 114);
    box     all = whole(&s);
    mm_fill(r, &s, 0x00aa0000);
    fifo(r, 5);
    wr(r, DST_Y_X, yx(1, 0));
    wr(r, DST_HEIGHT, 3);
    wr(r, DST_WIDTH_X_INCY, (9u << 16) | 2);
    wr(r, DP_BRUSH_FRGD_CLR, 0x0000bb00);
    wr(r, DST_WIDTH_X_INCY, (9u << 16) | 2);
    settle(r);
    ref_rect(ref, &s, &all, 2, 1, 9, 3, 0x00aa0000);
    ref_rect(ref, &s, &all, 2, 4, 9, 3, 0x0000bb00);
    rr_compare(r, "two writes draw stacked rectangles", &s, ref, 0);
    rr_check(r, "DST_Y after two writes", 7, rd(r, DST_Y));
}

static void
op_kind(rr *r)
{
    if (!open_case(r, "rreg-2d-op-kind",
                   "M6 RRG p. 2-118: DP_SRC_SOURCE 2 copies, 3 or 4 waits for host data, else the brush paints"))
        return;
    rr_surf s   = canvas(r, 32, 12, 4, 118);
    rr_surf src = canvas(r, 16, 8, 4, 1181);
    u32    *ref = ref_of(&s, 118);
    box     all = whole(&s);

    mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_CMP_DIS, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM), &s);
    fifo(r, 2);
    wr(r, SRC_PITCH_OFFSET, po(r, &src));
    wr(r, SRC_Y_X, yx(1, 2));
    start_rect(r, 1, 1, 5, 4);
    settle(r);
    ref_copy(ref, &s, &all, 1, 1, 2, 1, 5, 4, 1181);
    rr_compare(r, "source 2 copies", &s, ref, 0);

    fill_words(hd, 12, 1182);
    mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST), &s);
    start_rect(r, 10, 1, 4, 3);
    rr_compare(r, "source 3 draws nothing before its data", &s, ref, 0);
    host_write(r, hd, 12, HD_ATI);
    settle(r);
    ref_color(ref, &s, &all, 10, 1, 4, 3, hd);
    rr_compare(r, "source 3 draws its data", &s, ref, 0);

    mm_fill(r, &s, 0x00777777);
    start_rect(r, 18, 2, 6, 6);
    settle(r);
    ref_rect(ref, &s, &all, 18, 2, 6, 6, 0x00777777);
    rr_compare(r, "source 0 paints the brush", &s, ref, 0);
}

/* ---- lines (D120, D121) ---- */

static void
line_start_end(rr *r)
{
    if (!open_case(r, "rreg-2d-line-start-end",
                   "M6 RRG pp. 2-114, 2-115; DDX RADEONSubsequentSolidTwoPointLine: DST_LINE_END draws from START"))
        return;
    rr_surf s    = canvas(r, 32, 24, 4, 120);
    u32    *ref  = ref_of(&s, 120);
    u8     *mask = rr_mask_buffer(s.w * s.h);
    box     all  = whole(&s);
    u32     c    = 0x0012ab34;

    rr_note(r, "the last pixel of a line is open (the DDX draws it apart unless OMIT_LAST): left out of the check");
    mm_fill(r, &s, c);
    fifo(r, 3);
    wr(r, DST_LINE_START, yx(2, 2));
    wr(r, DST_LINE_PATCOUNT, 5);
    wr(r, DST_LINE_START, yx(2, 2));
    rr_check_mask(r, "DST_LINE_PATCOUNT cleared by DST_LINE_START", 0x1f, 0, rd(r, DST_LINE_PATCOUNT));
    fifo(r, 4);
    wr(r, DST_LINE_END, yx(2, 12));
    wr(r, DST_LINE_END, yx(10, 12));
    wr(r, DST_LINE_START, yx(14, 3));
    wr(r, DST_LINE_END, yx(22, 11));
    settle(r);
    rr_check(r, "DST_LINE_START holds the last END", yx(22, 11), rd(r, DST_LINE_START));
    for (int i = 0; i < 10; i++)
        ref_set(ref, &s, &all, 2 + i, 2, c);
    for (int i = 0; i < 8; i++)
        ref_set(ref, &s, &all, 12, 2 + i, c);
    for (int i = 0; i < 8; i++)
        ref_set(ref, &s, &all, 3 + i, 14 + i, c);
    for (u32 i = 0; i < s.w * s.h; i++)
        mask[i] = 1;
    mask[10 * s.w + 12] = 0;
    mask[22 * s.w + 11] = 0;
    rr_compare(r, "a polyline and a diagonal", &s, ref, mask);
}

/* The register line (ati-radeon-2d.md, Lines; R128 RRG): from DST_Y_X, DST_BRES_LNTH pixels; at each, the minor axis
   steps and DST_BRES_DEC is added when the error is positive, or zero for an X-major line with DST_Y_DIR 0 or a
   Y-major one with DST_X_DIR 0 (BRES_SIGN); DST_BRES_INC is added every pixel. */
static void
bres(rr *r, u32 *ref, const rr_surf *s, int x, int y, int err, int inc, int dec, int n, int xdir, int ydir, int ymaj,
     u32 c)
{
    box all = whole(s);
    int zero = (!ymaj && !ydir) || (ymaj && !xdir);
    fifo(r, 6);
    wr(r, DP_CNTL_XDIR_YDIR_YMAJOR, (xdir ? 0x80000000u : 0) | (ydir ? 0x8000u : 0) | (ymaj ? 4u : 0));
    wr(r, DST_Y_X, yx(y, x));
    wr(r, DST_BRES_ERR, (u32) err);
    wr(r, DST_BRES_INC, (u32) inc);
    wr(r, DST_BRES_DEC, (u32) dec);
    wr(r, DST_BRES_LNTH, (u32) n);
    for (int i = 0; i < n; i++) {
        ref_set(ref, s, &all, x, y, c);
        if (err > 0 || (err == 0 && zero)) {
            if (ymaj)
                x += xdir ? 1 : -1;
            else
                y += ydir ? 1 : -1;
            err += dec;
        }
        err += inc;
        if (ymaj)
            y += ydir ? 1 : -1;
        else
            x += xdir ? 1 : -1;
    }
}

static void
bres_line(rr *r)
{
    if (!open_case(r, "rreg-2d-bres-line",
                   "R128 RRG DST_BRES_*, BRES_SIGN; DDX radeon_reg.h: DST_BRES_LNTH draws a Bresenham line"))
        return;
    rr_surf s   = canvas(r, 32, 24, 4, 121);
    u32    *ref = ref_of(&s, 121);
    mm_fill(r, &s, 0x00fedcba);
    bres(r, ref, &s, 2, 2, -2, 6, -16, 8, 1, 1, 0, 0x00fedcba);
    bres(r, ref, &s, 2, 12, -2, 6, -16, 8, 1, 0, 0, 0x00fedcba);
    bres(r, ref, &s, 20, 14, -2, 6, -16, 8, 0, 1, 1, 0x00fedcba);
    settle(r);
    rr_compare(r, "three lines down up and Y-major", &s, ref, 0);
}

/* ---- swaps, XOP, cache (D122 to D126) ---- */

static void
endian(rr *r)
{
    if (!open_case(r, "rreg-2d-endian",
                   "M6 RRG p. 2-113: DP_SRC_ENDIAN, DP_DST_ENDIAN 1 16-bit, 2 32-bit, 3 half-dword swaps"))
        return;
    static const char *what[2][3] = { { "DP_SRC_ENDIAN 1", "DP_SRC_ENDIAN 2", "DP_SRC_ENDIAN 3" },
                                      { "DP_DST_ENDIAN 1", "DP_DST_ENDIAN 2", "DP_DST_ENDIAN 3" } };
    for (u32 k = 0; k < 6; k++) {
        u32     side = k / 3, m = k % 3 + 1;
        rr_surf s    = canvas(r, 8, 2, 4, 1220 + k);
        rr_surf src  = canvas(r, 8, 2, 4, 1230 + k);
        u32    *ref  = ref_of(&s, 1220 + k);
        box     all  = whole(&s);
        mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM), &s);
        fifo(r, 4);
        wr(r, SRC_PITCH_OFFSET, po(r, &src));
        wr(r, DP_SRC_ENDIAN, side ? 0 : m);
        wr(r, DP_DST_ENDIAN, side ? m : 0);
        wr(r, SRC_Y_X, 0);
        start_rect(r, 2, 1, 4, 1);
        settle(r);
        for (int i = 0; i < 4; i++)
            ref_set(ref, &s, &all, 2 + i, 1, swapped(hash((u32) i, 0, 1230 + k), m));
        rr_compare(r, what[side][m - 1], &s, ref, 0);
    }
    fifo(r, 2);
    wr(r, DP_SRC_ENDIAN, 0);
    wr(r, DP_DST_ENDIAN, 0);
}

static void
xop(rr *r)
{
    if (!open_case(r, "rreg-2d-xop",
                   "M6 RRG p. 2-122: DP_XOP XOP_OP [25:24] 0 normal, 1 D3D/OpenGL blend, 2 alpha blend; overrides the ROP"))
        return;
    static const u32 ops[3] = { 0, 0x01808080, 0x02808080 };
    for (u32 k = 0; k < 3; k++) {
        rr_surf s   = canvas(r, 16, 4, 4, 1240 + k);
        rr_surf src = canvas(r, 16, 4, 4, 1243 + k);
        u32    *ref = ref_of(&s, 1240 + k);
        box     all = whole(&s);
        mm_op(r, gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM), &s);
        fifo(r, 3);
        wr(r, SRC_PITCH_OFFSET, po(r, &src));
        wr(r, DP_XOP, ops[k]);
        wr(r, SRC_Y_X, 0);
        start_rect(r, 0, 0, 16, 4);
        settle(r);
        ref_copy(ref, &s, &all, 0, 0, 0, 0, 16, 4, 1243 + k);
        if (!k)
            rr_compare(r, "XOP_OP 0 keeps the ROP", &s, ref, 0);
        else
            rr_info(r, k == 1 ? "XOP_OP 1 pixels equal to the plain copy" : "XOP_OP 2 pixels equal to the plain copy",
                    64 - differ(r, &s, ref));
    }
    rr_note(r, "the M6 RRG gives no formula for XOP_A, XOP_B and XOP_C: XOP_OP 1 and 2 are logged, of 64 pixels");
    fifo(r, 1);
    wr(r, DP_XOP, 0);
}

static void
undoc_regs(rr *r)
{
    if (!open_case(r, "rreg-2d-undoc-regs",
                   "DDX radeon_reg.h; M6 RRG p. 2-123: BRUSH_SCALE, PD2_DATA, DST_BRES_LNTH_SUB have no description"))
        return;
    rr_surf s   = canvas(r, 16, 8, 4, 124);
    u32    *ref = ref_of(&s, 124);
    rr_note(r, "the docs describe none of the three: the values read back and the pixels changed are logged");
    mm_fill(r, &s, 0x00808080);
    fifo(r, 4);
    wr(r, DST_Y_X, 0);
    wr(r, BRUSH_SCALE, 3);
    wr(r, PD2_DATA, 3);
    wr(r, DST_BRES_LNTH_SUB, 0);
    settle(r);
    rr_info(r, "BRUSH_SCALE after 3", rd(r, BRUSH_SCALE));
    rr_info(r, "PD2_DATA after 3", rd(r, PD2_DATA));
    rr_info(r, "DST_BRES_LNTH_SUB after 0", rd(r, DST_BRES_LNTH_SUB));
    rr_info(r, "pixels changed", differ(r, &s, ref));
}

static void
dstcache_mode(rr *r)
{
    if (!open_case(r, "rreg-2d-dstcache-mode",
                   "M6 RRG p. 2-123; radeontool dump of an RV100 after POST (Launchpad 272991): RB2D_DSTCACHE_MODE 300h"))
        return;
    u32 post = rd(r, RB2D_DSTCACHE_MODE);
    if (r->tcl)
        rr_info(r, "RB2D_DSTCACHE_MODE after POST (no R100 dump)", post);
    else
        rr_check(r, "RB2D_DSTCACHE_MODE after POST", 0x300, post);
    rr_note(r, "DSTCACHE_MODE (1710h) is write-only in the M6 RRG; whether it is 3428h is open");
    rr_info(r, "DSTCACHE_MODE read", rd(r, DSTCACHE_MODE));
    wr(r, RB2D_DSTCACHE_MODE, 0);
    rr_info(r, "RB2D_DSTCACHE_MODE after 0 (radeonfb)", rd(r, RB2D_DSTCACHE_MODE));
    rr_info(r, "DSTCACHE_MODE after 3428h = 0", rd(r, DSTCACHE_MODE));
    wr(r, RB2D_DSTCACHE_MODE, post);
}

static void
dstcache_flush(rr *r)
{
    if (!open_case(r, "rreg-2d-dstcache-flush",
                   "XP in-box trace (T27.6): DSTCACHE_CTLSTAT Fh, WAIT_UNTIL 2D idle-clean, a fence; DDX: DC_BUSY [31]")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 32, 8, 4, 126);
    u32    *ref = ref_of(&s, 126);
    box     all = whole(&s);
    u32     t0;
    wr(r, SCRATCH_REG0 + 8, 0);
    pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
    pk_add(po(r, &s));
    pk_add(0x00313233);
    pk_add(0);
    pk_add((32u << 16) | 8);
    pk_go(r, OP_PAINT_MULTI);
    rr_pkt0_one(r, DSTCACHE_CTLSTAT, DC_FLUSH_ALL);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_2D_IDLECLEAN | WAIT_DMA_GUI_IDLE);
    rr_pkt0_one(r, SCRATCH_REG0 + 8, 0x52524432);
    rr_cp_wait(r, 2000);
    t0 = plat_ms();
    while (rd(r, SCRATCH_REG0 + 8) != 0x52524432 && plat_ms() - t0 < 2000)
        ;
    rr_check(r, "SCRATCH_REG2 fence behind the flush", 0x52524432, rd(r, SCRATCH_REG0 + 8));
    ref_rect(ref, &s, &all, 0, 0, 32, 8, 0x00313233);
    rr_compare(r, "the fill in memory after the stream flush", &s, ref, 0);
    wr(r, RB2D_DSTCACHE_CTLSTAT, DC_FLUSH_ALL);
    t0 = plat_ms();
    while ((rd(r, RB2D_DSTCACHE_CTLSTAT) & DC_BUSY) && plat_ms() - t0 < 2000)
        ;
    rr_check_mask(r, "RB2D_DSTCACHE_CTLSTAT DC_BUSY clear after Fh", DC_BUSY, 0, rd(r, RB2D_DSTCACHE_CTLSTAT));
}

/* ---- packets (D127 to D157) ---- */

static const u32 glyph_a[1] = { 0xa5c38e71 };
static const u32 glyph_b[2] = { 0x6e3b19f4, 0x00c75d2a };
static const u32 glyph_c[1] = { 0x3c5a9600 };

static void
pkt_settings(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-settings",
                   "R128 SDK Table F-1; Catalyst 6.2, 7189 and XP traces: the setup dwords each packet takes")
        || !cp(r))
        return;
    box clip = { 3, 2, 26, 10 };
    {
        rr_surf s   = canvas(r, 32, 12, 4, 1271);
        u32    *ref = ref_of(&s, 1271);
        pk_add(gmc(GMC_ALL4 | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
        pk_add(po(r, &s));
        pk_add(yx(clip.t, clip.l));
        pk_add(yx(clip.b, clip.r));
        pk_add(0x00a0b0c0);
        pk_add((1u << 16) | 1);
        pk_add((30u << 16) | 10);
        pk_go(r, OP_PAINT_MULTI);
        settle(r);
        ref_rect(ref, &s, &clip, 1, 1, 30, 10, 0x00a0b0c0);
        rr_compare(r, "PAINT_MULTI takes the GMC 1 and 3 dwords", &s, ref, 0);
    }
    {
        rr_surf s   = canvas(r, 32, 12, 4, 1272);
        u32    *ref = ref_of(&s, 1272);
        fill_words(hd, 24, 1273);
        pk_add(gmc(GMC_ALL4 | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST_B));
        pk_add(po(r, &s));
        pk_add(0x1fff1fff);
        pk_add(yx(clip.t, clip.l));
        pk_add(yx(clip.b, clip.r));
        pk_add(0);
        pk_add(0);
        pk_add(yx(1, 22));
        pk_add(yx(4, 6));
        pk_add(24);
        for (u32 i = 0; i < 24; i++)
            pk_add(hd[i]);
        pk_go(r, OP_HOSTDATA_BLT);
        settle(r);
        ref_color(ref, &s, &clip, 22, 1, 6, 4, hd);
        rr_compare(r, "HOSTDATA_BLT takes the GMC 1 2 and 3 dwords", &s, ref, 0);
    }
    {
        rr_surf s   = canvas(r, 32, 12, 4, 1274);
        rr_surf src = canvas(r, 32, 12, 4, 1275);
        u32    *ref = ref_of(&s, 1274);
        u32     pat[2] = { 0x3c66c381, 0x7e18a55a }, fg = 0x00ff00ff, bg = 0x00102030;
        wr(r, BRUSH_Y_X, 0x0305);
        pk_add(gmc(GMC_ALL4 | GMC_LD_BRUSH | GMC_PLAIN, BRUSH_8X8, 4, SRCDT_COLOR, ROP_PSX, SRC_MEM));
        pk_add(po(r, &src));
        pk_add(po(r, &s));
        pk_add(0x1fff1fff);
        pk_add(yx(clip.t, clip.l));
        pk_add(yx(clip.b, clip.r));
        pk_add(bg);
        pk_add(fg);
        pk_add(pat[0]);
        pk_add(pat[1]);
        pk_add(0);
        pk_add((4u << 16) | 1);
        pk_add((2u << 16) | 0);
        pk_add((28u << 16) | 11);
        pk_go(r, OP_BITBLT_MULTI);
        settle(r);
        for (int y = 0; y < 11; y++)
            for (int x = 0; x < 28; x++) {
                int dx = 2 + x, dy = y;
                u32 row = (pat[(dy & 7) >> 2] >> (8 * (dy & 3))) & 0xff;
                u32 p   = ((row >> (7 - (dx & 7))) & 1) ? fg : bg;
                ref_set(ref, &s, &clip, dx, dy, p ^ hash((u32) (4 + x), (u32) (1 + y), 1275));
            }
        rr_compare(r, "BITBLT_MULTI takes every setup dword and BRUSH_Y_X", &s, ref, 0);
        rr_check(r, "BRUSH_Y_X loaded from the packet", 0, rd(r, BRUSH_Y_X));
    }
    {
        static const glyph g[2] = { { 2, 6, 5, 4, glyph_a }, { 7, 5, 9, 5, glyph_b } };
        rr_surf            s    = canvas(r, 32, 12, 4, 1276);
        u32               *ref  = ref_of(&s, 1276);
        pk_add(gmc(GMC_ALL4 | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_LEAVE, ROP_S, SRC_HOST));
        pk_add(po(r, &s));
        pk_add(yx(clip.t, clip.l));
        pk_add(yx(clip.b, clip.r));
        pk_add(0x00445566);
        pk_add(yx(8, 1));
        text_body(g, 2);
        pk_go(r, OP_SMALLTEXT);
        settle(r);
        text_ref(ref, &s, &clip, 1, 8, g, 2, 0x00445566);
        rr_compare(r, "SMALLTEXT takes the GMC 1 and 3 dwords and no brush", &s, ref, 0);
    }
}

static void
pkt_91h(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-91h",
                   "DDX; Cat 6.2 and XP in-box traces: PAINT corner pairs y << 16 | x, bottom-right out, signed 16-bit")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 32, 12, 4, 128);
    u32    *ref = ref_of(&s, 128);
    box     all = whole(&s);
    pk_add(gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
    pk_add(po(r, &s));
    pk_add(0);
    pk_add(yx(12, 32));
    pk_add(0x00918191);
    pk_add(yx(1, 2));
    pk_add(yx(5, 10));
    pk_add(yx(-2, -3));
    pk_add(yx(3, 4));
    pk_add(yx(8, 20));
    pk_add(yx(10, 0x7fff));
    pk_go(r, OP_PAINT);
    settle(r);
    ref_rect(ref, &s, &all, 2, 1, 8, 4, 0x00918191);
    ref_rect(ref, &s, &all, -3, -2, 7, 5, 0x00918191);
    ref_rect(ref, &s, &all, 20, 8, 100, 2, 0x00918191);
    rr_compare(r, "three corner pairs", &s, ref, 0);
}

static void
pkt_92h(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-92h", "DDX; Cat 6.2 trace: BITBLT sx << 16 | sy, dx << 16 | dy, w << 16 | h")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 32, 12, 4, 129);
    rr_surf src = canvas(r, 24, 12, 4, 1291);
    u32    *ref = ref_of(&s, 129);
    box     all = whole(&s);
    pk_add(gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM));
    pk_add(po(r, &src));
    pk_add(po(r, &s));
    pk_add((3u << 16) | 2);
    pk_add((10u << 16) | 4);
    pk_add((12u << 16) | 7);
    pk_go(r, OP_BITBLT);
    settle(r);
    ref_copy(ref, &s, &all, 10, 4, 3, 2, 12, 7, 1291);
    rr_compare(r, "one copy", &s, ref, 0);
}

/* The 8x7 cross both Windows 98 drivers draw at boot (traces; ati-radeon-2d.md, SMALLTEXT string). */
static const u32 cross[2] = { 0x183c66c3, 0x00c3663c };

static void
pkt_93h_one(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-93h-one",
                   "Cat 6.2 trace (T30.5); ati-radeon-cp.md Microcode builds: one header a glyph under Linux's R100_cp.bin")
        || !cp(r))
        return;
    static const glyph g[2] = { { 1, 9, 8, 7, cross }, { 10, 9, 8, 7, cross } };
    rr_surf            s    = canvas(r, 64, 16, 1, 130);
    u32               *ref  = ref_of(&s, 130);
    box                clip = { 0, 0, 64, 16 };
    pk_add(0x73cc12fa);
    pk_add(po(r, &s));
    pk_add(0);
    pk_add(yx(16, 64));
    pk_add(0xffff00fc);
    pk_add(yx(12, 10));
    text_body(g, 2);
    pk_go(r, OP_SMALLTEXT);
    settle(r);
    text_ref(ref, &s, &clip, 10, 12, g, 2, 0xfc);
    rr_compare(r, "two crosses at 11 3 and 21 3", &s, ref, 0);
}

static void
pkt_93h_two(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-93h-two", "7189 trace (T21.2): two headers a glyph under ATI 4.13.7189's build"))
        return;
    rr_skip(r, "needs ATI 4.13.7189's microcode (hash 0A478540h); rreg loads Linux's R100_cp.bin, one header a glyph");
}

static void
pkt_93h_glyph(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-93h-glyph",
                   "R128 SDK pp. F-21, F-22; ATI traces: dX, dY signed, W or H 0 moves the pen, top-left (x + dX, y - dY)")
        || !cp(r))
        return;
    static const glyph g[6] = { { 2, 6, 5, 4, glyph_a },  { -1, -2, 3, 2, glyph_c }, { 7, 0, 0, 0, 0 },
                                { 3, 3, 9, 3, glyph_a },  { 12, 4, 4, 0, 0 },        { 2, 1, 4, 2, glyph_c } };
    rr_surf            s    = canvas(r, 48, 16, 2, 132);
    u32               *ref  = ref_of(&s, 132);
    box                clip = { 0, 0, 48, 16 };
    pk_add(gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_AUX_DIS | GMC_PLAIN, BRUSH_NONE, 2, SRCDT_LEAVE, ROP_S, SRC_HOST));
    pk_add(po(r, &s));
    pk_add(0);
    pk_add(yx(16, 48));
    pk_add(0x1234abcd);
    pk_add(yx(10, 8));
    text_body(g, 6);
    pk_go(r, OP_SMALLTEXT);
    settle(r);
    text_ref(ref, &s, &clip, 8, 10, g, 6, 0xabcd);
    rr_compare(r, "six glyphs with negative steps and spaces", &s, ref, 0);
}

static void
pkt_94h_color(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-94h-color",
                   "DDX; XP in-box trace (T19.4): HOSTDATA_BLT colour FRGD, BKGD, y << 16 | x, h << 16 | w, count, data")
        || !cp(r))
        return;
    for (u32 k = 0; k < 2; k++) {
        u32     bpp = k ? 2 : 4;
        rr_surf s   = canvas(r, 16, 8, bpp, 1330 + k);
        u32    *ref = ref_of(&s, 1330 + k);
        box     all = whole(&s);
        u32     n   = (15 * bpp + 3) / 4;
        fill_words(hd, n, 1332 + k);
        pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, bpp, SRCDT_COLOR, ROP_S, SRC_HOST_B));
        pk_add(po(r, &s));
        pk_add(0);
        pk_add(0);
        pk_add(yx(2, 3));
        pk_add(yx(3, 5));
        pk_add(k ? 15 : n);
        for (u32 i = 0; i < n; i++)
            pk_add(hd[i]);
        pk_go(r, OP_HOSTDATA_BLT);
        settle(r);
        ref_color(ref, &s, &all, 3, 2, 5, 3, hd);
        rr_compare(r, k ? "16 bpp 5x3 with the count in pixels" : "32 bpp 5x3 with the count in dwords", &s, ref, 0);
    }
}

static void
pkt_94h_mono(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-94h-mono",
                   "DDX RADEONCPScanlinePacket; M6 RRG p. 2-118: HOSTDATA_BLT mono rows by SRC_SOURCE and datatype")
        || !cp(r))
        return;
    {
        rr_surf s    = canvas(r, 48, 24, 4, 1340);
        u32    *ref  = ref_of(&s, 1340);
        box     clip = { 4, 3, 14, 19 };
        fill_words(hd, 16, 1341);
        pk_add(0x13cc56fa);
        pk_add(po(r, &s));
        pk_add(yx(3, 4));
        pk_add(yx(19, 14));
        pk_add(0x00ffffff);
        pk_add(0xffffffff);
        pk_add(yx(3, 4));
        pk_add(yx(16, 32));
        pk_add(16);
        for (u32 i = 0; i < 16; i++)
            pk_add(hd[i]);
        pk_go(r, OP_HOSTDATA_BLT);
        settle(r);
        ref_mono(ref, &s, &clip, 4, 3, 32, 16, hd, 32, 1, 0x00ffffff, 0, 1);
        rr_compare(r, "the DDX expansion 10x16 padded to 32", &s, ref, 0);
    }
    for (u32 k = 0; k < 2; k++) {
        rr_surf s   = canvas(r, 16, 10, 4, 1342 + k);
        u32    *ref = ref_of(&s, 1342 + k);
        box     all = whole(&s);
        fill_words(hd, 2, 1344 + k);
        pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_MONO, ROP_S, k ? SRC_HOST : SRC_HOST_B));
        pk_add(po(r, &s));
        pk_add(0x00ff0000);
        pk_add(0x000000ff);
        pk_add(yx(2, 3));
        pk_add(yx(6, 5));
        pk_add(2);
        pk_add(hd[0]);
        pk_add(hd[1]);
        pk_go(r, OP_HOSTDATA_BLT);
        settle(r);
        if (!k) {
            ref_mono(ref, &s, &all, 3, 2, 5, 6, hd, 8, 0, 0x00ff0000, 0xff, 0);
            rr_compare(r, "source 4 5x6 byte rows", &s, ref, 0);
            continue;
        }
        rr_note(r, "source 3 rows in this packet: bit-packed (host data rule) or byte rows (model); open");
        ref_mono(ref, &s, &all, 3, 2, 5, 6, hd, 5, 0, 0x00ff0000, 0xff, 0);
        u32 packed = differ(r, &s, ref) == 0;
        ref_mono(ref, &s, &all, 3, 2, 5, 6, hd, 8, 0, 0x00ff0000, 0xff, 0);
        u32 bytes = differ(r, &s, ref) == 0;
        rr_info(r, "source 3 reading 1 bit-packed 2 byte rows 0 neither", packed ? 1 : bytes ? 2 : 0);
    }
}

static void
pkt_94h_glyphs(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-94h-glyphs",
                   "R128 SDK Tables F-12, F-13: HOSTDATA_BLT source 3 datatype 1, records y << 16 | x, h << 16 | w, count, rows")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 24, 12, 2, 135);
    u32    *ref = ref_of(&s, 135);
    box     all = whole(&s);
    pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 2, SRCDT_LEAVE, ROP_S, SRC_HOST));
    pk_add(po(r, &s));
    pk_add(0x0000f81f);
    pk_add(0);
    pk_add(yx(1, 2));
    pk_add(yx(4, 5));
    pk_add(1);
    pk_add(glyph_a[0]);
    pk_add(yx(3, 12));
    pk_add(yx(6, 9));
    pk_add(2);
    pk_add(glyph_b[0]);
    pk_add(glyph_b[1]);
    pk_go(r, OP_HOSTDATA_BLT);
    settle(r);
    ref_mono(ref, &s, &all, 2, 1, 5, 4, glyph_a, 5, 0, 0xf81f, 0, 1);
    ref_mono(ref, &s, &all, 12, 3, 9, 6, glyph_b, 9, 0, 0xf81f, 0, 1);
    rr_compare(r, "two glyph records", &s, ref, 0);
}

static const int poly_x[4] = { 2, 9, 9, 3 }, poly_y[4] = { 2, 5, 12, 12 };

/* The polyline's pixels: each segment without its last pixel, so a joint is drawn once; the pattern index runs on
   through the joints. */
static void
poly_ref(u32 *ref, const rr_surf *s, u32 fg, u32 bg, u32 pattern, int patterned)
{
    box all = whole(s);
    int px[64], py[64];
    u32 k   = 0;
    for (int seg = 0; seg < 3; seg++) {
        u32 n = walk(poly_x[seg], poly_y[seg], poly_x[seg + 1], poly_y[seg + 1], 0, px, py);
        for (u32 i = 0; i < n; i++, k++) {
            u32 bit = (pattern >> (8 * ((k >> 3) & 3) + 7 - (k & 7))) & 1;
            ref_set(ref, s, &all, px[i], py[i], (!patterned || bit) ? fg : bg);
        }
    }
}

static void
pkt_95h(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-95h",
                   "R128 RRG; Cat 6.2 trace: POLYLINE points joined, no closing segment, last pixel out, 32x1 phase carried")
        || !cp(r))
        return;
    for (u32 k = 0; k < 2; k++) {
        rr_surf s       = canvas(r, 16, 16, 4, 1370 + k);
        u32    *ref     = ref_of(&s, 1370 + k);
        u32     pattern = 0x5b9e0f3c;
        pk_add(gmc(GMC_DST_PO | GMC_PLAIN, k ? BRUSH_32X1 : BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
        pk_add(po(r, &s));
        if (k) {
            pk_add(0x00000077);
            pk_add(0x00ee0000);
            pk_add(pattern);
        } else
            pk_add(0x0000ee00);
        for (int i = 0; i < 4; i++)
            pk_add(yx(poly_y[i], poly_x[i]));
        pk_go(r, OP_POLYLINE);
        settle(r);
        poly_ref(ref, &s, k ? 0x00ee0000 : 0x0000ee00, 0x77, pattern, (int) k);
        rr_compare(r, k ? "three segments with a 32x1 brush" : "three segments solid", &s, ref, 0);
    }
}

static void
pkt_98h(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-98h",
                   "DDX; Cat 6.2 trace: POLYSCANLINES count, per entry spans, h << 16 | y, xr << 16 | xl, xr out")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 24, 10, 4, 138);
    u32    *ref = ref_of(&s, 138);
    box     all = whole(&s);
    pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
    pk_add(po(r, &s));
    pk_add(0x00989898);
    pk_add(3);
    pk_add(2);
    pk_add(yx(3, 1));
    pk_add((6u << 16) | 2);
    pk_add((13u << 16) | 10);
    pk_add(0);
    pk_add(yx(2, 5));
    pk_add(1);
    pk_add(yx(2, 6));
    pk_add((20u << 16) | 4);
    pk_go(r, OP_POLYSCANLINES);
    settle(r);
    ref_rect(ref, &s, &all, 2, 1, 4, 3, 0x00989898);
    ref_rect(ref, &s, &all, 10, 1, 3, 3, 0x00989898);
    ref_rect(ref, &s, &all, 4, 6, 16, 2, 0x00989898);
    rr_compare(r, "three entries one without spans", &s, ref, 0);
}

static void
pkt_98h_latch(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-98h-latch",
                   "R128 SDK Tables F-27, F-28: a POLYSCANLINES with settings only latches state for PLY_NEXTSCAN")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 32, 10, 4, 139);
    u32    *ref = ref_of(&s, 139);
    box     c   = { 2, 1, 30, 10 };
    pk_add(gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
    pk_add(po(r, &s));
    pk_add(yx(c.t, c.l));
    pk_add(yx(c.b, c.r));
    pk_add(0x00139139);
    pk_go(r, OP_POLYSCANLINES);
    settle(r);
    rr_compare(r, "settings only draw nothing", &s, ref, 0);
    pk_add(yx(3, 2));
    pk_add((8u << 16) | 0);
    pk_add((40u << 16) | 20);
    pk_go(r, OP_PLY_NEXTSCAN);
    settle(r);
    ref_rect(ref, &s, &c, 0, 2, 8, 3, 0x00139139);
    ref_rect(ref, &s, &c, 20, 2, 20, 3, 0x00139139);
    rr_compare(r, "PLY_NEXTSCAN with the latched state", &s, ref, 0);
}

static void
pkt_99h(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-99h",
                   "R128 SDK; ati-radeon-2d.md NEXT_CHAR: 99h settings, y << 16 | x, h << 16 | w, then the data")
        || !cp(r))
        return;
    {
        rr_surf s   = canvas(r, 32, 12, 4, 140);
        u32    *ref = ref_of(&s, 140);
        box     c   = { 0, 0, 32, 12 };
        rr_pkt0_one(r, DP_SRC_FRGD_CLR, 0x00140140);
        pk_add(gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_LEAVE, ROP_S, SRC_HOST));
        pk_add(po(r, &s));
        pk_add(0);
        pk_add(yx(12, 32));
        pk_add(yx(2, 3));
        pk_add(yx(4, 5));
        pk_add(glyph_a[0]);
        pk_go(r, OP_NEXT_CHAR_GMC);
        settle(r);
        ref_mono(ref, &s, &c, 3, 2, 5, 4, glyph_a, 5, 0, 0x00140140, 0, 1);
        rr_compare(r, "a 5x4 mono glyph", &s, ref, 0);
    }
    {
        rr_surf s   = canvas(r, 16, 8, 2, 1401);
        u32    *ref = ref_of(&s, 1401);
        box     c   = { 0, 0, 16, 8 };
        fill_words(hd, 3, 1402);
        pk_add(gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_NONE, 2, SRCDT_COLOR, ROP_S, SRC_HOST));
        pk_add(po(r, &s));
        pk_add(0);
        pk_add(yx(8, 16));
        pk_add(yx(1, 2));
        pk_add(yx(2, 3));
        for (u32 i = 0; i < 3; i++)
            pk_add(hd[i]);
        pk_go(r, OP_NEXT_CHAR_GMC);
        settle(r);
        ref_color(ref, &s, &c, 2, 1, 3, 2, hd);
        rr_compare(r, "3x2 colour pixels", &s, ref, 0);
    }
}

static void
pkt_19h(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-19h",
                   "XP in-box trace; R128 SDK Table F-30: NEXT_CHAR after a HOSTDATA_BLT with no data, latched state")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 40, 12, 4, 141);
    u32    *ref = ref_of(&s, 141);
    box     all = whole(&s);
    pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_LEAVE, ROP_S, SRC_HOST));
    pk_add(po(r, &s));
    pk_add(0x00191919);
    pk_add(0);
    pk_go(r, OP_HOSTDATA_BLT);
    pk_add(yx(2, 3));
    pk_add(yx(4, 5));
    pk_add(glyph_a[0]);
    pk_go(r, OP_NEXT_CHAR);
    pk_add(yx(5, 12));
    pk_add(yx(6, 9));
    pk_add(glyph_b[0]);
    pk_add(glyph_b[1]);
    pk_go(r, OP_NEXT_CHAR);
    settle(r);
    ref_mono(ref, &s, &all, 3, 2, 5, 4, glyph_a, 5, 0, 0x00191919, 0, 1);
    ref_mono(ref, &s, &all, 12, 5, 9, 6, glyph_b, 9, 0, 0x00191919, 0, 1);
    rr_compare(r, "two glyphs after the set-up", &s, ref, 0);
}

static void
pkt_9ah(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-9ah",
                   "Cat 6.2 trace; DDX; Linux radeon_state.c: PAINT_MULTI x << 16 | y, w << 16 | h pairs")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 64, 32, 1, 142);
    u32    *ref = ref_of(&s, 142);
    box     all = whole(&s);
    rr_pkt0_one(r, DEFAULT_PITCH_OFFSET, po(r, &s));
    rr_pkt0_one(r, DEFAULT_SC_BOTTOM_RIGHT, yx(20, 40));
    pk_add(0x72f032d0);
    pk_add(0x06060606);
    pk_add(0);
    pk_add((700u << 16) | 500);
    pk_go(r, OP_PAINT_MULTI);
    settle(r);
    ref_rect(ref, &s, &all, 0, 0, 40, 20, 0x06);
    rr_compare(r, "Catalyst's desktop fill to the default scissor", &s, ref, 0);
    rr_pkt0_one(r, DEFAULT_SC_BOTTOM_RIGHT, yx(32, 64));
    pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_SOLID, 1, SRCDT_COLOR, ROP_P, SRC_BRUSH));
    pk_add(po(r, &s));
    pk_add(0x42);
    pk_add((45u << 16) | 2);
    pk_add((10u << 16) | 5);
    pk_add((30u << 16) | 25);
    pk_add((20u << 16) | 4);
    pk_go(r, OP_PAINT_MULTI);
    settle(r);
    ref_rect(ref, &s, &all, 45, 2, 10, 5, 0x42);
    ref_rect(ref, &s, &all, 30, 25, 20, 4, 0x42);
    rr_compare(r, "two rectangles", &s, ref, 0);
    rr_pkt0_one(r, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fff);
}

static void
pkt_9bh(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-9bh",
                   "Linux r100.c r100_copy_blit: BITBLT_MULTI with all four GMC bits, scissors 1FFF1FFFh, in an IB")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 32, 16, 4, 143);
    rr_surf src = canvas(r, 32, 16, 4, 1431);
    u32    *ref = ref_of(&s, 143);
    box     all = whole(&s);
    pk_add(gmc(GMC_ALL4 | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM));
    pk_add(po(r, &src));
    pk_add(po(r, &s));
    pk_add(0x1fff1fff);
    pk_add(0);
    pk_add(0x1fff1fff);
    pk_add((0u << 16) | 0);
    pk_add((0u << 16) | 0);
    pk_add((32u << 16) | 4);
    pk_add((5u << 16) | 6);
    pk_add((20u << 16) | 9);
    pk_add((10u << 16) | 5);
    pk_ib(r, OP_BITBLT_MULTI);
    settle(r);
    ref_copy(ref, &s, &all, 0, 0, 0, 0, 32, 4, 1431);
    ref_copy(ref, &s, &all, 20, 9, 5, 6, 10, 5, 1431);
    rr_compare(r, "two copies", &s, ref, 0);
}

/* TRANS_BITBLT as Catalyst 6.11 sends it (GMC 02CC36FBh, 11 body dwords), in an IB, CLR_CMP_MSK 00FFFFFFh. */
static void
trans_blit(rr *r, int no_gmc, u32 fn, u32 seed)
{
    rr_surf s   = canvas(r, 32, 12, 4, seed);
    rr_surf src = rr_surface(r, 32, 12, 4, 64);
    u32    *ref = ref_of(&s, seed);
    box     c   = { 0, 0, 30, 12 };
    u32     key = 0x005a7edc;
    for (u32 y = 0; y < 12; y++)
        for (u32 x = 0; x < 32; x++) {
            u32 v = ((x + y) % 3) ? hash(x, y, seed + 1) : (key | (hash(x, y, seed + 2) & 0xff000000u));
            rr_put(r, &src, x, y, v);
            if (x >= 2 && x < 22 && y >= 1 && y < 9) {
                int eq = ((v ^ key) & 0x00ffffff) == 0;
                if (fn == 4 ? !eq : eq)
                    ref_set(ref, &s, &c, (int) x + 3, (int) y + 2, v);
            }
        }
    rr_pkt0_one(r, CLR_CMP_MSK, 0x00ffffff);
    if (no_gmc) {
        u32 regs[3] = { gmc(GMC_SRC_PO | GMC_DST_PO | GMC_DST_CLIP, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM),
                        po(r, &src), po(r, &s) };
        rr_pkt0_one(r, DP_GUI_MASTER_CNTL, regs[0]);
        rr_pkt0_one(r, SRC_PITCH_OFFSET, regs[1]);
        rr_pkt0_one(r, DST_PITCH_OFFSET, regs[2]);
        rr_pkt0_one(r, SC_TOP_LEFT, 0);
        rr_pkt0_one(r, SC_BOTTOM_RIGHT, yx(c.b, c.r));
    } else {
        pk_add(gmc(GMC_SRC_PO | GMC_DST_PO | GMC_DST_CLIP, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM));
        pk_add(po(r, &src));
        pk_add(po(r, &s));
        pk_add(0);
        pk_add(yx(c.b, c.r));
    }
    pk_add(0x01000000 | fn);
    pk_add(key);
    pk_add(0);
    pk_add((2u << 16) | 1);
    pk_add((5u << 16) | 3);
    pk_add((20u << 16) | 8);
    if (no_gmc)
        pk_go(r, OP_TRANS_BITBLT & 0x7f);
    else
        pk_ib(r, OP_TRANS_BITBLT);
    settle(r);
    rr_compare(r, fn == 4 ? "function 4 skips the key" : "function 5 draws only the key", &s, ref, 0);
}

static void
pkt_9ch(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-9ch",
                   "Cat 6.11 trace; R128 drivers: TRANS_BITBLT CLR_CMP_CNTL, keys, src, dst, size; x in [29:16]")
        || !cp(r))
        return;
    trans_blit(r, 0, 4, 1440);
    trans_blit(r, 0, 5, 1443);
}

static void
pkt_1dh(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-1dh",
                   "R128 SDK Table F-38: PLY_NEXTSCAN h << 16 | top, then end << 16 | start dashes, latched state")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 24, 10, 2, 146);
    u32    *ref = ref_of(&s, 146);
    box     all = whole(&s);
    mm_fill(r, &s, 0x1d1d);
    pk_add(yx(2, 3));
    pk_add((7u << 16) | 2);
    pk_add((21u << 16) | 11);
    pk_go(r, OP_PLY_NEXTSCAN);
    settle(r);
    ref_rect(ref, &s, &all, 2, 3, 5, 2, 0x1d1d);
    ref_rect(ref, &s, &all, 11, 3, 10, 2, 0x1d1d);
    rr_compare(r, "two dashes two rows high", &s, ref, 0);
}

static void
pkt_1eh(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-1eh",
                   "DDX; XP in-box trace (T19.4): SET_SCISSORS writes SC_TOP_LEFT and SC_BOTTOM_RIGHT, nothing else")
        || !cp(r))
        return;
    rr_surf s   = canvas(r, 32, 16, 4, 147);
    u32    *ref = ref_of(&s, 147);
    box     all = whole(&s), c = { 4, 2, 12, 6 };
    rr_pkt0_one(r, DEFAULT_SC_BOTTOM_RIGHT, yx(16, 32));
    pk_add(yx(c.t, c.l));
    pk_add(yx(c.b, c.r));
    pk_go(r, OP_SET_SCISSORS);
    settle(r);
    rr_check(r, "SC_LEFT", 4, rd(r, SC_LEFT));
    rr_check(r, "SC_TOP", 2, rd(r, SC_TOP));
    rr_check(r, "SC_RIGHT", 12, rd(r, SC_RIGHT));
    rr_check(r, "SC_BOTTOM", 6, rd(r, SC_BOTTOM));
    rr_check(r, "DEFAULT_SC_BOTTOM_RIGHT kept", yx(16, 32), rd(r, DEFAULT_SC_BOTTOM_RIGHT));
    pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH));
    pk_add(po(r, &s));
    pk_add(0x001e1e1e);
    pk_add(0);
    pk_add((100u << 16) | 100);
    pk_go(r, OP_PAINT_MULTI);
    settle(r);
    ref_rect(ref, &s, &all, 0, 0, 32, 16, 0x001e1e1e);
    rr_compare(r, "GMC 3 clear takes the default scissor", &s, ref, 0);
    mm_op(r, gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_CMP_DIS, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH), &s);
    fifo(r, 1);
    wr(r, DP_BRUSH_FRGD_CLR, 0x00e1e1e1);
    start_rect(r, 0, 0, 32, 16);
    settle(r);
    ref_rect(ref, &s, &c, 0, 0, 32, 16, 0x00e1e1e1);
    rr_compare(r, "GMC 3 set takes SET_SCISSORS's rectangle", &s, ref, 0);
}

static void
pkt_2ch(rr *r)
{
    if (!open_case(r, "rreg-2d-pkt-2ch",
                   "R5xx guide 6.2.2.12; XP in-box trace (T19.2): LOAD_PALETTE SCALE_DATATYPE 1 (16) or 2 (256), from index 0")
        || !cp(r))
        return;
    rr_surf idx = index_surface(r);
    rr_surf d   = canvas(r, 16, 16, 2, 148);
    u32    *ref = rr_ref_buffer(256);
    u32     bad = 0;
    static u32 f[16];
    wr(r, SRC_CLUT_ADDRESS, 0x80);
    for (u32 i = 0; i < 256; i++)
        clut_e[i] = hash(i, 148, 1480) & 0xffff;
    pk_add(2);
    for (u32 i = 0; i < 256; i++)
        pk_add(clut_e[i]);
    pk_go(r, OP_LOAD_PALETTE);
    clut_blit_pk(r, &idx, &d);
    for (u32 i = 0; i < 256; i++)
        ref[i] = clut_e[i];
    rr_compare(r, "256 entries from index 0", &d, ref, 0);
    for (u32 i = 0; i < 16; i++)
        f[i] = hash(i, 149, 1481) & 0xffff;
    pk_add(1);
    for (u32 i = 0; i < 16; i++)
        pk_add(f[i]);
    pk_go(r, OP_LOAD_PALETTE);
    clut_blit_pk(r, &idx, &d);
    for (u32 i = 0; i < 16; i++)
        ref[i] = f[i];
    rr_compare(r, "16 entries replace 0 to 15", &d, ref, 0);
    wr(r, SRC_CLUT_ADDRESS, 0);
    for (u32 i = 0; i < 256; i++)
        bad += (rd(r, SRC_CLUT_DATA_RD) & 0xffff) != ref[i];
    rr_check(r, "entries that read back wrong by SRC_CLUT_DATA_RD", 0, bad);
}

/* ---- the forms without a GMC (D149 to D157): state latched by type-0 writes, then the form ---- */

static void
latch(rr *r, u32 g, const rr_surf *src, const rr_surf *dst, u32 brush)
{
    rr_pkt0_one(r, DP_GUI_MASTER_CNTL, g);
    if (g & GMC_SRC_PO)
        rr_pkt0_one(r, SRC_PITCH_OFFSET, po(r, src));
    if (g & GMC_DST_PO)
        rr_pkt0_one(r, DST_PITCH_OFFSET, po(r, dst));
    rr_pkt0_one(r, DP_BRUSH_FRGD_CLR, brush);
}

static void
no_gmc(rr *r, u32 op)
{
    rr_surf s   = canvas(r, 32, 16, 4, 1490 + op);
    rr_surf src = canvas(r, 32, 16, 4, 1590 + op);
    u32    *ref = ref_of(&s, 1490 + op);
    box     all = whole(&s);
    u32     fill = gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, ROP_P, SRC_BRUSH);
    u32     copy = gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_MEM);
    u32     c    = 0x00100000 | op;

    switch (op) {
        case 0x11:
            latch(r, fill, &src, &s, c);
            pk_add(yx(1, 2));
            pk_add(yx(5, 9));
            pk_add(yx(8, 12));
            pk_add(yx(14, 30));
            ref_rect(ref, &s, &all, 2, 1, 7, 4, c);
            ref_rect(ref, &s, &all, 12, 8, 18, 6, c);
            break;
        case 0x12:
        case 0x1b:
            latch(r, copy, &src, &s, c);
            pk_add((3u << 16) | 2);
            pk_add((10u << 16) | 4);
            pk_add((12u << 16) | 7);
            ref_copy(ref, &s, &all, 10, 4, 3, 2, 12, 7, 1590 + op);
            if (op == 0x1b) {
                pk_add((0u << 16) | 12);
                pk_add((24u << 16) | 1);
                pk_add((6u << 16) | 3);
                ref_copy(ref, &s, &all, 24, 1, 0, 12, 6, 3, 1590 + op);
            }
            break;
        case 0x13:
            {
                static const glyph g[2] = { { 2, 6, 5, 4, glyph_a }, { 7, 5, 9, 5, glyph_b } };
                latch(r, gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_LEAVE, ROP_S, SRC_HOST), &src,
                      &s, c);
                rr_pkt0_one(r, SC_TOP_LEFT, 0);
                rr_pkt0_one(r, SC_BOTTOM_RIGHT, yx(16, 32));
                pk_add(c);
                pk_add(yx(9, 4));
                text_body(g, 2);
                text_ref(ref, &s, &all, 4, 9, g, 2, c);
                break;
            }
        case 0x14:
            fill_words(hd, 15, 1514);
            latch(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, ROP_S, SRC_HOST_B), &src, &s, c);
            pk_add(0);
            pk_add(0);
            pk_add(yx(2, 3));
            pk_add(yx(3, 5));
            pk_add(15);
            for (u32 i = 0; i < 15; i++)
                pk_add(hd[i]);
            ref_color(ref, &s, &all, 3, 2, 5, 3, hd);
            break;
        case 0x15:
            latch(r, fill, &src, &s, c);
            for (int i = 0; i < 4; i++)
                pk_add(yx(poly_y[i], poly_x[i]));
            poly_ref(ref, &s, c, 0, 0, 0);
            break;
        case 0x18:
            latch(r, fill, &src, &s, c);
            pk_add(1);
            pk_add(2);
            pk_add(yx(4, 3));
            pk_add((9u << 16) | 2);
            pk_add((20u << 16) | 14);
            ref_rect(ref, &s, &all, 2, 3, 7, 4, c);
            ref_rect(ref, &s, &all, 14, 3, 6, 4, c);
            break;
        case 0x1a:
            latch(r, fill, &src, &s, c);
            pk_add((2u << 16) | 1);
            pk_add((7u << 16) | 4);
            pk_add((12u << 16) | 8);
            pk_add((15u << 16) | 5);
            ref_rect(ref, &s, &all, 2, 1, 7, 4, c);
            ref_rect(ref, &s, &all, 12, 8, 15, 5, c);
            break;
        default:
            return;
    }
    pk_go(r, op);
    settle(r);
    rr_compare(r, "drawn with the latched state", &s, ref, 0);
}

static void
pkt_no_gmc(rr *r)
{
    static const struct {
        const char *id;
        u32         op;
        const char *source;
    } forms[] = {
        { "rreg-2d-pkt-11h", 0x11, "R128 headers; R5xx guide: 11h PAINT, no GMC, latched state" },
        { "rreg-2d-pkt-12h", 0x12, "R128 headers; R5xx guide: 12h BITBLT, no GMC, latched state" },
        { "rreg-2d-pkt-13h", 0x13, "R128 headers; R5xx guide: 13h SMALLTEXT, no GMC, latched state" },
        { "rreg-2d-pkt-14h", 0x14, "R128 headers; R5xx guide: 14h HOSTDATA_BLT, no GMC, latched state" },
        { "rreg-2d-pkt-15h", 0x15, "R128 headers; R5xx guide: 15h POLYLINE, no GMC, latched state" },
        { "rreg-2d-pkt-18h", 0x18, "R128 headers; R5xx guide: 18h POLYSCANLINES, no GMC, latched state" },
        { "rreg-2d-pkt-1ah", 0x1a, "R128 headers; R5xx guide: 1Ah PAINT_MULTI, no GMC, latched state" },
        { "rreg-2d-pkt-1bh", 0x1b, "R128 headers; R5xx guide: 1Bh BITBLT_MULTI, no GMC, latched state" },
        { "rreg-2d-pkt-1ch", 0x1c, "R128 headers; R5xx guide: 1Ch TRANS_BITBLT, no GMC, latched state" },
    };
    for (u32 i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        if (!open_case(r, forms[i].id, forms[i].source) || !cp(r))
            continue;
        if (forms[i].op == 0x1c)
            trans_blit(r, 1, 4, 1570);
        else
            no_gmc(r, forms[i].op);
    }
}

/* ---- engine time (D158) ---- */

/* Milliseconds from the kick of the packet built in pk to the engines' idle. */
static u32
timed(rr *r, u32 op)
{
    u32 t0 = plat_ms();
    pk_go(r, op);
    rr_cp_wait(r, 10000);
    return plat_ms() - t0;
}

static int
ratio_ok(rr *r, const char *what, u32 t, u32 base, u32 want10)
{
    u32 got10 = base ? (10 * t + base / 2) / base : 0;
    rr_note(r, "%s: %u ms against %u ms, ratio x10 %u, want %u", what, t, base, got10, want10);
    return rr_check(r, what, 1, got10 * 100 >= want10 * 85 && got10 * 100 <= want10 * 115);
}

static void
engine_time(rr *r)
{
    if (!open_case(r, "rreg-2d-engine-time",
                   "ati-radeon-cp.md Timing: 2D bytes = pixels x bytes x (1 + source read + destination read) at the MC rate")
        || !cp(r))
        return;
    rr_surf a = rr_surface(r, 1024, 256, 4, 64), b = rr_surface(r, 1024, 256, 4, 64);
    u32     n = 128, t[4];
    static const u32 rops[4] = { ROP_P, ROP_DPX, ROP_S, ROP_DSX };
    for (u32 k = 0; k < 4; k++) {
        if (k < 2) {
            pk_add(gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_SOLID, 4, SRCDT_COLOR, rops[k], SRC_BRUSH));
            pk_add(po(r, &a));
            pk_add(0x00202020);
            for (u32 i = 0; i < n; i++) {
                pk_add(0);
                pk_add((1024u << 16) | 256);
            }
            t[k] = timed(r, OP_PAINT_MULTI);
        } else {
            pk_add(gmc(GMC_SRC_PO | GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_COLOR, rops[k], SRC_MEM));
            pk_add(po(r, &b));
            pk_add(po(r, &a));
            for (u32 i = 0; i < n; i++) {
                pk_add(0);
                pk_add(0);
                pk_add((1024u << 16) | 256);
            }
            t[k] = timed(r, OP_BITBLT_MULTI);
        }
    }
    rr_note(r, "%u full passes of a 1024x256 32 bpp surface (1 MB) a packet", n);
    rr_check(r, "the fill takes time", 1, t[0] > 0);
    rr_info(r, "fill MB a second", t[0] ? n * 1000 / t[0] : 0);
    ratio_ok(r, "XOR fill reads the destination", t[1], t[0], 20);
    ratio_ok(r, "copy reads the source", t[2], t[0], 20);
    ratio_ok(r, "XOR copy reads both", t[3], t[0], 30);
}

/* ---- the open and the risky, last ---- */

static void
width_bw(rr *r)
{
    if (!open_case(r, "rreg-2d-width-bw", "R128 RRG p. 3-236: DST_WIDTH_BW, a block-write fill; not in the M6 RRG"))
        return;
    rr_surf s   = canvas(r, 24, 12, 4, 117);
    u32    *ref = ref_of(&s, 117);
    box     all = whole(&s);
    rr_note(r, "the M6 RRG has no DST_WIDTH_BW: pixels matching the Rage 128's 9x5 fill are logged, of 288");
    mm_fill(r, &s, 0x00b1b2b3);
    fifo(r, 3);
    wr(r, DST_Y_X, yx(3, 2));
    wr(r, DST_HEIGHT, 5);
    wr(r, DST_WIDTH_BW, 9);
    settle(r);
    ref_rect(ref, &s, &all, 2, 3, 9, 5, 0x00b1b2b3);
    rr_info(r, "pixels as the Rage 128 fill", 288 - differ(r, &s, ref));
}

static void
hostdata_dir(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-dir",
                   "ati-tests host_data.c: right-to-left host data undefined, bottom-to-top colour strange"))
        return;
    static const char *what[3] = { "right to left mono pixels changed", "bottom to top mono pixels changed",
                                   "bottom to top colour pixels changed" };
    rr_note(r, "the docs give no rule: the pixels changed and the drawn pixels' sum are logged");
    for (u32 k = 0; k < 3; k++) {
        rr_surf s   = canvas(r, 48, 12, 4, 910 + k);
        u32    *ref = ref_of(&s, 910 + k);
        u32     sum = 0, colour = k == 2, n = colour ? 16 : 4;
        fill_words(hd, n, 915 + k);
        mm_op(r,
              gmc(GMC_DST_PO | GMC_DST_CLIP | GMC_PLAIN, BRUSH_NONE, 4, colour ? SRCDT_COLOR : SRCDT_MONO, ROP_S,
                  SRC_HOST),
              &s);
        fifo(r, 3);
        wr(r, DP_SRC_FRGD_CLR, 0x00ff0000);
        wr(r, DP_SRC_BKGD_CLR, 0x000000ff);
        wr(r, DP_CNTL, k ? 1 : 2);
        mm_scissor(r, 0, 0, 48, 12);
        if (colour)
            start_rect(r, 20, 4 + 3, 4, 4);
        else
            start_rect(r, k ? 4 : 4 + 31, k ? 4 + 3 : 4, 32, 4);
        host_write(r, hd, n, HD_ATI);
        settle(r);
        for (u32 y = 0; y < s.h; y++)
            for (u32 x = 0; x < s.w; x++)
                if (rr_px(r, &s, x, y) != ref[y * s.w + x])
                    sum += rr_px(r, &s, x, y) * (x + 1) + y;
        rr_info(r, what[k], differ(r, &s, ref));
        rr_info(r, "their weighted sum", sum);
    }
}

static void
hostdata_clut_rows(rr *r)
{
    if (!open_case(r, "rreg-2d-hostdata-clut-rows",
                   "M6 RRG p. 2-118 names sources 2 to 4 only: mono rows of DP_SRC_SOURCE 5, 6 and 7"))
        return;
    static const char *what[3] = { "source 5 reading", "source 6 reading", "source 7 reading" };
    rr_note(r, "no source describes sources 5 to 7: 1 bit-packed, 2 byte rows, 3 dword rows, 0 none, logged");
    for (u32 k = 0; k < 3; k++) {
        rr_surf s   = canvas(r, 16, 8, 4, 940 + k);
        u32    *ref = ref_of(&s, 940 + k);
        box     all = whole(&s);
        u32     v   = 0;
        fill_words(hd, 4, 945 + k);
        mm_op(r, gmc(GMC_DST_PO | GMC_PLAIN, BRUSH_NONE, 4, SRCDT_MONO, ROP_S, 5 + k), &s);
        fifo(r, 2);
        wr(r, DP_SRC_FRGD_CLR, 0x00ff0000);
        wr(r, DP_SRC_BKGD_CLR, 0x000000ff);
        start_rect(r, 2, 2, 5, 4);
        host_write(r, hd, 4, HD_ATI);
        settle(r);
        static const u32 rowbits[3] = { 5, 8, 32 };
        for (u32 j = 0; j < 3 && !v; j++) {
            ref_mono(ref, &s, &all, 2, 2, 5, 4, hd, rowbits[j], 0, 0x00ff0000, 0xff, 0);
            if (!differ(r, &s, ref))
                v = j + 1;
        }
        rr_info(r, what[k], v);
    }
}

void
rr_cases_2dpkt(rr *r)
{
    u32 def_po = rd(r, DEFAULT_PITCH_OFFSET), def_sc = rd(r, DEFAULT_SC_BOTTOM_RIGHT);

    dstcache_mode(r);
    brush_data(r);
    hostdata_regs(r);
    hostdata_last(r);
    hostdata_buffer(r);
    hostdata_idle(r);
    hostdata_mono_packed(r);
    hostdata_mono_byte(r);
    hostdata_color(r);
    hostdata_clip(r);
    no_advance(r);
    hostdata_swap(r);
    cmp_always_never(r);
    cmp_src_4(r);
    cmp_src_5(r);
    cmp_src_7(r);
    cmp_dst(r);
    cmp_select(r);
    cmp_mask(r);
    cmp_reserved(r);
    clut_addr(r);
    clut_data(r);
    clut_read(r);
    clut_format(r);
    dst_width(r);
    coord_regs(r);
    y_x(r);
    x_y(r);
    trig_height_width(r);
    trig_width_height(r);
    trig_width_x(r);
    trig_width_x_incy(r);
    trig_height_y(r);
    trig_hw8(r);
    op_kind(r);
    line_start_end(r);
    bres_line(r);
    endian(r);
    dstcache_flush(r);
    pkt_settings(r);
    pkt_91h(r);
    pkt_92h(r);
    pkt_93h_one(r);
    pkt_93h_two(r);
    pkt_93h_glyph(r);
    pkt_94h_color(r);
    pkt_94h_mono(r);
    pkt_94h_glyphs(r);
    pkt_95h(r);
    pkt_98h(r);
    pkt_98h_latch(r);
    pkt_99h(r);
    pkt_19h(r);
    pkt_9ah(r);
    pkt_9bh(r);
    pkt_9ch(r);
    pkt_1dh(r);
    pkt_1eh(r);
    pkt_2ch(r);
    pkt_no_gmc(r);
    engine_time(r);
    width_bw(r);
    hostdata_dir(r);
    xop(r);
    undoc_regs(r);
    hostdata_clut_rows(r);

    /* the board as the block found it, with the engine set-up's state */
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    reset2d(r);
    fifo(r, 4);
    wr(r, DP_SRC_ENDIAN, 0);
    wr(r, DP_DST_ENDIAN, 0);
    wr(r, DEFAULT_PITCH_OFFSET, def_po);
    wr(r, DEFAULT_SC_BOTTOM_RIGHT, def_sc);
}
