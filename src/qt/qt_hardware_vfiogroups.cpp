/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The PCI passthrough list's IOMMU groups: the others of a
 *          group a device passed through takes are half ticked.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_vfiogroups.hpp"

#include <QSet>

namespace hardware {

namespace {

    const QString onKey    = QStringLiteral("on");
    const QString groupKey = QStringLiteral("group");
    const QString notFound = QStringLiteral("??");

}

const QString halfTicked = QStringLiteral("partial");

bool
passedThrough(const QVariant &row)
{
    const QVariant on = row.toMap().value(onKey);
    return (on.typeId() == QMetaType::Bool) && on.toBool();
}

void
markGroups(QVariantList &rows)
{
    QSet<QString> taken;
    for (const QVariant &row : std::as_const(rows)) {
        if (passedThrough(row))
            taken.insert(row.toMap().value(groupKey).toString());
    }
    for (QVariant &row : rows) {
        if (passedThrough(row))
            continue;
        QVariantMap   device = row.toMap();
        const QString group  = device.value(groupKey).toString();
        const bool    half   = (group != notFound) && taken.contains(group);
        device.insert(onKey, half ? QVariant(halfTicked) : QVariant(false));
        row = device;
    }
}

}
