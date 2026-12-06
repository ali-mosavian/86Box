/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorComposite: the composite monitor's knobs as the emulator
 *          keeps them, the decoder reloaded as they move.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_composite.hpp"

#include <QVariantMap>

#include <cmath>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/vid_cga_comp.h>
#include <86box/video.h>
}

namespace {

struct Knob {
    const char *name;
    int        *value;
    int         from;
    int         to;
    int         standard;
};

/* The composite monitor's knobs, as the emulator keeps them */
const std::array<Knob, 5> &
knobs()
{
    static const std::array<Knob, 5> list {
        {
         { "hue", &vid_cga_comp_hue, -360, 360, 0 },
         { "saturation", &vid_cga_comp_saturation, 0, 360, 100 },
         { "brightness", &vid_cga_comp_brightness, -100, 100, 0 },
         { "contrast", &vid_cga_comp_contrast, 0, 360, 100 },
         { "sharpness", &vid_cga_comp_sharpness, -50, 50, 0 },
         }
    };
    return list;
}

void
reload()
{
    cga_comp_reload(vid_cga_comp_brightness, vid_cga_comp_saturation, vid_cga_comp_sharpness, vid_cga_comp_hue,
                    vid_cga_comp_contrast);
}

}

EmulatorComposite::EmulatorComposite(QObject *parent)
    : CompositeColours(parent)
{
    for (size_t i = 0; i < knobs().size(); ++i)
        kept[i] = *knobs()[i].value;
}

bool
EmulatorComposite::available() const
{
    for (const monitor_t &monitor : monitors) {
        if (monitor.mon_composite)
            return true;
    }
    return false;
}

QVariantList
EmulatorComposite::colours() const
{
    const QStringList texts = { tr("Hue"), tr("Saturation"), tr("Brightness"), tr("Contrast"), tr("Sharpness") };
    QVariantList      list;
    for (size_t i = 0; i < knobs().size(); ++i) {
        const Knob &knob = knobs()[i];
        list << QVariantMap {
            { QStringLiteral("name"),     QString::fromLatin1(knob.name) },
            { QStringLiteral("text"),     texts.at(int(i))               },
            { QStringLiteral("from"),     knob.from                      },
            { QStringLiteral("to"),       knob.to                        },
            { QStringLiteral("value"),    *knob.value                    },
            { QStringLiteral("standard"), knob.standard                  }
        };
    }
    return list;
}

void
EmulatorComposite::set(const QString &name, double value)
{
    for (const Knob &knob : knobs()) {
        if (name == QLatin1String(knob.name))
            *knob.value = qBound(knob.from, int(std::lround(value)), knob.to);
    }
    reload();
    emit coloursChanged();
}

void
EmulatorComposite::reset()
{
    for (const Knob &knob : knobs())
        *knob.value = knob.standard;
    reload();
    emit coloursChanged();
}

void
EmulatorComposite::keep()
{
    for (size_t i = 0; i < knobs().size(); ++i)
        kept[i] = *knobs()[i].value;
    config_save();
}

void
EmulatorComposite::revert()
{
    for (size_t i = 0; i < knobs().size(); ++i)
        *knobs()[i].value = kept[i];
    reload();
    emit coloursChanged();
}

void
EmulatorComposite::hardwareUpdated()
{
    emit availableChanged();
    emit coloursChanged();
}
