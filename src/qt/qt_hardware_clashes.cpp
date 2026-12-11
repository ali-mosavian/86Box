/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Hardware page's clashes and the notes that tell of them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_clashes.hpp"

#include <QCoreApplication>

namespace hardware {

namespace {

QString
tr(const char *text)
{
    return QCoreApplication::translate("Hardware", text);
}

/* The claim as the board names it: "IRQ 5", "DMA channel 1",
   "Address 220h" */
QString
named(const Claim &claim)
{
    switch (claim.kind) {
        case Claim::Kind::Irq:
            return tr("IRQ %1").arg(claim.value);
        case Claim::Kind::Dma:
            return tr("DMA channel %1").arg(claim.value);
        case Claim::Kind::Address:
            return tr("Address %1h").arg(QString::number(claim.value, 16).toUpper());
    }
    return {};
}

/* Where the part's options button has it, for those that have one */
QString
whereToMove(const Claim &claim)
{
    switch (claim.kind) {
        case Claim::Kind::Irq:
            return tr("the sliders button has the IRQ");
        case Claim::Kind::Dma:
            return tr("the sliders button has the DMA channel");
        case Claim::Kind::Address:
            return tr("the sliders button has the address");
    }
    return {};
}

/* A part named in the middle of a sentence: "the sound card", but
   "network card 2" */
QString
inSentence(const QString &label)
{
    if (label.isEmpty())
        return label;
    const QString lower = label.at(0).toLower() + label.mid(1);
    return lower.back().isDigit() ? lower : tr("the %1").arg(lower);
}

}

QHash<QString, QList<Clash>>
clashesOf(const QList<Claim> &claims)
{
    QHash<QString, QList<Clash>> clashes;
    for (const Claim &claim : claims) {
        for (const Claim &other : claims) {
            if ((other.part != claim.part) && (other.kind == claim.kind) && (other.value == claim.value))
                clashes[claim.part].append({ claim, other });
        }
    }
    return clashes;
}

void
noteClashes(QList<QVariantMap> &rows, const QHash<QString, QList<Clash>> &clashes, const QHash<QString, QString> &sections)
{
    /* The label and section of each part, for the note that names one */
    QHash<QString, QString> labels;
    QHash<QString, QString> sectionOf;
    for (const QVariantMap &row : std::as_const(rows)) {
        const QString key = row.value(QStringLiteral("key")).toString();
        labels.insert(key, row.value(QStringLiteral("label")).toString());
        sectionOf.insert(key, row.value(QStringLiteral("section")).toString());
    }

    for (qsizetype i = rows.size() - 1; i >= 0; i--) {
        const QVariantMap row = rows.at(i);
        const QString     key = row.value(QStringLiteral("key")).toString();
        const auto        own = clashes.constFind(key);
        if (own == clashes.constEnd())
            continue;

        for (qsizetype c = own->size() - 1; c >= 0; c--) {
            const Clash  &clash = own->at(c);
            const QString after = row.value(QStringLiteral("options")).toBool()
                ? tr("One of the two will not work until either moves; %1.").arg(whereToMove(clash.claim))
                : tr("One of the two will not work until either moves.");
            QVariantMap   note {
                { QStringLiteral("key"),     QStringLiteral("%1.clash.%2").arg(key).arg(c) },
                { QStringLiteral("kind"),    QStringLiteral("note")                         },
                { QStringLiteral("section"), row.value(QStringLiteral("section"))           },
                { QStringLiteral("warn"),    true                                           },
                { QStringLiteral("goTo"),    clash.other.part                               },
                { QStringLiteral("label"),
                 tr("%1 is also used by %2, %3. %4").arg(named(clash.claim), inSentence(labels.value(clash.other.part)), clash.other.name, after) },
            };
            if (row.contains(QStringLiteral("fold")))
                note.insert(QStringLiteral("fold"), row.value(QStringLiteral("fold")));
            /* Go to the other part's section, or the part itself when its
               section has no name */
            const QString there = sections.value(sectionOf.value(clash.other.part));
            note.insert(QStringLiteral("goToText"), tr("Go to %1").arg(there.isEmpty() ? labels.value(clash.other.part) : there));
            rows.insert(i + 1, note);
        }
    }
}

}
