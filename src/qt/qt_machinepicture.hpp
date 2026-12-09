/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachinePicture, a machine's picture in the Library as files in
 *          its folder, apart from its screenshots: the one Beigebox took by
 *          itself and the one the user chose. The running machine writes
 *          them; the Library reads them and changes which one shows.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINEPICTURE_HPP
#define QT_MACHINEPICTURE_HPP

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QString>

/* A chosen picture shows; without one, the last picture taken. A chosen one
   is never replaced by a picture taken, and once it goes the last one taken
   shows again. Folders are the machines' own. */
namespace MachinePicture {

enum Kind {
    None,
    /* Beigebox took it by itself */
    Taken,
    /* The user chose it, so Beigebox does not replace it */
    Chosen,
};

/* The picture that shows for a machine, and when it was taken or chosen */
struct Shown {
    Kind      kind = None;
    QString   file;
    QDateTime time;
};

Shown shown(const QString &folder);

/* Saves a picture taken by itself, as the newest one taken */
bool saveTaken(const QString &folder, const QImage &picture);
/* Makes a picture the chosen one. Answers the chosen one before, empty for
   none, for restore(); null for a picture or folder that failed. */
QByteArray choose(const QString &folder, const QImage &picture);
/* The same, with a picture file, such as a screenshot */
QByteArray chooseFile(const QString &folder, const QString &file);
/* Puts back the chosen picture choose() answered: none for empty */
bool restore(const QString &folder, const QByteArray &chosen);
/* Keeps the picture taken: it becomes the chosen one */
bool keep(const QString &folder);
/* Beigebox takes the picture by itself again: the chosen one goes, and the
   last one taken shows until the next */
bool release(const QString &folder);

}

#endif
