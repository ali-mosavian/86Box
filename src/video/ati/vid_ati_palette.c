/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon: the palette RAM behind PALETTE_INDEX
 *          and PALETTE_DATA, and the R100's PALETTE_30_DATA. The legacy
 *          byte path at ports 3C6h to 3C9h stays in the svga core; both
 *          reach the core's vgapal and pallook tables.
 *
 *          PALETTE_INDEX holds the write index [7:0] and the read index
 *          [23:16]; each moves on by one at a data write or read.
 *          PALETTE_DATA holds an entry as red [23:16], green [15:8] and
 *          blue [7:0]. With DAC_8BIT_EN clear each channel is 6 bits,
 *          shifted left by 2 into the RAM on a write and right by 2 on a
 *          read (Rage 128 RRG: PALETTE_INDEX, PALETTE_DATA and DAC_CNTL,
 *          pp. 3-124, 3-199 and 3-200). PALETTE_30_DATA holds 10 bits a
 *          channel, red [29:20], green [19:10] and blue [9:0] (M6 RRG:
 *          PALETTE_30_DATA). The svga core's palette keeps 8 bits a
 *          channel, so an entry's two low bits are kept here, for as long
 *          as the core's entry still holds the high bits written with
 *          them; a legacy write in between drops them (modeled).
 *
 *          The frame layer takes the palette as a lookup, or none for the
 *          identity ramp a desktop at a direct colour depth usually has;
 *          any other ramp, such as the one Quake III's r_gamma setting
 *          loads, goes with the frame. Software loads ramps at a mode set
 *          or program start, so a write that can change an entry marks
 *          the lookup dirty, and ati_palette_lut checks the ramp again
 *          only then.
 *
 *          Ported from the Rage 128's palette registers (skiretic).
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati.h"

#define READ_SHIFT 16

static uint32_t
entry24(const svga_t *svga, unsigned i)
{
    return svga->vgapal[i].b | ((uint32_t) svga->vgapal[i].g << 8) | ((uint32_t) svga->vgapal[i].r << 16);
}

/* Entry i as the 8-bit channels r, g and b. */
static void
store(ati_palette_t *p, svga_t *svga, unsigned i, uint8_t r, uint8_t g, uint8_t b)
{
    svga->vgapal[i].r = r;
    svga->vgapal[i].g = g;
    svga->vgapal[i].b = b;
    svga->pallook[i]  = makecol32(r, g, b);
    svga->fullchange  = svga->monitor->mon_changeframecount;
    p->lut_dirty      = 1;
}

static unsigned
write_index(ati_palette_t *p)
{
    const unsigned i = p->index & 0xff;

    p->index = (p->index & ~0xffu) | ((i + 1) & 0xff);
    return i;
}

static unsigned
read_index(ati_palette_t *p)
{
    const unsigned i = (p->index >> READ_SHIFT) & 0xff;

    p->index = (p->index & ~(0xffu << READ_SHIFT)) | (((i + 1) & 0xff) << READ_SHIFT);
    return i;
}

/* An entry's 10-bit form: the low bits kept, or none once a legacy write
   has changed the high ones. */
static uint32_t
entry30(const ati_palette_t *p, const svga_t *svga, unsigned i)
{
    const uint32_t hi = entry24(svga, i);
    const uint32_t v  = p->ram30[i];

    if ((((v >> 22) & 0xff) << 16 | ((v >> 12) & 0xff) << 8 | ((v >> 2) & 0xff)) == hi)
        return v;
    return ((hi >> 16) & 0xff) << 22 | ((hi >> 8) & 0xff) << 12 | (hi & 0xff) << 2;
}

void
ati_palette_write(ati_palette_t *p, svga_t *svga, uint32_t val, uint32_t mask, int dac8)
{
    const unsigned i   = p->index & 0xff;
    const uint32_t cur = dac8 ? entry24(svga, i) : ((entry24(svga, i) >> 2) & 0x3f3f3f);
    uint32_t       v   = (cur & ~mask) | (val & mask);

    if (!dac8)
        v = (v & 0x3f3f3f) << 2;
    (void) write_index(p);
    store(p, svga, i, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
    p->ram30[i] = ((v >> 16) & 0xff) << 22 | ((v >> 8) & 0xff) << 12 | (v & 0xff) << 2;
}

uint32_t
ati_palette_read(ati_palette_t *p, svga_t *svga, int dac8)
{
    const uint32_t v = entry24(svga, read_index(p));

    return dac8 ? v : ((v >> 2) & 0x3f3f3f);
}

void
ati_palette_write30(ati_palette_t *p, svga_t *svga, uint32_t val, uint32_t mask)
{
    const unsigned i = p->index & 0xff;
    const uint32_t v = ((entry30(p, svga, i) & ~mask) | (val & mask)) & 0x3fffffff;

    (void) write_index(p);
    store(p, svga, i, (v >> 22) & 0xff, (v >> 12) & 0xff, (v >> 2) & 0xff);
    p->ram30[i] = v;
}

uint32_t
ati_palette_read30(ati_palette_t *p, svga_t *svga)
{
    return entry30(p, svga, read_index(p));
}

const uint32_t *
ati_palette_lut(ati_palette_t *p, const svga_t *svga, gfx3d_format_t format)
{
    if (p->lut_dirty) {
        p->lut_identity = 1;
        for (unsigned i = 0; (i < 256) && p->lut_identity; i++)
            p->lut_identity = (svga->pallook[i] & 0xffffff) == (i * 0x010101u);
        p->lut_dirty = 0;
    }
    return (p->lut_identity && (format != GFX3D_FMT_I4)) ? NULL : svga->pallook;
}
