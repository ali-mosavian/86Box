/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorInput, the user's keys and pointer turned into the
 *          emulated keyboard, mouse and tablet for the Qt Quick machine
 *          window, with the mouse capture and the app's command keys.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_INPUT_HPP
#define QT_MACHINE_INPUT_HPP

#include <QPointer>
#include <QQuickItem>
#include <QWindow>

#include <atomic>
#include <memory>

#include "qt_machine_hostinput.hpp"
#include "qt_machine_keys.hpp"
#include "qt_machine_pointer.hpp"
#include "qt_machine_shortcuts.hpp"
#include "qt_quick_guestinput.hpp"

/* The emulator's keyboard */
class EmulatorKeyPort final : public KeyboardPort {
public:
    void input(bool down, uint16_t code) override;
    void send(uint8_t byte) override;
    bool held(uint16_t code) const override;

    /* The rules the emulator's settings give now */
    static KeyRules rules();
    /* Lets go of every key the guest holds */
    static void allUp();
};

class EmulatorInput final : public GuestInput {
    Q_OBJECT

public:
    explicit EmulatorInput(QObject *parent = nullptr);
    ~EmulatorInput() override;

    bool key(QKeyEvent *event) override;
    bool takesShortcut(QKeyEvent *event) override;
    bool pointer(const GuestPointer &event) override;
    void keyboardLost() override;

    /* The machine's windows, whose key presses may be the app's commands;
       the first is where the mouse is captured by default */
    void watch(QWindow *window);
    /* Keys such as Alt+Tab go to the machine's window, or to this computer */
    void takeSystemKeys(QWindow *window, bool take);

    bool captured() const;
    /* Captures or frees the mouse, as plat_mouse_capture() asks */
    void setCaptured(bool captured);
    /* While one of the window's dialogs is open the guest gets no keys and
       the mouse is free; it is captured again after */
    void setBlocked(bool blocked);

    /* The command keys, from the emulator's table */
    const MachineShortcuts &shortcuts() const { return commandKeys; }
    void                    reloadShortcuts();

    /* Shows the pointer as the tablet mode asks over the last screen */
    void updateCursor();

signals:
    void capturedChanged();
    /* One of the app's commands by its keys, such as "pause" */
    void commandTriggered(const QString &name);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    /* Whether the keys go to the guest now */
    bool keysToGuest() const;
    /* And one of its screens has the keyboard, in the window in front; any
       thread may ask */
    bool guestHasKeyboard() const;
    /* Notes whether one of its screens has the keyboard, in the window in
       front, for the threads that ask */
    void updateFocus();
    void buttons(const GuestPointer &event, bool down);
    void place(const GuestPointer &event);
    int  screenOf(const GuestPointer &event) const;
    /* Where the captured pointer stays, in its window */
    QRect heldScreen() const;

    EmulatorKeyPort              keyboard;
    MachineShortcuts             commandKeys;
    std::unique_ptr<PointerGrab> grab;
    std::unique_ptr<HostInput>   host;
    QList<QPointer<QWindow>>     windows;
    QPointer<QWindow>            held;
    QPointer<QQuickItem>         lastScreen;
    std::atomic<bool>            blocked { false };
    std::atomic<bool>            screenFocused { false };
    bool                         wasCaptured = false;
    bool                         leftDown    = false;
    int                          proximity   = 0;
};

#endif
