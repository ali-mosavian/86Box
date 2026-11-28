/*
 *  Copyright (C) 2026  The DOSBox-X Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

/* ATI Mach64 register indices (block I/O dword index; block 1 starts at 0x100) and bit fields.
 * Names follow xf86-video-mach64 atiregs.h. */

#ifndef DOSBOX_MACH64_REGS_H
#define DOSBOX_MACH64_REGS_H

#include <stdint.h>

namespace Mach64
{

enum Reg : uint16_t
{
    CRTC_H_TOTAL_DISP     = 0x00,
    CRTC_H_SYNC_STRT_WID  = 0x01,
    CRTC_V_TOTAL_DISP     = 0x02,
    CRTC_V_SYNC_STRT_WID  = 0x03,
    CRTC_VLINE_CRNT_VLINE = 0x04,
    CRTC_OFF_PITCH        = 0x05,
    CRTC_INT_CNTL         = 0x06,
    CRTC_GEN_CNTL         = 0x07,
    DSP_CONFIG            = 0x08,
    DSP_ON_OFF            = 0x09,
    TIMER_CONFIG          = 0x0A,
    MEM_BUF_CNTL          = 0x0B,
    SHARED_CNTL           = 0x0C,
    MEM_ADDR_CONFIG       = 0x0D,
    CRT_TRAP              = 0x0E,
    I2C_CNTL_0            = 0x0F,
    OVR_CLR               = 0x10,
    OVR_WID_LEFT_RIGHT    = 0x11,
    OVR_WID_TOP_BOTTOM    = 0x12,
    VGA_DSP_CONFIG        = 0x13,
    VGA_DSP_ON_OFF        = 0x14,
    DSP2_CONFIG           = 0x15,
    DSP2_ON_OFF           = 0x16,
    CRTC2_OFF_PITCH       = 0x17,
    CUR_CLR0              = 0x18,
    CUR_CLR1              = 0x19,
    CUR_OFFSET            = 0x1A,
    CUR_HORZ_VERT_POSN    = 0x1B,
    CUR_HORZ_VERT_OFF     = 0x1C,
    TV_OUT_INDEX          = 0x1D,
    GP_IO                 = 0x1E,
    HW_DEBUG              = 0x1F,
    SCRATCH_REG0          = 0x20,
    SCRATCH_REG1          = 0x21,
    SCRATCH_REG2          = 0x22,
    SCRATCH_REG3          = 0x23,
    CLOCK_CNTL            = 0x24,
    CONFIG_STAT64_1       = 0x25,
    CONFIG_STAT64_2       = 0x26,
    TV_OUT_DATA           = 0x27,
    BUS_CNTL              = 0x28,
    LCD_INDEX             = 0x29,
    LCD_DATA              = 0x2A,
    EXT_MEM_CNTL          = 0x2B,
    MEM_CNTL              = 0x2C,
    MEM_VGA_WP_SEL        = 0x2D,
    MEM_VGA_RP_SEL        = 0x2E,
    I2C_CNTL_1            = 0x2F,
    DAC_REGS              = 0x30,
    DAC_CNTL              = 0x31,
    EXT_DAC_REGS          = 0x32,
    VERT_STRETCHING       = 0x33,
    GEN_TEST_CNTL         = 0x34,
    CUSTOM_MACRO_CNTL     = 0x35,
    POWER_MANAGEMENT      = 0x36,
    CONFIG_CNTL           = 0x37,
    CONFIG_CHIP_ID        = 0x38,
    CONFIG_STAT0          = 0x39,
    CONFIG_STAT1          = 0x3A,
    MPP_CONFIG            = 0x3B,
    MPP_STROBE_SEQ        = 0x3C,
    MPP_ADDR              = 0x3D,
    MPP_DATA              = 0x3E,
    TVO_CNTL              = 0x3F,

    DST_OFF_PITCH     = 0x40,
    DST_X             = 0x41,
    DST_Y             = 0x42,
    DST_Y_X           = 0x43,
    DST_WIDTH         = 0x44,
    DST_HEIGHT        = 0x45,
    DST_HEIGHT_WIDTH  = 0x46,
    DST_X_WIDTH       = 0x47,
    DST_BRES_LNTH     = 0x48,
    DST_BRES_ERR      = 0x49,
    DST_BRES_INC      = 0x4A,
    DST_BRES_DEC      = 0x4B,
    DST_CNTL          = 0x4C,
    DST_Y_X_ALIAS     = 0x4D,
    TRAIL_BRES_ERR    = 0x4E,
    TRAIL_BRES_INC    = 0x4F,
    TRAIL_BRES_DEC    = 0x50,
    LEAD_BRES_LNTH    = 0x51,
    Z_OFF_PITCH       = 0x52,
    Z_CNTL            = 0x53,
    ALPHA_TST_CNTL    = 0x54,
    SECONDARY_STW_EXP = 0x56,
    SECONDARY_S_X_INC = 0x57,
    SECONDARY_S_Y_INC = 0x58,
    SECONDARY_S_START = 0x59,
    SECONDARY_W_X_INC = 0x5A,
    SECONDARY_W_Y_INC = 0x5B,
    SECONDARY_W_START = 0x5C,
    SECONDARY_T_X_INC = 0x5D,
    SECONDARY_T_Y_INC = 0x5E,
    SECONDARY_T_START = 0x5F,

    SRC_OFF_PITCH      = 0x60,
    SRC_X              = 0x61,
    SRC_Y              = 0x62,
    SRC_Y_X            = 0x63,
    SRC_WIDTH1         = 0x64,
    SRC_HEIGHT1        = 0x65,
    SRC_HEIGHT1_WIDTH1 = 0x66,
    SRC_X_START        = 0x67,
    SRC_Y_START        = 0x68,
    SRC_Y_X_START      = 0x69,
    SRC_WIDTH2         = 0x6A,
    SRC_HEIGHT2        = 0x6B,
    SRC_HEIGHT2_WIDTH2 = 0x6C,
    SRC_CNTL           = 0x6D,

    TEX_0_OFF         = 0x70,
    TEX_10_OFF        = 0x7A,
    S_Y_INC_ALIAS     = 0x7B,
    RED_X_INC_ALIAS   = 0x7C,
    GREEN_X_INC_ALIAS = 0x7D,
    SCALE_VACC        = 0x7E,
    SCALE_3D_CNTL     = 0x7F,

    /* the scaler's names for 3D registers */
    SCALE_OFF     = TEX_0_OFF,
    SCALE_WIDTH   = 0x77,
    SCALE_HEIGHT  = 0x78,
    SCALE_PITCH   = S_Y_INC_ALIAS,
    SCALE_X_INC   = RED_X_INC_ALIAS,
    SCALE_Y_INC   = GREEN_X_INC_ALIAS,
    SCALE_HACC    = 0xF2, /* RED_START */

    HOST_DATA0       = 0x80,
    HOST_DATAF       = 0x8F,
    HOST_CNTL        = 0x90,
    BM_HOSTDATA      = 0x91,
    BM_ADDR          = 0x92,
    BM_GUI_TABLE_CMD = 0x93,

    PAT_REG0 = 0xA0,
    PAT_REG1 = 0xA1,
    PAT_CNTL = 0xA2,

    SC_LEFT            = 0xA8,
    SC_RIGHT           = 0xA9,
    SC_LEFT_RIGHT      = 0xAA,
    SC_TOP             = 0xAB,
    SC_BOTTOM          = 0xAC,
    SC_TOP_BOTTOM      = 0xAD,
    USR1_DST_OFF_PITCH = 0xAE,
    USR2_DST_OFF_PITCH = 0xAF,

    DP_BKGD_CLR        = 0xB0,
    DP_FRGD_CLR        = 0xB1,
    DP_WRITE_MASK      = 0xB2,
    DP_CHAIN_MASK      = 0xB3,
    DP_PIX_WIDTH       = 0xB4,
    DP_MIX             = 0xB5,
    DP_SRC             = 0xB6,
    DP_FRGD_CLR_MIX    = 0xB7,
    DP_FRGD_BKGD_CLR   = 0xB8,
    DST_X_Y            = 0xBA,
    DST_WIDTH_HEIGHT   = 0xBB,
    USR_DST_PITCH      = 0xBC,
    DP_SET_GUI_ENGINE2 = 0xBE,
    DP_SET_GUI_ENGINE  = 0xBF,

    CLR_CMP_CLR       = 0xC0,
    CLR_CMP_MSK       = 0xC1,
    CLR_CMP_CNTL      = 0xC2,
    FIFO_STAT         = 0xC4,
    CONTEXT_MASK      = 0xC8,
    CONTEXT_LOAD_CNTL = 0xCB,
    GUI_TRAJ_CNTL     = 0xCC,
    GUI_STAT          = 0xCE,

    /* 0xD0-0xDB: the Rage Pro names; the 3D Rage has quadratic S/T interpolators there */
    TEX_PALETTE_INDEX       = 0xD0,
    S_X_INC2                = 0xD0,
    STW_EXP                 = 0xD1,
    S_Y_INC2                = 0xD1,
    LOG_MAX_INC             = 0xD2,
    S_XY_INC2               = 0xD2,
    S_X_INC                 = 0xD3,
    S_XINC_START            = 0xD3,
    S_Y_INC                 = 0xD4,
    S_START                 = 0xD5,
    W_X_INC                 = 0xD6,
    T_X_INC2                = 0xD6,
    W_Y_INC                 = 0xD7,
    T_Y_INC2                = 0xD7,
    W_START                 = 0xD8,
    T_XY_INC2               = 0xD8,
    T_X_INC                 = 0xD9,
    T_XINC_START            = 0xD9,
    T_Y_INC                 = 0xDA,
    T_START                 = 0xDB,
    TEX_SIZE_PITCH          = 0xDC,
    TEX_CNTL                = 0xDD,
    SECONDARY_TEX_OFFSET    = 0xDE,
    TEX_PALETTE             = 0xDF,
    SCALE_PITCH_BOTH        = 0xE0,
    SECONDARY_SCALE_OFF_ACC = 0xE1,
    SCALE_OFF_ACC           = 0xE2,
    SCALE_DST_Y_X           = 0xE3,
    COMPOSITE_SHADOW_ID     = 0xE6,
    SPECULAR_RED_X_INC      = 0xE7,
    SPECULAR_RED_Y_INC      = 0xE8,
    SPECULAR_RED_START      = 0xE9,
    SPECULAR_GREEN_X_INC    = 0xEA,
    SPECULAR_GREEN_Y_INC    = 0xEB,
    SPECULAR_GREEN_START    = 0xEC,
    SPECULAR_BLUE_X_INC     = 0xED,
    SPECULAR_BLUE_Y_INC     = 0xEE,
    SPECULAR_BLUE_START     = 0xEF,
    RED_X_INC               = 0xF0,
    RED_Y_INC               = 0xF1,
    RED_START               = 0xF2,
    GREEN_X_INC             = 0xF3,
    GREEN_Y_INC             = 0xF4,
    GREEN_START             = 0xF5,
    BLUE_X_INC              = 0xF6,
    BLUE_Y_INC              = 0xF7,
    BLUE_START              = 0xF8,
    Z_X_INC                 = 0xF9,
    Z_Y_INC                 = 0xFA,
    Z_START                 = 0xFB,
    ALPHA_FOG_X_INC         = 0xFC,
    ALPHA_FOG_Y_INC         = 0xFD,
    ALPHA_FOG_START         = 0xFE,

    /* block 1 */
    OVERLAY_Y_X_START        = 0x100,
    OVERLAY_Y_X_END          = 0x101,
    OVERLAY_VIDEO_KEY_CLR    = 0x102,
    OVERLAY_VIDEO_KEY_MSK    = 0x103,
    OVERLAY_GRAPHICS_KEY_CLR = 0x104,
    OVERLAY_GRAPHICS_KEY_MSK = 0x105,
    OVERLAY_KEY_CNTL         = 0x106,
    OVERLAY_SCALE_INC        = 0x108,
    OVERLAY_SCALE_CNTL       = 0x109,
    SCALER_HEIGHT_WIDTH      = 0x10A,
    SCALER_TEST              = 0x10B,
    SCALER_THRESHOLD         = 0x10C,
    SCALER_BUF0_OFFSET       = 0x10D,
    SCALER_BUF1_OFFSET       = 0x10E,
    SCALER_BUF_PITCH         = 0x10F,
    VIDEO_FORMAT             = 0x112,
    CAPTURE_CONFIG           = 0x114,
    TRIG_CNTL                = 0x115,
    OVERLAY_EXCLUSIVE_HORZ   = 0x116,
    OVERLAY_EXCLUSIVE_VERT   = 0x117,
    AGP_BASE                 = 0x152,
    AGP_CNTL                 = 0x153,
    SCALER_COLOUR_CNTL       = 0x154,
    SCALER_H_COEFF0          = 0x155,
    SCALER_H_COEFF4          = 0x159,
    GUI_CMDFIFO_DEBUG        = 0x15C,
    GUI_CMDFIFO_DATA         = 0x15D,
    GUI_CNTL                 = 0x15E,
    BM_FRAME_BUF_OFFSET      = 0x160,
    BM_SYSTEM_MEM_ADDR       = 0x161,
    BM_COMMAND               = 0x162,
    BM_STATUS                = 0x163,
    BM_GUI_TABLE             = 0x16E,
    BM_SYSTEM_TABLE          = 0x16F,
    SCALER_BUF0_OFFSET_U     = 0x175,
    SCALER_BUF0_OFFSET_V     = 0x176,
    SCALER_BUF1_OFFSET_U     = 0x177,
    SCALER_BUF1_OFFSET_V     = 0x178,
    VERTEX_1_S               = 0x190,
    VERTEX_1_T               = 0x191,
    VERTEX_1_W               = 0x192,
    VERTEX_1_SPEC_ARGB       = 0x193,
    VERTEX_1_Z               = 0x194,
    VERTEX_1_ARGB            = 0x195,
    VERTEX_1_X_Y             = 0x196,
    ONE_OVER_AREA            = 0x197,
    VERTEX_2_S               = 0x198,
    VERTEX_3_S               = 0x1A0,
    VERTEX_3_SECONDARY_S     = 0x1A8,
    VERTEX_3_SECONDARY_T     = 0x1A9,
    VERTEX_3_SECONDARY_W     = 0x1AA,
    ONE_OVER_AREA_UC         = 0x1C0,
    SETUP_CNTL               = 0x1C1,
    VERTEX_1_SECONDARY_S     = 0x1CA,
    VERTEX_2_SECONDARY_W     = 0x1CF,

    REG_COUNT = 0x200
};

/* DP_PIX_WIDTH field values */
enum PixWidth : uint8_t
{
    PIX_WIDTH_1BPP        = 0,
    PIX_WIDTH_4BPP        = 1,
    PIX_WIDTH_8BPP        = 2,
    PIX_WIDTH_15BPP       = 3,
    PIX_WIDTH_16BPP       = 4,
    PIX_WIDTH_24BPP       = 5,
    PIX_WIDTH_32BPP       = 6,
    PIX_WIDTH_8BPP_RGB332 = 7
};

/* DP_SRC colour sources */
enum ColorSource : uint8_t
{
    SRC_BKGD_COLOR = 0,
    SRC_FRGD_COLOR = 1,
    SRC_HOST_DATA  = 2,
    SRC_BLIT       = 3,
    SRC_PATTERN    = 4,
    SRC_SCALER_3D  = 5
};

/* DP_SRC monochrome sources */
enum MonoSource : uint8_t
{
    MONO_SRC_ONE     = 0,
    MONO_SRC_PATTERN = 1,
    MONO_SRC_HOST    = 2,
    MONO_SRC_BLIT    = 3
};

const uint32_t DST_X_DIR              = 1u << 0;
const uint32_t DST_Y_DIR              = 1u << 1;
const uint32_t DST_Y_MAJOR            = 1u << 2;
const uint32_t DST_X_TILE             = 1u << 3;
const uint32_t DST_Y_TILE             = 1u << 4;
const uint32_t DST_LAST_PEL           = 1u << 5;
const uint32_t DST_POLYGON_EN         = 1u << 6;
const uint32_t DST_24_ROT_EN          = 1u << 7;
const uint32_t DST_24_ROT_SHIFT       = 8;        /* 3-bit start rotation */
const uint32_t DST_BRES_SIGN          = 1u << 11; /* DST_BRES_ZERO on the CT */
const uint32_t DST_POLYGON_RTEDGE_DIS = 1u << 12;
const uint32_t TRAIL_X_DIR            = 1u << 13;
const uint32_t TRAP_FILL_DIR          = 1u << 14;
const uint32_t TRAIL_BRES_SIGN        = 1u << 15;
const uint32_t BRES_SIGN_AUTO         = 1u << 17;

/* DST_BRES_LNTH */
const uint32_t DRAW_TRAP = 1u << 15;
const uint32_t LINE_DIS  = 1u << 31;

const uint32_t SRC_PATT_EN            = 1u << 0;
const uint32_t SRC_PATT_ROT_EN        = 1u << 1;
const uint32_t SRC_LINEAR_EN          = 1u << 2;
const uint32_t SRC_BYTE_ALIGN         = 1u << 3;
const uint32_t SRC_LINE_X_DIR         = 1u << 4;
const uint32_t SRC_8X8X8_BRUSH        = 1u << 5;
const uint32_t FAST_FILL_EN           = 1u << 6;
const uint32_t SRC_TRACK_DST          = 1u << 7;
const uint32_t BUS_MASTER_EN          = 1u << 8;
const uint32_t BUS_MASTER_SYNC        = 1u << 9;
const uint32_t BUS_MASTER_OP_SHIFT    = 10;
const uint32_t BM_OP_SYSTEM_TO_REG    = 3;
const uint32_t SRC_8X8X8_BRUSH_LOADED = 1u << 12;

const uint32_t HOST_BYTE_ALIGN    = 1u << 0;
const uint32_t HOST_BIG_ENDIAN_EN = 1u << 1;

const uint32_t PAT_MONO_EN    = 1u << 0;
const uint32_t PAT_CLR_4x2_EN = 1u << 1;
const uint32_t PAT_CLR_8x1_EN = 1u << 2;

const uint32_t DP_BYTE_PIX_ORDER = 1u << 24;

const uint32_t CLR_CMP_SRC_2D    = 1u << 24;
const uint32_t CLR_CMP_SRC_SHIFT = 24;
const uint32_t CLR_CMP_SRC_TEXEL = 2;
const uint32_t CLR_CMP_FCN_EQUAL = 5;

/* SCALE_3D_CNTL */
const uint32_t SCALE_DITHER_EN      = 1u << 2;
const uint32_t SCALE_3D_FCN_SHIFT   = 6;
const uint32_t SCALE_3D_FCN_SCALE   = 1;
const uint32_t SCALE_3D_FCN_TEXTURE = 2;
const uint32_t SCALE_PIX_REP        = 1u << 8;
const uint32_t APPLE_YUV_MODE       = 1u << 10; /* signed U and V */
const uint32_t ALPHA_FOG_EN_SHIFT   = 11;
const uint32_t ALPHA_FOG_EN_BLEND   = 1;
const uint32_t ALPHA_FOG_EN_FOG     = 2;
const uint32_t ALPHA_BLEND_SAT      = 1u << 13; /* Rage Pro */
const uint32_t ALPHA_BLND_SRC_SHIFT = 16;
const uint32_t ALPHA_BLND_DST_SHIFT = 19;
const uint32_t TEX_LIGHT_FCN_SHIFT  = 22;
const uint32_t MIP_MAP_DISABLE      = 1u << 24;
const uint32_t BILINEAR_TEX_EN      = 1u << 25;
const uint32_t TEX_BLEND_FCN_SHIFT  = 26;
const uint32_t TEX_MAP_AEN          = 1u << 30;

/* Z_CNTL */
const uint32_t Z_EN         = 1u << 0;
const uint32_t Z_TEST_SHIFT = 4;
const uint32_t Z_MASK_EN    = 1u << 8;

/* ALPHA_TST_CNTL */
const uint32_t ALPHA_TEST_EN     = 1u << 0;
const uint32_t ALPHA_TEST_SHIFT  = 4;
const uint32_t REF_ALPHA_SHIFT   = 16;
const uint32_t SPECULAR_LIGHT_EN = 1u << 31;

/* TEX_CNTL */
const uint32_t TEXTURE_CLAMP_S = 1u << 17;
const uint32_t TEXTURE_CLAMP_T = 1u << 18;
const uint32_t TEX_ST_DIRECT   = 1u << 19;

/* SETUP_CNTL */
const uint32_t DONT_START_TRI   = 1u << 0;
const uint32_t DONT_START_ANY   = 1u << 2;
const uint32_t FLAT_SHADE_SHIFT = 3;

/* GUI_STAT */
const uint32_t GUI_ACTIVE     = 1u << 0;
const uint32_t GUI_FIFO_SHIFT = 16; /* free command FIFO entries */

/* GUI_CNTL, Rage Pro and later */
const uint32_t CMDFIFO_SIZE_MASK = 3u; /* 192, 128 or 64 entries */
const uint32_t CMDFIFO_SIZE_128  = 1u;

/* CRTC_GEN_CNTL */
const uint32_t CRTC_DBL_SCAN_EN     = 1u << 0;
const uint32_t CRTC_INTERLACE_EN    = 1u << 1;
const uint32_t CRTC_HSYNC_DIS       = 1u << 2;
const uint32_t CRTC_VSYNC_DIS       = 1u << 3;
const uint32_t CRTC_CSYNC_EN        = 1u << 4;
const uint32_t CRTC_PIX_BY_2_EN     = 1u << 5;
const uint32_t CRTC_DISPLAY_DIS     = 1u << 6;
const uint32_t CRTC_VGA_XOVERSCAN   = 1u << 7;
const uint32_t CRTC_PIX_WIDTH_SHIFT = 8;
const uint32_t CRTC_BYTE_PIX_ORDER  = 1u << 11;
const uint32_t CRTC_FIFO_LWM_SHIFT  = 16;
const uint32_t CRTC_LOCK_REGS       = 1u << 22;
const uint32_t CRTC_EXT_DISP_EN     = 1u << 24;
const uint32_t CRTC_EN              = 1u << 25;
const uint32_t CRTC_DISP_REQ_EN     = 1u << 26;
const uint32_t CRTC_VGA_LINEAR      = 1u << 27;
const uint32_t CRTC_VSYNC_FALL_EDGE = 1u << 28;
const uint32_t CRTC_VGA_TEXT_132    = 1u << 29;
const uint32_t CRTC_CNT_EN          = 1u << 30;
const uint32_t CRTC_CUR_B_TEST      = 1u << 31;

/* GEN_TEST_CNTL */
const uint32_t GEN_CUR_EN        = 1u << 7;
const uint32_t GUI_ENGINE_ENABLE = 1u << 8;

/* CRTC_INT_CNTL: each interrupt bit sits one above its enable and is cleared by writing 1 */
const uint32_t CRTC_VBLANK          = 1u << 0;
const uint32_t CRTC_VBLANK_INT_EN   = 1u << 1;
const uint32_t CRTC_VBLANK_INT      = 1u << 2;
const uint32_t CRTC_VLINE_INT_EN    = 1u << 3;
const uint32_t CRTC_VLINE_INT       = 1u << 4;
const uint32_t CRTC_VLINE_SYNC      = 1u << 5;
const uint32_t CRTC_FRAME           = 1u << 6;
const uint32_t OVERLAY_EOF_INT_EN   = 1u << 20;
const uint32_t OVERLAY_EOF_INT      = 1u << 21;
const uint32_t BUSMASTER_EOL_INT_EN = 1u << 24;
const uint32_t BUSMASTER_EOL_INT    = 1u << 25;
const uint32_t CRTC_INT_ENS         = 0x2555528Au;
const uint32_t CRTC_INT_ACKS        = 0xCAAAA514u;

/* OVERLAY_Y_X_START and _END */
const uint32_t OVERLAY_Y_X_LOCK = 1u << 31;

/* OVERLAY_SCALE_CNTL */
const uint32_t SCALE_PIX_EXPAND = 1u << 0;
const uint32_t SCALE_Y2R_TEMP   = 1u << 1;
const uint32_t SCALE_HORZ_MODE  = 1u << 2;
const uint32_t SCALE_VERT_MODE  = 1u << 3;
const uint32_t SCALE_SIGNED_UV  = 1u << 4;
const uint32_t SCALE_BANDWIDTH  = 1u << 26;
const uint32_t OVERLAY_EN       = 1u << 30;
const uint32_t SCALE_EN         = 1u << 31;

/* SCALER_THRESHOLD */
const uint32_t SCALER_SOURCE_LINE_MASK = 0x3FFu;

/* VIDEO_FORMAT */
const uint32_t SCALER_IN_SHIFT = 16;

/* CAPTURE_CONFIG */
const uint32_t SCALER_BUF_MODE = 1u << 28;
const uint32_t SCALER_BUF_NEXT = 1u << 29;

/* TRIG_CNTL */
const uint32_t OVL_CUR_BUF    = 1u << 5;
const uint32_t OVL_BUF_STATUS = 1u << 6;
const uint32_t CAPTURE_EN     = 1u << 31;

/* BUS_CNTL */
const uint32_t BUS_APER_REG_DIS = 1u << 4;
const uint32_t BUS_MASTER_DIS   = 1u << 6;
const uint32_t BUS_ROM_DIS      = 1u << 12;
const uint32_t BUS_EXT_REG_EN   = 1u << 27;

/* CONFIG_CNTL */
const uint32_t MEM_AP_SIZE_MASK  = 3u;
const uint32_t MEM_AP_SIZE_8MB   = 2u; /* two 8 MB halves on the CT and later */
const uint32_t CFG_MEM_VGA_AP_EN = 1u << 2;
const uint32_t MEM_AP_LOC_SHIFT  = 4;
const uint32_t MEM_AP_LOC_MASK   = 0x3FFu << MEM_AP_LOC_SHIFT;

/* DAC_CNTL */
const uint32_t DAC_CMP_OUTPUT = 1u << 7;
const uint32_t DAC_8BIT_EN    = 1u << 8;
const uint32_t DAC_VGA_ADR_EN = 1u << 13;
const uint32_t DAC_TYPE_MASK  = 7u << 16;

/* MEM_CNTL, GX and CT */
const uint32_t MEM_BNDRY_SHIFT = 16;
const uint32_t MEM_BNDRY_EN    = 1u << 18;

} // namespace Mach64

#endif
