/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's 2D engine names and helpers, shared by the 2d block
 *          (rreg_2d.c, matrix rows D1 to D80) and the 2D packet block
 *          (rreg_2dpkt.c, D81 to D158): the 2D registers both draw with,
 *          the DP_GUI_MASTER_CNTL fields, the brush types and the 2D
 *          packet opcodes, as ATI's Mobility M6 Register Reference Guide
 *          (pp. 2-89 to 2-123) and xf86-video-ati's radeon_reg.h name
 *          them, and the coordinate, surface and wait helpers. A 2D
 *          register only one block uses is defined in that block's file.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef RREG_2D_H
#define RREG_2D_H
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers ---- */

#define SRC_X                    0x1414
#define SRC_Y                    0x1418
#define DST_X                    0x141c
#define DST_Y                    0x1420
#define SRC_PITCH_OFFSET         0x1428
#define DST_PITCH_OFFSET         0x142c
#define SRC_Y_X                  0x1434
#define DST_Y_X                  0x1438
#define DST_HEIGHT_WIDTH         0x143c
#define DP_GUI_MASTER_CNTL       0x146c
#define BRUSH_Y_X                0x1474
#define DP_BRUSH_BKGD_CLR        0x1478
#define DP_BRUSH_FRGD_CLR        0x147c
#define CLR_CMP_CNTL             0x15c0 /* then CLR_CMP_CLR_SRC, CLR_CMP_CLR_DST, CLR_CMP_MSK */
#define CLR_CMP_CLR_SRC          0x15c4
#define CLR_CMP_CLR_DST          0x15c8
#define CLR_CMP_MSK              0x15cc
#define DP_SRC_FRGD_CLR          0x15d8
#define DP_SRC_BKGD_CLR          0x15dc
#define SC_LEFT                  0x1640
#define SC_RIGHT                 0x1644
#define SC_TOP                   0x1648
#define SC_BOTTOM                0x164c
#define AUX_SC_CNTL              0x1660 /* DDX 6.9.0; AUX1 at 1664h, AUX2 at 1674h, AUX3 at 1684h: LEFT, RIGHT, TOP, BOTTOM */
#define DP_CNTL                  0x16c0
#define DP_WRITE_MSK             0x16cc
#define DP_CNTL_XDIR_YDIR_YMAJOR 0x16d0
#define DEFAULT_PITCH_OFFSET     0x16e0
#define DEFAULT_SC_BOTTOM_RIGHT  0x16e8
#define SC_TOP_LEFT              0x16ec
#define SC_BOTTOM_RIGHT          0x16f0
#define HOST_DATA0               0x17c0
#define HOST_DATA_LAST           0x17e0

/* DP_GUI_MASTER_CNTL (M6 RRG pp. 2-93 to 2-95; DDX radeon_reg.h) */
#define GMC_SRC_PO      0x00000001u
#define GMC_DST_PO      0x00000002u
#define GMC_SRC_CLIP    0x00000004u
#define GMC_DST_CLIP    0x00000008u
#define GMC_BRUSH(b)    ((u32) (b) << 4)
#define GMC_DST_DT(d)   ((u32) (d) << 8)
#define GMC_SRC_DT(s)   ((u32) (s) << 12) /* 0 mono fg/bg, 1 mono fg/leave, 3 colour */
#define GMC_BYTE_LSB    0x00004000u       /* GMC_BYTE_PIX_ORDER: the leftmost pixel in bit 0 */
#define GMC_DEFAULT_SEL 0x00008000u
#define GMC_ROP(op)     ((u32) (op) << 16)
#define GMC_SRC_MEM     0x02000000u
#define GMC_SRC_HOST    0x03000000u
#define GMC_SRC_DT2     0x08000000u
#define GMC_CMP_DIS     0x10000000u
#define GMC_AUX_DIS     0x20000000u
#define GMC_WRM_DIS     0x40000000u
#define GMC_LD_BRUSH_YX 0x80000000u

/* brush types (GMC [7:4]) */
#define BR_8X8       0
#define BR_8X8_LA    1
#define BR_8X1       2
#define BR_8X1_LA    3
#define BR_1X8       4
#define BR_1X8_LA    5
#define BR_32X1      6
#define BR_32X1_LA   7
#define BR_32X32     8
#define BR_32X32_LA  9
#define BR_8X8_COLOR 10
#define BR_8X1_COLOR 11
#define BR_1X8_COLOR 12
#define BR_SOLID     13
#define BR_SOLID_LN  14
#define BR_NONE      15

/* 2D type-3 opcodes (DDX radeon_reg.h; R128 SDK) */
#define OP_PAINT         0x91
#define OP_BITBLT        0x92
#define OP_SMALLTEXT     0x93
#define OP_HOSTDATA_BLT  0x94
#define OP_POLYLINE      0x95
#define OP_POLYSCANLINES 0x98
#define OP_NEXT_CHAR_GMC 0x99
#define OP_PAINT_MULTI   0x9a
#define OP_BITBLT_MULTI  0x9b
#define OP_TRANS_BITBLT  0x9c
#define OP_NEXT_CHAR     0x19
#define OP_PLY_NEXTSCAN  0x1d
#define OP_SET_SCISSORS  0x1e
#define OP_LOAD_PALETTE  0x2c

/* RB2D_DSTCACHE_MODE as the 2d block found it, read before its first case (rreg_2d.c): the block's engine set-up
   writes 0 there, as radeonfb does, so the 2D packet block's POST check (D125) reads this. */
extern u32 rr_2d_post_dstcache_mode;

/* ---- helpers ---- */

/* x [13:0], y [29:16]: the _Y_X registers' order (M6 RRG p. 2-92), SC_TOP_LEFT's and SC_BOTTOM_RIGHT's, and the
   packets' y << 16 | x positions. */
static inline u32
yx(s32 x, s32 y)
{
    return (((u32) y & 0x3fff) << 16) | ((u32) x & 0x3fff);
}

/* A surface's packed pitch-offset: [21:0] MC offset >> 10, [29:22] pitch / 64, [31:30] tiling (M6 RRG p. 2-91). */
static inline u32
po(rr *r, const rr_surf *s, u32 tile)
{
    return (tile << 30) | ((s->pitch >> 6) << 22) | ((rr_mc(r, s->off) >> 10) & 0x3fffff);
}

/* DP_DATATYPE's destination datatype for a pixel of so many bytes: 2 CI8, 4 RGB565, 5 RGB888, 6 ARGB8888
   (M6 RRG p. 2-117). */
static inline u32
dt_of(u32 bytes)
{
    return bytes == 1 ? 2 : bytes == 2 ? 4
        : bytes == 3                   ? 5
                                       : 6;
}

static inline u32
pxmask(u32 bytes)
{
    return bytes >= 4 ? 0xffffffffu : bytes == 3 ? 0xffffffu
        : bytes == 2                             ? 0xffffu
                                                 : 0xffu;
}

/* The 8x8 mono brush's pixel (x, y) from BRUSH_DATA0-1 d, byte y & 7 a row: on the R100 and RV100 the leftmost pixel
   is bit 0, GMC [14] clear (ATI's XP 2D driver bit-reverses GDI's rows for them, not for the R200; DDX
   RADEONAccelInit: LSB first before the RV200) or set (M6 RRG p. 2-94). */
static inline u32
brush8_bit(const u32 *d, u32 x, u32 y)
{
    return (d[(y >> 2) & 1] >> (8 * (y & 3) + (x & 7))) & 1;
}

/* The CP for a packet case: the ring an earlier block started, or started here when -only left that block out. */
static inline int
ring(rr *r)
{
    if (rr_cp_start(r, 4096))
        return 1;
    rr_skip(r, "CP did not start");
    return 0;
}

/* The ring read, the 2D cache flushed and the engines idle: then video memory holds the result. */
static inline void
settle(rr *r)
{
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    rr_flush_idle(r);
}

#endif
