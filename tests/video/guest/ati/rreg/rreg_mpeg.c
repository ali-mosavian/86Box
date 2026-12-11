/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg-m-*: the R100's MPEG-2 motion compensation and IDCT
 *          engine (matrix rows M1 to M24 of kind reg and pm4), driven as
 *          ATI's DirectX VA driver drives it: one type-3 packet 31h a
 *          macroblock (a mode word, register records, then every block's
 *          run-level records ended by a code-0 record), inside an
 *          indirect buffer that opens with the driver's 54-dword family
 *          prefix and its 44-dword frame preamble and ends with its
 *          trailer (31h[40h], 70 writes of DP_WRITE_MSK, 31h[100h],
 *          31h[0]). Runs after the TCL block, before the display block.
 *
 *          The cases keep three YV12 pictures in video memory (the
 *          destination, a forward and a backward reference, each with a
 *          guard after its planes) and a CPU copy of each, as the range
 *          of values each byte may hold. Every record the case emits also
 *          goes to a CPU reference of the engine built from the
 *          documented rules: the slots, pitches and base the type-0
 *          writes set, the MC registers each record writes and each
 *          MC_START_CNTL launch, the run-level placement and scan, the
 *          six blocks' IDCT, the intra +128 and clamp, the row orders,
 *          the half-pel prediction, the average of two references and the
 *          clamped sum. After the buffer runs, every byte of the pictures
 *          is compared with that range.
 *
 *          The IDCT's arithmetic has no exact source (M19): the reference
 *          is the double-precision separable IDCT that IEEE 1180 measures
 *          against, rounded, and a coded block's samples may differ from
 *          it by one. rreg-m-idct logs the measured error as INFO. Where
 *          the documents leave the outcome open (which pitch register the
 *          chip reads, the reserved row orders, IDCT_EN clear, a prefix
 *          without MC_ENABLE, a SCRAMBLE packet with no session, packet
 *          30h, coefficients written by MMIO) the case logs which
 *          candidate outcome the chip's bytes match as INFO.
 *
 *          Sources: doc/hardware/ati-radeon-3d.md (MPEG-2 motion
 *          compensation) and ati-radeon-cp.md (packets 30h, 31h); the
 *          decompile of ATI's Windows XP display driver ati2dvag.dll
 *          6.13.3276 it cites (sub_29C00 the macroblock packets,
 *          sub_2A5C0 and sub_2B3C0 the inter launches, sub_2C980 the
 *          frame preamble, sub_28050/sub_289F0/sub_29AC0 the prefix,
 *          sub_25240 the pitch adjusts, sub_256A0/sub_258D3/sub_25A7E the
 *          authentication port, sub_2F8FA with sub_2F974, sub_2FA4C and
 *          sub_2F7B6 the hash H, sub_2F7F4/sub_2F861 the descramble
 *          schedule); the M6 Register Reference Guide (RRG-216M6-00-01OEM
 *          pp. 2-124, 2-125: IDCT_RUNS, IDCT_LEVELS, IDCT_CONTROL);
 *          Microsoft's dxva.h (DXVA_TCoef4Group); ISO/IEC 13818-2 (7.3
 *          scans, 7.6.4 half-pel prediction, 7.6.7 averaging, 7.6.8
 *          saturation); IEEE Std 1180-1990 (the reference IDCT and its
 *          accuracy test).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers only this block uses (M6 RRG; Linux radeon_reg.h; the driver's prefix and preamble) ---- */

#define RBBM_CNTL             0x00ec
#define DST_PITCH             0x1408
#define DP_WRITE_MSK          0x16cc
#define RB3D_BLENDCNTL        0x1c20
#define PP_CNTL               0x1c38
#define RB3D_CNTL             0x1c3c
#define RB3D_COLOROFFSET      0x1c40
#define RE_WIDTH_HEIGHT       0x1c44
#define RB3D_COLORPITCH       0x1c48
#define SE_CNTL               0x1c4c
#define PP_TXFILTER_0         0x1c54
#define PP_TXFORMAT_0         0x1c58
#define PP_TXFILTER_1         0x1c6c
#define PP_TXFORMAT_1         0x1c70
#define PP_TXFILTER_2         0x1c84
#define PP_TXFORMAT_2         0x1c88
#define PP_TEX_SIZE_0         0x1d04
#define PP_TEX_PITCH_0        0x1d08
#define PP_TEX_SIZE_1         0x1d0c
#define PP_TEX_PITCH_1        0x1d10
#define PP_TEX_SIZE_2         0x1d14
#define PP_TEX_PITCH_2        0x1d18
#define REG_1D34              0x1d34 /* no name; the prefix writes 0 */
#define RB3D_PLANEMASK        0x1d84
#define REG_2694              0x2694 /* no name; 10h in the prefix, 0 after the trailer */
#define MC_SLOT0              0x1840 /* source 1 slots 0-10 to 1868h */
#define MC_SLOT11             0x1880 /* source 1 slot 11 */
#define MC_SRC2_SLOT0         0x1884 /* source 2 slots 0-5 to 1898h */
#define SECONDARY_SCALE_PITCH 0x1980
#define SCALE_PITCH           0x199c
#define MC_SRC2_CNTL          0x19d4
#define MC_SRC1_CNTL          0x19d8
#define MC_DST_CNTL           0x19dc
#define MC_START_CNTL         0x19e0
#define MC_BASE               0x19e4 /* no name: the 16 MB-aligned MC address under the surfaces */
#define IDCT_RUNS             0x1f80
#define IDCT_LEVELS           0x1f84
#define IDCT_AUTH_CONTROL     0x1f88 /* the port's STATUS */
#define IDCT_AUTH             0x1f8c /* its DATA */
#define IDCT_CONTROL          0x1fbc

#define OP_MACROBLOCK         0x31 /* MPEG_IDCT_MACROBLOCK_REV */
#define OP_MACROBLOCK_30H     0x30 /* MPEG_IDCT_MACROBLOCK (Linux UMS names it; no driver sends it) */

/* the mode word, laid out as IDCT_CONTROL (M6 RRG p. 2-124) */
#define MODE_LUMA(n)   ((u32) (n))      /* LUMA_RD_FORMAT [1:0] */
#define MODE_CHROMA(n) ((u32) (n) << 2) /* CHROMA_RD_FORMAT [3:2] */
#define MODE_ALT       0x010u           /* SCAN_PATTERN: the alternate scan (driver: MBscanMethod) */
#define MODE_INTRA     0x020u           /* clamp the IDCT result 0..255 after adding 128 */
#define MODE_FLUSH     0x040u
#define MODE_PASSTHRU  0x080u
#define MODE_RESET     0x100u
#define MODE_CONSTREQ  0x200u
#define MODE_SCRAMBLE  0x400u

/* MC register fields as the driver builds them (sub_2A5C0, sub_2B3C0, sub_29C00; doc's register table) */
#define ADJ_X1     0x00000000u /* pitch adjust [31:30]: x1, x2, x4 */
#define ADJ_X2     0x40000000u
#define ADJ_X4     0x80000000u
#define IDCT_EN    0x10000000u /* MC_SRC1_CNTL 28 */
#define SEC_TEX_EN 0x20000000u /* MC_SRC1_CNTL 29: two references */
#define ALPHA_EN   0x02000000u /* MC_START_CNTL 25: prediction plus residual */
#define BLK_8X4    0x00000000u /* MC_START_CNTL [31:29]: 0 8x4, 1 8x8, 5 16x8, 6 16x16 */
#define BLK_8X8    0x20000000u
#define BLK_16X8   0xa0000000u
#define BLK_16X16  0xc0000000u
#define SLOT2(k)   (((u32) (k) + 1u) << 26) /* MC_START_CNTL [28:26]: source 2 slot plus one */

/* ---- arithmetic ---- */

static int
clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255
                               : v;
}

/* nearest, halves away from zero */
static int
rnd(double v)
{
    return v >= 0 ? (int) (v + 0.5) : -(int) (-v + 0.5);
}

/* cos(k pi / 16) for k 0..8 */
static const double cos16[9] = { 1.0,
                                 0.98078528040323044913,
                                 0.92387953251128675613,
                                 0.83146961230254523708,
                                 0.70710678118654752440,
                                 0.55557023301960222474,
                                 0.38268343236508977173,
                                 0.19509032201612826785,
                                 0.0 };

static double
cos_m16(int m)
{
    m %= 32;
    if (m > 16)
        m = 32 - m;
    return m > 8 ? -cos16[16 - m] : cos16[m];
}

/* c[u][x] = C(u) / 2 * cos((2x + 1) u pi / 16), C(0) = 1 / sqrt 2: the IEEE 1180 reference transform's basis */
static double dct_c[8][8];

static void
dct_init(void)
{
    static int ready;
    if (ready)
        return;
    for (int u = 0; u < 8; u++)
        for (int x = 0; x < 8; x++)
            dct_c[u][x] = (u ? 0.5 : 0.35355339059327376220) * cos_m16((2 * x + 1) * u);
    ready = 1;
}

/* the inverse DCT of in (raster order) in double precision */
static void
idct_double(const int *in, double *out)
{
    double t[64];
    dct_init();
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            double s = 0;
            for (int u = 0; u < 8; u++)
                s += dct_c[u][x] * in[y * 8 + u];
            t[y * 8 + x] = s;
        }
    for (int x = 0; x < 8; x++)
        for (int y = 0; y < 8; y++) {
            double s = 0;
            for (int v = 0; v < 8; v++)
                s += dct_c[v][y] * t[v * 8 + x];
            out[y * 8 + x] = s;
        }
}

/* the forward DCT, for IEEE 1180's random blocks */
static void
fdct_double(const int *in, double *out)
{
    double t[64];
    dct_init();
    for (int y = 0; y < 8; y++)
        for (int u = 0; u < 8; u++) {
            double s = 0;
            for (int x = 0; x < 8; x++)
                s += dct_c[u][x] * in[y * 8 + x];
            t[y * 8 + u] = s;
        }
    for (int u = 0; u < 8; u++)
        for (int v = 0; v < 8; v++) {
            double s = 0;
            for (int y = 0; y < 8; y++)
                s += dct_c[v][y] * t[y * 8 + u];
            out[v * 8 + u] = s;
        }
}

/* The scans as ISO/IEC 13818-2 figures 7-2 (zigzag) and 7-3 (alternate) give them: the scan position of each
   coefficient, row by row. scan[a][n] is the raster index of scan position n. */
static const u8 scan_pos[2][64] = {
    { 0, 1, 5, 6,  14, 15, 27, 28, 2, 4, 7, 13, 16, 26, 29, 42, 3, 8, 12, 17, 25, 30,
     41, 43, 9, 11, 18, 24, 31, 40, 44, 53, 10, 19, 23, 32, 39, 45, 52, 54, 20, 22, 33, 38,
     46, 51, 55, 60, 21, 34, 37, 47, 50, 56, 59, 61, 35, 36, 48, 49, 57, 58, 62, 63 },
    { 0, 4, 6, 20, 22, 36, 38, 52, 1, 5, 7, 21, 23, 37, 39, 53, 2, 8, 19, 24, 34, 40,
     50, 54, 3, 9,  18, 25, 35, 41, 51, 55, 10, 17, 26, 30, 42, 46, 56, 60, 11, 16, 27, 31,
     43, 47, 57, 61, 12, 15, 28, 32, 44, 48, 58, 62, 13, 14, 29, 33, 45, 49, 59, 63 }
};
static u8 scan[2][64];

static void
scan_init(void)
{
    for (int a = 0; a < 2; a++)
        for (int i = 0; i < 64; i++)
            scan[a][scan_pos[a][i]] = (u8) i;
}

/* The row orders of IDCT_CONTROL (M6 RRG p. 2-124): residual row n reads IDCT output row order[n]. The driver's
   use fixes the direction: luma 2 for field DCT in a frame picture (frame row 2k from the top field's row k),
   luma 1 and chroma 1 to split frame DCT rows into fields for 16x8 and 8x4 field launches (sub_29C00, sub_2B3C0). */
static const u8 luma_order[3][16] = {
    { 0, 1, 2, 3, 4, 5,  6,  7,  8, 9,  10, 11, 12, 13, 14, 15 },
    { 0, 2, 4, 6, 8, 10, 12, 14, 1, 3,  5,  7,  9,  11, 13, 15 },
    { 0, 8, 1, 9, 2, 10, 3,  11, 4, 12, 5,  13, 6,  14, 7,  15 }
};
static const u8 chroma_order[2][8] = {
    { 0, 1, 2, 3, 4, 5, 6, 7 },
    { 0, 2, 4, 6, 1, 3, 5, 7 }
};

/* ---- the authentication hash H (ati2dvag sub_2F8FA: sub_2F974, sub_2FA4C, then 31 steps of sub_2F7B6) ---- */

static u32
mia_p1(u32 a)
{
    return ((a & 0xffff) >> 13) | ((a >> 5) & 0xf8) | ((a >> 2) & 0x100) | (a & 0x200) | ((4 * (a & 0xffff)) & 0x400)
        | ((a >> 18) & 0x3800) | (0x1c000 & (a >> 3)) | ((8 * a) & 0xe0000) | ((a << 16) & 0xf00000)
        | ((a << 24) & 0xf000000) | ((8 * a) & 0xf0000000u);
}

static u32
mia_p2(u32 a)
{
    return ((a >> 4) & 0xff) | ((~a >> 6) & 0xff00) | ((a >> 12) & 0xff00) | (~a & 0xf0000)
        | (((a << 20) | (a >> 8)) & 0xf00000) | ((~a & 0x1fe000) << 11);
}

/* the round step, also the scramble key's step once a block */
static u32
mia_step(u32 a)
{
    return (((a >> 1) ^ (a >> 5) ^ (a >> 6) ^ (a >> 31)) & 1) | (a << 1);
}

static u32
mia_hash(u32 v)
{
    u32 h = mia_p2(mia_p1(v));
    for (int i = 0; i < 31; i++)
        h = mia_step(h);
    return h;
}

/* ---- pictures and their CPU copies ---- */

#define PIC_MAX (64u * 1024u)
#define GUARD   4096u
#define FILL    0x5a /* the destination's bytes before a case */
#define GFILL   0xc3 /* the guards' */

typedef struct pic {
    const char *name;
    u32         off;     /* VRAM offset of its first byte, the Y plane */
    u32         y, u, v; /* plane offsets in VRAM */
    u32         pitch;   /* luma pitch; the chroma planes' is half */
    u32         w, h;    /* luma size */
    u32         size;    /* the planes and the guard */
    u8         *lo, *hi; /* the range each byte may hold */
    u16        *touched; /* the stamp of the last reference write */
} pic;

static u8         lo_mem[3][PIC_MAX], hi_mem[3][PIC_MAX], lo_bak[3][PIC_MAX], hi_bak[3][PIC_MAX];
static u16        touch_mem[3][PIC_MAX];
static pic        cur, fwd, bwd;
static pic *const pics[3] = { &cur, &fwd, &bwd };
static u16        stamp;

/* the engine's state as the type-0 writes and records set it, for the reference */
typedef struct eng_t {
    u32 base;     /* 19E4h */
    u32 slot[18]; /* source 1 slots 0-11, source 2 slots 0-5 */
    u32 scale;    /* SCALE_PITCH: source 1's base pitch >> 3 */
    u32 second;   /* SECONDARY_SCALE_PITCH: source 2's */
    u32 dstp;     /* DST_PITCH */
    u32 cpitch;   /* RB3D_COLORPITCH: the destination's base pitch in bytes (Y8) */
    u32 src1, src2, dst;
} eng_t;

static eng_t eng;
static u32   fb_mc;

/* the engine address of video memory offset off */
static u32
ea(u32 off)
{
    return fb_mc + off - eng.base;
}

static void
eng_reg(u32 reg, u32 v)
{
    if (reg >= MC_SLOT0 && reg <= MC_SLOT0 + 40)
        eng.slot[(reg - MC_SLOT0) >> 2] = v;
    else if (reg == MC_SLOT11)
        eng.slot[11] = v;
    else if (reg >= MC_SRC2_SLOT0 && reg <= MC_SRC2_SLOT0 + 20)
        eng.slot[12 + ((reg - MC_SRC2_SLOT0) >> 2)] = v;
    else if (reg == SCALE_PITCH)
        eng.scale = v;
    else if (reg == SECONDARY_SCALE_PITCH)
        eng.second = v;
    else if (reg == DST_PITCH)
        eng.dstp = v;
    else if (reg == RB3D_COLORPITCH)
        eng.cpitch = v & 0x3fff;
    else if (reg == MC_BASE)
        eng.base = v;
    else if (reg == MC_SRC1_CNTL)
        eng.src1 = v;
    else if (reg == MC_SRC2_CNTL)
        eng.src2 = v;
    else if (reg == MC_DST_CNTL)
        eng.dst = v;
}

/* the picture holding video memory offset off, and the index in it; 0 if none */
static pic *
pic_at(u32 off, u32 *i)
{
    for (int k = 0; k < 3; k++) {
        pic *p = pics[k];
        if (p->size && off >= p->off && off < p->off + p->size) {
            *i = off - p->off;
            return p;
        }
    }
    return 0;
}

/* a reference picture's byte at plane coordinates (x, y), varied enough that a wrong tap shows */
static u8
pattern(u32 x, u32 y, u32 seed)
{
    u32 h = (x * 0x9e3779b1u) ^ (y * 0x85ebca77u) ^ seed;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return (u8) ((x * 5 + y * 3 + seed) + ((h >> 8) & 0x3f));
}

/* Places picture p (pitch, w x h luma) at VRAM offset off, its planes filled: seed 0 the destination's fill, else
   the reference pattern. */
static void
pic_place(rr *r, pic *p, int k, const char *name, u32 off, u32 pitch, u32 w, u32 h, u32 seed)
{
    u32 cp = pitch / 2, ysz = pitch * h, csz = cp * (h / 2);
    p->name    = name;
    p->off     = off;
    p->y       = off;
    p->u       = off + ysz;
    p->v       = off + ysz + csz;
    p->pitch   = pitch;
    p->w       = w;
    p->h       = h;
    p->size    = ysz + 2 * csz + GUARD;
    p->lo      = lo_mem[k];
    p->hi      = hi_mem[k];
    p->touched = touch_mem[k];
    if (p->size > PIC_MAX) {
        rr_note(r, "picture %s of %u bytes is over %u", name, p->size, PIC_MAX);
        p->size = PIC_MAX;
    }
    for (u32 i = 0; i < p->size; i++) {
        u8 b;
        if (i >= ysz + 2 * csz)
            b = GFILL;
        else if (!seed)
            b = FILL;
        else if (i < ysz)
            b = pattern(i % pitch, i / pitch, seed);
        else
            b = pattern(((i - ysz) % csz) % cp, ((i - ysz) % csz) / cp, seed + (i < ysz + csz ? 0x40 : 0x80));
        p->lo[i] = p->hi[i] = b;
        p->touched[i]       = 0;
        vwr8(r, off + i, b);
    }
}

/* Bytes of picture p outside their range; the first few logged. A RESULT line with the count (expected 0). */
static int
check_pic(rr *r, const char *what, const pic *p)
{
    u32 bad = 0, cp = p->pitch / 2, ysz = p->pitch * p->h, csz = cp * (p->h / 2);
    for (u32 i = 0; i < p->size; i++) {
        u8 got = vrd8(r, p->off + i);
        if (got >= p->lo[i] && got <= p->hi[i])
            continue;
        if (bad < 6) {
            const char *plane = i < ysz ? "Y" : i < ysz + csz ? "U"
                : i < ysz + 2 * csz                           ? "V"
                                                              : "guard";
            u32         j     = i < ysz ? i : i < ysz + 2 * csz ? (i - ysz) % csz
                                                                : i - ysz - 2 * csz;
            u32         pp    = i < ysz ? p->pitch : cp;
            rr_note(r, "%s %s (%u,%u) got %u want %u..%u", p->name, plane, j % pp, j / pp, got, p->lo[i], p->hi[i]);
        }
        bad++;
    }
    return rr_check(r, what, 0, bad);
}

/* ---- the packet buffer ---- */

#define PK_MAX 16384
static u32 pk[PK_MAX];
static u32 pkn;
static int pk_over;

static void
put(u32 v)
{
    if (pkn < PK_MAX)
        pk[pkn++] = v;
    else
        pk_over = 1;
}

/* a type-0 write of one register, header reg >> 2, as the driver's prefix and preamble */
static void
put_reg(u32 reg, u32 v)
{
    put(reg >> 2);
    put(v);
    eng_reg(reg, v);
}

/* ---- macroblocks: the records and the reference's copy of them ---- */

typedef struct launch {
    u32 src1, src2, dst, start;
} launch;

typedef struct mb_t {
    u32    mode;
    eng_t  e; /* the slots, pitches and base when the packet was built */
    int    n;
    launch l[6];
    s32    lev[6][64]; /* levels by scan position, where the run rule places them */
} mb_t;

#define MB_MAX 64
static mb_t  mbs[MB_MAX];
static int   nmb;
static int   mb_over;
static mb_t  scratch_mb;
static mb_t *mb;
static u32   mb_hdr;
static s32   stage[6][64]; /* the next macroblock's levels by scan position, 0 none */

static void
mb_begin(u32 mode)
{
    if (nmb < MB_MAX)
        mb = &mbs[nmb++];
    else {
        mb      = &scratch_mb;
        mb_over = 1;
    }
    memset(mb, 0, sizeof(*mb));
    mb->mode = mode;
    mb->e    = eng;
    mb_hdr   = pkn;
    put(0);
    put(mode);
}

static void
mb_launch(u32 start)
{
    if (mb->n < 6) {
        mb->l[mb->n].src1  = eng.src1;
        mb->l[mb->n].src2  = eng.src2;
        mb->l[mb->n].dst   = eng.dst;
        mb->l[mb->n].start = start;
        mb->n++;
    }
}

/* record 7: DST, START (intra) */
static void
rec7(u32 dst, u32 start)
{
    put(7);
    put(dst);
    put(start);
    eng.dst = dst;
    mb_launch(start);
}

/* record 3: START (the last launch) */
static void
rec3(u32 start)
{
    put(3);
    put(start);
    mb_launch(start);
}

/* record 6: SRC1, DST, START, twice */
static void
rec6(u32 s1, u32 d, u32 st, u32 s1b, u32 db, u32 stb)
{
    put(6);
    put(s1);
    put(d);
    put(st);
    eng.src1 = s1;
    eng.dst  = d;
    mb_launch(st);
    put(s1b);
    put(db);
    put(stb);
    eng.src1 = s1b;
    eng.dst  = db;
    mb_launch(stb);
}

/* record 5: SRC2, SRC1, DST, START, twice */
static void
rec5(u32 s2, u32 s1, u32 d, u32 st, u32 s2b, u32 s1b, u32 db, u32 stb)
{
    put(5);
    put(s2);
    put(s1);
    put(d);
    put(st);
    eng.src2 = s2;
    eng.src1 = s1;
    eng.dst  = d;
    mb_launch(st);
    put(s2b);
    put(s1b);
    put(db);
    put(stb);
    eng.src2 = s2b;
    eng.src1 = s1b;
    eng.dst  = db;
    mb_launch(stb);
}

/* stage a level at a scan position, or at a raster position under the scan the mode will use */
static void
lev_scan(int b, int pos, s32 level)
{
    stage[b][pos] = level;
}

static void
lev_raster(int b, int raster, int alt, s32 level)
{
    stage[b][scan_pos[alt][raster]] = level;
}

/* The six blocks' records from the staged levels: groups of four run-level pairs, first run in [31:24] and first
   level in the third word's [31:16] (DXVA_TCoef4Group copied as it is), a short group padded with run 63 and the last
   level, then a code-0 record per block, uncoded blocks too. With key, each group's run word is XORed with the key
   & 7F7F7F7Fh and the key steps once a block (sub_2F7F4). The reference places each level by the run rule: the
   position moves by the run, a position past 63 is dropped. */
static void
mb_blocks(u32 *key)
{
    for (int b = 0; b < 6; b++) {
        s32 lv[64];
        int rn[64], n = 0, last = -1;
        for (int p = 0; p < 64; p++)
            if (stage[b][p]) {
                rn[n]   = p - last - 1;
                lv[n++] = stage[b][p];
                last    = p;
            }
        int pos = 0;
        for (int g = 0; g < n; g += 4) {
            u32 runs = 0, lev[4];
            for (int k = 0; k < 4; k++) {
                int i   = g + k < n ? g + k : -1;
                int run = i >= 0 ? rn[i] : 63;
                s32 l   = i >= 0 ? lv[i] : lv[n - 1];
                runs |= (u32) run << (24 - 8 * k);
                lev[k] = (u32) l & 0xffff;
                pos += run;
                if (pos < 64)
                    mb->lev[b][pos++] = l;
            }
            put(1);
            put(runs ^ (key ? *key & 0x7f7f7f7fu : 0));
            put((lev[2] << 16) | lev[3]);
            put((lev[0] << 16) | lev[1]);
        }
        put(0);
        if (key)
            *key = mia_step(*key);
    }
    memset(stage, 0, sizeof(stage));
}

static void
mb_end_op(u32 op)
{
    pk[mb_hdr] = RR_PKT3(op, pkn - mb_hdr - 1);
}

static void
mb_end(void)
{
    mb_end_op(OP_MACROBLOCK);
}

/* ---- the reference engine ---- */

static u32
adj(u32 v)
{
    u32 a = v >> 30;
    return a == 0 ? 1 : a == 1 ? 2
                               : 4;
}

/* a byte the engine reads at engine address a (a reference, so exact) */
static int
src_byte(const eng_t *e, u32 a)
{
    u32  i;
    pic *p = pic_at(e->base - fb_mc + a, &i);
    return p ? p->lo[i] : -1;
}

/* one prediction tap at half-pel accumulators (x, y) of the plane at engine address base, pitch bytes a row: the
   sample, or the average of two or four rounded up (ISO/IEC 13818-2 7.6.4) */
static int
predict(const eng_t *e, u32 base, u32 pitch, u32 x, u32 y, u32 i, u32 j)
{
    u32 a  = base + (x >> 1) + j + ((y >> 1) + i) * pitch;
    int s0 = src_byte(e, a);
    if (x & 1 && y & 1)
        return (s0 + src_byte(e, a + 1) + src_byte(e, a + pitch) + src_byte(e, a + pitch + 1) + 2) >> 2;
    if (x & 1)
        return (s0 + src_byte(e, a + 1) + 1) >> 1;
    if (y & 1)
        return (s0 + src_byte(e, a + pitch) + 1) >> 1;
    return s0;
}

/* Applies macroblock m to the CPU copies: the six blocks' IDCT (a coded block's samples within one of the double
   reference), intra +128 and clamp, the row orders, then each launch in turn over the next rows of the assembled
   residual (32 rows: 16 luma of 16, 8 Cb, 8 Cr). Returns the bytes written. */
static u32
apply_mb(const mb_t *m)
{
    const u8 *sc = scan[(m->mode & MODE_ALT) ? 1 : 0];
    int       blo[6][64], bhi[6][64];
    int       rlo[32][16], rhi[32][16];
    u32       luma = m->mode & 3, chroma = (m->mode >> 2) & 3, written = 0;
    if (luma > 2 || chroma > 1)
        return 0; /* reserved: no reference */
    for (int b = 0; b < 6; b++) {
        int    c[64], coded = 0;
        double d[64];
        for (int i = 0; i < 64; i++)
            c[i] = 0;
        for (int p = 0; p < 64; p++)
            if (m->lev[b][p]) {
                c[sc[p]] = m->lev[b][p];
                coded    = 1;
            }
        idct_double(c, d);
        for (int i = 0; i < 64; i++) {
            /* PASSTHRU only as a candidate (rreg-m-idct): the levels as samples, no transform */
            int pass  = (m->mode & MODE_PASSTHRU) != 0;
            int v     = pass ? c[i] : coded ? rnd(d[i])
                                            : 0,
                t     = coded && !pass;
            blo[b][i] = v - t;
            bhi[b][i] = v + t;
            if (m->mode & MODE_INTRA) {
                blo[b][i] = clamp255(blo[b][i] + 128);
                bhi[b][i] = clamp255(bhi[b][i] + 128);
            }
        }
    }
    for (int row = 0; row < 16; row++) {
        int s = luma_order[luma][row], top = s < 8, sr = s & 7;
        for (int x = 0; x < 16; x++) {
            int b       = (top ? 0 : 2) + (x >> 3);
            rlo[row][x] = blo[b][sr * 8 + (x & 7)];
            rhi[row][x] = bhi[b][sr * 8 + (x & 7)];
        }
    }
    for (int row = 0; row < 8; row++) {
        int s = chroma_order[chroma][row];
        for (int x = 0; x < 16; x++) {
            rlo[16 + row][x] = x < 8 ? blo[4][s * 8 + x] : 0;
            rhi[16 + row][x] = x < 8 ? bhi[4][s * 8 + x] : 0;
            rlo[24 + row][x] = x < 8 ? blo[5][s * 8 + x] : 0;
            rhi[24 + row][x] = x < 8 ? bhi[5][s * 8 + x] : 0;
        }
    }
    stamp++;
    int row = 0;
    for (int k = 0; k < m->n; k++) {
        const launch *l    = &m->l[k];
        u32           code = l->start >> 29, w, h;
        if (code == 0)
            w = 8, h = 4;
        else if (code == 1)
            w = 8, h = 8;
        else if (code == 5)
            w = 16, h = 8;
        else if (code == 6)
            w = 16, h = 16;
        else
            break;
        if (row + (int) h > 32)
            break;
        u32 pd = adj(l->dst) * m->e.cpitch, dx = (l->dst >> 16) & 0x3fff, dy = l->dst & 0x3fff;
        u32 da   = (l->start & 0x01fffff0u) + dy * pd + dx;
        int pred = (l->start & ALPHA_EN) != 0;
        u32 s2f  = (l->start >> 26) & 7;
        int two  = pred && (l->src1 & SEC_TEX_EN) && s2f;
        u32 p1 = adj(l->src1) * m->e.scale * 8, p2 = adj(l->src2) * m->e.second * 8;
        u32 x1 = l->src1 & 0x1fff, y1 = (l->src1 >> 16) & 0xfff, x2 = l->src2 & 0x1fff, y2 = (l->src2 >> 16) & 0xfff;
        u32 a1 = m->e.slot[l->start & 0xf], a2 = two ? m->e.slot[12 + s2f - 1] : 0;
        for (u32 i = 0; i < h; i++)
            for (u32 j = 0; j < w; j++) {
                int  pv = 0;
                u32  idx;
                pic *p = pic_at(m->e.base - fb_mc + da + i * pd + j, &idx);
                if (!p)
                    continue;
                if (pred) {
                    pv = predict(&m->e, a1, p1, x1, y1, i, j);
                    if (two)
                        pv = (pv + predict(&m->e, a2, p2, x2, y2, i, j) + 1) >> 1;
                }
                p->lo[idx]      = (u8) clamp255(pv + rlo[row + i][j]);
                p->hi[idx]      = (u8) clamp255(pv + rhi[row + i][j]);
                p->touched[idx] = stamp;
                written++;
            }
        row += (int) h;
    }
    return written;
}

static void
apply_all(void)
{
    for (int i = 0; i < nmb; i++)
        apply_mb(&mbs[i]);
}

static void
shadow_save(void)
{
    for (int k = 0; k < 3; k++) {
        memcpy(lo_bak[k], lo_mem[k], PIC_MAX);
        memcpy(hi_bak[k], hi_mem[k], PIC_MAX);
    }
}

static void
shadow_restore(void)
{
    for (int k = 0; k < 3; k++) {
        memcpy(lo_mem[k], lo_bak[k], PIC_MAX);
        memcpy(hi_mem[k], hi_bak[k], PIC_MAX);
    }
}

/* Bytes where m writes that the chip's video memory holds outside the range m (applied: 1) or the bytes as they were
   (applied: 0) gives; FFFFFFFFh when m writes nothing. The CPU copies are left as they were. */
static u32
candidate(rr *r, const mb_t *m, int applied)
{
    u32 bad = 0, n;
    shadow_save();
    n = apply_mb(m);
    if (!applied)
        shadow_restore();
    for (int k = 0; k < 3 && n; k++) {
        const pic *p = pics[k];
        for (u32 i = 0; i < p->size; i++)
            if (p->touched[i] == stamp) {
                u8 got = vrd8(r, p->off + i);
                if (got < p->lo[i] || got > p->hi[i])
                    bad++;
            }
    }
    shadow_restore();
    return n ? bad : 0xffffffffu;
}

/* The first of the n candidates (as mb_t, applied, or 0 for "untouched" over cands[0]'s bytes) that the chip's bytes
   match, logged as INFO with its index (FFh: none) and each candidate's differing bytes as a note. */
static void
info_match(rr *r, const char *what, const mb_t *const *cands, int n)
{
    u32 pick = 0xff;
    for (int k = 0; k < n; k++) {
        u32 bad = cands[k] ? candidate(r, cands[k], 1) : candidate(r, cands[0], 0);
        rr_note(r, "%s: candidate %d differs in %u bytes", what, k, bad);
        if (!bad && pick == 0xff)
            pick = (u32) k;
    }
    rr_info(r, what, pick);
}

/* ---- the driver's buffer: prefix, preamble, macroblocks, trailer ---- */

/* The family prefix for R100, RV100 and M6 (asc_42E88 as sub_28050 copies it and sub_289F0 patches it), in its
   order. */
static void
prefix(u32 pitch)
{
    put_reg(RBBM_CNTL, 0x4442);
    put_reg(WAIT_UNTIL, 0x3c000);
    put_reg(SE_CNTL, 0);
    put_reg(REG_2694, 0x10);
    put_reg(RE_WIDTH_HEIGHT, 0x07ff07ff);
    put_reg(RB3D_BLENDCNTL, 0x01020000);
    put_reg(REG_1D34, 0);
    put_reg(RB3D_PLANEMASK, 0xffffffff);
    put_reg(RB3D_COLOROFFSET, 0);
    put_reg(RB3D_COLORPITCH, pitch / 2);
    put_reg(RB3D_CNTL, 0x2000);
    put_reg(PP_CNTL, 0x80000000);
    put_reg(PP_TEX_SIZE_0, 0x07f007f0);
    put_reg(PP_TEX_SIZE_1, 0x07f007f0);
    put_reg(PP_TEX_SIZE_2, 0x07f007f0);
    put_reg(PP_TXFILTER_0, 3);
    put_reg(PP_TXFORMAT_0, 0x88);
    put_reg(PP_TEX_PITCH_0, pitch / 2 - 32);
    put_reg(PP_TXFILTER_1, 3);
    put_reg(PP_TXFORMAT_1, 0x01000088);
    put_reg(PP_TEX_PITCH_1, pitch / 2 - 32);
    put_reg(PP_TXFILTER_2, 3);
    put_reg(PP_TXFORMAT_2, 0x88);
    put_reg(PP_TEX_PITCH_2, pitch / 2 - 32);
    put_reg(MC_SLOT0, 0);
    put_reg(MC_BASE, eng.base);
    put_reg(MC_SRC1_CNTL, IDCT_EN);
}

/* The frame preamble (sub_2C980): source 1 slots 0-5 the forward picture's Y, Y + pitch, U, U + pitch / 2, V,
   V + pitch / 2 (odd slots the bottom field), 6-11 the backward picture's, source 2 slots 0-5 the forward's again;
   SCALE_PITCH, SECONDARY_SCALE_PITCH and DST_PITCH the luma pitch >> 4; MC_SRC1_CNTL IDCT_EN. */
static void
planes(u32 *s, const pic *p)
{
    u32 cp = p->pitch / 2;
    s[0]   = ea(p->y);
    s[1]   = ea(p->y + p->pitch);
    s[2]   = ea(p->u);
    s[3]   = ea(p->u + cp);
    s[4]   = ea(p->v);
    s[5]   = ea(p->v + cp);
}

static void
preamble(void)
{
    u32 f[6], b[6];
    planes(f, &fwd);
    planes(b, &bwd);
    for (int i = 0; i < 11; i++)
        put_reg(MC_SLOT0 + 4 * i, i < 6 ? f[i] : b[i - 6]);
    put_reg(MC_SLOT11, b[5]);
    for (int i = 0; i < 6; i++)
        put_reg(MC_SRC2_SLOT0 + 4 * i, f[i]);
    put_reg(SCALE_PITCH, bwd.pitch >> 4);
    put_reg(SECONDARY_SCALE_PITCH, fwd.pitch >> 4);
    put_reg(DST_PITCH, cur.pitch >> 4);
    put_reg(MC_SRC1_CNTL, IDCT_EN);
}

/* the buffer's end (sub_29C00:303-315, 366-369): FLUSH, 70 writes of DP_WRITE_MSK as a delay, SW_RESET, 0, 2694h 0 */
static void
trailer(void)
{
    put(RR_PKT3(OP_MACROBLOCK, 1));
    put(MODE_FLUSH);
    put(RR_PKT0_ONE(DP_WRITE_MSK, 70));
    for (int i = 0; i < 70; i++)
        put(0xffffffff);
    put(RR_PKT3(OP_MACROBLOCK, 1));
    put(MODE_RESET);
    put(RR_PKT3(OP_MACROBLOCK, 1));
    put(0);
    put_reg(REG_2694, 0);
}

/* An intra macroblock of picture p at (mbx, mby) of a frame picture (sub_29C00:153-177): 16x16 luma at pitch adjust
   x2, U 8x8, V by record 3. */
static void
mb_intra(const pic *p, u32 mbx, u32 mby, u32 mode, u32 *key)
{
    u32 x = 16 * mbx, y = 16 * mby;
    mb_begin(MODE_INTRA | mode | (key ? MODE_SCRAMBLE : 0));
    rec7(ADJ_X2 | y | x << 16, ea(p->y) | BLK_16X16);
    rec7((y / 2) | (x / 2) << 16, ea(p->u) | BLK_8X8);
    rec3(ea(p->v) | BLK_8X8);
    mb_blocks(key);
    mb_end();
}

/* An intra macroblock of a field picture: the field's planes (the bottom one line down), pitch adjust x4 luma, x2
   chroma (sub_29C00:153-177, dword_43018 and dword_4301C) */
static void
mb_intra_field(const pic *p, u32 mbx, u32 mby, int bottom)
{
    u32 x = 16 * mbx, y = 16 * mby, cp = p->pitch / 2;
    mb_begin(MODE_INTRA);
    rec7(ADJ_X4 | y | x << 16, ea(p->y + (bottom ? p->pitch : 0)) | BLK_16X16);
    rec7(ADJ_X2 | (y / 2) | (x / 2) << 16, ea(p->u + (bottom ? cp : 0)) | BLK_8X8);
    rec3(ea(p->v + (bottom ? cp : 0)) | BLK_8X8);
    mb_blocks(0);
    mb_end();
}

/* A one-reference frame macroblock of p at (mbx, mby) with motion vector (mvx, mvy) in half pels (sub_2A5C0): record
   6 for luma and U from slots 0 and 2 (forward) or 6 and 8 (backward), record 3 for V from slot vslot (4 or 10 as the
   driver sends). */
static void
mb_inter1_slots(const pic *p, u32 mbx, u32 mby, u32 yslot, u32 uslot, u32 vslot, int mvx, int mvy, u32 src1_en)
{
    int x = 16 * (int) mbx, y = 16 * (int) mby;
    u32 s1  = ((u32) (2 * x + mvx) & 0x1fff) | ADJ_X2 | (((((u32) (2 * y + mvy)) & 0xfff) << 16)) | src1_en;
    u32 s1c = ((u32) (x + mvx / 2) & 0x1fff) | (((u32) (y + mvy / 2) << 16) & 0xfff0000u) | src1_en;
    mb_begin(0);
    rec6(s1, (u32) y | ADJ_X2 | (u32) x << 16, ea(p->y) | BLK_16X16 | ALPHA_EN | yslot, s1c,
         ((u32) y >> 1) | (((u32) x & ~1u) << 15), ea(p->u) | BLK_8X8 | ALPHA_EN | uslot);
    rec3(ea(p->v) | BLK_8X8 | ALPHA_EN | vslot);
    mb_blocks(0);
    mb_end();
}

static void
mb_inter1(const pic *p, u32 mbx, u32 mby, int backward, int mvx, int mvy)
{
    u32 s = backward ? 6 : 0;
    mb_inter1_slots(p, mbx, mby, s, s + 2, s + 4, mvx, mvy, IDCT_EN);
}

/* A two-reference frame macroblock (sub_2A5C0, code 5): source 2 the forward picture by source 2 slots 0, 2, 4,
   source 1 the backward by slots 6, 8, 10, SECONDARY_TEX_EN; the forward vector (fx, fy), the backward (bx, by).
   s1[3] and s2[3] are the slots for luma, U and V. */
static void
mb_inter2_slots(const pic *p, u32 mbx, u32 mby, const u32 *s1slot, const u32 *s2slot, int fx, int fy, int bx, int by)
{
    int x = 16 * (int) mbx, y = 16 * (int) mby;
    u32 s2  = ((u32) (2 * x + fx) & 0x1fff) | ADJ_X2 | ((((u32) (2 * y + fy)) & 0xfff) << 16);
    u32 s1  = ((u32) (2 * x + bx) & 0x1fff) | ADJ_X2 | (((((u32) (2 * y + by)) & 0xfff) | 0x3000) << 16);
    u32 s2c = ((u32) (x + fx / 2) & 0x1fff) | (((u32) (y + fy / 2) << 16) & 0xfff0000u);
    u32 s1c = ((u32) (x + bx / 2) & 0x1fff) | (((u32) (y + by / 2) << 16) & 0xfff0000u) | IDCT_EN | SEC_TEX_EN;
    u32 dc  = ((u32) y >> 1) | (((u32) x & ~1u) << 15);
    mb_begin(0);
    rec5(s2, s1, (u32) y | ADJ_X2 | (u32) x << 16, ea(p->y) | BLK_16X16 | ALPHA_EN | SLOT2(s2slot[0]) | s1slot[0], s2c,
         s1c, dc, ea(p->u) | BLK_8X8 | ALPHA_EN | SLOT2(s2slot[1]) | s1slot[1]);
    rec3(ea(p->v) | BLK_8X8 | ALPHA_EN | SLOT2(s2slot[2]) | s1slot[2]);
    mb_blocks(0);
    mb_end();
}

static void
mb_inter2(const pic *p, u32 mbx, u32 mby, int fx, int fy, int bx, int by)
{
    static const u32 s1[3] = { 6, 8, 10 }, s2[3] = { 0, 2, 4 };
    mb_inter2_slots(p, mbx, mby, s1, s2, fx, fy, bx, by);
}

/* Field motion compensation in a frame picture, one forward reference, zero vectors (sub_2B3C0): two 16x8 luma
   launches at pitch adjust x4 into the top and bottom fields, each from reference field sel_t / sel_b (slot 0 or 1),
   then U and V as two 8x4 launches each at x2 from slots 2 + sel and 4 + sel. Field DCT: mode chroma order 1. */
static void
mb_field_mc(const pic *p, u32 mbx, u32 mby, u32 sel_t, u32 sel_b)
{
    u32 x = 16 * mbx, y = 16 * mby, cp = p->pitch / 2;
    u32 s1  = ((2 * x) & 0x1fff) | ADJ_X4 | ((y << 16) & 0xfff0000u) | IDCT_EN;
    u32 d   = ADJ_X4 | (y >> 1) | x << 16;
    u32 s1c = (x & 0x1fff) | ADJ_X2 | ((((y >> 1) & 0xfff) | 0x1000) << 16);
    u32 dc  = ADJ_X2 | (y >> 2) | ((x & ~1u) << 15);
    mb_begin(MODE_CHROMA(1));
    rec6(s1, d, ea(p->y) | sel_t | BLK_16X8 | ALPHA_EN, s1, d, ea(p->y + p->pitch) | sel_b | BLK_16X8 | ALPHA_EN);
    rec6(s1c, dc, ea(p->u) | (2 + sel_t) | BLK_8X4 | ALPHA_EN, s1c, dc, ea(p->u + cp) | (2 + sel_b) | BLK_8X4 | ALPHA_EN);
    rec6(s1c, dc, ea(p->v) | (4 + sel_t) | BLK_8X4 | ALPHA_EN, s1c, dc, ea(p->v + cp) | (4 + sel_b) | BLK_8X4 | ALPHA_EN);
    mb_blocks(0);
    mb_end();
}

/* ---- the case's frame ---- */

static struct {
    int saved;
    u32 v[32];
} keep;

static const u32 kept_regs[] = { RBBM_CNTL, SE_CNTL, RE_WIDTH_HEIGHT, RB3D_BLENDCNTL, REG_1D34,
                                 RB3D_PLANEMASK, RB3D_COLOROFFSET, RB3D_COLORPITCH, RB3D_CNTL, PP_CNTL,
                                 PP_TEX_SIZE_0, PP_TEX_SIZE_1, PP_TEX_SIZE_2, PP_TXFILTER_0, PP_TXFORMAT_0,
                                 PP_TEX_PITCH_0, PP_TXFILTER_1, PP_TXFORMAT_1, PP_TEX_PITCH_1, PP_TXFILTER_2,
                                 PP_TXFORMAT_2, PP_TEX_PITCH_2, DST_PITCH, DP_WRITE_MSK, REG_2694 };
#define N_KEPT (sizeof(kept_regs) / sizeof(kept_regs[0]))

static int
begin(rr *r, const char *id, const char *source)
{
    if (!rr_case(r, id, source))
        return 0;
    if (!keep.saved) {
        keep.saved = 1;
        for (u32 i = 0; i < N_KEPT; i++)
            keep.v[i] = rd(r, kept_regs[i]);
    }
    scan_init();
    fb_mc   = r->fb_mc;
    pkn     = 0;
    pk_over = 0;
    nmb     = 0;
    mb_over = 0;
    memset(stage, 0, sizeof(stage));
    memset(&eng, 0, sizeof(eng));
    eng.base = fb_mc & 0xff000000u;
    cur.size = fwd.size = bwd.size = 0;
    if (!rr_cp_start(r, 4096)) {
        rr_skip(r, "CP did not start");
        return 0;
    }
    return 1;
}

/* The three pictures, pitch bytes a luma row, w x h, one after another with their guards, from the heap. */
static void
frame(rr *r, u32 pitch, u32 w, u32 h)
{
    u32 bytes = pitch * h * 3 / 2 + GUARD;
    pic_place(r, &cur, 0, "cur", rr_alloc(r, bytes, 4096), pitch, w, h, 0);
    pic_place(r, &fwd, 1, "fwd", rr_alloc(r, bytes, 4096), pitch, w, h, 0x11);
    pic_place(r, &bwd, 2, "bwd", rr_alloc(r, bytes, 4096), pitch, w, h, 0x77);
}

/* the buffer as an indirect buffer from the ring (the driver's submission), then idle and flushed */
static int
submit(rr *r)
{
    if (pk_over || mb_over) {
        rr_note(r, "buffer over its size (%u dwords, %d macroblocks)", pkn, nmb);
        rr_skip(r, "buffer too large");
        pkn = 0;
        return 0;
    }
    rr_ib(r, pk, pkn);
    pkn    = 0;
    int ok = rr_cp_wait(r, 2000);
    return rr_flush_idle(r) && ok;
}

/* the same written to the ring itself */
static int
submit_ring(rr *r)
{
    for (u32 i = 0; i < pkn; i++)
        rr_emit(r, pk[i]);
    pkn    = 0;
    int ok = rr_cp_wait(r, 2000);
    return rr_flush_idle(r) && ok;
}

/* a register written as the driver writes the port: a type-0 packet, then the CP read */
static void
cp_reg(rr *r, u32 reg, u32 v)
{
    rr_pkt0_one(r, reg, v);
    rr_cp_wait(r, 2000);
}

/* ---- M23: IDCT_CONTROL, IDCT_RUNS, IDCT_LEVELS by MMIO (first: their reset values) ---- */

static void
m_idct_control(rr *r)
{
    if (!begin(r, "rreg-m-idct-control",
               "M6 RRG pp. 2-124, 2-125: IDCT_RUNS 1F80h, IDCT_LEVELS 1F84h, IDCT_CONTROL 1FBCh RW, reset 0; "
               "CHROMA_RD_FORMAT [3:2], PASSTHRU 7, CONSTREQ 9; driver never writes them (ati2dvag)"))
        return;
    rr_check(r, "IDCT_CONTROL reset", 0, rd(r, IDCT_CONTROL));
    rr_check(r, "IDCT_RUNS reset", 0, rd(r, IDCT_RUNS));
    rr_check(r, "IDCT_LEVELS reset", 0, rd(r, IDCT_LEVELS));
    /* every field but the FLUSH, SW_RESET and SCRAMBLE triggers: luma 2, chroma 1, alternate scan, intra, PASSTHRU,
       CONSTREQ */
    wr(r, IDCT_CONTROL, 0x2b6);
    rr_check(r, "IDCT_CONTROL RW: luma 2, chroma 1 [3:2], scan, intra, PASSTHRU 7, CONSTREQ 9", 0x2b6,
             rd(r, IDCT_CONTROL));
    wr(r, IDCT_CONTROL, MODE_CHROMA(3));
    rr_info(r, "IDCT_CONTROL after CHROMA_RD_FORMAT 3 (reserved) written", rd(r, IDCT_CONTROL));
    wr(r, IDCT_CONTROL, 0xfffff800u);
    rr_info(r, "IDCT_CONTROL after FFFFF800h (bits the RRG does not list)", rd(r, IDCT_CONTROL));
    wr(r, IDCT_CONTROL, 0);
    wr(r, IDCT_RUNS, 0x3f203f01);
    rr_check(r, "IDCT_RUNS RW: RUNS_0 [31:24] to RUNS_3 [7:0]", 0x3f203f01, rd(r, IDCT_RUNS));
    wr(r, IDCT_LEVELS, 0x80017fff);
    rr_check(r, "IDCT_LEVELS RW: LEVEL_LO [31:16], LEVEL_HI [15:0]", 0x80017fff, rd(r, IDCT_LEVELS));

    /* An 8x8 intra launch and one block's coefficients written by MMIO: IDCT_CONTROL intra, the MC registers, then
       runs and levels with FFh runs ending the blocks as the Rage 128 decoder's out-of-line lane does. No document
       gives an MMIO sequence: what lands in U is logged. */
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    submit_ring(r);
    wr(r, IDCT_CONTROL, MODE_INTRA);
    wr(r, MC_SRC1_CNTL, IDCT_EN);
    wr(r, MC_DST_CNTL, 0);
    wr(r, MC_START_CNTL, ea(cur.u) | BLK_8X8);
    wr(r, IDCT_RUNS, 0x00ffffff);
    wr(r, IDCT_LEVELS, (8u * 40) << 16);
    wr(r, IDCT_LEVELS, 0);
    for (int b = 1; b < 6; b++) {
        wr(r, IDCT_RUNS, 0xffffffff);
        wr(r, IDCT_LEVELS, 0);
        wr(r, IDCT_LEVELS, 0);
    }
    rr_flush_idle(r);
    u32 n168 = 0, n128 = 0, n0 = 0, nfill = 0;
    for (u32 y = 0; y < 8; y++)
        for (u32 x = 0; x < 8; x++) {
            u8 b = vrd8(r, cur.u + y * 128 + x);
            n168 += b == 168;
            n128 += b == 128;
            n0 += b == 0;
            nfill += b == FILL;
        }
    rr_note(r, "MMIO launch: U 8x8 bytes 168 (DC 320 + 128): %u, 128: %u, 0: %u, untouched: %u", n168, n128, n0, nfill);
    rr_info(r, "MMIO launch, U (0,0)", vrd8(r, cur.u));
    rr_info(r, "MMIO launch, U bytes DC 320 + 128 = 168", n168);

    /* the mode word of a packet: whether it loads IDCT_CONTROL (an inference of the driver decode) */
    lev_raster(0, 0, 0, 8 * 10);
    mb_intra(&cur, 1, 0, MODE_ALT | MODE_CHROMA(1) | MODE_LUMA(2), 0);
    put(RR_PKT3(OP_MACROBLOCK, 1));
    put(MODE_RESET);
    put(RR_PKT3(OP_MACROBLOCK, 1));
    put(0);
    submit_ring(r);
    rr_info(r, "IDCT_CONTROL after a 31h packet of mode 36h and the reset packets", rd(r, IDCT_CONTROL));
    wr(r, IDCT_CONTROL, 0);
}

/* ---- M1: the packet ---- */

static void
m_packet(rr *r)
{
    if (!begin(r, "rreg-m-packet",
               "doc 3D MPEG-2 motion compensation, CP packets 30h/31h; ati2dvag sub_29C00: header C0003100h | (n-1) "
               "<< 16, a mode word, records, one macroblock a packet"))
        return;
    frame(r, 256, 64, 32);
    /* on the ring: the prefix, the preamble, one intra macroblock, then a type-0 write the CP reaches only past the
       packet's last dword */
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 16);
    lev_raster(4, 0, 0, -8 * 16);
    mb_intra(&cur, 0, 0, 0, 0);
    put_reg(SCRATCH_REG0, 0x31313131);
    wr(r, SCRATCH_REG0, 0);
    submit_ring(r);
    rr_check(r, "type-0 write after the packet (the count bounds it)", 0x31313131, rd(r, SCRATCH_REG0));
    apply_all();
    check_pic(r, "ring: intra macroblock (0,0), the rest untouched", &cur);
    /* in an indirect buffer, as the driver submits */
    nmb = 0;
    prefix(256);
    preamble();
    lev_raster(1, 0, 0, 8 * 24);
    lev_raster(5, 0, 0, 8 * 24);
    mb_intra(&cur, 1, 0, 0, 0);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "IB: intra macroblock (1,0)", &cur);
    check_pic(r, "forward reference untouched", &fwd);
}

/* ---- M7: block ends ---- */

static void
m_block_end(rr *r)
{
    if (!begin(r, "rreg-m-block-end",
               "doc: code 0 ends a block, the sixth ends the macroblock, uncoded blocks a bare 0; blocks 0-3 the "
               "luma quadrants, 4 U, 5 V (ati2dvag sub_29C00:190-217)"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 10);
    lev_raster(1, 0, 0, 8 * 30);
    lev_raster(3, 0, 0, -8 * 30);
    lev_raster(5, 0, 0, 8 * 50);
    mb_intra(&cur, 1, 1, 0, 0); /* blocks 2 and 4 uncoded */
    lev_raster(3, 0, 0, 8 * 25);
    mb_inter1(&cur, 2, 0, 0, 0, 0); /* only block 3 coded: the rest is the prediction */
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "six blocks in their places, uncoded ones zero", &cur);
}

/* ---- M2: intra ---- */

static void
m_intra(rr *r)
{
    if (!begin(r, "rreg-m-intra",
               "doc; M6 RRG p. 2-124 IDCT_CTL_INTRA: clamp 0..255 after adding 128; ati2dvag sub_29C00:153-177 "
               "records 7, 7, 3, mode 20h"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 200);  /* 328: 255 */
    lev_raster(1, 0, 0, -8 * 200); /* -72: 0 */
    lev_raster(2, 0, 0, 8 * 50);
    lev_raster(3, 8, 0, 1500); /* a vertical ramp clamped at both ends */
    lev_raster(4, 0, 0, -800);
    lev_raster(5, 0, 0, 1016);
    mb_intra(&cur, 0, 0, 0, 0);
    mb_intra(&cur, 1, 0, 0, 0); /* nothing coded: 128 */
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "intra +128 and clamp", &cur);
    rr_check(r, "Y (0,0) DC 1600: 255", 255, vrd8(r, cur.y));
    rr_check(r, "Y (8,0) DC -1600: 0", 0, vrd8(r, cur.y + 8));
    rr_check(r, "Y (16,0) nothing coded: 128", 128, vrd8(r, cur.y + 16));
}

/* ---- M5: record 3 ---- */

static void
m_launch_v(rr *r)
{
    if (!begin(r, "rreg-m-launch-v",
               "doc: record 3 MC_START_CNTL is the last launch, V (block 5); its slot field [3:0] names the source "
               "(ati2dvag sub_2A5C0: 3, START | 4 or 10)"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(4, 0, 0, 8 * 40);
    lev_raster(5, 0, 0, -8 * 40);
    mb_intra(&cur, 0, 0, 0, 0);
    mb_inter1_slots(&cur, 1, 0, 0, 2, 10, 0, 0, IDCT_EN); /* V from the backward picture's V */
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "V by record 3: block 5, and slot 10's plane", &cur);
}

/* ---- M6: run-level records ---- */

static void
m_run_level(rr *r)
{
    if (!begin(r, "rreg-m-run-level",
               "doc: record 1 is four run-level pairs, DXVA_TCoef4Group as it is (first run [31:24], first level "
               "word 3 [31:16]); a short group padded with run 63, past the block (dxva.h; ati2dvag sub_29C00)"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    static const int p0[8] = { 0, 1, 5, 14, 27, 44, 62, 63 };
    static const int l0[8] = { 40, -30, 25, -20, 15, -12, 10, -8 };
    for (int i = 0; i < 8; i++)
        lev_scan(0, p0[i], l0[i] * 4); /* two full groups */
    lev_scan(1, 0, -50 * 4);
    lev_scan(1, 3, 33 * 4);
    lev_scan(1, 9, -21 * 4); /* three: one pad */
    lev_scan(2, 63, 77 * 4); /* run 63 to the last position, then three pads past it */
    lev_scan(3, 0, 16 * 4);
    lev_scan(3, 2, -16 * 4);
    lev_scan(3, 4, 16 * 4);
    lev_scan(3, 6, -16 * 4); /* exactly four */
    lev_scan(5, 0, 24 * 4);
    lev_scan(5, 20, 40 * 4); /* two pads */
    mb_intra(&cur, 0, 0, 0, 0);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "levels placed by their runs, pads dropped", &cur);
}

/* ---- M9: alternate scan ---- */

static void
m_alt_scan(rr *r)
{
    if (!begin(r, "rreg-m-alt-scan",
               "M6 RRG p. 2-124 IDCT_CTL_SCAN_PATTERN; ati2dvag sub_29C00 sets bit 4 for MBscanMethod; ISO/IEC 13818-2 "
               "7.3 figures 7-2, 7-3"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    for (int m = 0; m < 2; m++) {
        static const int pos[6] = { 1, 2, 3, 9, 4, 13 };
        static const int lv[6]  = { 300, -300, 250, 250, 200, -200 };
        for (int b = 0; b < 6; b++) {
            lev_scan(b, 0, 8 * 10);
            lev_scan(b, pos[b], lv[b]);
        }
        mb_intra(&cur, (u32) m, 0, m ? MODE_ALT : 0, 0);
    }
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "zigzag (0,0), alternate scan (1,0)", &cur);
}

/* ---- M8: row orders ---- */

static void
stage_rows(void)
{
    lev_raster(0, 0, 0, 8 * 20);
    lev_raster(0, 8, 0, 300);
    lev_raster(1, 0, 0, -8 * 20);
    lev_raster(1, 16, 0, -250);
    lev_raster(2, 0, 0, 8 * 40);
    lev_raster(2, 8, 0, -300);
    lev_raster(3, 24, 0, 280);
    lev_raster(4, 0, 0, 8 * 10);
    lev_raster(4, 8, 0, 250);
    lev_raster(5, 24, 0, -250);
}

static void
m_row_order(rr *r)
{
    if (!begin(r, "rreg-m-row-order",
               "M6 RRG p. 2-124 LUMA_RD_FORMAT [1:0] 0/1/2, CHROMA_RD_FORMAT [3:2] 0/1 (doc: bit 2); ati2dvag sub_29C00 "
               "mode 2 for field DCT, 1 and chroma 1 for field MC"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    static const u32 modes[4] = { MODE_LUMA(1), MODE_LUMA(2), MODE_CHROMA(1), MODE_LUMA(2) | MODE_CHROMA(1) };
    for (u32 i = 0; i < 4; i++) {
        stage_rows();
        mb_intra(&cur, i, 0, modes[i], 0);
    }
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "luma 1, luma 2, chroma 1, luma 2 + chroma 1", &cur);

    /* the reserved values: which defined order the rows follow */
    nmb = 0;
    prefix(256);
    preamble();
    static const u32 rsv[3] = { MODE_LUMA(3), MODE_CHROMA(2), MODE_CHROMA(3) };
    for (u32 i = 0; i < 3; i++) {
        stage_rows();
        mb_intra(&cur, i, 1, rsv[i], 0);
    }
    trailer();
    submit(r);
    static const char *what[3] = { "LUMA_RD_FORMAT 3 (reserved): order 0, 1, 2",
                                   "CHROMA_RD_FORMAT 2 (reserved): order 0, 1",
                                   "CHROMA_RD_FORMAT 3 (reserved): order 0, 1" };
    for (int i = 0; i < 3; i++) {
        mb_t        c[3];
        const mb_t *cp[3];
        int         n = i ? 2 : 3;
        for (int k = 0; k < n; k++) {
            c[k]      = mbs[i];
            c[k].mode = MODE_INTRA | (i ? MODE_CHROMA(k) : MODE_LUMA(k));
            cp[k]     = &c[k];
        }
        info_match(r, what[i], cp, n);
    }
}

/* ---- M3: one reference ---- */

static void
m_inter_one(rr *r)
{
    if (!begin(r, "rreg-m-inter-one",
               "doc: record 6 SRC1, DST, START twice; ati2dvag sub_2A5C0 (2x + mv half pels, chroma x + mv / 2, slot 0/6, "
               "ALPHA_EN); ISO/IEC 13818-2 7.6.8 saturation"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 120);
    lev_raster(3, 0, 0, -8 * 120);
    lev_raster(4, 0, 0, 8 * 50);
    lev_raster(5, 0, 0, -8 * 50);
    mb_inter1(&cur, 0, 0, 0, 0, 0);
    lev_raster(0, 0, 0, 8 * 30);
    lev_raster(2, 1, 0, 200);
    lev_raster(5, 0, 0, 8 * 20);
    mb_inter1(&cur, 1, 1, 0, 4, -2);
    lev_raster(1, 0, 0, -8 * 30);
    lev_raster(4, 8, 0, 150);
    mb_inter1(&cur, 2, 0, 1, -6, 2);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "forward and backward prediction plus residual, clamped", &cur);
}

/* ---- M16: half pels ---- */

static void
m_half_pel(rr *r)
{
    if (!begin(r, "rreg-m-half-pel",
               "ISO/IEC 13818-2 7.6.4: half-pel average rounded up, (a+b+1)/2 and (a+b+c+d+2)/4; positions 2x + mv "
               "(ati2dvag sub_2A5C0), chroma mv / 2 truncated"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    mb_inter1(&cur, 1, 0, 0, 1, 0);
    mb_inter1(&cur, 2, 0, 0, 0, 1);
    mb_inter1(&cur, 1, 1, 0, 1, 1);
    mb_inter1(&cur, 2, 1, 0, -3, -1);
    mb_inter1(&cur, 3, 0, 1, 5, 3);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "x, y, both and negative half pels; backward (5,3)", &cur);
}

/* ---- M4: two references ---- */

static void
m_inter_two(rr *r)
{
    if (!begin(r, "rreg-m-inter-two",
               "doc: record 5 SRC2, SRC1, DST, START twice, source 2 slots 1884h-1898h; ati2dvag sub_2A5C0 (START "
               "C6000006h, SECONDARY_TEX_EN); ISO/IEC 13818-2 7.6.7 average rounded up"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 20);
    lev_raster(5, 0, 0, -8 * 20);
    mb_inter2(&cur, 1, 1, 2, 0, -2, 2);
    mb_inter2(&cur, 2, 1, 1, 1, 3, -1);
    lev_raster(1, 0, 0, 8 * 100);
    mb_inter2(&cur, 3, 0, 0, 0, 0, 0);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "average of forward and backward, half pels each, plus residual", &cur);
}

/* ---- M15: pitch adjust, IDCT_EN ---- */

static void
m_cntl(rr *r)
{
    if (!begin(r, "rreg-m-cntl",
               "doc: MC_SRC2/SRC1/DST_CNTL pitch adjust [31:30] x1/x2/x4, IDCT_EN; ati2dvag sub_25240 (YV12: luma "
               "x2 frame / x4 field, chroma x1 / x2), sub_2B3C0 field MC, sub_29C00 field-picture intra"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 40);
    lev_raster(2, 0, 0, -8 * 40);
    lev_raster(4, 0, 0, 8 * 30);
    mb_field_mc(&cur, 1, 0, 1, 0); /* each field from the other */
    mb_field_mc(&cur, 2, 1, 0, 1);
    lev_raster(0, 0, 0, 8 * 20);
    lev_raster(4, 0, 0, -8 * 20);
    mb_intra_field(&cur, 0, 0, 0);
    lev_raster(1, 0, 0, 8 * 35);
    mb_intra_field(&cur, 3, 0, 1);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "field MC x4/x2, field-picture intra x4/x2", &cur);

    /* IDCT_EN clear: the HAL's model refuses the launch; no source for the chip */
    nmb = 0;
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 40);
    mb_inter1_slots(&cur, 0, 1, 0, 2, 4, 2, 2, 0);
    trailer();
    submit(r);
    mb_t        noresid = mbs[0];
    const mb_t *c[3]    = { &mbs[0], &noresid, 0 };
    memset(noresid.lev, 0, sizeof(noresid.lev));
    info_match(r, "IDCT_EN clear: 0 as with it, 1 prediction only, 2 untouched", c, 3);
}

/* ---- M12: source 1 and source 2 slots ---- */

static void
m_src1_slots(rr *r)
{
    if (!begin(r, "rreg-m-src1-slots",
               "doc: source 1 slots 0-11 at 1840h-1868h, 1880h, source 2 slots 0-5 at 1884h-1898h; MC_START_CNTL [3:0] "
               "and [28:26] name them (ati2dvag sub_2C980, sub_2A5C0)"))
        return;
    static const u32 regs[18] = { 0x1840, 0x1844, 0x1848, 0x184c, 0x1850, 0x1854, 0x1858, 0x185c, 0x1860,
                                  0x1864, 0x1868, 0x1880, 0x1884, 0x1888, 0x188c, 0x1890, 0x1894, 0x1898 };
    for (u32 i = 0; i < 18; i++)
        wr(r, regs[i], 0x00010000u * (i + 1) + 0x20 * i);
    for (u32 i = 0; i < 18; i++) {
        char what[48];
        rr_sprintf(what, sizeof(what), "slot register %04x reads back", regs[i]);
        rr_check(r, what, 0x00010000u * (i + 1) + 0x20 * i, rd(r, regs[i]));
    }
    frame(r, 256, 96, 48);
    prefix(256);
    preamble();
    u32 decoy = ea(bwd.y), real = ea(fwd.y);
    for (u32 n = 0; n < 12; n++) {
        for (u32 i = 0; i < 12; i++)
            put_reg(regs[i], i == n ? real : decoy);
        mb_inter1_slots(&cur, n % 6, n / 6, n, 2, 4, 0, 0, IDCT_EN);
    }
    for (u32 k = 0; k < 6; k++) {
        static const u32 s1[3] = { 6, 8, 10 };
        const u32        s2[3] = { k, 2, 4 };
        for (u32 i = 0; i < 18; i++)
            put_reg(regs[i], i == 12 + k ? real : decoy);
        mb_inter2_slots(&cur, k, 2, s1, s2, 0, 0, 0, 0);
    }
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "launches read the slot START names", &cur);
}

/* ---- M13: source pitches ---- */

static void
m_src_pitch(rr *r)
{
    if (!begin(r, "rreg-m-src-pitch",
               "doc: SCALE_PITCH 199Ch, SECONDARY_SCALE_PITCH 1980h, base pitch >> 3, half the luma pitch, times the "
               "pitch adjust (ati2dvag sub_2C980); which pitch the chip reads is open"))
        return;
    frame(r, 512, 64, 32);
    prefix(512);
    preamble();
    lev_raster(0, 0, 0, 8 * 15);
    mb_inter1(&cur, 1, 0, 0, 3, 2);
    mb_inter1(&cur, 2, 1, 1, -2, 1);
    mb_inter2(&cur, 3, 0, 1, 2, 2, 1);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "luma pitch 512: sources at x2 luma, x1 chroma", &cur);

    /* SCALE_PITCH apart from the 3D pitches: which the one-reference source follows */
    nmb = 0;
    prefix(512);
    preamble();
    put_reg(SCALE_PITCH, 256 >> 4);
    mb_inter1(&cur, 0, 1, 0, 0, 0);
    put_reg(SCALE_PITCH, 512 >> 4);
    put_reg(SECONDARY_SCALE_PITCH, 256 >> 4);
    mb_inter2(&cur, 1, 1, 0, 0, 0, 0);
    put_reg(SECONDARY_SCALE_PITCH, 512 >> 4);
    trailer();
    submit(r);
    mb_t        s1 = mbs[0], s2 = mbs[1];
    const mb_t *c1[3] = { &mbs[0], &s1, 0 };
    const mb_t *c2[3] = { &mbs[1], &s2, 0 };
    s1.e.scale        = 512 >> 4;
    s2.e.second       = 512 >> 4;
    info_match(r, "source 1 with SCALE_PITCH 256 >> 4: 0 follows it, 1 the 3D pitch 512, 2 untouched", c1, 3);
    info_match(r, "source 2 with SECONDARY_SCALE_PITCH 256 >> 4: 0 follows it, 1 512, 2 untouched", c2, 3);
}

/* ---- M14: destination pitch ---- */

static void
m_dst_pitch(rr *r)
{
    if (!begin(r, "rreg-m-dst-pitch",
               "doc: the driver writes the base pitch to RB3D_COLORPITCH and >> 3 to DST_PITCH (ati2dvag sub_289F0, "
               "sub_2C980); its surfaces are at the luma pitch, 704 here (DST_PITCH keeps [13:4] only)"))
        return;
    frame(r, 704, 64, 32);
    prefix(704);
    preamble();
    lev_raster(0, 0, 0, 8 * 12);
    lev_raster(5, 0, 0, 8 * 12);
    mb_intra(&cur, 1, 0, 0, 0);
    mb_inter1(&cur, 2, 1, 0, 2, 2);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "output at luma pitch 704", &cur);

    /* the two registers apart: which the destination follows */
    frame(r, 256, 64, 32);
    nmb = 0;
    prefix(256);
    preamble();
    put_reg(DST_PITCH, 512 >> 4);
    lev_raster(0, 0, 0, 8 * 12);
    mb_intra(&cur, 0, 0, 0, 0);
    put_reg(DST_PITCH, 256 >> 4);
    put_reg(RB3D_COLORPITCH, 256);
    lev_raster(0, 0, 0, 8 * 12);
    mb_intra(&cur, 2, 0, 0, 0);
    put_reg(RB3D_COLORPITCH, 128);
    trailer();
    submit(r);
    mb_t        d1 = mbs[0], d2 = mbs[1];
    const mb_t *c1[3] = { &mbs[0], &d1, 0 };
    const mb_t *c2[3] = { &mbs[1], &d2, 0 };
    d1.e.cpitch       = 256;
    d2.e.cpitch       = 128;
    info_match(r, "DST_PITCH 512 >> 4, RB3D_COLORPITCH 128: 0 RB3D_COLORPITCH, 1 DST_PITCH, 2 untouched", c1, 3);
    info_match(r, "RB3D_COLORPITCH 256, DST_PITCH 256 >> 4: 0 RB3D_COLORPITCH, 1 DST_PITCH, 2 untouched", c2, 3);
}

/* ---- M17: the base ---- */

static void
m_base(rr *r)
{
    if (!begin(r, "rreg-m-base",
               "doc: every surface address is an offset from 19E4h, the 16 MB-aligned MC address under the surfaces; "
               "START DST_OFFSET [24:4] reaches 32 MB (ati2dvag sub_289F0:61-98)"))
        return;
    /* a destination 16 MB above the base: DST_OFFSET bit 24 (both boards have 32 MB or more) */
    u32 bytes = 256 * 32 * 3 / 2 + GUARD;
    pic_place(r, &fwd, 1, "fwd", rr_alloc(r, bytes, 4096), 256, 64, 32, 0x11);
    pic_place(r, &bwd, 2, "bwd", rr_alloc(r, bytes, 4096), 256, 64, 32, 0x77);
    u32 region = rr_alloc(r, 0x200000, 0x1000000); /* 2 MB at 16 MB */
    pic_place(r, &cur, 0, "cur", region + 0x10000, 256, 64, 32, 0);
    rr_note(r, "base %08x, destination at VRAM %08x (engine address %08x)", eng.base, cur.off, ea(cur.off));
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 20);
    mb_intra(&cur, 0, 0, 0, 0);
    mb_inter1(&cur, 1, 1, 0, 2, 0);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "DST_OFFSET past 16 MB", &cur);

    /* the base 16 MB up: the same offsets reach the pictures 16 MB higher */
    pic_place(r, &cur, 0, "cur", region + 0x40000, 256, 64, 32, 0);
    pic_place(r, &fwd, 1, "fwd", region + 0x50000, 256, 64, 32, 0x11);
    pic_place(r, &bwd, 2, "bwd", region + 0x60000, 256, 64, 32, 0x77);
    eng.base = (fb_mc & 0xff000000u) + 0x1000000;
    rr_note(r, "base %08x, destination at VRAM %08x (engine address %08x)", eng.base, cur.off, ea(cur.off));
    nmb = 0;
    prefix(256);
    preamble();
    lev_raster(1, 0, 0, 8 * 20);
    mb_intra(&cur, 2, 0, 0, 0);
    mb_inter1(&cur, 3, 1, 1, 0, 2);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "base 16 MB up", &cur);
    rr_info(r, "19E4h reads", rd(r, MC_BASE));

    /* a base that is not 16 MB-aligned (1 MB up): whether its low bits count; the destination 1 MB above the
       aligned base's, the 16 MB-aligned reading's bytes in bwd 1 MB below */
    u32 b0 = eng.base;
    pic_place(r, &cur, 0, "cur", region + 0x140000, 256, 64, 32, 0);
    pic_place(r, &bwd, 2, "bwd", region + 0x40000, 256, 64, 32, 0x77);
    nmb = 0;
    eng.base += 0x100000;
    prefix(256);
    lev_raster(0, 0, 0, 8 * 20);
    mb_intra(&cur, 1, 0, 0, 0);
    trailer();
    submit(r);
    mb_t        a    = mbs[0];
    const mb_t *c[3] = { &mbs[0], &a, 0 };
    a.e.base         = b0;
    info_match(r, "base + 1 MB: 0 every bit counts, 1 the 16 MB-aligned part, 2 untouched", c, 3);
    eng.base = b0;
}

/* ---- M18: the prefix ---- */

static void
m_prefix(rr *r)
{
    if (!begin(r, "rreg-m-prefix",
               "doc: each buffer opens with PP_CNTL 80000000h (MC_ENABLE in Mesa's header), RB3D_CNTL 2000h (Y8), "
               "three Y8 texture units (ati2dvag asc_42E88); what the chip needs of it is open"))
        return;
    frame(r, 256, 128, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 25);
    mb_intra(&cur, 0, 0, 0, 0);
    mb_inter1(&cur, 1, 0, 0, 1, 1);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "with the driver's prefix", &cur);
    rr_info(r, "PP_CNTL after the prefix", rd(r, PP_CNTL));
    rr_info(r, "RB3D_CNTL after the prefix", rd(r, RB3D_CNTL));

    static const struct {
        u32         reg, v;
        const char *what;
    } var[3] = {
        { PP_CNTL,       0,        "PP_CNTL 0 (no MC_ENABLE): 0 as with it, 1 untouched" },
        { RB3D_CNTL,     6u << 10, "RB3D_CNTL ARGB8888: 0 as with Y8, 1 untouched"       },
        { PP_TXFORMAT_0, 6,        "PP_TXFORMAT_0 ARGB8888: 0 as with Y8, 1 untouched"   },
    };
    for (u32 k = 0; k < 3; k++) {
        nmb = 0;
        prefix(256);
        preamble();
        put_reg(var[k].reg, var[k].v);
        lev_raster(0, 0, 0, 8 * 25);
        mb_intra(&cur, 2 + 2 * k, 0, 0, 0);
        mb_inter1(&cur, 3 + 2 * k, 0, 0, 1, 1);
        trailer();
        submit(r);
        for (int i = 0; i < 2; i++) {
            const mb_t *c[2] = { &mbs[i], 0 };
            char        what[96];
            rr_sprintf(what, sizeof(what), "%s, %s", var[k].what, i ? "inter" : "intra");
            info_match(r, what, c, 2);
        }
    }
}

/* ---- M19: the IDCT ---- */

static u32 rng = 0x2545f491u;

static u32
rnd32(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void
m_idct(rr *r)
{
    if (!begin(r, "rreg-m-idct",
               "M6 RRG p. 2-124 (intra +128, clamp 0..255); levels 16-bit, MPEG-2 range -2048..2047 (ISO/IEC 13818-2 "
               "7.4.3); the arithmetic has no source: INFO against IEEE 1180's double-precision IDCT"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    /* the level range's ends and their clamps */
    lev_raster(0, 0, 0, 2047);
    lev_raster(1, 0, 0, -2048);
    lev_raster(2, 63, 0, 2047);
    lev_raster(3, 63, 0, -2048);
    lev_raster(4, 0, 0, 2047);
    lev_raster(4, 1, 0, -2048);
    lev_raster(5, 9, 0, 1000);
    lev_raster(5, 18, 0, -1000);
    mb_intra(&cur, 0, 0, 0, 0);
    /* the same blocks over a prediction: no clamp before the sum */
    lev_raster(0, 63, 0, 2047);
    lev_raster(3, 0, 0, -2048);
    mb_inter1(&cur, 1, 0, 0, 0, 0);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "range ends, placement, clamps", &cur);

    /* a level outside -2048..2047 */
    nmb = 0;
    prefix(256);
    preamble();
    lev_raster(0, 1, 0, 4000);
    mb_intra(&cur, 2, 0, 0, 0);
    trailer();
    submit(r);
    rr_info(r, "level 4000 at (u 1, v 0): Y (3,0) (2047 gives 199, 4000 gives 255)", vrd8(r, cur.y + 32 + 3));

    /* the mode word's PASSTHRU (7) and CONSTREQ (9): the RRG names them (p. 2-124), no document describes them */
    nmb = 0;
    prefix(256);
    preamble();
    for (u32 k = 0; k < 2; k++) {
        lev_raster(0, 0, 0, 40);
        lev_raster(0, 9, 0, -30);
        lev_raster(3, 1, 0, 300);
        lev_raster(4, 8, 0, 60);
        mb_intra(&cur, k, 1, k ? MODE_CONSTREQ : MODE_PASSTHRU, 0);
    }
    trailer();
    submit(r);
    mb_t        plain = mbs[0], plain2 = mbs[1];
    const mb_t *cp[3] = { &plain, &mbs[0], 0 };
    const mb_t *cc[2] = { &plain2, 0 };
    plain.mode &= ~MODE_PASSTHRU;
    plain2.mode &= ~MODE_CONSTREQ;
    info_match(r, "mode PASSTHRU: 0 as without, 1 levels as samples (+128), 2 untouched", cp, 3);
    info_match(r, "mode CONSTREQ: 0 as without, 1 untouched", cc, 2);

    /* IEEE 1180's procedure: random blocks, forward DCT, rounded and clipped; the chip's intra samples - 128
       against the rounded double inverse */
    static const int range[3] = { 100, 5, 30 };
    for (int rg = 0; rg < 3; rg++) {
        u32 peak = 0, off = 0, sq = 0, blocks = 0;
        s32 sum = 0;
        for (int round = 0; round < 4; round++) {
            static int coef[8][6][64];
            nmb = 0;
            prefix(256);
            preamble();
            for (u32 m = 0; m < 8; m++) {
                for (int b = 0; b < 6; b++) {
                    int    px[64];
                    double f[64];
                    for (int i = 0; i < 64; i++)
                        px[i] = (int) (rnd32() % (u32) (2 * range[rg] + 1)) - range[rg];
                    fdct_double(px, f);
                    for (int i = 0; i < 64; i++) {
                        int c         = rnd(f[i]);
                        c             = c < -2048 ? -2048 : c > 2047 ? 2047
                                                                     : c;
                        coef[m][b][i] = c;
                        if (c)
                            lev_raster(b, i, 0, c);
                    }
                }
                mb_intra(&cur, m % 4, m / 4, 0, 0);
            }
            trailer();
            submit(r);
            for (u32 m = 0; m < 8; m++)
                for (int b = 0; b < 6; b++) {
                    double d[64];
                    u32    base  = b < 4 ? cur.y + (16 * (m / 4) + 8 * (b >> 1)) * 256 + 16 * (m % 4) + 8 * (b & 1)
                                         : (b == 4 ? cur.u : cur.v) + 8 * (m / 4) * 128 + 8 * (m % 4);
                    u32    pitch = b < 4 ? 256 : 128;
                    idct_double(coef[m][b], d);
                    for (int i = 0; i < 64; i++) {
                        int want = rnd(d[i]);
                        int got  = (int) vrd8(r, base + (u32) (i / 8) * pitch + (u32) (i % 8)) - 128;
                        int e    = got - want;
                        if (want < -128 || want > 127)
                            continue;
                        u32 ae = (u32) (e < 0 ? -e : e);
                        peak   = ae > peak ? ae : peak;
                        off += e != 0;
                        sum += e;
                        sq += ae * ae;
                    }
                    blocks++;
                }
        }
        char what[80];
        rr_note(r, "range -%d..%d: %u blocks, peak %u, samples off %u, sum %d, sum of squares %u", range[rg], range[rg],
                blocks, peak, off, sum, sq);
        rr_sprintf(what, sizeof(what), "range %d: peak error", range[rg]);
        rr_info(r, what, peak);
        rr_sprintf(what, sizeof(what), "range %d: samples off", range[rg]);
        rr_info(r, what, off);
        rr_sprintf(what, sizeof(what), "range %d: sum of errors (signed)", range[rg]);
        rr_info(r, what, (u32) sum);
        rr_sprintf(what, sizeof(what), "range %d: sum of squared errors over %u samples", range[rg], blocks * 64);
        rr_info(r, what, sq);
    }
}

/* ---- M10: the trailer ---- */

static void
m_trailer(rr *r)
{
    if (!begin(r, "rreg-m-trailer",
               "doc: the buffer ends 31h[40h] (FLUSH), 70 writes of DP_WRITE_MSK, 31h[100h] (SW_RESET), 31h[0] "
               "(ati2dvag sub_2CE40, sub_29C00:303-315); M6 RRG p. 2-124 FLUSH 6, SW_RESET 8"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 30);
    mb_intra(&cur, 0, 0, 0, 0);
    trailer();
    submit(r);
    prefix(256);
    preamble();
    lev_raster(1, 0, 0, 8 * 30);
    mb_intra(&cur, 1, 0, 0, 0);
    put(RR_PKT3(OP_MACROBLOCK, 1));
    put(MODE_FLUSH);
    lev_raster(2, 0, 0, -8 * 30);
    mb_inter1(&cur, 2, 0, 0, 2, 0);
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "macroblocks around the trailers and a FLUSH packet; nothing else written", &cur);
    rr_check(r, "DP_WRITE_MSK after the 70 writes", 0xffffffff, rd(r, DP_WRITE_MSK));
}

/* ---- M24: time ---- */

static void
m_time(rr *r)
{
    if (!begin(r, "rreg-m-time", "doc: launches run as 3D blits, timed as the 3D engine's (model choice): INFO"))
        return;
    frame(r, 256, 256, 48);
    u32 t[2];
    for (int k = 0; k < 2; k++) {
        nmb = 0;
        prefix(256);
        preamble();
        if (k)
            for (u32 m = 0; m < 48; m++) {
                lev_raster((int) (m % 6), 0, 0, 8 * (int) (m % 50));
                lev_raster((int) (m % 4), 1, 0, 100);
                mb_intra(&cur, m % 16, m / 16, 0, 0);
            }
        trailer();
        rr_ib(r, pk, pkn); /* the IB copied into video memory and its packet on the ring, not yet kicked */
        pkn    = 0;
        u32 t0 = plat_us();
        rr_cp_wait(r, 2000);
        rr_flush_idle(r);
        t[k] = plat_us() - t0;
    }
    apply_all();
    check_pic(r, "48 intra macroblocks", &cur);
    rr_info(r, "buffer without macroblocks, us", t[0]);
    rr_info(r, "buffer with 48 intra macroblocks, us", t[1]);
    rr_info(r, "difference per macroblock, ns", t[1] > t[0] ? (t[1] - t[0]) * 1000 / 48 : 0);
}

/* ---- M20, M11, M21: the authentication port ---- */

/* the driver's poll: STATUS until (STATUS & mask) == want, reading DATA between as it does; 0 after 1000 reads */
static int
auth_poll(rr *r, u32 mask, u32 want, u32 *last)
{
    for (int i = 0; i < 1000; i++) {
        *last = rd(r, IDCT_AUTH_CONTROL);
        if ((*last & mask) == want)
            return 1;
        (void) rd(r, IDCT_AUTH);
    }
    return 0;
}

/* A session as the driver opens one (sub_256A0, sub_258D3, sub_25A7E): writes by type-0 packet, reads by MMIO. With
   check, each step is a RESULT; the scramble key, H(H(host) ^ (H(challenge) & 9009000Ch)) (sub_2FB2D), in key. */
static int
auth_open(rr *r, u32 host, u32 *key, int check)
{
    u32 st, chal, resp, ok = 1, got;
    cp_reg(r, IDCT_AUTH_CONTROL, 4);
    ok &= auth_poll(r, 0xffffffff, 0, &st);
    if (check)
        rr_check(r, "STATUS after 4: 0 (held in reset)", 0, st);
    cp_reg(r, IDCT_AUTH_CONTROL, 0);
    ok &= auth_poll(r, 0xffffffff, 8, &st);
    if (check)
        rr_check(r, "STATUS after 0: 8", 8, st);
    chal = rd(r, IDCT_AUTH);
    if (check)
        rr_check(r, "challenge is not 0", 1, chal != 0);
    st = rd(r, IDCT_AUTH_CONTROL);
    ok &= st == 8;
    if (check)
        rr_check(r, "STATUS after the challenge's read: 8", 8, st);
    resp = mia_hash(chal);
    cp_reg(r, IDCT_AUTH, resp);
    ok &= auth_poll(r, 3, 1, &st);
    if (check)
        rr_check_mask(r, "STATUS & 3 after H(challenge): 1", 3, 1, st);
    cp_reg(r, IDCT_AUTH, host);
    ok &= auth_poll(r, 0xf, 9, &st);
    if (check)
        rr_check_mask(r, "STATUS & Fh after the host key: 9", 0xf, 9, st);
    ok &= auth_poll(r, 0xffffffff, 0x1a, &st);
    if (check)
        rr_check(r, "STATUS reaches 1Ah", 0x1a, st);
    got = rd(r, IDCT_AUTH);
    ok &= got == mia_hash(host);
    if (check) {
        rr_check(r, "DATA: H(host key)", mia_hash(host), got);
        rr_check(r, "STATUS after the key's read: 1Ah", 0x1a, rd(r, IDCT_AUTH_CONTROL));
    }
    *key = mia_hash(mia_hash(host) ^ (resp & 0x9009000cu));
    if (!ok)
        rr_note(r, "session not opened: challenge %08x, STATUS %08x", chal, st);
    return (int) ok;
}

/* atimiaxx's end of a session: 4 then 0 */
static void
auth_close(rr *r)
{
    u32 st;
    cp_reg(r, IDCT_AUTH_CONTROL, 4);
    auth_poll(r, 0xffffffff, 0, &st);
    cp_reg(r, IDCT_AUTH_CONTROL, 0);
}

static void
m_auth(rr *r)
{
    if (!begin(r, "rreg-m-auth",
               "doc; ati2dvag sub_256A0 (4, wait for 0, 0, wait for 8, challenge), sub_258D3 (H(challenge), & 3 = 1, "
               "host key, & Fh = 9), sub_25A7E (1Ah, DATA = H(host key)); H: sub_2F8FA"))
        return;
    u32 key;
    auth_open(r, 0x2468ace0u, &key, 1);
    rr_note(r, "scramble key %08x", key);
}

static void
m_scramble(rr *r)
{
    if (!begin(r, "rreg-m-scramble",
               "doc: mode 400h, run words XOR key & 7F7F7F7Fh, key steps once a block and six a macroblock packet "
               "(ati2dvag sub_29C00:181-188, sub_2F7F4, sub_2F861)"))
        return;
    u32 key;
    if (!auth_open(r, 0x13572468u, &key, 0)) {
        rr_skip(r, "no session");
        return;
    }
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 30);
    lev_raster(1, 1, 0, 200);
    lev_raster(4, 0, 0, -8 * 30);
    mb_intra(&cur, 0, 0, 0, &key);
    lev_raster(2, 0, 0, 8 * 15);
    mb_inter1(&cur, 1, 0, 0, 2, 0);
    for (int i = 0; i < 6; i++)
        key = mia_step(key);
    trailer();
    submit(r);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 20);
    lev_raster(3, 9, 0, -150);
    lev_raster(5, 0, 0, 8 * 40);
    mb_intra(&cur, 2, 0, 0, &key);
    for (int i = 0; i < 64; i += 7)
        lev_raster(1, i, 0, (i & 1) ? 40 : -40); /* three groups in one block */
    mb_intra(&cur, 3, 0, 0, &key);               /* blocks 0, 2-5 empty */
    trailer();
    submit(r);
    apply_all();
    check_pic(r, "scrambled intra macroblocks across an inter one and a buffer's trailer", &cur);
    auth_close(r);
}

static void
m_scramble_no_session(rr *r)
{
    if (!begin(r, "rreg-m-scramble-no-session",
               "ati2dvag: DVD_SWDECRYPT on an R100 sends 400h to a port never armed; the chip's answer is open (INFO); "
               "the CP's packet count still bounds it"))
        return;
    auth_close(r);
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    u32 key = 0x5a5a1234;
    lev_raster(0, 0, 0, 8 * 30);
    lev_raster(2, 1, 0, 200);
    lev_raster(5, 0, 0, 8 * 25);
    mb_intra(&bwd, 0, 0, 0, &key);
    lev_raster(0, 0, 0, 8 * 20);
    mb_intra(&cur, 1, 0, 0, 0);
    trailer();
    submit(r);
    apply_mb(&mbs[1]);
    check_pic(r, "the next macroblock", &cur);
    mb_t        empty = mbs[0];
    const mb_t *c[3]  = { &mbs[0], &empty, 0 };
    memset(empty.lev, 0, sizeof(empty.lev));
    info_match(r, "400h with no session: 0 descrambled, 1 blocks empty (128), 2 untouched", c, 3);
}

/* ---- M22: packet 30h (last: no driver sends it) ---- */

static void
m_pkt30(rr *r)
{
    if (!begin(r, "rreg-m-pkt-30",
               "doc CP: 30h MPEG_IDCT_MACROBLOCK named in Linux UMS, sent by no driver; its body is open (INFO); the "
               "CP's count bounds it"))
        return;
    frame(r, 256, 64, 32);
    prefix(256);
    preamble();
    lev_raster(0, 0, 0, 8 * 30);
    lev_raster(4, 0, 0, 8 * 30);
    mb_intra(&bwd, 0, 0, 0, 0);
    mb_end_op(OP_MACROBLOCK_30H);
    lev_raster(0, 0, 0, 8 * 20);
    mb_intra(&cur, 1, 0, 0, 0);
    trailer();
    submit(r);
    apply_mb(&mbs[1]);
    check_pic(r, "a 31h macroblock after the 30h packet", &cur);
    const mb_t *c[2] = { &mbs[0], 0 };
    info_match(r, "30h with a 31h body: 0 as 31h, 1 untouched", c, 2);
}

/* ---- the block ---- */

static void
restore(rr *r)
{
    if (!keep.saved || !r->cp_on)
        return;
    for (u32 i = 0; i < N_KEPT; i++)
        rr_pkt0_one(r, kept_regs[i], keep.v[i]);
    rr_cp_wait(r, 2000);
    rr_flush_idle(r);
    wr(r, IDCT_CONTROL, 0);
}

void
rr_cases_mpeg(rr *r)
{
    m_idct_control(r); /* first: the reset values */
    m_packet(r);
    m_block_end(r);
    m_intra(r);
    m_launch_v(r);
    m_run_level(r);
    m_alt_scan(r);
    m_row_order(r);
    m_inter_one(r);
    m_half_pel(r);
    m_inter_two(r);
    m_cntl(r);
    m_src1_slots(r);
    m_src_pitch(r);
    m_dst_pitch(r);
    m_base(r);
    m_idct(r);
    m_trailer(r);
    m_time(r);
    m_prefix(r);
    m_auth(r);
    m_scramble(r);
    m_scramble_no_session(r);
    m_pkt30(r); /* last */
    restore(r);
}
