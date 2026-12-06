/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The names this computer's system gives its own things.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_systemwords.hpp"

SystemWords::SystemWords(QObject *parent)
    : QObject(parent)
{
}

QString
SystemWords::trash()
{
#ifdef Q_OS_WIN
    return tr("Recycle Bin");
#else
    return tr("Trash");
#endif
}
