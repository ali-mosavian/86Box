/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Display, Sound and Network sections of the Hardware page:
 *          graphics cards, monitor and video capture; sound cards, MIDI
 *          and recording; network cards and their connections.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_table.hpp"
#include "qt_hardware_fieldform.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QImageReader>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/machine.h>
#include <86box/timer.h>
#include <86box/thread.h>
#include <86box/runctl.h>
#include <86box/sound.h>
#include <86box/midi.h>
#include <86box/snd_mpu401.h>
#include <86box/snd_opl.h>
#include <86box/fm_radio.h>
#include <86box/network.h>
#include <86box/vid_8514a_device.h>
#include <86box/vid_xga_device.h>
#include <86box/vid_ps55da2.h>
#include <86box/vid_ddc.h>
#include <86box/vid_capture.h>
#include <86box/vid_video_input.h>
#include <86box/tv_station.h>
/* Last: video.h names fields of the current monitor as macros */
#include <86box/video.h>
#include <86box/vid_ega.h>
}

namespace hardware {

namespace {

    using parts::Apply;
    using parts::Choice;
    using parts::Choices;
    using parts::Draft;
    using parts::Part;

    QString
    tr(const char *text, int n = -1)
    {
        return QCoreApplication::translate("Hardware", text, nullptr, n);
    }

    /* The emulator's own names, as the old dialogs translated them */
    QString
    trName(const char *text)
    {
        return QCoreApplication::translate("", text);
    }

    /* ---- Shared ---- */

    int
    machineOf(const Draft &draft)
    {
        const int m = number(draft, QStringLiteral("machine"));
        return ((m >= 0) && (m < machine_count())) ? m : machine;
    }

    bool
    hasBus(const Draft &draft, uintptr_t bus)
    {
        return machine_has_bus(machineOf(draft), bus) > 0;
    }

    bool
    hasFlag(const Draft &draft, uintptr_t flag)
    {
        return machine_has_flags(machineOf(draft), flag) > 0;
    }

    /* *_available looks for ROM files: once per entry is enough */
    std::function<bool(int)>
    remembered(int (*available)(int))
    {
        auto known = std::make_shared<QHash<int, bool>>();
        return [known, available](int i) {
            const auto it = known->constFind(i);
            if (it != known->constEnd())
                return it.value();
            const bool yes = available(i) != 0;
            known->insert(i, yes);
            return yes;
        };
    }

    /* The engine's own fitting, for parts with a rule of their own before
       it: the wish if it fits, else the default if that fits, else the
       first that fits */
    QVariant
    pick(const Choices &choices, const QVariant &wish, const QVariant &byDefault)
    {
        const Choice *first       = nullptr;
        bool          defaultFits = false;
        for (const Choice &choice : choices) {
            if (!choice.fits)
                continue;
            if (choice.value == wish)
                return choice.value;
            if (!first)
                first = &choice;
            if (choice.value == byDefault)
                defaultFits = true;
        }
        if (defaultFits)
            return byDefault;
        return first ? first->value : byDefault;
    }

    template <size_t N>
    void
    copyText(char (&to)[N], const QString &text)
    {
        const QByteArray bytes = text.toUtf8();
        strncpy(to, bytes.constData(), N - 1);
        to[N - 1] = '\0';
    }

    /* A setting the old dialog changed without a reset. While the machine
       runs it changes with the CPU parked and what follows from it is done
       at once, as the old dialog did; while it is off the value is all. */
    void
    liveChange(Host &host, const std::function<void()> &change, const std::function<void()> &effect = {})
    {
        if (!host.running()) {
            change();
            return;
        }
        runctl_pause_wait(RUN_PAUSE_SYNC);
        change();
        if (effect)
            effect();
        runctl_resume(RUN_PAUSE_SYNC);
    }

    QVariantMap
    button(const QString &key, const QString &text)
    {
        return {
            { QStringLiteral("key"),  key  },
            { QStringLiteral("text"), text }
        };
    }

    QVariantMap
    actionsOf(const QString &key, const QString &text)
    {
        return {
            { QStringLiteral("actions"), QVariantList { button(key, text) } }
        };
    }

    QVariantList
    choiceMaps(const Choices &choices)
    {
        QVariantList maps;
        for (const Choice &choice : choices)
            maps.append(choice.map());
        return maps;
    }

    /* A column of a list field */
    QVariantMap
    column(const QString &key, const QString &label, const QString &kind, int width, const QVariant &byDefault = {})
    {
        QVariantMap map {
            { QStringLiteral("key"),   key   },
            { QStringLiteral("label"), label },
            { QStringLiteral("kind"),  kind  },
            { QStringLiteral("width"), width }
        };
        if (byDefault.isValid())
            map.insert(QStringLiteral("byDefault"), byDefault);
        return map;
    }

    QVariantMap
    note(const QString &key, const QString &text)
    {
        return {
            { QStringLiteral("key"),   key                    },
            { QStringLiteral("kind"),  QStringLiteral("note") },
            { QStringLiteral("label"), text                   }
        };
    }

    QVariantMap
    listField(const QString &key, const QVariantList &rows, const QVariantList &columns, const QString &addText, const QString &empty)
    {
        return {
            { QStringLiteral("key"),     key                    },
            { QStringLiteral("kind"),    QStringLiteral("list") },
            { QStringLiteral("value"),   rows                   },
            { QStringLiteral("columns"), columns                },
            { QStringLiteral("addText"), addText                },
            { QStringLiteral("empty"),   empty                  }
        };
    }

    QVariantMap
    fitNote()
    {
        return {
            { QStringLiteral("fitNote"), tr("Only cards that fit this board's slots.") }
        };
    }

    /* Help under a card: the bus it sits on */
    QString
    busHelp(const device_t *device)
    {
        const QString bus = busName(device);
        return bus.isEmpty() ? QString() : tr("%1 card.").arg(bus);
    }

    /* Help under a card slot, whose entry 1 is the board's own */
    QString
    slotHelp(const device_t *device, int value)
    {
        if (value == 1)
            return tr("Built into the board.");
        return (value > 1) ? busHelp(device) : QString();
    }

    /* " (the machine's own device)" after the Internal entry */
    void
    nameInternal(Choices &choices, const device_t *own)
    {
        if (!own)
            return;
        for (Choice &choice : choices) {
            if (choice.value.toInt() == 1)
                choice.text += QStringLiteral(" (%1)").arg(deviceName(own));
        }
    }

    /* Numbered slots of which those set show, and one more while it is
       being filled: sound cards, network cards. countKey holds how many
       slots show; Add raises it and removing the last one lowers it. */
    struct Slots {
        QString countKey;
        QString pattern; /* the key of slot %1's card */
        int     max = 1;

        QString key(int i) const { return pattern.arg(i); }

        int
        highest(const Draft &draft, int below) const
        {
            int top = -1;
            for (int i = 0; i < std::min(below, max); i++) {
                if (number(draft, key(i)) > 0)
                    top = i;
            }
            return top;
        }

        int
        least(const Draft &draft) const
        {
            return std::max(1, highest(draft, max) + 1);
        }

        int
        count(const Draft &draft) const
        {
            return std::clamp(number(draft, countKey), least(draft), max);
        }

        bool
        shown(const Draft &draft, int i) const
        {
            const int n = count(draft);
            return (i < n) && ((i == 0) || (number(draft, key(i)) > 0) || (i == n - 1));
        }

        Form *
        remove(Host &host, int i) const
        {
            const int last = count(host.draft()) - 1;
            host.set(key(i), 0);
            if (i == last)
                host.set(countKey, std::max(1, highest(host.draft(), i) + 1));
            return nullptr;
        }
    };

    /* The Add button under the slots */
    void
    addSlotButton(Table &table, Host &host, const Slots &cards, const QString &section, const QString &text, int stored)
    {
        Part add(cards.countKey, section, QStringLiteral("button"), text);
        add.byDefault = std::clamp(stored, 1, cards.max);
        add.fit       = [cards](const Draft &draft, const QVariant &wish) -> QVariant {
            return std::clamp(wish.toInt(), cards.least(draft), cards.max);
        };
        add.help = [](const Draft &) { return tr("Up to four."); };
        /* Greyed out when full, but still editable: removing the last slot
           lowers the count */
        add.extras = [cards, text](const Draft &draft) {
            return QVariantMap {
                { QStringLiteral("text"),    text                           },
                { QStringLiteral("enabled"), cards.count(draft) < cards.max }
            };
        };
        table.parts.add(add);
        table.actions.insert(add.key, [&host, cards](const QString &) -> Form * {
            host.set(cards.countKey, cards.count(host.draft()) + 1);
            return nullptr;
        });
    }

    /* ---- Display ---- */

    DeviceList
    videoCards()
    {
        return { [](int c) { return video_get_internal_name(c); }, [](int c) { return video_card_getdevice(c); } };
    }

    const device_t *
    machineVideo(int m)
    {
        const device_t *own = machine_get_vid_device(m);
        return (own && device_available(own)) ? own : nullptr;
    }

    int
    primaryCard(const Draft &draft)
    {
        return std::max(0, number(draft, QStringLiteral("video.0")));
    }

    int
    primaryFlags(const Draft &draft)
    {
        return video_get_primary_flags(machineOf(draft), primaryCard(draft));
    }

    bool
    voodooName(const QString &name)
    {
        static const QRegularExpression voodoo(QStringLiteral("3dfx|voodoo|banshee|raven"), QRegularExpression::CaseInsensitiveOption);
        return name.contains(voodoo);
    }

    /* The graphics card is a Voodoo of its own, by its name as the old
       list showed it */
    bool
    primaryIsVoodoo(const Draft &draft)
    {
        const int c    = primaryCard(draft);
        QString   name = deviceName(video_card_getdevice(c), video_get_internal_name(c));
        if (c == VID_INTERNAL) {
            if (const device_t *own = machineVideo(machineOf(draft)))
                name += QStringLiteral(" (%1)").arg(deviceName(own));
        }
        return voodooName(name);
    }

    bool
    supports8514(const Draft &draft)
    {
        return (hasBus(draft, MACHINE_BUS_ISA16) || hasBus(draft, MACHINE_BUS_MCA)) && (primaryFlags(draft) != VIDEO_FLAG_TYPE_8514);
    }

    bool
    supportsXga(const Draft &draft)
    {
        return hasBus(draft, MACHINE_BUS_MCA) && device_available(&xga_device) && (primaryFlags(draft) != VIDEO_FLAG_TYPE_XGA);
    }

    bool
    supportsDa2(const Draft &draft)
    {
        return hasBus(draft, MACHINE_BUS_MCA) && device_available(&ps55da2_device) && (primaryFlags(draft) != VIDEO_FLAG_TYPE_DA2);
    }

    /* What the old dialog did after a monitor setting changed */
    void
    redrawMonitors()
    {
        update_overscan = 1;
        for (int i = 0; i < MONITORS_NUM; i++)
            cgapal_rebuild_monitor(i);
        video_copy = (video_grayscale || invert_display) ? video_transform_copy : memcpy;
        reset_screen_size();
        device_force_redraw();
        for (int i = 0; i < MONITORS_NUM; i++) {
            if (monitors[i].target_buffer)
                video_force_resize_set_monitor(1, i);
        }
    }

    /* A card beside the graphics card, in More display cards */
    void
    addAddOn(Table &table, const QString &section, const QString &key, const QString &label, const QString &help, int *enabled,
             const std::function<bool(const Draft &)> &supported, const std::function<const device_t *(const Draft &)> &device)
    {
        Part part(key, section, QStringLiteral("check"), label);
        part.fold      = QStringLiteral("displays.more");
        part.byDefault = false;
        part.read      = [enabled] { return *enabled != 0; };
        part.write     = [enabled](const QVariant &v) { *enabled = v.toBool() ? 1 : 0; };
        part.shown     = supported;
        part.fit       = [supported](const Draft &draft, const QVariant &wish) -> QVariant { return supported(draft) && wish.toBool(); };
        if (!help.isEmpty())
            part.help = [help](const Draft &) { return help; };
        table.parts.add(part);
        table.devices.insert(key, [key, device](const Draft &draft) {
            return DeviceRef { draft.value(key).toBool() ? device(draft) : nullptr, 0 };
        });
    }

    /* A tick box of Monitor details */
    void
    addMonitorCheck(Table &table, Host &host, const QString &section, const QString &key, const QString &label, const QString &help, int *value)
    {
        Part part(key, section, QStringLiteral("check"), label);
        part.fold      = QStringLiteral("monitor.more");
        part.apply     = Apply::Live;
        part.byDefault = false;
        part.read      = [value] { return *value != 0; };
        part.write     = [&host, value](const QVariant &v) {
            const int on = v.toBool() ? 1 : 0;
            liveChange(host, [value, on] { *value = on; }, redrawMonitors);
        };
        if (!help.isEmpty())
            part.help = [help](const Draft &) { return help; };
        table.parts.add(part);
    }

    /* Export… of the standard EDID */
    Form *
    edidForm(Host &host)
    {
        const QVariantMap values {
            { QStringLiteral("path"), QString() }
        };
        auto fields = [](const QVariantMap &values) {
            return QList<QVariantMap> {
                { { QStringLiteral("key"), QStringLiteral("path") },
                 { QStringLiteral("kind"), QStringLiteral("file") },
                 { QStringLiteral("label"), tr("Save as") },
                 { QStringLiteral("value"), values.value(QStringLiteral("path")) },
                 { QStringLiteral("mode"), QStringLiteral("save") },
                 { QStringLiteral("filters"), QStringList { tr("EDID (*.bin *.dat *.edid *.txt)"), tr("All files (*)") } } }
            };
        };
        auto keep = [](const QVariantMap &values) {
            const QString path = values.value(QStringLiteral("path")).toString();
            QFile         file(path);
            if (!file.open(QFile::WriteOnly))
                return tr("\"%1\" could not be written.").arg(path);
            uint8_t     *bytes   = nullptr;
            const size_t size    = ddc_create_default_edid(&bytes);
            const qint64 written = file.write(reinterpret_cast<const char *>(bytes), qint64(size));
            free(bytes);
            return (written == qint64(size)) ? QString() : tr("\"%1\" could not be written.").arg(path);
        };
        auto *form = new FieldForm(tr("Export the standard EDID"), tr("What the monitor reports about itself."), values, fields, keep, host.owner());
        form->setCheck([](const QVariantMap &values) {
            return values.value(QStringLiteral("path")).toString().isEmpty() ? tr("Choose where to save it.") : QString();
        });
        form->setAcceptText(tr("Export"));
        return form;
    }

    /* ---- Video capture ---- */

    const struct {
        const char *name;
        int         standard;
    } standards[] = {
        { "NTSC-M",                 VIDEO_INPUT_NTSC_M    },
        { "NTSC-Japan (NTSC-M-JP)", VIDEO_INPUT_NTSC_M_JP },
        { "NTSC-KR",                VIDEO_INPUT_NTSC_KR   },
        { "PAL-B",                  VIDEO_INPUT_PAL_B     },
        { "PAL-G",                  VIDEO_INPUT_PAL_G     },
        { "PAL-H",                  VIDEO_INPUT_PAL_H     },
        { "PAL-I",                  VIDEO_INPUT_PAL_I     },
        { "PAL-D",                  VIDEO_INPUT_PAL_D     },
        { "PAL-M",                  VIDEO_INPUT_PAL_M     },
        { "PAL-N",                  VIDEO_INPUT_PAL_N     },
        { "PAL-Nc",                 VIDEO_INPUT_PAL_NC    },
        { "PAL-60",                 VIDEO_INPUT_PAL_60    },
        { "SECAM-B",                VIDEO_INPUT_SECAM_B   },
        { "SECAM-G",                VIDEO_INPUT_SECAM_G   },
        { "SECAM-H",                VIDEO_INPUT_SECAM_H   },
        { "SECAM-D",                VIDEO_INPUT_SECAM_D   },
        { "SECAM-K",                VIDEO_INPUT_SECAM_K   },
        { "SECAM-L",                VIDEO_INPUT_SECAM_L   },
        { "SECAM-Lc",               VIDEO_INPUT_SECAM_LC  },
    };

    QString
    standardName(int standard)
    {
        for (const auto &entry : standards) {
            if (entry.standard == standard)
                return tr(entry.name);
        }
        return {};
    }

    int
    captureCard(const Draft &draft)
    {
        return hasBus(draft, MACHINE_BUS_PCI) ? std::max(0, number(draft, QStringLiteral("capture.card"))) : CAPTURE_CARD_NONE;
    }

    /* The video input shows where something can take a picture in: a
       capture card, or a graphics card with a video input */
    bool
    inputShown(const Draft &draft)
    {
        return (captureCard(draft) != CAPTURE_CARD_NONE)
            || video_input_vm_is_capable(machineOf(draft), number(draft, QStringLiteral("video.0")), number(draft, QStringLiteral("video.1")));
    }

    int
    inputMode(const Draft &draft)
    {
        return std::max(0, number(draft, QStringLiteral("capture.mode")));
    }

    int
    standardOf(const Draft &draft)
    {
        const int standard = number(draft, QStringLiteral("capture.standard"));
        return ((standard >= 0) && (standard < VIDEO_INPUT_STANDARD_COUNT)) ? standard : VIDEO_INPUT_NTSC_M;
    }

    bool
    hasStations(const Draft &draft)
    {
        return !draft.value(QStringLiteral("capture.stations")).toList().isEmpty();
    }

    QString
    channelName(int standard, int channel)
    {
        const video_input_rf_plan_t *plan = video_input_rf_plan(standard);
        return (plan->prefix && plan->prefix[0]) ? QString::fromLatin1(plan->prefix) + QString::number(channel) : tr("Channel %1").arg(channel);
    }

    Choices
    channelChoices(int standard)
    {
        const video_input_rf_plan_t *plan = video_input_rf_plan(standard);
        Choices                      choices;
        for (int ch = plan->first; ch <= plan->last; ch++) {
            const double mhz = video_input_rf_channel_hz(standard, ch) / 1000000.0;
            choices.append({ ch, tr("%1 (%L2 MHz)").arg(channelName(standard, ch)).arg(mhz, 0, 'f', 2) });
        }
        return choices;
    }

    QString
    imageFilter()
    {
        QStringList patterns;
        for (const QByteArray &format : QImageReader::supportedImageFormats())
            patterns << QStringLiteral("*.") + QString::fromLatin1(format).toLower();
        patterns.removeDuplicates();
        if (patterns.isEmpty())
            patterns = QStringList { QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.bmp"), QStringLiteral("*.gif") };
        return tr("Images (%1)").arg(patterns.join(QLatin1Char(' ')));
    }

    /* Why the video input cannot work as the draft has it, or nothing */
    QString
    inputProblem(const Draft &draft)
    {
        static QString lastKey;
        static QString lastProblem;

        const QByteArray image = draft.value(QStringLiteral("capture.image")).toString().toUtf8();
        const QByteArray file  = draft.value(QStringLiteral("capture.file")).toString().toUtf8();
        const QByteArray url   = draft.value(QStringLiteral("capture.url")).toString().toUtf8();
        const QString    key   = QStringLiteral("%1|%2|%3|%4|%5|%6").arg(inputMode(draft)).arg(standardOf(draft)).arg(QString::fromUtf8(image), QString::fromUtf8(file), QString::fromUtf8(url), QString::fromUtf8(video_input_ffmpeg));
        if (key == lastKey)
            return lastProblem;

        video_input_config_t cfg {};
        cfg.mode        = inputMode(draft);
        cfg.standard    = standardOf(draft);
        cfg.image_path  = image.constData();
        cfg.file_path   = file.constData();
        cfg.stream_url  = url.constData();
        cfg.ffmpeg_path = video_input_ffmpeg;
        char error[256] = {};
        lastKey         = key;
        lastProblem     = video_input_validate_config(&cfg, error, sizeof(error)) ? QString() : QString::fromUtf8(error);
        return lastProblem;
    }

    /* A video input setting: the source opens again with it, as in the old
       dialog */
    std::function<void(const QVariant &)>
    inputWrite(Host &host, const std::function<void(const QVariant &)> &set)
    {
        return [&host, set](const QVariant &v) {
            liveChange(
                host, [set, v] {
                    set(v);
                    video_input_configured = 1;
                },
                video_input_apply);
        };
    }

    Choices
    tvSources()
    {
        return {
            { TV_STATION_SOURCE_FILE,        tr("Video file")     },
            { TV_STATION_SOURCE_STREAM,      tr("Network stream") },
            { TV_STATION_SOURCE_IMAGE,       tr("Image")          },
            { TV_STATION_SOURCE_PATTERN,     tr("Test pattern")   },
            { TV_STATION_SOURCE_VIDEO_INPUT, tr("Video input")    },
        };
    }

    QVariantMap
    tvStation(int channel, const QString &name, int source, const QString &path)
    {
        return {
            { QStringLiteral("channel"), channel },
            { QStringLiteral("name"),    name    },
            { QStringLiteral("source"),  source  },
            { QStringLiteral("path"),    path    }
        };
    }

    QVariantList
    tvStationsNow()
    {
        QVariantList stations;
        for (int i = 0; i < std::min(tv_station_count, TV_STATION_MAX); i++) {
            const tv_station_t &s = tv_stations[i];
            stations.append(tvStation(s.channel, QString::fromUtf8(s.name), s.source, QString::fromUtf8(s.path)));
        }
        return stations;
    }

    /* The list's rows as the part keeps them: tidied and by channel, as the
       old dialog kept them */
    QVariantList
    tvStationsFrom(const QVariantList &rows)
    {
        QVariantList stations;
        for (const QVariant &row : rows) {
            const QVariantMap map    = row.toMap();
            const int         source = map.value(QStringLiteral("source")).toInt();
            const QString     path   = (source == TV_STATION_SOURCE_VIDEO_INPUT) ? QString() : map.value(QStringLiteral("path")).toString().trimmed();
            stations.append(tvStation(map.value(QStringLiteral("channel")).toInt(), map.value(QStringLiteral("name")).toString().trimmed(), source, path));
        }
        std::stable_sort(stations.begin(), stations.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("channel")).toInt() < b.toMap().value(QStringLiteral("channel")).toInt();
        });
        return stations;
    }

    void
    writeTvStations(const QVariantList &stations)
    {
        tv_station_count = 0;
        for (const QVariant &station : stations) {
            if (tv_station_count >= TV_STATION_MAX)
                break;
            const QVariantMap map = station.toMap();
            tv_station_t      s   = {};
            s.channel             = map.value(QStringLiteral("channel")).toInt();
            s.source              = map.value(QStringLiteral("source")).toInt();
            copyText(s.name, map.value(QStringLiteral("name")).toString());
            if (s.source != TV_STATION_SOURCE_VIDEO_INPUT)
                copyText(s.path, map.value(QStringLiteral("path")).toString());
            tv_stations[tv_station_count++] = s;
        }
    }

    /* What stops the stations from being kept, as the old dialog checked
       them; slow is the check that opens files */
    QString
    tvStationsProblem(int standard, const QVariantList &stations, bool slow)
    {
        static const QRegularExpression colour(QStringLiteral("^#[0-9A-Fa-f]{6}$"));

        if (stations.size() > TV_STATION_MAX)
            return tr("Up to %1 stations.").arg(TV_STATION_MAX);
        for (int i = 0; i < stations.size(); i++) {
            const QVariantMap s       = stations[i].toMap();
            const int         channel = s.value(QStringLiteral("channel")).toInt();
            const int         source  = s.value(QStringLiteral("source")).toInt();
            const QString     path    = s.value(QStringLiteral("path")).toString();
            const QString     name    = channelName(standard, channel);
            if ((i + 1 < stations.size()) && (stations[i + 1].toMap().value(QStringLiteral("channel")).toInt() == channel))
                return tr("Two stations are on %1. Give each station its own channel.").arg(name);
            if (((source == TV_STATION_SOURCE_FILE) || (source == TV_STATION_SOURCE_STREAM) || (source == TV_STATION_SOURCE_IMAGE)) && path.isEmpty())
                return tr("The station on %1 has nothing to broadcast. Choose its file, stream or image.").arg(name);
            if ((source == TV_STATION_SOURCE_PATTERN) && !path.isEmpty() && !colour.match(path).hasMatch())
                return tr("The test pattern on %1 takes a colour as #RRGGBB, or nothing for colour bars.").arg(name);
            if (slow && ((source == TV_STATION_SOURCE_IMAGE) || (source == TV_STATION_SOURCE_FILE))) {
                const QByteArray     bytes = path.toUtf8();
                video_input_config_t cfg {};
                cfg.mode        = tv_station_source_mode(source);
                cfg.standard    = standard;
                cfg.image_path  = bytes.constData();
                cfg.file_path   = bytes.constData();
                cfg.stream_url  = bytes.constData();
                cfg.ffmpeg_path = video_input_ffmpeg;
                char error[256] = {};
                if (!video_input_validate_config(&cfg, error, sizeof(error)))
                    return tr("The station on %1: %2").arg(name, QString::fromUtf8(error));
            }
        }
        return {};
    }

    /* TV stations…: a list of stations on the channels of the standard */
    Form *
    tvStationsForm(Host &host)
    {
        const int          standard = standardOf(host.draft());
        const QVariantList stations = host.draft().value(QStringLiteral("capture.stations")).toList();
        const QVariantMap  values {
             { QStringLiteral("stations"), stations }
        };

        auto fields = [standard](const QVariantMap &values) {
            const QVariantList rows     = values.value(QStringLiteral("stations")).toList();
            Choices            channels = channelChoices(standard);
            for (const QVariant &row : rows) {
                const int channel = row.toMap().value(QStringLiteral("channel")).toInt();
                if (std::none_of(channels.cbegin(), channels.cend(), [channel](const Choice &c) { return c.value.toInt() == channel; }))
                    channels.append({ channel, tr("%1 (not in this standard)").arg(channel) });
            }
            QVariantMap channelColumn = column(QStringLiteral("channel"), tr("Channel"), QStringLiteral("choice"), 170, video_input_rf_plan(standard)->first);
            channelColumn.insert(QStringLiteral("choices"), choiceMaps(channels));
            QVariantMap nameColumn = column(QStringLiteral("name"), tr("Name"), QStringLiteral("text"), 130, QString());
            nameColumn.insert(QStringLiteral("placeholder"), tr("(none)"));
            QVariantMap sourceColumn = column(QStringLiteral("source"), tr("Programme"), QStringLiteral("choice"), 140, int(TV_STATION_SOURCE_FILE));
            sourceColumn.insert(QStringLiteral("choices"), choiceMaps(tvSources()));
            QVariantMap pathColumn = column(QStringLiteral("path"), tr("File, address or colour"), QStringLiteral("text"), 240, QString());
            pathColumn.insert(QStringLiteral("placeholder"), tr("A file, a stream address, or #RRGGBB"));

            return QList<QVariantMap> {
                note(QStringLiteral("intro"), tr("Stations the machine's TV tuners receive, on the channels of %1. Video files and streams play through FFmpeg.").arg(standardName(standard))),
                listField(QStringLiteral("stations"), rows, { channelColumn, nameColumn, sourceColumn, pathColumn }, tr("Add a station"), tr("No stations. The tuners receive the video input on its RF channel."))
            };
        };
        auto keep = [&host, standard](const QVariantMap &values) {
            const QVariantList list    = tvStationsFrom(values.value(QStringLiteral("stations")).toList());
            const QString      problem = tvStationsProblem(standard, list, true);
            if (problem.isEmpty())
                host.set(QStringLiteral("capture.stations"), list);
            return problem;
        };

        auto *form  = new FieldForm(tr("TV stations"), QString(), values, fields, keep, host.owner());
        auto  count = std::make_shared<int>(int(stations.size()));
        /* A new row on a channel in use moves to the plan's first free one,
           as Add did; a row taken back keeps its own */
        form->setFollow([standard, count](const QString &key, QVariantMap &values) {
            if (key != QLatin1String("stations"))
                return;
            QVariantList rows  = values.value(QStringLiteral("stations")).toList();
            auto         taken = [&rows](int ch) {
                for (int i = 0; i + 1 < rows.size(); i++) {
                    if (rows[i].toMap().value(QStringLiteral("channel")).toInt() == ch)
                        return true;
                }
                return false;
            };
            if ((rows.size() == *count + 1) && taken(rows.last().toMap().value(QStringLiteral("channel")).toInt())) {
                const video_input_rf_plan_t *plan    = video_input_rf_plan(standard);
                int                          channel = plan->first;
                while ((channel < plan->last) && taken(channel))
                    channel++;
                QVariantMap added = rows.last().toMap();
                added.insert(QStringLiteral("channel"), channel);
                rows.last() = added;
                values.insert(QStringLiteral("stations"), rows);
            }
            *count = int(rows.size());
        });
        form->setCheck([standard](const QVariantMap &values) {
            return tvStationsProblem(standard, tvStationsFrom(values.value(QStringLiteral("stations")).toList()), false);
        });
        return form;
    }

    /* ---- Sound ---- */

    DeviceList
    soundCards()
    {
        return { [](int c) { return sound_card_get_internal_name(c); }, [](int c) { return sound_card_getdevice(c); } };
    }

    DeviceList
    midiOuts()
    {
        return { [](int c) { return midi_out_device_get_internal_name(c); }, [](int c) { return midi_out_device_getdevice(c); } };
    }

    DeviceList
    midiIns()
    {
        return { [](int c) { return midi_in_device_get_internal_name(c); }, [](int c) { return midi_in_device_getdevice(c); } };
    }

    /* A standalone MPU-401 needs MIDI to go somewhere */
    bool
    mpuAllowed(const Draft &draft)
    {
        const QString out = QString::fromUtf8(midi_out_device_get_internal_name(std::max(0, number(draft, QStringLiteral("midi.out")))));
        const QString in  = QString::fromUtf8(midi_in_device_get_internal_name(std::max(0, number(draft, QStringLiteral("midi.in")))));
        if (out.isEmpty())
            return false;
        return !((out == QLatin1String("none")) && (in == QLatin1String("none")));
    }

    bool
    mpuBus(const Draft &draft)
    {
        return hasBus(draft, MACHINE_BUS_ISA) || hasBus(draft, MACHINE_BUS_MCA) || hasBus(draft, MACHINE_PC98);
    }

    /* Some sound card of the draft can record */
    bool
    soundHasInput(const Draft &draft)
    {
        const int m = machineOf(draft);
        for (int i = 0; i < SOUND_CARD_MAX; i++) {
            const int card = number(draft, QStringLiteral("sound.%1").arg(i));
            if (card == SOUND_INTERNAL) {
                const device_t *own = machine_get_snd_device(m);
                if ((machine_has_flags(m, MACHINE_SOUND) > 0) && own && (own->flags & DEVICE_AUDIO_IN))
                    return true;
            } else if ((card > SOUND_INTERNAL) && sound_card_has_input(card))
                return true;
        }
        return false;
    }

    bool
    inputOn(const Draft &draft)
    {
        return soundHasInput(draft) && draft.value(QStringLiteral("sound.input")).toBool();
    }

    Choices
    fmSources()
    {
        return {
            { FM_RADIO_SOURCE_FILE,        tr("Audio file")        },
            { FM_RADIO_SOURCE_STREAM,      tr("Network stream")    },
            { FM_RADIO_SOURCE_VIDEO_INPUT, tr("Video input audio") },
            { FM_RADIO_SOURCE_TONE,        tr("Test tone")         },
        };
    }

    QVariantMap
    fmStation(int khz, const QString &name, int source, const QString &path, bool stereo)
    {
        return {
            { QStringLiteral("frequency"), khz    },
            { QStringLiteral("name"),      name   },
            { QStringLiteral("source"),    source },
            { QStringLiteral("path"),      path   },
            { QStringLiteral("stereo"),    stereo }
        };
    }

    QVariantList
    fmStationsNow()
    {
        QVariantList stations;
        for (int i = 0; i < std::min(fm_radio_station_count, FM_RADIO_MAX_STATIONS); i++) {
            const fm_radio_station_t &s = fm_radio_stations[i];
            stations.append(fmStation(int(s.freq_khz), QString::fromUtf8(s.name), s.source, QString::fromUtf8(s.path), s.stereo));
        }
        return stations;
    }

    void
    writeFmStations(const QVariantList &stations)
    {
        fm_radio_station_count = 0;
        for (const QVariant &station : stations) {
            if (fm_radio_station_count >= FM_RADIO_MAX_STATIONS)
                break;
            const QVariantMap  map = station.toMap();
            fm_radio_station_t s   = {};
            s.freq_khz             = uint32_t(map.value(QStringLiteral("frequency")).toInt());
            s.source               = map.value(QStringLiteral("source")).toInt();
            s.stereo               = map.value(QStringLiteral("stereo")).toBool();
            copyText(s.name, map.value(QStringLiteral("name")).toString());
            if (s.source != FM_RADIO_SOURCE_VIDEO_INPUT)
                copyText(s.path, map.value(QStringLiteral("path")).toString());
            fm_radio_stations[fm_radio_station_count++] = s;
        }
    }

    QString
    megahertz(int khz)
    {
        return QString::number(khz / 1000.0, 'f', 2);
    }

    /* A frequency typed in MHz, in kHz; 0 when it is not one */
    int
    kilohertz(const QVariant &text)
    {
        bool         ok  = false;
        const double mhz = text.toString().trimmed().replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
        if (!ok)
            return 0;
        const long khz = std::lround(mhz * 1000.0);
        return ((khz >= FM_RADIO_MIN_KHZ) && (khz <= FM_RADIO_MAX_KHZ)) ? int(khz) : 0;
    }

    /* The list's rows (frequencies typed in MHz) as the part keeps them:
       tidied and by frequency, as the old dialog kept them */
    QVariantList
    fmStationsFrom(const QVariantList &rows)
    {
        QVariantList stations;
        for (const QVariant &row : rows) {
            const QVariantMap map    = row.toMap();
            const int         source = map.value(QStringLiteral("source")).toInt();
            const QString     path   = (source == FM_RADIO_SOURCE_VIDEO_INPUT) ? QString() : map.value(QStringLiteral("path")).toString().trimmed();
            stations.append(fmStation(kilohertz(map.value(QStringLiteral("frequency"))), map.value(QStringLiteral("name")).toString().trimmed(), source, path,
                                      map.value(QStringLiteral("stereo")).toBool()));
        }
        std::stable_sort(stations.begin(), stations.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("frequency")).toInt() < b.toMap().value(QStringLiteral("frequency")).toInt();
        });
        return stations;
    }

    QString
    fmStationsProblem(const QVariantList &rows)
    {
        if (rows.size() > FM_RADIO_MAX_STATIONS)
            return tr("Up to %1 stations.").arg(FM_RADIO_MAX_STATIONS);
        for (const QVariant &row : rows) {
            if (!kilohertz(row.toMap().value(QStringLiteral("frequency"))))
                return tr("\"%1\" is not a frequency from %2 to %3 MHz.").arg(row.toMap().value(QStringLiteral("frequency")).toString(), megahertz(FM_RADIO_MIN_KHZ), megahertz(FM_RADIO_MAX_KHZ));
        }
        const QVariantList stations = fmStationsFrom(rows);
        for (int i = 0; i < stations.size(); i++) {
            const QVariantMap s      = stations[i].toMap();
            const int         khz    = s.value(QStringLiteral("frequency")).toInt();
            const int         source = s.value(QStringLiteral("source")).toInt();
            if ((i + 1 < stations.size()) && (stations[i + 1].toMap().value(QStringLiteral("frequency")).toInt() == khz))
                return tr("Two stations are on %1 MHz. Give each station its own frequency.").arg(megahertz(khz));
            if (((source == FM_RADIO_SOURCE_FILE) || (source == FM_RADIO_SOURCE_STREAM)) && s.value(QStringLiteral("path")).toString().isEmpty())
                return tr("The station on %1 MHz has no file or stream to play.").arg(megahertz(khz));
        }
        return {};
    }

    /* FM radio…: a list of stations by frequency */
    Form *
    fmRadioForm(Host &host)
    {
        QVariantList rows;
        for (const QVariant &station : host.draft().value(QStringLiteral("sound.fmradio")).toList()) {
            QVariantMap map = station.toMap();
            map.insert(QStringLiteral("frequency"), megahertz(map.value(QStringLiteral("frequency")).toInt()));
            rows.append(map);
        }
        const QVariantMap values {
            { QStringLiteral("stations"), rows }
        };

        auto fields = [](const QVariantMap &values) {
            QVariantMap frequency = column(QStringLiteral("frequency"), tr("MHz"), QStringLiteral("text"), 80, megahertz(88100));
            QVariantMap name      = column(QStringLiteral("name"), tr("Name"), QStringLiteral("text"), 130, QString());
            name.insert(QStringLiteral("placeholder"), tr("(none)"));
            QVariantMap source = column(QStringLiteral("source"), tr("Programme"), QStringLiteral("choice"), 150, int(FM_RADIO_SOURCE_FILE));
            source.insert(QStringLiteral("choices"), choiceMaps(fmSources()));
            QVariantMap path = column(QStringLiteral("path"), tr("File, address or tone"), QStringLiteral("text"), 220, QString());
            path.insert(QStringLiteral("placeholder"), tr("A file, a stream address, or a tone in Hz"));
            QVariantMap stereo = column(QStringLiteral("stereo"), tr("Stereo"), QStringLiteral("check"), 60, true);

            return QList<QVariantMap> {
                note(QStringLiteral("intro"), tr("Stations the machine's FM tuners receive. Files and streams play through FFmpeg; a test tone is 1000 Hz unless it says otherwise.")),
                listField(QStringLiteral("stations"), values.value(QStringLiteral("stations")).toList(), { frequency, name, source, path, stereo }, tr("Add a station"), tr("No stations."))
            };
        };
        auto keep = [&host](const QVariantMap &values) {
            host.set(QStringLiteral("sound.fmradio"), fmStationsFrom(values.value(QStringLiteral("stations")).toList()));
            return QString();
        };

        auto *form  = new FieldForm(tr("FM radio stations"), QString(), values, fields, keep, host.owner());
        auto  count = std::make_shared<int>(int(rows.size()));
        /* A new row goes on the first free frequency from 88.1 MHz, 200 kHz
           apart, as Add did */
        form->setFollow([count](const QString &key, QVariantMap &values) {
            if (key != QLatin1String("stations"))
                return;
            QVariantList rows = values.value(QStringLiteral("stations")).toList();
            auto         near = [&rows](int khz) {
                for (int i = 0; i + 1 < rows.size(); i++) {
                    const int other = kilohertz(rows[i].toMap().value(QStringLiteral("frequency")));
                    if ((other + 100 > khz) && (other < khz + 100))
                        return true;
                }
                return false;
            };
            if ((rows.size() == *count + 1) && near(kilohertz(rows.last().toMap().value(QStringLiteral("frequency"))))) {
                int khz = 88100;
                while ((khz <= int(FM_RADIO_MAX_KHZ)) && near(khz))
                    khz += 200;
                QVariantMap added = rows.last().toMap();
                added.insert(QStringLiteral("frequency"), megahertz(std::min(khz, int(FM_RADIO_MAX_KHZ))));
                rows.last() = added;
                values.insert(QStringLiteral("stations"), rows);
            }
            *count = int(rows.size());
        });
        form->setCheck([](const QVariantMap &values) { return fmStationsProblem(values.value(QStringLiteral("stations")).toList()); });
        return form;
    }

    /* ---- Network ---- */

    DeviceList
    networkCards()
    {
        return { [](int c) { return network_card_get_internal_name(c); }, [](int c) { return network_card_getdevice(c); } };
    }

    QString
    netKey(int nic, const char *name)
    {
        return QStringLiteral("net.%1.%2").arg(nic).arg(QLatin1String(name));
    }

    /* The machine's own network cards, as a bit per slot */
    int
    ownNics(int m)
    {
        return (!!machine_has_flags_64(m, MACHINE_NIC_PRI)) | ((!!machine_has_flags_64(m, MACHINE_NIC_SEC)) << 1);
    }

    int
    connectionOf(const Draft &draft, int nic)
    {
        return std::max(0, number(draft, netKey(nic, "type")));
    }

    bool
    switched(const Draft &draft, int nic)
    {
        return connectionOf(draft, nic) == NET_TYPE_NLSWITCH;
    }

    /* Old-style frames are for Ethernet cards, not the modem or PLIP */
    bool
    ethernet(int card)
    {
        const char *name = (card >= 0) ? network_card_get_internal_name(card) : nullptr;
        return name && strcmp(name, "modem") && strcmp(name, "plip");
    }

    /* Every connection setting of a card goes to net_cards_conf together,
       as the old dialog wrote them */
    void
    writeNetwork(int nic, const Draft &draft)
    {
        netcard_conf_t &conf = net_cards_conf[nic];
        conf.device_num      = uint16_t(std::max(0, number(draft, netKey(nic, "card"))));
        int type             = connectionOf(draft, nic);
#ifdef ENABLE_NET_NRSWITCH
        const QString relay = draft.value(netKey(nic, "relay")).toString();
        if ((type == NET_TYPE_NLSWITCH) && !relay.isEmpty())
            type = NET_TYPE_NRSWITCH;
#endif
        conf.net_type      = type;
        conf.slirp_8023_rx = (type == NET_TYPE_SLIRP) && draft.value(netKey(nic, "frames")).toBool();

        QString host;
        switch (type) {
            case NET_TYPE_PCAP:
                host = draft.value(netKey(nic, "adapter")).toString();
                break;
#ifdef HAS_VDE
            case NET_TYPE_VDE:
                host = draft.value(netKey(nic, "socket")).toString();
                break;
#endif
#ifdef HAS_TAP
            case NET_TYPE_TAP:
                host = draft.value(netKey(nic, "bridge")).toString();
                break;
#endif
#ifdef ENABLE_NET_NRSWITCH
            case NET_TYPE_NRSWITCH:
                memset(conf.nrs_hostname, 0, sizeof(conf.nrs_hostname));
                copyText(conf.nrs_hostname, relay);
                memset(conf.secret, 0, sizeof(conf.secret));
                copyText(conf.secret, draft.value(netKey(nic, "secret")).toString());
                break;
#endif
            case NET_TYPE_NLSWITCH:
                conf.promisc_mode = draft.value(netKey(nic, "hub")).toBool() ? 1 : 0;
                memset(conf.secret, 0, sizeof(conf.secret));
                copyText(conf.secret, draft.value(netKey(nic, "secret")).toString());
                break;
            default:
                break;
        }
        memset(conf.host_dev_name, 0, sizeof(conf.host_dev_name));
        copyText(conf.host_dev_name, host.isEmpty() ? QStringLiteral("none") : host);
    }

    QByteArray
    forwardingSection(int nic)
    {
        char name[40];
        snprintf(name, sizeof(name), NET_SLIRP_FWD_SECTION, nic + 1);
        return QByteArray(name);
    }

    QVariantMap
    forwardingRule(const QString &protocol, int external, int internal)
    {
        return {
            { QStringLiteral("protocol"), protocol },
            { QStringLiteral("external"), external },
            { QStringLiteral("internal"), internal }
        };
    }

    /* The rules as the old dialog read them, the way net_slirp.c does: a
       rule with one port set forwards it to itself, and the list ends at
       the first index with no ports */
    QVariantList
    forwardingNow(int nic)
    {
        const QByteArray section = forwardingSection(nic);
        char             tcp[]   = "tcp";
        QVariantList     rules;
        for (int i = 0; i < NET_SLIRP_FWD_MAX; i++) {
            const QByteArray protocolKey = QByteArray::number(i) + "_protocol";
            const QByteArray externalKey = QByteArray::number(i) + "_external";
            const QByteArray internalKey = QByteArray::number(i) + "_internal";
            const bool       udp         = !strcmp(config_get_string(section.constData(), protocolKey.constData(), tcp), "udp");
            int              external    = config_get_int(section.constData(), externalKey.constData(), 0);
            int              internal    = config_get_int(section.constData(), internalKey.constData(), 0);
            if ((external <= 0) && (internal <= 0))
                break;
            if (external <= 0)
                external = internal;
            else if (internal <= 0)
                internal = external;
            rules.append(forwardingRule(udp ? QStringLiteral("udp") : QStringLiteral("tcp"), external, internal));
        }
        return rules;
    }

    /* Rewrites the section, so removed rules and any past a gap go */
    void
    writeForwarding(int nic, const QVariantList &rules)
    {
        const QByteArray section = forwardingSection(nic);
        for (int i = 0; i < NET_SLIRP_FWD_MAX; i++) {
            config_delete_var(section.constData(), (QByteArray::number(i) + "_protocol").constData());
            config_delete_var(section.constData(), (QByteArray::number(i) + "_external").constData());
            config_delete_var(section.constData(), (QByteArray::number(i) + "_internal").constData());
        }
        for (int i = 0; i < std::min(int(rules.size()), NET_SLIRP_FWD_MAX); i++) {
            const QVariantMap rule = rules[i].toMap();
            config_set_string(section.constData(), (QByteArray::number(i) + "_protocol").constData(),
                              (rule.value(QStringLiteral("protocol")).toString() == QLatin1String("udp")) ? "udp" : "tcp");
            config_set_int(section.constData(), (QByteArray::number(i) + "_external").constData(), rule.value(QStringLiteral("external")).toInt());
            config_set_int(section.constData(), (QByteArray::number(i) + "_internal").constData(), rule.value(QStringLiteral("internal")).toInt());
        }
        if (rules.isEmpty()) {
            if (ini_section_t found = config_find_section(section.constData()))
                ini_delete_section_if_empty(config_get_ini(), found);
        }
    }

    QVariantList
    forwardingFrom(const QVariantList &rows)
    {
        QVariantList rules;
        for (const QVariant &row : rows) {
            const QVariantMap map = row.toMap();
            rules.append(forwardingRule((map.value(QStringLiteral("protocol")).toString() == QLatin1String("udp")) ? QStringLiteral("udp") : QStringLiteral("tcp"),
                                        map.value(QStringLiteral("external")).toInt(), map.value(QStringLiteral("internal")).toInt()));
        }
        return rules;
    }

    /* Port forwarding…: ports of this computer that lead into the machine */
    Form *
    forwardingForm(Host &host, int nic)
    {
        const QString     key = netKey(nic, "forwarding");
        const QVariantMap values {
            { QStringLiteral("rules"), host.draft().value(key).toList() }
        };

        auto fields = [](const QVariantMap &values) {
            QVariantMap protocol = column(QStringLiteral("protocol"), tr("Protocol"), QStringLiteral("choice"), 100, QStringLiteral("tcp"));
            protocol.insert(QStringLiteral("choices"), choiceMaps({
                                                           { QStringLiteral("tcp"), tr("TCP") },
                                                           { QStringLiteral("udp"), tr("UDP") }
            }));
            QVariantMap external = column(QStringLiteral("external"), tr("Port of this computer"), QStringLiteral("number"), 150, 8080);
            QVariantMap internal = column(QStringLiteral("internal"), tr("Port of the machine"), QStringLiteral("number"), 150, 80);
            for (QVariantMap *port : { &external, &internal }) {
                port->insert(QStringLiteral("min"), 1);
                port->insert(QStringLiteral("max"), 65535);
            }
            return QList<QVariantMap> {
                listField(QStringLiteral("rules"), values.value(QStringLiteral("rules")).toList(), { protocol, external, internal }, tr("Add a port"), tr("No ports lead into the machine."))
            };
        };
        auto keep = [&host, key](const QVariantMap &values) {
            host.set(key, forwardingFrom(values.value(QStringLiteral("rules")).toList()));
            return QString();
        };

        auto *form = new FieldForm(tr("Port forwarding"), tr("Network card %1").arg(nic + 1), values, fields, keep, host.owner());
        form->setCheck([](const QVariantMap &values) {
            const QVariantList rules = forwardingFrom(values.value(QStringLiteral("rules")).toList());
            if (rules.size() > NET_SLIRP_FWD_MAX)
                return tr("Up to %1 ports.").arg(NET_SLIRP_FWD_MAX);
            for (const QVariant &rule : rules) {
                for (const char *port : { "external", "internal" }) {
                    const int number = rule.toMap().value(QLatin1String(port)).toInt();
                    if ((number < 1) || (number > 65535))
                        return tr("Ports go from 1 to 65535.");
                }
            }
            return QString();
        });
        return form;
    }

    QString
    connectionHelp(int type)
    {
        switch (type) {
            case NET_TYPE_NONE:
                return tr("The card is there, with no cable in it.");
            case NET_TYPE_SLIRP:
                return tr("The machine reaches the internet through this computer.");
            case NET_TYPE_PCAP:
                return tr("The machine joins the network of one of this computer's adapters, as a computer of its own.");
            case NET_TYPE_VDE:
                return tr("The machine plugs into a VDE switch on this computer.");
            case NET_TYPE_TAP:
                return tr("The machine plugs into a TAP device, which a bridge on this computer joins to a network.");
            case NET_TYPE_NLSWITCH:
#ifdef ENABLE_NET_NRSWITCH
                return tr("Machines with the same secret see each other, on this computer or across the internet.");
#else
                return tr("Machines on this computer with the same secret see each other.");
#endif
            default:
                return {};
        }
    }

}

void
addDisplay(Table &table, Host &host)
{
    const QString section = QStringLiteral("display");
    table.section(section, tr("Display"));
    const auto available = remembered(video_card_available);

    /* Graphics card */
    const std::function<Choices(const Draft &)> primaryChoices = [available](const Draft &draft) {
        const int  m        = machineOf(draft);
        const bool internal = machine_has_flags(m, MACHINE_VIDEO) > 0;
        Choices    choices  = deviceChoices(
            videoCards(),
            [available, internal](int c) { return (c != VID_EXTERNAL) && ((c != VID_INTERNAL) || internal) && available(c); },
            [m](int c) { return device_is_valid(video_card_getdevice(c), m) > 0; });
        nameInternal(choices, machineVideo(m));
        return choices;
    };
    Part primary(QStringLiteral("video.0"), section, QStringLiteral("choice"), tr("Graphics card"));
    primary.byDefault = int(VID_NONE);
    primary.read      = [] { return gfxcard[0]; };
    primary.write     = [](const QVariant &v) { gfxcard[0] = v.toInt(); };
    primary.choices   = primaryChoices;
    primary.fit       = [primaryChoices](const Draft &draft, const QVariant &wish) -> QVariant {
        /* A board with fixed video has its own and no other */
        if (hasFlag(draft, MACHINE_VIDEO_ONLY))
            return int(VID_INTERNAL);
        return pick(primaryChoices(draft), wish, int(VID_NONE));
    };
    primary.editable = [](const Draft &draft) { return !hasFlag(draft, MACHINE_VIDEO_ONLY); };
    primary.help     = [](const Draft &draft) {
        const int c = primaryCard(draft);
        return slotHelp(video_card_getdevice(c), c);
    };
    primary.extras = [](const Draft &) { return fitNote(); };
    table.parts.add(primary);
    table.devices.insert(primary.key, [](const Draft &draft) {
        const int c = primaryCard(draft);
        if (c == VID_INTERNAL)
            return DeviceRef { machineVideo(machineOf(draft)), 0 };
        return DeviceRef { (c > VID_INTERNAL) ? video_card_getdevice(c) : nullptr, 1 };
    });

    /* Second graphics card: one that can drive a monitor beside the first,
       and not a second AGP card */
    const std::function<Choices(const Draft &)> secondChoices = [available](const Draft &draft) {
        const int       m         = machineOf(draft);
        const int       first     = primaryCard(draft);
        const device_t *firstCard = video_card_getdevice(first);
        const bool      firstAgp  = firstCard && (firstCard->flags & DEVICE_AGP);
        Choices         choices {
                    { int(VID_NONE), tr("None") }
        };
        if (machine_has_flags(m, MACHINE_VIDEO_EXT) > 0)
            choices.append({ int(VID_EXTERNAL), tr("External") });
        choices += deviceChoices(
            videoCards(),
            [available, m, first](int c) { return (c > VID_EXTERNAL) && available(c) && (video_card_is_secondary(m, first, c) > 0); },
            [m, firstAgp](int c) {
                const device_t *card = video_card_getdevice(c);
                return (device_is_valid(card, m) > 0) && !(firstAgp && card && (card->flags & DEVICE_AGP));
            });
        return choices;
    };
    Part second(QStringLiteral("video.1"), section, QStringLiteral("choice"), tr("Second graphics card"));
    second.byDefault = int(VID_NONE);
    second.read      = [] { return gfxcard[1]; };
    second.write     = [](const QVariant &v) {
        for (int i = 1; i < GFXCARD_MAX; i++)
            gfxcard[i] = v.toInt();
    };
    second.choices = secondChoices;
    second.fit     = [secondChoices](const Draft &draft, const QVariant &wish) -> QVariant {
        if (hasFlag(draft, MACHINE_VIDEO_ONLY) && !hasFlag(draft, MACHINE_VIDEO_EXT))
            return int(VID_NONE);
        return pick(secondChoices(draft), wish, int(VID_NONE));
    };
    second.editable = [](const Draft &draft) { return !hasFlag(draft, MACHINE_VIDEO_ONLY) || hasFlag(draft, MACHINE_VIDEO_EXT); };
    second.help     = [](const Draft &) { return tr("Shows on a second screen, in its own window."); };
    second.extras   = [](const Draft &) { return fitNote(); };
    table.parts.add(second);
    table.devices.insert(second.key, [](const Draft &draft) {
        const int c = std::max(0, number(draft, QStringLiteral("video.1")));
        return DeviceRef { (c > VID_NONE) ? video_card_getdevice(c) : nullptr, 2 };
    });

    /* Add-on 3D card. With a Voodoo as the graphics card it stays only
       beside the one in use now, and cannot be changed, as in the old
       dialog. */
    Part voodoo(QStringLiteral("voodoo"), section, QStringLiteral("choice"), tr("Add-on 3D card"));
    voodoo.byDefault = 0;
    voodoo.read      = [] { return voodoo_enabled ? 1 : 0; };
    voodoo.write     = [](const QVariant &v) { voodoo_enabled = v.toInt() ? 1 : 0; };
    voodoo.choices   = [](const Draft &) {
        return Choices {
              { 0, tr("None")                    },
              { 1, tr("3dfx Voodoo or Voodoo 2") }
        };
    };
    voodoo.fit = [](const Draft &draft, const QVariant &wish) -> QVariant {
        const bool on = wish.toInt() != 0;
        if (primaryIsVoodoo(draft))
            return (on && voodooName(deviceName(video_card_getdevice(gfxcard[0]), video_get_internal_name(gfxcard[0])))) ? 1 : 0;
        return (on && hasBus(draft, MACHINE_BUS_PCI)) ? 1 : 0;
    };
    voodoo.editable = [](const Draft &draft) { return !primaryIsVoodoo(draft) && hasBus(draft, MACHINE_BUS_PCI); };
    voodoo.help     = [](const Draft &draft) {
        if (primaryIsVoodoo(draft))
            return tr("The graphics card is a Voodoo of its own.");
        return hasBus(draft, MACHINE_BUS_PCI) ? tr("A second card that works beside the graphics card.") : tr("It needs a PCI slot.");
    };
    table.parts.add(voodoo);
    table.devices.insert(voodoo.key, [](const Draft &draft) {
        return DeviceRef { (number(draft, QStringLiteral("voodoo")) == 1) ? &voodoo_device : nullptr, 0 };
    });

    /* Monitor */
    Part monitor(QStringLiteral("monitor"), section, QStringLiteral("choice"), tr("Monitor"));
    monitor.apply     = Apply::Live;
    monitor.byDefault = 0;
    monitor.read      = [] { return video_grayscale; };
    monitor.write     = [&host](const QVariant &v) {
        const int value = v.toInt();
        liveChange(host, [value] { video_grayscale = value; }, redrawMonitors);
    };
    monitor.choices = [](const Draft &) {
        return Choices {
            { 0, tr("Colour VGA")    },
            { 1, tr("Grey VGA")      },
            { 2, tr("Amber monitor") },
            { 3, tr("Green monitor") },
            { 4, tr("White monitor") }
        };
    };
    monitor.help = [](const Draft &) { return tr("What the machine believes is plugged in."); };
    table.parts.add(monitor);

    /* More display cards */
    Part more(QStringLiteral("displays.more"), section, QStringLiteral("fold"), tr("More display cards"));
    more.help  = [](const Draft &) { return tr("Only the ones this board can hold are listed."); };
    more.shown = [](const Draft &draft) {
        return hasBus(draft, MACHINE_BUS_PCI) || supports8514(draft) || supportsXga(draft) || supportsDa2(draft);
    };
    table.parts.add(more);

    addAddOn(
        table, section, QStringLiteral("powervr"), tr("PowerVR PCX1 or PCX2"), tr("Another add-on 3D card. It can sit beside a Voodoo."), &powervr_enabled,
        [](const Draft &draft) { return hasBus(draft, MACHINE_BUS_PCI); },
        [](const Draft &) { return &powervr_pcx_device; });
    addAddOn(
        table, section, QStringLiteral("ibm8514"), tr("IBM 8514/A"), QString(), &ibm8514_standalone_enabled, supports8514,
        [](const Draft &draft) { return hasBus(draft, MACHINE_BUS_MCA) ? &ibm8514_mca_device : &gen8514_isa_device; });
    addAddOn(
        table, section, QStringLiteral("xga"), tr("IBM XGA"), QString(), &xga_standalone_enabled, supportsXga,
        [](const Draft &) { return &xga_device; });
    addAddOn(
        table, section, QStringLiteral("da2"), tr("IBM PS/55 display adapter"), QString(), &da2_standalone_enabled, supportsDa2,
        [](const Draft &) { return &ps55da2_device; });

    /* Monitor details */
    Part details(QStringLiteral("monitor.more"), section, QStringLiteral("fold"), tr("Monitor details"));
    table.parts.add(details);

    Part greys(QStringLiteral("monitor.greys"), section, QStringLiteral("choice"), tr("Grey shades"));
    greys.fold      = details.key;
    greys.apply     = Apply::Live;
    greys.byDefault = 0;
    greys.read      = [] { return video_graytype; };
    greys.write     = [&host](const QVariant &v) {
        const int value = v.toInt();
        liveChange(host, [value] { video_graytype = value; }, redrawMonitors);
    };
    greys.choices = [](const Draft &) {
        return Choices {
            { 0, tr("Standard TV weighting") },
            { 1, tr("HDTV weighting")        },
            { 2, tr("Plain average")         }
        };
    };
    greys.help = [](const Draft &) { return tr("How colours become grey on a mono monitor."); };
    table.parts.add(greys);

    Part edid(QStringLiteral("monitor.edid"), section, QStringLiteral("choice"), tr("Monitor identity"));
    edid.fold      = details.key;
    edid.byDefault = 0;
    edid.read      = [] { return monitor_edid ? 1 : 0; };
    edid.write     = [](const QVariant &v) { monitor_edid = v.toInt() ? 1 : 0; };
    edid.choices   = [](const Draft &) {
        return Choices {
              { 0, tr("Standard")    },
              { 1, tr("From a file") }
        };
    };
    edid.help   = [](const Draft &) { return tr("What the monitor reports about itself (EDID)."); };
    edid.extras = [](const Draft &) { return QVariantMap {
                                          { QStringLiteral("links"), QVariantList { button(QStringLiteral("export"), tr("Export…")) } }
 }; };
    table.parts.add(edid);
    table.actions.insert(edid.key, [&host](const QString &action) -> Form * {
        return (action == QLatin1String("export")) ? edidForm(host) : nullptr;
    });

    /* The file is checked as it is chosen; a bad one leaves the last good
       one, as the old dialog did */
    auto edidGood    = std::make_shared<QString>(QString::fromUtf8(monitor_edid_path));
    auto edidRefused = std::make_shared<QString>();
    Part edidFile(QStringLiteral("monitor.edid.file"), section, QStringLiteral("file"), tr("EDID file"));
    edidFile.fold      = details.key;
    edidFile.byDefault = QString();
    edidFile.read      = [] { return QString::fromUtf8(monitor_edid_path); };
    edidFile.write     = [](const QVariant &v) { copyText(monitor_edid_path, v.toString()); };
    edidFile.shown     = [](const Draft &draft) { return number(draft, QStringLiteral("monitor.edid")) == 1; };
    edidFile.fit       = [&host, edidGood, edidRefused](const Draft &, const QVariant &wish) -> QVariant {
        const QString path = wish.toString();
        if (path.isEmpty() || (path == *edidGood))
            return path;
        if (path == *edidRefused)
            return *edidGood;
        uint8_t      buffer[384] = {};
        QByteArray   bytes       = path.toUtf8();
        const size_t size        = ddc_load_edid(bytes.data(), buffer, sizeof(buffer));
        if ((size == 0) || (size > 256)) {
            *edidRefused = path;
            host.fail((size == 0) ? tr("EDID file \"%1\" is invalid.").arg(path) : tr("EDID file \"%1\" is too large.").arg(path));
            return *edidGood;
        }
        *edidGood = path;
        return path;
    };
    edidFile.extras = [](const Draft &) {
        return QVariantMap {
            { QStringLiteral("filters"), QStringList { tr("EDID (*.bin *.dat *.edid *.txt)"), tr("All files (*)") } },
            { QStringLiteral("mode"),    QStringLiteral("open")                                                     }
        };
    };
    table.parts.add(edidFile);

    addMonitorCheck(table, host, section, QStringLiteral("monitor.border"), tr("Show the border"), tr("The overscan area around the picture."), &enable_overscan);
    addMonitorCheck(table, host, section, QStringLiteral("monitor.inverted"), tr("Inverted picture"), tr("Light and dark swapped, like some mono VGA monitors."), &invert_display);
    addMonitorCheck(table, host, section, QStringLiteral("monitor.contrast"), tr("Adjust contrast on mono monitors"), QString(), &vid_cga_contrast);
    addMonitorCheck(table, host, section, QStringLiteral("monitor.undoubled"), tr("Leave low resolutions undoubled"), tr("Don't double pixels and lines in modes such as 320 × 200."), &disable_doubling);

    /* Video capture */
    Part capture(QStringLiteral("capture"), section, QStringLiteral("heading"), tr("Video capture"));
    capture.shown = [](const Draft &draft) { return hasBus(draft, MACHINE_BUS_PCI) || inputShown(draft); };
    table.parts.add(capture);

    Part card(QStringLiteral("capture.card"), section, QStringLiteral("choice"), tr("Video capture card"));
    card.byDefault = int(CAPTURE_CARD_NONE);
    card.read      = [] { return capture_card_type; };
    card.write     = [](const QVariant &v) { capture_card_type = v.toInt(); };
    card.choices   = [](const Draft &) {
        const DeviceList cards {
            [](int c) { return (c < CAPTURE_CARD_COUNT) ? capture_card_get_internal_name(c) : nullptr; },
            [](int c) { return capture_card_get_device(c); }
        };
        return deviceChoices(cards, nullptr, nullptr, false);
    };
    card.shown = [](const Draft &draft) { return hasBus(draft, MACHINE_BUS_PCI); };
    card.fit   = [choices = card.choices](const Draft &draft, const QVariant &wish) -> QVariant {
        return hasBus(draft, MACHINE_BUS_PCI) ? pick(choices(draft), wish, int(CAPTURE_CARD_NONE)) : QVariant(int(CAPTURE_CARD_NONE));
    };
    card.help = [](const Draft &draft) {
        const int c = captureCard(draft);
        return (c > CAPTURE_CARD_NONE) ? busHelp(capture_card_get_device(c)) : QString();
    };
    table.parts.add(card);
    table.devices.insert(card.key, [](const Draft &draft) {
        const int c = captureCard(draft);
        return DeviceRef { (c > CAPTURE_CARD_NONE) ? capture_card_get_device(c) : nullptr, 0 };
    });

    Part mode(QStringLiteral("capture.mode"), section, QStringLiteral("choice"), tr("What it sees"));
    mode.apply     = Apply::Live;
    mode.byDefault = int(VIDEO_INPUT_OFF);
    mode.read      = [] { return video_input_mode; };
    mode.write     = inputWrite(host, [](const QVariant &v) { video_input_mode = v.toInt(); });
    mode.choices   = [](const Draft &) {
        return Choices {
              { int(VIDEO_INPUT_OFF),     tr("Nothing")          },
              { int(VIDEO_INPUT_PATTERN), tr("A test pattern")   },
              { int(VIDEO_INPUT_IMAGE),   tr("A still image")    },
              { int(VIDEO_INPUT_FILE),    tr("A video file")     },
              { int(VIDEO_INPUT_RAW),     tr("A raw YUYV file")  },
              { int(VIDEO_INPUT_STREAM),  tr("A stream address") }
        };
    };
    mode.shown = inputShown;
    mode.help  = [](const Draft &) { return tr("The picture its video input receives, and TV tuners with it."); };
    table.parts.add(mode);

    Part image(QStringLiteral("capture.image"), section, QStringLiteral("file"), tr("Image file"));
    image.apply     = Apply::Live;
    image.byDefault = QString();
    image.read      = [] { return QString::fromUtf8(video_input_image); };
    image.write     = inputWrite(host, [](const QVariant &v) { copyText(video_input_image, v.toString()); });
    image.shown     = [](const Draft &draft) { return inputShown(draft) && (inputMode(draft) == VIDEO_INPUT_IMAGE); };
    image.extras    = [](const Draft &) {
        return QVariantMap {
               { QStringLiteral("filters"), QStringList { imageFilter(), tr("All files (*)") } }
        };
    };
    table.parts.add(image);

    Part file(QStringLiteral("capture.file"), section, QStringLiteral("file"), tr("Video file"));
    file.apply     = Apply::Live;
    file.byDefault = QString();
    file.read      = [] { return QString::fromUtf8(video_input_file); };
    file.write     = inputWrite(host, [](const QVariant &v) { copyText(video_input_file, v.toString()); });
    file.shown     = [](const Draft &draft) {
        return inputShown(draft) && ((inputMode(draft) == VIDEO_INPUT_FILE) || (inputMode(draft) == VIDEO_INPUT_RAW));
    };
    file.help = [](const Draft &draft) {
        return (inputMode(draft) == VIDEO_INPUT_RAW) ? QString() : tr("Played through FFmpeg, which Preferences, Advanced finds.");
    };
    file.extras = [](const Draft &draft) {
        const QString filter = (inputMode(draft) == VIDEO_INPUT_RAW) ? tr("Raw YUYV video (*.yuv *.raw)")
                                                                     : tr("Video files (*.mp4 *.mkv *.avi *.mov *.webm *.mpg *.mpeg *.m4v *.wmv *.ts *.gif)");
        return QVariantMap {
            { QStringLiteral("filters"), QStringList { filter, tr("All files (*)") } }
        };
    };
    table.parts.add(file);

    Part url(QStringLiteral("capture.url"), section, QStringLiteral("text"), tr("Stream address"));
    url.apply     = Apply::Live;
    url.byDefault = QString();
    url.read      = [] { return QString::fromUtf8(video_input_url); };
    url.write     = inputWrite(host, [](const QVariant &v) { copyText(video_input_url, v.toString()); });
    url.shown     = [](const Draft &draft) { return inputShown(draft) && (inputMode(draft) == VIDEO_INPUT_STREAM); };
    url.extras    = [](const Draft &) {
        return QVariantMap {
               { QStringLiteral("placeholder"), tr("http://, https:// or rtp://…") }
        };
    };
    table.parts.add(url);

    Part status(QStringLiteral("capture.status"), section, QStringLiteral("note"));
    status.label = [](const Draft &draft) { return inputProblem(draft); };
    status.shown = [](const Draft &draft) {
        return inputShown(draft) && (inputMode(draft) != VIDEO_INPUT_OFF) && !inputProblem(draft).isEmpty();
    };
    status.extras = [](const Draft &) {
        return QVariantMap {
            { QStringLiteral("warn"), true }
        };
    };
    table.parts.add(status);

    /* The stations use the standard's channel plan; the video input's own
       RF channel is only for when there are none */
    Part standard(QStringLiteral("capture.standard"), section, QStringLiteral("choice"), tr("Field standard"));
    standard.apply     = Apply::Live;
    standard.byDefault = int(VIDEO_INPUT_NTSC_M);
    standard.read      = [] { return video_input_standard; };
    standard.write     = inputWrite(host, [](const QVariant &v) { video_input_standard = v.toInt(); });
    standard.choices   = [](const Draft &) {
        Choices choices;
        for (const auto &entry : standards) {
            const double rate = video_input_standard_is_50hz(entry.standard) ? 50.0 : 59.94;
            choices.append({ entry.standard, tr("%1 (%L2 fields/s)").arg(standardName(entry.standard)).arg(rate) });
        }
        return choices;
    };
    standard.shown = [](const Draft &draft) { return inputShown(draft) && ((inputMode(draft) != VIDEO_INPUT_OFF) || hasStations(draft)); };
    table.parts.add(standard);

    Part channel(QStringLiteral("capture.channel"), section, QStringLiteral("choice"), tr("RF channel"));
    channel.apply = Apply::Live;
    channel.read  = [] { return video_input_rf_channel_for(video_input_standard, video_input_rf_channel); };
    channel.write = [&host](const QVariant &v) {
        /* 0 for the plan's own, so another standard keeps its own; the
           tuners read it as they go, with no new source */
        const int plan  = standardOf(host.draft());
        const int value = (v.toInt() == video_input_rf_plan(plan)->def) ? 0 : v.toInt();
        liveChange(host, [value] {
            video_input_rf_channel = value;
            video_input_configured = 1;
        });
    };
    channel.choices = [](const Draft &draft) { return channelChoices(standardOf(draft)); };
    channel.fit     = [](const Draft &draft, const QVariant &wish) -> QVariant { return video_input_rf_channel_for(standardOf(draft), wish.toInt()); };
    channel.shown   = [](const Draft &draft) { return inputShown(draft) && (inputMode(draft) != VIDEO_INPUT_OFF) && !hasStations(draft); };
    channel.help    = [](const Draft &) {
        return tr("The channel a tuner finds this picture on, as a video recorder would send it, when no TV stations are set up.");
    };
    table.parts.add(channel);

    Part stations(QStringLiteral("capture.stations"), section, QStringLiteral("summary"), tr("TV stations"));
    stations.apply     = Apply::Live;
    stations.byDefault = QVariantList();
    stations.read      = [] { return tvStationsNow(); };
    stations.write     = [&host](const QVariant &v) {
        const QVariantList list = v.toList();
        liveChange(host, [list] { writeTvStations(list); }, tv_station_apply);
    };
    stations.shown = inputShown;
    stations.help  = [](const Draft &draft) {
        const int n = int(draft.value(QStringLiteral("capture.stations")).toList().size());
        return n ? tr("%n station(s).", n) : tr("None. Tuners receive the video input on its RF channel.");
    };
    stations.extras = [](const Draft &) { return actionsOf(QStringLiteral("edit"), tr("TV stations…")); };
    table.parts.add(stations);
    table.actions.insert(stations.key, [&host](const QString &) -> Form * { return tvStationsForm(host); });
}

void
addSound(Table &table, Host &host)
{
    const QString section = QStringLiteral("sound");
    table.section(section, tr("Sound"));
    const auto available = remembered(sound_card_available);

    int stored = 0;
    for (int i = 0; i < SOUND_CARD_MAX; i++) {
        if (sound_card_current[i] > 0)
            stored = i + 1;
    }
    const Slots cards { QStringLiteral("sound.add"), QStringLiteral("sound.%1"), SOUND_CARD_MAX };

    for (int i = 0; i < SOUND_CARD_MAX; i++) {
        const std::function<Choices(const Draft &)> choices = [available, i](const Draft &draft) {
            const int  m        = machineOf(draft);
            const bool internal = (i == 0) && (machine_has_flags(m, MACHINE_SOUND) > 0);
            Choices    list     = deviceChoices(
                soundCards(),
                [available, internal](int c) { return ((c != SOUND_INTERNAL) || internal) && available(c); },
                [m](int c) { return device_is_valid(sound_card_getdevice(c), m) > 0; });
            if (internal)
                nameInternal(list, machine_get_snd_device(m));
            return list;
        };
        Part part(cards.key(i), section, QStringLiteral("choice"), i ? tr("Sound card %1").arg(i + 1) : tr("Sound card"));
        part.byDefault = int(SOUND_NONE);
        part.read      = [i] { return sound_card_current[i]; };
        part.write     = [i](const QVariant &v) { sound_card_current[i] = v.toInt(); };
        part.choices   = choices;
        part.shown     = [cards, i](const Draft &draft) { return cards.shown(draft, i); };
        part.fit       = [cards, choices, i](const Draft &draft, const QVariant &wish) -> QVariant {
            if (i >= cards.count(draft))
                return int(SOUND_NONE);
            return pick(choices(draft), wish, int(SOUND_NONE));
        };
        part.help = [cards, i](const Draft &draft) {
            const int c = std::max(0, number(draft, cards.key(i)));
            return slotHelp(sound_card_getdevice(c), c);
        };
        part.extras = [i](const Draft &) {
            QVariantMap extras = fitNote();
            if (i > 0)
                extras.insert(QStringLiteral("removable"), true);
            return extras;
        };
        table.parts.add(part);
        table.devices.insert(part.key, [cards, i](const Draft &draft) {
            const int c = std::max(0, number(draft, cards.key(i)));
            if ((c == SOUND_INTERNAL) && (i == 0))
                return DeviceRef { machine_get_snd_device(machineOf(draft)), 0 };
            return DeviceRef { (c > SOUND_INTERNAL) ? sound_card_getdevice(c) : nullptr, i + 1 };
        });
        if (i > 0) {
            table.actions.insert(part.key, [&host, cards, i](const QString &action) -> Form * {
                return (action == QLatin1String("remove")) ? cards.remove(host, i) : nullptr;
            });
        }
    }
    addSlotButton(table, host, cards, section, tr("Add a sound card"), stored);

    Part fm(QStringLiteral("sound.fm"), section, QStringLiteral("choice"), tr("FM synth"));
    fm.byDefault = 0;
    fm.read      = [] { return (fm_driver == FM_DRV_YMFM) ? 1 : 0; };
    fm.write     = [](const QVariant &v) { fm_driver = v.toInt() ? FM_DRV_YMFM : FM_DRV_NUKED; };
    fm.choices   = [](const Draft &) {
        return Choices {
              { 0, tr("Nuked OPL, most exact") },
              { 1, tr("YMFM, lighter")         }
        };
    };
    fm.help = [](const Draft &) { return tr("How the FM music chip is emulated. YMFM is lighter."); };
    table.parts.add(fm);

    const auto outAvailable = remembered(midi_out_device_available);
    Part       out(QStringLiteral("midi.out"), section, QStringLiteral("choice"), tr("MIDI out"));
    out.apply     = Apply::Live;
    out.byDefault = 0;
    out.read      = [] { return midi_output_device_current; };
    out.write     = [&host](const QVariant &v) {
        const int value = v.toInt();
        liveChange(host, [value] { midi_output_device_current = value; }, midi_config_changed);
    };
    out.choices = [outAvailable](const Draft &) { return deviceChoices(midiOuts(), outAvailable, nullptr, false); };
    out.help    = [](const Draft &) { return tr("Where the machine's MIDI music goes."); };
    table.parts.add(out);
    table.devices.insert(out.key, [](const Draft &draft) {
        return DeviceRef { midi_out_device_getdevice(std::max(0, number(draft, QStringLiteral("midi.out")))), 0 };
    });

    const auto inAvailable = remembered(midi_in_device_available);
    Part       in(QStringLiteral("midi.in"), section, QStringLiteral("choice"), tr("MIDI in"));
    in.apply     = Apply::Live;
    in.byDefault = 0;
    in.read      = [] { return midi_input_device_current; };
    in.write     = [&host](const QVariant &v) {
        const int value = v.toInt();
        liveChange(host, [value] { midi_input_device_current = value; }, midi_config_changed);
    };
    in.choices = [inAvailable](const Draft &) { return deviceChoices(midiIns(), inAvailable, nullptr, false); };
    in.help    = [](const Draft &) { return tr("A MIDI keyboard or other source on this computer."); };
    table.parts.add(in);
    table.devices.insert(in.key, [](const Draft &draft) {
        return DeviceRef { midi_in_device_getdevice(std::max(0, number(draft, QStringLiteral("midi.in")))), 0 };
    });

    Part mpu(QStringLiteral("mpu401"), section, QStringLiteral("check"), tr("Separate MIDI port"));
    mpu.byDefault = false;
    mpu.read      = [] { return mpu401_standalone_enable != 0; };
    mpu.write     = [](const QVariant &v) { mpu401_standalone_enable = v.toBool() ? 1 : 0; };
    mpu.fit       = [](const Draft &draft, const QVariant &wish) -> QVariant { return mpuAllowed(draft) && wish.toBool(); };
    mpu.editable  = [](const Draft &draft) { return mpuAllowed(draft) && mpuBus(draft); };
    mpu.help      = [](const Draft &) { return tr("A standalone MPU-401, apart from the sound card."); };
    table.parts.add(mpu);
    table.devices.insert(mpu.key, [](const Draft &draft) {
        if (!draft.value(QStringLiteral("mpu401")).toBool())
            return DeviceRef {};
        if (hasBus(draft, MACHINE_PC98))
            return DeviceRef { &mpu401_pc98_device, 0 };
        return DeviceRef { hasBus(draft, MACHINE_BUS_MCA) ? &mpu401_mca_device : &mpu401_device, 0 };
    });

    /* Recording: the input opens again with each change, as in the old
       dialog */
    Part input(QStringLiteral("sound.input"), section, QStringLiteral("check"), tr("Sound in"));
    input.apply     = Apply::Live;
    input.byDefault = false;
    input.read      = [] { return sound_input_enabled > 0; };
    input.write     = [&host](const QVariant &v) {
        const int on = v.toBool() ? 1 : 0;
        liveChange(host, [on] { sound_input_enabled = on; }, sound_reopen_input);
    };
    input.editable = soundHasInput;
    input.help     = [](const Draft &draft) {
        return soundHasInput(draft) ? tr("Lets the machine record from a microphone or line-in.") : tr("No sound card here can record.");
    };
    table.parts.add(input);

    /* The backend lists its devices once per page */
    auto devices = std::make_shared<std::optional<QStringList>>();
    Part from(QStringLiteral("sound.input.device"), section, QStringLiteral("choice"), tr("Record from"));
    from.apply     = Apply::Live;
    from.byDefault = QString();
    from.read      = [] { return QString::fromUtf8(sound_input_dev_name); };
    from.write     = [&host](const QVariant &v) {
        const QString name = v.toString();
        liveChange(host, [name] { copyText(sound_input_dev_name, name); }, sound_reopen_input);
    };
    from.choices = [devices](const Draft &) {
        if (!*devices) {
            QStringList names;
            for (const char *dev = sound_backend_get_input_devices_of(sound_backend_current); dev && *dev; dev += strlen(dev) + 1)
                names << QString::fromUtf8(dev);
            *devices = names;
        }
        Choices choices {
            { QString(), tr("The system's input") }
        };
        for (const QString &name : **devices)
            choices.append({ name, name });
        const QString current = QString::fromUtf8(sound_input_dev_name);
        if (!current.isEmpty() && !(*devices)->contains(current))
            choices.append({ current, tr("%1 (not detected)").arg(current) });
        return choices;
    };
    from.editable = inputOn;
    table.parts.add(from);

    Part rate(QStringLiteral("sound.input.rate"), section, QStringLiteral("choice"), tr("Recording quality"));
    rate.apply     = Apply::Live;
    rate.byDefault = FREQ_44100;
    rate.read      = [] { return sb_input_rate; };
    rate.write     = [&host](const QVariant &v) {
        const int value = (v.toInt() == FREQ_48000) ? FREQ_48000 : FREQ_44100;
        liveChange(host, [value] { sb_input_rate = value; }, sound_reopen_input);
    };
    rate.choices = [](const Draft &) {
        return Choices {
            { FREQ_44100, tr("%L1 Hz").arg(FREQ_44100) },
            { FREQ_48000, tr("%L1 Hz").arg(FREQ_48000) }
        };
    };
    rate.editable = inputOn;
    rate.help     = [](const Draft &) { return tr("44,100 Hz divides evenly into the rates Sound Blasters record at."); };
    table.parts.add(rate);

    Part radio(QStringLiteral("sound.fmradio"), section, QStringLiteral("summary"), tr("FM radio stations"));
    radio.apply     = Apply::Live;
    radio.byDefault = QVariantList();
    radio.read      = [] { return fmStationsNow(); };
    radio.write     = [&host](const QVariant &v) {
        const QVariantList list = v.toList();
        liveChange(host, [list] { writeFmStations(list); }, fm_radio_apply);
    };
    radio.help = [](const Draft &draft) {
        const int n = int(draft.value(QStringLiteral("sound.fmradio")).toList().size());
        return n ? tr("For a radio tuner card. %n station(s).", n) : tr("For a radio tuner card. None yet.");
    };
    radio.extras = [](const Draft &) { return actionsOf(QStringLiteral("edit"), tr("FM radio…")); };
    table.parts.add(radio);
    table.actions.insert(radio.key, [&host](const QString &) -> Form * { return fmRadioForm(host); });
}

void
addNetwork(Table &table, Host &host)
{
    const QString section = QStringLiteral("network");
    table.section(section, tr("Network"));
    const auto available = remembered(network_card_available);

    int stored = 0;
    for (int i = 0; i < NET_CARD_MAX; i++) {
        if (net_cards_conf[i].device_num > 0)
            stored = i + 1;
    }
    const Slots cards { QStringLiteral("net.add"), QStringLiteral("net.%1.card"), NET_CARD_MAX };

    for (int i = 0; i < NET_CARD_MAX; i++) {
        const auto cardOf  = [i](const Draft &draft) { return std::max(0, number(draft, netKey(i, "card"))); };
        const auto plugged = [cards, cardOf, i](const Draft &draft) { return cards.shown(draft, i) && (cardOf(draft) > 0); };
        const auto write   = [&host, i](const QVariant &) { writeNetwork(i, host.draft()); };

        Part heading(netKey(i, "heading"), section, QStringLiteral("heading"), tr("Card %1").arg(i + 1));
        heading.shown = [cards, i](const Draft &draft) { return cards.shown(draft, i) && (cards.count(draft) > 1); };
        table.parts.add(heading);

        const std::function<Choices(const Draft &)> choices = [available, i](const Draft &draft) {
            const int  m        = machineOf(draft);
            const bool internal = ownNics(m) & (1 << i);
            Choices    list     = deviceChoices(
                networkCards(),
                [available, internal](int c) { return ((c != NET_INTERNAL) || internal) && available(c); },
                [m](int c) { return device_is_valid(network_card_getdevice(c), m) > 0; });
            if (internal)
                nameInternal(list, machine_get_net_device(m));
            return list;
        };
        Part card(cards.key(i), section, QStringLiteral("choice"), tr("Network card"));
        card.byDefault = int(NET_NONE);
        card.read      = [i] { return int(net_cards_conf[i].device_num); };
        card.write     = write;
        card.choices   = choices;
        card.shown     = [cards, i](const Draft &draft) { return cards.shown(draft, i); };
        card.fit       = [cards, choices, i](const Draft &draft, const QVariant &wish) -> QVariant {
            if (i >= cards.count(draft))
                return int(NET_NONE);
            return pick(choices(draft), wish, int(NET_NONE));
        };
        card.help = [cardOf](const Draft &draft) {
            const int c = cardOf(draft);
            return slotHelp(network_card_getdevice(c), c);
        };
        card.extras = [i](const Draft &) {
            QVariantMap extras = fitNote();
            if (i > 0)
                extras.insert(QStringLiteral("removable"), true);
            return extras;
        };
        table.parts.add(card);
        table.devices.insert(card.key, [cardOf, i](const Draft &draft) {
            const int c = cardOf(draft);
            const int m = machineOf(draft);
            if (c == NET_INTERNAL) {
                /* The first own card keeps instance 0 unless there is a
                   second, as the old dialog had them */
                const int instance = (i == 0) ? (machine_has_flags_64(m, MACHINE_NIC_SEC) ? 1 : 0) : i + 1;
                return DeviceRef { machine_get_net_device(m), instance };
            }
            return DeviceRef { (c > NET_INTERNAL) ? network_card_getdevice(c) : nullptr, i + 1 };
        });
        if (i > 0) {
            table.actions.insert(card.key, [&host, cards, i](const QString &action) -> Form * {
                return (action == QLatin1String("remove")) ? cards.remove(host, i) : nullptr;
            });
        }

        Part type(netKey(i, "type"), section, QStringLiteral("choice"), tr("Connection"));
        type.byDefault = NET_TYPE_NONE;
        type.read      = [i] {
            const int value = net_cards_conf[i].net_type;
#ifdef ENABLE_NET_NRSWITCH
            if (value == NET_TYPE_NRSWITCH)
                return int(NET_TYPE_NLSWITCH);
#endif
            return value;
        };
        type.write   = write;
        type.choices = [](const Draft &) {
            Choices choices {
                { NET_TYPE_NONE,  tr("Not connected")             },
                { NET_TYPE_SLIRP, tr("Shared with this computer") }
            };
            if (network_ndev > 1)
                choices.append({ NET_TYPE_PCAP, tr("Bridged to one of this computer's adapters") });
#ifdef HAS_VDE
            if (network_devmap.has_vde)
                choices.append({ NET_TYPE_VDE, tr("A VDE switch") });
#endif
#ifdef HAS_TAP
            if (network_devmap.has_tap)
                choices.append({ NET_TYPE_TAP, tr("A TAP bridge") });
#endif
            choices.append({ NET_TYPE_NLSWITCH, tr("A private network") });
            return choices;
        };
        type.shown = plugged;
        type.help  = [i](const Draft &draft) { return connectionHelp(connectionOf(draft, i)); };
        table.parts.add(type);

        Part adapter(netKey(i, "adapter"), section, QStringLiteral("choice"), tr("Adapter"));
        adapter.byDefault = QString();
        adapter.read      = [i] { return (net_cards_conf[i].net_type == NET_TYPE_PCAP) ? QString::fromUtf8(net_cards_conf[i].host_dev_name) : QString(); };
        adapter.write     = write;
        adapter.choices   = [](const Draft &) {
            Choices choices;
            for (int c = 0; c < network_ndev; c++)
                choices.append({ QString::fromUtf8(network_devs[c].device), trName(network_devs[c].description) });
            return choices;
        };
        adapter.fit = [adapters = adapter.choices, i](const Draft &draft, const QVariant &wish) -> QVariant {
            if (connectionOf(draft, i) != NET_TYPE_PCAP)
                return QString();
            return pick(adapters(draft), wish, QString());
        };
        adapter.shown = [plugged, i](const Draft &draft) { return plugged(draft) && (connectionOf(draft, i) == NET_TYPE_PCAP); };
        table.parts.add(adapter);

#ifdef HAS_VDE
        Part socket(netKey(i, "socket"), section, QStringLiteral("text"), tr("Socket"));
        socket.byDefault = QString();
        socket.read      = [i] { return (net_cards_conf[i].net_type == NET_TYPE_VDE) ? QString::fromUtf8(net_cards_conf[i].host_dev_name) : QString(); };
        socket.write     = write;
        socket.fit       = [i](const Draft &draft, const QVariant &wish) -> QVariant { return (connectionOf(draft, i) == NET_TYPE_VDE) ? wish.toString() : QString(); };
        socket.shown     = [plugged, i](const Draft &draft) { return plugged(draft) && (connectionOf(draft, i) == NET_TYPE_VDE); };
        socket.help      = [](const Draft &) { return tr("The switch's control socket."); };
        table.parts.add(socket);
#endif

#ifdef HAS_TAP
        Part bridge(netKey(i, "bridge"), section, QStringLiteral("text"), tr("Bridge device"));
        bridge.byDefault = QString();
        bridge.read      = [i] { return (net_cards_conf[i].net_type == NET_TYPE_TAP) ? QString::fromUtf8(net_cards_conf[i].host_dev_name) : QString(); };
        bridge.write     = write;
        bridge.fit       = [i](const Draft &draft, const QVariant &wish) -> QVariant { return (connectionOf(draft, i) == NET_TYPE_TAP) ? wish.toString() : QString(); };
        bridge.shown     = [plugged, i](const Draft &draft) { return plugged(draft) && (connectionOf(draft, i) == NET_TYPE_TAP); };
        table.parts.add(bridge);
#endif

        Part secret(netKey(i, "secret"), section, QStringLiteral("text"), tr("Shared secret"));
        secret.byDefault = QString();
        secret.read      = [i] {
            const int value = net_cards_conf[i].net_type;
            return ((value == NET_TYPE_NLSWITCH) || (value == NET_TYPE_NRSWITCH)) ? QString::fromUtf8(net_cards_conf[i].secret) : QString();
        };
        secret.write = write;
        secret.fit   = [i](const Draft &draft, const QVariant &wish) -> QVariant { return switched(draft, i) ? wish.toString() : QString(); };
        secret.shown = [plugged, i](const Draft &draft) { return plugged(draft) && switched(draft, i); };
        table.parts.add(secret);

#ifdef ENABLE_NET_NRSWITCH
        Part relay(netKey(i, "relay"), section, QStringLiteral("text"), tr("Relay address"));
        relay.byDefault = QString();
        relay.read      = [i] { return (net_cards_conf[i].net_type == NET_TYPE_NRSWITCH) ? QString::fromUtf8(net_cards_conf[i].nrs_hostname) : QString(); };
        relay.write     = write;
        relay.fit       = [i](const Draft &draft, const QVariant &wish) -> QVariant { return switched(draft, i) ? wish.toString() : QString(); };
        relay.shown     = [plugged, i](const Draft &draft) { return plugged(draft) && switched(draft, i); };
        relay.help      = [](const Draft &) { return tr("The host name of the computer that passes the traffic on, when the machines are on different computers."); };
        relay.extras    = [](const Draft &) {
            return QVariantMap {
                   { QStringLiteral("placeholder"), tr("This computer") }
            };
        };
        table.parts.add(relay);
#endif

        /* A hub on this computer only: a relay has no such setting */
        const auto local = [i](const Draft &draft) {
#ifdef ENABLE_NET_NRSWITCH
            return switched(draft, i) && draft.value(netKey(i, "relay")).toString().isEmpty();
#else
            return switched(draft, i);
#endif
        };
        Part hub(netKey(i, "hub"), section, QStringLiteral("check"), tr("Behave like a hub"));
        hub.byDefault = false;
        hub.read      = [i] { return (net_cards_conf[i].net_type == NET_TYPE_NLSWITCH) && net_cards_conf[i].promisc_mode; };
        hub.write     = write;
        hub.fit       = [local](const Draft &draft, const QVariant &wish) -> QVariant { return local(draft) && wish.toBool(); };
        hub.shown     = [plugged, local](const Draft &draft) { return plugged(draft) && local(draft); };
        hub.help      = [](const Draft &) { return tr("Every machine sees all the traffic, as on a shared cable."); };
        table.parts.add(hub);

        Part frames(netKey(i, "frames"), section, QStringLiteral("check"), tr("Old-style frames"));
        frames.byDefault = false;
        frames.read      = [i] { return net_cards_conf[i].slirp_8023_rx != 0; };
        frames.write     = write;
        frames.fit       = [i](const Draft &draft, const QVariant &wish) -> QVariant { return (connectionOf(draft, i) == NET_TYPE_SLIRP) && wish.toBool(); };
        frames.shown     = [plugged, cardOf, i](const Draft &draft) {
            return plugged(draft) && (connectionOf(draft, i) == NET_TYPE_SLIRP) && ethernet(cardOf(draft));
        };
        frames.help = [](const Draft &) { return tr("Receive IPv4 and ARP as 802.3 LLC/SNAP. For some very old network software."); };
        table.parts.add(frames);

        Part forwarding(netKey(i, "forwarding"), section, QStringLiteral("summary"), tr("Port forwarding"));
        forwarding.byDefault = QVariantList();
        forwarding.read      = [i] { return forwardingNow(i); };
        forwarding.write     = [i](const QVariant &v) { writeForwarding(i, v.toList()); };
        forwarding.shown     = [plugged, i](const Draft &draft) { return plugged(draft) && (connectionOf(draft, i) == NET_TYPE_SLIRP); };
        forwarding.help      = [key = forwarding.key](const Draft &draft) {
            const int n = int(draft.value(key).toList().size());
            return n ? tr("%n port(s) of this computer lead into the machine.", n) : tr("No ports of this computer lead into the machine.");
        };
        forwarding.extras = [](const Draft &) { return actionsOf(QStringLiteral("edit"), tr("Port forwarding…")); };
        table.parts.add(forwarding);
        table.actions.insert(forwarding.key, [&host, i](const QString &) -> Form * { return forwardingForm(host, i); });
    }
    addSlotButton(table, host, cards, section, tr("Add a network card"), stored);
}

}
