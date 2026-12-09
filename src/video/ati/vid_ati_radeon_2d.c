/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the 2D engine's R100 parts. The
 *          datapath is the Rage 128's (vid_ati_2d.c); here is how the
 *          R100 differs [1]:
 *
 *          - A surface is an engine address, a pitch in bytes and a
 *            tiling: DST_OFFSET, DST_PITCH and DST_TILE, or packed in
 *            DST_PITCH_OFFSET, offset >> 10 in [21:0], pitch / 64 in
 *            [29:22] and the tiling in [31:30], 1 macro, 2 micro, 3
 *            both. The source has the macro tiling only, bit 30. The RRG
 *            gives DST_OFFSET and SRC_OFFSET in 1 KB units and DST_PITCH
 *            and SRC_PITCH in 64-byte ones, and notes for each that only
 *            bits 3:0 are hardwired to zero; ATI's drivers go by the
 *            note. The 7189 driver uploads a texture's mip levels with
 *            host data 16 or 32 bytes a line at 32-byte steps
 *            (3DMark2000's shadow: DST_PITCH 20h at E309F000h, then 10h
 *            at F200h, F280h, F2C0h and F2E0h), and Catalyst 6.2 writes
 *            DST_OFFSET at 32-byte steps on the RV100 too. So an offset
 *            and a pitch clear bits 3:0 only; the packed form holds what
 *            its fields can.
 *          - DP_GUI_MASTER_CNTL bits 0 to 3 clear select the default
 *            surface and scissor as an operation uses them, not as the
 *            GMC is written (vid_ati_2d.c, ati_2d_clip).
 *          - A scissor's bottom-right corner lies outside it.
 *          - Color compare function 4 draws where the color differs from
 *            its key and 5 where it equals it, the RRG's 4 and 5 swapped.
 *            ATI's XP drivers (in-box, Catalyst 6.11) send GDI's
 *            transparent blits as TRANS_BITBLT with CLR_CMP_CNTL
 *            01000004h and the transparent color as the source key
 *            (traces); the DDX keys with 4 too, noting the Rage 128's
 *            documents say otherwise [2], and ATI's radeon.h names 4
 *            COMPARE_SRC_NOT_EQUAL [4].
 *          - Host data passes through a ring of eight dwords kept from op
            to op; an op HOST_DATA_LAST ends short takes the rest from
            the ring's slots in turn (ati-tests' host-data fixture [5]).
            RBBM_GUICNTL HOST_DATA_SWAP swaps each host-data dword [1].
          - A source CLUT of 256 entries in the destination format
 *            translates an 8 bpp source, source datatype 5 (GMC bit 27
 *            GMC_SRC_DATATYPE2 and GMC_SRC_DATATYPE 1) [1]. It is
 *            loaded through SRC_CLUT_ADDRESS and SRC_CLUT_DATA, each
 *            entry written stepping the address, as PALETTE_DATA steps
 *            its index (the RRG does not say; modeled), or by packet
 *            LOAD_PALETTE (2Ch): SCALE_DATATYPE 1 or 2 for 16 or 256
 *            entries, then the entries from the first [3]. The Windows
 *            XP in-box Direct3D driver uploads a palettized texture so:
 *            one LOAD_PALETTE of 256 RGB565 entries, then 0x94 packets
 *            of 8 bpp indices into the texture, GMC 5CCC14F2h.
 *          - The engine reaches the chip's address space through the
 *            memory controller (vid_ati_radeon_mc.c): a window inside
 *            MC_FB_LOCATION is drawn in video memory, tiled or not; one
 *            elsewhere, the PCI GART's window or the bus, is copied in
 *            and written back, tiled or not: the tiling is the
 *            surface's, its offset an MC address [1].
 *          - DP_DST_ENDIAN and DP_SRC_ENDIAN swap each memory dword of
 *            the destination and of a memory source, as HOST_DATA_SWAP
 *            swaps host data [1].
 *          - Brush type 14 is a solid foreground ([1], p. 2-94); a packet
 *            sends it in one dword, as type 13 [3].
 *          - The 8x8 mono brush takes its leftmost pixel from bit 0 with
 *            GMC [14] clear, not bit 7 as [1] (p. 2-94) gives for mono
 *            data: ATI's XP 2D driver draws it with the bit clear and
 *            bit-reverses GDI's rows for the R100 and RV100, not for the
 *            R200 [7]; the DDX flags the bits LSB first before the RV200
 *            [2]. No driver sets the bit for it; set, bit 0 as [1] says.
 *          - DP_CNTL [4:3] is DST_TILE, written and read through either
 *            register [1], [2], not the Rage 128's DST_X_TILE and
 *            DST_Y_TILE, which move the position after an operation.
 *          - DST_LINE_START, DST_LINE_END and DST_LINE_PATCOUNT, at the
 *            Rage 128's LEAD_BRES offsets, draw a line: a START write
 *            clears the pattern counter, an END write draws from the
 *            start to the end and moves the start to the end [1]. The
 *            end is left out: the DDX draws it apart unless XAA omits it
 *            [2]. The walk and brush are the packet line's; the counter
 *            is where a 32x1 pattern starts, as the DDX's dashed lines
 *            write it after START, and goes on past each line
 *            (modeled).
 *          - No destination cache is kept: DSTCACHE_CTLSTAT and
 *            RB2D_DSTCACHE_CTLSTAT read 0, DC_BUSY [31] clear, so a
 *            driver's flush and poll [8] ends at once.
 *
 *          The command processor runs packets as they are fetched
 *          (vid_ati_radeon_cp.c), so an operation is drawn at its packet
 *          or register write; the engine time line then keeps the 2D
 *          engine busy for the bytes it read and wrote, at SCLK
 *          (vid_ati_radeon_engine.c).
 *
 *          Catalyst 6.2 on Windows 98 draws its desktop with CP packets
 *          only: DEFAULT_PITCH_OFFSET 43380460h, a macro-tiled surface of
 *          768 bytes a line at E0118000h, DEFAULT_SC_BOTTOM_RIGHT
 *          01E00280h, and GMC bits 0 to 3 clear in most packets.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: RBBM_GUICNTL
 *              (p. 2-81), DST_OFFSET and DST_PITCH (p. 2-89),
 *              DST_PITCH_OFFSET and DEFAULT_PITCH_OFFSET (pp. 2-90 to
 *              2-91, the tilings), DP_GUI_MASTER_CNTL (pp. 2-92 to 2-93),
 *              SRC_OFFSET and SRC_PITCH (p. 2-111), DP_DST_ENDIAN and
 *              DP_SRC_ENDIAN (p. 2-113), DST_LINE_START to
 *              DST_LINE_PATCOUNT (pp. 2-114 to 2-115), DP_CNTL and
 *              DP_DATATYPE (pp. 2-116 to 2-117), DST_TILE and SRC_TILE
 *              (pp. 2-119 to 2-120), SRC_CLUT_ADDRESS to
 *              SRC_CLUT_DATA_RD (p. 2-120), DSTCACHE_CTLSTAT (p. 2-123).
 *
 *          [2] xf86-video-ati, radeon_reg.h (DP_DST_TILE_*,
 *              RB2D_DSTCACHE_CTLSTAT and DSTCACHE_CTLSTAT) and
 *              radeon_accelfuncs.c (RADEONAccelInit,
 *              RADEONSetupForMono8x8PatternFill, RADEONSetClippingRectangle,
 *              RADEONSetTransparency, RADEONSubsequentSolidTwoPointLine,
 *              RADEONSubsequentDashedTwoPointLine).
 *
 *          [3] AMD, "Radeon R5xx Acceleration", v1.5, BRUSH_TYPE
 *              (6.2.2) and LOAD_PALETTE (6.2.2.12).
 *
 *          [4] Linux, include/video/radeon.h (radeonfb), the CLR_CMP_CNTL
 *              constants.
 *
 *          [5] cjab, ati-tests, tests/r100/host_data.c and its fixture
 *              host_data_256_bit_buffer (video memory dumped from a real
 *              R100), https://codeberg.org/cjab/ati-tests.
 *
 *          [6] radeontool register dumps of an RV100 (1002:053A) after
 *              POST, Launchpad bug 272991,
 *              https://bugs.launchpad.net/ubuntu/+source/
 *              xserver-xorg-video-ati/+bug/272991.
 *
 *          [7] ATI 6.13.3276 for Windows XP (wxpradeon6133276.exe): the 2D
 *              driver ati2dvag's brush realisation and GMC templates
 *              (520030F0h to 520036F0h), the miniport ati2mtag's chip
 *              family table (decompiled).
 *
 *          [8] Linux, drivers/video/fbdev/aty/radeon_base.c
 *              (radeon_engine_flush: DSTCACHE_CTLSTAT Fh, then a poll of
 *              DC_BUSY).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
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
#include <86box/plat_unused.h>
#include "vid_ati_radeon.h"

/* The R100's own surface registers [1]. */
#define DST_OFFSET               0x1404
#define DST_PITCH                0x1408
#define SRC_OFFSET               0x15ac
#define SRC_PITCH                0x15b0
#define DP_DST_ENDIAN            0x15d0
#define DP_SRC_ENDIAN            0x15d4
#define DEFAULT2_SC_BOTTOM_RIGHT 0x16dc
#define DEFAULT_PITCH_OFFSET     0x16e0
#define DEFAULT2_PITCH_OFFSET    0x16f8
#define DST_TILE                 0x1700
#define SRC_TILE                 0x1704
#define DST_LINE_START           0x1600
#define DST_LINE_END             0x1604
#define DST_LINE_PATCOUNT        0x1608
#define DSTCACHE_MODE            0x1710
#define DSTCACHE_CTLSTAT         0x1714
#define RBBM_GUICNTL             0x172c
#define SRC_CLUT_ADDRESS         0x1780
#define SRC_CLUT_DATA            0x1784
#define SRC_CLUT_DATA_RD         0x1788
#define RB2D_DSTCACHE_MODE       0x3428
#define RB2D_DSTCACHE_CTLSTAT    0x342c

#define OP_LOAD_PALETTE          0x2c

#define OFFSET_ZERO              0x0000000f /* an offset's bits 3:0 read 0 */
#define PITCH_BYTES              0x00003ff0 /* DST_PITCH [13:0], bits 3:0 read 0 */
#define PACKED_STEPS             0x00003fc0 /* the 64-byte steps the packed form holds */
#define TILE_SHIFT               30
#define DST_TILES                0xc0000000 /* macro [30], micro [31] */
#define SRC_TILES                0x40000000 /* macro only */
#define PACKED_OFF               0x003fffff
#define PACKED_PITCH             22
#define DP_CNTL_DST_TILE         0x00000018 /* DP_CNTL [4:3], DST_TILE */
#define LINE_XY                  0x3fff3fff /* DST_LINE_START and _END: y [29:16], x [13:0] */
#define LINE_PATCOUNT            0x0000001f

static radeon_t *
chip_dev(ati_2d_t *e)
{
    return (radeon_t *) e->priv;
}

static ati_2d_surface_t *
side_surface(ati_2d_t *e, ati_2d_side_t side)
{
    return (side == ATI_2D_DST) ? &e->dst : &e->src;
}

/* A packed *_PITCH_OFFSET value as a surface, and back. */
static ati_2d_surface_t
unpack(uint32_t v, uint32_t tiles)
{
    ati_2d_surface_t s;

    s.offset = (v & PACKED_OFF) << 10;
    s.pitch  = (((v >> PACKED_PITCH) & 0xff) << 6) | (v & tiles);
    return s;
}

static uint32_t
pack(const ati_2d_surface_t *s)
{
    return ((s->offset >> 10) & PACKED_OFF) | (((s->pitch & PACKED_STEPS) >> 6) << PACKED_PITCH)
        | (s->pitch & DST_TILES);
}

static void
radeon_2d_pitch_offset(ati_2d_t *e, ati_2d_side_t side, uint32_t val)
{
    *side_surface(e, side) = unpack(val, (side == ATI_2D_DST) ? DST_TILES : SRC_TILES);
}

static radeon_tiling_t
surface_tiling(uint32_t pitch)
{
    switch (pitch >> TILE_SHIFT) {
        case 0:
            return RADEON_TILE_LINEAR;
        case 1:
            return RADEON_TILE_MACRO;
        case 2:
            return RADEON_TILE_MICRO;
        default:
            return RADEON_TILE_MACRO_MICRO;
    }
}

/* The lines of a tile, the band a tiled surface's rows go in. */
static int
band_lines(radeon_tiling_t tiling)
{
    switch (tiling) {
        case RADEON_TILE_MACRO:
            return 8;
        case RADEON_TILE_MACRO_MICRO:
            return 16;
        case RADEON_TILE_MICRO:
            return 2;
        default:
            return 1;
    }
}

/* Swaps each dword of a staged window by its side's swap, which undoes
   itself. */
static void
stage_swap(struct radeon_2d_stage *st)
{
    for (uint32_t i = 0; st->swap && (i + 4 <= st->len); i += 4) {
        uint32_t v;

        memcpy(&v, &st->buf[i], 4);
        v = radeon_mc_swap(v, st->swap);
        memcpy(&st->buf[i], &v, 4);
    }
}

/* The window of surface s over columns x0 to x1 and rows y0 to y1: in
   video memory when all of its bytes are in MC_FB_LOCATION's window,
   else copied in through the memory controller, a tiled one by its
   bands of tiles. DP_DST_ENDIAN and DP_SRC_ENDIAN swap each memory dword
   the engine writes to the destination or reads from the source, the
   swaps of HOST_DATA_SWAP [1]: a window under a swap is copied in by
   whole dwords, swapped, and swapped back as it is written. */
static int
radeon_2d_window(ati_2d_t *e, ati_2d_side_t side, const ati_2d_surface_t *s, int bpp, gfx3d_format_t format,
                 int x0, int y0, int x1, int y1, ati_2d_window_t *w)
{
    radeon_t               *dev    = chip_dev(e);
    struct radeon_2d_stage *st     = &dev->stage[side];
    const uint32_t          pitch  = s->pitch & PITCH_BYTES;
    const radeon_tiling_t   tiling = surface_tiling(s->pitch);
    const int64_t           band   = band_lines(tiling);
    const unsigned          swap   = ati_regs_stored(&dev->regs, (side == ATI_2D_DST) ? DP_DST_ENDIAN : DP_SRC_ENDIAN) & 3;
    int64_t                 lo;
    int64_t                 hi;
    uint32_t                vram_lo;
    uint32_t                vram_hi;

    memset(w, 0, sizeof(ati_2d_window_t));
    w->surface.format = format;
    if (tiling == RADEON_TILE_LINEAR) {
        lo = (int64_t) y0 * pitch + (int64_t) ((x0 < 0) ? x0 : 0) * bpp;
        hi = (int64_t) y1 * pitch + ((int64_t) x1 + 1) * bpp;
    } else {
        if ((x0 < 0) || (y0 < 0))
            return 0; /* a tiled surface has no layout above or left of its origin */
        lo = (y0 / band) * band * pitch;
        hi = (y1 / band + 1) * band * pitch;
    }
    lo += s->offset;
    hi += s->offset;
    if (swap) {
        lo &= ~3ll;
        hi = (hi + 3) & ~3ll;
    }
    if (!swap && (lo >= 0) && (hi <= 0x100000000ll) && radeon_mc_vram(dev, (uint32_t) lo, &vram_lo)
        && radeon_mc_vram(dev, (uint32_t) (hi - 1), &vram_hi) && (vram_hi >= vram_lo)) {
        radeon_tile_buffer(&w->surface.buffer, tiling, (vram_lo - (uint32_t) (lo - s->offset)) & dev->vram_mask,
                           pitch, (unsigned) bpp);
        w->surface.wrap = 1;
        return 1;
    }
    if ((lo < 0) || (hi > 0x100000000ll))
        return 0;
    st->addr = (uint32_t) lo;
    st->len  = (uint32_t) (hi - lo);
    if (st->len > st->room) {
        uint8_t *buf = (uint8_t *) realloc(st->buf, st->len);

        if (!buf)
            return 0;
        st->buf  = buf;
        st->room = st->len;
    }
    radeon_mc_read(dev, st->addr, st->buf, st->len);
    st->swap = swap;
    stage_swap(st);
    radeon_tile_buffer(&w->surface.buffer, tiling, s->offset - st->addr, pitch, (unsigned) bpp);
    w->memory.base           = st->buf;
    w->memory.size           = st->len;
    w->surface.buffer.memory = &w->memory;
    w->stage                 = st;
    return 1;
}

static void
radeon_2d_commit(ati_2d_t *e, ati_2d_window_t *w)
{
    struct radeon_2d_stage *st = (struct radeon_2d_stage *) w->stage;

    stage_swap(st);
    radeon_mc_write(chip_dev(e), st->addr, st->buf, st->len);
    w->stage = NULL;
}

static void
radeon_2d_release(UNUSED(ati_2d_t *e), ati_2d_window_t *w)
{
    w->stage = NULL;
}

static void
radeon_2d_blit(ati_2d_t *e, const gfx3d_blit_t *op)
{
    ati_lane_t *lane = &chip_dev(e)->lane;

    gfx3d_guard_take(lane->guard);
    gfx3d_blit(lane->renderer, op);
    gfx3d_guard_blitted(lane->guard, op, NULL);
    gfx3d_guard_give(lane->guard);
    radeon_engine_draw(chip_dev(e), RADEON_ENGINE_2D, (gfx3d_coverage_t) { 0, (uint64_t) ati_2d_op_bytes(e, op, NULL) });
}

static void
radeon_2d_blit_line(ati_2d_t *e, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                    gfx3d_line_pattern_t *pattern)
{
    ati_lane_t *lane = &chip_dev(e)->lane;

    gfx3d_guard_take(lane->guard);
    gfx3d_blit_line(lane->renderer, op, walk, pattern);
    gfx3d_guard_blitted(lane->guard, op, walk);
    gfx3d_guard_give(lane->guard);
    radeon_engine_draw(chip_dev(e), RADEON_ENGINE_2D, (gfx3d_coverage_t) { 0, (uint64_t) ati_2d_op_bytes(e, op, walk) });
}

static const uint32_t *
radeon_2d_src_clut(ati_2d_t *e)
{
    return chip_dev(e)->src_clut;
}

static unsigned
radeon_2d_glyph_headers(ati_2d_t *e)
{
    return radeon_cp_ucode_build(chip_dev(e))->glyph_headers;
}

/* RBBM_GUICNTL HOST_DATA_SWAP [1:0] swaps each host-data dword, the
   four swaps the engines' fetches use [1]. */
static uint32_t
radeon_2d_host_word(ati_2d_t *e, uint32_t val)
{
    return radeon_mc_swap(val, ati_regs_stored(&chip_dev(e)->regs, RBBM_GUICNTL));
}

static const ati_2d_chip_t radeon_2d_chip = {
    .defaults_at_use     = 1,
    .scissor_exclusive   = 1,
    .clr_cmp_4_unequal   = 1,
    .hostdata_ring       = 1,
    .brush_14_solid      = 1,
    .brush_8x8_lsb_first = 1,
    .host_word           = radeon_2d_host_word,
    .pitch_offset        = radeon_2d_pitch_offset,
    .window              = radeon_2d_window,
    .commit              = radeon_2d_commit,
    .release             = radeon_2d_release,
    .blit                = radeon_2d_blit,
    .blit_line           = radeon_2d_blit_line,
    .src_clut            = radeon_2d_src_clut,
    .glyph_headers       = radeon_2d_glyph_headers,
};

/* An entry to the source CLUT at its address, which steps on. */
static void
src_clut_write(radeon_t *dev, uint32_t val, uint32_t mask)
{
    uint32_t *entry = &dev->src_clut[dev->src_clut_addr++];

    *entry = (*entry & ~mask) | (val & mask);
}

/* DST_TILE [1:0] written under its byte mask. */
static void
dst_tile_write(ati_2d_t *e, uint32_t val, uint32_t mask)
{
    const uint32_t bits = (mask & 3) << TILE_SHIFT;

    e->dst.pitch = (e->dst.pitch & ~bits) | ((val << TILE_SHIFT) & bits);
}

/* DST_LINE_END's write: the line from the start to the end, the
   pattern from the counter, which goes on past it; then the start is
   the end [1]. */
static void
dst_line(radeon_t *dev)
{
    int phase = dev->line_patcount;

    ati_2d_reg_line(&dev->gui, ati_2d_sx14(dev->line_start), ati_2d_sx14(dev->line_start >> 16),
                    ati_2d_sx14(dev->line_end), ati_2d_sx14(dev->line_end >> 16), &phase);
    dev->line_patcount = (uint8_t) (phase & LINE_PATCOUNT);
    dev->line_start    = dev->line_end;
}

/* --- Registers --- */

static int
radeon_2d_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    radeon_t *dev = (radeon_t *) regs->priv;
    ati_2d_t *e   = &dev->gui;

    switch (off) {
        case DST_OFFSET:
            *val = e->dst.offset;
            return 1;
        case DST_PITCH:
            *val = e->dst.pitch & PITCH_BYTES;
            return 1;
        case DST_TILE:
            *val = e->dst.pitch >> TILE_SHIFT;
            return 1;
        case ATI_2D_DP_CNTL:
            (void) ati_2d_reg_read(e, off, val);
            *val = (*val & ~DP_CNTL_DST_TILE) | ((e->dst.pitch >> TILE_SHIFT) << 3);
            return 1;
        case SRC_OFFSET:
            *val = e->src.offset;
            return 1;
        case SRC_PITCH:
            *val = e->src.pitch & PITCH_BYTES;
            return 1;
        case SRC_TILE:
            *val = e->src.pitch >> TILE_SHIFT;
            return 1;
        case ATI_2D_DST_PITCH_OFFSET:
            *val = pack(&e->dst);
            return 1;
        case ATI_2D_SRC_PITCH_OFFSET:
            *val = pack(&e->src);
            return 1;
        case DEFAULT_PITCH_OFFSET:
            *val = pack(&e->def);
            return 1;
        case SRC_CLUT_ADDRESS:
            *val = dev->src_clut_addr;
            return 1;
        case SRC_CLUT_DATA_RD:
            *val = dev->src_clut[dev->src_clut_addr++];
            return 1;
        case DST_LINE_START:
            *val = dev->line_start;
            return 1;
        case DST_LINE_END:
            *val = dev->line_end;
            return 1;
        case DST_LINE_PATCOUNT:
            *val = dev->line_patcount;
            return 1;
        default:
            return ati_2d_reg_read(e, off, val);
    }
}

static int
radeon_2d_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;
    ati_2d_t *e   = &dev->gui;

#define MERGE(field, bits) ((field) = ((field) & ~(mask & (bits))) | (val & mask & (bits)))
    switch (off) {
        case DST_OFFSET:
            MERGE(e->dst.offset, ~OFFSET_ZERO);
            return 1;
        case DST_PITCH:
            MERGE(e->dst.pitch, PITCH_BYTES);
            return 1;
        case DST_TILE:
            dst_tile_write(e, val, mask);
            return 1;
        case ATI_2D_DP_CNTL:
            /* the engine's DP_CNTL keeps [4:3] clear, so no position
               advance */
            dst_tile_write(e, val >> 3, mask >> 3);
            return ati_2d_reg_write(e, off, val & ~DP_CNTL_DST_TILE, mask);
        case SRC_OFFSET:
            MERGE(e->src.offset, ~OFFSET_ZERO);
            return 1;
        case SRC_PITCH:
            MERGE(e->src.pitch, PITCH_BYTES);
            return 1;
        case SRC_TILE:
            if (mask & 1)
                e->src.pitch = (e->src.pitch & ~SRC_TILES) | ((val & 1) << TILE_SHIFT);
            return 1;
        case DEFAULT_PITCH_OFFSET:
            e->def = unpack((pack(&e->def) & ~mask) | (val & mask), DST_TILES);
            return 1;
        case SRC_CLUT_ADDRESS:
            if (mask & 0xff)
                dev->src_clut_addr = (uint8_t) val;
            return 1;
        case SRC_CLUT_DATA:
            src_clut_write(dev, val, mask);
            return 1;
        case DST_LINE_START:
            MERGE(dev->line_start, LINE_XY);
            dev->line_patcount = 0;
            return 1;
        case DST_LINE_END:
            MERGE(dev->line_end, LINE_XY);
            dst_line(dev);
            return 1;
        case DST_LINE_PATCOUNT:
            MERGE(dev->line_patcount, LINE_PATCOUNT);
            return 1;
        default:
            return ati_2d_reg_write(e, off, val, mask);
    }
#undef MERGE
}

static const ati_regs_block_t twod_blocks[] = {
    { 0x1400, 0x17fc, radeon_2d_read, radeon_2d_write },
};

/* What the engine keeps but does not act on: the second default
   surface and scissor, which no driver traced so far uses, and the
   destination cache's modes, RB2D_DSTCACHE_MODE 300h after POST on an
   RV100 (a radeontool dump [6]; the video BIOS leaves it alone); the
   cache's controls, DSTCACHE_CTLSTAT and RB2D_DSTCACHE_CTLSTAT, whose
   Fh flushes and frees it and whose DC_BUSY [31] drivers poll until it
   clears [2][8]: with no cache kept, both read 0; and what the engine
   reads as it draws: the source and destination byte swaps
   (radeon_2d_window) and RBBM_GUICNTL, whose host-data swap
   radeon_2d_host_word reads at each host-data write. */
static const ati_regs_def_t twod_defs[] = {
    { DEFAULT2_SC_BOTTOM_RIGHT, 0,     0x3fff3fff },
    { DEFAULT2_PITCH_OFFSET,    0,     0xffffffff },
    { DP_DST_ENDIAN,            0,     0x00000003 },
    { DP_SRC_ENDIAN,            0,     0x00000003 },
    { DSTCACHE_MODE,            0,     0xffffffff },
    { RB2D_DSTCACHE_MODE,       0x300, 0xffffffff },
    { DSTCACHE_CTLSTAT,         0,     0          },
    { RB2D_DSTCACHE_CTLSTAT,    0,     0          },
    { RBBM_GUICNTL,             0,     0x00000003 },
};

const ati_regs_table_t radeon_2d_regs = {
    twod_blocks, sizeof(twod_blocks) / sizeof(twod_blocks[0]), twod_defs, sizeof(twod_defs) / sizeof(twod_defs[0])
};

/* --- The CP's packets and the lane --- */

/* LOAD_PALETTE: SCALE_DATATYPE, then the entries from the first, as
   SRC_CLUT_ADDRESS 0 and SRC_CLUT_DATA would load them [3]. */
static void
load_palette(radeon_t *dev, const uint32_t *pl, uint32_t count)
{
    const uint32_t n = (pl[0] == 1) ? 16 : (pl[0] == 2) ? 256
                                                        : 0;

    dev->src_clut_addr = 0;
    for (uint32_t i = 1; (i <= n) && (i < count); i++)
        src_clut_write(dev, pl[i], 0xffffffff);
}

/* A packet the engine does not run shows only in the trace, its dwords
   as the CP fetched them. */
void
radeon_2d_packet3(radeon_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    if (ATI_PM4_T3_OPCODE(hdr) == OP_LOAD_PALETTE) {
        if (count)
            load_palette(dev, pl, count);
        return;
    }
    (void) ati_2d_packet3(&dev->gui, hdr, pl, count);
}

/* The guard tells the colour bytes drawn, now in video memory: their
   pages changed for the display. */
static void
mark_drawn(void *priv, uint32_t offset, uint32_t size)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_mark_changed(&dev->svga, dev->vram_mask, offset, size);
}

/* The backend the lane draws on: software, on the render_threads
   option's threads, or the one RADEON_GFX3D names, a developer's switch;
   RADEON_JIT the span compiler's. With more than one thread the software
   renderer batches draws (gfx3d_batch.c), which land at the guarded
   accesses and at the display's frame start. */
int
radeon_2d_init(radeon_t *dev)
{
    const char *backend = getenv("RADEON_GFX3D");

    if (!ati_lane_open(&dev->lane, dev->svga.vram, dev->vram_size,
                       gfx3d_backend_named((backend && backend[0]) ? backend : "software"), dev->render_threads,
                       ati_lane_jit_mode("RADEON_JIT", ATI_HAVE_RECOMPILER), mark_drawn, dev))
        return 0;
    ati_2d_init(&dev->gui, &radeon_2d_chip, dev);
    return 1;
}

void
radeon_2d_close(radeon_t *dev)
{
    if (dev->lane.guard)
        radeon_2d_synchronize(dev);
    ati_2d_close(&dev->gui);
    ati_lane_close(&dev->lane);
    for (unsigned i = 0; i < 2; i++)
        free(dev->stage[i].buf);
}

/* The surfaces' registers read 0 after a reset [1]; so do the line's,
   whose reset the RRG does not give. */
void
radeon_2d_reset(radeon_t *dev)
{
    ati_2d_reset(&dev->gui);
    memset(&dev->gui.dst, 0, sizeof(dev->gui.dst));
    memset(&dev->gui.src, 0, sizeof(dev->gui.src));
    memset(&dev->gui.def, 0, sizeof(dev->gui.def));
    dev->line_start    = 0;
    dev->line_end      = 0;
    dev->line_patcount = 0;
}

void
radeon_2d_access(radeon_t *dev, uint32_t off, uint32_t size)
{
    ati_lane_access(&dev->lane, off, size);
}

void
radeon_2d_read_access(radeon_t *dev, uint32_t off, uint32_t size)
{
    ati_lane_read(&dev->lane, off, size);
}

void
radeon_2d_written(radeon_t *dev, uint32_t off, uint32_t size)
{
    ati_lane_written(&dev->lane, off, size);
}

void
radeon_2d_synchronize(radeon_t *dev)
{
    gfx3d_guard_synchronize(dev->lane.guard);
}
