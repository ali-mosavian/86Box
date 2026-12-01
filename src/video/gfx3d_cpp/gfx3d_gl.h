/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Host OpenGL for the Gfx3D renderer: the platform's GL headers and
 *          an offscreen context, current on the thread that draws. Each
 *          platform implements HostGL in a file of its own.
 */
#ifndef GFX3D_GL_H
#define GFX3D_GL_H

#include <string>

#ifdef __APPLE__
#    define GL_SILENCE_DEPRECATION
#    include <OpenGL/gl3.h>
#elif defined(__linux__)
#    include <GL/glcorearb.h>
#endif

#ifndef APIENTRY
#    define APIENTRY
#endif

namespace Gfx3D {
namespace HostGL {

/* A native context; null is none. */
typedef void *Context;

/* An offscreen OpenGL 3.2 core context, not made current; null with error set when there is none. */
Context Create(std::string &error);
void    Destroy(Context context);
/* The context current on the calling thread. */
Context Current();
bool    MakeCurrent(Context context);
void   *ProcAddress(const char *name);

} // namespace HostGL
} // namespace Gfx3D

#endif
