/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Library window's machine states, commands, search
 *          and window settings, driven offscreen against a fake Library.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_library.hpp"
#include "fake_updates.hpp"
#include "menu_bar_reader.hpp"
#include "qstring_print.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_romset.hpp"
#include "qt_quick_shortcuts.hpp"
#include "qt_quick_textsearch.hpp"
#include "quick_test_items.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QImage>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <memory>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c */
extern "C" {
int color_scheme = 0;
}

using namespace quicktest;

namespace {

/* What the QML engine and Qt complained about while a test ran */
QStringList complaints;

void
collectMessages(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if ((type != QtDebugMsg) && (type != QtInfoMsg))
        complaints << message;
}

/* A ROM set that is ready */
class ReadyRoms final : public RomSet {
public:
    ReadyRoms() { setState(Ready); }

    void get() override { }
    void useFolder(const QUrl &) override { }
};

/* The texts the popups open over a window show */
QStringList
popupTexts(QQuickWindow *window)
{
    QStringList texts;
    for (QQuickItem *item : window->contentItem()->childItems())
        if (item->inherits("QQuickOverlay"))
            texts << shownTexts(item);
    return texts;
}

/* The rows of the open palette, or null */
QQuickItem *
paletteList(QQuickWindow *window)
{
    for (QQuickItem *item : window->contentItem()->childItems())
        if (item->inherits("QQuickOverlay"))
            return findItem(item, [](const QQuickItem *found) { return found->inherits("QQuickListView"); });
    return nullptr;
}

/* The machines the open palette lists, by id, as many as it finds */
QStringList
paletteMachines(QQuickWindow *window)
{
    QStringList       ids;
    const QQuickItem *list = paletteList(window);
    if (!list)
        return ids;
    QVariant model = list->property("model");
    /* QML hands its arrays over as script values */
    if (model.metaType() == QMetaType::fromType<QJSValue>())
        model = model.value<QJSValue>().toVariant();
    for (const QVariant &entry : model.toList())
        if (entry.toMap().value("kind") == QStringLiteral("machine"))
            ids << entry.toMap().value("id").toString();
    return ids;
}

/* The item of the open menu that shows the text, or null */
QQuickItem *
menuItem(QQuickWindow *window, const QString &text)
{
    return findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", text));
}

/* The first visible item made from a QML type, or null */
QQuickItem *
typeItem(QQuickWindow *window, const char *type)
{
    const QByteArray name(type);
    return findItem(window->contentItem(), [&name](const QQuickItem *item) {
        return QByteArray(item->metaObject()->className()).startsWith(name + "_QMLTYPE");
    });
}

/* The visible items made from a QML type, in the order they are laid out */
QList<QQuickItem *>
typeItems(QQuickItem *within, const char *type)
{
    const QByteArray name(type);
    return findItems(within, [&name](const QQuickItem *item) {
        return item->isVisible() && QByteArray(item->metaObject()->className()).startsWith(name + "_QMLTYPE");
    });
}

/* Types text into the window, a key at a time */
void
typeKeys(QQuickWindow *window, const QString &text)
{
    for (const QChar character : text)
        QTest::keyClick(window, character.toLatin1());
}

/* Which of the machines named the window shows */
QStringList
machinesShown(QQuickWindow *window, const QStringList &names)
{
    QStringList       shown;
    const QStringList texts = shownTexts(window);
    for (const QString &name : names)
        if (texts.contains(name))
            shown << name;
    return shown;
}

class LibraryWindow : public ::testing::Test {
protected:
    void SetUp() override
    {
        complaints.clear();
        previous     = qInstallMessageHandler(collectMessages);
        color_scheme = ColorSchemeSetting::Light;
    }

    void TearDown() override
    {
        qInstallMessageHandler(previous);
        color_scheme = ColorSchemeSetting::System;
    }

    /* Opens the Library window on the library, laid out, drawn and active */
    QQuickWindow *open()
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\nLibraryWindow {}\n", QUrl(QStringLiteral("qrc:/test.qml")));
        /* Qt 6.4 crashes making a component that has errors */
        if (component.isError()) {
            ADD_FAILURE() << qPrintable(component.errorString());
            return nullptr;
        }
        QVariantMap properties {
            { "library", QVariant::fromValue<QObject *>(&library) },
            { "romSet",  QVariant::fromValue<QObject *>(&roms)    },
        };
        properties.insert(more);
        object.reset(component.createWithInitialProperties(properties));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        if (!window) {
            ADD_FAILURE() << qPrintable(component.errorString());
            return nullptr;
        }
        window->requestActivate();
        settle(window);
        return window;
    }

    /* Right-clicks the machine's row and waits for its menu */
    bool openMenu(QQuickWindow *window, const QString &name)
    {
        if (!clickItem(window, textItem(window->contentItem(), name), Qt::RightButton))
            return false;
        settle(window);
        return !popupTexts(window).isEmpty();
    }

    /* Picks an item of a machine's menu, which must be on, and waits for
       the menu to go; of the menu open if no machine is named */
    void pick(QQuickWindow *window, const QString &name, const QString &item)
    {
        if (!name.isEmpty()) {
            ASSERT_TRUE(openMenu(window, name)) << qPrintable(name);
        }
        QQuickItem *found = menuItem(window, item);
        ASSERT_NE(found, nullptr) << qPrintable(item);
        ASSERT_TRUE(found->isEnabled()) << qPrintable(item);
        clickItem(window, found);
        EXPECT_TRUE(QTest::qWaitFor([&] { return !menuItem(window, item); }, 2000));
    }

    /* Clicks the button of the open dialog that shows the text, and waits
       for the dialog to go */
    void answer(QQuickWindow *window, const QString &text)
    {
        ASSERT_TRUE(clickText(window, text)) << qPrintable(text);
        EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    }

    /* Closes what popup is open with Escape */
    void escape(QQuickWindow *window)
    {
        QTest::keyClick(window, Qt::Key_Escape);
        EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    }

    /* Types words into the command palette; what it shows, then closes it */
    QStringList palette(QQuickWindow *window, const char *words)
    {
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        for (const char *key = words; *key; key++)
            QTest::keyClick(window, *key);
        settle(window);
        const QStringList texts = popupTexts(window);
        escape(window);
        return texts;
    }

    QtMessageHandler previous = nullptr;
    FakeLibrary      library;
    /* More properties the window opens with */
    QVariantMap              more;
    ReadyRoms                roms;
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
};

/* A machine with its status */
QVariantMap
withStatus(Library::MachineState status)
{
    return {
        { "status", status }
    };
}

}

/* A machine whose window has a dialog open says it is waiting, and offers
   only what it can take then: its window, not its hardware, pausing or its
   power buttons */
TEST_F(LibraryWindow, AWaitingMachineOffersOnlyWhatItCanTake)
{
    library.add(machine("a", "Alpha", withStatus(Library::Waiting)));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    /* In its row and in the detail */
    EXPECT_GE(shownTexts(window).count(QStringLiteral("Waiting")), 2);

    ASSERT_TRUE(openMenu(window, QStringLiteral("Alpha")));
    ASSERT_NE(menuItem(window, QStringLiteral("Show window")), nullptr);
    EXPECT_TRUE(menuItem(window, QStringLiteral("Show window"))->isEnabled());
    for (const char *text : { "Change hardware…", "Pause", "Ctrl+Alt+Del", "Restart", "Turn off now" }) {
        QQuickItem *item = menuItem(window, QString::fromUtf8(text));
        ASSERT_NE(item, nullptr) << text;
        EXPECT_FALSE(item->isEnabled()) << text;
    }
    escape(window);

    /* Nor by its keys, nor in the palette */
    QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
    settle(window);
    EXPECT_EQ(library.asked, QStringList());
    const QStringList found = palette(window, "alpha");
    for (const char *text : { "Change hardware…", "Pause", "Restart", "Turn off now" })
        EXPECT_FALSE(found.contains(QString::fromUtf8(text))) << text;
    EXPECT_TRUE(found.contains(QStringLiteral("Rename")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Insert an image… puts one in a machine's drive: one that is off gets it
   in its settings, from the Library's chooser; a running one is asked, and
   its window asks with its own chooser. The menu, the palette and an empty
   drive's button in the detail say it alike; a waiting machine takes none,
   and one with no drive for it has none. */
TEST_F(LibraryWindow, InsertAnImagePutsOneInAMachinesDrive)
{
    const QVariantList drives {
        QVariantMap { { "kind", "hdd" }, { "name", "Hard disk" }, { "image", "c.img" }, { "id", "" } },
        QVariantMap { { "kind", "cd" }, { "name", "CD-ROM" }, { "image", "" }, { "id", "cd:0" } },
        QVariantMap { { "kind", "floppy" }, { "name", "Floppy" }, { "image", "" }, { "id", "floppy:0" } },
    };
    library.add(machine("a", "Alpha", { { "drives", drives } }));
    library.add(machine("b", "Beta", { { "drives", drives }, { "status", Library::Running } }));
    library.add(machine("c", "Gamma", { { "drives", drives }, { "status", Library::Waiting } }));
    library.add(machine("d", "Delta"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(openMenu(window, QStringLiteral("Gamma")));
    ASSERT_NE(menuItem(window, QStringLiteral("Insert an image…")), nullptr);
    EXPECT_FALSE(menuItem(window, QStringLiteral("Insert an image…"))->isEnabled());
    escape(window);
    ASSERT_TRUE(openMenu(window, QStringLiteral("Delta")));
    EXPECT_EQ(menuItem(window, QStringLiteral("Insert an image…")), nullptr);
    pick(window, QString(), QStringLiteral("Open its folder"));
    library.asked.clear();
    const QStringList found = palette(window, "alpha");
    EXPECT_TRUE(found.contains(QStringLiteral("Insert an image…"))) << qPrintable(found.join(", "));

    ASSERT_TRUE(openMenu(window, QStringLiteral("Alpha")));
    const QQuickItem *hardware = menuItem(window, QStringLiteral("Change hardware…"));
    const QQuickItem *insert   = menuItem(window, QStringLiteral("Insert an image…"));
    ASSERT_NE(insert, nullptr);
    ASSERT_NE(hardware, nullptr);
    EXPECT_LT(hardware->mapToScene({}).y(), insert->mapToScene({}).y());
    pick(window, QString(), QStringLiteral("Insert an image…"));
    ASSERT_TRUE(pickPath(window, "imagePicker", QStringLiteral("/discs/win98.iso")));
    EXPECT_EQ(library.asked, QStringList({ "insertImage a - /discs/win98.iso" }));

    // An empty drive's own button, in the detail
    library.asked.clear();
    QQuickItem *floppy = findItem(window->contentItem(), [](const QQuickItem *item) {
        return QByteArray(item->metaObject()->className()).startsWith("DriveRow") && (item->property("name") == QStringLiteral("Floppy"));
    });
    ASSERT_NE(floppy, nullptr);
    ASSERT_TRUE(clickText(window, QStringLiteral("Insert an image…"), floppy));
    ASSERT_TRUE(pickPath(window, "imagePicker", QStringLiteral("/disks/boot.img")));
    EXPECT_EQ(library.asked, QStringList({ "insertImage a floppy:0 /disks/boot.img" }));

    // A running machine's window asks, in its first CD drive
    library.asked.clear();
    pick(window, QStringLiteral("Beta"), QStringLiteral("Insert an image…"));
    EXPECT_EQ(library.asked, QStringList({ "insertImage b cd:0 -" }));

    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The detail's Change hardware… and hardware rows take no edit while the machine
   waits, as its menu does not; once it runs again they do */
TEST_F(LibraryWindow, AWaitingMachinesDetailTakesNoHardwareEdit)
{
    library.add(machine("a", "Alpha", withStatus(Library::Waiting)));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    clickText(window, QStringLiteral("Change hardware…"));
    clickText(window, QStringLiteral("Alpha board"));
    settle(window);
    EXPECT_EQ(library.asked, QStringList());

    library.setStatus(QStringLiteral("a"), Library::Running);
    settle(window);
    ASSERT_TRUE(clickText(window, QStringLiteral("Change hardware…")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Alpha board")));
    EXPECT_EQ(library.asked, (QStringList { "editHardware a", "editHardware a machine" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* An image file dropped on a machine's Drives goes to the Library, which
   adds a hard disk image through Hardware and puts any other in its drive */
TEST_F(LibraryWindow, AnImageDroppedOnDrivesGoesToTheLibrary)
{
    library.add(machine("a", "Alpha"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const QQuickItem *drives = findItem(window->contentItem(), [](const QQuickItem *i) { return i->objectName() == QLatin1String("drivesDrop"); });
    ASSERT_NE(drives, nullptr);
    QMimeData mime;
    mime.setUrls({ QUrl::fromLocalFile(QStringLiteral("/vms/games.vhd")) });
    const QPoint at = drives->mapToScene(QPointF(drives->width() / 2, drives->height() / 2)).toPoint();
    QDragEnterEvent enter(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &enter);
    QDropEvent drop(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &drop);
    settle(window);
    EXPECT_EQ(library.asked, QStringList { "dropImage a /vms/games.vhd" });
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A hardware row opens Hardware with that part's list already open: one
   click fewer to change the memory or the graphics card */
TEST_F(LibraryWindow, AHardwareRowOpensHardwareAtItsPart)
{
    library.add(machine("a", "Alpha"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Alpha board")));
    ASSERT_TRUE(clickText(window, QStringLiteral("128 MB")));
    EXPECT_EQ(library.asked, (QStringList { "editHardware a machine", "editHardware a" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The foot names each key by its command's own words, without the dots
   that say a command asks more: one phrase for opening Hardware
   everywhere */
TEST_F(LibraryWindow, TheFootNamesEachKeyAsItsCommand)
{
    library.add(machine("a", "Alpha"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *foot = typeItem(window, "FootBar");
    ASSERT_NE(foot, nullptr);
    const QStringList texts = shownTexts(foot);
    for (const char *text : { "Start", "Change hardware", "Duplicate", "Remove" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("Hardware")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The foot names a key by what it does to the picked machine: Enter shows
   a running machine's window, as its button says */
TEST_F(LibraryWindow, TheFootFollowsThePickedMachine)
{
    library.add(machine("a", "Alpha"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *foot = typeItem(window, "FootBar");
    ASSERT_NE(foot, nullptr);
    library.setStatus(QStringLiteral("a"), Library::Running);
    settle(window);
    EXPECT_TRUE(shownTexts(foot).contains(QStringLiteral("Show window")));
    EXPECT_FALSE(shownTexts(foot).contains(QStringLiteral("Start")));

    library.setStatus(QStringLiteral("a"), Library::Off);
    settle(window);
    EXPECT_TRUE(shownTexts(foot).contains(QStringLiteral("Start")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The View menu has the same switches as the buttons over the list:
   Paused only while a machine is paused, in the list and the table */
TEST_F(LibraryWindow, TheViewMenuHasTheSameSwitchesAsTheList)
{
    library.add(machine("a", "Alpha"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const auto shown = [window] {
        QStringList texts;
        for (const QVariant &entry : window->property("viewEntries").toList())
            if (entry.toMap().value("kind") == "radio")
                texts << entry.toMap().value("text").toString();
        return texts.mid(2);
    };
    for (const char *view : { "list", "table" }) {
        window->setProperty("view", QString::fromLatin1(view));
        settle(window);
        library.setStatus(QStringLiteral("a"), Library::Off);
        settle(window);
        EXPECT_EQ(shown(), QStringList({ "All machines", "Running", "Favourites" })) << view;
        library.setStatus(QStringLiteral("a"), Library::Paused);
        settle(window);
        EXPECT_EQ(shown(), QStringList({ "All machines", "Running", "Paused", "Favourites" })) << view;
    }
}

/* A name with room beside it is shown whole, in the list and the table,
   whatever fraction of a pixel its text measures */
TEST_F(LibraryWindow, NamesWithRoomAreShownWhole)
{
    const QStringList names { "95 office", "98 games", "Woody 3D", "Squeeze desktop", "XP workstation", "Il", "Mmm" };
    for (const QString &name : names)
        library.add(machine(name, name));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    for (const bool table : { false, true }) {
        if (table)
            window->setProperty("view", QStringLiteral("table"));
        settle(window);
        QQuickItem *view = typeItem(window, table ? "MachineTable" : "MachineList");
        ASSERT_NE(view, nullptr);
        for (const QString &name : names) {
            QQuickItem *label = textItem(view, name);
            ASSERT_NE(label, nullptr) << qPrintable(name);
            EXPECT_FALSE(label->property("truncated").toBool()) << qPrintable(name) << (table ? " in the table" : " in the list");
        }
    }
}

/* A favourite has a star after its name in the list and the table, and
   Favourites over the list, or in the View menu, shows only those. The
   machine's menu, the palette and the star in its details make it one or
   stop it, and say which they do. */
TEST_F(LibraryWindow, FavouritesAreStarredAndShownApart)
{
    library.add(machine("a", "Alpha", { { "favourite", true } }));
    library.add(machine("b", "Beta"));
    library.last         = QStringLiteral("b");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *list = typeItem(window, "MachineList");
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(typeItems(list, "FavouriteMark").size(), 1);

    /* Favourites is always over the list, with its count */
    ASSERT_TRUE(clickText(window, QStringLiteral("Favourites")));
    settle(window);
    EXPECT_EQ(machinesShown(window, { "Alpha", "Beta" }), QStringList({ "Alpha" }));
    QVariantList view;
    for (const QVariant &entry : window->property("viewEntries").toList())
        if (entry.toMap().value("checked").toBool())
            view << entry.toMap().value("text");
    EXPECT_EQ(view, QVariantList({ "List with details", "Favourites" }));
    ASSERT_TRUE(clickText(window, QStringLiteral("All")));
    settle(window);
    EXPECT_EQ(machinesShown(window, { "Alpha", "Beta" }), QStringList({ "Alpha", "Beta" }));

    /* The menu adds one, and then offers to take it away */
    pick(window, QStringLiteral("Beta"), QStringLiteral("Add to favourites"));
    settle(window);
    EXPECT_EQ(typeItems(list, "FavouriteMark").size(), 2);
    ASSERT_TRUE(openMenu(window, QStringLiteral("Beta")));
    EXPECT_NE(menuItem(window, QStringLiteral("Remove from favourites")), nullptr);
    escape(window);
    EXPECT_TRUE(palette(window, "beta").contains(QStringLiteral("Remove from favourites")));

    /* The star in the details */
    QQuickItem *star = findItem(typeItem(window, "MachineDetail"), itemHaving("objectName", QStringLiteral("favouriteStar")));
    ASSERT_NE(star, nullptr);
    ASSERT_TRUE(clickItem(window, star));
    EXPECT_EQ(library.asked, QStringList({ "setFavourite b true", "setFavourite b false" }));

    /* The table stars them too */
    window->setProperty("view", QStringLiteral("table"));
    settle(window);
    EXPECT_EQ(typeItems(typeItem(window, "MachineTable"), "FavouriteMark").size(), 1);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Letters typed in the list pick the first machine whose name starts with
   them, or else has them in it, and show under the list until typing
   pauses; then it starts afresh. The table takes them too; Enter still
   starts, and the foot says so. */
TEST_F(LibraryWindow, TypingANameJumpsToIt)
{
    library.add(machine("a", "Alpha"));
    library.add(machine("b", "Boss"));
    library.add(machine("o", "OS/2 Warp 4"));
    library.add(machine("w", "Windows 95"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(shownTexts(typeItem(window, "FootBar")).contains(QStringLiteral("Type a name to jump to it")));

    QQuickItem *list = typeItem(window, "MachineList");
    ASSERT_NE(list, nullptr);
    typeKeys(window, QStringLiteral("os"));
    settle(window);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("o"));
    EXPECT_TRUE(shownTexts(list).contains(QStringLiteral("os")));
    EXPECT_TRUE(library.asked.isEmpty()) << qPrintable(library.asked.join(", "));
    ASSERT_TRUE(QTest::qWaitFor([&] { return !shownTexts(list).contains(QStringLiteral("os")); }, 3000));

    /* Afresh: only Boss has these, and not at its start */
    typeKeys(window, QStringLiteral("ss"));
    settle(window);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("b"));
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(library.asked, QStringList({ "start b" }));

    window->setProperty("view", QStringLiteral("table"));
    settle(window);
    EXPECT_TRUE(shownTexts(typeItem(window, "FootBar")).contains(QStringLiteral("Type a name to jump to it")));
    QQuickItem *table = typeItem(window, "MachineTable");
    ASSERT_TRUE(QTest::qWaitFor([&] { return !shownTexts(table).contains(QStringLiteral("ss")); }, 3000));
    typeKeys(window, QStringLiteral("win"));
    settle(window);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("w"));
    EXPECT_TRUE(shownTexts(table).contains(QStringLiteral("win")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The palette's machine offers Show in the Library first, and Tab does it:
   the machine is picked in the list and nothing starts */
TEST_F(LibraryWindow, ThePaletteShowsAMachineInTheLibrary)
{
    library.add(machine("a", "Alpha"));
    library.add(machine("b", "Beta"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    typeKeys(window, QStringLiteral("beta"));
    settle(window);

    /* It opens over the foot of the bar, so a machine's lines fit */
    QQuickItem *bar   = typeItem(window, "TopBar");
    QQuickItem *field = window->activeFocusItem();
    ASSERT_NE(bar, nullptr);
    ASSERT_NE(field, nullptr);
    EXPECT_LT(field->mapToScene({}).y(), bar->mapToScene({}).y() + bar->height() + 16);
    const QStringList texts = popupTexts(window);
    const int         section = texts.indexOf(QStringLiteral("Do something with Beta"));
    ASSERT_GE(section, 0);
    EXPECT_EQ(texts.value(section + 1), QStringLiteral("Show in the Library"));
    /* The foot names the key */
    EXPECT_EQ(texts.count(QStringLiteral("Show in the Library")), 2);
    QTest::keyClick(window, Qt::Key_Tab);
    EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("b"));
    EXPECT_TRUE(library.asked.isEmpty()) << qPrintable(library.asked.join(", "));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Help's first line, Keyboard shortcuts, opens every shortcut over the
   Library, and closing it leaves the Library as it was. The palette finds
   it under the app's name, with the other lines of Tools and Help. */
TEST_F(LibraryWindow, HelpAndThePaletteOpenTheKeyboardShortcuts)
{
    QString    keys = QStringLiteral("Ctrl+End");
    KeyBinding release;
    release.name            = QStringLiteral("release_mouse");
    release.label           = "Free the mouse";
    release.group           = QStringLiteral("machine");
    release.defaultSequence = keys;
    release.read            = [&keys] { return keys; };
    release.write           = [&keys](const QString &sequence) { keys = sequence; };
    AppPreferences preferences({}, {}, new Shortcuts({ { QStringLiteral("machine"), "In a machine's window" } }, { release }), QString());
    more.insert("preferences", QVariant::fromValue<QObject *>(&preferences));
    more.insert("productName", QStringLiteral("Beigebox"));
    library.add(machine("a", "Alpha"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    EXPECT_EQ(window->property("helpEntries").toList().value(0).toMap().value("text").toString(), QStringLiteral("Keyboard shortcuts"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Help")));
    settle(window);
    pick(window, QString(), QStringLiteral("Keyboard shortcuts"));
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Free the mouse")); }, 2000));
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("All shortcuts")));
    EXPECT_FALSE(window->property("showingPreferences").toBool());
    escape(window);
    EXPECT_FALSE(window->property("showingPreferences").toBool());

    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    typeKeys(window, QStringLiteral("keyb"));
    settle(window);
    const QStringList texts = popupTexts(window);
    const int         section = texts.indexOf(QStringLiteral("Beigebox"));
    ASSERT_GE(section, 0) << qPrintable(texts.join(", "));
    EXPECT_EQ(texts.value(section + 1), QStringLiteral("Keyboard shortcuts"));
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Free the mouse")); }, 2000));
    escape(window);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The bar has File, Machine and View, then Tools and Help when the app
   gives them. Alt pressed and let go alone, or F10, opens the first menu,
   as on Windows and GNOME; Left and Right go along the bar and Esc closes.
   Alt held for another key opens nothing. */
TEST_F(LibraryWindow, AltAndF10OpenTheMenus)
{
    library.add(machine("a", "Alpha"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    QQuickItem *bar = typeItem(window, "TopBar");
    ASSERT_NE(bar, nullptr);
    for (const char *menu : { "File", "Machine", "View" })
        EXPECT_TRUE(shownTexts(bar).contains(QString::fromUtf8(menu))) << menu;

    /* Which menu is open, by a line of each, once the one closing has gone;
       the caller checks the lines, so a wait that runs out is no failure */
    const auto openMenu = [window] {
        QStringList open;
        static_cast<void>(QTest::qWaitFor([&] {
            open.clear();
            for (const char *line : { "New machine…", "Rename", "List with details" })
                if (menuItem(window, QString::fromUtf8(line)))
                    open << QString::fromUtf8(line);
            return open.size() == 1;
        }, 1000));
        return open.join(", ");
    };

    QTest::keyClick(window, Qt::Key_F10);
    EXPECT_EQ(openMenu(), QStringLiteral("New machine…"));
    QTest::keyClick(window, Qt::Key_Right);
    EXPECT_EQ(openMenu(), QStringLiteral("Rename"));
    QTest::keyClick(window, Qt::Key_Right);
    EXPECT_EQ(openMenu(), QStringLiteral("List with details"));
    QTest::keyClick(window, Qt::Key_Right);
    EXPECT_EQ(openMenu(), QStringLiteral("New machine…"));
    QTest::keyClick(window, Qt::Key_Left);
    EXPECT_EQ(openMenu(), QStringLiteral("List with details"));
    escape(window);

    QTest::keyPress(window, Qt::Key_Alt, Qt::AltModifier);
    QTest::keyRelease(window, Qt::Key_Alt, Qt::NoModifier);
    EXPECT_EQ(openMenu(), QStringLiteral("New machine…"));
    escape(window);

    QTest::keyPress(window, Qt::Key_Alt, Qt::AltModifier);
    QTest::keyClick(window, Qt::Key_X, Qt::AltModifier);
    QTest::keyRelease(window, Qt::Key_Alt, Qt::NoModifier);
    EXPECT_EQ(openMenu(), QString());
    EXPECT_TRUE(library.asked.isEmpty()) << qPrintable(library.asked.join(", "));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The filter counts the machines in each state, and shows those in the one
   picked; paused and waiting have a segment only while a machine is so, or
   while picked; Favourites always has one */
TEST_F(LibraryWindow, TheFilterCountsEachStateAndShowsItsMachines)
{
    library.add(machine("a", "Alpha"));
    library.add(machine("b", "Beta", withStatus(Library::Running)));
    library.add(machine("c", "Gamma", withStatus(Library::Paused)));
    library.add(machine("d", "Delta", withStatus(Library::Waiting)));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    const QStringList names { "Alpha", "Beta", "Gamma", "Delta" };

    QQuickItem *filter = typeItem(window, "MachineFilter");
    ASSERT_NE(filter, nullptr);
    EXPECT_EQ(shownTexts(filter), QStringList({ "All", "4", "Running", "1", "Paused", "1", "Waiting", "1", "Favourites", "0" }));
    /* All five fit beside the view toggle */
    QQuickItem *toggle = typeItem(window, "ViewToggle");
    ASSERT_NE(toggle, nullptr);
    EXPECT_LE(filter->mapToScene(QPointF(filter->width(), 0)).x(), toggle->mapToScene(QPointF()).x());

    /* Picks a segment of the filter; says which machines show */
    const auto pick = [&](const char *text) {
        EXPECT_TRUE(clickText(window, QString::fromUtf8(text), typeItem(window, "MachineFilter"))) << text;
        settle(window);
        return machinesShown(window, names);
    };
    EXPECT_EQ(pick("Paused"), QStringList({ "Gamma" }));
    EXPECT_EQ(pick("Waiting"), QStringList({ "Delta" }));
    EXPECT_EQ(pick("Running"), QStringList({ "Beta" }));

    /* Once nothing is paused, its segment goes; the one picked stays */
    QAbstractItemModel *machines = library.machines();
    machines->setData(machines->index(2, 0), Library::Running, Library::Status);
    machines->setData(machines->index(1, 0), Library::Off, Library::Status);
    machines->setData(machines->index(3, 0), Library::Off, Library::Status);
    settle(window);
    EXPECT_EQ(shownTexts(typeItem(window, "MachineFilter")), QStringList({ "All", "4", "Running", "1", "Favourites", "0" }));
    EXPECT_EQ(machinesShown(window, names), QStringList({ "Gamma" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Killing a stuck machine and wiping a machine's NVRAM ask first, as both
   lose something; its printed pages open from its menu and the palette */
TEST_F(LibraryWindow, KillAndWipeNvramAskFirst)
{
    library.add(machine("a", "Alpha", withStatus(Library::Waiting)));
    library.add(machine("b", "Beta"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    /* A stuck machine waits on a dialog as well */
    ASSERT_TRUE(openMenu(window, QStringLiteral("Alpha")));
    ASSERT_NE(menuItem(window, QStringLiteral("Wipe NVRAM…")), nullptr);
    EXPECT_FALSE(menuItem(window, QStringLiteral("Wipe NVRAM…"))->isEnabled());
    pick(window, QString(), QStringLiteral("Kill…"));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Kill Alpha?")));
    answer(window, QStringLiteral("Cancel"));
    EXPECT_EQ(library.asked, QStringList());
    pick(window, QStringLiteral("Alpha"), QStringLiteral("Kill…"));
    answer(window, QStringLiteral("Kill"));
    EXPECT_EQ(library.asked, QStringList({ "kill a" }));
    library.asked.clear();

    /* A machine that is off has nothing to kill; its NVRAM can go */
    ASSERT_TRUE(openMenu(window, QStringLiteral("Beta")));
    EXPECT_EQ(menuItem(window, QStringLiteral("Kill…")), nullptr);
    pick(window, QString(), QStringLiteral("Wipe NVRAM…"));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Wipe the NVRAM of Beta?")));
    answer(window, QStringLiteral("Wipe"));
    pick(window, QStringLiteral("Beta"), QStringLiteral("Printed pages"));
    EXPECT_EQ(library.asked, QStringList({ "wipeNvram b", "openPrinterFolder b" }));

    EXPECT_TRUE(palette(window, "nvram").contains(QStringLiteral("Wipe NVRAM…")));
    EXPECT_TRUE(palette(window, "printed").contains(QStringLiteral("Printed pages")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* With the setting on, a search is a regular expression, in any case; one
   that does not compile is read as words */
TEST(TextSearch, ARegularExpressionMatchesWhenAsked)
{
    const QString text = QStringLiteral("Windows 98 SE\nPentium II 450");
    EXPECT_TRUE(TextSearch::matches(text, QStringLiteral("^win.*98"), true));
    EXPECT_TRUE(TextSearch::matches(text, QStringLiteral("^pentium"), true));
    EXPECT_FALSE(TextSearch::matches(text, QStringLiteral("^win.*98"), false));
    EXPECT_FALSE(TextSearch::matches(text, QStringLiteral("^98"), true));
    EXPECT_TRUE(TextSearch::matches(text, QStringLiteral("98 win"), false));
    EXPECT_TRUE(TextSearch::matches(QStringLiteral("Doom (1993)"), QStringLiteral("(1993"), true));
}

/* The palette finds machines by their notes and their folder's name too,
   and lists every one it finds, by regular expression when the setting
   says so */
TEST_F(LibraryWindow, ThePaletteFindsEveryMachineByNotesAndFolder)
{
    for (int number = 1; number <= 20; number++) {
        const QString id = QString::number(number);
        library.add(machine(id, QStringLiteral("Box %1").arg(number, 2, 10, QLatin1Char('0')),
                            {
                                { "notes",      number == 3 ? QStringLiteral("Has the Doom disk") : QString()               },
                                { "folderName", QStringLiteral("box-%1").arg(number == 5 ? QStringLiteral("dosgames") : id) },
        }));
    }
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    /* Types words into the palette; the machines it lists, then closes it */
    const auto found = [&](const char *words) {
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        for (const char *key = words; *key; key++)
            QTest::keyClick(window, *key);
        settle(window);
        const QStringList ids = paletteMachines(window);
        escape(window);
        return ids;
    };

    EXPECT_EQ(found("doom").join(','), QStringLiteral("3"));
    EXPECT_EQ(found("dosgames").join(','), QStringLiteral("5"));
    EXPECT_EQ(found("box").size(), 20);

    /* The rows scroll to the one the keys move to */
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    for (const char *key = "box"; *key; key++)
        QTest::keyClick(window, *key);
    for (int step = 0; step < 19; step++)
        QTest::keyClick(window, Qt::Key_Down);
    settle(window);
    const QQuickItem *list = paletteList(window);
    ASSERT_NE(list, nullptr);
    const auto *current = list->property("currentItem").value<QQuickItem *>();
    ASSERT_NE(current, nullptr);
    const QRectF shown(0, 0, list->width(), list->height());
    EXPECT_TRUE(shown.contains(current->mapRectToItem(list, QRectF(0, 0, current->width(), current->height()))));
    EXPECT_GT(list->property("contentY").toReal(), 0);
    escape(window);
    EXPECT_TRUE(found("box 0[1-3]").isEmpty());

    library.regex = true;
    emit library.settingsChanged();

    QStringList three = found("box 0[1-3]");
    three.sort();
    EXPECT_EQ(three.join(','), QStringLiteral("1,2,3"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The detail says where the machine's folder is, and opens it */
TEST_F(LibraryWindow, TheDetailShowsTheFolder)
{
    library.add(machine("a", "Alpha", {
                                          { "folder", QStringLiteral("/home/user/machines/Alpha") }
    }));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("/home/user/machines/Alpha")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Open its folder")));
    EXPECT_EQ(library.asked, QStringList({ "openFolder a" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

namespace {

/* A picture file of a machine, made in a folder the tests share, by its
   name there */
QString
pictureFile(const QString &name)
{
    static QTemporaryDir folder;
    const QString        file = folder.filePath(name);
    if (!QFile::exists(file)) {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QImage picture(64, 48, QImage::Format_RGB32);
        picture.fill(Qt::darkCyan);
        picture.save(file);
    }
    return file;
}

QUrl
pictureUrl(const QString &name)
{
    return QUrl::fromLocalFile(pictureFile(name));
}

/* A machine whose picture is of a kind, with screenshots taken a day
   apart, oldest first */
QVariantMap
withPicture(const QString &kind, int screenshots = 0)
{
    QVariantList files;
    for (int i = 1; i <= screenshots; i++)
        files << QVariantMap {
            { "file", pictureUrl(QStringLiteral("screenshots/Monitor_1_%1.png").arg(i)) },
            { "time", QDateTime(QDate(2026, 12, i), QTime(19, 5)) },
        };
    return {
        { "picture", kind.isEmpty() ? QUrl() : pictureUrl("picture.png") },
        { "pictureKind", kind },
        { "pictureTime", QDateTime(QDate(2026, 12, 8), QTime(21, 40)) },
        { "screenshots", screenshots },
        { "screenshotFiles", files },
    };
}

/* The picture the detail shows */
QUrl
detailPicture(QQuickWindow *window)
{
    QQuickItem *detail  = findItem(window->contentItem(), itemHaving("objectName", QStringLiteral("detailBlock")));
    QQuickItem *picture = detail ? findItem(detail, [](const QQuickItem *item) { return item->inherits("ScreenPicture"); }) : nullptr;
    return picture ? picture->property("source").toUrl() : QUrl();
}

/* Clicks one of the picture's arrows: "back" for older, "right" for newer */
bool
step(QQuickWindow *window, const char *arrow)
{
    QQuickItem *button = findItem(window->contentItem(), itemHaving("iconName", QString::fromLatin1(arrow)));
    if (!button || !button->isVisible() || !clickItem(window, button))
        return false;
    settle(window);
    return true;
}

}

/* The picture Beigebox took says so, and keeps the link to the screenshots */
TEST_F(LibraryWindow, TheDetailSaysWhoseThePictureIs)
{
    library.add(machine("a", "Alpha", withPicture("taken", 14)));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("Its picture, %1").arg(Format::moment(QDateTime(QDate(2026, 12, 8), QTime(21, 40))))))
        << qPrintable(texts.join(", "));
    EXPECT_EQ(detailPicture(window), pictureUrl("picture.png"));
    ASSERT_TRUE(clickText(window, QStringLiteral("14 screenshot(s)")));
    EXPECT_EQ(library.asked, QStringList({ "openScreenshots a" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A picture the user chose says so, with the way back */
TEST_F(LibraryWindow, AChosenPictureOffersTheWayBack)
{
    library.add(machine("a", "Alpha", withPicture("chosen", 2)));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Picture you chose, %1").arg(Format::moment(QDateTime(QDate(2026, 12, 8), QTime(21, 40))))));
    ASSERT_TRUE(clickText(window, QStringLiteral("Take it by itself again")));
    EXPECT_EQ(library.asked, QStringList({ "takePictureAgain a" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A machine with no picture shows its icon and says one comes by itself,
   in the detail and in its row */
TEST_F(LibraryWindow, NoPictureShowsTheIconAndSaysOneComes)
{
    library.add(machine("a", "Alpha", withPicture("")));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("No picture yet. Beigebox takes one by itself once the machine has finished starting.")))
        << qPrintable(texts.join(", "));
    EXPECT_FALSE(texts.contains(QStringLiteral("No screenshots yet")));
    const auto chips = findItems(window->contentItem(), [](const QQuickItem *item) {
        return item->isVisible() && item->inherits("Icon") && (item->property("name") == QStringLiteral("chip"));
    });
    EXPECT_GE(chips.size(), 2);
    EXPECT_FALSE(findItem(window->contentItem(), itemHaving("iconName", QStringLiteral("back"))));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The arrows step back through the screenshots and round to the picture;
   a screenshot stepped to can be made the picture */
TEST_F(LibraryWindow, TheArrowsStepThroughTheScreenshots)
{
    library.add(machine("a", "Alpha", withPicture("taken", 3)));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(step(window, "back"));
    const QString third = QStringLiteral("Screenshot 3 of 3, %1").arg(Format::moment(QDateTime(QDate(2026, 12, 3), QTime(19, 5))));
    EXPECT_TRUE(shownTexts(window).contains(third)) << qPrintable(shownTexts(window).join(", "));
    EXPECT_EQ(detailPicture(window), pictureUrl("screenshots/Monitor_1_3.png"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Use as its picture")));
    EXPECT_EQ(library.asked, QStringList({ "usePicture a " + pictureFile("screenshots/Monitor_1_3.png") }));

    ASSERT_TRUE(step(window, "right"));
    EXPECT_EQ(detailPicture(window), pictureUrl("picture.png"));
    ASSERT_TRUE(step(window, "right"));
    EXPECT_EQ(detailPicture(window), pictureUrl("screenshots/Monitor_1_1.png"));
    ASSERT_TRUE(step(window, "back"));
    EXPECT_EQ(detailPicture(window), pictureUrl("picture.png"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The picture's own menu: keep the one taken, or take it again for a
   chosen one; copy it; open the screenshots */
TEST_F(LibraryWindow, ThePicturesMenuKeepsCopiesAndOpensTheScreenshots)
{
    library.add(machine("a", "Alpha", withPicture("taken", 14)));
    library.add(machine("b", "Beta", withPicture("chosen", 1)));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const auto pictureMenu = [&] {
        QQuickItem *detail  = findItem(window->contentItem(), itemHaving("objectName", QStringLiteral("detailBlock")));
        QQuickItem *picture = findItem(detail, [](const QQuickItem *item) { return item->inherits("ScreenPicture"); });
        return clickItem(window, picture, Qt::RightButton) && (settle(window), true);
    };
    ASSERT_TRUE(pictureMenu());
    EXPECT_NE(menuItem(window, QStringLiteral("Open the screenshots folder")), nullptr);
    EXPECT_EQ(menuItem(window, QStringLiteral("Take it by itself again")), nullptr);
    pick(window, {}, QStringLiteral("Keep this picture"));
    ASSERT_TRUE(pictureMenu());
    pick(window, {}, QStringLiteral("Copy the picture"));
    ASSERT_TRUE(pictureMenu());
    pick(window, {}, QStringLiteral("Open the screenshots folder"));
    EXPECT_EQ(library.asked, QStringList({ "keepPicture a", "copyPicture " + pictureFile("picture.png"), "openScreenshots a" }));

    library.asked.clear();
    library.setLastSelectedId(QStringLiteral("b"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Beta")));
    settle(window);
    ASSERT_TRUE(pictureMenu());
    EXPECT_EQ(menuItem(window, QStringLiteral("Keep this picture")), nullptr);
    pick(window, {}, QStringLiteral("Take it by itself again"));
    EXPECT_EQ(library.asked, QStringList({ "takePictureAgain b" }));

    library.asked.clear();
    ASSERT_TRUE(step(window, "back"));
    ASSERT_TRUE(pictureMenu());
    pick(window, {}, QStringLiteral("Use as its picture"));
    ASSERT_TRUE(pictureMenu());
    pick(window, {}, QStringLiteral("Copy the screenshot"));
    ASSERT_TRUE(pictureMenu());
    pick(window, {}, QStringLiteral("Show in folder"));
    const QString first = pictureFile("screenshots/Monitor_1_1.png");
    EXPECT_EQ(library.asked, QStringList({ "usePicture b " + first, "copyPicture " + first, "showFile " + first }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The rows show the machine's picture */
TEST_F(LibraryWindow, TheRowsShowThePicture)
{
    library.add(machine("a", "Alpha", withPicture("taken")));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    QQuickItem *list = typeItem(window, "MachineList");
    ASSERT_NE(list, nullptr);
    EXPECT_NE(findItem(list, itemWith("ScreenPicture", "source", pictureUrl("picture.png"))), nullptr);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Quitting while machines run asks first when the setting says so, naming
   how many run; the answer can keep the Library open */
TEST_F(LibraryWindow, QuittingWhileMachinesRunAsksFirst)
{
    library.add(machine("a", "Alpha", withStatus(Library::Running)));
    library.add(machine("b", "Beta", withStatus(Library::Paused)));
    library.add(machine("c", "Gamma"));
    library.asksToQuit   = true;
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    window->close();
    settle(window);
    EXPECT_TRUE(window->isVisible());
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Quit while 2 machine(s) run?")));
    answer(window, QStringLiteral("Cancel"));
    EXPECT_TRUE(window->isVisible());

    window->close();
    settle(window);
    answer(window, QStringLiteral("Quit"));
    EXPECT_FALSE(window->isVisible());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Without the setting, or with every machine off, it quits at once */
TEST_F(LibraryWindow, QuittingAsksNothingWhenNothingRunsOrUnasked)
{
    library.add(machine("a", "Alpha", withStatus(Library::Running)));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    window->close();
    settle(window);
    EXPECT_FALSE(window->isVisible());

    library.machines()->setData(library.machines()->index(0, 0), Library::Off, Library::Status);
    library.asksToQuit = true;
    emit library.settingsChanged();

    window->show();
    settle(window);
    window->close();
    settle(window);
    EXPECT_FALSE(window->isVisible());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The window opens where it was kept, at its size and with its list as
   wide; dragging the list's edge widens it, and closing keeps them */
TEST_F(LibraryWindow, KeepsItsPlaceAndListWidth)
{
    library.add(machine("a", "Alpha"));
    library.kept = {
        { "place", QRect(40, 30, 1000, 700) },
        { "maximized", false },
        { "listWidth", 450 },
    };
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(window->geometry(), QRect(40, 30, 1000, 700));

    QQuickItem *list = typeItem(window, "MachineList");
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(list->width(), 450);

    const QQuickItem *edge = findItem(window->contentItem(), itemHaving("objectName", QStringLiteral("listEdge")));
    ASSERT_NE(edge, nullptr);
    const QPoint from = edge->mapToScene(QPointF(edge->width() / 2, edge->height() / 2)).toPoint();
    QTest::mousePress(window, Qt::LeftButton, {}, from);
    QTest::mouseMove(window, from + QPoint(25, 0));
    QTest::mouseMove(window, from + QPoint(50, 0));
    QTest::mouseRelease(window, Qt::LeftButton, {}, from + QPoint(50, 0));
    settle(window);
    EXPECT_EQ(list->width(), 500);

    window->close();
    EXPECT_EQ(library.asked, QStringList({ "keepWindow 40,30 1000x700 windowed list 500" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Nothing kept opens it at its own size */
TEST_F(LibraryWindow, OpensAtItsOwnSizeWithNothingKept)
{
    library.add(machine("a", "Alpha"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(window->size(), QSize(1280, 800));
    EXPECT_EQ(typeItem(window, "MachineList")->width(), 408);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Larger than drawn, the list widens to 480 and shows more machines; the
   details stay in a block of at most 1200 px centred in their pane, the
   picture grows to 560 and the parts' rows to 600, and the buttons by the
   name say their names (sheet AB); the folder opens from its own link */
TEST_F(LibraryWindow, ALargeWindowWidensTheListAndCentresTheDetails)
{
    library.add(machine("a", "Alpha", { { "folder", "/machines/Alpha" } }));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    QQuickItem *detail = typeItem(window, "MachineDetail");
    ASSERT_NE(detail, nullptr);
    /* The texts of the buttons by the name, the star first */
    const auto buttonTexts = [detail] {
        QStringList texts;
        for (const QQuickItem *button : typeItems(detail, "CommandButton"))
            texts << button->property("text").toString();
        return texts;
    };
    EXPECT_EQ(buttonTexts(), QStringList({ "", "", "Start" }));

    for (const int width : { 1920, 2560 }) {
        window->resize(width, 1050);
        settle(window);
        EXPECT_EQ(typeItem(window, "MachineList")->width(), 480) << width;
        const QQuickItem *block = findItem(detail, itemHaving("objectName", QStringLiteral("detailBlock")));
        ASSERT_NE(block, nullptr);
        EXPECT_EQ(block->width(), 1200) << width;
        EXPECT_NEAR(block->x() + block->width() / 2, detail->width() / 2, 1) << width;
        const QQuickItem *picture = typeItems(detail, "PictureTile").value(0);
        ASSERT_NE(picture, nullptr);
        EXPECT_EQ(picture->width(), 560) << width;
        for (const QQuickItem *row : typeItems(detail, "KeyValueRow"))
            EXPECT_LE(row->width(), 600) << width;
        for (const QQuickItem *row : typeItems(detail, "DriveRow"))
            EXPECT_LE(row->width(), 600) << width;
    }
    /* Open its folder is the link by the folder's path alone */
    EXPECT_EQ(buttonTexts(), QStringList({ "", "Duplicate", "Start" }));
    EXPECT_EQ(shownTexts(detail).count(QStringLiteral("Open its folder")), 1);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* At its smallest the picture gives way first, down to 200, then the list,
   down to 336; the picture stays beside the parts */
TEST_F(LibraryWindow, AtItsSmallestThePictureThenTheListGiveWay)
{
    library.add(machine("a", "Alpha"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    window->resize(900, 560);
    settle(window);
    EXPECT_EQ(typeItem(window, "MachineList")->width(), 336);
    QQuickItem *detail = typeItem(window, "MachineDetail");
    ASSERT_NE(detail, nullptr);
    const QQuickItem *picture = typeItems(detail, "PictureTile").value(0);
    const QQuickItem *row     = typeItem(window, "KeyValueRow");
    ASSERT_NE(picture, nullptr);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(picture->width(), 200);
    EXPECT_LT(picture->mapToScene(QPointF(picture->width(), 0)).x(), row->mapToScene(QPointF()).x());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A check for updates that failed says so in the foot, with a way to try
   again */
TEST_F(LibraryWindow, AFailedUpdateCheckShowsInTheFoot)
{
    FakeUpdates updates;
    more.insert("updates", QVariant::fromValue<QObject *>(&updates));
    library.add(machine("a", "Alpha"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Try again")));

    updates.setState(Updates::Failed, {}, {}, QStringLiteral("Host not found."));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Couldn't check for updates: Host not found.")));

    /* A long reason is cut short */
    const QString reason = QStringLiteral("The server said no. ").repeated(20);
    updates.setState(Updates::Failed, {}, {}, reason);
    settle(window);
    const QQuickItem *said = textItem(window->contentItem(), QStringLiteral("Couldn't check for updates: %1").arg(reason));
    ASSERT_NE(said, nullptr);
    EXPECT_LE(said->width(), 480);
    ASSERT_TRUE(clickText(window, QStringLiteral("Try again")));
    EXPECT_EQ(updates.checks, 1);
    settle(window);
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Try again")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A right click on the list's empty space offers a new machine; on a
   machine, its own menu */
TEST_F(LibraryWindow, ARightClickOnEmptySpaceOffersANewMachine)
{
    library.add(machine("a", "Alpha"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *list = typeItem(window, "MachineList");
    ASSERT_NE(list, nullptr);
    const QPoint below = list->mapToScene(QPointF(list->width() / 2, list->height() - 40)).toPoint();
    QTest::mouseClick(window, Qt::RightButton, {}, below);
    settle(window);
    QQuickItem *item = menuItem(window, QStringLiteral("New machine…"));
    ASSERT_NE(item, nullptr);
    EXPECT_NE(menuItem(window, QStringLiteral("Bring in machines…")), nullptr);
    EXPECT_EQ(menuItem(window, QStringLiteral("Rename")), nullptr);
    clickItem(window, item);
    settle(window);
    /* The new machine dialog asks what to start from */
    EXPECT_TRUE(QTest::qWaitFor([&] { return !menuItem(window, QStringLiteral("New machine…")); }, 2000));
    EXPECT_FALSE(popupTexts(window).isEmpty());
    escape(window);

    ASSERT_TRUE(openMenu(window, QStringLiteral("Alpha")));
    EXPECT_NE(menuItem(window, QStringLiteral("Rename")), nullptr);
    EXPECT_EQ(menuItem(window, QStringLiteral("Bring in machines…")), nullptr);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Escape closes a machine's right-click menu every time, not only the
   first: a right click on a row of the list doesn't also click it, which
   gave the list the keys back from the menu */
TEST_F(LibraryWindow, EscapeClosesEveryRightClickMenu)
{
    library.add(machine("a", "Alpha"));
    library.add(machine("b", "Boss"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    for (const QString &view : { QStringLiteral("list"), QStringLiteral("table") }) {
        window->setProperty("view", view);
        settle(window);
        for (const QString &name : { QStringLiteral("Alpha"), QStringLiteral("Boss"), QStringLiteral("Boss") }) {
            ASSERT_TRUE(openMenu(window, name)) << qPrintable(view + QLatin1Char(' ') + name);
            QTest::keyClick(window, Qt::Key_Escape);
            ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000)) << qPrintable(view + QLatin1Char(' ') + name);
        }
    }
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}

/* The window's menus are entries, which macOS's menu bar draws too. A key
   goes to the menu bar only with a modifier: there it works even in a
   text field, where Delete and Enter must stay theirs. */
TEST_F(LibraryWindow, MenuBarKeysAlwaysHoldAModifier)
{
    library.add(machine("a", "Alpha"));
    library.last         = QStringLiteral("a");
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QVariantList entries;
    for (const char *list : { "fileEntries", "machineEntries", "toolsEntries", "helpEntries", "viewEntries" })
        entries << window->property(list).toList();

    QStringList keyed;
    for (const QVariant &entry : entries) {
        const QString keys = entry.toMap().value(QStringLiteral("shortcut")).toString();
        if (keys.isEmpty())
            continue;
        keyed << entry.toMap().value(QStringLiteral("text")).toString();
        EXPECT_TRUE(keys.contains(QLatin1String("Ctrl+")) || keys.contains(QLatin1String("Alt+")) || keys.contains(QLatin1String("Meta+")))
            << qPrintable(keys);
    }
    /* The keys that do hold one are there, as the menus show them */
    for (const char *text : { "New machine…", "Quit", "Change hardware…", "Duplicate" })
        EXPECT_TRUE(keyed.contains(QString::fromUtf8(text))) << text;
    for (const char *text : { "Start", "Remove…", "Rename" })
        EXPECT_FALSE(keyed.contains(QString::fromUtf8(text))) << text;
}

/* Where the system has a menu bar, as on macOS, the menus are there in the
   Mac's order and the window's bar leaves them out; a pick there does what
   the window's own menu does */
TEST_F(LibraryWindow, TheSystemsMenuBarHoldsTheMenus)
{
    more.insert("systemMenuBar", true);
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    for (const char *menu : { "File", "Tools", "Help" })
        EXPECT_FALSE(shownTexts(window).contains(QString::fromUtf8(menu))) << menu;
    QObject *bar = findItem(window->contentItem(), [](const QQuickItem *item) { return item->inherits("QQuickMenuBar"); });
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(menubar::titles(bar).join(", "), "File, Machine, View, Tools, Window, Help");
    /* Command M minimises, as in every Mac app */
    EXPECT_EQ(menubar::lines(bar, { "Window" }), QStringList({ "Minimize Ctrl+M", "Zoom" }));

    /* Machine is greyed while none is picked, as there is none yet */
    EXPECT_EQ(menubar::lines(bar, { "Machine" }).value(0), "Start (off)");
    library.add(machine("a", "Alpha"));
    EXPECT_EQ(menubar::lines(bar, { "Machine" }).value(0), "Start");

    ASSERT_TRUE(menubar::pick(bar, { "View" }, "Table"));
    EXPECT_EQ(window->property("view").toString(), "table");
    EXPECT_TRUE(menubar::lines(bar, { "View" }).contains("Table [x]"));
    ASSERT_TRUE(menubar::pick(bar, { "Machine" }, "Start"));
    EXPECT_TRUE(library.asked.contains("start a")) << qPrintable(library.asked.join(", "));
}

