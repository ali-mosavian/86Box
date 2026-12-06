/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Hardware, every part of one machine in sections of typed
 *          rows, as the Hardware window shows them. The window only
 *          knows this interface: the app implements it over the
 *          emulator, the tests over fakes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_hardware.hpp"

Hardware::Hardware(QObject *parent)
    : QObject(parent)
{
}
