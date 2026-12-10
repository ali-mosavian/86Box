/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Voodoo Graphics, 2, Banshee, 3 emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          leilei
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#ifndef VIDEO_VOODOO_REG_H
#define VIDEO_VOODOO_REG_H

void voodoo_reg_writel(uint32_t addr, uint32_t val, void *priv);

/* A pixel counter's register as a read finds it (VOODOO_PIXELS_IN on, SST-1 spec 5.31 to 5.35). */
uint32_t voodoo_reg_pixel_counter(voodoo_t *voodoo, int counter);

#endif /*VIDEO_VOODOO_REG_H*/
