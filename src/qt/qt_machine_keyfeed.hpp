/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The guest's keys from a source that reads the keyboard on a
 *          thread of its own, away from the window's: which keys are the
 *          window's commands, the repeats of a held key, and the guest's
 *          keyboard they go to. The macOS and X11 key threads use it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_KEYFEED_HPP
#define QT_MACHINE_KEYFEED_HPP

#include <QKeySequence>
#include <QList>

#include <cstdint>
#include <functional>
#include <mutex>
#include <set>

#include "qt_host_system.hpp"
#include "qt_machine_keys.hpp"

/* The scan codes of the keys that type a Qt key on this keyboard */
using KeyCodes = std::function<QList<uint16_t>(Qt::Key key)>;

/* The window's commands as scan codes: a key that, with the modifiers held,
   gives one of them */
class KeyCommands {
public:
    KeyCommands() = default;
    /* A character key is found with codes, or where a US keyboard has it */
    KeyCommands(const QList<QKeySequence> &commands, const KeyCodes &codes, Host::System system = Host::thisSystem);

    bool gives(Qt::KeyboardModifiers modifiers, uint16_t code) const;

    /* The keys every layout has in one place, such as F1 and Home; none for
       a character key */
    static QList<uint16_t> fixedCodes(Qt::Key key);
    /* The modifiers Qt names for the modifier keys held */
    static Qt::KeyboardModifiers modifiers(const std::set<uint16_t> &held, Host::System system = Host::thisSystem);

private:
    struct Entry {
        Qt::KeyboardModifiers modifiers;
        uint16_t              code;
    };

    QList<Entry> entries;
};

/* The repeats of a held key, for a source that gives none: the last key
   pressed repeats after a delay, as the system's own repeat does */
class KeyRepeat {
public:
    void setRate(int delayMs, int intervalMs);
    void pressed(uint16_t code, int64_t now);
    void released(uint16_t code);
    void stop();
    /* Milliseconds until the next repeat, or -1 for none */
    int64_t wait(int64_t now) const;
    /* The key to press again now, or 0 */
    uint16_t take(int64_t now);

    /* Modifiers, the lock keys and Pause never repeat */
    static bool repeats(uint16_t code);

private:
    uint16_t key      = 0;
    int64_t  next     = 0;
    int      delay    = 500;
    int      interval = 33;
};

/* The guest's keys from a keyboard source's thread. The window's commands
   stay away from the guest, press and release; the rest go as a real
   keyboard sends them. Only setCommands may come from another thread. */
class KeyFeed {
public:
    KeyFeed(KeyboardPort &port, std::function<KeyRules()> rules, Host::System system = Host::thisSystem);

    void setCommands(KeyCommands commands);
    void setRepeat(int delayMs, int intervalMs) { repeat.setRate(delayMs, intervalMs); }

    /* A key went down or up; guest says whether the guest has the keyboard */
    void key(bool down, uint16_t code, bool guest, int64_t now);
    /* Sends a repeat that is due; the milliseconds until the next, or -1 */
    int64_t tick(bool guest, int64_t now);

private:
    void send(bool down, uint16_t code);

    KeyboardPort             &port;
    std::function<KeyRules()> rules;
    Host::System              system;
    KeyRepeat                 repeat;
    std::mutex                commandsLock;
    KeyCommands               commands;
    std::set<uint16_t>        held;
    /* The keys pressed in the guest, the only ones it gets releases of */
    std::set<uint16_t> sent;
    /* The source repeats held keys itself, so the own repeat stays off */
    bool sourceRepeats = false;
};

#endif
