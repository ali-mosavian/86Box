/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppPages: the pages a machine's window asks the app for, which
 *          open in the machine's own process: Preferences, About and its
 *          update check, the memory viewer and the slot list. qt_main gives
 *          it quick's openers; the tests give their own.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_APP_PAGES_HPP
#define QT_APP_PAGES_HPP

#include <QString>

#include <functional>

class Machine;

struct AppPages {
    /* section shows one section first, or none */
    std::function<void(const QString &section)> preferences;
    /* checkNow checks for a newer version at once */
    std::function<void(bool checkNow)> about;
    std::function<void()>              memoryViewer;
    /* bus names the bus to show first, such as "PCI", or none */
    std::function<void(const QString &bus)> slotList;

    /* Opens each page as the machine's window asks for it, for as long as
       the machine lives */
    void follow(Machine *machine) const;
};

#endif
