/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI clock generator parts the Rage 128 and the Radeon share.
 *
 *          The PLL test counter: PLL_TEST_CNTL.TEST_COUNT [31:24]. The
 *          guides name the field "readable counter read back" and give
 *          no rate (Rage 128 RRG: PLL_TEST_CNTL, p. 3-105; M6 RRG:
 *          PLL_TEST_CNTL, p. 2-46). The video BIOSes' delay routines use
 *          it as a free-running 8-bit count of the test mux clock: they
 *          select the reference clock, clear PLL_MASK_READ_B, write 0 to
 *          the count byte and poll it until it reaches a tick threshold
 *          (RE: Rage128progl_zerostate.VBI @c000:6155; Radeon 7000 PCI
 *          113-85534-101 @c000:6ef9; Linux radeon_wait_pll_lock is the
 *          same loop). The model follows that use: writing the count byte
 *          restarts the count, the count advances at the counted clock's
 *          rate, and the live value reads back only while PLL_MASK_READ_B
 *          is 0.
 *
 *          Ported from the Rage 128's PLL test counter (skiretic).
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
#include <86box/timer.h>
#include "vid_ati.h"

/* Count time credited for each read, standing for the bus time of one
   register transaction (a modeled value). It is kept in seconds so the
   credit follows the counted clock: 16 ticks at 27 MHz, about 17.5 at
   29.5 MHz. */
#define ATI_PLL_COUNT_ACCESS_S (16.0 / 27000000.0)

void
ati_pll_count_restart(ati_pll_count_t *c, uint8_t val)
{
    c->base     = val;
    c->zero_tsc = tsc;
    c->acc      = 0.0;
}

uint8_t
ati_pll_count_read(ati_pll_count_t *c, double hz, int masked)
{
    double   elapsed_us;
    uint64_t ticks;

    if (masked || (hz <= 0.0))
        return c->base;

    /* The count is a time term, tsc elapsed since the restart converted
       at the clock's rate, plus the per-access credit. The credit is
       needed because a driver may write the restart and read the count
       back inside one block of recompiled code, and the emulated tsc
       does not advance within a block; with the time term alone the
       count would never move there and the poll would never end.
       TIMER_USEC is tsc ticks per microsecond in 32.32 fixed point, so
       the delta is shifted left 32 bits before the divide; the shift is
       done in 128 bits so a large delta cannot overflow, and the divide
       stays in floating point so fractions of a microsecond still
       count. */
    c->acc += ATI_PLL_COUNT_ACCESS_S * hz;
    elapsed_us = (double) ((unsigned __int128) (tsc - c->zero_tsc) << 32) / (double) TIMER_USEC;
    ticks      = (uint64_t) (elapsed_us * hz / 1000000.0 + c->acc);
    return (uint8_t) (c->base + ticks);
}
