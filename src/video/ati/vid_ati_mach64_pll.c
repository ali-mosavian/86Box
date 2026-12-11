/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 PLL: the pixel clocks its registers give.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 */

#include "vid_ati_mach64.h"

#define PLL_REF_DIV     0x2
#define PLL_VCLK_CNTL   0x5
#define VCLK_POST_DIV   0x6
#define VCLK0_FB_DIV    0x7
#define PLL_XCLK_CNTL   0xb
#define PLL_TEST_CNTL   0xe
#define PLL_TEST_COUNT  0xf
#define EXT_VPLL_CNTL   0x19
#define EXT_VPLL_EN     0x04
#define EXT_VPLL_VGA_EN 0x08
#define EXT_VPLL_MSB    0x1c
#define EXT_V2PLL_MSB   0x27

/* VCLK c, from the PLL registers. On the VT family VCLK_SRC_SEL
   (PLL_VCLK_CNTL 1:0) picks the bus clock (CPUCLK), DCLK, XTALIN or the PLL
   through its post divider, and PLL_PRESET (bit 2) holds the PLL in reset
   (VT RRG B-2). DCLK is the feature connector's clock, which nothing drives
   here. ext says whether the extended VPLL may stand in for the dividers.
   A clock of 0 keeps the last timing. */
static double
mach64_pll_vclk(const mach64_t *mach64, int c, int ext)
{
    /* From the VT-B (the GT-B and the VT3 here), PLL register 0Bh bits 7:4 are
       VCLK0-3_XDIV: each picks the post dividers 3, 6 and 12 over
       1, 2, 4 and 8, index 5 being unused. The VT RRG (B-3) has the
       VT-A's 0Bh, which has no such bits; every driver for the
       later chips programs them the same way (xf86-video-mach64
       aticlock.c, atidsp.c; XFree86 3.3.6 mach64init.c; Haiku). */
    static const uint8_t vtb_post_div[8] = { 1, 2, 4, 8, 3, 0, 6, 12 };
    int                  idx             = (mach64->pll_regs[VCLK_POST_DIV] >> (c * 2)) & 3;
    double               m               = (double) mach64->pll_regs[PLL_REF_DIV];
    double               n               = (double) mach64->pll_regs[VCLK0_FB_DIV + c];
    double               r               = mach64->chip->pll_ref_hz;
    double               p;

    if (mach64->chip->pll >= MACH64_PLL_VT) {
        switch (mach64->pll_regs[PLL_VCLK_CNTL] & 3) {
            case 0:
                return (double) cpu_pci_speed;
            case 1:
                return 0.0;
            case 2:
                return r;
            default:
                if (mach64->pll_regs[PLL_VCLK_CNTL] & 4)
                    return 0.0;
                break;
        }
    }

    if (mach64->chip->pll == MACH64_PLL_VTB)
        idx |= ((mach64->pll_regs[PLL_XCLK_CNTL] >> (4 + c)) & 1) << 2;
    p = (double) vtb_post_div[idx];
    /* The Rage Pro's extended VPLL (XL/XC RRG 4-83..4-85, LT Pro RRG
       RRG-G03300): with EXT_VPLL_EN (EXT_VPLL_CNTL, PLL 19h, bit 2) every
       clock takes the 10-bit reference and 11-bit feedback dividers of
       1Ah-1Ch, the feedback not doubled. ATI's Windows 9x driver sets
       every mode clock this way. The reference source (bits 1:0) is XTALIN
       here: the other two, PLLMCLK/2 and PLLSCLK/2, are not used by the
       BIOS. */
    if (ext && mach64->chip->ext_vpll && (mach64->pll_regs[EXT_VPLL_CNTL] & EXT_VPLL_EN)) {
        m = (double) (mach64->pll_regs[0x1a] | ((mach64->pll_regs[0x1c] & 0x03) << 8));
        n = (double) (mach64->pll_regs[0x1b] | ((mach64->pll_regs[0x1c] & 0x70) << 4)) / 2.0;
    }
    if ((p == 0.0) || (m == 0.0))
        return 0.0;

    mach64_log("PLLfreq %i = %g  %g m=%02x n=%02x p=%02x\n", c, (2.0 * r * n) / (m * p), p, mach64->pll_regs[PLL_REF_DIV], mach64->pll_regs[VCLK0_FB_DIV + c], mach64->pll_regs[VCLK_POST_DIV]);
    return (2.0 * r * n) / (m * p);
}

/* The accelerator CRTC's four pixel clocks. */
static void
mach64_pll_recalc(mach64_t *mach64)
{
    for (uint8_t c = 0; c < 4; c++)
        mach64->pll_freq[c] = mach64_pll_vclk(mach64, c, 1);
}

/* The VGA CRTC's pixel clock, from the CT: the VCLK GENMO bits 3:2 pick
   (VT/RAGE RRG 4-38). The extended VPLL covers it only with
   EXT_VPLL_VGA_EN (PLL 19h bit 3, LT Pro RRG EXT_VPLL_CNTL). */
double
mach64_pll_vga_clock(const mach64_t *mach64)
{
    return mach64_pll_vclk(mach64, (mach64->svga.miscout >> 2) & 3,
                           !!(mach64->pll_regs[EXT_VPLL_CNTL] & EXT_VPLL_VGA_EN));
}

/* PLL_TEST_CNTL is forced to 00h outside the PLL test mode, GEN_TEST_MODE
   (GEN_TEST_CNTL 19:16) = 1011b (VT RRG B-4, 4-14). */
static int
mach64_pll_test_mode(const mach64_t *mach64)
{
    return ((mach64->gen_test_cntl >> 16) & 0xf) == 0xb;
}

/* GEN_TEST_CNTL was written: outside the PLL test mode PLL_TEST_CNTL
   reads 00h. */
void
mach64_pll_gen_test_written(mach64_t *mach64)
{
    if ((mach64->chip->pll >= MACH64_PLL_VT) && !mach64_pll_test_mode(mach64))
        mach64->pll_regs[PLL_TEST_CNTL] = 0;
}

void
mach64_pll_write(mach64_t *mach64, uint32_t addr, uint8_t val)
{
    switch (addr & 3) {
        case 0: /*Clock sel*/
            break;
        case 1: /*PLL_WR_EN (bit 9), PLL_ADDR (15:10)*/
            mach64->pll_addr = (val >> 2) & 0x3f;
            break;
        case 2: /*PLL_DATA: written only with PLL_WR_EN, "read-only" otherwise (RRG-G02700 4-38)*/
            if (!(mach64->clock_cntl & 0x200))
                break;
            mach64_log("mach64_pll_write %02x,%02x\n", mach64->pll_addr, val);
            /* PLL_TEST_COUNT is a read-only counter that any write resets
               (VT RRG B-4). What it counts is picked by TST_SRC_SEL, whose
               codes the book does not give, so it stays at 0. */
            if ((mach64->chip->pll >= MACH64_PLL_VT) && (mach64->pll_addr == PLL_TEST_COUNT))
                val = 0;
            if ((mach64->chip->pll >= MACH64_PLL_VT) && (mach64->pll_addr == PLL_TEST_CNTL) && !mach64_pll_test_mode(mach64))
                val = 0;
            /* EXT_VPLL_UPDATE and EXT_V2PLL_UPDATE (bit 3) read 1 while the
               atomic divider update is pending (LT Pro RRG, RRG-G03300). The
               dividers take effect at once here, so the update is done at
               once; ATI's Windows 2000 driver for the Rage Pro waits for it. */
            if (mach64->chip->ext_vpll && ((mach64->pll_addr == EXT_VPLL_MSB) || (mach64->pll_addr == EXT_V2PLL_MSB)))
                val &= ~0x08;
            mach64->pll_regs[mach64->pll_addr] = val;
            mach64_pll_recalc(mach64);
            break;

        default:
            break;
    }
}

/* The VT's PLL registers at reset (VT RRG B-2, B-3): VCLK_SRC_SEL 00, the
   bus clock, "When RESETb goes active, all clocks switch to using CPUCLK
   as their source" (B-1). */
void
mach64_vt_pll_reset(mach64_t *mach64)
{
    static const uint8_t defaults[16] = {
        0x00, 0xd4, 0x36, 0x4f, 0x97, 0x04, 0x6a, 0xbe,
        0xd6, 0xee, 0x88, 0x00, 0x41, 0x00, 0x00, 0x00
    };

    memcpy(mach64->pll_regs, defaults, sizeof(defaults));
    mach64_pll_recalc(mach64);
}
