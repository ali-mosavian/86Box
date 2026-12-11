/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          DriveKind, one descriptor per kind of drive the device strip
 *          shows: cassette, cartridge, floppy, CD, removable disk,
 *          magneto-optical, tape and MD DATA. Each says which drives the
 *          machine has, what is in them, how an image goes in and comes
 *          out, and how a new one is made. MachineDevices turns them into
 *          rows; a new kind of drive is one more descriptor.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_DRIVES_HPP
#define QT_MACHINE_DRIVES_HPP

#include "qt_machine_devicemenus.hpp"
#include "qt_machine_history.hpp"
#include "qt_machine_images.hpp"
#include "qt_media_archives.hpp"

#include <QList>
#include <QVariantMap>

#include <functional>

struct DriveKind {
    /* The row ids are id:drive */
    QString id;
    /* A port, such as a USB port or a PC Card socket, rather than a drive */
    bool port = false;
    /* The indicator the light comes from, -1 for none, and whether it is
       taken (activity latched since the last look) rather than read */
    int                indicator = -1;
    bool               latched   = false;
    QString            iconName;
    /* What it takes, dropped or chosen, and of those the ones it reads only
       as a plain dump of a disk's sectors under a name any drive's dump
       may have, such as img or bin, or as an archive made into a disk. A
       file dropped on no drive in particular goes first to a drive whose
       own image it is: a .bin to the CD, which reads it as a disc image,
       before a floppy drive. */
    QStringList        accepts;
    QStringList        dumps;
    DeviceMenus::Drive menu;
    /* Whether an image in it may start the machine, and the order a drive
       of the kind is offered an install disc in when nothing can: 0 for
       never, 1 first */
    int starts = 0;

    std::function<QList<int>()>            present;
    std::function<QString(int, int)>       label; /* the drive, and how many of the kind */
    std::function<QString(int, int)>       title;
    std::function<QString(int)>            image; /* wp:// marks a write-protected image */
    /* What is in it when it is not an image, such as a USB mouse or a
       network card: what the strip shows and its whole name. Not set when
       only images go in. */
    struct Held {
        QString shown;
        QString name;
    };
    std::function<Held(int)>               contents;
    std::function<bool(int)>               writeProtected;
    std::function<MediaHistory(int)>       history;
    std::function<DeviceMenus::State(int)> state; /* host drives, audio, recording */

    /* Puts an image in; an empty image empties the drive. The answer is
       a problem to tell, or empty. */
    std::function<QString(int, const QString &)> mount;
    std::function<void(int)>                     eject;
    /* The image the machine had before, for putting it back; not set for
       kinds the machine never asks that of */
    std::function<QString(int)> previous;
    /* The kind's own menu entries: a problem to tell, or empty */
    std::function<QString(int, const QString &, const QVariantMap &)> act;

    /* The new image dialog's form for an entry, empty when it makes none */
    std::function<QVariantMap(int, const QString &)> form;
    /* What makes the image for the values filled in; it may change the
       file's name. Empty when nothing needs writing first. */
    std::function<ImageJob::Work(int, const QString &, const QVariantMap &, QString &)> make;
    /* Puts a made image in; mount when not set */
    std::function<QString(int, const QString &, const QVariantMap &, const QString &)> insertMade;
};

/* The ports' kinds, in qt_machine_ports.cpp */
DriveKind usbPortKind();
DriveKind pcCardKind();

/* Every kind of drive, in the strip's order */
const QList<DriveKind> &driveKinds();
/* The kind of drive with this id, if any */
const DriveKind *driveKind(const QString &id);

/* Puts an image in a drive, or takes it out, keeping the drive's
   used-lately list and the configuration up to date. insertImage answers
   a problem to tell, or empty. */
QString insertImage(const DriveKind &kind, int drive, const QString &image);
void    ejectImage(const DriveKind &kind, int drive);

/* A file the new image dialog names, in the machine's folder unless the
   name has a folder of its own */
QString machineFile(const QString &name);

/* Calls work with the emulated machine held still, as changing a drive's
   medium needs */
void withMachineHeld(const std::function<void()> &work);

/* What the kinds build their menus and forms from */
namespace driveparts {

/* A folder made into a disk: what went wrong, or empty */
QString folderProblem(int result, int leftOut);
/* The file with the suffix the file type wants */
QString     suffixed(const QString &file, const QString &suffix, const QStringList &alsoFine = {});
QVariantMap option(const QString &text, const QVariant &value);
QVariantMap field(const QString &id, const QString &kind, const QString &label, const QVariant &value,
                  const QVariantMap &more = {});
QVariantMap nameField(const QString &name);
QVariantMap form(const QString &title, const QString &text, const QVariantList &fields, const QString &action = {});
QStringList patterns(std::initializer_list<const char *> suffixes);
QStringList filters(const QString &name, const QStringList &accepts);
/* The chooser's filters for a drive that reads archives as folders, as
   archivePatterns() names them: all it takes, then the archives on their
   own */
QStringList filtersWithArchives(const QString &name, const QStringList &accepts);
}

#endif
