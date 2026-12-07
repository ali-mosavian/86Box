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
 *          The pixel clock PLL: its working dividers, the atomic update
 *          that reloads them, and the rates they give. The two chips'
 *          PPLLs have the same registers; each chip picks the reference
 *          and divides by its own post divider table.
 *
 *          Ported from the Rage 128's PLL test counter and PPLL model
 *          (skiretic).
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

/* The working set loads what software programmed. */
static void
ati_ppll_load(ati_ppll_t *p, const uint32_t *prog)
{
    p->ref = prog[0];
    for (unsigned i = 0; i < ATI_PPLL_SETS; i++)
        p->div[i] = prog[1 + i];
    p->pending = 0;
}

void
ati_ppll_reset(ati_ppll_t *p, const uint32_t *prog)
{
    ati_ppll_load(p, prog);
}

/* With an atomic update enabled, for extended or VGA modes, a write
   changes only the programmed registers, and ATOMIC_UPDATE_W reloads the
   working set from them: at the next VSYNC under ATOMIC_UPDATE_SYNC, at
   once otherwise. With neither enabled the guides call the request "not
   required", and every write reaches the working set (Rage 128 RRG:
   PPLL_CNTL and PPLL_REF_DIV, pp. 3-88 and 3-89; M6 RRG: the same,
   pp. 2-33 and 2-34). Catalyst's mode set enables it, writes the
   dividers, asks, and polls ATOMIC_UPDATE_R until the update is done. */
int
ati_ppll_written(ati_ppll_t *p, const uint32_t *prog, uint32_t cntl, int requested)
{
    const int atomic = !!(cntl & (ATI_PPLL_ATOMIC_UPDATE_EN | ATI_PPLL_VGA_ATOMIC_UPDATE_EN));

    if (atomic && requested && (cntl & ATI_PPLL_ATOMIC_UPDATE_SYNC)) {
        p->pending = 1;
        return 0;
    }
    if (atomic && !requested)
        return 0;
    ati_ppll_load(p, prog);
    return 1;
}

int
ati_ppll_vsync(ati_ppll_t *p, const uint32_t *prog)
{
    if (!p->pending)
        return 0;
    ati_ppll_load(p, prog);
    return 1;
}

uint32_t
ati_ppll_read(const ati_ppll_t *p, uint32_t stored)
{
    return (stored & ~ATI_PPLL_ATOMIC_UPDATE) | (p->pending ? ATI_PPLL_ATOMIC_UPDATE : 0);
}

unsigned
ati_ppll_ref_src(const ati_ppll_t *p)
{
    return (p->ref >> ATI_PPLL_REF_SRC_SHIFT) & 3;
}

/* The reference divider stops below 2 (Rage 128 RRG: PPLL_REF_DIV,
   p. 3-89; M6 RRG: "0 and 1 are not legal settings"). */
double
ati_ppll_ref_hz(const ati_ppll_t *p, double ref_hz)
{
    const uint32_t m = p->ref & ATI_PPLL_REF_DIV;

    return (m < 2) ? 0.0 : (ref_hz / (double) m);
}

/* PPllClk = PPLL_REF * PPLL_FBn_DIV / PPLL_REF_DIV; the feedback divider
   stops below 4 (Rage 128 RRG: PPLL_DIV_0, p. 3-90; M6 RRG: PPLL_DIV_0,
   p. 2-41). The guides give no output rate for a stopped divider: the
   VCO reads as stopped. */
double
ati_ppll_vco_hz(const ati_ppll_t *p, double ref_hz, unsigned sel)
{
    const uint32_t m = p->ref & ATI_PPLL_REF_DIV;
    const uint32_t n = p->div[sel & 3] & ATI_PPLL_FB_DIV;

    if ((m < 2) || (n < 4))
        return 0.0;
    return ref_hz * (double) n / (double) m;
}

unsigned
ati_ppll_post_code(const ati_ppll_t *p, unsigned sel)
{
    return (p->div[sel & 3] >> ATI_PPLL_POST_SHIFT) & 7;
}
