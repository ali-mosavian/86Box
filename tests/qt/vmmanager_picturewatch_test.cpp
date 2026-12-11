/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of PictureWatch: the Library hears when a machine's
 *          picture or screenshots change in its folder.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_vmmanager_picturewatch.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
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

void
writeFile(const QString &file)
{
    QFile out(file);
    out.open(QIODevice::WriteOnly);
    out.write("picture");
}

}

/* A picture written in a machine's folder names that machine's folder */
TEST(PictureWatch, APictureWrittenNamesItsMachine)
{
    needLoop();
    QTemporaryDir root;
    QDir(root.path()).mkpath("a");
    QDir(root.path()).mkpath("b");
    PictureWatch watch;
    watch.watch({ root.filePath("a"), root.filePath("b") });
    QSignalSpy changed(&watch, &PictureWatch::changed);

    writeFile(root.filePath("b/picture.png"));
    ASSERT_TRUE(changed.wait(5000));
    EXPECT_EQ(changed.first().first().toString(), root.filePath("b"));
}

/* Screenshots saved in a screenshots folder made after the watch began
   name the machine too */
TEST(PictureWatch, AScreenshotsFolderMadeLaterIsWatched)
{
    needLoop();
    QTemporaryDir root;
    QDir(root.path()).mkpath("a");
    PictureWatch watch;
    watch.watch({ root.filePath("a") });
    QSignalSpy changed(&watch, &PictureWatch::changed);

    QDir(root.path()).mkpath("a/screenshots");
    ASSERT_TRUE(changed.wait(5000));
    changed.clear();
    writeFile(root.filePath("a/screenshots/Monitor_1_one.png"));
    ASSERT_TRUE(changed.wait(5000));
    EXPECT_EQ(changed.first().first().toString(), root.filePath("a"));
}

/* A machine no longer watched is not named */
TEST(PictureWatch, AFolderNoLongerWatchedIsQuiet)
{
    needLoop();
    QTemporaryDir root;
    QDir(root.path()).mkpath("a");
    QDir(root.path()).mkpath("b");
    PictureWatch watch;
    watch.watch({ root.filePath("a"), root.filePath("b") });
    watch.watch({ root.filePath("b") });
    QSignalSpy changed(&watch, &PictureWatch::changed);

    writeFile(root.filePath("a/picture.png"));
    writeFile(root.filePath("b/picture.png"));
    ASSERT_TRUE(changed.wait(5000));
    for (const auto &said : changed)
        EXPECT_EQ(said.first().toString(), root.filePath("b"));
}
