/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachinePicture: a machine's picture files, picture.png taken by
 *          itself and picture-chosen.png the user chose, each written
 *          whole so a reader never sees half of one.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machinepicture.hpp"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace MachinePicture {

namespace {

    QString takenFile(const QString &folder)
    {
        return QDir(folder).filePath(QStringLiteral("picture.png"));
    }

    QString chosenFile(const QString &folder)
    {
        return QDir(folder).filePath(QStringLiteral("picture-chosen.png"));
    }

    /* Writes the file whole, or leaves it as it was */
    bool write(const QString &file, const QByteArray &bytes)
    {
        QSaveFile saved(file);
        return saved.open(QIODevice::WriteOnly) && (saved.write(bytes) == bytes.size()) && saved.commit();
    }

    QByteArray png(const QImage &picture)
    {
        QByteArray bytes;
        QBuffer    buffer(&bytes);
        if (picture.isNull() || !buffer.open(QIODevice::WriteOnly) || !picture.save(&buffer, "png"))
            return {};
        return bytes;
    }

    /* What a file holds: empty for none, null when it can't be read */
    QByteArray read(const QString &file)
    {
        if (!QFile::exists(file))
            return QByteArray("");
        QFile in(file);
        return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
    }

    /* Chooses the picture's bytes; answers what was chosen before */
    QByteArray chooseBytes(const QString &folder, const QByteArray &bytes)
    {
        const QByteArray before = read(chosenFile(folder));
        if (bytes.isEmpty() || before.isNull() || !write(chosenFile(folder), bytes))
            return {};
        return before;
    }

}

Shown
shown(const QString &folder)
{
    for (const auto &[kind, file] : {
             std::pair { Chosen, chosenFile(folder) },
              std::pair { Taken,  takenFile(folder)  }
    }) {
        const QFileInfo info(file);
        if (info.exists())
            return { kind, info.absoluteFilePath(), info.lastModified() };
    }
    return {};
}

bool
saveTaken(const QString &folder, const QImage &picture)
{
    const QByteArray bytes = png(picture);
    return !bytes.isEmpty() && write(takenFile(folder), bytes);
}

QByteArray
choose(const QString &folder, const QImage &picture)
{
    return chooseBytes(folder, png(picture));
}

QByteArray
chooseFile(const QString &folder, const QString &file)
{
    return choose(folder, QImage(file));
}

bool
restore(const QString &folder, const QByteArray &chosen)
{
    if (chosen.isEmpty())
        return !QFile::exists(chosenFile(folder)) || QFile::remove(chosenFile(folder));
    return write(chosenFile(folder), chosen);
}

bool
keep(const QString &folder)
{
    const QByteArray taken = read(takenFile(folder));
    return !taken.isEmpty() && write(chosenFile(folder), taken);
}

bool
release(const QString &folder)
{
    return restore(folder, QByteArray(""));
}

}
