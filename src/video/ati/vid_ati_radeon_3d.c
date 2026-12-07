/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the 3D engine's registers, its CP
 *          packets and its setup engine. The pixel pipe and the render
 *          backend draw on gfx3d (vid_ati_radeon_gfx3d.c).
 *
 *          A draw packet carries a vertex format (VTX_FMT), a primitive
 *          (VF_CNTL) and its vertices. The setup engine reads each
 *          vertex's fields in their fixed order [1][2], divides X, Y and
 *          Z by W unless SE_COORD_FMT says they come divided, takes the
 *          reciprocal of W0 when W0 is W, maps them through the viewport
 *          when SE_CNTL's VPORT_XY and VPORT_Z are set, and snaps X and
 *          Y to ROUND_PREC by ROUND_MODE [1]. It culls a triangle by
 *          its winding on the screen, front faces winding as
 *          FFACE_CULL_DIR says: Mesa sets CCW for GL's CCW on a window,
 *          whose viewport turns Y over [3]. A face's mode draws it, its
 *          edges or its corners. Flat shading takes FLAT_SHADE_VTX's
 *          vertex, 3 the last; solid shading RE_SOLID_COLOR (modelled).
 *          The Z bias adds SE_ZBIAS_CONSTANT and SE_ZBIAS_FACTOR times
 *          the triangle's steepest depth slope a pixel (modelled on
 *          Direct3D's and GL's offsets).
 *
 *          Packets:
 *          - 3D_DRAW_IMMD (29h): VTX_FMT, VF_CNTL, then the vertices
 *            [2]. Catalyst 6.2's Windows 98 OpenGL driver draws with
 *            25h, laid out the same (trace); its Direct3D driver with
 *            29h.
 *          - 3D_CLEAR_ZMASK (32h): the first tile, the tiles and the
 *            mask. A tile of 16x16 pixels on the RV100, numbered along
 *            the rows of the depth pitch; the first one counts 32 a tile
 *            [2]. A mask of 0 marks the tiles cleared, which reads them
 *            as RB3D_DEPTHCLEARVALUE: their depth is filled with it at
 *            the packet (modelled; the Z-mask RAM and the compressed
 *            tiles are not). Catalyst clears 512x384 with 768 tiles and
 *            800x600 at a pitch of 832 with 1976; it sends a mask of
 *            FFFFFFFFh over a whole buffer too, which leaves its depth.
 *          - WAIT_FOR_IDLE (26h): the engines are idle between packets.
 *          - 3D_LOAD_VBPNTR (2Fh): up to 12 vertex arrays, each its
 *            dwords a vertex, its stride and its address [2][4].
 *          - 3D_DRAW_VBUF (28h) and 3D_DRAW_INDX (2Ah): VTX_FMT,
 *            VF_CNTL, DRAW_INDX's 16-bit indices; the vertices those
 *            arrays hold, a vertex each array's part one after the
 *            other [4].
 *          - 3D_RNDR_GEN_INDX_PRIM (23h): the address of whole
 *            vertices, their count, VTX_FMT, VF_CNTL, the indices [2][4].
 *            Mesa sends it for the older DRM, the others for the newer.
 *            Catalyst on Windows 98 sends none of them (traces).
 *
 *          Textures lie as Catalyst lays them out (traces): the levels
 *          one after another from TXOFFSET, a level macro tiled while
 *          TXOFFSET's MACRO_TILE is set and its rows are 256 bytes or
 *          more, else micro tiled while MICRO_TILE is set, else linear;
 *          a tiled row at least 16 bytes, a linear row a multiple of 32
 *          [3]; the rows a whole number of tiles high. A compressed
 *          level's rows are rows of its 4x4 blocks.
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h
 *              (SE_CNTL, SE_COORD_FMT, SE_VTX_FMT and SE_VF_CNTL),
 *              radeon_maos_vbtmp.h and radeon_swtcl.c (the vertex
 *              order).
 *
 *          [2] Linux radeon driver, drivers/gpu/drm/radeon/radeon_state.c
 *              (radeon_cp_dispatch_clear's RV100 Z-mask clear) and r100d.h
 *              (the packets).
 *
 *          [3] Mesa, src/mesa/drivers/dri/radeon/radeon_state.c
 *              (radeonFrontFace) and radeon_mipmap_tree.c (the texture
 *              row alignment).
 *
 *          [4] Mesa, src/mesa/drivers/dri/radeon/radeon_ioctl.c
 *              (radeonEmitAOS, radeonEmitVbufPrim and
 *              radeonAllocEltsOpenEnded) and radeon_sanity.c; Linux
 *              radeon_state.c (radeon_check_and_fixup_packet3, the
 *              dispatch of vertices and indices).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/plat_unused.h>
#include "vid_ati_radeon_3d.h"

#define OP_RNDR_GEN_INDX 0x23 /* 3D_RNDR_GEN_INDX_PRIM */
#define OP_WAIT_FOR_IDLE 0x26
#define OP_DRAW_ATI      0x25 /* Catalyst's: 3D_DRAW_IMMD's layout */
#define OP_DRAW_VBUF     0x28
#define OP_DRAW_IMMD     0x29
#define OP_DRAW_INDX     0x2a
#define OP_LOAD_VBPNTR   0x2f
#define OP_CLEAR_ZMASK   0x32

#define VERTEX_DWORDS    64 /* more than the longest vertex format's */

#define ZMASK_TILE       16 /* pixels a side, RV100 */
#define ZMASK_TILE_UNIT  32 /* CLEAR_ZMASK's first tile, a tile */

/* A vertex field: the format bit that carries it, its dwords, and where
   it goes. */
typedef enum field_kind_t {
    F_Z,
    F_W,
    F_SKIP,
    F_FPCOLOR,
    F_FPALPHA,
    F_PKCOLOR,
    F_FPSPEC,
    F_FPFOG,
    F_PKSPEC,
    F_ST,
    F_Q
} field_kind_t;

typedef struct field_t {
    uint32_t bit;
    uint8_t  dwords;
    uint8_t  kind;
    uint8_t  set; /* a coordinate set's */
} field_t;

/* The fields after X and Y, in the order a vertex holds them [1]: each
   set's Q after its S and T; the TCL's inputs after the colours'. */
static const field_t fields[] = {
    { VF_Z,       1, F_Z,       0 },
    { VF_W0,      1, F_W,       0 },
    { VF_N0,      3, F_SKIP,    0 },
    { VF_FPCOLOR, 3, F_FPCOLOR, 0 },
    { VF_FPALPHA, 1, F_FPALPHA, 0 },
    { VF_PKCOLOR, 1, F_PKCOLOR, 0 },
    { VF_FPSPEC,  3, F_FPSPEC,  0 },
    { VF_FPFOG,   1, F_FPFOG,   0 },
    { VF_PKSPEC,  1, F_PKSPEC,  0 },
    { VF_ST0,     2, F_ST,      0 },
    { VF_Q0,      1, F_Q,       0 },
    { VF_ST1,     2, F_ST,      1 },
    { VF_Q1,      1, F_Q,       1 },
    { VF_ST2,     2, F_ST,      2 },
    { VF_Q2,      1, F_Q,       2 },
    { VF_ST3,     2, F_ST,      3 },
    { VF_Q3,      1, F_Q,       3 },
    { VF_XY1,     2, F_SKIP,    0 },
    { VF_Z1,      1, F_SKIP,    0 },
    { VF_W1,      1, F_SKIP,    0 },
    { VF_N1,      3, F_SKIP,    0 },
};

/* The dwords of a vertex of format fmt. */
static uint32_t
vertex_dwords(uint32_t fmt)
{
    uint32_t n = 2 + ((fmt >> VF_BLND_SHIFT) & 7);

    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
        if (fmt & fields[i].bit)
            n += fields[i].dwords;
    return n;
}

static float
as_float(uint32_t v)
{
    float f;

    memcpy(&f, &v, sizeof(f));
    return f;
}

static float
reg_float(const radeon_t *dev, uint32_t off)
{
    return as_float(ati_regs_stored(&dev->regs, off));
}

/* A packed colour's channels R, G, B, A, 0 to 255. */
static void
unpack_color(uint32_t v, int rgba, float *c)
{
    const unsigned r = rgba ? 0 : 16;
    const unsigned b = rgba ? 16 : 0;

    c[0] = (float) ((v >> r) & 0xff);
    c[1] = (float) ((v >> 8) & 0xff);
    c[2] = (float) ((v >> b) & 0xff);
    c[3] = (float) (v >> 24);
}

/* The vertex the dwords at d hold, as given: no colour reads opaque white
   (modelled), no W 1, no Q 1. */
static void
decode(uint32_t fmt, int rgba, const uint32_t *d, radeon_vertex_t *v, float *w)
{
    memset(v, 0, sizeof(*v));
    v->x = as_float(d[0]);
    v->y = as_float(d[1]);
    d += 2;
    *w     = 1.0f;
    v->fog = -1.0f;
    for (unsigned k = 0; k < 4; k++)
        v->color[k] = 255.0f;
    for (unsigned s = 0; s < R3D_COORD_SETS; s++)
        v->st[s][2] = 1.0f;
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        const field_t *f = &fields[i];

        if (!(fmt & f->bit))
            continue;
        switch (f->kind) {
            case F_Z:
                v->z = as_float(d[0]);
                break;
            case F_W:
                *w = as_float(d[0]);
                break;
            case F_FPCOLOR:
                for (unsigned k = 0; k < 3; k++)
                    v->color[k] = as_float(d[k]) * 255.0f;
                break;
            case F_FPALPHA:
                v->color[3] = as_float(d[0]) * 255.0f;
                break;
            case F_PKCOLOR:
                unpack_color(d[0], rgba, v->color);
                break;
            case F_FPSPEC:
                for (unsigned k = 0; k < 3; k++)
                    v->spec[k] = as_float(d[k]) * 255.0f;
                break;
            case F_FPFOG:
                v->fog = as_float(d[0]);
                break;
            case F_PKSPEC:
                unpack_color(d[0], rgba, v->spec);
                break;
            case F_ST:
                v->st[f->set][0] = as_float(d[0]);
                v->st[f->set][1] = as_float(d[1]);
                break;
            case F_Q:
                v->st[f->set][2] = as_float(d[0]);
                break;
            default:
                break;
        }
        d += f->dwords;
    }
}

/* x rounded to 2^-bits by mode: truncated, to the nearest, to the even
   or odd step at a tie. */
static float
snap(float x, unsigned mode, unsigned bits)
{
    const float  scale = (float) (1u << bits);
    const double s     = (double) x * scale;
    double       r;

    switch (mode) {
        case 0:
            r = floor(s);
            break;
        case 1:
            r = floor(s + 0.5);
            break;
        default:
            r = floor(s);
            if ((s - r) > 0.5)
                r += 1.0;
            else if ((s - r) == 0.5)
                r += (fmod(r, 2.0) != ((mode == 2) ? 0.0 : 1.0)) ? 1.0 : 0.0;
            break;
    }
    return (float) (r / scale);
}

/* The setup engine's transform of a decoded vertex. */
static void
transform(const radeon_t *dev, radeon_vertex_t *v, float w)
{
    const uint32_t se    = ati_regs_stored(&dev->regs, R3D_SE_CNTL);
    const uint32_t coord = ati_regs_stored(&dev->regs, R3D_SE_COORD_FMT);
    const float    rhw   = (coord & SE_W0_IS_W) ? (1.0f / w) : w;

    v->rhw = rhw;
    if (!(coord & SE_XY_PRE_MULT)) {
        v->x *= rhw;
        v->y *= rhw;
    }
    if (!(coord & SE_Z_PRE_MULT))
        v->z *= rhw;
    if (se & SE_VPORT_XY) {
        v->x = v->x * reg_float(dev, R3D_SE_VPORT_XSCALE) + reg_float(dev, R3D_SE_VPORT_XOFFSET);
        v->y = v->y * reg_float(dev, R3D_SE_VPORT_YSCALE) + reg_float(dev, R3D_SE_VPORT_YOFFSET);
    }
    if (se & SE_VPORT_Z)
        v->z = v->z * reg_float(dev, R3D_SE_VPORT_ZSCALE) + reg_float(dev, R3D_SE_VPORT_ZOFFSET);
    v->x = snap(v->x, (se >> SE_ROUND_MODE_SHIFT) & 3, 4 - (se >> SE_ROUND_PREC_SHIFT));
    v->y = snap(v->y, (se >> SE_ROUND_MODE_SHIFT) & 3, 4 - (se >> SE_ROUND_PREC_SHIFT));

    /* Each set's coordinates times the reciprocal W, unless they come so;
       set 1 divides by Q1 under TEX1_W_ROUTING, by W alone otherwise. */
    for (unsigned s = 0; s < R3D_COORD_SETS; s++) {
        float *st = v->st[s];

        if ((s == 1) && !(coord & SE_TEX1_W_Q1))
            st[2] = 1.0f;
        if (!(coord & SE_ST_PRE_MULT(s))) {
            st[0] *= rhw;
            st[1] *= rhw;
        }
        st[2] *= rhw;
    }
}

/* What shading leaves of a primitive's vertices: a flat group takes the
   provoking vertex's values, a solid one RE_SOLID_COLOR's. */
static void
shade(const radeon_t *dev, radeon_vertex_t *v, unsigned n)
{
    const uint32_t        se  = ati_regs_stored(&dev->regs, R3D_SE_CNTL);
    const unsigned        vtx = (se >> SE_FLAT_VTX_SHIFT) & 3;
    const radeon_vertex_t p   = v[(vtx >= n) ? (n - 1) : vtx];
    float                 solid[4];

    unpack_color(ati_regs_stored(&dev->regs, R3D_RE_SOLID_COLOR), 0, solid);
    for (unsigned i = 0; i < n; i++) {
        static const struct {
            unsigned shift;
            unsigned first, count;
            int      spec;
        } groups[] = {
            { SE_DIFFUSE_SHIFT,  0, 3, 0 },
            { SE_ALPHA_SHIFT,    3, 1, 0 },
            { SE_SPECULAR_SHIFT, 0, 3, 1 },
            { SE_FOG_SHIFT,      3, 1, 1 },
        };

        for (unsigned g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
            const unsigned mode = (se >> groups[g].shift) & 3;
            float         *to   = groups[g].spec ? v[i].spec : v[i].color;

            for (unsigned k = groups[g].first; k < groups[g].first + groups[g].count; k++) {
                if (mode == 1)
                    to[k] = groups[g].spec ? p.spec[k] : p.color[k];
                else if (mode == 0)
                    to[k] = groups[g].spec ? 0.0f : solid[k];
            }
        }
        if (((se >> SE_FOG_SHIFT) & 3) == 1)
            v[i].fog = p.fog;
    }
}

/* The Z bias of a triangle's plane, or of a line or point (no slope). */
static float
zbias(const radeon_t *dev, const radeon_vertex_t *v, unsigned n)
{
    static const uint32_t enable[] = { 0, SE_ZBIAS_POINT, SE_ZBIAS_LINE, SE_ZBIAS_TRI };
    const float           k        = reg_float(dev, R3D_SE_ZBIAS_CONSTANT);
    float                 slope    = 0.0f;

    if (!(ati_regs_stored(&dev->regs, R3D_SE_CNTL) & enable[n]))
        return 0.0f;
    if (n == 3) {
        const float ax = v[1].x - v[0].x, ay = v[1].y - v[0].y, az = v[1].z - v[0].z;
        const float bx = v[2].x - v[0].x, by = v[2].y - v[0].y, bz = v[2].z - v[0].z;
        const float area = ax * by - bx * ay;

        if (area != 0.0f) {
            const float dzdx = (az * by - bz * ay) / area;
            const float dzdy = (ax * bz - bx * az) / area;

            slope = fmaxf(fabsf(dzdx), fabsf(dzdy));
        }
    }
    return reg_float(dev, R3D_SE_ZBIAS_FACTOR) * slope + k;
}

static void
biased(const radeon_t *dev, radeon_vertex_t *v, unsigned n)
{
    const float b = zbias(dev, v, n);

    for (unsigned i = 0; i < n; i++)
        v[i].z += b;
}

/* The pipeline's work on the engines' time line. */
static void
drew(radeon_t *dev, gfx3d_coverage_t work)
{
    radeon_engine_draw(dev, RADEON_ENGINE_3D, work);
}

/* A triangle through the face modes and culling. */
static void
triangle(radeon_t *dev, radeon_vertex_t t[3])
{
    const uint32_t se    = ati_regs_stored(&dev->regs, R3D_SE_CNTL);
    const float    area  = (t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (t[1].y - t[0].y);
    const int      front = (se & SE_FFACE_CULL_CCW) ? (area < 0.0f) : (area > 0.0f);
    const unsigned mode  = (se >> (front ? SE_FFACE_SHIFT : SE_BFACE_SHIFT)) & 3;

    shade(dev, t, 3);
    biased(dev, t, 3);
    switch (mode) {
        case 0:
            break;
        case 1:
            for (unsigned i = 0; i < 3; i++)
                drew(dev, radeon_gfx3d_point(dev, &t[i]));
            break;
        case 2:
            for (unsigned i = 0; i < 3; i++)
                drew(dev, radeon_gfx3d_line(dev, &t[i], &t[(i + 1) % 3]));
            break;
        default:
            drew(dev, radeon_gfx3d_triangle(dev, &t[0], &t[1], &t[2]));
            break;
    }
}

static void
line(radeon_t *dev, radeon_vertex_t l[2])
{
    shade(dev, l, 2);
    biased(dev, l, 2);
    drew(dev, radeon_gfx3d_line(dev, &l[0], &l[1]));
}

static void
point(radeon_t *dev, radeon_vertex_t *p)
{
    biased(dev, p, 1);
    drew(dev, radeon_gfx3d_point(dev, p));
}

/* A rectangle of three corners: the fourth is v0 + v2 - v1, every
   attribute alike (inferred from the DRM's and Mesa's corner order). */
static void
rectangle(radeon_t *dev, const radeon_vertex_t *c)
{
    radeon_vertex_t t[3];
    radeon_vertex_t d;
    const float    *a = (const float *) &c[0];
    const float    *b = (const float *) &c[1];
    const float    *e = (const float *) &c[2];
    float          *o = (float *) &d;

    for (unsigned k = 0; k < sizeof(radeon_vertex_t) / sizeof(float); k++)
        o[k] = a[k] + e[k] - b[k];
    t[0] = c[0];
    t[1] = c[1];
    t[2] = c[2];
    triangle(dev, t);
    t[0] = c[0];
    t[1] = c[2];
    t[2] = d;
    triangle(dev, t);
}

/* Primitive type prim over n vertices (SE_VF_CNTL PRIM_TYPE [1]):
   1 points, 2 line list, 3 line strip, 4 triangle list, 5 fan, 6 strip,
   8 rectangle list. A strip's odd triangles keep its winding. */
static void
assemble(radeon_t *dev, unsigned prim, const radeon_vertex_t *v, uint32_t n)
{
    radeon_vertex_t t[3];

    switch (prim) {
        case 1:
            for (uint32_t i = 0; i < n; i++) {
                t[0] = v[i];
                point(dev, &t[0]);
            }
            break;
        case 2:
        case 3:
            for (uint32_t i = 0; (i + 1) < n; i += (prim == 2) ? 2 : 1) {
                t[0] = v[i];
                t[1] = v[i + 1];
                line(dev, t);
            }
            break;
        case 4:
            for (uint32_t i = 0; (i + 2) < n; i += 3) {
                memcpy(t, &v[i], sizeof(t));
                triangle(dev, t);
            }
            break;
        case 5:
            for (uint32_t i = 1; (i + 1) < n; i++) {
                t[0] = v[0];
                t[1] = v[i];
                t[2] = v[i + 1];
                triangle(dev, t);
            }
            break;
        case 6:
            for (uint32_t i = 0; (i + 2) < n; i++) {
                t[0] = v[i + (i & 1)];
                t[1] = v[i + 1 - (i & 1)];
                t[2] = v[i + 2];
                triangle(dev, t);
            }
            break;
        case 8:
            for (uint32_t i = 0; (i + 2) < n; i += 3)
                rectangle(dev, &v[i]);
            break;
        default:
            break;
    }
}

/* Where a draw's vertices lie: the packet's own dwords, a vertex after
   the other, or arrays in memory, a vertex the parts of each array at
   the index times its stride, one after another. */
typedef struct source_t {
    const uint32_t            *own; /* NULL: the arrays */
    uint32_t                   dwords;
    const struct radeon_array *array;
    unsigned                   arrays;
} source_t;

/* Vertex index's size dwords into d; 0 past the packet's own. Dwords
   the arrays do not give read 0 (modelled). */
static int
fetch(radeon_t *dev, const source_t *src, uint32_t index, uint32_t size, uint32_t *d)
{
    uint32_t at = 0;

    if (src->own) {
        if (((uint64_t) index + 1) * size > src->dwords)
            return 0;
        memcpy(d, &src->own[index * size], size * 4);
        return 1;
    }
    memset(d, 0, size * 4);
    for (unsigned a = 0; (a < src->arrays) && (at < size); a++) {
        const struct radeon_array *r = &src->array[a];
        const uint32_t             n = MIN(r->size, size - at);

        radeon_mc_read(dev, r->addr + index * r->stride * 4, (uint8_t *) &d[at], n * 4);
        at += n;
    }
    return 1;
}

/* Room for count vertices. */
static int
room(radeon_t *dev, uint32_t count)
{
    radeon_vertex_t *v;

    if (count <= dev->vtx.room)
        return 1;
    v = realloc(dev->vtx.vertex, count * sizeof(*v));
    if (!v)
        return 0;
    dev->vtx.vertex = v;
    dev->vtx.room   = count;
    return 1;
}

/* A draw of VF_CNTL's count of vertices of format fmt from src, walking
   up from vertex 0, or by the 16-bit indices at idx, two a dword, the
   first in the low half [1][2]. As many as can be read draw. A TCL draw
   does not (not modelled). */
static void
draw(radeon_t *dev, uint32_t fmt, uint32_t cntl, const source_t *src, const uint32_t *idx, uint32_t idx_dwords)
{
    const uint32_t size    = vertex_dwords(fmt);
    const int      indexed = ((cntl >> VF_WALK_SHIFT) & 3) == VF_WALK_IND;
    uint32_t       count   = cntl >> VF_NUM_SHIFT;
    uint32_t       d[VERTEX_DWORDS];
    uint32_t       i;

    if (indexed)
        count = MIN(count, idx_dwords * 2);
    if (!count || (cntl & VF_TCL) || (size > VERTEX_DWORDS) || !room(dev, count) || !radeon_gfx3d_begin(dev))
        return;
    for (i = 0; i < count; i++) {
        const uint32_t index = indexed ? ((idx[i >> 1] >> (16 * (i & 1))) & 0xffff) : i;
        float          w;

        if (!fetch(dev, src, index, size, d))
            break;
        decode(fmt, !!(cntl & VF_COLOR_RGBA), d, &dev->vtx.vertex[i], &w);
        transform(dev, &dev->vtx.vertex[i], w);
    }
    assemble(dev, cntl & VF_PRIM_MASK, dev->vtx.vertex, i);
}

/* 3D_LOAD_VBPNTR: the array count, then for each pair of arrays a dword
   of their sizes and strides (7:0 and 15:8 the first's, 23:16 and 31:24
   the second's) and their addresses [1][2]. */
static void
load_arrays(radeon_t *dev, const uint32_t *pl, uint32_t n)
{
    const unsigned want = n ? MIN(pl[0] & 0x3fff, sizeof(dev->vtx.array) / sizeof(dev->vtx.array[0])) : 0;
    unsigned       k;

    for (k = 0; k < want; k++) {
        const uint32_t at    = 1 + 3 * (k >> 1);
        const unsigned shift = 16 * (k & 1);

        if ((at + 1 + (k & 1)) >= n)
            break;
        dev->vtx.array[k].size   = (uint8_t) (pl[at] >> shift);
        dev->vtx.array[k].stride = (uint8_t) (pl[at] >> (shift + 8));
        dev->vtx.array[k].addr   = pl[at + 1 + (k & 1)];
    }
    dev->vtx.arrays = (uint8_t) k;
}

/* Z-mask tiles first to first + count marked with mask: a cleared tile's
   depth is the clear value. */
static void
clear_zmask(radeon_t *dev, const uint32_t *pl, uint32_t n)
{
    const uint32_t pitch = ati_regs_stored(&dev->regs, R3D_RB3D_DEPTHPITCH) & PITCH_PIXELS;
    const uint32_t row   = (pitch + ZMASK_TILE - 1) / ZMASK_TILE;
    uint32_t       t;
    uint32_t       end;

    if ((n < 3) || pl[2] || !row)
        return;
    t   = pl[0] / ZMASK_TILE_UNIT;
    end = t + pl[1];
    while (t < end) {
        const uint32_t y     = t / row;
        const uint32_t x     = t % row;
        const uint32_t tiles = MIN(end - t, row - x);

        drew(dev, radeon_gfx3d_clear_depth(dev, (int) (x * ZMASK_TILE), (int) (y * ZMASK_TILE), (int) MIN((x + tiles) * ZMASK_TILE, pitch), (int) ((y + 1) * ZMASK_TILE)));
        t += tiles;
    }
}

int
radeon_3d_packet3(radeon_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    switch (ATI_PM4_T3_OPCODE(hdr)) {
        case OP_DRAW_ATI:
        case OP_DRAW_IMMD:
            /* VTX_FMT, VF_CNTL, the vertices */
            if (count >= 2) {
                const source_t own = { &pl[2], count - 2, NULL, 0 };

                draw(dev, pl[0], pl[1], &own, NULL, 0);
            }
            return 1;
        case OP_DRAW_VBUF:
        case OP_DRAW_INDX:
            /* VTX_FMT, VF_CNTL, DRAW_INDX's indices; LOAD_VBPNTR's arrays */
            if (count >= 2) {
                const source_t arrays = { NULL, 0, dev->vtx.array, dev->vtx.arrays };

                draw(dev, pl[0], pl[1], &arrays, &pl[2], count - 2);
            }
            return 1;
        case OP_RNDR_GEN_INDX:
            /* the vertices' address, their count, VTX_FMT, VF_CNTL, the
               indices: an array of whole vertices */
            if (count >= 4) {
                const uint8_t             size  = (uint8_t) vertex_dwords(pl[2]);
                const struct radeon_array whole = { pl[0], size, size };
                const source_t            array = { NULL, 0, &whole, 1 };

                draw(dev, pl[2], pl[3], &array, &pl[4], count - 4);
            }
            return 1;
        case OP_LOAD_VBPNTR:
            load_arrays(dev, pl, count);
            return 1;
        case OP_CLEAR_ZMASK:
            clear_zmask(dev, pl, count);
            return 1;
        case OP_WAIT_FOR_IDLE:
            return 1;
        default:
            return 0;
    }
}

void
radeon_3d_close(radeon_t *dev)
{
    radeon_gfx3d_close(dev);
    free(dev->vtx.vertex);
    dev->vtx.vertex = NULL;
    dev->vtx.room   = 0;
}

unsigned
radeon_3d_texel_bytes(unsigned format, int *block)
{
    /* TXFORMAT's formats: I8, AI88, RGB332, ARGB1555, RGB565, ARGB4444,
       ARGB8888, RGBA8888, Y8, -, VYUY422, YVYU422, DXT1, -, DXT23,
       DXT45 [1]. */
    static const uint8_t bytes[16] = { 1, 2, 1, 2, 2, 2, 4, 4, 1, 0, 2, 2, 8, 0, 16, 16 };

    *block = (format == 12) || (format == 14) || (format == 15);
    return (format < 16) ? bytes[format] : 0;
}

radeon_level_t
radeon_3d_level(unsigned format, unsigned log2_width, unsigned log2_height, uint32_t tiling, unsigned level)
{
    radeon_level_t l = { 0, 0, RADEON_TILE_LINEAR };
    int            block;
    const unsigned bytes = radeon_3d_texel_bytes(format, &block);

    for (unsigned i = 0;; i++) {
        uint32_t width = 1u << ((log2_width > i) ? (log2_width - i) : 0);
        uint32_t rows  = 1u << ((log2_height > i) ? (log2_height - i) : 0);
        uint32_t row_bytes;
        uint32_t high;

        if (block) {
            width = (width + 3) >> 2;
            rows  = (rows + 3) >> 2;
        }
        row_bytes = width * bytes;
        if ((tiling & 0x04) && (row_bytes >= 256)) {
            l.tiling = RADEON_TILE_MACRO;
            l.pitch  = row_bytes;
            high     = 8;
        } else if (tiling & 0x18) {
            l.tiling = RADEON_TILE_MICRO;
            l.pitch  = (MAX(row_bytes, 16) + 15) & ~15u;
            high     = 2;
        } else {
            l.tiling = RADEON_TILE_LINEAR;
            l.pitch  = (row_bytes + 31) & ~31u;
            high     = 1;
        }
        if (i == level)
            return l;
        l.offset += l.pitch * ((rows + high - 1) & ~(high - 1));
    }
}

/* The engine's state, as the drivers program it. The cache control
   registers read idle: their flushes are done when written. The TCL's
   registers keep what is written; the RV100 has no TCL. */
static const ati_regs_def_t r3d_defs[] = {
    { R3D_PP_MISC,               0, 0xffffffff },
    { R3D_PP_FOG_COLOR,          0, 0xffffffff },
    { R3D_RE_SOLID_COLOR,        0, 0xffffffff },
    { R3D_RB3D_BLENDCNTL,        0, 0xffffffff },
    { R3D_RB3D_DEPTHOFFSET,      0, 0xffffffff },
    { R3D_RB3D_DEPTHPITCH,       0, 0xffffffff },
    { R3D_RB3D_ZSTENCILCNTL,     0, 0xffffffff },
    { R3D_PP_CNTL,               0, 0xffffffff },
    { R3D_RB3D_CNTL,             0, 0xffffffff },
    { R3D_RB3D_COLOROFFSET,      0, 0xffffffff },
    { R3D_RE_WIDTH_HEIGHT,       0, 0xffffffff },
    { R3D_RB3D_COLORPITCH,       0, 0xffffffff },
    { R3D_SE_CNTL,               0, 0xffffffff },
    { R3D_SE_COORD_FMT,          0, 0xffffffff },
    { R3D_PP_TXFILTER(0),        0, 0xffffffff },
    { R3D_PP_TXFORMAT(0),        0, 0xffffffff },
    { R3D_PP_TXOFFSET(0),        0, 0xffffffff },
    { R3D_PP_TXCBLEND(0),        0, 0xffffffff },
    { R3D_PP_TXABLEND(0),        0, 0xffffffff },
    { R3D_PP_TFACTOR(0),         0, 0xffffffff },
    { R3D_PP_TXFILTER(1),        0, 0xffffffff },
    { R3D_PP_TXFORMAT(1),        0, 0xffffffff },
    { R3D_PP_TXOFFSET(1),        0, 0xffffffff },
    { R3D_PP_TXCBLEND(1),        0, 0xffffffff },
    { R3D_PP_TXABLEND(1),        0, 0xffffffff },
    { R3D_PP_TFACTOR(1),         0, 0xffffffff },
    { R3D_PP_TXFILTER(2),        0, 0xffffffff },
    { R3D_PP_TXFORMAT(2),        0, 0xffffffff },
    { R3D_PP_TXOFFSET(2),        0, 0xffffffff },
    { R3D_PP_TXCBLEND(2),        0, 0xffffffff },
    { R3D_PP_TXABLEND(2),        0, 0xffffffff },
    { R3D_PP_TFACTOR(2),         0, 0xffffffff },
    { R3D_RE_STIPPLE_ADDR,       0, 0xffffffff },
    { R3D_RE_STIPPLE_DATA,       0, 0xffffffff },
    { R3D_RE_LINE_PATTERN,       0, 0xffffffff },
    { R3D_RE_LINE_STATE,         0, 0xffffffff },
    { R3D_SCISSOR_TL(0),         0, 0xffffffff },
    { R3D_SCISSOR_BR(0),         0, 0xffffffff },
    { R3D_SCISSOR_TL(1),         0, 0xffffffff },
    { R3D_SCISSOR_BR(1),         0, 0xffffffff },
    { R3D_SCISSOR_TL(2),         0, 0xffffffff },
    { R3D_SCISSOR_BR(2),         0, 0xffffffff },
    { R3D_PP_LUM_MATRIX,         0, 0xffffffff },
    { R3D_PP_TEX_SIZE(0),        0, 0xffffffff },
    { R3D_PP_TEX_PITCH(0),       0, 0xffffffff },
    { R3D_PP_TEX_SIZE(1),        0, 0xffffffff },
    { R3D_PP_TEX_PITCH(1),       0, 0xffffffff },
    { R3D_PP_TEX_SIZE(2),        0, 0xffffffff },
    { R3D_PP_TEX_PITCH(2),       0, 0xffffffff },
    { R3D_PP_CUBIC_FACES(0),     0, 0xffffffff },
    { R3D_PP_CUBIC_FACES(1),     0, 0xffffffff },
    { R3D_PP_CUBIC_FACES(2),     0, 0xffffffff },
    { R3D_PP_BORDER_COLOR(0),    0, 0xffffffff },
    { R3D_PP_BORDER_COLOR(1),    0, 0xffffffff },
    { R3D_PP_BORDER_COLOR(2),    0, 0xffffffff },
    { R3D_PP_ROT_MATRIX_0,       0, 0xffffffff },
    { R3D_PP_ROT_MATRIX_1,       0, 0xffffffff },
    { R3D_RB3D_STENCILREFMASK,   0, 0xffffffff },
    { R3D_RB3D_ROPCNTL,          0, 0xffffffff },
    { R3D_RB3D_PLANEMASK,        0, 0xffffffff },
    { R3D_SE_VPORT_XSCALE,       0, 0xffffffff },
    { R3D_SE_VPORT_XOFFSET,      0, 0xffffffff },
    { R3D_SE_VPORT_YSCALE,       0, 0xffffffff },
    { R3D_SE_VPORT_YOFFSET,      0, 0xffffffff },
    { R3D_SE_VPORT_ZSCALE,       0, 0xffffffff },
    { R3D_SE_VPORT_ZOFFSET,      0, 0xffffffff },
    { R3D_SE_ZBIAS_FACTOR,       0, 0xffffffff },
    { R3D_SE_ZBIAS_CONSTANT,     0, 0xffffffff },
    { R3D_SE_LINE_WIDTH,         0, 0xffffffff },
    { R3D_SE_VTX_FMT,            0, 0xffffffff },
    { R3D_SE_VF_CNTL,            0, 0xffffffff },
    { R3D_SE_CNTL_STATUS,        0, 0xffffffff },
    { R3D_RE_TOP_LEFT,           0, 0xffffffff },
    { R3D_RE_MISC,               0, 0xffffffff },
    { R3D_AUX_SCISSOR_CNTL,      0, 0xffffffff },
    { R3D_RB3D_DEPTHCLEARVALUE,  0, 0xffffffff },
    { R3D_RB3D_ZMASKOFFSET,      0, 0xffffffff },
    { R3D_RB3D_ZCACHE_MODE,      0, 0xffffffff },
    { R3D_RB3D_ZCACHE_CTLSTAT,   0, 0          },
    { R3D_RB3D_DSTCACHE_MODE,    0, 0xffffffff },
    { R3D_RB3D_DSTCACHE_CTLSTAT, 0, 0          },
    { R3D_RB3D_ZPASS_DATA,       0, 0xffffffff },
    { R3D_RB3D_ZPASS_ADDR,       0, 0xffffffff },
};

/* The TCL block's registers: its vector and scalar ports, its matrices
   and lights, kept as written. */
static int
tcl_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    *val = ati_regs_stored(regs, off);
    return 1;
}

static int
tcl_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_regs_store(regs, off, val, mask);
    return 1;
}

static const ati_regs_block_t r3d_blocks[] = {
    { R3D_SE_TCL_FIRST, R3D_SE_TCL_LAST, tcl_read, tcl_write },
};

const ati_regs_table_t radeon_3d_regs = {
    r3d_blocks, sizeof(r3d_blocks) / sizeof(r3d_blocks[0]), r3d_defs, sizeof(r3d_defs) / sizeof(r3d_defs[0])
};
