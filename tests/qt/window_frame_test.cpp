/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the merged title bar, TitleBar on a WindowFrame, drawn
 *          offscreen: the frame is chosen by the system and desktop the app
 *          runs on, so the tests pretend one, such as GNOME's.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "quick_test_window.hpp"

#include "qt_quick_windowframe.hpp"

#include <QCursor>
#include <QTest>

using namespace quicktest;

namespace {

FramePolicy::Desktop
desktop(bool appsDrawBars, const char *layout = ":minimize,maximize,close", const char *doubleClick = "toggle-maximize")
{
    FramePolicy::Desktop made;
    made.appsDrawBars      = appsDrawBars;
    made.buttonLayout      = QString::fromLatin1(layout);
    made.doubleClickAction = QString::fromLatin1(doubleClick);
    return made;
}

const QByteArray oneBar = "Window {\n"
                          "    width: 640; height: 240; visible: true\n"
                          "    TitleBar { objectName: \"bar\"; width: parent.width; Label { text: \"Machine name\" } }\n"
                          "}\n";

class WindowFrameTest : public QuickWindowTest {
protected:
    void SetUp() override
    {
        QuickWindowTest::SetUp();
        NativeFrame::readSettingWith([this] { return setting; });
    }

    void TearDown() override
    {
        QuickWindowTest::TearDown();
        NativeFrame::pretend(nullptr, nullptr);
        NativeFrame::readSettingWith({});
    }

    /* A Linux desktop, one whose apps draw their own bars or not */
    void pretend(const FramePolicy::Desktop &desktop)
    {
        const Host::System other = Host::System::Other;
        NativeFrame::pretend(&other, &desktop);
    }

    static QQuickItem *bar(QQuickWindow *window)
    {
        return findItem(window->contentItem(), itemHaving("objectName", QStringLiteral("bar")));
    }

    /* The window buttons Beigebox drew, left to right */
    static QList<QQuickItem *> buttons(QQuickWindow *window)
    {
        QList<QQuickItem *> found = findItems(window->contentItem(), [](const QQuickItem *item) {
            return item->inherits("QQuickAbstractButton") && item->parentItem() && item->parentItem()->inherits("QQuickRow");
        });
        std::sort(found.begin(), found.end(), [](QQuickItem *a, QQuickItem *b) { return a->mapToScene({}).x() < b->mapToScene({}).x(); });
        return found;
    }

    static QStringList names(const QList<QQuickItem *> &items)
    {
        QStringList named;
        for (const QQuickItem *item : items)
            named << item->property("modelData").toString();
        return named;
    }

    int setting = 0;
};

}

/* Where the desktop draws frames the bar sits under the system's title bar,
   as it always did */
TEST_F(WindowFrameTest, UnderTheSystemsFrameTheBarIsAsBefore)
{
    pretend(desktop(false));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);

    EXPECT_FALSE(window->flags() & Qt::FramelessWindowHint);
    EXPECT_FALSE(bar(window)->property("frame").value<WindowFrame *>()->merged());
    EXPECT_EQ(bar(window)->height(), 41);
    EXPECT_TRUE(buttons(window).isEmpty());
    EXPECT_EQ(bar(window)->property("chrome").toReal(), 24);
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* On GNOME the bar is the title bar, with the window buttons the desktop
   names at its right end, and room left for them */
TEST_F(WindowFrameTest, OnGnomeTheBarIsTheTitleBar)
{
    pretend(desktop(true));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);

    EXPECT_TRUE(window->flags() & Qt::FramelessWindowHint);
    const QList<QQuickItem *> drawn = buttons(window);
    EXPECT_EQ(names(drawn), QStringList({ "minimize", "maximize", "close" }));
    ASSERT_EQ(drawn.size(), 3);
    const qreal end = drawn.last()->mapToScene(QPointF(drawn.last()->width(), 0)).x();
    EXPECT_NEAR(end, window->width() - 8, 1);
    /* The row's room ends before the first button */
    EXPECT_GE(bar(window)->property("chrome").toReal(), 12 + 12 + 3 * 24 + 2 * 8);
    EXPECT_TRUE(complaints().isEmpty()) << qPrintable(complaints().join('\n'));
}

/* The buttons go where the desktop's layout puts them, as many as it names */
TEST_F(WindowFrameTest, TheButtonsFollowTheDesktopsLayout)
{
    pretend(desktop(true, "close:"));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);

    const QList<QQuickItem *> drawn = buttons(window);
    ASSERT_EQ(names(drawn), QStringList({ "close" }));
    EXPECT_NEAR(drawn.first()->mapToScene({}).x(), 8, 1);
    /* The name starts after it */
    EXPECT_GT(textItem(window->contentItem(), QStringLiteral("Machine name"))->mapToScene({}).x(), 8 + 24);
}

/* Maximise maximises and then restores; close closes */
TEST_F(WindowFrameTest, TheButtonsDoWhatTheySay)
{
    pretend(desktop(true));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);

    clickItem(window, buttons(window)[1]);
    settle(window);
    EXPECT_TRUE(window->windowStates() & Qt::WindowMaximized);
    clickItem(window, buttons(window)[1]);
    settle(window);
    EXPECT_FALSE(window->windowStates() & Qt::WindowMaximized);

    clickItem(window, buttons(window)[2]);
    EXPECT_FALSE(window->isVisible());
}

/* A window with a largest size, as a machine's that hugs its picture, has
   no maximise, as Qt gives the system's frame none: the button is off and a
   double-click on the bar leaves it be */
TEST_F(WindowFrameTest, AWindowWithALargestSizeDoesNotMaximise)
{
    pretend(desktop(true));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);
    window->setMaximumSize(window->size());
    settle(window);

    EXPECT_FALSE(buttons(window)[1]->isEnabled());
    const QPoint name = textItem(window->contentItem(), QStringLiteral("Machine name"))->mapToScene({ 4, 4 }).toPoint();
    QTest::mouseDClick(window, Qt::LeftButton, {}, name);
    settle(window);
    EXPECT_FALSE(window->windowStates() & Qt::WindowMaximized);

    /* Without the limit, it maximises again */
    window->setMaximumSize(QSize(NativeFrame::unlimited, NativeFrame::unlimited));
    settle(window);
    EXPECT_TRUE(buttons(window)[1]->isEnabled());
    QTest::mouseDClick(window, Qt::LeftButton, {}, name);
    settle(window);
    EXPECT_TRUE(window->windowStates() & Qt::WindowMaximized);
}

/* A double-click on what is not a control does what the desktop says */
TEST_F(WindowFrameTest, ADoubleClickDoesWhatTheDesktopSays)
{
    pretend(desktop(true));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);
    const QPoint name = textItem(window->contentItem(), QStringLiteral("Machine name"))->mapToScene({ 4, 4 }).toPoint();

    QTest::mouseDClick(window, Qt::LeftButton, {}, name);
    settle(window);
    EXPECT_TRUE(window->windowStates() & Qt::WindowMaximized);

    /* Told to do nothing, it does nothing */
    pretend(desktop(true, ":close", "none"));
    QQuickWindow *other = open(oneBar);
    ASSERT_NE(other, nullptr);
    QTest::mouseDClick(other, Qt::LeftButton, {}, name);
    settle(other);
    EXPECT_FALSE(other->windowStates() & Qt::WindowMaximized);
}

/* Without the desktop's frame the window's edges resize it: the pointer
   shows how at each edge and corner */
TEST_F(WindowFrameTest, TheEdgesResize)
{
    pretend(desktop(true));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);

    QTest::mouseMove(window, QPoint(window->width() - 2, 120));
    EXPECT_EQ(window->cursor().shape(), Qt::SizeHorCursor);
    QTest::mouseMove(window, QPoint(320, window->height() - 2));
    EXPECT_EQ(window->cursor().shape(), Qt::SizeVerCursor);
    QTest::mouseMove(window, QPoint(window->width() - 2, window->height() - 2));
    EXPECT_EQ(window->cursor().shape(), Qt::SizeFDiagCursor);
    QTest::mouseMove(window, QPoint(2, window->height() - 2));
    EXPECT_EQ(window->cursor().shape(), Qt::SizeBDiagCursor);
    QTest::mouseMove(window, QPoint(320, 120));
    EXPECT_EQ(window->cursor().shape(), Qt::ArrowCursor);
}

/* The Window frame setting holds for windows opened afterwards: an open
   window keeps the frame it opened with */
TEST_F(WindowFrameTest, TheSettingAppliesToWindowsOpenedAfterwards)
{
    pretend(desktop(true));
    setting             = int(FramePolicy::Choice::System);
    QQuickWindow *first = open(oneBar);
    ASSERT_NE(first, nullptr);
    std::unique_ptr<QObject> kept(window.release());

    setting              = int(FramePolicy::Choice::Merged);
    QQuickWindow *second = open(oneBar);
    ASSERT_NE(second, nullptr);
    EXPECT_TRUE(second->flags() & Qt::FramelessWindowHint);
    EXPECT_FALSE(first->flags() & Qt::FramelessWindowHint);
    EXPECT_TRUE(buttons(first).isEmpty());
}

/* Every bar of a window, such as the Library's and Preferences', shares the
   window's one frame */
TEST_F(WindowFrameTest, EveryBarOfAWindowSharesItsFrame)
{
    pretend(desktop(true));
    QQuickWindow *window = open("Window {\n"
                                "    width: 640; height: 240; visible: true\n"
                                "    TitleBar { width: parent.width; tall: true }\n"
                                "    TitleBar { y: 100; width: parent.width; visible: false }\n"
                                "}\n");
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(window->findChildren<NativeFrame *>(QString(), Qt::FindDirectChildrenOnly).size(), 1);
}

/* An inactive window's bar dims, as the system's title bars do */
TEST_F(WindowFrameTest, AnInactiveWindowsBarDims)
{
    pretend(desktop(true));
    QQuickWindow *window = open(oneBar);
    ASSERT_NE(window, nullptr);
    const QQuickItem *name = textItem(window->contentItem(), QStringLiteral("Machine name"));
    ASSERT_TRUE(QTest::qWaitForWindowActive(window));
    EXPECT_EQ(name->parentItem()->opacity(), 1);

    QWindow other;
    other.show();
    other.requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&other));
    settle(window);
    EXPECT_EQ(name->parentItem()->opacity(), 0.5);
}

namespace {

/* A merged frame whose system takes the mouse to move the window, and never
   says when its button comes up, as macOS and X11 do */
class MovingFrame final : public NativeFrame {
public:
    using NativeFrame::NativeFrame;

    bool merged() const override { return true; }
    bool startMove() override
    {
        moves++;
        return true;
    }

    int moves = 0;
};

}

/* Dragging the bar hands the window to the system to move; the bar lets go
   of the mouse then, so its controls work at the next click */
TEST_F(WindowFrameTest, AMoveLetsGoOfTheBar)
{
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nimport Beigebox.Ui\n" + oneBar, QUrl(QStringLiteral("qrc:/test.qml")));
    auto *made = qobject_cast<QQuickWindow *>(component.beginCreate(engine.rootContext()));
    ASSERT_NE(made, nullptr) << qPrintable(component.errorString());
    auto *frame = new MovingFrame(made);
    component.completeCreate();
    window.reset(made);
    settle(made);

    const QPoint name = textItem(made->contentItem(), QStringLiteral("Machine name"))->mapToScene({ 4, 4 }).toPoint();
    QTest::mousePress(made, Qt::LeftButton, {}, name);
    QTest::mouseMove(made, name + QPoint(30, 0));
    QTest::mouseMove(made, name + QPoint(40, 0));
    QCoreApplication::processEvents();
    EXPECT_EQ(frame->moves, 1);

    const QQuickItem *area = findItem(bar(made), [](const QQuickItem *item) { return item->inherits("QQuickMouseArea"); });
    ASSERT_NE(area, nullptr);
    EXPECT_FALSE(area->property("pressed").toBool());
}
