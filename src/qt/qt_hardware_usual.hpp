/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What a new machine holds on the board it is given: the
 *          board's usual processor and memory, picked from plain lists.
 *          qt_hardware_system.cpp gives them the emulator's tables; the
 *          Hardware page fills them in once a new machine's board is
 *          chosen.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_USUAL_HPP
#define QT_HARDWARE_USUAL_HPP

#include <cstdint>
#include <vector>

namespace usual {

/* A processor the board takes: its value in the processor's list, its
   speed, and whether it goes in the board's own socket rather than through
   an adapter */
struct Processor {
    int      value = -1;
    uint64_t speed = 0;
    bool     own   = true;
};

/* The fastest the board takes in its own socket, else the fastest; -1
   when it takes none */
int processor(const std::vector<Processor> &taken);

/* The size in the middle of the board's range on a doubling scale, down to
   one it lists; its smallest when none is under the middle (all in KB) */
int memory(const std::vector<int> &sizes, int minimum, int maximum);

}

#endif
