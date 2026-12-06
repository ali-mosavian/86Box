/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ROM set in the user's ROM folder: downloaded from the ROM
 *          set repository's newest release, or taken from a folder the user
 *          picks. The app's RomSet, shown by the first run and the ROM set
 *          banner.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_userromset.hpp"

#include "qt_downloader.hpp"
#include "qt_romfolder.hpp"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QThread>

#include <functional>

extern "C" {
#include <86box/86box.h>
#include <86box/archive_unpack.h>
#include <86box/version.h>
}

namespace {

/* Of putting a downloaded set in place, unpacking takes this share; moving
   the unpacked files takes the rest */
constexpr qreal unpackShare = 0.9;

/* Where the release says its archive is: a ZIP file it carries, else the
   archive GitHub makes of its source */
QUrl
archiveOf(const QJsonObject &release)
{
    for (const auto asset : release.value(QStringLiteral("assets")).toArray()) {
        const QString url = asset.toObject().value(QStringLiteral("browser_download_url")).toString();
        if (url.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
            return QUrl(url);
    }
    return QUrl(release.value(QStringLiteral("zipball_url")).toString());
}

}

UserRomSet::UserRomSet(const QUrl &release, QObject *parent)
    : RomSet(parent)
    , release(release)
    , staging(folder() + QStringLiteral("-download"))
{
    setState(pc_init_roms() ? Ready : Missing);
}

UserRomSet::~UserRomSet()
{
    delete download;
    if (worker) {
        stopping = true;
        worker->wait();
    }
    QDir(staging).removeRecursively();
}

QString
UserRomSet::folder()
{
    /* One of the folders plat_init_rom_paths() adds; next to the program
       when that is where the emulator keeps its files */
    if (portable_mode)
        return QDir(QString::fromUtf8(exe_path)).filePath(QStringLiteral("roms"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath(QStringLiteral(EMU_NAME "/roms"));
}

bool
UserRomSet::busy() const
{
    return (state() == Getting) || (state() == Installing);
}

void
UserRomSet::get()
{
    if (busy())
        return;

    setState(Getting);
    QDir(staging).removeRecursively();
    if (!QDir().mkpath(staging)) {
        finish(tr("Could not make the folder %1.").arg(QDir::toNativeSeparators(staging)));
        return;
    }
    fetch(release, QStringLiteral("release.json"), &UserRomSet::fetchedRelease);
}

void
UserRomSet::fetch(const QUrl &url, const QString &name, void (UserRomSet::*next)(const QString &file))
{
    /* The one before may be the one calling */
    if (download)
        download->deleteLater();
    download = new Downloader(QDir(staging), this);
    connect(download, &Downloader::downloadCompleted, this, next);
    connect(download, &Downloader::errorOccurred, this,
            [this](const QString &error) { finish(tr("Could not download the ROM set: %1").arg(error)); });
    connect(download, &Downloader::progressed, this, [this](qint64 received, qint64 total) {
        setProgress((total > 0) ? qreal(received) / qreal(total) : -1, received);
    });
    download->download(url, name);
}

void
UserRomSet::fetchedRelease(const QString &file)
{
    QFile json(file);
    json.open(QIODevice::ReadOnly);
    const QUrl archive = archiveOf(QJsonDocument::fromJson(json.readAll()).object());
    if (archive.isEmpty()) {
        finish(tr("The ROM set's release has no download."));
        return;
    }
    fetch(archive, QStringLiteral("roms.zip"), &UserRomSet::fetchedArchive);
}

void
UserRomSet::fetchedArchive(const QString &file)
{
    install(file, {});
}

void
UserRomSet::useFolder()
{
    if (state() == Installing)
        return;

    const QString picked = QFileDialog::getExistingDirectory(nullptr, tr("Choose the folder with your ROM set"));
    if (picked.isEmpty())
        return;

    /* The user's own set replaces one still downloading */
    delete download;

    const QString set = RomFolder::setIn(picked);
    if (set.isEmpty()) {
        finish(tr("There is no ROM set in %1. A ROM set has a folder called machines.").arg(QDir::toNativeSeparators(picked)));
        return;
    }
    install({}, set);
}

void
UserRomSet::install(const QString &archive, const QString &set)
{
    setState(Installing);

    const QString target = folder();
    const QString staged = staging;
    worker               = QThread::create([this, archive, set, target, staged] {
        /* Reports how far it got, as share of the whole, from the worker;
           false once it should stop */
        std::function<bool(qreal)> report = [this](qreal done) {
            QMetaObject::invokeMethod(this, [this, done] { setProgress(done); });
            return !stopping;
        };

        QString error;
        QString source = set;
        if (!archive.isEmpty()) {
            const QString unpacked = QDir(staged).filePath(QStringLiteral("unpacked"));
            char          why[512] = {};
            const auto    unpack   = [](uint64_t done, uint64_t total, void *priv) {
                return int(!(*static_cast<std::function<bool(qreal)> *>(priv))(unpackShare * qreal(done) / qreal(qMax<uint64_t>(total, 1))));
            };
            if (!QDir().mkpath(unpacked)
                || archive_unpack(archive.toUtf8().constData(), unpacked.toUtf8().constData(), unpack, &report, why, sizeof(why)))
                error = tr("Could not unpack the ROM set: %1").arg(QString::fromUtf8(why));
            else if ((source = RomFolder::setIn(unpacked)).isEmpty())
                error = tr("The download holds no ROM set.");
        }

        const qreal start = archive.isEmpty() ? 0 : unpackShare;
        const auto  moved = [&](int done, int total) { return report(start + (1 - start) * qreal(done) / qreal(qMax(total, 1))); };
        if (error.isEmpty())
            RomFolder::install(source, target, !archive.isEmpty(), moved, &error);

        QMetaObject::invokeMethod(this, [this, error] { finish(error); });
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void
UserRomSet::finish(const QString &error)
{
    QDir(staging).removeRecursively();

    if (!error.isEmpty())
        setState(Failed, error);
    else if (pc_init_roms())
        setState(Ready);
    else
        setState(Failed, tr("The ROM set is in place, but no machine can use it."));

    if (state() == Ready)
        qInfo("ROM set: ready in %s", qUtf8Printable(QDir::toNativeSeparators(folder())));
    else
        qWarning("ROM set: %s", qUtf8Printable(this->error()));
}
