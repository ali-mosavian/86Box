/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of SettingsWatch: the Library hears when a machine's
 *          settings file is written, as by its own process putting an
 *          image in a drive, so its details show what is in each drive.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_vmmanager_settingswatch.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>

namespace {

/* The watch needs an event loop; the other tests of this program none */
void
needLoop()
{
    static int   argc   = 1;
    static char  name[] = "vmmanager_tests";
    static char *argv[] = { name, nullptr };
    static auto *app    = QCoreApplication::instance() ? nullptr : new QCoreApplication(argc, argv);
    Q_UNUSED(app);
}

/* Writes a settings file in place, as the emulator saves one */
void
writeInPlace(const QString &file, const QByteArray &text)
{
    QFile out(file);
    out.open(QIODevice::WriteOnly | QIODevice::Truncate);
    out.write(text);
}

/* Writes a settings file anew and puts it in place, as the Library saves one */
void
writeAnew(const QString &file, const QByteArray &text)
{
    QSaveFile out(file);
    out.open(QIODevice::WriteOnly);
    out.write(text);
    out.commit();
}

/* Two machines' folders with a settings file each */
QStringList
machines(const QTemporaryDir &root)
{
    QStringList files;
    for (const char *name : { "a", "b" }) {
        QDir(root.path()).mkpath(QString::fromLatin1(name));
        files << QDir(root.filePath(QString::fromLatin1(name))).filePath(QStringLiteral("86box.cfg"));
        writeInPlace(files.last(), "[Machine]\n");
    }
    return files;
}

}

/* A machine's own process saving its settings, as when it puts an image in
   a drive, names that settings file, once for the whole save */
TEST(SettingsWatch, AWrittenSettingsFileNamesItself)
{
    needLoop();
    QTemporaryDir     root;
    const QStringList files = machines(root);
    SettingsWatch     watch;
    watch.watch(files);
    QSignalSpy changed(&watch, &SettingsWatch::changed);

    writeInPlace(files.at(1), "[Floppy and CD-ROM drives]\n");
    writeInPlace(files.at(1), "[Floppy and CD-ROM drives]\ncdrom_01_image_path = /discs/win98.iso\n");
    ASSERT_TRUE(changed.wait(5000));
    QCoreApplication::processEvents();
    ASSERT_EQ(changed.size(), 1);
    EXPECT_EQ(changed.first().first().toString(), files.at(1));
}

/* A settings file put in place anew, as the Library saves one, is still
   heard after */
TEST(SettingsWatch, AFileReplacedIsStillWatched)
{
    needLoop();
    QTemporaryDir     root;
    const QStringList files = machines(root);
    SettingsWatch     watch;
    watch.watch(files);
    QSignalSpy changed(&watch, &SettingsWatch::changed);

    writeAnew(files.at(0), "[Machine]\nmachine = ibmpc\n");
    ASSERT_TRUE(changed.wait(5000));
    changed.clear();
    writeInPlace(files.at(0), "[Machine]\nmachine = ibmxt\n");
    ASSERT_TRUE(changed.wait(5000));
    EXPECT_EQ(changed.first().first().toString(), files.at(0));
}

/* A machine no longer watched is not named */
TEST(SettingsWatch, AFileNoLongerWatchedIsQuiet)
{
    needLoop();
    QTemporaryDir     root;
    const QStringList files = machines(root);
    SettingsWatch     watch;
    watch.watch(files);
    watch.watch({ files.at(1) });
    QSignalSpy changed(&watch, &SettingsWatch::changed);

    writeInPlace(files.at(0), "[Machine]\nmachine = ibmxt\n");
    writeInPlace(files.at(1), "[Machine]\nmachine = ibmxt\n");
    ASSERT_TRUE(changed.wait(5000));
    for (const auto &said : changed)
        EXPECT_EQ(said.first().toString(), files.at(1));
}
