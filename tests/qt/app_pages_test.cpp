/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the pages a machine's window asks the app for:
 *          Preferences, About, the update check, the memory viewer and the
 *          slot list, each opened by its own opener.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QStringList>

#include "machine_fakes.hpp"
#include "qt_app_pages.hpp"

namespace {

/* Pages that note what opened */
AppPages
noted(QStringList &opened)
{
    AppPages pages;
    pages.preferences  = [&opened](const QString &section) { opened << QStringLiteral("preferences:") + section; };
    pages.about        = [&opened](bool checkNow) { opened << (checkNow ? QStringLiteral("about, checking") : QStringLiteral("about")); };
    pages.memoryViewer = [&opened] { opened << QStringLiteral("memory viewer"); };
    pages.slotList     = [&opened](const QString &bus) { opened << QStringLiteral("slot list:") + bus; };
    return pages;
}

}

TEST(AppPages, OpensWhatTheMachinesWindowAsksFor)
{
    FakeMachine machine;
    QStringList opened;
    noted(opened).follow(&machine);

    machine.openPreferences();
    machine.openPreferences(QStringLiteral("start"));
    machine.openAbout();
    machine.checkForUpdates();
    machine.openMemoryViewer();
    machine.openSlotList();
    machine.openSlotList(QStringLiteral("EISA"));
    EXPECT_EQ(opened.join(", ").toStdString(), "preferences:, preferences:start, about, about, checking, memory viewer, slot list:, slot list:EISA");
}

TEST(AppPages, LeavesTheMachinesOwnPagesAlone)
{
    FakeMachine machine;
    QStringList opened;
    noted(opened).follow(&machine);

    machine.openHardware();
    machine.openScreenEffects();
    EXPECT_TRUE(opened.isEmpty()) << opened.join(", ").toStdString();
}
