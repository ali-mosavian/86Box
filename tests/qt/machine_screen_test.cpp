/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of how a guest's screen is shown: where ScreenFit puts
 *          the picture, how FrameSource hands frames between threads, and
 *          what GuestScreen draws and passes on, offscreen.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "qstring_print.hpp"
#include "qt_quick_framepace.hpp"
#include "qt_quick_framesource.hpp"
#include "qt_quick_guestinput.hpp"
#include "qt_quick_guestscreen.hpp"
#include "qt_quick_screenfit.hpp"
#include "qt_quick_screenpresents.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickWindow>
#include <QTest>
#include <QThread>
#include <qpa/qplatformwindow.h>

#include <atomic>
#include <memory>
#include <vector>

namespace {

using ScreenFit::place;

}

TEST(ScreenFit, StretchFillsTheRoom)
{
    EXPECT_EQ(place({ 1000, 600 }, { 640, 400 }, ScreenFit::Stretch), QRect(0, 0, 1000, 600));
}

TEST(ScreenFit, ShapeIsTheLargestBoxCentred)
{
    EXPECT_EQ(place({ 1000, 600 }, { 640, 400 }, ScreenFit::Shape, 4.0 / 3.0), QRect(100, 0, 800, 600));
    // The picture's own shape
    EXPECT_EQ(place({ 1000, 600 }, { 640, 400 }, ScreenFit::Shape), QRect(20, 0, 960, 600));
    EXPECT_EQ(place({ 640, 800 }, { 640, 400 }, ScreenFit::Shape), QRect(0, 200, 640, 400));
}

TEST(ScreenFit, WholeScalesByWholeSteps)
{
    EXPECT_EQ(place({ 1000, 700 }, { 320, 200 }, ScreenFit::Whole), QRect(20, 50, 960, 600));
    // Smaller than the picture: a whole fraction of it
    EXPECT_EQ(place({ 300, 300 }, { 640, 480 }, ScreenFit::Whole), QRect(43, 70, 213, 160));
    // In 4:3, the height counts as the width's 4:3 height
    EXPECT_EQ(place({ 1400, 1000 }, { 640, 400 }, ScreenFit::Whole, 4.0 / 3.0), QRect(60, 20, 1280, 960));
}

TEST(ScreenFit, WholeLinesGivesEveryLineTheSameHeight)
{
    EXPECT_EQ(place({ 1400, 1000 }, { 640, 400 }, ScreenFit::WholeLines, 4.0 / 3.0), QRect(166, 100, 1067, 800));
}

TEST(ScreenFit, NativeIsCentredAtItsOwnSize)
{
    EXPECT_EQ(place({ 1000, 600 }, { 640, 400 }, ScreenFit::Native), QRect(180, 100, 640, 400));
    EXPECT_EQ(place({ 1000, 600 }, { 640, 400 }, ScreenFit::Native, 4.0 / 3.0), QRect(180, 60, 640, 480));
    // Larger than the room, it is cut at the edges
    EXPECT_EQ(place({ 640, 480 }, { 800, 600 }, ScreenFit::Native), QRect(-80, -60, 800, 600));
}

TEST(ScreenFit, SnapShowsAPictureAtItsSizeInARoomJustLarger)
{
    EXPECT_EQ(place({ 641, 401 }, { 640, 400 }, ScreenFit::Stretch, 0, 1), QRect(0, 0, 640, 400));
    EXPECT_EQ(place({ 641, 401 }, { 640, 400 }, ScreenFit::Stretch), QRect(0, 0, 641, 401));
    EXPECT_EQ(place({ 643, 400 }, { 640, 400 }, ScreenFit::Stretch, 0, 2), QRect(0, 0, 643, 400));
    EXPECT_EQ(place({ 639, 400 }, { 640, 400 }, ScreenFit::Stretch, 0, 2), QRect(0, 0, 639, 400));
}

/* A picture at a size of its own, such as 2x, keeps it in a larger window,
   centred; a smaller window holds it in that size's shape */
TEST(ScreenFit, ALargestSizeIsKeptCentredInALargerRoom)
{
    EXPECT_EQ(place({ 1920, 1000 }, { 640, 480 }, ScreenFit::Stretch, 0, 0, { 1280, 960 }), QRect(320, 20, 1280, 960));
    EXPECT_EQ(place({ 1000, 600 }, { 640, 480 }, ScreenFit::Stretch, 0, 0, { 1280, 960 }), QRect(100, 0, 800, 600));
    // The fill places the picture in that room
    EXPECT_EQ(place({ 1000, 700 }, { 640, 400 }, ScreenFit::Shape, 1.0, 0, { 800, 600 }), QRect(200, 50, 600, 600));
    // A room just larger than the picture still shows it at its own size
    EXPECT_EQ(place({ 641, 401 }, { 640, 400 }, ScreenFit::Stretch, 0, 1, { 641, 401 }), QRect(0, 0, 640, 400));
}

TEST(ScreenFit, AnEmptySideBecomes256)
{
    EXPECT_EQ(place({ 0, 0 }, { 640, 400 }, ScreenFit::Shape), QRect(0, 0, 256, 256));
}

TEST(ScreenFit, LogicalSizeNeverFallsShort)
{
    EXPECT_EQ(ScreenFit::logicalSize({ 641, 401 }, 1.5), QSize(428, 268));
    EXPECT_EQ(ScreenFit::logicalSize({ 640, 400 }, 2.0), QSize(320, 200));
    EXPECT_EQ(ScreenFit::logicalSize({ 640, 400 }, 1.0), QSize(640, 400));
    EXPECT_EQ(ScreenFit::logicalSize({ 640, 400 }, 0.0), QSize(640, 400));
}

TEST(FrameSource, HasNoFrameAtFirst)
{
    PaintedFrames frames;
    EXPECT_TRUE(frames.frame().isNull());
    EXPECT_TRUE(frames.size().isEmpty());
}

TEST(FrameSource, PublishedFrameIsTheNewest)
{
    PaintedFrames frames;
    int           resized = 0;
    QObject::connect(&frames, &FrameSource::sizeChanged, [&resized] { resized++; });

    frames.draw({ 320, 200 }, qRgb(255, 0, 0));
    frames.draw({ 320, 200 }, qRgb(0, 255, 0));
    EXPECT_EQ(frames.frame().pixel(5, 5), qRgb(0, 255, 0));
    EXPECT_EQ(frames.size(), QSize(320, 200));
    EXPECT_EQ(resized, 1);

    frames.draw({ 640, 480 }, qRgb(0, 0, 255));
    EXPECT_EQ(frames.size(), QSize(640, 480));
    EXPECT_EQ(resized, 2);
}

/* The lag meter follows each frame by its number */
TEST(FrameSource, NumbersFramesAsPublished)
{
    PaintedFrames frames;
    quint64       number = 99;
    frames.frame(&number);
    EXPECT_EQ(number, 0u);
    frames.draw({ 8, 8 }, qRgb(1, 1, 1));
    frames.draw({ 8, 8 }, qRgb(2, 2, 2));
    const QImage frame = frames.frame(&number);
    EXPECT_EQ(number, 2u);
    EXPECT_EQ(frame.pixel(1, 1), qRgb(2, 2, 2));
}

TEST(FrameSource, SaysFrameReadyOnceUntilTaken)
{
    PaintedFrames frames;
    int           ready = 0;
    QObject::connect(&frames, &FrameSource::frameReady, [&ready] { ready++; });

    for (int i = 0; i < 3; i++)
        frames.draw({ 8, 8 }, qRgb(i, i, i));
    EXPECT_EQ(ready, 1);
    frames.frame();
    frames.draw({ 8, 8 }, qRgb(9, 9, 9));
    EXPECT_EQ(ready, 2);
}

TEST(FrameSource, DrawsOverAFrameNobodyHolds)
{
    PaintedFrames frames;
    const uchar  *first = frames.draw({ 64, 64 }, qRgb(1, 1, 1));
    frames.draw({ 64, 64 }, qRgb(2, 2, 2));
    // The first frame is the back one again, and nobody holds it
    EXPECT_EQ(frames.draw({ 64, 64 }, qRgb(3, 3, 3)), first);
}

TEST(FrameSource, NeverDrawsOverAFrameSomeoneHolds)
{
    PaintedFrames frames;
    frames.draw({ 64, 64 }, qRgb(1, 1, 1));
    frames.draw({ 64, 64 }, qRgb(2, 2, 2));
    const QImage held = frames.frame();
    frames.draw({ 64, 64 }, qRgb(3, 3, 3));
    frames.draw({ 64, 64 }, qRgb(4, 4, 4));
    EXPECT_EQ(held.pixel(0, 0), qRgb(2, 2, 2));
    EXPECT_EQ(frames.frame().pixel(0, 0), qRgb(4, 4, 4));
}

TEST(FrameSource, HandsFramesBetweenThreads)
{
    PaintedFrames            frames;
    std::atomic_bool         done { false };
    std::unique_ptr<QThread> producer(QThread::create([&frames, &done] {
        for (int i = 1; i <= 500; i++)
            frames.draw({ 32 + (i % 3) * 16, 32 }, qRgb(i % 256, 0, 0));
        done = true;
    }));
    producer->start();
    while (!done) {
        const QImage frame = frames.frame();
        // A frame is always drawn whole: its first and last pixel agree
        if (!frame.isNull()) {
            ASSERT_EQ(frame.pixel(0, 0), frame.pixel(frame.width() - 1, frame.height() - 1));
        }
    }
    producer->wait();
    EXPECT_EQ(frames.frame().pixel(0, 0), qRgb(500 % 256, 0, 0));
}

TEST(FrameSource, WithNothingShowingItThePictureIsTheFrame)
{
    PaintedFrames frames;
    frames.draw({ 20, 10 }, qRgb(7, 7, 7));
    QImage picture;
    int    tag = 0;
    QObject::connect(&frames, &FrameSource::pictureTaken, [&](const QImage &image, int t) {
        picture = image;
        tag     = t;
    });
    frames.askForPicture(3);
    EXPECT_EQ(picture.size(), QSize(20, 10));
    EXPECT_EQ(tag, 3);
}

class GuestScreenTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        window.setColor(Qt::black);
        window.resize(400, 300);
        screen = new GuestScreen(window.contentItem());
        screen->setSize({ 400, 300 });
        screen->setSource(&frames);
        screen->setInput(&input);
        window.show();
        frames.draw({ 200, 100 }, qRgb(255, 0, 0));
        settle();
    }

    void settle()
    {
        QCoreApplication::processEvents();
        shot = window.grabWindow();
    }

    /* Until the window has no update waiting, as the first frame leaves one */
    bool noUpdateWaiting()
    {
        return QTest::qWaitFor([this] { return !window.handle()->hasPendingUpdateRequest(); }, 1000);
    }

    QQuickWindow  window;
    GuestScreen  *screen = nullptr;
    PaintedFrames frames;
    RecordedInput input;
    QImage        shot;
};

TEST(GuestScreen, ShowsAFirstFrameThatComesAfterItWasDrawnEmpty)
{
    QQuickWindow  window;
    PaintedFrames frames;
    window.resize(200, 100);
    auto *screen = new GuestScreen(window.contentItem());
    screen->setSize({ 200, 100 });
    screen->setSource(&frames);
    window.show();
    QCoreApplication::processEvents();
    window.grabWindow();
    frames.draw({ 100, 50 }, qRgb(0, 0, 255));
    QCoreApplication::processEvents();
    const QImage shot = window.grabWindow();
    EXPECT_EQ(QColor(shot.pixel(100, 50)), QColor(Qt::blue));
}

TEST_F(GuestScreenTest, StretchesTheFrameOverItself)
{
    EXPECT_EQ(screen->pictureRect(), QRectF(0, 0, 400, 300));
    EXPECT_EQ(QColor(shot.pixel(5, 5)), QColor(Qt::red));
    EXPECT_EQ(QColor(shot.pixel(395, 295)), QColor(Qt::red));
}

TEST_F(GuestScreenTest, KeepsTheShapeOnBlack)
{
    screen->setFill(ScreenFit::Shape);
    settle();
    EXPECT_EQ(screen->pictureRect(), QRectF(0, 50, 400, 200));
    EXPECT_EQ(QColor(shot.pixel(200, 25)), QColor(Qt::black));
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::red));
    // The source learns at what size it is shown
    ASSERT_FALSE(frames.shownSizes.isEmpty());
    EXPECT_EQ(frames.shownSizes.last(), QSizeF(400, 200));
}

TEST_F(GuestScreenTest, KeepsItsLargestSizeCentredOnBlack)
{
    screen->setLargest({ 200, 100 });
    settle();
    EXPECT_EQ(screen->pictureRect(), QRectF(100, 100, 200, 100));
    EXPECT_EQ(QColor(shot.pixel(50, 150)), QColor(Qt::black));
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::red));
}

TEST_F(GuestScreenTest, FollowsNewFramesAndSizes)
{
    screen->setFill(ScreenFit::Native);
    frames.draw({ 100, 100 }, qRgb(0, 0, 255));
    settle();
    EXPECT_EQ(screen->pictureRect(), QRectF(150, 100, 100, 100));
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::blue));
    EXPECT_EQ(QColor(shot.pixel(100, 150)), QColor(Qt::black));
}

TEST_F(GuestScreenTest, AnswersForAPictureAsShown)
{
    screen->setFill(ScreenFit::Shape);
    settle();
    QImage picture;
    QObject::connect(&frames, &FrameSource::pictureTaken, [&picture](const QImage &image, int) { picture = image; });
    frames.askForPicture(1);
    EXPECT_EQ(picture.size(), QSize(400, 200));
    EXPECT_EQ(QColor(picture.pixel(10, 10)), QColor(Qt::red));
}

TEST_F(GuestScreenTest, PassesThePointerInPictureTerms)
{
    screen->setFill(ScreenFit::Shape);
    settle();
    QTest::mouseClick(&window, Qt::LeftButton, {}, QPoint(100, 100));
    const GuestPointer *press = input.last(GuestPointer::Press);
    ASSERT_NE(press, nullptr);
    EXPECT_EQ(press->source, &frames);
    EXPECT_EQ(press->button, Qt::LeftButton);
    EXPECT_DOUBLE_EQ(press->position.x(), 0.25);
    EXPECT_DOUBLE_EQ(press->position.y(), 0.25);
    EXPECT_NE(input.last(GuestPointer::Release), nullptr);
}

/* Counts the update requests a window gets */
class UpdateRequests : public QObject {
public:
    explicit UpdateRequests(QWindow *window) { window->installEventFilter(this); }

    int count = 0;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::UpdateRequest)
            count++;
        return false;
    }
};

/* Qt draws an item's change at its window's next update, which with VSync
   off still comes on the display's refresh for a Metal window on macOS; a
   screen drawn at once sends that update now. Sending another one beside it
   drew each frame twice, as the update Qt kept waiting came too. */
TEST_F(GuestScreenTest, SendsTheWindowsUpdateForANewFrameAtOnceWhenAsked)
{
    UpdateRequests requests(&window);
    screen->setDrawsAtOnce(true);
    frames.draw({ 200, 100 }, qRgb(0, 0, 255));
    /* The frame comes, and its update with it */
    QCoreApplication::sendPostedEvents();
    EXPECT_EQ(requests.count, 1);
    EXPECT_FALSE(window.handle()->hasPendingUpdateRequest());
    settle();
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::blue));
}

/* With VSync off, a busy Mac's display showed a Metal window's frames in
   order at each refresh, three or four deep: about 72 ms from the emulator
   to the screen. A frame drawn at the window's own update while the last
   one waited still queued, about 47 ms. A screen drawn at once holds new
   frames while the last one waits, and draws the newest as the screen
   catches up. */
TEST_F(GuestScreenTest, HoldsNewFramesWhileTheLastWaitsForTheScreen)
{
    ASSERT_TRUE(noUpdateWaiting());
    UpdateRequests requests(&window);
    screen->setDrawsAtOnce(true);
    const ScreenPresents::Shown onItsWay = ScreenPresents::of(&window)->drawing();
    frames.draw({ 200, 100 }, qRgb(0, 0, 255));
    QCoreApplication::sendPostedEvents();
    EXPECT_EQ(requests.count, 0);
    EXPECT_FALSE(window.handle()->hasPendingUpdateRequest());
    onItsWay(5000);
    QCoreApplication::sendPostedEvents();
    EXPECT_EQ(requests.count, 1);
    settle();
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::blue));
}

/* Should the system never say the last frame reached the screen, the screen
   would stop changing */
TEST_F(GuestScreenTest, DrawsAHeldFrameAnywayIfTheScreenNeverTells)
{
    ASSERT_TRUE(noUpdateWaiting());
    UpdateRequests requests(&window);
    screen->setDrawsAtOnce(true);
    /* A frame on its way, never told of */
    ScreenPresents::of(&window)->drawing();
    frames.draw({ 200, 100 }, qRgb(0, 0, 255));
    EXPECT_TRUE(QTest::qWaitFor([&] { return requests.count > 0; }, 1000));
    settle();
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::blue));
}

TEST_F(GuestScreenTest, LeavesANewFrameToTheWindowsNextUpdateOtherwise)
{
    UpdateRequests requests(&window);
    frames.draw({ 200, 100 }, qRgb(0, 0, 255));
    QCoreApplication::sendPostedEvents();
    QCoreApplication::sendPostedEvents();
    EXPECT_EQ(requests.count, 0);
    EXPECT_TRUE(window.handle()->hasPendingUpdateRequest());
}

TEST(FramePace, ShowsEachFrameAsItComesWithoutAPace)
{
    FramePace pace;
    pace.shown(1000);
    EXPECT_EQ(pace.wait(1001), 0);
}

TEST(FramePace, WaitsOutTheRestOfAFrameAtItsPace)
{
    FramePace pace;
    pace.setFramesPerSecond(10);
    // The first frame goes at once
    EXPECT_EQ(pace.wait(1000), 0);
    pace.shown(1000);
    EXPECT_EQ(pace.wait(1050), 50);
    EXPECT_EQ(pace.wait(1100), 0);
    EXPECT_EQ(pace.wait(1300), 0);
}

TEST_F(GuestScreenTest, ShowsNewFramesNoMoreOftenThanItsPace)
{
    screen->setFramesPerSecond(2);
    frames.draw({ 200, 100 }, qRgb(0, 0, 255));
    settle();
    // The red one was just shown, so the blue one waits its turn
    EXPECT_EQ(QColor(shot.pixel(200, 150)), QColor(Qt::red));
    EXPECT_TRUE(QTest::qWaitFor(
        [this] {
            settle();
            return QColor(shot.pixel(200, 150)) == QColor(Qt::blue);
        },
        3000));
}

TEST_F(GuestScreenTest, PassesKeysOnceItHasTheKeyboard)
{
    QTest::mouseClick(&window, Qt::LeftButton, {}, QPoint(100, 100));
    EXPECT_TRUE(screen->hasActiveFocus());
    QTest::keyClick(&window, Qt::Key_A);
    EXPECT_EQ(input.keys, QList<int>({ Qt::Key_A, Qt::Key_A }));
    screen->setFocus(false);
    EXPECT_EQ(input.lost, 1);
}
