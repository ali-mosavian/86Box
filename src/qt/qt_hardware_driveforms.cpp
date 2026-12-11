/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The dialogs of the Hardware page's drives: Change… for a hard
 *          disk (a new image or one there already), a CD drive, a floppy
 *          drive and a removable drive, and Add a drive. The Storage
 *          section opens them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_driveforms.hpp"

#include "qt_hardware_disksize.hpp"
#include "qt_hardware_fieldform.hpp"
#include "qt_hardware_ideconflicts.hpp"
#include "qt_hardware_imagemaker.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <cstring>
#include <memory>

extern "C" {
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/machine.h>
#include <86box/timer.h>
#include <86box/plat.h>
#include <86box/hdd.h>
#include <86box/hdd_audio.h>
#include <86box/hdc.h>
#include <86box/hdc_ide.h>
#include <86box/scsi.h>
#include <86box/scsi_device.h>
#include <86box/cdrom.h>
#include <86box/fdd.h>
#include <86box/fdd_audio.h>
#include <86box/mo.h>
#include <86box/rdisk.h>
#include <86box/scsi_tape.h>
#include <86box/md.h>
#include <86box/lpt.h>
#include <86box/sound.h>
#include <86box/network.h>
#include <86box/mem.h>
#include <86box/usb.h>
#include <86box/pcmcia.h>
}

namespace hardware {

namespace {

    using parts::Choice;
    using parts::Choices;
    using parts::Draft;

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

    /* The keys of a drive's map, then those only its dialog has */
    namespace k {
        const QString bus     = QStringLiteral("bus");
        const QString channel = QStringLiteral("channel");
        const QString type    = QStringLiteral("type");
        const QString file    = QStringLiteral("file");
        const QString c       = QStringLiteral("c");
        const QString h       = QStringLiteral("h");
        const QString s       = QStringLiteral("s");
        const QString speed   = QStringLiteral("speed");
        const QString audio   = QStringLiteral("audio");
        const QString block   = QStringLiteral("block");
        const QString vendor  = QStringLiteral("vendor");
        const QString model   = QStringLiteral("model");
        const QString version = QStringLiteral("version");
        const QString wp      = QStringLiteral("wp");
        const QString raw     = QStringLiteral("raw");
        const QString dvd     = QStringLiteral("dvd");
        const QString hd      = QStringLiteral("hd");
        const QString check   = QStringLiteral("check");
        const QString anySize = QStringLiteral("anySize");
        const QString turbo   = QStringLiteral("turbo");
        const QString bpb     = QStringLiteral("bpb");

        const QString kind     = QStringLiteral("kind");
        const QString mode     = QStringLiteral("mode");
        const QString size     = QStringLiteral("size");
        const QString format   = QStringLiteral("format");
        const QString parent   = QStringLiteral("parent");
        const QString preset   = QStringLiteral("preset");
        const QString geometry = QStringLiteral("geometry");
        const QString blocks   = QStringLiteral("blocks");
        const QString sector   = QStringLiteral("sector");
        const QString original = QStringLiteral("original");
        const QString info     = QStringLiteral("info");
        const QString problem  = QStringLiteral("problem");
        const QString stamp    = QStringLiteral("stamp");
        const QString sasi     = QStringLiteral("sasi");
        const QString fix      = QStringLiteral("fix");
        /* Add a drive's Hard disk from a file…: the file picked */
        const QString fromFile = QStringLiteral("fromFile");
        /* Whether the user gave the size, geometry or drive type */
        const QString sized = QStringLiteral("sized");
    }

    const QString modeNew      = QStringLiteral("new");
    const QString modeExisting = QStringLiteral("existing");

    /* What a chooser of a hard disk image there already lists */
    QStringList
    hardDiskFilters()
    {
        return { tr("Hard disk images (*.hd? *.nhd *.im? *.vhd)"), tr("All files (*)") };
    }

    /* A channel row that cannot be picked: a controller left without one */
    constexpr int noChannel = 0xff;

    /* ---- Fields ---- */

    QVariantMap
    field(const QString &key, const QString &kind, const QString &label = {}, const QVariant &value = {})
    {
        QVariantMap f {
            { QStringLiteral("key"),  key  },
            { QStringLiteral("kind"), kind }
        };
        if (!label.isEmpty())
            f.insert(QStringLiteral("label"), label);
        if (value.isValid())
            f.insert(QStringLiteral("value"), value);
        return f;
    }

    QVariantList
    listOf(const Choices &choices)
    {
        QVariantList list;
        for (const Choice &choice : choices)
            list.append(choice.map());
        return list;
    }

    QVariantMap
    choiceField(const QString &key, const QString &label, const QVariant &value, const Choices &choices)
    {
        QVariantMap f = field(key, QStringLiteral("choice"), label, value);
        f.insert(QStringLiteral("choices"), listOf(choices));
        return f;
    }

    QVariantMap
    checkField(const QString &key, const QString &text, bool value, const QString &fold = {})
    {
        QVariantMap f = field(key, QStringLiteral("check"), {}, value);
        f.insert(QStringLiteral("checkText"), text);
        if (!fold.isEmpty())
            f.insert(QStringLiteral("fold"), fold);
        return f;
    }

    QVariantMap
    foldField(const QString &key, const QString &label)
    {
        return field(key, QStringLiteral("fold"), label);
    }

    const Choice *
    find(const Choices &choices, int value)
    {
        for (const Choice &choice : choices) {
            if (choice.value.toInt() == value)
                return &choice;
        }
        return nullptr;
    }

    int
    firstFitting(const Choices &choices, int fallback)
    {
        for (const Choice &choice : choices) {
            if (choice.fits)
                return choice.value.toInt();
        }
        return fallback;
    }

    bool
    fitsIn(const Choices &choices, int value)
    {
        const Choice *choice = find(choices, value);
        return choice && choice->fits;
    }

    /* ---- Words ---- */

    QString
    sizeText(quint64 bytes)
    {
        if (bytes < (quint64(1) << 30))
            return tr("%1 MB").arg(bytes >> 20);
        QString amount = QString::number(double(bytes) / double(quint64(1) << 30), 'f', 1);
        if (amount.endsWith(QLatin1String(".0")))
            amount.chop(2);
        return tr("%1 GB").arg(amount);
    }

    /* The buses that have one drive and no channels to pick */
    bool
    singleChannel(int bus)
    {
        return (bus == CDROM_BUS_MITSUMI) || (bus == CDROM_BUS_PHILIPS) || (bus == CDROM_BUS_CM100) || (bus == CDROM_BUS_SONY);
    }

    QString
    busWord(int bus)
    {
        switch (bus) {
            case CDROM_BUS_MITSUMI:
                return QStringLiteral("Mitsumi");
            case CDROM_BUS_PHILIPS:
                return QStringLiteral("Philips/LMS");
            case CDROM_BUS_CM100:
                return QStringLiteral("Philips CM-100/CM-153");
            case CDROM_BUS_SONY:
                return QStringLiteral("Sony");
            default:
                return {};
        }
    }

    /* Where a drive plugs in, short: "IDE 0:1", "SCSI 0:3", "LPT1" */
    QString
    whereText(int bus, int channel)
    {
        switch (bus) {
            case HDD_BUS_MFM:
                return QStringLiteral("MFM %1:%2").arg(channel >> 1).arg(channel & 1);
            case HDD_BUS_SASI:
                return tr("SASI unit %1").arg(channel);
            case HDD_BUS_XTA:
                return QStringLiteral("XTA %1:%2").arg(channel >> 1).arg(channel & 1);
            case HDD_BUS_ESDI:
                return QStringLiteral("ESDI %1:%2").arg(channel >> 1).arg(channel & 1);
            case HDD_BUS_IDE:
            case HDD_BUS_ATAPI:
                return QStringLiteral("IDE %1:%2").arg(channel >> 1).arg(channel & 1);
            case HDD_BUS_SCSI:
                return QStringLiteral("SCSI %1:%2").arg(channel >> 4).arg(channel & 15);
            case HDD_BUS_LPT:
                return QStringLiteral("LPT%1").arg((channel & 3) + 1);
            case CDROM_BUS_HITACHI:
                return QStringLiteral("Hitachi %1:%2").arg(channel >> 2).arg(channel & 3);
            case CDROM_BUS_MKE:
                return QStringLiteral("Panasonic %1:%2").arg(channel >> 2).arg(channel & 3);
            case TAPE_BUS_FDC:
                return QStringLiteral("FDC %1:%2").arg(channel >> 2).arg(channel & 3);
            default:
                return busWord(bus);
        }
    }

    /* "3.5 inch · 1.44 MB" from the emulator's "3.5\" 1.44M" */
    QString
    floppyKind(int type)
    {
        const QString                   name = trName(fdd_getname(type));
        static const QRegularExpression parts(QStringLiteral("^(\\d+(?:\\.\\d+)?)\" (\\d+(?:\\.\\d+)?)([kM])(.*)$"));
        const QRegularExpressionMatch   match = parts.match(name);
        if (!match.hasMatch())
            return name;
        const QString unit = (match.captured(3) == QLatin1String("k")) ? QStringLiteral("KB") : QStringLiteral("MB");
        return tr("%1 inch · %2 %3%4").arg(match.captured(1), match.captured(2), unit, match.captured(4));
    }

    QString
    speedText(int speed)
    {
        if (speed <= 0)
            speed = 8;
        return (speed > 72) ? tr("Turbo") : QStringLiteral("%1x").arg(speed);
    }

    /* A CD drive model as the old list named it, with what it reads */
    QString
    cdName(int type)
    {
        char name[512] = { 0 };
        cdrom_get_name(type, name);
        QString     text = trName(name);
        const int   cd   = cdrom_get_speed(type);
        const int   dvd  = cdrom_get_dvd_speed(type);
        const int   hd   = cdrom_get_hd_speed(type);
        QStringList reads;
        if (cd > 0)
            reads << QStringLiteral("%1x CD-ROM").arg(cd);
        if (cdrom_is_cdr(type))
            reads << QStringLiteral("CD-R");
        if (cdrom_is_cdrw(type))
            reads << QStringLiteral("CD-RW");
        if (dvd > 0)
            reads << QStringLiteral("%1x DVD-ROM").arg(dvd);
        if (hd > 0)
            reads << ((cdrom_drive_types[type].hd_type == 1) ? QStringLiteral("%1x HD DVD-ROM").arg(hd) : QStringLiteral("%1x Blu-ray").arg(hd));
        if (!reads.isEmpty())
            text += QStringLiteral(" (%1)").arg(reads.join(QStringLiteral(" / ")));
        return text;
    }

    /* What a CD drive is, for its row's name */
    QString
    cdWord(int type)
    {
        if (cdrom_is_bd(type))
            return tr("Blu-ray");
        if (cdrom_is_hd_dvd(type))
            return tr("HD DVD");
        if (cdrom_is_dvd(type))
            return tr("DVD-ROM");
        if (cdrom_is_cdrw(type))
            return tr("CD-RW");
        if (cdrom_is_cdr(type))
            return tr("CD-R");
        return tr("CD-ROM");
    }

    template <typename T>
    QString
    typeName(const T &type)
    {
        return QStringLiteral("%1 %2 %3").arg(QString::fromUtf8(type.vendor), QString::fromUtf8(type.model), QString::fromUtf8(type.revision));
    }

    /* ---- Reading and writing the emulator ---- */

    void
    copyText(char *to, size_t size, const QString &text)
    {
        const QByteArray bytes = text.toUtf8();
        memset(to, 0, size);
        strncpy(to, bytes.constData(), size - 1);
    }

    /* A ZIP drive on bus LPT has its own bridge chip */
    bool
    ownChip(int type)
    {
        return (type == RDISK_TYPE_ZIP_100) || (type == RDISK_TYPE_ZIP_100_PLUS) || (type == RDISK_TYPE_ZIP_250);
    }

    QVariantMap
    readHardDisk(int i)
    {
        const hard_disk_t &hd = hdd[i];
        if (hd.bus_type == HDD_BUS_DISABLED)
            return {};
        int channel = hd.channel;
        if (hd.bus_type == HDD_BUS_LPT)
            channel |= hd.lpt_bridge << 2;
        return QVariantMap {
            { k::bus,     int(hd.bus_type)                     },
            { k::channel, channel                              },
            { k::file,    QString::fromUtf8(hd.fn)             },
            { k::c,       int(hd.tracks)                       },
            { k::h,       int(hd.hpc)                          },
            { k::s,       int(hd.spt)                          },
            { k::speed,   int(hd.speed_preset)                 },
            { k::audio,   int(hd.audio_profile)                },
            { k::block,   int(hd.vhd_blocksize)                },
            { k::vendor,  QString::fromUtf8(hd.custom_vendor)  },
            { k::model,   QString::fromUtf8(hd.custom_model)   },
            { k::version, QString::fromUtf8(hd.custom_version) },
            { k::wp,      int(hd.wp)                           },
            { k::raw,     int(hd.raw_device)                   },
        };
    }

    void
    writeHardDisk(int i, const QVariantMap &drive)
    {
        hard_disk_t &hd = hdd[i];
        memset(&hd, 0, sizeof(hd));
        if (drive.isEmpty())
            return;

        hd.bus_type = uint8_t(drive.value(k::bus).toInt());
        int channel = drive.value(k::channel).toInt();
        if (hd.bus_type == HDD_BUS_LPT) {
            hd.lpt_bridge = uint8_t(channel >> 2);
            channel &= 3;
        }
        hd.channel       = uint8_t(channel);
        hd.tracks        = uint32_t(drive.value(k::c).toInt());
        hd.hpc           = uint32_t(drive.value(k::h).toInt());
        hd.spt           = uint32_t(drive.value(k::s).toInt());
        hd.speed_preset  = uint32_t(drive.value(k::speed).toInt());
        hd.audio_profile = uint32_t(drive.value(k::audio).toInt());
        hd.vhd_blocksize = uint32_t(drive.value(k::block).toInt());
        hd.wp            = uint8_t(drive.value(k::wp).toInt());
        hd.raw_device    = uint8_t(drive.value(k::raw).toInt());
        copyText(hd.custom_vendor, sizeof(hd.custom_vendor), drive.value(k::vendor).toString());
        copyText(hd.custom_model, sizeof(hd.custom_model), drive.value(k::model).toString());
        copyText(hd.custom_version, sizeof(hd.custom_version), drive.value(k::version).toString());
        copyText(hd.fn, sizeof(hd.fn), drive.value(k::file).toString());
        hd.priv = nullptr;
    }

    QVariantMap
    readCd(int i)
    {
        const cdrom_t &cd = cdrom[i];
        if (cd.bus_type == CDROM_BUS_DISABLED)
            return {};
        const int type    = cdrom_get_type(i);
        int       channel = cd.res;
        if (cd.bus_type == CDROM_BUS_LPT)
            channel |= cd.lpt_bridge << 2;
        const int fixed = cdrom_get_speed(type);
        return QVariantMap {
            { k::bus,     int(cd.bus_type)                                       },
            { k::channel, channel                                                },
            { k::type,    type                                                   },
            { k::speed,   (fixed == -1) ? (cd.speed ? int(cd.speed) : 8) : fixed },
            { k::dvd,     int(cd.dvd_speed)                                      },
            { k::hd,      int(cd.hd_speed)                                       },
            { k::check,   !cd.no_check                                           },
            { k::anySize, !cd.restricted_capacity                                },
            { k::audio,   cd.sound_on != 0                                       },
        };
    }

    void
    writeCd(int i, const QVariantMap &drive)
    {
        cdrom_t &cd    = cdrom[i];
        cd.priv        = nullptr;
        cd.ops         = nullptr;
        cd.local       = nullptr;
        cd.insert      = nullptr;
        cd.close       = nullptr;
        cd.get_volume  = nullptr;
        cd.get_channel = nullptr;
        if (drive.isEmpty()) {
            cd.bus_type = CDROM_BUS_DISABLED;
            cd.res      = 0;
            return;
        }

        cd.bus_type = uint8_t(drive.value(k::bus).toInt());
        int channel = drive.value(k::channel).toInt();
        if (cd.bus_type == CDROM_BUS_LPT) {
            cd.lpt_bridge = uint8_t(channel >> 2);
            channel &= 3;
        } else
            cd.lpt_bridge = HDD_LPT_BPCK;
        cd.res                 = uint8_t(channel);
        cd.speed               = uint8_t(drive.value(k::speed).toInt());
        cd.dvd_speed           = uint8_t(drive.value(k::dvd).toInt());
        cd.hd_speed            = uint8_t(drive.value(k::hd).toInt());
        cd.no_check            = !drive.value(k::check).toBool();
        cd.restricted_capacity = !drive.value(k::anySize).toBool();
        cd.sound_on            = drive.value(k::audio).toBool() ? 1 : 0;
        cdrom_set_type(i, drive.value(k::type).toInt());
    }

    QVariantMap
    readFloppy(int i)
    {
        int audio = 0;
#ifndef DISABLE_FDD_AUDIO
        audio = fdd_get_audio_profile(&drives[i]);
#endif
        return QVariantMap {
            { k::type,  fdd_get_type(&drives[i])          },
            { k::turbo, fdd_get_turbo(&drives[i]) > 0     },
            { k::bpb,   fdd_get_check_bpb(&drives[i]) > 0 },
            { k::audio, audio                             },
        };
    }

    void
    writeFloppy(int i, const QVariantMap &drive)
    {
        fdd_set_type(&drives[i], drive.value(k::type).toInt());
        fdd_set_turbo(&drives[i], drive.value(k::turbo).toBool() ? 1 : 0);
        fdd_set_check_bpb(&drives[i], drive.value(k::bpb).toBool() ? 1 : 0);
#ifndef DISABLE_FDD_AUDIO
        fdd_set_audio_profile(&drives[i], drive.value(k::audio).toInt());
        fdd_sounds_enabled = 1;
#else
        fdd_sounds_enabled = 0;
#endif
    }

    /* The magneto-optical, removable, tape and MD DATA drives share their
       shape: a bus, a channel and a type */
    template <typename Drive>
    QVariantMap
    readSimple(const Drive &drive, int channel)
    {
        if (drive.bus_type == 0)
            return {};
        return QVariantMap {
            { k::bus,     int(drive.bus_type) },
            { k::channel, channel             },
            { k::type,    int(drive.type)     },
        };
    }

    template <typename Drive>
    bool
    writeSimple(Drive &drive, const QVariantMap &map)
    {
        drive.fp   = nullptr;
        drive.priv = nullptr;
        if (map.isEmpty()) {
            drive.bus_type = 0;
            return false;
        }
        drive.bus_type = uint8_t(map.value(k::bus).toInt());
        drive.type     = uint32_t(map.value(k::type).toInt());
        return true;
    }

    /* ---- The board ---- */

    enum class Floppies { Free,
                          Fixed,
                          None };

    Floppies
    floppyLayout(const Draft &draft)
    {
        const auto init = machines[boardOf(draft)].init;
        if (init == machine_ibm5140_init)
            return Floppies::Fixed;
        if (init == machine_at_tandy_vis_init)
            return Floppies::None;
        return Floppies::Free;
    }

    /* What decides who has each IDE channel and SCSI bus: the draft, or the
       emulator for what it does not hold */
    struct Inputs {
        int mach = 0;
        int hdc[HDC_MAX] {};
        int snd[SOUND_CARD_MAX] {};
        int scsi[SCSI_CARD_MAX] {};
        int net[NET_CARD_MAX] {};
        int msd = 0;
        int pccard[PCMCIA_SOCKETS] {};
    };

    int
    pick(const Draft &draft, const QString &key, int fallback)
    {
        return draft.contains(key) ? number(draft, key) : fallback;
    }

    Inputs
    inputsOf(const Draft &draft)
    {
        Inputs in;
        in.mach = boardOf(draft);
        for (int i = 0; i < HDC_MAX; i++)
            in.hdc[i] = pick(draft, QStringLiteral("hdc.%1").arg(i), hdc_current[i]);
        for (int i = 0; i < SOUND_CARD_MAX; i++)
            in.snd[i] = pick(draft, QStringLiteral("sound.%1").arg(i), sound_card_current[i]);
        for (int i = 0; i < SCSI_CARD_MAX; i++)
            in.scsi[i] = pick(draft, QStringLiteral("scsi.%1").arg(i), scsi_card_current[i]);
        for (int i = 0; i < NET_CARD_MAX; i++)
            in.net[i] = pick(draft, QStringLiteral("net.%1.card").arg(i), net_cards_conf[i].device_num);
        in.msd = pick(draft, QStringLiteral("usb.msd"), usb_msd_type);
        for (int s = 0; s < PCMCIA_SOCKETS; s++)
            in.pccard[s] = pcmcia_enabled ? pcmcia_card_type[s] : 0;
        return in;
    }

    constexpr int ownersMax = (IDE_BUS_MAX > SCSI_BUS_MAX) ? IDE_BUS_MAX : SCSI_BUS_MAX;

    /* Who has each board or bus of a kind, the way they claim them when the
       machine starts */
    struct Owners {
        bus_owner_t    owners[ownersMax] {};
        ide_conflict_t conflicts[IDE_CONFLICTS_MAX] {};
        int            conflictCount = 0;
        int            count         = 0;
    };

    Owners
    ownersOf(const Draft &draft, int bus)
    {
        Owners       o;
        const Inputs in = inputsOf(draft);
        switch (bus) {
            case HDD_BUS_MFM:
            case HDD_BUS_SASI:
            case HDD_BUS_XTA:
            case HDD_BUS_ESDI:
                o.count = hdc_plan(o.owners, bus, in.mach, in.hdc);
                break;
            case HDD_BUS_IDE:
            case HDD_BUS_ATAPI:
                o.count = ide_plan(o.owners, in.mach, in.hdc, in.snd, o.conflicts, &o.conflictCount);
                break;
            case HDD_BUS_SCSI:
                o.count = scsi_plan(o.owners, in.mach, in.snd, in.net, in.scsi, in.msd, in.pccard);
                break;
            default:
                break;
        }
        return o;
    }

    bool
    owns(const bus_owner_t &owner)
    {
        return owner.onboard || (owner.device != nullptr);
    }

    /* A device's label: its short name, "(Onboard)" for a chip on the
       board, numbered where there are two or more of a card */
    QString
    deviceLabel(const device_t *dev, int instance, int onboard, const Owners &o)
    {
        const QString name = QString::fromUtf8(dev->short_name ? dev->short_name : dev->name);
        if (onboard)
            return tr("%1 (Onboard)").arg(name);

        QList<int> instances;
        for (int i = 0; i < o.count; i++) {
            if ((o.owners[i].device == dev) && !instances.contains(o.owners[i].instance))
                instances.append(o.owners[i].instance);
        }
        for (int i = 0; i < o.conflictCount; i++) {
            if ((o.conflicts[i].device == dev) && !instances.contains(o.conflicts[i].instance))
                instances.append(o.conflicts[i].instance);
        }
        if (instances.size() > 1) {
            std::sort(instances.begin(), instances.end());
            return QStringLiteral("%1 #%2").arg(name).arg(instances.indexOf(instance) + 1);
        }
        return name;
    }

    QString
    ownerName(int bus, const Owners &o)
    {
        if ((bus < 0) || (bus >= o.count))
            return tr("(none)");
        const bus_owner_t &owner = o.owners[bus];
        if (!owner.device)
            return owner.onboard ? tr("Onboard") : tr("(none)");
        return deviceLabel(owner.device, owner.instance, owner.onboard, o);
    }

    /* What a controller left without IDE channels says */
    QString
    conflictText(int index, const Owners &o)
    {
        const ide_conflict_t &c     = o.conflicts[index];
        const QString         label = deviceLabel(c.device, c.instance, c.onboard, o);
        if (c.lost == 0)
            return tr("%1: no free channels").arg(label);
        QStringList boards;
        for (int board = 0; board < IDE_BUS_MAX; board++) {
            if (c.lost & (1u << board))
                boards.append(QString::number(board));
        }
        return tr("%1: channels %2 in use").arg(label, boards.join(QStringLiteral(", ")));
    }

    /* The internal name of the card that has a SCSI channel's bus */
    const char *
    scsiOwner(const Draft &draft, int channel)
    {
        if (channel < 0)
            return nullptr;
        const Owners o   = ownersOf(draft, HDD_BUS_SCSI);
        const int    bus = (channel >> 4) & 0x0f;
        return ((bus < o.count) && o.owners[bus].device) ? o.owners[bus].device->internal_name : nullptr;
    }

    /* Whether a parallel port is on: the Ports section's draft, else the
       emulator */
    bool
    lptEnabled(const Draft &draft, int port)
    {
        if ((port < 0) || (port >= PARALLEL_MAX))
            return false;
        const QString key = QStringLiteral("lpt.%1.on").arg(port);
        return draft.contains(key) ? draft.value(key).toBool() : (lpt_ports[port].enabled != 0);
    }

    /* Whether anything on the machine takes drives on a bus */
    bool
    busOn(int bus, const Draft &draft)
    {
        switch (bus) {
            case HDD_BUS_MFM:
            case HDD_BUS_SASI:
            case HDD_BUS_XTA:
            case HDD_BUS_ESDI:
                return ownersOf(draft, bus).count > 0;
            case HDD_BUS_IDE:
            case HDD_BUS_ATAPI:
            case HDD_BUS_SCSI:
                {
                    const Owners o = ownersOf(draft, bus);
                    for (int i = 0; i < o.count; i++) {
                        if (owns(o.owners[i]))
                            return true;
                    }
                    return false;
                }
            case HDD_BUS_LPT:
                for (int port = 0; port < PARALLEL_MAX; port++) {
                    if (lptEnabled(draft, port))
                        return true;
                }
                return false;
            default:
                return true;
        }
    }

    /* ---- Channels ---- */

    /* IDE and ATAPI drives share the channels */
    int
    family(int bus)
    {
        return (bus == HDD_BUS_ATAPI) ? HDD_BUS_IDE : bus;
    }

    /* What a drive takes of its bus: on LPT the port, whatever the bridge */
    int
    trackOf(int bus, int channel)
    {
        return (bus == HDD_BUS_LPT) ? (channel & 3) : channel;
    }

    /* The channels the other drives of the draft have on a bus */
    QSet<int>
    takenOn(const Draft &draft, int bus, const QString &self)
    {
        QSet<int> taken;
        const int on = family(bus);
        for (const DriveSlots &kinds : driveKinds()) {
            for (int i = 0; i < kinds.count; i++) {
                const QString key = driveKey(kinds.kind, i);
                if (key == self)
                    continue;
                const QVariantMap drive = draft.value(key).toMap();
                if (kinds.kind == DriveKind::Floppy) {
                    /* A floppy drive takes its unit of the floppy controller */
                    if ((on == TAPE_BUS_FDC) && (drive.value(k::type).toInt() != 0))
                        taken.insert(i);
                    continue;
                }
                if (drive.isEmpty())
                    continue;
                const int other = drive.value(k::bus).toInt();
                if (family(other) == on)
                    taken.insert(trackOf(other, drive.value(k::channel).toInt()));
            }
        }
        return taken;
    }

    QString
    inUse()
    {
        return tr("In use");
    }

    /* A bus's channels as choices, named by who has them. Those in use and
       those nothing connects do not fit; keep stays pickable, as the
       channel a drive is on. */
    Choices
    channelChoices(DriveKind kind, int bus, int type, const Draft &draft, const QString &self, int keep)
    {
        Choices         out;
        const QSet<int> taken = takenOn(draft, bus, self);
        const auto      add   = [&](int value, const QString &text, int track, bool connected) {
            Choice     choice { value, text };
            const bool free = !taken.contains(track);
            if (!free)
                choice.detail = inUse();
            else if (!connected)
                choice.detail = tr("Not connected");
            choice.fits = (free && connected) || (value == keep);
            out.append(choice);
        };
        /* A drive left on a board with no controller any more still shows
           where it is */
        const auto rowsFor = [&](int rows, int max, int mask) {
            for (const int channel : taken) {
                if ((channel >= rows) && (channel < max))
                    rows = (channel | mask) + 1;
            }
            if ((keep >= rows) && (keep < max))
                rows = (keep | mask) + 1;
            return rows;
        };

        switch (bus) {
            case HDD_BUS_MFM:
            case HDD_BUS_SASI:
            case HDD_BUS_XTA:
            case HDD_BUS_ESDI:
                {
                    const Owners o = ownersOf(draft, bus);
                    for (int i = 0; i < 2; i++) {
                        const QString text = (bus == HDD_BUS_SASI) ? tr("Unit %1").arg(i)
                                                                   : QStringLiteral("%1:%2 %3").arg(i >> 1).arg(i & 1).arg(ownerName(i >> 1, o));
                        add(i, text, i, true);
                    }
                    break;
                }
            case HDD_BUS_IDE:
            case HDD_BUS_ATAPI:
                {
                    const Owners o    = ownersOf(draft, bus);
                    const int    rows = rowsFor(o.count * 2, IDE_DRIVES_MAX, 1);
                    for (int i = 0; i < rows; i++)
                        add(i, QStringLiteral("%1:%2 %3").arg(i >> 1).arg(i & 1).arg(ownerName(i >> 1, o)), i, owns(o.owners[i >> 1]));
                    for (int i = 0; i < o.conflictCount; i++) {
                        Choice choice { noChannel, conflictText(i, o) };
                        choice.fits = false;
                        out.append(choice);
                    }
                    break;
                }
            case HDD_BUS_SCSI:
                {
                    const Owners o    = ownersOf(draft, bus);
                    const int    rows = rowsFor(std::max(o.count, 1) * SCSI_ID_MAX, SCSI_BUS_MAX * SCSI_ID_MAX, 15);
                    for (int i = 0; i < rows; i++) {
                        const int on = i >> 4;
                        add(i, QStringLiteral("%1:%2 %3").arg(on).arg(i & 15, 2, 10, QChar('0')).arg(ownerName(on, o)), i, (on < o.count) && owns(o.owners[on]));
                    }
                    break;
                }
            case CDROM_BUS_HITACHI:
            case CDROM_BUS_MKE:
                for (int i = 0; i < 4; i++)
                    add(i, QStringLiteral("%1:%2").arg(i >> 2).arg(i & 3), i, true);
                break;
            case TAPE_BUS_FDC:
                for (int i = 0; i < 8; i++)
                    add(i, QStringLiteral("%1:%2").arg(i >> 2).arg(i & 3), i, true);
                break;
            case HDD_BUS_LPT:
                if (kind == DriveKind::Tape) {
                    for (int port = 0; port < PARALLEL_MAX; port++)
                        add(port, QStringLiteral("LPT%1").arg(port + 1), port, lptEnabled(draft, port));
                    break;
                }
                /* Each port once per bridge; the port is in use either way */
                for (int i = 0; i < (PARALLEL_MAX * HDD_LPT_BRIDGES); i++) {
                    const int port      = i / HDD_LPT_BRIDGES;
                    const int bridge    = i % HDD_LPT_BRIDGES;
                    bool      connected = lptEnabled(draft, port);
                    if (kind == DriveKind::Cd)
                        connected = connected && cdrom_lpt_bridge_valid(bridge);
                    if ((kind == DriveKind::Removable) && ownChip(type))
                        connected = connected && (bridge == HDD_LPT_EPAT);
                    add(port | (bridge << 2), QStringLiteral("LPT%1 %2").arg(port + 1).arg(QString::fromUtf8(hdd_lpt_bridge_get_name(bridge))), port, connected);
                }
                break;
            default:
                add(0, busWord(bus), 0, true);
                break;
        }
        return out;
    }

    /* The channel a drive goes on when it moves to a bus: the first free one
       something connects, else the first free one */
    int
    nextFree(DriveKind kind, int bus, int type, const Draft &draft, const QString &self)
    {
        const QSet<int> taken = takenOn(draft, bus, self);
        if ((bus == HDD_BUS_LPT) && (kind != DriveKind::Tape)) {
            /* The port's entry for the bridge the kind of drive uses most */
            const int bridge = (kind == DriveKind::Cd) ? HDD_LPT_BPCK : (kind == DriveKind::Removable) ? HDD_LPT_EPAT
                                                                                                       : HDD_LPT_ON26;
            for (int pass = 0; pass < 2; pass++) {
                for (int port = 0; port < PARALLEL_MAX; port++) {
                    if (!taken.contains(port) && ((pass == 1) || lptEnabled(draft, port)))
                        return port | (bridge << 2);
                }
            }
            return bridge << 2;
        }

        const Choices choices = channelChoices(kind, bus, type, draft, self, -1);
        for (const Choice &choice : choices) {
            if (choice.fits)
                return choice.value.toInt();
        }
        for (const Choice &choice : choices) {
            const int value = choice.value.toInt();
            if ((value != noChannel) && !taken.contains(trackOf(bus, value)))
                return value;
        }
        return 0;
    }

    /* Why a drive cannot go on a channel, or nothing */
    QString
    channelProblem(const Choices &channels, int channel)
    {
        const Choice *choice = find(channels, channel);
        if (!choice || (channel == noChannel))
            return tr("Pick a channel.");
        if (choice->fits)
            return {};
        if (choice->detail == inUse())
            return tr("Another drive is on that channel. Pick another.");
        return tr("Nothing on this machine connects that channel. Pick another, or add its controller.");
    }

    /* ---- Buses and models ---- */

    struct BusName {
        int         bus;
        const char *name;
    };

    QList<BusName>
    busesOf(DriveKind kind)
    {
        switch (kind) {
            case DriveKind::HardDisk:
                return {
                    { HDD_BUS_MFM,   "ST-506/ST-412 (MFM/RLL)" },
                    { HDD_BUS_SASI,  "SASI"                    },
                    { HDD_BUS_XTA,   "XTA"                     },
                    { HDD_BUS_ESDI,  "ESDI"                    },
                    { HDD_BUS_IDE,   "IDE"                     },
                    { HDD_BUS_ATAPI, "ATAPI"                   },
                    { HDD_BUS_SCSI,  "SCSI"                    },
                    { HDD_BUS_LPT,   "LPT"                     }
                };
            case DriveKind::Cd:
                return {
                    { CDROM_BUS_ATAPI,   "ATAPI"                 },
                    { CDROM_BUS_LPT,     "LPT"                   },
                    { CDROM_BUS_SCSI,    "SCSI"                  },
                    { CDROM_BUS_HITACHI, "Hitachi"               },
                    { CDROM_BUS_MITSUMI, "Mitsumi"               },
                    { CDROM_BUS_MKE,     "Panasonic/MKE"         },
                    { CDROM_BUS_CM100,   "Philips CM-100/CM-153" },
                    { CDROM_BUS_PHILIPS, "Philips/LMS"           },
                    { CDROM_BUS_SONY,    "Sony"                  }
                };
            case DriveKind::Mo:
                return {
                    { MO_BUS_ATAPI, "ATAPI" },
                    { MO_BUS_SCSI,  "SCSI"  }
                };
            case DriveKind::Removable:
                return {
                    { RDISK_BUS_ATAPI, "ATAPI" },
                    { RDISK_BUS_SCSI,  "SCSI"  },
                    { RDISK_BUS_LPT,   "LPT"   },
                    { RDISK_BUS_IDE,   "IDE"   }
                };
            case DriveKind::Tape:
                return {
                    { TAPE_BUS_ATAPI, "ATAPI" },
                    { TAPE_BUS_SCSI,  "SCSI"  },
                    { TAPE_BUS_LPT,   "LPT"   },
                    { TAPE_BUS_FDC,   "FDC"   }
                };
            case DriveKind::Md:
                return {
                    { MD_BUS_SCSI, "SCSI" }
                };
            default:
                return {};
        }
    }

    /* The buses of a kind; those nothing on the machine takes do not fit,
       but keep, the bus a drive is on, does */
    Choices
    busChoices(DriveKind kind, const Draft &draft, int keep)
    {
        Choices out;
        for (const BusName &b : busesOf(kind)) {
            Choice choice { b.bus, QString::fromLatin1(b.name) };
            choice.fits = (b.bus == keep) || busOn(b.bus, draft);
            if (!choice.fits)
                choice.detail = tr("No controller");
            out.append(choice);
        }
        return out;
    }

    bool
    cdTypeFits(int bus, int type)
    {
        const int  drive = cdrom_drive_types[type].bus_type;
        const bool known = (bus == CDROM_BUS_CM100) || (bus == CDROM_BUS_SONY) || (bus == CDROM_BUS_PHILIPS) || (bus == CDROM_BUS_HITACHI) || (bus == CDROM_BUS_MKE) || (bus == CDROM_BUS_ATAPI) || (bus == CDROM_BUS_SCSI) || (bus == CDROM_BUS_LPT);
        return known && ((drive == bus) || ((drive == BUS_TYPE_IDE) && (bus == CDROM_BUS_LPT)) || ((drive == BUS_TYPE_BOTH) && (bus != BUS_TYPE_MKE) && (bus != BUS_TYPE_HITACHI) && (bus != CDROM_BUS_PHILIPS) && (bus != CDROM_BUS_CM100) && (bus != CDROM_BUS_SONY)));
    }

    /* The CD drive models of a bus; a Mitsumi drive has none to pick */
    Choices
    cdTypeChoices(int bus)
    {
        Choices out;
        for (int type = 0; cdrom_drive_types[type].bus_type != BUS_TYPE_NONE; type++) {
            if (cdTypeFits(bus, type))
                out.append({ type, cdName(type) });
        }
        return out;
    }

    Choices
    speedChoices(int max, int turbo)
    {
        Choices out;
        for (int i = 1; i <= max; i++)
            out.append({ i, QStringLiteral("%1x").arg(i) });
        out.append({ turbo, tr("Turbo") });
        return out;
    }

    bool
    rdiskFits(int bus, int type)
    {
        if ((type < 0) || (type >= KNOWN_RDISK_DRIVE_TYPES))
            return false;
        const int drive = rdisk_drive_types[type].drive_type;
        /* On bus LPT an ATAPI drive sits behind one of the IDE bridges */
        if ((bus == RDISK_BUS_LPT) && rdisk_drive_type_supports_bus(drive, RDISK_BUS_ATAPI))
            return true;
        return rdisk_drive_type_supports_bus(drive, uint8_t(bus)) != 0;
    }

    bool
    tapeFits(int bus, int type)
    {
        if ((type < 0) || (type >= KNOWN_TAPE_DRIVE_TYPES))
            return false;
        switch (tape_drive_types[type].drive_type) {
            case TAPE_DRIVE_TYPE_SCSI_ATAPI:
                return (bus == TAPE_BUS_ATAPI) || (bus == TAPE_BUS_SCSI);
            case TAPE_DRIVE_TYPE_FDC:
                return bus == TAPE_BUS_FDC;
            case TAPE_DRIVE_TYPE_LPT:
                return bus == TAPE_BUS_LPT;
            default:
                return false;
        }
    }

    /* The models of a removable kind; those not made for the bus do not
       fit */
    Choices
    modelChoices(DriveKind kind, int bus)
    {
        Choices out;
        switch (kind) {
            case DriveKind::Mo:
                for (int i = 0; i < KNOWN_MO_DRIVE_TYPES; i++)
                    out.append({ i, typeName(mo_drive_types[i]) });
                break;
            case DriveKind::Removable:
                for (int i = 0; i < KNOWN_RDISK_DRIVE_TYPES; i++) {
                    Choice choice { i, typeName(rdisk_drive_types[i]) };
                    choice.fits = rdiskFits(bus, i);
                    out.append(choice);
                }
                break;
            case DriveKind::Tape:
                for (int i = 0; i < KNOWN_TAPE_DRIVE_TYPES; i++) {
                    Choice choice { i, typeName(tape_drive_types[i]) };
                    choice.fits = tapeFits(bus, i);
                    out.append(choice);
                }
                break;
            case DriveKind::Md:
                for (int i = 0; i < KNOWN_MD_DRIVE_TYPES; i++)
                    out.append({ i, typeName(md_drive_types[i]) });
                break;
            default:
                break;
        }
        return out;
    }

    Choices
    floppyTypes()
    {
        Choices out;
        for (int type = 1;; type++) {
            const char *name = fdd_getname(type);
            if (!name || !name[0])
                break;
            out.append({ type, trName(name) });
        }
        return out;
    }

    /* The drive sounds that fit a floppy drive: those of its track count */
    Choices
    floppySounds(int type)
    {
        Choices out;
#ifndef DISABLE_FDD_AUDIO
        const int count = fdd_audio_get_profile_count();
        if (!count || !type)
            return out;
        const bool forty = fdd_get_type_max_track(type) <= 43;
        for (int i = 0; i < count; i++) {
            const char                       *name    = fdd_audio_get_profile_name(i);
            const fdd_audio_profile_config_t *profile = fdd_audio_get_profile(i);
            if (name && profile && ((profile->total_tracks == 0) || (forty && (profile->total_tracks == 40)) || (!forty && (profile->total_tracks == 80))))
                out.append({ i, trName(name) });
        }
#else
        (void) type;
#endif
        return out;
    }

    /* ---- Hard disks ---- */

    bool
    generic(int bus, int speed)
    {
        return ((bus == HDD_BUS_IDE) || (bus == HDD_BUS_ATAPI) || (bus == HDD_BUS_SCSI) || (bus == HDD_BUS_LPT)) && hdd_preset_is_generic(speed);
    }

    Choices
    presetChoices(int bus, int channel, const Draft &draft)
    {
        const char *controller = (bus == HDD_BUS_SCSI) ? scsiOwner(draft, channel) : nullptr;
        Choices     out;
        for (int i = 0; i < hdd_preset_get_num(); i++) {
            Choice choice { i, trName(hdd_preset_getname(i)) };
            choice.fits = (bus != HDD_BUS_SCSI) || hdd_preset_allowed_for_scsi_controller(i, controller);
            out.append(choice);
        }
        return out;
    }

    /* The drive sounds of the model's speed */
    Choices
    hardDiskSounds(int speed)
    {
        Choices        out;
        const uint32_t rpm = hdd_preset_get_rpm(speed);
        for (int i = 0; i < hdd_audio_get_profile_count(); i++) {
            const char    *name       = hdd_audio_get_profile_name(i);
            const uint32_t profileRpm = hdd_audio_get_profile_rpm(i);
            if (name && ((profileRpm == 0) || (profileRpm == rpm)))
                out.append({ i, trName(name) });
        }
        return out;
    }

    struct Limits {
        int sectors;
        int heads;
        int cylinders;
    };

    /* What a bus's controllers can address */
    Limits
    limitsOf(int bus, bool existing)
    {
        switch (bus) {
            case HDD_BUS_MFM:
                return { 26, 15, 2047 }; /* 17 for MFM, 26 for RLL */
            case HDD_BUS_SASI:
                /* An image there already may be a 256-byte one with extra
                   cylinders, or a 512-byte one */
                return existing ? Limits { 255, 255, 266305 } : Limits { 33, 8, 665 };
            case HDD_BUS_XTA:
                return { 63, 16, 1023 };
            case HDD_BUS_ESDI:
                return { 99, 16, 266305 };
            default:
                return { 255, 255, 266305 };
        }
    }

    constexpr int customType  = 127;
    constexpr int customLarge = 128;

    Choices
    tableChoices()
    {
        Choices out;
        for (int i = 0; i < 127; i++) {
            const quint64 size = quint64(hdd_table[i][0]) * hdd_table[i][1] * hdd_table[i][2];
            out.append({ i, tr("%1 MB (CHS: %2, %3, %4)").arg(size >> 11).arg(hdd_table[i][0]).arg(hdd_table[i][1]).arg(hdd_table[i][2]) });
        }
        out.append({ customType, tr("Custom…") });
        out.append({ customLarge, tr("Custom (large)…") });
        return out;
    }

    int
    tableEntry(int c, int h, int s)
    {
        int entry = customType;
        for (int i = 0; i < 127; i++) {
            if ((uint32_t(c) == hdd_table[i][0]) && (uint32_t(h) == hdd_table[i][1]) && (uint32_t(s) == hdd_table[i][2]))
                entry = i;
        }
        if ((entry == customType) && (h == 16) && (s == 63))
            entry = customLarge;
        return entry;
    }

    Choices
    formatChoices()
    {
        return {
            { IMG_FMT_RAW,         tr("Raw image (.img)")        },
            { IMG_FMT_HDI,         tr("HDI image (.hdi)")        },
            { IMG_FMT_HDX,         tr("HDX image (.hdx)")        },
            { IMG_FMT_VHD_FIXED,   tr("Fixed-size VHD (.vhd)")   },
            { IMG_FMT_VHD_DYNAMIC, tr("Dynamic-size VHD (.vhd)") },
            { IMG_FMT_VHD_DIFF,    tr("Differencing VHD (.vhd)") }
        };
    }

    QString
    suffixOf(int format)
    {
        switch (format) {
            case IMG_FMT_HDI:
                return QStringLiteral("hdi");
            case IMG_FMT_HDX:
                return QStringLiteral("hdx");
            case IMG_FMT_VHD_FIXED:
            case IMG_FMT_VHD_DYNAMIC:
            case IMG_FMT_VHD_DIFF:
                return QStringLiteral("vhd");
            default:
                return {};
        }
    }

    /* The file kinds of a new image, the chosen format's first */
    QStringList
    newFilters(int format)
    {
        const QStringList all { tr("Raw image (*.img)"), tr("HDI image (*.hdi)"), tr("HDX image (*.hdx)"),
                                tr("Fixed-size VHD (*.vhd)"), tr("Dynamic-size VHD (*.vhd)"), tr("Differencing VHD (*.vhd)") };
        QStringList       filters = all;
        if ((format >= 0) && (format < all.size()))
            filters.move(format, 0);
        return filters;
    }

    QString
    imageKind(int type)
    {
        switch (type) {
            case HDD_IMAGE_HDI:
                return tr("HDI image");
            case HDD_IMAGE_HDX:
                return tr("HDX image");
            case HDD_IMAGE_VHD:
                return QStringLiteral("VHD");
            case HDD_IMAGE_NHD:
                return tr("NHD image");
            default:
                return tr("raw image");
        }
    }

    bool
    isNew(const QVariantMap &v)
    {
        return v.value(k::mode).toString() == modeNew;
    }

    void
    geometryOf(const QVariantMap &v, int &c, int &h, int &s)
    {
        const QVariantList g = v.value(k::geometry).toList();
        c                    = g.value(0).toInt();
        h                    = g.value(1).toInt();
        s                    = g.value(2).toInt();
    }

    void
    setGeometry(QVariantMap &v, int c, int h, int s)
    {
        v.insert(k::geometry, QVariantList { c, h, s });
    }

    /* A new SASI HDI stores 256-byte sectors, as it travels between
       emulators */
    int
    sectorOf(const QVariantMap &v)
    {
        if (isNew(v))
            return ((v.value(k::bus).toInt() == HDD_BUS_SASI) && (v.value(k::format).toInt() == IMG_FMT_HDI)) ? 256 : 512;
        const int probed = v.value(k::sector).toInt();
        return (probed > 0) ? probed : 512;
    }

    quint64
    bytesOf(const QVariantMap &v)
    {
        int c, h, s;
        geometryOf(v, c, h, s);
        return quint64(c) * quint64(h) * quint64(s) * quint64(sectorOf(v));
    }

    /* The size in MB the geometry gives; a SASI drive's is just under its
       nominal size, so it is rounded up */
    int
    sizeOf(const QVariantMap &v)
    {
        const quint64 bytes = bytesOf(v);
        return int((isNew(v) && (sectorOf(v) == 256)) ? ((bytes + 0xfffff) >> 20) : (bytes >> 20));
    }

    /* Keeps the geometry within what the bus addresses; true when it had to
       change it */
    bool
    clampGeometry(QVariantMap &v)
    {
        const Limits limits = limitsOf(v.value(k::bus).toInt(), !isNew(v));
        int          c, h, s;
        geometryOf(v, c, h, s);
        const int cc = std::clamp(c, 1, limits.cylinders);
        const int hh = std::clamp(h, 1, limits.heads);
        const int ss = std::clamp(s, 1, limits.sectors);
        setGeometry(v, cc, hh, ss);
        v.insert(k::preset, tableEntry(cc, hh, ss));
        return (cc != c) || (hh != h) || (ss != s);
    }

    void
    settleGeometry(QVariantMap &v)
    {
        clampGeometry(v);
        v.insert(k::size, sizeOf(v));
    }

    /* A size gives the geometry; a new SASI HDI keeps to the clean sizes
       the board's BIOS offers. The size stays as typed unless the bus
       cannot hold it. */
    void
    sizeGeometry(QVariantMap &v, uint32_t size)
    {
        uint32_t c = 0, h = 0, s = 0;
        if ((v.value(k::bus).toInt() == HDD_BUS_SASI) && (v.value(k::format).toInt() == IMG_FMT_HDI)) {
            if (size <= 5) {
                c = 153;
                h = 4;
            } else if (size <= 10) {
                c = 310;
                h = 4;
            } else if (size <= 15) {
                c = 310;
                h = 6;
            } else if (size <= 20) {
                c = 310;
                h = 8;
            } else if (size <= 30) {
                c = 615;
                h = 6;
            } else {
                c = 615;
                h = 8;
            }
            s = 33;
        } else
            hdd_image_calc_chs(&c, &h, &s, size);
        setGeometry(v, int(c), int(h), int(s));
        if (clampGeometry(v))
            v.insert(k::size, sizeOf(v));
    }

    /* Until the user gives a size, a new disk is the usual one for its bus */
    void
    startSize(QVariantMap &v)
    {
        const hardware::DiskStart start = hardware::newDiskStart(v.value(k::bus).toInt());
        if (start.megabytes > 0) {
            v.insert(k::size, start.megabytes);
            sizeGeometry(v, uint32_t(start.megabytes));
        } else {
            setGeometry(v, int(start.cylinders), int(start.heads), int(start.sectors));
            settleGeometry(v);
        }
    }

    /* A path as the emulator keeps it: relative ones are in the machine's
       folder */
    QString
    absolute(const QString &path)
    {
        const QFileInfo info(path);
        if (path.isEmpty() || !info.isRelative())
            return path;
        return QString::fromUtf8(usr_path) + path;
    }

    /* Where a new image goes: the name given, with its format's suffix
       when it has another, in the machine's folder when relative */
    QString
    newImagePath(const QVariantMap &v)
    {
        QString       path   = v.value(k::file).toString().trimmed();
        const QString suffix = suffixOf(v.value(k::format).toInt());
        if (!suffix.isEmpty() && (QFileInfo(path).suffix().compare(suffix, Qt::CaseInsensitive) != 0))
            path = QStringLiteral("%1.%2").arg(path, suffix);
        return absolute(path);
    }

    /* A new image would take the place of a file already there, which the
       form says before it is made */
    bool
    replacesFile(const QVariantMap &v)
    {
        if (!isNew(v) || v.value(k::file).toString().trimmed().isEmpty())
            return false;
        const QString path = newImagePath(v);
        return QFileInfo::exists(path) && !plat_is_block_device(path.toUtf8().constData());
    }

    /* The disks made in this run, which are empty until the machine
       partitions and formats them */
    QSet<QString> &
    madeDisks()
    {
        static QSet<QString> made;
        return made;
    }

    /* ---- The dialogs ---- */

    /* What a drive dialog works on: the drive, and, while a disk is being
       made, how far it got */
    struct Editor {
        explicit Editor(Host &host)
            : host(host)
        {
        }

        Host     &host;
        DriveKind kind   = DriveKind::HardDisk;
        int       slot   = -1;
        bool      adding = false;
        /* Where the drive was when the dialog opened: it stays pickable */
        int        keepBus     = -1;
        int        keepChannel = -1;
        FieldForm *form        = nullptr;

        QElapsedTimer clock;
        quint64       total = 0;

        QString key() const { return (slot < 0) ? QString() : driveKey(kind, slot); }
        int     keep(int bus) const { return (bus == keepBus) ? keepChannel : -1; }
    };
    using EditorRef = std::shared_ptr<Editor>;

    void
    store(Editor &e, const QVariantMap &drive)
    {
        if (e.adding)
            e.host.set(e.key(), drive);
        else
            e.host.set(e.key(), drive);
    }

    int
    freeSlot(DriveKind kind, const Draft &draft)
    {
        if ((kind == DriveKind::Floppy) && (floppyLayout(draft) != Floppies::Free))
            return -1;
        for (const DriveSlots &kinds : driveKinds()) {
            if (kinds.kind != kind)
                continue;
            for (int i = 0; i < kinds.count; i++) {
                if (!hasDrive(kind, draft.value(driveKey(kind, i)).toMap()))
                    return i;
            }
        }
        return -1;
    }

    /* -- Hard disk -- */

    /* Reads the image the file names: its geometry and sector size, or why
       it cannot be used */
    void
    probe(const Editor &e, QVariantMap &v)
    {
        v.remove(k::problem);
        v.remove(k::info);
        v.insert(k::stamp, false);
        const QString file = v.value(k::file).toString();
        if (file.isEmpty())
            return;

        const QByteArray path = absolute(file).toUtf8();
        hdd_image_info_t info {};
        const int        result = hdd_image_probe(path.constData(), &info);
        if (result == HDD_IMAGE_ERR_VHD_TIMESTAMP) {
            v.insert(k::stamp, true);
            return;
        }
        if (result != HDD_IMAGE_OK) {
            if (plat_is_block_device(path.constData()))
                v.insert(k::problem, tr("The device could not be read. Make sure you may use it."));
            else if ((result == HDD_IMAGE_ERR_UNSUPPORTED) || (result == HDD_IMAGE_ERR_TRUNCATED))
                v.insert(k::problem, tr("This is not a disk image the emulator takes: its header is not one it knows, or its sectors are an odd size."));
            else
                v.insert(k::problem, tr("The image could not be read. Make sure it is there and you may read it."));
            return;
        }

        Limits limits = limitsOf(v.value(k::bus).toInt(), true);
        if (info.is_block_device && ((int(info.spt) > limits.sectors) || (int(info.heads) > limits.heads) || (int(info.cylinders) > limits.cylinders))) {
            v.insert(k::problem, tr("The device is too large to use as a hard disk."));
            return;
        }
        /* A 256-byte HDI or NHD image is a SASI disk */
        if ((info.sector_size == 256) && ((info.type == HDD_IMAGE_HDI) || (info.type == HDD_IMAGE_NHD)) && (v.value(k::bus).toInt() != HDD_BUS_SASI)) {
            v.insert(k::bus, int(HDD_BUS_SASI));
            v.insert(k::channel, nextFree(DriveKind::HardDisk, HDD_BUS_SASI, 0, e.host.draft(), e.key()));
            limits = limitsOf(HDD_BUS_SASI, true);
        }
        if (!info.spt || !info.heads || !info.cylinders || (int(info.spt) > limits.sectors) || (int(info.heads) > limits.heads) || (int(info.cylinders) > limits.cylinders)) {
            v.insert(k::problem, tr("The image's geometry is more than this bus can address."));
            return;
        }

        setGeometry(v, int(info.cylinders), int(info.heads), int(info.spt));
        v.insert(k::sector, int(info.sector_size ? info.sector_size : 512));
        v.insert(k::raw, int(info.is_block_device ? 1 : 0));
        settleGeometry(v);
        const quint64 bytes = info.size_bytes ? info.size_bytes : bytesOf(v);
        v.insert(k::info, QStringLiteral("%1 · %2").arg(sizeText(bytes), info.is_block_device ? tr("device") : imageKind(info.type)));
    }

    /* After the bus or channel changed: the model must suit the SCSI card,
       which may also want its drives to say NEC */
    void
    settleModel(const Editor &e, QVariantMap &v)
    {
        const int bus     = v.value(k::bus).toInt();
        const int channel = v.value(k::channel).toInt();
        int       speed   = v.value(k::speed).toInt();
        if (bus == HDD_BUS_SCSI) {
            const char *controller = scsiOwner(e.host.draft(), channel);
            if (!hdd_preset_allowed_for_scsi_controller(speed, controller))
                speed = hdd_preset_resolve_for_scsi_controller(speed, controller);
            if (generic(bus, speed) && hdd_scsi_controller_requires_nec_scsi1(controller))
                v.insert(k::vendor, QStringLiteral("NEC"));
        }
        if (speed != v.value(k::speed).toInt()) {
            v.insert(k::speed, speed);
            v.insert(k::audio, 0);
        }
    }

    QVariantMap
    hardDiskValues(const Editor &e, const QVariantMap &drive)
    {
        const Draft draft = e.host.draft();
        QVariantMap v     = drive;
        v.insert(k::format, int(IMG_FMT_VHD_DYNAMIC));
        v.insert(k::parent, QString());
        v.insert(k::blocks, int(HDD_VHD_BLOCK_LARGE));
        v.insert(k::sasi, false);
        v.insert(k::stamp, false);
        /* A drive's own size counts as given: a new image for it keeps it */
        v.insert(k::sized, !drive.isEmpty());
        if (!drive.isEmpty()) {
            v.insert(k::mode, modeExisting);
            v.insert(k::original, drive.value(k::file).toString());
            setGeometry(v, drive.value(k::c).toInt(), drive.value(k::h).toInt(), drive.value(k::s).toInt());
            v.insert(k::sector, 512);
            probe(e, v);
            /* Its own image may be gone: the drive's other settings can still change */
            if (v.contains(k::problem))
                setGeometry(v, drive.value(k::c).toInt(), drive.value(k::h).toInt(), drive.value(k::s).toInt());
            settleGeometry(v);
            return v;
        }

        /* A new image, on IDE, of the usual size there */
        const int bus = HDD_BUS_IDE;
        v.insert(k::mode, modeNew);
        v.insert(k::original, QString());
        v.insert(k::file, QString());
        v.insert(k::bus, bus);
        v.insert(k::channel, nextFree(DriveKind::HardDisk, bus, 0, draft, e.key()));
        v.insert(k::speed, firstFitting(presetChoices(bus, v.value(k::channel).toInt(), draft), 0));
        v.insert(k::audio, 0);
        v.insert(k::block, 0);
        v.insert(k::vendor, QString());
        v.insert(k::model, QString());
        v.insert(k::version, QString());
        v.insert(k::wp, 0);
        v.insert(k::raw, 0);
        v.insert(k::sector, 512);
        startSize(v);
        return v;
    }

    /* The drive the dialog's values describe */
    QVariantMap
    hardDiskOf(const QVariantMap &v)
    {
        int c, h, s;
        geometryOf(v, c, h, s);
        const QString file = absolute(v.value(k::file).toString());
        const bool    same = file == v.value(k::original).toString();
        return QVariantMap {
            { k::bus,     v.value(k::bus).toInt()              },
            { k::channel, v.value(k::channel).toInt()          },
            { k::file,    file                                 },
            { k::c,       c                                    },
            { k::h,       h                                    },
            { k::s,       s                                    },
            { k::speed,   v.value(k::speed).toInt()            },
            { k::audio,   v.value(k::audio).toInt()            },
            { k::block,   same ? v.value(k::block).toInt() : 0 },
            { k::vendor,  v.value(k::vendor).toString()        },
            { k::model,   v.value(k::model).toString()         },
            { k::version, v.value(k::version).toString()       },
            { k::wp,      same ? v.value(k::wp).toInt() : 0    },
            { k::raw,     v.value(k::raw).toInt()              },
        };
    }

    QList<QVariantMap>
    hardDiskFields(const Editor &e, const QVariantMap &v)
    {
        const Draft draft   = e.host.draft();
        const bool  fresh   = isNew(v);
        const int   format  = v.value(k::format).toInt();
        const bool  diff    = fresh && (format == IMG_FMT_VHD_DIFF);
        const int   bus     = v.value(k::bus).toInt();
        const int   channel = v.value(k::channel).toInt();
        const int   speed   = v.value(k::speed).toInt();

        QList<QVariantMap> fields;

        QVariantMap mode = field(k::mode, QStringLiteral("segmented"), tr("Disk"), v.value(k::mode));
        mode.insert(QStringLiteral("choices"), listOf({
                                                   { modeNew,      tr("A new image")             },
                                                   { modeExisting, tr("An image I already have") }
        }));
        fields << mode;

        QVariantMap file = field(k::file, QStringLiteral("file"), tr("File"), v.value(k::file));
        file.insert(QStringLiteral("mode"), fresh ? QStringLiteral("save") : QStringLiteral("open"));
        if (replacesFile(v))
            file.insert(QStringLiteral("warn"), true);
        file.insert(QStringLiteral("filters"), fresh ? newFilters(format) : hardDiskFilters());
        file.insert(QStringLiteral("placeholder"), fresh ? tr("Where to make the image") : tr("The image to use"));
        if (!fresh && v.contains(k::info))
            file.insert(QStringLiteral("help"), v.value(k::info));
        fields << file;

        if (replacesFile(v)) {
            QVariantMap note = field(QStringLiteral("replaceNote"), QStringLiteral("note"),
                                     tr("%1 is already there. Creating the disk replaces it, and what it holds is lost.").arg(QFileInfo(newImagePath(v)).fileName()));
            note.insert(QStringLiteral("warn"), true);
            fields << note;
        }
        if (!fresh && v.contains(k::problem)) {
            QVariantMap note = field(QStringLiteral("problemNote"), QStringLiteral("note"), v.value(k::problem).toString());
            note.insert(QStringLiteral("warn"), true);
            fields << note;
        }
        if (!fresh && v.value(k::stamp).toBool()) {
            QVariantMap note = field(QStringLiteral("stampNote"), QStringLiteral("note"),
                                     tr("This differencing image's timestamps do not match its parent's. The parent may have changed after the "
                                        "image was made, or the files were moved or copied."));
            note.insert(QStringLiteral("warn"), true);
            fields << note;
            QVariantMap fix = field(k::fix, QStringLiteral("button"));
            fix.insert(QStringLiteral("text"), tr("Fix the timestamps"));
            fix.insert(QStringLiteral("action"), k::fix);
            fields << fix;
        }

        if (fresh) {
            if (!diff) {
                QVariantMap size = field(k::size, QStringLiteral("size"), tr("Size"), v.value(k::size));
                size.insert(QStringLiteral("units"), QVariantList {
                                                         QVariantMap { { QStringLiteral("text"), tr("MB") }, { QStringLiteral("factor"), 1 }    },
                                                          QVariantMap { { QStringLiteral("text"), tr("GB") }, { QStringLiteral("factor"), 1024 } }
                });
                fields << size;
            }
            fields << choiceField(k::format, tr("Format"), format, formatChoices());
            if (diff) {
                QVariantMap parent = field(k::parent, QStringLiteral("file"), tr("Parent image"), v.value(k::parent));
                parent.insert(QStringLiteral("filters"), QStringList { tr("VHD files (*.vhd)"), tr("All files (*)") });
                parent.insert(QStringLiteral("help"), tr("The new image keeps only what differs from it."));
                fields << parent;
            }
        }

        const bool blocks = fresh && (format >= IMG_FMT_VHD_DYNAMIC);
        if (!diff || blocks) {
            const QString fold = QStringLiteral("geometryFold");
            fields << foldField(fold, tr("Geometry and blocks"));
            if (!diff) {
                QVariantMap table = choiceField(k::preset, tr("Drive type"), v.value(k::preset), tableChoices());
                table.insert(QStringLiteral("fold"), fold);
                fields << table;

                const Limits limits   = limitsOf(bus, !fresh);
                QVariantMap  geometry = field(k::geometry, QStringLiteral("numbers"), tr("Geometry"), v.value(k::geometry));
                geometry.insert(QStringLiteral("labels"), QStringList { tr("C"), tr("H"), tr("S") });
                geometry.insert(QStringLiteral("min"), QVariantList { 1, 1, 1 });
                geometry.insert(QStringLiteral("max"), QVariantList { limits.cylinders, limits.heads, limits.sectors });
                geometry.insert(QStringLiteral("help"), tr("Cylinders, heads and sectors per track. %1 at %2 bytes a sector.").arg(sizeText(bytesOf(v))).arg(sectorOf(v)));
                geometry.insert(QStringLiteral("fold"), fold);
                fields << geometry;
            }
            if (blocks) {
                QVariantMap block = choiceField(k::blocks, tr("Block size"), v.value(k::blocks),
                                                {
                                                    { int(HDD_VHD_BLOCK_LARGE), tr("Large blocks (2 MB)")   },
                                                    { int(HDD_VHD_BLOCK_SMALL), tr("Small blocks (512 KB)") }
                });
                block.insert(QStringLiteral("fold"), fold);
                fields << block;
            }
        }

        fields << field(QStringLiteral("where"), QStringLiteral("heading"), tr("Where it plugs in"));

        QVariantMap busField = choiceField(k::bus, tr("Bus"), bus, busChoices(DriveKind::HardDisk, draft, e.keepBus));
        busField.insert(QStringLiteral("fitNote"), tr("Only those something on this machine connects."));
        fields << busField;

        QVariantMap channelField = choiceField(k::channel, tr("Channel"), channel,
                                               channelChoices(DriveKind::HardDisk, bus, 0, draft, e.key(), e.keep(bus)));
        channelField.insert(QStringLiteral("fitNote"), tr("Only free channels."));
        fields << channelField;

        QVariantMap model = choiceField(k::speed, tr("Model"), speed, presetChoices(bus, channel, draft));
        model.insert(QStringLiteral("fitNote"), tr("Only those this SCSI card takes."));
        fields << model;

        const Choices sounds = hardDiskSounds(speed);
        if (!sounds.isEmpty())
            fields << choiceField(k::audio, tr("Drive sounds"), v.value(k::audio), sounds);

        if (generic(bus, speed)) {
            const QString fold = QStringLiteral("nameFold");
            const bool    nec  = (bus == HDD_BUS_SCSI) && hdd_scsi_controller_requires_nec_scsi1(scsiOwner(draft, channel));
            fields << foldField(fold, tr("The name it reports"));
            QVariantMap vendor = field(k::vendor, QStringLiteral("text"), tr("Brand"), v.value(k::vendor));
            vendor.insert(QStringLiteral("fold"), fold);
            vendor.insert(QStringLiteral("enabled"), !nec);
            vendor.insert(QStringLiteral("placeholder"), tr("Up to 8 letters"));
            if (nec)
                vendor.insert(QStringLiteral("help"), tr("This SCSI card takes only drives that say NEC."));
            QVariantMap name = field(k::model, QStringLiteral("text"), tr("Name"), v.value(k::model));
            name.insert(QStringLiteral("fold"), fold);
            name.insert(QStringLiteral("placeholder"), tr("Up to 40 letters"));
            QVariantMap revision = field(k::version, QStringLiteral("text"), tr("Revision"), v.value(k::version));
            revision.insert(QStringLiteral("fold"), fold);
            revision.insert(QStringLiteral("placeholder"), tr("Up to 4 letters"));
            fields << vendor << name << revision;
        }
        return fields;
    }

    void
    hardDiskFollow(const Editor &e, const QString &key, QVariantMap &v)
    {
        const bool fresh = isNew(v);
        if (key == k::mode) {
            /* A new image is made where the user says; one there already is read */
            v.insert(k::file, fresh ? QString() : v.value(k::original).toString());
            v.remove(k::problem);
            v.remove(k::info);
            v.insert(k::stamp, false);
            if (!fresh)
                probe(e, v);
            if (fresh && !v.value(k::sized).toBool())
                startSize(v);
            else
                settleGeometry(v);
        } else if (key == k::file) {
            if (fresh) {
                /* The file's kind picks the format, as the old dialog's filter did */
                const QString suffix = QFileInfo(v.value(k::file).toString()).suffix().toLower();
                const int     format = v.value(k::format).toInt();
                if (suffix == QLatin1String("img"))
                    v.insert(k::format, int(IMG_FMT_RAW));
                else if (suffix == QLatin1String("hdi"))
                    v.insert(k::format, int(IMG_FMT_HDI));
                else if (suffix == QLatin1String("hdx"))
                    v.insert(k::format, int(IMG_FMT_HDX));
                else if ((suffix == QLatin1String("vhd")) && (format < IMG_FMT_VHD_FIXED))
                    v.insert(k::format, int(IMG_FMT_VHD_DYNAMIC));
                settleGeometry(v);
            } else
                probe(e, v);
        } else if (key == k::size) {
            v.insert(k::sized, true);
            sizeGeometry(v, uint32_t(std::max(0, v.value(k::size).toInt())));
        } else if (key == k::geometry) {
            v.insert(k::sized, true);
            settleGeometry(v);
        } else if (key == k::preset) {
            v.insert(k::sized, true);
            const int entry = v.value(k::preset).toInt();
            int       c, h, s;
            geometryOf(v, c, h, s);
            if ((entry >= 0) && (entry < customType))
                setGeometry(v, int(hdd_table[entry][0]), int(hdd_table[entry][1]), int(hdd_table[entry][2]));
            else if (entry == customLarge)
                setGeometry(v, c, 16, 63);
            settleGeometry(v);
            /* Custom… keeps the geometry, and says so */
            if ((entry == customType) || (entry == customLarge))
                v.insert(k::preset, entry);
        } else if (key == k::format) {
            v.insert(k::sasi, false);
            settleGeometry(v);
        } else if (key == k::bus) {
            const int bus    = v.value(k::bus).toInt();
            const int format = v.value(k::format).toInt();
            if (fresh) {
                /* New PC-9801-27 media are HDIs */
                if ((bus == HDD_BUS_SASI) && (v.value(k::format).toInt() == IMG_FMT_VHD_DYNAMIC)) {
                    v.insert(k::format, int(IMG_FMT_HDI));
                    v.insert(k::sasi, true);
                } else if ((bus != HDD_BUS_SASI) && v.value(k::sasi).toBool()) {
                    v.insert(k::format, int(IMG_FMT_VHD_DYNAMIC));
                    v.insert(k::sasi, false);
                }
            }
            /* The usual size follows the bus until the user gives one; a
               given size stays unless the bus cannot hold it, and keeps to
               a SASI HDI's clean sizes */
            if (!fresh)
                settleGeometry(v);
            else if (!v.value(k::sized).toBool())
                startSize(v);
            else if (bus == HDD_BUS_SASI)
                sizeGeometry(v, uint32_t(std::max(0, v.value(k::size).toInt())));
            else if (clampGeometry(v) || (v.value(k::format).toInt() != format))
                v.insert(k::size, sizeOf(v));
            v.insert(k::channel, (bus == e.keepBus) ? e.keepChannel : nextFree(DriveKind::HardDisk, bus, 0, e.host.draft(), e.key()));
            settleModel(e, v);
        } else if (key == k::channel) {
            settleModel(e, v);
        } else if (key == k::speed) {
            v.insert(k::audio, 0);
            settleModel(e, v);
        } else if ((key == k::vendor) || (key == k::model) || (key == k::version)) {
            const int most = (key == k::vendor) ? 8 : (key == k::model) ? 40
                                                                        : 4;
            v.insert(key, v.value(key).toString().left(most));
            settleModel(e, v);
        }
    }

    void
    hardDiskPress(const Editor &e, const QString &key, QVariantMap &v)
    {
        if (key != k::fix)
            return;
        const QByteArray path = absolute(v.value(k::file).toString()).toUtf8();
        if (hdd_image_fix_vhd_timestamp(path.constData()) != HDD_IMAGE_OK) {
            v.insert(k::stamp, false);
            v.insert(k::problem, tr("The timestamps could not be fixed."));
            return;
        }
        probe(e, v);
    }

    QString
    hardDiskCheck(const Editor &e, const QVariantMap &v)
    {
        const bool    fresh  = isNew(v);
        const int     format = v.value(k::format).toInt();
        const QString file   = v.value(k::file).toString();
        if (fresh) {
            if (file.isEmpty())
                return tr("Choose where to make the image.");
            if (replacesFile(v)) {
                /* Only a file no other drive of the machine reads */
                const QString path  = newImagePath(v);
                const Draft   draft = e.host.draft();
                for (int i = 0; i < HDD_NUM; i++) {
                    const QString key = driveKey(DriveKind::HardDisk, i);
                    if ((key != e.key()) && (absolute(draft.value(key).toMap().value(k::file).toString()) == path))
                        return tr("Another drive of this machine uses that file.");
                }
                if ((format == IMG_FMT_VHD_DIFF) && (absolute(v.value(k::parent).toString()) == path))
                    return tr("The new image cannot take its parent's place.");
            }
            if (format == IMG_FMT_VHD_DIFF) {
                if (v.value(k::parent).toString().isEmpty())
                    return tr("Choose the parent image.");
            } else {
                const quint64 bytes = bytesOf(v);
                if (bytes > 0x1FFFFFFE00ULL)
                    return tr("Disk images cannot be larger than 127 GB.");
                if ((format == IMG_FMT_HDI) && (bytes >= 0x100000000ULL))
                    return tr("HDI disk images cannot be larger than 4 GB.");
            }
        } else {
            if (file.isEmpty())
                return tr("Choose the image to use.");
            /* The drive's own image may be gone; another one must be read */
            const bool own = absolute(file) == v.value(k::original).toString();
            if (v.value(k::stamp).toBool() && !own)
                return tr("Fix the timestamps first.");
            if (v.contains(k::problem) && !own)
                return v.value(k::problem).toString();
        }
        const int bus = v.value(k::bus).toInt();
        return channelProblem(channelChoices(DriveKind::HardDisk, bus, 0, e.host.draft(), e.key(), e.keep(bus)), v.value(k::channel).toInt());
    }

    QString
    progressText(const Editor &e, int percent)
    {
        const quint64 total = e.total;
        const quint64 done  = total * quint64(std::clamp(percent, 0, 100)) / 100;
        QString       amount;
        if (total >= (quint64(1) << 30))
            amount = QString::number(double(done) / double(quint64(1) << 30), 'f', 1);
        else
            amount = QString::number(done >> 20);
        QString text = tr("%1 of %2").arg(amount, sizeText(total));

        const qint64 elapsed = e.clock.elapsed();
        if ((percent >= 2) && (percent < 100) && (elapsed > 1500)) {
            const qint64 left = elapsed * (100 - percent) / percent / 1000;
            if (left < 60)
                text += QStringLiteral(" · ") + tr("about %n second(s) left", int(std::max<qint64>(left, 1)));
            else
                text += QStringLiteral(" · ") + tr("about %n minute(s) left", int((left + 59) / 60));
        }
        return text;
    }

    /* Makes the new image, then keeps the drive; ImageMaker works off the
       GUI thread while the dialog shows how far it got */
    QString
    makeHardDisk(const EditorRef &e, const QVariantMap &v)
    {
        const int        format = v.value(k::format).toInt();
        const QString    path   = newImagePath(v);
        const QByteArray bytes  = path.toUtf8();
        if (plat_is_block_device(bytes.constData()))
            return tr("That is a device. Use it as \"An image I already have\".");

        int c, h, s;
        geometryOf(v, c, h, s);
        QVariantMap made = v;
        made.insert(k::file, path);
        made.insert(k::original, QString());

        const QString parent = (format == IMG_FMT_VHD_DIFF) ? absolute(v.value(k::parent).toString()) : QString();
        const int     blocks = (format >= IMG_FMT_VHD_DYNAMIC) ? v.value(k::blocks).toInt() : 0;

        ImageMaker::Plan plan;
        plan.path       = path;
        plan.format     = format;
        plan.cylinders  = uint32_t(c);
        plan.heads      = uint32_t(h);
        plan.sectors    = uint32_t(s);
        plan.blockSize  = uint32_t(blocks);
        plan.parent     = parent;
        plan.sectorSize = uint32_t(sectorOf(v));
        /* The form said so, and its button says Replace */
        plan.replace = replacesFile(v);
        made.insert(k::sector, int(plan.sectorSize));

        auto *maker = new ImageMaker(e->form);
        QObject::connect(maker, &ImageMaker::progressed, e->form, [e](int percent) {
            /* A differencing image has no size of its own to count up to */
            if (e->total)
                e->form->setProgress(percent / 100.0, progressText(*e, percent));
        });
        QObject::connect(maker, &ImageMaker::finished, e->form, [e, maker, made, format](const QString &error) mutable {
            maker->deleteLater();
            if (!error.isEmpty()) {
                e->form->finish(error);
                return;
            }
            /* A VHD may round the geometry, and a differencing one takes its
               parent's */
            if (format >= IMG_FMT_VHD_FIXED) {
                const QByteArray path = made.value(k::file).toString().toUtf8();
                hdd_image_info_t info {};
                if ((hdd_image_probe(path.constData(), &info) == HDD_IMAGE_OK) && info.cylinders && info.heads && info.spt)
                    setGeometry(made, int(info.cylinders), int(info.heads), int(info.spt));
            }
            madeDisks().insert(made.value(k::file).toString());
            store(*e, hardDiskOf(made));
            e->form->finish();
        });

        e->total = (format == IMG_FMT_VHD_DIFF) ? 0 : quint64(c) * quint64(h) * quint64(s) * 512;
        e->clock.start();
        if (!maker->make(plan)) {
            delete maker;
            return tr("Another disk is being made. Wait for it to finish.");
        }
        e->form->setBusy(true, tr("Making %1").arg(QFileInfo(path).fileName()), tr("The disk is ready when this ends."));
        e->form->setProgress(e->total ? 0 : -1, e->total ? progressText(*e, 0) : QString());
        return {};
    }

    /* -- CD drives -- */

    /* Whether another CD drive already plays its discs' audio */
    bool
    otherCdAudio(const Editor &e, const Draft &draft)
    {
        for (int i = 0; i < CDROM_NUM; i++) {
            const QString key = driveKey(DriveKind::Cd, i);
            if ((key != e.key()) && draft.value(key).toMap().value(k::audio).toBool())
                return true;
        }
        return false;
    }

    QVariantMap
    cdValues(const Editor &e, const QVariantMap &drive)
    {
        if (!drive.isEmpty())
            return drive;
        const Draft draft = e.host.draft();
        const int   bus   = int(CDROM_BUS_ATAPI);
        const int   type  = cdTypeChoices(bus).isEmpty() ? 0 : cdTypeChoices(bus).first().value.toInt();
        QVariantMap v {
            { k::bus, bus },
            { k::channel, nextFree(DriveKind::Cd, bus, type, draft, e.key()) },
            { k::type, type },
            { k::speed, 8 },
            { k::dvd, 2 },
            { k::hd, 1 },
            { k::check, true },
            { k::anySize, false },
            /* As the emulator starts: the first drive plays it, others not */
            { k::audio, !otherCdAudio(e, draft) },
        };
        const int fixed = cdrom_get_speed(type);
        if (fixed != -1)
            v.insert(k::speed, fixed);
        return v;
    }

    /* After the bus or model changed: a model the bus takes, and the speeds
       a model has of its own */
    void
    settleCd(QVariantMap &v)
    {
        const int     bus   = v.value(k::bus).toInt();
        int           type  = v.value(k::type).toInt();
        const Choices types = cdTypeChoices(bus);
        if (!types.isEmpty() && !find(types, type)) {
            type = types.first().value.toInt();
            v.insert(k::type, type);
        }
        const int cd = cdrom_get_speed(type);
        if (bus == CDROM_BUS_MITSUMI)
            v.insert(k::speed, 2);
        else if (cd != -1)
            v.insert(k::speed, cd);
        const int dvd = cdrom_get_dvd_speed(type);
        if (dvd > 0)
            v.insert(k::dvd, dvd);
        const int hd = cdrom_get_hd_speed(type);
        if (hd > 0)
            v.insert(k::hd, hd);
    }

    QList<QVariantMap>
    cdFields(const Editor &e, const QVariantMap &v)
    {
        const Draft draft = e.host.draft();
        const int   bus   = v.value(k::bus).toInt();
        const int   type  = v.value(k::type).toInt();

        QList<QVariantMap> fields;
        QVariantMap        busField = choiceField(k::bus, tr("Bus"), bus, busChoices(DriveKind::Cd, draft, e.keepBus));
        busField.insert(QStringLiteral("fitNote"), tr("Only those something on this machine connects."));
        fields << busField;

        if (!singleChannel(bus)) {
            QVariantMap channel = choiceField(k::channel, tr("Channel"), v.value(k::channel), channelChoices(DriveKind::Cd, bus, type, draft, e.key(), e.keep(bus)));
            channel.insert(QStringLiteral("fitNote"), tr("Only free channels."));
            fields << channel;
        }

        const Choices types = cdTypeChoices(bus);
        if (!types.isEmpty()) {
            QVariantMap model = choiceField(k::type, tr("Model"), type, types);
            model.insert(QStringLiteral("enabled"), types.size() > 1);
            fields << model;
        }

        /* A speed the model has of its own is shown, not picked */
        const auto speedField = [&](const QString &key, const QString &label, int fixed, int max, int turbo) {
            const int   held  = v.value(key).toInt();
            const int   shown = (fixed > 0) ? fixed : std::clamp(held ? held : 1, 1, turbo);
            QVariantMap f     = choiceField(key, label, std::min(shown, turbo), speedChoices(max, turbo));
            f.insert(QStringLiteral("enabled"), fixed == -1);
            return f;
        };
        QVariantMap cd = speedField(k::speed, tr("CD speed"), (bus == CDROM_BUS_MITSUMI) ? 2 : cdrom_get_speed(type), 72, 73);
        fields << cd;
        if (cdrom_get_dvd_speed(type) != 0)
            fields << speedField(k::dvd, tr("DVD speed"), cdrom_get_dvd_speed(type), 16, 17);
        if (cdrom_get_hd_speed(type) != 0)
            fields << speedField(k::hd, (cdrom_drive_types[type].hd_type == 1) ? tr("HD DVD speed") : tr("Blu-ray speed"), cdrom_get_hd_speed(type), 2, 3);

        /* The drive's sound: its discs' audio tracks, which the old media
           menu muted */
        QVariantMap audio = checkField(k::audio, tr("Play audio tracks through the sound card"), v.value(k::audio).toBool());
        audio.insert(QStringLiteral("label"), tr("Disc audio"));
        fields << audio;

        const QString fold = QStringLiteral("unusualFold");
        fields << foldField(fold, tr("For unusual discs"));
        fields << checkField(k::anySize, tr("Take discs of any size"), v.value(k::anySize).toBool(), fold);
        QVariantMap check = checkField(k::check, tr("Emulate EDC/ECC"), v.value(k::check).toBool(), fold);
        check.insert(QStringLiteral("enabled"), !singleChannel(bus));
        fields << check;
        return fields;
    }

    void
    cdFollow(const Editor &e, const QString &key, QVariantMap &v)
    {
        if (key == k::bus) {
            const int bus = v.value(k::bus).toInt();
            settleCd(v);
            v.insert(k::channel, (bus == e.keepBus) ? e.keepChannel : nextFree(DriveKind::Cd, bus, v.value(k::type).toInt(), e.host.draft(), e.key()));
        } else if (key == k::type)
            settleCd(v);
    }

    /* -- Floppy drives -- */

    QVariantMap
    floppyValues(const Editor &, const QVariantMap &drive)
    {
        if (hasDrive(DriveKind::Floppy, drive))
            return drive;
        char name[] = "35_2hd";
        return QVariantMap {
            { k::type,  fdd_get_from_internal_name(name) },
            { k::turbo, false                            },
            { k::bpb,   true                             },
            { k::audio, 0                                },
        };
    }

    QList<QVariantMap>
    floppyFields(const Editor &e, const QVariantMap &v)
    {
        const bool free = floppyLayout(e.host.draft()) == Floppies::Free;
        const int  type = v.value(k::type).toInt();

        QList<QVariantMap> fields;
        QVariantMap        kind = choiceField(k::type, tr("Kind"), type, floppyTypes());
        kind.insert(QStringLiteral("enabled"), free);
        if (!free)
            kind.insert(QStringLiteral("help"), tr("This board's drives are built in."));
        fields << kind;

        const Choices sounds = floppySounds(type);
        if (!sounds.isEmpty())
            fields << choiceField(k::audio, tr("Drive sounds"), v.value(k::audio), sounds);

        const QString fold = QStringLiteral("timingFold");
        fields << foldField(fold, tr("Timing"));
        QVariantMap turbo = checkField(k::turbo, tr("Turbo timings"), v.value(k::turbo).toBool(), fold);
        turbo.insert(QStringLiteral("enabled"), free);
        fields << turbo;
        fields << checkField(k::bpb, tr("Check BPB"), v.value(k::bpb).toBool(), fold);
        return fields;
    }

    void
    floppyFollow(const QString &key, QVariantMap &v)
    {
        if ((key == k::type) && !find(floppySounds(v.value(k::type).toInt()), v.value(k::audio).toInt()))
            v.insert(k::audio, 0);
    }

    /* -- Removable, magneto-optical, tape and MD DATA drives -- */

    QVariantMap
    simpleValues(const Editor &e, const QVariantMap &drive)
    {
        if (!drive.isEmpty())
            return drive;
        const Draft   draft = e.host.draft();
        const Choices buses = busChoices(e.kind, draft, -1);
        const int     bus   = firstFitting(buses, buses.isEmpty() ? 0 : buses.first().value.toInt());
        const int     type  = firstFitting(modelChoices(e.kind, bus), 0);
        return QVariantMap {
            { k::bus, bus },
            { k::channel, nextFree(e.kind, bus, type, draft, e.key()) },
            { k::type, type },
        };
    }

    QList<QVariantMap>
    simpleFields(const Editor &e, const QVariantMap &v)
    {
        const Draft draft = e.host.draft();
        const int   bus   = v.value(k::bus).toInt();
        const int   type  = v.value(k::type).toInt();

        QList<QVariantMap> fields;
        QVariantMap        busField = choiceField(k::bus, tr("Bus"), bus, busChoices(e.kind, draft, e.keepBus));
        busField.insert(QStringLiteral("enabled"), busesOf(e.kind).size() > 1);
        busField.insert(QStringLiteral("fitNote"), tr("Only those something on this machine connects."));
        fields << busField;

        QVariantMap channel = choiceField(k::channel, tr("Channel"), v.value(k::channel), channelChoices(e.kind, bus, type, draft, e.key(), e.keep(bus)));
        channel.insert(QStringLiteral("fitNote"), tr("Only free channels."));
        fields << channel;

        QVariantMap model = choiceField(k::type, tr("Model"), type, modelChoices(e.kind, bus));
        model.insert(QStringLiteral("fitNote"), tr("Only those made for this bus."));
        fields << model;
        return fields;
    }

    void
    simpleFollow(const Editor &e, const QString &key, QVariantMap &v)
    {
        const int bus = v.value(k::bus).toInt();
        if (key == k::bus) {
            /* A model not made for the new bus gives way to the first that is */
            const Choices models = modelChoices(e.kind, bus);
            if (!fitsIn(models, v.value(k::type).toInt()))
                v.insert(k::type, firstFitting(models, v.value(k::type).toInt()));
            v.insert(k::channel, (bus == e.keepBus) ? e.keepChannel : nextFree(e.kind, bus, v.value(k::type).toInt(), e.host.draft(), e.key()));
        }
        /* A ZIP drive on LPT has its own chip: of each port only the EPAT
           entry */
        if ((e.kind == DriveKind::Removable) && (bus == RDISK_BUS_LPT) && ownChip(v.value(k::type).toInt())) {
            const int channel = v.value(k::channel).toInt();
            if ((channel >> 2) != HDD_LPT_EPAT)
                v.insert(k::channel, (channel & 3) | (HDD_LPT_EPAT << 2));
        }
    }

    QString
    simpleCheck(const Editor &e, const QVariantMap &v)
    {
        const int bus  = v.value(k::bus).toInt();
        const int type = v.value(k::type).toInt();
        if (!fitsIn(modelChoices(e.kind, bus), type))
            return tr("That model is not made for this bus.");
        return channelProblem(channelChoices(e.kind, bus, type, e.host.draft(), e.key(), e.keep(bus)), v.value(k::channel).toInt());
    }

    QVariantMap
    simpleOf(const QVariantMap &v)
    {
        return QVariantMap {
            { k::bus,     v.value(k::bus).toInt()     },
            { k::channel, v.value(k::channel).toInt() },
            { k::type,    v.value(k::type).toInt()    },
        };
    }

    /* -- Every kind -- */

    QVariantMap
    startValues(const Editor &e, const QVariantMap &drive)
    {
        switch (e.kind) {
            case DriveKind::HardDisk:
                return hardDiskValues(e, drive);
            case DriveKind::Cd:
                return cdValues(e, drive);
            case DriveKind::Floppy:
                return floppyValues(e, drive);
            default:
                return simpleValues(e, drive);
        }
    }

    QList<QVariantMap>
    kindFields(const Editor &e, const QVariantMap &v)
    {
        switch (e.kind) {
            case DriveKind::HardDisk:
                return hardDiskFields(e, v);
            case DriveKind::Cd:
                return cdFields(e, v);
            case DriveKind::Floppy:
                return floppyFields(e, v);
            default:
                return simpleFields(e, v);
        }
    }

    void
    kindFollow(const Editor &e, const QString &key, QVariantMap &v)
    {
        switch (e.kind) {
            case DriveKind::HardDisk:
                hardDiskFollow(e, key, v);
                break;
            case DriveKind::Cd:
                cdFollow(e, key, v);
                break;
            case DriveKind::Floppy:
                floppyFollow(key, v);
                break;
            default:
                simpleFollow(e, key, v);
                break;
        }
    }

    QString
    kindCheck(const Editor &e, const QVariantMap &v)
    {
        switch (e.kind) {
            case DriveKind::HardDisk:
                return hardDiskCheck(e, v);
            case DriveKind::Cd:
                {
                    const int bus = v.value(k::bus).toInt();
                    return channelProblem(channelChoices(DriveKind::Cd, bus, v.value(k::type).toInt(), e.host.draft(), e.key(), e.keep(bus)),
                                          singleChannel(bus) ? 0 : v.value(k::channel).toInt());
                }
            case DriveKind::Floppy:
                return {};
            default:
                return simpleCheck(e, v);
        }
    }

    QString
    kindKeep(const EditorRef &e, const QVariantMap &v)
    {
        switch (e->kind) {
            case DriveKind::HardDisk:
                if (isNew(v))
                    return makeHardDisk(e, v);
                store(*e, hardDiskOf(v));
                return {};
            case DriveKind::Cd:
                store(*e, QVariantMap {
                              { k::bus,     v.value(k::bus).toInt()                                                  },
                              { k::channel, singleChannel(v.value(k::bus).toInt()) ? 0 : v.value(k::channel).toInt() },
                              { k::type,    v.value(k::type).toInt()                                                 },
                              { k::speed,   v.value(k::speed).toInt()                                                },
                              { k::dvd,     v.value(k::dvd).toInt()                                                  },
                              { k::hd,      v.value(k::hd).toInt()                                                   },
                              { k::check,   v.value(k::check).toBool()                                               },
                              { k::anySize, v.value(k::anySize).toBool()                                             },
                              { k::audio,   v.value(k::audio).toBool()                                               },
                });
                return {};
            case DriveKind::Floppy:
                store(*e, QVariantMap {
                              { k::type,  v.value(k::type).toInt()   },
                              { k::turbo, v.value(k::turbo).toBool() },
                              { k::bpb,   v.value(k::bpb).toBool()   },
                              { k::audio, v.value(k::audio).toInt()  },
                });
                return {};
            default:
                store(*e, simpleOf(v));
                return {};
        }
    }

    QString
    acceptTextOf(const Editor &e, const QVariantMap &v)
    {
        if ((e.kind == DriveKind::HardDisk) && (v.contains(k::mode))) {
            if (replacesFile(v))
                return tr("Replace the file");
            return isNew(v) ? tr("Create the disk") : tr("Use this disk");
        }
        return e.adding ? tr("Add the drive") : tr("Done");
    }

    /* The kinds of drive as Add a drive's tiles */
    struct KindTile {
        DriveKind   kind;
        const char *text;
        const char *icon;
    };

    const QList<KindTile> &
    kindTiles()
    {
        static const QList<KindTile> tiles {
            { DriveKind::HardDisk,  QT_TRANSLATE_NOOP("Hardware", "Hard disk"),           "hdd"    },
            { DriveKind::Cd,        QT_TRANSLATE_NOOP("Hardware", "CD or DVD"),           "cd"     },
            { DriveKind::Floppy,    QT_TRANSLATE_NOOP("Hardware", "Floppy"),              "floppy" },
            { DriveKind::Removable, QT_TRANSLATE_NOOP("Hardware", "ZIP, Jaz or SyQuest"), "floppy" },
            { DriveKind::Mo,        QT_TRANSLATE_NOOP("Hardware", "Magneto-optical"),     "cd"     },
            { DriveKind::Tape,      QT_TRANSLATE_NOOP("Hardware", "Tape"),                "hdd"    },
            { DriveKind::Md,        QT_TRANSLATE_NOOP("Hardware", "MD DATA"),             "cd"     },
        };
        return tiles;
    }

    const char *
    prefixOf(DriveKind kind)
    {
        for (const DriveSlots &kinds : driveKinds()) {
            if (kinds.kind == kind)
                return kinds.prefix;
        }
        return "";
    }

    /* A new hard disk from an image there already, as Hard disk from a
       file… and a dropped file give it: the image read, the first free
       channel, so Use this disk is all that is left */
    QVariantMap
    hardDiskFromFile(Editor &e, const QString &file)
    {
        e.kind        = DriveKind::HardDisk;
        e.slot        = freeSlot(DriveKind::HardDisk, e.host.draft());
        QVariantMap v = hardDiskValues(e, {});
        v.insert(k::mode, modeExisting);
        v.insert(k::file, file);
        v.insert(k::fromFile, file);
        v.insert(k::kind, QString::fromLatin1(prefixOf(DriveKind::HardDisk)));
        probe(e, v);
        settleGeometry(v);
        return v;
    }

}

const QList<DriveSlots> &
driveKinds()
{
    static const QList<DriveSlots> kinds {
        { DriveKind::HardDisk,  "hdd",   HDD_NUM   },
        { DriveKind::Cd,        "cd",    CDROM_NUM },
        { DriveKind::Floppy,    "fdd",   FDD_NUM   },
        { DriveKind::Removable, "rdisk", RDISK_NUM },
        { DriveKind::Mo,        "mo",    MO_NUM    },
        { DriveKind::Tape,      "tape",  TAPE_NUM  },
        { DriveKind::Md,        "md",    MD_NUM    },
    };
    return kinds;
}

bool
madeEmpty(const QString &path)
{
    return !path.isEmpty() && madeDisks().contains(absolute(path));
}

namespace {

    /* The sound devices of the draft's machine: the board's own and the
       cards */
    QList<const void *>
    soundDevices(const Draft &draft)
    {
        const Inputs        in = inputsOf(draft);
        QList<const void *> devices;
        if ((in.snd[0] == SOUND_INTERNAL) && machine_get_snd_device(in.mach))
            devices.append(machine_get_snd_device(in.mach));
        for (int i = 0; i < SOUND_CARD_MAX; i++) {
            if (in.snd[i] > SOUND_INTERNAL)
                devices.append(sound_card_getdevice(in.snd[i]));
        }
        return devices;
    }

    /* The conflicts a section's warning lists, by index */
    QList<int>
    listedConflicts(const Draft &draft, const Owners &o, IdeConflicts which)
    {
        QList<QList<const void *>> conflicts;
        QList<const void *>        all;
        for (int i = 0; i < o.conflictCount; i++) {
            QList<const void *> devices { o.conflicts[i].device };
            for (int board = 0; board < IDE_BUS_MAX; board++) {
                if (o.conflicts[i].lost & (1u << board))
                    devices.append(o.owners[board].device);
            }
            conflicts.append(devices);
            all.append(devices);
        }
        return ownConflicts(conflicts, (which == IdeConflicts::All) ? all : soundDevices(draft));
    }

}

parts::Part
ideConflictNote(const QString &key, const QString &section, IdeConflicts which)
{
    parts::Part note(key, section, QStringLiteral("note"));
    note.shown = [which](const Draft &draft) { return !listedConflicts(draft, ownersOf(draft, HDD_BUS_IDE), which).isEmpty(); };
    note.label = [which](const Draft &draft) {
        const Owners o = ownersOf(draft, HDD_BUS_IDE);
        QStringList  lines;
        for (const int i : listedConflicts(draft, o, which))
            lines.append(conflictText(i, o));
        return tr("These IDE controllers need channels another device already has, and will not work: %1.").arg(lines.join(QStringLiteral("; ")));
    };
    note.extras = [which](const Draft &) {
        QVariantMap extras { { QStringLiteral("warn"), true } };
        /* Under the sound cards it goes to the disk controllers */
        if (which == IdeConflicts::SoundCards) {
            extras.insert(QStringLiteral("goTo"), QStringLiteral("storage"));
            extras.insert(QStringLiteral("goToText"), tr("Go to %1").arg(tr("Storage")));
        }
        return extras;
    };
    return note;
}

QString
driveKey(DriveKind kind, int slot)
{
    return QStringLiteral("%1.%2").arg(QString::fromLatin1(prefixOf(kind))).arg(slot);
}

QString
fullPath(const QString &path)
{
    return absolute(path);
}

QVariantMap
readDrive(DriveKind kind, int slot)
{
    switch (kind) {
        case DriveKind::HardDisk:
            return readHardDisk(slot);
        case DriveKind::Cd:
            return readCd(slot);
        case DriveKind::Floppy:
            return readFloppy(slot);
        case DriveKind::Removable:
            {
                const rdisk_drive_t &drive = rdisk_drives[slot];
                return readSimple(drive, (drive.bus_type == RDISK_BUS_LPT) ? (drive.res | (drive.lpt_bridge << 2)) : drive.res);
            }
        case DriveKind::Mo:
            return readSimple(mo_drives[slot], mo_drives[slot].res);
        case DriveKind::Tape:
            return readSimple(tape_drives[slot], tape_drives[slot].res);
        case DriveKind::Md:
            return readSimple(md_drives[slot], md_drives[slot].scsi_device_id);
    }
    return {};
}

void
writeDrive(DriveKind kind, int slot, const QVariantMap &drive)
{
    switch (kind) {
        case DriveKind::HardDisk:
            writeHardDisk(slot, drive);
            break;
        case DriveKind::Cd:
            writeCd(slot, drive);
            break;
        case DriveKind::Floppy:
            writeFloppy(slot, drive);
            break;
        case DriveKind::Removable:
            {
                rdisk_drive_t &d = rdisk_drives[slot];
                d.res            = 0;
                if (!writeSimple(d, drive))
                    break;
                d.res        = uint8_t(drive.value(k::channel).toInt());
                d.lpt_bridge = HDD_LPT_EPAT;
                if (d.bus_type == RDISK_BUS_LPT) {
                    if (!ownChip(int(d.type)))
                        d.lpt_bridge = d.res >> 2;
                    d.res &= 3;
                }
                break;
            }
        case DriveKind::Mo:
            mo_drives[slot].res = writeSimple(mo_drives[slot], drive) ? uint8_t(drive.value(k::channel).toInt()) : 0;
            break;
        case DriveKind::Tape:
            tape_drives[slot].res = writeSimple(tape_drives[slot], drive) ? uint8_t(drive.value(k::channel).toInt()) : 0;
            break;
        case DriveKind::Md:
            md_drives[slot].scsi_device_id = writeSimple(md_drives[slot], drive) ? uint8_t(drive.value(k::channel).toInt()) : 0;
            break;
    }
}

QStringList
liveSettings(DriveKind kind)
{
    return (kind == DriveKind::Cd) ? QStringList { k::check } : QStringList();
}

void
writeLiveSettings(DriveKind kind, int slot, const QVariantMap &drive)
{
    if (kind == DriveKind::Cd)
        cdrom[slot].no_check = !drive.value(k::check).toBool();
}

bool
hasDrive(DriveKind kind, const QVariantMap &drive)
{
    if (kind == DriveKind::Floppy)
        return drive.value(k::type).toInt() != 0;
    return !drive.isEmpty();
}

int
boardOf(const Draft &draft)
{
    const int m = number(draft, QStringLiteral("machine"));
    return ((m >= 0) && (m < machine_count())) ? m : machine;
}

bool
floppiesFree(const Draft &draft)
{
    return floppyLayout(draft) == Floppies::Free;
}

QVariantMap
fitFloppy(const Draft &draft, int slot, const QVariantMap &wish)
{
    const Floppies layout = floppyLayout(draft);
    if (layout == Floppies::Free)
        return wish;

    /* The IBM 5140 has two fixed 3.5" drives, the Tandy VIS none */
    char        name[] = "35_2dd";
    const int   fixed  = fdd_get_from_internal_name(name);
    const int   type   = ((layout == Floppies::Fixed) && (slot < 2)) ? fixed : 0;
    QVariantMap drive  = wish;
    drive.insert(k::type, type);
    drive.insert(k::turbo, false);
    drive.insert(k::audio, (type && (type == wish.value(k::type).toInt())) ? wish.value(k::audio).toInt() : 0);
    return drive;
}

QString
driveLabel(DriveKind kind, int slot, const Draft &draft)
{
    const auto before = [&draft](DriveKind of, int below) {
        int count = 0;
        for (int i = 0; i < below; i++) {
            if (hasDrive(of, draft.value(driveKey(of, i)).toMap()))
                count++;
        }
        return count;
    };
    /* Drive letters as DOS gives them: floppies A: and B:, then the hard
       disks from C:, then the CD drives */
    const auto lettered = [](int index, const QString &what) {
        return (index < 26) ? QStringLiteral("%1: %2").arg(QChar('A' + index)).arg(what) : what;
    };
    const QVariantMap drive = draft.value(driveKey(kind, slot)).toMap();
    const int         type  = drive.value(k::type).toInt();

    switch (kind) {
        case DriveKind::HardDisk:
            return lettered(2 + before(DriveKind::HardDisk, slot), tr("Hard disk"));
        case DriveKind::Cd:
            return lettered(2 + before(DriveKind::HardDisk, HDD_NUM) + before(DriveKind::Cd, slot), cdWord(type));
        case DriveKind::Floppy:
            {
                const int n = before(DriveKind::Floppy, slot);
                return (n < 2) ? lettered(n, tr("Floppy")) : tr("Floppy %1").arg(n + 1);
            }
        case DriveKind::Removable:
            if ((type >= 0) && (type < KNOWN_RDISK_DRIVE_TYPES))
                return QString::fromUtf8(rdisk_drive_types[type].model).trimmed();
            return tr("Removable disk");
        case DriveKind::Mo:
            return tr("Magneto-optical drive");
        case DriveKind::Tape:
            return tr("Tape drive");
        case DriveKind::Md:
            return tr("MD DATA drive");
    }
    return {};
}

QString
driveSummary(DriveKind kind, const QVariantMap &drive)
{
    if (!hasDrive(kind, drive))
        return tr("No drive");
    const int     bus     = drive.value(k::bus).toInt();
    const int     channel = drive.value(k::channel).toInt();
    const int     type    = drive.value(k::type).toInt();
    const QString dot     = QStringLiteral(" · ");

    switch (kind) {
        case DriveKind::HardDisk:
            {
                const QString file  = drive.value(k::file).toString();
                quint64       bytes = quint64(drive.value(k::c).toInt()) * quint64(drive.value(k::h).toInt()) * quint64(drive.value(k::s).toInt());
                int           size  = 512;
                if (bus == HDD_BUS_SASI) {
                    /* A SASI image may have 256-byte sectors */
                    const QByteArray path = absolute(file).toUtf8();
                    hdd_image_info_t info {};
                    if ((hdd_image_probe(path.constData(), &info) == HDD_IMAGE_OK) && info.sector_size)
                        size = int(info.sector_size);
                }
                bytes *= quint64(size);
                const QString name = file.isEmpty() ? tr("No image") : QFileInfo(file).fileName();
                return name + dot + sizeText(bytes) + dot + whereText(bus, channel);
            }
        case DriveKind::Cd:
            return whereText(bus, channel) + dot + speedText(drive.value(k::speed).toInt());
        case DriveKind::Floppy:
            return floppyKind(type);
        case DriveKind::Removable:
            return whereText(bus, channel);
        case DriveKind::Mo:
            return (((type >= 0) && (type < KNOWN_MO_DRIVE_TYPES)) ? typeName(mo_drive_types[type]) + dot : QString()) + whereText(bus, channel);
        case DriveKind::Tape:
            return (((type >= 0) && (type < KNOWN_TAPE_DRIVE_TYPES)) ? typeName(tape_drive_types[type]) + dot : QString()) + whereText(bus, channel);
        case DriveKind::Md:
            return (((type >= 0) && (type < KNOWN_MD_DRIVE_TYPES)) ? QString::fromUtf8(md_drive_types[type].name) + dot : QString()) + whereText(bus, channel);
    }
    return {};
}

Form *
driveForm(Host &host, DriveKind kind, int slot)
{
    auto e  = std::make_shared<Editor>(host);
    e->kind = kind;
    e->slot = slot;

    const Draft       draft = host.draft();
    const QVariantMap drive = draft.value(e->key()).toMap();
    if (hasDrive(kind, drive) && (kind != DriveKind::Floppy)) {
        e->keepBus     = drive.value(k::bus).toInt();
        e->keepChannel = drive.value(k::channel).toInt();
    }
    const QVariantMap values = startValues(*e, drive);

    auto *form = new FieldForm(
        driveLabel(kind, slot, draft), driveSummary(kind, drive), values,
        [e](const QVariantMap &v) { return kindFields(*e, v); },
        [e](const QVariantMap &v) { return kindKeep(e, v); }, host.owner());
    e->form = form;
    form->setFollow([e](const QString &key, QVariantMap &v) {
        kindFollow(*e, key, v);
        e->form->setAcceptText(acceptTextOf(*e, v));
    });
    form->setPress([e](const QString &key, const QString &, QVariantMap &v) {
        if (e->kind == DriveKind::HardDisk)
            hardDiskPress(*e, key, v);
    });
    form->setCheck([e](const QVariantMap &v) { return kindCheck(*e, v); });
    form->setAcceptText(acceptTextOf(*e, values));
    return form;
}

Form *
addDriveForm(Host &host)
{
    auto e    = std::make_shared<Editor>(host);
    e->adding = true;

    const QVariantMap values {
        { k::kind, QString() }
    };
    const auto fields = [e](const QVariantMap &v) {
        const Draft draft   = e->host.draft();
        const bool  running = e->host.running();

        QVariantList tiles;
        for (const KindTile &tile : kindTiles()) {
            Choice choice { QString::fromLatin1(prefixOf(tile.kind)), tr(tile.text) };
            /* A hard disk is in use until the machine is off */
            choice.fits     = (freeSlot(tile.kind, draft) >= 0) && !(running && (tile.kind == DriveKind::HardDisk));
            QVariantMap map = choice.map();
            map.insert(QStringLiteral("iconName"), QString::fromLatin1(tile.icon));
            tiles.append(map);
        }
        /* Once a file is picked the dialog is that hard disk's */
        if (!v.value(k::fromFile).toString().isEmpty())
            return kindFields(*e, v);

        QVariantMap fromFile = field(k::fromFile, QStringLiteral("button"), {});
        fromFile.insert(QStringLiteral("text"), tr("Hard disk from a file…"));
        fromFile.insert(QStringLiteral("help"), tr("Pick the image; the rest is filled in"));
        fromFile.insert(QStringLiteral("iconName"), QStringLiteral("hdd"));
        fromFile.insert(QStringLiteral("enabled"), !running && (freeSlot(DriveKind::HardDisk, draft) >= 0));
        fromFile.insert(QStringLiteral("choose"), QVariantMap {
                                                      { QStringLiteral("filters"), hardDiskFilters() },
                                                      { QStringLiteral("label"), tr("Hard disk from a file") }
        });

        QVariantMap kind = field(k::kind, QStringLiteral("tiles"), tr("Kind"), v.value(k::kind));
        kind.insert(QStringLiteral("choices"), tiles);

        QList<QVariantMap> list { fromFile, kind };
        if (!v.value(k::kind).toString().isEmpty() && (e->slot >= 0))
            list += kindFields(*e, v);
        return list;
    };

    auto *form = new FieldForm(
        tr("Add a drive"), tr("Hard disk, CD, floppy, ZIP, Jaz, SyQuest, magneto-optical, tape or MD DATA."), values, fields,
        [e](const QVariantMap &v) { return kindKeep(e, v); }, host.owner());
    e->form = form;
    form->setFollow([e](const QString &key, QVariantMap &v) {
        if (key == k::fromFile) {
            const QString file = v.value(k::fromFile).toString();
            v                  = hardDiskFromFile(*e, file);
            e->form->setTitle(tr("New hard disk"), tr("From %1.").arg(QFileInfo(file).fileName()));
        } else if (key == k::kind) {
            const QString prefix = v.value(k::kind).toString();
            for (const KindTile &tile : kindTiles()) {
                if (prefix == QLatin1String(prefixOf(tile.kind)))
                    e->kind = tile.kind;
            }
            e->slot           = freeSlot(e->kind, e->host.draft());
            QVariantMap fresh = startValues(*e, {});
            fresh.insert(k::kind, prefix);
            v = fresh;
        } else
            kindFollow(*e, key, v);
        e->form->setAcceptText(acceptTextOf(*e, v));
    });
    form->setPress([e](const QString &key, const QString &, QVariantMap &v) {
        if (e->kind == DriveKind::HardDisk)
            hardDiskPress(*e, key, v);
    });
    form->setCheck([e](const QVariantMap &v) {
        if (v.value(k::kind).toString().isEmpty())
            return tr("Pick a kind of drive.");
        if (e->slot < 0)
            return tr("There is no room for another drive of this kind.");
        return kindCheck(*e, v);
    });
    form->setAcceptText(tr("Add the drive"));
    return form;
}

Form *
addHardDiskForm(Host &host, const QString &file)
{
    Form *form = addDriveForm(host);
    form->setValue(k::fromFile, file);
    return form;
}

Form *
copyImageForm(Host &host, const QString &path)
{
    const QFileInfo source(path);
    const QString   name   = source.suffix().isEmpty() ? tr("%1 copy").arg(source.completeBaseName())
                                                       : tr("%1 copy.%2").arg(source.completeBaseName(), source.suffix());
    const QString   target = source.dir().filePath(name);
    const QString   from   = source.absoluteFilePath();

    auto  shared = std::make_shared<FieldForm *>(nullptr);
    auto *form   = new FieldForm(
        tr("Make a copy"), source.fileName(), QVariantMap {
                                                    { k::file, target }
    },
        [](const QVariantMap &v) {
            QVariantMap file = field(k::file, QStringLiteral("file"), tr("Copy to"), v.value(k::file));
            file.insert(QStringLiteral("mode"), QStringLiteral("save"));
            file.insert(QStringLiteral("help"), tr("The copy is a file of its own. The drive keeps the image it has."));
            return QList<QVariantMap> { file };
        },
        [shared, from](const QVariantMap &v) -> QString {
            const QString to = absolute(v.value(k::file).toString().trimmed());
            if (to.isEmpty())
                return tr("Choose where the copy goes.");
            if (QFileInfo(to).absoluteFilePath() == from)
                return tr("Choose another name for the copy.");
            if (QFileInfo::exists(to))
                return tr("A file of that name is already there.");

            FieldForm *form = *shared;
            auto       done = std::make_shared<bool>(false);
            QThread   *copy = QThread::create([from, to, done] { *done = QFile::copy(from, to); });
            QObject::connect(copy, &QThread::finished, copy, &QObject::deleteLater);
            QObject::connect(copy, &QThread::finished, form, [form, done] {
                form->finish(*done ? QString() : tr("The copy could not be made. Is the disk full?"));
            });
            form->setBusy(true, tr("Copying %1").arg(QFileInfo(from).fileName()), tr("The copy is ready when this ends."));
            form->setProgress(-1);
            copy->start();
            return {};
        },
        host.owner());
    *shared = form;
    form->setCheck([](const QVariantMap &v) {
        return v.value(k::file).toString().trimmed().isEmpty() ? tr("Choose where the copy goes.") : QString();
    });
    form->setAcceptText(tr("Make the copy"));
    return form;
}

}
