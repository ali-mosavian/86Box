/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineRestart: starts the machine's process again as it exits,
 *          for "Start it again" after a fatal error. The machine window's
 *          host hands it to the emulator's messages.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_RESTART_HPP
#define QT_MACHINE_RESTART_HPP

#include <functional>

namespace MachineRestart {

/* Whether the new start keeps the process and its ID, so a VM manager that
   follows the process still does: where the process image can be replaced */
bool keepsProcess();

/* Takes the process's command line now, on the GUI thread, and gives what
   starts it again with that line as it exits. Any thread may call that;
   the process should exit next. */
std::function<void()> prepare();

}

#endif
