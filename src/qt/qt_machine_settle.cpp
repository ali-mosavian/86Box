/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenSettle: when the machine's screen has settled after the
 *          system inside took it over, and when to stop waiting.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_settle.hpp"

void
ScreenSettle::start(qint64 now)
{
    phase      = Firmware;
    shownOnce  = false;
    blank      = true;
    quietSince = now;
    heldSince  = now;
}

void
ScreenSettle::modeChanged(qint64 now)
{
    quietSince = now;
    if ((phase == Firmware) && shownOnce) {
        phase     = Watching;
        watchedAt = now;
    }
}

void
ScreenSettle::pictureChanged(qint64 now, bool isBlank)
{
    quietSince = now;
    blank      = isBlank;
    shownOnce  = shownOnce || !isBlank;
}

void
ScreenSettle::drivesUsed(qint64 now)
{
    quietSince = now;
}

void
ScreenSettle::setHeld(qint64 now, bool isHeld)
{
    if (isHeld == held)
        return;
    held = isHeld;
    if (held) {
        heldSince = now;
        return;
    }
    /* Still again only from now; the time held is no time waited */
    quietSince = now;
    watchedAt += now - heldSince;
}

ScreenSettle::Verdict
ScreenSettle::check(qint64 now)
{
    if ((phase != Watching) || held)
        return Waiting;
    if (!blank && ((now - quietSince) >= stillFor)) {
        phase = Over;
        return Settled;
    }
    if ((now - watchedAt) >= waitFor) {
        phase = Over;
        return GaveUp;
    }
    return Waiting;
}

bool
ScreenSettle::isBlank(const QImage &picture)
{
    if (picture.isNull())
        return true;
    const QImage pixels = picture.convertToFormat(QImage::Format_RGB32);
    const QRgb   first  = pixels.pixel(0, 0) | 0xff000000;
    for (int y = 0; y < pixels.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
        for (int x = 0; x < pixels.width(); ++x)
            if ((line[x] | 0xff000000) != first)
                return false;
    }
    return true;
}
