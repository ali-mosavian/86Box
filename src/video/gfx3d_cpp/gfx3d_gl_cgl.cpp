/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Host OpenGL on macOS: a CGL context needs no window.
 */
#include "gfx3d_gl.h"

#include <dlfcn.h>

#include <OpenGL/OpenGL.h>

namespace Gfx3D {
namespace HostGL {

Context
Create(std::string &error)
{
    const CGLPixelFormatAttribute attributes[] = {
        kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute) kCGLOGLPVersion_3_2_Core,
        kCGLPFAAccelerated,
        kCGLPFAAllowOfflineRenderers,
        (CGLPixelFormatAttribute) 0
    };
    CGLPixelFormatObj format  = nullptr;
    CGLContextObj     context = nullptr;
    GLint             count   = 0;
    CGLError          err     = CGLChoosePixelFormat(attributes, &format, &count);

    if (err == kCGLNoError && format) {
        err = CGLCreateContext(format, nullptr, &context);
        CGLReleasePixelFormat(format);
    }
    if (err != kCGLNoError || !context) {
        error = CGLErrorString(err);
        return nullptr;
    }
    return context;
}

void
Destroy(Context context)
{
    if (context)
        CGLReleaseContext((CGLContextObj) context);
}

Context
Current()
{
    return CGLGetCurrentContext();
}

bool
MakeCurrent(Context context)
{
    return CGLSetCurrentContext((CGLContextObj) context) == kCGLNoError;
}

void *
ProcAddress(const char *name)
{
    return dlsym(RTLD_DEFAULT, name);
}

} // namespace HostGL
} // namespace Gfx3D
