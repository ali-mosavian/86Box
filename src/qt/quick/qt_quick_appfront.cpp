/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppFront off macOS, where a process asked to show a window
 *          comes forward on its own; qt_quick_appfront_macos.mm has the
 *          macOS one.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_appfront.hpp"

AppFront::AppFront(QObject *parent)
    : QObject(parent)
{
}

#ifndef Q_OS_MACOS
void
AppFront::letOthersIn()
{
}

void
AppFront::take()
{
}
#endif
