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
#ifndef QT_QUICK_SNAPSHOT_HPP
#define QT_QUICK_SNAPSHOT_HPP

#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>

/* Saves pictures of a window as PNG files in a folder, each named by the
   caller. It saves nothing while the folder is empty. Each saved picture
   logs "Snapshot: <path>", for scripts and tests to wait on. */
class Snapshot : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)

public:
    explicit Snapshot(QObject *parent = nullptr);

    QQuickWindow *window() const { return target; }
    void          setWindow(QQuickWindow *window);
    QString       folder() const { return saveFolder; }
    void          setFolder(const QString &folder);

    /* Draws the window as it is now, its own color included, and saves it as
       <folder>/<name>.png. Returns whether it saved. */
    Q_INVOKABLE bool take(const QString &name);

signals:
    void windowChanged();
    void folderChanged();

private:
    QPointer<QQuickWindow> target;
    QString                saveFolder;
};

#endif
