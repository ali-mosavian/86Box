/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The table of preferences and key bindings the Preferences page
 *          shows, over the emulator's global settings: each row reads its
 *          setting and writes it, saving that one setting to the global
 *          configuration.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_preferences_table.hpp"

#include "qt_quick_romset.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/plat.h>
#include <86box/sound.h>
#include <86box/vid_video_input.h>
}

namespace PreferenceTable {

namespace {

    /* The languages the UI comes in, by code, each named in itself. The
       platform numbers them; this only names them. */
    const struct {
        const char *code;
        const char *name;
    } languages[] = {
        { "ca-ES", "Català"                  },
        { "cs-CZ", "Čeština"                },
        { "de-DE", "Deutsch"                  },
        { "el-GR", "Ελληνικά"         },
        { "en-GB", "English (United Kingdom)" },
        { "en-US", "English (United States)"  },
        { "es-ES", "Español (España)"       },
        { "fi-FI", "Suomi"                    },
        { "fr-FR", "Français"                },
        { "hr-HR", "Hrvatski"                 },
        { "it-IT", "Italiano"                 },
        { "ja-JP", "日本語"                },
        { "ko-KR", "한국어"                },
        { "nb-NO", "Norsk (bokmål)"          },
        { "nl-NL", "Nederlands"               },
        { "pl-PL", "Polski"                   },
        { "pt-BR", "Português (Brasil)"      },
        { "pt-PT", "Português (Portugal)"    },
        { "ru-RU", "Русский"           },
        { "ro-RO", "Română"                 },
        { "sk-SK", "Slovenčina"              },
        { "sl-SI", "Slovenščina"            },
        { "sv-SE", "Svenska"                  },
        { "tr-TR", "Türkçe"                 },
        { "uk-UA", "Українська"     },
        { "vi-VN", "Tiếng Việt"           },
        { "zh-CN", "简体中文"             },
        { "zh-TW", "繁體中文"             },
    };

    QString
    tr(const char *text)
    {
        return QCoreApplication::translate("Preferences", text);
    }

    QVariantMap
    choice(const QVariant &value, const QString &text)
    {
        return {
            { QStringLiteral("value"), value },
            { QStringLiteral("text"),  text  }
        };
    }

    QVariantMap
    action(const char *id, const char *text, const char *kind = "default")
    {
        return {
            { QStringLiteral("id"),   QLatin1String(id)       },
            { QStringLiteral("text"), QString::fromUtf8(text) },
            { QStringLiteral("kind"), QLatin1String(kind)     }
        };
    }

    /* Saves one setting of the global configuration, keeping the rest of
       the file as it is: another process may have changed it */
    void
    save(const char *head, const QString &name)
    {
        config_save_global_setting(head, name.toUtf8().constData());
    }

    /* A preference kept in an int of the emulator's, saved as name in the
       global configuration's section head */
    Preference
    stored(const char *name, const char *section, Preference::Kind kind, const char *label, const char *detail, int *variable,
           const char *head, int defaultValue)
    {
        Preference preference;
        preference.key          = QLatin1String(name);
        preference.section      = QLatin1String(section);
        preference.kind         = kind;
        preference.label        = label;
        preference.detail       = detail;
        preference.defaultValue = defaultValue;
        preference.read         = [variable] { return *variable; };
        preference.write        = [variable, head, key = preference.key](const QVariant &value) {
            *variable = value.toInt();
            save(head, key);
        };
        return preference;
    }

    /* A box to tick for an int of the emulator's that is 1 or 0 */
    Preference
    toggle(const char *name, const char *section, const char *label, const char *detail, int *variable, const char *head,
           bool defaultValue)
    {
        Preference preference   = stored(name, section, Preference::Toggle, label, detail, variable, head, 0);
        preference.defaultValue = defaultValue;
        preference.read         = [variable] { return *variable != 0; };
        preference.write        = [variable, head, key = preference.key](const QVariant &value) {
            *variable = value.toBool() ? 1 : 0;
            save(head, key);
        };
        return preference;
    }

    /* A pick of an int of the emulator's among values with texts */
    Preference
    pick(const char *name, const char *section, Preference::Kind kind, const char *label, const char *detail, int *variable,
         const char *head, int defaultValue, const QList<QPair<int, const char *>> &values)
    {
        Preference preference = stored(name, section, kind, label, detail, variable, head, defaultValue);
        preference.choices    = [values] {
            QVariantList list;
            for (const auto &[value, text] : values)
                list.append(choice(value, tr(text)));
            return list;
        };
        return preference;
    }

    Preference
    language()
    {
        Preference preference;
        preference.key          = QStringLiteral("language");
        preference.section      = QStringLiteral("look");
        preference.kind         = Preference::Choice;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Language");
        preference.defaultValue = 0;
        preference.read         = [] { return lang_id; };
        preference.write        = [](const QVariant &value) {
            lang_id = value.toInt();
            save("General", QStringLiteral("language"));
        };
        preference.choices = [] {
            QList<QPair<QString, QVariant>> named;
            for (const auto &language : languages) {
                QByteArray code(language.code);
                named.append({ QString::fromUtf8(language.name), plat_language_code(code.data()) });
            }
            std::sort(named.begin(), named.end(), [](const auto &a, const auto &b) { return a.first.localeAwareCompare(b.first) < 0; });

            QVariantList list { choice(0, tr("Match the system")) };
            for (const auto &[name, id] : named)
                list.append(choice(id, name));
            return list;
        };
        return preference;
    }

    Preference
    mouseSpeed()
    {
        Preference preference;
        preference.key          = QStringLiteral("mouse_sensitivity");
        preference.section      = QStringLiteral("keys");
        preference.kind         = Preference::Slider;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Mouse speed");
        preference.detail       = QT_TRANSLATE_NOOP("Preferences", "How far the machine's pointer moves for the same hand movement.");
        preference.defaultValue = 1.0;
        preference.range        = {
            { QStringLiteral("from"),    0.1  },
            { QStringLiteral("to"),      2.0  },
            { QStringLiteral("step"),    0.05 },
            { QStringLiteral("percent"), true },
            { QStringLiteral("reset"),   true },
        };
        preference.read  = [] { return mouse_sensitivity; };
        preference.write = [](const QVariant &value) {
            mouse_sensitivity = std::clamp(value.toDouble(), 0.1, 2.0);
            save("Input", QStringLiteral("mouse_sensitivity"));
        };
        return preference;
    }

    /* The output devices a sound backend lists, as choices, the system's
       own first */
    QVariantList
    outputDevices(int backend)
    {
        QVariantList list { choice(QString(), tr("The system's output")) };
        if (const char *devices = sound_backend_get_output_devices_of(backend))
            for (const char *device = devices; *device != '\0'; device += std::strlen(device) + 1)
                list.append(choice(QString::fromUtf8(device), QString::fromUtf8(device)));
        return list;
    }

    /* Moves the sound to what the settings say now, where it plays */
    void
    reopenSound()
    {
        if (sound_output_is_open())
            sound_reopen_output();
    }

    Preference
    soundOutput()
    {
        Preference preference;
        preference.key          = QStringLiteral("sound_output_device");
        preference.section      = QStringLiteral("sound");
        preference.kind         = Preference::Choice;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Play sound through");
        preference.defaultValue = QString();
        preference.read         = [] { return QString::fromUtf8(sound_output_device); };
        preference.choices      = [] { return outputDevices(sound_backend_current); };
        preference.write        = [](const QVariant &value) {
            std::snprintf(sound_output_device, sizeof(sound_output_device), "%s", value.toString().toUtf8().constData());
            save("Sound", QStringLiteral("sound_output_device"));
            reopenSound();
        };
        return preference;
    }

    Preference
    soundSystem()
    {
        Preference preference;
        preference.key          = QStringLiteral("sound_backend");
        preference.section      = QStringLiteral("sound");
        preference.kind         = Preference::Choice;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Sound system");
        preference.detail       = QT_TRANSLATE_NOOP("Preferences", "How Beigebox talks to this computer's audio. Change it only if sound crackles or is silent.");
        preference.defaultValue = sound_backend_get_default();
        preference.read         = [] { return sound_backend_current; };
        preference.choices      = [] {
            QVariantList list;
            for (int i = 0; i < sound_backend_get_count(); i++)
                list.append(choice(i, QString::fromUtf8(sound_backend_get_name(i))));
            return list;
        };
        preference.write = [](const QVariant &value) {
            sound_backend_current = value.toInt();
            save("Sound", QStringLiteral("sound_backend"));
            /* A device only means something to the backend it was picked for */
            const QString device = QString::fromUtf8(sound_output_device);
            bool          listed = false;
            for (const QVariant &entry : outputDevices(sound_backend_current))
                listed |= (entry.toMap().value(QStringLiteral("value")).toString() == device);
            if (!listed) {
                sound_output_device[0] = '\0';
                save("Sound", QStringLiteral("sound_output_device"));
            }
            reopenSound();
        };
        return preference;
    }

    /* The machine folder: the one given on the command line while it is in
       use, else the one the preferences keep */
    Preference
    machineFolder(const Hooks &hooks)
    {
        Preference preference;
        preference.key          = QStringLiteral("vmm_path");
        preference.section      = QStringLiteral("folders");
        preference.kind         = Preference::Folder;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Machines");
        preference.disabledNote = QT_TRANSLATE_NOOP("Preferences", "Turn off every machine to change it.");
        preference.read         = [] {
            const char *path = vmm_path[0] ? vmm_path : vmm_path_cfg;
            return QDir::toNativeSeparators(QDir::cleanPath(QString::fromUtf8(path)));
        };
        preference.enabled = [running = hooks.machinesRunning] { return !running || !running(); };
        preference.write   = [changed = hooks.machineFolderChanged](const QVariant &value) {
            const QByteArray path = QDir::cleanPath(QDir::fromNativeSeparators(value.toString())).toUtf8();
            std::snprintf(vmm_path_cfg, sizeof(vmm_path_cfg), "%s", path.constData());
            save("Emulator", QStringLiteral("vmm_path"));
            std::snprintf(vmm_path, sizeof(vmm_path), "%s", path.constData());
            if (changed)
                changed();
        };
        if (hooks.openFolder) {
            preference.actions = [] { return QVariantList { action("open", QT_TRANSLATE_NOOP("Preferences", "Open"), "quiet") }; };
            preference.act     = [open = hooks.openFolder](const QString &) {
                open(QString::fromUtf8(vmm_path[0] ? vmm_path : vmm_path_cfg));
            };
        }
        return preference;
    }

    Preference
    romSetFolder(const Hooks &hooks)
    {
        Preference preference;
        preference.key     = QStringLiteral("rom_set");
        preference.section = QStringLiteral("folders");
        preference.kind    = Preference::None;
        preference.label   = QT_TRANSLATE_NOOP("Preferences", "ROM set");
        preference.read    = [folder = hooks.romFolder] { return QDir::toNativeSeparators(folder); };
        preference.status  = [romSet = hooks.romSet]() -> QVariantMap {
            if (!romSet)
                return {};
            switch (romSet->state()) {
                case RomSet::Ready:
                    return {
                        { QStringLiteral("text"), tr("Complete")       },
                        { QStringLiteral("kind"), QStringLiteral("ok") }
                    };
                case RomSet::Getting:
                case RomSet::Installing:
                    return {
                        { QStringLiteral("text"), tr("Getting it…")       },
                        { QStringLiteral("kind"), QStringLiteral("neutral") }
                    };
                case RomSet::Failed:
                    return {
                        { QStringLiteral("text"), romSet->error()       },
                        { QStringLiteral("kind"), QStringLiteral("bad") }
                    };
                case RomSet::Missing:
                default:
                    return {
                        { QStringLiteral("text"), tr("Missing")         },
                        { QStringLiteral("kind"), QStringLiteral("bad") }
                    };
            }
        };
        preference.actions = [romSet = hooks.romSet] {
            QVariantList list;
            if (romSet && (romSet->state() != RomSet::Ready) && (romSet->state() != RomSet::Getting) && (romSet->state() != RomSet::Installing))
                list.append(action("get", QT_TRANSLATE_NOOP("Preferences", "Download it")));
            list.append(action("folder", QT_TRANSLATE_NOOP("Preferences", "Change…")));
            return list;
        };
        preference.act = [romSet = hooks.romSet](const QString &id) {
            if (!romSet)
                return;
            if (id == QLatin1String("get"))
                romSet->get();
            else
                romSet->useFolder();
        };
        return preference;
    }

    Preference
    ffmpeg()
    {
        Preference preference;
        preference.key          = QStringLiteral("video_input_ffmpeg");
        preference.section      = QStringLiteral("advanced");
        preference.kind         = Preference::File;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "FFmpeg program");
        preference.detail       = QT_TRANSLATE_NOOP("Preferences", "Plays video files and streams into a capture card. Leave empty to use the one this computer finds by itself.");
        preference.defaultValue = QString();
        preference.read         = [] { return QDir::toNativeSeparators(QString::fromUtf8(video_input_ffmpeg)); };
        preference.write        = [](const QVariant &value) {
            const QString    path   = QDir::fromNativeSeparators(value.toString().trimmed());
            const QByteArray ffmpeg = path.isEmpty() ? QByteArray() : QFileInfo(path).absoluteFilePath().toUtf8();
            std::snprintf(video_input_ffmpeg, sizeof(video_input_ffmpeg), "%s", ffmpeg.constData());
            save("Emulator", QStringLiteral("video_input_ffmpeg"));
        };
        return preference;
    }

#ifdef DISCORD
    /* The details the status shows while it is off, for when it is on again */
    int discordDetails = 1;

    QList<Preference>
    discord()
    {
        Preference shown;
        shown.key          = QStringLiteral("discord_presence");
        shown.section      = QStringLiteral("discord");
        shown.kind         = Preference::Toggle;
        shown.label        = QT_TRANSLATE_NOOP("Preferences", "Show running machines in my Discord status");
        shown.defaultValue = false;
        shown.read         = [] { return vmm_discord_presence != 0; };
        shown.write        = [](const QVariant &value) {
            if (vmm_discord_presence)
                discordDetails = vmm_discord_presence;
            vmm_discord_presence = value.toBool() ? discordDetails : 0;
            save("Manager", QStringLiteral("discord_presence"));
        };

        Preference details;
        details.key     = QStringLiteral("discord_details");
        details.section = QStringLiteral("discord");
        details.kind    = Preference::Choice;
        details.label   = QT_TRANSLATE_NOOP("Preferences", "What it shows");
        details.read    = [] { return vmm_discord_presence ? vmm_discord_presence : discordDetails; };
        details.enabled = [] { return vmm_discord_presence != 0; };
        details.choices = [] {
            return QVariantList {
                choice(1, tr("Machine name and hardware")),
                choice(2, tr("The hardware only")),
                choice(3, tr("Just that a machine is running")),
            };
        };
        details.write = [](const QVariant &value) {
            discordDetails = vmm_discord_presence = value.toInt();
            save("Manager", QStringLiteral("discord_presence"));
        };
        return { shown, details };
    }
#endif

    /* When to check for a newer version, how the last check went, and a
       check now */
    Preference
    updates(const Hooks &hooks)
    {
        Preference preference = pick("update_check", "advanced", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Updates"),
                                     nullptr, &vmm_update_check, "Manager", 1,
                                     {
                                         { 1, QT_TRANSLATE_NOOP("Preferences", "Check at every start") },
                                         { 2, QT_TRANSLATE_NOOP("Preferences", "Check every week")     },
                                         { 0, QT_TRANSLATE_NOOP("Preferences", "Never check")          },
        });
        preference.status     = [updates = hooks.updates]() -> QVariantMap {
            if (!updates)
                return {};
            switch (updates->state()) {
                case Updates::Checking:
                    return {
                        { QStringLiteral("text"), tr("Checking…")         },
                        { QStringLiteral("kind"), QStringLiteral("neutral") }
                    };
                case Updates::UpToDate:
                    return {
                        { QStringLiteral("text"), tr("You have the newest version") },
                        { QStringLiteral("kind"), QStringLiteral("ok")              }
                    };
                case Updates::Available:
                    return {
                        { QStringLiteral("text"), tr("%1 is out").arg(updates->latest()) },
                        { QStringLiteral("kind"), QStringLiteral("neutral")              }
                    };
                case Updates::Failed:
                    return {
                        { QStringLiteral("text"), tr("Couldn't check")  },
                        { QStringLiteral("kind"), QStringLiteral("bad") }
                    };
                case Updates::Idle:
                default:
                    return {};
            }
        };
        preference.actions = [updates = hooks.updates] {
            if (updates && (updates->state() == Updates::Checking))
                return QVariantList();
            return QVariantList { action("check", QT_TRANSLATE_NOOP("Preferences", "Check now")) };
        };
        preference.act = [updates = hooks.updates](const QString &) {
            if (updates)
                updates->check();
        };
        return preference;
    }

}

QList<AppPreferences::Section>
sections()
{
    return {
        { QStringLiteral("look"),     QT_TRANSLATE_NOOP("Preferences", "Appearance")           },
        { QStringLiteral("start"),    QT_TRANSLATE_NOOP("Preferences", "Starting and closing") },
        { QStringLiteral("screen"),   QT_TRANSLATE_NOOP("Preferences", "Screen")               },
        { QStringLiteral("keys"),     QT_TRANSLATE_NOOP("Preferences", "Mouse and keyboard")   },
        { QStringLiteral("sound"),    QT_TRANSLATE_NOOP("Preferences", "Sound")                },
        { QStringLiteral("folders"),  QT_TRANSLATE_NOOP("Preferences", "Folders")              },
#ifdef DISCORD
        { QStringLiteral("discord"),  QT_TRANSLATE_NOOP("Preferences", "Discord status")       },
#endif
        { QStringLiteral("advanced"), QT_TRANSLATE_NOOP("Preferences", "Advanced")             },
    };
}

QString
shortcutsSection()
{
    return QStringLiteral("keys");
}

QList<Preference>
preferences(const Hooks &hooks)
{
    QList<Preference> table {
        pick("color_scheme", "look", Preference::Segments, QT_TRANSLATE_NOOP("Preferences", "Theme"), nullptr, &color_scheme,
             "General", 0,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Match the system") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "Light") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "Dark") },
                  }
              ),
        language(),

        pick("vmm_disabled", "start", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "When Beigebox starts"), nullptr,
             &vmm_disabled, "Emulator", 0,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Show the library") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "Start the machine in the folder it starts in") },
                  }
              ),
        toggle("confirm_reset", "start", QT_TRANSLATE_NOOP("Preferences", "Ask before Restart and Turn off now"),
               QT_TRANSLATE_NOOP("Preferences", "Both lose work that isn't saved inside the machine."), &confirm_reset, "Emulator", true),
        toggle("confirm_exit", "start", QT_TRANSLATE_NOOP("Preferences", "Ask before quitting while machines run"), nullptr,
               &confirm_exit, "Emulator", true),
        toggle("do_auto_pause", "start", QT_TRANSLATE_NOOP("Preferences", "Pause machines while Beigebox is in the background"),
               QT_TRANSLATE_NOOP("Preferences", "They resume when you come back."), &do_auto_pause, "Emulator", false),
        toggle("do_auto_dialog_pause", "start", QT_TRANSLATE_NOOP("Preferences", "Pause a machine while a dialog is open over it"),
               nullptr, &do_auto_dialog_pause, "Emulator", false),
        pick("delete_to_trash", "start", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Removing a machine"), nullptr,
             &vmm_delete_to_trash, "Manager", 0,
             {
                  { 1, QT_TRANSLATE_NOOP("Preferences", "Moves its folder to the wastebasket") },
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Deletes its folder at once") },
                  }
              ),

        toggle("window_remember", "screen", QT_TRANSLATE_NOOP("Preferences", "Remember each window's size and place"), nullptr,
               &vmm_window_remember, "Manager", false),

        mouseSpeed(),
#ifdef Q_OS_WINDOWS
        toggle("inhibit_multimedia_keys", "keys", QT_TRANSLATE_NOOP("Preferences", "Keep media keys for this computer"),
               QT_TRANSLATE_NOOP("Preferences", "Play, pause and volume keys aren't passed to the machine."), &inhibit_multimedia_keys,
               "Input", false),
#endif

        soundOutput(),
        soundSystem(),

        machineFolder(hooks),
    };

    if (hooks.romSet)
        table.append(romSetFolder(hooks));
    table.append(pick("open_dir_usr_path", "folders", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Look for disk images in"),
                      QT_TRANSLATE_NOOP("Preferences", "Where \"Insert an image…\" opens."), &open_dir_usr_path, "Emulator", 0,
                      {
                          { 0, QT_TRANSLATE_NOOP("Preferences", "The folder used last") },
                          { 1, QT_TRANSLATE_NOOP("Preferences", "The machine's folder") },
    }));

#ifdef DISCORD
    table.append(discord());
#endif

    table.append(toggle("chd_precache_level", "advanced", QT_TRANSLATE_NOOP("Preferences", "Load compressed disc images into memory"),
                        QT_TRANSLATE_NOOP("Preferences", "CHD files open more slowly, then play without pauses."), &chd_precache_level,
                        "Emulator", false));
    table.append(ffmpeg());
    table.append(toggle("regex_search", "advanced", QT_TRANSLATE_NOOP("Preferences", "Search understands regular expressions"),
                        QT_TRANSLATE_NOOP("Preferences", "In the library's search box."), &vmm_regex_search, "Manager", false));
    if (hooks.updates)
        table.append(updates(hooks));

    return table;
}

QList<Shortcuts::GroupTitle>
shortcutGroups()
{
    return {
        { QStringLiteral("machine"), QT_TRANSLATE_NOOP("Shortcuts", "In a machine's window") },
    };
}

QList<KeyBinding>
keyBindings()
{
    /* What each of the emulator's bindings is called here, in the order
       shown; one the emulator adds later shows under its own name */
    const struct {
        const char *name;
        const char *label;
        bool        featured;
    } shown[] = {
        { "release_mouse",        QT_TRANSLATE_NOOP("Shortcuts", "Free the mouse"),                true  },
        { "fullscreen",           QT_TRANSLATE_NOOP("Shortcuts", "Full screen, on and off"),       true  },
        { "toggle_ui_fullscreen", QT_TRANSLATE_NOOP("Shortcuts", "Show the bar in full screen"),   false },
        { "pause",                QT_TRANSLATE_NOOP("Shortcuts", "Pause and resume"),              true  },
        { "screenshot",           QT_TRANSLATE_NOOP("Shortcuts", "Take a screenshot"),             false },
        { "copy_screenshot",      QT_TRANSLATE_NOOP("Shortcuts", "Copy a screenshot"),             false },
        { "raw_screenshot",       QT_TRANSLATE_NOOP("Shortcuts", "Take a raw screenshot"),         false },
        { "copy_raw_screenshot",  QT_TRANSLATE_NOOP("Shortcuts", "Copy a raw screenshot"),         false },
        { "send_ctrl_alt_del",    QT_TRANSLATE_NOOP("Shortcuts", "Send Ctrl+Alt+Del"),             false },
        { "send_ctrl_alt_esc",    QT_TRANSLATE_NOOP("Shortcuts", "Send Ctrl+Alt+Esc"),             false },
        { "hard_reset",           QT_TRANSLATE_NOOP("Shortcuts", "Restart the machine"),           false },
        { "mute",                 QT_TRANSLATE_NOOP("Shortcuts", "Mute"),                          false },
        { "fast_forward",         QT_TRANSLATE_NOOP("Shortcuts", "Fast forward"),                  false },
        { "force_interpretation", QT_TRANSLATE_NOOP("Shortcuts", "Force the slow CPU mode"),       false },
        { "nmi",                  QT_TRANSLATE_NOOP("Shortcuts", "Send a non-maskable interrupt"), false },
        { "toggle_osd",           QT_TRANSLATE_NOOP("Shortcuts", "Show the on-screen display"),    false },
        { "exit",                 QT_TRANSLATE_NOOP("Shortcuts", "Quit the machine"),              false },
    };

    QList<int> order;
    for (const auto &entry : shown)
        for (int at = 0; at < NUM_ACCELS; at++)
            if (!std::strcmp(def_acc_keys[at].name, entry.name))
                order.append(at);
    for (int at = 0; at < NUM_ACCELS; at++)
        if (!order.contains(at))
            order.append(at);

    QList<KeyBinding> table;
    for (const int at : order) {
        KeyBinding binding;
        binding.name            = QString::fromUtf8(def_acc_keys[at].name);
        binding.label           = def_acc_keys[at].desc;
        binding.group           = QStringLiteral("machine");
        binding.defaultSequence = QString::fromUtf8(def_acc_keys[at].seq);
        for (const auto &entry : shown)
            if (binding.name == QLatin1String(entry.name)) {
                binding.label    = entry.label;
                binding.featured = entry.featured;
            }
        binding.read  = [at] { return QString::fromUtf8(acc_keys[at].seq); };
        binding.write = [at](const QString &sequence) {
            std::snprintf(acc_keys[at].seq, sizeof(acc_keys[at].seq), "%s", sequence.toUtf8().constData());
            config_save_global_setting("Keybinds", def_acc_keys[at].name);
        };
        table.append(binding);
    }
    return table;
}

}
