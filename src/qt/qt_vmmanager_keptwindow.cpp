/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Library window's place, size and list width as the manager's
 *          settings keep them, in the old manager window's keys.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_keptwindow.hpp"

#include <QList>
#include <QStringList>

namespace KeptWindow {

namespace {

    /* The numbers of a list such as "1, 2"; none when one does not read */
    QList<int> numbers(const QString &list)
    {
        QList<int> found;
        for (const QString &item : list.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            bool      ok     = false;
            const int number = item.trimmed().toInt(&ok);
            if (!ok)
                return {};
            found.append(number);
        }
        return found;
    }

}

std::optional<Kept>
read(const Keys &keys)
{
    const QList<int> place = numbers(keys.coordinates);
    if ((place.size() != 4) || (place[2] <= 0) || (place[3] <= 0))
        return std::nullopt;

    const QList<int> panes = numbers(keys.splitter);
    return Kept { QRect(place[0], place[1], place[2], place[3]), keys.maximized.toInt() != 0, panes.isEmpty() ? 0 : qMax(0, panes[0]) };
}

Keys
write(const Kept &kept)
{
    const QRect &place = kept.place;
    return {
        QStringLiteral("%1, %2, %3, %4").arg(place.x()).arg(place.y()).arg(place.width()).arg(place.height()),
        kept.maximized ? QStringLiteral("1") : QString(),
        (kept.listWidth > 0) ? QStringLiteral("%1, %2").arg(kept.listWidth).arg(qMax(0, place.width() - kept.listWidth)) : QString(),
    };
}

}
