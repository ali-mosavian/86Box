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
#include "qstring_print.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_romset.hpp"
#include "quick_test_items.hpp"

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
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
        object.reset(component.createWithInitialProperties({
            { "library", QVariant::fromValue<QObject *>(&library) },
            { "romSet",  QVariant::fromValue<QObject *>(&roms)    },
        }));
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
        if (!name.isEmpty())
            ASSERT_TRUE(openMenu(window, name)) << qPrintable(name);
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

    QtMessageHandler         previous = nullptr;
    FakeLibrary              library;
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
    for (const char *text : { "Change its hardware", "Pause", "Ctrl+Alt+Del", "Restart", "Turn off now" }) {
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
    for (const char *text : { "Change its hardware", "Pause", "Restart", "Turn off now" })
        EXPECT_FALSE(found.contains(QString::fromUtf8(text))) << text;
    EXPECT_TRUE(found.contains(QStringLiteral("Rename")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The filter counts the machines in each state, and shows those in the one
   picked; paused and waiting have a segment only while a machine is so, or
   while picked */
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
    EXPECT_EQ(shownTexts(filter), QStringList({ "All", "4", "Running", "1", "Paused", "1", "Waiting", "1" }));
    /* All four fit beside the view toggle */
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
    EXPECT_EQ(shownTexts(typeItem(window, "MachineFilter")), QStringList({ "All", "4", "Running", "1" }));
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

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
