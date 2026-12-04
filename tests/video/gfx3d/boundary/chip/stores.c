/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What Gfx3D.Boundary.Chip finds in chip code: the lines that
 *          use a host graphics API and the stores into video memory, and
 *          lines like them that it must not count. Never built.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <SDL3/SDL.h>
#include <string.h>

void
stores(svga_t *svga, uint32_t a, uint32_t m, uint32_t v)
{
    svga->vram[a] = v;
    *(uint16_t *) &svga->vram[a] = v;
    svga->vram[(a + 1) & m] = v;
    svga->vram[((a)) & (m)] = v;
    *(uint16_t *) &svga->vram[((a) << 1) & m] = v;
    svga->vram[a] |= v;
    memcpy(&svga->vram[a], &v, 4);
    v = svga->vram[(a + 1) & m];
    v = svga->vram[((a) << 1) & m];
    svga->changedvram[a >> 12] = v;
    if (svga->vram[a] == v)
        v++;
    if (svga->vram[((a)) & m] != v)
        v++;
    /* svga->vram[a] = v; */
}
