/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          IndicatorLights, which of the emulator's indicators changed
 *          since the device strip last looked.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_lights.hpp"

extern "C" {
#include <86box/indicator.h>
}

IndicatorLights::IndicatorLights(Read read)
    : read(std::move(read))
{
}

int
IndicatorLights::watch(int kind, int index, bool latched)
{
    Light light { kind, index, latched, 0 };
    light.flags = read(kind, index, latched);
    lights.append(light);
    return int(lights.size()) - 1;
}

void
IndicatorLights::clear()
{
    lights.clear();
}

QList<int>
IndicatorLights::poll(QList<int> *medium)
{
    QList<int> changed;
    for (int i = 0; i < lights.size(); i++) {
        Light         &light  = lights[i];
        const uint32_t before = light.flags;
        light.flags           = read(light.kind, light.index, light.latched);
        if (light.flags == before)
            continue;
        changed.append(i);
        if (medium && ((before ^ light.flags) & (IND_EMPTY | IND_WRITE_PROTECT)))
            medium->append(i);
    }
    return changed;
}
