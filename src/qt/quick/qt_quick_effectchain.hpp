/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EffectChain, the screen effects a screen's picture is drawn
 *          through, as ScreenEffects hands them to GuestScreen and
 *          GuestScreen to its ScreenPipeline: plain values, so the render
 *          thread keeps its own copy.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_EFFECTCHAIN_HPP
#define QT_QUICK_EFFECTCHAIN_HPP

#include <QHash>
#include <QList>
#include <QString>

struct EffectChain {
    struct Effect {
        /* The preset file */
        QString path;
        /* Its settings by their ids; those missing keep the preset's own */
        QHash<QString, double> values;

        bool operator==(const Effect &other) const { return (path == other.path) && (values == other.values); }
        bool operator!=(const Effect &other) const { return !(*this == other); }
    };

    /* In the order they run */
    QList<Effect> effects;
    /* The picture's size given to the first, times its own */
    double scale = 1.0;
    /* Shaped 4:3 first, as a tube monitor's, or kept in its own shape */
    bool tube = false;

    bool isEmpty() const { return effects.isEmpty(); }
    /* The same presets in the same order and given the same picture, so
       only their settings may differ */
    bool sameRun(const EffectChain &other) const
    {
        if ((effects.size() != other.effects.size()) || (scale != other.scale) || (tube != other.tube))
            return false;
        for (int i = 0; i < effects.size(); i++) {
            if (effects.at(i).path != other.effects.at(i).path)
                return false;
        }
        return true;
    }
    bool operator==(const EffectChain &other) const { return sameRun(other) && (effects == other.effects); }
    bool operator!=(const EffectChain &other) const { return !(*this == other); }
};

#endif
