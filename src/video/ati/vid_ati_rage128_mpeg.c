/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- the MPEG-2 macroblock engine's place in the
 *          chip. The engine is shared with the Radeon (vid_ati_mpeg.c);
 *          the Rage 128 gives it:
 *
 *          - Addresses: an engine address is a video memory offset,
 *            wrapping at the memory's end.
 *          - The destination pitch: the 2D engine's DST_PITCH, in units of
 *            8 pixels (RRG: DST_PITCH, p. 3-137 / PDF 155).
 *          - Its drawing: the gfx3d lane, after the render workers' batch
 *            (rage128_raster_flush).
 *
 *          TEX_CNTL (1800h), which nothing else here models, is kept with
 *          the engine's registers.
 *
 *          RAGE128_MCDUMP=<path> dumps an armed session's packets
 *          (vid_ati_mpeg.c).
 *
 * Authors: skiretic.
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

static void
mpeg_flush(void *chip)
{
    rage128_raster_flush((rage128_t *) chip);
}

static void
mpeg_blit(void *chip, const gfx3d_blit_t *op)
{
    rage128_gfx3d_blit((rage128_t *) chip, op);
}

static uint32_t
mpeg_dst_pitch(void *chip)
{
    return (((rage128_t *) chip)->gui.dst.pitch & 0x3ff) * 8u;
}

static int
mpeg_vram(void *chip, uint32_t addr, uint32_t *off)
{
    *off = addr & ((rage128_t *) chip)->vram_mask;
    return 1;
}

static const ati_mpeg_ops_t mpeg_ops = {
    .name      = "r128",
    .dump_env  = "RAGE128_MCDUMP",
    .log       = rage128_log,
    .flush     = mpeg_flush,
    .blit      = mpeg_blit,
    .dst_pitch = mpeg_dst_pitch,
    .vram      = mpeg_vram
};

int
rage128_mpeg_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    if (off == RAGE128_TEX_CNTL) {
        *val = dev->tex_cntl;
        return 1;
    }
    return ati_mpeg_read(&dev->mpeg, off, val);
}

int
rage128_mpeg_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    if (off == RAGE128_TEX_CNTL) {
        dev->tex_cntl = (dev->tex_cntl & ~mask) | (val & mask);
        return 1;
    }
    return ati_mpeg_write(&dev->mpeg, off, val, mask);
}

int
rage128_mpeg_packet3(rage128_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    return ati_mpeg_packet3(&dev->mpeg, hdr, pl, count);
}

void
rage128_mpeg_reset(rage128_t *dev)
{
    dev->tex_cntl = 0;
    ati_mpeg_reset(&dev->mpeg, &mpeg_ops, dev);
}
