/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The dialogs of the Hardware page's drives: Change… for a hard
 *          disk (a new image or one there already), a CD drive, a floppy
 *          drive and a removable drive, and Add a drive. The Storage
 *          section opens them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_DRIVEFORMS_HPP
#define QT_HARDWARE_DRIVEFORMS_HPP

#include "qt_hardware_table.hpp"

#include <QList>
#include <QString>
#include <QVariantMap>

namespace hardware {

/* The kinds of drive. Each has slots of its own, one part each: hdd.N,
   cd.N, fdd.N, rdisk.N, mo.N, tape.N and md.N. */
enum class DriveKind { HardDisk,
                       Cd,
                       Floppy,
                       Removable,
                       Mo,
                       Tape,
                       Md };

struct DriveSlots {
    DriveKind   kind;
    const char *prefix;
    int         count;
};

/* Every kind, in the order the page lists them */
const QList<DriveSlots> &driveKinds();
QString                  driveKey(DriveKind kind, int slot);

/* Which IDE conflicts a section's warning lists */
enum class IdeConflicts {
    All,
    SoundCards
};

/* A warning while IDE controllers, a disk controller's or a sound card's,
   need channels another device already has and will not work, as the old
   dialog warned at saving: in Storage every one, in Sound those a sound
   card is in */
parts::Part ideConflictNote(const QString &key, const QString &section, IdeConflicts which = IdeConflicts::All);

/* Whether the hard disk image there was made in this run, so it is still
   to be partitioned and formatted in the machine */
bool madeEmpty(const QString &path);

/* A drive as its part holds it: a map of its settings, empty when the slot
   has none (a floppy drive slot always holds its map, with kind 0 when it
   has no drive) */
QVariantMap readDrive(DriveKind kind, int slot);
void        writeDrive(DriveKind kind, int slot, const QVariantMap &drive);
bool        hasDrive(DriveKind kind, const QVariantMap &drive);
/* The settings of a drive that go into the running machine at once, as
   the old dialog did a CD drive's EDC/ECC check; none for other kinds */
QStringList liveSettings(DriveKind kind);
/* Writes just those into the running machine */
void writeLiveSettings(DriveKind kind, int slot, const QVariantMap &drive);

/* The board's index in the draft */
int boardOf(const parts::Draft &draft);
/* Whether the board lets the floppy drives be chosen; some have fixed
   drives or none */
bool floppiesFree(const parts::Draft &draft);
/* A floppy drive as the board allows it, closest to the one wished for */
QVariantMap fitFloppy(const parts::Draft &draft, int slot, const QVariantMap &wish);

/* What a drive's row says: "C: Hard disk", "win98.vhd · 8 GB · IDE 0:0" */
QString driveLabel(DriveKind kind, int slot, const parts::Draft &draft);
QString driveSummary(DriveKind kind, const QVariantMap &drive);

/* A drive's file as a full path: relative ones are in the machine's folder */
QString fullPath(const QString &path);

/* Change… for a drive */
Form *driveForm(Host &host, DriveKind kind, int slot);
/* Add a drive: Hard disk from a file… first, then the kind, then as
   Change… */
Form *addDriveForm(Host &host);
/* Add a drive with a hard disk image there already picked: the new hard
   disk read from it, on the first free channel */
Form *addHardDiskForm(Host &host, const QString &file);
/* Make a copy of a disk image */
Form *copyImageForm(Host &host, const QString &path);

}

#endif
