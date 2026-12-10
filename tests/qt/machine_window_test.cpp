/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the machine's window on a fake machine, offscreen:
 *          its bars, frames, pausing, closing, messages, menus, notices,
 *          narrow widths and other screens.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "quick/qt_quick_framefullscreen.hpp"
#include "quick/qt_quick_guestscreen.hpp"
#include "quick/qt_quick_windowframe.hpp"

#include <QGuiApplication>
#include <QJSValue>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWindow>

extern "C" {
#include <86box/86box.h>
}

using namespace machineui;

namespace {

class MachineWindowTest : public ::testing::Test {
protected:
    /* Under the system's frame unless a test says otherwise, so the bar's
       room does not hang on the desktop the tests run on */
    void SetUp() override
    {
        NativeFrame::readSettingWith([this] { return frameSetting; });
        open();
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
    }

    QStringList texts()
    {
        settle(window);
        return shownTexts(window);
    }

    /* The text shows within a while, such as a tip after its delay */
    bool shownSoon(const QString &text)
    {
        return QTest::qWaitFor([&] { return shownTexts(window).contains(text); }, 3000);
    }

    void TearDown() override
    {
        NativeFrame::readSettingWith({});
        EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
    }

    int frameSetting = int(FramePolicy::Choice::System);

    Complaints               collecting;
    FakeMachine              machine;
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
    QQuickWindow            *window = nullptr;
};

}

TEST_F(MachineWindowTest, ShowsTheMachineAndItsFrames)
{
    static_cast<PaintedFrames *>(machine.screen()->frames())->draw({ 640, 480 }, qRgb(200, 0, 0));
    // The picture's size is the device strip's, which MachineWindowStrip tests
    const QStringList shown = texts();
    for (const char *text : { "MS-DOS 6.22", "100%", "Pause", "Ctrl+Alt+Del", "Send keys", "Power" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << ": " << shown.join(", ").toStdString();
    const QImage picture = window->grabWindow();
    EXPECT_EQ(picture.pixelColor(picture.width() / 2, picture.height() / 2), QColor(200, 0, 0));
}

/* A first picture after the window is up sits in the screen's area, under
   the bar, with every renderer: the software one placed it at the window's
   corner */
TEST_F(MachineWindowTest, AFirstPictureLaterSitsInTheScreensArea)
{
    static_cast<PaintedFrames *>(machine.screen()->frames())->draw({ 640, 480 }, qRgb(200, 0, 0));
    settle(window);
    const QImage picture = window->grabWindow();
    EXPECT_NE(picture.pixelColor(5, 5), QColor(200, 0, 0));
    EXPECT_EQ(picture.pixelColor(picture.width() / 2, picture.height() / 2), QColor(200, 0, 0));
}

TEST_F(MachineWindowTest, TheWayBackToTheLibraryIsDrawnInFullStrength)
{
    const QQuickItem *icon = findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("grid")));
    ASSERT_NE(icon, nullptr);
    const QImage picture = window->grabWindow();
    const QRect  area    = icon->mapRectToScene(QRectF(0, 0, icon->width(), icon->height())).toAlignedRect();
    const QColor drawn   = icon->property("color").value<QColor>();
    /* Its lines meet whole pixels, so some show the icon's own color rather
       than a blur halfway to the bar's */
    int full = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            full += qAbs(picture.pixelColor(x, y).lightness() - drawn.lightness()) < 24;
    EXPECT_GE(full, 24);
}

TEST_F(MachineWindowTest, NoSpeedShowsBeforeItIsMeasured)
{
    // Such as while a message holds the machine as it starts
    machine.percent = -1;
    emit              machine.speedChanged();
    const QStringList shown = texts();
    EXPECT_FALSE(shown.contains("-1%")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("MS-DOS 6.22"));
}

/* The speed is a bare figure while the machine keeps up; under the pointer
   it says what the figure is */
TEST_F(MachineWindowTest, TheSpeedSaysWhatItIsUnderThePointer)
{
    EXPECT_TRUE(texts().contains("100%"));
    hover(window, findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("100%"))));
    EXPECT_TRUE(shownSoon(QStringLiteral("100% speed"))) << texts().join(", ").toStdString();
}

/* When it drops, the words come first */
TEST_F(MachineWindowTest, ASlowMachineSaysSoBeforeItsSpeed)
{
    machine.percent = 62;
    emit              machine.speedChanged();
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Slow, 62%")) << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains("62%"));
}

/* The way back says where it goes, and is the first to shorten: a bar a
   little too narrow for every name keeps all but it */
TEST_F(MachineWindowTest, TheWayBackIsNamedLibraryAndShortensFirst)
{
    window->setWidth(1200);
    ASSERT_TRUE(texts().contains("Library")) << texts().join(", ").toStdString();
    ASSERT_TRUE(clickText(window, QStringLiteral("Library")));
    EXPECT_TRUE(machine.calls.contains("showLibrary"));
    int width = 1200;
    while (width > window->minimumWidth() && texts().contains("Library"))
        window->setWidth(width -= 4);
    const QStringList shown = texts();
    EXPECT_FALSE(shown.contains("Library"));
    for (const char *named : { "Send keys", "Pause", "Power", "100%", "MS-DOS 6.22" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(named))) << named << " at " << width;
    EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("grid"))), nullptr);
}

TEST_F(MachineWindowTest, TheMachineHasTheKeyboardFromTheStart)
{
    window->requestActivate();
    settle(window);
    QTest::keyClick(window, Qt::Key_Delete);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Delete)) << machine.recorded.keys.size();
}

TEST_F(MachineWindowTest, TheLibrarysKeysGoToTheGuest)
{
    // The command palette, Hardware and Next disk are the library's; in a
    // machine's window the program inside gets them
    QSignalSpy hardware(&machine, &Machine::hardwareRequested);
    window->requestActivate();
    settle(window);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_PageDown, Qt::ControlModifier);
    for (const int key : { Qt::Key_K, Qt::Key_E, Qt::Key_PageDown })
        EXPECT_TRUE(machine.recorded.keys.contains(key)) << key;
    EXPECT_EQ(hardware.count(), 0);
}

/* Once any of the window's menus closes, the keys go back to the guest, as
   they do after the strip's */
TEST_F(MachineWindowTest, TheKeysGoBackToTheGuestAfterAnyMenu)
{
    window->requestActivate();
    settle(window);
    const QList<std::pair<QString, QString>> menus {
        { QStringLiteral("More"),      QStringLiteral("Change hardware…") },
        { QStringLiteral("Power"),     QStringLiteral("Restart")            },
        { QStringLiteral("Send keys"), QStringLiteral("Paste as typing")    }
    };
    int key = Qt::Key_A;
    for (const auto &[button, item] : menus) {
        if (button == QStringLiteral("More"))
            ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
        else
            ASSERT_TRUE(clickText(window, button));
        ASSERT_TRUE(texts().contains(item)) << qPrintable(button);
        QTest::keyClick(window, Qt::Key_Escape);
        ASSERT_TRUE(gone(window, item)) << qPrintable(button);
        QTest::keyClick(window, Qt::Key(key));
        EXPECT_TRUE(machine.recorded.keys.contains(key)) << qPrintable(button);
        key++;
    }

    // A dialog a menu opened
    ASSERT_TRUE(clickText(window, QStringLiteral("Power")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Restart")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Restart MS-DOS 6.22?")));
    QTest::keyClick(window, Qt::Key_X);
    EXPECT_FALSE(machine.recorded.keys.contains(Qt::Key_X));
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(gone(window, QStringLiteral("Restart MS-DOS 6.22?")));
    QTest::keyClick(window, Qt::Key_W);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_W));

    // A submenu: Escape steps back to the menu it hangs from, which keeps
    // the keys, then closes that one
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Help and About")));
    QTest::keyClick(window, Qt::Key_Up);
    QTest::keyClick(window, Qt::Key_Right);
    ASSERT_TRUE(texts().contains(QStringLiteral("About Beigebox")));
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(gone(window, QStringLiteral("About Beigebox")));
    ASSERT_TRUE(texts().contains(QStringLiteral("Change hardware…")));
    QTest::keyClick(window, Qt::Key_Y);
    EXPECT_FALSE(machine.recorded.keys.contains(Qt::Key_Y));
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(gone(window, QStringLiteral("Change hardware…")));
    QTest::keyClick(window, Qt::Key_Z);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Z));
}

/* A menu's highlight lands on the items it shows, past hidden ones: More's
   Devices, hidden while the strip shows, and the items of Help and About
   shown only in some builds */
TEST_F(MachineWindowTest, TheHighlightPassesOverHiddenItems)
{
    const auto highlighted = [this] {
        settle(window);
        QStringList                             found;
        const std::function<void(QQuickItem *)> look = [&](QQuickItem *item) {
            if (!item->isVisible())
                return;
            if (item->inherits("QQuickMenuItem") && item->property("highlighted").toBool())
                found << item->property("text").toString();
            for (QQuickItem *child : item->childItems())
                look(child);
        };
        look(window->contentItem());
        return found;
    };
    window->requestActivate();
    settle(window);

    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    settle(window);
    QTest::keyClick(window, Qt::Key_Down);
    EXPECT_EQ(highlighted(), QStringList { QStringLiteral("Full screen") });
    QTest::keyClick(window, Qt::Key_Down);
    EXPECT_EQ(highlighted(), QStringList { QStringLiteral("Change hardware…") });
    QTest::keyClick(window, Qt::Key_Up);
    EXPECT_EQ(highlighted(), QStringList { QStringLiteral("Full screen") });

    // Without documentation, with and without the update check: from
    // Keyboard shortcuts, Down passes over the hidden ones
    for (const bool checks : { true, false }) {
        const QString next = checks ? QStringLiteral("Check for updates…") : QStringLiteral("About Beigebox");
        machine.checks     = checks;
        open();
        window->requestActivate();
        ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
        settle(window);
        ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Help and About")));
        EXPECT_TRUE(highlighted().contains("Keyboard shortcuts")) << qPrintable(highlighted().join(", "));
        QTest::keyClick(window, Qt::Key_Up);
        EXPECT_TRUE(highlighted().contains("Keyboard shortcuts")) << qPrintable(highlighted().join(", "));
        QTest::keyClick(window, Qt::Key_Down);
        EXPECT_TRUE(highlighted().contains(next)) << qPrintable(highlighted().join(", "));
    }
}

TEST_F(MachineWindowTest, PausedByHandOffersResume)
{
    machine.reason = Machine::ByUser;
    emit              machine.runStateChanged();
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Paused"));
    EXPECT_TRUE(shown.contains("The screen is frozen as it was. No time passes inside."));
    ASSERT_TRUE(clickText(window, QStringLiteral("Resume")));
    EXPECT_TRUE(machine.calls.contains("paused:false")) << machine.calls.join(", ").toStdString();
}

TEST_F(MachineWindowTest, KeyHintsShowTheirBindings)
{
    machine.shortcuts.insert(QStringLiteral("pause"), QStringLiteral("Ctrl Shift P"));
    machine.shortcuts.insert(QStringLiteral("paste_as_typing"), QStringLiteral("Ctrl Shift V"));
    open();
    ASSERT_TRUE(clickText(window, QStringLiteral("Send keys")));
    QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Ctrl Shift V")) << shown.join(", ").toStdString();
    QTest::keyClick(window, Qt::Key_Escape);
    machine.reason = Machine::ByUser;
    emit machine.runStateChanged();
    shown = texts();
    EXPECT_TRUE(shown.contains("Ctrl Shift P")) << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains("Space"));
}

TEST_F(MachineWindowTest, PausedInTheBackgroundSaysWhyAndWhereToChangeIt)
{
    QSignalSpy preferences(&machine, &Machine::preferencesRequested);
    machine.reason = Machine::InBackground;
    emit machine.runStateChanged();
    EXPECT_TRUE(texts().contains("while Beigebox is in the background"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Change")));
    // At "Pause machines while Beigebox is in the background"
    ASSERT_EQ(preferences.count(), 1);
    EXPECT_EQ(preferences.first().value(0).toString(), QStringLiteral("start"));
}

TEST_F(MachineWindowTest, ClosingAsksWhatHappensToTheMachine)
{
    machine.closeFlow.kept = CloseFlow::Asks;
    window->close();
    EXPECT_TRUE(texts().contains("MS-DOS 6.22 is still running"));
    // A slip on Close can't turn the machine off for good
    EXPECT_TRUE(texts().contains("Shut it down is never kept as the answer: it is asked every time."));
    EXPECT_TRUE(window->isVisible());
    EXPECT_TRUE(machine.calls.contains("dialogOpen:true"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Pause it")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Always do this for this machine")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Close window")));
    settle(window);
    EXPECT_TRUE(machine.calls.contains(QStringLiteral("close:%1,1").arg(int(CloseFlow::PauseIt)))) << machine.calls.join(", ").toStdString();
    EXPECT_TRUE(machine.calls.contains("dialogOpen:false"));
}

TEST_F(MachineWindowTest, ClosingWhileTheMouseIsCapturedSaysHowToFreeIt)
{
    machine.closeFlow.kept = CloseFlow::Refused;
    window->close();
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Press")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("Ctrl End"));
    EXPECT_TRUE(shown.contains("to free the mouse, then close the window."));
    EXPECT_TRUE(window->isVisible());
}

TEST_F(MachineWindowTest, ClosesWhenTheMachineIsTakenCareOf)
{
    emit machine.closeFlow.windowCloseRequested();
    settle(window);
    EXPECT_FALSE(window->isVisible());
}

TEST_F(MachineWindowTest, ShowsTheEmulatorsMessages)
{
    MessageContent content;
    content.kind    = MessageContent::Error;
    content.title   = QStringLiteral("The disk image can't be opened");
    content.details = QStringLiteral("cdrom_image: bad header");
    machine.shown.post(content);
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("The disk image can't be opened"));
    EXPECT_TRUE(shown.contains("OK"));
    // Like any dialog it holds the window, which the library hears of
    EXPECT_TRUE(machine.calls.contains("dialogOpen:true")) << machine.calls.join(", ").toStdString();
    ASSERT_TRUE(clickText(window, QStringLiteral("OK")));
    settle(window);
    EXPECT_TRUE(machine.calls.contains("dialogOpen:false"));
}

TEST_F(MachineWindowTest, MoreTicksFastForward)
{
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    const QStringList shown = texts();
    for (const char *text : { "Change hardware…", "Keep the 4:3 shape", "Fast forward", "Ctrl F12", "Screen", "Tools" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << ": " << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains("Its own"));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Fast forward")));
    EXPECT_TRUE(machine.calls.contains("fastForward:true"));
}

/* Help and About starts with every keyboard shortcut, as Help does in the
   Library: Preferences' full list */
TEST_F(MachineWindowTest, HelpListsTheKeyboardShortcuts)
{
    QSignalSpy wanted(&machine, &Machine::preferencesRequested);
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    settle(window);
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Help and About")));
    settle(window);
    const QQuickItem *keys  = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Keyboard shortcuts")));
    const QQuickItem *about = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("About Beigebox")));
    ASSERT_NE(keys, nullptr) << texts().join(", ").toStdString();
    ASSERT_NE(about, nullptr);
    EXPECT_LT(keys->mapToScene({}).y(), about->mapToScene({}).y());
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Keyboard shortcuts")));
    ASSERT_EQ(wanted.count(), 1);
    EXPECT_EQ(wanted.first().value(0).toString(), QStringLiteral("shortcuts"));
}

/* A menu item with a line under it and a long key shows its words whole,
   clear of the key, in a narrow window too: the menu kept its least width,
   then rounded the words' room down, and cut "Save a raw screenshot" short */
TEST_F(MachineWindowTest, AnItemWithALineUnderItShowsItsWordsWhole)
{
    machine.shortcuts.insert(QStringLiteral("raw_screenshot"), QStringLiteral("Ctrl Shift F11"));
    open();
    window->resize(640, 520);
    settle(window);
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    settle(window);
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Tools")));
    settle(window);

    // Where an item's words are drawn, whole
    const auto drawn = [](QQuickItem *item, const QString &text) {
        const QQuickItem *label = findItem(item, itemWith("QQuickText", "text", text));
        EXPECT_NE(label, nullptr) << qPrintable(text);
        if (!label)
            return QRectF();
        EXPECT_FALSE(label->property("truncated").toBool()) << qPrintable(text);
        return label->mapRectToScene(QRectF(0, 0, label->property("contentWidth").toReal(), label->property("contentHeight").toReal()));
    };
    QQuickItem *item = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Save a raw screenshot")));
    ASSERT_NE(item, nullptr) << texts().join(", ").toStdString();
    const QRectF words = drawn(item, QStringLiteral("Save a raw screenshot"));
    const QRectF key   = drawn(item, QStringLiteral("Ctrl Shift F11"));
    EXPECT_FALSE(words.intersects(key));
    EXPECT_LE(key.right(), item->mapRectToScene(QRectF(0, 0, item->width(), item->height())).right());
    drawn(item, item->property("subtext").toString());
}

TEST_F(MachineWindowTest, HelpOffersDocumentationOnlyWhereTheBuildNamesIt)
{
    for (const QString &address : { QString(), QStringLiteral("https://docs.example/") }) {
        machine.docs = address;
        open();
        ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
        settle(window);
        ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Help and About")));
        settle(window);
        EXPECT_EQ(texts().contains("Documentation"), !address.isEmpty()) << address.toStdString();
        if (!address.isEmpty()) {
            ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Documentation")));
            EXPECT_TRUE(machine.calls.contains("openDocumentation"));
        }
    }
}

TEST_F(MachineWindowTest, AMonitorWithAShapeOfItsOwnGetsThreeChoices)
{
    machine.screen()->showPicture(false, MachineScreen::Tube, QStringLiteral("5:4"));
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Its own"));
    EXPECT_FALSE(shown.contains("Keep the 4:3 shape"));
    ASSERT_TRUE(clickText(window, QStringLiteral("As drawn")));
    EXPECT_EQ(machine.screen()->shape(), MachineScreen::AsDrawn);
}

TEST_F(MachineWindowTest, AWindowThatHugsItsPictureCanBeSizedAndMaximised)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    const QSize hugged(640, 350 + qRound(window->property("barsHeight").toReal()));
    EXPECT_EQ(window->size(), hugged);
    // The window manager offers to size and maximise it, as any window
    EXPECT_LT(window->minimumWidth(), 640);
    EXPECT_LT(window->minimumHeight(), hugged.height());
    EXPECT_GT(window->maximumWidth(), 10000);
    EXPECT_GT(window->maximumHeight(), 10000);
}

/* A hugging window went to a new picture's size its width first, through
   an in-between size, and macOS redrew it for each: it goes in one step */
TEST_F(MachineWindowTest, AHuggingWindowGoesStraightToTheGuestsNewSize)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    WindowSizes sizes(window);
    machine.screen()->setWantedSize(QSize(720, 400));
    settle(window);
    const QSize hugged(720, 400 + qRound(window->property("barsHeight").toReal()));
    EXPECT_EQ(sizes.seen, QList<QSize> { hugged });
}

/* Sized by hand, the window keeps its size as the guest changes mode, until
   a size is picked again, the one it has too */
TEST_F(MachineWindowTest, AWindowSizedByHandKeepsItsSizeUntilASizeIsPicked)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    const int bars = qRound(window->property("barsHeight").toReal());
    window->resize(760, 600);
    settle(window);
    machine.screen()->setWantedSize(QSize(720, 400));
    settle(window);
    EXPECT_EQ(window->size(), QSize(760, 600));
    machine.screen()->setScale(1);
    settle(window);
    EXPECT_EQ(window->size(), QSize(720, 400 + bars));
    machine.screen()->setWantedSize(QSize(640, 350));
    settle(window);
    EXPECT_EQ(window->size(), QSize(640, 350 + bars));
}

/* At a size of its own, such as 1x, the picture keeps it in a larger window,
   centred on black */
TEST_F(MachineWindowTest, APictureAtASizeOfItsOwnIsCentredInALargerWindow)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setPlacing(ScreenFit::Stretch, 0, 0, true);
    machine.screen()->setScale(1);
    settle(window);
    const int bars = qRound(window->property("barsHeight").toReal());
    window->resize(800, 350 + bars + 100);
    settle(window);
    auto *guest = window->findChild<GuestScreen *>();
    ASSERT_NE(guest, nullptr);
    EXPECT_EQ(guest->pictureRect(), QRectF(80, 50, 640, 350));
}

/* Maximised, it is maximised for the machine too; back, it hugs the
   picture the guest has then */
TEST_F(MachineWindowTest, AHuggingWindowMaximisesAndComesBackToItsPicture)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    const int bars = qRound(window->property("barsHeight").toReal());
    window->setWindowStates(Qt::WindowMaximized);
    settle(window);
    ASSERT_EQ(window->visibility(), QWindow::Maximized);
    EXPECT_TRUE(machine.screen()->maximized());
    EXPECT_FALSE(window->property("plain").toBool());
    EXPECT_GT(window->width(), 640);
    machine.screen()->setWantedSize(QSize(720, 400));
    settle(window);
    EXPECT_NE(window->size(), QSize(720, 400 + bars));
    window->setWindowStates(Qt::WindowNoState);
    settle(window);
    EXPECT_EQ(window->size(), QSize(720, 400 + bars));
    EXPECT_FALSE(machine.screen()->maximized());
}

/* macOS calls a window zoomed once its frame is as large as it may be, and
   Qt reports that as maximised: one at its picture's size is still the
   plain window it was, and the machine isn't told it is maximised */
TEST_F(MachineWindowTest, AWindowCalledMaximisedAtItsPicturesSizeIsStillPlain)
{
    window->setWindowStates(Qt::WindowMaximized);
    settle(window);
    const QSize largest = window->size();
    window->setWindowStates(Qt::WindowNoState);
    settle(window);
    const int bars = qRound(window->property("barsHeight").toReal());
    machine.screen()->setWantedSize(QSize(largest.width(), largest.height() - bars));
    machine.screen()->setScale(1);
    settle(window);
    ASSERT_EQ(window->size(), largest);
    window->setWindowStates(Qt::WindowMaximized);
    settle(window);
    ASSERT_EQ(window->visibility(), QWindow::Maximized);
    EXPECT_FALSE(machine.screen()->maximized());
    EXPECT_TRUE(window->property("plain").toBool());
}

/* macOS's green button, its menu and the system's keys go to full screen on
   their own: the window lets go of its limits as the system begins */
TEST_F(MachineWindowTest, AWindowLetsGoOfItsLimitsAsTheSystemBeginsFullScreen)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    ASSERT_GT(window->minimumWidth(), 0);
    auto *frame = window->findChild<FrameFullScreen *>();
    ASSERT_NE(frame, nullptr);
    emit frame->entering();
    EXPECT_EQ(window->minimumSize(), QSize(0, 0));
}

/* Full screen hides the bars: a hugging window was sized to its bare
   picture on the way, which macOS called maximised, and that called the
   full screen off before it was asked of the system */
TEST_F(MachineWindowTest, FullScreenDoesntSizeTheWindowToItsBarePicture)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    ASSERT_GT(window->height(), 350);
    WindowSizes sizes(window);
    machine.setFullScreen(true);
    settle(window);
    ASSERT_EQ(window->visibility(), QWindow::FullScreen);
    EXPECT_FALSE(sizes.seen.contains(QSize(640, 350))) << ::testing::PrintToString(sizes.seen);
    sizes.seen.clear();
    machine.setFullScreen(false);
    settle(window);
    ASSERT_EQ(window->visibility(), QWindow::Windowed);
    EXPECT_FALSE(sizes.seen.contains(QSize(640, 350))) << ::testing::PrintToString(sizes.seen);
}

TEST_F(MachineWindowTest, AWindowSizedByTheUserMaximises)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->fitWindow();
    settle(window);
    window->setWindowStates(Qt::WindowMaximized);
    settle(window);
    EXPECT_TRUE(machine.screen()->maximized());
    EXPECT_FALSE(window->property("plain").toBool());
    // Minimised, it keeps whether it was maximised
    window->setWindowStates(Qt::WindowMinimized);
    settle(window);
    EXPECT_TRUE(machine.screen()->maximized());
    window->setWindowStates(Qt::WindowNoState);
    settle(window);
    EXPECT_FALSE(machine.screen()->maximized());
}

TEST(WindowHug, LetsGoOfTheWindowBeforeItAsksForFullScreen)
{
    Complaints  collecting;
    FakeMachine machine;
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    const char *const qml = "Window {\n"
                            "    id: w\n"
                            "    property MachineScreen machineScreen\n"
                            "    property bool full: false\n"
                            "    WindowHug { id: hug; window: w; screen: w.machineScreen; smallest: Qt.size(400, 200); fullScreen: w.full }\n"
                            "}\n";
    QQmlEngine        engine;
    const QVariantMap properties {
        { "machineScreen", QVariant::fromValue<QObject *>(machine.screen()) }
    };
    auto  object = create(engine, qml, properties);
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->show();
    settle(window);
    EXPECT_EQ(window->size(), QSize(640, 350));
    EXPECT_EQ(window->minimumSize(), QSize(400, 200));
    // The window manager won't fill the display past the limits, so they
    // go while the window is still windowed
    window->setProperty("full", true);
    EXPECT_EQ(window->visibility(), QWindow::Windowed);
    EXPECT_EQ(window->minimumSize(), QSize(0, 0));
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

/* From asking for full screen until it is a window again, the window has
   no limits and changes none: the system sizes it then. The machine bar's
   narrowest width changes as the frame's buttons leave, and Qt set the
   buttons again midway */
TEST(WindowHug, ChangesNoLimitsInFullScreen)
{
    Complaints  collecting;
    const char *qml = "Window {\n"
                      "    id: w\n"
                      "    property size least: Qt.size(400, 200)\n"
                      "    property bool full: false\n"
                      "    WindowHug { window: w; smallest: w.least; fullScreen: w.full }\n"
                      "}\n";
    QQmlEngine  engine;
    auto        object = create(engine, qml);
    auto       *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->show();
    settle(window);
    ASSERT_EQ(window->minimumSize(), QSize(400, 200));
    window->setProperty("full", true);
    EXPECT_EQ(window->minimumSize(), QSize(0, 0));
    window->showFullScreen();
    settle(window);
    ASSERT_EQ(window->visibility(), QWindow::FullScreen);
    window->setProperty("least", QSizeF(500, 200));
    EXPECT_EQ(window->minimumSize(), QSize(0, 0));
    // Asked back, the limits wait for the window
    window->setProperty("full", false);
    EXPECT_EQ(window->minimumSize(), QSize(0, 0));
    window->showNormal();
    settle(window);
    EXPECT_EQ(window->minimumSize(), QSize(500, 200));
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

TEST_F(MachineWindowTest, TheSizeRowScalesTheScreen)
{
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickText(window, QStringLiteral("2×")));
    EXPECT_EQ(machine.screen()->sizing(), MachineScreen::Scaled);
    EXPECT_EQ(machine.screen()->scale(), 3);
    EXPECT_FALSE(machine.screen()->resizable());
}

/* Shut down presses the power button; a system that ignores it leaves the
   status saying so, in place of the speed, with Turn off now beside it,
   which asks first */
TEST_F(MachineWindowTest, AskedToShutDownShowsUntilTheMachineGoesOff)
{
    ASSERT_TRUE(clickText(window, QStringLiteral("Power")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Shut down")));
    EXPECT_TRUE(machine.calls.contains("pressPowerButton"));
    ASSERT_TRUE(gone(window, QStringLiteral("Presses its power button, so the system can close itself.")));
    QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Asked to shut down")) << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains("100%"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Turn off now")));
    EXPECT_TRUE(texts().contains("Turn MS-DOS 6.22 off now?")) << texts().join(", ").toStdString();
    EXPECT_FALSE(machine.calls.contains("turnOff"));
    // A restart answers it
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(gone(window, QStringLiteral("Turn MS-DOS 6.22 off now?")));
    machine.restart();
    EXPECT_FALSE(texts().contains("Asked to shut down"));
}

TEST_F(MachineWindowTest, AMachineWhoseButtonSuspendsIsAskedToSuspend)
{
    machine.button = Machine::Suspend;
    emit machine.hardwareChanged();
    ASSERT_TRUE(clickText(window, QStringLiteral("Power")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Suspend")));
    ASSERT_TRUE(gone(window, QStringLiteral("Presses its power button, which suspends it.")));
    EXPECT_TRUE(texts().contains("Asked to suspend")) << texts().join(", ").toStdString();
    EXPECT_TRUE(texts().contains("Turn off now"));
}

TEST_F(MachineWindowTest, RestartAsksFirstUnlessToldNotTo)
{
    ASSERT_TRUE(clickText(window, QStringLiteral("Power")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Restart")));
    EXPECT_TRUE(texts().contains("Restart MS-DOS 6.22?"));
    EXPECT_FALSE(machine.calls.contains("restart"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Don't ask again")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Restart")));
    EXPECT_TRUE(machine.calls.contains("restart"));
    EXPECT_FALSE(machine.closeFlow.confirmRestart());
}

TEST_F(MachineWindowTest, CarriesOutTheAppsCommands)
{
    emit machine.commandTriggered(QStringLiteral("pause"));
    emit machine.commandTriggered(QStringLiteral("copy_raw_screenshot"));
    emit machine.commandTriggered(QStringLiteral("send_ctrl_alt_esc"));
    EXPECT_EQ(machine.calls, QStringList({ "paused:true", "screenshot:1,1,0", "sendKeys:ctrl_alt_esc" }));
}

TEST_F(MachineWindowTest, PastesAsTypingByItsKeys)
{
    emit machine.commandTriggered(QStringLiteral("paste_as_typing"));
    EXPECT_EQ(machine.calls, QStringList({ "typeClipboard" }));
}

/* The input layer keeps every key of the window's own commands from the
   program in the machine, so each one must do something here */
TEST_F(MachineWindowTest, EveryCommandWithKeysInTheWindowIsCarriedOut)
{
    const QJSValue commands = window->property("commands").value<QJSValue>();
    for (const accelKey &binding : def_acc_keys) {
        if (binding.where == ACCEL_MACHINE_WINDOW) {
            EXPECT_TRUE(commands.property(QString::fromUtf8(binding.name)).isCallable()) << binding.name;
        }
    }
}

TEST_F(MachineWindowTest, ShowsTheEmulatorsNotices)
{
    emit              machine.notice(QStringLiteral("Mouse captured. %1 frees it."), QStringLiteral("Ctrl End"), QStringLiteral("mouse"));
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Mouse captured.")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("frees it."));
}

TEST_F(MachineWindowTest, ASavedScreenshotShowsItsCard)
{
    QTemporaryDir folder;
    const QString file = folder.filePath(QStringLiteral("msdos622-0015.png"));
    QImage        picture(64, 48, QImage::Format_RGB32);
    picture.fill(Qt::blue);
    ASSERT_TRUE(picture.save(file));
    emit              machine.saved.screenshotTaken(file, 0);
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Screenshot saved"));
    EXPECT_TRUE(shown.contains("msdos622-0015.png"));
    EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("check"))), nullptr);
    ASSERT_TRUE(clickText(window, QStringLiteral("Copy")));
    EXPECT_TRUE(machine.calls.contains("copyPicture:" + file));
}

/* While the mouse is captured the pointer can't reach the card in time:
   it says what frees the mouse and stays until a while after that */
TEST_F(MachineWindowTest, AScreenshotsCardStaysWhileTheMouseIsCaptured)
{
    machine.shortcuts.insert(QStringLiteral("release_mouse"), QStringLiteral("Ctrl End"));
    emit machine.keysChanged();
    /* Hidden until it shows, so found among every item */
    QQuickItem                       *card = nullptr;
    std::function<void(QQuickItem *)> look = [&](QQuickItem *item) {
        if (item->objectName() == QStringLiteral("screenshotCard"))
            card = item;
        for (QQuickItem *child : item->childItems())
            look(child);
    };
    look(window->contentItem());
    ASSERT_NE(card, nullptr);
    card->setProperty("lasting", 150);
    machine.pointer.isCaptured = true;
    emit machine.pointer.capturedChanged();
    QTemporaryDir folder;
    const QString file = folder.filePath(QStringLiteral("msdos622-0015.png"));
    QImage        picture(64, 48, QImage::Format_RGB32);
    picture.fill(Qt::blue);
    ASSERT_TRUE(picture.save(file));
    emit machine.saved.screenshotTaken(file, 0);
    QStringList shown = texts();
    for (const char *text : { "Screenshot saved", "Stays until", "Ctrl End", "frees the mouse" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << ": " << shown.join(", ").toStdString();
    QTest::qWait(500);
    EXPECT_TRUE(texts().contains("Screenshot saved"));

    machine.pointer.isCaptured = false;
    emit machine.pointer.capturedChanged();
    EXPECT_TRUE(texts().contains("Screenshot saved"));
    EXPECT_TRUE(gone(window, QStringLiteral("Screenshot saved")));
}

/* More makes the screen as it is now the machine's picture; the notice
   says so and offers Undo while it shows */
TEST_F(MachineWindowTest, MoreUsesTheScreenAsItsPictureWithUndo)
{
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Use this screen as its picture")));
    EXPECT_TRUE(machine.calls.contains("useScreenAsPicture"));
    emit machine.saved.pictureChosen(QString());
    EXPECT_TRUE(shownSoon(QStringLiteral("This screen is now its picture")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Undo")));
    EXPECT_TRUE(machine.calls.contains("undoPicture"));
}

/* The screenshot's card offers it as the machine's picture */
TEST_F(MachineWindowTest, AScreenshotsCardOffersItAsThePicture)
{
    QTemporaryDir folder;
    const QString file = folder.filePath(QStringLiteral("msdos622-0015.png"));
    QImage        picture(64, 48, QImage::Format_RGB32);
    picture.fill(Qt::blue);
    ASSERT_TRUE(picture.save(file));
    emit machine.saved.screenshotTaken(file, 0);
    ASSERT_TRUE(clickText(window, QStringLiteral("Use as its picture")));
    EXPECT_TRUE(machine.calls.contains("useAsPicture:" + file));
    emit machine.saved.pictureChosen(file);
    EXPECT_TRUE(shownSoon(QStringLiteral("This screenshot is now its picture")));
}

/* Each of the screenshot card's links shows whole inside it */
TEST_F(MachineWindowTest, TheScreenshotCardsLinksFitInIt)
{
    QTemporaryDir folder;
    const QString file = folder.filePath(QStringLiteral("msdos622-0015.png"));
    QImage        picture(64, 48, QImage::Format_RGB32);
    picture.fill(Qt::blue);
    ASSERT_TRUE(picture.save(file));
    emit        machine.saved.screenshotTaken(file, 0);
    QQuickItem *card = findItem(window->contentItem(), [](const QQuickItem *item) {
        return QString::fromLatin1(item->metaObject()->className()).startsWith(QStringLiteral("ScreenshotCard"));
    });
    ASSERT_NE(card, nullptr);
    settle(window);
    for (const char *link : { "Show in folder", "Copy", "Use as its picture" }) {
        const QQuickItem *text = findItem(card, itemWith("QQuickText", "text", QString::fromLatin1(link)));
        ASSERT_NE(text, nullptr) << link;
        const QRectF shown = text->mapRectToItem(card, QRectF(0, 0, text->implicitWidth(), text->height()));
        EXPECT_LE(shown.right(), card->width() - 8) << link;
        EXPECT_LE(shown.bottom(), card->height()) << link;
    }
}

TEST_F(MachineWindowTest, ANarrowWindowKeepsEveryButton)
{
    window->setWidth(1200);
    EXPECT_TRUE(texts().contains("Send keys"));
    window->setWidth(560);
    QStringList shown = texts();
    EXPECT_FALSE(shown.contains("Send keys"));
    window->setWidth(qMax(window->minimumWidth(), 300));
    shown = texts();
    EXPECT_FALSE(shown.contains("Power"));
    EXPECT_FALSE(shown.contains("Pause"));
    EXPECT_TRUE(shown.contains("Ctrl+Alt+Del"));
    for (const char *icon : { "grid", "pause", "keyboard", "camera", "expand", "power", "more" })
        EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickItem", "name", QString::fromLatin1(icon))), nullptr) << icon;
    // What the buttons need, with the name at its shortest and Full screen
    // named: a 640-wide guest's window still fits it
    EXPECT_GT(window->minimumWidth(), 300);
    EXPECT_LT(window->minimumWidth(), 600);
}

/* Where the bar is the title bar, the narrowest window grows by the
   frame's buttons, as on a Linux desktop here: the bar's own controls never reach
   them, and a stub of the name stays to read and to drag by */
TEST_F(MachineWindowTest, AMergedFramesButtonsWidenTheNarrowestWindow)
{
    const int            systemFrame = window->minimumWidth();
    const Host::System   other       = Host::System::Other;
    FramePolicy::Desktop desktop;
    frameSetting = int(FramePolicy::Choice::Automatic);
    NativeFrame::pretend(&other, &desktop);
    open();
    NativeFrame::pretend(nullptr, nullptr);

    /* Three round buttons 24 wide, 8 apart and 8 from the bar's end, and
       the divider before them, 8 from each side, in place of the bar's
       padding of 8 */
    EXPECT_NEAR(window->minimumWidth(), systemFrame + 3 * 24 + 2 * 8 + 2 * 8 + 1 + 8, 1);
    window->setWidth(window->minimumWidth());
    settle(window);
    const QQuickItem *minimize = findItem(window->contentItem(), itemWith("QQuickAbstractButton", "modelData", QStringLiteral("minimize")));
    const QQuickItem *more     = findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("more")));
    const QQuickItem *name     = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("MS-DOS 6.22")));
    ASSERT_NE(minimize, nullptr);
    ASSERT_NE(more, nullptr);
    ASSERT_NE(name, nullptr);
    EXPECT_LE(more->mapToScene(QPointF(more->width(), 0)).x(), minimize->mapToScene({}).x());
    EXPECT_GE(name->width(), 59);
}

/* A slip on More can't minimise the window: 16 px and the bar's divider
   stand between the bar's last control and the system's buttons */
TEST_F(MachineWindowTest, ADividerKeepsTheSystemsButtonsApart)
{
    const Host::System   other = Host::System::Other;
    FramePolicy::Desktop desktop;
    frameSetting = int(FramePolicy::Choice::Automatic);
    NativeFrame::pretend(&other, &desktop);
    open();
    NativeFrame::pretend(nullptr, nullptr);

    for (const int width : { 1200, window->minimumWidth() }) {
        window->setWidth(width);
        settle(window);
        const QQuickItem *minimize = findItem(window->contentItem(), itemWith("QQuickAbstractButton", "modelData", QStringLiteral("minimize")));
        const QQuickItem *more     = findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("more")));
        const QQuickItem *divider  = findItem(window->contentItem(), itemWith("QQuickItem", "objectName", QStringLiteral("systemDivider")));
        ASSERT_NE(minimize, nullptr);
        ASSERT_NE(more, nullptr);
        ASSERT_NE(divider, nullptr) << width;
        const qreal moreEnd  = more->mapToScene(QPointF(more->width(), 0)).x();
        const qreal line     = divider->mapToScene(QPointF(divider->width() / 2, 0)).x();
        const qreal buttons  = minimize->mapToScene({}).x() - 8;
        EXPECT_GE(buttons - moreEnd, 16) << width;
        EXPECT_GT(line, moreEnd) << width;
        EXPECT_LT(line, buttons) << width;
    }
}

/* From the narrowest up, the bar's controls stay in it and the name keeps
   its stub, also once what the bar shows changes, such as the speed once
   it is measured: the bar kept the room it measured first, and a machine
   that started unmeasured hid its More button under GNOME's */
TEST_F(MachineWindowTest, EveryWidthKeepsTheBarsControlsInIt)
{
    machine.percent = -1;
    open();
    machine.percent = 100;
    emit machine.speedChanged();
    settle(window);
    const QQuickItem *more = findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("more")));
    const QQuickItem *name = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("MS-DOS 6.22")));
    ASSERT_NE(more, nullptr);
    ASSERT_NE(name, nullptr);
    const int narrowest = window->minimumWidth();
    for (int width = narrowest; width <= narrowest + 160; width += 4) {
        window->setWidth(width);
        settle(window);
        /* The bar's padding is 8 */
        EXPECT_LE(more->mapToScene(QPointF(more->width(), 0)).x(), width - 8) << width;
        EXPECT_GE(name->width(), 59) << width;
    }
}

/* At its narrowest the bar has taken every step: the speed shows as its
   dot and the name is a stub; the window stopped a step short */
TEST_F(MachineWindowTest, TheNarrowestWindowTakesEveryStep)
{
    window->setWidth(window->minimumWidth());
    settle(window);
    const QQuickItem *name = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("MS-DOS 6.22")));
    ASSERT_NE(name, nullptr);
    EXPECT_FALSE(texts().contains("100%"));
    EXPECT_NEAR(name->width(), 60, 1);
}

TEST_F(MachineWindowTest, TheLogShowsEverythingOrTheProblems)
{
    machine.lines.add(QStringLiteral("Machine started\n"));
    machine.lines.markProblem(QStringLiteral("IRQ 5 is also used by LPT2"), MachineLog::Warning);
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Tools")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Log")));
    QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Machine started")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("IRQ 5 is also used by LPT2"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Problems")));
    shown = texts();
    EXPECT_FALSE(shown.contains("Machine started"));
    EXPECT_TRUE(shown.contains("IRQ 5 is also used by LPT2"));
}

/* Full screen is one of the window's main actions: named in the bar however
   narrow the window, a click away */
TEST_F(MachineWindowTest, FullScreenIsNamedInTheBarAtEveryWidth)
{
    for (const int width : { 1200, 560, 300 }) {
        window->setWidth(qMax(window->minimumWidth(), width));
        EXPECT_TRUE(texts().contains("Full screen")) << width;
    }
    ASSERT_TRUE(clickText(window, QStringLiteral("Full screen")));
    EXPECT_TRUE(machine.fullScreen());
}

/* A button that shows only its icon says what it does under the pointer,
   and its keys, as the full screen button says its keys */
TEST_F(MachineWindowTest, ButtonsSayTheirNamesAndKeysUnderThePointer)
{
    machine.shortcuts.insert(QStringLiteral("screenshot"), QStringLiteral("Ctrl F11"));
    machine.shortcuts.insert(QStringLiteral("fullscreen"), QStringLiteral("Ctrl Alt PgUp"));
    emit machine.keysChanged();
    hover(window, findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("camera"))));
    EXPECT_TRUE(shownSoon(QStringLiteral("Take a screenshot (Ctrl F11)"))) << texts().join(", ").toStdString();
    hover(window, findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("more"))));
    EXPECT_TRUE(shownSoon(QStringLiteral("More: view, hardware, machine"))) << texts().join(", ").toStdString();
    hover(window, findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("Full screen"))));
    EXPECT_TRUE(shownSoon(QStringLiteral("Full screen (Ctrl Alt PgUp)"))) << texts().join(", ").toStdString();
}

/* A narrow bar squeezes buttons to their icons, a menu's arrow kept; under
   the pointer they say their names */
TEST_F(MachineWindowTest, SqueezedButtonsSayTheirNamesUnderThePointer)
{
    window->setWidth(qMax(window->minimumWidth(), 300));
    ASSERT_FALSE(texts().contains("Send keys"));
    ASSERT_FALSE(texts().contains("Pause"));
    hover(window, findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("keyboard"))));
    EXPECT_TRUE(shownSoon(QStringLiteral("Send keys"))) << texts().join(", ").toStdString();
    hover(window, findItem(window->contentItem(), itemWith("QQuickItem", "name", QStringLiteral("power"))));
    EXPECT_TRUE(shownSoon(QStringLiteral("Power"))) << texts().join(", ").toStdString();
}

/* More has full screen too, with its keys, and leaves it from full screen */
TEST_F(MachineWindowTest, MoreGoesToFullScreenAndBack)
{
    machine.shortcuts.insert(QStringLiteral("fullscreen"), QStringLiteral("Ctrl Alt PgUp"));
    emit machine.keysChanged();
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    EXPECT_TRUE(texts().contains("Ctrl Alt PgUp")) << texts().join(", ").toStdString();
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Full screen")));
    EXPECT_TRUE(machine.fullScreen());
    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Leave full screen")));
    EXPECT_FALSE(machine.fullScreen());
}

TEST_F(MachineWindowTest, InFullScreenTheBarComesWithItsKeys)
{
    machine.shortcuts.insert(QStringLiteral("toggle_ui_fullscreen"), QStringLiteral("Ctrl Alt M"));
    machine.setFullScreen(true);
    QStringList shown = texts();
    EXPECT_FALSE(shown.contains("Send keys")) << shown.join(", ").toStdString();
    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    shown = texts();
    EXPECT_TRUE(shown.contains("Leave full screen")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("gives the keyboard back to the machine"));
    EXPECT_FALSE(shown.contains("Log"));
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_FALSE(texts().contains("Leave full screen"));
    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Leave full screen")));
    EXPECT_FALSE(machine.fullScreen());
}

/* Paused in full screen, the bar shows over the picture without hiding the
   Paused notice: the notice sits under the bar's place */
TEST_F(MachineWindowTest, InFullScreenTheBarLeavesThePausedNoticeShowing)
{
    machine.reason = Machine::ByUser;
    emit machine.runStateChanged();
    machine.setFullScreen(true);
    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    settle(window);
    const auto ofType = [](const char *type) {
        return [type](const QQuickItem *item) { return QByteArray(item->metaObject()->className()).startsWith(type) && item->isVisible(); };
    };
    QQuickItem *bar  = findItem(window->contentItem(), ofType("FullScreenBar"));
    QQuickItem *pill = findItem(window->contentItem(), ofType("PausePill"));
    ASSERT_NE(bar, nullptr);
    ASSERT_NE(pill, nullptr);
    const QRectF barRect  = bar->mapRectToScene(QRectF(0, 0, bar->width(), bar->height()));
    const QRectF pillRect = pill->mapRectToScene(QRectF(0, 0, pill->width(), pill->height()));
    EXPECT_FALSE(barRect.intersects(pillRect)) << barRect.bottom() << " " << pillRect.top();
}

/* With the top bar hidden, the mouse at the window's top edge brings the
   bar over the picture, as in full screen, so its More menu can show the
   top bar again; the bar's keys bring it too */
TEST_F(MachineWindowTest, AHiddenTopBarComesWithTheMouseAtTheTopEdge)
{
    machine.setTopBarShown(false);
    settle(window);
    const int middle = window->width() / 2;
    QTest::mouseMove(window, QPoint(middle, window->height() / 2));
    settle(window);
    EXPECT_FALSE(texts().contains("Power"));

    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    EXPECT_TRUE(texts().contains("Power"));
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_FALSE(texts().contains("Power"));

    QTest::mouseMove(window, QPoint(middle, 1));
    settle(window);
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Screen")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Show the top bar")));
    EXPECT_TRUE(machine.topBarShown());
    EXPECT_FALSE(machine.fullScreen());
}

/* The item that has the keys is in an item made from a QML type, such as
   MachineBar */
static bool
holdsKeys(QQuickWindow *window, const char *type)
{
    for (const QQuickItem *item = window->activeFocusItem(); item; item = item->parentItem())
        if (QByteArray(item->metaObject()->className()).startsWith(type))
            return true;
    return false;
}

/* With the top bar hidden the picture reaches the window's top edge; the
   bar that comes there is the whole top bar, the title bar while it shows,
   not the full-screen one */
TEST_F(MachineWindowTest, AHiddenTopBarComesBackWhole)
{
    machine.setTopBarShown(false);
    settle(window);
    const QQuickItem *area = findItem(window->contentItem(), [](const QQuickItem *item) { return QByteArray(item->metaObject()->className()).startsWith("ScreenArea"); });
    ASSERT_NE(area, nullptr);
    EXPECT_EQ(area->mapToScene({}).y(), 0);

    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    settle(window);
    EXPECT_TRUE(holdsKeys(window, "MachineBar"));
    const QQuickItem *bar = findItem(window->contentItem(), [](const QQuickItem *item) { return QByteArray(item->metaObject()->className()).startsWith("MachineBar_"); });
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->mapToScene({}).y(), 0);
    EXPECT_EQ(bar->width(), window->width());
    EXPECT_EQ(findItem(window->contentItem(), [](const QQuickItem *item) { return QByteArray(item->metaObject()->className()).startsWith("FullScreenBar"); }), nullptr);
    // Over the picture: it takes none of its room
    EXPECT_EQ(area->mapToScene({}).y(), 0);
    QTest::keyClick(window, Qt::Key_Escape);
    settle(window);
    EXPECT_FALSE(texts().contains("Power"));
}

/* With the keyboard on the full-screen bar, the hint names the keys of Show
   the bar in full screen */
TEST_F(MachineWindowTest, TheFullScreenHintNamesTheBarsOwnKeys)
{
    machine.shortcuts.insert(QStringLiteral("toggle_ui_fullscreen"), QStringLiteral("Ctrl Alt M"));
    emit machine.keysChanged();
    machine.setFullScreen(true);
    emit              machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Ctrl Alt M")) << shown.join(", ").toStdString();
}

/* In full screen the bar comes with the pointer at the top edge and stays
   while the pointer is on it or above it: macOS drops its own bars over the
   window's top then, and the pointer leaves the window for them. It goes
   once the pointer is down in the picture. */
TEST_F(MachineWindowTest, TheFullScreenBarStaysUnderThePointerAboveIt)
{
    machine.setFullScreen(true);
    settle(window);
    const int middle = window->width() / 2;
    QTest::mouseMove(window, QPoint(middle, window->height() / 2));
    EXPECT_FALSE(texts().contains("Leave full screen"));
    QTest::mouseMove(window, QPoint(middle, 1));
    EXPECT_TRUE(texts().contains("Leave full screen"));
    // The system's bars come over the top
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(window, &leave);
    QTest::qWait(1000);
    EXPECT_TRUE(texts().contains("Leave full screen"));
    // Back from them, over the bar
    QTest::mouseMove(window, QPoint(middle, 30));
    QTest::qWait(1000);
    EXPECT_TRUE(texts().contains("Leave full screen"));
    QTest::mouseMove(window, QPoint(middle, window->height() / 2));
    EXPECT_TRUE(QTest::qWaitFor([&] { return !shownTexts(window).contains("Leave full screen"); }, 3000));
}

TEST_F(MachineWindowTest, AnExactSizeIsTypedIn)
{
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Screen")));
    ASSERT_TRUE(QTest::qWaitFor([this] { return shownTexts(window).contains("Other sizes"); }, 1000)) << texts().join(", ").toStdString();
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Other sizes")));
    ASSERT_TRUE(QTest::qWaitFor([this] { return shownTexts(window).contains("An exact size…"); }, 1000)) << texts().join(", ").toStdString();
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("An exact size…")));
    EXPECT_TRUE(texts().contains("The picture is drawn at exactly this size."));
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    for (const char digit : { '8', '0', '0' })
        QTest::keyClick(window, digit);
    QTest::keyClick(window, Qt::Key_Tab);
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    for (const char digit : { '6', '0', '0' })
        QTest::keyClick(window, digit);
    ASSERT_TRUE(clickText(window, QStringLiteral("Lock the window to this size")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Use this size")));
    EXPECT_EQ(machine.screen()->sizing(), MachineScreen::Exact);
    EXPECT_EQ(machine.screen()->exactSize(), QSize(800, 600));
    EXPECT_FALSE(machine.screen()->resizable());
}

TEST_F(MachineWindowTest, TheLibraryAsksToShutDownAndTheHiddenWindowComesBack)
{
    window->hide();
    emit machine.commandTriggered(QStringLiteral("shut_down"));
    settle(window);
    EXPECT_TRUE(window->isVisible());
    EXPECT_TRUE(texts().contains("Shut MS-DOS 6.22 down?"));
    EXPECT_FALSE(machine.calls.contains(QStringLiteral("close:%1,0").arg(int(CloseFlow::ShutDown))));
    ASSERT_TRUE(clickText(window, QStringLiteral("Shut down")));
    EXPECT_TRUE(machine.calls.contains(QStringLiteral("close:%1,0").arg(int(CloseFlow::ShutDown)))) << machine.calls.join(", ").toStdString();
}

/* The Library's Turn off now is the window's: the same question, setting
   and "Don't ask again", in the window, which comes back to ask */
TEST_F(MachineWindowTest, TheLibrarysTurnOffAsksAsTheWindowsDoes)
{
    window->hide();
    emit machine.commandTriggered(QStringLiteral("turn_off"));
    settle(window);
    EXPECT_TRUE(window->isVisible());
    EXPECT_TRUE(texts().contains("Turn MS-DOS 6.22 off now?"));
    EXPECT_FALSE(machine.calls.contains("turnOff"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Don't ask again")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Turn off now")));
    EXPECT_TRUE(machine.calls.contains("turnOff")) << machine.calls.join(", ").toStdString();
    EXPECT_FALSE(machine.closeFlow.confirmTurnOff());

    machine.calls.clear();
    emit machine.commandTriggered(QStringLiteral("turn_off"));
    EXPECT_EQ(machine.calls, QStringList({ "turnOff" }));
}

/* An open window behind another, such as the Library, comes to the front
   to ask the Library's question */
TEST_F(MachineWindowTest, TheLibrarysQuestionBringsTheOpenWindowToTheFront)
{
    QWindow library;
    library.resize(200, 200);
    library.show();
    library.requestActivate();
    ASSERT_TRUE(QTest::qWaitFor([&library] { return QGuiApplication::focusWindow() == &library; }, 1000));
    emit machine.commandTriggered(QStringLiteral("turn_off"));
    EXPECT_TRUE(QTest::qWaitFor([this] { return QGuiApplication::focusWindow() == window; }, 1000));
    EXPECT_TRUE(texts().contains("Turn MS-DOS 6.22 off now?"));
}

/* Shutting the running machine down by closing is quitting it: the quit
   question's setting decides, not Turn off now's */
TEST_F(MachineWindowTest, ShuttingDownAsksByTheQuitSetting)
{
    machine.closeFlow.askTurnOff = false;
    emit machine.commandTriggered(QStringLiteral("shut_down"));
    EXPECT_TRUE(texts().contains("Shut MS-DOS 6.22 down?"));
    EXPECT_FALSE(machine.calls.contains(QStringLiteral("close:%1,0").arg(int(CloseFlow::ShutDown))));
}

TEST_F(MachineWindowTest, WithoutAskingTheLibraryShutsItDownAtOnce)
{
    machine.closeFlow.askShutDown = false;
    emit machine.commandTriggered(QStringLiteral("shut_down"));
    EXPECT_TRUE(machine.calls.contains(QStringLiteral("close:%1,0").arg(int(CloseFlow::ShutDown)))) << machine.calls.join(", ").toStdString();
}

TEST_F(MachineWindowTest, CompositeColoursAreTunedWhileTheMachineRuns)
{
    machine.colours.offer(QVariantMap {
        { "name",     "hue" },
        { "text",     "Hue" },
        { "from",     -360  },
        { "to",       360   },
        { "value",    0     },
        { "standard", 0     }
    });
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Screen")));
    ASSERT_TRUE(QTest::qWaitFor([this] { return shownTexts(window).contains("Composite colours…"); }, 1000)) << texts().join(", ").toStdString();
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Composite colours…")));
    EXPECT_TRUE(texts().contains("Composite colours"));
    // The picture changes as the colours do, so the machine keeps running
    EXPECT_FALSE(machine.calls.contains("dialogOpen:true")) << machine.calls.join(", ").toStdString();
}

TEST_F(MachineWindowTest, AManagerBringsTheWindowBackAsItWas)
{
    window->showMaximized();
    settle(window);
    window->showMinimized();
    emit machine.windowShowRequested();
    EXPECT_EQ(window->visibility(), QWindow::Maximized);

    window->hide();
    emit machine.windowShowRequested();
    EXPECT_EQ(window->visibility(), QWindow::Maximized);
}

TEST_F(MachineWindowTest, TheWindowTakesASizeTheMachineAsksForOnce)
{
    // A size the user may change later, such as an exact size not locked,
    // which it goes to in one step
    WindowSizes sizes(window);
    emit        machine.screen()->windowSizeRequested(QSize(1024, 700));
    settle(window);
    const QSize asked(1024, 700 + qRound(window->property("barsHeight").toReal()));
    EXPECT_EQ(sizes.seen, QList<QSize> { asked });
}

TEST(MachineWindowScreens, AnotherScreenOpensInItsOwnWindow)
{
    Complaints  collecting;
    FakeMachine machine(2);
    QQmlEngine  engine;
    auto        object = create(engine, "MachineWindow {}\n", {
                                                           { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                           { "productName", QStringLiteral("Beigebox")               }
    });
    auto       *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->show();
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains("2 screens"));
    machine.screen(1)->setShown(true);
    settle(window);
    QQuickWindow *other = nullptr;
    for (QWindow *each : QGuiApplication::topLevelWindows())
        if (each->isVisible() && each->title() == QStringLiteral("MS-DOS 6.22 · Screen 2"))
            other = qobject_cast<QQuickWindow *>(each);
    ASSERT_NE(other, nullptr);
    settle(other);
    EXPECT_TRUE(shownTexts(other).contains("Drives, sound and power are in the main window."));
    // Its screen has the keyboard too
    other->requestActivate();
    settle(other);
    QTest::keyClick(other, Qt::Key_Delete);
    EXPECT_TRUE(machine.recorded.keys.contains(Qt::Key_Delete));
    // Its close button only hides it
    other->close();
    settle(window);
    EXPECT_FALSE(machine.screen(1)->shown());
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

/* Another screen's window has the divider before the system's buttons too */
TEST(MachineWindowScreens, AnotherScreensBarHasTheDividerToo)
{
    Complaints           collecting;
    FakeMachine          machine(2);
    QQmlEngine           engine;
    const Host::System   other = Host::System::Other;
    FramePolicy::Desktop desktop;
    NativeFrame::readSettingWith([] { return int(FramePolicy::Choice::Automatic); });
    NativeFrame::pretend(&other, &desktop);
    auto object = create(engine, "ScreenWindow {}\n", {
                                                          { "machine", QVariant::fromValue<QObject *>(&machine)              },
                                                          { "screen",  QVariant::fromValue<QObject *>(machine.screen(1)) }
    });
    NativeFrame::pretend(nullptr, nullptr);
    NativeFrame::readSettingWith({});
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->show();
    settle(window);
    EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickItem", "objectName", QStringLiteral("systemDivider"))), nullptr);
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

/* Another screen alone in full screen: its keys for full screen and for
   the bar act on it while its window has the keys, and the mouse at its
   top edge brings a bar that leaves full screen */
TEST(MachineWindowScreens, AnotherScreenInFullScreenHasAWayOut)
{
    Complaints  collecting;
    FakeMachine machine(2);
    QQmlEngine  engine;
    auto        object = create(engine, "MachineWindow {}\n", {
                                                           { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                           { "productName", QStringLiteral("Beigebox")               }
    });
    auto       *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->show();
    machine.screen(1)->setShown(true);
    settle(window);
    QQuickWindow *other = nullptr;
    for (QWindow *each : QGuiApplication::topLevelWindows())
        if (each->isVisible() && each->title() == QStringLiteral("MS-DOS 6.22 · Screen 2"))
            other = qobject_cast<QQuickWindow *>(each);
    ASSERT_NE(other, nullptr);
    other->requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(other));

    emit machine.commandTriggered(QStringLiteral("fullscreen"));
    settle(other);
    EXPECT_TRUE(machine.screen(1)->fullScreen());
    EXPECT_FALSE(machine.fullScreen());

    QTest::mouseMove(other, QPoint(other->width() / 2, other->height() / 2));
    settle(other);
    EXPECT_FALSE(shownTexts(other).contains("Leave full screen"));
    QTest::mouseMove(other, QPoint(other->width() / 2, 1));
    settle(other);
    EXPECT_TRUE(shownTexts(other).contains("Drives, sound and power are in the main window."));
    ASSERT_TRUE(clickText(other, QStringLiteral("Leave full screen")));
    EXPECT_FALSE(machine.screen(1)->fullScreen());

    // The bar's own keys bring it with the keyboard on it
    emit machine.commandTriggered(QStringLiteral("fullscreen"));
    settle(other);
    ASSERT_TRUE(machine.screen(1)->fullScreen());
    QTest::mouseMove(other, QPoint(other->width() / 2, other->height() / 2));
    emit machine.commandTriggered(QStringLiteral("toggle_ui_fullscreen"));
    settle(other);
    EXPECT_TRUE(shownTexts(other).contains("Leave full screen"));
    EXPECT_FALSE(machine.fullScreen());
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}
