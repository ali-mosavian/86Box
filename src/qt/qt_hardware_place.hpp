/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          HardwarePlace, where the Hardware page opens: a section, a
 *          part with its list open, or a file to add as a drive. The
 *          Library passes one to a machine's process, on its command
 *          line or in the manager's ShowSettings, as one line of text;
 *          qt_quick.cpp opens the page there.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_PLACE_HPP
#define QT_HARDWARE_PLACE_HPP

#include <QString>

struct HardwarePlace {
    enum class Kind {
        /* The page's top */
        Top,
        /* A section, by its key: "storage", as a machine's device asks */
        Section,
        /* A part by its key, with its list open, as a Library row asks */
        List,
        /* A disk image, by its path, in the dialog that adds it as a
           drive, filled in, as a file dropped on the Library's Drives */
        File
    };

    Kind    kind = Kind::Top;
    QString value;

    static HardwarePlace section(const QString &key) { return { Kind::Section, key }; }
    static HardwarePlace list(const QString &key) { return { Kind::List, key }; }
    static HardwarePlace file(const QString &path) { return { Kind::File, path }; }

    /* As one line of text, and back: "list:memory", "file:/vms/a.vhd";
       a bare word is a section, as older callers pass it */
    QString              toString() const;
    static HardwarePlace parse(const QString &text);
};

#endif
