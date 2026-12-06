/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The app's check for a newer version, for About and the
 *          Library: releases from GitHub, or builds from the CI server,
 *          read from their JSON feeds.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_about_updates.hpp"
#include "qt_downloader.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

namespace {

const QString skippedKey   = QStringLiteral("skipped_update");
const QString lastCheckKey = QStringLiteral("last_update_check");

/* A tag such as "v4.2" as the version it names */
QString
versionOfTag(QString tag)
{
    if (tag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        tag.remove(0, 1);
    return tag;
}

}

namespace UpdateFeed {

std::optional<Release>
newestRelease(const QByteArray &json)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isArray())
        return std::nullopt;

    /* Newest first; one without a tag is no release */
    for (const QJsonValue &value : document.array()) {
        const QJsonObject release = value.toObject();
        if (release.value(QStringLiteral("draft")).toBool() || !release.contains(QStringLiteral("tag_name")))
            continue;
        return Release { versionOfTag(release.value(QStringLiteral("tag_name")).toString()), release.value(QStringLiteral("body")).toString() };
    }
    return std::nullopt;
}

std::optional<Release>
newestBuild(const QByteArray &json, int current)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject())
        return std::nullopt;

    /* The builds list, or the one build the last-build address gives */
    QJsonArray builds = document.object().value(QStringLiteral("builds")).toArray();
    if (builds.isEmpty() && document.object().contains(QStringLiteral("number")))
        builds.append(document.object());

    int         newest = 0;
    QStringList notes;
    for (const QJsonValue &value : builds) {
        const QJsonObject build  = value.toObject();
        const int         number = build.value(QStringLiteral("number")).toInt();
        if ((build.value(QStringLiteral("result")).toString() != QLatin1String("SUCCESS")) || (number <= current))
            continue;

        newest = std::max(newest, number);
        notes << QStringLiteral("### Build %1").arg(number);
        for (const QJsonValue &set : build.value(QStringLiteral("changeSets")).toArray())
            for (const QJsonValue &item : set.toObject().value(QStringLiteral("items")).toArray())
                notes << QStringLiteral("* ") + item.toObject().value(QStringLiteral("msg")).toString();
        notes << QString();
    }
    if (newest == 0)
        return std::nullopt;
    return Release { QString::number(newest), notes.join(QLatin1Char('\n')).trimmed() };
}

int
compareVersions(const QString &a, const QString &b)
{
    const QStringList left  = a.split(QLatin1Char('.'));
    const QStringList right = b.split(QLatin1Char('.'));
    for (qsizetype i = 0; i < std::max(left.size(), right.size()); i++) {
        const int x = (i < left.size()) ? left.at(i).toInt() : 0;
        const int y = (i < right.size()) ? right.at(i).toInt() : 0;
        if (x != y)
            return (x < y) ? -1 : 1;
    }
    return 0;
}

}

AppUpdates::AppUpdates(const QString &current, bool builds, const QUrl &feed, const QUrl &page, QSettings *settings, QObject *parent)
    : Updates(current, builds, parent)
    , feed(feed)
    , page(page)
    , settings(settings)
{
}

AppUpdates::~AppUpdates()
{
    delete download;
}

void
AppUpdates::check()
{
    if (download)
        return;

    setState(Checking);
    if (settings)
        settings->setValue(lastCheckKey, QDateTime::currentDateTimeUtc());

    /* A file of this process's own, as a machine may check at the same time */
    const QString name = QStringLiteral("updates-%1.json").arg(QCoreApplication::applicationPid());
    download           = new Downloader(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)), this);
    connect(download, &Downloader::downloadCompleted, this, [this](const QString &file) {
        download->deleteLater();
        read(file);
        QFile::remove(file);
    });
    connect(download, &Downloader::errorOccurred, this, [this](const QString &) {
        download->deleteLater();
        setState(Failed, {}, {}, tr("The update server didn't answer."));
    });
    download->download(feed, name);
}

void
AppUpdates::read(const QString &file)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly)) {
        setState(Failed, {}, {}, tr("The update server didn't answer."));
        return;
    }
    const QByteArray json = in.readAll();

    /* A feed that is not one fails; one with nothing newer is up to date */
    const bool isFeed = builds() ? QJsonDocument::fromJson(json).isObject() : QJsonDocument::fromJson(json).isArray();
    if (!isFeed) {
        setState(Failed, {}, {}, tr("The update server's answer made no sense."));
        return;
    }

    const auto newest = builds() ? UpdateFeed::newestBuild(json, current().toInt()) : UpdateFeed::newestRelease(json);
    const bool newer  = newest && (builds() || current().isEmpty() || (UpdateFeed::compareVersions(current(), newest->version) < 0));
    if (!newer) {
        setState(UpToDate);
        return;
    }

    setSkipped(settings && (settings->value(skippedKey).toString() == newest->version));
    setState(Available, newest->version, newest->notes);
}

void
AppUpdates::skip()
{
    if (state() != Available)
        return;

    if (settings)
        settings->setValue(skippedKey, latest());
    setSkipped(true);
}

void
AppUpdates::getUpdate()
{
    QDesktopServices::openUrl(page);
}

void
AppUpdates::checkAtStart(int preference)
{
    if (preference == 1) {
        check();
    } else if (preference == 2) {
        const QDateTime last = settings ? settings->value(lastCheckKey).toDateTime() : QDateTime();
        if (!last.isValid() || (last.daysTo(QDateTime::currentDateTimeUtc()) >= 7))
            check();
    }
}
