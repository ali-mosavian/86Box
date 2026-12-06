/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppPages: opens the pages a machine's window asks for.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_app_pages.hpp"

#include "qt_quick_machine.hpp"

void
AppPages::follow(Machine *machine) const
{
    QObject::connect(machine, &Machine::preferencesRequested, machine, preferences);
    QObject::connect(machine, &Machine::aboutRequested, machine, [about = about] { about(false); });
    QObject::connect(machine, &Machine::updatesRequested, machine, [about = about] { about(true); });
    QObject::connect(machine, &Machine::memoryViewerRequested, machine, memoryViewer);
    QObject::connect(machine, &Machine::slotListRequested, machine, slotList);
}
