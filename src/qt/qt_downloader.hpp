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
#ifndef QT_DOWNLOADER_HPP
#define QT_DOWNLOADER_HPP

#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QString>
#include <QFile>

class Downloader final : public QObject {
    Q_OBJECT
public:
    enum class DownloadLocation {
        Data,   // AppDataLocation   via plat_get_global_data_dir()
        Config, // AppConfigLocation via plat_get_global_config_dir()
        Temp    // TempLocation      via plat_get_temp_dir()
    };
    explicit Downloader(DownloadLocation downloadLocation = DownloadLocation::Data, QObject *parent = nullptr);
    // Downloads into a folder of the caller's choosing
    explicit Downloader(const QDir &directory, QObject *parent = nullptr);
    // Stops a download still under way and removes its partial file
    ~Downloader() final;

    // Writes what arrives to filepath in the download folder as it comes
    void download(const QUrl &url, const QString &filepath);

signals:
    // Signal emitted when the download is successful
    void downloadCompleted(QString filename);
    // Signal emitted when an error occurs; the partial file is gone
    void errorOccurred(const QString &);
    // How much has arrived: received of total bytes, total -1 when unknown
    void progressed(qint64 received, qint64 total);

private slots:
    void onResult();

private:
    void fail(const QString &error);

    QFile                  *file;
    QNetworkAccessManager   nam;
    QPointer<QNetworkReply> reply;
    QDir                    downloadDirectory;
};

#endif
