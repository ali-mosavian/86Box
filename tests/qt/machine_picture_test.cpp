/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a machine's picture in the Library: when its screen
 *          has settled (ScreenSettle, fed events and times), the
 *          picture's files in its folder (MachinePicture), and taking it
 *          from what the machine shows (PictureTaker, on a fake machine
 *          and clock).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_picturetaker.hpp"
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

namespace {

/* A machine as PictureTaker sees it: its screen, whether it is held, its
   drives' use and the clock, each set by the test, which then lets the
   taker look */
struct Watched {
    QImage        frame;
    bool          held   = false;
    quint32       drives = 0;
    qint64        now    = 0;
    QTemporaryDir folder;

    PictureTaker::Sight sight()
    {
        return { [this] { return frame; }, [this] { return held; }, [this] { return drives; }, [this] { return now; } };
    }

    /* The taker looks at each time from now to until, a second apart */
    void run(PictureTaker &taker, qint64 until)
    {
        for (; now <= until; now += 1000)
            taker.look();
        now = until;
    }

    /* The colour of the picture taken, or none */
    QRgb taken() const
    {
        const QImage picture(QDir(folder.path()).filePath("picture.png"));
        return picture.isNull() ? 0 : picture.pixel(0, 0);
    }
};

/* The firmware's text screen, and the system's screen in another mode */
const QImage firmware = screen(Qt::black, true, QSize(720, 400));
const QImage desktop  = screen(QColor(0, 128, 128), true, QSize(640, 480));

/* A machine that shows its firmware, then its system in another mode 3 s
   after it starts */
void
boot(Watched &machine, PictureTaker &taker)
{
    const qint64 start = machine.now;
    machine.frame      = screen(Qt::black, false, QSize(720, 400));
    machine.run(taker, start + 1000);
    machine.frame = firmware;
    machine.run(taker, start + 3000);
    machine.frame = desktop;
    machine.run(taker, start + 3000);
}

}

/* Once the system has finished starting, its screen is the picture taken */
TEST(PictureTaker, TakesTheScreenOnceSettled)
{
    Watched      machine;
    PictureTaker taker(machine.folder.path(), machine.sight());
    boot(machine, taker);
    machine.run(taker, 7000);
    EXPECT_EQ(machine.taken(), 0u);
    machine.run(taker, 8000);
    EXPECT_EQ(machine.taken(), desktop.pixel(0, 0));
}

/* Drives in use and a paused machine put the picture off */
TEST(PictureTaker, BusyDrivesAndPausingPutItOff)
{
    Watched      machine;
    PictureTaker taker(machine.folder.path(), machine.sight());
    boot(machine, taker);
    for (int i = 0; i < 10; i++) {
        machine.drives++;
        machine.run(taker, machine.now + 1000);
    }
    machine.held = true;
    machine.run(taker, machine.now + 20000);
    EXPECT_EQ(machine.taken(), 0u);
    machine.held = false;
    machine.run(taker, machine.now + 5000);
    EXPECT_EQ(machine.taken(), desktop.pixel(0, 0));
}

/* A machine that never settles and had no picture gets the last screen
   that was not blank as it leaves */
TEST(PictureTaker, LeavingWithNoPictureTakesTheLastScreenNotBlank)
{
    Watched      machine;
    PictureTaker taker(machine.folder.path(), machine.sight());
    machine.frame = firmware;
    machine.run(taker, 30000);
    EXPECT_EQ(machine.taken(), 0u);
    machine.frame = screen(Qt::black);
    machine.run(taker, 31000);
    taker.leave();
    EXPECT_EQ(machine.taken(), firmware.pixel(0, 0));
}

/* A machine that had a picture keeps it when it never settles */
TEST(PictureTaker, LeavingKeepsThePictureItHad)
{
    Watched machine;
    MachinePicture::saveTaken(machine.folder.path(), screen(Qt::red, true));
    PictureTaker taker(machine.folder.path(), machine.sight());
    machine.frame = firmware;
    machine.run(taker, 30000);
    taker.leave();
    EXPECT_EQ(machine.taken(), qRgb(255, 0, 0));
}

/* Each start takes it again; nothing more while the machine is used */
TEST(PictureTaker, EachStartTakesItAgain)
{
    Watched      machine;
    PictureTaker taker(machine.folder.path(), machine.sight());
    boot(machine, taker);
    machine.run(taker, 9000);
    const QImage later = screen(Qt::blue, true, QSize(640, 480));
    machine.frame      = later;
    machine.run(taker, 30000);
    EXPECT_EQ(machine.taken(), desktop.pixel(0, 0));

    taker.restart();
    boot(machine, taker);
    machine.frame = later;
    machine.run(taker, machine.now + 6000);
    EXPECT_EQ(machine.taken(), later.pixel(0, 0));
}

/* A window that closes while the machine carries on leaves a picture of
   the last screen, and the one taken once it settles replaces it */
TEST(PictureTaker, AWindowClosingEarlyStillLetsItSettle)
{
    Watched      machine;
    PictureTaker taker(machine.folder.path(), machine.sight());
    boot(machine, taker);
    taker.leave();
    EXPECT_EQ(machine.taken(), desktop.pixel(0, 0));
    const QImage later = screen(Qt::blue, true, QSize(640, 480));
    machine.frame      = later;
    machine.run(taker, machine.now + 5000);
    EXPECT_EQ(machine.taken(), later.pixel(0, 0));
}
