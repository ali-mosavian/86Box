/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a machine's other screen in its own window, on a fake
 *          machine, offscreen: what its bar says.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"

using namespace machineui;

namespace {

class ScreenWindowTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        machine.screen(1)->setShown(true);
        object = create(engine, "ScreenWindow {}\n", {
                                                         { "machine",     QVariant::fromValue<QObject *>(&machine)          },
                                                         { "screen",      QVariant::fromValue<QObject *>(machine.screen(1)) },
                                                         { "productName", QStringLiteral("Beigebox")                        }
        });
        window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        settle(window);
    }

    void TearDown() override { EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString(); }

    Complaints               collecting;
    FakeMachine              machine { 2 };
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
    QQuickWindow            *window = nullptr;
};

}

TEST_F(ScreenWindowTest, ShowsTheMachinesNameInFull)
{
    for (const QString &name : { QStringLiteral("vm"), QStringLiteral("Windows 98 SE gaming") }) {
        machine.machineName = name;
        emit machine.nameChanged();
        settle(window);
        const QQuickItem *label = findItem(window->contentItem(), itemWith("QQuickText", "text", name));
        ASSERT_NE(label, nullptr) << name.toStdString();
        EXPECT_FALSE(label->property("truncated").toBool()) << name.toStdString();
    }
}
