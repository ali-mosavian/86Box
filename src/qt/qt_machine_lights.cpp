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
#include <86box/86box.h>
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
    light.flags = readShown(light);
    lights.append(light);
    return int(lights.size()) - 1;
}

void
IndicatorLights::hideActivity(int kind, bool hidden)
{
    hiddenKinds.removeAll(kind);
    if (hidden)
        hiddenKinds.append(kind);
}

void
IndicatorLights::hideAllActivity(bool hidden)
{
    allHidden = hidden;
}

uint32_t
IndicatorLights::readShown(const Light &light) const
{
    const uint32_t flags = read(light.kind, light.index, light.latched);
    return (allHidden || hiddenKinds.contains(light.kind)) ? (flags & ~uint32_t(IND_ACCESS)) : flags;
}

void
IndicatorLights::clear()
{
    lights.clear();
}

void
showActivityAsSet(IndicatorLights &lights)
{
    lights.hideAllActivity(!default_update_icons);
    lights.hideActivity(IND_USB, !show_usb_activity);
}

QList<int>
IndicatorLights::poll(QList<int> *medium)
{
    QList<int> changed;
    for (int i = 0; i < lights.size(); i++) {
        Light         &light  = lights[i];
        const uint32_t before = light.flags;
        light.flags           = readShown(light);
        if (light.flags == before)
            continue;
        changed.append(i);
        if (medium && ((before ^ light.flags) & (IND_EMPTY | IND_WRITE_PROTECT)))
            medium->append(i);
    }
    return changed;
}
