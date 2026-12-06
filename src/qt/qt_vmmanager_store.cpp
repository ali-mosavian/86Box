/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The VM manager's machines and the changes made to them: create,
 *          copy, add, remove. One store is shared by the widget manager and
 *          the Qt Quick Library.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_store.hpp"

#include "qt_vmmanager_config.hpp"
#include "qt_vmmanager_drives.hpp"
#include "qt_vmmanager_folders.hpp"
#include "qt_vmmanager_model.hpp"
#include "qt_vmmanager_system.hpp"
#ifdef DISCORD
#    include "qt_vmmanager_discord.hpp"
#endif

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QProcess>
#include <QFileInfo>
#include <QThread>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/hdd.h>
}

namespace {

/* Copies a folder with everything in it; false when any of it failed */
bool
copyFolder(const QString &from, const QString &to)
{
    const QDir source(from);
    if (!source.exists() || !QDir().mkpath(to))
        return false;

    bool copied = true;
    for (const auto &entry : source.entryInfoList(QDir::Dirs | QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot)) {
        const QString target = QDir(to).filePath(entry.fileName());
        copied &= entry.isDir() ? copyFolder(entry.filePath(), target) : QFile::copy(entry.filePath(), target);
    }
    return copied;
}

/* Makes blank images for the hard disks a configuration names in its
   machine's folder that are not there: dynamic VHD for a .vhd name, else
   raw. Returns the image it could not make, or nothing. */
QString
makeBlankDisks(const QString &configFile)
{
    const QDir    folder = QFileInfo(configFile).absoluteDir();
    const QString inside = folder.absolutePath() + QLatin1Char('/');
    for (const auto &drive : MachineDrives::missingImages(MachineDrives::read(VMManagerSystem::readConfig(configFile), folder))) {
        if ((drive.kind != QLatin1String("hdd")) || !drive.path.startsWith(inside))
            continue;

        const QByteArray          path   = drive.path.toUtf8();
        hdd_image_create_params_t params = {};
        params.path                      = path.constData();
        params.format                    = drive.path.endsWith(QStringLiteral(".vhd"), Qt::CaseInsensitive) ? IMG_FMT_VHD_DYNAMIC : IMG_FMT_RAW;
        params.cylinders                 = uint32_t(drive.geometry.cylinders);
        params.heads                     = uint32_t(drive.geometry.heads);
        params.spt                       = uint32_t(drive.geometry.sectors);
        params.sector_size               = 512;
        params.exclusive                 = 1;
        if (hdd_image_create(&params) != HDD_IMAGE_OK)
            return drive.path;
    }
    return {};
}

/* Calls done only while context lives */
VMManagerStore::Done
answer(QObject *context, const VMManagerStore::Done &done)
{
    const QPointer<QObject> alive(context);
    return [alive, done](VMManagerSystem *system, const QString &error) {
        if (alive)
            done(system, error);
    };
}

/* A configuration file's path, as one machine always gives it */
QString
key(const QFileInfo &file)
{
    QString path = file.canonicalFilePath();
    if (path.isEmpty())
        path = file.absoluteFilePath();
#ifdef Q_OS_WIN
    path = path.toLower();
#endif
    return path;
}

}

VMManagerStore *
VMManagerStore::instance()
{
    static VMManagerStore *store = new VMManagerStore(qApp);
    return store;
}

VMManagerStore::VMManagerStore(QObject *parent)
    : QObject(parent)
    , machines(new VMManagerModel)
{
    machines->setParent(this);
    connect(machines, &VMManagerModel::discoveryFinished, this, [this] { setScanning(false); });
    connect(machines, &VMManagerModel::globalConfigurationChanged, this, &VMManagerStore::settingsSaved);
    connect(machines, &VMManagerModel::managerRequested, this, &VMManagerStore::windowRequested);
    connect(machines, &VMManagerModel::machineCrashed, this, &VMManagerStore::machineCrashed);
#ifdef DISCORD
    discord = new VMManagerDiscord(this);
    discord->setModel(machines);
#endif
}

void
VMManagerStore::load(const QString &selectName)
{
    if (loaded)
        return;

    loaded = true;
    machines->loadFromCache(selectName);
    rescan();
}

void
VMManagerStore::reload(const QString &selectName)
{
    machines->clear();
    loaded = false;
    load(selectName);
}

void
VMManagerStore::rescan()
{
    setScanning(true);
    machines->startBackgroundDiscovery();
}

void
VMManagerStore::preferencesChanged()
{
#ifdef DISCORD
    discord->loadSettings();
#endif
}

void
VMManagerStore::settingsSaved(const VMManagerSystem *by)
{
    if (by)
        config_load_global();
    machines->sendGlobalConfigurationChanged(by);
    emit settingsChanged();
}

VMManagerSystem *
VMManagerStore::find(const QString &configFile) const
{
    const QModelIndex index = machines->getIndexForConfigFile(QFileInfo(configFile));
    return index.isValid() ? machines->getConfigObjectForIndex(index) : nullptr;
}

QString
VMManagerStore::createFolder(const QString &dir, const QString &name, const QString &config, QString *error) const
{
    const QDir      folder(QDir::cleanPath(dir + QLatin1Char('/') + name));
    const QFileInfo configFile(folder.filePath(QStringLiteral(CONFIG_FILE)));

    if (folder.exists() || configFile.exists()) {
        *error = tr("The folder %1 is already in use.").arg(QDir::toNativeSeparators(folder.path()));
        return {};
    }
    if (!QDir().mkpath(folder.path())) {
        *error = tr("Could not make the folder %1.").arg(QDir::toNativeSeparators(folder.path()));
        return {};
    }

    if (!config.isEmpty()) {
        QFile file(configFile.absoluteFilePath());
        if (!file.open(QIODevice::WriteOnly) || (file.write(config.toUtf8()) < 0)) {
            *error = tr("Could not write the configuration file %1.").arg(QDir::toNativeSeparators(file.fileName()));
            return {};
        }
        file.close();

        if (const QString disk = makeBlankDisks(configFile.absoluteFilePath()); !disk.isEmpty()) {
            *error = tr("Could not make the disk image %1.").arg(QDir::toNativeSeparators(disk));
            return {};
        }
    }

    return configFile.absoluteFilePath();
}

void
VMManagerStore::create(const QString &dir, const QString &name, const QString &displayName, const QString &config, QObject *context, const Done &done)
{
    const Done reply = answer(context, done);

    QString       error;
    const QString configPath = createFolder(dir, name, config, &error);
    if (configPath.isEmpty()) {
        reply(nullptr, error);
        return;
    }

    /* The machine's settings make its configuration; the machine exists once
       they are saved */
    auto *draft = new VMManagerSystem(configPath);
    draft->launchSettings();
    disconnect(draft->process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), nullptr, nullptr);
    connect(draft->process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, draft, configPath, displayName, reply](int exitCode, QProcess::ExitStatus exitStatus) {
                const QString folder = QFileInfo(configPath).absolutePath();
                draft->deleteLater();

                if ((exitCode != 0) || (exitStatus != QProcess::NormalExit)) {
                    qInfo().nospace() << "Abnormal program termination while creating new system: exit code " << exitCode << ", exit status " << exitStatus;
                    reply(nullptr, tr("The machine's process ended unexpectedly with exit code %1, so the machine was not made.").arg(exitCode));
                    return;
                }
                if (!QFileInfo::exists(configPath)) {
                    /* Closed without saving: the empty folder goes too */
                    if (!QDir().rmdir(folder))
                        qWarning("Could not remove the folder of an unfinished machine: %s", qPrintable(folder));
                    reply(nullptr, {});
                    return;
                }

                VMManagerSystem *system = add(configPath, displayName);
                reply(system, system ? QString() : tr("The machine's configuration in %1 could not be read.").arg(QDir::toNativeSeparators(folder)));
                rescan();
            });
}

VMManagerSystem *
VMManagerStore::add(const QString &configFile, const QString &displayName)
{
    if (VMManagerSystem *known = find(configFile))
        return known;

    auto *system = new VMManagerSystem(configFile);
    if (!system->isValid()) {
        delete system;
        return nullptr;
    }

    if (!displayName.isEmpty())
        system->setDisplayName(displayName);
    machines->addConfigToModel(system);
    return system;
}

QList<VMManagerSystem *>
VMManagerStore::addFrom(const QString &folder)
{
    QList<VMManagerSystem *> found;

    QDirIterator configs(folder, { QStringLiteral(CONFIG_FILE) }, QDir::Files, QDirIterator::Subdirectories);
    while (configs.hasNext())
        if (VMManagerSystem *system = add(configs.next()))
            found.append(system);

    return found;
}

void
VMManagerStore::duplicate(VMManagerSystem *system, const QString &folderName, const QString &displayName, QObject *context, const Done &done)
{
    const QString from  = system->config_dir;
    const QString to    = QDir(QString::fromUtf8(vmm_path)).filePath(folderName);
    const Done    reply = answer(context, done);

    auto *copier = QThread::create([this, from, to, displayName, reply] {
        const bool copied = copyFolder(from, to);

        QMetaObject::invokeMethod(this, [this, copied, to, displayName, reply] {
            VMManagerSystem *copy = copied ? add(QDir(to).filePath(QStringLiteral(CONFIG_FILE)), displayName) : nullptr;
            if (!copy) {
                QDir(to).removeRecursively();
                reply(nullptr, tr("Could not copy the machine to %1.").arg(QDir::toNativeSeparators(to)));
                return;
            }
            reply(copy, {});
        });
    });
    connect(copier, &QThread::finished, copier, &QObject::deleteLater);
    copier->start();
}

bool
VMManagerStore::remove(VMManagerSystem *system, QString *error)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    const bool removed = vmm_delete_to_trash ? QFile::moveToTrash(system->config_dir) : QDir(system->config_dir).removeRecursively();
#else
    const bool removed = QDir(system->config_dir).removeRecursively();
#endif
    if (!removed) {
        *error = tr("Some files in %1 could not be deleted. Delete them by hand.").arg(QDir::toNativeSeparators(system->config_dir));
        return false;
    }

    /* Forget every cache entry that points at it: older vmm.ini files can
       hold the same machine under more than one id */
    const VMManagerConfig config(VMManagerConfig::ConfigType::General);
    const QString         target = key(system->config_file);
    for (const auto &group : config.settings->childGroups()) {
        if (group.isEmpty() || (group == QLatin1String("General")))
            continue;
        const QString file = config.settings->value(group + QLatin1String("/config_file")).toString();
        if ((group == system->uuid) || (!file.isEmpty() && (key(QFileInfo(file)) == target)))
            config.settings->remove(group);
    }

    machines->removeConfigFromModel(system);
    delete system;
    return true;
}

QString
VMManagerStore::freeFolderName(const QString &wanted) const
{
    const QDir root(QString::fromUtf8(vmm_path));

    return MachineFolders::freeName(wanted, [&root](const QString &name) { return root.exists(name); });
}

void
VMManagerStore::setScanning(bool scanning)
{
    if (scanning == isScanning)
        return;

    isScanning = scanning;
    emit scanningChanged();
}
