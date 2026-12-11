/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          keyName, a key's name as the app shows it, for every place that
 *          shows keys: the machine window's hints and the Preferences'
 *          shortcuts list.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_KEYNAME_HPP
#define QT_QUICK_KEYNAME_HPP

#include <QKeySequence>
#include <QString>

/* The system's name for a key, but for the main Enter key: Qt calls it
   Return, where a PC's keyboard says Enter, as on the keypad. macOS keeps
   its Return sign. */
inline QString
keyName(Qt::Key key)
{
#ifndef Q_OS_MACOS
    if (key == Qt::Key_Return)
        key = Qt::Key_Enter;
#endif
    return QKeySequence(QKeyCombination(key)).toString(QKeySequence::NativeText);
}

#endif
