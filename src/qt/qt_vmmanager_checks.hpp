/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Checks of what a machine needs to start, its ROMs and its disk
 *          images, in the words the Library shows. VMManagerLibrary and
 *          VMManagerSetups give them to QML as each row's checks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_CHECKS_HPP
#define QT_VMMANAGER_CHECKS_HPP

#include "qt_vmmanager_drives.hpp"
#include "qt_vmmanager_hardware.hpp"

#include <QCoreApplication>
#include <QVariantList>

/* Checks of a machine or a setup, each a map of ok and text, and when it
   failed, problem (a word for a list row) and notice (a sentence naming the
   machine) */
class MachineChecks {
    Q_DECLARE_TR_FUNCTIONS(MachineChecks)

public:
    /* Whether the emulator finds the ROMs of every part */
    static QVariantMap roms(const MachineHardware::Source &source, const QString &machineName);
    /* Whether the images in the drives are there; none when no drive has one */
    static QVariantList images(const QList<MachineDrives::Drive> &drives, const QString &machineName);

private:
    static QVariantMap check(bool ok, const QString &text, const QString &problem, const QString &notice);
};

#endif
