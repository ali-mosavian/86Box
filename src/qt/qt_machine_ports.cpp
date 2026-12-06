/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The device strip's ports, described as drives: USB ports, which
 *          take flash drives and the machine's other USB devices, and PC
 *          Card sockets, which take a card from the machine's list or a
 *          CompactFlash image. What they offer follows the widget media
 *          menu's USB port and PC Card menus.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_drives.hpp"

#include <QCoreApplication>
#include <QFileInfo>

#include <algorithm>
#include <vector>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/fat_image.h>
#include <86box/indicator.h>
#include <86box/mem.h>
#include <86box/pcmcia.h>
#include <86box/plat.h>
#include <86box/usb.h>
}

using namespace driveparts;

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(PortKind)
};

const QString WriteProtected = QStringLiteral("wp://");

/* The ports the machine has now, as the emulator lists them */
std::vector<usb_port_info_t>
usbPorts()
{
    std::vector<usb_port_info_t> ports(USB_PORTS_MAX);
    ports.resize(size_t(qMax(0, usb_ports_get(ports.data(), USB_PORTS_MAX))));
    return ports;
}

usb_port_info_t
usbPort(int port)
{
    const std::vector<usb_port_info_t> ports = usbPorts();
    return (port >= 0) && (size_t(port) < ports.size()) ? ports[size_t(port)] : usb_port_info_t {};
}

QString
usbDeviceName(int slot)
{
    const char     *own    = usb_slot_name(slot);
    const device_t *device = usb_slot_device(slot);
    return own ? QString::fromUtf8(own) : device ? QString::fromUtf8(device->name)
                                                 : QString();
}

/* A used-lately list the emulator keeps itself, without wp:// */
MediaHistory
keptHistory(int (*get)(int, char *, int), void (*set)(int, const char *))
{
    return MediaHistory(
        MAX_PREV_IMAGES,
        [get](int i) {
            char file[MAX_IMAGE_PATH_LEN] = {};
            return get(i, file, sizeof(file)) ? QString::fromUtf8(file) : QString();
        },
        [set](int i, const QString &image) { set(i, MediaHistory::fileOf(image).toUtf8().constData()); });
}

/* The new flash drive form, which makes a CompactFlash card too */
QVariantMap
flashForm(const QString &title, const QString &text, const QString &name, const QString &action)
{
    QVariantList sizes;
    for (const int megabytes : { 64, 256, 1024, 4096 })
        sizes.append(option(megabytes >= 1024 ? Words::tr("%1 GB").arg(megabytes / 1024) : Words::tr("%1 MB").arg(megabytes), megabytes));
    return form(title, text,
                {
                    nameField(name),
                    field(QStringLiteral("size"), QStringLiteral("number"), Words::tr("Size"), 256,
                          { { QStringLiteral("suffix"), Words::tr("MB") },
                                                                                                     { QStringLiteral("min"), int(USB_FLASH_MIN_SIZE >> 20) },
                                                                                                     { QStringLiteral("max"), int(USB_FLASH_MAX_SIZE >> 20) },
                                                                                                     { QStringLiteral("options"), sizes },
                                                                                                     { QStringLiteral("help"), Words::tr("Pick a common size or type your own, 8 MB to 32 GB.") } }
                             ),
                    field(QStringLiteral("contents"), QStringLiteral("pick"), Words::tr("Contents"), USB_FLASH_FS_BLANK,
                          { { QStringLiteral("options"),
                              QVariantList { option(Words::tr("Empty, the machine formats it"), USB_FLASH_FS_BLANK),
                                             option(Words::tr("FAT16, ready to use"), USB_FLASH_FS_FAT16),
                                             option(Words::tr("FAT32, ready to use"), USB_FLASH_FS_FAT32) } },
                                                                                                     { QStringLiteral("help"), Words::tr("FAT16 holds up to 2 GB; FAT32 needs 32 MB or more.") } }
                             )
    },
                action);
}

ImageJob::Work
makeFlash(const QVariantMap &values, QString &file)
{
    file                 = suffixed(file, QStringLiteral("img"), { QStringLiteral("ima"), QStringLiteral("bin"), QStringLiteral("raw") });
    const uint64_t bytes = uint64_t(qMax(0, values.value(QStringLiteral("size")).toInt())) << 20;
    int            fs    = values.value(QStringLiteral("contents")).toInt();
    if (!usb_flash_fs_ok(bytes, fs))
        fs = (fs == USB_FLASH_FS_BLANK) ? fs : usb_flash_fs_default(bytes);
    const QString made = file;
    return [made, bytes, fs](ImageProgress &) { return usb_flash_create(made.toUtf8().constData(), bytes, fs) == 1; };
}

QVariantMap
submenu(const QString &text, const QString &iconName, const QVariantList &entries, const QVariantMap &more = {})
{
    QVariantMap result = more;
    result.insert(QStringLiteral("kind"), QStringLiteral("submenu"));
    result.insert(QStringLiteral("text"), text);
    result.insert(QStringLiteral("iconName"), iconName);
    result.insert(QStringLiteral("entries"), entries);
    return result;
}

QVariantMap
section(const QString &text)
{
    return {
        { QStringLiteral("kind"), QStringLiteral("section") },
        { QStringLiteral("text"), text                      }
    };
}

/* A USB port with another device: unplug it or move it */
QVariantList
usbDeviceMenu(const std::vector<usb_port_info_t> &ports, const usb_port_info_t &port)
{
    const QString name = QString::fromUtf8(port.name);
    const bool    hub  = (port.slot >= 0) && usb_slot_is_hub(port.slot);
    QVariantList  places;
    for (const usb_port_info_t &other : ports) {
        if ((&other == &port) || (other.state == USB_PORT_OFF) || (hub && (other.where == USB_PORT_ON_HUB)))
            continue;
        const QString holds = (other.state == USB_PORT_FLASH) ? QFileInfo(QString::fromUtf8(other.image)).fileName()
                                                              : QString::fromUtf8(other.name);
        places.append(DeviceMenus::entry(QStringLiteral("moveTo"), Words::tr("USB port %1").arg(QString::fromUtf8(other.label)), {
        },
                                         { { QStringLiteral("detail"), holds }, { QStringLiteral("enabled"), other.state == USB_PORT_EMPTY }, { QStringLiteral("args"), QVariantMap { { QStringLiteral("to"), QString::fromUtf8(other.label) } } } }));
    }

    return {
        DeviceMenus::entry(QStringLiteral("unplugDevice"), Words::tr("Unplug %1").arg(name), QStringLiteral("eject"),
                           { { QStringLiteral("enabled"), port.slot >= 0 }                        }
                             ),
        submenu(Words::tr("Move %1 to").arg(name), QStringLiteral("usb"), places, { { QStringLiteral("enabled"), (port.slot >= 0) && !places.isEmpty() } }
                             )
    };
}

/* An empty USB port takes any of the machine's USB devices: one that was
   unplugged, or one moved here from another port. The hub cannot go on a
   hub port. */
QVariantList
usbPlugMenu(const std::vector<usb_port_info_t> &ports, const usb_port_info_t &port)
{
    QVariantList unplugged;
    QVariantList elsewhere;
    for (int slot = 0; slot < USB_SLOTS; slot++) {
        if (!usb_slot_device(slot) || (usb_slot_is_hub(slot) && (port.where == USB_PORT_ON_HUB)))
            continue;
        const auto        in = std::find_if(ports.begin(), ports.end(),
                                            [slot](const usb_port_info_t &other) { return (other.state == USB_PORT_DEVICE) && (other.slot == slot); });
        const QVariantMap args {
            { QStringLiteral("slot"), slot }
        };
        if (in == ports.end())
            unplugged.append(DeviceMenus::entry(QStringLiteral("plug"), usbDeviceName(slot), {
            },
                                                { { QStringLiteral("args"), args } }));
        else
            elsewhere.append(DeviceMenus::entry(QStringLiteral("plug"), usbDeviceName(slot), {
            },
                                                { { QStringLiteral("args"), args }, { QStringLiteral("detail"), Words::tr("from port %1").arg(QString::fromUtf8(in->label)) } }));
    }
    if (unplugged.isEmpty() && elsewhere.isEmpty())
        return {};

    QVariantList entries;
    if (!unplugged.isEmpty())
        entries << section(Words::tr("Not plugged in")) << unplugged;
    if (!elsewhere.isEmpty())
        entries << section(Words::tr("Move here from another port")) << elsewhere;
    return {
        submenu(Words::tr("Plug in a device"), QStringLiteral("plus"), entries, { { QStringLiteral("detail"), Words::tr("or move one") } }
           )
    };
}

} // namespace

DriveKind
usbPortKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("usb");
    kind.port            = true;
    kind.iconName        = QStringLiteral("usb");
    kind.indicator       = IND_USB;
    kind.latched         = true;
    kind.dumps           = patterns({ "img", "ima", "bin", "raw" }) + archivePatterns();
    kind.accepts         = kind.dumps;
    kind.menu.insertText = Words::tr("Insert a flash image…");
    kind.menu.iconName   = QStringLiteral("usb");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::Folder | DeviceMenus::History;
    kind.menu.filters    = filtersWithArchives(Words::tr("Flash drive images"), kind.accepts);
    kind.menu.newText    = Words::tr("New flash drive…");
    kind.menu.folderText = Words::tr("Use a folder as a flash drive…");
    kind.menu.ejectText  = Words::tr("Unplug");
    kind.present         = [] {
        QList<int>                         found;
        const std::vector<usb_port_info_t> ports = usbPorts();
        for (size_t i = 0; i < ports.size(); i++) {
            if (ports[i].state != USB_PORT_OFF)
                found.append(int(i));
        }
        return found;
    };
    kind.label = [](int i, int) { return Words::tr("USB %1:").arg(QString::fromUtf8(usbPort(i).label)); };
    kind.title = [](int i, int) {
        const usb_port_info_t port  = usbPort(i);
        const QString         label = QString::fromUtf8(port.label);
        if (port.where == USB_PORT_ON_CARD)
            return Words::tr("USB port %1, on a card").arg(label);
        if (port.where == USB_PORT_ON_HUB)
            return Words::tr("USB port %1, on the hub").arg(label);
        return Words::tr("USB port %1").arg(label);
    };
    kind.image = [](int i) {
        const usb_port_info_t port = usbPort(i);
        if (port.state != USB_PORT_FLASH)
            return QString();
        return (port.wp ? WriteProtected : QString()) + QString::fromUtf8(port.image);
    };
    kind.contents = [](int i) {
        const usb_port_info_t port = usbPort(i);
        const QString         name = (port.state == USB_PORT_DEVICE) ? QString::fromUtf8(port.name) : QString();
        return DriveKind::Held { name, name };
    };
    kind.writeProtected = [](int i) { return usbPort(i).wp != 0; };
    kind.history        = [](int) { return keptHistory(usb_flash_history_get, usb_flash_history_set); };
    kind.state          = [](int i) {
        DeviceMenus::State                 state;
        const std::vector<usb_port_info_t> ports = usbPorts();
        if ((i < 0) || (size_t(i) >= ports.size()))
            return state;
        const usb_port_info_t &port = ports[size_t(i)];
        if (port.state == USB_PORT_DEVICE)
            state.only = usbDeviceMenu(ports, port);
        else if (port.state == USB_PORT_EMPTY)
            state.last = usbPlugMenu(ports, port);
        return state;
    };
    kind.mount = [](int i, const QString &image) {
        const QByteArray label = QByteArray(usbPort(i).label);
        const QString    file  = MediaHistory::fileOf(image);
        const QByteArray bytes = file.toUtf8();
        const uint8_t    wp    = image.startsWith(WriteProtected) ? 1 : 0;
        if (file.isEmpty()) {
            usb_port_flash_want(label.constData(), nullptr, 0);
            return QString();
        }
        if (fat_image_is_source(bytes.constData())) {
            int       leftOut = 0;
            const int result  = usb_flash_prepare_folder(bytes.constData(), &leftOut);
            if (result == FAT_IMAGE_OK)
                usb_port_flash_want(label.constData(), bytes.constData(), wp);
            return folderProblem(result, leftOut);
        }
        const QFileInfo info(file);
        if (!info.isFile() || (info.size() < 512))
            return Words::tr("%1 is not a disk image.").arg(info.fileName());
        usb_port_flash_want(label.constData(), bytes.constData(), wp);
        return QString();
    };
    kind.eject = [](int i) { usb_port_flash_want(usbPort(i).label, nullptr, 0); };
    kind.act   = [](int i, const QString &entry, const QVariantMap &args) {
        const usb_port_info_t port = usbPort(i);
        if (entry == QStringLiteral("plug"))
            usb_slot_move(args.value(QStringLiteral("slot")).toInt(), port.label);
        else if ((entry == QStringLiteral("unplugDevice")) && (port.slot >= 0))
            usb_slot_want(port.slot, 0);
        else if ((entry == QStringLiteral("moveTo")) && (port.slot >= 0))
            usb_slot_move(port.slot, args.value(QStringLiteral("to")).toString().toUtf8().constData());
        else
            return QString();
        config_save();
        return QString();
    };
    kind.form = [](int i, const QString &entry) {
        if (entry != QStringLiteral("new"))
            return QVariantMap {};
        return flashForm(Words::tr("New flash drive"), Words::tr("For USB port %1.").arg(QString::fromUtf8(usbPort(i).label)),
                         QStringLiteral("stick.img"), Words::tr("Create and plug in"));
    };
    kind.make = [](int, const QString &, const QVariantMap &values, QString &file) { return makeFlash(values, file); };
    return kind;
}

DriveKind
pcCardKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("pccard");
    kind.port            = true;
    kind.iconName        = QStringLiteral("pccard");
    kind.dumps           = patterns({ "img", "ima", "bin", "raw" });
    kind.accepts         = kind.dumps;
    kind.menu.insertText = Words::tr("Insert a card image…");
    kind.menu.iconName   = QStringLiteral("folder");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::History;
    kind.menu.filters    = filters(Words::tr("CompactFlash images"), kind.accepts);
    kind.menu.newText    = Words::tr("New card image…");
    kind.menu.ejectText  = Words::tr("Remove the card");
    kind.present         = [] {
        QList<int> found;
        for (int s = 0; pcmcia_enabled && (s < PCMCIA_SOCKETS); s++)
            found.append(s);
        return found;
    };
    kind.label = [](int s, int) { return Words::tr("Card %1:").arg(s + 1); };
    kind.title = [](int s, int) { return Words::tr("PC Card socket %1").arg(s + 1); };
    kind.image = [](int s) {
        char file[MAX_IMAGE_PATH_LEN] = {};
        int  wp                       = 0;
        if (!pcmcia_card_is_cf(pcmcia_card_type[s]) || !pcmcia_cf_get_image(s, file, sizeof(file), &wp))
            return QString();
        return (wp ? WriteProtected : QString()) + QString::fromUtf8(file);
    };
    /* A card from the list shows what it is for, as the board names it */
    kind.contents = [](int s) {
        const int type = pcmcia_card_type[s];
        if ((type <= 0) || pcmcia_card_is_cf(type))
            return DriveKind::Held {};
        const QString name  = QString::fromUtf8(pcmcia_card_get_name(type));
        const QString shown = pcmcia_card_is_network(type) ? Words::tr("Network") : pcmcia_card_is_scsi(type) ? Words::tr("SCSI")
                                                                                                              : name;
        return DriveKind::Held { shown, name };
    };
    kind.writeProtected = [](int s) {
        int  wp                       = 0;
        char file[MAX_IMAGE_PATH_LEN] = {};
        pcmcia_cf_get_image(s, file, sizeof(file), &wp);
        return wp != 0;
    };
    kind.history = [](int) { return keptHistory(pcmcia_cf_history_get, pcmcia_cf_history_set); };
    kind.state   = [](int s) {
        DeviceMenus::State state;
        if (!pcmcia_slots_active()) {
            state.only = {
                QVariantMap { { QStringLiteral("kind"), QStringLiteral("header") },
                             { QStringLiteral("text"), Words::tr("PC Card socket %1").arg(s + 1) },
                             { QStringLiteral("subtext"), Words::tr("The machine has not set up its sockets yet.") } }
            };
            return state;
        }
        const int    current = pcmcia_card_type[s];
        QVariantList cards {
            DeviceMenus::entry(QStringLiteral("card"), Words::tr("None"), {},
                                 { { QStringLiteral("kind"), QStringLiteral("radio") },
                                                                           { QStringLiteral("checked"), current <= 0 },
                                                                           { QStringLiteral("args"), QVariantMap { { QStringLiteral("card"), 0 } } } }
              )
        };
        for (int type = 1; type < pcmcia_card_count(); type++) {
            if (pcmcia_card_is_cf(type))
                continue;
            cards.append(DeviceMenus::entry(QStringLiteral("card"), QString::fromUtf8(pcmcia_card_get_name(type)), {
            },
                                              { { QStringLiteral("kind"), QStringLiteral("radio") }, { QStringLiteral("checked"), type == current }, { QStringLiteral("args"), QVariantMap { { QStringLiteral("card"), type } } } }));
        }
        /* A CompactFlash card goes in with its image */
        cards.append(DeviceMenus::entry(QStringLiteral("insert"), Words::tr("CompactFlash card…"), {
        },
                                          { { QStringLiteral("kind"), QStringLiteral("radio") }, { QStringLiteral("checked"), pcmcia_card_is_cf(current) != 0 }, { QStringLiteral("ask"), QStringLiteral("open") }, { QStringLiteral("filters"), filters(Words::tr("CompactFlash images"), patterns({ "img", "ima", "bin", "raw" })) } }));
        /* The menu opens naming what is in the socket */
        char          file[MAX_IMAGE_PATH_LEN] = {};
        int           wp                       = 0;
        const QString held                     = (current <= 0) ? Words::tr("Empty")
                                : !pcmcia_card_is_cf(current)   ? QString::fromUtf8(pcmcia_card_get_name(current))
                                : pcmcia_cf_get_image(s, file, sizeof(file), &wp)
                                ? Words::tr("CompactFlash card, %1").arg(QFileInfo(QString::fromUtf8(file)).fileName())
                                : Words::tr("CompactFlash card");
        state.first                            = {
            QVariantMap { { QStringLiteral("kind"), QStringLiteral("header") },
                         { QStringLiteral("text"), Words::tr("PC Card socket %1").arg(s + 1) },
                         { QStringLiteral("subtext"), held } },
            submenu(Words::tr("Choose a card"), QStringLiteral("pccard"), cards), section(Words::tr("CompactFlash card"))
        };
        return state;
    };
    kind.mount = [](int s, const QString &image) {
        const QString file = MediaHistory::fileOf(image);
        if (file.isEmpty()) {
            pcmcia_request_card(s, 0);
            return QString();
        }
        const QFileInfo info(file);
        if (!info.isFile() || !pcmcia_cf_insert_image(s, info.canonicalFilePath().toUtf8().constData(), image.startsWith(WriteProtected) ? 1 : 0))
            return Words::tr("%1 cannot be used as a CompactFlash card.").arg(info.fileName());
        return QString();
    };
    kind.eject = [](int s) { pcmcia_request_card(s, 0); };
    kind.act   = [](int s, const QString &entry, const QVariantMap &args) {
        if (entry != QStringLiteral("card"))
            return QString();
        const int type = args.value(QStringLiteral("card")).toInt();
        if (type != pcmcia_card_type[s]) {
            pcmcia_request_card(s, type);
            config_save();
        }
        return QString();
    };
    kind.form = [](int s, const QString &entry) {
        if (entry != QStringLiteral("new"))
            return QVariantMap {};
        return flashForm(Words::tr("New CompactFlash card"), Words::tr("For PC Card socket %1.").arg(s + 1), QStringLiteral("card.img"),
                         Words::tr("Create and insert"));
    };
    kind.make = [](int, const QString &, const QVariantMap &values, QString &file) { return makeFlash(values, file); };
    return kind;
}
