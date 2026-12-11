/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a machine's other screen in its own window, on a fake
 *          machine, offscreen: what its bar says, where it opens, and
 *          that the keys go back to the guest after its menu.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QScreen>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "qt_quick_windowplace.hpp"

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

/* Any size from the smallest VGA picture up, maximised too */
TEST_F(ScreenWindowTest, CanBeSizedDownToASmallPicture)
{
    machine.screen(1)->setWantedSize(QSize(640, 480));
    machine.screen(1)->setScale(1);
    settle(window);
    const int bars = qRound(window->property("barsHeight").toReal());
    EXPECT_EQ(window->minimumSize(), QSize(320, 240 + bars));
    EXPECT_GT(window->maximumWidth(), 10000);
    EXPECT_GT(window->maximumHeight(), 10000);
}

/* The keys go back to the guest once the window's menu closes, as in the
   machine's window */
TEST_F(ScreenWindowTest, TheKeysGoBackToTheGuestAfterItsMenu)
{
    window->requestActivate();
    settle(window);
    QTest::keyClick(window, Qt::Key_A);
    ASSERT_TRUE(machine.recorded.keys.contains(Qt::Key_A));

    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    settle(window);
    ASSERT_TRUE(shownTexts(window).contains(QStringLiteral("Other sizes")));
    QTest::keyClick(window, Qt::Key_B);
    EXPECT_FALSE(machine.recorded.keys.contains(Qt::Key_B));
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(gone(window, QStringLiteral("Other sizes")));
    QTest::keyClick(window, Qt::Key_C);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_C));
}

namespace {

/* The machine's window with a second screen, which the tests open. Both
   windows side by side need a screen wider than the offscreen one's usual
   800 pixels; ctest gives these tests one. */
class OtherScreenPlaceTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        if (QGuiApplication::primaryScreen()->availableGeometry().width() < 1400)
            GTEST_SKIP() << "needs the wide offscreen screen in wide-screen.json, as ctest gives it";
    }

    void open()
    {
        object = create(engine, "MachineWindow {}\n", {
                                                          { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                          { "productName", QStringLiteral("Beigebox")               }
        });
        window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        window->show();
        settle(window);
        machine.screen(1)->setShown(true);
        settle(window);
        for (QWindow *each : QGuiApplication::topLevelWindows())
            if (each != window && each->isVisible() && each->title().endsWith(QStringLiteral("Screen 2")))
                other = qobject_cast<QQuickWindow *>(each);
        ASSERT_NE(other, nullptr);
        settle(other);
    }

    /* Where the other screen's window goes beside the machine's: frame by
       frame, with the gap between */
    QPoint beside() const
    {
        const QRect frame = window->frameGeometry();
        return QPoint(frame.right() + 1 + WindowPlace::gap + other->frameMargins().left(), frame.top() + other->frameMargins().top());
    }

    void TearDown() override { EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString(); }

    Complaints               collecting;
    FakeMachine              machine { 2 };
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
    QQuickWindow            *window = nullptr;
    QQuickWindow            *other  = nullptr;
};

/* Small windows, so there is room on the right on the offscreen screen */
void
makeSmall(MachineScreen *screen, const QSize &size)
{
    screen->setWantedSize(size);
    screen->setScale(1);
}

}

TEST_F(OtherScreenPlaceTest, OpensWhereItWasLeft)
{
    machine.screen(1)->keepPlace(QRect(60, 50, 500, 300));
    open();
    EXPECT_EQ(other->position(), QPoint(60, 50));
    EXPECT_EQ(other->size(), QSize(500, 300 + qRound(other->property("barsHeight").toReal())));
}

TEST_F(OtherScreenPlaceTest, WithNothingKeptOpensBesideTheMachinesWindow)
{
    makeSmall(machine.screen(), QSize(320, 200));
    makeSmall(machine.screen(1), QSize(200, 150));
    open();
    EXPECT_EQ(other->position(), beside());
    EXPECT_TRUE(window->screen()->availableGeometry().contains(other->geometry()));
}

TEST_F(OtherScreenPlaceTest, MovesBesideOnceTheMachinesWindowHasItsSize)
{
    // The machine hasn't drawn its first picture yet
    machine.screen()->setScale(1);
    makeSmall(machine.screen(1), QSize(200, 150));
    open();
    machine.screen()->setWantedSize(QSize(320, 200));
    settle(window);
    EXPECT_TRUE(QTest::qWaitFor([this] { return other->position() == beside(); }, 1000)) << other->x() << "," << other->y();
}

TEST_F(OtherScreenPlaceTest, MovesOutOfTheWayAsTheMachinesWindowGrows)
{
    // The machine's first picture is small, as a BIOS's may be, and its
    // window as narrow as its bar lets it be
    makeSmall(machine.screen(), QSize(200, 150));
    makeSmall(machine.screen(1), QSize(200, 150));
    open();
    machine.screen()->setWantedSize(QSize(800, 600));
    settle(window);
    EXPECT_TRUE(QTest::qWaitFor([this] { return other->position() == beside(); }, 1000)) << other->x() << "," << other->y();
}

TEST_F(OtherScreenPlaceTest, StaysWhereTheUserPutItClearOfTheMachinesWindow)
{
    makeSmall(machine.screen(), QSize(200, 150));
    makeSmall(machine.screen(1), QSize(200, 150));
    open();
    other->setPosition(560, 520);
    settle(other);
    machine.screen()->setWantedSize(QSize(560, 300));
    settle(window);
    settle(other);
    EXPECT_EQ(other->position(), QPoint(560, 520));
}

TEST_F(OtherScreenPlaceTest, KeepsItsPlaceAsItMoves)
{
    open();
    other->setPosition(40, 30);
    other->resize(420, 380);
    settle(other);
    EXPECT_EQ(machine.screen(1)->keptPlace(), QRect(40, 30, 420, 380 - qRound(other->property("barsHeight").toReal())));
}

TEST_F(OtherScreenPlaceTest, OpensMaximisedWhenItWasLeftSo)
{
    machine.screen(1)->setMaximized(true);
    open();
    EXPECT_EQ(other->visibility(), QWindow::Maximized);
    // Hidden, it still was
    other->close();
    settle(window);
    EXPECT_TRUE(machine.screen(1)->maximized());
}
