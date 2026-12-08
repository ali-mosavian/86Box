/* SPDX-License-Identifier: GPL-2.0-or-later */
/* 2D class scripts. Method numbers, formats and the expected pixels come from doc/hardware/nvidia-nv15-2d.md (class
   tables, color formats, operations, ROP3, patterns, clipping, lines, triangles, images); NV3 surfaces and the
   NV1/NV3-style classes follow the same chapter's NV1/NV3-style rows. */
#include "nvclass.h"

#define OBJ  0 /* the drawing object */
#define SURF 1 /* 2D surface pair, or the NV1-style destination surface */
#define CTX  2 /* context objects while they are set up */
#define SRC  3 /* NV1-style source surface */
#define AUX  4 /* swizzled surface, M2MF */

enum { W_CLIP = 1, W_PAT = 2, W_ROP = 4, W_BETA = 8, W_BETA4 = 16, W_KEY = 32 };

typedef struct cls_info {
    u8  cls;
    u8  nv1; /* NV1/NV3 style: 58h/59h surfaces, 17h chroma, 18h pattern, operations 0-2 */
    u16 clip, pat, rop, beta, beta4, surf, key, src;
} cls_info;

static const cls_info classes[] = {
    /* cls  nv1 clip   pat    rop    beta   beta4  surf   key    src */
    { 0x5C, 0, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x5D, 0, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x5E, 0, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x4A, 0, 0,     0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x5F, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x9F, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x61, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x65, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x8A, 0, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x184, 0 },
    { 0x60, 0, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x1A0, 0x188, 0 },
    { 0x64, 0, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x1A0, 0x188, 0 },
    { 0x76, 0, 0,     0x188, 0x18C, 0x190, 0x194, 0x198, 0x184, 0 },
    { 0x66, 0, 0,     0x188, 0x18C, 0x190, 0x194, 0x198, 0x184, 0 },
    { 0x77, 0, 0,     0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x63, 0, 0,     0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x89, 0, 0,     0x188, 0x18C, 0x190, 0x194, 0x198, 0,     0 },
    { 0x1C, 1, 0x184, 0x188, 0x18C, 0x190, 0,     0x194, 0,     0 },
    { 0x1D, 1, 0x184, 0x188, 0x18C, 0x190, 0,     0x194, 0,     0 },
    { 0x1E, 1, 0x184, 0x188, 0x18C, 0x190, 0,     0x194, 0,     0 },
    { 0x1F, 1, 0x188, 0x18C, 0x190, 0x194, 0,     0x19C, 0x184, 0x198 },
    { 0x21, 1, 0x188, 0x18C, 0x190, 0x194, 0,     0x198, 0x184, 0 },
    { 0x36, 1, 0,     0x188, 0x18C, 0x190, 0,     0x194, 0x184, 0 },
    { 0x37, 1, 0,     0x188, 0x18C, 0x190, 0,     0x194, 0,     0 },
    { 0x4B, 1, 0,     0x184, 0x188, 0x18C, 0,     0x190, 0,     0 },
    { 0 }
};

static const cls_info *info(u32 cls)
{
    const cls_info *c;
    for (c = classes; c->cls; c++)
        if (c->cls == cls)
            return c;
    return 0;
}

/* The plain copy: SRCCOPY (3), or SRCCOPY_AND (0) on the NV1-style classes, which take operations 0-2 only (NV4's
   RMs after 3.68 stop the channel on 3); it copies an opaque source the same. */
static u32 copy_op(const cls_info *ci)
{
    return ci->nv1 ? 0 : 3;
}

/* NV1/NV3-style classes are what NVIDIA's drivers use on the RIVA 128 and nothing uses them later. */
static int nv1_phase(const nvc *n)
{
    return n->chip == 3 ? 0 : 1;
}

/* ---- context objects ---- */

static void ctx_rop(nvc *n, nvc_pipe *p, u32 rop)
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
static void ctx_pattern(nvc *n, nvc_pipe *p, u32 cls, u32 sfmt, u32 c0, u32 c1)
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

static void ctx_clip(nvc *n, nvc_pipe *p, int x, int y, int w, int h)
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

static void ctx_key(nvc *n, nvc_pipe *p, u32 cls, u32 argb)
{
    u32 h = nvc_object_get(n, cls, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, 3);
    nvc_m(n, CTX, 0x304, argb);
    p->key      = (argb >> 24) != 0;
    p->key_argb = argb;
}

static void ctx_beta4(nvc *n, nvc_pipe *p, u32 v)
{
    u32 h = nvc_object_get(n, 0x72, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, v);
    p->beta4 = v;
}

static void ctx_beta(nvc *n, nvc_pipe *p, u32 v)
{
    u32 h = nvc_object_get(n, 0x12, 0);
    if (!h)
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x300, v);
    p->beta = (v & 0x80000000u) ? 0 : (v >> 23) & 0xFF;
}

/* NV1-style single surfaces: 58h destination, 59h source. FORMAT values for X1R5G5B5, X8R8G8B8 and Y8. */
static u32 nv1_surface_format(u32 fmt)
{
    switch (fmt) {
        case NVC_S_Y8: return 0x01010000u;
        case NVC_S_X1R5G5B5: return 0x01000000u;
        case NVC_S_Y16: return 0x01010001u;
        default: return 0x00000001u;
    }
}

/* The destination surface (58h) and, for a class that reads one, the source surface (59h). NV4's RMs after 3.68
   give one of 58h and 59h per channel, so only the blit asks for both. */
static int nv1_surfaces(nvc *n, u32 fmt, u32 pitch, u32 dst, u32 src, int with_src)
{
    u32 d = nvc_object_get(n, 0x58, 0), s;
    if (!d)
        return -1;
    nvc_use(n, SURF, d);
    if (n->chip >= 4)
        nvc_m(n, SURF, 0x184, n->vram.handle);
    nvc_m(n, SURF, 0x300, nv1_surface_format(fmt));
    nvc_m(n, SURF, 0x308, pitch);
    nvc_m(n, SURF, 0x30C, dst);
    if (!with_src)
        return 0;
    s = nvc_object_get(n, 0x59, 0);
    if (!s)
        return -1;
    nvc_use(n, SRC, s);
    if (n->chip >= 4)
        nvc_m(n, SRC, 0x184, n->vram.handle);
    nvc_m(n, SRC, 0x300, nv1_surface_format(fmt));
    nvc_m(n, SRC, 0x308, pitch);
    nvc_m(n, SRC, 0x30C, src);
    return 0;
}

static int surfaces(nvc *n, const cls_info *ci, const nvc_target *t, u32 src_offset)
{
    if (ci && ci->nv1)
        return nv1_surfaces(n, t->fmt, t->pitch, t->offset, src_offset, ci->src != 0);
    return nvc_surf2d(n, SURF, t->fmt, t->pitch, t->offset, src_offset);
}

/* The drawing object of `cls` with the inputs in `want` bound; one object per input set, bound once. */
static u32 draw_object(nvc *n, u32 cls, unsigned want)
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
        if (ci->src)
            nvc_m(n, OBJ, ci->src, nvc_object_get(n, 0x59, 0));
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
static unsigned op_inputs(nvc *n, nvc_pipe *p, const cls_info *ci, u32 sfmt, u32 op, u32 rop)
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

/* ---- solid shapes ---- */

static const u32 solid_color[4] = { 0, 0x07E0, 0x001F, 0x00FFFF00 };
static const u32 solid_kind[4]  = { 0, NVC_K_X16R5G6B5, NVC_K_X17R5G5B5, NVC_K_X8R8G8B8 };
static const u32 nv1_solid_kind[5] = { 0, NVC_K_X24Y8, NVC_K_X17R5G5B5, NVC_K_X8R8G8B8, NVC_K_X16Y16 };

static u32 solid_argb(const cls_info *ci, u32 cf, u32 color)
{
    return nvc_color_argb(ci->nv1 ? nv1_solid_kind[cf] : solid_kind[cf], color);
}

/* Y8, Y16 and Y32 surfaces take the color word's low bits unchanged (drivers clear depth buffers with Y32 fills). */
static void ref_solid_rect(nvc_target *t, const nvc_pipe *p, int x, int y, int w, int h, u32 argb, u32 color)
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

static void case_rect(nvc *n, u32 cls, u32 sfmt, u32 cf, u32 op, u32 rop, int clip)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    nvc_pipe        p;
    unsigned        want;
    u32             color = cls == 0x1E && cf == 1 ? 0x0000005Au : solid_color[cf];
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

static void suite_rect(nvc *n, u32 cls, int phase)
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
static const int line_xy[][4] = { { 2, 3, 21, 10 }, { 5, 2, 9, 25 }, { 28, 28, 9, 21 }, { 30, 4, 23, 27 } };

static void case_line(nvc *n, u32 cls, u32 sfmt, int form)
{
    static const char *const names[] = { "xy", "line32", "polyline", "polyline32", "cpolyline" };
    const cls_info          *ci      = info(cls);
    static nvc_target t;
    nvc_pipe                 p;
    u32                      color   = 0x00FF00FFu, argb = 0xFFFF00FFu, i;
    nvc_case_begin(n, "%02X-line-%s-s%X", cls, names[form], sfmt);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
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
        default: {
            /* A first segment, then a polyline continuing from its second endpoint. */
            static const int poly[][2] = { { 21, 10 }, { 3, 29 }, { 26, 27 } };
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

static void suite_line(nvc *n, u32 cls, int phase)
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

static void case_triangle(nvc *n, u32 cls, u32 sfmt, int form)
{
    static const char *const names[] = { "xy", "mesh", "tri32", "mesh32", "ctri", "cmesh" };
    const cls_info          *ci      = info(cls);
    static nvc_target t;
    nvc_pipe                 p;
    u32                      color = 0x0000FF00u, argb = 0xFF00FF00u, c2 = 0x000000FFu, i;
    nvc_case_begin(n, "%02X-tri-%s-s%X", cls, names[form], sfmt);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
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

static void suite_triangle(nvc *n, u32 cls, int phase)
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

static void case_blit(nvc *n, u32 cls, u32 sfmt, u32 op, u32 rop, int key)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    nvc_pipe        p;
    unsigned        want;
    static u32      src[32 * 32];
    int             x, y;
    nvc_case_begin(n, "%02X-blit-s%X-op%u-r%02X%s", cls, sfmt, op, rop, key ? "-key" : "");
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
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

static void suite_blit(nvc *n, u32 cls, int phase)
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
static u32 image_argb(int x, int y)
{
    u32 c = image_colors[(x + 3 * y) & 7];
    if ((x + y) % 5 == 0)
        c &= 0x00FFFFFFu;
    return c;
}

/* IFC color formats 1-5: R5G6B5, A1R5G5B5, X1R5G5B5, A8R8G8B8, X8R8G8B8. Class 21h value 1 is Y8. */
static const u32 ifc_kind[6] = { 0, NVC_K_R5G6B5, NVC_K_A1R5G5B5, NVC_K_X1R5G5B5, NVC_K_A8R8G8B8, NVC_K_X8R8G8B8 };

static u32 ifc_bits(u32 cls, u32 cf)
{
    if (cls == 0x21 && cf == 1)
        return 8;
    return cf >= 4 ? 32 : 16;
}

static u32 pack_pixel(u32 kind, u32 argb)
{
    u32 r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF, a = argb >> 24;
    switch (kind) {
        case NVC_K_R5G6B5: return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
        case NVC_K_A1R5G5B5: return (a ? 0x8000u : 0) | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case NVC_K_X1R5G5B5: return (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case NVC_K_Y8: return b;
        default: return argb;
    }
}

/* Packs a w x h image into words (16-bit pixels two per word, low half first; Y8 four per word) and returns the
   word count. Each pixel's A8R8G8B8 value as the class sees it goes to `seen`. */
static u32 build_image(u32 *words, u32 *seen, int w, int h, u32 kind, u32 bits)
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

static void case_ifc(nvc *n, u32 cls, u32 sfmt, u32 cf, u32 op, u32 rop, int key)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    nvc_pipe        p;
    unsigned        want;
    static u32      words[256], seen[16 * 8];
    u32             count, bits = ifc_bits(cls, cf), kind = (cls == 0x21 && cf == 1) ? NVC_K_Y8 : ifc_kind[cf];
    int             w_in = 12, h_in = 6, w_out = 11, x, y;
    nvc_case_begin(n, "%02X-ifc-s%X-c%u-op%u%s", cls, sfmt, cf, op, key ? "-key" : "");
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
        nvc_m(n, OBJ, 0x2F8, 1); /* TRUNCATE */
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
    /* Whether SRCCOPY_AND drops a source pixel of alpha 0 awaits hardware; the model draws it. */
    if (op == 0)
        for (y = 0; y < h_in; y++)
            for (x = 0; x < w_out; x++)
                if (!(seen[y * w_in + x] >> 24)) {
                    t.care[(7 + y) * t.w + 3 + x] = 0;
                    t.note = "source pixels of alpha 0 not compared: SRCCOPY_AND's alpha test awaits hardware";
                }
    nvc_case_end(n, &t);
}

/* Four Y8 pixels per X8R8G8B8 word on a Y8 surface (what Detonator 30.82 sends for its 8-bit desktop). */
static void case_ifc_y8(nvc *n, u32 cls)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    u32             i, x, y;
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

static void suite_ifc(nvc *n, u32 cls, int phase)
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

/* Indexed upload: 8-bit indices into an R5G6B5 palette in VRAM. */
static void case_iifc(nvc *n, u32 cls, u32 sfmt)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    nvc_pipe        p;
    u16             palette[256];
    u32             lut, i, x, y, word = 0;
    nvc_case_begin(n, "%02X-iifc-s%X", cls, sfmt);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    for (i = 0; i < 256; i++)
        palette[i] = (u16) pack_pixel(NVC_K_R5G6B5, image_colors[i & 7] ^ (i & 0x80 ? 0x00FFFFFFu : 0));
    lut = nvc_vram_alloc(n, sizeof(palette), 256);
    nvc_vram_write(n, lut, palette, sizeof(palette));
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    if (cls == 0x64)
        nvc_m(n, OBJ, 0x3E0, 1);
    nvc_m(n, OBJ, 0x3E4, 3);
    nvc_m(n, OBJ, 0x3E8, 1);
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
            nvc_ref_plot(&t, &p, 5 + (int) x, 6 + (int) y, nvc_color_argb(NVC_K_R5G6B5, palette[index]));
        }
    nvc_sync(n, OBJ, "indexed image");
    nvc_case_end(n, &t);
}

/* Stretched image from CPU: 2x horizontally, 1x vertically, from an integer 12.4 point. */
static void case_sifc(nvc *n, u32 cls, u32 sfmt, u32 cf)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    nvc_pipe        p;
    static u32      words[128], seen[8 * 6];
    u32             count, i, kind = ifc_kind[cf];
    int             x, y;
    nvc_case_begin(n, "%02X-sifc-s%X-c%u", cls, sfmt, cf);
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    count = build_image(words, seen, 8, 6, kind, cf >= 4 ? 32 : 16);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    if (cls == 0x66)
        nvc_m(n, OBJ, 0x2F8, 1);
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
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

static void case_sifm(nvc *n, u32 cls, u32 sfmt, u32 cf, int scale, int from_sys)
{
    const cls_info *ci = info(cls);
    static nvc_target t;
    nvc_pipe        p;
    u32             kind = sifm_kind[cf], bpp = (cf == 3 || cf == 4) ? 4 : cf == 8 ? 1 : 2;
    u32             pitch = 64, img, x, y;
    u8              image[64 * 16];
    nvc_case_begin(n, "%02X-sifm-s%X-c%u-x%d%s", cls, sfmt, cf, scale, from_sys ? "-sys" : "");
    if (from_sys && !n->sys.size) {
        nvc_case_skip(n, "no system memory DMA object");
        return;
    }
    nvc_target_init(n, &t, sfmt, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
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
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x184, from_sys ? n->sys.handle : n->vram.handle);
    if (cls == 0x63 || cls == 0x89)
        nvc_m(n, OBJ, 0x2FC, 1);
    nvc_m(n, OBJ, 0x300, cf);
    nvc_m(n, OBJ, 0x304, copy_op(ci));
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

static void case_gdi(nvc *n, u32 cls, u32 sfmt, int group)
{
    static const char *const names[] = { "A", "B", "C", "D", "E", "F", "G" };
    const cls_info          *ci      = info(cls);
    int                      nv3     = cls == 0x4B;
    static nvc_target t;
    nvc_pipe                 p;
    u32                      c1 = 0x00FF0000u, c0 = 0x000000FFu, a1 = 0xFFFF0000u, a0 = 0xFF0000FFu, i, x, y;
    static const u32         bitmap[6] = { 0x0F0F00FFu, 0x80000001u, 0x12345678u, 0xFFFF0000u, 0x55AA55AAu, 0x01020408u };
    nvc_case_begin(n, "%02X-gdi-%s-s%X", cls, names[group], sfmt);
    /* 4Ah text (groups F and G) reads its glyphs from a font in memory whose layout nothing documents. */
    if (group >= 5) {
        nvc_case_skip(n, "blocked: glyph layout unknown");
        return;
    }
    nvc_target_init(n, &t, sfmt, 48, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    if (surfaces(n, ci, &t, t.offset) || !draw_object(n, cls, 0)) {
        nvc_case_skip(n, "class or context refused");
        return;
    }
    nvc_m(n, OBJ, 0x2FC, copy_op(ci));
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 2); /* LE: bit 0 is the first pixel */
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
                    if ((bitmap[y] >> x) & 1)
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
                    if ((bitmap[y] >> x) & 1)
                        nvc_ref_plot(&t, &p, 8 + (int) x, 5 + (int) y, a1);
            break;
        case 4: { /* opaque bitmap, 32 wide in, 24 wide out */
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
                    nvc_ref_plot(&t, &p, 10 + (int) x, 9 + (int) y, ((bitmap[y] >> x) & 1) ? a1 : a0);
            break;
        }
    }
    nvc_sync(n, OBJ, "gdi");
    nvc_case_end(n, &t);
}

static void suite_gdi(nvc *n, u32 cls, int phase)
{
    int cls_phase = cls == 0x4B ? nv1_phase(n) : 0, g;
    for (g = 0; g < 7; g++) {
        int case_phase;
        if (cls == 0x4B ? g >= 5 : g == 3)
            continue;
        case_phase = cls_phase || g >= 5; /* NVIDIA's drivers draw no 4Ah text groups */
        if (case_phase != phase)
            continue;
        case_gdi(n, cls, cls == 0x4B ? NVC_S_X1R5G5B5 : NVC_S_R5G6B5, g);
        if (g == 0)
            case_gdi(n, cls, NVC_S_X8R8G8B8, g);
    }
}

/* ---- texture from CPU into a swizzled surface ---- */

static u32 morton(u32 x, u32 y, u32 lw, u32 lh)
{
    u32 index = 0, bit = 0, i;
    for (i = 0; i < 11; i++) {
        if (i < lw)
            index |= ((x >> i) & 1) << bit++;
        if (i < lh)
            index |= ((y >> i) & 1) << bit++;
    }
    return index;
}

/* An 8x8 R5G6B5 swizzled texture is read back as 64 texels in Morton order (target 64x1). */
static void case_tfc(nvc *n, u32 cls, u32 swz)
{
    static nvc_target t;
    u32        h, s, x, y, words[32];
    nvc_case_begin(n, "%02X-tfc-into-%02X", cls, swz);
    nvc_target_init(n, &t, NVC_S_R5G6B5, 64, 1, 0x5555);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x += 2) {
            u32 a = pack_pixel(NVC_K_R5G6B5, image_argb((int) x, (int) y));
            u32 b = pack_pixel(NVC_K_R5G6B5, image_argb((int) x + 1, (int) y));
            words[(y * 8 + x) / 2] = a | b << 16;
            t.ref[morton(x, y, 3, 3)]     = a;
            t.ref[morton(x + 1, y, 3, 3)] = b;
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
    nvc_case_end(n, &t);
}

/* ---- memory to memory ---- */

static void case_m2mf(nvc *n, int from_sys)
{
    static nvc_target t;
    u32        h, src, x, y;
    u8         bytes[24 * 12];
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
static u32 yuy2_word(u32 px, u32 y)
{
    u32 y0 = (px * 2 * 9 + y * 17 + 16) & 0xFF, y1 = (px * 2 * 9 + 9 + y * 17 + 16) & 0xFF;
    u32 u  = (px * 23 + y * 5 + 64) & 0xFF, v = (px * 11 + y * 31 + 128) & 0xFF;
    return v << 24 | y1 << 16 | u << 8 | y0;
}

static void case_dvd(nvc *n, u32 cls, u32 ovl_format, u32 ovl_alpha, u32 du, u32 dv)
{
    static nvc_target t;
    u32        h, in, ovl, x, y, in_pitch = 64, w = 16, rows = 8;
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
    h = nvc_object_get(n, cls, 0);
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
            u32 sx = du == 0x100000 ? x : x * du / 0x100000, sy = dv == 0x100000 ? y : y * dv / 0x100000;
            u32 word = yuy2_word(sx, sy);
            if ((ovl_format == 1 || ovl_format == 2) && ovl_alpha)
                word = ovl_format == 1 ? 0xE0C0E080u : 0xFCFCFCFCu; /* full overlay: V, Y1, U, Y0 of the overlay */
            nvc_ref_raw(&t, (int) x, (int) y, word);
        }
    if (du != 0x100000 || dv != 0x100000 || ((ovl_format == 1 || ovl_format == 2) && ovl_alpha)) {
        t.tolerance = 8;
        t.note      = "DVD blending and scaling arithmetic are open hardware checks";
    }
    nvc_case_end(n, &t);
}

static void suite_dvd(nvc *n, u32 cls, int phase)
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

static void case_probe(nvc *n, u32 cls, const u32 *mthds, const u32 *data, unsigned count)
{
    u32      h;
    unsigned i;
    nvc_case_begin(n, "%02X-methods", cls);
    h = nvc_object_get(n, cls, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_bind(n, OBJ, h);
    nvc_m(n, OBJ, 0x100, 0);
    if (n->rm->kick(n) < 0)
        n->case_methods = -1;
    for (i = 0; i < count && n->case_methods != -1; i++) {
        if (mthds[i] == 0x180) {
            nvc_use(n, OBJ, h);
            nvc_sync(n, OBJ, "0180=notify");
        } else {
            nvc_probe(n, OBJ, mthds[i], data[i]);
        }
    }
    nvc_case_end(n, 0);
}

/* ---- suites ---- */

static void s_context(nvc *n, int phase)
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
        nvc_m(n, CTX, 0x300, ctx[i] == 0x44 ? 3 : ctx[i] == 0x57 ? 3 : 0);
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
static void s_pattern(nvc *n, int phase)
{
    static nvc_target t;
    nvc_pipe   p;
    u32        h, i, sf;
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
        /* Back to the monochrome pattern for the other cases. */
        nvc_use(n, CTX, h);
        nvc_m(n, CTX, 0x30C, 1);
    }
}

static void s_5e(nvc *n, int phase) { suite_rect(n, 0x5E, phase); }
static void s_5c(nvc *n, int phase) { suite_line(n, 0x5C, phase); }
static void s_5d(nvc *n, int phase) { suite_triangle(n, 0x5D, phase); }
static void s_5f(nvc *n, int phase) { suite_blit(n, 0x5F, phase); }
static void s_9f(nvc *n, int phase)
{
    if (n->chip >= 0x15 || phase == 1)
        suite_blit(n, 0x9F, phase);
}
static void s_61(nvc *n, int phase) { suite_ifc(n, 0x61, phase); }
static void s_65(nvc *n, int phase)
{
    if (n->chip >= 5 || phase == 1)
        suite_ifc(n, 0x65, phase);
}
static void s_8a(nvc *n, int phase)
{
    if (n->chip >= 0x10 || phase == 1)
        suite_ifc(n, 0x8A, phase);
}
static void s_iifc(nvc *n, int phase)
{
    if (phase)
        return;
    case_iifc(n, 0x60, NVC_S_R5G6B5);
    case_iifc(n, 0x60, NVC_S_X8R8G8B8);
    if (n->chip >= 5) {
        case_iifc(n, 0x64, NVC_S_R5G6B5);
        case_iifc(n, 0x64, NVC_S_X8R8G8B8);
    }
}
static void s_sifc(nvc *n, int phase)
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
static void s_sifm(nvc *n, int phase)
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
static void s_4a(nvc *n, int phase) { suite_gdi(n, 0x4A, phase); }
static void s_4b(nvc *n, int phase) { suite_gdi(n, 0x4B, phase); }
static void s_tfc(nvc *n, int phase)
{
    if (phase == 0 && n->chip >= 0x10)
        case_tfc(n, 0x7B, 0x52);
    if (phase == 1)
        case_tfc(n, 0x7B, 0x9E);
}
static void s_m2mf(nvc *n, int phase)
{
    if (phase)
        return;
    case_m2mf(n, 0);
    case_m2mf(n, 1);
}
static void s_38(nvc *n, int phase) { suite_dvd(n, 0x38, phase); }
static void s_88(nvc *n, int phase)
{
    if (n->chip >= 0x10 || phase == 1)
        suite_dvd(n, 0x88, phase);
}
static void s_1e(nvc *n, int phase) { suite_rect(n, 0x1E, phase); }
static void s_1c(nvc *n, int phase) { suite_line(n, 0x1C, phase); }
static void s_1d(nvc *n, int phase) { suite_triangle(n, 0x1D, phase); }
static void s_1f(nvc *n, int phase) { suite_blit(n, 0x1F, phase); }
static void s_21(nvc *n, int phase) { suite_ifc(n, 0x21, phase); }
static void s_36(nvc *n, int phase)
{
    u32 cf;
    if (phase != nv1_phase(n))
        return;
    for (cf = 2; cf <= 5; cf++)
        case_sifc(n, 0x36, cf >= 4 ? NVC_S_X8R8G8B8 : NVC_S_X1R5G5B5, cf);
}
static void s_37(nvc *n, int phase)
{
    u32 cf;
    if (phase != nv1_phase(n))
        return;
    for (cf = 1; cf <= 4; cf++)
        case_sifm(n, 0x37, cf >= 3 ? NVC_S_X8R8G8B8 : NVC_S_X1R5G5B5, cf, 1, 0);
}
static void s_12(nvc *n, int phase)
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
static void s_ops(nvc *n, int phase)
{
    /* NV1-style operation objects (10h clip, 11h blend, 13h ROP, 15h chroma, 67h premultiplied blend): the
       chapter documents no methods, so each takes the bind, NOP, its notifier and the former patchcord method. */
    static const u32 cls[] = { 0x10, 0x11, 0x13, 0x15, 0x67 };
    static const u32 m[]   = { 0x180, 0x200, 0x300 };
    static const u32 d[]   = { 0, 0, 0 };
    unsigned         i;
    if (phase != 1)
        return;
    for (i = 0; i < 5; i++)
        case_probe(n, cls[i], m, d, 3);
}
static void s_alias(nvc *n, int phase)
{
    /* 79h, 82h, 85h and 87h: the numbers PGRAPH gives 7Bh, 62h, 56h and 89h when DEBUG_3 bit 16 is set (envytools).
       Each takes the bind, NOP, notifier and its first state method. */
    static const u32 cls[] = { 0x79, 0x82, 0x85, 0x87 };
    static const u32 m[4][3] = { { 0x180, 0x300, 0x308 }, { 0x180, 0x300, 0x304 }, { 0x180, 0x290, 0x300 },
                                 { 0x180, 0x300, 0x308 } };
    static const u32 d[4][3] = { { 0, 1, 0x00080008u }, { 0, NVC_S_R5G6B5, 0x00400040u }, { 0, 0x00100001u, 0 },
                                 { 0, 7, 0 } };
    unsigned         i;
    if (phase != 1)
        return;
    for (i = 0; i < 4; i++)
        case_probe(n, cls[i], m[i], d[i], 3);
}
static void s_17(nvc *n, int phase)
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

const nvc_suite nvc_suites_2d[] = {
    { "context", s_context },
    { "5E", s_5e },
    { "44", s_pattern },
    { "5C", s_5c },
    { "5D", s_5d },
    { "5F", s_5f },
    { "9F", s_9f },
    { "61", s_61 },
    { "65", s_65 },
    { "8A", s_8a },
    { "60", s_iifc },
    { "66", s_sifc },
    { "77", s_sifm },
    { "4A", s_4a },
    { "7B", s_tfc },
    { "39", s_m2mf },
    { "38", s_38 },
    { "88", s_88 },
    { "4B", s_4b },
    { "12", s_12 },
    { "17", s_17 },
    { "1E", s_1e },
    { "1C", s_1c },
    { "1D", s_1d },
    { "1F", s_1f },
    { "21", s_21 },
    { "36", s_36 },
    { "37", s_37 },
    { "ops", s_ops },
    { "alias", s_alias },
    { 0, 0 }
};
