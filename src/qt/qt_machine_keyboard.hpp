/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorKeyboard, the running machine's keyboard for the Qt
 *          Quick window: its settings, the key combinations it sends and
 *          the text it types, over the emulator's keyboard.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_KEYBOARD_HPP
#define QT_MACHINE_KEYBOARD_HPP

#include <QList>
#include <QTimer>

#include "qt_machine_keys.hpp"
#include "qt_quick_machinekeyboard.hpp"

class EmulatorKeyboard final : public MachineKeyboard {
    Q_OBJECT

public:
    explicit EmulatorKeyboard(QObject *parent = nullptr);

    bool needsCapture() const override;
    void setNeedsCapture(bool need) override;
    bool rightCtrlIsLeftAlt() const override;
    void setRightCtrlIsLeftAlt(bool on) override;
    void send(const QString &name) override;
    void typeClipboard() override;

private:
    void sendCombination(const QList<uint16_t> &codes);
    void typeNext();

    QList<TypedKey> typing;
    QTimer          typist;
};

#endif
