/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Reads a machine's drives and the images in them from its
 *          configuration. The Library's drive list and disk sizes, the
 *          store's blank disks and the image checks build on it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_drives.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <numeric>

namespace MachineDrives {

namespace {

    /* How a configuration says a drive is there */
    enum class Presence {
        /* Its "parameters" end with the bus it is on, "none" for no drive */
        Bus,
        /* Its "type" is not "none"; with no type it has the default */
        Type,
    };

    /* A kind of drive and where the configuration keeps it. A new kind of
       drive is one more line here. */
    struct Family {
        const char *section;
        const char *prefix;
        const char *kind;
        const char *name;
        Presence    presence;
        const char *imageKey;
        /* Drives there are when the configuration names none */
        int defaults;
        /* The kind's id in a running machine's strip; none for a disk */
        const char *stripId;
    };

    const Family families[] = {
        { "Hard disks",               "hdd",   "hdd",       QT_TRANSLATE_NOOP("MachineDrives", "Hard disk"),       Presence::Bus,  "fn",         0, ""       },
        { "Floppy and CD-ROM drives", "cdrom", "cd",        QT_TRANSLATE_NOOP("MachineDrives", "CD-ROM"),          Presence::Bus,  "image_path", 0, "cd"     },
        { "Floppy and CD-ROM drives", "fdd",   "floppy",    QT_TRANSLATE_NOOP("MachineDrives", "Floppy"),          Presence::Type, "fn",         2, "floppy" },
        { "Other removable devices",  "rdisk", "removable", QT_TRANSLATE_NOOP("MachineDrives", "Removable disk"),  Presence::Bus,  "image_path", 0, "rdisk"  },
        { "Other removable devices",  "mo",    "removable", QT_TRANSLATE_NOOP("MachineDrives", "Magneto-optical"), Presence::Bus,  "image_path", 0, "mo"     },
    };

    QStringList
    fields(const QString &value)
    {
        QStringList list = value.split(',');
        for (auto &field : list)
            field = field.trimmed();
        return list;
    }

    /* The drive numbers a section names for a family, in order */
    QList<int>
    numbers(const QHash<QString, QString> &section, const Family &family)
    {
        const QRegularExpression key(QStringLiteral("^%1_(\\d+)_").arg(QLatin1String(family.prefix)));

        QMap<int, bool> found;
        for (auto it = section.constBegin(); it != section.constEnd(); ++it) {
            const auto match = key.match(it.key());
            if (match.hasMatch())
                found.insert(match.captured(1).toInt(), true);
        }
        for (int number = 1; number <= family.defaults; number++)
            found.insert(number, true);

        return found.keys();
    }

    bool
    present(const QHash<QString, QString> &section, const Family &family, const QString &stem)
    {
        if (family.presence == Presence::Type)
            return section.value(stem + QStringLiteral("type")) != QLatin1String("none");

        const QStringList parameters = fields(section.value(stem + QStringLiteral("parameters")));
        return !parameters.last().isEmpty() && (parameters.last() != QLatin1String("none"));
    }

    /* A hard disk's "parameters" start with its sectors per track, heads
       and cylinders */
    Drive::Geometry
    geometry(const QHash<QString, QString> &section, const Family &family, const QString &stem)
    {
        if (qstrcmp(family.prefix, "hdd") != 0)
            return {};

        const QStringList parameters = fields(section.value(stem + QStringLiteral("parameters")));
        if (parameters.size() < 3)
            return {};

        return { parameters.at(0).toInt(), parameters.at(1).toInt(), parameters.at(2).toInt() };
    }

}

QList<Drive>
read(const Config &config, const QDir &machineDir)
{
    QList<Drive> drives;

    for (const Family &family : families) {
        const auto section = config.value(QLatin1String(family.section));
        int        count   = 0;

        for (int number : numbers(section, family)) {
            const QString stem = QStringLiteral("%1_%2_").arg(QLatin1String(family.prefix)).arg(number, 2, 10, QLatin1Char('0'));
            if (!present(section, family, stem))
                continue;

            Drive drive;
            drive.kind     = QLatin1String(family.kind);
            drive.name     = QCoreApplication::translate("MachineDrives", family.name);
            drive.image    = section.value(stem + QLatin1String(family.imageKey));
            drive.geometry = geometry(section, family, stem);
            drive.section  = QLatin1String(family.section);
            drive.imageKey = stem + QLatin1String(family.imageKey);
            /* The emulator numbers its drives from 0, the configuration from 1 */
            if (*family.stripId)
                drive.id = QStringLiteral("%1:%2").arg(QLatin1String(family.stripId)).arg(number - 1);
            drive.capacity = qint64(drive.geometry.sectors) * drive.geometry.heads * drive.geometry.cylinders * 512;
            if (!drive.image.isEmpty())
                drive.path = QFileInfo(machineDir, drive.image).absoluteFilePath();
            if (++count > 1)
                drive.name = QCoreApplication::translate("MachineDrives", "%1 %2").arg(drive.name).arg(count);

            drives.append(drive);
        }
    }

    return drives;
}

QList<Drive>
missingImages(const QList<Drive> &drives)
{
    QList<Drive> missing;
    for (const Drive &drive : drives)
        if (!drive.path.isEmpty() && !QFileInfo::exists(drive.path))
            missing.append(drive);
    return missing;
}

qint64
hardDiskBytes(const QList<Drive> &drives)
{
    return std::accumulate(drives.cbegin(), drives.cend(), qint64(0), [](qint64 sum, const Drive &drive) {
        return (drive.kind == QStringLiteral("hdd")) ? sum + drive.capacity : sum;
    });
}

Config
parse(const QString &text)
{
    Config  config;
    QString section;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char(';')) || line.startsWith(QLatin1Char('#')))
            continue;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            section = line.mid(1, line.size() - 2);
            config[section];
            continue;
        }
        const int equals = line.indexOf(QLatin1Char('='));
        if (equals > 0)
            config[section].insert(line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
    }
    return config;
}

bool
isHardDiskImage(const QString &path)
{
    static const QStringList disks { "vhd", "hdi", "hdx", "nhd", "hdd" };
    static const QStringList raw { "img", "ima", "raw" };
    /* The largest floppy image the emulator reads: 2.88 MB, as an 86F a
       little more */
    constexpr qint64 largestFloppy = 4 * 1024 * 1024;

    const QFileInfo file(path);
    const QString   suffix = file.suffix().toLower();
    return disks.contains(suffix) || (raw.contains(suffix) && (file.size() > largestFloppy));
}

QString
withImage(const QString &text, const QString &image, const QString &named)
{
    /* The images a CD-ROM drive reads; the others are floppy images */
    static const QStringList discs { "iso", "cue", "bin", "toc", "ccd", "mds", "mdx", "b5t", "b6t", "nrg", "chd", "aaruf", "aaruformat" };
    const QString kind = discs.contains(QFileInfo(image).suffix().toLower()) ? QStringLiteral("cd") : QStringLiteral("floppy");

    const QList<Drive> drives = read(parse(text), QDir());
    const auto         drive  = std::find_if(drives.cbegin(), drives.cend(), [&kind, &named](const Drive &drive) {
        return named.isEmpty() ? (drive.kind == kind) : (drive.id == named);
    });
    if (drive == drives.cend())
        return {};

    /* Its line goes first in its section, in place of one there was */
    QStringList   lines  = text.split(QLatin1Char('\n'));
    const QString header = QStringLiteral("[%1]").arg(drive->section);
    const QString line   = QStringLiteral("%1 = %2").arg(drive->imageKey, image);
    lines.removeIf([&drive](const QString &other) { return other.section(QLatin1Char('='), 0, 0).trimmed() == drive->imageKey; });
    const qsizetype at = lines.indexOf(header);
    if (at < 0)
        lines << header << line;
    else
        lines.insert(at + 1, line);
    return lines.join(QLatin1Char('\n'));
}
}
