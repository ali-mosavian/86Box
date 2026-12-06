/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The PCI passthrough list's IOMMU groups. A device passed
 *          through takes its whole group from the host, so the other
 *          devices of the group show half ticked, as the old dialog
 *          showed them, until the last one is let go.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_VFIOGROUPS_HPP
#define QT_HARDWARE_VFIOGROUPS_HPP

#include <QString>
#include <QVariant>

namespace hardware {

/* The "on" of a device its group takes along: the list draws it half
   ticked */
extern const QString halfTicked;

/* Rows of group, location and on, after one was ticked or unticked: in
   each group with a device passed through the others are half ticked,
   in the rest none is. A device not found (group "??") is in none. */
void markGroups(QVariantList &rows);

/* Whether a row's device is passed through itself, not only taken along
   with its group */
bool passedThrough(const QVariant &row);

}

#endif
