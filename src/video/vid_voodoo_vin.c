/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: what the Banshee's and the Voodoo 3's
 *          video-in port stores into video memory. The Banshee's video-in
 *          capture decides the bytes of a row and where it goes; this
 *          stores them.
 *
 * Authors: Cacodemon345
 *          Ali Mosavian
 *
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_gfx3d.h>
#include <86box/vid_voodoo_vin.h>

#define TILE_ROW_BYTES 128u         /* a tile's row */
#define TILE_BYTES     (128u * 32u) /* a tile */

/* Stores n bytes at addr, those inside video memory, as the CPU's writes go: after the drawing under them, and seen by
   the renderer. */
static void
store_run(voodoo_t *voodoo, uint32_t addr, const uint8_t *bytes, uint32_t n)
{
    if (addr >= voodoo->vram_max)
        return;
    if (n > (voodoo->vram_max - addr))
        n = voodoo->vram_max - addr;
    if (voodoo->gfx3d)
        voodoo_gfx3d_cpu_access(voodoo->gfx3d, voodoo, addr, n);
    memcpy(&voodoo->vram[addr], bytes, n);
    for (uint32_t page = addr >> 12; page <= ((addr + n - 1) >> 12); page++)
        voodoo->changedvram[page] = changeframecount;
    if (voodoo->gfx3d)
        voodoo_gfx3d_cpu_written(voodoo->gfx3d, voodoo, addr, n);
}

void
voodoo_vin_store_row(voodoo_t *voodoo, uint32_t row_base, int tiled, const uint8_t *bytes, uint32_t count, uint32_t line)
{
    const uint32_t run = tiled ? TILE_ROW_BYTES : count;

    for (uint32_t done = 0; done < count; done += run) {
        const uint32_t n = ((count - done) < run) ? (count - done) : run;

        store_run(voodoo, row_base + (tiled ? ((done / TILE_ROW_BYTES) * TILE_BYTES) : done), &bytes[done], n);
    }
    if (line < sizeof(voodoo->dirty_line))
        voodoo->dirty_line[line] = 1;
}
