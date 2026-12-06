/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The parts of a machine's configuration, as the Qt Quick UI
 *          names them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_hardware.hpp"

#include <QCoreApplication>

extern "C" {
#include <86box/86box.h>
#include <86box/machine.h>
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
            items += source.display.value(from).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        return MachineParts::tagged(name, items);
    }

    const Kind everyKind[] = { Kind::Board, Kind::Processor, Kind::Memory, Kind::Graphics, Kind::Sound, Kind::Network, Kind::Input };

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

Board
board(const Source &source)
{
    const QByteArray internal = setting(source, QStringLiteral("Machine"), QStringLiteral("machine")).toUtf8();
    const int        number   = machine_get_machine_from_internal_name(internal.constData());
    if (number < 0)
        return { QString::fromUtf8(internal), false };

    return { QString::fromUtf8(machines[number].name), machine_available(number) != 0 };
}

Part
part(const Source &source, Kind kind)
{
    Part part;
    switch (kind) {
        case Kind::Board:
            part = MachineParts::tagged(tr("Board"), { board(source).name });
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

QVariantList
hardware(const Source &source)
{
    QVariantList list;
    for (const Kind kind : everyKind)
        list.append(part(source, kind).toMap());
    return list;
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
