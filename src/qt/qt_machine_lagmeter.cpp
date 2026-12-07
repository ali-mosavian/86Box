/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The lag meter in a running machine; see qt_machine_lagmeter.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_lagmeter.hpp"

#include <cstdio>

#include "qt_quick_lagmeter.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/keyboard.h>
}

namespace {

/* Space: the guest program answers any key, and it types nothing worse */
constexpr uint16_t pressedKey = 0x39;

/* How long the key stays down */
constexpr int keyHold = 50;

void
pressReached()
{
    if (LagMeter *meter = LagMeter::active())
        meter->pressed(LagMeter::now());
}

}

LagReporter::LagReporter(LagMeter *meter, const FrameSource *frames, QObject *parent)
    : QObject(parent)
    , meter(meter)
{
    meter->watch(frames);
    input_press_hook = pressReached;
    runctl_status(&before);

    reports.setInterval(2000);
    connect(&reports, &QTimer::timeout, this, &LagReporter::print);
    reports.start();

    if (LagMeter::pressesKeys()) {
        presser.setInterval(1000);
        connect(&presser, &QTimer::timeout, this, &LagReporter::press);
        presser.start();
    }
}

LagReporter::~LagReporter()
{
    input_press_hook = nullptr;
}

void
LagReporter::print()
{
    run_status_t now;
    runctl_status(&now);
    const int speed    = runctl_speed_between(&before, &now);
    before             = now;
    const QString line = QStringLiteral("[lag] speed %1% | ").arg(speed) + meter->report(LagMeter::now());
    fprintf(stderr, "%s\n", qPrintable(line));
    fflush(stderr);
}

void
LagReporter::press()
{
    keyboard_input(1, pressedKey);
    QTimer::singleShot(keyHold, this, [] { keyboard_input(0, pressedKey); });
}
