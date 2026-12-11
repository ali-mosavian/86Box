/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          When a window's frames reach the screen; see
 *          qt_quick_screenpresents.hpp. The system's hook is in
 *          qt_quick_screenpresents_macos.mm on macOS.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_screenpresents.hpp"

#include <QQuickWindow>

#include <mutex>

/* What the drawing frames share; it outlives the object, as the system may
   tell after the window is gone */
struct ScreenPresents::State {
    std::mutex lock;
    /* Told when it caught up; nullptr once gone */
    ScreenPresents *owner = nullptr;
    Watcher         watcher;
    /* The last frame drawn, and whether it is done */
    quint64 last     = 0;
    bool    lastDone = true;

    void done(quint64 frame)
    {
        std::lock_guard<std::mutex> locked(lock);
        if ((frame != last) || lastDone)
            return;
        lastDone = true;
        if (owner)
            QMetaObject::invokeMethod(owner, &ScreenPresents::caughtUp, Qt::QueuedConnection);
    }
};

ScreenPresents::ScreenPresents(QQuickWindow *window)
    : QObject(window)
    , state(std::make_shared<State>())
{
    state->owner = this;
}

ScreenPresents::~ScreenPresents()
{
    std::lock_guard<std::mutex> locked(state->lock);
    state->owner = nullptr;
}

ScreenPresents *
ScreenPresents::of(QQuickWindow *window)
{
    if (auto *made = window->findChild<ScreenPresents *>(QString(), Qt::FindDirectChildrenOnly))
        return made;
    auto *presents = new ScreenPresents(window);
    feedFromSystem(window, presents);
    return presents;
}

bool
ScreenPresents::behind() const
{
    std::lock_guard<std::mutex> locked(state->lock);
    return !state->lastDone;
}

void
ScreenPresents::setWatcher(Watcher watcher)
{
    std::lock_guard<std::mutex> locked(state->lock);
    state->watcher = std::move(watcher);
}

ScreenPresents::Shown
ScreenPresents::drawing()
{
    quint64 frame = 0;
    Watcher watcher;
    {
        std::lock_guard<std::mutex> locked(state->lock);
        frame           = ++state->last;
        state->lastDone = false;
        watcher         = state->watcher;
    }
    /* Outside the lock: the watcher has its own */
    Shown watched = watcher ? watcher() : Shown();
    return [shared = state, frame, watched](qint64 at) {
        if (watched)
            watched(at);
        shared->done(frame);
    };
}

#ifndef Q_OS_MACOS
void
ScreenPresents::feedFromSystem(QQuickWindow *, ScreenPresents *)
{
    /* Only macOS says when a frame reached the screen */
}
#endif
