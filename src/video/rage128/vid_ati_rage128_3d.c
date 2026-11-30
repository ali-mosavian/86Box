/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- 3D engine.
 *
 *          The CCE 3D state registers and the 3D type-3 packets: the
 *          register latch, the vertex walks of the draw packets, and the
 *          per-draw capture and decode of the engine state that the
 *          triangle pipeline lane (vid_ati_rage128_gfx3d.c) translates.
 *          It also decides, per draw, which texture levels and which Z
 *          and color surfaces are copied into host-side staging arenas
 *          before the lane draws.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [2] ATI Technologies, "RAGE 128 Software Development Guide",
 *              SDK-G04000 Rev 0.01, August 1999. Cited as "SDK: ...".
 *
 *          [3] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Registers for CCE 3D Packets", 1999. Cited as "CCE 3D
 *              supplement" with the register name; it has no page numbers.
 *
 * Authors: skiretic.
 *
 *          Copyright 2026 skiretic.
 */
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

void
rage128_3d_reset(rage128_t *dev)
{
    /* The memset leaves PM4_VC_FPU_SETUP at 0, the reset value the CCE 3D
       supplement gives every one of its fields (CCE 3D supplement,
       PM4_VC_FPU_SETUP): both face functions at 0 (cull), solid shading.
       A client that draws through the vertex walker without writing the
       register has both windings culled, as on the chip; a driver
       programs the register before its first draw (Mesa r128
       r128_state.c r128DDInitState). */
    memset(&dev->t3d, 0, sizeof(dev->t3d));
    dev->vc_bundle.pending = 0;
    /* All planes enabled, so a driver that never writes PLANE_3D_MASK_C
       (the Windows 98 Direct3D driver, DOS programs) is not masked. The
       guide's reset value is 0 (RRG: PLANE_3D_MASK_C, p. 3-260 /
       PDF 278). */
    dev->t3d.plane_3d_mask = 0xffffffff;
}

int
rage128_3d_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    if (off >= RAGE128_PRIM_TEX_OFFSET_C(0) && off <= RAGE128_PRIM_TEX_OFFSET_C(10)) {
        *val = dev->t3d.prim_tex_offset[(off - RAGE128_PRIM_TEX_OFFSET_C(0)) >> 2];
        return 1;
    }
    if (off >= RAGE128_SEC_TEX_OFFSET_C(0) && off <= RAGE128_SEC_TEX_OFFSET_C(10)) {
        *val = dev->t3d.sec_tex_offset[(off - RAGE128_SEC_TEX_OFFSET_C(0)) >> 2];
        return 1;
    }

    /* clang-format off */
    switch (off) {
        case RAGE128_SCALE_3D_CNTL:        *val = dev->t3d.scale_3d_cntl; return 1;
        case RAGE128_SCALE_3D_DATATYPE:    *val = dev->t3d.scale_3d_datatype; return 1;
        case RAGE128_COMPOSITE_SHADOW_ID:  *val = dev->t3d.composite_shadow_id; return 1;
        case RAGE128_CLR_CMP_CLR_3D:       *val = dev->t3d.clr_cmp_clr_3d; return 1;
        case RAGE128_CLR_CMP_MSK_3D:       *val = dev->t3d.clr_cmp_msk_3d; return 1;
        case RAGE128_SETUP_CNTL:           *val = dev->t3d.setup_cntl; return 1;
        case RAGE128_WINDOW_XY_OFFSET:     *val = dev->t3d.window_xy_offset; return 1;
        case RAGE128_SETUP_CNTL_PM4:       *val = dev->t3d.setup_cntl_pm4; return 1;
        case RAGE128_Z_OFFSET_C:           *val = dev->t3d.z_offset; return 1;
        case RAGE128_Z_PITCH_C:            *val = dev->t3d.z_pitch; return 1;
        case RAGE128_Z_STEN_CNTL_C:        *val = dev->t3d.z_sten_cntl; return 1;
        case RAGE128_TEX_CNTL_C:           *val = dev->t3d.tex_cntl; return 1;
        case RAGE128_MISC_3D_STATE_CNTL:   *val = dev->t3d.misc_3d_state_cntl; return 1;
        case RAGE128_TEX_CLR_CMP_CLR_C:    *val = dev->t3d.tex_clr_cmp_clr; return 1;
        case RAGE128_TEX_CLR_CMP_MSK_C:    *val = dev->t3d.tex_clr_cmp_msk; return 1;
        case RAGE128_FOG_COLOR_C:          *val = dev->t3d.fog_color; return 1;
        case RAGE128_PRIM_TEX_CNTL_C:      *val = dev->t3d.prim_tex_cntl; return 1;
        case RAGE128_PRIM_TEX_COMBINE_CNTL_C: *val = dev->t3d.prim_tex_combine_cntl; return 1;
        case RAGE128_TEX_SIZE_PITCH_C:     *val = dev->t3d.tex_size_pitch; return 1;
        case RAGE128_SEC_TEX_CNTL_C:       *val = dev->t3d.sec_tex_cntl; return 1;
        case RAGE128_SEC_TEX_COMBINE_CNTL_C: *val = dev->t3d.sec_tex_combine_cntl; return 1;
        case RAGE128_CONSTANT_COLOR_C:     *val = dev->t3d.constant_color; return 1;
        case RAGE128_PRIM_TEX_BORDER_COLOR_C: *val = dev->t3d.prim_tex_border_color; return 1;
        case RAGE128_SEC_TEX_BORDER_COLOR_C:  *val = dev->t3d.sec_tex_border_color; return 1;
        case RAGE128_STEN_REF_MASK_C:      *val = dev->t3d.sten_ref_mask; return 1;
        case RAGE128_STEN_REF_MASK_LEGACY:
            *val = dev->t3d.sten_ref_mask;
            return 1;
        case RAGE128_PLANE_3D_MASK_C:      *val = dev->t3d.plane_3d_mask; return 1;

        /* The _C copies of 2D datapath registers in the CCE 3D context
           block are aliases of the 2D registers: a write lands on the 2D
           register (the write path below). All four are write-only
           (RRG: DST_PITCH_OFFSET_C, p. 3-145 / PDF 163; RRG:
           DP_GUI_MASTER_CNTL_C, p. 3-175 / PDF 193; RRG: SC_TOP_LEFT_C,
           p. 3-162 / PDF 180; RRG: SC_BOTTOM_RIGHT_C, p. 3-162 /
           PDF 180), so a read of any of them returns 0 and does not
           come from the 2D register; the 0 follows the write-only tag
           and is modeled. */
        case RAGE128_DST_PITCH_OFFSET_C:
        case RAGE128_DP_GUI_MASTER_CNTL_C:
        case RAGE128_SC_TOP_LEFT_C:
        case RAGE128_SC_BOTTOM_RIGHT_C:
            *val = 0;
            return 1;

        default:
            break;
    }
    /* clang-format on */
    return 0;
}

int
rage128_3d_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
#define MERGE(field) ((field) = ((field) & ~mask) | (val & mask))
    if (off >= RAGE128_PRIM_TEX_OFFSET_C(0) && off <= RAGE128_PRIM_TEX_OFFSET_C(10)) {
        MERGE(dev->t3d.prim_tex_offset[(off - RAGE128_PRIM_TEX_OFFSET_C(0)) >> 2]);
        return 1;
    }
    if (off >= RAGE128_SEC_TEX_OFFSET_C(0) && off <= RAGE128_SEC_TEX_OFFSET_C(10)) {
        MERGE(dev->t3d.sec_tex_offset[(off - RAGE128_SEC_TEX_OFFSET_C(0)) >> 2]);
        return 1;
    }

    /* clang-format off */
    switch (off) {
        case RAGE128_SCALE_3D_CNTL:        MERGE(dev->t3d.scale_3d_cntl); return 1;
        case RAGE128_SCALE_3D_DATATYPE:
            /* The guides give this register no field list; the CCE 3D
               supplement names parts of it as aliases of the datatype
               and palette fields of PRIM_TEX_CNTL_C and SEC_TEX_CNTL_C,
               and the 3D path reads those registers. The 2D engine's
               register-started scale reads [3:0] as its source format. */
            MERGE(dev->t3d.scale_3d_datatype);
            return 1;
        case RAGE128_COMPOSITE_SHADOW_ID:
            MERGE(dev->t3d.composite_shadow_id);
            dev->t3d.composite_shadow_id &= RAGE128_SHADOW_ID_WMASK;
            return 1;
        case RAGE128_CLR_CMP_CLR_3D:       MERGE(dev->t3d.clr_cmp_clr_3d); return 1;
        case RAGE128_CLR_CMP_MSK_3D:       MERGE(dev->t3d.clr_cmp_msk_3d); return 1;
        case RAGE128_SETUP_CNTL:           MERGE(dev->t3d.setup_cntl); return 1;
        case RAGE128_WINDOW_XY_OFFSET:     MERGE(dev->t3d.window_xy_offset); return 1;
        case RAGE128_DRAW_LINE_POINT:
            /* Draws a point or a line from the setup engine's vertex
               registers (RRG: DRAW_LINE_POINT, p. 3-250 / PDF 268). Setup
               driven by CPU register writes is not modeled: every driver
               seen here submits 3D work through CCE packets. */
            return 1;
        case RAGE128_SETUP_CNTL_PM4:       MERGE(dev->t3d.setup_cntl_pm4); return 1;
        case RAGE128_Z_OFFSET_C:           MERGE(dev->t3d.z_offset); return 1;
        case RAGE128_Z_PITCH_C:            MERGE(dev->t3d.z_pitch); return 1;
        case RAGE128_Z_STEN_CNTL_C:        MERGE(dev->t3d.z_sten_cntl); return 1;
        case RAGE128_TEX_CNTL_C:           MERGE(dev->t3d.tex_cntl); return 1;
        case RAGE128_MISC_3D_STATE_CNTL:   MERGE(dev->t3d.misc_3d_state_cntl); return 1;
        case RAGE128_TEX_CLR_CMP_CLR_C:    MERGE(dev->t3d.tex_clr_cmp_clr); return 1;
        case RAGE128_TEX_CLR_CMP_MSK_C:    MERGE(dev->t3d.tex_clr_cmp_msk); return 1;
        case RAGE128_FOG_COLOR_C:          MERGE(dev->t3d.fog_color); return 1;
        case RAGE128_PRIM_TEX_CNTL_C:      MERGE(dev->t3d.prim_tex_cntl); return 1;
        case RAGE128_PRIM_TEX_COMBINE_CNTL_C: MERGE(dev->t3d.prim_tex_combine_cntl); return 1;
        case RAGE128_TEX_SIZE_PITCH_C:     MERGE(dev->t3d.tex_size_pitch); return 1;
        case RAGE128_SEC_TEX_CNTL_C:       MERGE(dev->t3d.sec_tex_cntl); return 1;
        case RAGE128_SEC_TEX_COMBINE_CNTL_C: MERGE(dev->t3d.sec_tex_combine_cntl); return 1;
        /* The older SECONDARY_TEXTURE_COMBINE_CNTL (0x1a34), which the RRG
           names only in its revision history, in a list of deleted
           registers (RRG: Revision History, p. B-7 / PDF 321). In captured
           Windows 98 Direct3D traffic (3DMark99) the driver programs the
           second stage's combine here, for example 0x04182043 (modulate
           the texel with the previous stage's color), while
           SEC_TEX_COMBINE_CNTL_C (0x1d04) keeps 0x04181040 (disabled).
           Both offsets therefore write the same state, and the last write
           wins. */
        case RAGE128_SECONDARY_TEXTURE_COMBINE_CNTL: MERGE(dev->t3d.sec_tex_combine_cntl); return 1;
        case RAGE128_CONSTANT_COLOR_C:     MERGE(dev->t3d.constant_color); return 1;
        case RAGE128_PRIM_TEX_BORDER_COLOR_C: MERGE(dev->t3d.prim_tex_border_color); return 1;
        case RAGE128_SEC_TEX_BORDER_COLOR_C:  MERGE(dev->t3d.sec_tex_border_color); return 1;
        case RAGE128_STEN_REF_MASK_C:      MERGE(dev->t3d.sten_ref_mask); return 1;
            /* clang-format on */
        case RAGE128_STEN_REF_MASK_LEGACY:
            /* 0x1ad0 is in no public document. The Windows 98 and Windows
               2000 Direct3D drivers write the stencil reference and masks
               only here in captured traffic; STEN_REF_MASK_C (0x1d40) gets
               only their context-initialization writes. It is modeled as
               the same register, with the STEN_REF_MSK_C field layout. */
            MERGE(dev->t3d.sten_ref_mask);
            return 1;
        case RAGE128_PLANE_3D_MASK_C:
            /* Kept apart from DP_WRITE_MASK. The guide says the value
               "would be written into DP_WRITE_MASK" (RRG: PLANE_3D_MASK_C,
               p. 3-260 / PDF 278), but the open-source drivers treat the
               two as separate registers: linux r128 DRM r128_state.c
               r128_emit_masks writes both, and Mesa r128 r128_state.c
               r128UpdateMasks packs glColorMask in framebuffer format into
               this register while r128DDInitState leaves DP_WRITE_MASK at
               0xffffffff. Copying one into the other would let a packed
               16 bpp 3D mask cut planes out of 2D drawing. */
            MERGE(dev->t3d.plane_3d_mask);
            return 1;

        /* The _C aliases of 2D datapath registers. DST_PITCH_OFFSET_C,
           the first register of the context block that linux r128 DRM
           r128_state.c r128_emit_context writes, carries the
           DST_PITCH_OFFSET packing (RRG: DST_PITCH_OFFSET_C, p. 3-145 /
           PDF 163). */
        case RAGE128_DST_PITCH_OFFSET_C:
            rage128_2d_set_pitch_offset(dev, 1, val);
            return 1;
        /* Texture palette upload for the pseudocolor texture datatypes.
           INDEX sets the write pointer [7:0]; each DATA write stores one
           0x00RRGGBB entry, made opaque, and advances the pointer, so the
           driver streams 256 entries in a row. The RRG has no page for
           these registers; the offsets come from captured Windows 98
           Direct3D traffic (see vid_ati_rage128_regs.h). */
        case RAGE128_TEX_PALETTE_INDEX:
            dev->tex_pal_wr_index = val & 0xff;
            return 1;
        case RAGE128_TEX_PALETTE_DATA:
            dev->t3d.tex_palette[dev->tex_pal_wr_index & 0xff] = 0xff000000u | (val & 0x00ffffffu);
            dev->tex_pal_wr_index++;
            dev->tex_pal_gen++;
            return 1;

        /* Fog table upload, the same INDEX/DATA shape: write the starting
           index, then the 8-bit entries, and the index advances after each
           write (SDK: Setting 3D Render States, p. 6-52 / PDF 164). The
           Windows 98 Direct3D driver writes all 256 entries after an
           index of 0. */
        case RAGE128_FOG_TABLE_INDEX:
            dev->fog_table_wr_index = val & 0xff;
            return 1;
        case RAGE128_FOG_TABLE_DATA:
            dev->t3d.fog_table[dev->fog_table_wr_index & 0xff] = val & 0xff;
            dev->fog_table_wr_index++;
            return 1;

        case RAGE128_DP_GUI_MASTER_CNTL_C:
            return rage128_2d_reg_write(dev, RAGE128_DP_GUI_MASTER_CNTL, val, mask);
        case RAGE128_SC_TOP_LEFT_C:
            return rage128_2d_reg_write(dev, RAGE128_SC_TOP_LEFT, val, mask);
        case RAGE128_SC_BOTTOM_RIGHT_C:
            return rage128_2d_reg_write(dev, RAGE128_SC_BOTTOM_RIGHT, val, mask);

        default:
            break;
    }
#undef MERGE
    return 0;
}

/* ------------------------------------------------------------------ */
/* Rasterizer. Register fields are decoded from the CCE 3D supplement  */
/* and the SDK's 3D chapter; where the two disagree or are silent, the */
/* comment at the decode says which reading the model takes.           */
/* ------------------------------------------------------------------ */

/* TEX_CNTL_C enable bits (CCE 3D supplement, TEX_CNTL_C): Z_EN, Z_MASK
   (Z write), STENCIL_EN, TEX_EN, SECONDARY_TEX_EN, FOG_EN, ALPHA_EN
   (alpha blend), ALPHA_TST_EN and SPECULAR_LIGHT_EN. */
#define R3D_TC_Z_EN     (1 << 0)
#define R3D_TC_Z_WR     (1 << 1)
#define R3D_TC_STEN_EN  (1 << 3)
#define R3D_TC_TEX_EN   (1 << 4)
#define R3D_TC_SEC_EN   (1 << 5)
#define R3D_TC_FOG_EN   (1 << 7)
#define R3D_TC_ALPHA_EN (1 << 9)
#define R3D_TC_ATEST_EN (1 << 10)
#define R3D_TC_SPEC_EN  (1 << 11)

/* The surface address in a 3D offset register: TEX_n_OFFSET [25:0] of
   PRIM_TEX_n_OFFSET_C and SEC_TEX_n_OFFSET_C ([29:26] reserved, TEX_n_TILE
   [31:30]) and Z_OFFSET [25:0] of Z_OFFSET_C ([31:26] reserved) (CCE 3D
   supplement, PRIM_TEX_0_OFFSET_C, SEC_TEX_0_OFFSET_C, Z_OFFSET_C). The
   64 MB card space is the local 32 MB plus the AGP half, bit 25, so a
   reserved bit a guest writes is not part of the address. */
#define R3D_OFFSET_MASK 0x03ffffffu

/* r3d_vtx_t lives in vid_ati_rage128.h (shared with the raster module). */

/* Decode one vertex. The fields VC_FORMAT selects appear in the fixed
   order of the FTLVERTEX table (SDK: Table F-45, pp. F-51-F-53 /
   PDF 341-343). The caller guarantees that stride dwords are present. */
static void
r3d_decode_vertex(uint32_t fmt, const uint32_t *d, r3d_vtx_t *v)
{
    uint32_t i = 0;

    memcpy(&v->x, &d[i++], 4);
    memcpy(&v->y, &d[i++], 4);
    memcpy(&v->z, &d[i++], 4);
    v->rhw     = 1.0f;
    v->diffuse = 0xffffffff;
    /* Defaults for fields the format leaves out. Specular is black and
       the fog factor, the top byte of the specular dword, is 255. Fog
       computes f * pixel + (1 - f) * fog color (SDK: Setting 3D Render
       States, p. 6-51 / PDF 163), so f = 1 leaves the pixel unfogged;
       Mesa r128 r128_tris.c r128RenderStart stores the GL fog factor in
       that byte as an unsigned byte. */
    v->spec = 0xff000000;
    v->s = v->t = v->s2 = v->t2 = 0.0f;
    if (fmt & RAGE128_VCF_RHW)
        memcpy(&v->rhw, &d[i++], 4);
    if (fmt & (RAGE128_VCF_DIFFUSE_BGR | RAGE128_VCF_DIFFUSE_A)) {
        /* Float diffuse: blue, green, red as three floats (DIFFUSE_BGR),
           then alpha as one float (DIFFUSE_A), each in [0, 1], in that
           order (SDK: Table F-45, p. F-52 / PDF 342). The Windows 98
           OpenGL driver uses this form in captured Quake III Arena
           traffic (format 0x087, 10 dwords per vertex). When only one of
           the two flags is set, the missing part defaults to white or
           opaque. */
        float    fb = 1.0f, fg = 1.0f, fr = 1.0f, fa = 1.0f;
        uint32_t cb, cg, cr, ca;

        if (fmt & RAGE128_VCF_DIFFUSE_BGR) {
            memcpy(&fb, &d[i++], 4);
            memcpy(&fg, &d[i++], 4);
            memcpy(&fr, &d[i++], 4);
        }
        if (fmt & RAGE128_VCF_DIFFUSE_A)
            memcpy(&fa, &d[i++], 4);
        /* The compares are written so that NaN clamps to 0 on every host:
           converting NaN to an unsigned integer is undefined in C, and
           arm64 and x86-64 give different results. */
        fb         = (fb > 0.0f) ? (fb > 1.0f ? 1.0f : fb) : 0.0f;
        fg         = (fg > 0.0f) ? (fg > 1.0f ? 1.0f : fg) : 0.0f;
        fr         = (fr > 0.0f) ? (fr > 1.0f ? 1.0f : fr) : 0.0f;
        fa         = (fa > 0.0f) ? (fa > 1.0f ? 1.0f : fa) : 0.0f;
        cb         = (uint32_t) (fb * 255.0f + 0.5f);
        cg         = (uint32_t) (fg * 255.0f + 0.5f);
        cr         = (uint32_t) (fr * 255.0f + 0.5f);
        ca         = (uint32_t) (fa * 255.0f + 0.5f);
        v->diffuse = (ca << 24) | (cr << 16) | (cg << 8) | cb;
    }
    if (fmt & RAGE128_VCF_DIFFUSE_ARGB)
        v->diffuse = d[i++];
    if (fmt & RAGE128_VCF_SPEC_BGR) {
        /* Float specular: blue, green, red (SDK: Table F-45, p. F-52 /
           PDF 342). The fog byte keeps its default. */
        float    sb, sg, sr;
        uint32_t cb, cg, cr;

        memcpy(&sb, &d[i++], 4);
        memcpy(&sg, &d[i++], 4);
        memcpy(&sr, &d[i++], 4);
        sb      = (sb > 0.0f) ? (sb > 1.0f ? 1.0f : sb) : 0.0f; /* NaN -> 0, as diffuse */
        sg      = (sg > 0.0f) ? (sg > 1.0f ? 1.0f : sg) : 0.0f;
        sr      = (sr > 0.0f) ? (sr > 1.0f ? 1.0f : sr) : 0.0f;
        cb      = (uint32_t) (sb * 255.0f + 0.5f);
        cg      = (uint32_t) (sg * 255.0f + 0.5f);
        cr      = (uint32_t) (sr * 255.0f + 0.5f);
        v->spec = (v->spec & 0xff000000u) | (cr << 16) | (cg << 8) | cb;
    }
    if (fmt & RAGE128_VCF_SPEC_F) {
        /* Fog factor as a float, 1.0 = unfogged, the same meaning as the
           packed fog byte divided by 255. */
        float ff;

        memcpy(&ff, &d[i++], 4);
        ff      = (ff > 0.0f) ? (ff > 1.0f ? 1.0f : ff) : 0.0f; /* NaN -> 0, as diffuse */
        v->spec = (v->spec & 0x00ffffffu)
            | ((uint32_t) (ff * 255.0f + 0.5f) << 24);
    }
    if (fmt & RAGE128_VCF_SPEC_FRGB)
        v->spec = d[i++];
    if (fmt & RAGE128_VCF_S_T) {
        memcpy(&v->s, &d[i++], 4);
        memcpy(&v->t, &d[i++], 4);
    }
    if (fmt & RAGE128_VCF_S2_T2) {
        memcpy(&v->s2, &d[i++], 4);
        memcpy(&v->t2, &d[i++], 4);
    }
    /* RHW2, the 1/w of the second texture coordinate set, is the last
       field (SDK: Table F-45, p. F-53 / PDF 343). In captured Quake III
       Arena traffic (format 0x387, 13 dwords per vertex) it equals the
       first rhw. Without it, the second set uses rhw. */
    if (fmt & RAGE128_VCF_RHW2)
        memcpy(&v->rhw2, &d[i++], 4);
    else
        v->rhw2 = v->rhw;
}

/* Mark the VRAM pages of [addr, addr + len) changed for the display.
   Runs on the lane's threads and the CCE thread without a lock: every writer stores the same value, and the
   only read-modify-write from another thread (the decrement in
   svga_poll) can at worst lose one mark until the page is written again.
   The stores are relaxed atomics, plain byte stores on every host, so
   two of these writers on one page are not a data race. */
void
rage128_3d_mark_dirty(rage128_t *dev, uint32_t addr, uint32_t len)
{
    svga_t *svga = &dev->svga;
    uint8_t v    = (uint8_t) svga->monitor->mon_changeframecount;

    /* Step by length and mask each address, so a run that wraps past
       the end of VRAM marks the pages it really touches. */
    for (uint32_t o = 0; o < len; o += 0x1000u)
        __atomic_store_n(&svga->changedvram[((addr + o) & dev->vram_mask) >> 12], v,
                         __ATOMIC_RELAXED);
    __atomic_store_n(&svga->changedvram[((addr + len - 1u) & dev->vram_mask) >> 12], v,
                     __ATOMIC_RELAXED);
}

/* 16 bpp direct color to ARGB8888 for datatypes 3 (aRGB 1555), 4 (RGB
   565) and 15 (aRGB 4444) (RRG: DP_DATATYPE, p. 3-168 / PDF 186). Each
   channel is widened by a plain shift, low bits zero; the guides do not
   say how the chip widens a channel. The destination read, the texel
   fetch and the chroma-key conversion share these so they agree bit for
   bit. RGB 565 has no alpha: the callers OR in an opaque alpha byte. */
static inline uint32_t
r3d_argb1555_to_argb(uint32_t v)
{
    return ((v & 0x8000) ? 0xff000000 : 0)
        | ((v & 0x7c00) << 9) | ((v & 0x03e0) << 6) | ((v & 0x001f) << 3);
}

static inline uint32_t
r3d_rgb565_to_rgb(uint32_t v)
{
    return ((v & 0xf800) << 8) | ((v & 0x07e0) << 5) | ((v & 0x001f) << 3);
}

static inline uint32_t
r3d_argb4444_to_argb(uint32_t v)
{
    return ((v & 0xf000) << 16) | ((v & 0x0f00) << 12)
        | ((v & 0x00f0) << 8) | ((v & 0x000f) << 4);
}

static int
r3d_dst_bpp(uint32_t dt)
{
    return (dt == 6) ? 4 : 2;
}

/* One stage's half of TEX_SIZE_PITCH_C, the low half for the primary
   stage and the high half for the secondary: TEX_PITCH [3:0], TEX_SIZE
   [7:4], TEX_HEIGHT [11:8] and TEX_MIN_SIZE [15:12], each a log2 (CCE 3D
   supplement, TEX_SIZE_PITCH_C). */
#define R3D_TSP_HALF(rs, st) ((st) ? ((rs)->t3d.tex_size_pitch >> 16) \
                                   : ((rs)->t3d.tex_size_pitch & 0xffff))
/* Offset slot of the largest level. TEX_0_OFFSET points at the smallest
   map (CCE 3D supplement, PRIM_TEX_0_OFFSET_C), so slot k holds the level
   of size 2^(TEX_MIN_SIZE + k) and the largest sits at TEX_SIZE -
   TEX_MIN_SIZE. The SDK's prose calls TEX_0_OFFSET the base texture
   (SDK: Texture Mapping, p. 6-39 / PDF 151); the two agree when the
   texture has one level. */
#define R3D_TOPSLOT(tsp) ((int) (((tsp) >> 4) & 0xf) - (int) (((tsp) >> 12) & 0xf))

/* Dimensions of the mip level in offset slot `slot`. The largest level
   sits at R3D_TOPSLOT(tsp) and each slot below halves both dimensions,
   down to 1. Each level's pitch is its own width: the documents give
   TEX_PITCH only for the largest map and say nothing about the pitch of
   the smaller ones, so this is modeled. */
static void
r3d_level_dims(uint32_t tsp, int slot, uint32_t *lw, uint32_t *lh)
{
    int      shift = R3D_TOPSLOT(tsp) - slot;
    uint32_t w     = 1u << (tsp & 0xf);
    uint32_t h     = 1u << ((tsp >> 8) & 0xf);

    if (shift < 0)
        shift = 0;
    if (shift > 31)
        shift = 31;
    w >>= shift;
    h >>= shift;
    *lw = w ? w : 1;
    *lh = h ? h : 1;
}

/* S3TC block type in bits [27:26] of the stage's texture control
   register (PRIM_TEX_CNTL_C or SEC_TEX_CNTL_C): 1 = DXT1, 2 = DXT2/3,
   3 = DXT4/5. Not documented: the CCE 3D supplement lists [31:26] as
   reserved. The Windows 98 Direct3D driver gives its DXTn textures
   datatype 0 and sets these bits (0x04000080, 0x08000080 and 0x0c000080
   for DXT1, DXT3 and DXT5 in captured traffic). It writes them only with
   datatype 0 and leaves old values there otherwise, so they are read
   only when the datatype is 0. */
#define R3D_S3TC_CLASS(cntl) ((((cntl) >> 16) & 0xf) ? 0u : (((cntl) >> 26) & 3u))

/* Byte size of one mip level: datatype 0 is S3TC blocks (8 bytes per
   4x4 block for DXT1, 16 for DXT2-5); the 8 bpp formats take 1 byte per
   texel; 32 bpp and RGB888 take 4 (RGB888 is 3 packed bytes, padded here
   to 4 so the size stays a power of two); the rest take 2. lw and lh are
   powers of two, so the result is a power of two and at least 8. */
uint32_t
r3d_level_bytes(uint32_t dt, uint32_t s3tc, uint32_t lw, uint32_t lh)
{
    if (dt == 0)
        return ((lw + 3u) >> 2) * ((lh + 3u) >> 2) * ((s3tc >= 2u) ? 16u : 8u);
    if (dt == 1 || dt == 2 || dt == 7 || dt == 8 || dt == 9)
        return lw * lh; /* CI4 (one texel per byte), CI8, RGB332, Y8,
                           RGB8: 1 byte per texel */
    return lw * lh * ((dt == 6 || dt == 5 || dt == 14) ? 4u : 2u);
}

/* Row bytes of a level, for the formats the tile transform covers. It
   returns 0 for S3TC block rows and packed RGB888, whose tiled layout no
   document describes; those levels are sampled linearly, with a one-time
   log line at the slot resolve. */
uint32_t
r3d_level_pitch_b(uint32_t dt, uint32_t lw)
{
    if (dt == 0 || dt == 5)
        return 0;
    if (dt == 1 || dt == 2 || dt == 7 || dt == 8 || dt == 9)
        return lw;
    return lw * ((dt == 6 || dt == 14) ? 4u : 2u);
}

/* Byte extent of one tiled mip level: whole tile rows of 16 lines, so a
   level shorter than 16 lines still takes a full tile row. lw and the
   texel sizes are powers of two, so the result is too. The caller has
   checked r128_tiled_ok. */
static inline uint32_t
r3d_level_bytes_tiled(uint32_t pitch_b, uint32_t lh)
{
    return pitch_b * (lh < 16u ? 16u : lh);
}

/* YCbCr to ARGB8888 for the YUV texture datatypes: the device's shared
   BT.601 matrix (r128_yuv_to_rgb) with the texel's alpha on top. */
static inline uint32_t
r3d_yuv_to_argb(uint32_t a, int y, int cb, int cr)
{
    return (a << 24) | r128_yuv_to_rgb(y, cb, cr);
}

/* The chroma-key color and mask registers hold raw texel values: in
   captured Windows 2000 Direct3D traffic the driver keys RGB565 textures
   with 0x07ff (565 cyan) and mask 0xffffffff. The compare sees the texel
   after conversion to ARGB8888, so the key and the mask go through the
   same bit mapping as the texel; equality is kept exactly. Datatype 6
   needs no change. CI4 and CI8 pass through: the key is modeled as an
   index, not a palette color, because in captured Windows 98 Direct3D
   traffic the driver keys CI8 textures with key 0 and mask 0xffffffff,
   and index 0 holds a different color in each texture's palette. S3TC
   also passes through unchanged: how the chip keys a compressed texel is
   not documented. */
static uint32_t
r3d_ck_to_argb(uint32_t dt, uint32_t v)
{
    switch (dt) {
        case 3: /* ARGB1555 */
            return r3d_argb1555_to_argb(v);
        case 4: /* RGB565: no opaque alpha added. The key has no alpha
                   bits, so the converted mask must not cover any. */
            return r3d_rgb565_to_rgb(v);
        case 15: /* ARGB4444 */
            return r3d_argb4444_to_argb(v);
        case 5: /* RGB888 */
            return 0xff000000 | (v & 0x00ffffff);
        case 7: /* RGB332 */
            return 0xff000000 | ((v & 0xe0) << 16) | ((v & 0x1c) << 11) | ((v & 0x03) << 6);
        case 8: /* Y8 */
            return 0xff000000 | ((v & 0xff) * 0x00010101u);
        case 9: /* RGB8 */
            return (v & 0xff) * 0x01010101u;
        case 13: /* alpha and intensity 8:8, the texel fetch's mapping */
            return ((v & 0xff00u) << 16) | ((v & 0xffu) * 0x010101u);
        case 11: /* YUV texels compare after conversion to RGB. The matrix
                    clamps, so two YUV keys can map to the same RGB
                    value. The key holds one texel: Y, U, (unused), V
                    from the low byte up for the 422 types (the second Y
                    of the pair is ignored), and the texel's own lanes
                    for 444. */
        case 12:
            return r3d_yuv_to_argb(0xffu, (int) (v & 0xff), (int) ((v >> 8) & 0xff),
                                   (int) ((v >> 24) & 0xff));
        case 14:
            return r3d_yuv_to_argb(v >> 24, (int) ((v >> 16) & 0xff),
                                   (int) ((v >> 8) & 0xff), (int) (v & 0xff));
        default:
            return v;
    }
}

/* Convert one float window coordinate to fixed point on the subpixel
   grid, in subpixel units. The vertex FPU truncates or rounds to nearest
   by PM4_VC_FPU_SETUP FPU_ROUND_EN (bit 15) (CCE 3D supplement,
   PM4_VC_FPU_SETUP); Mesa r128, xf86-video-r128 and the Windows 98
   Direct3D driver all select truncate. lim is the format's range in
   subpixel units: 2^14 for S.12.2 and 2^15 for S.11.4, the two formats
   SUB_PIX_AMNT selects (RRG: WINDOW_XY_OFFSET, p. 3-249 / PDF 267).
   NaN and out-of-range values are clamped: drivers clip before they
   submit, so this only guards against a malformed draw and does not
   model the chip. */
static int32_t
r3d_snap(float v, float subf, int rnd, int32_t lim)
{
    float s = v * subf;

    if (!(s >= (float) -lim))
        return -lim; /* also catches NaN */
    if (s >= (float) lim)
        return lim - 1;
    return rnd ? (int32_t) lrintf(s) : (int32_t) floorf(s);
}

/* A vertex's window position in subpixel units: snapped to the subpixel
   grid, then moved by WINDOW_XY_OFFSET, which counts in subpixels (RRG:
   WINDOW_XY_OFFSET, p. 3-249 / PDF 267). Every lane places a vertex
   here. */
static inline void
r3d_position(const rage128_draw_state_t *ds, const r3d_vtx_t *v, int32_t *x, int32_t *y)
{
    *x = r3d_snap(v->x, ds->subf, ds->rnd, ds->slim) + ds->woxi;
    *y = r3d_snap(v->y, ds->subf, ds->rnd, ds->slim) + ds->woyi;
}

void
rage128_3d_position(const rage128_draw_state_t *ds, const r3d_vtx_t *v, int32_t *x, int32_t *y)
{
    r3d_position(ds, v, x, y);
}

/* Cylindrical wrap of one texture coordinate over a triangle, enabled by
   PRIM_TEX_WRAP_S / _T (SDK: Texture Mapping, p. 6-41 / PDF 153). The
   SDK gives no rule; the model uses Direct3D's definition of texture
   wrapping: interpolate along the shorter way round, with 0.0 and 1.0
   the same place. The vertex whose two edges both span more than half
   the texture is the one across the seam. If it is the low end it moves
   up one period, otherwise the other two do; moving always upward keeps
   a tiled address in range. Any other pattern, including an
   inconsistent one, is left alone. The test order and direction follow
   the Windows 98 Direct3D driver's own software version of the wrap
   (RE: ati3draa.dll @b00f14f3); what the chip does with an inconsistent
   triangle is not documented. u are the raw coordinates, p the size of
   one period on each vertex's stored interpolant. */
void
r3d_cyl_wrap(float u0, float u1, float u2, float p0, float p1, float p2,
             float *o0, float *o1, float *o2)
{
    float e20 = fabsf(u2 - u0), e12 = fabsf(u1 - u2), e01 = fabsf(u0 - u1);

    if (e20 > 0.5f && e12 > 0.5f) {
        if (u2 < u1)
            *o2 += p2;
        else {
            *o0 += p0;
            *o1 += p1;
        }
    } else if (e12 > 0.5f && e01 > 0.5f) {
        if (u1 < u0)
            *o1 += p1;
        else {
            *o0 += p0;
            *o2 += p2;
        }
    } else if (e01 > 0.5f && e20 > 0.5f) {
        if (u0 < u2)
            *o0 += p0;
        else {
            *o1 += p1;
            *o2 += p2;
        }
    }
}

/* Vertex size in dwords for a VC_FORMAT word: x, y and z are always
   present, and each flag adds its field (SDK: Table F-43, p. F-50 /
   PDF 340). The sizes agree with the format-to-stride table of the
   Windows 98 OpenGL driver, which lists all four specular combinations
   for each base format. */
static uint32_t
rage128_3d_vertex_dwords(uint32_t fmt)
{
    uint32_t n = 3;

    if (fmt & RAGE128_VCF_RHW)
        n += 1;
    if (fmt & RAGE128_VCF_DIFFUSE_BGR)
        n += 3; /* blue, green, red floats */
    if (fmt & RAGE128_VCF_DIFFUSE_A)
        n += 1; /* alpha float */
    if (fmt & RAGE128_VCF_DIFFUSE_ARGB)
        n += 1;
    if (fmt & RAGE128_VCF_SPEC_BGR)
        n += 3; /* blue, green, red floats (driver table: 0x016 = 0x006 + 3) */
    if (fmt & RAGE128_VCF_SPEC_F)
        n += 1; /* fog float, own dword (driver table: 0x026 = 0x006 + 1) */
    if (fmt & RAGE128_VCF_SPEC_FRGB)
        n += 1; /* packed specular and fog dword, as Mesa r128 sends it */
    if (fmt & RAGE128_VCF_S_T)
        n += 2;
    if (fmt & RAGE128_VCF_S2_T2)
        n += 2;
    if (fmt & RAGE128_VCF_RHW2)
        n += 1; /* 1/w of the second coordinate set */
    return n;
}

/* Fetch one vertex (stride dwords) from the vertex buffer at base +
   idx * stride dwords, through the GART, and decode it by VC_FORMAT.
   Returns 0 if any read fails, and the caller then abandons the draw.
   The widest format in the OpenGL driver's stride table is 17 dwords
   (0x3b7: xyz, rhw, float diffuse, float specular, fog, two coordinate
   sets, rhw2); the scratch buffer holds 20. */
static int
r3d_fetch_vertex(rage128_t *dev, uint32_t base, uint32_t stride,
                 uint32_t idx, uint32_t fmt, r3d_vtx_t *out)
{
    uint32_t        vdw[20];
    uint32_t        j;
    r128_bus_span_t sp = { 0 }; /* one vertex: one page, two when it straddles */

    if (stride == 0 || stride > 20)
        return 0;
    for (j = 0; j < stride; j++) {
        if (!rage128_pm4_span_read(dev, &sp, base + (idx * stride + j) * 4, &vdw[j]))
            return 0;
    }
    r3d_decode_vertex(fmt, vdw, out);
    return 1;
}

/* Start a new draw generation in the indexed-walk vertex cache. When the
   32-bit generation counter wraps, every entry is cleared, since an old
   tag could equal a reused value. */
static void
r3d_vtx_cache_begin(rage128_t *dev)
{
    struct rage128_vtx_cache *vc = &dev->vtx_cache;

    if (++vc->cur == 0) {
        if (vc->cap)
            memset(vc->gen, 0, vc->cap * sizeof(*vc->gen));
        vc->cur = 1;
    }
}

/* r3d_fetch_vertex for the indexed walk: repeat references to a source
   index are served from the per-draw cache, so each distinct vertex pays
   for the per-dword GART reads and the VC_FORMAT decode once per draw.
   base, stride and fmt are fixed within a draw, so the index alone is
   the key. A failed fetch is not cached, so a failure abandons the draw
   exactly as without the cache; if memory runs out the fetch goes
   uncached. Submit thread only. */
static int
r3d_fetch_vertex_cached(rage128_t *dev, uint32_t base, uint32_t stride,
                        uint32_t idx, uint32_t fmt, r3d_vtx_t *out)
{
    struct rage128_vtx_cache *vc = &dev->vtx_cache;

    if (idx >= vc->cap) { /* indices are 16-bit, so cap stops at 65536 */
        uint32_t   ncap = vc->cap ? vc->cap : 1024;
        r3d_vtx_t *nv;
        uint32_t  *ng;

        while (ncap <= idx)
            ncap <<= 1;
        nv = (r3d_vtx_t *) realloc(vc->v, ncap * sizeof(*nv));
        if (nv)
            vc->v = nv;
        ng = (uint32_t *) realloc(vc->gen, ncap * sizeof(*ng));
        if (ng)
            vc->gen = ng;
        if (!nv || !ng)
            return r3d_fetch_vertex(dev, base, stride, idx, fmt, out);
        memset(vc->gen + vc->cap, 0, (ncap - vc->cap) * sizeof(*ng));
        vc->cap = ncap;
    }
    if (vc->gen[idx] == vc->cur) {
        *out = vc->v[idx];
        return 1;
    }
    if (!r3d_fetch_vertex(dev, base, stride, idx, fmt, out))
        return 0;
    vc->v[idx]   = *out;
    vc->gen[idx] = vc->cur;
    return 1;
}

/* Make room in the texture staging arena for `total` more bytes, for the
   draw about to be staged. The arena grows only at a batch boundary: if
   the bytes do not fit, the pending batch is flushed first, and only
   then is the arena reallocated. (In parallel mode the flush joins the
   workers and sets used back to zero; in the serial lanes it empties the
   arena, with the levels kept for the batch.) So a realloc never moves
   the arena while a worker holds a pointer into it, and the reset never
   overwrites a level of the current draw, because this runs before any
   of them is staged. Submit thread only. */

static void
r3d_stage_reserve(rage128_t *dev, uint32_t total)
{
    struct rage128_tex_stage *ts = &dev->tex_stage;

    if (ts->used + total <= ts->cap)
        return;

    if (ts->used)
        ts->n_rec_wrap++;      /* forced by a full arena: count it as a wrap */
    rage128_raster_flush(dev); /* parallel: render and recycle; serial: recycle */

    if (ts->used + total > ts->cap) {
        uint32_t ncap = ts->cap ? ts->cap : (1u << 20);
        uint8_t *na;

        while (ncap < ts->used + total)
            ncap <<= 1;
        na = (uint8_t *) realloc(ts->arena, ncap);
        if (!na)
            return; /* out of memory: r3d_stage_level finds no room */
        ts->arena = na;
        ts->cap   = ncap;
        ts->n_grow++;
    }
}

/* Key of a staged level, and its first bucket in the cached-entry index
   (a multiplicative hash; the index has twice as many buckets as the
   table has entries, so a probe stays short). */
static int
r3d_tex_ent_is(const struct rage128_tex_ent *e, uint32_t key, uint32_t len,
               uint32_t tbpp, uint32_t tiled_pb)
{
    return e->vm_base == key && e->len == len && e->tbpp == tbpp
        && e->tiled_pb == tiled_pb;
}

static uint32_t
r3d_tex_idx_hash(uint32_t key, uint32_t len, uint32_t tiled_pb)
{
    return ((key * 2654435761u) ^ (len * 2246822519u) ^ (tiled_pb * 3266489917u))
        >> 21; /* 11 bits: 2 * R128_TEX_CACHE_ENTS buckets */
}

/* The cached entry with this key, or -1. A key has at most one bucket:
   an insert of a key already present takes over its bucket. Under the
   lock. */
static int
r3d_tex_idx_find(const struct rage128_tex_stage *ts, uint32_t key,
                 uint32_t len, uint32_t tbpp, uint32_t tiled_pb)
{
    const uint32_t m = 2u * R128_TEX_CACHE_ENTS - 1u;

    for (uint32_t b = r3d_tex_idx_hash(key, len, tiled_pb) & m;; b = (b + 1u) & m) {
        uint32_t v = ts->idx[b];

        if (!v)
            return -1;
        if (v <= ts->ent_count && r3d_tex_ent_is(&ts->ent[v - 1u], key, len, tbpp, tiled_pb))
            return (int) (v - 1u);
    }
}

static void
r3d_tex_idx_insert(struct rage128_tex_stage *ts, uint32_t slot)
{
    const struct rage128_tex_ent *e = &ts->ent[slot];
    const uint32_t                m = 2u * R128_TEX_CACHE_ENTS - 1u;

    for (uint32_t b = r3d_tex_idx_hash(e->vm_base, e->len, e->tiled_pb) & m;;
         b = (b + 1u) & m) {
        uint32_t v = ts->idx[b];

        if (!v || (v <= ts->ent_count
                   && r3d_tex_ent_is(&ts->ent[v - 1u], e->vm_base, e->len, e->tbpp,
                                     e->tiled_pb))) {
            ts->idx[b] = (uint16_t) (slot + 1u);
            return;
        }
    }
}

/* Drop the dead and stale cached entries and rebuild the index. Run only
   when the table is full, so a dead entry costs nothing until then.
   Under the lock. */
static void
r3d_tex_ent_compact(struct rage128_tex_stage *ts)
{
    uint32_t n = 0;

    for (uint32_t i = 0; i < ts->ent_count; i++)
        if (!ts->ent[i].dead && ts->ent[i].gen == ts->tgen)
            ts->ent[n++] = ts->ent[i];
    memset(ts->idx, 0, sizeof(ts->idx));
    ts->ent_count = n;
    ts->ent_dead  = 0;
    for (uint32_t i = 0; i < n; i++)
        r3d_tex_idx_insert(ts, i);
}

/* The levels the CPU lanes keep for a batch (rage128_t tex_stage
   keep_lo). These helpers and r3d_keep_reached run on the submit thread.

   r3d_keep_stored: has a store from outside the 3D engine landed under
   the kept range since the capture last looked? keep_any is tested
   first, so a capture pays one load while nothing stores. On a hit the
   marks under the range are cleared: the caller drops every kept level,
   and a mark left set between two levels would drop them again on every
   later capture. */
static int
r3d_keep_stored(struct rage128_tex_stage *ts)
{
    uint32_t g0  = ts->keep_lo >> R128_TEX_KEEP_SHIFT;
    uint32_t g1  = (ts->keep_hi - 1u) >> R128_TEX_KEEP_SHIFT;
    int      hit;

    if (!atomic_load_explicit(&ts->keep_any, memory_order_acquire))
        return 0;
    atomic_store_explicit(&ts->keep_any, 0, memory_order_release);
    atomic_thread_fence(memory_order_seq_cst);
    hit = atomic_exchange_explicit(&ts->keep_all, 0, memory_order_acq_rel);
    for (uint32_t g = g0; g <= g1 && !hit; g++)
        hit = atomic_load_explicit(&ts->keep_pg[g], memory_order_acquire);
    if (hit)
        for (uint32_t g = g0; g <= g1; g++)
            atomic_store_explicit(&ts->keep_pg[g], 0, memory_order_relaxed);
    return hit;
}

/* A store mark of 64 KB piece g was found set while the marks of a level
   about to be copied were being cleared. The mark is shared by every
   kept level with source bytes in the piece, and the copy about to be
   made refreshes only its own level, so each of those levels stops being
   kept here. In the serial lanes it still serves the draw being
   captured if that draw staged it, and is staged again by the next draw
   that binds it; in the parallel lane no later lookup finds it, and the
   draws already queued keep its arena bytes. The kept range is left as
   it is; it only has to cover the kept levels. */
static void
r3d_keep_end_piece(struct rage128_tex_stage *ts, uint32_t g)
{
    uint32_t lo = g << R128_TEX_KEEP_SHIFT;
    uint32_t hi = lo + (1u << R128_TEX_KEEP_SHIFT);

    r128_texcache_lock(ts);
    for (uint32_t i = 0; i < ts->pde_count; i++)
        if (ts->pde[i].keep && ts->pde[i].src_lo < hi && ts->pde[i].src_hi > lo)
            ts->pde[i].keep = 0;
    r128_texcache_unlock(ts);
}

/* Start a serial CPU draw's staging. The kept levels stay unless the
   draw before this one rendered into their source (keep_redo) or a store
   landed in it; the other per-batch entries, levels in AGP memory, last
   one draw and are removed here. With nothing kept the arena is empty
   again, which bounds it for a batch that keeps no level. */
static void
r3d_keep_begin(rage128_t *dev)
{
    struct rage128_tex_stage *ts   = &dev->tex_stage;
    uint32_t                  n    = 0;
    int                       drop = ts->keep_redo;

    ts->keep_redo = 0;
    if (!drop && ts->keep_hi != ts->keep_lo)
        drop = r3d_keep_stored(ts);
    r128_texcache_lock(ts);
    if (!drop)
        for (uint32_t i = 0; i < ts->pde_count; i++)
            if (ts->pde[i].keep)
                ts->pde[n++] = ts->pde[i];
    ts->pde_count = n;
    if (!n) {
        if (ts->used)
            ts->n_rec_draw++;
        ts->used = 0;
        r128_texcache_reset_locked(ts);
        ts->src_lo = 0;
        ts->src_hi = 0;
    }
    r128_texcache_unlock(ts);
}

/* Start a parallel CPU draw's staging. Draws queued earlier in the batch
   still read their levels from the arena, so nothing in it is released
   here. When a store from outside the 3D engine has landed under the
   source range of the batch's levels in local memory, the whole
   per-batch table ends, the way the enqueue-path flush ends it: the
   entry count returns to zero and gen moves on, so this draw and the
   later ones copy their levels again at fresh offsets while the queued
   draws keep the copies they were captured with. A table already ended
   by such a flush leaves only the range to empty. */
static void
r3d_par_begin(rage128_t *dev)
{
    struct rage128_tex_stage *ts = &dev->tex_stage;

    if (ts->keep_hi == ts->keep_lo)
        return;
    if (ts->pde_count && !r3d_keep_stored(ts))
        return;
    r128_texcache_lock(ts);
    if (ts->pde_count) {
        ts->pde_count = 0;
        ts->gen++;
    }
    ts->keep_lo = 0;
    ts->keep_hi = 0;
    r128_texcache_unlock(ts);
}

/* The store marks of the levels cached with a GPU backend (rage128_t
   tex_stage cst_pg). These helpers run on the submit thread, under the
   lock.

   r3d_cst_touches: does a level whose source is [lo, hi), read through
   vram_mask m, have a byte in the pages p0 to p1 of the marks? A source
   that runs past the end of memory wraps to page 0, as the marks of a
   store into it do. */
static int
r3d_cst_touches(uint32_t m, uint32_t lo, uint32_t hi, uint32_t p0, uint32_t p1)
{
    uint32_t a = (lo & m) >> R128_TEX_CST_SHIFT;
    uint32_t b = ((hi - 1u) & m) >> R128_TEX_CST_SHIFT;

    if (hi - lo > m)
        return 1;
    return a <= b ? a <= p1 && b >= p0 : p0 <= b || p1 >= a;
}

/* r3d_cst_set: has a store been reported under the source [lo, hi) of a
   cached level since its marks were last taken? */
static int
r3d_cst_set(rage128_t *dev, uint32_t lo, uint32_t hi)
{
    struct rage128_tex_stage *ts = &dev->tex_stage;
    uint32_t                  m  = dev->vram_mask;

    if (atomic_load_explicit(&ts->cst_all, memory_order_acquire))
        return 1;
    if (hi - lo > m) {
        lo = 0;
        hi = m + 1u;
    }
    for (uint64_t a = lo & ~((1u << R128_TEX_CST_SHIFT) - 1u); a < hi;
         a += 1u << R128_TEX_CST_SHIFT) {
        if (atomic_load_explicit(&ts->cst_pg[((uint32_t) a & m) >> R128_TEX_CST_SHIFT],
                                 memory_order_acquire))
            return 1;
    }
    return 0;
}

/* r3d_cst_end: end every cached level with a source byte in the pages
   p0 to p1, the way a store into it ends it. The combined source range
   and the page bits keep covering the ended levels, which both allow. */
static void
r3d_cst_end(struct rage128_tex_stage *ts, uint32_t m, uint32_t p0, uint32_t p1)
{
    for (uint32_t i = 0; i < ts->ent_count; i++)
        if (!ts->ent[i].dead && ts->ent[i].gen == ts->tgen
            && r3d_cst_touches(m, ts->ent[i].src_lo, ts->ent[i].src_hi, p0, p1)) {
            ts->ent[i].dead = 1;
            ts->ent_dead++;
        }
}

/* r3d_cst_take: clear the marks under the source [lo, hi) of a level
   that is about to be copied, so a mark found later means a store the
   copy may lack. A mark that is set may stand for a store into another
   cached level with bytes in the same page, and a lookup of that level
   could not tell once the mark is gone, so every cached level
   under a mark taken here ends with it (consecutive set pages are ended
   in one pass over the table); cst_all taken ends every cached level.
   The exchange reads the writer's release store, which follows the
   writer's bytes, so the copy that comes after it reads those bytes. The
   fence states the same order for the plain loads of the copy on every
   host: all the exchanges are complete before the first byte is read. */
static void
r3d_cst_take(rage128_t *dev, uint32_t lo, uint32_t hi)
{
    struct rage128_tex_stage *ts  = &dev->tex_stage;
    uint32_t                  m   = dev->vram_mask;
    uint32_t                  r0  = 0;
    uint32_t                  r1  = 0;
    int                       run = 0;

    if (atomic_exchange_explicit(&ts->cst_all, 0, memory_order_acq_rel))
        r3d_cst_end(ts, m, 0, m >> R128_TEX_CST_SHIFT);
    if (hi - lo > m) {
        lo = 0;
        hi = m + 1u;
    }
    for (uint64_t a = lo & ~((1u << R128_TEX_CST_SHIFT) - 1u); a < hi;
         a += 1u << R128_TEX_CST_SHIFT) {
        uint32_t p = ((uint32_t) a & m) >> R128_TEX_CST_SHIFT;

        if (!atomic_exchange_explicit(&ts->cst_pg[p], 0, memory_order_acq_rel))
            continue;
        if (run && p == r1 + 1u) {
            r1 = p;
            continue;
        }
        if (run)
            r3d_cst_end(ts, m, r0, r1);
        run = 1;
        r0  = p;
        r1  = p;
    }
    if (run)
        r3d_cst_end(ts, m, r0, r1);
    atomic_thread_fence(memory_order_seq_cst);
}

/* Stage the mip level at card address vm, len bytes, and return its byte
   offset in the arena, or R128_TEX_STAGE_NONE when there is no room (see
   r3d_stage_textures for what the caller then does). A failed read still
   stages, with the bus master-abort value. r3d_stage_reserve has already
   made room, so this never grows the arena. cacheable selects the GPU
   backend's table of levels cached across draws; keep marks a per-batch
   entry whose source the store marks watch (a level wholly in local
   memory, in the CPU lanes); par is the parallel CPU lane, where a
   per-batch entry serves the whole batch. Submit thread only. */
static uint32_t
r3d_stage_level(rage128_t *dev, uint32_t key, uint32_t vm, uint32_t len,
                uint32_t tbpp, uint32_t tiled_pb, int cacheable, int keep, int par)
{
    struct rage128_tex_stage *ts = &dev->tex_stage;
    uint32_t                  off;
    uint32_t                  tg;
    uint32_t                  slo  = 0;
    uint32_t                  shi  = 0;
    int                       live = 0;
    int                       prev = -1;

    /* key is the raw offset register value. Its tile-mode bits [31:30]
       tell a detiled staging from a linear one at the same address, so
       the two never share an entry; tiled_pb completes the key, because
       two shapes of the same byte length detile to different layouts.
       Per-batch entries are checked against gen and last one batch,
       or are kept and last until r3d_keep_begin drops them. In the
       parallel lane a watched entry also has to be still marked keep,
       which a store mark found set takes away (r3d_keep_end_piece), and
       an entry that is not watched is only a candidate: its level is
       read again below and compared with it;
       cached entries are checked against the cache generation and last
       until a store lands in their own source bytes or the arena is
       reset; one with a store mark set under its source is not returned,
       because the store that set the mark may have come after the level
       was copied (rage128_t tex_stage cst_pg), and the level is copied
       again below. A key is always cacheable or always not (the address
       decides it), so each kind is looked up in its own table. The lookup
       runs under the lock because a store on the CPU thread can end an
       entry at any time. */
    r128_texcache_lock(ts);
    tg = ts->tgen;
    if (cacheable) {
        int i = r3d_tex_idx_find(ts, key, len, tbpp, tiled_pb);

        if (i >= 0 && ts->ent[i].gen == tg && !ts->ent[i].dead
            && !r3d_cst_set(dev, ts->ent[i].src_lo, ts->ent[i].src_hi)) {
            ts->n_hit++;
            ts->ent[i].used_lap = ts->lap;
            off = ts->ent[i].arena_off;
            r128_texcache_unlock(ts);
            return off;
        }
    } else
        for (uint32_t i = 0; i < ts->pde_count; i++) {
            const struct rage128_tex_ent *e = &ts->pde[i];

            if (!(par ? e->gen == ts->gen && (!keep || e->keep)
                      : e->gen == ts->gen || (keep && e->keep))
                || !r3d_tex_ent_is(e, key, len, tbpp, tiled_pb))
                continue;
            if (par && !keep) {
                prev = (int) i;
                break;
            }
            off = e->arena_off;
            r128_texcache_unlock(ts);
            return off;
        }

    /* Place levels on 16-byte boundaries: the GPU kernel reads the arena
       as 16-bit and 32-bit word arrays and needs aligned level bases
       (the CPU sampler is byte-addressed and does not care). */
    off = (ts->used + 15u) & ~15u;
    if (!ts->arena || off + len > ts->cap || off < ts->used) {
        r128_texcache_unlock(ts);
        return R128_TEX_STAGE_NONE;
    }

    if (cacheable) {
        /* Publish the source range before any bytes are copied, and
           widen the combined source range over it, so a store during the
           copy is seen: it marks the copy, which may then hold bytes from
           before that store, and the copy is not cached. A tiled gather
           reads whole tile rows, more than the linear image's size. */
        slo = vm;
        shi = vm + (tiled_pb ? r3d_level_bytes_tiled(tiled_pb, len / tiled_pb) : len);
        ts->cp_lo  = slo;
        ts->cp_hi  = shi;
        ts->cp_hit = 0;
        if (ts->pg_tgen != tg) {
            r128_texcache_pg_clear(ts);
            ts->pg_tgen = tg;
        }
        r128_texcache_pg_set(ts, slo, shi);
        if (ts->src_hi == ts->src_lo) {
            ts->src_lo = slo;
            ts->src_hi = shi;
        } else {
            if (slo < ts->src_lo)
                ts->src_lo = slo;
            if (shi > ts->src_hi)
                ts->src_hi = shi;
        }
        /* Take the level's store marks before its bytes are read. An
           entry of this level that the lookup above passed over for a
           set mark ends here with the mark. */
        r3d_cst_take(dev, slo, shi);
    }
    r128_texcache_unlock(ts);

    if (keep) {
        /* A level about to be kept: clear the store marks of its source
           before copying it, so a mark found later means a store the copy
           may lack. The fence puts the cleared marks ahead of the copy's
           reads: a store whose mark this clear erased has its bytes in
           memory by then. A mark that was set may also stand for a store
           into another kept level of the same 64 KB piece, made since the
           capture last looked, so the exchange reports it and those
           levels end (r3d_keep_end_piece); no mark is erased without
           that. The first kept level of a batch also clears the two
           summary flags, which stores made while nothing was kept have
           left set; with nothing kept, nothing depends on them. */
        slo = vm;
        shi = vm + r3d_level_bytes_tiled(tiled_pb, len / tiled_pb);
        if (ts->pde_count >= R128_TEX_BATCH_ENTS)
            keep = 0; /* no entry to record it in: staged for this draw only */
        else {
            if (ts->keep_hi == ts->keep_lo) {
                atomic_store_explicit(&ts->keep_all, 0, memory_order_relaxed);
                atomic_store_explicit(&ts->keep_any, 0, memory_order_relaxed);
            }
            for (uint32_t g = slo >> R128_TEX_KEEP_SHIFT;
                 g <= (shi - 1u) >> R128_TEX_KEEP_SHIFT; g++)
                if (atomic_exchange_explicit(&ts->keep_pg[g], 0, memory_order_acq_rel))
                    r3d_keep_end_piece(ts, g);
            atomic_thread_fence(memory_order_seq_cst);
        }
    }

    if (tiled_pb) {
        /* Tiled level: gather its detiled linear image, so every lane
           samples it with its linear path. The local and AGP parts are
           resolved run by run; a failed AGP part gets the master-abort
           value, as in the linear path below. */
        if (!r128_card_copy_tiled(dev, vm, tiled_pb, 0, ts->arena + off, len, 0))
            memset(ts->arena + off, 0xff, len);
    } else if (!rage128_pm4_bus_read_block(dev, vm, ts->arena + off, len))
        /* A failed AGP read stages the PCI master-abort value (all
           ones) rather than reading local memory: a failed bus
           transaction does not turn into a frame buffer access. */
        memset(ts->arena + off, 0xff, len);
    if (prev >= 0) {
        /* Parallel lane, a level the store marks cannot watch (any byte
           in AGP memory, or read through the end of installed memory):
           the device sees neither a store into AGP memory nor a changed
           translation, so the level was read again for this draw. Equal
           to the copy an earlier draw of the batch staged: that copy
           serves this draw too and the bytes just read are given back,
           so a batch that binds one unchanged level many times holds one
           copy of it. Different: the new copy stays, the entry points at
           it for the draws that follow, and the earlier draws keep the
           old one. */
        uint32_t old = ts->pde[prev].arena_off;

        if (!memcmp(ts->arena + old, ts->arena + off, len))
            return old;
        r128_texcache_lock(ts);
        ts->pde[prev].arena_off = off;
        r128_texcache_unlock(ts);
    }
    ts->used = off + len;
    if (ts->used > ts->peak_used)
        ts->peak_used = ts->used;
    if (prev >= 0)
        return off;

    r128_texcache_lock(ts);
    if (cacheable) {
        /* Cached only when no store landed in the source during the copy
           and the arena was not reset meanwhile. */
        live      = !ts->cp_hit && ts->tgen == tg;
        ts->cp_lo = 0;
        ts->cp_hi = 0;
    }
    if (!cacheable) {
        if (ts->pde_count < R128_TEX_BATCH_ENTS) {
            struct rage128_tex_ent *e = &ts->pde[ts->pde_count++];

            memset(e, 0, sizeof(*e));
            e->vm_base   = key;
            e->len       = len;
            e->tbpp      = tbpp;
            e->tiled_pb  = tiled_pb;
            e->arena_off = off;
            e->gen       = ts->gen;
            if (keep) {
                e->keep   = 1;
                e->src_lo = slo;
                e->src_hi = shi;
                if (ts->keep_hi == ts->keep_lo) {
                    ts->keep_lo = slo;
                    ts->keep_hi = shi;
                } else {
                    if (slo < ts->keep_lo)
                        ts->keep_lo = slo;
                    if (shi > ts->keep_hi)
                        ts->keep_hi = shi;
                }
            }
        }
    } else if (live) {
        if (ts->ent_count == R128_TEX_CACHE_ENTS && ts->ent_dead)
            r3d_tex_ent_compact(ts);
        if (ts->ent_count < R128_TEX_CACHE_ENTS) {
            struct rage128_tex_ent *e = &ts->ent[ts->ent_count];

            e->vm_base   = key;
            e->len       = len;
            e->tbpp      = tbpp;
            e->tiled_pb  = tiled_pb;
            e->arena_off = off;
            e->gen       = tg;
            e->src_lo    = slo;
            e->src_hi    = shi;
            e->dead      = 0;
            e->used_lap  = ts->lap;
            ts->ent_count++;
            r3d_tex_idx_insert(ts, ts->ent_count - 1u);
        } else
            ts->n_full++;
    }
    r128_texcache_unlock(ts);
    return off;
}

/* Byte length of one mip level as it sits in card memory: the linear
   size, or whole tile rows when the level's offset register selects a
   tile mode the transform covers. */
static uint32_t
r3d_tex_level_len(uint32_t cntl, uint32_t raw_off, uint32_t lw, uint32_t lh)
{
    uint32_t dt = (cntl >> 16) & 0xf;

    if (raw_off >> 30) {
        uint32_t pb = r3d_level_pitch_b(dt, lw);

        if (r128_tiled_ok(1u, pb))
            return r3d_level_bytes_tiled(pb, lh);
    }
    return r3d_level_bytes(dt, R3D_S3TC_CLASS(cntl), lw, lh);
}

/* One stage's values for the staging passes: returns whether the stage
   is enabled, and gives its TEX_SIZE_PITCH_C half, its top slot clamped
   to 0..10, and its texture control register. */
static int
r3d_stage_slots(const rage128_raster_state_t *rs, int st, uint32_t *tsp,
                int *top, uint32_t *cntl)
{
    uint32_t tc = rs->t3d.tex_cntl;

    if (!(st ? (tc & R3D_TC_SEC_EN) : (tc & R3D_TC_TEX_EN)))
        return 0;
    *tsp = R3D_TSP_HALF(rs, st);
    *top = R3D_TOPSLOT(*tsp);
    if (*top < 0)
        *top = 0;
    if (*top > 10)
        *top = 10;
    *cntl = st ? rs->t3d.sec_tex_cntl : rs->t3d.prim_tex_cntl;
    return 1;
}

/* One mip level's staging plan. r3d_stage_level_plan returns whether the
   level is staged at all: a level in AGP memory is, because the lane
   cannot read the bus, detiled when the transform covers its tile mode.
   Any other level is read in place in VRAM, as the chip does. */
typedef struct r3d_stage_lvl_t {
    uint32_t raw, vm, pb, llh, llen;
    int      tcov, is_agp;
} r3d_stage_lvl_t;

static int
r3d_stage_level_plan(const rage128_raster_state_t *rs, int st, uint32_t tsp,
                     uint32_t cntl, int s, r3d_stage_lvl_t *l)
{
    uint32_t llw;

    l->raw = st ? rs->t3d.sec_tex_offset[s] : rs->t3d.prim_tex_offset[s];
    l->vm  = l->raw & R3D_OFFSET_MASK;
    r3d_level_dims(tsp, s, &llw, &l->llh);
    l->pb     = r3d_level_pitch_b((cntl >> 16) & 0xf, llw);
    l->tcov   = (l->raw >> 30) != 0 && r128_tiled_ok(1u, l->pb);
    l->llen   = r3d_tex_level_len(cntl, l->raw, llw, l->llh);
    l->is_agp = r128_card_is_agp(l->vm)
        || (l->llen && r128_card_is_agp(l->vm + l->llen - 1u));
    return l->is_agp;
}

/* Stage the mip levels of the enabled stages that r3d_stage_level_plan
   selects (in AGP memory, or tiled), recording each slot's arena offset
   in rs; R128_TEX_STAGE_NONE means the level is read from VRAM. The
   draw's worst-case need is reserved in one call, so the arena grows
   only between draws. A card address is in AGP memory when bit 25 is
   set: the lower 32 MB of the 3D engine's address space is the frame
   buffer and the upper 32 MB is AGP memory (CCE 3D supplement,
   Z_OFFSET_C), and the drivers seen here set bit 25 on AGP textures.
   Submit thread only. */
static void
r3d_stage_textures(rage128_t *dev, rage128_raster_state_t *rs)
{
    uint32_t        total = 0;
    r3d_stage_lvl_t l;
    int             par   = rage128_gfx3d_defers(dev);
    int             local = 0;

    for (int st = 0; st < 2; st++) {
        uint32_t *stage = st ? rs->sec_stage_off : rs->prim_stage_off;
        uint32_t  tsp, cntl;
        int       top;

        for (int s = 0; s < 11; s++)
            stage[s] = R128_TEX_STAGE_NONE;
        if (!r3d_stage_slots(rs, st, &tsp, &top, &cntl))
            continue;
        for (int s = 0; s <= top; s++)
            if (r3d_stage_level_plan(rs, st, tsp, cntl, s, &l)) {
                total += (l.llen + 15u) & ~15u; /* r3d_stage_level aligns to 16 */
                local |= !r128_card_is_agp(l.vm);
            }
    }

    if (!total)
        return;
    /* The gfx3d lane's draws can render into a level's source in local
       memory; the copy below must read their pixels. */
    if (local)
        rage128_gfx3d_synchronize(dev);

    r3d_stage_reserve(dev, total);

    for (int st = 0; st < 2; st++) {
        uint32_t *stage = st ? rs->sec_stage_off : rs->prim_stage_off;
        uint32_t  tsp, cntl, tbpp;
        int       top;

        if (!r3d_stage_slots(rs, st, &tsp, &top, &cntl))
            continue;
        tbpp = (((cntl >> 16) & 0xf) == 6) ? 4u : 2u;
        for (int s = 0; s <= top; s++) {
            if (!r3d_stage_level_plan(rs, st, tsp, cntl, s, &l))
                continue;
            /* A detiled staging holds the level's linear image. Only
               levels in local memory may stay cached across draws:
               every write to local card memory goes through a device
               path that can invalidate the cache, and writes to AGP
               memory do not. The CPU lanes keep such a level for the
               batch, watched by the store marks, when its source also
               lies inside the installed memory, so that no byte of it
               is read through the vram_mask wrap. A level with any byte
               in AGP memory is read from the bus for every draw in
               every lane; the parallel lane then keeps one copy of it
               for as long as the bytes read stay the same. */
            stage[s] = r3d_stage_level(dev, l.raw, l.vm,
                                       l.tcov ? l.pb * l.llh : l.llen, tbpp,
                                       l.tcov ? l.pb : 0u,
                                       0,
                                       !l.is_agp && l.tcov
                                           && (uint64_t) l.vm + l.llen
                                               <= (uint64_t) dev->vram_mask + 1u,
                                       par);
            if (stage[s] == R128_TEX_STAGE_NONE && l.is_agp)
                rs->stage_dead = 1; /* no room: an AGP level must never be
                                       read from local VRAM, so the draw is
                                       dropped (a local tiled level that
                                       fails to stage is sampled through
                                       the transform instead) */
        }
    }
}

/* Write a staged Z or color buffer (in AGP memory) back to guest memory;
   thin wrappers over the span-stage code. Submit thread only, and only
   at the two points where the arenas are known to be idle: the flush
   barrier (all workers joined) and the start of a serial draw's
   rage128_raster_state_capture. Calling one twice is harmless. */
void
rage128_z_stage_writeback(rage128_t *dev)
{
    r128_span_stage_writeback(dev, &dev->z_stage);
}

void
rage128_c_stage_writeback(rage128_t *dev)
{
    r128_span_stage_writeback(dev, &dev->c_stage);
}

/* Byte extent of a read-modify-write surface (Z or color), bounded by
   the scissor. It must cover every address a draw can compute,
   base + py * rowpx * bpp + px * bpp with px and py up to the inclusive
   bottom-right scissor: (sy1 * rowpx + sx1 + 1) cells, rounded up to a
   dword. Neither surface has a height or size register, so the scissor
   is the only bound a draw gives. The extent is also clamped to the
   bytes left in the 32 MB half (local memory or AGP) the base lies in
   (CCE 3D supplement, Z_OFFSET_C); AGP_APER_OFFSET reads 0x2000000,
   the start of the AGP half (RRG: AGP_APER_OFFSET, p. 3-187 / PDF 205).
   The clamp must stop at that boundary, not at the 64 MB top:
   with a wide-open scissor (8191, 8191) a local surface's extent would
   otherwise cross into the AGP half, the surface would be staged as
   AGP, and the write-back of its tail would land on the guest's ring
   buffer and indirect buffers. */
static uint32_t
r3d_stage_extent(const rage128_raster_state_t *rs,
                 uint32_t vm, uint32_t rowpx, uint32_t bpp, int tiled)
{
    /* signed bounds; a negative one draws nothing, and row 0 covers it */
    int      sx1s = rage128_sx14(rs->sc_bottom_right);
    int      sy1s = rage128_sx14(rs->sc_bottom_right >> 16);
    uint32_t sx1  = sx1s < 0 ? 0 : (uint32_t) sx1s;
    uint32_t sy1  = sy1s < 0 ? 0 : (uint32_t) sy1s;
    /* Tiled rows are spread across whole tile rows, so the extent is
       every tile row through sy1, which covers every transformed
       address. */
    uint64_t extent = tiled
        ? r128_tile_rows_bytes64(sy1, (uint64_t) rowpx * bpp)
        : ((uint64_t) sy1 * rowpx + sx1 + 1u) * bpp;
    uint64_t room   = R128_CARD_AGP_HALF - (vm & (R128_CARD_AGP_HALF - 1u));

    extent = (extent + 3u) & ~3ull;
    if (extent > room)
        extent = room;
    return (uint32_t) extent;
}

/* Per-draw plan for one read-modify-write surface (Z or color): where it
   is, how it is addressed, and whether it must be staged. It has no side
   effects, because the batch guard below needs the same answer before
   any of this draw's staging runs. For these surfaces, being in AGP
   memory (bit 25) is the only reason to stage: the lane cannot reach the
   bus, and svga.vram[addr & vram_mask] would wrap an AGP
   address onto local VRAM. A failed stage drops the draw (stage_dead),
   because a failed AGP transaction must never turn into a frame buffer
   access.

   Tiling alone does not stage a surface. A tiled surface in local
   memory is addressed in place through the tile transform. A linear copy would be a second live copy of
   VRAM that every other engine would have to keep coherent, which costs
   far more than the addressing. A tiled surface in AGP memory is still
   staged, and its copy is made detiled. (Texture levels follow a
   different rule; see r3d_stage_level_plan.) */
typedef struct r3d_surf_plan_t {
    uint32_t vm;     /* surface base in card space                       */
    uint32_t rowb;   /* row bytes: the transform's pitch, tiled only     */
    uint32_t extent; /* bytes this draw's scissor reaches (r3d_stage_extent) */
    int      tiled;
    int      agp;
    int      stage; /* = agp: only AGP-resident surfaces are staged     */
} r3d_surf_plan_t;

/* Z cell size and Z row pitch in pixels, decoded for the staging plan
   and again for the draw state (derived after the plan). Z_PIX_WIDTH
   picks 16, 24 or 32 bits (CCE 3D supplement, Z_STEN_CNTL_C); the 24-bit
   form also uses a 32-bit cell. Z_PITCH is the pitch in units of 8
   pixels (CCE 3D supplement, Z_PITCH_C). Bit 0 of it is ignored, which
   makes Z rows a multiple of 16 pixels. That is not documented: the
   Windows 98 Direct3D driver (version 4.12) writes 81 for a Z surface it
   allocates, clears and everywhere else treats as 640 pixels wide, and
   honoring bit 0 would walk 648-pixel rows off the end of it. */
static inline uint32_t
r3d_z_bpp(const rage128_raster_state_t *rs)
{
    return ((rs->t3d.z_sten_cntl >> 1) & 3) ? 4u : 2u;
}

static inline uint32_t
r3d_z_rowpx(const rage128_raster_state_t *rs)
{
    return (rs->t3d.z_pitch & 0xfffe) * 8u;
}

static void
r3d_plan_zbuffer(const rage128_raster_state_t *rs, r3d_surf_plan_t *p)
{
    uint32_t tc    = rs->t3d.tex_cntl;
    uint32_t zbpp  = r3d_z_bpp(rs);
    uint32_t rowpx = r3d_z_rowpx(rs);

    memset(p, 0, sizeof(*p));
    /* Stencil lives in the Z cell, so STENCIL_EN needs the surface even
       with Z off. With both off the surface is not touched and the plan
       stays empty. */
    if (!(tc & (R3D_TC_Z_EN | R3D_TC_STEN_EN)))
        return;
    p->vm     = rs->t3d.z_offset & R3D_OFFSET_MASK;
    p->rowb   = rowpx * zbpp;
    p->tiled  = r128_tiled_ok((rs->t3d.z_pitch >> 16) & 1u, p->rowb);
    p->extent = r3d_stage_extent(rs, p->vm, rowpx, zbpp, p->tiled);
    /* The extent is clamped to the base's half, so both ends always
       agree; testing the last byte too only guards against that clamp
       breaking. */
    p->agp = r128_card_is_agp(p->vm)
        || r128_card_is_agp(p->vm + p->extent - 1u);
    p->stage = p->agp;
}

/* The same plan for the color target. Without it, a dst_offset in AGP
   memory (bit 25) would wrap through vram_mask onto local VRAM and draw
   over the frame buffer. */
static void
r3d_plan_cbuffer(const rage128_raster_state_t *rs, r3d_surf_plan_t *p)
{
    memset(p, 0, sizeof(*p));
    p->vm     = rs->dst_offset;
    p->rowb   = rs->dst_pitch * rs->dst_bpp;
    p->tiled  = r128_tiled_ok(rs->dst_tiled, p->rowb);
    p->extent = r3d_stage_extent(rs, p->vm, rs->dst_pitch, rs->dst_bpp,
                                 p->tiled);
    p->agp    = r128_card_is_agp(p->vm)
        || r128_card_is_agp(p->vm + p->extent - 1u);
    p->stage = p->agp;
}

/* Does the draw's Z or color surface reach the source bytes of a kept
   level? The draw renders after its levels are staged, so the caller
   lets it use the copies and has the next capture drop them. A local
   surface that runs past the installed memory wraps through vram_mask
   and can land anywhere, so it counts as reaching them. */
static int
r3d_keep_reached(const rage128_t *dev, const r3d_surf_plan_t *p)
{
    const struct rage128_tex_stage *ts = &dev->tex_stage;

    if (!p->extent || p->agp)
        return 0;
    if ((uint64_t) p->vm + p->extent > (uint64_t) dev->vram_mask + 1u)
        return 1;
    return p->vm < ts->keep_hi && p->vm + p->extent > ts->keep_lo;
}

/* Does this plan need a copy that the pending batch would make wrong?
   An active stage of a different surface (or of the same surface in the
   other addressing mode) still backs draws already submitted; a new copy
   would read guest memory that pending unstaged draws have not written
   yet. Either way the batch must be rendered first. */
static int
r3d_stage_restage(const struct rage128_span_stage *st,
                  const r3d_surf_plan_t *p, int pending)
{
    if (!p->stage)
        return 0;
    if (st->active)
        return st->vm != p->vm || (st->tiled != 0) != (p->tiled != 0);
    return pending;
}

/* One staged surface of each kind per batch: copied in once, written
   back once at the flush barrier, and reused in between without reading
   guest memory again (a new read would overwrite what the batch has
   already drawn). The flush that ends the old batch must come before
   this draw stages its textures, because it recycles the texture arena
   and would otherwise discard the levels this draw had just staged.
   Submit thread only. */
static void
r3d_stage_guard(rage128_t *dev, const r3d_surf_plan_t *zp,
                const r3d_surf_plan_t *cp)
{
    int pending = atomic_load(&dev->cce_batch_pending);

    if (r3d_stage_restage(&dev->z_stage, zp, pending)
        || r3d_stage_restage(&dev->c_stage, cp, pending))
        rage128_raster_flush(dev);
}

static int
r3d_stage_surface(rage128_t *dev, rage128_raster_state_t *rs,
                  struct rage128_span_stage *st, const r3d_surf_plan_t *p,
                  int *detiled)
{
    int ok;

    *detiled = 0;
    if (!p->stage)
        return 0;
    /* A 3D read-modify-write range never crosses the 32 MB local/AGP
       boundary, because r3d_stage_extent stops at the base's half. A
       plan that crosses means that clamp broke, and the write-back of
       the tail would land on the guest's ring and indirect buffers at
       AGP offset 0, so the stage is refused. (2D windows may still be
       split at the boundary per address: their size comes from the
       drawing's geometry, not from the scissor.) */
    if (r128_card_is_agp(p->vm) != r128_card_is_agp(p->vm + p->extent - 1u)) {
        pclog("[r128 3d] staged span crosses the local/AGP boundary:"
              " vm=%08x extent=%x -- refused\n",
              p->vm, p->extent);
        rs->stage_dead = 1;
        return 0;
    }
    ok = p->tiled
        ? r128_span_stage_acquire_tiled(dev, st, p->vm, p->rowb, p->extent)
        : r128_span_stage_acquire(dev, st, p->vm, p->extent);
    if (!ok) {
        if (p->agp)
            rs->stage_dead = 1; /* bus read failed or no memory: never use local VRAM */
        return 0;
    }
    *detiled = p->tiled;
    return 1;
}

/* Decode one stage's sampler constants once per draw; the per-triangle
   descriptor copies them and adds the slot cache. */
static void
r3d_stage_hdr_init(const rage128_raster_state_t *rs, int st, r3d_stage_hdr_t *h)
{
    uint32_t cntl = st ? rs->t3d.sec_tex_cntl : rs->t3d.prim_tex_cntl;
    uint32_t mag  = (cntl >> 4) & 7;

    h->tsp     = R3D_TSP_HALF(rs, st);
    h->clamp_s = (cntl >> 8) & 3;
    h->clamp_t = (cntl >> 11) & 3;
    h->dt      = (cntl >> 16) & 0xf;
    h->s3tc    = R3D_S3TC_CLASS(cntl);
    /* TEX_MAP_AEN clear assumes texture alpha is 0xff for every
       alpha-bearing datatype (Registers for CCE 3D Packets,
       SCALE_3D_CNTL). Formats without alpha already decode opaque;
       the mask applies to fetched texels before filtering, leaving
       the separately supplied border color unchanged. The Windows 98
       Direct3D driver sets the bit for every draw and clears it only
       when each bound texture's DirectDraw pixel format lacks an alpha
       channel, at any bit depth, so its 16 bpp ARGB1555 and ARGB4444
       textures keep their texel alpha (RE: ati3draa.dll @b00d2dd0 for
       the per-draw write; RE: ati3draa.dll @b00fb890 for the
       per-texture alpha flag it tests). Mesa r128 sets it always
       (R128_TEX_MAP_ALPHA_IN_TEXTURE in r128DDInitState) and keeps
       texel alpha out of the combine for GL_RGB textures. */
    h->aone = (h->dt == 0 || h->dt == 3 || h->dt == 6 || h->dt == 9
               || h->dt == 13 || h->dt == 14 || h->dt == 15)
        && !(rs->t3d.scale_3d_cntl & (1u << 30));
    h->border = st ? rs->t3d.sec_tex_border_color
                   : rs->t3d.prim_tex_border_color;
    /* YUV datatypes store the border as AYUV (SDK: Texture Mapping,
       p. 6-41 / PDF 153). Decode it once into the sampler's ARGB8888
       color space, preserving alpha and using the modeled byte order
       of datatype 14 so border and in-range texels agree. */
    if (h->dt == 11 || h->dt == 12 || h->dt == 14)
        h->border = r3d_yuv_to_argb(h->border >> 24,
                                    (int) ((h->border >> 16) & 0xff),
                                    (int) ((h->border >> 8) & 0xff),
                                    (int) (h->border & 0xff));
    h->minb = (cntl >> 1) & 7;
    /* PRIM_MAG_BLEND_FCN [6:4] takes the same codes 0-5 as the MIN
       filter, but magnification always uses the largest map, so only
       bit 0 matters: 0, 2 and 4 nearest, 1, 3 and 5 bilinear (SDK: Table
       6-5, p. 6-40 / PDF 152). SEC_MAG_BLEND_FCN has a different code
       book: 0 nearest; 1, 2 and 3 bilinear (Registers for CCE 3D
       Packets, SEC_TEX_CNTL_C). Include secondary code 2 alongside the
       odd codes so every sampler receives a nearest-or-bilinear flag. */
    h->mag    = (mag & 1) || (st && mag == 2);
    h->mipdis = (cntl >> 7) & 1;
    h->top    = R3D_TOPSLOT(h->tsp);
    if (h->top < 0)
        h->top = 0;
    if (h->top > 10)
        h->top = 10;
}

/* A stage uses a per-pixel LOD only when it is mip-filtered (mip-mapping
   on and a MIN filter of 2 or more) or when the MIN and MAG texel
   filters differ (the sign of the LOD picks between them even on the
   largest map). Otherwise the derivatives and the log2 are skipped and
   has_lod = 0 takes the same largest-map path. In captured traffic,
   3DMark2000's fill-rate test sends every draw with mip-mapping off and
   matching bilinear MIN and MAG filters. */
static int
r3d_stage_need_lod(const r3d_stage_hdr_t *h)
{
    return (!h->mipdis && h->minb >= 2) || ((h->minb & 1) != (h->mag == 1));
}

/* Decode one stage's combine register (PRIM_TEXTURE_COMBINE_CNTL_C or
   SEC_TEX_COMBINE_CNTL_C): COMB_FCN [3:0], COLOR_FACTOR [7:4], the Pro's
   fifth function bit [8] (R128_COMB_FCN_MSB), INPUT_FACTOR [13:10],
   COMB_FCN_ALPHA [17:14], ALPHA_FACTOR [21:18] and INPUT_FACTOR_ALPHA
   [27:25]. */
static void
r3d_comb_crack(uint32_t reg, r3d_comb_desc_t *c)
{
    c->comb  = reg & 0xf;
    c->fmsb  = (reg >> 8) & 1;
    c->cfac  = (reg >> 4) & 0xf;
    c->ifac  = (reg >> 10) & 0xf;
    c->comba = (reg >> 14) & 0xf;
    c->afac  = (reg >> 18) & 0xf;
    c->ifaca = (reg >> 25) & 0x7;
}

/* Decode every register field the lane uses into rs->d, once per draw.
   It must stay a pure function of the captured registers (no dev state,
   no pointers, padding zeroed by memset) so that the memcmp in the lane's
   state_of, which reuses a translation, stays valid. */
static void
r3d_draw_state_derive(rage128_raster_state_t *rs)
{
    rage128_draw_state_t *ds     = &rs->d;
    uint32_t              tc     = rs->t3d.tex_cntl;
    uint32_t              misc   = rs->t3d.misc_3d_state_cntl;
    uint32_t              zwidth = (rs->t3d.z_sten_cntl >> 1) & 3;
    uint32_t              colmode, fpucol;
    int                   sub;

    memset(ds, 0, sizeof(*ds));

    ds->dst_dt  = rs->dp_datatype & 0xf;
    ds->bpp     = r3d_dst_bpp(ds->dst_dt);
    ds->draw_ok = ds->dst_dt == 3 || ds->dst_dt == 4
        || ds->dst_dt == 6 || ds->dst_dt == 15;
    /* 3D pixel writes are masked by PLANE_3D_MASK_C, a bit-plane mask in
       framebuffer format (Mesa r128 r128_state.c r128UpdateMasks packs
       glColorMask per pixel depth, so all planes on is 0x0000ffff at
       16 bpp). It is applied to the packed pixel, never to the ARGB
       value. Whether DP_WRITE_MASK also masks 3D writes is
       not documented (Mesa r128 and the DRM keep it all ones); the model
       uses PLANE_3D_MASK_C only. */
    ds->wmask = rs->t3d.plane_3d_mask;
    /* TEX_CNTL_C DITHER_EN (bit 8); dithering matters only on the 16 bpp
       targets, which lose bits. Under table dither (SCALE_3D_CNTL
       SCALE_DITHER, bit 1, set), DITHER_INIT (bit 3) turns dithering off
       for alpha-blended pixels (SDK: Setting 3D Render States, p. 6-53 /
       PDF 165; CCE 3D supplement, SCALE_3D_CNTL: "in two-dimensional
       dither, setting this bit indicates that dither should be disabled
       during alpha blending operations"). Blending is a per-draw enable
       (TEX_CNTL_C ALPHA_EN, bit 9), so the draw's dither flag goes off
       as a whole. Mesa r128 r128_state.c r128DDInitState selects table
       dither with this bit set, so every blended Mesa draw at 16 bpp
       takes this path; the Windows drivers leave the bit clear. */
    ds->dither = ((tc >> 8) & 1) && ds->dst_dt != 6
        && !((rs->t3d.scale_3d_cntl & 0x0a) == 0x0a && (tc & R3D_TC_ALPHA_EN));
    /* DP_BRUSH_DATATYPE 9, the 32x32 mono pattern "for OPEN GL support"
       (RRG: DP_DATATYPE, p. 3-169 / PDF 187), is the polygon stipple:
       Mesa r128 r128_state.c r128DDEnable selects it for
       GL_POLYGON_STIPPLE triangles, and linux r128 DRM r128_state.c
       r128_cce_dispatch_stipple loads the pattern into BRUSH_DATA0
       through BRUSH_DATA31. All raster paths test the captured pattern
       at destination coordinates before depth and stencil. */
    ds->stip_en = ((rs->dp_datatype >> 8) & 0xf) == 9;
    ds->aux_on  = (rs->aux_sc_cntl & RAGE128_AUX_SC_ENB_MASK) != 0;
    /* The auxiliary rectangles are decoded. Only enabled ones are copied, so old coordinates in a disabled one
       cannot make two equal states look different. */
    if (ds->aux_on) {
        for (int i = 0; i < 3; i++) {
            if (!(rs->aux_sc_cntl & (1u << (i * 2))))
                continue;
            ds->aux_cntl |= ((rs->aux_sc_cntl >> (i * 2)) & 3u) << (i * 2);
            ds->aux_x0[i] = rage128_sx14(rs->aux_sc_rect[i][0]);
            ds->aux_x1[i] = rage128_sx14(rs->aux_sc_rect[i][1]);
            ds->aux_y0[i] = rage128_sx14(rs->aux_sc_rect[i][2]);
            ds->aux_y1[i] = rage128_sx14(rs->aux_sc_rect[i][3]);
        }
    }
    /* The scissor bounds are signed 14-bit fields (RRG: SC_LEFT, p. 3-155
       / PDF 173; RRG: SC_TOP_LEFT, p. 3-161 / PDF 179). A negative right
       or bottom clips everything. A negative left or top clips nothing
       on that side; the lower bound stops at 0 because the guide does not
       say what happens to a pixel at a negative coordinate (modeled: none
       is drawn), and every lane addresses from x, y >= 0. */
    ds->sx0 = rage128_sx14(rs->sc_top_left);
    ds->sy0 = rage128_sx14(rs->sc_top_left >> 16);
    ds->sx1 = rage128_sx14(rs->sc_bottom_right);
    ds->sy1 = rage128_sx14(rs->sc_bottom_right >> 16);
    if (ds->sx0 < 0)
        ds->sx0 = 0;
    if (ds->sy0 < 0)
        ds->sy0 = 0;

    sub      = (rs->t3d.setup_cntl & (1 << 19)) ? 16 : 4;
    ds->subf = (float) sub;
    ds->rnd  = (rs->t3d.fpu_setup >> 15) & 1; /* FPU_ROUND_EN */
    ds->slim = (sub == 16) ? (1 << 15) : (1 << 14);
    /* WINDOW_XY_OFFSET: y in [15:0] and x in [31:16], signed, in the
       subpixel format SUB_PIX_AMNT selects (RRG: WINDOW_XY_OFFSET,
       p. 3-249 / PDF 267). It is added in subpixel units after the
       vertex snap. */
    if (rs->t3d.window_xy_offset) {
        ds->woyi = (int16_t) (rs->t3d.window_xy_offset & 0xffff);
        ds->woxi = (int16_t) (rs->t3d.window_xy_offset >> 16);
    }

    ds->z_en = (tc & R3D_TC_Z_EN) != 0;
    ds->z_wr = (tc & R3D_TC_Z_WR) != 0;
    ds->zfn  = (rs->t3d.z_sten_cntl >> 4) & 7;
    ds->zbpp = r3d_z_bpp(rs);
    /* Where the depth bits sit in the Z cell. 16-bit Z is depth [15:0].
       24-bit Z is depth [23:0] with stencil in [31:24], as the SDK
       describes the stencil buffer (SDK: Setting 3D Render States,
       p. 6-56 / PDF 168) and as Mesa r128 r128_state.c r128DDClearDepth
       clears it. 32-bit Z is modeled as 24 bits of depth in [31:8] with
       stencil in [7:0]: in captured Windows 98 Direct3D traffic the
       driver clears a 32-bit Z buffer to 0xffffff00, not 0xffffffff.
       zshift is the depth's place in the cell, so the compare skips the
       stencil byte. */
    ds->zshift = zwidth == 2 ? 8 : 0;
    ds->zrowpx = r3d_z_rowpx(rs);
    /* Z_PITCH_C Z_TILE (bit 16; CCE 3D supplement, Z_PITCH_C; Mesa r128
       r128DDInitState sets it) and the destination tile bit select tiled
       addressing of the Z and color surfaces. A surface staged detiled
       is a linear image in its arena, so the flag is dropped; only an
       unstaged tiled surface goes through the transform. The staging
       decision was made before this decode. */
    ds->z_tiled = !rs->z_detiled
        && r128_tiled_ok((rs->t3d.z_pitch >> 16) & 1u,
                         ds->zrowpx * (uint32_t) ds->zbpp);
    ds->c_tiled = !rs->c_detiled
        && r128_tiled_ok(rs->dst_tiled,
                         rs->dst_pitch * (uint32_t) ds->bpp);
    /* Stencil is the byte the depth compare leaves out ([31:24] with
       24-bit Z, [7:0] with 32-bit Z). There is no stencil with 16-bit Z;
       Mesa r128 r128_screen.c r128CreateBuffer also uses software
       stencil unless the depth buffer is 24-bit. STENCIL_TEST [14:12],
       STEN_SFAIL_OP [18:16], STEN_ZPASS_OP [22:20] and STEN_ZFAIL_OP
       [26:24] (CCE 3D supplement, Z_STEN_CNTL_C); the reference and the
       two masks are in STEN_REF_MSK_C. */
    ds->sten_on  = (tc & R3D_TC_STEN_EN) && zwidth != 0;
    ds->sfn      = (rs->t3d.z_sten_cntl >> 12) & 7;
    ds->sfail_op = (rs->t3d.z_sten_cntl >> 16) & 7;
    ds->zpass_op = (rs->t3d.z_sten_cntl >> 20) & 7;
    ds->zfail_op = (rs->t3d.z_sten_cntl >> 24) & 7;
    ds->sref     = rs->t3d.sten_ref_mask & 0xff;
    ds->svmask   = (rs->t3d.sten_ref_mask >> 16) & 0xff;
    ds->swmask   = rs->t3d.sten_ref_mask >> 24;
    ds->sshift   = ds->zshift ? 0 : 24;

    /* Flat shading. Two stages can flatten the color, one after the
       other. First the vertex controller's FPU: PM4_VC_FPU_SETUP
       PM4_COLOR_FCN [6:5] (0 solid, 1 flat, 2 and 3 Gouraud), with
       FLAT_SHADE_VERTEX [14] picking the first vertex (Direct3D) or the
       third (OpenGL) (SDK: Setting 3D Render States, pp. 6-52-6-53 /
       PDF 164-165). This is the only shading control Mesa r128
       r128DDShadeModel changes. Then the setup engine: SETUP_CNTL
       COLOR_FCN [5:3], where 1-3 use the color of vertex 1-3 (CCE 3D
       supplement, SETUP_CNTL), the control the Windows 98 Direct3D
       driver uses. The FPU stage acts first, so its choice wins when
       both flatten. COLOR_FCN 0, "solid shade using SOLID_COLOR", is
       treated as no flattening: in captured traffic the Windows 98
       OpenGL driver leaves SETUP_CNTL at 0x00080200 (COLOR_FCN 0) for
       every draw and sets its shading through PM4_COLOR_FCN alone.
       PM4_COLOR_FCN 0 is solid shading: "the primitive to be colored in
       the solid color set through the CONSTANT_COLOR_C register" (SDK:
       Setting 3D Render States, p. 6-53 / PDF 165), so every vertex
       takes that register's four components (cc below), alpha with the
       color; the setup engine's choice cannot change it. */
    colmode = (rs->t3d.setup_cntl >> 3) & 7;
    fpucol  = (rs->t3d.fpu_setup >> RAGE128_FPU_COLOR_SHIFT)
        & RAGE128_FPU_COLOR_MASK;
    ds->solid_on = fpucol == 0;
    ds->flat_on  = !ds->solid_on && (fpucol == 1 || (colmode >= 1 && colmode <= 3));
    if (fpucol == 1)
        ds->flat_src = (rs->t3d.fpu_setup & RAGE128_FPU_FLAT_VERTEX_OGL) ? 2 : 0;
    else
        ds->flat_src = (colmode == 2) ? 1 : (colmode == 3) ? 2
                                                           : 0;

    ds->tex_en = (tc & R3D_TC_TEX_EN) != 0;
    ds->sec_en = (tc & R3D_TC_SEC_EN) != 0;
    /* Two separate texture controls:
         premult  = SETUP_CNTL TEXTURE_ST_FORMAT (bit 9) clear. 0 means
                    "multiply S*W, T*W prior to interpolation": the stored
                    coordinates are raw and are multiplied by rhw to form
                    the s/w interpolant. 1 means they are "already
                    pre-multiplied by W" (CCE 3D supplement, SETUP_CNTL).
                    The triangle setup applies the multiply only on a
                    stage that also divides (the next control), since the
                    two halves of perspective correction go together.
         do_persp = the divide by the interpolated rhw, turned off by
                    PRIM_TEX_CNTL_C PRIM_TEX_PERSPECTIVE_DIS (bit 14) (CCE
                    3D supplement, PRIM_TEX_CNTL_C); it changes nothing
                    when rhw is 1. The two must not be confused: in
                    captured Quake III Arena traffic the OpenGL driver
                    sends perspective triangles with bit 9 set, bit 14
                    clear and rhw not 1, which need the divide.
         sec_persp_diff = the secondary stage's own enable of that divide,
                    SEC_TEX_CNTL_C SEC_TEX_PERSPECTIVE_DIS (bit 14,
                    "applies only to texture 2"), differs from the
                    primary's; the stage divides when
                    do_persp ^ sec_persp_diff.
         sel_w    = SEC_TEX_CNTL_C SEC_SRC_SEL_W (bit 15): "0 = use
                    primary W for secondary texture parameters, 1 = use
                    secondary W" (CCE 3D supplement, SEC_TEX_CNTL_C; SDK:
                    Texture Mapping, p. 6-47 / PDF 159), the secondary W
                    being the vertex's rhw2 (SDK: Table F-45, p. F-53 /
                    PDF 343). The secondary stage divides by that W and,
                    under premult, its second coordinate set is multiplied
                    by it. Both are zero when the stage is off, so equal
                    states stay equal. Mesa r128 and the Windows drivers
                    seen here give both stages the same perspective
                    setting and leave the W select clear. */
    ds->premult  = !(rs->t3d.setup_cntl & (1 << 9));
    ds->do_persp = !(rs->t3d.prim_tex_cntl & (1 << 14));
    ds->sec_persp_diff = ds->sec_en
        && ((rs->t3d.sec_tex_cntl >> 14) & 1) != ((rs->t3d.prim_tex_cntl >> 14) & 1);
    ds->sel_w = ds->sec_en && ((rs->t3d.sec_tex_cntl >> 15) & 1);
    /* TEX_CNTL_C LOD_BIAS [31:24] is "an 8 bit signed fraction that
       affects the log of the stride": 0 switches maps when the stride
       passes 1.0, -128 at 0.5, and 127 just before 2.0, for both stages
       (CCE 3D supplement, TEX_CNTL_C). So the model subtracts b / 128
       from the LOD, a range of one level either way. The drivers seen
       here all bias toward the finer map: Mesa r128 r128_tex.c r128TexEnv
       writes 0x3f for a GL bias of 0, and the Windows 98 Direct3D driver
       writes 0x0f normally and 0x7f for nearest-map filtering (RE:
       ati3draa.dll @b00d8148). Whether the bias combines with the model's
       LOD measure the way it does with the chip's is not known. */
    ds->lod_bias = -(float) (int8_t) ((tc >> 24) & 0xff) / 128.0f;
    /* Texture lighting combines the output of the texture stages with
       the iterated vertex color and alpha (SDK: Texture Mapping,
       p. 6-42 / PDF 154; SDK: Table 6-15, p. 6-46 / PDF 158; SDK: Table
       6-16, p. 6-47 / PDF 159). It runs as a third combine pass with
       the stage output as its texel: the function
       is TEX_LIGHT_FN [17:14], the color factor the texel (4), the input
       the interpolated color (4), the alpha function ALPHA_LIGHT_FN
       [20:18], the alpha factor the texel alpha (6) and the alpha input
       the interpolated alpha (2). Bit 6, reserved in the supplement, is
       taken as the bit-8 extension of the stage combines; the Windows 98
       Direct3D driver uses it for a SUBTRACT in this pass on a Pro. The
       function codes are the SDK's; the xf86-video-r128 header numbers
       them differently (R128_LIGHT_MODULATE is 2, R128_LIGHT_ADD 3, and
       so on; only 0, disable, agrees). Disable is the one value an
       open-source driver programs (mesa r128_state.c r128DDInitState),
       so that numbering is never exercised; the model follows the SDK's
       tables. The supplement says the functions are ignored when
       TEX_EN is 0; the model runs the pass only when a texture stage is
       enabled. */
    ds->lcomb.comb  = (tc >> 14) & 0xf;
    ds->lcomb.fmsb  = (tc >> 6) & 1;
    ds->lcomb.cfac  = 4;
    ds->lcomb.ifac  = 4;
    ds->lcomb.comba = (tc >> 18) & 0x7;
    ds->lcomb.afac  = 6;
    ds->lcomb.ifaca = 2;
    ds->light_on    = (ds->tex_en || ds->sec_en)
        && (ds->lcomb.comb || ds->lcomb.fmsb || ds->lcomb.comba);
    if (!ds->light_on)
        memset(&ds->lcomb, 0, sizeof(ds->lcomb)); /* keeps equal states equal */
    ds->sec_sel = rs->t3d.sec_tex_cntl & 1;       /* SEC_SRC_SEL_ST */
    /* With SEC_SRC_SEL_ST clear the secondary stage samples the first
       coordinate set, but under premult its interpolants are the raw
       coordinates times the stage's own W when the stage divides, and
       times nothing when it does not. When the stage's W
       (sel_w) or perspective setting (sec_persp_diff) differs from the
       primary's, the primary's interpolants of that set are scaled wrong
       for it, so the setup fills the second set's interpolants from the
       first set's raw coordinates and the stage samples those. Without
       premult no stage multiplies, so the primary's interpolants serve
       both stages. */
    ds->sec_first = ds->sec_en && !ds->sec_sel && ds->premult
        && (ds->sec_persp_diff || ds->sel_w);
    if (ds->sec_first)
        ds->sec_sel = 1;
    /* Cylindrical wrap enables per coordinate set: PRIM_TEX_WRAP_S and
       SEC_TEX_WRAP_S (bit 10), PRIM_TEX_WRAP_T and SEC_TEX_WRAP_T (bit 13)
       (CCE 3D supplement, PRIM_TEX_CNTL_C and SEC_TEX_CNTL_C). The primary
       stage always samples the first set; the secondary samples the
       second set only when SEC_SRC_SEL_ST is set, and otherwise its
       enables are ORed into the first set's. What the chip does when the
       two stages disagree about one set is not documented. Under
       sec_first the second set's interpolants hold the first set, so
       they take the first set's enables. */
    {
        uint32_t pc = rs->t3d.prim_tex_cntl;
        uint32_t sc = ds->sec_en ? rs->t3d.sec_tex_cntl : 0;
        int      s2 = ds->sec_sel && !ds->sec_first;
        uint32_t c1 = s2 ? pc : (pc | sc);
        uint32_t c2 = s2 ? sc : ds->sec_first ? (pc | sc) : 0;

        ds->wrap_s0 = (c1 >> 10) & 1;
        ds->wrap_t0 = (c1 >> 13) & 1;
        ds->wrap_s1 = (c2 >> 10) & 1;
        ds->wrap_t1 = (c2 >> 13) & 1;
    }

    r3d_stage_hdr_init(rs, 0, &ds->sh[0]);
    r3d_stage_hdr_init(rs, 1, &ds->sh[1]);
    ds->need_lod  = r3d_stage_need_lod(&ds->sh[0]);
    ds->need_lod2 = (tc & R3D_TC_SEC_EN) && r3d_stage_need_lod(&ds->sh[1]);

    r3d_comb_crack(rs->t3d.prim_tex_combine_cntl, &ds->comb[0]);
    r3d_comb_crack(rs->t3d.sec_tex_combine_cntl, &ds->comb[1]);

    /* The chroma keys compare the primary stage's nearest texel
       before filtering. There are two separate keys. The first is
       MISC_3D_STATE_CNTL_REG CLR_CMP_FCN_3D with the key at 0x1a24
       (CLR_CMP_CLR_3D) and the mask at 0x1a28 (CLR_CMP_MSK_3D), which
       the Windows 98 Direct3D driver uses. The second is TEX_CNTL_C
       TEX_CHROMA_KEY_EN (bit 12) with TEXTURE_CLR_CMP_CLR_C at 0x1ca4
       and TEXTURE_CLR_CMP_MSK_C at 0x1ca8 (CCE 3D supplement). A zero
       mask disables either key. The keys hold raw texel bits, so key
       and mask are converted here into the ARGB8888 form the compare
       sees (r3d_ck_to_argb). CLR_CMP_FCN_3D 1, "True", is modeled as
       a compare that always matches, so every texel is discarded; it
       is done as code 3 with key 0 and mask 0 so the same compare
       code handles it. No driver seen here uses it. */
    ds->ckfn    = (misc >> 30) & 3;
    ds->ck3d_on = (ds->ckfn == 1 && ds->tex_en)
        || (ds->ckfn >= 2 && rs->t3d.clr_cmp_msk_3d != 0);
    ds->ckc_on = ((tc >> 12) & 1) && rs->t3d.tex_clr_cmp_msk != 0;
    if (ds->tex_en) {
        if (ds->ckfn == 1) {
            ds->ckfn     = 3;
            ds->ck3d_clr = 0;
            ds->ck3d_msk = 0;
        } else {
            ds->ck3d_clr = r3d_ck_to_argb(ds->sh[0].dt, rs->t3d.clr_cmp_clr_3d);
            ds->ck3d_msk = r3d_ck_to_argb(ds->sh[0].dt, rs->t3d.clr_cmp_msk_3d);
        }
        ds->ckc_clr = r3d_ck_to_argb(ds->sh[0].dt, rs->t3d.tex_clr_cmp_clr);
        ds->ckc_msk = r3d_ck_to_argb(ds->sh[0].dt, rs->t3d.tex_clr_cmp_msk);
    }

    ds->spec_en      = (tc & R3D_TC_SPEC_EN) != 0;
    ds->fog_en       = (tc & R3D_TC_FOG_EN) != 0;
    ds->fog_table_en = (misc & (1u << 14)) != 0;

    ds->atest_en  = (tc & R3D_TC_ATEST_EN) != 0;
    ds->atest_fn  = (misc >> 24) & 7;
    ds->atest_ref = misc & 0xff;
    ds->alpha_en  = (tc & R3D_TC_ALPHA_EN) != 0;
    ds->bsrc      = (misc >> 16) & 0xf;
    ds->bdst      = (misc >> 20) & 0xf;
    ds->bfcn      = (misc >> 12) & 3;
}

/* Capture the engine state a draw is submitted under, for the lane.
   Besides the register snapshot it stages what must be staged, decodes
   the draw state, and works out the card byte ranges each enabled
   texture stage can sample. */
void
rage128_raster_state_capture(rage128_t *dev, rage128_raster_state_t *rs)
{
    uint32_t        tc;
    r3d_surf_plan_t zp, cp;

    /* A serial draw is finished before the next capture, so the staging
       arena can be recycled here, between two draws. Parallel mode
       recycles it in rage128_raster_flush only. */
    if (!rage128_gfx3d_defers(dev)) {
        /* The levels kept for the batch stay, with the arena bytes under
           them, and everything else staged for the previous draw goes; a
           draw that finds nothing kept starts with an empty arena. */
        r3d_keep_begin(dev);
        dev->tex_stage.gen++;
        /* The serial flush does nothing, so the previous serial draw's
           staged Z and color (already complete) are written back here,
           before this draw reads guest memory again; otherwise the new
           read would overwrite what the previous draw produced. The last
           serial draw is written back at the next barrier's
           rage128_raster_flush (a present, a 2D operation or a drain). */
        rage128_z_stage_writeback(dev);
        rage128_c_stage_writeback(dev);
    } else
        r3d_par_begin(dev); /* a store ends the batch's staged levels */

    dev->r3d_draw_seq++;
    rs->t3d        = dev->t3d;
    rs->dst_offset = dev->dst_offset;
    rs->dst_pitch  = dev->dst_pitch;
    /* One destination tile flag: DST_TILE of the packed DST_PITCH_OFFSET
       (bit 31) and of DST_PITCH (bit 16) both land in dst_pitch_reg bit
       16 (RRG: DST_PITCH_OFFSET, p. 3-137 / PDF 155; RRG: DST_PITCH,
       p. 3-137 / PDF 155). The DRM's tiled depth descriptor arrives that
       way, through DST_PITCH_OFFSET_C (linux r128 DRM r128_cce.c
       r128_do_init_cce sets R128_DST_TILE in depth_pitch_offset_c). */
    rs->dst_tiled       = (dev->dst_pitch_reg >> 16) & 1u;
    rs->dp_datatype     = dev->dp_datatype;
    rs->sc_top_left     = dev->sc_top_left;
    rs->sc_bottom_right = dev->sc_bottom_right;
    rs->aux_sc_cntl     = dev->aux_sc_cntl;
    memcpy(rs->aux_sc_rect, dev->aux_sc_rect, sizeof(rs->aux_sc_rect));
    rs->dst_bpp = (uint32_t) r3d_dst_bpp(rs->dp_datatype & 0xf);
    /* Polygon stipple: brush type 9 (the 32x32 mono pattern) captures
       all of BRUSH_DATA0 through BRUSH_DATA31. Any other brush leaves
       the rows zero, so old brush bytes cannot make two equal states
       look different to the lane's state_of. */
    if (((rs->dp_datatype >> 8) & 0xf) == 9)
        memcpy(rs->stipple, dev->brush_data, sizeof(rs->stipple));
    else
        memset(rs->stipple, 0, sizeof(rs->stipple));

    rs->stage_dead = 0;
    r3d_plan_zbuffer(rs, &zp);
    r3d_plan_cbuffer(rs, &cp);
    r3d_stage_guard(dev, &zp, &cp); /* end the batch the old stages belong to */
    r3d_stage_textures(dev, rs);    /* mip levels in AGP memory, and tiled ones */
    /* Serial CPU lanes: a draw that renders into the source bytes of a
       kept level, its own levels included, ends them at the next capture.
       No flush stands between a 3D draw and the draw after it. */
    if (!rage128_gfx3d_defers(dev)
        && (r3d_keep_reached(dev, &zp) || r3d_keep_reached(dev, &cp)))
        dev->tex_stage.keep_redo = 1;

    rs->z_staged = r3d_stage_surface(dev, rs, &dev->z_stage, &zp,
                                     &rs->z_detiled);
    rs->c_staged = r3d_stage_surface(dev, rs, &dev->c_stage, &cp,
                                     &rs->c_detiled);

    r3d_draw_state_derive(rs); /* per-draw register decode                */

    /* The bytes each enabled stage can sample, for the GPU-offload
       telemetry (synctel). A mip-filtered stage can reach every slot from
       top down to 0, and the levels need not be next to each other, so
       tex_lo / tex_hi is one interval over all of them. This uses the
       decoded state, so it runs after r3d_draw_state_derive. */
    tc = rs->t3d.tex_cntl;
    for (int st = 0; st < 2; st++) {
        int en = st ? (tc & R3D_TC_SEC_EN) : (tc & R3D_TC_TEX_EN);

        /* Copy input on both the color and the alpha function passes the
           input through, so the stage's texel reaches no pixel and its
           bytes are not a dependency. The Windows 98 Direct3D driver draws
           untextured primitives this way, with the stage left at offset 0,
           which is often under the render target. A chroma key still
           discards on the texel, so with one the range is kept. */
        if (en && rs->d.comb[st].comb == 2 && rs->d.comb[st].comba == 2
            && !rs->d.ck3d_on && !rs->d.ckc_on)
            en = 0;

        rs->tex_lo[st] = rs->tex_hi[st] = 0;
        if (en) {
            const r3d_stage_hdr_t *h    = &rs->d.sh[st];
            uint32_t               tsp  = R3D_TSP_HALF(rs, st);
            uint32_t               cntl = st ? rs->t3d.sec_tex_cntl
                                             : rs->t3d.prim_tex_cntl;
            int                    top  = h->top;
            int                    low;
            uint32_t               lo = 0xffffffffu, hi = 0;

            if (top < 0)
                top = 0;
            if (top > 10)
                top = 10;
            low = ((st ? rs->d.need_lod2 : rs->d.need_lod) && !h->mipdis
                   && h->minb >= 2)
                ? 0
                : top;
            for (int s = low; s <= top; s++) {
                uint32_t raw = st ? rs->t3d.sec_tex_offset[s]
                                  : rs->t3d.prim_tex_offset[s];
                uint32_t lw, lh, base, end;

                r3d_level_dims(tsp, s, &lw, &lh);
                base = raw & R3D_OFFSET_MASK;
                end  = base + r3d_tex_level_len(cntl, raw, lw, lh);
                if (end < base)
                    end = 0xffffffffu; /* wrapped: claim up to the top of the space */
                if (base < lo)
                    lo = base;
                if (end > hi)
                    hi = end;
            }
            if (hi > lo) {
                rs->tex_lo[st] = lo;
                rs->tex_hi[st] = hi;
            }
        }
    }
}

/* Face culling by PM4_VC_FPU_SETUP, for every vertex walk (CCE 3D
   supplement, PM4_VC_FPU_SETUP; SDK: Setting 3D Render States, p. 6-54
   / PDF 166). Bit 18 set turns culling off. The supplement lists bit 18
   as reserved, so that meaning is modeled: in captured traffic the
   Windows 98 Direct3D driver writes 0x000403d8 (back faces set to cull,
   bit 18 set) whatever cull mode the program asks for, culls on the CPU
   itself and needs both windings drawn, while the OpenGL driver and
   Mesa r128 set culling per pass with bit 18 clear and depend on it.
   FRONT_DIR is meant in OpenGL's y-up sense, and Mesa r128
   r128CalcViewport flips y (MAT_SY), so in the y-down window
   coordinates here a front face under FRONT_DIR 1 (counterclockwise)
   has negative area. The face function is the two-bit field of the face
   the triangle shows: 0 cull, 1 draw as points, 2 draw as lines, 3
   draw solid (SDK: Table 6-22, p. 6-54 / PDF 166); with bit 18 set
   every triangle is drawn solid. */
static uint32_t
r3d_vc_face_fn(uint32_t fs, const r3d_vtx_t *a, const r3d_vtx_t *b,
               const r3d_vtx_t *c)
{
    float area2 = (b->x - a->x) * (c->y - a->y)
        - (c->x - a->x) * (b->y - a->y);

    if (fs & (1u << 18))
        return RAGE128_FPU_FACE_SOLID;
    int front = (fs & RAGE128_FPU_FRONT_DIR_CCW) ? (area2 < 0.0f)
                                                 : (area2 > 0.0f);
    return (fs >> (front ? RAGE128_FPU_FRONTFACE_SHIFT
                         : RAGE128_FPU_BACKFACE_SHIFT))
        & RAGE128_FPU_FACE_MODE_MASK;
}

/* Draw one walked triangle under its face function: as points, one at
   each vertex; as lines, its three edges in vertex order; solid, as a
   triangle; or not at all. The points and lines are the same primitives
   the point and line walks submit, so each lane draws them as it draws
   those. How the chip places a triangle's points and lines is not
   documented; a one-pixel point at each vertex and a line along each
   edge are modeled. */
static void
r3d_vc_face_draw(rage128_t *dev, const rage128_raster_state_t *rs, uint32_t fs,
                 const r3d_vtx_t *a, const r3d_vtx_t *b, const r3d_vtx_t *c)
{
    switch (r3d_vc_face_fn(fs, a, b, c)) {
        case RAGE128_FPU_FACE_POINTS:
            rage128_raster_submit_point(dev, rs, a);
            rage128_raster_submit_point(dev, rs, b);
            rage128_raster_submit_point(dev, rs, c);
            break;
        case RAGE128_FPU_FACE_LINES:
            rage128_raster_submit_line(dev, rs, a, b);
            rage128_raster_submit_line(dev, rs, b, c);
            rage128_raster_submit_line(dev, rs, c, a);
            break;
        case RAGE128_FPU_FACE_SOLID:
            rage128_raster_submit_tri(dev, rs, a, b, c);
            break;
        default:
            break;
    }
}

/* Log each undecoded primitive type once, like the texture-format log,
   so a dropped draw names its type. */
static void
r3d_prim_log_once(uint32_t prim)
{
    static uint16_t seen = 0;

    if (seen & (uint16_t) (1u << (prim & 0xf)))
        return;
    seen |= (uint16_t) (1u << (prim & 0xf));
    rage128_log("[r128 PRIM] unhandled prim type %u -- draw dropped\n", prim);
}

/* The PM4_VC_DEBUG_CONFIG debug bits: PM4_VC_DONT_START keeps the vertex
   walker from starting and PM4_VC_NO_OUTPUT drops all of its output
   (RRG: PM4_VC_DEBUG_CONFIG, p. 3-219 / PDF 237). Either way the draw
   produces nothing, so both share one check. Packet parsing and ring
   progress are the caller's and carry on as normal, and a write to this
   register does not drain the executor (doing so slowed Windows 2000
   Direct3D fills measurably). */
static inline int
r3d_vc_inhibited(const rage128_t *dev)
{
    return (dev->pm4_vc_debug_config
            & (RAGE128_VC_DEBUG_DONT_START | RAGE128_VC_DEBUG_NO_OUTPUT))
        != 0;
}

/* Assemble and rasterize one draw by VC_PRIM_TYPE (SDK: Table F-44,
   p. F-51 / PDF 341), the same way for every walk: the list and indexed
   walks of 3D_RNDR_GEN_INDX_PRIM (0x23) fetch vertices from the buffer
   at base, and the ring walk of 3D_RNDR_GEN_PRIM (0x25) decodes them in
   place from vd. In the indexed walk (PRIM_WALK 1), draw position p uses
   the source vertex index in pl[4 + p / 2], 16-bit indices with the
   first in the low half (SDK: Table F-52, p. F-57 / PDF 347); in the
   list walk the source index is p itself, counting from base. The
   triangle orders are the SDK's (SDK: F.25, pp. F-54-F-56 /
   PDF 344-346). */
static void
r3d_buffer_draw(rage128_t *dev, const uint32_t *pl, uint32_t count,
                uint32_t base, uint32_t fmt, uint32_t stride,
                uint32_t prim, uint32_t num, int indexed,
                const uint32_t *vd)
{
    r3d_vtx_t va, vb, vc;
    uint32_t  i;
    uint32_t  fs = dev->t3d.fpu_setup; /* latched at submit, like rs */
    /* Snapshot the engine state this draw was submitted under, so the
       lane, whose draws can wait in a batch, draws with it whatever state
       changes follow later in the batch. */
    rage128_raster_state_t        rs_store;
    const rage128_raster_state_t *rs = &rs_store;

    rage128_raster_state_capture(dev, &rs_store);

    /* Only the indexed walk revisits source indices; the list walk reads
       each vertex once, so a cache would only cost time there. */
    if (indexed)
        r3d_vtx_cache_begin(dev);

        /* Vertex p: inline vertices (vd, the ring payload) are decoded in
           place and cannot fail; buffer vertices are read over the bus from
           base, and a failed read, or an index past the end of the packet,
           abandons the draw. */
#define SRC(p) (indexed                                                                 \
                    ? ((4u + (p) / 2u < (count))                                        \
                           ? ((pl[4u + (p) / 2u] >> (((p) & 1u) ? 16u : 0u)) & 0xffffu) \
                           : 0xffffffffu)                                               \
                    : (p))
#define GET(dst, p)                                                                    \
    do {                                                                               \
        if (vd)                                                                        \
            r3d_decode_vertex(fmt, &vd[(p) * stride], &(dst));                         \
        else {                                                                         \
            uint32_t _s = SRC(p);                                                      \
            if (_s == 0xffffffffu                                                      \
                || !(indexed                                                           \
                         ? r3d_fetch_vertex_cached(dev, base, stride, _s, fmt, &(dst)) \
                         : r3d_fetch_vertex(dev, base, stride, _s, fmt, &(dst))))      \
                return;                                                                \
        }                                                                              \
    } while (0)

    switch (prim) {
        case 4: /* independent triangles */
            for (i = 0; i + 2 < num; i += 3) {
                GET(va, i);
                GET(vb, i + 1);
                GET(vc, i + 2);
                r3d_vc_face_draw(dev, rs, fs, &va, &vb, &vc);
            }
            break;

        case 5: /* triangle fan */
            if (num < 3)
                break;
            GET(va, 0);
            GET(vb, 1);
            for (i = 2; i < num; i++) {
                GET(vc, i);
                r3d_vc_face_draw(dev, rs, fs, &va, &vb, &vc);
                vb = vc;
            }
            break;

        case 6: /* triangle strip; every second triangle has its first two
                   vertices swapped so all keep the same winding */
            if (num < 3)
                break;
            GET(va, 0);
            GET(vb, 1);
            for (i = 2; i < num; i++) {
                GET(vc, i);
                if (i & 1)
                    r3d_vc_face_draw(dev, rs, fs, &vb, &va, &vc);
                else
                    r3d_vc_face_draw(dev, rs, fs, &va, &vb, &vc);
                va = vb;
                vb = vc;
            }
            break;

        case 2: /* independent lines: vertex pairs */
            for (i = 0; i + 1 < num; i += 2) {
                GET(va, i);
                GET(vb, i + 1);
                rage128_raster_submit_line(dev, rs, &va, &vb);
            }
            break;

        case 3: /* polyline: connected segments */
            if (num < 2)
                break;
            GET(va, 0);
            for (i = 1; i < num; i++) {
                GET(vb, i);
                rage128_raster_submit_line(dev, rs, &va, &vb);
                va = vb;
            }
            break;

        case 1: /* points: one vertex each */
            for (i = 0; i < num; i++) {
                GET(va, i);
                rage128_raster_submit_point(dev, rs, &va);
            }
            break;

        default: /* 0 draws nothing; 7, "type-2 triangles", is not decoded
                    (no driver seen here sends it); 8-15 are reserved */
            r3d_prim_log_once(prim);
            break;
    }

#undef GET
#undef SRC
}

/* 3D_RNDR_GEN_INDX_PRIM (0x23): the payload is the vertex buffer address
   (PM4_VC_VLOFF), the number of vertices in the buffer (PM4_VC_VSIZE),
   VC_FORMAT, VC_CNTL and then, for the indexed walk, the 16-bit indices
   in pairs (SDK: Table F-52, p. F-57 / PDF 347). The vertices are in a
   buffer reached through the GART. In captured Quake III Arena traffic
   the OpenGL driver sends every draw this way: indexed walk, independent
   triangles, format 0x087. */
static void
rage128_3d_draw_packet(rage128_t *dev, const uint32_t *pl, uint32_t count)
{
    uint32_t addr;
    uint32_t fmt;
    uint32_t cntl;
    uint32_t prim;
    uint32_t walk;
    uint32_t num;
    uint32_t stride;

    dev->vc_bundle.pending = 0; /* a new draw abandons an unfinished walk */
    if (count < 4 || r3d_vc_inhibited(dev))
        return;
    /* pl[0] is taken as a card address (bit 25 marks the AGP half) and
       resolved to the bus address the vertex walker reads, the same way
       the ring base is. */
    addr   = rage128_pm4_vm_addr(dev, pl[0]);
    fmt    = pl[2];
    cntl   = pl[3];
    prim   = RAGE128_VC_PRIM_TYPE(cntl);
    walk   = RAGE128_VC_PRIM_WALK(cntl);
    num    = RAGE128_VC_NUM(cntl);
    stride = rage128_3d_vertex_dwords(fmt);

    if (stride == 0)
        return; /* no usable vertex size: do not walk */

    switch (walk) {
        case RAGE128_VC_WALK_LIST:
            /* num vertices of stride dwords, sequential from addr. */
            r3d_buffer_draw(dev, pl, count, addr, fmt, stride, prim, num, 0,
                            NULL);
            break;

        case RAGE128_VC_WALK_IND:
            /* The index count comes from VC_CNTL NUM_VERTEX, not from the
               packet length, which rounds an odd count up to a whole dword
               (the high half of the last dword "may be filled with 0",
               SDK: Table F-52, p. F-57 / PDF 347). The indices are pairs
               at pl[4] on, low half first. A NUM_VERTEX larger than this
               packet carries (the COUNT field limits a packet to about
               16380 dwords, while NUM_VERTEX reaches 65535) is a walk
               that continues in NEXT_VERTEX_BUNDLE packets, so it is held
               until they arrive. */
            if (4 + (num + 1) / 2 > count) {
                struct rage128_vc_bundle *b = &dev->vc_bundle;

                b->base   = addr;
                b->fmt    = fmt;
                b->stride = stride;
                b->prim   = prim;
                b->num    = num;
                b->have   = count - 4;
                memcpy(&b->idx[4], &pl[4], b->have * sizeof(uint32_t));
                b->pending = 1;
                break;
            }
            r3d_buffer_draw(dev, pl, count, addr, fmt, stride, prim, num, 1,
                            NULL);
            break;

        default:
            break;
    }
}

/* 3D_RNDR_GEN_PRIM (0x25), the Windows 98 Direct3D driver's draw packet:
   VC_FORMAT, VC_CNTL, then the vertices themselves, num times stride
   dwords (SDK: Table F-42, p. F-49 / PDF 339). PRIM_WALK is 3, the ring
   buffer method: the vertices travel in the command stream, with no
   buffer and no indices. VC_FORMAT and VC_CNTL mean the same as in
   0x23. */
static void
rage128_3d_draw_inline(rage128_t *dev, const uint32_t *pl, uint32_t count)
{
    uint32_t fmt;
    uint32_t cntl;
    uint32_t prim;
    uint32_t walk;
    uint32_t num;
    uint32_t stride;

    dev->vc_bundle.pending = 0; /* a new draw abandons an unfinished walk */
    if (count < 2 || r3d_vc_inhibited(dev))
        return;
    fmt    = pl[0];
    cntl   = pl[1];
    prim   = RAGE128_VC_PRIM_TYPE(cntl);
    walk   = RAGE128_VC_PRIM_WALK(cntl);
    num    = RAGE128_VC_NUM(cntl);
    stride = rage128_3d_vertex_dwords(fmt);

    /* A header COUNT larger than the vertices need has already been cut
       to them by the parser (rage128_3d_gen_prim_dwords), so any other
       mismatch is a packet too short for its vertices, or not the ring
       walk: no walk is guessed for it. */
    if (stride == 0 || walk != RAGE128_VC_WALK_RING
        || (uint64_t) num * stride != count - 2)
        return;

    /* Primitive assembly from the inline vertices at pl[2]. */
    r3d_buffer_draw(dev, pl, count, 0, fmt, stride, prim, num, 0, &pl[2]);
}

/* How many body dwords a 3D_RNDR_GEN_PRIM (0x25) takes from the stream.
   The packet is VC_FORMAT, VC_CNTL and NUM_VERTEX vertices of the
   format's size (SDK: Table F-42, p. F-49 / PDF 339), and the header's
   COUNT gives the body length (SDK: Type-0 CCE Packet, Table 4-12,
   p. F-9 / PDF 299). The guide does not say what the chip does when
   COUNT claims more than the vertices fill; it warns only that a
   malformed packet hangs the chip (SDK: Cautions When Programming
   RAGE 128 in CCE Mode, p. 5-8 / PDF 104). A sender that ORs each
   batch's length into a header built once before its batch loop sends
   that shape: the last, shorter batch of a long figure claims the
   length of the batches before it, and the sender expects the whole
   figure drawn. So with the ring walk the packet is modeled as
   ending at its last vertex, and the next dword is read as the next
   header. NUM_VERTEX 0 ends it after VC_CNTL. The rule only ever
   shortens: a COUNT smaller than the vertices need, or any other walk,
   keeps the header's length, and rage128_3d_draw_inline then refuses to
   draw it.

   The executor, the indirect-buffer walk and the ring pump's framer all
   call this once VC_CNTL has arrived. They must agree, because the
   stream position after a 0x25 is where each of them reads the next
   header: the framer finds the indirect-buffer submits in the ring by
   that position, and splices each buffer behind its submit for the
   executor to run. */
uint32_t
rage128_3d_gen_prim_dwords(uint32_t fmt, uint32_t cntl, uint32_t count)
{
    uint64_t need;

    if (RAGE128_VC_PRIM_WALK(cntl) != RAGE128_VC_WALK_RING)
        return count;
    need = 2 + (uint64_t) RAGE128_VC_NUM(cntl) * rage128_3d_vertex_dwords(fmt);
    return need < count ? (uint32_t) need : count;
}

/* NEXT_VERTEX_BUNDLE (0x2e): the payload is index pairs only, a
   continuation of the previous 3D_RNDR_GEN_INDX_PRIM whose primitives
   "will be rendered in the same manner" (SDK: Table F-54, p. F-59 /
   PDF 349). The pairs are appended to the indexed walk that packet left
   waiting, whole dwords at a time; the draw runs once NUM_VERTEX
   indices have arrived, with the first packet's vertex buffer, format
   and VC_CNTL, so a strip or fan continues across the packet boundary.
   With no walk waiting the packet is modeled as doing nothing; the SDK
   does not cover that case. */
static void
rage128_3d_next_bundle(rage128_t *dev, const uint32_t *pl, uint32_t count)
{
    struct rage128_vc_bundle *b = &dev->vc_bundle;
    uint32_t                  need;

    if (!b->pending)
        return;
    need = (b->num + 1) / 2 - b->have;
    if (count < need) {
        memcpy(&b->idx[4 + b->have], pl, count * sizeof(uint32_t));
        b->have += count;
        return;
    }
    memcpy(&b->idx[4 + b->have], pl, need * sizeof(uint32_t));
    b->have += need;
    b->pending = 0;
    if (r3d_vc_inhibited(dev))
        return;
    r3d_buffer_draw(dev, b->idx, 4 + b->have, b->base, b->fmt, b->stride,
                    b->prim, b->num, 1, NULL);
}

int
rage128_3d_packet3(rage128_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    uint32_t op = RAGE128_PM4_T3_OPCODE(hdr);

    switch (op) {
        case RAGE128_PM4_OP_3D_RNDR_GEN_INDX_PRIM:
            rage128_3d_draw_packet(dev, pl, count);
            return 1;

        case RAGE128_PM4_OP_PURGE:
            /* "Purge the pixel cache" (SDK: Type-0 CCE Packet, p. F-11 /
               PDF 301). The model has no pixel cache, so the packet is
               accepted and skipped; the Windows 98 drivers send it. */
            return 1;

        case RAGE128_PM4_OP_3D_RNDR_GEN_PRIM:
            rage128_3d_draw_inline(dev, pl, count);
            return 1;

        case RAGE128_PM4_OP_LOAD_PALETTE:
            /* Palette for a following 2D scaling operation: dword 0 is
               SCALE_DATATYPE (1 for 16 entries, 2 for 256), then one
               entry per dword with blue in [7:0], green [15:8], red
               [23:16], and the entry count is 16 or 256 by that field,
               not by the packet length (SDK: Table F-39, p. F-46 /
               PDF 336). A 16-entry load stores entries 0 to 15 and
               leaves the rest of the palette as it is; a packet shorter
               than its count stores the entries it carries. The guide
               defines codes 1 and 2 only; any other code is loaded as
               the 256-entry layout (modeled). The Rage Fury MAXX's
               Windows 9x display driver
               sends 24-bit 0x00RRGGBB entries with each channel lowered
               by 4, 2 and 4, so that the engine's truncating pack to the
               destination format lands on the driver's (v * 31) >> 8
               values (RE: ati2drau.drv @0004:5373). The palette is kept
               apart from the texture palette (TEX_PALETTE_INDEX /
               DATA). */
            if (count >= 2) {
                uint32_t n   = count - 1;
                uint32_t max = (pl[0] == 1) ? 16 : 256;

                if (n > max)
                    n = max;
                uint32_t wide = 0;

                for (uint32_t k = 0; k < n; k++) {
                    dev->scl_palette[k] = pl[k + 1];
                    wide |= pl[k + 1] >> 16;
                }
                /* The ati2draa.drv display driver's 16 bpp path packs
                   its entries to RGB565 before sending them, unlike
                   ati2drau.drv's 24-bit entries. With no captured output
                   to check that form against, a payload that looks like
                   it is logged once and stored unchanged. */
                if (!wide && n > 16) {
                    static int announced = 0;

                    if (!announced) {
                        announced = 1;
                        rage128_log("[r128 3d] LOAD_PALETTE: every entry fits 16 bits -- "
                                    "dst-packed payload, conversion unverified\n");
                    }
                }
            }
            return 1;
        case RAGE128_PM4_OP_NEXT_VERTEX_BUNDLE:
            rage128_3d_next_bundle(dev, pl, count);
            return 1;

        case RAGE128_PM4_OP_3D_SAVE_CONTEXT:
        case RAGE128_PM4_OP_3D_PLAY_CONTEXT:
            /* Only the opcodes are public (R128_CCE_PACKET3_3D_SAVE_CONTEXT
               and R128_CCE_PACKET3_3D_PLAY_CONTEXT in the xf86-video-r128
               header); the SDK does not list them and the payload format
               is unknown, so they are skipped. */
            return 1;

        default:
            return 0; /* not a 3D opcode: the 2D dispatcher handles it */
    }
}
