/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Saves pictures of a Qt Quick window as PNG files, for developers
 *          to check it against the design. With BEIGEBOX_UI_SNAPSHOTS set,
 *          F12 takes one; the gallery takes one per theme.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_snapshot.hpp"

#include <QDir>
#include <QImage>

Snapshot::Snapshot(QObject *parent)
    : QObject(parent)
{
}

void
Snapshot::setWindow(QQuickWindow *window)
{
    if (window == target)
        return;

    target = window;
    emit windowChanged();
}

void
Snapshot::setFolder(const QString &folder)
{
    if (folder == saveFolder)
        return;

    saveFolder = folder;
    emit folderChanged();
}

bool
Snapshot::take(const QString &name)
{
    if (saveFolder.isEmpty() || !target)
        return false;

    /* The window renders a frame for it, so the picture shows every change
       made so far, even when no frame was due */
    const QImage  image = target->grabWindow();
    const QString path  = QDir(saveFolder).filePath(name + QStringLiteral(".png"));

    if (image.isNull() || !image.save(path)) {
        qWarning("Snapshot: could not save %s", qPrintable(path));
        return false;
    }

    qInfo("Snapshot: %s", qPrintable(path));
    return true;
}
