/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64 3D engine and front-end scaler: their registers, the
 *          context they share, and the helpers both use
 *          (vid_ati_mach64_3d.c, vid_ati_mach64_scaler.c).
 *
 * Authors: Avastrap2, <https://github.com/Avastrap2>
 *          Ali Mosavian
 *
 *          Copyright 2026 Avastrap2.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_ATI_MACH64_3D_H
#define VIDEO_ATI_MACH64_3D_H

/* GUI registers, byte offsets in the register block. */
#define DST_BRES_LNTH  0x120 /* also LEAD_BRES_LNTH */
#define DST_Y_X_ALIAS  0x134
#define TRAIL_BRES_ERR 0x138
#define TRAIL_BRES_INC 0x13c
#define TRAIL_BRES_DEC 0x140
#define LEAD_BRES_LNTH 0x144
#define Z_OFF_PITCH    0x148
#define Z_CNTL         0x14c
#define TEX_0_OFF      0x1c0 /* TEX_0_OFF..TEX_10_OFF, the mip maps */
#define TEX_10_OFF     0x1e8
#define SCALE_Y_OFF    0x1c0 /* TEX_0_OFF */
#define SCALE_WIDTH    0x1dc /* TEX_7_OFF */
#define SCALE_HEIGHT   0x1e0 /* TEX_8_OFF */
#define SCALE_Y_PITCH  0x1ec
#define SCALE_X_INC    0x1f0
#define SCALE_Y_INC    0x1f4
#define SCALE_VACC     0x1f8
#define SCALE_3D_CNTL  0x1fc
#define FIFO_STAT      0x310
#define GUI_STAT       0x338
#define S_X_INC2       0x340
#define S_Y_INC2       0x344
#define S_XY_INC2      0x348
#define S_XINC_START   0x34c
#define S_Y_INC        0x350 /* also SCALE_Y_PITCH */
#define S_START        0x354
#define T_X_INC2       0x358
#define T_Y_INC2       0x35c
#define T_XY_INC2      0x360
#define T_XINC_START   0x364
#define T_Y_INC        0x368
#define T_START        0x36c
#define TEX_SIZE_PITCH 0x370
#define TEX_PALETTE    0x37c
#define RED_X_INC      0x3c0 /* also SCALE_X_INC */
#define RED_Y_INC      0x3c4
#define RED_START      0x3c8 /* also SCALE_HACC */
#define GREEN_X_INC    0x3cc /* also SCALE_Y_INC */
#define GREEN_Y_INC    0x3d0
#define GREEN_START    0x3d4
#define BLUE_X_INC     0x3d8 /* also SCALE_XUV_INC */
#define BLUE_Y_INC     0x3dc
#define BLUE_START     0x3e0 /* also SCALE_UV_HACC */
#define Z_X_INC        0x3e4
#define Z_Y_INC        0x3e8
#define Z_START        0x3ec
#define ALPHA_X_INC    0x3f0
#define ALPHA_Y_INC    0x3f4
#define ALPHA_START    0x3f8
#define SCALE_HACC     RED_START
#define SCALE_XUV_INC  BLUE_X_INC
#define SCALE_UV_HACC  BLUE_START

/* DST_BRES_LNTH */
#define DRAW_TRAP (1u << 15)
#define LINE_DIS  (1u << 31) /* DST_BRES_LNTH_LINE_DIS */

/* DST_CNTL, GT-B additions */
#define TRAIL_X_DIR     (1u << 13)
#define TRAP_FILL_DIR   (1u << 14)
#define TRAIL_BRES_SIGN (1u << 15)
#define BRES_SIGN_AUTO  (1u << 16)

/* Z_CNTL */
#define Z_EN         (1u << 0)
#define Z_TEST_SHIFT 4
#define Z_MASK       (1u << 8)

/* SCALE_3D_CNTL */
#define SCALE_PIX_EXPAND   (1u << 0)
#define SCALE_DITHER       (1u << 1)
#define DITHER_EN          (1u << 2)
#define DITHER_INIT        (1u << 3)
#define ROUND_EN           (1u << 4)
#define SCALE_3D_FCN_SHIFT 6
#define SCALE_PIX_REP      (1u << 8)
#define NEAREST_TEX_VIS    (1u << 9)
#define APPLE_YUV_MODE     (1u << 10)
#define ALPHA_FOG_SHIFT    11
#define COLOR_OVERRIDE     (1u << 13)
#define RED_DITHER_MAX     (1u << 14)
#define ALPHA_BLEND_SRC    16
#define ALPHA_BLEND_DST    19
#define TEX_LIGHT_FCN      22
#define MIP_MAP_DISABLE    (1u << 24)
#define BILINEAR_TEX_EN    (1u << 25)
#define TEX_BLEND_FCN      26
#define TEX_AMASK_AEN      (1u << 28)
#define TEX_AMASK_MODE     (1u << 29)
#define TEX_MAP_AEN        (1u << 30)
#define SRC_3D_SEL         (1u << 31)

/* SCALE_3D_FCN */
#define FCN_SCALE   1
#define FCN_TEXTURE 2
#define FCN_SHADE   3

/* ALPHA_FOG_EN */
#define ALPHA_FOG_BLEND 1
#define ALPHA_FOG_FOG   2

/* DP_PIX_WIDTH, the bank and nibble of a 4-bit texel, and the temperature of the YUV conversion (mach64_y2r()) */
#define CI4_RGB_INDEX_SHIFT 20
#define DP_CONVERSION_TEMP  (1u << 25)
#define CI4_RGB_LOW_NIBBLE  (1u << 26)
#define CI4_RGB_HIGH_NIBBLE (1u << 27)

/* The GT-B's horizontal scissors are 14 bits, as the 2D engine
   has them (vid_ati_mach64_2d.c): SC_RIGHT 1FFFh opens the scissor, where
   13 bits would make it -1 and clip every scaled or 3D pixel (Midway
   TouchMaster II's display server sets SC_LEFT_RIGHT to 1FFF3FFFh). */
#define SC_X_BITS 14

/* Block 0 registers of the Rage Pro (atiregs.h "GTPro"). */
#define RP_ALPHA_TST_CNTL         0x150
#define RP_SECONDARY_STW_EXP      0x158
#define RP_SECONDARY_T_START      0x17c
#define RP_BM_HOSTDATA            0x244
#define RP_BM_ADDR                0x248
#define RP_BM_GUI_TABLE_CMD       0x24c
#define RP_TEX_PALETTE_INDEX      0x340
#define RP_STW_EXP                0x344
#define RP_LOG_MAX_INC            0x348
#define RP_W_X_INC                0x358
#define RP_W_Y_INC                0x35c
#define RP_W_START                0x360
#define RP_TEX_CNTL               0x374
#define RP_SECONDARY_TEX_OFF      0x378
#define RP_SCALE_PITCH_BOTH       0x380
#define RP_SCALE_OFF_ACC          0x388
#define RP_SCALE_DST_Y_X          0x38c
#define XL_SCALE_DST_HEIGHT_WIDTH 0x390
#define RP_COMPOSITE_SHADOW_ID    0x398
#define RP_SPECULAR_FIRST         0x39c
#define RP_SPECULAR_LAST          0x3bc

#define RP_TEX_PALETTE_INDEX_MASK 0x3ffu

/* SETUP_CNTL */
#define RP_DONT_START_TRI   (1u << 0)
#define RP_DONT_START_ANY   (1u << 2)
#define RP_FLAT_SHADE_SHIFT 3

/* TEX_CNTL */
#define RP_LOD_BIAS_SHIFT        0
#define RP_COMP_FACTOR_SHIFT     4
#define RP_TEXTURE_COMPOSITE     (1u << 8)
#define RP_COMP_COMBINE_SHIFT    9
#define RP_COMP_BLEND_BILINEAR   (1u << 11)
#define RP_COMP_FILTER_BILIN     (1u << 12)
#define RP_COMP_ALPHA            (1u << 13)
#define RP_TEXTURE_TILING        (1u << 14)
#define RP_COMPOSITE_TEX_TILING  (1u << 15)
#define RP_TEXTURE_CLAMP_S       (1u << 17)
#define RP_TEXTURE_CLAMP_T       (1u << 18)
#define RP_TEX_ST_DIRECT         (1u << 19)
#define RP_TEX_SRC_AGP           (1u << 20)
#define RP_TEX_VQ                (1u << 21)
#define RP_TEX_CACHE_FLUSH       (1u << 23)
#define RP_TEX_CACHE_SIZE_SELECT (1u << 30)
#define RP_SEC_TEX_CLAMP_S       (1u << 24)
#define RP_SEC_TEX_CLAMP_T       (1u << 25)
#define RP_SECONDARY_STW         (1u << 31)

/* ALPHA_TST_CNTL */
#define RP_ALPHA_TEST_EN       (1u << 0)
#define RP_ALPHA_TEST_SHIFT    4
#define RP_ALPHA_DST_SHIFT     8
#define RP_ALPHA_MOD_MSB       (1u << 7)
#define RP_ALPHA_TST_SRC_ALPHA (1u << 12)
#define RP_IDCT_EN             (1u << 15) /* the Rage XL's */
#define RP_REF_ALPHA_SHIFT     16
#define RP_SPECULAR_LIGHT_EN   (1u << 31)

/* SCALE_3D_CNTL bits that differ from the GT-B's. */
#define RP_ALPHA_BLEND_SAT (1u << 13)

/* S/T trajectory registers that hold the hidden accumulator bits. */
#define TEX_HIDDEN_S_XINC  (1u << 0)
#define TEX_HIDDEN_S_YINC  (1u << 1)
#define TEX_HIDDEN_S_START (1u << 2)
#define TEX_HIDDEN_T_XINC  (1u << 3)
#define TEX_HIDDEN_T_YINC  (1u << 4)
#define TEX_HIDDEN_T_START (1u << 5)
#define TEX_HIDDEN_ALL     0x3f

typedef struct rgba_t {
    int r;
    int g;
    int b;
    int a;
} rgba_t;

/* X error diffusion: the scan line it is on and each component's error, which the spans gfx3d draws carry on. */
typedef gfx3d_dither_carry_t mach64_3d_dither_t;

#define MACH64_3D_ROWS 128 /* scan lines walked before they are drawn */

typedef struct mach64_rp_tri_t mach64_rp_tri_t;

struct mach64_3d_t {
    mach64_t *mach64;
    int       idct_render_intra;
    uint32_t  regs[256];                  /* the register block, as dwords */
    uint32_t  texture_palette[256];       /* CI8 texels, 0x00RRGGBB */
    uint8_t   texture_palette_ram[0x800]; /* Rage Pro texture cache palette image */
    uint32_t  texture_palette_index;

    /* The trailing edge is a live trajectory register, like DST_Y_X. */
    int trail_x;
    int trail_valid;

    /* TEX_HIDDEN_*: the S/T registers whose value is the live accumulator,
       wider than the register, until the guest writes them again. */
    uint8_t tex_hidden;

    /* X error diffusion of the current scan line. */
    mach64_3d_dither_t dither;

    /* The spans of the scan lines a trapezoid or a 3D line has walked and not yet drawn. */
    gfx3d_fixed_span_t spans[MACH64_3D_ROWS];

    /* The 3D Rage Pro's setup engine. Each vertex's S, T, W,
       SPEC_ARGB, Z, ARGB and X_Y as written, by any of their addresses, and
       its secondary S, T and W; SETUP_CNTL. */
    uint32_t vtx[3][7];
    uint32_t vtx_sec[3][3];
    uint32_t setup_cntl;
    uint32_t one_over_area;

    uint32_t palette_argb[256]; /* texture_palette, opaque, as a triangle drawn through it reads it */

    /* The scaler's blit; the texture palette as its pseudo-colour source reads it; the IDCT's residuals staged for it,
       and the grey an intra draw reconstructs around. */
    gfx3d_blit_t   scaler_op;
    uint32_t       scaler_palette[256];
    int16_t       *residual;
    size_t         residual_room;
    gfx3d_memory_t residual_mem;
    uint32_t       grey;
    gfx3d_memory_t grey_mem;
    uint32_t       codebook[1024]; /* the VQ codebook in texture_palette_ram, decoded by codebook_of */
    uint64_t       codebook_id;    /* counts the codebooks decoded */
    uint32_t       codebook_of;    /* what it was decoded by: 0 when texture_palette_ram has changed since */
};

static inline int
mach64_3d_sign_extend(uint32_t v, unsigned bits)
{
    uint32_t sign = 1u << (bits - 1);

    v &= (1u << bits) - 1;
    return (int) ((v ^ sign) - sign);
}

/*
 * The trajectory and interpolator registers use only some of their 32 bits
 * (VT/RAGE RRG chapter 6). Values are kept in the raw accumulator scale the
 * engine uses, with the reserved bits dropped and the sign taken from the
 * field's top bit.
 */
static inline int32_t
mach64_3d_signed_field_decode(uint32_t raw, unsigned lsb, unsigned width)
{
    uint32_t mask  = (UINT32_C(1) << width) - 1;
    uint32_t sign  = UINT32_C(1) << (width - 1);
    uint32_t field = (raw >> lsb) & mask;
    int32_t  value = (int32_t) ((field ^ sign) - sign);

    return (int32_t) ((int64_t) value * (INT64_C(1) << lsb));
}

/* Color and alpha: S.8.12 in bits 24:4, so 16 fraction bits as stored. */
static inline int32_t
mach64_3d_s8_12_decode(uint32_t raw)
{
    return mach64_3d_signed_field_decode(raw, 4, 21);
}

/*
 * The video memory accesses of the engine, little endian and wrapping
 * like the frame buffer, marking each changed page once per pixel.
 */
static inline uint8_t
mach64_3d_vram_read8(mach64_t *mach64, uint32_t addr)
{
    return mach64->svga.vram[addr & mach64->vram_mask];
}

/* DP_DST_PIX_WIDTH is the frame buffer's pixel type, DP_SCALE_PIX_WIDTH
   that of the texture or scaler source. */
static inline int
mach64_3d_dst_format(const mach64_t *mach64)
{
    return mach64->dp_pix_width & 15;
}

static inline int
mach64_3d_src_format(const mach64_t *mach64)
{
    return (mach64->dp_pix_width >> 28) & 15;
}

/*
 * Texture palette. CI4 texels use the CI8 path: DP_PIX_WIDTH 23:20 picks a
 * bank of 16 entries, and bit 26 or 27 whether a byte gives its low or high
 * nibble. With neither, or the undocumented both, the byte is a CI8 index.
 */
static inline uint8_t
mach64_3d_texture_palette_texel_index(uint32_t dp_pix_width, uint8_t texel)
{
    uint32_t ci4  = dp_pix_width & (CI4_RGB_LOW_NIBBLE | CI4_RGB_HIGH_NIBBLE);
    uint8_t  bank = (dp_pix_width >> CI4_RGB_INDEX_SHIFT) & 0x0f;

    if ((ci4 != CI4_RGB_LOW_NIBBLE) && (ci4 != CI4_RGB_HIGH_NIBBLE))
        return texel;
    return (bank << 4) | ((ci4 == CI4_RGB_HIGH_NIBBLE) ? (texel >> 4) : (texel & 0x0f));
}

/* TEX_BLEND_FCN 3 with alpha blending takes alpha from the mip map
   distance, for ATI's two-pass trilinear filter. */
static inline int
mach64_3d_uses_lod_alpha(unsigned alpha_fog, unsigned tex_blend_fcn)
{
    return ((alpha_fog & 3) == ALPHA_FOG_BLEND) && ((tex_blend_fcn & 3) == 3);
}

/* A write that completes its register, the last byte of a byte or word
   write or a dword one. */
static inline int
mach64_3d_write_complete(uint32_t addr, uint32_t type)
{
    if (type == FIFO_WRITE_DWORD)
        return (addr & 3) == 0;
    if (type == FIFO_WRITE_WORD)
        return (addr & 3) == 2;
    return (addr & 3) == 3;
}

static inline uint32_t
mach64_3d_merge_write(uint32_t old, uint32_t addr, uint32_t val, uint32_t type)
{
    int n = (type == FIFO_WRITE_DWORD) ? 4 : ((type == FIFO_WRITE_WORD) ? 2 : 1);

    for (int i = 0; i < n; i++) {
        unsigned shift = ((addr + i) & 3) * 8;

        old = (old & ~(0xffu << shift)) | (((val >> (i * 8)) & 0xff) << shift);
    }
    return old;
}

/* vid_ati_mach64_3d.c: a pixel type as gfx3d holds it, ALPHA_BLEND_SRC and _DST's factors, a combine passing a source
   through, the reduction to the destination and whether the chip diffuses, a byte into the Rage Pro's texture
   cache */
gfx3d_format_t  mach64_3d_gfx3d_format(int format);
int             mach64_3d_gfx3d_factor(int code, int source, int saturate);
gfx3d_combine_t mach64_3d_gfx3d_pass(gfx3d_source_t source);
void            mach64_3d_reduce(int pro, int diffuses, uint32_t cntl, int format, gfx3d_reduce_t *rd);
int             mach64_3d_diffuses(const mach64_t *mach64);
void            mach64_3d_texture_palette_cache_byte(mach64_3d_t *ctx, uint32_t addr, uint8_t value);

/* vid_ati_mach64_scaler.c: the front-end scaler, which draws through gfx3d's blitter */
void mach64_scaler_init(mach64_3d_t *ctx);
void mach64_scaler_close(mach64_3d_t *ctx);
void mach64_scaler_submit(mach64_3d_t *ctx);
void mach64_scaler_draw(mach64_3d_t *ctx);
int  mach64_scaler_start(uint32_t addr, uint32_t val, uint32_t type);
void mach64_scaler_write_dst(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type);

#endif
