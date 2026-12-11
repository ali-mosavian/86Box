/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of OpenGLScreenPipeline: a GuestScreen in a Qt Quick
 *          window drawn with OpenGL, its picture drawn through the
 *          machine's screen effects. They skip without OpenGL 3, and on
 *          the offscreen platform, where Qt Quick draws in software: run
 *          them on xcb, under Xvfb where there is no display.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQuickWindow>

#include <memory>

#include "machine_fakes.hpp"
#include "qstring_print.hpp"
#include "qt_openglscreenpipeline.hpp"
#include "qt_quick_guestscreen.hpp"
#include "test_presets.hpp"

namespace {

bool
hasOpenGL3()
{
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    return context.create() && (context.format().majorVersion() >= 3) && context.makeCurrent(&surface);
}

/* A 4 × 2 picture: red on its top row, blue on its bottom one */
class TwoRows : public FrameSource {
public:
    void draw()
    {
        QImage &frame = backFrame({ 4, 2 });
        for (int x = 0; x < 4; x++) {
            frame.setPixel(x, 0, qRgb(255, 0, 0));
            frame.setPixel(x, 1, qRgb(0, 0, 255));
        }
        publish();
    }
};

class OpenGLScreenPipelineTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        if (!hasOpenGL3())
            GTEST_SKIP() << "No OpenGL 3 here";
        ASSERT_TRUE(presets.made());
        store.presets.append({ invert(), QStringLiteral("invert"), QStringLiteral("OpenGL"),
                               { { QStringLiteral("AMOUNT"), QStringLiteral("Amount"), 0, 1, 0.1, 1 } } });
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
        ScreenPipeline::add(QSGRendererInterface::OpenGL, [] { return std::make_unique<OpenGLScreenPipeline>(); });
        window = std::make_unique<QQuickWindow>();
        window->setColor(Qt::black);
        window->resize(80, 40);
        screen = new GuestScreen(window->contentItem());
        screen->setSize({ 80, 40 });
        /* Sharp, so each row keeps its own colour */
        screen->setSmooth(false);
        screen->setSource(&frames);
        screen->setEffects(&effects);
        window->show();
        frames.draw();
        settle();
        /* The offscreen platform draws Qt Quick in software */
        if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::OpenGL)
            GTEST_SKIP() << "Qt Quick does not draw with OpenGL on this platform";
    }

    void TearDown() override
    {
        window.reset();
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Unknown);
    }

    QString invert() const { return presets.path("invert.glslp"); }
    QString broken() const { return presets.path("broken.glslp"); }

    /* The window drawn, and the problems the screen found handed over */
    void settle()
    {
        QCoreApplication::processEvents();
        shot = window->grabWindow();
        QCoreApplication::processEvents();
    }
    unsigned top() const { return shot.pixel(40, 10) & 0xffffff; }
    unsigned bottom() const { return shot.pixel(40, 30) & 0xffffff; }
    QString  problem(int index) const { return effects.effects().at(index).toMap().value("problem").toString(); }

    TestPresets                   presets;
    FakeEffectsStore              store;
    ScreenEffects                 effects { &store };
    TwoRows                       frames;
    std::unique_ptr<QQuickWindow> window;
    GuestScreen                  *screen = nullptr;
    QImage                        shot;
};

}

TEST_F(OpenGLScreenPipelineTest, DrawsThePictureThroughTheEffectsTheRightWayUp)
{
    EXPECT_EQ(top(), 0xff0000u);
    ASSERT_TRUE(effects.add(invert()));
    settle();
    EXPECT_EQ(top(), 0x00ffffu);
    EXPECT_EQ(bottom(), 0xffff00u);
    EXPECT_EQ(problem(0), "");
}

/* Qt Quick's last draw left blending by a text's colour, a clip and a
   colour mask, and the picture came out dark and green */
TEST_F(OpenGLScreenPipelineTest, TheEffectsDrawWhateverStateQtQuickLeft)
{
    QObject::connect(window.get(), &QQuickWindow::beforeSynchronizing, window.get(), [] {
        QOpenGLFunctions *gl = QOpenGLContext::currentContext()->functions();
        gl->glEnable(GL_BLEND);
        gl->glBlendFunc(GL_CONSTANT_COLOR, GL_ONE_MINUS_SRC_COLOR);
        gl->glBlendColor(0, 0.2f, 0.2f, 1);
        gl->glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl->glEnable(GL_SCISSOR_TEST);
        gl->glScissor(0, 0, 1, 1);
    }, Qt::DirectConnection);
    ASSERT_TRUE(effects.add(invert()));
    settle();
    EXPECT_EQ(top(), 0x00ffffu);
    EXPECT_EQ(bottom(), 0xffff00u);
}

TEST_F(OpenGLScreenPipelineTest, WithoutEffectsThePictureIsPlainAgain)
{
    effects.add(invert());
    settle();
    effects.removeAll();
    settle();
    EXPECT_EQ(top(), 0xff0000u);
    EXPECT_EQ(bottom(), 0x0000ffu);
}

TEST_F(OpenGLScreenPipelineTest, AChangedSettingRedrawsThePicture)
{
    effects.add(invert());
    settle();
    effects.setValue("AMOUNT", 0.0);
    settle();
    EXPECT_EQ(top(), 0xff0000u);
    effects.resetValue("AMOUNT");
    settle();
    EXPECT_EQ(top(), 0x00ffffu);
}

TEST_F(OpenGLScreenPipelineTest, AnEffectThatFailsIsLeftOutAndSaysWhy)
{
    effects.add(broken());
    effects.add(invert());
    settle();
    EXPECT_EQ(top(), 0x00ffffu);
    EXPECT_NE(problem(0), "");
    EXPECT_EQ(problem(1), "");
}

TEST_F(OpenGLScreenPipelineTest, AnEffectTriedShowsOnThePicture)
{
    effects.preview(invert());
    settle();
    EXPECT_EQ(top(), 0x00ffffu);
    effects.endPreview();
    settle();
    EXPECT_EQ(top(), 0xff0000u);
}
