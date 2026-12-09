/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Placing a picture in an area by the emulator's stretch modes
 *          (FULLSCR_SCALE_*), for the renderers and the shader chain.
 *
 * Authors: Joakim L. Gilje <jgilje@jgilje.net>
 *
 *          Copyright 2021 Joakim L. Gilje
 */
#ifndef QT_STANDALONESCALE_HPP
#define QT_STANDALONESCALE_HPP

#include <QRect>

/* Where a picture of source's size goes in an area width by height large,
   by scalemode, one of FULLSCR_SCALE_* */
void standalone_scale(QRect &destination, int width, int height, QRect source, int scalemode);
/* A length d made a whole multiple, or a whole fraction, of g */
void integer_scale(double *d, double *g);

#endif
