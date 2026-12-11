/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the models behind the Preferences page: the rows a
 *          table of preference descriptors makes, and the shortcuts over
 *          a table of key bindings, both kept in memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_shortcuts.hpp"

#include <QCoreApplication>
#include <QSignalSpy>

#include <memory>

/* The setting the emulator keeps in 86box.c, which the module reads */
extern "C" {
int color_scheme = 0;
}

namespace {

/* Values the descriptors keep, by key, and what was written */
struct Values {
    QVariantMap values;
    QStringList written;

    Preference row(const QString &key, Preference::Kind kind, const char *label)
    {
        Preference preference;
        preference.key     = key;
        preference.section = QStringLiteral("main");
        preference.kind    = kind;
        preference.label   = label;
        preference.read    = [this, key] { return values.value(key); };
        preference.write   = [this, key](const QVariant &value) {
            values.insert(key, value);
            written << key;
        };
        return preference;
    }
};

/* The one section the tables here put their rows in */
const QList<AppPreferences::Section> oneSection {
    { QStringLiteral("main"), "Main" }
};

QVariant
data(QAbstractItemModel *model, const QString &key, int role)
{
    for (int row = 0; row < model->rowCount(); row++)
        if (model->index(row, 0).data(PreferenceModel::Key).toString() == key)
            return model->index(row, 0).data(role);
    return {};
}

/* Bindings in memory: their keys by name, and the names written */
struct Bindings {
    QMap<QString, QString> keys;
    QStringList            written;

    KeyBinding binding(const QString &name, const char *label, const QString &defaultKeys)
    {
        keys.insert(name, defaultKeys);
        KeyBinding binding;
        binding.name            = name;
        binding.label           = label;
        binding.group           = QStringLiteral("machine");
        binding.defaultSequence = defaultKeys;
        binding.read            = [this, name] { return keys.value(name); };
        binding.write           = [this, name](const QString &sequence) {
            keys.insert(name, sequence);
            written << name;
        };
        return binding;
    }

    std::unique_ptr<Shortcuts> shortcuts()
    {
        return std::make_unique<Shortcuts>(QList<Shortcuts::GroupTitle> {
                                               { QStringLiteral("machine"), "In a machine's window" }
        },
                                           QList<KeyBinding> {
                                               binding(QStringLiteral("fullscreen"), "Full screen, on and off", QStringLiteral("Ctrl+Alt+PgUp")),
                                               binding(QStringLiteral("pause"), "Pause and resume", QStringLiteral("Ctrl+Shift+P")),
                                               binding(QStringLiteral("mute"), "Mute", QString()),
                                           });
    }
};

QString
keysOf(Shortcuts &shortcuts, const QString &name)
{
    for (int row = 0; row < shortcuts.rowCount(); row++)
        if (shortcuts.index(row).data(Shortcuts::Name).toString() == name)
            return shortcuts.index(row).data(Shortcuts::Sequence).toString();
    return QStringLiteral("(no such binding)");
}

}

/* A change writes the one preference and shows every row as it is now: a
   row that only counts while a box is ticked follows the box */
TEST(PreferenceModel, AChangeWritesItsRowAndShowsTheRest)
{
    Values     values;
    Preference shown = values.row(QStringLiteral("shown"), Preference::Toggle, "Show it");
    Preference what  = values.row(QStringLiteral("what"), Preference::Choice, "What it shows");
    what.enabled     = [&values] { return values.values.value(QStringLiteral("shown")).toBool(); };
    what.choices     = [] {
        return QVariantList {
            QVariantMap { { "value", 1 }, { "text", "Name" }     },
            QVariantMap { { "value", 2 }, { "text", "Hardware" } }
        };
    };
    values.values = {
        { "shown", false },
        { "what",  1     }
    };

    AppPreferences preferences(oneSection, { shown, what });
    QSignalSpy     changed(&preferences, &AppPreferences::changed);
    QSignalSpy     rows(preferences.settings(), &QAbstractItemModel::dataChanged);

    /* Out of reach while the box is clear */
    EXPECT_EQ(data(preferences.settings(), "what", PreferenceModel::Enabled), false);
    EXPECT_FALSE(preferences.set(QStringLiteral("what"), 2));
    EXPECT_TRUE(values.written.isEmpty());

    EXPECT_TRUE(preferences.set(QStringLiteral("shown"), true));
    EXPECT_EQ(values.written, QStringList { "shown" });
    EXPECT_EQ(changed.count(), 1);
    EXPECT_EQ(rows.count(), 2);
    EXPECT_EQ(data(preferences.settings(), "what", PreferenceModel::Enabled), true);

    EXPECT_TRUE(preferences.set(QStringLiteral("what"), 2));
    EXPECT_EQ(data(preferences.settings(), "what", PreferenceModel::Value), 2);

    /* The value it has already is no change */
    EXPECT_FALSE(preferences.set(QStringLiteral("what"), 2));
    EXPECT_EQ(changed.count(), 2);
}

/* Another process changed a value: reloading shows it */
TEST(PreferenceModel, ReloadShowsChangesMadeElsewhere)
{
    Values values;
    values.values = {
        { "a", true  },
        { "b", false }
    };
    AppPreferences preferences(oneSection, { values.row(QStringLiteral("a"), Preference::Toggle, "A"), values.row(QStringLiteral("b"), Preference::Toggle, "B") });
    QSignalSpy     rows(preferences.settings(), &QAbstractItemModel::dataChanged);

    values.values.insert(QStringLiteral("b"), true);
    preferences.reload();
    ASSERT_EQ(rows.count(), 1);
    EXPECT_EQ(rows.first().at(0).toModelIndex().row(), 1);
    EXPECT_EQ(data(preferences.settings(), "b", PreferenceModel::Value), true);
    EXPECT_TRUE(values.written.isEmpty());
}

/* A change that changes another row's choices, as a sound system does the
   devices sound plays through, says so for that row */
TEST(PreferenceModel, AChangeSaysWhichChoicesChanged)
{
    Values     values;
    Preference system = values.row(QStringLiteral("system"), Preference::Choice, "System");
    Preference device = values.row(QStringLiteral("device"), Preference::Choice, "Device");
    device.choices    = [&values] {
        QVariantList list;
        for (const QString &name : values.values.value(QStringLiteral("system")).toStringList()) {
            QVariantMap entry;
            entry.insert(QStringLiteral("value"), name);
            entry.insert(QStringLiteral("text"), name);
            list.append(entry);
        }
        return list;
    };
    values.values = {
        { "system", QStringList { "Speakers" } },
        { "device", "Speakers"                 }
    };

    AppPreferences preferences(oneSection, { system, device });
    QSignalSpy     rows(preferences.settings(), &QAbstractItemModel::dataChanged);

    EXPECT_TRUE(preferences.set(QStringLiteral("system"), QStringList { "Speakers", "Headphones" }));
    bool choicesSaid = false;
    for (const QList<QVariant> &signal : rows)
        if (signal.at(0).toModelIndex().row() == 1)
            choicesSaid = signal.at(2).value<QList<int>>().contains(PreferenceModel::Choices);
    EXPECT_TRUE(choicesSaid);
    EXPECT_EQ(data(preferences.settings(), "device", PreferenceModel::Choices).toList().size(), 2);
}

/* A row is found by its label, its detail and the texts of its choices */
TEST(PreferenceModel, SearchHoldsEveryTextOfARow)
{
    Values     values;
    Preference theme = values.row(QStringLiteral("theme"), Preference::Segments, "Theme");
    theme.detail     = "How it looks";
    theme.choices    = [] { return QVariantList {
                             QVariantMap { { "value", 0 }, { "text", "Light" } }
 }; };

    AppPreferences preferences(oneSection, { theme });
    const QString  search = data(preferences.settings(), "theme", PreferenceModel::Search).toString();
    EXPECT_TRUE(search.contains(QStringLiteral("Theme")));
    EXPECT_TRUE(search.contains(QStringLiteral("How it looks")));
    EXPECT_TRUE(search.contains(QStringLiteral("Light")));
}

/* Reset all writes the defaults there are, and only where they differ */
TEST(PreferenceModel, ResetAllWritesTheDefaults)
{
    Values     values;
    Preference a   = values.row(QStringLiteral("a"), Preference::Toggle, "A");
    a.defaultValue = true;
    Preference b   = values.row(QStringLiteral("b"), Preference::Toggle, "B");
    b.defaultValue = false;
    Preference c   = values.row(QStringLiteral("c"), Preference::Folder, "C");
    values.values  = {
        { "a", false   },
        { "b", false   },
        { "c", "/here" }
    };

    AppPreferences preferences(oneSection, { a, b, c });
    preferences.resetAll();
    EXPECT_EQ(values.written, QStringList { "a" });
    EXPECT_EQ(values.values.value("c"), QStringLiteral("/here"));
}

/* A key press is the keys with the modifiers held; a modifier alone is none */
TEST(Shortcuts, KeyPressesMakeSequences)
{
    EXPECT_EQ(Shortcuts::sequenceOf(Qt::Key_Return, Qt::ControlModifier | Qt::AltModifier), QStringLiteral("Ctrl+Alt+Return"));
    EXPECT_EQ(Shortcuts::sequenceOf(Qt::Key_F11, Qt::ControlModifier | Qt::ShiftModifier | Qt::KeypadModifier), QStringLiteral("Ctrl+Shift+F11"));
    EXPECT_EQ(Shortcuts::sequenceOf(Qt::Key_Backtab, Qt::ShiftModifier), QStringLiteral("Shift+Tab"));
    EXPECT_EQ(Shortcuts::sequenceOf(Qt::Key_Shift, Qt::ShiftModifier), QString());
    EXPECT_EQ(Shortcuts::sequenceOf(Qt::Key_Control, Qt::ControlModifier), QString());

    EXPECT_EQ(Shortcuts::keysOf(QStringLiteral("Ctrl+Alt+PgUp")), QStringLiteral("Ctrl Alt PgUp"));
    // The main Enter key is Enter on a PC's keyboard, not Qt's "Return"
    EXPECT_EQ(Shortcuts::keysOf(QStringLiteral("Ctrl+Alt+Return")), QStringLiteral("Ctrl Alt Enter"));
    EXPECT_EQ(Shortcuts::keysOf(QString()), QString());

    EXPECT_TRUE(Shortcuts::reserved(QStringLiteral("Alt+Tab")));
    EXPECT_TRUE(Shortcuts::reserved(QStringLiteral("ctrl+alt+del")));
    EXPECT_FALSE(Shortcuts::reserved(QStringLiteral("Ctrl+Alt+PgUp")));
}

/* Keys another command has clash: taking them leaves that one without */
TEST(Shortcuts, TakingTheKeysOfAnotherClearsIt)
{
    Bindings   bindings;
    auto       shortcuts = bindings.shortcuts();
    QSignalSpy changed(shortcuts.get(), &Shortcuts::changed);

    EXPECT_EQ(shortcuts->clashWith(QStringLiteral("mute"), QStringLiteral("Ctrl+Shift+P")), QStringLiteral("Pause and resume"));
    EXPECT_EQ(shortcuts->clashWith(QStringLiteral("pause"), QStringLiteral("Ctrl+Shift+P")), QString());
    EXPECT_EQ(shortcuts->clashWith(QStringLiteral("mute"), QStringLiteral("Ctrl+M")), QString());

    EXPECT_TRUE(shortcuts->set(QStringLiteral("mute"), QStringLiteral("Ctrl+Shift+P")));
    EXPECT_EQ(keysOf(*shortcuts, "mute"), QStringLiteral("Ctrl+Shift+P"));
    EXPECT_EQ(keysOf(*shortcuts, "pause"), QString());
    EXPECT_EQ(bindings.keys.value("pause"), QString());
    EXPECT_EQ(changed.count(), 1);

    /* The system's keys are refused, and change nothing */
    EXPECT_FALSE(shortcuts->set(QStringLiteral("mute"), QStringLiteral("Alt+Tab")));
    EXPECT_EQ(keysOf(*shortcuts, "mute"), QStringLiteral("Ctrl+Shift+P"));
}

/* A command goes back to its default keys, or every command does */
TEST(Shortcuts, ResetGivesBackTheDefaults)
{
    Bindings bindings;
    auto     shortcuts = bindings.shortcuts();

    shortcuts->clear(QStringLiteral("fullscreen"));
    EXPECT_EQ(keysOf(*shortcuts, "fullscreen"), QString());
    EXPECT_FALSE(shortcuts->index(0).data(Shortcuts::IsDefault).toBool());
    shortcuts->reset(QStringLiteral("fullscreen"));
    EXPECT_EQ(keysOf(*shortcuts, "fullscreen"), QStringLiteral("Ctrl+Alt+PgUp"));
    EXPECT_TRUE(shortcuts->index(0).data(Shortcuts::IsDefault).toBool());

    shortcuts->set(QStringLiteral("mute"), QStringLiteral("Ctrl+Alt+PgUp"));
    shortcuts->set(QStringLiteral("pause"), QStringLiteral("Ctrl+P"));
    bindings.written.clear();
    shortcuts->resetAll();
    EXPECT_EQ(keysOf(*shortcuts, "fullscreen"), QStringLiteral("Ctrl+Alt+PgUp"));
    EXPECT_EQ(keysOf(*shortcuts, "pause"), QStringLiteral("Ctrl+Shift+P"));
    EXPECT_EQ(keysOf(*shortcuts, "mute"), QString());
    EXPECT_EQ(bindings.keys.value("mute"), QString());
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QCoreApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
