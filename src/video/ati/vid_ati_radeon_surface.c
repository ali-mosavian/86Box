/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: how a colour or depth surface lies
 *          in video memory, and the host apertures' surfaces that let
 *          the CPU see a tiled one as rows.
 *
 *          A surface lies in rows of pitch bytes, in 2 KB macro tiles of
 *          256 bytes by 8 lines, or in 32-byte micro tiles of 16 bytes
 *          by 2 lines; the tiles lie side by side along bands of their
 *          height [1][3]. Inside a macro tile the bytes lie as eight
 *          rows of 256, the order xf86-video-ati computes a tiled
 *          display start in [2]. Where a band holds an even number of
 *          tiles, the tiles of each pair change places on odd bands, as
 *          ATI's XP OpenGL driver reads its colour buffer back [8]: the
 *          guide's 16-line "checkerboarding" [1]. A surface both macro
 *          and micro tiled lies in micro tiles inside macro tiles of 128
 *          bytes by 16 lines, paired the same way on 16-line bands [8].
 *          Every block that reaches a tiled surface, the host apertures
 *          here, the CRTC and the engines, takes its layout from
 *          radeon_tile_buffer, so they agree on it.
 *
 *          A depth surface lies in rows, or in the depth tiles the
 *          R100's 3D engine always writes [6]: 32-bit depth in blocks of
 *          16 x 16 pixels, 16-bit in blocks of 32 x 16, numbered along
 *          rows of the pitch's 64-byte steps. Each address bit of a
 *          pixel below 4 KB is an x or y bit, two of them XORed, or one
 *          of the block number's two low bits; from 4 KB up the address
 *          is the block number over 4.
 *
 *          Each host aperture is half of BAR0 (CONFIG_APER_SIZE), and
 *          both reach the same memory from MC_FB_START: an access
 *          reaches its offset in its aperture. HOST_PATH_CNTL's
 *          HDP_APER_CNTL puts aperture 1 above aperture 0, one aperture
 *          of BAR0's size, and the surfaces' bounds then cover all of it
 *          [1]. Linux writes it only from the RV280 on, "broken on some
 *          ASICs" before, and on an older single-function board takes
 *          twice CONFIG_APER_SIZE when the BIOS set it [5].
 *
 *          The CPU reaches a tiled surface through the SURFACEn
 *          registers: an aperture access from SURFn_LOWER to
 *          SURFn_UPPER sees the surface as rows of SURFn_PITCHSEL
 *          octwords from SURFn_LOWER, and reaches the tiled byte of the
 *          same row and column, unless SURFACE_CNTL's
 *          SURF_TRANSLATION_DIS is set or PITCHSEL is 0 [1]. The first
 *          surface whose bounds hold an access takes it (modelled). The
 *          depth tilings, TILE_MODE 2 (32-bit) and 3 (16-bit), show the
 *          depth tiles as rows the same way, each pixel of a row at its
 *          place in the tiles: the DDX gives the R100's DRI depth buffer
 *          such a surface and relies on it to translate [7]. PITCHSEL's
 *          bits below a tiling's step are ignored [1].
 *
 *          The same apertures swap bytes for a big-endian CPU: an access
 *          in a surface takes its AP0_SWP or AP1_SWP, by the aperture,
 *          one outside every surface NONSURF_AP0_SWP or NONSURF_AP1_SWP
 *          [1]. 1 swaps the bytes of each word, 2 reverses those of each
 *          dword. A surface with PITCHSEL 0 still swaps, as the DDX's
 *          front buffer surface does on a big-endian host [4], and the
 *          swaps keep to the surfaces while SURF_TRANSLATION_DIS is set
 *          [1] (the guide's NONSURF fields say "always used" then; this
 *          follows the SURF_TRANSLATION_DIS field). Code 3 is named
 *          nowhere and swaps nothing (modelled).
 *
 *          SURFACE_ACCESS_FLAGS records the host's writes and reads since
 *          SURFACE_ACCESS_CLR cleared them: by the surface that holds an
 *          access, or NONSURF, and LINEAR for BAR0, VGA for the VGA
 *          window [1]. MM_DATA's memory accesses count as BAR0's
 *          (modelled).
 *
 *          Catalyst 6.2's Windows 98 driver puts the 640x480 8 bpp
 *          desktop at 118000h, macro tiled with a 768-byte pitch, and
 *          maps it with SURFACE0: 118000h to 171FFFh, PITCHSEL 30h,
 *          translation on.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: CRTC_PITCH
 *              (p. 2-207), HOST_PATH_CNTL (p. 2-335), SURFACE_CNTL to
 *              SURFACE7_INFO (pp. 2-356 to 2-372).
 *
 *          [2] xf86-video-ati 6.9.0, src/legacy_crtc.c
 *              RADEONInitCrtcBase (MIT licence): a tiled display start
 *              of ((y >> 3) * pitch + x bytes) >> 8 tiles of 2 KB, then
 *              x bytes % 256 + (y % 8) * 256.
 *
 *          [3] Mesa radeon driver, radeon_span.c and radeon_tex.c, and
 *              Linux drivers/gpu/drm/radeon/radeon_state.c: the micro
 *              tile, and the macro tiling of the R100's colour buffers.
 *
 *          [4] xf86-video-ati 6.13.1, src/radeon_driver.c
 *              RADEONChangeSurfaces and src/legacy_crtc.c
 *              RADEONInitSurfaceCntl (MIT licence): SURF_AP0/AP1_SWP on
 *              the front buffer's surface, tiled or not, and the
 *              NONSURF swaps, by the pixel size.
 *
 *          [5] Linux drivers/gpu/drm/radeon/r100.c
 *              r100_get_accessible_vram (MIT licence).
 *
 *          [6] Mesa, src/mesa/drivers/dri/radeon/radeon_fbo.c
 *              get_depth_z32 and get_depth_z16 (MIT licence): the CPU's
 *              address of a pixel of the R100's tiled depth buffer.
 *
 *          [7] xf86-video-ati 6.9.0, src/radeon_driver.c
 *              RADEONChangeSurfaces and src/radeon_dri.c (MIT licence):
 *              the R100's depth surface, SURF_TILE_DEPTH_16BPP or _32BPP
 *              with a pitch of the depth's bytes / 16, as "the Radeon has
 *              depth tiling on all the time. Rely on surface regs to
 *              translate the addresses".
 *
 *          [8] ATI Radeon XP display driver 6.13.3276, atioglxx.dll,
 *              decompiled: the colour buffer's CPU address function,
 *              which swaps the pair's tile on odd bands when pitch / 256
 *              is even, and its general one, which lays micro tiles in
 *              macro tiles. Named as a source only.
 *
 * Authors: Ali Mosavian
 *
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
#include "vid_ati_radeon.h"

#define SURF_TRANSLATION_DIS 0x00000100 /* SURFACE_CNTL */
#define SURFACE_CNTL_RW      0x00f00100 /* SURF_TRANSLATION_DIS, NONSURF_AP0_SWP and _AP1_SWP */
#define SURF_BOUND_RW        0x0ffff800 /* SURFn_LOWER and SURFn_UPPER [27:11] */
#define SURF_UPPER_ONES      0x000007ff /* SURFn_UPPER [10:0] read 1 */
#define SURF_INFO_RW         0x00f303ff /* PITCHSEL [9:0], TILE_MODE [17:16], AP0_SWP and AP1_SWP */
#define SURF_SWP_SHIFT       20         /* AP0_SWP [21:20], AP1_SWP [23:22], in SURFn_INFO and SURFACE_CNTL */
#define SURF_SWPS            0x00f00000
#define SURF_INFO_FLAGS      24         /* SURFn_INFO [24] the write flag, [25] the read flag */
#define FLAGS_RW             0x07ff07ff /* SURFACE_ACCESS_FLAGS: the writes [10:0], the reads [26:16] */
#define FLAG_READS           16
#define FLAG_LINEAR          9 /* surfaces 0-7 [7:0], NONSURF [8], then LINEAR and VGA */
#define FLAG_VGA             10
#define BLOCK_SHIFT          11 /* the bounds' 2 KB step */
#define NO_BLOCK             0xffffffff
#define SURF_PITCHSEL        0x000003ff
#define SURF_TILE_MODE_SHIFT 16

/* A surface's registers from SURFACE0_LOWER_BOUND, 16 bytes each. */
#define SURF_LOWER(n) (RADEON_SURFACE0_LOWER_BOUND + (n) * 16)
#define SURF_UPPER(n) (SURF_LOWER(n) + 4)
#define SURF_INFO(n)  (SURF_LOWER(n) + 8)

/* The depth tiles as gfx3d block swizzles [6]. 32-bit: address bits
   [4:2] x[2:0], [6:5] y[1:0], 7 x4 ^ y2, [9:8] the block's [1:0], 10 y3,
   11 x3 ^ y4, the block >> 2 above. */
static const gfx3d_swizzle_t depth32_tiles = {
    .log2_block_width  = 4,
    .log2_block_height = 4,
    .low_bits          = 12,
    .block_bits        = 2,
    .bit[2]            = { .x = 0x01 },
    .bit[3]            = { .x = 0x02 },
    .bit[4]            = { .x = 0x04 },
    .bit[5]            = { .y = 0x01 },
    .bit[6]            = { .y = 0x02 },
    .bit[7]            = { .x = 0x10, .y = 0x04 },
    .bit[8]            = { .block = 1 },
    .bit[9]            = { .block = 2 },
    .bit[10]           = { .y = 0x08 },
    .bit[11]           = { .x = 0x08, .y = 0x10 },
};

/* 16-bit: [3:1] x[2:0], [6:4] y[2:0], 7 x3, [9:8] the block's [1:0], 10
   y3, 11 x4 ^ y4, the block >> 2 above. */
static const gfx3d_swizzle_t depth16_tiles = {
    .log2_block_width  = 5,
    .log2_block_height = 4,
    .low_bits          = 12,
    .block_bits        = 2,
    .bit[1]            = { .x = 0x01 },
    .bit[2]            = { .x = 0x02 },
    .bit[3]            = { .x = 0x04 },
    .bit[4]            = { .y = 0x01 },
    .bit[5]            = { .y = 0x02 },
    .bit[6]            = { .y = 0x04 },
    .bit[7]            = { .x = 0x08 },
    .bit[8]            = { .block = 1 },
    .bit[9]            = { .block = 2 },
    .bit[10]           = { .y = 0x08 },
    .bit[11]           = { .x = 0x10, .y = 0x10 },
};

/* An address bit of a colour tiling as a block swizzle's bit for pixels
   2^s bytes wide: the parity of the byte column's bit c and the line's
   bit l, -1 for neither; a column bit under the pixel picks nothing. */
#define TBIT(c, l, s)                                                                  \
    {                                                                                  \
        .x = ((c) >= (s)) ? (1u << ((c) - (s))) : 0, .y = ((l) >= 0) ? (1u << (l)) : 0 \
    }

/* The colour tilings ATI's driver addresses [8], for pixels of 1 to 16
   bytes:
   - macro tiles in pairs: blocks of a pair, 512 bytes by 8 lines; bits
     [7:0] the column's, [10:8] y[2:0], 11 the pair's tile, column bit 8
     ^ y3;
   - micro tiles in macro tiles: the 16-byte by 2-line micro tiles in
     macro tiles of 128 bytes by 16 lines; bits [3:0] the column's, 4 y0,
     [7:5] the column's [6:4], [10:8] y[3:1]; paired, blocks of two and
     bit 11 the pair's tile, column bit 7 ^ y4. */
// clang-format off
#define MACRO_PAIRS(s) { .log2_block_width = 9 - (s), .log2_block_height = 3, .low_bits = 12, .bit = { \
    TBIT(0, -1, s), TBIT(1, -1, s), TBIT(2, -1, s), TBIT(3, -1, s), TBIT(4, -1, s), TBIT(5, -1, s),    \
    TBIT(6, -1, s), TBIT(7, -1, s), TBIT(-1, 0, s), TBIT(-1, 1, s), TBIT(-1, 2, s), TBIT(8, 3, s) } }
#define MACRO_MICRO(s, p) { .log2_block_width = 7 + (p) - (s), .log2_block_height = 4, .low_bits = 11 + (p), .bit = { \
    TBIT(0, -1, s), TBIT(1, -1, s), TBIT(2, -1, s), TBIT(3, -1, s), TBIT(-1, 0, s), TBIT(4, -1, s),                 \
    TBIT(5, -1, s), TBIT(6, -1, s), TBIT(-1, 1, s), TBIT(-1, 2, s), TBIT(-1, 3, s),                                  \
    TBIT((p) ? 7 : -1, (p) ? 4 : -1, s) } }
static const gfx3d_swizzle_t macro_pairs[5] = {
    MACRO_PAIRS(0), MACRO_PAIRS(1), MACRO_PAIRS(2), MACRO_PAIRS(3), MACRO_PAIRS(4)
};
static const gfx3d_swizzle_t macro_micro[2][5] = {
    { MACRO_MICRO(0, 0), MACRO_MICRO(1, 0), MACRO_MICRO(2, 0), MACRO_MICRO(3, 0), MACRO_MICRO(4, 0) },
    { MACRO_MICRO(0, 1), MACRO_MICRO(1, 1), MACRO_MICRO(2, 1), MACRO_MICRO(3, 1), MACRO_MICRO(4, 1) }
};
// clang-format on

/* A colour tiling's swizzle for pixels bytes wide: micro tiles in macro
   tiles always, paired where pitch / 128 is even; macro tiles where they
   pair, pitch / 256 even. NULL for unpaired macro tiles, or a pixel not 1
   to 16 bytes, a power of two: those stay plain macro tiles. */
static const gfx3d_swizzle_t *
colour_swizzle(radeon_tiling_t tiling, uint32_t pitch, unsigned bytes)
{
    unsigned s = 0;

    while ((s < 5) && (bytes != (1u << s)))
        s++;
    if ((s == 5) || !pitch)
        return NULL;
    if (tiling == RADEON_TILE_MACRO_MICRO)
        return &macro_micro[!(pitch & 0x80)][s];
    return (pitch & 0x1ff) ? NULL : &macro_pairs[s];
}

void
radeon_tile_buffer(gfx3d_buffer_t *b, radeon_tiling_t tiling, uint32_t offset, uint32_t pitch, unsigned bytes)
{
    memset(b, 0, sizeof(*b));
    b->offset = offset;
    b->pitch  = pitch;
    switch (tiling) {
        case RADEON_TILE_DEPTH32:
        case RADEON_TILE_DEPTH16:
            b->layout  = GFX3D_LAYOUT_SWIZZLE;
            b->swizzle = (tiling == RADEON_TILE_DEPTH32) ? &depth32_tiles : &depth16_tiles;
            return;
        case RADEON_TILE_MACRO:
        case RADEON_TILE_MACRO_MICRO:
            b->swizzle = colour_swizzle(tiling, pitch, bytes);
            if (b->swizzle) {
                b->layout = GFX3D_LAYOUT_SWIZZLE;
                return;
            }
            b->layout           = GFX3D_LAYOUT_TILES;
            b->log2_tile_width  = 8;
            b->log2_tile_height = 3;
            break;
        case RADEON_TILE_MICRO:
            b->layout           = GFX3D_LAYOUT_TILES;
            b->log2_tile_width  = 4;
            b->log2_tile_height = 1;
            break;
        default:
            return;
    }
    b->pitch = pitch << b->log2_tile_height; /* a band's bytes */
}

/* The tiling each TILE_MODE translates and the PITCHSEL bits it takes,
   those below its step ignored [1]: the colour tilings, macro and macro
   with micro, in steps of 16 octwords; 32-bit depth in steps of 2, 16-bit
   depth of 1 [6][7]. */
static const struct {
    radeon_tiling_t tiling;
    uint32_t        pitchsel;
} surface_modes[4] = {
    { RADEON_TILE_MACRO,       0x3f0 },
    { RADEON_TILE_MACRO_MICRO, 0x3f0 },
    { RADEON_TILE_DEPTH32,     0x3fe },
    { RADEON_TILE_DEPTH16,     0x3ff },
};

/* The bytes of the pixels a tiling places: the colour tilings place
   bytes. */
static unsigned
tile_bytes(radeon_tiling_t tiling)
{
    return (tiling == RADEON_TILE_DEPTH32) ? 4 : ((tiling == RADEON_TILE_DEPTH16) ? 2 : 1);
}

uint32_t
radeon_aper_offset(const radeon_t *dev, uint32_t addr)
{
    const int joined = (ati_regs_stored(&dev->regs, RADEON_HOST_PATH_CNTL) & RADEON_HDP_APER_CNTL) != 0;

    return addr & ((radeon_aper_size(dev) << joined) - 1);
}

uint32_t
radeon_surface_translate(const radeon_t *dev, uint32_t offset)
{
    for (unsigned n = 0; n < RADEON_SURFACES; n++) {
        const uint32_t  lower = ati_regs_stored(&dev->regs, SURF_LOWER(n));
        radeon_tiling_t tiling;
        gfx3d_buffer_t  b;
        unsigned        mode;
        unsigned        bytes;
        uint32_t        info;
        uint32_t        pitch;
        uint32_t        x;

        if (!(dev->surfaces & (1u << n)) || (offset < lower) || (offset > ati_regs_stored(&dev->regs, SURF_UPPER(n))))
            continue;
        info  = ati_regs_stored(&dev->regs, SURF_INFO(n));
        mode  = (info >> SURF_TILE_MODE_SHIFT) & 3;
        pitch = (info & surface_modes[mode].pitchsel) * 16;
        if (!pitch)
            return offset;
        tiling = surface_modes[mode].tiling;
        bytes  = tile_bytes(tiling);
        x      = (offset - lower) % pitch;
        radeon_tile_buffer(&b, tiling, lower, pitch, bytes);
        return gfx3d_address(&b, (int) (x / bytes), (int) ((offset - lower) / pitch), bytes) + (x % bytes);
    }
    return offset;
}

/* The surface that holds aperture address addr: the first whose bounds
   hold it, or RADEON_SURFACES for none, kept for its 2 KB block. */
static unsigned
surface_holding(radeon_t *dev, uint32_t addr)
{
    const uint32_t a = radeon_aper_offset(dev, addr);

    if ((a >> BLOCK_SHIFT) != dev->surf_block) {
        dev->surf_block = a >> BLOCK_SHIFT;
        dev->surf_held  = RADEON_SURFACES;
        for (unsigned n = 0; n < RADEON_SURFACES; n++) {
            if ((a >= ati_regs_stored(&dev->regs, SURF_LOWER(n))) && (a <= ati_regs_stored(&dev->regs, SURF_UPPER(n)))) {
                dev->surf_held = n;
                break;
            }
        }
    }
    return dev->surf_held;
}

/* The swap codes' byte-lane flips [1]. */
static const uint8_t swap_flip[4] = { 0, 1, 3, 0 };

uint32_t
radeon_surface_swap(radeon_t *dev, uint32_t addr)
{
    const unsigned n     = surface_holding(dev, addr);
    const unsigned shift = SURF_SWP_SHIFT + ((addr & radeon_aper_size(dev)) ? 2 : 0);
    const uint32_t ctl   = ati_regs_stored(&dev->regs, (n < RADEON_SURFACES) ? SURF_INFO(n) : RADEON_SURFACE_CNTL);

    return swap_flip[(ctl >> shift) & 3];
}

/* Raises flags, a write's or a read's. */
static void
flags_raise(radeon_t *dev, uint32_t flags, int write)
{
    flags <<= write ? 0 : FLAG_READS;
    ati_regs_store(&dev->regs, RADEON_SURFACE_ACCESS_FLAGS, flags, flags);
}

void
radeon_surface_access(radeon_t *dev, uint32_t addr, int write)
{
    flags_raise(dev, (1u << surface_holding(dev, addr)) | (1u << FLAG_LINEAR), write);
}

void
radeon_surface_vga_access(radeon_t *dev, int write)
{
    flags_raise(dev, 1u << FLAG_VGA, write);
}

/* The surfaces that translate: those with a pitch, while
   SURF_TRANSLATION_DIS is clear; and whether any access swaps. */
static void
surfaces_update(radeon_t *dev)
{
    const uint32_t ctl = ati_regs_stored(&dev->regs, RADEON_SURFACE_CNTL);

    dev->surfaces   = 0;
    dev->swaps      = (ctl & SURF_SWPS) != 0;
    dev->surf_block = NO_BLOCK;
    for (unsigned n = 0; n < RADEON_SURFACES; n++) {
        const uint32_t info = ati_regs_stored(&dev->regs, SURF_INFO(n));

        if (!(ctl & SURF_TRANSLATION_DIS) && (info & SURF_PITCHSEL))
            dev->surfaces |= 1u << n;
        dev->swaps |= (info & SURF_SWPS) != 0;
    }
}

static int
surface_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_regs_store(regs, off, val, mask);
    surfaces_update((radeon_t *) regs->priv);
    return 1;
}

/* SURFn_INFO reads its surface's two flags [1]. */
static int
surface_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const uint32_t n = (off - RADEON_SURFACE0_LOWER_BOUND) / 16;
    uint32_t       flags;

    (void) mask;
    if ((off < RADEON_SURFACE0_LOWER_BOUND) || (off != SURF_INFO(n)))
        return 0;
    flags = ati_regs_stored(regs, RADEON_SURFACE_ACCESS_FLAGS);
    *val  = ati_regs_stored(regs, off) | (((flags >> n) & 1) << SURF_INFO_FLAGS)
        | (((flags >> (FLAG_READS + n)) & 1) << (SURF_INFO_FLAGS + 1));
    return 1;
}

/* SURFACE_ACCESS_FLAGS is read only; SURFACE_ACCESS_CLR clears the flags
   its ones name [1]. */
static int
flags_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    if (off == RADEON_SURFACE_ACCESS_CLR)
        ati_regs_store(regs, RADEON_SURFACE_ACCESS_FLAGS, 0, val & mask);
    return 1;
}

static const ati_regs_block_t surface_blocks[] = {
    { RADEON_SURFACE_CNTL,         SURF_INFO(RADEON_SURFACES - 1), surface_read, surface_write },
    { RADEON_SURFACE_ACCESS_FLAGS, RADEON_SURFACE_ACCESS_CLR,      NULL,         flags_write   },
};

#define SURFACE_DEFS(n) \
    { SURF_LOWER(n), 0, SURF_BOUND_RW }, { SURF_UPPER(n), SURF_UPPER_ONES, SURF_BOUND_RW }, { SURF_INFO(n), 0, SURF_INFO_RW }

/* Translation is off and the flags clear at reset [1]. */
static const ati_regs_def_t surface_defs[] = {
    { RADEON_SURFACE_CNTL,         SURF_TRANSLATION_DIS, SURFACE_CNTL_RW },
    { RADEON_SURFACE_ACCESS_FLAGS, 0,                    FLAGS_RW        },
    { RADEON_SURFACE_ACCESS_CLR,   0,                    0               },
    SURFACE_DEFS(0),
    SURFACE_DEFS(1),
    SURFACE_DEFS(2),
    SURFACE_DEFS(3),
    SURFACE_DEFS(4),
    SURFACE_DEFS(5),
    SURFACE_DEFS(6),
    SURFACE_DEFS(7),
};

const ati_regs_table_t radeon_surface_regs = {
    surface_blocks, sizeof(surface_blocks) / sizeof(surface_blocks[0]), surface_defs,
    sizeof(surface_defs) / sizeof(surface_defs[0])
};

void
radeon_surface_reset(radeon_t *dev)
{
    surfaces_update(dev);
}
