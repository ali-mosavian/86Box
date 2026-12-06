/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Finds a ROM set inside a folder and copies or moves it into the
 *          ROM folder. UserRomSet puts downloaded and picked sets in place
 *          with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_ROMFOLDER_HPP
#define QT_ROMFOLDER_HPP

#include <QString>

#include <functional>

namespace RomFolder {

/* The folder holding a ROM set within folder, known by the set's "machines"
   folder: folder itself, else the folder in it that has one, such as an
   archive's top folder or a "roms" folder. Empty when there is none. */
QString setIn(const QString &folder);

/* Says how far putting a set in place got: files done of total. A false
   return stops it. */
using Progress = std::function<bool(int done, int total)>;

/* Puts every file in the folder from into the folder to, in the same places,
   replacing files of the same name. Moves them when move is set, else copies
   them. Returns false with the reason in error. */
bool install(const QString &from, const QString &to, bool move, const Progress &progress, QString *error);

}

#endif
