/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The guest's keys from a keyboard source's own thread; see
 *          qt_machine_keyfeed.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_keyfeed.hpp"

#include <QString>

#include <utility>

namespace {

constexpr uint16_t keypadDigits[] = { 0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49 };

struct FixedKey {
    Qt::Key  key;
    uint16_t code;
};

constexpr FixedKey fixedKeys[] = {
    { Qt::Key_Escape,     0x01  },
    { Qt::Key_Tab,        0x0f  },
    { Qt::Key_Backtab,    0x0f  },
    { Qt::Key_Backspace,  0x0e  },
    { Qt::Key_Return,     0x1c  },
    { Qt::Key_Enter,      0x11c },
    { Qt::Key_Space,      0x39  },
    { Qt::Key_Insert,     0x152 },
    { Qt::Key_Delete,     0x153 },
    { Qt::Key_Pause,      0x145 },
    { Qt::Key_Print,      0x137 },
    { Qt::Key_Home,       0x147 },
    { Qt::Key_End,        0x14f },
    { Qt::Key_Left,       0x14b },
    { Qt::Key_Up,         0x148 },
    { Qt::Key_Right,      0x14d },
    { Qt::Key_Down,       0x150 },
    { Qt::Key_PageUp,     0x149 },
    { Qt::Key_PageDown,   0x151 },
    { Qt::Key_CapsLock,   0x3a  },
    { Qt::Key_NumLock,    0x45  },
    { Qt::Key_ScrollLock, 0x46  },
    { Qt::Key_Menu,       0x15d },
    { Qt::Key_F11,        0x57  },
    { Qt::Key_F12,        0x58  },
};

constexpr Qt::KeyboardModifiers commandModifiers = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;

}

KeyCommands::KeyCommands(const QList<QKeySequence> &commands, const KeyCodes &codes, Host::System system)
{
    (void) system;
    for (const QKeySequence &keys : commands) {
        if (keys.count() != 1)
            continue;
        const QKeyCombination combination = keys[0];
        const Qt::Key         key         = combination.key();
        QList<uint16_t>       found       = fixedCodes(key);
        if (found.isEmpty() && codes)
            found = codes(key);
        if (found.isEmpty() && (key >= 0x20) && (key < 0x7f)) {
            for (const TypedKey &typed : keysForText(QString(QChar(char16_t(key)))))
                found.append(typed.code);
        }
        /* The keypad's digits give them too */
        if ((key >= Qt::Key_0) && (key <= Qt::Key_9))
            found.append(keypadDigits[key - Qt::Key_0]);
        for (const uint16_t code : std::as_const(found))
            entries.append({ combination.keyboardModifiers() & commandModifiers, code });
    }
}

bool
KeyCommands::gives(Qt::KeyboardModifiers modifiers, uint16_t code) const
{
    for (const Entry &entry : entries) {
        if ((entry.code == code) && (entry.modifiers == (modifiers & commandModifiers)))
            return true;
    }
    return false;
}

QList<uint16_t>
KeyCommands::fixedCodes(Qt::Key key)
{
    if ((key >= Qt::Key_F1) && (key <= Qt::Key_F10))
        return { uint16_t(0x3b + (key - Qt::Key_F1)) };
    for (const FixedKey &fixed : fixedKeys) {
        if (fixed.key == key)
            return { fixed.code };
    }
    return {};
}

Qt::KeyboardModifiers
KeyCommands::modifiers(const std::set<uint16_t> &held, Host::System system)
{
    /* Qt's Ctrl is the Command key on macOS, and Meta the Control key */
    const bool                  mac      = system == Host::System::MacOS;
    const Qt::KeyboardModifiers ctrl     = mac ? Qt::MetaModifier : Qt::ControlModifier;
    const Qt::KeyboardModifiers windows  = mac ? Qt::ControlModifier : Qt::MetaModifier;
    Qt::KeyboardModifiers       modifier = Qt::NoModifier;
    for (const uint16_t code : held) {
        switch (code) {
            case 0x2a:
            case 0x36:
                modifier |= Qt::ShiftModifier;
                break;
            case 0x1d:
            case 0x11d:
                modifier |= ctrl;
                break;
            case 0x38:
            case 0x138:
                modifier |= Qt::AltModifier;
                break;
            case 0x15b:
            case 0x15c:
                modifier |= windows;
                break;
            default:
                break;
        }
    }
    return modifier;
}

void
KeyRepeat::setRate(int delayMs, int intervalMs)
{
    delay    = qMax(delayMs, 1);
    interval = qMax(intervalMs, 1);
}

void
KeyRepeat::pressed(uint16_t code, int64_t now)
{
    /* A modifier pressed while a key repeats leaves it repeating */
    if (!repeats(code))
        return;
    key  = code;
    next = now + delay;
}

void
KeyRepeat::released(uint16_t code)
{
    if (code == key)
        key = 0;
}

void
KeyRepeat::stop()
{
    key = 0;
}

int64_t
KeyRepeat::wait(int64_t now) const
{
    return key ? qMax<int64_t>(next - now, 0) : -1;
}

uint16_t
KeyRepeat::take(int64_t now)
{
    if (!key || (now < next))
        return 0;
    next += interval;
    /* A thread held up starts over instead of sending the missed repeats */
    if (next <= now)
        next = now + interval;
    return key;
}

bool
KeyRepeat::repeats(uint16_t code)
{
    switch (code) {
        case 0x1d:
        case 0x11d:
        case 0x2a:
        case 0x36:
        case 0x38:
        case 0x138:
        case 0x15b:
        case 0x15c:
        case 0x3a:
        case 0x45:
        case 0x46:
        case 0x145:
            return false;
        default:
            return true;
    }
}

KeyFeed::KeyFeed(KeyboardPort &port, std::function<KeyRules()> rules, Host::System system)
    : port(port)
    , rules(std::move(rules))
    , system(system)
{
}

void
KeyFeed::setCommands(KeyCommands commands)
{
    std::lock_guard<std::mutex> guard(commandsLock);
    this->commands = std::move(commands);
}

void
KeyFeed::key(bool down, uint16_t code, bool guest, int64_t now)
{
    if (!code)
        return;

    if (!down) {
        held.erase(code);
        repeat.released(code);
        /* Even without the keyboard, so no key stays down in the guest */
        if (sent.erase(code))
            send(false, code);
        return;
    }

    if (!held.insert(code).second) {
        /* Pressed again while held: the source repeats keys itself */
        sourceRepeats = true;
        repeat.stop();
        if (guest && sent.count(code))
            send(true, code);
        return;
    }
    if (!guest)
        return;

    std::set<uint16_t> others = held;
    others.erase(code);
    bool command;
    {
        std::lock_guard<std::mutex> guard(commandsLock);
        command = commands.gives(KeyCommands::modifiers(others, system), code);
    }
    if (command)
        return;
    sent.insert(code);
    send(true, code);
    if (!sourceRepeats)
        repeat.pressed(code, now);
}

int64_t
KeyFeed::tick(bool guest, int64_t now)
{
    if (!guest) {
        repeat.stop();
        return -1;
    }
    if (const uint16_t code = repeat.take(now))
        send(true, code);
    return repeat.wait(now);
}

void
KeyFeed::send(bool down, uint16_t code)
{
    sendKey(port, down, code, rules());
}
