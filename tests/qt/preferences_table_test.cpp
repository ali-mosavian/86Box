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
#include "qt_quick_systemwords.hpp"

#include <QCoreApplication>
#include <QDir>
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
    void useFolder(const QUrl &folder) override { asked << "useFolder " + folder.toLocalFile(); }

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
        hooks.midiDevices          = [] {
            return QVariantList {
                QVariantMap { { "value", "none" },       { "text", "None" }       },
                QVariantMap { { "value", "fluidsynth" }, { "text", "FluidSynth" } },
            };
        };
        hooks.graphicsProcessors   = [] { return QStringList { "Built-in graphics", "Card" }; };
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
    start("[General]\ncolor_scheme = 2\nwindow_frame = 1\nlanguage = en-GB\n\n[Emulator]\nconfirm_reset = 0\nvmm_path = /machines\n\n"
          "[Input]\nmouse_sensitivity = 1.5\n\n[Sound]\nsound_backend = other\nsound_output_device = HDMI\n");
    auto preferences = open();

    EXPECT_EQ(value(*preferences, "color_scheme"), 2);
    EXPECT_EQ(value(*preferences, "window_frame"), 1);
    EXPECT_EQ(value(*preferences, "language"), 2);
    EXPECT_EQ(value(*preferences, "confirm_reset"), false);
    EXPECT_EQ(value(*preferences, "confirm_exit"), true);
    EXPECT_EQ(value(*preferences, "vmm_path"), QStringLiteral("/machines"));
    EXPECT_DOUBLE_EQ(value(*preferences, "mouse_sensitivity").toDouble(), 1.5);
    EXPECT_EQ(value(*preferences, "sound_backend"), 1);
    EXPECT_EQ(value(*preferences, "sound_output_device"), QStringLiteral("HDMI"));
}

/* The settings every machine starts from keep their own names, in the
   sections of their kind */
TEST_F(PreferenceTableTest, MachineDefaultsKeepTheirNames)
{
    start("[Emulator]\nwindow_close = 2\n\n[Screen]\nscale = -1\nshape = 0\nvid_renderer = qt_vulkan\n\n"
          "[Input]\nmouse_capture = 1\n\n[Sound]\nvolume = 50\nmidi_device = fluidsynth\n");
    auto preferences = open();

    EXPECT_EQ(value(*preferences, "window_close"), 2);
    EXPECT_EQ(value(*preferences, "scale"), -1);
    EXPECT_EQ(value(*preferences, "shape"), 0);
    EXPECT_EQ(value(*preferences, "vid_renderer"), QStringLiteral("qt_vulkan"));
    EXPECT_EQ(value(*preferences, "mouse_capture"), 1);
    EXPECT_DOUBLE_EQ(value(*preferences, "volume").toDouble(), 0.5);
    EXPECT_EQ(value(*preferences, "midi_device"), QStringLiteral("fluidsynth"));

    EXPECT_TRUE(preferences->set(QStringLiteral("video_framerate"), 0));
    EXPECT_TRUE(preferences->set(QStringLiteral("system_keys"), 2));
    EXPECT_TRUE(preferences->set(QStringLiteral("volume"), 0.8));
    EXPECT_EQ(saved(QStringLiteral("Screen/video_framerate")), QStringLiteral("60"));
    EXPECT_EQ(saved(QStringLiteral("Input/system_keys")), QStringLiteral("2"));
    EXPECT_EQ(saved(QStringLiteral("Sound/volume")), QStringLiteral("80"));

    /* Back to how a machine is without one, nothing is kept */
    EXPECT_TRUE(preferences->set(QStringLiteral("scale"), 1));
    EXPECT_FALSE(saved(QStringLiteral("Screen/scale")).isValid());
}

/* An exact size in a window and a steady frame rate take numbers typed
   after their choice, which count only with it */
TEST_F(PreferenceTableTest, AnExactSizeAndASteadyRateTakeNumbers)
{
    start("[Screen]\nscale = -2\nwindow_fixed_res = 800x600\nvideo_framerate = 75\n");
    auto preferences = open();

    const auto numbers = [&](const char *key) {
        QList<int> list;
        for (const QVariant &number : data(*preferences, QString::fromLatin1(key), PreferenceModel::FieldValues).toList())
            list << number.toInt();
        return list;
    };
    EXPECT_EQ(value(*preferences, "scale"), -2);
    EXPECT_EQ(numbers("scale"), QList<int>({ 800, 600 }));
    EXPECT_EQ(value(*preferences, "video_framerate"), 0);
    EXPECT_EQ(numbers("video_framerate"), QList<int>({ 75 }));

    /* Kept to the range, saved as the emulator writes them */
    EXPECT_TRUE(preferences->setField(QStringLiteral("scale"), 1, 4000));
    EXPECT_EQ(saved(QStringLiteral("Screen/window_fixed_res")), QStringLiteral("800x2048"));
    EXPECT_TRUE(preferences->setField(QStringLiteral("video_framerate"), 0, 100));
    EXPECT_EQ(saved(QStringLiteral("Screen/video_framerate")), QStringLiteral("100"));
    EXPECT_FALSE(preferences->setField(QStringLiteral("video_framerate"), 0, 100));
    EXPECT_FALSE(preferences->setField(QStringLiteral("video_framerate"), 1, 100));

    /* Following the machine, the rate waits at 60 and takes no number */
    EXPECT_TRUE(preferences->set(QStringLiteral("video_framerate"), -1));
    EXPECT_FALSE(saved(QStringLiteral("Screen/video_framerate")).isValid());
    EXPECT_EQ(numbers("video_framerate"), QList<int>({ 60 }));
    EXPECT_FALSE(preferences->setField(QStringLiteral("video_framerate"), 0, 90));
    EXPECT_TRUE(preferences->set(QStringLiteral("video_framerate"), 0));
    EXPECT_EQ(saved(QStringLiteral("Screen/video_framerate")), QStringLiteral("60"));

    /* The size's numbers show only with an exact size; 640 by 480 is what a
       machine gets without one, and is not written */
    const QVariantList fields = data(*preferences, QStringLiteral("scale"), PreferenceModel::Fields).toList();
    ASSERT_EQ(fields.size(), 2);
    EXPECT_EQ(fields.at(0).toMap().value(QStringLiteral("when")), -2);
    EXPECT_TRUE(fields.at(0).toMap().value(QStringLiteral("hide")).toBool());
    EXPECT_EQ(fields.at(1).toMap().value(QStringLiteral("before")), QString::fromUtf8("×"));
    EXPECT_EQ(fields.at(1).toMap().value(QStringLiteral("unit")), QStringLiteral("px"));
    EXPECT_EQ(fields.at(1).toMap().value(QStringLiteral("from")), 120);
    EXPECT_TRUE(preferences->setField(QStringLiteral("scale"), 0, 640));
    EXPECT_TRUE(preferences->setField(QStringLiteral("scale"), 1, 480));
    EXPECT_FALSE(saved(QStringLiteral("Screen/window_fixed_res")).isValid());
    EXPECT_TRUE(preferences->set(QStringLiteral("scale"), -1));
    EXPECT_FALSE(preferences->setField(QStringLiteral("scale"), 0, 800));
}

/* MIDI starts with Off; Vulkan and its GPUs show only where a GPU has it */
TEST_F(PreferenceTableTest, ChoicesComeFromThisComputer)
{
    start("");
    auto preferences = open();

    const auto texts = [](AppPreferences &shown, const char *key) {
        QStringList found;
        for (const QVariant &choice : data(shown, key, PreferenceModel::Choices).toList())
            found << choice.toMap().value(QStringLiteral("text")).toString();
        return found;
    };
    EXPECT_EQ(texts(*preferences, "midi_device"), (QStringList { "Off", "FluidSynth" }));
    EXPECT_EQ(texts(*preferences, "video_vk_device"), (QStringList { "Automatic", "Built-in graphics", "Card" }));
    EXPECT_TRUE(texts(*preferences, "vid_renderer").contains(QStringLiteral("Vulkan")));

    AppPreferences without(PreferenceTable::sections(), PreferenceTable::preferences({}), nullptr, QString());
    EXPECT_FALSE(texts(without, "vid_renderer").contains(QStringLiteral("Vulkan")));
    EXPECT_EQ(texts(without, "video_vk_device"), QStringList { "Automatic" });
}

/* Clearing the used-lately lists asks first, waits until no machine runs,
   and takes only the lists out of each machine's configuration */
TEST_F(PreferenceTableTest, ClearsTheUsedLatelyLists)
{
    QDir(folder.path()).mkpath(QStringLiteral("machines/dos/sub"));
    const QString dos  = folder.filePath(QStringLiteral("machines/dos/86box.cfg"));
    const QString deep = folder.filePath(QStringLiteral("machines/dos/sub/86box.cfg"));
    for (const QString &path : { dos, deep }) {
        QFile out(path);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("[Floppy and CD-ROM drives]\nfdd_01_type = 35_2hd\nfdd_01_image_history_01 = /disks/a.img\n"
                  "cdrom_01_image_history_02 = /discs/b.iso\n\n[Other removable devices]\nzip_01_image_history_01 = /zip.zip\n");
    }
    start(QStringLiteral("[Emulator]\nvmm_path = %1\n").arg(folder.filePath(QStringLiteral("machines"))).toUtf8());
    vmm_path[0]      = '\0';
    auto preferences = open();

    const QVariantMap clear = data(*preferences, "recent_images", PreferenceModel::Actions).toList().value(0).toMap();
    EXPECT_EQ(clear.value("text"), QStringLiteral("Clear…"));
    EXPECT_EQ(clear.value("ask").toMap().value("button"), QStringLiteral("Clear"));

    running = true;
    preferences->reload();
    EXPECT_FALSE(data(*preferences, "recent_images", PreferenceModel::Enabled).toBool());
    running = false;
    preferences->reload();
    EXPECT_TRUE(data(*preferences, "recent_images", PreferenceModel::Enabled).toBool());

    preferences->act(QStringLiteral("recent_images"), QStringLiteral("clear"));
    for (const QString &path : { dos, deep }) {
        QFile in(path);
        ASSERT_TRUE(in.open(QIODevice::ReadOnly));
        EXPECT_EQ(in.readAll(), QByteArray("[Floppy and CD-ROM drives]\nfdd_01_type = 35_2hd\n\n[Other removable devices]\n"));
    }
    EXPECT_EQ(data(*preferences, "recent_images", PreferenceModel::Status).toMap().value("text"), QStringLiteral("Cleared"));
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
        out.write("[Emulator]\nconfirm_reset = 0\nconfirm_exit = 0\n");
    }

    EXPECT_TRUE(preferences->set(QStringLiteral("do_auto_pause"), true));
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(do_auto_pause, 1);
    EXPECT_EQ(saved(QStringLiteral("Emulator/do_auto_pause")), QStringLiteral("1"));
    EXPECT_EQ(saved(QStringLiteral("Emulator/confirm_exit")), QStringLiteral("0"));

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
                next = index.data(PreferenceModel::Range).toMap().value((now == index.data(PreferenceModel::Range).toMap().value("to")) ? "from" : "to");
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

/* Default puts back the folder Beigebox keeps machines in, as a change does,
   and is not offered while that is the folder or machines run */
TEST_F(PreferenceTableTest, MachineFolderGoesBackToTheDefault)
{
    start("[Emulator]\nvmm_path = /machines\n");
    vmm_path[0]      = '\0';
    auto preferences = open();

    running = true;
    preferences->reload();
    preferences->act(QStringLiteral("vmm_path"), QStringLiteral("default"));
    EXPECT_EQ(folderChanges, 0);

    running = false;
    preferences->reload();
    EXPECT_EQ(actionTexts(*preferences, "vmm_path"), (QStringList { "Open", "Default" }));
    preferences->act(QStringLiteral("vmm_path"), QStringLiteral("default"));
    EXPECT_EQ(value(*preferences, "vmm_path"), QStringLiteral("/default/machines"));
    EXPECT_STREQ(vmm_path, "/default/machines");
    EXPECT_EQ(saved(QStringLiteral("Emulator/vmm_path")), QStringLiteral("/default/machines"));
    EXPECT_EQ(folderChanges, 1);
    EXPECT_EQ(actionTexts(*preferences, "vmm_path"), QStringList { "Open" });
    EXPECT_TRUE(opened.isEmpty());
}

/* Removing a machine calls the trash what this computer's system does, as
   the Library does */
TEST_F(PreferenceTableTest, RemovingAMachineNamesTheSystemsTrash)
{
#ifdef Q_OS_WIN
    EXPECT_EQ(SystemWords::trash(), QStringLiteral("Recycle Bin"));
#else
    EXPECT_EQ(SystemWords::trash(), QStringLiteral("Trash"));
#endif
    start("[Manager]\ndelete_to_trash = 1\n");
    auto preferences = open();

    const QVariantList choices = data(*preferences, "delete_to_trash", PreferenceModel::Choices).toList();
    ASSERT_EQ(choices.size(), 2);
    EXPECT_EQ(choices.first().toMap().value("text"), QStringLiteral("Moves its folder to the %1").arg(SystemWords::trash()));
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
    EXPECT_EQ(data(*preferences, "rom_set", PreferenceModel::Actions).toList().value(1).toMap().value("pick"), QStringLiteral("folder"));
    preferences->act(QStringLiteral("rom_set"), QStringLiteral("folder"), QUrl::fromLocalFile(QStringLiteral("/my/roms")));
    EXPECT_EQ(roms.asked, (QStringList { "get", "useFolder /my/roms" }));

    roms.setState(RomSet::Ready);
    preferences->reload();
    EXPECT_EQ(actionTexts(*preferences, "rom_set"), QStringList { "Change…" });
    EXPECT_EQ(data(*preferences, "rom_set", PreferenceModel::Status).toMap().value("text"), QStringLiteral("Complete"));

    EXPECT_EQ(actionTexts(*preferences, "vmm_path"), (QStringList { "Open", "Default" }));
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

/* USB activity shows until the user turns it off, as each machine's own
   setting did before the app kept it: on with no file, and after Reset all */
TEST_F(PreferenceTableTest, UsbActivityShowsUntilTurnedOff)
{
    start("");
    auto preferences = open();
    EXPECT_EQ(show_usb_activity, 1);
    EXPECT_EQ(value(*preferences, "usb_activity"), true);

    EXPECT_TRUE(preferences->set(QStringLiteral("usb_activity"), false));
    EXPECT_EQ(show_usb_activity, 0);
    EXPECT_EQ(saved(QStringLiteral("Screen/usb_activity")), 0);

    preferences->resetAll();
    EXPECT_EQ(show_usb_activity, 1);
    EXPECT_FALSE(saved(QStringLiteral("Screen/usb_activity")).isValid());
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
    EXPECT_EQ(shortcuts->index(int(names.indexOf(QStringLiteral("new_binding")))).data(Shortcuts::Label), QStringLiteral("A new binding"));
    EXPECT_EQ(shortcuts->index(int(names.indexOf(QStringLiteral("mute")))).data(Shortcuts::Sequence), QString());

    /* Where each works, as the emulator's table says: a machine's window
       gives the Library's keys to the program in it. One the emulator adds
       later works in a machine's window. The three the page shows first
       all work in a machine's window. */
    QStringList machine;
    QStringList library;
    QStringList featured;
    for (int row = 0; row < shortcuts->rowCount(); row++) {
        const QModelIndex index = shortcuts->index(row);
        const QString     group = index.data(Shortcuts::Group).toString();
        EXPECT_TRUE(group == QLatin1String("library") || group == QLatin1String("machine")) << qPrintable(group);
        (group == QLatin1String("library") ? library : machine) << index.data(Shortcuts::Name).toString();
        if (index.data(Shortcuts::Featured).toBool())
            featured << index.data(Shortcuts::Name).toString();
    }
    EXPECT_EQ(library, (QStringList { "command_palette", "change_hardware", "next_disk" }));
    EXPECT_EQ(machine.last(), QStringLiteral("new_binding"));
    EXPECT_EQ(names, machine + library);
    EXPECT_EQ(featured, (QStringList { "release_mouse", "fullscreen", "pause" }));
    QStringList titles;
    for (const QVariant &group : shortcuts->groups())
        titles << group.toMap().value(QStringLiteral("title")).toString();
    EXPECT_EQ(titles, (QStringList { "In a machine's window", "In the Library" }));
    EXPECT_TRUE(names.contains(QStringLiteral("paste_as_typing")));

    /* Taking the keys of another command saves both */
    EXPECT_TRUE(shortcuts->set(QStringLiteral("mute"), QStringLiteral("Ctrl+Shift+P")));
    EXPECT_EQ(saved(QStringLiteral("Keybinds/mute")), QStringLiteral("Ctrl+Shift+P"));
    EXPECT_EQ(saved(QStringLiteral("Keybinds/pause")), QStringLiteral("none"));
    EXPECT_STREQ(acc_keys[FindAccelerator("pause")].seq, "");
}

/* The bar's key reads by what it does, and each place says what it keeps
   and why (sheet N): the plain Ctrl keys kept on purpose, Mute without
   one, how the keyboard reaches the bar, and the Library's menus by Alt or
   F10. The tests' table has no Quit, so where it is listed is not tried
   here. */
TEST_F(PreferenceTableTest, ShortcutsAreNamedAndExplainedAsSheetNHasThem)
{
    start("");
    auto       preferences = open();
    Shortcuts *shortcuts   = preferences->shortcuts();
    ASSERT_NE(shortcuts, nullptr);

    QStringList labels;
    for (int row = 0; row < shortcuts->rowCount(); row++)
        labels << shortcuts->index(row).data(Shortcuts::Label).toString();
    EXPECT_TRUE(labels.contains(QStringLiteral("Move the keyboard to the bar")));
    EXPECT_FALSE(labels.contains(QStringLiteral("Show the bar in full screen")));

    QMap<QString, QString> notes;
    for (const QVariant &group : shortcuts->groups())
        notes.insert(group.toMap().value(QStringLiteral("id")).toString(), group.toMap().value(QStringLiteral("note")).toString());
    for (const char *said : { "uses Ctrl+Alt or none", "Ctrl End and Ctrl F11 are kept from 86Box", "Mute has no key",
                              "Ctrl Alt M moves the keyboard to the window's bar in every state", "Tab reaches the device strip",
                              "Esc gives the keyboard back to the machine" })
        EXPECT_TRUE(notes.value(QStringLiteral("machine")).contains(QString::fromUtf8(said))) << said;
    for (const char *said : { "Ctrl K, Ctrl E and Ctrl PgDn go to the program running there", "Alt or F10 opens the Library's menus" })
        EXPECT_TRUE(notes.value(QStringLiteral("library")).contains(QString::fromUtf8(said))) << said;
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
