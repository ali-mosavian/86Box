/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Downloads a file into a folder, with progress. The update check
 *          and UserRomSet fetch with it.
 *
 * Authors: cold-brewed
 *
 *          Copyright 2024 cold-brewed
 */
#include <QDir>
#include <QFile>
#include <QNetworkReply>
#include <QStandardPaths>

#include "qt_downloader.hpp"

extern "C" {
#include <86box/plat.h>
}

Downloader::Downloader(const DownloadLocation downloadLocation, QObject *parent)
    : QObject(parent)
    , file(nullptr)
    , reply(nullptr)
{
    char PATHBUF[256];
    switch (downloadLocation) {
        case DownloadLocation::Data:
            plat_get_global_data_dir(PATHBUF, 255);
            break;
        case DownloadLocation::Config:
            plat_get_global_config_dir(PATHBUF, 255);
            break;
        case DownloadLocation::Temp:
            plat_get_temp_dir(PATHBUF, 255);
            break;
    }
    downloadDirectory = QDir(PATHBUF);
}

Downloader::Downloader(const QDir &directory, QObject *parent)
    : QObject(parent)
    , file(nullptr)
    , reply(nullptr)
    , downloadDirectory(directory)
{
}

Downloader::~Downloader()
{
    if (reply && reply->isRunning()) {
        reply->disconnect(this);
        reply->abort();
        file->remove();
    }
    delete file;
}

void
Downloader::download(const QUrl &url, const QString &filepath)
{
    const auto final_path = downloadDirectory.filePath(filepath);

    file = new QFile(final_path);
    if (!file->open(QIODevice::WriteOnly)) {
        qWarning() << "Unable to open file " << final_path;
        emit errorOccurred(file->errorString());
        return;
    }

    // Create the network request and execute
    const auto request = QNetworkRequest(url);
    reply              = nam.get(request);
    // Write what arrives as it comes, so a large file never sits in memory
    connect(reply, &QNetworkReply::readyRead, this, [this] {
        if (file->write(reply->readAll()) < 0)
            fail(file->errorString());
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        emit progressed(received, (total > 0) ? total : -1);
    });
    // Connect to the finished signal
    connect(reply, &QNetworkReply::finished, this, &Downloader::onResult);
}

void
Downloader::fail(const QString &error)
{
    qWarning() << "Error returned from QNetworkRequest: " << error;
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    file->remove();
    emit errorOccurred(error);
}

void
Downloader::onResult()
{
    if (reply->error()) {
        fail(reply->errorString());
        return;
    }

    file->write(reply->readAll());
    file->flush();
    file->close();

    reply->deleteLater();
    qDebug() << Q_FUNC_INFO << "Downloaded complete: file written to " << file->fileName();
    emit downloadCompleted(file->fileName());
}
