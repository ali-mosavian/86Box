/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100: the TCL unit, which transforms a draw's
 *          vertices into clip space ahead of the setup engine
 *          (vid_ati_radeon_3d.c), and the planes its primitives are cut
 *          by there. The RV100 has none.
 *
 *          A draw goes through it when its VF_CNTL sets TCL_ENABLE (bit
 *          9). ATI's Windows 98 OpenGL driver for the Radeon 7200
 *          (4.13.7189) sends every Quake III draw that way, unclipped, as
 *          Mesa does [1]: 3D_DRAW_VBUF (28h) of arrays Z, PKCOLOR and
 *          ST0 (ST1 for two textures), OUTPUT_VTX_SEL 32100001h,
 *          MATRIX_SELECT_1 3210DA74h, scalars 48 to 51 at 1.0, lighting,
 *          texture generation, fog and the TCL's culling off (trace).
 *
 *          Its memories take their words through index and data ports
 *          [1][2]. VECTOR_INDX gives the first octword and, at [23:16],
 *          the stride: each four dwords to VECTOR_DATA fill an octword,
 *          then the address moves on by the stride. SCALAR_INDX gives
 *          the first dword and its stride: each dword to SCALAR_DATA goes
 *          there, then the address moves on. Both memories hold 512
 *          entries [2] and wrap. Reading a data port gives the word at
 *          the address and moves on as a write does (inferred: no driver
 *          reads them). SHININESS is a port to scalar 60, SS_SHININESS:
 *          Mesa writes the specular exponent there [1], ATI's Direct3D
 *          driver to the scalar (trace), and both light on the chip
 *          (inferred). STATE_FLUSH, written ahead of each vector upload
 *          [1], needs nothing here: a draw reads the memories as they are
 *          at its packet.
 *
 *          A vertex's position is MATRIX_SELECT_1's MODELPROJECT_0 slot
 *          times (x, y, z, w), w 1 when the vertex carries no W0; slot n
 *          is the four octwords from 4n, a row each. ATI's driver puts
 *          Quake III's 2D projection in slot 4 at octword 16 (trace),
 *          Mesa its projection in slot 0 [1]. The vertex is cut in clip
 *          space, where the setup engine divides it by W under
 *          SE_COORD_FMT's W0_IS_NOT_1_OVER_W0, as both drivers set it for
 *          TCL [1], then takes it through the viewport.
 *
 *          Lighting, fog and texture generation see the vertex in eye
 *          space, through MODELVIEW_0, and its normal through
 *          IT_MODELVIEW_0 (MATRIX_SELECT_0's slots), times VS_EYE_VECTOR's
 *          w under LIGHT_MODEL_CTL's RESCALE_NORMALS, then normalised
 *          under NORMALIZE_NORMALS; the eye at the origin looks at the
 *          vertex under LOCAL_VIEWER, else along VS_EYE_VECTOR [1].
 *
 *          A primitive wholly outside one plane is dropped; one across a
 *          clip plane is cut (gfx3d_clip_polygon, gfx3d_clip_segment).
 *          The planes, on the R5xx's guard band's terms [3], with
 *          scalars 48 to 51 VERT_GUARD_CLIP_ADJ, VERT_GUARD_DISCARD_ADJ,
 *          HORZ_GUARD_CLIP_ADJ and HORZ_GUARD_DISCARD_ADJ [1], 1.0 none:
 *          - |x| <= HORZ_GUARD_DISCARD_ADJ w and |y| <=
 *            VERT_GUARD_DISCARD_ADJ w: past one, the primitive is
 *            dropped, never cut;
 *          - |x| <= HORZ_GUARD_CLIP_ADJ w and |y| <= VERT_GUARD_CLIP_ADJ
 *            w, cut;
 *          - -w <= z <= w, OpenGL's depth range (inferred: both
 *            drivers' viewports take that range to 0 to 1, trace and
 *            [1]), cut;
 *          - each user plane UCP_VERT_BLEND_CTL's UCP_ENABLE_n [7:2]
 *            sets, octword 116 + n, in clip space as Mesa gives them
 *            under UCP_IN_CLIP_SPACE [1], cut.
 *
 *          The colours a vertex leaves with, lit, and its fog are
 *          vid_ati_radeon_tcl_color.c's; its texture coordinates
 *          vid_ati_radeon_tcl_tex.c's.
 *
 *          Not modelled, as no trace yet shows them: the TCL's culling,
 *          vertex blending, user planes in model space, OUTPUT_VTX_FMT's
 *          leaving fields out (ATI's driver leaves Z out with the depth
 *          buffer off, trace), and SE_CNTL_STATUS's TCL_BYPASS.
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h (the
 *              TCL registers and the memories' layout), radeon_state_init.c
 *              (the uploads and the scalars 48 to 51), radeon_state.c
 *              (the matrices and the user planes) and radeon_tcl.c (the
 *              unclipped draws).
 *
 *          [2] Mesa, src/mesa/drivers/dri/radeon/radeon_sanity.c (the
 *              ports' stepping and the memories' size); Linux
 *              drivers/gpu/drm/radeon/radeon_drv.h (the index fields).
 *
 *          [3] AMD, "Radeon R5xx Acceleration", revision 1.5, June 2010,
 *              7.4.12 and 7.4.13: the guard band moved out of the scalar
 *              memory into VAP_GB_VERT_CLIP_ADJ to VAP_GB_HORZ_DISC_ADJ,
 *              each "set to 1.0 for no guard band".
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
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

#define INDX_START          0x0000ffff
#define INDX_STRIDE_SHIFT   16 /* [23:16], as the DRM carries it */

#define UCP_ENABLE_SHIFT    2 /* UCP_ENABLE_0 to _5 [7:2] */

#define LM_LOCAL_VIEWER     0x004 /* LIGHT_MODEL_CTL */
#define LM_NORMALIZE        0x008
#define LM_RESCALE          0x010

#define VS_UCP              116 /* octword of user plane 0 */
#define VS_EYE_VECTOR       124
#define SS_VERT_GUARD_CLIP  48  /* then VERT_GUARD_DISCARD, HORZ_GUARD_CLIP, HORZ_GUARD_DISCARD */

#define CLIP_FLOATS         (sizeof(radeon_clip_vertex_t) / sizeof(float))

static float
word_float(uint32_t v)
{
    float f;

    memcpy(&f, &v, sizeof(f));
    return f;
}

static uint32_t
float_word(float f)
{
    uint32_t v;

    memcpy(&v, &f, sizeof(v));
    return v;
}

/* The word a data port reaches, and its move on to the next; SHININESS
   reaches its scalar and stays. */
static float *
port_word(radeon_t *dev, uint32_t off)
{
    if (off == R3D_TCL_VECTOR_DATA)
        return &dev->tcl.vector[dev->tcl.vector_at][dev->tcl.vector_dword];
    if (off == R3D_TCL_SHININESS)
        return &dev->tcl.scalar[RADEON_TCL_SS_SHININESS];
    return &dev->tcl.scalar[dev->tcl.scalar_at];
}

static int
is_port(uint32_t off)
{
    return (off == R3D_TCL_VECTOR_DATA) || (off == R3D_TCL_SCALAR_DATA) || (off == R3D_TCL_SHININESS);
}

static void
port_step(radeon_t *dev, uint32_t off)
{
    if (off == R3D_TCL_SHININESS)
        return;
    if (off == R3D_TCL_SCALAR_DATA) {
        dev->tcl.scalar_at = (dev->tcl.scalar_at + dev->tcl.scalar_stride) % RADEON_TCL_SCALARS;
        return;
    }
    if (++dev->tcl.vector_dword < 4)
        return;
    dev->tcl.vector_dword = 0;
    dev->tcl.vector_at    = (dev->tcl.vector_at + dev->tcl.vector_stride) % RADEON_TCL_VECTORS;
}

static int
tcl_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    if (!is_port(off)) {
        *val = ati_regs_stored(regs, off);
        return 1;
    }
    *val = float_word(*port_word(dev, off));
    port_step(dev, off);
    return 1;
}

static int
tcl_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;
    float    *word;

    switch (off) {
        case R3D_TCL_VECTOR_DATA:
        case R3D_TCL_SCALAR_DATA:
        case R3D_TCL_SHININESS:
            word  = port_word(dev, off);
            *word = word_float((float_word(*word) & ~mask) | (val & mask));
            port_step(dev, off);
            return 1;
        case R3D_TCL_VECTOR_INDX:
        case R3D_TCL_SCALAR_INDX:
            ati_regs_store(regs, off, val, mask);
            val = ati_regs_stored(regs, off);
            if (off == R3D_TCL_VECTOR_INDX) {
                dev->tcl.vector_at     = (val & INDX_START) % RADEON_TCL_VECTORS;
                dev->tcl.vector_stride = (uint8_t) (val >> INDX_STRIDE_SHIFT);
                dev->tcl.vector_dword  = 0;
            } else {
                dev->tcl.scalar_at     = (val & INDX_START) % RADEON_TCL_SCALARS;
                dev->tcl.scalar_stride = (uint8_t) (val >> INDX_STRIDE_SHIFT);
            }
            return 1;
        default:
            ati_regs_store(regs, off, val, mask);
            return 1;
    }
}

static const ati_regs_block_t tcl_blocks[] = {
    { R3D_SE_TCL_FIRST, R3D_SE_TCL_LAST, tcl_read, tcl_write },
};

const ati_regs_table_t radeon_tcl_regs = { tcl_blocks, sizeof(tcl_blocks) / sizeof(tcl_blocks[0]), NULL, 0 };

float
radeon_tcl_dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void
radeon_tcl_normalise(float *v)
{
    const float length = sqrtf(radeon_tcl_dot3(v, v));

    if ((length > 0.0f) && isfinite(length))
        for (unsigned k = 0; k < 3; k++)
            v[k] /= length;
}

void
radeon_tcl_eye_begin(const radeon_t *dev, radeon_tcl_eye_t *e)
{
    const uint32_t sel = ati_regs_stored(&dev->regs, R3D_TCL_MATRIX_SELECT_0);

    e->model = ati_regs_stored(&dev->regs, R3D_TCL_LIGHT_MODEL_CTL);
    memcpy(e->modelview, dev->tcl.vector[4 * (sel & 15)], sizeof(e->modelview));
    memcpy(e->normal, dev->tcl.vector[4 * ((sel >> 16) & 15)], sizeof(e->normal));
    memcpy(e->eye, dev->tcl.vector[VS_EYE_VECTOR], sizeof(e->eye));
}

void
radeon_tcl_eye_position(const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w, float pos[4])
{
    const float p[4] = { in->x, in->y, in->z, w };

    for (unsigned i = 0; i < 4; i++)
        pos[i] = radeon_tcl_dot3(e->modelview[i], p) + e->modelview[i][3] * p[3];
}

void
radeon_tcl_eye_normal(const radeon_tcl_eye_t *e, const radeon_vertex_t *in, int model_space, float n[3])
{
    for (unsigned i = 0; i < 3; i++)
        n[i] = model_space ? in->normal[i] : radeon_tcl_dot3(e->normal[i], in->normal);
    if (e->model & LM_RESCALE)
        for (unsigned k = 0; k < 3; k++)
            n[k] *= e->eye[3];
    if (e->model & LM_NORMALIZE)
        radeon_tcl_normalise(n);
}

void
radeon_tcl_view(const radeon_tcl_eye_t *e, const float *pos, float u[3])
{
    memcpy(u, (e->model & LM_LOCAL_VIEWER) ? pos : e->eye, 3 * sizeof(float));
    radeon_tcl_normalise(u);
}

static void
plane(gfx3d_clip_plane_t *p, float a, float b, float c, float d)
{
    p->k[0] = a;
    p->k[1] = b;
    p->k[2] = c;
    p->k[3] = d;
}

void
radeon_tcl_begin(const radeon_t *dev, radeon_tcl_t *t)
{
    const uint32_t ucp   = ati_regs_stored(&dev->regs, R3D_TCL_UCP_VERT_BLEND);
    const unsigned slot  = ati_regs_stored(&dev->regs, R3D_TCL_MATRIX_SELECT_1) & 15;
    const float   *guard = &dev->tcl.scalar[SS_VERT_GUARD_CLIP];
    /* the discard planes, then those that cut: x and y by the guard
       band's adjustments, z by w */
    const float sides[][4] = {
        { 1,  0,  0,  guard[3] },
        { -1, 0,  0,  guard[3] },
        { 0,  1,  0,  guard[1] },
        { 0,  -1, 0,  guard[1] },
        { 1,  0,  0,  guard[2] },
        { -1, 0,  0,  guard[2] },
        { 0,  1,  0,  guard[0] },
        { 0,  -1, 0,  guard[0] },
        { 0,  0,  1,  1        },
        { 0,  0,  -1, 1        },
    };

    memcpy(t->matrix, dev->tcl.vector[4 * slot], sizeof(t->matrix));
    t->planes = 0;
    for (unsigned k = 0; k < sizeof(sides) / sizeof(sides[0]); k++)
        plane(&t->plane[t->planes++], sides[k][0], sides[k][1], sides[k][2], sides[k][3]);
    for (unsigned n = 0; n < RADEON_TCL_UCPS; n++)
        if (ucp & (1u << (UCP_ENABLE_SHIFT + n))) {
            const float *u = dev->tcl.vector[VS_UCP + n];

            plane(&t->plane[t->planes++], u[0], u[1], u[2], u[3]);
        }
    radeon_tcl_eye_begin(dev, &t->eye);
    radeon_tcl_color_begin(dev, &t->color);
    radeon_tcl_tex_begin(dev, &t->tex);
}

uint32_t
radeon_tcl_vertex(const radeon_tcl_t *t, const radeon_vertex_t *in, float w, radeon_clip_vertex_t *out)
{
    const float p[4] = { in->x, in->y, in->z, w };

    for (unsigned i = 0; i < 4; i++)
        out->pos[i] = t->matrix[i][0] * p[0] + t->matrix[i][1] * p[1] + t->matrix[i][2] * p[2] + t->matrix[i][3] * p[3];
    out->v = *in;
    radeon_tcl_tex(&t->tex, &t->eye, in, w, &out->v);
    radeon_tcl_color(&t->color, &t->eye, in, w, &out->v);
    return gfx3d_clip_outcode(t->plane, t->planes, out->pos);
}

unsigned
radeon_tcl_clip(const radeon_tcl_t *t, const radeon_clip_vertex_t *in, unsigned n, radeon_clip_vertex_t *out)
{
    const gfx3d_clip_plane_t *cut  = &t->plane[RADEON_TCL_DISCARD_PLANES];
    const unsigned            cuts = t->planes - RADEON_TCL_DISCARD_PLANES;

    if (n != 2)
        return gfx3d_clip_polygon(cut, cuts, (const float *) in, n, CLIP_FLOATS, (float *) out);
    out[0] = in[0];
    out[1] = in[1];
    return gfx3d_clip_segment(cut, cuts, (float *) &out[0], (float *) &out[1], CLIP_FLOATS) ? 2 : 0;
}
