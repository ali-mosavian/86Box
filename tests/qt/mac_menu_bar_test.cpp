/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a machine window's macOS menu bar (MacMenuBar) as
 *          NativeEntryMenu builds it for the system: the menus in the
 *          Mac's order, every line with its keys, picks that reach the
 *          window and the devices, choices as submenus, and lines made
 *          again only when what they show changes. Qt draws it in no
 *          system's bar here, so the menus are read as built.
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

#include <QQuickItem>
#include <QRegularExpression>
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

QVariantMap
entry(const char *id, const char *text)
{
    return {
        { QStringLiteral("id"),   QString::fromLatin1(id) },
        { QStringLiteral("text"), QString::fromUtf8(text) }
    };
}

/* A floppy drive with the first of two disks, a CD drive, a hard disk
   bus a click opens Hardware for, and the sound */
QVariantList
machineRows()
{
    return {
        QVariantMap { { QStringLiteral("id"), QStringLiteral("floppy:0") },
                     { QStringLiteral("place"), Devices::Drive },
                     { QStringLiteral("title"), QStringLiteral("A: Floppy") },
                     { QStringLiteral("image"), QStringLiteral("Disk 1 of 2") },
                     { QStringLiteral("light"), Devices::Idle },
                     { QStringLiteral("menu"), QVariantList { entry("eject", "Eject") } },
                     { QStringLiteral("opens"), Devices::BySet },
                     { QStringLiteral("diskSet"), QVariantMap { { QStringLiteral("name"), QStringLiteral("Game") }, { QStringLiteral("at"), 0 }, { QStringLiteral("hasNext"), true }, { QStringLiteral("disks"), QVariantList { disk("ONE.IMG", "in"), disk("TWO.IMG", "next") } } } } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("cd:0") },
                     { QStringLiteral("place"), Devices::Drive },
                     { QStringLiteral("title"), QStringLiteral("D: CD-ROM") },
                     { QStringLiteral("image"), QStringLiteral("WIN98SE") },
                     { QStringLiteral("light"), Devices::Idle },
                     { QStringLiteral("menu"), QVariantList { entry("insert", "Insert a disc image…"), entry("eject", "Eject") } } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("hdd:ide") },
                     { QStringLiteral("place"), Devices::Disk },
                     { QStringLiteral("title"), QStringLiteral("IDE hard disks") },
                     { QStringLiteral("detail"), QStringLiteral("win98.vhd · 8 GB") },
                     { QStringLiteral("menu"), QVariantList { entry("hardware", "Open Hardware at the hard disks") } },
                     { QStringLiteral("opens"), Devices::ByFirstEntry } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("sound") },
                     { QStringLiteral("place"), Devices::Audio },
                     { QStringLiteral("title"), QStringLiteral("Sound") },
                     { QStringLiteral("opens"), Devices::BySound } }
    };
}

/* The bar, with ways to read its menus by their titles' paths, such as
   ["Devices", "A: Floppy"], as the system shows them: a submenu's title
   and ›, a separator as -, a line's text with [x] when ticked, (off) when
   greyed, and its keys */
const QByteArray bar = R"qml(
MacMenuBar {
    function menuOf(path) {
        let menu = null
        for (let i = 0; i < count; i++) {
            if (menuAt(i).title === path[0])
                menu = menuAt(i)
        }
        for (const title of path.slice(1)) {
            let found = null
            for (let i = 0; menu && i < menu.count; i++) {
                const item = menu.itemAt(i)
                if (item.subMenu && item.subMenu.title.startsWith(title))
                    found = item.subMenu
            }
            menu = found
        }
        return menu
    }

    function lines(path) {
        const menu = menuOf(path)
        const result = []
        for (let i = 0; menu && i < menu.count; i++) {
            const item = menu.itemAt(i)
            if (item.subMenu)
                result.push(item.subMenu.title + " ›" + (item.subMenu.enabled ? "" : " (off)"))
            else if (!item.action)
                result.push("-")
            else
                result.push(item.action.text + (item.action.checked ? " [x]" : "") + (item.action.enabled ? "" : " (off)")
                            + (String(item.action.shortcut) !== "" ? " " + String(item.action.shortcut) : ""))
        }
        return result
    }

    function lineOf(path, text) {
        const menu = menuOf(path)
        for (let i = 0; menu && i < menu.count; i++) {
            const item = menu.itemAt(i)
            if (item.action && item.action.text === text)
                return item
        }
        return null
    }

    function pick(path, text) {
        const item = lineOf(path, text)
        if (item)
            item.action.trigger()
        return item !== null
    }

    // Every line of every menu, by its text
    function allLines(menu) {
        let result = []
        for (let i = 0; i < (menu ? menu.count : count); i++) {
            const item = menu ? menu.itemAt(i) : null
            if (!menu)
                result = result.concat(allLines(menuAt(i)))
            else if (item.subMenu)
                result = result.concat([item.subMenu.title]).concat(allLines(item.subMenu))
            else if (item.action)
                result.push(item.action.text)
        }
        return result
    }

    function titles() {
        const result = []
        for (let i = 0; i < count; i++)
            result.push(menuAt(i).title)
        return result
    }
}
)qml";

class MacMenuBarTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        devices.setList(machineRows());
        devices.setSound(&sound);
        machine.deviceList = &devices;
        machine.sequences  = {
            { QStringLiteral("pause"),             QStringLiteral("Ctrl+Shift+P")   },
            { QStringLiteral("send_ctrl_alt_del"), QStringLiteral("Ctrl+F12")       },
            { QStringLiteral("fullscreen"),        QStringLiteral("Ctrl+Alt+PgUp")  },
            { QStringLiteral("hard_reset"),        QStringLiteral("Ctrl+Shift+F12") },
            { QStringLiteral("mute"),              QStringLiteral("Ctrl+Shift+M")   }
        };
        object = create(engine, bar, {
                                         { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                         { "productName", QStringLiteral("Beigebox")               }
        });
        ASSERT_NE(object, nullptr);
    }

    void TearDown() override
    {
        object.reset();
        EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
    }

    /* A call to one of the bar's ways, once the menus have caught up */
    QVariant call(const char *name, const QVariant &path, const QVariant &text = {})
    {
        QCoreApplication::processEvents();
        QVariant result;
        if (text.isValid())
            QMetaObject::invokeMethod(object.get(), name, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, path), Q_ARG(QVariant, text));
        else
            QMetaObject::invokeMethod(object.get(), name, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, path));
        return result;
    }

    QStringList lines(const QStringList &path) { return call("lines", path).toStringList(); }
    bool        pick(const QStringList &path, const QString &text) { return call("pick", path, text).toBool(); }
    QObject    *lineOf(const QStringList &path, const QString &text) { return call("lineOf", path, text).value<QObject *>(); }

    Complaints               collecting;
    FakeMachine              machine;
    StaticDevices            devices;
    Sound                    sound;
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
};

}

TEST_F(MacMenuBarTest, TheMenusComeInTheMacsOrder)
{
    QVariant titles;
    QMetaObject::invokeMethod(object.get(), "titles", Q_RETURN_ARG(QVariant, titles));
    EXPECT_EQ(titles.toStringList().join(", "), "Machine, View, Devices, Tools, Window, Help");
}

/* Every command of the top bar, with the keys the user set; Close has the
   Mac's own */
TEST_F(MacMenuBarTest, MachineHoldsTheBarsCommandsWithTheirKeys)
{
    EXPECT_EQ(lines({ "Machine" }), QStringList({ "Pause Ctrl+Shift+P", "Ctrl+Alt+Del Ctrl+F12", "Send keys ›", "Take a screenshot", "Fast forward", "Power ›", "-", "Change hardware…", "Open its folder", "-", "Back to the library", "Close Ctrl+W" }));
    EXPECT_EQ(lines({ "Machine", "Power" }), QStringList({ "Shut down", "Restart Ctrl+Shift+F12", "-", "Turn off now" }));
}

TEST_F(MacMenuBarTest, APickRunsTheWindowsCommand)
{
    QSignalSpy commanded(object.get(), SIGNAL(commanded(QString)));
    ASSERT_TRUE(pick({ "Machine" }, "Pause"));
    ASSERT_TRUE(pick({ "Machine", "Power" }, "Restart"));
    ASSERT_TRUE(pick({ "Machine" }, "Close"));
    ASSERT_EQ(commanded.size(), 3);
    EXPECT_EQ(commanded.at(0).at(0).toString(), "pause");
    EXPECT_EQ(commanded.at(1).at(0).toString(), "hard_reset");
    EXPECT_EQ(commanded.at(2).at(0).toString(), "exit");
}

TEST_F(MacMenuBarTest, PauseReadsResumeWhilePaused)
{
    machine.setPaused(true);
    EXPECT_TRUE(lines({ "Machine" }).contains("Resume Ctrl+Shift+P"));
}

/* The system ticks a line as it is picked; the tick says what the machine
   does, which only it changes */
TEST_F(MacMenuBarTest, ATickFollowsTheMachineNotThePick)
{
    ASSERT_TRUE(pick({ "Machine" }, "Fast forward"));
    EXPECT_TRUE(lines({ "Machine" }).contains("Fast forward"));
    machine.setFastForward(true);
    EXPECT_TRUE(lines({ "Machine" }).contains("Fast forward [x]"));
}

/* The device list's groups, each row with what is in it; a set's drive
   offers the next disk first */
TEST_F(MacMenuBarTest, DevicesListsTheGroupsWithWhatIsInThem)
{
    EXPECT_EQ(lines({ "Devices" }), QStringList({ "Drives (off)", "A: Floppy — Disk 1 of 2 ›", "D: CD-ROM — WIN98SE ›", "Hard disks (off)", "IDE hard disks — win98.vhd · 8 GB", "-", "Sound — 100% ›", "Mouse and keyboard ›" }));
    EXPECT_EQ(lines({ "Devices", "A: Floppy" }), QStringList({ "Next disk — Disk 2 of 2, TWO.IMG", "Disks in this set — 2 ›", "-", "Eject" }));
    EXPECT_EQ(lines({ "Devices", "A: Floppy", "Disks in this set" }), QStringList({ "ONE.IMG [x]", "TWO.IMG" }));
}

/* A device's line is picked as in the strip, for its row */
TEST_F(MacMenuBarTest, ADevicesPickGoesToItsRow)
{
    QSignalSpy picked(object.get(), SIGNAL(devicePicked(int, QVariant, QVariant)));
    ASSERT_TRUE(pick({ "Devices", "D: CD-ROM" }, "Insert a disc image…"));
    ASSERT_TRUE(pick({ "Devices", "A: Floppy" }, "Next disk — Disk 2 of 2, TWO.IMG"));
    ASSERT_TRUE(pick({ "Devices" }, "IDE hard disks — win98.vhd · 8 GB"));
    ASSERT_EQ(picked.size(), 3);
    EXPECT_EQ(picked.at(0).at(0).toInt(), 1);
    EXPECT_EQ(picked.at(0).at(1).toMap().value("id").toString(), "insert");
    EXPECT_EQ(picked.at(1).at(0).toInt(), 0);
    EXPECT_EQ(picked.at(1).at(1).toMap().value("id").toString(), "nextDisk");
    EXPECT_EQ(picked.at(2).at(0).toInt(), 2);
    EXPECT_EQ(picked.at(2).at(1).toMap().value("id").toString(), "hardware");
}

/* A list in a line, such as the MIDI output, is a submenu of one-of-a-set
   lines in the system's menus */
TEST_F(MacMenuBarTest, AChoiceIsASubmenuOfOneOfASet)
{
    sound.setMidiDevices({ QStringLiteral("None"), QStringLiteral("FluidSynth") });
    sound.setMidiDevice(1);
    EXPECT_EQ(lines({ "Devices", "Sound", "Device" }), QStringList({ "None", "FluidSynth [x]" }));
    ASSERT_TRUE(pick({ "Devices", "Sound", "Device" }, "None"));
    EXPECT_EQ(sound.midiDevice(), 0);
}

/* A light coming and going leaves the lines as they are, open or not, as
   does a change the lines do not show, such as a hard disk's image beside
   its detail; what is in a drive makes them again */
TEST_F(MacMenuBarTest, LinesAreMadeAgainOnlyWhenWhatTheyShowChanges)
{
    QObject *eject = lineOf({ "Devices", "D: CD-ROM" }, "Eject");
    ASSERT_NE(eject, nullptr);
    devices.change(1, {
                          { QStringLiteral("light"), Devices::Reading }
    });
    EXPECT_EQ(lineOf({ "Devices", "D: CD-ROM" }, "Eject"), eject);
    devices.change(2, {
                          { QStringLiteral("image"), QStringLiteral("win98.vhd") }
    });
    EXPECT_EQ(lineOf({ "Devices", "D: CD-ROM" }, "Eject"), eject);
    devices.change(1, {
                          { QStringLiteral("image"), QStringLiteral("DRIVERS") }
    });
    EXPECT_TRUE(lines({ "Devices" }).contains("D: CD-ROM — DRIVERS ›"));
}

/* About and Preferences… move to the application menu by their names; the
   system gets the Window and Help menus */
TEST_F(MacMenuBarTest, HelpHoldsWhatTheApplicationMenuTakes)
{
    EXPECT_EQ(lines({ "Help" }), QStringList({ "Check for updates…", "About Beigebox", "Preferences…" }));
    const QObject *roles = object->property("roles").value<QObject *>();
    ASSERT_NE(roles, nullptr);
    EXPECT_EQ(roles->property("windowMenu").toString(), "Window");
    EXPECT_EQ(roles->property("helpMenu").toString(), "Help");
}

/* macOS's Qt moves a line to the application menu by the words it starts
   with: About and Preferences… are meant to go, and no other line may,
   such as a full screen line taken for Quit */
TEST_F(MacMenuBarTest, OnlyAboutAndPreferencesGoToTheApplicationMenu)
{
    machine.setFullScreen(true);
    sound.setMidiDevices({ QStringLiteral("None"), QStringLiteral("FluidSynth") });
    QCoreApplication::processEvents();
    QVariant all;
    QMetaObject::invokeMethod(object.get(), "allLines", Q_RETURN_ARG(QVariant, all), Q_ARG(QVariant, QVariant()));
    const QRegularExpression taken(QStringLiteral("^(about|config|preference|options|setting|setup|quit|exit)|about$"),
                                   QRegularExpression::CaseInsensitiveOption);
    QStringList              moved;
    for (const QString &line : all.toStringList())
        if (taken.match(line).hasMatch())
            moved << line;
    EXPECT_EQ(moved, QStringList({ "About Beigebox", "Preferences…" })) << all.toStringList().join(", ").toStdString();
}

/* Qt draws the system's line for a submenu put in from code only when the
   submenu's title changes, and Qt 6.9 leaves it empty and without its menu
   otherwise: so a submenu comes in untitled and takes its title in place */
TEST(NativeEntryMenu, ASubmenuTakesItsTitleInItsMenu)
{
    Complaints collecting;
    QQmlEngine engine;
    auto       menu = create(engine, R"qml(
NativeEntryMenu {
    id: menu
    // A submenu's title as it came in
    property var titlesComingIn: []

    Connections {
        target: menu.contentModel
        function onCountChanged() {
            const item = menu.itemAt(menu.count - 1)
            if (item && item.subMenu)
                menu.titlesComingIn.push(item.subMenu.title)
        }
    }

    entries: [{ "kind": "submenu", "text": "Send keys", "entries": [{ "text": "Ctrl+Alt+Esc" }] }]
}
)qml");
    ASSERT_NE(menu, nullptr);
    QCoreApplication::processEvents();

    EXPECT_EQ(menu->property("titlesComingIn").toStringList(), QStringList({ QString() }));
    QQuickItem *item = nullptr;
    QMetaObject::invokeMethod(menu.get(), "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 0));
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(item->property("subMenu").value<QObject *>()->property("title").toString(), QStringLiteral("Send keys"));
    menu.reset();
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

/* Qt makes the system's line as a line comes into its menu, and a line
   that has no action then is one whose pick runs nothing: each line comes
   in with its action */
TEST(NativeEntryMenu, ALineComesInWithItsAction)
{
    Complaints collecting;
    QQmlEngine engine;
    auto       menu = create(engine, R"qml(
NativeEntryMenu {
    id: menu
    // Whether each line had its action as it came in
    property var actionsComingIn: []

    Connections {
        target: menu.contentModel
        function onCountChanged() {
            const item = menu.itemAt(menu.count - 1)
            if (item && !item.subMenu)
                menu.actionsComingIn.push(item.action ? "with" : "without")
        }
    }

    entries: [{ "text": "Pause" }, { "kind": "check", "text": "Fast forward" }]
}
)qml");
    ASSERT_NE(menu, nullptr);
    QCoreApplication::processEvents();

    EXPECT_EQ(menu->property("actionsComingIn").toStringList(), QStringList({ "with", "with" }));
    menu.reset();
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}
