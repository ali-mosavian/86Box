/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the Library shows for a machine's process, from what the
 *          VM manager makes of it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_LIBRARYSTATE_HPP
#define QT_VMMANAGER_LIBRARYSTATE_HPP

#include "qt_quick_library.hpp"
#include "qt_vmmanager_runstate.hpp"

/* Off, running or paused; changing its hardware while only its Hardware
   page is open, which is neither; waiting while its window has a dialog
   open, paused or not */
inline Library::MachineState
libraryState(const VMManagerRunState &run)
{
    using Status = VMManagerRunState::ProcessStatus;
    if (run.changingHardware())
        return Library::ChangingHardware;
    switch (run.status()) {
        case Status::Running:
            return Library::Running;
        case Status::Paused:
            return Library::Paused;
        case Status::RunningWaiting:
        case Status::PausedWaiting:
            return Library::Waiting;
        default:
            return Library::Off;
    }
}

#endif
