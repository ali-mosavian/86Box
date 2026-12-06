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

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
