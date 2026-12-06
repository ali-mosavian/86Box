/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorTools, the running machine's tools for the Qt Quick
 *          window: the slow CPU, traces, the NMI and its slot buses, over
 *          the emulator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_TOOLS_HPP
#define QT_MACHINE_TOOLS_HPP

#include "qt_quick_machinetools.hpp"

class Machine;

class EmulatorTools final : public MachineTools {
    Q_OBJECT

public:
    explicit EmulatorTools(Machine *owner, QObject *parent = nullptr);

    bool        slowCpu() const override;
    void        setSlowCpu(bool slow) override;
    bool        canSlowCpu() const override;
    bool        tracing() const override { return isTracing; }
    void        setTracing(bool on) override;
    bool        canTrace() const override;
    QStringList slotBuses() const override;
    void        sendNmi() override;
#ifdef RDV2X_DEBUG_MENU
    VeriteDebug *verite() const override { return veriteDebug; }
#endif

    /* The machine was built again, perhaps with another CPU or board */
    void hardwareUpdated();

private:
    Machine *owner;
    bool     isTracing = false;
#ifdef RDV2X_DEBUG_MENU
    VeriteDebug *veriteDebug;
#endif
};

#endif
