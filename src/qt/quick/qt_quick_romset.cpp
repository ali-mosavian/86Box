/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          RomSet, the ROM set as the Qt Quick UI shows it: whether it is
 *          there, and how far getting it is. UserRomSet implements it; the
 *          first run and the ROM set banner show it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_romset.hpp"

RomSet::RomSet(QObject *parent)
    : QObject(parent)
{
}

void
RomSet::setState(State state, const QString &error)
{
    setProgress(-1);
    const QString why = (state == Failed) ? error : QString();
    if ((state == current) && (why == reason))
        return;

    current = state;
    reason  = why;
    emit stateChanged();
}

void
RomSet::setProgress(qreal progress, qint64 received)
{
    if (qFuzzyCompare(progress + 2, fraction + 2) && (received == bytes))
        return;

    fraction = progress;
    bytes    = received;
    emit progressChanged();
}
