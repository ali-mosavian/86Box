/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage Pro and Rage 128: a bus master descriptor's bytes
 *          between video memory and system memory.
 *
 * Authors: Marcos Alves, <https://github.com/Xeon3D>
 *          skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 Marcos Alves.
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/dma.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati.h"

#define CHUNK 4096 /* bytes moved per bus call: a bounce buffer on the stack */

/* Video memory is stored to and loaded from in runs that end at its end,
   as a CPU store through the linear aperture would: each run is told to
   the chip before and after, and its pages marked changed. */
static void
store(const ati_bm_t *bm, uint32_t a, const uint8_t *src, uint32_t len)
{
    while (len) {
        uint32_t run;

        a &= bm->vram_mask;
        run = bm->vram_mask + 1u - a;
        if (run > len)
            run = len;
        bm->access(bm->priv, a, run);
        memcpy(&bm->svga->vram[a], src, run);
        ati_mark_changed(bm->svga, bm->vram_mask, a, run);
        bm->written(bm->priv, a, run);
        a += run;
        src += run;
        len -= run;
    }
}

static void
load(const ati_bm_t *bm, uint32_t a, uint8_t *dst, uint32_t len)
{
    while (len) {
        uint32_t run;

        a &= bm->vram_mask;
        run = bm->vram_mask + 1u - a;
        if (run > len)
            run = len;
        bm->access(bm->priv, a, run);
        memcpy(dst, &bm->svga->vram[a], run);
        a += run;
        dst += run;
        len -= run;
    }
}

static void
sys_read(const ati_bm_t *bm, uint32_t sys, uint8_t *dst, uint32_t len)
{
    if (bm->read)
        bm->read(bm->priv, sys, dst, len);
    else
        dma_bm_read(sys, dst, len, 4);
}

/* "Transfers use the same byte offsets for both frame buffer and system
   memory addresses": the source's address bits 1:0 replace the
   destination's (PRG-215R3 8.10.2; Rage 128 SDK: Creating a Descriptor
   Table, p. 7-38 / PDF 208). FRAME_OFFSET_HOLD, BM_COMMAND bit 30, keeps
   the frame buffer offset from advancing (PRG-215R3 8.10.2; RRG-G03300
   6-12; the Rage 128's Bus Master supplement, BM-1): every dword goes to,
   or comes from, the same four bytes while the system address advances, as
   for a register fed a list of values. A system address that would pass
   4 GB ends the descriptor there (modeled). */
void
ati_bm_move(const ati_bm_t *bm, int to_fb, uint32_t fb, uint32_t sys, uint32_t count, int hold)
{
    uint8_t buf[CHUNK];

    if (to_fb)
        fb = (fb & ~3u) | (sys & 3u);
    else
        sys = (sys & ~3u) | (fb & 3u);
    if (((uint64_t) sys + count) > 0x100000000ull)
        count = (uint32_t) (0x100000000ull - sys);

    for (uint32_t o = 0; o < count;) {
        const uint32_t n = ((count - o) > CHUNK) ? CHUNK : (count - o);

        if (to_fb) {
            sys_read(bm, sys + o, buf, n);
            if (!hold)
                store(bm, fb + o, buf, n);
            else
                for (uint32_t i = 0; i < n; i += 4)
                    store(bm, fb, buf + i, ((n - i) < 4) ? (n - i) : 4u);
        } else {
            if (!hold)
                load(bm, fb + o, buf, n);
            else
                for (uint32_t i = 0; i < n; i += 4)
                    load(bm, fb, buf + i, ((n - i) < 4) ? (n - i) : 4u);
            dma_bm_write(sys + o, buf, n, 4);
        }
        o += n;
    }
}
