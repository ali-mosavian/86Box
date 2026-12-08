/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WindowFrame and NativeFrame (qt_quick_windowframe.hpp): which
 *          frame a window gets, made once per window, and what its title
 *          bar does, for every system.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowframe.hpp"

#include <QCursor>
#include <QGuiApplication>
#include <QMouseEvent>

#include <optional>

namespace {

std::function<int()> &
settingReader()
{
    static std::function<int()> read;
    return read;
}

std::optional<Host::System> &
pretendedSystem()
{
    static std::optional<Host::System> system;
    return system;
}

std::optional<FramePolicy::Desktop> &
pretendedDesktop()
{
    static std::optional<FramePolicy::Desktop> desktop;
    return desktop;
}

/* The system's piece that merges, or none where it cannot: macOS's needs
   AppKit's windows, Windows' its own; elsewhere any window can go without
   a frame */
NativeFrame *
mergedFrame(QWindow *window, bool tall, Host::System system, const FramePolicy::Desktop &desktop)
{
    Q_UNUSED(tall)
    switch (system) {
        case Host::System::MacOS:
#ifdef Q_OS_MACOS
            return makeMacFrame(window, tall);
#else
            return nullptr;
#endif
        case Host::System::Windows:
#ifdef Q_OS_WINDOWS
            return makeWindowsFrame(window);
#else
            return nullptr;
#endif
        case Host::System::Other:
            break;
    }
    return makeFramelessFrame(window, desktop);
}

}

NativeFrame::NativeFrame(QWindow *window)
    : QObject(window)
    , window(window)
{
}

void
NativeFrame::readSettingWith(std::function<int()> read)
{
    settingReader() = std::move(read);
}

void
NativeFrame::pretend(const Host::System *system, const FramePolicy::Desktop *desktop)
{
    pretendedSystem()  = system ? std::optional<Host::System>(*system) : std::nullopt;
    pretendedDesktop() = desktop ? std::optional<FramePolicy::Desktop>(*desktop) : std::nullopt;
}

NativeFrame *
NativeFrame::of(QWindow *window, bool tall)
{
    if (auto *made = window->findChild<NativeFrame *>(QString(), Qt::FindDirectChildrenOnly))
        return made;

    const FramePolicy::Choice  choice  = FramePolicy::choice(settingReader() ? settingReader()() : 0);
    const Host::System         system  = pretendedSystem().value_or(Host::thisSystem);
    const FramePolicy::Desktop desktop = pretendedDesktop().value_or(FramePolicy::thisDesktop());
    /* A merged frame where the policy wants one and the system's piece
       starts; the system's otherwise */
    if (FramePolicy::merged(choice, system, desktop, true)) {
        if (NativeFrame *merged = mergedFrame(window, tall, system, desktop))
            return merged;
    }
    return new NativeFrame(window);
}

bool
NativeFrame::canMaximize(const QWindow *window)
{
    return window->maximumSize() == QSize(unlimited, unlimited);
}

void
NativeFrame::toggleMaximized(QWindow *window)
{
    if (window->windowStates() & Qt::WindowMaximized)
        window->showNormal();
    else if (canMaximize(window))
        window->showMaximized();
}

bool
NativeFrame::startMove()
{
    return window->startSystemMove();
}

WindowFrame::WindowFrame(QObject *parent)
    : QObject(parent)
{
}

void
WindowFrame::setWindow(QWindow *window)
{
    if (window == target)
        return;
    if (target)
        disconnect(target, nullptr, this, nullptr);
    target = window;
    if (target) {
        connect(target, &QWindow::maximumWidthChanged, this, &WindowFrame::canMaximizeChanged);
        connect(target, &QWindow::maximumHeightChanged, this, &WindowFrame::canMaximizeChanged);
    }
    attach();
    emit windowChanged();
    emit canMaximizeChanged();
}

void
WindowFrame::setTall(bool tall)
{
    if (tall == isTall)
        return;
    isTall = tall;
    emit tallChanged();
}

void
WindowFrame::componentComplete()
{
    complete = true;
    attach();
}

/* Once its properties are all set: the first bar's tallness shapes the
   frame */
void
WindowFrame::attach()
{
    if (!complete)
        return;
    if (native)
        disconnect(native, nullptr, this, nullptr);
    native = target ? NativeFrame::of(target, isTall) : nullptr;
    if (native)
        connect(native, &NativeFrame::changed, this, &WindowFrame::changed);
    emit changed();
}

bool
WindowFrame::startMove()
{
    if (!native || !native->merged() || !native->startMove())
        return false;
    /* The system moves the window with the mouse now and may never say
       when its button comes up, as macOS and X11 don't: the bar lets go of
       the mouse at once, after the event that started the move */
    const QPointF global = QCursor::pos();
    QCoreApplication::postEvent(target, new QMouseEvent(QEvent::MouseButtonRelease, target->mapFromGlobal(global), global, Qt::LeftButton, Qt::NoButton, QGuiApplication::keyboardModifiers()));
    return true;
}

void
WindowFrame::doubleClicked()
{
    if (native && native->merged())
        native->doubleClicked();
}

void
WindowFrame::openSystemMenu(const QPointF &global)
{
    if (native && native->merged())
        native->openSystemMenu(global.toPoint());
}

void
WindowFrame::press(const QString &button)
{
    if (!target)
        return;
    if (button == QLatin1String("minimize"))
        target->showMinimized();
    else if (button == QLatin1String("maximize"))
        NativeFrame::toggleMaximized(target);
    else if (button == QLatin1String("close"))
        target->close();
}

void
WindowFrame::place(const QString &button, const QRectF &inWindow)
{
    if (native)
        native->place(button, inWindow);
}
