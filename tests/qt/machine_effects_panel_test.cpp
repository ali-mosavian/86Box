/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Screen effects panel in the machine's window,
 *          offscreen, on a fake machine with effects kept in memory: how
 *          it opens, the list, adding an effect, the settings, the
 *          needs-OpenGL notice and every machine's list.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"

#include <QTest>

using namespace machineui;

namespace {

class ScreenEffectsPanelTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        geom  = FakeEffectsStore::path(0);
        sharp = FakeEffectsStore::path(2);
        machine.effectStore.stored.effects = { { geom, true, {} }, { sharp, true, {} } };
        machine.screenEffects.reload();
        object = create(engine, "MachineWindow {}\n", {
                                                          { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                          { "productName", QStringLiteral("Beigebox")               }
        });
        window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        window->resize(1200, 800);
        window->show();
        /* Escape reaches a popover in the active window */
        window->requestActivate();
        ASSERT_TRUE(QTest::qWaitForWindowActive(window));
        settle(window);
    }

    void TearDown() override
    {
        EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
    }

    QStringList texts()
    {
        settle(window);
        return shownTexts(window);
    }

    void openPanel()
    {
        machine.openScreenEffects();
        settle(window);
    }

    QString geom;
    QString sharp;

    Complaints               collecting;
    FakeMachine              machine;
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
    QQuickWindow            *window = nullptr;
};

}

/* Screen effects… is in More itself, under Pixels, four clicks from an
   effect; the Screen submenu no longer has it */
TEST_F(ScreenEffectsPanelTest, OpensFromMoreUnderPixels)
{
    EXPECT_FALSE(texts().contains("Applied from top to bottom. The picture changes as you go."));
    ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
    settle(window);
    const QQuickItem *pixels  = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("Pixels")));
    const QQuickItem *effects = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Screen effects…")));
    const QQuickItem *shape   = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Keep the 4:3 shape")));
    ASSERT_NE(pixels, nullptr);
    ASSERT_NE(effects, nullptr) << texts().join(", ").toStdString();
    ASSERT_NE(shape, nullptr);
    EXPECT_GT(effects->mapToScene({}).y(), pixels->mapToScene({}).y());
    EXPECT_LT(effects->mapToScene({}).y(), shape->mapToScene({}).y());

    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Screen")));
    ASSERT_TRUE(QTest::qWaitFor([this] { return shownTexts(window).contains("Composite colours…"); }, 1000));
    EXPECT_EQ(shownTexts(window).count("Screen effects…"), 1);
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Screen effects…")));
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Applied from top to bottom. The picture changes as you go.")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("crt-geom"));
    EXPECT_TRUE(shown.contains("2 of 20"));
}

TEST_F(ScreenEffectsPanelTest, ClosesWithItsButtonOrEscape)
{
    openPanel();
    ASSERT_TRUE(clickItem(window, findItem(window->contentItem(), itemWith("QQuickAbstractButton", "objectName", QStringLiteral("closeScreenEffects")))));
    EXPECT_TRUE(gone(window, "Applied from top to bottom. The picture changes as you go."));
    openPanel();
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_TRUE(gone(window, "Applied from top to bottom. The picture changes as you go."));
}

TEST_F(ScreenEffectsPanelTest, TheSelectedEffectShowsItsSettings)
{
    openPanel();
    ASSERT_TRUE(clickText(window, "crt-geom"));
    QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Curvature")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("Scanline strength"));
    EXPECT_TRUE(shown.contains("Arrow keys move one step. Each value keeps to its own range."));
    EXPECT_FALSE(shown.contains("Reset this effect"));

    machine.screenEffects.setValue("CURVATURE", 0.5);
    settle(window);
    EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickTextInput", "text", QStringLiteral("0.50"))), nullptr);
    ASSERT_TRUE(clickText(window, "Reset this effect"));
    EXPECT_TRUE(machine.effectStore.stored.effects.at(0).values.isEmpty());
}

TEST_F(ScreenEffectsPanelTest, AnEffectIsTriedThenAddedFromThePicker)
{
    openPanel();
    ASSERT_TRUE(clickText(window, "Add an effect"));
    QStringList shown = texts();
    EXPECT_TRUE(shown.contains("crt-royale")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("In use"));
    EXPECT_TRUE(shown.contains("CRT"));

    // Down lights the next effect not in use and shows it on the picture
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_Down);
    EXPECT_EQ(machine.screenEffects.previewing(), FakeEffectsStore::path(1));
    EXPECT_TRUE(texts().contains("Previewing"));
    QTest::keyClick(window, Qt::Key_Return);
    settle(window);
    ASSERT_EQ(machine.effectStore.stored.effects.size(), 3);
    EXPECT_EQ(machine.effectStore.stored.effects.at(2).path, FakeEffectsStore::path(1));
    EXPECT_TRUE(texts().contains("3 of 20"));
}

TEST_F(ScreenEffectsPanelTest, EscapePutsBackTheEffectTried)
{
    openPanel();
    ASSERT_TRUE(clickText(window, "Add an effect"));
    settle(window);
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_Down);
    EXPECT_FALSE(machine.screenEffects.previewing().isEmpty());
    QTest::keyClick(window, Qt::Key_Escape);
    settle(window);
    EXPECT_TRUE(machine.screenEffects.previewing().isEmpty());
    EXPECT_EQ(machine.effectStore.stored.effects.size(), 2);
    EXPECT_TRUE(texts().contains("Applied from top to bottom. The picture changes as you go."));
}

TEST_F(ScreenEffectsPanelTest, EffectsAreTurnedOffMovedAndRemoved)
{
    openPanel();
    ASSERT_TRUE(clickItem(window, findItem(window->contentItem(), itemWith("QQuickCheckBox", "objectName", QStringLiteral("use crt-geom")))));
    EXPECT_FALSE(machine.effectStore.stored.effects.at(0).on);
    ASSERT_TRUE(clickItem(window, findItem(window->contentItem(), itemWith("QQuickAbstractButton", "objectName", QStringLiteral("down crt-geom")))));
    EXPECT_EQ(machine.effectStore.stored.effects.at(1).path, geom);
    ASSERT_TRUE(clickItem(window, findItem(window->contentItem(), itemWith("QQuickAbstractButton", "objectName", QStringLiteral("remove crt-geom")))));
    EXPECT_EQ(machine.effectStore.stored.effects.size(), 1);
    ASSERT_TRUE(clickText(window, "Remove all"));
    EXPECT_TRUE(machine.effectStore.stored.effects.isEmpty());
}

TEST_F(ScreenEffectsPanelTest, AnEffectThatNeedsOpenGLSaysSoAndOffersIt)
{
    machine.effectStore.openGL = false;
    machine.screenEffects.reload();
    openPanel();
    QStringList shown = texts();
    EXPECT_TRUE(shown.contains("crt-geom and scanlines-sharp need OpenGL, so they are skipped for now.")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("Needs OpenGL"));
    ASSERT_TRUE(clickText(window, "Draw with OpenGL"));
    EXPECT_TRUE(machine.effectStore.openGLAsked);
    EXPECT_TRUE(texts().contains("OpenGL from this machine's next start."));
}

TEST_F(ScreenEffectsPanelTest, TheListCanBeEveryMachines)
{
    openPanel();
    EXPECT_TRUE(texts().contains("Saved for this machine"));
    ASSERT_TRUE(clickText(window, "Use for every machine"));
    EXPECT_EQ(machine.effectStore.every, QStringList({ geom, sharp }));
    EXPECT_TRUE(texts().contains("Used for every machine"));
}

TEST_F(ScreenEffectsPanelTest, ThePictureGivenToTheEffectsFolds)
{
    openPanel();
    ASSERT_TRUE(clickText(window, "Picture given to the effects"));
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("1× the machine's picture")) << shown.join(", ").toStdString();
    EXPECT_TRUE(shown.contains("Keep the shape"));
}

TEST_F(ScreenEffectsPanelTest, AWindowThatHugsItsPictureMakesRoomForThePanel)
{
    machine.screen()->setWantedSize(QSize(640, 350));
    machine.screen()->setScale(1);
    settle(window);
    const int alone = window->width();
    // The picture keeps its size beside the panel
    openPanel();
    EXPECT_EQ(window->width(), 640 + 360);
    ASSERT_TRUE(clickItem(window, findItem(window->contentItem(), itemWith("QQuickAbstractButton", "objectName", QStringLiteral("closeScreenEffects")))));
    EXPECT_TRUE(gone(window, "Applied from top to bottom. The picture changes as you go."));
    EXPECT_TRUE(QTest::qWaitFor([&] { return window->width() == alone; }, 1000)) << window->width();
}

/* A preset's step is a float, so 0.01 came out as three decimals */
TEST_F(ScreenEffectsPanelTest, AValueShowsAsManyDecimalsAsItsStep)
{
    machine.effectStore.presets.append({ QStringLiteral("/effects/fine.glslp"), QStringLiteral("fine"), QStringLiteral("OpenGL"),
                                         { { QStringLiteral("FINE"), QStringLiteral("Fine"), 0, 1, double(0.01f), 0.1 } } });
    ASSERT_TRUE(machine.screenEffects.add(QStringLiteral("/effects/fine.glslp")));
    machine.screenEffects.setValue("FINE", 0.5);
    openPanel();
    EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickTextInput", "text", QStringLiteral("0.50"))), nullptr);
}

/* Each row took the delegate's index for its own, as 0, so only the first
   moved; the panel scrolls here, as in a short window */
TEST_F(ScreenEffectsPanelTest, ARowIsDraggedByItsGripWhereThePanelScrolls)
{
    window->resize(1200, 360);
    openPanel();
    QQuickItem *grip = findItem(window->contentItem(), itemWith("QQuickItem", "objectName", QStringLiteral("grip scanlines-sharp")));
    ASSERT_NE(grip, nullptr);
    const QPoint from = grip->mapToScene(QPointF(grip->width() / 2, grip->height() / 2)).toPoint();
    QTest::mousePress(window, Qt::LeftButton, {}, from);
    for (int up = 4; up <= 40; up += 4)
        QTest::mouseMove(window, from - QPoint(0, up));
    QTest::mouseRelease(window, Qt::LeftButton, {}, from - QPoint(0, 40));
    settle(window);
    ASSERT_EQ(machine.effectStore.stored.effects.size(), 2);
    EXPECT_EQ(machine.effectStore.stored.effects.at(0).path, FakeEffectsStore::path(2));
}
