/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WindowHold holds a window at one size, so neither the user nor
 *          the window manager sizes it, or lets it go down to its smallest
 *          size. Its size and its limits change together, so a held window
 *          goes from its old size to its new one in one step, never through
 *          an in-between one: macOS redraws a window for each. WindowHug
 *          says when and at what size.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_WINDOWHOLD_HPP
#define QT_QUICK_WINDOWHOLD_HPP

#include <QObject>
#include <QPointer>
#include <QSize>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

class WindowHold : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    /* The size the window is held at; an empty one lets it go */
    Q_PROPERTY(QSize size READ size WRITE setSize NOTIFY sizeChanged)
    /* The window's smallest size while it isn't held */
    Q_PROPERTY(QSize smallest READ smallest WRITE setSmallest NOTIFY smallestChanged)

public:
    explicit WindowHold(QObject *parent = nullptr);

    QWindow *window() const { return target; }
    void     setWindow(QWindow *window);
    QSize    size() const { return held; }
    void     setSize(const QSize &size);
    QSize    smallest() const { return least; }
    void     setSmallest(const QSize &size);

signals:
    void windowChanged();
    void sizeChanged();
    void smallestChanged();

private:
    void apply();

    QPointer<QWindow> target;
    QSize             held;
    QSize             least;
};

#endif
