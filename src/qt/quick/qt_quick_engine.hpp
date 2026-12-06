/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Sets up a QML engine for the Beigebox.Ui module: the bundled
 *          fonts and Qt Quick's global options. The app and the tests call
 *          it before they load QML.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_ENGINE_HPP
#define QT_QUICK_ENGINE_HPP

class QQmlEngine;

namespace bbquick {

/* Loads the bundled fonts once, sets the global Qt Quick options the module
   is drawn for, and lets the engine find the module. Returns false when a
   font could not be loaded. */
bool setupEngine(QQmlEngine *engine);

}

#endif
