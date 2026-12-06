/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Makes the process quit on SIGTERM and SIGINT: the event loop
 *          ends as if the app had quit, so a machine shuts down and saves
 *          as usual. main() calls it before anything starts SDL, which
 *          would otherwise take both signals for its own quit event.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_SIGNAL_QUIT_HPP
#define QT_SIGNAL_QUIT_HPP

class QCoreApplication;

namespace signalquit {

/* Once per process, after the application object is made; does nothing
   where there are no such signals */
void install(QCoreApplication *app);

}

#endif
