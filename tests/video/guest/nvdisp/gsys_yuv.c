/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The overlay test picture of the nvdisp overlay programs
 *          (gsys-ovl's YUY2 overlay, gsys-desk's YV12 one), 128x96 (Y 16
 *          black, 235 white, 128 grey; U = V = 128):
 *            x 8-55,   y 8-39   one-pixel vertical stripes (x even
 *                               black): a horizontal filter mixes them
 *            x 72-119, y 8-39   one-line horizontal stripes (y even
 *                               black): a vertical filter mixes them; in
 *                               a bob field they are all black (even
 *                               field) or all white (odd field)
 *            x 8-119,  y 48-87  black above white from line 66 left of x
 *                               64, white above black right of it: a hard
 *                               edge both ways, the same in both fields
 *                               (field line 33)
 *            y 88-95            eight colour bars (BT.601: white, yellow,
 *                               cyan, green, magenta, red, blue, black)
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gsys.h"

static const BYTE bars[8][3] = {
    { 235, 128, 128 },
    { 210, 16,  146 },
    { 170, 166, 16  },
    { 145, 54,  34  },
    { 106, 202, 222 },
    { 81,  90,  240 },
    { 41,  240, 110 },
    { 16,  128, 128 }
};

void
gsys_yuv_texel(int x, int y, BYTE yuv[3])
{
    BYTE l = 128;
    yuv[1] = yuv[2] = 128;
    if (y >= 88) {
        yuv[0] = bars[x / 16][0];
        yuv[1] = bars[x / 16][1];
        yuv[2] = bars[x / 16][2];
        return;
    }
    if (y >= 8 && y < 40 && x >= 8 && x < 56)
        l = (x & 1) ? 235 : 16;
    else if (y >= 8 && y < 40 && x >= 72 && x < 120)
        l = (y & 1) ? 235 : 16;
    else if (y >= 48 && y < 88 && x >= 8 && x < 120)
        l = ((y >= 66) ^ (x >= 64)) ? 235 : 16;
    yuv[0] = l;
}
