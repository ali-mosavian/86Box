/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorTools: the CPU's interpreter switch, a trace of the
 *          emulator where the build has one, an NMI and the board's buses.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_tools.hpp"

#include "qt_quick_machine.hpp"
#ifdef RDV2X_DEBUG_MENU
#    include "qt_machine_veritedebug.hpp"
#endif

extern "C" {
#include <86box/86box.h>
#include <86box/machine.h>

extern void nmi_raise(void);
}

#ifdef MTR_ENABLED
#    include <minitrace/minitrace.h>
#endif

/* Last: it names its fields by macros as short as "nmi" */
extern "C" {
#include <86box/cpu_events.h>
}

EmulatorTools::EmulatorTools(Machine *machine, QObject *parent)
    : MachineTools(parent)
    , owner(machine)
#ifdef RDV2X_DEBUG_MENU
    , veriteDebug(new EmulatorVeriteDebug(this))
#endif
{
}

bool
EmulatorTools::slowCpu() const
{
    return cpu_force_interpreter;
}

void
EmulatorTools::setSlowCpu(bool slow)
{
    if (bool(cpu_force_interpreter) == slow)
        return;
    cpu_force_interpreter = slow;
    emit slowCpuChanged();
}

bool
EmulatorTools::canSlowCpu() const
{
    return cpu_use_dynarec;
}

void
EmulatorTools::setTracing(bool on)
{
#ifdef MTR_ENABLED
    if (isTracing == on)
        return;
    if (on) {
        mtr_init("trace.json");
        mtr_start();
    } else {
        mtr_stop();
        mtr_shutdown();
    }
    isTracing = on;
    emit tracingChanged();
    emit owner->notice(on ? tr("Trace begun") : tr("Trace saved"), QString(), QString());
#else
    Q_UNUSED(on);
#endif
}

bool
EmulatorTools::canTrace() const
{
#ifdef MTR_ENABLED
    return true;
#else
    return false;
#endif
}

QStringList
EmulatorTools::slotBuses() const
{
    static const struct {
        int         bus;
        const char *name;
    } buses[] = {
        { MACHINE_BUS_PCI,  "PCI"  },
        { MACHINE_BUS_MCA,  "MCA"  },
        { MACHINE_BUS_EISA, "EISA" },
    };
    QStringList listed;
    for (const auto &each : buses) {
        if (machine_has_bus(machine, each.bus))
            listed << QString::fromLatin1(each.name);
    }
    return listed;
}

void
EmulatorTools::sendNmi()
{
    nmi_raise();
}

void
EmulatorTools::hardwareUpdated()
{
    emit abilitiesChanged();
    emit slowCpuChanged();
}
