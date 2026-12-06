/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The VM manager's machines as the Library window shows
 *          them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_library.hpp"

#include "qt_quick_format.hpp"
#include "qt_vmmanager_addmachine.hpp"
#include "qt_vmmanager_config.hpp"
#include "qt_vmmanager_drives.hpp"
#include "qt_vmmanager_model.hpp"
#include "qt_vmmanager_parts.hpp"
#include "qt_vmmanager_store.hpp"
#include "qt_vmmanager_system.hpp"

#include <QDesktopServices>
#include <QFileDialog>
#include <QUrl>

extern "C" {
#include <86box/86box.h>
#include <86box/machine.h>
#include <cpu_table.h>
}

namespace {

using Display = VMManager::Display::Name;
using MachineParts::Part;

/* How the Library names a machine */
QString
idOf(const VMManagerSystem *system)
{
    return system->config_file.absoluteFilePath();
}

/* The manager's setting that keeps the machine picked last, by folder name */
const QString lastSelectionKey = QStringLiteral("last_selection");

/* The board's name, and whether its ROM is there */
struct Board {
    QString name;
    bool    available = false;
};

Board
board(const VMManagerSystem *system)
{
    const QByteArray internal = system->getCategory(QStringLiteral("Machine")).value(QStringLiteral("machine")).toUtf8();
    const int        number   = machine_get_machine_from_internal_name(internal.constData());
    if (number < 0)
        return { QString::fromUtf8(internal), false };

    return { QString::fromUtf8(machines[number].name), machine_available(number) != 0 };
}

/* The processor: its family and speed as the CPU table names them, with the
   maker and an added FPU as detail */
Part
processor(const VMManagerSystem *system)
{
    const auto          machine = system->getCategory(QStringLiteral("Machine"));
    const cpu_family_t *family  = cpu_get_family(machine.value(QStringLiteral("cpu_family")).toUtf8().constData());
    if (!family)
        return { VMManagerLibrary::tr("Processor"), {}, {} };

    QString     value  = QString::fromUtf8(family->name);
    QStringList detail = { QString::fromUtf8(family->manufacturer) };
    const uint  speed  = machine.value(QStringLiteral("cpu_speed")).toUInt();
    const auto  fpu    = machine.value(QStringLiteral("fpu_type")).toUtf8();
    for (const CPU *cpu = family->cpus; cpu->cpu_type != 0; cpu++) {
        if (cpu->rspeed != speed)
            continue;

        value = VMManagerLibrary::tr("%1 %2 MHz").arg(value, MachineParts::speed(QString::fromUtf8(cpu->name)));
        for (const FPU *unit = cpu->fpus; unit && unit->internal_name; unit++)
            if ((fpu == unit->internal_name) && (fpu != "none") && (fpu != "internal"))
                detail.append(VMManagerLibrary::tr("%1 FPU").arg(QString::fromUtf8(unit->name)));
        break;
    }
    return { VMManagerLibrary::tr("Processor"), value, detail.join(QStringLiteral(", ")) };
}

/* A part from the items the machine's description lists for it */
Part
described(const QString &name, VMManagerSystem *system, std::initializer_list<Display> sources)
{
    QStringList items;
    for (const Display source : sources)
        items += system->getDisplayValue(source).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    return MachineParts::tagged(name, items);
}

/* The parts the Library shows, in their order */
enum class Kind { Board,
                  Processor,
                  Memory,
                  Graphics,
                  Sound,
                  Network,
                  Input };

const Kind everyKind[] = { Kind::Board, Kind::Processor, Kind::Memory, Kind::Graphics, Kind::Sound, Kind::Network, Kind::Input };

Part
part(VMManagerSystem *system, Kind kind)
{
    Part part;
    switch (kind) {
        case Kind::Board:
            part = MachineParts::tagged(VMManagerLibrary::tr("Board"), { board(system).name });
            break;
        case Kind::Processor:
            part = processor(system);
            break;
        case Kind::Memory:
            part = described(VMManagerLibrary::tr("Memory"), system, { Display::Memory });
            break;
        case Kind::Graphics:
            part = described(VMManagerLibrary::tr("Graphics"), system, { Display::Video, Display::Voodoo });
            break;
        case Kind::Sound:
            part = described(VMManagerLibrary::tr("Sound"), system, { Display::Audio });
            break;
        case Kind::Network:
            part = described(VMManagerLibrary::tr("Network"), system, { Display::NIC });
            break;
        case Kind::Input:
            part = described(VMManagerLibrary::tr("Input"), system, { Display::Keyboard, Display::Mouse });
            break;
    }
    if (part.value.isEmpty())
        part.value = VMManagerLibrary::tr("Unknown");
    return part;
}

QVariantList
hardware(VMManagerSystem *system)
{
    QVariantList list;
    for (const Kind kind : everyKind)
        list.append(part(system, kind).toMap());
    return list;
}

/* The processor, memory and graphics, for a list row */
QString
spec(VMManagerSystem *system)
{
    QStringList values;
    for (const Kind kind : { Kind::Processor, Kind::Memory, Kind::Graphics })
        values.append(part(system, kind).value);
    return values.join(QStringLiteral(" · "));
}

QList<MachineDrives::Drive>
drivesOf(const VMManagerSystem *system)
{
    return MachineDrives::read(system->getConfigHash(), QDir(system->config_dir));
}

/* How full an image is and how much its drive holds, as far as known */
QString
fill(const MachineDrives::Drive &drive)
{
    const QFileInfo image(drive.path);
    if (!drive.path.isEmpty() && !image.exists())
        return VMManagerLibrary::tr("missing");
    if (drive.capacity <= 0)
        return {};
    if (image.exists() && (image.size() < drive.capacity))
        return VMManagerLibrary::tr("%1 of %2").arg(Format::bytes(image.size()), Format::bytes(drive.capacity));
    return Format::bytes(drive.capacity);
}

QVariantList
drives(const VMManagerSystem *system)
{
    QVariantList list;
    for (const auto &drive : drivesOf(system))
        list.append(QVariantMap {
            { QStringLiteral("kind"),   drive.kind                                                            },
            { QStringLiteral("name"),   drive.name                                                            },
            { QStringLiteral("image"),  drive.image.isEmpty() ? QString() : QFileInfo(drive.image).fileName() },
            { QStringLiteral("detail"), fill(drive)                                                           },
        });
    return list;
}

/* A check: what it found, and when it failed, the problem in a word and in
   a sentence */
QVariantMap
check(bool ok, const QString &text, const QString &problem, const QString &notice)
{
    return {
        { QStringLiteral("ok"),      ok                       },
        { QStringLiteral("text"),    text                     },
        { QStringLiteral("problem"), ok ? QString() : problem },
        { QStringLiteral("notice"),  ok ? QString() : notice  },
    };
}

/* What must be in place for the machine to start */
QVariantList
checks(const VMManagerSystem *system)
{
    QVariantList list;

    const bool romThere = board(system).available;
    list.append(check(romThere, romThere ? VMManagerLibrary::tr("Board ROM present") : VMManagerLibrary::tr("Board ROM missing"),
                      VMManagerLibrary::tr("ROM missing"), VMManagerLibrary::tr("%1 is missing a ROM").arg(system->displayName)));

    const auto drives  = drivesOf(system);
    const auto missing = MachineDrives::missingImages(drives);
    const bool any     = std::any_of(drives.cbegin(), drives.cend(), [](const auto &drive) { return !drive.path.isEmpty(); });
    if (any) {
        const int count = int(missing.size());
        list.append(check(count == 0,
                          (count == 0) ? VMManagerLibrary::tr("Disk and CD images found") : VMManagerLibrary::tr("%n image(s) missing", nullptr, count),
                          VMManagerLibrary::tr("Image missing"),
                          VMManagerLibrary::tr("%1 is missing %n disk image(s)", nullptr, count).arg(system->displayName)));
    }

    return list;
}

/* What the first failed check says under a key, or nothing */
QString
firstFailure(const VMManagerSystem *system, const QString &key)
{
    for (const auto &item : checks(system)) {
        const QString said = item.toMap().value(key).toString();
        if (!said.isEmpty())
            return said;
    }
    return {};
}

QFileInfo
newestScreenshot(VMManagerSystem *system)
{
    QFileInfo newest;
    for (const auto &file : system->getScreenshots())
        if (!newest.exists() || (file.lastModified() > newest.lastModified()))
            newest = file;
    return newest;
}

Library::MachineState
status(const VMManagerSystem *system)
{
    switch (system->getProcessStatus()) {
        case VMManagerSystem::ProcessStatus::Running:
        case VMManagerSystem::ProcessStatus::RunningWaiting:
            return Library::Running;
        case VMManagerSystem::ProcessStatus::Paused:
        case VMManagerSystem::ProcessStatus::PausedWaiting:
            return Library::Paused;
        default:
            return Library::Off;
    }
}

}

VMManagerRows::VMManagerRows(VMManagerModel *manager, QObject *parent)
    : QIdentityProxyModel(parent)
    , manager(manager)
{
    setSourceModel(manager);
}

QHash<int, QByteArray>
VMManagerRows::roleNames() const
{
    return Library::roleNames();
}

QVariant
VMManagerRows::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};

    VMManagerSystem *system = manager->getConfigObjectForIndex(mapToSource(index));

    switch (role) {
        case Library::Id:
            return idOf(system);
        case Library::Name:
            return system->displayName;
        case Library::Status:
            return int(status(system));
        case Library::LastUsed:
            return system->timestamp();
        case Library::Spec:
            return spec(system);
        case Library::Problem:
            return firstFailure(system, QStringLiteral("problem"));
        case Library::Notice:
            return firstFailure(system, QStringLiteral("notice"));
        case Library::Screenshot:
            return QUrl::fromLocalFile(newestScreenshot(system).absoluteFilePath());
        case Library::ScreenshotTime:
            return newestScreenshot(system).lastModified();
        case Library::Screenshots:
            return int(system->getScreenshots().size());
        case Library::Notes:
            return system->notes;
        case Library::Hardware:
            return hardware(system);
        case Library::Drives:
            return drives(system);
        case Library::Checks:
            return checks(system);
        default:
            return QIdentityProxyModel::data(index, role);
    }
}

VMManagerLibrary::VMManagerLibrary(VMManagerStore *store, QObject *parent)
    : Library(parent)
    , store(store)
    , rows(new VMManagerRows(store->model(), this))
{
    connect(store, &VMManagerStore::scanningChanged, this, &Library::searchingChanged);
}

bool
VMManagerLibrary::searching() const
{
    return store->scanning();
}

bool
VMManagerLibrary::removesToTrash() const
{
    return vmm_delete_to_trash != 0;
}

QString
VMManagerLibrary::lastSelectedId() const
{
    const QString name = VMManagerConfig(VMManagerConfig::ConfigType::General).getStringValue(lastSelectionKey);
    if (name.isEmpty())
        return {};

    const auto found = rows->match(rows->index(0, 0), VMManagerModel::Roles::ConfigName, name, 1, Qt::MatchExactly | Qt::MatchCaseSensitive);
    return found.isEmpty() ? QString() : found.first().data(Library::Id).toString();
}

void
VMManagerLibrary::setLastSelectedId(const QString &id)
{
    const VMManagerSystem *system = store->find(id);
    if (!system || (id == lastSelectedId()))
        return;

    VMManagerConfig(VMManagerConfig::ConfigType::General).setStringValue(lastSelectionKey, system->config_name);
    emit lastSelectedIdChanged();
}

VMManagerSystem *
VMManagerLibrary::machine(const QString &id)
{
    VMManagerSystem *system = store->find(id);
    if (!system)
        emit failed(tr("That machine is no longer in the library."));
    return system;
}

void
VMManagerLibrary::finished(VMManagerSystem *system, const QString &error)
{
    if (system)
        emit added(idOf(system));
    else if (!error.isEmpty())
        emit failed(error);
}

void
VMManagerLibrary::start(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->startButtonPressed();
}

void
VMManagerLibrary::editHardware(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->launchSettings();
}

void
VMManagerLibrary::duplicate(const QString &id)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;

    const QString folder = store->freeFolderName(tr("%1 copy").arg(QDir(system->config_dir).dirName()));
    store->duplicate(system, folder, tr("%1 copy").arg(system->displayName), this,
                     [this](VMManagerSystem *copy, const QString &error) { finished(copy, error); });
}

void
VMManagerLibrary::remove(const QString &id)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;

    QString error;
    if (!store->remove(system, &error))
        emit failed(error);
}

void
VMManagerLibrary::openFolder(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        QDesktopServices::openUrl(QUrl::fromLocalFile(system->config_dir));
}

void
VMManagerLibrary::openScreenshots(const QString &id)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;

    const QDir folder(QDir(system->config_dir).filePath(QStringLiteral("screenshots")));
    QDir().mkpath(folder.path());
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder.path()));
}

void
VMManagerLibrary::newMachine()
{
    /* Until the new machine sheet: the manager's wizard, then the machine's
       settings */
    VMManagerAddMachine wizard;
    if (wizard.exec() != QDialog::Accepted)
        return;

#ifdef CUSTOM_SYSTEM_LOCATION
    const QString dir = wizard.field(QStringLiteral("systemLocation")).toString();
#else
    const QString dir = QDir(QString::fromUtf8(vmm_path)).path();
#endif
    store->create(dir, wizard.field(QStringLiteral("systemName")).toString(), wizard.field(QStringLiteral("displayName")).toString(),
                  wizard.field(QStringLiteral("existingConfiguration")).toString(), this,
                  [this](VMManagerSystem *system, const QString &error) { finished(system, error); });
}

void
VMManagerLibrary::importMachines()
{
    const QString folder = QFileDialog::getExistingDirectory(nullptr, tr("Bring in machines from a folder"));
    if (folder.isEmpty())
        return;

    const auto found = store->addFrom(folder);
    if (found.isEmpty())
        emit failed(tr("There are no machines in %1.").arg(QDir::toNativeSeparators(folder)));
    else
        emit added(idOf(found.first()));
}
