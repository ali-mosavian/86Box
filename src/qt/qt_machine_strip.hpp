/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineStrip, the device strip of the Qt Quick machine window:
 *          the devices the window shows, and the emulator's status bar
 *          hooks, which come on any thread and reach the devices on the
 *          GUI thread. qt_main gives it to the window's host.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_STRIP_HPP
#define QT_MACHINE_STRIP_HPP

#include "qt_machine_host.hpp"

#include <functional>

class Machine;
class MachineDevices;
class QObject;

class MachineStrip final : public StripSink {
public:
    /* The devices go with the machine; the window's mute and volume and
       the sound panel's stay the same */
    explicit MachineStrip(Machine *machine);

    /* For the window's Machine.devices */
    QObject *devices() const;

    void devicesChanged() override;
    void tipChanged(int tag) override;
    void textChanged(const QString &text) override;
    void indicatorsChanged() override;
    void mediaChanged(int tag, const QString &before) override;

private:
    /* Runs it on the GUI thread, after the hook returns */
    void later(std::function<void(MachineDevices *)> work);

    MachineDevices *const model;
};

#endif
