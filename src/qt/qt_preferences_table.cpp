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
#include "qt_quick_systemwords.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/plat.h>
#include <86box/renderdefs.h>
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

    /* An action the user confirms first: the question's title and line, and
       the button that does it */
    QVariantMap
    askedAction(const char *id, const char *text, const char *title, const char *line, const char *button)
    {
        QVariantMap asked = action(id, text);
        asked.insert(QStringLiteral("ask"), QVariantMap {
                                                { QStringLiteral("title"),  QString::fromUtf8(title)  },
                                                { QStringLiteral("text"),   QString::fromUtf8(line)   },
                                                { QStringLiteral("button"), QString::fromUtf8(button) },
        });
        return asked;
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

    /* A setting kept in a string of the emulator's */
    Preference
    text(const char *name, const char *section, Preference::Kind kind, const char *label, const char *detail, char *variable,
         size_t size, const char *head, const char *defaultValue)
    {
        Preference preference;
        preference.key          = QLatin1String(name);
        preference.section      = QLatin1String(section);
        preference.kind         = kind;
        preference.label        = label;
        preference.detail       = detail;
        preference.defaultValue = QString::fromUtf8(defaultValue);
        preference.read         = [variable] { return QString::fromUtf8(variable); };
        preference.write        = [variable, size, head, key = preference.key](const QVariant &value) {
            std::snprintf(variable, size, "%s", value.toString().toUtf8().constData());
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

    /* Every machine's sound, in percent, on a slider of fractions */
    Preference
    volume()
    {
        Preference preference;
        preference.key          = QStringLiteral("volume");
        preference.section      = QStringLiteral("sound");
        preference.kind         = Preference::Slider;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Volume");
        preference.defaultValue = 1.0;
        preference.range        = {
            { QStringLiteral("from"),    0.0  },
            { QStringLiteral("to"),      1.0  },
            { QStringLiteral("step"),    0.05 },
            { QStringLiteral("percent"), true },
        };
        preference.read  = [] { return sound_volume / 100.0; };
        preference.write = [](const QVariant &value) {
            sound_volume = qRound(std::clamp(value.toDouble(), 0.0, 1.0) * 100.0);
            save("Sound", QStringLiteral("volume"));
        };
        return preference;
    }

    Preference
    midiMusic(const Hooks &hooks)
    {
        Preference preference = text("midi_device", "sound", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "MIDI music"),
                                     QT_TRANSLATE_NOOP("Preferences", "For games with General MIDI or MT-32 music. A machine can choose its own in Hardware."),
                                     default_midi_out_device, sizeof(default_midi_out_device), "Sound", "none");
        preference.choices    = [devices = hooks.midiDevices] {
            QVariantList list { choice(QStringLiteral("none"), tr("Off")) };
            if (devices)
                for (const QVariant &device : devices())
                    if (device.toMap().value(QStringLiteral("value")) != QLatin1String("none"))
                        list.append(device);
            return list;
        };
        return preference;
    }

    /* How the picture reaches the screen; Vulkan only where a GPU has it */
    Preference
    drawingMethod(const Hooks &hooks)
    {
        Preference preference = text("vid_renderer", "advanced", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Drawing method"),
                                     QT_TRANSLATE_NOOP("Preferences", "How the picture reaches this computer's screen. Automatic picks the fastest that works."),
                                     default_vid_renderer, sizeof(default_vid_renderer), "Screen", "");
        preference.choices    = [gpus = hooks.graphicsProcessors] {
            QVariantList list {
                choice(QString(), tr("Automatic")),
                choice(QStringLiteral(RENDERER_NAME_QT_SOFTWARE), tr("Software")),
                choice(QStringLiteral(RENDERER_NAME_QT_OPENGL3), tr("OpenGL")),
            };
            if (gpus && !gpus().isEmpty())
                list.append(choice(QStringLiteral(RENDERER_NAME_QT_VULKAN), tr("Vulkan")));
#ifdef USE_VNC
            list.append(choice(QStringLiteral(RENDERER_NAME_VNC), tr("Remote, to a VNC viewer")));
#endif
            return list;
        };
        return preference;
    }

    Preference
    graphicsProcessor(const Hooks &hooks)
    {
        Preference preference = stored("video_vk_device", "advanced", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Graphics processor"),
                                       QT_TRANSLATE_NOOP("Preferences", "Which of this computer's GPUs draws, with Vulkan."),
                                       &default_video_vk_device, "Screen", -1);
        preference.choices    = [gpus = hooks.graphicsProcessors] {
            QVariantList      list { choice(-1, tr("Automatic")) };
            const QStringList names = gpus ? gpus() : QStringList();
            for (int i = 0; i < names.size(); i++)
                list.append(choice(i, names.at(i)));
            return list;
        };
        return preference;
    }

    Preference
    shaderPreset()
    {
        Preference preference  = text("shader_preset", "screen", Preference::File, QT_TRANSLATE_NOOP("Preferences", "Screen effects"),
                                      QT_TRANSLATE_NOOP("Preferences", "A shader preset for every machine that has none of its own."),
                                      default_shader_preset, sizeof(default_shader_preset), "Screen", "");
        preference.placeholder = QT_TRANSLATE_NOOP("Preferences", "None");
        return preference;
    }

    /* A number typed after a choice, kept in an int of the emulator's and
       saved as name in the global configuration's section head */
    PreferenceField
    number(const char *label, const char *unit, int from, int to, int *variable, const char *head, const char *name,
           const std::function<int()> &read = {})
    {
        PreferenceField field;
        field.name  = label;
        field.unit  = unit;
        field.from  = from;
        field.to    = to;
        field.read  = read ? read : [variable] { return *variable; };
        field.write = [variable, head, name](int value) {
            *variable = value;
            save(head, QLatin1String(name));
        };
        return field;
    }

    /* The machine's own refresh, or a steady rate */
    Preference
    frameTiming()
    {
        /* The rate is the choice's number: -1 follows the machine, a
           steady rate is 0 here and the rate typed after it */
        Preference preference = stored("video_framerate", "advanced", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Frame timing"),
                                       QT_TRANSLATE_NOOP("Preferences", "Or a steady rate you set."), &default_video_framerate, "Screen",
                                       -1);
        preference.read       = [] { return (default_video_framerate > 0) ? 0 : -1; };
        preference.write      = [](const QVariant &value) {
            default_video_framerate = (value.toInt() < 0) ? -1 : 60;
            save("Screen", QStringLiteral("video_framerate"));
        };
        preference.choices    = [] { return QVariantList { choice(-1, tr("Follow the machine's refresh")), choice(0, tr("A steady rate")) }; };
        preference.fields     = { number(QT_TRANSLATE_NOOP("Preferences", "Frames per second"), QT_TRANSLATE_NOOP("Preferences", "fps"), 15,
                                         240, &default_video_framerate, "Screen", "video_framerate",
                                         [] { return (default_video_framerate > 0) ? default_video_framerate : 60; }) };
        preference.fieldsWhen = 0;
        return preference;
    }

    /* The size of a machine's screen in a window: fitting it, in steps, or
       an exact size typed after the choice */
    Preference
    windowSize()
    {
        const QList<QPair<int, const char *>> sizes {
            { -1, QT_TRANSLATE_NOOP("Preferences", "Fit the window") },
            { 0,  QT_TRANSLATE_NOOP("Preferences", "0.5×")          },
            { 1,  QT_TRANSLATE_NOOP("Preferences", "1×")            },
            { 2,  QT_TRANSLATE_NOOP("Preferences", "1.5×")          },
            { 3,  QT_TRANSLATE_NOOP("Preferences", "2×")            },
            { 4,  QT_TRANSLATE_NOOP("Preferences", "3×")            },
            { 5,  QT_TRANSLATE_NOOP("Preferences", "4×")            },
            { 6,  QT_TRANSLATE_NOOP("Preferences", "5×")            },
            { 7,  QT_TRANSLATE_NOOP("Preferences", "6×")            },
            { 8,  QT_TRANSLATE_NOOP("Preferences", "7×")            },
            { 9,  QT_TRANSLATE_NOOP("Preferences", "8×")            },
            { -2, QT_TRANSLATE_NOOP("Preferences", "An exact size")  },
        };
        Preference      preference = pick("scale", "screen", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Size in a window"),
                                          QT_TRANSLATE_NOOP("Preferences", "Fit follows the window. Whole steps keep every pixel the same size."),
                                          &default_scale, "Screen", 1, sizes);
        const char     *unit       = QT_TRANSLATE_NOOP("Preferences", "px");
        PreferenceField width      = number(QT_TRANSLATE_NOOP("Preferences", "Width"), unit, 120, 2048, &default_fixed_size_x, "Screen", "window_fixed_res");
        PreferenceField height     = number(QT_TRANSLATE_NOOP("Preferences", "Height"), unit, 120, 2048, &default_fixed_size_y, "Screen", "window_fixed_res");
        height.before              = "×";
        preference.fields          = { width, height };
        preference.fieldsWhen      = -2;
        preference.hideFields      = true;
        return preference;
    }

    /* The image lists of each drive's menu, cleared for every machine while
       none runs */
    Preference
    recentImages(const Hooks &hooks)
    {
        Preference preference;
        preference.key          = QStringLiteral("recent_images");
        preference.section      = QStringLiteral("folders");
        preference.kind         = Preference::None;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Used-lately lists");
        preference.detail       = QT_TRANSLATE_NOOP("Preferences", "The images each drive's menu remembers, for every machine.");
        preference.disabledNote = QT_TRANSLATE_NOOP("Preferences", "Turn off every machine to clear them.");
        preference.enabled      = [running = hooks.machinesRunning] { return !running || !running(); };
        preference.actions      = [] {
            return QVariantList { askedAction("clear", QT_TRANSLATE_NOOP("Preferences", "Clear…"),
                                                   QT_TRANSLATE_NOOP("Preferences", "Clear the used-lately lists?"),
                                                   QT_TRANSLATE_NOOP("Preferences", "Every machine's drive menus forget the images they remember. The images stay where they are."),
                                                   QT_TRANSLATE_NOOP("Preferences", "Clear")) };
        };
        auto cleared      = std::make_shared<bool>(false);
        preference.status = [cleared]() -> QVariantMap {
            if (!*cleared)
                return {};
            return {
                { QStringLiteral("text"), tr("Cleared")        },
                { QStringLiteral("kind"), QStringLiteral("ok") }
            };
        };
        preference.act = [cleared](const QString &, const QUrl &) {
            clearRecentImages(QString::fromUtf8(vmm_path[0] ? vmm_path : vmm_path_cfg));
            *cleared = true;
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

    /* Where a removed machine's folder goes, the trash called what the
       system calls it */
    Preference
    removingAMachine()
    {
        Preference preference = stored("delete_to_trash", "start", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Removing a machine"),
                                       nullptr, &vmm_delete_to_trash, "Manager", 0);
        preference.choices    = [] {
            return QVariantList {
                choice(1, tr("Moves its folder to the %1").arg(SystemWords::trash())),
                choice(0, tr("Deletes its folder at once")),
            };
        };
        return preference;
    }

    /* The machine folder: the one given on the command line while it is in
       use, else the one the preferences keep */
    QString
    machineFolderPath()
    {
        return QDir::cleanPath(QString::fromUtf8(vmm_path[0] ? vmm_path : vmm_path_cfg));
    }

    /* The folder Beigebox keeps machines in when none is picked */
    QString
    defaultMachineFolder()
    {
        char path[sizeof(vmm_path_cfg)];
        plat_get_vmm_dir(path, sizeof(path));
        return QDir::cleanPath(QString::fromUtf8(path));
    }

    /* Keeps a new machine folder and uses it at once */
    void
    useMachineFolder(const QString &folder, const std::function<void()> &changed)
    {
        const QByteArray path = QDir::cleanPath(QDir::fromNativeSeparators(folder)).toUtf8();
        std::snprintf(vmm_path_cfg, sizeof(vmm_path_cfg), "%s", path.constData());
        save("Emulator", QStringLiteral("vmm_path"));
        std::snprintf(vmm_path, sizeof(vmm_path), "%s", path.constData());
        if (changed)
            changed();
    }

    Preference
    machineFolder(const Hooks &hooks)
    {
        Preference preference;
        preference.key          = QStringLiteral("vmm_path");
        preference.section      = QStringLiteral("folders");
        preference.kind         = Preference::Folder;
        preference.label        = QT_TRANSLATE_NOOP("Preferences", "Machines");
        preference.disabledNote = QT_TRANSLATE_NOOP("Preferences", "Turn off every machine to change it.");
        preference.read         = [] { return QDir::toNativeSeparators(machineFolderPath()); };
        preference.enabled      = [running = hooks.machinesRunning] { return !running || !running(); };
        preference.write        = [changed = hooks.machineFolderChanged](const QVariant &value) { useMachineFolder(value.toString(), changed); };
        /* Open, while there is a way to, and Default, while another folder
           is used */
        preference.actions = [canOpen = bool(hooks.openFolder)] {
            QVariantList list;
            if (canOpen)
                list.append(action("open", QT_TRANSLATE_NOOP("Preferences", "Open"), "quiet"));
            if (machineFolderPath() != defaultMachineFolder())
                list.append(action("default", QT_TRANSLATE_NOOP("Preferences", "Default"), "quiet"));
            return list;
        };
        preference.act = [open = hooks.openFolder, changed = hooks.machineFolderChanged, enabled = preference.enabled](const QString &id, const QUrl &) {
            if ((id == QLatin1String("open")) && open)
                open(machineFolderPath());
            else if ((id == QLatin1String("default")) && enabled())
                useMachineFolder(defaultMachineFolder(), changed);
        };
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
            QVariantMap change = action("folder", QT_TRANSLATE_NOOP("Preferences", "Change…"));
            change.insert(QStringLiteral("pick"), QStringLiteral("folder"));
            list.append(change);
            return list;
        };
        preference.act = [romSet = hooks.romSet](const QString &id, const QUrl &picked) {
            if (!romSet)
                return;
            if (id == QLatin1String("get"))
                romSet->get();
            else
                romSet->useFolder(picked);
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
        preference.placeholder  = QT_TRANSLATE_NOOP("Preferences", "Found by itself");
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
        preference.act = [updates = hooks.updates](const QString &, const QUrl &) {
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
        /* For windows opened afterwards: an open window keeps its frame */
        pick("window_frame", "look", Preference::Segments, QT_TRANSLATE_NOOP("Preferences", "Window frame"),
             QT_TRANSLATE_NOOP("Preferences", "Who draws the title bar of Beigebox windows."), &window_frame, "General", 0,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Automatic") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "System") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "Merged") },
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
        pick("window_close", "start", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "When a running machine's window closes"),
             QT_TRANSLATE_NOOP("Preferences", "A machine can also keep its own answer."), &window_close_action, "Emulator", 0,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Ask each time") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "Keep it running") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "Pause it") },
                  { 3, QT_TRANSLATE_NOOP("Preferences", "Turn it off") },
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
        removingAMachine(),

        windowSize(),
        pick("video_filter_method", "screen", Preference::Segments, QT_TRANSLATE_NOOP("Preferences", "Pixels"), nullptr,
             &default_video_filter_method, "Screen", 1,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Sharp") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "Smooth") },
                  }
              ),
        pick("shape", "screen", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Shape"), nullptr, &default_screen_shape, "Screen", 2,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "4:3, like a tube monitor") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "The machine's own monitor shape") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "Exactly as the machine draws it") },
                  }
              ),
        pick("video_fullscreen_scale", "screen", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "In full screen"), nullptr,
             &default_video_fullscreen_scale, "Screen", 1,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "Stretch to fill") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "4:3") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "Fill the height, keep the shape") },
                  { 3, QT_TRANSLATE_NOOP("Preferences", "Whole steps only") },
                  { 4, QT_TRANSLATE_NOOP("Preferences", "4:3 in whole steps") },
                  { 7, QT_TRANSLATE_NOOP("Preferences", "4:3 in whole steps, counting height only") },
                  { 5, QT_TRANSLATE_NOOP("Preferences", "Actual size, centred") },
                  { 6, QT_TRANSLATE_NOOP("Preferences", "4:3, centred") },
                  }
              ),
        toggle("video_fullscreen_scale_maximized", "screen",
               QT_TRANSLATE_NOOP("Preferences", "Use the full-screen choice in a maximised window"), nullptr,
               &default_video_fullscreen_scale_maximized, "Screen", false),
        toggle("dpi_scale", "screen", QT_TRANSLATE_NOOP("Preferences", "Scale for sharp displays"),
               QT_TRANSLATE_NOOP("Preferences", "Keeps the picture the same real size on high-density (HiDPI) displays."), &default_dpi_scale,
               "Screen", true),
        toggle("window_remember", "screen", QT_TRANSLATE_NOOP("Preferences", "Remember each window's size and place"), nullptr,
               &vmm_window_remember, "Manager", false),
        shaderPreset(),
        toggle("update_icons", "screen", QT_TRANSLATE_NOOP("Preferences", "Drive lights follow activity"),
               QT_TRANSLATE_NOOP("Preferences", "Off keeps the device strip still."), &default_update_icons, "Screen", true),
        toggle("usb_activity", "screen", QT_TRANSLATE_NOOP("Preferences", "Show USB activity"), nullptr, &show_usb_activity, "Screen",
               true),

        pick("mouse_capture", "keys", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Capture the mouse"), nullptr, &mouse_capture_mode,
             "Input", 0,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "When I click the screen") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "When the machine starts") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "Never") },
                  }
              ),
        pick("system_keys", "keys", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "System keys such as Alt+Tab"),
             QT_TRANSLATE_NOOP("Preferences", "Who gets them while a machine has the keyboard."), &system_keys, "Input", 0,
             {
                  { 0, QT_TRANSLATE_NOOP("Preferences", "The machine, in full screen only") },
                  { 1, QT_TRANSLATE_NOOP("Preferences", "The machine, always") },
                  { 2, QT_TRANSLATE_NOOP("Preferences", "This computer") },
                  }
              ),
        mouseSpeed(),
#ifdef Q_OS_WINDOWS
        toggle("inhibit_multimedia_keys", "keys", QT_TRANSLATE_NOOP("Preferences", "This computer ignores media keys"),
               QT_TRANSLATE_NOOP("Preferences", "While a machine has the keyboard. The machine gets play, pause and volume keys either way."),
               &inhibit_multimedia_keys,
               "Input", false),
#endif

        soundOutput(),
        soundSystem(),
        volume(),
        midiMusic(hooks),

        machineFolder(hooks),
    };

    if (hooks.romSet)
        table.append(romSetFolder(hooks));
    table.append(pick("open_dir_usr_path", "folders", Preference::Choice, QT_TRANSLATE_NOOP("Preferences", "Look for disk images in"),
                      QT_TRANSLATE_NOOP("Preferences", "Where \"Insert an image…\" opens."), &open_dir_usr_path, "Emulator", 0,
                      {
                          { 0, QT_TRANSLATE_NOOP("Preferences", "The folder used last")                 },
                          { 1, QT_TRANSLATE_NOOP("Preferences", "The machine's folder")                 },
                          { 2, QT_TRANSLATE_NOOP("Preferences", "The folder Beigebox was started from") },
    }));
    table.append(recentImages(hooks));

#ifdef DISCORD
    table.append(discord());
#endif

    table.append(drawingMethod(hooks));
    table.append(graphicsProcessor(hooks));
    table.append(frameTiming());
    /* MachineGraphics::canSkipVSync says which drawing methods can go without */
    table.append(toggle("video_vsync", "advanced", QT_TRANSLATE_NOOP("Preferences", "Wait for this display's refresh"),
#ifdef Q_OS_MACOS
                        QT_TRANSLATE_NOOP("Preferences", "VSync. Stops tearing and can add a little delay. Automatic and Vulkan always wait on a Mac."),
#else
                        QT_TRANSLATE_NOOP("Preferences", "VSync. Stops tearing and can add a little delay."),
#endif
                        &default_video_vsync, "Screen", false));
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

int
clearRecentImages(const QString &folder)
{
    static const QRegularExpression remembered(QStringLiteral("^\\s*\\w+_image_history_\\d+\\s*="));

    int          changed = 0;
    QDirIterator configs(folder, { QStringLiteral(CONFIG_FILE) }, QDir::Files, QDirIterator::Subdirectories);
    while (configs.hasNext()) {
        QFile in(configs.next());
        if (!in.open(QIODevice::ReadOnly))
            continue;
        const QList<QByteArray> lines = in.readAll().split('\n');
        in.close();

        QList<QByteArray> kept;
        for (const QByteArray &line : lines)
            if (!remembered.match(QString::fromUtf8(line)).hasMatch())
                kept.append(line);
        if (kept.size() == lines.size())
            continue;

        QSaveFile out(in.fileName());
        if (out.open(QIODevice::WriteOnly) && (out.write(kept.join('\n')) >= 0) && out.commit())
            changed++;
    }
    return changed;
}

QList<Shortcuts::GroupTitle>
shortcutGroups()
{
    /* What each place keeps and why, as sheet N says it */
    return {
        { QStringLiteral("machine"), QT_TRANSLATE_NOOP("Shortcuts", "In a machine's window"),
         QT_TRANSLATE_NOOP("Shortcuts",
         "A new shortcut here uses Ctrl+Alt or none, so the program in the machine keeps its Ctrl keys. Five plain Ctrl keys "
         "stay on purpose: Ctrl End and Ctrl F11 are kept from 86Box, Ctrl Shift F11 and Ctrl F12 sit beside them, and "
         "Ctrl Shift V needs Shift as well. Each can be changed or cleared here. Mute has no key: Ctrl M is Enter to DOS "
         "programs and a WordStar key, and the sound button is one click away in the strip.\n"
         "Ctrl Alt M moves the keyboard to the window's bar in every state: in a window, in full screen, and with the bar "
         "hidden, which it shows first. From the bar Tab reaches the device strip, and Esc gives the keyboard back to the "
         "machine.") },
        { QStringLiteral("library"), QT_TRANSLATE_NOOP("Shortcuts", "In the Library"),
         QT_TRANSLATE_NOOP("Shortcuts",
         "In a machine's window Ctrl K, Ctrl E and Ctrl PgDn go to the program running there: WordStar and others use "
         "them. The command palette, Hardware and Next disk stay one click away in the window's bar and strip. Preferences "
         "opens with Ctrl , on Windows, Linux and macOS (⌘, there) while the Library is in front; that key is fixed and "
         "has no row here. Alt or F10 opens the Library's menus in its bar, the arrow keys move through them and Esc "
         "closes them, as on Windows and Linux; on macOS the menus are the system's. Those keys are fixed too.") },
    };
}

QList<KeyBinding>
keyBindings()
{
    /* What each of the emulator's bindings is called here, in the order
       shown; one the emulator adds later shows under its own name. The
       emulator's table says where each works, which is its group. */
    const struct {
        const char *name;
        const char *label;
        bool        featured;
    } shown[] = {
        { "release_mouse",        QT_TRANSLATE_NOOP("Shortcuts", "Free the mouse"),                true  },
        { "fullscreen",           QT_TRANSLATE_NOOP("Shortcuts", "Full screen, on and off"),       true  },
        { "toggle_ui_fullscreen", QT_TRANSLATE_NOOP("Shortcuts", "Move the keyboard to the bar"),  false },
        { "pause",                QT_TRANSLATE_NOOP("Shortcuts", "Pause and resume"),              true  },
        { "screenshot",           QT_TRANSLATE_NOOP("Shortcuts", "Take a screenshot"),             false },
        { "copy_screenshot",      QT_TRANSLATE_NOOP("Shortcuts", "Copy a screenshot"),             false },
        { "raw_screenshot",       QT_TRANSLATE_NOOP("Shortcuts", "Take a raw screenshot"),         false },
        { "copy_raw_screenshot",  QT_TRANSLATE_NOOP("Shortcuts", "Copy a raw screenshot"),         false },
        { "send_ctrl_alt_del",    QT_TRANSLATE_NOOP("Shortcuts", "Send Ctrl+Alt+Del"),             false },
        { "send_ctrl_alt_esc",    QT_TRANSLATE_NOOP("Shortcuts", "Send Ctrl+Alt+Esc"),             false },
        { "paste_as_typing",      QT_TRANSLATE_NOOP("Shortcuts", "Paste as typing"),               false },
        { "hard_reset",           QT_TRANSLATE_NOOP("Shortcuts", "Restart the machine"),           false },
        { "exit",                 QT_TRANSLATE_NOOP("Shortcuts", "Quit the machine"),              false },
        { "mute",                 QT_TRANSLATE_NOOP("Shortcuts", "Mute"),                          false },
        { "fast_forward",         QT_TRANSLATE_NOOP("Shortcuts", "Fast forward"),                  false },
        { "force_interpretation", QT_TRANSLATE_NOOP("Shortcuts", "Force the slow CPU mode"),       false },
        { "nmi",                  QT_TRANSLATE_NOOP("Shortcuts", "Send a non-maskable interrupt"), false },
        { "command_palette",      QT_TRANSLATE_NOOP("Shortcuts", "Command palette"),               false },
        { "change_hardware",      QT_TRANSLATE_NOOP("Shortcuts", "Change hardware"),               false },
        { "next_disk",            QT_TRANSLATE_NOOP("Shortcuts", "Next disk"),                     false },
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
        binding.group           = (def_acc_keys[at].where == ACCEL_LIBRARY) ? QStringLiteral("library") : QStringLiteral("machine");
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
    /* A machine's window's first, so one the emulator adds later joins them */
    std::stable_sort(table.begin(), table.end(), [](const KeyBinding &a, const KeyBinding &b) {
        return a.group == QLatin1String("machine") && b.group != QLatin1String("machine");
    });
    return table;
}

}
