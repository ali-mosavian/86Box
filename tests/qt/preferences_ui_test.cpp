/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Preferences window in QML, drawn offscreen over
 *          preferences and shortcuts kept in memory: what it shows, and
 *          that a change made in it reaches them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_shortcuts.hpp"
#include "qt_quick_windowframe.hpp"
#include "quick_test_items.hpp"

#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QtQml/QQmlExtensionPlugin>

#include <memory>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c, which the module reads */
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

QVariantMap
choice(const QVariant &value, const char *text)
{
    return {
        { QStringLiteral("value"), value                     },
        { QStringLiteral("text"),  QString::fromLatin1(text) }
    };
}

/* Preferences of every kind and shortcuts, in memory, and the Preferences
   window over them */
class PreferencesUi : public ::testing::Test {
protected:
    void SetUp() override
    {
        complaints.clear();
        previous     = qInstallMessageHandler(collectMessages);
        color_scheme = ColorSchemeSetting::Light;

        values = {
            { "theme",    0                                   },
            { "language", 0                                   },
            { "pause",    false                               },
            { "speed",    1.0                                 },
            { "machines", QStringLiteral("/home/me/Machines") },
            { "ffmpeg",   QString()                           },
            { "trace",    false                               },
        };
        keys = {
            { "release_mouse", "Ctrl+End"         },
            { "fullscreen",    "Ctrl+Alt+PgUp"    },
            { "pause",         "Ctrl+Alt+Shift+P" },
            { "mute",          QString()          },
        };

        Preference theme   = row("theme", "look", Preference::Segments, "Theme");
        theme.choices      = [] { return QVariantList { choice(0, "Match the system"), choice(1, "Light"), choice(2, "Dark") }; };
        theme.defaultValue = 0;

        Preference language = row("language", "look", Preference::Choice, "Language");
        language.choices    = [] { return QVariantList { choice(0, "Match the system"), choice(1, "Deutsch"), choice(2, "Français") }; };

        Preference pause   = row("pause", "start", Preference::Toggle, "Pause machines in the background");
        pause.detail       = "They resume when you come back.";
        pause.defaultValue = false;

        Preference speed = row("speed", "keys", Preference::Slider, "Mouse speed");
        speed.range      = {
            { "from",    0.1  },
            { "to",      2.0  },
            { "step",    0.05 },
            { "percent", true },
            { "reset",   true }
        };
        speed.defaultValue = 1.0;

        Preference machines   = row("machines", "folders", Preference::Folder, "Machines");
        machines.enabled      = [this] { return !running; };
        machines.disabledNote = "Turn off every machine to change it.";
        machines.actions      = [] {
            return QVariantList {
                QVariantMap { { "id", "open" }, { "text", "Open" }, { "kind", "quiet" } }
            };
        };
        machines.act = [this](const QString &action, const QUrl &) { acted << "machines " + action; };

        Preference roms = row("roms", "folders", Preference::None, "ROM set");
        roms.read       = [] { return QStringLiteral("/home/me/ROMs"); };
        roms.write      = nullptr;
        roms.actions    = [] {
            return QVariantList {
                QVariantMap { { "id", "folder" }, { "text", "Change…" }, { "pick", "folder" } }
            };
        };
        roms.act        = [this](const QString &action, const QUrl &picked) { acted << "roms " + action + " " + picked.toLocalFile(); };
        roms.status     = [] { return QVariantMap {
                                   { "text", "Complete" },
                                   { "kind", "ok"       }
 }; };

        Preference recent = row("recent", "folders", Preference::None, "Used-lately lists");
        recent.read       = nullptr;
        recent.write      = nullptr;
        recent.actions    = [] {
            return QVariantList {
                QVariantMap { { "id", "clear" },
                             { "text", "Clear…" },
                             { "ask", QVariantMap { { "title", "Clear the used-lately lists?" }, { "text", "They forget." }, { "button", "Clear" } } } }
            };
        };
        recent.act = [this](const QString &action, const QUrl &) { acted << "recent " + action; };

        Preference ffmpeg  = row("ffmpeg", "advanced", Preference::File, "FFmpeg program");
        ffmpeg.placeholder = "Found by itself";

        preferences = std::make_unique<AppPreferences>(
            QList<AppPreferences::Section> {
                { QStringLiteral("look"),     "Appearance"           },
                { QStringLiteral("start"),    "Starting and closing" },
                { QStringLiteral("keys"),     "Mouse and keyboard"   },
                { QStringLiteral("folders"),  "Folders"              },
                { QStringLiteral("advanced"), "Advanced"             },
        },
            QList<Preference> { theme, language, pause, speed, machines, roms, recent, ffmpeg },
            new Shortcuts(QList<Shortcuts::GroupTitle> { { QStringLiteral("machine"), "In a machine's window" } },
                          QList<KeyBinding> {
                              binding("release_mouse", "Free the mouse", "Ctrl+End", true),
                              binding("fullscreen", "Full screen, on and off", "Ctrl+Alt+PgUp", true),
                              binding("pause", "Pause and resume", "Ctrl+Alt+Shift+P", true),
                              binding("mute", "Mute", "", false),
                          }),
            QStringLiteral("keys"));
    }

    void TearDown() override
    {
        window.reset();
        qInstallMessageHandler(previous);
        color_scheme = ColorSchemeSetting::System;
    }

    Preference row(const char *key, const char *section, Preference::Kind kind, const char *label)
    {
        Preference preference;
        preference.key     = QString::fromLatin1(key);
        preference.section = QString::fromLatin1(section);
        preference.kind    = kind;
        preference.label   = label;
        preference.read    = [this, key] { return values.value(QString::fromLatin1(key)); };
        preference.write   = [this, key](const QVariant &value) {
            values.insert(QString::fromLatin1(key), value);
            written << QString::fromLatin1(key);
        };
        return preference;
    }

    KeyBinding binding(const char *name, const char *label, const char *keys, bool featured)
    {
        KeyBinding binding;
        binding.name            = QString::fromLatin1(name);
        binding.label           = label;
        binding.group           = QStringLiteral("machine");
        binding.featured        = featured;
        binding.defaultSequence = QString::fromLatin1(keys);
        binding.read            = [this, name] { return this->keys.value(QString::fromLatin1(name)); };
        binding.write           = [this, name](const QString &sequence) { this->keys.insert(QString::fromLatin1(name), sequence); };
        return binding;
    }

    /* Opens the Preferences window, laid out and drawn */
    QQuickWindow *open()
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\nPreferencesWindow { visible: true; height: 2400 }\n", QUrl(QStringLiteral("qrc:/test.qml")));
        window.reset(component.createWithInitialProperties({
            { "preferences", QVariant::fromValue<QObject *>(preferences.get()) },
            { "productName", QStringLiteral("Beigebox")                        },
        }));
        EXPECT_NE(window, nullptr) << qPrintable(component.errorString());
        auto *quick = qobject_cast<QQuickWindow *>(window.get());
        if (quick) {
            quick->requestActivate();
            settle(quick);
        }
        return quick;
    }

    /* The row of a preference, by key */
    static QQuickItem *rowOf(QQuickWindow *window, const char *key)
    {
        return findItem(window->contentItem(), [key](const QQuickItem *item) {
            return item->metaObject()->className() && QByteArray(item->metaObject()->className()).startsWith("PreferenceRow")
                && (item->property("key") == QString::fromLatin1(key));
        });
    }

    /* The shortcut row of a binding, by name: the first one, or the one in the
       full list */
    static QQuickItem *shortcutRowOf(QQuickItem *in, const char *name, bool full = false)
    {
        return findItem(in, [name, full](const QQuickItem *item) {
            return QByteArray(item->metaObject()->className()).startsWith("ShortcutRow") && (item->property("name") == QString::fromLatin1(name))
                && (item->property("full").toBool() == full);
        });
    }

    QVariantMap                     values;
    QStringList                     written;
    QStringList                     acted;
    QMap<QString, QString>          keys;
    bool                            running = false;
    std::unique_ptr<AppPreferences> preferences;
    QQmlEngine                      engine;
    std::unique_ptr<QObject>        window;
    QtMessageHandler                previous = nullptr;
};

}

/* Every preference shows in its section with its value, the sections are
   listed to go to, and the shortcuts used most are there with the way to
   all of them. With no translation loaded, plurals show as the source
   writes them. */
TEST_F(PreferencesUi, ShowsEveryPreferenceInItsSection)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const QStringList texts = shownTexts(window);
    for (const char *text : { "Appearance", "Starting and closing", "Mouse and keyboard", "Folders", "Advanced", "Theme", "Language",
                              "Pause machines in the background", "They resume when you come back.", "Mouse speed", "100%", "Machines",
                              "/home/me/Machines", "ROM set", "/home/me/ROMs", "Complete", "FFmpeg program", "Free the mouse",
                              "Ctrl End", "All 4 shortcut(s)…" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    /* Only the featured shortcuts on the page */
    EXPECT_FALSE(texts.contains(QStringLiteral("Mute")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* At any size one column of at most 880 px, centred in its pane, beside a
   sections list that grows from 200 to 240 (sheet AB) */
TEST_F(PreferencesUi, OneColumnCentredAtAnySize)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    const auto named = [window](const char *name) {
        return findItem(window->contentItem(), [name](const QQuickItem *item) { return item->objectName() == QLatin1String(name); });
    };
    const QQuickItem *page     = named("page");
    const QQuickItem *column   = named("pageColumn");
    const QQuickItem *sections = named("sections");
    ASSERT_NE(page, nullptr);
    ASSERT_NE(column, nullptr);
    ASSERT_NE(sections, nullptr);
    EXPECT_EQ(sections->width(), 200);
    window->resize(2560, 1400);
    settle(window);
    EXPECT_EQ(sections->width(), 240);
    EXPECT_EQ(column->width(), 880);
    EXPECT_NEAR(column->x() + column->width() / 2, page->width() / 2, 1);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A machine asks for a section, such as Folders from its ROM notice: the
   window goes there, open already or not */
TEST_F(PreferencesUi, GoesToTheSectionAskedFor)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    window->resize(window->width(), 400);
    settle(window);
    QQuickItem *list = findItem(window->contentItem(), [](const QQuickItem *item) {
        return item->inherits("QQuickFlickable") && (item->property("contentHeight").toDouble() > item->height() + 100);
    });
    ASSERT_NE(list, nullptr);
    ASSERT_EQ(list->property("contentY").toDouble(), 0);

    EXPECT_TRUE(QMetaObject::invokeMethod(this->window.get(), "showSection", Q_ARG(QVariant, QStringLiteral("advanced"))));
    settle(window);
    EXPECT_GT(list->property("contentY").toDouble(), 0);
}

/* "shortcuts" shows the full list of shortcuts; a window opened only for
   it, as from a machine's Help, closes with it, back to the machine */
TEST_F(PreferencesUi, TheShortcutsAskedForComeAloneAndGoWithTheirWindow)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    this->window->setProperty("listOnly", true);
    EXPECT_TRUE(QMetaObject::invokeMethod(this->window.get(), "showSection", Q_ARG(QVariant, QStringLiteral("shortcuts"))));
    settle(window);
    EXPECT_NE(shortcutRowOf(window->contentItem(), "pause", true), nullptr);
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_TRUE(QTest::qWaitFor([window] { return !window->isVisible(); }, 2000));
}

/* A slip on Reset all… can't minimise the window: 16 px and the bar's
   divider stand before the system's buttons (boards 11, 19 and AA) */
TEST_F(PreferencesUi, ADividerKeepsTheSystemsButtonsApart)
{
    const Host::System   other = Host::System::Other;
    FramePolicy::Desktop desktop;
    NativeFrame::readSettingWith([] { return int(FramePolicy::Choice::Automatic); });
    NativeFrame::pretend(&other, &desktop);
    QQuickWindow *window = open();
    NativeFrame::pretend(nullptr, nullptr);
    NativeFrame::readSettingWith({});
    ASSERT_NE(window, nullptr);

    const QQuickItem      *reset = findItem(window->contentItem(), itemWith("QQuickAbstractButton", "text", QStringLiteral("Reset all…")));
    const SystemButtonsGap gap   = gapBeforeSystemButtons(window, reset);
    EXPECT_GE(gap.room, 16);
    EXPECT_TRUE(gap.dividerBetween);
}

/* Ticking a box writes the preference at once and says something changed */
TEST_F(PreferencesUi, ATickReachesThePreferences)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    QSignalSpy changed(preferences.get(), &AppPreferences::changed);

    QQuickItem *box = findItem(rowOf(window, "pause"), [](const QQuickItem *item) { return item->inherits("QQuickCheckBox"); });
    ASSERT_TRUE(clickItem(window, box));
    EXPECT_EQ(values.value("pause"), true);
    EXPECT_EQ(written, QStringList { "pause" });
    EXPECT_EQ(changed.count(), 1);
}

/* A segment picks its choice's value */
TEST_F(PreferencesUi, ASegmentReachesThePreferences)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Dark"), rowOf(window, "theme")));
    EXPECT_EQ(values.value("theme"), 2);
}

/* A row that cannot change now says why, and its buttons stay usable only
   when it can */
TEST_F(PreferencesUi, ARowOutOfReachSaysWhy)
{
    running = true;
    preferences->reload();
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Turn off every machine to change it.")));
    EXPECT_FALSE(rowOf(window, "machines")->isEnabled());

    running = false;
    preferences->reload();
    settle(window);
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Turn off every machine to change it.")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Open"), rowOf(window, "machines")));
    EXPECT_EQ(acted, QStringList { "machines open" });
}

/* Finding keeps the rows that match any of their words, and says when none do */
TEST_F(PreferencesUi, FindingKeepsTheRowsThatMatch)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *find = findItem(window->contentItem(), itemWith("QQuickTextField", "placeholderText", QStringLiteral("Find a preference")));
    ASSERT_NE(find, nullptr);
    find->setProperty("text", QStringLiteral("resume"));
    settle(window);
    QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("Pause machines in the background")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Theme")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Free the mouse")));

    /* A shortcut is found by its keys too */
    find->setProperty("text", QStringLiteral("ctrl end"));
    settle(window);
    texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("Free the mouse")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Pause machines in the background")));

    find->setProperty("text", QStringLiteral("nothing like it"));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("No preference matches \"nothing like it\".")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Change takes the next keys pressed, and Enter keeps them */
TEST_F(PreferencesUi, AShortcutTakesTheKeysPressed)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *shortcut = shortcutRowOf(window->contentItem(), "release_mouse");
    ASSERT_TRUE(clickText(window, QStringLiteral("Change"), shortcut));
    EXPECT_TRUE(shortcut->property("capturing").toBool());

    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    settle(window);
    EXPECT_TRUE(shownTexts(shortcut).contains(QStringLiteral("Ctrl Shift K")));
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(keys.value("release_mouse"), QStringLiteral("Ctrl+Shift+K"));
    EXPECT_FALSE(shortcut->property("capturing").toBool());

    /* Esc leaves the keys as they were */
    ASSERT_TRUE(clickText(window, QStringLiteral("Change"), shortcut));
    QTest::keyClick(window, Qt::Key_J, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_EQ(keys.value("release_mouse"), QStringLiteral("Ctrl+Shift+K"));
}

/* Keys another command has are named before they are taken from it; keys
   the system keeps are refused */
TEST_F(PreferencesUi, AShortcutNamesTheOneItTakesFrom)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    QQuickItem *shortcut = shortcutRowOf(window->contentItem(), "release_mouse");
    ASSERT_TRUE(clickText(window, QStringLiteral("Change"), shortcut));
    QTest::keyClick(window, Qt::Key_PageUp, Qt::ControlModifier | Qt::AltModifier);
    settle(window);
    EXPECT_TRUE(shownTexts(shortcut).contains(
        QStringLiteral("Ctrl Alt PgUp is \"Full screen, on and off\" now. Keeping it here leaves that one without a shortcut.")));

    QTest::keyClick(window, Qt::Key_F4, Qt::AltModifier);
    settle(window);
    EXPECT_TRUE(shownTexts(shortcut).contains(QStringLiteral("The system keeps Alt F4 for itself. Press other keys.")));
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(keys.value("release_mouse"), QStringLiteral("Ctrl+End"));

    QTest::keyClick(window, Qt::Key_PageUp, Qt::ControlModifier | Qt::AltModifier);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(keys.value("release_mouse"), QStringLiteral("Ctrl+Alt+PgUp"));
    EXPECT_EQ(keys.value("fullscreen"), QString());
}

/* The full list holds every shortcut, and a cleared one can go back to its
   default */
TEST_F(PreferencesUi, AllShortcutsListsEveryOne)
{
    keys.insert("pause", QString());
    preferences->reload();
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("All 4 shortcut(s)…")));
    settle(window);
    for (const char *name : { "release_mouse", "fullscreen", "pause", "mute" })
        EXPECT_NE(shortcutRowOf(window->contentItem(), name, true), nullptr) << name;

    QQuickItem *pause = shortcutRowOf(window->contentItem(), "pause", true);
    ASSERT_NE(pause, nullptr);
    EXPECT_TRUE(shownTexts(pause).contains(QStringLiteral("Not set")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Back to the default"), pause));
    EXPECT_EQ(keys.value("pause"), QStringLiteral("Ctrl+Alt+Shift+P"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The full list says where each shortcut works: some only in the Library,
   as a machine's window gives their keys to the program in it */
TEST_F(PreferencesUi, AllShortcutsSayWhereEachWorks)
{
    KeyBinding palette = binding("command_palette", "Command palette", "Ctrl+K", false);
    palette.group      = QStringLiteral("library");
    const QList<Shortcuts::GroupTitle> groups {
        { QStringLiteral("machine"), "In a machine's window", "The program keeps its Ctrl keys." },
        { QStringLiteral("library"), "In the Library",        "Alt or F10 opens the menus."      },
    };
    const QList<KeyBinding>              bindings { binding("release_mouse", "Free the mouse", "Ctrl+End", true), palette };
    const QList<AppPreferences::Section> sections {
        { QStringLiteral("keys"), "Mouse and keyboard" }
    };
    preferences          = std::make_unique<AppPreferences>(sections, QList<Preference> {}, new Shortcuts(groups, bindings), QStringLiteral("keys"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("All 2 shortcut(s)…")));
    settle(window);
    QQuickItem *inWindow  = textItem(window->contentItem(), QStringLiteral("In a machine's window"));
    QQuickItem *inLibrary = textItem(window->contentItem(), QStringLiteral("In the Library"));
    QQuickItem *mouse     = shortcutRowOf(window->contentItem(), "release_mouse", true);
    QQuickItem *palettes  = shortcutRowOf(window->contentItem(), "command_palette", true);
    ASSERT_TRUE(inWindow && inLibrary && mouse && palettes);
    const auto top = [](QQuickItem *item) { return item->mapToScene(QPointF()).y(); };
    EXPECT_LT(top(inWindow), top(mouse));
    EXPECT_LT(top(mouse), top(inLibrary));
    EXPECT_LT(top(inLibrary), top(palettes));

    /* Each place says what it keeps, under its title, until a search */
    QQuickItem *keeps = textItem(window->contentItem(), QStringLiteral("The program keeps its Ctrl keys."));
    QQuickItem *menus = textItem(window->contentItem(), QStringLiteral("Alt or F10 opens the menus."));
    ASSERT_TRUE(keeps && menus);
    EXPECT_LT(top(inWindow), top(keeps));
    EXPECT_LT(top(keeps), top(mouse));
    EXPECT_LT(top(inLibrary), top(menus));
    EXPECT_LT(top(menus), top(palettes));
    QQuickItem *find = findItem(window->contentItem(), itemWith("QQuickTextField", "placeholderText", QStringLiteral("Find a shortcut or a key")));
    ASSERT_NE(find, nullptr);
    find->setProperty("text", QStringLiteral("mouse"));
    settle(window);
    EXPECT_NE(shortcutRowOf(window->contentItem(), "release_mouse", true), nullptr);
    EXPECT_EQ(textItem(window->contentItem(), QStringLiteral("The program keeps its Ctrl keys.")), nullptr);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Reset all asks first, then gives every preference and shortcut its default */
TEST_F(PreferencesUi, ResetAllAsksFirst)
{
    values.insert("theme", 2);
    keys.insert("mute", QStringLiteral("Ctrl+M"));
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Reset all…")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Reset every preference?")));
    EXPECT_EQ(values.value("theme"), 2);

    ASSERT_TRUE(clickText(window, QStringLiteral("Reset all")));
    EXPECT_EQ(values.value("theme"), 0);
    EXPECT_EQ(keys.value("mute"), QString());
    EXPECT_EQ(values.value("machines"), QStringLiteral("/home/me/Machines"));
}

/* A button with a question asks it first and does nothing on Cancel; an
   empty path shows what the row puts there */
TEST_F(PreferencesUi, AButtonWithAQuestionAsksFirst)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Found by itself")));

    ASSERT_TRUE(clickText(window, QStringLiteral("Clear…")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Clear the used-lately lists?")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Cancel")));
    settle(window);
    EXPECT_TRUE(acted.isEmpty());

    ASSERT_TRUE(clickText(window, QStringLiteral("Clear…")));
    settle(window);
    ASSERT_TRUE(clickText(window, QStringLiteral("Clear")));
    EXPECT_EQ(acted, QStringList { "recent clear" });
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A button that needs a path asks for it with the system's dialog, and
   does nothing until one is picked */
TEST_F(PreferencesUi, AButtonThatNeedsAPathAsksForItFirst)
{
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Change…"), rowOf(window, "roms")));
    EXPECT_TRUE(acted.isEmpty());
    QObject *picker = rowOf(window, "roms")->findChild<QObject *>(QStringLiteral("pathPicker"));
    ASSERT_NE(picker, nullptr);
    ASSERT_TRUE(QTest::qWaitFor([picker] { return picker->property("item").value<QObject *>() != nullptr; }, 2000));
    QMetaObject::invokeMethod(picker->property("item").value<QObject *>(), "picked", Q_ARG(QUrl, QUrl::fromLocalFile(QStringLiteral("/my/roms"))));
    EXPECT_EQ(acted, QStringList { "roms folder /my/roms" });
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Numbers typed after a choice count only with the choice they belong to:
   dimmed otherwise, or hidden until it is picked */
TEST_F(PreferencesUi, AChoiceTakesNumbersAfterIt)
{
    values.insert("rate", -1);
    values.insert("fps", 60);
    values.insert("size", 1);
    values.insert("width", 640);
    values.insert("height", 480);
    const auto number = [this](const char *key, const char *name, const char *unit, const char *before, int from, int to) {
        PreferenceField field;
        field.name   = name;
        field.unit   = unit;
        field.before = before;
        field.from   = from;
        field.to     = to;
        field.read   = [this, key] { return values.value(QString::fromLatin1(key)).toInt(); };
        field.write  = [this, key](int number) { values.insert(QString::fromLatin1(key), number); };
        return field;
    };

    Preference rate = row("rate", "look", Preference::Choice, "Frame timing");
    rate.choices    = [] { return QVariantList { choice(-1, "Follow the machine's refresh"), choice(0, "A steady rate") }; };
    rate.fields     = { number("fps", "Frames per second", "fps", nullptr, 15, 240) };
    rate.fieldsWhen = 0;
    Preference size = row("size", "look", Preference::Choice, "Size in a window");
    size.choices    = [] { return QVariantList { choice(1, "Fit the window"), choice(-2, "An exact size") }; };
    size.fields     = { number("width", "Width", "px", nullptr, 120, 2048), number("height", "Height", "px", "×", 120, 2048) };
    size.fieldsWhen = -2;
    size.hideFields = true;
    const QList<AppPreferences::Section> sections {
        { QStringLiteral("look"), "Appearance" }
    };
    preferences          = std::make_unique<AppPreferences>(sections, QList<Preference> { rate, size });
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    const auto fieldsOf = [window](const char *key) {
        return findItems(rowOf(window, key), [](const QQuickItem *item) { return QByteArray(item->metaObject()->className()).startsWith("NumberField"); });
    };
    QList<QQuickItem *> fps = fieldsOf("rate");
    ASSERT_EQ(fps.size(), 1);
    EXPECT_FALSE(fps.first()->isEnabled());
    EXPECT_EQ(fps.first()->property("text").toString(), QStringLiteral("60"));
    EXPECT_TRUE(fieldsOf("size").isEmpty());

    /* Picked, the rate takes a number typed and Enter */
    EXPECT_TRUE(preferences->set(QStringLiteral("rate"), 0));
    settle(window);
    ASSERT_TRUE(fps.first()->isEnabled());
    fps.first()->forceActiveFocus();
    for (const char key : { '7', '5' })
        QTest::keyClick(window, key);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(values.value("fps"), 75);

    /* Picked from its list, an exact size shows its width and height and
       takes the width typed at once; the keys step them */
    ASSERT_TRUE(clickText(window, QStringLiteral("Fit the window"), rowOf(window, "size")));
    settle(window);
    ASSERT_TRUE(clickText(window, QStringLiteral("An exact size")));
    const QDeadlineTimer closing(5000);
    while ((findItems(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("An exact size"))).size() > 1) && !closing.hasExpired())
        settle(window);
    for (const char key : { '8', '0', '0' })
        QTest::keyClick(window, key);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(values.value("size"), -2);
    EXPECT_EQ(values.value("width"), 800);
    QList<QQuickItem *> size2 = fieldsOf("size");
    ASSERT_EQ(size2.size(), 2);
    EXPECT_TRUE(shownTexts(rowOf(window, "size")).contains(QString::fromUtf8("×")));
    size2.last()->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_PageUp);
    EXPECT_EQ(values.value("height"), 490);
    EXPECT_EQ(size2.last()->property("text").toString(), QStringLiteral("490"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A choice's list is wide enough for its longest entry, whichever is picked:
   no entry is cut off */
TEST_F(PreferencesUi, AChoiceShowsEveryEntryWhole)
{
    values.insert("remove", 0);
    Preference remove = row("remove", "start", Preference::Choice, "Removing a machine");
    remove.choices    = [] {
        return QVariantList { choice(0, "Deletes its folder"), choice(1, "Moves its folder to the Recycle Bin, to bring back later") };
    };
    const QList<AppPreferences::Section> sections {
        { QStringLiteral("start"), "Starting and closing" }
    };
    preferences          = std::make_unique<AppPreferences>(sections, QList<Preference> { remove });
    QQuickWindow *window = open();
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Deletes its folder"), rowOf(window, "remove")));
    settle(window);
    for (const char *text : { "Deletes its folder", "Moves its folder to the Recycle Bin, to bring back later" }) {
        const QList<QQuickItem *> shown = findItems(window->contentItem(), itemWith("QQuickText", "text", QString::fromUtf8(text)));
        EXPECT_FALSE(shown.isEmpty()) << text;
        for (const QQuickItem *item : shown)
            EXPECT_FALSE(item->property("truncated").toBool()) << text;
    }
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
