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
#ifndef QT_USERROMSET_HPP
#define QT_USERROMSET_HPP

#include "qt_quick_romset.hpp"

#include <QPointer>
#include <QUrl>

#include <atomic>

class Downloader;
class QThread;

/* The ROM set the emulator finds, got into the user's ROM folder: downloaded
   from the ROM set's release and unpacked, or copied from a folder the user
   has. The folder is one the emulator always looks in, so every machine
   finds the set there. Downloads go through a folder of their own, removed
   when a try ends. */
class UserRomSet final : public RomSet {
    Q_OBJECT

public:
    /* release is the address of the ROM set's release, in the JSON of
       GitHub's releases */
    explicit UserRomSet(const QUrl &release, QObject *parent = nullptr);
    /* Stops getting the set, leaving the folder as far as it got */
    ~UserRomSet() override;

    void get() override;
    void useFolder(const QUrl &folder) override;

    /* The folder it puts the set in */
    static QString folder();

private:
    bool busy() const;
    /* Downloads url into the staging folder as name, then calls next */
    void fetch(const QUrl &url, const QString &name, void (UserRomSet::*next)(const QString &file));
    void fetchedRelease(const QString &file);
    void fetchedArchive(const QString &file);
    /* Puts a set in place in the background: unpacked from an archive, or
       copied from a folder */
    void install(const QString &archive, const QString &set);
    /* Ends a try that went as error says: removes the staging folder and
       checks the emulator finds the set */
    void finish(const QString &error);

    QUrl                 release;
    QString              staging;
    QPointer<Downloader> download;
    QPointer<QThread>    worker;
    std::atomic_bool     stopping { false };
};

#endif
