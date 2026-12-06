/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What About shows of the app and of its updates: the facts the
 *          app was built with, and the state of a check for a newer
 *          version, which the app's check or a test's fake moves.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_about.hpp"

#include <QClipboard>
#include <QGuiApplication>

AboutInfo::AboutInfo(const Facts &facts, QObject *parent)
    : QObject(parent)
    , facts(facts)
{
}

QString
AboutInfo::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

void
AboutInfo::copy(const QString &text) const
{
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

Updates::Updates(const QString &current, bool builds, QObject *parent)
    : QObject(parent)
    , running(current)
    , numbered(builds)
{
}

void
Updates::setState(State state, const QString &latest, const QString &notes, const QString &error)
{
    const QString found = (state == Available) ? latest : QString();
    const QString why   = (state == Failed) ? error : QString();
    if ((state == now) && (found == newest) && (why == reason) && (notes == newestNotes))
        return;

    now         = state;
    newest      = found;
    newestNotes = (state == Available) ? notes : QString();
    reason      = why;
    emit changed();
}

void
Updates::setSkipped(bool skipped)
{
    if (skipped == skippedNewest)
        return;

    skippedNewest = skipped;
    emit changed();
}
