/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: where the shaders' resources go. SDL_gpu
 *          takes a vertex shader's uniforms from set 1, and a fragment
 *          shader's samplers from set 2 and uniforms from set 3; OpenGL
 *          binds them by name.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#if defined(GFX3D_GL)
#    define GFX3D_UNIFORMS       layout(std140)
#    define GFX3D_SAMPLER(index) /* bound by name */
#elif defined(GFX3D_VERTEX)
#    define GFX3D_UNIFORMS       layout(std140, set = 1, binding = 0)
#else
#    define GFX3D_UNIFORMS       layout(std140, set = 3, binding = 0)
#    define GFX3D_SAMPLER(index) layout(set = 2, binding = index)
#endif
