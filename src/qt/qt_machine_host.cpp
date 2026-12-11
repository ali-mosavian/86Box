/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The machine host the emulator's hooks go to.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_host.hpp"

#include <atomic>

namespace {

/* Read on the emulator's threads, set once on the GUI thread */
std::atomic<MachineHost *> installed { nullptr };

}

MachineHost *
MachineHost::current()
{
    return installed.load(std::memory_order_acquire);
}

void
MachineHost::install(MachineHost *host)
{
    installed.store(host, std::memory_order_release);
}
