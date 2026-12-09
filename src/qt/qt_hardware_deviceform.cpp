/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          DeviceForm, one device's options as a dialog of the Hardware
 *          page, its fields drawn from the device's device_config_t list.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_deviceform.hpp"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <optional>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/midi_rtmidi.h>
#include <86box/mem.h>
#include <86box/random.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/thread.h>
#include <86box/network.h>
#include <86box/scsi.h>
}

#ifdef Q_OS_WINDOWS
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#    include <setupapi.h>
#    include <devguid.h>
#endif

using hardware::OptionType;

namespace {

QString
tr(const char *text)
{
    return QCoreApplication::translate("Hardware", text);
}

/* The devices' own words, as the old dialog translated them */
QString
trDevice(const char *text)
{
    return text ? QCoreApplication::translate("DeviceConfig", text) : QString();
}

int
typeOf(const device_config_t *config)
{
    return config->type & CONFIG_TYPE_MASK;
}

/* The kind of value an option holds in the configuration */
int
majorOf(const device_config_t *config)
{
    return (typeOf(config) >> CONFIG_SHIFT) << CONFIG_SHIFT;
}

/* What draws the option, without the performance warning */
int
drawnAs(const device_config_t *config)
{
    return config->type & ~(CONFIG_WARN_PERFORMANCE | CONFIG_DEP);
}

/* An option as it stands: kept for the restart, else as configured */
QVariant
storedOption(const hardware::Host &host, const QByteArray &section, const device_config_t *config)
{
    const QString  name    = QString::fromUtf8(config->name);
    const QVariant pending = host.pendingOption(QString::fromUtf8(section), name);
    const char    *sec     = section.constData();

    if (pending.isValid())
        return (drawnAs(config) == CONFIG_BINARY) ? QVariant(pending.toInt() > 0) : pending;

    switch (majorOf(config)) {
        case CONFIG_TYPE_INT:
            {
                const int value = config_get_int(sec, config->name, config->default_int);
                return (drawnAs(config) == CONFIG_BINARY) ? QVariant(value > 0) : QVariant(value);
            }
        case CONFIG_TYPE_HEX16:
            return config_get_hex16(sec, config->name, config->default_int);
        case CONFIG_TYPE_HEX20:
            return config_get_hex20(sec, config->name, config->default_int);
        case CONFIG_TYPE_STRING:
            {
                const char *value = config_get_string(sec, config->name, const_cast<char *>(config->default_string));
                return QString::fromUtf8(value ? value : "");
            }
        case CONFIG_TYPE_MAC:
            if (config_get_mac(sec, config->name, config->default_int) & 0xff000000)
                return {};
            return QString::fromUtf8(config_get_string(sec, config->name, const_cast<char *>(config->default_string))).toUpper();
        default:
            return {};
    }
}

/* What an option asks the machine for, by its name: irq, irq2; dma,
   dma16; base, base2, base401, addr as I/O addresses */
std::optional<hardware::Claim::Kind>
claimKind(const device_config_t *config)
{
    static const QRegularExpression irq(QStringLiteral("^irq\\d*$"));
    static const QRegularExpression dma(QStringLiteral("^dma\\d*$"));
    static const QRegularExpression address(QStringLiteral("^(base|addr)\\d*$"));
    const QString                   name = QString::fromUtf8(config->name);
    if ((majorOf(config) == CONFIG_TYPE_INT) && irq.match(name).hasMatch())
        return hardware::Claim::Kind::Irq;
    if ((majorOf(config) == CONFIG_TYPE_INT) && dma.match(name).hasMatch())
        return hardware::Claim::Kind::Dma;
    if ((majorOf(config) == CONFIG_TYPE_HEX16) && address.match(name).hasMatch())
        return hardware::Claim::Kind::Address;
    return std::nullopt;
}

/* An option set to none: its list calls the value None or Disabled;
   without such an entry, an IRQ or address of 0 or a channel below 0 */
bool
asksForNone(const device_config_t *config, hardware::Claim::Kind kind, int value)
{
    for (const device_config_selection_t *s = config->selection; s->description && s->description[0]; ++s) {
        if (s->value == value)
            return !qstrcmp(s->description, "None") || !qstrcmp(s->description, "Disabled");
    }
    return (kind == hardware::Claim::Kind::Dma) ? (value < 0) : (value <= 0);
}

QVariantMap
choice(const QVariant &value, const QString &text, bool fits = true, const QString &detail = {})
{
    QVariantMap c {
        { QStringLiteral("value"), value },
        { QStringLiteral("text"),  text  }
    };
    if (!fits)
        c.insert(QStringLiteral("fits"), false);
    if (!detail.isEmpty())
        c.insert(QStringLiteral("detail"), detail);
    return c;
}

/* The host's serial ports, by path, with a name to show */
QMap<QString, QString>
serialPorts()
{
    QMap<QString, QString> ports;
#ifdef Q_OS_WINDOWS
    auto classDevs = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
    if (classDevs) {
        SP_DEVINFO_DATA devInfo = { .cbSize = sizeof(SP_DEVINFO_DATA) };
        char            buf[1024];
        DWORD           bufSize;
        for (int i = 0; SetupDiEnumDeviceInfo(classDevs, i, &devInfo); i++) {
            bufSize   = sizeof(buf);
            auto hKey = SetupDiOpenDevRegKey(classDevs, &devInfo, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
            if (!hKey || (RegQueryValueExA(hKey, "PortName", NULL, NULL, (unsigned char *) buf, &bufSize) != ERROR_SUCCESS))
                continue;
            QString path(buf);
            buf[0] = '\0';
            SetupDiGetDeviceRegistryPropertyA(classDevs, &devInfo, SPDRP_FRIENDLYNAME, &bufSize, (unsigned char *) buf, sizeof(buf), nullptr);
            QString name(buf);
            if (name.isEmpty())
                ports[path] = path;
            else if (name.contains(path, Qt::CaseInsensitive))
                ports[path] = name;
            else
                ports[path] = QStringLiteral("%1 (%2)").arg(name, path);
        }
    }
#elif defined(Q_OS_LINUX)
    QDir                            classDir(QStringLiteral("/sys/class/tty/"));
    QDir                            devDir(QStringLiteral("/dev/"));
    static const QRegularExpression folders(QStringLiteral("[^/]*/"));
    for (const auto &device : classDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        auto driver = QFile::symLinkTarget(classDir.absoluteFilePath(device) + QStringLiteral("/device/driver"));
        if (!driver.isEmpty() && devDir.exists(device)) {
            QFileInfo info(devDir.canonicalPath() + QLatin1Char('/') + device);
            if (info.isReadable() && info.isWritable())
                ports[info.canonicalFilePath()] = QStringLiteral("%1 (%2)").arg(device, driver.replace(folders, QString()));
        }
    }
#else
    QDir devDir(QStringLiteral("/dev/"));
#    ifdef Q_OS_DARWIN
    devDir.setNameFilters({ QStringLiteral("tty.*"), QStringLiteral("cu.*") });
#    else
    devDir.setNameFilters({ QStringLiteral("tty[a-z]"), QStringLiteral("tty[0-9a-zA-Z][0-9]*"), QStringLiteral("cua[0-9a-zA-Z][0-9]*"), QStringLiteral("dty[0-9a-zA-Z][0-9]*") });
#    endif
    const QDir::Filters flags = QDir::Files | QDir::NoSymLinks | QDir::Readable | QDir::Writable | QDir::NoDotAndDotDot | QDir::System;
    for (const auto &device : devDir.entryInfoList(flags))
        ports[device.canonicalFilePath()] = device.fileName();
#endif
    return ports;
}

/* A MAC half for a card: an OUI leaves the multicast bit clear and sets the
   locally administered one */
QString
generatedMac(bool oui)
{
    uint8_t first = random_generate();
    if (oui)
        first = (first & 0xfc) | 0x02;
    return QString::asprintf("%02X:%02X:%02X", first, random_generate(), random_generate());
}

/* The file kinds of an option's filter ("Desc (*.a *.b)|…"), then all
   files */
QStringList
fileFilters(const char *filter)
{
    QStringList                     filters;
    const QString                   first = QString::fromUtf8(filter ? filter : "").section(QLatin1Char('|'), 0, 0);
    static const QRegularExpression kinds(QStringLiteral(R"(^(.+) \((\*\.[^\s()]+(?:\s+\*\.[^\s()]+)*)\)$)"));
    const auto                      match = kinds.match(first);
    if (match.hasMatch())
        filters << QStringLiteral("%1 (%2)").arg(trDevice(match.captured(1).toUtf8().constData()), match.captured(2).simplified());
    filters << tr("All files") + QStringLiteral(" (*)");
    return filters;
}

/* Text kept to a mask, as the old fields' input masks did: 9 a digit, H a
   hex digit; what does not fit is dropped */
QString
masked(const QString &text, const QString &mask)
{
    QString kept;
    for (const QChar c : text) {
        if (kept.size() == mask.size())
            break;
        const bool hex = mask.at(kept.size()) == QLatin1Char('H');
        if (c.isDigit() || (hex && QStringLiteral("abcdefABCDEF").contains(c)))
            kept += c.toUpper();
    }
    return kept;
}

}

DeviceForm::DeviceForm(hardware::Host &host, const hardware::DeviceRef &ref, const QString &where, QObject *parent)
    : Form(parent)
    , host(host)
    , ref(ref)
{
    setTitle(hardware::deviceName(ref.device), where);
    setResettable(true);
    if (!ref.device)
        return;

    device_context_t context;
    device_set_context(&context, ref.device, ref.instance);
    section = QByteArray(context.name);

    QString fold;
    bool    guarded = false;
    for (const device_config_t *config = ref.device->config; config && (config->type != CONFIG_END); ++config) {
        /* Options of the BIOS's own are not the user's */
        if (config->type & CONFIG_DEP)
            continue;

        const int type = typeOf(config);
        if ((type == CONFIG_ADVANCED) || (type == CONFIG_DRIVER_COMPAT)) {
            fold    = QStringLiteral("fold:%1").arg(options.size());
            guarded = (type == CONFIG_DRIVER_COMPAT);
            options.append({ config, fold, guarded, {}, {} });
            continue;
        }

        Option option { config, fold, guarded, {}, {} };
        if (type != CONFIG_GROUP) {
            if ((drawnAs(config) == CONFIG_BIOS) && (stored(config).toString().length() == 1)) {
                /* A BIOS kept by its old one-letter name */
                device_migrate_config_bios(config, section.constData());
            }
            option.stored = stored(config);
            option.value  = option.stored;
            /* A MAC never set gets the device's own or a new one */
            if ((drawnAs(config) == CONFIG_MAC) && !option.stored.isValid())
                option.value = config->default_string ? QString::fromUtf8(config->default_string).toUpper() : generatedMac(!strcmp(config->name, "mac_oui"));
        }
        options.append(option);
    }
    update();
}

QVariant
DeviceForm::stored(const device_config_t *config) const
{
    return storedOption(host, section, config);
}

QVariant
DeviceForm::byDefault(const device_config_t *config) const
{
    switch (majorOf(config)) {
        case CONFIG_TYPE_INT:
            return (drawnAs(config) == CONFIG_BINARY) ? QVariant(config->default_int > 0) : QVariant(config->default_int);
        case CONFIG_TYPE_HEX16:
        case CONFIG_TYPE_HEX20:
            return config->default_int;
        case CONFIG_TYPE_MAC:
            for (const Option &option : options) {
                if (option.config == config)
                    return config->default_string ? QVariant(QString::fromUtf8(config->default_string).toUpper()) : option.value;
            }
            return {};
        default:
            return QString::fromUtf8(config->default_string ? config->default_string : "");
    }
}

/* The BIOS picked now, by internal name */
QString
DeviceForm::biosNow() const
{
    for (const Option &option : options) {
        if (option.value.isValid() && (drawnAs(option.config) == CONFIG_BIOS))
            return option.value.toString();
    }
    return {};
}

void
DeviceForm::update()
{
    const QString  bios      = biosNow();
    const uint64_t biosFlags = bios.isEmpty() ? 0 : device_get_bios_flags(ref.device, bios.toUtf8().constData());
    const bool     hasBios   = !bios.isEmpty();

    /* Slots the other EISA cards hold, by the draft's cards */
    QSet<int> takenSlots;
    if (ref.device && (ref.device->flags & DEVICE_EISA)) {
        const parts::Draft &draft  = host.draft();
        auto                slotOf = [this](const device_t *dev, int instance) {
            int def = 1;
            for (const device_config_t *c = dev->config; c && (c->type != CONFIG_END); ++c) {
                if (!strcmp(c->name, "slot")) {
                    def = c->default_int;
                    break;
                }
            }
            device_context_t context;
            device_set_context(&context, dev, instance);
            const QVariant pending = host.pendingOption(QString::fromUtf8(context.name), QStringLiteral("slot"));
            return pending.isValid() ? pending.toInt() : config_get_int(context.name, "slot", def);
        };
        auto take = [&](const device_t *dev, int instance) {
            if (dev && (dev->flags & DEVICE_EISA) && !((dev == ref.device) && (instance == ref.instance)))
                takenSlots.insert(slotOf(dev, instance));
        };
        for (int i = 0; i < SCSI_CARD_MAX; i++) {
            const int card = draft.contains(QStringLiteral("scsi.%1").arg(i)) ? hardware::number(draft, QStringLiteral("scsi.%1").arg(i)) : scsi_card_current[i];
            take((card >= 0) ? scsi_card_getdevice(card) : nullptr, i + 1);
        }
        for (int i = 0; i < NET_CARD_MAX; i++) {
            const QString key  = QStringLiteral("net.%1.card").arg(i);
            const int     card = draft.contains(key) ? hardware::number(draft, key) : net_cards_conf[i].device_num;
            take((card >= 0) ? network_card_getdevice(card) : nullptr, i + 1);
        }
    }

    QList<QVariantMap> fields;
    for (int i = 0; i < options.size(); i++) {
        Option                &option = options[i];
        const device_config_t *config = option.config;
        const int              drawn  = drawnAs(config);

        QVariantMap field {
            { QStringLiteral("key"),     QString::fromUtf8(config->name) },
            { QStringLiteral("label"),   trDevice(config->description)   },
            { QStringLiteral("value"),   option.value                    },
            { QStringLiteral("enabled"), !option.guarded || unlocked     },
        };
        if (!option.fold.isEmpty())
            field.insert(QStringLiteral("fold"), option.fold);

        switch (drawn) {
            case CONFIG_ADVANCED:
            case CONFIG_DRIVER_COMPAT:
                {
                    const QString key     = QStringLiteral("fold:%1").arg(i);
                    bool          changed = false;
                    for (const Option &inner : std::as_const(options)) {
                        if ((inner.fold == key) && inner.value.isValid() && (inner.value != byDefault(inner.config)))
                            changed = true;
                    }
                    const bool described = config->description && config->description[0];
                    fields.append({
                        { QStringLiteral("key"),     key                                                                                                                    },
                        { QStringLiteral("kind"),    QStringLiteral("fold")                                                                                                 },
                        { QStringLiteral("label"),   described ? trDevice(config->description) : ((drawn == CONFIG_ADVANCED) ? tr("Advanced") : tr("Driver compatibility")) },
                        { QStringLiteral("changed"), changed                                                                                                                },
                    });
                    if (drawn == CONFIG_DRIVER_COMPAT) {
                        fields.append({
                            { QStringLiteral("key"),   key + QStringLiteral(":caution")                      },
                            { QStringLiteral("kind"),  QStringLiteral("note")                                },
                            { QStringLiteral("fold"),  key                                                   },
                            { QStringLiteral("warn"),  true                                                  },
                            { QStringLiteral("label"), tr("Do not touch unless you know what you're doing.") }
                        });
                        fields.append({
                            { QStringLiteral("key"),   key + QStringLiteral(":hint")                                     },
                            { QStringLiteral("kind"),  QStringLiteral("note")                                            },
                            { QStringLiteral("fold"),  key                                                               },
                            { QStringLiteral("label"), tr("Clear a switch to use the corresponding datasheet behavior.") }
                        });
                        fields.append({
                            { QStringLiteral("key"),   QStringLiteral("__unlock")  },
                            { QStringLiteral("kind"),  QStringLiteral("check")     },
                            { QStringLiteral("fold"),  key                         },
                            { QStringLiteral("label"), tr("I know what I'm doing") },
                            { QStringLiteral("value"), unlocked                    }
                        });
                    }
                    continue;
                }
            case CONFIG_GROUP:
                field.insert(QStringLiteral("key"), QStringLiteral("group:%1").arg(i));
                field.insert(QStringLiteral("kind"), QStringLiteral("heading"));
                fields.append(field);
                continue;
            case CONFIG_BINARY:
                field.insert(QStringLiteral("kind"), QStringLiteral("check"));
                if ((config->type & CONFIG_WARN_PERFORMANCE) && option.value.toBool()) {
                    field.insert(QStringLiteral("help"), QCoreApplication::translate("SettingsMachine", "These settings are only needed by software that depends on very specific hardware behavior. They can greatly reduce performance."));
                    field.insert(QStringLiteral("warn"), true);
                }
                break;
            case CONFIG_INT:
            case CONFIG_SELECTION:
            case CONFIG_MEMORY:
            case CONFIG_HEX16:
            case CONFIG_HEX20:
                {
                    /* A BIOS can bound a card's memory */
                    int        least = 0;
                    int        most  = 65535;
                    const bool first = !strcmp(config->name, "memory") || !strcmp(config->name, "framebuffer_memory");
                    if (hasBios && first) {
                        if (biosFlags & BIOS_LIMIT_MIN_MEMORY)
                            least = biosFlags & 0xff;
                        if (biosFlags & BIOS_LIMIT_MAX_MEMORY)
                            most = (biosFlags >> 8) & 0xff;
                        if (biosFlags & BIOS_FIXED_MEMORY)
                            least = most = config->default_int;
                    } else if (hasBios && !strcmp(config->name, "texture_memory")) {
                        if (biosFlags & BIOS_LIMIT_MIN_MEMORY_2)
                            least = (biosFlags >> 16) & 0xff;
                        if (biosFlags & BIOS_LIMIT_MAX_MEMORY_2)
                            most = (biosFlags >> 24) & 0xff;
                    }

                    QVariantList choices;
                    const bool   eisaSlot = !strcmp(config->name, "slot") && !takenSlots.isEmpty();
                    const bool   in530    = hasBios && !strcmp(config->name, "boot_logo") && !strcmp(ref.device->internal_name, "in530");
                    if (in530) {
                        /* The logos the picked BIOS carries */
                        choices << choice(4, trDevice("Disabled"));
                        if (bios == QLatin1String("in530_pb_111j"))
                            choices << choice(1, trDevice("Packard Bell")) << choice(2, trDevice("NEC")) << choice(3, trDevice("PowerMate"));
                        else if (bios == QLatin1String("in530_pb_129"))
                            choices << choice(1, trDevice("Packard Bell")) << choice(2, trDevice("Japaq")) << choice(3, trDevice("PowerMate"));
                        else
                            choices << choice(1, trDevice("Enabled"));
                    } else {
                        for (const device_config_selection_t *sel = config->selection; sel->description && sel->description[0]; ++sel) {
                            if ((sel->value < least) || (sel->value > most))
                                continue;
                            choices << choice(sel->value, trDevice(sel->description), !eisaSlot || !takenSlots.contains(sel->value));
                        }
                    }
                    /* The value follows the bounds: the closest size left */
                    bool there = false;
                    for (const QVariant &c : std::as_const(choices))
                        there |= (c.toMap().value(QStringLiteral("value")).toInt() == option.value.toInt());
                    if (!there && !choices.isEmpty()) {
                        QVariant pick = choices.last().toMap().value(QStringLiteral("value"));
                        for (const QVariant &c : std::as_const(choices)) {
                            if (c.toMap().value(QStringLiteral("value")).toInt() >= option.value.toInt()) {
                                pick = c.toMap().value(QStringLiteral("value"));
                                break;
                            }
                        }
                        if (!in530 && (first || !strcmp(config->name, "texture_memory")))
                            option.value = pick;
                        else if (in530) {
                            /* A logo this BIOS lacks: the default, as before */
                            option.value = choices.first().toMap().value(QStringLiteral("value"));
                            for (const QVariant &c : std::as_const(choices)) {
                                if (c.toMap().value(QStringLiteral("value")).toInt() == config->default_int)
                                    option.value = config->default_int;
                            }
                        }
                        field.insert(QStringLiteral("value"), option.value);
                    }
                    field.insert(QStringLiteral("kind"), QStringLiteral("choice"));
                    field.insert(QStringLiteral("choices"), choices);
                    if ((drawn == CONFIG_HEX16) || (drawn == CONFIG_HEX20))
                        field.insert(QStringLiteral("mono"), true);
                    if (choices.size() < 2)
                        field.insert(QStringLiteral("enabled"), false);
                    break;
                }
            case CONFIG_MIDI_OUT:
            case CONFIG_MIDI_IN:
                {
#ifdef USE_RTMIDI
                    QVariantList choices;
                    const bool   out   = (drawn == CONFIG_MIDI_OUT);
                    const int    count = out ? rtmidi_out_get_num_devs() : rtmidi_in_get_num_devs();
                    for (int d = 0; d < count; d++) {
                        char name[512] = { 0 };
                        if (out)
                            rtmidi_out_get_dev_name(d, name);
                        else
                            rtmidi_in_get_dev_name(d, name);
                        choices << choice(d, QString::fromUtf8(name));
                    }
                    field.insert(QStringLiteral("kind"), QStringLiteral("choice"));
                    field.insert(QStringLiteral("choices"), choices);
                    break;
#else
                    /* Without RtMidi there are no ports to pick, as before */
                    continue;
#endif
                }
            case CONFIG_SPINNER:
                field.insert(QStringLiteral("kind"), QStringLiteral("number"));
                field.insert(QStringLiteral("min"), config->spinner.min);
                field.insert(QStringLiteral("max"), config->spinner.max);
                if (config->spinner.step > 0)
                    field.insert(QStringLiteral("step"), config->spinner.step);
                field.insert(QStringLiteral("help"), tr("%1 to %2").arg(config->spinner.min).arg(config->spinner.max));
                break;
            case CONFIG_BIOS:
                {
                    QVariantList choices;
                    int          present = 0;
                    for (const device_config_bios_t *b = config->bios; b->name && b->internal_name && b->name[0] && b->internal_name[0] && (b->files_no != 0); ++b) {
                        int found = 0;
                        for (int f = 0; f < b->files_no; f++)
                            found += !!rom_present(b->files[f]);
                        const bool there = (b->files_no == -1) || (found == b->files_no);
                        present += there;
                        choices << choice(QString::fromUtf8(b->internal_name), trDevice(b->name), there, there ? QString() : tr("ROM missing"));
                    }
                    if (!present)
                        continue;
                    /* A BIOS whose ROM is gone gives way to the first there */
                    bool there = false;
                    for (const QVariant &c : std::as_const(choices)) {
                        const QVariantMap m = c.toMap();
                        there |= (m.value(QStringLiteral("value")) == option.value) && m.value(QStringLiteral("fits"), true).toBool();
                    }
                    if (!there) {
                        for (const QVariant &c : std::as_const(choices)) {
                            if (c.toMap().value(QStringLiteral("fits"), true).toBool()) {
                                option.value = c.toMap().value(QStringLiteral("value"));
                                break;
                            }
                        }
                        field.insert(QStringLiteral("value"), option.value);
                    }
                    field.insert(QStringLiteral("kind"), QStringLiteral("choice"));
                    field.insert(QStringLiteral("choices"), choices);
                    if (present < 2)
                        field.insert(QStringLiteral("enabled"), false);
                    break;
                }
            case CONFIG_FNAME:
                field.insert(QStringLiteral("kind"), QStringLiteral("file"));
                field.insert(QStringLiteral("filters"), fileFilters(config->file_filter));
                field.insert(QStringLiteral("mode"), config->default_int ? QStringLiteral("save") : QStringLiteral("open"));
                break;
            case CONFIG_STRING:
                field.insert(QStringLiteral("kind"), QStringLiteral("text"));
                break;
            case CONFIG_STRHEX:
                field.insert(QStringLiteral("kind"), QStringLiteral("hex"));
                field.insert(QStringLiteral("digits"), 4);
                break;
            case CONFIG_SERPORT:
                {
                    const QMap<QString, QString> ports = serialPorts();
                    QStringList                  paths = ports.keys();
                    QCollator                    collator(QLocale::English);
                    collator.setNumericMode(true);
                    std::sort(paths.begin(), paths.end(), collator);
                    QString now = option.value.toString();
#ifdef Q_OS_WINDOWS
                    if (now.startsWith(QStringLiteral("\\\\.\\")))
                        now.remove(0, 4);
#endif
                    QVariantList choices { choice(QString(), tr("None")) };
                    for (const QString &path : std::as_const(paths))
                        choices << choice(path, ports.value(path));
                    if (!ports.contains(now)) {
                        option.value = QString();
                        field.insert(QStringLiteral("value"), option.value);
                    }
                    field.insert(QStringLiteral("kind"), QStringLiteral("choice"));
                    field.insert(QStringLiteral("choices"), choices);
                    break;
                }
            case CONFIG_KEYCARD:
                field.insert(QStringLiteral("kind"), QStringLiteral("text"));
                field.insert(QStringLiteral("mono"), true);
                field.insert(QStringLiteral("placeholder"), QStringLiteral("000000000000"));
                field.insert(QStringLiteral("help"), tr("Eight digits of the serial number, then four hex digits of the application."));
                break;
            case CONFIG_MAC:
                field.insert(QStringLiteral("kind"), QStringLiteral("mac"));
                field.insert(QStringLiteral("actions"), QVariantList {
                                                            QVariantMap { { QStringLiteral("key"), QStringLiteral("generate") }, { QStringLiteral("text"), tr("Generate") } }
                });
                break;
            default:
                continue;
        }
        fields.append(field);
    }

    hardware::inMachineFolder(fields);
    show(fields);
}

void
DeviceForm::setValue(const QString &key, const QVariant &value)
{
    if (key == QLatin1String("__unlock")) {
        unlocked = value.toBool();
        update();
        return;
    }
    for (Option &option : options) {
        if (!option.value.isValid() || (QString::fromUtf8(option.config->name) != key))
            continue;
        if (option.guarded && !unlocked)
            return;
        const int drawn = drawnAs(option.config);
        if (drawn == CONFIG_STRHEX)
            option.value = masked(value.toString(), QStringLiteral("HHHH"));
        else if (drawn == CONFIG_KEYCARD)
            option.value = masked(value.toString(), QStringLiteral("99999999HHHH"));
        else
            option.value = parts::like(value, option.value);
        break;
    }
    update();
}

void
DeviceForm::act(const QString &key, const QString &action)
{
    if (action == QLatin1String("generate")) {
        for (Option &option : options) {
            if ((drawnAs(option.config) == CONFIG_MAC) && (QString::fromUtf8(option.config->name) == key))
                option.value = generatedMac(!strcmp(option.config->name, "mac_oui"));
        }
    }
    update();
}

void
DeviceForm::reset()
{
    for (Option &option : options) {
        if (option.value.isValid())
            option.value = byDefault(option.config);
    }
    update();
}

void
DeviceForm::accept()
{
    if (!acceptable())
        return;

    /* A device that takes options while the machine runs gets them now */
    const bool live  = ref.retake && host.running();
    bool       taken = false;
    const auto set   = [this, live, &taken](const QString &sec, const QString &name, OptionType type, const QVariant &value) {
        if (live)
            host.setLiveOption(sec, name, type, value);
        else
            host.setOption(sec, name, type, value);
        taken = true;
    };

    const QString sec = QString::fromUtf8(section);
    for (const Option &option : std::as_const(options)) {
        const device_config_t *config = option.config;
        const QString          name   = QString::fromUtf8(config->name);
        const int              drawn  = drawnAs(config);
        if (!option.value.isValid())
            continue;

        switch (drawn) {
            case CONFIG_BINARY:
                if (option.value.toBool() != option.stored.toBool())
                    set(sec, name, OptionType::Int, option.value.toBool() ? 1 : 0);
                break;
            case CONFIG_INT:
            case CONFIG_SELECTION:
            case CONFIG_MEMORY:
            case CONFIG_MIDI_OUT:
            case CONFIG_MIDI_IN:
            case CONFIG_SPINNER:
                if (option.value.toInt() != option.stored.toInt())
                    set(sec, name, OptionType::Int, option.value.toInt());
                break;
            case CONFIG_HEX16:
                if (option.value.toInt() != option.stored.toInt())
                    set(sec, name, OptionType::Hex16, option.value.toInt());
                break;
            case CONFIG_HEX20:
                if (option.value.toInt() != option.stored.toInt())
                    set(sec, name, OptionType::Hex20, option.value.toInt());
                break;
            case CONFIG_STRHEX:
            case CONFIG_KEYCARD:
                /* Kept in capitals: the key card checks its number so */
                if (option.value.toString().compare(option.stored.toString(), Qt::CaseInsensitive))
                    set(sec, name, OptionType::String, option.value.toString().toUpper());
                break;
            case CONFIG_MAC:
                /* Kept in small letters; one never set is written */
                if (!option.stored.isValid() || option.value.toString().compare(option.stored.toString(), Qt::CaseInsensitive))
                    set(sec, name, OptionType::String, option.value.toString().toLower());
                break;
            case CONFIG_STRING:
            case CONFIG_FNAME:
            case CONFIG_BIOS:
            case CONFIG_SERPORT:
                if (option.value.toString() != option.stored.toString())
                    set(sec, name, OptionType::String, option.value.toString());
                break;
            default:
                break;
        }
    }
    if (live && taken)
        ref.retake();
    emit finished(true);
}

namespace hardware {

QList<Claim>
claimsOf(const Host &host, const QString &part, const DeviceRef &ref)
{
    QList<Claim> claims;
    if (!ref.device)
        return claims;

    device_context_t context;
    device_set_context(&context, ref.device, ref.instance);
    const QByteArray section(context.name);
    const QString    name = deviceName(ref.device);
    for (const device_config_t *config = ref.device->config; config && (config->type != CONFIG_END); ++config) {
        const std::optional<Claim::Kind> kind = claimKind(config);
        if (!kind)
            continue;
        const int value = storedOption(host, section, config).toInt();
        if (!asksForNone(config, *kind, value))
            claims.append({ part, name, *kind, value });
    }
    return claims;
}

}
