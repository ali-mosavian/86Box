/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineKeyboard: the key combinations every machine offers.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_machinekeyboard.hpp"

#include <QVariantMap>

MachineKeyboard::MachineKeyboard(QObject *parent)
    : QObject(parent)
{
}

QVariantList
MachineKeyboard::combinations() const
{
    const auto combination = [](const char *name, const QString &text) {
        return QVariantMap {
            { QStringLiteral("name"), QString::fromLatin1(name) },
            { QStringLiteral("text"), text                      }
        };
    };
    return { combination("ctrl_alt_del", QStringLiteral("Ctrl+Alt+Del")),
             combination("ctrl_alt_esc", QStringLiteral("Ctrl+Alt+Esc")),
             combination("alt_tab", QStringLiteral("Alt+Tab")),
             combination("alt_f4", QStringLiteral("Alt+F4")),
             combination("alt_enter", QStringLiteral("Alt+Enter")),
             combination("print_screen", tr("Print Screen")) };
}
