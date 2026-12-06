/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppFront, Beigebox's processes coming to the front for each
 *          other: the Library and each machine's process are apps of their
 *          own to the system. On macOS 14 and later an app comes to the
 *          front only when the one there lets it, so a process lets the
 *          others in before it starts one or asks one to show a window, and
 *          the one asked comes forward. Elsewhere a process asked to show a
 *          window comes forward on its own, and this does nothing.
 *          BringBack and the Library's machine starts use it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_APPFRONT_HPP
#define QT_QUICK_APPFRONT_HPP

#include <QObject>
#include <QtQml/qqmlregistration.h>

class AppFront : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit AppFront(QObject *parent = nullptr);

    /* Lets Beigebox's other processes come to the front, before starting
       one or asking one to show a window */
    Q_INVOKABLE static void letOthersIn();
    /* Comes to the front, where the process there let it in */
    Q_INVOKABLE static void take();
};

#endif
