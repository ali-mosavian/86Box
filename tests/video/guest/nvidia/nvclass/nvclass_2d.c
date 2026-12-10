/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          2D class scripts. Method numbers, formats and the expected
 *          pixels come from doc/hardware/nvidia-nv15-2d.md (class tables,
 *          color formats, operations, ROP3, patterns, clipping, lines,
 *          triangles, images); NV3 surfaces and the NV1/NV3-style classes
 *          follow the same chapter's NV1/NV3-style rows.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

#define OBJ  0 /* the drawing object */
#define SURF 1 /* 2D surface pair, or the NV1-style destination surface */
#define CTX  2 /* context objects while they are set up */
#define SRC  3 /* NV1-style source surface */
#define AUX  4 /* swizzled surface, M2MF */

enum { W_CLIP  = 1,
       W_PAT   = 2,
       W_ROP   = 4,
       W_BETA  = 8,
       W_BETA4 = 16,
       W_KEY   = 32 };

typedef struct cls_info {
    u8  cls;
    u8  nv1; /* NV1/NV3 style: 58h/59h surfaces, 17h chroma, 18h pattern, operations 0-2 */
    u16 clip, pat, rop, beta, beta4, surf, key, src;
} cls_info;

static const cls_info classes[] = {
    /* cls  nv1 clip   pat    rop    beta   beta4  surf   key    src */
    { 0x5C, 0, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x5D, 0, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x5E, 0, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x4A, 0, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x5F, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x9F, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x61, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x65, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x8A, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x60, 0, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x1A0, 0x188, 0 },
    { 0x64, 0, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x1A0, 0x188, 0 },
    { 0x76, 0, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x184, 0 },
    { 0x66, 0, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x184, 0 },
    { 0x77, 0, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x63, 0, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x89, 0, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0, 0 },
    { 0x1C, 1, 0x184, 0x188, 0x18C, 0x190, 0, 0x194, 0, 0 },
    { 0x1D, 1, 0x184, 0x188, 0x18C, 0x190, 0, 0x194, 0, 0 },
    { 0x1E, 1, 0x184, 0x188, 0x18C, 0x190, 0, 0x194, 0, 0 },
    { 0x1F, 1, 0x188, 0x18C, 0x190, 0x194, 0, 0x19C, 0x184, 0x198 },
    { 0x21, 1, 0x188, 0x18C, 0x190, 0x194, 0, 0x198, 0x184, 0 },
    { 0x36, 1, 0, 0x188, 0x18C, 0x190, 0, 0x194, 0x184, 0 },
    { 0x37, 1, 0, 0x188, 0x18C, 0x190, 0, 0x194, 0, 0 },
    { 0x4B, 1, 0, 0x184, 0x188, 0x18C, 0, 0x190, 0, 0 },
    { 0 }
};

static const cls_info *
info(u32 cls)
{
    const cls_info *c;
    for (c = classes; c->cls; c++)
        if (c->cls == cls)
            return c;
    return 0;
}

/* Set by suite and0: every class's plain copy is SRCCOPY_AND. */
static int copy_and;

/* The plain copy: SRCCOPY (3), or SRCCOPY_AND (0) on the NV1-style classes, which take operations 0-2 only (NV4's
   RMs after 3.68 stop the channel on 3), and under copy_and; it copies an opaque source the same. */
static u32
copy_op(const cls_info *ci)
{
    return ci->nv1 || copy_and ? 0 : 3;
}

/* NV1/NV3-style classes are what NVIDIA's drivers use on the RIVA 128 and nothing uses them later. */
static int
nv1_phase(const nvc *n)
{
    return n->chip == 3 ? 0 : 1;
}

/* ---- context objects ---- */

static void
ctx_rop(nvc *n, nvc_pipe *p, u32 rop)
{
    u32 h = nvc_object_get(n, 0x43, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, rop);
    p->rop = rop;
}

/* Monochrome 8x8 checker pattern, LE bit order. 44h takes its colours in the format NVIDIA's drivers use at the
   surface's depth (A16R5G6B5 or X16A1R5G5B5 at 16 bits, A8R8G8B8 otherwise); 18h takes A8R8G8B8, which PGRAPH widens
   every NV1 colour to. */
static void
ctx_pattern(nvc *n, nvc_pipe *p, u32 cls, u32 sfmt, u32 c0, u32 c1)
{
    u32 h = nvc_object_get(n, cls, 0), fmt = 3, w0 = c0, w1 = c1;
    if (!h)
        return;
    if (cls == 0x44 && sfmt == NVC_S_R5G6B5) {
        fmt = 1;
        w0  = 0xFFFF0000u | nvc_encode(sfmt, c0);
        w1  = 0xFFFF0000u | nvc_encode(sfmt, c1);
    } else if (cls == 0x44 && (sfmt == NVC_S_X1R5G5B5 || sfmt == NVC_S_X1R5G5B5_Z)) {
        fmt = 2;
        w0  = 0x8000u | nvc_encode(sfmt, c0);
        w1  = 0x8000u | nvc_encode(sfmt, c1);
    }
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, fmt);
    nvc_m(n, CTX, 0x304, 2);
    nvc_m(n, CTX, 0x308, 0);
    if (cls == 0x44)
        nvc_m(n, CTX, 0x30C, 1);
    nvc_m(n, CTX, 0x310, w0);
    nvc_m(n, CTX, 0x314, w1);
    nvc_m(n, CTX, 0x318, 0xAA55AA55u);
    nvc_m(n, CTX, 0x31C, 0xAA55AA55u);
    p->pattern      = 1;
    p->pat_shape    = 0;
    p->pat_select   = 1;
    p->pat_bits[0]  = 0xAA55AA55u;
    p->pat_bits[1]  = 0xAA55AA55u;
    p->pat_color[0] = c0;
    p->pat_color[1] = c1;
}

static void
ctx_clip(nvc *n, nvc_pipe *p, int x, int y, int w, int h)
{
    u32 o = nvc_object_get(n, 0x19, 0);
    if (!o)
        return;
    nvc_use(n, CTX, o);
    nvc_m(n, CTX, 0x300, (u32) y << 16 | (u32) x);
    nvc_m(n, CTX, 0x304, (u32) h << 16 | (u32) w);
    p->clip = 1;
    p->cx0  = x;
    p->cy0  = y;
    p->cx1  = x + w;
    p->cy1  = y + h;
}

/* The TNT2's PGRAPH takes only 57h as an NV1-style class's colour key: binding 17h is a data error, after which
   3.68, 71.84 and 72.14 set the key bit themselves and 6.50 goes on without it (trace: 400100h acknowledged, no
   word A write), so the class draws unkeyed. */
static int
nv1_key_set(const nvc *n)
{
    return n->chip != 5 || !nvc_streq(n->driver, "6.50");
}

static void
ctx_key(nvc *n, nvc_pipe *p, u32 cls, u32 argb)
{
    u32 h = nvc_object_get(n, cls, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, 3);
    nvc_m(n, CTX, 0x304, argb);
    p->key      = (argb >> 24) != 0 && (cls != 0x17 || nv1_key_set(n));
    p->key_argb = argb;
}

static void
ctx_beta4(nvc *n, nvc_pipe *p, u32 v)
{
    u32 h = nvc_object_get(n, 0x72, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, v);
    p->beta4 = v;
}

static void
ctx_beta(nvc *n, nvc_pipe *p, u32 v)
{
    u32 h = nvc_object_get(n, 0x12, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, v);
    p->beta = (v & 0x80000000u) ? 0 : (v >> 23) & 0xFF;
}

/* NV1-style single surfaces: 58h destination, 59h source. FORMAT values for X1R5G5B5, X8R8G8B8 and Y8. */
static u32
nv1_surface_format(u32 fmt)
{
    switch (fmt) {
        case NVC_S_Y8:
            return 0x01010000u;
        case NVC_S_X1R5G5B5:
            return 0x01000000u;
        case NVC_S_Y16:
            return 0x01010001u;
        default:
            return 0x00000001u;
    }
}

/* The source surface (59h) of the blit 1Fh, which draw_object makes once the destination (58h) is bound to the blit.
   The RMs after 3.68 give a channel one of 58h and 59h (the 7x RMs 02010106h, 6.50 status 6), so the destination is
   freed first. PGRAPH keeps both surfaces' state, and a bind only marks the blit's slot (envytools'
   nv04_pgraph_set_ctx), so the blit reads both. */
static struct {
    u32 fmt, pitch, offset;
} nv1_src;

static void
nv1_surface(nvc *n, unsigned subchannel, u32 h, u32 fmt, u32 pitch, u32 offset)
{
    nvc_use(n, subchannel, h);
    if (n->chip >= 4)
        nvc_m(n, subchannel, 0x184, n->vram.handle);
    nvc_m(n, subchannel, 0x300, nv1_surface_format(fmt));
    nvc_m(n, subchannel, 0x308, pitch);
    nvc_m(n, subchannel, 0x30C, offset);
}

/* The destination surface (58h); for a class that reads one, the source surface's place for draw_object. */
static int
nv1_surfaces(nvc *n, u32 fmt, u32 pitch, u32 dst, u32 src)
{
    u32 d = nvc_object_get(n, 0x58, 0);
    if (!d)
        return -1;
    nv1_surface(n, SURF, d, fmt, pitch, dst);
    nv1_src.fmt    = fmt;
    nv1_src.pitch  = pitch;
    nv1_src.offset = src;
    return 0;
}

static u32
nv1_source(nvc *n)
{
    u32 s;
    nvc_object_free(n, 0x58);
    s = nvc_object_get(n, 0x59, 0);
    if (s)
        nv1_surface(n, SRC, s, nv1_src.fmt, nv1_src.pitch, nv1_src.offset);
    return s;
}

static int
surfaces(nvc *n, const cls_info *ci, const nvc_target *t, u32 src_offset)
{
    if (ci && ci->nv1)
        return nv1_surfaces(n, t->fmt, t->pitch, t->offset, src_offset);
    return nvc_surf2d(n, SURF, t->fmt, t->pitch, t->offset, src_offset);
}

/* The drawing object of `cls` with the inputs in `want` bound; one object per input set, bound once. */
static u32
draw_object(nvc *n, u32 cls, unsigned want)
{
    const cls_info *ci = info(cls);
    u32             h  = nvc_object_get(n, cls, want);
    nvc_object     *o;
    if (!h || !ci)
        return 0;
    nvc_use(n, OBJ, h);
    o = nvc_object_rec(n, h);
    if (o->user)
        return h;
    o->user = 1;
    if (ci->nv1) {
        nvc_m(n, OBJ, ci->surf, nvc_object_get(n, 0x58, 0));
        if (ci->src) {
            const u32 s = nv1_source(n);
            if (!s)
                return 0;
            nvc_m(n, OBJ, ci->src, s);
        }
    } else {
        nvc_m(n, OBJ, ci->surf, nvc_object_get(n, nvc_surf2d_class(n), 0));
    }
    if ((want & W_CLIP) && ci->clip)
        nvc_m(n, OBJ, ci->clip, nvc_object_get(n, 0x19, 0));
    if ((want & W_PAT) && ci->pat)
        nvc_m(n, OBJ, ci->pat, nvc_object_get(n, ci->nv1 ? 0x18 : 0x44, 0));
    if ((want & W_ROP) && ci->rop)
        nvc_m(n, OBJ, ci->rop, nvc_object_get(n, 0x43, 0));
    if ((want & W_BETA) && ci->beta)
        nvc_m(n, OBJ, ci->beta, nvc_object_get(n, 0x12, 0));
    if ((want & W_BETA4) && ci->beta4)
        nvc_m(n, OBJ, ci->beta4, nvc_object_get(n, 0x72, 0));
    if ((want & W_KEY) && ci->key)
        nvc_m(n, OBJ, ci->key, nvc_object_get(n, ci->nv1 ? 0x17 : 0x57, 0));
    return h;
}

/* Sets up the inputs an operation needs and returns them as a W_ mask. */
static unsigned
op_inputs(nvc *n, nvc_pipe *p, const cls_info *ci, u32 sfmt, u32 op, u32 rop)
{
    unsigned want = 0;
    p->op         = op;
    if (op == 1) {
        ctx_rop(n, p, rop);
        ctx_pattern(n, p, ci->nv1 ? 0x18 : 0x44, sfmt, 0xFF0000FFu, 0xFFFF0000u);
        want |= W_ROP | W_PAT;
    } else if (op == 2) {
        ctx_beta(n, p, 0x40000000u); /* 0.5: factor bits 30:23 = 80h */
        want |= W_BETA;
    } else if (op >= 4) {
        ctx_beta4(n, p, 0x80C04020u);
        want |= W_BETA4;
    }
    return want;
}

/* The bind cases of the matrix (suite mxbind): a class's own case drawn under operation 1 with a pattern, a ROP and,
   where the class takes one, a clip bound; under 2 with a beta; under 4 with a BETA4; or under 3 with a colour key.
   Each input goes in by the class's own context method (the class tables of nvidia-nv15-2d.md; NV4's RMs write
   word A for the binds PGRAPH answers with ILLEGAL there). bind_op 0 is the case's plain copy. */
static u32 bind_op;
static int bind_key;

static unsigned
bind_inputs(nvc *n, nvc_pipe *p, const cls_info *ci, nvc_target *t)
{
    unsigned want;
    if (!bind_op) {
        p->op = copy_op(ci);
        return 0;
    }
    want = op_inputs(n, p, ci, t->fmt, bind_op, 0x5A);
    if (bind_op == 1 && ci->clip) {
        ctx_clip(n, p, 5, 4, 19, 17);
        want |= W_CLIP;
    }
    if (bind_key && ci->key) {
        ctx_key(n, p, 0x57, 0xFFFF0000u);
        want |= W_KEY;
    }
    if (bind_op == 2) {
        t->tolerance = 3;
        t->note      = "BLEND_AND rounding is not documented";
    } else if (bind_op >= 4) {
        t->tolerance = 2;
        t->note      = "BETA4 rounding is not documented";
    }
    return want;
}

static u32
bind_sent_op(const cls_info *ci)
{
    return bind_op ? bind_op : copy_op(ci);
}

/* COLOR_CONVERSION as the image classes send it: 1 (TRUNCATE), or 0 (DITHER) for the matrix's dither cases, which
   draw colours every target format holds exactly, so dithering and truncating agree (no source gives the dither). */
static u32 conversion = 1;

static const char *
conv_suffix(void)
{
    return conversion ? "" : "-dither";
}

static const char *
bind_suffix(void)
{
    if (!bind_op)
        return copy_and ? "-op0" : "";
    if (bind_key)
        return "-binds-key";
    return bind_op == 1 ? "-binds-op1" : bind_op == 2 ? "-binds-op2"
                                                      : "-binds-op4";
}

/* ---- solid shapes ---- */

static const u32 solid_color[5]    = { 0, 0x07E0, 0x001F, 0x00FFFF00, 0xABCD1234u }; /* 4: X16Y16, NV1-style only */
static const u32 solid_kind[4]     = { 0, NVC_K_X16R5G6B5, NVC_K_X17R5G5B5, NVC_K_X8R8G8B8 };
static const u32 nv1_solid_kind[5] = { 0, NVC_K_X24Y8, NVC_K_X17R5G5B5, NVC_K_X8R8G8B8, NVC_K_X16Y16 };

static u32
solid_argb(const cls_info *ci, u32 cf, u32 color)
{
    return nvc_color_argb(ci->nv1 ? nv1_solid_kind[cf] : solid_kind[cf], color);
}

/* Y8, Y16 and Y32 surfaces take the color word's low bits unchanged (drivers clear depth buffers with Y32 fills). */
static void
ref_solid_rect(nvc_target *t, const nvc_pipe *p, int x, int y, int w, int h, u32 argb, u32 color)
{
    int i, j;
    if (t->fmt == NVC_S_Y8 || t->fmt == NVC_S_Y16 || t->fmt == NVC_S_Y32) {
        for (j = y; j < y + h; j++)
            for (i = x; i < x + w; i++)
                nvc_ref_raw(t, i, j, color);
        return;
    }
    nvc_ref_rect(t, p, x, y, w, h, argb);
}

static void
case_rect(nvc *n, u32 cls, u32 sfmt, u32 cf, u32 op, u32 rop, int clip)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    unsigned          want;
    u32               color = cls == 0x1E && cf == 1 ? 0x0000005Au : solid_color[cf];
    nvc_case_begin(n, "%02X-rect-s%X-c%u-op%u-r%02X%s", cls, sfmt, cf, op, rop, clip ? "-clip" : "");
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want = op_inputs(n, &p, ci, sfmt, op, rop);
    if (clip) {
        ctx_clip(n, &p, 8, 9, 10, 7);
        want |= W_CLIP;
    }
    if (op == 2) {
        t.tolerance = 3;
        t.note      = "BLEND_AND rounding is not documented";
    } else if (op >= 4) {
        t.tolerance = 2;
        t.note      = "BETA4 rounding is not documented";
    }
    /* The reference gives an X8R8G8B8 colour alpha FFh; no driver shows what A8R8G8B8 keeps. */
    if (sfmt == NVC_S_A8R8G8B8 && cf == 3)
        nvc_target_skip_top_byte(&t);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, op);
    nvc_m(n, OBJ, 0x300, cf);
    nvc_m(n, OBJ, 0x304, color);
    nvc_m(n, OBJ, 0x400, 5u << 16 | 4);
    nvc_m(n, OBJ, 0x404, 18u << 16 | 20);
    nvc_sync(n, OBJ, "rect");
    ref_solid_rect(&t, &p, 4, 5, 20, 18, solid_argb(ci, cf, color), color);
    nvc_case_end(n, &t);
}

static void
suite_rect(nvc *n, u32 cls, int phase)
{
    static const u32 rops[] = { 0xF0, 0x5A, 0x66, 0xCA, 0x88 };
    const cls_info  *ci     = info(cls);
    u32              sf, cf, op, i;
    static const u32 sfs[]  = { NVC_S_R5G6B5, NVC_S_X8R8G8B8 };
    u32              max_op = ci->nv1 ? 2 : 5, max_cf = 3;
    int              cls_phase = ci->nv1 ? nv1_phase(n) : 0;
    for (i = 0; i < 2; i++) {
        sf = ci->nv1 && sfs[i] == NVC_S_R5G6B5 ? NVC_S_X1R5G5B5 : sfs[i];
        for (cf = 1; cf <= max_cf; cf++)
            for (op = 0; op <= max_op; op++) {
                /* NVIDIA's drivers use operations 0, 1 and 3 on solid shapes. */
                int case_phase = cls_phase || op == 2 || op >= 4;
                if (case_phase != phase)
                    continue;
                if (op == 1) {
                    if (cf == 3)
                        for (u32 r = 0; r < sizeof(rops) / sizeof(rops[0]); r++)
                            case_rect(n, cls, sf, cf, op, rops[r], 0);
                    else
                        case_rect(n, cls, sf, cf, op, 0x5A, 0);
                } else {
                    case_rect(n, cls, sf, cf, op, 0xCC, 0);
                }
            }
    }
    if (phase == cls_phase) {
        case_rect(n, cls, NVC_S_X8R8G8B8, 3, copy_op(ci), 0xCC, 1);
        case_rect(n, cls, NVC_S_Y8, 3, copy_op(ci), 0xCC, 0);
        if (!ci->nv1) /* the NV1-style classes' loop above has it */
            case_rect(n, cls, NVC_S_X1R5G5B5, 2, 3, 0xCC, 0);
    }
    /* Surfaces NVIDIA's drivers never draw solids onto: X1A7R8G8B8 (08h, 09h) and A8R8G8B8. */
    if (phase == 1 && !ci->nv1) {
        case_rect(n, cls, 8, 3, 3, 0xCC, 0);
        case_rect(n, cls, 9, 3, 3, 0xCC, 0);
        case_rect(n, cls, NVC_S_A8R8G8B8, 3, 3, 0xCC, 0);
    }
}

/* Lines: x-major and y-major segments of odd length (no ties), both directions, 16- and 32-bit forms, polylines. */
static const int line_xy[][4] = {
    { 2,  3,  21, 10 },
    { 5,  2,  9,  25 },
    { 28, 28, 9,  21 },
    { 30, 4,  23, 27 }
};

static void
case_line(nvc *n, u32 cls, u32 sfmt, int form)
{
    static const char *const names[] = { "xy", "line32", "polyline", "polyline32", "cpolyline" };
    const cls_info          *ci      = info(cls);
    static nvc_target        t;
    nvc_pipe                 p;
    u32                      color = 0x00FF00FFu, argb = 0xFFFF00FFu, i;
    unsigned                 want;
    nvc_case_begin(n, "%02X-line-%s-s%X%s", cls, names[form], sfmt, bind_suffix());
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want = bind_inputs(n, &p, ci, &t);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, bind_sent_op(ci));
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, color);
    switch (form) {
        case 0:
            for (i = 0; i < 4; i++) {
                nvc_m(n, OBJ, 0x400 + 8 * i, (u32) line_xy[i][1] << 16 | (u32) line_xy[i][0]);
                nvc_m(n, OBJ, 0x404 + 8 * i, (u32) line_xy[i][3] << 16 | (u32) line_xy[i][2]);
                nvc_ref_line(&t, &p, line_xy[i][0], line_xy[i][1], line_xy[i][2], line_xy[i][3], argb);
            }
            break;
        case 1:
            for (i = 0; i < 4; i++) {
                nvc_m(n, OBJ, 0x480 + 16 * i, (u32) line_xy[i][0]);
                nvc_m(n, OBJ, 0x484 + 16 * i, (u32) line_xy[i][1]);
                nvc_m(n, OBJ, 0x488 + 16 * i, (u32) line_xy[i][2]);
                nvc_m(n, OBJ, 0x48C + 16 * i, (u32) line_xy[i][3]);
                nvc_ref_line(&t, &p, line_xy[i][0], line_xy[i][1], line_xy[i][2], line_xy[i][3], argb);
            }
            break;
        default:
            {
                /* A first segment, then a polyline continuing from its second endpoint. */
                static const int poly[][2] = {
                    { 21, 10 },
                    { 3,  29 },
                    { 26, 27 }
                };
                nvc_m(n, OBJ, 0x400, 3u << 16 | 2);
                nvc_m(n, OBJ, 0x404, 10u << 16 | 21);
                nvc_ref_line(&t, &p, 2, 3, 21, 10, argb);
                for (i = 1; i < 3; i++) {
                    u32 c = color, ca = argb;
                    if (form == 4) {
                        c  = i == 1 ? 0x0000FFFFu : 0x00FFFF00u;
                        ca = 0xFF000000u | c;
                        nvc_m(n, OBJ, 0x600 + 8 * (i - 1), c);
                        nvc_m(n, OBJ, 0x604 + 8 * (i - 1), (u32) poly[i][1] << 16 | (u32) poly[i][0]);
                    } else if (form == 3) {
                        nvc_m(n, OBJ, 0x580 + 8 * (i - 1), (u32) poly[i][0]);
                        nvc_m(n, OBJ, 0x584 + 8 * (i - 1), (u32) poly[i][1]);
                    } else {
                        nvc_m(n, OBJ, 0x500 + 4 * (i - 1), (u32) poly[i][1] << 16 | (u32) poly[i][0]);
                    }
                    nvc_ref_line(&t, &p, poly[i - 1][0], poly[i - 1][1], poly[i][0], poly[i][1], ca);
                }
                break;
            }
    }
    nvc_sync(n, OBJ, "lines");
    nvc_case_end(n, &t);
}

static void
suite_line(nvc *n, u32 cls, int phase)
{
    const cls_info *ci        = info(cls);
    int             cls_phase = ci->nv1 ? nv1_phase(n) : 0;
    u32             sf        = ci->nv1 ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5;
    int             form;
    for (form = 0; form < 5; form++) {
        /* Colored polylines are not sent by NVIDIA's drivers. */
        int case_phase = cls_phase || form == 4;
        if (case_phase != phase)
            continue;
        case_line(n, cls, sf, form);
        if (form == 0)
            case_line(n, cls, NVC_S_X8R8G8B8, form);
    }
}

static const int tri_a[6] = { 4, 3, 27, 9, 10, 28 };
static const int tri_b[6] = { 27, 9, 29, 29, 10, 28 };

static void
case_triangle(nvc *n, u32 cls, u32 sfmt, int form)
{
    static const char *const names[] = { "xy", "mesh", "tri32", "mesh32", "ctri", "cmesh" };
    const cls_info          *ci      = info(cls);
    static nvc_target        t;
    nvc_pipe                 p;
    u32                      color = 0x0000FF00u, argb = 0xFF00FF00u, c2 = 0x000000FFu, i;
    unsigned                 want;
    nvc_case_begin(n, "%02X-tri-%s-s%X%s", cls, names[form], sfmt, bind_suffix());
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want = bind_inputs(n, &p, ci, &t);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, bind_sent_op(ci));
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, color);
    switch (form) {
        case 0:
        case 1:
            for (i = 0; i < 3; i++)
                nvc_m(n, OBJ, 0x310 + 4 * i, (u32) tri_a[2 * i + 1] << 16 | (u32) tri_a[2 * i]);
            nvc_ref_triangle(&t, &p, tri_a, argb);
            if (form == 1) {
                /* The mesh vertex replaces the oldest: (27,9) (10,28) (29,29). */
                nvc_m(n, OBJ, 0x400, 29u << 16 | 29);
                nvc_ref_triangle(&t, &p, tri_b, argb);
            }
            break;
        case 2:
        case 3:
            for (i = 0; i < 6; i++)
                nvc_m(n, OBJ, 0x320 + 4 * i, (u32) tri_a[i]);
            nvc_ref_triangle(&t, &p, tri_a, argb);
            if (form == 3) {
                nvc_m(n, OBJ, 0x480, 29);
                nvc_m(n, OBJ, 0x484, 29);
                nvc_ref_triangle(&t, &p, tri_b, argb);
            }
            break;
        case 4:
            nvc_m(n, OBJ, 0x500, c2);
            for (i = 0; i < 3; i++)
                nvc_m(n, OBJ, 0x504 + 4 * i, (u32) tri_a[2 * i + 1] << 16 | (u32) tri_a[2 * i]);
            nvc_ref_triangle(&t, &p, tri_a, 0xFF000000u | c2);
            break;
        default:
            nvc_m(n, OBJ, 0x310, (u32) tri_a[1] << 16 | (u32) tri_a[0]);
            nvc_m(n, OBJ, 0x314, (u32) tri_a[3] << 16 | (u32) tri_a[2]);
            nvc_m(n, OBJ, 0x318, (u32) tri_a[5] << 16 | (u32) tri_a[4]);
            nvc_ref_triangle(&t, &p, tri_a, argb);
            nvc_m(n, OBJ, 0x580, c2);
            nvc_m(n, OBJ, 0x584, 29u << 16 | 29);
            nvc_ref_triangle(&t, &p, tri_b, 0xFF000000u | c2);
            break;
    }
    nvc_sync(n, OBJ, "triangles");
    nvc_case_end(n, &t);
}

static void
suite_triangle(nvc *n, u32 cls, int phase)
{
    const cls_info *ci        = info(cls);
    int             cls_phase = ci->nv1 ? nv1_phase(n) : 0;
    u32             sf        = ci->nv1 ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5;
    int             form;
    for (form = 0; form < 6; form++) {
        /* NVIDIA's drivers send the 16-bit single and mesh forms only. */
        int case_phase = cls_phase || form >= 2;
        if (case_phase == phase)
            case_triangle(n, cls, sf, form);
    }
    if (phase == cls_phase)
        case_triangle(n, cls, NVC_S_X8R8G8B8, 0);
}

/* ---- blits ---- */

static void
case_blit(nvc *n, u32 cls, u32 sfmt, u32 op, u32 rop, int key)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    unsigned          want;
    static u32        src[32 * 32];
    int               x, y;
    nvc_case_begin(n, "%02X-blit-s%X-op%u-r%02X%s", cls, sfmt, op, rop, key ? "-key" : "");
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    /* An A8R8G8B8 surface's every fifth pixel has alpha 0, for SRCCOPY_AND. */
    if (sfmt == NVC_S_A8R8G8B8)
        for (y = 0; y < 32; y++)
            for (x = 0; x < 32; x++)
                if ((x + y) % 5 == 0)
                    nvc_target_set(n, &t, (u32) x, (u32) y, t.ref[y * 32 + x] & 0x00FFFFFFu);
    nvc_copy(src, t.ref, sizeof(src));
    nvc_pipe_init(&p);
    want = op_inputs(n, &p, ci, sfmt, op, rop);
    if (key) {
        /* Key on the pattern's second color: those source pixels leave the destination alone. */
        ctx_key(n, &p, ci->nv1 ? 0x17 : 0x57, nvc_decode(sfmt, src[0 * 32 + 4]) | 0xFF000000u);
        want |= W_KEY;
    }
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, op);
    nvc_m(n, OBJ, 0x300, 2u << 16 | 1);   /* source (1,2) */
    nvc_m(n, OBJ, 0x304, 14u << 16 | 15); /* destination (15,14) */
    nvc_m(n, OBJ, 0x308, 15u << 16 | 13); /* 13x15 */
    nvc_sync(n, OBJ, "blit");
    for (y = 0; y < 15; y++)
        for (x = 0; x < 13; x++)
            nvc_ref_plot(&t, &p, 15 + x, 14 + y, nvc_decode(sfmt, src[(2 + y) * 32 + 1 + x]));
    nvc_case_end(n, &t);
}

static void
suite_blit(nvc *n, u32 cls, int phase)
{
    const cls_info *ci        = info(cls);
    int             cls_phase = ci->nv1 ? nv1_phase(n) : 0;
    u32             sf16      = ci->nv1 ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5;
    if (phase == cls_phase) {
        case_blit(n, cls, sf16, copy_op(ci), 0xCC, 0);
        case_blit(n, cls, NVC_S_X8R8G8B8, copy_op(ci), 0xCC, 0);
        case_blit(n, cls, NVC_S_Y8, copy_op(ci), 0xCC, 0);
        case_blit(n, cls, sf16, 1, 0x66, 0);
        case_blit(n, cls, NVC_S_X8R8G8B8, 1, 0x5A, 0);
        case_blit(n, cls, sf16, copy_op(ci), 0xCC, 1);
        if (!ci->nv1) /* the NV1-style classes' copy above is this */
            case_blit(n, cls, NVC_S_X8R8G8B8, 0, 0xCC, 0);
    }
    if (phase == 1) {
        case_blit(n, cls, sf16, 2, 0xCC, 0);
        if (!ci->nv1) {
            case_blit(n, cls, sf16, 4, 0xCC, 0);
            case_blit(n, cls, NVC_S_X8R8G8B8, 5, 0xCC, 0);
        }
    }
}

/* ---- images from the CPU ---- */

static const u32 image_colors[8] = { 0xFF000000u, 0xFFFFFFFFu, 0xFFFF0000u, 0xFF00FF00u,
                                     0xFF0000FFu, 0xFFFFFF00u, 0xFF00FFFFu, 0xFFFF00FFu };

/* Pixel (x, y) of the test image; every fifth pixel has alpha 0 for SRCCOPY_AND. */
static u32
image_argb(int x, int y)
{
    u32 c = image_colors[(x + 3 * y) & 7];
    if ((x + y) % 5 == 0)
        c &= 0x00FFFFFFu;
    return c;
}

/* IFC color formats 1-5: R5G6B5, A1R5G5B5, X1R5G5B5, A8R8G8B8, X8R8G8B8. Class 21h value 1 is Y8. */
static const u32 ifc_kind[6] = { 0, NVC_K_R5G6B5, NVC_K_A1R5G5B5, NVC_K_X1R5G5B5, NVC_K_A8R8G8B8, NVC_K_X8R8G8B8 };

static u32
ifc_bits(u32 cls, u32 cf)
{
    if (cls == 0x21 && cf == 1)
        return 8;
    return cf >= 4 ? 32 : 16;
}

static u32
pack_pixel(u32 kind, u32 argb)
{
    u32 r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF, a = argb >> 24;
    switch (kind) {
        case NVC_K_R5G6B5:
            return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
        case NVC_K_A1R5G5B5:
            return (a ? 0x8000u : 0) | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case NVC_K_X1R5G5B5:
            return (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case NVC_K_Y8:
            return b;
        default:
            return argb;
    }
}

/* Packs a w x h image into words (16-bit pixels two per word, low half first; Y8 four per word) and returns the
   word count. Each pixel's A8R8G8B8 value as the class sees it goes to `seen`. */
static u32
build_image(u32 *words, u32 *seen, int w, int h, u32 kind, u32 bits)
{
    u32 count = 0, acc = 0, filled = 0;
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u32 raw         = pack_pixel(kind, image_argb(x, y));
            seen[y * w + x] = kind == NVC_K_Y8 ? nvc_color_argb(NVC_K_Y8, raw) : nvc_color_argb(kind, raw);
            acc |= (bits == 32 ? raw : raw & ((1u << bits) - 1)) << filled;
            filled += bits;
            if (filled == 32) {
                words[count++] = acc;
                acc = filled = 0;
            }
        }
    if (filled)
        words[count++] = acc;
    return count;
}

static void
case_ifc(nvc *n, u32 cls, u32 sfmt, u32 cf, u32 op, u32 rop, int key)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    unsigned          want;
    static u32        words[256], seen[16 * 8];
    u32               count, bits = ifc_bits(cls, cf), kind = (cls == 0x21 && cf == 1) ? NVC_K_Y8 : ifc_kind[cf];
    int               w_in = 12, h_in = 6, w_out = 11, x, y;
    nvc_case_begin(n, "%02X-ifc-s%X-c%u-op%u%s%s", cls, sfmt, cf, op, key ? "-key" : "", conv_suffix());
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want  = op_inputs(n, &p, ci, sfmt, op, rop);
    count = build_image(words, seen, w_in, h_in, kind, bits);
    if (key) {
        ctx_key(n, &p, ci->nv1 ? 0x17 : 0x57, 0xFFFF0000u);
        want |= W_KEY;
    }
    if (op >= 4) {
        t.tolerance = 2;
        t.note      = "BETA4 rounding is not documented";
    } else if (op == 2) {
        t.tolerance = 3;
        t.note      = "BLEND_AND rounding is not documented";
    }
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    if (cls == 0x65 || cls == 0x8A)
        nvc_m(n, OBJ, 0x2F8, conversion);
    nvc_m(n, OBJ, 0x2FC, op);
    nvc_m(n, OBJ, 0x300, cf);
    nvc_m(n, OBJ, 0x304, 7u << 16 | 3);
    nvc_m(n, OBJ, 0x308, (u32) h_in << 16 | (u32) w_out);
    nvc_m(n, OBJ, 0x30C, (u32) h_in << 16 | (u32) w_in);
    if (cls == 0x8A) {
        u32 i;
        if (count & 1)
            words[count++] = 0;
        for (i = 0; i < count; i += 2) {
            nvc_m(n, OBJ, 0x400 + 8 * ((i / 2) % 896), words[i]);
            nvc_m(n, OBJ, 0x404 + 8 * ((i / 2) % 896), words[i + 1]);
        }
    } else {
        u32 i, span = cls == 0x21 ? 32 : 1792;
        for (i = 0; i < count; i++)
            nvc_m(n, OBJ, 0x400 + 4 * (i % span), words[i]);
    }
    nvc_sync(n, OBJ, "image");
    for (y = 0; y < h_in; y++)
        for (x = 0; x < w_out; x++)
            nvc_ref_plot(&t, &p, 3 + x, 7 + y, seen[y * w_in + x]);
    nvc_case_end(n, &t);
}

/* Four Y8 pixels per X8R8G8B8 word on a Y8 surface (what Detonator 30.82 sends for its 8-bit desktop). */
static void
case_ifc_y8(nvc *n, u32 cls)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    u32               i, x, y;
    nvc_case_begin(n, "%02X-ifc-y8-packed", cls);
    nvc_target_init(n, &t, NVC_S_Y8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
    nvc_m(n, OBJ, 0x300, 5);
    nvc_m(n, OBJ, 0x304, 4u << 16 | 4);
    nvc_m(n, OBJ, 0x308, 4u << 16 | 16);
    nvc_m(n, OBJ, 0x30C, 4u << 16 | 16);
    for (i = 0; i < 16; i++) {
        u32 word = 0;
        for (x = 0; x < 4; x++)
            word |= ((i * 4 + x) * 13 & 0xFF) << (8 * x);
        nvc_m(n, OBJ, 0x400 + 4 * i, word);
    }
    nvc_sync(n, OBJ, "image");
    for (y = 0; y < 4; y++)
        for (x = 0; x < 16; x++)
            nvc_ref_raw(&t, 4 + (int) x, 4 + (int) y, ((y * 16 + x) * 13) & 0xFF);
    nvc_case_end(n, &t);
}

static void
suite_ifc(nvc *n, u32 cls, int phase)
{
    const cls_info *ci        = info(cls);
    int             cls_phase = ci->nv1 ? nv1_phase(n) : 0;
    u32             sf16      = ci->nv1 ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5, cf;
    if (phase == cls_phase) {
        for (cf = 1; cf <= 5; cf++) {
            case_ifc(n, cls, sf16, cf, copy_op(ci), 0xCC, 0);
            case_ifc(n, cls, NVC_S_X8R8G8B8, cf, copy_op(ci), 0xCC, 0);
        }
        if (!ci->nv1) { /* the NV1-style classes' loop above has these */
            case_ifc(n, cls, NVC_S_X8R8G8B8, 4, 0, 0xCC, 0);
            case_ifc(n, cls, sf16, 2, 0, 0xCC, 0);
        }
        case_ifc(n, cls, NVC_S_X8R8G8B8, 5, 1, 0x66, 0);
        case_ifc(n, cls, sf16, 1, copy_op(ci), 0xCC, 1);
        if (!ci->nv1) {
            case_ifc(n, cls, NVC_S_X8R8G8B8, 4, 4, 0xCC, 0);
            case_ifc(n, cls, NVC_S_X8R8G8B8, 4, 5, 0xCC, 0);
            case_ifc(n, cls, NVC_S_A8R8G8B8, 4, 3, 0xCC, 0);
        }
        if (cls == 0x65 || cls == 0x8A)
            case_ifc_y8(n, cls);
    }
    if (phase == 1)
        case_ifc(n, cls, NVC_S_X8R8G8B8, 5, 2, 0xCC, 0);
}

/* Indexed upload: 8-bit indices into a palette in VRAM of colour format `cf` (3E8h, as IFC's): 1 R5G6B5, or 4
   A8R8G8B8, whose every fifth entry has alpha 0. */
static void
case_iifc(nvc *n, u32 cls, u32 sfmt, u32 cf)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    static u32        palette[256];
    u32               kind = ifc_kind[cf], bytes = cf >= 4 ? 4 : 2, lut, i, x, y, word = 0;
    static u8         entries[256 * 4];
    unsigned          want;
    nvc_case_begin(n, "%02X-iifc-s%X%s%s%s", cls, sfmt, cf == 4 ? "-c4" : "", bind_suffix(), conv_suffix());
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want = bind_inputs(n, &p, ci, &t);
    for (i = 0; i < 256; i++) {
        u32 c      = image_colors[i & 7] ^ (i & 0x80 ? 0x00FFFFFFu : 0), b;
        palette[i] = pack_pixel(kind, i % 5 ? c : c & 0x00FFFFFFu);
        for (b = 0; b < bytes; b++)
            entries[i * bytes + b] = (u8) (palette[i] >> (8 * b));
    }
    lut = nvc_vram_alloc(n, 256 * bytes, 256);
    nvc_vram_write(n, lut, entries, 256 * bytes);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    /* 60h's 3E0h is the RM's software method below NV10, which keeps 0 and 1 (refused from NV10) */
    if (cls == 0x64 || (cls == 0x60 && !conversion && n->chip < 0x10))
        nvc_m(n, OBJ, 0x3E0, cls == 0x64 ? conversion : 0);
    nvc_m(n, OBJ, 0x3E4, bind_sent_op(ci));
    nvc_m(n, OBJ, 0x3E8, cf);
    nvc_m(n, OBJ, 0x3EC, 0);
    nvc_m(n, OBJ, 0x3F0, lut);
    nvc_m(n, OBJ, 0x3F4, 6u << 16 | 5);
    nvc_m(n, OBJ, 0x3F8, 5u << 16 | 16);
    nvc_m(n, OBJ, 0x3FC, 5u << 16 | 16);
    for (y = 0; y < 5; y++)
        for (x = 0; x < 16; x++) {
            u32 index = (x * 37 + y * 101) & 0xFF;
            word |= index << (8 * (x & 3));
            if ((x & 3) == 3) {
                nvc_m(n, OBJ, 0x400 + 4 * ((y * 16 + x) / 4), word);
                word = 0;
            }
            nvc_ref_plot(&t, &p, 5 + (int) x, 6 + (int) y, nvc_color_argb(kind, palette[index]));
        }
    nvc_sync(n, OBJ, "indexed image");
    nvc_case_end(n, &t);
}

/* Stretched image from CPU: 2x horizontally, 1x vertically, from an integer 12.4 point. */
static void
case_sifc(nvc *n, u32 cls, u32 sfmt, u32 cf)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    static u32        words[128], seen[8 * 6];
    u32               count, i, kind = ifc_kind[cf];
    int               x, y;
    unsigned          want;
    nvc_case_begin(n, "%02X-sifc-s%X-c%u%s%s", cls, sfmt, cf, bind_suffix(), conv_suffix());
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want  = bind_inputs(n, &p, ci, &t);
    count = build_image(words, seen, 8, 6, kind, cf >= 4 ? 32 : 16);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    if (cls == 0x66)
        nvc_m(n, OBJ, 0x2F8, conversion);
    nvc_m(n, OBJ, 0x2FC, bind_sent_op(ci));
    nvc_m(n, OBJ, 0x300, cf);
    nvc_m(n, OBJ, 0x304, 6u << 16 | 8);
    nvc_m(n, OBJ, 0x308, 0x00200000u);
    nvc_m(n, OBJ, 0x30C, 0x00100000u);
    nvc_m(n, OBJ, 0x310, 0);
    nvc_m(n, OBJ, 0x314, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x318, (5u << 4) << 16 | (3u << 4));
    for (i = 0; i < count; i++)
        nvc_m(n, OBJ, 0x400 + 4 * i, words[i]);
    nvc_sync(n, OBJ, "stretched image");
    for (y = 0; y < 6; y++)
        for (x = 0; x < 8; x++) {
            nvc_ref_plot(&t, &p, 3 + 2 * x, 5 + y, seen[y * 8 + x]);
            nvc_ref_plot(&t, &p, 4 + 2 * x, 5 + y, seen[y * 8 + x]);
        }
    nvc_case_end(n, &t);
}

/* Scaled image from memory: SIFM format values and the kinds they read. */
static const u32 sifm_kind[10] = { 0, NVC_K_A1R5G5B5, NVC_K_X1R5G5B5, NVC_K_A8R8G8B8, NVC_K_X8R8G8B8, 0, 0,
                                   NVC_K_R5G6B5, NVC_K_Y8, 0 };

static void
case_sifm(nvc *n, u32 cls, u32 sfmt, u32 cf, int scale, int from_sys)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    u32               kind = sifm_kind[cf], bpp = (cf == 3 || cf == 4) ? 4 : cf == 8 ? 1
                                                                                     : 2;
    u32               pitch = 64, img, x, y;
    u8                image[64 * 16];
    unsigned          want;
    nvc_case_begin(n, "%02X-sifm-s%X-c%u-x%d%s%s%s", cls, sfmt, cf, scale, from_sys ? "-sys" : "", bind_suffix(),
                   conv_suffix());
    if (from_sys && !n->sys.size) {
        nvc_case_skip(n, "no system memory DMA object");
        return;
    }
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want = bind_inputs(n, &p, ci, &t);
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            u32 raw = pack_pixel(kind, image_argb((int) x, (int) y)), b;
            for (b = 0; b < bpp; b++)
                image[y * pitch + x * bpp + b] = (u8) (raw >> (8 * b));
        }
    if (from_sys) {
        img = nvc_sys_alloc(n, sizeof(image), 256);
        nvc_sys_write(n, img, image, sizeof(image));
    } else {
        img = nvc_vram_alloc(n, sizeof(image), 256);
        nvc_vram_write(n, img, image, sizeof(image));
    }
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x184, from_sys ? n->sys.handle : n->vram.handle);
    if (cls == 0x63 || cls == 0x89)
        nvc_m(n, OBJ, 0x2FC, conversion);
    nvc_m(n, OBJ, 0x300, cf);
    nvc_m(n, OBJ, 0x304, bind_sent_op(ci));
    nvc_m(n, OBJ, 0x308, 0);
    nvc_m(n, OBJ, 0x30C, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x310, 4u << 16 | 2);
    nvc_m(n, OBJ, 0x314, 8u << 16 | (16u / (u32) scale));
    nvc_m(n, OBJ, 0x318, 0x00100000u * (u32) scale);
    nvc_m(n, OBJ, 0x31C, 0x00100000u * (u32) scale);
    nvc_m(n, OBJ, 0x400, 16u << 16 | 16);
    /* Point sampling, CORNER. 37h takes the pitch alone: any other bit is a data error, on which 71.84's RM stops
       the channel. At whole steps the origin picks the same pixels. */
    nvc_m(n, OBJ, 0x404, cls == 0x37 ? pitch : 0u << 24 | 2u << 16 | pitch);
    nvc_m(n, OBJ, 0x408, img);
    nvc_m(n, OBJ, 0x40C, 0);
    nvc_sync(n, OBJ, "scaled image");
    for (y = 0; y < 8; y++)
        for (x = 0; x < 16u / (u32) scale; x++) {
            u32 sx = x * (u32) scale, sy = y * (u32) scale;
            nvc_ref_plot(&t, &p, 2 + (int) x, 4 + (int) y, nvc_color_argb(kind, pack_pixel(kind, image_argb((int) sx, (int) sy))));
        }
    nvc_case_end(n, &t);
}

/* ---- GDI ---- */

/* Pixel `x` of a bitmap word in bit order `order` (304h): 2 LE, bit 0 first; 1 CGA6, each byte's bit 7 first
   (envytools' pgraph_expand_mono), the order of Windows' glyphs. */
static u32
gdi_bit(u32 word, u32 x, u32 order)
{
    return (word >> (order == 1 ? x ^ 7 : x)) & 1;
}

/* A glyph of a 4Ah font: `code`, `w` x `h` with `w` a multiple of 8 as the drivers round it, drawn at (x, y). */
typedef struct text_glyph {
    u16 code;
    u8  w, h;
    int x, y;
} text_glyph;

/* Whether pixel (x, y) of glyph `code` is set. */
static int
text_bit(u32 code, u32 x, u32 y)
{
    return (x * 3 + y * 5 + code * 2) % 7 < 3;
}

/* The font of 4Ah groups F and G: glyph `code` at `font` + (code << `shift`) in the DMA object at 184h (FONT bits
   31:28, envytools' MthdFont: glyphs of 2^n bytes, n 3-9), a word of its width | height << 16, then its rows of width
   bits end to end in bit order `order` (1 CGA6, each byte's bit 7 first; 2 LE, bit 0 first). That is the font the NT4
   3.41 and Windows 2000 3.75 display drivers' NV4_DrawFastGlyphs writes and draws with FONT_F (shift 7, the width
   rounded up to 8, GDI's glyph bits after the word). Writes the glyphs and plots their set bits in `argb` inside the
   object clip [clip[0], clip[2]) x [clip[1], clip[3]). */
static void
text_font(nvc *n, nvc_target *t, const nvc_pipe *p, u32 font, u32 shift, const text_glyph *glyphs,
          u32 count, u32 order, const int clip[4], u32 argb)
{
    u8  slot[128];
    u32 g, x, y, k;
    for (g = 0; g < count; g++) {
        const text_glyph *gl = &glyphs[g];
        nvc_fill(slot, 0, sizeof(slot));
        slot[0] = gl->w;
        slot[2] = gl->h;
        for (y = 0; y < gl->h; y++)
            for (x = 0; x < gl->w; x++) {
                int px = gl->x + (int) x, py = gl->y + (int) y;
                if (!text_bit(gl->code, x, y))
                    continue;
                k = y * gl->w + x;
                slot[4 + k / 8] |= (u8) (order == 1 ? 0x80u >> (k % 8) : 1u << (k % 8));
                if (px >= clip[0] && py >= clip[1] && px < clip[2] && py < clip[3])
                    nvc_ref_plot(t, p, px, py, argb);
            }
        nvc_vram_write(n, font + ((u32) gl->code << shift), slot, 4 + (gl->w * gl->h + 31u) / 32 * 4);
    }
}

/* `fmt` is FORMAT (300h): 3 X8R8G8B8, or 2 X17R5G5B5, in which 4Bh's COLOR0 is widened to 8-bit components
   (envytools' nv04_pgraph_set_bitmap_color_0_nv01) and must still draw as sent. `order` is the bitmap order. */
static void
case_gdi(nvc *n, u32 cls, u32 sfmt, int group, u32 fmt, u32 order)
{
    static const char *const names[] = { "A", "B", "C", "D", "E", "F", "G" };
    const cls_info          *ci      = info(cls);
    int                      nv3     = cls == 0x4B;
    static nvc_target        t;
    nvc_pipe                 p;
    u32                      c1 = fmt == 2 ? 0x7C00u : 0x00FF0000u, c0 = fmt == 2 ? 0x001Fu : 0x000000FFu;
    u32                      a1 = 0xFFFF0000u, a0 = 0xFF0000FFu, i, x, y, font = 0;
    static const u32         bitmap[6] = { 0x0F0F00FFu, 0x80000001u, 0x12345678u, 0xFFFF0000u, 0x55AA55AAu, 0x01020408u };
    /* Text: F's 128-byte glyphs (shift 7, as the drivers send) with 8-bit indices, one at a negative X, and G's
       256-byte glyphs with a 16-bit index, one at a negative Y; the clip cuts glyphs at every edge. */
    static const text_glyph text_f[4] = {
        { 0x41, 8,  6, 3,  2  },
        { 0xC3, 16, 5, 14, 4  },
        { 0x07, 24, 4, 30, 27 },
        { 0x41, 8,  6, -4, 12 }
    };
    static const text_glyph text_g[3] = {
        { 0x101, 16, 6, 5,  8  },
        { 0x41,  8,  6, 30, 3  },
        { 0x2A,  24, 5, 20, -2 }
    };
    static const int text_clip[4] = { 2, 1, 44, 30 };
    unsigned         want;
    nvc_case_begin(n, "%02X-gdi-%s-s%X%s%s%s", cls, names[group], sfmt, fmt == 2 ? "-f2" : "", order == 1 ? "-cga6" : "",
                   bind_suffix());
    nvc_target_init(n, &t, sfmt, 48, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    want = bind_inputs(n, &p, ci, &t);
    if (group >= 5) {
        font = nvc_vram_alloc(n, group == 5 ? 0x100u << 7 : 0x102u << 8, 4096);
        text_font(n, &t, &p, font, group == 5 ? 7 : 8, group == 5 ? text_f : text_g, group == 5 ? 4 : 3, order,
                  text_clip, a1);
    }
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, want)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, bind_sent_op(ci));
    nvc_m(n, OBJ, 0x300, fmt);
    nvc_m(n, OBJ, 0x304, order);
    switch (group) {
        case 0: /* unclipped rectangles: point Y low, X high; size H low, W high */
            nvc_m(n, OBJ, 0x3FC, c1);
            nvc_m(n, OBJ, 0x400, 3u << 16 | 2);
            nvc_m(n, OBJ, 0x404, 20u << 16 | 9);
            nvc_m(n, OBJ, 0x408, 30u << 16 | 14);
            nvc_m(n, OBJ, 0x40C, 7u << 16 | 15);
            nvc_ref_rect(&t, &p, 3, 2, 20, 9, a1);
            nvc_ref_rect(&t, &p, 30, 14, 7, 15, a1);
            break;
        case 1: /* clipped rectangles: [left, right) x [top, bottom) inside the object clip */
            nvc_m(n, OBJ, nv3 ? 0x7F4 : 0x5F4, 4u << 16 | 6);
            nvc_m(n, OBJ, nv3 ? 0x7F8 : 0x5F8, 26u << 16 | 40);
            nvc_m(n, OBJ, nv3 ? 0x7FC : 0x5FC, c1);
            nvc_m(n, OBJ, nv3 ? 0x800 : 0x600, 0u << 16 | 0);
            nvc_m(n, OBJ, nv3 ? 0x804 : 0x604, 12u << 16 | 20);
            nvc_m(n, OBJ, nv3 ? 0x808 : 0x608, 20u << 16 | 30);
            nvc_m(n, OBJ, nv3 ? 0x80C : 0x60C, 31u << 16 | 47);
            nvc_ref_rect(&t, &p, 6, 4, 14, 8, a1);
            nvc_ref_rect(&t, &p, 30, 20, 10, 6, a1);
            break;
        case 2: /* transparent bitmap, 32 wide so rows fill whole words */
            nvc_m(n, OBJ, nv3 ? 0xBEC : 0x7EC, 0);
            nvc_m(n, OBJ, nv3 ? 0xBF0 : 0x7F0, 32u << 16 | 48);
            nvc_m(n, OBJ, nv3 ? 0xBF4 : 0x7F4, c1);
            nvc_m(n, OBJ, nv3 ? 0xBF8 : 0x7F8, 6u << 16 | 32);
            nvc_m(n, OBJ, nv3 ? 0xBFC : 0x7FC, 5u << 16 | 8);
            for (i = 0; i < 6; i++)
                nvc_m(n, OBJ, (nv3 ? 0xC00 : 0x800) + 4 * i, bitmap[i]);
            for (y = 0; y < 6; y++)
                for (x = 0; x < 32; x++)
                    if (gdi_bit(bitmap[y], x, order))
                        nvc_ref_plot(&t, &p, 8 + (int) x, 5 + (int) y, a1);
            break;
        case 3: /* 4Bh group D: transparent bitmap with separate in and out sizes */
            nvc_m(n, OBJ, 0xFE8, 0);
            nvc_m(n, OBJ, 0xFEC, 32u << 16 | 48);
            nvc_m(n, OBJ, 0xFF0, c1);
            nvc_m(n, OBJ, 0xFF4, 6u << 16 | 32);
            nvc_m(n, OBJ, 0xFF8, 6u << 16 | 20);
            nvc_m(n, OBJ, 0xFFC, 5u << 16 | 8);
            for (i = 0; i < 6; i++)
                nvc_m(n, OBJ, 0x1000 + 4 * i, bitmap[i]);
            for (y = 0; y < 6; y++)
                for (x = 0; x < 20; x++)
                    if (gdi_bit(bitmap[y], x, order))
                        nvc_ref_plot(&t, &p, 8 + (int) x, 5 + (int) y, a1);
            break;
        case 4:
            { /* opaque bitmap, 32 wide in, 24 wide out */
                u32 base = nv3 ? 0x13E4 : 0xBE4;
                nvc_m(n, OBJ, base, 0);
                nvc_m(n, OBJ, base + 4, 32u << 16 | 48);
                nvc_m(n, OBJ, base + 8, c0);
                nvc_m(n, OBJ, base + 12, c1);
                nvc_m(n, OBJ, base + 16, 6u << 16 | 32);
                nvc_m(n, OBJ, base + 20, 6u << 16 | 24);
                nvc_m(n, OBJ, base + 24, 9u << 16 | 10);
                for (i = 0; i < 6; i++)
                    nvc_m(n, OBJ, base + 28 + 4 * i, bitmap[i]);
                for (y = 0; y < 6; y++)
                    for (x = 0; x < 24; x++)
                        nvc_ref_plot(&t, &p, 10 + (int) x, 9 + (int) y, gdi_bit(bitmap[y], x, order) ? a1 : a0);
                break;
            }
        case 5: /* text: index [7:0], X [19:8] and Y [31:20] signed, a word per character */
            nvc_m(n, OBJ, 0x184, n->vram.handle);
            nvc_m(n, OBJ, 0xFF4, (u32) text_clip[1] << 16 | (u32) text_clip[0]);
            nvc_m(n, OBJ, 0xFF8, (u32) text_clip[3] << 16 | (u32) text_clip[2]);
            nvc_m(n, OBJ, 0xFFC, c1);
            nvc_m(n, OBJ, 0xFF0, font | 7u << 28);
            for (i = 0; i < 4; i++)
                nvc_m(n, OBJ, 0x1000 + 4 * i, text_f[i].code | ((u32) text_f[i].x & 0xFFF) << 8 | ((u32) text_f[i].y & 0xFFF) << 20);
            break;
        case 6: /* text: a point (X [15:0], Y [31:16]) and an index [15:0] per character */
            nvc_m(n, OBJ, 0x184, n->vram.handle);
            nvc_m(n, OBJ, 0x17F4, (u32) text_clip[1] << 16 | (u32) text_clip[0]);
            nvc_m(n, OBJ, 0x17F8, (u32) text_clip[3] << 16 | (u32) text_clip[2]);
            nvc_m(n, OBJ, 0x17FC, c1);
            nvc_m(n, OBJ, 0x17F0, font | 8u << 28);
            for (i = 0; i < 3; i++) {
                nvc_m(n, OBJ, 0x1800 + 8 * i, ((u32) text_g[i].y & 0xFFFF) << 16 | ((u32) text_g[i].x & 0xFFFF));
                nvc_m(n, OBJ, 0x1804 + 8 * i, text_g[i].code);
            }
            break;
    }
    nvc_sync(n, OBJ, "gdi");
    nvc_case_end(n, &t);
}

static void
suite_gdi(nvc *n, u32 cls, int phase)
{
    int cls_phase = cls == 0x4B ? nv1_phase(n) : 0, g;
    for (g = 0; g < 7; g++) {
        int case_phase;
        if (cls == 0x4B ? g >= 5 : g == 3)
            continue;
        case_phase = cls_phase || g >= 5; /* the matrix's drivers draw no 4Ah text groups */
        if (case_phase != phase)
            continue;
        case_gdi(n, cls, cls == 0x4B ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5, g, 3, 2);
        if (g == 0)
            case_gdi(n, cls, NVC_S_X8R8G8B8, g, 3, 2);
        if (g == 4 && cls == 0x4B)
            case_gdi(n, cls, NVC_S_X1R5G5B5, g, 2, 2);
        if (g == 2 || g == 4)
            case_gdi(n, cls, cls == 0x4B ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5, g, 3, 1);
    }
}

/* ---- texture from CPU into a swizzled surface ---- */

/* An 8x8 R5G6B5 swizzled texture is read back as 64 texels in Morton order (target 64x1). */
static void
case_tfc(nvc *n, u32 cls, u32 swz)
{
    static nvc_target t;
    u32               h, s, x, y, words[32];
    nvc_case_begin(n, "%02X-tfc-into-%02X%s", cls, swz, conv_suffix());
    nvc_target_init(n, &t, NVC_S_R5G6B5, 64, 1, 0x5555);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x += 2) {
            u32 a                             = pack_pixel(NVC_K_R5G6B5, image_argb((int) x, (int) y));
            u32 b                             = pack_pixel(NVC_K_R5G6B5, image_argb((int) x + 1, (int) y));
            words[(y * 8 + x) / 2]            = a | b << 16;
            t.ref[nvc_morton(x, y, 3, 3)]     = a;
            t.ref[nvc_morton(x + 1, y, 3, 3)] = b;
        }
    s = nvc_object_get(n, swz, 0);
    h = nvc_object_get(n, cls, 0);
    if (!s || !h) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_use(n, AUX, s);
    nvc_m(n, AUX, 0x184, n->vram.handle);
    nvc_m(n, AUX, 0x300, 3u << 24 | 3u << 16 | NVC_S_R5G6B5);
    nvc_m(n, AUX, 0x304, t.offset);
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, s);
    nvc_m(n, OBJ, 0x2FC, conversion);
    nvc_m(n, OBJ, 0x300, 1);
    nvc_m(n, OBJ, 0x304, 0);
    nvc_m(n, OBJ, 0x308, 8u << 16 | 8);
    nvc_m(n, OBJ, 0x30C, 8u << 16 | 0);
    nvc_m(n, OBJ, 0x310, 8u << 16 | 0);
    for (x = 0; x < 32; x += 2) {
        nvc_m(n, OBJ, 0x400 + 8 * (x / 2), words[x]);
        nvc_m(n, OBJ, 0x404 + 8 * (x / 2), words[x + 1]);
    }
    nvc_sync(n, OBJ, "texture upload");
    nvc_case_end(n, &t);
}

/* ---- memory to memory ---- */

static void
case_m2mf(nvc *n, int from_sys)
{
    static nvc_target t;
    u32               h, src, x, y;
    u8                bytes[24 * 12];
    nvc_case_begin(n, "39-m2mf-%s-to-vram", from_sys ? "sys" : "vram");
    if (from_sys && !n->sys.size) {
        nvc_case_skip(n, "no system memory DMA object");
        return;
    }
    nvc_target_init(n, &t, NVC_S_Y8, 32, 16, 0x11);
    for (y = 0; y < 12; y++)
        for (x = 0; x < 24; x++)
            bytes[y * 24 + x] = (u8) (x * 7 + y * 29 + 3);
    if (from_sys) {
        src = nvc_sys_alloc(n, sizeof(bytes), 64);
        nvc_sys_write(n, src, bytes, sizeof(bytes));
    } else {
        src = nvc_vram_alloc(n, sizeof(bytes), 64);
        nvc_vram_write(n, src, bytes, sizeof(bytes));
    }
    h = nvc_object_get(n, 0x39, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, AUX, h);
    nvc_m(n, AUX, 0x184, from_sys ? n->sys.handle : n->vram.handle);
    nvc_m(n, AUX, 0x188, n->vram.handle);
    nvc_m(n, AUX, 0x30C, src);
    nvc_m(n, AUX, 0x310, t.offset + 2 * t.pitch + 3);
    nvc_m(n, AUX, 0x314, 24);
    nvc_m(n, AUX, 0x318, t.pitch);
    nvc_m(n, AUX, 0x31C, 21);
    nvc_m(n, AUX, 0x320, 12);
    nvc_m(n, AUX, 0x324, 0x101);
    nvc_m(n, AUX, 0x328, 0);
    nvc_sync(n, AUX, "copy");
    for (y = 0; y < 12; y++)
        for (x = 0; x < 21; x++)
            nvc_ref_raw(&t, 3 + (int) x, 2 + (int) y, bytes[y * 24 + x]);
    nvc_case_end(n, &t);
}

/* ---- DVD subpicture ---- */

/* YUY2 test image: pixel pairs as V8YB8U8YA8 words. Target is the output buffer, one 32-bit word per pair. */
static u32
yuy2_word(u32 px, u32 y)
{
    u32 y0 = (px * 2 * 9 + y * 17 + 16) & 0xFF, y1 = (px * 2 * 9 + 9 + y * 17 + 16) & 0xFF;
    u32 u = (px * 23 + y * 5 + 64) & 0xFF, v = (px * 11 + y * 31 + 128) & 0xFF;
    return v << 24 | y1 << 16 | u << 8 | y0;
}

/* The model's output pair x of row y (nvidia-nv15-2d.md, model choices; envytools leaves the draw untested): each
   pixel's Y at its step DU from IMAGEIN_POINT 0, its pair's U and V at half the first pixel's, the rows at y × DV,
   each bilinear, rounded half up, columns first. vppPreScale sends such steps: DU when the source is wider than the
   window allows, DV of about ½ to bob one field into a frame. The steps here are 1.0 or ½, the positions in halves. */
static u32
half_lerp(u32 a, u32 b, u32 half)
{
    return half ? (a + b + 1) >> 1 : a;
}

/* Byte `shift` of luma pixel p (chroma 0) or of pair p's U (8) or V (24), at half-unit position p2 / 2, row y2 / 2. */
static u32
yuy2_byte(u32 p, u32 y, u32 shift)
{
    return (yuy2_word(shift ? p : p >> 1, y) >> (shift ? shift : (p & 1) * 16)) & 0xFF;
}

static u32
yuy2_at(u32 p2, u32 y2, u32 shift)
{
    u32 p = p2 >> 1, r = y2 >> 1;
    return half_lerp(half_lerp(yuy2_byte(p, r, shift), yuy2_byte(p + 1, r, shift), p2 & 1),
                     half_lerp(yuy2_byte(p, r + 1, shift), yuy2_byte(p + 1, r + 1, shift), p2 & 1), y2 & 1);
}

static u32
yuy2_scaled(u32 x, u32 y, u32 du, u32 dv)
{
    u32 sx = du / 0x80000, c0 = 2 * x * sx, y2 = y * (dv / 0x80000);
    return yuy2_at(x * sx, y2, 24) << 24 | yuy2_at(c0 + sx, y2, 0) << 16 | yuy2_at(x * sx, y2, 8) << 8 | yuy2_at(c0, y2, 0);
}

/* The RMs give a channel one DVD subpicture object: 71.84 refuses 88h (02010106h) while a 38h lives, 3.68 a second
   38h (status 5). A case of one class frees the other's object first. */
static u32
dvd_object(nvc *n, u32 cls)
{
    nvc_object_free(n, cls == 0x38 ? 0x88 : 0x38);
    return nvc_object_get(n, cls, 0);
}

static void
case_dvd(nvc *n, u32 cls, u32 ovl_format, u32 ovl_alpha, u32 du, u32 dv)
{
    static nvc_target t;
    u32               h, in, ovl, x, y, in_pitch = 64, w = 16, rows = 8;
    nvc_case_begin(n, "%02X-dvd-ovl%u-a%02X-du%05X-dv%05X", cls, ovl_format, ovl_alpha, du, dv);
    nvc_target_init(n, &t, NVC_S_Y32, w / 2, rows, 0x80108010u);
    in  = nvc_vram_alloc(n, in_pitch * rows, 256);
    ovl = nvc_vram_alloc(n, 64 * rows, 256);
    for (y = 0; y < rows; y++) {
        for (x = 0; x < w / 2; x++) {
            u32 word = yuy2_word(x, y);
            nvc_vram_write(n, in + y * in_pitch + 4 * x, &word, 4);
        }
        for (x = 0; x < w; x++) {
            /* A8V8U8Y8 (1) or A4V6YB6A4U6YA6 pairs (2); alpha selects how much overlay shows. */
            u32 word = ovl_format == 2 ? (ovl_alpha ? 0xF000F000u : 0) | 0x0FC00FC0u : ovl_alpha << 24 | 0x80C0E0u;
            nvc_vram_write(n, ovl + y * 64 + 4 * x, &word, 4);
        }
    }
    h = dvd_object(n, cls);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x188, n->vram.handle);
    nvc_m(n, OBJ, 0x18C, n->vram.handle);
    nvc_m(n, OBJ, 0x300, 0);
    nvc_m(n, OBJ, 0x304, rows << 16 | w);
    nvc_m(n, OBJ, 0x308, 1u << 16 | t.pitch);
    nvc_m(n, OBJ, 0x30C, t.offset);
    nvc_m(n, OBJ, 0x310, du);
    nvc_m(n, OBJ, 0x314, dv);
    nvc_m(n, OBJ, 0x318, rows << 16 | w);
    nvc_m(n, OBJ, 0x31C, 1u << 16 | in_pitch);
    nvc_m(n, OBJ, 0x320, in);
    nvc_m(n, OBJ, 0x324, 0);
    nvc_m(n, OBJ, 0x328, du);
    nvc_m(n, OBJ, 0x32C, dv);
    nvc_m(n, OBJ, 0x330, rows << 16 | w);
    nvc_m(n, OBJ, 0x334, ovl_format << 16 | 64);
    nvc_m(n, OBJ, 0x338, ovl);
    nvc_m(n, OBJ, 0x33C, 0);
    nvc_sync(n, OBJ, "subpicture");
    for (y = 0; y < rows; y++)
        for (x = 0; x < w / 2; x++) {
            u32 word = yuy2_scaled(x, y, du, dv);
            /* Full overlay: its V, Y, U, Y as a V8YB8U8YA8 pair. envytools' names (rnndb nv4_dvd.xml) list the bits
               high to low, as for V8YB8U8YA8: A8V8U8Y8 0xFF80C0E0 is V 80h, U C0h, Y E0h; A4V6YB6A4U6YA6 0xFFC0FFC0 is
               V and U 3Fh, both Y 0, 6 bits widened by their top bits (the model's choice, inside the tolerance). */
            if ((ovl_format == 1 || ovl_format == 2) && ovl_alpha)
                word = ovl_format == 1 ? 0x80E0C0E0u : 0xFF00FF00u;
            nvc_ref_raw(&t, (int) x, (int) y, word);
        }
    if (du != 0x100000 || dv != 0x100000 || ((ovl_format == 1 || ovl_format == 2) && ovl_alpha)) {
        t.tolerance = 8;
        t.note      = "DVD blending and scaling arithmetic are open hardware checks";
    }
    nvc_case_end(n, &t);
}

static void
suite_dvd(nvc *n, u32 cls, int phase)
{
    u32 f;
    /* NVIDIA's drivers send overlay format 3 with DU_DX 1.0 on 38h and bind 88h only. */
    if (phase == 0 && cls == 0x38)
        case_dvd(n, cls, 3, 0, 0x100000, 0x100000);
    if (phase == 1) {
        if (cls == 0x88)
            case_dvd(n, cls, 3, 0, 0x100000, 0x100000);
        case_dvd(n, cls, 3, 0, 0x100000, 0x80000);
        case_dvd(n, cls, 3, 0, 0x80000, 0x100000);
        /* Overlay formats 1-3: 0 is a data error, on which 71.84's RM stops the channel. */
        for (f = 1; f <= 2; f++) {
            case_dvd(n, cls, f, 0, 0x100000, 0x100000);
            case_dvd(n, cls, f, 0xFF, 0x100000, 0x100000);
        }
        case_dvd(n, cls, 1, 0xFF, 0x80000, 0x80000);
    }
}

/* ---- classes without documented methods: allocation, binding, NOP and one probe per method ---- */

static u32 sw_object(nvc *n, u32 cls);
static int sw_step(nvc *n, u32 mthd, u32 data);

/* 67h's methods all run in the RM, whose notifier for it is at least 90h bytes (class046SetNotifyCtxDma), more than
   the front ends' 20h: its probe binds the software-method notifier and checks each step through it. */
static void
case_probe(nvc *n, u32 cls, const u32 *mthds, const u32 *data, unsigned count)
{
    const int sw = cls == 0x67;
    u32       h;
    unsigned  i;
    nvc_case_begin(n, "%02X-methods", cls);
    h = sw ? sw_object(n, cls) : nvc_object_get(n, cls, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    if (!sw)
        nvc_bind(n, OBJ, h);
    nvc_m(n, OBJ, 0x100, 0);
    if (n->rm->kick(n) < 0)
        n->case_methods = -1;
    for (i = 0; i < count && n->case_methods != -1; i++) {
        if (sw) {
            sw_step(n, mthds[i] == 0x180 ? 0x100 : mthds[i], data[i]);
        } else if (mthds[i] == 0x180) {
            nvc_use(n, OBJ, h);
            nvc_sync(n, OBJ, "0180=notify");
        } else {
            nvc_probe(n, OBJ, mthds[i], data[i]);
        }
    }
    nvc_case_end(n, 0);
}

/* ---- suites ---- */

static void
s_context(nvc *n, int phase)
{
    static const u32 ctx[] = { 0x19, 0x43, 0x44, 0x57, 0x72 };
    unsigned         i;
    if (phase)
        return;
    for (i = 0; i < sizeof(ctx) / sizeof(ctx[0]); i++) {
        u32 h;
        nvc_case_begin(n, "%02X-context", ctx[i]);
        h = nvc_object_get(n, ctx[i], 0);
        if (!h) {
            nvc_case_skip(n, "class refused");
            continue;
        }
        nvc_use(n, CTX, h);
        nvc_m(n, CTX, 0x300, ctx[i] == 0x44 ? 3 : ctx[i] == 0x57 ? 3
                                                                 : 0);
        nvc_sync(n, CTX, "set");
        nvc_case_end(n, 0);
    }
    {
        u32 h;
        nvc_case_begin(n, "%02X-surface", nvc_surf2d_class(n));
        h = nvc_object_get(n, nvc_surf2d_class(n), 0);
        if (!h) {
            nvc_case_skip(n, "class refused");
            return;
        }
        nvc_surf2d(n, SURF, NVC_S_R5G6B5, 64, 0, 0);
        nvc_sync(n, SURF, "set");
        nvc_case_end(n, 0);
    }
}

/* Color pattern (44h SELECT 2) under ROP F0h (P). */
static void
s_pattern(nvc *n, int phase)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               h, i, sf;
    if (phase)
        return;
    for (sf = 0; sf < 2; sf++) {
        u32 fmt = sf ? NVC_S_X8R8G8B8 : NVC_S_R5G6B5;
        nvc_case_begin(n, "44-color-pattern-s%X", fmt);
        nvc_target_init(n, &t, fmt, 32, 32, 0);
        nvc_target_pattern(n, &t);
        nvc_pipe_init(&p);
        ctx_rop(n, &p, 0xF0);
        h = nvc_object_get(n, 0x44, 0);
        if (!h || surfaces(n, info(0x5E), &t, t.offset) || !draw_object(n, 0x5E, W_ROP | W_PAT)) {
            nvc_case_skip(n, "class or context refused");
            continue;
        }
        nvc_use(n, CTX, h);
        nvc_m(n, CTX, 0x30C, 2);
        for (i = 0; i < 64; i++) {
            u32 c          = image_colors[(i * 5 + i / 8) & 7] & 0xFFFFFF;
            p.pat_cells[i] = c;
            nvc_m(n, CTX, 0x700 + 4 * i, c);
        }
        p.pattern    = 1;
        p.pat_select = 2;
        p.op         = 1;
        p.rop        = 0xF0;
        nvc_use(n, OBJ, draw_object(n, 0x5E, W_ROP | W_PAT));
        nvc_m(n, OBJ, 0x2FC, 1);
        nvc_m(n, OBJ, 0x300, 3);
        nvc_m(n, OBJ, 0x304, 0);
        nvc_m(n, OBJ, 0x400, 2u << 16 | 3);
        nvc_m(n, OBJ, 0x404, 24u << 16 | 26);
        nvc_sync(n, OBJ, "fill");
        nvc_ref_rect(&t, &p, 3, 2, 26, 24, 0xFF000000u);
        nvc_case_end(n, &t);
    }
}

static void
s_5e(nvc *n, int phase)
{
    suite_rect(n, 0x5E, phase);
}
static void
s_5c(nvc *n, int phase)
{
    suite_line(n, 0x5C, phase);
}
static void
s_5d(nvc *n, int phase)
{
    suite_triangle(n, 0x5D, phase);
}
static void
s_5f(nvc *n, int phase)
{
    suite_blit(n, 0x5F, phase);
}
static void
s_9f(nvc *n, int phase)
{
    if (n->chip >= 0x15 || phase == 1)
        suite_blit(n, 0x9F, phase);
}
static void
s_61(nvc *n, int phase)
{
    suite_ifc(n, 0x61, phase);
}
static void
s_65(nvc *n, int phase)
{
    if (n->chip >= 5 || phase == 1)
        suite_ifc(n, 0x65, phase);
}
static void
s_8a(nvc *n, int phase)
{
    if (n->chip >= 0x10 || phase == 1)
        suite_ifc(n, 0x8A, phase);
}
static void
s_iifc(nvc *n, int phase)
{
    if (phase)
        return;
    case_iifc(n, 0x60, NVC_S_R5G6B5, 1);
    case_iifc(n, 0x60, NVC_S_X8R8G8B8, 1);
    if (n->chip >= 5) {
        case_iifc(n, 0x64, NVC_S_R5G6B5, 1);
        case_iifc(n, 0x64, NVC_S_X8R8G8B8, 1);
    }
}
static void
s_sifc(nvc *n, int phase)
{
    u32 cf;
    if (phase == 0 && n->chip >= 5)
        for (cf = 1; cf <= 5; cf++)
            case_sifc(n, 0x66, cf == 1 ? NVC_S_R5G6B5 : NVC_S_X8R8G8B8, cf);
    /* NVIDIA's drivers set only 76h's format. */
    if (phase == 1) {
        case_sifc(n, 0x76, NVC_S_R5G6B5, 1);
        case_sifc(n, 0x76, NVC_S_X8R8G8B8, 4);
    }
}
static void
s_sifm(nvc *n, int phase)
{
    static const u32 fmts[] = { 7, 1, 2, 3, 4 };
    unsigned         i;
    if (phase)
        return;
    for (i = 0; i < 5; i++) {
        case_sifm(n, 0x77, fmts[i] == 7 ? NVC_S_R5G6B5 : NVC_S_X8R8G8B8, fmts[i], 1, 0);
        if (n->chip >= 5)
            case_sifm(n, 0x63, NVC_S_X8R8G8B8, fmts[i], 1, 0);
        if (n->chip >= 0x10)
            case_sifm(n, 0x89, NVC_S_X8R8G8B8, fmts[i], 1, 0);
    }
    case_sifm(n, 0x77, NVC_S_R5G6B5, 7, 2, 0);
    case_sifm(n, 0x77, NVC_S_X8R8G8B8, 3, 1, 1);
    if (n->chip >= 0x10) {
        case_sifm(n, 0x89, NVC_S_R5G6B5, 7, 2, 0);
        case_sifm(n, 0x89, NVC_S_X8R8G8B8, 4, 1, 1);
        case_sifm(n, 0x89, NVC_S_Y8, 8, 1, 0);
    }
}
static void
s_4a(nvc *n, int phase)
{
    suite_gdi(n, 0x4A, phase);
}
static void
s_4b(nvc *n, int phase)
{
    suite_gdi(n, 0x4B, phase);
}
static void
s_tfc(nvc *n, int phase)
{
    if (phase == 0 && n->chip >= 0x10)
        case_tfc(n, 0x7B, 0x52);
    if (phase == 1)
        case_tfc(n, 0x7B, 0x9E);
}
static void
s_m2mf(nvc *n, int phase)
{
    if (phase)
        return;
    case_m2mf(n, 0);
    case_m2mf(n, 1);
}
static void
s_38(nvc *n, int phase)
{
    suite_dvd(n, 0x38, phase);
}
static void
s_88(nvc *n, int phase)
{
    if (n->chip >= 0x10 || phase == 1)
        suite_dvd(n, 0x88, phase);
}
static void
s_1e(nvc *n, int phase)
{
    suite_rect(n, 0x1E, phase);
}
static void
s_1c(nvc *n, int phase)
{
    suite_line(n, 0x1C, phase);
}
static void
s_1d(nvc *n, int phase)
{
    suite_triangle(n, 0x1D, phase);
}
static void
s_1f(nvc *n, int phase)
{
    suite_blit(n, 0x1F, phase);
}
static void
s_21(nvc *n, int phase)
{
    suite_ifc(n, 0x21, phase);
}
static void
s_36(nvc *n, int phase)
{
    u32 cf;
    if (phase != nv1_phase(n))
        return;
    for (cf = 2; cf <= 5; cf++)
        case_sifc(n, 0x36, cf >= 4 ? NVC_S_X8R8G8B8 : NVC_S_X1R5G5B5, cf);
}
static void
s_37(nvc *n, int phase)
{
    u32 cf;
    if (phase != nv1_phase(n))
        return;
    for (cf = 1; cf <= 4; cf++)
        case_sifm(n, 0x37, cf >= 3 ? NVC_S_X8R8G8B8 : NVC_S_X1R5G5B5, cf, 1, 0);
}
static void
s_12(nvc *n, int phase)
{
    if (phase != 1)
        return;
    nvc_case_begin(n, "12-beta");
    {
        nvc_pipe p;
        u32      h = nvc_object_get(n, 0x12, 0);
        if (!h) {
            nvc_case_skip(n, "class refused");
            return;
        }
        nvc_use(n, CTX, h);
        ctx_beta(n, &p, 0x40000000u);
        nvc_sync(n, CTX, "beta");
        nvc_case_end(n, 0);
    }
}
static void
s_ops(nvc *n, int phase)
{
    /* NV1-style operation objects (10h clip, 11h blend, 13h ROP, 15h chroma): the chapter documents no methods, so
       each takes the bind, NOP, its notifier and the former patchcord method. 67h, the RM's LUT, cursor and DAC class,
       takes the bind, NOP and its notifier alone: 200h is not among its methods (the RM answers a missing method),
       and 300h-30Ch set the desktop's image (class067SetImageValues). */
    static const u32 cls[] = { 0x10, 0x11, 0x13, 0x15, 0x67 };
    static const u32 m[]   = { 0x180, 0x200, 0x300 };
    static const u32 d[]   = { 0, 0, 0 };
    unsigned         i;
    if (phase != 1)
        return;
    for (i = 0; i < 5; i++)
        case_probe(n, cls[i], m, d, cls[i] == 0x67 ? 1 : 3);
}
static void
s_alias(nvc *n, int phase)
{
    /* 79h, 82h, 85h and 87h: the numbers PGRAPH gives 7Bh, 62h, 56h and 89h when DEBUG_3 bit 16 is set (envytools).
       Each takes the bind, NOP, notifier and its first state method. */
    static const u32 cls[]   = { 0x79, 0x82, 0x85, 0x87 };
    static const u32 m[4][3] = {
        { 0x180, 0x300, 0x308 },
        { 0x180, 0x300, 0x304 },
        { 0x180, 0x290, 0x300 },
        { 0x180, 0x300, 0x308 }
    };
    static const u32 d[4][3] = {
        { 0, 1,            0x00080008u },
        { 0, NVC_S_R5G6B5, 0x00400040u },
        { 0, 0x00100001u,  0           },
        { 0, 7,            0           }
    };
    unsigned i;
    if (phase != 1)
        return;
    for (i = 0; i < 4; i++)
        case_probe(n, cls[i], m[i], d[i], 3);
}
static void
s_17(nvc *n, int phase)
{
    nvc_pipe p;
    u32      h;
    if (phase != nv1_phase(n))
        return;
    nvc_case_begin(n, "17-chroma-set");
    h = nvc_object_get(n, 0x17, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, CTX, h);
    nvc_pipe_init(&p);
    ctx_key(n, &p, 0x17, 0xFFFF0000u);
    nvc_sync(n, CTX, "key");
    nvc_case_end(n, 0);
}

/* ---- the words NVIDIA's drivers send where the model differs (GAPS rows D1-D16) ----

   Each case sends the words of the driver function its comment names (XP 29.57 nv4_disp and nv4_mini, the NT4
   nv3_disp, Win98 5.32 nvopengl and Linux 71.86), so a failure here is one a driver meets. */

/* M2MF with the FORMAT values of XP's vppConvert (0201h luma and 0401h chroma into YUY2, 0102h luma out of YUY2) and
   vppColourControl (0102h, 0202h), pushed as their 30Ch-328h run. FORMAT is the input increment [7:0] and the output
   increment [15:8]; LINE_LENGTH_IN counts the bytes moved (vppConvert sends the width with 0102h), so byte x of a line
   goes from OFFSET_IN + x × in to OFFSET_OUT + x × out and the bytes between stay (vppConvert fills Y, U and V of one
   buffer in three passes). */
static void
case_m2mf_format(nvc *n, u32 format, u32 out_phase, const char *what)
{
    static nvc_target t;
    static u8         bytes[32 * 6];
    u32               in_inc = format & 0xFF, out_inc = format >> 8 & 0xFF, len = 12, rows = 6, pitch_in = 32;
    u32               words[8], h, src, i, x, y;
    nvc_case_begin(n, "39-m2mf-fmt%04X-%s", format, what);
    nvc_target_init(n, &t, NVC_S_Y8, 64, 8, 0x11);
    for (i = 0; i < sizeof(bytes); i++)
        bytes[i] = (u8) (i * 7 + 3);
    src = nvc_vram_alloc(n, sizeof(bytes), 64);
    nvc_vram_write(n, src, bytes, sizeof(bytes));
    h = nvc_object_get(n, 0x39, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, AUX, h);
    nvc_m(n, AUX, 0x184, n->vram.handle);
    nvc_m(n, AUX, 0x188, n->vram.handle);
    words[0] = src;
    words[1] = t.offset + t.pitch + 2 + out_phase;
    words[2] = pitch_in;
    words[3] = t.pitch;
    words[4] = len;
    words[5] = rows;
    words[6] = format;
    words[7] = 0; /* BUFFER_NOTIFY */
    nvc_mv(n, AUX, 0x30C, words, 8);
    nvc_sync(n, AUX, "copy");
    for (y = 0; y < rows; y++)
        for (x = 0; x < len; x++)
            nvc_ref_raw(&t, (int) (2 + out_phase + x * out_inc), (int) (1 + y), bytes[y * pitch_in + x * in_inc]);
    nvc_case_end(n, &t);
}

/* XP's 8-bit desktop: bltSlowStoVBlt sets 57h's COLOR to the key ORed with FF00h at one byte per pixel (FFFF0000h at
   two, FF000000h at four), so a Y8 key carries its alpha in [15:8] (X16A8Y8). The source pixels equal to the key
   leave the destination alone. */
static void
case_blit_key8(nvc *n, u32 cls)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    static u32        src[32 * 32];
    nvc_pipe          p;
    u32               key, h;
    int               x, y;
    nvc_case_begin(n, "%02X-blit-s1-key", cls);
    nvc_target_init(n, &t, NVC_S_Y8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_copy(src, t.ref, sizeof(src));
    nvc_pipe_init(&p);
    key = src[4]; /* the pattern's second value, 31h */
    h   = nvc_object_get(n, 0x57, 0);
    if (h) {
        nvc_use(n, CTX, h);
        nvc_m(n, CTX, 0x300, 3);
        nvc_m(n, CTX, 0x304, key | 0xFF00u);
    }
    p.key      = 1;
    p.key_argb = key;
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, W_KEY)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_m(n, OBJ, 0x300, 2u << 16 | 1);
    nvc_m(n, OBJ, 0x304, 14u << 16 | 15);
    nvc_m(n, OBJ, 0x308, 15u << 16 | 13);
    nvc_sync(n, OBJ, "blit");
    for (y = 0; y < 15; y++)
        for (x = 0; x < 13; x++)
            nvc_ref_plot(&t, &p, 15 + x, 14 + y, nvc_decode(NVC_S_Y8, src[(2 + y) * 32 + 1 + x]));
    nvc_case_end(n, &t);
}

/* A 16x8 source in 4x4 blocks of the eight image colors. */
static u32
block_argb(u32 u, u32 v)
{
    return image_colors[(u / 4 + 4 * (v / 4)) & 7];
}

/* DirectDraw's mirrored blits from system memory (bltSlowStoVBlt): DDBLTFX_MIRRORLEFTRIGHT (2) negates DX_DU and moves
   the point to the destination's right edge plus one, DDBLTFX_MIRRORUPDOWN (4) the same for DY_DV and the bottom
   edge; DX_DU is (dstW << 20) / srcW + 1, the clip is the destination rectangle and the rows go to 400h packed end to
   end. Where the point one past the edge puts the first column is open (it may shift the image by a pixel), so
   columns or rows whose neighbour in the source lies in another block are not compared. */
static void
case_sifc_mirror(nvc *n, u32 cls, u32 sfmt, u32 fx)
{
    static const char *const names[7] = { "", "", "lr", "", "ud", "", "lrud" };
    const cls_info          *ci       = info(cls);
    static nvc_target        t;
    static u32               words[128];
    nvc_pipe                 p;
    u32                      cf = sfmt == NVC_S_R5G6B5 ? 1 : 5, kind = cf == 1 ? NVC_K_R5G6B5 : NVC_K_X8R8G8B8, bits = cf == 1 ? 16 : 32;
    u32                      w = 16, h = 8, x0 = 6, y0 = 5, px = x0, py = y0, dxdu = (w << 20) / w + 1, dydv = (h << 20) / h + 1;
    u32                      count = 0, acc = 0, filled = 0, m[7], u, v, i;
    nvc_case_begin(n, "%02X-sifc-mirror-%s-s%X", cls, names[fx], sfmt);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = copy_op(ci);
    for (v = 0; v < h; v++)
        for (u = 0; u < w; u++) {
            u32 raw = pack_pixel(kind, block_argb(u, v));
            acc |= (bits == 32 ? raw : raw & 0xFFFF) << filled;
            filled += bits;
            if (filled == 32) {
                words[count++] = acc;
                acc = filled = 0;
            }
        }
    if (fx & 2) {
        dxdu = 0u - dxdu;
        px   = x0 + w + 1;
    }
    if (fx & 4) {
        dydv = 0u - dydv;
        py   = y0 + h + 1;
    }
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    if (cls == 0x66)
        nvc_m(n, OBJ, 0x2F8, 1);
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
    m[0] = cf;
    m[1] = h << 16 | w;
    m[2] = dxdu;
    m[3] = dydv;
    m[4] = y0 << 16 | x0;
    m[5] = h << 16 | w;
    m[6] = (py << 16 | px) << 4;
    nvc_mv(n, OBJ, 0x300, m, 7);
    for (i = 0; i < count; i += 63) /* the driver's runs of at most 63 words, each from 400h */
        nvc_mv(n, OBJ, 0x400, words + i, count - i < 63 ? count - i : 63);
    nvc_sync(n, OBJ, "mirrored stretch");
    for (v = 0; v < h; v++)
        for (u = 0; u < w; u++) {
            u32 su = fx & 2 ? w - 1 - u : u, sv = fx & 4 ? h - 1 - v : v;
            nvc_ref_plot(&t, &p, (int) (x0 + u), (int) (y0 + v), block_argb(su, sv));
            if (((fx & 2) && su % 4 == 3) || ((fx & 4) && sv % 4 == 3))
                t.care[(y0 + v) * t.w + x0 + u] = 0;
        }
    t.note = "mirrored columns and rows at a block edge not compared: the one-pixel offset of the point is open";
    nvc_case_end(n, &t);
}

/* DVD input images, V8YB8U8YA8 (YUY2) pixel pairs: luma in two bands split at column 12 (the prescale), a gentle
   ramp (the subpicture) or bands of four rows (the deinterlace); flat chroma but for the ramp. */
enum { DVD_COLUMNS,
       DVD_RAMP,
       DVD_ROWS };

static u32
dvd_pair(int mode, u32 px, u32 y)
{
    u32 y0, y1, u = 0x70, v = 0x90;
    switch (mode) {
        case DVD_COLUMNS:
            y0 = 2 * px < 12 ? 0x40 : 0xB0;
            y1 = 2 * px + 1 < 12 ? 0x40 : 0xB0;
            break;
        case DVD_RAMP:
            y0 = 0x20 + 3 * px + 4 * y;
            y1 = y0 + 1;
            u  = 0x28 + 2 * y;
            v  = 0x38 + px;
            break;
        default:
            y0 = y1 = 0x30 + 0x30 * (y / 4);
            break;
    }
    return v << 24 | y1 << 16 | u << 8 | y0;
}

typedef struct dvd_args {
    u32 in, in_w, in_h, du, dv, in_point; /* IMAGEIN, pitch 64 */
    u32 ovl, ovl_w, ovl_h, ovl_du, ovl_dv, ovl_format, ovl_pitch, ovl_point;
} dvd_args;

static void
dvd_image(nvc *n, u32 offset, int mode, u32 pairs, u32 rows)
{
    u32 x, y, word;
    for (y = 0; y < rows; y++)
        for (x = 0; x < pairs; x++) {
            word = dvd_pair(mode, x, y);
            nvc_vram_write(n, offset + y * 64 + 4 * x, &word, 4);
        }
}

/* IMAGEOUT_POINT (300h): 0 but in the matrix's negative-point case. */
static u32 dvd_out_point;

/* One draw in the order of vppPreScale and vppSubPictureEx: 300h-33Ch in one run; IMAGEOUT is the whole target. */
static void
dvd_draw(nvc *n, u32 h, const nvc_target *t, const dvd_args *a)
{
    u32 m[16];
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x188, n->vram.handle);
    nvc_m(n, OBJ, 0x18C, n->vram.handle);
    m[0]  = dvd_out_point;
    m[1]  = t->h << 16 | 2 * t->w;
    m[2]  = 1u << 16 | t->pitch;
    m[3]  = t->offset;
    m[4]  = a->du;
    m[5]  = a->dv;
    m[6]  = a->in_h << 16 | a->in_w;
    m[7]  = 1u << 16 | 64;
    m[8]  = a->in;
    m[9]  = a->in_point;
    m[10] = a->ovl_du;
    m[11] = a->ovl_dv;
    m[12] = a->ovl_h << 16 | a->ovl_w;
    m[13] = a->ovl_format << 16 | a->ovl_pitch;
    m[14] = a->ovl;
    m[15] = a->ovl_point;
    nvc_mv(n, OBJ, 0x300, m, 16);
    nvc_sync(n, OBJ, "dvd");
}

/* The overlay of vppPreScale: the image again, format 3 (TRANSPARENT), same steps. */
static void
dvd_overlay_self(dvd_args *a)
{
    a->ovl        = a->in;
    a->ovl_w      = a->in_w;
    a->ovl_h      = a->in_h;
    a->ovl_du     = a->du;
    a->ovl_dv     = a->dv;
    a->ovl_format = 3;
    a->ovl_pitch  = 64;
    a->ovl_point  = 0;
}

/* vppPreScale's horizontal prescale (a source wider than the window allows): DU = ((srcW - 1) << 20) / (dstW - 1),
   24 to 16 pixels, IMAGEIN_POINT -1/2, -1/2. The luma bands make every filter agree but at the two pairs over the
   band edge. */
static void
case_dvd_prescale(nvc *n, u32 cls)
{
    static nvc_target t;
    dvd_args          a;
    u32               h, x, y;
    nvc_case_begin(n, "%02X-dvd-prescale-24to16", cls);
    nvc_target_init(n, &t, NVC_S_Y32, 8, 8, 0x80108010u);
    a.in = nvc_vram_alloc(n, 64 * 8, 256);
    dvd_image(n, a.in, DVD_COLUMNS, 12, 8);
    h = dvd_object(n, cls);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    a.in_w     = 24;
    a.in_h     = 8;
    a.du       = (23u << 20) / 15;
    a.dv       = (7u << 20) / 7;
    a.in_point = 0xFFF8FFF8u;
    dvd_overlay_self(&a);
    dvd_draw(n, h, &t, &a);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            if (x == 3 || x == 4)
                t.care[y * t.w + x] = 0;
            else
                nvc_ref_raw(&t, (int) x, (int) y, dvd_pair(DVD_COLUMNS, x < 3 ? 0 : 11, 0));
        }
    t.tolerance = 2;
    t.note      = "pairs 3 and 4 straddle the band edge: the filter and sample origin are open";
    nvc_case_end(n, &t);
}

/* vppSubPictureEx: image and subpicture at DU = DV = 1.0, OVERLAY_FORMAT the subpicture's format with its pitch, the
   points 0. Format 1 is A8V8U8Y8 (nvAlphaBlendCombination), 2 A4V6YB6A4U6YA6. Alpha 0 shows the image; full alpha
   the subpicture, which for format 2 may be 15/16 of it, so its tolerance takes that. */
static void
case_dvd_subpicture(nvc *n, u32 cls, u32 format, u32 alpha)
{
    static nvc_target t;
    dvd_args          a;
    u32               h, x, y, word, pitch = format == 1 ? 64 : 32;
    nvc_case_begin(n, "%02X-dvd-subpic-f%u-a%X", cls, format, alpha);
    nvc_target_init(n, &t, NVC_S_Y32, 8, 8, 0x80108010u);
    a.in  = nvc_vram_alloc(n, 64 * 8, 256);
    a.ovl = nvc_vram_alloc(n, pitch * 8, 256);
    dvd_image(n, a.in, DVD_RAMP, 8, 8);
    /* Y A0h, U 90h, V B0h: 6-bit 28h, 24h, 2Ch in format 2 */
    word = format == 1 ? alpha << 24 | 0xB0u << 16 | 0x90u << 8 | 0xA0u
                       : alpha << 28 | 0x2Cu << 22 | 0x28u << 16 | alpha << 12 | 0x24u << 6 | 0x28u;
    for (y = 0; y < 8; y++)
        for (x = 0; x < pitch / 4; x++)
            nvc_vram_write(n, a.ovl + y * pitch + 4 * x, &word, 4);
    h = dvd_object(n, cls);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    a.in_w = a.ovl_w = 16;
    a.in_h = a.ovl_h = 8;
    a.du = a.dv = a.ovl_du = a.ovl_dv = 0x100000;
    a.in_point                        = 0;
    a.ovl_format                      = format;
    a.ovl_pitch                       = pitch;
    a.ovl_point                       = 0;
    dvd_draw(n, h, &t, &a);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++)
            nvc_ref_raw(&t, (int) x, (int) y, alpha ? 0xB0A090A0u : dvd_pair(DVD_RAMP, x, y));
    t.tolerance = alpha && format == 2 ? 12 : 2;
    t.note      = "subpicture blend arithmetic is open: alpha 0 and full alpha only";
    nvc_case_end(n, &t);
}

/* vppPreScale's deinterlace: one field to a frame, DV = ((H - 2) << 19) / (dstH - 1), IMAGEIN_POINT y -1/4 (even
   field) or +1/4 (odd), x -1/2. Rows are compared where every reading (a centre or corner origin, nearest or
   bilinear rows) takes them from one band: the input rows within one row of v = point + y × DV. */
static void
case_dvd_bob(nvc *n, u32 cls, u32 in_point)
{
    static nvc_target t;
    dvd_args          a;
    u32               h, x, y;
    nvc_case_begin(n, "%02X-dvd-bob-p%08X", cls, in_point);
    nvc_target_init(n, &t, NVC_S_Y32, 8, 16, 0x80108010u);
    a.in = nvc_vram_alloc(n, 64 * 16, 256);
    dvd_image(n, a.in, DVD_ROWS, 8, 16);
    h = dvd_object(n, cls);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    a.in_w     = 16;
    a.in_h     = 16;
    a.du       = (15u << 20) / 15;
    a.dv       = (14u << 19) / 15;
    a.in_point = in_point;
    dvd_overlay_self(&a);
    dvd_draw(n, h, &t, &a);
    for (y = 0; y < 16; y++) {
        /* v in 1/2^20 rows (the point's y is in 1/16 rows at [31:16]), biased by 4 rows to keep it positive */
        u32 v  = (in_point & 0xFFFF0000u) + (4u << 20) + y * a.dv;
        u32 lo = (v - (1u << 20)) >> 20, hi = (v + (1u << 20)) >> 20;
        lo = lo < 4 ? 0 : lo - 4;
        hi = hi < 4 ? 0 : hi - 4 > 15 ? 15
                                      : hi - 4;
        for (x = 0; x < 8; x++) {
            if (lo / 4 != hi / 4)
                t.care[y * t.w + x] = 0;
            else
                nvc_ref_raw(&t, (int) x, (int) y, dvd_pair(DVD_ROWS, 0, lo));
        }
    }
    t.tolerance = 2;
    t.note      = "rows within a row of a band edge not compared: the vertical filter and origin are open";
    nvc_case_end(n, &t);
}

/* 4Ah text as the NT4 driver's NV4DmaPushTextOut draws it: text_font's layout at shift 7, MONOCHROME_FORMAT 1 (CGA6),
   group F with the clip and color of group C (7ECh, 7F0h, 7F4h) and one word per character at 1000h: index [7:0] |
   x [19:8] | y [31:20]. Group G (17F0h-1804h, envytools' rnndb as in Mesa's nv01_2d.xml.h) has its own clip and color
   and a point (x [15:0], y [31:16]) and index pair per character; no traced driver sends it. */
static const text_glyph text_glyphs[3] = {
    { 0, 8,  10, 3,  4  },
    { 1, 16, 12, 14, 6  },
    { 2, 24, 8,  8,  21 }
};

static void
case_text(nvc *n, u32 sfmt, int group_g)
{
    static const int  whole[4] = { 0, 0, 48, 32 };
    const cls_info   *ci       = info(0x4A);
    static nvc_target t;
    nvc_pipe          p;
    u32               font, g;
    nvc_case_begin(n, "4A-text-%s-s%X", group_g ? "G" : "F", sfmt);
    nvc_target_init(n, &t, sfmt, 48, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    font = nvc_vram_alloc(n, 3 * 128, 4096);
    text_font(n, &t, &p, font, 7, text_glyphs, 3, 1, whole, 0xFFFF0000u);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, 0x4A, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x184, n->vram.handle); /* DMA_FONTS */
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 1);
    if (!group_g) {
        nvc_m(n, OBJ, 0x7EC, 0);
        nvc_m(n, OBJ, 0x7F0, 32u << 16 | 48);
        nvc_m(n, OBJ, 0x7F4, 0x00FF0000u);
        nvc_m(n, OBJ, 0xFF0, font | 7u << 28);
        for (g = 0; g < 3; g++)
            nvc_m(n, OBJ, 0x1000 + 4 * g, g | (u32) text_glyphs[g].x << 8 | (u32) text_glyphs[g].y << 20);
    } else {
        nvc_m(n, OBJ, 0x17F0, font | 7u << 28);
        nvc_m(n, OBJ, 0x17F4, 0);
        nvc_m(n, OBJ, 0x17F8, 32u << 16 | 48);
        nvc_m(n, OBJ, 0x17FC, 0x00FF0000u);
        for (g = 0; g < 3; g++) {
            nvc_m(n, OBJ, 0x1800 + 8 * g, (u32) text_glyphs[g].y << 16 | (u32) text_glyphs[g].x);
            nvc_m(n, OBJ, 0x1804 + 8 * g, g);
        }
    }
    nvc_sync(n, OBJ, "text");
    nvc_case_end(n, &t);
}

/* BLEND_AND (operation 2) with the NV1 beta (12h) at 1/4 and 3/4: a result that follows the factor, not a fixed 1/2. */
static void
case_rect_beta(nvc *n, u32 cls, u32 sfmt, u32 beta)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    u32               color = 0x00FFFF00u;
    nvc_case_begin(n, "%02X-rect-s%X-op2-beta%02X", cls, sfmt, beta >> 23 & 0xFF);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 2;
    ctx_beta(n, &p, beta);
    t.tolerance = 3;
    t.note      = "BLEND_AND rounding is not documented";
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, W_BETA)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, 2);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, color);
    nvc_m(n, OBJ, 0x400, 5u << 16 | 4);
    nvc_m(n, OBJ, 0x404, 18u << 16 | 20);
    nvc_sync(n, OBJ, "rect");
    ref_solid_rect(&t, &p, 4, 5, 20, 18, solid_argb(ci, 3, color), color);
    nvc_case_end(n, &t);
}

/* The RM's own classes 67h (video LUT, cursor and DAC) and 7Ah (video overlay) run every method in the RM, which
   writes their notifiers itself: it takes a notifier DMA of at least 90h bytes for 67h (class046SetNotifyCtxDma,
   dmaValidateXlate) and 30h for 7Ah (class07ASetNotifyCtxDma), more than the front ends' 20h. These cases give it
   the test system memory, or the test VRAM where a front end has none, and keep its first 100h bytes for the
   notifiers (the RM fills notifier 0 at offset 0). The 71.x RMs write such a notifier only through the context
   DMA's kernel mapping (Linux 71.86's notifyFillNotifier, _nv002906rm, asks the DMA engine's _nv005266rm for it),
   which a context DMA on the client's frame-buffer memory lacks: with the test VRAM no notifier comes there.
   sw_method arms NOTIFY (104h), sends one method and returns the status the RM wrote for it (notifyMethodComplete:
   the method's own result), or -1 when none came; sw_method_in reads the record from `notes`, the notifier DMA the
   object has bound. */
static nvc_mem *
sw_notes(nvc *n)
{
    return n->sys.size ? &n->sys : &n->vram;
}

static int
sw_method_in(nvc *n, nvc_mem *notes, u32 mthd, u32 data)
{
    volatile u8 *note = notes->cpu;
    u32          start;
    if (n->skipping || n->dead || n->case_lost)
        return -1;
    *(volatile u32 *) (note + 8)    = 0xFFFFFFFFu;
    *(volatile u16 *) (note + 0x0C) = 0xFFFF;
    *(volatile u16 *) (note + 0x0E) = 0x8000;
    nvc_m(n, OBJ, 0x104, 0);
    nvc_m(n, OBJ, mthd, data);
    if (n->rm->kick(n) < 0)
        return -1;
    start = plat_ms();
    while (plat_ms() - start < n->timeout_ms) {
        u32 s = *(volatile u16 *) (note + 0x0E);
        if (s != 0x8000)
            return (int) s;
        plat_pause();
    }
    return -1;
}

static int
sw_method(nvc *n, u32 mthd, u32 data)
{
    return sw_method_in(n, sw_notes(n), mthd, data);
}

/* Records a software-method result in the case: a status as a method error; no notifier as stuck, after a clip set
   with the front end's notifier tells whether the channel still runs. */
static void
sw_result(nvc *n, int r)
{
    if (n->skipping)
        return;
    if (r == -1) {
        if (nvc_sync(n, 7, "channel check") == 0)
            nvc_log(n, "  the channel runs: the RM wrote no notifier");
        n->case_methods = -1;
    } else if (r && !n->case_methods) {
        n->case_methods = r;
    }
}

static int
sw_step(nvc *n, u32 mthd, u32 data)
{
    int r = sw_method(n, mthd, data);
    if (n->skipping)
        return 0;
    if (r == -1)
        nvc_log(n, "  step %04X=%08X: no notifier in %u ms", mthd, data, n->timeout_ms);
    else if (r)
        nvc_log(n, "  step %04X=%08X: notifier status %04X", mthd, data, (u32) r);
    else
        nvc_log(n, "  step %04X=%08X: ok", mthd, data);
    sw_result(n, r);
    return r;
}

/* Binds an RM class at OBJ with the notifier memory's DMA, whose first 100h bytes it keeps. */
static u32
sw_object(nvc *n, u32 cls)
{
    u32         h = nvc_object_get(n, cls, 0);
    nvc_object *o;
    if (!h)
        return 0;
    if (n->sys.size)
        nvc_sys_alloc(n, 0x100, 256);
    else
        nvc_vram_alloc(n, 0x100, 256);
    nvc_bind(n, OBJ, h);
    o = nvc_object_rec(n, h);
    if (o)
        o->notify_bound = 1;
    nvc_m(n, OBJ, 0x180, sw_notes(n)->handle);
    return h;
}

/* 67h's NOP with a notifier the RM accepts: the RM completes it. */
static void
case_lut_cursor_notify(nvc *n)
{
    nvc_case_begin(n, "67-notify");
    if (!sw_object(n, 0x67)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    sw_step(n, 0x100, 0);
    nvc_case_end(n, 0);
}

/* Kicks overlay buffer 0 (FORMAT, 47Ch) until the RM takes it or `ms` pass: class07aMethod_NV10 answers 800h while
   videoHwOwnsBuffer_NV10 holds, that is while the buffer's copy bit or PvideoStopActive is set, and only the PVIDEO
   interrupt clears them (videoGetEventStatus_NV10, videoServiceEvent_NV10). */
static int
overlay_kick(nvc *n, u32 format, u32 ms, const char *what)
{
    u32 start = plat_ms(), tries = 0;
    int r;
    do {
        u32 pause;
        r = sw_method(n, 0x47C, format);
        tries++;
        if (r != 0x800)
            break;
        pause = plat_ms();
        while (plat_ms() - pause < 10)
            plat_pause();
    } while (plat_ms() - start < ms);
    if (!n->skipping)
        nvc_log(n, "  %s: status %04X after %u tries in %u ms", what, (u32) r, tries, plat_ms() - start);
    sw_result(n, r);
    return r;
}

/* Overlay buffer 0 of the bound 7Ah: a 32x16 YUY2 image at (24,24); the luminance and chrominance words are the 1.0
   defaults (nouveau). GET_OFFSET (2FCh) first checks that the RM took the notifier. A 19Ch the RM refuses (a DMA
   outside the frame buffer) would leave the kick a null overlay DMA; the test VRAM DMA is in the frame buffer.
   Returns -1 when a GET_OFFSET got no notifier, else 0 with the buffer's methods sent (case_methods says how). */
static const u32 overlay_format = 1u << 16 | 64; /* YUY2 (nouveau's FORMAT_COLOR_LE_CR8YB8CB8YA8), pitch 64 */

static int
overlay_buffer(nvc *n)
{
    static const u32 mthd[9] = { 0x454, 0x458, 0x460, 0x464, 0x468, 0x46C, 0x470, 0x474, 0x478 };
    u32              data[9], img, i, grey = 0x80808080u;
    img = nvc_vram_alloc(n, 64 * 16, 256);
    for (i = 0; i < 16 * 16; i++)
        nvc_vram_write(n, img + 4 * i, &grey, 4);
    /* class07AGetOffset fills notifier 0 only when 180h took the DMA: no notifier here means none will come */
    if (sw_step(n, 0x2FC, 0))
        return -1;
    data[0] = 0x00001000u;    /* LUMINANCE */
    data[1] = 0x00001000u;    /* CHROMINANCE */
    data[2] = img;            /* OFFSET */
    data[3] = 16u << 16 | 32; /* SIZE_IN */
    data[4] = 0;              /* POINT_IN */
    data[5] = 0x100000;       /* DS_DX */
    data[6] = 0x100000;       /* DT_DY */
    data[7] = 24u << 16 | 24; /* POINT_OUT */
    data[8] = 16u << 16 | 32; /* SIZE_OUT */
    /* XP 6.50's RM takes an armed 19Ch and writes no notifier, so 19Ch goes unarmed and 2FCh after it confirms the
       RM got that far */
    nvc_m(n, OBJ, 0x19C, n->vram.handle);
    if (sw_step(n, 0x2FC, 0))
        return -1;
    for (i = 0; i < 9 && !n->case_methods; i++)
        sw_step(n, mthd[i], data[i]);
    return 0;
}

/* One overlay stop and the client gets the overlay back: videoStopOverlay_NV10 sets PvideoStopActive when a buffer is
   in use and writes STOP; videoServiceEvent_NV10 clears it on the PVIDEO interrupt that follows. */
static void
case_overlay_stop_once(nvc *n)
{
    const u32 format = overlay_format;
    nvc_case_begin(n, "7A-stop-once");
    if (!sw_object(n, 0x7A)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    if (!overlay_buffer(n)) {
        /* 3.68, 5.32 and 6.50 complete an armed notifier only for 100h and methods from 200h (their
           notifyMethodComplete), so they write none for the stop; 29.57 and the 71.x RMs complete every method but
           104h and 180h. The kick after the stop decides: the RM gives the overlay back once the PVIDEO interrupt
           ends the stopped buffer. */
        if (!n->case_methods && !overlay_kick(n, format, 0, "kick")
            && !overlay_kick(n, format, 1000, "kick again once the buffer is shown")) {
            int r = sw_method(n, 0x120, 0);
            if (r == -1)
                nvc_log(n, "  stop 0120: no notifier (3.68 to 6.50 complete none for 120h)");
            else
                nvc_log(n, "  stop 0120: notifier status %04X", (u32) r);
            if (r > 0)
                sw_result(n, r);
            overlay_kick(n, format, 1000, "kick after one stop");
        }
        sw_method(n, 0x120, 0);
    }
    nvc_case_end(n, 0);
}

/* The GeForce2 flip loop of Linux 71.86 (_nv000906X sets READ 0, WRITE 1, MAX 2; _nv000487X sends per frame
   INCR_WRITE 12Ch, CRTC_INCR_READ 134h with head 0, NOP and WAIT 130h; Win98 5.32's nvopengl swaps the same way):
   CRTC_INCR_READ advances the read index at head 0's next vertical blank and WAIT holds while the indices are
   equal, so k frames take at least k - 1 refreshes. The time of k frames is compared with that of the same number
   of NOPs; at a refresh of at most 120 Hz the loop takes (k - 1) × 1000 / 120 ms longer. The verdict pixel is 1
   when it did. */
static void
case_flip_wait(nvc *n)
{
    static nvc_target t;
    u32               h, i, k = 30, start, plain, flip, need = (k - 1) * 1000 / 120;
    nvc_case_begin(n, "9F-flip-vblank-wait");
    nvc_target_init(n, &t, NVC_S_Y32, 1, 1, 0);
    h = nvc_object_get(n, 0x9F, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_sync(n, OBJ, "bind");
    start = plat_ms();
    for (i = 0; i < 4 * k; i++)
        nvc_m(n, OBJ, 0x100, 0);
    nvc_sync(n, OBJ, "nop loop");
    plain = plat_ms() - start;
    nvc_m(n, OBJ, 0x120, 0);
    nvc_m(n, OBJ, 0x124, 1);
    nvc_m(n, OBJ, 0x128, 2);
    nvc_sync(n, OBJ, "flip set-up");
    start = plat_ms();
    for (i = 0; i < k; i++) {
        nvc_m(n, OBJ, 0x12C, 0);
        nvc_m(n, OBJ, 0x134, 0);
        nvc_m(n, OBJ, 0x100, 0);
        nvc_m(n, OBJ, 0x130, 0);
    }
    nvc_sync(n, OBJ, "flip loop");
    flip = plat_ms() - start;
    if (!n->skipping)
        nvc_log(n, "  %u flips %u ms, %u NOPs %u ms: want at least %u ms more", k, flip, 4 * k, plain, need);
    *(volatile u32 *) (n->vram.cpu + t.offset) = flip >= plain + need;
    t.ref[0]                                   = 1;
    t.note                                     = "pixel 1: the flip loop waited for vertical blanks";
    nvc_case_end(n, &t);
}

/* ---- the matrix cases (tests/video/guest/nvidia/nvidia-matrix.tsv; each comment names its rows) ----

   Suites mx2d, mxbind, mx7a, mx67, mxerr and mxhold run in one boot after the driver suites; mxnv1 runs in a boot of
   its own, since the RMs refuse an NV1-style surface (58h) in a channel that holds 42h or 62h. */

/* The RMs that acknowledge a PGRAPH data error and let the channel go on: 3.68, 5.32 and 6.50; the 71.x RMs stop
   the channel. The error cases run on those three alone. */
static int
acks_data_errors(const nvc *n)
{
    return nvc_streq(n->driver, "3.68") || nvc_streq(n->driver, "5.32") || nvc_streq(n->driver, "6.50");
}

/* The 67h rows follow 29.57's handlers. Older RMs answer some of their cases otherwise (the 2D matrix runs): 3.68
   SET_IMAGE with 0800h; 3.68 and 5.32 SET_DAC's second word with 2000h. Their handlers are unnamed in the decompiles,
   so those cases skip there. `old` 1: on 3.68; 2: on 3.68 and 5.32. */
static int
rm_answers_otherwise(nvc *n, unsigned old)
{
    if (!old || (!nvc_streq(n->driver, "3.68") && !(old == 2 && nvc_streq(n->driver, "5.32"))))
        return 0;
    nvc_case_skip(n, "this RM answers otherwise than 29.57, whose rule the row follows");
    return 1;
}

/* A sync after a method PGRAPH answers with a data or state error: the RM's notifier status is logged, not judged
   (the case judges the pixels); a channel that stopped still fails the case. */
static void
sync_data_error(nvc *n, unsigned subc, const char *step)
{
    int r = nvc_sync(n, subc, step);
    if (r > 0 && n->case_methods == r) {
        nvc_log(n, "  INFO the RM's notifier status after the error: %04X", (u32) r);
        n->case_methods = 0;
    }
}

/* C2D036-C2D038: 44h's colour pattern from its Y8 array (400h, four cells a word), R5G6B5 (500h) or X1R5G5B5 (600h,
   two cells a word), each cell widened to X8R8G8B8 (nvidia-nv15-2d.md, patterns; envytools hwtest
   pgraph_class_ctx.cc), drawn under ROP F0h. */
static void
case_color_pattern(nvc *n, unsigned array, u32 sfmt)
{
    static const char *const names[3] = { "y8", "r5g6b5", "x1r5g5b5" };
    static const u32         kinds[3] = { NVC_K_Y8, NVC_K_R5G6B5, NVC_K_X1R5G5B5 };
    static nvc_target        t;
    nvc_pipe                 p;
    u32                      h, i, raw[64];
    nvc_case_begin(n, "44-color-pattern-%s-s%X", names[array], sfmt);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    ctx_rop(n, &p, 0xF0);
    h = nvc_object_get(n, 0x44, 0);
    if (!h || surfaces(n, info(0x5E), &t, t.offset) || !draw_object(n, 0x5E, W_ROP | W_PAT)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    for (i = 0; i < 64; i++) {
        raw[i]         = pack_pixel(kinds[array], image_colors[(i * 5 + i / 8) & 7] ^ ((i * 0x0B0D07u) & 0x3F3F3Fu));
        p.pat_cells[i] = nvc_color_argb(kinds[array], raw[i]) & 0xFFFFFF;
    }
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x30C, 2);
    if (array == 0)
        for (i = 0; i < 16; i++)
            nvc_m(n, CTX, 0x400 + 4 * i, raw[4 * i] | raw[4 * i + 1] << 8 | raw[4 * i + 2] << 16 | raw[4 * i + 3] << 24);
    else
        for (i = 0; i < 32; i++)
            nvc_m(n, CTX, (array == 1 ? 0x500 : 0x600) + 4 * i, raw[2 * i] | raw[2 * i + 1] << 16);
    p.pattern    = 1;
    p.pat_select = 2;
    p.op         = 1;
    p.rop        = 0xF0;
    nvc_use(n, OBJ, draw_object(n, 0x5E, W_ROP | W_PAT));
    nvc_m(n, OBJ, 0x2FC, 1);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0);
    nvc_m(n, OBJ, 0x400, 2u << 16 | 3);
    nvc_m(n, OBJ, 0x404, 24u << 16 | 26);
    nvc_sync(n, OBJ, "fill");
    nvc_ref_rect(&t, &p, 3, 2, 26, 24, 0xFF000000u);
    nvc_case_end(n, &t);
}

/* C2D049, C2D050: 42h/62h FORMAT 0Ch and 0Dh are valid and select no format, so a rectangle draws nothing; a FORMAT
   past 0Dh (17h) is a data error whose low four bits still select the format, 7 (X8R8G8B8): envytools hwtest
   MthdSurf2DFormat and nv04_pgraph_set_surf_format (nvidia-nv15-2d.md, model choices). */
static void
case_surface_format(nvc *n, u32 format)
{
    static nvc_target t;
    u32               color = 0x00FFFF00u;
    nvc_case_begin(n, "%02X-format-%02X-%s", nvc_surf2d_class(n), format, format > 0xD ? "error" : "none");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_target_skip_top_byte(&t);
    if (nvc_surf2d(n, SURF, format, t.pitch, t.offset, t.offset) || !draw_object(n, 0x5E, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, color);
    nvc_m(n, OBJ, 0x400, 5u << 16 | 4);
    nvc_m(n, OBJ, 0x404, 18u << 16 | 20);
    if (format > 0xD) {
        nvc_pipe p;
        nvc_pipe_init(&p);
        p.op = 3;
        sync_data_error(n, OBJ, "rect");
        nvc_ref_rect(&t, &p, 4, 5, 20, 18, 0xFF000000u | color);
    } else {
        nvc_sync(n, OBJ, "rect");
    }
    nvc_case_end(n, &t);
}

/* C2D190: a raw Y32 rectangle is not cut at the pitch: Linux 72.14's fence counter fills a rectangle wider than its
   surface, whose pixels run on into the next rows (nvidia-nv15-2d.md, model choices). 12 pixels from x = 10 on a
   16-pixel pitch. */
static void
case_rect_y32_past_pitch(nvc *n)
{
    static nvc_target t;
    u32               x, y, color = 0x00123456u;
    nvc_case_begin(n, "5E-rect-y32-past-pitch");
    nvc_target_init(n, &t, NVC_S_Y32, 16, 8, 0);
    nvc_target_pattern(n, &t);
    if (surfaces(n, info(0x5E), &t, t.offset) || !draw_object(n, 0x5E, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, color);
    nvc_m(n, OBJ, 0x400, 2u << 16 | 10);
    nvc_m(n, OBJ, 0x404, 3u << 16 | 12);
    nvc_sync(n, OBJ, "rect");
    for (y = 2; y < 5; y++)
        for (x = 10; x < 22; x++)
            nvc_ref_raw(&t, (int) (x % 16), (int) (y + x / 16), color);
    nvc_case_end(n, &t);
}

/* C2D056: a 77h scaled image at 1:1 into the swizzled surface 52h (word A bit 14): its pixels land in Morton order
   inside the 2^3 x 2^3 surface (nvidia-nv15-2d.md, swizzled surfaces; the draw is the model's choice). SIFM is one of
   the classes whose SURFACE takes 52h (envytools' MthdCtxSurf2D, SWZOK); 5Eh's does not, and under DEBUG_3 bit 23,
   which every RM here sets, binding 52h there is a data error whose outcome is the RM's. SIZE takes even widths alone
   (envytools' MthdSifmSrcSize), so the source is 6 x 3 and the output its left 5 x 3. The target is the 64 texels
   read back in Morton order. */
static void
case_swizzled_sifm(nvc *n)
{
    static nvc_target t;
    u32               s, h, img, x, y, pitch = 16;
    nvc_case_begin(n, "77-sifm-into-52");
    nvc_target_init(n, &t, NVC_S_R5G6B5, 64, 1, 0x5555);
    s = nvc_object_get(n, 0x52, 0);
    h = nvc_object_get(n, 0x77, 0x40); /* an object of its own: index 40h is no W_ set */
    if (!s || !h) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    img = nvc_vram_alloc(n, pitch * 3, 256);
    for (y = 0; y < 3; y++)
        for (x = 0; x < 6; x++) {
            u16 texel = (u16) (0x0841u * (1 + x + 6 * y));
            nvc_vram_write(n, img + y * pitch + 2 * x, &texel, 2);
            if (x < 5)
                t.ref[nvc_morton(1 + x, 2 + y, 3, 3)] = texel;
        }
    nvc_use(n, AUX, s);
    nvc_m(n, AUX, 0x184, n->vram.handle);
    nvc_m(n, AUX, 0x300, 3u << 24 | 3u << 16 | NVC_S_R5G6B5);
    nvc_m(n, AUX, 0x304, t.offset);
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x198, s);
    nvc_m(n, OBJ, 0x300, 7); /* R5G6B5 */
    nvc_m(n, OBJ, 0x304, 3); /* SRCCOPY */
    nvc_m(n, OBJ, 0x308, 0);
    nvc_m(n, OBJ, 0x30C, 8u << 16 | 8);
    nvc_m(n, OBJ, 0x310, 2u << 16 | 1);
    nvc_m(n, OBJ, 0x314, 3u << 16 | 5);
    nvc_m(n, OBJ, 0x318, 0x00100000u);
    nvc_m(n, OBJ, 0x31C, 0x00100000u);
    nvc_m(n, OBJ, 0x400, 3u << 16 | 6);
    nvc_m(n, OBJ, 0x404, 2u << 16 | pitch); /* CORNER, point sampled */
    nvc_m(n, OBJ, 0x408, img);
    nvc_m(n, OBJ, 0x40C, 0);
    nvc_sync(n, OBJ, "scaled image");
    nvc_case_end(n, &t);
}

/* C2D121, C2D253, C2D266: SIFC (36h, 76h, 66h) COLOR_FORMAT 5 (X8R8G8B8) into a Y8 surface takes each word as four
   Y8 pixels, as Detonator 30.82's 8-bit desktop sends them (case_ifc_y8 for the IFCs), at 1:1 from (4,4). */
static void
case_sifc_y8(nvc *n, u32 cls)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    u32               i, x, y;
    nvc_case_begin(n, "%02X-sifc-y8-packed", cls);
    nvc_target_init(n, &t, NVC_S_Y8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    if (cls == 0x66)
        nvc_m(n, OBJ, 0x2F8, 1);
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
    nvc_m(n, OBJ, 0x300, 5);
    nvc_m(n, OBJ, 0x304, 4u << 16 | 16);
    nvc_m(n, OBJ, 0x308, 0x00100000u);
    nvc_m(n, OBJ, 0x30C, 0x00100000u);
    nvc_m(n, OBJ, 0x310, 0);
    nvc_m(n, OBJ, 0x314, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x318, (4u << 4) << 16 | (4u << 4));
    for (i = 0; i < 16; i++) {
        u32 word = 0;
        for (x = 0; x < 4; x++)
            word |= ((i * 4 + x) * 13 & 0xFF) << (8 * x);
        nvc_m(n, OBJ, 0x400 + 4 * i, word);
    }
    nvc_sync(n, OBJ, "stretched image");
    for (y = 0; y < 4; y++)
        for (x = 0; x < 16; x++)
            nvc_ref_raw(&t, 4 + (int) x, 4 + (int) y, ((y * 16 + x) * 13) & 0xFF);
    nvc_case_end(n, &t);
}

/* C2D130, C2D272: SIFM (37h, 77h) COLOR_FORMAT 5 (V8YB8U8YA8, YUY2) and 6 (YB8V8YA8U8, UYVY): each pixel with its
   pair's chroma, to RGB by BT.601 in integers, R = (298 (Y - 16) + 409 (V - 128) + 128) >> 8, G with -100 (U - 128)
   - 208 (V - 128), B with 516 (U - 128), clamped (Microsoft's "YUV video subtypes" conversion; no NVIDIA source gives
   the coefficients, so the case allows 3 per component), 1:1 from a 16 x 8 image. */
static u32
yuv_component(int sum)
{
    return sum < 0 ? 0 : (sum >> 8) > 255 ? 255
                                          : (u32) (sum >> 8);
}

static u32
yuv_argb(int yy, int u, int v)
{
    int c = 298 * (yy - 16) + 128, d = u - 128, e = v - 128;
    return 0xFF000000u | yuv_component(c + 409 * e) << 16 | yuv_component(c - 100 * d - 208 * e) << 8 | yuv_component(c + 516 * d);
}

static void
case_sifm_yuv(nvc *n, u32 cls, u32 cf)
{
    const cls_info   *ci = info(cls);
    static nvc_target t;
    nvc_pipe          p;
    u32               img, x, y, pitch = 64;
    nvc_case_begin(n, "%02X-sifm-yuv-c%u", cls, cf);
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 16, 0);
    nvc_target_pattern(n, &t);
    nvc_target_skip_top_byte(&t);
    nvc_pipe_init(&p);
    p.op = copy_op(ci);
    img  = nvc_vram_alloc(n, pitch * 8, 256);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            u32 y0 = 70 + 12 * x + 3 * y, y1 = y0 + 6;
            u32 u = 128 + 20 * ((x + y) % 3) - 20, v = 128 + 25 * ((x + 2 * y) % 3) - 25;
            u32 word = cf == 5 ? v << 24 | y1 << 16 | u << 8 | y0 : y1 << 24 | v << 16 | y0 << 8 | u;
            nvc_vram_write(n, img + y * pitch + 4 * x, &word, 4);
            nvc_ref_plot(&t, &p, 2 + 2 * (int) x, 4 + (int) y, yuv_argb((int) y0, (int) u, (int) v));
            nvc_ref_plot(&t, &p, 3 + 2 * (int) x, 4 + (int) y, yuv_argb((int) y1, (int) u, (int) v));
        }
    t.tolerance = 3;
    t.note      = "BT.601 coefficients are the model's choice (no NVIDIA source gives them)";
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x300, cf);
    nvc_m(n, OBJ, 0x304, copy_op(ci));
    nvc_m(n, OBJ, 0x308, 0);
    nvc_m(n, OBJ, 0x30C, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x310, 4u << 16 | 2);
    nvc_m(n, OBJ, 0x314, 8u << 16 | 16);
    nvc_m(n, OBJ, 0x318, 0x00100000u);
    nvc_m(n, OBJ, 0x31C, 0x00100000u);
    nvc_m(n, OBJ, 0x400, 8u << 16 | 16);
    nvc_m(n, OBJ, 0x404, cls == 0x37 ? pitch : 2u << 16 | pitch);
    nvc_m(n, OBJ, 0x408, img);
    nvc_m(n, OBJ, 0x40C, 0);
    nvc_sync(n, OBJ, "scaled image");
    nvc_case_end(n, &t);
}

/* C2D306, C2D307: 7Bh texels into a swizzled surface. 16-bit texels into a Y8 surface write their low bytes, and
   R5G6B5 texels into a 32-bit surface widen by channels as image pixels do (nvidia-nv15-2d.md, model choices;
   envytools' nv04_pgraph_formats gives 7Bh IFC's format pair). The 8 x 8 upload lands in a 16 x 16 surface there, the
   texels past the first 64 left as they were. */
static void
case_tfc_surface(nvc *n, u32 sfmt)
{
    static nvc_target t;
    const int         wide = sfmt != NVC_S_Y8;
    const u32         lg   = wide ? 4 : 3;
    u32               h, s, x, y, words[32];
    nvc_case_begin(n, wide ? "7B-tfc-texel-size-convert" : "7B-tfc-y8-into-52");
    nvc_target_init(n, &t, sfmt, 64, wide ? 4 : 1, wide ? 0x55555555u : 0x55);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x += 2) {
            u32 a                  = pack_pixel(NVC_K_R5G6B5, image_argb((int) x, (int) y));
            u32 b                  = pack_pixel(NVC_K_R5G6B5, image_argb((int) x + 1, (int) y));
            words[(y * 8 + x) / 2] = a | b << 16;
            if (wide) {
                t.ref[nvc_morton(x, y, lg, lg)]     = nvc_color_argb(NVC_K_R5G6B5, a) & t.compare;
                t.ref[nvc_morton(x + 1, y, lg, lg)] = nvc_color_argb(NVC_K_R5G6B5, b) & t.compare;
            } else {
                t.ref[nvc_morton(x, y, lg, lg)]     = a & 0xFF;
                t.ref[nvc_morton(x + 1, y, lg, lg)] = b & 0xFF;
            }
        }
    s = nvc_object_get(n, 0x52, 0);
    h = nvc_object_get(n, 0x7B, 0);
    if (!s || !h) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_use(n, AUX, s);
    nvc_m(n, AUX, 0x184, n->vram.handle);
    nvc_m(n, AUX, 0x300, lg << 24 | lg << 16 | sfmt);
    nvc_m(n, AUX, 0x304, t.offset);
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, s);
    nvc_m(n, OBJ, 0x2FC, 1);
    nvc_m(n, OBJ, 0x300, 1);
    nvc_m(n, OBJ, 0x304, 0);
    nvc_m(n, OBJ, 0x308, 8u << 16 | 8);
    nvc_m(n, OBJ, 0x30C, 8u << 16 | 0);
    nvc_m(n, OBJ, 0x310, 8u << 16 | 0);
    for (x = 0; x < 32; x += 2) {
        nvc_m(n, OBJ, 0x400 + 8 * (x / 2), words[x]);
        nvc_m(n, OBJ, 0x404 + 8 * (x / 2), words[x + 1]);
    }
    nvc_sync(n, OBJ, "texture upload");
    if (wide)
        t.note = "R5G6B5 texels widened by channels into a 32-bit surface (the model's values, as images convert)";
    nvc_case_end(n, &t);
}

/* C2D313: 9Fh's 10Ch is taken without effect (envytools hwtest pgraph_class_blit.cc gives it no state; no NVIDIA
   driver sends it). */
static void
case_9f_010c(nvc *n)
{
    u32 h;
    nvc_case_begin(n, "9F-mthd-010C");
    h = nvc_object_get(n, 0x9F, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_probe(n, OBJ, 0x10C, 0);
    nvc_case_end(n, 0);
}

/* C2D197, C2D323: a blit whose source and destination overlap with different pitches (source 64 bytes, destination
   128, one base; the 8 x 8 source at (0, 0) spans bytes 0-479, the destination at (2, 1) from byte 136) is walked by
   address as one of equal pitches (nvidia-nv15-2d.md, blits): from the end, the destination starting above the
   source. No pixel reads one the blit wrote, so the destination takes the source as it was: source row j, bytes 64j
   on, is the target's row j / 2 from pixel 16 (j odd) or 0. No source gives the hardware's draw. */
static void
case_blit_overlap_pitch(nvc *n, u32 cls)
{
    static nvc_target t;
    u32               x, y;
    nvc_case_begin(n, "%02X-blit-overlap-pitch", cls);
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    for (y = 0; y < t.h; y++)
        for (x = 0; x < t.w; x++)
            nvc_target_set(n, &t, x, y, y << 16 | x << 8 | 0x5A);
    if (nvc_surf2d(n, SURF, NVC_S_X8R8G8B8, t.pitch, t.offset, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_use(n, SURF, nvc_object_get(n, nvc_surf2d_class(n), 0));
    nvc_m(n, SURF, 0x304, t.pitch << 16 | t.pitch / 2);
    nvc_use(n, OBJ, draw_object(n, cls, 0));
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_m(n, OBJ, 0x300, 0);
    nvc_m(n, OBJ, 0x304, 1u << 16 | 2);
    nvc_m(n, OBJ, 0x308, 8u << 16 | 8);
    nvc_sync(n, OBJ, "blit");
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++)
            t.ref[(1 + y) * t.w + 2 + x] = (y / 2) << 16 | ((y & 1) * 16 + x) << 8 | 0x5A;
    t.note = "the model's walk by address; no source gives an overlapped blit of two pitches";
    nvc_case_end(n, &t);
}

/* VID017, VID034: a DVD draw with a negative IMAGEOUT point (x -2) is clipped at the surface's origin, as SIFM's is
   (nvidia-nv15-2d.md, DVD; envytools' MthdSifmXy stores the point with its clip status). The 8 x 8 output's pixels 0-5
   take the input's pixels 2-7, its pairs 1-3, as the input steps from the point (the model's sampling); nothing lands
   before a row's first pair. */
static void
case_dvd_negative_out(nvc *n, u32 cls)
{
    static nvc_target t, out;
    dvd_args          a;
    u32               h, x, y;
    nvc_case_begin(n, "%02X-dvd-negative-out", cls);
    nvc_target_init(n, &t, NVC_S_Y32, 16, 8, 0x80108010u);
    a.in = nvc_vram_alloc(n, 64 * 8, 256);
    dvd_image(n, a.in, DVD_RAMP, 8, 8);
    h = dvd_object(n, cls);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    out    = t;
    out.w  = 4;
    a.in_w = 8;
    a.in_h = 8;
    a.du = a.dv = 0x100000;
    a.in_point  = 0;
    dvd_overlay_self(&a);
    dvd_out_point = 0x0000FFFEu;
    dvd_draw(n, h, &out, &a);
    dvd_out_point = 0;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 3; x++)
            t.ref[y * t.w + x] = dvd_pair(DVD_RAMP, x + 1, y);
    nvc_case_end(n, &t);
}

/* M2M011, M2M013, M2M014: a transfer's record goes to notifier 1 of the M2MF's notifier DMA (envytools hwtest
   MthdM2mfTrigger; nvidia-nv15-2d.md, M2MF): status 0 for a copy, with BUFFER_NOTIFY bit 0 the PGRAPH interrupt as
   well, which the RM acknowledges; 4000h for a DMA fault on the NV10 family (OFFSET_OUT past the DMA's limit). On the
   TNT and TNT2 the fault is a PGRAPH error (NSOURCE DMA_W_PROTECTION, rnndb's nv4_pgraph.xml) with no record, so the
   case runs where the RM lets the channel go on after an error. */
static void
case_m2mf_record(nvc *n, int fault)
{
    static nvc_target t;
    volatile u8      *rec = n->notify.cpu + 0x10;
    u32               h, src, words[8], x, y, status;
    u8                bytes[64];
    nvc_case_begin(n, fault ? "39-m2mf-limit-fault" : "39-m2mf-buffer-notify");
    if (fault && n->chip < 0x10 && !acks_data_errors(n)) {
        nvc_case_skip(n, "this RM stops the channel after a PGRAPH error");
        return;
    }
    nvc_target_init(n, &t, NVC_S_Y8, 32, 8, 0x11);
    for (x = 0; x < sizeof(bytes); x++)
        bytes[x] = (u8) (x * 11 + 5);
    src = nvc_vram_alloc(n, sizeof(bytes), 64);
    nvc_vram_write(n, src, bytes, sizeof(bytes));
    h = nvc_object_get(n, 0x39, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, AUX, h);
    nvc_m(n, AUX, 0x184, n->vram.handle);
    nvc_m(n, AUX, 0x188, n->vram.handle);
    words[0] = src;
    words[1] = fault ? n->vram.size + 0x10000 : t.offset + t.pitch + 2;
    words[2] = 16;
    words[3] = fault ? 16 : t.pitch;
    words[4] = 16;
    words[5] = 4;
    words[6] = 0x101;
    words[7] = fault ? 0 : 1;
    if (!n->skipping) {
        *(volatile u32 *) (rec + 8)    = 0xFFFFFFFFu;
        *(volatile u16 *) (rec + 0x0E) = 0xFFFF;
    }
    nvc_mv(n, AUX, 0x30C, words, 8);
    if (fault && n->chip < 0x10)
        sync_data_error(n, AUX, "copy past the limit");
    else
        nvc_sync(n, AUX, fault ? "copy past the limit" : "copy");
    status = n->skipping ? 0 : *(volatile u16 *) (rec + 0x0E);
    if (!fault) {
        nvc_check(n, status == 0, "notifier 1, the transfer's record: status 0 (got %04X)", status);
        for (y = 0; y < 4; y++)
            for (x = 0; x < 16; x++)
                nvc_ref_raw(&t, 2 + (int) x, 1 + (int) y, bytes[y * 16 + x]);
    } else if (n->chip >= 0x10) {
        nvc_check(n, status == 0x4000, "notifier 1 for the DMA fault: status 4000h (got %04X)", status);
    } else {
        nvc_check(n, n->skipping || status == 0xFFFF, "notifier 1 for the DMA fault: no record (got %04X)", status);
    }
    nvc_case_end(n, &t);
}

/* M2M012: a transfer without its input and output DMA is a state error and copies nothing (envytools hwtest
   MthdM2mfTrigger). A second M2MF object, its 184h and 188h never sent. */
static void
case_m2mf_no_dma(nvc *n)
{
    static nvc_target t;
    u32               h, words[8];
    nvc_case_begin(n, "39-m2mf-no-dma-error");
    nvc_target_init(n, &t, NVC_S_Y8, 32, 8, 0x11);
    h = nvc_object_get(n, 0x39, 1);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, AUX, h);
    words[0] = nvc_vram_alloc(n, 64, 64);
    words[1] = t.offset + t.pitch + 2;
    words[2] = 16;
    words[3] = t.pitch;
    words[4] = 16;
    words[5] = 4;
    words[6] = 0x101;
    words[7] = 0;
    nvc_mv(n, AUX, 0x30C, words, 8);
    sync_data_error(n, AUX, "copy");
    nvc_case_end(n, &t);
}

/* C2D331: OPERATION 6 and 7 are data errors, stored; a rectangle then leaves the destination as it is (envytools
   hwtest MthdOperation; nvidia-nv15-2d.md, model choices). */
static void
case_rect_bad_op(nvc *n, u32 op)
{
    static nvc_target t;
    nvc_case_begin(n, "5E-rect-op%u-error", op);
    if (n->chip < 5) {
        /* envytools' MthdOperation is supported from NV5: on the TNT 2FCh is ILLEGAL and the RM's software method
           decides (3.68's draws the rectangle) */
        nvc_case_skip(n, "02FCh is ILLEGAL on the TNT: the RM's software method decides");
        return;
    }
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (surfaces(n, info(0x5E), &t, t.offset) || !draw_object(n, 0x5E, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, op);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x00FFFF00u);
    nvc_m(n, OBJ, 0x400, 5u << 16 | 4);
    nvc_m(n, OBJ, 0x404, 18u << 16 | 20);
    sync_data_error(n, OBJ, "rect");
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_case_end(n, &t);
}

/* ---- the RM's 7Ah and 67h (software methods; sw_method, sw_step) ---- */

/* Methods below 200h on 3.68, 5.32 and 6.50 write no record (their notifyMethodComplete), so there they go unarmed and
   a GET_OFFSET (2FCh) after them confirms the RM got that far; 29.57 and the 71.x RMs record every method but 104h
   and 180h. */
static int
sw_any(nvc *n, u32 mthd, u32 data)
{
    if (mthd >= 0x200 || n->driver[0] == '7')
        return sw_step(n, mthd, data);
    nvc_m(n, OBJ, mthd, data);
    nvc_log(n, "  step %04X=%08X unarmed (the RM records no method below 200h)", mthd, data);
    return sw_step(n, 0x2FC, 0);
}

/* VID042, VID051, VID054-VID056: COLOR_KEY of buffer 0 (45Ch), a kick with FORMAT bit 31, whose buffer record the RM
   writes into notifier 1 (NV07A_NOTIFIERS_SET_OVERLAY(0)) from the PVIDEO interrupt after the buffer is shown, then
   SET_POINT_OUT_NOW (500h), LUMINANCE (504h) and CHROMINANCE (508h) of both buffers (class07ASetOverlayPointOutNow,
   class07ASetOverlayValues). */
static void
case_overlay_key_now(nvc *n)
{
    volatile u8 *rec;
    nvc_case_begin(n, "7A-key-and-now");
    if (!sw_object(n, 0x7A)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    rec = sw_notes(n)->cpu + 0x10;
    if (!overlay_buffer(n) && !n->case_methods) {
        sw_step(n, 0x45C, 0x00FF00FFu);
        if (!n->skipping)
            *(volatile u16 *) (rec + 0x0E) = 0xFFFF;
        if (!n->case_methods && !overlay_kick(n, overlay_format | 0x80000000u, 1000, "kick with the buffer notify")) {
            u32 start = plat_ms(), status = 0xFFFF;
            while (!n->skipping && plat_ms() - start < 1000 && (status = *(volatile u16 *) (rec + 0x0E)) == 0xFFFF)
                plat_pause();
            nvc_check(n, status == 0, "buffer 0's record (notifier 1) after FORMAT bit 31: status %04X", status);
        }
        if (!n->case_methods) {
            sw_step(n, 0x500, 40u << 16 | 32);
            sw_step(n, 0x504, 0x00001000u);
            sw_step(n, 0x508, 0x00001000u);
        }
        sw_method(n, 0x120, 0);
    }
    nvc_case_end(n, 0);
}

/* VID037: SET_CONTEXT_DMA_NOTIFIES (180h) right after a kick, inside the frame the buffer is the hardware's, then a
   GET_OFFSET. The 71.x RMs refuse the 180h, so the record comes through the notifier DMA bound before. The RMs before
   them take it: 29.57's class07ASetNotifyCtxDma refuses only while a NOTIFY is pending, and its class07aMethod_NV10
   only while a buffer's State is set, which no 7Ah method sets (class 47h's stop does); 6.50's two handlers are the
   same, and its trace shows the record in the DMA the 180h named. 180h goes unarmed; on those RMs the notifier DMA
   is put back before the stop. */
static void
case_overlay_notify_busy(nvc *n)
{
    nvc_mem *other, *record;
    int      taken = n->driver[0] != '7';
    nvc_case_begin(n, "7A-notify-dma-busy");
    if (!n->sys.size) {
        nvc_case_skip(n, "one memory DMA only: no second notifier DMA");
        return;
    }
    if (!sw_object(n, 0x7A)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    other  = sw_notes(n) == &n->sys ? &n->vram : &n->sys;
    record = taken ? other : sw_notes(n);
    if (!overlay_buffer(n) && !n->case_methods && !overlay_kick(n, overlay_format, 1000, "kick")) {
        int r;
        nvc_m(n, OBJ, 0x180, other->handle);
        r = sw_method_in(n, record, 0x2FC, 0);
        nvc_check(n, r == 0, "GET_OFFSET's record in the notifier DMA %s (got %d)",
                  taken ? "the busy 180h named" : "bound before the busy 180h", r);
        if (taken)
            nvc_m(n, OBJ, 0x180, sw_notes(n)->handle);
        sw_method(n, 0x120, 0);
    }
    nvc_case_end(n, 0);
}

/* VID052: FORMAT bit 0 (planar) on a kick: no source shows the overlay it draws (not modelled: nothing shown), so the
   case asserts only that the RM takes the kick and logs its status. */
static void
case_overlay_planar(nvc *n)
{
    nvc_case_begin(n, "7A-planar");
    if (!sw_object(n, 0x7A)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    if (!overlay_buffer(n) && !n->case_methods)
        overlay_kick(n, overlay_format | 1, 1000, "planar kick");
    sw_method(n, 0x120, 0);
    nvc_case_end(n, 0);
}

/* SW003-SW019: 67h's methods as the Win98 71.84 RM's own client sends them (its trace: 184h-198h the frame-buffer
   DMA, SET_IMAGE 0 and 10000800h, SET_LUT 0 and 0, SET_DAC 800x600 words), each checked by the RM's record:
   class067SetImageValues, class046SetLUTValues, class067SetCursorImageValues (cursor 32 x 32, format 1, offset 1 KiB
   aligned) and the stops. */
#define SW_CURSOR 0xC0000000u /* step data: the cursor image's offset */
#define SW_LUT    0xC0000001u /* step data: the palette's offset */

static void
case_67(nvc *n, const char *name, const u32 (*steps)[2], unsigned count, unsigned old)
{
    u32 cursor, lut, word, i;
    nvc_case_begin(n, "67-%s", name);
    if (rm_answers_otherwise(n, old))
        return;
    if (!sw_object(n, 0x67)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    /* a transparent 32 x 32 cursor (A1R5G5B5 0) and an identity palette, after the notifier memory sw_object took */
    cursor = nvc_vram_alloc(n, 32 * 32 * 2, 1024);
    lut    = nvc_vram_alloc(n, 256 * 4, 1024);
    if (!n->skipping) {
        for (i = 0; i < 256; i++) {
            word = i * 0x010101u;
            nvc_vram_write(n, lut + 4 * i, &word, 4);
        }
        word = 0;
        for (i = 0; i < 32 * 32 / 2; i++)
            nvc_vram_write(n, cursor + 4 * i, &word, 4);
    }
    for (i = 0; i < count && !n->case_methods; i++)
        sw_any(n, steps[i][0], steps[i][1] == SW_CURSOR ? cursor : steps[i][1] == SW_LUT ? lut
                                                                                         : steps[i][1]);
    nvc_case_end(n, 0);
}

static void
s_mx67(nvc *n, int phase)
{
    if (phase != 1 || n->chip < 0x10)
        return;
    {
        const u32 binds[6][2] = {
            { 0x184, n->vram.handle },
            { 0x188, n->vram.handle },
            { 0x18C, n->vram.handle },
            { 0x190, n->vram.handle },
            { 0x194, n->vram.handle },
            { 0x198, n->vram.handle }
        };
        const u32 get[1][2] = {
            { 0x2FC, 0 }
        };
        const u32 point[1][2] = {
            { 0x330, 100u << 16 | 100 }
        };
        const u32 ctl[1][2] = {
            { 0x334, sw_notes(n)->handle }
        };
        const u32 cur[3][2] = {
            { 0x194, n->vram.handle           },
            { 0x320, SW_CURSOR                },
            { 0x324, 1u << 16 | 32u << 8 | 32 }
        };
        const u32 lu[3][2] = {
            { 0x18C, n->vram.handle },
            { 0x310, SW_LUT         },
            { 0x314, 0              }
        };
        const u32 img[3][2] = {
            { 0x184, n->vram.handle },
            { 0x300, 0              },
            { 0x304, 0x10000800u    }
        };
        const u32 stop_cur[1][2] = {
            { 0x118, 0 }
        },
                  stop_lut[1][2] = { { 0x110, 0 } };
        const u32 stop_img[1][2] = {
            { 0x108, 0 }
        },
                  stop_dac[1][2] = { { 0x120, 0 } };
        const u32 dac[8][2]      = {
            { 0x340, 0x02580320u },
            { 0x344, 0x01200320u },
            { 0x348, 0x00580358u },
            { 0x34C, 0x002B0258u },
            { 0x350, 0x00030259u },
            { 0x354, 0x02830440u },
            { 0x358, 0x000020CBu },
            { 0x35C, 0x10010004u }
        };
        const u32 dac_pan[9][2] = {
            { 0x340, 0x02580320u },
            { 0x344, 0x01200320u },
            { 0x348, 0x00580358u },
            { 0x34C, 0x002B0258u },
            { 0x350, 0x00030259u },
            { 0x354, 0x02830440u },
            { 0x358, 0x000020CBu },
            { 0x35C, 0x10010004u },
            { 0x220, 0           }
        };
        case_67(n, "dma-binds", binds, 6, 0);
        case_67(n, "get-offset", get, 1, 0);
        case_67(n, "cursor-point", point, 1, 0);
        if (n->driver[0] == '7')
            case_67(n, "cursor-dma", ctl, 1, 0);
        case_67(n, "cursor-image", cur, 3, 0);
        case_67(n, "lut", lu, 3, 0);
        case_67(n, "image", img, 3, 1);
        case_67(n, "stop-cursor", stop_cur, 1, 0);
        case_67(n, "stop-lut", stop_lut, 1, 0);
        case_67(n, "stop-image", stop_img, 1, 0);
        case_67(n, "stop-dac", stop_dac, 1, 0);
        /* 3.68 to 6.50's 67h lacks 220h and 334h (6.50 answers 0114h); 29.57 and the 71.x RMs take them
           (class046SetPanOffset, class046SetCtxDmaCursorControl: a mapped DMA of at least 18h bytes). Pan goes
           after a SET_DAC the RM took, on the same object: 71.86's pan handler reads the head's mode, which no mode
           set has filled on a console without X, and faults in its interrupt bottom half (a kernel panic, 2D matrix
           runs); 71.89 on a fresh object restarts XP. The steps stop at the first the RM refuses. */
        case_67(n, "dac", dac, 8, 2);
        if (n->driver[0] == '7')
            case_67(n, "pan", dac_pan, 9, 0);
    }
}

/* ---- NV1-style rows (suite mxnv1, a boot of its own) ---- */

/* C2D068, C2D072: 5Ah and 5Bh take a DMA into slot 2 or 3 (envytools hwtest MthdDmaSurf); the RMs give one of the two
   per channel. */
static void
case_surf3d_dma(nvc *n, u32 cls)
{
    u32 h;
    nvc_case_begin(n, "%02X-dma", cls);
    nvc_object_free(n, cls == 0x5A ? 0x5B : 0x5A);
    h = nvc_object_get(n, cls, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, SURF, h);
    nvc_probe(n, SURF, 0x184, n->vram.handle);
    nvc_probe(n, SURF, 0x30C, 0);
    nvc_case_end(n, 0);
}

/* C2D080: 58h FORMAT 5 is a data error and selects no format, so a 1Eh rectangle draws nothing (envytools hwtest
   MthdSurfFormat, NV3 kind). */
static void
case_nv1_format_error(nvc *n)
{
    static nvc_target t;
    nvc_case_begin(n, "58-format-error");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (surfaces(n, info(0x1E), &t, t.offset) || !draw_object(n, 0x1E, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_use(n, SURF, nvc_object_get(n, 0x58, 0));
    nvc_m(n, SURF, 0x300, 5);
    nvc_use(n, OBJ, draw_object(n, 0x1E, 0));
    nvc_m(n, OBJ, 0x2FC, 0);
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x00FFFF00u);
    nvc_m(n, OBJ, 0x400, 5u << 16 | 4);
    nvc_m(n, OBJ, 0x404, 18u << 16 | 20);
    sync_data_error(n, OBJ, "rect");
    nvc_case_end(n, &t);
}

/* C2D325, CMN033: SRCCOPY_AND (operation 0) drops the source pixels of alpha 0 of an image and of a blit from an
   A8R8G8B8 surface (envytools' class list: 64h, "source copy with 0-alpha discard"); IFC's own op-0 cases are in
   its suites. Every source here has alpha-0 pixels. */
static void
s_and0(nvc *n, int phase)
{
    if (phase != 1)
        return;
    copy_and = 1;
    case_blit(n, 0x5F, NVC_S_A8R8G8B8, 0, 0xCC, 0);
    case_blit(n, 0x5F, NVC_S_A8R8G8B8, 3, 0xCC, 0);
    case_sifc(n, 0x76, NVC_S_X8R8G8B8, 4);
    case_sifc(n, 0x76, NVC_S_R5G6B5, 2);
    case_sifm(n, 0x77, NVC_S_X8R8G8B8, 3, 1, 0);
    case_sifm(n, 0x77, NVC_S_R5G6B5, 1, 1, 0);
    case_sifm(n, 0x77, NVC_S_X8R8G8B8, 3, 2, 0);
    if (n->chip < 0x10)
        case_iifc(n, 0x60, NVC_S_X8R8G8B8, 4);
    if (n->chip >= 5)
        case_iifc(n, 0x64, NVC_S_X8R8G8B8, 4);
    copy_and = 0;
}
static void
s_mxnv1(nvc *n, int phase)
{
    if (phase != 1)
        return;
    /* C2D106: 1Eh's colour format 4 (X16Y16) into a Y16 surface takes the low 16 bits */
    case_rect(n, 0x1E, NVC_S_Y16, 4, 0, 0xCC, 0);
    case_ifc_y8(n, 0x21);  /* C2D114 */
    case_sifc_y8(n, 0x36); /* C2D121 */
    case_sifm_yuv(n, 0x37, 5);
    case_sifm_yuv(n, 0x37, 6);
    case_surf3d_dma(n, 0x5A);
    case_surf3d_dma(n, 0x5B);
    if (acks_data_errors(n))
        case_nv1_format_error(n);
}

/* ---- surfaces alone and the RMs' own classes (suites surf-alone, nvc2d) ----

   The RMs after 3.68 give one of 58h and 59h and one of 5Ah and 5Bh per channel, and refuse 58h and 59h in a channel
   that holds 42h or 62h: the surface cases run in a fresh second channel. */

/* C2D064-C2D067: 59h, the NV1-style source surface, alone (the RMs grant it without 58h): DMA, FORMAT, PITCH and
   OFFSET, then a NOP with a notify. */
static void
case_59_alone(nvc *n)
{
    u32 h;
    nvc_case_begin(n, "59-alone");
    if (nvc_fresh_channel(n)) {
        nvc_case_skip(n, "no second channel");
        return;
    }
    h = nvc_object_get(n, 0x59, 0);
    if (h) {
        nvc_use(n, SRC, h);
        nvc_m(n, SRC, 0x184, n->vram.handle);
        nvc_m(n, SRC, 0x300, nv1_surface_format(NVC_S_X8R8G8B8));
        nvc_m(n, SRC, 0x308, 128);
        nvc_m(n, SRC, 0x30C, 0x1000);
        nvc_sync(n, SRC, "surface");
    }
    nvc_channel(n, 0);
    if (!h)
        nvc_case_skip(n, "class refused");
    else
        nvc_case_end(n, 0);
}

/* C2D069, C2D070, C2D073, C2D074: 5Ah (colour) or 5Bh (zeta) alone: FORMAT and a valid PITCH, synced; then, where the
   RM acknowledges a data error, a PITCH with bits outside 12:4 (envytools hwtest MthdSurfPitch). */
static void
case_surf3d_format_pitch(nvc *n, u32 cls)
{
    u32 h;
    nvc_case_begin(n, "%02X-format-pitch", cls);
    if (nvc_fresh_channel(n)) {
        nvc_case_skip(n, "no second channel");
        return;
    }
    h = nvc_object_get(n, cls, 0);
    if (h) {
        nvc_use(n, SURF, h);
        nvc_m(n, SURF, 0x184, n->vram.handle);
        nvc_m(n, SURF, 0x300, nv1_surface_format(cls == 0x5A ? NVC_S_X1R5G5B5 : NVC_S_Y16));
        nvc_m(n, SURF, 0x308, 64);
        nvc_m(n, SURF, 0x30C, 0);
        nvc_sync(n, SURF, "format and pitch");
        if (acks_data_errors(n)) {
            nvc_m(n, SURF, 0x308, 0x2008);
            sync_data_error(n, SURF, "pitch 2008h");
        }
    }
    nvc_channel(n, 0);
    if (!h)
        nvc_case_skip(n, "class refused");
    else
        nvc_case_end(n, 0);
}

/* PFI049: on the TNT 7Ah is the RM's own class (3.68 grants it; 71.84, 6.50 and 72.14 refuse it), so the puller
   hands its methods to the RM (CACHE_ERROR, PULL0 bit 8) and the RM runs them: GET_OFFSET (2FCh) fills notifier 0. */
static void
case_7a_sw_tnt(nvc *n)
{
    nvc_case_begin(n, "7A-sw-tnt");
    if (!sw_object(n, 0x7A)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    sw_step(n, 0x2FC, 0);
    nvc_case_end(n, 0);
}

static void
s_surf_alone(nvc *n, int phase)
{
    if (phase)
        return;
    case_59_alone(n);
    case_surf3d_format_pitch(n, 0x5A);
    case_surf3d_format_pitch(n, 0x5B);
    nvc_channel_close(n, 1);
}

static void
s_nvc2d(nvc *n, int phase)
{
    if (phase == 0)
        case_ifc_y8(n, 0x61); /* C2D225 */
    else if (n->chip < 0x10)
        case_7a_sw_tnt(n);
}

/* ---- suites ---- */

static void
s_mx2d(nvc *n, int phase)
{
    if (phase != 1)
        return;
    case_color_pattern(n, 0, NVC_S_X8R8G8B8);
    case_color_pattern(n, 1, NVC_S_R5G6B5);
    case_color_pattern(n, 1, NVC_S_X8R8G8B8);
    case_color_pattern(n, 2, NVC_S_X1R5G5B5);
    case_color_pattern(n, 2, NVC_S_X8R8G8B8);
    case_rect(n, 0x5E, NVC_S_Y16, 3, 3, 0xCC, 0); /* C2D045 */
    case_rect(n, 0x5E, NVC_S_Y32, 3, 3, 0xCC, 0); /* C2D048 */
    case_surface_format(n, 0x0C);
    case_surface_format(n, 0x0D);
    case_rect_y32_past_pitch(n);
    case_swizzled_sifm(n);
    case_sifc_y8(n, 0x76);
    if (n->chip >= 5)
        case_sifc_y8(n, 0x66);
    case_sifm_yuv(n, 0x77, 5);
    case_sifm_yuv(n, 0x77, 6);
    if (n->chip >= 0x10)
        case_tfc_surface(n, NVC_S_Y8);
    if (n->chip >= 0x15)
        case_9f_010c(n);
    case_m2mf_record(n, 0);
    /* C2D202, C2D212, C2D229, C2D237, C2D257, C2D285, C2D294, C2D301: COLOR_CONVERSION 0 (DITHER) */
    conversion = 0;
    if (n->chip < 0x10)
        case_iifc(n, 0x60, NVC_S_R5G6B5, 1);
    if (n->chip >= 5) {
        case_iifc(n, 0x64, NVC_S_R5G6B5, 1);
        case_ifc(n, 0x65, NVC_S_R5G6B5, 4, 3, 0xCC, 0);
        case_sifc(n, 0x66, NVC_S_R5G6B5, 4);
        case_sifm(n, 0x63, NVC_S_R5G6B5, 3, 1, 0);
    }
    if (n->chip >= 0x10) {
        case_ifc(n, 0x8A, NVC_S_R5G6B5, 4, 3, 0xCC, 0);
        case_sifm(n, 0x89, NVC_S_R5G6B5, 3, 1, 0);
        case_tfc(n, 0x7B, 0x52);
    }
    conversion = 1;
}

/* C2D140, C2D163, C2D173, C2D200, C2D210, C2D243, C2D255, C2D268, C2D283, C2D292: each class's case drawn with the
   inputs of operations 1 (pattern, ROP, clip), 2 (beta), 4 (BETA4) and, where the class takes one, a colour key. */
static void
bind_case(nvc *n, u32 cls)
{
    switch (cls) {
        case 0x4A:
            case_gdi(n, cls, NVC_S_R5G6B5, 0, 3, 2);
            break;
        case 0x5C:
            case_line(n, cls, NVC_S_R5G6B5, 0);
            break;
        case 0x5D:
            case_triangle(n, cls, NVC_S_R5G6B5, 0);
            break;
        case 0x60:
        case 0x64:
            case_iifc(n, cls, NVC_S_R5G6B5, 1);
            break;
        case 0x76:
        case 0x66:
            case_sifc(n, cls, NVC_S_R5G6B5, 1);
            break;
        default:
            case_sifm(n, cls, NVC_S_R5G6B5, 7, 1, 0);
            break;
    }
}

static void
s_mxbind(nvc *n, int phase)
{
    static const u32 cls[10] = { 0x4A, 0x5C, 0x5D, 0x60, 0x64, 0x76, 0x66, 0x77, 0x63, 0x89 };
    static const u32 ops[3]  = { 1, 2, 4 };
    unsigned         i, k;
    if (phase != 1)
        return;
    for (i = 0; i < 10; i++) {
        if ((cls[i] == 0x64 || cls[i] == 0x66) && n->chip < 5)
            continue;
        if ((cls[i] == 0x63 || cls[i] == 0x89) && n->chip < 0x10)
            continue;
        for (k = 0; k < 3; k++) {
            bind_op = ops[k];
            bind_case(n, cls[i]);
        }
        if (info(cls[i])->key) {
            bind_op  = 3;
            bind_key = 1;
            bind_case(n, cls[i]);
            bind_key = 0;
        }
        bind_op = 0;
    }
}

static void
s_mx7a(nvc *n, int phase)
{
    if (phase != 1 || n->chip < 0x10)
        return;
    case_overlay_key_now(n);
    case_overlay_notify_busy(n);
    case_overlay_planar(n);
}

static void
s_mxerr(nvc *n, int phase)
{
    if (phase != 1 || !acks_data_errors(n))
        return;
    case_surface_format(n, 0x17); /* C2D050 */
    case_rect_bad_op(n, 6);
    case_rect_bad_op(n, 7);
    case_m2mf_no_dma(n);
}

static void
s_mxhold(nvc *n, int phase)
{
    if (phase != 1)
        return;
    case_blit_overlap_pitch(n, 0x5F);
    if (n->chip >= 0x15)
        case_blit_overlap_pitch(n, 0x9F);
    if (n->chip >= 0x10)
        case_tfc_surface(n, NVC_S_X8R8G8B8);
    case_dvd_negative_out(n, 0x38);
    if (n->chip >= 0x10)
        case_dvd_negative_out(n, 0x88);
    case_m2mf_record(n, 1);
}

static void
s_m2mf_format(nvc *n, int phase)
{
    if (phase == 0) {
        case_m2mf_format(n, 0x0201, 0, "luma-into-yuy2");
        case_m2mf_format(n, 0x0401, 1, "chroma-into-yuy2");
        case_m2mf_format(n, 0x0102, 0, "luma-from-yuy2");
    }
    /* vppColourControl runs on the TNT and TNT2 only. */
    if (phase == (n->chip >= 0x10))
        case_m2mf_format(n, 0x0202, 1, "chroma-copy");
}
static void
s_key8(nvc *n, int phase)
{
    if (phase)
        return;
    case_blit_key8(n, 0x5F);
    if (n->chip >= 0x15)
        case_blit_key8(n, 0x9F);
}
static void
s_sifc_mirror(nvc *n, int phase)
{
    u32 cls = n->chip >= 5 ? 0x66 : 0x76;
    if (phase == 0) {
        case_sifc_mirror(n, cls, NVC_S_R5G6B5, 2);
        case_sifc_mirror(n, cls, NVC_S_R5G6B5, 4);
        case_sifc_mirror(n, cls, NVC_S_R5G6B5, 6);
        case_sifc_mirror(n, cls, NVC_S_X8R8G8B8, 6);
    } else if (n->chip >= 5) {
        /* 76h on the later chips, whose 66h colour conversion the TNT2's later RMs reach without word A bit 25 */
        case_sifc_mirror(n, 0x76, NVC_S_R5G6B5, 2);
        case_sifc_mirror(n, 0x76, NVC_S_R5G6B5, 6);
    }
}
static void
s_dvd_drv(nvc *n, int phase)
{
    /* NVIDIA's drivers draw with 38h on every chip and bind 88h only. */
    u32 cls = phase ? 0x88 : 0x38;
    if (phase && n->chip < 0x10)
        return;
    case_dvd_prescale(n, cls);
    case_dvd_subpicture(n, cls, 1, 0);
    case_dvd_subpicture(n, cls, 1, 0xFF);
    case_dvd_subpicture(n, cls, 2, 0);
    case_dvd_subpicture(n, cls, 2, 0xF);
    case_dvd_bob(n, cls, 0xFFFCFFF8u);
    case_dvd_bob(n, cls, 0x0004FFF8u);
}
static void
s_text(nvc *n, int phase)
{
    /* phase 0: phase 1 runs the 1Eh suite first, whose 58h keeps 62h out of the channel */
    if (phase == 0) {
        case_text(n, NVC_S_R5G6B5, 0);
        case_text(n, NVC_S_X8R8G8B8, 0);
        case_text(n, NVC_S_R5G6B5, 1);
    }
}
static void
s_beta12(nvc *n, int phase)
{
    static const u32 betas[2] = { 0x20000000u, 0x60000000u };
    unsigned         i;
    if (phase != 1)
        return;
    /* 1Eh only: its NV1 surface (58h) and 5Eh's 62h do not share a channel (the RM refuses the second with 6) */
    for (i = 0; i < 2; i++) {
        case_rect_beta(n, 0x1E, NVC_S_X1R5G5B5, betas[i]);
        case_rect_beta(n, 0x1E, NVC_S_X8R8G8B8, betas[i]);
    }
    /* C2D017: a negative BETA_1D31 stores 0 (envytools hwtest MthdBeta), so BLEND_AND leaves the destination */
    case_rect_beta(n, 0x1E, NVC_S_X8R8G8B8, 0xC0000000u);
}
static void
s_67_notify(nvc *n, int phase)
{
    if (phase == 1 && n->chip >= 0x10)
        case_lut_cursor_notify(n);
}
static void
s_9f_flip(nvc *n, int phase)
{
    if (phase == 0 && n->chip >= 0x15)
        case_flip_wait(n);
}
static void
s_7a_stop(nvc *n, int phase)
{
    if (phase == 1 && n->chip >= 0x10)
        case_overlay_stop_once(n);
}

const nvc_suite nvc_suites_2d[] = {
    { "context",     s_context     },
    { "5E",          s_5e          },
    { "44",          s_pattern     },
    { "5C",          s_5c          },
    { "5D",          s_5d          },
    { "5F",          s_5f          },
    { "9F",          s_9f          },
    { "61",          s_61          },
    { "65",          s_65          },
    { "8A",          s_8a          },
    { "60",          s_iifc        },
    { "66",          s_sifc        },
    { "77",          s_sifm        },
    { "4A",          s_4a          },
    { "7B",          s_tfc         },
    { "39",          s_m2mf        },
    { "38",          s_38          },
    { "88",          s_88          },
    { "4B",          s_4b          },
    { "12",          s_12          },
    { "17",          s_17          },
    { "1E",          s_1e          },
    { "1C",          s_1c          },
    { "1D",          s_1d          },
    { "1F",          s_1f          },
    { "21",          s_21          },
    { "36",          s_36          },
    { "37",          s_37          },
    { "ops",         s_ops         },
    { "alias",       s_alias       },
    { "39fmt",       s_m2mf_format },
    { "5Fkey8",      s_key8        },
    { "sifc-mirror", s_sifc_mirror },
    { "dvd-drv",     s_dvd_drv     },
    { "4Atext",      s_text        },
    { "12beta",      s_beta12      },
    { "67notify",    s_67_notify   },
    { "9Fflip",      s_9f_flip     },
    { "7Astop",      s_7a_stop     },
    { "mx2d",        s_mx2d        },
    { "mxbind",      s_mxbind      },
    { "mx7a",        s_mx7a        },
    { "mx67",        s_mx67        },
    { "mxerr",       s_mxerr       },
    { "mxhold",      s_mxhold      },
    { "mxnv1",       s_mxnv1       },
    { "and0",        s_and0        },
    { "surf-alone",  s_surf_alone  },
    { "nvc2d",       s_nvc2d       },
    { 0,             0             }
};
