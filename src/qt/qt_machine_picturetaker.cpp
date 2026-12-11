/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PictureTaker: what changed on the machine's first screen and
 *          drives since the last look, told to ScreenSettle, and the
 *          picture saved when it says so.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_picturetaker.hpp"

#include "qt_machinepicture.hpp"

PictureTaker::PictureTaker(const QString &machineFolder, Sight seen, QObject *parent)
    : QObject(parent)
    , folder(machineFolder)
    , sight(std::move(seen))
{
    timer.setInterval(500);
    connect(&timer, &QTimer::timeout, this, &PictureTaker::look);
    settle.start(sight.now());
    used = sight.drives();
}

void
PictureTaker::watch()
{
    if (!taken)
        timer.start();
}

void
PictureTaker::look()
{
    if (taken)
        return;

    const qint64 now   = sight.now();
    const QImage frame = sight.frame();
    settle.setHeld(now, sight.held());

    if (const quint32 drives = sight.drives(); drives != used) {
        used = drives;
        settle.drivesUsed(now);
    }
    if (!frame.isNull() && (frame != previous)) {
        /* The first frame's size is no change of mode */
        if (!previous.isNull() && (frame.size() != previous.size()))
            settle.modeChanged(now);
        const bool blank = ScreenSettle::isBlank(frame);
        settle.pictureChanged(now, blank);
        if (!blank)
            lastShown = frame;
        previous = frame;
    }

    switch (settle.check(now)) {
        case ScreenSettle::Settled:
            taken = MachinePicture::saveTaken(folder, previous);
            if (taken)
                timer.stop();
            break;
        case ScreenSettle::GaveUp:
            /* Only a machine with no picture yet needs the last screen */
            if (MachinePicture::shown(folder).kind != MachinePicture::None)
                timer.stop();
            break;
        default:
            break;
    }
}

void
PictureTaker::restart()
{
    settle.start(sight.now());
    taken = false;
    watch();
}

void
PictureTaker::leave()
{
    /* Looking goes on: a machine that carries on without its window may
       still settle, and the picture taken then replaces this one */
    if (!taken && !lastShown.isNull() && (MachinePicture::shown(folder).kind == MachinePicture::None))
        MachinePicture::saveTaken(folder, lastShown);
}
