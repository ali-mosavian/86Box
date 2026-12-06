/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          GuestInput, where GuestScreen hands the keys and the pointer
 *          the user aims at a guest's screen. The app turns them into the
 *          emulated keyboard, mouse and tablet; the tests record them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_GUESTINPUT_HPP
#define QT_QUICK_GUESTINPUT_HPP

#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QtQml/qqmlregistration.h>

class FrameSource;
class QKeyEvent;
class QQuickItem;

/* The pointer over a guest's screen */
struct GuestPointer {
    enum Kind {
        Press,
        Release,
        Move,
        Wheel,
        Enter,
        Leave,
    };

    Kind kind = Move;
    /* The monitor whose picture it is over */
    FrameSource *source = nullptr;
    /* The item that shows the picture */
    QQuickItem *item = nullptr;
    /* Where in the picture: 0 to 1 across and down, outside that when off
       the picture */
    QPointF position;
    /* Where in the item's window, for what holds the pointer there */
    QPointF               windowPosition;
    Qt::MouseButton       button    = Qt::NoButton;
    Qt::MouseButtons      buttons   = Qt::NoButton;
    Qt::KeyboardModifiers modifiers = Qt::NoModifier;
    /* For Wheel: as QWheelEvent gives it */
    QPoint angleDelta;
    bool   inverted = false;
};

/* Takes the user's input for the guest */
class GuestInput : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its input")

public:
    explicit GuestInput(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    /* A key went down or up while a guest's screen had the keyboard.
       Returns whether it was used, by the guest or as one of the app's
       commands; a key it leaves goes on to the window. */
    virtual bool key(QKeyEvent *event) = 0;
    /* Whether a key the window would take as a shortcut goes to the guest
       instead */
    virtual bool takesShortcut(QKeyEvent *event) = 0;
    /* The pointer did something over a guest's screen. Returns whether it
       was used. */
    virtual bool pointer(const GuestPointer &event) = 0;
    /* The screen lost the keyboard: keys held down go up */
    virtual void keyboardLost() = 0;
};

#endif
