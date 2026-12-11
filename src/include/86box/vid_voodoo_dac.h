/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: the external RAMDAC of Voodoo
 *          Graphics and Voodoo2, as the dacData register reaches it,
 *          with its PLL parameters for the pixel and graphics clocks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_VOODOO_DAC_H
#define VIDEO_VOODOO_DAC_H

typedef struct voodoo_dac_t {
    uint8_t  regs[8];  /* RS 0-7 as last written */
    uint8_t  read;     /* the last register read, which fbiInit2 returns under initEnable's remap */
    int      pll_high; /* the next PLL parameter write is the high byte */
    uint16_t pll[16];  /* the PLL parameters: RS 4 points at one, RS 5 writes it a byte at a time */
} voodoo_dac_t;

#define VOODOO_DAC_PIXEL_PLL 0x0 /* f0, CLK0: the pixel clock */
#define VOODOO_DAC_GRX_PLL   0xa /* fA, CLK1: the graphics clock */

/* A dacData write (SST-1 5.48): bits 7:0 the data, 10:8 the register, bit 11 a read. */
void voodoo_dac_access(voodoo_dac_t *dac, uint32_t val);

/* The frequency of PLL parameter index, in Hz. */
double voodoo_dac_pll_hz(const voodoo_dac_t *dac, int index);

/* The graphics clock in Hz once software has programmed it, else 0. */
uint32_t voodoo_dac_grx_hz(const voodoo_dac_t *dac);

#endif /*VIDEO_VOODOO_DAC_H*/
