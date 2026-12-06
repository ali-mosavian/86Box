/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The table of preferences and key bindings the Preferences page
 *          shows, over the emulator's global settings: each row reads its
 *          setting and writes it, saving that one setting to the global
 *          configuration.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_PREFERENCES_TABLE_HPP
#define QT_PREFERENCES_TABLE_HPP

#include "qt_quick_about.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_shortcuts.hpp"

#include <QPointer>

#include <functional>

class RomSet;

namespace PreferenceTable {

/* What rows need from the process they are shown in. Every hook may be
   left out. */
struct Hooks {
    /* Whether machines run, which keeps the machine folder as it is */
    std::function<bool()> machinesRunning;
    /* The machine folder changed */
    std::function<void()> machineFolderChanged;
    /* Opens a folder in the system's file manager */
    std::function<void(const QString &)> openFolder;
    /* The ROM set, for its row; no row without it */
    QPointer<RomSet> romSet;
    /* The folder the ROM set is put in */
    QString romFolder;
    /* The check for a newer version; no update row without it */
    QPointer<Updates> updates;
};

/* The sections, in the order shown */
QList<AppPreferences::Section> sections();
/* Every preference, in the order shown */
QList<Preference> preferences(const Hooks &hooks);
/* The section the shortcuts are shown in */
QString shortcutsSection();

/* The groups of the key bindings, and the bindings in the order shown */
QList<Shortcuts::GroupTitle> shortcutGroups();
QList<KeyBinding>            keyBindings();

}

#endif
