/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          How a host key reaches the guest's keyboard: the keys a real
 *          keyboard sends differently from the rest, and the keys that type
 *          a text. The machine window's input uses it; it knows nothing of
 *          the emulator, so the tests drive it on their own.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_KEYS_HPP
#define QT_MACHINE_KEYS_HPP

#include <QList>
#include <QString>

#include <cstdint>

/* The guest's keyboard as the keys reach it. Scan codes are the AT set 1
   ones the emulator takes, 0x100 added for those after E0. */
class KeyboardPort {
public:
    virtual ~KeyboardPort() = default;

    /* A key went down or up */
    virtual void input(bool down, uint16_t code) = 0;
    /* A byte as the keyboard sends it, for keys whose make code is a break
       code */
    virtual void send(uint8_t byte) = 0;
    /* Whether a key is held down in the guest */
    virtual bool held(uint16_t code) const = 0;
};

/* What changes how keys are sent */
struct KeyRules {
    /* The machine's own keyboard takes scan codes unchanged, as the PC-98's */
    bool passThrough = false;
    /* Right Ctrl acts as left Alt */
    bool rightCtrlIsLeftAlt = false;
    /* Keys whose make code is a break code may be sent */
    bool breakCodesAllowed = true;
};

/* Sends a host key to the guest's keyboard with the special cases a real
   keyboard has: Print Screen and Pause send several codes, Alt with Print
   Screen is SysRq, Ctrl with Pause is Break, and a few keys send a break
   code as their make code. */
void sendKey(KeyboardPort &port, bool down, uint32_t code, const KeyRules &rules);

/* One key of a text typed into the guest */
struct TypedKey {
    uint16_t code  = 0;
    bool     shift = false;

    bool operator==(const TypedKey &other) const { return code == other.code && shift == other.shift; }
};

/* The keys that type a text on a US keyboard, in order. Characters such a
   keyboard has no key for are left out. */
QList<TypedKey> keysForText(const QString &text);

#endif
