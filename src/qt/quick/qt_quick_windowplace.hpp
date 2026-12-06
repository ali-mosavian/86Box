/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WindowPlace, where a window goes on the desktop: beside another
 *          one inside the free area of its screen, and whether a place kept
 *          from last time is still on a screen. A machine's other screens'
 *          windows use it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_WINDOWPLACE_HPP
#define QT_QUICK_WINDOWPLACE_HPP

#include <QObject>
#include <QRect>
#include <QtQml/qqmlregistration.h>

class QWindow;

class WindowPlace : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit WindowPlace(QObject *parent = nullptr);

    /* The space between a window and the one it is put beside */
    static constexpr int gap = 16;

    /* Where a frame of frameSize goes beside another frame: on its right,
       else on its left, top edges level. Either way it is kept inside the
       free area, its top-left corner first, so its title bar shows. */
    static QRect beside(const QRect &other, const QSize &frameSize, const QRect &available);
    /* Whether a window at place, without its frame, would have its title
       bar on one of the screens */
    Q_INVOKABLE static bool reachable(const QRect &place);

    /* Moves a window beside another, inside the free area of the other's
       screen */
    Q_INVOKABLE static void placeBeside(QWindow *window, QWindow *other);
    /* Whether two windows' frames cover each other */
    Q_INVOKABLE static bool overlap(const QWindow *window, const QWindow *other);
};

#endif
