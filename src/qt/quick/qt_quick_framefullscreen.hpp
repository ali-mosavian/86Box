/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FrameFullScreen, the full-screen control on a window's frame:
 *          macOS's green title-bar button. Qt turns that button off on a
 *          window of a fixed size, such as a machine's window while it
 *          fits its guest; this keeps it on and has it say pressed, so it
 *          goes to full screen the way the window's own Full screen button
 *          does. Elsewhere the frame has no such control and this does
 *          nothing. MachineWindow uses it; the macOS side is in
 *          qt_quick_framefullscreen_macos.mm.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_FRAMEFULLSCREEN_HPP
#define QT_QUICK_FRAMEFULLSCREEN_HPP

#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

class FrameFullScreen : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)

public:
    explicit FrameFullScreen(QObject *parent = nullptr);
    ~FrameFullScreen() override;

    QWindow *window() const { return target; }
    void     setWindow(QWindow *window);

signals:
    void windowChanged();
    /* The frame's control was used, in or out of full screen */
    void pressed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    /* Takes over the frame's control of the window, once it has one; again
       after the system may have made the frame anew */
    void take();
    /* Gives it back, as the window goes */
    void giveBack();

    QPointer<QWindow> target;
    /* What the system's side keeps */
    void *native = nullptr;
};

#endif
