/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of About and of a newer version's notes in QML, drawn
 *          offscreen over a check for updates kept in memory: what they
 *          show, and that a click in them reaches the check. With
 *          BEIGEBOX_UI_SNAPSHOTS=<folder> they save pictures of each state
 *          there, light and dark.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_updates.hpp"
#include "qstring_print.hpp"
#include "quick_test_snapshots.hpp"
#include "quick_test_window.hpp"

#include <QClipboard>
#include <QGuiApplication>
#include <QtQml/QQmlExtensionPlugin>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c, which the module reads */
extern "C" {
int color_scheme = 0;
}

using namespace quicktest;

namespace {

/* Release notes as a release writes them */
const QString notes = QStringLiteral("### New\n\n* Screen effects can be previewed.\n* Two more ready-made setups.\n\n"
                                     "### Fixed\n\n* CD audio no longer stops when a window is resized.\n");

class AboutUi : public QuickWindowTest {
protected:
    /* Opens a window made from QML over the facts and the check */
    QQuickWindow *open(const char *qml, QVariantMap properties = {})
    {
        properties.insert(QStringLiteral("about"), QVariant::fromValue<QObject *>(&about));
        properties.insert(QStringLiteral("updates"), QVariant::fromValue<QObject *>(&updates));
        return QuickWindowTest::open(qml, properties);
    }

    /* About in its own window, as a machine's process shows it */
    QQuickWindow *openWindow(bool checkNow = false)
    {
        QVariantMap properties;
        properties.insert(QStringLiteral("checkNow"), checkNow);
        return open("AboutWindow { visible: true }\n", properties);
    }

    /* About and updates over a window, as the library shows them */
    QQuickWindow *openOverWindow()
    {
        return open("Window {\n"
                    "    id: w\n"
                    "    required property AboutInfo about\n"
                    "    required property Updates updates\n"
                    "    width: 900; height: 700; visible: true\n"
                    "    AboutDialogs { objectName: \"dialogs\"; about: w.about; updates: w.updates }\n"
                    "}\n");
    }

    /* Moves the check on and lets the window show it */
    void report(QQuickWindow *window, Updates::State state, const QString &latest = {}, const QString &notes = {},
                const QString &error = {})
    {
        updates.setState(state, latest, notes, error);
        settle(window);
    }

    /* The facts of a build */
    static AboutInfo::Facts facts()
    {
        AboutInfo::Facts facts;
        facts.productName      = QStringLiteral("Beigebox");
        facts.version          = QStringLiteral("1.0");
        facts.build            = QStringLiteral("build 42");
        facts.architecture     = QStringLiteral("x86_64");
        facts.gitHash          = QStringLiteral("abc1234");
        facts.dynarec          = true;
        facts.documentationUrl = QStringLiteral("https://example.org/docs");
        facts.whatsNewUrl      = QStringLiteral("https://example.org/news");
        facts.upstreamAuthors  = QStringLiteral("Miran Grca (OBattler), RichardG");
        return facts;
    }

    AboutInfo   about { facts() };
    FakeUpdates updates;
};
}

/* About says what the app is, which version, its licence, and offers a
   check */
TEST_F(AboutUi, SaysWhatTheAppIs)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);

    const QStringList texts = shownTexts(window);
    for (const char *text :
         { "Beigebox", "Old PCs, running on this one.", "Version 1.0 · build 42 · 64-bit",
           "Built on 86Box. Free software under the GNU General Public License, version 2 or later.", "Documentation", "What's new",
           "Licences, Qt among them", "People who made it", "Check for updates" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_EQ(window->title(), QStringLiteral("About Beigebox"));
    EXPECT_EQ(updates.checks, 0);
    snap(window, "about");
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* A build that names no documentation offers no link to it */
TEST_F(AboutUi, NoDocumentationNoLink)
{
    AboutInfo::Facts bare = facts();
    bare.documentationUrl.clear();
    QVariantMap properties;
    properties.insert(QStringLiteral("about"), QVariant::fromValue<QObject *>(new AboutInfo(bare, &engine)));
    properties.insert(QStringLiteral("updates"), QVariant::fromValue<QObject *>(&updates));
    QQuickWindow *window = QuickWindowTest::open("AboutWindow { visible: true }\n", properties);
    ASSERT_NE(window, nullptr);

    const QStringList texts = shownTexts(window);
    EXPECT_FALSE(texts.contains(QStringLiteral("Documentation")));
    EXPECT_TRUE(texts.contains(QStringLiteral("What's new")));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* A click on the version puts the details a bug report wants on the
   clipboard */
TEST_F(AboutUi, ClickingTheVersionCopiesIt)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QString::fromUtf8("Version 1.0 · build 42 · 64-bit")));
    EXPECT_EQ(QGuiApplication::clipboard()->text(),
              QStringLiteral("Beigebox 1.0 [build 42] [abc1234] [x86_64, dynarec] [Qt %1]").arg(QString::fromLatin1(qVersion())));
}

/* The foot checks, and says how the check went */
TEST_F(AboutUi, TheFootChecksForUpdates)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Check for updates")));
    settle(window);
    EXPECT_EQ(updates.checks, 1);
    EXPECT_TRUE(shownTexts(window).contains(QString::fromUtf8("Checking for updates…")));
    snap(window, "about-checking");

    report(window, Updates::UpToDate);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("You have the newest version")));
    snap(window, "about-newest");
    ASSERT_TRUE(clickText(window, QStringLiteral("Check again")));
    EXPECT_EQ(updates.checks, 2);

    report(window, Updates::Failed, {}, {}, QStringLiteral("The update server didn't answer."));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Couldn't check for updates")));
    snap(window, "about-failed");
    ASSERT_TRUE(clickText(window, QStringLiteral("Try again")));
    EXPECT_EQ(updates.checks, 3);
}

/* A newer version found shows in the foot, and its notes a click away; each
   choice there reaches the check */
TEST_F(AboutUi, ANewerVersionShowsItsNotes)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);
    report(window, Updates::Available, QStringLiteral("1.1"), notes);

    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Beigebox 1.1 is out")));
    snap(window, "about-available");
    ASSERT_TRUE(clickText(window, QStringLiteral("See what's new")));
    settle(window);
    snap(window, "update");
    QStringList texts = shownTexts(window);
    for (const char *text : { "Beigebox 1.1 is out", "You have 1.0. Machines and settings are kept.", "What's new in 1.1",
                              "Skip this version", "Later", "Get the update" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text << qPrintable(texts.join('|'));
    EXPECT_EQ(window->title(), QStringLiteral("Update"));

    ASSERT_TRUE(clickText(window, QStringLiteral("Get the update")));
    settle(window);
    EXPECT_EQ(updates.gets, 1);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Old PCs, running on this one.")));

    ASSERT_TRUE(clickText(window, QStringLiteral("See what's new")));
    settle(window);
    ASSERT_TRUE(clickText(window, QStringLiteral("Skip this version")));
    settle(window);
    EXPECT_EQ(updates.skips, 1);
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* Opened to check, the window checks at once and goes on to the notes */
TEST_F(AboutUi, OpenedToCheckGoesOnToTheNotes)
{
    QQuickWindow *window = openWindow(true);
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(updates.checks, 1);

    report(window, Updates::Available, QStringLiteral("1.1"), QStringLiteral("* Faster floppy drives"));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Get the update")));
}

/* The licences and the people have pages of their own, with the way back */
TEST_F(AboutUi, LicencesAndPeopleHaveTheirPages)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Licences, Qt among them")));
    settle(window);
    QStringList texts = shownTexts(window);
    for (const char *text : { "GNU GPL, version 2 or later", "GNU LGPL, version 3", "SIL Open Font License 1.1", "IBM Plex" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_TRUE(texts.contains(QStringLiteral("Qt %1").arg(QString::fromLatin1(qVersion()))));
    snap(window, "licences");

    ASSERT_TRUE(clickText(window, QStringLiteral("About")));
    settle(window);
    ASSERT_TRUE(clickText(window, QStringLiteral("People who made it")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Based on 86Box by Miran Grca (OBattler), RichardG, and others.")));
    snap(window, "people");
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* The commit, the architecture and the dynarec show under the version, not
   only in what a click copies */
TEST_F(AboutUi, TheBuildShowsUnderTheVersion)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(shownTexts(window).contains(QString::fromUtf8("abc1234 · x86_64 · dynarec"))) << qPrintable(shownTexts(window).join(", "));

    AboutInfo::Facts bare = facts();
    bare.gitHash.clear();
    bare.dynarec = false;
    QVariantMap properties;
    properties.insert(QStringLiteral("about"), QVariant::fromValue<QObject *>(new AboutInfo(bare, &engine)));
    properties.insert(QStringLiteral("updates"), QVariant::fromValue<QObject *>(&updates));
    window = QuickWindowTest::open("AboutWindow { visible: true }\n", properties);
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(shownTexts(window).contains(QString::fromUtf8("x86_64 · no dynarec")));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* About Qt has a page of its own: the version of Qt, its licence and where
   to learn more */
TEST_F(AboutUi, AboutQtHasItsPage)
{
    QQuickWindow *window = openWindow();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("About Qt")));
    settle(window);
    const QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("This program uses Qt version %1.").arg(QString::fromLatin1(qVersion()))))
        << qPrintable(texts.join(", "));
    EXPECT_TRUE(texts.contains(QStringLiteral("qt.io")));
    snap(window, "about-qt");

    ASSERT_TRUE(clickText(window, QStringLiteral("About")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("About Qt")));
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* Over the library, a check the user asks for says how it went, and goes
   straight to the notes when it finds a newer version */
TEST_F(AboutUi, ACheckAskedForSaysHowItWent)
{
    QQuickWindow *window = openOverWindow();
    ASSERT_NE(window, nullptr);
    QObject *dialogs = window->findChild<QObject *>(QStringLiteral("dialogs"));
    ASSERT_NE(dialogs, nullptr);

    QMetaObject::invokeMethod(dialogs, "checkForUpdates");
    settle(window);
    EXPECT_EQ(updates.checks, 1);
    EXPECT_TRUE(shownTexts(window).contains(QString::fromUtf8("Checking for updates…")));
    snap(window, "check-checking");

    report(window, Updates::Failed, {}, {}, QStringLiteral("The update server didn't answer."));
    QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("Couldn't check for updates")));
    EXPECT_TRUE(texts.contains(QStringLiteral("The update server didn't answer. Beigebox works as before.")));
    snap(window, "check-failed");

    ASSERT_TRUE(clickText(window, QStringLiteral("Try again")));
    settle(window);
    EXPECT_EQ(updates.checks, 2);
    report(window, Updates::Available, QStringLiteral("1.1"), notes);
    ASSERT_TRUE(QTest::qWaitFor([window] { return !shownTexts(window).contains(QStringLiteral("Try again")); }, 2000));
    texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("Get the update")));
    EXPECT_TRUE(texts.contains(notes));
    snap(window, "update-over-window");
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* A check at start that finds nothing new opens nothing */
TEST_F(AboutUi, ACheckNobodyAskedForStaysQuiet)
{
    QQuickWindow *window = openOverWindow();
    ASSERT_NE(window, nullptr);

    updates.check();
    report(window, Updates::Available, QStringLiteral("1.1"), QStringLiteral("* Faster floppy drives"));
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Get the update")));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
