/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The color_scheme setting, with a signal for its changes.
 *          Appearance follows it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_colorscheme.hpp"

extern "C" {
#include <86box/86box.h>
}

ColorSchemeSetting *
ColorSchemeSetting::instance()
{
    static ColorSchemeSetting setting;
    return &setting;
}

ColorSchemeSetting::Scheme
ColorSchemeSetting::scheme() const
{
    switch (color_scheme) {
        case Light:
            return Light;
        case Dark:
            return Dark;
        default:
            return System;
    }
}

void
ColorSchemeSetting::setScheme(int scheme)
{
    if ((scheme < System) || (scheme > Dark) || (scheme == color_scheme))
        return;

    color_scheme = scheme;
    emit changed();
}

void
ColorSchemeSetting::refresh()
{
    emit changed();
}
