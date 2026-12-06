/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A machine's parts as the Library shows them, from the names
 *          the emulator's tables give them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_PARTS_HPP
#define QT_VMMANAGER_PARTS_HPP

#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace MachineParts {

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
   each once, as its detail. */
Part tagged(const QString &name, const QStringList &items);

/* The speed a CPU table entry's name gives: "66" for "66 (P54C)", "33" for
   "33/66" */
QString speed(const QString &cpuName);

}

#endif
