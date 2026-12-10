/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: triangles drawn through the triangle
 *          pipeline, and so on a host GPU.
 *
 *          The Voodoo iterates each parameter from a start value and its
 *          X and Y gradients; the start value belongs to the pixel that
 *          vertex A rounds to. Each vertex here takes the value that
 *          plane has at its position, so the pipeline, interpolating
 *          between vertices at pixel centres, draws the same planes.
 *
 *          The TMUs that sample become texture stages, TMU1 after TMU0,
 *          with textures from the decoded texture cache; their combines
 *          and the colour path become combine units.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/machine.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_regs.h>
#include <86box/vid_voodoo_blitter.h>
/* shorthands of the renderer that name gfx3d fields */
#undef alpha_func
#undef dither
#include <86box/vid_voodoo_texture.h>
#include <86box/gfx3d.h>
#include <86box/vid_voodoo_gfx3d.h>

/* What the state of a linear frame buffer pixel put through the pixel pipeline is made from. */
typedef struct lfb_key_t {
    uint32_t fbzMode, path, alphaMode, fogMode, fog_color, chromaKey, color0, zaColor;
    uint32_t color_offset, aux_offset;
    int32_t  row_width, aux_row_width, col_tiled, aux_tiled;
} lfb_key_t;

struct voodoo_gfx3d_t {
    gfx3d_renderer_t *renderer;
    gfx3d_guard_t    *guard;       /* the render thread draws while the FIFO and CPU threads touch video memory */
    uint32_t          shown;       /* the colour buffer scan-out shows */
    volatile int      shown_drawn; /* drawn into since it was last put into video memory */
    uint32_t          desktop;     /* the bytes scan-out shows beside that buffer, as a Banshee's desktop: the first, */
    uint32_t          desktop_bytes; /* and how many; 0: none */
    gfx3d_memory_t    fb;
    gfx3d_memory_t    textures[2][TEX_CACHE_MAX]; /* the texture cache entries */
    gfx3d_memory_t    config;                     /* a TMU's configuration, config_texel, as a texel */
    uint32_t          config_texel;
    gfx3d_state_t     lfb_state; /* of the last linear frame buffer pixel put through the pixel pipeline, */
    lfb_key_t         lfb_key;   /* made from this, */
    int               lfb_keyed; /* once one was */
    volatile int      counting;  /* the triangles count their pixels: a program reads or clears the counters */
};

/* The combiner's keys: the chroma key, then the alpha mask. */
enum {
    KEY_CHROMA,
    KEY_ALPHA_MASK
};

#define COLOR_ONE (1.0 / 4096.0)       /* colour and depth iterators: 12 fraction bits */
#define STW_ONE   (1.0 / 4294967296.0) /* S, T and W: 32 fraction bits */

/* The parameters a triangle iterates. */
enum {
    IT_R,
    IT_G,
    IT_B,
    IT_A,
    IT_Z,
    IT_S0,
    IT_T0,
    IT_W0,
    IT_S1,
    IT_T1,
    IT_W1,
    IT_W, /* the FBI's W: the fog table's and the W buffer's */
    IT_COUNT
};

typedef struct iterator_t {
    double start, dx, dy; /* at the origin, and per pixel */
} iterator_t;

typedef struct planes_t {
    double     x, y; /* the centre of the pixel the start values belong to */
    iterator_t it[IT_COUNT];
} planes_t;

static inline int32_t
vertex_coord(int32_t v)
{
    return (int32_t) (int16_t) (v & 0xffff); /* 12.4 */
}

static iterator_t
iterator(double start, double dx, double dy, double one)
{
    iterator_t it;

    it.start = start * one;
    it.dx    = dx * one;
    it.dy    = dy * one;
    return it;
}

static void
planes_of(const voodoo_params_t *params, planes_t *p)
{
    const int32_t ax = vertex_coord(params->vertexAx);
    const int32_t ay = vertex_coord(params->vertexAy);

    p->x         = (double) ((ax + 7) >> 4) + 0.5;
    p->y         = (double) ((ay + 7) >> 4) + 0.5;
    p->it[IT_R]  = iterator((int32_t) params->startR, params->dRdX, params->dRdY, COLOR_ONE);
    p->it[IT_G]  = iterator((int32_t) params->startG, params->dGdX, params->dGdY, COLOR_ONE);
    p->it[IT_B]  = iterator((int32_t) params->startB, params->dBdX, params->dBdY, COLOR_ONE);
    p->it[IT_A]  = iterator((int32_t) params->startA, params->dAdX, params->dAdY, COLOR_ONE);
    p->it[IT_Z]  = iterator((int32_t) params->startZ, params->dZdX, params->dZdY, COLOR_ONE);
    p->it[IT_S0] = iterator((double) params->tmu[0].startS, (double) params->tmu[0].dSdX, (double) params->tmu[0].dSdY, STW_ONE);
    p->it[IT_T0] = iterator((double) params->tmu[0].startT, (double) params->tmu[0].dTdX, (double) params->tmu[0].dTdY, STW_ONE);
    p->it[IT_W0] = iterator((double) params->tmu[0].startW, (double) params->tmu[0].dWdX, (double) params->tmu[0].dWdY, STW_ONE);
    p->it[IT_S1] = iterator((double) params->tmu[1].startS, (double) params->tmu[1].dSdX, (double) params->tmu[1].dSdY, STW_ONE);
    p->it[IT_T1] = iterator((double) params->tmu[1].startT, (double) params->tmu[1].dTdX, (double) params->tmu[1].dTdY, STW_ONE);
    p->it[IT_W1] = iterator((double) params->tmu[1].startW, (double) params->tmu[1].dWdX, (double) params->tmu[1].dWdY, STW_ONE);
    p->it[IT_W]  = iterator((double) params->startW, (double) params->dWdX, (double) params->dWdY, STW_ONE);

    /* parameter adjust moves the start values from vertex A to that centre */
    if (params->fbzColorPath & FBZ_PARAM_ADJUST) {
        const double dx = (double) (8 - (ax & 0xf) + (((ax & 0xf) > 8) ? 16 : 0)) / 16.0;
        const double dy = (double) (8 - (ay & 0xf) + (((ay & 0xf) > 8) ? 16 : 0)) / 16.0;

        for (int i = 0; i < IT_COUNT; i++)
            p->it[i].start += dx * p->it[i].dx + dy * p->it[i].dy;
    }
}

static double
value_at(const planes_t *p, int i, double x, double y)
{
    return p->it[i].start + (x - p->x) * p->it[i].dx + (y - p->y) * p->it[i].dy;
}

/* The TMUs that sample, as voodoo_half_triangle() fetches them, in stage order: TMU0 alone when it takes only its
   texel or is the only one, TMU1 alone when TMU0 passes it on, else TMU0 then TMU1. */
static unsigned int
sampled_tmus(const voodoo_t *voodoo, const voodoo_params_t *params, int tmus[GFX3D_MAX_TEXTURES])
{
    tmus[0] = 0;
    tmus[1] = 1;
    if (!(params->fbzColorPath & FBZCP_TEXTURE_ENABLED))
        return 0;
    if (((params->textureMode[0] & TEXTUREMODE_LOCAL_MASK) == TEXTUREMODE_LOCAL) || !voodoo->dual_tmus)
        return 1;
    if ((params->textureMode[0] & TEXTUREMODE_MASK) == TEXTUREMODE_PASSTHROUGH) {
        tmus[0] = 1;
        return 1;
    }
    return 2;
}

static unsigned int
log2_of(int v)
{
    unsigned int n = 0;

    while ((1 << (n + 1)) <= v)
        n++;
    return n;
}

static gfx3d_blend_t
source_factor(int f)
{
    switch (f) {
        case AFUNC_ASRC_ALPHA:
            return GFX3D_BLEND_SRC_ALPHA;
        case AFUNC_A_COLOR:
            return GFX3D_BLEND_DST_COLOR;
        case AFUNC_ADST_ALPHA:
            return GFX3D_BLEND_DST_ALPHA;
        case AFUNC_AONE:
            return GFX3D_BLEND_ONE;
        case AFUNC_AOMSRC_ALPHA:
            return GFX3D_BLEND_INV_SRC_ALPHA;
        case AFUNC_AOM_COLOR:
            return GFX3D_BLEND_INV_DST_COLOR;
        case AFUNC_AOMDST_ALPHA:
            return GFX3D_BLEND_INV_DST_ALPHA;
        case AFUNC_ASATURATE:
            return GFX3D_BLEND_SRC_ALPHA_SATURATE;
        default:
            return GFX3D_BLEND_ZERO;
    }
}

static gfx3d_blend_t
dest_factor(int f)
{
    switch (f) {
        case AFUNC_ASRC_ALPHA:
            return GFX3D_BLEND_SRC_ALPHA;
        case AFUNC_A_COLOR:
            return GFX3D_BLEND_SRC_COLOR;
        case AFUNC_ACOLORBEFOREFOG:
            return GFX3D_BLEND_PREFOG_COLOR;
        case AFUNC_ADST_ALPHA:
            return GFX3D_BLEND_DST_ALPHA;
        case AFUNC_AONE:
            return GFX3D_BLEND_ONE;
        case AFUNC_AOMSRC_ALPHA:
            return GFX3D_BLEND_INV_SRC_ALPHA;
        case AFUNC_AOM_COLOR:
            return GFX3D_BLEND_INV_SRC_COLOR;
        case AFUNC_AOMDST_ALPHA:
            return GFX3D_BLEND_INV_DST_ALPHA;
        default:
            return GFX3D_BLEND_ZERO;
    }
}

/* The alpha a blend leaves, which only the alpha planes keep: the source's and the destination's, each weighed by one
   or zero, the only alpha factors there are. */
static gfx3d_dest_alpha_t
alpha_factors(int src, int dst)
{
    if (src == AFUNC_AONE)
        return (dst == AFUNC_AONE) ? GFX3D_DEST_ALPHA_ADD : GFX3D_DEST_ALPHA_SRC;
    return (dst == AFUNC_AONE) ? GFX3D_DEST_ALPHA_DST : GFX3D_DEST_ALPHA_ZERO;
}

static int
y_origin_of(const voodoo_t *voodoo)
{
    return (voodoo->type >= VOODOO_BANSHEE) ? voodoo->y_origin_swap : (voodoo->v_disp - 1);
}

/* A buffer in video memory, every field set: a fill's lies on the stack. */
static void
buffer_of(gfx3d_buffer_t *b, uint32_t offset, int pitch, int tiled)
{
    *b = (gfx3d_buffer_t) {
        .offset           = offset,
        .pitch            = (uint32_t) pitch,
        .layout           = tiled ? GFX3D_LAYOUT_TILES : GFX3D_LAYOUT_ROWS,
        .log2_tile_width  = 7, /* 128 bytes by 32 rows */
        .log2_tile_height = 5,
    };
}

/* A buffer a board of an SLI pair draws, as voodoo_half_triangle() keeps it: every other row of the screen, the even
   ones with initEnable's master/slave bit clear, screen row y at its row y >> 1. */
static void
sli_rows_of(const voodoo_t *voodoo, gfx3d_buffer_t *b)
{
    if (!SLI_ENABLED)
        return;
    b->log2_interleave = 1;
    b->phase           = (voodoo->initEnable & INITENABLE_SLI_MASTER_SLAVE) ? 1 : 0;
}

/* An operand of a source, or of its alpha on every channel. */
static gfx3d_operand_t
operand_of(gfx3d_source_t source, int alpha)
{
    const gfx3d_operand_t o = { .source = source, .alpha = (uint8_t) alpha };

    return o;
}

/* A TMU's texel as it is, 0 * c + texel as TEXTUREMODE_LOCAL has it, so that no factor or flip changes it. */
static gfx3d_combine_t
texel_as_is(void)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.d.source = GFX3D_SOURCE_TEXEL;
    return c;
}

/* A TMU's tc_mselect or tca_mselect. */
static gfx3d_operand_t
tmu_factor(int mselect, gfx3d_source_t other)
{
    switch (mselect) {
        case TC_MSELECT_CLOCAL:
            return operand_of(GFX3D_SOURCE_TEXEL, 0);
        case TC_MSELECT_AOTHER:
            return operand_of(other, 1);
        case TC_MSELECT_ALOCAL:
            return operand_of(GFX3D_SOURCE_TEXEL, 1);
        case TC_MSELECT_DETAIL:
            return operand_of(GFX3D_SOURCE_DETAIL, 0);
        case TC_MSELECT_LOD_FRAC:
            return operand_of(GFX3D_SOURCE_LOD_FRACTION, 0);
        default: /* zero and the reserved ones */
            return operand_of(GFX3D_SOURCE_ZERO, 0);
    }
}

/* A TMU's colour combine (shift 12 of textureMode) or alpha combine (shift 21). TMU1, the last, takes 0 for its
   other and never inverts, as voodoo_tmu_fetch_and_blend() draws it. */
static gfx3d_combine_t
tmu_combine(uint32_t mode, int shift, int last)
{
    const gfx3d_source_t other = last ? GFX3D_SOURCE_ZERO : GFX3D_SOURCE_NEXT_STAGE;
    gfx3d_combine_t      c;

    /* TMU1 keeps its texel unless it subtracts it */
    if (last && !((mode >> (shift + 1)) & 1))
        return texel_as_is();
    memset(&c, 0, sizeof(c));
    if (!((mode >> shift) & 1))
        c.a.source = other;
    if ((mode >> (shift + 1)) & 1)
        c.b.source = GFX3D_SOURCE_TEXEL;
    c.c            = tmu_factor((mode >> (shift + 2)) & 7, other);
    c.c.complement = !((mode >> (shift + 5)) & 1);
    if ((mode >> (shift + 6)) & 1)
        c.d.source = GFX3D_SOURCE_TEXEL;
    else if ((mode >> (shift + 7)) & 1)
        c.d = operand_of(GFX3D_SOURCE_TEXEL, 1);
    c.invert = !last && ((mode >> (shift + 8)) & 1);
    return c;
}

/* What rgb_sel and a_sel take. */
static gfx3d_source_t
color_other(int select)
{
    switch (select) {
        case CC_LOCALSELECT_ITER_RGB:
            return GFX3D_SOURCE_ITERATED;
        case CC_LOCALSELECT_TEX:
            return GFX3D_SOURCE_TEXTURE;
        case CC_LOCALSELECT_COLOR1:
            return GFX3D_SOURCE_COLOR1;
        default: /* the LFB colour, which only LFB writes have */
            return GFX3D_SOURCE_ZERO;
    }
}

/* The inputs of the colour path that what is drawn decides. */
typedef struct path_inputs_t {
    gfx3d_source_t other;       /* what rgb_sel takes */
    gfx3d_source_t alpha_other; /* what a_sel takes */
    gfx3d_source_t texture;     /* the texture, as a factor */
} path_inputs_t;

/* A triangle's, as fbzColorPath selects them. */
static path_inputs_t
triangle_inputs(uint32_t path)
{
    const path_inputs_t in = { color_other(path & 3), color_other((path >> 2) & 3), GFX3D_SOURCE_TEXTURE };

    return in;
}

/* A linear frame buffer pixel's: the colour and alpha written, whatever is selected, as voodoo_fb_cca_process() has
   them, which are its iterated ones too (Glide 2 reference, grLfbLock). */
static path_inputs_t
lfb_inputs(void)
{
    const path_inputs_t in = { GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_ITERATED };

    return in;
}

/* The colour unit, from fbzColorPath. */
static void
color_unit(uint32_t path, const path_inputs_t *in, gfx3d_unit_t *u)
{
    static const gfx3d_source_t alpha_locals[4]  = { GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_COLOR0, GFX3D_SOURCE_DEPTH, GFX3D_SOURCE_ITERATED };
    const gfx3d_operand_t       zero             = operand_of(GFX3D_SOURCE_ZERO, 0);
    const gfx3d_operand_t       local            = operand_of((path & (1 << 7)) ? GFX3D_SOURCE_SELECTED : ((path & (1 << 4)) ? GFX3D_SOURCE_COLOR0 : GFX3D_SOURCE_ITERATED), 0);
    const gfx3d_operand_t       alpha_other      = operand_of(in->alpha_other, 1);
    const gfx3d_operand_t       alpha_local      = operand_of(alpha_locals[(path >> 5) & 3], 1);
    const gfx3d_operand_t       texture_alpha    = operand_of(in->texture, 1);
    const gfx3d_operand_t       rgb_factors[8]   = { zero, local, alpha_other, alpha_local, texture_alpha, operand_of(in->texture, 0), zero, zero };
    const gfx3d_operand_t       alpha_factors[8] = { zero, alpha_local, alpha_other, alpha_local, texture_alpha, zero, zero, zero };
    const int                   rgb_add          = (path >> 14) & 3;

    memset(u, 0, sizeof(gfx3d_unit_t));
    if (!((path >> 8) & 1))
        u->rgb.a.source = in->other;
    if ((path >> 9) & 1)
        u->rgb.b = local;
    u->rgb.c            = rgb_factors[(path >> 10) & 7];
    u->rgb.c.complement = !((path >> 13) & 1);
    u->rgb.d            = (rgb_add == CC_ADD_CLOCAL) ? local : ((rgb_add == CC_ADD_ALOCAL) ? alpha_local : zero);
    u->rgb.invert       = (path >> 16) & 1;

    if (!((path >> 17) & 1))
        u->alpha.a = alpha_other;
    if ((path >> 18) & 1)
        u->alpha.b = alpha_local;
    u->alpha.c            = alpha_factors[(path >> 19) & 7];
    u->alpha.c.complement = !((path >> 22) & 1);
    if ((path >> 23) & 3)
        u->alpha.d = alpha_local;
    u->alpha.invert = (path >> 25) & 1;
}

/* How a TMU takes a coordinate past a map on an axis: clamped, or repeating the map, every other time mirrored. Both
   clamped and mirrored, a coordinate below 0 mirrors before it clamps, which no wrap mode is; that draws clamped. */
static gfx3d_wrap_t
wrap_of(int clamp, int mirror)
{
    if (clamp)
        return GFX3D_WRAP_CLAMP;
    return mirror ? GFX3D_WRAP_MIRROR_COMPLEMENT : GFX3D_WRAP_REPEAT;
}

/* The maps a TMU draws from: tLOD's lod_min and lod_max, whole maps. */
static void
lod_range(const voodoo_params_t *params, int tmu, int *lod_min, int *lod_max)
{
    const int low  = (params->tLOD[tmu] & 0x3f) >> 2;
    const int high = ((params->tLOD[tmu] >> 6) & 0x3f) >> 2;

    *lod_min = (low > LOD_MAX) ? LOD_MAX : low;
    *lod_max = (high > LOD_MAX) ? LOD_MAX : ((high < *lod_min) ? *lod_min : high);
}

/* A TMU's detail factor, from tDetail: its bias counted from map lod_min, where gfx3d's levels start. */
static gfx3d_detail_t
detail_of(const voodoo_params_t *params, int tmu)
{
    gfx3d_detail_t d;
    int            lod_min;
    int            lod_max;

    lod_range(params, tmu, &lod_min, &lod_max);
    d.lod   = voodoo_detail_bias(params, tmu) - lod_min * 256;
    d.scale = (unsigned int) params->detail_scale[tmu];
    d.max   = (uint8_t) params->detail_max[tmu];
    return d;
}

/* Map 0's width and height in texels: the cache entry's lod_min holds map tex_lod[lod_min]. */
static void
map0_size(const voodoo_params_t *params, int tmu, int lod_min, int *width, int *height)
{
    *width  = (params->tex_w_mask[tmu][lod_min] + 1) << params->tex_lod[tmu][lod_min];
    *height = (params->tex_h_mask[tmu][lod_min] + 1) << params->tex_lod[tmu][lod_min];
}

/* The texture cache entry of a TMU, from map lod_min up. Entry lod holds map tex_lod[lod]: with the maps split
   across the TMUs, a TMU holds every other map, and an entry for a map it lacks holds the next one. */
static void
texture_of(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params, int tmu, gfx3d_texture_t *tex)
{
    const int bias   = (params->tLOD[tmu] >> 12) & 0x3f;
    const int linear = voodoo->bilinear_enabled && (params->textureMode[tmu] & 6);
    const int entry  = params->tex_entry[tmu];
    int       lod_min;
    int       lod_max;
    int       last;
    int       width;
    int       height;
    int       held;

    lod_range(params, tmu, &lod_min, &lod_max);
    held = lod_min;
    map0_size(params, tmu, lod_min, &width, &height);
    last = lod_max;
    for (int lod = lod_min; lod <= lod_max; lod++)
        if (params->tex_lod[tmu][lod] > last)
            last = params->tex_lod[tmu][lod];
    gfx3d_texture_reset(tex);
    tex->format      = GFX3D_FMT_ARGB8888;
    tex->log2_width  = (log2_of(width) > (unsigned int) lod_min) ? (log2_of(width) - (unsigned int) lod_min) : 0;
    tex->log2_height = (log2_of(height) > (unsigned int) lod_min) ? (log2_of(height) - (unsigned int) lod_min) : 0;
    tex->levels      = (unsigned int) (last - lod_min + 1);
    for (int map = lod_min; map <= last; map++) {
        for (int lod = lod_min; lod <= lod_max; lod++)
            if (params->tex_lod[tmu][lod] == map) {
                held = lod;
                break;
            }
        /* a map this TMU lacks keeps the one before: it is never sampled */
        tex->level_offset[map - lod_min] = texture_offset[held] * 4;
        tex->level_pitch[map - lod_min]  = 256u >> params->tex_lod[tmu][held];
    }
    if (params->tLOD[tmu] & LOD_SPLIT)
        tex->level_parity = (!!(params->tLOD[tmu] & LOD_ODD) != (lod_min & 1)) ? GFX3D_PARITY_ODD : GFX3D_PARITY_EVEN;
    tex->wrap_s      = wrap_of(params->textureMode[tmu] & TEXTUREMODE_TCLAMPS, params->tLOD[tmu] & LOD_TMIRROR_S);
    tex->wrap_t      = wrap_of(params->textureMode[tmu] & TEXTUREMODE_TCLAMPT, params->tLOD[tmu] & LOD_TMIRROR_T);
    tex->mag_filter  = linear ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    tex->min_filter  = tex->mag_filter;
    tex->weight_bits = 4;
    tex->mip_filter  = (lod_max > lod_min) ? GFX3D_MIP_FLOOR : GFX3D_MIP_NONE;
    tex->lod_bias    = (float) (((bias & 0x20) ? (bias - 0x40) : bias) / 4.0); /* 4.2 signed */
    tex->memory    = &g->textures[tmu][entry];
    tex->memory_id = voodoo->texture_cache[tmu][entry].id;
}

/* The configuration a TMU sends in place of its texels under trexInit1's TREXINIT1_SEND_CONFIG, which Glide sets
   while it probes a board: the same texel everywhere, blue in its lowest byte. */
static void
config_texture(voodoo_gfx3d_t *g, const voodoo_t *voodoo, gfx3d_state_t *st)
{
    gfx3d_texture_t *tex = &st->texture[0];

    g->config_texel = voodoo->tmuConfig;
    st->textures    = 1;
    st->perspective = 0; /* its coordinates do not matter */
    gfx3d_texture_reset(tex);
    tex->format    = GFX3D_FMT_ARGB8888;
    tex->memory    = &g->config;
    tex->memory_id = voodoo->tmuConfig;
}

/* Trilinear filtering across the TMUs flips a TMU's blend at odd maps; gfx3d counts from lod_min. */
static gfx3d_flip_t
trilinear_flip(const voodoo_params_t *params, int tmu)
{
    int lod_min;
    int lod_max;

    if (!(params->textureMode[tmu] & TEXTUREMODE_TRILINEAR))
        return GFX3D_FLIP_NEVER;
    lod_range(params, tmu, &lod_min, &lod_max);
    return (lod_min & 1) ? GFX3D_FLIP_EVEN : GFX3D_FLIP_ODD;
}

/* Where the fog of a pixel comes from: an iterator, scaled to 0 to 1 for 0 to 255; IT_COUNT for none, and for the
   fog table, which reads W. */
static int
fog_source(const voodoo_params_t *params, double *scale)
{
    if (!(params->fogMode & FOG_ENABLE) || (params->fogMode & FOG_CONSTANT))
        return IT_COUNT;
    switch (params->fogMode & (FOG_Z | FOG_ALPHA)) {
        case FOG_W:
            *scale = 1.0 / 255.0; /* W's integer part */
            return IT_W;
        case FOG_Z:
            *scale = 1.0 / (256.0 * 255.0); /* bits 15 to 8 of the depth */
            return IT_Z;
        case FOG_ALPHA:
            *scale = 1.0 / 255.0;
            return IT_A;
        default:
            return IT_COUNT;
    }
}

/* Whether the fog comes from the fog table. */
static int
fog_by_table(const voodoo_params_t *params)
{
    return (params->fogMode & (FOG_ENABLE | FOG_CONSTANT | FOG_Z | FOG_ALPHA)) == FOG_ENABLE;
}

/* The fog table, when the fog comes from it: an entry and its delta at W's 16-bit float, as APPLY_FOG has it. */
static void
fog_table_of(const voodoo_params_t *params, gfx3d_state_t *st)
{
    if (!fog_by_table(params))
        return;
    st->fog_from_table = GFX3D_FOG_TABLE_W;
    for (int i = 0; i < 64; i++) {
        st->fog_table[i]       = params->fogTable[i].fog;
        st->fog_table_delta[i] = params->fogTable[i].dfog;
    }
}

/* The fog unit, as APPLY_FOG has it: colour + (fog colour - colour) * (fog + 1) >> 8, with FOG_ADD a fog colour
   of 0, with FOG_MULT not adding the colour back, with FOG_CONSTANT the fog colour added. */
static void
fog_unit(uint32_t mode, gfx3d_unit_t *u)
{
    const gfx3d_operand_t one = { .source = GFX3D_SOURCE_ZERO, .complement = 1 };

    memset(u, 0, sizeof(gfx3d_unit_t));
    u->alpha.a.source = GFX3D_SOURCE_COLOR;
    u->alpha.c        = one;
    if (mode & FOG_CONSTANT) {
        u->rgb.a.source = GFX3D_SOURCE_FOG_COLOR;
        u->rgb.c        = one;
        u->rgb.d.source = GFX3D_SOURCE_COLOR;
        return;
    }
    u->rgb.a.source = (mode & FOG_ADD) ? GFX3D_SOURCE_ZERO : GFX3D_SOURCE_FOG_COLOR;
    u->rgb.c.source = GFX3D_SOURCE_FOG;
    if (!(mode & FOG_MULT)) {
        u->rgb.b.source = GFX3D_SOURCE_COLOR;
        u->rgb.d.source = GFX3D_SOURCE_COLOR;
    }
}

/* The keys voodoo_half_triangle() tests before the colour combine: the chroma key on the colour path's other input, */
static void
chroma_key_of(uint32_t fbz, uint32_t key, gfx3d_source_t other, gfx3d_combiner_t *c)
{
    if (fbz & FBZ_CHROMAKEY) {
        c->key[KEY_CHROMA].source    = other;
        c->key[KEY_CHROMA].test.func = GFX3D_CMP_EQUAL;
        c->key[KEY_CHROMA].test.key  = key;
        c->key[KEY_CHROMA].test.mask = 0x00ffffff;
    }
}

/* and the alpha mask on bit 0 of the alpha path's. */
static void
alpha_mask_of(uint32_t fbz, gfx3d_source_t alpha_other, gfx3d_combiner_t *c)
{
    if (fbz & FBZ_ALPHA_MASK) {
        c->key[KEY_ALPHA_MASK].source    = alpha_other;
        c->key[KEY_ALPHA_MASK].test.func = GFX3D_CMP_EQUAL;
        c->key[KEY_ALPHA_MASK].test.mask = 0x01000000; /* bit 0 clear */
    }
}

/* The texture stages and their units, and the colour unit. */
static void
combiner_of(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params, gfx3d_state_t *st)
{
    const path_inputs_t in = triangle_inputs(params->fbzColorPath);
    gfx3d_combiner_t   *c  = &st->combiner;
    int                 tmus[GFX3D_MAX_TEXTURES];

    st->combine  = 1;
    c->product   = GFX3D_PRODUCT_SHIFT;
    c->color0    = params->color0;
    c->color1    = params->color1;
    st->textures = sampled_tmus(voodoo, params, tmus);
    color_unit(params->fbzColorPath, &in, &c->color);
    fog_unit(params->fogMode, &c->fog);
    chroma_key_of(params->fbzMode, params->chromaKey, in.other, c);
    alpha_mask_of(params->fbzMode, in.alpha_other, c);
    if (voodoo->trexInit1[0] & TREXINIT1_SEND_CONFIG)
        config_texture(g, voodoo, st);
    else
        for (unsigned int i = 0; i < st->textures; i++) {
            texture_of(g, voodoo, params, tmus[i], &st->texture[i]);
            st->perspective = st->perspective || (params->textureMode[tmus[i]] & TEXTUREMODE_TPERSP_ST);
        }
    if (st->textures < 2) {
        /* a TMU that samples alone passes its texel on as it is */
        c->stage[0].rgb   = texel_as_is();
        c->stage[0].alpha = texel_as_is();
        return;
    }
    for (int tmu = 0; tmu < 2; tmu++) {
        c->stage[tmu].rgb   = tmu_combine(params->textureMode[tmu], 12, tmu == 1);
        c->stage[tmu].alpha = tmu_combine(params->textureMode[tmu], 21, tmu == 1);
        c->stage[tmu].flip  = trilinear_flip(params, tmu);
        c->detail[tmu]      = detail_of(params, tmu);
    }
}

/* The dither fbzMode asks for. */
static void
dither_of(uint32_t fbz, gfx3d_state_t *st)
{
    st->dither        = (fbz & FBZ_DITHER) ? GFX3D_DITHER_FULL_RANGE : GFX3D_DITHER_NONE;
    st->dither_matrix = (fbz & FBZ_DITHER_2x2) ? GFX3D_DITHER_2X2 : GFX3D_DITHER_4X4;
}

/* The alpha test and the blend of alphaMode. */
static void
alpha_mode_of(uint32_t mode, gfx3d_state_t *st)
{
    st->alpha_test = mode & 1;
    st->alpha_func = (gfx3d_compare_t) ((mode >> 1) & 7);
    st->alpha_ref  = (int) (mode >> 24);
    st->blend      = (mode >> 4) & 1;
    st->blend_src  = source_factor((mode >> 8) & 0xf);
    st->blend_dst  = dest_factor((mode >> 12) & 0xf);
    /* Glide's R = min(255, Rs sR + Rd dR) with factors in 255ths, each term truncated as ALPHA_BLEND has it */
    st->blend_product = GFX3D_PRODUCT_TRUNCATE;
}

/* The depth as voodoo_half_triangle() forms, tests and writes it: from W in the W buffer, biased by zaColor, tested
   against zaColor itself as the depth source says, written only with the test on; the alpha planes write the alpha in
   its place, with or without it. Wants alpha_mode_of's blend, for the alpha planes' alpha. */
static void
depth_of(uint32_t fbz, uint32_t za_color, gfx3d_state_t *st)
{
    st->depth_test          = (fbz & FBZ_DEPTH_ENABLE) != 0;
    st->depth_write         = (fbz & FBZ_DEPTH_WMASK) && (fbz & (FBZ_DEPTH_ENABLE | FBZ_ALPHA_ENABLE));
    st->alpha_in_depth      = (fbz & FBZ_ALPHA_ENABLE) != 0;
    st->depth_func          = (gfx3d_compare_t) ((fbz >> 5) & 7);
    st->depth_bits          = 16;
    st->depth_source        = (fbz & FBZ_W_BUFFER) ? GFX3D_DEPTH_W_FLOAT16 : GFX3D_DEPTH_Z;
    st->depth_bias          = (fbz & FBZ_DEPTH_BIAS) ? (int16_t) za_color : 0;
    st->depth_test_constant = (fbz & FBZ_DEPTH_SOURCE) != 0;
    st->depth_constant      = za_color & 0xffff;
}

/* alphaMode's alpha test and blend, and the alpha the blend leaves in the alpha planes: the only alpha kept. */
static void
blend_of(uint32_t mode, gfx3d_state_t *st)
{
    alpha_mode_of(mode, st);
    if (st->blend && st->alpha_in_depth)
        st->dest_alpha = alpha_factors((mode >> 16) & 0xf, (mode >> 20) & 0xf);
}

static uint32_t
fog_color_of(const voodoo_params_t *params)
{
    return ((uint32_t) params->fogColor.r << 16) | ((uint32_t) params->fogColor.g << 8) | params->fogColor.b;
}

/* The row past the last one a triangle's vertices reach. */
static int
rows_below(const voodoo_params_t *params)
{
    const int32_t a = vertex_coord(params->vertexAy);
    const int32_t b = vertex_coord(params->vertexBy);
    const int32_t c = vertex_coord(params->vertexCy);
    int32_t       y = (a > b) ? a : b;

    y = (y > c) ? y : c;
    return ((y + 15) >> 4) + 1;
}

static void
state_of(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params, gfx3d_state_t *st)
{
    const uint32_t fbz      = params->fbzMode;
    const int      y_origin = y_origin_of(voodoo);
    const int      width    = params->col_tiled ? ((params->row_width >> 12) * 64) : (params->row_width / 2);

    gfx3d_state_reset(st);
    /* as voodoo_half_triangle() addresses them: a linear aux buffer takes the colour buffer's pitch */
    buffer_of(&st->color_buffer, params->draw_offset, params->row_width, params->col_tiled);
    buffer_of(&st->depth_buffer, params->aux_offset, params->aux_tiled ? params->aux_row_width : params->row_width, params->aux_tiled);
    sli_rows_of(voodoo, &st->color_buffer);
    sli_rows_of(voodoo, &st->depth_buffer);
    st->color_format     = GFX3D_FMT_RGB565;
    st->color_write_mask = (fbz & FBZ_RGB_WMASK) ? 0xffff : 0;
    st->count_pixels     = g->counting;
    if (fbz & FBZ_CLIP) {
        st->clip_left   = params->clipLeft;
        st->clip_right  = params->clipRight;
        st->clip_top    = params->clipLowY;
        st->clip_bottom = params->clipHighY;
    } else {
        st->clip_right  = width;
        st->clip_bottom = rows_below(params); /* with clipping off only the vertices limit the rows */
    }
    if (fbz & FBZ_Y_ORIGIN) {
        const int top = st->clip_top;

        st->clip_top    = y_origin + 1 - st->clip_bottom;
        st->clip_bottom = y_origin + 1 - top;
    }

    depth_of(fbz, params->zaColor, st);
    dither_of(fbz, st);
    st->dither_subtract = (fbz & FBZ_DITHER_SUB) && voodoo->dithersub_enabled;

    /* the stipple's pattern mode: byte y & 3 of the register for a row, its bit 7 - (x & 7) for a column, the frame
       buffer's; the rotate mode, which the register's position through the pixels drawn decides, is not drawn */
    if ((fbz & (FBZ_STIPPLE | FBZ_STIPPLE_PATT)) == (FBZ_STIPPLE | FBZ_STIPPLE_PATT)) {
        st->stipple = 1;
        for (int y = 0; y < 32; y++)
            st->stipple_pattern[y] = ((params->stipple >> (8 * (y & 3))) & 0xff) * 0x01010101u;
    }

    st->gouraud = 1;
    combiner_of(g, voodoo, params, st);

    blend_of(params->alphaMode, st);
    {
        double scale;

        st->fog       = (params->fogMode & FOG_ENABLE) && ((params->fogMode & FOG_CONSTANT) || (fog_source(params, &scale) != IT_COUNT) || fog_by_table(params));
        st->fog_color = fog_color_of(params);
    }
    fog_table_of(params, st);
}

/* How a stage's coordinates come from its TMU's S, T and W. */
typedef struct stage_setup_t {
    int    s;           /* IT_S0 or IT_S1, with T and W after it */
    int    perspective; /* S and T divide by W */
    double s_scale;     /* the texels of map 0 that an S of 1 is, over the width of the lowest map */
    double t_scale;
} stage_setup_t;

/* What every vertex of a triangle takes the same way. */
typedef struct vertex_setup_t {
    planes_t      planes;
    unsigned int  stages;
    stage_setup_t stage[GFX3D_MAX_TEXTURES];
    int           flip;   /* rows count up from y_origin */
    double        y_flip; /* y_origin + 1 */
    int           fog;    /* its iterator, IT_COUNT for none */
    double        fog_scale;
} vertex_setup_t;

static void
vertex_setup_of(const voodoo_t *voodoo, const voodoo_params_t *params, vertex_setup_t *vs)
{
    int tmus[GFX3D_MAX_TEXTURES];

    planes_of(params, &vs->planes);
    vs->stages = sampled_tmus(voodoo, params, tmus);
    for (unsigned int i = 0; i < vs->stages; i++) {
        const int      tmu   = tmus[i];
        stage_setup_t *stage = &vs->stage[i];
        int            lod_min;
        int            lod_max;
        int            width;
        int            height;

        lod_range(params, tmu, &lod_min, &lod_max);
        stage->s           = tmu ? IT_S1 : IT_S0;
        stage->perspective = (params->textureMode[tmu] & TEXTUREMODE_TPERSP_ST) != 0;
        map0_size(params, tmu, lod_min, &width, &height);
        stage->s_scale = 1.0 / (double) width;
        stage->t_scale = 1.0 / (double) height;
    }
    vs->flip   = (params->fbzMode & FBZ_Y_ORIGIN) != 0;
    vs->y_flip = (double) y_origin_of(voodoo) + 1.0;
    vs->fog    = fog_source(params, &vs->fog_scale);
}

/* A stage's coordinates at x, y: divided by W, which they then carry, or as they are with a W of 1. */
static void
coord_of(const planes_t *p, const stage_setup_t *stage, double x, double y, gfx3d_coord_t *c)
{
    const double w = stage->perspective ? value_at(p, stage->s + 2, x, y) : 1.0;
    const double q = (w != 0.0) ? (1.0 / w) : 1.0;

    c->w = (float) w;
    c->s = (float) (value_at(p, stage->s, x, y) * q * stage->s_scale);
    c->t = (float) (value_at(p, stage->s + 1, x, y) * q * stage->t_scale);
}

static void
vertex_of(const vertex_setup_t *vs, int32_t vx, int32_t vy, gfx3d_vertex_t *v)
{
    const planes_t *p = &vs->planes;
    const double    x = (double) vertex_coord(vx) / 16.0;
    const double    y = (double) vertex_coord(vy) / 16.0;

    memset(v, 0, sizeof(gfx3d_vertex_t));
    v->x      = (float) x;
    v->y      = (float) (vs->flip ? (vs->y_flip - y) : y);
    v->attr.r = (float) value_at(p, IT_R, x, y);
    v->attr.g = (float) value_at(p, IT_G, x, y);
    v->attr.b = (float) value_at(p, IT_B, x, y);
    v->attr.a = (float) value_at(p, IT_A, x, y);
    v->attr.z = (float) (value_at(p, IT_Z, x, y) / 65535.0);
    v->attr.w = (float) value_at(p, IT_W, x, y);
    if (vs->fog != IT_COUNT)
        v->attr.fog = (float) (value_at(p, vs->fog, x, y) * vs->fog_scale);
    for (unsigned int i = 0; i < vs->stages; i++)
        coord_of(p, &vs->stage[i], x, y, &v->attr.tex[i]);
}

void
voodoo_gfx3d_triangle(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params)
{
    gfx3d_state_t  st;
    vertex_setup_t vs;
    gfx3d_vertex_t v[3];

    state_of(g, voodoo, params, &st);
    vertex_setup_of(voodoo, params, &vs);
    vertex_of(&vs, params->vertexAx, params->vertexAy, &v[0]);
    vertex_of(&vs, params->vertexBx, params->vertexBy, &v[1]);
    vertex_of(&vs, params->vertexCx, params->vertexCy, &v[2]);
    gfx3d_guard_take(g->guard);
    gfx3d_draw(g->renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_guard_drew_triangle(g->guard, &st, &v[0], &v[1], &v[2]);
    if (params->draw_offset == g->shown)
        g->shown_drawn = 1;
    gfx3d_guard_give(g->guard);
}

/* The colour path of a linear frame buffer pixel: under the local colour's override the alpha written selects, colour 0
   with its bit 7 set, as the texture's alpha selects for a triangle. */
static uint32_t
lfb_path(uint32_t path, uint32_t alpha)
{
    if (!(path & (1u << 7)))
        return path;
    return (path & ~((1u << 7) | (1u << 4))) | ((alpha & 0x80) ? (1u << 4) : 0);
}

static void
lfb_key_of(const voodoo_t *voodoo, uint32_t path, lfb_key_t *k)
{
    const voodoo_params_t *params = &voodoo->params;

    k->fbzMode       = params->fbzMode;
    k->path          = path;
    k->alphaMode     = params->alphaMode;
    k->fogMode       = params->fogMode;
    k->fog_color     = fog_color_of(params);
    k->chromaKey     = params->chromaKey;
    k->color0        = params->color0;
    k->zaColor       = params->zaColor;
    k->color_offset  = voodoo->fb_write_offset;
    k->aux_offset    = params->aux_offset;
    k->row_width     = voodoo->row_width;
    k->aux_row_width = voodoo->aux_row_width;
    k->col_tiled     = voodoo->col_tiled;
    k->aux_tiled     = voodoo->aux_tiled;
}

/* The state of a linear frame buffer pixel put through the pixel pipeline, as voodoo_fb_writew() and
   voodoo_fb_writel() put one: into the buffer lfbMode writes and the aux buffer, addressed as a triangle's; its depth
   tested and written, or its alpha into the alpha planes, as a triangle's, from the depth the writer formed; the
   colour path on the colour written; without the alpha mask or dither subtraction. The clip window and the stipple
   are the writer's, and the fog the pixel's own. */
static void
lfb_state_of(const lfb_key_t *k, gfx3d_state_t *st)
{
    const path_inputs_t in = lfb_inputs();
    gfx3d_combiner_t   *c  = &st->combiner;

    gfx3d_state_reset(st);
    buffer_of(&st->color_buffer, k->color_offset, k->row_width, k->col_tiled);
    buffer_of(&st->depth_buffer, k->aux_offset, k->aux_tiled ? k->aux_row_width : k->row_width, k->aux_tiled);
    st->color_format     = GFX3D_FMT_RGB565;
    st->color_write_mask = (k->fbzMode & FBZ_RGB_WMASK) ? 0xffff : 0;
    st->clip_right       = INT32_MAX;
    st->clip_bottom      = INT32_MAX;
    depth_of(k->fbzMode, k->zaColor, st);
    st->depth_source = GFX3D_DEPTH_Z; /* W's float or Z, biased: the writer's */
    st->depth_bias   = 0;
    dither_of(k->fbzMode, st);

    st->combine = 1;
    c->product  = GFX3D_PRODUCT_SHIFT;
    c->color0   = k->color0;
    color_unit(k->path, &in, &c->color);
    fog_unit(k->fogMode, &c->fog);
    chroma_key_of(k->fbzMode, k->chromaKey, in.other, c);
    blend_of(k->alphaMode, st);
    st->fog       = (k->fogMode & FOG_ENABLE) != 0;
    st->fog_color = k->fog_color;
}

void
voodoo_gfx3d_lfb_pixel(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_gfx3d_lfb_t *lfb)
{
    static const gfx3d_attr_t level; /* nothing changes along one pixel */
    gfx3d_attr_t              at;
    lfb_key_t                 key;

    lfb_key_of(voodoo, lfb_path(voodoo->params.fbzColorPath, lfb->color >> 24), &key);
    if (!g->lfb_keyed || memcmp(&key, &g->lfb_key, sizeof(key))) {
        lfb_state_of(&key, &g->lfb_state);
        g->lfb_key   = key;
        g->lfb_keyed = 1;
    }
    memset(&at, 0, sizeof(at));
    at.a = (float) (lfb->color >> 24);
    at.r = (float) ((lfb->color >> 16) & 0xff);
    at.g = (float) ((lfb->color >> 8) & 0xff);
    at.b = (float) (lfb->color & 0xff);
    /* half a step up, so that truncating finds the depth and the fog again */
    at.z   = ((float) lfb->depth + 0.5f) / 65535.0f;
    at.fog = ((float) lfb->fog + 0.5f) / 255.0f;
    gfx3d_shade_span(&g->fb, &g->lfb_state, lfb->y, lfb->x, lfb->x + 1, &at, &level, &level);
}

void
voodoo_gfx3d_pixel_counters(voodoo_gfx3d_t *g, uint32_t counts[VOODOO_PIXEL_COUNTERS])
{
    gfx3d_counters_t c;

    g->counting = 1;
    voodoo_gfx3d_synchronize(g);
    gfx3d_renderer_counters(g->renderer, &c);
    /* the stipple's drops count in fbiPixelsIn alone, as the renderer here counts them */
    counts[VOODOO_PIXELS_IN]   = (uint32_t) c.walked;
    counts[VOODOO_CHROMA_FAIL] = (uint32_t) c.combine_keyed[KEY_CHROMA];
    counts[VOODOO_Z_FAIL]      = (uint32_t) c.depth;
    counts[VOODOO_A_FAIL]      = (uint32_t) (c.combine_keyed[KEY_ALPHA_MASK] + c.alpha); /* the alpha mask's too (5.34) */
    counts[VOODOO_PIXELS_OUT]  = (uint32_t) c.passed;
}

void
voodoo_gfx3d_clear_pixel_counters(voodoo_gfx3d_t *g)
{
    static const gfx3d_counters_t none;

    g->counting = 1;
    voodoo_gfx3d_synchronize(g);
    gfx3d_renderer_set_counters(g->renderer, &none);
}

/* Fills a rectangle of 16-bit pixels; the caller holds the guard. */
static void
fill(voodoo_gfx3d_t *g, const gfx3d_buffer_t *b, int left, int top, int right, int bottom, uint32_t value)
{
    gfx3d_fill_t f;

    memset(&f, 0, sizeof(f));
    f.buffer = *b;
    f.bytes  = 2;
    f.left   = left;
    f.top    = top;
    f.right  = right;
    f.bottom = bottom;
    f.value  = value;
    gfx3d_fill(g->renderer, &f);
    gfx3d_guard_filled(g->guard, &f);
}

/* As voodoo_fastfill() addresses the buffers: by the layout in force, not the triangle's. A board of an SLI pair
   fills its own rows of the clip, as its triangles keep them; voodoo_fastfill() steps two rows from the clip's top
   whatever its parity, filling a row above the clip on the even rows' board from an odd top, and a row below it on
   the odd rows' board from an even top to an odd bottom. */
void
voodoo_gfx3d_fastfill(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params)
{
    const uint32_t fbz = params->fbzMode;
    int            low_y;
    int            high_y;
    gfx3d_buffer_t b;

    voodoo_fastfill_rows(voodoo, params, &low_y, &high_y);
    gfx3d_guard_take(g->guard);
    if (fbz & FBZ_RGB_WMASK) {
        const uint32_t r  = (params->color1 >> 19) & 0x1f;
        const uint32_t g6 = (params->color1 >> 10) & 0x3f;
        const uint32_t b5 = (params->color1 >> 3) & 0x1f;

        buffer_of(&b, params->draw_offset, voodoo->row_width, voodoo->col_tiled);
        sli_rows_of(voodoo, &b);
        fill(g, &b, params->clipLeft, low_y, params->clipRight, high_y, (r << 11) | (g6 << 5) | b5);
        if (params->draw_offset == g->shown)
            g->shown_drawn = 1;
    }
    if (fbz & FBZ_DEPTH_WMASK) {
        buffer_of(&b, params->aux_offset, voodoo->aux_row_width, voodoo->aux_tiled);
        sli_rows_of(voodoo, &b);
        fill(g, &b, params->clipLeft, low_y, params->clipRight, high_y, voodoo_fastfill_aux(params));
    }
    gfx3d_guard_give(g->guard);
}

/* The bytes of the colour buffer scan-out shows. */
static uint32_t
shown_bytes(const voodoo_t *voodoo)
{
    const uint32_t rows = voodoo->col_tiled ? (uint32_t) ((voodoo->v_disp + 31) >> 5) : (uint32_t) voodoo->v_disp;

    return rows * (uint32_t) voodoo->row_width;
}

void
voodoo_gfx3d_show(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset)
{
    gfx3d_guard_take(g->guard);
    g->shown       = offset;
    g->shown_drawn = offset != VOODOO_GFX3D_NOTHING;
    if (g->shown_drawn)
        gfx3d_synchronize_begin(g->renderer, offset, shown_bytes(voodoo));
    gfx3d_guard_give(g->guard);
}

void
voodoo_gfx3d_scan_out(voodoo_gfx3d_t *g, uint32_t offset, uint32_t bytes)
{
    if ((g->desktop == offset) && (g->desktop_bytes == bytes))
        return;
    gfx3d_guard_take(g->guard);
    g->desktop       = offset;
    g->desktop_bytes = bytes;
    gfx3d_guard_give(g->guard);
}

int
voodoo_gfx3d_retrace(voodoo_gfx3d_t *g, const voodoo_t *voodoo)
{
    uint32_t shown;
    int      drawn;
    int      state   = 0;
    int      desktop = 0;

    if (g->shown_drawn) {
        gfx3d_guard_take(g->guard);
        shown          = g->shown;
        drawn          = g->shown_drawn;
        g->shown_drawn = 0; /* what is drawn into it from here on sets it again */
        gfx3d_guard_give(g->guard);
        if (drawn) {
            /* waited for: the guest takes its swap as done at this retrace, and may clear the other buffer in video
               memory next, which scan-out must have left by then */
            gfx3d_guard_cpu_access(g->guard, shown, shown_bytes(voodoo));
            state = GFX3D_SYNC_LANDED;
        }
    }
    /* asked for at every retrace: what is drawn or copied into the desktop, or made the desktop, has no swap to say so */
    if (g->desktop_bytes)
        desktop = gfx3d_guard_cpu_access_try(g->guard, g->desktop, g->desktop_bytes);
    return (((state | desktop) & GFX3D_SYNC_LANDED) ? VOODOO_GFX3D_LANDED : 0)
        | (((state | desktop) & GFX3D_SYNC_BEHIND) ? VOODOO_GFX3D_BEHIND : 0) | ((desktop & GFX3D_SYNC_LANDED) ? VOODOO_GFX3D_DESKTOP : 0);
}

/* A blit the renderer holds may have drawn into the desktop, which scan-out shows: the read-back of the rows its
   rectangles wrote (of a tiled buffer the strips of those rows) starts now, unless one is in flight, and a retrace
   takes it. */
static void
held_in_desktop(voodoo_gfx3d_t *g, const gfx3d_blit_t *op)
{
    const gfx3d_buffer_t *b     = &op->dst.buffer;
    const unsigned int    strip = (b->layout == GFX3D_LAYOUT_TILES) ? b->log2_tile_height : 0;

    for (unsigned int i = 0; i < op->rect_count; i++) {
        const int      top    = (op->rects[i].top > op->clip_top) ? op->rects[i].top : op->clip_top;
        const int      bottom = (op->rects[i].bottom < op->clip_bottom) ? op->rects[i].bottom : op->clip_bottom;
        const uint64_t begin  = (uint64_t) b->offset + ((uint32_t) top >> strip) * (uint64_t) b->pitch;
        const uint64_t end    = (uint64_t) b->offset + ((((uint32_t) bottom - 1) >> strip) + 1) * (uint64_t) b->pitch;

        if ((bottom > top) && (begin < ((uint64_t) g->desktop + g->desktop_bytes)) && (end > g->desktop))
            gfx3d_synchronize_begin(g->renderer, (uint32_t) begin, (uint32_t) (end - begin));
    }
}

/* A board's video memory, for what is drawn into it at once. */
static void
video_memory_of(const voodoo_t *voodoo, gfx3d_memory_t *mem)
{
    memset(mem, 0, sizeof(gfx3d_memory_t));
    mem->base = voodoo->fb_mem;
    mem->size = voodoo->fb_mask + 1;
}

/* After the renderer took a blit, or a line of one when walk is not NULL, under the guard: whether video memory
   holds its pixels. */
static int
blit_landed(voodoo_gfx3d_t *g, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk, int taken)
{
    gfx3d_guard_blitted(g->guard, op, walk);
    if (taken == GFX3D_BLIT_HELD) {
        g->shown_drawn = 1; /* wherever it drew: the next retrace asks for the shown buffer's bytes */
        held_in_desktop(g, op);
    }
    return taken == GFX3D_BLIT_LANDED;
}

int
voodoo_gfx3d_blit(voodoo_t *voodoo, const gfx3d_blit_t *op)
{
    voodoo_gfx3d_t *g = voodoo->gfx3d;
    gfx3d_memory_t  mem;
    int             landed;

    if (!g) {
        video_memory_of(voodoo, &mem);
        gfx3d_blit_memory(&mem, op);
        return 1;
    }
    gfx3d_guard_take(g->guard);
    landed = blit_landed(g, op, NULL, gfx3d_blit(g->renderer, op));
    gfx3d_guard_give(g->guard);
    return landed;
}

int
voodoo_gfx3d_blit_line(voodoo_t *voodoo, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk, const gfx3d_line_pattern_t *pattern)
{
    voodoo_gfx3d_t      *g = voodoo->gfx3d;
    gfx3d_line_pattern_t moved;
    gfx3d_memory_t       mem;
    int                  landed;

    if (!g) {
        video_memory_of(voodoo, &mem);
        gfx3d_blit_line_memory(&mem, op, walk, pattern);
        return 1;
    }
    moved = *pattern; /* the renderer moves a pattern on past the walk; the engine keeps its own place */
    gfx3d_guard_take(g->guard);
    landed = blit_landed(g, op, walk, gfx3d_blit_line(g->renderer, op, walk, &moved));
    gfx3d_guard_give(g->guard);
    return landed;
}

void
voodoo_gfx3d_rect(gfx3d_blit_rect_t *r, int x, int x_dir, int count, int y, int y_dir, int rows)
{
    memset(r, 0, sizeof(gfx3d_blit_rect_t));
    r->left   = (x_dir > 0) ? x : (x - count + 1);
    r->right  = r->left + count;
    r->top    = (y_dir > 0) ? y : (y - rows + 1);
    r->bottom = r->top + rows;
}

/* Whether [offset, offset + size) lies in a command FIFO that is on: its words are commands and no pixels of a buffer,
   a draw over them overwriting the commands themselves. */
static int
in_command_fifo(const voodoo_t *voodoo, uint32_t offset, uint32_t size)
{
    const uint64_t end = (uint64_t) offset + size;

    return (voodoo->cmdfifo_enabled && (offset >= voodoo->cmdfifo_base) && (end <= voodoo->cmdfifo_end))
        || (voodoo->cmdfifo_enabled_2 && (offset >= voodoo->cmdfifo_base_2) && (end <= voodoo->cmdfifo_end_2));
}

void
voodoo_gfx3d_cpu_access(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset, uint32_t size)
{
    if (!in_command_fifo(voodoo, offset, size))
        gfx3d_guard_cpu_access(g->guard, offset, size);
}

voodoo_gfx3d_t *
voodoo_gfx3d_open(voodoo_t *voodoo, const char *backend)
{
    voodoo_gfx3d_t *g = (voodoo_gfx3d_t *) calloc(1, sizeof(voodoo_gfx3d_t));

    if (!g)
        return NULL;
    g->fb.base = voodoo->fb_mem;
    g->fb.size = voodoo->fb_mask + 1;
    for (int tmu = 0; tmu < 2; tmu++)
        for (int c = 0; c < TEX_CACHE_MAX; c++) {
            g->textures[tmu][c].base = (uint8_t *) voodoo->texture_cache[tmu][c].data;
            g->textures[tmu][c].size = voodoo->texture_cache[tmu][c].data ? (texture_offset[LOD_MAX + 2] * 4) : 0;
        }
    g->config.base = (uint8_t *) &g->config_texel;
    g->config.size = sizeof(g->config_texel);
    g->renderer = gfx3d_renderer_create(&g->fb, gfx3d_backend_named(backend));
    if (g->renderer)
        g->guard = gfx3d_guard_create(g->renderer, GFX3D_GUARD_OTHER_THREAD, NULL, NULL, NULL);
    if (!g->guard) {
        voodoo_gfx3d_close(g);
        return NULL;
    }
    g->shown = UINT32_MAX;
    return g;
}

voodoo_gfx3d_t *
voodoo_gfx3d_open_host(voodoo_t *voodoo)
{
    voodoo_gfx3d_t *g;

    if (!voodoo->gpu_renderer)
        return NULL;
    g = voodoo_gfx3d_open(voodoo, "auto");
    if (g && (gfx3d_renderer_backend(g->renderer) == GFX3D_BACKEND_SOFTWARE)) {
        voodoo_gfx3d_close(g);
        g = NULL;
    }
    pclog("Voodoo: triangles drawn %s\n", g ? "on the host GPU" : "here, no host GPU starting");
    return g;
}

void
voodoo_gfx3d_close(voodoo_gfx3d_t *g)
{
    if (!g)
        return;
    gfx3d_guard_close(g->guard);
    gfx3d_renderer_close(g->renderer);
    free(g);
}

const char *
voodoo_gfx3d_backend(const voodoo_gfx3d_t *g)
{
    return gfx3d_backend_name(gfx3d_renderer_backend(g->renderer));
}

struct gfx3d_renderer_t *
voodoo_gfx3d_renderer(voodoo_gfx3d_t *g)
{
    return g->renderer;
}

void
voodoo_gfx3d_synchronize(voodoo_gfx3d_t *g)
{
    gfx3d_guard_synchronize(g->guard);
}

void
voodoo_gfx3d_cpu_written(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset, uint32_t size)
{
    if (!in_command_fifo(voodoo, offset, size))
        gfx3d_guard_cpu_written(g->guard, offset, size);
}
