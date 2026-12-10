/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The phrases one act has wherever the app offers it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_phrases.hpp"

Phrases::Phrases(QObject *parent)
    : QObject(parent)
{
}

QString
Phrases::insertImage()
{
    return tr("Insert an image…");
}

QStringList
Phrases::imageFilters()
{
    return { tr("Disc and floppy images (*.iso *.cue *.bin *.ccd *.mds *.nrg *.chd *.img *.ima *.86f *.fdi *.imd *.td0 *.dsk *.vfd *.flp)"),
             tr("All files (*)") };
}

QString
Phrases::changeHardware()
{
    return tr("Change hardware…");
}

QString
Phrases::keyboardShortcuts()
{
    return tr("Keyboard shortcuts");
}

QString
Phrases::asHint(const QString &phrase)
{
    QString hint = phrase;
    while (hint.endsWith(QChar(0x2026)) || hint.endsWith(QLatin1Char('.')))
        hint.chop(1);
    return hint;
}
