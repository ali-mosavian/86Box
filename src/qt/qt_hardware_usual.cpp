/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A board's usual processor and memory, from plain lists; see
 *          qt_hardware_usual.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_usual.hpp"

#include <algorithm>
#include <cmath>

namespace usual {

int
processor(const std::vector<Processor> &taken)
{
    const Processor *fastest    = nullptr;
    const Processor *fastestOwn = nullptr;
    for (const Processor &p : taken) {
        if (!fastest || (p.speed > fastest->speed))
            fastest = &p;
        if (p.own && (!fastestOwn || (p.speed > fastestOwn->speed)))
            fastestOwn = &p;
    }
    const Processor *picked = fastestOwn ? fastestOwn : fastest;
    return picked ? picked->value : -1;
}

int
memory(const std::vector<int> &sizes, int minimum, int maximum)
{
    const double middle   = std::sqrt(double(std::max(minimum, 1)) * double(std::max(maximum, 1)));
    int          picked   = -1;
    int          smallest = -1;
    for (const int size : sizes) {
        if ((smallest < 0) || (size < smallest))
            smallest = size;
        if ((size <= middle) && (size > picked))
            picked = size;
    }
    if (picked >= 0)
        return picked;
    return (smallest >= 0) ? smallest : minimum;
}

}
