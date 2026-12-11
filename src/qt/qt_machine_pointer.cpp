/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The pointer grabs of the Qt Quick machine window, and which one
 *          a platform gets.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_pointer.hpp"

#include <QCursor>
#include <QGuiApplication>
#include <QWindow>

extern "C" {
#include <86box/mouse.h>
}

#ifdef WAYLAND
#    include "wl_mouse.hpp"
#endif
#ifdef EVDEV_INPUT
#    include "evdev_mouse.hpp"
#endif

#if defined Q_OS_WINDOWS
/* In qt_machine_wininput.cpp */
std::unique_ptr<PointerGrab> makeRawInputGrab();
#elif defined __APPLE__
/* In qt_machine_macinput.cpp */
std::unique_ptr<PointerGrab> makeCocoaGrab();
#elif defined __unix__ && !defined __HAIKU__
/* In qt_machine_xinput2.cpp */
std::unique_ptr<PointerGrab> makeXInput2Grab();
#endif

namespace {

/* The window's own pointer moves are the movement; each puts the pointer
   back in the screen's middle. Where nothing better is there. */
class WindowGrab : public PointerGrab {
public:
    /* Moves may come from elsewhere, so the window only keeps the pointer
       in its middle */
    explicit WindowGrab(bool countsMoves = true)
        : counting(countsMoves)
    {
    }

    void capture(QWindow *window, const QRect &screen) override
    {
        window->setMouseGrabEnabled(true);
        held = window;
        centre(window, screen);
    }

    void release() override
    {
        if (held)
            held->setMouseGrabEnabled(false);
        held = nullptr;
    }

    bool moved(QWindow *window, const QRect &screen, const QPoint &at) override
    {
        /* Putting the pointer back moves it to the middle, which counts
           for nothing */
        const QPoint step = at - screen.center();
        if (step.isNull())
            return true;
        if (counting)
            mouse_scale(step.x(), step.y());
        centre(window, screen);
        return true;
    }

    void left(QWindow *window, const QRect &screen) override { centre(window, screen); }

private:
    static void centre(QWindow *window, const QRect &screen) { QCursor::setPos(window->screen(), window->mapToGlobal(screen.center())); }

    bool     counting;
    QWindow *held = nullptr;
};

#ifdef WAYLAND
/* The compositor locks the pointer and gives its relative movement */
class WaylandGrab final : public PointerGrab {
public:
    WaylandGrab() { wl_init(); }

    /* The desktop's shortcuts follow the app's system keys instead */
    void capture(QWindow *window, const QRect &) override { wl_pointer_capture(window); }
    void release() override { wl_mouse_uncapture(); }
    bool moved(QWindow *, const QRect &, const QPoint &) override { return true; }
    void left(QWindow *, const QRect &) override { }
};
#endif

#ifdef EVDEV_INPUT
/* The mice's own devices give the movement */
class EvdevGrab final : public WindowGrab {
public:
    EvdevGrab()
        : WindowGrab(false)
    {
        evdev_init();
    }
};
#endif

}

std::unique_ptr<PointerGrab>
PointerGrab::make()
{
#if defined Q_OS_WINDOWS
    return makeRawInputGrab();
#elif defined __APPLE__
    return makeCocoaGrab();
#else
    QString way = qEnvironmentVariable("EMU86BOX_MOUSE").toLower();
    if (way.isEmpty() || (way == QLatin1String("auto"))) {
        const QString platform = QGuiApplication::platformName();
        if (platform.contains(QLatin1String("wayland")))
            way = QStringLiteral("wayland");
        else if (platform == QLatin1String("eglfs"))
            way = QStringLiteral("evdev");
        else if (platform == QLatin1String("xcb"))
            way = QStringLiteral("xinput2");
    }

#    ifdef WAYLAND
    if (way == QLatin1String("wayland"))
        return std::make_unique<WaylandGrab>();
#    endif
#    ifdef EVDEV_INPUT
    if (way == QLatin1String("evdev"))
        return std::make_unique<EvdevGrab>();
#    endif
#    if defined __unix__ && !defined __HAIKU__
    if (way == QLatin1String("xinput2"))
        return makeXInput2Grab();
#    endif
    return std::make_unique<WindowGrab>();
#endif
}
