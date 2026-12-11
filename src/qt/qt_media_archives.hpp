/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The names of the archives the core mounts as folders, read
 *          from the one list in media_archive.h: the suffixes, the
 *          patterns the file choosers and drops take, and a file's name
 *          without its whole suffix. The device strip and the Hardware
 *          page share them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MEDIA_ARCHIVES_HPP
#define QT_MEDIA_ARCHIVES_HPP

#include <QFileInfo>
#include <QStringList>

#include <86box/media_archive.h>

/* "7z", "zip", ... then "tar.gz" and the rest of the compressed tars */
inline QStringList
archiveSuffixes()
{
    QStringList result;
    for (const char *suffix : { MEDIA_ARCHIVE_EXTENSIONS })
        result.append(QLatin1String(suffix));
    for (const char *compression : { MEDIA_ARCHIVE_TAR_EXTENSIONS })
        result.append(QStringLiteral("tar.") + QLatin1String(compression));
    return result;
}

/* The same as "*.7z" and so on, as file choosers and drops match them */
inline QStringList
archivePatterns()
{
    QStringList result;
    for (const QString &suffix : archiveSuffixes())
        result.append(QStringLiteral("*.") + suffix);
    return result;
}

/* A file's name without its extension: the whole of an archive's, such as
   .tar.gz, else the last one */
inline QString
stemOf(const QString &file)
{
    const QString name    = QFileInfo(file).fileName();
    qsizetype     longest = 0;
    for (const QString &suffix : archiveSuffixes()) {
        if ((suffix.size() > longest) && (name.size() > suffix.size() + 1)
            && name.endsWith(QLatin1Char('.') + suffix, Qt::CaseInsensitive))
            longest = suffix.size();
    }
    return longest ? name.left(name.size() - longest - 1) : QFileInfo(name).completeBaseName();
}

#endif
