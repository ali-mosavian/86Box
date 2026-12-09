/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PictureWatch: the machines' folders and their screenshots
 *          folders on the system's file watcher.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_picturewatch.hpp"

#include <QDir>
#include <QFileInfo>

namespace {

QString
screenshotsOf(const QString &folder)
{
    return QDir(folder).filePath(QStringLiteral("screenshots"));
}

}

PictureWatch::PictureWatch(QObject *parent)
    : QObject(parent)
{
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &PictureWatch::heard);
}

void
PictureWatch::watch(const QStringList &folders)
{
    if (!watcher.directories().isEmpty())
        watcher.removePaths(watcher.directories());
    machines.clear();
    for (const QString &folder : folders) {
        const QString path = QDir(folder).absolutePath();
        machines << path;
        watcher.addPath(path);
        if (QFileInfo(screenshotsOf(path)).isDir())
            watcher.addPath(screenshotsOf(path));
    }
}

void
PictureWatch::heard(const QString &path)
{
    if (machines.contains(path)) {
        /* Its screenshots folder may have just been made */
        if (QFileInfo(screenshotsOf(path)).isDir() && !watcher.directories().contains(screenshotsOf(path)))
            watcher.addPath(screenshotsOf(path));
        emit changed(path);
        return;
    }
    const QString machine = QFileInfo(path).absolutePath();
    if (machines.contains(machine))
        emit changed(machine);
}
