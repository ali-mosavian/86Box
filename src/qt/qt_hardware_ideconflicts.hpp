/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Which IDE conflicts a Hardware page section's warning lists.
 *          Storage lists every one; Sound lists those its sound cards
 *          are in, so a conflict of disk controllers alone is not
 *          repeated there.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_IDECONFLICTS_HPP
#define QT_HARDWARE_IDECONFLICTS_HPP

#include <QList>

namespace hardware {

/* The conflicts a section's own devices are in, by index. Each conflict
   is given by its devices: first the one left without channels, then
   those that have them. */
QList<int> ownConflicts(const QList<QList<const void *>> &conflicts, const QList<const void *> &own);

}

#endif
