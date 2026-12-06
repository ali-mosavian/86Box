/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A running machine, its messages and the QML engine whose
 *          windows show them, in the order they go: the windows first, as
 *          they read the machine's screens and the messages up to the end.
 *          MachineWindowHost keeps the emulator's in one; the tests keep
 *          fakes in one.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINESCENE_HPP
#define QT_QUICK_MACHINESCENE_HPP

#include <QQmlApplicationEngine>

#include <memory>

template <typename MachineType, typename MessagesType>
struct MachineScene {
    MessagesType                 messages;
    std::unique_ptr<MachineType> machine;
    /* Last, so its windows go before the machine and the messages they
       show */
    QQmlApplicationEngine engine;
};

#endif
