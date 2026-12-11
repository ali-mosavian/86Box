/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorInput: the user's keys and pointer for the emulated
 *          keyboard, mouse and tablet.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_input.hpp"

#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQuickWindow>

#include "qt_machine_appsettings.hpp"
#include "qt_machine_frames.hpp"
#include "qt_quick_guestscreen.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/keyboard.h>
#include <86box/machine.h>
#include <86box/mouse.h>
#include <86box/plat.h>
#include <86box/runctl.h>
}

namespace {

constexpr uint16_t leftAlt  = 0x38;
constexpr uint16_t rightAlt = 0x138;
}

std::mutex &
HostInput::keyLock()
{
    static std::mutex lock;
    return lock;
}

void
EmulatorKeyPort::input(bool down, uint16_t code)
{
    std::lock_guard<std::mutex> guard(HostInput::keyLock());
    keyboard_input(down, code);
}

void
EmulatorKeyPort::send(uint8_t byte)
{
    std::lock_guard<std::mutex> guard(HostInput::keyLock());
    keyboard_send(byte);
}

void
EmulatorKeyPort::allUp()
{
    std::lock_guard<std::mutex> guard(HostInput::keyLock());
    keyboard_all_up();
}

bool
EmulatorKeyPort::held(uint16_t code) const
{
    return keyboard_recv_ui(code);
}

KeyRules
EmulatorKeyPort::rules()
{
    KeyRules rules;
    rules.passThrough        = machine_has_bus(machine, MACHINE_PC98) > 0;
    rules.rightCtrlIsLeftAlt = rctrl_is_lalt;
    rules.breakCodesAllowed  = mouse_capture || !kbd_req_capture || (video_fullscreen && !fullscreen_ui_visible);
    return rules;
}

EmulatorInput::EmulatorInput(QObject *parent)
    : GuestInput(parent)
    , grab(PointerGrab::make())
    , host(HostInput::make({ [this] { return guestHasKeyboard(); }, &keyboard, &EmulatorKeyPort::rules }))
{
    reloadShortcuts();
    connect(qGuiApp, &QGuiApplication::focusObjectChanged, this, &EmulatorInput::updateFocus);
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &EmulatorInput::updateFocus);
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &EmulatorInput::updateFocus);
}

EmulatorInput::~EmulatorInput()
{
    /* Its key thread asks for the members before they go */
    host.reset();
    setCaptured(false);
}

void
EmulatorInput::reloadShortcuts()
{
    commandKeys.setTable(MachineShortcuts::machineWindowTable(acc_keys, NUM_ACCELS));
    host->setCommands(commandKeys.keys());
}

void
EmulatorInput::watch(QWindow *window)
{
    if (windows.contains(window))
        return;
    windows.append(window);
    window->installEventFilter(this);
    connect(window, &QWindow::activeChanged, this, &EmulatorInput::updateFocus);
    host->watch(window);
    updateFocus();
}

void
EmulatorInput::takeSystemKeys(QWindow *window, bool take)
{
    host->takeSystemKeys(window, take);
}

bool
EmulatorInput::guestHasKeyboard() const
{
    return screenFocused && keysToGuest();
}

void
EmulatorInput::updateFocus()
{
    /* One of the machine's screens has the keyboard, in the window in front */
    const QWindow *focused = QGuiApplication::focusWindow();
    const bool     on      = focused && focused->isActive() && windows.contains(const_cast<QWindow *>(focused))
        && qobject_cast<GuestScreen *>(QGuiApplication::focusObject());
    /* The keyboard's layout may have changed while away */
    if (on && !screenFocused && host)
        host->setCommands(commandKeys.keys());
    screenFocused = on;
}

bool
EmulatorInput::keysToGuest() const
{
    /* A paused machine takes no keys: they go to the window, where Space
       resumes it */
    return !blocked && (runctl_state() != RUN_PAUSED) && (!kbd_req_capture || mouse_capture);
}

bool
EmulatorInput::key(QKeyEvent *event)
{
    const bool down = event->type() == QEvent::KeyPress;

    /* Pause with both Alt keys held pauses the machine, as on the widget
       window */
    if (!down && (event->key() == Qt::Key_Pause) && keyboard.held(leftAlt) && keyboard.held(rightAlt))
        runctl_toggle_pause();

    /* A held key repeats its press, as a real keyboard does; its releases
       are Qt's own */
    if (!down && event->isAutoRepeat())
        return true;
    if (!keysToGuest())
        return false;
    /* The platform's own source sent the guest this key already */
    if (host->sendsKey(event))
        return true;

    const HostInput::Key key = host->key(event);
    if (!key.code)
        return true;
    const KeyRules rules = EmulatorKeyPort::rules();
    if (key.tap) {
        sendKey(keyboard, true, key.code, rules);
        sendKey(keyboard, false, key.code, rules);
    } else
        sendKey(keyboard, down, key.code, rules);
    return true;
}

bool
EmulatorInput::takesShortcut(QKeyEvent *event)
{
    /* The window's own keys, such as F10 for a menu, are the guest's while
       it has the keyboard */
    return keysToGuest() && commandKeys.command(event).isEmpty();
}

void
EmulatorInput::keyboardLost()
{
    EmulatorKeyPort::allUp();
}

bool
EmulatorInput::eventFilter(QObject *watched, QEvent *event)
{
    const QEvent::Type type = event->type();
    if (blocked || ((type != QEvent::KeyPress) && (type != QEvent::ShortcutOverride)))
        return GuestInput::eventFilter(watched, event);

    auto *press = static_cast<QKeyEvent *>(event);
    /* The keys that free the mouse, while it is held */
    QString command = (mouse_capture && commandKeys.gives(press, QStringLiteral("release_mouse")))
        ? QStringLiteral("release_mouse")
        : commandKeys.command(press);
    if (command.isEmpty())
        return GuestInput::eventFilter(watched, event);

    /* The command's keys never reach the guest or the window's shortcuts */
    event->accept();
    if ((type == QEvent::KeyPress) && !press->isAutoRepeat()) {
        if (command == QLatin1String("release_mouse")) {
            EmulatorKeyPort::allUp();
            setCaptured(false);
        } else
            emit commandTriggered(command);
    }
    return true;
}

/* The screen the pointer last met, in the captured window; the whole
   window before it met one there */
QRect
EmulatorInput::heldScreen() const
{
    if (!held)
        return {};
    if (lastScreen && (lastScreen->window() == held))
        return lastScreen->mapRectToScene(QRectF(0, 0, lastScreen->width(), lastScreen->height())).toAlignedRect();
    return QRect(QPoint(), held->size());
}

bool
EmulatorInput::captured() const
{
    return mouse_capture;
}

void
EmulatorInput::setCaptured(bool on)
{
    if (bool(mouse_capture) == on)
        return;

    if (on) {
        QWindow *window = lastScreen && lastScreen->window() ? static_cast<QWindow *>(lastScreen->window()) : windows.value(0).data();
        if (!window)
            return;
        mouse_capture = 1;
        held          = window;
        QGuiApplication::setOverrideCursor(Qt::BlankCursor);
        grab->capture(window, heldScreen());
    } else {
        mouse_capture = 0;
        grab->release();
        held = nullptr;
        while (QGuiApplication::overrideCursor())
            QGuiApplication::restoreOverrideCursor();
    }
    updateCursor();
    emit capturedChanged();
}

void
EmulatorInput::setBlocked(bool on)
{
    if (blocked == on)
        return;
    blocked = on;
    if (on) {
        wasCaptured = mouse_capture;
        setCaptured(false);
        EmulatorKeyPort::allUp();
    } else if (wasCaptured) {
        wasCaptured = false;
        setCaptured(true);
    }
}

void
EmulatorInput::updateCursor()
{
    if (!lastScreen)
        return;
    if (mouse_capture || !proximity || !tablet_type || !mouse_input_mode) {
        lastScreen->unsetCursor();
        return;
    }
    if (mouse_input_mode == 2) {
        lastScreen->setCursor(Qt::CrossCursor);
        return;
    }
    /* A touch screen shows where it is touched; a pen or puck shows only
       what the guest draws */
    const device_t *tablet = tablet_get_device(tablet_type);
    const bool      touch  = (tablet == &mouse_mtouch_device) || (tablet == &mouse_ibm7690_touch_device) || (tablet == &mouse_elo_device);
    lastScreen->setCursor((tablet && !touch) ? Qt::BlankCursor : Qt::ArrowCursor);
}

int
EmulatorInput::screenOf(const GuestPointer &event) const
{
    const auto *frames = qobject_cast<const MonitorFrames *>(event.source);
    return frames ? frames->monitor() : 0;
}

void
EmulatorInput::place(const GuestPointer &event)
{
    /* The tablet's position, in the picture */
    if ((screenOf(event) > 0) && (mouse_input_mode < 1))
        return;
    mouse_x_abs = qBound(0.0, event.position.x(), 1.0);
    mouse_y_abs = qBound(0.0, event.position.y(), 1.0);
    if ((screenOf(event) == 0) || !mouse_tablet_in_proximity)
        mouse_tablet_in_proximity = proximity;
}

void
EmulatorInput::buttons(const GuestPointer &event, bool down)
{
    if (!mouse_capture && (mouse_input_mode < 1))
        return;
    /* Another screen than the first takes buttons only as a tablet */
    if ((screenOf(event) > 0) && ((mouse_input_mode < 1) || !proximity))
        return;
    const int button = int(event.button);
    mouse_set_buttons_ex(down ? (mouse_get_buttons_ex() | button) : (mouse_get_buttons_ex() & ~button));
}

bool
EmulatorInput::pointer(const GuestPointer &event)
{
    if (event.item)
        lastScreen = event.item;

    switch (event.kind) {
        case GuestPointer::Enter:
            proximity                 = screenOf(event) + 1;
            mouse_tablet_in_proximity = proximity;
            updateCursor();
            return true;

        case GuestPointer::Leave:
            proximity                 = 0;
            mouse_tablet_in_proximity = 0;
            updateCursor();
            if (mouse_capture && held)
                grab->left(held, heldScreen());
            return true;

        case GuestPointer::Move:
            place(event);
            if (mouse_capture && held)
                return grab->moved(held, heldScreen(), event.windowPosition.toPoint());
            return mouse_input_mode >= 1;

        case GuestPointer::Press:
            if (event.button == Qt::LeftButton)
                leftDown = true;
            /* A button that frees the mouse is not the guest's */
            if (mouse_capture && (event.button & mouse_get_release_buttons()))
                return true;
            if (!grab->takesButtons())
                buttons(event, true);
            return true;

        case GuestPointer::Release:
            {
                const bool wasDown = leftDown;
                if (event.button == Qt::LeftButton)
                    leftDown = false;
                /* A click captures the mouse, for a mouse or for the keys */
                if (!dopause && (event.button == Qt::LeftButton) && !mouse_capture && wasDown && AppSettings::clickCaptures(mouse_capture_mode)
                    && (kbd_req_capture || (mouse_get_buttons() != 0)) && (mouse_input_mode == 0)) {
                    setCaptured(true);
                    return true;
                }
                if (mouse_capture && (event.button & mouse_get_release_buttons())) {
                    mouse_set_buttons_ex(mouse_get_buttons_ex() & ~int(event.button));
                    setCaptured(false);
                    return true;
                }
                if (!grab->takesButtons())
                    buttons(event, false);
                return true;
            }

        case GuestPointer::Wheel:
            {
                if (!mouse_capture && (mouse_input_mode < 1))
                    return false;
                /* What holds the mouse reads its wheel too */
                if (mouse_capture && grab->takesButtons())
                    return true;
                const QPoint turn = host->wheel(event.inverted ? -event.angleDelta : event.angleDelta);
                mouse_set_z(short(turn.y()));
                mouse_set_w(short(turn.x()));
                return true;
            }
    }
    return false;
}
