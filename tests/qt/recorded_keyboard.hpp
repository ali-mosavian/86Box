/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A stand-in for the guest's keyboard in the key tests: it writes
 *          down what reaches it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef RECORDED_KEYBOARD_HPP
#define RECORDED_KEYBOARD_HPP

#include <QSet>
#include <QStringList>

#include "qt_machine_keys.hpp"

/* Writes down what reaches the keyboard, as "down 1d", "up 137" or
   "byte e0" */
class RecordedKeyboard final : public KeyboardPort {
public:
    void input(bool down, uint16_t code) override
    {
        sent << QStringLiteral("%1 %2").arg(down ? QStringLiteral("down") : QStringLiteral("up")).arg(code, 0, 16);
    }
    void send(uint8_t byte) override { sent << QStringLiteral("byte %1").arg(byte, 0, 16); }
    bool held(uint16_t code) const override { return holding.contains(code); }

    QStringList    sent;
    QSet<uint16_t> holding;
};

#endif
