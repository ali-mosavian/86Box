/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the check for a newer version: reading the release
 *          and build feeds, comparing versions, and a whole check over
 *          feeds served from the disk.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_about_updates.hpp"

#include <QFile>
#include <QGuiApplication>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

/* The setting the emulator keeps in 86box.c, which the module reads */
extern "C" {
int color_scheme = 0;
}

namespace {

const QByteArray releases = R"([
    { "name": "Beigebox 1.1 draft", "tag_name": "v1.2", "draft": true, "body": "Not yet" },
    { "name": "Beigebox 1.1", "tag_name": "v1.1", "html_url": "https://example.org/1.1", "body": "## New\n* Previews" },
    { "name": "Beigebox 1.0", "tag_name": "v1.0", "html_url": "https://example.org/1.0", "body": "First" }
])";

const QByteArray builds = R"({ "builds": [
    { "number": 4130, "result": "FAILURE", "changeSets": [] },
    { "number": 4129, "result": "SUCCESS", "changeSets": [ { "items": [ { "msg": "Tape drives in the strip" } ] } ] },
    { "number": 4128, "result": "SUCCESS", "changeSets": [ { "items": [ { "msg": "CD audio keeps playing" }, { "msg": "Two setups" } ] } ] },
    { "number": 4127, "result": "SUCCESS", "changeSets": [ { "items": [ { "msg": "Already here" } ] } ] }
]})";

class UpdatesTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(folder.isValid()); }

    /* A feed in a file, by its address */
    QUrl serve(const QString &name, const QByteArray &json)
    {
        QFile file(folder.filePath(name));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(json);
        return QUrl::fromLocalFile(file.fileName());
    }

    /* Checks and waits until the check is done */
    static void checkAndWait(AppUpdates &updates)
    {
        updates.check();
        EXPECT_TRUE(QTest::qWaitFor([&updates] { return updates.state() != Updates::Checking; }, 10000));
    }

    QTemporaryDir folder;
};

}

/* The newest release is the first that is no draft, its tag without the v */
TEST(UpdateFeed, ReadsTheNewestRelease)
{
    const auto newest = UpdateFeed::newestRelease(releases);
    ASSERT_TRUE(newest.has_value());
    EXPECT_EQ(newest->version, QStringLiteral("1.1"));
    EXPECT_EQ(newest->notes, QStringLiteral("## New\n* Previews"));
    EXPECT_FALSE(UpdateFeed::newestRelease("{}").has_value());
}

/* The newest successful build, with the changes of every build after ours */
TEST(UpdateFeed, ReadsTheBuildsAfterOurs)
{
    const auto newest = UpdateFeed::newestBuild(builds, 4127);
    ASSERT_TRUE(newest.has_value());
    EXPECT_EQ(newest->version, QStringLiteral("4129"));
    EXPECT_TRUE(newest->notes.contains(QStringLiteral("* Tape drives in the strip")));
    EXPECT_TRUE(newest->notes.contains(QStringLiteral("* Two setups")));
    EXPECT_FALSE(newest->notes.contains(QStringLiteral("Already here")));
    EXPECT_FALSE(UpdateFeed::newestBuild(builds, 4129).has_value());
}

TEST(UpdateFeed, ComparesVersionsPartByPart)
{
    EXPECT_LT(UpdateFeed::compareVersions(QStringLiteral("4.2"), QStringLiteral("4.2.1")), 0);
    EXPECT_EQ(UpdateFeed::compareVersions(QStringLiteral("4.2.0"), QStringLiteral("4.2")), 0);
    EXPECT_GT(UpdateFeed::compareVersions(QStringLiteral("4.10"), QStringLiteral("4.9")), 0);
}

/* A check finds the newer release; skipping it is kept for later checks */
TEST_F(UpdatesTest, ACheckFindsANewerReleaseAndRemembersASkip)
{
    QSettings  settings(folder.filePath(QStringLiteral("manager.ini")), QSettings::IniFormat);
    AppUpdates updates(QStringLiteral("1.0.2"), false, serve(QStringLiteral("releases.json"), releases), QUrl(), &settings);
    QSignalSpy changed(&updates, &Updates::changed);

    checkAndWait(updates);
    EXPECT_EQ(updates.state(), Updates::Available);
    EXPECT_EQ(updates.latest(), QStringLiteral("1.1"));
    EXPECT_FALSE(updates.skipped());
    EXPECT_GE(changed.count(), 2);

    updates.skip();
    EXPECT_TRUE(updates.skipped());

    AppUpdates later(QStringLiteral("1.0.2"), false, serve(QStringLiteral("releases.json"), releases), QUrl(), &settings);
    checkAndWait(later);
    EXPECT_EQ(later.state(), Updates::Available);
    EXPECT_TRUE(later.skipped());
}

/* The newest version running is up to date; a feed that is none fails */
TEST_F(UpdatesTest, ACheckSaysWhenThereIsNothingNewer)
{
    AppUpdates current(QStringLiteral("1.1"), false, serve(QStringLiteral("releases.json"), releases), QUrl(), nullptr);
    checkAndWait(current);
    EXPECT_EQ(current.state(), Updates::UpToDate);

    AppUpdates broken(QStringLiteral("1.0"), false, serve(QStringLiteral("broken.json"), "<html>"), QUrl(), nullptr);
    checkAndWait(broken);
    EXPECT_EQ(broken.state(), Updates::Failed);
    EXPECT_FALSE(broken.error().isEmpty());

    AppUpdates gone(QStringLiteral("1.0"), false, QUrl::fromLocalFile(folder.filePath(QStringLiteral("none.json"))), QUrl(), nullptr);
    checkAndWait(gone);
    EXPECT_EQ(gone.state(), Updates::Failed);
}

/* Weekly checks wait a week after the last one */
TEST_F(UpdatesTest, WeeklyChecksWaitAWeek)
{
    QSettings  settings(folder.filePath(QStringLiteral("manager.ini")), QSettings::IniFormat);
    AppUpdates updates(QStringLiteral("4127"), true, serve(QStringLiteral("builds.json"), builds), QUrl(), &settings);

    updates.checkAtStart(0);
    EXPECT_EQ(updates.state(), Updates::Idle);

    settings.setValue(QStringLiteral("last_update_check"), QDateTime::currentDateTimeUtc().addDays(-2));
    updates.checkAtStart(2);
    EXPECT_EQ(updates.state(), Updates::Idle);

    settings.setValue(QStringLiteral("last_update_check"), QDateTime::currentDateTimeUtc().addDays(-8));
    updates.checkAtStart(2);
    EXPECT_TRUE(QTest::qWaitFor([&updates] { return updates.state() != Updates::Checking; }, 10000));
    EXPECT_EQ(updates.state(), Updates::Available);
    EXPECT_EQ(updates.latest(), QStringLiteral("4129"));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
