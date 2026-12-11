/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's 3dtex block: the R100 pixel pipe's texture side and the
 *          colour buffer's formats, rows E61-E129 of the R100 matrix: the
 *          alpha test, PP_CNTL's enables, the three texture units and
 *          their registers, filters, LOD and mip levels, wraps, clamps
 *          and the border colour, every texel format, YUV and planar
 *          textures, NON_POWER2, cube maps, perspective, bump mapping,
 *          the blend stages and the colour formats.
 *
 *          Each case draws pre-transformed vertices (no TCL) in PACKET3
 *          3D_DRAW_IMMD (29h) on the ring, as Mesa's r100 software-TCL
 *          path and the Radeon 7000's drivers do, with the state written
 *          by type-0 packets: textured quads over a linear colour buffer
 *          in video memory, so each texel lands on known pixels. The
 *          pixels are compared with a CPU reference computed from
 *          ati-radeon-3d.md's rules: each texel format's expansion, point
 *          sampling exactly, bilinear filtering with its weights at the
 *          pixel centres (within a step of the buffer's format), the
 *          wraps as the GL modes Mesa maps to them, and the blend stage
 *          arithmetic. Register values follow the doc's "Multitexture
 *          quad" sequence and tests/video/ati/vid_ati_radeon_test.c. Each
 *          case ends with the 3D engine idle and its caches flushed.
 *
 *          Sources: Mesa 20.3.5 classic r100 driver (radeon_reg.h,
 *          radeon_tex.c, radeon_tex.h, radeon_texstate.c,
 *          radeon_state_init.c); xf86-video-ati 6.13.1
 *          (radeon_textured_video.c, radeon_textured_videofuncs.c); Linux
 *          r100.c; ATI's Windows driver traces as ati-radeon-3d.md
 *          records them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers (Mesa radeon_reg.h; ati-radeon-3d.md, register map) ---- */

#define PP_MISC             0x1c14
#define PP_FOG_COLOR        0x1c18
#define RE_SOLID_COLOR      0x1c1c
#define RB3D_BLENDCNTL      0x1c20
#define RB3D_DEPTHOFFSET    0x1c24
#define RB3D_DEPTHPITCH     0x1c28
#define RB3D_ZSTENCILCNTL   0x1c2c
#define PP_CNTL             0x1c38
#define RB3D_CNTL           0x1c3c
#define RB3D_COLOROFFSET    0x1c40
#define RE_WIDTH_HEIGHT     0x1c44
#define RB3D_COLORPITCH     0x1c48
#define SE_CNTL             0x1c4c
#define SE_COORD_FMT        0x1c50
#define PP_TXFILTER(n)      (0x1c54 + 0x18 * (n))
#define PP_TXFORMAT(n)      (0x1c58 + 0x18 * (n))
#define PP_TXOFFSET(n)      (0x1c5c + 0x18 * (n))
#define PP_TXCBLEND(n)      (0x1c60 + 0x18 * (n))
#define PP_TXABLEND(n)      (0x1c64 + 0x18 * (n))
#define PP_TFACTOR(n)       (0x1c68 + 0x18 * (n))
#define RE_LINE_PATTERN     0x1cd0
#define RE_LINE_STATE       0x1cd4
#define PP_LUM_MATRIX       0x1d00
#define PP_TEX_SIZE(n)      (0x1d04 + 8 * (n))
#define PP_TEX_PITCH(n)     (0x1d08 + 8 * (n))
#define PP_CUBIC_FACES(n)   (0x1d24 + 4 * (n))
#define PP_CHROMA_COLOR     0x1d38
#define PP_CHROMA_MASK      0x1d3c
#define PP_BORDER_COLOR(n)  (0x1d40 + 4 * (n))
#define PP_ROT_MATRIX_0     0x1d58
#define PP_ROT_MATRIX_1     0x1d5c
#define RB3D_STENCILREFMASK 0x1d7c
#define SE_LINE_WIDTH       0x1db8
#define PP_CUBIC_OFFSET_T0  0x1dd0 /* faces 0-4 of unit 0; unit 1 at 1E00h, unit 2 at 1E14h */
#define PP_CUBIC_OFFSET_T1  0x1e00
#define SE_CNTL_STATUS      0x2140
#define RE_TOP_LEFT         0x26c0
#define RE_MISC             0x26c4
#define AUX_SCISSOR_CNTL    0x26f0
#define RB3D_ZCACHE_CTLSTAT 0x3254

/* PP_CNTL */
#define PP_TEX(n)     (0x10u << (n))
#define PP_BLEND(n)   (0x1000u << (n))
#define PP_SHADOW     0x00000008u
#define PP_PLANAR_YUV 0x00100000u
#define PP_ALPHA_TEST 0x00800000u
#define PP_AA(n)      ((u32) (n) << 24)
#define PP_BUMP       0x04000000u
#define PP_BUMPED(n)  ((u32) (n) << 27)
#define PP_TEX_3D_0   0x20000000u

/* PP_TXFORMAT */
#define TXF_APPLE_YUV  0x00000020u
#define TXF_ALPHA      0x00000040u /* ALPHA_IN_MAP */
#define TXF_NPOT       0x00000080u
#define TXF_SIZE(w, h) (((u32) (w) << 8) | ((u32) (h) << 12))
#define TXF_F5(w, h)   (((u32) (w) << 16) | ((u32) (h) << 20))
#define TXF_ROUTE(s)   ((u32) (s) << 24)
#define TXF_ENDIAN(e)  ((u32) (e) << 26)
#define TXF_ALPHA_MASK 0x10000000u
#define TXF_CHROMA     0x20000000u
#define TXF_CUBIC      0x40000000u
#define TXF_PERSP      0x80000000u

/* PP_TXFILTER */
#define TXL_MAG_LINEAR  0x00000001u
#define TXL_MIN(c)      ((u32) (c) << 1)
#define TXL_ANISO(a)    ((u32) (a) << 5)
#define TXL_BIAS(b)     (((u32) (b) & 0xffu) << 8)
#define TXL_MAXMIP(m)   ((u32) (m) << 16)
#define TXL_YUV_RGB     0x00100000u
#define TXL_YUV_HOT     0x00200000u
#define TXL_WRAPEN_S    0x00400000u
#define TXL_CLAMP_S(c)  ((u32) (c) << 23)
#define TXL_WRAPEN_T    0x04000000u
#define TXL_CLAMP_T(c)  ((u32) (c) << 27)
#define TXL_BORDER_D3D  0x80000000u
#define TXL_CLAMP(s, t) (TXL_CLAMP_S(s) | TXL_CLAMP_T(t))

/* PP_TXOFFSET tiling */
#define TXO_MACRO 0x4u
#define TXO_MICRO 0x8u  /* MICRO_TILE X2 */
#define TXO_OPT   0x10u /* MICRO_TILE_OPT */

/* blend stages: Tn through unchanged, A = Tn, B = 1 (zero complemented), C = 0, clamped */
#define CB_PASS(n) (0x00810000u | (10u + 2u * (n)))
#define AB_PASS(n) (0x00810000u | (5u + (n)))
#define CB_CURRENT 0x00800800u /* Mesa's pass-through: C = current */
#define AB_CURRENT 0x00800100u

/* vertex format and draw control (ati-radeon-3d.md, Vertex format and VF_CNTL) */
#define VTX_W0      0x00000001u
#define VTX_PKCOLOR 0x00000008u
#define VTX_PKSPEC  0x00000040u
#define VTX_ST0     0x00000080u
#define VTX_ST1     0x00000100u
#define VTX_Q1      0x00000200u
#define VTX_ST2     0x00000400u
#define VTX_Q2      0x00000800u
#define VTX_Q0      0x00004000u
#define VTX_Z       0x80000000u
#define VF_DATA     0x000001b0u /* WALK 3 (vertices in the packet), MAOS, RADEON_MODE, packed colour B in [7:0] */
#define PRIM_LINES  2u
#define PRIM_TRIS   4u

/* SE_CNTL: both faces solid, Gouraud everything, OpenGL pixel centres, round to even at 1/16 (the unit tests'
   SE_D3D | SE_PIX_CENTER_OGL): integer quad corners cover whole pixels and pixel centres sit at texel centres. */
#define SE_TEX            0x2800aa3eu
#define SE_FLAT           0x2800a53eu /* the same with flat diffuse and alpha */

#define WAIT_3D_IDLECLEAN 0x00020000u
/* The doc gives no rounding for the bilinear and mip filters: two 8-bit interpolations, each truncated, stay within
   2 steps of the ideal value, so pixels a linear filter makes are checked to 2 steps. */
#define LIN_TOL 2
#define BG      0x5a3c1e78u /* the colour buffer's background, ARGB8888 */
#define ALL     0xfu        /* channels compared: A 8, R 4, G 2, B 1 */
#define RGB     0x7u

/* ---- pixel formats ---- */

/* A packed format: bytes a pixel, then bits and shift of A, R, G, B (0 bits: absent). */
typedef struct pk {
    u8 bpp;
    u8 bits[4];
    u8 shift[4];
} pk;

static const pk pk_8888 = {
    4, { 8,  8,  8, 8 },
     { 24, 16, 8, 0 }
};
static const pk pk_565 = {
    2, { 0, 5,  6, 5 },
     { 0, 11, 5, 0 }
};
static const pk pk_1555 = {
    2, { 1,  5,  5, 5 },
     { 15, 10, 5, 0 }
};
static const pk pk_4444 = {
    2, { 4,  4, 4, 4 },
     { 12, 8, 4, 0 }
};
static const pk pk_332 = {
    1, { 0, 3, 3, 2 },
     { 0, 5, 2, 0 }
};
static const pk pk_y8 = {
    1, { 0, 8, 0, 0 },
     { 0, 0, 0, 0 }
}; /* one grey channel */

#define CH(v, c) (((v) >> (24 - 8 * (c))) & 0xffu)

/* An ideal ARGB8888 colour in a packed format, each channel rounded to the nearest step. */
static u32
pk_encode(const pk *p, u32 argb)
{
    u32 v = 0;
    for (int c = 0; c < 4; c++)
        if (p->bits[c]) {
            u32 m = (1u << p->bits[c]) - 1;
            v |= ((CH(argb, c) * m + 127) / 255) << p->shift[c];
        }
    return v;
}

/* A packed value as ARGB8888, each channel scaled to 0-255 (bit replication); no alpha reads FFh, Y8 is grey. */
static u32
pk_decode(const pk *p, u32 v)
{
    u32 ch[4];
    for (int c = 0; c < 4; c++) {
        if (p->bits[c]) {
            u32 m = (1u << p->bits[c]) - 1;
            ch[c] = (((v >> p->shift[c]) & m) * 255 + m / 2) / m;
        } else
            ch[c] = c ? ch[1] : 255;
    }
    return (ch[0] << 24) | (ch[1] << 16) | (ch[2] << 8) | ch[3];
}

static u32
argb_of(u32 a, u32 r, u32 g, u32 b)
{
    return (a << 24) | (r << 16) | (g << 8) | b;
}

/* RB3D_CNTL COLOR_FORMAT codes the doc lists as drawn (3D Colour buffer). */
static const pk *
pk_color(u32 fmt)
{
    switch (fmt) {
        case 3:
            return &pk_1555;
        case 4:
            return &pk_565;
        case 7:
            return &pk_332;
        case 8:
            return &pk_y8;
        case 15:
            return &pk_4444;
        default:
            return &pk_8888;
    }
}

/* ---- small arithmetic: no C library ---- */

static float
ffloor(float v)
{
    int i = (int) v;
    return (float) (((float) i > v) ? i - 1 : i);
}

static u32
fbits(float f)
{
    union {
        float f;
        u32   u;
    } x;
    x.f = f;
    return x.u;
}

static u32
sat8(float v)
{
    return v <= 0.0f ? 0 : v >= 255.0f ? 255
                                       : (u32) (v + 0.5f);
}

static u32
mix32(u32 x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static u32
texel_hash(u32 seed, u32 u, u32 v)
{
    return mix32(seed * 0x10001u + (v << 12) + u + 0x9e3779b9u);
}

/* ---- the case's 3D state ---- */

typedef struct t3 {
    rr_surf   cb;  /* the colour buffer */
    const pk *p;   /* its format */
    u32       fmt; /* RB3D_CNTL COLOR_FORMAT */
} t3;

#define MAXPX (256u * 128u)

static u32 want[MAXPX];        /* the reference: an ideal ARGB8888 a pixel */
static u8  skip[MAXPX];        /* pixels a check leaves out */
static u8  tsrc[64u * 1024u];  /* texel bytes in rows, before they go to video memory */
static u32 texl[128u * 128u];  /* a texture's texels as ARGB8888, for the sampler */
static u32 texl2[128u * 128u]; /* a second one */

static void
reg(rr *r, u32 off, u32 v)
{
    rr_pkt0_one(r, off, v);
}

/* Opens the case's 3D state: a w x h colour buffer of COLOR_FORMAT fmt cleared to bg, the clip window over it, and
   every register the block reads written to a known value (the 3D context is undefined after POST): Mesa's
   defaults (radeon_state_init.c) for the misc, blend and stage registers, no depth, stencil, fog or scissors. */
static int
t3_open(rr *r, t3 *g, u32 w, u32 h, u32 fmt, u32 bg)
{
    if (!rr_cp_start(r, 4096)) {
        rr_skip(r, "CP did not start");
        return 0;
    }
    g->fmt = fmt;
    g->p   = pk_color(fmt);
    g->cb  = rr_surface(r, w, h, g->p->bpp, 64);
    rr_clear(r, &g->cb, pk_encode(g->p, bg));
    const u32 ctx[7] = { 0x700, 0, 0, 0x20210000, 0, 0, 0 }; /* PP_MISC to RB3D_ZSTENCILCNTL */
    rr_pkt0(r, PP_MISC, 7, ctx);
    const u32 pp[7] = { 0,
                        fmt << 10,
                        rr_mc(r, g->cb.off),
                        ((h - 1) << 16) | (w - 1),
                        g->cb.pitch / g->cb.bpp,
                        SE_TEX,
                        3 }; /* PP_CNTL to SE_COORD_FMT: XY and Z pre-divided, W0 the reciprocal W */
    rr_pkt0(r, PP_CNTL, 7, pp);
    u32 unit[18];
    for (u32 n = 0; n < 3; n++) {
        unit[6 * n + 0] = 0;
        unit[6 * n + 1] = 0;
        unit[6 * n + 2] = 0;
        unit[6 * n + 3] = CB_CURRENT;
        unit[6 * n + 4] = AB_CURRENT;
        unit[6 * n + 5] = 0;
    }
    rr_pkt0(r, PP_TXFILTER(0), 18, unit);
    const u32 zero[10] = { 0 };
    rr_pkt0(r, PP_TEX_SIZE(0), 6, zero);
    rr_pkt0(r, PP_CUBIC_FACES(0), 3, zero);
    rr_pkt0(r, PP_BORDER_COLOR(0), 3, zero);
    rr_pkt0(r, PP_CUBIC_OFFSET_T0, 5, zero);
    rr_pkt0(r, PP_CUBIC_OFFSET_T1, 10, zero);
    const u32 chroma[2] = { 0, 0xffffffff };
    rr_pkt0(r, PP_CHROMA_COLOR, 2, chroma);
    const u32 rot[2] = { 0x08000000, 0x08000000 }; /* a zero matrix, ATI's init value */
    rr_pkt0(r, PP_ROT_MATRIX_0, 2, rot);
    reg(r, PP_LUM_MATRIX, 0x10);
    const u32 rb[3] = { 0xffff0000, 0x00000c00, 0xffffffff }; /* STENCILREFMASK, ROPCNTL copy, PLANEMASK */
    rr_pkt0(r, RB3D_STENCILREFMASK, 3, rb);
    reg(r, RE_TOP_LEFT, 0);
    reg(r, RE_MISC, 0);
    reg(r, AUX_SCISSOR_CNTL, 0);
    reg(r, SE_CNTL_STATUS, r->tcl ? 0 : 0x100); /* TCL_BYPASS on the RV100, as Mesa and the DDX */
    return 1;
}

/* The caches flushed and the 3D engine idle: Linux's fence (r100.c), then the core's wait. */
static void
t3_flush(rr *r)
{
    reg(r, RB3D_DSTCACHE_CTLSTAT, 0xf);
    reg(r, RB3D_ZCACHE_CTLSTAT, 0x5);
    reg(r, WAIT_UNTIL, WAIT_3D_IDLECLEAN);
    rr_cp_wait(r, 2000);
    rr_flush_idle(r);
}

/* The end of every case: no unit or stage on, the engine idle and clean. */
static void
t3_close(rr *r)
{
    reg(r, PP_CNTL, 0);
    reg(r, PP_MISC, 0x700);
    reg(r, RB3D_CNTL, 6 << 10);
    t3_flush(r);
}

static void
t3_unit(rr *r, u32 n, u32 filter, u32 format, u32 offset)
{
    reg(r, PP_TXFILTER(n), filter);
    reg(r, PP_TXFORMAT(n), format);
    reg(r, PP_TXOFFSET(n), offset);
}

static void
t3_stage(rr *r, u32 s, u32 cblend, u32 ablend)
{
    reg(r, PP_TXCBLEND(s), cblend);
    reg(r, PP_TXABLEND(s), ablend);
}

/* Unit n through blend stage 0 alone. */
static void
t3_one(rr *r, u32 n, u32 filter, u32 format, u32 offset)
{
    t3_unit(r, n, filter, format, offset);
    t3_stage(r, 0, CB_PASS(n), AB_PASS(n));
    reg(r, PP_CNTL, PP_TEX(n) | PP_BLEND(0));
}

/* ---- vertices and draws ---- */

typedef struct t3v {
    float x, y, w; /* screen position and 1/W */
    u32   c, spec; /* packed diffuse and specular, B in [7:0] */
    float s[3], t[3], q[3];
} t3v;

static const u32 vtx_st[3] = { VTX_ST0, VTX_ST1, VTX_ST2 };
static const u32 vtx_q[3]  = { VTX_Q0, VTX_Q1, VTX_Q2 };

/* PACKET3 3D_DRAW_IMMD of n vertices in the doc's field order: X Y Z W0 PKCOLOR PKSPEC, then ST and Q of each set. */
static void
t3_draw(rr *r, u32 fmt, u32 prim, const t3v *v, u32 n)
{
    static u32 body[2 + 6 * 16];
    u32        k = 2;
    for (u32 i = 0; i < n; i++) {
        body[k++] = fbits(v[i].x);
        body[k++] = fbits(v[i].y);
        body[k++] = fbits(0.5f);
        if (fmt & VTX_W0)
            body[k++] = fbits(v[i].w);
        if (fmt & VTX_PKCOLOR)
            body[k++] = v[i].c;
        if (fmt & VTX_PKSPEC)
            body[k++] = v[i].spec;
        for (u32 j = 0; j < 3; j++) {
            if (fmt & vtx_st[j]) {
                body[k++] = fbits(v[i].s[j]);
                body[k++] = fbits(v[i].t[j]);
            }
            if (fmt & vtx_q[j])
                body[k++] = fbits(v[i].q[j]);
        }
    }
    body[0] = fmt;
    body[1] = VF_DATA | prim | (n << 16);
    rr_pkt3(r, 0x29, k, body);
}

/* Corners 0 (x0, y0), 1 (x1, y0), 2 (x0, y1), 3 (x1, y1) as the triangles (0, 1, 2) and (1, 3, 2). */
static void
t3_quadv(rr *r, u32 fmt, const t3v *c)
{
    t3v v[6];
    v[0] = c[0];
    v[1] = c[1];
    v[2] = c[2];
    v[3] = c[1];
    v[4] = c[3];
    v[5] = c[2];
    t3_draw(r, fmt, PRIM_TRIS, v, 6);
}

/* Corners of an axis-aligned quad, white, W and Q 1; set j's S runs st[4j] to st[4j + 2] left to right and its T
   st[4j + 1] to st[4j + 3] top to bottom. */
static void
t3_corners(t3v *c, float x0, float y0, float x1, float y1, u32 sets, const float *st)
{
    for (u32 k = 0; k < 4; k++) {
        memset(&c[k], 0, sizeof(c[k]));
        c[k].x    = (k & 1) ? x1 : x0;
        c[k].y    = (k & 2) ? y1 : y0;
        c[k].w    = 1.0f;
        c[k].c    = 0xffffffff;
        c[k].spec = 0xff000000;
        for (u32 j = 0; j < sets; j++) {
            c[k].s[j] = (k & 1) ? st[4 * j + 2] : st[4 * j];
            c[k].t[j] = (k & 2) ? st[4 * j + 3] : st[4 * j + 1];
            c[k].q[j] = 1.0f;
        }
    }
}

static u32
fmt_sets(u32 sets)
{
    return VTX_Z | VTX_W0 | VTX_PKCOLOR | (sets > 0 ? VTX_ST0 : 0) | (sets > 1 ? VTX_ST1 : 0)
        | (sets > 2 ? VTX_ST2 : 0);
}

static void
t3_quad(rr *r, float x0, float y0, float x1, float y1, u32 sets, const float *st)
{
    t3v c[4];
    t3_corners(c, x0, y0, x1, y1, sets, st);
    t3_quadv(r, fmt_sets(sets), c);
}

static const float st_unit[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

/* A set's coordinate at pixel column x of a quad from 0 to n: a at the left edge, b at the right. */
static float
at_px(float a, float b, u32 x, u32 n)
{
    return a + (b - a) * ((float) x + 0.5f) / (float) n;
}

/* ---- checks ---- */

/* Compares the colour buffer with want[]. tol 0: each channel in chans (A 8, R 4, G 2, B 1) exactly the ideal's in
   the buffer's format; tol n: within n steps of the buffer's format of the ideal value (bilinear weights and
   arithmetic the doc leaves unrounded). Pixels with skip[] set are left out when use_skip. One RESULT line, the
   count of pixels outside; BMPs of failures. */
static int
t3_check(rr *r, const char *what, const t3 *g, u32 tol, u32 chans, int use_skip)
{
    const rr_surf *s    = &g->cb;
    const pk      *p    = g->p;
    u32            n    = s->w * s->h;
    u32           *ref  = rr_ref_buffer(n);
    u8            *mask = rr_mask_buffer(n);
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++) {
            u32 i = y * s->w + x, got = rr_px(r, s, x, y), keep = 0, bad = 0;
            for (int c = 0; c < 4; c++)
                if (p->bits[c] && (chans & (8u >> c))) {
                    u32 m = (1u << p->bits[c]) - 1;
                    int d = (int) (((got >> p->shift[c]) & m) * 255) - (int) (CH(want[i], c) * m);
                    keep |= m << p->shift[c];
                    if ((u32) (d < 0 ? -d : d) > tol * 255)
                        bad = 1;
                }
            ref[i]  = (pk_encode(p, want[i]) & keep) | (got & ~keep);
            mask[i] = (use_skip && skip[i]) ? 0 : tol ? (u8) bad
                                                      : 1;
        }
    if (tol)
        rr_note(r, "%s: each channel within %u step(s) of the buffer's format%s", what, tol,
                tol == LIN_TOL ? " (the doc gives no filter rounding)" : "");
    return rr_compare(r, what, s, ref, mask);
}

/* want[] the background, a rectangle of colour v, as the buffer's format holds them. */
static void
want_rect(const t3 *g, u32 x0, u32 y0, u32 x1, u32 y1, u32 v)
{
    for (u32 y = 0; y < g->cb.h; y++)
        for (u32 x = 0; x < g->cb.w; x++)
            want[y * g->cb.w + x] = (x >= x0 && x < x1 && y >= y0 && y < y1) ? v : BG;
}

/* The pixels of the colour buffer as ARGB8888. */
static u32
got_px(rr *r, const t3 *g, u32 x, u32 y)
{
    return pk_decode(g->p, rr_px(r, &g->cb, x, y));
}

/* Pixels in the rectangle that differ from v by more than tol in a channel. */
static u32
count_off(rr *r, const t3 *g, u32 x0, u32 y0, u32 x1, u32 y1, u32 v, u32 tol)
{
    u32 n = 0;
    for (u32 y = y0; y < y1; y++)
        for (u32 x = x0; x < x1; x++) {
            u32 got = got_px(r, g, x, y);
            for (int c = 0; c < 4; c++) {
                int d = (int) CH(got, c) - (int) CH(v, c);
                if ((u32) (d < 0 ? -d : d) > tol) {
                    n++;
                    break;
                }
            }
        }
    return n;
}

/* ---- texture layouts (ati-radeon-3d.md, Memory layouts: Textures) ---- */

enum { LIN,
       MICRO,
       MACRO,
       MACRO_MICRO };

/* The layout of a level of row bytes rb under TXOFFSET's tiling bits. */
static u32
lay_of(u32 tiling, u32 rb)
{
    const u32 micro = tiling & (TXO_MICRO | TXO_OPT);

    if ((tiling & TXO_MACRO) && rb >= 256)
        return micro ? MACRO_MICRO : MACRO;
    return micro ? MICRO : LIN;
}

static u32
lay_pitch(u32 lay, u32 rb)
{
    if ((lay == MACRO) || (lay == MACRO_MICRO))
        return rb;
    if (lay == MICRO)
        return rb < 16 ? 16 : (rb + 15) & ~15u;
    return (rb + 31) & ~31u;
}

static u32
lay_rows(u32 lay, u32 h)
{
    switch (lay) {
        case MACRO_MICRO:
            return (h + 15) & ~15u;
        case MACRO:
            return (h + 7) & ~7u;
        case MICRO:
            return (h + 1) & ~1u;
        default:
            return h;
    }
}

/* Byte xb of row y: in macro tiles, micro tiles, both (rr_tile_*), or rows. */
static u32
lay_addr(u32 lay, u32 pitch, u32 xb, u32 y)
{
    switch (lay) {
        case MACRO_MICRO:
            return rr_tile_macro_micro(pitch, xb, y);
        case MACRO:
            return rr_tile_macro(pitch, xb, y);
        case MICRO:
            return rr_tile_micro(pitch, xb, y);
        default:
            return y * pitch + xb;
    }
}

/* Writes w x h elements of bpp bytes (texels, or DXT blocks) from src rows at video memory offset off in layout
   lay; returns the level's size, pitch x rows. */
static u32
put_level(rr *r, u32 off, u32 lay, const u8 *src, u32 w, u32 h, u32 bpp)
{
    u32 rb = w * bpp, pitch = lay_pitch(lay, rb);
    for (u32 y = 0; y < h; y++)
        for (u32 xb = 0; xb < rb; xb++)
            vwr8(r, off + lay_addr(lay, pitch, xb, y), src[y * rb + xb]);
    return pitch * lay_rows(lay, h);
}

/* argb[] (w x h) packed in format p into tsrc, little-endian. */
static void
pack_texels(const pk *p, const u32 *argb, u32 w, u32 h)
{
    for (u32 i = 0; i < w * h; i++) {
        u32 v = pk_encode(p, argb[i]);
        for (u32 b = 0; b < p->bpp; b++)
            tsrc[i * p->bpp + b] = (u8) (v >> (8 * b));
    }
}

/* One level of argb[] in format p and the layout tiling gives, in new video memory; its offset. */
static u32
tex_put(rr *r, u32 tiling, const pk *p, const u32 *argb, u32 w, u32 h)
{
    u32 lay = lay_of(tiling, w * p->bpp);
    u32 off = rr_alloc(r, lay_pitch(lay, w * p->bpp) * lay_rows(lay, h) + 2048, 4096);
    pack_texels(p, argb, w, h);
    put_level(r, off, lay, tsrc, w, h, p->bpp);
    return off;
}

/* ---- the reference sampler ---- */

/* A texture level as the doc expands its texels, and its wraps (CLAMP codes) and border. */
typedef struct ctex {
    const u32 *px;
    int        w, h;
    u32        cs, ct;
    int        d3d; /* TXFILTER BORDER_MODE */
    u32        border;
} ctex;

/* texl[] (w x h) of hashed texels representable in p, the ctex over it with wrap 0. */
static void
tex_fill(ctex *t, u32 *dst, u32 w, u32 h, const pk *p, u32 seed)
{
    for (u32 i = 0; i < w * h; i++)
        dst[i] = pk_decode(p, pk_encode(p, texel_hash(seed, i % w, i / w)));
    memset(t, 0, sizeof(*t));
    t->px = dst;
    t->w  = (int) w;
    t->h  = (int) h;
}

/* Texel index i of n under CLAMP code c (Mesa radeonSetTexWrap's GL modes): the texel, or -1 for the border. Codes
   6 and 7 under BORDER_MODE 0 (GL_CLAMP, GL_MIRROR_CLAMP) clamp the coordinate first (clamp_st): a nearest index
   then holds to the edge, a linear one beyond it reads the border. */
static int
wrap_index(const ctex *t, u32 c, int i, int n, int linear)
{
    if (c >= 6 && !t->d3d) {
        if (linear)
            return (i < 0 || i >= n) ? -1 : i;
        return i < 0 ? 0 : i >= n ? n - 1
                                  : i;
    }
    switch (c) {
        case 0: /* GL_REPEAT */
            i %= n;
            return i < 0 ? i + n : i;
        case 1: /* GL_MIRRORED_REPEAT */
            {
                int p = 2 * n;
                i %= p;
                if (i < 0)
                    i += p;
                return i < n ? i : p - 1 - i;
            }
        case 2: /* GL_CLAMP_TO_EDGE */
            return i < 0 ? 0 : i >= n ? n - 1
                                      : i;
        case 3: /* GL_MIRROR_CLAMP_TO_EDGE */
            if (i < 0)
                i = -1 - i;
            return i >= n ? n - 1 : i;
        case 5: /* mirror once, then the border */
        case 7: /* GL_MIRROR_CLAMP_TO_BORDER under BORDER_MODE 1 */
            if (i < 0)
                i = -1 - i;
            return i >= n ? -1 : i;
        default: /* 4; 6 under BORDER_MODE 1: GL_CLAMP_TO_BORDER */
            return (i < 0 || i >= n) ? -1 : i;
    }
}

static float
clamp_st(const ctex *t, u32 c, float s)
{
    if (t->d3d || c < 6)
        return s;
    if (c == 7 && s < 0.0f)
        s = -s;
    return s < 0.0f ? 0.0f : s > 1.0f ? 1.0f
                                      : s;
}

static u32
fetch(const ctex *t, int i, int j)
{
    return (i < 0 || j < 0) ? t->border : t->px[j * t->w + i];
}

static u32
lerp4(u32 c00, u32 c10, u32 c01, u32 c11, float a, float b)
{
    u32 o = 0;
    for (int c = 0; c < 4; c++) {
        float v = (1.0f - a) * (1.0f - b) * (float) CH(c00, c) + a * (1.0f - b) * (float) CH(c10, c)
            + (1.0f - a) * b * (float) CH(c01, c) + a * b * (float) CH(c11, c);
        o |= sat8(v) << (24 - 8 * c);
    }
    return o;
}

/* The texel colour at normalised (s, t): point sampling takes the texel holding the point, bilinear the four
   nearest texel centres weighted by distance (OpenGL 1.2 section 3.8.8). */
static u32
sample(const ctex *t, float s, float tt, int linear)
{
    s  = clamp_st(t, t->cs, s);
    tt = clamp_st(t, t->ct, tt);
    if (!linear) {
        int i = (int) ffloor(s * (float) t->w), j = (int) ffloor(tt * (float) t->h);
        return fetch(t, wrap_index(t, t->cs, i, t->w, 0), wrap_index(t, t->ct, j, t->h, 0));
    }
    float u = s * (float) t->w - 0.5f, v = tt * (float) t->h - 0.5f;
    float fu = ffloor(u), fv = ffloor(v);
    int   i = (int) fu, j = (int) fv;
    int   i0 = wrap_index(t, t->cs, i, t->w, 1), i1 = wrap_index(t, t->cs, i + 1, t->w, 1);
    int   j0 = wrap_index(t, t->ct, j, t->h, 1), j1 = wrap_index(t, t->ct, j + 1, t->h, 1);
    return lerp4(fetch(t, i0, j0), fetch(t, i1, j0), fetch(t, i0, j1), fetch(t, i1, j1), u - fu, v - fv);
}

/* One quad over the whole colour buffer with set 0 from st[] (s0, t0, s1, t1), and want[] t sampled at every
   pixel's centre. */
static void
draw_sampled(rr *r, const t3 *g, const ctex *t, const float *st, int linear)
{
    t3_quad(r, 0.0f, 0.0f, (float) g->cb.w, (float) g->cb.h, 1, st);
    t3_flush(r);
    for (u32 y = 0; y < g->cb.h; y++)
        for (u32 x = 0; x < g->cb.w; x++)
            want[y * g->cb.w + x] = sample(t, at_px(st[0], st[2], x, g->cb.w), at_px(st[1], st[3], y, g->cb.h), linear);
}

/* ---- mip chains ---- */

/* Level i's colour in the solid chains: red, green, blue, yellow, cyan, magenta, grey, white. */
static const u32 lv_color[8] = { 0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00,
                                 0xff00ffff, 0xffff00ff, 0xff808080, 0xffffffff };

static u32
level_dim(u32 l2, u32 i)
{
    return i >= l2 ? 1 : 1u << (l2 - i);
}

/* A 2^lw x 2^lh ARGB8888 chain of levels 0 to last in rows, level i all lv_color[i]; its offset. */
static u32
solid_chain(rr *r, u32 lw, u32 lh, u32 last)
{
    u32 size = 0;
    for (u32 i = 0; i <= last; i++)
        size += lay_pitch(LIN, level_dim(lw, i) * 4) * level_dim(lh, i);
    u32 off = rr_alloc(r, size + 4096, 4096), o = off;
    for (u32 i = 0; i <= last; i++) {
        u32 w = level_dim(lw, i), h = level_dim(lh, i), pitch = lay_pitch(LIN, w * 4);
        for (u32 y = 0; y < h; y++)
            for (u32 x = 0; x < w; x++)
                vwr32(r, o + y * pitch + 4 * x, lv_color[i]);
        o += pitch * h;
    }
    return off;
}

/* A quad of side q at the top left, set 0 over the whole texture; the buffer cleared first, want[] colour v there. */
static void
draw_lod(rr *r, const t3 *g, u32 q, u32 v)
{
    rr_clear(r, &g->cb, pk_encode(g->p, BG));
    t3_quad(r, 0.0f, 0.0f, (float) q, (float) q, 1, st_unit);
    t3_flush(r);
    want_rect(g, 0, 0, q, q, v);
}

/* ======================================================================================================== */
/* E61: the alpha test */

static void
alpha_test(rr *r)
{
    if (!rr_case(r, "rreg-e-alpha-test",
                 "Mesa radeon_reg.h PP_MISC REF_ALPHA [7:0], ALPHA_TEST_OP [10:8], PP_CNTL ALPHA_TEST_ENABLE; 3D doc "
                 "Specular, fog and alpha test"))
        return;
    t3 g;
    if (!t3_open(r, &g, 128, 16, 6, BG))
        return;
    /* texel (u, v): alpha 16v + u, so 0 to 255 against REF_ALPHA 80h, RGB hashed */
    for (u32 i = 0; i < 256; i++)
        texl[i] = (texel_hash(61, i & 15, i >> 4) & 0x00ffffffu) | (i << 24);
    u32 off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    t3_unit(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_stage(r, 0, CB_PASS(0), AB_PASS(0));
    for (u32 op = 0; op < 8; op++) {
        reg(r, PP_MISC, (op << 8) | 0x80);
        reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0) | PP_ALPHA_TEST);
        t3_quad(r, (float) (16 * op), 0.0f, (float) (16 * op + 16), 16.0f, 1, st_unit);
    }
    t3_flush(r);
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 128; x++) {
            u32 op = x >> 4, a = 16 * y + (x & 15), ref = 0x80;
            int pass          = op == 0 ? 0 : op == 1 ? a < ref
                         : op == 2                    ? a <= ref
                         : op == 3                    ? a == ref
                         : op == 4                    ? a >= ref
                         : op == 5                    ? a > ref
                         : op == 6                    ? a != ref
                                                      : 1;
            want[y * 128 + x] = pass ? texl[16 * y + (x & 15)] : BG;
        }
    rr_note(r, "columns of 16 pixels: ALPHA_TEST_OP 0 (fail) to 7 (pass), REF_ALPHA 80h, texel alpha 16v + u");
    t3_check(r, "alpha test ops", &g, 0, ALL, 0);
    t3_close(r);
}

/* E62: anti-aliasing */

/* Pixels in the buffer neither the background nor the drawn colour. */
static u32
count_partial(rr *r, const t3 *g, u32 drawn)
{
    u32 n = 0;
    for (u32 y = 0; y < g->cb.h; y++)
        for (u32 x = 0; x < g->cb.w; x++) {
            u32 v = got_px(r, g, x, y) & 0x00ffffffu;
            n += v != (BG & 0x00ffffffu) && v != (drawn & 0x00ffffffu);
        }
    return n;
}

static void
aa_draw(rr *r, u32 pp, int line)
{
    t3v v[3];
    memset(v, 0, sizeof(v));
    const float xy[3][2] = {
        { 2.0f,  3.0f  },
        { 61.0f, 17.0f },
        { 9.0f,  60.0f }
    };
    for (u32 k = 0; k < 3; k++) {
        v[k].x = xy[k][0];
        v[k].y = xy[k][1];
        v[k].w = 1.0f;
        v[k].c = 0xffffffff;
    }
    reg(r, PP_CNTL, pp);
    if (line) { /* Mesa radeon_state_init.c: solid pattern, width 1.0 */
        reg(r, RE_LINE_PATTERN, 0x0001ffff);
        reg(r, RE_LINE_STATE, 1u << 8);
        reg(r, SE_LINE_WIDTH, 0x10);
    }
    t3_draw(r, VTX_Z | VTX_W0 | VTX_PKCOLOR, line ? PRIM_LINES : PRIM_TRIS, v, line ? 2 : 3);
    t3_flush(r);
}

static void
anti_alias(rr *r)
{
    if (!rr_case(r, "rreg-e-anti-alias",
                 "Mesa radeon_reg.h PP_CNTL ANTI_ALIAS [25:24] (1 lines, 2 polygons), radeon_state.c GL_LINE_SMOOTH "
                 "and GL_POLYGON_SMOOTH: edge pixels get their coverage, each code its own primitives"))
        return;
    t3 g;
    if (!t3_open(r, &g, 64, 64, 6, BG))
        return;
    /* white over the background, blended by source alpha (GL codes, Mesa), as coverage would be applied */
    reg(r, RB3D_CNTL, (6 << 10) | 1);
    reg(r, RB3D_BLENDCNTL, 0x27260000);
    rr_note(r, "no source gives the chip's samples or rounding; the model weighs the alpha by gfx3d's 4x4 grid "
               "(G35); the checks ask for edge pixels between the background and the colour, under alpha blending");
    aa_draw(r, 0, 0);
    rr_check(r, "polygon, ANTI_ALIAS 0: pixels between background and colour", 0, count_partial(r, &g, 0xffffffff));
    rr_clear(r, &g.cb, BG);
    aa_draw(r, PP_AA(2), 0);
    u32 n = count_partial(r, &g, 0xffffffff);
    rr_info(r, "polygon, ANTI_ALIAS 2: partial pixels", n);
    rr_check(r, "polygon, ANTI_ALIAS 2: some edge pixels partial", 1, n > 0);
    rr_clear(r, &g.cb, BG);
    aa_draw(r, PP_AA(1), 1);
    n = count_partial(r, &g, 0xffffffff);
    rr_info(r, "line, ANTI_ALIAS 1: partial pixels", n);
    rr_check(r, "line, ANTI_ALIAS 1: some pixels partial", 1, n > 0);
    rr_clear(r, &g.cb, BG);
    aa_draw(r, PP_AA(2), 1);
    rr_check(r, "line, ANTI_ALIAS 2: pixels between background and colour", 0, count_partial(r, &g, 0xffffffff));
    rr_clear(r, &g.cb, BG);
    aa_draw(r, PP_AA(1), 0);
    rr_check(r, "polygon, ANTI_ALIAS 1: pixels between background and colour", 0, count_partial(r, &g, 0xffffffff));
    t3_close(r);
}

/* E65: MAG_FILTER, MIN_FILTER and the mip filters */

static void
filters(rr *r)
{
    if (!rr_case(r, "rreg-e-filter",
                 "Mesa radeon_reg.h, radeon_tex.c radeonSetTexFilter: MAG_FILTER, MIN_FILTER 0-3, 6, 7; 3D doc "
                 "Filters, LOD and wraps"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    /* an 8x8 texture magnified twice: nearest, then linear (weights 1/4, 3/4 at the pixel centres) */
    tex_fill(&t, texl, 8, 8, &pk_8888, 65);
    u32 off = tex_put(r, 0, &pk_8888, texl, 8, 8);
    t3_one(r, 0, TXL_MIN(1), 6 | TXF_ALPHA | TXF_SIZE(3, 3), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "MAG nearest, x2", &g, 0, ALL, 0);
    reg(r, PP_TXFILTER(0), TXL_MAG_LINEAR);
    draw_sampled(r, &g, &t, st_unit, 1);
    t3_check(r, "MAG linear, x2", &g, LIN_TOL, ALL, 0);

    /* a 32x32 level 0 alone at LOD 1: columns of texels P and Q in turn, each pixel centre between two columns */
    const u32 pq[2] = { 0xff2060a0, 0x80e0a020 };
    for (u32 i = 0; i < 32 * 32; i++)
        texl[i] = pq[i & 1];
    off = tex_put(r, 0, &pk_8888, texl, 32, 32);
    t3_unit(r, 0, TXL_MIN(1), 6 | TXF_ALPHA | TXF_SIZE(5, 5), rr_mc(r, off));
    draw_lod(r, &g, 16, 0);
    for (u32 i = 0; i < 256; i++)
        want[i] = argb_of((0xff + 0x80 + 1) / 2, (0x20 + 0xe0) / 2, (0x60 + 0xa0) / 2, (0xa0 + 0x20) / 2);
    t3_check(r, "MIN linear at LOD 1: the two columns' mean", &g, LIN_TOL, ALL, 0);
    reg(r, PP_TXFILTER(0), TXL_MAG_LINEAR | TXL_MIN(0));
    draw_lod(r, &g, 16, 0);
    u32 mixed = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 16; x++) {
            u32 v = rr_px(r, &g.cb, x, y);
            mixed += v != pq[0] && v != pq[1];
        }
    rr_check(r, "MIN nearest at LOD 1: pixels not one texel", 0, mixed);

    /* solid levels: a 32x32 chain at LOD 1 exactly, each mip filter gives level 1 */
    off                              = solid_chain(r, 5, 5, 5);
    const u32                min[4]  = { 2, 3, 6, 7 };
    static const char *const at1[4]  = { "MIN 2 at LOD 1: level 1", "MIN 3 at LOD 1: level 1",
                                         "MIN 6 at LOD 1: level 1", "MIN 7 at LOD 1: level 1" };
    static const char *const at12[4] = { "MIN 2 at LOD 1.245: level 1", "MIN 3 at LOD 1.245: level 1",
                                         "MIN 6 at LOD 1.245: pixels off levels 1-2",
                                         "MIN 7 at LOD 1.245: pixels off levels 1-2" };
    static const char *const px12[4] = { "", "", "MIN 6 at LOD 1.245: pixel (8, 8)",
                                         "MIN 7 at LOD 1.245: pixel (8, 8)" };
    for (u32 k = 0; k < 4; k++) {
        t3_unit(r, 0, TXL_MIN(min[k]) | TXL_MAXMIP(5), 6 | TXF_SIZE(5, 5), rr_mc(r, off));
        draw_lod(r, &g, 16, lv_color[1]);
        t3_check(r, at1[k], &g, LIN_TOL, ALL, 0);
    }
    /* a 64x64 chain on 27 pixels, LOD log2(64/27) = 1.245: the nearest mip is level 1; the linear mips lie
       between level 1 (green) and level 2 (blue) */
    off = solid_chain(r, 6, 6, 6);
    for (u32 k = 0; k < 4; k++) {
        t3_unit(r, 0, TXL_MIN(min[k]) | TXL_MAXMIP(6), 6 | TXF_SIZE(6, 6), rr_mc(r, off));
        rr_clear(r, &g.cb, pk_encode(g.p, BG));
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, (const float[]) { 0.0f, 0.0f, 16.0f / 27.0f, 16.0f / 27.0f });
        t3_flush(r);
        if (k < 2) {
            want_rect(&g, 0, 0, 16, 16, lv_color[1]);
            t3_check(r, at12[k], &g, LIN_TOL, ALL, 0);
        } else {
            u32 outside = 0;
            for (u32 y = 0; y < 16; y++)
                for (u32 x = 0; x < 16; x++) {
                    u32 v = got_px(r, &g, x, y);
                    outside += !(CH(v, 2) > 0 && CH(v, 2) < 255 && CH(v, 3) > 0 && CH(v, 3) < 255);
                }
            rr_info(r, px12[k], got_px(r, &g, 8, 8));
            rr_check(r, at12[k], 0, outside);
        }
    }
    t3_close(r);
}

/* E66: anisotropic filtering */

static void
aniso(rr *r)
{
    if (!rr_case(r, "rreg-e-aniso",
                 "Mesa radeon_tex.c radeonSetTexMaxAnisotropy, MIN 8-11 for EXT_texture_filter_anisotropic: LOD "
                 "log2(Pmax / N), N = min(ceil(Pmax / Pmin), MAX_ANISO)"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    /* a 64x16 chain of solid levels on a 16x16 quad: 4 texels a pixel across, 1 down */
    u32 off = solid_chain(r, 6, 4, 6);
    const struct {
        u32         filter, level;
        const char *what;
    } k[8] = {
        { TXL_MIN(2) | TXL_ANISO(0),  2, "MIN 2, 1:1: level 2 (LOD of the major axis)"                     },
        { TXL_MIN(10) | TXL_ANISO(2), 0, "MIN 10, MAX_ANISO 4:1: level 0"                                  },
        { TXL_MIN(10) | TXL_ANISO(1), 1, "MIN 10, MAX_ANISO 2:1: level 1"                                  },
        { TXL_MIN(8) | TXL_ANISO(2),  0, "MIN 8 (no mips), MAX_ANISO 4:1: level 0"                         },
        { TXL_MIN(10) | TXL_ANISO(0), 2, "MIN 10, MAX_ANISO 1:1: level 2"                                  },
        { TXL_MIN(10) | TXL_ANISO(4), 0, "MIN 10, MAX_ANISO 16:1: level 0 (N held to Pmax / Pmin, 4)"      },
        { TXL_MIN(11) | TXL_ANISO(2), 0, "MIN 11 (linear mips), MAX_ANISO 4:1: level 0"                    },
        { TXL_MIN(2) | TXL_ANISO(2),  2, "MIN 2, MAX_ANISO 4:1: level 2 (Mesa's plain codes on cube maps)" },
    };
    for (u32 i = 0; i < 8; i++) {
        t3_one(r, 0, k[i].filter | TXL_MAXMIP(6), 6 | TXF_SIZE(6, 4), rr_mc(r, off));
        draw_lod(r, &g, 16, lv_color[k[i].level]);
        t3_check(r, k[i].what, &g, 1, ALL, 0);
    }
    /* the taps: level 0 of columns 10h, 10h, 10h and F0h red in turn at 4:1; the footprint rule's four samples a
       texel apart read their mean, 48h, but no source gives the chip's taps, spacing or weights */
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 64; x++)
            vwr32(r, off + y * lay_pitch(LIN, 64 * 4) + 4 * x, ((x & 3) == 3) ? 0xfff00000 : 0xff100000);
    t3_one(r, 0, TXL_MIN(10) | TXL_ANISO(2) | TXL_MAXMIP(6), 6 | TXF_SIZE(6, 4), rr_mc(r, off));
    draw_lod(r, &g, 16, 0xff480000);
    rr_info(r, "MIN 10, MAX_ANISO 4:1 over level 0's columns: pixel (8, 8) (footprint rule ff480000)",
            got_px(r, &g, 8, 8));
    t3_close(r);
}

/* E67: LOD bias and LOD selection */

static void
lod_bias(rr *r)
{
    if (!rr_case(r, "rreg-e-lod-bias",
                 "Mesa radeon_tex.c GL_TEXTURE_LOD_BIAS: [0,4] on 0-127, [-1,0] on -128-0; GL nearest-mip level "
                 "ceil(LOD + 0.5) - 1"))
        return;
    t3 g;
    if (!t3_open(r, &g, 32, 32, 6, BG))
        return;
    u32 off = solid_chain(r, 5, 5, 5);
    const struct {
        u32         quad, bias, level;
        const char *what;
    } k[6] = {
        { 32, 0x00, 0, "LOD 0, bias 0: level 0"          },
        { 32, 0x20, 1, "LOD 0, bias +1.008: level 1"     },
        { 32, 0x40, 2, "LOD 0, bias +2.016: level 2"     },
        { 16, 0x00, 1, "LOD 1 (2:1), bias 0: level 1"    },
        { 8,  0x80, 1, "LOD 2 (4:1), bias -1.0: level 1" },
        { 4,  0x00, 3, "LOD 3 (8:1), bias 0: level 3"    },
    };
    for (u32 i = 0; i < 6; i++) {
        t3_one(r, 0, TXL_MIN(2) | TXL_BIAS(k[i].bias) | TXL_MAXMIP(5), 6 | TXF_SIZE(5, 5), rr_mc(r, off));
        draw_lod(r, &g, k[i].quad, lv_color[k[i].level]);
        t3_check(r, k[i].what, &g, 1, ALL, 0);
    }
    t3_close(r);
}

/* E68: MAX_MIP_LEVEL */

static void
max_mip(rr *r)
{
    if (!rr_case(r, "rreg-e-max-mip",
                 "Mesa radeon_texstate.c: MAX_MIP_LEVEL [19:16] the last level (level count - 1); 3D doc Filters"))
        return;
    t3 g;
    if (!t3_open(r, &g, 8, 8, 6, BG))
        return;
    u32                      off       = solid_chain(r, 5, 5, 5);
    const u32                maxmip[4] = { 0, 1, 2, 5 }, level[4] = { 0, 1, 2, 3 };
    static const char *const what[4] = { "LOD 3, MAX_MIP_LEVEL 0: level 0", "LOD 3, MAX_MIP_LEVEL 1: level 1",
                                         "LOD 3, MAX_MIP_LEVEL 2: level 2", "LOD 3, MAX_MIP_LEVEL 5: level 3" };
    for (u32 i = 0; i < 4; i++) {
        t3_one(r, 0, TXL_MIN(2) | TXL_MAXMIP(maxmip[i]), 6 | TXF_SIZE(5, 5), rr_mc(r, off));
        draw_lod(r, &g, 4, lv_color[level[i]]);
        t3_check(r, what[i], &g, 1, ALL, 0);
    }
    t3_close(r);
}

/* E69, E70, E71: wraps, mirrors, clamps and the border colour */

static void
wrap_draw(rr *r, const t3 *g, ctex *t, u32 cs, u32 ct, int d3d, const float *st, int linear, u32 off,
          const char *what, u32 tol)
{
    t->cs  = cs;
    t->ct  = ct;
    t->d3d = d3d;
    t3_unit(r, 0, TXL_CLAMP(cs, ct) | (d3d ? TXL_BORDER_D3D : 0) | (linear ? TXL_MAG_LINEAR | TXL_MIN(1) : 0),
            6 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    draw_sampled(r, g, t, st, linear);
    t3_check(r, what, g, tol, ALL, 0);
}

static void
wrap(rr *r)
{
    if (!rr_case(r, "rreg-e-wrap",
                 "Mesa radeon_tex.c radeonSetTexWrap: CLAMP 0 GL_REPEAT, 2 GL_CLAMP_TO_EDGE, per S and T"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 48, 48, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 69);
    u32 off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    t3_stage(r, 0, CB_PASS(0), AB_PASS(0));
    reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0));
    const float st[4] = { -1.0f, -1.0f, 2.0f, 2.0f };
    wrap_draw(r, &g, &t, 0, 0, 0, st, 0, off, "S repeat, T repeat", 0);
    wrap_draw(r, &g, &t, 2, 2, 0, st, 0, off, "S clamp to edge, T clamp to edge", 0);
    wrap_draw(r, &g, &t, 0, 2, 0, st, 0, off, "S repeat, T clamp to edge", 0);
    wrap_draw(r, &g, &t, 2, 0, 0, st, 0, off, "S clamp to edge, T repeat", 0);
    t3_close(r);
}

static void
wrap_mirror(rr *r)
{
    if (!rr_case(r, "rreg-e-wrap-mirror",
                 "Mesa radeon_tex.c radeonSetTexWrap: CLAMP 1 GL_MIRRORED_REPEAT, 3 GL_MIRROR_CLAMP_TO_EDGE, 6 "
                 "GL_CLAMP, 7 GL_MIRROR_CLAMP (BORDER_MODE 0); ATI's XP Direct3D driver: MIRRORONCE as 3 under "
                 "BORDER_MODE 1 (InitD3DDevice, decompiled)"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 64, 64, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 70);
    t.border = 0xc0123456;
    u32 off  = tex_put(r, 0, &pk_8888, texl, 16, 16);
    t3_stage(r, 0, CB_PASS(0), AB_PASS(0));
    reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0));
    reg(r, PP_BORDER_COLOR(0), t.border);
    const float near[4] = { -2.0f, -2.0f, 2.0f, 2.0f }, lin[4] = { -0.5f, -0.5f, 1.5f, 1.5f };
    wrap_draw(r, &g, &t, 1, 1, 0, near, 0, off, "mirror, nearest", 0);
    wrap_draw(r, &g, &t, 3, 3, 0, near, 0, off, "mirror once, clamp to edge, nearest", 0);
    wrap_draw(r, &g, &t, 3, 3, 1, near, 0, off, "mirror once, clamp to edge, BORDER_MODE 1 (MIRRORONCE), nearest", 0);
    wrap_draw(r, &g, &t, 6, 6, 0, near, 0, off, "GL clamp, nearest: the edge", 0);
    wrap_draw(r, &g, &t, 7, 7, 0, near, 0, off, "GL mirror clamp, nearest", 0);
    wrap_draw(r, &g, &t, 1, 1, 0, lin, 1, off, "mirror, linear x2", LIN_TOL);
    wrap_draw(r, &g, &t, 3, 3, 0, lin, 1, off, "mirror once, clamp to edge, linear x2", LIN_TOL);
    wrap_draw(r, &g, &t, 6, 6, 0, lin, 1, off, "GL clamp, linear x2: half the border at the edge", LIN_TOL);
    wrap_draw(r, &g, &t, 7, 7, 0, lin, 1, off, "GL mirror clamp, linear x2", LIN_TOL);
    t3_close(r);
}

static void
border(rr *r)
{
    if (!rr_case(r, "rreg-e-border",
                 "Mesa radeon_tex.c: GL_CLAMP_TO_BORDER is CLAMP 6 with BORDER_MODE (D3D) [31], "
                 "GL_MIRROR_CLAMP_TO_BORDER 7 with it; radeonPackColor PP_BORDER_COLOR_n ARGB8888; 3D doc CLAMP "
                 "codes 4, 5"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 64, 64, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 71);
    u32       off        = tex_put(r, 0, &pk_8888, texl, 16, 16);
    const u32 borders[3] = { 0xc0123456, 0x80fedcba, 0xff40c080 };
    rr_pkt0(r, PP_BORDER_COLOR(0), 3, borders);
    const float              near[4]      = { -0.5f, -0.5f, 1.5f, 1.5f };
    static const char *const unit_what[3] = { "unit 0, CLAMP 4: its border", "unit 1, CLAMP 4: its border",
                                              "unit 2, CLAMP 4: its border" };
    for (u32 n = 0; n < 3; n++) {
        t.cs = t.ct = 4;
        t.d3d       = 0;
        t.border    = borders[n];
        t3_one(r, n, TXL_CLAMP(4, 4), 6 | TXF_ALPHA | TXF_SIZE(4, 4) | TXF_ROUTE(0), rr_mc(r, off));
        draw_sampled(r, &g, &t, near, 0);
        t3_check(r, unit_what[n], &g, 0, ALL, 0);
    }
    t.border = borders[0];
    t3_stage(r, 0, CB_PASS(0), AB_PASS(0));
    reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0));
    wrap_draw(r, &g, &t, 6, 6, 1, near, 0, off, "CLAMP 6, BORDER_MODE 1 (GL_CLAMP_TO_BORDER), nearest", 0);
    wrap_draw(r, &g, &t, 6, 6, 0, near, 0, off, "CLAMP 6, BORDER_MODE 0 (GL_CLAMP), nearest: the edge", 0);
    wrap_draw(r, &g, &t, 5, 5, 0, near, 0, off, "CLAMP 5: mirror once, then the border", 0);
    wrap_draw(r, &g, &t, 5, 5, 1, near, 0, off, "CLAMP 5, BORDER_MODE 1: mirror once, then the border", 0);
    wrap_draw(r, &g, &t, 7, 7, 1, near, 0, off, "CLAMP 7, BORDER_MODE 1 (GL_MIRROR_CLAMP_TO_BORDER), nearest", 0);
    wrap_draw(r, &g, &t, 4, 4, 0, near, 1, off, "CLAMP 4, linear x2: blended with the border", LIN_TOL);
    wrap_draw(r, &g, &t, 5, 5, 0, near, 1, off, "CLAMP 5, linear x2: mirror once, blended with the border", LIN_TOL);
    wrap_draw(r, &g, &t, 6, 6, 1, near, 1, off, "CLAMP 6, BORDER_MODE 1, linear x2", LIN_TOL);
    wrap_draw(r, &g, &t, 7, 7, 1, near, 1, off, "CLAMP 7, BORDER_MODE 1, linear x2", LIN_TOL);
    t3_close(r);
}

/* E72: WRAPEN_S, WRAPEN_T */

static void
wrapen(rr *r)
{
    if (!rr_case(r, "rreg-e-wrapen",
                 "Mesa radeon_reg.h WRAPEN_S [22], WRAPEN_T [26]; as Direct3D's D3DRS_WRAPn: the short way round"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 8, 8, 6, BG))
        return;
    rr_note(r, "the doc says no driver sets WRAPEN; its meaning is taken from the name and Direct3D's texture wrap: "
               "S from 0.875 to 0.125 runs through 1.0 when set");
    tex_fill(&t, texl, 32, 32, &pk_8888, 72);
    u32 off = tex_put(r, 0, &pk_8888, texl, 32, 32);
    t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(5, 5), rr_mc(r, off));
    /* S: left 0.875, right 0.125; T: 0 to 0.25 */
    const float st[4] = { 0.875f, 0.0f, 0.125f, 0.25f };
    draw_sampled(r, &g, &t, st, 0);
    t3_check(r, "WRAPEN_S clear: S runs 0.875 down to 0.125", &g, 0, ALL, 0);
    reg(r, PP_TXFILTER(0), TXL_WRAPEN_S);
    const float st_wrap[4] = { 0.875f, 0.0f, 1.125f, 0.25f };
    draw_sampled(r, &g, &t, st, 0);
    for (u32 y = 0; y < 8; y++)
        for (u32 x = 0; x < 8; x++)
            want[y * 8 + x] = sample(&t, at_px(st_wrap[0], st_wrap[2], x, 8), at_px(st_wrap[1], st_wrap[3], y, 8), 0);
    t3_check(r, "WRAPEN_S set: S runs 0.875 up through 1.0 to 1.125", &g, 0, ALL, 0);
    reg(r, PP_TXFILTER(0), TXL_WRAPEN_T);
    const float tt[4] = { 0.0f, 0.875f, 0.25f, 0.125f }, tt_wrap[4] = { 0.0f, 0.875f, 0.25f, 1.125f };
    draw_sampled(r, &g, &t, tt, 0);
    for (u32 y = 0; y < 8; y++)
        for (u32 x = 0; x < 8; x++)
            want[y * 8 + x] = sample(&t, at_px(tt_wrap[0], tt_wrap[2], x, 8), at_px(tt_wrap[1], tt_wrap[3], y, 8), 0);
    t3_check(r, "WRAPEN_T set: T runs 0.875 up through 1.0 to 1.125", &g, 0, ALL, 0);
    t3_close(r);
}

/* ---- YUV ---- */

/* BT.601 studio-swing YCbCr to RGB, xf86-video-ati 6.13.1 radeon_textured_video.c's coefficients. */
static u32
yuv_rgb(int y, int u, int v)
{
    float yy = 1.1643f * (float) (y - 16);
    float rr = yy + 1.5960f * (float) (v - 128);
    float gg = yy - 0.3918f * (float) (u - 128) - 0.8129f * (float) (v - 128);
    float bb = yy + 2.0172f * (float) (u - 128);
    return argb_of(255, sat8(rr), sat8(gg), sat8(bb));
}

/* Y, U, V of pure red, blue, green and mid grey (the unit tests' red and blue). */
static const u8 yuv_set[4][3] = {
    { 81,  90,  240 },
    { 41,  240, 110 },
    { 145, 54,  34  },
    { 126, 128, 128 }
};

/* A 16x16 4:2:2 texture in rows (32 bytes), pair p of row v the colour (p + v) & 3 of yuv_set or, with odd set, the
   pairs in turn red and blue; byte order VYUY422 (Y0 U Y1 V) or YVYU422 (U Y0 V Y1); its offset. */
static u32
yuv422_put(rr *r, u32 format, int two)
{
    for (u32 v = 0; v < 16; v++)
        for (u32 p = 0; p < 8; p++) {
            const u8 *c = yuv_set[two ? (p & 1) : ((p + v) & 3)];
            u8       *o = &tsrc[v * 32 + p * 4];
            if (format == 10) {
                o[0] = c[0];
                o[1] = c[1];
                o[2] = c[0];
                o[3] = c[2];
            } else {
                o[0] = c[1];
                o[1] = c[0];
                o[2] = c[2];
                o[3] = c[0];
            }
        }
    u32 off = rr_alloc(r, 4096, 4096);
    put_level(r, off, LIN, tsrc, 16, 16, 2);
    return off;
}

static void
yuv_rgb_case(rr *r)
{
    if (!rr_case(r, "rreg-e-yuv-rgb",
                 "Mesa radeon_reg.h TXFILTER YUV_TO_RGB [20], radeon_tex.h (YCBCR with YUV_TO_RGB); xf86-video-ati "
                 "radeon_textured_videofuncs.c; BT.601 per radeon_textured_video.c"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "the chip's matrix is open (3D doc): RGB within 24 of BT.601; red, blue, green and grey pairs");
    for (u32 f = 10; f <= 11; f++) {
        u32 off = yuv422_put(r, f, 0);
        t3_one(r, 0, TXL_YUV_RGB, f | TXF_SIZE(4, 4), rr_mc(r, off));
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
        t3_flush(r);
        for (u32 y = 0; y < 16; y++)
            for (u32 x = 0; x < 16; x++) {
                const u8 *c      = yuv_set[((x >> 1) + y) & 3];
                want[y * 16 + x] = yuv_rgb(c[0], c[1], c[2]);
            }
        t3_check(r, f == 10 ? "VYUY422 with YUV_TO_RGB" : "YVYU422 with YUV_TO_RGB", &g, 24, ALL, 0);
    }
    /* without YUV_TO_RGB no conversion: the red, blue and green pairs are not their RGB colours */
    u32 off = yuv422_put(r, 10, 0);
    t3_one(r, 0, 0, 10 | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    u32 converted = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 16; x++) {
            const u8 *c = yuv_set[((x >> 1) + y) & 3];
            if (c == yuv_set[3])
                continue;
            converted += count_off(r, &g, x, y, x + 1, y + 1, yuv_rgb(c[0], c[1], c[2]), 24) == 0;
        }
    rr_info(r, "VYUY422 without YUV_TO_RGB: pixel (0, 0) (red's Y, U, V)", got_px(r, &g, 0, 0));
    rr_check(r, "VYUY422 without YUV_TO_RGB: colour pixels converted anyway", 0, converted);
    t3_close(r);
}

static void
yuv_temp(rr *r)
{
    if (!rr_case(r, "rreg-e-yuv-temp",
                 "Mesa radeon_reg.h TXFILTER YUV_TEMPERATURE [21]: 0 cool, 1 hot, a different conversion"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "the doc names the two temperatures only: the check asks that hot and cool differ on the same texels");
    u32 off = yuv422_put(r, 10, 0);
    u32 cool[4];
    t3_one(r, 0, TXL_YUV_RGB, 10 | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    for (u32 i = 0; i < 16 * 16; i++)
        texl[i] = got_px(r, &g, i & 15, i >> 4);
    for (u32 k = 0; k < 4; k++)
        cool[k] = texl[2 * k];
    reg(r, PP_TXFILTER(0), TXL_YUV_RGB | TXL_YUV_HOT);
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    u32 differ = 0;
    for (u32 i = 0; i < 16 * 16; i++)
        differ += got_px(r, &g, i & 15, i >> 4) != texl[i];
    for (u32 k = 0; k < 4; k++) {
        rr_note(r, "pair colour %u: cool %08x hot %08x", k, cool[k], got_px(r, &g, 2 * k, 0));
    }
    rr_info(r, "pixels that differ between cool and hot", differ);
    rr_check(r, "YUV_TEMPERATURE changes the conversion", 1, differ > 0);
    t3_close(r);
}

/* E81: 4:2:2 chroma per texel pair */

static void
yuv422_chroma(rr *r)
{
    if (!rr_case(r, "rreg-e-yuv422-chroma",
                 "xf86-video-ati radeon_textured_videofuncs.c VYUY422: a pair's U and V are its even texel's; the odd "
                 "texel's chroma (own pair or interpolated) is open"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    u32 off = yuv422_put(r, 10, 1);
    t3_one(r, 0, TXL_YUV_RGB, 10 | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    for (u32 i = 0; i < 256; i++) {
        u32       x = i & 15;
        const u8 *c = yuv_set[(x >> 1) & 1];
        want[i]     = yuv_rgb(c[0], c[1], c[2]);
        skip[i]     = x & 1;
    }
    t3_check(r, "even texels: their pair's colour", &g, 24, ALL, 1);
    u32 own = 0, between = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 1; x < 15; x += 2) {
            const u8 *c = yuv_set[(x >> 1) & 1], *n = yuv_set[((x >> 1) + 1) & 1];
            own += count_off(r, &g, x, y, x + 1, y + 1, yuv_rgb(c[0], c[1], c[2]), 24) == 0;
            u32 mid = yuv_rgb(c[0], (c[1] + n[1]) / 2, (c[2] + n[2]) / 2);
            between += count_off(r, &g, x, y, x + 1, y + 1, mid, 24) == 0;
        }
    rr_info(r, "odd texels with their own pair's chroma (of 112)", own);
    rr_info(r, "odd texels with the chroma between their pair's and the next (of 112)", between);
    t3_close(r);
}

/* E73's planar sibling, E109: planar U and V at their own units' texels */

static void
planar_limits(rr *r)
{
    if (!rr_case(r, "rreg-e-planar-limits",
                 "xf86-video-ati radeon_textured_videofuncs.c planar path: PLANAR_YUV, units 1 and 2 sample U and V "
                 "with their own size (TEX_SIZE) from set 1, each LINEAR in its own unit"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "Y 16x16 of 2x2 blocks red and blue in turn; U and V 8x16 (4:2:2 planar), then 8x8 (4:2:0, the X "
               "server's YV12), nearest; then 8x8 with every unit linear as X sets it, U and V bilinear in their own "
               "planes; RGB within 24 of BT.601");
    const struct {
        u32         ch, filter;
        const char *what;
    } pass[3] = {
        { 16, 0,                           "4:2:2 planar (U, V 8x16)"                                        },
        { 8,  0,                           "4:2:0 planar (U, V 8x8)"                                         },
        { 8,  TXL_MAG_LINEAR | TXL_MIN(1), "4:2:0 linear (the X server's YV12): U and V at their own texels" },
    };
    for (u32 k = 0; k < 3; k++) {
        u32  ch = pass[k].ch, sy = ch == 8, base = rr_alloc(r, 3 * 4096, 4096);
        ctex uv = { texl, 8, (int) ch, 2, 2, 0, 0 }; /* U in red, V in green, clamped to the last texel */
        for (u32 y = 0; y < 16; y++)
            for (u32 x = 0; x < 16; x++) {
                const u8 *c = yuv_set[((x >> 1) + (y >> sy)) & 1];
                vwr8(r, base + y * 64 + x, c[0]);
                texl[(y >> sy) * 8 + (x >> 1)] = argb_of(255, c[1], c[2], 0);
            }
        for (u32 y = 0; y < ch; y++)
            for (u32 x = 0; x < 8; x++) {
                vwr8(r, base + 4096 + y * 64 + x, (u8) CH(texl[y * 8 + x], 1));
                vwr8(r, base + 8192 + y * 64 + x, (u8) CH(texl[y * 8 + x], 2));
            }
        for (u32 y = 0; y < 16; y++)
            for (u32 x = 0; x < 16; x++) {
                const u32 c      = sample(&uv, at_px(0.0f, 1.0f, x, 16), at_px(0.0f, 1.0f, y, 16), pass[k].filter != 0);
                want[y * 16 + x] = yuv_rgb(yuv_set[((x >> 1) + (y >> sy)) & 1][0], (int) CH(c, 1), (int) CH(c, 2));
            }
        for (u32 n = 0; n < 3; n++) {
            t3_unit(r, n, TXL_CLAMP(2, 2) | pass[k].filter | (n ? 0 : TXL_YUV_RGB),
                    8 | TXF_NPOT | TXF_ROUTE(n ? 1 : 0), rr_mc(r, base + 4096 * n));
            reg(r, PP_TEX_SIZE(n), n ? (7 | ((ch - 1) << 16)) : (15 | (15u << 16)));
            reg(r, PP_TEX_PITCH(n), 64 - 32);
            t3_stage(r, n, 0x00802800, 0x00800500); /* C = T0, as X's every planar stage */
        }
        reg(r, PP_CNTL, PP_TEX(0) | PP_TEX(1) | PP_TEX(2) | PP_BLEND(0) | PP_BLEND(1) | PP_BLEND(2) | PP_PLANAR_YUV);
        const float st[8] = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f };
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 2, st);
        t3_flush(r);
        t3_check(r, pass[k].what, &g, 24, ALL, 0);
    }
    t3_close(r);
}

/* ---- texel formats ---- */

/* E75 */
static void
tex_565_8888(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-565-8888",
                 "Mesa radeon_reg.h TXFORMAT 4 RGB565, 6 ARGB8888 (B in byte 0), radeon_tex.h; ALPHA_IN_MAP"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 32, 16, 4, BG))
        return;
    tex_fill(&t, texl, 32, 16, &pk_565, 75);
    u32 off = tex_put(r, 0, &pk_565, texl, 32, 16);
    t3_one(r, 0, 0, 4 | TXF_SIZE(5, 4), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "RGB565 32x16 into RGB565", &g, 0, ALL, 0);
    t3_close(r);
    if (!t3_open(r, &g, 32, 16, 6, BG))
        return;
    tex_fill(&t, texl, 32, 16, &pk_8888, 76);
    off = tex_put(r, 0, &pk_8888, texl, 32, 16);
    t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(5, 4), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "ARGB8888 32x16 with ALPHA_IN_MAP into ARGB8888", &g, 0, ALL, 0);
    t3_close(r);
}

/* E78 */
static void
tex_i8_ai88_332(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-i8-ai88-332",
                 "Mesa radeon_tex.h: I8 with ALPHA_IN_MAP for GL_INTENSITY, without for GL_LUMINANCE "
                 "(radeon_texstate.c: the chip does not force alpha 1 there); AI88 L in byte 0; RGB332"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    for (u32 i = 0; i < 256; i++)
        tsrc[i] = (u8) texel_hash(78, i & 15, i >> 4);
    u32 off = rr_alloc(r, 4096, 4096);
    put_level(r, off, LIN, tsrc, 16, 16, 1);
    for (u32 i = 0; i < 256; i++)
        want[i] = tsrc[i] * 0x01010101u;
    t3_one(r, 0, 0, 0 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    t3_check(r, "I8 with ALPHA_IN_MAP: (I, I, I, I)", &g, 0, ALL, 0);
    reg(r, PP_TXFORMAT(0), 0 | TXF_SIZE(4, 4));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    t3_check(r, "I8 without ALPHA_IN_MAP: RGB I", &g, 0, RGB, 0);
    u32 forced = 0;
    for (u32 i = 0; i < 256; i++)
        forced += tsrc[i] != 0xff && CH(got_px(r, &g, i & 15, i >> 4), 0) == 0xff;
    rr_info(r, "I8 without ALPHA_IN_MAP: alpha of pixel (0, 0)", CH(got_px(r, &g, 0, 0), 0));
    rr_note(r, "the 3D doc's table gives alpha 1 here; Mesa's comment says the chip does not force it for I8");
    rr_check(r, "I8 without ALPHA_IN_MAP: pixels whose alpha was forced to FFh", 0, forced);

    /* AI88: luminance in byte 0, alpha in byte 1 (Mesa LA_UNORM8) */
    for (u32 i = 0; i < 256; i++) {
        u32 h           = texel_hash(781, i & 15, i >> 4);
        tsrc[2 * i]     = (u8) h;
        tsrc[2 * i + 1] = (u8) (h >> 8);
        want[i]         = argb_of((h >> 8) & 255, h & 255, h & 255, h & 255);
    }
    off = rr_alloc(r, 4096, 4096);
    put_level(r, off, LIN, tsrc, 16, 16, 2);
    t3_one(r, 0, 0, 1 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    t3_check(r, "AI88 with ALPHA_IN_MAP: (L, L, L, A)", &g, 0, ALL, 0);
    t3_close(r);

    ctex t;
    if (!t3_open(r, &g, 16, 16, 7, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_332, 782);
    off = tex_put(r, 0, &pk_332, texl, 16, 16);
    t3_one(r, 0, 0, 2 | TXF_SIZE(4, 4), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "RGB332 into RGB332", &g, 0, ALL, 0);
    t3_close(r);
}

/* E79 */
static void
tex_y8(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-y8", "xf86-video-ati radeon_reg.h TXFORMAT 8 Y8, radeon_textured_videofuncs.c; "
                                     "3D doc: (Y, Y, Y, 1)"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    for (u32 i = 0; i < 256; i++) {
        tsrc[i] = (u8) texel_hash(79, i & 15, i >> 4);
        want[i] = 0xff000000u | tsrc[i] * 0x010101u;
    }
    u32 off = rr_alloc(r, 4096, 4096);
    put_level(r, off, LIN, tsrc, 16, 16, 1);
    t3_one(r, 0, 0, 8 | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    t3_check(r, "Y8: (Y, Y, Y, 1)", &g, 0, ALL, 0);
    t3_close(r);
}

/* ---- DXT ---- */

static u32
mixc(u32 a, u32 b, u32 wa, u32 wb)
{
    u32 o = 0, d = wa + wb;
    for (int c = 0; c < 4; c++)
        o |= ((CH(a, c) * wa + CH(b, c) * wb + d / 2) / d) << (24 - 8 * c);
    return o;
}

/* A DXT1 colour block's four colours (S3TC: four when four or c0 > c1, else three and transparent black). */
static void
dxt_palette(const u8 *b, u32 *pal, int four)
{
    u32 c0 = b[0] | (b[1] << 8), c1 = b[2] | (b[3] << 8);
    pal[0] = pk_decode(&pk_565, c0);
    pal[1] = pk_decode(&pk_565, c1);
    if (four || c0 > c1) {
        pal[2] = mixc(pal[0], pal[1], 2, 1);
        pal[3] = mixc(pal[0], pal[1], 1, 2);
    } else {
        pal[2] = mixc(pal[0], pal[1], 1, 1);
        pal[3] = 0;
    }
}

/* A colour block of hashed endpoints and indices, c0 > c1 (opaque) or c0 <= c1 (with transparency). */
static void
dxt_color_block(u8 *b, u32 seed, int opaque)
{
    u32 h = mix32(seed), c0 = h & 0xffff, c1 = h >> 16;
    if (opaque ? c0 <= c1 : c0 > c1) {
        u32 x = c0;
        c0    = c1;
        c1    = x;
    }
    if (opaque && c0 == c1)
        c0 |= 0x8000, c1 &= 0x7fff;
    b[0]  = (u8) c0;
    b[1]  = (u8) (c0 >> 8);
    b[2]  = (u8) c1;
    b[3]  = (u8) (c1 >> 8);
    u32 i = mix32(seed ^ 0x5bd1e995u);
    for (u32 k = 0; k < 4; k++)
        b[4 + k] = (u8) (i >> (8 * k));
}

/* A w x h DXT texture of format 12 (DXT1), 14 (DXT23) or 15 (DXT45) in tsrc (rows of blocks) and its decoded texels
   in texl; opaque picks DXT1's four-colour blocks. */
static void
dxt_make(u32 format, u32 w, u32 h, u32 seed, int opaque)
{
    u32 bw = w / 4, bh = h / 4, bytes = format == 12 ? 8 : 16;
    for (u32 by = 0; by < bh; by++)
        for (u32 bx = 0; bx < bw; bx++) {
            u8 *b    = &tsrc[(by * bw + bx) * bytes];
            u32 base = seed * 7919u + by * 1024 + bx;
            u8 *cb   = format == 12 ? b : b + 8;
            dxt_color_block(cb, base, format == 12 ? opaque : 1);
            u32 alpha[16], pal[4];
            if (format == 14) {
                for (u32 k = 0; k < 8; k++)
                    b[k] = (u8) mix32(base * 3 + k);
                for (u32 k = 0; k < 16; k++)
                    alpha[k] = ((b[k >> 1] >> (4 * (k & 1))) & 15) * 17;
            } else if (format == 15) {
                for (u32 k = 0; k < 8; k++)
                    b[k] = (u8) mix32(base * 5 + k);
                if (by & 1) { /* alternate the 8-alpha and 6-alpha modes */
                    if (b[0] > b[1]) {
                        u8 x = b[0];
                        b[0] = b[1];
                        b[1] = x;
                    }
                } else if (b[0] <= b[1]) {
                    u8 x = b[0];
                    b[0] = b[1];
                    b[1] = x;
                    if (b[0] == b[1])
                        b[0] |= 0x80, b[1] &= 0x7f;
                }
                u32 a0 = b[0], a1 = b[1], a[8];
                a[0] = a0;
                a[1] = a1;
                if (a0 > a1)
                    for (u32 k = 2; k < 8; k++)
                        a[k] = ((8 - k) * a0 + (k - 1) * a1 + 3) / 7;
                else {
                    for (u32 k = 2; k < 6; k++)
                        a[k] = ((6 - k) * a0 + (k - 1) * a1 + 2) / 5;
                    a[6] = 0;
                    a[7] = 255;
                }
                for (u32 k = 0; k < 16; k++) {
                    u32 bit = 16 + 3 * k, idx = 0;
                    for (u32 j = 0; j < 3; j++)
                        idx |= ((b[(bit + j) >> 3] >> ((bit + j) & 7)) & 1u) << j;
                    alpha[k] = a[idx];
                }
            }
            dxt_palette(cb, pal, format != 12);
            for (u32 k = 0; k < 16; k++) {
                u32 c = pal[(cb[4 + (k >> 2)] >> (2 * (k & 3))) & 3];
                if (format != 12)
                    c = (c & 0x00ffffffu) | (alpha[k] << 24);
                texl[(by * 4 + (k >> 2)) * w + bx * 4 + (k & 3)] = c;
            }
        }
}

/* A DXT texture of dxt_make's in video memory, one level, layout from tiling; its offset. */
static u32
dxt_put(rr *r, u32 format, u32 w, u32 h, u32 tiling)
{
    u32 bytes = format == 12 ? 8 : 16, bw = w / 4, bh = h / 4, lay = lay_of(tiling, bw * bytes);
    u32 off = rr_alloc(r, lay_pitch(lay, bw * bytes) * lay_rows(lay, bh) + 2048, 4096);
    put_level(r, off, lay, tsrc, bw, bh, bytes);
    return off;
}

static void
dxt_draw(rr *r, u32 w, u32 h)
{
    t3_quad(r, 0.0f, 0.0f, (float) w, (float) h, 1, st_unit);
    t3_flush(r);
    for (u32 i = 0; i < w * h; i++)
        want[i] = texl[i];
}

/* E82 */
static void
tex_dxt1(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-dxt1", "Mesa radeon_tex.h DXT1 (12); S3TC block decode; Linux r100.c: 4 blocks "
                                       "wide at least"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 4, BG))
        return;
    dxt_make(12, 16, 16, 82, 1);
    u32 off = dxt_put(r, 12, 16, 16, 0);
    t3_one(r, 0, 0, 12 | TXF_SIZE(4, 4), rr_mc(r, off));
    dxt_draw(r, 16, 16);
    t3_check(r, "DXT1 four-colour blocks into RGB565", &g, 1, ALL, 0);
    t3_close(r);
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    dxt_make(12, 16, 16, 821, 0);
    off = dxt_put(r, 12, 16, 16, 0);
    t3_one(r, 0, 0, 12 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    dxt_draw(r, 16, 16);
    t3_check(r, "DXT1 three-colour blocks, ALPHA_IN_MAP: index 3 transparent black", &g, 8, ALL, 0);
    t3_close(r);
}

/* E83 */
static void
tex_dxt35(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-dxt35", "Mesa radeon_tex.h DXT23 (14), DXT45 (15) with ALPHA_IN_MAP; S3TC DXT3 "
                                        "explicit and DXT5 interpolated alpha"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    dxt_make(14, 16, 16, 83, 1);
    u32 off = dxt_put(r, 14, 16, 16, 0);
    t3_one(r, 0, 0, 14 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    dxt_draw(r, 16, 16);
    t3_check(r, "DXT3 into ARGB8888", &g, 8, ALL, 0);
    dxt_make(15, 16, 16, 831, 1);
    off = dxt_put(r, 15, 16, 16, 0);
    t3_one(r, 0, 0, 15 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    dxt_draw(r, 16, 16);
    t3_check(r, "DXT5 into ARGB8888", &g, 8, ALL, 0);
    t3_close(r);
}

/* E84 */
static void
tex_rgba8888(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-rgba8888", "Mesa 7.7.1 radeon_texstate.c: MESA_FORMAT_RGBA8888 (R in [31:24], A in "
                                           "[7:0]) is TXFORMAT 7 RGBA8888 with ALPHA_IN_MAP"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 84);
    for (u32 i = 0; i < 256; i++)
        texl2[i] = (texl[i] << 8) | (texl[i] >> 24); /* ARGB to RGBA */
    u32 off = tex_put(r, 0, &pk_8888, texl2, 16, 16);
    t3_one(r, 0, 0, 7 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "RGBA8888 into ARGB8888", &g, 0, ALL, 0);
    t3_close(r);
}

/* E88 */
static void
alpha_in_map(rr *r)
{
    if (!rr_case(r, "rreg-e-alpha-in-map",
                 "Mesa radeon_texstate.c: the chip sets texture alpha to FFh when ALPHA_IN_MAP is clear; radeon_tex.h "
                 "(X8R8G8B8 is ARGB8888 without it)"))
        return;
    static const struct {
        u32         cfmt, tfmt;
        const pk   *p;
        const char *with, *without;
    } k[4] = {
        { 6,  6, &pk_8888, "ARGB8888 with ALPHA_IN_MAP", "ARGB8888 without: alpha FFh" },
        { 15, 5, &pk_4444, "ARGB4444 with ALPHA_IN_MAP", "ARGB4444 without: alpha Fh"  },
        { 3,  3, &pk_1555, "ARGB1555 with ALPHA_IN_MAP", "ARGB1555 without: alpha 1"   },
        { 6,  1, 0,        "AI88 with ALPHA_IN_MAP",     "AI88 without: alpha FFh"     },
    };
    for (u32 i = 0; i < 4; i++) {
        t3   g;
        ctex t;
        u32  off;
        if (!t3_open(r, &g, 16, 16, k[i].cfmt, BG))
            return;
        if (k[i].p) {
            tex_fill(&t, texl, 16, 16, k[i].p, 88 + i);
            off = tex_put(r, 0, k[i].p, texl, 16, 16);
        } else {
            for (u32 j = 0; j < 256; j++) {
                u32 h           = texel_hash(88 + i, j & 15, j >> 4);
                tsrc[2 * j]     = (u8) h;
                tsrc[2 * j + 1] = (u8) (h >> 8);
                texl[j]         = argb_of((h >> 8) & 255, h & 255, h & 255, h & 255);
            }
            off = rr_alloc(r, 4096, 4096);
            put_level(r, off, LIN, tsrc, 16, 16, 2);
        }
        for (u32 a = 0; a < 2; a++) {
            t3_one(r, 0, 0, k[i].tfmt | (a ? 0 : TXF_ALPHA) | TXF_SIZE(4, 4), rr_mc(r, off));
            t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
            t3_flush(r);
            for (u32 j = 0; j < 256; j++)
                want[j] = a ? (texl[j] | 0xff000000u) : texl[j];
            t3_check(r, a ? k[i].without : k[i].with, &g, 0, ALL, 0);
        }
        t3_close(r);
    }
}

/* E90: NON_POWER2's limits */

static void
npot_limits(rr *r)
{
    if (!rr_case(r, "rreg-e-npot-limits",
                 "Mesa radeon_reg.h NON_POWER2 [7], PP_TEX_SIZE, PP_TEX_PITCH; 3D doc: one level; REPEAT and DXT "
                 "under NON_POWER2 are open"))
        return;
    t3 g;
    if (!t3_open(r, &g, 24, 12, 6, BG))
        return;
    /* 12x6 in 2x2 blocks, rows 64 bytes, magenta past it where a level 1 would be */
    u32 off = rr_alloc(r, 4096, 4096);
    rr_vfill32(r, off, 4096, 0xffff00ff);
    for (u32 v = 0; v < 6; v++)
        for (u32 u = 0; u < 12; u++) {
            texl[v * 12 + u] = 0xff000000u | (texel_hash(90, u >> 1, v >> 1) & 0x00ffffffu);
            vwr32(r, off + v * 64 + 4 * u, texl[v * 12 + u]);
        }
    t3_one(r, 0, TXL_MIN(2) | TXL_MAXMIP(3) | TXL_CLAMP(2, 2), 6 | TXF_NPOT, rr_mc(r, off));
    reg(r, PP_TEX_SIZE(0), 11 | (5u << 16));
    reg(r, PP_TEX_PITCH(0), 64 - 32);
    /* a 6x3 quad: LOD 1, the mip filter on, still level 0 */
    rr_clear(r, &g.cb, BG);
    t3_quad(r, 0.0f, 0.0f, 6.0f, 3.0f, 1, st_unit);
    t3_flush(r);
    for (u32 y = 0; y < 12; y++)
        for (u32 x = 0; x < 24; x++)
            want[y * 24 + x] = (x < 6 && y < 3) ? texl[(2 * y) * 12 + 2 * x] : BG;
    t3_check(r, "LOD 1 with a mip filter: level 0, the only level", &g, 0, ALL, 0);

    /* REPEAT over two widths: wraps at 12 (its size) or at 16 (the next power of two)? */
    reg(r, PP_TXFILTER(0), TXL_CLAMP(0, 0));
    rr_clear(r, &g.cb, BG);
    const float st[4] = { 0.0f, 0.0f, 2.0f, 2.0f };
    t3_quad(r, 0.0f, 0.0f, 24.0f, 12.0f, 1, st);
    t3_flush(r);
    u32 at12 = 0, at16 = 0;
    for (u32 y = 0; y < 12; y++)
        for (u32 x = 0; x < 24; x++) {
            u32 got = rr_px(r, &g.cb, x, y);
            at12 += got == texl[(y % 6) * 12 + x % 12];
            at16 += (x % 16) < 12 && (y % 8) < 6 && got == texl[(y % 8) * 12 + x % 16];
        }
    rr_note(r, "REPEAT on NON_POWER2 is open: counts of pixels that match each wrap");
    rr_info(r, "REPEAT: pixels as a wrap at 12x6 (of 288)", at12);
    rr_info(r, "REPEAT: pixels as a wrap at 16x8", at16);

    /* DXT1 under NON_POWER2 (the doc: no NON_POWER2 DXT): what it draws */
    dxt_make(12, 16, 16, 90, 1);
    u32 doff = dxt_put(r, 12, 16, 16, 0);
    reg(r, PP_TXFILTER(0), TXL_CLAMP(2, 2));
    reg(r, PP_TXFORMAT(0), 12 | TXF_NPOT);
    reg(r, PP_TXOFFSET(0), rr_mc(r, doff));
    reg(r, PP_TEX_SIZE(0), 15 | (15u << 16));
    reg(r, PP_TEX_PITCH(0), 0);
    rr_clear(r, &g.cb, BG);
    t3_quad(r, 0.0f, 0.0f, 16.0f, 12.0f, 1, (const float[]) { 0.0f, 0.0f, 1.0f, 0.75f });
    t3_flush(r);
    u32 decoded = 0;
    for (u32 y = 0; y < 12; y++)
        for (u32 x = 0; x < 16; x++)
            decoded += count_off(r, &g, x, y, x + 1, y + 1, texl[y * 16 + x], 8) == 0;
    rr_info(r, "DXT1 under NON_POWER2: pixels decoded as DXT1 (of 192)", decoded);
    t3_close(r);
}

/* E91: signed texels */

static void
tex_signed(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-signed",
                 "Mesa radeon_reg.h PP_TEX_SIZE SIGNED_RGB [30], SIGNED_ALPHA [31]: two's complement texels, -1 to 1"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    static const u8 vals[6] = { 0x00, 0x40, 0x7f, 0xc0, 0x80, 0xff };
    u32             off     = rr_alloc(r, 4096, 4096);
    for (u32 i = 0; i < 256; i++) {
        u32 h   = texel_hash(91, i & 15, i >> 4);
        texl[i] = argb_of(vals[h % 6], vals[(h >> 8) % 6], vals[(h >> 16) % 6], vals[(h >> 24) % 6]);
        vwr32(r, off + 4 * i, texl[i]);
    }
    t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_NPOT, rr_mc(r, off));
    reg(r, PP_TEX_SIZE(0), 15 | (15u << 16));
    reg(r, PP_TEX_PITCH(0), 64 - 32);
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    for (u32 i = 0; i < 256; i++)
        want[i] = texl[i];
    t3_check(r, "unsigned (bits clear): the texels", &g, 0, ALL, 0);
    rr_note(r, "signed: a byte b reads (b + 128)/255, -1 to 1 biased by half (model, inferred: no driver sets them)");
    static const struct {
        u32         bits, flip;
        const char *what;
    } sets[2] = {
        { 0x40000000u, 0x00808080u, "SIGNED_RGB: colour biased, alpha as stored"   },
        { 0xc0000000u, 0x80808080u, "SIGNED_RGB and SIGNED_ALPHA: all four biased" },
    };
    for (u32 k = 0; k < 2; k++) {
        reg(r, PP_TEX_SIZE(0), 15 | (15u << 16) | sets[k].bits);
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
        t3_flush(r);
        for (u32 i = 0; i < 256; i++)
            want[i] = texl[i] ^ sets[k].flip;
        t3_check(r, sets[k].what, &g, 0, ALL, 0);
    }
    /* the other reading: negative bytes clamped to 0, b reading b/127 */
    u32 clamped = 0;
    for (u32 i = 0; i < 256; i++) {
        u32 o = 0;
        for (int c = 0; c < 4; c++) {
            int b = (int) CH(texl[i], c);
            if (b >= 128)
                b -= 256;
            o |= (b <= 0 ? 0 : sat8((float) b * 255.0f / 127.0f)) << (24 - 8 * c);
        }
        clamped += count_off(r, &g, i & 15, i >> 4, (i & 15) + 1, (i >> 4) + 1, o, 2) == 0;
    }
    rr_info(r, "both bits: pixels read clamped, b/127 (of 256)", clamped);
    t3_close(r);
}

/* E92: ST_ROUTE */

static void
st_route(rr *r)
{
    if (!rr_case(r, "rreg-e-st-route",
                 "Mesa radeon_reg.h TXFORMAT ST_ROUTE [25:24]: the coordinate set a unit reads; xf86-video-ati planar "
                 "units 1, 2 on set 1"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 92);
    u32 off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    /* set k offset by 4k texels */
    const float              st[12]   = { 0.0f, 0.0f, 1.0f, 1.0f, 0.25f, 0.25f, 1.25f, 1.25f, 0.5f, 0.5f, 1.5f, 1.5f };
    const u32                route[3] = { 2, 0, 1 };
    static const char *const what[3]  = { "unit 0 reading set 2", "unit 1 reading set 0", "unit 2 reading set 1" };
    for (u32 n = 0; n < 3; n++) {
        t3_one(r, n, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4) | TXF_ROUTE(route[n]), rr_mc(r, off));
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 3, st);
        t3_flush(r);
        for (u32 y = 0; y < 16; y++)
            for (u32 x = 0; x < 16; x++)
                want[y * 16 + x] = texl[((y + 4 * route[n]) & 15) * 16 + ((x + 4 * route[n]) & 15)];
        t3_check(r, what[n], &g, 0, ALL, 0);
    }
    t3_close(r);
}

/* E93: endian swaps */

/* AABBCCDDh as the doc's swap codes leave it: 1 bytes in each half, 2 all four, 3 the halves. */
static u32
swap32(u32 v, u32 code)
{
    if (code == 1)
        return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu);
    if (code == 2)
        return (v << 24) | ((v << 8) & 0x00ff0000u) | ((v >> 8) & 0x0000ff00u) | (v >> 24);
    if (code == 3)
        return (v << 16) | (v >> 16);
    return v;
}

static void
tex_endian(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-endian",
                 "Mesa radeon_reg.h TXFORMAT ENDIAN [27:26], TXOFFSET ENDIAN [1:0] (none, 16-bit, 32-bit, half-dword); "
                 "bus doc's swap codes; both set, one after the other (inferred)"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 93);
    static const struct {
        u32         code, format, offset; /* the swap stored, TXFORMAT's and TXOFFSET's ENDIAN */
        const char *what;
    } k[4] = {
        { 2, 2, 0, "ARGB8888 stored byte-reversed, TXFORMAT ENDIAN 2"                        },
        { 3, 3, 0, "ARGB8888 stored halves swapped, TXFORMAT ENDIAN 3"                       },
        { 2, 0, 2, "ARGB8888 stored byte-reversed, TXOFFSET ENDIAN 2"                        },
        { 2, 1, 3, "ARGB8888 stored byte-reversed, TXFORMAT ENDIAN 1, TXOFFSET 3 (inferred)" },
    };
    for (u32 i = 0; i < 4; i++) {
        u32 off = rr_alloc(r, 4096, 4096);
        for (u32 j = 0; j < 256; j++)
            vwr32(r, off + 4 * j, swap32(texl[j], k[i].code));
        t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4) | TXF_ENDIAN(k[i].format), rr_mc(r, off) | k[i].offset);
        draw_sampled(r, &g, &t, st_unit, 0);
        t3_check(r, k[i].what, &g, 0, ALL, 0);
    }
    t3_close(r);
    if (!t3_open(r, &g, 16, 16, 4, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_565, 931);
    u32 off = rr_alloc(r, 4096, 4096);
    for (u32 j = 0; j < 256; j++) {
        u32 v = pk_encode(&pk_565, texl[j]);
        vwr16(r, off + 2 * j, (u16) (((v & 0xff) << 8) | (v >> 8)));
    }
    t3_one(r, 0, 0, 4 | TXF_SIZE(4, 4) | TXF_ENDIAN(1), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "RGB565 stored bytes swapped, TXFORMAT ENDIAN 1", &g, 0, ALL, 0);
    t3_close(r);
}

/* E96: CHROMA_KEY 1 under a filter */

static void
chroma_zero(rr *r)
{
    if (!rr_case(r, "rreg-e-chroma-zero",
                 "3D doc PP_MISC: under CHROMA_KEY 1 the filter reads keyed texels as 0; ATI XP SetChromaKey: "
                 "CHROMA_FUNC 3 (equal), PP_CHROMA_COLOR/MASK"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 32, 32, 6, BG))
        return;
    const u32 key = 0xff123456;
    tex_fill(&t, texl, 16, 16, &pk_8888, 96);
    for (u32 i = 0; i < 256; i++) {
        texl[i] |= 0xff000000u;
        if ((i & 3) == 1 && ((i >> 4) & 3) == 2)
            texl[i] = key; /* isolated: no 2x2 all keyed */
        else if (texl[i] == key)
            texl[i] ^= 1;
    }
    u32 off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    /* the reference reads keyed texels as 0 */
    for (u32 i = 0; i < 256; i++)
        texl2[i] = texl[i] == key ? 0 : texl[i];
    t.px = texl2;
    t3_one(r, 0, TXL_MAG_LINEAR | TXL_MIN(1), 6 | TXF_ALPHA | TXF_SIZE(4, 4) | TXF_CHROMA, rr_mc(r, off));
    reg(r, PP_CHROMA_COLOR, key);
    reg(r, PP_CHROMA_MASK, 0xffffffff);
    reg(r, PP_MISC, 0x700 | (3u << 16) | (1u << 18));
    draw_sampled(r, &g, &t, st_unit, 1);
    t3_check(r, "CHROMA_KEY 1, linear x2: keyed texels read as 0", &g, LIN_TOL, ALL, 0);
    t3_close(r);
}

/* E97: PERSPECTIVE_ENABLE */

/* The value at (px, py) of the plane through three (x, y, v). */
static float
plane_at(const float *x, const float *y, const float *v, float px, float py)
{
    float d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    float a = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / d;
    float b = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / d;
    return v[0] + a * (v[1] - v[0]) + b * (v[2] - v[0]);
}

static int
near_edge(float u)
{
    float f = u - ffloor(u);
    return f < 0.05f || f > 0.95f;
}

static void
perspective(rr *r)
{
    if (!rr_case(r, "rreg-e-perspective",
                 "Mesa radeon_reg.h TXFORMAT PERSPECTIVE_ENABLE [31]; 3D doc Setup: s' = s/W, q' = 1/W interpolated, "
                 "divided per pixel with the bit, read as interpolated without"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 32, 32, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 97);
    u32 off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    t3v c[4];
    t3_corners(c, 0.0f, 0.0f, 32.0f, 32.0f, 1, st_unit);
    c[1].w = c[3].w = 0.25f; /* the right edge four times as far */
    rr_note(r, "pixels within a pixel of the diagonal or 1/20 texel of a texel edge left out");
    for (u32 persp = 0; persp < 2; persp++) {
        t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4) | (persp ? TXF_PERSP : 0), rr_mc(r, off));
        t3_quadv(r, VTX_Z | VTX_W0 | VTX_PKCOLOR | VTX_ST0, c);
        t3_flush(r);
        for (u32 y = 0; y < 32; y++)
            for (u32 x = 0; x < 32; x++) {
                u32        i  = y * 32 + x;
                float      px = (float) x + 0.5f, py = (float) y + 0.5f;
                int        b  = px + py > 32.0f; /* triangle (1, 3, 2) below the diagonal */
                const t3v *v0 = b ? &c[1] : &c[0], *v1 = b ? &c[3] : &c[1], *v2 = &c[2];
                float      xs[3] = { v0->x, v1->x, v2->x }, ys[3] = { v0->y, v1->y, v2->y };
                float      sw[3] = { v0->s[0] * v0->w, v1->s[0] * v1->w, v2->s[0] * v2->w };
                float      tw[3] = { v0->t[0] * v0->w, v1->t[0] * v1->w, v2->t[0] * v2->w };
                float      qw[3] = { v0->w, v1->w, v2->w };
                float      s = plane_at(xs, ys, sw, px, py), tt = plane_at(xs, ys, tw, px, py);
                if (persp) {
                    float q = plane_at(xs, ys, qw, px, py);
                    s /= q;
                    tt /= q;
                }
                float d = px + py - 32.0f;
                skip[i] = (d < 1.5f && d > -1.5f) || near_edge(s * 16.0f) || near_edge(tt * 16.0f);
                want[i] = sample(&t, s, tt, 0);
            }
        t3_check(r, persp ? "PERSPECTIVE_ENABLE: s'/q', t'/q'" : "no PERSPECTIVE_ENABLE: s', t' as interpolated", &g,
                 0, ALL, 1);
    }
    t3_close(r);
}

/* ---- cube maps ---- */

/* Texel (u, v) of cube face f as RGB565: f + 1 in [15:13], v in [12:7], u in [6:0], each its own on faces up to 128
   x 64. */
static u32
cube565(u32 f, u32 u, u32 v)
{
    return ((f + 1) << 13) | (v << 7) | u;
}

/* A direction onto face f (+X, -X, +Y, -Y, +Z, -Z) at face coordinates (s, t), OpenGL's face table. */
static void
cube_dir(u32 f, float s, float t, float *d)
{
    float sc = 2.0f * s - 1.0f, tc = 2.0f * t - 1.0f;
    switch (f) {
        case 0:
            d[0] = 1.0f, d[1] = -tc, d[2] = -sc;
            break;
        case 1:
            d[0] = -1.0f, d[1] = -tc, d[2] = sc;
            break;
        case 2:
            d[0] = sc, d[1] = 1.0f, d[2] = tc;
            break;
        case 3:
            d[0] = sc, d[1] = -1.0f, d[2] = -tc;
            break;
        case 4:
            d[0] = sc, d[1] = -tc, d[2] = 1.0f;
            break;
        default:
            d[0] = -sc, d[1] = -tc, d[2] = -1.0f;
            break;
    }
}

/* A cube map on unit 0 of RGB565 faces, face f of 2^lw[f] x 2^lh[f] texels laid out as a texture of its size under
   TXOFFSET's tiling, 4 KB apart: faces 0-4 at PP_CUBIC_OFFSET_T0_0-4, face 5 at TXOFFSET, clamped to the edge (Mesa
   radeon_state_init.c; XP 6.13.3276 trace). */
static void
cube_put(rr *r, const u32 *lw, const u32 *lh, u32 tiling, u32 filter, u32 misc)
{
    u32 base = rr_alloc(r, 6 * 4096, 4096), faces = 0;
    for (u32 f = 0; f < 6; f++) {
        u32 w = 1u << lw[f], h = 1u << lh[f], lay = lay_of(tiling, w * 2), pitch = lay_pitch(lay, w * 2);
        for (u32 v = 0; v < h; v++)
            for (u32 u = 0; u < w; u++)
                vwr16(r, base + f * 4096 + lay_addr(lay, pitch, 2 * u, v), (u16) cube565(f, u, v));
        if (f < 5)
            reg(r, PP_CUBIC_OFFSET_T0 + 4 * f, rr_mc(r, base + f * 4096));
        if (f >= 1 && f <= 4)
            faces |= (lw[f] | (lh[f] << 4)) << (8 * (f - 1));
    }
    t3_one(r, 0, TXL_CLAMP(2, 2) | filter, 4 | TXF_SIZE(lw[0], lh[0]) | TXF_F5(lw[5], lh[5]) | TXF_CUBIC | TXF_PERSP,
           rr_mc(r, base + 5 * 4096) | tiling);
    reg(r, PP_CUBIC_FACES(0), faces);
    reg(r, PP_MISC, 0x700 | misc);
}

/* Six 4x4 quads side by side, quad f looking along d[f] (set 0's S, T, Q). */
static void
cube_draw(rr *r, float (*d)[3])
{
    for (u32 f = 0; f < 6; f++) {
        t3v c[4];
        t3_corners(c, (float) (4 * f), 0.0f, (float) (4 * f + 4), 4.0f, 1, st_unit);
        for (u32 k = 0; k < 4; k++) {
            c[k].s[0] = d[f][0];
            c[k].t[0] = d[f][1];
            c[k].q[0] = d[f][2];
        }
        t3_quadv(r, VTX_Z | VTX_W0 | VTX_PKCOLOR | VTX_ST0 | VTX_Q0, c);
    }
    t3_flush(r);
}

/* E99 */
static void
cube_sizes(rr *r)
{
    if (!rr_case(r, "rreg-e-cube-sizes",
                 "Mesa radeon_reg.h PP_CUBIC_FACES faces 1-4 log2 sizes, TXFORMAT F5_WIDTH/HEIGHT face 5, "
                 "PP_CUBIC_OFFSET bits [31:5]; Linux r100.c tiles TXOFFSET alone; 3D doc Cube maps; OpenGL face "
                 "coordinates"))
        return;
    t3 g;
    if (!t3_open(r, &g, 24, 4, 4, BG))
        return;
    float d[6][3];
    for (u32 f = 0; f < 6; f++)
        cube_dir(f, 0.3f, 0.7f, d[f]);
    /* each face laid out at its own size, in TXOFFSET's tiles (inferred: the face offsets carry no tile bits) */
    static const u32 same[6] = { 2, 2, 2, 2, 2, 2 }, lw[6] = { 4, 5, 4, 5, 4, 5 }, lh[6] = { 4, 5, 1, 3, 0, 2 },
                     nw[6] = { 2, 3, 1, 2, 0, 3 }, nh[6] = { 2, 3, 2, 1, 0, 2 }, tw[6] = { 7, 4, 3, 2, 5, 7 },
                     th[6] = { 3, 4, 3, 2, 2, 1 };
    static const struct {
        const u32  *w, *h;
        u32         tiling;
        const char *what;
    } sets[5] = {
        { same, same, 0,                     "six 4x4 faces"                                                       },
        { lw,   lh,   0,                     "faces of six sizes (16x16, 32x32, 16x2, 32x8, 16x1, F5 32x4)"        },
        { nw,   nh,   0,                     "faces of six sizes in padded rows (4x4, 8x8, 2x4, 4x2, 1x1, F5 8x4)" },
        { lw,   lh,   TXO_MICRO,             "faces of six sizes micro tiled"                                      },
        { tw,   th,   TXO_MACRO | TXO_MICRO, "macro or micro tiled faces (128x8, 16x16, 8x8, 4x4, 32x4, F5 128x2)" },
    };
    for (u32 k = 0; k < 5; k++) {
        const u32 *w = sets[k].w, *h = sets[k].h;
        cube_put(r, w, h, sets[k].tiling, 0, 0);
        cube_draw(r, d);
        for (u32 y = 0; y < 4; y++)
            for (u32 x = 0; x < 24; x++) {
                u32 f = x >> 2, u = (u32) (0.3f * (float) (1u << w[f])), v = (u32) (0.7f * (float) (1u << h[f]));
                want[y * 24 + x] = pk_decode(&pk_565, cube565(f, u, v));
            }
        t3_check(r, sets[k].what, &g, 0, ALL, 0);
    }
    t3_close(r);
}

/* E100 */
static void
cube_edges(rr *r)
{
    if (!rr_case(r, "rreg-e-cube-edges",
                 "Mesa radeon_reg.h PP_MISC RIGHT_HAND_CUBE [24]; 3D doc: filtering across faces and the bit's effect "
                 "are open"))
        return;
    t3 g;
    if (!t3_open(r, &g, 24, 4, 4, BG))
        return;
    rr_note(r, "outcomes open (3D doc, Open hardware checks): values only");
    const u32 four[6] = { 2, 2, 2, 2, 2, 2 };
    float     d[6][3];
    for (u32 f = 0; f < 6; f++)
        cube_dir(f, 0.3f, 0.7f, d[f]);
    cube_put(r, four, four, 0, 0, 0);
    cube_draw(r, d);
    for (u32 i = 0; i < 6; i++)
        texl[i] = rr_px(r, &g.cb, 4 * i + 1, 1);
    cube_put(r, four, four, 0, 0, 1u << 24);
    cube_draw(r, d);
    u32 differ = 0;
    for (u32 i = 0; i < 6; i++)
        differ += rr_px(r, &g.cb, 4 * i + 1, 1) != texl[i];
    rr_info(r, "faces drawn differently with RIGHT_HAND_CUBE 1 (of 6)", differ);
    /* linear at +X's top edge, next to +Y: does the filter read +Y's texels? */
    for (u32 f = 0; f < 6; f++)
        cube_dir(0, 0.3f, 0.02f, d[f]);
    cube_put(r, four, four, 0, TXL_MAG_LINEAR | TXL_MIN(1), 0);
    cube_draw(r, d);
    u32 v = rr_px(r, &g.cb, 1, 1);
    rr_info(r, "+X top edge, linear: RGB565 pixel (face red field + 1, green v, blue u)", v);
    rr_info(r, "+X top edge, linear: red field (1 = +X alone, between 1 and 3 = +Y mixed in)", v >> 11);
    t3_close(r);
}

/* E101 */
static void
cube_unit2_bug(rr *r)
{
    if (!rr_case(r, "rreg-e-cube-unit2-bug",
                 "Mesa radeon_texstate.c disable_tex_obj_state: CUBIC_MAP_ENABLE left on a disabled unit 2 "
                 "breaks every 2nd mipmap on unit 0 (hardware bug)"))
        return;
    t3 g;
    if (!t3_open(r, &g, 32, 32, 6, BG))
        return;
    u32 off = solid_chain(r, 5, 5, 5);
    for (u32 bug = 0; bug < 2; bug++) {
        t3_one(r, 0, TXL_MIN(2) | TXL_MAXMIP(5), 6 | TXF_SIZE(5, 5), rr_mc(r, off));
        reg(r, PP_TXFORMAT(2), 6 | TXF_SIZE(2, 2) | (bug ? TXF_CUBIC : 0)); /* unit 2 off in PP_CNTL */
        u32 wrong = 0;
        for (u32 l = 0; l < 4; l++) {
            draw_lod(r, &g, 32 >> l, lv_color[l]);
            u32 n = count_off(r, &g, 0, 0, 32 >> l, 32 >> l, lv_color[l], 1);
            if (bug)
                rr_note(r, "level %u drawn wrong in %u of %u pixels", l, n, (32 >> l) * (32 >> l));
            wrong += n != 0;
        }
        if (bug)
            rr_check(r, "unit 2 CUBIC_MAP_ENABLE: some of levels 0-3 broken", 1, wrong > 0);
        else
            rr_check(r, "unit 2 without CUBIC_MAP_ENABLE: levels 0-3 drawn wrong", 0, wrong);
    }
    t3_close(r);
}

/* ---- level layouts and tiling ---- */

/* A 2^l2 square chain of levels 0 to last in format p under tiling bits tiling, level i's texels hashed by seed + i
   (chain_draw hashes them again for its reference). Returns the chain's offset; offs[i] is level i's from it. */
static u32
chain_put(rr *r, u32 l2, u32 last, const pk *p, u32 tiling, u32 seed, u32 *offs)
{
    u32 size = 0;
    for (u32 i = 0; i <= last; i++) {
        u32 w = level_dim(l2, i), lay = lay_of(tiling, w * p->bpp);
        offs[i] = size;
        size += lay_pitch(lay, w * p->bpp) * lay_rows(lay, w);
    }
    u32 off = rr_alloc(r, size + 4096, 4096);
    for (u32 i = 0; i <= last; i++) {
        u32  w = level_dim(l2, i);
        ctex t;
        tex_fill(&t, texl, w, w, p, seed + i);
        pack_texels(p, texl, w, w);
        put_level(r, off + offs[i], lay_of(tiling, w * p->bpp), tsrc, w, w, p->bpp);
    }
    return off;
}

/* Every level of chain_put's at 1:1 on its own quad (level i at LOD i), side by side along the top. */
static void
chain_draw(rr *r, const t3 *g, u32 l2, u32 last, const pk *p, u32 seed)
{
    u32 x0 = 0;
    for (u32 y = 0; y < g->cb.h; y++)
        for (u32 x = 0; x < g->cb.w; x++)
            want[y * g->cb.w + x] = BG;
    for (u32 i = 0; i <= last; i++) {
        u32  w = level_dim(l2, i);
        ctex t;
        t3_quad(r, (float) x0, 0.0f, (float) (x0 + w), (float) w, 1, st_unit);
        tex_fill(&t, texl, w, w, p, seed + i);
        for (u32 y = 0; y < w; y++)
            for (u32 x = 0; x < w; x++)
                want[y * g->cb.w + x0 + x] = texl[y * w + x];
        x0 += w;
    }
    t3_flush(r);
}

/* E104 */
static void
tex_levels(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-levels",
                 "3D doc Memory layouts, Textures: levels follow from TXOFFSET, pitch by layout; Mesa "
                 "radeon_mipmap_tree.c; worked ARGB4444 32x32 micro offsets 0, 800h, A00h, A80h, AC0h, AE0h"))
        return;
    static const struct {
        u32         l2, last, cfmt, tfmt, tiling;
        const pk   *p;
        const char *what;
    } k[3] = {
        { 5, 5, 4,  4, 0,                     &pk_565,  "RGB565 32x32 in rows, levels 0-5"                                },
        { 5, 5, 15, 5, TXO_MICRO,             &pk_4444, "ARGB4444 32x32 micro tiled, levels 0-5"                          },
        { 7, 7, 4,  4, TXO_MACRO | TXO_MICRO, &pk_565,  "RGB565 128x128 macro and micro (level 0) then micro, levels 0-7" },
    };
    for (u32 i = 0; i < 3; i++) {
        t3  g;
        u32 offs[8];
        if (!t3_open(r, &g, 2u << k[i].l2, 1u << k[i].l2, k[i].cfmt, BG))
            return;
        u32 off = chain_put(r, k[i].l2, k[i].last, k[i].p, k[i].tiling, 104 + 16 * i, offs);
        rr_note(r, "%s: level offsets %x %x %x %x %x %x", k[i].what, offs[0], offs[1], offs[2], offs[3], offs[4],
                offs[5]);
        t3_one(r, 0, TXL_MIN(2) | TXL_MAXMIP(k[i].last),
               k[i].tfmt | (k[i].p->bits[0] ? TXF_ALPHA : 0) | TXF_SIZE(k[i].l2, k[i].l2), rr_mc(r, off) | k[i].tiling);
        chain_draw(r, &g, k[i].l2, k[i].last, k[i].p, 104 + 16 * i);
        t3_check(r, k[i].what, &g, 0, ALL, 0);
        t3_close(r);
    }
}

/* E105 */
static void
tex_tiling(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-tiling",
                 "Mesa radeon_reg.h TXOFFSET MACRO_TILE [2], MICRO_TILE X2 [4:3]; 3D doc Memory layouts (macro 2 KB "
                 "tiles of 256 bytes x 8, micro 32 bytes of 16 x 2; Mesa commit 4837ea30)"))
        return;
    static const struct {
        u32         lw, lh, cfmt, tfmt, tiling;
        const pk   *p;
        const char *what;
    } k[5] = {
        { 4, 4, 4, 4, TXO_MICRO, &pk_565,  "RGB565 16x16 micro tiled"                     },
        { 4, 4, 6, 6, TXO_MICRO, &pk_8888, "ARGB8888 16x16 micro tiled"                   },
        { 6, 4, 6, 6, TXO_MACRO, &pk_8888, "ARGB8888 64x16 macro tiled"                   },
        { 7, 3, 4, 4, TXO_MACRO, &pk_565,  "RGB565 128x8 macro tiled"                     },
        { 7, 4, 6, 6, TXO_MACRO, &pk_8888, "ARGB8888 128x16 macro tiled, two tiles a row" },
    };
    for (u32 i = 0; i < 5; i++) {
        t3   g;
        ctex t;
        u32  w = 1u << k[i].lw, h = 1u << k[i].lh;
        if (!t3_open(r, &g, w, h, k[i].cfmt, BG))
            return;
        tex_fill(&t, texl, w, h, k[i].p, 105 + i);
        u32 off = tex_put(r, k[i].tiling, k[i].p, texl, w, h);
        t3_one(r, 0, 0, k[i].tfmt | (k[i].p->bits[0] ? TXF_ALPHA : 0) | TXF_SIZE(k[i].lw, k[i].lh),
               rr_mc(r, off) | k[i].tiling);
        draw_sampled(r, &g, &t, st_unit, 0);
        t3_check(r, k[i].what, &g, 0, ALL, 0);
        t3_close(r);
    }
}

/* E106 */
static void
tex_tile_opt(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-tile-opt",
                 "Mesa radeon_reg.h TXOFFSET MICRO_TILE_OPT (2 << 3); 3D doc: its layout is open"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 4, BG))
        return;
    rr_note(r, "layout open: counts of pixels as X2 micro tiles and as rows would place them");
    tex_fill(&t, texl, 16, 16, &pk_565, 106);
    u32 off = tex_put(r, TXO_MICRO, &pk_565, texl, 16, 16);
    t3_one(r, 0, 0, 4 | TXF_SIZE(4, 4), rr_mc(r, off) | TXO_OPT);
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    u32 x2 = 0, rows = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 16; x++) {
            u32 got = rr_px(r, &g.cb, x, y);
            x2 += got == pk_encode(&pk_565, texl[y * 16 + x]);
            rows += got == vrd16(r, off + y * 32 + 2 * x);
        }
    rr_info(r, "MICRO_TILE_OPT: pixels as X2 micro tiles (of 256)", x2);
    rr_info(r, "MICRO_TILE_OPT: pixels as rows (of 256)", rows);
    t3_close(r);
}

/* E107 */
static void
dxt_tiled(rr *r)
{
    if (!rr_case(r, "rreg-e-dxt-tiled",
                 "3D doc Memory layouts: a tiled DXT level's row blocks are placed as texels of the tile; Catalyst "
                 "6.2 trace (E01DB00Ch)"))
        return;
    static const struct {
        u32         side, tiling;
        const char *what;
    } k[2] = {
        { 16,  TXO_MICRO,             "DXT1 16x16 micro tiled"                                   },
        { 128, TXO_MACRO | TXO_MICRO, "DXT1 128x128 macro and micro tiled (256-byte block rows)" },
    };
    for (u32 i = 0; i < 2; i++) {
        t3  g;
        u32 l2 = k[i].side == 16 ? 4 : 7;
        if (!t3_open(r, &g, k[i].side, k[i].side, 4, BG))
            return;
        dxt_make(12, k[i].side, k[i].side, 107 + i, 1);
        u32 off = dxt_put(r, 12, k[i].side, k[i].side, k[i].tiling);
        t3_one(r, 0, 0, 12 | TXF_SIZE(l2, l2), rr_mc(r, off) | k[i].tiling);
        dxt_draw(r, k[i].side, k[i].side);
        t3_check(r, k[i].what, &g, 1, ALL, 0);
        t3_close(r);
    }
}

/* ---- blend stages ---- */

/* E114 */
static void
dot_alpha(rr *r)
{
    if (!rr_case(r, "rreg-e-dot-alpha",
                 "Mesa radeon_reg.h TXABLEND DOT_ALPHA_DONT_REPLICATE [12], radeon_texstate.c GL_DOT3_RGB(A); 3D doc "
                 "Blend stage arithmetic: DOT3 4 sum (a - 0.5)(b - 0.5)"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    /* T0 (A 40h, C0h, 80h, 80h) with the diffuse colour white */
    for (u32 i = 0; i < 256; i++)
        texl[i] = 0x40c08080;
    u32 off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    t3_unit(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0));
    float sum = 0.0f;
    for (int c = 1; c < 4; c++)
        sum += ((float) CH(0x40c08080u, c) / 255.0f - 0.5f) * 0.5f;
    u32 dot = sat8(4.0f * sum * 255.0f);
    rr_note(r, "DOT3 x4 of T0 and white: %u", dot);
    for (u32 rep = 0; rep < 2; rep++) {
        t3_stage(r, 0, 0x00d0008a, rep ? 0x00810005 : 0x00811005); /* DOT3 of T0 and diffuse, x4; alpha T0 */
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
        t3_flush(r);
        for (u32 i = 0; i < 256; i++)
            want[i] = argb_of(rep ? dot : 0x40, dot, dot, dot);
        t3_check(r, rep ? "DOT3, bit 12 clear: the sum in alpha too" : "DOT3, DOT_ALPHA_DONT_REPLICATE: alpha T0's", &g,
                 4, ALL, 0);
    }
    t3_close(r);
}

/* ---- colour formats ---- */

/* Eight flat quads of 8x8 in colours representable in the buffer's format; grey for Y8. */
static void
color_grid(rr *r, const t3 *g, u32 seed)
{
    for (u32 q = 0; q < 8; q++) {
        u32 h = texel_hash(seed, q, 0);
        if (g->p == &pk_y8)
            h = (h & 0xff000000u) | (h & 0xffu) * 0x010101u;
        u32 v = pk_decode(g->p, pk_encode(g->p, h));
        if (!g->p->bits[0])
            v = (v & 0x00ffffffu) | (h & 0xff000000u);
        t3v c[4];
        t3_corners(c, (float) (8 * q), 0.0f, (float) (8 * q + 8), 8.0f, 0, st_unit);
        for (u32 k = 0; k < 4; k++)
            c[k].c = v;
        t3_quadv(r, VTX_Z | VTX_W0 | VTX_PKCOLOR, c);
        for (u32 y = 0; y < 8; y++)
            for (u32 x = 0; x < 8; x++)
                want[y * g->cb.w + 8 * q + x] = v;
    }
    t3_flush(r);
}

static void
color_case(rr *r, u32 fmt, const char *what, u32 seed)
{
    t3 g;
    if (!t3_open(r, &g, 64, 8, fmt, BG))
        return;
    reg(r, SE_CNTL, SE_FLAT);
    color_grid(r, &g, seed);
    t3_check(r, what, &g, 0, ALL, 0);
    t3_close(r);
}

/* E128 */
static void
color_565_8888(rr *r)
{
    if (!rr_case(r, "rreg-e-color-565-8888",
                 "Mesa radeon_reg.h RB3D_CNTL COLOR_FORMAT 4 RGB565, 6 ARGB8888; 3D doc Colour buffer"))
        return;
    color_case(r, 4, "RGB565", 128);
    color_case(r, 6, "ARGB8888, alpha written", 1281);
}

/* E129 */
static void
color_formats(rr *r)
{
    if (!rr_case(r, "rreg-e-color-formats",
                 "Mesa radeon_reg.h COLOR_FORMAT 3 ARGB1555, 7 RGB332, 8 Y8, 15 ARGB4444; 3D doc Colour buffer"))
        return;
    color_case(r, 3, "ARGB1555", 129);
    color_case(r, 7, "RGB332", 1291);
    color_case(r, 8, "Y8 (grey colours)", 1292);
    color_case(r, 15, "ARGB4444", 1293);
}

/* ---- bump mapping ---- */

/* A 16x16 bump map of format 20 (V8U8, du in byte 0) on unit 2, every texel (du, dv), set `set`. */
static void
bump_put(rr *r, u32 set, int du, int dv)
{
    u32 off = rr_alloc(r, 4096, 4096);
    for (u32 i = 0; i < 256; i++)
        vwr16(r, off + 2 * i, (u16) (((u32) (u8) dv << 8) | (u8) du));
    t3_unit(r, 2, 0, 20 | TXF_SIZE(4, 4) | TXF_ROUTE(set), rr_mc(r, off));
}

/* E125 */
static void
bump_scale(rr *r)
{
    if (!rr_case(r, "rreg-e-bump-scale",
                 "3D doc Bump mapping registers: du, dv two's complement; over 127 or 128 is open (XP 6.13.3276 trace "
                 "layout 04002050h)"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 64, 16, 4, BG))
        return;
    rr_note(r, "open: du 127 with the identity moves the map 127/128 or 127/127 of its width; counts only");
    tex_fill(&t, texl, 64, 16, &pk_565, 125);
    u32 off = tex_put(r, 0, &pk_565, texl, 64, 16);
    t3_unit(r, 0, 0, 4 | TXF_SIZE(6, 4) | TXF_ROUTE(1), rr_mc(r, off));
    t3_stage(r, 1, CB_PASS(0), AB_PASS(0));
    bump_put(r, 0, 127, 0);
    reg(r, PP_ROT_MATRIX_0, 0x09000000);
    reg(r, PP_ROT_MATRIX_1, 0x08000100);
    reg(r, PP_CNTL, 0x04002050);
    /* set 1 a quarter texel left: texel x - 1 under /128, x under /127 */
    const float st[8] = { 0.0f, 0.0f, 1.0f, 1.0f, -0.25f / 64.0f, 0.0f, 1.0f - 0.25f / 64.0f, 1.0f };
    t3_quad(r, 0.0f, 0.0f, 64.0f, 16.0f, 2, st);
    t3_flush(r);
    u32 by128 = 0, by127 = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 64; x++) {
            u32 got = rr_px(r, &g.cb, x, y);
            by128 += got == pk_encode(&pk_565, texl[y * 64 + ((x + 63) & 63)]);
            by127 += got == pk_encode(&pk_565, texl[y * 64 + x]);
        }
    rr_info(r, "du 127: pixels as du/128 (of 1024)", by128);
    rr_info(r, "du 127: pixels as du/127 (of 1024)", by127);
    t3_close(r);
}

/* E126 */
static void
bump_unit(rr *r)
{
    if (!rr_case(r, "rreg-e-bump-unit",
                 "3D doc Bump mapping: ATI's driver puts the map on unit 2; whether unit 0 or 1 can hold it is open"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 4, BG))
        return;
    rr_note(r, "open: counts of pixels moved by a du 64 map on unit 1, bumping unit 0");
    tex_fill(&t, texl, 16, 16, &pk_565, 126);
    u32 off = tex_put(r, 0, &pk_565, texl, 16, 16);
    t3_unit(r, 0, 0, 4 | TXF_SIZE(4, 4) | TXF_ROUTE(1), rr_mc(r, off));
    t3_stage(r, 1, CB_PASS(0), AB_PASS(0));
    u32 boff = rr_alloc(r, 4096, 4096);
    for (u32 i = 0; i < 256; i++)
        vwr16(r, boff + 2 * i, 64);
    t3_unit(r, 1, 0, 20 | TXF_SIZE(4, 4) | TXF_ROUTE(0), rr_mc(r, boff));
    reg(r, PP_ROT_MATRIX_0, 0x09000000);
    reg(r, PP_ROT_MATRIX_1, 0x08000100);
    reg(r, PP_CNTL, PP_BUMP | PP_BUMPED(0) | PP_TEX(0) | PP_TEX(1) | PP_BLEND(1));
    const float st[8] = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f };
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 2, st);
    t3_flush(r);
    u32 moved = 0, still = 0;
    for (u32 y = 0; y < 16; y++)
        for (u32 x = 0; x < 16; x++) {
            u32 got = rr_px(r, &g.cb, x, y);
            moved += got == pk_encode(&pk_565, texl[y * 16 + ((x + 8) & 15)]);
            still += got == pk_encode(&pk_565, texl[y * 16 + x]);
        }
    rr_info(r, "map on unit 1: pixels moved by 8 texels (of 256)", moved);
    rr_info(r, "map on unit 1: pixels unmoved (of 256)", still);
    t3_close(r);
}

/* ---- rows whose outcome the docs leave open ---- */

/* E63 */
static void
tex_3d(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-3d",
                 "Mesa radeon_reg.h PP_CNTL TEX_3D_ENABLE_0 [29]; Mesa's r100 driver refuses GL_TEXTURE_3D "
                 "(radeonUpdateTextureUnit): no layout known"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "no source gives the volume's depth field or slice layout: slices 16x16 red, green, blue, white one "
               "after another, R (Q0) 0.4; the pixel only");
    u32 off = rr_alloc(r, 4 * 1024, 4096);
    for (u32 s = 0; s < 4; s++)
        rr_vfill32(r, off + s * 1024, 1024, lv_color[s == 3 ? 7 : s]);
    t3_one(r, 0, 0, 6 | TXF_SIZE(4, 4), rr_mc(r, off));
    reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0) | PP_TEX_3D_0);
    t3v c[4];
    t3_corners(c, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    for (u32 k = 0; k < 4; k++)
        c[k].q[0] = 0.4f;
    t3_quadv(r, VTX_Z | VTX_W0 | VTX_PKCOLOR | VTX_ST0 | VTX_Q0, c);
    t3_flush(r);
    rr_info(r, "TEX_3D_ENABLE_0: pixel (8, 8)", got_px(r, &g, 8, 8));
    t3_close(r);
}

/* E64 */
static void
shadow(rr *r)
{
    if (!rr_case(r, "rreg-e-shadow",
                 "Mesa radeon_reg.h PP_CNTL SHADOW_ENABLE [3], PP_MISC SHADOW_ID_AUTO_INC [20], SHADOW_FUNC [21], "
                 "SHADOW_PASS [22], TXFORMAT 16/17; no driver uses them"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "no source gives the compare: SHADOW16 texels 0-FFFFh hashed, each function; pixels only");
    u32 off = rr_alloc(r, 4096, 4096);
    for (u32 i = 0; i < 256; i++)
        vwr16(r, off + 2 * i, (u16) texel_hash(64, i & 15, i >> 4));
    static const char *const px[4] = { "FUNC EQUAL, PASS_1: pixel (0, 0)", "FUNC NEQUAL, PASS_1: pixel (0, 0)",
                                       "FUNC EQUAL, PASS_2: pixel (0, 0)", "FUNC NEQUAL, PASS_2: pixel (0, 0)" };
    static const char *const nw[4] = { "FUNC EQUAL, PASS_1: pixels not the background (of 256)",
                                       "FUNC NEQUAL, PASS_1: pixels not the background (of 256)",
                                       "FUNC EQUAL, PASS_2: pixels not the background (of 256)",
                                       "FUNC NEQUAL, PASS_2: pixels not the background (of 256)" };
    for (u32 k = 0; k < 4; k++) {
        t3_one(r, 0, 0, 16 | TXF_SIZE(4, 4), rr_mc(r, off));
        reg(r, PP_CNTL, PP_TEX(0) | PP_BLEND(0) | PP_SHADOW);
        reg(r, PP_MISC, 0x700 | (k << 21)); /* SHADOW_FUNC [21], SHADOW_PASS [22] */
        rr_clear(r, &g.cb, BG);
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
        t3_flush(r);
        rr_info(r, px[k], got_px(r, &g, 0, 0));
        rr_info(r, nw[k], count_off(r, &g, 0, 0, 16, 16, BG, 0));
    }
    t3_close(r);
}

/* E94 */
static void
apple_yuv(rr *r)
{
    if (!rr_case(r, "rreg-e-apple-yuv",
                 "Mesa radeon_reg.h TXFORMAT APPLE_YUV_MODE [5], ALPHA_MASK_ENABLE [28]: names only, no driver sets "
                 "them"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "meanings open: pixels that change when each bit is set");
    u32 off = yuv422_put(r, 10, 0);
    t3_one(r, 0, TXL_YUV_RGB, 10 | TXF_SIZE(4, 4), rr_mc(r, off));
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    for (u32 i = 0; i < 256; i++)
        texl2[i] = got_px(r, &g, i & 15, i >> 4);
    reg(r, PP_TXFORMAT(0), 10 | TXF_SIZE(4, 4) | TXF_APPLE_YUV);
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    u32 differ = 0;
    for (u32 i = 0; i < 256; i++)
        differ += got_px(r, &g, i & 15, i >> 4) != texl2[i];
    rr_info(r, "VYUY422 with APPLE_YUV_MODE: pixels changed (of 256)", differ);
    rr_info(r, "APPLE_YUV_MODE: pixel (0, 0)", got_px(r, &g, 0, 0));

    ctex t;
    tex_fill(&t, texl, 16, 16, &pk_8888, 94);
    off = tex_put(r, 0, &pk_8888, texl, 16, 16);
    t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4) | TXF_ALPHA_MASK, rr_mc(r, off));
    rr_clear(r, &g.cb, BG);
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    differ = 0;
    for (u32 i = 0; i < 256; i++)
        differ += rr_px(r, &g.cb, i & 15, i >> 4) != texl[i];
    rr_info(r, "ARGB8888 with ALPHA_MASK_ENABLE: pixels not the texel (of 256)", differ);
    t3_close(r);
}

/* E118 */
static void
arg_t3(rr *r)
{
    if (!rr_case(r, "rreg-e-arg-t3",
                 "Mesa radeon_reg.h colour arguments 16, 17 (T3), alpha argument 8 (T3_ALPHA); 3D doc: the R100 has no "
                 "unit 3, what they read is open"))
        return;
    t3 g;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    rr_note(r, "open: the values the three T3 arguments read, units 0-2 holding white");
    u32 off = rr_alloc(r, 4096, 4096);
    rr_vfill32(r, off, 1024, 0xffffffff);
    for (u32 n = 0; n < 3; n++)
        t3_unit(r, n, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    reg(r, PP_CNTL, PP_TEX(0) | PP_TEX(1) | PP_TEX(2) | PP_BLEND(0));
    t3_stage(r, 0, 0x00810010, 0x00810008); /* T3 colour x 1, T3 alpha x 1 */
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    rr_info(r, "T3 colour (16) and T3 alpha (8): pixel (0, 0)", got_px(r, &g, 0, 0));
    t3_stage(r, 0, 0x00810011, 0x00810008); /* T3 alpha replicated */
    t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
    t3_flush(r);
    rr_info(r, "T3 alpha as colour (17): pixel (0, 0)", got_px(r, &g, 0, 0));
    t3_close(r);
}

/* E85: the codes the KMS checker calls invalid; last, a case that could leave the engine wedged */
static void
tex_invalid(rr *r)
{
    if (!rr_case(r, "rreg-e-tex-invalid",
                 "Linux r100.c r100_track_compress_size/texture check: TXFORMAT 9 and 13 invalid; what the chip draws "
                 "is open"))
        return;
    t3   g;
    ctex t;
    if (!t3_open(r, &g, 16, 16, 6, BG))
        return;
    tex_fill(&t, texl, 16, 16, &pk_8888, 85);
    u32       off      = tex_put(r, 0, &pk_8888, texl, 16, 16);
    const u32 codes[2] = { 9, 13 };
    for (u32 i = 0; i < 2; i++) {
        rr_clear(r, &g.cb, BG);
        t3_one(r, 0, 0, codes[i] | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
        t3_quad(r, 0.0f, 0.0f, 16.0f, 16.0f, 1, st_unit);
        t3_flush(r);
        rr_info(r, i ? "code 13: pixels written (of 256)" : "code 9: pixels written (of 256)",
                count_off(r, &g, 0, 0, 16, 16, BG, 0));
        rr_info(r, i ? "code 13: pixel (0, 0)" : "code 9: pixel (0, 0)", got_px(r, &g, 0, 0));
    }
    /* the engine still draws a valid texture after them */
    t3_one(r, 0, 0, 6 | TXF_ALPHA | TXF_SIZE(4, 4), rr_mc(r, off));
    draw_sampled(r, &g, &t, st_unit, 0);
    t3_check(r, "ARGB8888 after codes 9 and 13", &g, 0, ALL, 0);
    t3_close(r);
}

void
rr_cases_3dtex(rr *r)
{
    alpha_test(r);
    anti_alias(r);
    filters(r);
    aniso(r);
    lod_bias(r);
    max_mip(r);
    wrap(r);
    wrap_mirror(r);
    border(r);
    wrapen(r);
    yuv_rgb_case(r);
    yuv_temp(r);
    tex_565_8888(r);
    tex_i8_ai88_332(r);
    tex_y8(r);
    yuv422_chroma(r);
    tex_dxt1(r);
    tex_dxt35(r);
    tex_rgba8888(r);
    alpha_in_map(r);
    npot_limits(r);
    tex_signed(r);
    st_route(r);
    tex_endian(r);
    chroma_zero(r);
    perspective(r);
    cube_sizes(r);
    cube_edges(r);
    cube_unit2_bug(r);
    tex_levels(r);
    tex_tiling(r);
    tex_tile_opt(r);
    dxt_tiled(r);
    planar_limits(r);
    dot_alpha(r);
    color_565_8888(r);
    color_formats(r);
    bump_scale(r);
    bump_unit(r);
    apple_yuv(r);
    arg_t3(r);
    tex_3d(r);
    shadow(r);
    tex_invalid(r);
}
