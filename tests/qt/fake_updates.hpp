/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A check for updates in memory, for the tests of what shows it:
 *          it counts what it was asked to do, and the test says how the
 *          check went.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef FAKE_UPDATES_HPP
#define FAKE_UPDATES_HPP

#include "qt_quick_about.hpp"

class FakeUpdates final : public Updates {
public:
    explicit FakeUpdates(const QString &current = QStringLiteral("1.0"), bool builds = false)
        : Updates(current, builds)
    {
    }

    using Updates::setState;

    void check() override
    {
        checks++;
        setState(Checking);
    }
    void skip() override
    {
        skips++;
        setSkipped(true);
    }
    void getUpdate() override { gets++; }

    int checks = 0;
    int skips  = 0;
    int gets   = 0;
};

#endif
