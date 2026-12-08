/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon: the 2D GUI engine they share
 *          (vid_ati_2d.c), its registers, its state and the chip
 *          descriptor through which each chip's engine differs.
 *
 *          The R100 keeps the Rage 128's 2D block: its register
 *          offsets, the DP_GUI_MASTER_CNTL layout, the brushes, the ROP3
 *          and the color compare, and the CCE's 2D packets [1][2]. The
 *          chips differ in how a surface's pitch, offset and tiling are
 *          given and reached, in when the defaults GMC bits 0 to 3 name
 *          take effect, in whether a scissor's bottom-right corner is
 *          drawn, and in the engine's other blocks a 2D operation must
 *          wait for. Each chip says so in its ati_2d_chip_t.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000.
 *
 *          [2] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: the 2D block
 *              (pp. 2-87 to 2-121).
 *
 * Authors: skiretic, Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_ATI_2D_H
#define VIDEO_ATI_2D_H

#include <stdint.h>
#include <86box/gfx3d.h>

/* Registers both chips decode alike [1][2]. The packed coordinates hold
   y in [29:16] and x in [13:0], signed; the _X_Y forms the other way
   round. A write to a size register starts a draw with the state
   already loaded. */
#define ATI_2D_DST_WIDTH                0x140c
#define ATI_2D_DST_HEIGHT               0x1410
#define ATI_2D_SRC_X                    0x1414
#define ATI_2D_SRC_Y                    0x1418
#define ATI_2D_DST_X                    0x141c
#define ATI_2D_DST_Y                    0x1420
#define ATI_2D_SRC_PITCH_OFFSET         0x1428 /* the chip decodes it (ati_2d_chip_t pitch_offset) */
#define ATI_2D_DST_PITCH_OFFSET         0x142c
#define ATI_2D_SRC_Y_X                  0x1434
#define ATI_2D_DST_Y_X                  0x1438
#define ATI_2D_DST_HEIGHT_WIDTH         0x143c /* h << 16 | w, starts the op (the X drivers' copies) */
#define ATI_2D_DST_HEIGHT_WIDTH_8       0x158c /* h << 24 | w << 16, 8 bits each, starts the op */
#define ATI_2D_DP_GUI_MASTER_CNTL       0x146c
#define ATI_2D_BRUSH_Y_X                0x1474 /* x [4:0], y [12:8], the line pattern's start [20:16] */
#define ATI_2D_DP_BRUSH_BKGD_CLR        0x1478
#define ATI_2D_DP_BRUSH_FRGD_CLR        0x147c
#define ATI_2D_BRUSH_DATA0              0x1480 /* BRUSH_DATA0 to BRUSH_DATA63 */
#define ATI_2D_DST_WIDTH_X              0x1588 /* x and width; starts the op */
#define ATI_2D_SRC_X_Y                  0x1590
#define ATI_2D_DST_X_Y                  0x1594
#define ATI_2D_DST_WIDTH_HEIGHT         0x1598 /* w << 16 | h, starts the op (the X drivers' fills) */
#define ATI_2D_DST_WIDTH_X_INCY         0x159c /* as DST_WIDTH_X, then y += height */
#define ATI_2D_DST_HEIGHT_Y             0x15a0 /* y and height; starts the op */
#define ATI_2D_DST_WIDTH_BW             0x15b4 /* a block-write fill's width; starts the op */
#define ATI_2D_CLR_CMP_CNTL             0x15c0
#define ATI_2D_CLR_CMP_CLR_SRC          0x15c4
#define ATI_2D_CLR_CMP_CLR_DST          0x15c8
#define ATI_2D_CLR_CMP_MASK             0x15cc /* CLR_CMP_MSK */
#define ATI_2D_DP_SRC_FRGD_CLR          0x15d8
#define ATI_2D_DP_SRC_BKGD_CLR          0x15dc
#define ATI_2D_DST_BRES_ERR             0x1628 /* [19:0] signed error term */
#define ATI_2D_DST_BRES_INC             0x162c /* [19:0] signed */
#define ATI_2D_DST_BRES_DEC             0x1630 /* [19:0] signed */
#define ATI_2D_DST_BRES_LNTH            0x1634 /* [13:0] length in pixels; starts the line */
#define ATI_2D_SC_LEFT                  0x1640
#define ATI_2D_SC_RIGHT                 0x1644
#define ATI_2D_SC_TOP                   0x1648
#define ATI_2D_SC_BOTTOM                0x164c
#define ATI_2D_SRC_SC_RIGHT             0x1654
#define ATI_2D_SRC_SC_BOTTOM            0x165c
#define ATI_2D_AUX_SC_CNTL              0x1660
#define ATI_2D_AUX1_SC_LEFT             0x1664 /* AUX1 right, top, bottom at 0x1668-0x1670 */
#define ATI_2D_AUX3_SC_BOTTOM           0x1690 /* AUX2 block 0x1674-0x1680, AUX3 0x1684-0x1690 */
#define ATI_2D_DP_CNTL                  0x16c0
#define ATI_2D_DP_DATATYPE              0x16c4
#define ATI_2D_DP_MIX                   0x16c8
#define ATI_2D_DP_WRITE_MASK            0x16cc
#define ATI_2D_DP_CNTL_XDIR_YDIR_YMAJOR 0x16d0 /* line direction and major axis */
#define ATI_2D_DEFAULT_SC_BOTTOM_RIGHT  0x16e8
#define ATI_2D_SC_TOP_LEFT              0x16ec
#define ATI_2D_SC_BOTTOM_RIGHT          0x16f0
#define ATI_2D_SRC_SC_BOTTOM_RIGHT      0x16f4 /* right [13:0], bottom [29:16] */
#define ATI_2D_HOST_DATA0               0x17c0
#define ATI_2D_HOST_DATA7               0x17dc
#define ATI_2D_HOST_DATA_LAST           0x17e0 /* the last dword of an op's host data */

/* The auxiliary scissors' enables: AUX1_SC_ENB, AUX2_SC_ENB and
   AUX3_SC_ENB, bits 0, 2 and 4 of AUX_SC_CNTL; each enable's mode bit
   above it, 0 additive and 1 subtractive. */
#define ATI_2D_AUX_SC_ENB_MASK 0x15u

/* DP_DATATYPE's HOST_BIG_ENDIAN_EN: host data in big-endian pixels. */
#define ATI_2D_DP_HOST_BIG_ENDIAN_EN (1u << 29)

/* DP_CNTL. */
#define ATI_2D_DP_CNTL_DST_X_DIR    (1u << 0)  /* 1 = left to right */
#define ATI_2D_DP_CNTL_DST_Y_DIR    (1u << 1)  /* 1 = top to bottom */
#define ATI_2D_DP_CNTL_DST_Y_MAJOR  (1u << 2)  /* 1 = Y-major Bresenham line */
#define ATI_2D_DP_CNTL_DST_X_TILE   (1u << 3)  /* rectangular tiling in X: DST_X moves on by the width drawn */
#define ATI_2D_DP_CNTL_DST_Y_TILE   (1u << 4)  /* rectangular tiling in Y: DST_Y moves on by the height drawn */
#define ATI_2D_DP_CNTL_DST_LAST_PEL (1u << 5)  /* 1 = draw a line's last pixel */
#define ATI_2D_DP_CNTL_POLY_LINE    (1u << 15) /* 1 = not the last line of a polyline */

/* DP_CNTL_XDIR_YDIR_YMAJOR: DP_CNTL [2:0] at other places. */
#define ATI_2D_DP_LINE_Y_MAJOR (1u << 2)
#define ATI_2D_DP_LINE_Y_DIR   (1u << 15)
#define ATI_2D_DP_LINE_X_DIR   (1u << 31)

/* DP_GUI_MASTER_CNTL. Bits 0 to 3 clear name the defaults: the source and
   destination surfaces DEFAULT_* give, the source scissor's and the
   destination scissor's bottom-right DEFAULT_SC_BOTTOM_RIGHT, the
   destination's top-left 0. */
#define ATI_2D_GMC_SRC_PITCH_OFFSET_LEAVE (1u << 0)
#define ATI_2D_GMC_DST_PITCH_OFFSET_LEAVE (1u << 1)
#define ATI_2D_GMC_SRC_CLIP_LEAVE         (1u << 2)
#define ATI_2D_GMC_DST_CLIP_LEAVE         (1u << 3)
#define ATI_2D_GMC_BRUSH_TYPE(g)          (((g) >> 4) & 0xf) /* 13 = solid, foreground color */
#define ATI_2D_GMC_DST_DATATYPE(g)        (((g) >> 8) & 0xf)
#define ATI_2D_GMC_SRC_DATATYPE(g)        (((g) >> 12) & 0x3) /* 0 and 1 mono, 3 color; bits 1:0 where bit 27 is 2 */
#define ATI_2D_GMC_ROP3(g)                (((g) >> 16) & 0xff)
#define ATI_2D_GMC_SRC_SOURCE(g)          (((g) >> 24) & 0x7) /* 2 memory, 3 and 4 host data */
#define ATI_2D_GMC_3D_FCN_EN              (1u << 27)          /* the Rage 128's; the R100's GMC_SRC_DATATYPE2 */
#define ATI_2D_GMC_CLR_CMP_CNTL_DIS       (1u << 28)
#define ATI_2D_GMC_AUX_CLIP_DIS           (1u << 29)
#define ATI_2D_GMC_WR_MSK_DIS             (1u << 30)
#define ATI_2D_GMC_LD_BRUSH_Y_X           (1u << 31) /* packets only: a BRUSH_Y_X dword follows the brush data */

/* The CCE's 2D packets; 0x11 to 0x1c are the forms of 0x91 to 0x9c
   without the GUI_CONTROL dword, drawn with the latched state. */
/* Source datatypes, DP_DATATYPE's DP_SRC_DATATYPE: 0 and 1 mono (2,
   reserved, read as mono), 3 the destination's pixels; with a chip's
   source CLUT bit 2 too, 5 8 bpp pixels translated through it, 6 32 bpp
   pixels through it as a gamma ramp, 7 the 64-bit Obuffer and 4 a
   reserved 4 bpp translation (M6 RRG: DP_DATATYPE, p. 2-117; AMD
   "Radeon R5xx Acceleration" v1.5, DP_GUI_MASTER_CNTL SRC_TYPE). */
#define ATI_2D_SRC_DT_COLOR    3
#define ATI_2D_SRC_DT_CLUT8    5

#define ATI_2D_OP_HOSTROW      0x19
#define ATI_2D_OP_PAINT        0x91
#define ATI_2D_OP_BITBLT       0x92
#define ATI_2D_OP_SMALLTEXT    0x93
#define ATI_2D_OP_HOSTDATA     0x94
#define ATI_2D_OP_POLYLINE     0x95
#define ATI_2D_OP_SPANLIST     0x98
#define ATI_2D_OP_NEXT_CHAR    0x99
#define ATI_2D_OP_PAINT_MULTI  0x9a
#define ATI_2D_OP_BITBLT_MULTI 0x9b
#define ATI_2D_OP_TRANS_BITBLT 0x9c
#define ATI_2D_OP_PLY_NEXTSCAN 0x1d
#define ATI_2D_OP_SET_SCISSORS 0x1e

typedef struct ati_2d_t ati_2d_t;

/* A surface an op draws on or reads: its base in the chip's engine
   address space and its pitch as the chip keeps it, its tiling with it;
   the chip's ops decode both. */
typedef struct ati_2d_surface_t {
    uint32_t offset;
    uint32_t pitch;
} ati_2d_surface_t;

typedef enum ati_2d_side_t {
    ATI_2D_DST,
    ATI_2D_SRC
} ati_2d_side_t;

/* A surface window of an op as gfx3d draws it: in place, or a copy the
   chip staged in memory of its own, written back when the op is done. */
typedef struct ati_2d_window_t {
    gfx3d_surface_t surface;
    gfx3d_memory_t  memory; /* a window's memory of its own */
    void           *stage;  /* the chip's staging; NULL: nothing to write back */
} ati_2d_window_t;

/* How a chip's engine differs. Every op gets the engine; the chip's
   device is its priv. */
typedef struct ati_2d_chip_t {
    /* GMC bits 0 to 3 clear select the defaults as an op uses them (the
       R100 [2]), rather than gmc_written loading them into the latches
       when the GMC is written (the Rage 128 [1]). */
    int defaults_at_use;
    /* A scissor's bottom-right corner lies outside it (the R100), rather
       than inside (the Rage 128). */
    int scissor_exclusive;
    /* Color compare functions 4 and 5 swapped: 4 draws where the color
       differs from its key and 5 where it equals it (the R100: ATI's
       radeon.h names 4 COMPARE_SRC_NOT_EQUAL, and ATI's XP drivers and the
       DDX key transparent blits with 4), rather than the RRG's way round
       (the Rage 128, whose Windows 2000 driver keys with 5). */
    int clr_cmp_4_unequal;
    /* Host data passes through a ring of eight dwords kept from op to
       op: dword i of an op is slot i mod 8, and an op that HOST_DATA_LAST
       ends short takes the rest from the slots as they stand (the R100:
       ati-tests' host_data_256_bit_buffer fixture), rather than drawing
       what came (the Rage 128: not measured). */
    int hostdata_ring;
    /* Brush type 14 is a solid foreground, in a packet one dword as 13
       (the R100: M6 RRG p. 2-94, "solid color for lines (use frgd)";
       AMD R5xx Acceleration 6.2.2, BRUSH_TYPE), rather than reserved, its
       packet rejected (the Rage 128: SDK Table F-2). */
    int brush_14_solid;
    /* The 8x8 mono brush (types 0 and 1) takes its leftmost pixel from
       bit 0 of each row, GMC_BYTE_PIX_ORDER clear or set (the R100 and
       RV100: ATI's XP 2D driver draws it with the bit clear and
       bit-reverses GDI's rows for them, and the DDX flags the bits LSB
       first before the RV200, RADEONAccelInit), rather than as the bit
       says (the Rage 128; the M6 RRG's rule, p. 2-94). */
    int brush_8x8_lsb_first;
    /* A dword written to HOST_DATA0-7 or HOST_DATA_LAST as the chip's
       byte swap for a big-endian host leaves it; NULL: as written. */
    uint32_t (*host_word)(ati_2d_t *e, uint32_t val);
    /* Decodes a SRC_PITCH_OFFSET or DST_PITCH_OFFSET value into the side's
       surface. */
    void (*pitch_offset)(ati_2d_t *e, ati_2d_side_t side, uint32_t val);
    /* The window of surface s over columns x0 to x1 and rows y0 to y1
       (inclusive, clipped) at bpp bytes a pixel; 0 when the op cannot be
       drawn there. */
    int (*window)(ati_2d_t *e, ati_2d_side_t side, const ati_2d_surface_t *s, int bpp, gfx3d_format_t format,
                  int x0, int y0, int x1, int y1, ati_2d_window_t *w);
    /* A window's staging, written back after the op drew, or dropped
       when it did not. */
    void (*commit)(ati_2d_t *e, ati_2d_window_t *w);
    void (*release)(ati_2d_t *e, ati_2d_window_t *w);
    /* Draw through the chip's lane. */
    void (*blit)(ati_2d_t *e, const gfx3d_blit_t *op);
    void (*blit_line)(ati_2d_t *e, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                      gfx3d_line_pattern_t *pattern);
    /* A DP_GUI_MASTER_CNTL value was written; NULL: nothing more. */
    void (*gmc_written)(ati_2d_t *e, uint32_t gmc);
    /* Before an op a register write starts: what must be drawn first;
       NULL: nothing. */
    void (*flush)(ati_2d_t *e);
    /* An op a register write started took this many engine clocks; NULL:
       no time. */
    void (*charge)(ati_2d_t *e, double clocks);
    /* A fill from the 3D/scaler pipe, which GMC_3D_FCN_EN selects for an
       op a register write starts; NULL: the bit has no such meaning. */
    void (*pipe_fill)(ati_2d_t *e, int x, int y, int w, int h);
    /* The source CLUT, the R100's: its 256 entries, in the destination
       format, that source datatype 5 translates 8 bpp pixels through.
       GMC bit 27 is then GMC_SRC_DATATYPE2, the datatype's bit 2, not
       GMC_3D_FCN_EN. NULL: none. */
    const uint32_t *(*src_clut)(ati_2d_t *e);
    /* The header dwords before each SMALLTEXT glyph's rows, the step,
       ascent and size read from the first, as the microcode the driver
       loaded lays them out; NULL: one (RAGE 128 Software Development
       Manual, Tables F-9 and F-10). */
    unsigned (*glyph_headers)(ati_2d_t *e);
} ati_2d_chip_t;

struct ati_2d_t {
    const ati_2d_chip_t *chip;
    void                *priv;

    /* Registers hold the packed encodings; the executors decode on use. */
    uint32_t dp_gui_master_cntl;
    uint32_t dp_brush_frgd_clr;
    uint32_t dp_brush_bkgd_clr;
    uint32_t brush_yx;             /* anchor: x [4:0] / y [12:8] added to the screen
                                      coordinate of the 8x8 pattern; [20:16] the 32x1
                                      line-pattern phase, written back under POLY_LINE */
    uint32_t brush_data[64];       /* BRUSH_DATA0..63, the brush pattern in the
                                      layout of the brush packet: dwords 0-1 =
                                      8x8 mono pattern (byte n = row n); the
                                      low byte of dword 0 the 8x1 or 1x8 mono
                                      pattern; dwords 0-31 the 32x32 mono
                                      brush (dword n = row n, its low byte the
                                      leftmost 8 pixels; the bit order inside
                                      each byte follows DP_BYTE_PIX_ORDER); the
                                      color patterns' pixels from dword 0 on */
    uint8_t brush_tile[8 * 8 * 4]; /* an 8x1, 1x8 or 24 bpp brush expanded to the
                                      8x8 mono rows or color tile it repeats as */
    uint32_t src_palette[256];      /* the source CLUT as an op's gfx3d source reads
                                       it, ARGB8888 */
    uint32_t         dp_src_frgd_clr;
    uint32_t         dp_src_bkgd_clr;
    uint32_t         dp_cntl;
    uint32_t         dp_datatype;
    uint32_t         dp_mix;
    uint32_t         dp_write_mask;
    uint32_t         clr_cmp_clr_src;
    uint32_t         clr_cmp_clr_dst;
    uint32_t         clr_cmp_cntl;
    uint32_t         clr_cmp_mask;
    uint32_t         aux_sc_cntl;
    uint32_t         aux_sc_rect[3][4]; /* AUX1-3 x {LEFT,RIGHT,TOP,BOTTOM}, 0x1664-0x1690 */
    uint32_t         default_sc_bottom_right;
    uint32_t         sc_top_left;
    uint32_t         sc_bottom_right;
    ati_2d_surface_t src;
    ati_2d_surface_t dst;
    ati_2d_surface_t def; /* the defaults GMC bits 0 and 1 clear name */
    /* Source scissor (right and bottom only; there is no left/top pair). */
    uint32_t src_sc_right;
    uint32_t src_sc_bottom;
    /* Values for ops started by a register write (the XFree86 and Linux
       2D path): the driver sets these, then a write to DST_WIDTH_HEIGHT,
       DST_HEIGHT_WIDTH or another register that carries the size starts
       the operation. */
    int32_t  gui_dst_x;
    int32_t  gui_dst_y;
    int32_t  gui_src_x;
    int32_t  gui_src_y;
    uint32_t gui_dst_w; /* DST_WIDTH latch, 13:0 */
    uint32_t gui_dst_h; /* DST_HEIGHT latch, 13:0 */
    /* Bresenham line registers (the X server's 2D line path). ERR, INC
       and DEC are 20-bit signed, LNTH is 14 bits. */
    uint32_t bres_err;
    uint32_t bres_inc;
    uint32_t bres_dec;
    uint32_t bres_lnth;
    /* Host-data stream started by a register write, the path the XFree86
       XAA driver uses for color expansion. A register-triggered op whose
       DP_SRC_SOURCE is 3 or 4 (data through HOST_DATA) records the
       destination rectangle, the source and the source datatype here.
       The raster dwords then arrive through HOST_DATA0-7 and
       HOST_DATA_LAST; each row is painted once its data is in, and the
       HOST_DATA_LAST write ends the op. hostdata_buf holds the data not
       painted yet, from the first bit of row hostdata_row:
       hostdata_nbits bits in stream order, bytes in memory order and
       bits within a byte in the op's DP_BYTE_PIX_ORDER. hostdata_up:
       DST_Y_DIR was 0, the rows go up from hostdata_y. */
    int      hostdata_active;
    int      hostdata_x, hostdata_y, hostdata_w, hostdata_h;
    int      hostdata_src;
    int      hostdata_srcdt;
    int      hostdata_lsb;
    int      hostdata_up;
    int      hostdata_row;
    uint32_t hostdata_rowbits;
    uint32_t hostdata_nbits;
    uint32_t hostdata_cap;
    uint8_t *hostdata_buf;
    /* The chip's host-data ring (hostdata_ring) and the op's dwords so
       far. */
    uint32_t hostdata_slot[8];
    uint32_t hostdata_dwords;
};

/* A signed 14-bit coordinate field, "range -8192 to 8191" [1][2]. */
static inline int
ati_2d_sx14(uint32_t v)
{
    return ((int32_t) ((v & 0x3fff) << 18)) >> 18;
}

/* The datapath's fields of DP_DATATYPE and DP_MIX, which the GMC's mapped
   fields are copied to: the destination [3:0], brush [11:8] and source
   [18:16] datatypes, DP_BYTE_PIX_ORDER [30]; the ROP3 [23:16] and
   DP_SRC_SOURCE [10:8]. */
static inline int
ati_2d_dst_dt(const ati_2d_t *e)
{
    return e->dp_datatype & 0xf;
}

static inline int
ati_2d_brush_dt(const ati_2d_t *e)
{
    return (e->dp_datatype >> 8) & 0xf;
}

static inline int
ati_2d_src_dt(const ati_2d_t *e)
{
    return (e->dp_datatype >> 16) & (e->chip->src_clut ? 7 : 3);
}

/* A source datatype of mono bits, else of color pixels. */
static inline int
ati_2d_src_dt_mono(int dt)
{
    return dt < ATI_2D_SRC_DT_COLOR;
}

static inline int
ati_2d_lsb_first(const ati_2d_t *e)
{
    return (e->dp_datatype >> 30) & 1;
}

static inline uint8_t
ati_2d_rop3(const ati_2d_t *e)
{
    return (uint8_t) ((e->dp_mix >> 16) & 0xff);
}

static inline int
ati_2d_src_source(const ati_2d_t *e)
{
    return (e->dp_mix >> 8) & 7;
}

/* The mask of a pixel's bytes. */
static inline uint32_t
ati_2d_pixel_mask(int bpp)
{
    return (bpp >= 4) ? 0xffffffffu : ((1u << (bpp * 8)) - 1u);
}

/* The engine. ati_2d_init binds it to its chip; ati_2d_close frees what
   it holds. ati_2d_reset is the state a chip reset leaves. */
void ati_2d_init(ati_2d_t *e, const ati_2d_chip_t *chip, void *priv);
void ati_2d_close(ati_2d_t *e);
void ati_2d_reset(ati_2d_t *e);

/* A register of the shared block (the offsets above): 1 when it is one. */
int ati_2d_reg_read(ati_2d_t *e, uint32_t off, uint32_t *val);
int ati_2d_reg_write(ati_2d_t *e, uint32_t off, uint32_t val, uint32_t mask);

/* A type-3 packet of the shared 2D set: 1 when it is one and drawn, 0
   when it is not one or is malformed, for the chip to report. */
int ati_2d_packet3(ati_2d_t *e, uint32_t hdr, const uint32_t *pl, uint32_t count);

/* What a chip's own packets and registers build on. */

/* Bytes per pixel of a destination datatype, and the datatype as gfx3d
   stores it. */
int            ati_2d_bpp(uint32_t datatype);
gfx3d_format_t ati_2d_format(uint32_t datatype);

/* Loads a DP_GUI_MASTER_CNTL value, as a register write or a packet does. */
void ati_2d_apply_gmc(ati_2d_t *e, uint32_t gmc);

/* The (src x_y, dst x_y, width_height) blits of packets 0x92 and 0x9b,
   cntl whether pl starts with the GMC. */
int ati_2d_blit_multi(ati_2d_t *e, int cntl, const uint32_t *pl, uint32_t count);

/* A line a chip's own register starts, from (x0, y0) to (x1, y1) in the
   latched state: the packet line's walk, end and brush, the pattern of
   brush types 6 and 7 from position *phase, which is left past the
   walk. */
void ati_2d_reg_line(ati_2d_t *e, int x0, int y0, int x1, int y1, int *phase);

/* The brush data a packet's GMC brush type asks for, from pl[*pp] on,
   latched as the brush registers; 0 when the packet is too short. */
int ati_2d_brush_block(ati_2d_t *e, uint32_t gmc, const uint32_t *pl, uint32_t count, uint32_t *pp);

/* An op over the rect at (x, y), w by h: the latched destination's
   state, its clip and window and the color compare with rop where the
   datapath stores, has_src whether the op has a source the compare sees;
   0 when nothing is drawn. Then the caller's source and pattern, and
   ati_2d_blit_end draws it and writes the windows back. */
int  ati_2d_blit_begin(ati_2d_t *e, int x, int y, int w, int h, int has_src, uint8_t rop, ati_2d_window_t *win,
                       gfx3d_blit_t *op, gfx3d_blit_rect_t *rect);
void ati_2d_blit_end(ati_2d_t *e, ati_2d_window_t *dst, ati_2d_window_t *src, const gfx3d_blit_t *op);
void ati_2d_window_release(ati_2d_t *e, ati_2d_window_t *win);

/* The bytes of memory the op the engine's state draws moves: for each
   pixel inside the clip of its rectangles, or of walk when it is a line,
   the destination write, the destination read of a ROP that uses it,
   and the source read of one that uses a source in the frame buffer. */
double ati_2d_op_bytes(const ati_2d_t *e, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk);

/* The color compare as gfx3d's keys, for a source of sbpp bytes a pixel
   drawn on a destination of dbpp. */
void ati_2d_compare(const ati_2d_t *e, int has_src, int sbpp, int dbpp, uint8_t rop, gfx3d_blit_t *op);

/* The brush as gfx3d's pattern: mono and col the pattern the brush
   type gives (both NULL: the solid foreground). */
void ati_2d_pattern(const ati_2d_t *e, int bpp, const uint8_t *mono, const uint8_t *col, int mono_la,
                    gfx3d_pattern_t *p);

/* The auxiliary scissors' test for pixel (x, y), as a 3D draw uses it. */
int ati_2d_aux_sc_pass(uint32_t cntl, const uint32_t rect[3][4], int x, int y);

#endif /* VIDEO_ATI_2D_H */
