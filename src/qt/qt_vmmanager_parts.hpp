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
#ifndef QT_VMMANAGER_PARTS_HPP
#define QT_VMMANAGER_PARTS_HPP

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <optional>

namespace MachineParts {

/* A machine's configuration: each section's keys and values */
using Config = QHash<QString, QHash<QString, QString>>;

/* A part of a machine: what it is, which one it has, and a detail to show
   dim beside it */
struct Part {
    QString name;
    QString value;
    QString detail;

    QVariantMap toMap() const;
};

/* The emulator names machines and devices "[tag] name", the tag a bus or a
   chipset. A part made of such items shows their names, and their tags,
   each once, as its detail, a bus in the Hardware page's words. */
Part tagged(const QString &name, const QStringList &items);

/* A part made of items as tagged() makes it, for a part shown only when the
   machine has one: nothing when no item names a device, an item that is
   one of noneWords naming none */
std::optional<Part> taggedIfAny(const QString &name, const QStringList &items, const QStringList &noneWords);

/* The speed a CPU table entry's name gives: "66" for "66 (P54C)", "33" for
   "33/66" */
QString speed(const QString &cpuName);

/* Where a configuration names devices that may need ROM files: the part
   they make, the section and keys that name them by internal name, and
   whether the emulator finds a named device's ROMs */
struct RomSlot {
    QString                                       part;
    QString                                       section;
    QStringList                                   keys;
    std::function<bool(const QByteArray &device)> found;
};

/* The parts with a device whose ROMs are not found, each once, in the
   order of the slots */
QStringList partsMissingRoms(const Config &config, const QList<RomSlot> &romSlots);
}

#endif
