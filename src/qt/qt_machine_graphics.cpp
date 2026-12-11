/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          How a machine's Qt Quick windows draw; see
 *          qt_machine_graphics.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_graphics.hpp"
#ifdef Q_OS_MACOS
#    include "qt_machine_metallayer.hpp"
#endif

#include <QCoreApplication>
#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QQuickGraphicsDevice>
#include <QQuickWindow>
#include <QSurfaceFormat>
#if QT_CONFIG(opengl)
#    include <QOpenGLContext>
#endif
#if QT_CONFIG(vulkan)
#    include <QVulkanFunctions>
#    include <QVulkanInstance>
#endif

#include <cstring>
#include <optional>
#include <vector>

extern "C" {
#include <86box/renderdefs.h>
}

namespace {

using MachineGraphics::Api;

/* The API apply asked Qt Quick for */
std::optional<Api> asked;

/* The renderers by their names in the settings; the others are automatic */
constexpr struct {
    const char *name;
    Api         api;
} renderers[] = {
    { RENDERER_NAME_QT_SOFTWARE, QSGRendererInterface::Software },
    { RENDERER_NAME_QT_OPENGL,   QSGRendererInterface::OpenGL   },
    { RENDERER_NAME_QT_OPENGLES, QSGRendererInterface::OpenGL   },
    { RENDERER_NAME_QT_OPENGL3,  QSGRendererInterface::OpenGL   },
    { RENDERER_NAME_QT_VULKAN,   QSGRendererInterface::Vulkan   },
};

/* What Qt Quick draws with here when nothing else is asked for */
constexpr Api platformsOwn =
#if defined Q_OS_WINDOWS
    QSGRendererInterface::Direct3D11;
#elif defined Q_OS_MACOS
    QSGRendererInterface::Metal;
#else
    QSGRendererInterface::OpenGL;
#endif

#if QT_CONFIG(vulkan)
std::vector<VkPhysicalDevice>
physicalDevices(QVulkanInstance *instance)
{
    QVulkanFunctions *vulkan = instance->functions();
    uint32_t          count  = 0;
    vulkan->vkEnumeratePhysicalDevices(instance->vkInstance(), &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vulkan->vkEnumeratePhysicalDevices(instance->vkInstance(), &count, devices.data());
    devices.resize(count);
    return devices;
}

/* Gives each Qt Quick window the GPU, with a Vulkan instance of its own to
   name it in: as its platform window is made, before its scene graph starts
   on the first exposure */
class VulkanDevice final : public QObject {
public:
    VulkanDevice(int index, QObject *parent)
        : QObject(parent)
    {
        /* The newest Vulkan here, as Qt Quick's own instance asks */
        instance.setApiVersion(instance.supportedApiVersion());
        if (instance.create()) {
            const std::vector<VkPhysicalDevice> devices = physicalDevices(&instance);
            if (size_t(index) < devices.size())
                device = devices[size_t(index)];
        }
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (!device || (event->type() != QEvent::PlatformSurface)
            || (static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() != QPlatformSurfaceEvent::SurfaceCreated))
            return false;
        auto *window = qobject_cast<QQuickWindow *>(watched);
        if (window && !window->vulkanInstance()) {
            window->setVulkanInstance(&instance);
            window->setGraphicsDevice(QQuickGraphicsDevice::fromPhysicalDevice(device));
        }
        return false;
    }

private:
    QVulkanInstance  instance;
    VkPhysicalDevice device = VK_NULL_HANDLE;
};
#endif

/* Has Qt send a window's update as soon as it is asked for, instead of
   5 ms later or, on Windows, at Direct3D's vertical blank; a developer's own
   setting stays */
void
sendUpdatesAtOnce()
{
    if (!qEnvironmentVariableIsSet("QT_QPA_UPDATE_IDLE_TIME"))
        qputenv("QT_QPA_UPDATE_IDLE_TIME", "0");
    if (!qEnvironmentVariableIsSet("QT_D3D_NO_VBLANK_THREAD"))
        qputenv("QT_D3D_NO_VBLANK_THREAD", "1");
}
}

QList<Api>
MachineGraphics::candidates(const char *renderer)
{
    QList<Api> apis;
    for (const auto &each : renderers) {
        if (renderer && !std::strcmp(renderer, each.name) && (each.api != platformsOwn))
            apis.append(each.api);
    }
    apis.append(platformsOwn);
    if (!apis.contains(QSGRendererInterface::Software))
        apis.append(QSGRendererInterface::Software);
    return apis;
}

Api
MachineGraphics::choose(const char *renderer, const std::function<bool(Api)> &available)
{
    const QList<Api> apis = candidates(renderer);
    for (const Api api : apis) {
        if (available(api))
            return api;
    }
    return apis.last();
}

MachineGraphics::VSyncOff
MachineGraphics::vsyncOff(Api api, System system)
{
    if (system == System::MacOS) {
        if (api == QSGRendererInterface::Metal)
            return VSyncOff::ByMetalLayer;
        if (api == QSGRendererInterface::Vulkan)
            return VSyncOff::Never;
    }
    return VSyncOff::BySwapInterval;
}

bool
MachineGraphics::canSkipVSync(Api api, System system)
{
    return vsyncOff(api, system) != VSyncOff::Never;
}

int
MachineGraphics::swapInterval(Api api, bool vsync, System system)
{
    return (vsync || (vsyncOff(api, system) != VSyncOff::BySwapInterval)) ? 1 : 0;
}

bool
MachineGraphics::drawsAtOnce(Api api, bool vsync, System system)
{
    return !vsync && (vsyncOff(api, system) == VSyncOff::ByMetalLayer);
}

bool
MachineGraphics::available(Api api)
{
    switch (api) {
        case QSGRendererInterface::OpenGL:
            {
#if QT_CONFIG(opengl)
                QOpenGLContext context;
                return context.create() && drawsWithOpenGL(context.format());
#else
                return false;
#endif
            }
        case QSGRendererInterface::Vulkan:
            {
#if QT_CONFIG(vulkan)
                QVulkanInstance instance;
                return instance.create() && !physicalDevices(&instance).empty();
#else
                return false;
#endif
            }
        default:
            /* Software always; Direct3D 11 and Metal wherever Qt 6 runs */
            return true;
    }
}

bool
MachineGraphics::drawsWithOpenGL(const QSurfaceFormat &context)
{
    return context.majorVersion() >= 2;
}

MachineGraphics::Api
MachineGraphics::current()
{
    return asked.value_or(QQuickWindow::graphicsApi());
}

void
MachineGraphics::apply(Api api, bool vsync, int vulkanDevice)
{
    QQuickWindow::setGraphicsApi(api);
    asked = api;
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setSwapInterval(swapInterval(api, vsync));
    QSurfaceFormat::setDefaultFormat(format);
    if (!vsync && canSkipVSync(api))
        sendUpdatesAtOnce();
#ifdef Q_OS_MACOS
    if (!vsync && (vsyncOff(api) == VSyncOff::ByMetalLayer))
        MetalLayer::showFramesAtOnce();
#endif
#if QT_CONFIG(vulkan)
    if ((api == QSGRendererInterface::Vulkan) && (vulkanDevice >= 0))
        QCoreApplication::instance()->installEventFilter(new VulkanDevice(vulkanDevice, QCoreApplication::instance()));
#else
    Q_UNUSED(vulkanDevice);
#endif
}
