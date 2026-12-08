/* SPDX-License-Identifier: GPL-2.0-or-later */
/* rreg-2d-*: the R100 2D engine's surfaces, offsets and pitches, coordinates, scissors, datatypes, ROP3, sources and
   brushes (matrix rows D1 to D80). Each case draws into surfaces in the heap, by MMIO as the DDX and XAA do, or by
   type-0 and type-3 packets on the ring where the row is about a packet's settings. It waits with rr_flush_idle and
   compares video memory with a CPU reference built from the documented rule: the ROP3 bit formula, the brush
   layouts, the scissor's inclusive and exclusive edges, the datatypes' pixel sizes, the tile layouts.

   Rules and register layouts are those of doc/hardware/ati-radeon-2d.md. That chapter quotes ATI's Mobility M6
   Register Reference Guide (RRG-216M6-00-01OEM, pp. 2-89 to 2-123), the RAGE 128 PRO Register Reference Guide and
   Software Development Guide, xf86-video-ati 6.13.1 (radeon_accel.c RADEONEngineInit and RADEONEngineRestore,
   radeon_accelfuncs.c, radeon_reg.h), Linux r100.c and Chad Jablonski's ati-tests. The tile layouts are the 3D
   chapter's (xf86-video-ati legacy_crtc.c, Mesa commit 4837ea30). Host data, colour compare, the CLUT, lines and the
   2D packets themselves are rreg_2dpkt.c's rows; this block sends HOSTDATA_BLT and LOAD_PALETTE only to feed the
   sources it is about. */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers only this block uses (M6 RRG; DDX and Linux radeon_reg.h) ---- */

#define MC_STATUS   0x0150 /* [2] MC_IDLE (Linux r100_mc_wait_for_idle) */
#define AIC_CNTL    0x01d0 /* [0] PCIGART_TRANSLATE_EN, [1] DIS_OUT_OF_PCI_GART_ACCESS */
#define AIC_PT_BASE 0x01d8
#define AIC_LO_ADDR 0x01dc
#define AIC_HI_ADDR 0x01e0

#define DST_OFFSET               0x1404
#define DST_PITCH                0x1408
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
#define BRUSH_Y_X                0x1474
#define DP_BRUSH_BKGD_CLR        0x1478
#define DP_BRUSH_FRGD_CLR        0x147c
#define SRC_OFFSET               0x15ac
#define SRC_PITCH                0x15b0
#define CLR_CMP_CNTL             0x15c0
#define CLR_CMP_CLR_SRC          0x15c4
#define CLR_CMP_CLR_DST          0x15c8
#define CLR_CMP_MSK              0x15cc
#define DP_SRC_FRGD_CLR          0x15d8
#define DP_SRC_BKGD_CLR          0x15dc
#define SC_LEFT                  0x1640
#define SC_RIGHT                 0x1644
#define SC_TOP                   0x1648
#define SC_BOTTOM                0x164c
#define SRC_SC_RIGHT             0x1654
#define SRC_SC_BOTTOM            0x165c
#define AUX_SC_CNTL              0x1660 /* DDX 6.9.0; AUX1 at 1664h, AUX2 at 1674h, AUX3 at 1684h: LEFT, RIGHT, TOP, BOTTOM */
#define AUX1_SC_LEFT             0x1664
#define DP_CNTL                  0x16c0
#define DP_DATATYPE              0x16c4
#define DP_MIX                   0x16c8
#define DP_WRITE_MSK             0x16cc
#define DP_CNTL_XDIR_YDIR_YMAJOR 0x16d0
#define DEFAULT2_SC_BOTTOM_RIGHT 0x16dc
#define DEFAULT_PITCH_OFFSET     0x16e0
#define R128_DEFAULT_PITCH       0x16e4 /* the Rage 128's DEFAULT_PITCH; the M6 RRG has no 16E4h */
#define DEFAULT_SC_BOTTOM_RIGHT  0x16e8
#define SC_TOP_LEFT              0x16ec
#define SC_BOTTOM_RIGHT          0x16f0
#define SRC_SC_BOTTOM_RIGHT      0x16f4
#define DEFAULT2_PITCH_OFFSET    0x16f8
#define DST_TILE                 0x1700
#define SRC_TILE                 0x1704
#define HOST_DATA0               0x17c0
#define HOST_DATA_LAST           0x17e0
#define RB2D_DSTCACHE_MODE       0x3428

#define CMDFIFO_AVAIL      0x7f       /* RBBM_STATUS [6:0] */
#define HOST_BIG_ENDIAN_EN 0x20000000 /* DP_DATATYPE [29], DDX radeon_reg.h */
#define BYTE_PIX_ORDER     0x40000000 /* DP_DATATYPE [30] */

/* DP_GUI_MASTER_CNTL (M6 RRG pp. 2-93 to 2-95; DDX radeon_reg.h) */
#define GMC_SRC_PO      0x00000001u
#define GMC_DST_PO      0x00000002u
#define GMC_SRC_CLIP    0x00000004u
#define GMC_DST_CLIP    0x00000008u
#define GMC_BRUSH(b)    ((u32) (b) << 4)
#define GMC_DST_DT(d)   ((u32) (d) << 8)
#define GMC_SRC_DT(s)   ((u32) (s) << 12) /* 0 mono fg/bg, 1 mono fg/leave, 3 colour */
#define GMC_BYTE_LSB    0x00004000u
#define GMC_DEFAULT_SEL 0x00008000u
#define GMC_ROP(op)     ((u32) (op) << 16)
#define GMC_SRC_MEM     0x02000000u
#define GMC_SRC_HOST    0x03000000u
#define GMC_SRC_DT2     0x08000000u
#define GMC_CMP_DIS     0x10000000u
#define GMC_AUX_DIS     0x20000000u
#define GMC_WRM_DIS     0x40000000u
#define GMC_LD_BRUSH_YX 0x80000000u

/* brush types (GMC [7:4]) */
#define BR_8X8       0
#define BR_8X8_LA    1
#define BR_8X1       2
#define BR_8X1_LA    3
#define BR_1X8       4
#define BR_1X8_LA    5
#define BR_32X1      6
#define BR_32X1_LA   7
#define BR_32X32     8
#define BR_32X32_LA  9
#define BR_8X8_COLOR 10
#define BR_8X1_COLOR 11
#define BR_1X8_COLOR 12
#define BR_SOLID     13
#define BR_SOLID_LN  14
#define BR_NONE      15

/* type-3 opcodes (DDX radeon_reg.h) */
#define OP_LOAD_PALETTE 0x2c
#define OP_HOSTDATA_BLT 0x94
#define OP_PAINT_MULTI  0x9a
#define OP_BITBLT_MULTI 0x9b

#define GART_MC 0x10000000u /* where the cases put the PCI GART, above video memory */

/* A solid fill and a copy as the DDX's EXA builds them (DDX radeon_exa_funcs.c; doc "Solid fill" and
   "Screen-to-screen copy"): the destination from its pitch-offset, colour source, clipping by the defaults. */
#define GMC_PAINT(dt, rop, brush) \
    (GMC_DST_PO | GMC_BRUSH(brush) | GMC_DST_DT(dt) | GMC_SRC_DT(3) | GMC_ROP(rop) | GMC_CMP_DIS)
#define GMC_FILL(dt, rop) GMC_PAINT(dt, rop, BR_SOLID)
#define GMC_COPY(dt, rop)                                                                                       \
    (GMC_SRC_PO | GMC_DST_PO | GMC_BRUSH(BR_NONE) | GMC_DST_DT(dt) | GMC_SRC_DT(3) | GMC_ROP(rop) | GMC_SRC_MEM \
     | GMC_CMP_DIS)

/* ---- MMIO, the ring, the engine ---- */

static u32 fifo_free; /* CMDFIFO entries known free */

/* A register write once the command FIFO has room, as the DDX's RADEONWaitForFifo. */
static void
mw(rr *r, u32 reg, u32 v)
{
    if (!fifo_free) {
        u32 start = plat_ms();
        while (!(fifo_free = rd(r, RBBM_STATUS) & CMDFIFO_AVAIL) && plat_ms() - start <= 2000)
            ;
        if (!fifo_free) {
            rr_stuck(r, "command FIFO full");
            fifo_free = 64;
        }
    }
    fifo_free--;
    wr(r, reg, v);
}

static int
ring(rr *r)
{
    if (rr_cp_start(r, 4096))
        return 1;
    rr_skip(r, "CP did not start");
    return 0;
}

/* The ring read, the 2D cache flushed and the engines idle: then video memory holds the result. */
static void
settle(rr *r)
{
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    rr_flush_idle(r);
    fifo_free = 0;
}

static void
t0(rr *r, u32 reg, u32 v)
{
    rr_pkt0_one(r, reg, v);
}

/* x [13:0], y [29:16]: the _Y_X order (M6 RRG p. 2-92) */
static u32
yx(s32 x, s32 y)
{
    return (((u32) y & 0x3fff) << 16) | ((u32) x & 0x3fff);
}

/* PAINT_MULTI (9Ah): the GMC, the setup dwords it asks for and the brush data, then x << 16 | y, w << 16 | h. */
static void
paint(rr *r, u32 gmc, const u32 *set, u32 n, s32 x, s32 y, u32 w, u32 h)
{
    u32 b[160], k = 0;
    b[k++] = gmc;
    for (u32 i = 0; i < n; i++)
        b[k++] = set[i];
    b[k++] = ((u32) x << 16) | ((u32) y & 0xffff);
    b[k++] = (w << 16) | h;
    rr_pkt3(r, OP_PAINT_MULTI, k, b);
}

/* BITBLT_MULTI (9Bh): then source x << 16 | y, destination x << 16 | y, w << 16 | h. */
static void
blit(rr *r, u32 gmc, const u32 *set, u32 n, u32 sx, u32 sy, u32 dx, u32 dy, u32 w, u32 h)
{
    u32 b[160], k = 0;
    b[k++] = gmc;
    for (u32 i = 0; i < n; i++)
        b[k++] = set[i];
    b[k++] = (sx << 16) | sy;
    b[k++] = (dx << 16) | dy;
    b[k++] = (w << 16) | h;
    rr_pkt3(r, OP_BITBLT_MULTI, k, b);
}

/* A surface's packed pitch-offset: [21:0] MC offset >> 10, [29:22] pitch / 64, [31:30] tiling (M6 RRG p. 2-91). */
static u32
po(rr *r, const rr_surf *s, u32 tile)
{
    return (tile << 30) | ((s->pitch >> 6) << 22) | ((rr_mc(r, s->off) >> 10) & 0x3fffff);
}

static u32
dt_of(u32 bytes)
{
    return bytes == 1 ? 2 : bytes == 2 ? 4 : bytes == 3 ? 5 : 6;
}

/* What the block found and puts back at its end: the surfaces and the default scissor. */
static struct {
    int saved;
    u32 dst_off, dst_pitch, dst_tile, src_off, src_pitch, src_tile, def_po, def_sc;
} keep;

static int
begin(rr *r, const char *id, const char *source)
{
    if (!rr_case(r, id, source))
        return 0;
    fifo_free = 0;
    if (!keep.saved) {
        keep.saved     = 1;
        keep.dst_off   = rd(r, DST_OFFSET);
        keep.dst_pitch = rd(r, DST_PITCH);
        keep.dst_tile  = rd(r, DST_TILE);
        keep.src_off   = rd(r, SRC_OFFSET);
        keep.src_pitch = rd(r, SRC_PITCH);
        keep.src_tile  = rd(r, SRC_TILE);
        keep.def_po    = rd(r, DEFAULT_PITCH_OFFSET);
        keep.def_sc    = rd(r, DEFAULT_SC_BOTTOM_RIGHT);
    }
    return 1;
}

/* The engine as the DDX leaves it after RADEONEngineInit and RADEONEngineRestore (radeon_accel.c), with radeonfb's
   RB2D_DSTCACHE_MODE 0 and DEFAULT_PITCH_OFFSET, RADEONDisableClipping's scissor, DP_CNTL 3, BRUSH_Y_X 0, no compare
   and no AUX scissor (DDX 6.9.0 radeon_commonfuncs.c): every surface at po, 32 bpp. */
static void
eng_init(rr *r, u32 surface)
{
    fifo_free = 0;
    rr_idle(r, 2000);
    mw(r, RB2D_DSTCACHE_MODE, 0);
    mw(r, DST_PITCH_OFFSET, surface);
    mw(r, SRC_PITCH_OFFSET, surface);
    mw(r, DEFAULT_PITCH_OFFSET, surface);
    mw(r, DP_DATATYPE, rd(r, DP_DATATYPE) & ~HOST_BIG_ENDIAN_EN);
    mw(r, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fff);
    mw(r, SC_TOP_LEFT, 0);
    mw(r, SC_BOTTOM_RIGHT, 0x1fff1fff);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DP_BRUSH_FRGD_CLR, 0xffffffff);
    mw(r, DP_BRUSH_BKGD_CLR, 0);
    mw(r, DP_SRC_FRGD_CLR, 0xffffffff);
    mw(r, DP_SRC_BKGD_CLR, 0);
    mw(r, DP_WRITE_MSK, 0xffffffff);
    mw(r, AUX_SC_CNTL, 0);
    mw(r, CLR_CMP_CNTL, 0);
    mw(r, DP_CNTL, 3);
    mw(r, BRUSH_Y_X, 0);
    rr_idle(r, 2000);
}

/* An MMIO solid fill as the DDX's EXA (RADEONPrepareSolid, RADEONSolid): GMC, colour, DST_Y_X, DST_HEIGHT_WIDTH. */
static void
mmio_fill(rr *r, u32 gmc, u32 colour, s32 x, s32 y, u32 w, u32 h)
{
    mw(r, DP_GUI_MASTER_CNTL, gmc);
    mw(r, DP_BRUSH_FRGD_CLR, colour);
    mw(r, DP_CNTL, 3);
    mw(r, DST_Y_X, yx(x, y));
    mw(r, DST_HEIGHT_WIDTH, (h << 16) | w);
}

/* An MMIO copy, top to bottom and left to right (RADEONCopy with both directions 1). */
static void
mmio_copy(rr *r, u32 gmc, u32 sx, u32 sy, u32 dx, u32 dy, u32 w, u32 h)
{
    mw(r, DP_GUI_MASTER_CNTL, gmc);
    mw(r, DP_CNTL, 3);
    mw(r, SRC_Y_X, yx((s32) sx, (s32) sy));
    mw(r, DST_Y_X, yx((s32) dx, (s32) dy));
    mw(r, DST_HEIGHT_WIDTH, (h << 16) | w);
}

/* ---- references ---- */

static u32
mix(u32 v)
{
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    v ^= v >> 16;
    return v;
}

/* The value a seeded surface holds at (x, y), before the pixel mask. */
static u32
seedv(u32 x, u32 y, u32 seed)
{
    return mix((y << 16) ^ x ^ (seed * 0x9e3779b9u) ^ 0x5bd1e995u);
}

static u32
pxmask(u32 bytes)
{
    return bytes >= 4 ? 0xffffffffu : bytes == 3 ? 0xffffffu : bytes == 2 ? 0xffffu : 0xffu;
}

static void
seed_only(rr *r, const rr_surf *s, u32 seed)
{
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++)
            rr_put(r, s, x, y, seedv(x, y, seed) & pxmask(s->bpp));
}

/* Seeds s and returns the reference buffer holding the same values. */
static u32 *
seed(rr *r, const rr_surf *s, u32 seed)
{
    u32 *ref = rr_ref_buffer(s->w * s->h);
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++) {
            u32 v = seedv(x, y, seed) & pxmask(s->bpp);
            rr_put(r, s, x, y, v);
            ref[y * s->w + x] = v;
        }
    return ref;
}

/* v into the reference's pixels of the rectangle that fall inside the surface and the scissor [l, rt) x [t, b). */
static void
ref_clip(u32 *ref, const rr_surf *s, s32 x, s32 y, u32 w, u32 h, u32 v, s32 l, s32 t, s32 rt, s32 b)
{
    for (s32 j = y; j < y + (s32) h; j++)
        for (s32 i = x; i < x + (s32) w; i++)
            if (i >= 0 && j >= 0 && i < (s32) s->w && j < (s32) s->h && i >= l && i < rt && j >= t && j < b)
                ref[(u32) j * s->w + (u32) i] = v & pxmask(s->bpp);
}

static void
ref_rect(u32 *ref, const rr_surf *s, s32 x, s32 y, u32 w, u32 h, u32 v)
{
    ref_clip(ref, s, x, y, w, h, v, 0, 0, 8192, 8192);
}

/* A pixel of b bytes into a byte-wide reference (the surface's w counts bytes). */
static void
ref_bpx(u32 *ref, const rr_surf *s, u32 b, u32 x, u32 y, u32 v)
{
    for (u32 k = 0; k < b; k++)
        ref[y * s->w + x * b + k] = (v >> (8 * k)) & 0xff;
}

static u32
ref_bget(const u32 *ref, const rr_surf *s, u32 b, u32 x, u32 y)
{
    u32 v = 0;
    for (u32 k = 0; k < b; k++)
        v |= (ref[y * s->w + x * b + k] & 0xff) << (8 * k);
    return v;
}

/* A seeded byte surface's pixel of b bytes. */
static u32
seed_bpx(u32 x, u32 y, u32 b, u32 seed)
{
    u32 v = 0;
    for (u32 k = 0; k < b; k++)
        v |= (seedv(x * b + k, y, seed) & 0xff) << (8 * k);
    return v;
}

/* The ROP3 (M6 RRG p. 2-118, DP_MIX): bit 4p + 2s + d of the code is the result for pattern p, source s and
   destination d, bit by bit. */
static u32
rop3(u32 rop, u32 p, u32 s, u32 d)
{
    u32 res = 0;
    for (u32 i = 0; i < 8; i++)
        if (rop & (1u << i))
            res |= ((i & 4) ? p : ~p) & ((i & 2) ? s : ~s) & ((i & 1) ? d : ~d);
    return res;
}

/* Byte (xb, y) of a tiled surface of pitch bytes: a macro tile is 256 bytes by 8 lines, 2 KB, the tiles along bands
   (xf86-video-ati 6.9.0 legacy_crtc.c); a micro tile 16 bytes by 2 lines (Mesa commit 4837ea30, Linux
   radeon_state.c). */
static u32
macro_at(u32 xb, u32 y, u32 pitch)
{
    return (y >> 3) * pitch * 8 + (xb >> 8) * 2048 + (y & 7) * 256 + (xb & 255);
}

static u32
micro_at(u32 xb, u32 y, u32 pitch)
{
    return (y >> 1) * pitch * 2 + (xb >> 4) * 32 + (y & 1) * 16 + (xb & 15);
}

/* A mono pattern bit: the leftmost pixel in bit 7 of its byte, or bit 0 with BYTE_PIX_ORDER (M6 RRG p. 2-117). */
static u32
mono_bit(u32 byte, u32 x, int lsb)
{
    return lsb ? (byte >> (x & 7)) & 1 : (byte >> (7 - (x & 7))) & 1;
}

/* The mono brushes (doc "Brushes"): 8x8 rows 0-3 in BRUSH_DATA0, 4-7 in BRUSH_DATA1, byte n row n; 8x1 the low byte;
   32x1 four bytes in address order; 32x32 one dword a row. */
typedef u32 (*pat_fn)(const u32 *d, u32 x, u32 y, int lsb);

static u32
pat8x8(const u32 *d, u32 x, u32 y, int lsb)
{
    return mono_bit((d[(y >> 2) & 1] >> (8 * (y & 3))) & 0xff, x, lsb);
}

static u32
pat8x1(const u32 *d, u32 x, u32 y, int lsb)
{
    (void) y;
    return mono_bit(d[0] & 0xff, x, lsb);
}

static u32
pat32x1(const u32 *d, u32 x, u32 y, int lsb)
{
    (void) y;
    return mono_bit((d[0] >> (8 * ((x >> 3) & 3))) & 0xff, x, lsb);
}

static u32
pat32x32(const u32 *d, u32 x, u32 y, int lsb)
{
    return mono_bit((d[y & 31] >> (8 * ((x >> 3) & 3))) & 0xff, x, lsb);
}

/* ---- D21, D39: what the block finds ---- */

static void
scissor_reset(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-reset", "radeontool dump of an RV100 under VESA (Launchpad 272991); M6 RRG p. 2-119"))
        return;
    rr_note(r, "read before this block writes any 2D register");
    rr_check(r, "SC_RIGHT", 0x1fff, rd(r, SC_RIGHT));
    rr_check(r, "SC_BOTTOM", 0x1fff, rd(r, SC_BOTTOM));
    rr_check(r, "SC_BOTTOM_RIGHT", 0x1fff1fff, rd(r, SC_BOTTOM_RIGHT));
    rr_check(r, "DEFAULT_SC_BOTTOM_RIGHT", 0x1fff1fff, rd(r, DEFAULT_SC_BOTTOM_RIGHT));
}

static void
write_mask(rr *r)
{
    if (!begin(r, "rreg-2d-write-mask", "M6 RRG p. 2-118 DP_WRITE_MSK; doc pixel pipeline step 6"))
        return;
    /* the reset value, by a fill before anything writes DP_WRITE_MSK */
    rr_surf s   = rr_surface(r, 16, 4, 4, 64);
    u32    *ref = seed(r, &s, 39);
    rr_info(r, "DP_WRITE_MSK before any write (a write-only register)", rd(r, DP_WRITE_MSK));
    mw(r, DST_PITCH_OFFSET, po(r, &s, 0));
    mmio_fill(r, GMC_FILL(6, 0xf0), 0x89abcdefu, 1, 1, 10, 2);
    rr_flush_idle(r);
    ref_rect(ref, &s, 1, 1, 10, 2, 0x89abcdefu);
    rr_compare(r, "fill under the reset write mask", &s, ref, 0);
    if (!ring(r))
        return;
    /* dst = (dst & ~m) | (res & m), the mask cut to the pixel width, at 32, 16 and 8 bpp */
    static const u32 masks[3] = { 0x00ff00f0u, 0xffff0f0fu, 0xffffff3cu };
    static const u32 bytes[3] = { 4, 2, 1 };
    for (u32 i = 0; i < 3; i++) {
        rr_surf d  = rr_surface(r, 32, 6, bytes[i], 64);
        u32     fg = 0x12345678u, m = masks[i] & pxmask(bytes[i]);
        eng_init(r, po(r, &d, 0));
        ref = seed(r, &d, 390 + i);
        t0(r, DP_WRITE_MSK, masks[i]);
        u32 set[] = { po(r, &d, 0), fg };
        paint(r, GMC_FILL(dt_of(bytes[i]), 0xf0), set, 2, 3, 1, 20, 4);
        t0(r, DP_WRITE_MSK, 0xffffffff);
        settle(r);
        for (u32 y = 1; y < 5; y++)
            for (u32 x = 3; x < 23; x++)
                ref[y * d.w + x] = (ref[y * d.w + x] & ~m) | (fg & m);
        rr_compare(r, i == 0 ? "32 bpp" : i == 1 ? "16 bpp" : "8 bpp", &d, ref, 0);
    }
}

/* ---- D1 to D9: surface registers ---- */

static void
dst_offset(rr *r)
{
    if (!begin(r, "rreg-2d-dst-offset", "M6 RRG p. 2-89 DST_OFFSET [31:4], [3:0] read 0; 7189 trace 32-byte steps"))
        return;
    rr_surf s = rr_surface(r, 64, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, DST_OFFSET, 0x12345677);
    rr_check(r, "DST_OFFSET 12345677h", 0x12345670, rd(r, DST_OFFSET));
    mw(r, DST_OFFSET, 0xffffffff);
    rr_check(r, "DST_OFFSET FFFFFFFFh", 0xfffffff0, rd(r, DST_OFFSET));
    /* a byte address: 30h bytes past the surface is pixel 12 of row 0 */
    u32 *ref = seed(r, &s, 1);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DST_OFFSET, rr_mc(r, s.off) + 0x30);
    mw(r, DST_PITCH, s.pitch);
    mw(r, DST_TILE, 0);
    mw(r, DP_BRUSH_FRGD_CLR, 0x00c0ffee);
    mw(r, DST_Y_X, yx(2, 1));
    mw(r, DST_HEIGHT_WIDTH, (3u << 16) | 5);
    rr_flush_idle(r);
    ref_rect(ref, &s, 14, 1, 5, 3, 0x00c0ffee);
    rr_compare(r, "fill at DST_OFFSET + 30h", &s, ref, 0);
}

static void
dst_pitch(rr *r)
{
    if (!begin(r, "rreg-2d-dst-pitch", "M6 RRG p. 2-89 DST_PITCH [13:4] bytes; ati-tests 11h reads 10h"))
        return;
    rr_surf s = rr_surface(r, 64, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, DST_PITCH, 0x11);
    rr_check(r, "DST_PITCH 11h", 0x10, rd(r, DST_PITCH));
    mw(r, DST_PITCH, 0x3fff);
    rr_check(r, "DST_PITCH 3FFFh", 0x3ff0, rd(r, DST_PITCH));
    mw(r, DST_PITCH, 0xffffffff);
    rr_check_mask(r, "DST_PITCH FFFFFFFFh [13:0]", 0x3fff, 0x3ff0, rd(r, DST_PITCH));
    rr_info(r, "DST_PITCH FFFFFFFFh whole register", rd(r, DST_PITCH));
    /* an 80-byte pitch, not a multiple of 64 */
    rr_surf v = s;
    v.pitch   = 80;
    v.w       = 20;
    u32 *ref  = seed(r, &v, 2);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DST_OFFSET, rr_mc(r, v.off));
    mw(r, DST_PITCH, 80);
    mw(r, DST_TILE, 0);
    mw(r, DP_BRUSH_FRGD_CLR, 0x0055aa77);
    mw(r, DST_Y_X, yx(3, 1));
    mw(r, DST_HEIGHT_WIDTH, (5u << 16) | 7);
    rr_flush_idle(r);
    ref_rect(ref, &v, 3, 1, 7, 5, 0x0055aa77);
    rr_compare(r, "fill at DST_PITCH 50h", &v, ref, 0);
}

static void
dst_tile(rr *r)
{
    if (!begin(r, "rreg-2d-dst-tile", "M6 RRG p. 2-119 DST_TILE [1:0]; macro tile 256 bytes x 8 lines (M6 RRG p. 2-91)"))
        return;
    rr_surf t = rr_surface(r, 128, 16, 4, 512);
    eng_init(r, po(r, &t, 0));
    for (u32 v = 0; v < 4; v++) {
        mw(r, DST_TILE, v);
        rr_check_mask(r, "DST_TILE written 0-3", 3, v, rd(r, DST_TILE));
    }
    mw(r, DST_TILE, 0xffffffff);
    rr_check_mask(r, "DST_TILE FFFFFFFFh [1:0]", 3, 3, rd(r, DST_TILE));
    rr_info(r, "DST_TILE FFFFFFFFh whole register", rd(r, DST_TILE));
    /* a fill through DST_TILE 1 lands in macro tiles; t is their raw memory, 512 bytes a line */
    u32 *ref = seed(r, &t, 3);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DST_OFFSET, rr_mc(r, t.off));
    mw(r, DST_PITCH, 512);
    mw(r, DST_TILE, 1);
    mw(r, DP_BRUSH_FRGD_CLR, 0x00a0b0c0);
    mw(r, DST_Y_X, yx(60, 5));
    mw(r, DST_HEIGHT_WIDTH, (6u << 16) | 10);
    rr_flush_idle(r);
    for (u32 y = 5; y < 11; y++)
        for (u32 x = 60; x < 70; x++)
            ref[macro_at(x * 4, y, 512) >> 2] = 0x00a0b0c0;
    rr_compare(r, "fill through DST_TILE 1, raw memory", &t, ref, 0);
}

static void
src_offset_pitch(rr *r)
{
    if (!begin(r, "rreg-2d-src-offset-pitch", "M6 RRG p. 2-111 SRC_OFFSET [31:4], SRC_PITCH [13:4]"))
        return;
    rr_surf d = rr_surface(r, 32, 8, 4, 64);
    rr_surf b = rr_surface(r, 256, 4, 4, 64); /* holds the source view */
    eng_init(r, po(r, &d, 0));
    mw(r, SRC_OFFSET, 0x12345677);
    rr_check(r, "SRC_OFFSET 12345677h", 0x12345670, rd(r, SRC_OFFSET));
    mw(r, SRC_PITCH, 0x11);
    rr_check(r, "SRC_PITCH 11h", 0x10, rd(r, SRC_PITCH));
    mw(r, SRC_PITCH, 0xffffffff);
    rr_check_mask(r, "SRC_PITCH FFFFFFFFh [13:0]", 0x3fff, 0x3ff0, rd(r, SRC_PITCH));
    /* a source 40h bytes into b, 96 bytes a line */
    rr_surf v = b;
    v.off += 0x40;
    v.pitch = 96;
    v.w     = 24;
    v.h     = 8;
    seed_only(r, &v, 4);
    u32 *ref = seed(r, &d, 5);
    mw(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
    mw(r, SRC_OFFSET, rr_mc(r, v.off));
    mw(r, SRC_PITCH, 96);
    mw(r, SRC_TILE, 0);
    mw(r, DST_PITCH_OFFSET, po(r, &d, 0));
    mw(r, DP_CNTL, 3);
    mw(r, SRC_Y_X, yx(1, 2));
    mw(r, DST_Y_X, yx(3, 1));
    mw(r, DST_HEIGHT_WIDTH, (4u << 16) | 6);
    rr_flush_idle(r);
    for (u32 j = 0; j < 4; j++)
        for (u32 i = 0; i < 6; i++)
            ref[(1 + j) * d.w + 3 + i] = seedv(1 + i, 2 + j, 4);
    rr_compare(r, "copy from SRC_OFFSET + 40h, SRC_PITCH 60h", &d, ref, 0);
}

static void
src_tile(rr *r)
{
    if (!begin(r, "rreg-2d-src-tile", "M6 RRG p. 2-120 SRC_TILE [0] macro; p. 2-91 macro tile"))
        return;
    rr_surf t = rr_surface(r, 128, 16, 4, 512);
    rr_surf d = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &d, 0));
    mw(r, SRC_TILE, 1);
    rr_check_mask(r, "SRC_TILE 1", 1, 1, rd(r, SRC_TILE));
    mw(r, SRC_TILE, 2);
    rr_check_mask(r, "SRC_TILE 2: bit 0 only", 1, 0, rd(r, SRC_TILE));
    mw(r, SRC_TILE, 0xffffffff);
    rr_check_mask(r, "SRC_TILE FFFFFFFFh [0]", 1, 1, rd(r, SRC_TILE));
    rr_info(r, "SRC_TILE FFFFFFFFh whole register", rd(r, SRC_TILE));
    /* a macro-tiled source: t's raw memory, read through the tile layout */
    seed_only(r, &t, 6);
    u32 *ref = seed(r, &d, 7);
    mw(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
    mw(r, SRC_OFFSET, rr_mc(r, t.off));
    mw(r, SRC_PITCH, 512);
    mw(r, SRC_TILE, 1);
    mw(r, DST_PITCH_OFFSET, po(r, &d, 0));
    mw(r, DP_CNTL, 3);
    mw(r, SRC_Y_X, yx(58, 4));
    mw(r, DST_Y_X, yx(2, 3));
    mw(r, DST_HEIGHT_WIDTH, (8u << 16) | 12);
    rr_flush_idle(r);
    for (u32 j = 0; j < 8; j++)
        for (u32 i = 0; i < 12; i++) {
            u32 a                        = macro_at((58 + i) * 4, 4 + j, 512);
            ref[(3 + j) * d.w + 2 + i] = seedv((a % 512) / 4, a / 512, 6);
        }
    rr_compare(r, "copy from a macro-tiled source", &d, ref, 0);
}

static void
dst_pitch_offset(rr *r)
{
    if (!begin(r, "rreg-2d-dst-pitch-offset", "M6 RRG p. 2-91 DST_PITCH_OFFSET; doc worked example (C1390010h)"))
        return;
    rr_surf s = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, DST_PITCH_OFFSET, 0xc1390010);
    rr_check(r, "DST_OFFSET from C1390010h", 0xe4004000, rd(r, DST_OFFSET));
    rr_check(r, "DST_PITCH from C1390010h", 0x100, rd(r, DST_PITCH));
    rr_check_mask(r, "DST_TILE from C1390010h", 3, 3, rd(r, DST_TILE));
    rr_check(r, "DST_PITCH_OFFSET reads C1390010h back", 0xc1390010, rd(r, DST_PITCH_OFFSET));
    mw(r, DST_OFFSET, 0xe00003ff);
    mw(r, DST_PITCH, 0xffff);
    mw(r, DST_TILE, 1);
    rr_check(r, "DST_PITCH_OFFSET packs what fits", 0x7ff80000, rd(r, DST_PITCH_OFFSET));
    u32 *ref = seed(r, &s, 8);
    mw(r, DST_PITCH_OFFSET, po(r, &s, 0));
    mmio_fill(r, GMC_FILL(6, 0xf0), 0x00314159, 4, 2, 11, 5);
    rr_flush_idle(r);
    ref_rect(ref, &s, 4, 2, 11, 5, 0x00314159);
    rr_compare(r, "fill through DST_PITCH_OFFSET", &s, ref, 0);
}

static void
src_pitch_offset(rr *r)
{
    if (!begin(r, "rreg-2d-src-pitch-offset", "M6 RRG p. 2-91 SRC_PITCH_OFFSET, tile [30] only; Linux r100.c"))
        return;
    rr_surf s = rr_surface(r, 32, 8, 4, 64), d = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &d, 0));
    mw(r, SRC_PITCH_OFFSET, 0xc1390010);
    rr_check(r, "SRC_OFFSET from C1390010h", 0xe4004000, rd(r, SRC_OFFSET));
    rr_check(r, "SRC_PITCH from C1390010h", 0x100, rd(r, SRC_PITCH));
    rr_check_mask(r, "SRC_TILE from C1390010h", 1, 1, rd(r, SRC_TILE));
    rr_check(r, "SRC_PITCH_OFFSET reads 41390010h back", 0x41390010, rd(r, SRC_PITCH_OFFSET));
    seed_only(r, &s, 9);
    u32 *ref = seed(r, &d, 10);
    mw(r, SRC_PITCH_OFFSET, po(r, &s, 0));
    mw(r, DST_PITCH_OFFSET, po(r, &d, 0));
    mmio_copy(r, GMC_COPY(6, 0xcc), 5, 1, 2, 3, 9, 4);
    rr_flush_idle(r);
    for (u32 j = 0; j < 4; j++)
        for (u32 i = 0; i < 9; i++)
            ref[(3 + j) * d.w + 2 + i] = seedv(5 + i, 1 + j, 9);
    rr_compare(r, "copy through SRC_PITCH_OFFSET", &d, ref, 0);
}

static void
default_pitch_offset(rr *r)
{
    if (!begin(r, "rreg-2d-default-pitch-offset", "M6 RRG p. 2-91 DEFAULT_PITCH_OFFSET 16E0h; ati-tests r100.yaml"))
        return;
    rr_surf a = rr_surface(r, 64, 8, 4, 64);
    eng_init(r, po(r, &a, 0));
    mw(r, DEFAULT_PITCH_OFFSET, 0xffffffff);
    rr_check(r, "DEFAULT_PITCH_OFFSET FFFFFFFFh", 0xffffffff, rd(r, DEFAULT_PITCH_OFFSET));
    mw(r, DEFAULT_PITCH_OFFSET, 0xc0812345);
    rr_check(r, "DEFAULT_PITCH_OFFSET C0812345h", 0xc0812345, rd(r, DEFAULT_PITCH_OFFSET));
    /* the Rage 128's DEFAULT_PITCH at 16E4h does not touch the R100's default surface */
    u32 *ref = seed(r, &a, 11);
    mw(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    mw(r, R128_DEFAULT_PITCH, 0x10);
    rr_check(r, "DEFAULT_PITCH_OFFSET after a write of 16E4h", po(r, &a, 0), rd(r, DEFAULT_PITCH_OFFSET));
    mmio_fill(r, GMC_FILL(6, 0xf0) & ~GMC_DST_PO, 0x00271828, 4, 2, 9, 4);
    rr_flush_idle(r);
    ref_rect(ref, &a, 4, 2, 9, 4, 0x00271828);
    rr_compare(r, "fill into the default surface, 256 bytes a line", &a, ref, 0);
}

static void
default2(rr *r)
{
    if (!begin(r, "rreg-2d-default2", "M6 RRG pp. 2-92, 2-119 DEFAULT2_PITCH_OFFSET, DEFAULT2_SC_BOTTOM_RIGHT, RW"))
        return;
    rr_surf a = rr_surface(r, 32, 8, 4, 64), b = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &a, 0));
    mw(r, DEFAULT2_PITCH_OFFSET, 0xc0812345);
    rr_check(r, "DEFAULT2_PITCH_OFFSET", 0xc0812345, rd(r, DEFAULT2_PITCH_OFFSET));
    mw(r, DEFAULT2_SC_BOTTOM_RIGHT, 0x0aaa0bbb);
    rr_check(r, "DEFAULT2_SC_BOTTOM_RIGHT", 0x0aaa0bbb, rd(r, DEFAULT2_SC_BOTTOM_RIGHT));
    /* what they do is not described: a fill by the defaults, with DEFAULT2 at another surface */
    seed_only(r, &b, 12);
    u32 *ref = seed(r, &a, 13);
    mw(r, DEFAULT2_PITCH_OFFSET, po(r, &b, 0));
    mw(r, DEFAULT2_SC_BOTTOM_RIGHT, 0x00020002);
    mmio_fill(r, GMC_FILL(6, 0xf0) & ~GMC_DST_PO, 0x00161803, 1, 1, 20, 5);
    rr_flush_idle(r);
    ref_rect(ref, &a, 1, 1, 20, 5, 0x00161803);
    rr_compare(r, "fill by DEFAULT_PITCH_OFFSET", &a, ref, 0);
    u32 changed = 0;
    for (u32 y = 0; y < b.h; y++)
        for (u32 x = 0; x < b.w; x++)
            changed += rr_px(r, &b, x, y) != seedv(x, y, 12);
    rr_note(r, "the M6 RRG gives DEFAULT2_* no description: whether a draw uses them is open");
    rr_info(r, "pixels of the DEFAULT2 surface changed", changed);
    mw(r, DEFAULT2_PITCH_OFFSET, 0);
    mw(r, DEFAULT2_SC_BOTTOM_RIGHT, 0);
}

/* ---- D10 to D15: defaults at use, tiling, surfaces outside video memory ---- */

static void
defaults_at_use(rr *r)
{
    if (!begin(r, "rreg-2d-defaults-at-use", "ati-tests clipping.c, pitch_offset_cntl.c; QEMU r100 CP thread; Cat 6.2"))
        return;
    if (!ring(r))
        return;
    rr_surf a = rr_surface(r, 64, 8, 4, 64), b = rr_surface(r, 64, 8, 4, 64), x = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &x, 0));
    seed_only(r, &a, 14);
    seed_only(r, &b, 15);
    const u32 gmc = GMC_FILL(6, 0xf0) & ~GMC_DST_PO;
    /* a GMC write with bit 1 clear changes no surface register: DST_* keep x, not the default a */
    t0(r, DST_PITCH_OFFSET, po(r, &x, 0));
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    t0(r, DP_GUI_MASTER_CNTL, gmc);
    rr_cp_wait(r, 2000);
    rr_check(r, "DST_OFFSET after a GMC with bits 0-3 clear", rr_mc(r, x.off), rd(r, DST_OFFSET));
    /* the default surface and scissor written after the GMC are the ones the trigger takes */
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    t0(r, DP_GUI_MASTER_CNTL, gmc);
    t0(r, DP_BRUSH_FRGD_CLR, 0x00aa5500);
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &b, 0));
    t0(r, DEFAULT_SC_BOTTOM_RIGHT, (6u << 16) | 10);
    t0(r, DP_CNTL, 3);
    t0(r, DST_Y_X, yx(2, 1));
    t0(r, DST_HEIGHT_WIDTH, (8u << 16) | 20);
    /* Catalyst 6.2: type-0 DEFAULT_PITCH_OFFSET, then PAINT_MULTI with bits 0-3 clear */
    t0(r, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fff);
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    u32 set[] = { 0x0000ff99u };
    paint(r, gmc, set, 1, 30, 2, 5, 3);
    settle(r);
    u32 *ref = rr_ref_buffer(b.w * b.h);
    for (u32 y = 0; y < b.h; y++)
        for (u32 i = 0; i < b.w; i++)
            ref[y * b.w + i] = seedv(i, y, 15);
    ref_clip(ref, &b, 2, 1, 20, 8, 0x00aa5500, 0, 0, 10, 6);
    rr_compare(r, "register fill: DEFAULT_PITCH_OFFSET and scissor at the trigger", &b, ref, 0);
    for (u32 y = 0; y < a.h; y++)
        for (u32 i = 0; i < a.w; i++)
            ref[y * a.w + i] = seedv(i, y, 14);
    ref_rect(ref, &a, 30, 2, 5, 3, 0x0000ff99);
    rr_compare(r, "PAINT_MULTI by the defaults; nothing from the register fill", &a, ref, 0);
}

/* A linear 32 bpp source whose pixel (x, y) reads 5Ayyxxxxh: unique, and decodable. */
static void
code_surface(rr *r, const rr_surf *s)
{
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++)
            rr_put(r, s, x, y, 0x5a000000u | (y << 16) | x);
}

static void
tile_macro(rr *r)
{
    if (!begin(r, "rreg-2d-tile-macro", "M6 RRG p. 2-91 tiling 1: 256 bytes x 8 lines; legacy_crtc.c layout"))
        return;
    if (!ring(r))
        return;
    rr_surf l = rr_surface(r, 128, 16, 4, 64), t = rr_surface(r, 128, 16, 4, 512);
    eng_init(r, po(r, &t, 0));
    code_surface(r, &l);
    u32 *ref = seed(r, &t, 16);
    u32  set[] = { po(r, &l, 0), po(r, &t, 1) };
    blit(r, GMC_COPY(6, 0xcc), set, 2, 40, 3, 40, 3, 60, 11);
    settle(r);
    for (u32 y = 3; y < 14; y++)
        for (u32 x = 40; x < 100; x++)
            ref[macro_at(x * 4, y, 512) >> 2] = 0x5a000000u | (y << 16) | x;
    rr_compare(r, "BITBLT_MULTI into a macro-tiled surface, raw memory", &t, ref, 0);
}

static void
tile_micro(rr *r)
{
    if (!begin(r, "rreg-2d-tile-micro", "M6 RRG p. 2-91 tiling 2: 16 bytes x 2 lines; 7189 micro-tiled mip uploads"))
        return;
    rr_surf l = rr_surface(r, 32, 8, 4, 64), t = rr_surface(r, 32, 8, 4, 128);
    eng_init(r, po(r, &t, 0));
    code_surface(r, &l);
    u32 *ref = seed(r, &t, 17);
    mw(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
    mw(r, SRC_PITCH_OFFSET, po(r, &l, 0));
    mw(r, DST_OFFSET, rr_mc(r, t.off));
    mw(r, DST_PITCH, 128);
    mw(r, DST_TILE, 2);
    mw(r, DP_CNTL, 3);
    mw(r, SRC_Y_X, yx(0, 0));
    mw(r, DST_Y_X, yx(2, 1));
    mw(r, DST_HEIGHT_WIDTH, (6u << 16) | 12);
    rr_flush_idle(r);
    for (u32 j = 0; j < 6; j++)
        for (u32 i = 0; i < 12; i++)
            ref[micro_at((2 + i) * 4, 1 + j, 128) >> 2] = 0x5a000000u | (j << 16) | i;
    rr_compare(r, "register copy into a micro-tiled surface, raw memory", &t, ref, 0);
}

static void
tile_both(rr *r)
{
    if (!begin(r, "rreg-2d-tile-both", "M6 RRG p. 2-91 tiling 3 (macro and micro): layout not documented"))
        return;
    if (!ring(r))
        return;
    rr_surf l    = rr_surface(r, 128, 16, 4, 64);
    u32     base = rr_alloc(r, 12288, 4096);
    rr_surf t    = { base, 512, 128, 16, 4 };
    rr_surf g    = { base + 8192, 256, 64, 16, 4 }; /* the 4 KB after the surface */
    eng_init(r, po(r, &t, 0));
    code_surface(r, &l);
    seed_only(r, &t, 18);
    seed_only(r, &g, 19);
    u32 set[] = { po(r, &l, 0), po(r, &t, 3) };
    blit(r, GMC_COPY(6, 0xcc), set, 2, 0, 0, 0, 0, 128, 16);
    settle(r);
    rr_check_mask(r, "DST_TILE after the packet's DST_PITCH_OFFSET", 3, 3, rd(r, DST_TILE));
    /* every source pixel lands once inside the surface's 8 KB, nothing past it */
    static u8 seen[2048];
    memset(seen, 0, sizeof(seen));
    u32 once = 0, other = 0, macro = 0;
    for (u32 a = 0; a < 8192; a += 4) {
        u32 v = vrd32(r, base + a), x = v & 0xffff, y = (v >> 16) & 0xff;
        if ((v >> 24) == 0x5a && x < 128 && y < 16 && !seen[y * 128 + x]) {
            seen[y * 128 + x] = 1;
            once++;
            macro += macro_at(x * 4, y, 512) == a;
        } else
            other++;
    }
    rr_check(r, "source pixels found once in the surface", 2048, once);
    rr_check(r, "dwords of the surface holding no source pixel", 0, other);
    u32 past = 0;
    for (u32 y = 0; y < g.h; y++)
        for (u32 x = 0; x < g.w; x++)
            past += rr_px(r, &g, x, y) != seedv(x, y, 19);
    rr_check(r, "dwords changed past the surface", 0, past);
    rr_note(r, "the layout of tiling 3 is an open check; the model draws it as macro tiled");
    rr_info(r, "pixels at their macro-tile address", macro);
}

/* The PCI GART as Linux r100_pci_gart_enable sets it, at GART_MC, with MC_FB_LOCATION cut to video memory so the
   addresses above it leave the FB window (Linux r100_mc_program; doc "The engines' address space"). */
typedef struct gart {
    u32          fb, agp, cntl, pt, lo, hi;
    volatile u8 *pages;
} gart;

static void
mc_idle(rr *r)
{
    u32 start = plat_ms();
    while (!(rd(r, MC_STATUS) & 4))
        if (plat_ms() - start > 100) {
            rr_note(r, "MC_STATUS %08x: MC_IDLE never set", rd(r, MC_STATUS));
            return;
        }
}

static int
gart_on(rr *r, gart *g, u32 pages)
{
    volatile u32 *table = (volatile u32 *) rr_sys_alloc(r, 4096);
    g->pages            = rr_sys_alloc(r, pages * 4096);
    if (!table || !g->pages || r->fb_mc + r->vram_size > GART_MC) {
        rr_skip(r, "no locked system memory, or video memory reaches the GART range");
        return 0;
    }
    for (u32 i = 0; i < pages; i++)
        if (!(table[i] = rr_sys_bus(r, g->pages + 4096 * i))) {
            rr_skip(r, "a page without a bus address");
            return 0;
        }
    settle(r);
    g->fb   = rd(r, MC_FB_LOCATION);
    g->agp  = rd(r, MC_AGP_LOCATION);
    g->cntl = rd(r, AIC_CNTL);
    g->pt   = rd(r, AIC_PT_BASE);
    g->lo   = rd(r, AIC_LO_ADDR);
    g->hi   = rd(r, AIC_HI_ADDR);
    mc_idle(r);
    wr(r, MC_AGP_LOCATION, 0x0fffffff);
    wr(r, MC_FB_LOCATION, ((r->fb_mc + r->vram_size - 1) & 0xffff0000u) | (r->fb_mc >> 16));
    wr(r, AIC_CNTL, g->cntl | 2);
    wr(r, AIC_LO_ADDR, GART_MC);
    wr(r, AIC_HI_ADDR, GART_MC + pages * 4096 - 1);
    wr(r, AIC_PT_BASE, rr_sys_bus(r, table));
    wr(r, AIC_CNTL, g->cntl | 3);
    rr_note(r, "PCI GART %08x-%08x, table at bus %08x; MC_FB_LOCATION %08x (was %08x)", GART_MC,
            GART_MC + pages * 4096 - 1, rr_sys_bus(r, table), rd(r, MC_FB_LOCATION), g->fb);
    return 1;
}

static void
gart_off(rr *r, const gart *g)
{
    settle(r);
    wr(r, AIC_CNTL, g->cntl);
    wr(r, AIC_LO_ADDR, g->lo);
    wr(r, AIC_HI_ADDR, g->hi);
    wr(r, AIC_PT_BASE, g->pt);
    mc_idle(r);
    wr(r, MC_FB_LOCATION, g->fb);
    wr(r, MC_AGP_LOCATION, g->agp);
}

static void
gart_surface(rr *r)
{
    if (!begin(r, "rreg-2d-gart-surface", "Cat 6.2 trace: BITBLT_MULTI between GART pages and video memory"))
        return;
    if (!ring(r))
        return;
    gart g;
    if (!gart_on(r, &g, 4))
        return;
    /* the source in pages 0-1 (64 x 24, 256 bytes a line, crossing a page), the destination in pages 2-3 */
    volatile u32 *src = (volatile u32 *) g.pages, *dst = (volatile u32 *) (g.pages + 8192);
    for (u32 y = 0; y < 24; y++)
        for (u32 x = 0; x < 64; x++) {
            src[y * 64 + x] = seedv(x, y, 20);
            dst[y * 64 + x] = seedv(x, y, 21);
        }
    rr_surf v = rr_surface(r, 64, 24, 4, 64), w = rr_surface(r, 64, 24, 4, 64);
    seed_only(r, &w, 22);
    u32 *ref  = seed(r, &v, 23);
    u32  spo  = (4u << 22) | (GART_MC >> 10), dpo = (4u << 22) | ((GART_MC + 8192) >> 10);
    u32  in[] = { spo, po(r, &v, 0) }, out[] = { po(r, &w, 0), dpo };
    eng_init(r, po(r, &v, 0));
    blit(r, GMC_COPY(6, 0xcc), in, 2, 5, 2, 3, 1, 40, 20);
    blit(r, GMC_COPY(6, 0xcc), out, 2, 0, 0, 4, 3, 30, 10);
    settle(r);
    for (u32 j = 0; j < 20; j++)
        for (u32 i = 0; i < 40; i++)
            ref[(1 + j) * v.w + 3 + i] = seedv(5 + i, 2 + j, 20);
    rr_compare(r, "GART to video memory", &v, ref, 0);
    u32 bad = 0;
    for (u32 y = 0; y < 24; y++)
        for (u32 x = 0; x < 64; x++) {
            int in_rect = x >= 4 && x < 34 && y >= 3 && y < 13;
            u32 want = in_rect ? seedv(x - 4, y - 3, 22) : seedv(x, y, 21), got = dst[y * 64 + x];
            if (got != want && bad++ < 4)
                rr_note(r, "GART destination (%u,%u) got %x want %x", x, y, got, want);
        }
    rr_check(r, "video memory to GART: pixels that differ", 0, bad);
    gart_off(r, &g);
}

static void
gart_tiled(rr *r)
{
    if (!begin(r, "rreg-2d-gart-tiled", "M6 RRG p. 2-91 tiling; a surface is an MC address (doc Surfaces)"))
        return;
    if (!ring(r))
        return;
    gart g;
    if (!gart_on(r, &g, 2))
        return;
    volatile u32 *dst = (volatile u32 *) g.pages; /* 128 x 16 macro tiled, 512 bytes a line: pages 0-1 */
    for (u32 i = 0; i < 2048; i++)
        dst[i] = seedv(i, 0, 24);
    rr_surf l = rr_surface(r, 128, 16, 4, 64);
    eng_init(r, po(r, &l, 0));
    code_surface(r, &l);
    u32 set[] = { po(r, &l, 0), (1u << 30) | (8u << 22) | (GART_MC >> 10) };
    blit(r, GMC_COPY(6, 0xcc), set, 2, 0, 0, 0, 0, 128, 16);
    settle(r);
    u32 bad = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 128; x++) {
            u32 a = macro_at(x * 4, y, 512) >> 2, got = dst[a], want = 0x5a000000u | (y << 16) | x;
            if (got != want && bad++ < 4)
                rr_note(r, "tiled GART pixel (%u,%u) at dword %x got %x want %x", x, y, a, got, want);
        }
    rr_check(r, "macro-tiled GART destination: pixels that differ", 0, bad);
    gart_off(r, &g);
}

/* ---- D16 to D24: coordinates and scissors ---- */

static void
coord_range(rr *r)
{
    if (!begin(r, "rreg-2d-coord-range", "M6 RRG pp. 2-90, 2-92, 2-109: 14-bit two's-complement coordinates"))
        return;
    rr_surf s = rr_surface(r, 64, 16, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 25);
    /* x -4 and y -2: the default scissor keeps x, y >= 0 */
    mmio_fill(r, GMC_FILL(6, 0xf0), 0x00110000, -4, 2, 10, 3);
    mmio_fill(r, GMC_FILL(6, 0xf0), 0x00220000, 20, -2, 4, 5);
    /* bits outside the 14-bit fields: DST_Y_X C006C01Eh is (30, 6), width 4003h is 3 */
    mw(r, DP_BRUSH_FRGD_CLR, 0x00330000);
    mw(r, DST_Y_X, 0xc006c01e);
    mw(r, DST_HEIGHT_WIDTH, (2u << 16) | 0x4003);
    /* x -8192 (2000h) with a width of 8200 reaches x 7 */
    mmio_fill(r, GMC_FILL(6, 0xf0), 0x00440000, -8192, 10, 8200, 2);
    rr_flush_idle(r);
    ref_rect(ref, &s, -4, 2, 10, 3, 0x00110000);
    ref_rect(ref, &s, 20, -2, 4, 5, 0x00220000);
    ref_rect(ref, &s, 30, 6, 3, 2, 0x00330000);
    ref_rect(ref, &s, 0, 10, 8, 2, 0x00440000);
    rr_compare(r, "fills at -4, -2, -8192 and with bits outside the fields", &s, ref, 0);
    mw(r, DST_X, 0xfffffffc);
    rr_check_mask(r, "DST_X -4 reads [13:0]", 0x3fff, 0x3ffc, rd(r, DST_X));
}

static void
scissor_negative(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-negative", "M6 RRG range -8192..8191 vs DDX RADEONSetClippingRectangle SC_SIGN_MASK"))
        return;
    rr_surf s = rr_surface(r, 64, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    seed_only(r, &s, 26);
    const u32 gmc = GMC_FILL(6, 0xf0) | GMC_DST_CLIP;
    /* SC_LEFT -8 in two's complement */
    mw(r, SC_TOP, 0);
    mw(r, SC_BOTTOM, 8);
    mw(r, SC_RIGHT, 40);
    mw(r, SC_LEFT, 0x3ff8);
    mmio_fill(r, gmc, 0x00010203, -10, 0, 30, 2);
    /* SC_TOP_LEFT with the DDX's sign bit: left -8 as 8008h */
    mw(r, SC_TOP_LEFT, 0x00008008);
    mw(r, SC_BOTTOM_RIGHT, (8u << 16) | 40);
    mmio_fill(r, gmc, 0x00040506, -10, 4, 30, 2);
    rr_flush_idle(r);
    u32 two = 0, sign = 0;
    for (u32 x = 0; x < s.w; x++) {
        two += rr_px(r, &s, x, 0) == 0x00010203;
        sign += rr_px(r, &s, x, 4) == 0x00040506;
    }
    rr_note(r, "open: two's complement draws x 0-19 for 3FF8h and 8-19 for 8008h; sign and magnitude 0 and 0-19");
    rr_info(r, "pixels drawn in a row with SC_LEFT 3FF8h", two);
    rr_info(r, "pixels drawn in a row with SC_TOP_LEFT 00008008h", sign);
}

static void
scissor_dst(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-dst", "M6 RRG pp. 2-115, 2-116 SC_*; ati-tests host_data.c: right, bottom exclusive"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 27);
    t0(r, DST_PITCH_OFFSET, po(r, &s, 0));
    t0(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0) | GMC_DST_CLIP);
    t0(r, SC_LEFT, 5);
    t0(r, SC_TOP, 3);
    t0(r, SC_RIGHT, 20);
    t0(r, SC_BOTTOM, 9);
    t0(r, DP_BRUSH_FRGD_CLR, 0x00ddeeff);
    t0(r, DP_CNTL, 3);
    t0(r, DST_Y_X, 0);
    t0(r, DST_HEIGHT_WIDTH, (16u << 16) | 30);
    settle(r);
    ref_clip(ref, &s, 0, 0, 30, 16, 0x00ddeeff, 5, 3, 20, 9);
    rr_compare(r, "fill clipped to [5, 20) x [3, 9)", &s, ref, 0);
}

static void
scissor_default(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-default", "M6 RRG p. 2-94; Cat 6.2 trace: DEFAULT_SC_BOTTOM_RIGHT exclusive"))
        return;
    if (!ring(r))
        return;
    rr_surf a = rr_surface(r, 48, 16, 4, 64);
    eng_init(r, po(r, &a, 0));
    u32 *ref = seed(r, &a, 28);
    t0(r, SC_TOP_LEFT, 0);
    t0(r, SC_BOTTOM_RIGHT, (4u << 16) | 4); /* not taken: GMC [3] is clear */
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    t0(r, DEFAULT_SC_BOTTOM_RIGHT, (7u << 16) | 13);
    u32 set[] = { 0x00f0e0d0u };
    paint(r, GMC_FILL(6, 0xf0) & ~GMC_DST_PO, set, 1, 2, 1, 40, 20);
    t0(r, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fff);
    settle(r);
    ref_clip(ref, &a, 2, 1, 40, 20, 0x00f0e0d0, 0, 0, 13, 7);
    rr_compare(r, "PAINT_MULTI clipped to (0,0)-(13,7)", &a, ref, 0);
}

static void
scissor_views(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-views", "M6 RRG pp. 2-118, 2-119; ati-tests: packed views of the single fields"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, SC_TOP_LEFT, 0x000a000b);
    rr_check_mask(r, "SC_TOP from SC_TOP_LEFT", 0x3fff, 0xa, rd(r, SC_TOP));
    rr_check_mask(r, "SC_LEFT from SC_TOP_LEFT", 0x3fff, 0xb, rd(r, SC_LEFT));
    mw(r, SC_BOTTOM_RIGHT, 0x00300040);
    rr_check_mask(r, "SC_BOTTOM from SC_BOTTOM_RIGHT", 0x3fff, 0x30, rd(r, SC_BOTTOM));
    rr_check_mask(r, "SC_RIGHT from SC_BOTTOM_RIGHT", 0x3fff, 0x40, rd(r, SC_RIGHT));
    mw(r, SRC_SC_BOTTOM_RIGHT, 0x000c000d);
    rr_check_mask(r, "SRC_SC_BOTTOM", 0x3fff, 0xc, rd(r, SRC_SC_BOTTOM));
    rr_check_mask(r, "SRC_SC_RIGHT", 0x3fff, 0xd, rd(r, SRC_SC_RIGHT));
    mw(r, SC_TOP_LEFT, 0x3ff83ff0);
    rr_check_mask(r, "SC_TOP -8", 0x3fff, 0x3ff8, rd(r, SC_TOP));
    rr_check_mask(r, "SC_LEFT -16", 0x3fff, 0x3ff0, rd(r, SC_LEFT));
    mw(r, SC_TOP_LEFT, 0);
    mw(r, SC_BOTTOM_RIGHT, 0x1fff1fff);
}

static void
scissor_src(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-src", "M6 RRG p. 2-93 GMC_SRC_CLIPPING: SRC_SC_RIGHT, SRC_SC_BOTTOM"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 16, 4, 64), d = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 29);
    u32 *ref  = seed(r, &d, 30);
    u8  *mask = rr_mask_buffer(d.w * d.h);
    u32  set[] = { po(r, &s, 0), po(r, &d, 0), (6u << 16) | 10 };
    blit(r, GMC_COPY(6, 0xcc) | GMC_SRC_CLIP, set, 3, 4, 2, 1, 1, 12, 8);
    settle(r);
    /* decided: pixels outside the copy, and those whose source lies well inside (x <= 8, y <= 4) */
    u32 outside = 0, edge = 0;
    for (u32 y = 0; y < d.h; y++)
        for (u32 x = 0; x < d.w; x++) {
            u32 i = y * d.w + x;
            mask[i] = 1;
            if (x < 1 || x >= 13 || y < 1 || y >= 9)
                continue;
            u32 sx = x - 1 + 4, sy = y - 1 + 2;
            if (sx <= 8 && sy <= 4) {
                ref[i] = seedv(sx, sy, 29);
                continue;
            }
            mask[i]     = 0;
            int changed = rr_px(r, &d, x, y) != ref[i];
            if (sx >= 11 || sy >= 7)
                outside += (u32) changed;
            else
                edge += (u32) changed;
        }
    rr_compare(r, "copy where the source is inside SRC_SC_RIGHT 10, SRC_SC_BOTTOM 6", &d, ref, mask);
    rr_note(r, "open: whether and how the source scissor clips (doc open hardware checks)");
    rr_info(r, "pixels written whose source is past the source scissor", outside);
    rr_info(r, "pixels written whose source is at its edge", edge);
}

static void
scissor_aux(rr *r)
{
    if (!begin(r, "rreg-2d-scissor-aux", "DDX 6.9.0 radeon_reg.h AUX_SC_CNTL; R128 RRG AUX scissors; not in the M6 RRG"))
        return;
    rr_surf s = rr_surface(r, 32, 12, 4, 64);
    eng_init(r, po(r, &s, 0));
    rr_note(r, "open: whether the R100 has AUX scissors; the R128 rule cuts a NAND rectangle, bounds inclusive");
    static const char *const names[3] = { "AUX1 NAND (4,2)-(9,5): pixels not drawn",
                                          "AUX2 NAND (4,2)-(9,5): pixels not drawn",
                                          "AUX3 NAND (4,2)-(9,5): pixels not drawn" };
    for (u32 n = 0; n < 4; n++) {
        u32 aux = AUX1_SC_LEFT + 16 * (n < 3 ? n : 0);
        seed_only(r, &s, 31 + n);
        mw(r, aux, 4);
        mw(r, aux + 4, 9);
        mw(r, aux + 8, 2);
        mw(r, aux + 12, 5);
        mw(r, AUX_SC_CNTL, n < 3 ? 3u << (2 * n) : 1u); /* NAND for AUX1-3, then AUX1 additive */
        mmio_fill(r, GMC_FILL(6, 0xf0), 0x00a1a2a3, 0, 0, 24, 10);
        rr_flush_idle(r);
        u32 cut = 0, off_rule = 0;
        for (u32 y = 0; y < 10; y++)
            for (u32 x = 0; x < 24; x++) {
                int drawn = rr_px(r, &s, x, y) == 0x00a1a2a3;
                int r128  = n < 3 && x >= 4 && x <= 9 && y >= 2 && y <= 5;
                cut += (u32) !drawn;
                off_rule += (u32) (drawn == r128);
            }
        rr_info(r, n < 3 ? names[n] : "AUX1 additive: pixels not drawn", cut);
        rr_info(r, "pixels off the R128 rule", off_rule);
        mw(r, AUX_SC_CNTL, 0);
        mw(r, aux, 0);
        mw(r, aux + 4, 0);
        mw(r, aux + 8, 0);
        mw(r, aux + 12, 0);
    }
}

static void
gmc_aux_clip_dis(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-aux-clip-dis", "DDX radeon_reg.h GMC_AUX_CLIP_DIS; R128 RRG: clears enables 0, 2, 4"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, AUX_SC_CNTL, 0x3f);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    rr_check_mask(r, "AUX_SC_CNTL after a GMC without bit 29", 0x3f, 0x3f, rd(r, AUX_SC_CNTL));
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0) | GMC_AUX_DIS);
    rr_check_mask(r, "AUX_SC_CNTL after a GMC with bit 29", 0x3f, 0x2a, rd(r, AUX_SC_CNTL));
    mw(r, AUX_SC_CNTL, 0);
}

/* ---- D25 to D38: GMC and the data path controls ---- */

static void
gmc_mirror(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-mirror", "M6 RRG pp. 2-93 to 2-95: GMC fields mirror DP_DATATYPE and DP_MIX"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, DP_DATATYPE, 0);
    mw(r, DP_MIX, 0);
    mw(r, DP_GUI_MASTER_CNTL, GMC_BRUSH(5) | GMC_DST_DT(6) | GMC_SRC_DT(1) | GMC_BYTE_LSB | GMC_ROP(0x5a)
                                  | GMC_SRC_MEM | GMC_SRC_DT2);
    rr_check_mask(r, "DP_DATATYPE dst 6, brush 5, src 5, BYTE_PIX_ORDER", 0x40070f0f, 0x40050506, rd(r, DP_DATATYPE));
    rr_check_mask(r, "DP_MIX ROP 5Ah, source 2", 0x00ff0700, 0x005a0200, rd(r, DP_MIX));
    mw(r, DP_GUI_MASTER_CNTL, GMC_BRUSH(10) | GMC_DST_DT(3) | GMC_SRC_DT(3) | GMC_ROP(0xc3) | (4u << 24));
    rr_check_mask(r, "DP_DATATYPE dst 3, brush 10, src 3", 0x40070f0f, 0x00030a03, rd(r, DP_DATATYPE));
    rr_check_mask(r, "DP_MIX ROP C3h, source 4", 0x00ff0700, 0x00c30400, rd(r, DP_MIX));
}

static void
dp_direct(rr *r)
{
    if (!begin(r, "rreg-2d-dp-direct", "M6 RRG pp. 2-117, 2-118 DP_DATATYPE, DP_MIX RW"))
        return;
    rr_surf s = rr_surface(r, 32, 8, 2, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 35);
    /* a 32 bpp PATCOPY GMC, then DP_DATATYPE 16 bpp and DP_MIX ROP 5Ah written directly */
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DP_DATATYPE, 4 | (BR_SOLID << 8) | (3u << 16));
    mw(r, DP_MIX, 0x5au << 16);
    mw(r, DP_BRUSH_FRGD_CLR, 0x1234abcd);
    mw(r, DP_CNTL, 3);
    mw(r, DST_Y_X, yx(3, 2));
    mw(r, DST_HEIGHT_WIDTH, (4u << 16) | 9);
    rr_flush_idle(r);
    for (u32 y = 2; y < 6; y++)
        for (u32 x = 3; x < 12; x++)
            ref[y * s.w + x] ^= 0xabcd;
    rr_compare(r, "P xor D at 16 bpp", &s, ref, 0);
}

static void
gmc_src_po(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-src-po", "M6 RRG p. 2-93 GMC_SRC_PITCH_OFFSET_CNTL; doc Settings"))
        return;
    if (!ring(r))
        return;
    rr_surf a = rr_surface(r, 32, 8, 4, 64), s = rr_surface(r, 32, 8, 4, 64), s2 = rr_surface(r, 32, 8, 4, 64);
    rr_surf d = rr_surface(r, 32, 24, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &a, 36);
    seed_only(r, &s, 37);
    seed_only(r, &s2, 38);
    u32 *ref = seed(r, &d, 39);
    /* bit 0 set: the separate source registers, written after the GMC */
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    t0(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
    t0(r, SRC_OFFSET, rr_mc(r, s.off));
    t0(r, SRC_PITCH, s.pitch);
    t0(r, SRC_TILE, 0);
    t0(r, DST_PITCH_OFFSET, po(r, &d, 0));
    t0(r, DP_CNTL, 3);
    t0(r, SRC_Y_X, yx(1, 1));
    t0(r, DST_Y_X, yx(2, 0));
    t0(r, DST_HEIGHT_WIDTH, (6u << 16) | 10);
    /* bit 0 clear: DEFAULT_PITCH_OFFSET */
    t0(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc) & ~GMC_SRC_PO);
    t0(r, DP_CNTL, 3);
    t0(r, SRC_Y_X, yx(1, 1));
    t0(r, DST_Y_X, yx(2, 8));
    t0(r, DST_HEIGHT_WIDTH, (6u << 16) | 10);
    /* the packet's SRC_PITCH_OFFSET dword */
    u32 set[] = { po(r, &s2, 0), po(r, &d, 0) };
    blit(r, GMC_COPY(6, 0xcc), set, 2, 1, 1, 2, 16, 10, 6);
    settle(r);
    rr_check(r, "SRC_OFFSET after the packet", rr_mc(r, s2.off), rd(r, SRC_OFFSET));
    for (u32 j = 0; j < 6; j++)
        for (u32 i = 0; i < 10; i++) {
            ref[j * d.w + 2 + i]        = seedv(1 + i, 1 + j, 37);
            ref[(8 + j) * d.w + 2 + i]  = seedv(1 + i, 1 + j, 36);
            ref[(16 + j) * d.w + 2 + i] = seedv(1 + i, 1 + j, 38);
        }
    rr_compare(r, "copies from SRC_OFFSET, the default, the packet's dword", &d, ref, 0);
}

static void
gmc_dst_po(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-dst-po", "M6 RRG p. 2-93 GMC_DST_PITCH_OFFSET_CNTL; Linux UMS radeon_state.c clears"))
        return;
    if (!ring(r))
        return;
    rr_surf a = rr_surface(r, 32, 8, 4, 64), d = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &a, 0));
    seed_only(r, &a, 40);
    u32 *ref = seed(r, &d, 41);
    t0(r, DEFAULT_PITCH_OFFSET, po(r, &a, 0));
    u32 set[] = { po(r, &d, 0), 0x00525252u };
    paint(r, GMC_FILL(6, 0xf0), set, 2, 4, 2, 12, 5);
    settle(r);
    rr_check(r, "DST_OFFSET after the packet", rr_mc(r, d.off), rd(r, DST_OFFSET));
    ref_rect(ref, &d, 4, 2, 12, 5, 0x00525252);
    rr_compare(r, "PAINT_MULTI into the packet's DST_PITCH_OFFSET", &d, ref, 0);
    u32 changed = 0;
    for (u32 y = 0; y < a.h; y++)
        for (u32 x = 0; x < a.w; x++)
            changed += rr_px(r, &a, x, y) != seedv(x, y, 40);
    rr_check(r, "pixels of the default surface changed", 0, changed);
}

static void
gmc_src_clip(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-src-clip", "M6 RRG p. 2-93 GMC_SRC_CLIPPING; XP in-box trace: one dword"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 16, 4, 64), d = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 42);
    u32 *ref   = seed(r, &d, 43);
    u32  set[] = { po(r, &s, 0), po(r, &d, 0), (64u << 16) | 80 };
    blit(r, GMC_COPY(6, 0xcc) | GMC_SRC_CLIP, set, 3, 2, 3, 5, 1, 14, 9);
    settle(r);
    rr_check_mask(r, "SRC_SC_RIGHT from the packet", 0x3fff, 80, rd(r, SRC_SC_RIGHT));
    rr_check_mask(r, "SRC_SC_BOTTOM from the packet", 0x3fff, 64, rd(r, SRC_SC_BOTTOM));
    for (u32 j = 0; j < 9; j++)
        for (u32 i = 0; i < 14; i++)
            ref[(1 + j) * d.w + 5 + i] = seedv(2 + i, 3 + j, 42);
    rr_compare(r, "copy after the SRC_SC_BOTTOM_RIGHT dword", &d, ref, 0);
}

static void
gmc_dst_clip(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-dst-clip", "M6 RRG p. 2-94 GMC_DST_CLIPPING: SC_TOP_LEFT, SC_BOTTOM_RIGHT dwords"))
        return;
    if (!ring(r))
        return;
    rr_surf d = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &d, 0));
    u32 *ref   = seed(r, &d, 44);
    u32  set[] = { po(r, &d, 0), yx(5, 3), yx(20, 9), 0x00636363u };
    paint(r, GMC_FILL(6, 0xf0) | GMC_DST_CLIP, set, 4, 0, 0, 30, 16);
    settle(r);
    rr_check_mask(r, "SC_LEFT", 0x3fff, 5, rd(r, SC_LEFT));
    rr_check_mask(r, "SC_TOP", 0x3fff, 3, rd(r, SC_TOP));
    rr_check_mask(r, "SC_RIGHT", 0x3fff, 20, rd(r, SC_RIGHT));
    rr_check_mask(r, "SC_BOTTOM", 0x3fff, 9, rd(r, SC_BOTTOM));
    ref_clip(ref, &d, 0, 0, 30, 16, 0x00636363, 5, 3, 20, 9);
    rr_compare(r, "PAINT_MULTI clipped by its scissor dwords", &d, ref, 0);
}

static void
gmc_default_sel(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-default-sel", "M6 RRG p. 2-94 GMC_DEFAULT_SEL (no description); DDX GMC_CONVERSION_TEMP"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 45);
    mmio_fill(r, GMC_FILL(6, 0xf0) | GMC_DEFAULT_SEL, 0x00807f01, 1, 1, 10, 2);
    rr_flush_idle(r);
    rr_note(r, "open: the M6 RRG gives bit 15 no description; the DDX calls it a colour temperature");
    rr_info(r, "DP_DATATYPE after a GMC with bit 15", rd(r, DP_DATATYPE));
    ref_rect(ref, &s, 1, 1, 10, 2, 0x00807f01);
    u32 differ = 0;
    for (u32 y = 0; y < s.h; y++)
        for (u32 x = 0; x < s.w; x++)
            differ += rr_px(r, &s, x, y) != ref[y * s.w + x];
    rr_info(r, "pixels off a plain fill", differ);
}

static void
gmc_cmp_dis(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-cmp-dis", "M6 RRG p. 2-95 GMC_CLR_CMP_FCN_DIS; R128 RRG: clears CLR_CMP_CNTL [2:0], [10:8]"))
        return;
    rr_surf s = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 46);
    /* source and destination functions 1, never draw, both compared: armed, the fill leaves everything */
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0) & ~GMC_CMP_DIS);
    mw(r, CLR_CMP_MSK, 0xffffffff);
    mw(r, CLR_CMP_CNTL, 0x02000101);
    mw(r, DP_BRUSH_FRGD_CLR, 0x00474747);
    mw(r, DP_CNTL, 3);
    mw(r, DST_Y_X, yx(2, 1));
    mw(r, DST_HEIGHT_WIDTH, (3u << 16) | 8);
    /* the same with bit 28 in a GMC written after CLR_CMP_CNTL: the fill draws */
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    rr_info(r, "CLR_CMP_CNTL after the GMC (a write-only register)", rd(r, CLR_CMP_CNTL));
    mw(r, DP_BRUSH_FRGD_CLR, 0x00484848);
    mw(r, DP_CNTL, 3);
    mw(r, DST_Y_X, yx(2, 5));
    mw(r, DST_HEIGHT_WIDTH, (3u << 16) | 8);
    rr_flush_idle(r);
    ref_rect(ref, &s, 2, 5, 8, 3, 0x00484848);
    rr_compare(r, "never-draw compare leaves rows 1-3; bit 28 lets rows 5-7 draw", &s, ref, 0);
    mw(r, CLR_CMP_CNTL, 0);
}

static void
gmc_wrmsk_dis(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-wrmsk-dis", "M6 RRG p. 2-95 GMC_WR_MSK_DIS; R128 RRG: DP_WRITE_MASK, CLR_CMP_MSK all ones"))
        return;
    rr_surf s = rr_surface(r, 32, 8, 4, 64), src = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 47);
    /* the write mask */
    mw(r, DP_WRITE_MSK, 0x0000ff00);
    mmio_fill(r, GMC_FILL(6, 0xf0) | GMC_WRM_DIS, 0x00777777, 1, 0, 12, 3);
    rr_flush_idle(r);
    rr_info(r, "DP_WRITE_MSK after the GMC (a write-only register)", rd(r, DP_WRITE_MSK));
    ref_rect(ref, &s, 1, 0, 12, 3, 0x00777777);
    /* the compare mask: with CLR_CMP_MSK 0 every source equals the key; with FFFFFFFFh only the key does */
    const u32 key = 0x00abcdef;
    for (u32 y = 0; y < src.h; y++)
        for (u32 x = 0; x < src.w; x++)
            rr_put(r, &src, x, y, ((x + y) & 1) ? key : seedv(x, y, 48));
    mw(r, CLR_CMP_MSK, 0);
    mw(r, SRC_PITCH_OFFSET, po(r, &src, 0));
    mw(r, DP_GUI_MASTER_CNTL, (GMC_COPY(6, 0xcc) & ~GMC_CMP_DIS) | GMC_WRM_DIS);
    mw(r, CLR_CMP_CLR_SRC, key);
    mw(r, CLR_CMP_CNTL, 0x01000004);
    mw(r, DP_CNTL, 3);
    mw(r, SRC_Y_X, yx(0, 4));
    mw(r, DST_Y_X, yx(0, 4));
    mw(r, DST_HEIGHT_WIDTH, (4u << 16) | 20);
    rr_flush_idle(r);
    mw(r, CLR_CMP_CNTL, 0);
    u8 *mask = rr_mask_buffer(s.w * s.h);
    for (u32 i = 0; i < s.w * s.h; i++)
        mask[i] = i < 4 * s.w;
    rr_compare(r, "fill under DP_WRITE_MSK FF00h then a GMC with bit 30", &s, ref, mask);
    /* drawn where the source differs from the key (function 4, doc), or where it equals it: either way split */
    u32 ne = 0, eq = 0;
    for (u32 y = 4; y < 8; y++)
        for (u32 x = 0; x < 20; x++) {
            u32 got = rr_px(r, &s, x, y), sv = rr_px(r, &src, x, y), old = seedv(x, y, 47);
            int drawn = got == sv && got != old;
            ne += (u32) (drawn == (sv != key) && (drawn || got == old));
            eq += (u32) (drawn == (sv == key) && (drawn || got == old));
        }
    rr_check(r, "compared pixels split by the key under CLR_CMP_MSK FFFFFFFFh", 80, ne > eq ? ne : eq);
    rr_info(r, "pixels following draw-where-not-equal", ne);
}

static void
gmc_ld_brush_yx(rr *r);

static void
gmc_dp_cntl(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-dp-cntl", "M6 RRG p. 2-116: a GMC write sets DST_Y_DIR; R128 RRG: X_DIR, POLY_LINE"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, DP_CNTL, 0);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    u32 v = rd(r, DP_CNTL);
    rr_check_mask(r, "DP_CNTL DST_Y_DIR after a GMC write", 2, 2, v);
    rr_note(r, "the Rage 128 RRG also sets DST_X_DIR [0] and DST_POLY_LINE [15]; unconfirmed on the R100");
    rr_info(r, "DP_CNTL [15], [0] after a GMC write", v & 0x8001);
    mw(r, DP_CNTL, 3);
}

static void
gmc_readback(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-readback", "M6 RRG p. 2-93 DP_GUI_MASTER_CNTL W; ati-tests: read-only after bit 2"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    rr_note(r, "open: the GMC is write-only in the M6 RRG; ati-tests disabled its read check");
    mw(r, DP_GUI_MASTER_CNTL, 0x52cc36f3);
    rr_info(r, "GMC after 52CC36F3h", rd(r, DP_GUI_MASTER_CNTL));
    mw(r, DP_GUI_MASTER_CNTL, 0x10f036d2);
    rr_info(r, "GMC after 10F036D2h", rd(r, DP_GUI_MASTER_CNTL));
    mw(r, DP_GUI_MASTER_CNTL, 0x00000004);
    rr_info(r, "GMC after 00000004h", rd(r, DP_GUI_MASTER_CNTL));
}

static void
host_big_endian(rr *r)
{
    if (!begin(r, "rreg-2d-host-big-endian", "DDX radeon_reg.h HOST_BIG_ENDIAN_EN [29]; RADEONEngineRestore on big-endian hosts"))
        return;
    rr_surf s = rr_surface(r, 8, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    seed_only(r, &s, 49);
    mw(r, DP_DATATYPE, rd(r, DP_DATATYPE) | HOST_BIG_ENDIAN_EN);
    rr_check_mask(r, "DP_DATATYPE [29] stored", HOST_BIG_ENDIAN_EN, HOST_BIG_ENDIAN_EN, rd(r, DP_DATATYPE));
    /* colour host data, 4 x 2 pixels, under the big-endian enable */
    static const u32 data[8] = { 0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff01,
                                 0x02132435, 0x46576879, 0x8a9bacbd, 0xcedfe0f1 };
    mw(r, DP_GUI_MASTER_CNTL, GMC_DST_PO | GMC_BRUSH(BR_NONE) | GMC_DST_DT(6) | GMC_SRC_DT(3) | GMC_ROP(0xcc)
                                  | GMC_SRC_HOST | GMC_CMP_DIS);
    mw(r, DP_DATATYPE, rd(r, DP_DATATYPE) | HOST_BIG_ENDIAN_EN);
    mw(r, DP_CNTL, 3);
    mw(r, DST_Y_X, yx(1, 1));
    mw(r, DST_HEIGHT_WIDTH, (2u << 16) | 4);
    for (u32 i = 0; i < 7; i++)
        mw(r, HOST_DATA0 + 4 * i, data[i]);
    mw(r, HOST_DATA_LAST, data[7]);
    rr_flush_idle(r);
    u32 le = 0, swapped = 0;
    for (u32 i = 0; i < 8; i++) {
        u32 got = rr_px(r, &s, 1 + (i & 3), 1 + (i >> 2)), v = data[i];
        le += got == v;
        swapped += got == ((v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24));
    }
    rr_note(r, "the DDX names the bit only: a big-endian host's data; the swap it makes is undocumented");
    rr_check(r, "pixels stored as little-endian data", 0, le);
    rr_info(r, "pixels stored byte-swapped by dwords", swapped);
    mw(r, DP_DATATYPE, rd(r, DP_DATATYPE) & ~HOST_BIG_ENDIAN_EN);
}

static void
scale_3d_fcn(rr *r)
{
    if (!begin(r, "rreg-2d-scale-3d-fcn", "M6 RRG p. 2-118 DP_MIX note: SRC_SOURCE ignored when SCALE_3D_FCN is non-zero"))
        return;
    rr_skip(r, "no R100 register holds SCALE_3D_FCN: the M6 RRG names it only in DP_MIX's note (the Rage 128's "
               "SCALE_3D_CNTL and GMC bit 27 are gone)");
}

/* ---- D40 to D46: ROP3 and DP_CNTL ---- */

static void
rop3_all(rr *r)
{
    if (!begin(r, "rreg-2d-rop3", "M6 RRG p. 2-118 DP_ROP3: bit 4p + 2s + d; DDX radeon_accel.c RADEON_ROP"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 16, 256, 4, 64), d = rr_surface(r, 16, 256, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 50);
    u32      *ref = seed(r, &d, 51);
    const u32 p   = 0xf0f0f0f0u; /* the pattern: half its bits set, a solid brush */
    for (u32 op = 0; op < 256; op++) {
        u32 set[] = { po(r, &s, 0), po(r, &d, 0), p };
        blit(r, GMC_SRC_PO | GMC_DST_PO | GMC_BRUSH(BR_SOLID) | GMC_DST_DT(6) | GMC_SRC_DT(3) | GMC_ROP(op)
                    | GMC_SRC_MEM | GMC_CMP_DIS,
             set, 3, 0, op, 0, op, 16, 1);
    }
    settle(r);
    for (u32 op = 0; op < 256; op++)
        for (u32 x = 0; x < 16; x++)
            ref[op * 16 + x] = rop3(op, p, seedv(x, op, 50), ref[op * 16 + x]);
    rr_compare(r, "row n drawn with ROP3 n", &d, ref, 0);
    u32 first_bad = 0x100;
    for (u32 op = 0; op < 256 && first_bad == 0x100; op++)
        for (u32 x = 0; x < 16; x++)
            if (rr_px(r, &d, x, op) != ref[op * 16 + x]) {
                first_bad = op;
                break;
            }
    rr_check(r, "first ROP3 code off the rule (100h: none)", 0x100, first_bad);
}

static void
blit_dir(rr *r)
{
    if (!begin(r, "rreg-2d-blit-dir", "DDX RADEONCopy; ati-tests rop3.c: direction 0 names the far edge"))
        return;
    rr_surf s = rr_surface(r, 64, 16, 4, 64), d = rr_surface(r, 64, 32, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 52);
    u32 *ref = seed(r, &d, 53);
    mw(r, SRC_PITCH_OFFSET, po(r, &s, 0));
    mw(r, DST_PITCH_OFFSET, po(r, &d, 0));
    for (u32 q = 0; q < 4; q++) {
        u32 xdir = !(q & 1), ydir = !(q & 2), w = 10, h = 6;
        u32 sx = 4 + 2 * q, sy = 1 + q, dx = (q & 1) * 32 + 3, dy = (q >> 1) * 16 + 2;
        mw(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
        mw(r, DP_CNTL, xdir | (ydir << 1));
        mw(r, SRC_Y_X, yx((s32) (xdir ? sx : sx + w - 1), (s32) (ydir ? sy : sy + h - 1)));
        mw(r, DST_Y_X, yx((s32) (xdir ? dx : dx + w - 1), (s32) (ydir ? dy : dy + h - 1)));
        mw(r, DST_HEIGHT_WIDTH, (h << 16) | w);
        for (u32 j = 0; j < h; j++)
            for (u32 i = 0; i < w; i++)
                ref[(dy + j) * d.w + dx + i] = seedv(sx + i, sy + j, 52);
    }
    mw(r, DP_CNTL, 3);
    rr_flush_idle(r);
    rr_compare(r, "copies with DP_CNTL 3, 2, 1, 0", &d, ref, 0);
}

/* What a copy in raster order makes of an overlapping source: each pixel read when its turn comes. */
static void
copy_in_order(u32 *ref, const rr_surf *s, u32 sx, u32 sy, u32 dx, u32 dy, u32 w, u32 h, int xdir, int ydir)
{
    for (u32 jj = 0; jj < h; jj++)
        for (u32 ii = 0; ii < w; ii++) {
            u32 j = ydir ? jj : h - 1 - jj, i = xdir ? ii : w - 1 - ii;
            ref[(dy + j) * s->w + dx + i] = ref[(sy + j) * s->w + sx + i];
        }
}

static void
blit_overlap(rr *r)
{
    if (!begin(r, "rreg-2d-blit-overlap", "ati-tests overlapping-blit fixtures: programmed order, no buffer"))
        return;
    rr_surf x = rr_surface(r, 64, 32, 4, 64);
    eng_init(r, po(r, &x, 0));
    u32 *ref  = seed(r, &x, 54);
    u8  *mask = rr_mask_buffer(x.w * x.h);
    /* rows 0-15: destination right of and below the source, both directions reversed: a clean copy */
    mw(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
    mw(r, DP_CNTL, 0);
    mw(r, SRC_Y_X, yx(2 + 19, 2 + 7));
    mw(r, DST_Y_X, yx(5 + 19, 4 + 7));
    mw(r, DST_HEIGHT_WIDTH, (8u << 16) | 20);
    /* rows 16-31: the same shift left to right and top to bottom: each pixel copies one already written */
    mw(r, DP_GUI_MASTER_CNTL, GMC_COPY(6, 0xcc));
    mw(r, DP_CNTL, 3);
    mw(r, SRC_Y_X, yx(34, 18));
    mw(r, DST_Y_X, yx(37, 20));
    mw(r, DST_HEIGHT_WIDTH, (8u << 16) | 20);
    rr_flush_idle(r);
    mw(r, DP_CNTL, 3);
    copy_in_order(ref, &x, 2, 2, 5, 4, 20, 8, 0, 0);
    copy_in_order(ref, &x, 34, 18, 37, 20, 20, 8, 1, 1);
    for (u32 i = 0; i < x.w * x.h; i++)
        mask[i] = i < 16 * x.w;
    rr_compare(r, "overlap in the right direction", &x, ref, mask);
    for (u32 i = 0; i < x.w * x.h; i++)
        mask[i] = i >= 16 * x.w;
    rr_compare(r, "overlap in the wrong direction, pixel by pixel", &x, ref, mask);
}

static void
packet_overlap(rr *r)
{
    if (!begin(r, "rreg-2d-packet-overlap", "Cat 6.2 trace: packet blits carry no direction; doc open check"))
        return;
    if (!ring(r))
        return;
    rr_surf x = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &x, 0));
    u32 *ref   = seed(r, &x, 55);
    u32  set[] = { po(r, &x, 0), po(r, &x, 0) };
    blit(r, GMC_COPY(6, 0xcc), set, 2, 2, 2, 5, 4, 20, 8);
    settle(r);
    u32 clean = 0, smear = 0;
    copy_in_order(ref, &x, 2, 2, 5, 4, 20, 8, 0, 0); /* the clean copy */
    for (u32 y = 0; y < x.h; y++)
        for (u32 i = 0; i < x.w; i++)
            clean += rr_px(r, &x, i, y) != ref[y * x.w + i];
    seed(r, &x, 55);
    blit(r, GMC_COPY(6, 0xcc), set, 2, 2, 2, 5, 4, 20, 8);
    settle(r);
    copy_in_order(ref, &x, 2, 2, 5, 4, 20, 8, 1, 1); /* raster order */
    for (u32 y = 0; y < x.h; y++)
        for (u32 i = 0; i < x.w; i++)
            smear += rr_px(r, &x, i, y) != ref[y * x.w + i];
    rr_note(r, "open: how BITBLT_MULTI orders an overlapping copy");
    rr_info(r, "pixels off a clean copy", clean);
    rr_info(r, "pixels off a top-down left-to-right copy", smear);
}

static void
dp_cntl_tile(rr *r)
{
    if (!begin(r, "rreg-2d-dp-cntl-tile", "M6 RRG p. 2-117 DP_CNTL [4:3] mirror of DST_TILE; DDX DP_DST_TILE_*"))
        return;
    rr_surf t = rr_surface(r, 128, 16, 4, 512);
    eng_init(r, po(r, &t, 0));
    mw(r, DST_TILE, 3);
    rr_check_mask(r, "DP_CNTL [4:3] after DST_TILE 3", 0x18, 0x18, rd(r, DP_CNTL));
    mw(r, DP_CNTL, 0x0b);
    rr_check_mask(r, "DST_TILE after DP_CNTL [4:3] 1", 3, 1, rd(r, DST_TILE));
    /* a linear DST_PITCH_OFFSET, then DP_CNTL [4:3] 1: the fill is macro tiled and DST_X, DST_Y stay */
    u32 *ref = seed(r, &t, 56);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DST_PITCH_OFFSET, po(r, &t, 0));
    mw(r, DP_CNTL, 0x0b);
    mw(r, DP_BRUSH_FRGD_CLR, 0x00c1c2c3);
    mw(r, DST_Y_X, yx(60, 5));
    mw(r, DST_HEIGHT_WIDTH, (6u << 16) | 10);
    rr_flush_idle(r);
    for (u32 y = 5; y < 11; y++)
        for (u32 x = 60; x < 70; x++)
            ref[macro_at(x * 4, y, 512) >> 2] = 0x00c1c2c3;
    rr_compare(r, "fill through DP_CNTL [4:3] 1, raw memory", &t, ref, 0);
    rr_check_mask(r, "DST_X after the fill", 0x3fff, 60, rd(r, DST_X));
    rr_check_mask(r, "DST_Y after the fill", 0x3fff, 5, rd(r, DST_Y));
    mw(r, DP_CNTL, 3);
}

static void
dp_cntl_r128(rr *r)
{
    if (!begin(r, "rreg-2d-dp-cntl-r128", "R128 RRG DP_CNTL [2] Y_MAJOR, [5] LAST_PEL, [15] POLY_LINE; M6 RRG p. 2-116"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, DP_CNTL, 0x8027);
    u32 v = rd(r, DP_CNTL);
    rr_check_mask(r, "DP_CNTL [1:0] after 8027h", 3, 3, v);
    rr_note(r, "the Rage 128's [2], [5], [15] are unconfirmed on the R100");
    rr_info(r, "DP_CNTL [15], [5], [2] after 8027h", v & 0x8024);
    mw(r, DP_CNTL, 0x0003);
    rr_info(r, "DP_CNTL after 0003h", rd(r, DP_CNTL));
}

static void
dp_cntl_xdir(rr *r)
{
    if (!begin(r, "rreg-2d-dp-cntl-xdir", "M6 RRG p. 2-96 DP_CNTL_XDIR_YDIR_YMAJOR: [31], [15], [2]; DDX"))
        return;
    rr_surf s = rr_surface(r, 16, 4, 4, 64);
    eng_init(r, po(r, &s, 0));
    static const u32 in[5] = { 0x80008004, 0x80000000, 0x00008000, 0x00000004, 0 };
    static const u32 out[5] = { 7, 1, 2, 4, 0 };
    for (u32 i = 0; i < 5; i++) {
        mw(r, DP_CNTL_XDIR_YDIR_YMAJOR, in[i]);
        rr_check_mask(r, "DP_CNTL [2:0] from 16D0h", 7, out[i], rd(r, DP_CNTL));
    }
    mw(r, DP_CNTL, 3);
}

/* ---- D47 to D58: datatypes ---- */

/* A destination datatype's fill (PAINT_MULTI, solid brush), copy (BITBLT_MULTI from a surface of the same format) and
   XOR (ROP 5Ah) at b bytes a pixel, on byte surfaces. With yuv the fill and XOR bytes are left open (the 4:2:2 byte
   order is the model's) and only their extent is checked. */
static void
dt_run(rr *r, u32 dt, u32 b, int yuv)
{
    const u32 W = 40, H = 8, fg = 0xa1b2c3d4u, xr = 0x5a3cc3a5u;
    rr_surf   d = rr_surface(r, W * b, H, 1, 64), s = rr_surface(r, W * b, H, 1, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 60 + dt);
    u32 *ref  = seed(r, &d, 80 + dt);
    u8  *mask = rr_mask_buffer(d.w * d.h);
    memset(mask, 1, d.w * d.h);
    u32 fill[] = { po(r, &d, 0), fg }, copy[] = { po(r, &s, 0), po(r, &d, 0) }, xor[] = { po(r, &d, 0), xr };
    paint(r, GMC_FILL(dt, 0xf0), fill, 2, 2, 1, 9, 3);
    blit(r, GMC_COPY(dt, 0xcc), copy, 2, 2, 0, 14, 2, 10, 4);
    if (!yuv)
        paint(r, GMC_FILL(dt, 0x5a), xor, 2, 28, 0, 9, 7);
    settle(r);
    for (u32 y = 1; y < 4; y++)
        for (u32 x = 2; x < 11; x++) {
            if (yuv)
                for (u32 k = 0; k < b; k++)
                    mask[y * d.w + x * b + k] = 0;
            else
                ref_bpx(ref, &d, b, x, y, fg);
        }
    for (u32 j = 0; j < 4; j++)
        for (u32 i = 0; i < 10; i++)
            ref_bpx(ref, &d, b, 14 + i, 2 + j, seed_bpx(2 + i, j, b, 60 + dt));
    if (!yuv)
        for (u32 y = 0; y < 7; y++)
            for (u32 x = 28; x < 37; x++)
                ref_bpx(ref, &d, b, x, y, ref_bget(ref, &d, b, x, y) ^ xr);
    rr_compare(r, yuv ? "fill extent and copy" : "fill, copy and XOR", &d, ref, mask);
    if (yuv) {
        rr_note(r, "the 4:2:2 byte order a fill makes is open (model: its own)");
        rr_info(r, "fill's first two pixels", vrd32(r, d.off + d.pitch + 2 * b));
    }
}

static void
dt_case(rr *r, const char *id, const char *source, u32 dt, u32 b, int yuv)
{
    if (!begin(r, id, source))
        return;
    if (!ring(r))
        return;
    dt_run(r, dt, b, yuv);
}

static void
datatypes(rr *r)
{
    dt_case(r, "rreg-2d-dt-ci8", "M6 RRG p. 2-117 datatype 2: 8 bpp pseudocolour", 2, 1, 0);
    dt_case(r, "rreg-2d-dt-1555", "M6 RRG p. 2-117 datatype 3: 16 bpp ARGB1555", 3, 2, 0);
    dt_case(r, "rreg-2d-dt-565", "M6 RRG p. 2-117 datatype 4: 16 bpp RGB565", 4, 2, 0);
    dt_case(r, "rreg-2d-dt-888", "DDX radeon_accel.c datatype 5 at 24 bpp: 3-byte pixels, colours [23:0]", 5, 3, 0);
    dt_case(r, "rreg-2d-dt-8888", "M6 RRG p. 2-117 datatype 6: 32 bpp ARGB8888", 6, 4, 0);
    dt_case(r, "rreg-2d-dt-332", "DDX radeon_reg.h datatype 7: RGB332, a byte", 7, 1, 0);
    dt_case(r, "rreg-2d-dt-y8", "DDX radeon_reg.h datatype 8: Y8, a byte", 8, 1, 0);
    dt_case(r, "rreg-2d-dt-vyuy", "DDX radeon_reg.h datatype 11: VYUY 4:2:2, 2 bytes a pixel", 11, 2, 1);
    dt_case(r, "rreg-2d-dt-yvyu", "DDX radeon_reg.h datatype 12: YVYU 4:2:2, 2 bytes a pixel", 12, 2, 1);
    dt_case(r, "rreg-2d-dt-ayuv", "DDX radeon_reg.h datatype 14: AYUV 4:4:4, 4 bytes a pixel", 14, 4, 0);
    dt_case(r, "rreg-2d-dt-4444", "DDX radeon_reg.h datatype 15: ARGB4444, 2 bytes a pixel", 15, 2, 0);
}

static void
dt_reserved(rr *r)
{
    if (!begin(r, "rreg-2d-dt-reserved", "M6 RRG p. 2-117 datatypes 0, 1 reserved; DDX 9 RGB8, 10 CI16; 13 unnamed"))
        return;
    if (!ring(r))
        return;
    static const u32 dts[5] = { 0, 1, 9, 10, 13 };
    rr_note(r, "open except datatype 9 (DDX RGB8, a byte): bytes written in a 9-pixel row of a fill");
    for (u32 n = 0; n < 5; n++) {
        rr_surf d = rr_surface(r, 160, 4, 1, 64);
        eng_init(r, po(r, &d, 0));
        u32 *ref = seed(r, &d, 100 + n);
        u32  set[] = { po(r, &d, 0), 0xa1b2c3d4u };
        paint(r, GMC_FILL(dts[n], 0xf0), set, 2, 2, 1, 9, 2);
        settle(r);
        u32 changed = 0;
        for (u32 x = 0; x < d.w; x++)
            changed += rr_px(r, &d, x, 1) != ref[d.w + x];
        if (dts[n] == 9) {
            ref_rect(ref, &d, 2, 1, 9, 2, 0xd4);
            rr_compare(r, "datatype 9 as one byte a pixel", &d, ref, 0);
        } else
            rr_info(r, n == 0 ? "datatype 0" : n == 1 ? "datatype 1" : n == 3 ? "datatype 10" : "datatype 13", changed);
    }
}

/* ---- D59 to D67: sources ---- */

/* HOSTDATA_BLT as the DDX's CP colour expansion (radeon_accelfuncs.c RADEONCPScanlinePacket): GMC, DST_PITCH_OFFSET,
   SC_TOP_LEFT, SC_BOTTOM_RIGHT, the colours, y << 16 | x, h << 16 | w, the dword count, the data. */
static void
hostdata(rr *r, u32 gmc, u32 dpo, u32 x, u32 y, u32 w, u32 h, u32 clip_w, u32 fg, u32 bg, const u32 *data, u32 n)
{
    u32 b[96], k = 0;
    b[k++] = gmc;
    b[k++] = dpo;
    b[k++] = yx((s32) x, (s32) y);
    b[k++] = yx((s32) (x + clip_w), (s32) (y + h));
    b[k++] = fg;
    b[k++] = bg;
    b[k++] = (y << 16) | x;
    b[k++] = (h << 16) | w;
    b[k++] = n;
    for (u32 i = 0; i < n; i++)
        b[k++] = data[i];
    rr_pkt3(r, OP_HOSTDATA_BLT, k, b);
}

/* Mono host data, 32 pixels a row (one dword, bytes in address order), 27 inside the scissor; 0 bits to the
   background (source datatype 0) or left (1). */
static void
mono_source(rr *r, const char *what, u32 srcdt, int lsb, u32 seedn)
{
    static const u32 rows[6] = { 0x8040201f, 0x01020304, 0xf00fa55a, 0x00ff00ff, 0x80000001, 0x7e3c1800 };
    const u32        fg = 0x00e1e2e3, bg = 0x00141516, x0 = 3, y0 = 2;
    rr_surf          s   = rr_surface(r, 40, 10, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, seedn);
    u32  gmc = GMC_DST_PO | GMC_DST_CLIP | GMC_BRUSH(BR_NONE) | GMC_DST_DT(6) | GMC_SRC_DT(srcdt)
            | (lsb ? GMC_BYTE_LSB : 0) | GMC_ROP(0xcc) | GMC_SRC_HOST | GMC_CMP_DIS;
    hostdata(r, gmc, po(r, &s, 0), x0, y0, 32, 6, 27, fg, bg, rows, 6);
    settle(r);
    for (u32 j = 0; j < 6; j++)
        for (u32 i = 0; i < 27; i++) {
            u32 bit = mono_bit((rows[j] >> (8 * (i >> 3))) & 0xff, i, lsb);
            if (bit || srcdt == 0)
                ref[(y0 + j) * s.w + x0 + i] = bit ? fg : bg;
        }
    rr_compare(r, what, &s, ref, 0);
    rr_check_mask(r, "DP_DATATYPE BYTE_PIX_ORDER from the GMC", BYTE_PIX_ORDER, lsb ? BYTE_PIX_ORDER : 0,
                  rd(r, DP_DATATYPE));
}

static void
src_mono_fgbg(rr *r)
{
    if (!begin(r, "rreg-2d-src-mono-fgbg", "M6 RRG pp. 2-114, 2-117 source datatype 0; DDX RADEONCPScanlinePacket"))
        return;
    if (ring(r))
        mono_source(r, "mono host data, 1 bits foreground, 0 bits background", 0, 1, 110);
}

static void
src_mono_leave(rr *r)
{
    if (!begin(r, "rreg-2d-src-mono-leave", "M6 RRG p. 2-117 source datatype 1: 0 bits leave the destination"))
        return;
    if (ring(r))
        mono_source(r, "mono host data, 0 bits left", 1, 1, 111);
}

static void
byte_pix_order(rr *r)
{
    if (!begin(r, "rreg-2d-byte-pix-order", "M6 RRG pp. 2-94, 2-117 BYTE_PIX_ORDER: 0 MSBit first, 1 LSBit first"))
        return;
    if (!ring(r))
        return;
    mono_source(r, "GMC [14] clear: leftmost pixel in bit 7", 0, 0, 112);
    mono_source(r, "GMC [14] set: leftmost pixel in bit 0", 0, 1, 113);
}

static void
src_color(rr *r)
{
    if (!begin(r, "rreg-2d-src-color", "M6 RRG p. 2-117 source datatype 3: colour in the destination format"))
        return;
    if (!ring(r))
        return;
    /* from memory, 16 bpp */
    rr_surf s = rr_surface(r, 32, 8, 2, 64), d = rr_surface(r, 32, 8, 2, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 114);
    u32 *ref   = seed(r, &d, 115);
    u32  set[] = { po(r, &s, 0), po(r, &d, 0) };
    blit(r, GMC_COPY(4, 0xcc), set, 2, 3, 1, 6, 2, 17, 5);
    settle(r);
    for (u32 j = 0; j < 5; j++)
        for (u32 i = 0; i < 17; i++)
            ref[(2 + j) * d.w + 6 + i] = seedv(3 + i, 1 + j, 114) & 0xffff;
    rr_compare(r, "16 bpp colour source from memory", &d, ref, 0);
    /* host data, 32 bpp: W pixels a row back to back */
    rr_surf h = rr_surface(r, 16, 8, 4, 64);
    eng_init(r, po(r, &h, 0));
    ref = seed(r, &h, 116);
    u32 data[15];
    for (u32 i = 0; i < 15; i++)
        data[i] = seedv(i, 0, 117);
    hostdata(r, GMC_DST_PO | GMC_DST_CLIP | GMC_BRUSH(BR_NONE) | GMC_DST_DT(6) | GMC_SRC_DT(3) | GMC_ROP(0xcc)
                    | GMC_SRC_HOST | GMC_CMP_DIS,
             po(r, &h, 0), 2, 1, 5, 3, 5, 0, 0, data, 15);
    settle(r);
    for (u32 i = 0; i < 15; i++)
        ref[(1 + i / 5) * h.w + 2 + i % 5] = data[i];
    rr_compare(r, "32 bpp colour host data", &h, ref, 0);
}

static u32
clut_entry(u32 i)
{
    return (mix(i + 777) & 0xffffff00u) | ((i * 7 + 13) & 0xff); /* the low byte never equals the index */
}

/* LOAD_PALETTE (2Ch) with 256 entries, as the XP in-box driver (doc "Palettized texture upload"). */
static void
load_clut(rr *r)
{
    static u32 body[257];
    body[0] = 2;
    for (u32 i = 0; i < 256; i++)
        body[1 + i] = clut_entry(i);
    rr_pkt3(r, OP_LOAD_PALETTE, 257, body);
}

/* An 8 bpp index source through the CLUT onto a destination of b bytes a pixel (GMC 5ACC14F3h's form). */
static void
clut_copy(rr *r, const char *what, u32 b)
{
    rr_surf s = rr_surface(r, 32, 8, 1, 64), d = rr_surface(r, 32, 8, b, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 120 + b);
    u32 *ref = seed(r, &d, 124 + b);
    load_clut(r);
    u32 set[] = { po(r, &s, 0), po(r, &d, 0) };
    blit(r, GMC_SRC_PO | GMC_DST_PO | GMC_BRUSH(BR_NONE) | GMC_DST_DT(dt_of(b)) | GMC_SRC_DT(1) | GMC_SRC_DT2
                | GMC_ROP(0xcc) | GMC_SRC_MEM | GMC_CMP_DIS | GMC_WRM_DIS,
         set, 2, 1, 1, 4, 2, 20, 5);
    settle(r);
    for (u32 j = 0; j < 5; j++)
        for (u32 i = 0; i < 20; i++)
            ref[(2 + j) * d.w + 4 + i] = clut_entry(seedv(1 + i, 1 + j, 120 + b) & 0xff) & pxmask(b);
    rr_compare(r, what, &d, ref, 0);
}

static void
src_clut(rr *r)
{
    if (!begin(r, "rreg-2d-src-clut", "M6 RRG p. 2-117 source datatype 5; XP in-box trace (GMC 5CCC14F2h, LOAD_PALETTE)"))
        return;
    if (ring(r))
        clut_copy(r, "8 bpp indices through the CLUT onto 16 bpp", 2);
}

static void
src_clut_8bpp(rr *r)
{
    if (!begin(r, "rreg-2d-src-clut-8bpp", "M6 RRG p. 2-117 source datatype 5 onto an 8 bpp destination"))
        return;
    if (ring(r))
        clut_copy(r, "8 bpp indices through the CLUT onto 8 bpp", 1);
}

/* Source datatypes 6 and 7 from memory onto 32 bpp: the M6 RRG lists them as sources (32 bpp through the CLUT; an
   Obuffer of 64 bits in, 32 out) without the conversion, so the check is that the copy draws; the candidates are
   logged. */
static void
odd_source(rr *r, u32 srcdt)
{
    const u32 w = 12, h = 4, in_b = srcdt == 7 ? 8 : 4;
    rr_surf   s = rr_surface(r, 16 * in_b / 4, 8, 4, 64), d = rr_surface(r, 16, 8, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 130 + srcdt);
    rr_clear(r, &d, 0xdeadbeef);
    if (srcdt == 6)
        load_clut(r);
    u32 set[] = { po(r, &s, 0), po(r, &d, 0) };
    blit(r, GMC_SRC_PO | GMC_DST_PO | GMC_BRUSH(BR_NONE) | GMC_DST_DT(6) | GMC_SRC_DT(srcdt & 3) | GMC_SRC_DT2
                | GMC_ROP(0xcc) | GMC_SRC_MEM | GMC_CMP_DIS | GMC_WRM_DIS,
         set, 2, 0, 0, 2, 2, w, h);
    settle(r);
    u32 drawn = 0, cand = 0;
    for (u32 j = 0; j < h; j++)
        for (u32 i = 0; i < w; i++) {
            u32 got = rr_px(r, &d, 2 + i, 2 + j), want;
            drawn += got != 0xdeadbeef;
            if (srcdt == 6) {
                u32 v = rr_px(r, &s, i, j);
                want  = 0;
                for (u32 k = 0; k < 4; k++)
                    want |= clut_entry((v >> (8 * k)) & 0xff) & (0xffu << (8 * k));
            } else {
                u32 lo = rr_px(r, &s, 2 * i, j), hi = rr_px(r, &s, 2 * i + 1, j);
                want   = ((lo >> 8) & 0xff) | ((lo >> 16) & 0xff00) | ((hi << 8) & 0xff0000) | (hi & 0xff000000);
            }
            cand += got == want;
        }
    rr_check(r, "pixels of the copy drawn", w * h, drawn);
    rr_note(r, srcdt == 6 ? "candidate: each byte through the CLUT entry's same byte (a gamma ramp)"
                          : "candidate: the high byte of each 16-bit channel");
    rr_info(r, "pixels matching the candidate", cand);
}

static void
src_clut32(rr *r)
{
    if (!begin(r, "rreg-2d-src-clut32", "M6 RRG p. 2-117 source datatype 6: 32 bpp, use the CLUT to translate"))
        return;
    if (ring(r))
        odd_source(r, 6);
}

static void
src_obuffer(rr *r)
{
    if (!begin(r, "rreg-2d-src-obuffer", "M6 RRG p. 2-117 source datatype 7: Obuffer, 64 bits in, 32 bits out"))
        return;
    if (ring(r))
        odd_source(r, 7);
}

static void
src_reserved(rr *r)
{
    if (!begin(r, "rreg-2d-src-reserved", "M6 RRG p. 2-117 source datatypes 2 and 4: reserved"))
        return;
    if (!ring(r))
        return;
    rr_note(r, "open: reserved; pixels of a 12 x 4 copy changed");
    for (u32 n = 0; n < 2; n++) {
        rr_surf s = rr_surface(r, 16, 8, 4, 64), d = rr_surface(r, 16, 8, 4, 64);
        eng_init(r, po(r, &d, 0));
        seed_only(r, &s, 140 + n);
        seed_only(r, &d, 142 + n);
        u32 set[] = { po(r, &s, 0), po(r, &d, 0) };
        u32 sdt   = n == 0 ? GMC_SRC_DT(2) : GMC_SRC_DT2;
        blit(r, GMC_SRC_PO | GMC_DST_PO | GMC_BRUSH(BR_NONE) | GMC_DST_DT(6) | sdt | GMC_ROP(0xcc) | GMC_SRC_MEM
                    | GMC_CMP_DIS,
             set, 2, 0, 0, 2, 2, 12, 4);
        settle(r);
        u32 changed = 0;
        for (u32 y = 0; y < d.h; y++)
            for (u32 x = 0; x < d.w; x++)
                changed += rr_px(r, &d, x, y) != seedv(x, y, 142 + n);
        rr_info(r, n == 0 ? "source datatype 2" : "source datatype 4", changed);
    }
}

/* ---- D68 to D80: brushes ---- */

static const u32 pat8[2] = { 0x47833f01, 0x10a5c38e }; /* rows 01h 3Fh 83h 47h 8Eh C3h A5h 10h */

/* PAINT_MULTI of a mono brush onto a seeded 32 bpp surface: the packet carries [BKGD] (even types), FRGD and the
   pattern dwords (doc "Brushes"; R128 SDK Table F-2). */
static void
mono_brush(rr *r, const char *what, u32 type, const u32 *data, u32 n, pat_fn pat, int lsb, u32 seedn)
{
    const u32 fg = 0x00e04a1f, bg = 0x003377cc, x0 = 3, y0 = 2, w = 45, h = 35;
    rr_surf   s  = rr_surface(r, 64, 40, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, seedn);
    u32  set[40], k = 0;
    set[k++] = po(r, &s, 0);
    if (!(type & 1))
        set[k++] = bg;
    set[k++] = fg;
    for (u32 i = 0; i < n; i++)
        set[k++] = data[i];
    paint(r, GMC_PAINT(6, 0xf0, type) | (lsb ? GMC_BYTE_LSB : 0), set, k, x0, y0, w, h);
    settle(r);
    for (u32 y = y0; y < y0 + h; y++)
        for (u32 x = x0; x < x0 + w; x++) {
            u32 bit = pat(data, x, y, lsb);
            if (bit || !(type & 1))
                ref[y * s.w + x] = bit ? fg : bg;
        }
    rr_compare(r, what, &s, ref, 0);
}

static void
brush_0(rr *r)
{
    if (!begin(r, "rreg-2d-brush-0", "M6 RRG pp. 2-94, 2-95 brush 0: 8x8 mono fg/bg; DDX RADEONSetupForMono8x8PatternFill"))
        return;
    if (ring(r))
        mono_brush(r, "8x8 mono, BKGD, FRGD, BRUSH_DATA0-1", BR_8X8, pat8, 2, pat8x8, 0, 150);
}

static void
brush_1(rr *r)
{
    if (!begin(r, "rreg-2d-brush-1", "M6 RRG p. 2-94 brush 1: 8x8 mono fg, 0 bits leave"))
        return;
    if (ring(r))
        mono_brush(r, "8x8 mono, 0 bits left", BR_8X8_LA, pat8, 2, pat8x8, 0, 151);
}

static void
brush_8x1(rr *r)
{
    if (!begin(r, "rreg-2d-brush-8x1", "R128 SDK Table F-2 brushes 2, 3: 8x1 mono, one dword; M6 RRG: reserved"))
        return;
    if (!ring(r))
        return;
    rr_note(r, "the M6 RRG marks brushes 2-5 reserved; the layout is the Rage 128 SDK's");
    static const u32 d[1] = { 0x5a5a5a2d };
    mono_brush(r, "brush 2, 8x1 fg/bg", BR_8X1, d, 1, pat8x1, 0, 152);
    mono_brush(r, "brush 3, 8x1 fg/leave", BR_8X1_LA, d, 1, pat8x1, 0, 153);
}

/* A 1x8 mono brush: one bit a row; which bit of the dword is the Rage 128 SDK's open detail. Checked: every row of
   the rectangle one colour, period 8, as many foreground rows as bits set in the pattern byte. */
static void
brush_1x8_run(rr *r, u32 type, u32 seedn)
{
    const u32 fg = 0x00e04a1f, bg = 0x003377cc, byte = 0x2d, x0 = 3, y0 = 2, w = 20, h = 16;
    rr_surf   s  = rr_surface(r, 32, 20, 4, 64);
    eng_init(r, po(r, &s, 0));
    seed_only(r, &s, seedn);
    u32 set[4], k = 0, data = byte * 0x01010101u;
    set[k++] = po(r, &s, 0);
    if (!(type & 1))
        set[k++] = bg;
    set[k++] = fg;
    set[k++] = data;
    paint(r, GMC_PAINT(6, 0xf0, type), set, k, x0, y0, w, h);
    settle(r);
    u32 uneven = 0, fg_rows = 0, period = 0, msb = 0, lsb = 0;
    for (u32 j = 0; j < h; j++) {
        u32 y = y0 + j, first = rr_px(r, &s, x0, y), is_fg = first == fg;
        for (u32 i = 0; i < w; i++) {
            u32 want = is_fg ? fg : (type & 1) ? seedv(x0 + i, y, seedn) : bg;
            uneven += rr_px(r, &s, x0 + i, y) != want;
        }
        if (j < 8)
            fg_rows += is_fg;
        if (j + 8 < h)
            period += is_fg != (rr_px(r, &s, x0, y + 8) == fg);
        msb += is_fg == mono_bit(byte, y, 0);
        lsb += is_fg == mono_bit(byte, y, 1);
    }
    rr_check(r, "pixels off their row's colour", 0, uneven);
    rr_check(r, "rows whose fg-ness differs from the row 8 below", 0, period);
    rr_check(r, "foreground rows in 8", 4, fg_rows);
    rr_info(r, "rows matching bit 7 - (y mod 8)", msb);
    rr_info(r, "rows matching bit y mod 8", lsb);
}

static void
brush_1x8(rr *r)
{
    if (!begin(r, "rreg-2d-brush-1x8", "R128 SDK Table F-2 brushes 4, 5: 1x8 mono, one dword; M6 RRG: reserved"))
        return;
    if (!ring(r))
        return;
    rr_note(r, "the M6 RRG marks brushes 2-5 reserved; the bit a row takes is not documented");
    brush_1x8_run(r, BR_1X8, 154);
    brush_1x8_run(r, BR_1X8_LA, 155);
}

static void
brush_32x1(rr *r)
{
    if (!begin(r, "rreg-2d-brush-32x1", "M6 RRG p. 2-94 brushes 6, 7: 32x1 mono for lines"))
        return;
    if (!ring(r))
        return;
    static const u32 d[1] = { 0x0ff0a53c };
    mono_brush(r, "brush 6, 32x1 fg/bg", BR_32X1, d, 1, pat32x1, 0, 156);
    mono_brush(r, "brush 7, 32x1 fg/leave", BR_32X1_LA, d, 1, pat32x1, 0, 157);
}

static void
brush_32x32(rr *r)
{
    if (!begin(r, "rreg-2d-brush-32x32", "R128 SDK Table F-2 brushes 8, 9: 32x32 mono, 32 dwords; M6 RRG: reserved"))
        return;
    if (!ring(r))
        return;
    rr_note(r, "the M6 RRG marks brushes 8, 9 reserved; the layout is the Rage 128 SDK's");
    u32 d[32];
    for (u32 i = 0; i < 32; i++)
        d[i] = seedv(i, 0, 158);
    mono_brush(r, "brush 8, 32x32 fg/bg", BR_32X32, d, 32, pat32x32, 0, 159);
    mono_brush(r, "brush 9, 32x32 fg/leave", BR_32X32_LA, d, 32, pat32x32, 0, 160);
}

/* A colour brush on a byte surface: 10 is 8x8 (pattern pixel y * 8 + x), 11 8x1 (x), 12 1x8 (y). Its pixels are
   packed in the packet, b bytes each, except 24 bpp, one pixel in the low 3 bytes of each dword (doc "Brushes";
   R128 SDK Table F-2). */
static void
color_brush(rr *r, const char *what, u32 type, u32 b, u32 seedn)
{
    const u32 W = 40, H = 20, x0 = 3, y0 = 2, w = 30, h = 15, n = type == BR_8X8_COLOR ? 64 : 8;
    rr_surf   s = rr_surface(r, W * b, H, 1, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, seedn);
    u32  pv[64], set[80], k = 0;
    for (u32 i = 0; i < n; i++)
        pv[i] = seedv(i, 1, seedn) & pxmask(b);
    set[k++] = po(r, &s, 0);
    if (b == 3)
        for (u32 i = 0; i < n; i++)
            set[k++] = pv[i];
    else
        for (u32 i = 0; i < n * b / 4; i++) {
            u32 v = 0;
            for (u32 p = 0; p < 4 / b; p++)
                v |= pv[i * (4 / b) + p] << (8 * b * p);
            set[k++] = v;
        }
    paint(r, GMC_PAINT(dt_of(b), 0xf0, type), set, k, x0, y0, w, h);
    settle(r);
    for (u32 y = y0; y < y0 + h; y++)
        for (u32 x = x0; x < x0 + w; x++) {
            u32 i = type == BR_8X8_COLOR ? ((y & 7) << 3) | (x & 7) : type == BR_8X1_COLOR ? x & 7 : y & 7;
            ref_bpx(ref, &s, b, x, y, pv[i]);
        }
    rr_compare(r, what, &s, ref, 0);
}

static void
brush_8x8_color(rr *r)
{
    if (!begin(r, "rreg-2d-brush-8x8-color", "M6 RRG p. 2-94 brush 10: 8x8 colour, destination format"))
        return;
    if (!ring(r))
        return;
    color_brush(r, "32 bpp, 64 dwords", BR_8X8_COLOR, 4, 161);
    color_brush(r, "16 bpp, 32 dwords", BR_8X8_COLOR, 2, 162);
    color_brush(r, "8 bpp, 16 dwords", BR_8X8_COLOR, 1, 163);
    color_brush(r, "24 bpp, a pixel a dword", BR_8X8_COLOR, 3, 164);
}

static void
brush_color_line(rr *r)
{
    if (!begin(r, "rreg-2d-brush-color-line", "R128 SDK Table F-2 brushes 11, 12: 8x1, 1x8 colour; M6 RRG: reserved"))
        return;
    if (!ring(r))
        return;
    rr_note(r, "the M6 RRG marks brushes 11, 12 reserved; the layout is the Rage 128 SDK's");
    color_brush(r, "brush 11, 8x1 at 32 bpp", BR_8X1_COLOR, 4, 165);
    color_brush(r, "brush 12, 1x8 at 32 bpp", BR_1X8_COLOR, 4, 166);
    color_brush(r, "brush 11, 8x1 at 16 bpp", BR_8X1_COLOR, 2, 167);
    color_brush(r, "brush 12, 1x8 at 16 bpp", BR_1X8_COLOR, 2, 168);
}

static void
brush_solid(rr *r)
{
    if (!begin(r, "rreg-2d-brush-solid", "M6 RRG p. 2-94 brush 13: solid, DP_BRUSH_FRGD_CLR"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref   = seed(r, &s, 169);
    u32  set[] = { po(r, &s, 0), 0x00cafe42u };
    paint(r, GMC_FILL(6, 0xf0), set, 2, 5, 3, 21, 9);
    settle(r);
    rr_check(r, "DP_BRUSH_FRGD_CLR from the packet", 0x00cafe42, rd(r, DP_BRUSH_FRGD_CLR));
    ref_rect(ref, &s, 5, 3, 21, 9, 0x00cafe42);
    rr_compare(r, "solid brush", &s, ref, 0);
}

static void
brush_14(rr *r)
{
    if (!begin(r, "rreg-2d-brush-14", "M6 RRG p. 2-94 brush 14: solid colour for lines (use frgd); no packet brush data"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &s, 0));
    u32 *ref = seed(r, &s, 170);
    u32  gmc = GMC_PAINT(6, 0xf0, BR_SOLID_LN);
    mmio_fill(r, gmc, 0x00141414, 2, 1, 12, 4);
    rr_flush_idle(r);
    t0(r, DP_BRUSH_FRGD_CLR, 0x00151515);
    u32 set[] = { po(r, &s, 0) };
    paint(r, gmc, set, 1, 2, 8, 12, 4);
    settle(r);
    ref_rect(ref, &s, 2, 1, 12, 4, 0x00141414);
    ref_rect(ref, &s, 2, 8, 12, 4, 0x00151515);
    u8 *mask = rr_mask_buffer(s.w * s.h);
    for (u32 i = 0; i < s.w * s.h; i++)
        mask[i] = i < 6 * s.w;
    rr_compare(r, "register fill with brush 14", &s, ref, mask);
    for (u32 i = 0; i < s.w * s.h; i++)
        mask[i] = i >= 6 * s.w;
    rr_compare(r, "PAINT_MULTI with brush 14", &s, ref, mask);
}

static void
brush_15(rr *r)
{
    if (!begin(r, "rreg-2d-brush-15", "M6 RRG p. 2-94 brush 15: solid colour (use frgd); DDX BRUSH_NONE"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 8, 4, 64);
    eng_init(r, po(r, &s, 0));
    seed_only(r, &s, 171);
    t0(r, DP_BRUSH_FRGD_CLR, 0x00f1f1f1);
    u32 set[] = { po(r, &s, 0) };
    paint(r, GMC_PAINT(6, 0xf0, BR_NONE), set, 1, 2, 1, 12, 4);
    settle(r);
    u32 frgd = 0, left = 0;
    for (u32 y = 1; y < 5; y++)
        for (u32 x = 2; x < 14; x++) {
            u32 got = rr_px(r, &s, x, y);
            frgd += got == 0x00f1f1f1;
            left += got == seedv(x, y, 171);
        }
    rr_note(r, "open: the M6 RRG says solid foreground, the DDX names it BRUSH_NONE; PATCOPY over 48 pixels");
    rr_info(r, "pixels set to DP_BRUSH_FRGD_CLR", frgd);
    rr_info(r, "pixels left as they were", left);
}

static void
brush_bit_order(rr *r)
{
    if (!begin(r, "rreg-2d-brush-bit-order", "doc Brushes: bit 7 leftmost unless BYTE_PIX_ORDER (M6 RRG p. 2-117)"))
        return;
    if (!ring(r))
        return;
    rr_note(r, "xf86-video-ati 6.13.1 flags R100/RV100 8x8 patterns LSB-first with GMC [14] clear "
               "(RADEON accelfuncs Mono8x8PatternFillFlags, before RV200): a conflict with the doc's rule");
    mono_brush(r, "8x8 mono, GMC [14] clear", BR_8X8, pat8, 2, pat8x8, 0, 172);
    mono_brush(r, "8x8 mono, GMC [14] set", BR_8X8, pat8, 2, pat8x8, 1, 173);
}

/* The (bx, by) for which bits (w x h at (x0, y0); 2 = neither colour) show the 8x8 pattern read at
   ((x + bx) & 7, (y + by) & 7): bx | by << 8, or FFFFFFFFh. */
static u32
find_shift(const u8 *bits, u32 x0, u32 y0, u32 w, u32 h)
{
    for (u32 by = 0; by < 8; by++)
        for (u32 bx = 0; bx < 8; bx++) {
            int ok = 1;
            for (u32 j = 0; j < h && ok; j++)
                for (u32 i = 0; i < w && ok; i++)
                    ok = bits[j * w + i] == pat8x8(pat8, x0 + i + bx, y0 + j + by, 0);
            if (ok)
                return bx | (by << 8);
        }
    return 0xffffffffu;
}

static void
gmc_ld_brush_yx(rr *r)
{
    if (!begin(r, "rreg-2d-gmc-ld-brush-yx", "DDX radeon_reg.h GMC_LD_BRUSH_Y_X; R128 SDK Table F-1 ordinal 6"))
        return;
    if (!ring(r))
        return;
    const u32 fg = 0x00ff00ff, bg = 0x0000ff00;
    rr_surf   s = rr_surface(r, 32, 16, 4, 64), d = rr_surface(r, 32, 24, 4, 64);
    eng_init(r, po(r, &d, 0));
    seed_only(r, &s, 174);
    u32 *ref = seed(r, &d, 175);
    u32  gmc = GMC_SRC_PO | GMC_DST_PO | GMC_BRUSH(BR_8X8) | GMC_DST_DT(6) | GMC_SRC_DT(3) | GMC_ROP(0x3c)
            | GMC_SRC_MEM | GMC_CMP_DIS | GMC_LD_BRUSH_YX;
    /* P xor S: BRUSH_Y_X 0 from the packet, then 0305h */
    u32 set0[] = { po(r, &s, 0), po(r, &d, 0), bg, fg, pat8[0], pat8[1], 0 };
    blit(r, gmc, set0, 7, 1, 1, 2, 1, 20, 9);
    u32 set1[] = { po(r, &s, 0), po(r, &d, 0), bg, fg, pat8[0], pat8[1], 0x0305 };
    blit(r, gmc, set1, 7, 1, 1, 2, 13, 20, 9);
    settle(r);
    rr_check_mask(r, "BRUSH_Y_X from the packet", 0x0707, 0x0305, rd(r, BRUSH_Y_X));
    u8 *mask = rr_mask_buffer(d.w * d.h);
    for (u32 j = 0; j < 9; j++)
        for (u32 i = 0; i < 20; i++)
            ref[(1 + j) * d.w + 2 + i] = (pat8x8(pat8, 2 + i, 1 + j, 0) ? fg : bg) ^ seedv(1 + i, 1 + j, 174);
    for (u32 i = 0; i < d.w * d.h; i++)
        mask[i] = i < 12 * d.w;
    rr_compare(r, "P xor S with BRUSH_Y_X 0 from the packet", &d, ref, mask);
    /* the second: some 8x8 shift of the pattern */
    u8 bits[180];
    for (u32 j = 0; j < 9; j++)
        for (u32 i = 0; i < 20; i++) {
            u32 p     = rr_px(r, &d, 2 + i, 13 + j) ^ seedv(1 + i, 1 + j, 174);
            bits[j * 20 + i] = p == fg ? 1 : p == bg ? 0 : 2;
        }
    u32 shift = find_shift(bits, 2, 13, 20, 9);
    rr_check(r, "BRUSH_Y_X 0305h draws a shifted pattern (FFFFFFFFh: none)", 1, shift != 0xffffffffu);
    rr_info(r, "pattern shift found, bx | by << 8 (0305h: added; 0503h: subtracted)", shift);
}

static void
brush_yx(rr *r)
{
    if (!begin(r, "rreg-2d-brush-yx", "M6 RRG p. 2-95 BRUSH_Y_X [2:0], [10:8]; R128 SDK [4:0], [12:8], [20:16]; DDX"))
        return;
    if (!ring(r))
        return;
    rr_surf s = rr_surface(r, 32, 16, 4, 64);
    eng_init(r, po(r, &s, 0));
    mw(r, BRUSH_Y_X, 0x001f1f1f);
    u32 v = rd(r, BRUSH_Y_X);
    rr_check_mask(r, "BRUSH_Y_X [10:8], [2:0] after 001F1F1Fh", 0x0707, 0x0707, v);
    rr_note(r, "the R128 SDK's [4:0], [12:8], [20:16] are unconfirmed on the R100");
    rr_info(r, "BRUSH_Y_X after 001F1F1Fh", v);
    /* the origin: BRUSH_Y_X 0305h, then an 8x8 fill */
    const u32 fg = 0x00ff00ff, bg = 0x0000ff00;
    seed_only(r, &s, 176);
    t0(r, BRUSH_Y_X, 0x0305);
    u32 set[] = { po(r, &s, 0), bg, fg, pat8[0], pat8[1] };
    paint(r, GMC_PAINT(6, 0xf0, BR_8X8), set, 5, 4, 3, 16, 10);
    t0(r, BRUSH_Y_X, 0);
    settle(r);
    u8 bits[160];
    for (u32 j = 0; j < 10; j++)
        for (u32 i = 0; i < 16; i++) {
            u32 p             = rr_px(r, &s, 4 + i, 3 + j);
            bits[j * 16 + i] = p == fg ? 1 : p == bg ? 0 : 2;
        }
    u32 shift = find_shift(bits, 4, 3, 16, 10);
    rr_check(r, "BRUSH_Y_X 0305h draws a shifted pattern (FFFFFFFFh: none)", 1, shift != 0xffffffffu);
    rr_note(r, "open: the origin's direction; the model adds it");
    rr_info(r, "pattern shift found, bx | by << 8 (0305h: added; 0503h: subtracted)", shift);
}

/* ---- the block ---- */

/* The engine as the block found it, so the next block starts from it. */
static void
restore(rr *r)
{
    if (!keep.saved)
        return;
    settle(r);
    mw(r, DST_OFFSET, keep.dst_off);
    mw(r, DST_PITCH, keep.dst_pitch);
    mw(r, DST_TILE, keep.dst_tile);
    mw(r, SRC_OFFSET, keep.src_off);
    mw(r, SRC_PITCH, keep.src_pitch);
    mw(r, SRC_TILE, keep.src_tile);
    mw(r, DEFAULT_PITCH_OFFSET, keep.def_po);
    mw(r, DEFAULT_SC_BOTTOM_RIGHT, keep.def_sc);
    mw(r, SC_TOP_LEFT, 0);
    mw(r, SC_BOTTOM_RIGHT, 0x1fff1fff);
    mw(r, DP_GUI_MASTER_CNTL, GMC_FILL(6, 0xf0));
    mw(r, DP_WRITE_MSK, 0xffffffff);
    mw(r, CLR_CMP_CNTL, 0);
    mw(r, AUX_SC_CNTL, 0);
    mw(r, DP_CNTL, 3);
    mw(r, BRUSH_Y_X, 0);
    rr_idle(r, 2000);
}

void
rr_cases_2d(rr *r)
{
    /* first, before anything writes them */
    scissor_reset(r);
    write_mask(r);
    /* surfaces */
    dst_offset(r);
    dst_pitch(r);
    dst_tile(r);
    src_offset_pitch(r);
    src_tile(r);
    dst_pitch_offset(r);
    src_pitch_offset(r);
    default_pitch_offset(r);
    default2(r);
    defaults_at_use(r);
    tile_macro(r);
    tile_micro(r);
    tile_both(r);
    /* coordinates and scissors */
    coord_range(r);
    scissor_negative(r);
    scissor_dst(r);
    scissor_default(r);
    scissor_views(r);
    scissor_src(r);
    scissor_aux(r);
    gmc_aux_clip_dis(r);
    /* GMC and the data path */
    gmc_mirror(r);
    dp_direct(r);
    gmc_src_po(r);
    gmc_dst_po(r);
    gmc_src_clip(r);
    gmc_dst_clip(r);
    gmc_default_sel(r);
    gmc_cmp_dis(r);
    gmc_wrmsk_dis(r);
    gmc_ld_brush_yx(r);
    gmc_dp_cntl(r);
    gmc_readback(r);
    host_big_endian(r);
    /* ROP3 and DP_CNTL */
    rop3_all(r);
    blit_dir(r);
    blit_overlap(r);
    packet_overlap(r);
    dp_cntl_tile(r);
    dp_cntl_r128(r);
    dp_cntl_xdir(r);
    /* datatypes, sources, brushes */
    datatypes(r);
    src_mono_fgbg(r);
    src_mono_leave(r);
    src_color(r);
    src_clut(r);
    src_clut_8bpp(r);
    byte_pix_order(r);
    brush_0(r);
    brush_1(r);
    brush_8x1(r);
    brush_1x8(r);
    brush_32x1(r);
    brush_32x32(r);
    brush_8x8_color(r);
    brush_color_line(r);
    brush_solid(r);
    brush_15(r);
    brush_bit_order(r);
    brush_yx(r);
    /* last: the MC map moves, reserved and undocumented modes, a packet the model rejects */
    gart_surface(r);
    gart_tiled(r);
    dt_reserved(r);
    src_clut32(r);
    src_obuffer(r);
    src_reserved(r);
    brush_14(r);
    scale_3d_fcn(r);
    restore(r);
}
