/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the parts a machine's detail shows only when it has
 *          them, such as a joystick or ROM cards.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_vmmanager_parts.hpp"

/* A part shows when its items name a device, tagged as any part */
TEST(MachineParts, APartShowsOnlyWhenItNamesADevice)
{
    const QStringList none { QStringLiteral("None"), QStringLiteral("Keine") };

    EXPECT_FALSE(MachineParts::taggedIfAny(QStringLiteral("Joystick"), {}, none).has_value());
    EXPECT_FALSE(MachineParts::taggedIfAny(QStringLiteral("Joystick"), { QStringLiteral("None") }, none).has_value());
    EXPECT_FALSE(MachineParts::taggedIfAny(QStringLiteral("Tablet"), { QStringLiteral("Keine") }, none).has_value());
    EXPECT_FALSE(MachineParts::taggedIfAny(QStringLiteral("ROM cards"), { QString() }, none).has_value());

    const QStringList items { QStringLiteral("[ISA16] AST RAMpage"), QStringLiteral("[ISA16] Everex EV-159") };
    const auto        cards = MachineParts::taggedIfAny(QStringLiteral("RAM cards"), items, none);
    ASSERT_TRUE(cards.has_value());
    EXPECT_EQ(cards->name, QStringLiteral("RAM cards"));
    EXPECT_EQ(cards->value, QStringLiteral("AST RAMpage, Everex EV-159"));
    EXPECT_EQ(cards->detail, QStringLiteral("16-bit ISA"));
}
