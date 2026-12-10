/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3D class scripts: Celsius (96h on NV15, 56h on NV10), the
 *          legacy triangle classes 54h/55h with surface 53h, and NV3's
 *          48h. Methods, words and expected pixels follow
 *          doc/hardware/nvidia-nv15-celsius.md (method tables, worked
 *          examples, lighting and blending equations, legacy fields).
 *          Where that chapter lists the arithmetic as an open hardware
 *          check, the scripts compare only what any reading of it agrees
 *          on and say so in the log.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

#define OBJ  0
#define SURF 1
#define CTX  2

/* ---- coverage reference ---- */

typedef struct tri3d {
    float xy[6];
    float z; /* depth units, constant over the triangle */
    u32   argb;
} tri3d;

/* 1 inside, 0 outside, -1 within `margin` pixels of an edge, where the pixel center convention and the fill rule
   (open hardware checks) decide. Centers are taken anywhere in [x, x + 0.5]. */
static int
coverage(const float *v, float px, float py, float margin)
{
    float area = (v[2] - v[0]) * (v[5] - v[1]) - (v[4] - v[0]) * (v[3] - v[1]);
    int   i, near = 0;
    for (i = 0; i < 3; i++) {
        float ax = v[2 * i], ay = v[2 * i + 1], bx = v[(2 * i + 2) % 6], by = v[(2 * i + 3) % 6];
        float ex = bx - ax, ey = by - ay, len = nvc_sqrt(ex * ex + ey * ey);
        float d = (ex * (py - ay) - ey * (px - ax)) / len;
        if (area < 0)
            d = -d;
        if (d < -margin)
            return 0;
        if (d <= margin)
            near = 1;
    }
    return near ? -1 : 1;
}

/* Draws `count` triangles in order into the reference, with an optional LESS depth test against `zclear`. A pixel
   whose result depends on an edge decision is left out of the comparison. */
static void
ref_scene(nvc_target *t, const tri3d *tris, unsigned count, int depth, float zclear)
{
    u32      x, y;
    unsigned i;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            float z      = zclear;
            int   unsure = 0, drawn = 0;
            u32   raw = 0;
            for (i = 0; i < count; i++) {
                int c = coverage(tris[i].xy, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
                if (c == 0)
                    continue;
                if (depth && !(tris[i].z < z))
                    continue;
                if (c < 0) {
                    unsure = 1;
                    continue;
                }
                raw   = nvc_encode(t->fmt, tris[i].argb);
                drawn = 1;
                if (depth)
                    z = tris[i].z;
            }
            if (unsure)
                t->care[y * t->w + x] = 0;
            else if (drawn)
                t->ref[y * t->w + x] = raw & nvc_fmt_mask(t->fmt);
        }
}

/* Leaves a band of `margin` pixels around each edge out of the comparison and keeps everything else as it is. */
static void
ref_edges_unsure(nvc_target *t, const float *v, float margin)
{
    u32 x, y;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++)
            if (coverage(v, (float) x + 0.25f, (float) y + 0.25f, margin) < 0)
                t->care[y * t->w + x] = 0;
}

static void
ref_inside(nvc_target *t, const float *v, u32 (*color)(u32 d_raw, const nvc_target *t, const void *ctx),
           const void *ctx)
{
    u32 x, y;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            int c = coverage(v, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
            u32 k = y * t->w + x;
            if (c < 0)
                t->care[k] = 0;
            else if (c > 0)
                t->ref[k] = color(t->ref[k], t, ctx) & nvc_fmt_mask(t->fmt);
        }
}

void
nvc_ref_flat_triangle(nvc_target *t, const float *xy, u32 argb)
{
    tri3d tri;
    nvc_copy(tri.xy, xy, sizeof(tri.xy));
    tri.z    = 0.0f;
    tri.argb = argb;
    ref_scene(t, &tri, 1, 0, 0.0f);
}

static const float tri_main[6] = { 3.0f, 4.0f, 28.0f, 7.0f, 9.0f, 27.0f };
static const float tri_back[6] = { 14.0f, 2.0f, 30.0f, 29.0f, 2.0f, 22.0f };

/* ---- Celsius ---- */

/* The class the Celsius cases run under: the chip's own, or 56h on NV15 while the matrix suite runs its cases there
   as 56h too (celsius_as). */
static u32 celsius_as;

static u32
celsius_class(const nvc *n)
{
    if (celsius_as)
        return celsius_as;
    return n->chip >= 0x15 ? 0x96 : 0x56;
}

/* The major version of the driver "-driver" names, 0 for none. */
static unsigned
driver_major(const nvc *n)
{
    unsigned    major = 0;
    const char *c;
    for (c = n->driver; *c >= '0' && *c <= '9'; c++)
        major = major * 10 + (unsigned) (*c - '0');
    return major;
}

/* Packed RGBA bytes (VERTEX_COL_4UB, vertex array type 4): R [7:0], G [15:8], B [23:16], A [31:24]. */
static u32
rgba(u32 argb)
{
    return (argb & 0xFF000000u) | (argb & 0xFF) << 16 | (argb & 0xFF00) | ((argb >> 16) & 0xFF);
}

static void
mf4(nvc *n, u32 m, float a, float b, float c, float d)
{
    nvc_mf(n, OBJ, m, a);
    nvc_mf(n, OBJ, m + 4, b);
    nvc_mf(n, OBJ, m + 8, c);
    nvc_mf(n, OBJ, m + 12, d);
}

static void
mf3(nvc *n, u32 m, float a, float b, float c)
{
    nvc_mf(n, OBJ, m, a);
    nvc_mf(n, OBJ, m + 4, b);
    nvc_mf(n, OBJ, m + 8, c);
}

static void
identity(nvc *n, u32 m, unsigned rows)
{
    unsigned r;
    for (r = 0; r < rows; r++)
        mf4(n, m + 16 * r, r == 0, r == 1, r == 2, r == 3);
}

typedef struct celsius {
    u32 cls;
    u32 zeta; /* zeta offset, 0 without one */
    u32 zpitch;
    int z24;
} celsius;

/* Binds the Celsius object and writes every state the cases depend on: target, window clip, raster state off,
   untextured combiners (Mesa's words), identity transforms with the -2048 window bias, no lights, no arrays. A 16-bit
   target gets Z16, a 32-bit one Z24S8 (on NV15 the zeta follows the color format). */
static int
celsius_setup(nvc *n, celsius *c, u32 cls, nvc_target *t, int zeta, u32 zclear)
{
    u32 h   = nvc_object_get(n, cls, 0), m, i;
    c->cls  = cls;
    c->zeta = 0;
    c->z24  = t->bpp == 4;
    if (!h)
        return -1;
    c->zpitch = t->pitch;
    if (zeta) {
        u32 size = c->zpitch * t->h, words[64];
        c->zeta  = nvc_vram_alloc(n, size, 256);
        for (i = 0; i < 64; i++)
            words[i] = c->z24 ? zclear : (zclear & 0xFFFF) * 0x10001u;
        for (i = 0; i < size; i += sizeof(words))
            nvc_vram_write(n, c->zeta + i, words, size - i < sizeof(words) ? size - i : sizeof(words));
    }
    nvc_use(n, OBJ, h);
    for (m = 0x184; m <= 0x198; m += 4)
        nvc_m(n, OBJ, m, m == 0x188 && n->sys.size ? n->sys.handle : n->vram.handle);
    nvc_m(n, OBJ, 0x290, 0x00100001u);
    nvc_m(n, OBJ, 0x200, t->w << 16);
    nvc_m(n, OBJ, 0x204, t->h << 16);
    nvc_m(n, OBJ, 0x208, c->z24 ? 0x108u : 0x103u);
    nvc_m(n, OBJ, 0x20C, c->zpitch << 16 | t->pitch);
    nvc_m(n, OBJ, 0x210, t->offset);
    nvc_m(n, OBJ, 0x214, zeta ? c->zeta : t->offset);
    nvc_m(n, OBJ, 0x2B4, 0);
    for (i = 1; i < 8; i++) {
        nvc_m(n, OBJ, 0x2C0 + 4 * i, 0);
        nvc_m(n, OBJ, 0x2E0 + 4 * i, 0);
    }
    nvc_m(n, OBJ, 0x2C0, ((t->w - 1) | 0x800) << 16 | 0x800);
    nvc_m(n, OBJ, 0x2E0, ((t->h - 1) | 0x800) << 16 | 0x800);
    for (m = 0x300; m <= 0x338; m += 4)
        nvc_m(n, OBJ, m, 0);
    nvc_m(n, OBJ, 0x2A4, 0);
    nvc_m(n, OBJ, 0x228, 0);
    nvc_m(n, OBJ, 0x22C, 0);
    if (cls == 0x96)
        nvc_m(n, OBJ, 0xD40, 0);
    nvc_m(n, OBJ, 0x33C, 0x207);
    nvc_m(n, OBJ, 0x340, 0);
    nvc_m(n, OBJ, 0x344, 1);
    nvc_m(n, OBJ, 0x348, 0);
    nvc_m(n, OBJ, 0x350, 0x8006);
    nvc_m(n, OBJ, 0x354, 0x201);
    nvc_m(n, OBJ, 0x358, 0x01010101u);
    nvc_m(n, OBJ, 0x35C, 0);
    nvc_m(n, OBJ, 0x360, 0xFF);
    nvc_m(n, OBJ, 0x364, 0x207);
    nvc_m(n, OBJ, 0x368, 0);
    nvc_m(n, OBJ, 0x36C, 0xFF);
    nvc_m(n, OBJ, 0x370, 0x1E00);
    nvc_m(n, OBJ, 0x374, 0x1E00);
    nvc_m(n, OBJ, 0x378, 0x1E00);
    nvc_m(n, OBJ, 0x37C, 0x1D01);
    nvc_m(n, OBJ, 0x380, 8);
    nvc_m(n, OBJ, 0x38C, 0x1B02);
    nvc_m(n, OBJ, 0x390, 0x1B02);
    nvc_mf(n, OBJ, 0x394, 0.0f);
    nvc_mf(n, OBJ, 0x398, c->z24 ? 16777216.0f : 65536.0f);
    nvc_m(n, OBJ, 0x39C, 0x405);
    nvc_m(n, OBJ, 0x3A0, 0x901);
    nvc_m(n, OBJ, 0x3A4, 0);
    nvc_m(n, OBJ, 0x3B8, 0);
    nvc_m(n, OBJ, 0x3BC, 0);
    nvc_m(n, OBJ, 0x294, 0);
    nvc_m(n, OBJ, 0x298, 0);
    for (m = 0x3C0; m <= 0x3E4; m += 4)
        nvc_m(n, OBJ, m, 0);
    nvc_m(n, OBJ, 0x3E8, 6);
    nvc_m(n, OBJ, 0x3EC, 8);
    nvc_m(n, OBJ, 0x3F4, 0);
    nvc_m(n, OBJ, 0x260, 0);
    nvc_m(n, OBJ, 0x268, 0);
    nvc_m(n, OBJ, 0x278, 0);
    nvc_m(n, OBJ, 0x280, 0);
    nvc_m(n, OBJ, 0x284, 0x18000000u);
    nvc_m(n, OBJ, 0x288, 0x20042000u);
    nvc_m(n, OBJ, 0x28C, 0x20001400u);
    identity(n, 0x400, 4);
    identity(n, 0x480, 3);
    identity(n, 0x500, 4);
    mf4(n, 0x6E8, -2048.0f, -2048.0f, 0.0f, 0.0f);
    for (i = 0; i < 8; i++)
        nvc_m(n, OBJ, 0xD04 + 8 * i, 2);
    return 0;
}

/* Untextured, unlit triangle through the immediate vertex methods; `z` in depth units. */
static void
draw_flat(nvc *n, const float *v, float z, u32 argb)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(argb));
        mf3(n, 0xC00, v[2 * i], v[2 * i + 1], z);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

static u32
keep_raw(u32 d, const nvc_target *t, const void *ctx)
{
    (void) t;
    (void) ctx;
    return d;
}

static u32
const_color(u32 d, const nvc_target *t, const void *ctx)
{
    (void) d;
    return nvc_encode(t->fmt, *(const u32 *) ctx);
}

/* The second channel takes PGRAPH with a clip object of its own, so the RM saves channel 0's context and loads it back
   at channel 0's next method (29.57 nvHalGrUnloadChannelContext_NV04/_NV10, nvHalGrLoadChannelContext_NV04/_NV10);
   channel 0 is selected again. 0, or -1 with the case skipped when the front end has one channel or the RM refuses
   the object. */
static int
other_channel_turn(nvc *n)
{
    u32 clip;
    if (nvc_channel(n, 1)) {
        nvc_case_skip(n, "no second channel");
        return -1;
    }
    clip = nvc_object_get(n, 0x19, 0);
    if (clip) {
        nvc_use(n, CTX, clip);
        nvc_m(n, CTX, 0x300, 0);
        nvc_sync(n, CTX, "the second channel takes PGRAPH");
    }
    nvc_channel(n, 0);
    if (!clip) {
        nvc_case_skip(n, "class 19h refused in the second channel");
        return -1;
    }
    return 0;
}

static int
celsius_begin(nvc *n, celsius *c, nvc_target *t, u32 fmt, int zeta, u32 zclear)
{
    nvc_target_init(n, t, fmt, 32, 32, 0);
    nvc_target_pattern(n, t);
    if (celsius_setup(n, c, celsius_class(n), t, zeta, zclear)) {
        nvc_case_skip(n, "class refused");
        return -1;
    }
    return 0;
}

int
nvc_celsius_flat(nvc *n, u32 cls, nvc_target *t)
{
    static const u32 green = 0xFF00FF00u;
    celsius          c;
    nvc_target_init(n, t, NVC_S_R5G6B5, 32, 32, 0);
    nvc_target_pattern(n, t);
    if (celsius_setup(n, &c, cls, t, 0, 0))
        return -1;
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(t, tri_main, const_color, &green);
    return 0;
}

static void
c_flat(nvc *n, u32 fmt)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-flat-s%X", celsius_class(n), fmt);
    if (celsius_begin(n, &c, &t, fmt, 0, 0))
        return;
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Worked lit triangle: normal (1,0,0) through inverse modelview row 2 = (1,0,0) gives (0,0,1); a nonpositional light
   along +Z with diffuse (1,0,0) gives full red. */
static void
light_common(nvc *n)
{
    unsigned i;
    for (i = 0; i < 12; i++)
        nvc_mf(n, OBJ, 0x480 + 4 * i, i == 8 ? 1.0f : 0.0f);
    nvc_m(n, OBJ, 0x294, 2);
    nvc_m(n, OBJ, 0x298, 0);
    mf3(n, 0x6C4, 0, 0, 0);
    nvc_mf(n, OBJ, 0x3B4, 1.0f);
    mf3(n, 0x800, 0, 0, 0);
    mf3(n, 0x80C, 1.0f, 0, 0);
    mf3(n, 0x818, 0, 0, 0);
    mf3(n, 0x834, 0, 0, 1.0f);
}

static void
draw_lit(nvc *n, const float *v)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        mf3(n, 0xC30, 1.0f, 0, 0);
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        mf3(n, 0xC00, v[2 * i], v[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

static void
c_lit(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               red = 0xFFFF0000u;
    nvc_case_begin(n, "%02X-lit-directional", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    light_common(n);
    nvc_m(n, OBJ, 0x3BC, 1);
    nvc_m(n, OBJ, 0x314, 1);
    draw_lit(n, tri_main);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &red);
    nvc_case_end(n, &t);
}

/* Textures: the worked 2x2 RGB565 texture (red, blue / green, white) and the 1x1 multitexture pair. */
static u32
texture_2x2(nvc *n)
{
    static const u32 words[2] = { 0x001FF800u, 0xFFFF07E0u };
    u32              off      = nvc_vram_alloc(n, 256, 256);
    nvc_vram_write(n, off, words, sizeof(words));
    return off;
}

static void
textured_combiner(nvc *n)
{
    nvc_m(n, OBJ, 0x268, 0x08010000u);
    nvc_m(n, OBJ, 0x270, 0xFFFFFFFFu);
    nvc_m(n, OBJ, 0x280, 0x000000C0u);
    nvc_m(n, OBJ, 0x284, 0x10000000u);
    nvc_m(n, OBJ, 0x288, 0x0000000Cu);
    nvc_m(n, OBJ, 0x28C, 0x00001800u);
}

static void
unit0(nvc *n, u32 offset, u32 format)
{
    nvc_m(n, OBJ, 0x218, offset);
    nvc_m(n, OBJ, 0x220, format);
    nvc_m(n, OBJ, 0x228, 0x40000000u);
    nvc_m(n, OBJ, 0x248, 0x11000000u);
}

static void
draw_textured(nvc *n, const float *v, float s, float tc)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        nvc_mf(n, OBJ, 0xC90, s);
        nvc_mf(n, OBJ, 0xC94, tc);
        mf3(n, 0xC00, v[2 * i], v[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

static void
c_textured(nvc *n, int from_sys)
{
    static nvc_target t;
    celsius           c;
    u32               red = 0xFFFF0000u, off;
    nvc_case_begin(n, "%02X-textured%s", celsius_class(n), from_sys ? "-sys" : "");
    if (from_sys && !n->sys.size) {
        nvc_case_skip(n, "no system memory DMA object");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    if (from_sys) {
        static const u32 words[2] = { 0x001FF800u, 0xFFFF07E0u };
        off                       = nvc_sys_alloc(n, 256, 256);
        nvc_sys_write(n, off, words, sizeof(words));
    } else {
        off = texture_2x2(n);
    }
    unit0(n, off, from_sys ? 0x111112D2u : 0x111112D1u);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &red);
    nvc_case_end(n, &t);
}

static void
c_multitexture(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu, cyan = 0x07FF, magenta = 0xF81F, off0, off1;
    nvc_case_begin(n, "%02X-multitexture", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off0 = nvc_vram_alloc(n, 128, 256);
    off1 = nvc_vram_alloc(n, 128, 256);
    nvc_vram_write(n, off0, &cyan, 4);
    nvc_vram_write(n, off1, &magenta, 4);
    unit0(n, off0, 0x110012D1u);
    nvc_m(n, OBJ, 0x21C, off1);
    nvc_m(n, OBJ, 0x224, 0x110012D1u);
    nvc_m(n, OBJ, 0x22C, 0x40000000u);
    nvc_m(n, OBJ, 0x24C, 0x11000000u);
    textured_combiner(n);
    nvc_m(n, OBJ, 0x268, 0x08090000u);
    draw_textured(n, tri_main, 0.5f, 0.5f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* Depth: a near green triangle, then a far red one behind it, LESS with writes. */
static void
c_depth(nvc *n, u32 fmt)
{
    static nvc_target t;
    celsius           c;
    tri3d             tris[2];
    float             zmax;
    nvc_case_begin(n, "%02X-depth-less-s%X", celsius_class(n), fmt);
    if (celsius_begin(n, &c, &t, fmt, 1, 0xFFFFFFFFu))
        return;
    zmax = c.z24 ? 16777215.0f : 65535.0f;
    nvc_copy(tris[0].xy, tri_main, sizeof(tri_main));
    tris[0].z    = zmax * 0.25f;
    tris[0].argb = 0xFF00FF00u;
    nvc_copy(tris[1].xy, tri_back, sizeof(tri_back));
    tris[1].z    = zmax * 0.75f;
    tris[1].argb = 0xFFFF0000u;
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x35C, 1);
    nvc_m(n, OBJ, 0x354, 0x201);
    draw_flat(n, tris[0].xy, tris[0].z, tris[0].argb);
    draw_flat(n, tris[1].xy, tris[1].z, tris[1].argb);
    nvc_sync(n, OBJ, "draw");
    ref_scene(&t, tris, 2, 1, zmax + 1.0f);
    t.note = "window Z of a constant-depth triangle is compared only by order";
    nvc_case_end(n, &t);
}

typedef struct blend_ctx {
    u32 eq, sf, df, src, constant;
} blend_ctx;

static u32
factor(u32 code, u32 s, u32 d, u32 k, unsigned sh)
{
    u32 sa = s >> 24, da = d >> 24, ka = k >> 24, sc = (s >> sh) & 0xFF, dc = (d >> sh) & 0xFF, kc = (k >> sh) & 0xFF;
    switch (code) {
        case 0x0000:
            return 0;
        case 0x0001:
            return 255;
        case 0x0300:
            return sc;
        case 0x0301:
            return 255 - sc;
        case 0x0302:
            return sa;
        case 0x0303:
            return 255 - sa;
        case 0x0304:
            return da;
        case 0x0305:
            return 255 - da;
        case 0x0306:
            return dc;
        case 0x0307:
            return 255 - dc;
        case 0x8001:
            return kc;
        case 0x8002:
            return 255 - kc;
        case 0x8003:
            return ka;
        default:
            return 255 - ka;
    }
}

static u32
blended(u32 d_raw, const nvc_target *t, const void *ctx)
{
    const blend_ctx *b = (const blend_ctx *) ctx;
    u32              d = nvc_decode(t->fmt, d_raw), out = 0;
    unsigned         sh;
    for (sh = 0; sh < 32; sh += 8) {
        int s = (int) ((b->src >> sh) & 0xFF), dc = (int) ((d >> sh) & 0xFF);
        int fs = (int) factor(b->sf, b->src, d, b->constant, sh), fd = (int) factor(b->df, b->src, d, b->constant, sh);
        int ts = (s * fs + 127) / 255, td = (dc * fd + 127) / 255, r;
        switch (b->eq) {
            case 0x8007:
                r = s < dc ? s : dc;
                break;
            case 0x8008:
                r = s > dc ? s : dc;
                break;
            case 0x800A:
                r = ts - td;
                break;
            case 0x800B:
                r = td - ts;
                break;
            default:
                r = ts + td;
                break;
        }
        r = r < 0 ? 0 : r > 255 ? 255
                                : r;
        out |= (u32) r << sh;
    }
    return nvc_encode(t->fmt, out);
}

static void
c_blend(nvc *n, u32 eq, u32 sf, u32 df, u32 src, u32 constant)
{
    static nvc_target t;
    celsius           c;
    blend_ctx         b = { eq, sf, df, src, constant };
    nvc_case_begin(n, "%02X-blend-eq%04X-%04X-%04X", celsius_class(n), eq, sf, df);
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    nvc_m(n, OBJ, 0x304, 1);
    nvc_m(n, OBJ, 0x344, sf);
    nvc_m(n, OBJ, 0x348, df);
    nvc_m(n, OBJ, 0x34C, constant);
    nvc_m(n, OBJ, 0x350, eq);
    nvc_m(n, OBJ, 0x358, 0x00010101u); /* alpha writes off: X8R8G8B8 */
    draw_flat(n, tri_main, 0.0f, src);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, blended, &b);
    t.tolerance = 2;
    t.note      = "blend rounding is not documented";
    nvc_case_end(n, &t);
}

static u32
xor_src(u32 d_raw, const nvc_target *t, const void *ctx)
{
    return (d_raw ^ nvc_encode(t->fmt, *(const u32 *) ctx)) & 0x00FFFFFFu;
}

static void
c_logic_op(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               src = 0xFF5A3CC3u;
    if (celsius_as)
        return; /* 96h only: NV15's 56h pass leaves it out */
    nvc_case_begin(n, "96-logic-xor");
    if (n->chip < 0x15) {
        nvc_case_skip(n, "class 56h has no logic op");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    nvc_m(n, OBJ, 0xD40, 1);
    nvc_m(n, OBJ, 0xD44, 0x1506);
    nvc_m(n, OBJ, 0x358, 0x00010101u);
    draw_flat(n, tri_main, 0.0f, src);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, xor_src, &src);
    nvc_case_end(n, &t);
}

/* Vertex arrays: 16-byte vertices, float XYZ then RGBA bytes, in VRAM through the vertex DMA object. */
static u32
vertex_buffer(nvc *n, const float *v, u32 argb)
{
    u32      words[12], off = nvc_vram_alloc(n, sizeof(words), 64);
    unsigned i;
    for (i = 0; i < 3; i++) {
        words[4 * i]     = nvc_fbits(v[2 * i]);
        words[4 * i + 1] = nvc_fbits(v[2 * i + 1]);
        words[4 * i + 2] = 0;
        words[4 * i + 3] = rgba(argb);
    }
    nvc_vram_write(n, off, words, sizeof(words));
    return off;
}

static void
c_array(nvc *n, int form)
{
    static const char *const names[] = { "indexed", "batch", "inline" };
    static nvc_target        t;
    celsius                  c;
    u32                      green = 0xFF00FF00u, base;
    unsigned                 i;
    nvc_case_begin(n, "%02X-array-%s", celsius_class(n), names[form]);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    base = vertex_buffer(n, tri_main, green);
    nvc_m(n, OBJ, 0xD00, base);
    nvc_m(n, OBJ, 0xD04, 0x00001032u);
    nvc_m(n, OBJ, 0xD08, base + 12);
    nvc_m(n, OBJ, 0xD0C, 0x00001044u);
    switch (form) {
        case 0:
            nvc_m(n, OBJ, 0xDFC, 5);
            nvc_m(n, OBJ, 0xE00, 0x00010000u);
            nvc_m(n, OBJ, 0x1100, 2);
            nvc_m(n, OBJ, 0xDFC, 0);
            break;
        case 1:
            nvc_m(n, OBJ, 0x13FC, 5);
            nvc_m(n, OBJ, 0x1400, 0x02000000u);
            nvc_m(n, OBJ, 0x13FC, 0);
            break;
        default:
            /* Inline words go in descending attribute order: color, then position. */
            nvc_m(n, OBJ, 0xDFC, 5);
            for (i = 0; i < 3; i++) {
                nvc_m(n, OBJ, 0x1800 + 16 * i, rgba(green));
                nvc_mf(n, OBJ, 0x1804 + 16 * i, tri_main[2 * i]);
                nvc_mf(n, OBJ, 0x1808 + 16 * i, tri_main[2 * i + 1]);
                nvc_mf(n, OBJ, 0x180C + 16 * i, 0.0f);
            }
            nvc_m(n, OBJ, 0xDFC, 0);
            break;
    }
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Vertex weighting: eye = w*E0 + (k - w)*E1 with modelview 1 translating by +12 in X. The case assumes k (transform
   row 3Ah) = 1.0, which no method writes: the RM seeds it when the object is made, and nouveau when it makes the
   channel (the core makes the object with PGRAPH on the other channel, seeds_context). */
static void
c_weight(nvc *n, float w)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    float             v[6];
    unsigned          i;
    nvc_case_begin(n, "%02X-vertex-weight-%s", celsius_class(n), w > 0.5f ? "1" : "0");
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    mf4(n, 0x440, 1.0f, 0, 0, 12.0f);
    mf4(n, 0x450, 0, 1.0f, 0, 0);
    mf4(n, 0x460, 0, 0, 1.0f, 0);
    mf4(n, 0x470, 0, 0, 0, 1.0f);
    identity(n, 0x4C0, 3);
    nvc_m(n, OBJ, 0x328, 1);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(green));
        nvc_mf(n, OBJ, 0xCE4, w);
        mf3(n, 0xC00, tri_main[2 * i] - 8.0f, tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    for (i = 0; i < 6; i++)
        v[i] = tri_main[i] + (i & 1 ? 0.0f : (w > 0.5f ? -8.0f : 4.0f));
    ref_inside(&t, v, const_color, &green);
    t.note = "assumes transform row 3Ah = 1.0";
    nvc_case_end(n, &t);
}

/* Spot light at (16,16,256) with Mesa's coefficients for exponent 0 and a 30 degree cutoff. Inside the cone the
   factor is 1 (red); with the spot pointing away it is 0 (black). */
static void
c_spot(nvc *n, int inside)
{
    static nvc_target t;
    celsius           c;
    u32               color  = inside ? 0xFFFF0000u : 0xFF000000u;
    float             cutoff = 1.0f / (1.0f - 0.8660254f), dz = inside ? -1.0f : 1.0f;
    nvc_case_begin(n, "%02X-spot-%s", celsius_class(n), inside ? "inside" : "outside");
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    light_common(n);
    nvc_mf(n, OBJ, 0x824, 512.0f);
    mf3(n, 0x868, 1.0f, 0, 0);
    mf3(n, 0x85C, 16.0f, 16.0f, 256.0f);
    nvc_mf(n, OBJ, 0x840, -1.0f + cutoff);
    nvc_mf(n, OBJ, 0x844, -3.80e-05f);
    nvc_mf(n, OBJ, 0x848, -0.01f + cutoff);
    mf4(n, 0x84C, 0, 0, -cutoff * dz, 1.0f - cutoff);
    nvc_m(n, OBJ, 0x3BC, 3);
    nvc_m(n, OBJ, 0x314, 1);
    draw_lit(n, tri_main);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &color);
    t.tolerance = 16;
    t.note      = "the spot curve is an open hardware check; the cone is far from every pixel";
    nvc_case_end(n, &t);
}

/* Specular. Half vector form: k0 = k1 = 0, k2 = 1 gives s = N.H = 1 with H = N = (0,0,1); blue. Local viewer form:
   N.H = 0 because the eye, the light direction and the vertices lie in z = 0, and k3 = k5 = 1 give s = 1; blue. A
   chip that used the (zero) half vector instead gives s = 0, black. */
static void
c_specular(nvc *n, int local_viewer)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu;
    nvc_case_begin(n, "%02X-specular-%s", celsius_class(n), local_viewer ? "local-viewer" : "half-vector");
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    light_common(n);
    nvc_m(n, OBJ, 0x294, local_viewer ? 0x10000u : 0);
    mf3(n, 0x80C, 0, 0, 0);
    mf3(n, 0x818, 0, 0, 1.0f);
    if (local_viewer) {
        mf3(n, 0x828, 0, 0, 0);
        mf3(n, 0x834, 1.0f, 0, 0);
        mf4(n, 0x718, 16.0f, 1000.0f, 0, 1.0f);
    } else {
        mf3(n, 0x828, 0, 0, 1.0f);
    }
    mf3(n, 0x6A0, 0, 0, 1.0f);
    mf3(n, 0x6AC, 1.0f, 0, 1.0f);
    nvc_m(n, OBJ, 0x3BC, 1);
    nvc_m(n, OBJ, 0x314, 1);
    draw_lit(n, tri_main);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* Polygon modes LINE and POINT: the interior stays as it was; the edges and corners are not compared. */
static void
c_polygon_mode(nvc *n, u32 mode)
{
    static nvc_target t;
    celsius           c;
    nvc_case_begin(n, "%02X-polygon-mode-%04X", celsius_class(n), mode);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x38C, mode);
    nvc_m(n, OBJ, 0x390, mode);
    draw_flat(n, tri_main, 0.0f, 0xFF00FF00u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, keep_raw, 0);
    ref_edges_unsure(&t, tri_main, 2.0f);
    t.note = "only the interior is compared";
    nvc_case_end(n, &t);
}

/* The same with EDGEFLAG 1, as NVIDIA's OpenGL driver sends GL's edge flag with the current attributes: LINE draws
   the outline and POINT the corners. Vertices sit a quarter pixel in, so the pixels compared are the ones a
   one-pixel line or point covers wherever in [x, x + 0.5] the pixel center is; the rest of the edges is not. */
static void
c_polygon_edge(nvc *n, u32 mode)
{
    static const float tri[6]    = { 4.25f, 4.25f, 27.25f, 8.25f, 24.25f, 27.25f };
    static const u8    line[][2] = {
        { 10, 5  },
        { 16, 6  },
        { 21, 7  },
        { 26, 14 },
        { 25, 21 },
        { 10, 11 },
        { 17, 19 }
    };
    static const u8 point[][2] = {
        { 4,  4  },
        { 27, 8  },
        { 24, 27 }
    };
    static nvc_target t;
    celsius           c;
    const u8(*on)[2] = mode == 0x1B01 ? line : point;
    unsigned count   = mode == 0x1B01 ? 7 : 3, i;
    u32      green   = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-polygon-mode-%04X-edge", celsius_class(n), mode);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x38C, mode);
    nvc_m(n, OBJ, 0x390, mode);
    nvc_m(n, OBJ, 0xCEC, 1);
    draw_flat(n, tri, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri, keep_raw, 0);
    ref_edges_unsure(&t, tri, 2.0f);
    for (i = 0; i < count; i++) {
        u32 k     = on[i][1] * t.w + on[i][0];
        t.ref[k]  = nvc_encode(t.fmt, green);
        t.care[k] = 1;
    }
    t.note = mode == 0x1B01 ? "seven outline pixels and the interior are compared"
                            : "the three corner pixels and the interior are compared";
    nvc_case_end(n, &t);
}

/* Texgen: S and T from planes whose D terms are 0.25 and 0.75 select texel (0,1), green. Without texgen the vertex
   coordinates (0.75, 0.25) select texel (1,0), blue. */
static void
c_texgen(nvc *n, u32 mode)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-texgen-%04X", celsius_class(n), mode);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    unit0(n, texture_2x2(n), 0x111112D1u);
    textured_combiner(n);
    mf4(n, 0x600, 0, 0, 0, 0.25f);
    mf4(n, 0x610, 0, 0, 0, 0.75f);
    nvc_m(n, OBJ, 0x3C0, mode);
    nvc_m(n, OBJ, 0x3C4, mode);
    draw_textured(n, tri_main, 0.75f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Direct3D's user clip planes as nvSetCelsiusTextureState makes them on a free unit (XP 29.57): EYE_LINEAR S and T
   from the two planes, the texture matrix adding 0.5 to each, a clamped 2x2 texture whose texel (1,1) alone is not
   0, and TEX_ENABLE's CULL 3 with key 0, so a pixel either plane puts outside reads only keyed texels and is not
   drawn. Celsius has no clip plane of its own. Planes x >= 16 and y >= 12 keep that corner of the green triangle. */
static void
c_user_clip(nvc *n)
{
    static const u32  texels[2] = { 0, 0xFFFF0000u };
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u, off, x, y;
    nvc_case_begin(n, "%02X-user-clip", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off = nvc_vram_alloc(n, 256, 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x331112D1u);
    nvc_m(n, OBJ, 0x228, 0x40000003u);
    nvc_m(n, OBJ, 0x2AC, 0);
    mf4(n, 0x600, 1.0f, 0, 0, -16.0f);
    mf4(n, 0x610, 0, 1.0f, 0, -12.0f);
    nvc_m(n, OBJ, 0x3C0, 0x2400);
    nvc_m(n, OBJ, 0x3C4, 0x2400);
    mf4(n, 0x540, 1.0f, 0, 0, 0.5f);
    mf4(n, 0x550, 0, 1.0f, 0, 0.5f);
    mf4(n, 0x560, 0, 0, 1.0f, 0);
    mf4(n, 0x570, 0, 0, 0, 1.0f);
    nvc_m(n, OBJ, 0x3E0, 1);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < t.h; y++)
        for (x = 0; x < t.w; x++) {
            int cov = coverage(tri_main, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
            u32 k   = y * t.w + x;
            if (cov < 0 || x == 15 || x == 16 || y == 11 || y == 12)
                t.care[k] = 0;
            else if (cov > 0 && x > 16 && y > 12)
                t.ref[k] = nvc_encode(t.fmt, green) & nvc_fmt_mask(t.fmt);
        }
    t.note = "the pixels beside each plane are not compared";
    nvc_case_end(n, &t);
}

/* One 4x4 compressed block whose texels are all green. */
static void
c_dxt(nvc *n, u32 code)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u, block[4], off, words;
    nvc_case_begin(n, "%02X-dxt-%02X", celsius_class(n), code);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    words = 0;
    if (code == 0x0E) {
        block[words++] = 0xFFFFFFFFu; /* explicit alpha 15 */
        block[words++] = 0xFFFFFFFFu;
    } else if (code == 0x0F) {
        block[words++] = 0x000000FFu; /* alpha0 255, alpha1 0, all indices 0 */
        block[words++] = 0;
    }
    block[words++] = 0x000007E0u; /* color0 green, color1 black: four-color mode */
    block[words++] = 0;           /* every index 0 */
    off            = nvc_vram_alloc(n, 256, 256);
    nvc_vram_write(n, off, block, words * 4);
    unit0(n, off, 0x11221051u | code << 7);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.5f, 0.5f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Stencil on a 32-bit target with Z24S8: write 1 under a triangle with color writes off, then fill the target where
   stencil EQUAL 1. Depth is ALWAYS without writes. */
static void
c_stencil(nvc *n)
{
    static nvc_target  t;
    celsius            c;
    u32                green     = 0xFF00FF00u;
    static const float full_a[6] = { -4.0f, -4.0f, 40.0f, -4.0f, -4.0f, 40.0f };
    static const float full_b[6] = { 40.0f, -4.0f, 40.0f, 40.0f, -4.0f, 40.0f };
    nvc_case_begin(n, "%02X-stencil", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_A8R8G8B8, 1, 0))
        return;
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x354, 0x207);
    nvc_m(n, OBJ, 0x35C, 0);
    nvc_m(n, OBJ, 0x32C, 1);
    nvc_m(n, OBJ, 0x360, 0xFF);
    nvc_m(n, OBJ, 0x364, 0x207);
    nvc_m(n, OBJ, 0x368, 1);
    nvc_m(n, OBJ, 0x36C, 0xFF);
    nvc_m(n, OBJ, 0x378, 0x1E01);
    nvc_m(n, OBJ, 0x358, 0);
    draw_flat(n, tri_main, 0.0f, 0xFFFF0000u);
    nvc_m(n, OBJ, 0x358, 0x01010101u);
    nvc_m(n, OBJ, 0x364, 0x202);
    nvc_m(n, OBJ, 0x378, 0x1E00);
    draw_flat(n, full_a, 0.0f, green);
    draw_flat(n, full_b, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* ---- Celsius state the drivers send that the emulator holds, stores without applying or reads wrongly ----
   Each case writes the words of the driver function its comment names (XP 29.57 nv4_disp unless it says otherwise;
   the GL ICDs are the Windows 98 5.32 and 45.23 nvopengl, the resource manager XP 29.57 nv4_mini) and expects what
   the API that driver implements asks for. Bypass and fog arithmetic follow envytools' pgraph_celsius_xf_bypass. */

/* Two triangles that cover the whole 32x32 target. */
static const float screen_a[6] = { -4.0f, -4.0f, 40.0f, -4.0f, -4.0f, 40.0f };
static const float screen_b[6] = { 40.0f, -4.0f, 40.0f, 40.0f, -4.0f, 40.0f };

/* Pre-transformed vertices as nvSetCelsiusTransform sets them up: 3E8h bit 0, scale row 440h and offset row 450h,
   window = p x scale + offset + 2048. (ox, oy, oz) are the offsets without the 2048 bias. */
static void
bypass_rows(nvc *n, float sx, float sy, float sz, float ox, float oy, float oz)
{
    nvc_m(n, OBJ, 0x3E8, 1);
    mf4(n, 0x440, sx, sy, sz, 1.0f);
    mf4(n, 0x450, ox - 2048.0f, oy - 2048.0f, oz, 0.0f);
}

/* A triangle of pre-transformed vertices through VERTEX_POS_4F (x, y, z, rhw). */
static void
draw_bypass(nvc *n, const float *v, float z, float rhw, u32 argb)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(argb));
        mf4(n, 0xC18, v[2 * i], v[2 * i + 1], z, rhw);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

/* The input positions that `scale` and the offset (ox, oy) take to the window positions `v`. */
static void
tri_unmap(float *out, const float *v, float scale, float ox, float oy)
{
    unsigned i;
    for (i = 0; i < 3; i++) {
        out[2 * i]     = (v[2 * i] - ox) / scale;
        out[2 * i + 1] = (v[2 * i + 1] - oy) / scale;
    }
}

/* A textured triangle whose texture coordinates are its window position times `scale`. */
static void
draw_texcoords(nvc *n, const float *v, float scale)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        nvc_mf(n, OBJ, 0xC90, v[2 * i] * scale);
        nvc_mf(n, OBJ, 0xC94, v[2 * i + 1] * scale);
        mf3(n, 0xC00, v[2 * i], v[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

/* The fog final combiner of nvSetCelsiusSpecularFogCombiner: A = fog alpha, B = primary, C = fog colour. The fog is
   magenta, whose red and blue bytes are alike in either byte order. */
static void
fog_combiner(nvc *n)
{
    nvc_m(n, OBJ, 0x2A8, 0x00FF00FFu);
    nvc_m(n, OBJ, 0x288, 0x13040300u);
    nvc_m(n, OBJ, 0x28C, 0x20001400u);
    nvc_m(n, OBJ, 0x2A4, 1);
}

/* Green under that fog at factor f: f x green + (1 - f) x magenta. */
static u32
fogged_green(float f)
{
    u32 g = (u32) (f * 255.0f + 0.5f), m = 255 - g;
    return 0xFF000000u | m << 16 | g << 8 | m;
}

/* INDEX8 (format 0Bh) through 256 A8R8G8B8 palette entries, which nvSetCelsiusTexturePalette points 250h at: the
   offset, bit 0 clear for DMA A (the 5.32 GL ICD's sub_696363F0 alike). Every texel is index 5, entry 5 green. */
static void
c_texture_palette(nvc *n)
{
    static nvc_target t;
    static u32        palette[256];
    celsius           c;
    u32               green = 0xFF00FF00u, texels = 0x05050505u, off, pal;
    unsigned          i;
    nvc_case_begin(n, "%02X-texture-palette", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    for (i = 0; i < 256; i++)
        palette[i] = i == 5 ? green : 0xFFFF0000u;
    off = nvc_vram_alloc(n, 256, 256);
    pal = nvc_vram_alloc(n, sizeof(palette), 256);
    nvc_vram_write(n, off, &texels, sizeof(texels));
    nvc_vram_write(n, pal, palette, sizeof(palette));
    unit0(n, off, 0x111115D1u);
    nvc_m(n, OBJ, 0x250, pal);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Texture format 1, which the 5.32 GL ICD (sub_69527960) gives GL_ALPHA and GL_INTENSITY textures: either way the
   texel is the alpha. Constant 0 (green) is the colour, the texel's 40h the alpha, blended SRC_ALPHA,
   INV_SRC_ALPHA; the texel's colour channels are not read. */
static void
c_texture_a8(nvc *n)
{
    static nvc_target t;
    celsius           c;
    blend_ctx         b      = { 0x8006, 0x302, 0x303, 0x4000FF00u, 0 };
    u32               texels = 0x40404040u, off;
    nvc_case_begin(n, "%02X-texture-a8", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    off = nvc_vram_alloc(n, 256, 256);
    nvc_vram_write(n, off, &texels, sizeof(texels));
    unit0(n, off, 0x111110D1u);
    textured_combiner(n);
    nvc_m(n, OBJ, 0x268, 0x01200000u); /* constant 0 x one into spare0; the alpha is texture 0's (028Ch) */
    nvc_m(n, OBJ, 0x270, 0xFF00FF00u);
    nvc_m(n, OBJ, 0x304, 1);
    nvc_m(n, OBJ, 0x344, 0x302);
    nvc_m(n, OBJ, 0x348, 0x303);
    nvc_m(n, OBJ, 0x358, 0x00010101u);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, blended, &b);
    t.tolerance = 2;
    t.note      = "blend rounding is not documented";
    nvc_case_end(n, &t);
}

/* An 8x8 cube map, faces in OpenGL's order (+X, -X, +Y, -Y, +Z, -Z, each 128 bytes), as the 5.32 GL ICD
   (sub_69527960) sets TEX_FORMAT bit 2 for GL_TEXTURE_CUBE_MAP. Direction (0, 0, 1) reads face +Z, the green one. */
static void
c_texture_cube(nvc *n)
{
    static nvc_target t;
    static u16        faces[6 * 64];
    celsius           c;
    u32               green = 0xFF00FF00u, off;
    unsigned          i;
    nvc_case_begin(n, "%02X-texture-cube", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    for (i = 0; i < 6 * 64; i++)
        faces[i] = i / 64 == 4 ? 0x07E0 : 0xF800;
    off = nvc_vram_alloc(n, sizeof(faces), 256);
    nvc_vram_write(n, off, faces, sizeof(faces));
    unit0(n, off, 0x333312D5u); /* 8x8 RGB565, cube, clamp to edge */
    textured_combiner(n);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        mf4(n, 0xCA0, 0, 0, 1.0f, 1.0f);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    t.note = "face order as OpenGL and Direct3D number the faces";
    nvc_case_end(n, &t);
}

/* Texture colour key as nvSetCelsiusTextureState writes COLORKEYENABLE: control bits 1:0 = 3 and 2ACh = the texel's
   raw value (nvCalculateColorKey); a matching texel is not drawn (the driver's clip-plane emulation kills pixels the
   same way). tri_back samples green, then tri_main the keyed red texel. */
static void
c_texture_key(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-texture-key", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    unit0(n, texture_2x2(n), 0x111112D1u);
    nvc_m(n, OBJ, 0x228, 0x40000003u);
    nvc_m(n, OBJ, 0x2AC, 0xF800u);
    textured_combiner(n);
    draw_textured(n, tri_back, 0.25f, 0.75f);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_back, const_color, &green);
    nvc_case_end(n, &t);
}

/* The colour key of an INDEX8 texture: nvCalculateColorKey sends 2ACh as the keyed index's palette entry, A8R8G8B8,
   which the texels' palette colours are compared with. Texel (0, 0) index 6, red, keyed; (0, 1) index 5, green.
   tri_back samples green, then tri_main the keyed texel. */
static void
c_texture_palette_key(nvc *n)
{
    static nvc_target t;
    static u32        palette[256];
    celsius           c;
    u32               green = 0xFF00FF00u, texels = 0x05050606u, off, pal;
    unsigned          i;
    nvc_case_begin(n, "%02X-texture-palette-key", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    for (i = 0; i < 256; i++)
        palette[i] = i == 5 ? green : 0xFFFF0000u;
    off = nvc_vram_alloc(n, 256, 256);
    pal = nvc_vram_alloc(n, sizeof(palette), 256);
    nvc_vram_write(n, off, &texels, sizeof(texels));
    nvc_vram_write(n, pal, palette, sizeof(palette));
    unit0(n, off, 0x111115D1u);
    nvc_m(n, OBJ, 0x250, pal);
    nvc_m(n, OBJ, 0x228, 0x40000003u);
    nvc_m(n, OBJ, 0x2AC, palette[6]);
    textured_combiner(n);
    draw_textured(n, tri_back, 0.25f, 0.75f);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_back, const_color, &green);
    nvc_case_end(n, &t);
}

/* LOD bias as nvTranslateLODBias encodes it (the 5.32 GL ICD's sub_69527C90 alike): round(bias x 256) in 248h bits
   12:0. Six levels of 32x32, level 0 red, 1 green, 2 blue, 3 and smaller white, nearest mipmap nearest; the texture
   coordinates step 4 texels of level 0 a pixel, so level 2 without a bias. */
static void
c_lod_bias(nvc *n, int bias)
{
    static nvc_target t;
    static u16        texels[1408];
    celsius           c;
    u32               want = bias < 0 ? 0xFF00FF00u : 0xFFFFFFFFu, off;
    unsigned          i;
    nvc_case_begin(n, "%02X-lod-bias-%s", celsius_class(n), bias < 0 ? "m1" : "p1");
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    for (i = 0; i < 1408; i++)
        texels[i] = i < 1024 ? 0xF800 : i < 1280 ? 0x07E0
            : i < 1344                           ? 0x001F
                                                 : 0xFFFF;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x115562D1u);
    nvc_m(n, OBJ, 0x228, 0x40014000u); /* last level 5 */
    nvc_m(n, OBJ, 0x248, 0x13000000u | (bias < 0 ? 0x1F00u : 0x0100u));
    textured_combiner(n);
    draw_texcoords(n, tri_main, 0.125f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &want);
    nvc_case_end(n, &t);
}

/* Window clip rectangle 0 as nvSetCelsiusTransform writes the Direct3D viewport: 2C0h = (x - 800h) & FFFh |
   (x + w + 7FFh) << 16, 2E0h the same for y. Pixels 8-23 by 4-19 under a fill of the whole target. */
static void
c_window_clip(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u, x, y;
    nvc_case_begin(n, "%02X-window-clip", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x2C0, 0x08170808u);
    nvc_m(n, OBJ, 0x2E0, 0x08130804u);
    draw_flat(n, screen_a, 0.0f, green);
    draw_flat(n, screen_b, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    for (y = 4; y < 20; y++)
        for (x = 8; x < 24; x++)
            t.ref[y * t.w + x] = nvc_encode(t.fmt, green);
    nvc_case_end(n, &t);
}

/* ZBIAS 16 as nvSetCelsiusMiscState writes it: the three offset enables, 384h = -0.25 x 16 (factor), 388h = -16
   (units). A red triangle, then a green one at the same depth, LESS: the offset brings the green one in front. */
static void
c_polygon_offset(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    float             z;
    nvc_case_begin(n, "%02X-polygon-offset", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 1, 0xFFFFFFFFu))
        return;
    z = 65535.0f * 0.5f;
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x35C, 1);
    nvc_m(n, OBJ, 0x354, 0x201);
    draw_flat(n, tri_main, z, 0xFFFF0000u);
    nvc_m(n, OBJ, 0x330, 1);
    nvc_m(n, OBJ, 0x334, 1);
    nvc_m(n, OBJ, 0x338, 1);
    nvc_mf(n, OBJ, 0x384, -4.0f);
    nvc_mf(n, OBJ, 0x388, -16.0f);
    draw_flat(n, tri_main, z, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    t.note = "the size of a unit is open; any positive unit puts the second triangle in front";
    nvc_case_end(n, &t);
}

/* The Direct3D viewport's MinZ and MaxZ as nvSetCelsiusTransform writes them in T&L mode: 394h/398h = MinZ, MaxZ x
   the depth scale, a clip range. Depth range 0.25-0.5: green at 0.375 draws, red at 0.75 and blue at 0.1 do not. The
   depth test is on with ALWAYS, so a range test at the depth stage and a clip in the transform agree. */
static void
c_depth_range(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    float             zmax  = 65535.0f;
    nvc_case_begin(n, "%02X-depth-range", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 1, 0xFFFFFFFFu))
        return;
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x354, 0x207);
    nvc_mf(n, OBJ, 0x394, zmax * 0.25f);
    nvc_mf(n, OBJ, 0x398, zmax * 0.5f);
    draw_flat(n, tri_main, zmax * 0.375f, green);
    draw_flat(n, tri_back, zmax * 0.75f, 0xFFFF0000u);
    draw_flat(n, tri_main, zmax * 0.1f, 0xFF0000FFu);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* DX8 point scale as nvSetCelsiusMiscState writes POINTSIZE, POINTSIZE_MIN/MAX and POINTSCALE_A/B/C for a viewport
   `height` high: min at least 0.0001, both under 63.87; the size doubled and the height halved while the size is
   under 32; 6F8h-700h = (A, B, C) x (range / size)^2 / height^2, 704h-70Ch = range = max - min, 710h = -min / range,
   714h = min, 3ECh = the size in eighths, 318h = 1. Direct3D draws size x height / sqrt(A + B d + C d^2) pixels. */
static void
point_scale(nvc *n, float size, float min, float max, float a, float b, float cc, float height)
{
    float range, k;
    min   = min <= 0.0f ? 0.0001f : min > 63.869f ? 63.869f
                                                  : min;
    max   = max > 63.87f ? 63.87f : max;
    range = max - min;
    while (size < 32.0f && height > 2.0f) {
        size += size;
        height *= 0.5f;
    }
    k = range / size / height;
    k *= k;
    mf3(n, 0x6F8, a * k, b * k, cc * k);
    mf3(n, 0x704, range, range, range);
    nvc_mf(n, OBJ, 0x710, -min / range);
    nvc_mf(n, OBJ, 0x714, min);
    nvc_m(n, OBJ, 0x3EC, (u32) (size * 8.0f) & 0x1FF);
    nvc_m(n, OBJ, 0x318, 1);
    nvc_m(n, OBJ, 0x31C, 0);
}

/* A point at (16, 16) of 4 pixels: 3ECh = 32 eighths, or the point scale of POINTSIZE 8 with A = 4096 on the 32-pixel
   viewport, 8 x 32 / 64 = 4. The middle 2x2 is drawn, nothing 4 or more pixels away; the band between is open. */
static void
c_point(nvc *n, int params)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u, x, y;
    nvc_case_begin(n, "%02X-point-%s", celsius_class(n), params ? "params" : "size");
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    if (params)
        point_scale(n, 8.0f, 0.0f, 64.0f, 4096.0f, 0.0f, 0.0f, 32.0f);
    else
        nvc_m(n, OBJ, 0x3EC, 32);
    nvc_m(n, OBJ, 0xDFC, 1);
    nvc_m(n, OBJ, 0xC6C, rgba(green));
    mf3(n, 0xC00, 16.0f, 16.0f, 0);
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < t.h; y++)
        for (x = 0; x < t.w; x++) {
            float dx = (float) x + 0.5f - 16.0f, dy = (float) y + 0.5f - 16.0f, d;
            dx = dx < 0 ? -dx : dx;
            dy = dy < 0 ? -dy : dy;
            d  = dx > dy ? dx : dy;
            if (d < 1.0f)
                t.ref[y * t.w + x] = nvc_encode(t.fmt, green);
            else if (d < 3.0f)
                t.care[y * t.w + x] = 0;
        }
    t.note = "the point's edge pixels are not compared";
    nvc_case_end(n, &t);
}

/* Table fog on pre-transformed vertices as nvCelsiusSetFogMode writes it in bypass: 29Ch the mode, 2A0h 1 (Z) or 2
   (W), 680h = (k, k, k), 6C4h = (bias, 0, 0). LINEAR: k = -1 / (end - start), bias = end / (end - start) + 1; EXP:
   k = -0.090168074 x density; EXP2: k = -density / (2 sqrt(5.5452)); bias 1.5. Direct3D's factor: (end - d) /
   (end - start), e^(-density d), e^(-(density d)^2), d the vertex z or w. */
typedef struct fog_case {
    u32   mode;
    u32   source; /* 1 z, 2 w */
    float a, b;   /* LINEAR: start and end; EXP and EXP2: the density in a */
    float d;      /* the vertices' z or w */
    float f;      /* Direct3D's fog factor */
} fog_case;

static const fog_case fog_cases[] = {
    { 0x2601, 2, 10.0f, 30.0f, 20.0f, 0.5f        },
    { 0x2601, 1, 0.2f,  0.8f,  0.5f,  0.5f        },
    { 0x0800, 2, 0.05f, 0.0f,  20.0f, 0.36787944f },
    { 0x0800, 1, 2.0f,  0.0f,  0.5f,  0.36787944f },
    { 0x0801, 2, 0.05f, 0.0f,  20.0f, 0.36787944f },
};

static void
c_fog_table(nvc *n, const fog_case *f)
{
    static nvc_target t;
    celsius           c;
    u32               want = fogged_green(f->f);
    float             k, bias;
    nvc_case_begin(n, "%02X-fog-table-%04X-%c", celsius_class(n), f->mode, f->source == 1 ? 'z' : 'w');
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    if (f->mode == 0x2601) {
        k    = -1.0f / (f->b - f->a);
        bias = f->b / (f->b - f->a) + 1.0f;
    } else {
        k    = f->mode == 0x0800 ? -0.090168074f * f->a : -f->a / (2.0f * nvc_sqrt(5.5452f));
        bias = 1.5f;
    }
    bypass_rows(n, 1.0f, 1.0f, 16777215.0f, 0, 0, 0);
    nvc_m(n, OBJ, 0x29C, f->mode);
    nvc_m(n, OBJ, 0x2A0, f->source);
    mf3(n, 0x680, k, k, k);
    mf3(n, 0x6C4, bias, 0, 0);
    fog_combiner(n);
    draw_bypass(n, tri_main, f->source == 1 ? f->d : 0.5f, f->source == 2 ? 1.0f / f->d : 1.0f, 0xFF00FF00u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &want);
    t.tolerance = 8;
    t.note      = "the fog factor's precision is not documented";
    nvc_case_end(n, &t);
}

/* The fog plane of a channel nothing has written 068Ch in: _nvHalGrInitCelsius_NV10 puts (0, 0, 1, 0) at PIPE 6780h,
   and transform row 36h Z, the plane's f0, at 1.0, when the object is made, and the RM loads them through
   400F50h/400F54h at the channel's next switch, before it writes CTX_USER (the core makes the object with PGRAPH on
   the other channel, seeds_context). T&L linear fog from the plane (2A0h = 2), 680h = (bias 2, k -0.005, 0) as
   nvCelsiusSetFogMode writes start 0, end 200; eye z 100 gives 0.5. A zero plane gives no fog. */
static void
c_fog_plane_default(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               want = fogged_green(0.5f);
    nvc_case_begin(n, "%02X-fog-plane-default", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    nvc_m(n, OBJ, 0x29C, 0x2601);
    nvc_m(n, OBJ, 0x2A0, 2);
    mf3(n, 0x680, 2.0f, -0.005f, 0);
    fog_combiner(n);
    draw_flat(n, tri_main, 100.0f, 0xFF00FF00u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &want);
    t.tolerance = 8;
    t.note      = "the fog factor's precision is not documented";
    nvc_case_end(n, &t);
}

/* The default fog plane under the chip's class and, on NV15, under 56h as well, before any case of the channel writes
   068Ch: the two classes share the channel's Celsius state, so the 56h pass that comes later would see the plane the
   96h cases left. */
static void
c_fog_plane_defaults(nvc *n)
{
    if (celsius_as)
        return;
    c_fog_plane_default(n);
    if (n->chip >= 0x15) {
        celsius_as = 0x56;
        c_fog_plane_default(n);
        celsius_as = 0;
    }
}

/* Bypass scale and offset as nvSetCelsiusTransform writes them for 2x antialiasing: 440h = (2, 2, 0, 1), 450h with
   the offsets 3 and 1. The inputs are tri_main taken back through them. */
static void
c_bypass_rows(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    float             v[6];
    nvc_case_begin(n, "%02X-bypass-rows", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    bypass_rows(n, 2.0f, 2.0f, 0, 3.0f, 1.0f, 0);
    tri_unmap(v, tri_main, 2.0f, 3.0f, 1.0f);
    draw_bypass(n, v, 0, 1.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* nvSetCelsiusTransform's flipped depth on 24-bit Z: 440h.z = -0.5 x the depth scale, 450h.z = the depth scale, so
   z 0.2 lands at 0.9 and z 0.8 at 0.6. Green at 0.2, then red at 0.8, LESS: red is the nearer. */
static void
c_bypass_zrows(nvc *n)
{
    static nvc_target t;
    celsius           c;
    tri3d             tris[2];
    float             zmax = 16777215.0f;
    nvc_case_begin(n, "%02X-bypass-zrows", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_A8R8G8B8, 1, 0xFFFFFFFFu))
        return;
    nvc_copy(tris[0].xy, tri_main, sizeof(tri_main));
    tris[0].z    = zmax * 0.9f;
    tris[0].argb = 0xFF00FF00u;
    nvc_copy(tris[1].xy, tri_back, sizeof(tri_back));
    tris[1].z    = zmax * 0.6f;
    tris[1].argb = 0xFFFF0000u;
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x35C, 1);
    nvc_m(n, OBJ, 0x354, 0x201);
    bypass_rows(n, 1.0f, 1.0f, -0.5f * zmax, 0, 0, zmax);
    draw_bypass(n, tris[0].xy, 0.2f, 1.0f, tris[0].argb);
    draw_bypass(n, tris[1].xy, 0.8f, 1.0f, tris[1].argb);
    nvc_sync(n, OBJ, "draw");
    ref_scene(&t, tris, 2, 1, zmax + 1.0f);
    nvc_case_end(n, &t);
}

/* W buffer: for D3DZB_USEW 30.82's Direct3D (sub_B02D1100) sends CONFIG 290h with bit 16, the CONFIG_A bit 23 that
   54h's CONTROL bit 23 sets on NV10. A far red triangle (1/RHW 0.5), then a near green one (0.25), both at window Z
   one half, LESS with writes, through the bypass with W scale 1: by W the near one is in front where they overlap,
   by Z it fails there. The zeta word at (14, 12), under green, is logged as INFO: how the chip stores W is not
   documented. A 16-bit target gets Z16, a 32-bit one Z24S8. */
static void
c_wbuffer(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_target        zt;
    celsius           c;
    tri3d             tris[2];
    nvc_case_begin(n, "%02X-wbuffer-s%X", celsius_class(n), fmt);
    if (celsius_begin(n, &c, &t, fmt, 1, 0xFFFFFFFFu))
        return;
    nvc_copy(tris[0].xy, tri_back, sizeof(tri_back));
    tris[0].z    = 0.5f;
    tris[0].argb = 0xFFFF0000u;
    nvc_copy(tris[1].xy, tri_main, sizeof(tri_main));
    tris[1].z    = 0.25f;
    tris[1].argb = 0xFF00FF00u;
    nvc_m(n, OBJ, 0x290, 0x00110001u);
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x35C, 1);
    nvc_m(n, OBJ, 0x354, 0x201);
    bypass_rows(n, 1.0f, 1.0f, c.z24 ? 16777215.0f : 65535.0f, 0, 0, 0);
    draw_bypass(n, tris[0].xy, 0.5f, 1.0f / tris[0].z, tris[0].argb);
    draw_bypass(n, tris[1].xy, 0.5f, 1.0f / tris[1].z, tris[1].argb);
    nvc_sync(n, OBJ, "draw");
    zt        = t;
    zt.offset = c.zeta;
    nvc_log(n, "  INFO zeta at (14, 12) under 1/RHW 0.25: %08X", nvc_target_get(n, &zt, 14, 12));
    ref_scene(&t, tris, 2, 1, 1.0f);
    t.note = "W depth compared only by order: 1/RHW 0.25 before 0.5";
    nvc_case_end(n, &t);
}

/* 1648h-1654h, which the 45.23 GL ICD sends (sub_6958C600) and the RM keeps
   (nvHalGrSetViewportOffsetBased_NV10): on the fourth word it loads PIPE 64D0h, the bypass offset row 450h also
   writes. Offset 450h = 0, then 1648h = 4, 2; the inputs are tri_main less (4, 2). The software method tables of the
   5.32 (Windows 98) and 6.50 (Windows 2000/XP) RMs have no 1648h: for 56h, 96h and 1196h only 010Ch, 072Ch and, on
   56h, 1628h. 6.50 drops the trapped methods; 5.32 sends them back through PFIFO CACHE0 with PGRAPH's FIFO access
   off and waits for CACHE0 to drain, which hangs the guest. XP 29.57 is the first RM seen with the method. */
static void
c_sw_viewport_offset(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    float             v[6];
    nvc_case_begin(n, "%02X-sw-1648", celsius_class(n));
    if (driver_major(n) < 29) {
        nvc_case_skip(n, "the RM has no software method 1648h");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    bypass_rows(n, 1.0f, 1.0f, 0, 0, 0, 0);
    mf4(n, 0x1648, 4.0f - 2048.0f, 2.0f - 2048.0f, 0, 0);
    tri_unmap(v, tri_main, 1.0f, 4.0f, 2.0f);
    draw_bypass(n, v, 0, 1.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* 1628h-1630h on 56h, which the 3.68 and 45.23 GL ICDs send and the RM writes to PIPE 6AA0h, the material factor
   (nvHalGrSetMaterialEmission_NV10): 56h's own 03A8h-03B0h are warning methods. Lit, no lights, colour material on
   ambient (0298h bit 1): base = vertex colour x scene ambient (0) + material factor (0, 1, 0), green. */
static void
c_sw_material_emission(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "56-sw-1628");
    nvc_target_init(n, &t, NVC_S_R5G6B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (celsius_setup(n, &c, 0x56, &t, 0, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    light_common(n);
    nvc_m(n, OBJ, 0x298, 2);
    nvc_m(n, OBJ, 0x3BC, 0);
    nvc_m(n, OBJ, 0x314, 1);
    mf3(n, 0x1628, 0, 1.0f, 0);
    draw_lit(n, tri_main);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* 010Ch = 6 then 7, which the GL ICDs send (5.32 sub_69643A60): the RM saves the current vertex (PIPE 4400h), the
   arrays and the raster words to its own memory and puts them back (_nvHalClass056GetState, nvHalGrGetState_NV10).
   Green is current at the save, red after it, and COLOR_MASK writes nothing after it; the restore makes green current
   for vertices that bring no colour and puts CONFIG_A (400E70h), which holds the colour mask, back. */
static void
c_sw_state(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    unsigned          i;
    nvc_case_begin(n, "%02X-sw-010C", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0xC6C, rgba(green));
    nvc_m(n, OBJ, 0x10C, 6);
    nvc_m(n, OBJ, 0xC6C, rgba(0xFFFF0000u));
    nvc_m(n, OBJ, 0x358, 0);
    nvc_m(n, OBJ, 0x10C, 7);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++)
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* X1R5G5B5 targets: nvSetCelsiusSurfaceFormat writes code 1 (X1R5G5B5_Z1R5G5B5) for D3DFMT_X1R5G5B5; code 2
   (X1R5G5B5_X1R5G5B5) is the other 16-bit layout envytools lists. */
static void
c_flat_x1r5g5b5(nvc *n, u32 fmt, u32 code)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-flat-s%X", celsius_class(n), fmt);
    if (celsius_begin(n, &c, &t, fmt, 0, 0))
        return;
    nvc_m(n, OBJ, 0x208, 0x100u | code);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Pixel (x, y) of a swizzled 32x32 target: x in the even bits, y in the odd ones. */
static u32
morton32(u32 x, u32 y)
{
    u32      m = 0;
    unsigned b;
    for (b = 0; b < 5; b++)
        m |= ((x >> b) & 1) << (2 * b) | ((y >> b) & 1) << (2 * b + 1);
    return m;
}

/* Render to a power-of-two texture: nvSetCelsiusSurfaceFormat writes 208h = code | 200h | log2 W << 16 | log2 H << 24
   for the texture's swizzled copy. The 64-byte pitch makes memory pixel m the target's linear pixel m. */
static void
c_target_swizzled(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u, x, y;
    nvc_case_begin(n, "%02X-target-swizzled", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x208, 0x05050203u);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < t.h; y++)
        for (x = 0; x < t.w; x++) {
            int cov = coverage(tri_main, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
            u32 m   = morton32(x, y);
            if (cov < 0)
                t.care[m] = 0;
            else if (cov > 0)
                t.ref[m] = nvc_encode(t.fmt, green);
        }
    t.note = "the BMP shows memory order";
    nvc_case_end(n, &t);
}

/* Warnings (envytools' MthdTest::warn): a raster state method inside a primitive is ignored with warning 4, an enable
   other than 0 or 1 with warning 1. No NVIDIA driver relies on either, nor reads NOTIFY bits 30:28. */
static void
c_warn_in_primitive(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    unsigned          i;
    nvc_case_begin(n, "%02X-warn-in-primitive", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(green));
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
        if (i == 0)
            nvc_m(n, OBJ, 0x358, 0); /* COLOR_MASK all off, ignored */
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_m(n, OBJ, 0x358, 0x01010101u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

static void
c_warn_value(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-warn-value", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 1, 0))
        return;
    nvc_m(n, OBJ, 0x354, 0x201);
    nvc_m(n, OBJ, 0x30C, 3); /* DEPTH_TEST_ENABLE 3: ignored, the test stays off; on, LESS against 0 drew nothing */
    draw_flat(n, tri_main, 65535.0f * 0.5f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* WARNING 2 arms the warning report and asks for its interrupt: the warning that follows raises NOTIFY with NSOURCE
   NOTIFICATION, which the resource manager takes as a notification with NOTIFY bits 16 and 20 clear. The channel goes
   on: the triangle after it draws. No NVIDIA driver sends WARNING to Celsius, so this shows only that the RM takes
   the interrupt. The 71.x RMs (71.84, 71.86, 71.89) take a NOTIFICATION with no notify pending as a graphics
   exception: Xid 13 with the trapped method, then PFIFO and PGRAPH reset through PMC_ENABLE and the channel is
   lost, so the case is skipped there. */
static void
c_warn_report(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-warn-report", celsius_class(n));
    if (driver_major(n) >= 71) {
        nvc_case_skip(n, "the RM resets the engines on the warning's interrupt");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x108, 2);
    nvc_m(n, OBJ, 0x30C, 3); /* DEPTH_TEST_ENABLE 3: warning 1 */
    nvc_sync(n, OBJ, "warning");
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* FLIP_WAIT with data 1 after read 0, write 1, modulus 2. The drivers send 0130h = 0 only (5.32 nvdd32 sub_B00C1710,
   5.32 GL ICD sub_696460D0) and envytools leaves the method untested, so the case only shows whether it completes. */
static void
c_flip_wait(nvc *n)
{
    u32 h;
    if (celsius_as)
        return; /* 96h only: NV15's 56h pass leaves it out */
    nvc_case_begin(n, "96-flip-wait");
    if (n->chip < 0x15) {
        nvc_case_skip(n, "class 56h has no flip methods");
        return;
    }
    h = nvc_object_get(n, 0x96, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x120, 0);
    nvc_m(n, OBJ, 0x124, 1);
    nvc_m(n, OBJ, 0x128, 2);
    nvc_m(n, OBJ, 0x130, 1);
    nvc_sync(n, OBJ, "flip wait");
    nvc_case_end(n, 0);
}

/* ---- matrix cases: methods the cases above do not send ---- */

/* SYNC (0110h) takes any value and changes no state (envytools' MthdSync); the triangle after it draws. */
static void
c_sync(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-sync", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x110, 0xDEADBEEFu);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* FLIP_INCR_WRITE (012Ch) after read 0, write 0, modulus 2 makes the write index 1, so FLIP_WAIT (0130h) completes;
   left at 0 it would wait for ever. The 5.32 Direct3D driver sends 012Ch then 0130h = 0 (nvdd32 sub_B00C1710). */
static void
c_flip_incr_write(nvc *n)
{
    u32 h;
    if (celsius_as)
        return; /* 96h only: NV15's 56h pass leaves it out */
    nvc_case_begin(n, "96-flip-incr-write");
    if (celsius_class(n) != 0x96) {
        nvc_case_skip(n, "class 56h has no flip methods");
        return;
    }
    h = nvc_object_get(n, 0x96, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x120, 0);
    nvc_m(n, OBJ, 0x124, 0);
    nvc_m(n, OBJ, 0x128, 2);
    nvc_m(n, OBJ, 0x12C, 0);
    nvc_m(n, OBJ, 0x130, 0);
    nvc_sync(n, OBJ, "flip wait");
    nvc_case_end(n, 0);
}

/* VERTEX_POS_3I (0C10h x, y; 0C14h z) and VERTEX_POS_4I (0C28h x, y; 0C2Ch z, w): signed shorts, the vertex sent on
   the last word (rnndb's nv10_3d.xml; the model as envytools' MthdCelsiusVtxAttrShort reads them). */
static void
c_vertex_pos_short(nvc *n, int four)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    unsigned          i;
    nvc_case_begin(n, "%02X-vertex-pos-%ci", celsius_class(n), four ? '4' : '3');
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        u32 xy = ((u32) tri_main[2 * i] & 0xFFFF) | (u32) tri_main[2 * i + 1] << 16;
        nvc_m(n, OBJ, 0xC6C, rgba(green));
        nvc_m(n, OBJ, four ? 0xC28 : 0xC10, xy);
        nvc_m(n, OBJ, four ? 0xC2C : 0xC14, four ? 1u << 16 : 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* VERTEX_COL_4F (0C50h-0C5Ch R, G, B, A) and VERTEX_COL_3F (0C60h-0C68h, alpha 1): the primary colour as floats. */
static void
c_vertex_color_float(nvc *n, int four)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    unsigned          i;
    nvc_case_begin(n, "%02X-vertex-col-%cf", celsius_class(n), four ? '4' : '3');
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        if (four)
            mf4(n, 0xC50, 0, 1.0f, 0, 1.0f);
        else
            mf3(n, 0xC60, 0, 1.0f, 0);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Texture coordinates of the worked 2x2 texture (red, blue / green, white) through each unit's other vertex methods:
   unit 0's shorts VERTEX_TX0_2I (0C98h s, t) and _4I (0CB0h s, t; 0CB4h r, q), unit 1's floats VERTEX_TX1_2F
   (0CB8h, 0CBCh) and _4F (0CC8h-0CD4h) and shorts VERTEX_TX1_2I (0CC0h) and _4I (0CD8h, 0CDCh). Shorts are whole
   texels' worth, so the unit's texture matrix takes a quarter: (3, 1) is (0.75, 0.25), the blue texel; the floats
   give (0.75, 0.25) themselves. The other unit samples a white 1x1 texture and the combiner multiplies the two. */
static void
c_vertex_texcoord(nvc *n, unsigned unit, const char *form)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu, white = 0xFFFFFFFFu, off2, off1;
    const int         shorts = form[1] == 'i';
    unsigned          i;
    nvc_case_begin(n, "%02X-vertex-tx%u-%s", celsius_class(n), unit, form);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off2 = texture_2x2(n);
    off1 = nvc_vram_alloc(n, 128, 256);
    nvc_vram_write(n, off1, &white, 4);
    unit0(n, unit ? off1 : off2, unit ? 0x110012D1u : 0x111112D1u);
    nvc_m(n, OBJ, 0x21C, unit ? off2 : off1);
    nvc_m(n, OBJ, 0x224, unit ? 0x111112D1u : 0x110012D1u);
    nvc_m(n, OBJ, 0x22C, 0x40000000u);
    nvc_m(n, OBJ, 0x24C, 0x11000000u);
    textured_combiner(n);
    nvc_m(n, OBJ, 0x268, 0x08090000u);
    if (shorts) {
        identity(n, 0x540 + 0x40 * unit, 4);
        nvc_mf(n, OBJ, 0x540 + 0x40 * unit, 0.25f);
        nvc_mf(n, OBJ, 0x554 + 0x40 * unit, 0.25f);
        nvc_m(n, OBJ, 0x3E0 + 4 * unit, 1);
    }
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        if (!unit && form[0] == '2')
            nvc_m(n, OBJ, 0xC98, 3 | 1u << 16);
        else if (!unit) {
            nvc_m(n, OBJ, 0xCB0, 3 | 1u << 16);
            nvc_m(n, OBJ, 0xCB4, 1u << 16);
        } else if (shorts && form[0] == '2')
            nvc_m(n, OBJ, 0xCC0, 3 | 1u << 16);
        else if (shorts) {
            nvc_m(n, OBJ, 0xCD8, 3 | 1u << 16);
            nvc_m(n, OBJ, 0xCDC, 1u << 16);
        } else if (form[0] == '2') {
            nvc_mf(n, OBJ, 0xCB8, 0.75f);
            nvc_mf(n, OBJ, 0xCBC, 0.25f);
        } else
            mf4(n, 0xCC8, 0.75f, 0.25f, 0, 1.0f);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* TEX_FORMAT code 00h, luminance (Y8: the byte as R, G and B), as nouveau's nv10 Mesa driver uses it for
   GL_LUMINANCE8 (nv10_state_tex.c): texels 80h draw grey 808080h on an X8R8G8B8 target. */
static void
c_texture_l8(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               grey = 0xFF808080u, texels = 0x80808080u, off;
    nvc_case_begin(n, "%02X-texture-l8", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    off = nvc_vram_alloc(n, 256, 256);
    nvc_vram_write(n, off, &texels, sizeof(texels));
    unit0(n, off, 0x11111051u);
    textured_combiner(n);
    nvc_m(n, OBJ, 0x358, 0x00010101u);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &grey);
    nvc_case_end(n, &t);
}

/* A rectangle texture (format 11h, R5G6B5_RECT), 4x2 texels pitched 64 bytes apart (0230h) and sized by 0240h
   (width 31:16, height 15:0), addressed in texels: (1.5, 0.5) is the blue one. The format word as Mesa's
   nv10_state_tex.c builds it for GL_TEXTURE_RECTANGLE: clamp to edge, one level, the log2 sizes rounded up. */
static void
c_texture_rect(nvc *n)
{
    static nvc_target t;
    static const u16  texels[36] = { 0xF800, 0x001F, 0x07E0, 0xFFFF, [32] = 0x07E0, 0xFFFF, 0xF800, 0x001F };
    celsius           c;
    u32               blue = 0xFF0000FFu, off;
    nvc_case_begin(n, "%02X-texture-rect", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x331218D1u);
    nvc_m(n, OBJ, 0x230, 64u << 16);
    nvc_m(n, OBJ, 0x240, 4u << 16 | 2);
    textured_combiner(n);
    draw_textured(n, tri_main, 1.5f, 0.5f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* TEX_FORMAT bits 27 (S) and 31 (T), which nvSetCelsiusTextureState (XP 29.57) sets for D3DRS_WRAPn: the coordinate
   takes the short way round between vertices. An 8x8 texture is green in the four texels about the seam along the
   axis and red in the middle four; vertices at 7/8, 1/8 and 7/8 of the map span 7/8 to 9/8 when wrapped (green) and
   cross the red middle when not. Wrap mode 1 on both axes, as the driver pairs them. */
static void
c_wrap_cylindrical(nvc *n, int axis_t)
{
    static nvc_target  t;
    static const float along[3] = { 0.875f, 0.125f, 0.875f };
    u16                texels[64];
    celsius            c;
    u32                green = 0xFF00FF00u, off;
    unsigned           x, y, i;
    nvc_case_begin(n, "%02X-wrap-cylindrical-%c", celsius_class(n), axis_t ? 't' : 's');
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++)
            texels[nvc_morton(x, y, 3, 3)] = (((axis_t ? y : x) + 2) & 7) < 4 ? 0x07E0 : 0xF800;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, axis_t ? 0x913312D1u : 0x193312D1u);
    textured_combiner(n);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        nvc_mf(n, OBJ, 0xC90, axis_t ? 0.5f : along[i]);
        nvc_mf(n, OBJ, 0xC94, axis_t ? along[i] : 0.5f);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* What nvSetCelsiusD3DDefaults (XP 29.57) writes besides the state the cases set: TEX control C (0238h/023Ch) 0 and
   03F0h 3, both of unknown meaning; the textured draw after them is unchanged. */
static void
c_d3d_defaults(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu;
    nvc_case_begin(n, "%02X-d3d-defaults", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x238, 0);
    nvc_m(n, OBJ, 0x23C, 0);
    nvc_m(n, OBJ, 0x3F0, 3);
    unit0(n, texture_2x2(n), 0x111112D1u);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.75f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* LIGHT_MODEL (0294h) bit 2: a positional light's attenuation is k0 + k1 d + k2 d^2 itself, clear its reciprocal.
   The light sits far above the triangle, within its range, so N.L is 1, and k1 = k2 = 0: k0 2 with the bit clear and k0 0.5 with it
   set both give half the diffuse red; reading the bit the other way gives full red. */
static void
c_attenuation(nvc *n, int direct)
{
    static nvc_target t;
    celsius           c;
    u32               half_red = 0xFF800000u;
    nvc_case_begin(n, "%02X-attenuation-%s", celsius_class(n), direct ? "direct" : "reciprocal");
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    light_common(n);
    nvc_m(n, OBJ, 0x294, direct ? 4 : 0);
    nvc_mf(n, OBJ, 0x824, 1.0e7f); /* local range past the light */
    mf3(n, 0x85C, 16.0f, 16.0f, 1.0e6f);
    mf3(n, 0x868, direct ? 0.5f : 2.0f, 0, 0);
    nvc_m(n, OBJ, 0x3BC, 2);
    nvc_m(n, OBJ, 0x314, 1);
    draw_lit(n, tri_main);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &half_red);
    t.tolerance = 2;
    t.note      = "LT keeps a 13-bit fraction";
    nvc_case_end(n, &t);
}

/* MATERIAL_FACTOR (03A8h-03B0h), the 5.32 GL ICD's emission (sub_696316C0): lit, no lights, colour material on
   ambient (0298h bit 1), so the colour is vertex colour x scene ambient (0) + the factor (0, 1, 0), green. */
static void
c_material_factor(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-material-factor", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    light_common(n);
    nvc_m(n, OBJ, 0x298, 2);
    nvc_m(n, OBJ, 0x3BC, 0);
    nvc_m(n, OBJ, 0x314, 1);
    mf3(n, 0x3A8, 0, 1.0f, 0);
    draw_lit(n, tri_main);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* VERTEX_NOR_3I (0C40h x, y; 0C44h z): normalized shorts (2v + 1) / 65535, so x 7FFFh is 1.0 and 0 is nearly 0; the
   worked lit triangle's normal (1, 0, 0) gives full red. */
static void
c_normal_short(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               red = 0xFFFF0000u;
    unsigned          i;
    nvc_case_begin(n, "%02X-vertex-nor-3i", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    light_common(n);
    nvc_m(n, OBJ, 0x3BC, 1);
    nvc_m(n, OBJ, 0x314, 1);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC40, 0x7FFF);
        nvc_m(n, OBJ, 0xC44, 0);
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &red);
    nvc_case_end(n, &t);
}

/* T&L fog from the vertex's own value (FOG_COORD 0, VERTEX_FOG_1F 0CE0h): 0680h = (0, 1, 0) makes v the value, and
   1.5 under LINEAR (factor v - 1) gives 0.5. */
static void
c_fog_vertex(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               want = fogged_green(0.5f);
    unsigned          i;
    nvc_case_begin(n, "%02X-fog-vertex", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    nvc_m(n, OBJ, 0x29C, 0x2601);
    nvc_m(n, OBJ, 0x2A0, 0);
    mf3(n, 0x680, 0, 1.0f, 0);
    fog_combiner(n);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(0xFF00FF00u));
        nvc_mf(n, OBJ, 0xCE0, 1.5f);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &want);
    t.tolerance = 8;
    t.note      = "the fog factor's precision is not documented";
    nvc_case_end(n, &t);
}

/* T&L fog from an eye plane (FOG_COORD 2): plane (0, 0, 0.25, 25) at eye z 100 gives q = 50, and 0680h = (2, -0.01,
   0) gives v = 2 f0 - 0.01 q = 1.5, factor 0.5, with f0 transform row 36h Z, which the RM seeds at 1.0. */
static void
c_fog_plane(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               want = fogged_green(0.5f);
    nvc_case_begin(n, "%02X-fog-plane", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    nvc_m(n, OBJ, 0x29C, 0x2601);
    nvc_m(n, OBJ, 0x2A0, 2);
    mf3(n, 0x680, 2.0f, -0.01f, 0);
    mf4(n, 0x68C, 0, 0, 0.25f, 25.0f);
    fog_combiner(n);
    draw_flat(n, tri_main, 100.0f, 0xFF00FF00u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &want);
    t.tolerance = 8;
    t.note      = "the fog factor's precision is not documented";
    nvc_case_end(n, &t);
}

/* Direct3D's vertex fog as nvCelsiusSetFogMode writes it (XP 29.57) on pre-transformed vertices: FOG_COORD 0, 0680h
   = (1, 1, 1), light row 28h = (0, 0, 1) through 072Ch-0734h (left out where nvc_rm_replays), and the fog
   in the specular colour's alpha, which 0C8Ch (VERTEX_COL2_4I) sends, or with `array` the A byte of a 4-byte
   secondary colour array (attribute 2, 0D10h, as nvSetCelsiusVertexFormat sets D3D's specular); the fog array stays
   off. v = fog + 1, so LINEAR's factor is the fog, 80h: 0.5. */
static void
c_fog_specular_alpha(nvc *n, int array)
{
    static nvc_target t;
    celsius           c;
    u32               want = fogged_green(128.0f / 255.0f), words[18], base;
    unsigned          i;
    nvc_case_begin(n, "%02X-fog-specular-alpha%s", celsius_class(n), array ? "-array" : "");
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    bypass_rows(n, 1.0f, 1.0f, 16777215.0f, 0, 0, 0);
    nvc_m(n, OBJ, 0x29C, 0x2601);
    nvc_m(n, OBJ, 0x2A0, 0);
    mf3(n, 0x680, 1.0f, 1.0f, 1.0f);
    if (!nvc_rm_replays(n, celsius_class(n), 0x72C))
        mf3(n, 0x72C, 0, 0, 1.0f);
    fog_combiner(n);
    if (array) {
        /* position XYZW floats, then primary and secondary colour bytes: a 24-byte vertex */
        for (i = 0; i < 3; i++) {
            words[6 * i]     = nvc_fbits(tri_main[2 * i]);
            words[6 * i + 1] = nvc_fbits(tri_main[2 * i + 1]);
            words[6 * i + 2] = nvc_fbits(0.5f);
            words[6 * i + 3] = nvc_fbits(1.0f);
            words[6 * i + 4] = rgba(0xFF00FF00u);
            words[6 * i + 5] = 0x80000000u;
        }
        base = nvc_vram_alloc(n, sizeof(words), 64);
        nvc_vram_write(n, base, words, sizeof(words));
        nvc_m(n, OBJ, 0xD00, base);
        nvc_m(n, OBJ, 0xD04, 0x00001842u);
        nvc_m(n, OBJ, 0xD08, base + 16);
        nvc_m(n, OBJ, 0xD0C, 0x00001844u);
        nvc_m(n, OBJ, 0xD10, base + 20);
        nvc_m(n, OBJ, 0xD14, 0x00001844u);
        nvc_m(n, OBJ, 0x13FC, 5);
        nvc_m(n, OBJ, 0x1400, 0x02000000u);
        nvc_m(n, OBJ, 0x13FC, 0);
    } else {
        nvc_m(n, OBJ, 0xDFC, 5);
        for (i = 0; i < 3; i++) {
            nvc_m(n, OBJ, 0xC6C, rgba(0xFF00FF00u));
            nvc_m(n, OBJ, 0xC8C, 0x80000000u);
            mf4(n, 0xC18, tri_main[2 * i], tri_main[2 * i + 1], 0.5f, 1.0f);
        }
        nvc_m(n, OBJ, 0xDFC, 0);
    }
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &want);
    t.tolerance = 8;
    t.note      = "the fog factor's precision is not documented";
    nvc_case_end(n, &t);
}

/* The secondary colour through each of its vertex forms, unlit: it passes through with LIGHT_MODEL bits 0 and 1 set,
   and RC_FINAL0 B = register 5 shows it alone. Primary red, secondary green. */
static void
c_vertex_color2(nvc *n, const char *form)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    unsigned          i;
    nvc_case_begin(n, "%02X-vertex-col2-%s", celsius_class(n), form);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0x294, 3);
    nvc_m(n, OBJ, 0x288, 0x20052000u);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(0xFFFF0000u));
        if (form[1] == 'i')
            nvc_m(n, OBJ, 0xC8C, rgba(green));
        else if (form[0] == '4')
            mf4(n, 0xC70, 0, 1.0f, 0, 1.0f);
        else
            mf3(n, 0xC80, 0, 1.0f, 0);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Methods that change no drawn state, as the drivers send them around a draw: VTXBUF_VALIDATE (0CF0h, 5.32 GL ICD
   sub_69520B60), XF_NOP and XF_SYNC (0CF8h, 0CFCh, 5.32 nvdd32 sub_B011DA50). */
static void
c_xf_sync(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-xf-sync", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0xCF0, 0);
    nvc_m(n, OBJ, 0xCF8, 0);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_m(n, OBJ, 0xCFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* COLOR_LOGIC_OP COPY (0D40h = 1, 0D44h = 1503h), as Mesa's nv10_state_raster.c sends for GL_COPY: the source as it
   is. */
static void
c_logic_copy(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    if (celsius_as)
        return; /* 96h only: NV15's 56h pass leaves it out */
    nvc_case_begin(n, "96-logic-copy");
    if (celsius_class(n) != 0x96) {
        nvc_case_skip(n, "class 56h has no logic op");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    nvc_m(n, OBJ, 0xD40, 1);
    nvc_m(n, OBJ, 0xD44, 0x1503);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_m(n, OBJ, 0xD40, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* 1638h-1644h, which the 45.23 GL ICD sends (sub_6958C600) and the 29.57 RM writes to PIPE 6790h, the viewport
   translate (nvHalGrSetViewportOffset_NV10): T&L positions move by it as by 06E8h-06F4h. Translate (4, 2) - 2048 and
   the inputs tri_main less (4, 2). The 5.32 and 6.50 RMs have no such method (see 1648h). */
static void
c_sw_viewport_translate(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    float             v[6];
    nvc_case_begin(n, "%02X-sw-1638", celsius_class(n));
    if (driver_major(n) < 29) {
        nvc_case_skip(n, "the RM has no software method 1638h");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    mf4(n, 0x1638, 4.0f - 2048.0f, 2.0f - 2048.0f, 0, 0);
    tri_unmap(v, tri_main, 1.0f, 4.0f, 2.0f);
    draw_flat(n, v, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* Methods no driver sends and no source gives a meaning for, at a value every source takes: 0114h (96h only, envytools
   UntestedMthd unk114), 03F8h 0 (old_unk3f8, RASTER 31:30) and 0CF4h (unkcf4). The draw after them is unchanged. */
static void
c_unknown_methods(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-unknown-methods", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    if (celsius_class(n) == 0x96)
        nvc_m(n, OBJ, 0x114, 0);
    nvc_m(n, OBJ, 0x3F8, 0);
    nvc_m(n, OBJ, 0xCF4, 0);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* An 8-bit B8 (code 9) or 16-bit Y16 (0Ah) colour target: as envytools' nvhw keeps RGB on Y8 and Y16 targets, the
   pixel's low byte (blue) or low 16 bits. Gap C9: the model refused the draw before it drew gfx3d's B8 and G8B8. */
static u32
low_bits(u32 d, const nvc_target *t, const void *ctx)
{
    (void) d;
    return *(const u32 *) ctx & nvc_fmt_mask(t->fmt);
}

static void
c_target_low_bits(nvc *n, u32 fmt, u32 code)
{
    static nvc_target t;
    celsius           c;
    u32               color = 0xFF30C050u;
    nvc_case_begin(n, "%02X-target-%s", celsius_class(n), code == 9 ? "b8" : "y16");
    if (celsius_begin(n, &c, &t, fmt, 0, 0))
        return;
    nvc_m(n, OBJ, 0x208, 0x100u | code);
    draw_flat(n, tri_main, 0.0f, color);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, low_bits, &color);
    nvc_case_end(n, &t);
}

/* TEX_FORMAT code 13h, I8_RECT: code 1's I8 (`*-texture-a8`) in a pitched rectangle, texel (0, 0) of a 4x2 map 64
   bytes a row. The texel's 40h is the alpha blending constant green over the pattern; its colour is not read. */
static void
c_texture_i8_rect(nvc *n)
{
    static nvc_target t;
    static const u32  texels[17] = { 0x40404040u, [16] = 0x40404040u };
    celsius           c;
    blend_ctx         b = { 0x8006, 0x302, 0x303, 0x4000FF00u, 0 };
    u32               off;
    nvc_case_begin(n, "%02X-texture-i8-rect", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x331219D1u);
    nvc_m(n, OBJ, 0x230, 64u << 16);
    nvc_m(n, OBJ, 0x240, 4u << 16 | 2);
    textured_combiner(n);
    nvc_m(n, OBJ, 0x268, 0x01200000u); /* constant 0 x one into spare0; the alpha is texture 0's (028Ch) */
    nvc_m(n, OBJ, 0x270, 0xFF00FF00u);
    nvc_m(n, OBJ, 0x304, 1);
    nvc_m(n, OBJ, 0x344, 0x302);
    nvc_m(n, OBJ, 0x348, 0x303);
    draw_textured(n, tri_main, 0.5f, 0.5f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, blended, &b);
    t.tolerance = 2;
    t.note      = "blend rounding is not documented";
    nvc_case_end(n, &t);
}

/* TEX_ENABLE bit 4, ANISOTROPY 2x (D3DSAMP_MAXANISOTROPY 2; Mesa's nv10_state_tex.c: log2 of the maximum). Every
   filter agrees on a magnified texture sampled flat: (0.75, 0.25) the blue texel. */
static void
c_texture_anisotropy(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu;
    nvc_case_begin(n, "%02X-texture-anisotropy", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    unit0(n, texture_2x2(n), 0x111112D1u);
    nvc_m(n, OBJ, 0x228, 0x40000010u);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.75f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* TEX_ENABLE MIN_LOD (29:26), which Mesa's nv10_state_tex.c fills from GL_TEXTURE_MIN_LOD and nvSetCelsiusTextureState
   from D3DSAMP_MAXMIPLEVEL: the level of detail is at least 1. A blue 2x2 level 0 and a green level 1, minified by a
   fifth of a level (1.23 texels a pixel) with nearest-mipmap-nearest: level 0 without the clamp, level 1 (green) with
   it, under GL's and Direct3D's rules alike. */
static void
c_texture_min_lod(nvc *n)
{
    static nvc_target t;
    static const u16  texels[5] = { 0x001F, 0x001F, 0x001F, 0x001F, 0x07E0 };
    const float       k         = 0.616f; /* texture units a pixel: 1.23 texels of the 2x2 level */
    celsius           c;
    u32               green = 0xFF00FF00u, off;
    unsigned          i;
    nvc_case_begin(n, "%02X-texture-min-lod", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x111122D1u);
    nvc_m(n, OBJ, 0x228, 0x44004000u); /* enabled, MIN_LOD 1, MAX_LOD 1 */
    nvc_m(n, OBJ, 0x248, 0x13000000u); /* minify nearest-mipmap-nearest, magnify nearest */
    textured_combiner(n);
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, 0xFFFFFFFFu);
        nvc_mf(n, OBJ, 0xC90, tri_main[2 * i] * k);
        nvc_mf(n, OBJ, 0xC94, tri_main[2 * i + 1] * k);
        mf3(n, 0xC00, tri_main[2 * i], tri_main[2 * i + 1], 0);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* MIN_LOD 1 under a magnified draw: as GL_TEXTURE_MIN_LOD, the level of detail is held to at least 1 before the
   magnify or minify choice, so the minify filter, nearest-mipmap-nearest, samples level 1 and the magnify filter,
   linear, does not. A red 4x4 level 0, a 2x2 level 1 blue at (0, 0) and red elsewhere, sampled flat at (0.375, 0.25):
   blue; linear on level 1 blends blue with red. Whether the chip holds the level before the choice is open (gap
   C28). */
static void
c_texture_min_lod_mag(nvc *n)
{
    static nvc_target t;
    static u16        texels[22];
    celsius           c;
    u32               blue = 0xFF0000FFu, off;
    unsigned          i;
    nvc_case_begin(n, "%02X-texture-min-lod-mag", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    for (i = 0; i < 21; i++)
        texels[i] = i == 16 ? 0x001F : 0xF800;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x112232D1u);        /* R5G6B5, 3 levels, 4x4 */
    nvc_m(n, OBJ, 0x228, 0x44008000u); /* enabled, MIN_LOD 1, MAX_LOD 2 */
    nvc_m(n, OBJ, 0x248, 0x23000000u); /* minify nearest-mipmap-nearest, magnify linear */
    textured_combiner(n);
    draw_textured(n, tri_main, 0.375f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* Untextured, unlit triangle as draw_flat, each vertex at its own depth. */
static void
draw_flat_z(nvc *n, const float *v, const float *z, u32 argb)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(argb));
        mf3(n, 0xC00, v[2 * i], v[2 * i + 1], z[i]);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

/* The depth plane of the outline case: 1000 + 1200 x + 400 y depth units. */
static float
outline_z(float x, float y)
{
    return 1000.0f + 1200.0f * x + 400.0f * y;
}

/* Polygon offset of an outline: POLYGON_MODE LINE with the edge flags set, POLYGON_OFFSET_LINE, FACTOR -4, UNITS 0.
   As glPolygonOffset offsets a polygon drawn as lines, FACTOR weighs the polygon's own greater depth step, 1200 a
   pixel. A red quad over the target on the depth plane, then the triangle's outline in green on the same plane,
   LESS: the offset brings c_polygon_edge's seven outline pixels in front; without the slope they tie and stay red
   (gap C14). */
static void
c_polygon_offset_outline(nvc *n)
{
    static const float tri[6]    = { 4.25f, 4.25f, 27.25f, 8.25f, 24.25f, 27.25f };
    static const float quad[12]  = { 0, 0, 32, 0, 0, 32, 32, 0, 32, 32, 0, 32 };
    static const u8    line[][2] = {
        { 10, 5  },
        { 16, 6  },
        { 21, 7  },
        { 26, 14 },
        { 25, 21 },
        { 10, 11 },
        { 17, 19 }
    };
    static nvc_target t;
    celsius           c;
    u32               red = 0xFFFF0000u, green = 0xFF00FF00u, x, y;
    float             z[3];
    unsigned          i, k;
    nvc_case_begin(n, "%02X-polygon-offset-outline", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 1, 0xFFFFFFFFu))
        return;
    nvc_m(n, OBJ, 0x30C, 1);
    nvc_m(n, OBJ, 0x35C, 1);
    nvc_m(n, OBJ, 0x354, 0x201);
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 3; i++)
            z[i] = outline_z(quad[6 * k + 2 * i], quad[6 * k + 2 * i + 1]);
        draw_flat_z(n, quad + 6 * k, z, red);
    }
    nvc_m(n, OBJ, 0x38C, 0x1B01);
    nvc_m(n, OBJ, 0x390, 0x1B01);
    nvc_m(n, OBJ, 0xCEC, 1);
    nvc_m(n, OBJ, 0x334, 1);
    nvc_mf(n, OBJ, 0x384, -4.0f);
    nvc_mf(n, OBJ, 0x388, 0.0f);
    for (i = 0; i < 3; i++)
        z[i] = outline_z(tri[2 * i], tri[2 * i + 1]);
    draw_flat_z(n, tri, z, green);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < t.h; y++)
        for (x = 0; x < t.w; x++)
            t.ref[y * t.w + x] = nvc_encode(t.fmt, red);
    ref_edges_unsure(&t, tri, 2.0f);
    for (i = 0; i < sizeof(line) / sizeof(line[0]); i++) {
        k         = line[i][1] * t.w + line[i][0];
        t.ref[k]  = nvc_encode(t.fmt, green);
        t.care[k] = 1;
    }
    t.note = "seven outline pixels and the rest of the target are compared";
    nvc_case_end(n, &t);
}

/* What a smoothed primitive covers of pixel (x, y): the samples of a 4 x 4 grid at the centres of its sixteenths
   inside `inside`, pixel (x, y) spanning x to x + 1. */
static unsigned
smooth_samples(int (*inside)(float, float), u32 x, u32 y)
{
    unsigned i, j, count = 0;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++)
            count += (unsigned) inside((float) x + 0.125f + 0.25f * (float) i, (float) y + 0.125f + 0.25f * (float) j);
    return count;
}

/* The smoothed triangle: (8.5, 4.5), (28.5, 4.5), (8.5, 26), a column and a row of pixels half covered. */
static const float smooth_tri[6] = { 8.5f, 4.5f, 28.5f, 4.5f, 8.5f, 26.0f };

static int
in_smooth_tri(float px, float py)
{
    return coverage(smooth_tri, px, py, 0.0f) != 0 && px > 8.5f && py > 4.5f;
}

/* Whether pixel (x, y)'s centre lies within a pixel of the smoothed triangle's long edge. */
static int
near_smooth_edge(u32 x, u32 y)
{
    const float d = 21.5f * ((float) x + 0.5f - 28.5f) + 20.0f * ((float) y + 0.5f - 4.5f);
    return d * d < 21.5f * 21.5f + 20.0f * 20.0f;
}

/* The smoothed line: (4, 10.25) to (28, 10.25), 1 wide. */
static int
in_smooth_line(float px, float py)
{
    return px >= 4.0f && px <= 28.0f && py >= 9.75f && py <= 10.75f;
}

/* LINE_SMOOTH (0320h) or POLYGON_SMOOTH (0324h) with SRC_ALPHA, ONE_MINUS_SRC_ALPHA blending, as OpenGL draws a
   smoothed primitive: green, its alpha weighed by the part of each pixel the line's rectangle or the triangle holds,
   over the pattern. The pixels where the triangle's long edge or the line's ends decide are not compared. */
static void
c_smooth(nvc *n, int lines)
{
    static nvc_target t;
    celsius           c;
    blend_ctx         b = { 0x8006, 0x302, 0x303, 0, 0 };
    u32               x, y;
    nvc_case_begin(n, "%02X-%s-smooth", celsius_class(n), lines ? "line" : "polygon");
    if (celsius_begin(n, &c, &t, NVC_S_X8R8G8B8, 0, 0))
        return;
    nvc_m(n, OBJ, 0x304, 1);
    nvc_m(n, OBJ, 0x344, 0x302);
    nvc_m(n, OBJ, 0x348, 0x303);
    nvc_m(n, OBJ, 0x350, 0x8006);
    nvc_m(n, OBJ, 0x358, 0x00010101u); /* alpha writes off: X8R8G8B8 */
    if (lines) {
        nvc_m(n, OBJ, 0x320, 1);
        nvc_m(n, OBJ, 0x380, 8); /* 1 pixel wide */
        nvc_m(n, OBJ, 0xDFC, 2);
        nvc_m(n, OBJ, 0xC6C, rgba(0xFF00FF00u));
        mf3(n, 0xC00, 4.0f, 10.25f, 0);
        nvc_m(n, OBJ, 0xC6C, rgba(0xFF00FF00u));
        mf3(n, 0xC00, 28.0f, 10.25f, 0);
        nvc_m(n, OBJ, 0xDFC, 0);
    } else {
        nvc_m(n, OBJ, 0x324, 1);
        draw_flat(n, smooth_tri, 0.0f, 0xFF00FF00u);
    }
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < t.h; y++)
        for (x = 0; x < t.w; x++) {
            const u32      k = y * t.w + x;
            const unsigned s = smooth_samples(lines ? in_smooth_line : in_smooth_tri, x, y);
            if (lines ? (x <= 5 || x >= 26) && (y == 9 || y == 10) : near_smooth_edge(x, y))
                t.care[k] = 0;
            else if (s) {
                b.src    = ((255u * s + 8) >> 4) << 24 | 0x00FF00u;
                t.ref[k] = blended(t.ref[k], &t, &b) & nvc_fmt_mask(t.fmt);
            }
        }
    t.tolerance = 2;
    t.note      = "the 4 x 4 samples, their rounding and the pixel centre are the model's; the chip's smoothing is open";
    nvc_case_end(n, &t);
}

/* A green line across the target at y `y`, as wide as LINE_WIDTH says. */
static void
green_line(nvc *n, float y)
{
    nvc_m(n, OBJ, 0xDFC, 2);
    nvc_m(n, OBJ, 0xC6C, rgba(0xFF00FF00u));
    mf3(n, 0xC00, -4.0f, y, 0);
    nvc_m(n, OBJ, 0xC6C, rgba(0xFF00FF00u));
    mf3(n, 0xC00, 36.0f, y, 0);
    nvc_m(n, OBJ, 0xDFC, 0);
}

/* The green rows of column 16 from row `y0` to `y1` - 1. */
static u32
green_rows(nvc *n, const nvc_target *t, u32 y0, u32 y1)
{
    const u32 green = nvc_encode(t->fmt, 0xFF00FF00u) & nvc_fmt_mask(t->fmt);
    u32       y, rows = 0;
    for (y = y0; y < y1; y++)
        rows += (nvc_target_get(n, t, 16, y) & nvc_fmt_mask(t->fmt)) == green;
    return rows;
}

/* LINE_WIDTH (0380h) above FFh eighths: NV15 keeps 9 bits in RASTER bits 20:12, NV10 masks the method's value to 8
   (envytools' MthdCelsiusLineWidth). 110h eighths: NV15 draws 34 pixels wide, NV10 takes 10h, 2 pixels. A line at
   y 17, then the second channel takes PGRAPH, so the RM saves RASTER and loads it back (an emulator trace shows the
   value in the load), and a line at y 51 with no LINE_WIDTH method: as wide as the first. On a 32x64 target NV15
   fills rows 0-33 and 34-63, NV10 rows 16-17 and 50-51. The edges lie between pixel centres, so the chip's rule for
   a centre on an edge does not matter. */
static void
c_line_width(nvc *n)
{
    static nvc_target  t;
    static const float ys[2] = { 17.0f, 51.0f };
    celsius            c;
    const u32          width = 0x110;
    const float        half  = (float) (n->chip >= 0x15 ? width : width & 0xFF) / 16.0f;
    u32                x, y, i;
    nvc_case_begin(n, "%02X-line-width-%03X", celsius_class(n), width);
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 64, 0);
    nvc_target_pattern(n, &t);
    if (celsius_setup(n, &c, celsius_class(n), &t, 0, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_m(n, OBJ, 0x380, width);
    green_line(n, ys[0]);
    nvc_sync(n, OBJ, "first line");
    if (other_channel_turn(n))
        return;
    green_line(n, ys[1]);
    nvc_sync(n, OBJ, "second line, after the RM's load");
    for (i = 0; i < 2; i++)
        for (y = 0; y < t.h; y++) {
            const float centre = (float) y + 0.5f;
            if (centre > ys[i] - half && centre < ys[i] + half)
                for (x = 0; x < t.w; x++)
                    t.ref[y * t.w + x] = nvc_encode(t.fmt, 0xFF00FF00u) & nvc_fmt_mask(t.fmt);
        }
    t.note = n->chip >= 0x15 ? "NV15: 9 bits, 34 pixels" : "NV10: 8 bits, 2 pixels";
    nvc_log(n, "  INFO green rows at x 16: %u before the switch, %u after", green_rows(n, &t, 0, 34),
            green_rows(n, &t, 34, 64));
    nvc_case_end(n, &t);
}

/* TEX_FORMAT wrap modes 4 (CLAMP_TO_BORDER) and 5 (GL_CLAMP) on both axes, which Mesa's nv10_state_tex.c sends and no
   NVIDIA driver does. Every source agrees inside the map, (0.75, 0.25) the blue texel, and that GL_CLAMP filtered
   nearest takes the edge texel outside it: (1.25, 0.25) blue too, where repeat gives red. What CLAMP_TO_BORDER samples
   outside the map (the border colour) is open. */
static void
c_wrap_mode(nvc *n, u32 mode)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu;
    nvc_case_begin(n, "%02X-wrap-%u", celsius_class(n), mode);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    unit0(n, texture_2x2(n), 0x001112D1u | mode << 24 | mode << 28);
    textured_combiner(n);
    draw_textured(n, tri_main, mode == 5 ? 1.25f : 0.75f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* TEX_FORMAT codes of unknown meaning (08h-0Ah, 14h-18h; envytools takes them, rect rules for 14h on), which no
   driver sends: the word is taken without an error, and the draw after a known format replaces it is unchanged.
   Nothing is drawn with the code itself. */
static void
c_texture_code(nvc *n, u32 code, u32 format)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu, off;
    nvc_case_begin(n, "%02X-texture-code-%02X", celsius_class(n), code);
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off = texture_2x2(n);
    unit0(n, off, format);
    nvc_m(n, OBJ, 0x220, 0x111112D1u);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.75f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* A TEX_FORMAT PGRAPH does not take (code 0Dh; envytools' MthdCelsiusTexFormat): DATA_ERROR under DEBUG_3 bit 20,
   which the RMs set, and nothing stored. The RM reports the error and drops the method, so the draw after it samples
   the format before it: (0.75, 0.25) the blue texel. The 71.x RMs (71.84, 71.86, 71.89) have no handler for it: Xid 13,
   then PFIFO and PGRAPH reset through PMC_ENABLE and the channel is lost, so the case is skipped there. */
static void
c_texture_format_error(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               blue = 0xFF0000FFu;
    nvc_case_begin(n, "%02X-texture-format-error", celsius_class(n));
    if (driver_major(n) >= 71) {
        nvc_case_skip(n, "the RM resets the engines on the data error's interrupt");
        return;
    }
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    unit0(n, texture_2x2(n), 0x111112D1u);
    nvc_m(n, OBJ, 0x220, 0x111116D1u);
    textured_combiner(n);
    draw_textured(n, tri_main, 0.75f, 0.25f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* A TEX_NPOT_PITCH with bits 15:0 set is a data error; 29.57, 45.23 and the 71.x RMs take DATA_ERROR from 0230h
   with any of bits 31:19 set by writing data[31:16] into 400E20h themselves (doc/hardware/nvidia-nv15-pgraph.md,
   the NV10-family handler). 3.68, 5.32 and 6.50 have no handler and drop the method, so the same pitch goes first
   without the error. The rectangle of `*-texture-rect` then draws with its 64-byte pitch: (1.5, 0.5) the blue
   texel. */
static void
c_texture_pitch_error(nvc *n)
{
    static nvc_target t;
    static const u16  texels[36] = { 0xF800, 0x001F, 0x07E0, 0xFFFF, [32] = 0x07E0, 0xFFFF, 0xF800, 0x001F };
    celsius           c;
    u32               blue = 0xFF0000FFu, off;
    nvc_case_begin(n, "%02X-texture-pitch-error", celsius_class(n));
    if (celsius_begin(n, &c, &t, NVC_S_R5G6B5, 0, 0))
        return;
    off = nvc_vram_alloc(n, sizeof(texels), 256);
    nvc_vram_write(n, off, texels, sizeof(texels));
    unit0(n, off, 0x331218D1u);
    nvc_m(n, OBJ, 0x230, 64u << 16);
    nvc_m(n, OBJ, 0x230, 64u << 16 | 1);
    nvc_m(n, OBJ, 0x240, 4u << 16 | 2);
    textured_combiner(n);
    draw_textured(n, tri_main, 1.5f, 0.5f);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &blue);
    nvc_case_end(n, &t);
}

/* A method outside the class (envytools' class model, `invalid`): PGRAPH raises ILLEGAL_MTHD and the RM's handler
   takes it; the channel goes on and the flat draw after it lands. 96h:0134h is class 9Fh's FLIP_CRTC_INCR_READ,
   56h:0D40h 96h's logic op enable. */
static void
c_illegal(nvc *n, u32 cls, u32 method)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-illegal-%04X", cls, method);
    if (nvc_rm_replays(n, cls, method)) {
        nvc_case_skip(n, "the RM replays it on a subchannel it never sets, and on the object's own for good");
        return;
    }
    nvc_target_init(n, &t, NVC_S_R5G6B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (celsius_setup(n, &c, cls, &t, 0, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_m(n, OBJ, method, 0);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* ---- legacy triangle classes 54h/55h on surface 53h, and NV10's 94h/95h on 93h ---- */

/* Binds 3D surface class `s` at SURF: FORMAT word `format`, a w x h clip, PITCH (zeta pitch high, color pitch low)
   and the color and zeta offsets. */
static int
surf3d_set(nvc *n, u32 s, u32 format, u32 w, u32 h, u32 pitches, u32 color, u32 zeta)
{
    u32 hs = nvc_object_get(n, s, 0);
    if (!hs)
        return -1;
    nvc_use(n, SURF, hs);
    nvc_m(n, SURF, 0x184, n->vram.handle);
    nvc_m(n, SURF, 0x188, n->vram.handle);
    nvc_m(n, SURF, 0x300, format);
    nvc_m(n, SURF, 0x304, h << 16 | w);
    nvc_m(n, SURF, 0x308, pitches);
    nvc_m(n, SURF, 0x30C, color);
    nvc_m(n, SURF, 0x310, zeta);
    return 0;
}

/* Each pair of triangle classes follows its 3D surface class `s`: D3D5 is s + 1 and D3D6 s + 2. */
static int
surf3d(nvc *n, u32 s, nvc_target *t, u32 *zeta, u32 zclear)
{
    u32 size = t->pitch * t->h, i, words[64];
    if (!nvc_object_get(n, s, 0))
        return -1;
    *zeta = nvc_vram_alloc(n, size, 256);
    for (i = 0; i < 64; i++)
        words[i] = t->bpp == 4 ? zclear : (zclear & 0xFFFF) * 0x10001u;
    for (i = 0; i < size; i += sizeof(words))
        nvc_vram_write(n, *zeta + i, words, size - i < sizeof(words) ? size - i : sizeof(words));
    return surf3d_set(n, s, t->bpp == 4 ? 0x108u : 0x103u, t->w, t->h, t->pitch << 16 | t->pitch, t->offset, *zeta);
}

/* A 2x2 texture whose texels are all `raw` (R5G6B5), in VRAM or system memory. */
static u32
flat_texture(nvc *n, u32 raw, int from_sys)
{
    u32 words[2] = { raw * 0x10001u, raw * 0x10001u }, off;
    if (from_sys) {
        off = nvc_sys_alloc(n, 256, 256);
        nvc_sys_write(n, off, words, sizeof(words));
    } else {
        off = nvc_vram_alloc(n, 256, 256);
        nvc_vram_write(n, off, words, sizeof(words));
    }
    return off;
}

/* A vertex slot at method `m`: SX, SY, SZ and RHW from `pos`, COLOR, SPECULAR, then `uv_pairs` U, V pairs. COLOR and
   SPECULAR are B [7:0], G, R, A [31:24]; SPECULAR alpha is the fog factor, 255 none. */
static void
tlvertex_at(nvc *n, u32 m, const float *pos, u32 argb, u32 specular, const float *uv, int uv_pairs)
{
    int i;
    for (i = 0; i < 4; i++)
        nvc_mf(n, OBJ, m + 4 * (u32) i, pos[i]);
    nvc_m(n, OBJ, m + 16, argb);
    nvc_m(n, OBJ, m + 20, specular);
    for (i = 0; i < 2 * uv_pairs; i++)
        nvc_mf(n, OBJ, m + 24 + 4 * (u32) i, uv[i]);
}

/* A vertex at depth 0.5 and RHW 1 whose every coordinate is 0.5. */
static void
tlvertex(nvc *n, u32 m, float x, float y, u32 argb, int uv_pairs)
{
    const float pos[4] = { x, y, 0.5f, 1.0f }, uv[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    tlvertex_at(n, m, pos, argb, 0xFF000000u, uv, uv_pairs);
}

static int
legacy_phase(const nvc *n)
{
    /* NVIDIA's TNT and TNT2 drivers draw through 54h/55h; none creates them on the GeForce chips. */
    return n->chip >= 0x10;
}

/* The D3D5 object `h` with its texture at `tex`: FORMAT, FILTER nearest, BLEND, CONTROL, no color key, no fog
   color. */
static void
d3d5_state(nvc *n, u32 s, u32 h, u32 tex, u32 format, u32 blend, u32 control)
{
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x188, n->sys.size ? n->sys.handle : n->vram.handle);
    nvc_m(n, OBJ, 0x18C, nvc_object_get(n, s, 0));
    nvc_m(n, OBJ, 0x300, 0);
    nvc_m(n, OBJ, 0x304, tex);
    nvc_m(n, OBJ, 0x308, format);
    nvc_m(n, OBJ, 0x30C, 0x11000000u);
    nvc_m(n, OBJ, 0x310, blend);
    nvc_m(n, OBJ, 0x314, control);
    nvc_m(n, OBJ, 0x318, 0);
}

static void
l_d3d5(nvc *n, u32 s, int from_sys)
{
    static nvc_target t;
    u32               h, zeta, green = 0xFF00FF00u, tex;
    unsigned          i;
    nvc_case_begin(n, "%02X-flat%s", s + 1, from_sys ? "-sys" : "");
    if (from_sys && !n->sys.size) {
        nvc_case_skip(n, "no system memory DMA object");
        return;
    }
    nvc_target_init(n, &t, NVC_S_R5G6B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    tex = flat_texture(n, 0x07E0, from_sys);
    h   = nvc_object_get(n, s + 1, 0);
    if (!h || surf3d(n, s, &t, &zeta, 0xFFFFFFFFu)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    /* MODULATE, mask bit MSB, Gouraud, perspective, ONE/ZERO; ALWAYS without Z, origin corner, cull none */
    d3d5_state(n, s, h, tex, (from_sys ? 2u : 1u) | 0x331115A0u, 0x120001A2u, 0x40182800u);
    for (i = 0; i < 3; i++)
        tlvertex(n, 0x400 + 0x20 * i, tri_main[2 * i], tri_main[2 * i + 1], green, 1);
    nvc_m(n, OBJ, 0x600, 0x00000210u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

static void
d3d6_state(nvc *n, u32 s, u32 h, u32 tex, u32 control0)
{
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x188, n->sys.size ? n->sys.handle : n->vram.handle);
    nvc_m(n, OBJ, 0x18C, nvc_object_get(n, s, 0));
    nvc_m(n, OBJ, 0x308, tex);
    nvc_m(n, OBJ, 0x30C, tex);
    nvc_m(n, OBJ, 0x310, 0x331115A1u);
    nvc_m(n, OBJ, 0x314, 0x331115A1u);
    nvc_m(n, OBJ, 0x318, 0x11000000u);
    nvc_m(n, OBJ, 0x31C, 0x11000000u);
    nvc_m(n, OBJ, 0x320, 0x2404050Cu); /* alpha: primary x 1 */
    nvc_m(n, OBJ, 0x324, 0x24040C14u); /* color: texture 0 x primary */
    nvc_m(n, OBJ, 0x32C, 0x24040510u); /* stage 1 passes PREVIOUS: only stage 0 runs */
    nvc_m(n, OBJ, 0x330, 0x24040510u);
    nvc_m(n, OBJ, 0x334, 0);
    nvc_m(n, OBJ, 0x338, 0x120001A0u); /* mask bit MSB, Gouraud, perspective, ONE/ZERO */
    nvc_m(n, OBJ, 0x33C, control0);
    nvc_m(n, OBJ, 0x340, 0x80); /* stencil off, compare ALWAYS */
    nvc_m(n, OBJ, 0x344, 0x111);
    nvc_m(n, OBJ, 0x348, 0);
}

static void
tlmt_draw(nvc *n, const float *v, u32 argb)
{
    unsigned i;
    for (i = 0; i < 3; i++)
        tlvertex(n, 0x400 + 0x28 * i, v[2 * i], v[2 * i + 1], argb, 2);
    nvc_m(n, OBJ, 0x540, 0x00000210u);
}

static void
l_d3d6(nvc *n, u32 s)
{
    static nvc_target t;
    u32               h, zeta, green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-combine", s + 2);
    nvc_target_init(n, &t, NVC_S_R5G6B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    h = nvc_object_get(n, s + 2, 0);
    if (!h || surf3d(n, s, &t, &zeta, 0xFFFFFFFFu)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    d3d6_state(n, s, h, flat_texture(n, 0x07E0, 0), 0x7C182800u);
    tlmt_draw(n, tri_main, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

static void
l_d3d6_stencil(nvc *n, u32 s)
{
    static nvc_target  t;
    u32                h, zeta, green = 0xFF00FF00u;
    static const float full_a[6] = { 0.0f, 0.0f, 32.0f, 0.0f, 0.0f, 32.0f };
    static const float full_b[6] = { 32.0f, 0.0f, 32.0f, 32.0f, 0.0f, 32.0f };
    nvc_case_begin(n, "%02X-stencil", s + 2);
    nvc_target_init(n, &t, NVC_S_A8R8G8B8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    h = nvc_object_get(n, s + 2, 0);
    if (!h || surf3d(n, s, &t, &zeta, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    /* Pass 1: stencil writes only, ALWAYS, REPLACE with 1. Pass 2: color writes where stencil EQUAL 1. */
    d3d6_state(n, s, h, flat_texture(n, 0x07E0, 0), 0x42186800u);
    nvc_m(n, OBJ, 0x340, 0xFFFF0181u);
    nvc_m(n, OBJ, 0x344, 0x311);
    tlmt_draw(n, tri_main, 0xFFFF0000u);
    nvc_m(n, OBJ, 0x33C, 0x7C186800u);
    nvc_m(n, OBJ, 0x340, 0xFFFF0131u);
    nvc_m(n, OBJ, 0x344, 0x111);
    tlmt_draw(n, full_a, green);
    tlmt_draw(n, full_b, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* ---- TNT Direct3D state the drivers send: 54h/55h on 53h, and 94h/95h on 93h ---- */

/* The method words follow XP 29.57's nv4_disp (nvSetD3DSurfaceState, nvSetDX6State, nvSetDX6TextureState,
   nvTranslateLODBias, nvSetMultiTextureHardwareState, nvCalcRWFar) and the DX5 state routine of 3.68's nvdd32
   (B00DC170h); the fields follow the legacy chapter of doc/hardware/nvidia-nv15-celsius.md, and envytools' NV10
   translation tests (hwtest/pgraph_class_emu_d3d56.cc) tell what NV10 makes of each word. */

static nvc_target tnt_t;
static u32        tm_zeta; /* the zeta offset of the last tm_begin */

static const float tnt_uv_mid[6] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };

/* Texture coordinates of a triangle's vertices from their positions: u = du x, v = dv y. */
static void
uv_from_xy(const float *xy, float du, float dv, float *uv)
{
    unsigned i;
    for (i = 0; i < 3; i++) {
        uv[2 * i]     = du * xy[2 * i];
        uv[2 * i + 1] = dv * xy[2 * i + 1];
    }
}

/* One triangle on the D3D5 class (`d3d6` 0) or the D3D6 class: vertices at `xy` with coordinates `uv` (both units of
   D3D6 the same), depth `z`, RHW `rhw` and color `argb`, then the draw word for slots 0, 1, 2. */
static void
tnt_triangle(nvc *n, int d3d6, const float *xy, const float *uv, float z, float rhw, u32 argb)
{
    unsigned i;
    for (i = 0; i < 3; i++) {
        const float pos[4] = { xy[2 * i], xy[2 * i + 1], z, rhw };
        const float tc[4]  = { uv[2 * i], uv[2 * i + 1], uv[2 * i], uv[2 * i + 1] };
        tlvertex_at(n, 0x400 + (d3d6 ? 0x28u : 0x20u) * i, pos, argb, 0xFF000000u, tc, d3d6 ? 2 : 1);
    }
    nvc_m(n, OBJ, d3d6 ? 0x540 : 0x600, 0x00000210u);
}

/* The state methods both triangle classes have: 54h's and 94h's (`d6` 0), 55h's and 95h's. */
#define TM_OFFSET(d6)  ((d6) ? 0x308u : 0x304u)
#define TM_FORMAT(d6)  ((d6) ? 0x310u : 0x308u)
#define TM_FILTER(d6)  ((d6) ? 0x318u : 0x30Cu)
#define TM_BLEND(d6)   ((d6) ? 0x338u : 0x310u)
#define TM_CONTROL(d6) ((d6) ? 0x33Cu : 0x314u)
#define TM_FOG(d6)     ((d6) ? 0x348u : 0x318u)
#define TM_SLOT(d6, i) (0x400u + ((d6) ? 0x28u : 0x20u) * (i))
#define TM_DRAW(d6)    ((d6) ? 0x540u : 0x600u)

/* CONTROL's alpha and Z functions ALWAYS (bits 11:8, 19:16). */
#define TM_ALWAYS 0x00080800u

/* CONTROL with `bits` (the functions, the alpha test, Z enable and write, dither) on origin corner, cull none and
   fixed Z; on 55h also the color writes d3d6_state sends (bits 29:26). */
static u32
tm_control(int d6, u32 bits)
{
    return 0x40102000u | bits | (d6 ? 0x3C000000u : 0);
}

/* BLEND: 54h's texture function `function`, mask bit MSB, Gouraud, perspective, factors `src` and `dst`, and `bits`
   (specular, fog, blend enables). */
static u32
tm_blend(int d6, u32 function, u32 src, u32 dst, u32 bits)
{
    return dst << 28 | src << 24 | bits | 0x1A0u | (d6 ? 0 : function);
}

/* A 2^lw x 2^lh texture of `bytes` bytes a texel (1, 2 or 4; at most 1 KB) in VRAM, texel (x, y) from `texel`, in
   the Morton order the legacy classes read (doc/hardware/nvidia-nv15-celsius.md, "Legacy fields"). Returns its
   offset. */
static u32
tm_texture(nvc *n, u32 lw, u32 lh, u32 bytes, u32 (*texel)(u32 x, u32 y, const void *ctx),
           const void *ctx)
{
    static u32 words[256];
    const u32  size = (bytes << (lw + lh)) < 4 ? 4 : bytes << (lw + lh);
    u32        x, y, off;
    nvc_fill(words, 0, sizeof(words));
    for (y = 0; y < 1u << lh; y++)
        for (x = 0; x < 1u << lw; x++) {
            const u32 i = nvc_morton(x, y, lw, lh), v = texel(x, y, ctx);
            if (bytes == 1)
                words[i / 4] |= (v & 0xFF) << (8 * (i & 3));
            else if (bytes == 2)
                words[i / 2] |= (v & 0xFFFF) << (16 * (i & 1));
            else
                words[i] = v;
        }
    off = nvc_vram_alloc(n, size < 256 ? 256 : size, 256);
    nvc_vram_write(n, off, words, size);
    return off;
}

/* Begins a case on triangle class `cls` (54h, 55h, 94h or 95h) and 3D surface class `surf`: a 32x32 target of `fmt`
   with the pattern, its zeta cleared to the farthest, and d3d5_state's (MODULATE) or d3d6_state's state with a flat
   green texture and CONTROL `control`. Returns 0 after ending the case as refused. */
static int
tm_begin(nvc *n, u32 surf, u32 cls, u32 fmt, u32 control)
{
    u32 h, zeta, tex;
    nvc_target_init(n, &tnt_t, fmt, 32, 32, 0);
    nvc_target_pattern(n, &tnt_t);
    h = nvc_object_get(n, cls, 0);
    if (!h || surf3d(n, surf, &tnt_t, &zeta, 0xFFFFFFFFu)) {
        nvc_case_skip(n, "class refused");
        return 0;
    }
    tm_zeta = zeta;
    tex     = flat_texture(n, 0x07E0, 0);
    if (cls & 1)
        d3d6_state(n, surf, h, tex, control);
    else
        d3d5_state(n, surf, h, tex, 0x331115A1u, tm_blend(0, 2, 2, 1, 0), control);
    return 1;
}

/* Begins a D3D6 case on 3D surface class `s` and its D3D6 class s + 2 (tm_begin). */
static int
tnt_d3d6_begin(nvc *n, u32 s, u32 fmt, u32 control0)
{
    return tm_begin(n, s, s + 2, fmt, control0);
}

/* A 64x64 R5G6B5 texture of seven levels packed one after another, each level one color of `tnt_levels`. */
static const u32 tnt_levels[7] = { 0xF800, 0x07E0, 0x001F, 0xFFFF, 0xFFE0, 0x07FF, 0xF81F };

static u32
mip_texture(nvc *n)
{
    u32 off = nvc_vram_alloc(n, 12288, 256), at = off, level, size, i, words[64];
    for (level = 0; level < 7; level++) {
        size = (64u >> level) * (64u >> level) * 2;
        for (i = 0; i < 64; i++)
            words[i] = tnt_levels[level] * 0x10001u;
        for (i = 0; i < size; i += sizeof(words))
            nvc_vram_write(n, at + i, words, size - i < sizeof(words) ? size - i : sizeof(words));
        at += size;
    }
    return off;
}

/* LOD bias, FILTER bits 23:16: eighths of a level in a signed byte. nvTranslateLODBias sends NV4-class chips the bias
   times 8, rounded and held to -128..127, and nvSetDX6TextureState adds 4 (half a level) for every mip filter; NV10's
   translation puts the byte in Celsius FILTER bits 12:5, 256ths of a level, so eighths there too. FILTER minify 3 is
   nearest level, nearest texel. The texture is 2^lod texels a pixel on both axes, so the level sampled is
   floor(lod + bias / 8); each bias leaves a quarter level over, where truncating and rounding to the nearest level
   agree. */
static void
t_lod_bias(nvc *n, u32 surf, u32 cls, unsigned lod, u32 bias, u32 minify)
{
    const int   d6    = (int) (cls & 1);
    const int   level = (8 * (int) lod + (bias & 0x80 ? (int) bias - 256 : (int) bias)) >> 3;
    const float du    = (float) (1u << lod) / 64.0f;
    float       uv[6];
    u32         color;
    if (minify == 3)
        nvc_case_begin(n, "%02X-lod-bias-%02X", cls, bias);
    else
        nvc_case_begin(n, "%02X-lod-bias-%02X-minify%u", cls, bias, minify);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), mip_texture(n));
    nvc_m(n, OBJ, TM_FORMAT(d6), 0x116675A1u);                             /* corner origins, R5G6B5, 7 levels, 64x64, wrap */
    nvc_m(n, OBJ, TM_FILTER(d6), 0x10000000u | minify << 24 | bias << 16); /* magnify 1 */
    uv_from_xy(tri_main, du, du, uv);
    tnt_triangle(n, d6, tri_main, uv, 0.5f, 1.0f, 0xFFFFFFFFu);
    nvc_sync(n, OBJ, "draw");
    color = nvc_decode(NVC_S_R5G6B5, tnt_levels[level]);
    ref_inside(&tnt_t, tri_main, const_color, &color);
    tnt_t.note = "level floor(lod + bias / 8), bias in eighths as nvTranslateLODBias sends it";
    nvc_case_end(n, &tnt_t);
}

/* Stage 0's combine word `word` at `method` (320h alpha, 324h color) over the flat green texture, with diffuse `argb`
   and COMBINE_FACTOR `factor`. The other word keeps d3d6_state's: alpha the diffuse alpha, color the texture times
   the diffuse color. Stage 1 passes stage 0 on. */
static void
t_combine(nvc *n, u32 s, const char *name, u32 method, u32 word, u32 argb, u32 factor, u32 want,
          const char *note)
{
    nvc_case_begin(n, "%02X-%s", s + 2, name);
    if (!tnt_d3d6_begin(n, s, NVC_S_A8R8G8B8, 0x7C182800u))
        return;
    nvc_m(n, OBJ, method, word);
    nvc_m(n, OBJ, 0x334, factor);
    tlmt_draw(n, tri_main, argb);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&tnt_t, tri_main, const_color, &want);
    tnt_t.tolerance = 2;
    tnt_t.note      = note;
    nvc_case_end(n, &tnt_t);
}

/* D3DTOP_SUBTRACT as nvSetMultiTextureHardwareState builds it: operation 6 (ADDCOMPLEMENT) of argument 1 with its
   inversion flipped, one, argument 2 and one, C5000500h with the arguments, so that 1 - ((1 - arg1) + arg2) is
   arg1 - arg2. Diffuse C0h, 80h, 40h less factor 40h each. */
static void
t_subtract(nvc *n, u32 s)
{
    t_combine(n, s, "combine-op6", 0x324, 0xC508050Du, 0xFFC08040u, 0xFF404040u, 0xFF804000u,
              "D3DTOP_SUBTRACT: diffuse less factor");
}

/* Operation 5 (MUX), which no Direct3D path builds: a * b where the select is below one half, c * d where not. With
   a * b equal to c * d every reading of the select gives the diffuse color; a plain add gives twice it. */
static void
t_mux(nvc *n, u32 s)
{
    t_combine(n, s, "combine-op5", 0x324, 0xA50C050Cu, 0xFF402060u, 0, 0xFF402060u,
              "a*b equals c*d, so the select is not compared");
}

/* MAP 6 in the stage 0 alpha word: D3DTSS_ALPHAOP SUBTRACT as nvSetMultiTextureHardwareState (XP 29.57; 71.84's
   sub_B02796B0 holds the same constants) builds it, F1400140h with the arguments shifted up 2, C508050Dh for
   DIFFUSE less TFACTOR. Diffuse alpha 40h less factor alpha 20h is 20h; MAP 1's (1 - 40h) + 20h is DFh. */
static void
t_map6(nvc *n, u32 s)
{
    t_combine(n, s, "map6", 0x320, 0xC508050Du, 0x40FFFFFFu, 0x20000000u, 0x2000FF00u,
              "D3DTOP_SUBTRACT on alpha: diffuse alpha less factor alpha");
}

/* MAP 5 in the stage 0 alpha word. No stage setup sends it: nvSetMultiTextureHardwareState,
   nvCalculateDirectHardwareState, nvCalculateBumpMapState and nvSetDefaultMultiTextureHardwareState (XP 29.57, and
   71.84's sub_B02796B0 and sub_B0277190) build MAP 1, 2, 3, 4, 6 and 7 only. a * b equals c * d, the diffuse alpha
   40h, so every reading of the select gives 40h; MAP 1 gives 80h. */
static void
t_map5(nvc *n, u32 s)
{
    t_combine(n, s, "map5", 0x320, 0xA50C050Cu, 0x40FFFFFFu, 0, 0x4000FF00u,
              "no driver sends MAP 5; a*b equals c*d, so the select is not compared");
}

/* Stage 0 argument 4 (PREVIOUS), which the drivers never send there (D3DTA_CURRENT in stage 0 becomes argument 3):
   NV10 reads it as texture 0 (envytools' translation), here green under a red diffuse. */
static void
t_previous_stage0(nvc *n, u32 s)
{
    t_combine(n, s, "previous-stage0", 0x324, 0x24040510u, 0xFFFF0000u, 0, 0xFF00FF00u,
              "texture 0 as NV10 translates it; NV4's own reading is not documented");
}

/* W buffer: for D3DZB_USEW nvSetDX6State (and 3.68's DX5 state) set CONTROL0 bit 23 with Z enable, and Z format
   FIXED at 16 bits per pixel or, with `float_z`, FLOAT at 32; nvCalcRWFar then scales RHW by the far W, so 1/RHW
   lies in (0, 1]. A far red triangle (1/RHW 0.5), then a near green one (0.25), both at SZ 0.5, LESS with Z writes:
   by W the near one is in front where they overlap, by SZ it fails there. 54h draws them through a white texture.
   The zeta word at (14, 12), where green is in front, is logged as INFO: how the chip stores W, FLOAT's encoding
   included, is not documented. */
static void
t_wbuffer(nvc *n, u32 surf, u32 cls, int float_z)
{
    const int  d6 = (int) (cls & 1);
    tri3d      tris[2];
    nvc_target zt;
    nvc_case_begin(n, "%02X-wbuffer%s", cls, float_z ? "-float" : "");
    /* RGB writes on 55h, Z format, Z write, bit 23, LESS, Z on */
    if (!tm_begin(n, surf, cls, float_z ? NVC_S_A8R8G8B8 : NVC_S_R5G6B5,
                  (float_z ? 0x80000000u : 0x40000000u) | (d6 ? 0x38000000u : 0) | 0x01926800u))
        return;
    if (d6)
        nvc_m(n, OBJ, 0x324, 0x2404050Cu); /* color: diffuse */
    else
        nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    nvc_copy(tris[0].xy, tri_back, sizeof(tri_back));
    tris[0].z    = 0.5f;
    tris[0].argb = 0xFFFF0000u;
    nvc_copy(tris[1].xy, tri_main, sizeof(tri_main));
    tris[1].z    = 0.25f;
    tris[1].argb = 0xFF00FF00u;
    tnt_triangle(n, d6, tris[0].xy, tnt_uv_mid, 0.5f, 1.0f / tris[0].z, tris[0].argb);
    tnt_triangle(n, d6, tris[1].xy, tnt_uv_mid, 0.5f, 1.0f / tris[1].z, tris[1].argb);
    nvc_sync(n, OBJ, "draw");
    zt        = tnt_t;
    zt.offset = tm_zeta;
    nvc_log(n, "  INFO zeta at (14, 12) under 1/RHW 0.25: %08X", nvc_target_get(n, &zt, 14, 12));
    ref_scene(&tnt_t, tris, 2, 1, 1.0f);
    tnt_t.note = "W depth compared only by order: 1/RHW 0.25 before 0.5";
    nvc_case_end(n, &tnt_t);
}

/* A texture of texels all *ctx, for tm_texture. */
static u32
tm_flat_texel(u32 x, u32 y, const void *ctx)
{
    (void) x;
    (void) y;
    return *(const u32 *) ctx;
}

/* The mask texture: a 4x4 A4R4G4B4 texture whose left half (x < 2) is texel ctx[0] and right half ctx[1]. */
static u32
tm_halves_texel(u32 x, u32 y, const void *ctx)
{
    (void) y;
    return ((const u32 *) ctx)[x >= 2];
}

/* 54h DECALMASK (5) and MODULATEMASK (6), which 3.68's DX5 state passes on from TEXTUREMAPBLEND with the mask bit
   MSB (BLEND bits 5:4 = 2): where the texel alpha's mask bit is clear the pixel takes the diffuse color, where it is
   set the texel (DECALMASK) or its product with the diffuse color (MODULATEMASK). With `lsb` the mask bit is the
   alpha's LSB (bits 5:4 = 1; envytools rnndb graph/nv4_3d.xml MASK_BIT, which no driver sends). A 4x4 A4R4G4B4
   texture under a cyan diffuse: MSB, red of alpha 6 in the left half and magenta of alpha 9 in the right (6 and 9
   agree on MSB, LSB and alpha >= 0.5); LSB, red of alpha 5 and magenta of alpha 10, whose MSB says the opposite.
   The two columns about the texel boundary are not compared. */
static void
t_mask(nvc *n, u32 surf, u32 cls, u32 function, int lsb)
{
    const u32 texels[2] = { lsb ? 0x5F00u : 0x6F00u, lsb ? 0xAF0Fu : 0x9F0Fu };
    const u32 cyan = 0xFF00FFFFu, set = function == 5 ? 0xFFFF0000u : 0xFF000000u;
    const u32 left = lsb ? set : cyan, right = lsb ? cyan : function == 5 ? 0xFFFF00FFu
                                                                          : 0xFF0000FFu;
    u32       x, y;
    float     uv[6];
    nvc_case_begin(n, "%02X-%s%s", cls, function == 5 ? "decalmask" : "modulatemask", lsb ? "-lsb" : "");
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(0, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, 0x304, tm_texture(n, 2, 2, 2, tm_halves_texel, texels));
    nvc_m(n, OBJ, 0x308, 0x332214A1u); /* corner origins, A4R4G4B4, 1 level, 4x4, clamp */
    nvc_m(n, OBJ, 0x310, 0x12000180u | (lsb ? 0x10u : 0x20u) | function);
    uv_from_xy(tri_main, 1.0f / 32.0f, 1.0f / 32.0f, uv);
    tnt_triangle(n, 0, tri_main, uv, 0.5f, 1.0f, cyan);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            int c = coverage(tri_main, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
            u32 k = y * 32 + x;
            if (c < 0 || (c > 0 && (x == 15 || x == 16)))
                tnt_t.care[k] = 0;
            else if (c > 0)
                tnt_t.ref[k] = nvc_encode(tnt_t.fmt, x < 16 ? left : right);
        }
    nvc_case_end(n, &tnt_t);
}

/* Cylindrical wrap, FORMAT bit 27 (U) or 31 (V), which nvSetDX6TextureState sets from D3DRENDERSTATE_WRAPU/V and
   WRAPn (NV10 keeps the bits with address mode wrap): between vertices a coordinate takes the short way round, so
   0.875 to 0.125 runs through 1.0. An 8x8 texture green in columns (rows) 6, 7, 0 and 1 and red in 2-5: wrapped,
   the triangle samples green alone; unwrapped it crosses the red. */
/* The cylindrical wrap texture: 8x8, green in columns (rows, with *ctx set) 6, 7, 0 and 1 and red in 2-5. */
static u32
tm_band_texel(u32 x, u32 y, const void *ctx)
{
    return (((*(const int *) ctx ? y : x) + 2) & 7) < 4 ? 0x07E0u : 0xF800u;
}

static void
t_wrap(nvc *n, u32 surf, u32 cls, int axis_v)
{
    static const float uv_u[6] = { 0.875f, 0.5f, 0.125f, 0.5f, 0.875f, 0.5f };
    static const float uv_v[6] = { 0.5f, 0.875f, 0.5f, 0.875f, 0.5f, 0.125f };
    const int          d6      = (int) (cls & 1);
    u32                green   = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-wrap-cylindrical-%c", cls, axis_v ? 'v' : 'u');
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), tm_texture(n, 3, 3, 2, tm_band_texel, &axis_v));
    /* corner origins, R5G6B5, 1 level, 8x8, wrap, and WRAPU or WRAPV */
    nvc_m(n, OBJ, TM_FORMAT(d6), axis_v ? 0x913315A1u : 0x193315A1u);
    tnt_triangle(n, d6, tri_main, axis_v ? uv_v : uv_u, 0.5f, 1.0f, 0xFFFFFFFFu);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&tnt_t, tri_main, const_color, &green);
    nvc_case_end(n, &tnt_t);
}

/* X1A7R8G8B8 target: 53h color 6, which nvSetD3DSurfaceState's table gives a 32-bit surface whose alpha mask is
   7F000000h. The driver writes red, green and blue (CONTROL0 bits 29:27); the top byte is not compared. */
static void
t_target_x1a7(nvc *n, u32 s)
{
    u32 h, green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-target-x1a7", s + 2);
    nvc_target_init(n, &tnt_t, 8, 32, 32, 0); /* 62h numbering: X1A7R8G8B8_Z1A7R8G8B8 */
    nvc_target_pattern(n, &tnt_t);
    h = nvc_object_get(n, s + 2, 0);
    if (!h || surf3d_set(n, s, 0x106u, 32, 32, tnt_t.pitch << 16 | tnt_t.pitch, tnt_t.offset, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    d3d6_state(n, s, h, flat_texture(n, 0x07E0, 0), 0x78182800u);
    tlmt_draw(n, tri_main, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&tnt_t, tri_main, const_color, &green);
    nvc_case_end(n, &tnt_t);
}

/* Swizzled render target: when nvSetRenderTargetDX7 marked a texture target swizzled, nvSetD3DSurfaceState sends 53h
   FORMAT type 2 with log2 width in bits 23:16 and log2 height in 31:24. A 32x32 R5G6B5 surface, without Z, read
   back as 1024 pixels in Morton order, drawn by D3D6 class `cls`: s + 2, or 95h on 53h (named by the surface). */
static void
t_target_swizzled(nvc *n, u32 s, u32 cls)
{
    u32 h, x, y, green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-target-swizzled", cls == s + 2 ? cls : s);
    nvc_target_init(n, &tnt_t, NVC_S_R5G6B5, 64, 16, 0);
    nvc_target_pattern(n, &tnt_t);
    h = nvc_object_get(n, cls, 0);
    if (!h || surf3d_set(n, s, 5u << 24 | 5u << 16 | 0x203u, 32, 32, 64u << 16 | 64u, tnt_t.offset, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    d3d6_state(n, s, h, flat_texture(n, 0x07E0, 0), 0x7C182800u);
    tlmt_draw(n, tri_main, green);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            int c = coverage(tri_main, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
            u32 k = nvc_morton(x, y, 5, 5);
            if (c < 0)
                tnt_t.care[k] = 0;
            else if (c > 0)
                tnt_t.ref[k] = nvc_encode(tnt_t.fmt, green);
        }
    nvc_case_end(n, &tnt_t);
}

/* ---- TNT matrix: the legacy fields one at a time (54h/55h on 53h, 94h/95h on 93h) ---- */

/* Each case below sends one field of the legacy state the others leave as tm_begin sets it. The fields follow
   doc/hardware/nvidia-nv15-celsius.md "Legacy fields" (envytools rnndb graph/nv4_3d.xml and hwtest
   pgraph_class_d3d56.cc); what NV10 makes of each word follows envytools' hwtest/pgraph_class_emu_d3d56.cc (Marcelina
   Kościelnicka, MIT); whether a driver sends it follows 3.68's nvdd32 DX5 state routine (B00DC170h: origins from a
   flag, MIPMAP_DITHER, kernel 1F1Fh with the anisotropic bits) and XP 29.57's nvSetDX6TextureState, nvSetDX6State and
   nvSetMultiTextureHardwareState. Most cases draw a rectangle past every edge of the target. */

/* Whether a case runs in `phase`: phase 0 holds what the TNT drivers send (`sent`) on NV4 and NV5, phase 1 the rest,
   and on NV10 and NV15, where no driver creates the legacy classes, everything. */
static int
tm_phase(const nvc *n, int phase, int sent)
{
    return phase == (sent && n->chip < 0x10 ? 0 : 1);
}

/* An 8-bit channel of `argb` from bit `shift`. */
static u32
tm_ch(u32 argb, unsigned shift)
{
    return (argb >> shift) & 0xFF;
}

/* a x b on 8-bit channels, rounded. */
static u32
tm_mul(u32 a, u32 b)
{
    return (a * b + 127) / 255;
}

/* Screen to texture coordinates: u = du x + ou, v = dv y + ov. */
typedef struct tm_map {
    float du, ou, dv, ov;
} tm_map;

static const tm_map tm_whole   = { 1.0f / 32.0f, 0.0f, 1.0f / 32.0f, 0.0f }; /* the map once across the target */
static const float  tm_full[4] = { -2.0f, -2.0f, 34.0f, 34.0f };             /* x0, y0, x1, y1 past every edge */

/* Rectangle `r` (x0, y0, x1, y1) as triangles 0, 1, 2 and 0, 2, 3 of four vertices at depth `z` and RHW 1, colors
   `argb` and `specular`, coordinates from `map` (both units of 55h the same). */
static void
tm_rect(nvc *n, int d6, const float *r, float z, u32 argb, u32 specular, const tm_map *map)
{
    static const unsigned corner[4][2] = {
        { 0, 1 },
        { 2, 1 },
        { 2, 3 },
        { 0, 3 }
    };
    unsigned i;
    for (i = 0; i < 4; i++) {
        const float x = r[corner[i][0]], y = r[corner[i][1]];
        const float pos[4] = { x, y, z, 1.0f };
        const float uv[4]  = { map->du * x + map->ou, map->dv * y + map->ov, map->du * x + map->ou,
                               map->dv * y + map->ov };
        tlvertex_at(n, TM_SLOT(d6, i), pos, argb, specular, uv, d6 ? 2 : 1);
    }
    nvc_m(n, OBJ, TM_DRAW(d6), 0x00320210u);
}

/* A pixel's expected A8R8G8B8 inside a rectangle, from its position and the A8R8G8B8 under it; 0 leaves it out. */
typedef int (*tm_color_fn)(u32 x, u32 y, u32 under, const void *ctx, u32 *argb);

/* The reference of rectangle `r`: inside it `color` decides; within a pixel of an edge, where the pixel center and
   the fill rule (open hardware checks) decide, the pixel is left out. */
static void
tm_ref_rect(nvc_target *t, const float *r, tm_color_fn color, const void *ctx)
{
    u32 x, y, argb;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            const u32   k  = y * t->w + x;
            const float fx = (float) x, fy = (float) y;
            if (fx + 2 <= r[0] || fx >= r[2] + 1 || fy + 2 <= r[1] || fy >= r[3] + 1)
                continue;
            if (fx < r[0] + 1 || fx + 2 > r[2] || fy < r[1] + 1 || fy + 2 > r[3] || !color(x, y, nvc_decode(t->fmt, t->ref[k]), ctx, &argb))
                t->care[k] = 0;
            else
                t->ref[k] = nvc_encode(t->fmt, argb) & nvc_fmt_mask(t->fmt);
        }
}

static int
tm_const(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    (void) x;
    (void) y;
    (void) under;
    *argb = *(const u32 *) ctx;
    return 1;
}

/* Leaves the whole rectangle out. */
static int
tm_none(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    (void) x;
    (void) y;
    (void) under;
    (void) ctx;
    (void) argb;
    return 0;
}

/* Whether a pixel read back (as A8R8G8B8) keeps a rule. */
typedef int (*tm_fit_fn)(u32 x, u32 y, u32 argb, const void *ctx);

/* For results a rule decides rather than a value: each compared pixel that `fits` keeps what was read back as its
   reference, and the check `rule` fails when any does not. */
static void
tm_ref_fits(nvc *n, nvc_target *t, tm_fit_fn fits, const void *ctx, const char *rule)
{
    u32 x, y, bad = 0;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            const u32 k = y * t->w + x, got = nvc_target_get(n, t, x, y) & t->compare;
            if (!t->care[k])
                continue;
            if (fits(x, y, nvc_decode(t->fmt, got), ctx))
                t->ref[k] = got;
            else
                bad++;
        }
    nvc_check(n, !bad, "%s (%u pixels break it)", rule, bad);
}

/* ---- texture formats: FORMAT bits 11:8 ---- */

static const u32 tm_quads[4] = { 0xFFE04010u, 0x0010E040u, 0x804010E0u, 0x40C0C0C0u };

/* An A8R8G8B8 color as a texel of FORMAT color `code` (Y8 takes the blue byte), truncated. */
static u32
tm_texel_encode(u32 code, u32 argb)
{
    const u32 a = argb >> 24, r = tm_ch(argb, 16), g = tm_ch(argb, 8), b = tm_ch(argb, 0);
    switch (code) {
        case 1:
            return b;
        case 2:
            return (a >> 7) << 15 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case 3:
            return (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case 4:
            return (a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4;
        case 6:
            return argb;
        default:
            return argb & 0xFFFFFF;
    }
}

/* A texel of FORMAT color `code` as A8R8G8B8, the high bits of each channel repeated below; formats without alpha
   are opaque, Y8 a gray. */
static u32
tm_texel_decode(u32 code, u32 raw)
{
    switch (code) {
        case 1:
            return 0xFF000000u | raw * 0x010101u;
        case 2:
            return (raw & 0x8000 ? 0xFF000000u : 0) | (nvc_decode(NVC_S_X1R5G5B5, raw) & 0xFFFFFF);
        case 3:
            return nvc_decode(NVC_S_X1R5G5B5, raw);
        case 4:
            return ((raw >> 12) & 15) * 0x11000000u | ((raw >> 8) & 15) * 0x110000u | ((raw >> 4) & 15) * 0x1100u | (raw & 15) * 0x11u;
        case 6:
            return raw;
        default:
            return 0xFF000000u | raw;
    }
}

static u32
tm_quad_texel(u32 x, u32 y, const void *ctx)
{
    return tm_texel_encode(*(const u32 *) ctx, tm_quads[x + 2 * y]);
}

static int
tm_quad_color(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    const u32 code = *(const u32 *) ctx;
    (void) under;
    if (x == 15 || x == 16 || y == 15 || y == 16)
        return 0;
    *argb = tm_texel_decode(code, tm_texel_encode(code, tm_quads[(x > 15) + 2 * (y > 15)]));
    return 1;
}

/* A 2x2 texture of FORMAT color `code` (1 Y8, 2 A1R5G5B5, 3 X1R5G5B5, 4 A4R4G4B4, 6 A8R8G8B8, 7 X8R8G8B8), four
   texels of distinct colors and alphas, nearest and clamped across the target: under a white diffuse, 54h's
   MODULATE and 55h's texture x diffuse in both words give each quarter its texel, alpha too. Y8's alpha is not
   compared (no source gives it). */
static void
tm_format(nvc *n, u32 surf, u32 cls, u32 code)
{
    static const char *const names[8] = { 0, "y8", "a1r5g5b5", "x1r5g5b5", "a4r4g4b4", 0, "a8r8g8b8", "x8r8g8b8" };
    static const u32         bytes[8] = { 0, 1, 2, 2, 2, 2, 4, 4 };
    const int                d6       = (int) (cls & 1);
    nvc_case_begin(n, "%02X-texture-%s", cls, names[code]);
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), tm_texture(n, 1, 1, bytes[code], tm_quad_texel, &code));
    nvc_m(n, OBJ, TM_FORMAT(d6), 0x331110A1u | code << 8); /* corner origins, 1 level, 2x2, clamp */
    if (d6)
        nvc_m(n, OBJ, 0x320, 0x24040C14u); /* alpha: texture 0 x primary */
    tm_rect(n, d6, tm_full, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_quad_color, &code);
    tnt_t.tolerance = code == 4 ? 16 : code == 2 || code == 3 ? 8
                                                              : 2;
    if (code == 1) {
        tnt_t.compare = 0x00FFFFFFu;
        tnt_t.note    = "Y8 alpha not compared: no source gives it";
        nvc_log(n, "  INFO Y8 texel alpha read back %02X", nvc_target_get(n, &tnt_t, 4, 4) >> 24);
    }
    nvc_case_end(n, &tnt_t);
}

/* ---- address modes: FORMAT bits 26:24 and 30:28 ---- */

static const u32 tm_rgbw[4] = { 0xF800, 0x07E0, 0x001F, 0xFFFF }; /* red, green, blue, white */

static u32
tm_rgbw_texel(u32 x, u32 y, const void *ctx)
{
    (void) ctx;
    return tm_rgbw[x + 2 * y];
}

/* The texel along an axis of two texels at pixel `p`, where u = p / 16 - 1 runs from -1 to 1 (8 pixels a texel),
   under address mode `mode`: 1 wrap, 2 mirror, 3 clamp; for 4 border, -1 outside the map. */
static int
tm_address_texel(u32 mode, u32 p)
{
    static const int mirror[4] = { 1, 0, 0, 1 };
    const unsigned   band      = p / 8;
    switch (mode) {
        case 1:
            return (int) (band & 1);
        case 2:
            return mirror[band];
        case 3:
            return band == 3;
        default:
            return band < 2 ? -1 : band == 3;
    }
}

static int
tm_address_color(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    const u32 mode = *(const u32 *) ctx;
    const int ix = tm_address_texel(mode, x), iy = tm_address_texel(mode, y);
    (void) under;
    if (x % 8 == 7 || x % 8 == 0 || y % 8 == 7 || y % 8 == 0 || ix < 0 || iy < 0)
        return 0;
    *argb = nvc_decode(NVC_S_R5G6B5, tm_rgbw[ix + 2 * iy]);
    return 1;
}

/* Address mode `mode` on both axes of a 2x2 texture (red, green, blue, white) spread from -1 to 1 across the target.
   NV10 translates border (4) to clamp, so 94h/95h compare it as clamp; NV4's border texel is not documented, so
   54h/55h compare border inside the map only. The pixels about texel edges are left out. */
static void
tm_address(nvc *n, u32 surf, u32 cls, u32 mode)
{
    static const char *const names[5] = { 0, "wrap", "mirror", "clamp", "border" };
    static const tm_map      map      = { 1.0f / 16.0f, -1.0f, 1.0f / 16.0f, -1.0f };
    const int                d6       = (int) (cls & 1);
    const u32                rule     = mode == 4 && n->chip >= 0x10 ? 3 : mode;
    nvc_case_begin(n, "%02X-address-%s", cls, names[mode]);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), tm_texture(n, 1, 1, 2, tm_rgbw_texel, 0));
    nvc_m(n, OBJ, TM_FORMAT(d6), 0x001115A1u | mode << 24 | mode << 28); /* corner origins, R5G6B5, 2x2 */
    tm_rect(n, d6, tm_full, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &map);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_address_color, &rule);
    tnt_t.tolerance = 8;
    if (rule == 4) {
        tnt_t.note = "border compared inside the map only: NV4's border texel is an open hardware check";
        nvc_log(n, "  INFO border outside the map read back %08X",
                nvc_decode(tnt_t.fmt, nvc_target_get(n, &tnt_t, 3, 3)));
    } else if (mode == 4)
        tnt_t.note = "border as clamp, as NV10 translates it";
    nvc_case_end(n, &tnt_t);
}

/* ---- mip levels: FILTER minify 5 and 6, MIPMAP_DITHER (bit 15) ---- */

/* Between level 1 (green) and level 2 (blue) of mip_texture: red stays off and green plus blue near 255; with
   `*ctx` (strict) both levels show, each at least an eighth. */
static int
tm_mip_fits(u32 x, u32 y, u32 argb, const void *ctx)
{
    const int g = (int) tm_ch(argb, 8), b = (int) tm_ch(argb, 0), sum = g + b - 255;
    (void) x;
    (void) y;
    if (tm_ch(argb, 16) > 8 || sum > 24 || sum < -24)
        return 0;
    return !*(const int *) ctx || (g >= 0x20 && b >= 0x20);
}

/* Minify `minify` (5 nearest, 6 linear, both between two levels) at 2^1.5 texels a pixel: the result lies between
   levels 1 and 2. With MIPMAP_DITHER, which NV10's translation drops, the TNT picks a level by a dither pattern no
   source gives, so 54h/55h are held only to "between the levels" there and the whole-level pixels are counted. */
static void
tm_mip_linear(nvc *n, u32 surf, u32 cls, u32 minify, int dither)
{
    const int    d6     = (int) (cls & 1);
    const int    strict = !dither || n->chip >= 0x10;
    const float  du     = 2.828427f / 64.0f;
    const tm_map map    = { du, 0.0f, du, 0.0f };
    const u32    approx = 0xFF008080u;
    u32          x, y, whole = 0;
    nvc_case_begin(n, "%02X-mip-minify%u%s", cls, minify, dither ? "-dither" : "");
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), mip_texture(n));
    nvc_m(n, OBJ, TM_FORMAT(d6), 0x116675A1u); /* corner origins, R5G6B5, 7 levels, 64x64, wrap */
    nvc_m(n, OBJ, TM_FILTER(d6), 0x10000000u | minify << 24 | (dither ? 0x8000u : 0));
    tm_rect(n, d6, tm_full, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &map);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &approx);
    tm_ref_fits(n, &tnt_t, tm_mip_fits, &strict,
                strict ? "between levels 1 and 2, both shown" : "between levels 1 and 2");
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            const u32 c = nvc_decode(tnt_t.fmt, nvc_target_get(n, &tnt_t, x, y));
            whole += tm_ch(c, 8) >= 0xF0 || tm_ch(c, 0) >= 0xF0;
        }
    nvc_log(n, "  INFO %u of 1024 pixels show one level whole", whole);
    nvc_case_end(n, &tnt_t);
}

/* ---- kernel and anisotropic filter: FILTER bits 14:0, 27 and 31 ---- */

/* Between red and green; NV10 (`*ctx`), which drops the kernel and the anisotropic bits and filters bilinear, pure
   red left of x 11 and pure green right of x 20. */
static int
tm_aniso_fits(u32 x, u32 y, u32 argb, const void *ctx)
{
    const int r = (int) tm_ch(argb, 16), g = (int) tm_ch(argb, 8), sum = r + g - 255;
    (void) y;
    if (tm_ch(argb, 0) > 8 || sum > 24 || sum < -24)
        return 0;
    if (*(const int *) ctx && x <= 10)
        return r >= 0xF0 && g <= 0x10;
    if (*(const int *) ctx && x >= 21)
        return g >= 0xF0 && r <= 0x10;
    return 1;
}

/* FILTER 0AA001F1Fh: kernel 1Fh on both axes, minify and magnify linear with their anisotropic bits, as 3.68's DX5
   state sends it for D3DFILTER anisotropic. A 4x4 texture red in its left half and green in its right, clamped across
   the target. What the TNT's kernel does is an open hardware check, so 54h/55h are held to "between red and green";
   NV10 must filter as bilinear. */
static void
tm_anisotropic(nvc *n, u32 surf, u32 cls)
{
    static const u32 halves[2] = { 0xF800, 0x07E0 };
    const int        d6        = (int) (cls & 1);
    const int        strict    = n->chip >= 0x10;
    const u32        approx    = 0xFF808000u;
    nvc_case_begin(n, "%02X-filter-anisotropic", cls);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), tm_texture(n, 2, 2, 2, tm_halves_texel, halves));
    nvc_m(n, OBJ, TM_FORMAT(d6), 0x332215A1u); /* corner origins, R5G6B5, 1 level, 4x4, clamp */
    nvc_m(n, OBJ, TM_FILTER(d6), 0xAA001F1Fu);
    tm_rect(n, d6, tm_full, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &approx);
    tm_ref_fits(n, &tnt_t, tm_aniso_fits, &strict,
                strict ? "bilinear, as NV10 translates it" : "between red and green");
    nvc_log(n, "  INFO row 16 at x 8, 12, 16, 20: %06X %06X %06X %06X",
            nvc_decode(tnt_t.fmt, nvc_target_get(n, &tnt_t, 8, 16)) & 0xFFFFFF,
            nvc_decode(tnt_t.fmt, nvc_target_get(n, &tnt_t, 12, 16)) & 0xFFFFFF,
            nvc_decode(tnt_t.fmt, nvc_target_get(n, &tnt_t, 16, 16)) & 0xFFFFFF,
            nvc_decode(tnt_t.fmt, nvc_target_get(n, &tnt_t, 20, 16)) & 0xFFFFFF);
    nvc_case_end(n, &tnt_t);
}

/* ---- 54h texture functions: BLEND bits 3:0 ---- */

/* a f + b (1 - f) on 8-bit channels, rounded. */
static u32
tm_lerp(u32 a, u32 b, u32 f)
{
    return (a * f + b * (255 - f) + 127) / 255;
}

/* Direct3D's legacy texture blend of texel `t` and diffuse `v` (doc/hardware/nvidia-nv15-celsius.md, "Legacy
   fields"): DECAL and COPY the texel; DECALALPHA the texel over the diffuse by the texel alpha, diffuse alpha;
   MODULATEALPHA both products; ADD the sum, held to 1, diffuse alpha. */
static u32
tm_function_color(u32 function, u32 t, u32 v)
{
    const u32 at = t >> 24, av = v >> 24;
    u32       out = 0, c;
    unsigned  s;
    for (s = 0; s < 24; s += 8) {
        const u32 ct = tm_ch(t, s), cv = tm_ch(v, s);
        switch (function) {
            case 3:
                c = tm_lerp(ct, cv, at);
                break;
            case 4:
                c = tm_mul(ct, cv);
                break;
            case 8:
                c = ct + cv > 255 ? 255 : ct + cv;
                break;
            default:
                c = ct;
                break;
        }
        out |= c << s;
    }
    switch (function) {
        case 3:
        case 8:
            return out | av << 24;
        case 4:
            return out | tm_mul(at, av) << 24;
        default:
            return out | at << 24;
    }
}

/* TEXTUREMAPBLEND `function` (1 DECAL, 3 DECALALPHA, 4 MODULATEALPHA, 7 COPY, 8 ADD), which 3.68's DX5 state passes on
   from D3DRENDERSTATE_TEXTUREMAPBLEND: a 2x2 A8R8G8B8 texture of texel 80C04020h under diffuse 60208040h. */
static void
tm_function(nvc *n, u32 surf, u32 cls, u32 function)
{
    static const char *const names[9] = { 0, "decal", "modulate", "decalalpha", "modulatealpha", "decalmask",
                                          "modulatemask", "copy", "add" };
    const u32                texel = 0x80C04020u, diffuse = 0x60208040u;
    u32                      want = tm_function_color(function, texel, diffuse);
    nvc_case_begin(n, "%02X-function-%s", cls, names[function]);
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(0, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, 0x304, tm_texture(n, 1, 1, 4, tm_flat_texel, &texel));
    nvc_m(n, OBJ, 0x308, 0x331116A1u); /* corner origins, A8R8G8B8, 1 level, 2x2, clamp */
    nvc_m(n, OBJ, 0x310, tm_blend(0, function, 2, 1, 0));
    tm_rect(n, 0, tm_full, 0.5f, diffuse, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &want);
    tnt_t.tolerance = 3;
    nvc_case_end(n, &tnt_t);
}

/* ---- specular and fog: BLEND bits 12 and 16 ---- */

/* BLEND bit 12 adds the vertex SPECULAR color (diffuse 408020h + specular 302010h); bit 16 fogs toward FOGCOLOR by
   the SPECULAR alpha f, f C + (1 - f) FOGCOLOR (green at f 40h toward red: BF4000h). A white texture, so the
   diffuse comes through. */
static void
tm_specular_fog(nvc *n, u32 surf, u32 cls, int fog)
{
    const int d6      = (int) (cls & 1);
    const u32 diffuse = fog ? 0xFF00FF00u : 0xFF408020u, specular = fog ? 0x40000000u : 0xFF302010u;
    u32       want = fog ? 0xFFBF4000u : 0xFF70A030u;
    nvc_case_begin(n, "%02X-%s", cls, fog ? "fog" : "specular");
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    nvc_m(n, OBJ, TM_BLEND(d6), tm_blend(d6, 2, 2, 1, fog ? 0x10000u : 0x1000u));
    nvc_m(n, OBJ, TM_FOG(d6), 0x00FF0000u); /* red */
    tm_rect(n, d6, tm_full, 0.5f, diffuse, specular, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &want);
    tnt_t.tolerance = 3;
    nvc_case_end(n, &tnt_t);
}

/* D3DTOP_SUBTRACT (combine-op6) with BLEND bit 12: the TNT adds the specular color to the combiner's result, diffuse
   C08040h less factor 404040h plus specular 102030h. NV10's PGRAPH moves the complement into RC_FINAL1 bit 5
   (pgraph_celsius_icmd) and its final combiner reads spare0 plus the specular color (input 0Eh). */
static void
tm_complement_specular(nvc *n, u32 surf, u32 cls)
{
    u32 want = 0xFF906030u;
    nvc_case_begin(n, "%02X-combine-op6-specular", cls);
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(1, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, 0x324, 0xC508050Du);
    nvc_m(n, OBJ, 0x334, 0xFF404040u);
    nvc_m(n, OBJ, TM_BLEND(1), tm_blend(1, 2, 2, 1, 0x1000u));
    tm_rect(n, 1, tm_full, 0.5f, 0xFFC08040u, 0xFF102030u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &want);
    tnt_t.tolerance = 3;
    nvc_case_end(n, &tnt_t);
}

/* ---- blending: BLEND bit 20, factors 27:24 and 31:28 ---- */

/* Blend factor `code` (1 ZERO ... 11 SRCALPHASAT, Direct3D's D3DBLEND order) of channel `shift` for source `s` and
   destination `d`. */
static u32
tm_factor(u32 code, u32 s, u32 d, unsigned shift)
{
    const u32 as = s >> 24, ad = d >> 24;
    switch (code) {
        case 1:
            return 0;
        case 2:
            return 255;
        case 3:
            return tm_ch(s, shift);
        case 4:
            return 255 - tm_ch(s, shift);
        case 5:
            return as;
        case 6:
            return 255 - as;
        case 7:
            return ad;
        case 8:
            return 255 - ad;
        case 9:
            return tm_ch(d, shift);
        case 10:
            return 255 - tm_ch(d, shift);
        default:
            return shift == 24 ? 255 : as < 255 - ad ? as
                                                     : 255 - ad;
    }
}

typedef struct tm_blend_ctx {
    u32 src, dst, color;
} tm_blend_ctx;

static int
tm_blend_color(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    const tm_blend_ctx *b = ctx;
    unsigned            s;
    (void) x;
    (void) y;
    *argb = 0;
    for (s = 0; s < 32; s += 8) {
        const u32 c = tm_mul(tm_ch(b->color, s), tm_factor(b->src, b->color, under, s)) + tm_mul(tm_ch(under, s), tm_factor(b->dst, b->color, under, s));
        *argb |= (c > 255 ? 255 : c) << s;
    }
    return 1;
}

/* Blending with factors `src` and `dst` of color 60C040A0h over an A8R8G8B8 target whose every pixel differs in
   alpha, red and blue. 54h takes the diffuse alpha through MODULATEALPHA and a white texture. */
static void
tm_blend_case(nvc *n, u32 surf, u32 cls, u32 src, u32 dst)
{
    const int    d6 = (int) (cls & 1);
    tm_blend_ctx b;
    u32          x, y;
    b.src   = src;
    b.dst   = dst;
    b.color = 0x60C040A0u;
    nvc_case_begin(n, "%02X-blend-%u-%u", cls, src, dst);
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(d6, TM_ALWAYS)))
        return;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++)
            nvc_target_set(n, &tnt_t, x, y, ((x * 8 + 4) & 0xFF) << 24 | y * 8 << 16 | 0x8000u | (0xFF - x * 8));
    nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    nvc_m(n, OBJ, TM_BLEND(d6), tm_blend(d6, 4, src, dst, 0x100000u));
    tm_rect(n, d6, tm_full, 0.5f, b.color, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_blend_color, &b);
    tnt_t.tolerance = 4;
    nvc_case_end(n, &tnt_t);
}

/* ---- alpha test: CONTROL bits 7:0, 11:8 and 12 ---- */

static int
tm_compare(u32 func, u32 a, u32 b)
{
    switch (func) {
        case 1:
            return 0;
        case 2:
            return a < b;
        case 3:
            return a == b;
        case 4:
            return a <= b;
        case 5:
            return a > b;
        case 6:
            return a != b;
        case 7:
            return a >= b;
        default:
            return 1;
    }
}

typedef struct tm_alpha_ctx {
    u32 func, alpha;
} tm_alpha_ctx;

static int
tm_alpha_color(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    const tm_alpha_ctx *a = ctx;
    (void) x;
    (void) y;
    *argb = tm_compare(a->func, a->alpha, 0x80) ? 0xFF00FF00u : under;
    return 1;
}

/* The eight alpha functions against reference 80h, one band of four rows each, over alphas 7Fh, 80h and 81h in three
   columns: green where the test passes, the pattern where it fails. 54h takes the diffuse alpha through
   MODULATEALPHA and a white texture. */
static void
tm_alpha_test(nvc *n, u32 surf, u32 cls)
{
    static const float cols[4]   = { -2.0f, 11.0f, 22.0f, 34.0f };
    static const u32   alphas[3] = { 0x7F, 0x80, 0x81 };
    const int          d6        = (int) (cls & 1);
    tm_alpha_ctx       a;
    u32                f, c;
    nvc_case_begin(n, "%02X-alpha-test", cls);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    nvc_m(n, OBJ, TM_BLEND(d6), tm_blend(d6, 4, 2, 1, 0));
    for (f = 1; f <= 8; f++) {
        nvc_m(n, OBJ, TM_CONTROL(d6), tm_control(d6, 0x00081080u | f << 8)); /* ref 80h, test on, Z ALWAYS */
        for (c = 0; c < 3; c++) {
            const float r[4] = { cols[c], f == 1 ? -2.0f : (float) (4 * (f - 1)), cols[c + 1],
                                 f == 8 ? 34.0f : (float) (4 * f) };
            tm_rect(n, d6, r, 0.5f, alphas[c] << 24 | 0x00FF00u, 0xFF000000u, &tm_whole);
        }
    }
    nvc_sync(n, OBJ, "draw");
    for (f = 1; f <= 8; f++)
        for (c = 0; c < 3; c++) {
            const float r[4] = { cols[c], f == 1 ? -2.0f : (float) (4 * (f - 1)), cols[c + 1],
                                 f == 8 ? 34.0f : (float) (4 * f) };
            a.func           = f;
            a.alpha          = alphas[c];
            tm_ref_rect(&tnt_t, r, tm_alpha_color, &a);
        }
    nvc_case_end(n, &tnt_t);
}

/* ---- depth: CONTROL bits 14, 19:16 and 24 ---- */

/* Five bands of six rows: red at depth 0.5 (LESS, Z on, with Z writes but in band 2), then green with band 0 LESS at
   0.75 (fails: red stays), 1 GREATER at 0.75, 2 LESS at 0.75 (red wrote no Z), 3 LESS at 0.25, 4 Z off at 0.75. */
static void
tm_depth(nvc *n, u32 surf, u32 cls)
{
    static const u32   red_control[5]   = { 0x01024800u, 0x01024800u, 0x00024800u, 0x01024800u, 0x01024800u };
    static const u32   green_control[5] = { 0x01024800u, 0x01054800u, 0x01024800u, 0x01024800u, 0x00020800u };
    static const float green_z[5]       = { 0.75f, 0.75f, 0.75f, 0.25f, 0.75f };
    const int          d6               = (int) (cls & 1);
    u32                b, red = 0xFFFF0000u, green = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-depth", cls);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    for (b = 0; b < 5; b++) {
        const float r[4] = { -2.0f, b ? (float) (6 * b) : -2.0f, 34.0f, b == 4 ? 34.0f : (float) (6 * b + 6) };
        nvc_m(n, OBJ, TM_CONTROL(d6), tm_control(d6, red_control[b]));
        tm_rect(n, d6, r, 0.5f, red, 0xFF000000u, &tm_whole);
        nvc_m(n, OBJ, TM_CONTROL(d6), tm_control(d6, green_control[b]));
        tm_rect(n, d6, r, green_z[b], green, 0xFF000000u, &tm_whole);
    }
    nvc_sync(n, OBJ, "draw");
    for (b = 0; b < 5; b++) {
        const float r[4] = { -2.0f, b ? (float) (6 * b) : -2.0f, 34.0f, b == 4 ? 34.0f : (float) (6 * b + 6) };
        tm_ref_rect(&tnt_t, r, tm_const, b ? &green : &red);
    }
    nvc_case_end(n, &tnt_t);
}

/* ---- dither: CONTROL bit 22 ---- */

/* A raw R5G6B5 pixel whose every channel lies between the two values about 1.5 steps: 1 or 2. */
static int
tm_dither_fits(u32 x, u32 y, u32 argb, const void *ctx)
{
    const u32 raw = nvc_encode(NVC_S_R5G6B5, argb), r = raw >> 11, g = (raw >> 5) & 63, b = raw & 31;
    (void) x;
    (void) y;
    (void) ctx;
    return r >= 1 && r <= 2 && g >= 1 && g <= 2 && b >= 1 && b <= 2;
}

/* Diffuse 0C060Ch on R5G6B5 with dither: each channel is 1.5 steps, so a dithered pixel holds 1 or 2 in each and the
   target holds both. Which pixels take which is the chip's dither pattern, not compared. */
static void
tm_dither(nvc *n, u32 surf, u32 cls)
{
    const int d6     = (int) (cls & 1);
    const u32 approx = 0xFF0C060Cu;
    u32       x, y, ones = 0;
    nvc_case_begin(n, "%02X-dither", cls);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, 0x400000u | TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    tm_rect(n, d6, tm_full, 0.5f, approx, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &approx);
    tm_ref_fits(n, &tnt_t, tm_dither_fits, 0, "every channel 1 or 2");
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++)
            ones += nvc_target_get(n, &tnt_t, x, y) >> 11 == 1;
    nvc_log(n, "  INFO red 1 in %u pixels, 2 in %u", ones, 1024 - ones);
    nvc_check(n, ones > 0 && ones < 1024, "both red values present");
    nvc_case_end(n, &tnt_t);
}

/* ---- texel origins: FORMAT bits 5:4 (ZOH) and 7:6 (FOH) ---- */

/* A 4x4 texture: rows 0 and 1 red, green, blue, white by column; rows 2 and 3 red, red, green, green. */
static u32
tm_origin_texel(u32 x, u32 y, const void *ctx)
{
    (void) ctx;
    return y < 2 ? tm_rgbw[x] : x < 2 ? 0xF800u
                                      : 0x07E0u;
}

/* Centered origins as the model reads them, texel i centred at u x 4 = i, half a texel on from the corner grid: the
   pixel centre x + 0.5 is at u x 4 = (x + 0.5) / 8. The top rectangle (rows 0-1 of the texture, nearest) takes texel
   (x + 4) / 8, clamped; the bottom one (rows 2-3, bilinear) is red to x 7 and green from x 16, mixed between. The
   corner grid would take texel x / 8, red to x 11 and green from x 20. */
static int
tm_origin_color(u32 x, u32 y, u32 under, const void *ctx, u32 *argb)
{
    (void) under;
    (void) ctx;
    if (y < 16) {
        *argb = nvc_decode(NVC_S_R5G6B5, tm_rgbw[(x + 4) / 8 < 3 ? (x + 4) / 8 : 3]);
        return 1;
    }
    if (x > 7 && x < 16)
        return 0;
    *argb = x <= 7 ? 0xFFFF0000u : 0xFF00FF00u;
    return 1;
}

/* Both origins centered (1), which 3.68's DX5 state sends when its texel origin flag is clear and NVIDIA's later
   drivers when TEXELALIGNMENT is: nearest in the top rows, bilinear in the bottom ones. Compared as the model reads
   CENTER (half a texel on from CORNER, by rnndb's names; no source draws it), so a failure on the card says the
   reading is wrong; the boundary pixels are logged. */
static void
tm_origin(nvc *n, u32 surf, u32 cls)
{
    static const float top[4] = { -2.0f, -2.0f, 34.0f, 13.0f }, bottom[4] = { -2.0f, 19.0f, 34.0f, 34.0f };
    const int          d6 = (int) (cls & 1);
    nvc_case_begin(n, "%02X-origin-center", cls);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, TM_OFFSET(d6), tm_texture(n, 2, 2, 2, tm_origin_texel, 0));
    nvc_m(n, OBJ, TM_FORMAT(d6), 0x33221551u); /* centered origins, R5G6B5, 1 level, 4x4, clamp */
    nvc_m(n, OBJ, TM_FILTER(d6), 0x11000000u);
    tm_rect(n, d6, top, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &tm_whole);
    nvc_m(n, OBJ, TM_FILTER(d6), 0x22000000u);
    tm_rect(n, d6, bottom, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, top, tm_origin_color, 0);
    tm_ref_rect(&tnt_t, bottom, tm_origin_color, 0);
    nvc_log(n, "  INFO nearest row 6 at x 3-5: %04X %04X %04X; bilinear row 26 at x 8, 12, 16, 20: %04X %04X %04X %04X",
            nvc_target_get(n, &tnt_t, 3, 6), nvc_target_get(n, &tnt_t, 4, 6), nvc_target_get(n, &tnt_t, 5, 6),
            nvc_target_get(n, &tnt_t, 8, 26), nvc_target_get(n, &tnt_t, 12, 26), nvc_target_get(n, &tnt_t, 16, 26),
            nvc_target_get(n, &tnt_t, 20, 26));
    tnt_t.note = "centered origins as half a texel on: an open hardware check";
    nvc_case_end(n, &tnt_t);
}

/* ---- 55h argument 7, TEXTURELOD ---- */

/* Stage 0 argument 7 (TEXTURELOD), which no driver sends. Left half: TEXTURELOD x 0 + diffuse x 1, the diffuse
   whatever argument 7 reads. Right half (55h only): TEXTURELOD x 1 + diffuse, logged, since what the TNT feeds in is
   undocumented (the model reads zero). On 95h NV10's translation refuses argument 7 as a data error and writes
   nothing (pgraph_class_emu_d3d56.cc, MthdEmuD3D6CombineControl): the RMs after 6.50 then stop the channel, and 6.50
   goes on, so the left half takes d3d6_state's colour word, texture 0 x primary on tm_begin's green texture. */
static void
t_texturelod(nvc *n, u32 surf, u32 cls)
{
    static const float left[4] = { -2.0f, -2.0f, 16.0f, 34.0f }, right[4] = { 16.0f, -2.0f, 34.0f, 34.0f };
    const u32          diffuse = 0xFF4080C0u;
    u32                want    = diffuse;
    nvc_case_begin(n, "%02X-combine-texturelod", cls);
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(1, TM_ALWAYS)))
        return;
    nvc_m(n, OBJ, 0x324, 0x250C041Cu);
    tm_rect(n, 1, left, 0.5f, diffuse, 0xFF000000u, &tm_whole);
    if (cls == 0x95) {
        if (nvc_sync_error(n, OBJ, "draw")) {
            nvc_check(n, 1, "the RM stopped the channel at argument 7");
            nvc_case_end(n, 0);
            return;
        }
        nvc_log(n, "  INFO the RM went on: the stage keeps its colour word");
        want = (diffuse & 0xFF000000u) | (tm_function_color(4, 0xFF00FF00u, diffuse) & 0xFFFFFFu);
    } else {
        nvc_m(n, OBJ, 0x324, 0x250C051Cu);
        tm_rect(n, 1, right, 0.5f, diffuse, 0xFF000000u, &tm_whole);
        nvc_sync(n, OBJ, "draw");
        nvc_log(n, "  INFO TEXTURELOD + diffuse read back %08X", nvc_target_get(n, &tnt_t, 25, 16));
    }
    tm_ref_rect(&tnt_t, left, tm_const, &want);
    if (cls != 0x95)
        tm_ref_rect(&tnt_t, right, tm_none, 0);
    nvc_case_end(n, &tnt_t);
}

/* ---- vertices: SX and SY in 12.4 fixed point ---- */

/* A triangle with a vertex at x 4000: the TNT holds SX to 12.4 fixed point, -2048 to 2047.9375
   (doc/hardware/nvidia-nv15-celsius.md, "Legacy arithmetic on NV15"; envytools hwtest/pgraph_class_d3d56.cc), so its
   long edge runs to x 2047.9375 and crosses the target far steeper than the float would. */
static void
t_vertex_fixed(nvc *n, u32 surf, u32 cls)
{
    static const float sent[6] = { 2.0f, 2.0f, 4000.0f, 602.0f, 2.0f, 34.0f };
    static const float held[6] = { 2.0f, 2.0f, 2047.9375f, 602.0f, 2.0f, 34.0f };
    const int          d6      = (int) (cls & 1);
    u32                green   = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-vertex-fixed", cls);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    tnt_triangle(n, d6, sent, tnt_uv_mid, 0.5f, 1.0f, 0xFFFFFFFFu);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&tnt_t, held, const_color, &green);
    nvc_case_end(n, &tnt_t);
}

/* ---- 3D surfaces: CLIP_HORIZONTAL/VERTICAL and the color formats ---- */

/* CLIP_HORIZONTAL x 8 width 16 and CLIP_VERTICAL y 4 height 16 (2F8h, 2FCh; on NV4 the RM takes them,
   29.57 nv4_mini nvHalClass053SetClipHorizontal/Vertical) under a green rectangle over the whole target: green inside
   the clip, the pattern outside. Whether the clip's last column and row are drawn is not compared. CLIP_SIZE then
   puts the clip back for the cases after. */
static void
t_surface_clip(nvc *n, u32 surf, u32 cls)
{
    const int d6 = (int) (cls & 1);
    u32       x, y;
    nvc_case_begin(n, "%02X-clip-hv", surf);
    if (!tm_begin(n, surf, cls, NVC_S_R5G6B5, tm_control(d6, TM_ALWAYS)))
        return;
    nvc_m(n, SURF, 0x2F8, 16u << 16 | 8u);
    nvc_m(n, SURF, 0x2FC, 16u << 16 | 4u);
    tm_rect(n, d6, tm_full, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &tm_whole);
    nvc_m(n, SURF, 0x304, 32u << 16 | 32u);
    nvc_sync(n, OBJ, "draw");
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            const u32 k = y * 32 + x;
            if (x == 24 || y == 20)
                tnt_t.care[k] = 0;
            else if (x >= 8 && x < 24 && y >= 4 && y < 20)
                tnt_t.ref[k] = nvc_encode(tnt_t.fmt, 0xFF00FF00u);
        }
    nvc_case_end(n, &tnt_t);
}

/* 53h/93h FORMAT color `code` (1, 2 X1R5G5B5 with and without Z; 4, 5 X8R8G8B8; 6, 7 X1A7R8G8B8), named as
   nvSetD3DSurfaceState's table names them, read back as target format `fmt`: green over the whole target. */
static void
t_target_format(nvc *n, u32 surf, u32 cls, u32 code)
{
    static const char *const names[8] = { 0, "x1r5g5b5-z", "x1r5g5b5", 0, "x8r8g8b8-z", "x8r8g8b8", "x1a7-z",
                                          "x1a7" };
    static const u32         fmts[8]  = { 0, NVC_S_X1R5G5B5_Z, NVC_S_X1R5G5B5, 0, NVC_S_X8R8G8B8_Z, NVC_S_X8R8G8B8,
                                          8, 9 };
    const int                d6       = (int) (cls & 1);
    u32                      green    = 0xFF00FF00u;
    nvc_case_begin(n, "%02X-target-%s", surf, names[code]);
    /* the driver writes no alpha to X1A7 (CONTROL0 bit 26 clear) */
    if (!tm_begin(n, surf, cls, fmts[code], tm_control(d6, TM_ALWAYS) & (code >= 6 ? ~0x04000000u : ~0u)))
        return;
    nvc_m(n, SURF, 0x300, 0x100u | code);
    tm_rect(n, d6, tm_full, 0.5f, 0xFFFFFFFFu, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &green);
    nvc_case_end(n, &tnt_t);
}

/* ---- 48h patch slots ---- */

/* 48h 0200h, a patch context slot, with a null handle: the chip passes 0200h-020Ch to the RM as MISSING_HW
   (envytools hwtest/pgraph_class_d3d0.cc; the NV3 interface of class 17h, doc/hardware/nvidia-nv3.md). Method only.
   3.68 and 6.50 complete it; the 71.x RMs stop the channel (DEAD000Bh in their error notifier, PFIFO and PGRAPH
   reset), so the step is an error step and only the trace shows the MISSING_HW. */
static void
t_d3d0_patch(nvc *n)
{
    u32 h;
    nvc_case_begin(n, "48-patch-0200");
    h = nvc_object_get(n, 0x48, 0);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x200, 0);
    nvc_sync_error(n, OBJ, "patch slot 0200h");
    nvc_case_end(n, 0);
}

/* The 3D surface class the TNT cases draw on in `phase`, or 0 where they do not run: 53h on NV4 and NV5, 93h on
   NV10 and NV15, where no driver creates the legacy classes and everything runs in phase 1. */
static u32
tnt_surface(nvc *n, int phase)
{
    const u32 s = n->chip >= 0x10 ? 0x93 : 0x53;
    if (n->chip < 4 || phase < legacy_phase(n))
        return 0;
    if (s == 0x93) {
        /* The RMs refuse 94h and 95h in a channel that holds a Celsius object (56h, or 96h on NV15). */
        nvc_object_free(n, 0x56);
        nvc_object_free(n, 0x96);
    }
    return s;
}

/* The TNT keeps 55h's texture 0 offset in MISC32_0 (40050Ch), which the 2D classes' colours and the volatile reset
   also write (envytools' pgraph_class_d3d56.cc), so its 3D engine keeps a copy that the 2D methods leave; the RMs
   save and load the register alone with a channel (29.57 nvHalGrUnloadChannelContext_NV04 and
   nvHalGrLoadChannelContext_NV04). Whether the copy takes that MMIO load decides this case. Channel A draws a
   triangle with the green texture, then a 5Eh's COLOR on another subchannel puts the red texture's offset in
   MISC32_0, and channel B takes PGRAPH, so the RM saves A with that colour and loads it back for A's next triangle,
   which sends vertices only. Green: the copy kept the 3D method's offset; red: it took the load. The emulator's copy
   takes it; the chip's answer is open, so on the TNT the triangle is logged, not compared. The GeForce chips keep the
   offset in Celsius' TEX_OFFSET, which the RM moves with the channel: green. */
static void
t_copy_switch(nvc *n, u32 s)
{
    static const float tri_a[6] = { 2.0f, 2.0f, 14.0f, 2.0f, 2.0f, 14.0f };
    static const float tri_b[6] = { 30.0f, 18.0f, 30.0f, 30.0f, 18.0f, 30.0f };
    const u32          green = 0xFF00FF00u, white = 0xFFFFFFFFu;
    u32                rect, red, x, y;
    nvc_case_begin(n, "%02X-chan-texture-offset", s + 2);
    if (!tnt_d3d6_begin(n, s, NVC_S_R5G6B5, 0x7C182800u))
        return;
    red  = flat_texture(n, 0xF800, 0);
    rect = nvc_object_get(n, 0x5E, 0);
    if (!rect) {
        nvc_case_skip(n, "class 5Eh refused");
        return;
    }
    tlmt_draw(n, tri_a, white);
    nvc_sync(n, OBJ, "A draws");
    nvc_use(n, CTX, rect);
    nvc_m(n, CTX, 0x304, red);
    nvc_sync(n, CTX, "A's colour: the red texture's offset");
    if (other_channel_turn(n))
        return;
    tlmt_draw(n, tri_b, white);
    nvc_sync(n, OBJ, "A draws again");
    ref_inside(&tnt_t, tri_a, const_color, &green);
    nvc_log(n, "  INFO second triangle at (26, 26): %04X (green 07E0: the copy kept the offset; red F800: it took the "
               "load)",
            nvc_target_get(n, &tnt_t, 26, 26));
    if (n->chip >= 0x10)
        ref_inside(&tnt_t, tri_b, const_color, &green);
    else {
        for (y = 0; y < tnt_t.h; y++)
            for (x = 0; x < tnt_t.w; x++)
                if (coverage(tri_b, (float) x + 0.25f, (float) y + 0.25f, 0.8f))
                    tnt_t.care[y * tnt_t.w + x] = 0;
        tnt_t.note = "the TNT's copy and the RM's load: open, the second triangle is not compared";
    }
    nvc_case_end(n, &tnt_t);
}

/* Phase 0 holds what the TNT drivers send, on NV4 and NV5; phase 1 the rest, and last the targets the emulator held
   in CACHE1 when these cases were written, since a held draw costs the channel. */
static void
s_tnt(nvc *n, int phase)
{
    const u32 s = tnt_surface(n, phase);
    if (!s)
        return;
    if (phase == legacy_phase(n)) {
        t_lod_bias(n, s, s + 2, 1, 0x12, 3);
        t_lod_bias(n, s, s + 2, 3, 0xF2, 3);
        t_subtract(n, s);
        t_wbuffer(n, s, s + 2, 0);
        t_mask(n, s, s + 1, 5, 0);
        t_mask(n, s, s + 1, 6, 0);
        t_wrap(n, s, s + 2, 0);
        t_wrap(n, s, s + 2, 1);
    }
    if (phase != 1)
        return;
    t_mux(n, s);
    t_previous_stage0(n, s);
    t_target_x1a7(n, s);
    t_copy_switch(n, s);
    t_target_swizzled(n, s, s + 2);
}

/* MAP 6 and 5 in the stage 0 alpha word, beside the tnt suite's color word cases (combine-op6, combine-op5), and
   the color word's MAP 6 with the specular color. */
static void
s_tnt_map(nvc *n, int phase)
{
    const u32 s = tnt_surface(n, phase);
    if (!s)
        return;
    if (phase == legacy_phase(n)) {
        t_map6(n, s);
        tm_complement_specular(n, s, s + 2);
    }
    if (phase == 1)
        t_map5(n, s);
}

/* The legacy fields one at a time on each class pair (the tm_ cases): phase 0 holds what the TNT drivers send, on
   NV4 and NV5; the 3D surface cases go last. On NV10 and NV15 95h also draws on 53h, which the RMs still give. */
static void
s_tnt_matrix(nvc *n, int phase)
{
    static const u32 codes[6]     = { 1, 2, 3, 4, 6, 7 };
    static const u32 modes[3]     = { 1, 2, 4 };
    static const u32 functions[5] = { 1, 3, 4, 7, 8 };
    static const u32 blends[7][2] = {
        { 5,  6 },
        { 2,  2 },
        { 1,  3 },
        { 9,  1 },
        { 10, 4 },
        { 7,  8 },
        { 11, 2 }
    };
    static const u32 targets[6] = { 1, 2, 4, 5, 6, 7 };
    const u32        s          = tnt_surface(n, phase);
    u32              c, i;
    if (!s)
        return;
    for (c = s + 1; c <= s + 2; c++) {
        const int d6 = (int) (c & 1);
        for (i = 0; i < 6; i++)
            if (tm_phase(n, phase, codes[i] != 1))
                tm_format(n, s, c, codes[i]);
        for (i = 0; i < 3; i++)
            if (tm_phase(n, phase, modes[i] != 4))
                tm_address(n, s, c, modes[i]);
        if (tm_phase(n, phase, 1)) {
            tm_mip_linear(n, s, c, 5, 1);
            tm_mip_linear(n, s, c, 6, 1);
            tm_mip_linear(n, s, c, 6, 0);
            tm_anisotropic(n, s, c);
            tm_specular_fog(n, s, c, 0);
            tm_specular_fog(n, s, c, 1);
            for (i = 0; i < 7; i++)
                tm_blend_case(n, s, c, blends[i][0], blends[i][1]);
            tm_alpha_test(n, s, c);
            tm_dither(n, s, c);
            tm_origin(n, s, c);
            t_wbuffer(n, s, c, 1);
            if (d6) {
                t_combine(n, s, "map2", 0x324, 0x4404050Cu, 0xFF402070u, 0, 0xFF8040E0u, "MAP 2: diffuse x 2");
                t_combine(n, s, "map3", 0x324, 0x6404050Cu, 0xFF201030u, 0, 0xFF8040C0u, "MAP 3: diffuse x 4");
                t_combine(n, s, "map4", 0x324, 0x8404050Cu, 0xFFC0A090u, 0, 0xFF402010u, "MAP 4: diffuse - 0.5");
                t_combine(n, s, "map7", 0x324, 0xE404050Cu, 0xFFC0A090u, 0, 0xFF804020u,
                          "MAP 7: (diffuse - 0.5) x 2");
            } else {
                t_wrap(n, s, c, 0);
                t_wrap(n, s, c, 1);
                t_lod_bias(n, s, c, 1, 0x12, 3);
                t_lod_bias(n, s, c, 3, 0xF2, 3);
                t_lod_bias(n, s, c, 2, 0x02, 4);
                for (i = 0; i < 5; i++)
                    tm_function(n, s, c, functions[i]);
                tm_depth(n, s, c);
                t_wbuffer(n, s, c, 0);
            }
        }
        if (tm_phase(n, phase, 0)) {
            if (!d6) {
                t_mask(n, s, c, 5, 1);
                t_mask(n, s, c, 6, 1);
            } else if (c == 0x55)
                t_texturelod(n, s, c);
            if (n->chip < 0x10)
                t_vertex_fixed(n, s, c);
        }
    }
    if (!tm_phase(n, phase, 0))
        return;
    t_surface_clip(n, s, s + 2);
    for (i = 0; i < 6; i++)
        t_target_format(n, s, s + 2, targets[i]);
    if (s != 0x93)
        return;
    /* 71.84, 6.50, 71.89 and the Linux RM refuse 53h while the channel holds 93h; 3.68 gives both. */
    nvc_object_free(n, 0x93);
    t_surface_clip(n, 0x53, 0x95);
    for (i = 0; i < 6; i++)
        t_target_format(n, 0x53, 0x95, targets[i]);
    nvc_object_free(n, 0x53);
}

/* Methods the chip refuses or hands to the RM, after everything else since the RMs after 6.50 stop the channel on
   them: 95h's argument 7, then 48h's patch slot (3.68 and 5.32 have frozen the guest on 48h). */
static void
s_tnt_errors(nvc *n, int phase)
{
    if (phase != 1 || n->chip < 4)
        return;
    if (n->chip >= 0x10 && tnt_surface(n, phase))
        t_texturelod(n, 0x93, 0x95);
    if (n->chip < 0x15)
        t_d3d0_patch(n);
}

/* ---- NV3 Direct3D 5 class 48h ---- */

/* Surfaces 5Ah (color) and 5Bh (zeta) take the 58h methods, from the TNT on with a DMA object (184h). The GeForce2
   GTS has no 48h in PGRAPH (envytools' hwtest, test_invalid_class): its RMs grant the object, and its first method
   raises ILLEGAL_MTHD, which stops the channel. From the TNT on the triangles clip to the user clip, which 48h's 188h
   loads from a 19h object: unbound, the last case's clip stays, so the case binds one over the target. Sets up a 32x32
   X1R5G5B5 target `t` with 48h bound to it in OBJ; 0 when the case is skipped. */
/* d48_begin goes on without PATCH_VALID: the case sends no draw. */
static int d48_no_draw;

static int
d48_begin(nvc *n, nvc_target *t)
{
    u32 h, hc, hz, clip = 0, zeta;
    nvc_target_init(n, t, NVC_S_X1R5G5B5, 32, 32, 0);
    nvc_target_pattern(n, t);
    zeta = nvc_vram_alloc(n, t->pitch * t->h, 256);
    h    = nvc_object_get(n, 0x48, 0);
    hc   = nvc_object_get(n, 0x5A, 0);
    if (!h || !hc) {
        nvc_case_skip(n, "class refused");
        return 0;
    }
    if (n->chip >= 0x15) {
        nvc_case_skip(n, "no 48h in NV15's PGRAPH: its methods raise ILLEGAL_MTHD");
        return 0;
    }
    nvc_use(n, SURF, hc);
    if (n->chip >= 4)
        nvc_m(n, SURF, 0x184, n->vram.handle);
    nvc_m(n, SURF, 0x300, 0x01000000u);
    nvc_m(n, SURF, 0x308, t->pitch);
    nvc_m(n, SURF, 0x30C, t->offset);
    if (n->chip >= 4)
        clip = nvc_object_get(n, 0x19, 0);
    if (clip) {
        nvc_use(n, CTX, clip);
        nvc_m(n, CTX, 0x300, 0);
        nvc_m(n, CTX, 0x304, t->h << 16 | t->w);
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    if (clip)
        nvc_m(n, OBJ, 0x188, clip);
    nvc_m(n, OBJ, 0x18C, hc);
    /* The 7x RMs give a channel one of 53h, 5Ah, 5Bh and 93h (02010106h), so the colour surface is freed once bound,
       before the zeta surface is made. PGRAPH keeps both surfaces' state and the binds' slots. */
    nvc_object_free(n, 0x5A);
    hz = nvc_object_try(n, 0x5B, 0);
    if (!hz) {
        t->note = "no zeta surface: the RM refused 5Bh";
    } else {
        nvc_use(n, CTX, hz);
        if (n->chip >= 4)
            nvc_m(n, CTX, 0x184, n->vram.handle);
        nvc_m(n, CTX, 0x300, 0x01010001u);
        nvc_m(n, CTX, 0x308, t->pitch);
        nvc_m(n, CTX, 0x30C, zeta);
        nvc_m(n, OBJ, 0x190, hz);
    }
    /* On NV4 the RM runs the binds and sets PATCH_VALID once both surfaces are bound (29.57 class048Validate; 3.68
       at the zeta bind; 71.84 and 6.50 not on the colour bind alone, 72.14 in some runs only): without it the draw
       raises PATCH_EXCEPTION, which 71.84 and 72.14 stop the channel on, and draws nothing. The binds still run. */
    if (n->chip == 4 && !hz && !d48_no_draw) {
        nvc_sync(n, OBJ, "binds");
        nvc_case_skip(n, "no zeta surface: NV4's RM sets PATCH_VALID only with both 5Ah and 5Bh bound");
        return 0;
    }
    return 1;
}

/* 48-flat's state: a green 4x4 X1R5G5B5 texture and green fog, so the texture function and the fog leave green
   whatever their reading. */
static void
d48_flat_state(nvc *n, u32 tex)
{
    nvc_m(n, OBJ, 0x304, tex);
    nvc_m(n, OBJ, 0x308, 1u << 20 | 2u << 24 | 2u << 28); /* X1R5G5B5, 4x4 */
    nvc_m(n, OBJ, 0x30C, 0);
    nvc_m(n, OBJ, 0x310, 0x0000FF00u);
    nvc_m(n, OBJ, 0x314, 0x440811F0u); /* clamp, normal source, no cull, Z ALWAYS no write, color always */
    nvc_m(n, OBJ, 0x318, 0x800);
}

static u32
d48_green_texture(nvc *n)
{
    u32 words[8], i, tex;
    for (i = 0; i < 8; i++)
        words[i] = 0x03E003E0u;
    tex = nvc_vram_alloc(n, sizeof(words), 256);
    nvc_vram_write(n, tex, words, sizeof(words));
    return tex;
}

/* A green triangle through the green texture. */
static void
nv3_d3d(nvc *n)
{
    static nvc_target t;
    u32               tex, green = 0xFF00FF00u, i;
    nvc_case_begin(n, "48-flat");
    tex = d48_green_texture(n);
    if (!d48_begin(n, &t))
        return;
    d48_flat_state(n, tex);
    for (i = 0; i < 3; i++) {
        u32 m = 0x1000 + 0x20 * i;
        /* Slot i; the last vertex closes triangle (2,1,0). */
        nvc_m(n, OBJ, m, 0xFF000000u | (i == 2 ? 0x222012u : i * 0x111111u));
        nvc_m(n, OBJ, m + 4, green);
        nvc_mf(n, OBJ, m + 8, tri_main[2 * i]);
        nvc_mf(n, OBJ, m + 12, tri_main[2 * i + 1]);
        nvc_mf(n, OBJ, m + 16, 0.5f);
        nvc_mf(n, OBJ, m + 20, 1.0f);
        nvc_mf(n, OBJ, m + 24, 0.5f);
        nvc_mf(n, OBJ, m + 28, 0.5f);
    }
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

/* CONFIG bits 1:0, the interpolator, through the TNT's 48h (as nvclass3's 48-origin-* on NV3): ZOH_MS (0) and ZOH (1)
   sample the nearest texel, FOH (2) bilinear. CONFIG sets ORIGIN_ZOH's corner bit for ZOH_MS alone and TEXTURE_FORMAT
   clears ORIGIN_FOH's (envytools' pgraph_class_d3d56.cc; NV10's pgraph_class_emu_d3d56.cc alike), PGRAPH's bit
   CORNER 1, CENTER 0 (NVIDIA's NV4 reference): ZOH_MS samples Direct3D's grid, ZOH and FOH centre texel i at
   u x 4 = i. A 4x4 texture, rows 0 and 1 red, green, blue, white by column, rows 2 and 3 red, red, green, green,
   across the target at 8 pixels a texel, u = (x + 1/4) / 32, so that no pixel, sampled at its corner or its centre,
   lies on a texel's edge; v 1/4 for the nearest filters, 3/4 for FOH. ZOH_MS takes texel x / 8, ZOH (x + 4) / 8,
   clamped; FOH is red to x 7 and green from x 16, mixed between. Fog bytes 0 leave the colour as it is. The rows at
   the rectangle's edges are left out. */
static void
d48_origin(nvc *n, u32 interpolator)
{
    static const char *const names[3]   = { "zoh-ms", "zoh", "foh" };
    static const u32         rgbw[4]    = { 0x7C00u, 0x03E0u, 0x001Fu, 0x7FFFu };
    static const u32         fog_tri[4] = { 0x000000u, 0x111111u, 0x222012u, 0x333123u };
    static const float       xs[2] = { -8.25f, 39.75f }, ys[2] = { 4.0f, 28.0f }, us[2] = { -0.25f, 1.25f };
    static nvc_target        t;
    const float              v = interpolator == 2 ? 0.75f : 0.25f;
    u32                      tex, words[8] = { 0 }, x, y, i;
    nvc_case_begin(n, "48-origin-%s", names[interpolator]);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) {
            const u32 k = nvc_morton(x, y, 2, 2);
            words[k / 2] |= (y < 2 ? rgbw[x] : rgbw[x / 2]) << 16 * (k & 1);
        }
    tex = nvc_vram_alloc(n, sizeof(words), 256);
    nvc_vram_write(n, tex, words, sizeof(words));
    if (!d48_begin(n, &t))
        return;
    nvc_m(n, OBJ, 0x304, tex);
    nvc_m(n, OBJ, 0x308, 1u << 20 | 2u << 24 | 2u << 28); /* X1R5G5B5, 4x4 */
    nvc_m(n, OBJ, 0x30C, 0);
    nvc_m(n, OBJ, 0x310, 0);
    nvc_m(n, OBJ, 0x314, 0x440811F0u | interpolator); /* clamp, normal source, no cull, Z ALWAYS no write, color always */
    nvc_m(n, OBJ, 0x318, 0x800);
    /* (-8.25, 4)-(39.75, 28) at u -1/4 to 5/4: slot 2 closes triangle (2,1,0), slot 3 (3,2,1). */
    for (i = 0; i < 4; i++) {
        u32 m = 0x1000 + 0x20 * i;
        nvc_m(n, OBJ, m, fog_tri[i]);
        nvc_m(n, OBJ, m + 4, 0xFFFFFFFFu);
        nvc_mf(n, OBJ, m + 8, xs[i & 1]);
        nvc_mf(n, OBJ, m + 12, ys[i >> 1]);
        nvc_mf(n, OBJ, m + 16, 0.5f);
        nvc_mf(n, OBJ, m + 20, 1.0f);
        nvc_mf(n, OBJ, m + 24, us[i & 1]);
        nvc_mf(n, OBJ, m + 28, v);
    }
    nvc_sync(n, OBJ, "draw");
    for (y = 3; y <= 28; y++)
        for (x = 0; x < t.w; x++) {
            const u32 k = y * t.w + x;
            if (y < 5 || y > 26 || (interpolator == 2 && x > 7 && x < 16))
                t.care[k] = 0;
            else if (interpolator == 0)
                t.ref[k] = rgbw[x / 8];
            else if (interpolator == 1)
                t.ref[k] = rgbw[(x + 4) / 8 < 3 ? (x + 4) / 8 : 3];
            else
                t.ref[k] = rgbw[x < 8 ? 0 : 1];
        }
    nvc_log(n, "  INFO row 16 at x 3, 4, 7, 8, 11, 12, 16, 19: %04X %04X %04X %04X %04X %04X %04X %04X",
            nvc_target_get(n, &t, 3, 16), nvc_target_get(n, &t, 4, 16), nvc_target_get(n, &t, 7, 16),
            nvc_target_get(n, &t, 8, 16), nvc_target_get(n, &t, 11, 16), nvc_target_get(n, &t, 12, 16),
            nvc_target_get(n, &t, 16, 16), nvc_target_get(n, &t, 19, 16));
    nvc_case_end(n, &t);
}

/* CONFIG bits 11:10, the source mode, through 48h: a white A1R5G5B5 texture of alpha 0 times red vertices of alpha FFh,
   the alpha the texel's times the vertex's (bit 8), blended by the source alpha over the pattern, with green fog and
   fog bytes 0. The GeForce 256 draws 48h with the register combiners CONFIG sets (envytools' MthdEmuEmuD3D0Config):
   mode 0 leaves the pattern, mode 3 takes alpha 1 and draws red, mode 2 inverts the alpha, red too, mode 1 the colour
   as well, cyan; its final combiner reads spare 0 alone, so nothing is fogged. The TNT keeps the mode in MISC32_3
   alone (pgraph_class_d3d56.cc) and draws it as NV3's source colour stage, the same colours; it fogs, but fog bytes 0
   fog nothing. CONFIG turns dithering on, which may move the pattern under mode 0's triangle by one step. */
static void
d48_source(nvc *n, u32 mode)
{
    static const u32  colors[4] = { 0, 0xFF00FFFFu, 0xFFFF0000u, 0xFFFF0000u };
    static nvc_target t;
    u32               words[8], tex, i;
    nvc_case_begin(n, "48-source-%u", mode);
    for (i = 0; i < 8; i++)
        words[i] = 0x7FFF7FFFu;
    tex = nvc_vram_alloc(n, sizeof(words), 256);
    nvc_vram_write(n, tex, words, sizeof(words));
    if (!d48_begin(n, &t))
        return;
    nvc_m(n, OBJ, 0x304, tex);
    nvc_m(n, OBJ, 0x308, 2u << 24 | 2u << 28); /* A1R5G5B5, 4x4 */
    nvc_m(n, OBJ, 0x30C, 0);
    nvc_m(n, OBJ, 0x310, 0x0000FF00u);
    nvc_m(n, OBJ, 0x314, 0x040811F0u | mode << 10); /* clamp, texel alpha times vertex, source alpha blending */
    nvc_m(n, OBJ, 0x318, 0x800);
    for (i = 0; i < 3; i++) {
        u32 m = 0x1000 + 0x20 * i;
        nvc_m(n, OBJ, m, i == 2 ? 0x222012u : i * 0x111111u);
        nvc_m(n, OBJ, m + 4, 0xFFFF0000u);
        nvc_mf(n, OBJ, m + 8, tri_main[2 * i]);
        nvc_mf(n, OBJ, m + 12, tri_main[2 * i + 1]);
        nvc_mf(n, OBJ, m + 16, 0.5f);
        nvc_mf(n, OBJ, m + 20, 1.0f);
        nvc_mf(n, OBJ, m + 24, 0.5f);
        nvc_mf(n, OBJ, m + 28, 0.5f);
    }
    nvc_sync(n, OBJ, "draw");
    nvc_log(n, "  INFO (12, 12): %04X", nvc_target_get(n, &t, 12, 12));
    if (mode)
        ref_inside(&t, tri_main, const_color, &colors[mode]);
    else
        t.tolerance = 8; /* one X1R5G5B5 step: the dithered pattern */
    nvc_case_end(n, &t);
}

/* ---- suites ---- */

static int
has_celsius(const nvc *n)
{
    return n->chip >= 0x10;
}

static void
s_celsius(nvc *n, int phase)
{
    if (!has_celsius(n))
        return;
    if (phase == 0) {
        c_flat(n, NVC_S_R5G6B5);
        c_flat(n, NVC_S_A8R8G8B8);
        c_lit(n);
        c_textured(n, 0);
        c_textured(n, 1);
        c_multitexture(n);
        c_depth(n, NVC_S_R5G6B5);
        c_depth(n, NVC_S_A8R8G8B8);
        c_blend(n, 0x8006, 0x302, 0x303, 0x80FFFFFFu, 0);
        c_array(n, 0);
        c_array(n, 1);
        c_array(n, 2);
        return;
    }
    c_weight(n, 1.0f);
    c_weight(n, 0.0f);
    c_spot(n, 1);
    c_spot(n, 0);
    c_specular(n, 0);
    c_specular(n, 1);
    c_blend(n, 0x8007, 1, 1, 0xFF8040C0u, 0);
    c_blend(n, 0x8008, 1, 1, 0xFF8040C0u, 0);
    c_blend(n, 0x800A, 1, 1, 0xFF8040C0u, 0);
    c_blend(n, 0x800B, 1, 1, 0xFF8040C0u, 0);
    c_blend(n, 0x8006, 0x8001, 0x8002, 0xFFFFFFFFu, 0x80FF4000u);
    c_blend(n, 0x8006, 0x8003, 0x8004, 0xFFFFFFFFu, 0x40FF4000u);
    c_polygon_mode(n, 0x1B01);
    c_polygon_mode(n, 0x1B00);
    c_polygon_edge(n, 0x1B01);
    c_polygon_edge(n, 0x1B00);
    c_texgen(n, 0x2400);
    c_texgen(n, 0x2401);
    c_user_clip(n);
    c_dxt(n, 0x0C);
    c_dxt(n, 0x0E);
    c_dxt(n, 0x0F);
    c_stencil(n);
    c_logic_op(n);
}

/* The other Celsius class number: 56h on NV15 draws the projected triangle; 96h on NV10 is the RM's verdict only. */
static void
s_celsius_other(nvc *n, int phase)
{
    static nvc_target t;
    if (!has_celsius(n) || phase != 1)
        return;
    if (n->chip < 0x15) {
        nvc_case_begin(n, "96-on-nv10");
        nvc_object_get(n, 0x96, 0);
        nvc_case_end(n, 0);
        return;
    }
    nvc_case_begin(n, "56-flat");
    if (nvc_celsius_flat(n, 0x56, &t)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_case_end(n, &t);
}

static void
legacy_pair(nvc *n, u32 s, int phase)
{
    l_d3d5(n, s, 0);
    l_d3d6(n, s);
    if (phase == 0)
        return;
    l_d3d5(n, s, 1);
    l_d3d6_stencil(n, s);
}

static void
s_legacy(nvc *n, int phase)
{
    if (n->chip < 4 || phase != legacy_phase(n))
        return;
    legacy_pair(n, 0x53, phase);
    if (n->chip < 0x10)
        return;
    /* The RMs refuse 94h and 95h in a channel that holds a Celsius object (56h, or 96h on NV15). */
    nvc_object_free(n, 0x56);
    nvc_object_free(n, 0x96);
    legacy_pair(n, 0x93, phase);
}

static void
s_legacy_rest(nvc *n, int phase)
{
    /* DMA textures and 55h stencil, which the emulator lists as limits, run after everything a driver sends. */
    if (n->chip < 4 || n->chip >= 0x10 || phase != 1)
        return;
    l_d3d5(n, 0x53, 1);
    l_d3d6_stencil(n, 0x53);
}

static void
s_nv3_d3d(nvc *n, int phase)
{
    u32 interpolator, mode;
    if (phase != (n->chip == 3 ? 0 : 1))
        return;
    nv3_d3d(n);
    for (interpolator = 0; interpolator < 3; interpolator++)
        d48_origin(n, interpolator);
    for (mode = 0; mode < 4; mode++)
        d48_source(n, mode);
    /* The RMs after 3.68 refuse 93h in a channel that holds 5Ah, as they refuse 5Bh (6.50 status 6, 71.84
       02010106h), so the 93h cases after this suite get the channel without them. */
    nvc_object_free(n, 0x48);
    nvc_object_free(n, 0x5A);
    nvc_object_free(n, 0x5B);
}

/* Celsius state the drivers send, then warnings and flip data they never send. The cases the emulator holds go last
   in their phase, since a held draw costs the channel. */
static void
s_celsius_gaps(nvc *n, int phase)
{
    unsigned i;
    if (!has_celsius(n))
        return;
    if (phase == 0) {
        c_fog_plane_defaults(n);
        c_texture_a8(n);
        c_texture_cube(n);
        c_texture_key(n);
        c_lod_bias(n, -1);
        c_lod_bias(n, 1);
        c_window_clip(n);
        c_polygon_offset(n);
        c_depth_range(n);
        c_point(n, 0);
        c_point(n, 1);
        for (i = 0; i < sizeof(fog_cases) / sizeof(fog_cases[0]); i++)
            c_fog_table(n, &fog_cases[i]);
        c_bypass_rows(n);
        c_bypass_zrows(n);
        c_wbuffer(n, NVC_S_R5G6B5);
        c_wbuffer(n, NVC_S_A8R8G8B8);
        c_sw_viewport_offset(n);
        c_sw_material_emission(n);
        c_sw_state(n);
        c_texture_palette(n);
        c_flat_x1r5g5b5(n, NVC_S_X1R5G5B5_Z, 1);
        c_target_swizzled(n);
        return;
    }
    c_flat_x1r5g5b5(n, NVC_S_X1R5G5B5, 2);
    c_line_width(n);
    c_warn_in_primitive(n);
    c_warn_value(n);
    c_warn_report(n);
    c_flip_wait(n);
}

/* Matrix cases: phase 0 what NVIDIA's drivers send, phase 1 the rest; the flip case last, as a broken increment
   would leave FLIP_WAIT waiting, and the targets the model refuses after it. */
static void
s_celsius_matrix_cases(nvc *n, int phase)
{
    if (phase == 0) {
        c_texture_l8(n);
        c_texture_palette_key(n);
        c_texture_rect(n);
        c_wrap_cylindrical(n, 0);
        c_wrap_cylindrical(n, 1);
        c_texture_anisotropy(n);
        c_texture_min_lod(n);
        c_d3d_defaults(n);
        c_attenuation(n, 0);
        c_attenuation(n, 1);
        c_material_factor(n);
        c_normal_short(n);
        c_fog_vertex(n);
        c_fog_plane(n);
        c_fog_specular_alpha(n, 0);
        c_fog_specular_alpha(n, 1);
        c_vertex_color2(n, "4f");
        c_vertex_color2(n, "3f");
        c_vertex_color2(n, "4i");
        c_xf_sync(n);
        c_logic_copy(n);
        c_sw_viewport_translate(n);
        c_flat_x1r5g5b5(n, 8, 6);
        c_flip_incr_write(n);
        return;
    }
    c_sync(n);
    c_unknown_methods(n);
    c_vertex_pos_short(n, 0);
    c_vertex_pos_short(n, 1);
    c_vertex_color_float(n, 1);
    c_vertex_color_float(n, 0);
    c_vertex_texcoord(n, 0, "2i");
    c_vertex_texcoord(n, 0, "4i");
    c_vertex_texcoord(n, 1, "2f");
    c_vertex_texcoord(n, 1, "4f");
    c_vertex_texcoord(n, 1, "2i");
    c_vertex_texcoord(n, 1, "4i");
    c_texture_i8_rect(n);
    c_wrap_mode(n, 4);
    c_wrap_mode(n, 5);
    c_texture_code(n, 0x08, 0x11111451u);
    c_texture_code(n, 0x14, 0x33121A51u);
}

/* Under the chip's class, then on NV15 under 56h as well: the targets the draw is refused on (gap C9), whose stuck
   channel the next case would start after. */
static void
s_celsius_matrix_refused(nvc *n)
{
    unsigned pass;
    for (pass = 0; pass < (n->chip >= 0x15 ? 2u : 1u); pass++) {
        celsius_as = pass ? 0x56 : 0;
        c_target_low_bits(n, NVC_S_Y16, 0xA);
        c_target_low_bits(n, NVC_S_Y8, 9);
    }
    celsius_as = 0;
}

/* The matrix rows' cases under the chip's class, then on NV15 those and the celsius and celsius-gaps suites under 56h
   as well (the 56h rows name both chips); then the cases whose methods raise an error for the RM to handle
   (DATA_ERROR, ILLEGAL_MTHD), and last the refused draws. A refused draw leaves its primitive open, and 6.50 gives
   that PGRAPH state to the next channel with the same number, so nothing that draws comes after them. */
static void
s_celsius_matrix(nvc *n, int phase)
{
    if (!has_celsius(n))
        return;
    s_celsius_matrix_cases(n, phase);
    if (n->chip >= 0x15) {
        celsius_as = 0x56;
        s_celsius(n, phase);
        s_celsius_gaps(n, phase);
        s_celsius_matrix_cases(n, phase);
        celsius_as = 0;
    }
    if (phase == 1) {
        c_texture_pitch_error(n);
        c_texture_format_error(n);
        if (n->chip >= 0x15) {
            celsius_as = 0x56;
            c_texture_pitch_error(n);
            c_texture_format_error(n);
            celsius_as = 0;
            c_illegal(n, 0x96, 0x134);
        }
        c_illegal(n, 0x56, 0xD40);
        s_celsius_matrix_refused(n);
    }
}

/* The cases of the fixes that drew on gfx3d's B8 and G8B8 targets, its minimum level of detail, an outline's slope, its
   smoothing and its mux on the alpha's low bit: the Celsius ones, then the TNT mask bit LSB, whose 93h objects free
   the Celsius ones on NV10 and NV15. */
static void
s_gaps_3d(nvc *n, int phase)
{
    u32 s;
    if (has_celsius(n) && phase == 1) {
        c_texture_min_lod_mag(n);
        c_polygon_offset_outline(n);
        c_smooth(n, 0);
        c_smooth(n, 1);
        c_target_low_bits(n, NVC_S_Y16, 0xA);
        c_target_low_bits(n, NVC_S_Y8, 9);
    }
    s = tnt_surface(n, phase);
    if (!s || phase != 1)
        return;
    t_mask(n, s, s + 1, 5, 1);
    t_mask(n, s, s + 1, 6, 1);
}

/* ---- the NV10 family's 53h with 95h, Celsius in two channels, 48h's state on the TNT (suite nvc3d) ---- */

/* D3D020: 53h FORMAT 108h, the A8R8G8B8 target tm_begin sends as it is: the alpha byte is written. The diffuse alpha
   80h passes d3d6_state's alpha word (primary x 1) over the pattern's FFh. */
static void
t_target_a8r8g8b8(nvc *n, u32 surf, u32 cls)
{
    const int d6   = (int) (cls & 1);
    u32       want = 0x8000FF00u;
    nvc_case_begin(n, "%02X-target-a8r8g8b8", surf);
    if (!tm_begin(n, surf, cls, NVC_S_A8R8G8B8, tm_control(d6, TM_ALWAYS)))
        return;
    tm_rect(n, d6, tm_full, 0.5f, 0x80FFFFFFu, 0xFF000000u, &tm_whole);
    nvc_sync(n, OBJ, "draw");
    tm_ref_rect(&tnt_t, tm_full, tm_const, &want);
    nvc_case_end(n, &tnt_t);
}

/* D3D023: 53h's zeta, Z16 under a 16-bit colour and Z24S8 (depth 31:8, stencil 7:0) under a 32-bit one, through
   CONTROL Z enable (bit 14) and Z write (bit 24) with LESS: a red triangle at depth 0.5, then a green one at 0.25
   over it, in front where they overlap. The zeta holds each one's depth scaled to the format's range where it was
   drawn and the clear value elsewhere: logged, and compared within 1/256 of the range. */
static void
t_zeta(nvc *n, u32 surf, u32 cls, u32 fmt)
{
    static const u32 at[3][2] = {
        { 14, 12 },
        { 22, 22 },
        { 1,  1  }
    };
    static const float depth[3] = { 0.25f, 0.5f, 1.0f };
    const int          d6       = (int) (cls & 1);
    const int          z24      = nvc_fmt_bpp(fmt) == 4;
    const u32          full     = z24 ? 0xFFFFFFu : 0xFFFFu;
    tri3d              tris[2];
    nvc_target         zt;
    unsigned           i;
    nvc_case_begin(n, "%02X-zeta-%s", surf, z24 ? "z24s8" : "z16");
    if (!tm_begin(n, surf, cls, fmt, tm_control(d6, 0x01024800u)))
        return;
    if (d6)
        nvc_m(n, OBJ, 0x324, 0x2404050Cu); /* color: diffuse */
    else
        nvc_m(n, OBJ, TM_OFFSET(d6), flat_texture(n, 0xFFFF, 0));
    nvc_copy(tris[0].xy, tri_back, sizeof(tri_back));
    tris[0].z    = depth[1];
    tris[0].argb = 0xFFFF0000u;
    nvc_copy(tris[1].xy, tri_main, sizeof(tri_main));
    tris[1].z    = depth[0];
    tris[1].argb = 0xFF00FF00u;
    for (i = 0; i < 2; i++)
        tnt_triangle(n, d6, tris[i].xy, tnt_uv_mid, tris[i].z, 1.0f, tris[i].argb);
    nvc_sync(n, OBJ, "draw");
    zt        = tnt_t;
    zt.offset = tm_zeta;
    zt.fmt    = z24 ? NVC_S_Y32 : zt.fmt; /* the whole word: an X8R8G8B8 read drops bits 31:24, depth bits */
    for (i = 0; i < 3 && !n->skipping; i++) {
        const u32 word = nvc_target_get(n, &zt, at[i][0], at[i][1]), got = z24 ? word >> 8 : word;
        const u32 want = (u32) (depth[i] * (float) full), diff = got > want ? got - want : want - got;
        nvc_check(n, diff <= full >> 8, "  zeta at (%u, %u): %08X, want depth %08X", at[i][0], at[i][1], word, want);
    }
    ref_scene(&tnt_t, tris, 2, 1, 1.0f);
    nvc_case_end(n, &tnt_t);
}

/* PGR051: two channels, each with its own Celsius object. Channel B has a target clip 16 pixels wide (400550h), the
   2x2 texture (400E00h) and the textured combiners (400E40h on); channel A the full clip, no texture and the
   untextured ones. Each draws after the other set its state, sending none: the RM's context switch must bring back
   the channel's own. A draws a green triangle (diffuse) into the top half of a 32x64 target, B a red one (texel
   (0, 0)) into the bottom half, cut at x = 16. */
static void
c_chan_split(nvc *n)
{
    static nvc_target t, half;
    celsius           ca, cb;
    const u32         cls = celsius_class(n), green = 0xFF00FF00u;
    u32               x, y;
    nvc_case_begin(n, "%02X-chan-split", cls);
    nvc_target_init(n, &t, NVC_S_R5G6B5, 32, 64, 0);
    nvc_target_pattern(n, &t);
    half   = t;
    half.h = 32;
    nvc_kick(n);
    if (nvc_fresh_channel(n)) {
        nvc_case_skip(n, "no second channel");
        return;
    }
    half.offset = t.offset + 32 * t.pitch;
    if (celsius_setup(n, &cb, cls, &half, 0, 0)) {
        nvc_channel(n, 0);
        nvc_case_skip(n, "class refused in channel B");
        return;
    }
    unit0(n, texture_2x2(n), 0x111112D1u);
    textured_combiner(n);
    nvc_m(n, OBJ, 0x200, 16u << 16);
    nvc_sync(n, OBJ, "B state");
    nvc_channel(n, 0);
    half.offset = t.offset;
    if (celsius_setup(n, &ca, cls, &half, 0, 0)) {
        nvc_case_skip(n, "class refused in channel A");
        return;
    }
    nvc_sync(n, OBJ, "A state");
    nvc_channel(n, 1);
    draw_textured(n, tri_main, 0.25f, 0.25f);
    nvc_sync(n, OBJ, "B draws");
    nvc_channel(n, 0);
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "A draws");
    nvc_channel_close(n, 1);
    ref_inside(&t, tri_main, const_color, &green);
    for (y = 0; y < 32; y++)
        for (x = 0; x < 16; x++) {
            const int c = coverage(tri_main, (float) x + 0.25f, (float) y + 0.25f, 0.8f);
            const u32 k = (32 + y) * t.w + x;
            if (c < 0)
                t.care[k] = 0;
            else if (c > 0)
                t.ref[k] = nvc_encode(t.fmt, 0xFFFF0000u);
        }
    nvc_case_end(n, &t);
}

/* D3D001, D3D003, D3D005-D3D010: 48-flat's binds and state, synced, without the draw. Under the XP RMs, which give
   one of 5Ah and 5Bh per channel, the TNT never gets PATCH_VALID, so its state methods are all of 48h that runs
   there. The target keeps its pattern. */
static void
d48_state_only(nvc *n)
{
    static nvc_target t;
    u32               tex;
    int               ok;
    nvc_case_begin(n, "48-state-only");
    tex         = d48_green_texture(n);
    d48_no_draw = 1;
    ok          = d48_begin(n, &t);
    d48_no_draw = 0;
    if (!ok)
        return;
    d48_flat_state(n, tex);
    nvc_sync(n, OBJ, "state");
    nvc_case_end(n, &t);
}

/* Phase 0: what the drivers do (two GL contexts; 48h's state on the TNT). Phase 1: 53h with 95h on the NV10 family,
   which no driver creates there; the RMs refuse 95h beside a Celsius object and 53h beside 93h. */
static void
s_nvc3d(nvc *n, int phase)
{
    if (phase == 0) {
        if (has_celsius(n))
            c_chan_split(n);
        if (n->chip == 4)
            d48_state_only(n);
        return;
    }
    if (n->chip < 0x10)
        return;
    nvc_object_free(n, 0x56);
    nvc_object_free(n, 0x96);
    nvc_object_free(n, 0x93);
    t_target_a8r8g8b8(n, 0x53, 0x95);
    t_target_swizzled(n, 0x53, 0x95);
    t_zeta(n, 0x53, 0x95, NVC_S_R5G6B5);
    t_zeta(n, 0x53, 0x95, NVC_S_X8R8G8B8);
    nvc_object_free(n, 0x95);
    nvc_object_free(n, 0x53);
}

const nvc_suite nvc_suites_3d[] = {
    /* 56h has no method that turns off the logic op that 96-logic-xor leaves on, so it draws first. */
    { "celsius-other",  s_celsius_other  },
    { "celsius",        s_celsius        },
    { "legacy",         s_legacy         },
    { "legacy-rest",    s_legacy_rest    },
    { "48",             s_nv3_d3d        },
    { "tnt",            s_tnt            },
    { "tnt-map",        s_tnt_map        },
    { "tnt-matrix",     s_tnt_matrix     },
    { "celsius-gaps",   s_celsius_gaps   },
    { "celsius-matrix", s_celsius_matrix },
    { "tnt-errors",     s_tnt_errors     },
    { "gaps-3d",        s_gaps_3d        },
    { "nvc3d",          s_nvc3d          },
    { 0,                0                }
};
