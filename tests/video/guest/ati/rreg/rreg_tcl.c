/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg-t-*: the R100's transform, clipping and lighting unit
 *          (matrix rows T1 to T78 of kind reg and pm4): its vector and
 *          scalar ports and memories, the materials, OUTPUT_VTX_FMT and
 *          _SEL, MATRIX_SELECT, UCP_VERT_BLEND_CTL, TEXTURE_PROC_CTL,
 *          LIGHT_MODEL_CTL and PER_LIGHT_CTL, STATE_FLUSH, then the
 *          transform, lighting, fog, texture coordinate generation,
 *          clipping and the guard band, and the handoff to setup. Runs
 *          after the 3D blocks.
 *
 *          Each case loads matrices, lights and scalars through
 *          SE_TCL_VECTOR/SCALAR_INDX_REG and _DATA_REG with one-register
 *          type-0 packets, as Mesa's r100 driver (radeon_state_init.c,
 *          radeon_state.c) and ATI's 4.13.7189 drivers do, then draws
 *          untransformed vertices through the TCL with 3D_DRAW_IMMD (29h,
 *          VF_CNTL 3B4h as ATI's Direct3D drivers send it) or
 *          3D_RNDR_GEN_INDX_PRIM (23h, 0354h as Mesa 7.7.1 sends it). The
 *          CPU reference computes the transform, lighting, fog, texture
 *          coordinates and clipping in floating point from the formulas
 *          of doc/hardware/ati-radeon-tcl.md (Arithmetic), then
 *          rasterises the result by the 3D chapter's setup: divide by W,
 *          the viewport, OpenGL pixel centres (SE_CNTL bit 27). The fill
 *          convention and colour rounding are open (3D chapter, Open
 *          hardware checks): pixels within 0.3 of an edge are not decided
 *          and channels may differ by 1 (2 where fog or two terms add).
 *
 *          The TCL is the R100's alone (doc "Which chips have it"): on
 *          the Radeon 7000 (RV100) a case checks only what the docs give
 *          for it, a TCL_ENABLE draw that draws nothing, or skips. Each
 *          case leaves SE_CNTL_STATUS as the block found it, the CP's
 *          packets read and the 3D caches flushed.
 *
 *          Sources: Mesa 20.3.5's classic r100 driver (radeon_reg.h,
 *          radeon_state.c, radeon_state_init.c, radeon_tcl.c,
 *          radeon_sanity.c; Copyright ATI Technologies and VA Linux
 *          Systems, Keith Whitwell, Gareth Hughes, MIT licence), Linux
 *          2.6.32 radeon_drv.h and radeon_state.c, the M6 Register
 *          Reference Guide (RRG-216M6-00-01OEM, PLL 15h), OpenGL 1.2.1
 *          (2.13.1 lighting, 3.10 fog) and ATI driver traces on the
 *          emulator, as the TCL chapter cites them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers only this block uses (Mesa radeon_reg.h, Linux radeon_drv.h) ---- */

#define PP_MISC            0x1c14
#define PP_FOG_COLOR       0x1c18
#define RB3D_ZSTENCILCNTL  0x1c2c
#define PP_CNTL            0x1c38
#define RB3D_CNTL          0x1c3c
#define RB3D_COLOROFFSET   0x1c40
#define RE_WIDTH_HEIGHT    0x1c44
#define RB3D_COLORPITCH    0x1c48
#define SE_CNTL            0x1c4c
#define SE_COORD_FMT       0x1c50
#define PP_TXFILTER_0      0x1c54
#define PP_TXFORMAT_0      0x1c58
#define PP_TXOFFSET_0      0x1c5c
#define PP_TXCBLEND_0      0x1c60
#define PP_TXABLEND_0      0x1c64
#define SE_VPORT_XSCALE    0x1d98 /* then XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET */
#define SE_PORT_DATA0      0x2000
#define SE_VTX_FMT         0x2080
#define SE_VF_CNTL         0x2084
#define SE_CNTL_STATUS     0x2140
#define TCL_VECTOR_INDX    0x2200
#define TCL_VECTOR_DATA    0x2204
#define TCL_SCALAR_INDX    0x2208
#define TCL_SCALAR_DATA    0x220c
#define TCL_MATERIAL       0x2210 /* emissive, ambient, diffuse, specular: R, G, B, A each */
#define TCL_SHININESS      0x2250
#define TCL_OUTPUT_VTX_FMT 0x2254
#define TCL_OUTPUT_VTX_SEL 0x2258
#define TCL_MATRIX_SEL_0   0x225c
#define TCL_MATRIX_SEL_1   0x2260
#define TCL_UCP_VERT_BLEND 0x2264
#define TCL_TEX_PROC_CTL   0x2268
#define TCL_LIGHT_MODEL    0x226c
#define TCL_PER_LIGHT_0    0x2270 /* to _3 at 227Ch: light 2k [7:0], 2k + 1 [23:16] */
#define TCL_2280           0x2280 /* no name in any header */
#define TCL_STATE_FLUSH    0x2284
#define RE_TOP_LEFT        0x26c0
#define AUX_SCISSOR_CNTL   0x26f0
#define PLL_PWRMGT_CNTL    0x15

/* type-3 opcodes (3D chapter, Draw packets) */
#define OP_RNDR_GEN_INDX_PRIM 0x23
#define OP_DRAW_IMMD          0x29

/* SE_CNTL, SE_COORD_FMT, RB3D_CNTL, PP_CNTL, PP_FOG_COLOR (3D chapter) */
#define SE_GL          0x1b00aadfu /* Catalyst 6.2 and 7189 OpenGL: CCW, both faces solid, Gouraud, viewport X Y Z, GL centres, round, 1/16 */
#define SE_FLAT        0x1b00a5dfu /* the same, diffuse and alpha flat from the last vertex */
#define COORD_W        0x00010000u /* W0_IS_NOT_1_OVER_W0: setup divides by W (every TCL driver) */
#define CF_ARGB8888    (6u << 10)
#define PP_TEX0        0x00001010u /* TEX_0_ENABLE, TEX_BLEND_0_ENABLE */
#define PP_SPECULAR    0x00200000u
#define PP_FOG         0x00400000u
#define FOG_SPEC_ALPHA 0x06000000u /* FOG_USE 3: the specular alpha */

/* the vertex format: draw packets, SE_VTX_FMT and OUTPUT_VTX_FMT alike */
#define VF_W0      0x00000001u
#define VF_FPCOLOR 0x00000002u
#define VF_FPALPHA 0x00000004u
#define VF_PKCOLOR 0x00000008u
#define VF_PKSPEC  0x00000040u
#define VF_ST0     0x00000080u
#define VF_ST1     0x00000100u
#define VF_Q1      0x00000200u
#define VF_ST2     0x00000400u
#define VF_Q2      0x00000800u
#define VF_ST3     0x00001000u
#define VF_Q3      0x00002000u
#define VF_Q0      0x00004000u
#define VF_N0      0x00040000u
#define VF_Z       0x80000000u

/* VF_CNTL */
#define PRIM_TRI_LIST  4u
#define PRIM_RECT_LIST 8u
#define WALK_IND       0x10u
#define WALK_DATA      0x30u
#define VC_RGBA        0x40u
#define VC_MAOS        0x80u
#define VC_RADEON      0x100u
#define VC_TCL         0x200u
#define D3D_TCL        (VC_TCL | VC_RADEON | VC_MAOS | WALK_DATA) /* 3B0h: ATI's Direct3D 29h TCL draws */
#define MESA_TCL       (VC_TCL | VC_RADEON | VC_RGBA | WALK_IND)  /* 350h: Mesa 7.7.1's 23h draws */

/* OUTPUT_VTX_FMT values the drivers send */
#define OUT_D3D 0x800000c9u /* Z0 W0 PK_DIFFUSE PK_SPEC ST0 (7189 D3D) */

/* OUTPUT_VTX_SEL */
#define SEL_XYZW      0x01u
#define SEL_DIFFUSE   0x02u
#define SEL_SPECULAR  0x04u
#define SEL_NAN       0x08u
#define SEL_INORDER   0x10u
#define SEL_TEX0(src) ((u32) (src) << 16)
#define SEL_COMPUTED  8u

/* UCP_VERT_BLEND_CTL */
#define UCP_CLIP       0x00000001u
#define UCP_MODEL      0x00000002u
#define UCP_EN(p)      (4u << (p))
#define FOG_EXP        0x00000100u
#define FOG_EXP2       0x00000200u
#define FOG_LINEAR     0x00000300u
#define RNG_FOG        0x00000400u
#define LIGHT_TWOSIDE  0x00000800u
#define UCP_BIT15      0x00008000u
#define WGT_MINUS_ONE  0x00400000u
#define FRONT_IS_CCW   0x10000000u
#define CULL_FRONT     0x20000000u
#define CULL_BACK      0x40000000u
#define FORCE_W_TO_ONE 0x80000000u

/* TEXTURE_PROC_CTL */
#define TP_TEXGEN(k)    (1u << (k))
#define TP_TEXMAT(k)    (16u << (k))
#define TP_INPUT(k, in) ((u32) (in) << (16 + 4 * (k)))
enum { IN_OBJ = 4,
       IN_EYE,
       IN_EYE_NORMAL,
       IN_EYE_REFLECT,
       IN_EYE_NORMALIZED };

/* LIGHT_MODEL_CTL */
#define LM_LIGHTING     0x001u
#define LM_MODEL_SPACE  0x002u
#define LM_LOCAL_VIEWER 0x004u
#define LM_NORMALIZE    0x008u
#define LM_RESCALE      0x010u
#define LM_SPECULAR     0x020u
#define LM_COMBINE      0x040u
#define LM_LIGHT_ALPHA  0x080u
#define LM_LOCAL_VEC_GL 0x100u
#define LM_NO_NORMAL    0x200u
#define LM_SRC(term, s) ((u32) (s) << (16 + 2 * (term)))
enum { T_EMISSIVE,
       T_AMBIENT,
       T_DIFFUSE,
       T_SPECULAR };
enum { S_PREMULT,
       S_MULT,
       S_VDIFFUSE,
       S_VSPECULAR };

/* a light's PER_LIGHT_CTL byte */
#define PL_ENABLE   0x01u
#define PL_AMBIENT  0x02u
#define PL_SPECULAR 0x04u
#define PL_LOCAL    0x08u
#define PL_SPOT     0x10u
#define PL_DUAL     0x20u
#define PL_RANGE    0x40u
#define PL_CONSTANT 0x80u

/* the memories (Mesa radeon_reg.h) */
#define VS_LIGHT_AMBIENT  64
#define VS_EYE2CLIP       112
#define VS_UCP            116
#define VS_GLOBAL_AMBIENT 122
#define VS_FOG_PARAM      123
#define VS_EYE_VECTOR     124
#define SS_GUARD          48 /* VERT_CLIP, VERT_DISCARD, HORZ_CLIP, HORZ_DISCARD */
#define SS_SHININESS      60

/* the 7189 Direct3D slots: MATRIX_SELECT_0 76543210h, _1 FEDCBA98h (doc Vector memory) */
#define SEL0_D3D 0x76543210u
#define SEL1_D3D 0xfedcba98u
enum { SLOT_MV      = 0,
       SLOT_IT      = 4,
       SLOT_MP      = 8,
       SLOT_TEXMAT0 = 12 };

#define FLT_BIG 3.40282347e38f /* FLT_MAX, Mesa's range cutoff */
#define CLEAR   0x11223344u    /* what the colour buffer holds before a draw */
#define RED     0xffff0000u
#define GREEN   0xff00ff00u
#define BLUE    0xff0000ffu
#define WHITE   0xffffffffu
#define EDGE    0.3 /* pixels within this of an edge are not decided */

static const float ID[16]   = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static const float HALF[16] = { 0.5f, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

/* ---- arithmetic (no C library: x87 through gcc, sqrt by fsqrt) ---- */

static u32
fbits(float f)
{
    union {
        float f;
        u32   u;
    } v;
    v.f = f;
    return v.u;
}

static double
xsqrt(double x)
{
    double r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

static double
xabs(double x)
{
    return x < 0 ? -x : x;
}

static double
xfloor(double x)
{
    double t = (double) (int) x;
    return t > x ? t - 1 : t;
}

#define LN2 0.69314718055994530942

/* ln x for x > 0: x = m 2^e with m in [0.75, 1.5], then 2 atanh((m - 1) / (m + 1)). */
static double
xln(double x)
{
    int e = 0;
    while (x > 1.5) {
        x *= 0.5;
        e++;
    }
    while (x < 0.75) {
        x *= 2;
        e--;
    }
    double z = (x - 1) / (x + 1), z2 = z * z, term = z, sum = 0;
    for (int k = 1; k < 41; k += 2) {
        sum += term / k;
        term *= z2;
    }
    return 2 * sum + e * LN2;
}

/* e^x: x = k ln 2 + r, |r| <= ln 2 / 2, then the series. */
static double
xexp(double x)
{
    if (x < -700)
        return 0;
    int k = 0;
    while (x > 0.35) {
        x -= LN2;
        k++;
    }
    while (x < -0.35) {
        x += LN2;
        k--;
    }
    double term = 1, sum = 1;
    for (int i = 1; i < 24; i++) {
        term *= x / i;
        sum += term;
    }
    for (; k > 0; k--)
        sum *= 2;
    for (; k < 0; k++)
        sum *= 0.5;
    return sum;
}

/* a^b, 0^0 = 1 (GL 1.2.1 2.13.1) */
static double
xpow(double a, double b)
{
    if (b == 0)
        return 1;
    if (a <= 0)
        return 0;
    return xexp(b * xln(a));
}

static double
clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1
                             : v;
}

static double
dot3(const double *a, const double *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
normalise(double *v)
{
    double l = xsqrt(dot3(v, v));
    if (l > 0)
        for (int k = 0; k < 3; k++)
            v[k] /= l;
}

/* out = m p, m four rows */
static void
xf(const float *m, const double *p, double *out)
{
    for (int i = 0; i < 4; i++)
        out[i] = m[4 * i] * p[0] + m[4 * i + 1] * p[1] + m[4 * i + 2] * p[2] + m[4 * i + 3] * p[3];
}

/* ARGB8888 of an RGBA colour 0 to 1 */
static u32
argb(const double *c)
{
    u32 v[4];
    for (int k = 0; k < 4; k++)
        v[k] = (u32) (clamp01(c[k]) * 255 + 0.5);
    return (v[3] << 24) | (v[0] << 16) | (v[1] << 8) | v[2];
}

/* a packed colour, B [7:0] G R A [31:24] (VF_CNTL COLOR_ORDER 0), as RGBA 0 to 1 */
static void
unpack(u32 c, double *out)
{
    out[0] = ((c >> 16) & 0xff) / 255.0;
    out[1] = ((c >> 8) & 0xff) / 255.0;
    out[2] = (c & 0xff) / 255.0;
    out[3] = (c >> 24) / 255.0;
}

/* ---- the case's frame ---- */

static struct {
    int saved;
    u32 status; /* SE_CNTL_STATUS as the block found it */
} keep;

/* What the case has set, for the reference: the CPU's copy of each state the TCL reads. */
static struct {
    u32    sel, ucp, pp, fogc;
    float  mv[16], it[16], mp[16];
    float  guard[4];    /* scalars 48 to 51 */
    float  plane[6][4]; /* octwords 116 to 121 */
    double vp[4];       /* XSCALE, XOFFSET, YSCALE, YOFFSET */
} hs;

/* a light and the scene's lighting state (doc Vector memory, Scalar memory, Light block) */
enum { S_DCD,
       S_SPOT_EXP,
       S_SPOT_CUT,
       S_THRESH,
       S_RANGE,
       S_INV_C };
typedef struct light_t {
    u32   ctl;
    float amb[4], dif[4], spe[4], pos[4], spot[4], att[4]; /* octwords 64, 72, 80, 88, 96, 104 + i; att (q, l, c, 0) */
    float sc[6];                                           /* scalars i, 8 + i, ..., 40 + i */
} light_t;

static struct {
    u32     model;
    float   global[4];
    float   mat[16]; /* 2210h to 224Ch */
    float   shininess;
    float   fog[4], eye[4]; /* octwords 123, 124 */
    light_t l[8];
} sc;

static rr_surf fb;
static u32    *ref;
static u8     *msk;

static int
begin(rr *r, const char *id, const char *source, int r100_only)
{
    if (!rr_case(r, id, source))
        return 0;
    if (!keep.saved) {
        keep.saved  = 1;
        keep.status = rd(r, SE_CNTL_STATUS);
    }
    if (r100_only && !r->tcl) {
        rr_skip(r, "RV100: no TCL (doc Which chips have it); rreg-t-rv100-draw checks its TCL_ENABLE draws");
        return 0;
    }
    if (!rr_cp_start(r, 4096)) {
        rr_skip(r, "CP did not start");
        return 0;
    }
    return 1;
}

static void
reg(rr *r, u32 a, u32 v)
{
    rr_pkt0_one(r, a, v);
}

/* the ring read, the caches flushed, the engines idle */
static void
settle(rr *r)
{
    rr_cp_wait(r, 2000);
    rr_flush_idle(r);
}

static void
done(rr *r)
{
    reg(r, SE_CNTL_STATUS, keep.status);
    settle(r);
}

static u32 fifo_free;

/* an MMIO write once the command FIFO has room (the DDX's RADEONWaitForFifo) */
static void
mw(rr *r, u32 a, u32 v)
{
    if (!fifo_free) {
        u32 t0 = plat_ms();
        while (!(fifo_free = rd(r, RBBM_STATUS) & CMDFIFO_AVAIL) && plat_ms() - t0 <= 2000)
            ;
        if (!fifo_free) {
            rr_stuck(r, "command FIFO full");
            fifo_free = 64;
        }
    }
    fifo_free--;
    wr(r, a, v);
}

/* ---- uploads (doc Port uploads) ---- */

/* n floats to the vector port from octword start at stride, after STATE_FLUSH (Mesa, Linux radeon_emit_vectors) */
static void
vec(rr *r, u32 start, u32 stride, u32 n, const float *f)
{
    u32 d[64];
    for (u32 i = 0; i < n; i++)
        d[i] = fbits(f[i]);
    reg(r, TCL_STATE_FLUSH, 0);
    reg(r, TCL_VECTOR_INDX, start | (stride << 16));
    rr_pkt0_same(r, TCL_VECTOR_DATA, n, d);
}

static void
oct(rr *r, u32 at, float x, float y, float z, float w)
{
    const float f[4] = { x, y, z, w };
    vec(r, at, 1, 4, f);
}

static void
scal(rr *r, u32 start, u32 stride, u32 n, const float *f)
{
    u32 d[64];
    for (u32 i = 0; i < n; i++)
        d[i] = fbits(f[i]);
    reg(r, TCL_SCALAR_INDX, start | (stride << 16));
    rr_pkt0_same(r, TCL_SCALAR_DATA, n, d);
}

/* a matrix into slot n, its rows at octwords 4n to 4n + 3; the default slots' CPU copies follow */
static void
mat(rr *r, u32 slot, const float *m)
{
    vec(r, 4 * slot, 1, 16, m);
    if (slot == SLOT_MV)
        memcpy(hs.mv, m, sizeof(hs.mv));
    if (slot == SLOT_IT)
        memcpy(hs.it, m, sizeof(hs.it));
    if (slot == SLOT_MP)
        memcpy(hs.mp, m, sizeof(hs.mp));
}

static void
set_sel(rr *r, u32 v)
{
    hs.sel = v;
    reg(r, TCL_OUTPUT_VTX_SEL, v);
}

static void
set_ucp(rr *r, u32 v)
{
    hs.ucp = v;
    reg(r, TCL_UCP_VERT_BLEND, v);
}

static void
set_pp(rr *r, u32 v)
{
    hs.pp = v;
    reg(r, PP_CNTL, v);
}

static void
set_fogc(rr *r, u32 v)
{
    hs.fogc = v;
    reg(r, PP_FOG_COLOR, v);
}

static void
set_guard(rr *r, float vc, float vd, float hc, float hd)
{
    const float g[4] = { vc, vd, hc, hd };
    memcpy(hs.guard, g, sizeof(g));
    scal(r, SS_GUARD, 1, 4, g);
}

static void
set_plane(rr *r, int p, float a, float b, float c, float d)
{
    hs.plane[p][0] = a;
    hs.plane[p][1] = b;
    hs.plane[p][2] = c;
    hs.plane[p][3] = d;
    oct(r, VS_UCP + p, a, b, c, d);
}

static void
viewport(rr *r, double xs, double xo, double ys, double yo)
{
    const u32 v[6] = { fbits((float) xs), fbits((float) xo), fbits((float) ys), fbits((float) yo), fbits(0.5f),
                       fbits(0.5f) };
    hs.vp[0]       = xs;
    hs.vp[1]       = xo;
    hs.vp[2]       = ys;
    hs.vp[3]       = yo;
    rr_pkt0(r, SE_VPORT_XSCALE, 6, v);
}

/* The 3D state of a draw into fb (3D chapter, First triangle from reset; Catalyst 6.2 and 7189 OpenGL's SE_CNTL and
   SE_COORD_FMT for TCL draws): ARGB8888, no depth, blend, dither or scissor, the window the buffer, the viewport
   mapping clip [-1, 1] onto it. */
static void
fb_regs(rr *r)
{
    reg(r, RB3D_COLOROFFSET, rr_mc(r, fb.off));
    reg(r, RB3D_COLORPITCH, fb.pitch / 4);
    reg(r, RB3D_CNTL, CF_ARGB8888);
    reg(r, RB3D_ZSTENCILCNTL, 0);
    reg(r, RE_TOP_LEFT, 0);
    reg(r, RE_WIDTH_HEIGHT, ((fb.h - 1) << 16) | (fb.w - 1));
    reg(r, AUX_SCISSOR_CNTL, 0);
    reg(r, PP_MISC, 0x700);
    set_pp(r, 0);
    set_fogc(r, 0);
    reg(r, SE_CNTL, SE_GL);
    reg(r, SE_COORD_FMT, COORD_W);
    reg(r, SE_CNTL_STATUS, 0);
    viewport(r, fb.w / 2.0, fb.w / 2.0, -(fb.h / 2.0), fb.h / 2.0);
}

/* OUTPUT_VTX_FMT to PER_LIGHT_CTL_3 as one type-0 packet of 11, as Mesa sends them */
static void
tcl_regs(rr *r, u32 sel, u32 ucp, u32 proc, u32 model)
{
    const u32 v[11] = { OUT_D3D, sel, SEL0_D3D, SEL1_D3D, ucp, proc, model, 0, 0, 0, 0 };
    hs.sel          = sel;
    hs.ucp          = ucp;
    rr_pkt0(r, TCL_OUTPUT_VTX_FMT, 11, v);
}

/* A colour buffer of w x h, cleared, and the 3D state; on the R100 the TCL as the 7189 Direct3D driver sets it for an
   unlit draw: its slots (MODELVIEW_0 0, IT_MODELVIEW_0 4, MODELPROJECT_0 8, TEXMAT_0 12), each the identity, clip-space
   planes, the eye down +z (VS_EYE_VECTOR (0, 0, 1, 0)), no guard band (scalars 48 to 51 at 1.0, as Mesa). */
static void scene_new(void);

static void
open_tcl(rr *r, u32 w, u32 h)
{
    memset(&hs, 0, sizeof(hs));
    scene_new();
    fb = rr_surface(r, w, h, 4, 64);
    rr_clear(r, &fb, CLEAR);
    fb_regs(r);
    if (!r->tcl)
        return;
    tcl_regs(r, SEL_XYZW, UCP_CLIP, 0, 0);
    set_guard(r, 1, 1, 1, 1);
    mat(r, SLOT_MV, ID);
    mat(r, SLOT_IT, ID);
    mat(r, SLOT_MP, ID);
    mat(r, SLOT_TEXMAT0, ID);
    oct(r, VS_GLOBAL_AMBIENT, 0, 0, 0, 1);
    oct(r, VS_FOG_PARAM, 0, 0, 0, 0);
    oct(r, VS_EYE_VECTOR, 0, 0, 1, 0);
}

static void
reclear(rr *r)
{
    settle(r);
    rr_clear(r, &fb, CLEAR);
}

/* ---- vertices and draws ---- */

typedef struct tv {
    float x, y, z, w;
    float n[3];
    float fc[4]; /* FPCOLOR, FPALPHA */
    u32   c, s;  /* PKCOLOR, PKSPEC */
    float st[4][3];
} tv;

static tv
vtx(float x, float y, float z)
{
    tv v;
    memset(&v, 0, sizeof(v));
    v.x     = x;
    v.y     = y;
    v.z     = z;
    v.w     = 1;
    v.n[2]  = 1;
    v.fc[0] = 1;
    v.fc[3] = 1;
    v.c     = RED;
    v.s     = 0xff000000u;
    for (int k = 0; k < 4; k++)
        v.st[k][2] = 1;
    return v;
}

/* A vertex's dwords in the documented order (3D chapter Vertex format): X Y Z W0, N0, FPCOLOR FPALPHA PKCOLOR, PKSPEC,
   then ST and Q of each set. */
static u32
pack(u32 *d, u32 fmt, const tv *v)
{
    static const u32 stb[4] = { VF_ST0, VF_ST1, VF_ST2, VF_ST3 }, qb[4] = { VF_Q0, VF_Q1, VF_Q2, VF_Q3 };
    u32              k = 0;
    d[k++]             = fbits(v->x);
    d[k++]             = fbits(v->y);
    if (fmt & VF_Z)
        d[k++] = fbits(v->z);
    if (fmt & VF_W0)
        d[k++] = fbits(v->w);
    if (fmt & VF_N0)
        for (int i = 0; i < 3; i++)
            d[k++] = fbits(v->n[i]);
    if (fmt & VF_FPCOLOR)
        for (int i = 0; i < 3; i++)
            d[k++] = fbits(v->fc[i]);
    if (fmt & VF_FPALPHA)
        d[k++] = fbits(v->fc[3]);
    if (fmt & VF_PKCOLOR)
        d[k++] = v->c;
    if (fmt & VF_PKSPEC)
        d[k++] = v->s;
    for (int s = 0; s < 4; s++) {
        if (fmt & stb[s]) {
            d[k++] = fbits(v->st[s][0]);
            d[k++] = fbits(v->st[s][1]);
        }
        if (fmt & qb[s])
            d[k++] = fbits(v->st[s][2]);
    }
    return k;
}

/* 3D_DRAW_IMMD (29h): the format, VF_CNTL, then the vertices */
static void
draw_immd(rr *r, u32 fmt, u32 cntl, const tv *v, u32 n)
{
    static u32 b[1024];
    u32        k = 0;
    b[k++]       = fmt;
    b[k++]       = cntl | (n << 16);
    for (u32 i = 0; i < n; i++)
        k += pack(b + k, fmt, &v[i]);
    rr_pkt3(r, OP_DRAW_IMMD, k, b);
}

/* a triangle list through the TCL, as ATI's Direct3D drivers send it (VF_CNTL 3B4h) */
static void
tdraw(rr *r, u32 fmt, const tv *v, u32 n)
{
    draw_immd(r, fmt, D3D_TCL | PRIM_TRI_LIST, v, n);
}

/* The triangle (-1, -1), (3, -1), (-1, 3): with its cuts it covers clip [-1, 1] in x and y, the whole window. */
static void
full_tri(tv *v, const tv *proto)
{
    static const float at[3][2] = {
        { -1, -1 },
        { 3,  -1 },
        { -1, 3  }
    };
    for (int k = 0; k < 3; k++) {
        v[k]   = *proto;
        v[k].x = at[k][0];
        v[k].y = at[k][1];
    }
}

/* the rectangle (x0, y0) to (x1, y1) as two triangles */
static void
quad(tv *v, const tv *proto, float x0, float y0, float x1, float y1)
{
    const float c[6][2] = {
        { x0, y0 },
        { x1, y0 },
        { x0, y1 },
        { x0, y1 },
        { x1, y0 },
        { x1, y1 }
    };
    for (int k = 0; k < 6; k++) {
        v[k]   = *proto;
        v[k].x = c[k][0];
        v[k].y = c[k][1];
    }
}

/* ---- the reference ---- */

static void
ref_clear(void)
{
    u32 n = fb.w * fb.h;
    ref   = rr_ref_buffer(n);
    msk   = rr_mask_buffer(n);
    for (u32 i = 0; i < n; i++) {
        ref[i] = CLEAR;
        msk[i] = 1;
    }
}

static void
ref_fill(u32 v)
{
    for (u32 i = 0; i < fb.w * fb.h; i++)
        ref[i] = v;
}

/* A convex polygon of n window corners (x, y) in colour v: a pixel whose centre (GL: x + 0.5, y + 0.5) lies inside it
   by more than EDGE takes v; one within EDGE of an edge is not decided. */
static void
ref_poly(const double *xy, int n, u32 v)
{
    double area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1];
    }
    if (n < 3 || xabs(area) < 1e-9)
        return;
    double sign = area > 0 ? 1 : -1;
    for (u32 py = 0; py < fb.h; py++)
        for (u32 px = 0; px < fb.w; px++) {
            double cx = px + 0.5, cy = py + 0.5, dmin = 1e30;
            for (int i = 0; i < n; i++) {
                int    j  = (i + 1) % n;
                double ex = xy[2 * j] - xy[2 * i], ey = xy[2 * j + 1] - xy[2 * i + 1];
                double len = xsqrt(ex * ex + ey * ey);
                if (len < 1e-12)
                    continue;
                double d = sign * (ex * (cy - xy[2 * i + 1]) - ey * (cx - xy[2 * i])) / len;
                if (d < dmin)
                    dmin = d;
            }
            u32 at = py * fb.w + px;
            if (dmin > EDGE)
                ref[at] = v;
            else if (dmin > -EDGE)
                msk[at] = 0;
        }
}

/* the rectangle of window pixels [x0, x1) x [y0, y1) */
static void
ref_rect(double x0, double y0, double x1, double y1, u32 v)
{
    const double xy[8] = { x0, y0, x1, y0, x1, y1, x0, y1 };
    ref_poly(xy, 4, v);
}

typedef struct cv {
    double p[4];
} cv;

/* Sutherland-Hodgman against k . p >= 0 */
static int
clip1(const cv *in, int n, const double *k, cv *out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const cv *a = &in[i], *b = &in[(i + 1) % n];
        double    da = k[0] * a->p[0] + k[1] * a->p[1] + k[2] * a->p[2] + k[3] * a->p[3];
        double    db = k[0] * b->p[0] + k[1] * b->p[1] + k[2] * b->p[2] + k[3] * b->p[3];
        if (da >= 0)
            out[m++] = *a;
        if ((da >= 0) != (db >= 0)) {
            double t = da / (da - db);
            for (int c = 0; c < 4; c++)
                out[m].p[c] = a->p[c] + t * (b->p[c] - a->p[c]);
            m++;
        }
    }
    return m;
}

static int
clip_all(cv *a, int n, const double (*k)[4], int planes)
{
    cv b[24];
    for (int i = 0; i < planes && n; i++) {
        n = clip1(a, n, k[i], b);
        memcpy(a, b, (u32) n * sizeof(cv));
    }
    return n;
}

static void
ref_window(const cv *a, int n, u32 v)
{
    double xy[48];
    for (int i = 0; i < n; i++) {
        xy[2 * i]     = a[i].p[0] / a[i].p[3] * hs.vp[0] + hs.vp[1];
        xy[2 * i + 1] = a[i].p[1] / a[i].p[3] * hs.vp[2] + hs.vp[3];
    }
    ref_poly(xy, n, v);
}

/* Triangles of v through the TCL's clipping (doc Clipping and the guard band): MODELPROJECT_0 into clip space; a
   triangle wholly outside one discard plane is dropped; it is cut against the guard band's cut planes, z = -w and w
   and the enabled user planes (in clip space, or in object space under UCP_IN_MODEL_SPACE alone); the pieces go
   through the viewport in colour[t], or the colour of each triangle's last vertex. */
static u32 ref_pixel(const tv *v);

static void
ref_tris_in(const tv *v, u32 n, const u32 *colour)
{
    const double g[4]          = { hs.guard[0], hs.guard[1], hs.guard[2], hs.guard[3] };
    const double discard[4][4] = {
        { -1, 0,  0, g[3] },
        { 1,  0,  0, g[3] },
        { 0,  -1, 0, g[1] },
        { 0,  1,  0, g[1] }
    };
    double cut[12][4] = {
        { -1, 0,  0,  g[2] },
        { 1,  0,  0,  g[2] },
        { 0,  -1, 0,  g[0] },
        { 0,  1,  0,  g[0] },
        { 0,  0,  -1, 1    },
        { 0,  0,  1,  1    }
    };
    double user[6][4];
    int    cuts = 6, users = 0;
    for (int p = 0; p < 6; p++)
        if (hs.ucp & UCP_EN(p)) {
            for (int c = 0; c < 4; c++)
                user[users][c] = hs.plane[p][c];
            users++;
        }
    int model_space = (hs.ucp & UCP_MODEL) && !(hs.ucp & UCP_CLIP);
    if (!model_space)
        for (int u = 0; u < users; u++, cuts++)
            for (int c = 0; c < 4; c++)
                cut[cuts][c] = user[u][c];
    for (u32 t = 0; t + 2 < n; t += 3) {
        cv  a[24];
        int m = 3, dropped = 0;
        for (int k = 0; k < 3; k++) {
            const tv *x = &v[t + k];
            a[k].p[0]   = x->x;
            a[k].p[1]   = x->y;
            a[k].p[2]   = x->z;
            a[k].p[3]   = x->w;
        }
        if (model_space)
            m = clip_all(a, m, (const double(*)[4]) user, users);
        for (int k = 0; k < m; k++) {
            double o[4];
            xf(hs.mp, a[k].p, o);
            memcpy(a[k].p, o, sizeof(o));
        }
        for (int d = 0; d < 4 && m; d++) {
            int out = 0;
            for (int k = 0; k < m; k++)
                out += discard[d][0] * a[k].p[0] + discard[d][1] * a[k].p[1] + discard[d][3] * a[k].p[3] < 0;
            dropped |= out == m;
        }
        if (dropped)
            continue;
        m = clip_all(a, m, (const double(*)[4]) cut, cuts);
        if (m >= 3)
            ref_window(a, m, colour ? colour[t / 3] : ref_pixel(&v[t + 2]));
    }
}

static void
ref_tris(const tv *v, u32 n)
{
    ref_tris_in(v, n, 0);
}

/* The eye position of v: MODELVIEW_0 times it (doc Transform). */
static void
eye_pos(const tv *v, double *P)
{
    const double p[4] = { v->x, v->y, v->z, v->w };
    xf(hs.mv, p, P);
}

/* The lighting position and normal (doc Transform): as fetched under LIGHT_IN_MODELSPACE, else through MODELVIEW_0 and
   IT_MODELVIEW_0; the normal times VS_EYE_VECTOR.w under RESCALE_NORMALS, then unit length under NORMALIZE_NORMALS. */
static void
light_inputs(const tv *v, double *P, double *N)
{
    if (sc.model & LM_MODEL_SPACE) {
        P[0] = v->x;
        P[1] = v->y;
        P[2] = v->z;
        for (int k = 0; k < 3; k++)
            N[k] = v->n[k];
    } else {
        double n4[4] = { v->n[0], v->n[1], v->n[2], 0 }, o[4];
        eye_pos(v, P);
        for (int i = 0; i < 3; i++)
            o[i] = hs.it[4 * i] * n4[0] + hs.it[4 * i + 1] * n4[1] + hs.it[4 * i + 2] * n4[2];
        for (int k = 0; k < 3; k++)
            N[k] = o[k];
    }
    if (sc.model & LM_RESCALE)
        for (int k = 0; k < 3; k++)
            N[k] *= sc.eye[3];
    if (sc.model & LM_NORMALIZE)
        normalise(N);
}

static double
factor(int term, int k, const double *vc, const double *vs)
{
    switch ((sc.model >> (16 + 2 * term)) & 3) {
        case S_PREMULT:
            return term == T_EMISSIVE ? 0 : 1;
        case S_MULT:
            return sc.mat[4 * term + k];
        case S_VDIFFUSE:
            return vc[k];
        default:
            return vs[k];
    }
}

/* The doc's lighting (Arithmetic, Lighting: GL 1.2.1 2.13.1 on Mesa's layout): the lit diffuse RGBA and specular RGB. */
static void
ref_light(const double *P, const double *N, const double *vc, const double *vs, double *d, double *s)
{
    double amb[3] = { sc.global[0], sc.global[1], sc.global[2] }, lit[3] = { 0, 0, 0 }, sh[3] = { 0, 0, 0 }, V[3];
    if (sc.model & LM_LOCAL_VIEWER)
        for (int k = 0; k < 3; k++)
            V[k] = -P[k];
    else
        for (int k = 0; k < 3; k++)
            V[k] = -sc.eye[k];
    normalise(V);
    for (int i = 0; i < 8; i++) {
        const light_t *l = &sc.l[i];
        double         L[3], w = 1;
        if (!(l->ctl & PL_ENABLE))
            continue;
        if (!(l->ctl & PL_LOCAL))
            for (int k = 0; k < 3; k++)
                L[k] = l->pos[k];
        else {
            for (int k = 0; k < 3; k++)
                L[k] = l->pos[k] - P[k];
            double dist = xsqrt(dot3(L, L));
            normalise(L);
            if (l->ctl & PL_CONSTANT)
                w = l->sc[S_INV_C];
            else if (l->ctl & PL_RANGE)
                w = 1 / (l->att[2] + l->att[1] * dist + l->att[0] * dist * dist);
            if (l->ctl & PL_SPOT) {
                double S[3] = { l->spot[0], l->spot[1], l->spot[2] }, ls = dot3(L, S);
                w = ls < l->sc[S_SPOT_CUT] ? 0 : w * xpow(ls > 0 ? ls : 0, l->sc[S_SPOT_EXP]);
            }
        }
        if (l->ctl & PL_AMBIENT)
            for (int k = 0; k < 3; k++)
                amb[k] += w * l->amb[k];
        double nl = dot3(N, L);
        if (nl <= 0)
            continue;
        for (int k = 0; k < 3; k++)
            lit[k] += w * nl * l->dif[k];
        if (!(sc.model & LM_SPECULAR) || !(l->ctl & PL_SPECULAR))
            continue;
        double H[3];
        if (!(l->ctl & PL_LOCAL) && !(sc.model & LM_LOCAL_VIEWER))
            for (int k = 0; k < 3; k++)
                H[k] = l->spot[k];
        else {
            for (int k = 0; k < 3; k++)
                H[k] = L[k] + V[k];
            normalise(H);
        }
        double nh = dot3(N, H);
        if (nh > 0)
            for (int k = 0; k < 3; k++)
                sh[k] += w * xpow(nh, sc.shininess) * l->spe[k];
    }
    for (int k = 0; k < 3; k++) {
        d[k] = factor(T_EMISSIVE, k, vc, vs) + amb[k] * factor(T_AMBIENT, k, vc, vs) + lit[k] * factor(T_DIFFUSE, k, vc, vs);
        s[k] = sh[k] * factor(T_SPECULAR, k, vc, vs);
        if (sc.model & LM_COMBINE) {
            d[k] += s[k];
            s[k] = 0;
        }
    }
    d[3] = ((sc.model >> 20) & 3) == S_PREMULT ? sc.global[3] : factor(T_DIFFUSE, 3, vc, vs);
    for (int k = 0; k < 4; k++)
        d[k] = clamp01(d[k]);
    for (int k = 0; k < 3; k++)
        s[k] = clamp01(s[k]);
}

/* The doc's fog (Arithmetic, Fog): d the eye distance or depth along VS_EYE_VECTOR, then LINEAR, EXP or EXP2 of
   VS_FOG_PARAM's C and D, clamped; 1 without TCL_FOG. */
static double
ref_fog(const tv *v)
{
    double P[4], d;
    u32    mode = (hs.ucp >> 8) & 3;
    if (!mode)
        return 1;
    eye_pos(v, P);
    if (hs.ucp & RNG_FOG)
        d = xsqrt(dot3(P, P));
    else {
        double e[3] = { sc.eye[0], sc.eye[1], sc.eye[2] };
        d           = dot3(P, e);
    }
    double c = sc.fog[1], dd = sc.fog[2];
    return clamp01(mode == 3 ? c + dd * d : mode == 1 ? xexp(dd * d)
                                                      : xexp(dd * d * d));
}

/* The pixel a vertex of a uniform primitive gives: the TCL's diffuse (lit under LIGHTING_ENABLE and COMPUTE_DIFFUSE,
   else the vertex's), its specular and fog (computed under COMPUTE_SPECULAR, specular RGB 0 unlit; else the vertex's
   PKSPEC), then the pixel pipe's specular add and fog (3D chapter, Specular, fog and alpha test). */
static u32
ref_pixel(const tv *v)
{
    double vc[4], vs[4], d[4], s[3] = { 0, 0, 0 }, f, fogc[4];
    unpack(v->c, vc);
    unpack(v->s, vs);
    memcpy(d, vc, sizeof(d));
    if ((sc.model & LM_LIGHTING) && (hs.sel & (SEL_DIFFUSE | SEL_SPECULAR))) {
        double P[4], N[3], ld[4], ls[3];
        light_inputs(v, P, N);
        ref_light(P, N, vc, vs, ld, ls);
        if (hs.sel & SEL_DIFFUSE)
            memcpy(d, ld, sizeof(d));
        if (hs.sel & SEL_SPECULAR)
            memcpy(s, ls, sizeof(s));
    }
    if (hs.sel & SEL_SPECULAR)
        f = ref_fog(v);
    else {
        memcpy(s, vs, sizeof(s));
        f = vs[3];
    }
    if (hs.pp & PP_SPECULAR)
        for (int k = 0; k < 3; k++)
            d[k] = clamp01(d[k] + s[k]);
    if (hs.pp & PP_FOG) {
        unpack(hs.fogc, fogc);
        for (int k = 0; k < 3; k++)
            d[k] = d[k] * f + fogc[k] * (1 - f);
    }
    return argb(d);
}

/* Compares fb with the reference: channels within tol of it count as equal (colour rounding is open). */
static int
check_img(rr *r, const char *what, u32 tol)
{
    settle(r);
    if (tol)
        for (u32 y = 0; y < fb.h; y++)
            for (u32 x = 0; x < fb.w; x++) {
                u32 i = y * fb.w + x, got = rr_px(r, &fb, x, y), want = ref[i], ok = 1;
                if (!msk[i])
                    continue;
                for (int k = 0; k < 32; k += 8) {
                    int a = (int) ((got >> k) & 0xff), b = (int) ((want >> k) & 0xff);
                    ok &= (a > b ? a - b : b - a) <= (int) tol;
                }
                if (ok)
                    ref[i] = got;
            }
    return rr_compare(r, what, &fb, ref, msk);
}

/* the pixels of fb that a draw changed */
static u32
drawn(rr *r)
{
    u32 n = 0;
    settle(r);
    for (u32 y = 0; y < fb.h; y++)
        for (u32 x = 0; x < fb.w; x++)
            n += rr_px(r, &fb, x, y) != CLEAR;
    return n;
}

/* Draws the triangles through the TCL into a cleared buffer and compares them with their reference. */
static int
tri_check(rr *r, const char *what, u32 fmt, const tv *v, u32 n, u32 tol)
{
    reclear(r);
    tdraw(r, fmt, v, n);
    ref_clear();
    ref_tris(v, n);
    return check_img(r, what, tol);
}

/* The window-filling triangle of proto through the TCL, compared with its reference. */
static int
full_check(rr *r, const char *what, u32 fmt, const tv *proto, u32 tol)
{
    tv v[3];
    full_tri(v, proto);
    return tri_check(r, what, fmt, v, 3, tol);
}

/* the rectangle (x0, y0) to (x1, y1) through the TCL, compared */
static int
quad_check(rr *r, const char *what, u32 fmt, const tv *proto, float x0, float y0, float x1, float y1, u32 tol)
{
    tv v[6];
    quad(v, proto, x0, y0, x1, y1);
    return tri_check(r, what, fmt, v, 6, tol);
}

/* ---- the scene: lights, materials, fog and eye (Mesa's uploads) ---- */

static void
scene_new(void)
{
    memset(&sc, 0, sizeof(sc));
    sc.global[3] = 1;
    sc.eye[2]    = 1;
    for (int i = 0; i < 8; i++) {
        sc.l[i].att[2]         = 1;
        sc.l[i].sc[S_RANGE]    = FLT_BIG;
        sc.l[i].sc[S_INV_C]    = 1;
        sc.l[i].sc[S_SPOT_CUT] = -1;
    }
}

/* As Mesa radeon_state_init.c sends them: each light as one 24-dword vector write at (64 + i, stride 8) and one 6-dword
   scalar write at (i, stride 8); global ambient, fog and eye octwords; the materials and SHININESS as one type-0 packet
   of 17; LIGHT_MODEL_CTL and PER_LIGHT_CTL_0 to _3 as one of 5. */
static void
scene_upload(rr *r)
{
    for (int i = 0; i < 8; i++) {
        const light_t *l = &sc.l[i];
        float          v[24];
        memcpy(v, l->amb, 16);
        memcpy(v + 4, l->dif, 16);
        memcpy(v + 8, l->spe, 16);
        memcpy(v + 12, l->pos, 16);
        memcpy(v + 16, l->spot, 16);
        memcpy(v + 20, l->att, 16);
        vec(r, VS_LIGHT_AMBIENT + i, 8, 24, v);
        scal(r, i, 8, 6, l->sc);
    }
    vec(r, VS_GLOBAL_AMBIENT, 1, 4, sc.global);
    float fe[8];
    memcpy(fe, sc.fog, 16);
    memcpy(fe + 4, sc.eye, 16);
    vec(r, VS_FOG_PARAM, 1, 8, fe);
    u32 m[17];
    for (int k = 0; k < 16; k++)
        m[k] = fbits(sc.mat[k]);
    m[16] = fbits(sc.shininess);
    rr_pkt0(r, TCL_MATERIAL, 17, m);
    u32 lc[5] = { sc.model, 0, 0, 0, 0 };
    for (int i = 0; i < 8; i++)
        lc[1 + i / 2] |= (sc.l[i].ctl & 0xff) << (16 * (i & 1));
    rr_pkt0(r, TCL_LIGHT_MODEL, 5, lc);
}

static void
set4(float *d, float a, float b, float c, float e)
{
    d[0] = a;
    d[1] = b;
    d[2] = c;
    d[3] = e;
}

/* MODELVIEW_0 taking every vertex to the eye point (x, y, z): the lighting position uniform over a primitive */
static void
mv_point(float *m, float x, float y, float z)
{
    memset(m, 0, 16 * sizeof(float));
    m[3]  = x;
    m[7]  = y;
    m[11] = z;
    m[15] = 1;
}

/* ---- texture (3D chapter, Multitexture quad): unit 0, 16 x 16 ARGB8888 in rows, nearest, wrap, no perspective ---- */

static u32
texel(u32 i, u32 j)
{
    return 0xff000000u | ((i * 16 + 8) << 16) | ((j * 16 + 8) << 8) | 0x40;
}

static float
tc(u32 i)
{
    return (i + 0.5f) / 16;
}

static void
tex_open(rr *r, u32 format)
{
    u32 off = rr_alloc(r, 16 * 16 * 4, 4096);
    for (u32 j = 0; j < 16; j++)
        for (u32 i = 0; i < 16; i++)
            vwr32(r, off + (j * 16 + i) * 4, texel(i, j));
    reg(r, PP_TXFILTER_0, 0);
    reg(r, PP_TXFORMAT_0, format);
    reg(r, PP_TXOFFSET_0, rr_mc(r, off));
    reg(r, PP_TXCBLEND_0, 0x0080008a); /* T0 colour x diffuse */
    reg(r, PP_TXABLEND_0, 0x00800025); /* T0 alpha x diffuse alpha */
    set_pp(r, PP_TEX0);
}

/* the texel nearest coordinates (s, t), 16 a side, wrapped */
static u32
texel_at(rr *r, double s, double t)
{
    double fs = s * 16, ft = t * 16;
    double es = fs - xfloor(fs), et = ft - xfloor(ft);
    if (es < 0.05 || es > 0.95 || et < 0.05 || et > 0.95)
        rr_note(r, "reference coordinates near a texel edge: s %d/1000 t %d/1000", (int) (s * 1000), (int) (t * 1000));
    return texel((u32) ((int) xfloor(fs) & 15), (u32) ((int) xfloor(ft) & 15));
}

/* a white window-filling triangle textured at its computed coordinates, which are uniform: the texel's colour */
static int
tex_check(rr *r, const char *what, u32 fmt, const tv *proto, u32 want)
{
    tv v[3];
    full_tri(v, proto);
    reclear(r);
    tdraw(r, fmt, v, 3);
    ref_clear();
    ref_fill(want);
    return check_img(r, what, 1);
}

/* ======================================================================================================== cases */

/* T15: before any other TCL case writes them, the memories read 0 through the data ports; a slot uploaded before an
   RBBM_SOFT_RESET still draws after it. */
static void
t_mem_reset(rr *r)
{
    if (!begin(r, "rreg-t-mem-reset",
               "doc TCL Model choices: memories zeroed at power-on and kept across reset; data-port reads (model)", 1))
        return;
    rr_note(r, "the block's first case: nothing has written the TCL memories since power-on");
    u32 nz = 0;
    wr(r, TCL_VECTOR_INDX, 0 | (1u << 16));
    for (u32 i = 0; i < 512 * 4; i++)
        nz += rd(r, TCL_VECTOR_DATA) != 0;
    rr_check(r, "vector memory words not 0 at power-on (512 octwords)", 0, nz);
    nz = 0;
    wr(r, TCL_SCALAR_INDX, 0 | (1u << 16));
    for (u32 i = 0; i < 512; i++)
        nz += rd(r, TCL_SCALAR_DATA) != 0;
    rr_check(r, "scalar memory words not 0 at power-on (512)", 0, nz);

    open_tcl(r, 32, 32);
    mat(r, 2, HALF);
    reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~15u) | 2);
    memcpy(hs.mp, HALF, sizeof(hs.mp));
    tv p = vtx(0, 0, 0.5f);
    p.c  = GREEN;
    quad_check(r, "slot 2 HALF before the reset", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);

    settle(r);
    rr_engine_reset(r);
    if (!rr_cp_start(r, 4096)) {
        rr_skip(r, "CP did not restart after RBBM_SOFT_RESET");
        return;
    }
    rr_note(r, "RBBM_SOFT_RESET of CP, HI, SE, RE, PP, E2, RB, HDP (Linux r100_gpu_reset); registers written again, "
               "memories not");
    fb_regs(r);
    tcl_regs(r, SEL_XYZW, UCP_CLIP, 0, 0);
    reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~15u) | 2);
    quad_check(r, "slot 2 after RBBM_SOFT_RESET draws the same", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T1: VF_CNTL bit 9 sends the vertices through the TCL: Mesa 7.7.1's 23h from an IB with its slots, then the same
   packet without the bit (vertices as clip coordinates), then ATI's Direct3D 29h. */
static void
t_enable(rr *r)
{
    if (!begin(r, "rreg-t-enable",
               "doc Selecting the TCL; Mesa radeon_tcl.c and 7.7.1 trace (23h, VF_CNTL 0354h, slots 00020001h "
               "05430000h); 7189 D3D trace (29h 3B4h)",
               1))
        return;
    open_tcl(r, 64, 64);
    reg(r, TCL_MATRIX_SEL_0, 0x00020001);
    reg(r, TCL_MATRIX_SEL_1, 0x05430000);
    reg(r, TCL_OUTPUT_VTX_FMT, 0x80000009);
    set_sel(r, 0x02100001);
    vec(r, 0, 1, 16, HALF); /* Mesa: STATE_FLUSH, VECTOR_INDX 00010000h, 16 dwords */
    memcpy(hs.mp, HALF, sizeof(hs.mp));

    static const float at[4][2] = {
        { -1, -1 },
        { 1,  -1 },
        { -1, 1  },
        { 1,  1  }
    };
    u32 vb = rr_alloc(r, 4 * 16, 32);
    for (int k = 0; k < 4; k++) {
        vwr32(r, vb + 16 * k, fbits(at[k][0]));
        vwr32(r, vb + 16 * k + 4, fbits(at[k][1]));
        vwr32(r, vb + 16 * k + 8, fbits(0.5f));
        vwr32(r, vb + 16 * k + 12, GREEN); /* RGBA order: R and B 0 */
    }
    u32 ib[8] = { RR_PKT3(OP_RNDR_GEN_INDX_PRIM, 7), rr_mc(r, vb), 4, VF_Z | VF_PKCOLOR,
                  MESA_TCL | PRIM_TRI_LIST | (6u << 16), 0x00010000, 0x00020002, 0x00030001 };
    rr_ib(r, ib, 8);
    ref_clear();
    ref_rect(16, 16, 48, 48, GREEN);
    check_img(r, "23h with TCL_ENABLE from an IB: MODELPROJECT_0 (slot 0) halves the quad", 1);

    reclear(r);
    ib[4] &= ~VC_TCL;
    rr_ib(r, ib, 8);
    ref_clear();
    ref_fill(GREEN);
    check_img(r, "the same 23h without TCL_ENABLE: clip coordinates straight to the viewport", 1);

    tv p = vtx(0, 0, 0.5f);
    p.c  = GREEN;
    quad_check(r, "29h with TCL_ENABLE (3B4h)", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T2: on the RV100 a TCL_ENABLE draw draws nothing (model); the same draw without the bit fills the window. */
static void
t_rv100_draw(rr *r)
{
    if (!begin(r, "rreg-t-rv100-draw",
               "doc Which chips have it (RV100 no TCL), Selecting the TCL: a TCL_ENABLE draw on the RV100 draws "
               "nothing (model)",
               0))
        return;
    if (r->tcl) {
        rr_skip(r, "the row is the RV100's; rreg-t-enable covers TCL draws on the R100");
        return;
    }
    open_tcl(r, 32, 32);
    tv p = vtx(0, 0, 0.5f), v[3];
    full_tri(v, &p);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 3);
    ref_clear();
    check_img(r, "29h with TCL_ENABLE leaves the buffer", 0);

    u32 vb = rr_alloc(r, 3 * 16, 32);
    for (int k = 0; k < 3; k++) {
        vwr32(r, vb + 16 * k, fbits(v[k].x));
        vwr32(r, vb + 16 * k + 4, fbits(v[k].y));
        vwr32(r, vb + 16 * k + 8, fbits(0.5f));
        vwr32(r, vb + 16 * k + 12, GREEN);
    }
    const u32 gen[6] = { rr_mc(r, vb), 3, VF_Z | VF_PKCOLOR, MESA_TCL | PRIM_TRI_LIST | (3u << 16), 0x00010000, 2 };
    rr_pkt3(r, OP_RNDR_GEN_INDX_PRIM, 6, gen);
    check_img(r, "23h with TCL_ENABLE leaves the buffer", 0);

    reclear(r);
    draw_immd(r, VF_Z | VF_PKCOLOR, (D3D_TCL & ~VC_TCL) | PRIM_TRI_LIST, v, 3);
    ref_fill(RED);
    check_img(r, "the same 29h without TCL_ENABLE fills the window", 1);
    done(r);
}

/* T3: TCL_BYPASS is stored; a draw without TCL_ENABLE draws under it, as Catalyst 6.2 sends every draw on the 7000.
   What it does to a TCL_ENABLE draw is open. */
static void
t_bypass(rr *r)
{
    if (!begin(r, "rreg-t-bypass",
               "Mesa radeon_reg.h SE_CNTL_STATUS bit 8; Catalyst 6.2 trace (100h, no TCL_ENABLE); Launchpad 272991 "
               "(reads 100h)",
               0))
        return;
    open_tcl(r, 32, 32);
    reg(r, SE_CNTL_STATUS, 0x100);
    settle(r);
    rr_check_mask(r, "SE_CNTL_STATUS written 100h (VC_SWAP, TCL_BYPASS)", 0x103, 0x100, rd(r, SE_CNTL_STATUS));
    tv p = vtx(0, 0, 0.5f), v[3];
    full_tri(v, &p);
    draw_immd(r, VF_Z | VF_PKCOLOR, (D3D_TCL & ~VC_TCL) | PRIM_TRI_LIST, v, 3);
    ref_clear();
    ref_fill(RED);
    check_img(r, "a draw without TCL_ENABLE under TCL_BYPASS", 1);
    if (r->tcl) {
        reclear(r);
        tdraw(r, VF_Z | VF_PKCOLOR, v, 3);
        rr_note(r, "TCL_BYPASS's effect on a TCL_ENABLE draw is open (doc Selecting the TCL); 1024 is the whole buffer");
        rr_info(r, "pixels a TCL_ENABLE draw drew under TCL_BYPASS", drawn(r));
    }
    done(r);
}

/* T6: VECTOR_INDX start [15:0] and stride [23:16]: four matrices uploaded row by row at stride 4 into slots 2 to 5, each
   then MODELPROJECT_0, each drawing its own square. */
static void
t_vec_indx(rr *r)
{
    if (!begin(r, "rreg-t-vec-indx", "Linux radeon_drv.h (start, OCTWORD_STRIDE_SHIFT 16); doc Vector and scalar ports", 1))
        return;
    open_tcl(r, 64, 64);
    static const float t[4][2] = {
        { -0.5f, 0.5f  },
        { 0.5f,  0.5f  },
        { -0.5f, -0.5f },
        { 0.5f,  -0.5f }
    };
    static const u32 c[4] = { RED, GREEN, BLUE, WHITE };
    float            m[4][16];
    for (int s = 0; s < 4; s++) {
        memcpy(m[s], ID, sizeof(m[s]));
        m[s][0] = m[s][5] = 0.25f;
        m[s][3]           = t[s][0];
        m[s][7]           = t[s][1];
    }
    for (int i = 0; i < 4; i++) {
        float row[16];
        for (int s = 0; s < 4; s++)
            memcpy(row + 4 * s, m[s] + 4 * i, 4 * sizeof(float));
        vec(r, 8 + i, 4, 16, row);
    }
    ref_clear();
    for (int s = 0; s < 4; s++) {
        tv p = vtx(0, 0, 0.5f), v[6];
        p.c  = c[s];
        quad(v, &p, -1, -1, 1, 1);
        reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~15u) | (u32) (2 + s));
        tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
        memcpy(hs.mp, m[s], sizeof(hs.mp));
        ref_tris(v, 6);
    }
    check_img(r, "slots 2-5 loaded a row at a time at stride 4 (VECTOR_INDX 8+i | 40000h)", 1);
    settle(r);
    wr(r, TCL_VECTOR_INDX, 0x00080123);
    rr_info(r, "VECTOR_INDX written 00080123h reads (doc: RW, all bits in the model)", rd(r, TCL_VECTOR_INDX));
    done(r);
}

/* T7: VECTOR_DATA fills dwords 0-3 of an octword, then moves on by the stride: Mesa's 24-dword light upload at stride
   8 fills light 1's six arrays, and two stride-2 writes fill a matrix's rows 0, 2 and 1, 3. */
static void
t_vec_data(rr *r)
{
    if (!begin(r, "rreg-t-vec-data",
               "Mesa radeon_state_init.c (light at (64+i, 8), 24 dwords), radeon_sanity.c; Linux radeon_state.c; doc "
               "Vector and scalar ports",
               1))
        return;
    open_tcl(r, 32, 32);
    float rows02[8], rows13[8];
    memcpy(rows02, HALF, 16);
    memcpy(rows02 + 4, HALF + 8, 16);
    memcpy(rows13, HALF + 4, 16);
    memcpy(rows13 + 4, HALF + 12, 16);
    vec(r, 4 * SLOT_MP, 2, 8, rows02);
    vec(r, 4 * SLOT_MP + 1, 2, 8, rows13);
    memcpy(hs.mp, HALF, sizeof(hs.mp));
    scene_new();
    sc.model   = LM_LIGHTING;
    light_t *l = &sc.l[1];
    l->ctl     = PL_ENABLE | PL_AMBIENT;
    set4(l->amb, 0.2f, 0, 0, 0);
    set4(l->dif, 0, 0.6f, 0, 0);
    set4(l->pos, 0.6f, 0, 0.8f, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    quad_check(r, "light 1 from one 24-dword write at (65, stride 8); MODELPROJECT from two at stride 2",
               VF_Z | VF_N0 | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T8: DWORD_COUNT [31:28] is named only; the index fields' widths are unknown: all logged. */
static void
t_dword_count(rr *r)
{
    if (!begin(r, "rreg-t-dword-count", "Linux radeon_drv.h (DWORD_COUNT_SHIFT 28, named only); doc Open hardware checks", 1))
        return;
    open_tcl(r, 32, 32);
    settle(r);
    wr(r, TCL_VECTOR_INDX, 0xffffffffu);
    rr_info(r, "VECTOR_INDX written FFFFFFFFh reads", rd(r, TCL_VECTOR_INDX));
    wr(r, TCL_SCALAR_INDX, 0xffffffffu);
    rr_info(r, "SCALAR_INDX written FFFFFFFFh reads", rd(r, TCL_SCALAR_INDX));
    u32 d[16];
    for (int i = 0; i < 16; i++)
        d[i] = fbits(HALF[i]);
    reg(r, TCL_VECTOR_INDX, 8 | (1u << 16) | (4u << 28));
    rr_pkt0_same(r, TCL_VECTOR_DATA, 16, d);
    reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~15u) | 2);
    tv p = vtx(0, 0, 0.5f), v[6];
    quad(v, &p, -1, -1, 1, 1);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    rr_note(r, "the meaning of DWORD_COUNT is open; 256 pixels is HALF's square as if it were ignored");
    rr_info(r, "pixels drawn after a 16-dword upload with DWORD_COUNT 4", drawn(r));
    reclear(r);
    vec(r, 8, 1, 16, ID);
    reg(r, TCL_VECTOR_INDX, 0x1008 | (1u << 16));
    rr_pkt0_same(r, TCL_VECTOR_DATA, 16, d);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    rr_note(r, "start 1008h: 256 pixels if the start field stops below bit 12 or wraps at 512, 1024 if it reaches "
               "octword 1008h");
    rr_info(r, "pixels drawn after an upload at start 1008h", drawn(r));
    done(r);
}

/* T9: a VECTOR_INDX write restarts the dword count: after 11 dwords (two octwords and three dwords of a third, as
   ATI's Direct3D drivers write), a matrix uploaded at a new index lands whole. */
static void
t_vec_restart(rr *r)
{
    if (!begin(r, "rreg-t-vec-restart", "doc Vector and scalar ports (restart, model); 7189 D3D and XP in-box 11-dword writes", 1))
        return;
    open_tcl(r, 32, 32);
    static const float junk[11] = { 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9 };
    vec(r, 88 + 5, 8, 11, junk);
    vec(r, 4 * SLOT_MP, 1, 16, HALF);
    memcpy(hs.mp, HALF, sizeof(hs.mp));
    tv p = vtx(0, 0, 0.5f);
    quad_check(r, "HALF uploaded right after an 11-dword write", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T10: a write that stops inside an octword keeps that octword's other dwords: 11 dwords from row 1 of MODELPROJECT
   leave row 3's w term 2 as it was. */
static void
t_partial_octword(rr *r)
{
    if (!begin(r, "rreg-t-partial-octword", "doc Vector and scalar ports, Model choices (other dwords kept); 7189 D3D trace", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    memcpy(m, ID, sizeof(m));
    m[12] = 0.25f;
    m[15] = 2;
    mat(r, SLOT_MP, m);
    static const float part[11] = { 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0 };
    vec(r, 4 * SLOT_MP + 1, 1, 11, part);
    m[12] = 0;
    memcpy(hs.mp, m, sizeof(hs.mp));
    rr_note(r, "row 3 was (0.25, 0, 0, 2); the 11 dwords write (0, 0, 0) into its first three");
    tv p = vtx(0, 0, 0.5f);
    quad_check(r, "row 3 = (0, 0, 0, 2): w 2", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T11: the scalar port: Mesa's 6-dword write at (1, stride 8) puts 1/c in scalar 41; stride 1 from 40; stride 0 stays.
   Scalar 41 is light 1's CONSTANT_RANGE_ATTEN factor. */
static void
t_scalar(rr *r)
{
    if (!begin(r, "rreg-t-scalar", "Linux radeon_drv.h (DWORD_STRIDE_SHIFT 16); Mesa radeon_state_init.c (lit scalars (i, 8, 6))", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    scene_new();
    sc.model   = LM_LIGHTING;
    light_t *l = &sc.l[1];
    l->ctl     = PL_ENABLE | PL_LOCAL | PL_CONSTANT;
    set4(l->dif, 1, 1, 1, 0);
    set4(l->pos, 0, 0, 1000, 1);
    l->sc[S_INV_C] = 0.4f;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    full_check(r, "scalar 41 = 0.4 from Mesa's (1, stride 8) write", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    static const float two[2] = { 0.9f, 0.6f };
    scal(r, 40, 1, 2, two);
    l->sc[S_INV_C] = 0.6f;
    full_check(r, "scalars 40, 41 = 0.9, 0.6 at stride 1", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    static const float same[2] = { 0.2f, 0.7f };
    scal(r, 41, 0, 2, same);
    l->sc[S_INV_C] = 0.7f;
    full_check(r, "two dwords at (41, stride 0): the last stays", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    done(r);
}

/* T12: reading a data port returns the addressed word and steps as a write does (model). */
static void
t_port_read(rr *r)
{
    if (!begin(r, "rreg-t-port-read", "doc Vector and scalar ports, Model choices (reads step like writes; no driver reads)", 1))
        return;
    open_tcl(r, 32, 32);
    float v[16], s[8];
    for (int i = 0; i < 16; i++)
        v[i] = 100 + i;
    for (int i = 0; i < 8; i++)
        s[i] = 200 + i;
    vec(r, 12, 1, 16, v);
    scal(r, 52, 1, 8, s);
    settle(r);
    u32 bad = 0;
    wr(r, TCL_VECTOR_INDX, 12 | (1u << 16));
    for (int i = 0; i < 16; i++)
        bad += rd(r, TCL_VECTOR_DATA) != fbits(v[i]);
    rr_check(r, "16 vector reads at (12, stride 1) that differ", 0, bad);
    bad = 0;
    wr(r, TCL_VECTOR_INDX, 12 | (2u << 16));
    for (int i = 0; i < 8; i++)
        bad += rd(r, TCL_VECTOR_DATA) != fbits(v[(i / 4) * 8 + i % 4]);
    rr_check(r, "8 vector reads at (12, stride 2) that differ", 0, bad);
    bad = 0;
    wr(r, TCL_SCALAR_INDX, 52 | (2u << 16));
    for (int i = 0; i < 4; i++)
        bad += rd(r, TCL_SCALAR_DATA) != fbits(s[2 * i]);
    rr_check(r, "4 scalar reads at (52, stride 2) that differ", 0, bad);
    wr(r, TCL_VECTOR_INDX, 12 | (1u << 16));
    (void) rd(r, TCL_VECTOR_DATA);
    (void) rd(r, TCL_VECTOR_DATA);
    wr(r, TCL_VECTOR_DATA, fbits(7));
    wr(r, TCL_VECTOR_DATA, fbits(8));
    wr(r, TCL_VECTOR_INDX, 12 | (1u << 16));
    u32 got[4];
    for (int i = 0; i < 4; i++)
        got[i] = rd(r, TCL_VECTOR_DATA);
    rr_check(r, "two reads then two writes: octword 12 dword 2", fbits(7), got[2]);
    rr_check(r, "two reads then two writes: octword 12 dword 3", fbits(8), got[3]);
    rr_check(r, "two reads then two writes: octword 12 dword 0 kept", fbits(v[0]), got[0]);
    done(r);
}

/* T13: a byte write to the vector port merges into the word (model): byte 3 of MODELPROJECT row 3's w term, 3F800000h
   (1.0) with 40h, makes 40800000h (4.0). */
static void
t_byte_mask(rr *r)
{
    if (!begin(r, "rreg-t-byte-mask", "doc Model choices (byte-masked writes merge into the stored word)", 1))
        return;
    open_tcl(r, 32, 32);
    settle(r);
    fifo_free = 0;
    mw(r, TCL_VECTOR_INDX, (4 * SLOT_MP + 3) | (1u << 16));
    mw(r, TCL_VECTOR_DATA, 0);
    mw(r, TCL_VECTOR_DATA, 0);
    mw(r, TCL_VECTOR_DATA, 0);
    wr8(r, TCL_VECTOR_DATA + 3, 0x40);
    rr_note(r, "MMIO dwords 0, 0, 0, then a byte 40h to 2207h: row 3 = (0, 0, 0, 4.0) if the byte merges");
    hs.mp[15] = 4;
    tv p      = vtx(0, 0, 0.5f);
    quad_check(r, "w 4 after the byte write", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T14: 512 entries a memory, addresses modulo 512 (Mesa's checker sizes them; wrap is the model's). */
static void
t_wrap(rr *r)
{
    if (!begin(r, "rreg-t-wrap", "Mesa radeon_sanity.c (512 vector and scalar entries); doc Size and wrap (wrap, model)", 1))
        return;
    open_tcl(r, 32, 32);
    static const float zero[16] = { 0 };
    vec(r, 4 * SLOT_MP, 1, 16, zero);
    vec(r, 4 * SLOT_MP + 512, 1, 16, HALF);
    memcpy(hs.mp, HALF, sizeof(hs.mp));
    tv p = vtx(0, 0, 0.5f);
    quad_check(r, "HALF written at octword 512 + 32 lands in slot 8", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    float run[24];
    for (int i = 0; i < 8; i++)
        run[i] = 5;
    memcpy(run + 8, ID, sizeof(ID));
    run[8] = run[13] = 0.25f;
    vec(r, 510, 1, 24, run);
    reg(r, TCL_MATRIX_SEL_1, SEL1_D3D & ~15u);
    memcpy(hs.mp, run + 8, sizeof(hs.mp));
    quad_check(r, "24 dwords from octword 510 run on into slot 0", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    settle(r);
    wr(r, TCL_VECTOR_INDX, 511 | (1u << 16));
    rr_check(r, "octword 511 dword 0 read back", fbits(5), rd(r, TCL_VECTOR_DATA));
    static const float s2[2] = { 31, 32 };
    scal(r, 512 + 52, 1, 2, s2);
    settle(r);
    wr(r, TCL_SCALAR_INDX, 52 | (1u << 16));
    u32 a = rd(r, TCL_SCALAR_DATA), b = rd(r, TCL_SCALAR_DATA);
    rr_check(r, "scalar written at 512 + 52 reads at 52", fbits(31), a);
    rr_check(r, "and 53", fbits(32), b);
    done(r);
}

/* T16: the vector memory map: MODELPROJECT_0 in slot 3, light 3's arrays, user plane 2, global ambient, fog and eye
   at their octwords, in one lit, cut and fogged draw. */
static void
t_vec_map(rr *r)
{
    if (!begin(r, "rreg-t-vec-map", "Mesa radeon_reg.h VS_* addresses, radeon_state.c; doc Vector memory", 1))
        return;
    open_tcl(r, 64, 64);
    reg(r, TCL_MATRIX_SEL_0, 0x00020001);
    reg(r, TCL_MATRIX_SEL_1, 0x00000003);
    mat(r, 1, ID);
    mat(r, 2, ID);
    mat(r, 3, ID);
    scene_new();
    sc.model   = LM_LIGHTING;
    light_t *l = &sc.l[3];
    l->ctl     = PL_ENABLE | PL_AMBIENT;
    set4(l->amb, 0.1f, 0, 0, 0);
    set4(l->dif, 0, 0.4f, 0, 0);
    set4(l->pos, 0, 0, 1, 0);
    set4(sc.global, 0, 0, 0.2f, 1);
    set4(sc.fog, 0, 0.85f, -0.5f, 0);
    scene_upload(r);
    set_plane(r, 2, -1, 0, 0, 0);
    set_ucp(r, UCP_CLIP | UCP_EN(2) | FOG_LINEAR);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0xffffff);
    tv p = vtx(0, 0, 0.5f);
    full_check(r, "lit by light 3, cut by plane 2, fogged by octwords 123-124", VF_Z | VF_N0 | VF_PKCOLOR, &p, 2);
    done(r);
}

/* T17: materials under STATE_MULT: emissive, ambient, diffuse (its alpha the lit alpha) and specular. */
static void
t_material(rr *r)
{
    if (!begin(r, "rreg-t-material", "Mesa radeon_reg.h 2210h-224Ch, radeon_state.c (STATE_MULT); doc Lighting sources", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model = LM_LIGHTING | LM_SPECULAR | LM_COMBINE | LM_SRC(T_EMISSIVE, S_MULT) | LM_SRC(T_AMBIENT, S_MULT) | LM_SRC(T_DIFFUSE, S_MULT)
        | LM_SRC(T_SPECULAR, S_MULT);
    set4(sc.global, 0.2f, 0.2f, 0.2f, 1);
    light_t *l = &sc.l[0];
    l->ctl     = PL_ENABLE | PL_AMBIENT | PL_SPECULAR;
    set4(l->amb, 0.2f, 0.2f, 0.2f, 0);
    set4(l->dif, 1, 1, 1, 0);
    set4(l->spe, 1, 1, 1, 0);
    set4(l->pos, 0, 0, 1, 0);
    set4(l->spot, 0, 0, 1, 0);
    sc.shininess = 1;
    set4(sc.mat, 0.1f, 0, 0, 0);
    set4(sc.mat + 4, 0, 0.5f, 0, 0);
    set4(sc.mat + 8, 0, 0, 0.3f, 0.6f);
    set4(sc.mat + 12, 0.15f, 0.1f, 0, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    tv p = vtx(0, 0, 0.5f);
    full_check(r, "every source STATE_MULT (00550061h)", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    settle(r);
    u32 bad = 0;
    for (int k = 0; k < 16; k++)
        bad += rd(r, TCL_MATERIAL + 4 * k) != fbits(sc.mat[k]);
    rr_check(r, "material registers that read back otherwise (doc map: RW)", 0, bad);
    done(r);
}

/* T18: SHININESS (2250h) is scalar 60 and does not step (model): the exponent written either way applies, and the
   last of two dwords to 2250h wins. N.H = 0.5. */
static void
t_shininess(rr *r)
{
    if (!begin(r, "rreg-t-shininess",
               "Mesa radeon_reg.h SHININESS, SS_SHININESS 60; 7189 D3D trace (scalar 60); doc Materials and shininess "
               "(one word, model)",
               1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model   = LM_LIGHTING | LM_SPECULAR | LM_COMBINE;
    light_t *l = &sc.l[0];
    l->ctl     = PL_ENABLE | PL_AMBIENT | PL_SPECULAR;
    set4(l->spe, 1, 1, 1, 0);
    set4(l->pos, 0, 0, 1, 0);
    set4(l->spot, 0, 0.8660254f, 0.5f, 0);
    sc.shininess = 1;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv                 p   = vtx(0, 0, 0.5f);
    static const float two = 2;
    scal(r, SS_SHININESS, 1, 1, &two);
    sc.shininess = 2;
    full_check(r, "scalar 60 = 2 through the scalar port", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    reg(r, TCL_SHININESS, fbits(3));
    sc.shininess = 3;
    full_check(r, "2250h = 3", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    const u32 two_dw[2] = { fbits(1), fbits(4) };
    rr_pkt0_same(r, TCL_SHININESS, 2, two_dw);
    sc.shininess = 4;
    full_check(r, "1 then 4 to 2250h in one ONE_REG_WR packet", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    settle(r);
    rr_check(r, "2250h reads 4.0", fbits(4), rd(r, TCL_SHININESS));
    wr(r, TCL_SCALAR_INDX, SS_SHININESS | (1u << 16));
    rr_check(r, "scalar 60 reads 4.0", fbits(4), rd(r, TCL_SCALAR_DATA));
    done(r);
}

/* T19: OUTPUT_VTX_FMT without Z0 under depth off draws as with it (the XP in-box and 7189 GL drivers drop Z0 with
   depth off); without PK_DIFFUSE or ST0 the result is open. */
static void
t_out_fmt(rr *r)
{
    if (!begin(r, "rreg-t-out-fmt",
               "doc SE_TCL_OUTPUT_VTX_FMT: XP in-box 00000089h, 7189 GL 00000089h with Z off, 7189 D3D 80000081h; Mesa "
               "\"Errors if DIFFUSE is missing\"",
               1))
        return;
    open_tcl(r, 32, 32);
    tv p = vtx(0, 0, 0.5f);
    reg(r, TCL_OUTPUT_VTX_FMT, 0x80000089);
    full_check(r, "OUTPUT_VTX_FMT 80000089h", VF_Z | VF_PKCOLOR, &p, 1);
    reg(r, TCL_OUTPUT_VTX_FMT, 0x00000089);
    full_check(r, "OUTPUT_VTX_FMT 00000089h (no Z0), depth off", VF_Z | VF_PKCOLOR, &p, 1);
    scene_new();
    sc.model    = LM_LIGHTING;
    sc.l[0].ctl = PL_ENABLE;
    set4(sc.l[0].dif, 0, 1, 0, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    reg(r, TCL_OUTPUT_VTX_FMT, 0x80000081);
    reclear(r);
    tv v[3];
    full_tri(v, &p);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_note(r, "what setup receives without PK_DIFFUSE is open; lit green is FF00FF00h, the vertex red FFFF0000h");
    rr_info(r, "pixel (16, 16) with OUTPUT_VTX_FMT 80000081h under COMPUTE_DIFFUSE", rr_px(r, &fb, 16, 16));
    sc.model = 0;
    scene_upload(r);
    set_sel(r, SEL_XYZW);
    tex_open(r, 0x00004406);
    p.c        = WHITE;
    p.st[0][0] = tc(3);
    p.st[0][1] = tc(9);
    reg(r, TCL_OUTPUT_VTX_FMT, 0x80000009);
    full_tri(v, &p);
    reclear(r);
    tdraw(r, VF_Z | VF_PKCOLOR | VF_ST0, v, 3);
    settle(r);
    rr_note(r, "unit 0 reading set 0 left out of OUTPUT_VTX_FMT is open; with ST0 it is texel (3, 9) %x", texel(3, 9));
    rr_info(r, "pixel (16, 16) with OUTPUT_VTX_FMT 80000009h", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T20: COMPUTE_XYZW clear: open. */
static void
t_no_xyzw(rr *r)
{
    if (!begin(r, "rreg-t-no-xyzw", "Mesa radeon_reg.h COMPUTE_XYZW (set on every traced draw); doc Open hardware checks", 1))
        return;
    open_tcl(r, 32, 32);
    mat(r, SLOT_MP, HALF);
    tv p = vtx(0, 0, 0.5f), v[6];
    quad_check(r, "COMPUTE_XYZW set: HALF's square", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    set_sel(r, 0);
    reclear(r);
    quad(v, &p, -1, -1, 1, 1);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    rr_note(r, "COMPUTE_XYZW clear is open: 256 pixels is HALF's square, 1024 the untransformed quad");
    rr_info(r, "pixels drawn with OUTPUT_VTX_SEL 0", drawn(r));
    done(r);
}

/* T21: COMPUTE_DIFFUSE replaces the vertex colour with the lit one: the doc's worked lighting example (normal (0, 0, 2)
   gives (153, 89, 255), (0, 0, -2) the ambient (25, 25, 0)); clear, the vertex colour passes. */
static void
t_lit_diffuse(rr *r)
{
    if (!begin(r, "rreg-t-lit-diffuse", "doc Worked lighting example (tcl_light_tests); 7189 D3D LIGHT_MODEL_CTL 20Dh, PER_LIGHT 27h", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model   = 0x20d;
    light_t *l = &sc.l[0];
    l->ctl     = 0x27;
    set4(sc.global, 0.1f, 0, 0, 1);
    set4(l->amb, 0, 0.1f, 0, 0);
    set4(l->dif, 0.5f, 0.25f, 1, 0);
    set4(l->spe, 0.25f, 0.25f, 0.25f, 0);
    set4(l->pos, 0, 0, 1, 0);
    set4(l->spot, 0, 0, 1, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p   = vtx(0, 0, 0.5f);
    p.n[2] = 2;
    full_check(r, "normal (0, 0, 2): (153, 89, 255)", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    p.n[2] = -2;
    full_check(r, "normal (0, 0, -2): ambient (25, 25, 0)", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    set_sel(r, SEL_XYZW);
    full_check(r, "COMPUTE_DIFFUSE clear: the vertex colour", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    done(r);
}

/* T22: COMPUTE_SPECULAR: the fog factor in the specular alpha (LINEAR (0, 1, -0.5) at z 0.5 gives 0.75), the lit
   specular in its RGB; clear, the vertex's PKSPEC passes. */
static void
t_lit_specular(rr *r)
{
    if (!begin(r, "rreg-t-lit-specular", "doc SE_TCL_OUTPUT_VTX_SEL, Fog (tcl_fog_tests); 7189 D3D trace (OUTPUT_VTX_SEL 5, PP_FOG_COLOR source 3)", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    set4(sc.fog, 0, 1, -0.5f, 0);
    scene_upload(r);
    set_ucp(r, UCP_CLIP | FOG_LINEAR);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    tv p = vtx(0, 0, 0.5f);
    full_check(r, "fog 0.75 in the specular alpha: red under blue fog", VF_Z | VF_PKCOLOR, &p, 2);
    set_sel(r, SEL_XYZW);
    full_check(r, "COMPUTE_SPECULAR clear: PKSPEC alpha FFh passes, no fog", VF_Z | VF_PKCOLOR | VF_PKSPEC, &p, 1);
    set_ucp(r, UCP_CLIP);
    sc.model   = LM_LIGHTING | LM_SPECULAR;
    light_t *l = &sc.l[0];
    l->ctl     = PL_ENABLE | PL_SPECULAR;
    set4(l->spe, 0, 0.5f, 0, 0);
    set4(l->pos, 0, 0, 1, 0);
    set4(l->spot, 0, 0, 1, 0);
    sc.shininess = 1;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    set_pp(r, PP_SPECULAR);
    full_check(r, "lit specular (0, 0.5, 0) added by SPECULAR_ENABLE", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    done(r);
}

/* T23: FORCE_NAN_IF_COLOR_NAN and FORCE_INORDER_PROC are names only: with clean colours neither may change a draw;
   a NaN colour under the first is open. */
static void
t_nan_inorder(rr *r)
{
    if (!begin(r, "rreg-t-nan-inorder", "Mesa radeon_reg.h (names only); doc Open hardware checks", 1))
        return;
    open_tcl(r, 32, 32);
    set_sel(r, SEL_XYZW | SEL_NAN | SEL_INORDER);
    tv p = vtx(0, 0, 0.5f);
    full_check(r, "OUTPUT_VTX_SEL 19h with clean colours", VF_Z | VF_PKCOLOR, &p, 1);
    p.fc[0] = 0;
    union {
        u32   u;
        float f;
    } nan;
    nan.u   = 0x7fc00000u;
    p.fc[1] = nan.f;
    tv v[3];
    full_tri(v, &p);
    reclear(r);
    tdraw(r, VF_Z | VF_FPCOLOR | VF_FPALPHA, v, 3);
    rr_note(r, "a NaN FPCOLOR green under FORCE_NAN_IF_COLOR_NAN is open; 1024 is the whole buffer");
    rr_info(r, "pixels drawn", drawn(r));
    rr_info(r, "pixel (16, 16)", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T24: TEX_0_OUTPUT picks the set unit 0 reads: input sets 0 to 3, or computed set 1 (TEXCOORD_0 through TEXMAT_1,
   S and T swapped). */
static void
t_tex_output(rr *r)
{
    if (!begin(r, "rreg-t-tex-output", "Mesa radeon_reg.h TEX_n_OUTPUT (0-3 INPUT_TEX_n, 8-11 COMPUTED_TEX_n); doc Texture coordinates", 1))
        return;
    open_tcl(r, 32, 32);
    tex_open(r, 0x00004406);
    static const u32 at[4][2] = {
        { 2,  3  },
        { 5,  7  },
        { 9,  11 },
        { 13, 1  }
    };
    tv p = vtx(0, 0, 0.5f);
    p.c  = WHITE;
    for (int s = 0; s < 4; s++) {
        p.st[s][0] = tc(at[s][0]);
        p.st[s][1] = tc(at[s][1]);
    }
    const u32 fmt = VF_Z | VF_PKCOLOR | VF_ST0 | VF_ST1 | VF_ST2 | VF_ST3;
    for (u32 s = 0; s < 4; s++) {
        char what[64];
        rr_sprintf(what, sizeof(what), "TEX_0_OUTPUT %u: input set %u", s, s);
        set_sel(r, SEL_XYZW | SEL_TEX0(s));
        tex_check(r, what, fmt, &p, texel(at[s][0], at[s][1]));
    }
    static const float swap[16] = { 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0 + 1, swap);
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(1) | TP_TEXMAT(1) | TP_INPUT(1, 0));
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED + 1));
    tex_check(r, "TEX_0_OUTPUT 9: computed set 1, TEXCOORD_0 swapped by TEXMAT_1", fmt, &p, texel(at[0][1], at[0][0]));
    done(r);
}

/* T25: MATRIX_SELECT fields pick the slots: MODELPROJECT_0 from slot 5 and 10, IT_MODELVIEW_0 from slot 6 (turning the
   normal onto the light), MODELVIEW_0 from slot 7 (moving the fogged eye position). */
static void
t_mat_select(rr *r)
{
    if (!begin(r, "rreg-t-mat-select", "Mesa radeon_reg.h MATRIX_SELECT fields, VS_MATRIX_n at 4n; doc SE_TCL_MATRIX_SELECT_0 and _1", 1))
        return;
    open_tcl(r, 64, 64);
    float a[16], b[16];
    memcpy(a, HALF, sizeof(a));
    memcpy(b, HALF, sizeof(b));
    a[3] = -0.5f;
    b[3] = 0.5f;
    a[5] = b[5] = 0.25f;
    mat(r, 5, a);
    mat(r, 10, b);
    ref_clear();
    tv p = vtx(0, 0, 0.5f), v[6];
    quad(v, &p, -1, -1, 1, 1);
    reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~15u) | 5);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    memcpy(hs.mp, a, sizeof(hs.mp));
    ref_tris(v, 6);
    for (int k = 0; k < 6; k++)
        v[k].c = GREEN;
    reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~15u) | 10);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    memcpy(hs.mp, b, sizeof(hs.mp));
    ref_tris(v, 6);
    check_img(r, "MODELPROJECT_0 = slot 5, then slot 10", 1);

    reg(r, TCL_MATRIX_SEL_1, SEL1_D3D);
    memcpy(hs.mp, ID, sizeof(hs.mp));
    static const float turn[16] = { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1 };
    mat(r, 6, turn);
    scene_new();
    sc.model = LM_LIGHTING;
    set4(sc.global, 0, 0, 0.2f, 1);
    sc.l[0].ctl = PL_ENABLE;
    set4(sc.l[0].dif, 0.7f, 0, 0, 0);
    set4(sc.l[0].pos, 1, 0, 0, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    reg(r, TCL_MATRIX_SEL_0, (SEL0_D3D & ~0xf0000u) | (6u << 16));
    memcpy(hs.it, turn, sizeof(hs.it));
    full_check(r, "IT_MODELVIEW_0 = slot 6 turns (0, 0, 1) onto the light", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);
    reg(r, TCL_MATRIX_SEL_0, SEL0_D3D);
    memcpy(hs.it, ID, sizeof(hs.it));
    full_check(r, "IT_MODELVIEW_0 = slot 4 (identity): N.L 0", VF_Z | VF_N0 | VF_PKCOLOR, &p, 1);

    sc.model = 0;
    set4(sc.fog, 0, 1, -0.5f, 0);
    scene_upload(r);
    float deeper[16];
    memcpy(deeper, ID, sizeof(deeper));
    deeper[11] = 0.5f;
    mat(r, 7, deeper);
    reg(r, TCL_MATRIX_SEL_0, (SEL0_D3D & ~15u) | 7);
    memcpy(hs.mv, deeper, sizeof(hs.mv));
    set_ucp(r, UCP_CLIP | FOG_LINEAR);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    full_check(r, "MODELVIEW_0 = slot 7 moves the fogged depth to 1.0", VF_Z | VF_PKCOLOR, &p, 2);
    done(r);
}

/* T27: user planes 0 to 5 at octwords 116 to 121 under UCP_IN_CLIP_SPACE cut where U.p < 0, each alone. */
static void
t_ucp(rr *r)
{
    if (!begin(r, "rreg-t-ucp", "Mesa radeon_state.c (clip planes, UCP_ENABLE_n, UCP_IN_CLIP_SPACE); doc Clipping (tcl_clip_tests)", 1))
        return;
    open_tcl(r, 64, 64);
    static const float k[6][4] = {
        { -1, 0,    0, 0     },
        { 0,  1,    0, 0     },
        { 1,  1,    0, 0     },
        { 0,  -1,   0, 0.5f  },
        { 1,  0,    0, 0.5f  },
        { -1, 0.5f, 0, 0.25f }
    };
    tv p = vtx(0, 0, 0.5f);
    for (int i = 0; i < 6; i++) {
        char what[64];
        set_plane(r, i, k[i][0], k[i][1], k[i][2], k[i][3]);
        set_ucp(r, UCP_CLIP | UCP_EN(i));
        rr_sprintf(what, sizeof(what), "plane %d alone", i);
        full_check(r, what, VF_Z | VF_PKCOLOR, &p, 1);
    }
    done(r);
}

/* T28: UCP_IN_MODEL_SPACE: planes against the position as fetched. MODELPROJECT_0 takes object x [-1, 1] to clip
   [0, 1]; plane 0 (-1, 0, 0, 0) keeps object x <= 0, clip [0, 0.5]. */
static void
t_ucp_model(rr *r)
{
    if (!begin(r, "rreg-t-ucp-model", "Mesa radeon_reg.h UCP_IN_MODEL_SPACE (no driver uses it); doc SE_TCL_UCP_VERT_BLEND_CTL", 1))
        return;
    open_tcl(r, 64, 64);
    float m[16];
    memcpy(m, ID, sizeof(m));
    m[0] = 0.5f;
    m[3] = 0.5f;
    mat(r, SLOT_MP, m);
    set_plane(r, 0, -1, 0, 0, 0);
    tv p = vtx(0, 0, 0.5f);
    set_ucp(r, UCP_CLIP | UCP_EN(0));
    quad_check(r, "IN_CLIP_SPACE: clip x <= 0 leaves nothing", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    set_ucp(r, UCP_MODEL | UCP_EN(0));
    quad_check(r, "IN_MODEL_SPACE: object x <= 0, window x 32-48", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T29: the 7189 GL driver's UCP_VERT_BLEND_CTL 10000000h (neither space bit) draws; a plane enabled with neither bit
   is open. */
static void
t_ucp_nospace(rr *r)
{
    if (!begin(r, "rreg-t-ucp-nospace", "7189 GL trace (UCP_VERT_BLEND_CTL 10000000h); doc Open hardware checks", 1))
        return;
    open_tcl(r, 32, 32);
    tv p = vtx(0, 0, 0.5f), v[3];
    set_ucp(r, FRONT_IS_CCW);
    full_check(r, "10000000h: no space bit, no plane", VF_Z | VF_PKCOLOR, &p, 1);
    set_plane(r, 0, -1, 0, 0, 0);
    set_ucp(r, UCP_EN(0));
    reclear(r);
    full_tri(v, &p);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 3);
    rr_note(r, "plane 0 (-1, 0, 0, 0) with neither space bit is open: 512 pixels if it cuts at x = 0, 1024 if not");
    rr_info(r, "pixels drawn", drawn(r));
    done(r);
}

/* T31: TCL_FOG EXP and EXP2: f = exp(D d), exp(D d^2), d the depth 0.5 along VS_EYE_VECTOR, D = -density (GL EXP)
   or -density^2 (GL EXP2). */
static void
t_fog_exp(rr *r)
{
    if (!begin(r, "rreg-t-fog-exp", "Mesa radeon_state.c (EXP: D -density, EXP2: D -density^2); doc Fog; GL 1.2.1 3.10", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    set4(sc.fog, 0, 0, -1, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    tv p = vtx(0, 0, 0.5f);
    set_ucp(r, UCP_CLIP | FOG_EXP);
    full_check(r, "EXP, density 1: f = exp(-0.5)", VF_Z | VF_PKCOLOR, &p, 2);
    set_ucp(r, UCP_CLIP | FOG_EXP2);
    full_check(r, "EXP2, density 1: f = exp(-0.25)", VF_Z | VF_PKCOLOR, &p, 2);
    set4(sc.fog, 0, 0, -4, 0);
    scene_upload(r);
    full_check(r, "EXP2, density 2: f = exp(-1)", VF_Z | VF_PKCOLOR, &p, 2);
    done(r);
}

/* T32: RNG_BASED_FOG takes d = |P_eye| instead of the depth; f is clamped to [0, 1]; VS_FOG_PARAM.R's use is open.
   MODELVIEW_0 puts every vertex at (0.3, 0.4, 1.2): range 1.3, depth 1.2. */
static void
t_fog_range(rr *r)
{
    if (!begin(r, "rreg-t-fog-range", "Mesa radeon_reg.h RNG_BASED_FOG; ATI whitepaper (range-based fog); doc Fog (clamp)", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    mv_point(m, 0.3f, 0.4f, 1.2f);
    mat(r, SLOT_MV, m);
    scene_new();
    set4(sc.fog, 0, 1, -0.5f, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    tv p = vtx(0, 0, 0.5f);
    set_ucp(r, UCP_CLIP | FOG_LINEAR | RNG_FOG);
    full_check(r, "range fog: d 1.3, f 0.35", VF_Z | VF_PKCOLOR, &p, 2);
    set_ucp(r, UCP_CLIP | FOG_LINEAR);
    full_check(r, "depth fog: d 1.2, f 0.4", VF_Z | VF_PKCOLOR, &p, 2);
    set4(sc.fog, 0, 2, -0.5f, 0);
    scene_upload(r);
    full_check(r, "C 2: f 1.4 clamped to 1", VF_Z | VF_PKCOLOR, &p, 1);
    set4(sc.fog, 0, -1, -0.5f, 0);
    scene_upload(r);
    full_check(r, "C -1: f -1.6 clamped to 0", VF_Z | VF_PKCOLOR, &p, 1);
    set4(sc.fog, 5, 1, -0.5f, 0);
    scene_upload(r);
    tv v[3];
    full_tri(v, &p);
    reclear(r);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 3);
    settle(r);
    rr_note(r, "VS_FOG_PARAM.R 5 (Mesa never writes it) is open; with R ignored the pixel is that of f 0.4, %x", ref_pixel(&p));
    rr_info(r, "pixel (16, 16) with R 5", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T33: fog without LIGHTING_ENABLE (7189 D3D: LIGHT_MODEL_CTL 20Ch, OUTPUT_VTX_SEL 5), the eye position from
   MODELVIEW_0 (+0.5 in z: d 0.5, f 0.75), under LIGHT_IN_MODELSPACE too (model), and Mesa's way, lighting on. */
static void
t_fog_unlit(rr *r)
{
    if (!begin(r, "rreg-t-fog-unlit", "7189 D3D trace (20Ch, OUTPUT_VTX_SEL 5); Mesa radeon_state.c (lighting kept on for fog); doc Fog, Model choices", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    memcpy(m, ID, sizeof(m));
    m[11] = 0.5f;
    mat(r, SLOT_MV, m);
    scene_new();
    sc.model = 0x20c;
    set4(sc.fog, 0, 1, -0.5f, 0);
    scene_upload(r);
    set_ucp(r, UCP_CLIP | FOG_LINEAR);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    tv p = vtx(0, 0, 0);
    full_check(r, "lighting off (20Ch): f 0.75 from MODELVIEW_0's depth", VF_Z | VF_PKCOLOR, &p, 2);
    reg(r, TCL_LIGHT_MODEL, 0x20e);
    full_check(r, "LIGHT_IN_MODELSPACE (20Eh): still MODELVIEW_0's depth", VF_Z | VF_PKCOLOR, &p, 2);
    reg(r, TCL_LIGHT_MODEL, LM_LIGHTING);
    sc.model = LM_LIGHTING;
    rr_note(r, "Mesa's way: LIGHTING_ENABLE on, no light enabled, COMPUTE_SPECULAR only");
    full_check(r, "lighting on, no lights: the same fog", VF_Z | VF_N0 | VF_PKCOLOR, &p, 2);
    done(r);
}

/* T34: VS_FOG_PARAM's C and D, VS_EYE_VECTOR's direction: the 7189 D3D values (C 3, D -1/150, depth 375 gives 0.5,
   grey fog B0B0B0h), the GL eye (0, 0, -1), and an eye vector of length 2 (used as given). */
static void
t_fog_param(rr *r)
{
    if (!begin(r, "rreg-t-fog-param", "7189 D3D trace (VS_FOG_PARAM 40400000h BBDA740Eh, PP_FOG_COLOR 06B0B0B0h); Mesa radeon_state.c; doc Fog", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    memcpy(m, ID, sizeof(m));
    m[11] = 375;
    mat(r, SLOT_MV, m);
    scene_new();
    union {
        u32   u;
        float f;
    } c, d;
    c.u = 0x40400000u;
    d.u = 0xbbda740eu;
    set4(sc.fog, 0, c.f, d.f, 0);
    scene_upload(r);
    set_ucp(r, UCP_CLIP | FOG_LINEAR);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, 0x06b0b0b0);
    tv p = vtx(0, 0, 0);
    full_check(r, "7189 D3D: depth 375, f 0.5 under B0B0B0h", VF_Z | VF_PKCOLOR, &p, 2);
    m[11] = -0.5f;
    mat(r, SLOT_MV, m);
    set4(sc.fog, 0, 1, -0.5f, 0);
    set4(sc.eye, 0, 0, -1, 1);
    scene_upload(r);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    full_check(r, "GL eye (0, 0, -1): z_eye -0.5 is depth 0.5, f 0.75", VF_Z | VF_PKCOLOR, &p, 2);
    m[11] = 0.5f;
    mat(r, SLOT_MV, m);
    set4(sc.eye, 0, 0, 2, 0);
    scene_upload(r);
    full_check(r, "VS_EYE_VECTOR (0, 0, 2) as given: d 1, f 0.5", VF_Z | VF_PKCOLOR, &p, 2);
    done(r);
}

/* T35: COMPUTE_SPECULAR with lighting and TCL_FOG off: specular RGB 0 and alpha 1 replace the vertex's (model). */
static void
t_spec_defaults(rr *r)
{
    if (!begin(r, "rreg-t-spec-defaults", "doc Fog and Model choices (alpha 1 without TCL_FOG, RGB 0 with lighting off)", 1))
        return;
    open_tcl(r, 32, 32);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_SPECULAR | PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    tv p = vtx(0, 0, 0.5f);
    p.s  = 0x0000ff00u;
    full_check(r, "PKSPEC green, alpha 0 replaced: red, no specular, no fog", VF_Z | VF_PKCOLOR | VF_PKSPEC, &p, 1);
    done(r);
}

/* Two triangles in clip space: A counter-clockwise (y up) on the left, B clockwise on the right. */
static void
two_faces(tv *v, u32 ca, u32 cb)
{
    static const float at[6][2] = {
        { -1, -1 },
        { 0,  -1 },
        { -1, 1  },
        { 1,  1  },
        { 1,  -1 },
        { 0,  1  }
    };
    for (int k = 0; k < 6; k++) {
        v[k]   = vtx(at[k][0], at[k][1], 0.5f);
        v[k].c = k < 3 ? ca : cb;
    }
}

/* T36: LIGHT_TWOSIDE: a back face (clockwise under CULL_FRONT_IS_CCW) is lit with the normal reversed (GL 1.2.1
   2.13.1; Mesa sets it when both sides' materials agree). The normal faces away from the light. */
static void
t_twoside(rr *r)
{
    if (!begin(r, "rreg-t-twoside", "Mesa radeon_state.c (LIGHT_TWOSIDE, CULL_FRONT_IS_CCW from glFrontFace); GL 1.2.1 2.13.1", 1))
        return;
    open_tcl(r, 64, 64);
    scene_new();
    sc.model    = LM_LIGHTING;
    sc.l[0].ctl = PL_ENABLE | PL_AMBIENT;
    set4(sc.l[0].amb, 0.2f, 0, 0, 0);
    set4(sc.l[0].dif, 0, 0.6f, 0, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    set_ucp(r, UCP_CLIP | LIGHT_TWOSIDE | FRONT_IS_CCW);
    tv v[6];
    two_faces(v, RED, RED);
    for (int k = 0; k < 6; k++)
        v[k].n[2] = -1;
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 6);
    tv  back = v[3];
    u32 c[2];
    c[0]      = ref_pixel(&v[0]);
    back.n[2] = 1;
    c[1]      = ref_pixel(&back);
    ref_clear();
    ref_tris_in(v, 6, c);
    check_img(r, "front face A ambient only, back face B lit with -N", 1);
    done(r);
}

/* T42: ATI's Direct3D drivers set UCP_VERT_BLEND_CTL bit 15 and FORCE_W_TO_ONE on every draw, perspective ones too:
   so neither forces the clip w. Bit 31 on an input W0 is open. */
static void
t_bit15_w1(rr *r)
{
    if (!begin(r, "rreg-t-bit15-w1", "7189 D3D and XP in-box traces (80408001h on perspective draws); Mesa radeon_reg.h FORCE_W_TO_ONE", 1))
        return;
    open_tcl(r, 64, 64);
    static const float persp[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.5f, 0, 0, 0, 1, 0 };
    mat(r, SLOT_MP, persp);
    set_ucp(r, 0x80408001u);
    tv p = vtx(0, 0, 2);
    quad_check(r, "80408001h, w_clip = z_eye = 2: half size", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    mat(r, SLOT_MP, ID);
    set_ucp(r, UCP_CLIP | FORCE_W_TO_ONE);
    tv v[6];
    p   = vtx(0, 0, 0.5f);
    p.w = 2;
    quad(v, &p, -1, -1, 1, 1);
    reclear(r);
    tdraw(r, VF_Z | VF_W0 | VF_PKCOLOR, v, 6);
    rr_note(r, "FORCE_W_TO_ONE with input W0 2 is open: 4096 pixels if it forces the input w to 1, 1024 if not");
    rr_info(r, "pixels drawn", drawn(r));
    set_ucp(r, UCP_CLIP | UCP_BIT15);
    p.w = 1;
    quad_check(r, "bit 15 alone", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T43: the TCL's culling (Mesa sets it with SE_CNTL's): CULL_BACK and CULL_FRONT by the clip-space winding (y up),
   CULL_FRONT_IS_CCW naming the front; setup's culling is off (both faces solid). */
static void
t_cull(rr *r)
{
    if (!begin(r, "rreg-t-cull", "Mesa radeon_state.c (radeonCullFace, radeonFrontFace: not inverted for FBOs)", 1))
        return;
    open_tcl(r, 64, 64);
    static const struct {
        u32         ucp;
        int         a, b;
        const char *what;
    } t[] = {
        { CULL_BACK | FRONT_IS_CCW,              1, 0, "CULL_BACK, CCW front: B culled"  },
        { CULL_FRONT | FRONT_IS_CCW,             0, 1, "CULL_FRONT, CCW front: A culled" },
        { CULL_BACK,                             0, 1, "CULL_BACK, CW front: A culled"   },
        { CULL_FRONT | CULL_BACK | FRONT_IS_CCW, 0, 0, "both: nothing"                   },
    };
    tv v[6];
    two_faces(v, RED, GREEN);
    for (u32 i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        set_ucp(r, UCP_CLIP | t[i].ucp);
        reclear(r);
        tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
        ref_clear();
        if (t[i].a)
            ref_tris(v, 3);
        if (t[i].b)
            ref_tris(v + 3, 3);
        check_img(r, t[i].what, 1);
    }
    done(r);
}

/* T44: TEXGEN_TEXMAT_0 computes set 0, TEXMAT_0_ENABLE multiplies it by the TEXMAT_0 slot (12, then 13 by
   MATRIX_SELECT_1 [19:16]). */
static void
t_texmat(rr *r)
{
    if (!begin(r, "rreg-t-texmat", "Mesa radeon_reg.h, radeon_state.c (texture matrices); doc Texture coordinates", 1))
        return;
    open_tcl(r, 32, 32);
    tex_open(r, 0x00004406);
    tv p                         = vtx(0, 0, 0.5f);
    p.c                          = WHITE;
    p.st[0][0]                   = tc(3);
    p.st[0][1]                   = tc(10);
    const u32          fmt       = VF_Z | VF_PKCOLOR | VF_ST0;
    static const float swap[16]  = { 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float scale[16] = { 1.5f, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0, swap);
    mat(r, SLOT_TEXMAT0 + 1, scale);
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0));
    tex_check(r, "TEXGEN_TEXMAT_0 and TEXMAT_0: S and T swapped", fmt, &p, texel(10, 3));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0));
    tex_check(r, "TEXGEN_TEXMAT_0 alone: the input set", fmt, &p, texel(3, 10));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0));
    reg(r, TCL_MATRIX_SEL_1, (SEL1_D3D & ~0xf0000u) | (13u << 16));
    tex_check(r, "TEXMAT_0 = slot 13: S x 1.5, T x 0.5", fmt, &p, texel_at(r, 1.5 * tc(3), 0.5 * tc(10)));
    done(r);
}

/* T46: EYE_NORMALIZED: u, the unit vector along VS_EYE_VECTOR, or under LOCAL_VIEWER from the eye to the vertex, and
   1; TEXMAT_0 maps [-1, 1] to [0, 1]. */
static void
t_texgen_eyenorm(rr *r)
{
    if (!begin(r, "rreg-t-texgen-eyenorm", "Mesa radeon_reg.h TEXGEN_INPUT_EYE_NORMALIZED (8); doc Texture coordinates (u and 1, inferred)", 1))
        return;
    open_tcl(r, 32, 32);
    tex_open(r, 0x00004406);
    static const float to01[16] = { 0.5f, 0, 0, 0.5f, 0, 0.5f, 0, 0.5f, 0, 0, 1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0, to01);
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, IN_EYE_NORMALIZED));
    oct(r, VS_EYE_VECTOR, 1.2f, -1.6f, 0, 0);
    tv p = vtx(0, 0, 0.5f);
    p.c  = WHITE;
    tex_check(r, "infinite viewer: u = (0.6, -0.8, 0)", VF_Z | VF_PKCOLOR, &p, texel_at(r, 0.8, 0.1));
    float m[16];
    mv_point(m, 1.2f, -0.5f, 1.2f);
    mat(r, SLOT_MV, m);
    reg(r, TCL_LIGHT_MODEL, LM_LOCAL_VIEWER);
    double u[3] = { 1.2, -0.5, 1.2 };
    normalise(u);
    tex_check(r, "LOCAL_VIEWER: u from the eye to (1.2, -0.5, 1.2)", VF_Z | VF_PKCOLOR, &p,
              texel_at(r, 0.5 * u[0] + 0.5, 0.5 * u[1] + 0.5));
    done(r);
}

/* T47: a TEXCOORD input is (S, T, Q, 1): a TEXMAT's fourth column adds to S and T; with Q0 2 present the fourth
   component is still 1. TEXCOORD_1 can feed computed set 0. */
static void
t_texgen_texcoord(rr *r)
{
    if (!begin(r, "rreg-t-texgen-texcoord", "Mesa radeon_reg.h TEXGEN_INPUT_TEXCOORD_n; doc Texture coordinates ((S, T, Q, 1), the 1 inferred)", 1))
        return;
    open_tcl(r, 32, 32);
    tex_open(r, 0x00004406);
    static const float move[16] = { 1, 0, 0, 0.25f, 0, 1, 0, 0.5f, 0, 0, 1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0, move);
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, 0));
    tv p       = vtx(0, 0, 0.5f);
    p.c        = WHITE;
    p.st[0][0] = tc(2);
    p.st[0][1] = tc(1);
    p.st[0][2] = 2;
    p.st[1][0] = tc(11);
    p.st[1][1] = tc(4);
    tex_check(r, "TEXCOORD_0 (S, T) + (0.25, 0.5) x 1", VF_Z | VF_PKCOLOR | VF_ST0, &p, texel_at(r, tc(2) + 0.25, tc(1) + 0.5));
    tex_check(r, "with Q0 2 sent: the fourth component still 1", VF_Z | VF_PKCOLOR | VF_ST0 | VF_Q0, &p,
              texel_at(r, tc(2) + 0.25, tc(1) + 0.5));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, 1));
    tex_check(r, "TEXCOORD_1 into computed set 0", VF_Z | VF_PKCOLOR | VF_ST0 | VF_ST1, &p,
              texel_at(r, tc(11) + 0.25, tc(4) + 0.5));
    done(r);
}

/* T48: OBJ (the position as given, w 1 when absent), EYE (MODELVIEW_0 times it), and EYE_REFLECT through Mesa's
   reflection matrix diag(-1, -1, -1, 1), with an S offset. */
static void
t_texgen_obj_eye(rr *r)
{
    if (!begin(r, "rreg-t-texgen-obj-eye", "Mesa radeon_reg.h TEXGEN_INPUT_OBJ/EYE, radeon_texstate.c (REFLECTION_MAP diag(-1,-1,-1,1)); doc Texture coordinates", 1))
        return;
    open_tcl(r, 32, 32);
    tex_open(r, 0x00004406);
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED));
    static const float zw[16] = { 0, 0, 0.5f, 0, 0, 0, 0, 0.3f, 0, 0, 1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0, zw);
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, IN_OBJ));
    tv p = vtx(0, 0, 0.8f);
    p.c  = WHITE;
    tex_check(r, "OBJ: S = 0.5 z, T = 0.3 w (w 1, no W0)", VF_Z | VF_PKCOLOR, &p, texel_at(r, 0.4, 0.3));
    float m[16];
    mv_point(m, 0.3f, 0.7f, 0.2f);
    mat(r, SLOT_MV, m);
    mat(r, SLOT_TEXMAT0, ID);
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, IN_EYE));
    tex_check(r, "EYE: MODELVIEW_0 puts the vertex at (0.3, 0.7, 0.2)", VF_Z | VF_PKCOLOR, &p, texel_at(r, 0.3, 0.7));
    static const float refl[16] = { -1, 0, 0, 0.53125f, 0, -1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0, refl);
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, IN_EYE_REFLECT));
    p.n[1] = 0.6f;
    p.n[2] = 0.8f;
    /* u along VS_EYE_VECTOR (0, 0, 1), R = u - 2 (u.n) n = (0, -0.96, -0.28) */
    tex_check(r, "EYE_REFLECT through diag(-1, -1, -1, 1): (0, 0.96) + S 0.53125", VF_Z | VF_N0 | VF_PKCOLOR, &p,
              texel_at(r, 0.53125, 0.96));
    done(r);
}

/* T49: a computed set without TEXGEN_TEXMAT_k_ENABLE, or of an unknown input, is input set k (model). */
static void
t_texgen_unknown(rr *r)
{
    if (!begin(r, "rreg-t-texgen-unknown", "doc Texture coordinates, Model choices (input set k)", 1))
        return;
    open_tcl(r, 32, 32);
    tex_open(r, 0x00004406);
    static const float swap[16] = { 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    mat(r, SLOT_TEXMAT0, swap);
    tv p          = vtx(0, 0, 0.5f);
    p.c           = WHITE;
    p.st[0][0]    = tc(5);
    p.st[0][1]    = tc(6);
    p.st[1][0]    = tc(12);
    p.st[1][1]    = tc(2);
    const u32 fmt = VF_Z | VF_PKCOLOR | VF_ST0 | VF_ST1;
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED));
    reg(r, TCL_TEX_PROC_CTL, 0);
    tex_check(r, "computed set 0 without TEXGEN_TEXMAT_0: input set 0", fmt, &p, texel(5, 6));
    reg(r, TCL_TEX_PROC_CTL, TP_TEXGEN(0) | TP_TEXMAT(0) | TP_INPUT(0, 9));
    tex_check(r, "TEXGEN_0_INPUT 9 (unknown): input set 0", fmt, &p, texel(5, 6));
    set_sel(r, SEL_XYZW | SEL_TEX0(SEL_COMPUTED + 1));
    reg(r, TCL_TEX_PROC_CTL, 0);
    tex_check(r, "computed set 1 without TEXGEN_TEXMAT_1: input set 1", fmt, &p, texel(12, 2));
    done(r);
}

/* The lit draws below: a window-filling triangle, normal (0, 0, 1) unless the case says, colour from ref_pixel. */
static int
lit_check(rr *r, const char *what, const tv *p, u32 tol)
{
    return full_check(r, what, VF_Z | VF_N0 | VF_PKCOLOR | VF_PKSPEC, p, tol);
}

/* one directional light 0 along (0, 0, 1) of diffuse (dr, dg, db) */
static void
light0(float dr, float dg, float db)
{
    scene_new();
    sc.model    = LM_LIGHTING;
    sc.l[0].ctl = PL_ENABLE | PL_AMBIENT;
    set4(sc.l[0].dif, dr, dg, db, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
}

/* T51: LIGHT_IN_MODELSPACE lights the normal as fetched: IT_MODELVIEW_0 turns (0, 0, 1) away from the light, model space
   does not. */
static void
t_light_model(rr *r)
{
    if (!begin(r, "rreg-t-light-model", "Mesa radeon_state.c (LIGHT_IN_MODELSPACE); doc Transform", 1))
        return;
    open_tcl(r, 32, 32);
    static const float turn[16] = { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1 };
    mat(r, SLOT_IT, turn);
    light0(0.7f, 0, 0);
    set4(sc.global, 0, 0, 0.2f, 1);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    lit_check(r, "eye space: the turned normal, N.L 0", &p, 1);
    sc.model |= LM_MODEL_SPACE;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "LIGHT_IN_MODELSPACE: the normal as fetched, N.L 1", &p, 1);
    done(r);
}

/* T52: LOCAL_VIEWER: V from the vertex to the eye, H = normalize(L + V); without it H is HWVSPOT. The eye point is
   (0, -1.2, -1.6): V = (0, 0.6, 0.8); L = (0, 0.6, 0.8); shininess 2. */
static void
t_local_viewer(rr *r)
{
    if (!begin(r, "rreg-t-local-viewer", "Mesa radeon_state.c (LOCAL_VIEWER); 7189 D3D trace (20Dh); doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    mv_point(m, 0, -1.2f, -1.6f);
    mat(r, SLOT_MV, m);
    scene_new();
    sc.model    = LM_LIGHTING | LM_SPECULAR | LM_LOCAL_VIEWER;
    sc.l[0].ctl = PL_ENABLE | PL_SPECULAR;
    set4(sc.l[0].dif, 0.3f, 0, 0, 0);
    set4(sc.l[0].spe, 0, 1, 0, 0);
    set4(sc.l[0].pos, 0, 0.6f, 0.8f, 0);
    set4(sc.l[0].spot, 0, 0, 1, 0);
    sc.shininess = 2;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    set_pp(r, PP_SPECULAR);
    tv p = vtx(0, 0, 0.5f);
    lit_check(r, "LOCAL_VIEWER: N.H 0.8, specular 0.64", &p, 1);
    sc.model &= ~LM_LOCAL_VIEWER;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "infinite viewer: H = HWVSPOT, specular 1", &p, 1);
    done(r);
}

/* T53: NORMALIZE_NORMALS: the normal (0, 0, 2) unit length, or N.L 2 without. */
static void
t_normalize(rr *r)
{
    if (!begin(r, "rreg-t-normalize", "Mesa radeon_state.c (NORMALIZE_NORMALS); doc Transform", 1))
        return;
    open_tcl(r, 32, 32);
    light0(0.3f, 0.2f, 0.1f);
    sc.model |= LM_NORMALIZE;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p   = vtx(0, 0, 0.5f);
    p.n[2] = 2;
    lit_check(r, "NORMALIZE_NORMALS: N.L 1", &p, 1);
    sc.model &= ~LM_NORMALIZE;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "without: N.L 2", &p, 1);
    done(r);
}

/* T54: RESCALE_NORMALS multiplies the normal by VS_EYE_VECTOR.w (0.5), before NORMALIZE_NORMALS. */
static void
t_rescale(rr *r)
{
    if (!begin(r, "rreg-t-rescale", "Mesa radeon_state.c (RESCALE_NORMALS, EYE_RESCALE_FACTOR); doc Transform", 1))
        return;
    open_tcl(r, 32, 32);
    light0(0.8f, 0.4f, 0.2f);
    sc.model |= LM_RESCALE;
    sc.eye[3] = 0.5f;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    lit_check(r, "RESCALE_NORMALS: N.L 0.5", &p, 1);
    sc.model |= LM_NORMALIZE;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "RESCALE and NORMALIZE: N.L 1", &p, 1);
    done(r);
}

/* T55: SPECULAR_LIGHTS: (N.H)^shininess times the light's specular (the worked example's 269h: (217, 153, 255)); N.H 0.8;
   SPECULAR_LIGHTS clear; the light's ENABLE_SPECULAR clear. */
static void
t_specular(rr *r)
{
    if (!begin(r, "rreg-t-specular", "doc Worked lighting example (269h, shininess 4); Mesa radeon_state_init.c (SPECULAR_LIGHTS)", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model   = 0x269;
    light_t *l = &sc.l[0];
    l->ctl     = 0x27;
    set4(sc.global, 0.1f, 0, 0, 1);
    set4(l->amb, 0, 0.1f, 0, 0);
    set4(l->dif, 0.5f, 0.25f, 1, 0);
    set4(l->spe, 0.25f, 0.25f, 0.25f, 0);
    set4(l->pos, 0, 0, 1, 0);
    set4(l->spot, 0, 0, 1, 0);
    sc.shininess = 4;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p   = vtx(0, 0, 0.5f);
    p.n[2] = 2;
    lit_check(r, "worked example: (217, 153, 255)", &p, 1);
    set4(l->spot, 0, 0.6f, 0.8f, 0);
    scene_upload(r);
    lit_check(r, "HWVSPOT (0, 0.6, 0.8): 0.8^4 x 0.25", &p, 1);
    sc.model = 0x249;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "SPECULAR_LIGHTS clear", &p, 1);
    sc.model = 0x269;
    l->ctl   = 0x23;
    scene_upload(r);
    lit_check(r, "the light's ENABLE_SPECULAR clear", &p, 1);
    done(r);
}

/* T56: GL 1.2.1 eq. (2.2) adds a light's specular only where n (.) VP is not 0, and (.) is max(d1.d2, 0): so only
   where N.L > 0. A light behind the surface (N.L -0.8) and one in its plane (N.L 0) give none; one in front gives
   (N.H)^s. */
static void
t_spec_gate(rr *r)
{
    if (!begin(r, "rreg-t-spec-gate", "GL 1.2.1 2.13.1 eq. (2.2): f_i = 1 if max(n.VP, 0) != 0; doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model    = LM_LIGHTING | LM_SPECULAR;
    sc.l[0].ctl = PL_ENABLE | PL_SPECULAR;
    set4(sc.l[0].spe, 0, 1, 0, 0);
    set4(sc.l[0].pos, 0, 0.6f, -0.8f, 0);
    set4(sc.l[0].spot, 0, 0, 1, 0);
    sc.shininess = 1;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    set_pp(r, PP_SPECULAR);
    tv p = vtx(0, 0, 0.5f), v[3];
    full_tri(v, &p);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    const double none[4] = { 0, 0, 0, 1 }; /* diffuse 0, global alpha 1, no specular */
    ref_clear();
    ref_fill(argb(none));
    check_img(r, "N.L -0.8: no specular", 1);
    set4(sc.l[0].pos, 0, 1, 0, 0);
    scene_upload(r);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    check_img(r, "N.L 0: no specular", 1);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    scene_upload(r);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    const double lit[4] = { 0, 1, 0, 1 }; /* N.L 1, N.H 1: specular (N.H)^1 = 1 green */
    ref_clear();
    ref_fill(argb(lit));
    check_img(r, "N.L 1, N.H 1: specular (0, 255, 0)", 1);
    done(r);
}

/* T57: DIFFUSE_SPECULAR_COMBINE adds the specular into the diffuse and outputs specular 0, so SPECULAR_ENABLE adds
   nothing more; without it the specular reaches the pixel only through SPECULAR_ENABLE. */
static void
t_combine(rr *r)
{
    if (!begin(r, "rreg-t-combine", "Mesa radeon_state.c (DIFFUSE_SPECULAR_COMBINE); 7189 GL 140h; doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model    = LM_LIGHTING | LM_SPECULAR | LM_COMBINE;
    sc.l[0].ctl = PL_ENABLE | PL_SPECULAR;
    set4(sc.l[0].dif, 0.2f, 0.3f, 0, 0);
    set4(sc.l[0].spe, 0, 0, 0.5f, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    set4(sc.l[0].spot, 0, 0, 1, 0);
    sc.shininess = 1;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    tv p = vtx(0, 0, 0.5f);
    set_pp(r, PP_SPECULAR);
    lit_check(r, "COMBINE, SPECULAR_ENABLE: added once", &p, 1);
    set_pp(r, 0);
    lit_check(r, "COMBINE alone: in the diffuse", &p, 1);
    sc.model &= ~LM_COMBINE;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "neither: diffuse only", &p, 1);
    set_pp(r, PP_SPECULAR);
    lit_check(r, "SPECULAR_ENABLE alone: added in the pixel pipe", &p, 1);
    done(r);
}

/* T58: LIGHT_NO_NORMAL_AMBIENT_ONLY (both Direct3D drivers, every lit draw, with normals) and LOCAL_LIGHT_VEC_GL (Mesa
   and the 7189 GL driver) leave directional lighting of a vertex with a normal as it was; LIGHT_ALPHA, the first
   without a normal, the second with a local light, are open. */
static void
t_light_flags(rr *r)
{
    if (!begin(r, "rreg-t-light-flags", "7189 D3D and XP in-box traces (bit 9 set, 20Dh); Mesa radeon_state_init.c (LOCAL_LIGHT_VEC_GL); Mesa radeon_reg.h", 1))
        return;
    open_tcl(r, 32, 32);
    light0(0.4f, 0.6f, 0.2f);
    set4(sc.global, 0.1f, 0, 0, 1);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p   = vtx(0, 0, 0.5f), v[3];
    p.n[0] = 0.6f;
    p.n[2] = 0.8f;
    sc.model |= LM_NO_NORMAL;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "LIGHT_NO_NORMAL_AMBIENT_ONLY with normals", &p, 1);
    sc.model = LM_LIGHTING | LM_LOCAL_VEC_GL;
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "LOCAL_LIGHT_VEC_GL, directional light", &p, 1);
    sc.model = LM_LIGHTING;
    rr_note(r, "lit without flags: %x", ref_pixel(&p));
    full_tri(v, &p);
    reg(r, TCL_LIGHT_MODEL, LM_LIGHTING | LM_LIGHT_ALPHA);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_info(r, "pixel (16, 16) under LIGHT_ALPHA", rr_px(r, &fb, 16, 16));
    reg(r, TCL_LIGHT_MODEL, LM_LIGHTING | LM_NO_NORMAL);
    reclear(r);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 3);
    settle(r);
    rr_info(r, "pixel (16, 16) under LIGHT_NO_NORMAL_AMBIENT_ONLY without a normal (ambient only: 1A0000h)", rr_px(r, &fb, 16, 16));
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    sc.l[0].ctl = PL_ENABLE | PL_LOCAL;
    set4(sc.l[0].pos, 0, 3, 4, 1);
    sc.model = LM_LIGHTING | LM_LOCAL_VEC_GL;
    scene_upload(r);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_note(r, "a local light at (0, 3, 4) without LOCAL_LIGHT_VEC_GL gives %x", ref_pixel(&p));
    rr_info(r, "pixel (16, 16), the same under LOCAL_LIGHT_VEC_GL", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T60: colour sources: XP in-box's 00E90205h (emissive STATE_MULT, ambient and diffuse VERTEX_DIFFUSE, specular
   VERTEX_SPECULAR) with SPECULAR_LIGHTS; a vertex without the colour a source names is open. */
static void
t_sources(rr *r)
{
    if (!begin(r, "rreg-t-sources", "XP in-box trace (00E90205h); Mesa radeon_reg.h *_SOURCE, radeon_state.c (colour material); doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model = 0x00e90221;
    set4(sc.global, 0.1f, 0.1f, 0.1f, 1);
    sc.l[0].ctl = PL_ENABLE | PL_AMBIENT | PL_SPECULAR;
    set4(sc.l[0].amb, 0.1f, 0.1f, 0.1f, 0);
    set4(sc.l[0].dif, 0.5f, 0.5f, 0.5f, 0);
    set4(sc.l[0].spe, 1, 1, 1, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    set4(sc.l[0].spot, 0, 0, 1, 0);
    sc.shininess = 1;
    set4(sc.mat, 0.1f, 0, 0, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE | SEL_SPECULAR);
    set_pp(r, PP_SPECULAR);
    tv p = vtx(0, 0, 0.5f), v[3];
    p.c  = 0xff8040ffu;
    p.s  = 0xff008000u;
    lit_check(r, "00E90221h: vertex diffuse and specular as sources", &p, 1);
    full_tri(v, &p);
    reclear(r);
    tdraw(r, VF_Z | VF_N0, v, 3);
    settle(r);
    rr_note(r, "VERTEX_DIFFUSE and _SPECULAR sources with no colour in the vertex are open (model: white, specular 0)");
    rr_info(r, "pixel (16, 16)", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T61: the lit alpha: VS_GLOBAL_AMBIENT.a under STATE_PREMULT, else the diffuse source's alpha (model). */
static void
t_lit_alpha(rr *r)
{
    if (!begin(r, "rreg-t-lit-alpha", "doc Lighting (out.diffuse.a), Model choices", 1))
        return;
    open_tcl(r, 32, 32);
    light0(0.5f, 0.5f, 0.5f);
    set4(sc.global, 0, 0, 0, 0.4f);
    set4(sc.mat + 8, 1, 1, 1, 0.8f);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    p.c  = 0x33ffffffu;
    lit_check(r, "STATE_PREMULT: global ambient alpha 0.4", &p, 1);
    sc.model = LM_LIGHTING | LM_SRC(T_DIFFUSE, S_MULT);
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "diffuse STATE_MULT: material alpha 0.8", &p, 1);
    sc.model = LM_LIGHTING | LM_SRC(T_DIFFUSE, S_VDIFFUSE);
    reg(r, TCL_LIGHT_MODEL, sc.model);
    lit_check(r, "diffuse VERTEX_DIFFUSE: vertex alpha 33h", &p, 1);
    done(r);
}

/* T63: IS_LOCAL: L = normalize(DIRPOS - P); clear, DIRPOS is the direction as given. The vertex sits at the eye point
   MODELVIEW_0 gives. */
static void
t_light_local(rr *r)
{
    if (!begin(r, "rreg-t-light-local", "Mesa radeon_state.c (IS_LOCAL when position w != 0); doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    scene_new();
    sc.model    = LM_LIGHTING;
    sc.l[0].ctl = PL_ENABLE | PL_LOCAL;
    set4(sc.l[0].dif, 1, 0, 0, 0);
    set4(sc.l[0].pos, 0, 3, 4, 1);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    lit_check(r, "local light at (0, 3, 4), vertex at 0: N.L 0.8", &p, 1);
    mv_point(m, 0, 3, 0);
    mat(r, SLOT_MV, m);
    lit_check(r, "vertex at (0, 3, 0): N.L 1", &p, 1);
    sc.l[0].ctl = PL_ENABLE;
    scene_upload(r);
    lit_check(r, "IS_LOCAL clear: (0, 3, 4) as a direction, N.L 4 clamped", &p, 1);
    done(r);
}

/* T64: IS_SPOT: L.S below the cutoff (scalar 16) gives 0, else (L.S)^exponent (scalar 8); S = HWVSPOT (0, 0.6, 0.8),
   L = (0, 0, 1). */
static void
t_light_spot(rr *r)
{
    if (!begin(r, "rreg-t-light-spot", "Mesa radeon_state.c (IS_SPOT, SS_LIGHT_SPOT_EXPONENT, _CUTOFF, negated direction in HWVSPOT); doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    scene_new();
    sc.model    = LM_LIGHTING;
    sc.l[0].ctl = PL_ENABLE | PL_LOCAL | PL_SPOT;
    set4(sc.global, 0, 0, 0.2f, 1);
    set4(sc.l[0].dif, 1, 0, 0, 0);
    set4(sc.l[0].pos, 0, 0, 5, 1);
    set4(sc.l[0].spot, 0, 0.6f, 0.8f, 0);
    sc.l[0].sc[S_SPOT_EXP] = 2;
    sc.l[0].sc[S_SPOT_CUT] = 0.7f;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    lit_check(r, "L.S 0.8 inside cutoff 0.7: 0.8^2", &p, 1);
    sc.l[0].sc[S_SPOT_CUT] = 0.9f;
    scene_upload(r);
    lit_check(r, "cutoff 0.9: outside, ambient only", &p, 1);
    done(r);
}

/* T65: ENABLE_RANGE_ATTEN divides by c + l d + q d^2 from octword 104 + i read as (q, l, c); CONSTANT_RANGE_ATTEN
   takes scalar 40 + i. A local light at distance 2. */
static void
t_atten(rr *r)
{
    if (!begin(r, "rreg-t-atten", "Mesa radeon_context.h (LIT_ATTEN_QUADRATIC, _LINEAR, _CONST), radeon_state.c (1/c at 40+i); doc Lighting", 1))
        return;
    open_tcl(r, 32, 32);
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    scene_new();
    sc.model    = LM_LIGHTING;
    sc.l[0].ctl = PL_ENABLE | PL_LOCAL | PL_RANGE;
    set4(sc.l[0].dif, 0.9f, 0, 0, 0);
    set4(sc.l[0].pos, 0, 0, 2, 1);
    set4(sc.l[0].att, 0.25f, 0, 1, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f);
    lit_check(r, "(q 0.25, l 0, c 1), d 2: 1/2", &p, 1);
    set4(sc.l[0].att, 0, 0.5f, 0.5f, 0);
    scene_upload(r);
    lit_check(r, "(q 0, l 0.5, c 0.5), d 2: 2/3", &p, 1);
    sc.l[0].ctl         = PL_ENABLE | PL_LOCAL | PL_CONSTANT;
    sc.l[0].sc[S_INV_C] = 0.4f;
    scene_upload(r);
    lit_check(r, "CONSTANT_RANGE_ATTEN: scalar 40 = 0.4", &p, 1);
    done(r);
}

/* T66: DUAL_CONE on a directional light (ATI's Direct3D drivers write 27h) lights as 07h; on a spot light it is open. */
static void
t_dual_cone(rr *r)
{
    if (!begin(r, "rreg-t-dual-cone", "7189 D3D and XP in-box traces (PER_LIGHT 27h on directional lights); Mesa radeon_reg.h DUAL_CONE", 1))
        return;
    open_tcl(r, 32, 32);
    light0(0.5f, 0.25f, 0.75f);
    sc.l[0].ctl = PL_ENABLE | PL_AMBIENT | PL_SPECULAR | PL_DUAL;
    set4(sc.l[0].amb, 0.1f, 0.1f, 0.1f, 0);
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f), v[3];
    lit_check(r, "27h: a directional light lit as 07h", &p, 1);
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    sc.l[0].ctl = PL_ENABLE | PL_LOCAL | PL_SPOT | PL_DUAL;
    set4(sc.l[0].pos, 0, 0, 5, 1);
    set4(sc.l[0].spot, 0, 0.6f, 0.8f, 0);
    sc.l[0].sc[S_SPOT_EXP] = 2;
    sc.l[0].sc[S_SPOT_CUT] = 0.7f;
    scene_upload(r);
    full_tri(v, &p);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_note(r, "a spot light with DUAL_CONE is open; without it the pixel is %x", ref_pixel(&p));
    rr_info(r, "pixel (16, 16)", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T68: the 7189 D3D scalars (SPECULAR_THRESH 0.4585, RANGE_CUTOFF 0, DCD 0) with a directional light and shininess 8
   light as without them, and Mesa's RANGE_CUTOFF FLT_MAX with a local light at distance 2; their effect elsewhere is
   open. */
static void
t_thresh(rr *r)
{
    if (!begin(r, "rreg-t-thresh", "7189 D3D trace (scalars 24, 32, 0: 3EEAC0C7h, 0, 0 with shininess 8); Mesa radeon_state_init.c (range cutoff FLT_MAX)", 1))
        return;
    open_tcl(r, 32, 32);
    scene_new();
    sc.model    = LM_LIGHTING | LM_SPECULAR | LM_COMBINE;
    sc.l[0].ctl = 0x27;
    set4(sc.l[0].dif, 0.3f, 0, 0, 0);
    set4(sc.l[0].spe, 0, 0.5f, 0, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    set4(sc.l[0].spot, 0, 0, 1, 0);
    union {
        u32   u;
        float f;
    } th;
    th.u                 = 0x3eeac0c7u;
    sc.l[0].sc[S_THRESH] = th.f;
    sc.l[0].sc[S_RANGE]  = 0;
    sc.l[0].sc[S_DCD]    = 0;
    sc.shininess         = 8;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    tv p = vtx(0, 0, 0.5f), v[3];
    lit_check(r, "D3D's threshold, range cutoff 0, N.H 1: full specular", &p, 1);
    float m[16];
    mv_point(m, 0, 0, 0);
    mat(r, SLOT_MV, m);
    sc.l[0].ctl = PL_ENABLE | PL_LOCAL;
    set4(sc.l[0].pos, 0, 0, 2, 1);
    sc.l[0].sc[S_THRESH] = 0;
    sc.l[0].sc[S_RANGE]  = FLT_BIG;
    scene_upload(r);
    lit_check(r, "Mesa's range cutoff FLT_MAX, local light at 2", &p, 1);
    full_tri(v, &p);
    sc.l[0].sc[S_RANGE] = 1;
    scene_upload(r);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_note(r, "RANGE_CUTOFF 1 with the light at distance 2 is open; uncut it is %x", ref_pixel(&p));
    rr_info(r, "pixel (16, 16)", rr_px(r, &fb, 16, 16));
    sc.l[0].ctl = 0x27;
    set4(sc.l[0].pos, 0, 0, 1, 0);
    set4(sc.l[0].spot, 0, 0.6f, 0.8f, 0);
    sc.l[0].sc[S_THRESH] = 0.9f;
    sc.l[0].sc[S_RANGE]  = 0;
    sc.shininess         = 1;
    scene_upload(r);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_note(r, "SPECULAR_THRESH 0.9 above N.H 0.8 is open; with the specular it is %x", ref_pixel(&p));
    rr_info(r, "pixel (16, 16)", rr_px(r, &fb, 16, 16));
    sc.l[0].sc[S_THRESH] = 0;
    sc.l[0].sc[S_DCD]    = 1;
    scene_upload(r);
    reclear(r);
    tdraw(r, VF_Z | VF_N0 | VF_PKCOLOR, v, 3);
    settle(r);
    rr_info(r, "pixel (16, 16) with SS_LIGHT_DCD 1 (open)", rr_px(r, &fb, 16, 16));
    done(r);
}

/* T69: 2280h, which no header names, holds what is written (doc map: RW); a draw with it set is open. */
static void
t_2280(rr *r)
{
    if (!begin(r, "rreg-t-2280", "Linux reg_srcs/r100 (skipped by the KMS safe list); doc Map (RW)", 1))
        return;
    open_tcl(r, 32, 32);
    settle(r);
    wr(r, TCL_2280, 0x12345678);
    rr_check(r, "2280h by MMIO", 0x12345678, rd(r, TCL_2280));
    reg(r, TCL_2280, 0xa5a5a5a5u);
    settle(r);
    rr_check(r, "2280h by type 0", 0xa5a5a5a5u, rd(r, TCL_2280));
    tv p = vtx(0, 0, 0.5f), v[3];
    full_tri(v, &p);
    reg(r, TCL_2280, 0xffffffffu);
    reclear(r);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 3);
    rr_info(r, "pixels drawn with 2280h FFFFFFFFh (1024 whole)", drawn(r));
    reg(r, TCL_2280, 0);
    done(r);
}

/* T70: a vector upload takes effect at the next draw without STATE_FLUSH (the 7189 GL driver never writes it and
   reloads its matrices between draws), and with it (Mesa). */
static void
t_state_flush(rr *r)
{
    if (!begin(r, "rreg-t-state-flush", "7189 GL trace (no STATE_FLUSH); Mesa radeon_state_init.c, Linux radeon_state.c (STATE_FLUSH 0 before vectors)", 1))
        return;
    open_tcl(r, 64, 64);
    float a[16], b[16];
    memcpy(a, ID, sizeof(a));
    memcpy(b, ID, sizeof(b));
    a[0] = a[5] = b[0] = b[5] = 0.25f;
    a[3]                      = -0.5f;
    b[3]                      = 0.5f;
    u32 d[16];
    tv  p = vtx(0, 0, 0.5f), v[6];
    quad(v, &p, -1, -1, 1, 1);
    ref_clear();
    for (int k = 0; k < 16; k++)
        d[k] = fbits(a[k]);
    reg(r, TCL_VECTOR_INDX, 4 * SLOT_MP | (1u << 16));
    rr_pkt0_same(r, TCL_VECTOR_DATA, 16, d);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    memcpy(hs.mp, a, sizeof(hs.mp));
    ref_tris(v, 6);
    for (int k = 0; k < 16; k++)
        d[k] = fbits(b[k]);
    reg(r, TCL_VECTOR_INDX, 4 * SLOT_MP | (1u << 16));
    rr_pkt0_same(r, TCL_VECTOR_DATA, 16, d);
    for (int k = 0; k < 6; k++)
        v[k].c = GREEN;
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    memcpy(hs.mp, b, sizeof(hs.mp));
    ref_tris(v, 6);
    check_img(r, "two matrices, no STATE_FLUSH: each draw its own", 1);
    a[7] = b[7] = 0.5f;
    reclear(r);
    ref_clear();
    mat(r, SLOT_MP, a);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    ref_tris(v, 6);
    mat(r, SLOT_MP, b);
    for (int k = 0; k < 6; k++)
        v[k].c = RED;
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    ref_tris(v, 6);
    check_img(r, "the same with STATE_FLUSH (Mesa)", 1);
    settle(r);
    rr_info(r, "STATE_FLUSH reads after writes of 0", rd(r, TCL_STATE_FLUSH));
    done(r);
}

/* T71: both Direct3D drivers put the projection in VS_MATRIX_EYE2CLIP and projection x modelview in MODELPROJECT_0:
   so drawn that way, the draw is MODELPROJECT_0's. Other EYE2CLIP contents are open. */
static void
t_eye2clip(rr *r)
{
    if (!begin(r, "rreg-t-eye2clip", "7189 D3D and XP in-box traces (octwords 112-115 projection, slot 8 projection x modelview)", 1))
        return;
    open_tcl(r, 64, 64);
    float mv[16], mp[16];
    memcpy(mv, ID, sizeof(mv));
    mv[3] = 0.5f;
    memcpy(mp, HALF, sizeof(mp));
    mp[3] = 0.25f;
    mat(r, SLOT_MV, mv);
    vec(r, VS_EYE2CLIP, 1, 16, HALF);
    mat(r, SLOT_MP, mp);
    tv p = vtx(0, 0, 0.5f), v[6];
    quad_check(r, "EYE2CLIP the projection, MODELPROJECT_0 projection x modelview", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    static const float sevens[16] = { 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7 };
    vec(r, VS_EYE2CLIP, 1, 16, sevens);
    quad(v, &p, -1, -1, 1, 1);
    reclear(r);
    tdraw(r, VF_Z | VF_PKCOLOR, v, 6);
    rr_note(r, "EYE2CLIP all 7.0 is open; 1024 is MODELPROJECT_0's square");
    rr_info(r, "pixels drawn", drawn(r));
    done(r);
}

/* T72: the guard band (scalars 48-51; the R5xx registers' reading, doc Clipping): the viewport the middle 32 of a 64
   pixel window, so the band outside it is visible. A triangle at clip x 1.2 to 1.8: cut at HC 1.5; dropped past HD
   1.0; whole inside HC 2.5 and HD 2; and the same in y. */
static void
t_guard(rr *r)
{
    if (!begin(r, "rreg-t-guard", "Mesa radeon_reg.h SS_*_GUARD_*_ADJ 48-51; AMD R5xx Acceleration 7.4.12-13 (hint); 7189 D3D trace (1.5, 1.0); doc Clipping", 1))
        return;
    open_tcl(r, 64, 64);
    viewport(r, 16, 32, -16, 32);
    tv p = vtx(0, 0, 0.5f), v[3], w[3];
    v[0] = v[1] = v[2] = p;
    v[0].x             = 1.2f;
    v[0].y             = -0.5f;
    v[1].x             = 1.8f;
    v[1].y             = -0.5f;
    v[2].x             = 1.2f;
    v[2].y             = 0.5f;
    for (int k = 0; k < 3; k++) {
        w[k]   = v[k];
        w[k].x = v[k].y;
        w[k].y = v[k].x;
        w[k].c = GREEN;
    }
    set_guard(r, 1, 1, 1.5f, 2);
    tri_check(r, "HC 1.5, HD 2: cut at x = 1.5w", VF_Z | VF_PKCOLOR, v, 3, 1);
    set_guard(r, 1, 1, 1.5f, 1);
    tri_check(r, "HC 1.5, HD 1: every vertex past x = w, dropped", VF_Z | VF_PKCOLOR, v, 3, 1);
    set_guard(r, 1, 1, 2.5f, 2);
    tri_check(r, "HC 2.5, HD 2: drawn whole", VF_Z | VF_PKCOLOR, v, 3, 1);
    set_guard(r, 1.5f, 2, 1, 1);
    tri_check(r, "VC 1.5, VD 2: cut at y = 1.5w", VF_Z | VF_PKCOLOR, w, 3, 1);
    set_guard(r, 1, 1, 1, 1);
    done(r);
}

/* T73: z is cut at w and -w: a quad with z = x + 0.5 loses x > 0.5, one with z = x - 0.5 loses x < -0.5. */
static void
t_zclip(rr *r)
{
    if (!begin(r, "rreg-t-zclip", "doc Clipping (planes 8, 9: -w <= z <= w, inferred from every traced viewport); tcl_clip_tests", 1))
        return;
    open_tcl(r, 64, 64);
    tv p = vtx(0, 0, 0), v[6];
    quad(v, &p, -1, -1, 1, 1);
    for (int k = 0; k < 6; k++)
        v[k].z = v[k].x + 0.5f;
    tri_check(r, "z = x + 0.5: cut at z = w (x 0.5)", VF_Z | VF_PKCOLOR, v, 6, 1);
    for (int k = 0; k < 6; k++)
        v[k].z = v[k].x - 0.5f;
    tri_check(r, "z = x - 0.5: cut at z = -w (x -0.5)", VF_Z | VF_PKCOLOR, v, 6, 1);
    done(r);
}

/* T74: a triangle wholly past one plane is dropped; one across a cut plane is cut, the pieces flat-shaded by the
   original provoking (last) vertex although the cut removed it (model). */
static void
t_cut(rr *r)
{
    if (!begin(r, "rreg-t-cut", "doc Clipping (three-way handling, provoking vertex kept: model); tcl_clip_tests", 1))
        return;
    open_tcl(r, 64, 64);
    tv p = vtx(0, 0, 1.5f), v[3];
    full_tri(v, &p);
    tri_check(r, "z 1.5 everywhere: dropped", VF_Z | VF_PKCOLOR, v, 3, 1);
    reg(r, SE_CNTL, SE_FLAT);
    static const float at[3][3] = {
        { -1, -1, 0 },
        { 1,  -1, 0 },
        { -1, 1,  3 }
    };
    static const u32 c[3] = { RED, GREEN, BLUE };
    for (int k = 0; k < 3; k++) {
        v[k]   = vtx(at[k][0], at[k][1], at[k][2]);
        v[k].c = c[k];
    }
    tri_check(r, "cut at z = w, flat: the removed last vertex's blue", VF_Z | VF_PKCOLOR, v, 3, 1);
    reg(r, SE_CNTL, SE_GL);
    done(r);
}

/* T75: a rectangle list through the TCL is transformed but not cut (model): HALF's square across plane 0. */
static void
t_rect_cut(rr *r)
{
    if (!begin(r, "rreg-t-rect-cut", "doc Clipping (rectangle lists never cut or dropped: model); 3D chapter Rectangle lists (Linux corner order)", 1))
        return;
    open_tcl(r, 64, 64);
    mat(r, SLOT_MP, HALF);
    set_plane(r, 0, -1, 0, 0, 0);
    set_ucp(r, UCP_CLIP | UCP_EN(0));
    tv v[3];
    v[0] = vtx(-1, -1, 0.5f);
    v[1] = vtx(-1, 1, 0.5f);
    v[2] = vtx(1, 1, 0.5f);
    reclear(r);
    draw_immd(r, VF_Z | VF_PKCOLOR, D3D_TCL | PRIM_RECT_LIST, v, 3);
    ref_clear();
    ref_rect(16, 16, 48, 48, RED);
    check_img(r, "RECT_LIST across plane 0: HALF's whole square", 1);
    done(r);
}

/* T76: setup divides the TCL's clip coordinates by W and applies the viewport: w 2; w = z + 1 per vertex; a moved
   viewport. */
static void
t_divide(rr *r)
{
    if (!begin(r, "rreg-t-divide", "doc Divide and viewport handoff; 3D chapter Setup (SE_COORD_FMT bit 16, SE_CNTL bits 24, 25); Mesa radeon_tcl.c", 1))
        return;
    open_tcl(r, 64, 64);
    float m[16];
    memcpy(m, ID, sizeof(m));
    m[15] = 2;
    mat(r, SLOT_MP, m);
    tv p = vtx(0, 0, 0.5f), v[3];
    quad_check(r, "w 2: half size", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    memcpy(m, ID, sizeof(m));
    m[14] = 1;
    mat(r, SLOT_MP, m);
    v[0] = vtx(-1, -1, 0);
    v[1] = vtx(1, -1, 1);
    v[2] = vtx(-1, 1, 0);
    tri_check(r, "w = z + 1 per vertex", VF_Z | VF_PKCOLOR, v, 3, 1);
    mat(r, SLOT_MP, HALF);
    viewport(r, 16, 20, -16, 40);
    quad_check(r, "viewport X 16/20, Y -16/40", VF_Z | VF_PKCOLOR, &p, -1, -1, 1, 1, 1);
    done(r);
}

/* T77: fields a vertex lacks: no colour gives opaque white, no Z gives 0 (fog f = C), no Q gives 1 (perspective
   texturing reads S, T) (model). */
static void
t_out_defaults(rr *r)
{
    if (!begin(r, "rreg-t-out-defaults", "doc Input vertex (Absent column), Model choices", 1))
        return;
    open_tcl(r, 32, 32);
    tv p = vtx(0, 0, 0.5f);
    p.c  = WHITE;
    full_check(r, "no colour: opaque white", VF_Z, &p, 1);
    scene_new();
    set4(sc.fog, 0, 0.75f, -0.5f, 0);
    scene_upload(r);
    set_ucp(r, UCP_CLIP | FOG_LINEAR);
    set_sel(r, SEL_XYZW | SEL_SPECULAR);
    set_pp(r, PP_FOG);
    set_fogc(r, FOG_SPEC_ALPHA | 0x0000ff);
    p = vtx(0, 0, 0);
    full_check(r, "no Z: z 0, fog f = C 0.75", VF_PKCOLOR, &p, 2);
    set_ucp(r, UCP_CLIP);
    set_sel(r, SEL_XYZW);
    set_pp(r, 0);
    tex_open(r, 0x80004406);
    p          = vtx(0, 0, 0.5f);
    p.c        = WHITE;
    p.st[0][0] = tc(6);
    p.st[0][1] = tc(13);
    tex_check(r, "no Q0 under PERSPECTIVE_ENABLE: q 1", VF_Z | VF_PKCOLOR | VF_ST0, &p, texel(6, 13));
    done(r);
}

/* T78: precision: a translation of 1000 cancelled exactly; a cut at x = 0.1234567w; (N.H)^128 with N.H 0.99; GL 1.2.1
   2.1.1 asks for about 1 part in 10^5. */
static void
t_precision(rr *r)
{
    if (!begin(r, "rreg-t-precision", "GL 1.2.1 2.1.1 (1 part in 10^5); doc Model choices (host float32)", 1))
        return;
    open_tcl(r, 64, 64);
    float m[16];
    memcpy(m, ID, sizeof(m));
    m[0] = 1.0f / 4096;
    m[3] = -1000;
    m[5] = 1.0f / 4096;
    mat(r, SLOT_MP, m);
    tv p = vtx(0, 0, 0.5f), v[6];
    quad(v, &p, 4096000 - 2048, -2048, 4096000 + 2048, 2048);
    tri_check(r, "x / 4096 - 1000 at x 4096000 +- 2048", VF_Z | VF_PKCOLOR, v, 6, 1);
    mat(r, SLOT_MP, ID);
    set_plane(r, 0, -1, 0, 0, 0.1234567f);
    set_ucp(r, UCP_CLIP | UCP_EN(0));
    full_check(r, "plane x <= 0.1234567w: edge at window x 35.95", VF_Z | VF_PKCOLOR, &p, 1);
    settle(r);
    u32 col = 0;
    while (col < fb.w && rr_px(r, &fb, col, 16) != CLEAR)
        col++;
    rr_info(r, "first column not drawn on row 16 (36 by the reference)", col);
    set_ucp(r, UCP_CLIP);
    scene_new();
    sc.model    = LM_LIGHTING | LM_SPECULAR | LM_COMBINE;
    sc.l[0].ctl = PL_ENABLE | PL_SPECULAR;
    set4(sc.l[0].spe, 1, 1, 1, 0);
    set4(sc.l[0].pos, 0, 0, 1, 0);
    set4(sc.l[0].spot, 0, 0.14106736f, 0.99f, 0);
    sc.shininess = 128;
    scene_upload(r);
    set_sel(r, SEL_XYZW | SEL_DIFFUSE);
    lit_check(r, "(N.H)^128, N.H 0.99", &p, 2);
    done(r);
}

/* T4: PLL_PWRMGT_CNTL bit 20 TCL_BYPASS_DISABLE (RW) turns TCL_SCLK power management off, so bit 21
   TCL_CLOCK_ACTIVE_RD (R) reads 1: the clock runs. */
static void
t_pll_clock(rr *r)
{
    if (!begin(r, "rreg-t-pll-clock", "M6 RRG pp. 2-31, 2-32 (PLL_PWRMGT_CNTL [20] TCL_BYPASS_DISABLE, [21] TCL_CLOCK_ACTIVE_RD R)", 0))
        return;
    const u32 b20 = 1u << 20, b21 = 1u << 21;
    u32       v0 = rr_pll_rd(r, PLL_PWRMGT_CNTL);
    rr_info(r, "PLL_PWRMGT_CNTL as found", v0);
    rr_pll_wr(r, PLL_PWRMGT_CNTL, (v0 | b20) & ~b21);
    (void) rr_pll_rd(r, PLL_PWRMGT_CNTL);
    u32 v1 = rr_pll_rd(r, PLL_PWRMGT_CNTL);
    rr_check_mask(r, "TCL_BYPASS_DISABLE written 1", b20, b20, v1);
    if (r->tcl)
        rr_check_mask(r, "TCL_CLOCK_ACTIVE_RD with TCL_SCLK power management off", b21, b21, v1);
    else
        rr_info(r, "RV100 (no TCL): TCL_CLOCK_ACTIVE_RD with [20] set", v1 & b21);
    rr_pll_wr(r, PLL_PWRMGT_CNTL, (v0 & ~b20) | b21);
    u32 v2 = rr_pll_rd(r, PLL_PWRMGT_CNTL);
    rr_check_mask(r, "TCL_BYPASS_DISABLE written 0", b20, 0, v2);
    rr_info(r, "TCL_CLOCK_ACTIVE_RD, power management on, TCL idle, 1 written (open)", v2 & b21);
    rr_pll_wr(r, PLL_PWRMGT_CNTL, v0);
    done(r);
}

/* T5: an MMIO draw (SE_VTX_FMT, SE_VF_CNTL walk 3, the vertices to SE_PORT_DATA0, as xf86-video-ati's MMIO path) with
   TCL_ENABLE goes through the TCL like a packet's. */
static void
t_mmio_draw(rr *r)
{
    if (!begin(r, "rreg-t-mmio-draw", "3D chapter SE_PORT_DATA0 and MMIO draws (xf86-video-ati radeon_exa_render.c MMIO path); doc Selecting the TCL", 1))
        return;
    open_tcl(r, 64, 64);
    mat(r, SLOT_MP, HALF);
    settle(r);
    tv v[3];
    v[0]      = vtx(-1, -1, 0.5f);
    v[1]      = vtx(1, -1, 0.5f);
    v[2]      = vtx(-1, 1, 0.5f);
    fifo_free = 0;
    mw(r, SE_VTX_FMT, VF_Z | VF_PKCOLOR);
    mw(r, SE_VF_CNTL, PRIM_TRI_LIST | WALK_DATA | VC_RADEON | VC_TCL | (3u << 16));
    for (int k = 0; k < 3; k++) {
        u32 d[8], n = pack(d, VF_Z | VF_PKCOLOR, &v[k]);
        for (u32 i = 0; i < n; i++)
            mw(r, SE_PORT_DATA0, d[i]);
    }
    rr_flush_idle(r);
    ref_clear();
    ref_tris(v, 3);
    check_img(r, "MMIO TCL draw: HALF's triangle", 1);
    done(r);
}

/* the block's state put back: the TCL's selection registers 0, no planes, no fog, no lighting */
static void
restore(rr *r)
{
    if (!keep.saved || !r->cp_on)
        return;
    if (r->tcl) {
        const u32 z[11] = { 0 };
        rr_pkt0(r, TCL_OUTPUT_VTX_FMT, 11, z);
    }
    reg(r, PP_CNTL, 0);
    reg(r, SE_CNTL_STATUS, keep.status);
    rr_cp_wait(r, 2000);
    rr_flush_idle(r);
}

void
rr_cases_tcl(rr *r)
{
    /* first: the memories as power-on left them */
    t_mem_reset(r);
    /* selecting the TCL */
    t_enable(r);
    t_rv100_draw(r);
    t_bypass(r);
    /* ports and memories */
    t_vec_indx(r);
    t_vec_data(r);
    t_dword_count(r);
    t_vec_restart(r);
    t_partial_octword(r);
    t_scalar(r);
    t_port_read(r);
    t_byte_mask(r);
    t_wrap(r);
    t_vec_map(r);
    t_material(r);
    t_shininess(r);
    /* output format and select, matrix select */
    t_out_fmt(r);
    t_no_xyzw(r);
    t_lit_diffuse(r);
    t_lit_specular(r);
    t_nan_inorder(r);
    t_tex_output(r);
    t_mat_select(r);
    /* user planes, fog, two-sided lighting, UCP_VERT_BLEND_CTL bits, culling */
    t_ucp(r);
    t_ucp_model(r);
    t_ucp_nospace(r);
    t_fog_exp(r);
    t_fog_range(r);
    t_fog_unlit(r);
    t_fog_param(r);
    t_spec_defaults(r);
    t_twoside(r);
    t_bit15_w1(r);
    t_cull(r);
    /* texture coordinates */
    t_texmat(r);
    t_texgen_eyenorm(r);
    t_texgen_texcoord(r);
    t_texgen_obj_eye(r);
    t_texgen_unknown(r);
    /* lighting */
    t_light_model(r);
    t_local_viewer(r);
    t_normalize(r);
    t_rescale(r);
    t_specular(r);
    t_spec_gate(r);
    t_combine(r);
    t_light_flags(r);
    t_sources(r);
    t_lit_alpha(r);
    t_light_local(r);
    t_light_spot(r);
    t_atten(r);
    t_dual_cone(r);
    t_thresh(r);
    /* the other registers, clipping, the handoff */
    t_2280(r);
    t_state_flush(r);
    t_eye2clip(r);
    t_guard(r);
    t_zclip(r);
    t_cut(r);
    t_rect_cut(r);
    t_divide(r);
    t_out_defaults(r);
    t_precision(r);
    /* last: the PLL and an MMIO draw */
    t_pll_clock(r);
    t_mmio_draw(r);
    restore(r);
}
