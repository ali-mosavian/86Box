/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Headless Linux OpenGL through an EGL device.
 */
#include "gfx3d_gl.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <mutex>
#include <string_view>
#include <vector>

namespace Gfx3D {
namespace HostGL {

namespace {

std::mutex display_mutex;
EGLDisplay display = EGL_NO_DISPLAY;
unsigned   contexts;

EGLContext
CreateContext(EGLDisplay candidate)
{
    const EGLint config_attributes[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_NONE
    };
    const EGLint context_attributes[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 2,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
        EGL_NONE
    };
    EGLConfig config;
    EGLint    count = 0;
    if (!eglChooseConfig(candidate, config_attributes, &config, 1, &count) || !count)
        return EGL_NO_CONTEXT;
    return eglCreateContext(candidate, config, EGL_NO_CONTEXT, context_attributes);
}

} // namespace

Context
Create(std::string &error)
{
    std::lock_guard guard(display_mutex);
    if (!eglBindAPI(EGL_OPENGL_API)) {
        error = "EGL could not select desktop OpenGL";
        return nullptr;
    }
    if (display != EGL_NO_DISPLAY) {
        const EGLContext context = CreateContext(display);
        if (context != EGL_NO_CONTEXT)
            ++contexts;
        else
            error = "EGL could not create an OpenGL 3.2 core context";
        return context;
    }

    const auto query_devices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(
        eglGetProcAddress("eglQueryDevicesEXT"));
    const auto query_device = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(
        eglGetProcAddress("eglQueryDeviceStringEXT"));
    EGLint count = 0;
    if (!query_devices || !query_device || !query_devices(0, nullptr, &count) || count == 0) {
        error = "EGL device enumeration is unavailable";
        return nullptr;
    }

    std::vector<EGLDeviceEXT> devices(count);
    if (!query_devices(count, devices.data(), &count)) {
        error = "EGL could not enumerate rendering devices";
        return nullptr;
    }
    devices.resize(count);
    for (const EGLDeviceEXT device : devices) {
        const char *extensions = query_device(device, EGL_EXTENSIONS);
        if (!extensions || std::string_view(extensions).find("EGL_MESA_device_software") != std::string_view::npos)
            continue;
        const EGLDisplay candidate = eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, nullptr);
        if (candidate == EGL_NO_DISPLAY || !eglInitialize(candidate, nullptr, nullptr))
            continue;
        const EGLContext context = CreateContext(candidate);
        if (context != EGL_NO_CONTEXT &&
            eglMakeCurrent(candidate, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
            eglMakeCurrent(candidate, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            display = candidate;
            contexts = 1;
            return context;
        }
        if (context != EGL_NO_CONTEXT)
            eglDestroyContext(candidate, context);
        eglTerminate(candidate);
    }
    error = "EGL found no hardware device with offscreen OpenGL 3.2";
    return nullptr;
}

void
Destroy(Context context)
{
    if (!context)
        return;
    std::lock_guard guard(display_mutex);
    eglDestroyContext(display, context);
    if (--contexts == 0) {
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
    }
}

Context
Current()
{
    return eglGetCurrentContext();
}

bool
MakeCurrent(Context context)
{
    std::lock_guard guard(display_mutex);
    return eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context) == EGL_TRUE;
}

void *
ProcAddress(const char *name)
{
    return reinterpret_cast<void *>(eglGetProcAddress(name));
}

} // namespace HostGL
} // namespace Gfx3D
