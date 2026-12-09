/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of HardwarePlace, where the Hardware page opens, as the
 *          Library passes it to a machine's process and back.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qstring_print.hpp"
#include "qt_hardware_place.hpp"

#include <gtest/gtest.h>

TEST(HardwarePlace, EachPlaceComesBackAsItWent)
{
    for (const HardwarePlace &place : { HardwarePlace::section(QStringLiteral("network")), HardwarePlace::list(QStringLiteral("memory")),
                                        HardwarePlace::file(QStringLiteral("/vms/games: two.vhd")), HardwarePlace() }) {
        const HardwarePlace back = HardwarePlace::parse(place.toString());
        EXPECT_EQ(back.kind, place.kind) << qPrintable(place.toString());
        EXPECT_EQ(back.value, place.value) << qPrintable(place.toString());
    }
}

/* A bare word is a section, as a machine's device menu has always asked */
TEST(HardwarePlace, ABareWordIsASection)
{
    const HardwarePlace place = HardwarePlace::parse(QStringLiteral("storage"));
    EXPECT_EQ(place.kind, HardwarePlace::Kind::Section);
    EXPECT_EQ(place.value, QStringLiteral("storage"));
    EXPECT_EQ(HardwarePlace::parse({}).kind, HardwarePlace::Kind::Top);
}
