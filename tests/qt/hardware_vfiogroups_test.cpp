/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the PCI passthrough list's IOMMU groups: a device
 *          passed through takes its whole group, so the others of the
 *          group show half ticked until the last one is let go.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_vfiogroups.hpp"

#include <gtest/gtest.h>

namespace {

QVariantMap
device(const QString &group, const QString &location, const QVariant &on = false)
{
    return QVariantMap {
        { "group",    group    },
        { "location", location },
        { "on",       on       },
    };
}

QVariantList
states(const QVariantList &rows)
{
    QVariantList on;
    for (const QVariant &row : rows)
        on.append(row.toMap().value("on"));
    return on;
}

}

/* Ticking one device half ticks the rest of its group, and no other */
TEST(VfioGroups, ADevicePassedThroughTakesItsGroup)
{
    QVariantList rows {
        device("1", "0000:01:00.0", true),
        device("1", "0000:01:00.1"),
        device("2", "0000:02:00.0"),
    };
    hardware::markGroups(rows);
    EXPECT_EQ(states(rows), (QVariantList { true, hardware::halfTicked, false }));

    EXPECT_TRUE(hardware::passedThrough(rows.at(0)));
    EXPECT_FALSE(hardware::passedThrough(rows.at(1)));
    EXPECT_FALSE(hardware::passedThrough(rows.at(2)));
}

/* Unticking a device while another of its group stays leaves it half
   ticked; unticking the last lets the whole group go */
TEST(VfioGroups, TheGroupGoesWithItsLastDevice)
{
    QVariantList rows {
        device("1", "0000:01:00.0", true),
        device("1", "0000:01:00.1", true),
    };
    QVariantMap first = rows.at(0).toMap();
    first["on"]       = false;
    rows[0]           = first;
    hardware::markGroups(rows);
    EXPECT_EQ(states(rows), (QVariantList { hardware::halfTicked, true }));

    QVariantMap second = rows.at(1).toMap();
    second["on"]       = false;
    rows[1]            = second;
    hardware::markGroups(rows);
    EXPECT_EQ(states(rows), (QVariantList { false, false }));
}

/* A device that was not found is in no group */
TEST(VfioGroups, ADeviceNotFoundStandsAlone)
{
    QVariantList rows {
        device("??", "0000:05:00.0", true),
        device("??", "0000:06:00.0"),
    };
    hardware::markGroups(rows);
    EXPECT_EQ(states(rows), (QVariantList { true, false }));
}
