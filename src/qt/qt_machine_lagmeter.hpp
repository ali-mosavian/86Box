/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The lag meter (qt_quick_lagmeter.hpp) in a running machine: it
 *          times the first monitor, hears each key and mouse button press
 *          from the emulator, times how long input waits for the window's
 *          thread, prints what it measured with the emulation
 *          speed every two seconds, and with BEIGEBOX_LAG_METER=press
 *          presses Space once a second. See doc/lag-meter.md.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_LAGMETER_HPP
#define QT_MACHINE_LAGMETER_HPP

#include <QObject>
#include <QTimer>

#include "qt_quick_lagmeter.hpp"

extern "C" {
#include <86box/runctl.h>
}

class FrameSource;

class LagReporter final : public QObject {
public:
    LagReporter(LagMeter *meter, const FrameSource *frames, QObject *parent);
    ~LagReporter() override;

private:
    void print();
    void press();

    LagMeter      *meter;
    EventWaitProbe probe;
    QTimer         reports;
    QTimer       presser;
    run_status_t before {};
};

#endif
