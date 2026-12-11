/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A stand-in for the debugger core, the blit lock and the I/O
 *          ports, for the tests of the debugger's logic: 4 KB of memory,
 *          the debugger's state and breakpoints, and counts of what was
 *          read and written.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef DEBUGGER_CORE_STUBS_HPP
#define DEBUGGER_CORE_STUBS_HPP

#include <QVector>

#include <cstdint>

namespace stub {

/* The memory, mapped at 0 in both spaces; anything above reads as
   unmapped */
extern uint8_t  memory[4096];
extern int      state, lockDepth, ioWidth, ioWrites, ioReads, steps, memoryReads, memoryWrites;
extern uint32_t ioValue;
extern uint16_t ioPort;
/* The emulator refuses the blit lock */
extern bool              busy;
extern QVector<uint32_t> breakpoints;

/* Everything back as at the start */
void reset();

}

#endif
