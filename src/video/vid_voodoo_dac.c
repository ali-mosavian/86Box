/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: the external RAMDAC of Voodoo
 *          Graphics and Voodoo2, as the dacData register reaches it
 *          (SST-1 spec r1.61 5.48). A read latches the register into
 *          what fbiInit2 returns under initEnable's remap. RS 4 points
 *          at a PLL parameter, RS 5 writes it low byte first, RS 7
 *          points at the one an RS 5 read returns: the ICS5342's
 *          power-on values of f1, f7 and fB, which Glide's DAC
 *          detection reads. f0 is the pixel clock and fA the graphics
 *          clock, which Glide's sst1InitSetGrxClk programs.
 *
 *          Moved out of vid_voodoo.c's dacData handling.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          leilei
 *          Ali Mosavian
 *
 *          Copyright 2008-2020 Sarah Walker.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <86box/vid_voodoo_dac.h>

#define DAC_READ     0x800
#define RS_PLL_WRITE 4
#define RS_PLL_DATA  5
#define RS_PLL_READ  7

/* What an RS 5 read returns for the PLL parameter RS 7 points at. */
static uint8_t
pll_read(const voodoo_dac_t *dac)
{
    switch (dac->regs[RS_PLL_READ]) {
        case 0x01:
            return 0x55;
        case 0x07:
            return 0x71;
        case 0x0b:
            return 0x79;
        default:
            return 0xff;
    }
}

static void
pll_write(voodoo_dac_t *dac, uint8_t val)
{
    uint16_t *pll = &dac->pll[dac->regs[RS_PLL_WRITE] & 0xf];

    *pll          = dac->pll_high ? ((*pll & 0x00ff) | (val << 8)) : ((*pll & 0xff00) | val);
    dac->pll_high = !dac->pll_high;
    if (!dac->pll_high)
        dac->regs[RS_PLL_WRITE]++;
}

void
voodoo_dac_access(voodoo_dac_t *dac, uint32_t val)
{
    const int rs = (val >> 8) & 7;

    if (val & DAC_READ)
        dac->read = (rs == RS_PLL_DATA) ? pll_read(dac) : dac->regs[rs];
    else if (rs == RS_PLL_DATA)
        pll_write(dac, val & 0xff);
    else {
        dac->regs[rs] = val & 0xff;
        dac->pll_high = 0;
    }
}

/* An ICS5342 PLL: 14.318 MHz times (M + 2) / ((N1 + 2) * 2^N2), M in bits 6:0, N1 in bits 12:8 and N2 in bits 14:13. */
double
voodoo_dac_pll_hz(const voodoo_dac_t *dac, int index)
{
    const uint16_t pll = dac->pll[index];
    const int      m   = (pll & 0x7f) + 2;
    const int      n1  = ((pll >> 8) & 0x1f) + 2;
    const int      n2  = (pll >> 13) & 0x03;

    return (14318184.0 * m / n1) / (double) (1 << n2);
}

/* CLK1, which Glide's sst1InitSetGrxClk programs for the graphics clock (fA, by RS 4 = 0Ah). */
uint32_t
voodoo_dac_grx_hz(const voodoo_dac_t *dac)
{
    return dac->pll[VOODOO_DAC_GRX_PLL] ? (uint32_t) voodoo_dac_pll_hz(dac, VOODOO_DAC_GRX_PLL) : 0;
}
