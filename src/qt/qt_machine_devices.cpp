/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineDevices, the running machine's devices for the device
 *          strip, over the drive descriptors and the emulator's state.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_devices.hpp"

#include "qt_machine_bootdisk.hpp"
#include "qt_machine_devicemenus.hpp"
#include "qt_machine_drives.hpp"
#include "qt_machine_sound.hpp"
#include "qt_media_archives.hpp"
#include "qt_quick_phrases.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/board_led.h>
#include <86box/hdd.h>
#include <86box/hdc.h>
#include <86box/indicator.h>
#include <86box/keyboard.h>
#include <86box/machine.h>
#include <86box/network.h>
#include <86box/pcmcia.h>
#include <86box/plat.h>
#include <86box/scsi.h>
#include <86box/video.h>
#include <86box/cpu_events.h>
}

namespace {

/* The lights are read this often while the strip is shown, as the widget
   status bar did */
constexpr int LightsInterval = 75;

struct HardDiskBus {
    int         bus;
    const char *name;
};

const HardDiskBus hardDiskBuses[] = {
    { HDD_BUS_MFM,   "MFM"   },
    { HDD_BUS_SASI,  "SASI"  },
    { HDD_BUS_ESDI,  "ESDI"  },
    { HDD_BUS_XTA,   "XTA"   },
    { HDD_BUS_IDE,   "IDE"   },
    { HDD_BUS_ATAPI, "ATAPI" },
    { HDD_BUS_SCSI,  "SCSI"  },
};

/* The keyboard's lights in the strip's order, each with its place in
   keyboard_get_states' answer */
struct KeyLight {
    int         state;
    const char *name;
};

const KeyLight keyLights[] = {
    { 1, QT_TRANSLATE_NOOP("MachineDevices", "Num")    },
    { 0, QT_TRANSLATE_NOOP("MachineDevices", "Caps")   },
    { 2, QT_TRANSLATE_NOOP("MachineDevices", "Scroll") },
    { 3, QT_TRANSLATE_NOOP("MachineDevices", "Kana")   },
};

/* Whether the keyboard has a Kana lock, as the widget window had it */
bool
hasKanaLock()
{
    if (machine_get_kbd_device(machine) == &keyboard_ax_device)
        return true;
    return machine_has_bus(machine, MACHINE_BUS_PS2_PORTS | MACHINE_BUS_AT_KBD) && (keyboard_type == KEYBOARD_TYPE_AX);
}

uint32_t
readIndicator(int kind, int index, bool take)
{
    return take ? indicator_take(indicator_kind_t(kind), index, IND_ACCESS) : indicator_get(indicator_kind_t(kind), index);
}

bool
busShown(int bus)
{
    bool hasDisk = false;
    for (int i = 0; i < HDD_NUM; i++)
        hasDisk = hasDisk || (hdd[i].bus_type == bus);
    if (!hasDisk)
        return false;

    const QString hdc = QString::fromUtf8(hdc_get_internal_name(hdc_current[0]));
    switch (bus) {
        case HDD_BUS_MFM:
            return machine_has_flags(machine, MACHINE_MFM) || hdc.startsWith(QStringLiteral("st506"));
        case HDD_BUS_SASI:
            {
                bus_owner_t owner;
                return hdc_plan(&owner, HDD_BUS_SASI, machine, hdc_current);
            }
        case HDD_BUS_ESDI:
            return machine_has_flags(machine, MACHINE_ESDI) || hdc.startsWith(QStringLiteral("esdi"));
        case HDD_BUS_XTA:
            return machine_has_flags(machine, MACHINE_XTA) || hdc.startsWith(QStringLiteral("xta"));
        case HDD_BUS_IDE:
        case HDD_BUS_ATAPI:
            return machine_has_flags(machine, MACHINE_IDE_QUAD) || other_ide_present || hdc.startsWith(QStringLiteral("xtide"))
                || hdc.startsWith(QStringLiteral("jride")) || hdc.startsWith(QStringLiteral("mcide")) || hdc.startsWith(QStringLiteral("ide"));
        case HDD_BUS_SCSI:
            return true;
        default:
            return false;
    }
}

/* A network card's connection, by the old menu's names */
QString
connectionName(int type)
{
    switch (type) {
        case NET_TYPE_SLIRP:
            return QStringLiteral("SLiRP");
        case NET_TYPE_PCAP:
            return QStringLiteral("PCAP");
        case NET_TYPE_VDE:
            return QStringLiteral("VDE");
        case NET_TYPE_TAP:
            return QStringLiteral("TAP");
        case NET_TYPE_NLSWITCH:
            return MachineDevices::tr("Local Switch");
        case NET_TYPE_NRSWITCH:
            return MachineDevices::tr("Remote Switch");
        default:
            return MachineDevices::tr("Null Driver");
    }
}

/* Where a disk sits on its bus, as the old status bar wrote it: channel
   and drive, SCSI ID and LUN, or the SASI unit */
QString
diskPlace(const hard_disk_t &disk)
{
    switch (disk.bus_type) {
        case HDD_BUS_SCSI:
            return QStringLiteral("%1:%2").arg(disk.channel >> 4).arg(disk.channel & 15, 2, 10, QLatin1Char('0'));
        case HDD_BUS_SASI:
            return MachineDevices::tr("Unit %1").arg(disk.sasi_channel);
        default:
            return QStringLiteral("%1:%2").arg(disk.channel >> 1).arg(disk.channel & 1);
    }
}

/* The disks on a bus: each one's file, size, place and geometry, for the
   device list, and the old tooltip's lines for the tip */
struct BusDisks {
    QString detail;
    QString lines;
};

BusDisks
busDisks(int bus)
{
    QStringList details;
    QString     lines;
    for (int i = 0; i < HDD_NUM; i++) {
        const hard_disk_t &disk = hdd[i];
        if ((disk.bus_type != bus) || !disk.fn[0])
            continue;
        const QString size = DeviceMenus::diskSize(quint64(disk.tracks) * disk.hpc * disk.spt * 512);
        const QString file = QFileInfo(QString::fromUtf8(disk.fn)).fileName();
        const QString chs  = QStringLiteral("%1:%2:%3").arg(disk.tracks).arg(disk.hpc).arg(disk.spt);
        details.append(MachineDevices::tr("%1 · %2 · %3 · C:H:S %4").arg(file, size, diskPlace(disk), chs));
        lines += MachineDevices::tr("\n%1: %2 (C:H:S = %3, %4)").arg(diskPlace(disk), file, chs, size);
    }
    return { details.join(QStringLiteral(", ")), lines };
}

/* A light from flags that may be latched; a drive without a medium is empty */
int
lightOf(uint32_t flags)
{
    return DeviceMenus::light(flags);
}

QVariantMap
action(const QString &id, const QString &text, const QString &iconName = {})
{
    return DeviceMenus::entry(id, text, iconName);
}

/* Disk sets are kept in the machine's configuration, in a section of
   their own */
const char *const SetsSection = "Disk sets";

QString
readSetting(const QString &key)
{
    static char         none[]  = "";
    const ini_section_t section = ini_find_section(config_get_ini(), SetsSection);
    return section ? QString::fromUtf8(ini_section_get_string(section, key.toUtf8().constData(), none)) : QString();
}

void
writeSetting(const QString &key, const QString &value)
{
    const ini_section_t section = ini_find_or_create_section(config_get_ini(), SetsSection);
    if (value.isEmpty())
        ini_section_delete_var(section, key.toUtf8().constData());
    else
        ini_section_set_string(section, key.toUtf8().constData(), value.toUtf8().constData());
    ini_delete_section_if_empty(config_get_ini(), section);
}

/* An image's file in full, without wp://, for comparing two images */
QString
fullFile(const QString &image)
{
    const QString file = MediaHistory::fileOf(image);
    return file.isEmpty() ? file : QFileInfo(machineFile(file)).absoluteFilePath();
}

QStringList
filesOf(const QVariant &files)
{
    QStringList result;
    for (const QVariant &file : files.toList()) {
        const QString path = Devices::pathOf(file);
        if (!path.isEmpty())
            result.append(fullFile(path));
    }
    return result;
}

} // namespace

MachineDevices::MachineDevices(QObject *parent)
    : Devices(parent)
    , indicators(readIndicator)
    , machineSound(new MachineSound(this))
    , sets(readSetting, writeSetting)
{
    setSound(machineSound);
    lightTimer.setInterval(LightsInterval);
    connect(&lightTimer, &QTimer::timeout, this, &MachineDevices::readLights);
    /* The refresh rate is the frames the screen showed in the last second,
       once steady */
    rateTimer.setInterval(1000);
    connect(&rateTimer, &QTimer::timeout, this, [this] {
        if (refreshRate.take(monitors[0].mon_actualrenderedframes.load())) {
            for (int i = 0; i < sources.size(); i++) {
                if (sources[i].type == Source::Screen)
                    refreshRow(i);
            }
        }
        refreshPorts();
    });
    connect(machineSound, &Sound::mutedChanged, this, &MachineDevices::refreshSound);
    connect(&job, &ImageJob::progress, this, [this](qint64 done, qint64 maximum) {
        setMaking(true, (maximum > 0) ? qreal(done) / qreal(maximum) : -1, makingText());
    });
    connect(&job, &ImageJob::finished, this, &MachineDevices::madeImage);
    refresh();
}

void
MachineDevices::refresh()
{
    sources.clear();
    indicators.clear();
    showActivityAsSet(indicators);
    const QList<DriveKind> &kinds = driveKinds();
    for (int k = 0; k < kinds.size(); k++) {
        const QList<int> drives = kinds[k].present();
        for (int drive : drives)
            sources.append(Source { Source::DriveRow, k, drive, int(drives.size()) });
    }
    for (const HardDiskBus &bus : hardDiskBuses) {
        if (busShown(bus.bus))
            sources.append(Source { Source::Bus, bus.bus, bus.bus });
    }
    for (int i = 0; i < NET_CARD_MAX; i++) {
        if (network_dev_available(i))
            sources.append(Source { Source::Network, -1, i });
    }
    /* A network card in a PC Card socket, after the four */
    for (int s = 0; pcmcia_enabled && (s < PCMCIA_SOCKETS); s++) {
        if (pcmcia_card_is_network(pcmcia_card_type[s]))
            sources.append(Source { Source::Network, -1, NET_CARD_MAX + s });
    }
    sources.append(Source { Source::Sound });
    for (int i = 0; i < board_led_count(); i++)
        sources.append(Source { Source::Led, -1, i, board_led_count() });
    const int keys = hasKanaLock() ? 4 : 3;
    for (int k = 0; k < keys; k++)
        sources.append(Source { Source::Key, k, keyLights[k].state });
    if (cpu_use_dynarec)
        sources.append(Source { Source::Cpu });
    sources.append(Source { Source::Screen });

    QVariantList rows;
    for (Source &source : sources) {
        if ((source.type == Source::DriveRow) && (kinds[source.kind].indicator >= 0))
            source.light = indicators.watch(kinds[source.kind].indicator, source.index, kinds[source.kind].latched);
        else if (source.type == Source::Bus)
            source.light = indicators.watch(IND_HDD, source.index, true);
        else if (source.type == Source::Network)
            source.light = indicators.watch(IND_NETWORK, source.index, false);
        if (source.light >= 0)
            source.flags = indicators.flags(source.light);
        rows.append(rowOf(source));
    }
    setRows(rows);
    machineSound->refresh();
    checkStart();
}

/* Nothing to start from: no image in a drive that may start the machine
   and no hard disk that does. Read again as the strip is, and after each
   change made from it. The drive offered is the first of the kind
   offered first: a CD drive, else a floppy drive. */
void
MachineDevices::checkStart()
{
    const QList<DriveKind> &kinds   = driveKinds();
    int                     offered = -1;
    QString                 filled;
    for (int row = 0; row < sources.size(); row++) {
        const Source &source = sources[row];
        if ((source.type != Source::DriveRow) || (kinds[source.kind].starts == 0))
            continue;
        const DriveKind &kind = kinds[source.kind];
        if (!kind.image(source.index).isEmpty()) {
            if (filled.isEmpty())
                filled = kind.label(source.index, source.count);
        } else if ((offered < 0) || (kind.starts < kinds[sources[offered].kind].starts)) {
            offered = row;
        }
    }
    setStart((filled.isEmpty() && !hardDiskStarts()) ? offered : -1, filled);
}

QString
MachineDevices::imageFolder() const
{
    switch (open_dir_usr_path) {
        case 1:
            return QDir::cleanPath(QString::fromUtf8(usr_path));
        case 2:
            /* The machine runs in the folder the Library was started from */
            return QDir::currentPath();
        default:
            return lastFolder;
    }
}

void
MachineDevices::setSilenced(bool silenced)
{
    if (silenced == silent)
        return;

    silent = silenced;
    refreshSound();
}

void
MachineDevices::refreshSound()
{
    for (int i = 0; i < sources.size(); i++) {
        if (sources[i].type == Source::Sound)
            refreshRow(i);
    }
}

QVariantMap
MachineDevices::driveRow(const Source &source) const
{
    const DriveKind &kind  = driveKinds()[source.kind];
    const int        drive = source.index;
    const QString    image = kind.image(drive);
    const QString    file  = QFileInfo(MediaHistory::fileOf(image)).fileName();
    const QString    label = kind.label(drive, source.count);
    const QString    title = kind.title(drive, source.count);

    /* A port may hold a device or a card rather than an image */
    const DriveKind::Held held  = (image.isEmpty() && kind.contents) ? kind.contents(drive) : DriveKind::Held {};
    DeviceMenus::State    state = kind.state ? kind.state(drive) : DeviceMenus::State {};
    state.empty                 = image.isEmpty() && held.name.isEmpty();
    state.writeProtected        = !image.isEmpty() && kind.writeProtected(drive);
    state.history               = kind.history(drive).images();
    const QString detail        = file.isEmpty() ? held.name : file;
    const QString id            = QStringLiteral("%1:%2").arg(kind.id).arg(drive);
    QString       shown         = image.startsWith(QStringLiteral("ioctl://")) ? image.mid(8)
                      : image.isEmpty()                                        ? held.shown
                                                                               : stemOf(file);
    QString       tip           = tr("%1, %2").arg(title, detail.isEmpty() ? tr("empty") : detail);

    /* A set of disks shows which of them is in the drive */
    const DiskSets::Set set = sets.of(id);
    QVariantMap         diskSet;
    if (set.valid()) {
        const bool   in = !image.isEmpty() && (set.at >= 0) && (fullFile(image) == fullFile(set.images.at(set.at)));
        QVariantList disks;
        for (int disk = 0; disk < set.images.size(); disk++) {
            const QString state = ((disk < set.at) || ((disk == set.at) && !in)) ? QStringLiteral("done")
                : (disk == set.at)                                               ? QStringLiteral("in")
                : (disk == set.at + 1)                                           ? QStringLiteral("next")
                                                                                 : QString();
            disks.append(QVariantMap {
                { QStringLiteral("text"),  QFileInfo(set.images.at(disk)).fileName() },
                { QStringLiteral("file"),  set.images.at(disk)                       },
                { QStringLiteral("state"), state                                     },
            });
        }
        diskSet = {
            { QStringLiteral("name"),    set.name      },
            { QStringLiteral("at"),      set.at        },
            { QStringLiteral("hasNext"), set.hasNext() },
            { QStringLiteral("disks"),   disks         },
        };
        if (in) {
            shown = tr("Disk %1 of %2").arg(set.at + 1).arg(set.images.size());
            tip   = tr("%1, disk %2 of %3, %4").arg(title).arg(set.at + 1).arg(set.images.size()).arg(file);
        }
    }

    int mark = Devices::NoMark;
    if (state.writeProtected)
        mark = Devices::WriteProtected;
    else if (!state.empty && (kind.menu.features & DeviceMenus::Deck))
        mark = state.recording ? Devices::Recording : Devices::Playing;
    const int light = state.empty ? Devices::Empty : lightOf(source.flags & ~IND_EMPTY);

    return {
        { QStringLiteral("id"), id },
        { QStringLiteral("kind"), kind.id },
        { QStringLiteral("place"), kind.port ? Devices::Port : Devices::Drive },
        { QStringLiteral("label"), label },
        { QStringLiteral("title"), title },
        { QStringLiteral("image"), shown },
        { QStringLiteral("detail"), detail },
        { QStringLiteral("iconName"), kind.iconName },
        { QStringLiteral("light"), light },
        { QStringLiteral("mark"), mark },
        { QStringLiteral("status"), DeviceMenus::word(light) },
        { QStringLiteral("tip"), tip },
        { QStringLiteral("menu"), DeviceMenus::driveMenu(kind.menu, state) },
        { QStringLiteral("accepts"), kind.accepts },
        { QStringLiteral("dumps"), kind.dumps },
        { QStringLiteral("opens"), set.valid() ? Devices::BySet : Devices::ByMenu },
        { QStringLiteral("diskSet"), diskSet },
    };
}

QVariantMap
MachineDevices::rowOf(const Source &source) const
{
    switch (source.type) {
        case Source::DriveRow:
            return driveRow(source);
        case Source::Bus:
            {
                const QString name  = QString::fromLatin1(std::find_if(std::begin(hardDiskBuses), std::end(hardDiskBuses),
                                                                       [&source](const HardDiskBus &bus) { return bus.bus == source.kind; })
                                                              ->name);
                const int      light = lightOf(source.flags & ~IND_EMPTY);
                const BusDisks disks = busDisks(source.kind);
                return {
                    { QStringLiteral("id"), QStringLiteral("hdd:%1").arg(name.toLower()) },
                    { QStringLiteral("kind"), QStringLiteral("bus") },
                    { QStringLiteral("place"), Devices::Disk },
                    { QStringLiteral("label"), name },
                    { QStringLiteral("title"), tr("%1 hard disks").arg(name) },
                    { QStringLiteral("iconName"), QStringLiteral("hdd") },
                    { QStringLiteral("detail"), disks.detail },
                    { QStringLiteral("light"), light },
                    { QStringLiteral("status"), DeviceMenus::word(light) },
                    { QStringLiteral("opens"), Devices::ByFirstEntry },
                    { QStringLiteral("tip"), tr("%1 hard disks, %2").arg(name, DeviceMenus::word(light).toLower()) + disks.lines },
                    { QStringLiteral("menu"), QVariantList { action(QStringLiteral("hardware"), tr("Open Hardware at the hard disks"), QStringLiteral("sliders")) } }
                };
            }
        case Source::Network:
            {
                const int       card      = source.index;
                const bool      connected = network_is_connected(card);
                const int       socket    = card - NET_CARD_MAX;
                const device_t *device    = (socket < 0) ? network_card_getdevice(net_cards_conf[card].device_num) : nullptr;
                const QString   name      = (socket >= 0) ? QString::fromUtf8(pcmcia_card_get_name(pcmcia_card_type[socket]))
                           : device                       ? QString::fromUtf8(device->name)
                                                          : QString();
                const QString   title     = (socket >= 0) ? tr("Network on card %1").arg(socket + 1) : tr("Network %1").arg(card + 1);
                /* The menu's title names the connection, as the old one did;
                   the card's name, which can be long, goes under it */
                const QString   linked    = connectionName((socket >= 0) ? pcmcia_net_type[socket] : net_cards_conf[card].net_type);
                const QString   heading   = tr("%1 · %2").arg(title, linked);
                int             light     = Devices::NoLight;
                if (connected)
                    light = (source.flags & (IND_READ | IND_WRITE)) ? lightOf(source.flags & ~IND_EMPTY) : Devices::Idle;
                QVariantMap disconnect = DeviceMenus::entry(QStringLiteral("disconnect"), tr("Cable unplugged"), {
                },
                                                            { { QStringLiteral("kind"), QStringLiteral("radio") }, { QStringLiteral("checked"), !connected }, { QStringLiteral("subtext"), tr("The machine sees the link go down.") } });
                return {
                    { QStringLiteral("id"),       QStringLiteral("net:%1").arg(card)                                              },
                    { QStringLiteral("kind"),     QStringLiteral("network")                                                       },
                    { QStringLiteral("place"),    Devices::Network                                                                },
                    { QStringLiteral("title"),    title                                                                           },
                    { QStringLiteral("iconName"), QStringLiteral("net")                                                           },
                    { QStringLiteral("detail"),   name                                                                            },
                    { QStringLiteral("light"),    light                                                                           },
                    { QStringLiteral("mark"),     connected ? Devices::NoMark : Devices::Unplugged                                },
                    { QStringLiteral("status"),   connected ? tr("Connected") : tr("Unplugged")                                   },
                    { QStringLiteral("tip"),      connected ? tr("%1: connected").arg(title) : tr("%1: unplugged").arg(title)     },
                    { QStringLiteral("menu"),
                     QVariantList { QVariantMap { { QStringLiteral("kind"), QStringLiteral("header") }, { QStringLiteral("text"), heading }, { QStringLiteral("subtext"), name } },
                                     DeviceMenus::entry(QStringLiteral("connect"), tr("Cable plugged in"), {},
                                                        { { QStringLiteral("kind"), QStringLiteral("radio") },
                                                          { QStringLiteral("checked"), connected } }),
                                     disconnect, DeviceMenus::separator(),
                                     action(QStringLiteral("hardware"), Phrases::changeHardware(), QStringLiteral("sliders")) } }
                };
            }
        case Source::Sound:
            {
                /* Muted or silent during fast forward, the old icon greyed */
                const bool muted = machineSound->muted();
                int        mark  = Devices::NoMark;
                QString    status;
                QString    tip = tr("Sound");
                if (muted) {
                    mark   = Devices::Muted;
                    status = tr("Muted");
                    tip    = tr("Sound, muted");
                } else if (silent) {
                    mark   = Devices::Silenced;
                    status = tr("Silent");
                    tip    = tr("Sound, silent during fast forward");
                }
                return {
                    { QStringLiteral("id"),       QStringLiteral("sound")                                   },
                    { QStringLiteral("kind"),     QStringLiteral("sound")                                   },
                    { QStringLiteral("place"),    Devices::Audio                                            },
                    { QStringLiteral("title"),    tr("Sound")                                               },
                    { QStringLiteral("iconName"), muted ? QStringLiteral("mute") : QStringLiteral("volume") },
                    { QStringLiteral("mark"),     mark                                                      },
                    { QStringLiteral("status"),   status                                                    },
                    { QStringLiteral("opens"),    Devices::BySound                                          },
                    { QStringLiteral("tip"),      tip                                                       }
                };
            }
        case Source::Led:
            {
                const QString label = (source.count > 1) ? tr("LED %1").arg(source.index + 1) : tr("LED");
                return {
                    { QStringLiteral("id"),    QStringLiteral("led:%1").arg(source.index) },
                    { QStringLiteral("kind"),  QStringLiteral("led")                      },
                    { QStringLiteral("place"), Devices::Board                             },
                    { QStringLiteral("label"), label                                      },
                    { QStringLiteral("lit"),   source.flags != 0                          },
                    { QStringLiteral("tip"),   tr("The board's %1").arg(label)            }
                };
            }
        case Source::Key:
            {
                const QString name = tr(keyLights[source.kind].name);
                return {
                    { QStringLiteral("id"),    QStringLiteral("key:%1").arg(source.kind) },
                    { QStringLiteral("kind"),  QStringLiteral("keyboard")                },
                    { QStringLiteral("place"), Devices::Keyboard                         },
                    { QStringLiteral("label"), name                                      },
                    { QStringLiteral("lit"),   source.flags != 0                         },
                    { QStringLiteral("tip"),   tr("%1 Lock").arg(name)                   }
                };
            }
        case Source::Cpu:
            {
                const bool forced = cpu_force_interpreter;
                return {
                    { QStringLiteral("id"),       QStringLiteral("cpu")                                                                                                                                                                                 },
                    { QStringLiteral("kind"),     QStringLiteral("cpu")                                                                                                                                                                                 },
                    { QStringLiteral("place"),    Devices::Cpu                                                                                                                                                                                          },
                    { QStringLiteral("label"),    forced ? tr("Slow CPU, forced") : tr("Fast CPU")                                                                                                                                                      },
                    { QStringLiteral("iconName"), forced ? QStringLiteral("chip") : QStringLiteral("bolt")                                                                                                                                              },
                    { QStringLiteral("mark"),     forced ? Devices::Forced : Devices::NoMark                                                                                                                                                            },
                    { QStringLiteral("tip"),      forced ? tr("Fast CPU mode: off") : tr("Fast CPU mode: on")                                                                                                                                           },
                    { QStringLiteral("menu"),     QVariantList { DeviceMenus::entry(QStringLiteral("interpreter"), tr("Force the slow CPU mode"), {}, { { QStringLiteral("kind"), QStringLiteral("check") }, { QStringLiteral("checked"), forced } }) } }
                };
            }
        case Source::Screen:
            {
                /* The picture's size and, once steady, its refresh rate */
                QString size = QStringLiteral("%1 × %2").arg(monitors[0].mon_xsize).arg(monitors[0].mon_ysize);
                if (refreshRate.rate() > 0)
                    size = tr("%1 · %2 Hz").arg(size, QString::number(refreshRate.rate()) + (monitors[0].mon_interlace ? QStringLiteral("i") : QString()));
                const bool asleep = monitors[0].mon_dpms;
                return {
                    { QStringLiteral("id"),    QStringLiteral("screen")                                                  },
                    { QStringLiteral("kind"),  QStringLiteral("screen")                                                  },
                    { QStringLiteral("place"), Devices::Screen                                                           },
                    { QStringLiteral("label"), asleep ? tr("Monitor asleep") : size                                      },
                    { QStringLiteral("mark"),  asleep ? Devices::Asleep : Devices::NoMark                                },
                    { QStringLiteral("tip"),   asleep ? tr("The screen is asleep") : tr("The screen shows %1").arg(size) }
                };
            }
    }
    return {};
}

/* The ports have no lights to say what changed, a hub brings ports of its
   own and a PC Card may be a network card, so they are read again each
   second */
void
MachineDevices::refreshPorts()
{
    const QList<DriveKind> &kinds = driveKinds();
    QMap<int, QList<int>>   shown;
    QList<int>              cards;
    for (const Source &source : std::as_const(sources)) {
        if ((source.type == Source::DriveRow) && kinds[source.kind].port)
            shown[source.kind].append(source.index);
        else if ((source.type == Source::Network) && (source.index >= NET_CARD_MAX))
            cards.append(source.index - NET_CARD_MAX);
    }
    QList<int> networkCards;
    for (int s = 0; pcmcia_enabled && (s < PCMCIA_SOCKETS); s++) {
        if (pcmcia_card_is_network(pcmcia_card_type[s]))
            networkCards.append(s);
    }
    bool changed = networkCards != cards;
    for (int k = 0; k < kinds.size(); k++)
        changed |= kinds[k].port && (kinds[k].present() != shown.value(k));
    if (changed) {
        refresh();
        return;
    }
    for (int row = 0; row < sources.size(); row++) {
        if ((sources[row].type == Source::DriveRow) && kinds[sources[row].kind].port)
            refreshRow(row);
    }
}

void
MachineDevices::refreshRow(int row)
{
    if ((row >= 0) && (row < sources.size()))
        updateRow(row, rowOf(sources[row]));
}

void
MachineDevices::readLights()
{
    showActivityAsSet(indicators);
    const QList<int> changed = indicators.poll();
    uint8_t          keys[4] {};
    keyboard_get_states(&keys[0], &keys[1], &keys[2], &keys[3]);

    for (int row = 0; row < sources.size(); row++) {
        Source        &source = sources[row];
        const uint32_t before = source.flags;
        switch (source.type) {
            case Source::DriveRow:
            case Source::Bus:
            case Source::Network:
                if (changed.contains(source.light))
                    source.flags = indicators.flags(source.light);
                break;
            case Source::Led:
                source.flags = board_led_get(source.index);
                break;
            case Source::Key:
                source.flags = keys[source.index];
                break;
            case Source::Cpu:
                source.flags = cpu_force_interpreter;
                break;
            case Source::Screen:
                source.flags = (uint32_t(monitors[0].mon_xsize) << 17) ^ (uint32_t(monitors[0].mon_ysize) << 2)
                    ^ (monitors[0].mon_interlace ? 2 : 0) ^ (monitors[0].mon_dpms ? 1 : 0);
                break;
            default:
                break;
        }
        if (source.flags != before)
            refreshRow(row);
    }
    machineSound->refreshDisplay();
}

void
MachineDevices::watchingSet(bool watching)
{
    if (watching) {
        refresh();
        lightTimer.start();
        rateTimer.start();
    } else {
        lightTimer.stop();
        rateTimer.stop();
    }
}

void
MachineDevices::invoke(int row, const QString &entry, const QVariantMap &args)
{
    if ((row < 0) || (row >= sources.size()))
        return;

    const Source &source = sources[row];
    const QString file   = pathOf(args.value(QStringLiteral("file")));
    QString       problem;
    if (!file.isEmpty() && !file.startsWith(QStringLiteral("ioctl://")))
        lastFolder = QFileInfo(fullFile(file)).absolutePath();
    switch (source.type) {
        case Source::DriveRow:
            {
                const DriveKind &kind   = driveKinds()[source.kind];
                const int        drive  = source.index;
                const QString    id     = QStringLiteral("%1:%2").arg(kind.id).arg(drive);
                const QString    before = kind.image(drive);
                if (entry == QStringLiteral("diskSet")) {
                    const QStringList files = filesOf(args.value(QStringLiteral("files")));
                    if (files.size() > 1)
                        sets.make(id, files);
                    if (!files.isEmpty())
                        problem = insertImage(kind, drive, files.first());
                } else if (entry == QStringLiteral("nextDisk")) {
                    const QString next = sets.next(id);
                    if (!next.isEmpty())
                        problem = insertImage(kind, drive, next);
                } else if (entry == QStringLiteral("setDisk")) {
                    const QString disk = sets.of(id).images.value(args.value(QStringLiteral("disk")).toInt());
                    if (!disk.isEmpty())
                        problem = insertImage(kind, drive, disk);
                } else if (entry == QStringLiteral("addImages")) {
                    sets.add(id, filesOf(args.value(QStringLiteral("files"))));
                    config_save();
                } else if ((entry == QStringLiteral("insert")) || (entry == QStringLiteral("folder")) || (entry == QStringLiteral("host"))
                           || (entry == QStringLiteral("history"))) {
                    if (!file.isEmpty())
                        problem = insertImage(kind, drive, file);
                } else if (entry == QStringLiteral("insertProtected")) {
                    if (!file.isEmpty())
                        problem = insertImage(kind, drive, QStringLiteral("wp://") + MediaHistory::fileOf(file));
                } else if (entry == QStringLiteral("protect")) {
                    const QString image = kind.image(drive);
                    if (!image.isEmpty())
                        problem = insertImage(kind, drive, image.startsWith(QStringLiteral("wp://")) ? image.mid(5) : QStringLiteral("wp://") + image);
                } else if (entry == QStringLiteral("eject")) {
                    ejectImage(kind, drive);
                } else if (entry == QStringLiteral("clearHistory")) {
                    for (const Source &other : std::as_const(sources)) {
                        if (other.type == Source::DriveRow)
                            driveKinds()[other.kind].history(other.index).clear();
                    }
                    config_save();
                    refresh();
                    return;
                } else if (kind.act) {
                    problem = kind.act(drive, entry, args);
                }
                /* Another image in the drive ends its set */
                const QString now = kind.image(drive);
                if (!now.isEmpty() && (now != before)) {
                    sets.follow(id, fullFile(now));
                    config_save();
                }
                break;
            }
        case Source::Bus:
            emit hardwareWanted(QStringLiteral("storage"));
            return;
        case Source::Network:
            if (entry == QStringLiteral("hardware")) {
                emit hardwareWanted(QStringLiteral("network"));
                return;
            }
            network_connect(source.index, entry == QStringLiteral("connect"));
            config_save();
            break;
        case Source::Cpu:
            cpu_force_interpreter ^= 1;
            break;
        default:
            return;
    }
    refreshRow(row);
    checkStart();
    if (!problem.isEmpty())
        emit this->problem(problem);
}

bool
MachineDevices::insert(int row, const QUrl &file)
{
    if (!accepts(row, file))
        return false;
    invoke(row, QStringLiteral("insert"), {
                                              { QStringLiteral("file"), file }
    });
    return true;
}

QVariantMap
MachineDevices::imageForm(int row, const QString &entry)
{
    if ((row < 0) || (row >= sources.size()) || (sources[row].type != Source::DriveRow))
        return {};
    const DriveKind &kind = driveKinds()[sources[row].kind];
    return kind.form ? kind.form(sources[row].index, entry) : QVariantMap {};
}

void
MachineDevices::makeImage(int row, const QString &entry, const QVariantMap &values)
{
    if ((row < 0) || (row >= sources.size()) || (sources[row].type != Source::DriveRow) || job.busy())
        return;

    const DriveKind &kind = driveKinds()[sources[row].kind];
    QString          file = machineFile(values.value(QStringLiteral("name")).toString().trimmed());
    if (file.isEmpty() || !kind.make)
        return;

    const ImageJob::Work work = kind.make(sources[row].index, entry, values, file);
    if (QFile::exists(file)) {
        /* The drive's own image is not made over while it is in */
        const QString name = QFileInfo(file).fileName();
        if (fullFile(kind.image(sources[row].index)) == QFileInfo(file).absoluteFilePath()) {
            emit problem(tr("%1 is in this drive. Eject it first, or choose another name.").arg(name));
            emit made(false);
            return;
        }
        /* Any other file is replaced once the user says so, as the old
           dialogs asked */
        if (!values.value(QStringLiteral("replace")).toBool()) {
            emit imageExists(name);
            return;
        }
    }

    making.row       = row;
    making.entry     = entry;
    making.values    = values;
    making.cancelled = false;
    if (!work) {
        madeImage(true, file);
        return;
    }
    setMaking(true, 0, QFileInfo(file).fileName());
    job.start(file, work);
}

void
MachineDevices::madeImage(bool ok, const QString &file)
{
    setMaking(false);
    const int row = making.row;
    making.row    = -1;
    if ((row < 0) || (row >= sources.size()))
        return;

    if (ok) {
        const DriveKind &kind    = driveKinds()[sources[row].kind];
        const int        drive   = sources[row].index;
        MediaHistory     history = kind.history(drive);
        const QString    problem = kind.insertMade ? kind.insertMade(drive, making.entry, making.values, file) : kind.mount(drive, file);
        if (!kind.image(drive).isEmpty()) {
            history.add(kind.image(drive));
            sets.follow(QStringLiteral("%1:%2").arg(kind.id).arg(drive), fullFile(kind.image(drive)));
        }
        config_save();
        refreshRow(row);
        checkStart();
        if (!problem.isEmpty()) {
            emit this->problem(problem);
            ok = false;
        }
    } else if (!making.cancelled) {
        emit problem(tr("The image could not be written. Choose a folder you can write to."));
    }
    emit made(ok);
}

void
MachineDevices::cancelMaking()
{
    making.cancelled = true;
    job.cancel();
}
