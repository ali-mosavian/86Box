/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          SettingsWatch: the machines' settings files on the system's
 *          file watcher.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_settingswatch.hpp"

#include <QFileInfo>

#include <utility>

namespace {

/* How long a save's writes are let settle before the file is read, in ms */
constexpr int settleTime = 100;

}

SettingsWatch::SettingsWatch(QObject *parent)
    : QObject(parent)
{
    settling.setSingleShot(true);
    settling.setInterval(settleTime);
    connect(&watcher, &QFileSystemWatcher::fileChanged, this, &SettingsWatch::heard);
    connect(&settling, &QTimer::timeout, this, &SettingsWatch::settled);
}

void
SettingsWatch::watch(const QStringList &paths)
{
    if (!watcher.files().isEmpty())
        watcher.removePaths(watcher.files());
    files.clear();
    written.clear();
    for (const QString &path : paths) {
        const QString file = QFileInfo(path).absoluteFilePath();
        files << file;
        if (QFileInfo::exists(file))
            watcher.addPath(file);
    }
}

void
SettingsWatch::heard(const QString &path)
{
    if (!files.contains(path))
        return;
    /* A file put in place anew is another file to the system's watcher,
       which forgets the old one */
    if (!watcher.files().contains(path) && QFileInfo::exists(path))
        watcher.addPath(path);
    written.insert(path);
    settling.start();
}

void
SettingsWatch::settled()
{
    const QSet<QString> said = std::exchange(written, {});
    for (const QString &file : said)
        emit changed(file);
}
