/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a machine's picture in the Library: when its screen
 *          has settled (ScreenSettle, fed events and times), and the
 *          picture's files in its folder (MachinePicture).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_settle.hpp"
#include "qt_machinepicture.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

namespace {

/* A picture of one colour, or with a dot of another */
QImage
screen(QColor colour, bool dot = false, QSize size = QSize(64, 48))
{
    QImage picture(size, QImage::Format_RGB32);
    picture.fill(colour);
    if (dot)
        picture.setPixel(10, 10, qRgb(255, 255, 255));
    return picture;
}

/* A machine that started at 0, showed its firmware's text, and changed the
   screen mode at 3 s as the system took over, showing a picture */
ScreenSettle
takenOver()
{
    ScreenSettle settle;
    settle.start(0);
    settle.pictureChanged(1000, false);
    settle.modeChanged(3000);
    settle.pictureChanged(3000, false);
    return settle;
}

/* The verdict at each time, in order */
std::vector<ScreenSettle::Verdict>
verdicts(ScreenSettle &settle, std::initializer_list<qint64> times)
{
    std::vector<ScreenSettle::Verdict> said;
    for (const qint64 now : times)
        said.push_back(settle.check(now));
    return said;
}

using V = ScreenSettle::Verdict;

}

/* Once the system took over, five seconds still with the drives quiet
   settle the screen, once */
TEST(ScreenSettle, StillAfterTheSystemTookOverSettles)
{
    ScreenSettle settle = takenOver();
    EXPECT_EQ(verdicts(settle, { 4000, 7999, 8000, 9000 }), (std::vector<V> { V::Waiting, V::Waiting, V::Settled, V::Waiting }));
}

/* The firmware's own screen is never taken, however still: nothing comes
   before the first mode change past it */
TEST(ScreenSettle, TheFirmwaresScreenIsNeverTaken)
{
    ScreenSettle settle;
    settle.start(0);
    settle.pictureChanged(500, false);
    EXPECT_EQ(verdicts(settle, { 10000, 200000 }), (std::vector<V> { V::Waiting, V::Waiting }));
}

/* A mode change before any picture showed, as the video card's at power
   on, is still the firmware's */
TEST(ScreenSettle, AModeChangeBeforeAnyPictureIsTheFirmwares)
{
    ScreenSettle settle;
    settle.start(0);
    settle.modeChanged(100);
    settle.pictureChanged(200, false);
    EXPECT_EQ(settle.check(10000), V::Waiting);
    settle.modeChanged(11000);
    EXPECT_EQ(settle.check(16000), V::Settled);
}

/* A change of the picture, a new mode or a drive in use starts the five
   seconds again */
TEST(ScreenSettle, ChangesAndDrivesStartTheWaitAgain)
{
    ScreenSettle settle = takenOver();
    settle.pictureChanged(6000, false);
    EXPECT_EQ(settle.check(10000), V::Waiting);
    settle.drivesUsed(10500);
    EXPECT_EQ(settle.check(15000), V::Waiting);
    settle.modeChanged(15200);
    EXPECT_EQ(settle.check(20000), V::Waiting);
    EXPECT_EQ(settle.check(20200), V::Settled);
}

/* A blank or black screen is never taken, however long it is still */
TEST(ScreenSettle, ABlankScreenIsNeverTaken)
{
    ScreenSettle settle = takenOver();
    settle.pictureChanged(4000, true);
    EXPECT_EQ(settle.check(30000), V::Waiting);
    settle.pictureChanged(31000, false);
    EXPECT_EQ(settle.check(36000), V::Settled);
}

/* A paused or held machine is not still; it is still again only from when
   it runs */
TEST(ScreenSettle, APausedMachineIsNotStill)
{
    ScreenSettle settle = takenOver();
    settle.setHeld(4000, true);
    EXPECT_EQ(settle.check(20000), V::Waiting);
    settle.setHeld(20000, false);
    EXPECT_EQ(settle.check(24999), V::Waiting);
    EXPECT_EQ(settle.check(25000), V::Settled);
}

/* A machine that never settles, as a game's demo, is waited for two
   minutes of running time from when the system took over, then not again */
TEST(ScreenSettle, NeverStillStopsWaitingAfterTwoMinutes)
{
    ScreenSettle settle = takenOver();
    for (qint64 now = 4000; now < 123000; now += 1000) {
        settle.pictureChanged(now, false);
        ASSERT_EQ(settle.check(now), V::Waiting) << now;
    }
    settle.pictureChanged(123000, false);
    EXPECT_EQ(verdicts(settle, { 123000, 200000 }), (std::vector<V> { V::GaveUp, V::Waiting }));
}

/* Time paused is no time waited */
TEST(ScreenSettle, TimePausedIsNotWaited)
{
    ScreenSettle settle = takenOver();
    settle.setHeld(10000, true);
    settle.setHeld(70000, false);
    for (qint64 now = 70000; now < 183000; now += 1000) {
        settle.pictureChanged(now, false);
        ASSERT_EQ(settle.check(now), V::Waiting) << now;
    }
    EXPECT_EQ(settle.check(183000), V::GaveUp);
}

/* Starting again, as after a hard reset, waits for the system again */
TEST(ScreenSettle, StartingAgainWaitsForTheSystemAgain)
{
    ScreenSettle settle = takenOver();
    EXPECT_EQ(settle.check(8000), V::Settled);
    settle.start(9000);
    settle.pictureChanged(9500, false);
    EXPECT_EQ(settle.check(20000), V::Waiting);
    settle.modeChanged(21000);
    EXPECT_EQ(settle.check(26000), V::Settled);
}

/* Blank is one colour throughout, black or not; one dot is a picture */
TEST(ScreenSettle, BlankIsOneColourThroughout)
{
    EXPECT_TRUE(ScreenSettle::isBlank(QImage()));
    EXPECT_TRUE(ScreenSettle::isBlank(screen(Qt::black)));
    EXPECT_TRUE(ScreenSettle::isBlank(screen(QColor(0, 0, 170))));
    EXPECT_FALSE(ScreenSettle::isBlank(screen(Qt::black, true)));
}

/* With nothing in its folder, a machine has no picture */
TEST(MachinePicture, NoneAtFirst)
{
    QTemporaryDir folder;
    EXPECT_EQ(MachinePicture::shown(folder.path()).kind, MachinePicture::None);
    EXPECT_TRUE(MachinePicture::shown(folder.path()).file.isEmpty());
}

/* A picture taken shows, and a newer one taken replaces it */
TEST(MachinePicture, ThePictureTakenShows)
{
    QTemporaryDir folder;
    ASSERT_TRUE(MachinePicture::saveTaken(folder.path(), screen(Qt::red, true)));
    MachinePicture::Shown shown = MachinePicture::shown(folder.path());
    EXPECT_EQ(shown.kind, MachinePicture::Taken);
    EXPECT_EQ(QImage(shown.file).pixel(0, 0), qRgb(255, 0, 0));
    EXPECT_TRUE(shown.time.isValid());

    ASSERT_TRUE(MachinePicture::saveTaken(folder.path(), screen(Qt::green, true)));
    EXPECT_EQ(QImage(MachinePicture::shown(folder.path()).file).pixel(0, 0), qRgb(0, 255, 0));
}

/* A chosen picture shows and is never replaced by one taken; once it goes,
   the last one taken shows again */
TEST(MachinePicture, AChosenPictureIsNeverReplaced)
{
    QTemporaryDir folder;
    MachinePicture::saveTaken(folder.path(), screen(Qt::red, true));
    EXPECT_TRUE(MachinePicture::choose(folder.path(), screen(Qt::blue, true)).isEmpty());
    MachinePicture::saveTaken(folder.path(), screen(Qt::green, true));

    MachinePicture::Shown shown = MachinePicture::shown(folder.path());
    EXPECT_EQ(shown.kind, MachinePicture::Chosen);
    EXPECT_EQ(QImage(shown.file).pixel(0, 0), qRgb(0, 0, 255));

    ASSERT_TRUE(MachinePicture::release(folder.path()));
    shown = MachinePicture::shown(folder.path());
    EXPECT_EQ(shown.kind, MachinePicture::Taken);
    EXPECT_EQ(QImage(shown.file).pixel(0, 0), qRgb(0, 255, 0));
}

/* Keeping the picture taken makes it the chosen one */
TEST(MachinePicture, KeepingThePictureTakenChoosesIt)
{
    QTemporaryDir folder;
    EXPECT_FALSE(MachinePicture::keep(folder.path()));
    MachinePicture::saveTaken(folder.path(), screen(Qt::red, true));
    ASSERT_TRUE(MachinePicture::keep(folder.path()));
    MachinePicture::saveTaken(folder.path(), screen(Qt::green, true));
    const MachinePicture::Shown shown = MachinePicture::shown(folder.path());
    EXPECT_EQ(shown.kind, MachinePicture::Chosen);
    EXPECT_EQ(QImage(shown.file).pixel(0, 0), qRgb(255, 0, 0));
}

/* Undo puts back what was chosen before, or none */
TEST(MachinePicture, RestorePutsBackTheChoiceBefore)
{
    QTemporaryDir    folder;
    const QByteArray none = MachinePicture::choose(folder.path(), screen(Qt::red, true));
    ASSERT_FALSE(none.isNull());
    const QByteArray red = MachinePicture::choose(folder.path(), screen(Qt::blue, true));
    ASSERT_FALSE(red.isEmpty());

    ASSERT_TRUE(MachinePicture::restore(folder.path(), red));
    EXPECT_EQ(QImage(MachinePicture::shown(folder.path()).file).pixel(0, 0), qRgb(255, 0, 0));
    ASSERT_TRUE(MachinePicture::restore(folder.path(), none));
    EXPECT_EQ(MachinePicture::shown(folder.path()).kind, MachinePicture::None);
}

/* A screenshot chosen is copied: the screenshot stays where it was */
TEST(MachinePicture, AChosenScreenshotStaysInItsFolder)
{
    QTemporaryDir folder;
    QDir(folder.path()).mkdir("screenshots");
    const QString shot = QDir(folder.path()).filePath("screenshots/Monitor_1_one.png");
    screen(Qt::yellow, true).save(shot);

    EXPECT_FALSE(MachinePicture::chooseFile(folder.path(), shot).isNull());
    const MachinePicture::Shown shown = MachinePicture::shown(folder.path());
    EXPECT_EQ(shown.kind, MachinePicture::Chosen);
    EXPECT_NE(shown.file, shot);
    EXPECT_EQ(QImage(shown.file).pixel(0, 0), qRgb(255, 255, 0));
    EXPECT_TRUE(QFile::exists(shot));
    EXPECT_TRUE(MachinePicture::chooseFile(folder.path(), folder.filePath("gone.png")).isNull());
}
