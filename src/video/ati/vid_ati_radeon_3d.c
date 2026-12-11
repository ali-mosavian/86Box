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
 *          The Z bias adds SE_ZBIAS_CONSTANT to the depth of each
 *          primitive whose kind's enable is set; SE_ZBIAS_FACTOR times a
 *          triangle's depth slope is gfx3d's (vid_ati_radeon_gfx3d.c), so
 *          a face drawn as its edges or corners takes the constant alone.
 *
 *          A TCL draw (VF_CNTL's TCL_ENABLE) takes its vertices through
 *          the TCL (vid_ati_radeon_tcl.c) into clip space first, then
 *          into the setup engine; a primitive wholly outside one of the
 *          TCL's planes is dropped, as is a triangle the TCL culls by its
 *          winding, one across a plane that cuts is cut there, and a cut
 *          triangle goes on as the polygon left, its parts shaded by the
 *          triangle's provoking vertex. A triangle facing back, by the
 *          TCL's winding, takes the colours the TCL lit for its back
 *          (LIGHT_TWOSIDE; else the front's) [11].
 *
 *          Packets:
 *          - 3D_DRAW_IMMD (29h): VTX_FMT, VF_CNTL, then the vertices
 *            [2]. Catalyst 6.2's Windows 98 OpenGL driver draws with
 *            25h, laid out the same (trace); its Direct3D driver with
 *            29h.
 *          - 3D_CLEAR_ZMASK (32h): the first entry, the entries and the
 *            mask, the entries numbered along the rows of the depth
 *            pitch, each a block of tiles as the chip has them (its
 *            zmask: a 16x16 tile on the RV100, two 8x8 tiles on the
 *            R100) [2]. A tile whose state bits in the mask are clear is
 *            cleared, which reads it as RB3D_DEPTHCLEARVALUE: its depth
 *            is filled with it at the packet (modelled; the Z-mask RAM
 *            and the compressed tiles are not). Catalyst 6.2 clears
 *            512x384 with 768 tiles and 800x600 at a pitch of 832 with
 *            1976, and sends a mask of FFFFFFFFh over a whole buffer
 *            too, which leaves its depth; the R100's 7189 driver clears
 *            512x384 with 1536 entries and a mask of 3FC03FC0h, HiZ data
 *            with the state bits clear (traces).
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
 *          - Without the CP: SE_VTX_FMT, SE_VF_CNTL with WALK 3, then
 *            each vertex dword to SE_PORT_DATA0, a draw as 29h's [8].
 *
 *          Textures lie as Catalyst lays them out (traces): the levels
 *          one after another from TXOFFSET, a level macro tiled while
 *          TXOFFSET's MACRO_TILE is set and its rows are 256 bytes or
 *          more (micro tiles in macro tiles with MICRO_TILE too, as the
 *          2D engine's DST_TILE 3 uploads them), else micro tiled while
 *          MICRO_TILE is set, else linear; a tiled row at least 16
 *          bytes, a linear row a multiple of 32 [3]; the rows a whole
 *          number of tiles high. A compressed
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
 *              (radeon_cp_dispatch_clear's R100 and RV100 Z-mask clears
 *              and the R100's mask bits) and r100d.h (the packets).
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
 *          [5] Linux commit d524c813 "drm: radeon hyperz support.."
 *              (Roland Scheidegger, Stephane Marchesin; Dave Airlie,
 *              2005): RB3D_DEPTHCLEARVALUE at 3230h, ZMASKOFFSET moved
 *              from 1C34h to 3234h.
 *
 *          [6] Mesa, src/mesa/drivers/dri/radeon/radeon_state_init.c
 *              (RE_MISC) and radeon_state.c (radeonPolygonStipple);
 *              atioglxx.dll of ATI's XP driver 6.13.3276, its OpenGL
 *              driver, decompiled (its state emit and glBitmap).
 *
 *          [7] Linux radeon driver, drivers/gpu/drm/radeon/r100.c
 *              (r100_cs_track_check: PRIM_WALK 1 to 3 valid, 0 refused).
 *
 *          [8] xf86-video-ati 6.9.0, src/radeon_exa_render.c
 *              (RadeonCompositeTile without the CP: SE_VF_CNTL, then
 *              each vertex dword to SE_PORT_DATA0).
 *
 *          [9] Mesa, src/mesa/drivers/dri/radeon/radeon_state_init.c
 *              (SE_CNTL_STATUS VC_32BIT_SWAP on a big-endian host, whose
 *              DMA vertex arrays radeon_ioctl.c's radeonEmitAOS points
 *              the vertex fetch at).
 *
 *          [10] radeontool register dumps of an RV100 (1002:053A) after
 *              POST, Launchpad bug 272991,
 *              https://bugs.launchpad.net/ubuntu/+source/
 *              xserver-xorg-video-ati/+bug/272991.
 *
 *          [11] M. Segal, K. Akeley, "The OpenGL Graphics System: A
 *              Specification", version 1.2.1, 1999, 2.13.1: a polygon's
 *              facing picks its front or back colours, a point's or a
 *              line's are the front's.
 *
 *          [12] ati3d1ag.dll of ATI's XP driver 6.13.3276, decompiled:
 *              SetupFogTable and Rad1SetRenderStateToHw (the fog
 *              table's load).
 *
 *          [13] Mesa, src/mesa/drivers/dri/radeon/radeon_state_init.c
 *              and radeon_context.c (r100_emit_query_finish): an
 *              occlusion query's 0 to RB3D_ZPASS_DATA and the address
 *              of its next dword to RB3D_ZPASS_ADDR; Linux
 *              drivers/gpu/drm/radeon/r100.c relocates that address.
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

/* A vertex field: the format bits that carry it, a flag or a count, its
   dwords each, and where it goes. */
typedef enum field_kind_t {
    F_Z,
    F_W,
    F_WEIGHT,
    F_POS1,
    F_NORMAL,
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
    uint8_t  at; /* its coordinate set, its normal (0 N0, 1 N1), or its first component of the secondary position */
} field_t;

/* The fields after X and Y, in the order a vertex holds them [1]: each
   set's Q after its S and T; the blend weights after the position (XP
   Direct3D trace); the TCL's secondary inputs after the colours (the
   Direct3D drivers' tweening arrays, traces). */
static const field_t fields[] = {
    { VF_Z,          1, F_Z,       0 },
    { VF_W0,         1, F_W,       0 },
    { VF_WEIGHT_CNT, 1, F_WEIGHT,  0 },
    { VF_N0,         3, F_NORMAL,  0 },
    { VF_FPCOLOR,    3, F_FPCOLOR, 0 },
    { VF_FPALPHA,    1, F_FPALPHA, 0 },
    { VF_PKCOLOR,    1, F_PKCOLOR, 0 },
    { VF_FPSPEC,     3, F_FPSPEC,  0 },
    { VF_FPFOG,      1, F_FPFOG,   0 },
    { VF_PKSPEC,     1, F_PKSPEC,  0 },
    { VF_ST0,        2, F_ST,      0 },
    { VF_Q0,         1, F_Q,       0 },
    { VF_ST1,        2, F_ST,      1 },
    { VF_Q1,         1, F_Q,       1 },
    { VF_ST2,        2, F_ST,      2 },
    { VF_Q2,         1, F_Q,       2 },
    { VF_ST3,        2, F_ST,      3 },
    { VF_Q3,         1, F_Q,       3 },
    { VF_XY1,        2, F_POS1,    0 },
    { VF_Z1,         1, F_POS1,    2 },
    { VF_W1,         1, F_POS1,    3 },
    { VF_N1,         3, F_NORMAL,  1 },
};

/* How many of field f a vertex of format fmt holds: its bits' value
   counted from their lowest, 0 or 1 for a flag. */
static unsigned
field_count(const field_t *f, uint32_t fmt)
{
    return (fmt & f->bit) / (f->bit & (0u - f->bit));
}

/* The dwords of a vertex of format fmt. */
static uint32_t
vertex_dwords(uint32_t fmt)
{
    uint32_t n = 2;

    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
        n += field_count(&fields[i], fmt) * fields[i].dwords;
    return n;
}

static float
as_float(uint32_t v)
{
    float f;

    memcpy(&f, &v, sizeof(f));
    return f;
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
   (modelled), no W or W1 1, no Q 1; its weights those it carries, the
   others those the last vertex that carried them gave, kept in weight
   (traces: ATI's Direct3D drivers set the tween factor by a draw of one
   weight). */
static void
decode(uint32_t fmt, int rgba, const uint32_t *d, radeon_vertex_t *v, float *w, float *weight)
{
    memset(v, 0, sizeof(*v));
    v->x = as_float(d[0]);
    v->y = as_float(d[1]);
    d += 2;
    *w         = 1.0f;
    v->pos1[3] = 1.0f;
    v->fog     = -1.0f;
    for (unsigned k = 0; k < 4; k++)
        v->color[k] = 255.0f;
    for (unsigned s = 0; s < R3D_COORD_SETS; s++)
        v->st[s][2] = 1.0f;
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        const field_t *f = &fields[i];
        const unsigned n = field_count(f, fmt);

        if (!n)
            continue;
        switch (f->kind) {
            case F_Z:
                v->z = as_float(d[0]);
                break;
            case F_W:
                *w = as_float(d[0]);
                break;
            case F_WEIGHT:
                for (unsigned k = 0; (k < n) && (k < RADEON_TCL_BLENDS); k++)
                    weight[k] = as_float(d[k]);
                break;
            case F_POS1:
                for (unsigned k = 0; k < f->dwords; k++)
                    v->pos1[f->at + k] = as_float(d[k]);
                break;
            case F_NORMAL:
                for (unsigned k = 0; k < 3; k++)
                    (f->at ? v->normal1 : v->normal)[k] = as_float(d[k]);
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
                v->st[f->at][0] = as_float(d[0]);
                v->st[f->at][1] = as_float(d[1]);
                break;
            case F_Q:
                v->st[f->at][2] = as_float(d[0]);
                break;
            default:
                break;
        }
        d += n * f->dwords;
    }
    memcpy(v->weight, weight, sizeof(v->weight));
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
        v->x = v->x * radeon_reg_float(dev, R3D_SE_VPORT_XSCALE) + radeon_reg_float(dev, R3D_SE_VPORT_XOFFSET);
        v->y = v->y * radeon_reg_float(dev, R3D_SE_VPORT_YSCALE) + radeon_reg_float(dev, R3D_SE_VPORT_YOFFSET);
    }
    if (se & SE_VPORT_Z)
        v->z = v->z * radeon_reg_float(dev, R3D_SE_VPORT_ZSCALE) + radeon_reg_float(dev, R3D_SE_VPORT_ZOFFSET);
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

/* The provoking vertex of a primitive of n: SE_CNTL's FLAT_SHADE_VTX, 3
   the last. */
static unsigned
provoking(const radeon_t *dev, unsigned n)
{
    const unsigned vtx = (ati_regs_stored(&dev->regs, R3D_SE_CNTL) >> SE_FLAT_VTX_SHIFT) & 3;

    return (vtx >= n) ? (n - 1) : vtx;
}

/* What shading leaves of a primitive's vertices, provoke its provoking
   vertex: a flat group takes that vertex's values, a solid one
   RE_SOLID_COLOR's. */
static void
shade(const radeon_t *dev, radeon_vertex_t *v, unsigned n, const radeon_vertex_t *provoke)
{
    const uint32_t        se = ati_regs_stored(&dev->regs, R3D_SE_CNTL);
    const radeon_vertex_t p  = *provoke;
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

/* The Z bias the setup engine adds to a primitive while its kind's enable
   (SE_ZBIAS_POINT, _LINE or _TRI) is set: SE_ZBIAS_CONSTANT. */
static float
zbias(const radeon_t *dev, uint32_t enable)
{
    if (!(ati_regs_stored(&dev->regs, R3D_SE_CNTL) & enable))
        return 0.0f;
    return radeon_reg_float(dev, R3D_SE_ZBIAS_CONSTANT);
}

static void
biased(const radeon_t *dev, radeon_vertex_t *v, unsigned n, uint32_t enable)
{
    const float b = zbias(dev, enable);

    for (unsigned i = 0; i < n; i++)
        v[i].z += b;
}

/* The pipeline's work on the engines' time line. */
static void
drew(radeon_t *dev, gfx3d_coverage_t work)
{
    radeon_engine_draw(dev, RADEON_ENGINE_3D, work);
}

/* A convex polygon of n set-up vertices, provoke its provoking vertex,
   through the face modes and culling: a triangle, or a TCL triangle as
   its cut left it. It winds as its fan from its first vertex does, and
   draws its corners, its edges, or that fan. */
static void
polygon(radeon_t *dev, radeon_vertex_t *v, unsigned n, const radeon_vertex_t *provoke)
{
    const uint32_t se   = ati_regs_stored(&dev->regs, R3D_SE_CNTL);
    float          area = 0.0f;
    int            front;
    unsigned       mode;

    for (unsigned i = 1; (i + 1) < n; i++)
        area += (v[i].x - v[0].x) * (v[i + 1].y - v[0].y) - (v[i + 1].x - v[0].x) * (v[i].y - v[0].y);
    front = (se & SE_FFACE_CULL_CCW) ? (area < 0.0f) : (area > 0.0f);
    mode  = (se >> (front ? SE_FFACE_SHIFT : SE_BFACE_SHIFT)) & 3;
    shade(dev, v, n, provoke);
    biased(dev, v, n, SE_ZBIAS_TRI);
    switch (mode) {
        case 0:
            break;
        case 1:
            for (unsigned i = 0; i < n; i++)
                drew(dev, radeon_gfx3d_point(dev, &v[i]));
            break;
        case 2:
            for (unsigned i = 0; i < n; i++)
                drew(dev, radeon_gfx3d_line(dev, &v[i], &v[(i + 1) % n]));
            break;
        default:
            for (unsigned i = 1; (i + 1) < n; i++)
                drew(dev, radeon_gfx3d_triangle(dev, &v[0], &v[i], &v[i + 1]));
            break;
    }
}

static void
line(radeon_t *dev, radeon_vertex_t l[2], const radeon_vertex_t *provoke)
{
    shade(dev, l, 2, provoke);
    biased(dev, l, 2, SE_ZBIAS_LINE);
    drew(dev, radeon_gfx3d_line(dev, &l[0], &l[1]));
}

static void
point(radeon_t *dev, radeon_vertex_t *p)
{
    biased(dev, p, 1, SE_ZBIAS_POINT);
    drew(dev, radeon_gfx3d_point(dev, p));
}

/* A primitive of n set-up vertices: 1 a point, 2 a line, 3 a triangle. */
static void
shape(radeon_t *dev, radeon_vertex_t *v, unsigned n)
{
    if (n == 3)
        polygon(dev, v, 3, &v[provoking(dev, 3)]);
    else if (n == 2)
        line(dev, v, &v[provoking(dev, 2)]);
    else
        point(dev, v);
}

/* The corner of three opposite their longest edge: a right triangle's
   right angle. */
static unsigned
right_angle(const radeon_vertex_t *c)
{
    unsigned corner  = 0;
    float    longest = -1.0f;

    for (unsigned i = 0; i < 3; i++) {
        const radeon_vertex_t *a    = &c[(i + 1) % 3];
        const radeon_vertex_t *b    = &c[(i + 2) % 3];
        const float            edge = (a->x - b->x) * (a->x - b->x) + (a->y - b->y) * (a->y - b->y);

        if (edge > longest) {
            longest = edge;
            corner  = i;
        }
    }
    return corner;
}

/* A rectangle of three corners in any order: the fourth mirrors the
   right angle across the edge opposite it, every attribute alike, as a
   plane through the three gives it. The drivers list the corners in
   different orders: the DRM's clears (x1, y1), (x1, y2), (x2, y2), the
   XP in-box driver's (x2, y1), (x1, y1), (x1, y2), the 7189 GL
   driver's Z clear (x1, y1), (x1, y2), (x2, y1) (traces). The second
   triangle winds as the first. */
static void
rectangle(radeon_t *dev, const radeon_vertex_t *c)
{
    const unsigned  r = right_angle(c);
    const float    *a = (const float *) &c[(r + 1) % 3];
    const float    *b = (const float *) &c[(r + 2) % 3];
    const float    *e = (const float *) &c[r];
    radeon_vertex_t t[3];
    radeon_vertex_t d;
    float          *o = (float *) &d;

    for (unsigned k = 0; k < sizeof(radeon_vertex_t) / sizeof(float); k++)
        o[k] = a[k] + b[k] - e[k];
    t[0] = c[0];
    t[1] = c[1];
    t[2] = c[2];
    shape(dev, t, 3);
    t[0] = c[(r + 2) % 3];
    t[1] = c[(r + 1) % 3];
    t[2] = d;
    shape(dev, t, 3);
}

/* A draw's vertices as the setup engine takes them, and for a TCL draw
   the clip space ones they came from, with their outcodes. */
typedef struct batch_t {
    radeon_vertex_t            *vertex;
    const radeon_tcl_t         *tcl; /* NULL: no TCL */
    const radeon_clip_vertex_t *clip;
    const uint32_t             *code;
} batch_t;

/* The setup engine's vertex of the TCL's c. */
static void
set_up(const radeon_t *dev, const radeon_clip_vertex_t *c, radeon_vertex_t *v)
{
    *v   = c->v;
    v->x = c->pos[0];
    v->y = c->pos[1];
    v->z = c->pos[2];
    transform(dev, v, c->pos[3]);
}

/* A TCL primitive across a plane that cuts, facing front or not: cut in
   clip space, then set up, each part shaded by the whole primitive's
   provoking vertex. */
static void
cut(radeon_t *dev, const batch_t *b, const uint32_t *at, unsigned n, int front)
{
    const unsigned       p = provoking(dev, n);
    radeon_clip_vertex_t in[3];
    radeon_clip_vertex_t out[3 + RADEON_TCL_PLANES];
    radeon_vertex_t      v[3 + RADEON_TCL_PLANES];
    radeon_vertex_t      provoke = b->vertex[at[p]];
    unsigned             m;

    radeon_tcl_face(front, &b->clip[at[p]], &provoke);
    for (unsigned k = 0; k < n; k++) {
        in[k] = b->clip[at[k]];
        radeon_tcl_face(front, &in[k], &in[k].v);
    }
    m = radeon_tcl_clip(b->tcl, in, n, out);
    for (unsigned k = 0; k < m; k++)
        set_up(dev, &out[k], &v[k]);
    if ((n == 2) && (m == 2))
        line(dev, v, &provoke);
    else if ((n == 3) && (m >= 3))
        polygon(dev, v, m, &provoke);
}

/* A primitive of n of the batch's vertices, at at (1 a point, 2 a line,
   3 a triangle). A TCL draw's is dropped wholly outside one of the TCL's
   planes or, a triangle, when the TCL culls it, and cut across a plane
   that cuts; a back-facing triangle takes the colours the TCL lit for
   its back, a point or a line faces front (GL 1.2.1 2.13.1 [11]). */
static void
primitive(radeon_t *dev, const batch_t *b, const uint32_t *at, unsigned n)
{
    radeon_vertex_t t[3];
    int             front = 1;

    if (b->tcl) {
        uint32_t any = 0, all = ~0u;

        for (unsigned k = 0; k < n; k++) {
            any |= b->code[at[k]];
            all &= b->code[at[k]];
        }
        if (all)
            return;
        if (n == 3) {
            front = radeon_tcl_front(b->tcl, &b->clip[at[0]], &b->clip[at[1]], &b->clip[at[2]]);
            if (radeon_tcl_culled(b->tcl, front))
                return;
        }
        if (any & ~RADEON_TCL_DISCARD) {
            cut(dev, b, at, n, front);
            return;
        }
    }
    for (unsigned k = 0; k < n; k++) {
        t[k] = b->vertex[at[k]];
        if (b->tcl)
            radeon_tcl_face(front, &b->clip[at[k]], &t[k]);
    }
    shape(dev, t, n);
}

/* Primitive type prim over n vertices (SE_VF_CNTL PRIM_TYPE [1]):
   1 points, 2 line list, 3 line strip, 4 triangle list, 5 fan, 6 strip,
   8 rectangle list. A strip's odd triangles keep its winding. A TCL
   draw's rectangles are not cut (not modelled). */
static void
assemble(radeon_t *dev, const batch_t *b, unsigned prim, uint32_t n)
{
    uint32_t at[3];

    switch (prim) {
        case 1:
            for (uint32_t i = 0; i < n; i++) {
                at[0] = i;
                primitive(dev, b, at, 1);
            }
            break;
        case 2:
        case 3:
            for (uint32_t i = 0; (i + 1) < n; i += (prim == 2) ? 2 : 1) {
                at[0] = i;
                at[1] = i + 1;
                primitive(dev, b, at, 2);
            }
            break;
        case 4:
            for (uint32_t i = 0; (i + 2) < n; i += 3) {
                at[0] = i;
                at[1] = i + 1;
                at[2] = i + 2;
                primitive(dev, b, at, 3);
            }
            break;
        case 5:
            for (uint32_t i = 1; (i + 1) < n; i++) {
                at[0] = 0;
                at[1] = i;
                at[2] = i + 1;
                primitive(dev, b, at, 3);
            }
            break;
        case 6:
            for (uint32_t i = 0; (i + 2) < n; i++) {
                at[0] = i + (i & 1);
                at[1] = i + 1 - (i & 1);
                at[2] = i + 2;
                primitive(dev, b, at, 3);
            }
            break;
        case 8:
            for (uint32_t i = 0; (i + 2) < n; i += 3)
                rectangle(dev, &b->vertex[i]);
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
   the arrays do not give read 0 (modelled). Dwords read from memory
   are swapped by SE_CNTL_STATUS's VC_SWAP, as a big-endian host's
   arrays need [9]; the packet's own came through the CP's swap. */
static int
fetch(radeon_t *dev, const source_t *src, uint32_t index, uint32_t size, uint32_t *d)
{
    const unsigned swap = ati_regs_stored(&dev->regs, R3D_SE_CNTL_STATUS) & SE_VC_SWAP;
    uint32_t       at   = 0;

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
    for (uint32_t i = 0; i < at; i++)
        d[i] = radeon_mc_swap(d[i], swap);
    return 1;
}

/* Room for count vertices. */
static int
room(radeon_t *dev, uint32_t count)
{
    void *v, *c, *k;

    if (count <= dev->vtx.room)
        return 1;
    v = realloc(dev->vtx.vertex, count * sizeof(radeon_vertex_t));
    if (v)
        dev->vtx.vertex = v;
    c = realloc(dev->vtx.clip, count * sizeof(radeon_clip_vertex_t));
    if (c)
        dev->vtx.clip = c;
    k = realloc(dev->vtx.code, count * sizeof(uint32_t));
    if (k)
        dev->vtx.code = k;
    if (!v || !c || !k)
        return 0;
    dev->vtx.room = count;
    return 1;
}

/* A draw of VF_CNTL's count of vertices of format fmt from src, walking
   up from vertex 0, or by the 16-bit indices at idx, two a dword, the
   first in the low half [1][2]. As many as can be read draw. PRIM_WALK
   0 draws nothing: no walk 0 is valid [7]. A TCL draw goes through the
   TCL first; on a chip without one it draws nothing (not modelled
   further). */
static void
draw(radeon_t *dev, uint32_t fmt, uint32_t cntl, const source_t *src, const uint32_t *idx, uint32_t idx_dwords)
{
    const uint32_t size    = vertex_dwords(fmt);
    const unsigned walk    = (cntl >> VF_WALK_SHIFT) & 3;
    const int      indexed = walk == VF_WALK_IND;
    const int      tcl     = !!(cntl & VF_TCL);
    uint32_t       count   = cntl >> VF_NUM_SHIFT;
    uint32_t       d[VERTEX_DWORDS];
    radeon_tcl_t   work;
    batch_t        b;
    uint32_t       i;

    if (indexed)
        count = MIN(count, idx_dwords * 2);
    if (!walk || !count || (tcl && !dev->chip->tcl) || (size > VERTEX_DWORDS) || !room(dev, count) || !radeon_gfx3d_begin(dev))
        return;
    if (tcl)
        radeon_tcl_begin(dev, &work);
    for (i = 0; i < count; i++) {
        const uint32_t   index = indexed ? ((idx[i >> 1] >> (16 * (i & 1))) & 0xffff) : i;
        radeon_vertex_t *v     = &dev->vtx.vertex[i];
        float            w;

        if (!fetch(dev, src, index, size, d))
            break;
        decode(fmt, !!(cntl & VF_COLOR_RGBA), d, v, &w, dev->vtx.weight);
        if (!tcl) {
            transform(dev, v, w);
            continue;
        }
        dev->vtx.code[i] = radeon_tcl_vertex(&work, v, w, &dev->vtx.clip[i]);
        set_up(dev, &dev->vtx.clip[i], v);
    }
    b.vertex = dev->vtx.vertex;
    b.tcl    = tcl ? &work : NULL;
    b.clip   = dev->vtx.clip;
    b.code   = dev->vtx.code;
    assemble(dev, &b, cntl & VF_PRIM_MASK, i);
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

/* The tiles of mask's entry that it clears: bit k for tile k. */
static unsigned
zmask_cleared(const radeon_zmask_t *z, uint32_t mask)
{
    unsigned cleared = 0;

    for (unsigned k = 0; k < z->tiles; k++)
        if (!((mask >> (k * (32 / z->tiles))) & z->keep))
            cleared |= 1u << k;
    return cleared;
}

/* The depth of entry row y from left to right cleared. */
static void
clear_span(radeon_t *dev, const radeon_zmask_t *z, uint32_t pitch, uint32_t y, uint32_t left, uint32_t right)
{
    drew(dev, radeon_gfx3d_clear_depth(dev, (int) left, (int) (y * z->height), (int) MIN(right, pitch), (int) ((y + 1) * z->height)));
}

/* Z-mask entries first to first + count set to mask: a cleared tile's
   depth is the clear value. A run of wholly cleared entries clears as
   one. */
static void
clear_zmask(radeon_t *dev, const uint32_t *pl, uint32_t n)
{
    const radeon_zmask_t *z     = &dev->chip->zmask;
    const uint32_t        pitch = ati_regs_stored(&dev->regs, R3D_RB3D_DEPTHPITCH) & PITCH_PIXELS;
    const uint32_t        row   = (pitch + z->width - 1) / z->width;
    const uint32_t        tile  = z->width / z->tiles;
    unsigned              cleared;
    uint32_t              e;
    uint32_t              end;

    if ((n < 3) || !row || !(cleared = zmask_cleared(z, pl[2])))
        return;
    e   = pl[0] / z->first;
    end = e + pl[1];
    while (e < end) {
        const uint32_t y   = e / row;
        const uint32_t x   = e % row;
        const uint32_t run = MIN(end - e, row - x);

        if (cleared == ((1u << z->tiles) - 1))
            clear_span(dev, z, pitch, y, x * z->width, (x + run) * z->width);
        else
            for (uint32_t i = x; i < (x + run); i++)
                for (unsigned k = 0; k < z->tiles; k++)
                    if (cleared & (1u << k))
                        clear_span(dev, z, pitch, y, i * z->width + k * tile, i * z->width + (k + 1) * tile);
        e += run;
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
            /* the vertices' address, the highest index (the DRM
               checker's bound, Linux r100.c r100_packet3_check; Mesa
               7.7.1 sends 0 and draws, so not a limit), VTX_FMT,
               VF_CNTL, the indices: an array of whole vertices */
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
    free(dev->vtx.clip);
    free(dev->vtx.code);
    free(dev->vtx.port.dword);
    dev->vtx.port.dword = NULL;
    dev->vtx.port.room  = 0;
    dev->vtx.port.want  = 0;
    dev->vtx.vertex     = NULL;
    dev->vtx.clip       = NULL;
    dev->vtx.code       = NULL;
    dev->vtx.room       = 0;
}

unsigned
radeon_3d_texel_bytes(unsigned format, int *block)
{
    /* TXFORMAT's formats: I8, AI88, RGB332, ARGB1555, RGB565, ARGB4444,
       ARGB8888, RGBA8888, Y8, -, VYUY422, YVYU422, DXT1, -, DXT23,
       DXT45, SHADOW16, SHADOW32, DUDV88, LDUDV655 [1], and 20, Mesa's
       LDUDUV8888, under which ATI's XP driver keeps 2-byte V8U8 texels
       (traces), and 21, its L6V5U5 (its surface table). */
    static const uint8_t bytes[] = { 1, 2, 1, 2, 2, 2, 4, 4, 1, 0, 2, 2, 8, 0, 16, 16, 2, 4, 2, 2, 2, 2 };

    *block = (format == 12) || (format == 14) || (format == 15);
    return (format < sizeof(bytes)) ? bytes[format] : 0;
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
            l.tiling = (tiling & 0x18) ? RADEON_TILE_MACRO_MICRO : RADEON_TILE_MACRO;
            l.pitch  = row_bytes;
            high     = (tiling & 0x18) ? 16 : 8;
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

/* Registers at a second address, one register at both (inferred):

   - RB3D_DEPTHCLEARVALUE and RB3D_ZMASKOFFSET at 1C30h and 1C34h, after
     RB3D_ZSTENCILCNTL in the context block. The R100's 7189 GL driver
     writes its clear value only there (1C30h FFFFh with every state
     block, 3230h never) and Catalyst 6.2 to both alike (traces); the DRM
     had ZMASKOFFSET at 1C34h until HyperZ moved it to 3234h [5].
   - RE_MISC at 1CC4h, before RE_STIPPLE_ADDR: ATI's XP OpenGL driver
     writes the stipple's offsets and bit order only there, the two in
     one packet, and Mesa only at 26C4h [6]; each packs its rows for the
     big bit order it sets. */
static const struct {
    uint32_t from;
    uint32_t last;
    uint32_t to;
} aliases[] = {
    { R3D_RB3D_CLEAR_ALIAS, R3D_RB3D_CLEAR_ALIAS_LAST, R3D_RB3D_DEPTHCLEARVALUE },
    { R3D_RE_MISC_ALIAS,    R3D_RE_MISC_ALIAS,         R3D_RE_MISC              },
};

static uint32_t
alias_of(uint32_t off)
{
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++)
        if ((off >= aliases[i].from) && (off <= aliases[i].last))
            return off - aliases[i].from + aliases[i].to;
    return off;
}

static int
alias_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    *val = ati_regs_stored(regs, alias_of(off));
    return 1;
}

static int
alias_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_regs_store(regs, alias_of(off), val, mask);
    return 1;
}

/* A RAM loaded through an index register and the data register after
   it: the index is the word the data writes next, each write moving it
   on; the data reads 0 (modelled). The polygon stipple's 32 rows,
   RE_STIPPLE_ADDR [4:0]: ATI's Direct3D driver loads them from 0 a
   write each, its OpenGL driver and the DRM [2] in one burst to the
   port. The fog table's 256 entries at 1D50h and 1D54h, [7:0] each:
   ATI's XP Direct3D driver writes index 0, then each entry a write
   [12], as the Rage 128 SDK loads that chip's FOG_TABLE_INDEX and
   FOG_TABLE_DATA ("Setting 3D Render States"). */
typedef struct ram_t {
    uint32_t *words;
    unsigned  n; /* a power of two */
    uint8_t  *addr;
} ram_t;

static ram_t
ram_of(radeon_t *dev, uint32_t off)
{
    if ((off & ~4u) == R3D_RE_STIPPLE_ADDR)
        return (ram_t) { dev->stipple, 32, &dev->stipple_addr };
    return (ram_t) { dev->fog_table, 256, &dev->fog_table_addr };
}

static int
ram_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    const ram_t r = ram_of((radeon_t *) regs->priv, off);

    *val = (off & 4) ? 0 : *r.addr;
    return 1;
}

static int
ram_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    const ram_t r    = ram_of((radeon_t *) regs->priv, off);
    uint32_t   *word = &r.words[*r.addr];

    if (!(off & 4)) {
        if (mask & (r.n - 1))
            *r.addr = val & (r.n - 1);
        return 1;
    }
    *word   = (*word & ~mask) | (val & mask);
    *r.addr = (*r.addr + 1) & (r.n - 1);
    return 1;
}

/* MMIO draws [8]: SE_VF_CNTL with WALK 3 starts a draw of its count of
   SE_VTX_FMT's vertices, their dwords written to SE_PORT_DATA0 one
   after another, and it draws at the last. Another SE_VF_CNTL drops a
   draw not yet whole. SE_VF_CNTL's other walks start nothing, and the
   port holds nothing to read (modelled). */
static void
port_start(radeon_t *dev, uint32_t cntl)
{
    const uint32_t size  = vertex_dwords(ati_regs_stored(&dev->regs, R3D_SE_VTX_FMT));
    const uint32_t want  = (cntl >> VF_NUM_SHIFT) * size;
    uint32_t      *dword = dev->vtx.port.dword;

    dev->vtx.port.at   = 0;
    dev->vtx.port.want = 0;
    if ((((cntl >> VF_WALK_SHIFT) & 3) != VF_WALK_DATA) || (size > VERTEX_DWORDS))
        return;
    if (want > dev->vtx.port.room) {
        if (!(dword = realloc(dword, want * 4)))
            return;
        dev->vtx.port.dword = dword;
        dev->vtx.port.room  = want;
    }
    dev->vtx.port.want = want;
}

static void
port_data(radeon_t *dev, uint32_t val)
{
    const source_t own = { dev->vtx.port.dword, dev->vtx.port.want, NULL, 0 };

    if (dev->vtx.port.at >= dev->vtx.port.want)
        return;
    dev->vtx.port.dword[dev->vtx.port.at++] = val;
    if (dev->vtx.port.at == dev->vtx.port.want)
        draw(dev, ati_regs_stored(&dev->regs, R3D_SE_VTX_FMT), ati_regs_stored(&dev->regs, R3D_SE_VF_CNTL), &own, NULL, 0);
}

static int
port_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    if (off == R3D_SE_PORT_DATA0) {
        port_data(dev, val);
        return 1;
    }
    ati_regs_store(regs, off, val, mask);
    port_start(dev, ati_regs_stored(regs, off));
    return 1;
}

/* The occlusion count (vid_ati_radeon_gfx3d.c): RB3D_ZPASS_DATA reads
   the count and a write sets it; a write to RB3D_ZPASS_ADDR, kept,
   stores the count there [13]. */
static int
zpass_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    if (off != R3D_RB3D_ZPASS_DATA)
        return 0;
    *val = radeon_gfx3d_zpass((radeon_t *) regs->priv);
    return 1;
}

static int
zpass_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    if (off == R3D_RB3D_ZPASS_DATA) {
        radeon_gfx3d_set_zpass(dev, val, mask);
        return 1;
    }
    ati_regs_store(regs, off, val, mask);
    radeon_gfx3d_store_zpass(dev, ati_regs_stored(regs, off));
    return 1;
}

static const ati_regs_block_t r3d_blocks[] = {
    { R3D_RB3D_CLEAR_ALIAS, R3D_RB3D_CLEAR_ALIAS_LAST, alias_read, alias_write },
    { R3D_RE_MISC_ALIAS,    R3D_RE_MISC_ALIAS,         alias_read, alias_write },
    { R3D_RE_STIPPLE_ADDR,  R3D_RE_STIPPLE_DATA,       ram_read,   ram_write   },
    { R3D_FOG_TABLE_INDEX,  R3D_FOG_TABLE_DATA,        ram_read,   ram_write   },
    { R3D_SE_PORT_DATA0,    R3D_SE_PORT_DATA0,         NULL,       port_write  },
    { R3D_SE_VF_CNTL,       R3D_SE_VF_CNTL,            NULL,       port_write  },
    { R3D_RB3D_ZPASS_DATA,  R3D_RB3D_ZPASS_ADDR,       zpass_read, zpass_write },
};

/* The engine's state, as the drivers program it, reset to 0 but
   RE_WIDTH_HEIGHT, 07FF07FFh after POST on an RV100 [10], and
   RB3D_DSTCACHE_MODE, 300h there [10] (2D and 3D autoflush), the video
   BIOS leaving them alone. The cache control registers read idle: their
   flushes are done when written. The TCL's registers are its own
   (vid_ati_radeon_tcl.c). */
static const ati_regs_def_t r3d_defs[] = {
    { R3D_PP_MISC,               0,          0xffffffff },
    { R3D_PP_FOG_COLOR,          0,          0xffffffff },
    { R3D_RE_SOLID_COLOR,        0,          0xffffffff },
    { R3D_RB3D_BLENDCNTL,        0,          0xffffffff },
    { R3D_RB3D_DEPTHOFFSET,      0,          0xffffffff },
    { R3D_RB3D_DEPTHPITCH,       0,          0xffffffff },
    { R3D_RB3D_ZSTENCILCNTL,     0,          0xffffffff },
    { R3D_PP_CNTL,               0,          0xffffffff },
    { R3D_RB3D_CNTL,             0,          0xffffffff },
    { R3D_RB3D_COLOROFFSET,      0,          0xffffffff },
    { R3D_RE_WIDTH_HEIGHT,       0x07ff07ff, 0xffffffff },
    { R3D_RB3D_COLORPITCH,       0,          0xffffffff },
    { R3D_SE_CNTL,               0,          0xffffffff },
    { R3D_SE_COORD_FMT,          0,          0xffffffff },
    { R3D_PP_TXFILTER(0),        0,          0xffffffff },
    { R3D_PP_TXFORMAT(0),        0,          0xffffffff },
    { R3D_PP_TXOFFSET(0),        0,          0xffffffff },
    { R3D_PP_TXCBLEND(0),        0,          0xffffffff },
    { R3D_PP_TXABLEND(0),        0,          0xffffffff },
    { R3D_PP_TFACTOR(0),         0,          0xffffffff },
    { R3D_PP_TXFILTER(1),        0,          0xffffffff },
    { R3D_PP_TXFORMAT(1),        0,          0xffffffff },
    { R3D_PP_TXOFFSET(1),        0,          0xffffffff },
    { R3D_PP_TXCBLEND(1),        0,          0xffffffff },
    { R3D_PP_TXABLEND(1),        0,          0xffffffff },
    { R3D_PP_TFACTOR(1),         0,          0xffffffff },
    { R3D_PP_TXFILTER(2),        0,          0xffffffff },
    { R3D_PP_TXFORMAT(2),        0,          0xffffffff },
    { R3D_PP_TXOFFSET(2),        0,          0xffffffff },
    { R3D_PP_TXCBLEND(2),        0,          0xffffffff },
    { R3D_PP_TXABLEND(2),        0,          0xffffffff },
    { R3D_PP_TFACTOR(2),         0,          0xffffffff },
    { R3D_PP_CHROMA_COLOR,       0,          0xffffffff },
    { R3D_PP_CHROMA_MASK,        0,          0xffffffff },
    { R3D_RE_LINE_PATTERN,       0,          0xffffffff },
    { R3D_RE_LINE_STATE,         0,          0xffffffff },
    { R3D_SCISSOR_TL(0),         0,          0xffffffff },
    { R3D_SCISSOR_BR(0),         0,          0xffffffff },
    { R3D_SCISSOR_TL(1),         0,          0xffffffff },
    { R3D_SCISSOR_BR(1),         0,          0xffffffff },
    { R3D_SCISSOR_TL(2),         0,          0xffffffff },
    { R3D_SCISSOR_BR(2),         0,          0xffffffff },
    { R3D_PP_LUM_MATRIX,         0,          0xffffffff },
    { R3D_PP_TEX_SIZE(0),        0,          0xffffffff },
    { R3D_PP_TEX_PITCH(0),       0,          0xffffffff },
    { R3D_PP_TEX_SIZE(1),        0,          0xffffffff },
    { R3D_PP_TEX_PITCH(1),       0,          0xffffffff },
    { R3D_PP_TEX_SIZE(2),        0,          0xffffffff },
    { R3D_PP_TEX_PITCH(2),       0,          0xffffffff },
    { R3D_PP_CUBIC_FACES(0),     0,          0xffffffff },
    { R3D_PP_CUBIC_FACES(1),     0,          0xffffffff },
    { R3D_PP_CUBIC_FACES(2),     0,          0xffffffff },
    { R3D_PP_BORDER_COLOR(0),    0,          0xffffffff },
    { R3D_PP_BORDER_COLOR(1),    0,          0xffffffff },
    { R3D_PP_BORDER_COLOR(2),    0,          0xffffffff },
    { R3D_PP_ROT_MATRIX_0,       0,          0xffffffff },
    { R3D_PP_ROT_MATRIX_1,       0,          0xffffffff },
    { R3D_RB3D_STENCILREFMASK,   0,          0xffffffff },
    { R3D_RB3D_ROPCNTL,          0,          0xffffffff },
    { R3D_RB3D_PLANEMASK,        0,          0xffffffff },
    { R3D_SE_VPORT_XSCALE,       0,          0xffffffff },
    { R3D_SE_VPORT_XOFFSET,      0,          0xffffffff },
    { R3D_SE_VPORT_YSCALE,       0,          0xffffffff },
    { R3D_SE_VPORT_YOFFSET,      0,          0xffffffff },
    { R3D_SE_VPORT_ZSCALE,       0,          0xffffffff },
    { R3D_SE_VPORT_ZOFFSET,      0,          0xffffffff },
    { R3D_SE_ZBIAS_FACTOR,       0,          0xffffffff },
    { R3D_SE_ZBIAS_CONSTANT,     0,          0xffffffff },
    { R3D_SE_LINE_WIDTH,         0,          0xffffffff },
    { R3D_SE_PORT_DATA0,         0,          0          },
    { R3D_SE_VTX_FMT,            0,          0xffffffff },
    { R3D_SE_VF_CNTL,            0,          0xffffffff },
    { R3D_SE_CNTL_STATUS,        0,          0xffffffff },
    { R3D_RE_TOP_LEFT,           0,          0xffffffff },
    { R3D_RE_MISC,               0,          0xffffffff },
    { R3D_AUX_SCISSOR_CNTL,      0,          0xffffffff },
    { R3D_RB3D_DEPTHCLEARVALUE,  0,          0xffffffff },
    { R3D_RB3D_ZMASKOFFSET,      0,          0xffffffff },
    { R3D_RB3D_ZCACHE_MODE,      0,          0xffffffff },
    { R3D_RB3D_ZCACHE_CTLSTAT,   0,          0          },
    { R3D_RB3D_DSTCACHE_MODE,    0x300,      0xffffffff },
    { R3D_RB3D_DSTCACHE_CTLSTAT, 0,          0          },
    { R3D_RB3D_ZPASS_DATA,       0,          0xffffffff },
    { R3D_RB3D_ZPASS_ADDR,       0,          0xffffffff },
};

const ati_regs_table_t radeon_3d_regs = {
    r3d_blocks, sizeof(r3d_blocks) / sizeof(r3d_blocks[0]), r3d_defs, sizeof(r3d_defs) / sizeof(r3d_defs[0])
};
