/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PictureWatch, the Library's ear on its machines' folders: it
 *          says which machine's folder or screenshots changed, as when a
 *          running machine takes its picture, so VMManagerRows shows the
 *          new picture and count.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_PICTUREWATCH_HPP
#define QT_VMMANAGER_PICTUREWATCH_HPP

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>

/* Watches each machine's folder and the screenshots folder in it, once
   there; a change in either names the machine's folder */
class PictureWatch final : public QObject {
    Q_OBJECT

public:
    explicit PictureWatch(QObject *parent = nullptr);

    /* Watches these machines' folders, and no others */
    void watch(const QStringList &folders);

signals:
    void changed(const QString &folder);

private:
    /* A folder changed: whose machine it is, and its screenshots folder
       watched once it is there */
    void heard(const QString &path);

    QFileSystemWatcher watcher;
    QStringList        machines;
};

#endif
