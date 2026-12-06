/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          When GuestScreen shows a new frame: as it comes, or at most a
 *          number of them a second, the newest one each time.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_FRAMEPACE_HPP
#define QT_QUICK_FRAMEPACE_HPP

#include <QtGlobal>

#include <algorithm>
#include <limits>

class FramePace {
public:
    /* 0 or less shows every frame as it comes */
    void setFramesPerSecond(int framesPerSecond) { perSecond = std::max(framesPerSecond, 0); }
    int  framesPerSecond() const { return perSecond; }

    /* A frame came at now, in milliseconds: how long to wait before showing
       it, 0 for now */
    qint64 wait(qint64 now) const
    {
        if (!perSecond || (last == never))
            return 0;
        return std::max<qint64>(0, last + (1000 / perSecond) - now);
    }
    /* One was shown at now */
    void shown(qint64 now) { last = now; }

private:
    static constexpr qint64 never = std::numeric_limits<qint64>::min();

    int    perSecond = 0;
    qint64 last      = never;
};

#endif
