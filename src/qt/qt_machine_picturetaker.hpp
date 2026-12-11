/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PictureTaker, the running machine taking its own picture for
 *          the Library: it looks at the first screen, the drives and
 *          whether the machine runs, tells ScreenSettle what changed, and
 *          saves the picture through MachinePicture once the system has
 *          finished starting. EmulatorMachine gives it the emulator to
 *          look at; the tests a fake machine and clock.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_PICTURETAKER_HPP
#define QT_MACHINE_PICTURETAKER_HPP

#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>

#include <functional>

#include "qt_machine_settle.hpp"

/* Takes the picture once each start, and nothing more while the machine is
   used. A machine that never settles keeps the picture it had; one that
   had none gets the last screen that was not blank as it leaves. */
class PictureTaker final : public QObject {
    Q_OBJECT

public:
    /* What it looks at: the first screen's newest frame, whether the machine
       is paused or held, a count that moves while its drives are used, and
       a clock in milliseconds */
    struct Sight {
        std::function<QImage()>  frame;
        std::function<bool()>    held;
        std::function<quint32()> drives;
        std::function<qint64()>  now;
    };

    /* folder is the machine's own */
    PictureTaker(const QString &folder, Sight sight, QObject *parent = nullptr);

    /* Starts looking, twice a second, until the picture is taken */
    void watch();
    /* Looks once; watch() looks this way */
    void look();
    /* The machine started again, as after a hard reset: a new picture is due */
    void restart();
    /* The machine shuts down or its window closes: one with no picture
       gets the last screen that was not blank */
    void leave();

private:
    QString      folder;
    Sight        sight;
    QTimer       timer;
    ScreenSettle settle;
    QImage       previous;
    QImage       lastShown;
    quint32      used  = 0;
    bool         taken = false;
};

#endif
