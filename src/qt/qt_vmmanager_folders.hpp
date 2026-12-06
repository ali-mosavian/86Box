/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Names of machine folders: what a folder name cannot hold on this
 *          system, and a free name made from a machine's name. Used by the
 *          store and the add machine wizard.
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
}

#endif
