/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorKeyboard: the keyboard settings, kept in the emulator's
 *          configuration, the combinations sent through the same special
 *          cases as typed keys, and the clipboard typed key by key.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_keyboard.hpp"

#include <QClipboard>
#include <QGuiApplication>

#include "qt_machine_input.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/keyboard.h>
#include <86box/plat.h>
}

namespace {

/* Keys typed into the guest go this far apart, so its keyboard buffer
   keeps up */
constexpr int typingGap = 20;

/* A combination's keys stay down this long */
constexpr int combinationHold = 50;

}

EmulatorKeyboard::EmulatorKeyboard(QObject *parent)
    : MachineKeyboard(parent)
{
    typist.setInterval(typingGap);
    connect(&typist, &QTimer::timeout, this, &EmulatorKeyboard::typeNext);
}

bool
EmulatorKeyboard::needsCapture() const
{
    return kbd_req_capture;
}

void
EmulatorKeyboard::setNeedsCapture(bool need)
{
    kbd_req_capture = need;
    config_save();
    emit optionsChanged();
}

bool
EmulatorKeyboard::rightCtrlIsLeftAlt() const
{
    return rctrl_is_lalt;
}

void
EmulatorKeyboard::setRightCtrlIsLeftAlt(bool on)
{
    rctrl_is_lalt = on;
    config_save();
    emit optionsChanged();
}

void
EmulatorKeyboard::sendCombination(const QList<uint16_t> &codes)
{
    /* Down in order, up the other way a moment later, through the same
       special cases as the keys typed */
    EmulatorKeyPort keyboard;
    const KeyRules  rules = EmulatorKeyPort::rules();
    for (uint16_t code : codes)
        sendKey(keyboard, true, code, rules);
    QTimer::singleShot(combinationHold, this, [codes, rules] {
        EmulatorKeyPort keyboard;
        for (auto code = codes.crbegin(); code != codes.crend(); ++code)
            sendKey(keyboard, false, *code, rules);
    });
}

void
EmulatorKeyboard::send(const QString &combination)
{
    if (combination == QLatin1String("ctrl_alt_del"))
        pc_send_cad();
    else if (combination == QLatin1String("ctrl_alt_esc"))
        pc_send_cae();
    else if (combination == QLatin1String("alt_tab"))
        sendCombination({ 0x38, 0x0f });
    else if (combination == QLatin1String("alt_f4"))
        sendCombination({ 0x38, 0x3e });
    else if (combination == QLatin1String("alt_enter"))
        sendCombination({ 0x38, 0x1c });
    else if (combination == QLatin1String("print_screen"))
        sendCombination({ 0x137 });
}

void
EmulatorKeyboard::typeClipboard()
{
    typing += keysForText(QGuiApplication::clipboard()->text());
    if (!typing.isEmpty() && !typist.isActive())
        typist.start();
}

void
EmulatorKeyboard::typeNext()
{
    if (typing.isEmpty()) {
        typist.stop();
        return;
    }
    const TypedKey     key   = typing.takeFirst();
    constexpr uint16_t shift = 0x2a;
    EmulatorKeyPort    keyboard;
    if (key.shift)
        keyboard.input(true, shift);
    keyboard.input(true, key.code);
    keyboard.input(false, key.code);
    if (key.shift)
        keyboard.input(false, shift);
}
