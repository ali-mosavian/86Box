/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The CPU model of tdglide: what the Voodoo pixel pipeline makes of a case, pixel by pixel, from the buffers as they
   were before it. Stage by stage as 3dfx's SST-1 specification r1.61 draws them (5.15 fbzColorPath, 5.17 fogMode,
   5.18 alphaMode, 5.19 fbzMode, 5.50 textureMode, 5.51 tLOD), with the Glide 2.4 reference manual for what each
   Glide value selects. Where the specifications leave a detail open the model says so: a pixel it cannot be sure of
   is left out of the comparison, and rounding it cannot pin down gives the pixel slack. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "tdglide.h"

/* ---- conventions ---- */

#define CONV_SAMPLE_HALF   1
#define CONV_BILINEAR_HALF 2
#define CONV_LOD_ROUND     4

void
tdg_conv_get(int index, tdg_conv *conv)
{
    conv->sample_half   = !!(index & CONV_SAMPLE_HALF);
    conv->bilinear_half = !!(index & CONV_BILINEAR_HALF);
    conv->lod_round     = !!(index & CONV_LOD_ROUND);
}

/* ---- small helpers ---- */

typedef struct rgba {
    int r, g, b, a;
} rgba;

static int
clamp255(int x)
{
    return x < 0 ? 0 : (x > 255 ? 255 : x);
}

static rgba
from_argb(u32 c)
{
    rgba o;

    o.a = TDG_A(c);
    o.r = TDG_R(c);
    o.g = TDG_G(c);
    o.b = TDG_B(c);
    return o;
}

/* A destination pixel widened to 8 bits a channel by repeating its top bits. */
static rgba
from_565(u16 p)
{
    rgba o;

    o.r = ((p >> 8) & 0xf8) | (p >> 13);
    o.g = ((p >> 3) & 0xfc) | ((p >> 9) & 3);
    o.b = ((p << 3) & 0xf8) | ((p >> 2) & 7);
    o.a = 0xff;
    return o;
}

static u32
argb_of_565(u16 p)
{
    rgba c = from_565(p);

    return TDG_ARGB(c.a, c.r, c.g, c.b);
}

static u16
to_565(rgba c)
{
    return (u16) (((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
}

/* The hardware's scale: an 8-bit factor f applied as (f + 1) / 256 (SST-1 5.15, the combine units' multiplier).
   Exact for f = 255 and, on values 0 to 255, for f = 0. */
static int
scale(int v, int f, int *inexact)
{
    if (!(f == 255 || (f == 0 && v >= 0 && v < 256)))
        *inexact = 1;
    return (v * (f + 1)) >> 8;
}

static int
compare(int func, int a, int b)
{
    switch (func) {
        case GR_CMP_NEVER:
            return 0;
        case GR_CMP_LESS:
            return a < b;
        case GR_CMP_EQUAL:
            return a == b;
        case GR_CMP_LEQUAL:
            return a <= b;
        case GR_CMP_GREATER:
            return a > b;
        case GR_CMP_NOTEQUAL:
            return a != b;
        case GR_CMP_GEQUAL:
            return a >= b;
        default:
            return 1;
    }
}

/* ---- W ---- */

u16
tdg_wfloat(float oow)
{
    /* SST-1 5.19, the depth pipeline: the W iterator is 16.32 fixed point; the depth is the inverse of a float with a
       4-bit exponent (leading zeros of bits 31:16) and a 12-bit mantissa (the bits below the leading one). With bits
       31:16 all zero the diagram gives exponent Fh and mantissa 1 (MAME's 0xffff is the farthest instead). */
    double w = (double) oow * 4294967296.0;
    u32    hi, lo;
    int    exp;

    if (w >= 4294967296.0)
        return 0;
    if (w < 65536.0)
        return 0xf001;
    lo = (u32) w;
    hi = lo >> 16;
    for (exp = 0; !(hi & 0x8000UL); exp++)
        hi <<= 1;
    {
        u32 mant = (~lo >> (19 - exp)) & 0xfffUL;
        u32 d    = ((u32) exp << 12) + mant + 1;

        return (u16) (d > 0xffff ? 0xffff : d);
    }
}

/* ---- fog ---- */

void
tdg_fog_table(int which, u8 table[64])
{
    int i;

    for (i = 0; i < 64; i++)
        switch (which) {
            case 0:
                table[i] = (u8) (i * 4); /* a ramp: every entry and its blend to the next differ */
                break;
            case 1:
                table[i] = 0x80; /* flat: the fog alpha does not depend on W */
                break;
            default:
                table[i] = (u8) ((i & 1) ? 255 - i * 3 : i * 3); /* alternating, large deltas both ways */
                break;
        }
}

/* ---- geometry ---- */

/* A triangle's corners in the cell, top down, and its signed area. */
typedef struct outline {
    float x[3], y[3];
    float area;
} outline;

/* The vertex registers hold a corner to 1/16 pixel (12.4); whether a float becomes one by truncating or by rounding
   the specifications leave open, so a triangle has an outline on that grid each way. */
#define SNAPS 2

typedef struct tri {
    const tdg_vertex *v[3];
    outline           at;             /* where the vertices are */
    outline           snapped[SNAPS]; /* on the 1/16 pixel grid: truncated, rounded */
    tdg_stw           stw[3][2];      /* what each unit iterates from each vertex */
    float             shift_x, shift_y; /* how far the chip's parameters lie along the vertices' plane */
} tri;

static void
outline_area(outline *o)
{
    o->area = (o->x[1] - o->x[0]) * (o->y[2] - o->y[0]) - (o->x[2] - o->x[0]) * (o->y[1] - o->y[0]);
}

/* A coordinate on the 1/16 pixel grid, truncated (snap 0) or rounded (snap 1); the cell's coordinates are the
   screen's less a whole number of pixels, so either way they land as the screen's do. */
static float
grid(float v, int snap)
{
    return (float) floor(v * 16.0f + (snap ? 0.5f : 0.0f)) / 16.0f;
}

tdg_stw
tdg_tmuvtx(const tdg_vertex *v, int unit)
{
    tdg_stw c;

    c.oow = v->oow * (1.0f + v->unit[unit].w);
    c.sow = (v->s + v->unit[unit].s) * c.oow;
    c.tow = (v->t + v->unit[unit].t) * c.oow;
    return c;
}

/* Whether a combine takes the unit's texel: by its function, or by its factor (each Glide 2's grTexCombine). */
static int
takes_local(const tdg_combine *c)
{
    const int factor = c->factor & 7;

    return (c->func != GR_COMBINE_FUNCTION_ZERO && c->func != GR_COMBINE_FUNCTION_SCALE_OTHER)
        || factor == GR_COMBINE_FACTOR_LOCAL || factor == GR_COMBINE_FACTOR_LOCAL_ALPHA;
}

/* Whether Glide 2 counts a unit active, and reads its coordinates: its texel is taken. */
static int
unit_active(const tdg_tmu *u)
{
    return u->on && (takes_local(&u->rgb) || takes_local(&u->alpha));
}

/* What a unit iterates from a vertex, as each Glide 2 sends GrVertex to the units (its parameter list, from the active
   units and grHints(GR_HINT_STWHINT); the Glide guide, grHints). W: the vertex's to every unit, then an active TMU0's
   own with W_DIFF_TMU0 to every texture unit, then TMU1's own to it with W_DIFF_TMU1. S/W and T/W: the first active
   unit's to it and every unit after, then TMU1's own to it with ST_DIFF_TMU1. An idle unit's do not show. */
static tdg_stw
unit_stw(const tdg_state *s, const tdg_vertex *v, int unit)
{
    const int     active0 = unit_active(&s->tmu[0]);
    const tdg_stw own0 = tdg_tmuvtx(v, 0), own1 = tdg_tmuvtx(v, 1);
    tdg_stw       c    = own0;

    c.oow = active0 && (s->stw_hint & GR_STWHINT_W_DIFF_TMU0) ? own0.oow : v->oow;
    if (unit == 0)
        return c;
    if (s->stw_hint & GR_STWHINT_W_DIFF_TMU1)
        c.oow = own1.oow;
    if (!active0 || (s->stw_hint & GR_STWHINT_ST_DIFF_TMU1))
        c.sow = own1.sow, c.tow = own1.tow;
    return c;
}

/* Glide sends the start values at vertex A and the gradients of the plane through the vertices as given; the chip
   takes those values to lie at A's 12.4 register position (truncated, as MAME converts the fvertex registers) and
   corrects them from there to the pixel centres (fbzColorPath bit 26). A pixel's parameters are the plane's at the
   sample moved by what the cut took off A. A is the topmost vertex by the y the chip gets, before the origin flip,
   the last of a tie: Glide 2's sort (decompiled) and the setup unit's. The Glide guide (ch. 14) has applications
   snap vertices to the grid, which makes the move nothing. */
static void
start_vertex_shift(tri *t, int lower)
{
    int a = 0, i;

    for (i = 1; i < 3; i++)
        if (t->v[i]->y <= t->v[a]->y)
            a = i;
    t->shift_x = t->v[a]->x - grid(t->v[a]->x, 0);
    t->shift_y = t->v[a]->y - grid(t->v[a]->y, 0);
    if (lower)
        t->shift_y = -t->shift_y;
}

static void
tri_make(tri *t, const tdg_case *c, const tdg_vertex *a, const tdg_vertex *b, const tdg_vertex *d)
{
    int i;

    t->v[0] = a;
    t->v[1] = b;
    t->v[2] = d;
    for (i = 0; i < 3; i++) {
        const int lower = c->st.origin == GR_ORIGIN_LOWER_LEFT;
        int       s;

        t->at.x[i] = t->v[i]->x;
        t->at.y[i] = lower ? (float) TDG_H - t->v[i]->y : t->v[i]->y;
        for (s = 0; s < SNAPS; s++) {
            t->snapped[s].x[i] = grid(t->v[i]->x, s);
            t->snapped[s].y[i] = lower ? (float) TDG_H - grid(t->v[i]->y, s) : grid(t->v[i]->y, s);
        }
    }
    outline_area(&t->at);
    for (i = 0; i < SNAPS; i++)
        outline_area(&t->snapped[i]);
    start_vertex_shift(t, c->st.origin == GR_ORIGIN_LOWER_LEFT);
    for (i = 0; i < 3; i++) {
        t->stw[i][0] = unit_stw(&c->st, t->v[i], 0);
        t->stw[i][1] = unit_stw(&c->st, t->v[i], 1);
    }
}

/* Barycentric weights of (x, y); returns whether the point is inside (edges excluded). */
static int
outline_weights(const outline *o, float x, float y, float w[3])
{
    int i;

    if (o->area == 0.0f)
        return 0;
    for (i = 0; i < 3; i++) {
        int j = (i + 1) % 3, k = (i + 2) % 3;

        w[i] = ((o->x[j] - x) * (o->y[k] - y) - (o->x[k] - x) * (o->y[j] - y)) / o->area;
    }
    return w[0] > 0.0f && w[1] > 0.0f && w[2] > 0.0f;
}

static int
tri_weights(const tri *t, float x, float y, float w[3])
{
    return outline_weights(&t->at, x, y, w);
}

/* Whether the sample is inside the outline: 1 yes, 0 no, -1 it sits on an edge, where the fill rule decides. The
   sample is nudged both ways along a direction no test edge runs along. */
static int
outline_covers(const outline *o, float x, float y)
{
    float w[3];
    int   a = outline_weights(o, x + 0.001f, y + 0.00037f, w);
    int   b = outline_weights(o, x - 0.001f, y - 0.00037f, w);

    return a == b ? a : -1;
}

/* Whether the triangle covers the sample: 1 yes, 0 no, -1 open: on an edge, or where the snap to the vertex
   registers' grid moves an edge across it. */
static int
tri_covers(const tri *t, float x, float y)
{
    const int a = outline_covers(&t->at, x, y);
    int       s;

    for (s = 0; s < SNAPS; s++)
        if (outline_covers(&t->snapped[s], x, y) != a)
            return -1;
    return a;
}

/* How far, in pixels, the sample is from the triangle's edges (negative outside). */
static float
tri_edge_distance(const tri *t, float x, float y)
{
    float best = 1e9f;
    int   i;

    for (i = 0; i < 3; i++) {
        int   j  = (i + 1) % 3;
        float ex = t->at.x[j] - t->at.x[i], ey = t->at.y[j] - t->at.y[i];
        float len = (float) sqrt(ex * ex + ey * ey);
        float d;

        if (len == 0.0f)
            continue;
        d = ((x - t->at.x[i]) * ey - (y - t->at.y[i]) * ex) / len;
        if (t->at.area < 0.0f)
            d = -d;
        d = -d;
        if (d < best)
            best = d;
    }
    return best;
}

/* ---- the fragment ---- */

/* A unit's texture coordinates at the sample, and in texture space per pixel, for the LOD. */
typedef struct frag_tex {
    float s, t;
    float dsdx, dtdx, dsdy, dtdy;
} frag_tex;

typedef struct frag {
    float    r, g, b, a, z, oow; /* iterated, at the sample */
    frag_tex tex[2];             /* each unit's */
    int      varies;             /* the iterated colour or alpha differ across the primitive */
    int      zvaries;            /* the depth (Z or W) does */
    int      cpu;                /* written through the LFB: no reference says which other input the combine takes;
                                    the iterated one (Glide's "as if from the iterators") or the colour written
                                    whatever is selected (86Box's note from hardware) */
    int x;                       /* the pixel in the buffer, where the dithers read */
    int y;                       /* its row, from the top */
} frag;

/* A field at the weights w, as the iterators form it: the first vertex's value plus the steps to the others, so a
   field the vertices share comes out exact. */
static float
lerp3(const float w[3], float a, float b, float c)
{
    return a + w[1] * (b - a) + w[2] * (c - a);
}

static void
interpolate(const tri *t, const float w[3], frag *f)
{
    const tdg_vertex *a = t->v[0], *b = t->v[1], *c = t->v[2];
    int               u;

    f->r   = lerp3(w, a->r, b->r, c->r);
    f->g   = lerp3(w, a->g, b->g, c->g);
    f->b   = lerp3(w, a->b, b->b, c->b);
    f->a   = lerp3(w, a->a, b->a, c->a);
    f->z   = lerp3(w, a->z, b->z, c->z);
    f->oow = lerp3(w, a->oow, b->oow, c->oow);
    for (u = 0; u < 2; u++) {
        const tdg_stw *p   = t->stw[0] + u, *q = t->stw[1] + u, *r = t->stw[2] + u;
        const float    oow = lerp3(w, p->oow, q->oow, r->oow);

        f->tex[u].s = oow != 0.0f ? lerp3(w, p->sow, q->sow, r->sow) / oow : 0.0f;
        f->tex[u].t = oow != 0.0f ? lerp3(w, p->tow, q->tow, r->tow) / oow : 0.0f;
    }
}

static void
fragment_at(const tri *t, float x, float y, frag *f)
{
    float w[3];
    frag  fx, fy;

    x += t->shift_x;
    y += t->shift_y;
    tri_weights(t, x, y, w);
    interpolate(t, w, f);
    tri_weights(t, x + 1.0f, y, w);
    interpolate(t, w, &fx);
    tri_weights(t, x, y + 1.0f, w);
    interpolate(t, w, &fy);
    {
        int i;

        for (i = 0; i < 2; i++) {
            frag_tex *e = &f->tex[i];

            e->dsdx = fx.tex[i].s - e->s;
            e->dtdx = fx.tex[i].t - e->t;
            e->dsdy = fy.tex[i].s - e->s;
            e->dtdy = fy.tex[i].t - e->t;
        }

        f->varies = f->zvaries = 0;
        for (i = 1; i < 3; i++) {
            if (t->v[i]->r != t->v[0]->r || t->v[i]->g != t->v[0]->g || t->v[i]->b != t->v[0]->b
                || t->v[i]->a != t->v[0]->a)
                f->varies = 1;
            if (t->v[i]->z != t->v[0]->z || t->v[i]->oow != t->v[0]->oow)
                f->zvaries = 1;
        }
    }
}

/* ---- textures ---- */

/* What the pixel's state of knowledge is. Where the sampling or the specifications leave a reading open between two
   (a texel edge, a test within a step of flipping, a LOD between formulas), the run takes the one its choice bits
   give, in the order it meets them; the pixel is run once per choice (MAX_OPEN at most), and what the choices change
   is unsure. */
typedef struct know {
    int      unsure;  /* more open readings than the runs try */
    int      inexact; /* rounding the specifications leave open touched the colour */
    unsigned choice;
    int      open;    /* open readings met */
} know;

#define MAX_OPEN 6

/* The next open reading: 0 for the first of the two, 1 for the other. */
static int
either(know *k)
{
    int bit = k->open < MAX_OPEN ? (int) ((k->choice >> k->open) & 1) : 0;

    if (k->open >= MAX_OPEN)
        k->unsure = 1;
    k->open++;
    return bit;
}

/* A test whose input the model knows only to within one: open when a step either way changes the outcome. */
static int
compare_fuzzy(int func, int a, int b, int fuzzy, know *k)
{
    int r = compare(func, a, b);

    if (fuzzy && (compare(func, a - 1, b) != r || compare(func, a + 1, b) != r))
        return either(k) ? !r : r;
    return r;
}

static float
log2f_(float x)
{
    return (float) (log(x) / log(2.0));
}

/* The LOD (absolute: 0 is 256 texels) of the fragment by both readings of the hardware's formula, the largest
   component of the gradients and the larger gradient's length; open when they part. */
static float
fragment_lod(const frag_tex *f, know *k)
{
    float ax = (float) fabs(f->dsdx) > (float) fabs(f->dtdx) ? (float) fabs(f->dsdx) : (float) fabs(f->dtdx);
    float ay = (float) fabs(f->dsdy) > (float) fabs(f->dtdy) ? (float) fabs(f->dsdy) : (float) fabs(f->dtdy);
    float lx = f->dsdx * f->dsdx + f->dtdx * f->dtdx;
    float ly = f->dsdy * f->dsdy + f->dtdy * f->dtdy;
    float m  = ax > ay ? ax : ay;
    float l  = (float) sqrt(lx > ly ? lx : ly);
    float a, b;

    if (m <= 0.0f)
        return -8.0f;
    a = log2f_(m);
    b = log2f_(l);
    if (fabs(a - b) > 0.01 && either(k))
        return b;
    return a;
}

static u32
fetch(const tdg_board *board, int unit, const tdg_tmu *u, int lod, int x, int y, know *k)
{
    int w, h;
    u32 bits;

    tdg_level_dims(lod, u->aspect, &w, &h);
    if (u->clamp_s == GR_TEXTURECLAMP_CLAMP)
        x = x < 0 ? 0 : (x >= w ? w - 1 : x);
    else
        x &= w - 1;
    if (u->clamp_t == GR_TEXTURECLAMP_CLAMP)
        y = y < 0 ? 0 : (y >= h ? h - 1 : y);
    else
        y &= h - 1;
    if (!tdg_texmem_texel(board, unit, u, lod, x, y, &bits)) {
        k->unsure = 1; /* memory holds what the model does not know */
        bits      = 0;
    }
    return tdg_expand(u, bits);
}

static int
lerp8(int a, int b, int f16, int *inexact)
{
    /* f16: weight of b in sixteenths */
    int v = a * (16 - f16) + b * f16;

    if (v % 16)
        *inexact = 1;
    return v / 16;
}

/* How near a step of the texel grid (a texel's edge, or a sixteenth for the bilinear weights), in texels of the level
   sampled, the exact coordinate may lie and the hardware's fall on either side: its 14.18 iterators, Glide's float
   setup and a reciprocal of W good to about 1/65536 of the coordinate. */
#define ST_EDGE 0.004

/* A coordinate in 1/steps of a texel as the hardware takes it, truncated (the texel whose centre is nearest: Glide
   Programming Guide, chapter 9; MAME), either side of a step it lies on. */
static int
truncated(float v, int steps, know *k)
{
    double c = (double) v * steps, n = floor(c + 0.5);

    if (fabs(c - n) < ST_EDGE * steps)
        return (int) n - either(k);
    return (int) floor(c);
}

static rgba
sample(const tdg_board *board, int unit, const tdg_tmu *u, int lod, float s, float t, int bilinear,
       const tdg_conv *conv, know *k)
{
    float scale_st = (float) (1 << lod);
    float x = s / scale_st, y = t / scale_st;
    rgba  out;

    if (!bilinear) {
        out = from_argb(fetch(board, unit, u, lod, truncated(x, 1, k), truncated(y, 1, k), k));
    } else {
        /* sixteenths: the texel above the weight's four bits */
        int  sx = truncated(conv->bilinear_half ? x - 0.5f : x, 16, k), sy = truncated(conv->bilinear_half ? y - 0.5f : y, 16, k);
        int  x0 = (int) floor(sx / 16.0), y0 = (int) floor(sy / 16.0);
        int  ix = sx - 16 * x0, iy = sy - 16 * y0;
        rgba c00, c10, c01, c11, top, bot;

        c00   = from_argb(fetch(board, unit, u, lod, x0, y0, k));
        c10   = from_argb(fetch(board, unit, u, lod, x0 + 1, y0, k));
        c01   = from_argb(fetch(board, unit, u, lod, x0, y0 + 1, k));
        c11   = from_argb(fetch(board, unit, u, lod, x0 + 1, y0 + 1, k));
        top.r = lerp8(c00.r, c10.r, ix, &k->inexact);
        top.g = lerp8(c00.g, c10.g, ix, &k->inexact);
        top.b = lerp8(c00.b, c10.b, ix, &k->inexact);
        top.a = lerp8(c00.a, c10.a, ix, &k->inexact);
        bot.r = lerp8(c01.r, c11.r, ix, &k->inexact);
        bot.g = lerp8(c01.g, c11.g, ix, &k->inexact);
        bot.b = lerp8(c01.b, c11.b, ix, &k->inexact);
        bot.a = lerp8(c01.a, c11.a, ix, &k->inexact);
        out.r = lerp8(top.r, bot.r, iy, &k->inexact);
        out.g = lerp8(top.g, bot.g, iy, &k->inexact);
        out.b = lerp8(top.b, bot.b, iy, &k->inexact);
        out.a = lerp8(top.a, bot.a, iy, &k->inexact);
    }
    return out;
}

/* ---- the combine units (SST-1 5.15 and 5.50: the same unit in the colour path and in each TMU) ---- */

typedef struct operands {
    rgba local, other;
    int  alocal;     /* the alpha unit's local, which the colour unit's LOCAL_ALPHA factor and functions use */
    int  tex_alpha;  /* factor 4: TEXTURE_ALPHA in the colour path, DETAIL_FACTOR in a texture unit */
    int  lod_frac;   /* LOD_FRACTION, 0-255 */
} operands;

/* One channel. func and factor are Glide's; v the other channel, l the local one. */
static int
combine1(int func, int factor, int v, int l, int alocal, int m_local, int m_other_a, int m_local_a, int m_tex_a,
         int m_lod, int invert, int *inexact)
{
    int zero_other = 0, sub_local = 0, add = 0; /* add: 1 local, 2 local alpha */
    int m, x;

    switch (func) {
        case GR_COMBINE_FUNCTION_ZERO:
            zero_other = 1;
            break;
        case GR_COMBINE_FUNCTION_LOCAL:
            zero_other = 1;
            add        = 1;
            break;
        case GR_COMBINE_FUNCTION_LOCAL_ALPHA:
            zero_other = 1;
            add        = 2;
            break;
        case GR_COMBINE_FUNCTION_SCALE_OTHER:
            break;
        case GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL:
            add = 1;
            break;
        case GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL_ALPHA:
            add = 2;
            break;
        case GR_COMBINE_FUNCTION_SCALE_OTHER_MINUS_LOCAL:
            sub_local = 1;
            break;
        case GR_COMBINE_FUNCTION_SCALE_OTHER_MINUS_LOCAL_ADD_LOCAL:
            sub_local = 1;
            add       = 1;
            break;
        case GR_COMBINE_FUNCTION_SCALE_OTHER_MINUS_LOCAL_ADD_LOCAL_ALPHA:
            sub_local = 1;
            add       = 2;
            break;
        case GR_COMBINE_FUNCTION_SCALE_MINUS_LOCAL_ADD_LOCAL:
            zero_other = 1;
            sub_local  = 1;
            add        = 1;
            break;
        default: /* GR_COMBINE_FUNCTION_SCALE_MINUS_LOCAL_ADD_LOCAL_ALPHA */
            zero_other = 1;
            sub_local  = 1;
            add        = 2;
            break;
    }
    switch (factor & 7) {
        case GR_COMBINE_FACTOR_LOCAL:
            m = m_local;
            break;
        case GR_COMBINE_FACTOR_OTHER_ALPHA:
            m = m_other_a;
            break;
        case GR_COMBINE_FACTOR_LOCAL_ALPHA:
            m = m_local_a;
            break;
        case GR_COMBINE_FACTOR_TEXTURE_ALPHA:
            m = m_tex_a;
            break;
        case GR_COMBINE_FACTOR_LOD_FRACTION:
            m = m_lod;
            break;
        default:
            m = 0;
            break;
    }
    if (factor & 8)
        m = 255 - m; /* ONE_MINUS_x, and ONE as the inverse of zero */
    x = zero_other ? 0 : v;
    if (sub_local)
        x -= l;
    if (!(func == GR_COMBINE_FUNCTION_ZERO || func == GR_COMBINE_FUNCTION_LOCAL || func == GR_COMBINE_FUNCTION_LOCAL_ALPHA))
        x = scale(x, m, inexact);
    else
        x = 0;
    if (add == 1)
        x += l;
    else if (add == 2)
        x += alocal;
    x = clamp255(x);
    return invert ? x ^ 0xff : x;
}

static rgba
combine(const tdg_combine *rgb, const tdg_combine *alpha, const operands *o, int *inexact)
{
    rgba out;

    out.r = combine1(rgb->func, rgb->factor, o->other.r, o->local.r, o->alocal, o->local.r, o->other.a, o->alocal,
                     o->tex_alpha, o->lod_frac, rgb->invert, inexact);
    out.g = combine1(rgb->func, rgb->factor, o->other.g, o->local.g, o->alocal, o->local.g, o->other.a, o->alocal,
                     o->tex_alpha, o->lod_frac, rgb->invert, inexact);
    out.b = combine1(rgb->func, rgb->factor, o->other.b, o->local.b, o->alocal, o->local.b, o->other.a, o->alocal,
                     o->tex_alpha, o->lod_frac, rgb->invert, inexact);
    out.a = combine1(alpha->func, alpha->factor, o->other.a, o->alocal, o->alocal, o->alocal, o->other.a, o->alocal,
                     o->tex_alpha, o->lod_frac, alpha->invert, inexact);
    return out;
}

/* tDetail (5.52): (detail_bias - LOD) << detail_scale, held at detail_max, LOD being the calculated one, before
   grTexLodBiasValue's bias (grTexDetailControl) and the clamp tLOD takes after it. Glide's float detail_max becomes
   an 8-bit field by a scale the manual does not give (255 or 256), which makes the pixel inexact; a LOD between levels
   leaves open whether the LOD's fraction takes part (MAME keeps it), and the LOD dither whether it counts. */
static int
detail_factor(const tdg_tmu *u, float lod, know *k)
{
    int max255 = (int) (u->detail_max * 255.0f), max256 = (int) (u->detail_max * 256.0f);
    int f;

    if (max256 > 255)
        max256 = 255;
    if (max255 != max256)
        k->inexact = 1;
    if (fabs(lod - floor(lod + 0.5)) > 0.01 && either(k))
        f = (int) floor(((float) u->detail_bias - lod) * (float) (1 << u->detail_scale));
    else
        f = (u->detail_bias - (int) floor(lod + 0.5)) << u->detail_scale;
    if (f < 0)
        f = 0;
    return f > max255 ? max255 : f;
}

/* Whether grTexMipMapMode set textureMode bit 4, the LOD dither: for GR_MIPMAP_NEAREST_DITHER under
   GR_HINT_ALLOW_MIPMAP_DITHER; Voodoo2's and Voodoo3's Glide clear it again for trilinear (each decompile). */
static int
lod_dithered(const tdg_board *board, const tdg_state *s, const tdg_tmu *u)
{
    return u->mipmap == GR_MIPMAP_NEAREST_DITHER && s->mip_dither_hint && !(u->lod_blend && board->glide != TDG_GLIDE_SST1);
}

/* What the LOD dither adds at the pixel, before the clamp: a quarter level for each step of the top two bits of the
   4x4 ordered dither, the colour dither's, 3/8 on average (SST-1 spec, textureMode; the pattern MAME's). */
static float
lod_dither(int x, int y)
{
    static const u8 matrix[4][4] = {
        { 0,  8,  2,  10 },
        { 12, 4,  14, 6  },
        { 3,  11, 1,  9  },
        { 15, 7,  13, 5  }
    };

    return (float) (matrix[y & 3][x & 3] >> 2) * 0.25f;
}

/* The LOD bias grTexLodBiasValue writes to tLOD (4.2, signed, 6 bits): (bias + 1/8) * 4 truncated toward zero, so a
   negative bias lands a quarter nearer zero, -1.0 at -0.75 (each Glide 2 decompile). */
static float
glide_lod_bias(float bias)
{
    int field = (int) ((bias + 0.125) * 4.0) & 0x3f;

    return (float) (field >= 0x20 ? field - 0x40 : field) / 4.0f;
}

/* Whether a LOD sits where the level choice turns, a whole level or, rounding to the nearest level, half way: there
   the bias and the LOD dither, exact quarter levels, move a calculated LOD whose fraction the hardware only
   approximates (it is exact on a whole level alone), so it may fall either side. */
static int
on_level_turn(float calculated, float lod, int round)
{
    const float margin = 1.0f / 64.0f;
    const float turn = round ? lod + 0.5f : lod;

    if (fabs(calculated - floor(calculated + 0.5)) < margin)
        return 0;
    return fabs(lod - floor(lod + 0.5)) < margin || fabs(turn - floor(turn + 0.5)) < margin;
}

/* One texture unit: its texel combined with the unit upstream. */
static rgba
tmu_run(const tdg_board *board, const tdg_state *s, int unit, const frag *fr, rgba upstream, const tdg_conv *conv,
        know *k)
{
    const tdg_tmu  *u          = &s->tmu[unit];
    const frag_tex *f          = &fr->tex[unit];
    const float     calculated = fragment_lod(f, k);
    const float     dither     = lod_dithered(board, s, u) ? lod_dither(fr->x, fr->y) : 0.0f;
    float           lod        = calculated + glide_lod_bias(u->lod_bias) + dither;
    int             level, frac, filter, bilinear;
    float           pick;
    rgba            texel;
    operands        o;
    tdg_combine     rgb = u->rgb, alpha = u->alpha;

    if (u->mipmap != GR_MIPMAP_DISABLE && on_level_turn(calculated, lod, conv->lod_round))
        k->unsure = 1;
    pick  = conv->lod_round ? (float) floor(lod + 0.5) : (float) floor(lod);
    level = u->mipmap == GR_MIPMAP_DISABLE ? u->large_lod : (int) pick;
    if (level < u->large_lod)
        level = u->large_lod;
    if (level > u->small_lod)
        level = u->small_lod;
    if (u->lod_blend && (level & 1)) {
        /* trilinear: an odd LOD reverses the blend (spec 5.50, reverse_blend against LODB[0]); a factor's bit 3 is
           its 1 - (GR_COMBINE_FACTOR_ONE_MINUS_*) */
        rgb.factor ^= 8;
        alpha.factor ^= 8;
    }
    if (u->levels != GR_MIPMAPLEVELMASK_BOTH && !((u->levels >> (level & 1)) & 1)) {
        /* a split mip map (lod_tsplit): the unit samples the next level it holds */
        level++;
        if (level > u->small_lod)
            k->unsure = 1;
    }
    frac = (int) ((lod - floor(lod)) * 256.0f);
    if (frac > 255)
        frac = 255;
    filter = lod < (float) u->large_lod ? u->mag_filter : u->min_filter;
    if (lod > (float) u->large_lod - 0.01f && lod < (float) u->large_lod + 0.01f && u->min_filter != u->mag_filter)
        filter = either(k) ? u->mag_filter : u->min_filter; /* at LODmin the spec takes the minification filter */
    bilinear = filter == GR_TEXTUREFILTER_BILINEAR;
    texel    = sample(board, unit, u, level, f->s, f->t, bilinear, conv, k);

    o.local  = texel;
    o.other  = upstream;
    o.alocal = texel.a;
    o.lod_frac = frac;
    o.tex_alpha = ((rgb.factor & 7) == GR_COMBINE_FACTOR_DETAIL_FACTOR
                   || (alpha.factor & 7) == GR_COMBINE_FACTOR_DETAIL_FACTOR)
                      ? detail_factor(u, (dither != 0.0f && either(k)) ? calculated + dither : calculated, k)
                      : 0;
    return combine(&rgb, &alpha, &o, &k->inexact);
}

/* ---- the pixel ---- */

typedef struct pixel_out {
    int  drawn;        /* the triangle covers the pixel */
    int  written;      /* the colour buffer changes */
    int  aux_written;
    int  aux_open; /* the specifications leave the auxiliary write open */
    u16  color, aux;
    u32  full;         /* the colour before the cut to 5:6:5 */
    int  failed;       /* 1 chroma, 2 depth, 4 alpha */
} pixel_out;

static int
channel(rgba c, int ch)
{
    return ch == 0 ? c.r : (ch == 1 ? c.g : (ch == 2 ? c.b : c.a));
}

/* One blend factor (5.18): side 0 the source's, 1 the destination's. DST_COLOR on the source side and SRC_COLOR on
   the destination side share a value, as do ALPHA_SATURATE and PREFOG_COLOR. */
static int
blend_factor(int func, int side, int ch, rgba src, rgba prefog, rgba dst)
{
    int opposite = channel(side ? src : dst, ch);

    switch (func) {
        case GR_BLEND_ZERO:
            return 0;
        case GR_BLEND_SRC_ALPHA:
            return src.a;
        case GR_BLEND_SRC_COLOR:
            return opposite;
        case GR_BLEND_DST_ALPHA:
            return dst.a;
        case GR_BLEND_ONE:
            return 255;
        case GR_BLEND_ONE_MINUS_SRC_ALPHA:
            return 255 - src.a;
        case GR_BLEND_ONE_MINUS_SRC_COLOR:
            return 255 - opposite;
        case GR_BLEND_ONE_MINUS_DST_ALPHA:
            return 255 - dst.a;
        default:
            if (side)
                return channel(prefog, ch);
            return src.a < 255 - dst.a ? src.a : 255 - dst.a;
    }
}

/* An alpha factor as Glide sends it: grAlphaBlendFunction, in every Glide 2 and 3 from SST-1 to Voodoo3, sends a
   source factor other than zero or one as one and a destination factor as zero. */
static int
alpha_factor(int func, int side)
{
    if ((func == GR_BLEND_ZERO) || (func == GR_BLEND_ONE))
        return func;
    return side ? GR_BLEND_ZERO : GR_BLEND_ONE;
}

static rgba
blend(const tdg_state *s, rgba src, rgba prefog, rgba dst, int *inexact)
{
    int  v[4], ch;
    rgba out;

    for (ch = 0; ch < 4; ch++) {
        int fs = blend_factor(ch == 3 ? alpha_factor(s->blend_asrc, 0) : s->blend_src, 0, ch, src, prefog, dst);
        int fd = blend_factor(ch == 3 ? alpha_factor(s->blend_adst, 1) : s->blend_dst, 1, ch, src, prefog, dst);

        v[ch] = clamp255(scale(channel(src, ch), fs, inexact) + scale(channel(dst, ch), fd, inexact));
    }
    out.r = v[0];
    out.g = v[1];
    out.b = v[2];
    out.a = v[3];
    return out;
}

/* Entry i of the fog table the chip holds, as the board's Glide packs grFogTable's into fogTable (SST-1 5.36): a
   register holds two entries, each a blending factor (8.0) above four times its difference to the next (the step,
   6.2). Voodoo Graphics' and Voodoo3's Glide keep each step's low byte; Voodoo2's shifts the whole difference in, so
   a step outside 0 to 63, which the Glide reference rules out, carries into the factor above it (each grFogTable's
   decompile). */
static void
fog_entry(const tdg_board *board, const u8 table[64], int i, int *factor, int *step)
{
    const int n  = i >> 1;
    const u32 f0 = table[2 * n], f1 = table[2 * n + 1], f2 = n < 31 ? table[2 * n + 2] : f1;
    const u32 d0 = 4 * (f1 - f0), d1 = 4 * (f2 - f1);
    u32       reg;

    if (board->glide == TDG_GLIDE_CVG)
        reg = d0 | (f0 << 8) | (d1 << 16) | (f1 << 24);
    else
        reg = (d0 & 0xff) | (f0 << 8) | ((d1 & 0xff) << 16) | (f1 << 24);
    reg     = (reg & 0xffffffffUL) >> (16 * (i & 1));
    *step   = (int) (reg & 0xff);
    *factor = (int) ((reg >> 8) & 0xff);
}

static rgba
fog(const tdg_board *board, const tdg_state *s, rgba c, const frag *f, know *k)
{
    int  afog, add, mult, ch, v[3];
    rgba fc = from_argb(s->fog_color);

    if ((s->fog_mode & 0xff) == GR_FOG_DISABLE)
        return c;
    if ((s->fog_mode & 0xff) == GR_FOG_WITH_ITERATED_ALPHA)
        afog = clamp255((int) f->a);
    else {
        u8  table[64];
        u16 w = tdg_wfloat(f->oow);
        int factor, step;

        tdg_fog_table(s->fog_table, table);
        fog_entry(board, table, w >> 10, &factor, &step);
        afog = factor + ((step * ((w >> 2) & 0xff)) >> 10);
        if (step)
            k->inexact = 1;
        if (afog > 255)
            k->unsure = 1; /* the specification rules a factor and step past 255 out */
    }
    for (ch = 0; ch < 3; ch++) {
        add   = (s->fog_mode & GR_FOG_ADD2) ? 0 : channel(fc, ch);
        mult  = (s->fog_mode & GR_FOG_MULT2) ? 0 : channel(c, ch);
        v[ch] = clamp255(mult + scale(add - mult, afog, &k->inexact));
    }
    c.r = v[0];
    c.g = v[1];
    c.b = v[2];
    return c;
}

static int
depth_of(const tdg_state *s, const frag *f, int *src_for_compare)
{
    int d;

    if (s->depth_mode == GR_DEPTHBUFFER_WBUFFER || s->depth_mode == GR_DEPTHBUFFER_WBUFFER_COMPARE_TO_BIAS)
        d = tdg_wfloat(f->oow);
    else
        d = f->z < 0.0f ? 0 : (f->z > 65535.0f ? 65535 : (int) f->z);
    /* Glide's plain modes set fbzMode's depth bias (bit 16); its compare-to-bias modes test zaColor instead (bit 20)
       and leave the pixel's depth as it is */
    if (s->depth_mode == GR_DEPTHBUFFER_ZBUFFER || s->depth_mode == GR_DEPTHBUFFER_WBUFFER)
        d += (short) s->depth_bias;
    d = d < 0 ? 0 : (d > 0xffff ? 0xffff : d);
    *src_for_compare = (s->depth_mode == GR_DEPTHBUFFER_ZBUFFER_COMPARE_TO_BIAS
                        || s->depth_mode == GR_DEPTHBUFFER_WBUFFER_COMPARE_TO_BIAS)
                           ? (u16) s->depth_bias
                           : d;
    return d;
}

static int
alpha_planes(const tdg_state *s)
{
    return s->alpha_mask && s->depth_mode == GR_DEPTHBUFFER_DISABLE;
}

/* What a write to the auxiliary buffer stores, by fbzMode as state() leaves it: the write mask is grDepthMask's
   (bit 10), the alpha planes grColorMask's alpha flag (bit 18). With neither the planes nor depth buffering on, the
   specifications leave a triangle's write open (MAME writes the depth); a FASTFILL writes zaColor's depth (5.23). */
enum { AUX_NONE, AUX_ALPHA, AUX_DEPTH, AUX_OPEN };

static int
aux_write(const tdg_state *s)
{
    if (!s->depth_mask)
        return AUX_NONE;
    if (alpha_planes(s))
        return AUX_ALPHA;
    return s->depth_mode != GR_DEPTHBUFFER_DISABLE ? AUX_DEPTH : AUX_OPEN;
}

static void
pixel(const tdg_case *c, const tdg_board *board, const frag *f, u16 dst_color, u16 dst_aux, const tdg_conv *conv,
      know *k, pixel_out *po)
{
    const tdg_state *s = &c->st;
    rgba             tex, iter, cst, local, other, out, prefog, dst;
    operands         o;
    int              depth, depth_cmp;

    po->written = po->aux_written = po->aux_open = po->failed = 0;
    po->color = dst_color;
    po->aux   = dst_aux;

    iter.r = clamp255((int) f->r);
    iter.g = clamp255((int) f->g);
    iter.b = clamp255((int) f->b);
    iter.a = clamp255((int) f->a);
    if (f->varies)
        k->inexact = 1; /* the iterators' fixed point and the sample point */
    cst = from_argb(s->constant);

    /* Texture units, upstream (TMU1) first. */
    tex.r = tex.g = tex.b = tex.a = 0;
    if (board->tmus > 1 && s->tmu[1].on)
        tex = tmu_run(board, s, 1, f, tex, conv, k);
    if (s->tmu[0].on)
        tex = tmu_run(board, s, 0, f, tex, conv, k);

    /* Colour and alpha combine (5.15). */
    local = s->cc.local == GR_COMBINE_LOCAL_ITERATED ? iter : cst;
    if (s->itrgb_lighting)
        local = (tex.a & 0x80) ? cst : iter;
    switch (s->cc.other) {
        case GR_COMBINE_OTHER_ITERATED:
            other = iter;
            break;
        case GR_COMBINE_OTHER_TEXTURE:
            other = tex;
            break;
        default:
            other = cst;
            break;
    }
    switch (s->ac.other) {
        case GR_COMBINE_OTHER_ITERATED:
            other.a = iter.a;
            break;
        case GR_COMBINE_OTHER_TEXTURE:
            other.a = tex.a;
            break;
        default:
            other.a = cst.a;
            break;
    }
    if (f->cpu && (s->cc.other != GR_COMBINE_OTHER_ITERATED || s->ac.other != GR_COMBINE_OTHER_ITERATED) && either(k))
        other = iter;
    switch (s->ac.local) {
        case GR_COMBINE_LOCAL_ITERATED:
            o.alocal = iter.a;
            break;
        case GR_COMBINE_LOCAL_CONSTANT:
            o.alocal = cst.a;
            break;
        default: /* GR_COMBINE_LOCAL_DEPTH: bits 15:8 of the iterated Z (5.15, cca_localselect 2) */
            o.alocal = ((f->z < 0.0f ? 0 : (f->z > 65535.0f ? 65535 : (int) f->z)) >> 8) & 0xff;
            if (f->varies)
                k->inexact = 1;
            break;
    }

    /* Chroma key: the colour the colour unit's other input selects, before the combine (5.27). */
    if (s->chroma) {
        int keyed = other.r == TDG_R(s->chroma_key) && other.g == TDG_G(s->chroma_key)
                    && other.b == TDG_B(s->chroma_key);

        if (k->inexact && abs(other.r - TDG_R(s->chroma_key)) <= 1 && abs(other.g - TDG_G(s->chroma_key)) <= 1
            && abs(other.b - TDG_B(s->chroma_key)) <= 1)
            keyed = either(k); /* a colour the model knows to within one, next to the key */
        if (keyed) {
            po->failed = 1;
            return;
        }
    }

    o.local     = local;
    o.other     = other;
    o.tex_alpha = tex.a;
    o.lod_frac  = 0;
    out         = combine(&s->cc, &s->ac, &o, &k->inexact);

    /* Alpha test (5.18). */
    if (!compare_fuzzy(s->alpha_func, out.a, s->alpha_ref, k->inexact, k)) {
        po->failed = 4;
        return;
    }

    prefog = out;
    out    = fog(board, s, out, f, k);

    /* Depth (5.19). */
    depth = depth_of(s, f, &depth_cmp);
    if (s->depth_mode != GR_DEPTHBUFFER_DISABLE && !compare_fuzzy(s->depth_func, depth_cmp, dst_aux, f->zvaries, k)) {
        po->failed = 2;
        return;
    }

    /* Blend (5.18) against the destination; its alpha is the alpha plane, or 255 without one. */
    dst   = from_565(dst_color);
    dst.a = alpha_planes(s) ? (dst_aux & 0xff) : 0xff;
    out   = blend(s, out, prefog, dst, &k->inexact);

    if (s->dither != GR_DITHER_DISABLE)
        k->inexact = 1;
    po->full = TDG_ARGB(out.a, out.r, out.g, out.b);
    if (s->rgb_mask) {
        po->written = 1;
        po->color   = to_565(out);
    }
    switch (aux_write(s)) {
        case AUX_ALPHA:
            po->aux_written = 1;
            po->aux         = (u16) out.a;
            break;
        case AUX_DEPTH:
            po->aux_written = 1;
            po->aux         = (u16) depth;
            break;
        case AUX_OPEN:
            po->aux_open = 1;
            break;
        default:
            break;
    }
}

/* ---- the case ---- */

static int
in_clip(const tdg_state *s, int x, int y)
{
    if (!s->clip[2])
        return 1;
    return x >= s->clip[0] && x < s->clip[2] && y >= s->clip[1] && y < s->clip[3];
}

static int
culled(const tdg_state *s, const tri *t)
{
    /* Glide's cull modes name the sign of the area in its own y-down screen terms. */
    float area = t->at.area;

    if (s->cull == GR_CULL_NEGATIVE)
        return area < 0.0f;
    if (s->cull == GR_CULL_POSITIVE)
        return area > 0.0f;
    return 0;
}

/* Which of a primitive's triangles reach the chip; returns how many, kept at the front of the list in order. Each
   is culled on its own, except a planar polygon under Voodoo Graphics' Glide: its grDrawPlanarPolygonVertexList walks
   the fan through grDrawTriangle up to the first triangle drawn, past a degenerate one, and a culled one ends the
   polygon; the triangles after the first drawn go out with its gradients and no cull test. Voodoo2's and Voodoo3's
   send a planar polygon as grDrawPolygonVertexList (each decompile). */
static int
sent_tris(const tdg_board *board, const tdg_case *c, tri *list, int n)
{
    const int walk  = c->pr.kind == TDG_PRIM_PLANAR && board->glide == TDG_GLIDE_SST1;
    int       drawn = 0, kept = 0, i;

    for (i = 0; i < n; i++) {
        if (!(walk && drawn)) {
            if (walk && list[i].at.area == 0.0f)
                continue;
            if (culled(&c->st, &list[i])) {
                if (walk)
                    break;
                continue;
            }
        }
        list[kept++] = list[i];
        drawn        = 1;
    }
    return kept;
}

#define MAX_TRIS (TDG_MAX_VERTICES * 2)

static void
add_tri(tri *list, int *n, const tdg_case *c, const tdg_vertex *a, const tdg_vertex *b, const tdg_vertex *d)
{
    tri_make(&list[*n], c, a, b, d);
    (*n)++;
}

/* A one pixel wide quad around a, b: the Glide manual's line, widened by half a pixel each way across its major
   axis (a point is the line from its vertex to itself, a pixel square). The corners carry the end vertices' values. */
static void
add_quad(tri *list, int *n, const tdg_case *c, const tdg_vertex *a, const tdg_vertex *b, tdg_vertex *pool)
{
    float dx = b->x - a->x, dy = b->y - a->y;
    int   point   = dx == 0.0f && dy == 0.0f;
    int   x_major = (dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy);
    float ax = point ? 0.5f : 0.0f;                     /* along the line: a point is a pixel square */
    float ox = point || !x_major ? 0.5f : 0.0f;         /* across it */
    float oy = point || x_major ? 0.5f : 0.0f;
    float lo_x = a->x - ax, hi_x = b->x + ax;
    int   i;

    for (i = 0; i < 4; i++)
        pool[i] = i < 2 ? *a : *b;
    pool[0].x = (point ? lo_x : a->x) - (point ? 0.0f : ox);
    pool[0].y = a->y - oy;
    pool[1].x = (point ? lo_x : a->x) + (point ? 0.0f : ox);
    pool[1].y = a->y + oy;
    pool[2].x = (point ? hi_x : b->x) + (point ? 0.0f : ox);
    pool[2].y = b->y + oy;
    pool[3].x = (point ? hi_x : b->x) - (point ? 0.0f : ox);
    pool[3].y = b->y - oy;
    add_tri(list, n, c, &pool[0], &pool[1], &pool[2]);
    add_tri(list, n, c, &pool[0], &pool[2], &pool[3]);
}

/* Primitives as triangles. */
static int
primitive_tris(const tdg_case *c, tri *list, tdg_vertex *pool)
{
    const tdg_vertex *v = c->pr.v;
    int               n = 0, i;

    switch (c->pr.kind) {
        case TDG_PRIM_TRIS:
        case TDG_PRIM_AA_TRIS:
            for (i = 0; i + 2 < c->pr.n; i += 3)
                add_tri(list, &n, c, &v[i], &v[i + 1], &v[i + 2]);
            break;
        case TDG_PRIM_FAN:
        case TDG_PRIM_PLANAR:
            for (i = 1; i + 1 < c->pr.n; i++)
                add_tri(list, &n, c, &v[0], &v[i], &v[i + 1]);
            break;
        case TDG_PRIM_LINES:
            for (i = 0; i + 1 < c->pr.n; i += 2)
                add_quad(list, &n, c, &v[i], &v[i + 1], &pool[i * 2]);
            break;
        case TDG_PRIM_POINTS:
            for (i = 0; i < c->pr.n; i++)
                add_quad(list, &n, c, &v[i], &v[i], &pool[i * 4]);
            break;
        default:
            break;
    }
    return n;
}

/* ---- grBufferClear ---- */

/* One fill a grBufferClear makes: the screen rectangle it covers, rows counted from the top; the colour it writes
   and what it stores in the auxiliary buffer; whether fbiPixelsOut counts it (a FASTFILL does, a 2D blit does not:
   Voodoo2 spec 5.39). */
typedef struct fill {
    int left, top, right, bottom;
    int rgb;
    int aux;
    u16 aux_value;
    int counted;
} fill;

/* The clip a FASTFILL fills, in screen rows from the top. With the origin at the bottom it counts the clip's rows up
   from the screen's last, as fbzMode bit 17 has it for FASTFILL alone (SST-1 spec 5.21); a triangle's pixels are
   clipped at rows from the top whatever the origin. */
static fill
clip_fill(const tdg_state *s)
{
    fill f;

    memset(&f, 0, sizeof(f));
    f.right  = SCREEN_W;
    f.bottom = SCREEN_H;
    if (s->clip[2]) {
        f.left   = TDG_X + s->clip[0];
        f.right  = TDG_X + s->clip[2];
        f.top    = TDG_Y + s->clip[1];
        f.bottom = TDG_Y + s->clip[3];
    }
    if (s->origin == GR_ORIGIN_LOWER_LEFT) {
        const int top = f.top;

        f.top    = SCREEN_H - f.bottom;
        f.bottom = SCREEN_H - top;
    }
    f.counted = 1;
    return f;
}

/* A FASTFILL of the clip under the case's fbzMode, after grBufferClear loaded color1 and zaColor: zaColor's alpha or
   depth only for the planes or the depth buffer it clears; otherwise it writes what zaColor holds, grDepthBiasLevel's
   level. */
static fill
fastfill(const tdg_case *c)
{
    const tdg_state *s = &c->st;
    fill             f = clip_fill(s);

    f.rgb = s->rgb_mask;
    f.aux = aux_write(s);
    switch (f.aux) {
        case AUX_ALPHA:
            f.aux_value = (u16) (c->pr.clear_alpha & 0xff);
            break;
        case AUX_DEPTH:
            f.aux_value = (u16) c->pr.clear_depth;
            break;
        case AUX_OPEN:
            f.aux_value = (u16) s->depth_bias;
            break;
        default:
            break;
    }
    return f;
}

/* Rows [top, bottom) of a fill. */
static fill
rows_of(fill f, int top, int bottom)
{
    f.top    = top;
    f.bottom = bottom;
    return f;
}

/* Voodoo2's Glide clears a clip of the whole width with the 2D blitter over the tile rows it covers (32 rows, 64
   under SLI, where the rows also start one lower with the origin at the bottom), and FASTFILLs the rows above and
   below. The blit writes the colour cut to 565 and, for the planes, the alpha in both bytes. */
static int
cvg_fills(const tdg_board *board, const tdg_case *c, fill *f)
{
    const tdg_state *s    = &c->st;
    const int        tile = board->sli ? 64 : 32;
    fill             ff   = fastfill(c);
    int              t0, t1, n = 0;

    if (ff.left != 0 || ff.right != SCREEN_W) {
        f[0] = ff;
        return 1;
    }
    if (board->sli && s->origin == GR_ORIGIN_LOWER_LEFT)
        ff = rows_of(ff, ff.top + 1, ff.bottom + 1);
    t0 = (ff.top + tile - 1) / tile * tile;
    t1 = ff.bottom / tile * tile;
    if (t1 > t0) {
        f[n]           = rows_of(ff, t0, t1);
        f[n].aux       = ff.aux == AUX_ALPHA || ff.aux == AUX_DEPTH;
        f[n].aux_value = ff.aux == AUX_ALPHA ? (u16) (ff.aux_value | (ff.aux_value << 8)) : ff.aux_value;
        f[n++].counted = 0;
    }
    if (ff.top < t0)
        f[n++] = rows_of(ff, ff.top, t0 < ff.bottom ? t0 : ff.bottom);
    if (t1 >= t0 && t1 != ff.bottom)
        f[n++] = rows_of(ff, t1, ff.bottom);
    return n;
}

/* Banshee and Voodoo3's Glide FASTFILLs the colour alone, then points the colour buffer at the auxiliary buffer and
   FASTFILLs the depth value there as a colour, undithered: the depth, also when the planes are on. */
static int
h3_fills(const tdg_case *c, fill *f)
{
    fill ff = fastfill(c);
    int  n  = 0;

    if (ff.rgb) {
        f[n]       = ff;
        f[n++].aux = AUX_NONE;
    }
    if (ff.aux == AUX_ALPHA || ff.aux == AUX_DEPTH) {
        f[n]             = ff;
        f[n].rgb         = 0;
        f[n++].aux_value = (u16) c->pr.clear_depth;
    }
    return n;
}

/* The fills a grBufferClear makes on the board's Glide. Voodoo Graphics' FASTFILLs the clip whatever it clears; the
   later ones make nothing when the colour mask is off and the clear loads neither the planes nor the depth. */
static int
clear_fills(const tdg_board *board, const tdg_case *c, fill *f)
{
    const int aux = aux_write(&c->st);

    if (board->glide == TDG_GLIDE_SST1) {
        f[0] = fastfill(c);
        return 1;
    }
    if (!c->st.rgb_mask && aux != AUX_ALPHA && aux != AUX_DEPTH)
        return 0;
    return board->glide == TDG_GLIDE_CVG ? cvg_fills(board, c, f) : h3_fills(c, f);
}

static void
clear_cell(const tdg_board *board, const tdg_case *c, tdg_expect *e)
{
    const rgba col = from_argb(c->pr.clear_color);
    fill       f[3];
    const int  n = clear_fills(board, c, f);
    int        i, k, x, y;

    for (k = 0; k < n; k++) {
        for (i = 0; i < TDG_PIXELS; i++) {
            x = TDG_X + i % TDG_W;
            y = TDG_Y + i / TDG_W;
            if (x < f[k].left || x >= f[k].right || y < f[k].top || y >= f[k].bottom)
                continue;
            e->drawn[i] = 1;
            if (f[k].rgb) {
                e->cell.color[i] = to_565(col);
                e->full[i]       = TDG_ARGB(col.a, col.r, col.g, col.b);
            }
            if (f[k].aux != AUX_NONE)
                e->cell.aux[i] = f[k].aux_value;
        }
        if (f[k].counted)
            e->counts.out += (u32) (f[k].right - f[k].left) * (u32) (f[k].bottom - f[k].top);
    }
}

/* What feeds the pixel pipeline at a pixel: the fragment, filled in from zero, or none. A triangle's coverage on an
   edge is an open reading; an LFB write covers its rectangle. */
typedef int (*fragment_fn)(const void *source, int x, int y, float sx, float sy, know *k, frag *f);

static int
tri_fragment(const void *source, int x, int y, float sx, float sy, know *k, frag *f)
{
    const tri *t   = (const tri *) source;
    int        cov = tri_covers(t, sx, sy);

    (void) x;
    (void) y;
    if (cov > 0 || (cov < 0 && either(k))) {
        fragment_at(t, sx, sy, f);
        return 1;
    }
    return 0;
}

/* A pixel under one choice of the open readings. */
static void
evaluate(const tdg_case *c, const tdg_board *board, fragment_fn fragment, const void *source, int x, int y,
         float sx, float sy, u16 dst_color, u16 dst_aux, const tdg_conv *conv, know *k, pixel_out *po)
{
    frag f;

    memset(&f, 0, sizeof(f));
    if (fragment(source, x, y, sx, sy, k, &f)) {
        f.x = TDG_X + x;
        f.y = TDG_Y + y;
        pixel(c, board, &f, dst_color, dst_aux, conv, k, po);
        po->drawn = 1;
        return;
    }
    memset(po, 0, sizeof(*po));
    po->color = dst_color;
    po->aux   = dst_aux;
}

/* A pixel under every choice of its open readings: the first choice's outcome, and what the others change. */
typedef struct readings {
    pixel_out po;
    int       color_open, aux_open, count_open, inexact;
} readings;

static void
read_pixel(const tdg_case *c, const tdg_board *board, fragment_fn fragment, const void *source, int x, int y,
           float sx, float sy, u16 dst_color, u16 dst_aux, const tdg_conv *conv, readings *r)
{
    unsigned  m, runs = 1;
    know      k;
    pixel_out p, *run;

    memset(r, 0, sizeof(*r));
    for (m = 0; m < runs; m++) {
        run = m ? &p : &r->po;
        memset(&k, 0, sizeof(k));
        k.choice = m;
        evaluate(c, board, fragment, source, x, y, sx, sy, dst_color, dst_aux, conv, &k, run);
        if ((1u << (k.open > MAX_OPEN ? MAX_OPEN : k.open)) > runs)
            runs = 1u << (k.open > MAX_OPEN ? MAX_OPEN : k.open);
        r->inexact |= k.inexact;
        if (k.unsure)
            r->color_open = r->aux_open = r->count_open = 1;
        if (run->aux_open)
            r->aux_open = 1;
        if (!m)
            continue;
        if (p.written != r->po.written || (p.written && p.color != r->po.color))
            r->color_open = 1;
        if (p.aux_written != r->po.aux_written || (p.aux_written && p.aux != r->po.aux))
            r->aux_open = 1;
        if (p.drawn != r->po.drawn || p.failed != r->po.failed)
            r->count_open = 1;
    }
}

/* A pixel's readings into the expectation: its colour and aux, how sure they are, and the counters; fbiPixelsIn
   counts the triangle engine's pixels only (5.31). */
static void
take(tdg_expect *e, int p, const readings *r, int engine)
{
    if (r->color_open)
        e->sure[p] = 0;
    if (r->aux_open)
        e->aux_sure[p] = 0;
    if (r->count_open)
        e->counts_slack++;
    if (r->inexact) {
        e->slack[p]     = 1;
        e->aux_slack[p] = 1;
    }
    if (r->po.drawn) {
        e->drawn[p] = 1;
        /* the RGB mask does not keep a pixel out of fbiPixelsOut (5.35) */
        e->counts.in += (u32) engine;
        if (r->po.failed == 1)
            e->counts.chroma_fail++;
        else if (r->po.failed == 2)
            e->counts.z_fail++;
        else if (r->po.failed == 4)
            e->counts.a_fail++;
        else
            e->counts.out++;
    }
    if (r->po.written) {
        e->cell.color[p] = r->po.color;
        e->full[p]       = r->po.full;
    }
    if (r->po.aux_written)
        e->cell.aux[p] = r->po.aux;
}

/* ---- linear frame buffer writes ---- */

/* The colour, alpha and depth an LFB write carries at a pixel, the format's or zaColor's constants (5.20.1). */
static void
lfb_values(const tdg_lfb *l, int x, int y, rgba *col, int *depth)
{
    int carries = tdg_lfb_carries(l->format);
    u32 argb    = (carries & TDG_LFB_COLOR) ? tdg_lfb_decode(l, tdg_lfb_color(l, x, y)) : 0;

    *col = from_argb(argb);
    if (!(carries & TDG_LFB_ALPHA))
        col->a = l->alpha;
    *depth = (carries & TDG_LFB_DEPTH) ? tdg_lfb_depth(l, x, y) : l->depth;
}

/* Through the pipeline the write enters as the iterators would (the Glide guide, grLfbLock): its colour and alpha,
   its depth as Z and as the fraction of W (lfbMode bit 14 clear). */
static int
lfb_fragment(const void *source, int x, int y, float sx, float sy, know *k, frag *f)
{
    rgba col;
    int  depth;

    (void) sx;
    (void) sy;
    (void) k;
    lfb_values((const tdg_lfb *) source, x, y, &col, &depth);
    f->r   = (float) col.r;
    f->g   = (float) col.g;
    f->b   = (float) col.b;
    f->a   = (float) col.a;
    f->z   = (float) depth;
    f->oow = (float) depth / 65536.0f;
    f->cpu = 1;
    return 1;
}

/* Bypassing the pipeline the write lands as it is in the buffers its format names, unclipped and unmasked; only
   dithering applies (5.20). Its alpha goes to the alpha planes when they are on, its depth to the aux buffer
   otherwise (format 14 carries both and writes one). */
static void
lfb_direct(const tdg_state *s, const tdg_lfb *l, int x, int y, tdg_expect *e)
{
    int  p = y * TDG_W + x, carries = tdg_lfb_carries(l->format), depth;
    rgba col;

    lfb_values(l, x, y, &col, &depth);
    e->drawn[p] = 1;
    if (carries & TDG_LFB_COLOR) {
        e->cell.color[p] = to_565(col);
        e->full[p]       = TDG_ARGB(col.a, col.r, col.g, col.b);
        if (s->dither != GR_DITHER_DISABLE)
            e->slack[p] = 1;
        e->counts.out++;
    }
    if (alpha_planes(s) && (carries & TDG_LFB_ALPHA))
        e->cell.aux[p] = (u16) col.a;
    else if (carries & TDG_LFB_DEPTH)
        e->cell.aux[p] = (u16) depth;
}

/* grLfbLock loads zaColor with the constant alpha and depth and turns the depth bias off: through the pipeline the
   plain depth modes see no bias and the compare-to-bias modes compare to the constant depth. Voodoo2's Glide also
   clears lfbMode's lane order (bits 10:9) as it locks, so its writes take ARGB whatever grLfbWriteColorFormat set;
   Voodoo Graphics' and Voodoo3's keep it (each grLfbLock's decompile). */
static void
lfb_run(const tdg_board *board, const tdg_case *c, const tdg_conv *conv, tdg_expect *e)
{
    static tdg_case locked;
    const tdg_lfb  *l = &locked.pr.lfb;
    int             x, y;
    readings        r;

    locked = *c;
    locked.st.depth_bias = (c->st.depth_mode == GR_DEPTHBUFFER_ZBUFFER_COMPARE_TO_BIAS
                            || c->st.depth_mode == GR_DEPTHBUFFER_WBUFFER_COMPARE_TO_BIAS)
                               ? l->depth
                               : 0;
    if (board->glide == TDG_GLIDE_CVG)
        locked.pr.lfb.lanes = GR_COLORFORMAT_ARGB;
    for (y = l->y0; y < l->y1; y++)
        for (x = l->x0; x < l->x1; x++) {
            int p = y * TDG_W + x;

            if (!l->pipeline) {
                lfb_direct(&c->st, l, x, y, e);
                continue;
            }
            if (!in_clip(&c->st, x, y))
                continue;
            read_pixel(&locked, board, lfb_fragment, l, x, y, (float) x, (float) y, e->cell.color[p],
                       e->cell.aux[p], conv, &r);
            take(e, p, &r, 0);
        }
}

/* The palette each unit holds when the case draws. tdglide_glide.c sets unit 1 up and then unit 0, a paletted unit
   with all of palette 0 and then its patch. Voodoo2's and Voodoo3's Glide 2 write a palette to every TMU (chip
   field 0xe and 0x6, the TMU argument unused, in each decompile), so the last paletted unit's patch is every
   unit's; Voodoo Graphics' writes the TMU named. */
static void
held_palettes(const tdg_board *board, tdg_state *s)
{
    int unit, last = -1;

    if (board->glide == TDG_GLIDE_SST1)
        return;
    for (unit = 1; unit >= 0; unit--)
        if (unit < board->tmus && s->tmu[unit].on
            && (s->tmu[unit].format == GR_TEXFMT_P_8 || s->tmu[unit].format == GR_TEXFMT_AP_88))
            last = unit;
    if (last < 0)
        return;
    for (unit = 0; unit < 2; unit++) {
        s->tmu[unit].pal_from = s->tmu[last].pal_from;
        s->tmu[unit].pal_to   = s->tmu[last].pal_to;
    }
}

void
tdg_ref_run(const tdg_board *board, const tdg_case *asked, const tdg_cell *before, const tdg_conv *conv, tdg_expect *e)
{
    static tdg_vertex pool[TDG_MAX_VERTICES * 4];
    static tdg_case   held;
    const tdg_case   *c = &held;
    tri               list[MAX_TRIS];
    int               n, i, x, y;
    float             off, band;

    held = *asked;
    held_palettes(board, &held.st);
    off  = conv->sample_half ? 0.5f : 0.0f;
    band = c->pr.kind == TDG_PRIM_AA_TRIS ? 1.5f : 0.0f;

    for (i = 0; i < TDG_PIXELS; i++) {
        e->cell.color[i] = before->color[i];
        e->cell.aux[i]   = before->aux[i];
        e->sure[i] = e->aux_sure[i] = 1;
        e->slack[i] = e->aux_slack[i] = 0;
        e->drawn[i] = 0;
        e->full[i] = argb_of_565(before->color[i]);
    }
    e->counts.in = e->counts.chroma_fail = e->counts.z_fail = e->counts.a_fail = e->counts.out = 0;
    e->counts_slack = 0;

    if (c->pr.kind == TDG_PRIM_CLEAR) {
        clear_cell(board, c, e);
        return;
    }
    if (c->pr.kind == TDG_PRIM_LFB) {
        lfb_run(board, c, conv, e);
        return;
    }
    n = sent_tris(board, c, list, primitive_tris(c, list, pool));
    if (c->pr.kind == TDG_PRIM_AA_TRIS)
        e->counts_slack = 0xffffffffUL; /* Glide's edge lines add pixels the model does not count */
    for (i = 0; i < n; i++) {
        for (y = 0; y < TDG_H; y++)
            for (x = 0; x < TDG_W; x++) {
                int       p  = y * TDG_W + x;
                float     sx = (float) x + off, sy = (float) y + off;
                readings  r;

                if (!in_clip(&c->st, x, y))
                    continue;
                if (band > 0.0f && fabs(tri_edge_distance(&list[i], sx, sy)) < band) {
                    /* the antialiasing band: coverage the model does not follow */
                    e->sure[p] = e->aux_sure[p] = 0;
                    e->counts_slack++;
                    if (tri_covers(&list[i], sx, sy) == 0)
                        continue;
                } else if (tri_covers(&list[i], sx, sy) == 0)
                    continue;
                read_pixel(c, board, tri_fragment, &list[i], x, y, sx, sy, e->cell.color[p], e->cell.aux[p], conv,
                           &r);
                take(e, p, &r, 1);
            }
    }
}
