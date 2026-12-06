/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What must be in place for a machine to start, as the Qt
 *          Quick UI shows it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_checks.hpp"

#include <QLocale>

#include <algorithm>

QVariantMap
MachineChecks::check(bool ok, const QString &text, const QString &problem, const QString &notice)
{
    return {
        { QStringLiteral("ok"),      ok                       },
        { QStringLiteral("text"),    text                     },
        { QStringLiteral("problem"), ok ? QString() : problem },
        { QStringLiteral("notice"),  ok ? QString() : notice  },
    };
}

QVariantMap
MachineChecks::roms(const MachineHardware::Source &source, const QString &machineName)
{
    const QStringList noRom = MachineHardware::missingRoms(source);
    return check(noRom.isEmpty(), noRom.isEmpty() ? tr("ROMs present") : tr("ROM missing for %1").arg(QLocale().createSeparatedList(noRom)),
                 tr("ROM missing"), tr("%1 is missing a ROM").arg(machineName));
}

QVariantList
MachineChecks::images(const QList<MachineDrives::Drive> &drives, const QString &machineName)
{
    if (std::none_of(drives.cbegin(), drives.cend(), [](const auto &drive) { return !drive.path.isEmpty(); }))
        return {};

    const int count = int(MachineDrives::missingImages(drives).size());
    return { check(count == 0, (count == 0) ? tr("Disk and CD images found") : tr("%n image(s) missing", nullptr, count), tr("Image missing"),
                   tr("%1 is missing %n disk image(s)", nullptr, count).arg(machineName)) };
}
