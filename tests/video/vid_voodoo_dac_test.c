/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of Voodoo Graphics' and Voodoo2's external RAMDAC as
 *          dacData reaches it (SST-1 spec r1.61 5.48): register reads
 *          and writes, and the PLL parameters. The tdreg guest
 *          program's init suite reads a register back on a board.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/vid_voodoo_dac.h>

#define READ 0x800

static int failures;

static void
expect(const char *what, uint32_t got, uint32_t want)
{
    if (got != want) {
        fprintf(stderr, "%s: %02x, not %02x\n", what, got, want);
        failures++;
    }
}

/* A read returns the register it names, whichever was written last. */
static void
check_register_read(void)
{
    voodoo_dac_t dac;

    memset(&dac, 0, sizeof(dac));
    for (int rs = 0; rs < 8; rs++)
        if (rs != 5)
            voodoo_dac_access(&dac, (rs << 8) | (0x50 + rs));
    for (int rs = 0; rs < 8; rs++) {
        char what[32];

        if (rs == 5)
            continue;
        voodoo_dac_access(&dac, READ | (rs << 8));
        snprintf(what, sizeof(what), "RS %d read", rs);
        expect(what, dac.read, 0x50 + rs);
    }
}

/* RS 4 points at a parameter, RS 5 writes it low byte first and moves on; RS 7 picks what an RS 5 read returns. */
static void
check_pll(void)
{
    voodoo_dac_t dac;

    memset(&dac, 0, sizeof(dac));
    voodoo_dac_access(&dac, (4 << 8) | 0x00);
    voodoo_dac_access(&dac, (5 << 8) | 0x34);
    voodoo_dac_access(&dac, (5 << 8) | 0x12);
    voodoo_dac_access(&dac, (5 << 8) | 0x78);
    voodoo_dac_access(&dac, (5 << 8) | 0x56);
    expect("PLL 0 low", dac.pll[0] & 0xff, 0x34);
    expect("PLL 0 high", dac.pll[0] >> 8, 0x12);
    expect("PLL 1 low", dac.pll[1] & 0xff, 0x78);
    expect("PLL 1 high", dac.pll[1] >> 8, 0x56);
    expect("PLL write pointer", dac.regs[4], 2);
    voodoo_dac_access(&dac, (7 << 8) | 0x01);
    voodoo_dac_access(&dac, READ | (5 << 8));
    expect("ICS5342 f1", dac.read, 0x55);
}

/* A PLL's frequency, 14.318 MHz times (M + 2) / ((N1 + 2) * 2^N2): CLK1, fA, as Glide's sst1InitSetGrxClk programs it
   for the graphics clock, low byte M, then N1 in bits 4:0 and N2 in bits 6:5. */
static void
check_pll_frequency(void)
{
    voodoo_dac_t dac;

    memset(&dac, 0, sizeof(dac));
    expect("an unset graphics clock", voodoo_dac_grx_hz(&dac), 0);
    voodoo_dac_access(&dac, (4 << 8) | VOODOO_DAC_GRX_PLL);
    voodoo_dac_access(&dac, (5 << 8) | 40);
    voodoo_dac_access(&dac, (5 << 8) | (1 << 5) | 4);
    expect("fA at M 40, N1 4, N2 1: 50.11 MHz", voodoo_dac_grx_hz(&dac), 50113644);
    expect("f0 unset: 14.32 MHz", (uint32_t) voodoo_dac_pll_hz(&dac, VOODOO_DAC_PIXEL_PLL), 14318184);
}

int
main(void)
{
    check_register_read();
    check_pll();
    check_pll_frequency();
    printf("%d failures\n", failures);
    return failures != 0;
}
