/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenSettle, whether a machine's screen has settled since it
 *          started: the moment Beigebox takes its picture for the Library.
 *          EmulatorPicture feeds it what it sees of the machine; it sees
 *          no frames and reads no clock itself, so the tests give it
 *          events and times.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_SETTLE_HPP
#define QT_MACHINE_SETTLE_HPP

#include <QImage>
#include <QtGlobal>

/* The system inside has finished starting once, after the first screen mode
   change past the firmware, the picture has been still with the drives
   quiet for a while. The firmware's screen lasts until a picture that is
   not blank showed; a mode change before that, as the video card's own at
   power on, is the firmware's. A paused or held machine is not still, and
   a blank picture is never the one to take. Times are in milliseconds from
   any start. */
class ScreenSettle {
public:
    enum Verdict {
        /* Not yet */
        Waiting,
        /* Still for long enough after the system took over: take it now */
        Settled,
        /* Not settled within the wait it gets: take nothing */
        GaveUp,
    };

    /* How long the picture is still with the drives quiet, and how long of
       running time it is waited for once the system took over */
    static constexpr qint64 stillFor = 5000;
    static constexpr qint64 waitFor  = 120000;

    /* The machine starts, or starts again: the firmware's screen first */
    void start(qint64 now);
    /* The guest changed its screen mode, as its picture's size shows */
    void modeChanged(qint64 now);
    /* The picture changed; blank when it is all one colour */
    void pictureChanged(qint64 now, bool blank);
    /* A drive was used */
    void drivesUsed(qint64 now);
    /* The machine is paused or held, as by the debugger, or runs again */
    void setHeld(qint64 now, bool held);
    /* What to do now; Settled or GaveUp comes once a start */
    Verdict check(qint64 now);

    /* Whether a picture is blank: none, or all one colour */
    static bool isBlank(const QImage &picture);

private:
    enum Phase {
        Firmware,
        Watching,
        Over,
    };

    Phase  phase      = Firmware;
    bool   shownOnce  = false;
    bool   blank      = true;
    bool   held       = false;
    qint64 quietSince = 0;
    qint64 watchedAt  = 0;
    qint64 heldSince  = 0;
};

#endif
