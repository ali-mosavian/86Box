/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of UserRomSet getting the ROM set into the user's ROM
 *          folder, from a release and an archive served from the disk.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_userromset.hpp"
#include "write_zip.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>

#include <memory>

extern "C" {
int  portable_mode = 0;
char exe_path[2048] {};

/* The emulator finds the set when the ROM folder has its machines */
int
pc_init_roms(void)
{
    return QDir(UserRomSet::folder()).exists(QStringLiteral("machines"));
}
}

namespace {

class UserRomSetTest : public ::testing::Test {
protected:
    static void SetUpTestSuite()
    {
        static int   argc   = 1;
        static char  name[] = "userromset_tests";
        static char *argv[] = { name, nullptr };
        static auto *app    = new QCoreApplication(argc, argv);
        Q_UNUSED(app);
    }

    /* The user's data, where the ROM folder is, in a new empty folder */
    void SetUp() override
    {
        ASSERT_TRUE(QDir(root.path()).mkpath(QStringLiteral("served")));
        qputenv("XDG_DATA_HOME", QDir(root.path()).filePath(QStringLiteral("data")).toUtf8());
    }

    /* Puts a file where the tests serve their downloads from */
    QUrl serve(const QString &name, const QByteArray &data) const
    {
        QFile file(served(name));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(data);
        return QUrl::fromLocalFile(file.fileName());
    }

    QString served(const QString &name) const { return QDir(root.path()).filePath(QStringLiteral("served/") + name); }

    QUrl serveZip(const QString &name, const std::vector<testzip::Entry> &entries) const
    {
        EXPECT_TRUE(testzip::write(served(name).toStdString(), entries));
        return QUrl::fromLocalFile(served(name));
    }

    /* A ZIP of a ROM set as a release has it: in a folder of its own */
    QUrl serveSet(const QString &name) const
    {
        return serveZip(name, {
                                  { "roms-1.0/machines/a.bin", AE_IFREG, "abc" },
                                  { "roms-1.0/video/b.bin",    AE_IFREG, "de"  },
        });
    }

    /* A release in the JSON of GitHub's releases */
    QUrl serveRelease(const QUrl &zipball, const QList<QUrl> &assets = {}) const
    {
        QJsonArray files;
        for (const auto &asset : assets)
            files.append(QJsonObject {
                { QStringLiteral("browser_download_url"), asset.toString() }
            });
        const QJsonObject release {
            { QStringLiteral("zipball_url"), zipball.toString() },
            { QStringLiteral("assets"),      files              },
        };
        return serve(QStringLiteral("release.json"), QJsonDocument(release).toJson());
    }

    static QString staging() { return UserRomSet::folder() + QStringLiteral("-download"); }

    /* Gets the set and waits for the try to end */
    static RomSet::State get(UserRomSet &set)
    {
        QEventLoop loop;
        QObject::connect(&set, &RomSet::stateChanged, &loop, [&] {
            if ((set.state() == RomSet::Ready) || (set.state() == RomSet::Failed))
                loop.quit();
        });
        /* A guard, so a try that never ends fails the test instead of
           hanging it */
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);

        set.get();
        if ((set.state() != RomSet::Ready) && (set.state() != RomSet::Failed))
            loop.exec();
        return set.state();
    }

    QTemporaryDir root;
};

}

TEST_F(UserRomSetTest, GetsTheSetAndPutsItInTheRomFolder)
{
    UserRomSet set(serveRelease(serveSet(QStringLiteral("set.zip"))));
    EXPECT_EQ(set.state(), RomSet::Missing);

    ASSERT_EQ(get(set), RomSet::Ready) << qPrintable(set.error());
    QFile rom(QDir(UserRomSet::folder()).filePath(QStringLiteral("machines/a.bin")));
    ASSERT_TRUE(rom.open(QIODevice::ReadOnly));
    EXPECT_EQ(rom.readAll(), QByteArray("abc"));
    EXPECT_TRUE(QFile::exists(QDir(UserRomSet::folder()).filePath(QStringLiteral("video/b.bin"))));
    EXPECT_FALSE(QFile::exists(staging()));
}

TEST_F(UserRomSetTest, TakesTheZipTheReleaseCarries)
{
    UserRomSet set(serveRelease(QUrl::fromLocalFile(served(QStringLiteral("missing.zip"))),
                                { QUrl::fromLocalFile(served(QStringLiteral("notes.txt"))), serveSet(QStringLiteral("set.zip")) }));

    EXPECT_EQ(get(set), RomSet::Ready) << qPrintable(set.error());
}

TEST_F(UserRomSetTest, IsReadyWhenTheSetIsThere)
{
    ASSERT_TRUE(QDir().mkpath(QDir(UserRomSet::folder()).filePath(QStringLiteral("machines"))));

    UserRomSet set(serveRelease(serveSet(QStringLiteral("set.zip"))));

    EXPECT_EQ(set.state(), RomSet::Ready);
}

TEST_F(UserRomSetTest, LeavesNoDownloadFolderWhenATryFails)
{
    UserRomSet set(QUrl::fromLocalFile(served(QStringLiteral("no-release.json"))));

    EXPECT_EQ(get(set), RomSet::Failed);
    EXPECT_NE(set.error(), QString());
    EXPECT_FALSE(QFile::exists(staging()));
}

TEST_F(UserRomSetTest, SaysWhenTheDownloadHoldsNoSet)
{
    const std::vector<testzip::Entry> noSet {
        { "readme.txt", AE_IFREG, "no set" }
    };
    UserRomSet set(serveRelease(serveZip(QStringLiteral("other.zip"), noSet)));

    EXPECT_EQ(get(set), RomSet::Failed);
    EXPECT_EQ(set.error(), QStringLiteral("The download holds no ROM set."));
    EXPECT_FALSE(QFile::exists(staging()));
}

TEST_F(UserRomSetTest, LeavesNoDownloadFolderWhenStoppedWhileGetting)
{
    auto set = std::make_unique<UserRomSet>(serveRelease(serveSet(QStringLiteral("set.zip"))));
    set->get();
    ASSERT_EQ(set->state(), RomSet::Getting);
    ASSERT_TRUE(QFile::exists(staging()));

    set.reset();

    EXPECT_FALSE(QFile::exists(staging()));
}
