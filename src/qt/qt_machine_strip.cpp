/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineStrip, the device strip of the Qt Quick machine window:
 *          each status bar hook has the devices read again what it
 *          changed, on the GUI thread.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_strip.hpp"

#include "qt_machine_devices.hpp"
#include "qt_machine_sound.hpp"
#include "qt_quick_machine.hpp"

#include <QMetaObject>

MachineStrip::MachineStrip(Machine *machine)
    : model(new MachineDevices(machine))
{
    if (auto *sound = qobject_cast<MachineSound *>(model->sound()))
        sound->follow(machine);
    /* Fast forward plays no sound */
    MachineDevices *devices = model;
    QObject::connect(machine, &Machine::runStateChanged, devices, [devices, machine] { devices->setSilenced(machine->fastForward()); });
    /* An install disc in, with nothing else to start from */
    QObject::connect(devices, &Devices::restartWanted, machine, &Machine::restart);
    devices->setSilenced(machine->fastForward());
}

QObject *
MachineStrip::devices() const
{
    return model;
}

void
MachineStrip::later(std::function<void(MachineDevices *)> work)
{
    MachineDevices *devices = model;
    QMetaObject::invokeMethod(devices, [devices, work] { work(devices); }, Qt::QueuedConnection);
}

void
MachineStrip::devicesChanged()
{
    later([](MachineDevices *devices) { devices->refresh(); });
}

void
MachineStrip::tipChanged(int)
{
    later([](MachineDevices *devices) { devices->refresh(); });
}

void
MachineStrip::textChanged(const QString &text)
{
    later([text](MachineDevices *devices) { devices->showStatusText(text); });
}

void
MachineStrip::indicatorsChanged()
{
    later([](MachineDevices *devices) { devices->readLights(); });
}

/* The drive's used-lately list already has the image it had */
void
MachineStrip::mediaChanged(int, const QString &)
{
    later([](MachineDevices *devices) { devices->refresh(); });
}
