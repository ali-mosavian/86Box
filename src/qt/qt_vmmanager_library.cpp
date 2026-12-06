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
#include "qt_vmmanager_store.hpp"
#include "qt_vmmanager_system.hpp"

#include <QDesktopServices>
#include <QFileDialog>
#include <QUrl>

extern "C" {
#include <86box/86box.h>
#include <86box/machine.h>
}

namespace {

using Display = VMManager::Display::Name;

/* How the Library names a machine */
QString
idOf(const VMManagerSystem *system)
{
    return system->config_file.absoluteFilePath();
}

/* The manager's setting that keeps the machine picked last, by folder name */
const QString lastSelectionKey = QStringLiteral("last_selection");

/* What the description says for a part, several parts joined by commas */
QString
describe(VMManagerSystem *system, Display part)
{
    return system->getDisplayValue(part).split(QLatin1Char(';'), Qt::SkipEmptyParts).join(QStringLiteral(", "));
}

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

/* The processor, memory and first graphics card, for a list row */
QString
spec(VMManagerSystem *system)
{
    QStringList parts;
    for (const Display part : { Display::CPU, Display::Memory, Display::Video }) {
        const QString value = system->getDisplayValue(part).section(QLatin1Char(';'), 0, 0);
        if (!value.isEmpty())
            parts.append(value);
    }
    return parts.join(QStringLiteral(" · "));
}

QVariantMap
part(const QString &name, const QString &value)
{
    return {
        { QStringLiteral("name"),  name                                                      },
        { QStringLiteral("value"), value.isEmpty() ? VMManagerLibrary::tr("Unknown") : value }
    };
}

QVariantList
hardware(VMManagerSystem *system)
{
    QString graphics = describe(system, Display::Video);
    if (const QString voodoo = system->getDisplayValue(Display::Voodoo); !voodoo.isEmpty())
        graphics += QStringLiteral(", ") + voodoo;

    QStringList input;
    for (const Display device : { Display::Keyboard, Display::Mouse }) {
        const QString value = describe(system, device);
        if (!value.isEmpty())
            input.append(value);
    }

    return {
        part(VMManagerLibrary::tr("Board"), board(system).name),
        part(VMManagerLibrary::tr("Processor"), describe(system, Display::CPU)),
        part(VMManagerLibrary::tr("Memory"), describe(system, Display::Memory)),
        part(VMManagerLibrary::tr("Graphics"), graphics),
        part(VMManagerLibrary::tr("Sound"), describe(system, Display::Audio)),
        part(VMManagerLibrary::tr("Network"), describe(system, Display::NIC)),
        part(VMManagerLibrary::tr("Input"), input.join(QStringLiteral(", "))),
    };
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

QVariantMap
check(bool ok, const QString &text, const QString &problem)
{
    return {
        { QStringLiteral("ok"),      ok                       },
        { QStringLiteral("text"),    text                     },
        { QStringLiteral("problem"), ok ? QString() : problem }
    };
}

/* What must be in place for the machine to start */
QVariantList
checks(const VMManagerSystem *system)
{
    QVariantList list;

    const bool romThere = board(system).available;
    list.append(check(romThere, romThere ? VMManagerLibrary::tr("Board ROM present") : VMManagerLibrary::tr("Board ROM missing"),
                      VMManagerLibrary::tr("ROM missing")));

    const auto drives  = drivesOf(system);
    const auto missing = MachineDrives::missingImages(drives);
    const bool any     = std::any_of(drives.cbegin(), drives.cend(), [](const auto &drive) { return !drive.path.isEmpty(); });
    if (any)
        list.append(check(missing.isEmpty(),
                          missing.isEmpty() ? VMManagerLibrary::tr("Disk and CD images found")
                                            : VMManagerLibrary::tr("%n image(s) missing", nullptr, int(missing.size())),
                          VMManagerLibrary::tr("Image missing")));

    return list;
}

QString
problem(const VMManagerSystem *system)
{
    for (const auto &item : checks(system)) {
        const QString word = item.toMap().value(QStringLiteral("problem")).toString();
        if (!word.isEmpty())
            return word;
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
            return problem(system);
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
