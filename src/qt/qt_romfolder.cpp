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
#include "qt_romfolder.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

namespace RomFolder {

namespace {

    bool hasSet(const QDir &folder) { return folder.exists(QStringLiteral("machines")); }

    QString tr(const char *text) { return QCoreApplication::translate("RomFolder", text); }

}

QString
setIn(const QString &folder)
{
    const QDir top(folder);
    if (hasSet(top))
        return top.absolutePath();

    for (const QString &name : top.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        if (const QDir inside(top.filePath(name)); hasSet(inside))
            return inside.absolutePath();
    return {};
}

bool
install(const QString &from, const QString &to, bool move, const Progress &progress, QString *error)
{
    const QDir  source(from);
    QStringList files;
    for (QDirIterator found(from, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); found.hasNext();)
        files.append(source.relativeFilePath(found.next()));

    const QDir target(to);
    for (int done = 0; done < files.size(); done++) {
        if (progress && !progress(done, int(files.size()))) {
            *error = tr("Putting the ROM set in place was stopped.");
            return false;
        }

        const QString file   = files.at(done);
        const QString placed = target.filePath(file);
        if (!target.mkpath(QFileInfo(file).path()) || (QFile::exists(placed) && !QFile::remove(placed))
            || !(move ? QFile::rename(source.filePath(file), placed) || QFile::copy(source.filePath(file), placed)
                      : QFile::copy(source.filePath(file), placed))) {
            *error = tr("Could not put %1 in place.").arg(QDir::toNativeSeparators(placed));
            return false;
        }
    }

    if (progress)
        progress(int(files.size()), int(files.size()));
    return true;
}

}
