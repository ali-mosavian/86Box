/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100: the texture coordinates a TCL vertex leaves
 *          with, beside its transform (vid_ati_radeon_tcl.c) and its
 *          colours (vid_ati_radeon_tcl_color.c).
 *
 *          Output set n takes OUTPUT_VTX_SEL's TEX_n_OUTPUT
 *          [19+4n:16+4n]: input set 0-3 as it came, or computed set 8-11
 *          [1]. Computed set k, with TEXTURE_PROC_CTL's
 *          TEXGEN_TEXMAT_k_ENABLE [k], is a vector its TEXGEN_k_INPUT
 *          [19+4k:16+4k] picks, times the rows of its TEXMAT_k slot
 *          (MATRIX_SELECT_1 [19+4k:16+4k]) under TEXMAT_k_ENABLE [4+k];
 *          the first three of the result are its S, T and Q [1]. Without
 *          the enable it is input set k (inferred: Mesa computes a set
 *          only with it [1]). The inputs [1], in eye space as lighting
 *          takes it (vid_ati_radeon_tcl.c):
 *          - 0-3 TEXCOORD_n: input set n, (S, T, Q, 1) (the 1 inferred);
 *          - 4 OBJ: the position as it came, (x, y, z, w);
 *          - 5 EYE: the eye-space position;
 *          - 6 EYE_NORMAL: the normal, (nx, ny, nz, 1);
 *          - 7 EYE_REFLECT: the view reflected about the normal, u - 2
 *            (u.n) n [2], u the unit vector from the eye towards the
 *            vertex, and 1;
 *          - 8 EYE_NORMALIZED: u and 1.
 *          ATI's XP Direct3D driver (6.13.3276) draws a cube map from
 *          Direct3D's camera-space normal with 00060011h and from its
 *          camera-space reflection vector with 00070011h, each with an
 *          identity TEXMAT_0 and output set 0 from computed set 0
 *          (OUTPUT_VTX_SEL 00080001h; trace): so the chip's reflection is
 *          Direct3D's, which is GL's (inferred), where Mesa puts a TEXMAT
 *          of diag(-1, -1, -1, 1) under it, not knowing whether it is
 *          needed [1]. Any other input is input set k.
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h
 *              (TEXTURE_PROC_CTL, OUTPUT_VTX_SEL) and radeon_texstate.c
 *              (the texture generation each GL mode sets up).
 *
 *          [2] M. Segal, K. Akeley, "The OpenGL Graphics System: A
 *              Specification", version 1.3, 2001, 2.10.4 (REFLECTION_MAP
 *              and NORMAL_MAP).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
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
#include "vid_ati_radeon_3d.h"

#define SEL_TEX_SHIFT(n)    (16 + 4 * (n)) /* TEX_n_OUTPUT */
#define SEL_COMPUTED        8              /* TEX_n_OUTPUT 8-11: a computed set */
#define PROC_TEXGEN(k)      (1u << (k))    /* TEXGEN_TEXMAT_k_ENABLE */
#define PROC_TEXMAT(k)      (1u << (4 + (k)))
#define PROC_INPUT_SHIFT(k) (16 + 4 * (k)) /* TEXGEN_k_INPUT */
#define TEXMAT_SHIFT(k)     (16 + 4 * (k)) /* MATRIX_SELECT_1's TEXMAT_k */

enum {
    INPUT_OBJ = 4,
    INPUT_EYE,
    INPUT_EYE_NORMAL,
    INPUT_EYE_REFLECT,
    INPUT_EYE_NORMALIZED
};

void
radeon_tcl_tex_begin(const radeon_t *dev, radeon_tcl_tex_t *x)
{
    const uint32_t sel    = ati_regs_stored(&dev->regs, R3D_TCL_OUTPUT_VTX_SEL);
    const uint32_t select = ati_regs_stored(&dev->regs, R3D_TCL_MATRIX_SELECT_1);

    x->proc = ati_regs_stored(&dev->regs, R3D_TCL_TEXTURE_PROC_CTL);
    for (unsigned n = 0; n < R3D_COORD_SETS; n++) {
        x->source[n] = (uint8_t) ((sel >> SEL_TEX_SHIFT(n)) & 15);
        memcpy(x->matrix[n], dev->tcl.vector[4 * ((select >> TEXMAT_SHIFT(n)) & 15)], sizeof(x->matrix[n]));
    }
}

/* Computed set k's input vector of the vertex in, at w; 0 for an input
   that is input set k. */
static int
input(const radeon_tcl_tex_t *x, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w, unsigned k, float v[4])
{
    const unsigned what = (x->proc >> PROC_INPUT_SHIFT(k)) & 15;
    float          pos[4], n[3];

    v[3] = 1.0f;
    if (what < R3D_COORD_SETS) {
        memcpy(v, in->st[what], 3 * sizeof(float));
        return 1;
    }
    if (what == INPUT_OBJ) {
        v[0] = in->x;
        v[1] = in->y;
        v[2] = in->z;
        v[3] = w;
        return 1;
    }
    if (what > INPUT_EYE_NORMALIZED)
        return 0;
    radeon_tcl_eye_position(e, in, w, pos);
    switch (what) {
        case INPUT_EYE:
            memcpy(v, pos, 4 * sizeof(float));
            break;
        case INPUT_EYE_NORMAL:
            radeon_tcl_eye_normal(e, in, 0, v);
            break;
        case INPUT_EYE_REFLECT:
            radeon_tcl_eye_normal(e, in, 0, n);
            radeon_tcl_view(e, pos, v);
            {
                const float un = 2.0f * radeon_tcl_dot3(v, n);

                for (unsigned i = 0; i < 3; i++)
                    v[i] -= un * n[i];
            }
            break;
        default:
            radeon_tcl_view(e, pos, v);
            break;
    }
    return 1;
}

/* Computed set k of the vertex in, at w, into st. */
static void
computed(const radeon_tcl_tex_t *x, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w, unsigned k, float st[3])
{
    float v[4];

    if (!(x->proc & PROC_TEXGEN(k)) || !input(x, e, in, w, k, v)) {
        memcpy(st, in->st[k], 3 * sizeof(float));
        return;
    }
    for (unsigned i = 0; i < 3; i++)
        st[i] = (x->proc & PROC_TEXMAT(k))
            ? (x->matrix[k][i][0] * v[0] + x->matrix[k][i][1] * v[1] + x->matrix[k][i][2] * v[2] + x->matrix[k][i][3] * v[3])
            : v[i];
}

void
radeon_tcl_tex(const radeon_tcl_tex_t *x, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w,
               radeon_vertex_t *out)
{
    for (unsigned n = 0; n < R3D_COORD_SETS; n++) {
        const unsigned source = x->source[n];

        if (source >= SEL_COMPUTED)
            computed(x, e, in, w, (source - SEL_COMPUTED) & 3, out->st[n]);
        else
            memcpy(out->st[n], in->st[source & 3], sizeof(out->st[n]));
    }
}
