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
 *          read from their JSON feeds. Without widgets; qt_quick.cpp gives
 *          it to the windows.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_ABOUT_UPDATES_HPP
#define QT_ABOUT_UPDATES_HPP

#include "qt_quick_about.hpp"

#include <QPointer>
#include <QUrl>

#include <optional>

class Downloader;
class QSettings;

namespace UpdateFeed {

/* The newest release a feed names: its version and its notes in Markdown */
struct Release {
    QString version;
    QString notes;
};

/* The newest release in GitHub's JSON of a repository's releases, newest
   first, or none when the JSON is not that */
std::optional<Release> newestRelease(const QByteArray &json);
/* The newest successful build in the CI server's JSON of its builds, with
   the changes of the builds after current in its notes, or none */
std::optional<Release> newestBuild(const QByteArray &json, int current);
/* Compares versions such as 4.2 and 4.2.1, part by part: below zero when a
   is older, zero when they are the same, above zero when a is newer */
int compareVersions(const QString &a, const QString &b);

}

/* A check for a newer version over a feed. The settings keep the version the
   user skipped and when the last check was. */
class AppUpdates final : public Updates {
    Q_OBJECT

public:
    /* builds is true for the CI server's numbered builds; feed is the JSON
       to read, page where the newest version is got */
    AppUpdates(const QString &current, bool builds, const QUrl &feed, const QUrl &page, QSettings *settings,
               QObject *parent = nullptr);
    ~AppUpdates() override;

    void check() override;
    void skip() override;
    void getUpdate() override;

    /* Checks as the Updates preference says: 1 at every start, 2 once a
       week, 0 never */
    void checkAtStart(int preference);

private:
    void read(const QString &file);

    QUrl                 feed;
    QUrl                 page;
    QSettings           *settings;
    QPointer<Downloader> download;
};

#endif
