/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the MPEG-2 macroblock engine's place in
 *          the chip, for DVD playback through DirectX VA.
 *
 *          The engine is the Rage 128's (vid_ati_mpeg.c): ATI's DirectX VA
 *          driver for the R100 family sends it the same packet 31h records
 *          and the same register writes [1]. What the R100 gives it:
 *
 *          - Addresses: an engine address is an offset from a base the
 *            driver writes at 19E4h, a register no document names: the
 *            16 MB-aligned memory controller address under the surfaces.
 *            The driver fails a frame whose surfaces end more than 32 MB
 *            above it, the reach of MC_START_CNTL's DST_OFFSET [1].
 *          - The pitches: the sources' are texture units 0 and 1's
 *            PP_TEX_PITCH + 32 bytes, not SCALE_PITCH and
 *            SECONDARY_SCALE_PITCH, which XP's in-box driver never writes
 *            while it plays a DVD [3]; 6.13.3276 writes both sets alike.
 *            Which unit is which source is inferred.
 *          - The destination pitch: the render backend's RB3D_COLORPITCH.
 *            The driver writes the base pitch, half the luma pitch, there,
 *            and >> 3 to DST_PITCH as on the Rage 128; but the R100's
 *            DST_PITCH keeps bits 13:4 only (vid_ati_radeon_2d.c), which do
 *            not hold a luma pitch that is not a multiple of 256. The
 *            driver's prefix to every buffer also puts the render backend
 *            in Y8 and sets PP_CNTL bit 31, MC_ENABLE in Mesa's header [2]:
 *            the R100 seems to run motion compensation through its pixel
 *            pipe.
 *          - Its drawing: the gfx3d lane, timed as the 3D engine's.
 *
 *          RADEON_MCDUMP=<path> dumps an armed session's packets
 *          (vid_ati_mpeg.c).
 *
 *          [1] ati2dvag.dll 6.13.3276, ATI's Windows XP display driver,
 *              decompiled: the base @289f0, the prefix @29ac0, the slots
 *              and pitches @2c980, the packets @29c00.
 *          [2] Mesa 7.7.1, src/mesa/drivers/dri/radeon/server/radeon_reg.h:
 *              RADEON_MC_ENABLE, RADEON_COLOR_FORMAT_Y8.
 *          [3] XP SP3's in-box display driver 6.14.10.6462 on a Radeon
 *              7000, traced under ATI's DVD player: per buffer it writes
 *              PP_TEX_PITCH 0-2, RB3D_COLORPITCH and DST_PITCH, no scaler
 *              pitch.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "vid_ati_radeon.h"
#include "vid_ati_radeon_3d.h"

#define MPEG_BASE 0x19e4 /* the surfaces' base; no document names it */

static radeon_t *
chip_dev(void *chip)
{
    return (radeon_t *) chip;
}

static void
mpeg_log(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    pclog_ex(fmt, ap);
    va_end(ap);
}

/* A launch's blit, its pixels and the Y8 bytes it writes on the 3D
   engine's time line. */
static void
mpeg_blit(void *chip, const gfx3d_blit_t *op)
{
    radeon_t      *dev  = chip_dev(chip);
    ati_lane_t    *lane = &dev->lane;
    const uint64_t px   = (uint64_t) (op->rects[0].right - op->rects[0].left) * (uint64_t) (op->rects[0].bottom - op->rects[0].top);

    gfx3d_guard_take(lane->guard);
    gfx3d_blit(lane->renderer, op);
    gfx3d_guard_blitted(lane->guard, op, NULL);
    gfx3d_guard_give(lane->guard);
    radeon_engine_draw(dev, RADEON_ENGINE_3D, (gfx3d_coverage_t) { px, px });
}

/* RB3D_COLORPITCH: pixels in [13:3], bytes in Y8. */
static uint32_t
mpeg_dst_pitch(void *chip)
{
    return ati_regs_stored(&chip_dev(chip)->regs, R3D_RB3D_COLORPITCH) & 0x3ff8;
}

/* PP_TEX_PITCH: bytes less 32, as for a texture (vid_ati_radeon_gfx3d.c). */
static uint32_t
mpeg_src_pitch(void *chip, int src)
{
    return ati_regs_stored(&chip_dev(chip)->regs, R3D_PP_TEX_PITCH(src)) + 32;
}

static int
mpeg_vram(void *chip, uint32_t addr, uint32_t *off)
{
    radeon_t *dev = chip_dev(chip);

    return radeon_mc_vram(dev, ati_regs_stored(&dev->regs, MPEG_BASE) + addr, off);
}

static const ati_mpeg_ops_t mpeg_ops = {
    .name      = "radeon",
    .dump_env  = "RADEON_MCDUMP",
    .log       = mpeg_log,
    .flush     = NULL, /* the lane keeps the 3D engine's draws in order */
    .blit      = mpeg_blit,
    .dst_pitch = mpeg_dst_pitch,
    .src_pitch = mpeg_src_pitch,
    .vram      = mpeg_vram
};

static int
mpeg_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    (void) mask;
    return ati_mpeg_read(&((radeon_t *) regs->priv)->mpeg, off, val);
}

static int
mpeg_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    return ati_mpeg_write(&((radeon_t *) regs->priv)->mpeg, off, val, mask);
}

static const ati_regs_block_t mpeg_blocks[] = {
    { ATI_MPEG_SRC1_SLOT(0),          ATI_MPEG_SRC1_SLOT(10),         mpeg_read, mpeg_write },
    { ATI_MPEG_SEC_SLOT(0),           ATI_MPEG_SEC_SLOT(10),          mpeg_read, mpeg_write },
    { ATI_MPEG_SECONDARY_SCALE_PITCH, ATI_MPEG_SECONDARY_SCALE_PITCH, mpeg_read, mpeg_write },
    { ATI_MPEG_SCALE_PITCH,           ATI_MPEG_SCALE_PITCH,           mpeg_read, mpeg_write },
    { ATI_MPEG_MC_SRC2_CNTL,          ATI_MPEG_MC_START_CNTL,         mpeg_read, mpeg_write },
    { ATI_MPEG_AUTH_STATUS,           ATI_MPEG_AUTH_DATA,             mpeg_read, mpeg_write },
};

/* The base resets to 0 and keeps every bit written. */
static const ati_regs_def_t mpeg_defs[] = {
    { MPEG_BASE, 0, 0xffffffff },
};

const ati_regs_table_t radeon_mpeg_regs = {
    mpeg_blocks, sizeof(mpeg_blocks) / sizeof(mpeg_blocks[0]), mpeg_defs, sizeof(mpeg_defs) / sizeof(mpeg_defs[0])
};

int
radeon_mpeg_packet3(radeon_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    return ati_mpeg_packet3(&dev->mpeg, hdr, pl, count);
}

void
radeon_mpeg_reset(radeon_t *dev)
{
    ati_mpeg_reset(&dev->mpeg, &mpeg_ops, dev);
}
