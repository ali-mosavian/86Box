/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the developer tools hold the emulator with while they read
 *          the machine: the memory viewer and the slot list.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_TOOLS_HOLD_HPP
#define QT_TOOLS_HOLD_HPP

/* Holds the emulator for as long as it lives, as the old tools did: it
   waits a quarter of a second at most, and holds nothing while a hard reset
   frees what a tool would read. Read only when it says it holds. */
class MachineHold {
public:
    MachineHold();
    ~MachineHold();
    MachineHold(const MachineHold &)            = delete;
    MachineHold &operator=(const MachineHold &) = delete;

    explicit operator bool() const { return held; }

private:
    bool held = false;
};

#endif
