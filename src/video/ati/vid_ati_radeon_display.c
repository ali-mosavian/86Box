/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the primary display, CRTC1 with its
 *          DAC, palette, overscan and hardware cursor.
 *
 *          With CRTC_GEN_CNTL's CRTC_EXT_DISP_EN clear the VGA core
 *          drives the display, clocked by the PPLL once VCLK_ECP_CNTL
 *          selects it, at the depth its own registers give (an extended
 *          mode's depth stays with the extended display). Set, the CRTC
 *          scans CRTC_PITCH * 8 pixels a line of CRTC_PIX_WIDTH's format
 *          from DISPLAY_BASE_ADDR + CRTC_OFFSET in the memory
 *          controller's space, in rows or, with
 *          CRTC_OFFSET_CNTL's CRTC_TILE_EN, in macro tiles
 *          (vid_ati_radeon_surface.c), and gfx3d composes each line
 *          through the palette [1]. aRGB 4444's 4-bit channels widen as
 *          DAC_EXPAND_MODE says, as 5- and 6-bit ones do, and aIndex 88's
 *          low byte is an index [1]. A tiled start is decoded the way
 *          xf86-video-ati computes it: the 2 KB tile, its row and the
 *          byte in the row [3]; CRTC_TILE_LINE, the start line mod 16,
 *          says whether it lies on an odd band, where paired tiles swap
 *          [1]. The svga core's scan address counts the
 *          display's lines (a row offset of 8 bytes), so double scan and
 *          interlace step through the frame as the core steps them.
 *
 *          A written CRTC_OFFSET is taken in the next vertical retrace,
 *          at the start of its last line or, with CRTC_VSTAT_MODE's upper
 *          bit, at the leading edge of VSYNC; or, with
 *          CRTC_OFFSET_FLIP_CNTL, at the end of the line; while
 *          CRTC_OFFSET_LOCK is clear; CRTC_GUI_TRIG_OFFSET reads 1 until
 *          it is [1], and a CP stream held by WAIT_CRTC_PFLIP goes on
 *          once it is (vid_ati_radeon_cp.c). The lock is one bit that reads as bit 31 of
 *          CRTC_OFFSET, CRTC_OFFSET_RIGHT and CRTC_OFFSET_CNTL, so
 *          Linux's flip (write the offset locked, then unlocked) and
 *          Catalyst's (lock in CRTC_OFFSET_CNTL, then write the offset)
 *          both work [2].
 *
 *          The cursor is 64x64: in mode 0 rows of 64 AND then 64 XOR
 *          bits, in the others ARGB8888 rows of 256 bytes: mode 1 with
 *          an AND bit in bit 31 (Catalyst 6.2's cursors), 2 with
 *          premultiplied alpha, 3 with alpha not premultiplied [1]; from
 *          DISPLAY_BASE_ADDR + CUR_OFFSET, behind CUR_LOCK
 *          (vid_ati_cursor.c), which holds CRTC_CUR_EN too. Modes 4 to 7
 *          are reserved and show nothing. CUR_VERT_OFF shortens it,
 *          CUR_HORZ_OFF skips columns; the drivers move CUR_OFFSET down
 *          the skipped rows themselves [2].
 *
 *          The display, the cursor and the overlay read video memory as
 *          it is: at each frame's start, and when an offset is taken
 *          within one, what the lane holds over their bytes lands first
 *          (with render threads the lane batches draws), as NVIDIA's
 *          frame start does. The core draws a line again only where its
 *          video memory changed, so a new scan start and each write of a
 *          display register redraw every line, as the CRTC scans the
 *          whole frame each refresh.
 *
 *          CRTC_STATUS reads the raster's vertical blank, a vertical
 *          blank since the last clear, and the line's and frame's
 *          parity. Vertical blank, vertical sync and the CRTC_VLINE line
 *          latch GEN_INT_STATUS's events. CRTC_GUI_TRIG_VLINE's signal,
 *          the raster inside its window or outside with INV [1], is
 *          shown to a CP stream waiting on it at each line
 *          (vid_ati_radeon_cp.c).
 *
 *          CRTC_EN clear holds the extended CRTC in reset, its counters
 *          stopped [1]: it latches no raster events and counts no frames.
 *          The core still needs a raster for the blank screen, and the
 *          timing registers may hold anything meanwhile: Linux's X server
 *          (UMS) selects the extended CRTC with CRTC_EN clear while they
 *          still hold their reset zeros, the console being VGA text, and
 *          read as a 1x1 frame its vertical blank interrupt came every 2
 *          us. So the core gets a fixed 640x480 raster at 60 Hz.
 *
 *          The DAC's comparators report a load on each forced channel
 *          while DAC_EXT_CNTL forces data and DAC_CMP_EN is set: the
 *          board's monitor is on the primary DAC [2]. DAC_PDWN blanks the
 *          display. DAC_CNTL's DAC_MASK is the VGA core's pixel mask.
 *          DAC_8BIT_EN clear makes PALETTE_DATA 6 bits a channel [1]; on
 *          the RV100 only while the VGA drives the display [4]. The
 *          core's palette lookup is the DAC's output: the palette, then
 *          DAC_EXT_CNTL's forced data and DAC_MACRO_CNTL's gun
 *          power-downs [1]; the cursor and the overlay escape them.
 *          DAC_CRC_EN runs the DAC's CRC over a frame from VSYNC [1].
 *          BLANK_SCREEN1 blanks the extended display.
 *
 *          CRTC_MORE_CNTL's cut-off ends an extended mode's active area
 *          at a smaller panel's size [1].
 *
 *          The VGA CRTC's timing registers, CRT00 to CRT12, are mirror
 *          bits of CRTC_H_TOTAL_DISP to CRTC_V_SYNC_STRT_WID [1]: one
 *          register under two addresses, so the BIOSes' INT 10h mode set
 *          reads back through CRTC_V_TOTAL_DISP the CRT12 it wrote [4].
 *
 *          Not modelled: the hardware icon, CRTC2 and the secondary
 *          palette (DAC_CNTL2 PALETTE_ACCESS_CNTL), a display outside
 *          video memory, DAC_CRC_FIELD, the VGA CRTC's shadow set, and
 *          the other mirror bits the guide gives: CRT0C and CRT0D of
 *          CRTC_OFFSET, CRT13 of CRTC_PITCH, CRT18 of CRTC_VLINE.
 *
 *          Ported from the Rage 128's display (skiretic): the timings,
 *          palette, frame line, cursor and overscan are the shared ATI
 *          blocks.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: HTOTAL_CNTL
 *              (p. 2-45), CRT00 to CRT12 (pp. 2-172 to 2-179), DAC_CNTL
 *              (pp. 2-151, 2-152), DAC_EXT_CNTL and DAC_CRC_SIG1/2
 *              (p. 2-155), DAC_CNTL2 (p. 2-157), DAC_MACRO_CNTL
 *              (p. 2-159), DISP_PWR_MAN (p. 2-147), GRPH_BUFFER_CNTL
 *              (p. 2-163),
 *              CRTC_H_TOTAL_DISP to CRTC_PITCH (pp. 2-200 to 2-207),
 *              CRTC_MORE_CNTL (p. 2-208), CRTC_GEN_CNTL and CRTC_EXT_CNTL
 *              (pp. 2-209 to 2-213), CRTC_STATUS (p. 2-223), CUR_OFFSET to
 *              CUR_CLR1 (pp. 2-253 to 2-255), OVR_CLR to OVR_WID_TOP_BOTTOM
 *              and ICON_OFFSET (pp. 2-259 to 2-261), FP_HORZ_STRETCH and
 *              FP_VERT_STRETCH (pp. 2-296, 2-297), PALETTE_INDEX to
 *              PALETTE_30_DATA (p. 2-303).
 *
 *          [2] Linux drivers/gpu/drm/radeon (GPL-2.0): r100.c
 *              r100_page_flip, radeon_cursor.c radeon_cursor_move_locked,
 *              radeon_legacy_encoders.c radeon_legacy_primary_dac_detect,
 *              radeon_legacy_primary_dac_dpms.
 *
 *          [3] xf86-video-ati 6.9.0, src/legacy_crtc.c
 *              RADEONInitCrtcBase (MIT licence).
 *
 *          [4] ATI video BIOSes, disassembled: Radeon 7000 PCI
 *              113-85534-101 (the CR12 probe @c000:2192, VBE 4F09h
 *              @c000:52d5, the mode set's palette @c000:7043) and
 *              Radeon 7200 AGP 113-70702-100 (@c000:52da, @c000:4723,
 *              @c000:6402).
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include <86box/plat_fallthrough.h>
#include "vid_ati_radeon.h"
#include "cpu.h"

/* CRTC_GEN_CNTL [1]. */
#define CRTC_DBL_SCAN_EN      0x00000001
#define CRTC_INTERLACE_EN     0x00000002
#define CRTC_PIX_WIDTH_SHIFT  8
#define CRTC_CUR_EN           0x00010000
#define CRTC_VSTAT_MODE_VSYNC 0x00040000 /* CRTC_VSTAT_MODE's upper bit */
#define CRTC_CUR_MODE_SHIFT   20
#define CRTC_EN               0x02000000
#define CRTC_DISP_REQ_EN_B    0x04000000
#define CRTC_GEN_CNTL_RW      0x07778f13
#define CRTC_GEN_CNTL_RESET   CRTC_DISP_REQ_EN_B

/* CRTC_EXT_CNTL [1]. */
#define CRTC_HSYNC_DIS   0x00000100
#define CRTC_VSYNC_DIS   0x00000200
#define CRTC_DISPLAY_DIS 0x00000400
#define VCRTC_IDX_SHIFT  24 /* VCRTC_IDX_MASTER [29:24]: the VGA CRTC index */
#define VCRTC_IDX        0x3f
#define CRTC_EXT_CNTL_RW 0x7f0ebf7f

/* DAC_CNTL and DAC_EXT_CNTL [1]. */
#define DAC_RANGE_CNTL_RESET 0x00000002
#define DAC_CMP_EN           0x00000008
#define DAC_CMP_OUT_SHIFT    4 /* R, G and B, then their AND */
#define DAC_8BIT_EN          0x00000100
#define DAC_VGA_ADR_EN       0x00002000
#define DAC_4BPP_PIX_ORDER   0x00000200
#define DAC_EXPAND_MODE      0x00004000
#define DAC_PDWN             0x00008000
#define CRT_SENSE            0x00010000
#define CRT_DETECTION_ON     0x00020000
#define DAC_CRC_CONT_EN      0x00040000
#define DAC_CRC_EN           0x00080000
#define DAC_MASK_SHIFT       24
#define DAC_CNTL_RW          0xff7ee70f
#define DAC_CNTL2_RW         0x007e40a3
#define DAC2_CMP_EN          0x00000080
#define DAC_FORCE_DATA_EN    0x00000020
#define DAC_FORCE_DATA_SEL   6 /* [7:6]: R, G, B or all three */
#define DAC_FORCE_DATA_SHIFT 8 /* [17:8], 10 bits */
#define DAC_EXT_CNTL_RW      0x0003fff3

/* The DAC CRC's states, and each data signature's start (the controls'
   has six bits) [1]. */
#define CRC_IDLE    0
#define CRC_ARMED   1 /* DAC_CRC_EN set: it starts at the next VSYNC */
#define CRC_RUNNING 2
#define CRC_HOLDING 3 /* a one-shot's results, until DAC_CRC_EN is cleared */
#define CRC_START   0x3ff

/* DAC_MACRO_CNTL [1]. */
#define DAC_PDWN_SHIFT       16 /* DAC_PDWN_R, then _G and _B */
#define DAC_PDWN_RGB         0x00070000
#define DAC_MACRO_CNTL_RESET 0x00000808
#define DAC_MACRO_CNTL_RW    0x00070f0f

/* DISP_PWR_MAN [1]: DISP_PWR_MAN_DPMS [9:8] blocks HSYNC (1), VSYNC (2)
   or both, in CRTC_EXT_CNTL's CRTC_HSYNC_DIS and CRTC_VSYNC_DIS order.
   The reset sets the D3 CRTC enables [0], [4] and the resets [25:16]. */
#define DISP_PWR_MAN_DPMS  0x00000300
#define DISP_PWR_MAN_RESET 0x03ff0011
#define DISP_PWR_MAN_RW    0x07ff0311

/* CRTC_STATUS [1]. */
#define CRTC_VBLANK_CUR  0x00000001
#define CRTC_VBLANK_SAVE 0x00000002
#define CRTC_VLINE_SYNC  0x00000004
#define CRTC_FRAME       0x00000008

/* CRTC_OFFSET and CRTC_OFFSET_CNTL [1]. */
#define CRTC_OFFSET_ADDR       0x07fffff8
#define CRTC_OFFSET_RW         0x07ffffff
#define CRTC_GUI_TRIG_OFFSET   0x40000000
#define CRTC_OFFSET_LOCK       0x80000000
#define CRTC_TILE_LINE_ODD     0x00000008 /* CRTC_TILE_LINE [3:0]'s bit 3; CRTC_TILE_LINE_RIGHT's is 4 up */
#define CRTC_TILE_EN_RIGHT     0x00004000
#define CRTC_TILE_EN           0x00008000
#define CRTC_OFFSET_FLIP_CNTL  0x00010000
#define CRTC_STEREO_OFFSET_EN  0x00020000
#define CRTC_STEREO_SYNC_SHIFT 18 /* CRTC_STEREO_SYNC_EN [19:18] */
#define CRTC_STEREO_SYNC       0x00200000
#define CRTC_OFFSET_CNTL_RW    0x301fc0ff
#define CRTC_OFFSET_CNTL_RESET 0x10000000 /* CRTC_GUI_TRIG_OFFSET_LEFT_EN */

#define CRTC_VLINE             0x00000fff /* CRTC_VLINE_CRNT_VLINE */
#define CRTC_CRNT_SHIFT        16
#define CRTC_FRAME_COUNT       0x001fffff /* CRTC_CRNT_FRAME */
#define GUI_TRIG_INV           0x00008000 /* CRTC_GUI_TRIG_VLINE */
#define GUI_TRIG_ACTIVE        0x80000000
#define GUI_TRIG_VLINE_RW      0x4fff8fff
#define DISPLAY_BASE_RW        0xffc00000
#define CUR_OFFSET_RW          0x07ffffff
#define CUR_POSN_RW            0x3fff0fff
#define CUR_OFF_RW             0x003f003f
#define COLOR_RW               0x00ffffff
#define PALETTE_W_INDEX        0 /* PALETTE_INDEX's fields */
#define PALETTE_R_INDEX        16
#define HTOT_PIX_SLIP          0x0000000f /* HTOTAL_CNTL */
#define HTOT_CNTL_VGA_EN       0x10000000

/* GRPH_BUFFER_CNTL: the field defaults; START_REQ's and STOP_REQ's bits
   1:0 are hardwired to 0 [1]. */
#define GRPH_BUFFER_CNTL_RESET 0x20205c5c
#define GRPH_BUFFER_CNTL_RW    0xf07f7c7c

/* CRTC_MORE_CNTL's active size forcing, and the panel sizes it takes from
   FP_HORZ_STRETCH and FP_VERT_STRETCH [1]. */
#define CRTC_H_CUTOFF_ACTIVE_EN  0x10
#define CRTC_V_CUTOFF_ACTIVE_EN  0x20
#define CRTC_MORE_CNTL_RW        0x3f
#define FP_HORZ_PANEL_SIZE_SHIFT 16
#define FP_HORZ_PANEL_SIZE       0x1ff
#define FP_VERT_PANEL_SIZE_SHIFT 12
#define FP_VERT_PANEL_SIZE       0xfff

/* ICON_OFFSET: bits 4:0 are hardwired to 0 [1]. */
#define BLANK_SCREEN1  0x08000000
#define ICON_OFFSET_RW 0x9fffffe0

/* The CRTC's field widths [1]. */
static const ati_crtc_layout_t radeon_crtc_layout = { 0x3ff, 0x1ff, 0x3ff, 0xfff, 0x7f, 0x3ff };

/* The VGA CRTC's mirror bits of the extended timing registers [1]: bits
   [bit + width - 1:bit] of VGA CRTC register crt are bits [shift + width
   - 1:shift] of the extended register. */
typedef struct crt_mirror_t {
    uint8_t  crt;
    uint8_t  bit;
    uint8_t  width;
    uint16_t reg;
    uint8_t  shift;
} crt_mirror_t;

static const crt_mirror_t crt_mirrors[] = {
    { 0x00, 0, 8, RADEON_CRTC_H_TOTAL_DISP,      0  }, /* H_TOTAL: CRTC_H_TOTAL [7:0] */
    { 0x01, 0, 8, RADEON_CRTC_H_TOTAL_DISP,      16 }, /* H_DISP_END: CRTC_H_DISP [7:0] */
    { 0x04, 0, 8, RADEON_CRTC_H_TOTAL_DISP + 4,  3  }, /* H_SYNC_START: CRTC_H_SYNC_STRT_CHAR [7:0] */
    { 0x05, 0, 5, RADEON_CRTC_H_TOTAL_DISP + 4,  16 }, /* H_SYNC_END: CRTC_H_SYNC_WID [4:0] */
    { 0x06, 0, 8, RADEON_CRTC_H_TOTAL_DISP + 8,  0  }, /* V_TOTAL: CRTC_V_TOTAL [7:0] */
    { 0x07, 0, 1, RADEON_CRTC_H_TOTAL_DISP + 8,  8  }, /* V_TOTAL_B8 */
    { 0x07, 1, 1, RADEON_CRTC_H_TOTAL_DISP + 8,  24 }, /* V_DISP_END_B8: CRTC_V_DISP [8] */
    { 0x07, 2, 1, RADEON_CRTC_H_TOTAL_DISP + 12, 8  }, /* V_SYNC_START_B8: CRTC_V_SYNC_STRT [8] */
    { 0x07, 5, 1, RADEON_CRTC_H_TOTAL_DISP + 8,  9  }, /* V_TOTAL_B9 */
    { 0x07, 6, 1, RADEON_CRTC_H_TOTAL_DISP + 8,  25 }, /* V_DISP_END_B9 */
    { 0x07, 7, 1, RADEON_CRTC_H_TOTAL_DISP + 12, 9  }, /* V_SYNC_START_B9 */
    { 0x10, 0, 8, RADEON_CRTC_H_TOTAL_DISP + 12, 0  }, /* V_SYNC_START: CRTC_V_SYNC_STRT [7:0] */
    { 0x11, 0, 4, RADEON_CRTC_H_TOTAL_DISP + 12, 16 }, /* V_SYNC_END: CRTC_V_SYNC_WID [3:0] */
    { 0x12, 0, 8, RADEON_CRTC_H_TOTAL_DISP + 8,  16 }, /* V_DISP_END: CRTC_V_DISP [7:0] */
};
#define CRT_MIRRORS (sizeof(crt_mirrors) / sizeof(crt_mirrors[0]))

static uint32_t
stored(const radeon_t *dev, uint32_t off)
{
    return ati_regs_stored(&dev->regs, off);
}

static int
extended(const radeon_t *dev)
{
    return !!(stored(dev, RADEON_CRTC_GEN_CNTL) & RADEON_CRTC_EXT_DISP_EN);
}

/* The CRTC scans the whole frame each refresh [1], but the core draws a
   line again only where its video memory changed: a new scan start, or a
   register that sets what the display shows, redraws every line. */
static void
redraw(radeon_t *dev)
{
    dev->svga.fullchange = dev->svga.monitor->mon_changeframecount;
}

void
radeon_display_redraw(radeon_t *dev)
{
    redraw(dev);
}

/* The mirror bits are one register under two addresses [1]: what the VGA
   CRTC register crt holds, its port's write protection applied, lands in
   the extended registers. 1 if one changed. */
static int
mirror_from_vga(radeon_t *dev, uint8_t crt)
{
    int changed = 0;

    for (const crt_mirror_t *m = crt_mirrors; m < crt_mirrors + CRT_MIRRORS; m++) {
        const uint32_t field = (1u << m->width) - 1;
        const uint32_t mask  = field << m->shift;
        const uint32_t val   = ((uint32_t) (dev->svga.crtc[crt] >> m->bit) & field) << m->shift;

        if ((m->crt != crt) || ((stored(dev, m->reg) & mask) == val))
            continue;
        ati_regs_store(&dev->regs, m->reg, val, mask);
        changed = 1;
    }
    return changed;
}

/* And what an extended register holds lands in the VGA CRTC's. */
static void
mirror_to_vga(radeon_t *dev, uint32_t reg)
{
    for (const crt_mirror_t *m = crt_mirrors; m < crt_mirrors + CRT_MIRRORS; m++) {
        const uint8_t field = (uint8_t) ((1u << m->width) - 1);

        if (m->reg == reg)
            dev->svga.crtc[m->crt] = (uint8_t) ((dev->svga.crtc[m->crt] & ~(field << m->bit))
                                                | (((stored(dev, reg) >> m->shift) & field) << m->bit));
    }
}

/* The syncs blocked: CRTC_EXT_CNTL's CRTC_HSYNC_DIS and CRTC_VSYNC_DIS,
   or DISP_PWR_MAN_DPMS, which the guide recommends over them [1]. */
static uint32_t
syncs_off(const radeon_t *dev)
{
    return (stored(dev, RADEON_CRTC_EXT_CNTL) & (CRTC_HSYNC_DIS | CRTC_VSYNC_DIS))
        | (stored(dev, RADEON_DISP_PWR_MAN) & DISP_PWR_MAN_DPMS);
}

/* CRTC_EN clear: the extended CRTC is held in reset [1]. */
static int
crtc_held(const radeon_t *dev)
{
    return extended(dev) && !(stored(dev, RADEON_CRTC_GEN_CNTL) & CRTC_EN);
}

/* The vertical counter: CRTC_EN clear holds it at CRTC_V_DISP [1]. */
static int
vcount(const radeon_t *dev)
{
    return crtc_held(dev) ? (int) ((stored(dev, RADEON_CRTC_H_TOTAL_DISP + 8) >> 16) & 0xfff) : dev->svga.vc;
}

/* HTOTAL_CNTL.HTOT_PIX_SLIP adds pixel clocks to each line, always in
   extended modes and in VGA modes with HTOT_CNTL_VGA_EN; under
   SEQ_PCLKBY2 each is half a character pixel [1]. Linux puts there the
   pixels CRTC_H_TOTAL's characters cannot hold (radeon_legacy_crtc.c
   radeon_set_crtc_timing, radeon_set_pll). The core's htotal multiplier
   carries the longer line. */
static void
htotal_slip(const radeon_t *dev, svga_t *svga)
{
    const uint32_t htc    = ati_regs_stored(&dev->pll, RADEON_PLL_HTOTAL_CNTL << 2);
    const double   clocks = (double) svga->htotal * svga->char_width * ((svga->seqregs[1] & 8) ? 2 : 1);

    svga->multiplier = 1.0;
    if ((extended(dev) || (htc & HTOT_CNTL_VGA_EN)) && (clocks > 0.0))
        svga->multiplier = (clocks + (double) (htc & HTOT_PIX_SLIP)) / clocks;
}

/* A TOTAL_DISP register's display field, at bit 16, cut to a panel size;
   both count less one. */
static uint32_t
cut_off(uint32_t total_disp, uint32_t panel, uint32_t mask)
{
    const uint32_t disp = (total_disp >> 16) & mask;

    return (panel < disp) ? ((total_disp & ~(mask << 16)) | (panel << 16)) : total_disp;
}

/* CRTC_H_CUTOFF_ACTIVE_EN and CRTC_V_CUTOFF_ACTIVE_EN force the active
   size to the panel's by stretching or cutting off the CRTC timings [1]:
   a smaller panel cuts the active area off. A larger one is met in the
   RMX (not modelled), so the size stays. */
static void
active_cut_off(const radeon_t *dev, ati_crtc_timing_t *t)
{
    const uint32_t more = stored(dev, RADEON_CRTC_MORE_CNTL);

    if (more & CRTC_H_CUTOFF_ACTIVE_EN)
        t->h_total_disp = cut_off(t->h_total_disp,
                                  (stored(dev, RADEON_FP_HORZ_STRETCH) >> FP_HORZ_PANEL_SIZE_SHIFT) & FP_HORZ_PANEL_SIZE,
                                  radeon_crtc_layout.h_disp);
    if (more & CRTC_V_CUTOFF_ACTIVE_EN)
        t->v_total_disp = cut_off(t->v_total_disp,
                                  (stored(dev, RADEON_FP_VERT_STRETCH) >> FP_VERT_PANEL_SIZE_SHIFT) & FP_VERT_PANEL_SIZE,
                                  radeon_crtc_layout.v_total);
}

/* The raster the core keeps while the CRTC is held: VESA 640x480 at 60
   Hz, as Catalyst 6.2 programs it. */
static const ati_crtc_timing_t held_timing = {
    .h_total_disp    = 0x004f0063,
    .h_sync_strt_wid = 0x008c0290,
    .v_total_disp    = 0x01df020c,
    .v_sync_strt_wid = 0x008201e9,
};
#define HELD_PIXEL_HZ 25175000.0

static uint32_t
color(uint32_t rgb)
{
    return makecol32((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
}

/* The DAC's output for a colour c [1]: DAC_FORCE_DATA_EN puts
   DAC_FORCE_DATA's high 8 bits on the channels DAC_FORCE_DATA_SEL picks
   and black on the others; DAC_PDWN_R, _G and _B each power a gun down
   (Linux radeon_legacy_primary_dac_dpms sets all three with DAC_PDWN). */
static uint32_t
dac_out(const radeon_t *dev, uint32_t c)
{
    static const uint32_t sel[4] = { 0xff0000, 0x00ff00, 0x0000ff, 0xffffff };
    const uint32_t        ext    = stored(dev, RADEON_DAC_EXT_CNTL);
    const uint32_t        pdwn   = stored(dev, RADEON_DAC_MACRO_CNTL) >> DAC_PDWN_SHIFT;

    if (ext & DAC_FORCE_DATA_EN)
        c = (c & 0xff000000) | ((((ext >> (DAC_FORCE_DATA_SHIFT + 2)) & 0xff) * 0x010101u) & sel[(ext >> DAC_FORCE_DATA_SEL) & 3]);
    for (unsigned g = 0; g < 3; g++)
        if (pdwn & (1u << g))
            c &= ~(0xff0000u >> (8 * g));
    return c;
}

static int
dac_forced(const radeon_t *dev)
{
    return (stored(dev, RADEON_DAC_EXT_CNTL) & DAC_FORCE_DATA_EN) || (stored(dev, RADEON_DAC_MACRO_CNTL) & DAC_PDWN_RGB);
}

/* The core's palette lookup is the DAC's output, which the VGA renderers,
   the frame and the VGA border take: the 8-bit palette (an 8-bit RAMDAC,
   radeon_display_init) through dac_out. */
static void
dac_lookup(radeon_t *dev)
{
    svga_t *svga = &dev->svga;

    for (unsigned i = 0; i < 256; i++)
        svga->pallook[i] = dac_out(dev, makecol32(svga->vgapal[i].r, svga->vgapal[i].g, svga->vgapal[i].b));
    redraw(dev);
    dev->disp.palette.lut_dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Scan-out.                                                           */
/* ------------------------------------------------------------------ */
/* CRTC_PIX_WIDTH's formats [1]; 0 for none gfx3d shows. aRGB 8888's,
   1555's and 4444's alpha and aIndex 88's are not shown: the overlay
   merges by it (radeon_ov0_compose_frame). */
static gfx3d_format_t
pixel_format(uint32_t pix_width, int *shown)
{
    static const gfx3d_format_t formats[] = { 0, GFX3D_FMT_I4, GFX3D_FMT_CI8, GFX3D_FMT_ARGB1555, GFX3D_FMT_RGB565,
                                              GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888, GFX3D_FMT_ARGB4444,
                                              GFX3D_FMT_AI88 };

    *shown = (pix_width >= 1) && (pix_width < (sizeof(formats) / sizeof(formats[0])));
    return *shown ? formats[pix_width] : GFX3D_FMT_CI8;
}

/* Stereo: frames alternate between the left eye and, with
   CRTC_STEREO_OFFSET_EN, the right eye's offset, pitch and tiling [1].
   The even frames show the left eye (modelled). */
static int
right_eye(const radeon_t *dev)
{
    return (stored(dev, RADEON_CRTC_OFFSET_CNTL) & CRTC_STEREO_OFFSET_EN) && (dev->disp.frame & 1);
}

/* STEREOSYNC as CRTC_STEREO_SYNC_EN drives it: low, high on the left
   eye's frames, high, or high on the right's [1]. */
static uint32_t
stereo_sync(const radeon_t *dev)
{
    const int right = dev->disp.frame & 1;

    switch ((stored(dev, RADEON_CRTC_OFFSET_CNTL) >> CRTC_STEREO_SYNC_SHIFT) & 3) {
        case 1:
            return right ? 0 : CRTC_STEREO_SYNC;
        case 2:
            return CRTC_STEREO_SYNC;
        case 3:
            return right ? CRTC_STEREO_SYNC : 0;
        default:
            return 0;
    }
}

/* One pixel clock of an n-bit DAC CRC s on input d [1]: bits n-1:1 take
   bits n-2:0 XOR d's, bit 0 the top bit XOR bit tap XOR d's bit 0. */
static uint32_t
crc_step(uint32_t s, uint32_t d, unsigned n, unsigned tap)
{
    return (((s << 1) ^ d) & ((1u << n) - 2)) | (((s >> (n - 1)) ^ (s >> tap) ^ d) & 1);
}

/* The DAC CRC of the frame ending at this VSYNC [1]: from the first pixel
   of the line where VSYNC went active, vtotal lines of htotal pixel
   clocks. The data is what the core drew (graphics, cursor, overlay) in
   the active area, the border colour in the border and 0 in the blank;
   its 8 bits a channel are the 10-bit input's top bits. The controls are
   not-blank, display enable, the HSYNC and VSYNC pulses, AUXWIN (0) and
   STEREOSYNC. The border's left and top parts end the line and the
   frame. The drawn frame is read as the Rage 128's DAC CRC reads it
   (vid_ati_rage128_display.c rage128_dac_crc_capture). */
static void
crc_capture(radeon_t *dev)
{
    const svga_t   *svga   = &dev->svga;
    const bitmap_t *bm     = svga->monitor->target_buffer;
    const uint32_t  syncs  = syncs_off(dev);
    const uint32_t  hsw    = stored(dev, RADEON_CRTC_H_TOTAL_DISP + 4);
    const int       htotal = svga->htotal * 8;
    const int       vtotal = svga->vtotal;
    const int       hs     = (int) (hsw & 0x1fff) % htotal; /* H_SYNC_STRT_CHAR and _PIX */
    const int       hwid   = (syncs & CRTC_HSYNC_DIS) ? 0 : (int) ((hsw >> 16) & 0x3f) * 8;
    const int       vs     = (svga->vsyncstart - 1) % vtotal;
    const int       vwid   = (syncs & CRTC_VSYNC_DIS) ? 0 : (int) ((stored(dev, RADEON_CRTC_H_TOTAL_DISP + 12) >> 16) & 0x1f);
    const int       left   = (int) dev->disp.left;
    const int       top    = (int) dev->disp.top;
    const int       right  = MAX(svga->monitor->mon_overscan_x - left, 0);
    const int       bottom = MAX(svga->monitor->mon_overscan_y - top, 0);
    const uint32_t  stereo = stereo_sync(dev) ? 0x20 : 0;
    uint32_t        crc[4] = { CRC_START, CRC_START, CRC_START, CRC_START >> 4 }; /* blue, green, red, controls */

    for (int n = 0; n < vtotal; n++) {
        const int       y      = (vs + n) % vtotal;
        const int       row    = dev->disp.shown && ((y < svga->dispend + bottom) || (y >= vtotal - top));
        const int       de_row = dev->disp.shown && (y < svga->dispend);
        const int       b_y    = y + svga->y_add;
        const uint32_t *line   = (de_row && bm && (b_y >= 0) && (b_y < bm->h)) ? bm->line[b_y] : NULL;
        const uint32_t  vsync  = (((y - vs + vtotal) % vtotal) < vwid) ? 8 : 0;

        for (int x = 0; x < htotal; x++) {
            const int de  = de_row && (x < svga->hdisp);
            const int vis = row && ((x < svga->hdisp + right) || (x >= htotal - left));
            const int b_x = x + svga->x_add;
            uint32_t  px  = 0;

            if (de)
                px = (line && (b_x >= 0) && (b_x < bm->w)) ? line[b_x] : 0;
            else if (vis)
                px = svga->overscan_color;
            for (unsigned c = 0; c < 3; c++)
                crc[c] = crc_step(crc[c], ((px >> (8 * c)) & 0xff) << 2, 10, 2);
            crc[3] = crc_step(crc[3], vis | (de << 1) | ((((x - hs + htotal) % htotal) < hwid) ? 4 : 0) | vsync | stereo, 6, 0);
        }
    }
    dev->disp.crc_sig[0] = crc[1] << 16 | crc[0];
    dev->disp.crc_sig[1] = crc[3] << 16 | crc[2];
}

/* DAC_CRC_EN set arms the CRC for the next VSYNC; clear, it resets the
   CRC, and the signatures read their reset 0 [1]. */
static void
crc_control(radeon_t *dev, uint32_t was)
{
    if (!(stored(dev, RADEON_DAC_CNTL) & DAC_CRC_EN)) {
        dev->disp.crc_state  = CRC_IDLE;
        dev->disp.crc_sig[0] = 0;
        dev->disp.crc_sig[1] = 0;
    } else if (!(was & DAC_CRC_EN))
        dev->disp.crc_state = CRC_ARMED;
}

/* The CRC runs from one VSYNC to the next, once, or each frame with
   DAC_CRC_CONT_EN [1], over an extended mode's raster (modelled). */
static void
crc_vsync(radeon_t *dev)
{
    if (dev->disp.crc_state == CRC_RUNNING) {
        if (extended(dev))
            crc_capture(dev);
        if (!(stored(dev, RADEON_DAC_CNTL) & DAC_CRC_CONT_EN))
            dev->disp.crc_state = CRC_HOLDING;
    } else if (dev->disp.crc_state == CRC_ARMED)
        dev->disp.crc_state = CRC_RUNNING;
}

/* Where the display scans from: DISPLAY_BASE_ADDR + the offset taken, or
   the right eye's, in video memory. */
static void
scan_update(radeon_t *dev)
{
    const uint32_t offset = right_eye(dev) ? (stored(dev, RADEON_CRTC_OFFSET_RIGHT) & CRTC_OFFSET_ADDR) : dev->disp.taken;
    uint32_t       vram   = dev->disp.scan_vram;
    const int      shown  = radeon_mc_vram(dev, stored(dev, RADEON_DISPLAY_BASE_ADDR) + offset, &vram);

    if ((shown != dev->disp.scan_shown) || (vram != dev->disp.scan_vram))
        redraw(dev);
    dev->disp.scan_shown = shown;
    dev->disp.scan_vram  = vram;
}

/* The frame's eye: its pitch, tiling and start. */
static void
eye_update(radeon_t *dev)
{
    const int right = right_eye(dev);

    dev->disp.pitch    = ((stored(dev, RADEON_CRTC_PITCH) >> (right ? 16 : 0)) & 0x7ff) * dev->disp.bits;
    dev->disp.tiled    = !!(stored(dev, RADEON_CRTC_OFFSET_CNTL) & (right ? CRTC_TILE_EN_RIGHT : CRTC_TILE_EN));
    dev->disp.odd_band = !!(stored(dev, RADEON_CRTC_OFFSET_CNTL) & (CRTC_TILE_LINE_ODD << (right ? 4 : 0)));
    scan_update(dev);
}

/* Display line n's frame: its pixels, and the column and row of the
   line's first pixel in them. A tiled start is the tile, the row in it and
   the byte in the row [3]; where the tiles pair, the frame starts at the
   pair's first tile, a band above an odd band (CRTC_TILE_LINE's bit 3),
   so its rows' bands keep their parity [1]. */
static void
line_source(const radeon_t *dev, uint32_t n, gfx3d_surface_t *source, int *src_x, int *src_y)
{
    const uint32_t s = dev->disp.scan_vram;

    memset(source, 0, sizeof(*source));
    source->format    = dev->disp.format;
    source->wrap      = 1;
    source->lsb_first = !!(stored(dev, RADEON_DAC_CNTL) & DAC_4BPP_PIX_ORDER);
    if (dev->disp.tiled) {
        uint32_t origin = s & ~0x7ffu;
        uint32_t column = s & 0xff;
        uint32_t row    = (s >> 8) & 7;

        radeon_tile_buffer(&source->buffer, RADEON_TILE_MACRO, 0, dev->disp.pitch, dev->disp.bits / 8);
        if (source->buffer.layout == GFX3D_LAYOUT_SWIZZLE) {
            column += (s & 0x800) >> 3;
            origin &= ~0xfffu;
            if (dev->disp.odd_band) {
                origin -= dev->disp.pitch * 8;
                row += 8;
            }
        }
        source->buffer.offset = origin;
        *src_x                = (int) (column * 8 / dev->disp.bits);
        *src_y                = (int) (row + n);
    } else {
        radeon_tile_buffer(&source->buffer, RADEON_TILE_LINEAR, s, dev->disp.pitch, dev->disp.bits / 8);
        *src_x = 0;
        *src_y = (int) n;
    }
}

/* The bytes of video memory display line n reads, the frame's line of
   source (line_source) width pixels wide: its band of tiles, the tiles'
   pitch or eight rows of pairs, or its pixels. */
static void
line_bytes(const radeon_t *dev, uint32_t n, const gfx3d_surface_t *source, int src_y, unsigned width, uint32_t *first,
           uint32_t *len)
{
    if (dev->disp.tiled) {
        const uint32_t band = (source->buffer.layout == GFX3D_LAYOUT_SWIZZLE) ? source->buffer.pitch * 8 : source->buffer.pitch;

        *first = source->buffer.offset + ((uint32_t) src_y >> 3) * band;
        *len   = band;
    } else {
        *first = dev->disp.scan_vram + n * dev->disp.pitch;
        *len   = (width * dev->disp.bits + 7) / 8;
    }
}

/* How the DAC widens a channel of under 8 bits [1]. */
static gfx3d_widen_t
dac_widen(const radeon_t *dev)
{
    return (stored(dev, RADEON_DAC_CNTL) & DAC_EXPAND_MODE) ? GFX3D_WIDEN_REPEAT : GFX3D_WIDEN_ZERO;
}

/* A display line: row n of the frame, n from the core's scan address,
   which counts 8 bytes a line. */
static void
radeon_render(svga_t *svga)
{
    radeon_t            *dev  = (radeon_t *) svga->priv;
    const gfx3d_memory_t vram = { svga->vram, dev->vram_mask + 1 };
    const uint32_t       n    = (svga->memaddr & svga->vram_display_mask) >> 3;
    gfx3d_frame_t        f;
    uint32_t             first;
    uint32_t             len;
    uint32_t            *line;

    memset(&f, 0, sizeof(f));
    f.width  = (unsigned int) svga->hdisp;
    f.height = 1;
    f.widen  = dac_widen(dev);
    line_source(dev, n, &f.source, &f.src_x, &f.src_y);
    line_bytes(dev, n, &f.source, f.src_y, f.width, &first, &len);
    line = ati_frame_target(svga, first & dev->vram_mask, len);
    if (!line)
        return;
    f.palette = ati_palette_lut(&dev->disp.palette, svga, f.source.format);
    radeon_ov0_compose_frame(dev, &vram, &f, line);
}

int
radeon_display_key_frame(const radeon_t *dev, gfx3d_overlay_keys_t *k, gfx3d_widen_t *widen)
{
    const svga_t *svga = &dev->svga;
    int           src_x;
    int           src_y;

    if (!dev->disp.shown)
        return 0;
    line_source(dev, (svga->memaddr & svga->vram_display_mask) >> 3, &k->frame, &src_x, &src_y);
    k->frame_dx = src_x;
    k->frame_dy = src_y - svga->displine;
    *widen      = dac_widen(dev);
    return 1;
}

/* The cursor in effect: the registers CUR_LOCK last let through, and
   CRTC_CUR_EN with them [1]. It belongs to the extended display. */
static void
cursor_update(radeon_t *dev)
{
    svga_t        *svga = &dev->svga;
    const uint32_t posn = dev->disp.cur.act[ATI_CURSOR_POSN];
    const uint32_t off  = dev->disp.cur.act[ATI_CURSOR_OFF];
    uint32_t       addr = 0;

    if (!dev->disp.cur.lock)
        dev->disp.cur_en = !!(stored(dev, RADEON_CRTC_GEN_CNTL) & CRTC_CUR_EN);
    svga->hwcursor.ena = dev->disp.cur_en && extended(dev)
        && radeon_mc_vram(dev, stored(dev, RADEON_DISPLAY_BASE_ADDR) + dev->disp.cur.act[ATI_CURSOR_OFFSET], &addr);
    svga->hwcursor.addr      = addr;
    svga->hwcursor.x         = (posn >> 16) & 0x3fff;
    svga->hwcursor.y         = posn & 0xfff;
    svga->hwcursor.xoff      = (off >> 16) & 0x3f;
    svga->hwcursor.yoff      = off & 0x3f;
    svga->hwcursor.cur_xsize = 64;
    svga->hwcursor.cur_ysize = 64;
}

/* The bytes of a cursor row: 64 pixels of 2 bits in mode 0, of 32 in
   the others [1]. */
static unsigned
cursor_row(const radeon_t *dev)
{
    return ((stored(dev, RADEON_CRTC_GEN_CNTL) >> CRTC_CUR_MODE_SHIFT) & 7) ? 256 : 16;
}

/* CRTC_CUR_MODE's formats [1]; the reserved 4 to 7 show nothing. */
static const gfx3d_cursor_kind_t cursor_kinds[4] = {
    GFX3D_CURSOR_AND_XOR,
    GFX3D_CURSOR_AND_COLOR,
    GFX3D_CURSOR_PREMULTIPLIED,
    GFX3D_CURSOR_STRAIGHT,
};

static void
radeon_cursor_draw(svga_t *svga, int displine)
{
    const radeon_t *dev  = (radeon_t *) svga->priv;
    const uint32_t  gen  = stored(dev, RADEON_CRTC_GEN_CNTL);
    const unsigned  mode = (gen >> CRTC_CUR_MODE_SHIFT) & 7;
    const int       dbl  = !!(gen & CRTC_DBL_SCAN_EN);
    ati_cursor_t    cur;

    if ((mode >= 4) || (svga->render == svga_render_blank))
        return;
    /* Double scan adds the cursor's pitch at the end of odd lines only, so
       each row shows twice; an interlaced field shows every other row
       (ati_cursor_draw) [1]. */
    memset(&cur, 0, sizeof(cur));
    cur.kind      = cursor_kinds[mode];
    cur.row       = cursor_row(dev);
    cur.colors[0] = color(stored(dev, RADEON_CUR_CLR0));
    cur.colors[1] = color(stored(dev, RADEON_CUR_CLR1));
    cur.right     = svga->hdisp;
    cur.vram_mask = dev->vram_mask;
    cur.fields    = svga->interlace && !dbl;
    cur.hold      = dbl && !svga->interlace && !(svga->displine & 1);
    cur.scanout   = dev->ov0_scanout; /* after the overlay line under it */
    ati_cursor_draw(svga, &cur, displine);
}

void
radeon_recalctimings(svga_t *svga)
{
    radeon_t         *dev  = (radeon_t *) svga->priv;
    const uint32_t    gen  = stored(dev, RADEON_CRTC_GEN_CNTL);
    const uint32_t    ext  = stored(dev, RADEON_CRTC_EXT_CNTL);
    const int         down = ati_dac_down(!!(stored(dev, RADEON_DAC_CNTL) & DAC_PDWN), ati_pci_power_state(&dev->pci));
    ati_crtc_timing_t t;
    double            hz;
    int               shown;

    /* The blocked syncs are the monitor's power controls [1][2]; the core
       has one sleep state for either. Asleep, the core blacks the screen
       and holds back a new size (svga_doblit): a wake, as a mode set
       ends, asks for the size and redraws every line. */
    if (svga->dpms && !syncs_off(dev)) {
        video_force_resize_set_monitor(1, svga->monitor_index);
        redraw(dev);
    }
    svga->dpms = !!syncs_off(dev);
    cursor_update(dev);

    dev->disp.shown = 0;
    if (!extended(dev)) {
        /* VGA_ATI_LINEAR addresses VGA memory linearly [1]: chain 4
           packed, for the window and the display alike, as the BIOSes
           set it with chain 4 (RE: Radeon 7000 PCI 113-85534-101
           @c000:6cd9). */
        svga->hoverride     = 0;
        svga->packed_chain4 = !!(ext & RADEON_VGA_ATI_LINEAR);
        ati_vga_fast_write(svga);
        svga->adv_flags |= FLAG_PANNING_ATI;
        if (radeon_pixel_clock_ppll(dev) && ((hz = radeon_pixel_clock_hz(dev)) >= 1000000.0))
            svga->clock = (cpuclock * (double) (1ULL << 32)) / hz;
        htotal_slip(dev, svga);
        /* A powered-down DAC, by DAC_PDWN or outside D0, puts out black
           whatever drives it [1]: the core's VGA renderer and AR11's
           border go black. */
        svga->overscan_color = down ? 0 : svga->pallook[svga->attrregs[0x11]];
        if (down)
            svga->render = svga_render_blank;
        return;
    }

    ati_crtc_extended(svga);
    if (crtc_held(dev))
        t = held_timing;
    else {
        t.h_total_disp    = stored(dev, RADEON_CRTC_H_TOTAL_DISP);
        t.h_sync_strt_wid = stored(dev, RADEON_CRTC_H_TOTAL_DISP + 4);
        t.v_total_disp    = stored(dev, RADEON_CRTC_H_TOTAL_DISP + 8);
        t.v_sync_strt_wid = stored(dev, RADEON_CRTC_H_TOTAL_DISP + 12);
        t.dbl_scan        = !!(gen & CRTC_DBL_SCAN_EN);
        t.interlace       = !!(gen & CRTC_INTERLACE_EN);
        active_cut_off(dev, &t);
    }
    ati_crtc_geometry(svga, &radeon_crtc_layout, &t);
    svga->hdisp *= 8;
    htotal_slip(dev, svga);

    /* A PPLL with a stopped divider gives no clock; the line timer keeps
       the reference's (modelled). */
    hz = crtc_held(dev) ? HELD_PIXEL_HZ : radeon_pixel_clock_hz(dev);
    if (hz < 1000000.0)
        hz = dev->ref_freq_hz;
    svga->clock = (cpuclock * (double) (1ULL << 32)) / hz;

    /* The depth is the extended display's own: svga->bpp stays the VGA's
       8, by which the core picks its renderer for a VGA 256-colour mode
       (a 32 had it draw Quake's mode 13h after a 32 bpp VBE mode as four
       squeezed copies). */
    dev->disp.format = pixel_format((gen >> CRTC_PIX_WIDTH_SHIFT) & 0xf, &shown);
    dev->disp.bits   = ati_frame_bits(dev->disp.format);
    /* The scan address counts lines (radeon_render). */
    svga->rowoffset         = 1;
    svga->memaddr_latch     = 0;
    svga->vram_display_mask = dev->vram_mask;
    eye_update(dev);

    /* Blank while CRTC_EN holds the CRTC in reset, CRTC_DISP_REQ_EN_B
       stops the display's requests, CRTC_DISPLAY_DIS forces the blank,
       the DAC is powered down, or BLANK_SCREEN1 blanks all but the
       hardware icon (not modelled) [1]. */
    dev->disp.shown = shown && dev->disp.scan_shown && (gen & CRTC_EN) && !(gen & CRTC_DISP_REQ_EN_B)
        && !(ext & CRTC_DISPLAY_DIS) && !down && !(stored(dev, RADEON_ICON_OFFSET) & BLANK_SCREEN1);
    svga->render = dev->disp.shown ? radeon_render : svga_render_blank;

    ati_crtc_overscan(svga, &radeon_crtc_layout, stored(dev, RADEON_OVR_WID_LEFT_RIGHT),
                      stored(dev, RADEON_OVR_WID_LEFT_RIGHT + 4),
                      down ? 0 : dac_out(dev, color(stored(dev, RADEON_OVR_CLR))), &dev->disp.left,
                      &dev->disp.top);
}

/* ------------------------------------------------------------------ */
/* The raster's events.                                                */
/* ------------------------------------------------------------------ */
/* The offset written is taken, unless locked; a CP stream waiting for
   the flip goes on. 0: none was taken. */
static int
offset_take(radeon_t *dev)
{
    if (dev->disp.lock || !dev->disp.pending)
        return 0;
    dev->disp.taken   = dev->disp.offset;
    dev->disp.pending = 0;
    scan_update(dev);
    radeon_cp_wait_check(dev);
    return 1;
}

/* What the lane holds over the bytes the display, its cursor and the
   overlay read lands, as they read video memory as it is: at a frame's
   start, and when an offset is taken within one. The frame's lines and
   the cursor's rows are the bytes of their own; the overlay's buffers lie
   anywhere from OV0_BASE_ADDR, and while it shows everything lands.
   After NVIDIA's frame start (vid_nv_vga.c). */
static void
sources_land(radeon_t *dev)
{
    const svga_t *svga = &dev->svga;

    if (svga->overlay.ena) {
        radeon_2d_synchronize(dev);
        return;
    }
    if (dev->disp.shown && (svga->dispend > 0) && (svga->hdisp > 0)) {
        const uint32_t  rows = (uint32_t) svga->dispend << !!svga->interlace;
        gfx3d_surface_t source;
        int             src_x;
        int             src_y;
        uint32_t        first;
        uint32_t        last;
        uint32_t        len;

        line_source(dev, 0, &source, &src_x, &src_y);
        line_bytes(dev, 0, &source, src_y, (unsigned) svga->hdisp, &first, &len);
        line_source(dev, rows - 1, &source, &src_x, &src_y);
        line_bytes(dev, rows - 1, &source, src_y, (unsigned) svga->hdisp, &last, &len);
        radeon_2d_read_access(dev, first, last + len - first);
    }
    if (svga->hwcursor.ena)
        radeon_2d_read_access(dev, svga->hwcursor.addr, 64 * cursor_row(dev));
}

static void
radeon_vblank_start(svga_t *svga)
{
    radeon_t *dev = (radeon_t *) svga->priv;

    /* the frame's overlay lines in place before it is shown and its CRC taken */
    radeon_ov0_finish(dev);
    if (crtc_held(dev))
        return;
    dev->disp.vblank_save = 1;
    /* The overlay's double-buffered fields, before the interrupt, so a
       driver woken by it sees them in force. */
    radeon_ov0_vblank(dev);
    radeon_irq_raise(dev, RADEON_INT_VBLANK);
}

static void
radeon_vsync(svga_t *svga)
{
    radeon_t *dev   = (radeon_t *) svga->priv;
    const int vline = (int) (stored(dev, RADEON_CRTC_VLINE_CRNT_VLINE) & CRTC_VLINE);

    if (!crtc_held(dev)) {
        crc_vsync(dev);
        dev->disp.frame = (dev->disp.frame + 1) & CRTC_FRAME_COUNT;
        radeon_irq_raise(dev, RADEON_INT_VSYNC);
        if (stored(dev, RADEON_CRTC_OFFSET_CNTL) & CRTC_STEREO_OFFSET_EN)
            eye_update(dev);
    }
    radeon_clock_vsync(dev);
    /* CRTC_VSTAT_MODE's upper bit: the offset is taken at the leading
       edge of VSYNC, or at the start of the retrace's last line [1]. */
    if (stored(dev, RADEON_CRTC_GEN_CNTL) & CRTC_VSTAT_MODE_VSYNC)
        offset_take(dev);
    else if (svga->vtotal - 1 > svga->vsyncstart)
        timer_set_delay_u64(&dev->disp.take_timer,
                            (uint64_t) (svga->vtotal - 1 - svga->vsyncstart) * (svga->dispontime + svga->dispofftime));
    else
        offset_take(dev);
    sources_land(dev);
    /* The core splits the border evenly between the edges; the chip sets
       each. */
    if (extended(dev)) {
        svga->left_overscan = svga->x_add = (int) dev->disp.left;
        svga->y_add                       = (int) dev->disp.top;
    }
    /* CRTC_VLINE's event, a line after this one; never past the total. */
    if (!crtc_held(dev) && (svga->vtotal > 1) && (vline < svga->vtotal)) {
        int lines = vline - svga->vsyncstart;

        if (lines <= 0)
            lines += svga->vtotal;
        timer_set_delay_u64(&dev->disp.vline_timer, (uint64_t) lines * (svga->dispontime + svga->dispofftime));
    }
}

/* The retrace's last line: the offset taken there lands what it shows. */
static void
radeon_take_line(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (offset_take(dev))
        sources_land(dev);
}

/* The line timer armed before the CRTC was held raises nothing. */
static void
radeon_vline(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (!crtc_held(dev))
        radeon_irq_raise(dev, RADEON_INT_VLINE);
}

/* ------------------------------------------------------------------ */
/* Registers.                                                          */
/* ------------------------------------------------------------------ */
static int
dac_cntl_read(const radeon_t *dev, uint32_t *val)
{
    const uint32_t ext = stored(dev, RADEON_DAC_EXT_CNTL);
    uint32_t       v   = (stored(dev, RADEON_DAC_CNTL) & ~(0xffu << DAC_MASK_SHIFT))
        | ((uint32_t) dev->svga.dac_mask << DAC_MASK_SHIFT);

    /* A forced channel into the monitor's load sets its comparator; the
       AND of the three follows [2]. DAC_FORCE_DATA_SEL 0, 1 and 2 force
       red, green and blue, whose comparators are bits 4, 5 and 6 [1]. */
    if ((ext & DAC_FORCE_DATA_EN) && (v & DAC_CMP_EN)) {
        const unsigned sel = (ext >> DAC_FORCE_DATA_SEL) & 3;
        const uint32_t rgb = (sel == 3) ? 7 : (1u << sel);

        v |= (rgb << DAC_CMP_OUT_SHIFT) | ((rgb == 7) ? (8u << DAC_CMP_OUT_SHIFT) : 0);
    }
    /* The monitor detection circuit finds the same monitor [1]. */
    if (v & CRT_DETECTION_ON)
        v |= CRT_SENSE;
    *val = v;
    return 1;
}

/* The VGA DAC ports reach the palette RAM PALETTE_DATA does, of 8 bits a
   channel: with DAC_8BIT_EN clear, 6-bit writes at 3C9h shift left by 2
   and reads right by 2 [1]. The core's 8-bit RAMDAC with its shift, as
   vid_bochs_vbe.c does. */
static void
dac_width(radeon_t *dev)
{
    if (stored(dev, RADEON_DAC_CNTL) & DAC_8BIT_EN)
        dev->svga.adv_flags &= ~FLAG_RAMDAC_SHIFT;
    else
        dev->svga.adv_flags |= FLAG_RAMDAC_SHIFT;
}

/* PALETTE_DATA's width: 8 bits a channel with DAC_8BIT_EN, otherwise 6,
   shifted left by 2 into the palette on a write and right by 2 on a read
   [1]. On the RV100 the 6-bit DAC is the VGA's alone: its BIOS shifts
   6-bit values left by 2 itself before it writes them in an extended
   mode, and writes them as they are in a VGA mode (RE: Radeon 7000 PCI
   113-85534-101 @c000:52d5 VBE 4F09h, @c000:7043 the mode set's palette);
   the R100's writes them as they are in both (RE: Radeon 7200
   113-70702-100 @c000:4723, @c000:6402). Reads take the writes' width
   (modelled): the 7000 BIOS's DAC state save reads PALETTE_DATA and its
   restore writes the values back (@c000:70a1, @c000:70cc). */
static int
palette_dac8(const radeon_t *dev)
{
    return (stored(dev, RADEON_DAC_CNTL) & DAC_8BIT_EN) || (dev->chip->pal6_vga && extended(dev));
}

/* The palette has one internal index, which W_INDEX [7:0] and R_INDEX
   [23:16] both read: the field at shift of index, just set or moved on
   by a data access, sets it [1]. */
static void
palette_index(radeon_t *dev, uint32_t index, unsigned shift)
{
    const uint32_t i = (index >> shift) & 0xff;

    dev->disp.palette.index = i | (i << PALETTE_R_INDEX);
}

static int
display_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    radeon_t     *dev  = (radeon_t *) regs->priv;
    const svga_t *svga = &dev->svga;

    (void) mask;
    switch (off) {
        case RADEON_CRTC_EXT_CNTL:
            *val = (stored(dev, off) & ~(VCRTC_IDX << VCRTC_IDX_SHIFT)) | ((uint32_t) svga->crtcreg << VCRTC_IDX_SHIFT);
            return 1;
        case RADEON_DAC_CNTL:
            return dac_cntl_read(dev, val);
        case RADEON_CRTC_STATUS:
            /* A held CRTC sits at the display's end: in vertical blank. */
            *val = ((svga->dispon && !crtc_held(dev)) ? 0 : CRTC_VBLANK_CUR)
                | (dev->disp.vblank_save ? CRTC_VBLANK_SAVE : 0) | ((vcount(dev) & 1) ? CRTC_VLINE_SYNC : 0)
                | ((dev->disp.frame & 1) ? CRTC_FRAME : 0);
            return 1;
        case RADEON_PALETTE_DATA:
            *val = ati_palette_read(&dev->disp.palette, &dev->svga, palette_dac8(dev));
            palette_index(dev, dev->disp.palette.index, PALETTE_R_INDEX);
            return 1;
        case RADEON_PALETTE_30_DATA:
            *val = ati_palette_read30(&dev->disp.palette, &dev->svga);
            palette_index(dev, dev->disp.palette.index, PALETTE_R_INDEX);
            return 1;
        case RADEON_PALETTE_INDEX:
            *val = dev->disp.palette.index;
            return 1;
        case RADEON_CRTC_VLINE_CRNT_VLINE:
            *val = stored(dev, off) | (((uint32_t) vcount(dev) & 0xfff) << CRTC_CRNT_SHIFT);
            return 1;
        case RADEON_CRTC_CRNT_FRAME:
            *val = dev->disp.frame;
            return 1;
        case RADEON_CRTC_GUI_TRIG_VLINE:
            *val = stored(dev, off) | (radeon_display_vline(dev) ? GUI_TRIG_ACTIVE : 0);
            return 1;
        case RADEON_CRTC_OFFSET:
        case RADEON_CRTC_OFFSET_RIGHT:
        case RADEON_CRTC_OFFSET_CNTL:
            *val = ((off == RADEON_CRTC_OFFSET) ? dev->disp.offset : stored(dev, off))
                | (dev->disp.pending ? CRTC_GUI_TRIG_OFFSET : 0) | (dev->disp.lock ? CRTC_OFFSET_LOCK : 0)
                | ((off == RADEON_CRTC_OFFSET_CNTL) ? stereo_sync(dev) : 0);
            return 1;
        case RADEON_CUR_OFFSET:
        case RADEON_CUR_HORZ_VERT_POSN:
        case RADEON_CUR_HORZ_VERT_OFF:
            *val = ati_cursor_regs_read(&dev->disp.cur, (ati_cursor_reg_t) ((off - RADEON_CUR_OFFSET) >> 2));
            return 1;
        case RADEON_DAC_CRC_SIG1:
        case RADEON_DAC_CRC_SIG1 + 4:
            *val = dev->disp.crc_sig[(off - RADEON_DAC_CRC_SIG1) >> 2];
            return 1;
        default:
            return 0;
    }
}

static int
display_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    static const uint32_t cur_rw[ATI_CURSOR_REGS] = { CUR_OFFSET_RW, CUR_POSN_RW, CUR_OFF_RW };
    radeon_t             *dev                     = (radeon_t *) regs->priv;
    svga_t               *svga                    = &dev->svga;

    switch (off) {
        case RADEON_CRTC_EXT_CNTL:
            /* VCRTC_IDX_MASTER is the index ports 3B4h and 3D4h set [1]. */
            ati_regs_store(regs, off, val, mask);
            if (mask & (VCRTC_IDX << VCRTC_IDX_SHIFT))
                svga->crtcreg = (val >> VCRTC_IDX_SHIFT) & VCRTC_IDX;
            radeon_vga_page(dev);
            break;
        case RADEON_DAC_CNTL:
            {
                const uint32_t was = stored(dev, off);

                ati_regs_store(regs, off, val, mask);
                if (mask & (0xffu << DAC_MASK_SHIFT))
                    svga->dac_mask = (uint8_t) (val >> DAC_MASK_SHIFT);
                dac_width(dev);
                crc_control(dev, was);
                break;
            }
        case RADEON_CRTC_STATUS:
            if (val & CRTC_VBLANK_SAVE)
                dev->disp.vblank_save = 0;
            return 1;
        case RADEON_PALETTE_INDEX:
            /* A write of both indices sets the write index's [1]. */
            if (mask & 0xff)
                palette_index(dev, val, PALETTE_W_INDEX);
            else if (mask & (0xffu << PALETTE_R_INDEX))
                palette_index(dev, val, PALETTE_R_INDEX);
            return 1;
        case RADEON_PALETTE_DATA:
            ati_palette_write(&dev->disp.palette, svga, val, mask, palette_dac8(dev));
            palette_index(dev, dev->disp.palette.index, PALETTE_W_INDEX);
            radeon_display_palette_touched(dev);
            return 1;
        case RADEON_PALETTE_30_DATA:
            ati_palette_write30(&dev->disp.palette, svga, val, mask);
            palette_index(dev, dev->disp.palette.index, PALETTE_W_INDEX);
            radeon_display_palette_touched(dev);
            return 1;
        case RADEON_CRTC_OFFSET:
            dev->disp.offset  = ((dev->disp.offset & ~mask) | (val & mask)) & CRTC_OFFSET_ADDR;
            dev->disp.pending = 1;
            fallthrough;
        case RADEON_CRTC_OFFSET_RIGHT:
        case RADEON_CRTC_OFFSET_CNTL:
            if (off != RADEON_CRTC_OFFSET)
                ati_regs_store(regs, off, val, mask);
            if (mask & CRTC_OFFSET_LOCK)
                dev->disp.lock = !!(val & CRTC_OFFSET_LOCK);
            if (off != RADEON_CRTC_OFFSET_CNTL)
                return 1;
            break;
        case RADEON_CUR_OFFSET:
        case RADEON_CUR_HORZ_VERT_POSN:
        case RADEON_CUR_HORZ_VERT_OFF:
            {
                const ati_cursor_reg_t reg = (ati_cursor_reg_t) ((off - RADEON_CUR_OFFSET) >> 2);

                if (ati_cursor_regs_write(&dev->disp.cur, reg, val, mask, cur_rw[reg]))
                    cursor_update(dev);
                return 1;
            }
        case RADEON_CUR_CLR0:
        case RADEON_CUR_CLR1:
        case RADEON_CRTC_VLINE_CRNT_VLINE:
        case RADEON_CRTC_GUI_TRIG_VLINE:
        case RADEON_DAC_CNTL2:
            ati_regs_store(regs, off, val, mask);
            return 1;
        case RADEON_DAC_EXT_CNTL:
        case RADEON_DAC_MACRO_CNTL:
            ati_regs_store(regs, off, val, mask);
            dac_lookup(dev);
            break;
        case RADEON_CRTC_H_TOTAL_DISP:
        case RADEON_CRTC_H_TOTAL_DISP + 4:
        case RADEON_CRTC_H_TOTAL_DISP + 8:
        case RADEON_CRTC_H_TOTAL_DISP + 12:
            ati_regs_store(regs, off, val, mask);
            mirror_to_vga(dev, off);
            break;
        default:
            ati_regs_store(regs, off, val, mask);
            break;
    }
    /* The rest set the display. */
    redraw(dev);
    svga_recalctimings(svga);
    return 1;
}

static const ati_regs_block_t display_blocks[] = {
    { RADEON_CRTC_GEN_CNTL,     RADEON_CRTC_STATUS,       display_read, display_write },
    { RADEON_DAC_CNTL2,         RADEON_DAC_CNTL2,         display_read, display_write },
    { RADEON_PALETTE_INDEX,     RADEON_PALETTE_30_DATA,   display_read, display_write },
    { RADEON_CRTC_H_TOTAL_DISP, RADEON_DISPLAY_BASE_ADDR, display_read, display_write },
    { RADEON_CUR_OFFSET,        RADEON_CUR_CLR1,          display_read, display_write },
    { RADEON_CRTC_MORE_CNTL,    RADEON_DAC_EXT_CNTL,      display_read, display_write },
    { RADEON_FP_HORZ_STRETCH,   RADEON_FP_VERT_STRETCH,   display_read, display_write },
    { RADEON_ICON_OFFSET,       RADEON_ICON_OFFSET,       display_read, display_write },
    { RADEON_DAC_MACRO_CNTL,    RADEON_DISP_PWR_MAN,      display_read, display_write },
    { RADEON_DAC_CRC_SIG1,      RADEON_DAC_CRC_SIG1 + 4,  display_read, display_write },
};

/* Reset values and writable bits [1]. */
static const ati_regs_def_t display_defs[] = {
    { RADEON_CRTC_GEN_CNTL,          CRTC_GEN_CNTL_RESET,               CRTC_GEN_CNTL_RW    },
    { RADEON_CRTC_EXT_CNTL,          0,                                 CRTC_EXT_CNTL_RW    },
    { RADEON_DAC_CNTL,               DAC_RANGE_CNTL_RESET | DAC_CMP_EN, DAC_CNTL_RW         },
    { RADEON_DAC_CNTL2,              DAC2_CMP_EN,                       DAC_CNTL2_RW        },
    { RADEON_DAC_EXT_CNTL,           0,                                 DAC_EXT_CNTL_RW     },
    { RADEON_CRTC_H_TOTAL_DISP,      0,                                 0x01ff03ff          },
    { RADEON_CRTC_H_TOTAL_DISP + 4,  0,                                 0x17bf1fff          },
    { RADEON_CRTC_H_TOTAL_DISP + 8,  0,                                 0x0fff0fff          },
    { RADEON_CRTC_H_TOTAL_DISP + 12, 0,                                 0x009f0fff          },
    { RADEON_CRTC_VLINE_CRNT_VLINE,  0,                                 CRTC_VLINE          },
    { RADEON_CRTC_GUI_TRIG_VLINE,    0,                                 GUI_TRIG_VLINE_RW   },
    { RADEON_CRTC_OFFSET_RIGHT,      0,                                 CRTC_OFFSET_ADDR    },
    { RADEON_CRTC_OFFSET_CNTL,       CRTC_OFFSET_CNTL_RESET,            CRTC_OFFSET_CNTL_RW },
    { RADEON_CRTC_PITCH,             0,                                 0x07ff07ff          },
    { RADEON_OVR_CLR,                0,                                 COLOR_RW            },
    { RADEON_OVR_WID_LEFT_RIGHT,     0,                                 0x007f007f          },
    { RADEON_OVR_WID_LEFT_RIGHT + 4, 0,                                 0x03ff03ff          },
    { RADEON_DISPLAY_BASE_ADDR,      0,                                 DISPLAY_BASE_RW     },
    { RADEON_CRTC_MORE_CNTL,         0,                                 CRTC_MORE_CNTL_RW   },
    { RADEON_ICON_OFFSET,            0,                                 ICON_OFFSET_RW      },
    { RADEON_GRPH_BUFFER_CNTL,       GRPH_BUFFER_CNTL_RESET,            GRPH_BUFFER_CNTL_RW },
    { RADEON_CUR_CLR0,               0,                                 COLOR_RW            },
    { RADEON_CUR_CLR1,               0,                                 COLOR_RW            },
    { RADEON_DAC_MACRO_CNTL,         DAC_MACRO_CNTL_RESET,              DAC_MACRO_CNTL_RW   },
    { RADEON_DISP_PWR_MAN,           DISP_PWR_MAN_RESET,                DISP_PWR_MAN_RW     },
};

const ati_regs_table_t radeon_display_regs = {
    display_blocks, sizeof(display_blocks) / sizeof(display_blocks[0]), display_defs,
    sizeof(display_defs) / sizeof(display_defs[0])
};

/* A palette entry written: the DAC's output follows while it forces
   data or powers a gun down. */
void
radeon_display_palette_touched(radeon_t *dev)
{
    dev->disp.palette.lut_dirty = 1;
    if (dac_forced(dev))
        dac_lookup(dev);
}

/* The PCI power state written: outside D0 the DAC is down by itself [1]
   and the display blanks; back in D0 every line shows again. */
void
radeon_display_power(radeon_t *dev)
{
    redraw(dev);
    svga_recalctimings(&dev->svga);
}

/* A VGA CRTC register written. Its mirror bits are the extended CRTC's,
   which an extended mode shows at once [1]. CR0C and CR0D, the VGA start
   address, move a VGA mode's frame only: an extended frame starts at
   CRTC_OFFSET [1]. The VGA CRTC latches a write at once; an extended
   frame keeps its scan from 0. */
void
radeon_display_vga_crtc(radeon_t *dev, uint8_t crt)
{
    if (mirror_from_vga(dev, crt) && extended(dev)) {
        redraw(dev);
        svga_recalctimings(&dev->svga);
    }
    if (extended(dev))
        dev->svga.memaddr_latch = 0;
}

/* In extended modes the VGA DAC ports reach the palette only with
   DAC_VGA_ADR_EN [1]. */
int
radeon_display_vga_dac(const radeon_t *dev)
{
    return !extended(dev) || (stored(dev, RADEON_DAC_CNTL) & DAC_VGA_ADR_EN);
}

int
radeon_display_flip_pending(const radeon_t *dev)
{
    return dev->disp.pending;
}

/* The raster between START and END, inclusive, or outside them with
   INV [1]. The svga core starts a frame's first line with its count still
   at vtotal. */
int
radeon_display_vline(const radeon_t *dev)
{
    const uint32_t v      = stored(dev, RADEON_CRTC_GUI_TRIG_VLINE);
    const int      vc     = vcount(dev);
    const int      line   = (vc == dev->svga.vtotal) ? 0 : vc;
    const int      inside = (line >= (int) (v & 0xfff)) && (line <= (int) ((v >> 16) & 0xfff));

    return inside != !!(v & GUI_TRIG_INV);
}

/* A line's end, its horizontal blank: with CRTC_OFFSET_FLIP_CNTL the
   offset written is taken here, not in the retrace [1]. */
static void
radeon_line(svga_t *svga)
{
    radeon_t *dev = (radeon_t *) svga->priv;

    if ((stored(dev, RADEON_CRTC_OFFSET_CNTL) & CRTC_OFFSET_FLIP_CNTL) && offset_take(dev))
        sources_land(dev);
    radeon_cp_line(dev);
}

void
radeon_display_init(radeon_t *dev)
{
    dev->svga.vblank_start   = radeon_vblank_start;
    dev->svga.vsync_callback = radeon_vsync;
    dev->svga.line_callback  = radeon_line;
    dev->svga.hwcursor_draw  = radeon_cursor_draw;
    svga_set_ramdac_type(&dev->svga, RAMDAC_8BIT);
    timer_add(&dev->disp.vline_timer, radeon_vline, dev, 0);
    timer_add(&dev->disp.take_timer, radeon_take_line, dev, 0);
}

void
radeon_display_reset(radeon_t *dev)
{
    timer_disable(&dev->disp.vline_timer);
    timer_disable(&dev->disp.take_timer);
    memset(&dev->disp.palette, 0, sizeof(dev->disp.palette));
    memset(&dev->disp.cur, 0, sizeof(dev->disp.cur));
    dev->disp.palette.lut_dirty = 1;
    dev->disp.offset            = 0;
    dev->disp.taken             = 0;
    dev->disp.pending           = 0;
    dev->disp.lock              = 0;
    dev->disp.vblank_save       = 0;
    dev->disp.frame             = 0;
    dev->disp.cur_en            = 0;
    dev->disp.crc_state         = CRC_IDLE;
    dev->disp.crc_sig[0]        = 0;
    dev->disp.crc_sig[1]        = 0;
    dev->svga.dac_mask          = 0xff;
    /* The VGA CRTC's mirror bits reset with the extended registers. */
    for (uint32_t reg = RADEON_CRTC_H_TOTAL_DISP; reg <= RADEON_CRTC_H_TOTAL_DISP + 12; reg += 4)
        mirror_to_vga(dev, reg);
    dac_width(dev);
    dac_lookup(dev);
    svga_recalctimings(&dev->svga);
}
