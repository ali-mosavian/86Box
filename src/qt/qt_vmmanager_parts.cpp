/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Building blocks for naming a machine's parts: a configuration as
 *          sections of keys, the emulator's tagged names, CPU speeds and
 *          parts that miss ROMs. The hardware and drives readers build on
 *          it; it needs no emulator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_parts.hpp"
#include "qt_hardware_words.hpp"

#include <QRegularExpression>

#include <algorithm>

namespace MachineParts {

QVariantMap
Part::toMap() const
{
    return {
        { QStringLiteral("name"),   name   },
        { QStringLiteral("value"),  value  },
        { QStringLiteral("detail"), detail },
    };
}

Part
tagged(const QString &name, const QStringList &items)
{
    static const QRegularExpression tag(QStringLiteral(R"(^\[([^\]]+)\]\s*(.*)$)"));

    QStringList names;
    QStringList tags;
    for (const QString &item : items) {
        const auto match = tag.match(item.trimmed());
        if (!match.hasMatch()) {
            names.append(item.trimmed());
            continue;
        }
        names.append(match.captured(2));
        if (const QString words = hardware::busWords(match.captured(1)); !tags.contains(words))
            tags.append(words);
    }
    names.removeAll(QString());

    return { name, names.join(QStringLiteral(", ")), tags.join(QStringLiteral(", ")) };
}

std::optional<Part>
taggedIfAny(const QString &name, const QStringList &items, const QStringList &noneWords)
{
    QStringList named;
    for (const QString &item : items)
        if (const QString trimmed = item.trimmed(); !trimmed.isEmpty() && !noneWords.contains(trimmed))
            named.append(trimmed);
    if (named.isEmpty())
        return std::nullopt;
    return tagged(name, named);
}

QString
speed(const QString &cpuName)
{
    return cpuName.section(QLatin1Char('/'), 0, 0).section(QStringLiteral(" ("), 0, 0).trimmed();
}

QStringList
partsMissingRoms(const Config &config, const QList<RomSlot> &romSlots)
{
    QStringList parts;
    for (const RomSlot &slot : romSlots) {
        const auto section = config.value(slot.section);
        const bool missing = std::any_of(slot.keys.cbegin(), slot.keys.cend(), [&](const QString &key) {
            const QString device = section.value(key);
            return !device.isEmpty() && (device != QStringLiteral("none")) && (device != QStringLiteral("internal"))
                && !slot.found(device.toUtf8());
        });
        if (missing && !parts.contains(slot.part))
            parts.append(slot.part);
    }
    return parts;
}
}
