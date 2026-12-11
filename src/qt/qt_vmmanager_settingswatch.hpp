/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          SettingsWatch, the Library's ear on its machines' settings
 *          files: it says which one was written, by the machine's own
 *          process as it puts an image in a drive or ejects one, by the
 *          Hardware page, or by anything else. VMManagerRows reads the
 *          machine again then, so the details show what is in each drive.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_SETTINGSWATCH_HPP
#define QT_VMMANAGER_SETTINGSWATCH_HPP

#include <QFileSystemWatcher>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

/* Watches each machine's settings file. A save writes a file in a burst, or
   puts a new one in its place; the file is named once the burst is over,
   and a file put in place anew is watched on. */
class SettingsWatch final : public QObject {
    Q_OBJECT

public:
    explicit SettingsWatch(QObject *parent = nullptr);

    /* Watches these settings files, and no others */
    void watch(const QStringList &files);

signals:
    void changed(const QString &file);

private:
    /* A file was written or replaced: watched on, and named once settled */
    void heard(const QString &path);
    void settled();

    QFileSystemWatcher watcher;
    QStringList        files;
    QSet<QString>      written;
    QTimer             settling;
};

#endif
