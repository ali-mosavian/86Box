/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Where the emulator's status bar hooks go: the object that shows
 *          the running machine's devices, which has a refresh() and a
 *          setEmulatorText(source, text) it can be called by name.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_STATUSBAR_HPP
#define QT_MACHINE_STATUSBAR_HPP

class QObject;

/* The hooks reach devices from now on; nullptr stops them */
void machineStatusListen(QObject *devices);

#endif
