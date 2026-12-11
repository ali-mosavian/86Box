/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Machine folders: what a folder name cannot hold on this system,
 *          a free name made from a machine's name, and the NVRAM a machine
 *          keeps in its folder. Used by the store and VMManagerSystem.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_FOLDERS_HPP
#define QT_VMMANAGER_FOLDERS_HPP

#include <QString>

#include <functional>

namespace MachineFolders {

/* The characters a folder name cannot hold on this system */
QString notAllowed();

/* A folder name made from a name to show: without what a folder name cannot
   hold, and numbered when taken says the name is in use */
QString freeName(const QString &wanted, const std::function<bool(const QString &name)> &taken);

/* Deletes the NVRAM a machine keeps in its folder (its nvr folder), so its
   firmware starts from its defaults; false when some of it is left */
bool wipeNvram(const QString &machineFolder);
}

#endif
