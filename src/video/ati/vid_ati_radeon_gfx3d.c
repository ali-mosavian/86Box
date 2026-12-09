/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the pixel pipe and the render backend
 *          on gfx3d. The registers are translated into a gfx3d_state_t at
 *          each draw packet, and the setup engine's primitives
 *          (vid_ati_radeon_3d.c) draw through the lane the 2D engine
 *          draws through (vid_ati_radeon_2d.c).
 *
 *          Colour: RB3D_COLOROFFSET and RB3D_COLORPITCH (pixels [12:3],
 *          macro tiled [16], micro tiled [17]) in video memory, laid out
 *          as every block lays a colour surface (radeon_tile_buffer);
 *          COLOR_FORMAT 3 ARGB1555, 4 RGB565, 6 ARGB8888, 7 RGB332,
 *          8 Y8, 9 RGB8 (the colour's red byte, the X server's A8
 *          pictures), 15 ARGB4444. RB3D_PLANEMASK masks the colour
 *          writes with RB3D_CNTL's PLANE_MASK. A buffer outside video
 *          memory or of another format draws nothing. COLORPITCH's
 *          COLOR_ENDIAN [19:18] swaps the buffer's bytes as the chip's
 *          endian converters swap a dword's (endian_swap).
 *
 *          Depth: RB3D_DEPTHOFFSET and RB3D_DEPTHPITCH (pixels [12:3]),
 *          in the depth tiles on the R100, which always tiles its depth
 *          [6][9] (vid_ati_radeon_surface.c); on the RV100 in the colour
 *          tilings DEPTHPITCH's bits 16 and 17 give, as COLORPITCH's do
 *          the colour's, in rows without them [15]. DEPTH_FORMAT 0 is
 *          16 bits, 2 24
 *          bits under 8 of stencil, 4 32 bits; 3 and 5 the 24 and 32
 *          bits of Z as a float (gfx3d's float Z, its layout inferred);
 *          7, 9 and 11 the same of the W buffer's float of W (gfx3d's W
 *          float), W divided by SE_W0_RANGE under SE_COORD_FMT's
 *          W0_NORMALIZE, as ATI's drivers set them for Direct3D's
 *          D3DZB_USEW [5]. RB3D_CNTL's Z_ENABLE tests and
 *          ZSTENCILCNTL's Z_WRITE_ENABLE writes. DEPTHPITCH's
 *          DEPTH_ENDIAN [19:18] swaps the buffer's bytes as COLOR_ENDIAN
 *          swaps the colour's.
 *
 *          RB3D_ZPASS_DATA counts the pixels that pass the depth and
 *          stencil tests, from a write that sets the count; a write to
 *          RB3D_ZPASS_ADDR stores it to that address (gfx3d's count of
 *          fragments passed; radeon_gfx3d_zpass).
 *
 *          Textures: a TXOFFSET in MC_FB_LOCATION's window is read in
 *          place; one elsewhere, in the AGP aperture or behind the PCI
 *          GART, is copied in through the memory controller at each draw
 *          packet that samples it (vid_ati_stage.c), its whole chain.
 *          Either is read through the swap TXFORMAT's and TXOFFSET's
 *          ENDIAN give its bytes (texel_swap), and PP_TEX_SIZE's
 *          SIGNED_RGB and SIGNED_ALPHA take its channels as two's
 *          complement (signed_channels).
 *          A cube map (CUBIC_MAP_ENABLE) is gfx3d's, its six faces'
 *          chains read as one span, its unit's S, T and Q the direction
 *          it looks along, its faces of TXFORMAT's, CUBIC_FACES' and F5's
 *          sizes, each laid out at its own size in TXOFFSET's tiles
 *          (face_spans).
 *
 *          The rasterizer draws inside RE_WIDTH_HEIGHT, its bottom-right
 *          corner inclusive, and from RE_TOP_LEFT while PP_CNTL's
 *          SCISSOR_ENABLE [1] is set, else from 0, 0. Catalyst clears the
 *          bit with a small draw's corner left in RE_TOP_LEFT and draws
 *          the scene after it (3DMark2000); the DDX leaves the bit clear
 *          so as not to write RE_TOP_LEFT, the scissor still on [3];
 *          Mesa sets it in every PP_CNTL. It draws inside each auxiliary
 *          scissor AUX_SCISSOR_CNTL enables
 *          (SCISSOR_ENABLE_n [28 + n]), or outside it when EXCLUSIVE_n
 *          [24 + n] is set, its corners inclusive (Catalyst sets
 *          SCISSOR_BR_0 to 17F01FFh for 512x384).
 *
 *          The blend stages are gfx3d's combine units or register
 *          combiners (vid_ati_radeon_combine.c), which may reorder the
 *          textures. PP_CNTL's FOG blends towards PP_FOG_COLOR by the
 *          specular or diffuse alpha, or under FOG_TABLE by the fog
 *          table at the pixel's depth, Z or the W buffer's W over
 *          SE_W0_RANGE. Each texture unit is a gfx3d texture, its
 *          CLAMP codes gfx3d's wraps, its anisotropic MIN_FILTER codes
 *          gfx3d's footprint anisotropy, but under PP_CNTL's PLANAR_YUV
 *          [20] units 1 and 2 give unit 0 its U and V (the X server's
 *          planar video [2]), one gfx3d planar YUV texture, and under
 *          its BUMP_MAP_ENABLE [26] unit 2 is gfx3d's bump map, its
 *          du/dv texels moving the coordinates of the unit BUMPED_MAP
 *          names by PP_ROT_MATRIX (ATI's XP driver, traces), an L6V5U5
 *          map's luminance under PP_LUM_MATRIX taking the colour that
 *          unit samples (luminance).
 *
 *          PP_CNTL's STIPPLE_ENABLE [0] keeps the pixels the stipple
 *          RAM's pattern sets (vid_ati_radeon_3d.c), RE_MISC's offsets
 *          and bit order folded into gfx3d's pattern [4].
 *
 *          RB3D_CNTL's ROP_ENABLE [6] runs RB3D_ROPCNTL's ROP [11:8] on
 *          the colour as stored and the destination, bit (s << 1 | d)
 *          the result of source bit s and destination bit d: ATI's
 *          OpenGL driver writes glLogicOp's sixteen so, GL_COPY 12 and
 *          GL_XOR 6 [4], and its Direct3D driver D3DRS_ROP2's, but for
 *          R2_COPYPEN, which turns the bit off [5].
 *
 *          PP_CNTL's PATTERN_ENABLE [2] stipples lines by
 *          RE_LINE_PATTERN's 16 bits, pointer p reading bit p, or bit
 *          15 - p in big order [28], each held for its repeat count
 *          [23:16] of pixels, 0 for 256. A line starts at RE_LINE_STATE's
 *          pointer [3:0] and count [15:8], or under AUTO_RESET [29] at
 *          the start pointer [27:24], and leaves its place there. Count n
 *          is the pointer's n-th pixel (inferred: ATI's OpenGL driver and
 *          Mesa reset it to 1, and GL holds the first bit for the whole
 *          repeat). ATI's OpenGL driver sets AUTO_RESET for GL_LINES and
 *          clears it for strips and loops, writing RE_LINE_STATE's
 *          pointer 0 and count 1 before each [4]; its Direct3D driver
 *          writes D3DRS_LINEPATTERN's pattern and repeat under the
 *          AUTO_RESET and start 0 its init sets, so every Direct3D line
 *          starts the pattern again [5].
 *
 *          PP_CNTL's ANTI_ALIAS [25:24], 1 lines, 2 polygons, 3 both
 *          [1], is gfx3d's smoothing of those primitives: each pixel's
 *          alpha weighed by the share of its samples the primitive
 *          holds, before the alpha test and the blend the application
 *          sets, as OpenGL applies a smoothed primitive's coverage. Mesa
 *          sets the codes for GL_LINE_SMOOTH and GL_POLYGON_SMOOTH [6],
 *          ATI's OpenGL driver too [4]; ATI's Direct3D driver never
 *          does, D3DRS_EDGEANTIALIAS ignored and D3DRS_ANTIALIAS drawn
 *          through supersampled surfaces [5]. No code smooths points;
 *          the chip's samples are not known (gfx3d's 4x4 grid).
 *
 *          SE_ZBIAS_FACTOR, while SE_CNTL's ZBIAS_ENABLE_TRI is set, is
 *          gfx3d's slope-scaled depth bias: each triangle's depth moves by
 *          the factor times its steeper depth slope a pixel, Mesa writing
 *          glPolygonOffset's factor there as it is [6] (the larger slope
 *          modelled on GL's and Direct3D's offsets). The setup engine
 *          adds SE_ZBIAS_CONSTANT itself (vid_ati_radeon_3d.c).
 *
 *          RB3D_BLENDCNTL takes its factors as GL's (32 to 42) or as
 *          Direct3D's D3DBLEND values (1 to 13): Catalyst's Direct3D
 *          driver writes 01020000h (ONE, ZERO), 06050000h (SRCALPHA,
 *          INVSRCALPHA), 02020000h and 01090000h, its OpenGL driver
 *          27260000h, 21240000h and others (traces).
 *
 *          Relevant literature:
 *
 *          [1] Mesa, src/mesa/drivers/dri/radeon/server/radeon_reg.h
 *              (PP_CNTL to RB3D_ZSTENCILCNTL and the texture units) and
 *              radeon_texstate.c (the blend stages' functions).
 *
 *          [2] xf86-video-ati 6.13.1, src/radeon_textured_videofuncs.c
 *              (the R100 textured video: the 4:2:2 formats, and the
 *              planar ones through three units under PLANAR_YUV).
 *
 *          [3] xf86-video-ati, commit 9243791322 "r200: fixup scissors
 *              for DDX" (Dave Airlie, 2009): SCISSOR_ENABLE off "save[s]
 *              us emitting R200_RE_TOP_LEFT".
 *
 *          [4] atioglxx.dll of ATI's XP driver 6.13.3276, decompiled:
 *              its state emit (RE_MISC at 1CC4h, the stipple rows,
 *              glLogicOp, glLineStipple; GL_LINE_SMOOTH, under its
 *              enableAALines option, on by default, and GL_POLYGON_SMOOTH
 *              into ANTI_ALIAS) and glBitmap through the stipple.
 *
 *          [5] ati3d1ag.dll of ATI's XP driver 6.13.3276, decompiled:
 *              InitATISurfInfo (the bump surfaces' formats 20 to 22),
 *              Rad1SetRenderStateToHw (PP_LUM_MATRIX, and blend stage 0
 *              for a luminance map), SetCubeMapSize0,
 *              UpdateTextureContext, SetChromaKey and
 *              InitHWRegistersToD3DRenderStates (the colour key, the
 *              line pattern's top byte, BORDER_MODE on every
 *              TXFILTER); InitD3DDevice and SetTexFilter0-2
 *              (D3DTEXTUREADDRESS WRAP, MIRROR, CLAMP, BORDER and
 *              MIRRORONCE as CLAMP codes 0, 1, 2, 6 and 3;
 *              D3DTSS_MAXANISOTROPY into MAX_ANISO); Rend2Reg_ANISOTROPY
 *              and MinFilterOverride (MIN_FILTER 11 for an anisotropic
 *              filter of linear mips, 7 at 1:1);
 *              Rend2Reg_ROP2; Rend2Reg_FOGTABLEMODE, SetupFogTable and
 *              Rad1SetRenderStateToHw (table fog, by W under the W
 *              buffer); Rend2Reg_LINEPATTERN; Rend2Reg_ZENABLE and
 *              ComputeWBufferDepth (the W buffer's formats, range and
 *              clear values, which its and Windows 98 4.13.7189's
 *              traces of WDEPTH.EXE show alike); SetWrapModeByCoordSet
 *              and SetTexFilter_WrapUVW0-2 (D3DRS_WRAPn's U and V into
 *              TXFILTER's WRAPEN_S [22] and WRAPEN_T [26]);
 *              Rend2Reg_ANTIALIAS (EnableAARendering's supersampled
 *              surfaces) and Rend2Reg_EDGEANTIALIAS (an empty handler).
 *
 *          [6] Mesa, src/mesa/drivers/dri/radeon/radeon_state.c
 *              (radeonStencilOpSeparate: "radeon 7200 have stencil bug";
 *              radeonPolygonOffset: SE_ZBIAS_FACTOR glPolygonOffset's
 *              factor, SE_ZBIAS_CONSTANT its units over the depth's range;
 *              radeonEnable: GL_LINE_SMOOTH and GL_POLYGON_SMOOTH into
 *              PP_CNTL's ANTI_ALIAS, GL_POINT_SMOOTH nowhere)
 *              and radeon_screen.c (RADEON_CHIPSET_BROKEN_STENCIL, and
 *              RADEON_CHIPSET_DEPTH_ALWAYS_TILED on the R100, not the
 *              RV100), radeon_fbo.c (get_depth_z32, get_depth_z16).
 *
 *          [7] Mesa, src/mesa/drivers/dri/radeon/radeon_state_init.c
 *              (PP_FOG_COLOR FOG_VERTEX | FOG_USE_DEPTH, "this bit
 *              unused for vertex fog") and radeon_swtcl.c (the fog
 *              factor in PKSPEC's alpha).
 *
 *          [8] Mesa, src/mesa/drivers/dri/radeon/radeon_tex.c
 *              (radeonSetTexWrap: the GL wraps' CLAMP codes and
 *              BORDER_MODE_D3D; radeonSetTexFilter: MIN_FILTER 8-11
 *              above MAX_ANISO 1:1, the plain codes on cube maps).
 *
 *          [9] xf86-video-ati 6.9.0, src/radeon_driver.c
 *              RADEONChangeSurfaces: no depth surface on the RV100, "rv100
 *              and probably the derivative igps don't have depth tiling
 *              on all the time?".
 *
 *          [10] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000, p. 2-113
 *              (DP_DST_ENDIAN: the codes "for all the endian
 *              converters", 1 a 16-bit swap, 2 a 32-bit swap, 3 a
 *              half-dword swap).
 *
 *          [11] Mesa, src/mesa/drivers/dri/radeon/radeon_queryobj.c,
 *              radeon_state_init.c and radeon_context.c
 *              (r100_emit_query_finish): an occlusion query writes 0 to
 *              RB3D_ZPASS_DATA before its draws, again after each
 *              command buffer flushed, and the address of the query's
 *              next dword to RB3D_ZPASS_ADDR at each flush and at its
 *              end, then adds up the dwords stored.
 *
 *          [12] AMD, "Radeon R3xx 3D Register Reference Guide", 2008,
 *              p. 97: ZB_ZPASS_DATA, "the number of passed Z components
 *              since the last write to this location. Writing this
 *              location resets the count to the value written", and
 *              ZB_ZPASS_ADDR [31:2], whose write stores it there: the
 *              R100's registers' successors.
 *
 *          [13] ati3d1ag.dll of ATI's Windows 98 driver 4.13.7189,
 *              decompiled: its bump surfaces' formats and its state
 *              emit, PP_LUM_MATRIX and blend stage 0 for a luminance
 *              map, as XP's [5].
 *
 *          [14] Linux 6.12, drivers/gpu/drm/radeon/r100.c,
 *              r100_packet0_check: PP_TXOFFSET_n's MACRO_TILE and
 *              MICRO_TILE_X2 [4:2] set from the buffer's tiling flags,
 *              PP_CUBIC_OFFSET_Tn_0-4 relocated as written.
 *
 *          [15] ATI Radeon XP display driver 6.13.3276, atioglxx.dll,
 *              decompiled: its depth buffer state, which sets
 *              RB3D_DEPTHPITCH's bits 16 and 17 from the buffer's macro
 *              and micro tiling on the RV100's device IDs alone, and its
 *              depth address function, which sends the RV100's to the
 *              colour buffer's. Named as a source only. Catalyst 6.2
 *              (Quake III, 30200h) and 6.11 (OpenGL, 30100h) set both
 *              bits on the 7000 (traces).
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
#include "vid_ati_radeon_3d.h"

/* The compare functions of the Z, stencil and alpha tests [1]. */
static const gfx3d_compare_t compares[8] = {
    GFX3D_CMP_NEVER, GFX3D_CMP_LESS, GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_EQUAL,
    GFX3D_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER, GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_ALWAYS
};

/* The stencil ops [1]; a chip's with the stencil bug: DEC and INC_WRAP
   do DEC_WRAP, DEC_WRAP and INVERT do INVERT, as Mesa says of the R100
   [6]. */
static const gfx3d_stencil_op_t stencil_ops[2][8] = {
    { GFX3D_STENCIL_KEEP, GFX3D_STENCIL_ZERO, GFX3D_STENCIL_REPLACE, GFX3D_STENCIL_INCR_SAT,
     GFX3D_STENCIL_DECR_SAT,  GFX3D_STENCIL_INVERT, GFX3D_STENCIL_INCR_WRAP, GFX3D_STENCIL_DECR_WRAP },
    { GFX3D_STENCIL_KEEP, GFX3D_STENCIL_ZERO, GFX3D_STENCIL_REPLACE, GFX3D_STENCIL_INCR_SAT,
     GFX3D_STENCIL_DECR_WRAP, GFX3D_STENCIL_INVERT, GFX3D_STENCIL_DECR_WRAP, GFX3D_STENCIL_INVERT    }
};

static uint32_t
reg(const radeon_t *dev, uint32_t off)
{
    return ati_regs_stored(&dev->regs, off);
}

/* The gfx3d format of a colour buffer's COLOR_FORMAT; 0 for one it does
   not have. RGB8 (9) keeps one byte of the colour, not of the alpha:
   the X server's A8 pictures are drawn in it with their alpha routed
   into the colour ("If the destination is a8, we have to route the
   alpha to red", xf86-video-ati radeon_exa_render.c,
   R100PrepareComposite: COLOR_ARG_A_T0_ALPHA), and a blend by the
   destination's alpha into it misrenders on the chip, so the DDX falls
   back ("Can't dst alpha blend A8"; ChangeLog 2008-11-27, "r100/r200:
   EXA misrenders dst == a8 + dst alpha use"). Mesa blits its A8, L8 and
   I8 in it by the texel's colour (radeon_blit.c, emit_cb_setup and
   emit_tx_setup). Every driver writes one value to red, green and blue;
   the byte is the red, as the DDX's comment names it, and the alpha a
   blend reads of it is the FFh of the formats without one (modelled).
   No driver draws 2 (CI8), 11 and 12 (4:2:2) or 14 (aYUV444). */
static int
color_format(unsigned f, gfx3d_format_t *out)
{
    switch (f) {
        case 3:
            *out = GFX3D_FMT_ARGB1555;
            return 1;
        case 4:
            *out = GFX3D_FMT_RGB565;
            return 1;
        case 6:
            *out = GFX3D_FMT_ARGB8888;
            return 1;
        case 7:
            *out = GFX3D_FMT_RGB332;
            return 1;
        case 8:
            *out = GFX3D_FMT_Y8;
            return 1;
        case 9:
            *out = GFX3D_FMT_R8;
            return 1;
        case 15:
            *out = GFX3D_FMT_ARGB4444;
            return 1;
        default:
            return 0;
    }
}

/* The tiling COLORPITCH's bits 16 and 17 give, and DEPTHPITCH's on the
   RV100 [15]. */
static radeon_tiling_t
pitch_tiling(uint32_t pitch)
{
    if (pitch & COLOR_MACRO)
        return (pitch & COLOR_MICRO) ? RADEON_TILE_MACRO_MICRO : RADEON_TILE_MACRO;
    return (pitch & COLOR_MICRO) ? RADEON_TILE_MICRO : RADEON_TILE_LINEAR;
}

/* A blend factor in GL's encoding or in Direct3D's; both are the
   other's partner where Direct3D's BOTHSRCALPHA and BOTHINVSRCALPHA name
   the pair. */
static gfx3d_blend_t
blend_factor(unsigned f, int *both)
{
    static const gfx3d_blend_t gl[11] = {
        GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
        GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA,
        GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA, GFX3D_BLEND_SRC_ALPHA_SATURATE
    };
    static const gfx3d_blend_t d3d[11] = {
        GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
        GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA,
        GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA_SATURATE
    };

    *both = 0;
    if ((f >= 32) && (f <= 42))
        return gl[f - 32];
    if ((f >= 1) && (f <= 11))
        return d3d[f - 1];
    if ((f == 12) || (f == 13)) {
        *both = (int) f;
        return (f == 12) ? GFX3D_BLEND_SRC_ALPHA : GFX3D_BLEND_INV_SRC_ALPHA;
    }
    return GFX3D_BLEND_ZERO;
}

static void
blending(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t b = reg(dev, R3D_RB3D_BLENDCNTL);
    int            src_both;
    int            dst_both;

    st->blend     = !!(reg(dev, R3D_RB3D_CNTL) & RB3D_ALPHA_BLEND);
    st->blend_src = blend_factor((b >> 16) & 0x3f, &src_both);
    st->blend_dst = blend_factor((b >> 24) & 0x3f, &dst_both);
    if (src_both)
        st->blend_dst = (src_both == 12) ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_SRC_ALPHA;
    st->blend_op = (((b >> 12) & 3) >= 2) ? GFX3D_BLEND_OP_SUBTRACT : GFX3D_BLEND_OP_ADD;
}

/* RB3D_ZSTENCILCNTL's DEPTH_FORMAT: the depth's bits, its word's bytes,
   its stencil byte's place (0: none), where it comes from: Z, Z as a
   float (3, 5), or the W buffer's float of W (7, 9, 11; ATI's drivers
   under Direct3D's D3DZB_USEW), and what indexes the fog table
   (fog_table): the same depth, W over SE_W0_RANGE as to_gfx3d gives it.
   No driver writes the float Z formats, and nothing gives their layout
   but Mesa's names, 24BIT_FLOAT_Z and 32BIT_FLOAT_Z [1]: gfx3d's float
   depth of the IEEE single, its top 24 bits under the stencil byte in
   format 3, as the W buffer's floats store W (inferred). The codes not
   named are 16-bit Z. */
typedef struct depth_format_t {
    uint8_t              bits;
    uint8_t              bytes;
    uint8_t              stencil_shift;
    gfx3d_depth_source_t source;
    gfx3d_fog_table_t    fog;
} depth_format_t;

static const depth_format_t depth_formats[16] = {
    [0]  = { 16, 2, 0,  GFX3D_DEPTH_Z,       GFX3D_FOG_TABLE_DEPTH  },
    [2]  = { 24, 4, 24, GFX3D_DEPTH_Z,       GFX3D_FOG_TABLE_DEPTH  },
    [3]  = { 24, 4, 24, GFX3D_DEPTH_Z_FLOAT, GFX3D_FOG_TABLE_DEPTH  },
    [4]  = { 32, 4, 0,  GFX3D_DEPTH_Z,       GFX3D_FOG_TABLE_DEPTH  },
    [5]  = { 32, 4, 0,  GFX3D_DEPTH_Z_FLOAT, GFX3D_FOG_TABLE_DEPTH  },
    [7]  = { 16, 2, 0,  GFX3D_DEPTH_W_FLOAT, GFX3D_FOG_TABLE_W_UNIT },
    [9]  = { 24, 4, 24, GFX3D_DEPTH_W_FLOAT, GFX3D_FOG_TABLE_W_UNIT },
    [11] = { 32, 4, 0,  GFX3D_DEPTH_W_FLOAT, GFX3D_FOG_TABLE_W_UNIT },
};

static const depth_format_t *
depth_format(const radeon_t *dev)
{
    const depth_format_t *f = &depth_formats[reg(dev, R3D_RB3D_ZSTENCILCNTL) & ZS_FORMAT_MASK];

    return f->bits ? f : &depth_formats[0];
}

/* The swap of a buffer's bytes, gfx3d's byte_xor, by COLORPITCH's
   COLOR_ENDIAN or DEPTHPITCH's DEPTH_ENDIAN [19:18] in pitch: Mesa names
   0 none, 1 a word swap and 2 a dword swap [1], the 16-bit and 32-bit
   swaps of the chip's other endian converters [10]; 3, unnamed, is
   taken as their half-dword swap (inferred). No driver swaps a buffer:
   Mesa and the X server leave the field 0. */
static uint32_t
endian_swap(uint32_t pitch)
{
    return radeon_mc_swap_xor(pitch >> PITCH_ENDIAN_SHIFT);
}

/* The depth buffer at off of bytes a pixel: in the depth tiles on a
   chip that always tiles its depth [6][9], else as DEPTHPITCH tiles it
   [15]; its bytes swapped by DEPTH_ENDIAN, for the Z-mask's clears too. */
static void
depth_buffer(const radeon_t *dev, gfx3d_buffer_t *b, uint32_t off, unsigned bytes)
{
    const uint32_t        pitch  = reg(dev, R3D_RB3D_DEPTHPITCH);
    const radeon_tiling_t tiling = dev->chip->depth_tiled ? ((bytes == 4) ? RADEON_TILE_DEPTH32 : RADEON_TILE_DEPTH16)
                                                          : pitch_tiling(pitch);

    radeon_tile_buffer(b, tiling, off, (pitch & PITCH_PIXELS) * bytes, bytes);
    b->byte_xor = endian_swap(pitch);
}

/* The buffers, or 0 when the colour buffer is one the pipe cannot draw. */
static int
buffers(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t cntl   = reg(dev, R3D_RB3D_CNTL);
    const uint32_t cpitch = reg(dev, R3D_RB3D_COLORPITCH);
    const uint32_t        zs     = reg(dev, R3D_RB3D_ZSTENCILCNTL);
    const depth_format_t *zf     = depth_format(dev);
    uint32_t              off;

    if (!color_format((cntl >> RB3D_FORMAT_SHIFT) & 0xf, &st->color_format)
        || !radeon_mc_vram(dev, reg(dev, R3D_RB3D_COLOROFFSET) & ~0xfu, &off))
        return 0;
    radeon_tile_buffer(&st->color_buffer, pitch_tiling(cpitch), off,
                       (cpitch & PITCH_PIXELS) * gfx3d_bytes_per_pixel(st->color_format),
                       gfx3d_bytes_per_pixel(st->color_format));
    st->color_buffer.byte_xor = endian_swap(cpitch);
    if (cntl & RB3D_PLANE_MASK)
        st->color_write_mask = reg(dev, R3D_RB3D_PLANEMASK);

    st->depth_test = !!(cntl & RB3D_Z);
    if (!st->depth_test && !(cntl & RB3D_STENCIL))
        return 1;
    st->depth_bits    = zf->bits;
    st->stencil_shift = zf->stencil_shift;
    st->depth_source  = zf->source;
    if (!radeon_mc_vram(dev, reg(dev, R3D_RB3D_DEPTHOFFSET) & ~0xfu, &off)) {
        st->depth_test = 0;
        return 1;
    }
    depth_buffer(dev, &st->depth_buffer, off, zf->bytes);
    st->depth_func  = compares[(zs >> ZS_Z_TEST_SHIFT) & 7];
    st->depth_write = st->depth_test && (zs & ZS_Z_WRITE);
    if ((cntl & RB3D_STENCIL) && (st->depth_bits == 24)) {
        const uint32_t            ref = reg(dev, R3D_RB3D_STENCILREFMASK);
        const gfx3d_stencil_op_t *ops = stencil_ops[!!dev->chip->stencil_bug];

        st->stencil_test       = 1;
        st->stencil_func       = compares[(zs >> ZS_STENCIL_TEST_SHIFT) & 7];
        st->stencil_fail       = ops[(zs >> ZS_STENCIL_FAIL_SHIFT) & 7];
        st->stencil_pass       = ops[(zs >> ZS_STENCIL_ZPASS_SHIFT) & 7];
        st->stencil_depth_fail = ops[(zs >> ZS_STENCIL_ZFAIL_SHIFT) & 7];
        st->stencil_ref        = (uint8_t) ref;
        st->stencil_mask       = (uint8_t) (ref >> 16);
        st->stencil_write_mask = (uint8_t) (ref >> 24);
    }
    return 1;
}

/* An inclusive corner pair, y [26:16] and x [10:0]. */
static void
corner(uint32_t v, int *x, int *y)
{
    *x = (int) (v & 0x7ff);
    *y = (int) ((v >> 16) & 0x7ff);
}

/* The rasterizer's window, its right and bottom exclusive: from
   RE_TOP_LEFT while PP_CNTL's SCISSOR_ENABLE is set, else from 0, 0, to
   RE_WIDTH_HEIGHT. */
static void
window(const radeon_t *dev, int *left, int *top, int *right, int *bottom)
{
    *left = *top = 0;
    if (reg(dev, R3D_PP_CNTL) & PP_SCISSOR)
        corner(reg(dev, R3D_RE_TOP_LEFT), left, top);
    corner(reg(dev, R3D_RE_WIDTH_HEIGHT), right, bottom);
    (*right)++;
    (*bottom)++;
}

static void
clipping(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t aux = reg(dev, R3D_AUX_SCISSOR_CNTL);

    window(dev, &st->clip_left, &st->clip_top, &st->clip_right, &st->clip_bottom);
    for (unsigned n = 0; n < R3D_SCISSORS; n++) {
        gfx3d_clip_rect_t *r;

        if (!(aux & (0x10000000u << n)))
            continue;
        r = &st->clip_rect[st->clip_rects++];
        corner(reg(dev, R3D_SCISSOR_TL(n)), &r->left, &r->top);
        corner(reg(dev, R3D_SCISSOR_BR(n)), &r->right, &r->bottom);
        r->right++;
        r->bottom++;
        r->exclude = !!(aux & (0x01000000u << n));
    }
}

/* The gfx3d format of TXFORMAT's format; 0 for one it does not have. A
   format without ALPHA_IN_MAP reads opaque, but I8 reads (I, I, I, I)
   with or without it: the chip does not force its alpha [1]
   (radeonUpdateTextureEnv). RGBA8888 (7) keeps red in [31:24] and alpha
   in [7:0], Mesa's A8B8G8R8 (radeon_tex.h); Mesa's driver never picks
   it, choosing ARGB8888 for every 8888 texture ("r100 can only do
   this", radeon_texture.c). VYUY422 is bytes Y0 U Y1 V, YVYU422
   U Y0 V Y1, their names the dword's bytes from the top: the X server
   draws YUY2 with the first and UYVY with the second [2]. DUDV88 (18) and 20, under which ATI's
   XP driver keeps V8U8 texels (traces), are du/dv maps: a bump map's,
   and a stage's as du + 128 red and dv + 128 green (modelled). 21 is
   L6V5U5, a du/dv map with a luminance: ATI's Windows 98 and XP drivers'
   surface tables give a bump surface of 16 bits 20 with U in [7:0] and
   21 with U in [4:0] (22 X8L8V8U8, not drawn) [5][13]. Their traces
   show 20 alone, as neither enumerates L6V5U5, so the chip's reading of
   21 is inferred; Mesa's LDUDV655 (19), which no driver writes, is not
   drawn. */
static int
texel_format(unsigned f, gfx3d_format_t *out)
{
    static const struct {
        int8_t  ok;
        uint8_t fmt;
    } formats[] = {
        { 1, GFX3D_FMT_I8       },
        { 1, GFX3D_FMT_AI88     },
        { 1, GFX3D_FMT_RGB332   },
        { 1, GFX3D_FMT_ARGB1555 },
        { 1, GFX3D_FMT_RGB565   },
        { 1, GFX3D_FMT_ARGB4444 },
        { 1, GFX3D_FMT_ARGB8888 },
        { 1, GFX3D_FMT_RGBA8888 },
        { 1, GFX3D_FMT_Y8       },
        { 0, 0                  },
        { 1, GFX3D_FMT_YUYV     },
        { 1, GFX3D_FMT_UYVY     },
        { 1, GFX3D_FMT_DXT1     },
        { 0, 0                  },
        { 1, GFX3D_FMT_DXT3     },
        { 1, GFX3D_FMT_DXT5     },
        { 0, 0                  },
        { 0, 0                  },
        { 1, GFX3D_FMT_DUDV88   },
        { 0, 0                  },
        { 1, GFX3D_FMT_DUDV88   },
        { 1, GFX3D_FMT_L6V5U5   },
    };

    if ((f >= (sizeof(formats) / sizeof(formats[0]))) || !formats[f].ok)
        return 0;
    *out = (gfx3d_format_t) formats[f].fmt;
    return 1;
}

/* TXFILTER's CLAMP_S [25:23] or CLAMP_T [29:27] code clamp, without and
   with BORDER_MODE [31] [1]: wrap, mirror, clamp to the last texel,
   mirror once to it, clamp to the border, mirror once to it, GL's clamp
   (the coordinate held to the map before the filter) and GL's mirror
   once to it. Under BORDER_MODE GL's two read the border instead, as
   Mesa writes GL_CLAMP_TO_BORDER and GL_MIRROR_CLAMP_TO_BORDER [8];
   ATI's Direct3D driver sets BORDER_MODE on every unit and writes
   D3DTADDRESS_MIRRORONCE as 3, BORDER as 6 [5]. No driver writes 4 or
   5, read alike under either mode (modelled). */
static gfx3d_wrap_t
wrap(unsigned clamp, int border_mode)
{
    static const gfx3d_wrap_t modes[2][8] = {
        { GFX3D_WRAP_REPEAT, GFX3D_WRAP_MIRROR, GFX3D_WRAP_CLAMP, GFX3D_WRAP_MIRROR_ONCE, GFX3D_WRAP_BORDER,
         GFX3D_WRAP_MIRROR_ONCE_BORDER, GFX3D_WRAP_CLAMP_GL, GFX3D_WRAP_MIRROR_ONCE_GL     },
        { GFX3D_WRAP_REPEAT, GFX3D_WRAP_MIRROR, GFX3D_WRAP_CLAMP, GFX3D_WRAP_MIRROR_ONCE, GFX3D_WRAP_BORDER,
         GFX3D_WRAP_MIRROR_ONCE_BORDER, GFX3D_WRAP_BORDER,   GFX3D_WRAP_MIRROR_ONCE_BORDER }
    };

    return modes[!!border_mode][clamp & 7];
}

/* TXFILTER's MIN_FILTER [4:1] [1]: the texel filter and the filter
   between levels, Mesa's <mip>_MIP_<texel> from 2; 4, 5 and 12-15, which
   no driver writes, at the nearest level, nearest (modelled). 8-11 are
   the anisotropic ones, their plain kin's filters taking anisotropy:
   Mesa writes them for EXT_texture_filter_anisotropic above 1:1 [8], and
   ATI's Direct3D driver 11 for an anisotropic filter of linear mips, 7
   at D3DTSS_MAXANISOTROPY 1 [5]. */
static const struct {
    gfx3d_filter_t     texel;
    gfx3d_mip_filter_t mip;
    int                aniso;
} min_filters[16] = {
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NONE,    0 },
    { GFX3D_FILTER_LINEAR,  GFX3D_MIP_NONE,    0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_LINEAR,  GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_LINEAR,  0 },
    { GFX3D_FILTER_LINEAR,  GFX3D_MIP_LINEAR,  0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NONE,    1 },
    { GFX3D_FILTER_LINEAR,  GFX3D_MIP_NONE,    1 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 1 },
    { GFX3D_FILTER_LINEAR,  GFX3D_MIP_LINEAR,  1 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
    { GFX3D_FILTER_NEAREST, GFX3D_MIP_NEAREST, 0 },
};

/* TXFILTER's texel filters, MAG_FILTER [0] and MIN_FILTER's, into t. An
   anisotropic MIN_FILTER takes MAX_ANISO [7:5], 0-4 for 1:1 to 16:1
   [1][8], as gfx3d's footprint anisotropy at the footprint's level of
   detail; 5-7 are read as 16:1 (modelled). The chip's taps, their
   spacing and weights are documented nowhere: EXT_texture_filter_
   anisotropic's footprint rule stands for them (modelled). */
static void
texel_filters(uint32_t filter, gfx3d_texture_t *t)
{
    const unsigned min = (filter >> 1) & 0xf;

    t->mag_filter = (filter & 1) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    t->min_filter = min_filters[min].texel;
    t->mip_filter = min_filters[min].mip;
    t->lod_rule   = GFX3D_LOD_FOOTPRINT;
    t->max_aniso  = min_filters[min].aniso ? (1u << MIN((filter >> 5) & 7, 4)) : 0;
}

/* TXFILTER's LOD_BIAS: a signed byte, -1 at -128 and 4 at 127 [1]. */
static float
lod_bias(uint32_t filter)
{
    const int8_t b = (int8_t) (filter >> 8);

    return (b < 0) ? ((float) b * 2.0f / 255.0f) : ((float) b * 8.0f / 255.0f);
}

/* The places of a texture's texels in its levels, as gfx3d's texel
   orders give them: element (x, y) of level l, a texel or a 4x4 block,
   at u[x] ^ v[y] elements from the level's offset. A tiled level's byte
   address is a sum of a column's part and a row's, and the levels'
   power-of-two pitches keep their bits apart, so the sum is the XOR; a
   macro tile pair's swap on odd bands is the XOR of their bits. A
   level spans its tiles' places, padding included (16-byte micro tile
   rows, rows to the tile's height), up to the next level. One
   set a shape (format, size, tiling), built at its first use and kept
   unchanged until the card closes, so a draw still pending reads it. */
struct radeon_orders {
    struct radeon_orders *next;
    uint32_t              shape;
    gfx3d_texel_order_t   level[GFX3D_MAX_LEVELS];
    uint32_t              entries[];
};

/* The elements across 2^log2 texels at level l: blocks of 4 with block. */
static unsigned
elements(unsigned log2, unsigned l, int block)
{
    const unsigned n = 1u << ((log2 > l) ? (log2 - l) : 0);

    return block ? ((n + 3) >> 2) : n;
}

static const gfx3d_texel_order_t *
orders(radeon_t *dev, unsigned f, unsigned lw, unsigned lh, uint32_t tiling)
{
    const uint32_t        shape  = f | (lw << 5) | (lh << 9) | (tiling << 13);
    const unsigned        levels = MAX(lw, lh) + 1;
    int                   block;
    const unsigned        bytes = radeon_3d_texel_bytes(f, &block);
    struct radeon_orders *o;
    uint32_t             *e;
    size_t                n = 0;

    for (o = dev->r3d.orders; o; o = o->next)
        if (o->shape == shape)
            return o->level;
    for (unsigned l = 0; l < levels; l++)
        n += elements(lw, l, block) + elements(lh, l, block);
    o = calloc(1, sizeof(*o) + n * sizeof(uint32_t));
    if (!o)
        return NULL;
    o->shape = shape;
    e        = o->entries;
    for (unsigned l = 0; l < levels; l++) {
        const radeon_level_t lv   = radeon_3d_level(f, lw, lh, tiling, l);
        const unsigned       cols = elements(lw, l, block);
        const unsigned       rows = elements(lh, l, block);
        gfx3d_buffer_t       b;

        radeon_tile_buffer(&b, lv.tiling, 0, lv.pitch, bytes);
        for (unsigned x = 0; x < cols; x++)
            e[x] = gfx3d_address(&b, (int) x, 0, bytes) / bytes;
        for (unsigned y = 0; y < rows; y++)
            e[cols + y] = gfx3d_address(&b, 0, (int) y, bytes) / bytes;
        o->level[l].u      = e;
        o->level[l].v      = e + cols;
        o->level[l].places = (radeon_3d_level(f, lw, lh, tiling, l + 1).offset - lv.offset) / bytes;
        e += cols + rows;
    }
    o->next         = dev->r3d.orders;
    dev->r3d.orders = o;
    return o->level;
}

void
radeon_gfx3d_close(radeon_t *dev)
{
    while (dev->r3d.orders) {
        struct radeon_orders *o = dev->r3d.orders;

        dev->r3d.orders = o->next;
        free(o);
    }
    ati_stage_close(&dev->r3d.stage);
}

/* Where the size bytes of a texture at engine address addr lie for gfx3d
   texture slot: at *base in video memory when MC_FB_LOCATION's window
   holds it, else copied in through the memory controller (the AGP
   aperture, the PCI GART) as t's memory, from *base 0. 0 without
   memory. */
static int
texels(radeon_t *dev, uint32_t addr, uint32_t size, unsigned slot, gfx3d_texture_t *t, uint32_t *base)
{
    uint8_t *bytes;

    if (radeon_mc_vram(dev, addr, base))
        return 1;
    if (!(bytes = ati_stage_fetch(&dev->r3d.stage, &dev->lane, size)))
        return 0;
    radeon_mc_read(dev, addr, bytes, size);
    t->memory = ati_stage_keep(&dev->r3d.stage, &dev->lane, slot, size, &t->memory_id);
    *base     = 0;
    return 1;
}

/* The smallest power of two at least n, as its log2. */
static unsigned
log2_at_least(uint32_t n)
{
    unsigned l = 0;

    while ((1u << l) < n)
        l++;
    return l;
}

/* A unit's base level as rows: at addr, pitch bytes apart, w by h
   texels. NON_POWER2 [7]: PP_TEX_SIZE's (width - 1) [10:0] by (height -
   1) [26:16], in rows PP_TEX_PITCH + 32 bytes apart [1], whatever
   TXOFFSET's tiling says; else TXFORMAT's powers of two in rows. */
typedef struct unit_rows_t {
    uint32_t addr;
    uint32_t pitch;
    uint32_t w;
    uint32_t h;
} unit_rows_t;

static void
unit_rows(const radeon_t *dev, unsigned u, unit_rows_t *r)
{
    const uint32_t format = reg(dev, R3D_PP_TXFORMAT(u));
    const uint32_t size   = reg(dev, R3D_PP_TEX_SIZE(u));
    const unsigned lw     = (format >> 8) & 0xf;
    const unsigned lh     = (format >> 12) & 0xf;

    r->addr = reg(dev, R3D_PP_TXOFFSET(u)) & ~0x1fu;
    if (format & 0x80) {
        r->w     = (size & 0x7ff) + 1;
        r->h     = ((size >> 16) & 0x7ff) + 1;
        r->pitch = reg(dev, R3D_PP_TEX_PITCH(u)) + 32;
    } else {
        r->w     = 1u << lw;
        r->h     = 1u << lh;
        r->pitch = radeon_3d_level(format & 0x1f, lw, lh, 0, 0).pitch;
    }
}

/* One level of w by h texels as gfx3d's map of the next powers of two
   clamped to it, the coordinates scaled into it (to_gfx3d). */
static void
one_level(gfx3d_texture_t *t, uint32_t w, uint32_t h)
{
    t->clamp_width  = w;
    t->clamp_height = h;
    t->log2_width   = log2_at_least(w);
    t->log2_height  = log2_at_least(h);
    t->levels       = 1;
    t->mip_filter   = GFX3D_MIP_NONE;
}

/* A texture of no power-of-two size, NON_POWER2 [7]: one level of
   unit_rows's. A DXT one is not drawn (modelled); a wrap but the clamps
   wraps at the map's edge (not modelled: the X server's textured video
   clamps). */
static int
npot_texture(radeon_t *dev, unsigned u, unsigned slot, unsigned bytes, gfx3d_texture_t *t)
{
    unit_rows_t r;
    uint32_t    base;

    unit_rows(dev, u, &r);
    one_level(t, r.w, r.h);
    if (r.pitch % bytes)
        return 0;
    if (!texels(dev, r.addr, (r.h - 1) * r.pitch + r.w * bytes, slot, t, &base))
        return 0;
    t->level_offset[0] = base;
    t->level_pitch[0]  = r.pitch / bytes;
    return 1;
}

/* The swap of unit u's texels, gfx3d's byte_xor: TXFORMAT's ENDIAN
   [27:26], 0 none, 1 16-bit, 2 32-bit, 3 half-dword swap [1], the codes
   of the chip's other endian converters [10], and TXOFFSET's ENDIAN
   [1:0], whose names Mesa gives as byte, word and half-dword swaps, the
   same codes (inferred); both set, one swap after the other (inferred).
   No driver swaps a texture: Mesa writes ENDIAN_NO_SWAP. */
static uint32_t
texel_swap(const radeon_t *dev, unsigned u)
{
    return radeon_mc_swap_xor(reg(dev, R3D_PP_TXFORMAT(u)) >> TXFORMAT_ENDIAN_SHIFT)
        ^ radeon_mc_swap_xor(reg(dev, R3D_PP_TXOFFSET(u)));
}

/* PP_TEX_SIZE's SIGNED_RGB [30] and SIGNED_ALPHA [31] [1] as gfx3d's
   signed channels: unit u's colour channels and alpha two's complement,
   read biased by half. No driver sets them: Mesa writes the register for
   NON_POWER2 textures, ATI's drivers for every texture, their sizes
   alone (traces). Read for either size rule, the register being the
   unit's (inferred); how the chip's stages read such a texel, and its
   effect on block, YUV and bump formats, no source gives. */
static unsigned
signed_channels(const radeon_t *dev, unsigned u)
{
    const uint32_t size = reg(dev, R3D_PP_TEX_SIZE(u));

    return ((size & TEX_SIZE_SIGNED_RGB) ? GFX3D_SIGNED_RGB : 0) | ((size & TEX_SIZE_SIGNED_ALPHA) ? GFX3D_SIGNED_ALPHA : 0);
}

/* PP_CNTL's PLANAR_YUV [20] with units 0 to 2 enabled: units 1 and 2
   give unit 0 its U and V [2], and only unit 0 is sampled. */
static int
planar(const radeon_t *dev)
{
    const uint32_t pp    = reg(dev, R3D_PP_CNTL);
    const uint32_t units = PP_TEX_ENABLE(0) | PP_TEX_ENABLE(1) | PP_TEX_ENABLE(2);

    return (pp & PP_PLANAR_YUV) && ((pp & units) == units);
}

/* Of a plane n texels long on an axis of unit 0's n0, the log2 of the
   texels a byte of it covers: the least of 0 to 2 that gives n0 over
   it, rounded up; -1 for none. */
static int
chroma_shift(uint32_t n0, uint32_t n)
{
    for (unsigned s = 0; s <= 2; s++)
        if (((n0 + (1u << s) - 1) >> s) == n)
            return (int) s;
    return -1;
}

/* Whether TXFILTER's texel filters are linear, magnifying and
   minifying. */
static int
filters_linear(uint32_t filter)
{
    return (filter & 1) && (min_filters[(filter >> 1) & 0xf].texel == GFX3D_FILTER_LINEAR);
}

/* Unit 0 under PLANAR_YUV: its Y8 texels with the U and V of units 1 and
   2, each Y8 of its own size and pitch, as one gfx3d planar texture, its
   three planes read as one span. U and V of one size are subsampled on
   each axis by its ratio to unit 0's, 1, 2 or 4, rounded up: the X
   server's YV12 and I420 at half size [2], 4:2:0; others are not drawn,
   nor planes whose bytes swap unlike unit 0's (modelled).
   Units 1 and 2 linear, as the X server sets them [2], filter U and V in
   their own planes at Y's coordinates over that ratio, by unit 0's
   filters (gfx3d's chroma_filtered); else each texel takes the U and V
   it lies in. The chip scales each unit's set 1 coordinates by its own
   size, which for an odd size differs from Y's over 2, and filters
   each plane by its own unit's filter (not modelled). */
static int
planar_texture(radeon_t *dev, unsigned slot, gfx3d_texture_t *t)
{
    unit_rows_t p[3];
    int         sx;
    int         sy;
    uint32_t    lo = UINT32_MAX;
    uint32_t    hi = 0;
    uint32_t    base;

    for (unsigned u = 0; u < 3; u++) {
        if (((reg(dev, R3D_PP_TXFORMAT(u)) & 0x1f) != 8) /* Y8 */ || (texel_swap(dev, u) != t->byte_xor))
            return 0;
        unit_rows(dev, u, &p[u]);
        lo = MIN(lo, p[u].addr);
        hi = MAX(hi, p[u].addr + (p[u].h - 1) * p[u].pitch + p[u].w);
    }
    sx = chroma_shift(p[0].w, p[1].w);
    sy = chroma_shift(p[0].h, p[1].h);
    if ((sx < 0) || (sy < 0) || (p[2].w != p[1].w) || (p[2].h != p[1].h))
        return 0;
    t->format          = GFX3D_FMT_YUV_PLANAR;
    t->chroma_log2[0]  = (unsigned) sx;
    t->chroma_log2[1]  = (unsigned) sy;
    t->chroma_filtered = filters_linear(reg(dev, R3D_PP_TXFILTER(1))) && filters_linear(reg(dev, R3D_PP_TXFILTER(2)));
    one_level(t, p[0].w, p[0].h);
    if (!texels(dev, lo, hi - lo, slot, t, &base))
        return 0;
    t->level_offset[0] = base + (p[0].addr - lo);
    t->level_pitch[0]  = p[0].pitch;
    for (unsigned k = 0; k < 2; k++) {
        t->chroma_offset[k] = base + (p[1 + k].addr - lo);
        t->chroma_pitch[k]  = p[1 + k].pitch;
    }
    return 1;
}

/* The engine addresses of the faces unit u samples: TXOFFSET's [31:5]
   alone, or under TXFORMAT's CUBIC_MAP_ENABLE [30] a cube map's six,
   faces 0-4 (+X, -X, +Y, -Y, +Z) at PP_CUBIC_OFFSET_Tu_0-4 [31:5] and
   face 5 (-Z) at TXOFFSET (ATI's XP Direct3D driver, trace and video
   memory). Their number. */
static unsigned
faces(const radeon_t *dev, unsigned u, uint32_t addr[GFX3D_CUBE_FACES])
{
    const uint32_t offset = reg(dev, R3D_PP_TXOFFSET(u)) & ~0x1fu;

    if (!(reg(dev, R3D_PP_TXFORMAT(u)) & TXFORMAT_CUBIC)) {
        addr[0] = offset;
        return 1;
    }
    for (unsigned f = 0; f < GFX3D_CUBE_FACES - 1; f++)
        addr[f] = reg(dev, R3D_PP_CUBIC_OFFSET(u, f)) & ~0x1fu;
    addr[GFX3D_CUBE_FACES - 1] = offset;
    return GFX3D_CUBE_FACES;
}

/* The size of face f of unit u's faces, its log2 width under its log2
   height, a nibble each [1]: face 0's TXFORMAT's WIDTH [11:8] and HEIGHT
   [15:12], faces 1-4's PP_CUBIC_FACES' FACE_WIDTH_f and FACE_HEIGHT_f,
   a byte a face from [7:0], face 5's TXFORMAT's F5_WIDTH [19:16] and
   F5_HEIGHT [23:20]. */
static uint32_t
face_size(const radeon_t *dev, unsigned u, unsigned f)
{
    const uint32_t format = reg(dev, R3D_PP_TXFORMAT(u));

    if (f == 0)
        return (format >> 8) & 0xff;
    if (f < GFX3D_CUBE_FACES - 1)
        return (reg(dev, R3D_PP_CUBIC_FACES(u)) >> (8 * (f - 1))) & 0xff;
    return (format >> 16) & 0xff;
}

/* The bytes each of unit u's n faces spans from its address, t holding
   their sizes: the whole chain of t's levels, faces of TXFORMAT's size
   as every driver writes them (Mesa radeon_texstate.c; ATI's XP driver,
   SetCubeMapSize0 [5]); else, a face of a size of its own, gfx3d's
   face_sizes, each face its first level, the one such a map samples,
   laid out as a texture of its size is, in TXOFFSET's tiles, and read
   through that shape's order (face_order). PP_CUBIC_OFFSET_Tu_0-4 hold
   an address alone, [31:5] [1], and Linux's command checker rewrites
   TXOFFSET's tile bits from the buffer's while it relocates the faces'
   addresses as written [14]: every face tiled as TXOFFSET says
   (inferred). Faces of their own sizes no driver writes. 0 without
   memory for an order. */
static int
face_spans(radeon_t *dev, unsigned u, unsigned n, uint32_t tiling, gfx3d_texture_t *t, uint32_t *span)
{
    const unsigned f = reg(dev, R3D_PP_TXFORMAT(u)) & 0x1f;

    for (unsigned k = 1; k < n; k++)
        t->face_sizes |= face_size(dev, u, k) != face_size(dev, u, 0);
    if (t->face_sizes)
        t->levels = 1;
    for (unsigned k = 0; k < n; k++) {
        const uint32_t size = face_size(dev, u, k);
        const unsigned lw   = size & 0xf;
        const unsigned lh   = size >> 4;

        span[k] = radeon_3d_level(f, lw, lh, tiling, t->levels).offset;
        if (!t->face_sizes)
            continue;
        t->face_log2_width[k]  = lw;
        t->face_log2_height[k] = lh;
        t->face_order[k]       = orders(dev, f, lw, lh, tiling);
        if (!t->face_order[k])
            return 0;
    }
    return 1;
}

/* TXFORMAT's CHROMA_KEY_ENABLE [29]: a texel is keyed where PP_MISC's
   CHROMA_FUNC [17:16] holds for it and the key at 1D38h, both under the
   mask at 1D3Ch as the texture stores them: 0 never, 1 always, 2 not
   equal, 3 equal. ATI's Direct3D driver writes 3, the surface's colour
   key and its format's colour masks [5]. CHROMA_KEY [18] clear tests
   the nearest texel and drops the pixel; set, a keyed texel reads as 0
   in the filter (modelled as gfx3d's KEY_RULE_ZERO). */
static void
keying(const radeon_t *dev, uint32_t format, gfx3d_texture_t *t)
{
    static const gfx3d_compare_t funcs[4] = { GFX3D_CMP_NEVER, GFX3D_CMP_ALWAYS, GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_EQUAL };
    const uint32_t               misc     = reg(dev, R3D_PP_MISC);

    if (!(format & TXFORMAT_CHROMA_KEY))
        return;
    t->key[0].func = funcs[(misc >> 16) & 3];
    t->key[0].key  = gfx3d_unpack_color(t->format, reg(dev, R3D_PP_CHROMA_COLOR), NULL);
    t->key[0].mask = gfx3d_unpack_color(t->format, reg(dev, R3D_PP_CHROMA_MASK), NULL);
    t->key_nearest = !(misc & PP_MISC_CHROMA_ZERO);
    t->key_rule    = GFX3D_KEY_RULE_ZERO;
}

/* Texture unit u as gfx3d texture slot t; 0 when it cannot be sampled. A
   texture with a tiled level is read through its shape's orders, which
   place an S3TC level's blocks as the tiles do, every face of a cube map
   alike, or each through its own under face_sizes; its faces are read as
   one span, from the lowest to past the chain of the highest. */
static int
texture(radeon_t *dev, unsigned u, unsigned slot, gfx3d_texture_t *t)
{
    const uint32_t filter = reg(dev, R3D_PP_TXFILTER(u));
    const uint32_t format = reg(dev, R3D_PP_TXFORMAT(u));
    const uint32_t offset = reg(dev, R3D_PP_TXOFFSET(u));
    const uint32_t tiling = (offset >> 2) & 7;
    const unsigned f      = format & 0x1f;
    const unsigned lw     = (format >> 8) & 0xf;
    const unsigned lh     = (format >> 12) & 0xf;
    int            block;
    const unsigned bytes = radeon_3d_texel_bytes(f, &block);
    uint32_t       addr[GFX3D_CUBE_FACES];
    uint32_t       span[GFX3D_CUBE_FACES];
    unsigned       n;
    uint32_t       lo = UINT32_MAX;
    uint32_t       hi = 0;
    uint32_t       base;
    int            tiled = 0;

    gfx3d_texture_reset(t);
    if (!texel_format(f, &t->format))
        return 0;
    t->log2_width      = lw;
    t->log2_height     = lh;
    t->levels          = MIN(((filter >> 16) & 0xf), MAX(lw, lh)) + 1;
    t->opaque          = !(format & 0x40) && (f != 0);
    t->byte_xor        = texel_swap(dev, u);
    t->signed_channels = signed_channels(dev, u);
    /* a 4:2:2 texel takes its own pair's chroma, as ATI's Rage 128 and
       Mach64 texels do (modelled); it converts by BT.601 whatever
       TXFILTER's YUV_TO_RGB [20] and YUV_TEMPERATURE [21] say, every
       driver traced setting YUV_TO_RGB with it (not modelled) */
    t->pair_chroma = (t->format == GFX3D_FMT_YUYV) || (t->format == GFX3D_FMT_UYVY);
    texel_filters(filter, t);
    if (t->mip_filter == GFX3D_MIP_NONE)
        t->levels = 1;
    t->lod_bias     = lod_bias(filter);
    t->wrap_s       = wrap(filter >> 23, !!(filter & TXFILTER_BORDER_MODE));
    t->wrap_t       = wrap(filter >> 27, !!(filter & TXFILTER_BORDER_MODE));
    t->border_color = reg(dev, R3D_PP_BORDER_COLOR(u));
    keying(dev, format, t);
    if (planar(dev))
        return planar_texture(dev, slot, t);
    if (format & 0x80)
        return !block && npot_texture(dev, u, slot, bytes, t);
    n = faces(dev, u, addr);
    if (!face_spans(dev, u, n, tiling << 2, t, span))
        return 0;
    for (unsigned k = 0; k < n; k++) {
        lo = MIN(lo, addr[k]);
        hi = MAX(hi, addr[k] + span[k]);
    }
    if (!texels(dev, lo, hi - lo, slot, t, &base))
        return 0;
    t->cube = n == GFX3D_CUBE_FACES;
    for (unsigned k = 0; k < n; k++)
        t->face_offset[k] = addr[k] - addr[0];
    for (unsigned l = 0; l < t->levels; l++) {
        const radeon_level_t lv = radeon_3d_level(f, lw, lh, tiling << 2, l);

        t->level_offset[l] = base + (addr[0] - lo) + lv.offset;
        t->level_pitch[l]  = block ? (lv.pitch / bytes * 4) : (lv.pitch / bytes);
        tiled |= lv.tiling != RADEON_TILE_LINEAR;
    }
    if (tiled)
        t->order = orders(dev, f, lw, lh, tiling << 2);
    return !tiled || t->order;
}

/* Whether unit u divides its coordinates by its own W per pixel:
   TXFORMAT's PERSPECTIVE_ENABLE. */
static int
divides(const radeon_t *dev, unsigned u)
{
    return !!(reg(dev, R3D_PP_TXFORMAT(u)) & TXFORMAT_PERSPECTIVE);
}

/* PP_CNTL's BUMP_MAP_ENABLE [26] with unit 2 enabled: its texels are a
   bump map, not a stage's texture. */
static int
bump_mapping(const radeon_t *dev)
{
    const uint32_t pp = reg(dev, R3D_PP_CNTL);

    return (pp & PP_BUMP_MAP) && (pp & PP_TEX_ENABLE(R3D_BUMP_UNIT)) && !planar(dev);
}

/* The textures the enabled units read, in gfx3d's slots from 0: slot[u]
   unit u's, -1 for none, as for units 1 and 2 under PLANAR_YUV, or
   R3D_SLOT_ONE for the bump map's unit, whose T2 the blend stages read
   as one: the luminance its alpha holds on the chip gfx3d takes on the
   bumped texel (luminance); perspective if one of them divides. */
static void
texturing(radeon_t *dev, gfx3d_state_t *st, int8_t *slot)
{
    const uint32_t pp = reg(dev, R3D_PP_CNTL);

    for (unsigned u = 0; u < R3D_UNITS; u++) {
        slot[u] = ((u == R3D_BUMP_UNIT) && bump_mapping(dev)) ? R3D_SLOT_ONE : -1;
        if (!(pp & PP_TEX_ENABLE(u)) || (u && planar(dev)) || (slot[u] == R3D_SLOT_ONE)
            || (st->textures >= GFX3D_MAX_TEXTURES))
            continue;
        if (texture(dev, u, st->textures, &st->texture[st->textures])) {
            slot[u] = (int8_t) st->textures++;
            st->perspective |= divides(dev, u);
        } else
            gfx3d_texture_reset(&st->texture[st->textures]);
    }
}

/* The coordinate set a texture unit reads: TXFORMAT's ST_ROUTE [25:24]. */
static unsigned
route(const radeon_t *dev, unsigned u)
{
    return (reg(dev, R3D_PP_TXFORMAT(u)) >> 24) & 3;
}

/* What takes unit u's coordinates across gfx3d's texture tex: coordinates
   0 to 1 span the texture's texels, those in texels (ST_NONPARAMETRIC) a
   texel each; gfx3d's span its map, of the next powers of two for a
   NON_POWER2 texture. */
static void
coord_scale(const radeon_t *dev, unsigned u, const gfx3d_texture_t *tex, float *ss, float *ts)
{
    *ss = 1.0f;
    *ts = 1.0f;
    if (reg(dev, R3D_SE_COORD_FMT) & (1u << (SE_ST_NONPARAM_SHIFT + route(dev, u)))) {
        *ss = 1.0f / (float) (1u << tex->log2_width);
        *ts = 1.0f / (float) (1u << tex->log2_height);
    } else if (tex->clamp_width) {
        *ss = (float) tex->clamp_width / (float) (1u << tex->log2_width);
        *ts = (float) tex->clamp_height / (float) (1u << tex->log2_height);
    }
}

/* Whether units u and w, sampling ut and wt, read the same coordinates:
   one set, both dividing or neither, scaled alike, neither a cube map
   (whose coordinates are a direction). */
static int
coords_alike(const radeon_t *dev, unsigned u, const gfx3d_texture_t *ut, unsigned w, const gfx3d_texture_t *wt)
{
    float us;
    float uts;
    float ws;
    float wts;

    coord_scale(dev, u, ut, &us, &uts);
    coord_scale(dev, w, wt, &ws, &wts);
    return (route(dev, u) == route(dev, w)) && (divides(dev, u) == divides(dev, w)) && (us == ws) && (uts == wts)
        && !ut->cube && !wt->cube;
}

/* A PP_ROT_MATRIX register's row of Direct3D's bump matrix: an exponent e
   [31:27], two's complement, shared by the first value, its sign [26] and
   magnitude [25:16], and the second, its sign [10] and magnitude [9:0],
   each (-1)^sign m 2^(e - 9) (traces). */
static void
rot_row(uint32_t r, float row[2])
{
    const int e = (int) ((r >> 27) ^ 0x10) - 0x10;

    row[0] = ldexpf((float) ((r >> 16) & 0x3ff), e - 9) * ((r & (1u << 26)) ? -1.0f : 1.0f);
    row[1] = ldexpf((float) (r & 0x3ff), e - 9) * ((r & (1u << 10)) ? -1.0f : 1.0f);
}

/* PP_LUM_MATRIX (1D00h) as gfx3d's luminance of an L6V5U5 map: [7:0]
   the scale in sixteenths, [15:8] the offset in 256ths, two's
   complement, as ATI's drivers write Direct3D's BUMPENVLSCALE times 16
   and BUMPENVLOFFSET times 256, each truncated to its byte [5][13]
   (traces: -1.0 F0h; the offset's sign inferred by the scale's). They
   write it for every bump map, but bring the luminance into the colour
   only for a map that has one, 21 or 22: blend stage 0 takes the bumped
   unit's colour times T2's alpha back into that unit [5][13], T2's
   alpha the map's luminance after this register (inferred). Under 20,
   V8U8, the stage stays off whatever it holds, the register 0 to 9904h
   in their traces, which the luminance of L6V5U5 alone leaves as they
   draw. gfx3d takes it on the bumped texel as it is sampled, T2 then
   reading one (texturing): the drivers' stage then draws the same, but
   for the alpha, which gfx3d takes it on and their stage does not (not
   modelled). */
static void
luminance(const radeon_t *dev, gfx3d_bump_t *b)
{
    const uint32_t lum = reg(dev, R3D_PP_LUM_MATRIX);

    b->luminance  = b->map.format == GFX3D_FMT_L6V5U5;
    b->lum_scale  = (float) (int8_t) lum / 16.0f;
    b->lum_offset = (float) (int8_t) (lum >> 8) / 256.0f;
}

/* The bump map, once the blend stages placed the textures: unit 2's du/dv
   texels, DUDV88's or L6V5U5's, move the coordinates of the unit
   BUMPED_MAP [28:27] names, s by PP_ROT_MATRIX_0's row and t by
   PP_ROT_MATRIX_1's, as gfx3d_bump_t moves them. The map reads its
   coordinates at the slot of a unit that reads them alike, else at the
   slot no texture takes, which its own fill (bump_coord): with the bump
   map's unit, two units at most are textures. */
static void
bumping(radeon_t *dev, gfx3d_state_t *st)
{
    const unsigned bumped = (reg(dev, R3D_PP_CNTL) >> PP_BUMPED_SHIFT) & 3;
    const int8_t  *slot   = dev->r3d.slot;
    gfx3d_bump_t  *b      = &st->bump;
    int            coord  = -1;

    dev->r3d.bump_coord = -1;
    if (!bump_mapping(dev) || (bumped >= R3D_UNITS) || (slot[bumped] < 0)
        || !texture(dev, R3D_BUMP_UNIT, GFX3D_MAX_TEXTURES, &b->map)
        || ((b->map.format != GFX3D_FMT_DUDV88) && (b->map.format != GFX3D_FMT_L6V5U5)))
        return;
    for (unsigned u = 0; (u < R3D_UNITS) && (coord < 0); u++)
        if ((slot[u] >= 0) && coords_alike(dev, u, &st->texture[slot[u]], R3D_BUMP_UNIT, &b->map))
            coord = slot[u];
    if (coord < 0) {
        if (st->textures >= GFX3D_MAX_TEXTURES)
            return;
        coord               = (int) st->textures;
        dev->r3d.bump_coord = (int8_t) coord;
        st->perspective |= divides(dev, R3D_BUMP_UNIT);
    }
    b->enable = 1;
    b->target = (unsigned) slot[bumped];
    b->coord  = (unsigned) coord;
    rot_row(reg(dev, R3D_PP_ROT_MATRIX_0), b->matrix[0]);
    rot_row(reg(dev, R3D_PP_ROT_MATRIX_1), b->matrix[1]);
    luminance(dev, b);
}

/* PP_CNTL's STIPPLE_ENABLE [0]: a pixel is kept where row
   (y + Y_OFFSET) & 31 of the stipple RAM has column (x + X_OFFSET) & 31's
   bit set, bit c for column c, or bit 31 - c in BIG_BIT_ORDER (RE_MISC).
   ATI's OpenGL driver writes the offsets negated: a glBitmap's left and
   top, and its polygon stipple's window's left and bottom with the rows
   turned over [4]. Folded into gfx3d's pattern, bit 31 its first column. */
static void
stippling(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t misc = reg(dev, R3D_RE_MISC);
    const unsigned dx   = misc & 0x1f;
    const unsigned dy   = (misc >> 8) & 0x1f;
    const int      big  = !!(misc & RE_MISC_BIG_BIT_ORDER);

    if (!(reg(dev, R3D_PP_CNTL) & PP_STIPPLE))
        return;
    st->stipple = 1;
    for (unsigned y = 0; y < 32; y++) {
        const uint32_t row = dev->stipple[(y + dy) & 0x1f];
        uint32_t       out = 0;

        for (unsigned x = 0; x < 32; x++) {
            const unsigned c = (x + dx) & 0x1f;

            if ((row >> (big ? (31 - c) : c)) & 1)
                out |= 0x80000000u >> x;
        }
        st->stipple_pattern[y] = out;
    }
}

/* PP_CNTL's PATTERN_ENABLE [2]: a line's stipple from RE_LINE_PATTERN,
   its place from RE_LINE_STATE or, under AUTO_RESET, the start pointer.
   0 when it is off. */
static int
line_pattern(const radeon_t *dev, gfx3d_line_stipple_t *s)
{
    const uint32_t pattern = reg(dev, R3D_RE_LINE_PATTERN);
    const uint32_t state   = reg(dev, R3D_RE_LINE_STATE);
    const unsigned repeat  = (pattern >> 16) & 0xff;
    const unsigned count   = (state >> 8) & 0xff;

    if (!(reg(dev, R3D_PP_CNTL) & PP_PATTERN))
        return 0;
    s->bits = 0;
    for (unsigned p = 0; p < 16; p++)
        s->bits |= ((pattern >> ((pattern & RE_LINE_BIG_ORDER) ? (15 - p) : p)) & 1) << p;
    s->length = 16;
    s->repeat = repeat ? repeat : 256;
    if (pattern & RE_LINE_AUTO_RESET) {
        s->position = (pattern >> 24) & 0xf;
        s->repeated = 0;
    } else {
        s->position = state & 0xf;
        s->repeated = (count ? count : 256) - 1;
    }
    return 1;
}

/* PP_FOG_COLOR's FOG_TABLE [24] with FOG_USE 0, as ATI's XP Direct3D
   driver sets table fog [5]: the fog is the table's at the pixel's
   depth, FFh none, the depth format's (depth_formats): Z, entry i at
   z = i/255, or under a W buffer W over SE_W0_RANGE, entry i at W =
   i/255 of the far plane, perspective-correct. For fog by W the driver
   (SetupFogTable, Rad1SetRenderStateToHw) turns its Z buffer into the W
   buffer, writes the far plane to SE_W0_RANGE and sets W0_NORMALIZE;
   for fog by Z it turns the W buffer back, FOG_USE 0 in both, so the
   depth format is taken as what picks the index (inferred). */
static void
fog_table(const radeon_t *dev, gfx3d_state_t *st)
{
    const uint32_t fog = reg(dev, R3D_PP_FOG_COLOR);

    if (!(fog & FOG_TABLE) || ((fog >> FOG_USE_SHIFT) & 3))
        return;
    st->fog_from_table = depth_format(dev)->fog;
    for (unsigned i = 0; i < 256; i++)
        st->fog_table[i] = (uint8_t) dev->fog_table[i];
}

/* PP_CNTL's ANTI_ALIAS as gfx3d's smoothed primitives: lines for 1,
   polygons for 2; points under neither. */
static uint8_t
smoothing(uint32_t pp)
{
    return (uint8_t) (((pp & PP_AA_LINES) ? GFX3D_SMOOTH_LINES : 0) | ((pp & PP_AA_POLYGONS) ? GFX3D_SMOOTH_POLYGONS : 0));
}

int
radeon_gfx3d_begin(radeon_t *dev)
{
    gfx3d_state_t *st   = &dev->r3d.state;
    const uint32_t pp   = reg(dev, R3D_PP_CNTL);
    const uint32_t cntl = reg(dev, R3D_RB3D_CNTL);
    const uint32_t misc = reg(dev, R3D_PP_MISC);

    gfx3d_state_reset(st);
    if (!buffers(dev, st))
        return 0;
    clipping(dev, st);
    blending(dev, st);
    texturing(dev, st, dev->r3d.slot);
    radeon_gfx3d_combine(dev, st, dev->r3d.slot);
    bumping(dev, st);
    stippling(dev, st);
    st->dither            = (cntl & RB3D_DITHER) ? GFX3D_DITHER_TRUNCATED : GFX3D_DITHER_NONE;
    st->round             = !!(cntl & RB3D_ROUND);
    st->rop               = (cntl & RB3D_ROP) ? (uint8_t) (((reg(dev, R3D_RB3D_ROPCNTL) >> 8) & 0xf) * 0x11) : GFX3D_ROP_SRCCOPY;
    st->alpha_test        = !!(pp & PP_ALPHA_TEST);
    st->alpha_func        = compares[(misc >> 8) & 7];
    st->alpha_ref         = (uint8_t) misc;
    st->smooth            = smoothing(pp);
    st->count_pixels      = dev->r3d.counting;
    st->fog               = !!(pp & PP_FOG);
    st->fog_color         = reg(dev, R3D_PP_FOG_COLOR) & 0xffffff;
    fog_table(dev, st);
    st->depth_slope_bias  = (reg(dev, R3D_SE_CNTL) & SE_ZBIAS_TRI) ? radeon_reg_float(dev, R3D_SE_ZBIAS_FACTOR) : 0.0f;
    dev->r3d.pixel_center = (reg(dev, R3D_SE_CNTL) & SE_PIX_CENTER_OGL) ? 0.5f : 0.0f;
    dev->r3d.w_scale      = (reg(dev, R3D_SE_COORD_FMT) & SE_W0_NORMALIZE) ? radeon_reg_float(dev, R3D_SE_W0_RANGE) : 1.0f;
    return 1;
}

/* The fog a vertex carries, 0 to 1, by PP_FOG_COLOR's source: 2 the
   diffuse alpha, 3 the specular alpha, an FPFOG field in place of either
   (modelled). Under vertex fog source 0 is the specular alpha too: Mesa
   writes it there, "unused for vertex fog", its factor in the specular
   alpha [7]. Table fog is fog_table's. */
static float
fog_of(const radeon_t *dev, const radeon_vertex_t *v)
{
    const uint32_t fog = reg(dev, R3D_PP_FOG_COLOR);
    const unsigned src = (fog >> FOG_USE_SHIFT) & 3;

    if (v->fog >= 0.0f)
        return v->fog;
    if (src == 2)
        return v->color[3] / 255.0f;
    if ((src == 3) || ((src == 0) && !(fog & FOG_TABLE)))
        return v->spec[3] / 255.0f;
    return 1.0f;
}

/* Unit u's coordinates of v for gfx3d's texture tex: the setup engine's
   S, T and Q times 1/W, which a unit that divides takes per pixel as S/Q
   at its W, Q/W, and gfx3d as the projected coordinate and its w; one
   that does not reads them as they are. A cube map's are the direction
   it looks along, which gfx3d takes as they are. */
static void
unit_coords(const radeon_t *dev, const radeon_vertex_t *v, unsigned u, const gfx3d_texture_t *tex, gfx3d_coord_t *c)
{
    const float *st = v->st[route(dev, u)];
    const float  q  = (divides(dev, u) && (st[2] != 0.0f)) ? st[2] : 1.0f;
    float        ss;
    float        ts;

    if (tex->cube) {
        *c = (gfx3d_coord_t) { st[0], st[1], st[2] };
        return;
    }
    coord_scale(dev, u, tex, &ss, &ts);
    c->s = st[0] / q * ss;
    c->t = st[1] / q * ts;
    c->w = q;
}

static void
to_gfx3d(const radeon_t *dev, const radeon_vertex_t *v, gfx3d_vertex_t *g)
{
    const gfx3d_state_t *st = &dev->r3d.state;

    memset(g, 0, sizeof(*g));
    g->x        = v->x;
    g->y        = v->y;
    g->attr.z   = v->z;
    g->attr.r   = v->color[0];
    g->attr.g   = v->color[1];
    g->attr.b   = v->color[2];
    g->attr.a   = v->color[3];
    g->attr.sr  = v->spec[0];
    g->attr.sg  = v->spec[1];
    g->attr.sb  = v->spec[2];
    g->attr.fog = fog_of(dev, v);
    g->attr.w   = v->rhw * dev->r3d.w_scale;
    for (unsigned u = 0; u < R3D_UNITS; u++)
        if (dev->r3d.slot[u] >= 0)
            unit_coords(dev, v, u, &st->texture[dev->r3d.slot[u]], &g->attr.tex[dev->r3d.slot[u]]);
    if (dev->r3d.bump_coord >= 0)
        unit_coords(dev, v, R3D_BUMP_UNIT, &st->bump.map, &g->attr.tex[dev->r3d.bump_coord]);
}

/* to as the shorter way round a map side long from from. */
static float
shorter(float from, float to, float side)
{
    const float d = to - from;

    return (d > (side / 2.0f)) ? (to - side) : ((d < (-side / 2.0f)) ? (to + side) : to);
}

/* TXFILTER's WRAPEN_S and WRAPEN_T: Direct3D's texture wrap, for which
   ATI's Direct3D driver sets them, D3DRS_WRAPn's U and V on unit n [5]:
   each axis wrapped takes the shorter way round the texture's 0-1 range
   between the n vertices, each vertex past the first moved by a whole
   range towards it (modelled: from the first vertex). */
static void
wrap_coords(const radeon_t *dev, gfx3d_vertex_t *v, unsigned n)
{
    for (unsigned u = 0; u < R3D_UNITS; u++) {
        const int              slot   = dev->r3d.slot[u];
        const uint32_t         filter = reg(dev, R3D_PP_TXFILTER(u));
        const gfx3d_texture_t *tex;
        float                  ss;
        float                  ts;

        if ((slot < 0) || !(filter & (TXFILTER_WRAPEN_S | TXFILTER_WRAPEN_T)))
            continue;
        tex = &dev->r3d.state.texture[slot];
        if (tex->cube)
            continue;
        coord_scale(dev, u, tex, &ss, &ts);
        for (unsigned i = 1; i < n; i++) {
            gfx3d_coord_t       *c     = &v[i].attr.tex[slot];
            const gfx3d_coord_t *first = &v[0].attr.tex[slot];

            if (filter & TXFILTER_WRAPEN_S)
                c->s = shorter(first->s, c->s, ss);
            if (filter & TXFILTER_WRAPEN_T)
                c->t = shorter(first->t, c->t, ts);
        }
    }
}

gfx3d_coverage_t
radeon_gfx3d_triangle(radeon_t *dev, const radeon_vertex_t *v0, const radeon_vertex_t *v1, const radeon_vertex_t *v2)
{
    gfx3d_vertex_t   v[3];
    gfx3d_coverage_t c;

    to_gfx3d(dev, v0, &v[0]);
    to_gfx3d(dev, v1, &v[1]);
    to_gfx3d(dev, v2, &v[2]);
    wrap_coords(dev, v, 3);
    gfx3d_guard_take(dev->lane.guard);
    c = gfx3d_draw(dev->lane.renderer, &dev->r3d.state, &v[0], &v[1], &v[2], dev->r3d.pixel_center);
    gfx3d_guard_drew_triangle(dev->lane.guard, &dev->r3d.state, &v[0], &v[1], &v[2]);
    gfx3d_guard_give(dev->lane.guard);
    return c;
}

/* A line's width: SE_LINE_WIDTH, U6.4 pixels, with WIDELINE_ENABLE; its
   pattern (line_pattern), whose place it leaves in RE_LINE_STATE. */
gfx3d_coverage_t
radeon_gfx3d_line(radeon_t *dev, const radeon_vertex_t *v0, const radeon_vertex_t *v1)
{
    const float           width = (float) (reg(dev, R3D_SE_LINE_WIDTH) & 0x3ff) / 16.0f;
    gfx3d_line_stipple_t  pattern;
    gfx3d_line_stipple_t *s = line_pattern(dev, &pattern) ? &pattern : NULL;
    gfx3d_vertex_t        v[2];
    gfx3d_coverage_t      c;

    to_gfx3d(dev, v0, &v[0]);
    to_gfx3d(dev, v1, &v[1]);
    wrap_coords(dev, v, 2);
    gfx3d_guard_take(dev->lane.guard);
    if ((reg(dev, R3D_SE_CNTL) & SE_WIDELINE) && (width > 1.0f))
        c = gfx3d_stippled_wide_line(dev->lane.renderer, &dev->r3d.state, &v[0], &v[1], width, dev->r3d.pixel_center, s);
    else
        c = gfx3d_stippled_line(dev->lane.renderer, &dev->r3d.state, &v[0], &v[1], 0, dev->r3d.pixel_center, s);
    if (s)
        ati_regs_store(&dev->regs, R3D_RE_LINE_STATE, (s->position & 0xf) | (((s->repeated + 1) & 0xff) << 8), 0xffff);
    gfx3d_guard_drew(dev->lane.guard, &dev->r3d.state, (int) floorf(fminf(v[0].y, v[1].y)) - (int) width,
                     (int) ceilf(fmaxf(v[0].y, v[1].y)) + (int) width + 1);
    gfx3d_guard_give(dev->lane.guard);
    return c;
}

gfx3d_coverage_t
radeon_gfx3d_point(radeon_t *dev, const radeon_vertex_t *p)
{
    gfx3d_vertex_t   v;
    gfx3d_coverage_t c;

    to_gfx3d(dev, p, &v);
    gfx3d_guard_take(dev->lane.guard);
    c = gfx3d_point(dev->lane.renderer, &dev->r3d.state, &v, 1.0f, dev->r3d.pixel_center);
    gfx3d_guard_drew(dev->lane.guard, &dev->r3d.state, (int) floorf(v.y) - 1, (int) ceilf(v.y) + 1);
    gfx3d_guard_give(dev->lane.guard);
    return c;
}

/* The Z-mask's clear is no draw: the clip window does not bound it.
   Catalyst clears each frame with the last frame's scissored draw still
   in the window and draws the whole frame on it (traces). */
gfx3d_coverage_t
radeon_gfx3d_clear_depth(radeon_t *dev, int left, int top, int right, int bottom)
{
    const depth_format_t *zf = depth_format(dev);
    gfx3d_fill_t          fill;
    uint32_t              off;

    memset(&fill, 0, sizeof(fill));
    fill.left   = left;
    fill.top    = top;
    fill.right  = right;
    fill.bottom = bottom;
    if ((fill.left >= fill.right) || (fill.top >= fill.bottom)
        || !radeon_mc_vram(dev, reg(dev, R3D_RB3D_DEPTHOFFSET) & ~0xfu, &off))
        return (gfx3d_coverage_t) { 0, 0 };
    fill.bytes = zf->bytes;
    fill.value = reg(dev, R3D_RB3D_DEPTHCLEARVALUE) & ((zf->bytes == 2) ? 0xffff : 0xffffffff);
    depth_buffer(dev, &fill.buffer, off, fill.bytes);
    gfx3d_guard_take(dev->lane.guard);
    (void) gfx3d_fill(dev->lane.renderer, &fill);
    gfx3d_guard_filled(dev->lane.guard, &fill);
    gfx3d_guard_give(dev->lane.guard);
    return gfx3d_fill_coverage(&fill);
}

/* RB3D_ZPASS_DATA's count, every draw before it in memory: the pixels
   that passed the depth and stencil tests of the draws counted, gfx3d's
   count of fragments passed, its low 32 bits. */
uint32_t
radeon_gfx3d_zpass(radeon_t *dev)
{
    uint32_t n;

    gfx3d_guard_synchronize(dev->lane.guard);
    gfx3d_guard_take(dev->lane.guard);
    n = (uint32_t) gfx3d_renderer_passed(dev->lane.renderer);
    gfx3d_guard_give(dev->lane.guard);
    return n;
}

/* A write to RB3D_ZPASS_DATA sets the count to the value written in its
   lanes, as the R3xx's ZB_ZPASS_DATA [12] (Mesa writes 0 [11]), and the
   draws after it count. No enable of the chip's count is known; the
   model counts from this write to the next store, which bracket each
   count Mesa reads [11], so that a draw outside a query keeps gfx3d's
   span compilers (modelled: a count read or stored again after a store,
   without a write between, misses the draws after the store). */
void
radeon_gfx3d_set_zpass(radeon_t *dev, uint32_t val, uint32_t mask)
{
    const uint32_t n = radeon_gfx3d_zpass(dev);

    gfx3d_guard_take(dev->lane.guard);
    gfx3d_renderer_set_passed(dev->lane.renderer, (n & ~mask) | (val & mask));
    gfx3d_guard_give(dev->lane.guard);
    dev->r3d.counting = 1;
}

/* A write of addr to RB3D_ZPASS_ADDR: the count, a little-endian dword,
   stored at addr's [31:2] [12], as Mesa reads it back (LE32_TO_CPU)
   [11]; the count holds until the next write to RB3D_ZPASS_DATA. */
void
radeon_gfx3d_store_zpass(radeon_t *dev, uint32_t addr)
{
    const uint32_t n    = radeon_gfx3d_zpass(dev);
    uint8_t        b[4] = { (uint8_t) n, (uint8_t) (n >> 8), (uint8_t) (n >> 16), (uint8_t) (n >> 24) };

    radeon_mc_write(dev, addr & ~3u, b, 4);
    dev->r3d.counting = 0;
}
