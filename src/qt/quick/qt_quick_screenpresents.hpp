/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          When a window's frames reach the screen, where the system says:
 *          on macOS each Metal drawable a window takes tells when it was
 *          shown (qt_quick_screenpresents_macos.mm). A guest screen
 *          (qt_quick_guestscreen) draws a frame at once only while the
 *          screen keeps up, and the lag meter (qt_quick_lagmeter) times
 *          frames to the screen with it. Elsewhere nothing feeds it, and
 *          the screen never counts as behind.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SCREENPRESENTS_HPP
#define QT_QUICK_SCREENPRESENTS_HPP

#include <QObject>
#include <QtGlobal>

#include <functional>
#include <memory>

class QQuickWindow;

class ScreenPresents final : public QObject {
    Q_OBJECT

public:
    /* What to call once a frame reached the screen: with when, in
       microseconds of the system's present clock, or 0 if it never will */
    using Shown = std::function<void(qint64 at)>;
    /* Asked as each frame starts drawing, on the window's render thread:
       what to call when that frame reaches the screen, or nothing */
    using Watcher = std::function<Shown()>;

    /* The window's, made the first time it is asked for; on its thread */
    static ScreenPresents *of(QQuickWindow *window);
    ~ScreenPresents() override;

    /* Whether the last frame the window drew is still on its way to the
       screen */
    bool behind() const;
    /* Asked for each frame from now on; one at a time */
    void setWatcher(Watcher watcher);

    /* For the system's hook, or a test: the window starts drawing a frame,
       on its render thread. What it gives back is called once that frame
       reached the screen, from any thread, also after this is gone. */
    Shown drawing();

signals:
    /* The last frame the window drew reached the screen, or never will; on
       the window's thread */
    void caughtUp();

private:
    explicit ScreenPresents(QQuickWindow *window);
    /* Has the system feed it the window's frames, where it can */
    static void feedFromSystem(QQuickWindow *window, ScreenPresents *presents);

    struct State;
    std::shared_ptr<State> state;
};

#endif
