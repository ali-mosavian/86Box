/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Mach64's YUV to RGB equations as PRG-215R3 8-7 writes
 *          them, for the tests to hold the overlay, the scaler and the
 *          textures to.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef TESTS_VID_ATI_MACH64_Y2R_REFERENCE_H
#define TESTS_VID_ATI_MACH64_Y2R_REFERENCE_H

#include <math.h>
#include <stdint.h>

static uint32_t
y2r_reference_channel(double x)
{
    x = floor(x);
    return (x < 0) ? 0 : ((x > 255) ? 255 : (uint32_t) x);
}

/* RGB888 of Y, U and V, U and V about 80h: at 9300 K, or with red at 6500 K. */
static uint32_t
y2r_reference(int all_9300, int y, int u, int v)
{
    const double r = all_9300 ? (9.0 * y / 8 + 25.0 * v / 16 - 218) : (9.0 * y / 8 + 25.0 * v / 8 - 418);
    const double g = 9.0 * y / 8 - 13.0 * v / 16 - 25.0 * u / 64 + 136;
    const double b = 9.0 * y / 8 + 2.0 * u - 274;

    return (y2r_reference_channel(r) << 16) | (y2r_reference_channel(g) << 8) | y2r_reference_channel(b);
}

#endif
