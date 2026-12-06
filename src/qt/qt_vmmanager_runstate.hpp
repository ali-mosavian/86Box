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
 *          VMManagerSystem keeps one per machine.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_RUNSTATE_HPP
#define QT_VMMANAGER_RUNSTATE_HPP

#include <QObject>

#include "qt_vmmanager_protocol.hpp"

class VMManagerRunState {
    Q_GADGET

public:
    enum class ProcessStatus {
        Stopped,
        Running,
        Paused,
        PausedWaiting,
        RunningWaiting,
        Unknown,
    };
    Q_ENUM(ProcessStatus)

    /* Launched, with only its Hardware page when settingsOnly */
    void launched(bool settingsOnly);
    /* Its process runs; until it says otherwise it counts as running */
    void processRunning();
    /* Its process ended */
    void processEnded();
    /* It said how it runs */
    void received(VMManagerProtocol::RunningState state);
    /* Its machine window shows, so it runs the machine now */
    void windowShown();

    ProcessStatus status() const { return processStatus; }
    /* Only its Hardware page is open, from a launch with --settings */
    bool settingsOnly() const { return hardwareOnly; }
    /* Its process runs with only its Hardware page */
    bool changingHardware() const { return hardwareOnly && (processStatus != ProcessStatus::Stopped); }

private:
    ProcessStatus processStatus = ProcessStatus::Stopped;
    bool          hardwareOnly  = false;
};

#endif
