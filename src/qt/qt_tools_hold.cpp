/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The developer tools' hold on the emulator: the blit lock the
 *          emulator thread gives up between frames, taken with a time
 *          limit so the window never waits on a stuck machine.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_tools_hold.hpp"

#include <atomic>
#include <cstdint>

extern "C" {
#include <86box/86box.h>
#include <86box/debugger.h>
#include <86box/plat.h>

int startblit_timeout(int timeout_ms);
}

MachineHold::MachineHold()
{
    if (!startblit_timeout(250))
        return;
    if (debugger_resetting()) {
        endblit();
        return;
    }
    held = true;
}

MachineHold::~MachineHold()
{
    if (held)
        endblit();
}
