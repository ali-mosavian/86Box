/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the developer tools' windows in QML, the memory viewer
 *          and the slot list, drawn offscreen over a machine kept in the
 *          test: what they show, and that what the user does in them
 *          reaches the machine's side. With
 *          BEIGEBOX_UI_SNAPSHOTS=<folder> they save pictures of them there.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_memory.hpp"
#include "fake_slots.hpp"
#include "qstring_print.hpp"
#include "quick_test_snapshots.hpp"
#include "quick_test_window.hpp"
#include "qt_quick_windowframe.hpp"

#include <QClipboard>
#include <QGuiApplication>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <memory>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c, which the module reads */
extern "C" {
int color_scheme = 0;
}

using namespace quicktest;

namespace {

/* A DOS setup screen in text mode, as the video memory holds it: each
   character with its colour */
QByteArray
textScreen(const char *text)
{
    QByteArray screen;
    for (const char *c = text; *c; c++)
        screen.append(*c).append('\x17');
    return screen;
}

class MemoryWindowUi : public QuickWindowTest {
protected:
    QQuickWindow *openViewer()
    {
        memory.poke(0xb8000, textScreen("    Setup    Please insert the disk labelled    Disk 3    into drive A: and press ENTER."));
        QQuickWindow *window = open("MemoryWindow { visible: true }\n", {
                                                                            { QStringLiteral("memory"), QVariant::fromValue<QObject *>(&memory) },
        });
        if (window)
            view = window->findChild<MemoryView *>();
        return window;
    }

    FakeMemory  memory;
    MemoryView *view = nullptr;
};

class SlotListWindowUi : public QuickWindowTest {
protected:
    QQuickWindow *openList(FakeSlots *fake)
    {
        /* The window goes before the machine it shows */
        window.reset();
        machine.reset(fake);
        QQuickWindow *window = open("SlotListWindow { visible: true }\n", {
                                                                              { QStringLiteral("machine"), QVariant::fromValue<QObject *>(fake) },
        });
        if (window)
            list = window->findChild<SlotList *>();
        return window;
    }

    /* The bus segment that shows a name */
    static QQuickItem *segment(QQuickWindow *window, const char *name)
    {
        QQuickItem *item = textItem(window->contentItem(), QString::fromLatin1(name));
        while (item && !item->inherits("QQuickAbstractButton"))
            item = item->parentItem();
        return item;
    }

    std::unique_ptr<FakeSlots> machine;
    SlotList                  *list = nullptr;
};

/* The field whose accessible name is name */
QQuickItem *
fieldNamed(QQuickWindow *window, const QString &name)
{
    return findItem(window->contentItem(), [&name](const QQuickItem *item) {
        return QByteArray(item->metaObject()->className()).contains("TextField") && (item->property("placeholderText").toString() == name);
    });
}

}

/* It says which machine it reads and whether it runs, and shows a page of
   rows from the first address */
TEST_F(MemoryWindowUi, ShowsAPageOfTheMachine)
{
    QQuickWindow *window = openViewer();
    ASSERT_NE(window, nullptr);
    ASSERT_NE(view, nullptr);

    const QStringList texts = shownTexts(window);
    for (const char *text : { "Memory viewer", "MS-DOS 6.22", "Running", "A developer tool. It only reads.", "Address", "Physical memory",
                              "Refresh while it runs", "4 times a second", "Hex bytes", "Text", "00000000", "0F", "a match",
                              "changed since the last refresh", "Copy the selection", "Save a range…" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_GT(view->rows(), 10);
    EXPECT_EQ(window->title(), QString::fromUtf8("Memory viewer – MS-DOS 6.22"));

    memory.setRunning(false);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Paused")));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* Where the frame is merged, 16 px and the bar's divider stand before the
   system's buttons, after the bar's last words (board 20) */
TEST_F(MemoryWindowUi, ADividerKeepsTheSystemsButtonsApart)
{
    const Host::System   other = Host::System::Other;
    FramePolicy::Desktop desktop;
    NativeFrame::readSettingWith([] { return int(FramePolicy::Choice::Automatic); });
    NativeFrame::pretend(&other, &desktop);
    QQuickWindow *window = openViewer();
    NativeFrame::pretend(nullptr, nullptr);
    NativeFrame::readSettingWith({});
    ASSERT_NE(window, nullptr);

    const SystemButtonsGap gap = gapBeforeSystemButtons(window, textItem(window->contentItem(), QStringLiteral("A developer tool. It only reads.")));
    EXPECT_GE(gap.room, 16);
    EXPECT_TRUE(gap.dividerBetween);
}

/* An address typed and Enter go there; a click on a byte selects it and the
   foot says what it is */
TEST_F(MemoryWindowUi, GoesToAnAddressAndSelectsAByte)
{
    QQuickWindow *window = openViewer();
    ASSERT_NE(window, nullptr);

    QQuickItem *address = findItem(window->contentItem(), [](const QQuickItem *item) {
        return QByteArray(item->metaObject()->className()).contains("TextField") && (item->property("unit").toString() == QStringLiteral("h"));
    });
    ASSERT_NE(address, nullptr);
    address->forceActiveFocus();
    address->setProperty("text", QStringLiteral("B800:0000"));
    QTest::keyClick(window, Qt::Key_Return);
    settle(window);

    EXPECT_EQ(view->address(), 0xb8000);
    QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("000B8000")));
    EXPECT_TRUE(texts.contains(QString::fromUtf8("000B8000 · 20h · 32 · \" \"")));

    /* The ninth byte of the second row */
    QQuickItem *row = findItem(window->contentItem(), [](const QQuickItem *item) {
        return QByteArray(item->metaObject()->className()).startsWith("HexRow") && (item->property("addressText") == QStringLiteral("000B8010"));
    });
    ASSERT_NE(row, nullptr);
    const QList<QQuickItem *> bytes = findItems(row, [](const QQuickItem *item) { return QByteArray(item->metaObject()->className()).startsWith("HexMark"); });
    ASSERT_EQ(bytes.size(), 16);
    ASSERT_TRUE(clickItem(window, bytes[8]));
    settle(window);
    EXPECT_EQ(view->selectionStart(), 0xb8018);
    EXPECT_TRUE(shownTexts(window).contains(QString::fromUtf8("000B8018 · 20h · 32 · \" \"")));
    snap(window, "memory");

    /* The arrow keys move it, Shift takes in more */
    QTest::keyClick(window, Qt::Key_Right, Qt::ShiftModifier);
    QTest::keyClick(window, Qt::Key_Right, Qt::ShiftModifier);
    settle(window);
    EXPECT_EQ(view->selectionLength(), 3);
    ASSERT_TRUE(clickText(window, QStringLiteral("Copy the selection")));
    EXPECT_EQ(QGuiApplication::clipboard()->text(), QStringLiteral("20 17 50"));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* Bytes found are selected and counted, Enter going on to the next */
TEST_F(MemoryWindowUi, FindsBytesAndGoesThroughTheMatches)
{
    QQuickWindow *window = openViewer();
    ASSERT_NE(window, nullptr);

    QQuickItem *find = fieldNamed(window, QStringLiteral("Find bytes, such as 44 17"));
    ASSERT_NE(find, nullptr);
    find->forceActiveFocus();
    find->setProperty("text", QStringLiteral("6B 17"));
    QTest::keyClick(window, Qt::Key_Return);
    ASSERT_TRUE(QTest::qWaitFor([this] { return !view->searching() && (view->matchCount() >= 0); }, 5000));
    settle(window);

    EXPECT_EQ(view->matchCount(), 2);
    EXPECT_EQ(view->selectionLength(), 2);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("1 of 2")));
    snap(window, "memory-found");

    QTest::keyClick(window, Qt::Key_Return);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("2 of 2")));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* What isn't hex is found as text, without a click on Text first */
TEST_F(MemoryWindowUi, FindsWhatIsNotHexAsText)
{
    memory.poke(0x7c03, QByteArrayLiteral("MSDOS5.0"));
    QQuickWindow *window = openViewer();
    ASSERT_NE(window, nullptr);

    QQuickItem *find = fieldNamed(window, QStringLiteral("Find bytes, such as 44 17"));
    ASSERT_NE(find, nullptr);
    find->forceActiveFocus();
    find->setProperty("text", QStringLiteral("MSDOS"));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Not hex; Enter finds it as text")));

    QTest::keyClick(window, Qt::Key_Return);
    ASSERT_TRUE(QTest::qWaitFor([this] { return !view->searching() && (view->matchCount() >= 0); }, 5000));
    EXPECT_EQ(view->findKind(), MemoryView::Text);
    EXPECT_EQ(view->matchCount(), 1);
    EXPECT_EQ(view->selectionStart(), 0x7c03);
}

/* Bytes that change while it runs are underlined at the next refresh */
TEST_F(MemoryWindowUi, MarksWhatChangesWhileItRuns)
{
    QQuickWindow *window = openViewer();
    ASSERT_NE(window, nullptr);
    view->setRate(10);
    ASSERT_TRUE(view->goTo(QStringLiteral("B8000")));
    settle(window);

    memory.poke(0xb8008, QByteArrayLiteral("Z"));
    ASSERT_TRUE(QTest::qWaitFor([this] { return view->data(view->index(0), MemoryView::ChangedRole).toInt() != 0; }, 2000));
    settle(window);
    const QList<QQuickItem *> changed = findItems(window->contentItem(), [](const QQuickItem *item) {
        return QByteArray(item->metaObject()->className()).startsWith("HexMark") && item->property("changed").toBool();
    });
    /* The byte, and the sample in the foot */
    EXPECT_EQ(changed.size(), 2);
}

/* It opens on the PCI cards, under the board's columns; a bus the machine
   lacks is greyed out */
TEST_F(SlotListWindowUi, ShowsTheCardsOfTheBusesItHas)
{
    QQuickWindow *window = openList(FakeSlots::board());
    ASSERT_NE(window, nullptr);
    ASSERT_NE(list, nullptr);

    const QStringList texts = shownTexts(window);
    for (const char *text : { "Slot list", "Windows 98 SE gaming", "PCI", "MCA", "EISA", "Slot", "Card", "Maker and device", "IRQ", "Kind",
                              "00:0B.0", "slot 2", "Realtek RTL8139C+", "10EC:8139", "10", "Network", "Not routed",
                              "What the machine sees in its slots right now. It only reads.", "Copy as text" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_EQ(window->title(), QString::fromUtf8("Slot list – Windows 98 SE gaming"));

    QQuickItem *mca = segment(window, "MCA");
    ASSERT_NE(mca, nullptr);
    EXPECT_FALSE(mca->isEnabled());
    QQuickItem *eisa = segment(window, "EISA");
    ASSERT_NE(eisa, nullptr);
    EXPECT_TRUE(eisa->isEnabled());
    snap(window, "slots");
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* How a card's slot wires each interrupt pin shows whole under its name */
TEST_F(SlotListWindowUi, ShowsHowEachSlotWiresItsPins)
{
    QQuickWindow *window = openList(FakeSlots::wired());
    ASSERT_NE(window, nullptr);

    QQuickItem *name = textItem(window->contentItem(), QStringLiteral("Realtek RTL8139C+"));
    ASSERT_NE(name, nullptr);
    for (const char *wired : { "INTA → PIRQ B → IRQ 10", "INTC → IRQ 5, direct", "INTD → inside the chipset" }) {
        QQuickItem *pin = textItem(window->contentItem(), QString::fromUtf8(wired));
        ASSERT_NE(pin, nullptr) << wired << qPrintable(shownTexts(window).join(", "));
        EXPECT_FALSE(pin->property("truncated").toBool()) << wired;
        EXPECT_GT(pin->mapToScene({}).y(), name->mapToScene({}).y() + name->height() - 1) << wired;
    }
    snap(window, "slots-wired");
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* A click on a bus shows its cards; one the machine lacks does nothing.
   The list copies as text, and the link says it did */
TEST_F(SlotListWindowUi, SwitchesBusesAndCopiesAsText)
{
    QQuickWindow *window = openList(FakeSlots::board());
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickItem(window, segment(window, "EISA")));
    settle(window);
    EXPECT_EQ(list->bus(), MachineSlots::Eisa);
    const QStringList texts = shownTexts(window);
    for (const char *text : { "Adapter ID", "Setup file", "System board", "!ACR1201.CFG", "Adaptec AHA-1740", "ADP0000" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("Maker and device")));

    ASSERT_TRUE(clickItem(window, segment(window, "MCA")));
    settle(window);
    EXPECT_EQ(list->bus(), MachineSlots::Eisa);

    ASSERT_TRUE(clickText(window, QStringLiteral("Copy as text")));
    settle(window);
    EXPECT_TRUE(QGuiApplication::clipboard()->text().startsWith(QStringLiteral("Windows 98 SE gaming, EISA slots\n")));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Copied")));
    snap(window, "slots-eisa");
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* Ctrl+C copies the list too, and the link says it did */
TEST_F(SlotListWindowUi, CopiesWithTheKeys)
{
    QQuickWindow *window = openList(FakeSlots::board());
    ASSERT_NE(window, nullptr);
    QGuiApplication::clipboard()->clear();

    QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
    settle(window);
    EXPECT_TRUE(QGuiApplication::clipboard()->text().startsWith(QStringLiteral("Windows 98 SE gaming, PCI slots\n")));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Copied")));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* An MCA machine opens on MCA with its setup bytes */
TEST_F(SlotListWindowUi, OpensOnTheBusTheMachineHas)
{
    QQuickWindow *window = openList(FakeSlots::mca());
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(list->bus(), MachineSlots::Mca);
    const QStringList texts = shownTexts(window);
    for (const char *text : { "Setup bytes", "01 3E 00 00", "@DDFF.ADF", "IBM PS/2 ESDI Fixed Disk Controller" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(segment(window, "PCI")->isEnabled());
    snap(window, "slots-mca");
}

/* A machine's window may ask for a bus by its name; one the machine lacks
   leaves the bus shown as it is */
TEST_F(SlotListWindowUi, ShowsABusByItsName)
{
    QQuickWindow *window = openList(FakeSlots::board());
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(QMetaObject::invokeMethod(window, "showBus", Q_ARG(QVariant, QStringLiteral("eisa"))));
    EXPECT_EQ(list->bus(), MachineSlots::Eisa);
    ASSERT_TRUE(QMetaObject::invokeMethod(window, "showBus", Q_ARG(QVariant, QStringLiteral("MCA"))));
    EXPECT_EQ(list->bus(), MachineSlots::Eisa);
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* A machine without the buses, or too busy to read, says so */
TEST_F(SlotListWindowUi, SaysWhenThereIsNothingToShow)
{
    QQuickWindow *window = openList(new FakeSlots);
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("This machine has no PCI, MCA or EISA slots.")));

    auto *busy = FakeSlots::board();
    busy->busy = true;
    window     = openList(busy);
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("The machine is busy. Its slots show when they can be read.")));

    busy->busy = false;
    list->refresh();
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Realtek RTL8139C+")));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
