/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of Downloader, which fetches the ROM set, on files served
 *          from the disk.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_downloader.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

namespace {

/* What a download said, once it was done */
struct Outcome {
    QString completed;
    QString error;
    qint64  received = -1;
};

Outcome
fetch(Downloader &downloader, const QUrl &url, const QString &name)
{
    Outcome    outcome;
    QEventLoop loop;
    QObject::connect(&downloader, &Downloader::downloadCompleted, &loop, [&](const QString &file) {
        outcome.completed = file;
        loop.quit();
    });
    QObject::connect(&downloader, &Downloader::errorOccurred, &loop, [&](const QString &error) {
        outcome.error = error;
        loop.quit();
    });
    QObject::connect(&downloader, &Downloader::progressed, &loop, [&](qint64 received, qint64) {
        outcome.received = received;
    });

    /* A guard, so a download that never says how it went fails the test
       instead of hanging it */
    QTimer::singleShot(10000, &loop, [&] {
        outcome.error = QStringLiteral("no answer");
        loop.quit();
    });

    downloader.download(url, name);
    if (outcome.completed.isEmpty() && outcome.error.isEmpty())
        loop.exec();
    return outcome;
}

class DownloaderTest : public ::testing::Test {
protected:
    static void SetUpTestSuite()
    {
        static int   argc   = 1;
        static char  name[] = "downloader_tests";
        static char *argv[] = { name, nullptr };
        static auto *app    = new QCoreApplication(argc, argv);
        Q_UNUSED(app);
    }

    QString path(const QString &name) const { return folder.filePath(name); }

    QTemporaryDir folder;
};

}

TEST_F(DownloaderTest, WritesTheFileAndSaysHowMuchArrived)
{
    const QByteArray data(300000, 'r');
    QFile            source(path(QStringLiteral("source.bin")));
    ASSERT_TRUE(source.open(QIODevice::WriteOnly));
    source.write(data);
    source.close();

    Downloader    downloader(QDir(folder.path()));
    const Outcome outcome = fetch(downloader, QUrl::fromLocalFile(source.fileName()), QStringLiteral("copy.bin"));

    ASSERT_EQ(outcome.error, QString());
    EXPECT_EQ(outcome.completed, path(QStringLiteral("copy.bin")));
    EXPECT_EQ(outcome.received, data.size());
    QFile copy(outcome.completed);
    ASSERT_TRUE(copy.open(QIODevice::ReadOnly));
    EXPECT_EQ(copy.readAll(), data);
}

TEST_F(DownloaderTest, SaysWhyWhenTheFileCannotBeMade)
{
    Downloader    downloader(QDir(path(QStringLiteral("no such folder"))));
    const Outcome outcome = fetch(downloader, QUrl::fromLocalFile(path(QStringLiteral("anything"))), QStringLiteral("copy.bin"));

    EXPECT_NE(outcome.error, QString());
    EXPECT_NE(outcome.error, QStringLiteral("no answer"));
    EXPECT_EQ(outcome.completed, QString());
}

TEST_F(DownloaderTest, LeavesNoFileWhenTheDownloadFails)
{
    Downloader    downloader(QDir(folder.path()));
    const Outcome outcome = fetch(downloader, QUrl::fromLocalFile(path(QStringLiteral("missing.bin"))), QStringLiteral("copy.bin"));

    EXPECT_NE(outcome.error, QString());
    EXPECT_FALSE(QFile::exists(path(QStringLiteral("copy.bin"))));
}
