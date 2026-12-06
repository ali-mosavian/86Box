/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Ports and Other devices sections of the Hardware page:
 *          serial and parallel ports, USB, clock cards, memory and ROM
 *          boards, diagnostic cards, PC Cards and PCI passthrough. A
 *          network PC Card's connection goes in Network.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_table.hpp"

#include "qt_hardware_fieldform.hpp"
#include "qt_hardware_forwarding.hpp"
#include "qt_hardware_vfiogroups.hpp"

#include <QCoreApplication>
#ifdef USE_VFIO
#    include <QDir>
#    include <QFile>
#    include <QHash>
#    include <QPointer>
#    include <QProcess>
#    include <QTimer>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/machine.h>
#include <86box/mouse.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/thread.h>
#include <86box/network.h>
#include <86box/char.h>
#include <86box/lpt.h>
#include <86box/serial.h>
#include <86box/usb.h>
#include <86box/isamem.h>
#include <86box/mcamem.h>
#include <86box/isarom.h>
#include <86box/isartc.h>
#include <86box/unittester.h>
#include <86box/softpower.h>
#include <86box/novell_cardkey.h>
#include <86box/bugger.h>
#include <86box/postcard.h>
#include <86box/pcmcia.h>
#ifdef USE_VFIO
#    include <86box/vfio.h>
#endif
}

namespace hardware {

namespace {

    using parts::Choice;
    using parts::Choices;
    using parts::Draft;
    using parts::Part;

    QString
    tr(const char *text)
    {
        return QCoreApplication::translate("Hardware", text);
    }

    /* The emulator's own names, as the old dialogs translated them */
    QString
    trName(const char *text)
    {
        return QCoreApplication::translate("", text);
    }

    const QString portsSection   = QStringLiteral("ports");
    const QString otherSection   = QStringLiteral("other");
    const QString networkSection = QStringLiteral("network");

    /* The old page showed four of the serial ports */
    constexpr int serialShown = 4;

    int
    machineOf(const Draft &draft)
    {
        const int m = number(draft, QStringLiteral("machine"));
        return ((m >= 0) && (m < machine_count())) ? m : machine;
    }

    bool
    hasIsa(int m)
    {
        return machine_has_bus(m, MACHINE_BUS_ISA) > 0;
    }

    bool
    hasIsaOrSidecar(int m)
    {
        return machine_has_bus(m, MACHINE_BUS_ISA | MACHINE_BUS_SIDECAR) > 0;
    }

    bool
    hasMca(int m)
    {
        return machine_has_bus(m, MACHINE_BUS_MCA) > 0;
    }

    bool
    isPc98(int m)
    {
        return machine_has_bus(m, MACHINE_PC98) > 0;
    }

    /* An entry of a list, or nothing for a missing one */
    const device_t *
    deviceAt(const device_t *(*get)(int), int i)
    {
        return (i >= 0) ? get(i) : nullptr;
    }

    /* The draft's value, or the emulator's where the draft has none */
    int
    draftOr(const Draft &draft, const QString &key, int fallback)
    {
        return draft.contains(key) ? number(draft, key) : fallback;
    }

    /* The wish if a fitting choice holds it, else the first that fits: the
       engine's own rule, for a part with a fit of its own */
    QVariant
    fitChoice(const Choices &choices, const QVariant &wish)
    {
        const Choice *first = nullptr;
        for (const Choice &choice : choices) {
            if (!choice.fits)
                continue;
            if (choice.value == wish)
                return choice.value;
            if (!first)
                first = &choice;
        }
        return first ? first->value : wish;
    }

    QVariantMap
    removable()
    {
        return {
            { QStringLiteral("removable"), true }
        };
    }

    /* ---- Ports ---- */

    /* The port a device is set to, read as its init reads it: an option
       waiting for the restart, else its section, else its default; 0 for a
       device with no port option, as device_get_config_int gives */
    int
    configuredPort(Host &host, const device_t *device, int instance)
    {
        const device_config_t *option = nullptr;
        for (const device_config_t *c = device->config; c && (c->type != CONFIG_END); ++c) {
            if (!strcmp(c->name, "port")) {
                option = c;
                break;
            }
        }
        if (!option)
            return 0;

        device_context_t context;
        device_set_context(&context, device, instance);
        const QVariant pending = host.pendingOption(QString::fromUtf8(context.name), QStringLiteral("port"));
        return pending.isValid() ? pending.toInt() : config_get_int(context.name, "port", option->default_int);
    }

    /* The network card or mouse set to a port, by name; empty when none */
    QString
    portUser(Host &host, const Draft &draft, bool parallel, int port)
    {
        const uint64_t flag = parallel ? DEVICE_LPT : DEVICE_COM;

        for (int i = 0; i < NET_CARD_MAX; i++) {
            const int       card   = draftOr(draft, QStringLiteral("net.%1.card").arg(i), net_cards_conf[i].device_num);
            const device_t *device = deviceAt(network_card_getdevice, card);
            if (device && (device->flags & flag) && (configuredPort(host, device, i + 1) == port))
                return deviceName(device);
        }

        const device_t *pointers[] = {
            deviceAt(mouse_get_device, draftOr(draft, QStringLiteral("mouse"), mouse_type)),
            deviceAt(tablet_get_device, draftOr(draft, QStringLiteral("tablet"), tablet_type)),
        };
        for (const device_t *device : pointers) {
            if (device && (device->flags & flag) && (configuredPort(host, device, 0) == port))
                return deviceName(device);
        }
        return {};
    }

    /* The character devices that plug into a parallel or serial port */
    Choices
    charChoices(const Draft &draft, bool parallel)
    {
        const int        m    = machineOf(draft);
        const uint64_t   flag = parallel ? DEVICE_LPT : DEVICE_COM;
        const DeviceList chars {
            [](int c) -> const char * {
                const device_t *device = char_get_device(c);
                return device ? device->internal_name : nullptr;
            },
            char_get_device
        };
        return deviceChoices(chars, [m, flag](int c) {
            const device_t *device = char_get_device(c);
            return (device->flags & flag) && device_available(device) && device_is_valid(device, m); }, {}, false);
    }

    /* COMn or LPTn: a check that turns the port on, as the row's label, and
       what is plugged into it */
    void
    addPort(Table &table, Host &host, bool parallel, int i)
    {
        const QString name  = QStringLiteral("%1%2").arg(parallel ? QStringLiteral("LPT") : QStringLiteral("COM")).arg(i + 1);
        const QString key   = QStringLiteral("%1.%2").arg(parallel ? QStringLiteral("lpt") : QStringLiteral("com")).arg(i);
        const QString onKey = key + QStringLiteral(".on");

        Part on(onKey, portsSection, QStringLiteral("check"), name);
        if (parallel) {
            on.read  = [i] { return lpt_ports[i].enabled != 0; };
            on.write = [i](const QVariant &v) { lpt_ports[i].enabled = v.toBool() ? 1 : 0; };
        } else {
            on.read  = [i] { return com_ports[i].enabled != 0; };
            on.write = [i](const QVariant &v) { com_ports[i].enabled = v.toBool() ? 1 : 0; };
        }
        table.parts.add(on);

        /* A PC-98 has one parallel port, and its serial ports have no host
           connection yet */
        auto closed = [parallel, i](const Draft &draft) {
            return isPc98(machineOf(draft)) && (!parallel || (i > 0));
        };

        Part port(key, portsSection, QStringLiteral("port"), name);
        port.check = onKey;
        if (parallel) {
            port.read  = [i] { return lpt_ports[i].device; };
            port.write = [i](const QVariant &v) { lpt_ports[i].device = v.toInt(); };
        } else {
            port.read  = [i] { return com_ports[i].device; };
            port.write = [i](const QVariant &v) { com_ports[i].device = v.toInt(); };
        }
        /* As the old dialog: a device that can be plugged in goes in at
           once while the port stays on and what it holds can be unplugged */
        port.applies = [parallel, i, key, onKey](const Draft &draft) {
            const bool      on        = parallel ? lpt_ports[i].enabled : com_ports[i].enabled;
            const uint8_t   hotunplug = parallel ? lpt_ports[i].hotunplug : com_ports[i].hotunplug;
            const device_t *device    = char_get_device(number(draft, key));
            const bool      plugs     = device && (device->flags & DEVICE_HOTPLUG_IN);
            return ((draft.value(onKey).toBool() == on) && (hotunplug < CHAR_PORT_NOHOTUNPLUG) && plugs) ? parts::Apply::Live : parts::Apply::Restart;
        };
        port.live = [&host, parallel, i](const QVariant &v) {
            const int device = v.toInt();
            if (parallel)
                liveChange(host, [i, device] { lpt_ports[i].device = device; }, lpt_devices_reset);
            else
                liveChange(host, [i, device] { com_ports[i].device = device; }, serial_devices_reset);
        };
        port.choices  = [parallel](const Draft &draft) { return charChoices(draft, parallel); };
        port.editable = [&host, parallel, i, onKey, closed](const Draft &draft) {
            return draft.value(onKey).toBool() && !closed(draft) && portUser(host, draft, parallel, i).isEmpty()
                && (charChoices(draft, parallel).size() > 1);
        };
        port.help = [&host, parallel, i, closed](const Draft &draft) {
            const QString user = portUser(host, draft, parallel, i);
            if (!user.isEmpty())
                return tr("%1 is set to this port.").arg(user);
            if (closed(draft))
                return parallel ? tr("A PC-98 has one parallel port.") : tr("A PC-98's serial ports have no host connection yet.");
            return QString();
        };
        table.parts.add(port);
        table.devices.insert(key, [key, i](const Draft &draft) {
            return DeviceRef { deviceAt(char_get_device, number(draft, key)), i + 1 };
        });
    }

    /* A USB device is valid on a board without USB once the card picked
       brings a bus: device_is_valid reads the pick from usb_card_pending */
    bool
    usbValid(const Draft &draft, const device_t *device)
    {
        const int card   = number(draft, QStringLiteral("usb.card"));
        usb_card_pending = (card >= 0) ? card : -1;
        return device_is_valid(device, machineOf(draft)) != 0;
    }

    Part
    usbPart(Table &table, const QString &key, const QString &label, const DeviceList &list, int *setting, bool card)
    {
        Part part(key, portsSection, QStringLiteral("choice"), label);
        part.read    = [setting] { return *setting; };
        part.write   = [setting](const QVariant &v) { *setting = v.toInt(); };
        part.choices = [list, card](const Draft &draft) {
            return deviceChoices(list, [&draft, &list, card](int i) {
                const device_t *device = list.device(i);
                return card ? (device_is_valid(device, machineOf(draft)) != 0) : usbValid(draft, device); }, {}, false);
        };
        const auto choices = part.choices;
        part.editable      = [choices](const Draft &draft) { return choices(draft).size() > 1; };
        part.byDefault     = 0;
        table.devices.insert(key, [key, list](const Draft &draft) {
            const int i = number(draft, key);
            return DeviceRef { (i >= 0) ? list.device(i) : nullptr, 0 };
        });
        return part;
    }

    /* ---- Other devices ---- */

    /* A device row shows while it is added */
    bool
    added(const Draft &draft, const QString &key)
    {
        return draft.value(key).toBool();
    }

    /* The memory boards of a bus family: ISA (with the PCjr sidecar) or
       MCA, sharing the old page's four slots */
    struct MemoryFamily {
        const char      *prefix;
        const DeviceList list;
        int             *types;
        bool (*fits)(int m);
    };

    bool
    isaMemoryBus(int m)
    {
        return !hasMca(m) && hasIsaOrSidecar(m);
    }

    const MemoryFamily memoryFamilies[] = {
        { "isamem", { isamem_get_internal_name, isamem_get_device }, isamem_type, isaMemoryBus },
        { "mcamem", { mcamem_get_internal_name, mcamem_get_device }, mcamem_type, hasMca       },
    };

    bool
    memoryBoardFits(const MemoryFamily &family, int board, int m)
    {
        const device_t *device = family.list.device(board);
        return (board > 0) && family.fits(m) && device_available(device) && device_is_valid(device, m);
    }

    bool
    romBoardFits(int board, int m)
    {
        return (board > 0) && device_is_valid(isarom_get_device(board), m);
    }

    /* A card turned on or off, added from Add a device */
    struct Single {
        const char     *key;
        int            *setting;
        const device_t *device;
        const char     *help;
        /* Where it can go; null: anywhere */
        bool (*fits)(int m);
        /* Off where it cannot go, as the old page cleared it */
        bool clears;
    };

    bool
    softPowerFits(int m)
    {
        return hasIsa(m) && (machines[m].init != machine_ibm5140_init);
    }

    const Single singles[] = {
        { "postcard",   &postcard_enabled,       &postcard_device,       QT_TRANSLATE_NOOP("Hardware", "Shows the codes the BIOS writes to port 80h as it starts."), nullptr,       false },
        { "bugger",     &bugger_enabled,         &bugger_device,         QT_TRANSLATE_NOOP("Hardware", "A debugging card for software that writes to it."),          hasIsa,        true  },
        { "unittester", &unittester_enabled,     &unittester_device,     QT_TRANSLATE_NOOP("Hardware", "For the emulator's own test programs."),                     nullptr,       false },
        { "keycard",    &novell_keycard_enabled, &novell_keycard_device, QT_TRANSLATE_NOOP("Hardware", "The key card NetWare 2.x looks for."),                       hasIsa,        true  },
        /* The IBM 5140 has its own; the preference stays for other boards */
        { "softpower",  &softpower_enabled,      &softpower_device,      QT_TRANSLATE_NOOP("Hardware", "Lets software turn the machine off."),                       softPowerFits, false },
    };

    bool
    singleFits(const Single &single, int m)
    {
        return !single.fits || single.fits(m);
    }

    /* Add a device: every card that can go in, by kind */
    Form *
    addForm(Host &host)
    {
        auto fields = [&host](const QVariantMap &) {
            const Draft       &draft = host.draft();
            const int          m     = machineOf(draft);
            QList<QVariantMap> list;

            auto heading = [&list](const QString &key, const QString &label) {
                list.append({
                    { QStringLiteral("key"),   key                       },
                    { QStringLiteral("kind"),  QStringLiteral("heading") },
                    { QStringLiteral("label"), label                     }
                });
            };
            auto item = [&list](const QString &key, const QString &label, const QString &help, bool added, bool enabled) {
                list.append({
                    { QStringLiteral("key"),     key                    },
                    { QStringLiteral("kind"),    QStringLiteral("item") },
                    { QStringLiteral("label"),   label                  },
                    { QStringLiteral("help"),    help                   },
                    { QStringLiteral("added"),   added                  },
                    { QStringLiteral("enabled"), enabled                },
                });
            };

            for (const MemoryFamily &family : memoryFamilies) {
                if (!family.fits(m))
                    continue;
                bool free = false;
                for (int i = 0; i < ISAMEM_MAX; i++)
                    free |= number(draft, QStringLiteral("%1.%2").arg(QLatin1String(family.prefix)).arg(i)) <= 0;
                bool memoryHeading = false;
                for (int board = 1; family.list.internalName(board) && family.list.internalName(board)[0]; board++) {
                    if (!memoryBoardFits(family, board, m))
                        continue;
                    if (!memoryHeading)
                        heading(QStringLiteral("memory"), tr("Memory boards"));
                    memoryHeading          = true;
                    const device_t *device = family.list.device(board);
                    item(QStringLiteral("%1:%2").arg(QLatin1String(family.prefix)).arg(board), deviceName(device),
                         free ? busName(device) : tr("All four memory board slots are taken."), false, free);
                }
            }

            bool romFree = false;
            for (int i = 0; i < ISAROM_MAX; i++)
                romFree |= number(draft, QStringLiteral("isarom.%1").arg(i)) <= 0;
            bool romHeading = false;
            for (int board = 1; isarom_get_internal_name(board) && isarom_get_internal_name(board)[0]; board++) {
                if (!romBoardFits(board, m))
                    continue;
                if (!romHeading)
                    heading(QStringLiteral("rom"), tr("ROM boards"));
                romHeading             = true;
                const device_t *device = isarom_get_device(board);
                item(QStringLiteral("isarom:%1").arg(board), deviceName(device),
                     romFree ? busName(device) : tr("All four ROM board slots are taken."), false, romFree);
            }

            bool cardHeading = false;
            for (const Single &single : singles) {
                if (!singleFits(single, m))
                    continue;
                if (!cardHeading)
                    heading(QStringLiteral("cards"), tr("Other cards"));
                cardHeading       = true;
                const QString key = QString::fromLatin1(single.key);
                item(key, deviceName(single.device), tr(single.help), draft.value(key).toBool(), true);
            }

            if (list.isEmpty())
                list.append({
                    { QStringLiteral("key"),   QStringLiteral("none")                },
                    { QStringLiteral("kind"),  QStringLiteral("note")                },
                    { QStringLiteral("label"), tr("Nothing else fits this machine.") }
                });
            return list;
        };

        auto *form = new FieldForm(tr("Add a device"), tr("Cards that fit this machine. Each goes in at once."), {}, fields, [](const QVariantMap &) { return QString(); }, host.owner());
        form->setAcceptText(tr("Done"));
        form->setSearchable(true);
        form->setCancellable(false);
        form->setPress([&host](const QString &key, const QString &action, QVariantMap &) {
            if (action != QLatin1String("add"))
                return;
            const Draft  &draft  = host.draft();
            const QString prefix = key.section(QLatin1Char(':'), 0, 0);
            if (key.contains(QLatin1Char(':'))) {
                /* A board goes into the first free slot */
                const int board  = key.section(QLatin1Char(':'), 1).toInt();
                const int places = (prefix == QLatin1String("isarom")) ? ISAROM_MAX : ISAMEM_MAX;
                for (int i = 0; i < places; i++) {
                    const QString slot = QStringLiteral("%1.%2").arg(prefix).arg(i);
                    if (number(draft, slot) <= 0) {
                        host.set(slot, board);
                        return;
                    }
                }
                return;
            }
            host.set(key, true);
        });
        return form;
    }

    Part
    memoryBoard(Table &table, Host &host, const MemoryFamily &family, int i)
    {
        const QString key = QStringLiteral("%1.%2").arg(QLatin1String(family.prefix)).arg(i);
        Part          part(key, otherSection, QStringLiteral("device"));
        int          *types = family.types;
        part.read           = [types, i] { return types[i]; };
        part.write          = [types, i](const QVariant &v) { types[i] = v.toInt(); };
        part.byDefault      = 0;
        part.fit            = [&family](const Draft &draft, const QVariant &wish) {
            return QVariant(memoryBoardFits(family, wish.toInt(), machineOf(draft)) ? wish.toInt() : 0);
        };
        part.shown = [key](const Draft &draft) { return added(draft, key); };
        part.label = [key, &family](const Draft &draft) {
            return deviceName(family.list.device(std::max(0, number(draft, key))));
        };
        part.help = [key, &family](const Draft &draft) {
            return tr("%1 memory board").arg(busName(family.list.device(std::max(0, number(draft, key)))));
        };
        part.extras = [](const Draft &) { return removable(); };
        table.devices.insert(key, [key, &family, i](const Draft &draft) {
            return DeviceRef { family.list.device(std::max(0, number(draft, key))), i + 1 };
        });
        table.actions.insert(key, [&host, key](const QString &action) -> Form * {
            if (action == QLatin1String("remove"))
                host.set(key, 0);
            return nullptr;
        });
        return part;
    }

#ifdef USE_VFIO
    /* ---- PCI passthrough ---- */

    const QString iommuGroups = QStringLiteral("/sys/kernel/iommu_groups");

    /* A configured location as dddd:bb:dd.f, or as written if it does not
       parse */
    QString
    normalizedLocation(const char *location)
    {
        char buf[16];
        if (vfio_parse_location(location, buf, sizeof(buf)))
            return QString::fromLatin1(buf);
        return QString::fromUtf8(location);
    }

    /* A vendor or device ID from sysfs ("0x8086") as four hex digits */
    QString
    sysfsId(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return QStringLiteral("????");
        QString id = QString::fromLatin1(file.readAll()).trimmed();
        if (id.startsWith(QStringLiteral("0x")))
            id = id.mid(2);
        return id.isEmpty() ? QStringLiteral("????") : id.rightJustified(4, QLatin1Char('0'));
    }

    QString
    locationOf(const QVariant &entry)
    {
        return entry.toMap().value(QStringLiteral("location")).toString();
    }

    /* The order devices are listed in is not a change */
    QVariantList
    byLocation(QVariantList list)
    {
        std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) { return locationOf(a) < locationOf(b); });
        return list;
    }

    /* The devices passed through: maps of location, rom (their own ROM is
       used) and file */
    QVariantList
    vfioRead()
    {
        QVariantList list;
        for (int i = 0; (i < VFIO_DEVICE_MAX) && vfio_device_conf[i].location[0]; i++) {
            list.append(QVariantMap {
                { QStringLiteral("location"), normalizedLocation(vfio_device_conf[i].location) },
                { QStringLiteral("rom"),      vfio_device_conf[i].rom_enable != 0              },
                { QStringLiteral("file"),     QString::fromUtf8(vfio_device_conf[i].rom_fn)    },
            });
        }
        return byLocation(list);
    }

    void
    vfioWrite(const QVariant &value)
    {
        memset(vfio_device_conf, 0, sizeof(vfio_device_conf));
        int i = 0;
        for (const QVariant &entry : value.toList()) {
            if (i >= VFIO_DEVICE_MAX)
                break;
            const QVariantMap device = entry.toMap();
            snprintf(vfio_device_conf[i].location, sizeof(vfio_device_conf[i].location), "%s", device.value(QStringLiteral("location")).toString().toUtf8().constData());
            snprintf(vfio_device_conf[i].rom_fn, sizeof(vfio_device_conf[i].rom_fn), "%s", device.value(QStringLiteral("file")).toString().toUtf8().constData());
            vfio_device_conf[i].rom_enable = device.value(QStringLiteral("rom")).toBool() ? 1 : 0;
            i++;
        }
    }

    /* The host's devices by IOMMU group, the ones passed through checked;
       those passed through but not found go at the end */
    QVariantList
    vfioDevices(const QVariantList &passed, QVariantMap &roms)
    {
        struct Found {
            int     group;
            QString location;
            QString id;
        };
        QList<Found> found;
        const QDir   groups(iommuGroups);
        for (const QString &groupName : groups.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            bool      ok    = false;
            const int group = groupName.toInt(&ok);
            if (!ok)
                continue;
            const QDir devices(groups.filePath(groupName + QStringLiteral("/devices")));
            for (const QString &location : devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                const QString path = devices.filePath(location);
                found.append({ group, location, sysfsId(path + QStringLiteral("/vendor")) + QLatin1Char(':') + sysfsId(path + QStringLiteral("/device")) });
            }
        }
        std::sort(found.begin(), found.end(), [](const Found &a, const Found &b) {
            return (a.group != b.group) ? (a.group < b.group) : (a.location < b.location);
        });

        QHash<QString, QVariantMap> chosen;
        for (const QVariant &entry : passed)
            chosen.insert(locationOf(entry), entry.toMap());

        QVariantList rows;
        for (const Found &device : std::as_const(found)) {
            /* A device no longer passed through keeps its ROM file in the
               configuration, for when it is again */
            const QByteArray location = device.location.toUtf8();
            const QString    file     = QString::fromUtf8(config_get_string("VFIO", (location + "_rom_fn").constData(), const_cast<char *>("")));
            const bool       rom      = config_get_int("VFIO", (location + "_rom_enable").constData(), !file.isEmpty()) != 0;
            roms.insert(device.location, QVariantMap {
                                             { QStringLiteral("rom"),  rom  },
                                             { QStringLiteral("file"), file }
            });
            rows.append(QVariantMap {
                { QStringLiteral("on"),       chosen.contains(device.location)      },
                { QStringLiteral("group"),    QString::number(device.group)         },
                { QStringLiteral("location"), device.location                       },
                { QStringLiteral("name"),     QStringLiteral("[%1]").arg(device.id) },
                { QStringLiteral("id"),       device.id                             },
            });
        }
        for (const QVariant &entry : passed) {
            const QString location = locationOf(entry);
            bool          listed   = false;
            for (const Found &device : std::as_const(found))
                listed |= (device.location == location);
            if (!listed) {
                rows.append(QVariantMap {
                    { QStringLiteral("on"),       true                 },
                    { QStringLiteral("group"),    QStringLiteral("??") },
                    { QStringLiteral("location"), location             },
                    { QStringLiteral("name"),     tr("Unknown device") },
                    { QStringLiteral("id"),       QString()            },
                });
            }
        }
        for (const QVariant &entry : passed) {
            const QVariantMap device = entry.toMap();
            roms.insert(locationOf(entry), QVariantMap {
                                               { QStringLiteral("rom"),  device.value(QStringLiteral("rom"))  },
                                               { QStringLiteral("file"), device.value(QStringLiteral("file")) }
            });
        }
        markGroups(rows);
        return rows;
    }

    QStringList
    checkedLocations(const QVariantMap &values)
    {
        QStringList checked;
        for (const QVariant &row : values.value(QStringLiteral("devices")).toList()) {
            if (passedThrough(row))
                checked.append(locationOf(row));
        }
        return checked;
    }

    /* Names the devices from one lspci call, in the background; a killed
       or failed lspci names the ones it got to */
    void
    nameDevices(FieldForm *form)
    {
        auto *lspci   = new QProcess(form);
        auto *timeout = new QTimer(lspci);
        timeout->setSingleShot(true);
        QObject::connect(timeout, &QTimer::timeout, lspci, &QProcess::kill);

        QPointer<FieldForm> guard(form);
        auto                done = [guard, lspci] {
            QHash<QString, QString> names;
            const QStringList       lines = QString::fromLocal8Bit(lspci->readAllStandardOutput()).split(QLatin1Char('\n'));
            for (const QString &line : lines) {
                const int space = line.indexOf(QLatin1Char(' '));
                if (space > 0)
                    names.insert(line.left(space), line.mid(space + 1).trimmed());
            }
            lspci->deleteLater();
            if (!guard)
                return;
            QVariantList rows = guard->values().value(QStringLiteral("devices")).toList();
            for (QVariant &row : rows) {
                QVariantMap device = row.toMap();
                if (device.value(QStringLiteral("group")).toString() == QLatin1String("??"))
                    continue;
                const QString name = names.value(device.value(QStringLiteral("location")).toString(), tr("Unknown device"));
                device.insert(QStringLiteral("name"), QStringLiteral("%1 [%2]").arg(name, device.value(QStringLiteral("id")).toString()));
                row = device;
            }
            guard->setValue(QStringLiteral("devices"), rows);
        };
        QObject::connect(lspci, &QProcess::finished, form, done);
        QObject::connect(lspci, &QProcess::errorOccurred, form, [done](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                done();
        });
        lspci->start(QStringLiteral("lspci"), { QStringLiteral("-D") });
        timeout->start(5000);
    }

    Form *
    vfioForm(Host &host)
    {
        QVariantMap        roms;
        const QVariantList rows = vfioDevices(host.draft().value(QStringLiteral("vfio")).toList(), roms);
        QVariantMap        values {
                   { QStringLiteral("devices"), rows },
                   { QStringLiteral("roms"),    roms },
        };
        const QStringList checked = checkedLocations(values);
        values.insert(QStringLiteral("rom.device"), checked.isEmpty() ? QString() : checked.first());

        auto fields = [](const QVariantMap &values) {
            QList<QVariantMap> list;
            const QVariantList devices = values.value(QStringLiteral("devices")).toList();
            if (devices.isEmpty()) {
                list.append({
                    { QStringLiteral("key"),   QStringLiteral("none")                                                     },
                    { QStringLiteral("kind"),  QStringLiteral("note")                                                     },
                    { QStringLiteral("warn"),  true                                                                       },
                    { QStringLiteral("label"), tr("No devices found. Make sure VT-d or IOMMU is enabled on your system.") }
                });
                return list;
            }
            const QVariantList columns {
                QVariantMap { { QStringLiteral("key"), QStringLiteral("on") }, { QStringLiteral("kind"), QStringLiteral("check") }, { QStringLiteral("width"), 40 } },
                QVariantMap { { QStringLiteral("key"), QStringLiteral("group") }, { QStringLiteral("label"), tr("Group") }, { QStringLiteral("enabled"), false }, { QStringLiteral("width"), 60 } },
                QVariantMap { { QStringLiteral("key"), QStringLiteral("location") }, { QStringLiteral("label"), tr("Location") }, { QStringLiteral("enabled"), false }, { QStringLiteral("mono"), true }, { QStringLiteral("width"), 130 } },
                QVariantMap { { QStringLiteral("key"), QStringLiteral("name") }, { QStringLiteral("label"), tr("Name") }, { QStringLiteral("enabled"), false }, { QStringLiteral("width"), 280 } },
            };
            list.append({
                { QStringLiteral("key"),       QStringLiteral("devices")                                                 },
                { QStringLiteral("kind"),      QStringLiteral("list")                                                    },
                { QStringLiteral("label"),     tr("Devices")                                                             },
                { QStringLiteral("help"),      tr("Passing a device through takes its whole IOMMU group from the host.") },
                { QStringLiteral("columns"),   columns                                                                   },
                { QStringLiteral("fixedRows"), true                                                                      },
                { QStringLiteral("value"),     devices                                                                   },
            });

            QVariantList choices;
            for (const QVariant &row : devices) {
                const QVariantMap device = row.toMap();
                if (passedThrough(row))
                    choices.append(QVariantMap {
                        { QStringLiteral("value"),  device.value(QStringLiteral("location")) },
                        { QStringLiteral("text"),   device.value(QStringLiteral("location")) },
                        { QStringLiteral("detail"), device.value(QStringLiteral("name"))     }
                    });
            }
            if (choices.isEmpty())
                return list;

            const QString     at  = values.value(QStringLiteral("rom.device")).toString();
            const QVariantMap rom = values.value(QStringLiteral("roms")).toMap().value(at).toMap();
            list.append({
                { QStringLiteral("key"),   QStringLiteral("rom")     },
                { QStringLiteral("kind"),  QStringLiteral("heading") },
                { QStringLiteral("label"), tr("Custom ROM")          }
            });
            list.append({
                { QStringLiteral("key"),     QStringLiteral("rom.device") },
                { QStringLiteral("kind"),    QStringLiteral("choice")     },
                { QStringLiteral("label"),   tr("Device")                 },
                { QStringLiteral("choices"), choices                      },
                { QStringLiteral("value"),   at                           }
            });
            list.append({
                { QStringLiteral("key"),   QStringLiteral("rom.on")                  },
                { QStringLiteral("kind"),  QStringLiteral("check")                   },
                { QStringLiteral("label"), tr("Use a ROM file instead of its own")   },
                { QStringLiteral("value"), rom.value(QStringLiteral("rom")).toBool() }
            });
            list.append({
                { QStringLiteral("key"),     QStringLiteral("rom.file")                                                                                          },
                { QStringLiteral("kind"),    QStringLiteral("file")                                                                                              },
                { QStringLiteral("label"),   tr("ROM file")                                                                                                      },
                { QStringLiteral("value"),   rom.value(QStringLiteral("file")).toString()                                                                        },
                { QStringLiteral("filters"), QStringList { tr("ROM images") + QStringLiteral(" (*.bin *.rom *.vbi)"), tr("All files") + QStringLiteral(" (*)") } },
                { QStringLiteral("enabled"), rom.value(QStringLiteral("rom")).toBool()                                                                           },
            });
            return list;
        };

        auto keep = [&host](const QVariantMap &values) {
            const QVariantMap roms = values.value(QStringLiteral("roms")).toMap();
            QVariantList      passed;
            for (const QVariant &row : values.value(QStringLiteral("devices")).toList()) {
                const QVariantMap device   = row.toMap();
                const QString     location = device.value(QStringLiteral("location")).toString();
                const QVariantMap rom      = roms.value(location).toMap();
                if (passedThrough(row)) {
                    passed.append(QVariantMap {
                        { QStringLiteral("location"), location                                     },
                        { QStringLiteral("rom"),      rom.value(QStringLiteral("rom")).toBool()    },
                        { QStringLiteral("file"),     rom.value(QStringLiteral("file")).toString() }
                    });
                } else {
                    /* config.c keeps the ROM of the devices passed through,
                       and this the others', for when they are again */
                    config_save_vfio_rom(location.toUtf8().constData(), rom.value(QStringLiteral("file")).toString().toUtf8().constData(), rom.value(QStringLiteral("rom")).toBool() ? 1 : 0);
                }
            }
            host.set(QStringLiteral("vfio"), byLocation(passed));
            return QString();
        };

        auto *form = new FieldForm(tr("PCI passthrough"), tr("Host PCI devices the machine takes over, through VFIO."), values, fields, keep, host.owner());
        form->setFollow([](const QString &key, QVariantMap &values) {
            const QString at = values.value(QStringLiteral("rom.device")).toString();
            if ((key == QLatin1String("rom.on")) || (key == QLatin1String("rom.file"))) {
                QVariantMap roms = values.value(QStringLiteral("roms")).toMap();
                QVariantMap rom  = roms.value(at).toMap();
                rom.insert((key == QLatin1String("rom.on")) ? QStringLiteral("rom") : QStringLiteral("file"), values.value(key));
                roms.insert(at, rom);
                values.insert(QStringLiteral("roms"), roms);
            } else if (key == QLatin1String("devices")) {
                /* A device passed through takes its group along */
                QVariantList rows = values.value(key).toList();
                markGroups(rows);
                values.insert(key, rows);
                /* The ROM applies to a device passed through */
                const QStringList checked = checkedLocations(values);
                if (!checked.contains(at))
                    values.insert(QStringLiteral("rom.device"), checked.isEmpty() ? QString() : checked.first());
            }
        });
        nameDevices(form);
        return form;
    }
#endif

    /* ---- PC Cards ---- */

    Choices
    pcCardChoices(int socket)
    {
        const DeviceList cards {
            [](int c) -> const char * { return (c < pcmcia_card_count()) ? pcmcia_card_get_internal_name(c) : nullptr; },
            pcmcia_card_get_device
        };
        /* A CompactFlash card goes in with its image from the status bar */
        return deviceChoices(cards, [socket](int c) { return !pcmcia_card_is_cf(c) || (c == pcmcia_card_type[socket]); }, {}, false);
    }

    bool
    pcCardNetwork(const Draft &draft, int socket)
    {
        const int card = number(draft, QStringLiteral("pcmcia.card.%1").arg(socket));
        return draft.value(QStringLiteral("pcmcia.on")).toBool() && (card >= 0) && pcmcia_card_is_network(card);
    }

    /* In the network cards' words */
    Choices
    netTypeChoices()
    {
        Choices choices {
            { NET_TYPE_NONE,  tr("Not connected")             },
            { NET_TYPE_SLIRP, tr("Shared with this computer") },
        };
        if (network_ndev > 1)
            choices.append({ NET_TYPE_PCAP, tr("Bridged to one of this computer's adapters") });
        return choices;
    }

    Choices
    hostChoices()
    {
        Choices choices;
        for (int c = 0; c < network_ndev; c++)
            choices.append({ QString::fromUtf8(network_devs[c].device), trName(network_devs[c].description) });
        return choices;
    }

    QChar
    socketLetter(int socket)
    {
        return QChar(QLatin1Char('A').unicode() + socket);
    }

    /* As the old dialog: with the controller fitted and its sockets running,
       before and after, a card put in, taken out, swapped or set up anew
       goes in at once, as from the PC Card icon */
    parts::Apply
    pcCardsApply(const Draft &draft)
    {
        const bool live = draft.value(QStringLiteral("pcmcia.on")).toBool() && pcmcia_enabled && pcmcia_slots_active();
        return live ? parts::Apply::Live : parts::Apply::Restart;
    }

    /* The card in socket s, taken out and put back with a setting changed
       at once, unless another card goes in */
    std::function<void()>
    pcCardAgain(Host &host, int s)
    {
        return [&host, s] {
            const int c = number(host.draft(), QStringLiteral("pcmcia.card.%1").arg(s));
            if ((c > 0) && (c == pcmcia_card_type[s]))
                pcmcia_request_reinsert(s);
        };
    }

    /* A setting of the card in socket s, done at once as above */
    void
    pcCardSetting(Part &part, Host &host, int s)
    {
        part.applies = pcCardsApply;
        part.live    = [&host, s, write = part.write](const QVariant &v) {
            liveChange(host, [write, v] { write(v); }, pcCardAgain(host, s));
        };
    }

    /* The card in a socket; its connection is in Network */
    void
    addSocket(Table &table, Host &host, int s)
    {
        const QString cardKey = QStringLiteral("pcmcia.card.%1").arg(s);

        Part card(cardKey, otherSection, QStringLiteral("choice"), tr("Socket %1").arg(socketLetter(s)));
        card.read      = [s] { return pcmcia_card_type[s]; };
        card.write     = [s](const QVariant &v) { pcmcia_card_type[s] = v.toInt(); };
        card.applies   = pcCardsApply;
        card.live      = [s](const QVariant &v) { pcmcia_request_card(s, v.toInt()); };
        card.choices   = [s](const Draft &) { return pcCardChoices(s); };
        card.shown     = [](const Draft &draft) { return draft.value(QStringLiteral("pcmcia.on")).toBool(); };
        card.byDefault = 0;
        card.help      = [s](const Draft &draft) { return pcCardNetwork(draft, s) ? tr("Its connection is set in Network.") : QString(); };
        card.extras    = [s](const Draft &draft) {
            if (!pcCardNetwork(draft, s))
                return QVariantMap();
            return QVariantMap {
                   { QStringLiteral("links"), QVariantList { QVariantMap { { QStringLiteral("key"), QStringLiteral("show:network") }, { QStringLiteral("text"), tr("Go to Network") } } } }
            };
        };
        table.parts.add(card);
        table.devices.insert(cardKey, [&host, cardKey, s](const Draft &draft) {
            const int c = number(draft, cardKey);
            DeviceRef ref { ((c >= 0) && (c < pcmcia_card_count())) ? pcmcia_card_get_device(c) : nullptr, s + 1 };
            /* The card in the socket now takes new options by going in again */
            if ((pcCardsApply(draft) == parts::Apply::Live) && (c > 0) && (c == pcmcia_card_type[s]))
                ref.retake = [s] { pcmcia_request_reinsert(s); };
            return ref;
        });
    }

    /* A network card in a socket, under its name, as a network card's
       connection is */
    void
    addSocketNetwork(Table &table, Host &host, int s)
    {
        const QString cardKey = QStringLiteral("pcmcia.card.%1").arg(s);
        const QString netKey  = QStringLiteral("pcmcia.net.%1").arg(s);
        const QString hostKey = QStringLiteral("pcmcia.host.%1").arg(s);

        Part named(QStringLiteral("pcmcia.network.%1").arg(s), networkSection, QStringLiteral("heading"));
        named.label = [s, cardKey](const Draft &draft) {
            const int c = number(draft, cardKey);
            return tr("PC Card in socket %1: %2").arg(socketLetter(s), deviceName(pcmcia_card_get_device(c), pcmcia_card_get_internal_name(c)));
        };
        named.shown = [s](const Draft &draft) { return pcCardNetwork(draft, s); };
        table.parts.add(named);

        Part net(netKey, networkSection, QStringLiteral("choice"), tr("Connection"));
        net.read      = [s] { return pcmcia_net_type[s]; };
        net.write     = [s](const QVariant &v) { pcmcia_net_type[s] = v.toInt(); };
        net.choices   = [](const Draft &) { return netTypeChoices(); };
        net.shown     = [s](const Draft &draft) { return pcCardNetwork(draft, s); };
        net.byDefault = NET_TYPE_SLIRP;
        pcCardSetting(net, host, s);
        table.parts.add(net);

        /* The sockets follow the network cards in the emulator's numbering
           of the forwarding rules */
        const auto forwarded = [s, netKey](const Draft &draft) {
            return pcCardNetwork(draft, s) && (number(draft, netKey) == NET_TYPE_SLIRP);
        };
        const auto liveToo = [&host, s](Part &part) { pcCardSetting(part, host, s); };
        addForwarding(table, host, QStringLiteral("pcmcia.forwarding.%1").arg(s), networkSection, NET_CARD_MAX + s,
                      tr("PC Card in socket %1").arg(socketLetter(s)), forwarded, liveToo);

        Part iface(hostKey, networkSection, QStringLiteral("choice"), tr("Adapter"));
        iface.read    = [s] { return QString::fromUtf8(pcmcia_net_host[s]); };
        iface.write   = [s](const QVariant &v) { snprintf(pcmcia_net_host[s], sizeof(pcmcia_net_host[s]), "%s", v.toString().toUtf8().constData()); };
        iface.choices = [](const Draft &) { return hostChoices(); };
        pcCardSetting(iface, host, s);
        iface.shown   = [s, netKey](const Draft &draft) {
            return pcCardNetwork(draft, s) && (number(draft, netKey) == NET_TYPE_PCAP);
        };
        /* The interface stays as it is until the card uses one */
        const auto shown = iface.shown;
        iface.fit        = [shown](const Draft &draft, const QVariant &wish) {
            return shown(draft) ? fitChoice(hostChoices(), wish) : wish;
        };
        table.parts.add(iface);
    }
}

void
addPorts(Table &table, Host &host)
{
    table.section(portsSection, tr("Ports"));

    table.parts.add(Part(QStringLiteral("ports.serial"), portsSection, QStringLiteral("heading"), tr("Serial ports")));
    for (int i = 0; i < serialShown; i++)
        addPort(table, host, false, i);

    table.parts.add(Part(QStringLiteral("ports.parallel"), portsSection, QStringLiteral("heading"), tr("Parallel ports")));
    for (int i = 0; i < PARALLEL_MAX; i++)
        addPort(table, host, true, i);

    Part dma(QStringLiteral("lpt.ecpdma"), portsSection, QStringLiteral("choice"), tr("Parallel port DMA channel"));
    dma.read    = [] { return jumpered_internal_ecp_dma; };
    dma.write   = [](const QVariant &v) { jumpered_internal_ecp_dma = v.toInt(); };
    dma.choices = [](const Draft &draft) {
        const int  m       = machineOf(draft);
        const bool jumpers = machine_has_jumpered_ecp_dma(m, DMA_ANY) != 0;
        Choices    choices;
        for (int i = 0; i < 9; i++) {
            const int channel = machine_map_jumpered_ecp_dma(i);
            if (jumpers ? ((channel == DMA_NONE) || !machine_has_jumpered_ecp_dma(m, channel)) : (channel != DMA_NONE))
                continue;
            choices.append({ channel, trName(machine_get_jumpered_ecp_dma_name(i)) });
        }
        return choices;
    };
    /* Without jumpers there is only None, which the fit keeps */
    dma.shown             = [](const Draft &draft) { return machine_has_jumpered_ecp_dma(machineOf(draft), DMA_ANY) != 0; };
    const auto dmaChoices = dma.choices;
    dma.editable          = [dmaChoices](const Draft &draft) { return dmaChoices(draft).size() > 1; };
    dma.help              = [](const Draft &) { return tr("Used by the board's own parallel port in its fast (ECP) mode."); };
    table.parts.add(dma);

    table.parts.add(Part(QStringLiteral("ports.usb"), portsSection, QStringLiteral("heading"), tr("USB")));
    table.parts.add(usbPart(table, QStringLiteral("usb.card"), tr("USB card"), { usb_card_get_internal_name, usb_card_get_device }, &usb_card_type, true));
    table.parts.add(usbPart(table, QStringLiteral("usb.hub"), tr("USB hub"), { usb_hub_get_internal_name, usb_hub_get_device }, &usb_hub_type, false));
    Part msd = usbPart(table, QStringLiteral("usb.msd"), tr("USB storage adapter"), { usb_msd_get_internal_name, usb_msd_get_device }, &usb_msd_type, false);
    msd.help = [](const Draft &draft) {
        return (number(draft, QStringLiteral("usb.msd")) > 0) ? tr("Its drives are set up in Storage, on the SCSI channels named USB Mass Storage, one logical unit each in channel order.") : QString();
    };
    msd.extras = [](const Draft &draft) {
        if (number(draft, QStringLiteral("usb.msd")) <= 0)
            return QVariantMap();
        return QVariantMap {
            { QStringLiteral("links"), QVariantList { QVariantMap { { QStringLiteral("key"), QStringLiteral("show:storage") }, { QStringLiteral("text"), tr("Go to Storage") } } } }
        };
    };
    table.parts.add(msd);
}

void
addOther(Table &table, Host &host)
{
    table.section(otherSection, tr("Other devices"));

    Part rtc(QStringLiteral("isartc"), otherSection, QStringLiteral("choice"), tr("Clock card"));
    rtc.read      = [] { return isartc_type; };
    rtc.write     = [](const QVariant &v) { isartc_type = v.toInt(); };
    rtc.byDefault = 0;
    rtc.choices   = [](const Draft &draft) {
        const int m = machineOf(draft);
        return deviceChoices({ isartc_get_internal_name, isartc_get_device }, [m](int i) { return device_is_valid(isartc_get_device(i), m) != 0; }, {}, false);
    };
    const auto rtcChoices = rtc.choices;
    rtc.editable          = [rtcChoices](const Draft &draft) { return hasIsaOrSidecar(machineOf(draft)) && (rtcChoices(draft).size() > 1); };
    table.parts.add(rtc);
    table.devices.insert(rtc.key, [](const Draft &draft) { return DeviceRef { deviceAt(isartc_get_device, number(draft, QStringLiteral("isartc"))), 0 }; });

    for (const MemoryFamily &family : memoryFamilies) {
        for (int i = 0; i < ISAMEM_MAX; i++)
            table.parts.add(memoryBoard(table, host, family, i));
    }

    for (int i = 0; i < ISAROM_MAX; i++) {
        const QString key = QStringLiteral("isarom.%1").arg(i);
        Part          rom(key, otherSection, QStringLiteral("device"));
        rom.read      = [i] { return isarom_type[i]; };
        rom.write     = [i](const QVariant &v) { isarom_type[i] = v.toInt(); };
        rom.byDefault = 0;
        rom.fit       = [](const Draft &draft, const QVariant &wish) { return QVariant(romBoardFits(wish.toInt(), machineOf(draft)) ? wish.toInt() : 0); };
        rom.shown     = [key](const Draft &draft) { return added(draft, key); };
        rom.label     = [key](const Draft &draft) { return deviceName(isarom_get_device(std::max(0, number(draft, key)))); };
        rom.help      = [](const Draft &) { return tr("ROM board"); };
        rom.extras    = [](const Draft &) { return removable(); };
        table.parts.add(rom);
        table.devices.insert(key, [key, i](const Draft &draft) { return DeviceRef { isarom_get_device(std::max(0, number(draft, key))), i + 1 }; });
        table.actions.insert(key, [&host, key](const QString &action) -> Form * {
            if (action == QLatin1String("remove"))
                host.set(key, 0);
            return nullptr;
        });
    }

    for (const Single &single : singles) {
        const QString key = QString::fromLatin1(single.key);
        Part          part(key, otherSection, QStringLiteral("device"), deviceName(single.device));
        int          *setting = single.setting;
        part.read             = [setting] { return *setting != 0; };
        part.write            = [setting](const QVariant &v) { *setting = v.toBool() ? 1 : 0; };
        part.byDefault        = false;
        if (single.clears)
            part.fit = [&single](const Draft &draft, const QVariant &wish) { return QVariant(wish.toBool() && singleFits(single, machineOf(draft))); };
        part.shown  = [key, &single](const Draft &draft) { return added(draft, key) && singleFits(single, machineOf(draft)); };
        part.help   = [&single](const Draft &) { return tr(single.help); };
        part.extras = [](const Draft &) { return removable(); };
        table.parts.add(part);
        const device_t *device = single.device;
        table.devices.insert(key, [device](const Draft &) { return DeviceRef { device, 0 }; });
        table.actions.insert(key, [&host, key](const QString &action) -> Form * {
            if (action == QLatin1String("remove"))
                host.set(key, false);
            return nullptr;
        });
    }

    Part add(QStringLiteral("other.add"), otherSection, QStringLiteral("button"), tr("Add a device…"));
    add.extras = [](const Draft &) { return QVariantMap {
                                         { QStringLiteral("action"),   QStringLiteral("add")  },
                                         { QStringLiteral("iconName"), QStringLiteral("plus") }
 }; };
    table.parts.add(add);
    table.actions.insert(add.key, [&host](const QString &) { return addForm(host); });

#ifdef USE_VFIO
    Part vfio(QStringLiteral("vfio"), otherSection, QStringLiteral("device"), tr("PCI passthrough"));
    vfio.read  = [] { return QVariant(vfioRead()); };
    vfio.write = vfioWrite;
    vfio.fit   = [](const Draft &, const QVariant &wish) { return QVariant(byLocation(wish.toList())); };
    vfio.text  = [](const Draft &, const QVariant &value) {
        QStringList locations;
        for (const QVariant &entry : value.toList())
            locations.append(locationOf(entry));
        return locations.isEmpty() ? tr("None") : locations.join(QStringLiteral(", "));
    };
    vfio.help = [](const Draft &draft) {
        QStringList locations;
        for (const QVariant &entry : draft.value(QStringLiteral("vfio")).toList())
            locations.append(locationOf(entry));
        return locations.isEmpty() ? tr("No host devices are passed through.") : locations.join(QStringLiteral(", "));
    };
    vfio.extras = [](const Draft &) {
        return QVariantMap {
            { QStringLiteral("actions"), QVariantList { QVariantMap { { QStringLiteral("key"), QStringLiteral("change") }, { QStringLiteral("text"), tr("Change…") } } } }
        };
    };
    table.parts.add(vfio);
    table.actions.insert(vfio.key, [&host](const QString &) { return vfioForm(host); });
#endif

    table.parts.add(Part(QStringLiteral("other.pcmcia"), otherSection, QStringLiteral("heading"), tr("PC Cards")));
    Part pcmcia(QStringLiteral("pcmcia.on"), otherSection, QStringLiteral("check"), tr("PC Card controller"));
    pcmcia.read      = [] { return pcmcia_enabled != 0; };
    pcmcia.write     = [](const QVariant &v) { pcmcia_enabled = v.toBool() ? 1 : 0; };
    pcmcia.byDefault = false;
    pcmcia.fit       = [](const Draft &draft, const QVariant &wish) { return QVariant(wish.toBool() && hasIsaOrSidecar(machineOf(draft))); };
    pcmcia.editable  = [](const Draft &draft) { return hasIsaOrSidecar(machineOf(draft)); };
    pcmcia.help      = [](const Draft &) {
        return tr("A Cirrus Logic CL-PD6722 with two sockets, on ISA at ports 3E0h-3E1h. DOS card and socket services, Windows 95 and 98, and Linux find it.");
    };
    table.parts.add(pcmcia);
    for (int s = 0; s < PCMCIA_SOCKETS; s++)
        addSocket(table, host, s);
}

void
addPcCardNetworks(Table &table, Host &host)
{
    for (int s = 0; s < PCMCIA_SOCKETS; s++)
        addSocketNetwork(table, host, s);
}
}
