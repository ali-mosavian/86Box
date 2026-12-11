/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FrameFullScreen, the system's own full screen for a window of a
 *          fixed size, such as a machine's window while it fits its guest:
 *          on macOS. Qt turns the green title-bar button off on such a
 *          window; this keeps it on, and says as the system begins full
 *          screen by any of its ways (the button, its menu, the system's
 *          keys), so the window lets go of its size before it grows. In
 *          full screen it says how far the system's own bars come down
 *          over the window's top when they drop in, so a bar of the
 *          window's can sit under them. Elsewhere the frame has no such
 *          control or bars and this does nothing.
 *          MachineWindow uses it; the macOS side is in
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
    /* How far down over the window's top the system's bars come in full
       screen, such as macOS's menu bar and title bar; none otherwise */
    Q_PROPERTY(qreal coveredTop READ coveredTop NOTIFY coveredTopChanged)

public:
    explicit FrameFullScreen(QObject *parent = nullptr);
    ~FrameFullScreen() override;

    QWindow *window() const { return target; }
    void     setWindow(QWindow *window);
    qreal    coveredTop() const { return covered; }

signals:
    void windowChanged();
    void coveredTopChanged();
    /* The system begins to make the window fill the screen; it is not
       full screen yet */
    void entering();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    /* Watches the window's frame, once it has one; again after the system
       may have made the frame anew */
    void take();
    /* Stops, as the window goes */
    void giveBack();
    /* How far the system's bars come over the window as it is now */
    qreal systemCover() const;
    /* Measures it again, as the window goes in or out of full screen */
    void measure();

    QPointer<QWindow> target;
    qreal             covered = 0;
    /* What the system's side keeps */
    void *native = nullptr;
};

#endif
