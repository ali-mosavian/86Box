/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A machine's parts, named as the Library shows them, and the
 *          parts whose ROMs are missing, read from its configuration
 *          through the emulator's tables. VMManagerLibrary, VMManagerSetups
 *          and the checks use it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_hardware.hpp"

#include <QCoreApplication>

extern "C" {
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/machine.h>
#include <86box/sound.h>
#include <86box/thread.h> // required for network.h
#include <86box/timer.h>  // required for network.h
#include <86box/network.h>
#include <86box/video.h>
#include <cpu_table.h>
}

namespace MachineHardware {

namespace {

    using Display = VMManager::Display::Name;
    using MachineParts::Part;

    QString tr(const char *text) { return QCoreApplication::translate("MachineHardware", text); }

    QString setting(const Source &source, const QString &section, const QString &key)
    {
        return source.config.value(section).value(key);
    }

    /* The processor: its family and speed as the CPU table names them, with
       the maker and an added FPU as detail */
    Part processor(const Source &source)
    {
        const QString       section = QStringLiteral("Machine");
        const cpu_family_t *family  = cpu_get_family(setting(source, section, QStringLiteral("cpu_family")).toUtf8().constData());
        if (!family)
            return { tr("Processor"), {}, {} };

        QString     value  = QString::fromUtf8(family->name);
        QStringList detail = { QString::fromUtf8(family->manufacturer) };
        const uint  speed  = setting(source, section, QStringLiteral("cpu_speed")).toUInt();
        const auto  fpu    = setting(source, section, QStringLiteral("fpu_type")).toUtf8();
        for (const CPU *cpu = family->cpus; cpu->cpu_type != 0; cpu++) {
            if (cpu->rspeed != speed)
                continue;

            value = tr("%1 %2 MHz").arg(value, MachineParts::speed(QString::fromUtf8(cpu->name)));
            for (const FPU *unit = cpu->fpus; unit && unit->internal_name; unit++)
                if ((fpu == unit->internal_name) && (fpu != "none") && (fpu != "internal"))
                    detail.append(tr("%1 FPU").arg(QString::fromUtf8(unit->name)));
            break;
        }
        return { tr("Processor"), value, detail.join(QStringLiteral(", ")) };
    }

    /* A part from the items the description lists for it */
    Part described(const QString &name, const Source &source, std::initializer_list<Display> sources)
    {
        QStringList items;
        for (const Display from : sources)
            items += source.display.value(from).split(VMManagerSystem::listSeparator, Qt::SkipEmptyParts);
        return MachineParts::tagged(name, items);
    }

    /* Every kind of part in the order to show, with its key for code and
       the Hardware page's part a row of it opens with its list open */
    const struct {
        Kind        kind;
        const char *key;
        const char *part;
    } everyKind[] = {
        { Kind::Board,     "board",     "machine"    },
        { Kind::Processor, "processor", "cpu"        },
        { Kind::Memory,    "memory",    "memory"     },
        { Kind::Graphics,  "graphics",  "video.0"    },
        { Kind::Sound,     "sound",     "sound.0"    },
        { Kind::Network,   "network",   "net.0.card" },
        { Kind::Input,     "input",     "keyboard"   },
    };

    /* The parts shown only when the machine has one, after every kind, the
       description's lists they are read from, and the Hardware page's part
       or section a row of it opens at */
    const struct {
        const char *name;
        Display     from;
        const char *part;
    } shownIfAny[] = {
        { QT_TRANSLATE_NOOP("MachineHardware", "Controllers"),    Display::StorageController, "hdc.0"     },
        { QT_TRANSLATE_NOOP("MachineHardware", "SCSI"),           Display::SCSIController,    "scsi.0"    },
        { QT_TRANSLATE_NOOP("MachineHardware", "Tape"),           Display::Tape,              "storage"   },
        { QT_TRANSLATE_NOOP("MachineHardware", "MIDI out"),       Display::MidiOut,           "midi.out"  },
        { QT_TRANSLATE_NOOP("MachineHardware", "Tablet"),         Display::Tablet,            "mouse"     },
        { QT_TRANSLATE_NOOP("MachineHardware", "Joystick"),       Display::Joystick,          "joystick"  },
        { QT_TRANSLATE_NOOP("MachineHardware", "Serial ports"),   Display::Serial,            "ports"     },
        { QT_TRANSLATE_NOOP("MachineHardware", "Parallel ports"), Display::Parallel,          "ports"     },
        { QT_TRANSLATE_NOOP("MachineHardware", "ISA RTC"),        Display::IsaRtc,            "isartc"    },
        { QT_TRANSLATE_NOOP("MachineHardware", "RAM cards"),      Display::IsaMem,            "other"     },
        { QT_TRANSLATE_NOOP("MachineHardware", "ROM cards"),      Display::IsaRom,            "isarom.0"  },
    };

    /* The words the description says a part has no device in: its own, and
       those of the device names */
    QStringList noneWords()
    {
        return { QStringLiteral("None"), VMManagerSystem::tr("None"), QCoreApplication::translate("DeviceConfig", "None") };
    }

    /* The board's name in the machine table, or its internal name when the
       table has no such board */
    QString boardName(const Source &source)
    {
        const QByteArray internal = setting(source, QStringLiteral("Machine"), QStringLiteral("machine")).toUtf8();
        const int        number   = machine_get_machine_from_internal_name(internal.constData());
        return (number < 0) ? QString::fromUtf8(internal) : QString::fromUtf8(machines[number].name);
    }

    /* The keys of count numbered devices, the first being 1 */
    QStringList numbered(int count, QString (*key)(int number))
    {
        QStringList keys;
        for (int number = 1; number <= count; number++)
            keys.append(key(number));
        return keys;
    }

    QString videoKey(int number) { return (number == 1) ? QStringLiteral("gfxcard") : QStringLiteral("gfxcard_%1").arg(number); }
    QString soundKey(int number) { return (number == 1) ? QStringLiteral("sndcard") : QStringLiteral("sndcard%1").arg(number); }
    QString networkKey(int number) { return QStringLiteral("net_%1_card").arg(number, 2, 10, QLatin1Char('0')); }

    /* Whether the emulator finds the ROMs of a device it knows by an
       internal name, the checks it makes itself */
    bool boardFound(const QByteArray &name)
    {
        const int number = machine_get_machine_from_internal_name(name.constData());
        return (number >= 0) && machine_available(number);
    }

    bool videoFound(const QByteArray &name)
    {
        QByteArray internal = name;
        /* A name the card had before is still read as that card */
        if (const device_t *renamed = video_get_video_from_old_internal_name(internal.data()))
            return device_available(renamed) != 0;
        return video_card_available(video_get_video_from_internal_name(internal.data())) != 0;
    }

    bool soundFound(const QByteArray &name) { return sound_card_available(sound_card_get_from_internal_name(name.constData())) != 0; }

    bool networkFound(const QByteArray &name)
    {
        QByteArray internal = name;
        return network_card_available(network_card_get_from_internal_name(internal.data())) != 0;
    }

    /* Where the configuration names the board and the cards */
    QList<MachineParts::RomSlot> romSlots()
    {
        return {
            { tr("Board"), QStringLiteral("Machine"), { QStringLiteral("machine") }, boardFound },
            { tr("Graphics"), QStringLiteral("Video"), numbered(GFXCARD_MAX, videoKey), videoFound },
            { tr("Sound"), QStringLiteral("Sound"), numbered(SOUND_CARD_MAX, soundKey), soundFound },
            { tr("Network"), QStringLiteral("Network"), numbered(NET_CARD_MAX, networkKey), networkFound },
        };
    }
}

Source
Source::of(const VMManagerSystem *system)
{
    return { system->getConfigHash(), system->getDisplayTable() };
}

Source
Source::read(const QString &configFile)
{
    const auto config = VMManagerSystem::readConfig(configFile);
    return { config, VMManagerSystem::describe(config) };
}

Part
part(const Source &source, Kind kind)
{
    Part part;
    switch (kind) {
        case Kind::Board:
            part = MachineParts::tagged(tr("Board"), { boardName(source) });
            break;
        case Kind::Processor:
            part = processor(source);
            break;
        case Kind::Memory:
            part = described(tr("Memory"), source, { Display::Memory });
            break;
        case Kind::Graphics:
            part = described(tr("Graphics"), source, { Display::Video, Display::Voodoo });
            break;
        case Kind::Sound:
            part = described(tr("Sound"), source, { Display::Audio });
            break;
        case Kind::Network:
            part = described(tr("Network"), source, { Display::NIC });
            break;
        case Kind::Input:
            part = described(tr("Input"), source, { Display::Keyboard, Display::Mouse });
            break;
    }
    if (part.value.isEmpty())
        part.value = tr("Unknown");
    return part;
}

QStringList
missingRoms(const Source &source)
{
    return MachineParts::partsMissingRoms(source.config, romSlots());
}

QVariantList
hardware(const Source &source)
{
    const auto opening = [](const MachineParts::Part &shown, const char *at) {
        QVariantMap row = shown.toMap();
        row.insert(QStringLiteral("part"), QString::fromLatin1(at));
        return row;
    };
    QVariantList list;
    for (const auto &item : everyKind)
        list.append(opening(part(source, item.kind), item.part));
    for (const auto &item : shownIfAny) {
        const QStringList items = source.display.value(item.from).split(VMManagerSystem::listSeparator, Qt::SkipEmptyParts);
        if (const auto shown = MachineParts::taggedIfAny(tr(item.name), items, noneWords()))
            list.append(opening(*shown, item.part));
    }
    return list;
}

QVariantMap
parts(const Source &source)
{
    QVariantMap map;
    for (const auto &item : everyKind)
        map.insert(QString::fromLatin1(item.key), part(source, item.kind).value);
    return map;
}

qint64
memoryBytes(const Source &source)
{
    /* The configuration counts memory in KB */
    return setting(source, QStringLiteral("Machine"), QStringLiteral("mem_size")).toLongLong() * 1024;
}

QString
summary(const Source &source, std::initializer_list<Kind> kinds)
{
    QStringList values;
    for (const Kind kind : kinds)
        values.append(part(source, kind).value);
    return values.join(QStringLiteral(" · "));
}

}
