/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of MachineScene: a machine's windows go before the
 *          machine and its messages, so they read nothing deleted on the
 *          way out.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "qt_quick_machinescene.hpp"

using namespace machineui;

TEST(MachineScene, TheWindowsGoBeforeTheMachine)
{
    Complaints collecting;
    {
        MachineScene<FakeMachine, QObject> scene;
        scene.machine = std::make_unique<FakeMachine>(2);
        bbquick::setupEngine(&scene.engine);
        scene.engine.setInitialProperties({
            { "machine",     QVariant::fromValue<QObject *>(scene.machine.get()) },
            { "productName", QStringLiteral("Beigebox")                          }
        });
        scene.engine.loadData("import QtQuick\nimport Beigebox.Ui\nMachineWindow {}\n", QUrl(QStringLiteral("qrc:/scene.qml")));
        ASSERT_EQ(scene.engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(scene.engine.rootObjects().first());
        ASSERT_NE(window, nullptr);
        // Both screens' windows are up as the machine goes
        scene.machine->screen(1)->setShown(true);
        window->show();
        settle(window);
    }
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}
