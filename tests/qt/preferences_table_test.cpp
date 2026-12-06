/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the preferences table over the emulator's global
 *          settings, on a global configuration file of their own that
 *          config.c loads and saves.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_updates.hpp"
#include "qstring_print.hpp"
#include "qt_preferences_table.hpp"
#include "qt_quick_romset.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>

#include <clocale>
#include <cstdio>
#include <memory>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/sound.h>
#include <86box/vid_video_input.h>

extern int sound_reopened;
}

namespace {

/* A ROM set in memory, for its row: the test says how it stands */
class FakeRomSet final : public RomSet {
public:
    using RomSet::setState;

    void get() override { asked << QStringLiteral("get"); }
    void useFolder() override { asked << QStringLiteral("useFolder"); }

    QStringList asked;
};

class PreferenceTableTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        ASSERT_TRUE(folder.isValid());
        file = folder.filePath(QStringLiteral("global.cfg"));
        std::snprintf(global_cfg_path, sizeof(global_cfg_path), "%s", file.toUtf8().constData());
        for (int x = 0; x < NUM_ACCELS; x++)
            acc_keys[x] = def_acc_keys[x];
    }

    /* Writes the global configuration file and loads it, as the emulator
       does when it starts */
    void start(const QByteArray &text)
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(text);
        out.close();
        config_load_global();
    }

    /* The file's value of an entry, as an INI reader sees it */
    QVariant saved(const QString &key) const
    {
        return QSettings(file, QSettings::IniFormat).value(key);
    }

    /* The preferences with every hook, and the keys of the rows */
    std::unique_ptr<AppPreferences> open()
    {
        PreferenceTable::Hooks hooks;
        hooks.machinesRunning      = [this] { return running; };
        hooks.machineFolderChanged = [this] { folderChanges++; };
        hooks.updates              = &updates;
        hooks.openFolder           = [this](const QString &path) { opened << path; };
        hooks.romSet               = &roms;
        hooks.romFolder            = QStringLiteral("/roms");
        auto preferences           = std::make_unique<AppPreferences>(PreferenceTable::sections(), PreferenceTable::preferences(hooks),
                                                                      new Shortcuts(PreferenceTable::shortcutGroups(), PreferenceTable::keyBindings()),
                                                                      PreferenceTable::shortcutsSection());
        return preferences;
    }

    static QVariant value(AppPreferences &preferences, const QString &key)
    {
        auto *model = preferences.settings();
        for (int row = 0; row < model->rowCount(); row++) {
            const QModelIndex index = model->index(row, 0);
            if (index.data(PreferenceModel::Key).toString() == key)
                return index.data(PreferenceModel::Value);
        }
        return {};
    }

    /* A row's role, by key */
    static QVariant data(AppPreferences &preferences, const QString &key, int role)
    {
        auto *model = preferences.settings();
        for (int row = 0; row < model->rowCount(); row++) {
            const QModelIndex index = model->index(row, 0);
            if (index.data(PreferenceModel::Key).toString() == key)
                return index.data(role);
        }
        return {};
    }

    /* The texts of a row's buttons */
    static QStringList actionTexts(AppPreferences &preferences, const QString &key)
    {
        QStringList texts;
        for (const QVariant &action : data(preferences, key, PreferenceModel::Actions).toList())
            texts << action.toMap().value(QStringLiteral("text")).toString();
        return texts;
    }

    QTemporaryDir folder;
    QString       file;
    FakeRomSet    roms;
    QStringList   opened;
    bool          running       = false;
    int           folderChanges = 0;
    FakeUpdates   updates;
};

}

/* The rows show what the global configuration file holds */
TEST_F(PreferenceTableTest, RowsShowTheSavedSettings)
{
    start("[General]\ncolor_scheme = 2\nlanguage = en-GB\n\n[Emulator]\nconfirm_reset = 0\nvmm_path = /machines\n\n"
          "[Input]\nmouse_sensitivity = 1.5\n\n[Sound]\nsound_backend = other\nsound_output_device = HDMI\n");
    auto preferences = open();

    EXPECT_EQ(value(*preferences, "color_scheme"), 2);
    EXPECT_EQ(value(*preferences, "language"), 2);
    EXPECT_EQ(value(*preferences, "confirm_reset"), false);
    EXPECT_EQ(value(*preferences, "confirm_exit"), true);
    EXPECT_EQ(value(*preferences, "vmm_path"), QStringLiteral("/machines"));
    EXPECT_DOUBLE_EQ(value(*preferences, "mouse_sensitivity").toDouble(), 1.5);
    EXPECT_EQ(value(*preferences, "sound_backend"), 1);
    EXPECT_EQ(value(*preferences, "sound_output_device"), QStringLiteral("HDMI"));
}

/* A change is saved at once, as that one setting: the rest of the file stays
   as another process may have left it */
TEST_F(PreferenceTableTest, AChangeSavesOnlyItsSetting)
{
    start("[Emulator]\nconfirm_reset = 0\n");
    auto preferences = open();
    int  changes     = 0;
    QObject::connect(preferences.get(), &AppPreferences::changed, [&changes] { changes++; });

    /* Another process changes a setting after this one loaded the file */
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("[Emulator]\nconfirm_reset = 0\nconfirm_save = 0\n");
    }

    EXPECT_TRUE(preferences->set(QStringLiteral("do_auto_pause"), true));
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(do_auto_pause, 1);
    EXPECT_EQ(saved(QStringLiteral("Emulator/do_auto_pause")), QStringLiteral("1"));
    EXPECT_EQ(saved(QStringLiteral("Emulator/confirm_save")), QStringLiteral("0"));

    /* The same value again changes nothing */
    EXPECT_FALSE(preferences->set(QStringLiteral("do_auto_pause"), true));
    EXPECT_EQ(changes, 1);
}

/* Every row writes the setting it reads: a new value survives saving and
   loading the file again */
TEST_F(PreferenceTableTest, EveryRowSavesWhatItReads)
{
    start("");
    auto        preferences = open();
    auto       *model       = preferences->settings();
    QStringList tried;

    for (int row = 0; row < model->rowCount(); row++) {
        const QModelIndex index = model->index(row, 0);
        const QString     key   = index.data(PreferenceModel::Key).toString();
        const QVariant    now   = index.data(PreferenceModel::Value);
        QVariant          next;

        switch (Preference::Kind(index.data(PreferenceModel::Kind).toInt())) {
            case Preference::Toggle:
                next = !now.toBool();
                break;
            case Preference::Choice:
            case Preference::Segments:
                for (const QVariant &choice : index.data(PreferenceModel::Choices).toList())
                    if (choice.toMap().value(QStringLiteral("value")) != now)
                        next = choice.toMap().value(QStringLiteral("value"));
                break;
            case Preference::Slider:
                next = index.data(PreferenceModel::Range).toMap().value(QStringLiteral("to"));
                break;
            case Preference::Folder:
            case Preference::File:
                next = QStringLiteral("/somewhere/%1").arg(key);
                break;
            case Preference::None:
                continue;
        }
        ASSERT_TRUE(next.isValid()) << qPrintable(key);
        EXPECT_TRUE(preferences->set(key, next)) << qPrintable(key);
        tried << qPrintable(key);
    }

    /* What each row shows after loading the file again, as a new process */
    QVariantMap wanted;
    for (const QString &key : tried)
        wanted.insert(key, value(*preferences, key));
    config_load_global();
    auto again = open();
    for (const QString &key : tried)
        EXPECT_EQ(value(*again, key), wanted.value(key)) << qPrintable(key);
    EXPECT_GE(tried.size(), 18);
}

/* The machine folder cannot change while machines run; a new one is the one
   in use at once */
TEST_F(PreferenceTableTest, MachineFolderFollowsTheMachines)
{
    start("[Emulator]\nvmm_path = /machines\n");
    vmm_path[0]      = '\0';
    auto preferences = open();

    running = true;
    preferences->reload();
    EXPECT_FALSE(preferences->set(QStringLiteral("vmm_path"), QStringLiteral("/elsewhere")));
    EXPECT_EQ(folderChanges, 0);

    running = false;
    preferences->reload();
    EXPECT_TRUE(preferences->set(QStringLiteral("vmm_path"), QStringLiteral("/elsewhere")));
    EXPECT_EQ(folderChanges, 1);
    EXPECT_STREQ(vmm_path, "/elsewhere");
    EXPECT_EQ(saved(QStringLiteral("Emulator/vmm_path")), QStringLiteral("/elsewhere"));
}

/* A device belongs to its sound system: another system starts on the
   system's own output, and the sound moves at once */
TEST_F(PreferenceTableTest, SoundSystemTakesItsOwnDevice)
{
    start("[Sound]\nsound_output_device = Headphones\n");
    auto      preferences = open();
    const int reopened    = sound_reopened;

    EXPECT_TRUE(preferences->set(QStringLiteral("sound_backend"), 1));
    EXPECT_EQ(value(*preferences, "sound_output_device"), QString());
    EXPECT_EQ(saved(QStringLiteral("Sound/sound_backend")), QStringLiteral("other"));
    EXPECT_FALSE(saved(QStringLiteral("Sound/sound_output_device")).isValid());
    EXPECT_GT(sound_reopened, reopened);
}

/* The folder rows' buttons say what they do, in the texts' own characters,
   and do it */
TEST_F(PreferenceTableTest, FolderButtonsDoWhatTheySay)
{
    start("[Emulator]\nvmm_path = /machines\n");
    vmm_path[0] = '\0';
    roms.setState(RomSet::Missing);
    auto preferences = open();

    EXPECT_EQ(actionTexts(*preferences, "rom_set"), (QStringList { "Download it", "Change…" }));
    EXPECT_EQ(data(*preferences, "rom_set", PreferenceModel::Status).toMap().value("text"), QStringLiteral("Missing"));
    preferences->act(QStringLiteral("rom_set"), QStringLiteral("get"));
    preferences->act(QStringLiteral("rom_set"), QStringLiteral("folder"));
    EXPECT_EQ(roms.asked, (QStringList { "get", "useFolder" }));

    roms.setState(RomSet::Ready);
    preferences->reload();
    EXPECT_EQ(actionTexts(*preferences, "rom_set"), QStringList { "Change…" });
    EXPECT_EQ(data(*preferences, "rom_set", PreferenceModel::Status).toMap().value("text"), QStringLiteral("Complete"));

    EXPECT_EQ(actionTexts(*preferences, "vmm_path"), QStringList { "Open" });
    preferences->act(QStringLiteral("vmm_path"), QStringLiteral("open"));
    EXPECT_EQ(opened, QStringList { "/machines" });
}

/* The Updates row keeps when to check, says how the last check went and
   checks now */
TEST_F(PreferenceTableTest, UpdatesRowFollowsTheCheck)
{
    start("[Manager]\nupdate_check = 0\n");
    auto preferences = open();

    EXPECT_TRUE(preferences->set(QStringLiteral("update_check"), 2));
    EXPECT_EQ(saved(QStringLiteral("Manager/update_check")), QStringLiteral("2"));
    EXPECT_EQ(actionTexts(*preferences, "update_check"), QStringList { "Check now" });

    preferences->act(QStringLiteral("update_check"), QStringLiteral("check"));
    EXPECT_EQ(updates.checks, 1);
    preferences->reload();
    EXPECT_EQ(data(*preferences, "update_check", PreferenceModel::Status).toMap().value("text"), QStringLiteral("Checking…"));
    EXPECT_EQ(actionTexts(*preferences, "update_check"), QStringList());

    updates.setState(Updates::Available, QStringLiteral("1.1"));
    preferences->reload();
    EXPECT_EQ(data(*preferences, "update_check", PreferenceModel::Status).toMap().value("text"), QStringLiteral("1.1 is out"));
}

/* Reset all gives every preference its default and keeps the folders */
TEST_F(PreferenceTableTest, ResetAllKeepsTheFolders)
{
    start("[General]\ncolor_scheme = 2\n\n[Emulator]\nconfirm_exit = 0\nvmm_path = /machines\n\n[Keybinds]\npause = Ctrl+Alt+P\n");
    vmm_path[0]      = '\0';
    auto preferences = open();

    preferences->resetAll();
    EXPECT_EQ(value(*preferences, "color_scheme"), 0);
    EXPECT_EQ(value(*preferences, "confirm_exit"), true);
    EXPECT_EQ(value(*preferences, "vmm_path"), QStringLiteral("/machines"));
    EXPECT_FALSE(saved(QStringLiteral("General/color_scheme")).isValid());
    EXPECT_FALSE(saved(QStringLiteral("Keybinds/pause")).isValid());
}

/* The shortcuts are the emulator's bindings, each saved as it changes; one
   the table names nowhere still shows, under the emulator's name */
TEST_F(PreferenceTableTest, ShortcutsAreTheEmulatorsBindings)
{
    start("[Keybinds]\nmute = none\n");
    auto       preferences = open();
    Shortcuts *shortcuts   = preferences->shortcuts();
    ASSERT_NE(shortcuts, nullptr);
    EXPECT_EQ(shortcuts->rowCount(), NUM_ACCELS);

    QStringList names;
    for (int row = 0; row < shortcuts->rowCount(); row++)
        names << shortcuts->index(row).data(Shortcuts::Name).toString();
    EXPECT_EQ(names.first(), QStringLiteral("release_mouse"));
    EXPECT_EQ(names.last(), QStringLiteral("new_binding"));
    EXPECT_EQ(shortcuts->index(int(names.indexOf(QStringLiteral("new_binding")))).data(Shortcuts::Label), QStringLiteral("A new binding"));
    EXPECT_EQ(shortcuts->index(int(names.indexOf(QStringLiteral("mute")))).data(Shortcuts::Sequence), QString());

    /* Taking the keys of another command saves both */
    EXPECT_TRUE(shortcuts->set(QStringLiteral("mute"), QStringLiteral("Ctrl+Shift+P")));
    EXPECT_EQ(saved(QStringLiteral("Keybinds/mute")), QStringLiteral("Ctrl+Shift+P"));
    EXPECT_EQ(saved(QStringLiteral("Keybinds/pause")), QStringLiteral("none"));
    EXPECT_STREQ(acc_keys[FindAccelerator("pause")].seq, "");
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QCoreApplication app(argc, argv);
    /* The emulator reads and writes numbers the C way, as it sets it */
    setlocale(LC_NUMERIC, "C");
    return RUN_ALL_TESTS();
}
