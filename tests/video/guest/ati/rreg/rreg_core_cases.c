/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's own checks before any block runs: the board as POST
 *          left it, video memory through BAR0, and the command
 *          processor's ring and indirect buffers in video memory (Linux
 *          r100.c r100_cp_init, r100_ring_ib_execute). Every other block
 *          leans on these.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

static void
board(rr *r)
{
    if (!rr_case(r, "rreg-core-board", "PCI ids, CONFIG_MEMSIZE, MC_FB_LOCATION as POST left them"))
        return;
    rr_info(r, "device", r->device);
    rr_info(r, "CONFIG_MEMSIZE", r->vram_size);
    rr_info(r, "MC_FB_LOCATION", rd(r, MC_FB_LOCATION));
    rr_check_mask(r, "RBBM_STATUS GUI_ACTIVE clear", GUI_ACTIVE, 0, rd(r, RBBM_STATUS));
    rr_check(r, "config mirror F00h vendor and device", 0x1002u | (r->device << 16), rd(r, CONFIG_MIRROR));
}

static void
vram(rr *r)
{
    if (!rr_case(r, "rreg-core-vram", "BAR0 reaches video memory a byte, word and dword at a time"))
        return;
    u32 off = rr_alloc(r, 4096, 4096), bad = 0;
    for (u32 i = 0; i < 1024; i++)
        vwr32(r, off + 4 * i, (i * 0x01010101u) ^ 0xa5a55a5au);
    for (u32 i = 0; i < 1024; i++)
        bad += vrd32(r, off + 4 * i) != ((i * 0x01010101u) ^ 0xa5a55a5au);
    rr_check(r, "dwords that read back wrong", 0, bad);
    vwr32(r, off, 0x11223344u);
    vwr8(r, off + 1, 0xaa);
    vwr16(r, off + 2, 0xbbcc);
    rr_check(r, "byte and word lanes", 0xbbccaa44u, vrd32(r, off));
}

static void
ring(rr *r)
{
    if (!rr_case(r, "rreg-core-ring", "Linux r100_cp_init: a ring in video memory, CSQ_MODE 4, a type-0 write"))
        return;
    if (!rr_cp_start(r, 4096)) {
        rr_skip(r, "CP did not start");
        return;
    }
    rr_pkt0_one(r, SCRATCH_REG0, 0x52524730u);
    rr_cp_wait(r, 2000);
    rr_check(r, "SCRATCH_REG0 written by the ring", 0x52524730u, rd(r, SCRATCH_REG0));
}

static void
indirect(rr *r)
{
    if (!rr_case(r, "rreg-core-ib", "Linux r100_ring_ib_execute: an indirect buffer in video memory"))
        return;
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    u32 ib[] = { RR_PKT0(SCRATCH_REG0 + 4, 1), 0x52524931u };
    rr_ib(r, ib, 2);
    rr_cp_wait(r, 2000);
    rr_check(r, "SCRATCH_REG1 written by the IB", 0x52524931u, rd(r, SCRATCH_REG0 + 4));
}

static void
sysmem(rr *r)
{
    if (!rr_case(r, "rreg-core-sysmem", "Linux pagemap: every locked page of the pool has a bus address"))
        return;
    volatile u8 *p = rr_sys_alloc(r, 4096);
    if (!p) {
        rr_skip(r, "no locked system memory");
        return;
    }
    u32 missing = 0;
    for (u32 i = 0; i < 1024; i++)
        missing += !r->sys_bus[i];
    rr_check(r, "pages without a bus address", 0, missing);
    rr_info(r, "bus address of the first page", rr_sys_bus(r, p));
}

void
rr_cases_core(rr *r)
{
    board(r);
    vram(r);
    sysmem(r);
    ring(r);
    indirect(r);
}
