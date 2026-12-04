/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64 and Rage 128: video memory the engines and bus
 *          masters write, the display's changed pages.
 *
 * Authors: Ali Mosavian
 *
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

/* Each page address is masked, so a run that wraps past the end of video
   memory marks the pages it touches. The lane's threads and the engines'
   mark pages without a lock: every writer stores the same value, and the
   only read-modify-write from another thread (the decrement in svga_poll)
   can at worst lose one mark until the page is written again. The stores
   are relaxed atomics, plain byte stores on every host, so two writers on
   one page are not a data race. */
void
ati_mark_changed(struct svga_t *svga, uint32_t vram_mask, uint32_t addr, uint32_t len)
{
    const uint8_t frame = (uint8_t) svga->monitor->mon_changeframecount;

    if (!len)
        return;
    for (uint32_t o = 0; o < len; o += 0x1000u)
        __atomic_store_n(&svga->changedvram[((addr + o) & vram_mask) >> 12], frame, __ATOMIC_RELAXED);
    __atomic_store_n(&svga->changedvram[((addr + len - 1u) & vram_mask) >> 12], frame, __ATOMIC_RELAXED);
}
