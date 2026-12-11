/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's 3dgeom block: the R100 3D engine outside the TCL, rows
 *          E1-E60 and E130-E171 of the R100 matrix: the 3D register file,
 *          vertex formats, VF_CNTL, primitive types and walks, the draw
 *          packets (23h, 25h, 26h, 28h, 29h, 2Ah, 2Fh, 32h), SE_CNTL and
 *          SE_COORD_FMT, the viewport, culling, shading, Z bias, the clip
 *          window and scissors, stipple and line pattern, fog sources,
 *          and the render backend: colour formats and tiling, depth and
 *          stencil, HyperZ, blend, rounding, the occlusion count, caches
 *          and the 3D busy bits. The texture units belong to
 *          rreg_3dtex.c; the few texture reads here use one 2x2 texture
 *          to see the coordinates a vertex carries.
 *
 *          Draws go around the TCL as the Radeon 7000 and Mesa's R100
 *          software TCL path draw: screen-space vertices in 29h, or 28h
 *          and 2Ah over 2Fh arrays, VF_CNTL's TCL_ENABLE clear,
 *          SE_CNTL_STATUS TCL_BYPASS set on the RV100 (Mesa
 *          radeon_state_init.c, xf86-video-ati radeon_commonfuncs.c).
 *          Register values follow the 3D chapter's "First triangle from
 *          reset" and "Context-block state packets"
 *          (doc/hardware/ati-radeon-3d.md) and the unit tests in
 *          tests/video/ati/vid_ati_radeon_test.c.
 *
 *          Each case draws into small buffers of its own and compares the
 *          colour, and the depth read back through BAR0 where the row is
 *          about depth, with a CPU reference built from the documented
 *          rules (the 3D chapter, after Mesa's R100 driver, the Linux
 *          DRM, xf86-video-ati, ATI's Radeon SDK, the M6 Register
 *          Reference Guide and ATI driver traces). Pixel centres sit
 *          where SE_CNTL's VTX_PIX_CENTER puts them, Direct3D's at the
 *          integer coordinate and OpenGL's at +0.5. The doc leaves the
 *          fill rule open, so a pixel whose centre lies on an edge is
 *          left out of the comparison, except in rreg-e-fill-rule, which
 *          holds those pixels to Direct3D's top-left rule. The R100 keeps
 *          its depth tiled (Mesa radeon_fbo.c, xf86-video-ati
 *          radeon_accel.c), so depth is read at Mesa's tiled address on
 *          the 7200. Every case ends with the 3D engine idle and its
 *          caches flushed.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers (Mesa radeon_reg.h, Linux radeon_drv.h, xf86-video-ati radeon_reg.h; the 3D chapter's map) ---- */

#define PP_MISC                0x1c14
#define PP_FOG_COLOR           0x1c18
#define RE_SOLID_COLOR         0x1c1c
#define RB3D_BLENDCNTL         0x1c20
#define RB3D_DEPTHOFFSET       0x1c24
#define RB3D_DEPTHPITCH        0x1c28
#define RB3D_ZSTENCILCNTL      0x1c2c
#define RB3D_CLEARVALUE_ALIAS  0x1c30 /* RB3D_DEPTHCLEARVALUE at the context block's address */
#define RB3D_ZMASKOFFSET_ALIAS 0x1c34
#define PP_CNTL                0x1c38
#define RB3D_CNTL              0x1c3c
#define RB3D_COLOROFFSET       0x1c40
#define RE_WIDTH_HEIGHT        0x1c44
#define RB3D_COLORPITCH        0x1c48
#define SE_CNTL                0x1c4c
#define SE_COORD_FMT           0x1c50
#define PP_TXFILTER_0          0x1c54 /* unit n's six registers at + 18h * n */
#define PP_TXFORMAT_0          0x1c58
#define PP_TXCBLEND_0          0x1c60
#define PP_TFACTOR_0           0x1c68
#define PP_UNIT                0x18
#define RE_MISC_ALIAS          0x1cc4
#define RE_STIPPLE_ADDR        0x1cc8
#define RE_STIPPLE_DATA        0x1ccc
#define RE_LINE_PATTERN        0x1cd0
#define RE_LINE_STATE          0x1cd4
#define SCISSOR_TL_0           0x1cd8 /* scissor n at + 8 * n */
#define SCISSOR_BR_0           0x1cdc
#define RB3D_STENCILREFMASK    0x1d7c
#define RB3D_ROPCNTL           0x1d80
#define RB3D_PLANEMASK         0x1d84
#define SE_VPORT_XSCALE        0x1d98 /* XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET follow */
#define SE_ZBIAS_FACTOR        0x1db0
#define SE_ZBIAS_CONSTANT      0x1db4
#define SE_LINE_WIDTH          0x1db8
#define SE_PORT_DATA0          0x2000
#define SE_VTX_FMT             0x2080
#define SE_VF_CNTL             0x2084
#define SE_CNTL_STATUS         0x2140
#define RE_TOP_LEFT            0x26c0
#define RE_MISC                0x26c4
#define AUX_SCISSOR_CNTL       0x26f0
#define RB3D_DEPTHCLEARVALUE   0x3230
#define RB3D_ZMASKOFFSET       0x3234
#define RB3D_ZCACHE_MODE       0x3250
#define RB3D_ZCACHE_CTLSTAT    0x3254
#define RB3D_DSTCACHE_MODE     0x3258
#define RB3D_ZPASS_DATA        0x3290
#define RB3D_ZPASS_ADDR        0x3294
#define FOG_3D_TABLE_START     0x1810
#define FOG_3D_TABLE_END       0x1814
#define FOG_3D_TABLE_DENSITY   0x181c
#define FOG_TABLE_INDEX        0x1d50 /* ATI's XP Direct3D driver loads the fog table there (SetupFogTable) */
#define FOG_TABLE_DATA         0x1d54
#define UNKNOWN_1D60           0x1d60 /* Catalyst 6.2 writes these three; meaning unknown */
#define UNKNOWN_2D64           0x2d64
#define UNKNOWN_3260           0x3260

/* the 2D registers rreg-e-isync-3d's fill uses (M6 RRG pp. 2-91 to 2-110) */
#define DP_CNTL                 0x16c0
#define DP_WRITE_MSK            0x16cc
#define DEFAULT_SC_BOTTOM_RIGHT 0x16e8

#define TCL_BYPASS              0x00000100 /* SE_CNTL_STATUS */
#define WAIT_3D_IDLE            0x00008000 /* WAIT_UNTIL, M6 RRG pp. 2-82 to 2-83 */
#define WAIT_2D_IDLECLEAN       0x00010000
#define WAIT_3D_IDLECLEAN       0x00020000
#define RBBM_3D_BUSY            0x01f80000 /* RB3D, SE, RE, TAM, TDM, PB busy (M6 RRG pp. 2-78 to 2-79) */
#define ISYNC_TRIG3D            0x00000008 /* ISYNC_CNTL TRIG3D_IDLE2D (M6 RRG p. 2-80) */

/* vertex format bits (VTX_FMT, SE_VTX_FMT) */
#define VF_W0      0x00000001
#define VF_FPCOLOR 0x00000002
#define VF_FPALPHA 0x00000004
#define VF_PKCOLOR 0x00000008
#define VF_FPSPEC  0x00000010
#define VF_FPFOG   0x00000020
#define VF_PKSPEC  0x00000040
#define VF_ST0     0x00000080
#define VF_ST1     0x00000100
#define VF_Q1      0x00000200
#define VF_ST2     0x00000400
#define VF_Q2      0x00000800
#define VF_ST3     0x00001000
#define VF_Q3      0x00002000
#define VF_Q0      0x00004000
#define VF_WEIGHT1 0x00008000 /* BLND_WEIGHT_CNT 1 */
#define VF_N0      0x00040000
#define VF_XY1     0x08000000
#define VF_Z1      0x10000000
#define VF_W1      0x20000000
#define VF_N1      0x40000000
#define VF_Z       0x80000000
#define FMT_D3D    (VF_Z | VF_W0 | VF_PKCOLOR | VF_PKSPEC) /* 80000049h, the first triangle's */
#define FMT_FPFOG  (VF_Z | VF_W0 | VF_PKCOLOR | VF_FPFOG | VF_PKSPEC)

/* VF_CNTL */
#define PRIM_POINTS     1
#define PRIM_LINES      2
#define PRIM_LINE_STRIP 3
#define PRIM_TRIS       4
#define PRIM_FAN        5
#define PRIM_STRIP      6
#define PRIM_RECTS      8
#define WALK_IND        0x10
#define WALK_LIST       0x20
#define WALK_DATA       0x30
#define VF_RGBA         0x40
#define VF_MAOS         0x80
#define VF_RADEON       0x100
#define VF_IMMD         (WALK_DATA | VF_MAOS | VF_RADEON) /* 1B0h: Catalyst's Direct3D 29h */
#define VF_LIST         (WALK_LIST | VF_MAOS | VF_RADEON)
#define VF_INDEXED      (WALK_IND | VF_MAOS | VF_RADEON)

/* type-3 opcodes */
#define OP_GEN_INDX 0x23
#define OP_DRAW_25  0x25
#define OP_IDLE     0x26
#define OP_VBUF     0x28
#define OP_IMMD     0x29
#define OP_INDX     0x2a
#define OP_VBPNTR   0x2f
#define OP_ZMASK    0x32
#define OP_PAINT_M  0x9a

/* SE_CNTL */
#define SE_CCW         0x00000001
#define SE_BFACE(m)    ((u32) (m) << 1)
#define SE_FFACE(m)    ((u32) (m) << 3)
#define SE_BADVTX      0x00000020
#define SE_FLAT_VTX(n) ((u32) (n) << 6)
#define SE_DIFFUSE(m)  ((u32) (m) << 8)
#define SE_ALPHA(m)    ((u32) (m) << 10)
#define SE_SPEC(m)     ((u32) (m) << 12)
#define SE_FOG(m)      ((u32) (m) << 14)
#define SE_SHADE_MASK  0x0000ff00
#define SE_ZBIAS_POINT 0x00010000
#define SE_ZBIAS_LINE  0x00020000
#define SE_ZBIAS_TRI   0x00040000
#define SE_WIDELINE    0x00100000
#define SE_VPORT_XY    0x01000000
#define SE_VPORT_Z     0x02000000
#define SE_GL_CENTRE   0x08000000
#define SE_ROUND(m)    ((u32) (m) << 28)
#define SE_PREC(p)     ((u32) (p) << 30)
#define SE_D3D         0x2000aa3e /* Catalyst 6.2 Direct3D: CW, both faces solid, Gouraud, round to even, 1/16 */
#define SHADE_SOLID    0
#define SHADE_FLAT     1
#define SHADE_GOURAUD  2

/* SE_COORD_FMT */
#define CF_XY_PRE      0x00000001
#define CF_Z_PRE       0x00000002
#define CF_NONPARAM(n) (0x100u << (n))
#define CF_W0_IS_W     0x00010000
#define CF_ST_PRE(n)   (0x20000u << (2 * (n)))
#define CF_TEX1_Q1     0x04000000

/* PP_CNTL */
#define PP_STIPPLE  0x00000001
#define PP_SCISSOR  0x00000002
#define PP_PATTERN  0x00000004
#define PP_TEX(n)   (0x10u << (n))
#define PP_BLEND(n) (0x1000u << (n))
#define PP_SPECULAR 0x00200000
#define PP_FOG      0x00400000

/* RB3D_CNTL */
#define RB_BLEND      0x00000001
#define RB_ROUND      0x00000008
#define RB_STENCIL    0x00000080
#define RB_Z          0x00000100
#define RB_XZ_OFFSET  0x00000200
#define RB_CLRCMP     0x00004000
#define RB_ZBLOCK16   0x00008000
#define CFMT_RGB565   4
#define CFMT_ARGB8888 6

/* RB3D_ZSTENCILCNTL */
#define ZS_TEST(f)   ((u32) (f) << 4)
#define ZS_HIER      0x00000100
#define ZS_STEST(f)  ((u32) (f) << 12)
#define ZS_SFAIL(o)  ((u32) (o) << 16)
#define ZS_SZPASS(o) ((u32) (o) << 20)
#define ZS_SZFAIL(o) ((u32) (o) << 24)
#define ZS_COMP      0x10000000
#define ZS_DIRTY     0x20000000
#define ZS_WRITE     0x40000000
#define ZS_DECOMP    0x80000000
#define F_NEVER      0
#define F_LESS       1
#define F_LEQUAL     2
#define F_EQUAL      3
#define F_GEQUAL     4
#define F_GREATER    5
#define F_NEQUAL     6
#define F_ALWAYS     7

/* ---- numbers ---- */

typedef long long s64;

static u32
fl(float f)
{
    union {
        float f;
        u32   u;
    } v;
    v.f = f;
    return v.u;
}

static s32
ifloor(float v)
{
    s32 i = (s32) v;
    if ((float) i > v)
        i--;
    return i;
}

static u32
byte_of(float v)
{
    if (v <= 0.0f)
        return 0;
    if (v >= 255.0f)
        return 255;
    return (u32) ifloor(v + 0.5f);
}

static u32
argb(u32 a, u32 r, u32 g, u32 b)
{
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static u32
chan(u32 c, u32 k) /* k: 0 B, 1 G, 2 R, 3 A */
{
    return (c >> (8 * k)) & 0xff;
}

static u32
absdiff(u32 a, u32 b)
{
    return a > b ? a - b : b - a;
}

static u32
swap16(u32 v) /* 16-bit swap: AABBCCDDh becomes BBAADDCCh (M6 RRG RBBM_GUICNTL) */
{
    return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu);
}

static u32
swap32(u32 v) /* 32-bit swap: AABBCCDDh becomes DDCCBBAAh */
{
    return (v << 24) | ((v & 0xff00) << 8) | ((v >> 8) & 0xff00) | (v >> 24);
}

static u32
swaphalf(u32 v) /* half-dword swap: AABBCCDDh becomes CCDDAABBh */
{
    return (v << 16) | (v >> 16);
}

/* A check with a tolerance: PASS shows the value read, FAIL the value wanted. */
static int
check_near(rr *r, const char *what, u32 want, u32 got, u32 tol)
{
    char w[128];
    rr_sprintf(w, sizeof(w), "%s (within %u)", what, tol);
    return rr_check(r, w, absdiff(want, got) <= tol ? got : want, got);
}

/* ---- the 3D state of a case ---- */

typedef struct g3 {
    rr_surf c;     /* colour buffer */
    u32     cfmt;  /* RB3D_CNTL COLOR_FORMAT */
    rr_surf z;     /* depth buffer; z.w 0 without one */
    u32     zfmt;  /* RB3D_ZSTENCILCNTL DEPTH_FORMAT */
    u32     ztile; /* RB3D_DEPTHPITCH's tiling bits 16 and 17 on the RV100 */
} g3;

static int via_mmio; /* 1: reg() writes by MMIO (the CP stopped), else by type-0 packets on the ring */

/* An MMIO write once the command FIFO has a free entry (RBBM_STATUS CMDFIFO_AVAIL, M6 RRG p. 2-78). */
static void
wr_fifo(rr *r, u32 off, u32 v)
{
    u32 t0 = plat_ms();
    while (!(rd(r, RBBM_STATUS) & 0x7f))
        if (plat_ms() - t0 > 2000) {
            rr_stuck(r, "command FIFO full");
            break;
        }
    wr(r, off, v);
}

static void
reg(rr *r, u32 off, u32 v)
{
    if (via_mmio)
        wr_fifo(r, off, v);
    else
        rr_pkt0_one(r, off, v);
}

static u32
color_bytes(u32 fmt)
{
    switch (fmt) {
        case 2: /* CI8 */
        case 7: /* RGB332 */
        case 8: /* Y8 */
        case 9: /* RGB8 */
            return 1;
        case 6:  /* ARGB8888 */
        case 14: /* aYUV444 */
            return 4;
        default: /* ARGB1555, RGB565, the 4:2:2 formats, ARGB4444 */
            return 2;
    }
}

static u32
depth_bytes(u32 zfmt)
{
    return (zfmt == 0 || zfmt == 7) ? 2 : 4;
}

/* RB3D_CNTL with the case's colour format. */
static void
rb3d(rr *r, const g3 *g, u32 bits)
{
    reg(r, RB3D_CNTL, (g->cfmt << 10) | bits);
}

/* The state every case starts from: the first triangle's (no blend, depth, dither or stages; Direct3D's SE_CNTL;
   screen coordinates), the window the whole colour buffer, the rest as Mesa's init leaves it (radeon_state_init.c:
   ROP copy, plane mask all, line pattern 0001FFFFh and state 100h, pass-through stages). */
static void
g3_defaults(rr *r, const g3 *g)
{
    reg(r, SE_CNTL_STATUS, r->tcl ? 0 : TCL_BYPASS);
    for (u32 k = 0; k < 7; k++) /* PP_MISC to RB3D_ZSTENCILCNTL */
        reg(r, PP_MISC + 4 * k, 0);
    reg(r, PP_CNTL, 0);
    rb3d(r, g, 0);
    reg(r, RB3D_COLOROFFSET, rr_mc(r, g->c.off));
    reg(r, RE_WIDTH_HEIGHT, ((g->c.h - 1) << 16) | (g->c.w - 1));
    reg(r, RB3D_COLORPITCH, g->c.pitch / g->c.bpp);
    reg(r, SE_CNTL, SE_D3D);
    reg(r, SE_COORD_FMT, CF_XY_PRE | CF_Z_PRE);
    reg(r, RE_TOP_LEFT, 0);
    reg(r, RE_MISC, 0);
    reg(r, AUX_SCISSOR_CNTL, 0);
    reg(r, RB3D_STENCILREFMASK, 0);
    reg(r, RB3D_ROPCNTL, 0xc00);
    reg(r, RB3D_PLANEMASK, 0xffffffffu);
    for (u32 k = 0; k < 6; k++)
        reg(r, SE_VPORT_XSCALE + 4 * k, 0);
    reg(r, SE_ZBIAS_FACTOR, 0);
    reg(r, SE_ZBIAS_CONSTANT, 0);
    reg(r, SE_LINE_WIDTH, 0x10);
    reg(r, RE_LINE_PATTERN, 0x0001ffff);
    reg(r, RE_LINE_STATE, 0x100);
    for (u32 n = 0; n < 3; n++) {
        u32 u = PP_TXFILTER_0 + PP_UNIT * n;
        reg(r, u, 0);
        reg(r, u + 4, 0);
        reg(r, u + 8, 0);
        reg(r, u + 12, 0x00800800); /* Mesa's pass-through: C = current */
        reg(r, u + 16, 0x00800100);
        reg(r, u + 20, 0);
    }
}

/* The colour caches flushed, the engines idle (Linux r100 fence: DSTCACHE_CTLSTAT 0Fh, ZCACHE_CTLSTAT 05h,
   WAIT_UNTIL 2D and 3D idle-clean), the ring read, and the same by MMIO (rr_flush_idle). */
static int
g3_sync(rr *r)
{
    if (via_mmio)
        return rr_flush_idle(r);
    rr_pkt0_one(r, RB3D_DSTCACHE_CTLSTAT, 0xf);
    rr_pkt0_one(r, RB3D_ZCACHE_CTLSTAT, 5);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_2D_IDLECLEAN | WAIT_3D_IDLECLEAN);
    return rr_cp_wait(r, 2000) && rr_flush_idle(r);
}

/* A colour buffer of w x h in format cfmt, cleared to 0, and the default state; 0 (SKIP) without a CP. */
static int
g3_open(rr *r, g3 *g, u32 w, u32 h, u32 cfmt)
{
    via_mmio = 0;
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "the CP did not start");
        return 0;
    }
    memset(g, 0, sizeof(*g));
    g->cfmt = cfmt;
    g->c    = rr_surface(r, w, h, color_bytes(cfmt), 64);
    rr_vfill32(r, g->c.off, g->c.pitch * h, 0);
    g3_defaults(r, g);
    return 1;
}

/* The end of a case: the engine idle, the caches flushed. */
static void
g3_close(rr *r)
{
    g3_sync(r);
}

/* Every pixel of the colour buffer v, once the engine is idle and its caches flushed. */
static void
g3_clear(rr *r, const g3 *g, u32 v)
{
    g3_sync(r);
    if (g->c.bpp == 4)
        rr_vfill32(r, g->c.off, g->c.pitch * g->c.h, v);
    else
        rr_clear(r, &g->c, v);
}

/* A depth buffer of format zfmt under the colour buffer: its pitch a multiple of 32 pixels and its height of 16
   lines, as the R100 wants (xf86-video-ati radeon_accel.c). ZSTENCILCNTL zfmt | zs. */
static void
g3_depth(rr *r, g3 *g, u32 zfmt, u32 zs)
{
    g->zfmt  = zfmt;
    g->ztile = 0;
    g->z     = rr_surface(r, (g->c.w + 31) & ~31u, (g->c.h + 15) & ~15u, depth_bytes(zfmt), 128);
    reg(r, RB3D_DEPTHOFFSET, rr_mc(r, g->z.off));
    reg(r, RB3D_DEPTHPITCH, g->z.pitch / g->z.bpp);
    reg(r, RB3D_ZSTENCILCNTL, zfmt | zs);
}

/* The byte of depth pixel (x, y): on the RV100 rows, or the colour tilings DEPTHPITCH's bits 16 and 17 give (ATI's
   6.13.3276 atioglxx.dll, decompiled); on the R100 always tiled, at Mesa's address (radeon_fbo.c, the 3D chapter's
   "Depth buffer tiling"), pitch in bytes. */
static u32
zoff(const rr *r, const g3 *g, u32 x, u32 y)
{
    u32 p = g->z.pitch, ba, a;
    if (!r->tcl) {
        static u32 (*const tiled[4])(u32, u32, u32) = { 0, rr_tile_macro, rr_tile_micro, rr_tile_macro_micro };
        u32 xb                                      = x * g->z.bpp;
        return g->z.off + (g->ztile ? tiled[(g->ztile >> 16) & 3](p, xb, y) : y * p + xb);
    }
    if (g->z.bpp == 4) {
        ba = (y >> 4) * (p >> 6) + (x >> 4);
        a  = ((x & 7) << 2) | ((y & 3) << 5) | ((((x & 0x10) >> 2) ^ (y & 4)) << 5) | ((ba & 3) << 8)
            | ((y & 8) << 7) | ((((x & 8) << 1) ^ (y & 0x10)) << 7) | ((ba & ~3u) << 10);
    } else {
        ba = (y / 16) * (p >> 6) + (x / 32);
        a  = ((x & 7) << 1) | ((y & 7) << 4) | ((x & 8) << 4) | ((ba & 3) << 8) | ((y & 8) << 7)
            | (((x & 0x10) ^ (y & 0x10)) << 7) | ((ba & ~3u) << 10);
    }
    return g->z.off + a;
}

static u32
zread(rr *r, const g3 *g, u32 x, u32 y)
{
    u32 a = zoff(r, g, x, y);
    return g->z.bpp == 4 ? vrd32(r, a) : vrd16(r, a);
}

static void
zcheck(rr *r, const g3 *g, u32 x, u32 y, u32 want, u32 tol)
{
    char w[96];
    rr_sprintf(w, sizeof(w), "depth at (%u,%u)%s", x, y, r->tcl ? " (R100 tiled address)" : "");
    check_near(r, w, want, zread(r, g, x, y), tol);
}

/* ---- vertices ---- */

/* A vertex's fields; enc writes those its format holds. */
typedef struct gv {
    float x, y, z, w;
    float fc[4]; /* FPCOLOR R, G, B, FPALPHA */
    u32   c;     /* PKCOLOR */
    float fs[3]; /* FPSPEC */
    float ff;    /* FPFOG */
    u32   s;     /* PKSPEC; its alpha is the fog factor */
    float st[4][3];
    float wt;
    float n[3];
    float xy1[2], z1, w1;
} gv;

static void
gv_at(gv *v, float x, float y, u32 c)
{
    memset(v, 0, sizeof(*v));
    v->x  = x;
    v->y  = y;
    v->z  = 0.5f;
    v->w  = 1.0f;
    v->c  = c;
    v->s  = 0xff000000u; /* fog factor 1: no fog */
    v->ff = 1.0f;
    for (u32 k = 0; k < 4; k++) {
        v->fc[k]    = 1.0f;
        v->st[k][2] = 1.0f;
    }
    v->w1 = 1.0f;
}

/* v's dwords in format fmt, in the order the 3D chapter gives (Vertex format: X Y; Z; W0; the blend weights; N0;
   FPCOLOR, FPALPHA; PKCOLOR; FPSPEC, FPFOG; PKSPEC; ST0 Q0, ST1 Q1, ST2 Q2, ST3 Q3; XY1, Z1, W1, N1); the count. */
static u32
enc(u32 *d, u32 fmt, const gv *v)
{
    u32 n  = 0;
    d[n++] = fl(v->x);
    d[n++] = fl(v->y);
    if (fmt & VF_Z)
        d[n++] = fl(v->z);
    if (fmt & VF_W0)
        d[n++] = fl(v->w);
    for (u32 k = 0; k < ((fmt >> 15) & 7); k++)
        d[n++] = fl(v->wt);
    if (fmt & VF_N0)
        for (u32 k = 0; k < 3; k++)
            d[n++] = fl(v->n[k]);
    if (fmt & VF_FPCOLOR)
        for (u32 k = 0; k < 3; k++)
            d[n++] = fl(v->fc[k]);
    if (fmt & VF_FPALPHA)
        d[n++] = fl(v->fc[3]);
    if (fmt & VF_PKCOLOR)
        d[n++] = v->c;
    if (fmt & VF_FPSPEC)
        for (u32 k = 0; k < 3; k++)
            d[n++] = fl(v->fs[k]);
    if (fmt & VF_FPFOG)
        d[n++] = fl(v->ff);
    if (fmt & VF_PKSPEC)
        d[n++] = v->s;
    {
        static const u32 st[4] = { VF_ST0, VF_ST1, VF_ST2, VF_ST3 };
        static const u32 q[4]  = { VF_Q0, VF_Q1, VF_Q2, VF_Q3 };
        for (u32 k = 0; k < 4; k++) {
            if (fmt & st[k]) {
                d[n++] = fl(v->st[k][0]);
                d[n++] = fl(v->st[k][1]);
            }
            if (fmt & q[k])
                d[n++] = fl(v->st[k][2]);
        }
    }
    if (fmt & VF_XY1) {
        d[n++] = fl(v->xy1[0]);
        d[n++] = fl(v->xy1[1]);
    }
    if (fmt & VF_Z1)
        d[n++] = fl(v->z1);
    if (fmt & VF_W1)
        d[n++] = fl(v->w1);
    if (fmt & VF_N1)
        for (u32 k = 0; k < 3; k++)
            d[n++] = fl(v->n[k]);
    return n;
}

static u32 body[4096];

/* A draw packet op (29h or 25h) of n vertices in the packet: VTX_FMT, VF_CNTL, the vertices. */
static void
g3_draw(rr *r, u32 op, u32 fmt, u32 cntl, const gv *v, u32 n)
{
    u32 k   = 2;
    body[0] = fmt;
    body[1] = cntl | (n << 16);
    for (u32 i = 0; i < n; i++)
        k += enc(body + k, fmt, &v[i]);
    rr_pkt3(r, op, k, body);
}

/* The same through SE_VTX_FMT, SE_VF_CNTL and SE_PORT_DATA0 (xf86-video-ati's MMIO path). */
static void
g3_draw_mmio(rr *r, u32 fmt, u32 cntl, const gv *v, u32 n)
{
    u32 d[64];
    wr_fifo(r, SE_VTX_FMT, fmt);
    wr_fifo(r, SE_VF_CNTL, cntl | (n << 16));
    for (u32 i = 0; i < n; i++) {
        u32 m = enc(d, fmt, &v[i]);
        for (u32 k = 0; k < m; k++)
            wr_fifo(r, SE_PORT_DATA0, d[k]);
    }
}

/* n vertices of format fmt in video memory one after another, a whole vertex a stride; the offset, *size the dwords
   of a vertex. xform, if not 0, rewrites each dword (rreg-e-vc-swap). */
static u32
g3_array(rr *r, u32 fmt, const gv *v, u32 n, u32 *size, u32 (*xform)(u32))
{
    u32 d[64], at = 0, off = rr_alloc(r, n * 64 * 4, 32);
    for (u32 i = 0; i < n; i++) {
        u32 m = enc(d, fmt, &v[i]);
        for (u32 k = 0; k < m; k++)
            vwr32(r, off + 4 * (at + k), xform ? xform(d[k]) : d[k]);
        at += m;
        *size = m;
    }
    return off;
}

/* 3D_LOAD_VBPNTR of one array as Mesa loads it: 1, size | size << 8, address (radeonEmitAOS). */
static void
g3_vbpntr1(rr *r, u32 off, u32 size)
{
    u32 p[3] = { 1, size | (size << 8), rr_mc(r, off) };
    rr_pkt3(r, OP_VBPNTR, 3, p);
}

/* 16-bit indices two a dword, the first in [15:0] (Mesa EMIT_TWO_ELTS); the dwords written. */
static u32
pack_indices(u32 *d, const u16 *ix, u32 n)
{
    for (u32 i = 0; i < n; i += 2)
        d[i / 2] = ix[i] | ((i + 1 < n) ? ((u32) ix[i + 1] << 16) : 0);
    return (n + 1) / 2;
}

/* The basic Direct3D-style triangle: three corners at depth z in colour c (Gouraud of one colour). */
static void
g3_tri(rr *r, float x0, float y0, float x1, float y1, float x2, float y2, float z, u32 c)
{
    gv v[3];
    gv_at(&v[0], x0, y0, c);
    gv_at(&v[1], x1, y1, c);
    gv_at(&v[2], x2, y2, c);
    v[0].z = v[1].z = v[2].z = z;
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 3);
}

/* A rectangle as two triangles, (x0, y0) (x1, y0) (x0, y1) and (x1, y0) (x1, y1) (x0, y1). Corners at half
   pixels put no Direct3D pixel centre on an edge. */
static void
g3_rect(rr *r, float x0, float y0, float x1, float y1, float z, u32 c)
{
    gv v[6];
    gv_at(&v[0], x0, y0, c);
    gv_at(&v[1], x1, y0, c);
    gv_at(&v[2], x0, y1, c);
    gv_at(&v[3], x1, y0, c);
    gv_at(&v[4], x1, y1, c);
    gv_at(&v[5], x0, y1, c);
    for (u32 i = 0; i < 6; i++)
        v[i].z = z;
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 6);
}

/* The four corners of a quad (top-left, top-right, bottom-left, bottom-right) as two triangles. */
static void
g3_quad(rr *r, u32 fmt, const gv *c)
{
    gv v[6] = { c[0], c[1], c[2], c[1], c[3], c[2] };
    g3_draw(r, OP_IMMD, fmt, VF_IMMD | PRIM_TRIS, v, 6);
}

/* Depth (and stencil in format 2) of the whole buffer by a draw that always passes and writes; the colour buffer
   cleared after it. The draw, not the CPU, sets them, so the layout the chip keeps does not matter. */
static void
g3_zfill(rr *r, g3 *g, float z, int stencil, u32 s)
{
    rb3d(r, g, RB_Z | (stencil ? RB_STENCIL : 0));
    reg(r, RB3D_ZSTENCILCNTL, g->zfmt | ZS_TEST(F_ALWAYS) | ZS_WRITE | ZS_STEST(F_ALWAYS) | ZS_SZPASS(2));
    reg(r, RB3D_STENCILREFMASK, s | 0xffff0000u);
    g3_rect(r, -1.0f, -1.0f, (float) g->z.w + 1.0f, (float) g->z.h + 1.0f, z, 0);
    g3_clear(r, g, 0);
}

/* ---- CPU references ---- */

/* Pixel centres (0 Direct3D, 8 OpenGL, in 1/16 pixel) and the snapping SE_CNTL asks for. */
static s32  ref_centre;
static u32  ref_mode = 2, ref_prec = 0;
static int  ref_edges; /* 1: decide edge pixels by the top-left rule instead of masking them */
static u32 *ref;
static u8  *msk;
static u32  rw, rh;

static void
ref_begin(const rr_surf *s, u32 bg)
{
    rw         = s->w;
    rh         = s->h;
    ref        = rr_ref_buffer(rw * rh);
    msk        = rr_mask_buffer(rw * rh);
    ref_centre = 0;
    ref_mode   = 2;
    ref_prec   = 0;
    ref_edges  = 0;
    for (u32 i = 0; i < rw * rh; i++) {
        ref[i] = bg;
        msk[i] = 1;
    }
}

static void
ref_put(u32 x, u32 y, u32 v)
{
    if (x < rw && y < rh) {
        ref[y * rw + x] = v;
        msk[y * rw + x] = 1;
    }
}

static void
ref_skip(u32 x, u32 y)
{
    if (x < rw && y < rh)
        msk[y * rw + x] = 0;
}

/* v snapped by ROUND_MODE to steps of 2^-(4 - ROUND_PREC) pixel (the 3D chapter's Setup: mode 0 floor, 1 round half
   up, 2 and 3 to the nearest step, a tie to the even or odd step), in 1/16 pixel. */
static s32
snap16(float v, u32 mode, u32 prec)
{
    u32   bits = 4 - prec;
    float s    = v * (float) (1u << bits);
    s32   f = ifloor(s), q = f;
    float frac = s - (float) f;
    if (mode == 1)
        q = ifloor(s + 0.5f);
    else if (mode >= 2) {
        if (frac > 0.5f)
            q = f + 1;
        else if (frac == 0.5f)
            q = ((f & 1) == (mode == 2 ? 0 : 1)) ? f : f + 1;
    }
    return q * (s32) (1u << prec);
}

static s64
edge(const s32 *a, const s32 *b, s32 px, s32 py)
{
    return (s64) (b[0] - a[0]) * (py - a[1]) - (s64) (b[1] - a[1]) * (px - a[0]);
}

/* Direct3D's top-left rule for a triangle wound clockwise on the screen (Y down): a top edge runs right along a row,
   a left edge runs up. */
static int
top_left(const s32 *a, const s32 *b)
{
    s32 dy = b[1] - a[1], dx = b[0] - a[0];
    return dy < 0 || (dy == 0 && dx > 0);
}

/* Where (px, py) lies against triangle t: 0 outside, 1 strictly inside, 2 on an edge and drawn by the top-left
   rule, 3 on an edge and not drawn. */
static int
cover(const s32 *t, s32 px, s32 py)
{
    const s32 *a = t, *b = t + 2, *c = t + 4;
    s64        area = edge(a, b, c[0], c[1]);
    if (!area)
        return 0;
    if (area < 0) {
        const s32 *x = b;
        b            = c;
        c            = x;
    }
    s64 e0 = edge(a, b, px, py), e1 = edge(b, c, px, py), e2 = edge(c, a, px, py);
    if (e0 < 0 || e1 < 0 || e2 < 0)
        return 0;
    if (e0 > 0 && e1 > 0 && e2 > 0)
        return 1;
    return ((e0 > 0 || top_left(a, b)) && (e1 > 0 || top_left(b, c)) && (e2 > 0 || top_left(c, a))) ? 2 : 3;
}

static void
snap_tri(const float *xy, s32 *t)
{
    for (u32 i = 0; i < 6; i++)
        t[i] = snap16(xy[i], ref_mode, ref_prec);
}

/* A triangle of one colour: its pixels set; those whose centre lies on an edge masked (the fill rule is open) unless
   ref_edges. */
static void
ref_tri(const float *xy, u32 colour)
{
    s32 t[6];
    snap_tri(xy, t);
    for (u32 y = 0; y < rh; y++)
        for (u32 x = 0; x < rw; x++) {
            int k = cover(t, (s32) x * 16 + ref_centre, (s32) y * 16 + ref_centre);
            u32 i = y * rw + x;
            if (!k)
                continue;
            if (k != 3)
                ref[i] = colour;
            msk[i] = (u8) (k == 1 || ref_edges);
        }
}

/* A Gouraud triangle: each ARGB8888 channel of the corners' colours c3 interpolated at the pixel centre. */
static void
ref_shade(const float *xy, const u32 *c3)
{
    s32 t[6];
    snap_tri(xy, t);
    s64 area = edge(t, t + 2, t[4], t[5]);
    if (!area)
        return;
    for (u32 y = 0; y < rh; y++)
        for (u32 x = 0; x < rw; x++) {
            s32 px = (s32) x * 16 + ref_centre, py = (s32) y * 16 + ref_centre;
            int k = cover(t, px, py);
            u32 i = y * rw + x, v = 0;
            if (!k)
                continue;
            float l0 = (float) edge(t + 2, t + 4, px, py) / (float) area;
            float l1 = (float) edge(t + 4, t, px, py) / (float) area;
            float l2 = (float) edge(t, t + 2, px, py) / (float) area;
            for (u32 ch = 0; ch < 4; ch++)
                v |= byte_of(l0 * (float) chan(c3[0], ch) + l1 * (float) chan(c3[1], ch)
                             + l2 * (float) chan(c3[2], ch))
                    << (8 * ch);
            if (k != 3)
                ref[i] = v;
            msk[i] = (u8) (k == 1 || ref_edges);
        }
}

static void
ref_rect(float x0, float y0, float x1, float y1, u32 c)
{
    const float a[6] = { x0, y0, x1, y0, x0, y1 }, b[6] = { x1, y0, x1, y1, x0, y1 };
    ref_tri(a, c);
    ref_tri(b, c);
}

/* An axis-aligned box of pixels, inclusive, set without masks. */
static void
ref_box(u32 x0, u32 y0, u32 x1, u32 y1, u32 c)
{
    for (u32 y = y0; y <= y1; y++)
        for (u32 x = x0; x <= x1; x++)
            ref_put(x, y, c);
}

/* Compare the colour buffer with the reference (exact). */
static int
ref_check(rr *r, const g3 *g, const char *what)
{
    return rr_compare(r, what, &g->c, ref, msk);
}

static u32 grab_buf[128 * 128];

/* Compare an ARGB8888 image got (w x h) with the reference, each channel within tol; mask 0 = not decided. */
static int
cmp_near(rr *r, const char *what, const u32 *got, u32 w, u32 h, u32 tol)
{
    u32 bad = 0;
    for (u32 i = 0; i < w * h; i++) {
        if (!msk[i])
            continue;
        u32 far = 0;
        for (u32 ch = 0; ch < 4; ch++)
            far |= absdiff(chan(got[i], ch), chan(ref[i], ch)) > tol;
        if (far) {
            if (bad < 4)
                rr_note(r, "%s (%u,%u) got %08x want %08x", what, i % w, i / w, got[i], ref[i]);
            bad++;
        }
    }
    char line[128];
    rr_sprintf(line, sizeof(line), "%s: pixels off by more than %u a channel", what, tol);
    return rr_check(r, line, 0, bad);
}

/* The colour buffer as rows (ARGB8888), for cmp_near. */
static const u32 *
grab(rr *r, const g3 *g)
{
    for (u32 y = 0; y < g->c.h; y++)
        for (u32 x = 0; x < g->c.w; x++)
            grab_buf[y * g->c.w + x] = rr_px(r, &g->c, x, y);
    return grab_buf;
}

static int
ref_near(rr *r, const g3 *g, const char *what, u32 tol)
{
    return cmp_near(r, what, grab(r, g), g->c.w, g->c.h, tol);
}

/* Pixels of the colour buffer that differ from v. */
static u32
count_not(rr *r, const g3 *g, u32 v)
{
    u32 n = 0;
    for (u32 y = 0; y < g->c.h; y++)
        for (u32 x = 0; x < g->c.w; x++)
            n += rr_px(r, &g->c, x, y) != v;
    return n;
}

/* Pixels of the colour buffer that differ from the reference, masked pixels left out. */
static u32
count_off(rr *r, const g3 *g)
{
    u32 n = 0;
    for (u32 y = 0; y < g->c.h; y++)
        for (u32 x = 0; x < g->c.w; x++) {
            u32 want = ref[y * rw + x] & (g->c.bpp == 4 ? 0xffffffffu : g->c.bpp == 2 ? 0xffffu
                                                                                      : 0xffu);
            n += msk[y * rw + x] && rr_px(r, &g->c, x, y) != want;
        }
    return n;
}

/* ---- a 2x2 texture to see coordinates by ---- */

/* Red, green / blue, white: texel (x >= 1, y >= 1) of an ARGB8888 2x2 texture, rows 32 bytes apart (linear rows round
   up to 32 bytes, the 3D chapter's Textures). */
static const u32 tex_rgbw[4] = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffffffu };

static u32
tex2x2(rr *r, const u32 *t)
{
    u32 off = rr_alloc(r, 64, 32);
    vwr32(r, off, t[0]);
    vwr32(r, off + 4, t[1]);
    vwr32(r, off + 32, t[2]);
    vwr32(r, off + 36, t[3]);
    return off;
}

/* Unit 0 reads it nearest, both coordinates wrapping by wrap (0 repeat, 2 clamp to the last texel), from coordinate
   set route, with PERSPECTIVE_ENABLE as every Catalyst and Mesa unit; stage 0 copies T0 (0081000Ah, 00810005h:
   T0 x 1). */
static void
unit0(rr *r, u32 off, u32 route, u32 wrap)
{
    reg(r, PP_TXFILTER_0, (wrap << 23) | (wrap << 27));
    reg(r, PP_TXFORMAT_0, 0x80000000u | (route << 24) | (1u << 12) | (1u << 8) | 0x40 | 6);
    reg(r, PP_TXFILTER_0 + 8, rr_mc(r, off));
    reg(r, PP_TXCBLEND_0, 0x0081000a);
    reg(r, PP_TXCBLEND_0 + 4, 0x00810005);
    reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0));
}

/* A quad over pixels 0-31 (corners at -0.5 and 31.5) whose set `set` runs 0 to scale across it, with q at every
   corner; the other sets 0. */
static void
tex_corners(gv *c, u32 set, float scale, float q)
{
    for (u32 i = 0; i < 4; i++) {
        gv_at(&c[i], (i & 1) ? 31.5f : -0.5f, (i & 2) ? 31.5f : -0.5f, 0xffffffffu);
        for (u32 k = 0; k < 4; k++)
            c[i].st[k][0] = c[i].st[k][1] = 0.0f;
        c[i].st[set][0] = (i & 1) ? scale : 0.0f;
        c[i].st[set][1] = (i & 2) ? scale : 0.0f;
        c[i].st[set][2] = q;
    }
}

/* The reference of that quad sampling texel (tx(x), ty(y)) with texel index f(pixel) = floor((p + 0.5) * n / 32),
   wrapped by repeat (n texels across, repeat) or clamped. */
static void
ref_tex_quad(const u32 *t, u32 n, int repeat)
{
    for (u32 y = 0; y < 32; y++)
        for (u32 x = 0; x < 32; x++) {
            u32 tx = ((2 * x + 1) * n) / 64, ty = ((2 * y + 1) * n) / 64;
            tx = repeat ? tx & 1 : (tx > 1 ? 1 : tx);
            ty = repeat ? ty & 1 : (ty > 1 ? 1 : ty);
            ref_put(x, y, t[ty * 2 + tx]);
        }
}

/* ---- E1, E2: the register file ---- */

/* The 3D registers of the chapter's map whose fields it gives, and those fields. Writes go by type-0 packets; the
   triggers and ports (SE_VF_CNTL, SE_PORT_DATA0, RE_STIPPLE_DATA, RB3D_ZPASS_ADDR, the CTLSTATs) are left out. */
static const struct {
    u16 off;
    u32 fields;
} file_regs[] = {
    { 0x1c14, 0x017707ff }, /* PP_MISC */
    { 0x1c18, 0x07ffffff }, /* PP_FOG_COLOR */
    { 0x1c1c, 0xffffffff }, /* RE_SOLID_COLOR */
    { 0x1c20, 0x3f3f3000 }, /* RB3D_BLENDCNTL */
    { 0x1c24, 0xffffffff }, /* RB3D_DEPTHOFFSET */
    { 0x1c28, 0x000f1ff8 }, /* RB3D_DEPTHPITCH */
    { 0x1c2c, 0xf777717f }, /* RB3D_ZSTENCILCNTL */
    { 0x1c38, 0xfff0707f }, /* PP_CNTL (bits 7 and 15 do not exist) */
    { 0x1c3c, 0x0000ffff }, /* RB3D_CNTL */
    { 0x1c40, 0xfffffff0 }, /* RB3D_COLOROFFSET */
    { 0x1c44, 0x07ff07ff }, /* RE_WIDTH_HEIGHT */
    { 0x1c48, 0x000f1ff8 }, /* RB3D_COLORPITCH */
    { 0x1c4c, 0xfb17ffff }, /* SE_CNTL */
    { 0x1c50, 0x04ab1f03 }, /* SE_COORD_FMT */
    { 0x1c54, 0xbfffffff }, /* PP_TXFILTER_0 */
    { 0x1c58, 0xffffffff }, /* PP_TXFORMAT_0 */
    { 0x1c5c, 0xffffffff }, /* PP_TXOFFSET_0 */
    { 0x1c60, 0x0fffffff }, /* PP_TXCBLEND_0 */
    { 0x1c64, 0x00ff9fff }, /* PP_TXABLEND_0 */
    { 0x1c68, 0xffffffff }, /* PP_TFACTOR_0 */
    { 0x1c6c, 0xbfffffff }, /* unit 1 */
    { 0x1c70, 0xffffffff },
    { 0x1c74, 0xffffffff },
    { 0x1c78, 0x0fffffff },
    { 0x1c7c, 0x00ff9fff },
    { 0x1c80, 0xffffffff },
    { 0x1c84, 0xbfffffff }, /* unit 2 */
    { 0x1c88, 0xffffffff },
    { 0x1c8c, 0xffffffff },
    { 0x1c90, 0x0fffffff },
    { 0x1c94, 0x00ff9fff },
    { 0x1c98, 0xffffffff },
    { 0x1cc8, 0x0000001f }, /* RE_STIPPLE_ADDR */
    { 0x1cd0, 0x3fffffff }, /* RE_LINE_PATTERN */
    { 0x1cd4, 0x0000ff0f }, /* RE_LINE_STATE */
    { 0x1cd8, 0x07ff07ff }, /* SCISSOR_TL_0, BR_0 to TL_2, BR_2 */
    { 0x1cdc, 0x07ff07ff },
    { 0x1ce0, 0x07ff07ff },
    { 0x1ce4, 0x07ff07ff },
    { 0x1ce8, 0x07ff07ff },
    { 0x1cec, 0x07ff07ff },
    { 0x1d04, 0xc7ff07ff }, /* PP_TEX_SIZE_n, PP_TEX_PITCH_n */
    { 0x1d08, 0x00003fe0 },
    { 0x1d0c, 0xc7ff07ff },
    { 0x1d10, 0x00003fe0 },
    { 0x1d14, 0xc7ff07ff },
    { 0x1d18, 0x00003fe0 },
    { 0x1d24, 0xffffffff }, /* PP_CUBIC_FACES_n */
    { 0x1d28, 0xffffffff },
    { 0x1d2c, 0xffffffff },
    { 0x1d38, 0xffffffff }, /* PP_CHROMA_COLOR, PP_CHROMA_MASK */
    { 0x1d3c, 0xffffffff },
    { 0x1d40, 0xffffffff }, /* PP_BORDER_COLOR_n */
    { 0x1d44, 0xffffffff },
    { 0x1d48, 0xffffffff },
    { 0x1d7c, 0xffff00ff }, /* RB3D_STENCILREFMASK */
    { 0x1d80, 0x00000f00 }, /* RB3D_ROPCNTL */
    { 0x1d84, 0xffffffff }, /* RB3D_PLANEMASK */
    { 0x1d98, 0xffffffff }, /* the viewport */
    { 0x1d9c, 0xffffffff },
    { 0x1da0, 0xffffffff },
    { 0x1da4, 0xffffffff },
    { 0x1da8, 0xffffffff },
    { 0x1dac, 0xffffffff },
    { 0x1db0, 0xffffffff }, /* SE_ZBIAS_FACTOR, SE_ZBIAS_CONSTANT */
    { 0x1db4, 0xffffffff },
    { 0x1db8, 0x000003ff }, /* SE_LINE_WIDTH */
    { 0x1dbc, 0xffffffff }, /* SE_W0_RANGE */
    { 0x1dd0, 0xffffffe0 }, /* PP_CUBIC_OFFSET_T0_0-4 */
    { 0x1dd4, 0xffffffe0 },
    { 0x1dd8, 0xffffffe0 },
    { 0x1ddc, 0xffffffe0 },
    { 0x1de0, 0xffffffe0 },
    { 0x1e00, 0xffffffe0 }, /* T1_0-4 */
    { 0x1e04, 0xffffffe0 },
    { 0x1e08, 0xffffffe0 },
    { 0x1e0c, 0xffffffe0 },
    { 0x1e10, 0xffffffe0 },
    { 0x1e14, 0xffffffe0 }, /* T2_0-4 */
    { 0x1e18, 0xffffffe0 },
    { 0x1e1c, 0xffffffe0 },
    { 0x1e20, 0xffffffe0 },
    { 0x1e24, 0xffffffe0 },
    { 0x2080, 0xf807ffff }, /* SE_VTX_FMT */
    { 0x2140, 0x00000103 }, /* SE_CNTL_STATUS */
    { 0x26c0, 0x07ff07ff }, /* RE_TOP_LEFT */
    { 0x26c4, 0x00011f1f }, /* RE_MISC */
    { 0x26f0, 0x77000000 }, /* AUX_SCISSOR_CNTL */
    { 0x3230, 0xffffffff }, /* RB3D_DEPTHCLEARVALUE */
    { 0x3234, 0xffffffff }, /* RB3D_ZMASKOFFSET */
    { 0x1810, 0xffffffff }, /* FOG_3D_TABLE_START, END, DENSITY */
    { 0x1814, 0xffffffff },
    { 0x181c, 0xffffffff },
};
#define FILE_REGS (sizeof(file_regs) / sizeof(file_regs[0]))

/* Every register of the table written pattern & fields by type-0 packets; the registers that do not read back. */
static u32
file_pass(rr *r, u32 pattern)
{
    u32 bad = 0;
    for (u32 i = 0; i < FILE_REGS; i++)
        rr_pkt0_one(r, file_regs[i].off, pattern & file_regs[i].fields);
    rr_cp_wait(r, 2000);
    for (u32 i = 0; i < FILE_REGS; i++) {
        u32 got = rd(r, file_regs[i].off) & file_regs[i].fields;
        if (got != (pattern & file_regs[i].fields)) {
            if (bad < 8)
                rr_note(r, "%04x wrote %08x read %08x (fields %08x)", file_regs[i].off, pattern & file_regs[i].fields,
                        rd(r, file_regs[i].off), file_regs[i].fields);
            bad++;
        }
    }
    return bad;
}

static void
e_reset(rr *r)
{
    if (!rr_case(r, "rreg-e-reset", "3D chapter register map: RW storage of the fields (Mesa radeon_reg.h); "
                                    "reset undefined after POST (Launchpad 272991)"))
        return;
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "the CP did not start");
        return;
    }
    rr_cp_wait(r, 2000);
    u32 nonzero = 0;
    for (u32 i = 0; i < FILE_REGS; i++) {
        u32 v = rd(r, file_regs[i].off);
        if (v) {
            if (nonzero < 16)
                rr_note(r, "%04x reads %08x before any write", file_regs[i].off, v);
            nonzero++;
        }
    }
    rr_note(r, "POST leaves the 3D context undefined (a real RV100 read 1C80h FCB4DEEFh): the values are logged");
    rr_info(r, "registers not 0 before any write", nonzero);
    rr_check(r, "registers whose fields miss pattern A5A5A5A5h", 0, file_pass(r, 0xa5a5a5a5u));
    rr_check(r, "registers whose fields miss pattern 5A5A5A5Ah", 0, file_pass(r, 0x5a5a5a5au));
    rr_check(r, "registers whose fields miss 0", 0, file_pass(r, 0));
    rr_pkt0_one(r, SE_CNTL_STATUS, r->tcl ? 0 : TCL_BYPASS);
    g3_close(r);
}

static void
e_unknown_regs(rr *r)
{
    if (!rr_case(r, "rreg-e-unknown-regs", "3D chapter register map: Catalyst 6.2 writes 1D60h, 2D64h, 3260h (trace)"))
        return;
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "the CP did not start");
        return;
    }
    static const u32 regs[3] = { UNKNOWN_1D60, UNKNOWN_2D64, UNKNOWN_3260 };
    rr_note(r, "their meaning and read-back are open (the doc's Open hardware checks): values logged");
    for (u32 i = 0; i < 3; i++) {
        char w[64];
        rr_cp_wait(r, 2000);
        rr_sprintf(w, sizeof(w), "%04x before any write", regs[i]);
        rr_info(r, w, rd(r, regs[i]));
        rr_pkt0_one(r, regs[i], 0x5a5a1234u + i);
        rr_cp_wait(r, 2000);
        rr_sprintf(w, sizeof(w), "%04x after writing %08x", regs[i], 0x5a5a1234u + i);
        rr_info(r, w, rd(r, regs[i]));
        rr_pkt0_one(r, regs[i], 0);
    }
    g3_close(r);
}

/* ---- E3-E11: vertex formats ---- */

static void
e_vtx_order(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-order", "3D chapter Vertex format: X Y, Z, W0, PKCOLOR in that order, not bit order "
                                        "(Catalyst 6.2 80004087h, Mesa radeon_maos_vbtmp.h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    /* XY times W0 (SE_COORD_FMT 2: Z arrives divided, XY not; W0 is 1/W): X 2x the screen, W0 0.5, Z 0.25 */
    g3_depth(r, &g, 0, ZS_TEST(F_ALWAYS) | ZS_WRITE);
    rb3d(r, &g, RB_Z);
    reg(r, SE_COORD_FMT, CF_Z_PRE);
    gv          v[3];
    const float scr[6] = { 4, 4, 60, 4, 4, 60 };
    for (u32 i = 0; i < 3; i++) {
        gv_at(&v[i], 2.0f * scr[2 * i], 2.0f * scr[2 * i + 1], 0xff00ff00u);
        v[i].w = 0.5f;
        v[i].z = 0.25f;
    }
    g3_draw(r, OP_IMMD, VF_Z | VF_W0 | VF_PKCOLOR, VF_IMMD | PRIM_TRIS, v, 3);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(scr, 0xff00ff00u);
    ref_check(r, &g, "x-y-z-w0-c");
    rr_note(r, "16-bit depth stores Z x FFFFh (3D chapter Depth and stencil values; 0.5 gives 7FFEh-8000h)");
    zcheck(r, &g, 10, 10, 0x3fff, 2);
    zcheck(r, &g, 30, 20, 0x3fff, 2);
    g3_close(r);
}

static void
e_vtx_fpcolor(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-fpcolor", "3D chapter Vertex format: FPCOLOR R G B, FPALPHA, floats 0.0-1.0 "
                                          "(Mesa r100; 7189 OpenGL 80000006h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float col[3][4] = {
        { 1,    0,     1,     0    },
        { 0,    1,     0,     1    },
        { 0.5f, 0.25f, 0.75f, 0.5f }
    };
    gv c[4];
    ref_begin(&g.c, 0);
    for (u32 q = 0; q < 3; q++) {
        float x0 = -0.5f + 20.0f * (float) q;
        for (u32 i = 0; i < 4; i++) {
            gv_at(&c[i], (i & 1) ? x0 + 16.0f : x0, (i & 2) ? 47.5f : 7.5f, 0);
            for (u32 k = 0; k < 4; k++)
                c[i].fc[k] = col[q][k];
        }
        g3_quad(r, VF_Z | VF_W0 | VF_FPCOLOR | VF_FPALPHA, c);
        ref_rect(x0, 7.5f, x0 + 16.0f, 47.5f,
                 argb(byte_of(col[q][3] * 255.0f), byte_of(col[q][0] * 255.0f), byte_of(col[q][1] * 255.0f),
                      byte_of(col[q][2] * 255.0f)));
    }
    g3_sync(r);
    rr_note(r, "0.0 and 1.0 exact; 0.5, 0.25, 0.75 within a step (the float to byte rounding is not documented)");
    ref_near(r, &g, "fpcolor", 1);
    g3_close(r);
}

static void
e_vtx_pkcolor(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-pkcolor", "3D chapter VF_CNTL COLOR_ORDER: 0 B G R A from bit 0, 1 R G B A "
                                          "(Mesa radeon_reg.h; 7189 trace)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    gv c[4];
    ref_begin(&g.c, 0);
    for (u32 o = 0; o < 2; o++) {
        float x0 = -0.5f + 32.0f * (float) o;
        for (u32 i = 0; i < 4; i++)
            gv_at(&c[i], (i & 1) ? x0 + 24.0f : x0, (i & 2) ? 39.5f : 7.5f, 0x80112233u);
        gv v[6] = { c[0], c[1], c[2], c[1], c[3], c[2] };
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS | (o ? VF_RGBA : 0), v, 6);
        ref_rect(x0, 7.5f, x0 + 24.0f, 39.5f, o ? 0x80332211u : 0x80112233u);
    }
    g3_sync(r);
    ref_check(r, &g, "bgra-rgba");
    g3_close(r);
}

static void
e_vtx_pkspec(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-pkspec", "3D chapter Specular, fog: PKSPEC's alpha the fog factor (source 3), its RGB "
                                         "added under SPECULAR_ENABLE (SDK RadeonFog; Mesa radeon_swtcl.c)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    /* fog towards blue by the specular alpha: 0 all fog, FFh none, 80h half (PP_FOG_COLOR 060000FFh) */
    reg(r, PP_CNTL, PP_FOG);
    reg(r, PP_FOG_COLOR, 0x060000ffu);
    static const u32 fog[3] = { 0x00000000u, 0xff000000u, 0x80000000u };
    ref_begin(&g.c, 0);
    for (u32 q = 0; q < 3; q++) {
        gv    c[4];
        float x0 = -0.5f + 20.0f * (float) q;
        for (u32 i = 0; i < 4; i++) {
            gv_at(&c[i], (i & 1) ? x0 + 16.0f : x0, (i & 2) ? 31.5f : 7.5f, 0xffff0000u);
            c[i].s = fog[q];
        }
        g3_quad(r, FMT_D3D, c);
        float f = (float) (fog[q] >> 24) / 255.0f;
        ref_rect(x0, 7.5f, x0 + 16.0f, 31.5f, argb(255, byte_of(255.0f * f), 0, byte_of(255.0f * (1.0f - f))));
    }
    /* then the specular RGB added: FF102030h + 00204060h */
    reg(r, PP_CNTL, PP_SPECULAR);
    gv c[4];
    for (u32 i = 0; i < 4; i++) {
        gv_at(&c[i], (i & 1) ? 47.5f : -0.5f, (i & 2) ? 59.5f : 39.5f, 0xff102030u);
        c[i].s = 0xff204060u;
    }
    g3_quad(r, FMT_D3D, c);
    ref_rect(-0.5f, 39.5f, 47.5f, 59.5f, 0xff306090u);
    g3_sync(r);
    ref_near(r, &g, "fog-and-specular", 1);
    g3_close(r);
}

static void
e_vtx_fpspec(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-fpspec", "3D chapter Vertex format: FPSPEC, FPFOG after PKCOLOR (model: bit order; "
                                         "no driver uses them)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    /* black diffuse, green FPSPEC, FPFOG 1: under SPECULAR_ENABLE green, if the fields sit where the doc puts them */
    reg(r, PP_CNTL, PP_SPECULAR | PP_FOG);
    reg(r, PP_FOG_COLOR, 0x060000ffu);
    gv c[4];
    for (u32 i = 0; i < 4; i++) {
        gv_at(&c[i], (i & 1) ? 47.5f : 7.5f, (i & 2) ? 47.5f : 7.5f, 0xff000000u);
        c[i].fs[0] = 0.0f;
        c[i].fs[1] = 1.0f;
        c[i].fs[2] = 0.0f;
        c[i].ff    = 1.0f;
    }
    g3_quad(r, VF_Z | VF_W0 | VF_PKCOLOR | VF_FPSPEC | VF_FPFOG, c);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_rect(7.5f, 7.5f, 47.5f, 47.5f, 0xff00ff00u);
    rr_note(r, "the place of FPSPEC and FPFOG is open on hardware (the doc's Open hardware checks): logged");
    rr_info(r, "pixels unlike the doc's order (green inside, 0 outside)", count_off(r, &g));
    rr_info(r, "pixel (20,20)", rr_px(r, &g.c, 20, 20));
    g3_close(r);
}

static void
e_vtx_st(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-st", "3D chapter Vertex format and Setup: ST0-ST2 and Q0-Q2 in place; q' = q/W read "
                                     "under PERSPECTIVE_ENABLE; set 1's Q only with TEX1_W_ROUTING (Mesa r100)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    u32 tex = tex2x2(r, tex_rgbw);
    static const struct {
        const char *what;
        u32         fmt, set;
        float       q;
        u32         coord;
        u32         n; /* texel widths across the quad the reference reads */
    } t[] = {
        { "st0",           VF_ST0,                           0, 1.0f, 0,          2 },
        { "st1",           VF_ST0 | VF_ST1,                  1, 1.0f, 0,          2 },
        { "st2",           VF_ST0 | VF_ST1 | VF_ST2,         2, 1.0f, 0,          2 },
        { "q0",            VF_ST0 | VF_Q0,                   0, 2.0f, 0,          2 },
        { "q1-routed",     VF_ST0 | VF_ST1 | VF_Q1,          1, 2.0f, CF_TEX1_Q1, 2 },
        { "q1-not-routed", VF_ST0 | VF_ST1 | VF_Q1,          1, 2.0f, 0,          4 },
        { "q2",            VF_ST0 | VF_ST1 | VF_ST2 | VF_Q2, 2, 2.0f, 0,          2 },
    };
    for (u32 k = 0; k < sizeof(t) / sizeof(t[0]); k++) {
        gv c[4];
        g3_clear(r, &g, 0);
        reg(r, SE_COORD_FMT, CF_XY_PRE | CF_Z_PRE | t[k].coord);
        unit0(r, tex, t[k].set, 2);
        /* S and T run 0 to q: divided by q they run 0 to 1 */
        tex_corners(c, t[k].set, t[k].q, t[k].q);
        g3_quad(r, VF_Z | VF_W0 | VF_PKCOLOR | t[k].fmt, c);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tex_quad(tex_rgbw, t[k].n, 0);
        ref_check(r, &g, t[k].what);
    }
    g3_close(r);
}

static void
e_vtx_st3(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-st3", "3D chapter Vertex format: ST3, Q3 after the sets (Catalyst 6.2 orders); weights "
                                      "after W0 and XY1 Z1 W1 after the sets inferred"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    /* two triangles of 8-dword vertices (X Y Z W0 C S3 T3 Q3): the second lands right only if ST3 and Q3 take three
       dwords after the colour */
    static const float a[6] = { 4, 4, 30, 4, 4, 30 }, b[6] = { 60, 34, 60, 60, 34, 60 };
    gv                 v[6];
    for (u32 i = 0; i < 3; i++) {
        gv_at(&v[i], a[2 * i], a[2 * i + 1], 0xffff0000u);
        gv_at(&v[3 + i], b[2 * i], b[2 * i + 1], 0xff0000ffu);
    }
    for (u32 i = 0; i < 6; i++) {
        v[i].st[3][0] = 123.0f;
        v[i].st[3][1] = -7.0f;
        v[i].st[3][2] = 0.25f;
        v[i].wt       = 0.75f;
        v[i].xy1[0]   = 1000.0f;
        v[i].xy1[1]   = -1000.0f;
        v[i].z1       = 0.125f;
        v[i].w1       = 3.0f;
    }
    g3_draw(r, OP_IMMD, VF_Z | VF_W0 | VF_PKCOLOR | VF_ST3 | VF_Q3, VF_IMMD | PRIM_TRIS, v, 6);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(a, 0xffff0000u);
    ref_tri(b, 0xff0000ffu);
    ref_check(r, &g, "st3-q3");

    /* a blend weight beside W0, and XY1 Z1 W1 after the sets: positions inferred (TCL inputs) */
    rr_note(r, "weights after W0 and XY1, Z1, W1 after the sets are inferred (TCL inputs): logged");
    g3_clear(r, &g, 0);
    g3_draw(r, OP_IMMD, VF_Z | VF_W0 | VF_WEIGHT1 | VF_PKCOLOR, VF_IMMD | PRIM_TRIS, v, 6);
    g3_sync(r);
    rr_info(r, "weight: pixels unlike the doc's order", count_off(r, &g));
    g3_clear(r, &g, 0);
    g3_draw(r, OP_IMMD, VF_Z | VF_W0 | VF_PKCOLOR | VF_XY1 | VF_Z1 | VF_W1, VF_IMMD | PRIM_TRIS, v, 6);
    g3_sync(r);
    rr_info(r, "xy1-z1-w1: pixels unlike the doc's order", count_off(r, &g));
    g3_close(r);
}

static void
e_vtx_defaults(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vtx-defaults", "3D chapter Setup: W0 1.0 when absent (7189 OpenGL 80000006h under "
                                           "SE_COORD_FMT 04010000h); Q 1 when absent (XP in-box 80000089h with "
                                           "PERSPECTIVE_ENABLE); colour and array dwords open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float tri[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], tri[2 * i], tri[2 * i + 1], 0xff00ff00u);

    /* no W0, W0 is W, XY divided by the SE: W 1 leaves them */
    reg(r, SE_COORD_FMT, 0x04010000u);
    g3_draw(r, OP_IMMD, VF_Z | VF_PKCOLOR, VF_IMMD | PRIM_TRIS, v, 3);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(tri, 0xff00ff00u);
    ref_check(r, &g, "no-w0");

    /* no Q0 under PERSPECTIVE_ENABLE, W0 (1/W) 0.5: s' = s/2, q' = 1/2 */
    g3_clear(r, &g, 0);
    reg(r, SE_COORD_FMT, CF_XY_PRE | CF_Z_PRE);
    unit0(r, tex2x2(r, tex_rgbw), 0, 2);
    gv c[4];
    tex_corners(c, 0, 1.0f, 1.0f);
    for (u32 i = 0; i < 4; i++)
        c[i].w = 0.5f;
    g3_quad(r, VF_Z | VF_W0 | VF_PKCOLOR | VF_ST0, c);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tex_quad(tex_rgbw, 2, 0);
    ref_check(r, &g, "no-q0");

    /* no colour; an array short of the format: open */
    rr_note(r, "a vertex without colour and array dwords past the arrays are model choices (white, 0): logged");
    g3_clear(r, &g, 0);
    reg(r, PP_CNTL, 0);
    g3_draw(r, OP_IMMD, VF_Z | VF_W0, VF_IMMD | PRIM_TRIS, v, 3);
    g3_sync(r);
    rr_info(r, "no colour: pixel (10,10)", rr_px(r, &g.c, 10, 10));
    g3_clear(r, &g, 0);
    u32 size, off = g3_array(r, VF_Z, v, 3, &size, 0); /* X Y Z: 3 dwords of the 5 below */
    g3_vbpntr1(r, off, size);
    body[0] = VF_Z | VF_W0 | VF_PKCOLOR;
    body[1] = VF_LIST | PRIM_TRIS | (3u << 16);
    rr_pkt3(r, OP_VBUF, 2, body);
    g3_sync(r);
    rr_info(r, "array short of W0 and colour: pixel (10,10)", rr_px(r, &g.c, 10, 10));
    g3_close(r);
}

/* MAOS and RADEON_MODE: MAOS clear draws as Catalyst's OpenGL 0174h does; RADEON_MODE 0 is open. Late in the block:
   a Rage 128 format may read the packet otherwise. */
static void
e_vf_mode(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vf-mode", "3D chapter VF_CNTL: MAOS clear in Catalyst 6.2 OpenGL 0174h and 25h; "
                                      "RADEON_MODE 0 the Rage 128 format (Mesa header), open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float tri[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], tri[2 * i], tri[2 * i + 1], 0xff00ff00u);
    g3_draw(r, OP_IMMD, FMT_D3D, (VF_IMMD & ~VF_MAOS) | PRIM_TRIS, v, 3);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(tri, 0xff00ff00u);
    ref_check(r, &g, "maos-clear");
    g3_clear(r, &g, 0);
    rr_note(r, "RADEON_MODE 0 selects the Rage 128 compatible format, not described: logged");
    g3_draw(r, OP_IMMD, FMT_D3D, (VF_IMMD & ~VF_RADEON) | PRIM_TRIS, v, 3);
    if (!g3_sync(r)) {
        rr_engine_reset(r);
        rr_cp_start(r, 4096);
    }
    rr_info(r, "radeon-mode-0: pixels unlike the Radeon format's triangle", count_off(r, &g));
    g3_close(r);
}

/* ---- E12-E21: primitives and walks ---- */

static void
e_prim_point(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-prim-point", "3D chapter Primitive types: POINT_LIST a point each, one pixel (no register "
                                         "sets a size, Mesa); Direct3D and OpenGL pixel centres"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float pt[6] = { 10, 10, 20, 30, 40, 5 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], pt[2 * i], pt[2 * i + 1], 0xffffff00u);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_POINTS, v, 3);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 i = 0; i < 3; i++)
        ref_put((u32) pt[2 * i], (u32) pt[2 * i + 1], 0xffffff00u);
    ref_check(r, &g, "points-d3d");
    /* OpenGL centres: points at x.5 light pixel x */
    g3_clear(r, &g, 0);
    reg(r, SE_CNTL, SE_D3D | SE_GL_CENTRE);
    for (u32 i = 0; i < 3; i++) {
        v[i].x += 0.5f;
        v[i].y += 0.5f;
    }
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_POINTS, v, 3);
    g3_sync(r);
    ref_check(r, &g, "points-gl");
    g3_close(r);
}

static void
e_prim_tri(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-prim-tri", "3D chapter Primitive types: TRI_LIST triples (Mesa r100; Cat 6.2 trace)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[12] = { 4, 4, 30, 4, 4, 40, 60, 10, 60, 60, 20, 60 };
    gv                 v[6];
    for (u32 i = 0; i < 6; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], i < 3 ? 0xffff0000u : 0xff00ff00u);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 6);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(t, 0xffff0000u);
    ref_tri(t + 6, 0xff00ff00u);
    ref_check(r, &g, "tri-list");
    g3_close(r);
}

/* A primitive's triangles drawn flat from their last vertex, so each shows whose it is. */
#define SE_FLAT_LAST ((SE_D3D & ~(SE_DIFFUSE(3) | SE_ALPHA(3))) | SE_FLAT_VTX(3) | SE_DIFFUSE(1) | SE_ALPHA(1))

static const u32 five[5] = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffff00u, 0xff00ffffu };

static void
e_prim_fan(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-prim-fan", "3D chapter Primitive types: TRI_FAN (0, i, i+1) (Mesa r100)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float p[10] = { 8, 8, 56, 8, 56, 32, 32, 56, 8, 56 };
    gv                 v[5];
    for (u32 i = 0; i < 5; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], five[i]);
    reg(r, SE_CNTL, SE_FLAT_LAST);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_FAN, v, 5);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 i = 1; i + 1 < 5; i++) {
        float t[6] = { p[0], p[1], p[2 * i], p[2 * i + 1], p[2 * i + 2], p[2 * i + 3] };
        ref_tri(t, five[i + 1]);
    }
    ref_check(r, &g, "fan");
    g3_close(r);
}

static void
e_prim_strip(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-prim-strip", "3D chapter Primitive types: TRI_STRIP (i, i+1, i+2), odd (i+1, i, i+2) "
                                         "(Mesa r100); odd triangles keep the winding (Mesa culls GL strips)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float p[10] = { 8, 8, 8, 56, 32, 8, 32, 56, 56, 8 };
    gv                 v[5];
    for (u32 i = 0; i < 5; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], five[i]);
    reg(r, SE_CNTL, SE_FLAT_LAST);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_STRIP, v, 5);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 i = 0; i + 2 < 5; i++) {
        u32   a = i + (i & 1), b = i + 1 - (i & 1), c = i + 2;
        float t[6] = { p[2 * a], p[2 * a + 1], p[2 * b], p[2 * b + 1], p[2 * c], p[2 * c + 1] };
        ref_tri(t, five[c]);
    }
    ref_check(r, &g, "strip");
    /* back faces culled, then front faces: the triangles all wind alike, clockwise being
       front all are backs, so none drawn, then all (Mesa radeon_swtcl.c hw_prim,
       radeon_state.c radeonFrontFace) */
    const u32 all = count_not(r, &g, 0);
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, SE_FLAT_LAST & ~(k ? SE_FFACE(3) : SE_BFACE(3)));
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_STRIP, v, 5);
        g3_sync(r);
        rr_check(r, k ? "fronts culled: pixels drawn" : "backs culled: pixels drawn", k ? all : 0,
                 count_not(r, &g, 0));
    }
    g3_close(r);
}

static void
e_prim_rect(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-prim-rect", "3D chapter Rectangle lists: three corners in the drivers' orders (DRM, XP "
                                        "in-box, 7189, xf86-video-ati); attributes linear (d = a + b - e)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    const float x1 = 7.5f, y1 = 5.5f, x2 = 39.5f, y2 = 29.5f;
    const float order[4][6] = {
        { x1, y1, x1, y2, x2, y2 }, /* Linux DRM depth clear */
        { x2, y1, x1, y1, x1, y2 }, /* XP in-box Direct3D */
        { x1, y1, x1, y2, x2, y1 }, /* 7189 OpenGL box clear */
        { x1, y2, x2, y2, x2, y1 }, /* xf86-video-ati EXA and Xv */
    };
    static const char *name[4] = { "drm", "xp-inbox", "7189", "xf86" };
    ref_begin(&g.c, 0);
    ref_rect(x1, y1, x2, y2, 0xffff00ffu);
    for (u32 o = 0; o < 4; o++) {
        gv v[3];
        g3_clear(r, &g, 0);
        for (u32 i = 0; i < 3; i++)
            gv_at(&v[i], order[o][2 * i], order[o][2 * i + 1], 0xffff00ffu);
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_RECTS, v, 3);
        g3_sync(r);
        ref_check(r, &g, name[o]);
    }
    /* Gouraud corners in the DRM's order: (x1,y1) black, (x1,y2) green, (x2,y2) yellow; red grows with x, green
       with y, the fourth corner red */
    gv v[3];
    g3_clear(r, &g, 0);
    gv_at(&v[0], x1, y1, 0xff000000u);
    gv_at(&v[1], x1, y2, 0xff00ff00u);
    gv_at(&v[2], x2, y2, 0xffffff00u);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_RECTS, v, 3);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 y = 0; y < 64; y++)
        for (u32 x = 0; x < 64; x++)
            if ((float) x > x1 && (float) x < x2 && (float) y > y1 && (float) y < y2) {
                u32 red = byte_of(255.0f * ((float) x - x1) / (x2 - x1));
                ref_put(x, y, argb(255, red, byte_of(255.0f * ((float) y - y1) / (y2 - y1)), 0));
            }
    ref_near(r, &g, "linear-attributes", 3);
    g3_close(r);
}

static void
e_walk_ind(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-walk-ind", "3D chapter Indices and arrays: WALK 1, 16-bit indices two a dword, the first "
                                       "in [15:0] (Mesa EMIT_TWO_ELTS; 7189 trace)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float p[10] = { 4, 4, 60, 4, 4, 60, 60, 60, 32, 32 };
    static const u16   ix[6] = { 0, 1, 4, 2, 4, 3 };
    gv                 v[5];
    for (u32 i = 0; i < 5; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], five[i]);
    reg(r, SE_CNTL, SE_FLAT_LAST);
    u32 size, off = g3_array(r, FMT_D3D, v, 5, &size, 0);
    g3_vbpntr1(r, off, size);
    body[0] = FMT_D3D;
    body[1] = VF_INDEXED | PRIM_TRIS | (6u << 16);
    u32 n   = 2 + pack_indices(body + 2, ix, 6);
    rr_pkt3(r, OP_INDX, n, body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 k = 0; k < 6; k += 3) {
        float t[6];
        for (u32 j = 0; j < 3; j++) {
            t[2 * j]     = p[2 * ix[k + j]];
            t[2 * j + 1] = p[2 * ix[k + j] + 1];
        }
        ref_tri(t, five[ix[k + 2]]);
    }
    ref_check(r, &g, "indexed");
    g3_close(r);
}

static void
e_walk_list(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-walk-list", "3D chapter VF_CNTL: WALK 2 the arrays' vertices in order, NUM_VERTICES of "
                                        "them (Mesa radeonEmitVbufPrim)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[12] = { 4, 4, 30, 4, 4, 40, 60, 10, 60, 60, 20, 60 };
    gv                 v[6];
    for (u32 i = 0; i < 6; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], i < 3 ? 0xffff0000u : 0xff00ff00u);
    u32 size, off = g3_array(r, FMT_D3D, v, 6, &size, 0);
    for (u32 k = 0; k < 2; k++) {
        u32 n = k ? 6 : 3;
        g3_clear(r, &g, 0);
        g3_vbpntr1(r, off, size);
        body[0] = FMT_D3D;
        body[1] = VF_LIST | PRIM_TRIS | (n << 16);
        rr_pkt3(r, OP_VBUF, 2, body);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tri(t, 0xffff0000u);
        if (k)
            ref_tri(t + 6, 0xff00ff00u);
        ref_check(r, &g, k ? "six" : "three-of-six");
    }
    g3_close(r);
}

/* ---- E22-E29: draw packets ---- */

/* The 3D chapter's first triangle, word for word: RGB565, 256 pixels a row, the window to (255, 255). */
static const u32 first_tri[20] = {
    0x80000049,
    0x000301b4,
    0x41200000,
    0x41200000,
    0x3f000000,
    0x3f800000,
    0xff00ff00,
    0xff000000,
    0x42480000,
    0x41200000,
    0x3f000000,
    0x3f800000,
    0xff00ff00,
    0xff000000,
    0x41200000,
    0x42480000,
    0x3f000000,
    0x3f800000,
    0xff00ff00,
    0xff000000,
};

static int
first_triangle(rr *r, g3 *g, u32 op)
{
    if (!g3_open(r, g, 256, 64, CFMT_RGB565))
        return 0;
    rr_clear(r, &g->c, 0x1234);
    reg(r, RE_WIDTH_HEIGHT, 0x00ff00ff);
    rr_pkt3(r, op, 20, first_tri);
    rr_cp_wait(r, 2000);
    rr_check(r, "CP_RB_RPTR at the packet's end", r->wptr, rd(r, CP_RB_RPTR) & (r->ring_dw - 1));
    g3_sync(r);
    return 1;
}

static void
e_pkt_29(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-29", "3D chapter First triangle from reset: PACKET3 29h C0132900h, (10,10) (50,10) "
                                     "(10,50) green; Catalyst 6.2 trace"))
        return;
    if (!first_triangle(r, &g, OP_IMMD))
        return;
    static const u32 on[3][2] = {
        { 20, 20 },
        { 10, 10 },
        { 48, 10 }
    },
                     off[3][2] = { { 45, 45 }, { 9, 20 }, { 20, 9 } };
    for (u32 i = 0; i < 3; i++) {
        char w[48];
        rr_sprintf(w, sizeof(w), "pixel (%u,%u)", on[i][0], on[i][1]);
        rr_check(r, w, 0x07e0, rr_px(r, &g.c, on[i][0], on[i][1]));
        rr_sprintf(w, sizeof(w), "pixel (%u,%u) kept", off[i][0], off[i][1]);
        rr_check(r, w, 0x1234, rr_px(r, &g.c, off[i][0], off[i][1]));
    }
    static const float t[6] = { 10, 10, 50, 10, 10, 50 };
    ref_begin(&g.c, 0x1234);
    ref_tri(t, 0x07e0);
    ref_check(r, &g, "first-triangle");
    g3_close(r);
}

static void
e_pkt_25(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-25", "3D chapter Draw packets: 25h laid out as 29h (Catalyst 6.2 OpenGL, 7189 traces)"))
        return;
    if (!first_triangle(r, &g, OP_DRAW_25))
        return;
    static const float t[6] = { 10, 10, 50, 10, 10, 50 };
    ref_begin(&g.c, 0x1234);
    ref_tri(t, 0x07e0);
    rr_note(r, "what 25h does that 29h does not is unknown; the traced draws read alike");
    ref_check(r, &g, "first-triangle-25h");
    g3_close(r);
}

/* Twelve arrays of one dword each, strides 1 to 3 dwords, give Catalyst's 800005C9h vertex (X Y Z RHW C Spec S0 T0
   S1 T1 S2 T2); then three arrays, an odd count, as the 7189 splits position and colour. */
static void
e_pkt_2f(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-2f", "3D chapter Indices and arrays: 3D_LOAD_VBPNTR, count, size/stride pairs, "
                                     "addresses, up to 12 arrays (DRM); 7189 trace"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6] = { 6, 6, 58, 10, 10, 58 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++) {
        gv_at(&v[i], t[2 * i], t[2 * i + 1], 0xff8040c0u);
        for (u32 k = 0; k < 3; k++)
            v[i].st[k][0] = v[i].st[k][1] = 0.5f;
    }
    const u32 fmt = 0x800005c9u;
    u32       d[3][16], m = 0;
    for (u32 i = 0; i < 3; i++)
        m = enc(d[i], fmt, &v[i]);
    u32 p[1 + 18] = { 12 }, n = 1;
    for (u32 a = 0; a < 12; a += 2) {
        u32 s0 = 1 + a % 3, s1 = 1 + (a + 1) % 3;
        u32 o0 = rr_alloc(r, 64, 16), o1 = rr_alloc(r, 64, 16);
        for (u32 i = 0; i < 3; i++) {
            vwr32(r, o0 + 4 * s0 * i, d[i][a]);
            vwr32(r, o1 + 4 * s1 * i, d[i][a + 1]);
        }
        p[n++] = 1 | (s0 << 8) | (1u << 16) | (s1 << 24);
        p[n++] = rr_mc(r, o0);
        p[n++] = rr_mc(r, o1);
    }
    rr_note(r, "vertex of %u dwords from 12 arrays", m);
    rr_pkt3(r, OP_VBPNTR, n, p);
    body[0] = fmt;
    body[1] = VF_LIST | PRIM_TRIS | (3u << 16);
    rr_pkt3(r, OP_VBUF, 2, body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(t, 0xff8040c0u);
    ref_check(r, &g, "twelve-arrays");

    /* three arrays: X Y Z W0 (4 dwords, stride 5), C (1, stride 2), Spec (1, stride 1) */
    g3_clear(r, &g, 0);
    u32 o[3] = { rr_alloc(r, 64, 16), rr_alloc(r, 64, 16), rr_alloc(r, 64, 16) };
    for (u32 i = 0; i < 3; i++) {
        u32 e[8];
        v[i].c = 0xff20a060u;
        enc(e, FMT_D3D, &v[i]);
        for (u32 k = 0; k < 4; k++)
            vwr32(r, o[0] + 4 * (5 * i + k), e[k]);
        vwr32(r, o[1] + 4 * 2 * i, e[4]);
        vwr32(r, o[2] + 4 * i, e[5]);
    }
    u32 q[6] = { 3, 4 | (5u << 8) | (1u << 16) | (2u << 24), rr_mc(r, o[0]), rr_mc(r, o[1]), 1 | (1u << 8),
                 rr_mc(r, o[2]) };
    rr_pkt3(r, OP_VBPNTR, 6, q);
    body[0] = FMT_D3D;
    body[1] = VF_LIST | PRIM_TRIS | (3u << 16);
    rr_pkt3(r, OP_VBUF, 2, body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(t, 0xff20a060u);
    ref_check(r, &g, "three-arrays");
    g3_close(r);
}

static void
e_pkt_28(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-28", "3D chapter Draw packets: 28h VTX_FMT, VF_CNTL, indices for WALK 1; Mesa's one "
                                     "array (radeonEmitAOS); 7189 OpenGL WALK 1"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float p[10] = { 4, 4, 60, 4, 4, 60, 60, 60, 32, 32 };
    static const u16   ix[6] = { 3, 1, 4, 0, 2, 4 };
    gv                 v[5];
    for (u32 i = 0; i < 5; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], five[i]);
    reg(r, SE_CNTL, SE_FLAT_LAST);
    u32 size, off = g3_array(r, FMT_D3D, v, 5, &size, 0);
    /* WALK 2: vertices 0, 1, 2 */
    g3_vbpntr1(r, off, size);
    body[0] = FMT_D3D;
    body[1] = VF_LIST | PRIM_TRIS | (3u << 16);
    rr_pkt3(r, OP_VBUF, 2, body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(p, five[2]);
    ref_check(r, &g, "walk-list");
    /* WALK 1 with indices in 28h */
    g3_clear(r, &g, 0);
    g3_vbpntr1(r, off, size);
    body[1] = VF_INDEXED | PRIM_TRIS | (6u << 16);
    rr_pkt3(r, OP_VBUF, 2 + pack_indices(body + 2, ix, 6), body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 k = 0; k < 6; k += 3) {
        float t[6];
        for (u32 j = 0; j < 3; j++) {
            t[2 * j]     = p[2 * ix[k + j]];
            t[2 * j + 1] = p[2 * ix[k + j] + 1];
        }
        ref_tri(t, five[ix[k + 2]]);
    }
    ref_check(r, &g, "walk-indices");
    g3_close(r);
}

static void
e_pkt_2a(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-2a", "3D chapter Draw packets: 2Ah VTX_FMT, VF_CNTL (WALK 1), indices; count 2 + "
                                     "ceil(n/2) (Mesa; 7189 Direct3D)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float p[10] = { 4, 4, 60, 4, 4, 60, 60, 60, 32, 32 };
    static const u16   ix[3] = { 3, 2, 4 };
    gv                 v[5];
    for (u32 i = 0; i < 5; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], five[i]);
    reg(r, SE_CNTL, SE_FLAT_LAST);
    u32 size, off = g3_array(r, FMT_D3D, v, 5, &size, 0);
    g3_vbpntr1(r, off, size);
    body[0] = FMT_D3D;
    body[1] = VF_INDEXED | PRIM_TRIS | (3u << 16);
    u32 n   = 2 + pack_indices(body + 2, ix, 3);
    body[3] |= 0xabcd0000u; /* the odd index's unused half */
    rr_pkt3(r, OP_INDX, n, body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    float t[6] = { p[6], p[7], p[4], p[5], p[8], p[9] };
    ref_tri(t, five[4]);
    ref_check(r, &g, "three-indices");
    g3_close(r);
}

static void
e_pkt_23(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-23", "3D chapter Draw packets: 23h [0] address of whole vertices, [1] count (0 in "
                                     "Mesa 7.7.1's trace), [2] VTX_FMT, [3] VF_CNTL, [4..] indices"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float p[10] = { 4, 4, 60, 4, 4, 60, 60, 60, 32, 32 };
    static const u16   ix[3] = { 1, 3, 4 };
    gv                 v[5];
    for (u32 i = 0; i < 5; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], five[i]);
    reg(r, SE_CNTL, SE_FLAT_LAST);
    u32 size, off = g3_array(r, FMT_D3D, v, 5, &size, 0);
    body[0] = rr_mc(r, off);
    body[1] = 0;
    body[2] = FMT_D3D;
    body[3] = VF_LIST | PRIM_TRIS | (3u << 16);
    rr_pkt3(r, OP_GEN_INDX, 4, body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(p, five[2]);
    ref_check(r, &g, "listed");
    g3_clear(r, &g, 0);
    body[3] = VF_INDEXED | PRIM_TRIS | (3u << 16);
    rr_pkt3(r, OP_GEN_INDX, 4 + pack_indices(body + 4, ix, 3), body);
    g3_sync(r);
    ref_begin(&g.c, 0);
    float t[6] = { p[2], p[3], p[6], p[7], p[8], p[9] };
    ref_tri(t, five[4]);
    ref_check(r, &g, "indexed");
    g3_close(r);
}

static void
e_pkt_26(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-26", "3D chapter Draw packets: 26h WAIT_FOR_IDLE, which the DRM lets through "
                                     "(radeon_check_and_fixup_packet3); what it waits for is open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_tri(r, 4, 4, 30, 4, 4, 30, 0.5f, 0xffff0000u);
    u32 zero = 0;
    rr_pkt3(r, OP_IDLE, 1, &zero);
    g3_tri(r, 60, 34, 60, 60, 34, 60, 0.5f, 0xff0000ffu);
    rr_pkt0_one(r, SCRATCH_REG0 + 8, 0x52522600u);
    g3_sync(r);
    rr_check(r, "SCRATCH_REG2 written after the packet", 0x52522600u, rd(r, SCRATCH_REG0 + 8));
    static const float a[6] = { 4, 4, 30, 4, 4, 30 }, b[6] = { 60, 34, 60, 60, 34, 60 };
    ref_begin(&g.c, 0);
    ref_tri(a, 0xffff0000u);
    ref_tri(b, 0xff0000ffu);
    ref_check(r, &g, "draws-either-side");
    g3_close(r);
}

/* ---- E30-E33: SE_COORD_FMT ---- */

static void
e_coord_w0(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-coord-w0",
                 "3D chapter SE_COORD_FMT and Setup: rhw = bit 16 ? 1/W0 : W0; x' = bit 0 ? x : x rhw; z' = bit 1 "
                 "? z : z rhw (Mesa radeon_reg.h; traced 3 and 04010000h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, ZS_TEST(F_ALWAYS) | ZS_WRITE);
    rb3d(r, &g, RB_Z);
    static const float scr[6] = { 4, 4, 60, 4, 4, 60 };
    static const struct {
        const char *what;
        u32         coord;
        float       xs, w;
        u32         zwant; /* Z 0.5 as stored: 0.5 rhw or 0.5, times FFFFh */
    } t[] = {
        { "w0-is-w",     CF_W0_IS_W,            2.0f, 2.0f,  0x3fff },
        { "w0-is-rhw",   0,                     2.0f, 0.5f,  0x3fff },
        { "xy-pre-mult", CF_XY_PRE,             1.0f, 0.25f, 0x1fff },
        { "z-pre-mult",  CF_W0_IS_W | CF_Z_PRE, 2.0f, 2.0f,  0x7fff },
    };
    for (u32 k = 0; k < sizeof(t) / sizeof(t[0]); k++) {
        gv v[3];
        g3_clear(r, &g, 0);
        reg(r, SE_COORD_FMT, t[k].coord);
        for (u32 i = 0; i < 3; i++) {
            gv_at(&v[i], t[k].xs * scr[2 * i], t[k].xs * scr[2 * i + 1], 0xff00ff00u);
            v[i].w = t[k].w;
        }
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 3);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tri(scr, 0xff00ff00u);
        ref_check(r, &g, t[k].what);
        zcheck(r, &g, 10, 10, t[k].zwant, 2);
    }
    g3_close(r);
}

static void
e_coord_st_premult(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-coord-st-premult", "3D chapter Setup: s' = STn_PRE_MULT ? s : s rhw, q' = q rhw, s'/q' "
                                               "per pixel under PERSPECTIVE_ENABLE (Mesa radeon_reg.h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    unit0(r, tex2x2(r, tex_rgbw), 0, 0); /* repeat */
    for (u32 k = 0; k < 2; k++) {
        gv c[4];
        g3_clear(r, &g, 0);
        reg(r, SE_COORD_FMT, CF_XY_PRE | CF_Z_PRE | (k ? CF_ST_PRE(0) : 0));
        tex_corners(c, 0, 1.0f, 1.0f);
        for (u32 i = 0; i < 4; i++)
            c[i].w = 0.5f; /* rhw: s'/q' = s, or s / 0.5 when S comes multiplied */
        g3_quad(r, VF_Z | VF_W0 | VF_PKCOLOR | VF_ST0, c);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tex_quad(tex_rgbw, k ? 4 : 2, 1);
        ref_check(r, &g, k ? "st0-pre-mult" : "st0-times-rhw");
    }
    g3_close(r);
}

static void
e_coord_nonparam(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-coord-nonparam", "3D chapter SE_COORD_FMT [11:8] VTX_STn_NONPARAMETRIC: S and T in texels "
                                             "(Mesa radeon_reg.h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    unit0(r, tex2x2(r, tex_rgbw), 0, 2);
    reg(r, SE_COORD_FMT, CF_XY_PRE | CF_Z_PRE | CF_NONPARAM(0));
    gv c[4];
    tex_corners(c, 0, 2.0f, 1.0f); /* 0 to 2 texels across */
    g3_quad(r, VF_Z | VF_W0 | VF_PKCOLOR | VF_ST0, c);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tex_quad(tex_rgbw, 2, 0);
    ref_check(r, &g, "texel-coordinates");
    g3_close(r);
}

/* ---- E35-E41: culling, face modes, shading, Z bias ---- */

static const float cw_tri[6]  = { 4, 4, 28, 4, 4, 28 };   /* area > 0: clockwise on the screen */
static const float ccw_tri[6] = { 36, 4, 36, 28, 60, 4 }; /* area < 0 */

static void
two_windings(rr *r)
{
    g3_tri(r, cw_tri[0], cw_tri[1], cw_tri[2], cw_tri[3], cw_tri[4], cw_tri[5], 0.5f, 0xffff0000u);
    g3_tri(r, ccw_tri[0], ccw_tri[1], ccw_tri[2], ccw_tri[3], ccw_tri[4], ccw_tri[5], 0.5f, 0xff00ff00u);
}

static void
e_cull(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-cull", "3D chapter Culling: area of the fan, Y down; FFACE_CULL_DIR 1 (CCW) front when "
                                   "A < 0, 0 (CW) when A > 0; face mode 0 culls (Mesa radeonFrontFace)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const struct {
        const char *what;
        u32         ccw, cull;
        int         keep_cw; /* the clockwise triangle stays */
    } t[] = {
        { "cw-backs-culled",   0,      SE_BFACE(3), 1 },
        { "cw-fronts-culled",  0,      SE_FFACE(3), 0 },
        { "ccw-backs-culled",  SE_CCW, SE_BFACE(3), 0 },
        { "ccw-fronts-culled", SE_CCW, SE_FFACE(3), 1 },
    };
    for (u32 k = 0; k < 4; k++) {
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, (SE_D3D & ~t[k].cull) | t[k].ccw);
        two_windings(r);
        g3_sync(r);
        ref_begin(&g.c, 0);
        if (t[k].keep_cw)
            ref_tri(cw_tri, 0xffff0000u);
        else
            ref_tri(ccw_tri, 0xff00ff00u);
        ref_check(r, &g, t[k].what);
    }
    g3_close(r);
}

static void
e_face_mode(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-face-mode", "3D chapter SE_CNTL BFACE/FFACE: 1 points at the corners, 2 lines along the "
                                        "edges (Mesa radeon_reg.h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    /* a front (clockwise) and a back face, corners on pixel centres */
    static const float f[6] = { 10, 10, 40, 10, 10, 40 }, b[6] = { 50, 20, 20, 50, 50, 50 };
    reg(r, SE_CNTL, (SE_D3D & ~(SE_FFACE(3) | SE_BFACE(3))) | SE_FFACE(1) | SE_BFACE(1));
    g3_tri(r, f[0], f[1], f[2], f[3], f[4], f[5], 0.5f, 0xffffffffu);
    g3_tri(r, b[0], b[1], b[2], b[3], b[4], b[5], 0.5f, 0xffffffffu);
    g3_sync(r);
    ref_begin(&g.c, 0);
    for (u32 i = 0; i < 3; i++) {
        ref_put((u32) f[2 * i], (u32) f[2 * i + 1], 0xffffffffu);
        ref_put((u32) b[2 * i], (u32) b[2 * i + 1], 0xffffffffu);
    }
    ref_check(r, &g, "points");

    /* lines: the middle of each edge lit, nothing 2 pixels or more inside or outside the front triangle */
    g3_clear(r, &g, 0);
    reg(r, SE_CNTL, (SE_D3D & ~(SE_FFACE(3) | SE_BFACE(3))) | SE_FFACE(2));
    g3_tri(r, f[0], f[1], f[2], f[3], f[4], f[5], 0.5f, 0xffffffffu);
    g3_sync(r);
    static const u32 mid[3][2] = {
        { 25, 10 },
        { 10, 25 },
        { 25, 25 }
    };
    for (u32 i = 0; i < 3; i++) {
        char w[48];
        rr_sprintf(w, sizeof(w), "edge pixel (%u,%u) lit", mid[i][0], mid[i][1]);
        rr_check(r, w, 0xffffffffu, rr_px(r, &g.c, mid[i][0], mid[i][1]));
    }
    u32 inner = 0, outer = 0;
    for (u32 y = 0; y < 64; y++)
        for (u32 x = 0; x < 64; x++) {
            u32 lit = rr_px(r, &g.c, x, y) != 0;
            if (x >= 12 && y >= 12 && x + y <= 47)
                inner += lit;
            if (x <= 7 || y <= 7 || x >= 43 || y >= 43 || x + y >= 53)
                outer += lit;
        }
    rr_check(r, "lines: pixels lit inside the triangle", 0, inner);
    rr_check(r, "lines: pixels lit outside the triangle", 0, outer);
    g3_close(r);
}

static void
e_flat_vtx(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-flat-vtx", "3D chapter SE_CNTL FLAT_SHADE_VTX: the provoking vertex 0, 1, 2, 3 the last "
                                       "(Mesa radeon_reg.h; Cat 6.2 trace)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], five[i]);
    for (u32 n = 0; n < 4; n++) {
        char w[16];
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, (SE_FLAT_LAST & ~SE_FLAT_VTX(3)) | SE_FLAT_VTX(n));
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 3);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tri(t, five[n < 3 ? n : 2]);
        rr_sprintf(w, sizeof(w), "vertex-%u", n);
        ref_check(r, &g, w);
    }
    g3_close(r);
}

/* One triangle of three corner colours and specular colours under SE_CNTL se and PP_CNTL pp. */
static void
shade_tri(rr *r, const g3 *g, u32 se, u32 pp, const u32 *c, const u32 *s)
{
    static const float t[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    g3_clear(r, g, 0);
    reg(r, SE_CNTL, se);
    reg(r, PP_CNTL, pp);
    for (u32 i = 0; i < 3; i++) {
        gv_at(&v[i], t[2 * i], t[2 * i + 1], c[i]);
        v[i].s = s[i];
    }
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 3);
    g3_sync(r);
}

static void
e_shade(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-shade", "3D chapter Culling, shading: diffuse RGB, diffuse alpha, specular and fog each "
                                    "Gouraud or flat (Mesa radeon_reg.h); fog c f + FOG (1 - f) (SDK)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6]   = { 4, 4, 60, 4, 4, 60 };
    static const u32   rgb[3] = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu };
    static const u32   a3[3]  = { 0x00ffffffu, 0x80ffffffu, 0xffffffffu };
    static const u32   ff[3]  = { 0xff000000u, 0xff000000u, 0xff000000u };
    const u32          flat_a = (SE_D3D & ~(SE_ALPHA(3) | SE_FLAT_VTX(3))) | SE_ALPHA(1) | SE_FLAT_VTX(0);
    rr_note(r, "Gouraud references interpolate at the pixel centre; within 2 a channel (rounding not documented)");

    shade_tri(r, &g, SE_D3D, 0, rgb, ff);
    ref_begin(&g.c, 0);
    ref_shade(t, rgb);
    ref_near(r, &g, "diffuse-gouraud", 2);

    shade_tri(r, &g, SE_D3D, 0, a3, ff);
    ref_begin(&g.c, 0);
    ref_shade(t, a3);
    ref_near(r, &g, "alpha-gouraud", 2);

    {
        static const u32 c[3] = { 0x40ff0000u, 0xc000ff00u, 0xff0000ffu };
        shade_tri(r, &g, flat_a, 0, c, ff);
        ref_begin(&g.c, 0);
        ref_shade(t, c);
        for (u32 i = 0; i < 64 * 64; i++)
            if (ref[i])
                ref[i] = (ref[i] & 0x00ffffffu) | 0x40000000u;
        ref_near(r, &g, "alpha-flat-rgb-gouraud", 2);
    }

    shade_tri(r, &g, SE_D3D, PP_SPECULAR, ff, rgb);
    ref_begin(&g.c, 0);
    ref_shade(t, rgb);
    ref_near(r, &g, "specular-gouraud", 2);

    /* fog towards black by the specular alpha 0, 80h, FFh: white times f */
    {
        static const u32 w3[3]  = { 0xffffffffu, 0xffffffffu, 0xffffffffu };
        static const u32 f3[3]  = { 0x00000000u, 0x80000000u, 0xff000000u };
        static const u32 g3c[3] = { 0xff000000u, 0xff808080u, 0xffffffffu };
        reg(r, PP_FOG_COLOR, 0x06000000u);
        shade_tri(r, &g, SE_D3D, PP_FOG, w3, f3);
        ref_begin(&g.c, 0);
        ref_shade(t, g3c);
        ref_near(r, &g, "fog-gouraud", 2);
        shade_tri(r, &g, (SE_D3D & ~(SE_FOG(3) | SE_FLAT_VTX(3))) | SE_FOG(1) | SE_FLAT_VTX(1), PP_FOG, w3, f3);
        ref_begin(&g.c, 0);
        ref_tri(t, 0xff808080u);
        ref_near(r, &g, "fog-flat-vertex-1", 2);
    }
    g3_close(r);
}

static void
e_solid(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-solid", "3D chapter SE_CNTL shade 0: RE_SOLID_COLOR, packed B [7:0], G, R, A [31:24] "
                                    "(Mesa radeon_reg.h); solid specular and fog open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6]  = { 4, 4, 60, 4, 4, 60 };
    static const u32   c[3]  = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu };
    static const u32   s3[3] = { 0xff404040u, 0xff404040u, 0xff404040u };
    reg(r, RE_SOLID_COLOR, 0x80336699u);
    shade_tri(r, &g, SE_D3D & ~(SE_DIFFUSE(3) | SE_ALPHA(3)), 0, c, s3);
    ref_begin(&g.c, 0);
    ref_tri(t, 0x80336699u);
    ref_check(r, &g, "solid-diffuse");
    rr_note(r, "solid specular and fog are open on hardware (model: 0): logged");
    shade_tri(r, &g, SE_D3D & ~(SE_DIFFUSE(3) | SE_ALPHA(3) | SE_SPEC(3)), PP_SPECULAR, c, s3);
    rr_info(r, "solid specular: pixel (20,20)", rr_px(r, &g.c, 20, 20));
    reg(r, PP_FOG_COLOR, 0x060000ffu);
    shade_tri(r, &g, SE_D3D & ~(SE_DIFFUSE(3) | SE_ALPHA(3) | SE_FOG(3)), PP_FOG, c, s3);
    rr_info(r, "solid fog: pixel (20,20)", rr_px(r, &g.c, 20, 20));
    g3_close(r);
}

static void
e_zbias(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zbias", "3D chapter Z bias: ZBIAS_CONSTANT added in depth units under ZBIAS_ENABLE_TRI, "
                                    "_LINE, _POINT (Mesa radeon_state.c); the slope term a model choice"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, ZS_TEST(F_ALWAYS) | ZS_WRITE);
    rb3d(r, &g, RB_Z);
    reg(r, SE_ZBIAS_CONSTANT, fl(0.25f));
    reg(r, SE_CNTL, SE_D3D | SE_ZBIAS_TRI);
    g3_tri(r, 4, 4, 60, 4, 4, 60, 0.5f, 0xffffffffu);
    g3_sync(r);
    zcheck(r, &g, 10, 10, 0xbfff, 2);
    reg(r, SE_CNTL, SE_D3D);
    g3_tri(r, 4, 4, 60, 4, 4, 60, 0.5f, 0xffffffffu);
    g3_sync(r);
    zcheck(r, &g, 20, 20, 0x7fff, 2);
    /* a line and a point under their own enables */
    gv v[2];
    gv_at(&v[0], 8, 40, 0xffffffffu);
    gv_at(&v[1], 56, 40, 0xffffffffu);
    reg(r, SE_CNTL, SE_D3D | SE_ZBIAS_LINE);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_LINES, v, 2);
    gv_at(&v[0], 50, 20, 0xffffffffu);
    reg(r, SE_CNTL, SE_D3D | SE_ZBIAS_POINT);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_POINTS, v, 1);
    g3_sync(r);
    zcheck(r, &g, 30, 40, 0xbfff, 2);
    zcheck(r, &g, 50, 20, 0xbfff, 2);
    /* the slope term: Z 0.25 to 0.75 across 56 pixels, factor 2 */
    rr_note(r, "the slope term (factor times the steeper screen slope) is the model's: logged");
    reg(r, SE_ZBIAS_CONSTANT, 0);
    reg(r, SE_ZBIAS_FACTOR, fl(2.0f));
    reg(r, SE_CNTL, SE_D3D | SE_ZBIAS_TRI);
    gv t[3];
    gv_at(&t[0], 4, 4, 0xffffffffu);
    gv_at(&t[1], 60, 4, 0xffffffffu);
    gv_at(&t[2], 4, 60, 0xffffffffu);
    t[0].z = t[2].z = 0.25f;
    t[1].z          = 0.75f;
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, t, 3);
    g3_sync(r);
    rr_info(r, "sloped, factor 2: depth at (32,10), unbiased about 7FFFh", zread(r, &g, 32, 10));
    g3_close(r);
}

/* ---- E42-E47: lines, viewport, centres, snapping, fill rule, vertex swap ---- */

static void
line_draw(rr *r, float x0, float y0, float x1, float y1)
{
    gv v[2];
    gv_at(&v[0], x0, y0, 0xffffffffu);
    gv_at(&v[1], x1, y1, 0xffffffffu);
    g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_LINES, v, 2);
}

static void
e_wide_line(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-wide-line", "3D chapter Viewport, lines: SE_LINE_WIDTH U6.4 under WIDELINE_ENABLE "
                                        "(Mesa radeon_state.c); end caps open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    reg(r, SE_LINE_WIDTH, 0x30); /* 3.0: rows 18.5 to 21.5 hold centres 19, 20, 21 */
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, SE_D3D | (k ? SE_WIDELINE : 0));
        line_draw(r, 8, 20, 56, 20);
        line_draw(r, 40, 30, 40, 62);
        g3_sync(r);
        ref_begin(&g.c, 0);
        for (u32 y = 0; y < 64; y++)
            for (u32 x = 0; x < 64; x++) {
                int h = y >= (k ? 19u : 20u) && y <= (k ? 21u : 20u);
                int v = x >= (k ? 39u : 40u) && x <= (k ? 41u : 40u);
                if ((h && x >= 4 && x <= 10) || (h && x >= 53 && x <= 60) || (v && y >= 26 && y <= 32)
                    || (v && y >= 59))
                    ref_skip(x, y); /* the ends: caps and last pixels open */
                else if ((h && x >= 8 && x < 56) || (v && y >= 30 && y < 62))
                    ref_put(x, y, 0xffffffffu);
            }
        for (u32 x = 4; x <= 60; x++)
            for (u32 y = 17; y <= 23; y++)
                if (x <= 10 || x >= 53)
                    ref_skip(x, y);
        for (u32 y = 26; y <= 63; y++)
            for (u32 x = 37; x <= 43; x++)
                if (y <= 32 || y >= 59)
                    ref_skip(x, y);
        ref_check(r, &g, k ? "width-3" : "width-1-without-wideline");
    }
    g3_close(r);
}

static void
e_viewport(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-viewport", "3D chapter Viewport: X = x XSCALE + XOFFSET under VPORT_XY, Z = z ZSCALE + "
                                       "ZOFFSET under VPORT_Z (Mesa radeon_state.c; 7189 trace)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, ZS_TEST(F_ALWAYS) | ZS_WRITE);
    rb3d(r, &g, RB_Z);
    static const float vp[6] = { 16, 32, -16, 32, 0.5f, 0.5f };
    for (u32 k = 0; k < 6; k++)
        reg(r, SE_VPORT_XSCALE + 4 * k, fl(vp[k]));
    static const float ndc[6] = { -1, 1, 1, 1, -1, -1 }, scr[6] = { 16, 16, 48, 16, 16, 48 };
    static const float raw[6] = { 4, 4, 60, 4, 4, 60 };
    static const struct {
        const char  *what;
        u32          se;
        const float *in, *out;
        float        z;
        u32          zwant;
    } t[] = {
        { "xy-and-z", SE_VPORT_XY | SE_VPORT_Z, ndc, scr, 0.0f,  0x7fff },
        { "z-only",   SE_VPORT_Z,               raw, raw, -0.5f, 0x3fff },
        { "xy-only",  SE_VPORT_XY,              ndc, scr, 0.25f, 0x3fff },
    };
    for (u32 k = 0; k < 3; k++) {
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, SE_D3D | t[k].se);
        g3_tri(r, t[k].in[0], t[k].in[1], t[k].in[2], t[k].in[3], t[k].in[4], t[k].in[5], t[k].z, 0xff00ffffu);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tri(t[k].out, 0xff00ffffu);
        ref_check(r, &g, t[k].what);
        zcheck(r, &g, 20, 20, t[k].zwant, 2);
    }
    g3_close(r);
}

static void
e_pix_center(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pix-center", "3D chapter Setup: pixel centre at the integer coordinate under Direct3D "
                                         "(VTX_PIX_CENTER 0), at +0.5 under OpenGL (1)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, SE_D3D | (k ? SE_GL_CENTRE : 0));
        g3_rect(r, 10.25f, 10.25f, 20.25f, 20.25f, 0.5f, 0xffffffffu);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_box(k ? 10 : 11, k ? 10 : 11, k ? 19 : 20, k ? 19 : 20, 0xffffffffu);
        ref_check(r, &g, k ? "opengl" : "direct3d");
    }
    g3_close(r);
}

static void
e_snap(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-snap", "3D chapter SE_CNTL ROUND_MODE (truncate, round, even, odd) and ROUND_PREC (1/16 to "
                                   "1/2) (Mesa radeon_reg.h); detail open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    /* 10.25 is a tie at 1/2; 50.3 is not on any step; the long edges carry the difference down the rows */
    static const float t[6]        = { 10.25f, 1.5f, -20.0f, 62.5f, 50.3f, 62.5f };
    static const u32   combo[6][2] = {
        { 0, 3 },
        { 1, 3 },
        { 2, 3 },
        { 3, 3 },
        { 1, 2 },
        { 0, 1 }
    };
    for (u32 k = 0; k < 6; k++) {
        char w[32];
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, (SE_D3D & ~(SE_ROUND(3) | SE_PREC(3))) | SE_ROUND(combo[k][0]) | SE_PREC(combo[k][1]));
        g3_tri(r, t[0], t[1], t[2], t[3], t[4], t[5], 0.5f, 0xffffffffu);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_mode = combo[k][0];
        ref_prec = combo[k][1];
        ref_tri(t, 0xffffffffu);
        rr_sprintf(w, sizeof(w), "mode-%u-prec-%u", combo[k][0], combo[k][1]);
        ref_check(r, &g, w);
    }
    g3_close(r);
}

static void
e_fill_rule(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-fill-rule", "Direct3D top-left rule for centres on an edge (the fill convention is open "
                                        "in the 3D chapter; its first triangle draws (10,10) and (48,10))"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[4][6] = {
        { 8,  8,  40, 8,  8,  40 }, /* top, left and a diagonal edge through centres */
        { 60, 30, 60, 60, 30, 60 }, /* right, bottom and a diagonal */
        { 44, 4,  60, 4,  44, 20 }, /* a square's halves sharing a diagonal */
        { 60, 4,  60, 20, 44, 20 },
    };
    for (u32 k = 0; k < 4; k++)
        g3_tri(r, t[k][0], t[k][1], t[k][2], t[k][3], t[k][4], t[k][5], 0.5f, five[k]);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_edges = 1;
    for (u32 k = 0; k < 4; k++)
        ref_tri(t[k], five[k]);
    rr_note(r, "pixels whose centre lies on an edge are held to Direct3D's top-left rule here only");
    ref_check(r, &g, "top-left");
    g3_close(r);
}

static void
e_vc_swap(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-vc-swap", "3D chapter SE_CNTL_STATUS VC_SWAP: vertex data byte swap 1 16-bit, 2 32-bit, 3 "
                                      "half-dword (Mesa radeon_reg.h; swaps as M6 RRG RBBM_GUICNTL)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6]        = { 4, 4, 60, 4, 4, 60 };
    static u32 (*const sw[3])(u32) = { swap16, swap32, swaphalf };
    static const char *name[3]     = { "swap-16", "swap-32", "swap-half" };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], 0xff40c080u);
    rr_note(r, "vertex arrays in memory stored swapped, as a big-endian host writes them (Mesa sets VC_SWAP there)");
    for (u32 m = 0; m < 3; m++) {
        u32 size, off = g3_array(r, FMT_D3D, v, 3, &size, sw[m]);
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL_STATUS, (r->tcl ? 0 : TCL_BYPASS) | (m + 1));
        g3_vbpntr1(r, off, size);
        body[0] = FMT_D3D;
        body[1] = VF_LIST | PRIM_TRIS | (3u << 16);
        rr_pkt3(r, OP_VBUF, 2, body);
        reg(r, SE_CNTL_STATUS, r->tcl ? 0 : TCL_BYPASS);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_tri(t, 0xff40c080u);
        ref_check(r, &g, name[m]);
    }
    g3_close(r);
}

/* ---- E49-E56: window, scissors, stipple, line pattern, PP_CNTL ---- */

static void
e_clip(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-clip", "3D chapter Clip window: RE_WIDTH_HEIGHT holds the inclusive bottom-right "
                                   "(Linux radeon_state.c, Mesa radeon_state_init.c)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    reg(r, RE_WIDTH_HEIGHT, (19u << 16) | 29);
    g3_rect(r, -4, -4, 70, 70, 0.5f, 0xffffffffu);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_box(0, 0, 29, 19, 0xffffffffu);
    ref_check(r, &g, "window-29-19");
    g3_close(r);
}

static void
e_top_left(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-top-left", "3D chapter Clip window: RE_TOP_LEFT applies only under PP_CNTL SCISSOR_ENABLE "
                                       "(XP traces under 3DMark 2000; xf86-video-ati 9243791322)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    reg(r, RE_TOP_LEFT, (10u << 16) | 12);
    reg(r, RE_WIDTH_HEIGHT, (40u << 16) | 50);
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        reg(r, PP_CNTL, k ? 0 : PP_SCISSOR);
        g3_rect(r, -4, -4, 70, 70, 0.5f, 0xffffffffu);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_box(k ? 0 : 12, k ? 0 : 10, 50, 40, 0xffffffffu);
        ref_check(r, &g, k ? "scissor-enable-clear" : "scissor-enable-set");
    }
    g3_close(r);
}

static void
e_aux_scissor(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-aux-scissor", "3D chapter Auxiliary scissors: SCISSOR_TL/BR_n inclusive, AUX_SCISSOR_CNTL "
                                          "SCISSOR_ENABLE_n [30:28], EXCLUSIVE_n [26:24] (R200 layout; Catalyst 6.2)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const u32 box[3][4] = {
        { 10, 10, 19, 19 },
        { 30, 5,  45, 25 },
        { 5,  40, 60, 50 }
    };
    for (u32 n = 0; n < 3; n++) {
        reg(r, SCISSOR_TL_0 + 8 * n, (box[n][1] << 16) | box[n][0]);
        reg(r, SCISSOR_BR_0 + 8 * n, (box[n][3] << 16) | box[n][2]);
    }
    for (u32 k = 0; k < 6; k++) {
        u32  n = k % 3, excl = k >= 3;
        char w[32];
        g3_clear(r, &g, 0);
        reg(r, AUX_SCISSOR_CNTL, (1u << (28 + n)) | (excl ? 1u << (24 + n) : 0));
        g3_rect(r, -4, -4, 70, 70, 0.5f, 0xffffffffu);
        g3_sync(r);
        ref_begin(&g.c, excl ? 0xffffffffu : 0);
        ref_box(box[n][0], box[n][1], box[n][2], box[n][3], excl ? 0 : 0xffffffffu);
        rr_sprintf(w, sizeof(w), "scissor-%u-%s", n, excl ? "exclusive" : "inclusive");
        ref_check(r, &g, w);
    }
    g3_close(r);
}

static void
e_re_misc(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-re-misc", "3D chapter Stipple: kept where row (y + Y_OFFSET) & 31 has bit (x + X_OFFSET) & "
                                      "31, or 31 - it in big order; RE_MISC also at 1CC4h (XP 6.13.3276 decompile)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    u32 rows[32];
    for (u32 y = 0; y < 32; y++)
        rows[y] = (0x9e3779b9u * (y + 1)) ^ (y << 7) ^ (y << 23);
    reg(r, RE_STIPPLE_ADDR, 0);
    rr_pkt0_same(r, RE_STIPPLE_DATA, 32, rows); /* one ONE_REG_WR burst, as ATI's OpenGL loads it */
    reg(r, PP_CNTL, PP_STIPPLE);
    static const struct {
        const char *what;
        u32         at, xo, yo, big;
    } t[] = {
        { "little-3-5",      RE_MISC,       3,              5,             0 },
        { "big-7-2-at-1cc4", RE_MISC_ALIAS, 7,              2,             1 },
        { "bitmap-offsets",  RE_MISC,       (u32) -13 & 31, (u32) -9 & 31, 0 },
    };
    for (u32 k = 0; k < 3; k++) {
        g3_clear(r, &g, 0);
        reg(r, t[k].at, t[k].xo | (t[k].yo << 8) | (t[k].big << 16));
        g3_rect(r, -4, -4, 70, 70, 0.5f, 0xffffffffu);
        g3_sync(r);
        if (t[k].at == RE_MISC_ALIAS)
            rr_check(r, "RE_MISC (26C4h) reads the 1CC4h write", t[k].xo | (t[k].yo << 8) | 0x10000, rd(r, RE_MISC));
        ref_begin(&g.c, 0);
        for (u32 y = 0; y < 64; y++)
            for (u32 x = 0; x < 64; x++) {
                u32 c = (x + t[k].xo) & 31, bit = t[k].big ? 31 - c : c;
                if ((rows[(y + t[k].yo) & 31] >> bit) & 1)
                    ref_put(x, y, 0xffffffffu);
            }
        ref_check(r, &g, t[k].what);
    }
    g3_close(r);
}

static void
e_pattern_wide(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pattern-wide", "3D chapter Line pattern: pixel i from the first vertex drawn where bit p "
                                           "is set, a pointer a repeat count; wide lines step by their major pixels"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    const u32 pat = 0x5a3c;
    reg(r, PP_CNTL, PP_PATTERN);
    reg(r, SE_LINE_WIDTH, 0x30);
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        reg(r, RE_LINE_PATTERN, pat | (1u << 16) | (1u << 29)); /* repeat 1, start 0, auto reset */
        reg(r, SE_CNTL, SE_D3D | (k ? SE_WIDELINE : 0));
        line_draw(r, 8, 20, 56, 20);
        g3_sync(r);
        ref_begin(&g.c, 0);
        for (u32 y = 0; y < 64; y++)
            for (u32 x = 0; x < 64; x++) {
                int row = k ? (y >= 19 && y <= 21) : y == 20;
                if ((x <= (k ? 10u : 8u) && x >= 4) || x >= (k ? 53u : 55u))
                    ref_skip(x, y); /* the first pixel, caps and the last pixel */
                else if (row && x > 8 && x < 56 && ((pat >> ((x - 8) & 15)) & 1))
                    ref_put(x, y, 0xffffffffu);
            }
        ref_check(r, &g, k ? "wide-3" : "thin");
    }
    g3_close(r);
}

static void
e_pp_enables(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pp-enables", "3D chapter PP_CNTL: no stage, the diffuse colour (Mesa radeon_texstate.c); "
                                         "stage n under TEX_BLEND_n, current the diffuse in the first; no unit 3"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const u32 flat[4] = { 0xff336699u, 0xff336699u, 0xff336699u, 0xff336699u };
    static const struct {
        const char *what;
        u32         pp;
        u32         want;
    } t[] = {
        { "none",                0,                       0xff204080u },
        { "unit-0-stage-0",      PP_TEX(0) | PP_BLEND(0), 0xff336699u },
        { "stage-1-alone",       PP_BLEND(1),             0xff102040u },
        { "unit-3-stage-3-bits", 0x80 | 0x8000,           0xff204080u },
    };
    u32 tex = tex2x2(r, flat);
    for (u32 k = 0; k < 4; k++) {
        g3_clear(r, &g, 0);
        unit0(r, tex, 0, 2);
        reg(r, PP_TXCBLEND_0 + PP_UNIT, 0x00800102); /* stage 1: current x TFACTOR_1 */
        reg(r, PP_TXCBLEND_0 + PP_UNIT + 4, 0x00800041);
        reg(r, PP_TFACTOR_0 + PP_UNIT, 0xff808080u);
        reg(r, PP_CNTL, t[k].pp);
        g3_rect(r, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, 0xff204080u);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_box(0, 0, 31, 31, t[k].want);
        ref_near(r, &g, t[k].what, 1);
    }
    g3_close(r);
}

/* ---- E58-E60: fog sources ---- */

static void
fog_quad(rr *r, float x0, u32 fmt, u32 c, u32 s, float ff)
{
    gv q[4];
    for (u32 i = 0; i < 4; i++) {
        gv_at(&q[i], (i & 1) ? x0 + 16.0f : x0, (i & 2) ? 31.5f : -0.5f, c);
        q[i].s  = s;
        q[i].ff = ff;
    }
    g3_quad(r, fmt, q);
}

static void
e_fog_src(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-fog-src", "3D chapter PP_FOG_COLOR FOG_USE 3 specular alpha, 2 diffuse alpha; FPFOG when "
                                      "the vertex has it (SDK RadeonFog; Mesa; 7189 trace 06B0B0B0h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    reg(r, PP_CNTL, PP_FOG);
    /* per case two quads, left and right: diffuse, specular, FPFOG and the colour wanted */
    static const struct {
        u32   fogc, fmt, c, s;
        float ff;
        u32   want;
    } q[6] = {
        { 0x060000ffu, FMT_D3D,   0xffff0000u, 0x00000000u, 1.0f, 0xff0000ffu }, /* source 3: specular alpha 0 */
        { 0x060000ffu, FMT_D3D,   0xffff0000u, 0xff000000u, 1.0f, 0xffff0000u }, /* FFh */
        { 0x040000ffu, FMT_D3D,   0x00ff0000u, 0xff000000u, 1.0f, 0x000000ffu }, /* source 2: diffuse alpha 0 */
        { 0x040000ffu, FMT_D3D,   0xffff0000u, 0xff000000u, 1.0f, 0xffff0000u }, /* FFh */
        { 0x060000ffu, FMT_FPFOG, 0xffff0000u, 0xff000000u, 0.0f, 0xff0000ffu }, /* FPFOG 0 over specular FFh */
        { 0x060000ffu, FMT_FPFOG, 0xffff0000u, 0x00000000u, 1.0f, 0xffff0000u }, /* FPFOG 1 over specular 0 */
    };
    static const char *name[3] = { "source-3", "source-2", "fpfog" };
    for (u32 k = 0; k < 3; k++) {
        g3_clear(r, &g, 0);
        reg(r, PP_FOG_COLOR, q[2 * k].fogc);
        ref_begin(&g.c, 0);
        for (u32 j = 0; j < 2; j++) {
            const u32 i = 2 * k + j;
            fog_quad(r, -0.5f + 24.0f * (float) j, q[i].fmt, q[i].c, q[i].s, q[i].ff);
            ref_box(24 * j, 0, 24 * j + 15, 31, q[i].want);
        }
        g3_sync(r);
        ref_check(r, &g, name[k]);
    }
    g3_close(r);
}

static void
e_fog_src0(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-fog-src0", "3D chapter PP_FOG_COLOR FOG_USE 0 (depth): Mesa writes it for its vertex fog "
                                       "(radeon_state_init.c), so it must fog; the factor is open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    reg(r, PP_CNTL, PP_FOG);
    reg(r, PP_FOG_COLOR, 0x000000ffu);
    gv q[4];
    for (u32 i = 0; i < 4; i++) {
        gv_at(&q[i], (i & 1) ? 31.5f : -0.5f, (i & 2) ? 31.5f : -0.5f, 0xffff0000u);
        q[i].s = 0x00000000u; /* the specular alpha Mesa's fog fills: all fog */
        q[i].z = 1.0f;        /* the far plane: all fog by depth too */
    }
    g3_quad(r, FMT_D3D, q);
    g3_sync(r);
    u32 px = rr_px(r, &g.c, 20, 20);
    rr_note(r, "the source-0 factor is open (specular alpha or depth); both give fog at Z 1.0 with alpha 0");
    rr_check(r, "pixel (20,20) fogged (not the unfogged FFFF0000h)", 1, px != 0xffff0000u);
    rr_info(r, "pixel (20,20)", px);
    g3_close(r);
}

static void
e_fog_table(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-fog-table", "3D chapter PP_FOG_COLOR FOG_TABLE 1 table fog, FOG_3D_TABLE_* (Mesa "
                                        "radeon_reg.h); the table at 1D50h/1D54h as ATI's XP Direct3D driver loads it "
                                        "(SetupFogTable, decompiled)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    reg(r, PP_CNTL, PP_FOG);
    reg(r, PP_FOG_COLOR, 0x010000ffu);
    reg(r, FOG_3D_TABLE_START, fl(0.0f));
    reg(r, FOG_3D_TABLE_END, fl(1.0f));
    reg(r, FOG_3D_TABLE_DENSITY, fl(1.0f));
    u32 px[2];
    for (u32 k = 0; k < 2; k++) {
        u32 table[256];
        for (u32 i = 0; i < 256; i++)
            table[i] = k ? 0xffffffffu : 0;
        g3_clear(r, &g, 0);
        reg(r, FOG_TABLE_INDEX, 0);
        rr_pkt0_same(r, FOG_TABLE_DATA, 256, table);
        g3_rect(r, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, 0xffff0000u);
        g3_sync(r);
        px[k] = rr_px(r, &g.c, 20, 20);
        rr_info(r, k ? "table all FFh: pixel (20,20)" : "table all 0: pixel (20,20)", px[k]);
    }
    rr_note(r, "the table's format is not documented: the check is only that its contents change the colour");
    rr_check(r, "table fog follows the table (the two pixels differ)", 1, px[0] != px[1]);
    g3_close(r);
}

/* ---- E130-E135: colour formats, offset, tiling, byte order ---- */

static void
e_color_other(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-color-other",
                 "3D chapter Colour buffer: format 9 RGB8 one byte, the red channel (xf86-video-ati "
                 "radeon_exa_render.c draws A8 pictures in it, alpha routed to red, glyphs added ONE ONE; Mesa "
                 "radeon_blit.c blits A8, L8, I8 in it); 2, 11, 12, 14 no driver draws"))
        return;
    static const u32 fmt[5] = { 9, 2, 11, 12, 14 };
    for (u32 k = 0; k < 5; k++) {
        char w[48];
        if (!g3_open(r, &g, 64, 64, fmt[k]))
            return;
        g3_rect(r, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, 0xff336699u);
        g3_sync(r);
        if (!k) {
            ref_begin(&g.c, 0);
            ref_box(0, 0, 31, 31, 0x33);
            ref_check(r, &g, "rgb8-red-byte");
            /* the DDX's glyph add (RB3D_BLENDCNTL 21210000h): the byte read back as red */
            rb3d(r, &g, RB_BLEND);
            reg(r, RB3D_BLENDCNTL, (33u << 16) | (33u << 24));
            g3_rect(r, -0.5f, -0.5f, 15.5f, 15.5f, 0.5f, 0xff226644u);
            g3_sync(r);
            ref_box(0, 0, 15, 15, 0x55);
            ref_check(r, &g, "rgb8-add-reads-red");
            rb3d(r, &g, 0);
            rr_note(r, "formats 2, 11, 12 and 14 are not described: the pixel and the pixels changed are logged");
            continue;
        }
        rr_sprintf(w, sizeof(w), "format %u: pixel (10,10)", fmt[k]);
        rr_info(r, w, rr_px(r, &g.c, 10, 10));
        rr_sprintf(w, sizeof(w), "format %u: pixels changed", fmt[k]);
        rr_info(r, w, count_not(r, &g, 0));
    }
    g3_close(r);
}

static void
e_color_offset(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-color-offset", "3D chapter Colour buffer: COLOROFFSET [31:4] 16-byte aligned, COLORPITCH "
                                           "[12:3] in pixels (Mesa radeon_reg.h); a buffer outside video memory open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    u32 base = rr_alloc(r, 160 * 32 + 64, 64);
    rr_vfill32(r, base, 160 * 32 + 64, 0);
    g.c.off   = base + 16;
    g.c.pitch = 160;
    g.c.w     = 40;
    g.c.h     = 32;
    reg(r, RB3D_COLOROFFSET, rr_mc(r, g.c.off));
    reg(r, RB3D_COLORPITCH, 40);
    reg(r, RE_WIDTH_HEIGHT, (31u << 16) | 39);
    static const float t[6] = { 2, 2, 38, 4, 6, 30 };
    g3_tri(r, t[0], t[1], t[2], t[3], t[4], t[5], 0.5f, 0xff123456u);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_tri(t, 0xff123456u);
    ref_check(r, &g, "offset-16-pitch-40");

    /* one video memory size on: outside the memory, inside or outside MC_FB_LOCATION's window */
    u32 past = rr_mc(r, g.c.off) + r->vram_size, agp = rd(r, MC_AGP_LOCATION);
    u32 lo = agp << 16, hi = (agp & 0xffff0000u) | 0xffff;
    rr_note(r, "MC_FB_LOCATION %08x, MC_AGP_LOCATION %08x; a buffer past video memory is open (the model draws "
               "nothing outside MC_FB_LOCATION's window and wraps inside it)",
            rd(r, MC_FB_LOCATION), agp);
    if (past < r->vram_size || (past >= lo && past <= hi)) {
        rr_note(r, "the address past video memory wraps or lies in the AGP window: not drawn");
    } else {
        g3_clear(r, &g, 0);
        reg(r, RB3D_COLOROFFSET, past);
        g3_tri(r, t[0], t[1], t[2], t[3], t[4], t[5], 0.5f, 0xff123456u);
        g3_sync(r);
        reg(r, RB3D_COLOROFFSET, rr_mc(r, g.c.off));
        rr_info(r, "buffer one memory size on: pixels changed at the address one size lower", count_not(r, &g, 0));
    }
    g3_close(r);
}

/* Every pixel of a w x h buffer its own colour, by one-pixel RECT_LIST rectangles, 128 a packet. */
static gv pat_v[3 * 128];

static u32
pat_px(u32 x, u32 y)
{
    return 0xff000000u | (x << 16) | (y << 8) | ((x * 7 + y * 29) & 0xff);
}

static void
pat_draw(rr *r, u32 w, u32 h)
{
    u32 n = 0;
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            float fx = (float) x, fy = (float) y;
            gv_at(&pat_v[n++], fx - 0.5f, fy - 0.5f, pat_px(x, y));
            gv_at(&pat_v[n++], fx - 0.5f, fy + 0.5f, pat_px(x, y));
            gv_at(&pat_v[n++], fx + 0.5f, fy + 0.5f, pat_px(x, y));
            if (n == 3 * 128) {
                g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_RECTS, pat_v, n);
                n = 0;
            }
        }
    if (n)
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_RECTS, pat_v, n);
}

static void
pat_ref(const rr_surf *s)
{
    ref_begin(s, 0);
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++)
            ref_put(x, y, pat_px(x, y));
}

/* A colour buffer's layout: rr_tile_micro, rr_tile_macro or rr_tile_macro_micro. */
typedef u32 (*layout_fn)(u32 p, u32 xb, u32 y);

/* The 32-bit colour buffer read at a layout's addresses. */
static const u32 *
grab_layout(rr *r, const g3 *g, layout_fn at)
{
    for (u32 y = 0; y < g->c.h; y++)
        for (u32 x = 0; x < g->c.w; x++)
            grab_buf[y * g->c.w + x] = vrd32(r, g->c.off + at(g->c.pitch, 4 * x, y));
    return grab_buf;
}

static void
e_color_micro(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-color-micro", "3D chapter Colour buffer tiling: COLOR_MICROTILE_ENABLE, byte (y >> 1) 2p + "
                                          "(x >> 4) 32 + (y & 1) 16 + (x & 15) (Mesa 4837ea30; Linux radeon_state.c)"))
        return;
    if (!g3_open(r, &g, 64, 8, CFMT_ARGB8888))
        return;
    reg(r, RB3D_COLORPITCH, 64u | (1u << 17));
    pat_draw(r, 64, 8);
    g3_sync(r);
    pat_ref(&g.c);
    cmp_near(r, "micro-tiled", grab_layout(r, &g, rr_tile_micro), 64, 8, 0);
    reg(r, RB3D_COLORPITCH, 64);
    g3_close(r);
}

static void
e_color_macro_order(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-color-macro-order",
                 "3D chapter Colour buffer tiling: tile ((y >> 3) p + x) >> 8 of 2 KB, then (x mod 256) + (y mod 8) "
                 "256 (xf86-video-ati 6.9.0 legacy_crtc.c); at p / 256 even the pair's tiles swap on odd bands "
                 "(6.13.3276 atioglxx.dll, decompiled)"))
        return;
    if (!g3_open(r, &g, 128, 16, CFMT_ARGB8888))
        return;
    reg(r, RB3D_COLORPITCH, 128u | (1u << 16));
    pat_draw(r, 128, 16);
    g3_sync(r);
    pat_ref(&g.c);
    cmp_near(r, "macro-tiled", grab_layout(r, &g, rr_tile_macro), 128, 16, 0);
    reg(r, RB3D_COLORPITCH, 128);
    g3_close(r);
}

static void
e_color_macro_micro(rr *r)
{
    static const u32 widths[2] = { 64, 96 };
    g3               g;
    if (!rr_case(r, "rreg-e-color-macro-micro",
                 "3D chapter Colour buffer tiling: both bits, micro tiles in macro tiles of 128 bytes by 16 lines, laid "
                 "out as macro tiles of pitch 2p and half the lines, pairs swapping on odd bands (6.13.3276 "
                 "atioglxx.dll, decompiled)"))
        return;
    for (u32 i = 0; i < 2; i++) {
        if (!g3_open(r, &g, widths[i], 32, CFMT_ARGB8888))
            return;
        reg(r, RB3D_COLORPITCH, widths[i] | (3u << 16));
        pat_draw(r, widths[i], 32);
        g3_sync(r);
        pat_ref(&g.c);
        cmp_near(r, i ? "unpaired, 384 bytes a line" : "paired, 256 bytes a line",
                 grab_layout(r, &g, rr_tile_macro_micro), widths[i], 32, 0);
        reg(r, RB3D_COLORPITCH, widths[i]);
        g3_close(r);
    }
}

static void
e_color_endian(rr *r)
{
    g3 g;
    static u32 (*const sw[3])(u32)   = { swap16, swap32, swaphalf };
    static const char *const name[3] = { "word-swap", "dword-swap", "half-dword-swap (code 3 unnamed: inferred)" };
    if (!rr_case(r, "rreg-e-color-endian", "3D chapter Colour buffer: COLORPITCH COLOR_ENDIAN [19:18] 1 word, 2 dword "
                                           "swap (Mesa radeon_reg.h), the M6 RRG endian converters' 16-bit, 32-bit "
                                           "and half-dword swaps"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    for (u32 k = 1; k <= 3; k++) {
        g3_clear(r, &g, 0);
        reg(r, RB3D_COLORPITCH, 64u | (k << 18));
        g3_rect(r, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, 0xff336699u);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_box(0, 0, 31, 31, sw[k - 1](0xff336699u));
        ref_check(r, &g, name[k - 1]);
    }
    reg(r, RB3D_COLORPITCH, 64);
    g3_close(r);
}

/* ---- E136-E153: depth, stencil, HyperZ ---- */

/* The reference's depth, 0.0-1.0, beside its colour. */
static float zref[64 * 64];

static int
zpass_fn(u32 f, float z, float d)
{
    switch (f) {
        case F_LESS:
            return z < d;
        case F_LEQUAL:
            return z <= d;
        case F_EQUAL:
            return z == d;
        case F_GEQUAL:
            return z >= d;
        case F_GREATER:
            return z > d;
        case F_NEQUAL:
            return z != d;
        case F_ALWAYS:
            return 1;
        default:
            return 0;
    }
}

/* A flat rectangle over pixels x0-x1, y0-y1 (corners at half pixels) at depth z, drawn, and the reference: under
   function f, the depth written when write. */
static void
zrect(rr *r, u32 x0, u32 y0, u32 x1, u32 y1, float z, u32 c, u32 f, int write)
{
    g3_rect(r, (float) x0 - 0.5f, (float) y0 - 0.5f, (float) x1 + 0.5f, (float) y1 + 0.5f, z, c);
    for (u32 y = y0; y <= y1; y++)
        for (u32 x = x0; x <= x1; x++)
            if (zpass_fn(f, z, zref[y * rw + x])) {
                ref_put(x, y, c);
                if (write)
                    zref[y * rw + x] = z;
            }
}

static void
zref_fill(float z)
{
    for (u32 i = 0; i < 64 * 64; i++)
        zref[i] = z;
}

/* Four overlapping rectangles under LESS with writes over a depth of zinit (64 x 64). */
static void
zscene(rr *r, const g3 *g, float zinit)
{
    ref_begin(&g->c, 0);
    zref_fill(zinit);
    zrect(r, 4, 4, 43, 27, 0.5f, 0xffff0000u, F_LESS, 1);
    zrect(r, 20, 12, 59, 35, 0.25f, 0xff00ff00u, F_LESS, 1);
    zrect(r, 8, 20, 31, 51, 0.75f, 0xff0000ffu, F_LESS, 1);
    zrect(r, 36, 30, 55, 55, 0.375f, 0xffffffffu, F_LESS, 1);
}

static void
e_z16(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-z16", "3D chapter Depth and stencil: format 0 16-bit, Z_TEST 0-7, Z_WRITE_ENABLE, "
                                  "RB3D_CNTL Z_ENABLE (Mesa radeon_reg.h; 7189 trace); Z x FFFFh"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    /* the eight functions against a depth of 0.5, no writes: a column each, strips at 0.25, 0.5, 0.75 */
    g3_zfill(r, &g, 0.5f, 0, 0);
    rb3d(r, &g, RB_Z);
    ref_begin(&g.c, 0);
    zref_fill(0.5f);
    for (u32 f = 0; f < 8; f++) {
        reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(f));
        for (u32 s = 0; s < 3; s++)
            zrect(r, 8 * f, 4 + 20 * s, 8 * f + 5, 13 + 20 * s, 0.25f * (float) (s + 1), five[s], f, 0);
    }
    g3_sync(r);
    ref_check(r, &g, "functions");
    zcheck(r, &g, 7, 2, 0x7fff, 2);
    /* a LESS write at 0.25 */
    g3_zfill(r, &g, 0.5f, 0, 0);
    rb3d(r, &g, RB_Z);
    reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS) | ZS_WRITE);
    g3_rect(r, 7.5f, 7.5f, 23.5f, 23.5f, 0.25f, 0xffffffffu);
    g3_sync(r);
    zcheck(r, &g, 10, 10, 0x3fff, 2);
    zcheck(r, &g, 40, 40, 0x7fff, 2);
    /* Z_ENABLE clear: a NEVER test holds nothing back */
    g3_clear(r, &g, 0);
    rb3d(r, &g, 0);
    reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_NEVER));
    g3_rect(r, 7.5f, 7.5f, 23.5f, 23.5f, 0.75f, 0xffffffffu);
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_box(8, 8, 23, 23, 0xffffffffu);
    ref_check(r, &g, "z-disabled");
    g3_close(r);
}

/* One stencil operation: the stencil set to init, a draw over pixels 8-23 with the test and ops zs, Z_TEST ztest
   and STENCILREFMASK refmask; the stencil then judged by an EQUAL test against the value wanted (white where it
   holds) and read at (12,12) (format 2: [31:24]). The R100 wants its own values for the codes its bug swaps. */
typedef struct st_op {
    const char *what;
    u32         init, zs, ztest, refmask;
    u32         want_rv100, want_r100;
} st_op;

#define ST_REF(ref) (0xffff0000u | (ref)) /* write mask FFh, mask FFh */

static void
stencil_run(rr *r, g3 *g, const st_op *t, u32 n)
{
    for (u32 k = 0; k < n; k++) {
        u32 want = r->tcl ? t[k].want_r100 : t[k].want_rv100;
        g3_zfill(r, g, 0.5f, 1, t[k].init);
        rb3d(r, g, RB_Z | RB_STENCIL);
        reg(r, RB3D_ZSTENCILCNTL, 2 | ZS_TEST(t[k].ztest) | t[k].zs);
        reg(r, RB3D_STENCILREFMASK, t[k].refmask);
        g3_rect(r, 7.5f, 7.5f, 23.5f, 23.5f, 0.5f, 0xff0000ffu);
        reg(r, RB3D_ZSTENCILCNTL, 2 | ZS_TEST(F_ALWAYS) | ZS_STEST(F_EQUAL));
        reg(r, RB3D_STENCILREFMASK, 0x00ff0000u | want);
        g3_rect(r, 7.5f, 7.5f, 23.5f, 23.5f, 0.5f, 0xffffffffu);
        g3_sync(r);
        ref_begin(&g->c, 0);
        ref_box(8, 8, 23, 23, 0xffffffffu);
        ref_check(r, g, t[k].what);
        char w[64];
        rr_sprintf(w, sizeof(w), "%s: stencil in memory at (12,12)", t[k].what);
        rr_check(r, w, want, zread(r, g, 12, 12) >> 24);
    }
}

#define ST_TEST(f)  (ZS_STEST(f) | ZS_SFAIL(1) | ZS_SZPASS(2)) /* passed: ref replaces; failed: 0 */
#define ST_PASS(o)  (ZS_STEST(F_ALWAYS) | ZS_SZPASS(o))
#define ST_FAIL(o)  (ZS_STEST(F_NEVER) | ZS_SFAIL(o))
#define ST_ZFAIL(o) (ZS_STEST(F_ALWAYS) | ZS_SZPASS(1) | ZS_SZFAIL(o)) /* Z passed: 0 */

static void
e_stencil(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-stencil", "3D chapter Depth and stencil: (ref & mask) STENCIL_TEST (stencil & mask); ops "
                                      "keep, zero, replace, incr, decr, invert on FAIL, ZPASS, ZFAIL under the write "
                                      "mask (Mesa radeon_reg.h, radeon_state.c; SDK)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 2, 0);
    static const st_op t[] = {
        { "never",           0x40, ST_TEST(F_NEVER),   F_ALWAYS, ST_REF(0x40), 0,    0    },
        { "less-pass",       0x40, ST_TEST(F_LESS),    F_ALWAYS, ST_REF(0x30), 0x30, 0x30 },
        { "less-fail",       0x40, ST_TEST(F_LESS),    F_ALWAYS, ST_REF(0x40), 0,    0    },
        { "lequal-pass",     0x40, ST_TEST(F_LEQUAL),  F_ALWAYS, ST_REF(0x40), 0x40, 0x40 },
        { "lequal-fail",     0x40, ST_TEST(F_LEQUAL),  F_ALWAYS, ST_REF(0x50), 0,    0    },
        { "equal-pass",      0x40, ST_TEST(F_EQUAL),   F_ALWAYS, ST_REF(0x40), 0x40, 0x40 },
        { "equal-fail",      0x40, ST_TEST(F_EQUAL),   F_ALWAYS, ST_REF(0x41), 0,    0    },
        { "gequal-pass",     0x40, ST_TEST(F_GEQUAL),  F_ALWAYS, ST_REF(0x40), 0x40, 0x40 },
        { "gequal-fail",     0x40, ST_TEST(F_GEQUAL),  F_ALWAYS, ST_REF(0x30), 0,    0    },
        { "greater-pass",    0x40, ST_TEST(F_GREATER), F_ALWAYS, ST_REF(0x50), 0x50, 0x50 },
        { "greater-fail",    0x40, ST_TEST(F_GREATER), F_ALWAYS, ST_REF(0x40), 0,    0    },
        { "nequal-pass",     0x40, ST_TEST(F_NEQUAL),  F_ALWAYS, ST_REF(0x41), 0x41, 0x41 },
        { "nequal-fail",     0x40, ST_TEST(F_NEQUAL),  F_ALWAYS, ST_REF(0x40), 0,    0    },
        { "always",          0x40, ST_TEST(F_ALWAYS),  F_ALWAYS, ST_REF(0x07), 0x07, 0x07 },
        { "equal-mask-0f",   0x45, ST_TEST(F_EQUAL),   F_ALWAYS, 0xff0f0035u,  0x35, 0x35 },
        { "keep",            0x40, ST_PASS(0),         F_ALWAYS, ST_REF(0x3c), 0x40, 0x40 },
        { "zero",            0x40, ST_PASS(1),         F_ALWAYS, ST_REF(0x3c), 0,    0    },
        { "replace",         0x40, ST_PASS(2),         F_ALWAYS, ST_REF(0x3c), 0x3c, 0x3c },
        { "incr",            0x40, ST_PASS(3),         F_ALWAYS, ST_REF(0x3c), 0x41, 0x41 },
        { "decr",            0x40, ST_PASS(4),         F_ALWAYS, ST_REF(0x3c), 0x3f, 0x3f },
        { "invert",          0x40, ST_PASS(5),         F_ALWAYS, ST_REF(0x3c), 0xbf, 0xbf },
        { "fail-op-replace", 0x40, ST_FAIL(2),         F_ALWAYS, ST_REF(0x3c), 0x3c, 0x3c },
        { "zfail-op-incr",   0x40, ST_ZFAIL(3),        F_NEVER,  ST_REF(0x3c), 0x41, 0x41 },
        { "write-mask-0f",   0xa5, ST_PASS(2),         F_ALWAYS, 0x0fff003cu,  0xac, 0xac },
        { "incr-saturates",  0xff, ST_PASS(3),         F_ALWAYS, ST_REF(0),    0xff, 0xff },
        /* the R100 decrements with wrap (Mesa radeon_state.c; rreg-e-stencil-r100-bug) */
        { "decr-saturates",  0x00, ST_PASS(4),         F_ALWAYS, ST_REF(0),    0x00, 0xff },
    };
    stencil_run(r, &g, t, sizeof(t) / sizeof(t[0]));
    g3_close(r);
}

static void
e_stencil_r100_bug(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-stencil-r100-bug", "3D chapter Depth and stencil: on the R100 decrement and "
                                               "increment-wrap both decrement with wrap, decrement-wrap and invert "
                                               "both invert (Mesa radeon_state.c)"))
        return;
    if (!r->tcl) {
        rr_skip(r, "R100 only");
        return;
    }
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 2, 0);
    static const st_op t[] = {
        { "decr-at-0",      0x00, ST_PASS(4), F_ALWAYS, ST_REF(0), 0, 0xff },
        { "incr-wrap-at-5", 0x05, ST_PASS(6), F_ALWAYS, ST_REF(0), 0, 0x04 },
        { "decr-wrap-at-5", 0x05, ST_PASS(7), F_ALWAYS, ST_REF(0), 0, 0xfa },
        { "invert-at-5",    0x05, ST_PASS(5), F_ALWAYS, ST_REF(0), 0, 0xfa },
    };
    stencil_run(r, &g, t, sizeof(t) / sizeof(t[0]));
    g3_close(r);
}

static void
e_stencil_wrap(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-stencil-wrap", "3D chapter Depth and stencil: codes 6 increment wrap, 7 decrement wrap "
                                           "(Mesa radeon_reg.h); the R100 as its bug (Mesa radeon_state.c)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 2, 0);
    static const st_op t[] = {
        { "incr-wrap-at-ff", 0xff, ST_PASS(6), F_ALWAYS, ST_REF(0), 0x00, 0xfe },
        { "incr-wrap-at-5",  0x05, ST_PASS(6), F_ALWAYS, ST_REF(0), 0x06, 0x04 },
        { "decr-wrap-at-0",  0x00, ST_PASS(7), F_ALWAYS, ST_REF(0), 0xff, 0xff },
        { "decr-wrap-at-5",  0x05, ST_PASS(7), F_ALWAYS, ST_REF(0), 0x04, 0xfa },
    };
    stencil_run(r, &g, t, sizeof(t) / sizeof(t[0]));
    g3_close(r);
}

static void
e_zfloat(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zfloat", "3D chapter Depth and stencil: DEPTH_FORMAT 5 32-bit float (IEEE single), 3 "
                                     "24-bit float (Mesa radeon_reg.h); 3's layout open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 5, 0);
    g3_zfill(r, &g, 0.5f, 0, 0);
    zcheck(r, &g, 10, 10, 0x3f000000u, 2);
    rb3d(r, &g, RB_Z);
    reg(r, RB3D_ZSTENCILCNTL, 5 | ZS_TEST(F_LESS));
    ref_begin(&g.c, 0);
    zref_fill(0.5f);
    zrect(r, 4, 4, 27, 27, 0.25f, 0xff00ff00u, F_LESS, 0);
    zrect(r, 36, 4, 59, 27, 0.75f, 0xffff0000u, F_LESS, 0);
    zrect(r, 4, 36, 27, 59, 0.5f, 0xff0000ffu, F_LESS, 0);
    g3_sync(r);
    ref_check(r, &g, "float-less");
    rr_note(r, "format 3 (24-bit float) is not described: its dword at a Z of 0.5 logged (the model's inferred "
               "layout, the IEEE single's top 24 bits under the stencil byte, stores 3F0000h)");
    g3_depth(r, &g, 3, 0);
    g3_zfill(r, &g, 0.5f, 0, 0);
    rr_info(r, "format 3: depth dword at (10,10)", zread(r, &g, 10, 10));
    rb3d(r, &g, RB_Z);
    reg(r, RB3D_ZSTENCILCNTL, 3 | ZS_TEST(F_LESS));
    ref_begin(&g.c, 0);
    zref_fill(0.5f);
    zrect(r, 4, 4, 27, 27, 0.25f, 0xff00ff00u, F_LESS, 0);
    zrect(r, 36, 4, 59, 27, 0.75f, 0xffff0000u, F_LESS, 0);
    zrect(r, 4, 36, 27, 59, 0.5f, 0xff0000ffu, F_LESS, 0);
    g3_sync(r);
    ref_check(r, &g, "float24-less");
    g3_close(r);
}

static void
e_depth_endian(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-depth-endian", "3D chapter Depth and stencil: DEPTHPITCH DEPTH_ENDIAN [19:18] 1 word, 2 "
                                           "dword swap (Mesa radeon_reg.h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const struct {
        u32 zfmt, endian;
    } t[2] = {
        { 0, 1 },
        { 4, 2 }
    };
    for (u32 k = 0; k < 2; k++) {
        g3_depth(r, &g, t[k].zfmt, 0);
        reg(r, RB3D_DEPTHPITCH, (g.z.pitch / g.z.bpp) | (t[k].endian << 18));
        g3_zfill(r, &g, 0.25f, 0, 0);
        u32 v = zread(r, &g, 10, 10);
        if (k == 0)
            check_near(r, "16-bit, word swap: the depth read and swapped back (3FFFh)", 0x3fff, swap16(v) & 0xffff, 2);
        else
            check_near(r, "32-bit, dword swap: the depth read and swapped back (3FFFFFFFh)", 0x3fffffffu, swap32(v),
                       0x400);
        /* the test reads the depth back through the same swap: 0.5 fails against 0.25, 0.125 passes */
        rb3d(r, &g, RB_Z);
        reg(r, RB3D_ZSTENCILCNTL, t[k].zfmt | ZS_TEST(F_LESS));
        ref_begin(&g.c, 0);
        zref_fill(0.25f);
        zrect(r, 4, 4, 27, 27, 0.5f, 0xffff0000u, F_LESS, 0);
        zrect(r, 36, 4, 59, 27, 0.125f, 0xff00ff00u, F_LESS, 0);
        g3_sync(r);
        ref_check(r, &g, k ? "32-bit-test" : "16-bit-test");
    }
    g3_close(r);
}

/* 8 x 8 blocks of 8 x 4 pixels at depths k/80, written, then every depth pixel read at zoff's address: rows on the
   RV100, Mesa's tiles on the R100. The depth pixels off by more than 2 (16-bit) or 2 << 16 (32-bit). */
static void
depth_layout(rr *r, g3 *g, const char *what)
{
    rb3d(r, g, RB_Z);
    reg(r, RB3D_ZSTENCILCNTL, g->zfmt | ZS_TEST(F_ALWAYS) | ZS_WRITE);
    for (u32 b = 0; b < 64; b++) {
        u32 x = 8 * (b % 8), y = 4 * (b / 8);
        g3_rect(r, (float) x - 0.5f, (float) y - 0.5f, (float) x + 7.5f, (float) y + 3.5f, (float) (b + 1) / 80.0f, 0);
    }
    g3_sync(r);
    u32 bad = 0;
    for (u32 y = 0; y < 32; y++)
        for (u32 x = 0; x < 64; x++) {
            u32 b = (y / 4) * 8 + x / 8, want = (u32) ((float) (b + 1) / 80.0f * 65535.0f + 0.5f);
            u32 got = zread(r, g, x, y);
            if (g->z.bpp == 4)
                got >>= 16;
            if (absdiff(want, got) > 2) {
                if (bad < 4)
                    rr_note(r, "%s (%u,%u) depth %x want %x", what, x, y, got, want);
                bad++;
            }
        }
    char w[96];
    rr_sprintf(w, sizeof(w), "%s: depth pixels off at the %s address", what, (r->tcl || g->ztile) ? "tiled" : "linear");
    rr_check(r, w, 0, bad);
}

static void
e_depth_linear(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-depth-linear", "3D chapter Depth buffer tiling: the RV100 keeps depth in rows without "
                                           "HyperZ (Mesa; xf86-video-ati radeon_accel.c)"))
        return;
    if (r->tcl) {
        rr_skip(r, "RV100 only; the R100 tiles depth (rreg-e-depth-tiled)");
        return;
    }
    if (!g3_open(r, &g, 64, 32, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    depth_layout(r, &g, "16-bit");
    g3_close(r);
}

static void
e_depth_rv100_tiled(rr *r)
{
    static const char *what[3][2] = {
        { "16-bit macro",           "32-bit macro"           },
        { "16-bit micro",           "32-bit micro"           },
        { "16-bit macro and micro", "32-bit macro and micro" }
    };
    g3 g;
    if (!rr_case(r, "rreg-e-depth-rv100-tiled",
                 "3D chapter Depth buffer tiling: the RV100's depth in the colour tilings under DEPTHPITCH bits 16 and "
                 "17 (6.13.3276 atioglxx.dll, decompiled; Catalyst 6.2, 6.11 and XP in-box traces set both)"))
        return;
    if (r->tcl) {
        rr_skip(r, "RV100 only; the R100 tiles depth its own way (rreg-e-depth-tiled)");
        return;
    }
    if (!g3_open(r, &g, 128, 32, CFMT_ARGB8888))
        return;
    for (u32 t = 1; t <= 3; t++)
        for (u32 k = 0; k < 2; k++) {
            g3_depth(r, &g, k ? 4 : 0, 0);
            g.ztile = t << 16;
            reg(r, RB3D_DEPTHPITCH, (g.z.pitch / g.z.bpp) | g.ztile);
            depth_layout(r, &g, what[t - 1][k]);
        }
    g3_close(r);
}

static void
e_depth_tiled(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-depth-tiled", "3D chapter Depth buffer tiling: the R100 always writes depth tiled, at "
                                          "Mesa's address (radeon_fbo.c; xf86-video-ati radeon_accel.c)"))
        return;
    if (!r->tcl) {
        rr_skip(r, "R100 only; the RV100 keeps depth in rows (rreg-e-depth-linear)");
        return;
    }
    if (!g3_open(r, &g, 64, 32, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    depth_layout(r, &g, "16-bit");
    g3_depth(r, &g, 4, 0);
    depth_layout(r, &g, "32-bit");
    g3_close(r);
}

/* 3D_CLEAR_ZMASK as the DRM sends it: ZCACHE flushed first (Linux radeon_state.c). */
static void
zmask_clear(rr *r, u32 first, u32 count, u32 mask)
{
    u32 p[3] = { first, count, mask };
    reg(r, RB3D_ZCACHE_CTLSTAT, 5);
    rr_pkt3(r, OP_ZMASK, 3, p);
}

/* Every Z-mask entry of the depth buffer: 16 x 16 tiles on the RV100, 16 x 8 pairs on the R100. */
static void
zmask_all(rr *r, const g3 *g, u32 mask)
{
    zmask_clear(r, 0, (g->z.w / 16) * (g->z.h / (r->tcl ? 8 : 16)), mask);
}

static void
e_hiz(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-hiz", "3D chapter HyperZ: Z_HIERARCHY_ENABLE, DEPTH_HYPERZ: HiZ only skips what fails "
                                  "(Morein, Graphics Hardware 2000); cleared with the DRM's 3FFF3FFFh"))
        return;
    if (!r->tcl) {
        rr_skip(r, "the RV100 has no HiZ (Linux radeon_cp.c RADEON_HAS_HIERZ)");
        return;
    }
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    reg(r, RB3D_DEPTHPITCH, (g.z.pitch / 2) | (3u << 16));
    reg(r, RB3D_DEPTHCLEARVALUE, 0xffff);
    reg(r, RB3D_ZMASKOFFSET, 0);
    rb3d(r, &g, RB_Z);
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        zmask_all(r, &g, 0x3fff3fffu);
        reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS) | ZS_WRITE | ZS_DECOMP | (k ? ZS_HIER : 0));
        zscene(r, &g, 1.0f);
        g3_sync(r);
        ref_check(r, &g, k ? "hiz-on" : "hiz-off");
    }
    g3_close(r);
}

static void
e_zcomp(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zcomp", "3D chapter HyperZ: Z compression per 8x8 block, lossless (Morein); Mesa's "
                                    "Z_COMPRESSION, Z_DECOMPRESSION and FORCE_Z_DIRTY (radeon_state_init.c)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    reg(r, RB3D_DEPTHCLEARVALUE, 0xffff);
    reg(r, RB3D_ZMASKOFFSET, 0);
    rb3d(r, &g, RB_Z);
    static const u32   flags[3] = { ZS_COMP | ZS_DECOMP, ZS_COMP | ZS_DECOMP | ZS_DIRTY, ZS_DECOMP };
    static const char *name[3]  = { "compress", "compress-force-dirty", "decompress-only" };
    for (u32 k = 0; k < 3; k++) {
        g3_clear(r, &g, 0);
        zmask_all(r, &g, 0);
        reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS) | ZS_WRITE | flags[k]);
        zscene(r, &g, 1.0f);
        g3_sync(r);
        ref_check(r, &g, name[k]);
    }
    rr_note(r, "the compressed tile format is not documented: a depth dword logged");
    rr_info(r, "depth at (30,30) after compressed writes", zread(r, &g, 30, 30));
    g3_close(r);
}

static void
e_zclear_alias(rr *r)
{
    if (!rr_case(r, "rreg-e-zclear-alias",
                 "3D chapter HyperZ: RB3D_DEPTHCLEARVALUE and ZMASKOFFSET answer at 3230h-3234h and 1C30h-1C34h "
                 "(7189 and Catalyst 6.2 traces; Linux d524c813)"))
        return;
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "the CP did not start");
        return;
    }
    reg(r, RB3D_CLEARVALUE_ALIAS, 0x0012ffffu); /* the 7189 writes 1C30h in its context block */
    rr_cp_wait(r, 2000);
    rr_check(r, "3230h after a ring write of 1C30h", 0x0012ffffu, rd(r, RB3D_DEPTHCLEARVALUE));
    wr(r, RB3D_ZMASKOFFSET, 0x00000040u);
    rr_check(r, "1C34h after an MMIO write of 3234h", 0x00000040u, rd(r, RB3D_ZMASKOFFSET_ALIAS));
    wr(r, RB3D_DEPTHCLEARVALUE, 0x0000ffffu);
    rr_check(r, "1C30h after an MMIO write of 3230h", 0x0000ffffu, rd(r, RB3D_CLEARVALUE_ALIAS));
    wr(r, RB3D_ZMASKOFFSET, 0);
    g3_close(r);
}

/* Z-mask cases: every entry kept (as Catalyst sends FFFFFFFFh), the depth written to 0.0625 by a draw, clears, then
   a LESS draw at 0.5 reading through Z_DECOMPRESSION: it lands on cleared tiles only. */
static void
zmask_begin(rr *r, g3 *g)
{
    g3_depth(r, g, 0, 0);
    reg(r, RB3D_DEPTHCLEARVALUE, 0xffff);
    reg(r, RB3D_ZMASKOFFSET, 0);
    zmask_all(r, g, 0xffffffffu);
    g3_zfill(r, g, 0.0625f, 0, 0);
}

static void
zmask_probe(rr *r, const g3 *g)
{
    rb3d(r, g, RB_Z);
    reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS) | ZS_DECOMP);
    g3_rect(r, -0.5f, -0.5f, (float) g->c.w - 0.5f, (float) g->c.h - 0.5f, 0.5f, 0xffffffffu);
    g3_sync(r);
}

static void
e_zmask_rv100(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zmask-rv100", "3D chapter HyperZ: RV100 3D_CLEAR_ZMASK entries of 16x16, [0] 32 an entry, "
                                          "cleared when the mask is 0 (Catalyst 6.2 trace C0023200h, 0, 300h, 0)"))
        return;
    if (r->tcl) {
        rr_skip(r, "RV100 only (rreg-e-zmask-r100)");
        return;
    }
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    zmask_begin(r, &g);
    zmask_clear(r, 0, 8, 0);                 /* entries 0-7: lines 0-31 */
    zmask_clear(r, 32 * 13, 1, 0);           /* entry 13: x 16-31, lines 48-63 */
    zmask_clear(r, 32 * 14, 1, 0xffffffffu); /* entry 14 kept */
    zmask_probe(r, &g);
    ref_begin(&g.c, 0);
    ref_box(0, 0, 63, 31, 0xffffffffu);
    ref_box(16, 48, 31, 63, 0xffffffffu);
    ref_check(r, &g, "cleared-tiles");
    rr_note(r, "what memory a cleared tile holds is open (compressed state): logged");
    rr_info(r, "depth in memory at (8,8), a cleared tile", zread(r, &g, 8, 8));
    rr_info(r, "depth in memory at (40,56), a kept tile", zread(r, &g, 40, 56));
    g3_close(r);
}

static void
e_zmask_r100(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zmask-r100", "3D chapter HyperZ: R100 entries a dword of two 8x8 tiles, [0] 2 an entry, "
                                         "a tile cleared when [15:14] or [31:30] is 00 (7189 trace; Linux "
                                         "radeon_state.c)"))
        return;
    if (!r->tcl) {
        rr_skip(r, "R100 only (rreg-e-zmask-rv100)");
        return;
    }
    if (!g3_open(r, &g, 64, 48, CFMT_ARGB8888))
        return;
    zmask_begin(r, &g);
    zmask_clear(r, 0, 16, 0x3fc03fc0u); /* the 7189's mask: lines 0-31 */
    zmask_clear(r, 32, 4, 0x0000c000u); /* lines 32-39: the right tile of each pair */
    zmask_clear(r, 40, 4, 0xc000c000u); /* lines 40-47 kept */
    zmask_probe(r, &g);
    ref_begin(&g.c, 0);
    ref_box(0, 0, 63, 31, 0xffffffffu);
    for (u32 x = 8; x < 64; x += 16)
        ref_box(x, 32, x + 7, 39, 0xffffffffu);
    ref_check(r, &g, "cleared-tiles");
    g3_close(r);
}

static void
e_zmask_ram(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zmask-ram", "3D chapter HyperZ: the Z-mask RAM size, ZMASKOFFSET and the RV100's mask "
                                        "bits are not documented (the DRM writes ZMASKOFFSET 0)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    rr_note(r, "all open: pixels the probe draws logged; the RAM's size is not probed (a clear past it may reach "
               "video memory)");
    zmask_begin(r, &g);
    reg(r, RB3D_ZMASKOFFSET, 0x40);
    zmask_clear(r, 0, 4, 0);
    reg(r, RB3D_ZMASKOFFSET, 0);
    zmask_probe(r, &g);
    rr_info(r, "first row cleared under ZMASKOFFSET 40h: pixels drawn", count_not(r, &g, 0));
    if (!r->tcl) {
        g3_clear(r, &g, 0);
        zmask_begin(r, &g);
        zmask_clear(r, 0, 4, 1);
        zmask_probe(r, &g);
        rr_info(r, "RV100 mask 1 over the first row: pixels drawn", count_not(r, &g, 0));
    }
    g3_close(r);
}

static void
e_hiz_data(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-hiz-data", "3D chapter HyperZ: R100 HiZ data [13:0], [29:16]; the DRM's 3FFF3FFFh clear "
                                       "under HiZ (Linux d524c813 radeon_state.c); the encoding open"))
        return;
    if (!r->tcl) {
        rr_skip(r, "R100 only");
        return;
    }
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    reg(r, RB3D_DEPTHPITCH, (g.z.pitch / 2) | (3u << 16));
    reg(r, RB3D_DEPTHCLEARVALUE, 0xffff);
    reg(r, RB3D_ZMASKOFFSET, 0);
    static const u32 mask[2] = { 0x3fff3fffu, 0 };
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        zmask_all(r, &g, mask[k]);
        rb3d(r, &g, RB_Z);
        reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS) | ZS_DECOMP | ZS_HIER);
        g3_rect(r, -0.5f, -0.5f, 63.5f, 63.5f, 0.5f, 0xffffffffu);
        g3_sync(r);
        if (!k) {
            ref_begin(&g.c, 0);
            ref_box(0, 0, 63, 63, 0xffffffffu);
            ref_check(r, &g, "hiz-3fff-cleared");
        } else {
            rr_note(r, "HiZ data 0 on cleared tiles: the encoding is open, pixels drawn logged");
            rr_info(r, "HiZ data 0: pixels drawn", count_not(r, &g, 0));
        }
    }
    g3_close(r);
}

/* ---- E154-E158: blend ---- */

static const u32 bl_s = 0x99f06030u; /* the source drawn */

/* Factor code (OpenGL 32-42 or Direct3D 1-11) for channel ch (0 B to 3 A) of source s over destination d. */
static float
bl_factor(u32 code, u32 s, u32 d, u32 ch)
{
    float sc = (float) chan(s, ch) / 255.0f, dc = (float) chan(d, ch) / 255.0f;
    float sa = (float) chan(s, 3) / 255.0f, da = (float) chan(d, 3) / 255.0f;
    switch (code) {
        case 2:
        case 33:
            return 1.0f;
        case 3:
        case 34:
            return sc;
        case 4:
        case 35:
            return 1.0f - sc;
        case 9:
        case 36:
            return dc;
        case 10:
        case 37:
            return 1.0f - dc;
        case 5:
        case 38:
            return sa;
        case 6:
        case 39:
            return 1.0f - sa;
        case 7:
        case 40:
            return da;
        case 8:
        case 41:
            return 1.0f - da;
        case 11:
        case 42:
            return ch == 3 ? 1.0f : (sa < 1.0f - da ? sa : 1.0f - da);
        default:
            return 0.0f;
    }
}

/* dst' = src Fs + dst Fd, or src Fs - dst Fd for COMB_FCN 2 and 3, clamped (the 3D chapter's Alpha blend); D3D 12
   and 13 as the source set both factors. */
static u32
bl_ref(u32 src, u32 dst, u32 comb, u32 s, u32 d)
{
    u32 v = 0;
    for (u32 ch = 0; ch < 4; ch++) {
        float sa = (float) chan(s, 3) / 255.0f;
        float fs = bl_factor(src, s, d, ch), fd = bl_factor(dst, s, d, ch);
        if (src == 12 || src == 13) {
            fs = src == 12 ? sa : 1.0f - sa;
            fd = 1.0f - fs;
        }
        float a = (float) chan(s, ch) * fs, b = (float) chan(d, ch) * fd;
        v |= byte_of((comb & 2) ? a - b : a + b) << (8 * ch);
    }
    return v;
}

/* Square k (6 x 6 at 8 (k mod 8), 8 (k / 8)) blended by codes[k] = src | dst << 8 | comb << 16 over d. */
static void
blend_squares(rr *r, const g3 *g, const u32 *codes, u32 n, u32 d, const char *what)
{
    g3_clear(r, g, d);
    rb3d(r, g, RB_BLEND);
    ref_begin(&g->c, d);
    for (u32 k = 0; k < n; k++) {
        u32 x = 8 * (k % 8), y = 8 * (k / 8);
        u32 src = codes[k] & 0xff, dst = (codes[k] >> 8) & 0xff, comb = codes[k] >> 16;
        reg(r, RB3D_BLENDCNTL, (comb << 12) | (src << 16) | (dst << 24));
        g3_rect(r, (float) x - 0.5f, (float) y - 0.5f, (float) x + 5.5f, (float) y + 5.5f, 0.5f, bl_s);
        ref_box(x, y, x + 5, y + 5, bl_ref(src, dst, comb, bl_s, d));
    }
    g3_sync(r);
    rr_note(r, "%s: within 2 a channel (the blend's rounding is not documented)", what);
    ref_near(r, g, what, 2);
    rb3d(r, g, 0);
}

static void
e_blend_gl(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-blend-gl", "3D chapter RB3D_BLENDCNTL: OpenGL factor codes 32-42 (Mesa radeon_reg.h; "
                                       "Catalyst 6.2 OpenGL 27260000h)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    u32 codes[21], n = 0;
    for (u32 c = 32; c <= 42; c++)
        codes[n++] = c | (32u << 8);
    for (u32 c = 32; c <= 41; c++)
        codes[n++] = 32 | (c << 8);
    blend_squares(r, &g, codes, n, 0x402080c0u, "gl-factors");
    g3_close(r);
}

static void
e_blend_d3d(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-blend-d3d", "3D chapter RB3D_BLENDCNTL: Direct3D D3DBLEND codes 1-13, 12 and 13 as the "
                                        "source (XP 6.13.3276 traces 06050000h, 01090000h; SDK)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    u32 codes[23], n = 0;
    for (u32 c = 1; c <= 13; c++)
        codes[n++] = c | (1u << 8);
    for (u32 c = 1; c <= 10; c++)
        codes[n++] = 1 | (c << 8);
    blend_squares(r, &g, codes, n, 0x402080c0u, "d3d-factors");
    g3_close(r);
}

static void
e_blend_comb(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-blend-comb", "3D chapter RB3D_BLENDCNTL COMB_FCN: 0 add clamped, 2 subtract clamped "
                                         "(Mesa radeon_reg.h); 1 and 3 unclamped, open on an 8-bit buffer"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    const u32 one      = 33 | (33u << 8);
    u32       codes[2] = { one, one | (2u << 16) };
    blend_squares(r, &g, codes, 2, 0x402080c0u, "add-and-subtract");
    rr_note(r, "the unclamped forms on an 8-bit buffer are not described: pixels logged");
    g3_clear(r, &g, 0x402080c0u);
    rb3d(r, &g, RB_BLEND);
    for (u32 k = 0; k < 2; k++) {
        reg(r, RB3D_BLENDCNTL, ((1u + 2 * k) << 12) | (33u << 16) | (33u << 24));
        g3_rect(r, 8.0f * (float) k - 0.5f, -0.5f, 8.0f * (float) k + 5.5f, 5.5f, 0.5f, bl_s);
    }
    g3_sync(r);
    rr_info(r, "COMB_FCN 1, one + one: pixel (2,2)", rr_px(r, &g.c, 2, 2));
    rr_info(r, "COMB_FCN 3, one - one: pixel (10,2)", rr_px(r, &g.c, 10, 2));
    rb3d(r, &g, 0);
    g3_close(r);
}

static void
e_blend_saturate(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-blend-saturate", "3D chapter Alpha blend: SRC_ALPHA_SATURATE (f, f, f, 1), f = min(src "
                                             "alpha, 1 - dst alpha) (SDK); GL 42, D3D 11"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const u32 codes[2] = { 42 | (32u << 8), 11 | (1u << 8) };
    blend_squares(r, &g, codes, 2, 0x402080c0u, "dst-alpha-40");
    blend_squares(r, &g, codes, 2, 0xc02080c0u, "dst-alpha-c0");
    g3_close(r);
}

static void
e_blend_other(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-blend-other", "3D chapter RB3D_BLENDCNTL: codes outside 1-13 and 32-42 are not described "
                                          "(the model reads them as zero)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const u32 codes[6] = { 0, 14, 15, 31, 43, 63 };
    rr_note(r, "open: each code as the source over a destination factor of zero, the pixel logged");
    g3_clear(r, &g, 0x402080c0u);
    rb3d(r, &g, RB_BLEND);
    for (u32 k = 0; k < 6; k++) {
        reg(r, RB3D_BLENDCNTL, (codes[k] << 16) | (32u << 24));
        g3_rect(r, 8.0f * (float) k - 0.5f, -0.5f, 8.0f * (float) k + 5.5f, 5.5f, 0.5f, bl_s);
    }
    g3_sync(r);
    for (u32 k = 0; k < 6; k++) {
        char w[48];
        rr_sprintf(w, sizeof(w), "source code %u: pixel (%u,2)", codes[k], 8 * k + 2);
        rr_info(r, w, rr_px(r, &g.c, 8 * k + 2, 2));
    }
    rb3d(r, &g, 0);
    g3_close(r);
}

/* ---- E162-E171: rounding, the unknown RB3D bits, occlusion, caches, sync, busy, time, readback ---- */

static void
e_round(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-round", "3D chapter RB3D_CNTL ROUND_ENABLE: round instead of truncate to the colour "
                                    "format (Mesa radeon_reg.h, its \"round\" colour reduction)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_RGB565))
        return;
    /* R 0Fh, G 07h, B 1Fh: truncated 1, 1, 3 (0823h); rounded 2, 2, 4 (1044h) */
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        rb3d(r, &g, k ? RB_ROUND : 0);
        g3_rect(r, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, 0xff0f071fu);
        g3_sync(r);
        ref_begin(&g.c, 0);
        ref_box(0, 0, 31, 31, k ? 0x1044 : 0x0823);
        ref_check(r, &g, k ? "rounded" : "truncated");
    }
    rb3d(r, &g, 0);
    g3_close(r);
}

static void
e_rb3d_unknown(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-rb3d-unknown", "3D chapter RB3D_CNTL: ZBLOCK16 (Mesa and the DRM set it on every R100 "
                                           "draw), DEPTH_XZ_OFFSET_ENABLE, CLRCMP_FLIP_ENABLE: meaning unknown"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    static const u32   bit[3]  = { RB_ZBLOCK16, RB_XZ_OFFSET, RB_CLRCMP };
    static const char *name[3] = { "ZBLOCK16: pixels unlike the depth scene", "DEPTH_XZ_OFFSET: pixels unlike it",
                                   "CLRCMP_FLIP: pixels unlike it" };
    rr_note(r, "the three bits are not described: pixels unlike the plain LESS scene logged");
    for (u32 k = 0; k < 3; k++) {
        g3_zfill(r, &g, 1.0f, 0, 0);
        rb3d(r, &g, RB_Z | bit[k]);
        reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS) | ZS_WRITE);
        zscene(r, &g, 1.0f);
        g3_sync(r);
        rr_info(r, name[k], count_off(r, &g));
    }
    rb3d(r, &g, 0);
    g3_close(r);
}

static void
e_zpass(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-zpass", "3D chapter Occlusion count: RB3D_ZPASS_DATA counts pixels passing the depth test "
                                    "from a 0 write; a ZPASS_ADDR write stores the count there (Mesa; Linux r100.c)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, 0);
    g3_zfill(r, &g, 0.5f, 0, 0);
    rb3d(r, &g, RB_Z);
    reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS));
    reg(r, RB3D_ZPASS_DATA, 0);
    g3_rect(r, 7.5f, 7.5f, 15.5f, 15.5f, 0.25f, 0xffffffffu);  /* 64 pixels pass */
    g3_rect(r, 31.5f, 7.5f, 39.5f, 15.5f, 0.75f, 0xffffffffu); /* 64 fail */
    g3_sync(r);
    rr_check(r, "RB3D_ZPASS_DATA: the pixels that passed", 64, rd(r, RB3D_ZPASS_DATA));
    u32 at = rr_alloc(r, 16, 16);
    vwr32(r, at, 0xdeadbeefu);
    reg(r, RB3D_ZPASS_ADDR, rr_mc(r, at));
    g3_sync(r);
    rr_check(r, "the count stored at RB3D_ZPASS_ADDR", 64, vrd32(r, at));
    reg(r, RB3D_ZPASS_DATA, 0);
    reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_NEVER));
    g3_rect(r, 7.5f, 7.5f, 15.5f, 15.5f, 0.25f, 0xffffffffu);
    g3_sync(r);
    rr_check(r, "RB3D_ZPASS_DATA after a draw failing the depth test", 0, rd(r, RB3D_ZPASS_DATA));
    reg(r, RB3D_ZPASS_DATA, 5);
    reg(r, RB3D_ZSTENCILCNTL, ZS_TEST(F_LESS));
    g3_rect(r, 7.5f, 7.5f, 15.5f, 15.5f, 0.25f, 0xffffffffu);
    reg(r, RB3D_ZPASS_ADDR, rr_mc(r, at + 4));
    g3_sync(r);
    rr_check(r, "5 written, then 64 passing: the R3xx's ZB_ZPASS_DATA takes the value written (inferred)", 69,
             vrd32(r, at + 4));
    g3_close(r);
}

static void
e_cache_flush(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-cache-flush", "3D chapter Caches: RB3D_DSTCACHE_CTLSTAT 0Fh flushes and frees, "
                                          "ZCACHE_CTLSTAT 05h, bit 31 BUSY polled until clear (Linux radeon_cp.c)"))
        return;
    if (!g3_open(r, &g, 256, 256, CFMT_ARGB8888))
        return;
    g3_depth(r, &g, 0, ZS_TEST(F_ALWAYS) | ZS_WRITE);
    rb3d(r, &g, RB_Z);
    g3_rect(r, -0.5f, -0.5f, 255.5f, 255.5f, 0.5f, 0xff808080u);
    rr_cp_wait(r, 2000);
    static const struct {
        const char *name;
        u32         off, v;
    } c[2] = {
        { "RB3D_DSTCACHE_CTLSTAT", RB3D_DSTCACHE_CTLSTAT, 0xf },
        { "RB3D_ZCACHE_CTLSTAT",   RB3D_ZCACHE_CTLSTAT,   5   }
    };
    rr_note(r, "whether BUSY shows during the flush is open (the model reads 0): the first read logged");
    for (u32 k = 0; k < 2; k++) {
        char w[80];
        wr(r, c[k].off, c[k].v);
        u32 v = rd(r, c[k].off), t0 = plat_ms();
        rr_sprintf(w, sizeof(w), "%s read at once after writing %xh", c[k].name, c[k].v);
        rr_info(r, w, v);
        while ((v & 0x80000000u) && plat_ms() - t0 < 2000)
            v = rd(r, c[k].off);
        rr_sprintf(w, sizeof(w), "%s BUSY clear", c[k].name);
        rr_check_mask(r, w, 0x80000000u, 0, v);
    }
    rr_check(r, "pixel (200,200) after the flush", 0xff808080u, rr_px(r, &g.c, 200, 200));
    rb3d(r, &g, 0);
    g3_close(r);
}

static void
e_cache_mode(rr *r)
{
    if (!rr_case(r, "rreg-e-cache-mode", "3D chapter Caches: RB3D_DSTCACHE_MODE [1:0], [3:2], [9:8], [11:10], 16, 24, "
                                         "25 (xf86-video-ati radeon_reg.h); ZCACHE_MODE has no known fields"))
        return;
    if (!r->cp_on && !rr_cp_start(r, 4096)) {
        rr_skip(r, "the CP did not start");
        return;
    }
    g3_sync(r);
    u32 keep = rd(r, RB3D_DSTCACHE_MODE), zkeep = rd(r, RB3D_ZCACHE_MODE);
    rr_note(r, "values after POST are open (a real RV100 read 300h under X): logged");
    rr_info(r, "RB3D_DSTCACHE_MODE as found", keep);
    rr_info(r, "RB3D_ZCACHE_MODE as found", zkeep);
    static const u32 pat[3] = { 0x01010504u, 0x02000a08u, 0x00000003u };
    for (u32 k = 0; k < 3; k++) {
        char w[64];
        wr(r, RB3D_DSTCACHE_MODE, pat[k]);
        rr_sprintf(w, sizeof(w), "RB3D_DSTCACHE_MODE fields after writing %08x", pat[k]);
        rr_check_mask(r, w, 0x03010f0fu, pat[k], rd(r, RB3D_DSTCACHE_MODE));
    }
    wr(r, RB3D_DSTCACHE_MODE, keep);
    wr(r, RB3D_ZCACHE_MODE, 0xffffffffu);
    rr_info(r, "RB3D_ZCACHE_MODE after writing FFFFFFFFh", rd(r, RB3D_ZCACHE_MODE));
    wr(r, RB3D_ZCACHE_MODE, zkeep);
    g3_close(r);
}

static void
e_isync_3d(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-isync-3d", "3D chapter Caches and synchronisation: ISYNC_CNTL TRIG3D_IDLE2D holds a 3D "
                                       "trigger write while 2D works (M6 RRG pp. 2-80, 2-81)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    u32 isync = rd(r, ISYNC_CNTL);
    reg(r, ISYNC_CNTL, isync | ISYNC_TRIG3D);
    reg(r, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fffu);
    reg(r, DP_WRITE_MSK, 0xffffffffu);
    reg(r, DP_CNTL, 3);
    /* PAINT_MULTI as the Linux DRM clears: GMC DST_PITCH_OFFSET_CNTL, solid brush, ARGB8888, colour source, PATCOPY,
       no colour compare; then at once RB3D_CNTL (a trigger) and a 3D rectangle over part of it */
    u32 p[5] = { 0x10f036d2u, (g.c.pitch / 64) << 22 | (rr_mc(r, g.c.off) >> 10), 0xff0000ffu, 0, (48u << 16) | 48 };
    rr_pkt3(r, OP_PAINT_M, 5, p);
    rb3d(r, &g, 0);
    g3_rect(r, 15.5f, 15.5f, 63.5f, 63.5f, 0.5f, 0xff00ff00u);
    g3_sync(r);
    reg(r, ISYNC_CNTL, isync);
    ref_begin(&g.c, 0);
    ref_box(0, 0, 47, 47, 0xff0000ffu);
    ref_box(16, 16, 63, 63, 0xff00ff00u);
    ref_check(r, &g, "3d-after-2d");
    g3_close(r);
}

/* n full rectangles over a 512 x 512 ARGB8888 buffer: 262144 n fragments. */
static void
big_draws(rr *r, u32 n)
{
    for (u32 k = 0; k < n; k++)
        g3_rect(r, -0.5f, -0.5f, 511.5f, 511.5f, 0.5f, 0xff000000u | (k * 0x0f0f0f));
}

static void
e_busy(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-busy", "3D chapter Caches and synchronisation: RBBM_STATUS RB3D, SE, RE, TAM, TDM, PB busy "
                                   "(19-24) while 3D works; WAIT_UNTIL 15 3D idle, 17 3D idle-clean (M6 RRG pp. 2-78 "
                                   "to 2-83)"))
        return;
    if (!g3_open(r, &g, 512, 512, CFMT_ARGB8888))
        return;
    big_draws(r, 16);
    rr_cp_kick(r);
    u32 seen = 0, t0 = plat_ms();
    for (;;) {
        u32 st = rd(r, RBBM_STATUS);
        seen |= st;
        if ((rd(r, CP_RB_RPTR) & (r->ring_dw - 1)) == r->wptr && !(st & GUI_ACTIVE))
            break;
        if (plat_ms() - t0 > 4000)
            break;
    }
    rr_info(r, "RBBM_STATUS bits seen while the draws ran", seen);
    rr_check(r, "a 3D busy bit (19-24) seen while the draws ran", 1, (seen & RBBM_3D_BUSY) != 0);
    static const u32   wait[2] = { WAIT_3D_IDLE, WAIT_3D_IDLECLEAN };
    static const char *name[2] = { "RBBM_STATUS 3D busy bits once WAIT_UNTIL 3D_IDLE let the fence by",
                                   "RBBM_STATUS 3D busy bits once WAIT_UNTIL 3D_IDLECLEAN let the fence by" };
    for (u32 k = 0; k < 2; k++) {
        wr(r, SCRATCH_REG0 + 8, 0);
        big_draws(r, 16);
        rr_pkt0_one(r, WAIT_UNTIL, wait[k]);
        rr_pkt0_one(r, SCRATCH_REG0 + 8, 0x52520b00u + k);
        rr_cp_kick(r);
        t0 = plat_ms();
        while (rd(r, SCRATCH_REG0 + 8) != 0x52520b00u + k && plat_ms() - t0 < 4000)
            ;
        rr_check_mask(r, name[k], RBBM_3D_BUSY, 0, rd(r, RBBM_STATUS));
        g3_sync(r);
    }
    g3_close(r);
}

static void
e_draw_time(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-draw-time", "3D chapter Caches and synchronisation: a draw lasts its fragments over the "
                                        "pipelines or its bytes at the memory's rate, at SCLK (model); hardware open"))
        return;
    if (!g3_open(r, &g, 512, 512, CFMT_ARGB8888))
        return;
    g3_sync(r);
    rr_note(r, "hardware draw time is not documented: the guest's milliseconds logged");
    big_draws(r, 16);
    u32 t0 = plat_ms();
    rr_cp_wait(r, 8000);
    u32 ms = plat_ms() - t0;
    rr_info(r, "16 fills of 512x512 ARGB8888: milliseconds", ms);
    rr_info(r, "fragments a millisecond", (16u * 512 * 512) / (ms ? ms : 1));
    g3_sync(r);
    reg(r, RE_WIDTH_HEIGHT, (63u << 16) | 63);
    t0 = plat_ms(); /* the packets outgrow the ring, so the time counts from the first */
    pat_draw(r, 64, 64);
    rr_cp_wait(r, 8000);
    rr_info(r, "4096 one-pixel rectangles from the first packet: milliseconds", plat_ms() - t0);
    g3_close(r);
}

static void
e_readback(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-readback", "3D chapter Caches: the CPU sees a draw once the destination cache is flushed "
                                       "and the engine idle (Linux r100 fence); scanout not covered here"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_sync(r);
    g3_rect(r, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, 0xff4080c0u);
    rr_cp_wait(r, 2000);
    rr_note(r, "a read after idle but before a flush is open (the cache may hold the pixels): logged");
    rr_info(r, "pixel (10,10) once idle, before a flush", rr_px(r, &g.c, 10, 10));
    g3_sync(r);
    ref_begin(&g.c, 0);
    ref_box(0, 0, 31, 31, 0xff4080c0u);
    ref_check(r, &g, "after-flush");
    rr_note(r, "scanout of a 3D draw needs a CRTC mode, the display block's: not covered here");
    g3_close(r);
}

/* ---- cases that may leave the engine wedged: last ---- */

/* A sync after a draw that may wedge the engine: the engine reset and the CP restarted on a timeout (logged STUCK),
   the state set again. */
static void
g3_recover(rr *r, const g3 *g)
{
    if (g3_sync(r))
        return;
    rr_engine_reset(r);
    if (rr_cp_start(r, 4096))
        g3_defaults(r, g);
}

static void
e_mmio_draw(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-mmio-draw", "3D chapter SE_PORT_DATA0 and MMIO draws: SE_VTX_FMT, SE_VF_CNTL WALK 3, each "
                                        "vertex dword to 2000h (xf86-video-ati radeon_exa_render.c MMIO path)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    g3_sync(r);
    rr_cp_stop(r);
    via_mmio = 1;
    g3_defaults(r, &g);
    static const float t[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], 0xffff8000u);
    g3_draw_mmio(r, FMT_D3D, WALK_DATA | VF_RADEON | PRIM_TRIS, v, 3);
    if (!rr_flush_idle(r))
        rr_engine_reset(r);
    ref_begin(&g.c, 0);
    ref_tri(t, 0xffff8000u);
    ref_check(r, &g, "mmio-triangle");
    via_mmio = 0;
    if (rr_cp_start(r, 4096))
        g3_close(r);
}

static void
e_prim_other(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-prim-other", "3D chapter Primitive types: 7 TRI_TYPE_2, 9 3VRT_POINT_LIST, 10 "
                                         "3VRT_LINE_LIST, 11-15 (xf86-video-ati header only): meaning open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const u32   code[8] = { 7, 9, 10, 11, 12, 13, 14, 15 };
    static const float p[12]   = { 8, 8, 56, 8, 8, 56, 56, 8, 56, 56, 8, 56 };
    gv                 v[6];
    for (u32 i = 0; i < 6; i++)
        gv_at(&v[i], p[2 * i], p[2 * i + 1], 0xffffffffu);
    rr_note(r, "codes 7 and 9-15 are not described (the model draws nothing): pixels drawn from six vertices logged");
    for (u32 k = 0; k < 8; k++) {
        char w[48];
        g3_clear(r, &g, 0);
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | code[k], v, 6);
        g3_recover(r, &g);
        rr_sprintf(w, sizeof(w), "PRIM_TYPE %u: pixels drawn", code[k]);
        rr_info(r, w, count_not(r, &g, 0));
    }
    g3_close(r);
}

static void
e_walk0(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-walk0", "3D chapter VF_CNTL PRIM_WALK 0 (state, meaning unknown): the doc's rule is that "
                                    "it draws nothing (Model choices)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], 0xffffffffu);
    /* the same triangle in an array, so a reading of WALK 0 as a list draws it too */
    u32 size, off = g3_array(r, FMT_D3D, v, 3, &size, 0);
    g3_vbpntr1(r, off, size);
    g3_draw(r, OP_IMMD, FMT_D3D, (VF_IMMD & ~WALK_DATA) | PRIM_TRIS, v, 3);
    g3_recover(r, &g);
    rr_note(r, "hardware's WALK 0 is open; the check holds the doc's rule");
    rr_check(r, "pixels drawn under WALK 0", 0, count_not(r, &g, 0));
    g3_close(r);
}

static float
nan_f(void)
{
    union {
        u32   u;
        float f;
    } v;
    v.u = 0x7fc00000u;
    return v.f;
}

static void
e_badvtx(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-badvtx", "3D chapter SE_CNTL BADVTX_CULL_DISABLE (Mesa radeon_reg.h): clear, a triangle "
                                     "with a bad (NaN) vertex is culled, by the field's name; set, open"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float good[6] = { 36, 36, 60, 36, 36, 60 };
    gv                 v[6];
    gv_at(&v[0], 4, 4, 0xffffffffu);
    gv_at(&v[1], nan_f(), 4, 0xffffffffu);
    gv_at(&v[2], 4, 28, 0xffffffffu);
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[3 + i], good[2 * i], good[2 * i + 1], 0xff00ff00u);
    for (u32 k = 0; k < 2; k++) {
        g3_clear(r, &g, 0);
        reg(r, SE_CNTL, k ? SE_D3D : (SE_D3D & ~SE_BADVTX));
        g3_draw(r, OP_IMMD, FMT_D3D, VF_IMMD | PRIM_TRIS, v, 6);
        g3_recover(r, &g);
        ref_begin(&g.c, 0);
        ref_tri(good, 0xff00ff00u);
        if (!k) {
            ref_check(r, &g, "bad-vertex-culled");
        } else {
            rr_note(r, "with BADVTX_CULL_DISABLE set the bad triangle's pixels are open: logged");
            rr_info(r, "cull disabled: pixels unlike the good triangle alone", count_off(r, &g));
        }
    }
    g3_close(r);
}

static void
e_pkt_r200(rr *r)
{
    g3 g;
    if (!rr_case(r, "rreg-e-pkt-r200", "3D chapter Draw packets: 34h-37h are R200 packets the 3D engine does not take "
                                       "(Linux radeon_state.c refuses them with R100 microcode)"))
        return;
    if (!g3_open(r, &g, 64, 64, CFMT_ARGB8888))
        return;
    static const float t[6] = { 4, 4, 60, 4, 4, 60 };
    gv                 v[3];
    for (u32 i = 0; i < 3; i++)
        gv_at(&v[i], t[2 * i], t[2 * i + 1], 0xffffffffu);
    u32 size, off = g3_array(r, FMT_D3D, v, 3, &size, 0);
    reg(r, SE_VTX_FMT, FMT_D3D);
    static const u32 ops[4] = { 0x34, 0x35, 0x36, 0x37 };
    for (u32 k = 0; k < 4; k++) {
        char w[64];
        u32  n = 0;
        g3_clear(r, &g, 0);
        g3_vbpntr1(r, off, size);
        wr(r, SCRATCH_REG0 + 8, 0);
        if (ops[k] == 0x34) { /* 3D_DRAW_VBUF_2: 28h without VTX_FMT */
            body[n++] = VF_LIST | PRIM_TRIS | (3u << 16);
        } else if (ops[k] == 0x35) { /* 3D_DRAW_IMMD_2 */
            body[n++] = VF_IMMD | PRIM_TRIS | (3u << 16);
            for (u32 i = 0; i < 3; i++)
                n += enc(body + n, FMT_D3D, &v[i]);
        } else if (ops[k] == 0x36) { /* 3D_DRAW_INDX_2 */
            static const u16 ix[3] = { 0, 1, 2 };
            body[n++]              = VF_INDEXED | PRIM_TRIS | (3u << 16);
            n += pack_indices(body + n, ix, 3);
        } else { /* 3D_CLEAR_HIZ */
            body[n++] = 0;
            body[n++] = 4;
            body[n++] = 0;
        }
        rr_pkt3(r, ops[k], n, body);
        rr_pkt0_one(r, SCRATCH_REG0 + 8, 0x52520000u | (ops[k] << 8));
        g3_recover(r, &g);
        rr_sprintf(w, sizeof(w), "%02xh: the CP went on past it (SCRATCH_REG2)", ops[k]);
        rr_check(r, w, 0x52520000u | (ops[k] << 8), rd(r, SCRATCH_REG0 + 8));
        rr_sprintf(w, sizeof(w), "%02xh: pixels drawn", ops[k]);
        rr_check(r, w, 0, count_not(r, &g, 0));
    }
    g3_close(r);
}

/* ---- the block ---- */

void
rr_cases_3dgeom(rr *r)
{
    e_reset(r);
    e_unknown_regs(r);
    e_vtx_order(r);
    e_vtx_fpcolor(r);
    e_vtx_pkcolor(r);
    e_vtx_pkspec(r);
    e_vtx_fpspec(r);
    e_vtx_st(r);
    e_vtx_st3(r);
    e_vtx_defaults(r);
    e_prim_point(r);
    e_prim_tri(r);
    e_prim_fan(r);
    e_prim_strip(r);
    e_prim_rect(r);
    e_walk_ind(r);
    e_walk_list(r);
    e_pkt_29(r);
    e_pkt_25(r);
    e_pkt_2f(r);
    e_pkt_28(r);
    e_pkt_2a(r);
    e_pkt_23(r);
    e_pkt_26(r);
    e_coord_w0(r);
    e_coord_st_premult(r);
    e_coord_nonparam(r);
    e_cull(r);
    e_face_mode(r);
    e_flat_vtx(r);
    e_shade(r);
    e_solid(r);
    e_zbias(r);
    e_wide_line(r);
    e_viewport(r);
    e_pix_center(r);
    e_snap(r);
    e_fill_rule(r);
    e_vc_swap(r);
    e_clip(r);
    e_top_left(r);
    e_aux_scissor(r);
    e_re_misc(r);
    e_pattern_wide(r);
    e_pp_enables(r);
    e_fog_src(r);
    e_fog_src0(r);
    e_fog_table(r);
    e_color_other(r);
    e_color_offset(r);
    e_color_micro(r);
    e_color_macro_order(r);
    e_color_macro_micro(r);
    e_color_endian(r);
    e_z16(r);
    e_stencil(r);
    e_stencil_r100_bug(r);
    e_stencil_wrap(r);
    e_zfloat(r);
    e_depth_endian(r);
    e_depth_linear(r);
    e_depth_rv100_tiled(r);
    e_depth_tiled(r);
    e_hiz(r);
    e_zcomp(r);
    e_zclear_alias(r);
    e_zmask_rv100(r);
    e_zmask_r100(r);
    e_zmask_ram(r);
    e_hiz_data(r);
    e_blend_gl(r);
    e_blend_d3d(r);
    e_blend_comb(r);
    e_blend_saturate(r);
    e_blend_other(r);
    e_round(r);
    e_rb3d_unknown(r);
    e_zpass(r);
    e_cache_flush(r);
    e_cache_mode(r);
    e_isync_3d(r);
    e_busy(r);
    e_draw_time(r);
    e_readback(r);
    /* last: an MMIO draw with the CP stopped, then packets and codes whose meaning is open */
    e_mmio_draw(r);
    e_vf_mode(r);
    e_prim_other(r);
    e_walk0(r);
    e_badvtx(r);
    e_pkt_r200(r);
    if (r->cp_on) {
        rr_pkt0_one(r, SE_CNTL_STATUS, r->tcl ? 0 : TCL_BYPASS);
        rr_pkt0_one(r, RB3D_ZSTENCILCNTL, 0);
        rr_pkt0_one(r, RB3D_CNTL, 0);
        rr_cp_wait(r, 2000);
    }
}
