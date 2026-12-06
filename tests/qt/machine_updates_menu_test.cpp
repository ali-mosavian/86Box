/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the check for updates in a machine window's Help
 *          menu: there only in a build that checks, as in the Library.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"

#include <QSignalSpy>

using namespace machineui;

/* Help offers the check only where the build checks, and the check asks the
   app for it */
TEST(MachineUpdatesMenu, HelpOffersTheCheckOnlyWhereTheBuildChecks)
{
    Complaints collecting;
    for (const bool checks : { false, true }) {
        FakeMachine machine;
        machine.checks = checks;
        QQmlEngine engine;
        const auto object = create(engine, "MachineWindow {}\n", {
                                                                     { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                                     { "productName", QStringLiteral("Beigebox")               }
        });
        auto      *window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        window->show();
        settle(window);
        QSignalSpy asked(&machine, &Machine::updatesRequested);

        ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
        settle(window);
        ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Help and About")));
        settle(window);
        EXPECT_EQ(shownTexts(window).contains(QString::fromUtf8("Check for updates…")), checks) << checks;
        if (checks) {
            ASSERT_TRUE(clickMenuItem(window, QString::fromUtf8("Check for updates…")));
            EXPECT_EQ(asked.count(), 1);
        }
    }
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}
