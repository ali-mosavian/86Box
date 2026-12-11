/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What a machine's process is doing, as the VM manager sees it:
 *          from its launch, its process and the messages it sends.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_runstate.hpp"

void
VMManagerRunState::launched(bool settingsOnly)
{
    hardwareOnly = settingsOnly;
}

void
VMManagerRunState::processRunning()
{
    if (processStatus == ProcessStatus::Stopped)
        processStatus = ProcessStatus::Running;
}

void
VMManagerRunState::processEnded()
{
    processStatus = ProcessStatus::Stopped;
    hardwareOnly  = false;
}

void
VMManagerRunState::received(VMManagerProtocol::RunningState state)
{
    switch (state) {
        case VMManagerProtocol::RunningState::Running:
            processStatus = ProcessStatus::Running;
            break;
        case VMManagerProtocol::RunningState::Paused:
            processStatus = ProcessStatus::Paused;
            break;
        case VMManagerProtocol::RunningState::RunningWaiting:
            processStatus = ProcessStatus::RunningWaiting;
            break;
        case VMManagerProtocol::RunningState::PausedWaiting:
            processStatus = ProcessStatus::PausedWaiting;
            break;
        default:
            processStatus = ProcessStatus::Unknown;
            break;
    }
}

void
VMManagerRunState::windowShown()
{
    hardwareOnly = false;
}
