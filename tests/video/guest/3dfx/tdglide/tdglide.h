/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tdglide: a guest program that drives a 3dfx board through 3dfx's own Glide 2 library, draws cases, reads the
   buffers and the pixel counters back and compares them with a CPU model of the Voodoo pixel pipeline, built from
   3dfx's specifications (SST-1 r1.61, Voodoo2 r1.16, Voodoo3 r1.0) and the Glide 2.4 reference manual.

   A case is data: a whole pipeline state (tdg_state), what the buffers hold before (tdg_scene) and the primitive
   drawn (tdg_prim). Suites make cases by sweeping the state space; nothing below knows a particular case.
     tdglide_core.c   runs cases: draws them, compares them with the model, writes the log and the BMPs
     tdglide_glide.c  turns a case into Glide calls and reads the buffers back
     tdglide_ref.c    the model: what the pipeline makes of a case, pixel by pixel
     tdglide_texel.c  texture formats: the test textures, their encoding and the expansion of texels
     tdglide_lfb.c    linear frame buffer writes: the values written and their formats and lanes
     tdglide_suite.c  the suites
     tdglide_dos.c    DOS front end (Open Watcom, DOS/4GW, the board's glide2x.ovl) */
#ifndef TDGLIDE_H
#define TDGLIDE_H

#include <glide.h>

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned long  u32;
typedef signed long    s32;

/* The screen, 640x480, and the cell: the rectangle of it a case draws in and reads back. */
#define SCREEN_W 640
#define SCREEN_H 480
#define TDG_X 64
#define TDG_Y 64
#define TDG_W 64
#define TDG_H 64
#define TDG_PIXELS (TDG_W * TDG_H)

/* Colours are ARGB 8:8:8:8, 0xAARRGGBB. */
#define TDG_ARGB(a, r, g, b) (((u32) (a) << 24) | ((u32) (r) << 16) | ((u32) (g) << 8) | (u32) (b))
#define TDG_A(c)             ((int) (((c) >> 24) & 0xff))
#define TDG_R(c)             ((int) (((c) >> 16) & 0xff))
#define TDG_G(c)             ((int) (((c) >> 8) & 0xff))
#define TDG_B(c)             ((int) ((c) &0xff))

/* ---- the board ---- */

/* The Glide 2 a board runs. 3dfx numbered each chip's apart: 2.4x for Voodoo Graphics, 2.5x for Voodoo2, 2.6x for
   Banshee and Voodoo3. Where they drive the chip differently the model follows each. */
enum { TDG_GLIDE_SST1,
       TDG_GLIDE_CVG,
       TDG_GLIDE_H3 };

typedef struct tdg_board {
    char version[80]; /* grGlideGetVersion's */
    int  glide;       /* TDG_GLIDE_* */
    int type;     /* GR_SSTTYPE_* */
    int tmus;     /* texture units */
    int fb_mb;    /* frame buffer, MB */
    int tmu_mb[2];
    int fbi_rev;
    int tmu_rev[2];
    int sli;
} tdg_board;

/* ---- a case ---- */

/* grColorCombine, grAlphaCombine and grTexCombine operands. */
typedef struct tdg_combine {
    int func;   /* GR_COMBINE_FUNCTION_* */
    int factor; /* GR_COMBINE_FACTOR_* */
    int local;  /* GR_COMBINE_LOCAL_* (colour and alpha combine) */
    int other;  /* GR_COMBINE_OTHER_* (colour and alpha combine) */
    int invert;
} tdg_combine;

/* Test textures (tdglide_texel.c): what the texels hold. */
enum {
    TDG_TEX_SOLID,   /* one texel value everywhere */
    TDG_TEX_CHECKER, /* blocks of 2x2 texels, colours from a table, so a texel's neighbours often match */
    TDG_TEX_NOISE,   /* every texel its own value, for filtering and addressing */
    TDG_TEX_LEVELS,  /* each mip level one solid colour of its own */
    TDG_TEX_INDEX,   /* the low byte u + 16 v, so a 16x16 level holds every palette index once; the rest noise */
    TDG_TEX_PATTERNS
};

/* How a texture's levels reach texture memory (tdglide_glide.c); the texels the model samples are those memory
   holds after (tdglide_texmem.c). */
#define TDG_BAND_ROWS 3 /* the rows of a band of TDG_PLACE_BANDS */
enum {
    TDG_PLACE_MIPMAP,    /* grTexDownloadMipMap: the levels one after the other from grTexMinAddress */
    TDG_PLACE_BANDS,     /* grTexDownloadMipMapLevelPartial: each level in bands of rows, the last band first */
    TDG_PLACE_MULTIBASE, /* grTexMultibase: each base range at an address of its own, the ranges in reverse order */
    TDG_PLACE_TOP,       /* grTexDownloadMipMap: the levels one after the other up to grTexMaxAddress */
    TDG_PLACES
};

/* One texture unit's state. */
typedef struct tdg_tmu {
    int         on;        /* a texture is downloaded and sourced on this unit */
    int         format;    /* GR_TEXFMT_* */
    int         large_lod; /* GR_LOD_* */
    int         small_lod;
    int         aspect;    /* GR_ASPECT_* */
    int         pattern;   /* TDG_TEX_* */
    int         placement; /* TDG_PLACE_* */
    int         levels;    /* GR_MIPMAPLEVELMASK_*: the levels the unit holds, all, or the even or odd ones */
    u32         solid;     /* the texel of TDG_TEX_SOLID, in the format's own bits */
    int         min_filter, mag_filter;
    int         clamp_s, clamp_t;
    int         mipmap;    /* GR_MIPMAP_* */
    int         lod_blend; /* grTexMipMapMode's lodBlend */
    float       lod_bias;
    int         table;     /* GR_TEXTABLE_NCC0 or NCC1 for the YIQ formats */
    int         ncc_set;   /* which test NCC table to load (0, 1) */
    int         pal_from, pal_to; /* grTexDownloadTablePartial: these entries of test palette 1 over palette 0 */
    int         detail_bias, detail_scale; /* grTexDetailControl */
    float       detail_max;
    tdg_combine rgb, alpha; /* grTexCombine: function and factor, local is the texel, other the unit upstream */
} tdg_tmu;

typedef struct tdg_state {
    tdg_combine cc, ac;          /* grColorCombine, grAlphaCombine */
    u32         constant;        /* grConstantColorValue */
    int         itrgb_lighting;  /* grAlphaControlsITRGBLighting */
    int         blend_src, blend_dst, blend_asrc, blend_adst; /* grAlphaBlendFunction */
    int         alpha_func;      /* grAlphaTestFunction, GR_CMP_ALWAYS is off */
    int         alpha_ref;       /* grAlphaTestReferenceValue */
    int         chroma;          /* grChromakeyMode */
    u32         chroma_key;      /* grChromakeyValue */
    int         depth_mode;      /* grDepthBufferMode */
    int         depth_func;      /* grDepthBufferFunction */
    int         depth_mask;      /* grDepthMask: the auxiliary buffer's write mask, alpha planes or depth */
    int         depth_bias;      /* grDepthBiasLevel */
    int         rgb_mask;        /* grColorMask's colour flag */
    int         alpha_mask;      /* grColorMask's alpha flag: the alpha planes, with depth buffering off */
    int         fog_mode;        /* grFogMode */
    u32         fog_color;       /* grFogColorValue */
    int         fog_table;       /* which test fog table (tdglide_ref.c tdg_fog_table) */
    int         dither;          /* grDitherMode */
    int         origin;          /* grSstOrigin */
    int         buffer;          /* grRenderBuffer: the colour buffer drawn, written through the LFB and read */
    int         cull;            /* grCullMode */
    int         mip_dither_hint; /* grHints(GR_HINT_ALLOW_MIPMAP_DITHER): without it Glide drops the LOD dither */
    int         stw_hint;        /* grHints(GR_HINT_STWHINT): the units whose own W or S and T Glide sends */
    int         clip[4];         /* grClipWindow, cell relative x0, y0, x1, y1; x1 = 0 is the whole screen */
    tdg_tmu     tmu[2];
} tdg_state;

/* How a unit's texture coordinates at a vertex differ from the vertex's: W by a factor of 1 + w, S and T by these
   offsets. All zero, they are the vertex's. */
typedef struct tdg_unit_coords {
    float w, s, t;
} tdg_unit_coords;

/* Vertices are cell relative; colour 0-255, z the ooz 0-65535, s and t in Glide's 0-256 texture space. */
typedef struct tdg_vertex {
    float           x, y, z, r, g, b, a, oow, s, t;
    tdg_unit_coords unit[2]; /* each unit's own coordinates, which Glide takes as the STW hint says */
} tdg_vertex;

enum {
    TDG_PRIM_NONE,     /* nothing drawn: the scene alone */
    TDG_PRIM_TRIS,     /* triangles: vertices 0-2, 3-5, ... */
    TDG_PRIM_FAN,      /* grDrawPolygonVertexList */
    TDG_PRIM_PLANAR,   /* grDrawPlanarPolygonVertexList */
    TDG_PRIM_LINES,    /* grDrawLine, pairs */
    TDG_PRIM_POINTS,   /* grDrawPoint */
    TDG_PRIM_AA_TRIS,  /* grAADrawTriangle, edges antialiased */
    TDG_PRIM_CLEAR,    /* grBufferClear with the state's masks and clip */
    TDG_PRIM_LFB       /* a rectangle written through grLfbLock */
};

/* A linear frame buffer write: the cell's rectangle x0..x1, y0..y1 (x0 and x1 even), each pixel's colour and depth
   hashed from seed and laid out as the format and lanes say (SST-1 spec 5.20). */
typedef struct tdg_lfb {
    int format;        /* GR_LFBWRITEMODE_* */
    int lanes;         /* grLfbWriteColorFormat */
    int swizzle, swap; /* grLfbWriteColorSwizzle: bytes, 16-bit words */
    int pipeline;      /* through the pixel pipeline */
    int origin;        /* grLfbLock's */
    int wide;          /* 32-bit writes; a 16-bit format is otherwise written a pixel at a time */
    int alpha, depth;  /* grLfbConstantAlpha, grLfbConstantDepth */
    int x0, y0, x1, y1;
    u32 seed;
    int kinds;         /* distinct pixels, repeating along the diagonals; 0 for every pixel its own */
} tdg_lfb;

#define TDG_MAX_VERTICES 20

typedef struct tdg_prim {
    int        kind;      /* TDG_PRIM_* */
    int        n;
    tdg_vertex v[TDG_MAX_VERTICES];
    u32        clear_color; /* TDG_PRIM_CLEAR */
    int        clear_alpha;
    int        clear_depth;
    tdg_lfb    lfb;         /* TDG_PRIM_LFB */
} tdg_prim;

/* What the buffers hold under the cell before the primitive. */
enum {
    TDG_SCENE_PLAIN,   /* a clear */
    TDG_SCENE_STRIPES  /* LFB-written columns of colours, alphas and depths, so every blend and depth test sees
                          several destinations */
};

typedef struct tdg_scene {
    int kind;  /* TDG_SCENE_* */
    u32 color; /* the clear: colour, alpha (alpha planes) and depth */
    int alpha;
    int depth;
    int swaps; /* grBufferSwap(0)s after it is written, which bring its colour buffer round to the drawn one */
} tdg_scene;

/* How the cell is read back. */
enum {
    TDG_READ_REGION,     /* grLfbReadRegion */
    TDG_READ_LOCK16,     /* grLfbLock(READ_ONLY), a pixel to a 16-bit read */
    TDG_READ_LOCK32,     /* grLfbLock(READ_ONLY), two pixels to a 32-bit read */
    TDG_READ_LOCK_LOWER  /* grLfbLock(READ_ONLY) with the lower left origin: rows up from the screen's last */
};

/* What a case checks. */
#define TDG_CHECK_COLOR    0x01 /* the colour buffer, pixel by pixel */
#define TDG_CHECK_AUX      0x02 /* the depth or alpha buffer, pixel by pixel */
#define TDG_CHECK_COUNTERS 0x04 /* grSstPerfStats against the model's counts */
#define TDG_CHECK_MEAN     0x08 /* the colour buffer's mean over 4x4 blocks (dithering) */

typedef struct tdg_case {
    char      id[72];
    char      calls[160]; /* the Glide calls and values that make the case what it is, for the matrix */
    tdg_state st;
    tdg_scene sc;
    tdg_prim  pr;
    int       checks;     /* TDG_CHECK_* */
    int       read;       /* TDG_READ_* */
    int       tmus;       /* texture units the case needs */
} tdg_case;

/* ---- the buffers of the cell ---- */

typedef struct tdg_cell {
    u16 color[TDG_PIXELS]; /* RGB 5:6:5 */
    u16 aux[TDG_PIXELS];   /* depth, or alpha with the alpha planes on */
} tdg_cell;

/* Pixel counters, as grSstPerfStats. */
typedef struct tdg_counts {
    u32 in, chroma_fail, z_fail, a_fail, out;
} tdg_counts;

/* ---- the model (tdglide_ref.c) ---- */

/* Conventions the specifications leave open: the model runs once for each and the case is held to the closest. */
typedef struct tdg_conv {
    int sample_half;   /* parameters are sampled at the pixel centre (else its top-left corner) */
    int bilinear_half; /* bilinear filtering offsets coordinates by half a texel */
    int lod_round;     /* the nearest mip level is the LOD rounded (else its integer part) */
} tdg_conv;

#define TDG_CONVS 8
void tdg_conv_get(int index, tdg_conv *conv);

/* Per pixel: whether the model is sure of it, and how far the hardware may stray from the value because of
   rounding the specifications leave open (in units of the stored format's lowest bit). */
typedef struct tdg_expect {
    tdg_cell   cell;
    u8         sure[TDG_PIXELS];  /* the colour; 0 where the pixel sits on a primitive or texel edge */
    u8         slack[TDG_PIXELS]; /* the colour's slack */
    u8         aux_sure[TDG_PIXELS];
    u8         aux_slack[TDG_PIXELS];
    u8         drawn[TDG_PIXELS]; /* the case reaches the pixel: its primitive covers it, a fill or LFB write lands */
    u32        full[TDG_PIXELS];  /* the colour before it is cut to 5:6:5, for the dither check */
    tdg_counts counts;
    u32        counts_slack;      /* pixels whose counting the model is unsure of */
} tdg_expect;

void tdg_ref_run(const tdg_board *board, const tdg_case *c, const tdg_cell *before, const tdg_conv *conv,
                 tdg_expect *out);

/* The test fog tables. */
#define TDG_FOG_TABLES 3
void tdg_fog_table(int which, u8 table[64]);

/* The W iterator's depth (spec 5.19, the wfloat format) of 1/w. */
u16 tdg_wfloat(float oow);

/* A unit's texture coordinates as a program hands them to Glide in GrVertex's tmuvtx: S/W, T/W and W. */
typedef struct tdg_stw {
    float sow, tow, oow;
} tdg_stw;
tdg_stw tdg_tmuvtx(const tdg_vertex *v, int unit);

/* ---- textures (tdglide_texel.c) ---- */

int  tdg_lod_size(int lod);                                   /* GR_LOD_256 -> 256 */
void tdg_level_dims(int lod, int aspect, int *w, int *h);     /* a level's texels */
int  tdg_texel_bits(int format);                              /* 8 or 16 */
u32  tdg_texel(const tdg_tmu *tmu, int lod, int u, int v);    /* stored texel bits at (u, v) of level lod */
u32  tdg_expand(const tdg_tmu *tmu, u32 texel);               /* the texel as ARGB 8:8:8:8, spec 5.53 */
u32  tdg_level_bytes(const tdg_tmu *tmu, int lod);            /* one level's size, as Glide's data holds it */
u32  tdg_tex_bytes(const tdg_tmu *tmu);                       /* the mip map's size, all levels */
void tdg_tex_build(const tdg_tmu *tmu, u8 *data);             /* all levels, large to small, as Glide wants them */
int  tdg_range_top(int lod);                                  /* the largest level of grTexMultibase's range of lod */
void tdg_ncc(int set, GuNccTable *table);                     /* a test NCC table */
void tdg_palette(int set, GuTexPalette *palette);             /* a test palette */
u32  tdg_mix(u32 x);                                          /* the hash test values come from */

/* ---- texture memory (tdglide_texmem.c) ---- */

/* The bits of texel (x, y) of level lod as unit's memory holds them after the board's Glide downloads u, and 1, or 0
   where memory holds something the model does not know. */
int tdg_texmem_texel(const tdg_board *board, int unit, const tdg_tmu *u, int lod, int x, int y, u32 *bits);

/* ---- linear frame buffer writes (tdglide_lfb.c) ---- */

enum { TDG_LFB_COLOR = 1, TDG_LFB_ALPHA = 2, TDG_LFB_DEPTH = 4 };

int  tdg_lfb_carries(int format);                          /* what a format's pixel carries, TDG_LFB_* */
int  tdg_lfb_color_bits(int format);                       /* its colour's width, 16 or 32 (0 for none) */
int  tdg_lfb_pixel_bytes(int format);                      /* what a pixel takes in the locked buffer, 2 or 4 */
u32  tdg_lfb_color(const tdg_lfb *l, int x, int y);        /* the colour bits written at a pixel */
u16  tdg_lfb_depth(const tdg_lfb *l, int x, int y);        /* the depth written there (formats 12 to 15) */
u32  tdg_lfb_decode(const tdg_lfb *l, u32 color);          /* the colour as ARGB 8:8:8:8, by format and lanes */

/* ---- Glide (tdglide_glide.c) ---- */

int  tdg_glide_open(tdg_board *board);
void tdg_glide_close(void);
void tdg_glide_scene(const tdg_case *c);                        /* the base state, then the scene */
void tdg_glide_draw(const tdg_board *board, const tdg_case *c); /* the case's state, then its primitive */
void tdg_glide_read(const tdg_board *b, const tdg_case *c, tdg_cell *cell);                            /* the cell's colour and depth/alpha */
void tdg_glide_counts(tdg_counts *counts);                      /* the counters since tdg_glide_draw began */

/* ---- platform (tdglide_dos.c) ---- */

typedef struct tdg_file tdg_file;
tdg_file *plat_create(const char *path);
int                     plat_write(tdg_file *f, const void *data, u32 size); /* 1 when every byte reached the file */
void      plat_close(tdg_file *f);
void      plat_debug(const char *text); /* the emulator's debug port (E9h) and the screen */
u32       plat_ms(void);

/* ---- core (tdglide_core.c) ---- */

typedef struct tdg tdg;
typedef void (*tdg_emit)(tdg *t, const tdg_case *c);

typedef struct tdg_suite {
    const char *name;
    const char *what;
    void (*make)(tdg *t, tdg_emit emit, const tdg_case *base);
} tdg_suite;

extern const tdg_suite tdg_suites[];

void tdg_base_case(tdg_case *c);         /* every pipeline stage off, a flat quad over the cell */
void tdg_case_id(tdg_case *c, const char *fmt, ...);
void tdg_case_calls(tdg_case *c, const char *fmt, ...);
const tdg_board *tdg_board_of(const tdg *t);

int tdg_main(int argc, char **argv);

#endif
