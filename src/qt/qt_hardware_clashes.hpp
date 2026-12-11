/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Clashes on the Hardware page: two parts whose devices ask for
 *          the same IRQ, DMA channel or I/O address, and the note under
 *          each that names the other with a Go to. What each device asks
 *          for is read from its options (claimsOf in the device form).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_CLASHES_HPP
#define QT_HARDWARE_CLASHES_HPP

#include <QHash>
#include <QList>
#include <QString>
#include <QVariantMap>

namespace hardware {

/* What a part's device asks for */
struct Claim {
    enum class Kind { Irq,
                      Dma,
                      Address };

    QString part;
    /* The device's name, as the note names it */
    QString name;
    Kind    kind  = Kind::Irq;
    int     value = 0;
};

/* One of a part's claims that another part's device also makes */
struct Clash {
    Claim claim;
    Claim other;
};

/* Each part's clashes, by part key */
QHash<QString, QList<Clash>> clashesOf(const QList<Claim> &claims);

/* Puts a note row under each clashing part's row; sections gives each
   section's label by key, for the Go to */
void noteClashes(QList<QVariantMap> &rows, const QHash<QString, QList<Clash>> &clashes, const QHash<QString, QString> &sections);

}

#endif
