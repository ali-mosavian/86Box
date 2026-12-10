/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          VMManagerLibrary, the app's Library: the VM manager's machines
 *          and setups as models, and what QML asks done with them, carried
 *          out through VMManagerStore. qt_quick.cpp gives it to the Library
 *          window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_library.hpp"

#include "qt_hardware_place.hpp"
#include "qt_quick_format.hpp"
#include "qt_vmmanager_checks.hpp"
#include "qt_vmmanager_config.hpp"
#include "qt_vmmanager_drives.hpp"
#include "qt_vmmanager_hardware.hpp"
#include "qt_vmmanager_keptwindow.hpp"
#include "qt_vmmanager_librarystate.hpp"
#include "qt_machinepicture.hpp"
#include "qt_vmmanager_model.hpp"
#include "qt_vmmanager_setups.hpp"
#include "qt_vmmanager_store.hpp"
#include "qt_vmmanager_system.hpp"

#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QImage>
#include <QTemporaryFile>
#include <QUrl>

extern "C" {
#include <86box/86box.h>
}

namespace {

using MachineHardware::Source;

/* How the Library names a machine */
QString
idOf(const VMManagerSystem *system)
{
    return system->config_file.absoluteFilePath();
}

/* The manager's setting that keeps the machine picked last, by folder name */
const QString lastSelectionKey = QStringLiteral("last_selection");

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
            { QStringLiteral("id"),     drive.id                                                              },
        });
    return list;
}

/* What must be in place for the machine to start */
QVariantList
checks(const VMManagerSystem *system)
{
    return QVariantList { MachineChecks::roms(Source::of(system), system->displayName) } + MachineChecks::images(drivesOf(system), system->displayName);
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

/* The machine's screenshots, oldest first */
QFileInfoList
screenshotsOf(VMManagerSystem *system)
{
    QFileInfoList files = system->getScreenshots();
    std::stable_sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
    return files;
}

QVariantList
screenshotFiles(VMManagerSystem *system)
{
    QVariantList files;
    for (const auto &file : screenshotsOf(system))
        files << QVariantMap {
            { QStringLiteral("file"), QUrl::fromLocalFile(file.absoluteFilePath()) },
            { QStringLiteral("time"), file.lastModified()                          },
        };
    return files;
}

/* The picture the Library shows: the machine's own, or its newest
   screenshot while it has none */
struct Picture {
    QString   kind;
    QUrl      file;
    QDateTime time;
};

Picture
pictureOf(VMManagerSystem *system)
{
    const MachinePicture::Shown shown = MachinePicture::shown(system->config_dir);
    if (shown.kind != MachinePicture::None) {
        /* Named by its time too, so a picture written over is read again */
        QUrl file = QUrl::fromLocalFile(shown.file);
        file.setQuery(QStringLiteral("t=%1").arg(shown.time.toMSecsSinceEpoch()));
        return { shown.kind == MachinePicture::Chosen ? QStringLiteral("chosen") : QStringLiteral("taken"), file, shown.time };
    }
    const QFileInfoList shots = screenshotsOf(system);
    if (shots.isEmpty())
        return {};
    return { QStringLiteral("screenshot"), QUrl::fromLocalFile(shots.last().absoluteFilePath()), shots.last().lastModified() };
}

Library::MachineState
status(const VMManagerSystem *system)
{
    return libraryState(system->runState());
}

}

VMManagerRows::VMManagerRows(VMManagerModel *manager, QObject *parent)
    : QIdentityProxyModel(parent)
    , manager(manager)
{
    setSourceModel(manager);

    /* A running machine writes its picture and screenshots */
    for (const auto rowsChanged : { &QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved })
        connect(this, rowsChanged, this, &VMManagerRows::watchFolders);
    connect(this, &QAbstractItemModel::modelReset, this, &VMManagerRows::watchFolders);
    connect(&pictures, &PictureWatch::changed, this, &VMManagerRows::picturesChanged);
    connect(&settings, &SettingsWatch::changed, this, &VMManagerRows::settingsChanged);
    watchFolders();
}

void
VMManagerRows::watchFolders()
{
    QStringList folders;
    QStringList files;
    for (int row = 0; row < rowCount(); row++) {
        const VMManagerSystem *system = manager->getConfigObjectForIndex(mapToSource(index(row, 0)));
        folders << system->config_dir;
        files << system->config_file.absoluteFilePath();
    }
    pictures.watch(folders);
    settings.watch(files);
}

void
VMManagerRows::picturesChanged(const QString &folder)
{
    for (int row = 0; row < rowCount(); row++) {
        const VMManagerSystem *system = manager->getConfigObjectForIndex(mapToSource(index(row, 0)));
        if (QDir(system->config_dir).absolutePath() == folder)
            changed(system, { Library::Picture, Library::PictureTime, Library::PictureKind, Library::Screenshots, Library::ScreenshotFiles });
    }
}

void
VMManagerRows::settingsChanged(const QString &file)
{
    for (int row = 0; row < rowCount(); row++) {
        VMManagerSystem *system = manager->getConfigObjectForIndex(mapToSource(index(row, 0)));
        if (system->config_file.absoluteFilePath() == file)
            system->configurationChangeReceived();
    }
}

void
VMManagerRows::changed(const VMManagerSystem *system, const QList<int> &roles)
{
    for (int row = 0; row < rowCount(); row++)
        if (manager->getConfigObjectForIndex(mapToSource(index(row, 0))) == system)
            emit dataChanged(index(row, 0), index(row, 0), roles);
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
            return MachineHardware::summary(Source::of(system));
        case Library::Problem:
            return firstFailure(system, QStringLiteral("problem"));
        case Library::Notice:
            return firstFailure(system, QStringLiteral("notice"));
        case Library::Picture:
            return pictureOf(system).file;
        case Library::PictureTime:
            return pictureOf(system).time;
        case Library::PictureKind:
            return pictureOf(system).kind;
        case Library::Screenshots:
            return int(system->getScreenshots().size());
        case Library::ScreenshotFiles:
            return screenshotFiles(system);
        case Library::Notes:
            return system->notes;
        case Library::Hardware:
            return MachineHardware::hardware(Source::of(system));
        case Library::Drives:
            return drives(system);
        case Library::Checks:
            return checks(system);
        case Library::Parts:
            return MachineHardware::parts(Source::of(system));
        case Library::MemorySize:
            return MachineHardware::memoryBytes(Source::of(system));
        case Library::DiskSize:
            return MachineDrives::hardDiskBytes(drivesOf(system));
        case Library::Folder:
            return QDir::toNativeSeparators(system->config_dir);
        case Library::FolderName:
            return system->config_name;
        case Library::Favourite:
            return system->favourite;
        default:
            return QIdentityProxyModel::data(index, role);
    }
}

void
VMManagerRows::refresh()
{
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, 0));
}

VMManagerLibrary::VMManagerLibrary(VMManagerStore *store, QObject *parent)
    : Library(parent)
    , store(store)
    , rows(new VMManagerRows(store->model(), this))
{
    connect(store, &VMManagerStore::scanningChanged, this, &Library::searchingChanged);
    connect(store, &VMManagerStore::windowRequested, this, &Library::windowRequested);
    connect(store, &VMManagerStore::machineCrashed, this, &Library::failed);
    connect(store, &VMManagerStore::settingsChanged, this, &Library::settingsChanged);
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

bool
VMManagerLibrary::regexSearch() const
{
    return vmm_regex_search != 0;
}

QVariantMap
VMManagerLibrary::keptWindow() const
{
    if (!vmm_window_remember)
        return {};

    const VMManagerConfig config(VMManagerConfig::ConfigType::General);
    const auto            kept = KeptWindow::read({ config.getStringValue(QStringLiteral("window_coordinates")),
                                                    config.getStringValue(QStringLiteral("window_maximized")),
                                                    config.getStringValue(QStringLiteral("window_splitter")) });
    if (!kept)
        return {};
    return {
        { QStringLiteral("place"),     kept->place     },
        { QStringLiteral("maximized"), kept->maximized },
        { QStringLiteral("listWidth"), kept->listWidth },
    };
}

void
VMManagerLibrary::keepWindow(const QRect &place, bool maximized, int listWidth)
{
    const KeptWindow::Keys keys = vmm_window_remember ? KeptWindow::write({ place, maximized, listWidth }) : KeptWindow::Keys {};
    const VMManagerConfig  config(VMManagerConfig::ConfigType::General);
    config.setStringValue(QStringLiteral("window_coordinates"), keys.coordinates);
    config.setStringValue(QStringLiteral("window_maximized"), keys.maximized);
    config.setStringValue(QStringLiteral("window_splitter"), keys.splitter);
}

bool
VMManagerLibrary::asksBeforeQuitting() const
{
    /* --noconfirm says not to ask */
    return (confirm_exit != 0) && (confirm_exit_cmdl != 0);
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

QAbstractItemModel *
VMManagerLibrary::setups() const
{
    /* Made when first asked for, as reading the setups takes the emulator's
       tables */
    if (!setupRows)
        setupRows = new VMManagerSetups(const_cast<VMManagerLibrary *>(this));
    return setupRows;
}

void
VMManagerLibrary::recheck()
{
    rows->refresh();
    if (setupRows)
        setupRows->refresh();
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
VMManagerLibrary::insertImage(const QString &id, const QString &drive, const QUrl &image)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;
    const QString file = QDir::toNativeSeparators(image.toLocalFile());
    if (!system->insertImage(drive, file))
        emit failed(tr("%1 has no drive for %2.").arg(system->displayName, QFileInfo(file).fileName()));
}

void
VMManagerLibrary::editHardware(const QString &id, const QString &part)
{
    if (VMManagerSystem *system = machine(id))
        system->launchSettings(part.isEmpty() ? QString() : HardwarePlace::list(part).toString());
}

void
VMManagerLibrary::dropImage(const QString &id, const QUrl &image)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;
    const QString file = QDir::toNativeSeparators(image.toLocalFile());
    if (!MachineDrives::isHardDiskImage(file)) {
        insertImage(id, {}, image);
        return;
    }
    /* A hard disk is in use until the machine is off */
    if (system->isProcessRunning()) {
        emit failed(tr("Turn the machine off to add a drive."));
        return;
    }
    system->launchSettings(HardwarePlace::file(file).toString());
}

/* A running machine's commands go to its process, which runs them as its
   window would */

void
VMManagerLibrary::pauseOrResume(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->pauseButtonPressed();
}

void
VMManagerLibrary::restart(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->restartButtonPressed();
}

void
VMManagerLibrary::sendCtrlAltDel(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->cadButtonPressed();
}

void
VMManagerLibrary::turnOff(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->shutdownForceButtonPressed();
}

void
VMManagerLibrary::kill(const QString &id)
{
    if (VMManagerSystem *system = machine(id))
        system->kill();
}

void
VMManagerLibrary::wipeNvram(const QString &id)
{
    VMManagerSystem *system = machine(id);
    if (system && !system->wipeNvram())
        emit failed(tr("The NVRAM of \"%1\" could not be wiped").arg(system->displayName));
}

void
VMManagerLibrary::rename(const QString &id, const QString &name)
{
    if (VMManagerSystem *system = machine(id))
        store->model()->updateDisplayName(store->model()->getIndexForConfigFile(system->config_file), name.trimmed());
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
VMManagerLibrary::setFavourite(const QString &id, bool favourite)
{
    if (VMManagerSystem *system = machine(id)) {
        system->setFavourite(favourite);
        rows->changed(system, { Library::Favourite });
    }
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
VMManagerLibrary::changePicture(const QString &id, const std::function<bool(const QString &)> &change, const QString &failure)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;
    if (!change(system->config_dir))
        emit failed(failure.arg(system->displayName));
    /* Shown at once, before the folder's watch hears of it */
    rows->picturesChanged(QDir(system->config_dir).absolutePath());
}

void
VMManagerLibrary::keepPicture(const QString &id)
{
    changePicture(id, MachinePicture::keep, tr("The picture of \"%1\" could not be kept."));
}

void
VMManagerLibrary::takePictureAgain(const QString &id)
{
    changePicture(id, MachinePicture::release, tr("The picture of \"%1\" could not be given back to Beigebox."));
}

void
VMManagerLibrary::usePicture(const QString &id, const QUrl &picture)
{
    changePicture(
        id, [&picture](const QString &folder) { return !MachinePicture::chooseFile(folder, picture.toLocalFile()).isNull(); },
        tr("That screenshot could not be made the picture of \"%1\"."));
}

void
VMManagerLibrary::copyPicture(const QUrl &picture)
{
    const QImage image(picture.toLocalFile());
    if (image.isNull())
        emit failed(tr("%1 could not be read").arg(QDir::toNativeSeparators(picture.toLocalFile())));
    else
        QGuiApplication::clipboard()->setImage(image);
}

void
VMManagerLibrary::showFile(const QUrl &file)
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file.toLocalFile()).absolutePath()));
}

void
VMManagerLibrary::openPrinterFolder(const QString &id)
{
    VMManagerSystem *system = machine(id);
    if (!system)
        return;

    const QDir folder(QDir(system->config_dir).filePath(QStringLiteral("printer")));
    QDir().mkpath(folder.path());
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder.path()));
}

void
VMManagerLibrary::importMachines(const QUrl &picked)
{
    const QString folder = picked.toLocalFile();
    if (folder.isEmpty())
        return;

    const auto found = store->addFrom(folder);
    if (found.isEmpty())
        emit failed(tr("There are no machines in %1.").arg(QDir::toNativeSeparators(folder)));
    else
        emit added(idOf(found.first()));
}

void
VMManagerLibrary::create(const QVariantMap &plan, bool customise)
{
    const QString given = plan.value(QStringLiteral("name")).toString().simplified();
    const QString name  = given.isEmpty() ? defaultName(plan) : given;

    if (const QString copied = plan.value(QStringLiteral("machine")).toString(); !copied.isEmpty()) {
        if (VMManagerSystem *system = machine(copied))
            copy(system, name, customise);
        return;
    }

    /* An install disc goes in its drive, and the machine starts from it */
    const QString disc       = plan.value(QStringLiteral("disc")).toUrl().toLocalFile();
    const auto    withDisc   = [this, &disc](const QString &config, const QString &machineName) {
        if (disc.isEmpty())
            return config;
        const QString given = MachineDrives::withImage(config, QDir::toNativeSeparators(disc));
        if (given.isEmpty())
            emit failed(tr("%1 has no drive for %2.").arg(machineName, QFileInfo(disc).fileName()));
        return given;
    };

    if (const QString settings = plan.value(QStringLiteral("settings")).toString(); !settings.isEmpty()) {
        if (const QString config = withDisc(settings, name); !config.isEmpty())
            make(name, config, customise);
        return;
    }

    const QString setupId = plan.value(QStringLiteral("setup")).toString();
    if (setupId.isEmpty()) {
        make(name, {}, true);
        return;
    }
    const Setup *setup = Setup::find(setupId);
    if (!setup) {
        emit failed(tr("There is no such setup."));
        return;
    }
    if (const QString config = withDisc(setup->config(), setup->translatedName()); !config.isEmpty())
        make(name, config, customise);
}

QVariantMap
VMManagerLibrary::readSettings(const QString &text) const
{
    /* The emulator's settings name the machine in their [Machine] lines */
    if (!MachineDrives::parse(text).value(QStringLiteral("Machine")).contains(QStringLiteral("machine")))
        return {};

    QTemporaryFile file;
    if (!file.open() || (file.write(text.toUtf8()) < 0))
        return {};
    file.close();
    const auto source = MachineHardware::Source::read(file.fileName());
    return {
        { QStringLiteral("hardware"), MachineHardware::hardware(source)                                              },
        { QStringLiteral("checks"),   QVariantList { MachineChecks::roms(source, tr("This machine")) } },
    };
}

QString
VMManagerLibrary::settingsTextOf(const QUrl &file) const
{
    QFile settings(file.toLocalFile());
    return settings.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(settings.readAll()) : QString();
}

QString
VMManagerLibrary::defaultName(const QVariantMap &plan) const
{
    if (const VMManagerSystem *system = store->find(plan.value(QStringLiteral("machine")).toString()))
        return tr("%1 copy").arg(system->displayName);
    if (const Setup *setup = Setup::find(plan.value(QStringLiteral("setup")).toString()))
        return setup->translatedName();
    return tr("New machine");
}

void
VMManagerLibrary::copy(VMManagerSystem *system, const QString &name, bool customise)
{
    store->duplicate(system, store->freeFolderName(name), name, this, [this, customise](VMManagerSystem *made, const QString &error) {
        finished(made, error);
        if (made && customise)
            made->launchSettings();
    });
}

void
VMManagerLibrary::make(const QString &name, const QString &config, bool customise)
{
    const QString dir      = QDir(QString::fromUtf8(vmm_path)).path();
    const QString folder   = store->freeFolderName(name);
    const auto    whenMade = [this](VMManagerSystem *system, const QString &error) { finished(system, error); };
    if (customise) {
        store->create(dir, folder, name, config, this, whenMade);
        return;
    }

    QString          error;
    const QString    configFile = store->createFolder(dir, folder, config, &error);
    VMManagerSystem *system     = configFile.isEmpty() ? nullptr : store->add(configFile, name);
    if (!configFile.isEmpty() && !system)
        error = tr("The machine's configuration in %1 could not be read.").arg(QDir::toNativeSeparators(QFileInfo(configFile).absolutePath()));
    whenMade(system, error);
}
