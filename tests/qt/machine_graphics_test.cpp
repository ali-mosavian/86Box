/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of how a machine's windows draw by its renderer
 *          settings: the graphics API each renderer asks for, what it
 *          falls back to, and what turns VSync off.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_graphics.hpp"

#include <QSurfaceFormat>

#include <optional>
#include <vector>

using MachineGraphics::Api;

namespace {

/* What the automatic renderer asks for here */
constexpr Api platformsOwn =
#if defined Q_OS_WINDOWS
    QSGRendererInterface::Direct3D11;
#elif defined Q_OS_MACOS
    QSGRendererInterface::Metal;
#else
    QSGRendererInterface::OpenGL;
#endif

bool
every(Api)
{
    return true;
}

/* Qt's settings for when a window's update comes */
const char *const updateWaits[] = { "QT_QPA_UPDATE_IDLE_TIME", "QT_D3D_NO_VBLANK_THREAD" };

/* Puts them back as they were */
class UpdateWaitsKept {
public:
    UpdateWaitsKept()
    {
        for (const char *name : updateWaits)
            kept.push_back(qEnvironmentVariableIsSet(name) ? std::optional<QByteArray>(qgetenv(name)) : std::nullopt);
    }
    ~UpdateWaitsKept()
    {
        for (size_t i = 0; i < kept.size(); ++i) {
            if (kept[i])
                qputenv(updateWaits[i], *kept[i]);
            else
                qunsetenv(updateWaits[i]);
        }
    }

private:
    std::vector<std::optional<QByteArray>> kept;
};
}

TEST(MachineGraphics, EachRendererAsksForItsOwnApi)
{
    EXPECT_EQ(MachineGraphics::choose("qt_software", every), QSGRendererInterface::Software);
    EXPECT_EQ(MachineGraphics::choose("qt_opengl", every), QSGRendererInterface::OpenGL);
    EXPECT_EQ(MachineGraphics::choose("qt_opengl3", every), QSGRendererInterface::OpenGL);
    EXPECT_EQ(MachineGraphics::choose("qt_vulkan", every), QSGRendererInterface::Vulkan);
}

TEST(MachineGraphics, AutomaticIsThisPlatformsOwn)
{
    for (const char *name : { "", "default", "system", "vnc", "unknown" })
        EXPECT_EQ(MachineGraphics::choose(name, every), platformsOwn) << name;
    EXPECT_EQ(MachineGraphics::choose(nullptr, every), platformsOwn);
}

TEST(MachineGraphics, AMissingApiFallsBackToThePlatformsOwnThenSoftware)
{
    EXPECT_EQ(MachineGraphics::candidates("qt_vulkan"), (QList<Api> { QSGRendererInterface::Vulkan, platformsOwn, QSGRendererInterface::Software }));
    EXPECT_EQ(MachineGraphics::choose("qt_vulkan", [](Api api) { return api != QSGRendererInterface::Vulkan; }), platformsOwn);
    const auto softwareAlone = [](Api api) { return api == QSGRendererInterface::Software; };
    EXPECT_EQ(MachineGraphics::choose("qt_vulkan", softwareAlone), QSGRendererInterface::Software);
    EXPECT_EQ(MachineGraphics::choose("", softwareAlone), QSGRendererInterface::Software);
    EXPECT_TRUE(MachineGraphics::available(QSGRendererInterface::Software));
}

/* Windows' own OpenGL 1.1, on a display without a GPU driver, made a
   context that Qt Quick's renderer then crashed in */
TEST(MachineGraphics, OpenGLBeforeTwoIsNotEnough)
{
    for (const auto type : { QSurfaceFormat::OpenGL, QSurfaceFormat::OpenGLES }) {
        QSurfaceFormat context;
        context.setRenderableType(type);
        context.setVersion(1, 1);
        EXPECT_FALSE(MachineGraphics::drawsWithOpenGL(context)) << int(type);
        context.setVersion(2, 0);
        EXPECT_TRUE(MachineGraphics::drawsWithOpenGL(context)) << int(type);
        context.setVersion(4, 6);
        EXPECT_TRUE(MachineGraphics::drawsWithOpenGL(context)) << int(type);
    }
}

/* Each window starts with the swap interval: 1 waits for the display */
TEST(MachineGraphics, VSyncIsTheSwapInterval)
{
    const UpdateWaitsKept kept;
    const QSurfaceFormat  before = QSurfaceFormat::defaultFormat();
    MachineGraphics::apply(QSGRendererInterface::Software, true, -1);
    EXPECT_EQ(QSurfaceFormat::defaultFormat().swapInterval(), 1);
    MachineGraphics::apply(QSGRendererInterface::Software, false, -1);
    EXPECT_EQ(QSurfaceFormat::defaultFormat().swapInterval(), 0);
    QSurfaceFormat::setDefaultFormat(before);
}

/* On macOS, a window drawn with Metal or Vulkan with a swap interval of 0
   drew a few frames and stopped: Qt Quick redraws it on the display's
   refresh alone */
TEST(MachineGraphics, MetalLayersOnMacOSKeepTheSwapInterval)
{
    using MachineGraphics::System;
    for (const Api api : { QSGRendererInterface::Metal, QSGRendererInterface::Vulkan })
        EXPECT_EQ(MachineGraphics::swapInterval(api, false, System::MacOS), 1) << int(api);
    for (const Api api : { QSGRendererInterface::OpenGL, QSGRendererInterface::Software })
        EXPECT_EQ(MachineGraphics::swapInterval(api, false, System::MacOS), 0) << int(api);
    for (const System system : { System::Windows, System::Other }) {
        for (const Api api : { QSGRendererInterface::Vulkan, QSGRendererInterface::OpenGL, QSGRendererInterface::Direct3D11 })
            EXPECT_EQ(MachineGraphics::swapInterval(api, false, system), 0) << int(api);
    }
    EXPECT_EQ(MachineGraphics::swapInterval(QSGRendererInterface::OpenGL, true, System::MacOS), 1);
}

/* On macOS, a Metal window with VSync off still held each frame for the
   display's refresh, up to three of them: about 47 ms from the emulator to
   the screen, against 12 ms when its layer shows them at once */
TEST(MachineGraphics, MetalOnMacOSSkipsVSyncInItsLayer)
{
    using MachineGraphics::System;
    using MachineGraphics::VSyncOff;
    EXPECT_EQ(MachineGraphics::vsyncOff(QSGRendererInterface::Metal, System::MacOS), VSyncOff::ByMetalLayer);
    EXPECT_TRUE(MachineGraphics::canSkipVSync(QSGRendererInterface::Metal, System::MacOS));
    EXPECT_EQ(MachineGraphics::vsyncOff(QSGRendererInterface::Vulkan, System::MacOS), VSyncOff::Never);
    EXPECT_FALSE(MachineGraphics::canSkipVSync(QSGRendererInterface::Vulkan, System::MacOS));
    for (const System system : { System::Windows, System::Other })
        EXPECT_EQ(MachineGraphics::vsyncOff(QSGRendererInterface::Metal, system), VSyncOff::BySwapInterval);
}

/* With VSync off a new frame was still drawn at the window's next update: on
   the display's refresh for a Metal window on macOS, about 7 ms after the
   emulator made it. Only there does the screen send the update itself;
   elsewhere Qt's own comes at once (VSyncOffSendsQtsUpdatesAtOnce), and
   another beside it drew each frame twice. */
TEST(MachineGraphics, OnlyMetalOnMacOSSendsEachFramesUpdateAtOnce)
{
    using MachineGraphics::System;
    EXPECT_TRUE(MachineGraphics::drawsAtOnce(QSGRendererInterface::Metal, false, System::MacOS));
    EXPECT_FALSE(MachineGraphics::drawsAtOnce(QSGRendererInterface::Metal, true, System::MacOS));
    /* Vulkan on macOS always waits for the display */
    EXPECT_FALSE(MachineGraphics::drawsAtOnce(QSGRendererInterface::Vulkan, false, System::MacOS));
    for (const System system : { System::Windows, System::MacOS, System::Other }) {
        EXPECT_FALSE(MachineGraphics::drawsAtOnce(QSGRendererInterface::OpenGL, false, system)) << int(system);
        EXPECT_FALSE(MachineGraphics::drawsAtOnce(QSGRendererInterface::OpenGL, true, system)) << int(system);
    }
}

/* With VSync off, Qt still put each window's update off 5 ms, and on
   Windows until Direct3D's vertical blank */
TEST(MachineGraphics, VSyncOffSendsQtsUpdatesAtOnce)
{
    const UpdateWaitsKept kept;
    const QSurfaceFormat  before = QSurfaceFormat::defaultFormat();
    for (const char *name : updateWaits)
        qunsetenv(name);
    MachineGraphics::apply(QSGRendererInterface::Software, true, -1);
    EXPECT_FALSE(qEnvironmentVariableIsSet("QT_QPA_UPDATE_IDLE_TIME"));
    EXPECT_FALSE(qEnvironmentVariableIsSet("QT_D3D_NO_VBLANK_THREAD"));

    MachineGraphics::apply(QSGRendererInterface::Software, false, -1);
    EXPECT_EQ(qgetenv("QT_QPA_UPDATE_IDLE_TIME"), QByteArray("0"));
    EXPECT_EQ(qgetenv("QT_D3D_NO_VBLANK_THREAD"), QByteArray("1"));

    /* A developer's own setting stays */
    qputenv("QT_QPA_UPDATE_IDLE_TIME", "3");
    MachineGraphics::apply(QSGRendererInterface::Software, false, -1);
    EXPECT_EQ(qgetenv("QT_QPA_UPDATE_IDLE_TIME"), QByteArray("3"));
    QSurfaceFormat::setDefaultFormat(before);
}
