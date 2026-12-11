/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ready-made setups a new machine can start from, a
 *          configuration and a picture each in setups/. VMManagerSetups
 *          lists them for the Library's first run and new machine dialog.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_setups.hpp"

#include "qt_quick_library.hpp"
#include "qt_vmmanager_checks.hpp"

#include <QCoreApplication>
#include <QFile>

using Kind = MachineHardware::Kind;

const QList<Setup> &
Setup::all()
{
    static const QList<Setup> setups = {
        { "ibmpc",  QT_TRANSLATE_NOOP("Setup", "The original IBM PC"), QT_TRANSLATE_NOOP("Setup", "It starts in BASIC. For DOS you need your own floppy disk images."), 1981, { Kind::Processor, Kind::Memory, Kind::Graphics }, false },
        { "vga386", QT_TRANSLATE_NOOP("Setup", "386 with VGA"),        QT_TRANSLATE_NOOP("Setup", "You need your own DOS floppy disk images to install it."),           1990, { Kind::Processor, Kind::Memory, Kind::Graphics }, false },
        { "dos486", QT_TRANSLATE_NOOP("Setup", "DOS gaming 486"),      QT_TRANSLATE_NOOP("Setup", "You need your own DOS floppy or CD images to install it."),          1994, { Kind::Processor, Kind::Memory, Kind::Sound },    false },
        { "win95",  QT_TRANSLATE_NOOP("Setup", "Windows 95 Pentium"),  QT_TRANSLATE_NOOP("Setup", "You need your own Windows 95 CD or disc image to install it."),      1997, { Kind::Processor, Kind::Memory, Kind::Graphics }, false },
        { "win98",  QT_TRANSLATE_NOOP("Setup", "Windows 98 with 3D"),  QT_TRANSLATE_NOOP("Setup", "You need your own Windows 98 CD or disc image to install it."),      1999, { Kind::Processor, Kind::Memory, Kind::Graphics }, true  },
        { "winxp",  QT_TRANSLATE_NOOP("Setup", "Windows XP"),          QT_TRANSLATE_NOOP("Setup", "You need your own Windows XP CD or disc image to install it."),      2001, { Kind::Processor, Kind::Memory, Kind::Graphics }, false },
    };
    return setups;
}

const Setup *
Setup::find(const QString &id)
{
    for (const Setup &setup : all())
        if (id == QLatin1String(setup.id))
            return &setup;
    return nullptr;
}

QString
Setup::configFile() const
{
    return QStringLiteral(":/setups/%1.cfg").arg(QLatin1String(id));
}

QUrl
Setup::picture() const
{
    return QUrl(QStringLiteral("qrc:/setups/%1.svg").arg(QLatin1String(id)));
}

QString
Setup::translatedName() const
{
    return QCoreApplication::translate("Setup", name);
}

QString
Setup::translatedNote() const
{
    return QCoreApplication::translate("Setup", note);
}

QString
Setup::config() const
{
    QFile file(configFile());
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

VMManagerSetups::VMManagerSetups(QObject *parent)
    : QAbstractListModel(parent)
{
    for (const Setup &setup : Setup::all())
        sources.append(MachineHardware::Source::read(setup.configFile()));
}

int
VMManagerSetups::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(Setup::all().size());
}

QVariant
VMManagerSetups::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || (index.row() >= rowCount()))
        return {};

    const Setup &setup  = Setup::all().at(index.row());
    const auto  &source = sources.at(index.row());
    switch (role) {
        case SetupRoles::Id:
            return QString::fromLatin1(setup.id);
        case SetupRoles::Name:
            return setup.translatedName();
        case SetupRoles::Year:
            return setup.year;
        case SetupRoles::Spec:
            return MachineHardware::summary(source, { setup.highlights[0], setup.highlights[1], setup.highlights[2] });
        case SetupRoles::Picture:
            return setup.picture();
        case SetupRoles::Note:
            return setup.translatedNote();
        case SetupRoles::Suggested:
            return setup.suggested;
        case SetupRoles::Hardware:
            return MachineHardware::hardware(source);
        /* Its disks are made with the machine, so only the ROMs can be missing */
        case SetupRoles::Checks:
            return QVariantList { MachineChecks::roms(source, setup.translatedName()) };
    }
    return {};
}

void
VMManagerSetups::refresh()
{
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, 0));
}

QHash<int, QByteArray>
VMManagerSetups::roleNames() const
{
    return Library::setupRoleNames();
}
