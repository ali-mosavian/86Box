/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Placing a picture in an area by the emulator's stretch modes,
 *          for the renderers and the shader chain.
 *
 * Authors: Joakim L. Gilje <jgilje@jgilje.net>
 *
 *          Copyright 2021 Joakim L. Gilje
 */
#include "qt_standalonescale.hpp"

#include <cmath>

extern "C" {
#include <86box/86box.h>
#include <86box/video.h>
}

void
integer_scale(double *d, double *g)
{
    double ratio;

    if (*d > *g) {
        ratio = std::floor(*d / *g);
        *d    = *g * ratio;
    } else {
        ratio = std::ceil(*d / *g);
        *d    = *g / ratio;
    }
}

void
standalone_scale(QRect &destination, int width, int height, QRect source, int scalemode)
{
    double dx;
    double dy;
    double dw;
    double dh;
    double gsr;

    double hw  = width;
    double hh  = height;
    double gw  = source.width();
    double gh  = source.height();
    double hsr = hw / hh;
    double r43 = 4.0 / 3.0;

    switch (scalemode) {
        case FULLSCR_SCALE_INT:
        case FULLSCR_SCALE_INT43:
            gsr = gw / gh;

            if (scalemode == FULLSCR_SCALE_INT43) {
                gh = gw / r43;

                gsr = r43;
            }

            if (gsr <= hsr) {
                dw = hh * gsr;
                dh = hh;
            } else {
                dw = hw;
                dh = hw / gsr;
            }

            integer_scale(&dw, &gw);
            integer_scale(&dh, &gh);

            dx = (hw - dw) / 2.0;
            dy = (hh - dh) / 2.0;
            destination.setRect((int) dx, (int) dy, (int) dw, (int) dh);
            break;
        case FULLSCR_SCALE_43:
        case FULLSCR_SCALE_KEEPRATIO:
            if (scalemode == FULLSCR_SCALE_43)
                gsr = r43;
            else
                gsr = gw / gh;

            if (gsr <= hsr) {
                dw = hh * gsr;
                dh = hh;
            } else {
                dw = hw;
                dh = hw / gsr;
            }
            dx = (hw - dw) / 2.0;
            dy = (hh - dh) / 2.0;
            destination.setRect((int) dx, (int) dy, (int) dw, (int) dh);
            break;
        case FULLSCR_SCALE_FULL:
        default:
            destination.setRect(0, 0, (int) hw, (int) hh);
            break;
    }
}
