/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A developer switch for the QML tests: with
 *          BEIGEBOX_UI_SNAPSHOTS=<folder> they save pictures of their
 *          windows there, light and dark, to look at how each state is
 *          drawn. The test defines color_scheme, as the emulator does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QUICK_TEST_SNAPSHOTS_HPP
#define QUICK_TEST_SNAPSHOTS_HPP

#include "qt_quick_colorscheme.hpp"
#include "qt_quick_snapshot.hpp"
#include "quick_test_items.hpp"

extern "C" int color_scheme;

namespace quicktest {

/* Saves <name>-light.png and <name>-dark.png of the window as it is, then
   goes back to the light scheme */
inline void
snap(QQuickWindow *window, const char *name)
{
    Snapshot snapshot;
    snapshot.setWindow(window);
    snapshot.setFolder(qEnvironmentVariable("BEIGEBOX_UI_SNAPSHOTS"));
    if (snapshot.folder().isEmpty())
        return;
    for (const int scheme : { ColorSchemeSetting::Light, ColorSchemeSetting::Dark }) {
        color_scheme = scheme;
        ColorSchemeSetting::instance()->refresh();
        settle(window);
        snapshot.take(QStringLiteral("%1-%2").arg(QString::fromLatin1(name), scheme == ColorSchemeSetting::Dark ? "dark" : "light"));
    }
    color_scheme = ColorSchemeSetting::Light;
    ColorSchemeSetting::instance()->refresh();
    settle(window);
}

}

#endif
