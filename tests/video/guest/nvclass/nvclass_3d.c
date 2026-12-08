/* SPDX-License-Identifier: GPL-2.0-or-later */
/* 3D class scripts: Celsius (96h on NV15, 56h on NV10), the legacy triangle classes 54h/55h with surface 53h, and
   NV3's 48h. Methods, words and expected pixels follow doc/hardware/nvidia-nv15-celsius.md (method tables, worked
   examples, lighting and blending equations, legacy fields). Where that chapter lists the arithmetic as an open
   hardware check, the scripts compare only what any reading of it agrees on and say so in the log. */
#include "nvclass.h"

#define OBJ  0
#define SURF 1
#define CTX  2

/* ---- coverage reference ---- */

typedef struct tri3d {
    float xy[6];
    float z;   /* depth units, constant over the triangle */
    u32   argb;
} tri3d;

/* 1 inside, 0 outside, -1 within `margin` pixels of an edge, where the pixel center convention and the fill rule
   (open hardware checks) decide. Centers are taken anywhere in [x, x + 0.5]. */
static int coverage(const float *v, float px, float py, float margin)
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
static void ref_scene(nvc_target *t, const tri3d *tris, unsigned count, int depth, float zclear)
{
    u32 x, y;
    unsigned i;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            float z = zclear;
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
static void ref_edges_unsure(nvc_target *t, const float *v, float margin)
{
    u32 x, y;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++)
            if (coverage(v, (float) x + 0.25f, (float) y + 0.25f, margin) < 0)
                t->care[y * t->w + x] = 0;
}

static void ref_inside(nvc_target *t, const float *v, u32 (*color)(u32 d_raw, const nvc_target *t, const void *ctx),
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

void nvc_ref_flat_triangle(nvc_target *t, const float *xy, u32 argb)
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

static u32 celsius_class(const nvc *n)
{
    return n->chip >= 0x15 ? 0x96 : 0x56;
}

/* Packed RGBA bytes (VERTEX_COL_4UB, vertex array type 4): R [7:0], G [15:8], B [23:16], A [31:24]. */
static u32 rgba(u32 argb)
{
    return (argb & 0xFF000000u) | (argb & 0xFF) << 16 | (argb & 0xFF00) | ((argb >> 16) & 0xFF);
}

static void mf4(nvc *n, u32 m, float a, float b, float c, float d)
{
    nvc_mf(n, OBJ, m, a);
    nvc_mf(n, OBJ, m + 4, b);
    nvc_mf(n, OBJ, m + 8, c);
    nvc_mf(n, OBJ, m + 12, d);
}

static void mf3(nvc *n, u32 m, float a, float b, float c)
{
    nvc_mf(n, OBJ, m, a);
    nvc_mf(n, OBJ, m + 4, b);
    nvc_mf(n, OBJ, m + 8, c);
}

static void identity(nvc *n, u32 m, unsigned rows)
{
    unsigned r;
    for (r = 0; r < rows; r++)
        mf4(n, m + 16 * r, r == 0, r == 1, r == 2, r == 3);
}

typedef struct celsius {
    u32 cls;
    u32 zeta;   /* zeta offset, 0 without one */
    u32 zpitch;
    int z24;
} celsius;

/* Binds the Celsius object and writes every state the cases depend on: target, window clip, raster state off,
   untextured combiners (Mesa's words), identity transforms with the -2048 window bias, no lights, no arrays. A 16-bit
   target gets Z16, a 32-bit one Z24S8 (on NV15 the zeta follows the color format). */
static int celsius_setup(nvc *n, celsius *c, u32 cls, nvc_target *t, int zeta, u32 zclear)
{
    u32 h = nvc_object_get(n, cls, 0), m, i;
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
static void draw_flat(nvc *n, const float *v, float z, u32 argb)
{
    unsigned i;
    nvc_m(n, OBJ, 0xDFC, 5);
    for (i = 0; i < 3; i++) {
        nvc_m(n, OBJ, 0xC6C, rgba(argb));
        mf3(n, 0xC00, v[2 * i], v[2 * i + 1], z);
    }
    nvc_m(n, OBJ, 0xDFC, 0);
}

static u32 keep_raw(u32 d, const nvc_target *t, const void *ctx)
{
    (void) t;
    (void) ctx;
    return d;
}

static u32 const_color(u32 d, const nvc_target *t, const void *ctx)
{
    (void) d;
    return nvc_encode(t->fmt, *(const u32 *) ctx);
}

static int celsius_begin(nvc *n, celsius *c, nvc_target *t, u32 fmt, int zeta, u32 zclear)
{
    nvc_target_init(n, t, fmt, 32, 32, 0);
    nvc_target_pattern(n, t);
    if (celsius_setup(n, c, celsius_class(n), t, zeta, zclear)) {
        nvc_case_skip(n, "class refused");
        return -1;
    }
    return 0;
}

static void c_flat(nvc *n, u32 fmt)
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
static void light_common(nvc *n)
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

static void draw_lit(nvc *n, const float *v)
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

static void c_lit(nvc *n)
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
static u32 texture_2x2(nvc *n)
{
    static const u32 words[2] = { 0x001FF800u, 0xFFFF07E0u };
    u32              off      = nvc_vram_alloc(n, 256, 256);
    nvc_vram_write(n, off, words, sizeof(words));
    return off;
}

static void textured_combiner(nvc *n)
{
    nvc_m(n, OBJ, 0x268, 0x08010000u);
    nvc_m(n, OBJ, 0x270, 0xFFFFFFFFu);
    nvc_m(n, OBJ, 0x280, 0x000000C0u);
    nvc_m(n, OBJ, 0x284, 0x10000000u);
    nvc_m(n, OBJ, 0x288, 0x0000000Cu);
    nvc_m(n, OBJ, 0x28C, 0x00001800u);
}

static void unit0(nvc *n, u32 offset, u32 format)
{
    nvc_m(n, OBJ, 0x218, offset);
    nvc_m(n, OBJ, 0x220, format);
    nvc_m(n, OBJ, 0x228, 0x40000000u);
    nvc_m(n, OBJ, 0x248, 0x11000000u);
}

static void draw_textured(nvc *n, const float *v, float s, float tc)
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

static void c_textured(nvc *n, int from_sys)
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

static void c_multitexture(nvc *n)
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
static void c_depth(nvc *n, u32 fmt)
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
    u32   eq, sf, df, src, constant;
} blend_ctx;

static u32 factor(u32 code, u32 s, u32 d, u32 k, unsigned sh)
{
    u32 sa = s >> 24, da = d >> 24, ka = k >> 24, sc = (s >> sh) & 0xFF, dc = (d >> sh) & 0xFF, kc = (k >> sh) & 0xFF;
    switch (code) {
        case 0x0000: return 0;
        case 0x0001: return 255;
        case 0x0300: return sc;
        case 0x0301: return 255 - sc;
        case 0x0302: return sa;
        case 0x0303: return 255 - sa;
        case 0x0304: return da;
        case 0x0305: return 255 - da;
        case 0x0306: return dc;
        case 0x0307: return 255 - dc;
        case 0x8001: return kc;
        case 0x8002: return 255 - kc;
        case 0x8003: return ka;
        default: return 255 - ka;
    }
}

static u32 blended(u32 d_raw, const nvc_target *t, const void *ctx)
{
    const blend_ctx *b = (const blend_ctx *) ctx;
    u32              d = nvc_decode(t->fmt, d_raw), out = 0;
    unsigned         sh;
    for (sh = 0; sh < 32; sh += 8) {
        int s  = (int) ((b->src >> sh) & 0xFF), dc = (int) ((d >> sh) & 0xFF);
        int fs = (int) factor(b->sf, b->src, d, b->constant, sh), fd = (int) factor(b->df, b->src, d, b->constant, sh);
        int ts = (s * fs + 127) / 255, td = (dc * fd + 127) / 255, r;
        switch (b->eq) {
            case 0x8007: r = s < dc ? s : dc; break;
            case 0x8008: r = s > dc ? s : dc; break;
            case 0x800A: r = ts - td; break;
            case 0x800B: r = td - ts; break;
            default: r = ts + td; break;
        }
        r = r < 0 ? 0 : r > 255 ? 255 : r;
        out |= (u32) r << sh;
    }
    return nvc_encode(t->fmt, out);
}

static void c_blend(nvc *n, u32 eq, u32 sf, u32 df, u32 src, u32 constant)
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

static u32 xor_src(u32 d_raw, const nvc_target *t, const void *ctx)
{
    return (d_raw ^ nvc_encode(t->fmt, *(const u32 *) ctx)) & 0x00FFFFFFu;
}

static void c_logic_op(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               src = 0xFF5A3CC3u;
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
static u32 vertex_buffer(nvc *n, const float *v, u32 argb)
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

static void c_array(nvc *n, int form)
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
   row 3Ah) = 1.0, as after nouveau's initialization. */
static void c_weight(nvc *n, float w)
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
static void c_spot(nvc *n, int inside)
{
    static nvc_target t;
    celsius           c;
    u32               color = inside ? 0xFFFF0000u : 0xFF000000u;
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
static void c_specular(nvc *n, int local_viewer)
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
static void c_polygon_mode(nvc *n, u32 mode)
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

/* Texgen: S and T from planes whose D terms are 0.25 and 0.75 select texel (0,1), green. Without texgen the vertex
   coordinates (0.75, 0.25) select texel (1,0), blue. */
static void c_texgen(nvc *n, u32 mode)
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

/* One 4x4 compressed block whose texels are all green. */
static void c_dxt(nvc *n, u32 code)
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
static void c_stencil(nvc *n)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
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

/* ---- legacy triangle classes 54h/55h on surface 53h, and NV10's 94h/95h on 93h ---- */

/* Each pair of triangle classes follows its 3D surface class `s`: D3D5 is s + 1 and D3D6 s + 2. */
static int surf3d(nvc *n, u32 s, nvc_target *t, u32 *zeta, u32 zclear)
{
    u32 h = nvc_object_get(n, s, 0), size = t->pitch * t->h, i, words[64];
    if (!h)
        return -1;
    *zeta = nvc_vram_alloc(n, size, 256);
    for (i = 0; i < 64; i++)
        words[i] = t->bpp == 4 ? zclear : (zclear & 0xFFFF) * 0x10001u;
    for (i = 0; i < size; i += sizeof(words))
        nvc_vram_write(n, *zeta + i, words, size - i < sizeof(words) ? size - i : sizeof(words));
    nvc_use(n, SURF, h);
    nvc_m(n, SURF, 0x184, n->vram.handle);
    nvc_m(n, SURF, 0x188, n->vram.handle);
    nvc_m(n, SURF, 0x300, t->bpp == 4 ? 0x108u : 0x103u);
    nvc_m(n, SURF, 0x304, t->h << 16 | t->w);
    nvc_m(n, SURF, 0x308, t->pitch << 16 | t->pitch);
    nvc_m(n, SURF, 0x30C, t->offset);
    nvc_m(n, SURF, 0x310, *zeta);
    return 0;
}

/* A 2x2 texture whose texels are all `raw` (R5G6B5), in VRAM or system memory. */
static u32 flat_texture(nvc *n, u32 raw, int from_sys)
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

/* COLOR and SPECULAR are B [7:0], G, R, A [31:24]; SPECULAR alpha 255 is no fog. */
static void tlvertex(nvc *n, u32 m, float x, float y, u32 argb, int uv_pairs)
{
    int i;
    nvc_mf(n, OBJ, m, x);
    nvc_mf(n, OBJ, m + 4, y);
    nvc_mf(n, OBJ, m + 8, 0.5f);
    nvc_mf(n, OBJ, m + 12, 1.0f);
    nvc_m(n, OBJ, m + 16, argb);
    nvc_m(n, OBJ, m + 20, 0xFF000000u);
    for (i = 0; i < 2 * uv_pairs; i++)
        nvc_mf(n, OBJ, m + 24 + 4 * (u32) i, 0.5f);
}

static int legacy_phase(const nvc *n)
{
    /* NVIDIA's TNT and TNT2 drivers draw through 54h/55h; none creates them on the GeForce chips. */
    return n->chip >= 0x10;
}

static void l_d3d5(nvc *n, u32 s, int from_sys)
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
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x188, n->sys.size ? n->sys.handle : n->vram.handle);
    nvc_m(n, OBJ, 0x18C, nvc_object_get(n, s, 0));
    nvc_m(n, OBJ, 0x300, 0);
    nvc_m(n, OBJ, 0x304, tex);
    nvc_m(n, OBJ, 0x308, (from_sys ? 2u : 1u) | 0x331115A0u);
    nvc_m(n, OBJ, 0x30C, 0x11000000u);
    nvc_m(n, OBJ, 0x310, 0x120001A2u); /* MODULATE, mask bit MSB, Gouraud, perspective, ONE/ZERO */
    nvc_m(n, OBJ, 0x314, 0x40182800u); /* ALWAYS, origin corner, cull none, fixed Z */
    nvc_m(n, OBJ, 0x318, 0);
    for (i = 0; i < 3; i++)
        tlvertex(n, 0x400 + 0x20 * i, tri_main[2 * i], tri_main[2 * i + 1], green, 1);
    nvc_m(n, OBJ, 0x600, 0x00000210u);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

static void d3d6_state(nvc *n, u32 s, u32 h, u32 tex, u32 control0)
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

static void tlmt_draw(nvc *n, const float *v, u32 argb)
{
    unsigned i;
    for (i = 0; i < 3; i++)
        tlvertex(n, 0x400 + 0x28 * i, v[2 * i], v[2 * i + 1], argb, 2);
    nvc_m(n, OBJ, 0x540, 0x00000210u);
}

static void l_d3d6(nvc *n, u32 s)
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

static void l_d3d6_stencil(nvc *n, u32 s)
{
    static nvc_target t;
    u32               h, zeta, green = 0xFF00FF00u;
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

/* ---- NV3 Direct3D 5 class 48h ---- */

/* Surfaces 5Ah (color) and 5Bh (zeta) take the 58h methods. The texture and the vertices are pure green, so the
   texture function and the fog leave green whatever their reading. */
static void nv3_d3d(nvc *n)
{
    static nvc_target t;
    u32               h, hc, hz, zeta, tex, green = 0xFF00FF00u, words[8], i;
    nvc_case_begin(n, "48-flat");
    nvc_target_init(n, &t, NVC_S_X1R5G5B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    for (i = 0; i < 8; i++)
        words[i] = 0x03E003E0u;
    tex = nvc_vram_alloc(n, sizeof(words), 256);
    nvc_vram_write(n, tex, words, sizeof(words));
    zeta = nvc_vram_alloc(n, t.pitch * t.h, 256);
    h    = nvc_object_get(n, 0x48, 0);
    hc   = nvc_object_get(n, 0x5A, 0);
    if (!h || !hc) {
        nvc_case_skip(n, "class refused");
        return;
    }
    /* NV4's RMs after 3.68 give one of 5Ah and 5Bh per channel. The case neither tests nor writes Z, so it then
       draws without a zeta surface. */
    hz = nvc_object_try(n, 0x5B, 0);
    if (!hz)
        t.note = "no zeta surface: the RM gives one of 5Ah and 5Bh per channel";
    nvc_use(n, SURF, hc);
    nvc_m(n, SURF, 0x300, 0x01000000u);
    nvc_m(n, SURF, 0x308, t.pitch);
    nvc_m(n, SURF, 0x30C, t.offset);
    if (hz) {
        nvc_use(n, CTX, hz);
        nvc_m(n, CTX, 0x300, 0x01010001u);
        nvc_m(n, CTX, 0x308, t.pitch);
        nvc_m(n, CTX, 0x30C, zeta);
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x18C, hc);
    if (hz)
        nvc_m(n, OBJ, 0x190, hz);
    nvc_m(n, OBJ, 0x304, tex);
    nvc_m(n, OBJ, 0x308, 1u << 20 | 2u << 24 | 2u << 28); /* X1R5G5B5, 4x4 */
    nvc_m(n, OBJ, 0x30C, 0);
    nvc_m(n, OBJ, 0x310, 0x0000FF00u);
    nvc_m(n, OBJ, 0x314, 0x440811F0u); /* clamp, normal source, no cull, Z ALWAYS no write, color always */
    nvc_m(n, OBJ, 0x318, 0x800);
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

/* ---- suites ---- */

static int has_celsius(const nvc *n)
{
    return n->chip >= 0x10;
}

static void s_celsius(nvc *n, int phase)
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
    c_texgen(n, 0x2400);
    c_texgen(n, 0x2401);
    c_dxt(n, 0x0C);
    c_dxt(n, 0x0E);
    c_dxt(n, 0x0F);
    c_stencil(n);
    c_logic_op(n);
}

/* The other Celsius class number: 56h on NV15 draws the projected triangle; 96h on NV10 is the RM's verdict only. */
static void s_celsius_other(nvc *n, int phase)
{
    static nvc_target t;
    celsius           c;
    u32               green = 0xFF00FF00u;
    if (!has_celsius(n) || phase != 1)
        return;
    if (n->chip < 0x15) {
        nvc_case_begin(n, "96-on-nv10");
        nvc_object_get(n, 0x96, 0);
        nvc_case_end(n, 0);
        return;
    }
    nvc_case_begin(n, "56-flat");
    nvc_target_init(n, &t, NVC_S_R5G6B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    if (celsius_setup(n, &c, 0x56, &t, 0, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    draw_flat(n, tri_main, 0.0f, green);
    nvc_sync(n, OBJ, "draw");
    ref_inside(&t, tri_main, const_color, &green);
    nvc_case_end(n, &t);
}

static void legacy_pair(nvc *n, u32 s, int phase)
{
    l_d3d5(n, s, 0);
    l_d3d6(n, s);
    if (phase == 0)
        return;
    l_d3d5(n, s, 1);
    l_d3d6_stencil(n, s);
}

static void s_legacy(nvc *n, int phase)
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

static void s_legacy_rest(nvc *n, int phase)
{
    /* DMA textures and 55h stencil, which the emulator lists as limits, run after everything a driver sends. */
    if (n->chip < 4 || n->chip >= 0x10 || phase != 1)
        return;
    l_d3d5(n, 0x53, 1);
    l_d3d6_stencil(n, 0x53);
}

static void s_nv3_d3d(nvc *n, int phase)
{
    if (phase != (n->chip == 3 ? 0 : 1))
        return;
    nv3_d3d(n);
}

const nvc_suite nvc_suites_3d[] = {
    /* 56h has no method that turns off the logic op that 96-logic-xor leaves on, so it draws first. */
    { "celsius-other", s_celsius_other },
    { "celsius", s_celsius },
    { "legacy", s_legacy },
    { "legacy-rest", s_legacy_rest },
    { "48", s_nv3_d3d },
    { 0, 0 }
};
