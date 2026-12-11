/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the clock generator, as far as traces
 *          have shown it. Its PLL registers sit behind CLOCK_CNTL_INDEX
 *          and CLOCK_CNTL_DATA; TEST_DEBUG_MUX picks the clock the PLL
 *          test counter counts.
 *
 *          The pixel clock: VCLK_ECP_CNTL.VCLK_SRC_SEL picks the CPU
 *          clock (the bus's), PSCANCLK, BYTE_CLK or the pixel clock PLL,
 *          and the selected set's PPLL_POSTn_DIV divides it [1]. The set
 *          is CLOCK_CNTL_INDEX.PPLL_DIV_SEL's in extended modes and
 *          MISC's clock select in VGA modes [1]. The PPLL's dividers and
 *          their atomic update are the Rage 128's (vid_ati_clock.c), its
 *          reference XTALIN. Catalyst 6.2's Windows 98 mode set enables
 *          the update, writes the dividers, asks for it, and polls
 *          PPLL_REF_DIV bit 15 until it reads 0 (trace, Radeon 7000 PCI).
 *
 *          The test counter, PLL_TEST_CNTL.TEST_COUNT, is the Rage 128's
 *          (vid_ati_clock.c). The video BIOS's delay routine selects
 *          TEST_CLK0 code 1 and waits for 27 or 135 ticks (RE: Radeon
 *          7000 PCI 113-85534-101 @c000:6ef9), 1 and 5 us at the board's
 *          27 MHz reference. The M6 RRG lists TEST_CLK0 without its codes;
 *          code 1 is Xtalin on the Rage 128, whose TEST_DEBUG_MUX the
 *          R100 keeps at 124h, and its BIOS's delay routine is the same.
 *          Other codes count no clock until a trace shows them. The
 *          count runs whatever PLL_MASK_READ_B says; set, it masks the
 *          count's three low bits [1], so the BIOS and Linux clear it
 *          before they poll.
 *
 *          CLK_PWRMGT_CNTL's MC_BUSY [16] and DLL_READY [19] are read
 *          only [1]. The R100 BIOS's memory init script waits for
 *          MC_BUSY clear and for DLL_READY set (opcodes 3 and 4, RE:
 *          Radeon 7200 113-70702-100 @c000:5e9a), as the Linux COMBIOS
 *          interpreter reads them [5]. Emulated memory has no DLL to lock
 *          and no request in flight: DLL_READY reads 1 and MC_BUSY 0.
 *
 *          SCLK, the engines' clock, and MCLK, the memory's, come from
 *          the system and memory PLLs (see pll_clock_hz).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: CLOCK_CNTL_INDEX,
 *              PPLL_CNTL, PPLL_REF_DIV, PPLL_DIV_0 to PPLL_DIV_3,
 *              VCLK_ECP_CNTL, SCLK_CNTL (p. 2-36), HTOTAL_CNTL (p. 2-45),
 *              SPLL_CNTL (p. 2-35), M_SPLL_REF_FB_DIV and
 *              PLL_TEST_CNTL (p. 2-46), MPLL_CNTL (p. 2-52), MCLK_CNTL
 *              (p. 2-54), TEST_DEBUG_MUX
 *              (p. 2-392).
 *
 *          [2] ATI Technologies, "Rage 128 Register Reference Guide":
 *              TEST_DEBUG_MUX (p. 3-133), the test clock codes.
 *
 *          [3] Linux drivers/gpu/drm/radeon/radeon_legacy_tv.c,
 *              radeon_wait_pll_lock (GPL-2.0): the same counter poll.
 *
 *          [4] Linux drivers/gpu/drm/radeon/radeon_legacy_crtc.c
 *              (GPL-2.0), radeon_set_pll: the post divider codes, 5 for
 *              16.
 *
 *          [5] Linux drivers/gpu/drm/radeon/radeon_combios.c (GPL-2.0),
 *              radeon_combios_asic_init's PLL table walk: MC_BUSY and
 *              DLL_READY waits.
 *
 *          [6] Linux drivers/gpu/drm/radeon/radeon_clocks.c (MIT),
 *              radeon_legacy_get_engine_clock and
 *              radeon_legacy_get_memory_clock.
 *
 *          [7] Steve Morein (ATI), "ATI Radeon HyperZ Technology",
 *              Graphics Hardware 2000 hot3D session: measured at 166 MHz
 *              core and 166 MHz DDR memory; the Radeon 7200's BIOS
 *              113-70702-100, PLL table: 183 MHz SCLK and MCLK.
 *
 *          [8] Linux drivers/gpu/drm/radeon/radeon_clocks.c (MIT
 *              licence), radeon_legacy_set_engine_clock: SCLK_SRC_SEL
 *              0, then SPLL_SLEEP and SPLL_RESET, the dividers, and the
 *              wake.
 *
 *          [9] Linux include/video/radeon.h (GPL-2.0), radeonfb's
 *              register header: MDLL_CKO's MCKOB fields and MDLL_RDCKB
 *              at index 11h.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include "cpu.h"
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define TEST_CLK_XTALIN    0x01 /* TEST_DEBUG_MUX TEST_CLK0: the reference clock */

#define VCLK_SRC_SEL       0x00000003 /* VCLK_ECP_CNTL [1:0] */
#define VCLK_SRC_CPUCLK    0
#define VCLK_SRC_PPLL      3
#define PPLL_DIV_SEL_SHIFT 8 /* CLOCK_CNTL_INDEX [9:8] */
#define PPLL_REF_XTALIN    0 /* PPLL_REF_DIV_SRC */

/* PPLL_POSTn_DIV's divisors, by code [4]. */
static const unsigned ppll_post_div[8] = { 1, 2, 4, 8, 3, 16, 6, 12 };

/* The PPLL's programmed registers, PPLL_REF_DIV then the four sets. */
static void
ppll_prog(const radeon_t *dev, uint32_t *prog)
{
    for (unsigned i = 0; i <= ATI_PPLL_SETS; i++)
        prog[i] = ati_regs_stored(&dev->pll, (RADEON_PLL_PPLL_REF_DIV + i) << 2);
}

double
radeon_pixel_clock_hz(const radeon_t *dev)
{
    const uint32_t src = ati_regs_stored(&dev->pll, RADEON_PLL_VCLK_ECP_CNTL << 2) & VCLK_SRC_SEL;
    unsigned       sel;
    double         hz;

    if (ati_regs_stored(&dev->regs, RADEON_CRTC_GEN_CNTL) & RADEON_CRTC_EXT_DISP_EN)
        sel = (ati_regs_stored(&dev->regs, RADEON_CLOCK_CNTL_INDEX) >> PPLL_DIV_SEL_SHIFT) & 3;
    else
        sel = (dev->svga.miscout >> 2) & 3;
    switch (src) {
        case VCLK_SRC_CPUCLK:
            hz = cpu_pci_speed;
            break;
        case VCLK_SRC_PPLL: /* the other reference sources are not modelled */
            hz = (ati_ppll_ref_src(&dev->ppll) == PPLL_REF_XTALIN) ? ati_ppll_vco_hz(&dev->ppll, dev->ref_freq_hz, sel) : 0.0;
            break;
        default: /* PSCANCLK and BYTE_CLK: no guide gives their rate */
            return 0.0;
    }
    return hz / ppll_post_div[ati_ppll_post_code(&dev->ppll, sel)];
}

int
radeon_pixel_clock_ppll(const radeon_t *dev)
{
    return (ati_regs_stored(&dev->pll, RADEON_PLL_VCLK_ECP_CNTL << 2) & VCLK_SRC_SEL) == VCLK_SRC_PPLL;
}

void
radeon_clock_vsync(radeon_t *dev)
{
    uint32_t prog[1 + ATI_PPLL_SETS];

    ppll_prog(dev, prog);
    if (ati_ppll_vsync(&dev->ppll, prog))
        svga_recalctimings(&dev->svga);
}

/* The system and memory PLLs share M_SPLL_REF_FB_DIV's reference
   divider [7:0]; MPLL_FB_DIV [15:8] and SPLL_FB_DIV [23:16] are their
   feedback dividers, and each runs at twice the reference times its
   feedback over the reference divider [6]. SCLK_CNTL's SCLK_SRC_SEL
   and MCLK_CNTL's MCLKA_SRC_SEL [2:0] divide their own PLL by 1, 2, 4
   or 8 with codes 1 to 4; code 7 takes the other PLL [1]. ATI rates
   the R100 boards' engine and memory clocks equal [7], and the Radeon
   7200's BIOS runs the engines from the MPLL (SCLK_CNTL 1FFF0007h)
   with memory at MPLL/2 (trace): so code 7 takes the other PLL as
   its domain divides it, 182.25 MHz there. MCLKA_SRC_SEL 0 is PCICLK
   [1], the bus clock: 33 or 66 MHz PCI, or the AGP clock (M6 pinout
   Tables 2-2, 2-4). The other codes (SCLK_SRC_SEL 0, which the RRG
   calls "not PCICLK", an external or test clock) are read as the PLL
   undivided, as Linux reads them [6]. The Radeon 7000 PCI's BIOS
   writes 0142420Ch and code 2 to both: 148.5 MHz from the 27 MHz
   reference (T1 trace).

   A PLL gives no clock while SPLL_CNTL's or MPLL_CNTL's SLEEP or RESET
   is set, as both are at reset [1]: the codes that take it, 1 to 4 and
   the other domain's 7, read 0 until PLL_INIT wakes it (ROM), and
   Linux moves SCLK_SRC_SEL to 0 before it puts the SPLL to sleep [8].
   The PLL runs as soon as both are clear, with no lock time. */
#define PLL_REF_DIV       0xff
#define MPLL_FB_DIV_SHIFT 8
#define SPLL_FB_DIV_SHIFT 16
#define PLL_CNTL_OFF      0x3 /* SLEEP and RESET, [1:0] in either order */
#define CLK_SRC_SEL       0x7
#define CLK_SRC_PCICLK    0
#define CLK_SRC_OTHER     7

typedef struct clock_domain_t {
    unsigned fb_shift; /* its PLL's feedback divider in M_SPLL_REF_FB_DIV */
    unsigned pll_cntl; /* its PLL's control register */
    unsigned cntl;     /* the PLL register with its source select */
    int      pciclk;   /* source code 0 is PCICLK */
} clock_domain_t;

static const clock_domain_t engine_domain = { SPLL_FB_DIV_SHIFT, RADEON_PLL_SPLL_CNTL, RADEON_PLL_SCLK_CNTL, 0 };
static const clock_domain_t memory_domain = { MPLL_FB_DIV_SHIFT, RADEON_PLL_MPLL_CNTL, RADEON_PLL_MCLK_CNTL, 1 };

/* The clock on the PCICLK pin: the AGP clock on an AGP board. */
static double
bus_clock_hz(const radeon_t *dev)
{
    return dev->agp ? cpu_agp_speed : cpu_pci_speed;
}

/* A PLL's output, undivided. */
static double
pll_hz(const radeon_t *dev, unsigned fb_shift)
{
    const uint32_t div = ati_regs_stored(&dev->pll, RADEON_PLL_M_SPLL_REF_FB_DIV << 2);

    if (!(div & PLL_REF_DIV))
        return 0.0;
    return 2.0 * dev->ref_freq_hz * (double) ((div >> fb_shift) & 0xff) / (double) (div & PLL_REF_DIV);
}

static unsigned
source(const radeon_t *dev, const clock_domain_t *d)
{
    return ati_regs_stored(&dev->pll, d->cntl << 2) & CLK_SRC_SEL;
}

/* Whether a source code divides the domain's own PLL. */
static int
divides(unsigned sel)
{
    return (sel >= 1) && (sel <= 4);
}

/* Whether a domain's PLL is awake and out of reset. */
static int
pll_running(const radeon_t *dev, const clock_domain_t *d)
{
    return !(ati_regs_stored(&dev->pll, d->pll_cntl << 2) & PLL_CNTL_OFF);
}

/* A domain's PLL divided by its own source code; undivided for a code
   that does not divide it. */
static double
divided_hz(const radeon_t *dev, const clock_domain_t *d)
{
    const unsigned sel = source(dev, d);
    const double   hz  = pll_hz(dev, d->fb_shift);

    return divides(sel) ? hz / (double) (1u << (sel - 1)) : hz;
}

static double
domain_hz(const radeon_t *dev, const clock_domain_t *own, const clock_domain_t *other)
{
    const unsigned sel = source(dev, own);

    if (sel == CLK_SRC_OTHER)
        return pll_running(dev, other) ? divided_hz(dev, other) : 0.0;
    if ((sel == CLK_SRC_PCICLK) && own->pciclk)
        return bus_clock_hz(dev);
    if (divides(sel) && !pll_running(dev, own))
        return 0.0;
    return divided_hz(dev, own);
}

double
radeon_engine_clock_hz(const radeon_t *dev)
{
    return domain_hz(dev, &engine_domain, &memory_domain);
}

double
radeon_memory_clock_hz(const radeon_t *dev)
{
    return domain_hz(dev, &memory_domain, &engine_domain);
}

/* PLL_TEST_CNTL's fields [1]: TST_SRC_SEL [6:0], TST_SRC_INV [7],
   TST_DIVIDERS [8], PLL_MASK_READ_B [9], TESTCLK_MUX_SEL [12] and
   ANALOG_MON [23:15]; TEST_COUNT [31:24] is the counter's. */
#define PLL_TEST_CNTL_RW 0x00ff93ff

/* The rate of the clock TEST_DEBUG_MUX's TEST_CLK0 puts on the counter;
   0 for none. */
static double
radeon_test_clock_hz(const radeon_t *dev)
{
    const uint32_t mux = ati_regs_stored(&dev->regs, RADEON_TEST_DEBUG_MUX);

    switch ((mux >> RADEON_TEST_CLK0_SHIFT) & RADEON_TEST_CLK0_MASK) {
        case TEST_CLK_XTALIN:
            return dev->ref_freq_hz;
        default:
            return 0.0;
    }
}

/* CLOCK_CNTL_DATA reaches the PLL register CLOCK_CNTL_INDEX selects; a
   write lands only with PLL_WR_EN set [1]. */
static int
radeon_clock_data_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    radeon_t      *dev   = (radeon_t *) regs->priv;
    const uint32_t index = ati_regs_stored(regs, RADEON_CLOCK_CNTL_INDEX);

    (void) off;
    *val = ati_regs_read(&dev->pll, ATI_TRACE_PLL, (index & RADEON_PLL_ADDR) << 2, mask);
    return 1;
}

static int
radeon_clock_data_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t      *dev   = (radeon_t *) regs->priv;
    const uint32_t index = ati_regs_stored(regs, RADEON_CLOCK_CNTL_INDEX);

    (void) off;
    if (index & RADEON_PLL_WR_EN)
        ati_regs_write(&dev->pll, ATI_TRACE_PLL, (index & RADEON_PLL_ADDR) << 2, val, mask);
    return 1;
}

/* CLOCK_CNTL_INDEX: a new PPLL_DIV_SEL picks another set in extended
   modes [1]. */
static int
radeon_clock_index_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t      *dev = (radeon_t *) regs->priv;
    const uint32_t old = ati_regs_stored(regs, off);

    ati_regs_store(regs, off, val, mask);
    if ((old ^ ati_regs_stored(regs, off)) & (3u << PPLL_DIV_SEL_SHIFT))
        svga_recalctimings(&dev->svga);
    return 1;
}

/* PLL_TEST_CNTL: TEST_COUNT reads the counter, its three low bits
   masked while PLL_MASK_READ_B is set [1]; writing it restarts the
   count. */
#define TEST_COUNT_MASKED 0xf8

static int
radeon_pll_test_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    radeon_t      *dev  = (radeon_t *) regs->priv;
    const uint32_t cntl = ati_regs_stored(regs, off);
    uint32_t       count;

    *val = cntl;
    if (mask >> RADEON_TEST_COUNT_SHIFT) {
        count = ati_pll_count_read(&dev->pll_test, radeon_test_clock_hz(dev), 0);
        if (cntl & RADEON_PLL_MASK_READ_B)
            count &= TEST_COUNT_MASKED;
        *val |= count << RADEON_TEST_COUNT_SHIFT;
    }
    return 1;
}

static int
radeon_pll_test_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    if (mask >> RADEON_TEST_COUNT_SHIFT)
        ati_pll_count_restart(&dev->pll_test, (uint8_t) (val >> RADEON_TEST_COUNT_SHIFT));
    return 1;
}

static const ati_regs_block_t clock_blocks[] = {
    { RADEON_CLOCK_CNTL_INDEX, RADEON_CLOCK_CNTL_INDEX, NULL,                   radeon_clock_index_write },
    { RADEON_CLOCK_CNTL_DATA,  RADEON_CLOCK_CNTL_DATA,  radeon_clock_data_read, radeon_clock_data_write  },
};

/* TEST_DEBUG_MUX [1]: TEST_DEBUG_SEL [5:0], TEST_CLK0 [12:8] and its
   invert [15], TEST_CLK1 [20:16] and its invert [23]. */
static const ati_regs_def_t clock_defs[] = {
    { RADEON_CLOCK_CNTL_INDEX, 0, RADEON_PLL_INDEX_RW },
    { RADEON_TEST_DEBUG_MUX,   0, 0x009f9f3f          },
};

const ati_regs_table_t radeon_clock_regs = {
    clock_blocks, sizeof(clock_blocks) / sizeof(clock_blocks[0]), clock_defs, sizeof(clock_defs) / sizeof(clock_defs[0])
};

/* PPLL_REF_DIV and PPLL_DIV_n: bit 15 reads whether an update waits. */
static int
radeon_ppll_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = ati_ppll_read(&dev->ppll, ati_regs_stored(regs, off));
    return 1;
}

/* Bit 15 written as 1 asks for the update; the dividers keep the rest. */
static int
radeon_ppll_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;
    uint32_t  prog[1 + ATI_PPLL_SETS];

    ati_regs_store(regs, off, val, mask);
    ppll_prog(dev, prog);
    if (ati_ppll_written(&dev->ppll, prog, ati_regs_stored(regs, RADEON_PLL_PPLL_CNTL << 2),
                         !!(val & mask & ATI_PPLL_ATOMIC_UPDATE)))
        svga_recalctimings(&dev->svga);
    return 1;
}

/* VCLK_ECP_CNTL and HTOTAL_CNTL: a new pixel clock source or line
   length. */
static int
radeon_vclk_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    svga_recalctimings(&dev->svga);
    return 1;
}

/* PLL_PWRMGT_CNTL's TCL_BYPASS_DISABLE turns the TCL clock's power
   management off: the clock runs, and TCL_CLOCK_ACTIVE_RD reads 1 [1]
   (p. 2-32). Linux sets it only on the RV200 and RV250 before A13 [6].
   Only a chip with a TCL has the clock; with the bit clear the model's
   TCL, idle between draws, has it stopped. */
#define TCL_BYPASS_DISABLE  0x00100000
#define TCL_CLOCK_ACTIVE_RD 0x00200000

static int
radeon_pll_pwrmgt_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = ati_regs_stored(regs, off);
    if (dev->chip->tcl && (*val & TCL_BYPASS_DISABLE))
        *val |= TCL_CLOCK_ACTIVE_RD;
    return 1;
}

static const ati_regs_block_t pll_blocks[] = {
    { RADEON_PLL_PPLL_REF_DIV << 2,    (RADEON_PLL_PPLL_DIV_0 + 3) << 2, radeon_ppll_read,       radeon_ppll_write     },
    { RADEON_PLL_VCLK_ECP_CNTL << 2,   RADEON_PLL_HTOTAL_CNTL << 2,      NULL,                   radeon_vclk_write     },
    { RADEON_PLL_TEST_CNTL << 2,       RADEON_PLL_TEST_CNTL << 2,        radeon_pll_test_read,   radeon_pll_test_write },
    { RADEON_PLL_PLL_PWRMGT_CNTL << 2, RADEON_PLL_PLL_PWRMGT_CNTL << 2,  radeon_pll_pwrmgt_read, NULL                  },
};

/* PPLL_CNTL resets with the PLL held in reset and asleep, its charge
   pump, VCO gain and duty cycle at 4, 4 and 1; PPLL_REF_DIV to 3Fh; the
   sets' feedback dividers to 1BBh, 1F2h, 1BBh and 1BBh, each dividing by
   1 [1]. PLL_MASK_READ_B resets to 1 [1]. CLK_PWRMGT_CNTL's status bits
   read the memory idle and its DLL locked; it resets with
   ENGINE_DYNCLK_MODE 1, ACTIVE_HILO_LAT 3 and DYN_STOP_MODE 7 (p. 2-30).
   VCLK_ECP_CNTL and PIXCLKS_CNTL reset to 0 (pp. 2-62, 2-63) and keep
   all 32 bits: the DDX names fields the RRG lacks. CLK_PIN_CNTL resets with
   OSC_EN, XTL_LOW_GAIN and SCLK_DYN_START_CNTL; SPLL_CNTL and MPLL_CNTL
   as PPLL_CNTL with MODE 4; SCLK_CNTL and MCLK_CNTL with source 0 and
   their blocks forced on (M6 RRG pp. 2-33, 2-35, 2-36, 2-52, 2-54).
   AGP_PLL_CNTL resets with REF_SKEW 4, PUMP_GAIN 4 and VCO_GAIN 5
   (p. 2-38), or with a ROM the ROM's gains (agp_pll_straps). MCLK_MISC's
   CGM_SPARE_RD, the test macros' DATA and MISMATCH read 0; the macros'
   WRITE has 28 bits (pp. 2-55, 2-56, 2-301). PLL_PWRMGT_CNTL resets with
   EN_PWRSEQ_DONE_COND to SU_MCLK_USE_BCLK; APM_PWRSTATE_RD reads 0, the
   chip in D0, and TCL_CLOCK_ACTIVE_RD as radeon_pll_pwrmgt_read gives
   it (p. 2-31).

   Kept without a block behind them (pp. 2-39 to 2-53): the memory DLLs
   MDLL_CKO, its MCKOA half resetting asleep, in reset, range 2, no
   delay, delayed feedback and bypassed, and MDLL_RDCKA, both its strobes
   so; MDLL_CKO's MCKOB half and MDLL_RDCKB [9], which no source gives a
   reset, at 0 (the BIOSes write them); the TV PLL, with TV_MNFLIP_DONE
   and TV_SLIP_DONE reading 0; the P2PLL, whose ATOMIC_UPDATE_R reads 0,
   the update done; HTOTAL2_CNTL. Nothing runs from them: CRTC2 and
   TV-out are not modelled. */
#define CLK_PWRMGT_MC_BUSY   0x00010000
#define CLK_PWRMGT_DLL_READY 0x00080000
#define CLK_PWRMGT_RESET     (0x00e07000 | CLK_PWRMGT_DLL_READY)
#define CORE_PLL_CNTL_RESET  0x04006403
#define APLL_PUMP_GAIN_SHIFT 25
#define APLL_VCO_GAIN_SHIFT  28
#define APLL_GAINS           0x7e000000
#define TEST_MACRO_WRITE_RW  0x0fffffff
#define TEST_MACRO_CNTL_RW   0x00037fff
#define M_SPLL_REF_FB_DIV_RW 0x01ffffff
#define MDLL_CKO_RESET       0x0000805b
#define MDLL_CKO_RW          0xf7fff7ff /* bits 11 and 27 unused */
#define MDLL_RDCKA_RESET     0x800b800b
#define TV_PLL_FINE_RESET    0x10000000 /* TV_SLIP_COUNT 1 */
#define TV_PLL_FINE_RW       0xfaffffff /* TV_MNFLIP_DONE, TV_SLIP_DONE read only */
#define TV_PLL_CNTL_RESET    0x0300f939
#define TV_PLL_CNTL_RW       0x7ffdffff
#define TV_PLL_CNTL1_RESET   0x8000640a
#define TV_PLL_CNTL1_RW      0xc000fffa
#define P2PLL_CNTL_RW        0x0005fff7
/* HTOTAL_CNTL's fields [1]: HTOT_PIX_SLIP [3:0], HTOT_VCLK_SLIP [11:8],
   HTOT_PPLL_SLIP [18:16], HTOT_CNTL_EDGE [24], HTOT_CNTL_VGA_EN [28];
   HTOTAL2_CNTL's the same for CRTC2, [28] HTOT2_CNTL_UPDATE (p. 2-48). */
#define HTOTAL_CNTL_RW 0x11070f0f
static const ati_regs_def_t pll_defs[] = {
    { RADEON_PLL_AGP_PLL_CNTL << 2,           0x58000200,             0x7fffffff                                   },
    { RADEON_PLL_MCLK_MISC << 2,              0,                      0x0007010f                                   },
    { RADEON_PLL_CG_TEST_MACRO << 2,          0,                      TEST_MACRO_WRITE_RW                          },
    { (RADEON_PLL_CG_TEST_MACRO + 1) << 2,    0,                      0xffffffff                                   },
    { (RADEON_PLL_CG_TEST_MACRO + 2) << 2,    0,                      0                                            },
    { (RADEON_PLL_CG_TEST_MACRO + 3) << 2,    0,                      TEST_MACRO_CNTL_RW                           },
    { RADEON_PLL_DISP_TEST_MACRO << 2,        0,                      TEST_MACRO_WRITE_RW                          },
    { (RADEON_PLL_DISP_TEST_MACRO + 1) << 2,  0,                      0xffffffff                                   },
    { (RADEON_PLL_DISP_TEST_MACRO + 2) << 2,  0,                      0                                            },
    { (RADEON_PLL_DISP_TEST_MACRO + 3) << 2,  0,                      TEST_MACRO_CNTL_RW                           },
    { RADEON_PLL_CLK_PIN_CNTL << 2,           0x00008005,             0xffffffff                                   },
    { RADEON_PLL_SPLL_CNTL << 2,              CORE_PLL_CNTL_RESET,    0xffffffff                                   },
    { RADEON_PLL_SCLK_CNTL << 2,              0xfffffff8,             0xffffffff                                   },
    { RADEON_PLL_MPLL_CNTL << 2,              CORE_PLL_CNTL_RESET,    0xffffffff                                   },
    { RADEON_PLL_MCLK_CNTL << 2,              0x00350000,             0xffffffff                                   },
    { RADEON_PLL_PPLL_CNTL << 2,              0x00006403,             0x0007fff7                                   },
    { RADEON_PLL_PPLL_REF_DIV << 2,           0x0000003f,             0x000303ff                                   },
    { RADEON_PLL_PPLL_DIV_0 << 2,             0x000001bb,             0x000707ff                                   },
    { (RADEON_PLL_PPLL_DIV_0 + 1) << 2,       0x000001f2,             0x000707ff                                   },
    { (RADEON_PLL_PPLL_DIV_0 + 2) << 2,       0x000001bb,             0x000707ff                                   },
    { (RADEON_PLL_PPLL_DIV_0 + 3) << 2,       0x000001bb,             0x000707ff                                   },
    { RADEON_PLL_VCLK_ECP_CNTL << 2,          0,                      0xffffffff                                   },
    { RADEON_PLL_HTOTAL_CNTL << 2,            0,                      HTOTAL_CNTL_RW                               },
    { RADEON_PLL_TEST_CNTL << 2,              RADEON_PLL_MASK_READ_B, PLL_TEST_CNTL_RW                             },
    { RADEON_PLL_CLK_PWRMGT_CNTL << 2,        CLK_PWRMGT_RESET,       ~(CLK_PWRMGT_MC_BUSY | CLK_PWRMGT_DLL_READY) },
    { RADEON_PLL_PLL_PWRMGT_CNTL << 2,        0x0007c000,             0xff1fe7ff                                   },
    { RADEON_PLL_PIXCLKS_CNTL << 2,           0,                      0xffffffff                                   },
    { RADEON_PLL_M_SPLL_REF_FB_DIV << 2,      0,                      M_SPLL_REF_FB_DIV_RW                         },
    { RADEON_PLL_MDLL_CKO << 2,               MDLL_CKO_RESET,         MDLL_CKO_RW                                  },
    { RADEON_PLL_MDLL_RDCKA << 2,             MDLL_RDCKA_RESET,       0xffffffff                                   },
    { RADEON_PLL_MDLL_RDCKB << 2,             0,                      0xffffffff                                   },
    { RADEON_PLL_TV_PLL_FINE_CNTL << 2,       TV_PLL_FINE_RESET,      TV_PLL_FINE_RW                               },
    { (RADEON_PLL_TV_PLL_FINE_CNTL + 1) << 2, TV_PLL_CNTL_RESET,      TV_PLL_CNTL_RW                               },
    { (RADEON_PLL_TV_PLL_FINE_CNTL + 2) << 2, TV_PLL_CNTL1_RESET,     TV_PLL_CNTL1_RW                              },
    { (RADEON_PLL_TV_PLL_FINE_CNTL + 3) << 2, 0,                      0xffffffff                                   },
    { RADEON_PLL_P2PLL_CNTL << 2,             0x00006403,             P2PLL_CNTL_RW                                },
    { (RADEON_PLL_P2PLL_CNTL + 1) << 2,       0,                      0x000303ff                                   },
    { (RADEON_PLL_P2PLL_CNTL + 2) << 2,       0,                      0x000707ff                                   },
    { RADEON_PLL_HTOTAL2_CNTL << 2,           0,                      HTOTAL_CNTL_RW                               },
};

const ati_regs_table_t radeon_clock_pll = {
    pll_blocks, sizeof(pll_blocks) / sizeof(pll_blocks[0]), pll_defs, sizeof(pll_defs) / sizeof(pll_defs[0])
};

/* With a ROM the chip loads the AGP PLL's gains from its byte 70h after
   reset (M6 pinout Tables 2-25 and 2-27). */
static void
agp_pll_straps(radeon_t *dev)
{
    const int gains = radeon_rom_strap(dev, RADEON_ROM_STRAP_AGP_GAINS);

    if (gains >= 0)
        ati_regs_store(&dev->pll, RADEON_PLL_AGP_PLL_CNTL << 2,
                       (((uint32_t) gains & 7) << APLL_VCO_GAIN_SHIFT) | ((((uint32_t) gains >> 4) & 7) << APLL_PUMP_GAIN_SHIFT),
                       APLL_GAINS);
}

void
radeon_clock_reset(radeon_t *dev)
{
    uint32_t prog[1 + ATI_PPLL_SETS];

    agp_pll_straps(dev);
    ati_pll_count_restart(&dev->pll_test, 0);
    ppll_prog(dev, prog);
    ati_ppll_reset(&dev->ppll, prog);
}
