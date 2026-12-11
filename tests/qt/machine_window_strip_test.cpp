/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the device strip in the machine's window, on a fake
 *          machine with fixed devices, offscreen: the foot and the
 *          full-screen bar, dropped files, the strip's menus with the
 *          guest's keys, and the mute command's keys.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "qt_quick_sound.hpp"
#include "qt_quick_staticdevices.hpp"

#include <QMimeData>
#include <QSignalSpy>

using namespace machineui;

namespace {

QVariantMap
disk(const char *file, const char *state)
{
    return {
        { QStringLiteral("text"),  QString::fromLatin1(file)                        },
        { QStringLiteral("file"),  QStringLiteral("/i/%1").arg(QLatin1String(file)) },
        { QStringLiteral("state"), QString::fromLatin1(state)                       }
    };
}

/* A floppy drive with the first of two disks, a CD drive that asks for
   its images, the sound and the picture's size */
QVariantList
machineRows()
{
    const QVariantMap insert {
        { QStringLiteral("id"),   QStringLiteral("insert")                 },
        { QStringLiteral("text"), QStringLiteral("Insert an image…") },
        { QStringLiteral("ask"),  QStringLiteral("open")                   }
    };
    const QVariantList eject {
        QVariantMap { { QStringLiteral("id"), QStringLiteral("eject") }, { QStringLiteral("text"), QStringLiteral("Eject") } }
    };
    return {
        QVariantMap { { QStringLiteral("id"), QStringLiteral("floppy:0") },
                     { QStringLiteral("kind"), QStringLiteral("floppy") },
                     { QStringLiteral("place"), Devices::Drive },
                     { QStringLiteral("label"), QStringLiteral("A:") },
                     { QStringLiteral("title"), QStringLiteral("A: Floppy") },
                     { QStringLiteral("image"), QStringLiteral("Disk 1 of 2") },
                     { QStringLiteral("light"), Devices::Idle },
                     { QStringLiteral("accepts"), QStringList { QStringLiteral("*.img") } },
                     { QStringLiteral("menu"), eject },
                     { QStringLiteral("opens"), Devices::BySet },
                     { QStringLiteral("diskSet"), QVariantMap { { QStringLiteral("name"), QStringLiteral("Game") }, { QStringLiteral("at"), 0 }, { QStringLiteral("hasNext"), true }, { QStringLiteral("disks"), QVariantList { disk("ONE.IMG", "in"), disk("TWO.IMG", "next") } } } } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("cd:0") },
                     { QStringLiteral("kind"), QStringLiteral("cd") },
                     { QStringLiteral("place"), Devices::Drive },
                     { QStringLiteral("label"), QStringLiteral("D:") },
                     { QStringLiteral("title"), QStringLiteral("D: CD-ROM") },
                     { QStringLiteral("image"), QStringLiteral("WIN98SE") },
                     { QStringLiteral("light"), Devices::Idle },
                     { QStringLiteral("accepts"), QStringList { QStringLiteral("*.iso") } },
                     { QStringLiteral("menu"), QVariantList { insert, eject.first() } } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("sound") },
                     { QStringLiteral("kind"), QStringLiteral("sound") },
                     { QStringLiteral("place"), Devices::Audio },
                     { QStringLiteral("iconName"), QStringLiteral("volume") },
                     { QStringLiteral("title"), QStringLiteral("Sound") },
                     { QStringLiteral("opens"), Devices::BySound } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("screen") },
                     { QStringLiteral("kind"), QStringLiteral("screen") },
                     { QStringLiteral("place"), Devices::Screen },
                     { QStringLiteral("label"), QStringLiteral("640 × 480 · 60 Hz") } }
    };
}

/* Drops files on the window at a point, as a file manager does */
bool
dropFiles(QQuickWindow *window, const QPoint &at, const QList<QUrl> &files)
{
    QMimeData data;
    data.setUrls(files);
    QDragEnterEvent enter(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &enter);
    QDragMoveEvent move(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &move);
    QDropEvent drop(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &drop);
    return drop.isAccepted();
}

/* The item that has the keys is in an item made from a QML type, such as
   MachineBar */
bool
holdsKeys(QQuickWindow *window, const char *type)
{
    for (const QQuickItem *item = window->activeFocusItem(); item; item = item->parentItem())
        if (QByteArray(item->metaObject()->className()).startsWith(type))
            return true;
    return false;
}

class MachineWindowStrip : public ::testing::Test {
protected:
    void SetUp() override
    {
        devices.setList(machineRows());
        devices.setSound(&sound);
        machine.deviceList = &devices;
        machine.shortcuts.insert(QStringLiteral("mute"), QStringLiteral("Ctrl Shift M"));
        object = create(engine, "MachineWindow {}\n", {
                                                          { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                          { "productName", QStringLiteral("Beigebox")               }
        });
        window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        window->show();
        window->requestActivate();
        settle(window);
    }

    void TearDown() override
    {
        object.reset();
        EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
    }

    QStringList texts()
    {
        settle(window);
        return shownTexts(window);
    }

    /* Whether the text is gone, once a closing popup has faded */
    bool gone(const QString &text) { return machineui::gone(window, text); }

    Complaints               collecting;
    FakeMachine              machine;
    StaticDevices            devices;
    Sound                    sound;
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
    QQuickWindow            *window = nullptr;
};

}

/* Ctrl Alt M moves the keyboard to the top bar in a plain window too: its
   gap says what Tab and Esc do, Tab goes on into the strip, and Esc gives
   the keys back to the machine */
TEST_F(MachineWindowStrip, TheBarsKeyMovesTheKeyboardToTheBarInAWindow)
{
    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    texts();
    ASSERT_TRUE(holdsKeys(window, "MachineBar"));
    QStringList shown = texts();
    for (const char *text : { "Tab", "goes on, into the strip", "Esc", "back to the machine" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << ": " << shown.join(", ").toStdString();
    QTest::keyClick(window, Qt::Key_X);
    EXPECT_FALSE(machine.recorded.keys.contains(Qt::Key_X));

    for (int step = 0; step < 20 && !holdsKeys(window, "DeviceStrip"); step++)
        QTest::keyClick(window, Qt::Key_Tab);
    EXPECT_TRUE(holdsKeys(window, "DeviceStrip"));
    EXPECT_TRUE(texts().contains("back to the machine"));

    QTest::keyClick(window, Qt::Key_Escape);
    texts();
    EXPECT_FALSE(texts().contains("back to the machine"));
    QTest::keyClick(window, Qt::Key_Y);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Y));
}

TEST_F(MachineWindowStrip, TheFootShowsTheMachinesDevices)
{
    const QStringList shown = texts();
    for (const char *text : { "A: Disk 1 of 2", "Next disk", "D: WIN98SE", "640 × 480 · 60 Hz" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << ": " << shown.join(", ").toStdString();
}

TEST_F(MachineWindowStrip, AFileDroppedOnTheScreenGoesInADrive)
{
    QSignalSpy inserted(&devices, &StaticDevices::inserted);

    EXPECT_TRUE(dropFiles(window, QPoint(window->width() / 2, window->height() / 2), { QUrl::fromLocalFile("/i/game.iso") }));

    ASSERT_EQ(inserted.count(), 1);
    EXPECT_EQ(inserted.at(0).at(0).toInt(), 1);
    EXPECT_EQ(inserted.at(0).at(1).toString(), QStringLiteral("/i/game.iso"));
}

TEST_F(MachineWindowStrip, AnOpenStripMenuKeepsTheKeysFromTheGuest)
{
    ASSERT_TRUE(clickText(window, QStringLiteral("D: WIN98SE")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Eject")));

    QTest::keyClick(window, Qt::Key_X);
    EXPECT_FALSE(machine.recorded.keys.contains(Qt::Key_X));

    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_TRUE(gone(QStringLiteral("Eject")));
    QTest::keyClick(window, Qt::Key_Y);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Y));
}

TEST_F(MachineWindowStrip, FullScreenClosesTheStripsMenu)
{
    ASSERT_TRUE(clickText(window, QStringLiteral("D: WIN98SE")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Eject")));

    machine.setFullScreen(true);

    EXPECT_TRUE(gone(QStringLiteral("Eject")));
}

TEST_F(MachineWindowStrip, HidingClosesTheStripsMenu)
{
    ASSERT_TRUE(clickText(window, QStringLiteral("D: WIN98SE")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Eject")));

    window->hide();
    settle(window);
    window->show();

    EXPECT_TRUE(gone(QStringLiteral("Eject")));
}

TEST_F(MachineWindowStrip, CtrlPageDownGoesToTheGuestBesideNextDisk)
{
    QSignalSpy invoked(&devices, &StaticDevices::invoked);

    QTest::keyClick(window, Qt::Key_PageDown, Qt::ControlModifier);

    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_PageDown));
    EXPECT_EQ(invoked.count(), 0);
}

TEST_F(MachineWindowStrip, TheSoundPanelShowsTheMuteCommandsKeys)
{
    ASSERT_TRUE(clickIcon(window, QStringLiteral("volume")));

    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains(QStringLiteral("Ctrl Shift M"))) << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains(QStringLiteral("Ctrl M")));
}

TEST_F(MachineWindowStrip, TheFullScreenBarShowsTheSetAndEveryDevice)
{
    machine.setFullScreen(true);
    emit              machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    const QStringList shown = texts();
    for (const char *text : { "A: Disk 1 of 2", "Next disk", "Devices" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << ": " << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains(QStringLiteral("D: WIN98SE")));

    ASSERT_TRUE(clickText(window, QStringLiteral("Devices")));
    QQuickItem *title  = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("D: CD-ROM")));
    QQuickItem *button = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("Devices")));
    ASSERT_NE(title, nullptr);
    ASSERT_NE(button, nullptr);
    // Under the bar, which is at the top
    EXPECT_GT(title->mapToScene({}).y(), button->mapToScene({}).y());
}

/* With the strip hidden, More reaches the drives: Devices opens the same
   All devices list as the full-screen bar, under the bar, and a drive's
   menu from it */
/* A device's "Change hardware…" opens Hardware at its part, once,
   though the full-screen bar has a strip of its own */
TEST_F(MachineWindowStrip, ADevicesHardwareEntryOpensHardwareAtItsPart)
{
    QSignalSpy hardware(&machine, &Machine::hardwareRequested);
    emit devices.hardwareWanted(QStringLiteral("network"));
    ASSERT_EQ(hardware.count(), 1);
    ASSERT_EQ(hardware.at(0).size(), 1);
    EXPECT_EQ(hardware.at(0).at(0).toString(), QStringLiteral("network"));
}

TEST_F(MachineWindowStrip, MoreReachesEveryDeviceWhileTheStripIsHidden)
{
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    EXPECT_FALSE(findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Devices"))));
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(gone(QStringLiteral("Change hardware…")));

    machine.setStripShown(false);
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    // The menu settles before its item is clicked, as a hand would wait
    ASSERT_TRUE(texts().contains(QStringLiteral("Devices")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Devices")));
    QQuickItem *title = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("D: CD-ROM")));
    QQuickItem *more  = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("All devices")));
    ASSERT_NE(title, nullptr) << texts().join(", ").toStdString();
    ASSERT_NE(more, nullptr);
    EXPECT_GT(title->mapToScene({}).y(), 0);

    ASSERT_TRUE(clickText(window, QStringLiteral("D: CD-ROM")));
    QQuickItem *eject = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Eject")));
    ASSERT_NE(eject, nullptr) << texts().join(", ").toStdString();
    EXPECT_GT(eject->mapToScene({}).y(), 0);
}

/* A drive's chooser keeps the keys while it is up, and they go back to the
   guest once it goes, as with the old window's file dialog */
TEST_F(MachineWindowStrip, TheKeysGoBackToTheGuestAfterTheChooser)
{
    QQuickItem *picker = findItem(window->contentItem(), [](const QQuickItem *item) { return item->property("systemChoosers").isValid(); });
    ASSERT_NE(picker, nullptr);
    picker->setProperty("systemChoosers", false);

    ASSERT_TRUE(clickText(window, QStringLiteral("D: WIN98SE")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Insert an image…")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Insert an image…")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Type the file's path."))) << texts().join(", ").toStdString();
    // Titled after the act, without the dots
    EXPECT_TRUE(texts().contains(QStringLiteral("Insert an image")));
    QTest::keyClick(window, Qt::Key_X);
    EXPECT_FALSE(machine.recorded.keys.contains(Qt::Key_X));

    ASSERT_TRUE(clickText(window, QStringLiteral("Cancel")));
    EXPECT_TRUE(gone(QStringLiteral("Type the file's path.")));
    QTest::keyClick(window, Qt::Key_Y);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Y));
}

/* With nothing to start from the foot's middle says so, and its link
   opens the chooser of the drive offered, as that drive's Insert an
   image… does; once the machine restarted from a drive, it says that */
TEST_F(MachineWindowStrip, NothingToStartFromOffersAnInstallDisc)
{
    QQuickItem *picker = findItem(window->contentItem(), [](const QQuickItem *item) { return item->property("systemChoosers").isValid(); });
    ASSERT_NE(picker, nullptr);
    picker->setProperty("systemChoosers", false);
    EXPECT_FALSE(texts().contains(QStringLiteral("Nothing to start from.")));

    devices.showStart(1, {});
    ASSERT_TRUE(texts().contains(QStringLiteral("Nothing to start from."))) << texts().join(", ").toStdString();
    ASSERT_TRUE(clickText(window, QStringLiteral("Insert an install disc")));
    EXPECT_TRUE(texts().contains(QStringLiteral("Type the file's path."))) << texts().join(", ").toStdString();
    EXPECT_TRUE(texts().contains(QStringLiteral("Insert an image")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Cancel")));
    EXPECT_TRUE(gone(QStringLiteral("Type the file's path.")));

    devices.showStart(-1, QStringLiteral("D:"));
    EXPECT_FALSE(texts().contains(QStringLiteral("Nothing to start from.")));
    EXPECT_TRUE(texts().contains(QStringLiteral("Restarted to start from D:"))) << texts().join(", ").toStdString();
}

/* The Library's Insert an image… for a running machine: its window opens
   the drive's own chooser, or puts in the image given */
TEST_F(MachineWindowStrip, TheLibrarysInsertAnImageOpensTheDrivesChooser)
{
    QQuickItem *picker = findItem(window->contentItem(), [](const QQuickItem *item) { return item->property("systemChoosers").isValid(); });
    ASSERT_NE(picker, nullptr);
    picker->setProperty("systemChoosers", false);

    emit machine.imageAsked(QStringLiteral("cd:0"), QString());
    EXPECT_TRUE(texts().contains(QStringLiteral("Type the file's path."))) << texts().join(", ").toStdString();
    EXPECT_TRUE(texts().contains(QStringLiteral("Insert an image")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Cancel")));
    EXPECT_TRUE(gone(QStringLiteral("Type the file's path.")));

    QSignalSpy inserted(&devices, &StaticDevices::inserted);
    emit machine.imageAsked(QStringLiteral("cd:0"), QStringLiteral("/discs/b.iso"));
    ASSERT_EQ(inserted.count(), 1);
    EXPECT_EQ(inserted.first().value(0).toInt(), 1);
    EXPECT_EQ(inserted.first().value(1).toString(), QStringLiteral("/discs/b.iso"));
}

/* The strip makes room for nothing to start from, folding its devices
   where it must, even in a narrow window */
TEST_F(MachineWindowStrip, NothingToStartFromHasRoomInANarrowWindow)
{
    QVariantList rows = machineRows();
    for (int i = 0; i < 6; i++)
        rows.insert(2, QVariantMap { { QStringLiteral("id"), QStringLiteral("usb:%1").arg(i) },
                                     { QStringLiteral("kind"), QStringLiteral("usb") },
                                     { QStringLiteral("place"), Devices::Port },
                                     { QStringLiteral("label"), QStringLiteral("USB %1: Empty").arg(i + 1) },
                                     { QStringLiteral("title"), QStringLiteral("USB port %1").arg(i + 1) } });
    devices.setList(rows);
    window->resize(640, 520);
    devices.showStart(1, {});
    EXPECT_TRUE(texts().contains(QStringLiteral("Nothing to start from."))) << texts().join(", ").toStdString();
}

TEST_F(MachineWindowStrip, ANoticeFromTheDevicesLeavesTheKeysWithTheGuest)
{
    devices.tell(QStringLiteral("That image is not one this drive reads."));
    ASSERT_TRUE(texts().contains(QStringLiteral("That image is not one this drive reads.")));

    QTest::keyClick(window, Qt::Key_Z);

    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Z));
}
