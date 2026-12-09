/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tdglide's Glide side: opens the board, puts a case's scene into the buffers through the linear frame buffer, sets
   the case's state and draws its primitive through Glide 2.4 calls, and reads the cell and the pixel counters back.
   Every case starts from the state grSstWinOpen left (grGlideGetState right after it). */
#include <stdlib.h>
#include <string.h>
#include "tdglide.h"

static GrState base_state;
static u8      tex_data[2][256 * 256 * 2 * 2];

/* The tables a texture decodes through, one object each, whose contents never change: Voodoo Graphics' and Voodoo2's
   Glide skip an NCC table's download when it is the table they last loaded, by its address. */
static GuNccTable   ncc_tables[2];
static GuTexPalette palette;

/* The Glide 2 of a version string such as "2.56.00.0459", by its minor series. */
static int
glide_of(const char *version)
{
    const char *p     = strstr(version, "2.");
    const int   minor = p ? atoi(p + 2) : 0;

    if (minor >= 60)
        return TDG_GLIDE_H3;
    return minor >= 50 ? TDG_GLIDE_CVG : TDG_GLIDE_SST1;
}

int
tdg_glide_open(tdg_board *b)
{
    GrHwConfiguration hw;
    int               i;

    memset(b, 0, sizeof(*b));
    grGlideInit();
    if (!grSstQueryHardware(&hw) || hw.num_sst < 1)
        return -1;
    grGlideGetVersion(b->version);
    b->glide = glide_of(b->version);
    b->type = hw.SSTs[0].type;
    if (b->type == GR_SSTTYPE_VOODOO) {
        const GrVoodooConfig_t *v = &hw.SSTs[0].sstBoard.VoodooConfig;

        b->fb_mb   = v->fbRam;
        b->fbi_rev = v->fbiRev;
        b->tmus    = v->nTexelfx;
        b->sli     = v->sliDetect;
        for (i = 0; i < 2 && i < v->nTexelfx; i++) {
            b->tmu_rev[i] = v->tmuConfig[i].tmuRev;
            b->tmu_mb[i]  = v->tmuConfig[i].tmuRam;
        }
    } else if (b->type == GR_SSTTYPE_SST96) {
        b->fb_mb     = hw.SSTs[0].sstBoard.SST96Config.fbRam;
        b->tmus      = hw.SSTs[0].sstBoard.SST96Config.nTexelfx;
        b->tmu_rev[0] = hw.SSTs[0].sstBoard.SST96Config.tmuConfig.tmuRev;
        b->tmu_mb[0]  = hw.SSTs[0].sstBoard.SST96Config.tmuConfig.tmuRam;
    }
    if (b->tmus > 2)
        b->tmus = 2;
    grSstSelect(0);
    if (!grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1))
        return -2;
    grGlideGetState(&base_state);
    return 0;
}

void
tdg_glide_close(void)
{
    grGlideShutdown();
}

/* ---- the scene ---- */

static void
scene(const tdg_case *c)
{
    static u16 color[TDG_PIXELS], aux[TDG_PIXELS];
    int        x, y;
    int        planes = c->st.alpha_mask && c->st.depth_mode == GR_DEPTHBUFFER_DISABLE;
    u16        plain_color = (u16) (((TDG_R(c->sc.color) >> 3) << 11) | ((TDG_G(c->sc.color) >> 2) << 5)
                             | (TDG_B(c->sc.color) >> 3));
    u16        plain_aux = (u16) (planes ? (c->sc.alpha & 0xff) : c->sc.depth);

    grBufferClear(0, 0, GR_WDEPTHVALUE_FARTHEST);
    for (y = 0; y < TDG_H; y++)
        for (x = 0; x < TDG_W; x++) {
            int p = y * TDG_W + x;

            if (c->sc.kind == TDG_SCENE_STRIPES) {
                /* colours in columns of 8, the depth or alpha in rows of 8: every pairing appears */
                color[p] = (u16) tdg_mix(0x51UL + (u32) (x >> 3));
                aux[p]   = (u16) (planes ? tdg_mix(0x77UL + (u32) (y >> 3)) & 0xff : tdg_mix(0x99UL + (u32) (y >> 3)));
            } else {
                color[p] = plain_color;
                aux[p]   = plain_aux;
            }
        }
    grLfbWriteRegion(GR_BUFFER_BACKBUFFER, TDG_X, TDG_Y, GR_LFB_SRC_FMT_565, TDG_W, TDG_H, TDG_W * 2, color);
    grLfbWriteRegion(GR_BUFFER_AUXBUFFER, TDG_X, TDG_Y, GR_LFB_SRC_FMT_ZA16, TDG_W, TDG_H, TDG_W * 2, aux);
}

/* ---- the state ---- */

static void
texture(const tdg_board *b, int unit, const tdg_tmu *u)
{
    GrChipID_t tmu = (GrChipID_t) unit;
    GrTexInfo  info;

    if (unit >= b->tmus)
        return;
    if (!u->on) {
        /* a unit without a texture passes zero downstream, as the model takes it */
        grTexCombine(tmu, GR_COMBINE_FUNCTION_ZERO, GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                     GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        return;
    }
    info.smallLod    = u->small_lod;
    info.largeLod    = u->large_lod;
    info.aspectRatio = u->aspect;
    info.format      = u->format;
    info.data        = tex_data[unit];
    tdg_tex_build(u, tex_data[unit]);
    grTexDownloadMipMap(tmu, grTexMinAddress(tmu), GR_MIPMAPLEVELMASK_BOTH, &info);
    if (u->format == GR_TEXFMT_YIQ_422 || u->format == GR_TEXFMT_AYIQ_8422) {
        tdg_ncc(u->ncc_set, &ncc_tables[u->ncc_set]);
        grTexDownloadTable(tmu, (GrTexTable_t) u->table, &ncc_tables[u->ncc_set]);
        grTexNCCTable(tmu, (GrNCCTable_t) u->table);
    }
    if (u->format == GR_TEXFMT_P_8 || u->format == GR_TEXFMT_AP_88) {
        tdg_palette(&palette);
        grTexDownloadTable(tmu, GR_TEXTABLE_PALETTE, &palette);
    }
    grTexSource(tmu, grTexMinAddress(tmu), GR_MIPMAPLEVELMASK_BOTH, &info);
    grTexFilterMode(tmu, u->min_filter, u->mag_filter);
    grTexClampMode(tmu, u->clamp_s, u->clamp_t);
    grTexMipMapMode(tmu, u->mipmap, u->lod_blend ? FXTRUE : FXFALSE);
    grTexLodBiasValue(tmu, u->lod_bias);
    grTexDetailControl(tmu, u->detail_bias, (FxU8) u->detail_scale, u->detail_max);
    grTexCombine(tmu, u->rgb.func, u->rgb.factor, u->alpha.func, u->alpha.factor, u->rgb.invert ? FXTRUE : FXFALSE,
                 u->alpha.invert ? FXTRUE : FXFALSE);
}

static void
state(const tdg_board *b, const tdg_state *s)
{
    GrFog_t fog[GR_FOG_TABLE_SIZE];
    u8      table[64];
    int     i;

    texture(b, 1, &s->tmu[1]);
    texture(b, 0, &s->tmu[0]);
    grConstantColorValue(s->constant);
    grColorCombine(s->cc.func, s->cc.factor, s->cc.local, s->cc.other, s->cc.invert ? FXTRUE : FXFALSE);
    grAlphaCombine(s->ac.func, s->ac.factor, s->ac.local, s->ac.other, s->ac.invert ? FXTRUE : FXFALSE);
    grAlphaControlsITRGBLighting(s->itrgb_lighting ? FXTRUE : FXFALSE);
    grAlphaBlendFunction(s->blend_src, s->blend_dst, s->blend_asrc, s->blend_adst);
    grAlphaTestFunction(s->alpha_func);
    grAlphaTestReferenceValue((GrAlpha_t) s->alpha_ref);
    grChromakeyValue(s->chroma_key);
    grChromakeyMode(s->chroma ? GR_CHROMAKEY_ENABLE : GR_CHROMAKEY_DISABLE);
    /* fbzMode's write masks as a function of the case alone: grColorMask's alpha flag sets the alpha planes and the
       auxiliary write mask together (0x40400) only with depth buffering off, and leaves them alone with it on; so
       it goes first, with depth buffering off, and grDepthMask has the last word on the write mask. */
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grColorMask(s->rgb_mask ? FXTRUE : FXFALSE,
                s->alpha_mask && s->depth_mode == GR_DEPTHBUFFER_DISABLE ? FXTRUE : FXFALSE);
    grDepthBufferMode(s->depth_mode);
    grDepthBufferFunction(s->depth_func);
    grDepthMask(s->depth_mask ? FXTRUE : FXFALSE);
    grDepthBiasLevel((FxI16) s->depth_bias);
    tdg_fog_table(s->fog_table, table);
    for (i = 0; i < GR_FOG_TABLE_SIZE; i++)
        fog[i] = table[i];
    grFogTable(fog);
    grFogColorValue(s->fog_color);
    grFogMode(s->fog_mode);
    grDitherMode(s->dither);
    grCullMode(s->cull);
    grSstOrigin(s->origin);
    if (s->clip[2])
        grClipWindow(TDG_X + s->clip[0], TDG_Y + s->clip[1], TDG_X + s->clip[2], TDG_Y + s->clip[3]);
    else
        grClipWindow(0, 0, SCREEN_W, SCREEN_H);
}

/* ---- the primitive ---- */

static void
vertex(const tdg_case *c, const tdg_vertex *v, GrVertex *g)
{
    int i;

    memset(g, 0, sizeof(*g));
    g->x   = (float) TDG_X + v->x;
    g->y   = (c->st.origin == GR_ORIGIN_LOWER_LEFT ? (float) (SCREEN_H - TDG_Y - TDG_H) : (float) TDG_Y) + v->y;
    g->z   = v->z;
    g->ooz = v->z;
    g->r   = v->r;
    g->g   = v->g;
    g->b   = v->b;
    g->a   = v->a;
    g->oow = v->oow;
    for (i = 0; i < GLIDE_NUM_TMU; i++) {
        g->tmuvtx[i].sow = v->s * v->oow;
        g->tmuvtx[i].tow = v->t * v->oow;
        g->tmuvtx[i].oow = v->oow;
    }
}

/* A 32-bit word as the CPU writes it for the word the hardware decodes: lfbMode swizzles the bytes first and then
   swaps the 16-bit halves (5.20), both their own inverses, so the CPU applies them the other way round. */
static u32
lfb_word(const tdg_lfb *l, u32 decoded, int halves)
{
    u32 w = (halves && l->swap) ? ((decoded >> 16) | (decoded << 16)) : decoded;

    if (l->swizzle)
        w = (w >> 24) | ((w >> 8) & 0xff00UL) | ((w << 8) & 0xff0000UL) | (w << 24);
    return w;
}

/* The rectangle through grLfbLock: a 16-bit format two pixels to a 32-bit word (the left one low unless swapped) or
   a pixel to a 16-bit write; 8:8:8(:8) a pixel to a word, which is never swapped; a colour with a depth the depth
   high unless swapped. An origin at the bottom counts rows up from the screen's last. Glide takes depth-only writes
   through the auxiliary buffer. */
static void
lfb_write(const tdg_lfb *l)
{
    const int        bits   = tdg_lfb_color_bits(l->format);
    const GrBuffer_t buffer = bits ? GR_BUFFER_BACKBUFFER : GR_BUFFER_AUXBUFFER;
    GrLfbInfo_t      info;
    int              x, y;

    grLfbWriteColorFormat((GrColorFormat_t) l->lanes);
    grLfbWriteColorSwizzle(l->swizzle ? FXTRUE : FXFALSE, l->swap ? FXTRUE : FXFALSE);
    grLfbConstantAlpha((GrAlpha_t) l->alpha);
    grLfbConstantDepth((FxU16) l->depth);
    info.size = sizeof(info);
    if (grLfbLock(GR_LFB_WRITE_ONLY, buffer, (GrLfbWriteMode_t) l->format, (GrOriginLocation_t) l->origin,
                  l->pipeline ? FXTRUE : FXFALSE, &info)) {
        for (y = l->y0; y < l->y1; y++) {
            int  row  = l->origin == GR_ORIGIN_LOWER_LEFT ? SCREEN_H - 1 - (TDG_Y + y) : TDG_Y + y;
            u8  *line = (u8 *) info.lfbPtr + (u32) row * info.strideInBytes;

            for (x = l->x0; x < l->x1; x++) {
                int sx = TDG_X + x;
                u32 one;

                if (tdg_lfb_pixel_bytes(l->format) == 4) {
                    one = bits == 32 ? tdg_lfb_color(l, x, y)
                                     : ((u32) tdg_lfb_depth(l, x, y) << 16) | tdg_lfb_color(l, x, y);
                    *(volatile u32 *) (line + 4 * sx) = lfb_word(l, one, bits == 16);
                } else {
                    /* 16 bits a pixel: the colour, or a depth (ZA16) */
                    one = bits ? tdg_lfb_color(l, x, y) : tdg_lfb_depth(l, x, y);
                    if (!l->wide)
                        *(volatile u16 *) (line + 2 * sx) = (u16) one;
                    else if (!(x & 1)) {
                        u32 right = bits ? tdg_lfb_color(l, x + 1, y) : tdg_lfb_depth(l, x + 1, y);

                        *(volatile u32 *) (line + 2 * sx) = lfb_word(l, (right << 16) | one, 1);
                    }
                }
            }
        }
        grLfbUnlock(GR_LFB_WRITE_ONLY, buffer);
    } else
        plat_debug("  grLfbLock failed\r\n");
    /* the scene's writes take the defaults */
    grLfbWriteColorFormat(GR_COLORFORMAT_ARGB);
    grLfbWriteColorSwizzle(FXFALSE, FXFALSE);
}

static void
primitive(const tdg_case *c)
{
    GrVertex g[TDG_MAX_VERTICES];
    int      i;

    for (i = 0; i < c->pr.n; i++)
        vertex(c, &c->pr.v[i], &g[i]);
    switch (c->pr.kind) {
        case TDG_PRIM_TRIS:
            for (i = 0; i + 2 < c->pr.n; i += 3)
                grDrawTriangle(&g[i], &g[i + 1], &g[i + 2]);
            break;
        case TDG_PRIM_AA_TRIS:
            for (i = 0; i + 2 < c->pr.n; i += 3)
                grAADrawTriangle(&g[i], &g[i + 1], &g[i + 2], FXTRUE, FXTRUE, FXTRUE);
            break;
        case TDG_PRIM_FAN:
            grDrawPolygonVertexList(c->pr.n, g);
            break;
        case TDG_PRIM_PLANAR:
            grDrawPlanarPolygonVertexList(c->pr.n, g);
            break;
        case TDG_PRIM_LINES:
            for (i = 0; i + 1 < c->pr.n; i += 2)
                grDrawLine(&g[i], &g[i + 1]);
            break;
        case TDG_PRIM_POINTS:
            for (i = 0; i < c->pr.n; i++)
                grDrawPoint(&g[i]);
            break;
        case TDG_PRIM_CLEAR:
            grBufferClear(c->pr.clear_color, (GrAlpha_t) c->pr.clear_alpha, (FxU16) c->pr.clear_depth);
            break;
        case TDG_PRIM_LFB:
            lfb_write(&c->pr.lfb);
            break;
        default:
            break;
    }
}

void
tdg_glide_scene(const tdg_case *c)
{
    grGlideSetState(&base_state);
    scene(c);
    grSstIdle();
}

void
tdg_glide_draw(const tdg_board *b, const tdg_case *c)
{
    state(b, &c->st);
    grSstResetPerfStats();
    primitive(c);
    grSstIdle();
    grSstOrigin(GR_ORIGIN_UPPER_LEFT); /* the reads below are top down */
}

void
tdg_glide_read(tdg_cell *cell)
{
    grLfbReadRegion(GR_BUFFER_BACKBUFFER, TDG_X, TDG_Y, TDG_W, TDG_H, TDG_W * 2, cell->color);
    grLfbReadRegion(GR_BUFFER_AUXBUFFER, TDG_X, TDG_Y, TDG_W, TDG_H, TDG_W * 2, cell->aux);
}

void
tdg_glide_counts(tdg_counts *n)
{
    GrSstPerfStats_t p;

    grSstPerfStats(&p);
    n->in          = p.pixelsIn;
    n->chroma_fail = p.chromaFail;
    n->z_fail      = p.zFuncFail;
    n->a_fail      = p.aFuncFail;
    n->out         = p.pixelsOut;
}
