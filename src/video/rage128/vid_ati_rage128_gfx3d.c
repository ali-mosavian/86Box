/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- 3D draws through the triangle pipeline.
 *
 *          The triangle pipeline (gfx3d) draws every triangle whose
 *          captured state it covers; the Rage 128's own lanes in
 *          vid_ati_rage128_raster.c draw the rest. A captured state is
 *          translated into a gfx3d_state_t once, and each vertex is
 *          placed where the Rage 128 places it (rage128_3d_position),
 *          in pixels, with pixel centres at half pixels and the top-left
 *          fill rule. Pixels follow the pipeline's rules, which round
 *          and interpolate a little differently from the Rage 128's own
 *          lanes.
 *
 *          Not covered yet, so drawn by the Rage 128's lanes: texturing,
 *          stencil, the polygon stipple, the auxiliary scissors, table
 *          fog, blend functions other than the clamped add, 32-bit Z
 *          (depth in [31:8]), and color or Z buffers staged from AGP
 *          memory.
 *
 *          The R128_GFX3D environment variable set to 0 turns the lane
 *          off for development, leaving every primitive to the Rage
 *          128's lanes.
 *
 *          The pipeline draws on its software backend with the
 *          emulator's render threads. With more than one it batches, and
 *          the batch reaches video memory at rage128_gfx3d_synchronize,
 *          which every barrier runs (rage128_raster_flush), as does a
 *          primitive that goes to another lane, so the guest sees its
 *          draws in order.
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
#include <86box/timer.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h>
#include "vid_ati_rage128.h"

typedef struct rage128_gfx3d_t {
    gfx3d_renderer_t *renderer;
    gfx3d_memory_t    vram;
    /* the covered state translated last, and what it became */
    rage128_raster_state_t key;
    int                    key_valid;
    gfx3d_state_t          state;
    /* color bytes drawn and not yet marked changed for the display */
    uint32_t dirty_lo;
    uint32_t dirty_hi;
    uint64_t triangles; /* drawn, for the log at close */
} rage128_gfx3d_t;

/* The compare codes of the Z and alpha tests (SDK: Table 6-23, p. 6-55 /
   PDF 167; SDK: Table 6-20, p. 6-51 / PDF 163). */
static const gfx3d_compare_t compare_of[8] = {
    GFX3D_CMP_NEVER, GFX3D_CMP_LESS, GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_EQUAL,
    GFX3D_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER, GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_ALWAYS
};

/* ALPHA_BLND_SRC and ALPHA_BLND_DST codes 0-10 (SDK: Table 6-17, p. 6-49 /
   PDF 161); 11 and 12 are blend_of's, and 13-15 are reserved, taken as
   one. */
static const gfx3d_blend_t blend_factor_of[16] = {
    GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
    GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA,
    GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA_SATURATE, GFX3D_BLEND_ONE,
    GFX3D_BLEND_ONE, GFX3D_BLEND_ONE, GFX3D_BLEND_ONE, GFX3D_BLEND_ONE
};

#define BLEND_BOTH_SRC_ALPHA     0xb /* source alpha, destination its inverse */
#define BLEND_BOTH_INV_SRC_ALPHA 0xc /* the other way round */

static void
blend_of(const rage128_draw_state_t *ds, gfx3d_state_t *st)
{
    st->blend = 1;
    if ((ds->bsrc == BLEND_BOTH_SRC_ALPHA) || (ds->bsrc == BLEND_BOTH_INV_SRC_ALPHA)) {
        const int inv = ds->bsrc == BLEND_BOTH_INV_SRC_ALPHA;

        st->blend_src = inv ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_SRC_ALPHA;
        st->blend_dst = inv ? GFX3D_BLEND_SRC_ALPHA : GFX3D_BLEND_INV_SRC_ALPHA;
    } else {
        st->blend_src = blend_factor_of[ds->bsrc & 0xf];
        st->blend_dst = blend_factor_of[ds->bdst & 0xf];
    }
}

/* The destination datatypes the 3D engine draws to (RRG: DP_DATATYPE,
   p. 3-168 / PDF 186); draw_ok admits no other. */
static gfx3d_format_t
color_format_of(uint32_t dst_dt)
{
    switch (dst_dt) {
        case 3:
            return GFX3D_FMT_ARGB1555;
        case 4:
            return GFX3D_FMT_RGB565;
        case 15:
            return GFX3D_FMT_ARGB4444;
        default: /* 6 */
            return GFX3D_FMT_ARGB8888;
    }
}

/* A surface rows pitch bytes apart, or tiled in 64-byte by 16-row tiles
   (r128_tile_off). */
static gfx3d_buffer_t
buffer_of(uint32_t offset, uint32_t pitch, int tiled)
{
    gfx3d_buffer_t b;

    memset(&b, 0, sizeof(b));
    b.offset = offset;
    b.pitch  = tiled ? pitch * 16u : pitch;
    if (tiled) {
        b.layout           = GFX3D_LAYOUT_TILES;
        b.log2_tile_width  = 6;
        b.log2_tile_height = 4;
    }
    return b;
}

/* Whether the pipeline does everything the state asks for. */
static int
covers(const rage128_raster_state_t *rs)
{
    const rage128_draw_state_t *ds = &rs->d;

    return ds->draw_ok
        && !ds->tex_en && !ds->sec_en                    /* texturing, and the lighting and keys it brings */
        && !ds->sten_on                                  /* stencil */
        && !ds->stip_en                                  /* the polygon stipple */
        && !ds->aux_on                                   /* the auxiliary scissors */
        && !(ds->fog_en && ds->fog_table_en)             /* table fog */
        && !(ds->alpha_en && ds->bfcn)                   /* blending other than the clamped add */
        && !(ds->z_en && ds->zshift)                     /* 32-bit Z, depth in [31:8] */
        && !rs->c_staged && !(ds->z_en && rs->z_staged); /* surfaces in AGP memory */
}

static void
translate(const rage128_t *dev, const rage128_raster_state_t *rs, gfx3d_state_t *st)
{
    const rage128_draw_state_t *ds = &rs->d;

    gfx3d_state_reset(st);
    st->color_format     = color_format_of(ds->dst_dt);
    st->color_buffer     = buffer_of(rs->dst_offset & dev->vram_mask, rs->dst_pitch * (uint32_t) ds->bpp, ds->c_tiled);
    st->color_write_mask = (ds->bpp == 2) ? (ds->wmask & 0xffff) : ds->wmask; /* PLANE_3D_MASK_C, in pixel format */
    st->clip_left        = ds->sx0;
    st->clip_top         = ds->sy0;
    st->clip_right       = ds->sx1 + 1;
    st->clip_bottom      = ds->sy1 + 1;

    if (ds->z_en) {
        st->depth_test   = 1;
        st->depth_write  = ds->z_wr;
        st->depth_func   = compare_of[ds->zfn & 7];
        st->depth_buffer = buffer_of(rs->t3d.z_offset & dev->vram_mask, ds->zrowpx * (uint32_t) ds->zbpp, ds->z_tiled);
        st->depth_bits   = (ds->zbpp == 2) ? 16 : 24;
    }

    st->specular = ds->spec_en;
    if (ds->fog_en) {
        st->fog       = 1;
        st->fog_color = rs->t3d.fog_color & 0xffffff; /* FOG_COLOR_C */
    }
    if (ds->atest_en) {
        st->alpha_test = 1;
        st->alpha_func = compare_of[ds->atest_fn & 7];
        st->alpha_ref  = (uint8_t) ds->atest_ref;
    }
    if (ds->alpha_en)
        blend_of(ds, st);
    st->dither = ds->dither;
}

/* The pipeline's state for a covered one. A packet's triangles share one
   capture, so the translation runs once a packet at most. */
static const gfx3d_state_t *
state_of(const rage128_t *dev, rage128_gfx3d_t *g, const rage128_raster_state_t *rs)
{
    if (!g->key_valid || memcmp(&g->key, rs, sizeof(*rs))) {
        g->key       = *rs;
        g->key_valid = 1;
        translate(dev, rs, &g->state);
    }
    return &g->state;
}

/* A vertex with the color the shading gives it: CONSTANT_COLOR_C under
   solid shading, the provoking vertex's under flat, its own otherwise
   (r3d_draw_state_derive). Colors are 0-255; the fog factor, the top byte
   of the specular dword, is 1 unfogged. */
static void
vertex_of(const rage128_raster_state_t *rs, const r3d_vtx_t *v, uint32_t diffuse, gfx3d_vertex_t *out)
{
    const rage128_draw_state_t *ds = &rs->d;
    int32_t                     x;
    int32_t                     y;

    rage128_3d_position(ds, v, &x, &y);
    memset(out, 0, sizeof(*out));
    out->x        = (float) x / ds->subf;
    out->y        = (float) y / ds->subf;
    out->attr.z   = v->z;
    out->attr.a   = (float) (diffuse >> 24);
    out->attr.r   = (float) ((diffuse >> 16) & 0xff);
    out->attr.g   = (float) ((diffuse >> 8) & 0xff);
    out->attr.b   = (float) (diffuse & 0xff);
    out->attr.sr  = (float) ((v->spec >> 16) & 0xff);
    out->attr.sg  = (float) ((v->spec >> 8) & 0xff);
    out->attr.sb  = (float) (v->spec & 0xff);
    out->attr.fog = (float) (v->spec >> 24) / 255.0f;
}

/* Mark the color bytes drawn so far changed for the display. */
static void
mark_drawn(rage128_t *dev, rage128_gfx3d_t *g)
{
    if (g->dirty_hi > g->dirty_lo)
        rage128_3d_mark_dirty(dev, g->dirty_lo, g->dirty_hi - g->dirty_lo);
    g->dirty_lo = g->dirty_hi = 0;
}

/* Add the color rows a triangle can touch, within the scissor, to the
   bytes drawn. */
static void
add_drawn(rage128_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t v[3])
{
    const gfx3d_buffer_t *b    = &st->color_buffer;
    float                 ymin = v[0].y;
    float                 ymax = v[0].y;
    int                   y0;
    int                   y1;
    uint64_t              lo;
    uint64_t              hi;

    for (int i = 1; i < 3; i++) {
        ymin = (v[i].y < ymin) ? v[i].y : ymin;
        ymax = (v[i].y > ymax) ? v[i].y : ymax;
    }
    y0 = (int) floorf(ymin);
    y1 = (int) ceilf(ymax);
    y0 = (y0 > st->clip_top) ? y0 : st->clip_top;
    y1 = (y1 < st->clip_bottom - 1) ? y1 : st->clip_bottom - 1;
    if (y0 > y1)
        return;
    r128_rows_bytes64(b->offset, b->pitch >> b->log2_tile_height, (b->layout == GFX3D_LAYOUT_TILES), (uint32_t) y0, (uint32_t) y1, &lo, &hi);
    hi = (hi < 0xffffffffull) ? hi : 0xffffffffull;
    if (g->dirty_hi <= g->dirty_lo) {
        g->dirty_lo = (uint32_t) lo;
        g->dirty_hi = (uint32_t) hi;
        return;
    }
    g->dirty_lo = ((uint32_t) lo < g->dirty_lo) ? (uint32_t) lo : g->dirty_lo;
    g->dirty_hi = ((uint32_t) hi > g->dirty_hi) ? (uint32_t) hi : g->dirty_hi;
}

void
rage128_gfx3d_init(rage128_t *dev)
{
    static const gfx3d_jit_mode_t jit_of[3] = { GFX3D_JIT_OFF, GFX3D_JIT_ON, GFX3D_JIT_VERIFY };
    const char                   *env       = getenv("R128_GFX3D");
    rage128_gfx3d_t              *g;

    dev->gfx3d = NULL;
    if (env && !strcmp(env, "0"))
        return;
    g = (rage128_gfx3d_t *) calloc(1, sizeof(rage128_gfx3d_t));
    if (!g)
        return;
    g->vram.base = dev->svga.vram;
    g->vram.size = (uint32_t) dev->vram_size;
    g->renderer  = gfx3d_renderer_create(&g->vram, GFX3D_BACKEND_SOFTWARE);
    if (!g->renderer) {
        free(g);
        return;
    }
    gfx3d_renderer_set_threads(g->renderer, dev->render_threads);
    gfx3d_renderer_set_jit(g->renderer, jit_of[rage128_jit_mode_asked(dev)]);
    dev->gfx3d = g;
}

void
rage128_gfx3d_close(rage128_t *dev)
{
    rage128_gfx3d_t *g = (rage128_gfx3d_t *) dev->gfx3d;

    if (!g)
        return;
    rage128_gfx3d_synchronize(dev);
    rage128_log("RAGE128 gfx3d: close: triangles=%llu\n", (unsigned long long) g->triangles);
    gfx3d_renderer_close(g->renderer);
    free(g);
    dev->gfx3d = NULL;
}

int
rage128_gfx3d_covers(rage128_t *dev, const rage128_raster_state_t *rs)
{
    return dev->gfx3d && covers(rs);
}

void
rage128_gfx3d_tri(rage128_t *dev, const rage128_raster_state_t *rs,
                  const r3d_vtx_t *a, const r3d_vtx_t *b, const r3d_vtx_t *c)
{
    rage128_gfx3d_t            *g     = (rage128_gfx3d_t *) dev->gfx3d;
    const rage128_draw_state_t *ds    = &rs->d;
    const gfx3d_state_t        *st    = state_of(dev, g, rs);
    const r3d_vtx_t            *vv[3] = { a, b, c };
    gfx3d_vertex_t              v[3];

    for (int i = 0; i < 3; i++) {
        uint32_t diffuse = vv[i]->diffuse;

        if (ds->solid_on)
            diffuse = rs->t3d.constant_color;
        else if (ds->flat_on)
            diffuse = vv[ds->flat_src]->diffuse;
        vertex_of(rs, vv[i], diffuse, &v[i]);
    }
    gfx3d_draw(g->renderer, st, &v[0], &v[1], &v[2], 0.5f);
    g->triangles++;
    add_drawn(g, st, v);
    if (gfx3d_deferred(g->renderer))
        atomic_store(&dev->cce_batch_pending, 1); /* the engine reads busy until it is synchronized */
    else
        mark_drawn(dev, g);
}

int
rage128_gfx3d_deferred(const rage128_t *dev)
{
    const rage128_gfx3d_t *g = (const rage128_gfx3d_t *) dev->gfx3d;

    return g && gfx3d_deferred(g->renderer);
}

void
rage128_gfx3d_synchronize(rage128_t *dev)
{
    rage128_gfx3d_t *g = (rage128_gfx3d_t *) dev->gfx3d;

    if (!g || !gfx3d_deferred(g->renderer))
        return;
    gfx3d_synchronize(g->renderer);
    mark_drawn(dev, g);
}

#ifdef REG_HARNESS
/* Triangles the lane has drawn, for the register harness. */
uint64_t
rage128_harness_gfx3d_triangles(rage128_t *dev)
{
    const rage128_gfx3d_t *g = (const rage128_gfx3d_t *) dev->gfx3d;

    return g ? g->triangles : 0;
}
#endif
